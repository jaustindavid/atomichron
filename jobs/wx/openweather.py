#!/usr/bin/env python3
"""Fetch an hourly forecast from OpenWeather and build a clock's `wx` value.

The format is defined in docs/wx-job-spec.md. This file covers only the
fetch and the transform; it does not talk to Stra2us.

    ./openweather.py 40.71,-74.01
    ./openweather.py --from saved.json --at 1767225000

The API key comes from $OW_API_KEY, or else from OW_API_KEY.txt beside this
file (git-ignored). It is never printed.
"""

import argparse
import json
import math
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

API = "https://api.openweathermap.org/data/3.0/onecall"
VERSION = 1
HOURS = 24
MAX_BYTES = 511  # the spec says "under 512"
TIMEOUT_S = 20
KEY_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "OW_API_KEY.txt")


class ForecastError(Exception):
    """No trustworthy value could be built; the caller must write nothing."""


def parse_location(text):
    """"<lat>,<lon>" -> (lat, lon) rounded to two decimals, or None."""
    parts = (text or "").split(",")
    if len(parts) != 2:
        return None
    try:
        lat, lon = float(parts[0]), float(parts[1])
    except ValueError:
        return None
    if not (-90 <= lat <= 90 and -180 <= lon <= 180):  # also rejects NaN
        return None
    return round(lat, 2), round(lon, 2)


def load_key():
    """The API key, or None if there isn't one."""
    key = os.environ.get("OW_API_KEY", "").strip()
    if not key and os.path.exists(KEY_FILE):
        with open(KEY_FILE) as fh:
            key = fh.read().strip()
    return key or None


def build_url(lat, lon, key):
    return API + "?" + urllib.parse.urlencode({
        "lat": lat,
        "lon": lon,
        "units": "metric",  # the default is Kelvin
        "exclude": "current,minutely,daily,alerts",
        "appid": key,
    }, safe=",")


def fetch(lat, lon, key):
    """Return the decoded reply. Errors never include the URL: it holds the key."""
    try:
        with urllib.request.urlopen(build_url(lat, lon, key), timeout=TIMEOUT_S) as r:
            return json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        hint = " (key not accepted, or not subscribed to One Call 3.0)" if e.code == 401 else ""
        raise ForecastError("OpenWeather answered HTTP %d%s" % (e.code, hint)) from None
    except (OSError, ValueError) as e:
        raise ForecastError("OpenWeather request failed: %s" % type(e).__name__) from None


def _number(item, name):
    v = item.get(name)
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v):
        raise ForecastError("bad or missing %s at dt=%s" % (name, item.get("dt")))
    return v


def _temp(item, name):
    v = _number(item, name)
    if not -90 <= v <= 60:  # Kelvin by mistake lands here
        raise ForecastError("%s=%s is not a plausible Celsius value" % (name, v))
    return "%g" % (round(v, 1) + 0.0)  # + 0.0 turns -0.0 into 0


def _entry(item):
    try:
        icon = item["weather"][0]["icon"]
    except (KeyError, IndexError, TypeError):
        icon = None
    if not isinstance(icon, str) or not re.fullmatch(r"[0-9]{2}[dn]", icon):
        raise ForecastError("bad or missing icon at dt=%s" % item.get("dt"))
    pop = _number(item, "pop")
    if not 0 <= pop <= 1:
        raise ForecastError("pop=%s is not between 0 and 1" % pop)
    return "%s:%s:%s:%d" % (_temp(item, "temp"), _temp(item, "feels_like"),
                            icon, math.floor(pop * 100 + 0.5))


def build_value(reply, collected):
    """Build the `wx` text from a decoded reply, or raise ForecastError."""
    collected = int(collected)
    start = collected // 3600 * 3600
    hourly = reply.get("hourly") if isinstance(reply, dict) else None
    if not isinstance(hourly, list):
        raise ForecastError("reply has no hourly list")
    # Only whole-number times can match an hour; anything else (a list, say,
    # in a mangled reply) is left out here and reported as a missing hour.
    by_time = {h["dt"]: h for h in hourly
               if isinstance(h, dict) and isinstance(h.get("dt"), int)}
    entries = []
    for i in range(HOURS):
        item = by_time.get(start + i * 3600)
        if item is None:
            raise ForecastError("hour %d of %d is missing from the reply" % (i + 1, HOURS))
        entries.append(_entry(item))
    value = ",".join([str(VERSION), str(collected), str(start)] + entries)
    if len(value) > MAX_BYTES:
        raise ForecastError("value is %d bytes, over the limit" % len(value))
    return value


def describe(value, lead_s=1800):
    """Read a value back the way a clock would, as a table for a person."""
    f = value.split(",")
    collected, start = int(f[1]), int(f[2])
    shown = (collected + lead_s) // 3600 * 3600
    lines = ["     local time     temp    feels   icon  rain"]
    for i, e in enumerate(f[3:]):
        t, feels, icon, rain = e.split(":")
        at = start + i * 3600
        lines.append("%s  %s  %4d F  %4d F   %s  %3s%%" % (
            "->" if at == shown else "  ",
            time.strftime("%a %d %H:%M", time.localtime(at)),
            math.floor(float(t) * 9 / 5 + 32.5),
            math.floor(float(feels) * 9 / 5 + 32.5), icon, rain))
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description="Fetch a forecast and print the wx value.")
    ap.add_argument("location", nargs="?", help='"<lat>,<lon>" in decimal degrees')
    ap.add_argument("--from", dest="source", help="read a saved reply instead of calling the API")
    ap.add_argument("--at", type=int, help="with --from: the Unix time it was collected")
    ap.add_argument("--save", help="also save the raw reply here (it contains the location)")
    a = ap.parse_args()
    try:
        if a.source:
            if a.at is None:
                ap.error("--from needs --at")
            with open(a.source) as fh:
                reply = json.load(fh)
            collected = a.at
        else:
            loc = parse_location(a.location)
            if loc is None:
                ap.error('give a location as "<lat>,<lon>"')
            key = load_key()
            if not key:
                ap.error("no API key: set OW_API_KEY or create OW_API_KEY.txt")
            reply = fetch(loc[0], loc[1], key)
            collected = int(time.time())
            if a.save:
                with open(a.save, "w") as fh:
                    json.dump(reply, fh, indent=1)
        value = build_value(reply, collected)
    except ForecastError as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    print(value)
    print("\n%d bytes; -> marks the hour a clock would show now\n" % len(value))
    print(describe(value))
    return 0


if __name__ == "__main__":
    sys.exit(main())
