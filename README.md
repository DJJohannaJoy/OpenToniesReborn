# OpenToniesReborn

**Play your own Tonies on a Toniebox 2 with a Flipper Zero. One app, no custom firmware build needed.**

*Deutsch: [siehe unten](#deutsch).*

![Tonie list, clear message when no files are found, log folder](docs/screens.png)

## Why this app?

- **Playback keeps going.** On a Toniebox 2, emulated Tonies often stop after seconds or minutes. We measured why ([full story](docs/HOW-WE-FOUND-IT.md)) and fixed it.
- **No special firmware.** Since version 3.0 all fixes are inside the app. It runs on the normal Momentum release `mntm-012`.
- **Made for picking a Tonie, not a file.** Pictures, series folders, favorites, search and big text.
- **Sets itself up.** It creates its folder, sorts loose Tonie files and copies in Tonies you saved with the normal NFC app. Your originals stay where they are.
- **Tells you what is wrong.** If no Tonies are found, it says so and shows where the files belong.
- **Logs you can share.** After each playback, a small file shows what the box asked and what was answered. No UID and no Tonie names in it.
- **Auto timer**, so the Flipper does not emulate all night, and optional LED.
- **Free and open source**, including every measurement and test.

## Install

You need a Flipper Zero with an SD card and [Momentum firmware](https://momentum-fw.dev) `mntm-012`.

1. Download [`opentonies_reborn.fap`](https://github.com/DJJohannaJoy/OpenToniesReborn/raw/main/app/prebuilt/opentonies_reborn.fap).
2. Copy it to `apps/NFC/` on the SD card, for example with qFlipper. Replace the old version if there is one.
3. On the Flipper, open **Apps → NFC → OpenToniesReborn**.

**Your Tonie files** go here (use only figures you own):

```
SD card/nfc/Toniebox Figuren/<Series>/<Name>.nfc
```

Example: `nfc/Toniebox Figuren/Paw Patrol/Chase.nfc`. The app creates `Toniebox Figuren` for you.

**Pictures (optional):** on Windows, double-click `tools/START_Windows.bat`. It installs the app and loads the pictures for your Tonies. Details: [docs/BILDER-TOOL.md](docs/BILDER-TOOL.md).

## Use

| Button | In the Tonie list |
|---|---|
| Up / Down | choose |
| OK | open the series, then the Tonie, then play |
| Left | search |
| Right | menu |
| Hold OK | favorite |
| Back | go back, or stop playback |

Start a Tonie, then lay the Flipper flat on the box.

**Menu → Signal** is the first entry. `EXACT` is the default and you normally do not have to change it. If playback does not start, try `NORMAL` and please tell us which one worked.

## Status and known problems

We would rather tell you what is not proven yet.

| Topic | Status |
|---|---|
| Playback stops after seconds or minutes | **Fixed.** Tested on a Toniebox 2 (`ALY-SX-VXX - 1.6.28`) with unmodified Momentum `mntm-012` |
| Playback does not start at all on some boxes | **Fix included, not yet confirmed with this app on such a box.** Our own boxes never had this problem. oddo93 confirmed on his Toniebox 2, with his own build, that problems 2 and 3 below both have to be fixed. See [#274](https://github.com/nortakales/flipper-zero-tonies/issues/274). Please test! |
| Other firmware (official, Unleashed, RogueMaster) | Not tested. The ready-made file is built for Momentum API 87.1. For others you have to build it yourself |
| Toniebox 1 | Not tested with 3.0 |
| Tonies in other subfolders of `nfc/` | Not found automatically. Move them to `nfc/Toniebox Figuren/<Series>/` |
| Back takes up to 10 seconds during playback | Only with our **old** measurement firmware, which writes a long log. Install the normal Momentum release |
| Bluetooth phone remote | Experimental, off by default |
| Picture tool guide | Mostly in German |

**Something does not work?** Open an [issue](https://github.com/DJJohannaJoy/OpenToniesReborn/issues) and add:

- your Toniebox version and the country you bought it in
- your Flipper firmware version
- the file `SD card/apps_data/toniekids/box-log.txt` (written when you stop playback, **Menu → Logs** must be ON)

## What was wrong?

Three separate problems in how the Flipper firmware answers a Toniebox 2:

1. **Playback stops.** The box sends "be quiet", then "wake up" about every 67 ms. The "wake up" sometimes gets lost, and the emulated tag stays silent forever. The app now wakes up by itself when the box asks again.
2. **Playback does not start.** Some boxes say "be quiet" first and then ask this tag for its data. A real tag still answers. The firmware checks that condition the wrong way round and stays silent. In one user's logs the box asked almost 500 times without an answer.
3. **Inexact signal timing.** Rounding errors shift long answers by up to 1.2 µs. The app creates the signal itself, with less than 0.02 µs error in our simulation. On oddo93's Toniebox 2, playback only started once the timing was corrected too (6 of 6 runs, with his own build). That is why `EXACT` is the default. You can switch it off in the menu.

Technical details and firmware patches: [docs/FIRMWARE-PATCH.md](docs/FIRMWARE-PATCH.md) and [`patches/`](patches).

## Build it yourself

Copy `app/opentonies_reborn/` to `applications_user/` in the Momentum source and run:

```bash
./fbt fap_opentonies_reborn
```

## Credits and license

- Found, tested and built by **Johanna Joy** together with **Ada** (Claude, Anthropic). Openly vibe-coded.
- Based on [OpenTonies](https://github.com/ElektroGandhi/OpenToniesFlipperZero) by ElektroGandhi (MIT). Unofficial continuation, not affiliated.
- `app/opentonies_reborn/engine/` is based on Momentum firmware and uses sources prepared by [kamilio/flipper-zero-tonies-emulator](https://github.com/kamilio/flipper-zero-tonies-emulator), who had the idea of putting the listener into an app (GPL-3.0).
- Thanks to **hunt4642** for the log files and **oddo93** for pointing at the signal timing and confirming both start problems independently.

The original app code is MIT (see `app/opentonies_reborn/LICENSE`). The engine and the patches are GPL-3.0, so the finished app as a whole is distributed under **GPL-3.0** (see `LICENSE`).

## Legal

This repository contains no Tonie dumps, no audio and no product pictures. Use it only with figures you own and within the laws that apply to you. "Tonie" and "Toniebox" are trademarks of Boxine GmbH. This project is not affiliated with or endorsed by Boxine.

---

## Deutsch

**Eigene Tonies mit dem Flipper Zero auf der Toniebox 2 abspielen. Eine App, keine Spezial-Firmware.**

**Vorteile:** Die Musik läuft durch statt nach Minuten abzubrechen. Alle Korrekturen stecken in der App, das normale Momentum `mntm-012` reicht. Auswahl mit Bildern, Serien, Favoriten und Suche. Die App legt ihren Ordner selbst an, sortiert lose Dateien ein und sagt, wenn etwas fehlt.

**Installieren:**

1. [`opentonies_reborn.fap`](https://github.com/DJJohannaJoy/OpenToniesReborn/raw/main/app/prebuilt/opentonies_reborn.fap) herunterladen.
2. Auf der SD-Karte nach `apps/NFC/` kopieren.
3. Auf dem Flipper **Apps → NFC → OpenToniesReborn** öffnen.

Tonie-Dateien gehören nach `nfc/Toniebox Figuren/<Serie>/<Name>.nfc`. Nur Figuren nutzen, die dir gehören.

**Bedienung:** links = Suche, rechts = Menü, OK = öffnen und abspielen, OK halten = Favorit, Zurück = Stopp. Das **Signal** ganz oben im Menü steht auf `EXACT` und kann so bleiben. Startet die Musik nicht, `NORMAL` probieren und uns Bescheid geben.

**Noch offen:** Bei manchen Boxen startet die Musik gar nicht. Eine Korrektur dafür ist drin, aber mit dieser App auf so einer Box noch nicht bestätigt. Andere Firmware als Momentum und die Toniebox 1 sind mit 3.0 nicht getestet.
