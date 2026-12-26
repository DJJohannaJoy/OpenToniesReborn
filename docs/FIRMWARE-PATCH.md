> **Archive / technical background.** Since app version 3.0 you do **not** need this firmware anymore, all fixes are built into the app. See the [main README](../README.md). This page is kept for people who want to patch the firmware itself or read the protocol details. Paths below are relative to the repo root.

# OpenToniesReborn

## Flipper Zero + Toniebox 2: emulated Tonie stops playing after seconds/minutes (fixed)

*Unofficial continuation of [OpenTonies](https://github.com/ElektroGandhi/OpenToniesFlipperZero) by ElektroGandhi. Not affiliated with the original author.*

**Symptom:** A Tonie emulated on a Flipper Zero (NFC-V / ISO 15693 / NXP SLIX-L, e.g. with the OpenTonies app on Momentum firmware) starts playing on a **Toniebox 2**, but the audio **stops after a few seconds to a few minutes**. The Flipper still shows "playing" and keeps running normally.

**Strange clue:** It runs stable (tested 56 min) as long as the Flipper is connected to a PC over USB **and a CLI command is running** (`log debug`, `log error`, `input dump`). On battery, on a power bank, with only the CLI prompt open, or with log level changes done from inside the app, it still breaks.

**Root cause:** The Toniebox polls the tag about every 67 ms during playback. Each poll sends a fixed sequence, and one frame in it, RESET TO READY, sometimes gets lost on the Flipper. The emulated tag then stays in the ISO 15693 *Quiet* state forever, and the box decides the Tonie was removed.

**Fix:** a small change in the firmware's ISO 15693 listener (`patches/0001-…patch`). The emulated tag now recovers from Quiet when the box's RESET TO READY was lost.

> Deutsch: siehe [unten](#deutsch).

---

## The presence loop of the Toniebox 2

Below is what the box sends during playback, recorded on the Flipper with microsecond timestamps by the tracer in `patches/diagnostics/`.

| # | Box sends | Bytes | Expected tag behaviour |
|---|---|---|---|
| 1 | INVENTORY | `26 01 …` | answer with UID |
| 2 | STAY QUIET (addressed) | `22 02 <UID>` | go to *Quiet*, no answer |
| 3 | GET RANDOM ×2 (NXP custom) | `02 B2 04` | answer random number |
| 4 | SET PASSWORD (NXP custom) | `02 B3 04 …` | answer OK |
| 5 | RESET TO READY | `02 26` | answer, go back to *Ready* |

After step 5 the loop starts again with step 1.

See `docs/traces/working-presence-loop.txt`.

## What goes wrong

Right after the Flipper sends a response, its receiver sometimes picks up a junk frame for about 280 µs. The trace shows this as `PARSE_FAIL` or an empty RX. When that junk lands at the moment the box sends **RESET TO READY** (step 5), the reset is lost. The emulated tag stays in *Quiet*.

From then on, stock firmware **ignores every INVENTORY**, because a Quiet tag must not answer inventory. The box keeps trying GET RANDOM and SET PASSWORD, the reset gets lost again, and after a few seconds the box gives up. The music stops. See `docs/traces/stuck-in-quiet.txt`, where INVENTORY is received and no TX follows.

Whether the junk frame collides with the reset depends on a few microseconds of CPU timing. A running USB CLI command shifts that timing, which is why it "fixed" the problem in some setups and not in others.

Response latency was **not** the problem: 99.99 % of the ~121,000 responses went out in under 250 µs, the maximum was 358 µs, and there were zero TX errors.

## The fix

The patch is against `lib/nfc/protocols/iso15693_3/` and has about 15 lines.

- A new flag `quiet_custom_seen` is set when a custom command (≥ 0xA0) arrives while the tag is in Quiet.
- When an INVENTORY arrives while the tag is Quiet **and** that flag is set, the box has already done its unlock sequence (steps 3–4) and is polling again. Its RESET TO READY was lost, so the tag goes back to Ready and answers.
- In the normal loop the RESET always comes before the next INVENTORY, so normal behaviour does not change.

## Status / test results

| Setup | Before | With fix |
|---|---|---|
| Flipper on battery, no cable | stops after seconds to ~18 min | **first run: > 15 min, still playing** (more runs pending) |
| USB + `log debug` / `input dump` | stable | (not needed anymore) |

This README will be updated with longer test runs.

## Quick install (ready-made firmware, no building)

`firmware/f7-update-opentonies-v2/` is the finished update package that runs on our Flipper: Momentum `664695c6` + the fix + the diagnostic tracer (`patches/diagnostics/`). The tracer only writes a small log to `/ext/nfc_trace/` when an emulation ends; it does not change behaviour.

1. Copy the folder `firmware/f7-update-opentonies-v2/` to `/ext/update/` on the SD card (qFlipper file manager or card reader).
2. On the Flipper, go to the home screen (close all apps). Then open *Archive/Browser → update → f7-update-opentonies-v2 → update.fuf → Run in App*, or in the CLI: `update install /ext/update/f7-update-opentonies-v2/update.fuf`.
3. Copy `app/prebuilt/opentonies_reborn.fap` to `/ext/apps/NFC/`.

`firmware.dfu` MD5: `600fe9655feeb9216b9059028393270f`. To go back, install any official Momentum update package the same way.

> Deutsch: Ordner `firmware/f7-update-opentonies-v2/` nach `/ext/update/` kopieren, auf dem Flipper alle Apps schließen und `update.fuf` starten. Danach `app/prebuilt/opentonies_reborn.fap` nach `/ext/apps/NFC/`. Fertig, ohne selbst zu bauen.

## How to use (build it yourself)

1. Get the Momentum firmware source. The fix was developed on Momentum `mntm-dev` with the NFC-V timing PR (commit `664695c6`, "Fix NFC-V timing setting and inventory state" by OndrejMiko). That base already fixes an earlier NFC-V timing/inventory problem.
2. Apply the patch and build the update package:
   ```bash
   git apply patches/0001-nfc-iso15693-recover-from-lost-reset-to-ready.patch
   ./fbt COMPACT=1 DEBUG=0 updater_package
   ```
3. Copy `dist/f7-C/f7-update-*/` to `/ext/update/` on the Flipper and install it from the file browser, or run `update install /ext/update/<dir>/update.fuf` in the CLI.
4. Emulate your Tonie as before.

The fix lives in the generic ISO 15693 listener, so it should also help other readers that use STAY QUIET / RESET TO READY polling.

## The app: OpenToniesReborn

`app/opentonies_reborn/` is the OpenTonies Flipper app by ElektroGandhi, renamed to **OpenToniesReborn** (MIT, original copyright kept, see `app/opentonies_reborn/LICENSE`). It appears on the Flipper under *Apps → NFC → OpenToniesReborn* and installs next to the original app.

- It uses the same data folder `/ext/apps_data/toniekids/` as the original, so your favorites, settings and images keep working.
- Put your Tonie files in `/ext/nfc/Toniebox Figuren/<Series>/<Episode>.nfc`. This is the same folder layout as the community collection [nortakales/flipper-zero-tonies](https://github.com/nortakales/flipper-zero-tonies) (German set: [German/README.md](https://github.com/nortakales/flipper-zero-tonies/blob/master/German/README.md)), so names and pictures line up. Use only files of figures **you own**.
- `app/prebuilt/opentonies_reborn.fap` is built for Momentum (API 87.1, base `664695c6`). Copy it to `/ext/apps/NFC/`. For other firmware versions, build it yourself: copy `app/opentonies_reborn/` to `applications_user/` and run `./fbt fap_opentonies_reborn`.

The app alone does **not** fix the playback stops; that needs the firmware patch above.

**Using the app:**

- **List view** (default): folders and subfolders are shown like in the Flipper NFC app. *OK* opens a folder. *OK* on an episode shows its picture with the full name, and a second *OK* plays it. *Back* goes up one level.
- **Search:** press *Left* on the series list. The Flipper keyboard opens. Type part of a name (umlauts as ae/oe/ue) and confirm. All matching episodes from all folders are listed, and *OK* opens one.
- **Scrolling names:** a name that is too long for the list scrolls through in the selected row (series, folders and search results).
- **Setup:** hold *Back*. *Ansicht* switches between the list and the old picture-per-entry view.

**Pictures:** the repo contains no Tonie pictures (they belong to Boxine). **Easiest on Windows:** plug in the Flipper via USB, close qFlipper and double-click `tools/START_Windows.bat` (needs Python). It installs the app and the pictures. `tools/tonie_bilder.py` fetches them for your own figures and puts them on your Flipper: it reads which `.nfc` files you have, matches them against the community list [tonies-json](https://github.com/toniebox-reverse-engineering/tonies-json), downloads the pictures, converts them to 64x80 and writes them to `/ext/apps_data/toniekids/icons_p/`. Figures without a match get their initials.

```
pip install pillow rapidfuzz pyserial
python tools/tonie_bilder.py              # Flipper on USB (close qFlipper first)
python tools/tonie_bilder.py --sd E:\     # or: SD card in a card reader
```

Existing pictures are skipped; `--neu` overwrites them, `--trocken` only shows the matches. Full guide: [docs/BILDER-TOOL.md](BILDER-TOOL.md).

**Changes compared to the original app:** picture area 64x80. Names that don't fit in 2 lines switch to a small 4x6 font (public domain, from the Momentum examples) with up to 5 lines, so the whole title is readable.

**Pictures:** no pictures are shipped. `tools/` builds them on your own PC for the Tonies on **your** Flipper:

1. Save the file list from the Flipper (`storage.py list "/ext/nfc/Toniebox Figuren"`, `.nfc` lines only) as `<work>/flipper_nfc.txt`, and download [tonies.json](https://github.com/toniebox-reverse-engineering/tonies-json) to `<work>/dl/tonies.json`.
2. Run `python tools/match_images.py <work>` and then `python tools/gen_icons.py <work>`. You need `pillow` and `rapidfuzz`.
3. Copy `<work>/out/icons_p` to `/ext/apps_data/toniekids/icons_p` on the Flipper.

Unmatched episodes get the series picture or the series initials.

## Diagnostics (for your own debugging)

`patches/diagnostics/ottrace-nfc-v-tracer.patch` is a measurement build. It records every RX, TX, callback duration, parse failure and the RX→TX latency histogram into RAM. When emulation stops, it writes them to `/ext/nfc_trace/trace-<tick>.txt`. It contains the fix plus `INV_IGNORED` and `QUIET_RECOV` events, so you can see how often the recovery kicks in.

## What we tried before (so you don't have to)

**📖 The full story:** [docs/HOW-WE-FOUND-IT.md](HOW-WE-FOUND-IT.md) covers every test and how `log debug` / `log error` / `input dump` / `log none` / Ctrl+C led us to a timing problem, plus the measurement firmware that dumps a µs trace to the SD card and what the traces showed. Short version:

- Patched NFC firmware (signal reader and timing tweaks): no improvement, and one full freeze.
- Setting the log level to debug from inside the app (OpenTonies diagnostic builds 1.1–1.4): still breaks, sometimes sooner.
- Power bank or battery instead of a PC: breaks. USB power alone is not the factor.
- Momentum setting "NFC-V Timing" Fast vs Compat: both break.
- Sleep: apps keep the Flipper awake while they run, so sleep is not the factor.
- Only a USB CLI command *running* kept it alive. That led to measuring the protocol itself instead of guessing.

## Credits / License

- Momentum Firmware (GPL-3.0) and the NFC-V timing work by OndrejMiko.
- OpenTonies Flipper app by ElektroGandhi (MIT).
- Prior work on SLIX-L/Tonies on the Flipper: [nortakales/flipper-zero-tonies](https://github.com/nortakales/flipper-zero-tonies), research: [toniebox-reverse-engineering](https://github.com/toniebox-reverse-engineering).
- Found and fixed by **Johanna Joy** together with **Ada** (Claude, Anthropic): Johanna ran every test on the real box and spotted the details, Ada read the firmware and built the tracer and the fix. Openly vibe-coded.

The patches are derived from Momentum firmware and are licensed under **GPL-3.0** (see `LICENSE`). The app in `app/` stays under its original **MIT** license (see `app/opentonies_reborn/LICENSE`).

## Legal

- This repository contains **no Tonie dumps, no audio, no keys and no product images**. It only contains a firmware patch, a diagnostic patch, trace excerpts (protocol bytes, no UIDs) and documentation.
- Use it **only with figures you own** and within the laws that apply to you.
- "Tonie" and "Toniebox" are trademarks of Boxine GmbH. This project is not affiliated with or endorsed by Boxine.

---

## Deutsch

**Problem:** Ein mit dem Flipper Zero emulierter Tonie (OpenTonies, Momentum) startet auf der Toniebox 2. Nach Sekunden bis Minuten **stoppt der Ton**, der Flipper zeigt aber weiter „Spielt“. Stabil lief es nur am PC mit laufendem CLI-Befehl wie `log debug`.

**Ursache:** Während der Wiedergabe prüft die Box etwa alle 67 ms, ob der Tonie noch da ist. Sie schickt dabei zuerst „sei still“ (STAY QUIET), dann Passwort-Befehle und zuletzt „wach wieder auf“ (RESET TO READY). Direkt nach jeder eigenen Antwort fängt der Flipper kurz Störsignale auf. Fällt das genau auf das „wach wieder auf“, geht es verloren. Der emulierte Tonie bleibt dann für immer still, und die Box stoppt den Ton.

**Wie wir es gefunden haben:** Am PC lief es stabil, solange in der Flipper-Lab-Konsole `log debug`, `log error` oder `input dump` lief. Nach Strg+C hing es nach Sekunden. Damit war klar: Es ist ein Timing-Problem. Eine Mess-Firmware hat jedes NFC-Paket mit µs-Zeitstempel aufgezeichnet und beim Stopp auf die SD-Karte geschrieben. Darin war das verlorene „wach wieder auf“ zu sehen. Die ganze Geschichte mit allen Tests: [docs/HOW-WE-FOUND-IT.md](HOW-WE-FOUND-IT.md).

**Lösung:** Der Patch in `patches/` sorgt dafür, dass der Tonie selbst wieder aufwacht, wenn die Box nach den Passwort-Befehlen erneut nach ihm fragt. Im normalen Ablauf ändert sich nichts.

**App:** In `app/` liegt die App **OpenToniesReborn**, eine umbenannte Version der OpenTonies-App von ElektroGandhi (MIT). Auf dem Flipper findest du sie unter *Apps → NFC → OpenToniesReborn*. Sie nutzt denselben Datenordner wie das Original, deine Favoriten und Bilder bleiben also erhalten. Die Tonie-Dateien gehören nach `/ext/nfc/Toniebox Figuren/<Serie>/<Folge>.nfc`. Das ist dieselbe Ordnerstruktur wie in der Community-Sammlung [nortakales/flipper-zero-tonies](https://github.com/nortakales/flipper-zero-tonies) (deutsche Liste: [German/README.md](https://github.com/nortakales/flipper-zero-tonies/blob/master/German/README.md)). Nur Dateien von Figuren nutzen, die dir gehören. Die fertige Datei `app/prebuilt/opentonies_reborn.fap` kommt nach `/ext/apps/NFC/`. Die Firmware-Korrektur braucht es trotzdem.

**Bedienung:**

- **Liste** (Standard): Ordner und Unterordner wie in der NFC-App. *OK* auf eine Folge zeigt ihr Bild mit ganzem Namen, ein zweites *OK* spielt sie ab. *Zurück* geht eine Ebene hoch.
- **Suche:** auf der Serienliste *Links* drücken, dann kommt die Tastatur. Einen Teil des Namens tippen (Umlaute als ae/oe/ue). Die Treffer aus allen Ordnern erscheinen als Liste.
- **Laufschrift:** Ist ein Name in der Liste zu lang, läuft er in der markierten Zeile als Laufschrift durch (Serien, Ordner und Suchtreffer).
- **Bilder, am einfachsten:** Flipper per USB anstecken, qFlipper schließen und `tools/START_Windows.bat` doppelklicken (Python muss installiert sein). Das spielt App und Bilder drauf.
- **Bilder, von Hand:** `tools/tonie_bilder.py` lädt die Bilder zu deinen Tonies und spielt sie auf den Flipper (USB-Kabel, qFlipper vorher schließen): `pip install pillow rapidfuzz pyserial`, dann `python tools/tonie_bilder.py`. Mit SD-Karte im Kartenleser: `python tools/tonie_bilder.py --sd E:\`. Die Bilder gehören Boxine und liegen deshalb nicht im Repo. Ausführliche Anleitung: [docs/BILDER-TOOL.md](BILDER-TOOL.md).
- **Setup:** *Zurück* lange drücken. Unter *Ansicht* kannst du zwischen Liste und Bildern wechseln.

**Anleitung:** siehe „How to use“ oben. Patch auf die Momentum-Quellen anwenden, mit `fbt` bauen und das Update-Paket auf den Flipper spielen.

**Rechtliches:** Hier liegen keine Tonie-Dateien, kein Audio, keine Schlüssel und keine Produktbilder. Nur mit eigenen Figuren nutzen. „Tonie“ und „Toniebox“ sind Marken der Boxine GmbH; dieses Projekt steht in keiner Verbindung zu Boxine.

**Gefunden und gelöst** von Johanna Joy zusammen mit Ada (Claude): Johanna hat jeden Test an der echten Box gemacht und die entscheidenden Details bemerkt, Ada hat die Firmware gelesen, die Messung gebaut und den Fix geschrieben.
