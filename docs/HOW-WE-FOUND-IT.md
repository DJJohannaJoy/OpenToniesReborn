# How we found it: the full debugging story

This is the complete path from "the Tonie stops after a few minutes" to the fix. It includes the dead ends, because they are useful information too. If you are debugging a similar NFC-V/ISO 15693 problem on the Flipper Zero, this should save you days.

Setup for all tests: Flipper Zero with Momentum firmware, OpenTonies app (and our diagnostic variants), Toniebox 2, the same saved copy of one of our own figures for every comparison, and the NFC-V auto-timer switched off.

> Deutsch: Eine Kurzfassung steht [unten](#kurzfassung-auf-deutsch).

---

## 1. The symptom

- The Toniebox 2 starts playing the emulated Tonie normally.
- After **a few seconds up to ~18 minutes** the audio stops. The duration varies randomly from run to run.
- The Flipper keeps showing "playing". The app is not frozen. Our heartbeat logs prove the main loop keeps running after the audio stops.

## 2. Two different bugs

There were actually **two** problems:

1. **Bug 1** is already fixed in Momentum by commit `664695c6`, "Fix NFC-V timing setting and inventory state" by OndrejMiko (Momentum PR #566). On the older release `mntm-012`, emulation broke much faster. `664695c6` is the base for everything below.
2. **Bug 2** is the lost RESET TO READY described in the README. It still happened on `664695c6`, and it is what this repository fixes.

## 3. Things that did NOT help

We tested each of these on purpose. None of them made playback stable on battery:

| Tried | Result |
|---|---|
| Flipper on battery | stops |
| Flipper on a power bank (USB power, no PC) | stops |
| Flipper plugged into the PC, but no console open | stops |
| Momentum setting *NFC-V Timing* = Fast (default) | stops |
| Momentum setting *NFC-V Timing* = Compat | stops (31.8 s in our run) |
| Sleep mode | not a factor: the loader keeps the Flipper awake while OpenTonies runs |
| Auto-off timer | was off in all runs |
| Patched NFC receive path (parser buffer checks, DMA flags, end-of-frame handling) | no improvement, and one full freeze |
| Running a CLI shell *inside* the Flipper (diagnostic apps V2/V3, internal pipe, no PC) | stops |
| Windows serial connection with DTR/RTS set and continuous reading | stops |
| Setting the log level to Debug or Error from inside the app, with an in-app log receiver and a 100 ms thread (OpenTonies Log Debug 1.1–1.3, Log Error 1.4) | stops (e.g. after 2–3 min, or 55 s) |

## 4. The strange clue: `log debug` keeps it alive

With the Flipper connected to the PC and **`log debug` running in the Flipper Lab browser console**, the Tonie played stably, **56 minutes**, until the end of the Tonie.

Then we split this stable state into its parts, one change at a time:

| State on the PC (Flipper Lab console) | Result |
|---|---|
| `log debug` running | stable (several runs, up to 56 min) |
| `log error` running | stable (~15 min, and **not a single log message** appeared) |
| `input dump` running (no logging at all) | stable (~10 min) |
| `log none` running | 1 of 2 runs stopped after seconds, the other one was stable |
| Press **Ctrl+C** (prompt open, cable still in) | **stops a few seconds later** (seen 3+ times) |
| Quickly start `log ...` again after Ctrl+C | keeps playing |

What this told us:

- The log level does not matter, and log messages don't either (`log error` printed nothing and was still stable).
- Power and the USB cable alone don't matter.
- What mattered was **a CLI command actively running over USB**. It doesn't even need to be a logging command (`input dump` works too).
- But no part of the Flipper firmware checks "is a command running?" in the NFC code. We checked: nothing in the NFC path reads the log level. So the command could not be the *cause*. It had to change something indirectly: **CPU timing**.
- The `log none` result (sometimes stable, sometimes not) fit that perfectly: a timing effect, not an on/off switch.

So the question became: **what exactly does the Toniebox 2 send, and what does the Flipper answer, at the moment it breaks?** Reading code would not answer that. We had to measure it on the device.

## 5. Measuring: the OTTRACE firmware

We built a measurement firmware on top of `664695c6` (`patches/diagnostics/ottrace-nfc-v-tracer.patch`):

- It records inside the NFC listener, in RAM: field on/off, every received frame (length, flags, command), how long the callback took, every response, and the **latency from receive to transmit start in µs** (DWT cycle counter, 64 MHz). It also counts parser failures and SOF transmissions.
- It keeps the **first 200 and the last 800 events** in a ring buffer.
- When the emulation stops, it **dumps everything to `/ext/nfc_trace/trace-<tick>.txt`** on the SD card. During playback nothing is written to the SD card, so the measurement itself barely disturbs the timing.

Then we used diagnostic app **V1.1**: during playback, any arrow key writes a marker (`USER_AUDIO_STOP_MARKER`) with a timestamp. We pressed it the moment the audio stopped, so the trace can be lined up with what we heard.

Side note: in portrait mode the Flipper rotates the keys too. Our first marker only listened to "Up" and never fired, so V1.1 reacts to every arrow key.

Interesting detail: with the tracer active, the run lasted much longer before hanging (the extra work in the NFC thread shifted the timing again), but it still hung. That gave us one trace with a long stable part **and** the moment of failure.

## 6. What the traces showed

**Latency was not the problem.** Of ~121,000 responses, 99.99 % went out in under 250 µs, the maximum was 358 µs, and there were zero TX errors.

**The Toniebox 2 presence loop** (about every 67 ms during playback):

1. `26 01` INVENTORY → tag answers with UID
2. `22 02 <UID>` STAY QUIET (addressed) → tag goes to *Quiet*, no answer (correct per ISO 15693)
3. `02 B2 04` NXP GET RANDOM ×2 → answered
4. `02 B3 04 …` NXP SET PASSWORD → answered OK
5. `02 26` RESET TO READY → answered, tag back to *Ready*
6. repeat

**At the moment of the hang:** right after the Flipper answered SET PASSWORD (step 4), the receiver reported a **PARSE_FAIL about 280 µs later**. The box's RESET TO READY (step 5) was **lost**. The emulated tag stayed in *Quiet*. From then on it **ignored every INVENTORY**: the callback ran for 47 µs and nothing was sent. The box kept trying GET RANDOM and SET PASSWORD, but the reset got lost again. After a few seconds the box gave up, and the music stopped. The Flipper still showed "playing".

**The root cause:** right after each of its own transmissions, the Flipper's receiver picks up junk for ~280 µs (an empty RX or a PARSE_FAIL). If the box's RESET TO READY lands exactly in that window, it is lost. Whether that happens depends on a few microseconds of CPU timing. That is why a running USB command (or the tracer) changed the result. The stock listener has **no way out of Quiet** without that reset, so a single lost frame blocks the tag for good.

## 7. The fix

`patches/0001-nfc-iso15693-recover-from-lost-reset-to-ready.patch`, about 15 lines in `lib/nfc/protocols/iso15693_3/`:

- A flag `quiet_custom_seen` is set when a custom command (≥ 0xA0, e.g. GET RANDOM or SET PASSWORD) arrives while the tag is *Quiet*.
- If an INVENTORY arrives while the tag is *Quiet* **and** that flag is set, the box has already done its unlock steps and is polling again. Its RESET TO READY was lost, so the tag goes back to *Ready* and answers.
- The flag is cleared on STAY QUIET, RESET TO READY and listener start.
- In the normal loop the reset always comes before the next INVENTORY, so normal behaviour does not change.

The diagnostic build also logs `INV_IGNORED` and `QUIET_RECOV` events and counts them in the trace header (`inv_ignored`, `quiet_recover`), so you can see how often the recovery kicks in.

## 8. Result

With the fix: Flipper **on battery, no cable**, same Tonie. Before, every battery run stopped after seconds to a few minutes (worst case ~18 min). With the fix it kept playing well past that mark, and we consider it solved. Since then we have used it normally.

## 9. Lessons, if you debug something similar

- **Write down the full combination for every run:** firmware MD5, app file, the same test file, power source, console state, and when the audio started and stopped. Change one thing at a time.
- **Separate "audio stopped", "screen shows playing" and "app alive".** They are three different observations.
- **Don't trust a single run.** Durations varied from seconds to 30 minutes, so a single "it worked" means little.
- **If something unrelated (like a running CLI command) "fixes" it, think timing.**
- **Measure on the device with µs timestamps** and dump to SD only after the run, so the measurement disturbs as little as possible.

## Credits

Found by **Johanna Joy** together with **Ada** (Claude, Anthropic). Johanna ran every test on the real box, timed the dropouts by ear, and spotted the decisive details: Ctrl+C stops it after seconds, `log none` behaves differently, and there are two separate bugs. Ada read the firmware, built the diagnostic apps, the tracer and the fix.

---

## Kurzfassung auf Deutsch

1. **Problem:** Der emulierte Tonie stoppt auf der Toniebox 2 nach Sekunden bis Minuten. Der Flipper zeigt weiter „Spielt“.
2. **Zwei Fehler:** Fehler 1 behebt Momentum schon in `664695c6` („Fix NFC-V timing setting and inventory state“). Fehler 2 behebt dieses Repo.
3. **Nichts davon half:** Akku, Powerbank, Kabel ohne Konsole, NFC-V Timing Fast oder Compat, Schlafmodus, Patches am Empfang, eine Konsole im Flipper selbst, die Logstufe aus der App heraus setzen.
4. **Die Spur:** Am PC mit laufendem `log debug` in der Flipper-Lab-Konsole lief der Tonie stabil (56 min). Wir haben das Stück für Stück zerlegt. `log error` war stabil, obwohl keine einzige Meldung kam. `input dump` (ganz ohne Logging) war ebenfalls stabil. `log none` war mal stabil und mal nicht. Nach Strg+C hing es nach wenigen Sekunden. Das hieß: Nicht das Logging hilft, sondern irgendein laufender Befehl, und zwar über das **Timing**.
5. **Messen:** Wir haben eine Mess-Firmware gebaut. Sie zeichnet jedes NFC-Paket mit µs-Zeitstempel im RAM auf und schreibt beim Stopp alles nach `/ext/nfc_trace/`. Dazu kam eine Diagnose-App, in der jede Pfeiltaste den Moment markiert, an dem der Ton weg ist.
6. **Ergebnis:** Die Box fragt alle 67 ms nach dem Tonie und sagt am Ende jeder Abfrage „wach wieder auf“ (RESET TO READY). Direkt nach seiner eigenen Antwort fängt der Flipper ~280 µs lang Störsignale auf. Trifft das „wach wieder auf“ genau in dieses Fenster, geht es verloren. Der Tonie bleibt dann für immer „still“, und die Box hört auf.
7. **Fix:** Fragt die Box nach den Passwort-Befehlen erneut nach dem Tonie, wacht der emulierte Tonie selbst auf. Im normalen Ablauf ändert sich nichts.
8. **Seitdem** läuft es auf Akku ohne Abbruch.
