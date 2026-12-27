# Notes from a Toniebox that polls with SELECT

These are measurements from a second Toniebox, made with the firmware route (Momentum `664695c6` plus the patches in [`patches/`](../patches)), before app 3.0 existed. This box talks to the tag differently from the loop described in [FIRMWARE-PATCH.md](FIRMWARE-PATCH.md). It needed four more firmware changes before an emulated Tonie played without drop-outs. They are patches `0003` to `0006`.

The app's own engine (3.0 and later) has **not** been tested on this box. The section [For the app](#for-the-app) lists what may carry over.

## Setup

| | |
|---|---|
| Flipper | Flipper Zero, Momentum at commit `664695c6` (NFC-V timing PR #566) |
| Momentum setting | "NFC-V Timing" = `Compat`. `Fast` was not tried with the final patch set |
| Tag file | NXP SLIX-L Tonie, privacy mode off |
| Toniebox | model and firmware version not recorded |
| Measurement | the tracer from `patches/diagnostics/`, extended to count for every reply whether the box's next request showed that it was heard |

## What this box sends

**Detection** (box sees a new tag):

| Box sends | Bytes | Tag |
|---|---|---|
| INVENTORY, up to 11 times, 6 ms apart | `26 01 …` | answers |
| GET RANDOM | `02 B2 04` | answers |
| SET PASSWORD | `02 B3 04 …` | the box tries two passwords, the second one matched this file |
| INVENTORY with 16 slots, slots 6 ms apart | `06 01 …`, then one lone EOF per slot | answers in its slot |
| SELECT (addressed) | `22 25 <UID>` | answers |

If all 11 inventories stay unanswered (a tag in privacy mode), the box sends GET RANDOM and SET PASSWORD anyway.

**Read** (once, right after detection):

| Box sends | Bytes | Tag |
|---|---|---|
| GET SYSTEM INFORMATION (addressed) | `22 2B <UID>` | answers, 17 bytes |
| READ SINGLE BLOCK 0 to 7 (addressed), 10 ms apart | `22 20 <UID> <n>` | answers, 7 bytes each |

**Presence loop** (during playback, about every 135 ms):

| # | Box sends | Bytes | Tag |
|---|---|---|---|
| 1 | RESET TO READY | `02 26` | answers |
| 2 | SELECT (addressed) | `22 25 <UID>` | answers |
| 3 | STAY QUIET (addressed) | `22 02 <UID>` | goes quiet, no answer |
| 4 | INVENTORY, 11 times | `26 01 …` | **must stay silent** |

One answer to an inventory in step 4 makes the box drop the tag and start detection again. That is the opposite of the loop in FIRMWARE-PATCH.md, where the inventory is the request the tag has to answer.

## What went wrong, and the patch for each

### 1. A lost STAY QUIET ends playback (`0003`)

Right after the Flipper sends its SELECT reply, the box's STAY QUIET sometimes is not decoded. The tag is then still *Selected*, answers the next inventory, and the box restarts detection. The audio cuts out for a few seconds each time.

`0003` makes a Selected tag ignore inventory, the same as a Quiet one. RESET TO READY, which this box sends at the start of every loop, ends that state.

### 2. Long replies were rejected (`0004`)

The box accepted 3-byte replies but only about half of the 7-byte block replies and 17-byte system info replies. It asked for system info twice in every cycle and gave up on block 0.

The cause is the same rounding problem that the app's `EXACT` mode fixes. A simulation of the firmware's signal player showed three errors that all make the signal run long:

- the timer tick of 15.625 ns is stored as 1562 units of 10 ps, so everything plays 0.032 % slow
- a rounding remainder below minus half a tick is never corrected
- when two periods of the same level are merged at a signal boundary, one tick is lost

Over a 17-byte reply the stock code ends 67 timer ticks (1.05 µs) late. That is 0.44 of a subcarrier cycle. With `0004` the simulated error is 1.2 ticks (0.02 µs).

`0004` fixes the two rounding errors in `lib/digital_signal/digital_sequence.c` and compensates the tick size in the ISO 15693 signal preset. `digital_sequence.c` is shared with other NFC emulation; only NFC-V was tested.

### 3. The reply came too early (`0005`)

The firmware transmits as soon as the reply is encoded. A real tag starts its reply 320.9 µs after the end of the request, and its SOF begins with 56.6 µs without subcarrier. The Flipper's sequence starts with the first subcarrier pulse, so that pulse is due about 377 µs after the request.

`0005` takes a timestamp in the sampling interrupt when the EOF is seen and waits a fixed 335 µs from there before transmitting. A lone EOF (slot marker of a 16-slot inventory) gets a 19 µs correction, because it is sampled at a later point.

| Wait after EOF | Result on this box |
|---|---|
| 278, 290 µs | long replies mostly rejected |
| 335 µs | plain inventory reply accepted in 218 of 219 cases |
| 315 to 355 µs | built into the test firmware as fallbacks, not used in the final runs |

The 278/290 µs runs were made before `0004`, so the comparison is not clean.

### 4. Detection never finished at full reply strength (`0006`)

With the chip's default load modulation (`PT_MOD = 0x0F`) the box heard the plain inventory reply but none of the replies to its 16-slot inventory (0 of 210), and never reached SELECT. With `0x8F` (a higher modulated resistance, which in our reading of the ST25R3916 register description means weaker modulation) detection finished.

| `PT_MOD` | Result (before `0004`, runs of 40 to 140 s) |
|---|---|
| `0F` (default) | stuck in detection |
| `8F` | detection works, playback with some drop-outs |
| `BF` | similar to `8F` |
| `8C`, `8A` | similar to `8F` |
| `DF` | detected, but the tag was never read completely |
| `88` | nothing heard |
| `4F`, `4C`, `BC`, `CA` | stuck in detection |

Results of repeated runs at the same value varied a lot, so this table only separates "works" from "does not".

## Result

With `0001` to `0006` and the tracer on top: the box found the tag at the first or second attempt, read system info and the blocks without a retry, and two playback runs of 83 s and 89 s had 328 and 361 presence cycles and no failed cycle. Before `0004`, with otherwise the same build, playback still cut out now and then and some runs never got past detection.

## What is not proven

- `0001` to `0006` without the tracer compile for Momentum `664695c6`, but that exact build has not been run on the box. The tested build had the tracer on top, with the same delay and `PT_MOD` values.
- `0006` was never tested together with `0004` at the default strength. It may be that exact timing alone is enough and the reduced strength is not needed.
- `0005` was only tested at 335 µs together with `0004`.
- One box, one Tonie file.

## For the app

Not tested, only what the measurements suggest:

- The check from `0003` is a few lines in the listener's inventory path and should apply the same way to `engine/vendor/iso15693_3_listener_i.inc`. A box that polls this way will drop the tag whenever a STAY QUIET is lost.
- The app sends its `EXACT` reply as soon as the firmware's block timer has run out. If a box rejects long replies even with `EXACT`, the reply start time (section 3) is the next thing to measure.
- `PT_MOD` is written by the firmware when the listener starts, so the app cannot change it without more work.

## Testing without touching the Flipper

With the Flipper lying on the box and connected over USB, the CLI can start and stop playback, so many settings can be compared in a row without moving it:

```
input send ok press
input send ok short
input send ok release
```

`back` instead of `ok` stops playback. Check between runs that the box has not gone to sleep; one batch of our results was lost that way.
