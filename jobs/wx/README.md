# Weather job

Once an hour, fetches a forecast for each clock that has a location and
writes it to that clock's `wx` key in Stra2us. The design and the value's
format are in [docs/wx-job-spec.md](../../docs/wx-job-spec.md).

Standard Python 3.8 or later; nothing to install.

| File | |
|---|---|
| `wx_job.py` | the job: one pass over the clocks, then exits |
| `openweather.py` | fetches and builds the value; also runs alone to look at a forecast |
| `stra2us.py` | minimal signed Stra2us client |
| `config.json` | server and credentials (git-ignored) |
| `OW_API_KEY.txt` | OpenWeather key (git-ignored) |

## Setup

1. **Stra2us client.** In the admin console create `atomichron_wx` with
   these permissions, the first two repeated for each clock:

   | Prefix | Access |
   |---|---|
   | `atomichron/atomichron_wx/wx_devices` | `r` |
   | `atomichron/<device>/wx_location` | `r` |
   | `atomichron/<device>/wx` | `rw` |
   | `atomichron/public/wx_job` | `rw` |

2. **Configuration.** Copy `config.example.json` to `config.json` and fill
   it in. Put the OpenWeather key in `OW_API_KEY.txt`. Then
   `chmod 600 config.json OW_API_KEY.txt`.
3. **Location.** From the top of this repository, publish the catalog once
   (`stra2us catalog publish`), then set each clock's location:
   `stra2us set <device> wx_location "40.71,-74.01"`.
4. **List of clocks.** The job reads which clocks to serve from its own
   key, named after its client id:
   `stra2us set atomichron_wx wx_devices "marlo_marten,felix_fisher"`.
5. **Try it.** `./wx_job.py --dry-run`, then `./wx_job.py`.
6. **Schedule it** hourly. On a Synology use Control Panel > Task
   Scheduler, not the crontab, which DSM manages itself: a user-defined
   script, run as an ordinary user, every hour, with the command
   `python3 <path>/jobs/wx/wx_job.py`.

To add a clock later: set its location, add it to `wx_devices`, and add
its two permissions. All three are in Stra2us; nothing on the job's
machine changes.

## Is it working?

Every run publishes a line such as
`ok places=1 clocks=2 skipped=0 failed=0` to `atomichron/public/wx_job`,
kept for a week. It starts with `FAILED` if anything went wrong, and the
job then exits 1. `FAILED no device list` means `wx_devices` is unset,
empty or unreadable. The job's own output says which clock and why. Locations
are never printed or published, except by `openweather.py --save`.

## Tests

    python3 -m unittest
