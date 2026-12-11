#!/usr/bin/env python3
"""Helfer für tools/cad: Ausgaben von SolidCraft lesbar machen und Bilder zuschneiden.

  bauhilfe.py lauf ERGEBNIS.json SKRIPT.json     Warnungen und Fehler eines Laufs zeigen
  bauhilfe.py kollision ERGEBNIS.json TEXT       Ergebnis von inspect.interference zeigen
  bauhilfe.py bild BILD.png                      transparentes Bild auf das Modell zuschneiden
  bauhilfe.py reihe ZIEL.png BILD.png...         Bilder nebeneinandersetzen
  bauhilfe.py grund BILD.png                     helles Grau unter ein Bild mit durchsichtigem Hintergrund legen
"""
import json
import sys


def lauf(ergebnis, skript):
    d = json.load(open(ergebnis, encoding="utf-8"))
    befehle = json.load(open(skript, encoding="utf-8"))["commands"]
    schritte = d if isinstance(d, list) else d.get("results", [])
    for i, r in enumerate(schritte):
        warnung = r.get("warning") if isinstance(r, dict) else None
        # Die Akkuwanne ist kurz ein geschlossener Hohlraum, bis die nächsten Schnitte sie öffnen
        if warnung and "closed cavity" not in warnung:
            print(f"  Warnung bei Schritt {i} ({befehle[i]['params'].get('name', befehle[i]['command'])}): {warnung}")
    if isinstance(d, dict) and d.get("error"):
        e = d["error"]
        print(f"FEHLER bei Schritt {e.get('step')} ({e.get('command')}): {json.dumps(e.get('error'), ensure_ascii=False)}")
        print("  Befehl:", json.dumps(befehle[e["step"]], ensure_ascii=False))
        sys.exit(1)
    print(f"  {len(schritte)} Schritte gerechnet")


def kollision(ergebnis, text):
    d = json.load(open(ergebnis, encoding="utf-8"))
    treffer = d.get("interferences", [])
    offen = d.get("unchecked") or []
    if not treffer and not offen:
        print(f"  {text}: nichts stößt an")
        return
    for t in treffer:
        print(f"  {text}: {t.get('a')} und {t.get('b')} überschneiden sich um {t.get('volume_mm3', 0):.2f} mm³")
    for o in offen:
        print(f"  {text}: {o.get('a')} und {o.get('b')} nicht geprüft ({o.get('reason')})")
    sys.exit(1)


def bild(pfad):
    from PIL import Image, ImageFilter

    im = Image.open(pfad).convert("RGBA")
    # Der Renderer streut einzelne Pixel ins Bild. Sie sollen den Rahmen nicht aufblähen, deshalb
    # zählt nur, was mindestens 5 Pixel groß ist.
    maske = im.getchannel("A").point(lambda v: 255 if v > 128 else 0)
    kasten = maske.filter(ImageFilter.MinFilter(5)).getbbox()
    if kasten:
        rand = 32
        im = im.crop((max(0, kasten[0] - rand), max(0, kasten[1] - rand),
                      min(im.width, kasten[2] + rand), min(im.height, kasten[3] + rand)))
    weiss = Image.new("RGBA", im.size, (255, 255, 255, 255))
    weiss.alpha_composite(im)
    aus = weiss.convert("RGB")
    if aus.width > 1800:
        aus = aus.resize((1800, round(aus.height * 1800 / aus.width)), Image.Resampling.LANCZOS)
    aus.save(pfad)


def reihe(ziel, pfade):
    from PIL import Image

    # Alle Bilder im selben Maßstab und unten bündig, damit man die Schnitte vergleichen kann
    hoehe = 620
    bilder = [Image.open(p) for p in pfade]
    faktor = hoehe / max(b.height for b in bilder)
    bilder = [b.resize((round(b.width * faktor), round(b.height * faktor)), Image.Resampling.LANCZOS) for b in bilder]
    aus = Image.new("RGB", (sum(b.width for b in bilder) + 30 * (len(bilder) - 1), hoehe), "white")
    x = 0
    for b in bilder:
        aus.paste(b, (x, hoehe - b.height))
        x += b.width + 30
    aus.save(ziel)


def grund(pfad):
    """Helles Grau statt Weiß: Davor bleibt auch ein durchsichtiges Teil zu erkennen."""
    from PIL import Image

    im = Image.open(pfad).convert("RGBA")
    flaeche = Image.new("RGBA", im.size, (233, 236, 241, 255))
    flaeche.alpha_composite(im)
    flaeche.convert("RGB").save(pfad)


if __name__ == "__main__":
    befehl, *rest = sys.argv[1:] or ["?"]
    if befehl == "lauf" and len(rest) == 2:
        lauf(*rest)
    elif befehl == "kollision" and len(rest) == 2:
        kollision(*rest)
    elif befehl == "bild" and len(rest) == 1:
        bild(*rest)
    elif befehl == "grund" and len(rest) == 1:
        grund(*rest)
    elif befehl == "reihe" and len(rest) >= 2:
        reihe(rest[0], rest[1:])
    else:
        sys.exit(__doc__)
