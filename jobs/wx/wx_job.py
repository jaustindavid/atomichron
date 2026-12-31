#!/usr/bin/env python3
"""Give each atomichron clock that has a location its weather forecast.

One run does everything once and exits; something else runs it hourly. See
README.md for setup and docs/wx-job-spec.md for the design.

    ./wx_job.py             fetch and write
    ./wx_job.py --dry-run   fetch and print; write nothing

Exits 0 if every clock was handled, 1 if anything failed. Locations are
never printed or published.
"""

import argparse
import json
import os
import re
import sys
import time

import openweather
from stra2us import Client, Stra2usError

HERE = os.path.dirname(os.path.abspath(__file__))
APP = "atomichron"
REPORT_TTL_S = 7 * 86400


def load_config(path):
    with open(path) as fh:
        c = json.load(fh)
    for k in ("server", "client_id", "secret_hex"):
        if not isinstance(c.get(k), str) or not c[k]:
            raise ValueError("%s is missing" % k)
    if not re.fullmatch("[0-9a-fA-F]{64}", c["secret_hex"]):
        raise ValueError("secret_hex is not 64 hex characters")
    d = c.get("devices")
    if not isinstance(d, list) or not d or \
            not all(isinstance(x, str) and re.fullmatch("[A-Za-z0-9_-]+", x) for x in d):
        raise ValueError("devices is not a list of device names")
    return c


def run(client, devices, fetch, now=time.time, dry_run=False, log=print):
    """One pass over the clocks. Returns the counts for the report."""
    n = {"places": 0, "clocks": 0, "skipped": 0, "failed": 0}
    places = {}
    for device in dict.fromkeys(devices):
        try:
            text = client.get_text("%s/%s/wx_location" % (APP, device))
        except Stra2usError as e:
            n["failed"] += 1
            log("%s: could not read location: %s" % (device, e))
            continue
        if not (text or "").strip():
            n["skipped"] += 1
            log("%s: no location, skipped" % device)
            continue
        loc = openweather.parse_location(text)
        if loc is None:
            n["failed"] += 1
            log("%s: wx_location is not a valid \"<lat>,<lon>\"" % device)
            continue
        places.setdefault(loc, []).append(device)

    for loc, group in places.items():
        try:
            reply = fetch(*loc)
            value = openweather.build_value(reply, now())
        except openweather.ForecastError as e:
            n["failed"] += len(group)
            log("%s: no forecast: %s" % (", ".join(group), e))
            continue
        n["places"] += 1
        for device in group:
            if dry_run:
                log("%s: would write %s" % (device, value))
                continue
            try:
                client.put_text("%s/%s/wx" % (APP, device), value)
            except Stra2usError as e:
                n["failed"] += 1
                log("%s: could not write: %s" % (device, e))
                continue
            n["clocks"] += 1
            log("%s: wrote %d bytes" % (device, len(value)))
    return n


def main():
    ap = argparse.ArgumentParser(description="Write forecasts for atomichron clocks.")
    ap.add_argument("--config", default=os.path.join(HERE, "config.json"))
    ap.add_argument("--dry-run", action="store_true", help="write nothing")
    a = ap.parse_args()
    try:
        c = load_config(a.config)
    except (OSError, ValueError) as e:
        print("config: %s" % e, file=sys.stderr)
        return 1
    key = openweather.load_key()
    if not key:
        print("no OpenWeather key: create OW_API_KEY.txt", file=sys.stderr)
        return 1

    client = Client(c["server"], c["client_id"], c["secret_hex"])
    n = run(client, c["devices"], lambda lat, lon: openweather.fetch(lat, lon, key),
            dry_run=a.dry_run)
    line = "%s places=%d clocks=%d skipped=%d failed=%d" % (
        "ok" if not n["failed"] else "FAILED",
        n["places"], n["clocks"], n["skipped"], n["failed"])
    print(line)
    if not a.dry_run:
        try:
            client.publish(APP + "/public/wx_job", line, REPORT_TTL_S)
        except Stra2usError as e:
            print("could not publish the report: %s" % e, file=sys.stderr)
            return 1
    return 1 if n["failed"] else 0


if __name__ == "__main__":
    sys.exit(main())
