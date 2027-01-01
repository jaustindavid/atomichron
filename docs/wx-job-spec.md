# Spec: a weather job that feeds atomichron clocks through Stra2us

**From:** the atomichron firmware. **To:** whoever writes the job.
**Date:** 2026-12-31, revised the same day after Stra2us review.
**Status:** the job is built (`jobs/wx`) but not yet running anywhere;
nothing is built on the clock.

## What it is

A small scheduled program that, for each clock that has asked for weather,
fetches an hourly forecast for that clock's location and writes it to one
Stra2us key belonging to that clock. The clocks never call a weather
service themselves; they read their own key at their normal sync.

The design is centred on the client, not on the place: a clock says where
it is, and gets a key of its own. There is no shared `wx/<location>` key
and a clock never looks anything up by place.

**The job transforms as little as it can.** It passes on what the weather
service said, in a compact form. Everything about presentation (units,
rounding, icons, which hour to show, when data is too old) is decided by
the clock, the same way the clock turns UTC into local time.

## Keys

Both keys are per clock: `atomichron/<device>/<key>`. Neither has an
app-wide default.

| Key | Written by | Meaning |
|---|---|---|
| `wx_location` | operator | Where this clock is: `"<lat>,<lon>"` in decimal degrees, e.g. `"40.71,-74.01"`. Unset or empty means "no weather for this clock". |
| `wx` | the job | The forecast, in the format below. |

`wx_location` is set once with `stra2us set`, read by the job, never read
by the clock. Two decimal places (about 1 km) is plenty. It is stored only
in Stra2us, not in this public repository. It is in
`atomichron.s2s.yaml` with device scope only.

There is no app-wide location on purpose: every clock can read and write
`atomichron/public/`, so any clock could read or change it.

## The `wx` value

One text string (a MessagePack `str` on the wire), comma separated:

```
1,1767225000,1767222000,7.4:4.9:10d:40,7.3:4.8:10n:55,7.1:4.4:04n:0, ...
```

| Field | Meaning |
|---|---|
| 1st | Format version. `1` for this document. |
| 2nd | **Collected**: Unix time (UTC seconds) when the job fetched this forecast. |
| 3rd | **Start**: Unix time (UTC) of the first entry. Always a whole UTC hour. |
| rest | One entry per hour from Start, in order, no gaps: `<temp>:<feels>:<icon>:<rain>`. |

- `<temp>` and `<feels>` are the actual and "feels like" temperatures in
  degrees **Celsius**, with at most one decimal place. Either may be
  negative. Keep the decimal: whole degrees Celsius would put the
  Fahrenheit reading off by up to about a degree.
- `<icon>` is an OpenWeather icon code, unchanged. See below.
- `<rain>` is the chance of rain or snow in that hour, a whole percent
  from 0 to 100. OpenWeather sends a fraction (`0.45`); the job multiplies
  by 100, which keeps the value short.
- Send **24 entries**. The first is the hour in progress when the job
  runs, not the coming one, so a clock can always find "now".
- Real forecasts for four very different places came to 356 to 447
  bytes. The worst case, extreme cold with 100% every hour, is 503. Keep
  the whole value under 512 bytes; the clock's reply buffer is 1 kB
  including headers.
- No spaces, no trailing comma.

A single key is used so a clock can never read a temperature from one
update and an icon from another.

### Icon codes

Two digits for the condition, then `d` (day) or `n` (night).

| Digits | Meaning |
|---|---|
| 01 | clear |
| 02 | few clouds |
| 03 | scattered clouds |
| 04 | broken or overcast clouds |
| 09 | showers |
| 10 | rain |
| 11 | thunderstorm |
| 13 | snow |
| 50 | mist or fog |

The clock maps these to whatever art it has. A code it does not know shows
the temperature with no icon.

These meanings, Celsius, and whole percent are the definition of version 1. If the
weather source ever changes, the job translates into them and the clocks
do not change.

## What the job does, each run

1. **Go through its device list** (see Access) and read each clock's
   `wx_location`. Skip clocks where it is unset, empty or not two numbers
   in range.
2. **Fetch once per place.** Group clocks by location rounded to two
   decimals and make one forecast request per group.
3. **Build the value** as above. Find the current hour by its timestamp
   rather than assuming it is first in the reply, and check that the 24
   entries are exactly one hour apart.
4. **Write** it to `atomichron/<device>/wx` for each clock in the group.
5. **On any failure for a place** (request failed, reply incomplete, a
   field missing, fewer than 24 consecutive hours): write nothing for
   those clocks. Never write a partial or guessed value. The old value
   stays and ages out (below).
6. **Report**: publish one line to `atomichron/public/wx_job` with places
   fetched, clocks written and failures, so a silent failure is visible
   before the clocks blank. Publish with `?ttl=86400` or more; the default
   hides a message after an hour. The query string is not part of the
   signature.

Run it **once an hour**. The minute does not matter.

### Weather source

OpenWeather One Call 3.0:

```
https://api.openweathermap.org/data/3.0/onecall?lat=<lat>&lon=<lon>&units=metric&exclude=current,minutely,daily,alerts&appid=<key>
```

From each item of `hourly`: `dt`, `temp`, `feels_like`, `pop` and
`weather[0].icon`. `units=metric` matters; the default is Kelvin.

The API key lives with the job, never in this repository or in Stra2us.

Checked against live replies on 2026-12-31: 48 hourly items one hour
apart, the first being the hour in progress, temperatures to two decimals
(the job rounds to one).

### Access

The job is one more Stra2us HMAC client (suggested id `atomichron_wx`).
Its secret lives with the job, not in this repository.

**The list of clocks is a Stra2us key the job reads:**
`atomichron/<job's client id>/wx_devices`, device names separated by
commas or spaces. Device credentials cannot list keys, and the admin API
would need an admin login, which is far more power than a weather job
should hold, so the list has to be written down somewhere. It used to be
in the job's configuration file; it moved so that adding a clock is done
in one place, Stra2us, along with its location and permissions.

The key sits under the job's own name and not under `atomichron/public/`
because every clock can read and write the app-wide settings, and no
clock has any business with this list. A missing, empty or unreadable
list fails the run (`FAILED no device list`): serving no clocks must not
look like success.

It gets only what it needs: `atomichron/<job's client id>/wx_devices` as
`r`, and for each clock on the list:

| Prefix | Access |
|---|---|
| `atomichron/<device>/wx_location` | `r` |
| `atomichron/<device>/wx` | `rw` |

plus `atomichron/public/wx_job` as `rw` for the report. Read and write on
all of `atomichron` would let it change every clock's settings. Adding a
clock therefore means two steps besides its location: the job's list and
its permissions.

The admin screens treat any client with access under `atomichron/` as a
device, so `atomichron_wx` will appear in the device list. That is
cosmetic.

## Which hour the clock shows

The entry shown is the one for the hour containing **the current time plus
`wx_lead_s`**, worked out in UTC:

```
hour  = floor((now + wx_lead_s) / 3600) * 3600
index = (hour - Start) / 3600
```

| `wx_lead_s` | Shows |
|---|---|
| 0 | the current hour |
| 1800 (default) | the nearest hour, never more than 30 minutes off |
| 3600 | the next hour |

Using UTC keeps this right in zones that are not a whole number of hours
from UTC.

## Staleness

The rule on the clock is: show weather only when it is sure the number is
for the hour it chose. Otherwise show `--°` and no icon. Three independent
checks, any of which blanks it:

1. **No usable value.** Key missing, unreadable, wrong version, or it
   does not parse. A missing key comes back as a `200` with a "not found"
   map, not as an error.
2. **Too old.** `now − Collected` is more than `wx_max_age_s` (default 12
   hours).
3. **Hour not covered.** No entry exists for the chosen hour.

`wx_max_age_s` has to exceed the clock's sync interval plus the job's
period, or a healthy system would blank itself. The default suits the
default 6-hour sync. `sync_interval_s` may be set as high as 24 hours; a
clock set above about 11 hours needs a larger `wx_max_age_s`, and past
about 22 hours the 24 entries themselves run out between syncs.

The clock keeps the last value it read across sleeps, so a failed sync
does not blank the weather by itself; checks 2 and 3 do, in time.

### No expiry on the server

Stra2us key-value writes do not expire, and this design does not ask for
it. The value carries its own Collected time and the clock decides whether
to use it.

## What changes on the clock (not part of the job)

- The Stra2us client gains a way to read a text value; today it reads
  numbers only. The value can fall on either side of 255 bytes, so it must
  accept both MessagePack `str8` and `str16`.
- The clock reads its own `wx` at each sync, keeps it through sleep, picks
  the hour, and applies the three checks.
- It converts units and rounds once, after converting.
- It maps icon codes to its own art.
- Only the 7.5" face shows weather. A clock with no display, or the small
  one, simply never has `wx_location` set.

New settings, all in `atomichron.s2s.yaml`, app or device scope:

| Setting | Default | Meaning |
|---|---|---|
| `temp_unit` | Fahrenheit | Fahrenheit or Celsius |
| `wx_feels_like` | 1 | 1 shows "feels like", 0 the actual temperature |
| `wx_lead_s` | 1800 | how far ahead to look, as above |
| `wx_max_age_s` | 43200 | oldest forecast the clock will show |

The clock may ignore `<rain>` at first. It is in version 1 so that using
it later does not need a new format. The older Raspberry Pi display showed
the first hour in the next 12 with a chance of 40% or more; if the clock
does the same, the threshold and window are clock settings too.
