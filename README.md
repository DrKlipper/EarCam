# EarCam: Ohrkamera wird WLAN-Lupe

Ein Projekt von **Dr. Klipper**.

Eine billige WLAN-Ohrkamera (Otoskop) spannt ab Werk ein eigenes WLAN auf und läuft nur mit der
Handy-App. Dieses Projekt ersetzt ihre Firmware: Die Kamera bucht sich selbst ins Heim-WLAN ein und
zeigt ihr Bild im Browser, in VLC oder in OBS. Dazu gibt es ein neues Gehäuse zum Drucken.

![Das neue Gehäuse](docs/bilder/20-gehaeuse-render.png)

- **[HOWTO.md](HOWTO.md):** die Anleitung zum Nachmachen, Kapitel für Kapitel mit allen Befehlen.
- **[docs/protokoll.md](docs/protokoll.md):** der ganze Weg, vom ersten Foto der zerlegten Kamera bis zum
  gedruckten Gehäuse, Schritt für Schritt mit allen Sackgassen und Quellen.

## Die Hardware

- **Kamera:** Otoskop mit dem WLAN-Chip Taixin TXW816-810 (CPU C-SKY CK803, 1 MB Flash) und dem
  Bildsensor BYD BF20A6. Ab Werk meldet es sich als WLAN `Suear-…`.
- **Programmieradapter:** ein ESP32-C3 SuperMini an den Testpads der Kamera.

| Kamera-Pad | ESP32-C3 SuperMini |
|---|---|
| CLK | GPIO7 |
| TMS | GPIO5 |
| DP | GPIO20 |
| GND | GND |

## Was die Firmware kann

Die Firmware heißt „EarWaxoscope“ und baut auf dem Taixin-SDK auf.

- Verbindung mit dem Heim-WLAN (WPA2). Zur Einrichtung öffnet die Kamera das WLAN `EarWaxoscope_…`,
  die Seite dazu liegt unter `http://192.168.4.1/`.
- Videostream per RTSP: `rtsp://<IP>:7070/webcam`
- Webseite unter `http://<IP>/` mit Vorschau, Bildreglern, Standbild und Log
- Einzelbild unter `http://<IP>/snap.jpg`, Messwerte und Einstellungen unter `http://<IP>/api/status`
- Log über WLAN: `nc <IP> 9000`
- Ein- und Ausschalten per Taste, Akkustand, Unterspannungsschutz, Bild dreht sich mit dem Lagesensor

## Aufbau

| Ordner | Inhalt |
|---|---|
| `src/firmware/` | die Kamera-Firmware: Anwendung (`main/`), Webseite (`web/`), Patch für das Taixin-SDK (`patches/`) |
| `src/programmer/` | Firmware für den ESP32-C3 (ESP-IDF) |
| `src/openbeken/` | der erste Anlauf mit OpenBeken, nur noch als Patches |
| `cad/` | das Gehäuse: Konstruktion als Skript (`gehaeuse.py`), Druckdateien (`druck/*.3mf`), STEP, Bilder |
| `tools/` | Skripte zum Bauen, Flashen, Sichern und Mitlesen |
| `docs/` | das Protokoll mit Bildern |

Alles Weitere entsteht erst beim Einrichten und Bauen, Git ignoriert es:

| Ordner | Inhalt |
|---|---|
| `.idf/`, `.python/` | ESP-IDF mit Compiler für den ESP32-C3; ein eigenes Python, falls der Rechner kein passendes hat |
| `extern/` | Taixin-SDK mit C-SKY-GCC, Taixins Flash-Algorithmus, bei Bedarf OpenBeken |
| `build/` | alles Gebaute: `build/programmer/`, `build/firmware/<Version>/` |
| `lokal/` | was privat bleibt: Sicherungen der Original-Firmware (`lokal/dumps/`), Mitschnitte (`lokal/logs/`) |

## Nachbauen

Voraussetzung ist Linux auf x86_64 oder macOS (auch Apple Silicon), jeweils mit git, curl, make und
tar. Fehlt davon etwas, nennt `setup.sh` den Installationsbefehl und fragt unter Linux, bevor es ihn
ausführt; unter macOS kommen die Programme mit `xcode-select --install`. Alles andere landet im
Projektordner, auch ein eigenes Python, falls auf dem Rechner keins zwischen 3.10 und 3.14 ist. Danach
belegt der Ordner rund 5 GB, das meiste davon ist der Compiler für den ESP32-C3.

**macOS:** Den C-SKY-Compiler der Kamera-Firmware gibt es nur für Linux x86_64. `tools/fw` baut deshalb
unter macOS von selbst in einem Linux-amd64-Container (`tools/linux`), auf Apple Silicon übersetzt
Rosetta. Dafür muss ein Docker-Dienst laufen, am einfachsten OrbStack (`brew install --cask orbstack`,
einmal starten); Docker Desktop oder Colima gehen auch. Alles, was mit dem Adapter am USB spricht, läuft
direkt auf dem Mac; den C3 findet `tools/c3port` als `/dev/cu.usbmodem…`. Nur das Gehäuse lässt sich
nicht ändern, SolidCraft gibt es bloß für Linux. Die Druckdateien liegen aber fertig in `cad/druck/`.

```bash
./setup.sh                                  # holt ESP-IDF, Taixin-SDK und Compiler, baut die Programmer-Firmware
tools/idf flash                             # Programmer-Firmware auf den ESP32-C3 flashen
tools/txw id                                # Chip-Kennung der Kamera lesen (Ein/Aus-Taste halten)
tools/txw dump lokal/dumps/stock1.bin       # Original-Firmware sichern (1 MB, etwa 5 Minuten)
tools/fw                                    # Kamera-Firmware bauen, Ergebnis in build/firmware/<Version>/
```

`./clean.sh` löscht alles wieder, was nicht aus dem Repository kommt, also alles Geholte und Gebaute;
`lokal/` bleibt stehen. Vorher zeigt es an, was wegkommt, und fragt nach. Das Docker-Image von
`tools/linux` bleibt dabei liegen; wer es loswerden will: `docker image rm $(docker image ls -q earcam-linux)`.

`tools/fw` nennt am Ende den Befehl zum Flashen. Den Treiber für den Bildsensor erzeugt
`tools/gen_bf20a6.py` aus der eigenen Sicherung der Original-Firmware; er steckt bereits im Patch.

Das Gehäuse lässt sich direkt aus `cad/druck/` drucken. Wer Maße ändern will, braucht SolidCraft und
ruft `tools/cad` auf (Protokoll, Abschnitt 31).

## Vor dem Flashen

- Erst die Original-Firmware sichern, und zwar zweimal, und die beiden Sicherungen vergleichen. Damit
  lässt sich die Kamera jederzeit zurücksetzen.
- Die Sicherung nicht weitergeben: Sie enthält die Firmware des Herstellers und eine Seriennummer, später
  auch das WLAN-Passwort. Deshalb liegen Sicherungen und Mitschnitte in `lokal/`, und diesen Ordner ignoriert Git.
- Alles geschieht auf eigene Gefahr. Getestet ist genau ein Gerät.

## Lizenz und Fremdanteile

Die eigenen Teile dieses Projekts stehen unter der [MIT-Lizenz](LICENSE): Quelltext, Skripte, Gehäuse und
Dokumentation.

Der Programmer und `tools/txwprog.py` stammen aus
[DIGIALLL/txw81x-jtag2-esp32c3](https://github.com/DIGIALLL/txw81x-jtag2-esp32c3) (MIT). Was sonst von
anderen kommt, steht in [NOTICE.md](NOTICE.md).
