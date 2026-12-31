# Spec: a weather job that feeds atomichron clocks through Stra2us

**From:** the atomichron firmware. **To:** whoever writes the job.
**Date:** 2026-12-31. **Status:** proposal; nothing is built on either side.

## What it is

A small scheduled program that, for each clock that has asked for weather,
fetches an hourly forecast for that clock's location and writes it to one
Stra2us key belonging to that clock. The clocks never call a weather
service themselves; they read their own key at their normal sync.

The design is centred on the client, not on the place: a clock says where
it is, and gets a key of its own. There is no shared `wx/<location>` key
and a clock never looks anything up by place.

## Keys

Scopes are the usual ones: `atomichron/<device>/<key>` for one clock,
`atomichron/public/<key>` as the default for all.

| Key | Written by | Scope | Meaning |
|---|---|---|---|
| `wx_location` | operator | device, or app default | Where this clock is: `"<lat>,<lon>"` in decimal degrees, e.g. `"40.71,-74.01"`. Unset or empty means "no weather for this clock". |
| `wx` | the job | device only | The forecast, in the format below. |

`wx_location` is configuration like `timezone_offset_hours`: set once with
`stra2us set`, read by the job, never read by the clock. Two decimal
places (about 1 km) is plenty. It is stored only in Stra2us, not in this
public repository.

## The `wx` value

One text string (a MessagePack `str` on the wire), comma separated:

```
1,1767225000,1767225600,34:2,33:2,31:4,30:5, ... 
```

| Field | Meaning |
|---|---|
| 1st | Format version. `1` for this document. |
| 2nd | **Collected**: Unix time (UTC seconds) when the job fetched this forecast. |
| 3rd | **Start**: Unix time (UTC) of the first entry. Always on the hour. |
| rest | One entry per hour from Start, in order, no gaps: `<temp>:<icon>`. |

- `<temp>` is a whole number of degrees Fahrenheit, may be negative.
- `<icon>` is one of the codes below.
- Send **24 entries**. That is about 170 bytes; keep the whole value under
  400 bytes (the clock's reply buffer is 1 kB including headers).
- The first entry should be the hour that is current or about to start
  when the job runs, so a clock always finds "now" in the list.
- No spaces, no trailing comma.

A single key is used so a clock can never read a temperature from one
update and an icon from another.

### Icon codes

| Code | Meaning | WMO weather codes (as Open-Meteo reports them) |
|---|---|---|
| 0 | unknown; clock shows no icon | anything not listed |
| 1 | clear, day | 0 (daytime) |
| 2 | clear, night | 0 (night) |
| 3 | partly cloudy, day | 1, 2 (daytime) |
| 4 | partly cloudy, night | 1, 2 (night) |
| 5 | cloudy | 3 |
| 6 | fog | 45, 48 |
| 7 | rain or drizzle | 51–67, 80–82 |
| 8 | snow | 71–77, 85, 86 |
| 9 | thunderstorm | 95–99 |

Day or night is decided by the job (the clock does not know sunrise). New
codes may be added later; a clock treats a code it does not know as 0.

## What the job does, each run

1. **Find the clients.** For every atomichron device, resolve
   `wx_location`: the device's own value, else the app default. Skip
   devices where it is unset, empty or not two numbers in range.
2. **Fetch once per place.** Group devices by location rounded to two
   decimals and make one forecast request per group.
3. **Build the value** as above from the hourly forecast.
4. **Write** it to `atomichron/<device>/wx` for each device in the group.
5. **On any failure for a place** (request failed, reply incomplete, fewer
   than 24 hours returned): write nothing for those devices. Never write a
   partial or guessed value. The old value stays and ages out (below).

Run it **once an hour, a few minutes before the hour** (for example at
:50), so the first entry is the coming hour and the data is fresh when the
hour turns.

Any forecast source with hourly temperature, a weather code and a
day/night flag will do. Open-Meteo is one that needs no account; the code
table above uses its numbering.

### Access

The job is one more Stra2us HMAC client (suggested id `atomichron_wx`)
with read and write on `atomichron`. Its secret lives with the job, not in
this repository.

## Staleness

The rule on the clock is: show weather only when it is sure the number is
for the hour on the display. Otherwise show `--°F` and no icon. Three
independent checks, any of which blanks it:

1. **No usable value.** Key missing, unreadable, wrong version, or it
   does not parse.
2. **Too old.** `now − Collected` is more than `wx_max_age_s` (a new clock
   setting, default 12 hours). The default has to exceed the clock's sync
   interval (6 hours) plus the job's period, or a healthy system would
   blank itself.
3. **Hour not covered.** No entry exists for the hour being shown.

The clock keeps the last value it read across sleeps, so a failed sync
does not blank the weather by itself; checks 2 and 3 do, in time.

The entry shown is the one for the **next hour boundary at or after the
displayed time** ("the temperature for the next hour").

### Expiry on the server (optional, needs a Stra2us change)

Stra2us key-value writes do not expire today; only queue messages take
`?ttl=`. If `POST /kv/<key>?ttl=<seconds>` is added (signature over the
path only, as for queues), the job should write `wx` with a TTL equal to
`wx_max_age_s`. Then a dead job makes the key disappear, which the clock
already treats as check 1. This is a second line of defence; the
Collected time in the value is the first and does not depend on it.

## What changes on the clock (not part of the job)

- The Stra2us client gains a way to read a text value; today it reads
  numbers only.
- The clock reads its own `wx` at each sync, keeps it through sleep, and
  applies the three checks.
- New setting `wx_max_age_s`.
- Only the 7.5" face shows weather. A clock with no display, or the small
  one, simply never has `wx_location` set.

## Open questions

- **Finding the devices.** Device credentials cannot list keys. The job
  can use the admin API (`/api/admin/catalog/atomichron/devices`, or
  `/api/admin/kv_scan?prefix=atomichron/` and keep keys ending
  `/wx_location`), which needs an admin login, or it can be given the
  device list in its own configuration. Which is preferred?
- **App-wide default location.** Allowed above, which means every clock,
  including ones with no display, gets a `wx` key once a default is set.
  Harmless, but it could be made opt-in per device only.
- **Units.** Fahrenheit is fixed in version 1. A per-clock unit setting
  would mean a version 2 or a second key.
- **Does the job report on itself?** A line per run on a topic such as
  `atomichron/public/wx_job` (places fetched, devices written, failures)
  would make a silent failure visible before the clocks blank.
