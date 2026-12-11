# Fremdanteile

EarCam ist ein Projekt von Dr. Klipper. Die eigenen Teile stehen unter der MIT-Lizenz, siehe
[LICENSE](LICENSE). Dieses Repository enthält außerdem Dateien, die aus Projekten anderer stammen oder
davon abgeleitet sind; sie sind hier aufgeführt, und für sie gelten die Bedingungen ihrer Quelle. Alles,
was hier nicht genannt ist, ist für dieses Projekt entstanden.

## txw81x-jtag2-esp32c3 (DIGIALLL)

Quelle: <https://github.com/DIGIALLL/txw81x-jtag2-esp32c3>, Stand `5d2c8b6`, MIT-Lizenz.

| Datei hier | Herkunft | Änderungen |
|---|---|---|
| `src/programmer/main/jtag2.h` | `fw/txw-prog/jtag2.h` | für ESP-IDF angepasst, Protokoll unverändert |
| `src/programmer/main/main.cpp` | `fw/txw-prog/txw-prog.ino` | nach ESP-IDF portiert, Chip-Kennung wird gelesen statt fest erwartet |
| `tools/txwprog.py` | `tools/txwprog.py` | Reihenfolge von RTS/DTR, Option `--taixin-init`, Meldungen auf Englisch |

```
MIT License

Copyright (c) 2026 DIGIALLL

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## OpenBeken (openshwprojects)

Quelle: <https://github.com/openshwprojects/OpenBK7231T_App>.

- `tools/txw81x_pack.py` ist die unveränderte Datei `platforms/TXW81X/txw81x_pack.py`. Teile
  davon stammen aus I-AM-ENGINEER/RNode_Halow_Firmware (MIT); der Lizenztext steht im Kopf der Datei.
- `src/openbeken/patches/obk-earcam.patch` ist ein Patch gegen OpenBeken und enthält deshalb einzelne Zeilen
  daraus als Kontext.

## OpenTXW81X (Taixin-SDK)

Quelle: <https://github.com/NonPIayerCharacter/OpenTXW81X>.

Das SDK selbst liegt nicht in diesem Repository; `setup.sh` holt es nach `extern/`. Hier liegen nur die
Patches dagegen (`src/firmware/patches/`, `src/openbeken/patches/`), die einzelne Zeilen des SDK als
Kontext enthalten. Der Sensortreiber `sensor_bf20a6.c` in den Patches wurde mit `tools/gen_bf20a6.py` erzeugt;
seine Registertabelle stammt aus der Original-Firmware der Kamera. Die MIT-Lizenz dieses Projekts gilt
für unsere Änderungen in den Patches, nicht für die Zeilen des SDK und nicht für die Registertabelle.

## Nicht enthalten

Die Original-Firmware der Kamera, Taixins Referenz-Schaltplan und Taixins Flash-Algorithmus liegen nicht
in diesem Repository. Den Flash-Algorithmus lädt `setup.sh` aus openshwprojects/FlashTools.
