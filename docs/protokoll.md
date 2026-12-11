# EarCam: vom Teardown zur eigenen WLAN-Firmware

Projektprotokoll, Schritt für Schritt, als Grundlage für ein Video.
Begonnen am 28.11.2026, wird bei jedem Meilenstein fortgeschrieben.

## Worum es geht

Eine billige WLAN-Ohrkamera (Otoskop mit Ohrreiniger, „EarCam“). Ab Werk spannt sie ein eigenes
WLAN namens `Suear-…` auf und funktioniert nur mit der Handy-App. Wer zu Hause ohnehin ein WLAN hat,
muss sich jedes Mal umverbinden, und am PC geht es nur umständlich.

Auf die Kamera gebracht hat mich das Video
[„Besser als jede Lupe!“ vom Make Magazin](https://www.youtube.com/watch?v=JihS9D1IX5Y).

**Ziel:** Die Kamera bucht sich selbst ins Heim-WLAN ein und liefert einen Videostream, den man am
PC, in VLC oder in Home Assistant direkt öffnen kann. Ohne Handy-App, ohne eigenes Kamera-WLAN.

## Stand

- [x] Zerlegt, Chip und Testpads identifiziert
- [x] Recherche: dieselbe Plattform wurde schon von anderen untersucht
- [x] Build-Toolchain für den Chip gefunden
- [x] Bildsensor bestimmt (sehr wahrscheinlich BYD BF20A6)
- [x] Programmieradapter gewählt: ESP32-C3 SuperMini
- [x] Arbeitsumgebung eingerichtet, komplett im Projektordner
- [x] Programmer-Firmware nach ESP-IDF portiert und gebaut
- [x] Programmer-Firmware auf den C3 geflasht und ohne Kamera getestet
- [x] Kamera verdrahtet (CLK, TMS, GND, DP)
- [x] Boot-Log über DP empfangen (921600 Baud)
- [x] Verbindung steht: Chip-Kennung (HID) gelesen
- [x] Flash-Algorithmus läuft auf der Kamera (Flash-ID `0xC41460C4`, 1 MB)
- [x] Original-Firmware gesichert und geprüft (`lokal/dumps/stock-backup.bin`, Cache-Fehler behoben)
- [x] Alternative Firmware gebaut: erst OpenBeken (Abschnitt 17), dann die eigene auf dem Taixin-SDK (Abschnitt 30)
- [x] Treiber für den Bildsensor BF20A6 (Abschnitte 18 und 25)
- [x] Kamera im Heim-WLAN mit Videostream (Abschnitte 24, 25 und 29)
- [x] Neues Gehäuse konstruiert und gedruckt (Abschnitte 31 bis 37)
- [x] Projekt aufgeräumt, neu geordnet und für GitHub vorbereitet (Abschnitt 38)

---

## 1. Zerlegen: die ersten drei Fotos

Das Gehäuse ist verklebt und lässt sich kaum öffnen, ohne Plastik zu beschädigen. Drin stecken eine
lange, schmale Platine, ein Li-Po-Akku und ein Flexkabel zur Kameraspitze.

![Rückseite unten: Akku-Stecker, Testpads, Flexkabel](bilder/01-rueckseite-pads.jpeg)

*Bild 1: Rückseite unten. Akku-Stecker (B+ / B−), die Testpads CLK, TMS, PA8 und DP, ein unbeschriftetes
2×5-Padfeld und das Flexkabel zur Kamera mit dem Aufdruck „…47-FB PRO-20A6 V9“.*

![Rückseite oben: Bestückungsaufdruck](bilder/02-rueckseite-bestueckung.jpeg)

*Bild 2: Rückseite oben. Unbestückte Plätze mit den Aufdrucken LIS331 und SC7A20 (das sind
Lagesensoren), B6C-B6, B6C-K2 (Bedeutung offen), dazu die Pads GND und CE.*

![Vorderseite: der WLAN-Chip](bilder/03-vorderseite-chip.jpeg)

*Bild 3: Vorderseite. Der eigentliche Chip, daneben Quarz, Taster und LEDs.*

## 2. Was steht auf der Platine?

![Chip-Aufdruck vergrößert](bilder/04-chip-aufdruck.png)

**Der Chip:** `TXW816-810`, darunter `CK8W8AB` und `G2626`. Hersteller ist Taixin Semiconductor (Zhuhai,
China), Familie TXW81x. Das ist ein WLAN-SoC mit 2,4-GHz-WLAN, Kamera-Schnittstelle (DVP) und
JPEG-Einheit. Die CPU ist eine **C-SKY CK803**, also weder ARM noch RISC-V. Den Programmspeicher von
1 MB Flash trägt der Chip selbst, ein externer Flash-Baustein fehlt.

![Testpads vergrößert](bilder/05-pads-clk-tms-pa8-dp.png)

**Die Testpads**, zugeordnet über einen Forenbeitrag zur selben Platine (Abschnitt 3):

| Pad | Pin am Chip | Funktion |
|---|---|---|
| CLK | PA10 | Debug-Takt (DebugCLK) |
| TMS | PA9 | Debug-Daten (DebugIO) |
| DP | PC6 | UART-TX der Kamera, gibt das Boot-Log aus. RX ist nicht herausgeführt |
| CE | CHIP_EN | Chip Enable |
| PA8 | PA8 | vermutlich USB-Erkennung |
| GND | | Masse |

CLK und TMS sind der Programmieranschluss. Das ist kein normales JTAG oder SWD, sondern das
Zweidraht-Debugprotokoll von C-SKY („JTAG2“). Dafür braucht man einen passenden Adapter (Abschnitt 6).

![Bestückungsaufdruck vergrößert](bilder/06-bestueckungsaufdruck.png)

**Der Bildsensor:** Auf dem Flexkabel steht „20A6“. Mehr dazu in Abschnitt 5.

## 3. Recherche: Hat das schon jemand gemacht?

Ja. Im Elektroda-Forum hat jemand im Juli 2025 genau diese Otoskope mit TXW816-810 auseinandergenommen,
mit denselben Pad-Beschriftungen. Dort steht:

- **Boot-Log über DP:** Die Firmware basiert auf dem Taixin-SDK („hgSDK v2.5.0.7“). Der Bildsensor
  meldet sich mit der ID `0x20a6` und liefert 480×480 Pixel. Die Kamera öffnet einen Access Point
  `Soulear-xxxxx`, vergibt Adressen ab 192.168.1.10 und lauscht auf TCP-Port 5007.
- **Firmware ausgelesen:** Ein STM32 „Blue Pill“ diente als CK-Link-Adapter. Zwei Kniffe waren nötig:
  Beim Verbinden den Taster am Gerät gedrückt halten, und die Debug-Taktrate von 12 MHz auf 1,2 MHz
  senken, sonst brach das Lesen ab.
- **Alternative Firmware:** Im September 2025 bootete OpenTXW81X (siehe Abschnitt 5) auf so einem Otoskop,
  zeigte aber **kein Bild**, nur etwas Rauschen auf dem Ton. Einen Grund nennt der Thread nicht; der
  naheliegende steht in Abschnitt 5. Nebenbei kam heraus: Die blaue LED hängt an PA00, der LED-Ring um
  die Kamera an PA11.
- **Die App:** In der Android-App stecken versteckte Funktionen zum Firmware-Update
  (`cameraWifiupdateFirmware`), die die Oberfläche nicht anbietet.

Das Protokoll der App heißt bei Bastlern „i4season“ bzw. „Suear“: Befehle per UDP an Port 10005, der
Stream startet über Port 10006, und die Kamera schickt JPEG-Stücke zurück. Dafür gibt es schon einen
PC-Viewer (Suear-Web-Viewer), der den Stream als MJPEG für Browser und VLC bereitstellt.

## 4. Die Entscheidung: Brücke oder eigene Firmware?

- **Weg A, Brücke:** Ein PC oder Raspberry Pi verbindet sich mit dem Kamera-WLAN und reicht den Stream
  mit dem Suear-Web-Viewer ins Heimnetz weiter. Das geht schnell und ohne Löten, aber die Kamera
  behält ihr eigenes WLAN, und man braucht dauerhaft ein zweites Gerät.
- **Weg B, eigene Firmware:** Die Firmware der Kamera wird ersetzt, sodass sie sich selbst ins
  Heim-WLAN einbucht.

**Entscheidung: Weg B.** Die Kamera soll selbst im normalen Netz hängen.

## 5. Gibt es überhaupt eine Toolchain für den Chip?

Ohne Compiler wäre alles Weitere sinnlos, deshalb kam diese Frage zuerst. Die Antwort ist ja:

- **Compiler:** Der GCC `csky-elfabiv2` von C-SKY/T-Head für Linux x86_64 liegt fertig im Repository
  OpenTXW81X unter `tools/gcc/`.
- **SDK:** Dasselbe Repository enthält das Taixin-SDK 2.5.3 im Quelltext: Betriebssystem, Netzwerk-Stack
  lwIP und Treiber für Kamera-Schnittstelle, JPEG, I2C, ADC. WLAN, Funk-Layer und Bluetooth gibt es nur
  als fertig übersetzte Bibliotheken (`libs/*.a`).
- **Build:** ein normales `make` in `project/`. Das Projekt OpenBeken baut seine TXW81X-Firmware genau
  so und erzeugt ein flashbares `.bin` und ein OTA-Image.

**Der Bildsensor**, eine kleine Detektivgeschichte: Im Forum wurde ein Hynix HI708 vermutet, weil der
Name im Boot-Log auftaucht. Dort probiert die Firmware aber nur nacheinander bekannte Sensoren durch.
Erkannt wird am Ende die ID `0x20a6` auf I2C-Adresse `0x6E`. Genau diese Werte stehen in Espressifs
Kamera-Bibliothek esp32-camera für den **BYD BF20A6** (VGA), und auf unserem Flexkabel steht „20A6“.

Im Taixin-SDK fehlt ein Treiber für den BF20A6. Das erklärt sehr wahrscheinlich, warum OpenTXW81X auf
dem Otoskop ohne Bild blieb.
Das SDK bringt aber Treiber für fünf andere BYD-Sensoren mit (bf2013, bf30a2, bf3703, bf3720, bf3a03),
die als Vorlage dienen können. Die Initialisierungstabelle des BF20A6 gibt es offen in esp32-camera,
und notfalls steckt sie auch im Dump der Original-Firmware.

## 6. Der Programmieradapter

Der offizielle Adapter für C-SKY-Chips heißt CK-Link. Der übliche Bastlerweg ist ein STM32 Blue Pill mit
der CK-Link-Lite-Firmware aus T-Heads DebugServer, die das Werkzeug cklink-lite-fw-convertor für den
Blue Pill umbaut.

**Problem:** Ein Blue Pill war nicht da. Ein RP2040/RP2350 wäre die erste Wahl gewesen, ein ESP32-C3
SuperMini war vorhanden.

**Kann man das CK-Link-Hex für einen RP2xxx umbauen?** Ein Blick in die Datei zeigt: Sie liegt ab
Adresse `0x08000000` (STM32-Flash), beginnt mit einer Cortex-M-Vektortabelle und meldet sich per USB als
„C-Sky CKLink-Lite“. Es ist fertig übersetzter Maschinencode, der direkt auf STM32-Register für GPIO und
USB zugreift. Der RP2040 hat einen anderen Kern (Cortex-M0+), der viele dieser Befehle nicht kennt. Der
RP2350 könnte sie ausführen, hat aber eine völlig andere Peripherie. Umbauen hieße: disassemblieren,
verstehen, neu schreiben.

**Genau das hat schon jemand gemacht:** Das Projekt txw81x-jtag2-esp32c3 hat das Protokoll aus der
CK-Link-Lite-Firmware und T-Heads DebugServer rekonstruiert und als Firmware für den ESP32-C3 SuperMini
neu geschrieben, samt PC-Werkzeug `txwprog.py` für Dump und Flash. Damit fiel die Wahl auf den C3.

**Das Protokoll in Kürze** (aus den Notizen des Projekts):

- Zwei Leitungen: **HCK** (Takt, vom Programmer) und **HDA** (Daten, in beide Richtungen), 3,3 V.
- Jeder Rahmen beginnt mit fünf Kopfbits und überträgt seine Daten mit dem niederwertigsten Bit zuerst,
  abgesichert durch ein ungerades Paritätsbit.
- Damit liest und schreibt man die Register der Debug-Einheit („HAD“), unter anderem die Kennung HID.
  Darüber hält man die CPU an und lässt sie einzelne Befehle ausführen, um RAM zu lesen und zu schreiben.
- Den Flash kann man darüber nicht direkt lesen. Der Programmer lädt deshalb Taixins Flash-Algorithmus
  ins RAM der Kamera (ab `0x20000000`) und ruft dessen Funktionen `flashInit`, `flashRead` und
  `flashProgram` auf.

Bekannte Stolperstellen aus dem Projekt: Der Watchdog der Original-Firmware kann den Chip mitten im
Laden des Algorithmus zurücksetzen (Option `--wdt-off`), und nach dem Schreiben startet die neue Firmware
erst nach einem Aus- und Einschalten der Kamera.

**Unsere Anpassung:** Das Projekt wurde nur am TXW817 getestet, und die Firmware erwartet fest dessen
Kennung `0x14039322`. Unser TXW816 meldet möglicherweise eine andere. Die Portierung übernimmt deshalb
den Wert, den der angeschlossene Chip liefert.

## 7. Arbeitsumgebung: alles im Projektordner

Vorgabe: Nichts wird im System verteilt, alles liegt im Projektordner.

- **Erster Versuch mit Arduino:** Das Original ist ein Arduino-Sketch. arduino-cli samt ESP32-Paket
  belegte 9,3 GB. Das wurde wieder entfernt, gebaut wird mit **ESP-IDF**.
- **ESP-IDF v6.1** liegt unter `.idf/esp-idf`, die Werkzeuge unter `.idf/tools`. Installiert werden nur
  der RISC-V-Compiler, cmake, ninja und die ROM-ELFs, zusammen 3,8 GB. Davon entfallen 2,8 GB auf den
  Compiler, weil er Bibliotheken für alle RISC-V-Chips von Espressif mitbringt.
- Auch der pip-Cache und der Cache des Component Managers landen in `.idf/`, sonst schreiben sie nach
  `~/.cache`.
- Die Skripte folgen dem Muster aus einem anderen Projekt:

| Datei | Zweck |
|---|---|
| `setup.sh` | richtet alles ein, darf beliebig oft laufen |
| `clean.sh` | das Gegenstück: löscht alles, was nicht aus dem Repository kommt, nur `lokal/` bleibt (Abschnitt 38) |
| `tools/versions.env` | Versionen von ESP-IDF, Taixin-SDK, OpenBeken, Flash-Algorithmus und Ersatz-Python (mit Prüfsummen) |
| `tools/idf` | `idf.py` mit der projekteigenen Umgebung, ohne vorher etwas zu aktivieren |
| `tools/txw` | ruft `tools/txwprog.py` auf: Kamera ansprechen, dumpen, flashen |
| `tools/txwprog.py` | das PC-Werkzeug aus dem Programmer-Projekt von DIGIALLL, mit Linux-Fix (Abschnitt 10), DebugServer-Vorbereitung (Abschnitt 12) und englischen Meldungen (Abschnitt 13) |
| `tools/camlog` | Boot-Log der Kamera ansehen |
| `tools/caplog` | Log der Kamera live anzeigen und unter `lokal/logs/` speichern |
| `tools/poke` | Pins der Kamera per Debugger erkunden, ohne zu flashen (Abschnitt 15) |
| `tools/obk` | OpenBeken als Kamera-Firmware bauen, der erste Anlauf; spielt die Patches aus `src/openbeken/patches/` ein (Abschnitte 17, 18) |
| `tools/fw` | die eigene Kamera-Firmware bauen, spielt den Patch aus `src/firmware/patches/` ein (Abschnitt 30) |
| `tools/gen_bf20a6.py` | BF20A6-Treiber aus dem Backup der Original-Firmware erzeugen (Abschnitt 18) |
| `tools/solidcraft` | SolidCraft-Kommandozeile aus dem entpackten AppImage, für das Gehäuse (Abschnitt 31) |
| `tools/messblatt.py` | Messblatt als PDF erzeugen, Fotos darauf entzerren und ausmessen (Abschnitt 31) |
| `tools/cad`, `tools/render` | Gehäuse rechnen, prüfen und exportieren; in Blender rendern (Abschnitte 32 und 34) |

Die Namen und Pfade in diesem Protokoll sind die von heute. Bis zum Aufräumen in Abschnitt 38 hießen
einige Ordner und Skripte anders; die Tabelle dort stellt alt und neu gegenüber.

## 8. Programmer-Firmware für ESP-IDF portiert

Die Firmware liegt in `src/programmer/`:

| Datei | Inhalt |
|---|---|
| `main/board.h` | die wenigen Arduino-Funktionen (`pinMode`, `millis`, `delay` …) auf ESP-IDF abgebildet |
| `main/jtag2.h` | das Protokoll, fast zeilengleich mit dem Original |
| `main/main.cpp` | Befehlsauswertung über USB und Weiterleitung des Kamera-Logs |
| `sdkconfig.defaults` | Einstellungen, siehe unten |

Das Befehlsprotokoll über USB ist unverändert, sodass das PC-Werkzeug `txwprog.py` aus dem Original
ohne Änderung weiterläuft.

**Einstellungen, auf die es ankommt:**

- **Keine Konsole auf USB:** Der USB-Port des C3 gehört dem Programmer-Protokoll. ESP-IDF 6.1 legt
  standardmäßig eine zweite Konsolenausgabe auf genau diesen Port, die die Antworten zerschießen würde.
  Deshalb sind beide Konsolen abgeschaltet.
- **1000 Hz Systemtakt**, damit eine Wartezeit von 1 ms im Protokoll auch 1 ms dauert.
- **Task-Watchdog aus**, weil lange Bit-Banging-Schleifen die CPU absichtlich belegen.

**Stolperstein beim Bauen:** GCC 15 behandelt im C++20-Modus ein `i++` auf eine `volatile`-Variable als
veraltet, und ESP-IDF macht daraus einen Fehler. Die Warteschleife im Original nutzt genau das. Sie
wurde durch eine Schleife mit `nop` ersetzt, die gleich lange wartet.

**Ergebnis:** Der Build läuft durch, `txw-prog.bin` ist 184.800 Byte groß. Auf der Hardware ist die
Firmware noch nicht getestet.

## 9. Boot-Log über DP: eine zweite USB-Schnittstelle?

Das Boot-Log der Kamera über das DP-Pad ist wertvoll: Es zeigt, ob eine neue Firmware startet, was der
Sensor meldet und ob das WLAN verbindet. Es wird also auf jeden Fall angeschlossen.

**Idee:** Der ESP32 könnte das Log als zweite serielle USB-Schnittstelle (CDC) ausgeben, getrennt vom
Programmer.

**Geht beim C3 nicht.** Er hat kein frei programmierbares USB, nur einen fest verdrahteten Block
„USB-Serial-JTAG“ mit genau einer seriellen Schnittstelle. Laut ESP-IDF hat der ESP32-S3 dagegen USB-OTG
und könnte mit TinyUSB zwei CDC-Schnittstellen anbieten.

**Lösung:** Beides teilt sich den einen Port. Die Firmware reicht das Log (GPIO20, 115200 Baud) durch,
solange `tools/txw` nicht läuft. `tools/camlog` zeigt es an. Während eines Dumps ist die CPU der Kamera
ohnehin angehalten, dabei geht kein Log verloren. Wer beides gleichzeitig sehen will, braucht einen
zweiten USB-UART-Adapter am DP-Pad.

## 10. C3 geflasht, und die Linux-Falle beim Öffnen des Ports

`tools/idf flash` hat Bootloader, Partitionstabelle und die Firmware geschrieben und geprüft. Der C3
meldet sich als ESP32-C3 (QFN32, Revision 0.4) mit 4 MB eingebautem Flash.

**Erster Test: keine Antwort.** Nach dem Öffnen des Ports stand im Log des C3:

```
rst:0x15 (USB_UART_CHIP_RESET),boot:0x7 (DOWNLOAD(USB/UART0/1))
waiting for download
```

Der C3 war in seinen ROM-Bootloader zurückgesprungen. Die Ursache sind die Steuerleitungen DTR und RTS
der virtuellen seriellen Schnittstelle. Über sie kann der USB-Block des C3 den Chip zurücksetzen und in
den Download-Modus schicken; esptool nutzt das zum Flashen.

- Linux hebt beim Öffnen beide Leitungen an.
- Das Original-Werkzeug nimmt danach erst DTR und dann RTS zurück. Dazwischen steht kurz RTS=1 bei
  DTR=0, und genau das löst den Reset in den Download-Modus aus.
- Unter Windows, für das das Original geschrieben wurde, tritt das offenbar nicht auf: Dort heißt es
  nur, der C3 starte beim Öffnen neu.

**Lösung:** erst RTS, dann DTR zurücknehmen. Dann gibt es gar keinen Reset, und die Firmware läuft
einfach weiter. Das steht in der Kopie `tools/txwprog.py`, das Original bleibt unverändert.

Zweiter Stolperstein: Ist der C3 einmal im Download-Modus, landet auch ein einfacher Reset über RTS wieder
dort, weil die Download-Anforderung gespeichert bleibt. Heraus kommt man durch USB ab- und anstecken oder
mit einem Neustart über den Watchdog:

```bash
.idf/tools/python_env/idf6.1_py3.14_env/bin/python -m esptool --chip esp32c3 --after watchdog-reset chip-id
```

**Test ohne Kamera:** Alle Befehle werden beantwortet. Die Pins GPIO7, GPIO5 und GPIO3 sind offen, die
Chip-Kennung lautet `0xffffffff`, und `tools/txw id` bricht wie erwartet ab, weil keine CPU zum Anhalten
da ist. Die Meldungen von `txwprog.py` waren russisch, so wie im Original; der Autor des Programmer-Projekts
schreibt Russisch. Später wurden sie in der Kopie ins Englische übersetzt (Abschnitt 13).

## 11. Erster Kontakt mit der Kamera

Verdrahtet: CLK an GPIO7, TMS an GPIO5, DP an GPIO20, GND an GND. Die Kamera läuft aus ihrem Akku.

**Debug-Verbindung:** Die Kamera antwortet dreimal hintereinander ohne Paritätsfehler mit der Kennung
`0x14039322`. Das ist dieselbe wie beim TXW817; der TXW816 hat offenbar dieselbe Debug-Einheit. Es lief
auf Anhieb mit voller Geschwindigkeit, ohne dass wir den Takt drosseln mussten.

**Boot-Log:** Bei 115200 Baud kam nur Zeichensalat. Die automatische Suche (`!auto`) fand
**921600 Baud** mit 100 % lesbarem Text. Die Programmer-Firmware ist jetzt fest auf 921600 eingestellt.
Die Kamera meldet dieselbe Firmware wie das Gerät im Forum, `hgSDK-v2.5.0.7-25841`, gebaut am 5.12.2024,
und beim Start zweimal `pwr_det_keep`.

**Erster `tools/txw --wdt-off id`:**

- Der Watchdog der Original-Firmware war aktiv (`WDT_CON` `0x18`) und wurde abgeschaltet (`0x08`). Ohne
  `--wdt-off` hätte er den Chip beim Laden des Algorithmus zurückgesetzt.
- Der Flash-Algorithmus wurde in 8,4 Sekunden geprüft ins RAM geladen.
- Der Aufruf von `flashInit` kam nicht zurück. Danach war die Kamera **aus**: keine LED, kein Log, keine
  Antwort auf der Debug-Leitung. Ihre Pins zogen CLK und TMS auf 0.

**Deutung:** Die Original-Firmware hält die Stromversorgung selbst über einen GPIO, das ist das
`pwr_det_keep` im Log. Der Flash-Algorithmus initialisiert beim Start die Pins neu und kippt dabei diese
Selbsthaltung. Deshalb stand im Forum der Hinweis, beim Zugriff den **Taster gedrückt zu halten**: Der
Taster versorgt die Kamera direkt, solange er gedrückt ist. Das ist bisher eine Vermutung, die der
nächste Versuch klären soll.

**Wichtig danach:** Die Leitungen des Programmers loslassen (`!jrel`). Sonst liegen CLK und TMS auf High
und können die ausgeschaltete Kamera über ihre Pins mitversorgen. Der Flash wurde nicht angefasst, und
die Kamera startete danach wieder ganz normal.

## 12. Fehlersuche: Warum stürzt `flashInit` ab?

Auch mit gedrücktem Taster stürzte `flashInit` beim zweiten Versuch genauso ab. Deshalb ging es Schritt
für Schritt weiter, jeweils ohne den Flash anzufassen:

1. **Anhalten:** klappt. Die CPU stand im Flash-Code bei `0x180009c8`, PSR `0x80000141` (Interrupts an).
2. **Eigener Fehler unterwegs:** Eine Diagnose las zweieinhalb Sekunden lang Register, bevor sie den
   Watchdog abschaltete. Der Watchdog lief weiter, obwohl die CPU stand, setzte den Chip zurück, und ohne
   Selbsthaltung ging die Kamera aus. Merke: **den Watchdog sofort nach dem Anhalten abschalten.**
3. **Weiterlaufen-Lassen bis zum Haltepunkt:** klappt. Ein Aufruf auf einen Haltepunkt (`bkpt` an
   `0x20003000`) kam zweimal in 0 ms zurück. Diesmal waren die Interrupts schon aus (PSR `0x80000101`).
4. **`flashInit` stürzt trotzdem ab**, also nicht wegen Interrupts der Original-Firmware.

**Die Lösung steckt im SDK.** Neben dem Flash-Algorithmus liegt `TXW81X_FLASH_ALGORITHM.init`, und die
Konfiguration des C-SKY Flash Programmers nennt sie `PreScriptFile`. Dieses Skript führt T-Heads
DebugServer vor dem Algorithmus aus:

```
set *(unsigned int *)0x40015004=0xdddd      # Watchdog aus
set $psr=0x80000000                         # Interrupts und Ausnahmen aus
set *(unsigned int *)0x40020000=0x3fac87e4  # SYSCTRL entsperren
set *(unsigned int *)0x40020004=0x00000200  # Peripherie zurücksetzen
set *(unsigned int *)0x40020008=0x00000000
set *(unsigned int *)0x40020008=0x80000000
```

Das Programmer-Projekt vom ESP32-C3 kannte das nicht; auf den TXW817-Kameras ging es offenbar auch ohne.
Der Peripherie-Reset stoppt alles, was neben der CPU noch ins RAM schreibt (DMA, WLAN,
Kamera-Schnittstelle), und bringt den Flash-Controller in einen definierten Zustand. Er setzt aber auch
den GPIO zurück, der die Stromversorgung hält. Das passt zum Forums-Tipp: **die Ein/Aus-Taste gedrückt
halten**, solange man auf den Chip zugreift.

`tools/txwprog.py` hat dafür die Option `--taixin-init` bekommen, und `tools/txw` setzt sie zusammen mit
`--wdt-off` immer.

**Ergebnis mit gedrückter Ein/Aus-Taste:**

```
HID=0x14039322
WDT до:   40015000: 00000018 00000000
WDT после: 40015000: 00000008 00000000
PSR: [j] HAD[0x12]=0x80000000 parityErr=0
Peripherie zurückgesetzt, HID danach: 0x14039322
алгоритм загружен: 0x20000000..0x200024d0 за 8.4 с
flashInit -> 0x00000000  ([j] call 0x200001b0 -> r0=0x00000000 1 ms PC=0x20003000)
flashID -> r0=0x00000000, ID=0xc41460c4
```

`flashInit` kommt nach 1 ms sauber zurück, und der Flash meldet die ID `0xC41460C4`. Das Kapazitätsbyte
`0x14` bedeutet 1 MB, wie erwartet. Das Herstellerbyte lautet `0xC4`; beim TXW817 im Programmer-Projekt
war es `0xCD`, im TXW816 steckt also ein Flash eines anderen Herstellers. Die russischen Zeilen stammen
aus dem Original-Werkzeug: „до“ heißt vorher, „после“ nachher, „алгоритм загружен … за 8.4 с“ heißt
„Algorithmus geladen in 8,4 s“.

## 13. Die Original-Firmware sichern

**Erster Dump-Versuch:** Er brach bei 80 KB (8 %) ab. Fünfmal hintereinander kam die Debug-Kennung nicht
mehr richtig zurück, danach gab das Werkzeug auf. Vermutlich hatte die Kamera kurz keine Spannung, weil
die Ein/Aus-Taste nicht durchgehend gedrückt war; sicher ist das nicht. Mit `--resume` lässt sich ein
abgebrochener Dump an der Stelle fortsetzen, an der er stehen blieb.

**Zweiter Versuch, mit einer Panne von meiner Seite:** Während dieser Dump im Terminal lief, schickte ich
parallel Prüfbefehle an denselben Port, darunter „Leitungen loslassen“. Linux lässt mehrere Programme
gleichzeitig einen seriellen Port öffnen, ohne zu warnen. Gelernt: vor jedem Zugriff mit
`fuser -v /dev/ttyACM0` prüfen, ob der Port schon belegt ist. Der Dump lief trotzdem weiter.

**Erster vollständiger Dump:** `lokal/dumps/stock1.bin`, 1 MB in rund 7 Minuten (2,4 KB/s), mit gedrückter
Ein/Aus-Taste. So ist der Flash der Kamera aufgeteilt:

| Bereich | Größe | Inhalt |
|---|---|---|
| `0x000000`–`0x059c0f` | 359 KB | Original-Firmware (`hgSDK-v2.5.0.7-25841`, Kennung `BK7231U-XRH-FBPRO`) |
| `0x05a000`–`0x0fdfff` | 656 KB | leer, am Stück |
| `0x0fe000`–`0x0fffff` | 8 KB | Konfiguration, davon 4.098 Byte genutzt; beginnt mit `34 12`, enthält u. a. den Text „Soulear“ |

Die Firmware belegt also nur gut ein Drittel des Flash. Ein OTA-Bereich mit Inhalt ist nicht zu sehen,
passend zu `ota num:0` im Boot-Log. Für eine eigene Firmware bleibt reichlich Platz.

**Zweiter Dump, `lokal/dumps/stock2.bin`: nicht identisch.** 1.761 Byte unterscheiden sich, alle in acht Blöcken
zwischen `0x1000` und `0x9fff`. Ab `0xa000` stimmen beide Dumps bis zum Ende überein. Die Analyse:

- Die Abweichungen kommen immer in Stücken von **16 Byte**, in **beiden** Dumps, an jeweils anderen
  Stellen. Mein Hineinfunken in den ersten Lauf erklärt das also nicht.
- Die falschen Stücke sind kein Rauschen, sondern echter C-SKY-Code. Die meisten finden sich im anderen
  Dump wieder, **um genau `0xC00` versetzt**.
- `0xC00` steht im Kopf der Firmware: `69 5a 00 1c | 00 00 00 18 | 00 00 00 18 | 00 0c 00 00 | 10 90 05 00`.
  Der Code liegt ab Flash-Adresse `0xC00` und wird an `0x18000000` eingeblendet. `0xC00` + `0x59010`
  (Länge) ergibt genau das Firmware-Ende `0x59c0f`.

**Deutung:** Der CK803 hat einen Cache mit 16-Byte-Zeilen. Die laufende Original-Firmware hat Code über
ihre Einblendung geholt: Die CPU-Adresse `0x18000000`+A entspricht dort Flash-Adresse A+`0xC00`. Nach dem
Peripherie-Reset liest der Flash-Algorithmus ohne diesen Versatz, bekommt aber zuerst noch die alten
Cache-Zeilen. Daher kommen Daten von X+`0xC00` an Adresse X, und zwar nur so lange, bis der Cache einmal
neu gefüllt ist (die ersten rund 40 KB). Welche Zeilen betroffen sind, hängt davon ab, welchen Code die
Firmware vor dem Anhalten zuletzt ausgeführt hat; deshalb unterscheiden sich die Dumps.

**Gegenmittel:** Den Cache vor dem Lesen ungültig machen. Register und Ablauf stehen im SDK
(`csky/csi_core/include/core_803.h`): Die Cache-Register liegen ab `0xE000F000` (`CER`, `CIR`, `CRCR`),
und `CIR = 1` verwirft alle Zeilen, genau wie `csi_icache_invalid()`. `tools/txwprog.py` macht das jetzt
in `--taixin-init` direkt nach dem Peripherie-Reset und gibt die Cache-Register vorher aus.

**Test:** die ersten 64 KB zweimal lesen, mit Aus- und Einschalten der Kamera dazwischen, damit die
Firmware den Cache jedes Mal neu füllt.

- Die Cache-Register vor dem Leeren: `CER = 0x15`, also Cache an, als Daten-Cache mit Write-Back.
  `CRCR0 = 0x18000027` legt den gecachten Bereich auf 1 MB ab `0x18000000`, genau den eingeblendeten
  Flash. Der Flash-Algorithmus liest also über diesen Daten-Cache.
- `check1.bin` und `check2.bin` sind **Byte für Byte identisch**, obwohl die Kamera dazwischen neu
  gestartet war; der Watchdog stand wieder auf `0x18`. Ab `0xa000` stimmen beide auch mit `stock1` und
  `stock2` überein.
- Gegenprobe: An 218 Stellen hatten die großen Dumps die um `0xC00` versetzten Daten, die Kontroll-Läufe
  nicht. In 118 davon waren `stock1` und `stock2` **gleich falsch**: Die Firmware führt beim Start immer
  denselben Code aus und hinterlässt dieselben Cache-Zeilen. Zwei gleiche Dumps waren im vorderen Bereich
  also kein Beweis.

**Das Backup:** `lokal/dumps/stock-backup.bin` besteht aus den ersten 64 KB der Kontroll-Läufe und dem Rest aus
`stock2` (dort gleich `stock1`). SHA-256 beginnt mit `ef8386e1bbec3ceb`. Gängige Prüfsummen (CRC32,
CRC16, Summen) passen zu keinem Feld im Firmware-Kopf; Taixin nutzt offenbar ein eigenes Verfahren.

**Gegenprobe in einem Durchgang:** ein kompletter Dump mit dem reparierten Werkzeug, `lokal/dumps/verify.bin`.
Er ist **Byte für Byte identisch** mit `stock-backup.bin`. Damit ist das Backup doppelt bestätigt, und das
Werkzeug liest jetzt in einem Durchgang sauber.

Vorher gab es drei Fehlversuche hintereinander: Jedes Mal war die Kamera direkt beim Peripherie-Reset aus
(`HID afterwards: 0x00000000`), einmal war sie schon beim Start nicht an. Die Ursache war die
Stromversorgung: Akku schwach oder Taste nicht durchgehend gedrückt. Das Werkzeug erkennt das jetzt und
bricht sofort mit einem klaren Hinweis ab, statt mit unverständlichen Folgefehlern weiterzumachen. Für
später gibt es die noch ungetestete Option `--no-periph-reset`: Sie lässt nur den Peripherie-Reset weg.
Braucht `flashInit` ihn nicht, wäre die Taste überflüssig.

## 14. Der Schaltplan: Referenzdesign von Taixin

Im [Elektroda-Thread zu den Otoskopen](https://www.elektroda.com/rtvforum/topic4129331.html) (Beitrag vom
3.11.2025) liegt der Referenz-Schaltplan von Taixin selbst: **„Ear_Pick_Video_SW_KEY“, Version 1.1 vom
26.09.2023**, Zhuhai Taixin Semiconductor. Er hat zwei Blätter: Stromversorgung sowie Chip, Sensor und
Lagesensor. Der Plan gehört Taixin und liegt deshalb nicht in diesem Repository; wer nachbaut, lädt ihn
sich aus dem Thread (bei mir liegt er unter `lokal/schaltplan/`, den Ordner ignoriert Git). Er beantwortet gleich mehrere offene Fragen.

**Stromversorgung:** Der 3,3-V-Regler (ME6217) wird über `SYS_PWR_EN` eingeschaltet. Das ist ein ODER aus
drei Quellen:

- **USB-5V** über eine Diode: Mit eingestecktem USB ist die Kamera immer an.
- **WIFI_PWR_EN** vom Chip, die Selbsthaltung.
- **Taster SW1** direkt an der Akkuspannung.

Laut Beschriftung schaltet man ein, indem man den Taster 0,8 s drückt; danach setzt die Firmware
WIFI_PWR_EN. Zum Ausschalten erkennt die Firmware über PWR_KEY_DET einen Druck von 1,5 s. Das erklärt
alles aus Abschnitt 12 und 13: Der Peripherie-Reset nimmt WIFI_PWR_EN weg, und dann hält nur noch der
Taster die Kamera am Leben, oder eben USB.

**Pinbelegung des TXW816** (eine Tabelle im Schaltplan nennt die Unterschiede zum TXW806):

| Funktion | Pin | Bemerkung |
|---|---|---|
| WIFI_PWR_EN | PA2 | Selbsthaltung der Stromversorgung (auf dieser Platine PA3, siehe Abschnitt 20) |
| PWR_KEY_DET | PA6 | Taster SW1, gedrückt = High |
| WIFI_LED | PA0 | blaue LED, blinkt ohne WLAN-Verbindung |
| PWR_LED | PA3 | grüne LED, blinkt beim Laden |
| LED_PWR_EN | PA11 | Regler für den LED-Ring (alternativ Versorgung über PC4 „LEDIO+“; auf dieser Platine PC4 + PC5, Abschnitt 20) |
| DVP_SCLK / DVP_SDA | PC2 / PC3 | I2C zum Bildsensor |
| SCL1 / SDA1 / INT | PA4 / PA5 / PC8 | I2C und Interrupt zum Lagesensor |
| USB_DET / CHAGE_EN / BAT_ADC | PA8 / PA7 / PA1 | USB erkannt, Ladezustand, Akkuspannung über 1:1-Teiler |
| TMS / TCLK | PA9 / PA10 | Debug-Anschluss |
| UART TX / RX | PC6 / PC7 | zugleich USB D+ / D− (daher heißt das Pad „DP“) |

Weitere Bauteile: Laderegler TP4054, Quarz 40 MHz, Sensor-Steckverbinder für DVP mit 8 Datenleitungen.
Der Schaltplan zeigt nur **einen** Taster. Die Kamera hat zwei; wo der zweite hängt, muss sich noch zeigen.

**Nachtrag:** Die echte Platine weicht ab. Beide Tasten wirken auf **PA13**, und nur diesen Tasten-Eingang
liest die Original-Firmware (dazu PA14, vermutlich den Ladestatus). PA6 wertet sie nicht aus
(Abschnitte 16 und 20).

## 15. Rantasten, ohne zu flashen

Bevor eine eigene Firmware entsteht, sollen die Grundlagen funktionieren: LEDs, Taster, I2C. Das geht,
ohne den Flash anzufassen. Bei angehaltener CPU lassen sich alle GPIO-Register über den Debugger
beschreiben und lesen.

**GPIO-Register** aus dem SDK (`sdk/driver/gpio/hggpio_v4_hw.h`): GPIOA liegt bei `0x40020A00`, GPIOB bei
`0x40020B00`, GPIOC bei `0x40020C00`. Wichtig sind `MODE` (2 Bit pro Pin: 00 Eingang, 01 Ausgang,
10 Alternativfunktion, 11 analog), `IDAT`, `ODAT`, `TGL` (Umschalten), `IEEN` (Eingang an) und
`IOFUNCOUTCON0..3`. Letzteres ist die IO-Matrix, die Peripherie-Signale auf Pins legt.

**Werkzeug `tools/poke`:** Es hält die CPU an und stoppt sofort den Watchdog, macht aber **keinen**
Peripherie-Reset. So bleibt WIFI_PWR_EN an, keine Taste muss gehalten werden, und der Takt für den
Bildsensor läuft weiter. Befehle:

| Befehl | Wirkung |
|---|---|
| `tools/poke gpio` | alle GPIO-Register und den Modus jedes Pins anzeigen |
| `tools/poke blink` | blaue LED, grüne LED und LED-Ring nacheinander blinken lassen |
| `tools/poke buttons` | Eingänge beobachten und Änderungen melden, um die Taster zu finden |
| `tools/poke i2c` | beide I2C-Busse per Bit-Banging absuchen |
| `tools/poke i2cread cam 0x6e 0xfc 2` | Register lesen, hier die Kennung des BF20A6 |
| `tools/poke off` | WIFI_PWR_EN löschen, die Kamera geht aus (ohne USB) |

**Erster Lauf, `tools/poke gpio`** (Kamera an USB): Die Werte passen zum Schaltplan.

- Blaue LED PA0 ist ein Ausgang auf 0, die grüne LED PA3 ein Ausgang auf 1.
- USB_DET PA8 liest 1, obwohl die Kamera **nicht** am USB hängt; sie läuft nur aus dem Akku. Der Pin ist
  also kein verlässlicher USB-Nachweis. Zunächst hatte ich daraus falsch geschlossen, USB halte die Kamera
  trotz WIFI_PWR_EN (PA2) = 0 an. Wahrscheinlicher ist die Mitversorgung über die Debug-Leitungen (unten).
  Rückblickend der erste Hinweis darauf, dass PA2 auf dieser Platine gar nicht die Selbsthaltung ist
  (Abschnitt 20).
- Die I2C-Pins hängen über die IO-Matrix an der I2C-Peripherie: PA4/PA5 an den Funktionen 40/41,
  PC2/PC3 an 46/47. PC6 ist als UART-TX an Funktion 15 gelegt.
- PB6 bis PB15 sowie PC0/PC1 stehen auf Alternativfunktion 1: Daten und Takte der Kamera-Schnittstelle.
- Der LED-Ring-Regler PA11 ist ein Eingang, der Ring also aus.
- Beide I2C-Busse lesen 0. Externe Pull-ups gibt es laut Schaltplan nicht, also schaltet der I2C-Scan
  vorher die internen 4,7-kΩ-Pull-ups ein (4 Bit pro Pin in `PUPL`/`PUPH`, Wert 2).

**`tools/poke blink`** läuft ohne Fehler und schaltet PA0, PA3, PA11 und PC4 nacheinander je viermal um.

**`tools/poke buttons`: Die zweite Taste hängt an PA13.** Gedrückt liest der Pin 1, losgelassen 0; sieben
Tastendrücke ergeben sieben saubere Flanken. Im Referenz-Schaltplan ist sie nicht eingezeichnet, die
Platine hat sie also zusätzlich.

Erwartet werden auf dem Kamera-Bus der BF20A6 unter `0x6E` mit den Kennungsregistern `0xFC` = `0x20`
und `0xFD` = `0xA6`, auf dem Lagesensor-Bus vermutlich ein DA280 unter `0x27` (Kennung `0x13` in
Register `0x01`). Beides geht aus dem Boot-Log im Forum hervor.

**`tools/poke i2c`: Auf keinem Bus antwortet etwas.** Beide Busse stehen im Ruhezustand sauber auf High,
die internen Pull-ups wirken also. Ein Gegentest zeigt, dass das Bit-Banging die Leitungen wirklich
treibt: PC2 und PC3 gehen beim Umschalten auf Ausgang jeweils auf 0 und beim Loslassen zurück auf 1.

- **Lagesensor-Bus:** Zunächst sah das nach „nicht bestückt“ aus, weil die Plätze für SC7A20 und LIS331 auf
  der Rückseite leer sind (Foto 2). Auf der Vorderseite sitzt aber ein kleiner Baustein ohne Beinchen mit
  dem Aufdruck **„832 04A“**, eingerahmt von zwei Kondensatoren. Lage und Beschaltung passen zum Lagesensor
  U6 im Schaltplan; es ist also wohl ein anderer Sensortyp bestückt. Der Scan auf diesem Bus brach bei
  `0x58` ab, die Adressen `0x58` bis `0x77` sind noch ungeprüft.

  ![Vermutlicher Lagesensor mit Aufdruck 832](bilder/07-lagesensor-832.png)

**Zweiter Scan, Kameramodul eingesteckt, Akku geladen:**

- **Kamera-Bus:** `0x6d` und `0x6e` antworten. Unter beiden Adressen liefern die Register `0xFC`/`0xFD`
  die Werte **`0x20 0xA6`**. Damit ist der **BYD BF20A6** bestätigt, und er reagiert auf zwei Adressen.
- **Lagesensor-Bus:** Über den ganzen Adressbereich antwortet niemand. Der Zurücklese-Test zeigt, dass
  PA4 und PA5 sauber getrieben werden; am Werkzeug liegt es also nicht.

**Eine mögliche Erklärung:** Der STK8321, ein Kandidat für den Chip „832“, hat laut Datenblatt einen
I2C-Watchdog (Register `INTFCFG`, `0x34`). Er setzt die Schnittstelle nach 1 ms bzw. 50 ms ohne
Fortschritt zurück und ist nach dem Einschalten aus (`00h`). Schaltet die Original-Firmware ihn ein, kommt
das langsame Bit-Banging (rund 40 ms pro Pegelwechsel) nie durch. Prüfen lässt sich das, indem man die
CPU direkt nach dem Einschalten anhält, bevor die Firmware den Sensor einrichtet, oder schneller taktet.
Den STK8321 halte ich nur für einen Kandidaten. Sein Datenblatt dokumentiert als Aufdruck zwei Zeilen
(Bestell- und Seriennummer), eine Kurzkennung „832“ steht dort nicht.
- **Kamera-Bus:** Auch hier keine Antwort, aber aus einem einfachen Grund: **Das Kameramodul war beim Scan
  gar nicht eingesteckt.** Meine erste Vermutung, der Sensor sei bei angehaltener CPU abgeschaltet, war
  damit unbegründet. Der Scan wird mit eingestecktem Flexkabel wiederholt.

Zwei Nebenwirkungen dieser Sitzung, beide inzwischen behoben:

- **Die Kamera ließ sich nicht mehr einschalten**, bis der Akku abgeklemmt wurde. Sehr wahrscheinlich
  hat der ESP32-C3 sie über seine Leitungen und die Schutzdioden im Kamera-Chip mitversorgt. Während
  einer Sitzung treibt er CLK und TMS aktiv auf High; das reicht, um die angehaltene CPU am Leben zu
  halten, aber nicht zum Booten. Ein kleiner Beitrag kam vom Pull-up an GPIO20 (DP). Den schaltet die
  Programmer-Firmware jetzt nicht mehr ein; auch `uart_set_pin` setzt für RX selbst einen, der wird
  danach abgeschaltet. Am Ende jedes `tools/poke`-Befehls werden die Leitungen losgelassen.
- **Eine Antwort ging verloren**, und der Scan brach nach 30 Sekunden ab. Die USB-Ausgabe hatte
  Antworten verworfen, sobald `usb_serial_jtag_is_connected()` meinte, der PC sei weg. Diese Prüfung ist
  raus. Antworten warten jetzt bis zu 2 s, das Kamera-Log nur 20 ms.

## 16. Der Akku ist leer

Mit `tools/caplog` (Log live anzeigen und unter `lokal/logs/` speichern) zeigte der Neustart Folgendes: Die
Firmware misst nach dem Start die Spannung (`ad_pwr`) und hört nach knapp einer Sekunde ohne Meldung
auf, offenbar eine Abschaltung wegen Unterspannung.

```
[281]ad_pwr:2518 331
...
[481]poweron_ad_pwr:2514
...
[931]ad_pwr:2505 330
```

Zu Beginn der Sitzung stand dort `ad_pwr:2852 375`. Die zweite Zahl ist sehr wahrscheinlich die
Akkuspannung in Hundertstel Volt: 3,75 V am Mittag, 3,30 V jetzt. Das ist aus den beiden Logs
erschlossen, nicht dokumentiert. Bei einem Li-Po ist das praktisch leer, und es passt zu allen
Stromproblemen vorher: den Abschaltungen beim Peripherie-Reset, den kurzen Start-Schüben und dem
„lässt sich nicht einschalten“.

**Nach einer halben Stunde Laden** zeigt das Log 3,66 V (`ad_pwr:2780 366`). Die Firmware hört aber
wieder direkt nach dem Messfenster auf, diesmal bei 0,7 s, und startet danach zweimal neu, jedes Mal
früher stehen bleibend. Möglich sind zwei Gründe: Der Akku ist noch zu schwach (am Mittag lief sie bei
3,75 V durch), oder die Ein/Aus-Taste war zu kurz gedrückt. Laut Schaltplan muss man zum Einschalten
0,8 s halten, und genau so lange dauert das Messfenster.

**Korrektur (am nächsten Morgen):** Mit vollem Akku (4,04 V, `ad_pwr:3067 404`) bricht die Firmware
genauso ab, nach 0,73 s. Am Akku lag es also nicht. Die Einschaltroutine der Original-Firmware
(disassembliert aus dem Backup, ab `0x18004794`) erklärt es:

1. Sie liest den Tasten-Eingang **PA13** zweimal im Abstand von 50 ms (`pwr_det_keep 1`, `2`). Beide Male
   muss er 1 sein.
2. Dann misst sie 22-mal im Abstand von 50 ms die Akkuspannung, zusammen gut 1 s. Vor jeder Messung prüft
   sie, ob PA13 noch 1 ist.
3. Erst danach setzt sie PA2, PC4, PC5 und **PA3** auf 1. PA3 ist auf dieser Platine die Selbsthaltung
   und zugleich die grüne LED (Abschnitt 20).
   Liegt die Spannung unter etwa 3,5 V, meldet sie stattdessen `low power, poweron fail`, blinkt und
   schaltet ab.
4. Ist PA13 vorher 0 und PA14 1 (vermutlich der Ladestatus), löst sie einen System-Reset aus. Ohne
   Selbsthaltung bricht dann die Versorgung zusammen; die kurzen Neustarts am Ende des Logs sind genau das.

**Einschalten heißt also: Taste halten, bis die grüne LED angeht** (gut 1,3 s nach Start der Firmware),
dann loslassen. Wer nur kurz drückt, sieht die Kamera kurz anlaufen und wieder ausgehen. Beide Tasten der
Kamera wirken auf PA13; einen anderen Tasten-Eingang liest die Firmware nicht.

**Neustart nach `tools/poke`:** Solange die CPU angehalten ist, wertet niemand die Ein/Aus-Taste aus.
Hält die Firmware die Selbsthaltung, geht die Kamera dann weder aus noch neu an. Abhilfe:
`tools/poke off` (löscht PA2, PC4 und PC5 und lässt die Leitungen los), danach normal einschalten. Hängt
die Kamera am USB, vorher das Kabel abziehen, denn USB hält sie laut Schaltplan immer an.

**Merke:** Vor längeren Sitzungen die Kamera per USB laden. Laut Schaltplan blinkt die grüne LED beim
Laden und leuchtet dauerhaft, wenn der Akku voll ist.

**Russisch:** Die Meldungen von `txwprog.py` stammen vom Autor des Programmer-Projekts und waren russisch.
In der Kopie `tools/txwprog.py` sind sie jetzt englisch. Ein kleines Skript hat 72 Texte ersetzt und
geprüft, dass der Code außerhalb von Texten und Kommentaren Token für Token gleich geblieben ist.

## 17. Testbuild der Kamera-Firmware

Die Frage aus Abschnitt 5, ob man für den Chip überhaupt bauen kann, ist jetzt praktisch beantwortet.

**Warum OpenBeken:** OpenTXW81X, das Taixin-SDK samt Compiler, ist kein eigenständiges Projekt, sondern ein
Untermodul von OpenBeken. Sein Makefile bindet `../../../platforms/TXW81X/OpenBeken.mk` ein, und das
Hauptprogramm kommt aus OpenBeken. OpenBeken ist eine freie Firmware für viele billige WLAN-Chips, bekannt
von smarten Steckdosen. Für unser Ziel bringt sie das Wichtigste schon mit: WLAN-Station mit
Weboberfläche zum Einrichten, die RTSP-Kamera `TXWCAM` (`rtsp://<ip>:7070/webcam`), OTA-Updates, MQTT
und Home Assistant. Eine ganz eigene Firmware direkt auf dem SDK wäre möglich, aber deutlich mehr Arbeit.

**Der Build:**

```bash
tools/obk
```

Das ruft `make OpenTXW81X` in `extern/OpenBK7231T_App` auf. Beim ersten Lauf holt es das Untermodul
`sdk/OpenTXW81X` (rund 550 MB) und entpackt den Compiler, alles innerhalb des Projektordners. OpenBeken
ist in `tools/versions.env` auf einen festen Commit gesetzt, `tools/obk` holt beim ersten Lauf genau diesen.

| | |
|---|---|
| OpenBeken | `75133f9` vom 25.11.2026 |
| OpenTXW81X (SDK) | `05bd174` vom 11.08.2026 |
| Compiler | T-Head C-SKY GCC 6.3.0 (Tools V3.10.30, Minilibc, ABIv2) |
| Ergebnis | 0 Fehler, 89 Warnungen |
| `OpenTXW81X_<Version>.bin` | 608.272 Byte, komplettes Flash-Image |
| `OpenTXW81X_<Version>_ota.img` | 425.752 Byte, Update-Image |

Das Image passt bequem in den Flash: Es reicht bis etwa 594 KB, die Konfiguration liegt erst ab
`0xFE000`. Das Paketieren mit Prüfsummen und Parameterblock läuft komplett in Python
(`platforms/TXW81X/txw81x_pack.py`); Windows-Werkzeuge wie `makecode.exe` braucht es nicht.

**Bildsensoren:** Eingebaut sind 24 Treiber, darunter die BYD-Typen bf2013, bf30a2, bf3703, bf3720 und
bf3a03. Der BF20A6 fehlt, wie erwartet. Einer der BYD-Treiber dient als Vorlage für einen eigenen.

## 18. Der BF20A6-Treiber, aus der Original-Firmware gewonnen

**Die Idee:** Das Boot-Log im Forum nennt die Adressen, mit denen die Original-Firmware den Sensor
einrichtet: Kennung bei `0x1804cfa8`, Init-Tabelle bei `0x1804cda0` („init table num:396“). Eure Kamera
hat denselben Firmware-Build (`hgSDK-v2.5.0.7-25841` vom 5.12.2024), also liegen die Daten in
`lokal/dumps/stock-backup.bin` an derselben Stelle. Laut Firmware-Kopf entspricht `0x18000000` der Flash-Adresse
`0xC00`.

**Was im Backup steht:**

- **Kennung:** `a6 dc dd 01 01 · fd`, also Register `0xFD` muss `0xA6` sein, I2C schreiben `0xDC`, lesen
  `0xDD`. Das passt zum I2C-Scan (Abschnitt 15).
- **Init-Tabelle:** 198 Registerpaare, das sind genau die 396 Byte aus dem Log. Sie beginnt mit `f2=01`,
  vermutlich ein Soft-Reset.
- **Einstellungen:** Ein Zeiger auf die Tabelle führt zur `_Sensor_Adpt_`-Struktur der Original-Firmware:
  YUV, Takt 24 MHz, 480 × 480, Farbanordnung 2, HSYNC und VSYNC aktiv. Ihr Aufbau ist byte-genau
  derselbe wie im OpenTXW81X-SDK. Zur vollen Auflösung siehe unten.

**Der Treiber:** `tools/gen_bf20a6.py` liest diese drei Teile aus dem Backup, prüft sie (Kennung, 396 Byte,
Einstellungen) und schreibt daraus `sensor_bf20a6.c` im Format des SDK. Die Funktionen zum Drehen und für
die Austastlücken bleiben leer (`{NULL,NULL,NULL}`), wie bei 15 der 24 vorhandenen Treiber. Eingetragen
wird er an fünf Stellen: in den drei Tabellen von `csi_v2.c` (Kennung, Einstellungen, Name, jeweils am
Ende), als Schalter in `csi.h` und `project_config.h` und im Makefile. Keine andere Kennung kollidiert: Die
übrigen BYD-Treiber erwarten in `0xFC` die Werte `0x37`, `0x3B` oder `0x3A` bzw. in `0xFD` `0x03` oder
`0x20`.

**Ergebnis:** Der Build läuft fehlerfrei durch, das Image ist 512 Byte größer (608.784 Byte). In der
480er-Variante war die Tabelle im fertigen Image **Byte für Byte identisch** mit der aus der
Original-Firmware. Die Änderungen am SDK liegen als `src/openbeken/patches/opentxw81x-bf20a6.patch` im
Projekt (später aufgegangen in `opentxw81x-earcam.patch`, Abschnitt 22); `tools/obk` spielt sie automatisch ein. Auf der Kamera getestet ist der Treiber noch nicht.

**Auflösung: volle 640 × 480 statt 480 × 480.** Der BF20A6 ist ein VGA-Sensor mit höchstens 640 × 480
Pixeln (0,3 Megapixel); die „HD“-Angaben auf der Verpackung sind Werbung. Die Original-Firmware nutzt
480 × 480 für die runde Ohr-Ansicht. Die Kamera soll aber nicht ins Ohr, sondern als kleine
Inspektionskamera dienen, da zählt jeder Pixel.

Wie der Sensor seinen Bildausschnitt festlegt, zeigt Espressifs Treiber in esp32-camera
(`set_framesize`): über die Register `0x17`/`0x18` (horizontal Start/Ende) und `0x19`/`0x1a` (vertikal),
jeweils in Schritten von 4 Pixeln. In der Original-Tabelle stehen `0x17 = 0x1e` und `0x18 = 0x96`, also
die Pixel 120 bis 600. Vertikal ist schon das volle Bild eingestellt (`0x00` bis `0x78`, 480 Zeilen). Die
480 × 480 sind also ein Ausschnitt aus dem vollen Bild, links und rechts fehlen je 120 Pixel.

`tools/gen_bf20a6.py` erzeugt deshalb standardmäßig eine VGA-Variante (`--size 640x480`): `0x17 = 0x00`,
`0x18 = 0xa0`, Bildgröße 640 × 480. **Alle anderen 196 Registerwerte bleiben wie in der Original-Firmware**,
also auch Farben, Belichtung und Linsenkorrektur. Der Vergleich des fertigen Images mit der
Original-Tabelle zeigt genau diese zwei Unterschiede. Mit `--size 480x480` entsteht wieder die
unveränderte Original-Einstellung. Ob die Linse das ganze VGA-Feld ausleuchtet oder an den Rändern
abschattet, zeigt erst das Bild.

**OBS:** OpenTXW81X liefert den Stream per RTSP (`rtsp://<ip>:7070/webcam`). In OBS geht das über eine
„Medienquelle“: „Lokale Datei“ abwählen und die RTSP-Adresse eintragen. Alternativ geht es über eine
VLC-Quelle. Mit etwas Verzögerung ist zu rechnen; wie viel, zeigt erst der Test.

---

## 19. Kann die Kamera WPA2? Und was liegt wo im Flash?

Ein Heimnetz ohne Passwort hat kaum jemand. Also vor dem Flashen die Frage: Beherrscht die neue Firmware
WPA2?

**WPA2 (Personal, AES): ja.** OpenBeken meldet die Kamera im Heimnetz mit `WPA_KEY_MGMT_PSK` an
(`src/hal/txw81x/hal_wifi_txw81x.c`, `HAL_ConnectToWiFi`). Das SDK rechnet aus SSID und Passwort den
Schlüssel aus (`wpa_passphrase` in `project/syscfg.c`). Die WLAN-Bibliothek `libwifi_wpa3.a`, die der Build
dazulinkt, enthält den kompletten 4-Wege-Handshake mit CCMP (AES). Die zugehörigen Meldungen
(`select keymgmt PSK`, `4/4 Pairwise`, `CCMP`) stehen auch im fertigen Image.

Die Grenzen:

- **Nur 2,4 GHz** (802.11 b/g/n). Das Heimnetz muss ein 2,4-GHz-Band anbieten.
- **WPA3:** Der SAE-Code steckt zwar in der Bibliothek, OpenBeken fordert aber nur PSK an, und die nötige
  Kryptografie (`ieee80211_crypto_bignum_support`, `..._ec_support`) ist dort auskommentiert. In einem
  gemischten WPA2/WPA3-Netz verbindet sich die Kamera per WPA2. Ein reines WPA3-Netz bräuchte einen Patch.
- **WPA2-Enterprise** (802.1X mit Benutzername) geht nicht.

Eingerichtet wird das WLAN beim ersten Start: Die Kamera öffnet kurz ein eigenes, offenes Netz
`OpenTXW81X_…`. Auf `192.168.4.1` trägt man Heimnetz und Passwort ein, danach startet sie als Client neu.

**Flash-Belegung der neuen Firmware** (1 MB):

| Bereich | Inhalt |
|---|---|
| `0x000000`–`0x094a0f` | Header und Programm (gleiches Header-Format wie die Original-Firmware) |
| `0x0ef000`–`0x0f4fff` | Einstellungen von OpenBeken (EasyFlash), darin auch WLAN-Name und Passwort |
| `0x0fe000`–`0x0fffff` | Systemkonfiguration des SDK, an derselben Stelle wie die der Original-Firmware |

Die MAC-Adresse steht nicht im Flash, sondern wird aus den eFuses des Chips berechnet
(`sysctrl_efuse_mac_addr_calc`). Sie bleibt nach dem Flashen also dieselbe. Die Debug-Pins PA9/PA10 fasst
OpenBeken nur an, wenn man sie selbst als Pin einträgt. Der Adapter kommt also auch mit der neuen Firmware
an die Kamera, und das Backup lässt sich jederzeit zurückspielen.

Bisher hat der Adapter den Flash nur gelesen, nie beschrieben. `tools/txw write` löscht standardmäßig den
ganzen Chip, bevor es schreibt.

---

## 20. Die Original-Firmware bootet durch

**Einschalten:** Taste halten, bis die LEDs blinken, dann loslassen. Das passt zum Code (Abschnitt 16):
Erst nach gut 1,3 s gedrückter Taste setzt die Firmware die Selbsthaltung. Mit diesem Griff läuft der
Start zum ersten Mal komplett durch (`tools/caplog`, Akku 4,05 V). Das Log zeigt der Reihe nach:

1. **Einschalt-Fenster:** `pwr_det_keep 1`/`2`, dann 22 Akkumessungen bis 1,33 s.
2. **WLAN als Access Point:** Die Firmware sucht sich per ACS den ruhigsten Kanal und startet ihr eigenes
   Netz. Der Scan der Nachbarnetze gibt dabei teils uninitialisierten Speicher als Netznamen aus, ein
   harmloser Fehler der Original-Firmware.
3. **Bildsensor:** Die automatische Erkennung probiert elf Sensoren durch. Der elfte antwortet:
   `SID: a6, a6, dc, dd,fd` (gelesen `0xA6`, erwartet `0xA6`, Schreib-/Leseadresse `0xDC`/`0xDD`,
   Register `0xFD`), dann `sensor_id = 20a6`, Init-Tabelle bei `0x1804cda0` mit 396 Bytes, 480 × 480,
   MCLK 24 MHz. **Das sind genau die Werte, die `tools/gen_bf20a6.py` aus dem Backup gezogen hat.**
4. **App-Server:** TCP-Port 5007, „Camera TX Lib“ von i4season (das Protokoll der Suear-App), Hersteller
   „YPC“, Version „HKV41B“. Als Produkt meldet sie sich als „BK7231U-XRH-FBPRO“, eine Kennung, die
   ursprünglich für einen Beken-Chip vergeben wurde.
5. **Lagesensor:** Er ist da. Die Firmware öffnet den I2C-Bus 1 (`dev_get(26)` = `HG_I2C1_DEVID`, also
   PA4/PA5) und probiert drei Einträge einer Tabelle durch:

   | Kandidat | 8-Bit-Adresse | 7-Bit | ID-Register | erwartet | gelesen |
   |---|---|---|---|---|---|
   | 1 und 2 | `0x30` | `0x18` | `0x0F` | `0x11` (SC7A20) | `0xFF`, keine Antwort |
   | 3 | `0x4E` | `0x27` | `0x01` | `0x13` | **`0x13`** |

   Gefunden ist also der Typ mit Kennung `0x13` an `0x27`, wie schon im Forums-Log des baugleichen Geräts
   (dort als DA280 geführt). Danach schreibt die Firmware 20 Init-Register in den Sensor. Die
   SC7A20-Einträge passen zu den leeren Bestückungsplätzen auf der Rückseite: Der Hersteller hat zwei
   Sensortypen vorgesehen.

Offen ist, warum unser I2C-Scan auf PA4/PA5 nichts fand. Erster Verdacht: Die Firmware schaltet direkt
nach dem Einschalt-Fenster PC4 und PC5 ein, und bei allen bisherigen Scans war sie nie so weit gekommen.
Der Gegentest widerlegt das: Auch bei laufender Original-Firmware antwortet `0x27` auf
`tools/poke i2cread gs 0x27 0x01` nicht (kein ACK). Wahrscheinlicher ist jetzt, dass unser Bit-Banging zu
langsam ist. Jeder Pegelwechsel ist ein eigener Speicherzugriff über den Debugger, und SCL bleibt dabei
viele Millisekunden low. Viele Lagesensoren setzen ihre I2C-Schnittstelle nach einer solchen Pause zurück.
Der Kamerasensor tut das nicht, deshalb klappt es dort. Bewiesen ist das nicht. Für die eigene Firmware
spielt es keine Rolle, denn die spricht den Sensor mit echter Geschwindigkeit an.

**Der Treiber steckt in der Firmware.** Neben der Tabelle mit den Kennungen (`0x18049eb4`) liegt eine
zweite mit den Treiberdaten (`0x18049ec4`). Für den gefundenen Sensor:

- **Init-Tabelle** (`0x1804d900`, 10 Paare = die 20 Bytes aus dem Log, `0xFC` heißt „warten“):
  `00=24`, warten 5, `0F=61`, `11=34`, `10=09`, warten 5, `7F=05`, `7F=69`, `7F=BD`, warten 5.
- **Messwerte:** Register `0x02` bis `0x07`, je Achse Low- und High-Byte (X, Y, Z).
- **Bus:** I2C1 an PA4/PA5, rund 346 kHz (`i2c_set_baudrate` mit 346000).

Kennung `0x13` in Register `0x01`, Messwerte ab `0x02` und die Schreibfolge auf `0x7F` passen zur
DA2xx-Familie von MiraMEMS. Den genauen Typ verrät die Firmware nicht. Die beiden SC7A20-Einträge
lesen ihre Messwerte LIS3DH-kompatibel ab `0x28`.

**Die Selbsthaltung sitzt (sehr wahrscheinlich) auf PA3, nicht auf PA2.** Nach `tools/poke off` ließ sich
die Kamera nicht mehr einschalten. Das Werkzeug löschte nur PA2, wie es der Referenz-Schaltplan nahelegt.
Die Kamera blieb trotzdem minutenlang an, mit angehaltener CPU, und deshalb tat die Taste nichts. Hilfe
brachte erst der Blick in die Firmware. Sie schaltet überall dieselben Pins gemeinsam: Beim Einschalten
setzt sie PA2, PC4, PC5 und PA3 auf 1, und ihr Abschaltpfad („auto close pwr“, ab `0x18005f72`) löscht
PA0, PA2, PC4, PC5 und PA3. Die Versuche dazu:

| `tools/poke off` löscht | Ergebnis |
|---|---|
| PA2 | Kamera bleibt an |
| PA2, PC4, PC5 | Kamera bleibt an, auch nach 90 s, LEDs auf der Platine leuchten |
| PA0, PA2, PC4, PC5, PA3 | **Kamera nach 20 s aus, danach normal einschaltbar** |

PA0 stand schon vorher auf 0. Den Ausschlag gibt also PA3, im Schaltplan „PWR_LED“, die grüne LED. Das
passt zum Namen: Die LED zeigt an, dass die Selbsthaltung an ist. Ein früherer Versuch passt nicht ganz ins
Bild. Dort war die Kamera nach dem Löschen von PA2/PC4/PC5 nach etwa 40 s ebenfalls aus. Was dazwischen an
der Kamera passierte, ist nicht sicher bekannt. Für die eigene Firmware ist das egal: Sie setzt wie das
Original alle vier Pins beim Start sofort auf 1.

Unterwegs gab es zwei Irrwege. Beide haben die Fehlersuche verlängert, und beide sind lehrreich:

- **Messfehler:** Solange der Programmer die Debug-Leitungen auf High treibt, versorgt er den angehaltenen
  Chip über dessen Schutzdioden mit, und der antwortet weiter. Ob die Kamera wirklich aus ist, zeigt sich
  erst, nachdem die Leitungen eine Weile losgelassen waren. `tools/poke off` prüft deshalb erst nach 20 s
  ohne Abfrage, bei Bedarf bis 90 s.
- **Vorschnelle Schlüsse:** Erst hielt ich PC4/PC5 für die Selbsthaltung, dann einen „halb wachen“ Chip für
  die Ursache. Beides hielt der nächsten Messung nicht stand. Die Tabelle oben ist der Stand, der sich
  wiederholen ließ.

Ein Versuch, die CPU am Ende über die Reset-Funktion der Firmware (`0x18023d8c`) wieder zu starten, schlug
fehl: Über den Debug-Datenkanal liest der Flash-Bereich `0x18…` nur Nullen, die Prüfung des Codes vorher
verhinderte den Sprung. Seit PA3 mit gelöscht wird, ist das nicht mehr nötig. PA3 steht jetzt neben den
Debug-Pins auf der Liste der Pins, die `tools/poke` sonst nie anfasst. `blink` schaltete vorher PA3 mit um
und konnte so die Kamera abschalten.

**Akkuspannung (AD):** Die Original-Firmware misst sie über den ADC an PA1 (`BAT_ADC`). Aus dem Code der
Einschaltroutine (ab `0x1800482a`): `Spannung_in_10mV = Rohwert × 540 / 4096`, also 12-Bit-Wandler mit
2,7 V Bezug hinter einem 1:1-Teiler. `ad_pwr:3075 405` heißt damit 4,05 V. Beim Einschalten bildet sie
Mittelwerte aus je fünf Messungen und bricht unter etwa 3,5 V ab (Rohwert 2654). Die Hardware funktioniert
also, das zeigen die Logs. Die OpenBeken-Portierung für den TXW81x hat aber noch keinen ADC-Treiber
(`src/hal/txw81x/` enthält kein `hal_adc_txw81x.c`, es greift der leere Generic-Treiber). Den bauen wir
mit den SDK-Funktionen `adc_open`, `adc_add_channel` und `adc_get_value` nach, so wie es die
Original-Firmware macht. Getestet wird das dann mit der eigenen Firmware.

**LED-Test, zweiter Anlauf:** Beim ersten `blink` war das Kameramodul mit dem LED-Ring nicht eingesteckt.
Für die Wiederholung gibt es `tools/poke leds`: Die Tasten 1 bis 5 schalten PA0, PA2, PA11, PC4 und PC5
einzeln um, die Zeile darunter zeigt den Zustand, `q` beendet und stellt die Pins wieder her. PA3 bleibt
außen vor. (Im ersten Versuch kamen die Tasten nicht an: Das Terminal der App reicht Eingaben erst weiter,
wenn das Programm direkt vom Terminal liest, `sys.stdin.read(1)` blieb hängen. Jetzt liest es mit
`os.read`.)

Ergebnis mit eingestecktem Kameramodul:

| Pin | Wirkung |
|---|---|
| PA0 | blaue LEDs auf der Platine |
| PA2 | nichts Sichtbares |
| PA11 | nichts Sichtbares (im Schaltplan der Regler für den LED-Ring) |
| PC4 + PC5 | **LED-Ring an der Kameraspitze, leuchtet nur, wenn beide auf 1 stehen** |

Der LED-Ring verhält sich wie eine UND-Verknüpfung. Ausschalten geht mit jedem der beiden Pins, wieder an
geht er nur mit dem, der ihn ausgeschaltet hat. Vermutlich versorgt PC4 („LEDIO+“) den LED-Regler und PC5
schaltet ihn frei, oder umgekehrt. Deshalb setzt die Original-Firmware beide immer gemeinsam. Damit ist
auch klar, was die vier Pins aus dem Einschaltpfad tun: PA3 hält die Versorgung und zeigt sie grün an,
PC4/PC5 schalten das Licht ein, PA2 hat auf dieser Platine keine sichtbare Aufgabe.

---

## 21. Schreibtest im freien Flash-Bereich

Bis hierher hat der Adapter den Flash nur gelesen. Bevor die eigene Firmware draufkommt, soll das Schreiben
einmal dort geprüft werden, wo es nichts kaputt machen kann. `0x05A000` bis `0x0FDFFF` ist in der
Original-Firmware leer (Abschnitt 13). `tools/flashtest` nimmt daraus den 64-KB-Block ab `0x0B0000`:

1. prüfen, dass der Block im Backup leer ist,
2. 64 KB Zufallsmuster (fester Startwert, also jedes Mal dasselbe) schreiben; `tools/txw write` liest jeden
   4-KB-Block gleich nach dem Schreiben zurück und vergleicht,
3. den Block komplett zurücklesen und mit dem Muster vergleichen,
4. den Block wieder löschen und prüfen, dass er komplett `0xFF` ist.

```
erase 0x0b0000 ok
block 16/16 0x0bf000 ok  1.56 KB/s
pattern read back identical
erase 0x0b0000 ok
Write test passed: erase, write, read back and erase again all work. 0x0B0000 is blank again.
```

**Bestanden.** Zwei Erkenntnisse fürs Flashen der Firmware:

- **Tempo:** 1,56 KB/s mit Prüfung jedes Blocks. Die rund 600 KB der eigenen Firmware dauern damit etwa
  7 Minuten.
- **Strom:** Vor jedem Flash-Zugriff setzt `tools/txw` die Peripherie zurück, und das löscht die
  Selbsthaltung. Ein Versuch ohne diesen Reset (`--no-periph-reset`) scheiterte: `flashInit` stürzt dann ab
  und landet bei `PC=0`. Während des Flashens muss also die Taste gehalten werden oder das USB-Ladekabel
  der Kamera stecken. Bei 7 Minuten ist das Ladekabel klar die bessere Wahl.

Zum Abschluss sicherte ein kompletter Dump den ganzen Flash (`lokal/dumps/after-flashtest.bin`), und
`cmp` mit `lokal/dumps/stock-backup.bin` meldet: **identisch.** Außerhalb des Testblocks hat sich also nichts
verändert, und der Testblock selbst ist wieder leer. Damit sind Lesen, Löschen und Schreiben geprüft, und
der Rückweg zur Original-Firmware ist belegt: Genau so würde auch das Backup zurückgeschrieben.

---

## 22. Die eigene Firmware: „EarWaxoscope“

Aus dem OpenBeken-Build mit BF20A6-Treiber (Abschnitte 17 und 18) wird jetzt eine Firmware für genau
diese Platine. Die Änderungen liegen als zwei Patches in `src/openbeken/patches/`:

- `opentxw81x-earcam.patch` für das SDK-Untermodul,
- `obk-earcam.patch` für OpenBeken selbst.

`tools/obk` spielt beide auf einem frischen Stand ein, `tools/obk-patch` schreibt sie nach Änderungen neu.

**Was drin ist:**

| Änderung | Datei | Warum |
|---|---|---|
| Selbsthaltung als Allererstes in `main()`: PA3, PA2, PC4, PC5 auf 1, mit Kontrollausgabe | `src/hal/txw81x/hal_main_txw81x.c` | Bis dahin läuft die Kamera nur, solange die Taste gedrückt ist (Abschnitte 16, 20) |
| Log-UART TX von PC7 auf **PC6** | `project/project_config.h` | Das DP-Pad, an dem der C3 lauscht, ist PC6. OpenTXW81X sendete auf PC7, das Log wäre unsichtbar geblieben |
| ADC-Treiber für OpenBeken | `src/hal/txw81x/hal_adc_txw81x.c` (neu) | Die TXW81x-Portierung hatte keinen, Akkuspannung an PA1 (Abschnitt 20) |
| Statuszeile beim Start und alle 10 s: Akku in mV, Tasten, PA14, Selbsthaltung, LED-Ring, freier Speicher | `hal_main_txw81x.c` | Keine stumme Hardware: Man sieht jederzeit, was die Platine tut |
| Ausschalten per Taste (ca. 3 s halten) | `hal_main_txw81x.c` | Siehe unten |
| Log-Stufe ab Werk 5 (`LOG_EXTRADEBUG`) statt 3 | `src/logging/logging.c`, `platforms/TXW81X/OpenBeken.mk` | Ausführliches Log schon beim ersten Start; `loglevel 3` in der Konsole dreht es zurück |
| Gerätename **EarWaxoscope** | `src/new_cfg.c`, `OpenBeken.mk` | Setup-WLAN `EarWaxoscope_AABBCCDD`, Hostname und MQTT-Name `earwaxoscopeAABBCCDD` |

Das Log läuft wie bei der Original-Firmware mit 921600 Baud über das DP-Pad, also mit `tools/caplog`.
Zusätzlich zeigt OpenBeken es im Browser unter „Logs“.

**Zwei Stolperfallen beim Bauen**, beide jetzt in `tools/obk` abgefangen:

- **Alte Version im Image:** Nach neuer `APP_VERSION` übersetzte `make` die Dateien mit der Versionskennung
  nicht neu. Im Image stand die Version vom Vortag. `tools/obk` löscht deren Objektdateien jetzt vorher.
- **Alte Pins im Image:** Gefährlicher war die zweite Falle. `project_config.h` steckt in fast jeder
  Quelle, aber die Makefiles kennen diese Abhängigkeit nicht. Nach der UART-Änderung war `pin_function.o`
  noch vom Vortag, das Log wäre weiter auf PC7 gelandet. Aufgefallen ist das nur, weil ich im fertigen
  Code nachgesehen habe. `tools/obk` übersetzt jetzt alles neu, sobald `project_config.h` neuer ist als die
  Objektdateien. Beim ersten Versuch löschte das Aufräumen auch die `.o`-Dateien der mitgelieferten
  Toolchain (`tools/gcc`, `crt0.o` & Co.). Die kamen aus dem Toolchain-Archiv zurück, und `tools/obk` lässt
  diesen Ordner jetzt aus.

**Geprüft im fertigen Code** (Disassembly von `project.elf`): `main()` beginnt mit `gpio_set_val` /
`gpio_set_dir` / `gpio_iomap_output` für die vier Pins. `uart_pin_func` legt UART0-TX auf Pin 38 = PC6.
Version im Image: `earwaxoscope-1`.

**Ausschalten:** Beim Schreiben dieser Doku fiel auf, dass die erste Fassung die Kamera nie wieder
ausgeschaltet hätte: Sie setzt PA3, aber nichts löscht es. Ohne Debugger wäre sie an geblieben, bis der Akku
leer ist. Jetzt prüft die Firmware einmal pro Sekunde PA13. Ist die Taste dreimal in Folge gedrückt
(rund 3 s), schaltet sie wie die Original-Firmware ab: PC4, PC5, PA0, PA2 und zuletzt PA3 auf 0. Gezählt wird
erst, nachdem die Taste nach dem Einschalten einmal losgelassen wurde, sonst ginge die Kamera beim langen
Einschalt-Druck gleich wieder aus. PA13 bekommt dazu wie im Original einen 100-kΩ-Pull-down.

**Bewusst noch nicht drin:** Tasten und LED-Ring als OpenBeken-Pins (Rolle und Kanal) und der Lagesensor.
Der LED-Ring leuchtet vorerst ab dem Start, wie bei der Original-Firmware.

Stand: `OpenTXW81X_earwaxoscope-1.bin`, 610.320 Byte, also bis `0x09500F` im Flash, weit vor dem
Einstellungsbereich ab `0x0EF000` (Abschnitt 19).

---

## 23. Erster Start der eigenen Firmware

Geflasht mit USB-Ladekabel an der Kamera:

```
tools/txw write extern/OpenBK7231T_App/output/earwaxoscope-1/OpenTXW81X_earwaxoscope-1.bin --yes
```

Alle 16 Blöcke wurden gelöscht, dann 150 Blöcke à 4 KB geschrieben, jeder sofort geprüft, mit 1,56 KB/s.
Danach `tools/caplog 120`, USB-Kabel ab (Kamera aus), Taste kurz gedrückt. Das Log, gekürzt und ohne MAC:

```
** hgSDK-v2.5.3.7-36533, app-0, build time:Nov 29 2026 07:07:59 **(minilib)
[0] ------- system restart fault -----------
[0][soft_reset]
[0] ------- lvd fault -----------
[1]EarCam: power hold set: PA3=1 PA2=1 PC4=1 PC5=1 (read back)
[2]EarCam: button PA13=1 at boot
OpenTXW81X, version earwaxoscope-1
Info:PINS:ADC: adc_open(HG_ADC0) -> 0
Info:PINS:ADC: add channel PA01 (pin 1) -> 0
Info:MAIN:EarCam boot: battery 3645 mV (raw 2765), button PA13=1, PA14=0, latch PA3=1, ring PC4=1 PC5=1, ...
Info:MAIN:EarCam: button released after power-on; holding it ~3 s switches off
[5862]ieee80211_ap_ioctl:128::set SSID=EarWaxoscope_…
Debug:GEN:|netif ip      = 192.168.4.1                 |
Info:MAIN:EarCam status: battery 3605 mV (raw 2735), button PA13=0, ...
Info:MAIN:EarCam: button held 1 s
Info:MAIN:EarCam: button held 2 s
[34677]EarCam: power off (button held)
```

**Alles, was die Firmware können sollte, tut sie:**

- **Selbsthaltung:** 1 ms nach dem Start stehen PA3, PA2, PC4 und PC5 auf 1, und die Kamera bleibt an. Ein
  kurzer Tastendruck reicht zum Einschalten, das Warten auf die blinkenden LEDs entfällt.
- **Log:** Es kommt komplett über das DP-Pad, vom SDK-Start bis zu den OpenBeken-Meldungen in Stufe
  `ExtraDebug`.
- **Akku:** Der neue ADC-Treiber liefert plausible Werte. 3,65 V beim Start, unter Last (WLAN und LED-Ring)
  3,59 V nach 30 s.
- **Setup-WLAN:** `EarWaxoscope_…`, offen, Kanal 1, Kamera unter `192.168.4.1`.
- **Ausschalten:** 3 s Taste, dann `power off`, und das Log bricht ab. Die Meldung „still powered“, die nach
  2 s gekommen wäre, erscheint nicht: Die Kamera ist aus.

Zwei Kleinigkeiten am Rand:

- **Reset-Grund:** Das SDK meldet beim Start `lvd fault` (Unterspannung). Das ist der vorherige,
  abrupte Stromverlust beim Ausschalten, nichts Neues. *Nachtrag (Abschnitt 30, `efw-4`): Diese
  Überschrift erscheint bei jedem Start und sagt nichts über Unterspannung.*
- **Kein Dateisystem:** `lfs is absent` heißt, OpenBeken hat auf dieser Plattform kein Dateisystem für
  `autoexec.bat`. Pins und Einstellungen speichert es trotzdem, in seinem Konfigurationsbereich.

Als Nächstes kommt das Heimnetz: mit dem Setup-WLAN verbinden, auf `192.168.4.1` Netzname und
WPA2-Passwort eintragen, Neustart, dann im Log den WPA2-Handshake verfolgen.

---

## 24. Im Heimnetz, mit WPA2

Auf `192.168.4.1` Netz und Passwort eingetragen, die Kamera startet neu und meldet sich an. Das Log
(gekürzt, ohne Netzname, MAC und IP):

```
ieee80211_sta_select_keymgmt:47::select keymgmt PSK
vif1 state WPA_AUTHENTICATING -> WPA_ASSOCIATING -> WPA_ASSOCIATED -> WPA_4WAY_HANDSHAKE
WPA: RX message 1 of 4-Way Handshake ... Sending EAPOL-Key 2/4
WPA: RX message 3 of 4-Way Handshake ... Sending EAPOL-Key 4/4
    CCMP
vif1 state WPA_4WAY_HANDSHAKE -> WPA_GROUP_HANDSHAKE -> WPA_COMPLETED(!)
Info:MAIN:Main_OnWiFiStatusChange - WIFI_STA_CONNECTED - 4
Debug:GEN:|netif type    : STA                         |
```

**WPA2-PSK mit CCMP (AES) funktioniert.** Damit ist das eigentliche Ziel erreicht: Die Kamera hängt selbst
im Heimnetz, die IP kommt per DHCP. Der erste Anlauf brach nach dem 4-Wege-Handshake ab (der Router
schickte `disassoc reason 8`), der zweite lief durch. Der Empfang ist mit −77 bis −87 dBm schwach. Fürs
Video lohnt ein Platz nahe am Router.

**Ein Fund am Rand: Schlüssel im Log.** Bei `LOG_EXTRADEBUG` gibt die Funk-Bibliothek des SDK beim
Verbinden den paarweisen und den Gruppenschlüssel (PTK, GTK) als Hex aus. Das WLAN-Passwort selbst steht
nicht drin, OpenBeken schreibt `Using Pass [********]`. Netzname, MACs und Sitzungsschlüssel gehören
trotzdem nicht in ein Video oder einen Fehlerbericht. Die Ausgabe kommt aus `lmac_bgn_set_key` in
`liblmac.a`. Disassembliert prüft sie ein Byte an `ops+0x94` und gibt nur ab Stufe 3 aus, gesetzt wird
es von `lmac_bgn_set_dbg_level(ops, stufe)`. Ab `earwaxoscope-2` setzt die Firmware diese Stufe direkt
nach `lmac_bgn_init` auf 2, und der neue Befehl `LmacDebug 3` hebt sie bei Bedarf wieder an. Die
OpenBeken-Meldungen bleiben dabei auf `ExtraDebug`.

---

## 25. Das erste Bild, und warum die Farben falsch waren

Der Kameratreiber startet nicht von selbst. Über die HTTP-Schnittstelle von OpenBeken:

```bash
curl "http://<IP>/cm?cmnd=startDriver%20TXWCAM"
```

Das Log zeigt, dass unser BF20A6-Treiber den Sensor erkennt und mit voller Auflösung einrichtet:

```
Info:MAIN:Starting TXWCAM.
[406902]SID: id=0xa6 expect=0xa6 addr8={0xdc,0xdd} addr7=0x6e reg=0xfd
[406903]sensor driver match: name=bf20a6 id=0xa6 num=23 addr7=0x6e mclk=24000000 pix=640x480
[406957]init table num:396
[406958]SENSR ident ok:640*480
[406958]csi set size ====>640*480
port:7070       fd:4
Info:MAIN:Started TXWCAM.
```

`ffplay rtsp://<IP>:7070/webcam` bekommt ein MJPEG-Bild mit etwa 2,2 Mbit/s. **Das Bild ist da**, aber mit
merkwürdigen Farben: Die Formen stimmen, Helligkeit und Farbe springen dagegen wie bei einer
Tontrennung.

![Erstes Bild mit vertauschten Datenleitungen](bilder/08-erstes-bild-d5-d6.png)

**Die Ursache steckt in der Kamera-Schnittstelle (DVP).** Die YUV-Reihenfolge stellt das SDK für alle
Sensoren gemeinsam über `YUV_MODE` ein (`vpp_set_ycbcr`, 0 = YUYV). Der Wert `colrarray` im Sensortreiber
spielt bei YUV keine Rolle, alle 25 Treiber des SDK haben dort 2. Der Vergleich mit der Einrichtung in der
Original-Firmware (ab `0x18017e44`, direkt nach der Meldung `csi dvp_size_set`) zeigt dieselbe Reihenfolge
von Aufrufen, mit einem Unterschied:

| Aufruf (ioctl-Nummer) | Original-Firmware | OpenTXW81X |
|---|---|---|
| `dvp_set_exchange_d5_d6` (14) | **1** | 0 |
| `dvp_set_hsync_polarity` (6) / `vsync` (7) | aus dem Sensortreiber | gleich |
| `dvp_set_format` (0) | 0 = YUV | gleich |
| `vpp_set_ycbcr` | 0 = YUYV | gleich |

Die Original-Firmware **tauscht die Datenleitungen D5 und D6**. Auf dieser Platine sind sie also vertauscht
verdrahtet, und die Firmware gleicht das aus. Ohne den Tausch sind in jedem Byte die Bits 5 und 6
vertauscht. Helligkeit und Farbe verlieren damit ihre stetige Abstufung, und genau so sah das Bild aus.
`earwaxoscope-3` setzt den Tausch für diese Platine (`#if EARCAM_OTOSCOPE` in `csi_v2.c`).

Geflasht diesmal mit `--no-chip-erase`. Dann löscht `tools/txw` nur die zehn 64-KB-Blöcke, die die
Firmware belegt (`0x000000`–`0x09FFFF`). Der Einstellungsbereich ab `0x0EF000` mit dem WLAN bleibt
erhalten, die Kamera ist nach dem Update sofort wieder im Heimnetz. **Danach stimmt das Bild:**

![Richtiges Bild nach dem D5/D6-Tausch: die Kamera filmt den ESP32-C3, über den sie geflasht wurde](bilder/09-bild-richtig.png)

**Verzug:** Mit den Standardeinstellungen der Player lagen 1 bis 2 s zwischen Bewegung und Bild. Zwei
Gründe liegen beim Player: Die Kamera kündigt neben dem Bild eine Tonspur mit `audio_sample_rate:0` an,
an der Player ihren Takt ausrichten wollen, und RTSP-Player puffern standardmäßig. Ohne Ton und mit
kleinem Puffer ist der Verzug erträglich:

```bash
vlc --no-audio --network-caching=100 rtsp://<IP>:7070/webcam
```

VLC zieht seinen Puffer dabei selbst auf etwa 250 ms hoch (`pts_delay increased to 249 ms`), weil die
Bilder bei dem schwachen WLAN unregelmäßig ankommen. Dazu kamen ständig `Timestamp conversion failed …:
no reference clock` und `Could not convert timestamp 0`, und das Bild lief nicht sauber.

**Ursache war die Tonspur.** Die Zeitstempel der Bildspur sind in Ordnung (90-kHz-Takt aus der
Aufnahmezeit jedes Bildes, `rtp-jpeg.c`), und alle 5 s geht ein RTCP-Senderbericht raus. Der RTSP-Server
„spook“ legt aber zusätzlich eine Tonspur an, mit `audio_sample_rate:0`. Ihre RTP-Zeitstempel sind damit
immer `Zeit × 0 / 1000 = 0` (`rtp-audio.c`). VLC baut seine Referenzuhr aus allen Spuren und bekommt von
der Tonspur nur Nullen, auch mit `--no-audio`, weil es die Spur trotzdem einrichtet. Das Otoskop hat
ohnehin kein Mikrofon. `earwaxoscope-7` lässt die Tonspur für diese Platine weg (`live.c`, im fertigen
Code: `creat_stream(r, R_RTP_JPEG, NULL)`) und startet den Audio-ADC gar nicht erst. Das spart nebenbei
Speicher.

**Der zweite Fehler steckt im RTCP-Senderbericht.** Danach kamen die Uhr-Fehler deutlich seltener, aber
noch alle paar Dutzend Sekunden. Laut RFC 3550 muss ein Senderbericht Uhrzeit und RTP-Zeitstempel
**desselben Augenblicks** enthalten, denn daraus rechnet der Player seine Uhr. Spook nahm für die Uhrzeit
`gettimeofday()` beim Senden und für den RTP-Zeitstempel `ep->last_timestamp`, also die Aufnahmezeit des
zuletzt verschickten Bildes. Die Lücke dazwischen schwankt mit der WLAN-Verzögerung, und jeder Bericht
verschob die Uhr des Players ein Stück. Zudem sind Systemuhr und Bild-Zeitstempel (`os_jiffies()`)
verschiedene Uhren. Ab `earwaxoscope-9` kommen beide Werte aus `os_jiffies()` zum Sendezeitpunkt: NTP
aus den Millisekunden, RTP als `Start + 90 × ms`, so wie die Bilder gestempelt werden (`rtp.c`).

Die vielen `libva`/`vaInitialize`-Meldungen sind dagegen harmlos: VLC sucht eine Hardware-Dekodierung,
findet keine und dekodiert in Software. Mit `--avcodec-hw=none` sind sie weg. Das ist auch nötig, damit
VLCs Filter „transform“ funktioniert.

**Ausrichtung:** Schiebt man etwas nach links, wandert es im Bild nach rechts, und oben und unten genauso.
Das Bild war also um 180° gedreht. Der BF20A6 kann das selbst: Register `0x4a`, Bit 3 spiegelt
waagerecht, Bit 2 kippt senkrecht (so in Espressifs esp32-camera, `set_hmirror` / `set_vflip`). Die
Init-Tabelle der Original-Firmware endet mit `0x4a = 0x0c`, setzt also beides. Vermutlich hat die
Suear-App das wieder zurückgedreht, sie nutzt dafür auch den Lagesensor. `tools/gen_bf20a6.py` schreibt
jetzt standardmäßig `0x00` (`--orientation stock` behält `0x0c`). Ab `earwaxoscope-4` gibt es dazu den
Befehl `CAM_Flip <spiegeln> <kippen>`. Er schreibt das Register über die I2C-Verbindung des Sensors
(`iic_test` im SDK) und meldet den gelesenen Wert zurück. `CAM_Flip 1 1` dreht wieder um 180°, je nachdem,
wie man die Kamera hält.

**Kameratreiber dauerhaft an:** OpenBeken speichert einen Startbefehl in seiner Konfiguration.

```bash
curl "http://<IP>/cm?cmnd=StartupCommand%20%22startDriver%20TXWCAM%22%201"
```

Die `1` am Ende führt ihn auch gleich aus. Die Startseite zeigt danach „1 drivers active (TXWCAM)“.

## 26. Lagesensor-Treiber: automatisch aufrecht

Mit `CAM_Flip` lässt sich das Bild drehen, aber von Hand. Der Lagesensor kann das automatisch, soweit es die
Hardware zulässt. Der BF20A6 kann nur spiegeln und kippen, also um 0° oder 180° drehen. Für 90°-Schritte
müsste das Bild vor dem JPEG-Encoder gedreht werden, das macht man besser im Empfänger (OBS, Home Assistant).

`earwaxoscope-5` bringt dafür einen Treiber mit (`src/hal/txw81x/hal_gsensor_txw81x.c`), alles nach dem
Vorbild der Original-Firmware (Abschnitt 20):

- **Bus:** I2C1 an PA4 (SCL) und PA5 (SDA). I2C1 und SPI1 sind im TXW81x derselbe Baustein
  (`IIC1_BASE == SPI1_BASE`). OpenTXW81X meldet ihn als SPI1 an, die Original-Firmware nutzt ihn als I2C1.
  Für diese Platine meldet `device.c` jetzt I2C1 an (`hgi2c_v1_attach(HG_I2C1_DEVID, &iic1)`). Die Pins stehen
  in `project_config.h`. Im fertigen Code landen sie wie im Original auf den IO-Matrix-Funktionen 40/41.
- **Einstellungen wie im Original:** Master, 7 Bit, 346 kHz, SDA-Verzögerung und Filter 20, Adresse `0x27`,
  Kennung prüfen (`0x13` in `0x01`), dann die Init-Tabelle mit den Pausen.
- **Messen:** Ein eigener Task liest alle 200 ms X/Y/Z (Register `0x02`–`0x07`) und gibt die Werte alle
  2 s im Log aus.
- **Ausrichtung ohne Raten:** Welche Achse des Lagesensors in Blickrichtung zeigt, ist nicht bekannt. Der
  Treiber braucht es auch nicht zu wissen. `GSensor_Calibrate` merkt sich die Schwerkraft, während das Bild
  aufrecht ist. Danach vergleicht der Treiber den Winkel zwischen dieser Referenz und der aktuellen
  Schwerkraft: Über etwa 100° wird das Bild gedreht (`0x4a = 0x0c`), unter etwa 80° wieder zurück. Die Lücke
  dazwischen verhindert Flackern an der 90°-Grenze. Zeigt die Kamera senkrecht nach unten oder oben, ist die
  Drehung um die Blickachse nicht bestimmbar. Der Winkel bleibt dann klein, und das Bild bleibt, wie es ist.
- **Befehle:** `GSensor` (Zustand), `GSensor_Calibrate`, `GSensor_Ref x y z` (Referenz setzen, etwa im
  Startbefehl), `GSensor_Auto 0|1`. `CAM_Flip` mit Argumenten schaltet die Automatik ab.

Die Referenz bleibt bis zum Neustart. Dauerhaft wird sie über den Startbefehl, den `GSensor_Calibrate`
gleich passend ins Log schreibt:
`StartupCommand "backlog startDriver TXWCAM; GSensor_Ref x y z"`.

**Erster Test auf der Kamera:** `EarCam g-sensor: … chip id at 0x27 reg 0x01 = 0x13 (expected 0x13 …)`,
die Init-Tabelle wird geschrieben, der Treiber läuft. Das Log liest man bequem über WLAN mit
`nc <IP> 9000` (der TCP-Log-Server von OpenBeken), ganz ohne Adapter.

**Wozu eigentlich kalibrieren?** Die Frage kam zu Recht. Die Kalibrierung hält nur fest, wie der
Lagesensor gegenüber dem Bild eingebaut ist, und das ist bei jedem Gerät dieses Modells gleich. Zwei
Messungen klären es:

| Haltung | x | y | z |
|---|---|---|---|
| waagerecht, Bild aufrecht | −981 | 199 | **2161** |
| senkrecht nach unten | **−2104** | 203 | 110 |

**X ist die Blickrichtung, Z zeigt bei aufrechtem Bild nach oben**, Y liegt quer. Die Drehung um die
Blickachse ist damit `atan2(y, z)`: 0° aufrecht, ±180° auf dem Kopf. Kippen nach vorn oder hinten ändert
nur x und spielt keine Rolle. Über 100° wird das Bild gedreht, unter 80° zurück. Zeigt die Kamera auf etwa
20° genau nach unten oder oben (die Schwerkraft quer zur Blickachse liegt dann unter 35 % von 1 g), lässt die
Firmware die Ausrichtung, wie sie ist. In dieser Lage sagt die Schwerkraft nichts darüber, wo im Bild oben
ist. Die Kalibrierung ist damit entfallen. Welche Achse oben ist, stellt man in `earwaxoscope-6` in der
Weboberfläche ein (Abschnitt 27).

## 27. Bildeinstellungen in der Weboberfläche

**Die Bildlage ist komplizierter als gedacht.** In VLC sah das Bild erst mit „Horizontal spiegeln“ plus
„Drehen 270°“ richtig aus. Und bei 640 × 480 liegt der Ohrlöffel an der Spitze rechts im Bild, nicht unten.
Der Bildsensor ist also **um 90° gedreht eingebaut**, und sein Bild ist zusätzlich **spiegelverkehrt**.
Damit erklärt sich auch, warum die Original-Firmware 480 × 480 liefert: Ein quadratisches Bild kann die
Suear-App um 90° drehen, ohne dass sich das Format ändert.

**Was die Kamera selbst kann und was nicht:**

- **Spiegeln, waagerecht und senkrecht:** ja, der BF20A6 macht das selbst (Register `0x4a`, Bits 3 und 2).
  Beides zusammen ergibt eine Drehung um 180°.
- **Um 90° drehen:** nein. Dafür entsteht die erste Bildzeile aus der ersten Spalte des Originals, also
  braucht man das ganze Bild im Speicher. Bei 640 × 480 sind das als YUV rund 460 KB. Der TXW816 hat keinen
  externen RAM, bei laufender Kamera sind etwa 37 KB frei, und die Bildverarbeitung arbeitet in Streifen
  von 32 Zeilen (`yuvbuf` in `csi_v2.c`). Die 90° gehören deshalb in den Empfänger: in VLC als
  Transformieren/Drehen, in OBS als Filter „Transformieren“.

**Einstellen ohne neu zu flashen:** `earwaxoscope-6` macht die Bildeinstellungen zu OpenBeken-Kanälen. Die
erscheinen auf der Startseite der Kamera als Schalter und Auswahl, wirken innerhalb von 200 ms, lassen sich
live in VLC prüfen und bleiben über Neustarts erhalten (Startwert −1, Flash-Variablen; OpenBeken merkt sich
nur die Kanäle 0 bis 11, und 8 bis 11 belegt der LED-Treiber):

| Kanal | Bedienelement | Wirkung |
|---|---|---|
| 1 | Schalter „Spiegeln waagerecht“ | Register `0x4a` Bit 3 |
| 2 | Schalter „Spiegeln senkrecht“ | Register `0x4a` Bit 2 |
| 3 | Schalter „Automatisch 180 Grad (Lagesensor)“ | Steht die Kamera auf dem Kopf, werden beide Bits umgekehrt |
| 4 | Auswahl „Oben im Bild ist“ (+Z, +Y, −Z, −Y) | Welche Lagesensor-Achse bei aufrechtem Bild nach oben zeigt |
| 5 | Anzeige „Drehwinkel (Grad)“ | Drehung um die Blickachse, bezogen auf die gewählte Achse |
| 6 | Anzeige „Akku (mV)“ | alle 10 s aus dem ADC |

Die Kanäle setzt nur die Hauptschleife von OpenBeken. Der Task des Lagesensors liest sie alle 200 ms,
berechnet die Drehung und schreibt Register `0x4a`, sobald sich etwas ändert. `CAM_Flip m f` setzt jetzt
nur die Kanäle 1 und 2 und schaltet die Automatik ab, damit Weboberfläche und Befehl denselben Stand
zeigen. Über MQTT landen die Kanäle später auch in Home Assistant.

**Auf der Kamera getestet:** Die Schalter wirken sofort. Im Log steht zu jedem Umschalten eine Zeile wie
`EarCam view: BF20A6 0x4a bits = 0x08 (mirror 1, flip 0, …)` bzw. `0x0c` mit beiden Bits, danach
`SaveFlashVars: saved 64 bytes`, die Einstellung ist also gespeichert. Der Drehwinkel in Kanal 5 läuft live
mit. Hält man die Kamera um 90° gedreht (so, dass der Ohrlöffel unten im Bild liegt), zeigt Y nach oben
(y ≈ +2000), und der Winkel steht bezogen auf +Z bei etwa 90°. Die Automatik bleibt dann korrekt
untätig, denn 90° liegt in der Lücke zwischen 80° und 100°. Für diese Haltung gehört unter
„Oben im Bild ist“ deshalb +Y.

Nebenbei: Beim Streamen erreicht der Chip 72 bis 76 °C, und der freie Speicher sinkt zeitweise auf
17 bis 25 KB.

**Nur: Am Bild änderte sich nichts.** Die Firmware meldete brav `0x4a bits = 0x08`, aber das
Zurücklesen per `CAM_Flip` ergab jedes Mal `0x00`. Die Zugriffe kamen nie beim Sensor an. Der Grund steht
in `csi_v2.c`: Nach der Init-Tabelle schließt das SDK den I2C-Bus zum Bildsensor (`i2c_close(iic_test)`,
direkt vor „SENSR ident ok“). Der Lesezugriff schlug damit fehl und ließ den Wert auf 0, der
Schreibzugriff ging ins Leere. Ab `earwaxoscope-8` öffnet `EarCam_CamReg()` den Bus für jeden Zugriff mit
denselben Einstellungen wie die Initialisierung (120 kHz, SDA-Verzögerung und Filter 20, Strong Output,
Adresse `0x6E`), liest, ändert, liest zur Kontrolle zurück und schließt ihn wieder. Stimmt der
zurückgelesene Wert nicht, versucht die Firmware es erneut und meldet den Fehler höchstens alle 5 s. Die
Lehre daraus: Eine Erfolgsmeldung im Log beweist nichts, solange man den Wert nicht zurückliest.

**Vorgehen:** Mit „Automatisch“ aus erst Spiegeln einstellen, bis das Bild nicht mehr spiegelverkehrt ist.
Die 90° stellt man fest im Empfänger ein. Dann die Kamera so halten, wie sie benutzt wird, Bild aufrecht,
und unter „Oben im Bild ist“ die Achse wählen, bei der der Drehwinkel nahe 0° steht. Zum Schluss
„Automatisch“ einschalten.

## 28. Unterspannungsschutz

Mit fast leerem Akku (3,05 V) startete die Kamera, brach aber nach knapp 6 s zusammen, genau als das WLAN
anlief (das Log endet mitten in einer Zeile; die Überschrift `lvd fault` beweist das nicht, siehe Nachtrag in
Abschnitt 30). OpenBeken zählt jeden Start, der
keine 5 s durchhält, als Fehlstart, und nach fünf davon in Folge startet es im abgesicherten Modus:
`###### safe mode activated - boot failures 5`. Dann öffnet es nur sein Einrichtungs-WLAN, und Startbefehl
und Kameratreiber laufen nicht. Für den Benutzer sieht das aus wie „Kamera kaputt“. Die Original-Firmware
startet unter etwa 3,5 V gar nicht erst.

Die Ladeerkennung ist inzwischen gemessen: **PA14 ist 1, solange das Ladekabel steckt**, und 0 im
Akkubetrieb. `earwaxoscope-10` schützt den Akku damit so:

| Wann | Bedingung | Reaktion |
|---|---|---|
| Beim Einschalten, vor WLAN und Stream | ohne Ladekabel und unter 3,40 V | blaue LEDs 5× blinken, ausschalten |
| Im Betrieb (Statusprüfung alle 10 s) | ohne Ladekabel und dreimal in Folge unter 3,30 V | 3× blinken, ausschalten |
| Am Ladekabel | — | startet und läuft immer |

Beim Blinken geht vorher der LED-Ring aus, weil er am meisten Strom zieht. PA3, die grüne LED, bleibt bis
zum Schluss an, denn sie hält die Versorgung. Ein solches gewolltes Abschalten markiert den Start vorher
als vollständig (`HAL_FlashVars_SaveBootComplete`) und zählt damit nicht als Fehlstart. Hält man beim
Einschalten die Taste noch fest, bleibt die Firmware stehen, statt weiterzustarten. Steckt man dann das
Ladekabel ein, startet sie neu. Die Statuszeile sagt jetzt ausdrücklich „charging cable in (PA14=1)“ oder
„on battery (PA14=0)“.

**Aus dem abgesicherten Modus herauskommen:** Ladekabel anstecken, die Kamera mindestens 10 s laufen
lassen (ein vollständiger Start setzt den Zähler zurück), dann einmal neu starten.

**Erster Start mit `earwaxoscope-10`** (Akku, kein Kabel):

```
Info:MAIN:EarCam: battery at power-on 3554 mV (raw 2696), on battery; minimum without cable 3400 mV
Info:MAIN:Starting TXWCAM.  …  sensor driver match: name=bf20a6 … pix=640x480
Info:I2C:EarCam view: BF20A6 0x4a = 0x0c read back (mirror 0, flip 0, auto turn 1, turn 150 deg)
… WPA_GROUP_HANDSHAKE -> WPA_COMPLETED(!)
Info:MAIN:Boot complete time reached (5 seconds)
```

Der Akku liegt über der Schwelle, also startet sie normal, nicht mehr im abgesicherten Modus. Die Automatik
dreht das Bild (Kamera um 150° gedreht), der Wert ist im Sensor zurückgelesen. Das WLAN verbindet sich
diesmal mit −70 dBm. Die Schlüsselausgabe von `liblmac` ist weg. Eine Zeile mit einem Teil des
Gruppenschlüssels bleibt aber: `RSN: received GTK in pairwise handshake: …`. Die kommt aus dem
WPA-Teil in `libwifi.a`, nicht aus `liblmac`, und hängt nicht an `LmacDebug`.

## 29. In OBS einbinden

OBS Studio (getestet mit Version 32) spielt den RTSP-Strom über seine Medienquelle ab, die intern FFmpeg
nutzt:

1. Quellen → „+“ → **Medienquelle**.
2. **„Lokale Datei“ abwählen**, Eingabe `rtsp://<IP>:7070/webcam`, Eingabeformat leer.
3. **Netzwerkpufferung 0 MB**, für wenig Verzug.
4. Wiederverbindungsverzögerung 2 s, „Neustart der Wiedergabe, wenn Quelle aktiv wird“ an. Dann verbindet
   OBS nach einem WLAN-Aussetzer oder Kamera-Neustart selbst wieder.
5. Hardwaredekodierung aus. Bei MJPEG bringt sie nichts.

Ruckelt das Bild oder zeigt es Klötzchen, verliert das WLAN Pakete. Dann unter „FFmpeg-Optionen“
`rtsp_transport=tcp` eintragen. Das kostet etwas Verzug, dafür gibt es keine Lücken mehr. Die
Bildausrichtung macht die Kamera selbst (Abschnitt 27). Für eine Drehung um 90° gibt es in OBS
„Transformieren → 90° drehen“.

Die IP kommt per DHCP. Eine feste Zuweisung im Router (MAC auf der Kamera-Webseite unter „Device MAC“)
sorgt dafür, dass OBS die Kamera auch morgen noch unter derselben Adresse findet.

Für das Video gibt es eine eigene Szene **„[9] Tisch & EarCam“**: die Tisch-Kamera (HDMI-Aufnahme, wie in
„[2] HDMI Overhead“ um 180° gedreht) bildschirmfüllend, darüber die EarCam als 800 × 600 großes
Bild-im-Bild unten rechts (Quelle „EarWaxoscope“, Medienquelle mit den Einstellungen oben). Angelegt
direkt in der Szenensammlung, während OBS geschlossen war, mit Sicherung der vorherigen Datei.

**Verzug in OBS:** Trotz Netzwerkpufferung 0 MB lag die EarCam in OBS weit hinter dem Geschehen, deutlich
mehr als in VLC mit `--network-caching=100`. Die Medienquelle nutzt FFmpeg mit Voreinstellungen, die auf
Puffern ausgelegt sind: Analyse des Stroms vor dem Start und Umsortierpuffer für RTP. Abhilfe bringen dieselben
Schalter, mit denen ffplay schnell ist. Sie gehören ins Feld „FFmpeg-Optionen“ der Medienquelle:
`fflags=nobuffer flags=low_delay max_delay=0 reorder_queue_size=0 probesize=32 analyzeduration=0`.
Zum Vergleich liegt in der Szene eine zweite, ausgeblendete Quelle „EarWaxoscope (VLC)“ (VLC-Quelle mit
100 ms Netzwerkpuffer) an derselben Stelle. Man blendet die eine aus und die andere ein und behält die
schnellere. Ergebnis: Mit den FFmpeg-Optionen passt der Verzug in OBS. Die VLC-Quelle bleibt als
ausgeblendete Reserve in der Szene.

## Ziel erreicht

Von den ersten drei Fotos der zerlegten Kamera bis hierher: Das Otoskop hängt mit eigener Firmware per
WPA2 im Heimnetz und liefert ein RTSP-Bild in voller Sensorauflösung. Es lässt sich per Taste ein- und
ausschalten, meldet seinen Akkustand und erzählt im Log, was es tut. Die Original-Firmware liegt als
geprüftes Backup bereit und lässt sich jederzeit zurückspielen.

## 30. Eigene Firmware ohne OpenBeken

OpenBeken hat uns schnell zum Ziel gebracht. Das meiste davon braucht die Kamera aber nicht: MQTT, Home
Assistant, die Pin-Verwaltung, Skripte, Treiber für Steckdosen und Lampen. Das alles kostet Speicher, und
der wird gerade beim Streamen knapp. Die Kamera muss vor allem Bilder an OBS liefern. Dazu kommen eine
schlichte Webseite für die Einstellungen und ein Log, in dem man Akku, Lagesensor und alles sieht, was die
Kamera tut. Ein Web-Update ist nicht geplant, geflasht wird weiter über den Adapter.

**Der Weg:** Das Taixin-SDK bringt ein eigenes Beispielprojekt mit (`project/main.c`). Es richtet Speicher,
Systemkonfiguration, WLAN, Netzwerk, DHCP, Kamera und JPEG-Kodierer ein. OpenBeken hängt sich nur über eine
Zeile im Makefile ein und ersetzt dieses `main.c`. Wir nehmen das Beispiel selbst und füllen seine zwei
leeren Haken (`__weak`-Funktionen):

| Haken | Wann | Was wir dort tun |
|---|---|---|
| `user_io_preconfig()` | gleich nach dem Laden der Systemkonfiguration, vor dem WLAN | Selbsthaltung, Taste, Akkuprüfung, Log |
| `user_protocol()` | Netzwerk und Kamera laufen | RTSP-Server, Lagesensor, WLAN-Log |

Die Hardware-Teile aus `earwaxoscope-10` (Selbsthaltung, Taste, Akku, Unterspannung, Lagesensor,
Bildlage) rufen fast nur SDK-Funktionen auf. Sie wandern praktisch unverändert mit. Unsere Korrekturen am
SDK bleiben: BF20A6-Treiber, D5/D6-Tausch, keine Tonspur, Senderbericht repariert.

**Aufbau:** Alles liegt im neuen Ordner `src/firmware/`. Der Anlauf mit OpenBeken (`src/openbeken/`, gebaut
in `extern/OpenBK7231T_App`) bleibt unverändert.

| Pfad | Inhalt |
|---|---|
| `src/firmware/main/` | unsere Anwendung: `app.c` (Haken, Einstellungen), `board.c` (Pins, Akku, Taste, Statuszeile), `gsensor.c`, `camera.c`, `log.c`, `logsrv.c` |
| `src/firmware/app.mk` | hängt `main/` in den SDK-Build ein |
| `src/firmware/patches/opentxw81x-earcam-fw.patch` | alle Änderungen am SDK, mit `tools/fw-patch` erzeugt |
| `tools/txw81x_pack.py` | Packer für das Flash-Image (aus OpenBeken übernommen, MIT-Lizenz) |
| `extern/OpenTXW81X` | das SDK, wird von `tools/fw` geholt (Stand `EFW_SDK_REF` in `tools/versions.env`) |
| `build/firmware/<Version>/` | fertiges Image `EarWaxoscope_<Version>.bin` |

Gebaut wird mit `tools/fw`. Das Skript holt beim ersten Lauf das SDK, packt den C-SKY-Compiler aus, spielt
den Patch ein, baut und packt. Gegenüber dem OpenBeken-Patch kommen im SDK vier Änderungen dazu: Das
Makefile bindet `src/firmware/app.mk` statt OpenBeken ein, das eigene WLAN heißt `EarWaxoscope_…`, das
Beispiel gibt nicht mehr jede Sekunde den Speicherstand aus, und der Mikrofon-Teil (`AUDIO_EN`) ist aus,
denn die Kamera hat keins.

| | OpenBeken (`earwaxoscope-10`) | eigene Firmware (`efw-1`) |
|---|---|---|
| Flash-Image | 608.272 Byte | 459.792 Byte |
| Programm und Daten (`size`: text + data + bss) | 646.280 Byte | 477.712 Byte |
| fest belegtes RAM (Variablen) | bis `0x2000e304` | bis `0x20009f9c`, gut 17 KB weniger |

Das Beispielprojekt reserviert dafür 30 statt 10 KB für WLAN-Puffer, so wie Taixin es für Kameras
vorsieht. Unterm Strich bleibt freier Speicher etwa gleich, das WLAN hat aber mehr Puffer. Wie viel
wirklich frei ist, zeigt die Statuszeile.

**Das Log über WLAN:** Jede Ausgabe der Firmware läuft im SDK durch eine Funktion (`hgprintf_out`). Mit
`print_redirect()` lässt sie sich umleiten. Unsere Umleitung schreibt alles wie vorher auf den UART und
legt eine Kopie in einen 8-KB-Ringpuffer. Ein TCP-Server auf Port 9000 schickt erst den Puffer, also das
Boot-Log, soweit es noch hineinpasst, und dann alles Neue. Anders als bei OpenBeken stehen dort auch die
Meldungen des WLAN-Stacks, des RTSP-Servers und des SDK. Abrufen mit `nc <IP> 9000`.

**Temperatur:** Der Chip hat einen Temperaturfühler im Funkteil. Der ADC-Treiber führt ihn als internen
Kanal (`ADC_CHANNEL_RF_TEMPERATURE`) und rechnet ihn in °C um. Die Statuszeile liest ihn erst nach dem
WLAN-Start.

**Die Statuszeile** kommt alle 10 s und enthält alles, was später auch die Webseite zeigt:

```
[   20.012] I status battery 3912 mV (raw 2967) battery | button 0 | ring 1 | g-sensor ok x -120 y 40 z 2080 turn 1 deg | chip 31 C | heap 41234 free | ap ip 192.168.4.1 rssi 0 | up 0:00:20
```

(Werte hier nur als Beispiel für das Format.)

**In Etappen:** Jede Etappe wird einzeln geflasht und getestet.

| Etappe | Inhalt | Stand |
|---|---|---|
| 1. Grundgerüst | Selbsthaltung, Taste aus/an, Akku mit Unterspannungsschutz, LED-Ring, Lagesensor, RTSP, Log über UART und WLAN (Port 9000) mit Statuszeile | läuft, mit `efw-2` getestet |
| 2. WLAN | Einstellungen im Flash, Heimnetz mit WPA2, ohne Zugangsdaten eigenes WLAN mit Einrichtungsseite, Rückfall ins Einrichtungs-WLAN; dazu schon die Bildeinstellungen und alle Sensordaten auf der Seite | läuft (`efw-2`): Einrichtung per Handy, Heimnetz, Bild in VLC |
| 3. Bild | RTSP auf Port 7070 wie bisher, OBS-Szene unverändert | läuft, VLC zeigt das Bild, gleiche IP wie vorher |
| 4. Webseite | Spiegeln, Kippen, 180°-Automatik, LED-Ring, alle Sensordaten live, WLAN-Daten, Neustart, Vorschaubild; dazu Bildregler, Info-Reiter, Log im Browser, Selbst aus | läuft mit `efw-4` (Seite, Vorschaubild, Bildlage, Bildregler); `efw-5` ohne Sendeleistung läuft; `efw-6` mit Standbild, Kamera-Einstellungen und neuer Seite gebaut, Test steht aus |
| 5. Lagesensor | automatische 180°-Drehung wie bisher | läuft (`efw-3`: Kamera umgedreht, Bild mitgedreht) |

Etappe 1 bringt Lagesensor und RTSP schon mit, weil der Code aus OpenBeken fertig vorliegt. Die
Einstellungen sind in Etappe 1 noch fest: Spiegeln und Kippen aus, Automatik an, oben ist +Z, LED-Ring an.

**WLAN in Etappe 1:** Die neue Firmware liest ihre WLAN-Daten aus der Systemkonfiguration des SDK bei
`0xFE000`. Dort steht nichts: OpenBeken hat den Bereich nie beschrieben, und beim ersten Flashen wurde der
Chip komplett gelöscht. Die Firmware startet also mit den Vorgaben des Beispiels: eigenes, offenes WLAN
`EarWaxoscope_` plus drei Bytes der MAC-Adresse, Kamera unter `192.168.4.1`. Die OpenBeken-Einstellungen bei
`0x0EF000` mit dem Heimnetz bleiben unberührt, denn das neue Image belegt nur `0x000000`–`0x07FFFF`. Der
Rückweg zu `earwaxoscope-10` geht also jederzeit mit `--no-chip-erase`, und die Kamera ist danach sofort
wieder im Heimnetz.

`efw-1` wurde nicht einzeln geflasht. Damit die Kamera gleich im richtigen WLAN landet, ging es direkt mit
Etappe 2 weiter. Der Code von Etappe 1 läuft mit `efw-2` zum ersten Mal.

### Etappe 2: Heimnetz und Einrichtungsseite

Vorab liefen drei Recherchen parallel: WLAN-Steuerung im SDK, Speichern im Flash, Webserver. Diese
Ergebnisse bestimmen den Aufbau:

- **Speichern:** Das SDK legt seine Systemkonfiguration (`struct sys_config`) mit `syscfg_save()` in zwei
  4-KB-Sektoren bei `0xFE000` und `0xFF000` ab, abwechselnd und mit CRC16. Der alte Datensatz bleibt
  gültig, bis der neue geprüft ist. Ein Stromausfall beim Speichern kostet höchstens die letzte Änderung.
  Die Original-Firmware nutzt genau dieses Format: Im Dump steht ihr Datensatz, die Prüfsumme lässt sich
  nachrechnen. Unsere Einstellungen hängen hinten an diese Struktur an (`src/firmware/main/earcam_cfg.h`):
  Heimnetz, WPA2-Schlüssel, Bildeinstellungen und ein Merker „beim nächsten Start Einrichtung“.
- **Eigene Versionsnummer:** Original-Firmware und SDK-Beispiel tragen beide die Versionsnummer `0x0103`,
  teilen die Struktur aber verschieden auf. Nach dem Zurückspielen des Backups hätte unsere Firmware den
  Datensatz der Original-Firmware also übernommen und Unsinn als IP-Adresse gelesen. Mit der eigenen Nummer
  `0xEC01` verwirft sie fremde Datensätze.
- **AP und Station teilen sich die WLAN-Felder:** Das SDK kennt nur einen Satz aus Name, Passwort und
  Schlüssel für beide Betriebsarten. Die Firmware baut ihn deshalb bei jedem Start aus unseren Feldern neu,
  bevor das WLAN startet. Was das SDK später selbst speichert, etwa den Kanal des Routers für einen
  schnelleren Wiederaufbau, kann das Heimnetz so nicht überschreiben.
- **WPA2-Schlüssel:** Die WLAN-Bibliothek leitet den Schlüssel nicht selbst aus dem Passwort ab. Das macht
  `wpa_passphrase()` (PBKDF2 mit 4096 Runden) einmal beim Speichern, im Flash steht der fertige Schlüssel.
- **Kein Moduswechsel im laufenden Betrieb:** Von Station auf eigenes WLAN umschalten geht im SDK nur mit
  Tricks. Die Netzwerkschnittstelle der Station hat keine Aufräumfunktion, und das AP-Interface trägt
  Name und Schlüssel des Heimnetzes, würde also einen Klon davon aussenden. Die Firmware startet stattdessen
  neu in die andere Betriebsart.
- **Webserver:** Das SDK hat keinen, nur Header ohne Code. Die Firmware bringt einen kleinen eigenen auf
  Port 80 mit. Bei lwIP in diesem SDK gibt es drei Fallstricke:
  - Empfangs- und Sende-Timeouts sind eine Zahl in Millisekunden, kein `struct timeval`.
  - Socket 0 ist gültig, `close()` darauf tut nichts. Deshalb immer `closesocket()`.
  - Schließen mit ungelesenen Daten schickt einen Reset. Die Anfrage wird deshalb ganz gelesen.
- **DNS im Einrichtungs-WLAN:** Der DNS-Server des SDK lehnt jede Anfrage ab. Mit unserem Patch beantwortet
  er im Einrichtungs-WLAN jede Anfrage mit `192.168.4.1`, und der Webserver leitet alles auf die
  Einrichtungsseite um. Ein Handy meldet dann von selbst „Im WLAN anmelden“ und öffnet die Seite.

**Ablauf:**

| Situation | Was die Kamera tut |
|---|---|
| Kein Heimnetz gespeichert | eigenes offenes WLAN `EarWaxoscope_…`, Seite unter `http://192.168.4.1/` |
| Heimnetz gespeichert | verbindet sich (WPA2 oder offen), holt die IP per DHCP, meldet sich beim Router als `earwaxoscope` |
| Heimnetz 90 s nach dem Einschalten nicht erreicht oder Passwort dreimal abgelehnt | Neustart ins Einrichtungs-WLAN, für einen Start |
| Danach 5 min kein Gerät im Einrichtungs-WLAN | Suche nach dem Heimnetz jede Minute; Neustart und neuer Versuch erst, wenn es in Reichweite ist (ein verstecktes Netz: nach einer weiteren Stunde) |
| Wieder nicht erreicht | Die Wartezeit verdoppelt sich jedes Mal, bis 80 min. Eine IP vom Heimnetz setzt den Zähler zurück |
| Verbindung reißt im Betrieb ab | kein Ausweichen, das WLAN verbindet sich selbst wieder |

Ohne die Suche vor dem Rückweg würde eine Kamera am Ladekabel, deren Heimnetz weg ist, alle paar Minuten neu
starten und dabei jedes Mal zwei Flash-Sektoren löschen, auf Dauer ein Verschleißproblem.

**Die Seite** hat vier Bereiche:
- **Status:** Akku, Ladekabel, Taste, Chiptemperatur, Lagesensor, Drehung, WLAN, Signal, IP, Laufzeit und
  freier Speicher, alle 2 s neu.
- **Bild:** Spiegeln, Kippen, 180°-Automatik, Oben-Achse und LED-Ring. Jede Änderung wirkt sofort und wird
  gespeichert.
- **WLAN:** Netzwerke suchen, Name und Passwort eingeben, speichern und verbinden.
- **System:** Neustart, Einrichtungs-WLAN starten, WLAN-Daten löschen.

Die Bildeinstellungen sind damit aus Etappe 4 vorgezogen. Ohne sie käme das Bild im Heimnetz falsch herum
an. Das HTML liegt als eigene Datei in `src/firmware/web/index.html`. `tools/fw` macht daraus beim Bauen einen
C-String.

**Nichts Geheimes im Log:** Das WLAN-Passwort und der daraus abgeleitete Schlüssel erscheinen nie im Log.
Zwei Bibliotheken geben aber selbst Schlüssel aus:
- `liblmac` gibt ab Debug-Stufe 3 bei jeder Verbindung die Sitzungsschlüssel aus. Wie bei OpenBeken setzt
  die Firmware die Stufe gleich nach dem Start der Bibliothek auf 2.
- `libwifi` gibt bei jeder WPA2-Verbindung den Gruppenschlüssel des Heimnetzes aus (`RSN: received GTK in
  pairwise handshake`, Abschnitt 28). Sie nutzt dafür `dump_key()` aus dem SDK-Quelltext. Unser Patch lässt
  davon nur die Überschrift und die Länge stehen: `<16 bytes hidden>`.

Das ist jetzt wichtiger als bei OpenBeken, denn das Log geht ohne Anmeldung über WLAN raus (Port 9000).

**Löschen heißt löschen:** Das SDK speichert abwechselnd in zwei Sektoren und markiert den älteren nur als
ungültig, ohne ihn zu löschen. „WLAN-Daten löschen“ und ein neues Heimnetz entfernen das Passwort deshalb aus
allen Feldern und speichern zweimal hintereinander. So sind beide Sektoren neu geschrieben, ohne das alte
Passwort.

**Andere Webseiten dürfen nichts ändern:** Eine Anmeldung gibt es nicht, wie bei der Original-Firmware und
OpenBeken. Damit aber keine fremde Webseite im Heimnetz per Formular das WLAN umstellt, prüft der Webserver
zwei Kopfzeilen:
- `Origin` bei jedem POST: Kommt die Anfrage von einer anderen Seite, antwortet er mit 403.
- `Host` im Heimnetz: Er nimmt nur die IP, `earwaxoscope` und `earwaxoscope.` mit einer üblichen lokalen
  Domain an (`fritz.box`, `lan`, `home.arpa` …). Das verhindert DNS-Rebinding, also eine fremde Domain, die
  plötzlich auf die IP der Kamera zeigt.

**Prüfung vor dem Flashen:** Bevor `efw-2` auf die Kamera durfte, haben vier Prüfer mit je eigenem
Schwerpunkt den Code gelesen:
- WLAN und Speichern
- Webserver
- System
- Webseite und DNS

Zu jedem Befund hat ein Gegenprüfer im SDK-Quelltext und im Disassembly nachgesehen. 16 von 24 Befunden waren
echt. Danach hat eine zweite Runde die Korrekturen selbst geprüft. Die wichtigsten Funde:
- **DHCP alle Sekunde neu gestartet:** Die IP vor dem DHCP auf 0.0.0.0 zu setzen, weckte eine schlafende
  Prüfung im SDK-Beispiel. Sie startete den DHCP-Austausch jede Sekunde neu. Bei einem langsamen Router wäre
  nie eine IP gekommen, und die Kamera wäre nach 90 s grundlos ins Einrichtungs-WLAN gewechselt.
- **Passwort blieb im Flash:** Beim Löschen blieb das Passwort in den SDK-Feldern und im zweiten Sektor stehen.
- **Gruppenschlüssel im Log** (siehe oben).
- **Fremde Webseiten:** Sie konnten per Formular Einstellungen ändern.
- **Neustart-Schleife:** Ohne erreichbares Heimnetz startete die Kamera endlos neu und löschte dabei
  Flash-Sektoren.
- **Kleineres:** Netzwerknamen, die kein UTF-8 sind, gingen kaputt. Ältere Handy-Browser zeigten die
  Statusliste nicht an.

Die Seite selbst lief vorab im Browser gegen einen kleinen Python-Nachbau der Kamera-Schnittstelle:
Statuswerte, Bildeinstellungen, Netzwerksuche, Auswahl und Speichern.

**Rückweg zu OpenBeken:** Er bleibt offen. Die eigene Firmware schreibt nur in die SDK-Konfiguration bei
`0xFE000`. Die liest OpenBeken nicht, und seine Einstellungen bei `0x0EF000` bleiben unberührt.

**Test von `efw-2`:**

```bash
tools/txw write build/firmware/efw-2/EarWaxoscope_efw-2.bin --no-chip-erase --yes
tools/caplog
```

1. Einschalten (Taste halten, bis die LEDs blinken). Im UART-Log erscheinen `power hold set`, die
   Versionszeile, `no EarCam settings in flash` und `Wi-Fi: setup mode`, später `BF20A6 answers`,
   `MiraMEMS DA2xx ready`, `web server listening on port 80` und alle 10 s die Statuszeile.
2. Taste loslassen: Die Kamera bleibt an. Taste 3 s halten: `power off (button held)`, sie geht aus.
3. Handy oder PC mit `EarWaxoscope_…` verbinden. Das Handy sollte „Im WLAN anmelden“ anbieten, sonst
   `http://192.168.4.1/` öffnen.
4. Auf der Seite „Netzwerke suchen“, das Heimnetz antippen, Passwort eingeben, „Speichern und verbinden“.
5. Die Kamera startet neu und verbindet sich. Im Log steht die IP, unter der Seite, Bild und Log erreichbar
   sind.

**Flashen mit Unterbrechung:** Beim ersten Versuch brach `tools/txw write` bei Block 48 von 119 ab
(`wblkf mismatch`): Der Kamerachip antwortete nicht mehr, vermutlich hatte er kurz keinen Strom. Bis dahin
waren 47 Blöcke geschrieben und einzeln geprüft. Fortgesetzt wurde mit Ladekabel und gedrückter Taste, ab
dem ersten fehlenden Block und ohne neues Löschen:

```bash
tools/txw write build/firmware/efw-2/EarWaxoscope_efw-2.bin --skip-erase --start 0x2f000 --precheck --yes
```

`--precheck` stellt vor jedem Block sicher, dass er wirklich leer ist. Zur Orientierung: `block 47/119
0x02e000 ok` erscheint erst, wenn der Block geschrieben und geprüft ist. Weiter geht es also mit dem Block
danach. `HID=0x00000000` beim Start heißt, die Kamera hat keinen Strom: erst die Taste drücken, dann den
Befehl starten.

**Erster Start von `efw-2`** (gekürzt, Netzwerkname und Adressen unkenntlich gemacht):

```
[    0.001] I board  power hold set: PA3=1 PA2=1, LED ring PC4=1 PC5=1 (read back), button PA13=1, cable PA14=0
[    0.654] I cfg    no EarCam settings in flash (magic 0x00000000, version 0): defaults, no home network
[    0.655] I cfg    Wi-Fi: setup mode (no home network stored), own open Wi-Fi "EarWaxoscope_xxxxxx" at 192.168.4.1
[    0.672] I board  battery at power-on 3997 mV (raw 3032), on battery; minimum without cable 3400 mV
[    2.513] I cam    BF20A6 answers (id 0x20a6), register 0x4a = 0x00; RTSP stream rtsp://<ip>:7070/webcam
[    2.534] I gsens  MiraMEMS DA2xx ready, init table written (10 entries)
[    2.520] I http   web server listening on port 80 (page 11137 bytes)
[    5.933] I wifi   scan done (event): 7 access points, 2 networks
[   10.695] I status battery 3948 mV (raw 2995) battery | button 0 | ring 1 | g-sensor ok x 42 y 2029 z 430 turn 78 deg | chip 40 C | heap 41460 free | wifi setup ch 2, 0 device(s) ip 192.168.4.1 | up 0:00:10
[   47.285] I wifi   device joined the setup Wi-Fi (AID 1), now 1
[   47.510] I wifi   setup Wi-Fi: gave 192.168.4.100 to a device
[   47.586] D http   192.168.4.100 GET /generate_204 -> sent, 9 ms
[   49.761] D http   192.168.4.100 GET / -> sent, 29 ms
```

Das Handy fragt nach dem Verbinden seine Prüfadresse `/generate_204` ab, bekommt die Umleitung und öffnet
die Einrichtungsseite von selbst. Nach dem Speichern des Heimnetzes:

```
[    0.008] I cfg    Wi-Fi: home network "<Heimnetz>" (WPA2-PSK), DHCP, access point cached from last time
[    0.343] I wifi   connecting to "<Heimnetz>" ...
[    1.038] W wifi   connect failed, status code 16
[    2.718] I wifi   connected to "<Heimnetz>", access point <MAC>, channel 1
RSN: received GTK in pairwise handshake: <18 bytes hidden>
[    4.745] I wifi   home network up 4745 ms after power-on
[    4.746] I wifi   IP <IP> (mask 255.255.255.0, gateway <GW>), host name "earwaxoscope": picture rtsp://<IP>:7070/webcam, web page http://<IP>/, log nc <IP> 9000
[   36.826] W wifi   "<Heimnetz>" not found (out of range, switched off, or 5 GHz only?)
[   37.447] I wifi   connected to "<Heimnetz>", access point <MAC>, channel 11
[  187.835] I cfg    picture: mirror 0, flip 0, auto turn 1, up axis 0, LED ring 0 (saved in 2 s)
[  191.102] I cfg    settings saved (picture settings), 5 ms
```

- **Ergebnis:** 4,7 s nach dem Einschalten ist die Kamera im Heimnetz, mit derselben IP wie unter OpenBeken
  (der Router vergibt sie fest nach MAC-Adresse). Die OBS-Szene funktioniert deshalb unverändert, VLC zeigt das
  Bild.
- **Roaming:** Nach 37 s wechselt die Kamera im Mesh-WLAN den Zugangspunkt (Kanal 1 auf 11) und ist nach 0,6 s
  wieder verbunden. Die Meldung „not found“ meint hier nur, dass der erste Zugangspunkt nicht mehr zu hören war.
- **Gruppenschlüssel:** Die Schlüsselzeile von `libwifi` zeigt nur noch die Länge.
- **Seite:** Suche und LED-Ring funktionieren, die Bildeinstellung wird 2 s nach der letzten Änderung in 5 ms
  gespeichert.
- **Speicher:** Beim Streamen bleiben 43 KB frei.
- **WLAN:** Der Empfang ist schwach (−70 bis −82 dBm, viele Wiederholungen beim Senden). Das ist der bekannte
  offene Punkt.

**`efw-3`: Knöpfe, die manchmal nicht reagieren.** „Netzwerke suchen“ meldete einmal „Suche gerade nicht
möglich“. Im Log der Kamera fehlte die Anfrage ganz. Die Ursache liegt beim Zusammenspiel mit dem Browser:
- Browser öffnen vorsorglich eine leere Verbindung, um die nächste Anfrage schneller loszuschicken.
- Der Webserver von `efw-2` bediente nur eine Verbindung gleichzeitig und schloss eine leere nach 2 s.
- Schickt der Browser genau dann einen POST über diese Verbindung, scheitert er.
- Einen GET wiederholen Browser in so einem Fall selbst, einen POST nicht. Deshalb trifft es nur die Knöpfe,
  nie die Statusabfrage.

`efw-3` behebt das an zwei Stellen:
- **Webserver:** Er hält bis zu drei Verbindungen offen (`select()`). Leere Verbindungen bleiben 15 s stehen,
  länger als Chrome sie aufhebt (10 s). Bedient wird die Verbindung, deren Anfrage zuerst vollständig da ist.
- **Seite:** Sie wiederholt einen gescheiterten POST einmal, mit dem aktuellen Stand der Schalter. Mehrere
  Einstellungsänderungen schickt sie nacheinander, nie gleichzeitig.

Neu ist außerdem ein Schalter „WLAN-Statistik der Funk-Bibliothek im Log“: Debug-Stufe 2 oder 0 für
`liblmac`, wird gespeichert und ist standardmäßig an. Auch `efw-3` wurde vor dem Flashen geprüft, zwei
Prüfer mit je einem Gegenprüfer. Die vier echten Funde sind behoben. Darunter: Das 5-s-Zeitlimit für eine
angefangene Anfrage zählte ab dem Öffnen der Verbindung statt ab dem ersten Byte. Und die Seite meldete
„startet neu“, obwohl die Anfrage die Kamera nie erreicht hatte.

**Noch offen aus diesem Test:**
- `liblmac` gibt alle 5 s einen Statistikblock aus: Temperatur, Signal, Durchsatz, Wiederholungen, 15 Zeilen.
  Das passiert immer, wenn ihre Debug-Stufe nicht 0 ist. Unter OpenBeken war es genauso. Ab `efw-3` lässt er
  sich auf der Webseite abschalten.
- Beim allerersten Start steht `settings saved (boot, old password removed)`. Gemeint ist aber nur das
  SDK-Standardpasswort `12345678`.

### Etappe 4: Webseite mit Reitern und Ribbon (`efw-4`)

Die Seite bekommt ein Aussehen, wie man es von Desktop-Programmen kennt: Reiter oben, darunter ein Ribbon
mit den Aktionen.

- **Aufbau:** Oben die dunkle Leiste mit den Reitern, rechts Akku und WLAN. Der gewählte Reiter und sein Ribbon
  sind eine helle Fläche, darunter liegt die Seite tiefer, mit Karten darauf. Jede Karte hat einen Kopf mit
  Symbol in Teal und eine Linie darunter.
- **Regeln:** Aktionen stehen nur im Ribbon, nicht noch einmal auf der Seite. Ein Zustand erscheint als Wort
  plus Farbe. Es gilt Satzschreibung, hell und dunkel folgen dem System.
- **Ribbon:** zweifarbige Symbole (Linien und Flächen in drei Grautönen, genau ein Teil in der
  Gruppenfarbe), die Maße der kompakten Fassung (Knopf 54 px, Gruppenname 18 px) und die
  Gruppenfarben:
  - Teal: Ansehen
  - Bernstein: Ändern
  - Grün: Starten
  - Violett: Verbindungen
  - Rot: Gefährliches

  Die Symbole für die Aktionen der Kamera (Spiegeln, Kippen, Foto, Farbbalken …) sind im selben Stil
  gezeichnet.
- **Größe:** Die Seite hat 71,5 KB. `tools/fw` packt sie mit gzip auf 23,6 KB, die Browser entpacken sie
  selbst.

| Reiter | Ribbon | Inhalt |
|---|---|---|
| Bild | Foto, Vorschau, Vollbild; Spiegeln, Kippen, Automatik, So ist oben; Farbbalken, Standard; LED-Ring | Vorschaubild (1, 2 oder 5 s), Lage als Wasserwaage, Bildregler, Stream mit Zuschauern, Bildrate, Datenrate |
| Gerät | Selbst aus; Neustart, Ausschalten | Akku in Prozent mit Restlaufzeit und Spannungsverlauf, System (Chiptemperatur, Speicher mit Tiefstwert, letzter Neustartgrund), Lagesensor roh |
| WLAN | Suchen; Einrichtung, Vergessen (bis `efw-4` auch Sendeleistung) | Verbindung mit Signalverlauf, Heimnetz ändern |
| Log | Anhalten, Leeren, Speichern; WLAN-Statistik | das Log der Kamera live, Fehler rot, Warnungen orange |
| Info | – | alle Adressen zum Kopieren (RTSP, Foto, Seite, `nc` für das Log), OBS-, VLC- und ffplay-Hilfe, die HTTP-Schnittstelle mit allen Aufrufen (16 ab `efw-5`) und je einem `curl`-Beispiel |

Die Seite lief vorab im Browser gegen einen Python-Nachbau der Kamera, hell und dunkel, auch auf Handybreite.
Der Nachbau antwortet absichtlich so langsam wie die echte Kamera und kann so tun, als würde jemand die Taste
drücken, das Ladekabel einstecken oder neu starten. Mit ihm ließen sich die Fehler aus der Prüfung (unten)
nachstellen und die Korrekturen testen.

**Das Foto, ohne Kopie.** Die Recherche im SDK hat gezeigt, wie der JPEG-Encoder arbeitet:
- **Encoder:** Er läuft nur, solange jemand den Bildstrom „jpeg“ hält, normalerweise RTSP.
- **Puffer:** Jedes Bild ist ein vollständiges JPEG. Es liegt in Stücken zu 1308 Byte in einem Vorrat von 40
  Puffern, und alle Abnehmer teilen sich dieselben Puffer.
- **Gefahr für RTSP:** Hält jemand Bilder fest, gehen Encoder und RTSP die freien Plätze aus. RTSP beendet nach
  etwa 1 s ohne Bild alle Sitzungen.

`/snap.jpg` holt deshalb genau ein Bild:
- Es sendet das Bild Stück für Stück und gibt jedes Stück sofort zurück, sobald lwIP es kopiert hat.
- Danach hält es nichts mehr.
- Ohne RTSP-Zuschauer startet es den Encoder selbst und lässt ihn 6 s nachlaufen. So startet eine Vorschau alle
  1 bis 5 s ihn nicht jedes Mal neu.
- Sobald RTSP dazukommt, gibt es ihn ab.

**Zuschauer, Bildrate, Datenrate.** Kleine Haken im RTSP-Server (`spook`) füllen eine Tabelle. Sie loggen
nichts, ihre Tasks haben nur 1 bis 2 KB Stack. Ein Zuschauer zählt, solange er abspielt und nicht abmeldet.
Schickt er RTCP-Berichte wie VLC und ffmpeg, muss der letzte jünger als 30 s sein. Dabei sind drei Fehler im
SDK aufgefallen und jetzt behoben:
- **Verschwundene Zuschauer:** Ein Zuschauer, der ohne Abmelden verschwindet (WLAN aus, Handy schläft), galt erst
  nach 2 h 11 min als weg, wegen des TCP-Keepalive von lwIP. Jetzt nach etwa 1 min (30 s Ruhe plus 3 Proben im
  Abstand von 10 s).
- **RTP über TCP:** Ein Wunsch nach RTP über TCP startete erst Encoder und Sendetask und wurde dann abgelehnt.
  Danach hielt beides nichts mehr an. Jetzt wird schon vorher abgelehnt.
- **Sende-Schalter:** Ein Sende-Schalter je Zuschauer wurde nie gesetzt. Dadurch ging das erste Bild eines
  Zuschauers manchmal verloren.

**Neustartgrund.** Das SDK legt ihn beim Booten in `sri` ab (`chip/txw81x/pmu.h`, gefüllt in `SystemInit`).
Die Firmware liest ihn als Erstes aus und zeigt ihn an: Einschalten, Neustart per Software, Watchdog,
Unterspannung, Überstrom, Reset-Pin. Das klärt eine frühere Fehldeutung: Die Überschrift `------- lvd fault
-----------` im Boot-Log erscheint bei jedem Start, weil ihr Bit 31 immer gesetzt ist. Eine echte Unterspannung
fügt eigene Zeilen wie `[lvd]` dazu.

**Bildregler.** Die Register stammen aus dem Datenblatt des BF20A6:

| Regler | Register | Werte |
|---|---|---|
| Helligkeit | `0x6f` (Bit 6 Vorzeichen, Bits 5–0 Betrag) | −63 … +63, Tabelle +8 |
| Kontrast | `0xd6` (Y-Faktor, 0x80 ≈ neutral) | Tabelle 0x8c |
| Sättigung | `0xb1`–`0xb4` (Farbfaktoren) | 0 … 120 % der Tabelle, 0 = grau |
| Schärfe | `0x78` (Kantenverstärkung) | Tabelle 0x01 |
| Belichtung | `0x24` (Zielhelligkeit der Automatik) | Tabelle 0x5c |
| Farbbalken | `0xb6` | 0x01 senkrechte Balken |

Über 122 % würde der größte Farbfaktor (`0xd0`) bei 255 anschlagen, die anderen noch nicht, und die Farben
kippen. Deshalb endet der Regler bei 120 %.

Die Werte werden 2 s nach der letzten Änderung gespeichert und nach jedem Start gesetzt. Direkt nach dem
Start verwirft der Sensor die ersten Schreibzugriffe, wie schon bei `0x4a` (Abschnitt 30, `efw-3`). Deshalb liest
die Firmware jedes Register zurück und versucht es 10 s lang alle 200 ms noch einmal. Daneben zeigt die
Seite, was die Automatik misst: die mittlere Helligkeit (`0x88`) und die Belichtungszeit (`0x8c`/`0x8d`).
Weißabgleich und manuelle Verstärkung sind im Datenblatt beschrieben, aber noch nicht auf der Seite.

**Weitere Neuerungen:**
- **Sendeleistung** (in `efw-5` wieder entfernt, siehe unten): „hoch“ setzt Stufe 10 der Funk-Bibliothek. Das
  ist mehr Strom für den Sender, die Wirkung ist noch nicht gemessen, deshalb gilt es als Test. Im Akkubetrieb unter 3,6 V schaltet die Firmware
  selbst auf normal zurück und erst ab 3,7 V oder am Ladekabel wieder hoch. Ohne diesen Abstand würde sie bei
  etwa 3,6 V ständig hin und her schalten, weil die Messung während des Sendens schwankt.
- **Selbst aus:** Im Akkubetrieb schaltet die Kamera nach 5 bis 60 min aus, wenn niemand zuschaut. Als Zuschauen
  zählen RTSP, die Seite im Vordergrund und Klicks. Eine Seite in einem Hintergrund-Tab zählt nicht.
  „Ausschalten“ am Ladekabel meldet nur, dass die Kamera dort an bleibt.
- **Taste:** Kurz drücken schaltet den LED-Ring, 3 s halten schaltet aus.
- **Log im Browser:** Der Reiter liest den Ringpuffer des WLAN-Logs über `/api/log?from=N`. Eine Kennung je Start
  (`X-Log-Boot`) zeigt ihm einen Neustart an. Dann setzt er eine Trennlinie und liest das neue Log von vorn.

**Prüfung.** Vier Prüfer haben Vorschaubild, RTSP-Haken, Firmware und Seite getrennt durchgesehen, vier weitere
jeden Befund gegengeprüft. Keiner der Befunde war ein Absturz, ein Hänger oder eine Sicherheitslücke. Behoben
ist:
- **Vorschaubild beim Zuschauer-Ende:** Verlässt der letzte RTSP-Zuschauer den Stream, gab das SDK alle Stücke
  des aktuellen Bildes einmal zu oft frei, auch die, die `/snap.jpg` gerade sendet. Das Vorschaubild kam dann
  leer oder unten zerstört an. Die überflüssige Freigabe ist entfernt; das Bild wird ohnehin vollständig
  freigegeben, sobald es keiner mehr hält.
- **Verwaister Encoder:** Ein SETUP, das nach dem Start des Encoders scheiterte, ließ ihn ohne Zuschauer
  weiterlaufen und leerte so den Akku. Das betraf nicht nur RTP über TCP, sondern auch eine Anfrage nach der
  zweiten Spur (`track1`, Ton gibt es nicht) oder einen Transport ohne `client_port`. Jetzt wird früher geprüft,
  und der Sendetask beendet sich selbst, wenn keine Sitzung mehr da ist.
- **Bildregler nach dem Start:** Der Sensor verwarf die ersten Schreibzugriffe, die gespeicherten Werte kamen so
  nach einem Neustart nicht an, während die Seite sie anzeigte (oben).
- **Seite:**
  - Einstellungen schickt sie nur noch mit den geänderten Werten. Vorher konnte ein Klick einen Regler zurücksetzen,
    der gerade erst verstellt war, oder den LED-Ring, der kurz vorher mit der Taste geschaltet wurde.
  - Das Neuzeichnen alle 2 s beendete das Vollbild, leerte das WLAN-Formular und ließ eine gewählte Liste im
    Ribbon die Seite anhalten. Jetzt zeichnet die Seite nicht neu, solange etwas gedrückt, gezogen oder getippt
    wird oder das Vollbild offen ist. Meldungen tauscht sie an Ort und Stelle.
  - Im Einrichtungs-WLAN öffnet sie gleich den Reiter WLAN, auf dem Handy waren die Reiternamen versteckt.
  - Die Warnung „noch nicht im Flash gespeichert“ aus `efw-3` ist wieder da.
  - Kleinere Fehler: `curl`-Beispiele in zsh, das leere Dialogfenster in alten Browsern, Kopieren ohne Rückmeldung.
- **Selbst aus:** Die Warnung eine Minute vorher kam nur beim ersten Mal.

Eine zweite Runde mit drei Prüfern und drei Gegenprüfern hat die Korrekturen bestätigt und noch gefunden:
- **Absturz über `/file`:** Ein einziges `DESCRIBE rtsp://<IP>:7070/file` brachte die Kamera zum Absturz. Der
  RTSP-Server des SDK hat dort eine zweite Quelle für Videos von der SD-Karte, die ohne Prüfung einen
  NULL-Zeiger weiterreicht und dann den ganzen Speicher mit Nullen überschreibt. Das Otoskop hat keine SD-Karte,
  die Quelle ist jetzt ganz abgeschaltet. Sie nahm außerdem während der Wiedergabe den Live-Zuschauern Bildteile
  weg.
- **Encoder nach schnellem Neuverbinden:** Kommt ein SETUP, solange der Bildstrom des letzten Zuschauers noch
  aufgeräumt wird, ließ das SDK den Encoder ohne Task laufen. Jetzt räumt es den halben Start wieder ab und
  antwortet mit 404, der Player versucht es dann erneut.
- **Akkumessung:** Eine fehlgeschlagene Messung (0 mV) zählte als leerer Akku und hätte die Kamera beim Einschalten
  sofort wieder ausgeschaltet. Jetzt zählt sie gar nicht.
- **Seite:** Die Warnung „noch nicht gespeichert“ erschien auch, wenn man nur schnell mehrere Regler verstellte.
  Jetzt meldet die Firmware selbst, wenn das Speichern wirklich fehlgeschlagen ist. Übernimmt der Sensor einen
  Regler auch nach 10 s nicht, sagt die Seite das; das Log nennt das Register.

Bekannt und nicht behoben, weil schon im SDK so und sehr selten: Meldet sich ein zweiter Zuschauer genau in dem
Moment an, in dem der Sendetask nach dem letzten Zuschauer endet, bekommt er kein Bild und muss neu verbinden.

Das Image hat jetzt 500 KB von 640 KB (ohne die SD-Karten-Quelle).

### Erster Test von `efw-4` und `efw-5`: hohe Sendeleistung legt das WLAN lahm

`efw-4` startete normal: Heimnetz, Seite, Vorschaubild, Bildlage und Bildregler liefen. Dann wurde im Reiter WLAN
„Leistung hoch (Test)“ gewählt, und die Kamera verlor das Netz. Das Log zeigt den Ablauf:

```text
[   57.776] I cfg    Wi-Fi transmit level 10 (high current, test)
[   57.786] I wifi   transmit level 10 (high current)
[   65.900] W wifi   disconnected, reason 34
[  122.193] W wifi   disconnected, reason 34
[  123.592] W wifi   connect failed, status code 16
    pwr idx: 10
    tx: txq:0, ps:0, tx_stat_q:0,
        tx dma:155, total tx:0, retry:0, tx lost:0, tx err:0 tx_dly= 0:0
```

- **Grund 34:** Der Router trennt, weil zu viele Pakete der Kamera nicht ankommen.
- **Danach:** Die Kamera schickt Anmeldungen an jeden Zugangspunkt, keiner antwortet. Im Statistikblock gehen
  Pakete in die Sende-DMA (`tx dma`), gesendet wird keins (`total tx: 0`).
- **Vorher:** Bis 57 s lief die Verbindung mit −65 bis −80 dBm normal (`pwr idx: 0`).

Die Bestätigung kam von selbst: Das Log lief weiter, bis der Akku unter 3,6 V fiel und die Firmware wie
vorgesehen auf die normale Stufe zurückschaltete. Eine halbe Sekunde später war die Kamera wieder verbunden:

```text
[  981.355] W wifi   battery 3541 mV: back to the normal transmit level (high again from 3700 mV or on the cable)
[  981.358] I wifi   transmit level 0 (normal)
[  981.834] I wifi   connected to "…", access point …, channel 1
```

Stufe 10 legt auf dieser Platine also den Sender lahm, statt ihn zu verstärken. Schlimmer: Die Einstellung war
gespeichert, die Kamera hätte nach jedem Neustart dasselbe getan. Weil das Flashen über die Debug-Pads läuft,
nicht über WLAN, ließ sich das trotzdem beheben.

`efw-5` entfernt die Sendeleistung ganz: Kein Aufruf von `lmac_set_rf_pwr_level` mehr, keine Auswahl auf der
Seite, kein `/api/radio`. Ein von `efw-4` gespeicherter Wert wird beim Start gelöscht (Log: `transmit level 10
stored by efw-4 removed`).

Außerdem fiel auf: Jede Änderung von Spiegeln oder Kippen meldete erst `writing BF20A6 0x4a … failed`, 200 ms
später klappte es. Der Sensor übernimmt `0x4a` offenbar erst mit dem nächsten Bild. `efw-5` warnt deshalb erst,
wenn auch der zweite Versuch scheitert.

### `efw-6`: Standbild, Kamera-Einstellungen, neue Seite (gebaut, auf der Kamera noch nicht gelaufen)

**Neue Funktionen:**

- **Standbild.** Die Taste einmal kurz drücken hält das Bild an, noch einmal drücken lässt es wieder laufen. Zweimal
  kurz schaltet den LED-Ring, 3 s halten schaltet aus. Auf der Seite macht das die Taste „Standbild“ im Ribbon.
  Auch OBS zeigt dann ein festes Bild.
  - Die Kamera behält dafür ein einziges Bild im JPEG-Puffer (40 Stücke zu 1308 Byte). Für OBS schickt der
    RTSP-Server es fünfmal pro Sekunde, mit aktueller Zeit. Ohne das würde der RTSP-Server nach 1 s ohne Bild alle
    Zuschauer trennen.
  - `/snap.jpg` liefert dasselbe Bild. Während ein Bild gehalten wird, zielt der Encoder auf 12 KB pro Bild, damit
    der Puffer reicht. Nach 10 min ohne Zuschauer endet das Standbild, denn bis dahin läuft der Encoder weiter.
  - Eine Anfrage der Taste, die länger als 2 s wartet, wird verworfen. Dann wäre das Bild zu spät.
- **Fotos mit der Kamera-Taste.** Auf der Seite steht im Ribbon „Taste: Standbild“ oder „Taste: Foto“. Steht sie auf
  „Foto“ und ist eine Seite offen, passiert beim einmaligen Drücken Folgendes:
  1. Die Kamera hält das Bild fest, das sie gerade sieht. Der Stream läuft normal weiter.
  2. Die Seite fragt im Foto-Modus zweimal pro Sekunde nach. Sieht sie, dass ein Foto wartet, holt sie `/snap.jpg`
     und legt das Foto in den Reiter „Fotos“.
  3. Dann meldet sie `POST /api/photo_done`, und die Kamera gibt das Bild frei. Der nächste Druck ist möglich. Holt
     keine Seite das Foto innerhalb von 8 s ab, gibt die Kamera es von selbst frei.
  4. Die blaue LED blinkt einmal, wenn das Foto genommen wurde. Zweimal, wenn nicht (zum Beispiel, weil das vorige noch
     nicht abgeholt ist).
  - Die Fotos liegen im Browser (IndexedDB), nicht in der Kamera. Sie bleiben auch nach dem Neuladen der Seite. Im
    Reiter „Fotos“ kann man einzelne speichern oder löschen, oder alle auf einmal speichern. Die Seite muss offen
    sein, aber das Foto ist genau das Bild vom Moment des Drückens.
  - Ist keine Seite offen, macht die Taste wie bisher ein Standbild.
  - Damit kein Foto verloren geht oder doppelt ankommt, meldet die Seite die Fotonummer zurück, und die Kamera prüft
    sie. Sind mehrere Seiten offen, holt nur die sichtbare das Foto. Im Status steht eine Kennung pro Kamerastart
    (`boot`), weil die Fotonummer nach jedem Start wieder bei 1 beginnt.
  - Anfragen der Seite brechen nach 6 bis 10 s ab. Startet die Kamera mitten in einer Antwort neu, würde die Seite
    sonst minutenlang nicht mehr nachfragen.
  - Ein Bit in den Einstellungen merkt sich den Modus. Es sitzt in `lmac_stats_off`, Bit 1, weil die Struktur keinen
    Platz mehr hat.
- **Kamera-Einstellungen** im Bereich „Kamera“ auf der Seite:
  - Weißabgleich: Auto (Standard, eng um das LED-Licht), Auto weit, fest mit Rot und Blau.
  - Verstärkung: automatisch oder fest. Längste Belichtung: kurz, Standard, lang, sehr lang.
  - Bildgröße pro JPEG: 8 bis 17 KB (Standard 15 KB). Weniger Daten helfen bei schwachem WLAN.
  - Entrauschen und Negativ.
  - Im Ribbon: „Weiß merken“ (Weißabgleich auf einem weißen Blatt messen) und „Fixieren“ (Belichtung und Verstärkung
    anhalten).
- **Seite:** Der Reiter Bild zeigt Bild und Einstellungen nebeneinander, ohne dass man scrollen muss. Bei wenig Platz
  stehen Reiter neben dem Bild. Die Bildgröße lässt sich wählen: klein, mittel, 1:1 (640 × 480) und groß.

**Neu in `efw-6` geprüft und behoben.** Wieder prüften mehrere Prüfer unabhängig voneinander. Nichts davon war ein
Absturz im Normalbetrieb:

- Der RTSP-Server benutzte eine Liste der Zuschauer, die zwei Tasks gleichzeitig änderten. Verband sich jemand neu,
  während ein anderer zuschaute, konnte das zum Absturz führen. Ein alter Fehler im SDK. Jetzt kommen nur noch
  vollständige Sitzungen in die Liste, und sie wird mit gesperrten Unterbrechungen geändert.
- Der Weißabgleich „Auto weit“ und „Weiß merken“ konnte den Blauanteil nicht niedrig genug einstellen. Der Bereich
  ist jetzt weiter.
- „Fixieren“ hielt nur die Belichtung an, nicht die Verstärkung. Das Bild wurde also trotzdem heller oder dunkler.
- Schlug „Weiß merken“ fehl, blieb der Sensor verändert. Jetzt werden die gespeicherten Werte zurückgeschrieben.
- Auf dem Handy sprang die Seite nach fast jedem Tippen nach oben.
- Nach einem Druck auf die Kamera-Taste zeigte die Seite bis zu 5 s lang noch das alte Bild.

Offen, nur auf der Kamera zu klären:
- Ob die Register `0x01` und `0x02` den Weißabgleich wirklich live zeigen (das Datenblatt sagt dazu nichts).
- Ob die Verstärkung bei „Fixieren“ wirklich stehen bleibt.

## 31. Ein neues Gehäuse: CAD und Messblatt

Das Originalgehäuse hat das Öffnen nicht überlebt (Abschnitt 1). Ohne Gehäuse ist die Kamera nicht zu
gebrauchen, also wird ein neues konstruiert und gedruckt. Dieser Abschnitt richtet die Werkzeuge dafür ein.
Maße und Entwurf folgen.

### CAD: SolidCraft über die Kommandozeile

SolidCraft ist ein parametrisches 3D-CAD (Lizenz MIT oder Apache-2.0). Im AppImage steckt neben der
Oberfläche das Programm `solidcraft-cli`. Es führt Befehlsskripte im JSON-Format aus und schreibt ohne Fenster
STL, 3MF, STEP und Vorschaubilder. Das Gehäuse lässt sich damit als Textdatei beschreiben.

- Ein AppImage hängt sich zum Starten per FUSE ein. Wo das nicht erlaubt ist, etwa in einer Sandbox, scheitert
  es mit `fusermount3: mount failed`. Ohne FUSE geht es mit `--appimage-extract`.
- `tools/solidcraft` entpackt das AppImage deshalb einmal nach `.solidcraft/app` (397 MB) und ruft dort
  `usr/bin/solidcraft-cli` auf. Ändern sich Größe oder Datum des AppImage, wird neu entpackt.
- Erwartet wird das AppImage unter `~/Applications/solidcraft-linux-x86_64.appimage`. Ein anderer Ort lässt sich
  mit `SOLIDCRAFT_APPIMAGE=…` vorgeben.
- Einstellungen, Cache und Absturzberichte der Kommandozeile landen über `XDG_DATA_HOME`, `XDG_CACHE_HOME` und
  `XDG_CONFIG_HOME` in `.solidcraft/home`. Die Desktop-App im Benutzerordner bleibt unberührt.
- `setup.sh` ruft den Wrapper mit auf. Fehlt das AppImage, überspringt es den Schritt.
- Stolperstein: Der MCP-Eintrag von SolidCraft zeigte auf den temporären Einhängepunkt des AppImage
  (`/tmp/.mount_…/usr/bin/solidcraft-cli`). Nach einem Update des AppImage gab es den Pfad nicht mehr, der
  Server startete nicht. Für dieses Projekt reicht die Kommandozeile.

**Funktionstest:** ein Klotz mit Loch.

```json
{
  "commands": [
    {"command": "solid.box", "params": {"length": 30, "width": 20, "height": 10, "body_name": "Testklotz"}},
    {"command": "solid.cylinder", "params": {"base": [15, 10, 0], "axis": [0, 0, 1], "radius": 4, "height": 10, "operation": "cut"}}
  ]
}
```

```bash
tools/solidcraft run test.json --out test.stl --out test.3mf --out test.step
tools/solidcraft eval test.json                       # Maße, Volumen, Flächen als JSON
tools/solidcraft snapshot test.json --out test.png --view iso
```

`eval` meldet 5497,35 mm³. Das ist 30 · 20 · 10 − π · 4² · 10, der Kern rechnet also richtig. Alle drei Exporte
und das Vorschaubild wurden geschrieben. Die Befehlsliste (`tools/solidcraft commands`, 1028 Einträge) enthält,
was ein Kunststoffgehäuse braucht: `solid.shell`, `solid.fillet`, `plastic.snap_fit`, `plastic.boss`,
`plastic.lip`. Parameter eines Befehls zeigt `tools/solidcraft commands --id solid.box`.

### Maße nehmen: ein Messblatt zum Ausdrucken

Die Platine hat viele Maße, die das Gehäuse treffen muss: Umriss, Taster, LEDs, Ladebuchse, Akku-Stecker.
Statt alles einzeln mit dem Messschieber abzunehmen: ein Blatt mit Passmarken ausdrucken, die Teile darauflegen,
fotografieren und im Foto messen.

- `tools/messblatt.py pdf` erzeugt `cad/messblatt.pdf` (A4). Darauf ein Messfeld von 160 × 210 mm mit
  Linealen an allen vier Rändern, Kreuze alle 10 mm und neun schwarze Ringe (außen 10 mm, Loch 5 mm) als
  Passmarken: vier in den Ecken, vier an den Kantenmitten und ein neunter oben. Der neunte macht das Muster
  unsymmetrisch, an ihm ist zu erkennen, wo oben ist. Dazu kommt eine Kontrollstrecke von 100 mm. Das Skript
  schreibt das PDF selbst, ohne Bibliothek.
- `tools/messblatt.py foto bild.jpg` sucht die Ringe (dunkle Flecken mit hellem Loch), ordnet sie dem Blatt zu,
  bestimmt jede Ringmitte auf Bruchteile eines Pixels und berechnet daraus die projektive Abbildung zwischen
  Blatt und Foto. Heraus kommt ein entzerrtes Bild mit rotem Millimeterraster, in dem jeder Pixel eine feste
  Strecke ist. Das braucht nur Pillow.
- `--roi x0,y0,x1,y1` vergrößert einen Ausschnitt. `--profil x0,y0,x1,y1` sucht entlang einer Strecke die
  Stellen, an denen die Helligkeit springt, also Kanten, und gibt ihre Lage in Millimetern aus.
- Das Skript nennt für jeden Ring die Abweichung von seiner Soll-Lage. Daran ist zu sehen, ob das Blatt flach
  lag und ob das Objektiv verzeichnet.
- Mit den Kreuzen gleicht es die Verzeichnung des Objektivs aus, und `--hoehe` rechnet heraus, dass höher
  Liegendes größer erscheint. Beides kam erst mit dem ersten echten Foto dazu (siehe unten).

**Was der Test gezeigt hat.** Der erste Entwurf hatte ein volles Millimeterraster. Getestet wurde mit einem
künstlichen Foto: ein Rechteck auf dem Blatt, das Ganze perspektivisch verzerrt, mit Schatten, Unschärfe und
JPEG-Kompression. Die Breite kam 0,2 mm zu groß heraus, weil neben beiden Längskanten zufällig je eine
Rasterlinie lag. Im unscharfen Foto verschmilzt die Linie mit der Kante. Deshalb liegt unter dem Teil jetzt
kein Raster mehr, nur Lineale am Rand und kleine Kreuze.

Ergebnis mit dem jetzigen Blatt, Rechteck mit 12,03 × 95,00 mm:

| Kunstfoto | Breite | Länge | Ringe gefunden |
|---|---|---|---|
| 3000 × 4000 Pixel, schräg aufgenommen | 12,04 | 95,02 | 9 von 9 |
| dasselbe, Blatt steht auf dem Kopf | 12,04 | 95,02 | 9 von 9 |
| auf 1200 × 1600 Pixel verkleinert | 12,05 | 95,00 | 9 von 9 |
| ein Ring verdeckt | 12,04 | 95,02 | 8 von 9 |

Das ist ein Test ohne echtes Objektiv und mit einem Teil ohne Höhe. Das erste echte Foto folgt weiter unten.

**Grenzen:**

- Gemessen wird nur in der Blattebene. Höhen (Platinendicke, Taster, Akku-Stecker, Akku) misst der Messschieber.
- Was über dem Papier liegt, erscheint nach außen versetzt, und zwar um Höhe × Abstand von der Bildmitte ÷
  Kameraabstand. Ein Punkt 3 mm über dem Papier, 50 mm neben der Bildmitte, Kamera 400 mm entfernt: knapp
  0,4 mm. Also das Teil mittig unter die Kamera legen, Abstand halten und heranzoomen.
- Liegt die Platine schief, weil unten ein hohes Bauteil sitzt, erscheint sie verkürzt. Länge und Breite der
  Platine deshalb zusätzlich mit dem Messschieber nehmen, als Kontrolle.
- Drucker drucken nicht immer 1:1. Die Kontrollstrecke und die Striche 0 und 100 am linken Rand nachmessen.
  Eine Abweichung gleicht `--druck` aus, zum Beispiel `--druck 99.6,100.2`.

**So wird fotografiert:**

1. `cad/messblatt.pdf` mit 100 % drucken („Tatsächliche Größe“) und die beiden Kontrollen nachmessen.
2. Blatt flach auf den Tisch, Teile in die Mitte des Messfelds, die Ringe frei lassen.
3. Kamera senkrecht über die Blattmitte, 40 cm oder mehr entfernt, heranzoomen, bis das Blatt das Bild füllt.
   Alle neun Ringe müssen im Bild sein. Kein Blitz.
4. Fotos in voller Auflösung nach `cad/fotos/` legen: Platine von vorn und von hinten, Akku, Kamerakopf
   mit Flexkabel.

### Das erste echte Foto

Platine mit der Rückseite nach oben, der Akku liegt darauf, der Kamerakopf hängt am Flexkabel, der
Programmieradapter ist noch angelötet und verdeckt einen Ring.

![Entzerrtes Foto mit rotem Millimeterraster](bilder/10-messblatt-entzerrt.jpg)

*Bild 10: Das Foto nach dem Entzerren. Das rote Raster ist eingerechnet, die schwarzen Kreuze und Lineale sind
gedruckt. Wo beide übereinanderliegen, stimmt die Entzerrung.*

![Ausschnitt der Platine](bilder/11-messblatt-ausschnitt.jpg)

*Bild 11: Ausschnitt mit 22 Pixeln je Millimeter: Akku-Stecker, Testpads, Flexkabel-Stecker.*

Das Foto hat drei Dinge gezeigt, die das Kunstfoto nicht zeigen konnte. Das Skript wurde jeweils nachgebessert.

- **Ein Bauteil gilt als Ring.** Der Adapter lag auf dem Ring für die Ausrichtung, und das Skript hielt einen
  dunklen Fleck auf ihm für den Ring. Das zog die ganze Entzerrung um bis zu 0,8 mm schief. Jetzt muss ein Ring
  ein helles Loch, einen dunklen Kranz und einen hellen Rand haben. Mit acht echten Ringen passt es.
- **Das Objektiv verzeichnet.** Nach der projektiven Entzerrung lagen die gedruckten Kreuze im Mittel 0,15 mm
  neben ihrem Soll, an manchen Stellen 0,3 mm. Eine projektive Abbildung kennt nur gerade Linien, ein
  Handy-Objektiv aus 29 cm Abstand hält sich nicht daran. Das Skript sucht deshalb alle Kreuze, legt eine glatte
  Fläche fünften Grades durch ihre Abweichungen und entzerrt damit nach. Rest: 0,03 mm im Mittel.
- **Der Drucker setzt die Kreuze nicht genau.** Ganze Zeilen von Kreuzen sitzen gemeinsam etwas zu hoch oder
  zu tief, mit Sprüngen von einer Zeile zur nächsten. Das passt zum Papiervorschub eines Druckers, ein
  Objektiv macht keine Sprünge. Geprüft ist die Vermutung nicht; ein Foto mit gedrehtem Blatt würde es
  zeigen. Dieser Anteil (Zeilen 0,12 mm, Spalten 0,10 mm Spanne) wird mitgeschätzt und abgezogen, damit die
  Korrektur ihm nicht folgt.

Aus der Abbildung und der Brennweite in den EXIF-Daten (23 mm Kleinbild) berechnet das Skript, wo die Kamera
stand: 29 cm über dem Blatt, knapp 2 cm links neben der Platine. Damit lässt sich beziffern, was die Höhe ausmacht:
Je Millimeter über dem Papier erscheint ein Teil 0,34 % größer. `--hoehe 3` rechnet das für eine Ebene 3 mm
über dem Papier heraus.

**Vorläufige Maße** aus diesem Foto, in der Blattebene gemessen. Was über dem Papier liegt, ist in Wahrheit
etwas kleiner:

| Maß | im Foto | Bemerkung |
|---|---|---|
| Platine, Breite am Kamera-Ende | 10,67 mm | bei 3 mm Höhe wären es 10,56 mm |
| Platine, Breite am USB-Ende | etwa 10,4 mm | scheinbar schmaler, die Platine liegt also nicht parallel zum Blatt |
| USB-Buchse vorn bis Platinenende | 90 bis 91 mm | das Platinenende ist links bei 90,0 und rechts etwa 0,7 mm weiter zu sehen |
| USB-Buchse, Breite | 8,2 bis 8,6 mm | Kanten im Foto nicht eindeutig (USB-C hat genormt 8,94 mm); die Buchse sitzt zwischen zwei Platinenarmen und ragt 3,5 bis 4 mm darüber hinaus |
| Akku | etwa 8,7 × 38 mm | liegt auf der Platine, etwa 8 mm über dem Papier, also real rund 2,5 % kleiner |
| Kamerakopf, Ring | 14,4 mm | Durchmesser, real etwa 14,1 mm; Dicke etwa 1,8 mm |
| Kamerakopf, Rohr | 3,1 bis 3,2 mm | an der Spitze 3,6 mm |
| Ring bis Rohrspitze | etwa 40 mm | |
| Flexkabel | 3 bis 4 mm breit | 13 mm frei zwischen Stecker und Kamerakopf |

Unten links hat die Platine eine Ecke von etwa 1 × 4 mm weniger. Ob das eine Aussparung ist oder ein Schaden
vom Öffnen, ist offen.

**Was dieses Foto nicht hergibt:** Die Platine liegt auf ihren Bauteilen und damit schief, der Akku verdeckt
sie zur Hälfte, die Kabel des Adapters laufen über die linke Kante, und rechts wirft alles einen Schatten. Für
Maße auf 0,1 mm braucht es deshalb zwei Dinge:

- Länge und Breite der Platine vom Messschieber. Die Platine ist dann selbst das Maß: Ihre vier Ecken im Foto
  werden auf dieses Rechteck abgebildet, und jede Position auf der Platine stimmt, egal wie hoch oder schief
  sie liegt.
- Ein Foto je Platinenseite, bei dem nichts auf der Platine liegt und nichts über ihre Kanten läuft.

### Gehäusekonzept

Die Vorgaben für den Entwurf:

- Der Ring am Kamerakopf sitzt in einer **Nut** im Gehäuse und hält den Kopf damit fest. Das verlangt zwei
  Halbschalen, die den Ring umschließen.
- Der Griff ist nur an den Seiten rund, **oben und unten flach**. So liegt er besser in der Hand und rollt
  nicht weg.
- **USB hinten**, wie die Buchse auf der Platine sitzt.
- Dazu eine **Buchsenleiste mit 4 Kontakten im Raster 1,27 mm** zum Flashen und für das Log: CLK, TMS, DP und
  GND, die vier Leitungen, die jetzt am Adapter hängen (Abschnitt 11). Damit entfällt das Löten.
- Die beiden Hälften sollen sich **zusammenklicken** lassen, ohne Schrauben.
- Der Deckel bekommt einen **Knopf für den Taster**.

## 32. Gehäuse: der erste Prototyp

Gemessen wird erst am nächsten Tag, der Prototyp entsteht deshalb mit den vorläufigen Maßen aus dem Foto.
Er soll zeigen, ob das Konzept trägt, und er ist so gebaut, dass ein nachgemessenes Maß nur eine Zahl ändert.

![Prototyp, geschlossen](bilder/12-gehaeuse-prototyp.png)

*Bild 12: Der Prototyp: flacher Griff, zum Kopf hin steigt die Oberseite an. 97,4 mm lang, 17 mm breit, der
Griff 12,7 mm hoch, der Kopf 15,7 mm.*

![Prototyp ohne Deckel](bilder/13-gehaeuse-offen.png)

*Bild 13: Die Wanne mit Platine (grün), USB-Buchse und Kamerakopf als Platzhalter. Auf dem Rand steht der
Falz, an vier Stellen als Federsteg mit Rastwulst.*

### Wie er gebaut ist

`cad/gehaeuse.py` erzeugt das Befehlsskript für SolidCraft. Oben in der Datei steht die Tabelle `MASSE`
mit allen 49 Maßen und ihrer Herkunft (Foto, Norm, geschätzt, Entwurf, abgeleitet). Jedes Maß wird ein
Parameter im Design, die Geometrie rechnet mit Ausdrücken wie `ring_d / 2 + spiel`. `tools/cad` macht
daraus in 16 Sekunden das Design, die Druckdateien und die Bilder.

- **Außenform:** ein Rechteck mit runden Längskanten (Radius 4 mm) als Querschnitt, also oben und unten flach.
  Der Kopf muss den Ring mit 14,1 mm aufnehmen und ist deshalb höher als der Griff; dazwischen liegt ein
  Übergang von 8 mm Länge.
- **Teilung:** Die Trennebene geht durch die Mitte des Kamerakopfs, sonst ließe sich der Ring nicht in seine
  Nut legen. Die Bauteilseite der Platine liegt in dieser Ebene, der Akku darunter.
- **Wanne** (untere Hälfte): Akkuwanne, darüber die Tasche für die Platine mit Anschlag vorn und hinten, halbe
  Nut für den Ring, halber Durchbruch für die USB-Buchse und ein Durchbruch für die Buchsenleiste. Ihr Boden
  ist über die ganze Länge eben, darauf steht sie beim Druck.
- **Deckel** (obere Hälfte): Raum für Taster und Bauteile, drei Paar Zapfen, die die Platine am Rand in ihre
  Tasche drücken. Er wird auf der Trennfläche gedruckt, so braucht der hohe Kopf keine Stützen.

![Längsschnitt](bilder/14-gehaeuse-laengsschnitt.png)

*Bild 14: Längsschnitt. Links die USB-Buchse in der Rückwand und darunter der Durchbruch für die Buchsenleiste,
gelb der Akku, grün die Platine, rechts der Ring des Kamerakopfs in seiner Nut.*

### Zusammenklicken

Der erste Ansatz war eine Wulst auf dem Falzsteg, die in eine Rille im Deckel rastet. Nachgerechnet geht das
nicht: Einrasten kann nur, was 0,3 mm nachgibt, und ein Steg von 2 mm Höhe und 1,2 mm Stärke müsste sich dafür
um rund 50 % dehnen. Auch die Wände der Schalen sind dafür zu steif.

Die Lösung ist ein **Federsteg**: Der Falz ist an zwei Stellen je Seite auf 24 mm Länge unterschnitten. Dort
hängt er nur an seinen beiden Enden und trägt in der Mitte die Wulst. Beim Schließen weicht die Mitte nach
innen aus.

- Dehnung im Steg: 12 × Auslenkung × Stärke ÷ Länge² = 12 × 0,3 × 1,2 ÷ 24² = 0,75 %. Das hält PLA aus.
- Kraft je Federsteg rechnerisch rund 3 N, bei vier Stegen also 1,5 bis 2 kg zum Schließen. Das ist
  gerechnet, nicht ausprobiert.
- Der Federsteg liegt beim Druck in der Schichtebene. Ein senkrecht stehender Schnapphaken würde quer zu den
  Schichten gebogen und bräche dort.
- Wie fest es rastet, stellen zwei Parameter ein: `wulst` (0,42 mm, mehr rastet fester) und `feder_l` (24 mm,
  länger rastet weicher).

![Querschnitte](bilder/15-gehaeuse-querschnitte.png)

*Bild 15: Querschnitte. Von links: durch einen Federsteg mit Wulst und Rille, durch ein Paar Niederhalter,
durch die Zone mit den Steckern auf der Platinenrückseite, durch die Ringnut.*

### Geprüft und nicht geprüft

- Platine, Akku, USB-Buchse und Kamerakopf sind als Platzhalter im Design. `inspect.interference` findet keine
  Überschneidung mit den Schalen und keine zwischen Wanne und Deckel.
- Die 3MF-Dateien liegen so, wie gedruckt wird: die Wanne auf ihrem Boden (9,85 mm hoch), der Deckel auf der
  Trennfläche (7,85 mm hoch).
- **Gedruckt ist noch nichts.** Ob die Federstege sauber überbrücken und wie es sich schließt, zeigt erst der
  Druck.

**Was am Prototyp vorläufig ist:**

| Punkt | Annahme | Woher die richtige Zahl kommt |
|---|---|---|
| Platine, Akku, Kamerakopf | Maße aus dem ersten Foto | Messschieber |
| Dicke von Platine und Akku | 1,0 mm und 5,0 mm, geschätzt | Messschieber |
| Höhe der USB-Buchse | mittig in der Platine, geschätzt | Messschieber |
| Buchsenleiste 4 × 1,27 mm | in der Rückwand unter der USB-Buchse | Entscheidung |
| Niederhalter | bei 8, 46 und 87 mm, wo die Bauteilseite hoffentlich frei ist | Foto der Bauteilseite |
| Knopf für den Taster, Fenster für die LEDs | fehlen noch | Foto der Bauteilseite |

**Zum Drucken:** `cad/druck/earcam-wanne.3mf` und `earcam-deckel.3mf`, ohne Stützen. Die unteren Kanten
der Wanne sind rund und berühren das Druckbett tangential, die ersten Schichten können dort unsauber werden.

## 33. Gehäuse: nachgemessen, und der Knopf für den Taster

Am nächsten Tag liegt der Messschieber bereit. Die Werte kommen einzeln. Jeder ändert in `cad/gehaeuse.py`
eine Zeile der Tabelle `MASSE`, danach rechnet `tools/cad` neu und prüft, ob etwas anstößt.

| Maß | aus dem Foto | Messschieber | Unterschied |
|---|---|---|---|
| Kamerakopf, Ring: Durchmesser | 14,1 mm | 14,0 mm | −0,1 mm |
| Kamerakopf, Ring: Dicke | 1,8 mm | 1,2 mm | −0,6 mm |
| Kamerakopf: Durchmesser an der Spitze | 3,6 mm | 4,2 mm | +0,6 mm |
| Platine: Länge ohne USB-Buchse | 86,6 mm | 87,0 mm | +0,4 mm |
| Platine: Länge über alles, mit USB-Buchse | 90,3 mm | 88,6 mm | −1,7 mm |
| Platine: Breite | 10,6 mm | 10,7 mm | +0,1 mm |
| Platine: Dicke | 1,0 mm, geschätzt | 1,0 mm | 0 |
| Akku: Länge | 38 mm | 40 mm | +2 mm |
| Akku: Breite | 8,6 mm | 9,0 mm | +0,4 mm |
| Akku: Dicke | 5,0 mm, geschätzt | 4,5 mm | −0,5 mm |
| USB-Buchse und Akku-Stecker: Höhe auf der Akkuseite | 4,3 mm Platz, geschätzt | je 3,3 mm | |
| Taster: Länge × Breite | unbekannt | 3 × 4 mm, sitzt quer und mittig | |
| Taster: Hinterkante ab Platinenende am Kamerakopf | unbekannt | 15 mm | |
| Taster: Höhe des Körpers | unbekannt | 1,6 mm | |
| Taster: Stößel | unbekannt | Durchmesser 1,7 mm, steht 0,6 mm heraus | |
| Flexkabel zwischen Platine und Kamerakopf, gestreckt | 2,2 mm Abstand im Modell | 2,4 mm | |

Die 4,2 mm an der Spitze sind als Durchmesser der Kamera am Rohrende notiert. Für das Gehäuse spielt das Maß
keine Rolle.

### Was der Vergleich über die Fotomessung sagt

- **Durchmesser und Breiten treffen auf 0,1 mm.** Das gilt für scharfe Kanten, auf die die Kamera senkrecht
  schaut: Ring und Platine.
- **Platinenbreite:** Der Wert direkt aus dem Foto (10,67 mm) war richtig. Die Umrechnung auf 3 mm Höhe über
  dem Papier hat ihn verschlechtert, die Platine lag an dieser Stelle offenbar tiefer als angenommen.
- **Ringdicke:** 0,6 mm daneben. Der Ring steht 7 mm hoch auf dem Blatt und lag nicht genau unter der Kamera.
  Im entzerrten Bild ist deshalb neben seiner Kante auch ein Stück seiner Rückseite zu sehen, und beides
  zusammen sieht aus wie ein dickerer Ring. Für 0,6 mm reichen 2,5° Schrägsicht (14 mm × tan 2,5°). Dicken
  stehender Teile gibt das Foto also nicht her.
- **Akku:** weiche, runde Kanten unter Klebeband, die Kantensuche findet dort keine klare Stelle.
- **Überstand der USB-Buchse:** Im Foto endet die Platine links neben der Buchse mit einer abgeschrägten Ecke,
  3,5 bis 4 mm hinter der Vorderkante der Buchse. Der Messschieber kommt auf 88,6 − 87,0 = 1,6 mm. Die
  Erklärung liefert die Höhe der Buchse: 3,3 mm über der Akkuseite sind die volle Bauhöhe einer USB-C-Buchse
  (genormt 3,26 mm). Sie sitzt also nicht in einem Ausschnitt, wie es im Foto aussah, sondern auf der Platine,
  und die Platine läuft unter ihr weiter. Das Foto zeigt die Akkuseite, dort verdeckt die Buchse dieses Stück.
  Nachgefragt und bestätigt: Die Buchse sitzt auf der Akkuseite.

### Was sich am Gehäuse ändert

![Längsschnitt mit den gemessenen Maßen](bilder/16-gehaeuse-nachgemessen.png)

*Bild 16: Längsschnitt mit den Maßen vom Messschieber. Die USB-Buchse sitzt jetzt unter der Platine, darüber
liegt die Öffnung für die Buchsenleiste. Orange der neue Knopf über dem Taster.*

- **Außenmaße:** 94,9 × 16,9 mm statt 97,4 × 17,0 mm, der Griff 12,6 mm hoch, der Kopf 15,6 mm.
- **Ringnut:** 1,5 mm breit statt 2,1 mm (Ringdicke plus 0,3 mm Luft).
- **USB-Buchse:** Sie sitzt auf der Akkuseite, ihr Durchbruch liegt deshalb ganz in der Wanne. Sie steht
  1,6 mm über die Platine hinaus, und die Rückwand ist 1,6 mm stark: Die Platine liegt innen an der Rückwand
  an, die Buchse endet außen bündig. Das ist Zufall, passt aber.
- **Flexkabel:** Zwischen Platine und Kamerakopf liegen gestreckt 2,4 mm Flexkabel. Es soll einen Hauch
  gestaucht sein und nie auf Zug kommen. Im Gehäuse sitzt der Kamerakopf deshalb 2,0 mm vor der Platine. Die
  0,4 mm Unterschied (`flex_stauchung`) sind mehr als das Spiel, das Platine (0,2 mm nach hinten) und Ring
  (0,15 mm nach vorn) zusammen haben: Auch im ungünstigsten Fall bleibt der Abstand unter 2,4 mm. Der Wert
  hängt an der Länge des Stücks hinter dem Ring (1,3 mm), und die stammt noch aus dem Foto.
- **Akku:** Die Wanne ist jetzt 9,8 mm breit. Neben dem Akku liegt die Platine je Seite noch auf 0,65 mm auf
  (vorher 0,8 mm), unter dem Akku bleiben 0,75 mm Luft.
- **Tabelle `MASSE`:** Die Platinenlänge ist ein eigenes Maß (`platine_l`), der Abstand von der Buchse bis zum
  Platinenende wird daraus berechnet. Mit Taster, Knopf und Flexkabel sind es jetzt 68 Parameter.
- **`tools/cad`:** Die Querschnitte durch Knopf und Ring wandern mit, wenn sich die Länge ändert, und
  alle vier Schnitte stehen im selben Maßstab nebeneinander. Vorher hat ein verstreutes Pixel des Renderers
  einzelne Schnitte kleiner gemacht.

### Der Knopf für den Taster

![Gehäuse mit Knopf](bilder/17-gehaeuse-knopf.png)

*Bild 17: Der Knopf sitzt 13,5 mm hinter dem Platinenende, kurz vor dem Anstieg zum Kopf.*

Der Taster ist 1,6 mm hoch, sein Stößel steht 0,6 mm heraus, die Oberkante liegt also 2,2 mm über der
Platine. Der Deckel beginnt innen bei 3,2 mm. In den Millimeter dazwischen passt ein loser Knopf:

- **Form:** ein Zylinder von 5 mm Durchmesser, der durch ein Loch im Deckel schaut und 0,4 mm übersteht.
  Unten hat er einen Kragen von 7,4 mm Durchmesser und 0,65 mm Stärke. Der Kragen hält ihn im Deckel.
- **Luft:** 0,1 mm zwischen Knopf und Stößel, damit der Taster nicht dauernd gedrückt ist, 0,4 mm zwischen
  Kragen und Deckel, 0,25 mm ringsum im Loch. Der Knopf hat damit einen halben Millimeter Spiel nach oben.
- **Druck:** auf dem Kragen stehend, 7,4 × 7,4 × 3,05 mm, eine eigene Datei `earcam-knopf.3mf`.
- **Einbau:** Knopf von innen in den Deckel legen, dann den Deckel aufsetzen.
- Wäre der Taster höher, als der Platz hergibt, bekäme der Deckel dort von innen eine Vertiefung. Das
  rechnet `gehaeuse.py` selbst aus. Mit den gemessenen Werten ist sie nicht nötig.

Der Knopf stößt weder am Deckel noch am Taster an. Wie er sich drückt, zeigt erst der Druck.

![Querschnitte](bilder/19-gehaeuse-querschnitte.png)

*Bild 19: Querschnitte im selben Maßstab. Von links: Federsteg mit Wulst, Niederhalter, Knopf über dem
Taster, Ring in der Nut.*

### Die Buchsenleiste zum Flashen

Die Vorgabe: Die Buchsenleiste 4 × 1,27 mm wird auf die Platinenseite geklebt, die der USB-Buchse
gegenüberliegt, und mit Fädeldraht an die Testpads gelötet. Da die USB-Buchse auf der Akkuseite sitzt, ist
das die Tasterseite, am hinteren Ende der Platine.

![Rückseite](bilder/18-gehaeuse-rueckseite.png)

*Bild 18: Die Rückseite. Unten in der Wanne der Durchbruch für USB-C, darüber im Deckel die Öffnung für die
Buchsenleiste, dahinter grün die Platine.*

Im Modell liegt die Leiste flach auf der Platine und zeigt nach hinten. Die Öffnung (5,6 × 2,4 mm) sitzt in
der Rückwand des Deckels direkt über der Trennebene. Beim Druck liegt sie damit am Druckbett und braucht
keine Stütze. **Offen:** ob die Leiste nach hinten zeigen soll oder stehend nach oben durch den Deckel. Vorher
saß die Öffnung unter der USB-Buchse; dort ist jetzt die Buchse selbst.

### Stand

Platine, Akku, USB-Buchse, Taster und Kamerakopf stoßen mit den neuen Maßen nirgends an. Gedruckt ist
weiterhin nichts.

**Noch nicht gemessen:** Durchmesser direkt vor und direkt hinter dem Ring, Länge des Stücks hinter dem Ring
(oder gleich der Abstand vom Platinenende bis zur Rückseite des Rings bei gestrecktem Flexkabel), Höhe der
übrigen Bauteile auf der Tasterseite (der Deckel lässt 3,2 mm Platz), Lage der LEDs. Die Niederhalter stehen
weiter bei 8, 46 und 87 mm, ohne dass die Tasterseite bekannt ist.

## 34. Leuchtknopf, Farbe und Explosionsansicht

### Die LEDs sitzen direkt am Taster

Die beiden LEDs sitzen vor und hinter dem Taster, 5 mm auseinander, also je 2,5 mm von der Tastermitte. Damit
liegen sie unter dem Kragen des runden Knopfs aus Abschnitt 33: Ihr Licht käme nicht nach außen.

Drei Ideen in der Reihenfolge, in der sie kamen:

1. **Zwei kleine Löcher** im Deckel über den LEDs.
2. **Zwei Fenster von 3 × 3 mm** aus durchsichtigem Filament vor und hinter dem Taster. Das passt nicht:
   Fenster, die mittig über den LEDs sitzen, lassen zwischen sich nur 2 mm für den Knopf.
3. **Den Knopf länglich machen und durchsichtig drucken.** So ist er Knopf und Fenster zugleich, und es
   bleibt bei drei Druckteilen. Das ist gebaut.

![Nah am Knopf](bilder/22-gehaeuse-knopf.png)

*Bild 22: Der längliche Knopf, in Blender gerendert. Die beiden LEDs leuchten von unten durch ihn. Die
Farben sind frei gewählt.*

- **Form:** langrund, 8,5 × 5 mm sichtbar, 0,4 mm über dem Deckel. Die runden Enden liegen über den LEDs.
  Der Kragen darunter misst 10,9 × 7,4 mm. Das Langloch im Deckel hält ihn in seiner Richtung.
- **Druck:** auf dem Kragen stehend, 10,9 × 7,4 × 3,05 mm, in durchsichtigem Filament.
- **Offen:** Drückt man ihn ganz am Ende, kippt er erst um die 0,4 mm Luft unter dem Deckel, bevor der
  Taster schaltet. Ob das stört, zeigt der Druck. Wie hell die LEDs durch 3 mm gedrucktes Filament kommen,
  ebenfalls.
- In `gehaeuse.py` stellen `knopf_l` und `knopf_b` Länge und Breite ein. Sind beide gleich, ist der Knopf
  wieder rund.

Die Öffnung für die Buchsenleiste ist jetzt 5,4 mm breit: Die Leiste braucht etwa 5,2 mm, dazu kommt 0,1 mm
Luft je Seite.

### In Farbe: Rendern mit Blender

Die Bilder aus SolidCraft zeigen die Konstruktion, aber nicht, wie das Teil aussehen wird. Dafür gibt es
`tools/render`:

1. SolidCraft schreibt alle Körper in eine GLB-Datei (`file.export` mit `format: glb`), in Metern und jeden
   Körper unter seinem Namen.
2. Blender läuft ohne Fenster (`--background`) mit dem Skript `cad/rendern.py`. Es gibt jedem Körper
   über seinen Namen ein Material und rendert mit Cycles auf der CPU.
3. Der Hintergrund bleibt durchsichtig, der Boden fängt nur die Schatten. Danach kommt ein helles Grau
   darunter.

Blender 5.3 ist hier als Flatpak installiert (`org.blender.Blender`). Das Skript nimmt die Variable
`BLENDER`, sonst ein `blender` im Pfad, sonst das Flatpak. Drei Bilder in 1920 Pixel Breite dauern knapp
vier Minuten, eine Vorschau mit `--proben 24 --breite 1100` 15 Sekunden.

![Gehäuse in Farbe](bilder/20-gehaeuse-render.png)

*Bild 20: Das geschlossene Gehäuse. Gehäusefarbe und LED-Farbe sind Optionen (`--farbe`, `--led`).*

![Explosionsansicht](bilder/21-gehaeuse-explosion.png)

*Bild 21: Explosionsansicht. Von unten: Wanne mit Falz und Rastwulst, Akku, Platine mit USB-Buchse, Taster,
LEDs und Kamerakopf, Deckel, Knopf.*

Zwei Stolpersteine beim ersten Versuch:

- **Viel zu hell.** Das Modell ist in Metern und nur 10 cm lang, die Lampen stehen 30 cm entfernt. Dafür
  reichen 1 bis 2 Watt. Mit 9 Watt war alles ausgebrannt, das Petrol wurde zu Hellblau, der schwarze
  Kamerakopf zu Silber.
- **Unsichtbare Teile.** Vor weißem Boden waren der durchsichtige Knopf, der Akku und die USB-Buchse in der
  Explosionsansicht nicht zu sehen. Mit richtiger Belichtung und grauem Hintergrund sind sie da.

Platine, Akku, Taster, LEDs und Kamerakopf sind in den Bildern die Platzhalter aus dem CAD, also Quader und
Kegel, keine Abbilder der echten Teile.

## 35. Gehäuse: die letzten Maße am Kamerakopf

Zwei Annahmen aus Abschnitt 33 sind bestätigt: Die USB-Buchse sitzt auf der Akkuseite, und die 15 mm zum
Taster zählen vom Platinenende am Kamerakopf. Dazu kommen die letzten Werte vom Messschieber:

| Maß | bisher | Messschieber |
|---|---|---|
| Platinenende bis Rückseite des Rings, Flexkabel gestreckt | 3,7 mm (2,4 mm Kabel plus 1,3 mm aus dem Foto) | etwa 4 mm |
| Kamerakopf: Durchmesser direkt vor dem Ring | 12,1 mm aus dem Foto | 12 mm |
| Kamerakopf: Durchmesser direkt hinter dem Ring | 8,8 mm aus dem Foto | etwa 10 mm |
| Höchstes Bauteil auf der Tasterseite | unbekannt, 3,2 mm Platz | der Taster selbst, 2,2 mm |

Was daraus folgt:

- **Abstand zum Ring:** Im Gehäuse sitzt die Rückseite des Rings 3,6 mm vor dem Platinenende, also 0,4 mm
  näher als gestreckt. Das Stück hinter dem Ring ist damit 1,6 mm lang (4,0 − 2,4 mm). Die 4 mm sind ein
  Circa-Wert: Ist das Kabel im Probedruck zu stramm oder zu stark gestaucht, ändert `flex_stauchung` das.
- **Schott vor der Platine:** Mit 10 mm Durchmesser hinter dem Ring hätte die bisherige Bohrung, die vom
  Ring bis über das Platinenende reichte, den Anschlag für die Platine fast ganz weggenommen (0,2 mm je
  Seite). Jetzt bleibt vor dem Platinenende eine 1,3 mm starke Wand stehen. Nur das Flexkabel geht durch
  einen Schlitz von 6 mm Breite hindurch, der hoch genug ist, dass sich das gestauchte Kabel wölben kann.
  Die Platine schlägt links und rechts davon auf je 2,5 mm Breite an.
- **Halt des Rings:** hinten ein Absatz von 1,6 mm, vorn nur 0,8 mm, weil der Kopf vor dem Ring schon 12 mm
  dick ist. Die Öffnung für den Kegel hat deshalb nur noch 0,2 mm Luft statt 0,3 mm.
- **Höhe des Deckels:** bleibt. Der Taster ist 2,2 mm hoch, der Kragen des Knopfs darüber braucht 3,15 mm.
  Flacher geht der Griff also nur mit einem anderen Knopf.

### Ein Kanal für die Drähte der Buchsenleiste

Die Testpads liegen auf der Akkuseite, die Buchsenleiste klebt auf der Tasterseite. Alle vier Drähte müssen
also neben der Platine nach oben, und dort war kein Platz: Die Platine hat in ihrer Tasche 0,2 mm Luft je
Seite. Die Vorgabe: etwa 40 mm vom Platinenende am Kamerakopf, dort stören die Drähte nicht.

![Querschnitte mit Kabelkanal](bilder/23-gehaeuse-kabelkanal.png)

*Bild 23: Querschnitte im selben Maßstab. Von links: Federsteg mit Wulst, Niederhalter, Kabelkanal, Knopf
über dem Taster, Ring in der Nut. Im dritten Schnitt ist neben der Platine auf beiden Seiten der Weg von
unten bis in den Deckel frei. Das Bild zeigt schon die Fasen am Boden aus Abschnitt 36.*

- **In der Wanne** ist neben der Platine auf 4 mm Länge eine Öffnung, von 2,5 mm unter der Platine bis zur
  Trennebene und 2 mm breit. Der Falz ist dort unterbrochen.
- **Im Deckel** ist an dieser Stelle ohnehin der Schlitz für den Falz. Er ist die Fortsetzung nach oben und
  mündet in den Raum über der Platine.
- **Lage:** 46,6 bis 50,6 mm von hinten. Der Akku endet bei 48 mm, die Stecker beginnen bei 53 mm, und
  beide Federstege liegen weit genug weg (der eine endet bei 36 mm, der andere beginnt bei 59 mm). Der Falz
  trägt an dieser Stelle nichts. `gehaeuse.py` warnt, wenn der Kanal in einen Federsteg gerät.
- **Auf beiden Seiten**, weil offen ist, an welchem Rand die Drähte hochkommen.

![Wanne mit Platine](bilder/24-gehaeuse-offen.png)

*Bild 24: Ohne Deckel. In der Mitte der unterbrochene Falz mit dem Kabelkanal, vorn der längliche Knopf über
dem Taster.*

### Stand

Das Gehäuse ist jetzt 95,2 × 16,9 mm groß. Von den Maßen der Teile stammen nur noch die Länge der USB-Buchse,
die Lage des Akkus und der Stecker auf der Akkuseite und das Rohr des Kamerakopfs aus dem Foto. Die Bilder 20
bis 22 zeigen diesen Stand. Gedruckt ist weiterhin nichts.

## 36. Lässt sich das drucken?

Die Frage kam, als das Modell fertig aussah. Die Antwort ist ein Durchgang durch alle drei Teile, jedes in
der Lage, in der es gedruckt wird: die Wanne auf ihrem Boden, der Deckel auf der Trennfläche, der Knopf auf
seinem Kragen. Stützen braucht keines. Vier Stellen waren aber heikel und sind umgebaut:

| Stelle | Was beim Druck passiert wäre | Umbau |
|---|---|---|
| Boden der Wanne | Die Rundung läuft tangential ins Druckbett. Die zweite Schicht hängt 0,5 mm über die erste, mehr als eine Bahn breit ist: Die unteren Kanten werden unsauber. | Unten ersetzt eine 45°-Fase die Rundung, bis zu der Höhe, in der die Rundung selbst 45° erreicht (1,2 mm). Die Wanne steht jetzt auf 12,2 mm Breite statt 8,9 mm. |
| Knopfloch im Deckel | Die Decke des Deckels ist eine Brücke von Wand zu Wand. Ein Loch mitten darin hat in der ersten Schicht keinen Halt, sein Rand hängt durch und kann den Kragen des Knopfs klemmen. | Zwei Stufen von je einer Schicht (0,2 mm): In der ersten fehlt über die Länge des Lochs die ganze Breite, in der zweiten liegen Brücken quer darauf, erst ab der dritten ist das Loch rund. |
| Niederhalter | Frei stehende Zapfen von 0,7 × 1,6 mm und 3,4 mm Höhe: Das druckt eine 0,4-mm-Düse nicht sauber. | 1,0 × 2,4 mm. Der mittlere steht jetzt bei 43 mm, weg vom Kabelkanal. |
| Federstege | Jeder ist eine 24 mm lange Brücke, 0,8 mm über der Fläche darunter. Hängt sie so weit durch, federt nichts. | Der Spalt ist 1,0 mm hoch, fünf Schichten. |

![Querschnitte mit Fase](bilder/23-gehaeuse-kabelkanal.png)

*Bild 23 zeigt diesen Stand: unten an der Wanne die beiden 45°-Fasen.*

Was bleibt und erst der Druck zeigt:

- **Federstege:** 24 mm sind eine lange Brücke für einen 1,2 mm breiten Steg. Mit voller Kühlung sollte das
  gehen. Wenn nicht, macht `feder_l` sie kürzer; dann rastet es aber härter.
- **Rasten:** 0,42 mm Wulst und 0,12 mm Luft im Schlitz sind gerechnet. Ob der Deckel zu leicht oder zu
  schwer schließt, hängt am Drucker.
- **Bögen im Deckel:** Ringnut, Öffnung für den Kegel und der Raum hinter dem Ring sind im Deckel Bögen, die
  nach unten offen gedruckt werden. Am Scheitel hängen solche Bögen etwas durch, und der Ring hat nur 0,2 mm
  Luft. Kann sein, dass dort nachgearbeitet werden muss. In der Wanne sind dieselben Formen nach oben offen
  und unkritisch.
- **Decke des Deckels:** eine Brücke von 11 mm über 87 mm Länge. Die Unterseite wird rau, das sieht man nicht.
- **Knopf:** durchsichtig und mit voller Füllung, sonst streut die Füllung das Licht der LEDs.

Gerechnet ist mit 0,4 mm Düse und 0,2 mm Schichthöhe. Die Stufen am Knopfloch hängen an der Schichthöhe
(`schicht`). Die drei 3MF-Dateien liegen schon in Druckrichtung. Die 0,4-mm-Düse ist bestätigt, Schichthöhe
und Material sind noch nicht festgelegt. Getestet ist nichts davon.

## 37. Der erste Druck passt

Noch am selben Abend ist das Gehäuse gedruckt, mit 0,4-mm-Düse. Die Rückmeldung: Es passt wie angegossen.

Die Maße dafür kamen aus zwei Quellen: ein Foto auf dem Messblatt für den ersten Entwurf (Abschnitt 31),
danach der Messschieber für alles, was ins Gehäuse muss (Abschnitte 33 und 35). Die Umbauten für den Druck
aus Abschnitt 36 waren in den Druckdateien schon drin.

Nachgefragt: Der Deckel rastet sauber, und der Knopf schaltet den Taster. Damit haben die beiden Stellen
gehalten, die nur gerechnet waren: die Federstege mit der Rastwulst (Abschnitt 32) und der lose Knopf mit
0,1 mm Luft über dem Stößel (Abschnitt 33).

Noch nicht festgehalten ist, wie hell die LEDs durch den Knopf kommen und ob das Flexkabel locker liegt.
Auch Material und Schichthöhe stehen noch aus.

Ein Fehler am Rand: Die Bilder 20 bis 22 sollten nach den letzten Umbauten neu gerendert werden. Die beiden
Aufrufe dafür haben eine Stunde lang aufeinander gewartet. Jeder wartete mit `pgrep -f` darauf, dass kein
Prozess mehr `cad/rendern.py` in seiner Befehlszeile hat, und fand dabei den anderen Wartenden und sich
selbst. Gemerkt hat es niemand, weil kein Fehler kam. Die Bilder sind danach direkt neu gerendert worden.

## 38. Aufgeräumt für GitHub: neue Ordner, ein Setup für alles

Das Projekt ist in zwei Wochen gewachsen, und so sah der Ordner auch aus: zwei Firmware-Ordner mit ähnlichen
Namen (`firmware/` für den abgelösten Anlauf mit OpenBeken, `earcam-fw/` für die eigene), geklonte Repos
anderer zwischen den eigenen Dateien, Build-Ergebnisse neben dem Quelltext, Dumps und Logs im Hauptordner.
Git gab es noch gar nicht. Jetzt soll das Projekt öffentlich auf GitHub stehen können.

**Was ins Repository kommt und was nicht:**

- Hinein kommt nur, was hier entstanden ist: rund 100 Dateien, 27 MB.
- Repos anderer werden nicht kopiert, sondern geholt (ESP-IDF, Taixin-SDK, OpenBeken). Unsere Änderungen
  daran liegen als Patches im Projekt.
- Privates bleibt in `lokal/`, und diesen Ordner ignoriert Git: die Sicherungen der Original-Firmware
  (Firmware des Herstellers, Seriennummer, später das WLAN-Passwort), die Mitschnitte der Konsole (WLAN-Namen
  und MAC-Adressen der Umgebung) und Taixins Schaltplan.
- Geprüft ist jede Datei, auch das Innere der CAD-, 3MF-, STEP- und PDF-Dateien: keine Namen von Netzen,
  keine MAC-Adressen, keine Pfade aus dem Benutzerordner. Ein Handyfoto trug GPS-Koordinaten und ein
  angehängtes zweites Bild; es liegt jetzt ohne Metadaten im Projekt, die Bildpunkte sind dieselben.

**Die neue Ordnung:**

| vorher | jetzt |
|---|---|
| `earcam-fw/` mit `src/`, `web/`, `patches/` | `src/firmware/` mit `main/`, `web/`, `patches/` |
| `programmer/` | `src/programmer/` |
| `firmware/patches/` | `src/openbeken/patches/` |
| `gehaeuse/` | `cad/` |
| `tools/efw`, `tools/efw-patches` | `tools/fw`, `tools/fw-patch` |
| `tools/fw`, `tools/fw-patches` | `tools/obk`, `tools/obk-patch` |
| `gehaeuse/bauen`, `gehaeuse/rendern` | `tools/cad`, `tools/render` |
| `earcam-fw/tools/txw81x_pack.py` | `tools/txw81x_pack.py` |
| `earcam-fw/sdk/OpenTXW81X`, `firmware/OpenBK7231T_App` | `extern/OpenTXW81X`, `extern/OpenBK7231T_App` |
| `earcam-fw/output/`, `programmer/build/`, `gehaeuse/.bau/` | `build/firmware/`, `build/programmer/`, `build/cad/` |
| `dumps/`, `logs/` | `lokal/dumps/`, `lokal/logs/` |

Im Repository liegen damit `src/`, `cad/`, `tools/` und `docs/`. Alles andere entsteht beim Einrichten und
Bauen: `.idf/` und `.python/` (Werkzeuge), `extern/` (Repos anderer), `build/` (alles Gebaute).

**`setup.sh` richtet jetzt alles ein:**

1. Systempakete prüfen (git, curl, make, tar). Fehlt eins, nennt das Skript den Befehl und fragt, bevor es
   ihn ausführt. Das ist das Einzige, was außerhalb des Projektordners landen kann.
2. Python suchen, 3.10 bis 3.14, mit `venv`. Gibt es keins, lädt das Skript ein eigenständiges CPython
   nach `.python/` (rund 30 MB, mit Prüfsumme aus `tools/versions.env`).
3. ESP-IDF und den Compiler für den ESP32-C3 holen, wie bisher (Abschnitt 7).
4. Die Programmer-Firmware bauen, nach `build/programmer/`.
5. Taixins Flash-Algorithmus laden und seine Prüfsumme vergleichen.
6. Das Taixin-SDK mit dem C-SKY-Compiler holen und unseren Patch einspielen (`tools/fw --sdk`).

Der Klon des Programmer-Projekts von DIGIALLL ist entfallen, er diente zuletzt nur noch als Ablage für den
Flash-Algorithmus. Die Portierung selbst bleibt als Quelltext im Repository. Ein Patch gegen das Original
wäre so groß wie die Dateien selbst, denn von `main.cpp` ist mehr als die Hälfte neu geschrieben. OpenBeken
holt erst `tools/obk`, wer den alten Anlauf nicht baut, braucht es nicht.

**`clean.sh` ist das Gegenstück:** Es löscht alles, was Git ignoriert, also alles Geholte und Gebaute, rund
5,9 GB. Der Ordner `lokal/` bleibt immer stehen, auch neue Dateien, die noch nicht in Git sind. Vorher zeigt
das Skript an, was wegkommt, und fragt nach; `--zeigen` zeigt nur an, `--ja` löscht ohne Rückfrage.

**Stolperstein:** ESP-IDF sucht seine Python-Umgebung nach der Version des Python, das es im Pfad zuerst
findet (`idf6.1_py3.13_env`). Legt `setup.sh` die Umgebung mit dem eigenen Python 3.13 an und steht im Pfad
ein Python 3.14 vorn, findet `export.sh` sie nicht. `tools/idf` stellt deshalb die Umgebung selbst an den
Anfang des Pfads.

**Getestet:**

- **Alles neu:** `.idf/`, `extern/`, `build/` und `.solidcraft/` gelöscht, dann `./setup.sh`. Nach gut zwei
  Minuten (schnelle Leitung) ist alles wieder da, `txw-prog.bin` hat 184.608 Byte, und die erzeugte
  `sdkconfig` enthält dieselben Einstellungen wie vorher.
- **OpenBeken:** `tools/obk` holt OpenBeken samt SDK, spielt beide Patches ein und baut. Mit der alten
  Bezeichnung `earwaxoscope-10` gebaut, unterscheidet sich das Image vom damals geflashten in 39 von
  613.904 Byte: Kopf, Zeitstempel des Builds und Prüfsumme.
- **Eigene Firmware:** `tools/fw` baut. Als `efw-6` gebaut, unterscheidet sich das Image vom alten `efw-6` in
  19 von 513.040 Byte, wieder nur Kopf, Zeitstempel und Prüfsumme. Der Umbau hat an der Firmware also nichts
  geändert.
- **Ohne passendes Python:** in einer frischen Kopie mit nur den Dateien des Repositorys, in der das Python
  des Rechners nicht gelten durfte. `setup.sh` lädt das eigene, die Programmer-Firmware baut damit und ist
  wieder 184.608 Byte groß.
- **Aufräumen:** `clean.sh` in einer Kopie mit nachgestellten Ordnern: Alles Ignorierte ist weg, auch ein
  geklontes Repository in `extern/`. `lokal/`, neue Dateien und eine geänderte Datei aus dem Repository sind
  unberührt. Ohne Git (wie aus einem ZIP) gilt eine feste Liste. Im Projekt selbst lief nur die Anzeige.
- **Gehäuse:** `tools/cad --schnell` rechnet alle 160 Schritte, nichts stößt an, und `cad/gehaeuse.json`
  ist Byte für Byte gleich geblieben. `tools/render` und `tools/messblatt.py pdf` laufen.

Nicht getestet: das Installieren fehlender Systempakete (hier war alles da), ein anderer Rechner oder eine
andere Distribution, und das Flashen der neu gebauten Images. Geflasht wurde nichts.

---

## Nächste Schritte

Erledigt sind Verdrahtung, Boot-Log, Debug-Verbindung und das geprüfte Backup (Abschnitte 11 bis 13).
Die Verdrahtung zum Nachschlagen:

| Kamera-Pad | ESP32-C3 SuperMini |
|---|---|
| CLK | GPIO7 |
| TMS | GPIO5 |
| DP | GPIO20 |
| GND | GND |

Weiter geht es mit der eigenen Firmware:

1. **Testbuild am PC:** erledigt (Abschnitt 17).
2. **Treiber für den BF20A6:** erledigt, aus der Original-Firmware gewonnen (Abschnitt 18), läuft (Abschnitt 25).
3. **Schreibtest:** erledigt (Abschnitt 21).
4. **Firmware „EarWaxoscope“ vorbereitet:** Selbsthaltung beim Start, Log auf dem DP-Pad, ADC-Treiber,
   ausführliches Logging, Ausschalten per Taste (Abschnitt 22).
5. **Geflasht und gestartet:** erledigt (Abschnitt 23). Selbsthaltung, Log, Akku, Setup-WLAN und
   Ausschalten funktionieren.
6. **Heimnetz mit WPA2 und Kamerabild:** erledigt (Abschnitte 24 und 25). Zurück zur Original-Firmware
   geht es jederzeit mit `lokal/dumps/stock-backup.bin`.
7. **Bild, Lagesensor und Akkuschutz:** erledigt (Abschnitte 25 bis 28). Stand `earwaxoscope-10`: Bild
   richtig, Spiegeln und Kippen per Weboberfläche, automatische 180°-Drehung per Lagesensor,
   Unterspannungsschutz, Tonspur und Senderbericht im RTSP-Server repariert.
8. **OBS:** erledigt (Abschnitt 29), Szene „[9] Tisch & EarCam“.
9. **Eigene Firmware ohne OpenBeken:** Alle fünf Etappen laufen (Abschnitt 30): Webseite mit Reitern und Ribbon,
   Vorschaubild, Bildreglern, Info-Reiter, Log im Browser und „Selbst aus“. `efw-5` entfernt die Sendeleistung, die
   in `efw-4` das WLAN lahmlegte, und läuft. `efw-6` bringt Standbild, Kamera-Einstellungen und die neue Bild-Seite
   und ist zu testen. Offen: OBS-Verzug mit der eigenen Firmware messen, LED-Ring dimmen (PC4/PC5 können PWM, der
   LED-Treiber ist unbekannt), Weißabgleich auf der Seite.
10. **Offen, für später:**
    - **Home Assistant:** mit der eigenen Firmware nicht mehr geplant. Mit OpenBeken ginge es als
      generische Kamera mit derselben RTSP-Adresse, Akkustand und Drehwinkel per MQTT (Kanäle 5 und 6).
    - **WLAN-Verbindung verbessern:** höhere Sendeleistung (`WIFI_RF_PWR_LEVEL`) oder weniger Datenrate
      (Bildrate, JPEG-Qualität).
    - **Lademodus:** am Kabel ohne Tastendruck WLAN und LED-Ring auslassen.
    - **Letzte Schlüsselzeile** aus `libwifi.a` (`RSN: received GTK …`): in der eigenen Firmware erledigt
      (Abschnitt 30), in OpenBeken noch offen.
    - **Web-Update (OTA):** nicht geplant, geflasht wird über den Adapter.
11. **Neues Gehäuse:** CAD und Messblatt sind eingerichtet, das erste Foto ist ausgewertet, das Konzept steht
    (Abschnitt 31), der erste Prototyp ist konstruiert (Abschnitt 32), Ring, Platine, Akku und Taster sind mit
    dem Messschieber nachgemessen, der Knopf für den Taster ist eingebaut (Abschnitt 33). Er ist länglich und
    wird durchsichtig gedruckt, damit die beiden LEDs durch ihn leuchten; gerendert wird in Blender
    (Abschnitt 34), die Maße am Kamerakopf sind nachgezogen (Abschnitt 35). **Der erste Druck passt**
    (Abschnitt 37), der Deckel rastet, der Knopf schaltet. Offen: festhalten, wie LEDs und Flexkabel sich
    verhalten; Buchsenleiste einkleben und verdrahten; Fotos vom fertigen Gehäuse. Für die
    Drähte der Buchsenleiste gibt es einen Kabelkanal neben der Platine. Die Druckbarkeit ist durchgegangen,
    vier heikle Stellen sind umgebaut (Abschnitt 36).
12. **Veröffentlichen:** Das Repository ist vorbereitet (Abschnitt 38), die eigenen Teile stehen unter der
    MIT-Lizenz, die ersten Commits sind nach Bausteinen getrennt angelegt. Offen: Repository auf GitHub anlegen
    und hochladen.

## Spickzettel

```bash
./setup.sh                                  # einmalig: Python, ESP-IDF, Taixin-SDK, Flash-Algorithmus; baut die Programmer-Firmware
./clean.sh                                  # alles Geholte und Gebaute löschen, lokal/ bleibt (--zeigen: nur anzeigen)
tools/idf build                             # Programmer-Firmware neu bauen (src/programmer/ -> build/programmer/)
tools/idf flash                             # auf den C3 flashen
tools/camlog                                # Log der Kamera ohne Zeitlimit, mit Aufzeichnung, Strg+C beendet
tools/txw id                                # Chip-Kennung und Flash-ID (Ein/Aus-Taste halten)
tools/txw dump lokal/dumps/stock1.bin       # Original-Firmware sichern (1 MB, ~5 min, Taste halten)
cmp lokal/dumps/stock1.bin lokal/dumps/stock2.bin   # zwei Dumps vergleichen
tools/caplog                                # Boot-Log aufzeichnen; einschalten = halten, bis LEDs blinken
tools/poke gpio                             # alle Pins anzeigen (hält die CPU an)
tools/poke leds                             # LED-Kandidaten per Taste 1-5 umschalten
tools/poke off                              # ausschalten wie die Original-Firmware, danach prüfen
tools/fw                                    # eigene Firmware bauen (src/firmware/ -> build/firmware/<Version>/)
tools/fw-patch                              # SDK-Änderungen nach src/firmware/patches/ schreiben
tools/obk                                   # der erste Anlauf: OpenBeken bauen (holt OpenBeken nach extern/)
nc <IP> 9000                                # Log über WLAN (beide Firmwares)
http://<IP>/                                # Webseite der eigenen Firmware (Einrichtung: http://192.168.4.1/)
http://<IP>/#info                           # alle Adressen und die HTTP-Schnittstelle mit curl-Beispielen
curl -o bild.jpg http://<IP>/snap.jpg       # ein Einzelbild (eigene Firmware ab efw-4)
curl http://<IP>/api/status                 # alle Messwerte und Einstellungen als JSON
curl -X POST -d "on=1" http://<IP>/api/freeze   # Standbild an (on=0: aus)
tools/solidcraft run teil.json --out teil.3mf   # Gehäuseteil aus dem Skript bauen und exportieren
tools/messblatt.py pdf                      # Messblatt erzeugen: cad/messblatt.pdf
tools/messblatt.py foto cad/fotos/x.jpg     # Foto entzerren, Ergebnis mit mm-Raster daneben
tools/cad                                   # Gehäuse rechnen, prüfen, 3MF und Bilder schreiben (Maße: cad/gehaeuse.py)
tools/render                                # in Blender rendern: Farbbild, Explosionsansicht, Knopf (--farbe, --led, --nur)
```

## Hinweise für das Video

- **Dumps nicht veröffentlichen:** Laut Forum fragt die App eine Seriennummer und Lizenz ab, die im
  Flash stehen. Nach der Umstellung auf das Heim-WLAN steht dort auch dessen Passwort.
- Seriennummern, MAC-Adressen und QR-Codes auf Aufklebern und in Logs unkenntlich machen.
- Gute Szenen: das HI708-gegen-BF20A6-Rätsel (Abschnitt 5), die Frage nach dem Hex-Umbau (Abschnitt 6),
  die Grenze des C3 bei der zweiten USB-Schnittstelle (Abschnitt 9) und der C3, der unter Linux beim
  Öffnen des Ports in den Download-Modus springt (Abschnitt 10).

---

## Links

### Der Auslöser

| Quelle | Worum es geht |
|---|---|
| [Make Magazin: „Besser als jede Lupe!“](https://www.youtube.com/watch?v=JihS9D1IX5Y) | das Video, über das ich auf die Kamera gekommen bin |

### Selbst gelesen

| Quelle | Worum es geht |
|---|---|
| [Elektroda: Taixen TXW816-810 based Otoscopes](https://www.elektroda.com/rtvforum/topic4129331.html) | genau diese Otoskope: Pinout, UART-Log, Dump, erster OpenTXW81X-Test |
| [Elektroda: C-SKY Flash Programmer mit STM32 CK-Link Lite](https://www.elektroda.com/rtvforum/topic4123724.html) | TXW817 lesen und schreiben, Einstellungen, Pins PA9/PA10 |
| [Elektroda: A9-Minikamera ohne App, Seite 7](https://www.elektroda.com/rtvforum/topic4033757-180.html) | OpenTXW81X flashen, WLAN einrichten, RTSP unter `rtsp://<ip>:7070/webcam`, Probleme mit Routern |
| [DIGIALLL/txw81x-jtag2-esp32c3](https://github.com/DIGIALLL/txw81x-jtag2-esp32c3) | JTAG2-Programmer für den ESP32-C3, Basis der Portierung, mit [Protokollnotizen](https://github.com/DIGIALLL/txw81x-jtag2-esp32c3/blob/main/re/NOTES.md) und [Verdrahtung](https://github.com/DIGIALLL/txw81x-jtag2-esp32c3/blob/main/docs/wiring.md) |
| [cjacker/cklink-lite-fw-convertor](https://github.com/cjacker/cklink-lite-fw-convertor) | CK-Link-Lite-Firmware für den STM32 Blue Pill |
| [NonPIayerCharacter/OpenTXW81X](https://github.com/NonPIayerCharacter/OpenTXW81X) | Taixin-SDK 2.5.3 im Quelltext, C-SKY-GCC, Build per make |
| [openshwprojects/OpenBK7231T_App, Makefile](https://github.com/openshwprojects/OpenBK7231T_App/blob/main/Makefile) | so baut OpenBeken die TXW81X-Firmware |
| [openshwprojects/FlashTools, C-SKY](https://github.com/openshwprojects/FlashTools/tree/main/C-SKY) | C-SKY Flash Programmer und Taixin-Flash-Algorithmus (ELF) |
| [SeanPesce/Suear-Web-Viewer](https://github.com/SeanPesce/Suear-Web-Viewer) | PC-Viewer für das Suear-Protokoll, Protokollstrukturen |
| [Hackaday.io: Reverse-Engineering a WiFi Microscope MS5](https://hackaday.io/project/206057-reverse-engineering-a-wifi-microscope-ms5) | dasselbe Protokoll bei einem Mikroskop; der Client muss seinen UDP-Port mitschicken |
| [espressif/esp32-camera, sensor.h](https://github.com/espressif/esp32-camera/blob/master/driver/include/sensor.h) | BF20A6: ID `0x20a6`, I2C-Adresse `0x6E` |
| [espressif/esp-idf](https://github.com/espressif/esp-idf) | ESP-IDF v6.1 |

### In den Quellen verlinkt oder per Suche gefunden, nicht selbst geöffnet

| Quelle | Worum es laut Verweis geht |
|---|---|
| [Elektroda: STM32 Blue Pill als CK-Link](https://www.elektroda.com/rtvforum/topic4120455.html) | Blue Pill zum CK-Link-Lite machen |
| [Elektroda: RTSP-Unterstützung für TXW81x](https://www.elektroda.com/rtvforum/topic4033757.html#21638429) | Entwicklung der RTSP-Kamera in OpenTXW81X |
| [Elektroda: Sensorliste der A9-Kameras](https://www.elektroda.com/rtvforum/topic4121965.html) | welche Sensoren in den Minikameras stecken |
| [Elektroda: „Xiaomi“ X6 mit TXW817-810](https://www.elektroda.com/rtvforum/topic4121456.html) | TXW817: CK803, 1 MB Flash, 272 KB RAM, 240 MHz |
| [Elektroda: TXW817 flashen und RTSP](https://www.elektroda.com/rtvforum/topic4163162.html) | Anleitung zu einer TXW817-Minikamera |
| [Elektroda: Z-IOT A9 mit TXW817](https://www.elektroda.com/rtvforum/topic4147085.html) | Pads P9/P10 als DebugIO/DebugCLK |
| [Elektroda: X5-Kamera mit TXW817](https://www.elektroda.com/rtvforum/topic4145146.html) | Flash-Versuche, UART und Logic Analyzer |
| [Elektroda: FTY A9 mit TXW817](https://www.elektroda.com/news/news4124009.html) | Dump mit dem C-SKY Flash Programmer |
| [divadiow/txw81xcam](https://github.com/divadiow/txw81xcam) | das reine Taixin-SDK |
| [OpenTXW81X, Pull Request 3](https://github.com/NonPIayerCharacter/OpenTXW81X/pull/3) | verbesserte Sensortreiber HI704, SP0A20, SP0828 |
| [openshwprojects/FlashDumps, Pull Request 38](https://github.com/openshwprojects/FlashDumps/pull/38) | Dumps der TXW816-Otoskope |
| [divadiow/DataSheets, Taixin](https://github.com/divadiow/DataSheets/tree/main/Taixin) | Datenblätter, Programmieranleitung TXW80x |
| [divadiow/FlashTools, C-SKY](https://github.com/divadiow/FlashTools/tree/main/C-SKY) | Flash-Algorithmus für TXW80x |
| [XuanTie: C-SKY Flash Programmer](https://www.xrvm.cn/community/download?id=4425633167990394880) | offizieller Download des Flash-Programmers |
| [c-sky/forum, Issue 74](https://github.com/c-sky/forum/issues/74) | die CK-Link-Firmware ist nicht Open Source |
| [Tindie: CKLink Lite](https://www.tindie.com/products/johnnywu/cklink-lite-debugger-probe/) | fertiger CK-Link-Lite-Adapter, unterstützt JTAG2 |
| [wuxx/CKLink-lite](https://github.com/wuxx/CKLink-lite) | CK-Link-Lite-Hardware |
| [cjacker/opensource-toolchain-w80x](https://github.com/cjacker/opensource-toolchain-w80x) | offene Toolchain für den verwandten C-SKY-Chip W80x |
| [Espressif esp_cam_sensor](https://components.espressif.com/components/espressif/esp_cam_sensor) | neuerer Kameratreiber von Espressif, enthält ebenfalls den BF20A6 |
| [Home Assistant: A9-Minikameras](https://community.home-assistant.io/t/popular-a9-mini-wi-fi-camera-the-ha-challenge/230108) | Sammelthread zu den Minikameras |
| [OpenWrt: WLAN-Grundeinstellungen](https://openwrt.org/docs/guide-user/network/wifi/basic) | Legacy-Raten, falls sich die Kamera später nicht mit dem Router verbindet |
| [SEGGER J-Link Downloads](https://www.segger.com/downloads/jlink/) | Software zum Flashen eines Blue Pill |
| [Blender](https://www.blender.org/) | rendert das Gehäuse in Farbe (Abschnitt 34); hier als Flatpak `org.blender.Blender` installiert |
| [SolidCraft-Dokumentation](https://docs.solidcraft.io/) | Handbuch des CAD-Programms fürs Gehäuse; die Adresse steht in den Metadaten des AppImage |
