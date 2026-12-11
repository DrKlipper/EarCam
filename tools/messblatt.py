#!/usr/bin/env python3
"""EarCam: Messblatt zum Ausdrucken, und Fotos darauf entzerren und ausmessen.

  tools/messblatt.py pdf                              cad/messblatt.pdf erzeugen (A4)
  tools/messblatt.py foto bild.jpg                    entzerrtes Bild mit mm-Raster: bild.entzerrt.png
  tools/messblatt.py foto bild.jpg --roi 40,60,90,120 --px 40     Ausschnitt in mm, 40 Pixel je mm
  tools/messblatt.py foto bild.jpg --profil 40,80,70,80           Kanten entlang einer Strecke suchen

Das Blatt trägt ein Messfeld mit Linealen am Rand, Kreuzen alle 10 mm und neun Ringen als
Passmarken. Liegt ein Teil darauf, findet "foto" die Ringe, rechnet die Schräglage der Kamera heraus, gleicht mit den Kreuzen die Verzeichnung
des Objektivs aus
und liefert ein Bild, in dem jeder Pixel ein fester Bruchteil eines Millimeters ist. Alle Koordinaten
sind Millimeter im Messfeld: x nach rechts, y nach unten, Null in der linken oberen Ecke.

Gemessen wird in der Blattebene. Höhen sieht man von oben nicht, und was über dem Papier liegt,
erscheint größer und versetzt. Deshalb aus großem Abstand mit Zoom fotografieren. Ist die Höhe einer
Fläche bekannt, etwa der Platinenoberseite, rechnet --hoehe den Effekt heraus.

"pdf" braucht nur Python, "foto" zusätzlich Pillow (Debian/Ubuntu: python3-pil).
"""
import argparse
import math
import os
import sys
from itertools import combinations

# --- Aufbau des Blatts: Millimeter, Null links oben, y nach unten ----------------------------
BLATT = (210.0, 297.0)
FELD = (27.0, 30.0, 187.0, 240.0)  # Messfeld x0, y0, x1, y1: 160 x 210 mm
RING_D = 10.0  # Außendurchmesser der Passmarken
LOCH_D = 5.0   # weißes Loch in der Mitte
# Vier Ecken, vier Kantenmitten und ein neunter Ring (ORI), der das Blatt unsymmetrisch macht:
# an ihm ist zu erkennen, wo oben ist.
RINGE = {
    "OL": (14.0, 16.0), "OM": (105.0, 16.0), "OR": (196.0, 16.0),
    "ML": (14.0, 135.0), "MR": (196.0, 135.0),
    "UL": (14.0, 252.0), "UM": (105.0, 252.0), "UR": (196.0, 252.0),
    "ORI": (60.0, 16.0),
}
ECKEN = ("OL", "OR", "UR", "UL")  # im Uhrzeigersinn
KONTROLLE = (27.0, 266.0, 100.0)  # x, y, Länge der Kontrollstrecke
RINGFLAECHE = math.pi / 4 * (1 - (LOCH_D / RING_D) ** 2)  # Anteil am Quadrat um den Ring


def ringe_im_feld(kx=1.0, ky=1.0):
    """Ringmitten in Millimetern im Messfeld. kx, ky gleichen einen Drucker aus, der nicht 1:1 druckt."""
    return {n: ((x - FELD[0]) * kx, (y - FELD[1]) * ky) for n, (x, y) in RINGE.items()}


# --- PDF -------------------------------------------------------------------------------------
def pdf_inhalt():
    mm = 72 / 25.4
    z = [f"{mm:.6f} 0 0 {-mm:.6f} 0 {BLATT[1] * mm:.4f} cm", "0 G 0 g"]

    def linie(x0, y0, x1, y1, breite):
        z.append(f"{breite:.3f} w {x0:.3f} {y0:.3f} m {x1:.3f} {y1:.3f} l S")

    def kreis(x, y, r, grau):
        k = 0.5522847498 * r
        z.append(
            f"{grau} g {x + r:.3f} {y:.3f} m "
            f"{x + r:.3f} {y + k:.3f} {x + k:.3f} {y + r:.3f} {x:.3f} {y + r:.3f} c "
            f"{x - k:.3f} {y + r:.3f} {x - r:.3f} {y + k:.3f} {x - r:.3f} {y:.3f} c "
            f"{x - r:.3f} {y - k:.3f} {x - k:.3f} {y - r:.3f} {x:.3f} {y - r:.3f} c "
            f"{x + k:.3f} {y - r:.3f} {x + r:.3f} {y - k:.3f} {x + r:.3f} {y:.3f} c f 0 g"
        )

    def text(x, y, hoehe, s, ausrichtung="l"):
        # Breite nur für Ziffern bekannt (Helvetica: 0,556 der Schrifthöhe), das reicht für die Achsen
        breite = len(s) * 0.556 * hoehe
        if ausrichtung == "r":
            x -= breite
        elif ausrichtung == "m":
            x -= breite / 2
        roh = "".join(
            f"\\{b:03o}" if b > 126 or chr(b) in "()\\" else chr(b) for b in s.encode("cp1252")
        )
        z.append(f"BT /F1 {hoehe:.2f} Tf 1 0 0 -1 {x:.3f} {y:.3f} Tm ({roh}) Tj ET")

    x0, y0, x1, y1 = FELD
    breit, hoch = round(x1 - x0), round(y1 - y0)
    # Kein volles Raster: Linien direkt neben einer Bauteilkante würden die Kante im Foto verschieben.
    # Stattdessen Lineale an allen vier Rändern und kleine Kreuze alle 10 mm zur Kontrolle.
    for i in range(breit + 1):
        lang, staerke = (4.0, 0.25) if i % 10 == 0 else (2.5, 0.15) if i % 5 == 0 else (1.5, 0.1)
        if 0 < i < breit:
            linie(x0 + i, y0, x0 + i, y0 + lang, staerke)
            linie(x0 + i, y1 - lang, x0 + i, y1, staerke)
        if i % 10 == 0:
            text(x0 + i, y0 - 1.2, 2.6, str(i), "m")
    for i in range(hoch + 1):
        lang, staerke = (4.0, 0.25) if i % 10 == 0 else (2.5, 0.15) if i % 5 == 0 else (1.5, 0.1)
        if 0 < i < hoch:
            linie(x0, y0 + i, x0 + lang, y0 + i, staerke)
            linie(x1 - lang, y0 + i, x1, y0 + i, staerke)
        if i % 10 == 0:
            text(x0 - 1.0, y0 + i + 0.95, 2.6, str(i), "r")
    z.append(f"0.25 w {x0:.3f} {y0:.3f} {x1 - x0:.3f} {y1 - y0:.3f} re S")
    for i in range(10, breit, 10):
        for j in range(10, hoch, 10):
            linie(x0 + i - 1, y0 + j, x0 + i + 1, y0 + j, 0.1)
            linie(x0 + i, y0 + j - 1, x0 + i, y0 + j + 1, 0.1)

    for x, y in RINGE.values():
        kreis(x, y, RING_D / 2, 0)
        kreis(x, y, LOCH_D / 2, 1)

    kx, ky, laenge = KONTROLLE
    linie(kx, ky, kx + laenge, ky, 0.25)
    linie(kx, ky - 2, kx, ky + 2, 0.25)
    linie(kx + laenge, ky - 2, kx + laenge, ky + 2, 0.25)
    text(kx + laenge + 2.5, ky + 1.0, 2.8, "100 mm")
    zeilen = (
        "EarCam-Messblatt, A4. Maße in Millimetern, Kreuze alle 10 mm.",
        "Drucken mit 100 % („Tatsächliche Größe“), nicht an die Seite anpassen.",
        "Kontrolle: Die Strecke oben und der Abstand der Striche 0 und 100 am linken Rand müssen je 100,0 mm messen.",
        "Foto: Blatt flach, senkrecht von oben aus 40 cm oder mehr mit Zoom, alle neun Ringe im Bild, ohne Blitz.",
    )
    for i, s in enumerate(zeilen):
        text(kx, ky + 7 + 4.2 * i, 2.8, s)
    return "\n".join(z).encode("ascii")


def schreibe_pdf(pfad):
    mm = 72 / 25.4
    inhalt = pdf_inhalt()
    objekte = [
        b"<< /Type /Catalog /Pages 2 0 R /ViewerPreferences << /PrintScaling /None >> >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        (
            f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {BLATT[0] * mm:.3f} {BLATT[1] * mm:.3f}] "
            "/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>"
        ).encode(),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
        b"<< /Length %d >>\nstream\n" % len(inhalt) + inhalt + b"\nendstream",
        b"<< /Title (EarCam-Messblatt) >>",
    ]
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    stellen = []
    for nr, obj in enumerate(objekte, 1):
        stellen.append(len(out))
        out += b"%d 0 obj\n" % nr + obj + b"\nendobj\n"
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objekte) + 1)
    for s in stellen:
        out += b"%010d 00000 n \n" % s
    out += b"trailer\n<< /Size %d /Root 1 0 R /Info 6 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (
        len(objekte) + 1,
        xref,
    )
    os.makedirs(os.path.dirname(os.path.abspath(pfad)), exist_ok=True)
    with open(pfad, "wb") as f:
        f.write(out)


# --- Rechnen mit 3x3-Matrizen ----------------------------------------------------------------
def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def inv3(m):
    (a, b, c), (d, e, f), (g, h, i) = m
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if abs(det) < 1e-15:
        raise ValueError("Matrix nicht umkehrbar")
    return [
        [(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det],
        [(f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det],
        [(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det],
    ]


def anwenden(h, x, y):
    w = h[2][0] * x + h[2][1] * y + h[2][2]
    if abs(w) < 1e-12:
        w = 1e-12
    return (h[0][0] * x + h[0][1] * y + h[0][2]) / w, (h[1][0] * x + h[1][1] * y + h[1][2]) / w


def loese(a, b):
    """Lineares Gleichungssystem, Gauß mit Pivotsuche."""
    n = len(a)
    m = [zeile[:] + [b[i]] for i, zeile in enumerate(a)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(m[r][c]))
        if abs(m[p][c]) < 1e-12:
            raise ValueError("Punkte liegen ungünstig")
        m[c], m[p] = m[p], m[c]
        for r in range(c + 1, n):
            f = m[r][c] / m[c][c]
            if f:
                for k in range(c, n + 1):
                    m[r][k] -= f * m[c][k]
    x = [0.0] * n
    for r in range(n - 1, -1, -1):
        x[r] = (m[r][n] - sum(m[r][k] * x[k] for k in range(r + 1, n))) / m[r][r]
    return x


def _normiert(punkte):
    cx = sum(p[0] for p in punkte) / len(punkte)
    cy = sum(p[1] for p in punkte) / len(punkte)
    d = sum(math.hypot(p[0] - cx, p[1] - cy) for p in punkte) / len(punkte) or 1.0
    s = math.sqrt(2) / d
    return [[s, 0, -s * cx], [0, s, -s * cy], [0, 0, 1]], [((p[0] - cx) * s, (p[1] - cy) * s) for p in punkte]


def homographie(von, nach):
    """Projektive Abbildung von -> nach aus vier oder mehr Punktpaaren (kleinste Quadrate)."""
    t_von, v = _normiert(von)
    t_nach, n = _normiert(nach)
    ata = [[0.0] * 8 for _ in range(8)]
    atb = [0.0] * 8
    for (x, y), (u, w) in zip(v, n):
        for zeile, rechts in (([x, y, 1, 0, 0, 0, -u * x, -u * y], u), ([0, 0, 0, x, y, 1, -w * x, -w * y], w)):
            for i in range(8):
                if zeile[i]:
                    atb[i] += zeile[i] * rechts
                    for j in range(8):
                        ata[i][j] += zeile[i] * zeile[j]
    h = loese(ata, atb)
    m = mul(inv3(t_nach), mul([h[0:3], h[3:6], [h[6], h[7], 1.0]], t_von))
    return [[wert / m[2][2] for wert in zeile] for zeile in m]


# --- Ringe im Foto finden --------------------------------------------------------------------
def kandidaten(grau):
    """Dunkle Flecken mit hellem Loch in der Mitte: (x, y, Durchmesser) in Pixeln des Fotos."""
    from PIL import Image, ImageChops, ImageFilter

    breite, hoehe = grau.size
    f = min(1.0, 1600 / max(breite, hoehe))
    klein = grau.resize((round(breite * f), round(hoehe * f)), Image.Resampling.BOX) if f < 1 else grau
    w, h = klein.size
    # Dunkel heißt: deutlich dunkler als die Umgebung. So stören Schatten und ein dunkler Tisch nicht.
    umgebung = klein.filter(ImageFilter.GaussianBlur(max(w, h) / 30))
    dunkel = ImageChops.subtract(umgebung.point(lambda v: int(v * 0.62)), klein).point(lambda v: 255 if v else 0)
    original = dunkel.tobytes()
    daten = bytearray(original)

    gefunden = []
    pos = daten.find(255)
    while pos != -1:
        daten[pos] = 0
        stapel = [pos]
        n = 0
        x0 = x1 = pos % w
        y0 = y1 = pos // w
        while stapel:
            p = stapel.pop()
            y, x = divmod(p, w)
            n += 1
            if x < x0:
                x0 = x
            elif x > x1:
                x1 = x
            if y > y1:
                y1 = y
            if x > 0 and daten[p - 1]:
                daten[p - 1] = 0
                stapel.append(p - 1)
            if x < w - 1 and daten[p + 1]:
                daten[p + 1] = 0
                stapel.append(p + 1)
            if y > 0 and daten[p - w]:
                daten[p - w] = 0
                stapel.append(p - w)
            if y < h - 1 and daten[p + w]:
                daten[p + w] = 0
                stapel.append(p + w)
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        if bw >= 8 and bh >= 8 and 0.5 < bw / bh < 2.0 and 0.38 < n / (bw * bh) < 0.75:
            mx, my = (x0 + x1) // 2, (y0 + y1) // 2
            r = max(1, min(bw, bh) // 8)
            if all(original[(my + dy) * w + mx + dx] == 0 for dy in range(-r, r + 1) for dx in range(-r, r + 1)):
                gefunden.append((((x0 + x1) / 2 + 0.5) / f, ((y0 + y1) / 2 + 0.5) / f, (bw + bh) / 2 / f))
        pos = daten.find(255, pos + 1)
    return gefunden


def ordne_zu(kand, soll):
    """Welcher Fleck ist welcher Ring? Probiert Vierergruppen als Ecken und zählt, wie viele der
    übrigen Ringe dann dort liegen, wo das Blatt sie erwartet."""
    if len(kand) > 14:
        mitte = sorted(k[2] for k in kand)[len(kand) // 2]
        kand = sorted(kand, key=lambda k: abs(math.log(k[2] / mitte)))[:14]
    vierer = []
    for gruppe in combinations(range(len(kand)), 4):
        p = [kand[i] for i in gruppe]
        mx = sum(q[0] for q in p) / 4
        my = sum(q[1] for q in p) / 4
        p.sort(key=lambda q: math.atan2(q[1] - my, q[0] - mx))  # im Uhrzeigersinn (y zeigt nach unten)
        flaeche = abs(sum(p[i][0] * p[(i + 1) % 4][1] - p[(i + 1) % 4][0] * p[i][1] for i in range(4))) / 2
        vierer.append((flaeche, p))
    vierer.sort(key=lambda v: -v[0])  # die echten Ecken spannen das größte Viereck auf

    ecken_soll = [soll[n] for n in ECKEN]
    mitte_soll = ((FELD[2] - FELD[0]) / 2, (FELD[3] - FELD[1]) / 2)
    bestes = None
    for _, p in vierer:
        for dreh in range(4):
            try:
                h = homographie(ecken_soll, [p[(i + dreh) % 4][:2] for i in range(4)])
            except ValueError:
                continue
            treffer = {}
            fehler = 0.0
            for name, (x, y) in soll.items():
                px, py = anwenden(h, x, y)
                k = min(kand, key=lambda q: (q[0] - px) ** 2 + (q[1] - py) ** 2)
                abstand = math.hypot(k[0] - px, k[1] - py)
                if abstand < 0.35 * k[2]:
                    treffer[name] = k
                    fehler += abstand
            aufrecht = anwenden(h, mitte_soll[0], mitte_soll[1] - 50)[1] < anwenden(h, *mitte_soll)[1]
            wertung = (len(treffer), "ORI" in treffer, aufrecht, -fehler)
            if bestes is None or wertung > bestes[0]:
                bestes = (wertung, h, treffer)
        if bestes and bestes[0][0] == len(soll):
            break
    return bestes


def verfeinere(g, breite, hoehe, cx, cy, d):
    """Ringmitte auf Bruchteile eines Pixels: Schwerpunkt der dunklen Fläche um (cx, cy)."""
    radius = 0.66 * d
    for _ in range(5):
        x0, x1 = int(cx - radius), int(cx + radius) + 1
        y0, y1 = int(cy - radius), int(cy + radius) + 1
        if x0 < 0 or y0 < 0 or x1 >= breite or y1 >= hoehe:
            return None
        pixel = []
        for y in range(y0, y1 + 1):
            dy = y + 0.5 - cy
            zeile = y * breite
            for x in range(x0, x1 + 1):
                dx = x + 0.5 - cx
                if dx * dx + dy * dy <= radius * radius:
                    pixel.append((g[zeile + x], x, y))
        werte = sorted(p[0] for p in pixel)
        dunkel, hell = werte[len(werte) // 20], werte[len(werte) * 19 // 20]
        if hell - dunkel < 40:
            return None
        schwelle = (dunkel + hell) / 2
        steil = 4.0 / (hell - dunkel)
        sw = sx = sy = 0.0
        for v, x, y in pixel:
            gewicht = (schwelle - v) * steil + 0.5  # weicher Übergang an den Rändern statt hart 0 oder 1
            if gewicht <= 0:
                continue
            if gewicht > 1:
                gewicht = 1.0
            sw += gewicht
            sx += gewicht * (x + 0.5)
            sy += gewicht * (y + 0.5)
        if sw == 0:
            return None
        weg = math.hypot(sx / sw - cx, sy / sw - cy)
        cx, cy = sx / sw, sy / sw
        if weg < 0.02:
            break
    d_gemessen = math.sqrt(sw / RINGFLAECHE)
    if not 0.7 < d_gemessen / d < 1.4:
        return None  # verdeckt, oder gar kein Ring
    # Ein Ring hat ein helles Loch, einen dunklen Kranz und hellen Rand. Ein Bauteil, das zufällig
    # auf der erwarteten Stelle liegt, hat das nicht.
    zonen = [[0.0, 0], [0.0, 0], [0.0, 0]]
    for v, x, y in pixel:
        r = math.hypot(x + 0.5 - cx, y + 0.5 - cy) / d_gemessen
        zone = 0 if r < 0.17 else 1 if 0.31 < r < 0.44 else 2 if r > 0.57 else None
        if zone is not None:
            zonen[zone][0] += min(1.0, max(0.0, (schwelle - v) * steil + 0.5))
            zonen[zone][1] += 1
    loch, kranz, rand = (summe / n if n else 1.0 for summe, n in zonen)
    if loch > 0.2 or kranz < 0.8 or rand > 0.2:
        return None
    return cx, cy, d_gemessen


def finde_blatt(bild, soll, hinweise=None):
    """Abbildung Messfeld-mm -> Foto-Pixel. Liefert (h, gefundene Ringe, Abweichungen in mm, Pixel je mm)."""
    grau = bild.convert("L")
    breite, hoehe = grau.size
    if hinweise:
        if len(hinweise) < 4:
            sys.exit("--marken braucht mindestens vier Ringe, am besten OL, OR, UR und UL.")
        h = homographie([soll[n] for n in hinweise], [hinweise[n] for n in hinweise])
    else:
        kand = kandidaten(grau)
        if len(kand) < 4:
            sys.exit(f"Nur {len(kand)} Ringe erkannt, vier braucht es mindestens. Sind alle Ringe im Bild und scharf?")
        bestes = ordne_zu(kand, soll)
        if bestes is None or bestes[0][0] < 5:
            sys.exit("Die erkannten Flecken passen nicht zum Messblatt. Notfalls die Ecken mit --marken angeben.")
        h = bestes[1]
        if not bestes[0][1]:
            print("Hinweis: Der Ring für die Ausrichtung (oben, zweiter von links) fehlt. Oben und unten sind geraten.", file=sys.stderr)

    def pixel_je_mm(h):
        mx, my = (FELD[2] - FELD[0]) / 2, (FELD[3] - FELD[1]) / 2
        a, b, c = anwenden(h, mx, my), anwenden(h, mx + 1, my), anwenden(h, mx, my + 1)
        return (math.hypot(b[0] - a[0], b[1] - a[1]) + math.hypot(c[0] - a[0], c[1] - a[1])) / 2

    g = grau.tobytes()
    for _ in range(2):  # zweiter Durchgang mit der besseren Abbildung findet auch knapp verfehlte Ringe
        d = pixel_je_mm(h) * RING_D
        ringe = {}
        for name, (x, y) in soll.items():
            mitte = verfeinere(g, breite, hoehe, *anwenden(h, x, y), d)
            if mitte:
                ringe[name] = mitte
        if len(ringe) < 4:
            sys.exit(f"Nur {len(ringe)} Ringe sauber getroffen ({', '.join(ringe) or 'keiner'}), vier braucht es mindestens.")
        h = homographie([soll[n] for n in ringe], [ringe[n][:2] for n in ringe])
    ppm = pixel_je_mm(h)
    abweichung = {}
    for name, (cx, cy, _) in ringe.items():
        px, py = anwenden(h, *soll[name])
        abweichung[name] = math.hypot(px - cx, py - cy) / ppm
    return h, ringe, abweichung, ppm


# --- Entzerren, Raster einzeichnen, Kanten suchen -------------------------------------------
def _koeffizienten(m):
    return [m[0][0] / m[2][2], m[0][1] / m[2][2], m[0][2] / m[2][2],
            m[1][0] / m[2][2], m[1][1] / m[2][2], m[1][2] / m[2][2],
            m[2][0] / m[2][2], m[2][1] / m[2][2]]


def finde_kreuze(bild, h, kx=1.0, ky=1.0):
    """Wo liegen die gedruckten Kreuze im projektiv entzerrten Foto? Liefert zu jedem gefundenen
    Kreuz (Soll-x, Soll-y) die Abweichung (dx, dy) in mm."""
    from PIL import Image

    grau = bild.convert("L")
    px, r = 30, 2.0
    n = round(2 * r * px)
    # Nur die Arme auswerten, nicht die Kreuzmitte: dort liegen beide Striche übereinander
    arme = [(round((r - 0.85) * px), round((r - 0.3) * px)), (round((r + 0.3) * px), round((r + 0.85) * px))]

    def linienmitte(profil):
        hell = sorted(profil)[len(profil) * 3 // 4]
        k = min(range(len(profil)), key=profil.__getitem__)
        tiefe = hell - profil[k]
        if tiefe < 12:
            return None
        lo, hi = max(0, k - px // 2), min(len(profil), k + px // 2 + 1)
        gewichte = [max(0.0, hell - 0.25 * tiefe - profil[i]) for i in range(lo, hi)]
        return sum(g * (lo + i + 0.5) for i, g in enumerate(gewichte)) / sum(gewichte) / px - r

    gefunden = {}
    for j in range(10, round(FELD[3] - FELD[1]), 10):
        for i in range(10, round(FELD[2] - FELD[0]), 10):
            x, y = i * kx, j * ky
            m = mul(h, [[1 / px, 0, x - r], [0, 1 / px, y - r], [0, 0, 1]])
            stueck = grau.transform((n, n), Image.Transform.PERSPECTIVE, _koeffizienten(m), resample=Image.Resampling.BICUBIC)
            ecken = [stueck.crop(b).resize((1, 1), Image.Resampling.BOX).getpixel((0, 0))
                     for b in ((2, 2, 8, 8), (n - 8, 2, n - 2, 8), (2, n - 8, 8, n - 2), (n - 8, n - 8, n - 2, n - 2))]
            if max(ecken) - min(ecken) > 40:
                continue  # hier liegt etwas auf dem Blatt
            laengs = [stueck.crop((0, a, n, b)).resize((n, 1), Image.Resampling.BOX).tobytes() for a, b in arme]
            quer = [stueck.crop((a, 0, b, n)).resize((1, n), Image.Resampling.BOX).tobytes() for a, b in arme]
            dx = linienmitte([(a + b) / 2 for a, b in zip(*laengs)])
            dy = linienmitte([(a + b) / 2 for a, b in zip(*quer)])
            if dx is not None and dy is not None and abs(dx) < 1.2 and abs(dy) < 1.2:
                gefunden[(x, y)] = (dx, dy)
    return gefunden


def feinkorrektur(kreuze, grad=5):
    """Glatte Fläche durch die Abweichungen der Kreuze, je eine für x und y. Sie fängt auf, was eine
    projektive Abbildung nicht kann: Verzeichnung des Objektivs und ein leicht gewölbtes Blatt.

    Der Drucker setzt die Kreuze selbst nicht genau: Eine ganze Zeile sitzt ein Stück zu hoch oder zu
    tief (Papiervorschub), eine ganze Spalte etwas seitlich. Dieser Anteil wird mitgeschätzt und
    abgezogen, damit die Fläche ihm nicht folgt; gemessen wird ja das Teil, nicht der Druck.

    Liefert (Funktion x, y -> dx, dy; Zahl der Kreuze; Abweichung vorher; Rest; Druckeranteil), die
    ersten beiden Angaben als (Mittel, größte) in mm, der Druckeranteil als Spanne (Zeilen, Spalten)."""
    punkte = dict(kreuze)
    xs, ys = [k[0] for k in punkte], [k[1] for k in punkte]
    grenzen = (min(xs), max(xs), min(ys), max(ys))
    mx, my = (grenzen[0] + grenzen[1]) / 2, (grenzen[2] + grenzen[3]) / 2
    sx, sy = (grenzen[1] - grenzen[0]) / 2 or 1.0, (grenzen[3] - grenzen[2]) / 2 or 1.0
    potenzen = [(i, j) for i in range(grad + 1) for j in range(grad + 1 - i)]
    n = len(potenzen)

    def terme(x, y):
        u, v = (x - mx) / sx, (y - my) / sy
        return [u**i * v**j for i, j in potenzen]

    for _ in range(6):
        t = {k: terme(*k) for k in punkte}
        ata = [[sum(w[i] * w[j] for w in t.values()) for j in range(n)] for i in range(n)]
        spalte = dict.fromkeys((k[0] for k in punkte), 0.0)
        zeile = dict.fromkeys((k[1] for k in punkte), 0.0)
        for _ in range(6):  # abwechselnd Fläche und Druckeranteil schätzen, bis beides steht
            cx = loese(ata, [sum(t[k][i] * (d[0] - spalte[k[0]]) for k, d in punkte.items()) for i in range(n)])
            cy = loese(ata, [sum(t[k][i] * (d[1] - zeile[k[1]]) for k, d in punkte.items()) for i in range(n)])
            glatt = {k: (sum(c * w for c, w in zip(cx, t[k])), sum(c * w for c, w in zip(cy, t[k]))) for k in punkte}
            for x in spalte:
                werte = [d[0] - glatt[k][0] for k, d in punkte.items() if k[0] == x]
                spalte[x] = sum(werte) / len(werte)
            for y in zeile:
                werte = [d[1] - glatt[k][1] for k, d in punkte.items() if k[1] == y]
                zeile[y] = sum(werte) / len(werte)
        rest = {k: math.hypot(d[0] - glatt[k][0] - spalte[k[0]], d[1] - glatt[k][1] - zeile[k[1]]) for k, d in punkte.items()}
        grenze = max(0.12, 4.5 * sorted(rest.values())[len(rest) // 2])
        raus = [k for k, w in rest.items() if w > grenze]  # etwa ein Kabel über einem Kreuz
        if not raus:
            break
        for k in raus:
            del punkte[k]

    def flaeche(x, y):
        # außerhalb der Kreuze nicht weiterrechnen: ein Polynom läuft dort schnell davon
        w = terme(min(max(x, grenzen[0] - 5), grenzen[1] + 5), min(max(y, grenzen[2] - 5), grenzen[3] + 5))
        return sum(c * v for c, v in zip(cx, w)), sum(c * v for c, v in zip(cy, w))

    vorher = [math.hypot(*d) for d in punkte.values()]
    drucker = (max(zeile.values()) - min(zeile.values()), max(spalte.values()) - min(spalte.values()))
    return (flaeche, len(punkte), (sum(vorher) / len(vorher), max(vorher)),
            (sum(rest.values()) / len(rest), max(rest.values())), drucker)


def kamera(h, groesse, kleinbild):
    """Wo stand die Kamera? Aus der projektiven Abbildung und der Brennweite (Kleinbild-Äquivalent,
    steht in den EXIF-Daten). Liefert den Punkt im Messfeld senkrecht unter der Kamera und ihre Höhe
    über dem Blatt, alles in mm. Auf ein paar Prozent genau, mehr braucht der Höhenausgleich nicht."""
    w, hh = groesse
    lang, kurz = max(w, hh), min(w, hh)
    # Handys beziehen die Kleinbild-Brennweite auf den ganzen 4:3-Sensor; ein 16:9-Foto ist ein Ausschnitt.
    f = kleinbild / 43.27 * math.hypot(lang, max(kurz, lang * 3 / 4))
    m = mul([[1 / f, 0, -w / 2 / f], [0, 1 / f, -hh / 2 / f], [0, 0, 1]], h)
    sp = [[m[i][j] for i in range(3)] for j in range(3)]
    lam = 2 / (math.hypot(*sp[0]) + math.hypot(*sp[1]))
    r1, r2, t = ([c * lam for c in spalte] for spalte in sp)
    r3 = [r1[1] * r2[2] - r1[2] * r2[1], r1[2] * r2[0] - r1[0] * r2[2], r1[0] * r2[1] - r1[1] * r2[0]]
    ort = [-sum(r[i] * t[i] for i in range(3)) for r in (r1, r2, r3)]
    return ort[0], ort[1], abs(ort[2])


def abbildung(h, korrektur=None):
    """Messfeld-mm -> Foto-Pixel, mit Feinkorrektur aus den Kreuzen, wenn es eine gibt."""
    if korrektur is None:
        return lambda x, y: anwenden(h, x, y)

    def abb(x, y):
        dx, dy = korrektur(x, y)
        return anwenden(h, x + dx, y + dy)

    return abb


def verziehe(bild, groesse, punkt, kachel, fuell=None):
    """Bild der Größe groesse, dessen Pixel (u, v) aus dem Foto an der Stelle punkt(u, v) kommt.
    Gerechnet wird kachelweise: an den Kachelecken genau, dazwischen linear."""
    from PIL import Image

    w, h = groesse
    netz = []
    for oben in range(0, h, kachel):
        unten = min(h, oben + kachel)
        for links in range(0, w, kachel):
            rechts = min(w, links + kachel)
            ecken = ((links, oben), (links, unten), (rechts, unten), (rechts, oben))
            netz.append(((links, oben, rechts, unten), [c for u, v in ecken for c in punkt(u, v)]))
    return bild.transform(groesse, Image.Transform.MESH, netz, resample=Image.Resampling.BICUBIC, fillcolor=fuell)


def entzerre(bild, abb, roi, px):
    x0, y0, x1, y1 = roi
    groesse = (max(1, round((x1 - x0) * px)), max(1, round((y1 - y0) * px)))
    return verziehe(bild, groesse, lambda u, v: abb(x0 + u / px, y0 + v / px), max(16, round(4 * px)), (128, 128, 128))


def zeichne_raster(bild, roi, px, strecken=()):
    from PIL import Image, ImageDraw, ImageFont

    x0, y0, x1, y1 = roi
    w, h = bild.size
    folie = Image.new("RGBA", bild.size, (0, 0, 0, 0))
    z = ImageDraw.Draw(folie)
    try:
        schrift = ImageFont.load_default(size=max(13, min(26, round(px * 1.1))))
    except TypeError:
        schrift = ImageFont.load_default()

    def strich(mm):
        if mm % 10 == 0:
            return (255, 0, 0, 210), 2 if px >= 20 else 1
        if mm % 5 == 0:
            return (255, 0, 0, 120), 1
        return ((255, 0, 0, 55), 1) if px >= 15 else None

    for mm in range(math.ceil(x0), math.floor(x1) + 1):
        if s := strich(mm):
            z.line([((mm - x0) * px, 0), ((mm - x0) * px, h)], fill=s[0], width=s[1])
    for mm in range(math.ceil(y0), math.floor(y1) + 1):
        if s := strich(mm):
            z.line([(0, (mm - y0) * px), (w, (mm - y0) * px)], fill=s[0], width=s[1])
    for (ax, ay, bx, by), kanten in strecken:
        z.line([((ax - x0) * px, (ay - y0) * px), ((bx - x0) * px, (by - y0) * px)], fill=(255, 220, 0, 255), width=2)
        for kx, ky in kanten:
            r = max(3, px / 4)
            z.ellipse([(kx - x0) * px - r, (ky - y0) * px - r, (kx - x0) * px + r, (ky - y0) * px + r], outline=(0, 255, 255, 255), width=2)

    def schild(x, y, s):
        l, o, r, u = z.textbbox((x, y), s, font=schrift)
        z.rectangle([l - 2, o - 1, r + 2, u + 1], fill=(255, 255, 255, 225))
        z.text((x, y), s, font=schrift, fill=(200, 0, 0, 255))

    schritt = 10 if px < 30 else 5
    for mm in range(math.ceil(x0 / schritt) * schritt, math.floor(x1) + 1, schritt):
        schild((mm - x0) * px + 4, 2, str(mm))
    for mm in range(math.ceil(y0 / schritt) * schritt, math.floor(y1) + 1, schritt):
        schild(2, (mm - y0) * px + 3, str(mm))
    return Image.alpha_composite(bild.convert("RGBA"), folie).convert("RGB")


def suche_kanten(bild, abb, strecke, band, px=40):
    """Helligkeit entlang der Strecke, quer über ein Band gemittelt. Liefert die Stellen, an denen
    sie springt: (Weg in mm, x, y, Sprung in Graustufen; negativ heißt hell -> dunkel)."""
    from PIL import Image

    ax, ay, bx, by = strecke
    laenge = math.hypot(bx - ax, by - ay)
    if laenge < 0.5:
        sys.exit("--profil: Die Strecke ist zu kurz.")
    ex, ey = (bx - ax) / laenge, (by - ay) / laenge
    nx, ny = -ey, ex
    n, quer = max(8, round(laenge * px)), max(1, round(band * px))

    def punkt(u, v):
        s, t = u / px, v / px - band / 2
        return abb(ax + ex * s + nx * t, ay + ey * s + ny * t)

    streifen = verziehe(bild.convert("L"), (n, quer), punkt, 2 * px)
    v = list(streifen.resize((n, 1), Image.Resampling.BOX).tobytes())

    k = max(2, round(0.12 * px))  # Steigung über je 0,12 mm links und rechts
    steigung = [0.0] * n
    for i in range(k, n - k):
        steigung[i] = (sum(v[i + 1:i + k + 1]) - sum(v[i - k:i])) / k
    sortiert = sorted(v)
    schwelle = max(8.0, 0.15 * (sortiert[n * 19 // 20] - sortiert[n // 20]))
    ruhe = round(0.25 * px)
    kanten = []
    for i in range(k, n - k):
        s = abs(steigung[i])
        if s >= schwelle and s == max(abs(t) for t in steigung[max(0, i - ruhe):i + ruhe + 1]):
            links, rechts = abs(steigung[i - 1]), abs(steigung[i + 1])
            nenner = links - 2 * s + rechts
            fein = 0.5 * (links - rechts) / nenner if nenner else 0.0  # Scheitel einer Parabel durch drei Werte
            weg = (i + 0.5 + fein) / px
            if not kanten or weg - kanten[-1][0] > 0.05:
                kanten.append((weg, ax + ex * weg, ay + ey * weg, steigung[i]))
    return kanten


# --- Kommandozeile ---------------------------------------------------------------------------
def zahlen(text, anzahl, option):
    try:
        werte = [float(t) for t in text.replace(";", ",").split(",")]
    except ValueError:
        werte = []
    if len(werte) != anzahl:
        sys.exit(f"{option} erwartet {anzahl} Zahlen mit Komma getrennt, bekommen: {text}")
    return werte


def befehl_pdf(a):
    schreibe_pdf(a.out)
    print(f"{a.out} geschrieben. In 100 % drucken und die Kontrollstrecke nachmessen.")


def befehl_foto(a):
    try:
        from PIL import Image, ImageOps
    except ImportError:
        sys.exit("Pillow fehlt (Debian/Ubuntu: sudo apt install python3-pil).")
    kx, ky = (w / 100 for w in zahlen(a.druck, 2, "--druck")) if a.druck else (1.0, 1.0)
    soll = ringe_im_feld(kx, ky)
    hinweise = None
    if a.marken:
        hinweise = {}
        for eintrag in a.marken:
            name, _, wert = eintrag.partition("=")
            if name not in RINGE:
                sys.exit(f"--marken: unbekannter Ring {name}. Es gibt {', '.join(RINGE)}.")
            hinweise[name] = tuple(zahlen(wert, 2, "--marken"))

    roh = Image.open(a.bild)
    kleinbild = a.kleinbild or roh.getexif().get_ifd(0x8769).get(0xA405)  # FocalLengthIn35mmFilm
    bild = ImageOps.exif_transpose(roh).convert("RGB")
    h, ringe, abweichung, ppm = finde_blatt(bild, soll, hinweise)
    print(f"Foto {bild.size[0]} x {bild.size[1]} Pixel, {ppm:.1f} Pixel je mm, {len(ringe)} von {len(RINGE)} Ringen gefunden.")
    groesste = max(abweichung.values())
    print("Abweichung der Ringe vom Blatt in mm: " + ", ".join(f"{n} {abweichung[n]:.2f}" for n in RINGE if n in abweichung))
    korrektur = None
    if not a.ohne_kreuze:
        kreuze = finde_kreuze(bild, h, kx, ky)
        try:
            if len(kreuze) < 80:
                raise ValueError
            korrektur, anzahl, vorher, rest, drucker = feinkorrektur(kreuze)
            print(f"Feinkorrektur aus {anzahl} Kreuzen: Abweichung vorher im Mittel {vorher[0]:.2f} mm (bis {vorher[1]:.2f}),"
                  f" Rest {rest[0]:.2f} mm (bis {rest[1]:.2f}).")
            print(f"Anteil des Druckers an der Lage der Kreuze: Zeilen streuen um {drucker[0]:.2f} mm, Spalten um {drucker[1]:.2f} mm.")
        except ValueError:
            print(f"Keine Feinkorrektur: nur {len(kreuze)} Kreuze erkannt.")
    if korrektur is None and groesste > 0.3:
        print(f"Achtung: bis zu {groesste:.2f} mm Abweichung. Das Blatt liegt nicht flach oder das Objektiv verzeichnet."
              " Besser aus größerem Abstand mit Zoom fotografieren.")
    abb = abbildung(h, korrektur)

    # Was über dem Papier liegt, erscheint größer und vom Punkt unter der Kamera weg versetzt.
    stand = kamera(h, bild.size, kleinbild) if kleinbild else None
    if stand:
        print(f"Kamera etwa {stand[2] / 10:.0f} cm über dem Blatt, senkrecht über ({stand[0]:.0f}, {stand[1]:.0f})."
              f" Je mm Höhe über dem Papier erscheint ein Teil {100 / stand[2]:.2f} % größer.")
    if a.hoehe:
        if not stand:
            sys.exit("--hoehe braucht die Brennweite. In den EXIF-Daten des Fotos fehlt sie, also mit --kleinbild angeben.")
        faktor = stand[2] / (stand[2] - a.hoehe)
        eben = abb

        def abb(x, y):
            return eben(stand[0] + (x - stand[0]) * faktor, stand[1] + (y - stand[1]) * faktor)

        print(f"Messebene {a.hoehe:g} mm über dem Papier. Dort ist alles um den Faktor {faktor:.4f} vergrößert, das ist herausgerechnet.")

    strecken = []
    for text in a.profil or ():
        strecke = zahlen(text, 4, "--profil")
        kanten = suche_kanten(bild, abb, strecke, a.band)
        strecken.append((strecke, [(x, y) for _, x, y, _ in kanten]))
        print(f"Profil von ({strecke[0]:g}, {strecke[1]:g}) nach ({strecke[2]:g}, {strecke[3]:g}), Band {a.band:g} mm:")
        if not kanten:
            print("    keine Kante gefunden")
        for weg, x, y, sprung in kanten:
            art = "hell -> dunkel" if sprung < 0 else "dunkel -> hell"
            print(f"    bei {weg:7.2f} mm   x {x:7.2f}  y {y:7.2f}   {art}   Sprung {abs(sprung):.0f}")

    if a.roi:
        roi = zahlen(a.roi, 4, "--roi")
        if roi[2] <= roi[0] or roi[3] <= roi[1]:
            sys.exit("--roi erwartet x0,y0,x1,y1 mit x1 > x0 und y1 > y0.")
        px = a.px or 30
    else:
        roi = [-5.0, -5.0, (FELD[2] - FELD[0]) * kx + 5, (FELD[3] - FELD[1]) * ky + 5]
        px = a.px or 10
    if (roi[2] - roi[0]) * px * (roi[3] - roi[1]) * px > 60e6:
        sys.exit("Das Bild würde über 60 Megapixel groß. Kleineren Ausschnitt (--roi) oder weniger --px wählen.")
    ziel = a.out
    if not ziel:
        stamm = os.path.splitext(a.bild)[0]
        ziel = stamm + (".entzerrt.png" if not a.roi else ".entzerrt_" + "_".join(f"{w:g}" for w in roi) + ".png")
    aus = entzerre(bild, abb, roi, px)
    if not a.roh:
        aus = zeichne_raster(aus, roi, px, strecken)
    aus.save(ziel)
    print(f"{ziel}: {aus.size[0]} x {aus.size[1]} Pixel, {px:g} Pixel je mm, Ausschnitt x {roi[0]:g} bis {roi[2]:g}, y {roi[1]:g} bis {roi[3]:g} mm.")


def main():
    wurzel = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="befehl", required=True)
    s = sub.add_parser("pdf", help="Messblatt als PDF erzeugen")
    s.add_argument("--out", default=os.path.join(wurzel, "cad", "messblatt.pdf"), help="Zieldatei")
    s.set_defaults(func=befehl_pdf)
    s = sub.add_parser("foto", help="Foto entzerren und ausmessen")
    s.add_argument("bild", help="Foto des Messblatts mit dem Teil darauf")
    s.add_argument("--out", help="Zieldatei (sonst neben dem Foto)")
    s.add_argument("--roi", metavar="X0,Y0,X1,Y1", help="Ausschnitt in mm im Messfeld (sonst das ganze Feld)")
    s.add_argument("--px", type=float, help="Pixel je mm im Ergebnis (10 fürs Ganze, 30 für Ausschnitte)")
    s.add_argument("--roh", action="store_true", help="kein rotes Raster einzeichnen")
    s.add_argument("--ohne-kreuze", action="store_true",
                   help="nur projektiv entzerren, ohne Feinkorrektur aus den gedruckten Kreuzen")
    s.add_argument("--profil", metavar="X0,Y0,X1,Y1", action="append",
                   help="Kanten entlang dieser Strecke suchen und ausgeben; mehrfach möglich")
    s.add_argument("--band", type=float, default=2.0, help="Breite in mm, über die --profil quer mittelt (2)")
    s.add_argument("--hoehe", type=float, metavar="MM",
                   help="in einer Ebene MM über dem Papier messen, etwa auf der Oberseite der Platine")
    s.add_argument("--kleinbild", type=float, metavar="MM",
                   help="Brennweite als Kleinbild-Äquivalent, falls sie in den EXIF-Daten des Fotos fehlt")
    s.add_argument("--druck", metavar="BX,BY",
                   help="gemessene Länge der beiden 100-mm-Kontrollen (waagrecht, senkrecht), falls der Drucker nicht 1:1 druckt")
    s.add_argument("--marken", nargs="+", metavar="NAME=X,Y",
                   help="Ringe von Hand vorgeben, in Foto-Pixeln, wenn die Suche scheitert (z. B. OL=310,420)")
    s.set_defaults(func=befehl_foto)
    a = p.parse_args()
    a.func(a)


if __name__ == "__main__":
    main()
