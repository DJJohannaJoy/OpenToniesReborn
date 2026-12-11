# Tonie-Bilder für OpenToniesReborn

> English summary [below](#english).

Im Repo liegen **keine Tonie-Bilder**. Die Bilder gehören Boxine (tonies®) und dürfen hier nicht weiterverbreitet werden. Damit die App trotzdem Bilder zeigt, gibt es das Tool `tools/tonie_bilder.py`. Es holt die Bilder **für deine eigenen Figuren** und spielt sie auf deinen Flipper.

## Einfachster Weg (Windows, Doppelklick)

1. **Python installieren** (einmalig): <https://www.python.org/downloads/>, gelben Knopf „Download Python“ klicken, die Datei starten und durchklicken.
2. **Dieses Repo herunterladen:** <https://github.com/DJJohannaJoy/OpenToniesReborn/archive/refs/heads/main.zip>. Die Datei `OpenToniesReborn-main.zip` landet in deinem Ordner **Downloads**. Rechtsklick darauf, **Alle extrahieren**, **Extrahieren**.
3. **Flipper per USB-Kabel** an den PC stecken. **qFlipper und Flipper Lab schließen.**
4. Im neuen Ordner **`OpenToniesReborn-main`** den Ordner **`tools`** öffnen und **`START_Windows.bat`** doppelklicken. Der Pfad ist also `Downloads\OpenToniesReborn-main\OpenToniesReborn-main\tools\START_Windows.bat` (der Ordnername kommt beim Entpacken oft doppelt vor).

Das Skript installiert die nötigen Python-Pakete, spielt die App auf den Flipper (`/ext/apps/NFC/`) und lädt dann die Bilder zu deinen Tonies. Am Ende steht „FERTIG“. Danach die App auf dem Flipper neu starten.

Wenn Windows beim Doppelklick „Der Computer wurde durch Windows geschützt“ zeigt: **Weitere Informationen**, dann **Trotzdem ausführen**.

Die Firmware-Korrektur gegen das Abbrechen der Wiedergabe ist ein eigener Schritt, siehe README.

## Was das Tool macht

Das Tool läuft auf deinem **PC** (Windows, Mac oder Linux), **nicht auf dem Flipper**. Der Flipper ist nur das Ziel.

1. **Tonies auf dem Flipper lesen:** Es schaut nach, welche `.nfc`-Dateien unter `/ext/nfc/Toniebox Figuren/` liegen, also `Serie/Folge.nfc` und `Serie/Unterordner/Folge.nfc`.
2. **Tonie-Liste laden:** Es lädt die Community-Liste [tonies-json](https://github.com/toniebox-reverse-engineering/tonies-json). Darin stehen für jeden Tonie Serie, Titel und ein Link zum Produktbild. Die Liste wird eine Woche lang zwischengespeichert.
3. **Zuordnen:** Für jede Datei sucht es per unscharfem Namensvergleich das passende Bild. Umlaute als ae/oe/ue sind kein Problem.
   - **Bild:** die genaue Folge wurde gefunden.
   - **Serienbild:** nur die Serie wurde erkannt, also kommt ein Bild aus dieser Serie.
   - **Initialen:** nichts gefunden. Dann zeichnet es einen Rahmen mit den Anfangsbuchstaben (z. B. „PP“ für Paw Patrol).
4. **Bilder laden und umwandeln:** Die Bilder kommen direkt von den Tonies-Servern. Das Tool schneidet sie zu, verkleinert sie auf **64×80 Pixel** und macht daraus Schwarzweiß mit Umriss und Atkinson-Dithering. So sehen sie auf dem Flipper-Display gut aus.
5. **Auf den Flipper schreiben:** nach `/ext/apps_data/toniekids/icons_p/<Serie>/<Folge>.fxbm`. Dazu kommt für jeden Ordner ein `_series.fxbm`, das ist das Bild, das die App für Serien und Ordner zeigt.

Die App nutzt denselben Datenordner wie die Original-App OpenTonies. Bilder, die schon da sind, funktionieren also in beiden Apps.

## Was du brauchst

- Python 3 auf dem PC (<https://www.python.org/downloads/>, beim Installieren „Add Python to PATH“ anhaken)
- einmalig die Pakete:
  ```
  pip install pillow rapidfuzz pyserial
  ```

## Starten

### Variante A: Flipper per USB-Kabel (am einfachsten)

1. Flipper per USB an den PC hängen und einschalten. Die App muss **nicht** laufen.
2. **qFlipper und Flipper Lab im Browser schließen.** Sonst ist der USB-Anschluss belegt.
3. Eingabeaufforderung im Ordner `tools` öffnen und:
   ```
   python tonie_bilder.py
   ```
   Das Tool findet den Flipper selbst. Falls nicht, gib den Port an, z. B. `python tonie_bilder.py --port COM5`.

### Variante B: SD-Karte im Kartenleser

```
python tonie_bilder.py --sd E:\
```
`E:\` durch den Laufwerksbuchstaben der SD-Karte ersetzen.

### Variante C: nur einen Ordner auf dem PC erzeugen

Dafür brauchst du eine Textdatei mit den Pfaden deiner Tonies, eine Zeile pro Datei, z. B. `/ext/nfc/Toniebox Figuren/Janosch/Janosch - Oh, wie schoen ist Panama.nfc`:
```
python tonie_bilder.py --liste meine_tonies.txt --out bilder
```
Den Inhalt von `bilder` kopierst du dann mit qFlipper nach `/ext/apps_data/toniekids/icons_p/`.

Danach die App neu starten.

## Schalter

| Schalter | Wirkung |
|---|---|
| `--port COM5` | Flipper-Port von Hand angeben |
| `--sd E:\` | SD-Karte statt USB |
| `--out ORDNER` | nur in einen Ordner auf dem PC schreiben |
| `--liste DATEI` | Liste der Tonie-Pfade (für `--out`) |
| `--trocken` | nur anzeigen, welche Bilder gefunden werden, nichts schreiben |
| `--neu` | vorhandene Bilder überschreiben. Ohne den Schalter werden sie übersprungen, ein zweiter Lauf schreibt also nur neue Tonies. |

Tipp: Erst mit `--trocken` schauen, was gefunden wird. In der Ausgabe heißt `OK` genaues Bild, `SERIE` Serienbild und `---` Initialen.

## Wenn etwas nicht klappt

- **„Kein Flipper gefunden“:** Kabel prüfen (manche Kabel laden nur), qFlipper schließen, oder `--port` angeben. Im Geräte-Manager steht der Flipper unter „Anschlüsse (COM & LPT)“.
- **„Flipper antwortet nicht“:** Ein anderes Programm nutzt den Port. qFlipper oder Flipper Lab schließen, Flipper kurz ab- und wieder anstecken. Sonst Variante B nehmen.
- **Ein Bild ist falsch oder fehlt:** Die Zuordnung geht über den Dateinamen. Passt der Name sehr anders als bei tonies, findet es nichts. Dann den Dateinamen anpassen und mit `--neu` neu laufen lassen.
- **Bild konnte nicht geladen werden:** Dann steht dort erst mal ein Initialen-Bild. Mit `--neu` noch mal laufen lassen.
- **Zwischenspeicher:** liegt unter `%USERPROFILE%\.opentonies_bilder` (Windows) bzw. `~/.opentonies_bilder`. Wenn du ihn löschst, lädt das Tool alles neu.

## Rechtliches

- Das Tool enthält **keine Bilder**, nur Code und einen Link auf eine öffentliche Community-Liste.
- Die Bilder lädst **du selbst** von den öffentlichen Tonies-Servern, für deinen **privaten Gebrauch** auf deinem eigenen Gerät.
- **Bitte die fertigen Bilder nicht weitergeben oder hochladen.** Sie gehören Boxine.
- „Tonie“ und „Toniebox“ sind Marken der Boxine GmbH. Dieses Projekt steht in keiner Verbindung zu Boxine.
- Das ist keine Rechtsberatung.

## Technik (für Bastler)

- Bildformat `.fxbm`: 1 Byte Breite, 1 Byte Höhe, danach die Zeilen, 8 Pixel pro Byte, niedrigstes Bit zuerst, 1 = schwarz. Größe 64×80 = 642 Bytes. Die App liest bis 64×96.
- Übertragung per USB über die Flipper-Kommandozeile: `storage list`, `storage mkdir`, `storage remove`, `storage write_chunk`.
- Die Zuordnung nutzt `rapidfuzz`. Deutsche Einträge (`de-de`) werden bei Gleichstand bevorzugt.
- Die älteren Skripte `tools/match_images.py` und `tools/gen_icons.py` machen dasselbe in zwei Schritten. `tonie_bilder.py` ersetzt sie.

---

## English

**Easiest way (Windows):** install Python from <https://www.python.org/downloads/>, download <https://github.com/DJJohannaJoy/OpenToniesReborn/archive/refs/heads/main.zip> and unzip it (right-click, **Extract All**), plug in the Flipper via USB, close qFlipper, then open the folder `OpenToniesReborn-main`, then `tools`, and double-click **`START_Windows.bat`**. It installs the app and the pictures. Restart the app afterwards.

The repo ships **no Tonie pictures** (they belong to Boxine). `tools/tonie_bilder.py` runs on your **PC** and:

1. reads which `.nfc` files are on your Flipper (`/ext/nfc/Toniebox Figuren/...`) over USB or from the SD card,
2. matches them by name against the community list [tonies-json](https://github.com/toniebox-reverse-engineering/tonies-json),
3. downloads the pictures from the tonies CDN and converts them to 64×80 1-bit images,
4. writes them to `/ext/apps_data/toniekids/icons_p/` (plus a `_series.fxbm` per folder). Figures without a match get their initials.

```
pip install pillow rapidfuzz pyserial
python tonie_bilder.py              # Flipper on USB, close qFlipper first
python tonie_bilder.py --sd E:\     # SD card in a card reader
python tonie_bilder.py --trocken    # dry run: only show matches
python tonie_bilder.py --neu        # overwrite existing pictures
```

Download the pictures only for your own use and don't redistribute them. This is not legal advice.
