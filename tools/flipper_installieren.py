# Spielt die App opentonies_reborn.fap per USB auf den Flipper und prueft sie (MD5).
# Wird von START_Windows.bat aufgerufen.
import hashlib, os, sys
hier = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, hier)
from tonie_bilder import FlipperCLI, find_port

for p in (os.path.join(hier, "opentonies_reborn.fap"),
          os.path.join(hier, "..", "app", "prebuilt", "opentonies_reborn.fap")):
    if os.path.exists(p):
        fap = p
        break
else:
    sys.exit("opentonies_reborn.fap nicht gefunden.")
data = open(fap, "rb").read()
port = find_port()
if not port:
    sys.exit("Kein Flipper gefunden. Kabel dran? qFlipper und Flipper Lab geschlossen?")
print("Flipper an", port)
f = FlipperCLI(port)
f.mkdir("/ext/apps")
f.mkdir("/ext/apps/NFC")
ziel = "/ext/apps/NFC/opentonies_reborn.fap"
f.write(ziel, data)
md5 = " ".join(f.cmd('storage md5 "%s"' % ziel))
f.close()
if hashlib.md5(data).hexdigest() in md5:
    print("App installiert und geprueft:", ziel)
else:
    sys.exit("Pruefung fehlgeschlagen! Antwort vom Flipper: " + md5)
