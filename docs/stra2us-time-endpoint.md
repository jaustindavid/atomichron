# Request: a time endpoint for Stra2us

**From:** the atomichron firmware (battery and mains clocks on Photon 2 and
ESP32). **To:** the Stra2us architect. **Date:** 2026-12-21.
**Status:** proposal for discussion. Nothing depends on it yet; the clocks
work today using NTP and Particle's time sync.

## What is being asked for

One new device-facing endpoint that answers "what time is it?", usable by a
device that does not yet know the time, with enough detail in the reply for
the device to estimate and remove network delay.

## Why

Atomichron clocks sleep on a cheap internal oscillator and correct
themselves at each sync. How well they can do that is limited by how
accurately they learn the true time at the sync.

- **Accuracy.** The ESP32's built-in SNTP takes a single reply and does not
  remove network delay. Measured on two boards over a day, the time it sets
  is wrong by a few tenths of a second from one sync to the next. That
  noise, not the oscillator, is now the largest error in the clocks' drift
  correction.
- **One dependency.** The clocks already require Stra2us. Time from the same
  host and port works on any network where the clock works at all, with no
  reliance on public NTP servers or on outbound UDP 123, which some guest
  and managed networks block. The target user is unsophisticated: the only
  network requirement should be "has internet".
- **Consistency.** Photon and ESP32 clocks share one Stra2us client, so both
  would get the same time source and the same code. (Particle's own time
  sync is only good to about a second.)

## The obstacle

Every Stra2us request carries `X-Timestamp`, and the server rejects one more
than 300 seconds from its own clock. A device that has just powered up has
no time, so it cannot make a valid request to ask for the time. This
endpoint therefore needs to be exempt from the timestamp window.

The same gap exists in the other direction. A device normally rejects a
reply whose `X-Response-Timestamp` is far from its own clock, which is what
stops an old reply being replayed. A device with no clock cannot make that
check.

## Proposed design

One endpoint serves both the simple case ("just give me the time") and the
precise one (delay estimation). A simple client ignores the fields it does
not need.

### Request

```
GET /time HTTP/1.1
Host: <host>:<port>
X-Client-ID: <client id>
X-Nonce: <16 to 64 characters, chosen at random by the device>
X-Signature: hex(HMAC-SHA256(secret, URI + nonce))
```

- No `X-Timestamp`, and no timestamp-window check on this route.
- The signature is the existing construction, `URI + body + timestamp`,
  with an empty body and the nonce standing where the timestamp string
  normally goes. `URI` is the path only, as elsewhere.
- The server rejects an unknown client ID or a bad signature before doing
  anything else.

### Reply

`200`, `application/x-msgpack`, signed exactly as every other reply
(`X-Response-Timestamp`, `X-Response-Signature` over `URI + body +
response timestamp`). Body, a msgpack map:

| Key | Type | Meaning |
|---|---|---|
| `nonce` | str | the request's `X-Nonce`, echoed unchanged |
| `rx_us` | uint64 | server time when the request was received, microseconds since the Unix epoch |
| `tx_us` | uint64 | server time when the reply was built, microseconds since the Unix epoch |

`rx_us` should be captured as early as the server can manage (ideally in
middleware, before authentication work), and `tx_us` as late as it can,
just before the body is serialised. Neither needs to be the true wire time;
what matters is that the device can subtract the server's own processing.

### What the device does with it

With its own monotonic clock reading `t1` when it sends the request and
`t4` when the first byte of the reply arrives:

```
round trip  = (t4 - t1) - (tx_us - rx_us)
server time at t4 ≈ tx_us + round trip / 2
```

It takes a few samples, keeps the one with the shortest round trip, and
discards any above a limit. The remaining error is at most half the round
trip, and only to the extent the two directions differ. That is accepted:
for this application "a few tens of milliseconds" is far better than
needed.

The device verifies the reply's signature and that `nonce` matches what it
sent. It does not apply the 300-second check to this reply, since it has no
clock to compare against.

## Design choices, and the reasoning

**Sign the reply, even though NTP replies are unsigned.** The owner is open
either way and deferred to the firmware side; this is the recommendation.
The reason is not secrecy, since the time is public. It is that a Stra2us
device uses its clock to decide whether *other* signed replies are fresh.
If the time can be forged, an attacker on the network path can set a
device's clock back and then replay old, validly signed replies: last
month's timezone, a superseded setting. An unsigned time source would
quietly undo the replay protection the protocol already has. Signing costs
one HMAC on a path that already computes one.

**A nonce, on this endpoint only.** The protocol deliberately does not use
nonces elsewhere, and this is not a proposal to add them elsewhere. It is
needed here for a reason specific to this request: the usual freshness
check is the timestamp, and the timestamp is the very thing the device is
asking for. Echoing a device-chosen random value inside the signed body is
the smallest thing that makes a recorded reply useless. The server keeps no
state for it: it does not remember nonces, it only echoes one.

**Sign the request too.** This is what restricts the endpoint to known
clients. A request with an unknown ID or a wrong signature is dropped after
one lookup and one HMAC, which is the denial-of-service protection asked
for. Replaying a captured request is harmless: the attacker learns the
time.

**One endpoint, not two.** A bootstrap-only "what time is it" and a precise
variant were considered. The reply above serves both, so a second endpoint
would only add surface.

## Server-side notes

- **Clock discipline.** The server becomes a time source for these devices,
  so the host's clock needs to be kept synced (NTP or chrony on the host).
  It probably already is; this makes it a requirement rather than a habit.
- **Rate limiting** is optional. A well-behaved clock asks about five times
  per sync and syncs a few times a day. A per-client cap of, say, 30 a
  minute would never be hit in normal use.
- **ACL.** Any provisioned client may call it; no key prefix is involved.
- **Logging.** If requests are logged, this route will be the chattiest per
  sync. Worth excluding or sampling.

## What does not change

- No change to any existing endpoint, to request or reply signing, or to
  the 300-second window anywhere else.
- Existing clients are unaffected.
- Devices keep NTP (and Particle time on Photons) as a fallback, so a
  Stra2us outage degrades accuracy, not function.

## Open questions for the architect

1. Is exempting one route from the timestamp window acceptable, or would
   you rather the device send `X-Timestamp: 0` and have the server treat
   zero as "unknown" on this route only?
2. Map or array for the body? A three-element msgpack array
   `[nonce, rx_us, tx_us]` is a little easier for a very small client to
   parse; a map is self-describing. The firmware can handle either.
3. Where is the earliest point `rx_us` can be captured in the current
   request path?
4. Should the reply also carry the server's own estimate of its clock
   quality (for example, whether the host reports being NTP-synced), so a
   device can refuse time from a server that has lost sync?

## Client-side follow-up (atomichron's work, not requested here)

A `getTime()` in the shared client (`fw/fisher/src/Stra2us.cpp`), tried
first, with the existing time sources behind it. It would be written
against whichever shape the answers to the questions above settle on.
