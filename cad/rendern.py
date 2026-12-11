"""EarCam-Gehäuse in Blender rendern. Aufruf über tools/render, nicht direkt.

  blender -b -P cad/rendern.py -- MODELL.glb ZIELORDNER [--farbe '#rrggbb'] [--led '#rrggbb']
                                                             [--proben N] [--breite PX] [--nur NAME]

Liest alle Körper aus der GLB-Datei, die SolidCraft schreibt (Meter, jeder Körper mit Namen), gibt
ihnen Material und rendert mit Cycles auf der CPU:
  render.png      das geschlossene Gehäuse
  explosion.png   alle Teile auseinandergezogen
  knopf.png       nah am Knopf, die LEDs leuchten durch ihn
"""
import argparse
import math
import os
import sys

import bpy
from mathutils import Vector

MM = 0.001

# So weit wandert jedes Teil in der Explosionsansicht nach oben (mm). Die Wanne bleibt liegen.
EXPLOSION = {
    "Wanne": 0,
    "Akku": 13,
    "Platine": 27, "USB-Buchse": 27, "Taster": 27, "LED-1": 27, "LED-2": 27, "Kamerakopf": 27,
    "Deckel": 44,
    "Knopf": 58,
}


def farbe(hexwert):
    """'#rrggbb' in die linearen Werte, mit denen Blender rechnet."""
    h = hexwert.lstrip("#")
    def linear(c):
        c /= 255
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    return tuple(linear(int(h[i:i + 2], 16)) for i in (0, 2, 4)) + (1.0,)


def material(name, grundfarbe, rauheit=0.5, metall=0.0, durchsichtig=0.0, leuchten=None, staerke=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]

    def setze(eingang, wert):
        if eingang in b.inputs:
            b.inputs[eingang].default_value = wert

    setze("Base Color", grundfarbe)
    setze("Roughness", rauheit)
    setze("Metallic", metall)
    setze("Transmission Weight", durchsichtig)
    setze("IOR", 1.47)
    if leuchten:
        setze("Emission Color", leuchten)
        setze("Emission Strength", staerke)
    return m


def koerper():
    """Name des Körpers -> seine Netze. Der Import hängt an gleiche Namen Endungen wie .001 an."""
    gefunden = {}
    for o in bpy.data.objects:
        if o.type != "MESH":
            continue
        for name in sorted(EXPLOSION, key=len, reverse=True):
            if o.name == name or o.name.startswith(name + ".") or o.name.startswith(name + "_"):
                gefunden.setdefault(name, []).append(o)
                break
        else:
            print("  unbekannter Körper:", o.name)
    return gefunden


def rahmen(objekte):
    ecken = [o.matrix_world @ Vector(e) for o in objekte for e in o.bound_box]
    lo = Vector([min(e[i] for e in ecken) for i in range(3)])
    hi = Vector([max(e[i] for e in ecken) for i in range(3)])
    return lo, hi


def licht(name, ort, ziel, watt, groesse):
    l = bpy.data.lights.new(name, "AREA")
    l.energy = watt
    l.size = groesse
    o = bpy.data.objects.new(name, l)
    bpy.context.scene.collection.objects.link(o)
    o.location = ort
    o.rotation_euler = (Vector(ziel) - Vector(ort)).to_track_quat("-Z", "Y").to_euler()
    return o


def kamera_auf(kam, lo, hi, richtung, rand=1.12):
    """Kamera aus der gegebenen Richtung so weit weg stellen, dass alles zwischen lo und hi im Bild ist."""
    mitte = (lo + hi) / 2
    r = Vector(richtung).normalized()
    kam.rotation_euler = (-r).to_track_quat("-Z", "Y").to_euler()
    bpy.context.view_layer.update()
    szene = bpy.context.scene
    seite = szene.render.resolution_x / szene.render.resolution_y
    halb_b = math.atan(kam.data.sensor_width / 2 / kam.data.lens)
    halb_h = math.atan(math.tan(halb_b) / seite)
    rechts = kam.rotation_euler.to_matrix() @ Vector((1, 0, 0))
    oben = kam.rotation_euler.to_matrix() @ Vector((0, 1, 0))
    abstand = 0.0
    for x in (lo.x, hi.x):
        for y in (lo.y, hi.y):
            for z in (lo.z, hi.z):
                p = Vector((x, y, z)) - mitte
                tief = p.dot(r)
                abstand = max(abstand, abs(p.dot(rechts)) / math.tan(halb_b) + tief, abs(p.dot(oben)) / math.tan(halb_h) + tief)
    kam.location = mitte + r * abstand * rand
    kam.data.clip_start = 0.005
    kam.data.clip_end = 5


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    p = argparse.ArgumentParser(prog="tools/render")
    p.add_argument("modell")
    p.add_argument("ziel")
    p.add_argument("--farbe", default="#1c7c8c", help="Farbe von Wanne und Deckel")
    p.add_argument("--led", default="#2f7bff", help="Farbe der beiden LEDs unter dem Knopf")
    p.add_argument("--proben", type=int, default=128, help="Strahlen je Bildpunkt (mehr = weniger Rauschen, dauert länger)")
    p.add_argument("--breite", type=int, default=1920)
    p.add_argument("--nur", choices=["render", "explosion", "knopf"], help="nur dieses eine Bild")
    p.add_argument("--frei", action="store_true",
                   help="ohne Boden und Bodenschatten: freigestelltes Bild mit durchsichtigem Hintergrund, z. B. für ein Startbild")
    a = p.parse_args(argv)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=a.modell)
    teile = koerper()
    fehlt = [n for n in EXPLOSION if n not in teile]
    if fehlt:
        sys.exit(f"In {a.modell} fehlen: {', '.join(fehlt)}")

    schale = material("Gehäuse", farbe(a.farbe), rauheit=0.42)
    stoffe = {
        "Wanne": schale,
        "Deckel": schale,
        # durchsichtig gedrucktes Filament ist nicht klar wie Glas, sondern leicht milchig
        "Knopf": material("Knopf", (0.92, 0.96, 1.0, 1.0), rauheit=0.32, durchsichtig=1.0),
        "Platine": material("Platine", farbe("#14602f"), rauheit=0.35),
        "Akku": material("Akku", farbe("#c8a22a"), rauheit=0.38, metall=0.55),
        "USB-Buchse": material("USB-Buchse", farbe("#c9ccd1"), rauheit=0.25, metall=1.0),
        "Taster": material("Taster", farbe("#2a2a2c"), rauheit=0.4),
        "Kamerakopf": material("Kamerakopf", farbe("#18191b"), rauheit=0.3),
        "LED-1": material("LED", (1, 1, 1, 1), leuchten=farbe(a.led), staerke=900),
    }
    stoffe["LED-2"] = stoffe["LED-1"]
    for name, objekte in teile.items():
        for o in objekte:
            o.data.materials.clear()
            o.data.materials.append(stoffe[name])

    szene = bpy.context.scene
    szene.render.engine = "CYCLES"
    szene.cycles.device = "CPU"
    szene.cycles.samples = a.proben
    szene.cycles.use_denoising = True
    szene.render.resolution_x = a.breite
    szene.render.resolution_y = round(a.breite * 0.6)
    szene.render.image_settings.file_format = "PNG"
    try:
        szene.view_settings.view_transform = "Standard"  # Farben so, wie sie angegeben sind
    except TypeError:
        pass

    # Der Hintergrund bleibt durchsichtig, tools/render legt danach ein helles Grau darunter. Die Umgebung
    # leuchtet nur schwach, damit nichts absäuft; der Boden fängt nur die Schatten.
    szene.render.film_transparent = True
    welt = bpy.data.worlds.new("Welt")
    welt.use_nodes = True
    welt.node_tree.nodes["Background"].inputs["Color"].default_value = (0.80, 0.84, 0.90, 1)
    welt.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.30
    szene.world = welt

    lo, hi = rahmen([o for objekte in teile.values() for o in objekte])
    mitte = (lo + hi) / 2
    if not a.frei:
        bpy.ops.mesh.primitive_plane_add(size=4, location=(mitte.x, mitte.y, lo.z))
        boden = bpy.context.active_object
        boden.is_shadow_catcher = True

    # Hauptlicht von vorn oben, Aufheller von der anderen Seite, Kante von hinten
    licht("Hauptlicht", mitte + Vector((0.10, -0.22, 0.28)), mitte, 1.6, 0.22)
    licht("Aufheller", mitte + Vector((-0.20, 0.18, 0.16)), mitte, 0.45, 0.30)
    licht("Kante", mitte + Vector((0.25, 0.20, 0.10)), mitte, 0.8, 0.12)

    kam = bpy.data.objects.new("Kamera", bpy.data.cameras.new("Kamera"))
    kam.data.lens = 85
    szene.collection.objects.link(kam)
    szene.camera = kam

    os.makedirs(a.ziel, exist_ok=True)

    def bild(name):
        if a.nur and a.nur != name:
            return False
        szene.render.filepath = os.path.join(a.ziel, name + ".png")
        return True

    if bild("render"):
        kamera_auf(kam, lo, hi, (0.80, -1.0, 0.62))
        bpy.ops.render.render(write_still=True)

    if bild("knopf"):
        k_lo, k_hi = rahmen(teile["Knopf"])
        rand = Vector((0.011, 0.007, 0.004))
        kamera_auf(kam, k_lo - rand, k_hi + rand, (0.55, -1.0, 0.95))
        bpy.ops.render.render(write_still=True)

    if bild("explosion"):
        for name, objekte in teile.items():
            for o in objekte:
                o.matrix_world.translation.z += EXPLOSION[name] * MM
        bpy.context.view_layer.update()
        e_lo, e_hi = rahmen([o for objekte in teile.values() for o in objekte])
        szene.render.resolution_y = round(a.breite * 0.75)
        kamera_auf(kam, e_lo, e_hi, (0.80, -1.0, 0.55))
        bpy.ops.render.render(write_still=True)


main()
