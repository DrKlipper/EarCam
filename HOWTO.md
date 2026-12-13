# EarCam HowTo: Kapitel fürs Video und Anleitung zum Nachmachen

Jedes Kapitel hat zwei Teile: **Im Video** sind die Stichpunkte zum Erzählen, **So geht's** sind die
Befehle in der Reihenfolge, in der man sie tippt. Hintergründe und Sackgassen stehen in
[docs/protokoll.md](docs/protokoll.md).

Platzhalter: `<IP>` ist die Adresse der Kamera im Heimnetz, `<Version>` der Name eines Builds.

## Vorab: einmal einrichten

Linux auf x86_64 oder macOS, jeweils mit git, curl, make und tar. Alle Befehle laufen im Projektordner.
Unter macOS zusätzlich ein Docker-Dienst für den Firmware-Build, am einfachsten OrbStack:

```bash
xcode-select --install              # nur macOS: git, make und Co., falls noch nicht da
brew install --cask orbstack        # nur macOS: danach OrbStack einmal starten
```

```bash
./setup.sh
```

Holt ESP-IDF, das Taixin-SDK mit Compiler und den Flash-Algorithmus in den Projektordner (rund 5 GB)
und baut die Firmware für den Adapter. Python nimmt das Skript vom Rechner (3.10 bis 3.14) oder lädt ein
eigenes in den Projektordner. Im System wird nichts installiert; fehlt eins der vier Programme oben, nennt
das Skript den Befehl dafür und fragt vorher.

Unter macOS läuft der C-SKY-Compiler, den es nur für Linux x86_64 gibt, in einem Linux-Container:
`tools/fw` wechselt von selbst über `tools/linux` hinein, auf Apple Silicon übersetzt Rosetta. Alles
andere, vor allem das Flashen über USB, läuft direkt auf dem Mac. Fehlt beim Einrichten noch Docker,
lässt `setup.sh` nur das SDK aus; nach dem Installieren `./setup.sh` einfach noch einmal.

```bash
sudo usermod -aG dialout "$USER"
```

Nur unter Linux und nur nötig, wenn `setup.sh` am Ende darauf hinweist. Danach ab- und wieder anmelden.

Drei Regeln für alles Weitere:

- **Strom:** `tools/txw` setzt die Kamera zurück, dabei fällt ihre Selbsthaltung weg. Also die
  Ein/Aus-Taste die ganze Zeit halten oder das Ladekabel an die Kamera stecken (Ladegerät, nicht PC).
- **Ein Port:** Der Adapter hat nur eine serielle Schnittstelle. `tools/camlog` und `tools/caplog`
  laufen nie gleichzeitig mit `tools/txw` oder `tools/poke`.
- **Privates:** Dumps und Logs landen in `lokal/` und bleiben dort. Sie enthalten Seriennummer,
  MAC-Adressen, WLAN-Namen und später das WLAN-Passwort.

---

## 1. Das Problem und das Ziel

**Im Video**

- Billige WLAN-Ohrkamera, läuft ab Werk nur mit Handy-App und eigenem WLAN `Suear-…`.
- Ziel: Die Kamera bucht sich selbst ins Heim-WLAN ein und liefert einen Stream für VLC und OBS.
- Neuer Zweck: nicht mehr ins Ohr, sondern kleine Inspektionskamera, die WLAN-Lupe.
- Teaser: das fertige Bild-im-Bild in OBS (Bild 09).

**So geht's**

Kein Befehl. Das braucht man:

- die Ohrkamera mit dem Chip TXW816-810
- einen ESP32-C3 SuperMini, vier dünne Drähte und einen Lötkolben
- ein USB-Ladegerät für die Kamera
- ein WLAN mit 2,4 GHz und WPA2
- fürs Gehäuse einen 3D-Drucker mit 0,4-mm-Düse und etwas durchsichtiges Filament

## 2. Aufschrauben: was steckt drin?

**Im Video**

- Das Gehäuse ist verklebt und überlebt das Öffnen nicht.
- Drin: lange schmale Platine, Li-Po-Akku, Flexkabel zur Kameraspitze.
- Chip: TXW816-810 von Taixin, WLAN-SoC mit Kamera-Schnittstelle. 1 MB Flash sitzt im Chip.
- CPU ist eine C-SKY CK803, weder ARM noch RISC-V.
- Zeigen: Bilder 01 bis 06.

**So geht's**

Gehäuse aufhebeln, der Akku bleibt angesteckt. Auf der Rückseite der Platine liegen die Testpads:

| Pad | Funktion |
|---|---|
| CLK | Debug-Takt |
| TMS | Debug-Daten |
| DP | Boot-Log der Kamera (UART, nur Senden) |
| GND | Masse |

CLK und TMS sind kein normales JTAG oder SWD, sondern das Zweidraht-Protokoll von C-SKY.

## 3. Der Programmieradapter

**Im Video**

- Üblich wäre ein STM32 Blue Pill mit CK-Link-Firmware. Der war nicht da, ein ESP32-C3 SuperMini schon.
- Das Projekt txw81x-jtag2-esp32c3 hat das Protokoll schon für den C3 neu geschrieben.
- Eigene Arbeit: Portierung von Arduino auf ESP-IDF, alles im Projektordner.
- Grenze des C3: nur eine USB-Schnittstelle, Log und Programmer teilen sich den Port.
- Linux-Falle: Beim Öffnen des Ports springt der C3 in den Download-Modus (macOS genauso).

**So geht's**

C3 per USB anstecken und die Firmware aufspielen. Gebaut hat sie schon `setup.sh`.

```bash
tools/idf flash
```

Test ohne Kamera:

```bash
tools/txw id
```

Richtig ist `HID=0xffffffff` und danach der Abbruch `could not halt the CPU`. Der Adapter antwortet
also, es hängt nur noch kein Chip dran.

Antwortet der C3 gar nicht, steckt er im Download-Modus. USB ab- und anstecken hilft, oder:

```bash
.idf/tools/python_env/idf*_env/bin/python -m esptool --chip esp32c3 --after watchdog-reset chip-id
```

Hintergrund: Linux und macOS heben beim Öffnen des Ports die Leitungen DTR und RTS an. Nimmt ein
Programm sie in der falschen Reihenfolge zurück, deutet der C3 das als Befehl zum Flashen. Die Werkzeuge
in `tools/` nehmen deshalb erst RTS zurück, dann DTR.

Den Port sucht `tools/c3port`: unter Linux `/dev/serial/by-id/usb-Espressif*`, unter macOS
`/dev/cu.usbmodem*`. Hängt noch ein anderes Gerät dran, den Port vorgeben, etwa
`TXW_PORT=/dev/cu.usbmodem1101 tools/txw id` (bei `tools/idf` heißt die Variable `ESPPORT`).

## 4. Erster Kontakt und Backup

**Im Video**

- Vier Drähte, und der Chip antwortet auf Anhieb.
- Erster Flash-Zugriff: `flashInit` kommt nicht zurück, die Kamera ist aus.
- Lösung im SDK: ein Init-Skript mit Peripherie-Reset. Der löscht die Selbsthaltung, also Taste halten.
- Zweiter Dump ist nicht identisch: 1.761 Byte, immer in 16-Byte-Stücken, um `0xC00` versetzt.
- Ursache: Der CPU-Cache liefert alte Zeilen. Gegenmittel: Cache vor dem Lesen leeren.
- Pointe: An 118 Stellen waren beide Dumps gleich falsch. Zwei gleiche Dumps waren kein Beweis.

**So geht's**

Verdrahten. Die Kamera läuft aus ihrem Akku, eine Versorgungsleitung gibt es nicht.

| Kamera-Pad | ESP32-C3 SuperMini |
|---|---|
| CLK | GPIO7 |
| TMS | GPIO5 |
| DP | GPIO20 |
| GND | GND |

Boot-Log ansehen, dann die Kamera einschalten: Taste halten, bis die grüne LED angeht. Strg+C beendet.

```bash
tools/camlog
```

Chip ansprechen. Dabei die Ein/Aus-Taste gedrückt halten.

```bash
tools/txw id
```

Richtig sind `HID=0x14039322`, `flashInit -> 0x00000000` und `ID=0xc41460c4`. Meldet das Werkzeug
`The camera lost power`, war die Taste nicht durchgehend gedrückt.

Original-Firmware sichern, 1 MB in fünf bis sieben Minuten. Nach einem Abbruch setzt `--resume` fort.

```bash
tools/txw dump lokal/dumps/stock1.bin
```

Kamera aus- und einschalten, dann ein zweites Mal sichern:

```bash
tools/txw dump lokal/dumps/stock2.bin
```

Vergleichen. Sind beide gleich, wird daraus das Backup:

```bash
cmp lokal/dumps/stock1.bin lokal/dumps/stock2.bin && cp lokal/dumps/stock1.bin lokal/dumps/stock-backup.bin
```

Hintergrund: `tools/txw` hält die CPU an, schaltet den Watchdog ab, setzt die Peripherie zurück, leert
den Cache und lädt Taixins Flash-Algorithmus ins RAM der Kamera. Erst der liest den Flash. Nach jedem
Aufruf steht die Kamera, bis sie aus- und wieder eingeschaltet wird.

Wer mag, prüft vor dem ersten Flashen das Schreiben im leeren Bereich. Vier Minuten, mit Ladekabel:

```bash
tools/flashtest
```

## 5. Vom Forum zur ersten Firmware

Dieses Kapitel fasst zusammen, wie wir die Kamera kennengelernt haben. Nachbauen muss man es nicht:
Alles, was dabei herauskam, steckt in der Firmware aus Kapitel 6.

**Im Video**

- Im Elektroda-Forum hat jemand dieselbe Platine zerlegt: Pads, Boot-Log, Dump.
- Dort liegt auch der Code: das Taixin-SDK mit Compiler (OpenTXW81X) und OpenBeken, das daraus
  eine Firmware mit WLAN und RTSP baut. Im Forum bootete sie auf dem Otoskop, aber ohne Bild.
- Darauf aufbauend haben wir die Hardware Stück für Stück geprüft: Pins, Taster, LEDs und Sensoren
  per Debugger, ohne zu flashen.
- Als Probe lief zuerst OpenBeken mit unseren Anpassungen: Heimnetz mit WPA2, erstes Bild, OBS.

Die Stolpersteine:

- **Falscher Sensor:** Das Forum vermutete einen Hynix HI708. Es ist ein BYD BF20A6, und genau der
  Treiber fehlt im SDK. Die Init-Tabelle kommt jetzt aus dem eigenen Backup.
- **„Der Akku ist leer“:** Die Kamera lief an und ging wieder aus, auch mit vollem Akku. Man muss die
  Taste halten, bis die grüne LED angeht.
- **Platine ungleich Schaltplan:** Die Selbsthaltung sitzt auf PA3 statt PA2, und der LED-Ring leuchtet
  nur, wenn PC4 und PC5 beide an sind.
- **Falsche Farben:** Das erste Bild sah aus wie eine Tontrennung (Bild 08). Die Datenleitungen D5 und
  D6 sind auf der Platine vertauscht.
- **Verzug:** Die Kamera kündigte eine Tonspur an und hat gar kein Mikrofon. Player warteten darauf.
- **Erfolg im Log, nichts im Bild:** Das SDK hatte den I2C-Bus zum Sensor längst geschlossen. Seitdem
  liest die Firmware jeden Wert zurück.

**So geht's**

Die Quellen:

- [Elektroda: Otoskope mit TXW816-810](https://www.elektroda.com/rtvforum/topic4129331.html)
- [OpenTXW81X: Taixin-SDK mit Compiler](https://github.com/NonPIayerCharacter/OpenTXW81X)
- [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App)

Hardware prüfen mit `tools/poke`. Es hält die CPU an, der Flash bleibt unberührt, und eine Taste muss
dabei nicht gehalten werden. Alle Pins mit Modus und Pegel:

```bash
tools/poke gpio
```

Taster finden: 20 Sekunden lang drücken, das Werkzeug meldet jeden Wechsel.

```bash
tools/poke buttons
```

LEDs einzeln schalten. Tasten 1 bis 5 schalten PA0, PA2, PA11, PC4 und PC5, `q` beendet.

```bash
tools/poke leds
```

Kennung des Bildsensors lesen. Richtig ist `0x20 0xA6`.

```bash
tools/poke i2cread cam 0x6e 0xfc 2
```

Zum Schluss ausschalten. Vorher steht die CPU, und die Taste tut nichts.

```bash
tools/poke off
```

Den Sensortreiber aus dem eigenen Backup erzeugen. Im Patch steckt er schon, der Befehl zeigt nur,
woher er kommt.

```bash
tools/gen_bf20a6.py lokal/dumps/stock-backup.bin build/sensor_bf20a6.c
```

Den OpenBeken-Stand baut `tools/obk`. Flashen und Bedienung stehen im Protokoll, Abschnitte 17 bis 29.

## 6. Die Firmware „EarWaxoscope“

**Im Video**

- Warum ohne OpenBeken: MQTT, Home Assistant und Steckdosentreiber kosten Speicher, der beim
  Streamen knapp ist.
- Weg: das Beispielprojekt des SDK nehmen und seine zwei leeren Haken füllen.
- Einrichtung per Handy: Es meldet von selbst „Im WLAN anmelden“ und öffnet die Seite.
- 4,7 s nach dem Einschalten im Heimnetz.
- Webseite mit Vorschaubild, Bildreglern, Akku und Log. Der Lagesensor dreht das Bild um 180°.
- Die Panne: „Sendeleistung hoch“ legt den Sender lahm, und die Einstellung war gespeichert.
  Rettung von selbst: Der Akku fällt unter 3,6 V, die Firmware schaltet zurück und ist wieder im Netz.

**So geht's**

Bauen. Ohne `APP_VERSION` heißt der Build `efw-<Datum>-<Zeit>`.

```bash
APP_VERSION=efw-6 tools/fw
```

Zum ersten Mal aufspielen, mit Ladekabel an der Kamera. Das löscht den ganzen Chip und dauert fünf
bis sieben Minuten. Vorher muss das Backup aus Kapitel 4 da sein. Ohne `--yes` wird nichts geschrieben.

```bash
tools/txw write build/firmware/efw-6/EarWaxoscope_efw-6.bin --yes
```

Spätere Versionen aufspielen, WLAN und Einstellungen bleiben:

```bash
tools/txw write build/firmware/<Version>/EarWaxoscope_<Version>.bin --no-chip-erase --yes
```

Bricht das Schreiben ab (`wblkf mismatch`), hatte die Kamera kurz keinen Strom. Weiter geht es mit dem
Block nach dem letzten `ok`, hier nach `block 47/119 0x02e000 ok`:

```bash
tools/txw write build/firmware/<Version>/EarWaxoscope_<Version>.bin --skip-erase --start 0x2f000 --precheck --yes
```

`--skip-erase` löscht nicht noch einmal, `--precheck` prüft vor jedem Block, dass er leer ist.

Erster Start: Log mitschreiben, Kamera einschalten.

```bash
tools/caplog
```

Heimnetz einrichten:

1. Handy mit dem WLAN `EarWaxoscope_…` verbinden. Die Seite öffnet sich von selbst, sonst `http://192.168.4.1/`.
2. „Netzwerke suchen“, Heimnetz antippen, Passwort eingeben, „Speichern und verbinden“.
3. Die Kamera startet neu. Ihre IP steht im Log.

Im Heimnetz liegt die Webseite unter `http://<IP>/`, alle Aufrufe mit Beispielen unter `http://<IP>/#info`.
Bild in VLC, Log über WLAN, Einzelbild und Messwerte:

```bash
vlc --no-audio --network-caching=100 rtsp://<IP>:7070/webcam
```

```bash
nc <IP> 9000
```

```bash
curl -o bild.jpg http://<IP>/snap.jpg
```

```bash
curl http://<IP>/api/status
```

Taste an der Kamera: einmal kurz hält das Bild an, zweimal kurz schaltet den LED-Ring, drei Sekunden
halten schaltet aus. Das gilt ab `efw-6`. Dieser Stand ist gebaut, lief laut Protokoll aber noch nicht
auf der Kamera.

Zurück zur Original-Firmware:

```bash
tools/txw write lokal/dumps/stock-backup.bin --yes
```

Für Entwickler: Die Anwendung liegt in `src/firmware/main/`, die Webseite in
`src/firmware/web/index.html`. Änderungen am SDK in `extern/OpenTXW81X` schreibt `tools/fw-patch` als
Patch zurück ins Projekt.

## 7. Live in OBS

**Im Video**

- Der Verzug ist in OBS zuerst viel größer als in VLC, weil FFmpeg puffert.
- Feste IP im Router, damit OBS die Kamera morgen noch findet.
- Szene: Tisch-Kamera bildschirmfüllend, EarCam als Bild-im-Bild unten rechts.

**So geht's**

1. Quellen → „+“ → Medienquelle.
2. „Lokale Datei“ abwählen, Eingabe `rtsp://<IP>:7070/webcam`.
3. Netzwerkpufferung 0 MB, Hardwaredekodierung aus.
4. Wiederverbindungsverzögerung 2 s, „Neustart der Wiedergabe, wenn Quelle aktiv wird“ an.
5. Ins Feld „FFmpeg-Optionen“:

```text
fflags=nobuffer flags=low_delay max_delay=0 reorder_queue_size=0 probesize=32 analyzeduration=0
```

Ruckelt das Bild, zusätzlich `rtsp_transport=tcp` eintragen. Der Bildsensor ist um 90° gedreht
eingebaut, das gleicht „Transformieren → 90° drehen“ aus.

## 8. Ein neues Gehäuse

**Im Video**

- Messblatt: A4 mit Passmarken drucken, Teile drauflegen, fotografieren, im entzerrten Foto messen.
- Vergleich mit dem Messschieber: Breiten und Durchmesser treffen auf 0,1 mm, die Dicke stehender Teile nicht.
- Konzept: Der Ring am Kamerakopf sitzt in einer Nut, zwei Halbschalen, oben und unten flach, USB hinten.
- Buchsenleiste 4 × 1,27 mm zum Flashen, damit das Löten entfällt.
- Rastung: Die erste Idee bräuchte 50 % Dehnung. Der Federsteg kommt mit 0,75 % aus.
- Knopf: länglich und durchsichtig gedruckt, damit ist er Knopf und LED-Fenster zugleich.
- Der erste Druck passt: Der Deckel rastet, der Knopf schaltet.

**So geht's**

Nur drucken: Die drei Dateien in `cad/druck/` liegen schon in Druckrichtung.

| Datei | Hinweis |
|---|---|
| `earcam-wanne.3mf` | steht auf ihrem Boden |
| `earcam-deckel.3mf` | liegt auf der Trennfläche |
| `earcam-knopf.3mf` | durchsichtiges Filament, volle Füllung |

Gerechnet ist mit 0,4-mm-Düse und 0,2 mm Schichthöhe, ohne Stützen.

Zusammenbau: Akku in die Wanne, Platine darüber, den Ring des Kamerakopfs in die Nut legen. Knopf von
innen in den Deckel legen, Deckel aufdrücken, bis er rastet.

Eigene Teile ausmessen: Messblatt erzeugen und mit 100 % drucken. Die Kontrollstrecke von 100 mm nachmessen.

```bash
tools/messblatt.py pdf
```

Teile mittig aufs Blatt legen und senkrecht von oben fotografieren: mindestens 40 cm Abstand,
heranzoomen, alle neun Ringe im Bild, kein Blitz. Dann entzerren:

```bash
tools/messblatt.py foto cad/fotos/foto1.jpg
```

Das Ergebnis `foto1.entzerrt.png` liegt neben dem Foto und trägt ein rotes Millimeterraster.

Kanten entlang einer Strecke suchen, Angaben in Millimetern im Messfeld (Null ist links oben):

```bash
tools/messblatt.py foto cad/fotos/foto1.jpg --profil 40,80,70,80
```

Gemessen wird in der Blattebene. Dicken und Höhen misst der Messschieber.

Maße ändern: in `cad/gehaeuse.py` die Zeile in der Tabelle `MASSE` anpassen, dann neu rechnen.
`--schnell` lässt die Bilder weg.

```bash
tools/cad
```

## 9. Womit Gehäuse und Bilder entstanden sind

**Im Video**

- Das Gehäuse ist eine Textdatei: ein Python-Skript mit 77 Maßen, keine Maus im CAD.
- SolidCraft rechnet ohne Fenster und prüft selbst, ob Teile aneinanderstoßen.
- Ein nachgemessenes Maß ändert eine Zeile, der Rest rechnet sich neu.
- Die Schnittbilder kommen direkt aus dem CAD, die Farbbilder aus Blender.
- Erster Render-Versuch: alles ausgebrannt. Das Modell ist nur 10 cm lang, dafür reichen 1 bis 2 Watt Licht.

**So geht's**

| Werkzeug | Wofür | Aufruf |
|---|---|---|
| `cad/gehaeuse.py` | erzeugt aus der Tabelle `MASSE` das Befehlsskript `cad/gehaeuse.json` | über `tools/cad` |
| SolidCraft (`solidcraft-cli`) | parametrisches 3D-CAD: rechnet das Skript, prüft Kollisionen, exportiert 3MF, STEP und GLB | `tools/solidcraft` |
| `cad/bauhilfe.py` mit Pillow | schneidet die Bilder zu und setzt die Querschnitte nebeneinander | über `tools/cad` |
| Blender mit Cycles | Farbbild, Explosionsansicht und Nahaufnahme vom Knopf | `tools/render` |
| `tools/messblatt.py` mit Pillow | Messblatt als PDF, Fotos entzerren und ausmessen | Kapitel 8 |

| Bilder in `docs/bilder/` | Quelle |
|---|---|
| 10, 11 | `tools/messblatt.py foto` |
| 12 bis 19, 23, 24 | SolidCraft, über `tools/cad` |
| 20 bis 22 | Blender, über `tools/render` |

SolidCraft einrichten: Das AppImage selbst laden und nach `~/Applications/solidcraft-linux-x86_64.appimage`
legen, oder den Ort mit `SOLIDCRAFT_APPIMAGE=…` vorgeben. Der erste Aufruf entpackt es nach `.solidcraft/`.
Das geht nur unter Linux; unter macOS bleiben die fertigen Druckdateien in `cad/druck/`.

So sieht ein Befehlsskript aus, ein Klotz mit Loch als `test.json`:

```json
{
  "commands": [
    {"command": "solid.box", "params": {"length": 30, "width": 20, "height": 10, "body_name": "Testklotz"}},
    {"command": "solid.cylinder", "params": {"base": [15, 10, 0], "axis": [0, 0, 1], "radius": 4, "height": 10, "operation": "cut"}}
  ]
}
```

Rechnen und exportieren, dann Maße und Volumen ausgeben:

```bash
tools/solidcraft run test.json --out test.3mf
```

```bash
tools/solidcraft eval test.json
```

`eval` meldet 5497,35 mm³. Das ist 30 · 20 · 10 − π · 4² · 10, der Kern rechnet also richtig.

Ein Maß am Gehäuse ausprobieren, ohne die Datei zu ändern:

```bash
tools/solidcraft run cad/gehaeuse.json --param ring_d=14.3 --out probe.3mf
```

Farbbilder rendern. Das braucht `cad/gehaeuse.sc` aus `tools/cad` und Blender: die Variable `BLENDER`,
ein `blender` im Pfad oder das Flatpak `org.blender.Blender`. Drei Bilder dauern rund vier Minuten.

```bash
tools/render
```

Schnelle Vorschau in 15 Sekunden:

```bash
tools/render --proben 24 --breite 1100
```

Weitere Optionen: `--nur explosion` rendert ein einzelnes Bild, `--farbe '#c2410c'` ändert die
Gehäusefarbe, `--frei` stellt das Modell für ein Startbild frei.

Hintergrund: SolidCraft schreibt alle Körper mit ihrem Namen in eine GLB-Datei. Blender läuft ohne
Fenster, gibt jedem Körper über den Namen ein Material und rendert auf der CPU.

## Abspann

**Im Video**

- Offen: LED-Ring dimmen, Lademodus, Buchsenleiste einkleben, LED-Helligkeit durch den Knopf.
- Nicht geplant: Home Assistant und Web-Update.
- Der Rückweg zur Original-Firmware geht jederzeit über das Backup.

**Beim Schnitt**

- Dumps nicht veröffentlichen.
- Seriennummern, MAC-Adressen, Netzname und Schlüsselzeilen im Log unkenntlich machen.
- Den Schaltplan von Taixin verlinken statt abfilmen.
