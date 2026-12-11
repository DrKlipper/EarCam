# EarCam HowTo: Kapitel fürs Video und Anleitung zum Nachmachen

Jedes Kapitel hat zwei Teile: **Im Video** sind die Stichpunkte zum Erzählen, **So geht's** sind die
Befehle in der Reihenfolge, in der man sie tippt. Die Hintergründe und alle Sackgassen stehen in
[docs/protokoll.md](docs/protokoll.md).

Platzhalter: `<IP>` ist die Adresse der Kamera im Heimnetz, `<Version>` der Name eines Builds.

## Vorab: einmal einrichten

Linux auf x86_64 mit git, curl, make und tar. Alle Befehle laufen im Projektordner.

```bash
./setup.sh
```

Holt ESP-IDF, das Taixin-SDK mit Compiler und den Flash-Algorithmus in den Projektordner (rund 5 GB)
und baut die Firmware für den Adapter. Python nimmt das Skript vom Rechner (3.10 bis 3.14) oder lädt ein
eigenes in den Projektordner. Im System wird nichts installiert; fehlt eins der vier Programme oben, nennt
das Skript den Befehl dafür und fragt vorher.

```bash
sudo usermod -aG dialout "$USER"
```

Nur nötig, wenn `setup.sh` am Ende darauf hinweist. Danach ab- und wieder anmelden.

Drei Regeln für alles Weitere:

- **Strom:** `tools/txw` setzt die Kamera zurück, dabei fällt ihre Selbsthaltung weg. Also die
  Ein/Aus-Taste die ganze Zeit halten oder das Ladekabel an die Kamera stecken (Ladegerät, nicht PC).
- **Ein Port:** Der Adapter hat nur eine serielle Schnittstelle. `tools/camlog` und `tools/caplog`
  laufen nie gleichzeitig mit `tools/txw` oder `tools/poke`. Wer unsicher ist: `fuser -v /dev/ttyACM0`.
- **Privates:** Dumps und Logs landen in `lokal/` und bleiben dort. Sie enthalten Seriennummer,
  MAC-Adressen, WLAN-Namen und später das WLAN-Passwort.

---

## 1. Das Problem und das Ziel

**Im Video**

- Billige WLAN-Ohrkamera, läuft ab Werk nur mit Handy-App.
- Sie spannt ein eigenes WLAN `Suear-…` auf: jedes Mal umverbinden, am PC nur umständlich.
- Ziel: Die Kamera bucht sich selbst ins Heim-WLAN ein und liefert einen Stream für VLC und OBS.
- Neuer Zweck: nicht mehr ins Ohr, sondern kleine Inspektionskamera, die WLAN-Lupe.
- Teaser: das fertige Bild-im-Bild in OBS (Bild 09).

**So geht's**

Kein Befehl. Das braucht man:

- die Ohrkamera mit dem Chip TXW816-810
- einen ESP32-C3 SuperMini als Programmieradapter
- vier dünne Drähte und einen Lötkolben
- ein USB-Ladegerät für die Kamera
- ein WLAN mit 2,4 GHz und WPA2
- fürs Gehäuse einen 3D-Drucker mit 0,4-mm-Düse und etwas durchsichtiges Filament

## 2. Aufschrauben: was steckt drin?

**Im Video**

- Das Gehäuse ist verklebt und überlebt das Öffnen nicht.
- Drin: lange schmale Platine, Li-Po-Akku, Flexkabel zur Kameraspitze.
- Chip: TXW816-810 von Taixin, WLAN-SoC mit Kamera-Schnittstelle und JPEG-Einheit.
- CPU ist eine C-SKY CK803, weder ARM noch RISC-V. 1 MB Flash sitzt im Chip.
- Auf dem Flexkabel steht „20A6“, der erste Hinweis auf den Bildsensor.
- Zeigen: Bilder 01 bis 06.

**So geht's**

Gehäuse aufhebeln, der Akku bleibt angesteckt. Auf der Rückseite der Platine liegen die Testpads:

| Pad | Funktion |
|---|---|
| CLK | Debug-Takt |
| TMS | Debug-Daten |
| DP | Boot-Log der Kamera (UART, nur Senden) |
| GND | Masse |

CLK und TMS sind kein normales JTAG oder SWD, sondern das Zweidraht-Protokoll von C-SKY. Dafür
braucht es den Adapter aus Kapitel 4.

## 3. Hat das schon jemand gemacht?

**Im Video**

- Ja: Im Elektroda-Forum wurde 2025 dieselbe Platine zerlegt und ausgelesen.
- Die alternative Firmware OpenTXW81X bootete dort, zeigte aber kein Bild.
- Zwei Wege: Brücke über einen PC, oder eigene Firmware. Entscheidung: eigene Firmware.
- Erst die Toolchain-Frage: Compiler und Taixin-SDK liegen offen vor.
- Detektivgeschichte: Das Forum vermutete einen Hynix HI708. Erkannt wird aber die ID `0x20a6`
  auf Adresse `0x6E`, das ist der BYD BF20A6.
- Genau dieser Treiber fehlt im SDK. Das erklärt wahrscheinlich das fehlende Bild im Forum.

**So geht's**

Die drei wichtigsten Quellen:

- [Elektroda: Otoskope mit TXW816-810](https://www.elektroda.com/rtvforum/topic4129331.html)
- [OpenTXW81X: Taixin-SDK mit Compiler](https://github.com/NonPIayerCharacter/OpenTXW81X)
- [esp32-camera: Kennung des BF20A6](https://github.com/espressif/esp32-camera/blob/master/driver/include/sensor.h)

Gibt es einen Compiler für den Chip? Nach `./setup.sh` liegt er im Projekt:

```bash
extern/OpenTXW81X/tools/gcc/bin/csky-elfabiv2-gcc --version
```

Welche Sensortreiber bringt das SDK mit?

```bash
ls extern/OpenTXW81X/sdk/lib/bus/iic/sensor/*.c
```

`sensor_bf20a6.c` steht nur in der Liste, weil unser Patch ihn schon eingespielt hat (Kapitel 7).

## 4. Der Programmieradapter

**Im Video**

- Üblich wäre ein STM32 Blue Pill mit CK-Link-Firmware. Der war nicht da, ein ESP32-C3 SuperMini schon.
- Lässt sich das CK-Link-Hex für einen RP2040 umbauen? Nein, es ist fertiger STM32-Maschinencode.
- Das Projekt txw81x-jtag2-esp32c3 hat das Protokoll schon für den C3 neu geschrieben.
- Eigene Arbeit: Portierung von Arduino auf ESP-IDF, alles im Projektordner.
- Grenze des C3: nur eine USB-Schnittstelle, Log und Programmer teilen sich den Port.
- Linux-Falle: Beim Öffnen des Ports springt der C3 in den Download-Modus.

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

Hintergrund: Linux hebt beim Öffnen des Ports die Leitungen DTR und RTS an. Nimmt ein Programm sie
in der falschen Reihenfolge zurück, deutet der C3 das als Befehl zum Flashen. Die Werkzeuge in
`tools/` nehmen deshalb erst RTS zurück, dann DTR.

Nach Änderungen in `src/programmer/` neu bauen:

```bash
tools/idf build
```

## 5. Erster Kontakt und Backup

**Im Video**

- Vier Drähte, und der Chip antwortet auf Anhieb.
- Boot-Log: bei 115200 Baud Zeichensalat, die automatische Suche findet 921600.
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

Boot-Log ansehen, dann die Kamera einschalten. Strg+C beendet, die Aufzeichnung liegt in `lokal/logs/`.

```bash
tools/camlog
```

Chip ansprechen. Dabei die Ein/Aus-Taste gedrückt halten.

```bash
tools/txw id
```

Richtig sind `HID=0x14039322`, `flashInit -> 0x00000000` und `ID=0xc41460c4`. Meldet das Werkzeug
`The camera lost power`, war die Taste nicht durchgehend gedrückt: Kamera einschalten und noch einmal.

Original-Firmware sichern, 1 MB in fünf bis sieben Minuten:

```bash
tools/txw dump lokal/dumps/stock1.bin
```

Abgebrochen? Mit `--resume` geht es an der Stelle weiter:

```bash
tools/txw dump lokal/dumps/stock1.bin --resume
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

## 6. Die Hardware verstehen, ohne zu flashen

**Im Video**

- `tools/poke`: CPU anhalten und Pins per Debugger schalten, der Flash bleibt unberührt.
- Fund: Beide Tasten hängen an PA13, im Schaltplan von Taixin steht nur eine.
- „Der Akku ist leer“: Die Kamera läuft an und geht wieder aus. Mit vollem Akku passiert dasselbe.
- Die Einschaltroutine aus dem Backup erklärt es: Taste halten, bis die grüne LED angeht.
- Die Platine weicht vom Schaltplan ab: Selbsthaltung auf PA3, LED-Ring nur mit PC4 und PC5 zusammen.
- Irrweg: Der Adapter versorgt den Chip über die Debug-Leitungen mit. Die Kamera wirkt an, obwohl sie aus ist.
- Schreibtest im leeren Flash-Bereich bestanden, der Rückweg zur Original-Firmware ist belegt.

**So geht's**

Original-Firmware einschalten: Taste halten, bis die grüne LED angeht (gut eine Sekunde), dann loslassen.

`tools/poke` braucht keine gedrückte Taste. Alle Pins mit Modus und Pegel:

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

I2C-Busse absuchen, dann die Kennung des Bildsensors lesen. Richtig ist `0x20 0xA6`.

```bash
tools/poke i2c
```

```bash
tools/poke i2cread cam 0x6e 0xfc 2
```

Der Lagesensor antwortet hier nicht. Das Bit-Banging über den Debugger ist ihm zu langsam.

Zum Schluss ausschalten. Vorher steht die CPU, und die Taste tut nichts. Hängt die Kamera am Ladekabel,
erst das Kabel ziehen.

```bash
tools/poke off
```

Boot-Log 60 Sekunden lang aufzeichnen: Befehl starten, dann die Kamera einschalten.

```bash
tools/caplog
```

Schreibtest im leeren Bereich des Flash, rund vier Minuten, mit Ladekabel an der Kamera:

```bash
tools/flashtest
```

Danach alles sichern und mit dem Backup vergleichen. Keine Ausgabe von `cmp` heißt: identisch.

```bash
tools/txw dump lokal/dumps/after-flashtest.bin && cmp lokal/dumps/after-flashtest.bin lokal/dumps/stock-backup.bin
```

## 7. Die erste eigene Firmware: „EarWaxoscope“ auf OpenBeken

Dieser Weg ist durch Kapitel 11 abgelöst. Wer nur nachbauen will, springt dorthin.

**Im Video**

- Warum OpenBeken: bringt WLAN-Einrichtung, Weboberfläche und eine RTSP-Kamera schon mit.
- Sensortreiber: Die Init-Tabelle (198 Registerpaare) kommt aus dem eigenen Backup.
- Volle 640 × 480 statt 480 × 480, dafür ändern sich nur zwei Register.
- Beinahe-Fehler: Die erste Fassung hätte die Kamera nie wieder ausgeschaltet.
- Build-Falle: Eine alte Objektdatei mit alten Pins wäre im Image gelandet.
- Heimnetz: Im Log läuft der WPA2-Handshake bis `WPA_COMPLETED`.
- Fund: Die Funk-Bibliothek schreibt Sitzungsschlüssel ins Log. Das ist abgestellt.

**So geht's**

Den Sensortreiber aus dem eigenen Backup erzeugen. Im Patch steckt er schon, der Befehl zeigt nur,
woher er kommt.

```bash
tools/gen_bf20a6.py lokal/dumps/stock-backup.bin build/sensor_bf20a6.c
```

Hintergrund: Das Boot-Log der Original-Firmware nennt die Adresse ihrer Init-Tabelle. Das Skript
schneidet sie aus dem Backup und ändert nur den Bildausschnitt auf 640 × 480 und die Bildlage.

Bauen. Der erste Lauf holt OpenBeken samt SDK, rund 550 MB.

```bash
APP_VERSION=earwaxoscope-10 tools/obk
```

Flashen, mit Ladekabel an der Kamera. Ohne `--yes` schreibt das Werkzeug nichts.

```bash
tools/txw write extern/OpenBK7231T_App/output/earwaxoscope-10/OpenTXW81X_earwaxoscope-10.bin --yes
```

Das löscht den ganzen Chip und prüft jeden Block gleich nach dem Schreiben. Dauer rund sieben Minuten.

Log zwei Minuten lang mitschreiben, Ladekabel ab, Kamera mit kurzem Tastendruck einschalten:

```bash
tools/caplog 120
```

Heimnetz einrichten: mit dem WLAN `EarWaxoscope_…` verbinden, `http://192.168.4.1/` öffnen, Netz und
Passwort eintragen. Die Kamera startet neu und meldet sich im Heimnetz an. Ausschalten: Taste drei
Sekunden halten.

## 8. Das erste Bild, und warum die Farben falsch waren

**Im Video**

- Das Bild ist da: Formen stimmen, Farben springen wie bei einer Tontrennung (Bild 08).
- Ursache: Die Datenleitungen D5 und D6 sind auf der Platine vertauscht.
- Gefunden durch den Vergleich mit dem Disassembly der Original-Firmware.
- Verzug von 1 bis 2 s: Die Kamera kündigt eine Tonspur mit Abtastrate 0 an und hat gar kein Mikrofon.
- Zweiter Fehler: Der RTCP-Senderbericht mischt zwei verschiedene Uhren.
- Das Bild steht auf dem Kopf: Die Original-Tabelle setzt Spiegeln und Kippen.

**So geht's**

Gilt für den OpenBeken-Stand aus Kapitel 7. Kameratreiber starten:

```bash
curl "http://<IP>/cm?cmnd=startDriver%20TXWCAM"
```

Bild ansehen:

```bash
ffplay rtsp://<IP>:7070/webcam
```

Mit wenig Verzug in VLC:

```bash
vlc --no-audio --network-caching=100 rtsp://<IP>:7070/webcam
```

Bild um 180° drehen (Spiegeln und Kippen):

```bash
curl "http://<IP>/cm?cmnd=CAM_Flip%201%201"
```

Den Kameratreiber bei jedem Start laden:

```bash
curl "http://<IP>/cm?cmnd=StartupCommand%20%22startDriver%20TXWCAM%22%201"
```

Neue Firmware aufspielen, ohne das WLAN neu einzurichten:

```bash
tools/txw write extern/OpenBK7231T_App/output/<Version>/OpenTXW81X_<Version>.bin --no-chip-erase --yes
```

`--no-chip-erase` löscht nur die Blöcke, die das Image belegt. Die Einstellungen weiter hinten bleiben.

## 9. Feinschliff

**Im Video**

- Lagesensor: Chip mit Aufdruck „832“, Treiberdaten wieder aus der Original-Firmware.
- Automatisch aufrecht geht nur in 180°-Schritten. Die Lücke zwischen 80° und 100° verhindert Flackern.
- Der Sensor ist um 90° gedreht und spiegelverkehrt eingebaut. Das erklärt die 480 × 480 des Originals.
- 90° drehen kann die Kamera nicht: Dafür bräuchte sie rund 460 KB RAM, frei sind etwa 37 KB.
- Pointe: Das Log meldet Erfolg, am Bild ändert sich nichts. Das SDK hatte den I2C-Bus geschlossen.
- Unterspannungsschutz: Unter 3,40 V blinkt die Kamera fünfmal und schaltet ab.

**So geht's**

Gilt für den OpenBeken-Stand. Log über WLAN, ganz ohne Adapter:

```bash
nc <IP> 9000
```

Bildlage einstellen auf `http://<IP>/`:

1. „Automatisch 180 Grad“ aus.
2. „Spiegeln“ schalten, bis das Bild nicht mehr spiegelverkehrt ist.
3. Kamera so halten, wie sie benutzt wird. Unter „Oben im Bild ist“ die Achse wählen, bei der der
   Drehwinkel nahe 0° steht.
4. „Automatisch 180 Grad“ an.

Die 90° stellt man im Empfänger ein (Kapitel 10).

Zustand des Lagesensors abfragen:

```bash
curl "http://<IP>/cm?cmnd=GSensor"
```

Kamera startet nur noch ins Einrichtungs-WLAN? Dann zählt OpenBeken fünf Fehlstarts. Ladekabel
anstecken, mindestens zehn Sekunden laufen lassen, einmal neu starten.

## 10. Ziel erreicht: live in OBS

**Im Video**

- Der Verzug ist in OBS zuerst viel größer als in VLC, weil FFmpeg puffert.
- Feste IP im Router, damit OBS die Kamera morgen noch findet.
- Szene: Tisch-Kamera bildschirmfüllend, EarCam als Bild-im-Bild unten rechts.
- Rückblick: WPA2 im Heimnetz, volle Sensorauflösung, Taste, Akkustand, Log. Das Backup liegt bereit.

**So geht's**

1. Quellen → „+“ → Medienquelle.
2. „Lokale Datei“ abwählen, Eingabe `rtsp://<IP>:7070/webcam`.
3. Netzwerkpufferung 0 MB, Hardwaredekodierung aus.
4. Wiederverbindungsverzögerung 2 s, „Neustart der Wiedergabe, wenn Quelle aktiv wird“ an.
5. Ins Feld „FFmpeg-Optionen“:

```text
fflags=nobuffer flags=low_delay max_delay=0 reorder_queue_size=0 probesize=32 analyzeduration=0
```

Ruckelt das Bild oder zeigt es Klötzchen, zusätzlich `rtsp_transport=tcp` eintragen. Die 90°-Drehung
macht „Transformieren → 90° drehen“. Im Router der Kamera eine feste IP zuweisen.

## 11. Noch einmal von vorn: Firmware ohne OpenBeken

**Im Video**

- Warum: MQTT, Home Assistant und Steckdosentreiber kosten Speicher, der beim Streamen knapp ist.
- Weg: das Beispielprojekt des SDK nehmen und seine zwei leeren Haken füllen.
- Einrichtung per Handy: Es meldet von selbst „Im WLAN anmelden“ und öffnet die Seite.
- 4,7 s nach dem Einschalten im Heimnetz, die OBS-Szene läuft unverändert.
- Webseite mit Vorschaubild, Bildreglern, Akku, Log im Browser und Info-Reiter.
- Code-Prüfung vor dem Flashen: Ein einziger RTSP-Aufruf auf `/file` brachte die Kamera zum Absturz.
- Die Panne: „Sendeleistung hoch“ legt den Sender lahm, und die Einstellung war gespeichert.
- Rettung von selbst: Der Akku fällt unter 3,6 V, die Firmware schaltet zurück und ist wieder im Netz.

**So geht's**

Bauen. Ohne `APP_VERSION` heißt der Build `efw-<Datum>-<Zeit>`.

```bash
APP_VERSION=efw-6 tools/fw
```

Das Image liegt in `build/firmware/<Version>/`. Am Ende nennt das Skript den Befehl zum Flashen.

Zum ersten Mal aufspielen, mit Ladekabel an der Kamera. Das löscht den ganzen Chip. Vorher muss das
Backup aus Kapitel 5 da sein.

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

Im Heimnetz: Webseite unter `http://<IP>/`, alle Aufrufe mit Beispielen unter `http://<IP>/#info`.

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

Standbild an (`on=0`: aus), LED-Ring aus (`ring=1`: an):

```bash
curl -X POST -d "on=1" http://<IP>/api/freeze
```

```bash
curl -X POST -d "ring=0" http://<IP>/api/view
```

Taste an der Kamera: einmal kurz hält das Bild an, zweimal kurz schaltet den LED-Ring, drei Sekunden
halten schaltet aus. Das gilt ab `efw-6`. Dieser Stand ist gebaut, lief laut Protokoll aber noch nicht
auf der Kamera.

Zurück zur Original-Firmware:

```bash
tools/txw write lokal/dumps/stock-backup.bin --yes
```

Für Entwickler: Die Anwendung liegt in `src/firmware/main/`, die Webseite in
`src/firmware/web/index.html`. Änderungen am SDK in `extern/OpenTXW81X` schreibt dieser Befehl als Patch
zurück ins Projekt:

```bash
tools/fw-patch
```

## 12. Ein neues Gehäuse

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

Ausschnitt vergrößern, Angaben in Millimetern im Messfeld (Null ist links oben), hier mit 40 Pixeln je Millimeter:

```bash
tools/messblatt.py foto cad/fotos/foto1.jpg --roi 40,60,90,120 --px 40
```

Kanten entlang einer Strecke suchen. Das Skript gibt ihre Lage in Millimetern aus.

```bash
tools/messblatt.py foto cad/fotos/foto1.jpg --profil 40,80,70,80
```

Hintergrund: Gemessen wird in der Blattebene. Was höher liegt, erscheint größer. `--hoehe 3` rechnet
das für eine Fläche 3 mm über dem Papier heraus. Dicken und Höhen misst der Messschieber.

Maße ändern: in `cad/gehaeuse.py` die Zeile in der Tabelle `MASSE` anpassen, dann neu rechnen.
Das braucht SolidCraft (Kapitel 13).

```bash
tools/cad
```

Das rechnet das Design, prüft, ob etwas anstößt, und schreibt Druckdateien, STEP und Bilder.
Ohne Bilder geht es schneller:

```bash
tools/cad --schnell
```

## 13. Womit Gehäuse und Bilder entstanden sind

**Im Video**

- Das Gehäuse ist eine Textdatei: ein Python-Skript mit 77 Maßen, keine Maus im CAD.
- SolidCraft rechnet ohne Fenster und prüft selbst, ob Teile aneinanderstoßen.
- Ein nachgemessenes Maß ändert eine Zeile, der Rest rechnet sich neu.
- Die Schnittbilder kommen direkt aus dem CAD, die Farbbilder aus Blender.
- Erster Render-Versuch: alles ausgebrannt. Das Modell ist nur 10 cm lang, dafür reichen 1 bis 2 Watt Licht.
- Zeigen: Bilder 12 bis 24.

**So geht's**

| Werkzeug | Wofür | Aufruf |
|---|---|---|
| `cad/gehaeuse.py` | erzeugt aus der Tabelle `MASSE` das Befehlsskript `cad/gehaeuse.json` | über `tools/cad` |
| SolidCraft (`solidcraft-cli`) | parametrisches 3D-CAD: rechnet das Skript, prüft Kollisionen, exportiert 3MF, STEP und GLB | `tools/solidcraft` |
| `cad/bauhilfe.py` mit Pillow | schneidet die Bilder zu und setzt die Querschnitte nebeneinander | über `tools/cad` |
| Blender mit Cycles | Farbbild, Explosionsansicht und Nahaufnahme vom Knopf | `tools/render` |
| `tools/messblatt.py` mit Pillow | Messblatt als PDF, Fotos entzerren und ausmessen | Kapitel 12 |

Welches Bild woher kommt:

| Bilder in `docs/bilder/` | Quelle |
|---|---|
| 10, 11 | `tools/messblatt.py foto` |
| 12 bis 19, 23, 24 | SolidCraft, über `tools/cad` |
| 20 bis 22 | Blender, über `tools/render` |

SolidCraft einrichten: Das AppImage selbst laden und nach `~/Applications/solidcraft-linux-x86_64.appimage`
legen, oder den Ort mit `SOLIDCRAFT_APPIMAGE=…` vorgeben. Der erste Aufruf entpackt es nach `.solidcraft/`.

```bash
tools/solidcraft --version
```

So sieht ein Befehlsskript aus, ein Klotz mit Loch als `test.json`:

```json
{
  "commands": [
    {"command": "solid.box", "params": {"length": 30, "width": 20, "height": 10, "body_name": "Testklotz"}},
    {"command": "solid.cylinder", "params": {"base": [15, 10, 0], "axis": [0, 0, 1], "radius": 4, "height": 10, "operation": "cut"}}
  ]
}
```

Rechnen und exportieren, Maße und Volumen ausgeben, Vorschaubild schreiben:

```bash
tools/solidcraft run test.json --out test.3mf
```

```bash
tools/solidcraft eval test.json
```

```bash
tools/solidcraft snapshot test.json --out test.png --view iso
```

`eval` meldet 5497,35 mm³. Das ist 30 · 20 · 10 − π · 4² · 10, der Kern rechnet also richtig.

Befehle nachschlagen, hier alles für Kunststoffteile und die Parameter von `solid.box`:

```bash
tools/solidcraft commands plastic
```

```bash
tools/solidcraft commands --id solid.box
```

Ein Maß ausprobieren, ohne die Datei zu ändern:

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

Nur die Explosionsansicht, in anderer Gehäusefarbe:

```bash
tools/render --nur explosion --farbe '#c2410c'
```

Freigestellt mit durchsichtigem Hintergrund, etwa für ein Startbild. Die Bilder landen in `cad/bilder/frei/`.

```bash
tools/render --frei
```

Hintergrund: SolidCraft schreibt alle Körper mit ihrem Namen in eine GLB-Datei. Blender läuft ohne
Fenster, gibt jedem Körper über den Namen ein Material und rendert auf der CPU. Platine, Akku und
Kamerakopf sind in den Bildern nur Platzhalter aus dem CAD.

## Abspann

**Im Video**

- Offen: LED-Ring dimmen, Lademodus, Buchsenleiste einkleben, LED-Helligkeit durch den Knopf.
- Nicht geplant: Home Assistant und Web-Update.
- Der Rückweg zur Original-Firmware geht jederzeit über das Backup.

**Beim Schnitt**

- Dumps nicht veröffentlichen.
- Seriennummern, MAC-Adressen, Netzname und Schlüsselzeilen im Log unkenntlich machen.
- Den Schaltplan von Taixin verlinken statt abfilmen.
