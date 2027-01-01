"""Run from this directory: python3 -m unittest"""

import unittest

import openweather as ow
import wx_job
from stra2us import Stra2usError, unpack_str
from test_openweather import NOW, reply


class FakeClient:
    def __init__(self, locations, broken=()):
        self.kv = {"atomichron/%s/wx_location" % d: v for d, v in locations.items()}
        self.broken = broken
        self.written = {}

    def get_text(self, key):
        if key in self.broken:
            raise Stra2usError("HTTP 403")
        return self.kv.get(key)

    def put_text(self, key, text):
        if key in self.broken:
            raise Stra2usError("HTTP 500")
        self.written[key] = text


class Devices(unittest.TestCase):
    KEY = "atomichron/atomichron_wx/wx_devices"

    def load(self, value, broken=()):
        c = FakeClient({}, broken)
        c.kv[self.KEY] = value
        return wx_job.load_devices(c, wx_job.devices_key("atomichron_wx"))

    def test_commas_spaces_and_newlines_all_separate(self):
        self.assertEqual(self.load("a, b_1,c-2\n d ,"), ["a", "b_1", "c-2", "d"])

    def test_missing_empty_bad_or_unreadable_is_an_error(self):
        for value in (None, "", " , ", "a,b/c", "a,../public"):
            with self.assertRaises(ValueError):
                self.load(value)
        with self.assertRaises(ValueError):
            self.load("a", broken=(self.KEY,))


class Run(unittest.TestCase):
    def go(self, client, devices, fetch=None, **kw):
        self.calls, self.log = [], []

        def default(lat, lon):
            self.calls.append((lat, lon))
            return reply()
        return wx_job.run(client, devices, fetch or default, now=lambda: NOW,
                          log=self.log.append, **kw)

    def test_same_place_is_fetched_once(self):
        c = FakeClient({"a": "40.711,-74.01", "b": "40.71,-74.012", "c": "1,2"})
        n = self.go(c, ["a", "b", "c", "a"])
        self.assertEqual(self.calls, [(40.71, -74.01), (1.0, 2.0)])
        self.assertEqual(n, {"places": 2, "clocks": 3, "skipped": 0, "failed": 0})
        self.assertEqual(set(c.written), {"atomichron/%s/wx" % d for d in "abc"})

    def test_no_location_is_skipped_and_a_bad_one_fails(self):
        c = FakeClient({"b": "", "c": "New York"})
        n = self.go(c, ["a", "b", "c"])
        self.assertEqual((n["skipped"], n["failed"], self.calls), (2, 1, []))
        self.assertEqual(c.written, {})

    def test_one_failed_place_does_not_stop_the_others(self):
        def fetch(lat, lon):
            if lat == 1:
                raise ow.ForecastError("HTTP 500")
            return reply(23) if lat == 2 else reply()
        c = FakeClient({"a": "1,1", "b": "2,2", "c": "3,3"})
        n = self.go(c, ["a", "b", "c"], fetch)
        self.assertEqual((n["clocks"], n["failed"]), (1, 2))
        self.assertEqual(list(c.written), ["atomichron/c/wx"])

    def test_stra2us_errors_are_counted(self):
        c = FakeClient({"a": "1,1", "b": "1,1", "c": "1,1"},
                       broken=("atomichron/a/wx_location", "atomichron/b/wx"))
        n = self.go(c, ["a", "b", "c"])
        self.assertEqual((n["clocks"], n["failed"]), (1, 2))

    def test_dry_run_writes_nothing(self):
        c = FakeClient({"a": "1,1"})
        self.go(c, ["a"], dry_run=True)
        self.assertEqual(c.written, {})

    def test_locations_stay_out_of_the_log(self):
        c = FakeClient({"a": "12.34,56.78", "b": "bad 98.76"})
        self.go(c, ["a", "b"])
        for secret in ("12.34", "56.78", "98.76"):
            self.assertNotIn(secret, "\n".join(self.log))


class Unpack(unittest.TestCase):
    def test_strings_and_misses(self):
        self.assertEqual(unpack_str(b"\xa2hi"), "hi")
        self.assertEqual(unpack_str(b"\xd9\x28" + b"x" * 40), "x" * 40)
        self.assertEqual(unpack_str(b"\xda\x01\x2c" + b"x" * 300), "x" * 300)
        self.assertIsNone(unpack_str(b"\x81\xa6status\xa9not_found"))
        self.assertIsNone(unpack_str(b"\xc0"))
        for bad in (b"", b"\x05", b"\xa3hi", b"\xa1\xff"):
            with self.assertRaises(Stra2usError):
                unpack_str(bad)


if __name__ == "__main__":
    unittest.main()
