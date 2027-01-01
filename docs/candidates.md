# Signatures being watched

Candidates that are not alerting yet: re-check them with **Backtest a
signature** (the review page's Signature finder, or the assistant's `backtest`
tool) as drives come in, and promote one only when its numbers hold up. Counts
are encounters (presses within 2 minutes that say the same are one).

Counted by separate place since Dec 25 (UTC): a device that is always at a spot
where police sit, or that drove along with us, no longer counts.

| Candidate | Backtest | Dec 25, 2026 | Why it's watched |
|---|---|---|---|
| Mobilogix Bluetooth `09E5` | Bluetooth company, exact | 3 of 20 police places; passing the same places without police: 0 of 22 | Vehicle tracker maker. Often faint, so unproven. |
| HP Bluetooth service data `FDF7:01DA` | Bluetooth service data, exact | 3 of 20 places, **but without police there 5 of 17** | Weaker than first written here: heard at those places anyway. The plain `FDF7` service is everywhere. |
| Knox Company `40:ED:98` | Address, prefix | police 1 of 25 sightings, samples 1 of 268 | Vehicle key vaults. Fire and EMS carry them too. Labelled now, not promoted: one searching for "govt" gets the GOVT rule's MAYBE as "Knox key vault" (Dec 29, 2026); the address alone still does not alert. |

Promote one (as MAYBE first) when it has 3+ separate police places on 3+ drives,
is rarely heard at those places without police, few or no "nothing there"
presses, and a low rate in the full record (stays per hour).

## Lowered

- **WNC `28:24:FF` ("Axon? (WNC)"):** 14 alerts by Dec 28, 2026, none at a police
  sighting; the one that named itself was a conference room display. MINOR (one
  tick) instead of MAYBE.

## Dropped

- **Wi-Fi fingerprint `0D19C026`:** at all three police places it was a CalAmp
  router (`00:0A:99`), which already alerts by its address (below). On Dec 31,
  2026: 3 of 26 police places, but 10 of 41 passes there without police, and
  samples 14 of 372.

## Checked and kept (the backtester disagreed with a review)

- **CalAmp `00:0A:99`:** police 5 of 25 (3 new), "nothing there" 0, samples
  13 of 268. By place: 3 of 20, and 2 of 41 passes there without police: kept as
  MAYBE.

## The 2.4 GHz plan at highway speed (Dec 24, 2026)

`tools/sched_sim.py`'s model for 1, 2 and 3.5 s passes (a car passed at
highway speed), weighted by where routers sit on the owner's drives (88% on
1 / 6 / 11, ~5% on 3 / 9). Heard at least once:

| Plan | 1 s | 2 s | 3.5 s | on 3 / 9 at 2 s |
|---|---|---|---|---|
| Three-board, now (14 stops x 150 ms) | 0.91 | 0.98 | 1.00 | 0.87 |
| Same stops x 130 ms | 0.91 | 0.98 | 1.00 | 0.87 |
| 1 / 6 / 11 only x 150 ms | 0.91 | 0.96 | 0.98 | 0.49 |
| One-board, before Dec 26 (14 stops x 250 ms, Bluetooth 30 of 120 ms) | 0.80 | 0.94 | 0.99 | 0.66 |
| One-board, 14 stops x 150 ms | 0.82 | 0.96 | 0.99 | 0.75 |
| One-board, 1 / 6 / 11 only x 150 ms | 0.85 | 0.94 | 0.97 | 0.39 |

Neither shorter stops nor fewer channels gain more than a couple of points,
and dropping 3 / 9 halves the odds for routers there. The channel sweep is
not what misses police at highway speed: most misses had nothing police-type
heard at all (5 GHz-only routers on a one-board car, range, devices that
match no signature). No plan change.

### One-board Bluetooth time (Dec 26, 2026)

A board without the Bluetooth helper now listens to Bluetooth 45 ms of every
120 (was 30) with 150 ms Wi-Fi stops (was 250). Same model, heard at least once:

| | before | now |
|---|---|---|
| Bluetooth advertiser once a second, 2 s / 5 s | 0.45 / 0.88 | 0.67 / 0.97 |
| Router on 1 / 6 / 11, 1 s / 2 s | 0.84 / 0.97 | 0.78 / 0.97 |
| Router on 4 or 8, 5 s | 0.87 | 0.78 |
| Router on 6 / 11 while a lead on channel 1 is tracked (up to 10 s), 2 s | 0.95 | 0.83 |

How often Axon gear advertises is not known, so whether this finds more police
has to come from drives.
