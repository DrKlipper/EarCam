#!/usr/bin/env python3
"""EarCam-Gehäuse: erzeugt das SolidCraft-Skript gehaeuse.json. Aufruf über tools/cad.

Zwei Halbschalen, die zusammenklicken, und ein Knopf:
  Wanne   untere Hälfte mit flachem Boden. Nimmt Akku und Platine auf und trägt den Falz mit den
          Federstegen und der Rastwulst. Gedruckt wird sie auf dem Boden stehend.
  Deckel  obere Hälfte über der Bauteilseite der Platine. Gedruckt wird er auf der Trennfläche.
  Knopf   liegt lose auf dem Stößel des Tasters und schaut durch ein Langloch im Deckel. Sein Kragen
          hält ihn im Deckel. Er ist länglich und reicht über die beiden LEDs vor und hinter dem
          Taster: aus durchsichtigem Filament gedruckt, ist er zugleich ihr Fenster. Gedruckt wird
          er auf dem Kragen stehend.

Achsen: X läuft von hinten (0 = Außenfläche an der USB-Buchse) nach vorn zum Kamerakopf, Y quer,
Z nach oben. Die Trennebene Z = 0 geht durch die Mitte des Kamerakopfs; die Bauteilseite der Platine
liegt knapp darunter, der Akku unter der Platine.

Alle Maße stehen unten in MASSE und landen als Parameter im Design. Wer ein Maß nachgemessen hat,
ändert es dort und ruft tools/cad auf, oder probiert es ohne Änderung der Datei aus:
  tools/solidcraft run cad/gehaeuse.json --param ring_d=14.3 --out probe.3mf
"""
import json
import os

# Name, Wert in mm (oder Ausdruck), Herkunft, Bedeutung
MASSE = [
    # --- Teile, die hinein müssen -------------------------------------------------------------
    ("platine_b", 10.7, "Messschieber", "Platine: Breite"),
    ("platine_d", 1.0, "Messschieber", "Platine: Dicke"),
    ("platine_l", 87.0, "Messschieber", "Platine: Länge ohne die herausragende USB-Buchse"),
    ("usb_ueber", 1.6, "Messschieber", "so weit ragt die USB-Buchse hinten über die Platine hinaus (88,6 über alles minus 87,0)"),
    ("usb_b", 8.94, "Norm", "USB-C-Buchse: Breite"),
    ("usb_h", 3.26, "Norm", "USB-C-Buchse: Höhe"),
    ("usb_z", "-(platine_d + usb_h / 2)", "Messschieber", "Mitte der USB-Buchse, gemessen von der Bauteilseite der Platine: Die Buchse sitzt auf der Akkuseite und ist dort 3,3 mm hoch"),
    ("akku_b", 9.0, "Messschieber", "Akku: Breite"),
    ("akku_d", 4.5, "Messschieber", "Akku: Dicke"),
    ("akku_l", 40, "Messschieber", "Akku: Länge"),
    ("akku_x", 8, "Foto", "Akku: Beginn hinter der USB-Buchse"),
    ("usb_l", 7.3, "Foto", "USB-C-Buchse: Länge"),
    ("ring_d", 14.0, "Messschieber", "Kamerakopf: Durchmesser des Rings"),
    ("ring_dicke", 1.2, "Messschieber", "Kamerakopf: Dicke des Rings"),
    ("flex_l", 2.4, "Messschieber", "Flexkabel: freie Länge zwischen Platinenende und Kamerakopf, gestreckt"),
    ("ring_gestreckt", 4.0, "Messschieber", "Platinenende bis Rückseite des Rings bei gestrecktem Flexkabel"),
    ("kegel_d", 12.0, "Messschieber", "Kamerakopf: Durchmesser direkt vor dem Ring"),
    ("nabe_d", 10.0, "Messschieber", "Kamerakopf: Durchmesser direkt hinter dem Ring"),
    ("nabe_l", "ring_gestreckt - flex_l", "abgeleitet", "Kamerakopf: Länge der Nabe hinter dem Ring"),
    ("kegel_l", 10.4, "Foto", "Kamerakopf: Länge des Kegels vor dem Ring"),
    ("rohr_d", 3.15, "Foto", "Kamerakopf: Durchmesser des Rohrs"),
    ("rohr_l", 28.6, "Foto", "Kamerakopf: Länge des Rohrs"),
    ("bauteile_h", 3.2, "Entwurf", "Platz über der Platine. Der Taster ist mit 2,2 mm das höchste Bauteil (Messschieber), der Kragen des Knopfs darüber braucht 3,15 mm"),
    ("stecker_h", 3.3, "Messschieber", "Höhe von Akku-Stecker und USB-Buchse über der Akkuseite der Platine"),
    ("stecker_x0", 53, "Foto", "Beginn der Zone mit Steckern auf der Platinenrückseite"),
    ("stecker_x1", 80, "Foto", "Ende dieser Zone"),
    ("taster_x", 13.5, "Messschieber", "Taster: Mitte, gemessen vom Platinenende am Kamerakopf (Hinterkante bei 15 mm, 3 mm lang)"),
    ("taster_l", 3.0, "Messschieber", "Taster: Länge entlang der Platine"),
    ("taster_b", 4.0, "Messschieber", "Taster: Breite quer zur Platine"),
    ("taster_y", 0, "Messschieber", "Taster: Mitte quer zur Platine (0 = mittig)"),
    ("taster_h", 1.6, "Messschieber", "Taster: Höhe des Tasterkörpers über der Platine, ohne Stößel"),
    ("stoessel_d", 1.7, "Messschieber", "Taster: Durchmesser des Stößels"),
    ("stoessel_h", 0.6, "Messschieber", "Taster: so weit steht der Stößel aus dem Tasterkörper"),
    ("led_abstand", 2.5, "Messschieber", "LEDs: von der Tastermitte bis zur LED-Mitte, je eine vor und hinter dem Taster"),
    # --- Entwurf ------------------------------------------------------------------------------
    ("spiel", 0.2, "Entwurf", "Luft zwischen Teil und Gehäuse, je Seite"),
    ("wand", 1.6, "Entwurf", "Wandstärke"),
    ("boden", 1.4, "Entwurf", "Stärke des Bodens unter dem Akku"),
    ("radius", 4.0, "Entwurf", "Rundung der Längskanten"),
    ("rampe", 8.0, "Entwurf", "Länge des Anstiegs vom flachen Griff zum Kopf"),
    ("falz_b", 1.2, "Entwurf", "Falz: Stärke des Stegs"),
    ("falz_h", 2.6, "Entwurf", "Falz: Höhe des Stegs"),
    ("wulst", 0.42, "Entwurf", "Rastwulst: so weit steht sie aus dem Steg (mehr = rastet fester)"),
    ("wulst_l", 8, "Entwurf", "Rastwulst: Länge"),
    ("feder_l", 24, "Entwurf", "Federsteg: freie Länge (länger = rastet weicher)"),
    ("feder_spalt", 1.0, "Entwurf", "Federsteg: Spalt darunter, damit er frei federt. Der Steg wird als Brücke gedruckt und darf etwas durchhängen"),
    ("schicht", 0.2, "Entwurf", "Schichthöhe beim Druck, für die Stufen am Knopfloch"),
    ("service_b", 5.4, "Messschieber", "Öffnung für die Buchsenleiste 4 x 1,27 mm: Breite. Die Leiste braucht etwa 5,2 mm, dazu 0,1 mm Luft je Seite"),
    ("service_h", 2.4, "Entwurf", "Öffnung für die Buchsenleiste: Höhe (die Leiste liegt auf der Platine und ist 2,2 mm stark)"),
    ("service_z", 1.2, "Entwurf", "Öffnung für die Buchsenleiste: Mitte, gemessen von der Trennebene (über der Platine, der USB-Buchse gegenüber)"),
    ("kabel_x", 40, "Vorgabe", "Kabelkanal für die vier Drähte der Buchsenleiste: Mitte, gemessen vom Platinenende am Kamerakopf"),
    ("kabel_l", 4.0, "Entwurf", "Kabelkanal: Länge entlang der Platine"),
    ("flex_b", 6.0, "Entwurf", "Durchgang für das Flexkabel im Schott vor der Platine: Breite (das Kabel ist 3 bis 4 mm breit)"),
    ("flex_stauchung", 0.4, "Entwurf", "um so viel sitzt der Kamerakopf näher an der Platine, damit das Flexkabel nie auf Zug kommt (mehr als das Spiel von Platine und Ring zusammen)"),
    ("knopf_b", 5.0, "Entwurf", "Knopf: Breite des Teils, das aus dem Deckel schaut"),
    ("knopf_l", 8.5, "Entwurf", "Knopf: Länge entlang der Platine. Er reicht über beide LEDs, sie leuchten durch ihn"),
    ("knopf_kragen", 1.2, "Entwurf", "Knopf: so weit steht der Kragen ringsum über, er hält den Knopf im Deckel"),
    ("knopf_kragen_h", 0.6, "Entwurf", "Knopf: Mindeststärke des Kragens"),
    ("knopf_ueber", 0.4, "Entwurf", "Knopf: so weit steht er aus dem Deckel"),
    ("knopf_spiel", 0.25, "Entwurf", "Knopf: Luft ringsum im Loch des Deckels"),
    ("knopf_hub", 0.4, "Entwurf", "Knopf: Luft zwischen Kragen und Deckel, mehr als der Tastweg"),
    # --- daraus abgeleitet --------------------------------------------------------------------
    ("usb_ende", "platine_l + usb_ueber", "abgeleitet", "Vorderkante der USB-Buchse bis zum Platinenende am Kamerakopf"),
    ("breite", "ring_d + 2 * (spiel + 1.25 mm)", "abgeleitet", "Außenbreite: der Ring plus Nutgrund"),
    ("hoehe_u", "ring_d / 2 + spiel + 0.6 mm", "abgeleitet", "Trennebene bis Boden: der Ring muss hineinpassen"),
    ("hoehe_o", "bauteile_h + wand", "abgeleitet", "Trennebene bis Oberseite des Griffs"),
    ("ring_abstand", "ring_gestreckt - flex_stauchung", "abgeleitet", "Platinenende bis Rückseite des Rings im Gehäuse"),
    ("ring_x", "usb_ende + ring_abstand", "abgeleitet", "Lage der Ring-Rückseite"),
    ("laenge", "ring_x + ring_dicke + spiel + wand", "abgeleitet", "Gesamtlänge"),
    ("kopf_x", "ring_x - 1 mm", "abgeleitet", "hier beginnt der Kopf in voller Höhe"),
    ("platine_x1", "usb_ende + 0.3 mm", "abgeleitet", "Anschlag für das Platinenende"),
    ("tasche_y", "platine_b / 2 + spiel", "abgeleitet", "halbe Breite der Platinentasche"),
    ("falz_y", "tasche_y + falz_b", "abgeleitet", "Außenfläche des Falzstegs"),
    ("wanne_z", "-(hoehe_u - boden)", "abgeleitet", "Boden der Akkuwanne"),
    ("taster_mx", "usb_ende - taster_x", "abgeleitet", "Taster: Mitte entlang X"),
    ("kabel_mx", "usb_ende - kabel_x", "abgeleitet", "Kabelkanal: Mitte entlang X"),
    ("knopf_halb", "(knopf_l - knopf_b) / 2", "abgeleitet", "Knopf: so weit liegen die Mitten seiner runden Enden vor und hinter der Tastermitte"),
    ("knopf_z0", "taster_h + stoessel_h - 0.05 mm", "abgeleitet", "Unterseite des Knopfs: 0,1 mm über dem Stößel"),
    ("knopf_decke", "knopf_z0 + knopf_kragen_h + knopf_hub", "abgeleitet", "so hoch muss der Raum über dem Taster mindestens sein"),
]

# Federstege mit Rastwulst, zwei je Seite: Mitte entlang X
FEDERN = [24, 71]
# Niederhalter: Zapfen im Deckel, die am Platinenrand auf die Platine reichen und sie in ihrer
# Tasche halten. Die Lage ist vorläufig, bis die Bauteilseite fotografiert ist: Dort darf am
# Platinenrand nichts sitzen. Nicht neben die Mitte eines Federstegs setzen, der braucht dort Platz.
NIEDERHALTER = [8, 43, 87]

befehle = []

# Alle Maße auch als Zahlen ausgerechnet, für die wenigen Befehle, die keinen Ausdruck annehmen
WERT = {}
for _name, _wert, _, _ in MASSE:
    WERT[_name] = _wert if isinstance(_wert, (int, float)) else eval(_wert.replace(" mm", ""), {}, WERT)


def befehl(kommando, /, **params):
    befehle.append({"command": kommando, "params": params})


def quader(x0, x1, y0, y1, z0, z1, **mehr):
    """Quader zwischen zwei Ecken. Jede Koordinate ist eine Zahl in mm oder ein Ausdruck."""
    befehl("solid.box", corner=[x0, y0, z0], length=f"({x1}) - ({x0})", width=f"({y1}) - ({y0})",
           height=f"({z1}) - ({z0})", **mehr)


def walze(x0, x1, r, y=0, z=0, **mehr):
    """Zylinder längs X."""
    befehl("solid.cylinder", base=[x0, y, z], axis="X", radius=r, height=f"({x1}) - ({x0})", **mehr)


def aus(koerper):
    return {"operation": "cut", "targets": [koerper]}


def an(koerper):
    return {"operation": "join", "targets": [koerper]}


for name, wert, herkunft, text in MASSE:
    befehl("parameters.add", name=name, expression=f"{wert} mm" if isinstance(wert, (int, float)) else wert,
           comment=f"{text} ({herkunft})")

# --- Außenform: flacher Griff, Anstieg, Kopf --------------------------------------------------
befehl("sketch.create", plane="YZ", name="Griff")
befehl("sketch.rectangle.rounded", p0=["-breite / 2", "-hoehe_u"], p1=["breite / 2", "hoehe_o"], radius="radius")
befehl("sketch.finish")
befehl("solid.extrude", sketch="Griff", distance="kopf_x - rampe", body_name="Gehaeuse", name="Griff")
befehl("sketch.create", plane="YZ", offset="kopf_x - rampe", name="Griffende")
befehl("sketch.rectangle.rounded", p0=["-breite / 2", "-hoehe_u"], p1=["breite / 2", "hoehe_o"], radius="radius")
befehl("sketch.finish")
befehl("sketch.create", plane="YZ", offset="kopf_x", name="Kopf")
befehl("sketch.rectangle.rounded", p0=["-breite / 2", "-hoehe_u"], p1=["breite / 2", "hoehe_u"], radius="radius")
befehl("sketch.finish")
befehl("solid.loft", sections=[{"sketch": "Griffende"}, {"sketch": "Kopf"}], name="Anstieg", **an("Gehaeuse"))
befehl("solid.extrude", sketch="Kopf", distance="laenge - kopf_x", name="Kopf", **an("Gehaeuse"))

# --- Fase am Boden ----------------------------------------------------------------------------
# Die Wanne wird auf dem Boden stehend gedruckt. Eine Rundung, die tangential ins Druckbett läuft,
# hängt in den ersten Schichten fast waagerecht über und wird unsauber. Deshalb ist die Rundung
# unten bis zu der Stelle, an der sie 45° erreicht, durch eine 45°-Fase ersetzt: Material kommt
# hinzu, die Auflage auf dem Druckbett wird breiter.
for seite, vz in (("links", ""), ("rechts", "-")):
    mitte = f"{vz}(breite / 2 - radius)"
    befehl("sketch.create", plane="YZ", name=f"Fase {seite}")
    befehl("sketch.line", closed=True, points=[
        [f"{vz}(breite / 2 - radius - 1 mm)", "-hoehe_u"],
        [f"{vz}(breite / 2 - radius + 0.41421 * radius)", "-hoehe_u"],
        [f"{vz}(breite / 2 - radius + 0.70711 * radius)", "-hoehe_u + 0.29289 * radius"],
        [f"{vz}(breite / 2 - radius - 1 mm)", "-hoehe_u + 0.29289 * radius"],
    ])
    befehl("sketch.finish")
    befehl("solid.extrude", sketch=f"Fase {seite}", distance="laenge", name=f"Fase {seite}", **an("Gehaeuse"))

# --- Innenraum, solange es noch ein Stück ist -------------------------------------------------
G = aus("Gehaeuse")
# Akkuwanne unter der Platine, über die ganze Länge. Ihre Ränder tragen die Platine.
quader("wand", "platine_x1", "-(akku_b / 2 + 0.4 mm)", "akku_b / 2 + 0.4 mm", "wanne_z", "0 mm", name="Akkuwanne", **G)
# Wo auf der Rückseite Stecker bis an den Platinenrand sitzen, ist die Wanne so breit wie die Platine.
quader("stecker_x0", "stecker_x1", "-tasche_y", "tasche_y", "-(platine_d + stecker_h + 0.4 mm)", "0 mm", name="Steckerzone", **G)
# Tasche, in der die Platine liegt: hinten und vorn mit Anschlag
quader("usb_ueber - spiel", "platine_x1", "-tasche_y", "tasche_y", "-(platine_d + 0.15 mm)", "0 mm", name="Platinentasche", **G)
# Raum über der Platine für Taster und Bauteile
quader("wand", "platine_x1", "-tasche_y", "tasche_y", "0 mm", "bauteile_h", name="Bauteilraum", **G)
# USB-Buchse: Durchbruch in der Rückwand und Gang bis zur Platine
quader("-1 mm", "usb_ueber", "-(usb_b / 2 + 0.3 mm)", "usb_b / 2 + 0.3 mm", "usb_z - usb_h / 2 - 0.3 mm",
       "usb_z + usb_h / 2 + 0.3 mm", name="USB", **G)
# Buchsenleiste zum Flashen: Sie wird auf die Bauteilseite der Platine geklebt, der USB-Buchse gegenüber,
# und mit Fädeldraht angeschlossen. Der Durchbruch sitzt in der Rückwand des Deckels, direkt über der
# Trennebene. Dass die Leiste nach hinten zeigt und nicht nach oben, ist noch eine Annahme.
quader("-1 mm", "wand + 0.5 mm", "-service_b / 2", "service_b / 2", "service_z - service_h / 2",
       "service_z + service_h / 2", name="Service", **G)
# Kamerakopf. Vor dem Platinenende bleibt ein Schott stehen: Es ist der Anschlag für die Platine, und
# nur das Flexkabel geht durch einen Schlitz hindurch. Der Schlitz ist hoch genug, dass sich das
# gestauchte Kabel darin wölben kann. Dahinter der Raum für die Nabe, die Nut für den Ring und die
# Öffnung für den Kegel. Vorn hält den Ring nur der Absatz zwischen 14 und 12 mm, deshalb hat die
# Öffnung wenig Luft.
quader("platine_x1 - 1 mm", "ring_x - nabe_l", "-flex_b / 2", "flex_b / 2", "-3 mm", "2.5 mm", name="Flexkabel", **G)
walze("ring_x - nabe_l - 0.4 mm", "ring_x", "nabe_d / 2 + 0.4 mm", name="Nabe", **G)
walze("ring_x - 0.15 mm", "ring_x + ring_dicke + 0.15 mm", "ring_d / 2 + spiel", name="Ringnut", **G)
walze("ring_x + ring_dicke - 0.5 mm", "laenge + 1 mm", "kegel_d / 2 + 0.2 mm", name="Kegel", **G)

# --- Teilen -----------------------------------------------------------------------------------
befehl("solid.split_body", body="Gehaeuse", plane="XY", name="Trennen")
befehl("body.rename", body="Gehaeuse", name="Deckel")
befehl("body.rename", body="Gehaeuse (1)", name="Wanne")

# --- Falz mit Rastwulst -----------------------------------------------------------------------
# Der Steg steht auf der Wanne und greift in einen Schlitz im Deckel. Seine Innenseite führt die
# Platine. Einrasten kann nur, was nachgibt, und der Steg ist dafür zu kurz und zu steif. Deshalb
# ist er an zwei Stellen je Seite unterschnitten: Dort hängt er als Federsteg nur an seinen beiden
# Enden und trägt in der Mitte die Wulst, eine halbe Walze. Beim Schließen weicht die Mitte nach
# innen aus, dann rastet die Wulst in eine Rille im Deckel. Der Federsteg liegt beim Druck in der
# Schichtebene, er bricht also nicht entlang der Schichten.
#   Auslenkung 0,3 mm bei 24 mm Länge und 1,2 mm Stärke: Dehnung 12 * 0,3 * 1,2 / 24² = 0,75 %.
FALZ_X0, FALZ_X1 = "usb_ueber + 2 mm", "platine_x1 - 2 mm"
WULST_Z = "feder_spalt + (falz_h - feder_spalt) / 2"
for s in ("", "-"):
    y_innen, y_aussen = f"{s}tasche_y", f"{s}falz_y"
    y0, y1 = (y_innen, y_aussen) if s == "" else (y_aussen, y_innen)
    quader(FALZ_X0, FALZ_X1, y0, y1, "0 mm", "falz_h", name="Falz", **an("Wanne"))
    # Schlitz im Deckel, außen mit etwas Luft
    luft0, luft1 = (y_innen, f"{y_aussen} + 0.12 mm") if s == "" else (f"{y_aussen} - 0.12 mm", y_innen)
    quader(f"{FALZ_X0} - 0.4 mm", f"{FALZ_X1} + 0.4 mm", luft0, luft1, "0 mm", "falz_h + 0.3 mm", name="Falzschlitz", **aus("Deckel"))
    mitte = f"{s}(falz_y - (0.5 mm - wulst))"
    for x in FEDERN:
        quader(f"{x} mm - feder_l / 2", f"{x} mm + feder_l / 2", y0, y1, "0 mm", "feder_spalt", name="Federspalt", **aus("Wanne"))
        walze(f"{x} mm - wulst_l / 2", f"{x} mm + wulst_l / 2", "0.5 mm", y=mitte, z=WULST_Z, name="Wulst", **an("Wanne"))
        walze(f"{x} mm - wulst_l / 2 - 0.5 mm", f"{x} mm + wulst_l / 2 + 0.5 mm", "0.6 mm", y=mitte, z=WULST_Z, name="Rille", **aus("Deckel"))
    for x in NIEDERHALTER:
        # 1,0 x 2,4 mm: dünner druckt eine 0,4-mm-Düse nicht sauber als frei stehenden Zapfen
        z0, z1 = ("platine_b / 2 - 1 mm", "platine_b / 2") if s == "" else ("-platine_b / 2", "-(platine_b / 2 - 1 mm)")
        quader(f"{x - 1.2} mm", f"{x + 1.2} mm", z0, z1, "0 mm", "bauteile_h + 0.2 mm", name="Niederhalter", **an("Deckel"))

# --- Kabelkanal -------------------------------------------------------------------------------
# Die Testpads liegen auf der Akkuseite, die Buchsenleiste klebt auf der Tasterseite: Die vier Drähte
# müssen neben der Platine nach oben. Dafür ist die Wanne an einer Stelle neben der Platine offen,
# von unterhalb der Platine bis zur Trennebene, und der Falz ist dort unterbrochen. Im Deckel ist an
# dieser Stelle ohnehin der Schlitz für den Falz, er ist die Fortsetzung des Kanals nach oben. Der
# Kanal sitzt auf beiden Seiten, weil offen ist, an welchem Rand die Drähte hochkommen. Er muss
# zwischen den Federstegen liegen: Dort trägt der Falz nichts.
for x in FEDERN:
    if abs(WERT["kabel_mx"] - x) < (WERT["feder_l"] + WERT["kabel_l"]) / 2 + 2:
        print(f"  Achtung: Der Kabelkanal bei x = {WERT['kabel_mx']:.1f} mm liegt im oder am Federsteg bei {x} mm.")
for vz in ("", "-"):
    innen, aussen = f"{vz}(akku_b / 2 + 0.3 mm)", f"{vz}(falz_y + 0.05 mm)"
    y0, y1 = (innen, aussen) if vz == "" else (aussen, innen)
    quader("kabel_mx - kabel_l / 2", "kabel_mx + kabel_l / 2", y0, y1, "-(platine_d + 2.5 mm)", "falz_h + 0.1 mm",
           name="Kabelkanal", **aus("Wanne"))

# --- Knopf für den Taster ---------------------------------------------------------------------
# Ein loses Teil: Es liegt auf dem Stößel und schaut durch ein Langloch aus dem Deckel. Der Kragen
# unter dem Deckel hält es fest. Vor und hinter dem Taster sitzt je eine LED, nur 2,5 mm von seiner
# Mitte: Für eigene Fenster neben einem Knopf ist dort kein Platz. Deshalb ist der Knopf länglich,
# reicht über beide LEDs und wird durchsichtig gedruckt. So ist er Knopf und Fenster zugleich.
# Reicht der Platz zwischen Stößel und Deckel für Kragen und Hub nicht, bekommt der Deckel dort von
# innen eine Vertiefung über die ganze Breite des Innenraums; so bleibt sie beim Druck eine gerade
# Brücke von Wand zu Wand.
def langrund(r, z0, h, name, erst, rest):
    """Langrunde Säule um die Tastermitte, längs der Platine: zwei Zylinder und ein Quader dazwischen."""
    befehl("solid.cylinder", base=["taster_mx - knopf_halb", "taster_y", z0], axis="Z", radius=r, height=h, name=name, **erst)
    if WERT["knopf_halb"] > 0.01:  # sonst ist der Knopf rund
        befehl("solid.cylinder", base=["taster_mx + knopf_halb", "taster_y", z0], axis="Z", radius=r, height=h, name=name, **rest)
        befehl("solid.box", corner=["taster_mx - knopf_halb", f"taster_y - ({r})", z0], length="2 * knopf_halb",
               width=f"2 * ({r})", height=h, name=name, **rest)


KNOPF_DECKE = "bauteile_h"
if WERT["knopf_decke"] > WERT["bauteile_h"] + 0.05:
    KNOPF_DECKE = "knopf_decke"
    aussen = "knopf_l / 2 + knopf_kragen + 0.6 mm"
    quader(f"taster_mx - ({aussen})", f"taster_mx + ({aussen})", "-tasche_y", "tasche_y", "bauteile_h - 0.5 mm",
           "knopf_decke", name="Knopfraum", **aus("Deckel"))
REST_UEBER_KNOPF = WERT["hoehe_o"] - max(WERT["knopf_decke"], WERT["bauteile_h"])
langrund("knopf_b / 2 + knopf_spiel", "bauteile_h - 0.5 mm", "hoehe_o - bauteile_h + 1.5 mm", "Knopfloch",
         aus("Deckel"), aus("Deckel"))
# Der Deckel wird auf der Trennfläche gedruckt, seine Decke ist eine Brücke von Wand zu Wand. Ein Loch
# mitten in einer Brücke hängt durch: Sein Rand hätte in der ersten Schicht keinen Halt. Deshalb zwei
# Stufen von je einer Schichthöhe. In der ersten Schicht fehlt über die Länge des Lochs die ganze
# Breite, die Brücken links und rechts davon laufen gerade durch. In der zweiten Schicht liegen
# Brücken quer dazu darauf und lassen nur noch die Lochbreite frei. Erst ab der dritten ist das Loch rund.
loch_x0, loch_x1 = "taster_mx - (knopf_l / 2 + knopf_spiel)", "taster_mx + (knopf_l / 2 + knopf_spiel)"
quader(loch_x0, loch_x1, "-tasche_y", "tasche_y", f"{KNOPF_DECKE} - 0.3 mm", f"{KNOPF_DECKE} + schicht", name="Knopfloch Stufe 1", **aus("Deckel"))
quader(loch_x0, loch_x1, "taster_y - (knopf_b / 2 + knopf_spiel)", "taster_y + (knopf_b / 2 + knopf_spiel)",
       f"{KNOPF_DECKE}", f"{KNOPF_DECKE} + 2 * schicht", name="Knopfloch Stufe 2", **aus("Deckel"))
langrund("knopf_b / 2 + knopf_kragen", "knopf_z0", f"{KNOPF_DECKE} - knopf_hub - knopf_z0", "Knopfkragen",
         {"body_name": "Knopf"}, an("Knopf"))
langrund("knopf_b / 2", "knopf_z0", "hoehe_o + knopf_ueber - knopf_z0", "Knopf", an("Knopf"), an("Knopf"))

# --- Die Teile selbst, als Platzhalter -------------------------------------------------------
# Sie gehören nicht zum Druck. Mit ihnen lässt sich prüfen, ob etwas am Gehäuse anstößt, und im
# Bild sieht man, wie alles liegt.
platine_z = "-(platine_d + 0.15 mm)"
quader("usb_ueber", "usb_ende", "-platine_b / 2", "platine_b / 2", platine_z, "-0.15 mm", name="Platine", body_name="Platine")
quader("0 mm", "usb_l", "-usb_b / 2", "usb_b / 2", "usb_z - usb_h / 2 - 0.15 mm", "usb_z + usb_h / 2 - 0.15 mm",
       name="USB-Buchse", body_name="USB-Buchse")
quader("akku_x", "akku_x + akku_l", "-akku_b / 2", "akku_b / 2", f"{platine_z} - akku_d", platine_z, name="Akku", body_name="Akku")
quader("taster_mx - taster_l / 2", "taster_mx + taster_l / 2", "taster_y - taster_b / 2", "taster_y + taster_b / 2",
       "-0.15 mm", "taster_h - 0.15 mm", name="Taster", body_name="Taster")
befehl("solid.cylinder", base=["taster_mx", "taster_y", "taster_h - 0.15 mm"], axis="Z", radius="stoessel_d / 2", height="stoessel_h",
       name="Stößel", **an("Taster"))
# Die beiden LEDs sitzen vor und hinter dem Taster, unter den Enden des Knopfs: Ihr Licht kommt
# durch den Knopf nach außen. Angenommen ist die Baugröße 0603 (1,6 x 0,8 x 0,7 mm), quer liegend.
for nr, vz in ((1, "-"), (2, "+")):
    quader(f"taster_mx {vz} led_abstand - 0.4 mm", f"taster_mx {vz} led_abstand + 0.4 mm", "taster_y - 0.8 mm", "taster_y + 0.8 mm",
           "-0.15 mm", "0.55 mm", name=f"LED-{nr}", body_name=f"LED-{nr}")
walze("ring_x", "ring_x + ring_dicke", "ring_d / 2", name="Ring", body_name="Kamerakopf")
walze("ring_x - nabe_l", "ring_x", "nabe_d / 2", name="Nabe am Kopf", **an("Kamerakopf"))
befehl("solid.cone", base=["ring_x + ring_dicke", 0, 0], axis="X", radius="kegel_d / 2", top_radius="rohr_d / 2 + 1.5 mm",
       height="kegel_l", name="Kegel am Kopf", **an("Kamerakopf"))
walze("ring_x + ring_dicke + kegel_l", "ring_x + ring_dicke + kegel_l + rohr_l", "rohr_d / 2", name="Rohr", **an("Kamerakopf"))

# Auf diesen Flächen liegen die Teile beim Druck: die Wanne auf ihrem Boden, der Deckel auf der
# Trennfläche, der Knopf auf seinem Kragen.
befehl("body.print_face", body="Wanne", point=[40, 0, -WERT["hoehe_u"]])
befehl("body.print_face", body="Deckel", point=[20, WERT["falz_y"] + 0.6, 0])
befehl("body.print_face", body="Knopf", point=[WERT["taster_mx"], WERT["taster_y"], WERT["knopf_z0"]])
# Die Skizzenebenen sollen in den Bildern nicht zu sehen sein
befehl("browser.visibility", visible=False, items=["Griff", "Griffende", "Kopf", "Fase links", "Fase rechts"])

ziel = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gehaeuse.json")
with open(ziel, "w", encoding="utf-8") as f:
    json.dump({"commands": befehle}, f, ensure_ascii=False, indent=1)
# Die ausgerechneten Maße braucht tools/cad, um die Schnittbilder an die richtige Stelle zu legen
bau = os.path.join(os.path.dirname(os.path.dirname(ziel)), "build", "cad")
os.makedirs(bau, exist_ok=True)
with open(os.path.join(bau, "werte.json"), "w", encoding="utf-8") as f:
    json.dump(WERT, f, indent=1)
print(f"{ziel}: {len(befehle)} Befehle, davon {len(MASSE)} Parameter")
if REST_UEBER_KNOPF < 0.8:
    print(f"  Achtung: Über dem Knopfkragen bleiben vom Deckel nur {REST_UEBER_KNOPF:.2f} mm. Taster zu hoch für bauteile_h?")
