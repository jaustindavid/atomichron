"""Run from this directory: python3 -m unittest"""

import io
import unittest
import urllib.error
from unittest import mock

import openweather as ow

START = 1767222000
NOW = START + 3000


def hour(i, **kw):
    h = {"dt": START + i * 3600, "temp": 7.42, "feels_like": 4.86, "pop": 0.45,
         "weather": [{"id": 500, "main": "Rain", "icon": "10d"}]}
    h.update(kw)
    return h


def reply(n=48, **kw):
    return {"hourly": [hour(i, **kw) for i in range(n)]}


class BuildValue(unittest.TestCase):
    def bad(self, r):
        with self.assertRaises(ow.ForecastError):
            ow.build_value(r, NOW)

    def test_format(self):
        f = ow.build_value(reply(), NOW).split(",")
        self.assertEqual(f[:4], ["1", str(NOW), str(START), "7.4:4.9:10d:45"])
        self.assertEqual(len(f), 3 + 24)

    def test_current_hour_is_found_by_time_not_position(self):
        r = reply()
        r["hourly"].insert(0, hour(-1, temp=30))
        self.assertTrue(ow.build_value(r, NOW).split(",")[3].startswith("7.4:"))

    def test_numbers(self):
        v = ow.build_value(reply(temp=-0.04, feels_like=-3, pop=0), NOW)
        self.assertEqual(v.split(",")[3], "0:-3:10d:0")
        v = ow.build_value(reply(pop=0.29), NOW)  # 0.29 * 100 is 28.999...
        self.assertTrue(v.endswith(":29"))

    def test_worst_case_fits(self):
        v = ow.build_value(reply(temp=-10.5, feels_like=-18.5, pop=1), NOW)
        self.assertEqual(len(v), 503)

    def test_incomplete_replies_are_refused(self):
        self.bad({})
        self.bad([])
        self.bad(reply(23))
        gap = reply()
        del gap["hourly"][5]
        self.bad(gap)
        for field in ("temp", "feels_like", "pop", "weather"):
            r = reply()
            del r["hourly"][3][field]
            self.bad(r)

    def test_wrong_values_are_refused(self):
        self.bad(reply(temp=280.5))  # Kelvin
        self.bad(reply(temp=float("nan")))
        self.bad(reply(pop=45))
        self.bad(reply(weather=[]))
        self.bad(reply(weather=[{"icon": "a,b"}]))
        for dt in ([1], {"a": 1}, None, "x"):  # must refuse, not crash
            r = reply()
            r["hourly"][3]["dt"] = dt
            self.bad(r)


class Request(unittest.TestCase):
    def test_url(self):
        u = ow.build_url(40.71, -74.01, "k")
        self.assertIn("lat=40.71&lon=-74.01&units=metric", u)
        self.assertIn("exclude=current,minutely,daily,alerts", u)

    def test_location(self):
        self.assertEqual(ow.parse_location("40.7128, -74.006"), (40.71, -74.01))
        for t in (None, "", "40.71", "a,b", "91,0", "0,181", "nan,0", "1,2,3"):
            self.assertIsNone(ow.parse_location(t))

    def test_errors_do_not_leak_the_key(self):
        url = ow.build_url(1, 2, "SECRET")
        for err in (urllib.error.HTTPError(url, 401, url, {}, io.BytesIO()),
                    urllib.error.URLError(url)):
            with mock.patch("urllib.request.urlopen", side_effect=err):
                with self.assertRaises(ow.ForecastError) as c:
                    ow.fetch(1, 2, "SECRET")
            self.assertNotIn("SECRET", str(c.exception))


if __name__ == "__main__":
    unittest.main()
