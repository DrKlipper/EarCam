#!/usr/bin/env bash
# EarCam: alles einrichten, was man zum Nachbauen braucht (Linux x86_64 oder macOS)
#
# Holt und baut, was nicht im Repository liegt, und legt es nur in diesem Ordner ab:
#   .python/   ein eigenes Python, falls auf dem Rechner kein passendes ist
#   .idf/      ESP-IDF mit dem Compiler für den ESP32-C3
#   extern/    Taixin-SDK OpenTXW81X mit C-SKY-GCC für die Kamera-Firmware, Taixins Flash-Algorithmus
#   build/     die fertig gebaute Programmer-Firmware für den ESP32-C3
# Fehlen Systempakete (git, curl, make, tar), fragt das Skript, bevor es sie installiert. Es darf beliebig
# oft laufen; was schon da ist, bleibt. Versionen stehen in tools/versions.env.
# Unter macOS läuft der C-SKY-GCC in einem Linux-Container (tools/linux): Dafür braucht es OrbStack,
# Docker Desktop oder Colima. Fehlt das, richtet das Setup alles andere ein und lässt nur das SDK aus.
#
#   ./setup.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"
# shellcheck source=tools/versions.env
. "$ROOT/tools/versions.env"

case "${1:-}" in
    "") ;;
    -h|--help) sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unbekannte Option: $1 (siehe ./setup.sh --help)" >&2; exit 2 ;;
esac

step() { printf '\n==> %s\n' "$*"; }
fail() { printf '\nFEHLER: %s\n' "$*" >&2; exit 1; }

case "$ROOT" in
    *" "*) fail "Der Projektpfad enthält Leerzeichen, damit kommt ESP-IDF nicht zurecht: $ROOT" ;;
esac
OS="$(uname -s)"
case "$OS-$(uname -m)" in
    Linux-x86_64) PLATTFORM=LINUX_X86_64 ;;
    Darwin-arm64) PLATTFORM=DARWIN_ARM64 ;;
    Darwin-*) PLATTFORM="" ;;  # Intel-Mac: geht auch, nur ohne eigenes Python
    *) fail "Dieses Setup läuft unter Linux auf x86_64 und unter macOS, nicht auf $OS $(uname -m)." ;;
esac

# Prüfsumme einer Datei prüfen: sha256_ok DATEI SUMME. Selbst verglichen statt mit "sha256sum -c", weil
# das sha256sum von macOS die Prüfliste nicht von der Standardeingabe liest; ohne sha256sum hilft shasum.
sha256_ok() {
    local ist
    if command -v sha256sum >/dev/null 2>&1; then
        ist="$(sha256sum "$1" | cut -d' ' -f1)"
    else
        ist="$(shasum -a 256 "$1" | cut -d' ' -f1)"
    fi
    [ "$ist" = "$2" ]
}

# --- Systempakete ----------------------------------------------------------------------------
# Das Einzige, was nicht in den Projektordner passt. Installiert wird nur nach Rückfrage.
step "Systempakete prüfen (git, curl, make, tar)"
FEHLT=()
NOETIG="git curl make tar"
[ "$OS" = Linux ] && NOETIG="$NOETIG sha256sum"
for cmd in $NOETIG; do
    command -v "$cmd" >/dev/null 2>&1 || FEHLT+=("$cmd")
done
# Unter macOS zeigen git und make auch ohne Xcode-Kommandozeilenwerkzeuge auf Platzhalter, die nur ein
# Installationsfenster öffnen. Ob sie wirklich da sind, sagt xcode-select.
if [ "$OS" = Darwin ] && ! xcode-select -p >/dev/null 2>&1; then
    FEHLT+=(Xcode-Kommandozeilenwerkzeuge)
fi
if [ "${#FEHLT[@]}" -gt 0 ]; then
    PAKETE="${FEHLT[*]/sha256sum/coreutils}"
    echo "    Es fehlt: ${FEHLT[*]}"
    if [ "$OS" = Darwin ]; then
        fail "git, make und Co. bringen unter macOS die Kommandozeilenwerkzeuge von Xcode mit. Installieren mit
       xcode-select --install
und danach das Setup neu starten."
    elif command -v apt-get >/dev/null 2>&1; then
        BEFEHL="sudo apt-get install -y $PAKETE"
    elif command -v dnf >/dev/null 2>&1; then
        BEFEHL="sudo dnf install -y $PAKETE"
    elif command -v pacman >/dev/null 2>&1; then
        BEFEHL="sudo pacman -S --needed $PAKETE"
    else
        fail "Bitte mit der Paketverwaltung des Systems installieren: $PAKETE"
    fi
    if [ -t 0 ]; then
        printf '    Jetzt installieren mit "%s"? [j/N] ' "$BEFEHL"
        read -r antwort
        case "$antwort" in
            j|J|y|Y) $BEFEHL ;;
            *) fail "Ohne diese Pakete geht es nicht weiter. Installieren mit: $BEFEHL" ;;
        esac
    else
        fail "Bitte installieren und das Setup neu starten: $BEFEHL"
    fi
    for cmd in "${FEHLT[@]}"; do
        command -v "$cmd" >/dev/null 2>&1 || fail "$cmd fehlt nach der Installation immer noch."
    done
else
    echo "    alles da"
fi

# Nichts außerhalb des Projektordners ablegen: Werkzeuge, Python-Umgebung und pip-Cache in .idf
export IDF_TOOLS_PATH="$ROOT/.idf/tools"
export PIP_CACHE_DIR="$ROOT/.idf/cache/pip"
IDF_DIR="$ROOT/.idf/esp-idf"

# --- Python ----------------------------------------------------------------------------------
# Brauchbar ist ein Python im Bereich aus versions.env, das auch virtuelle Umgebungen anlegen kann
# (unter Debian/Ubuntu steckt das im Extrapaket python3-venv).
step "Python suchen ($PYTHON_MIN bis $PYTHON_MAX)"
PYCHECK="import sys, venv, ensurepip
lo = tuple(map(int, '$PYTHON_MIN'.split('.')))
hi = tuple(map(int, '$PYTHON_MAX'.split('.')))
sys.exit(0 if lo <= sys.version_info[:2] <= hi else 1)"
PY=""
for cand in "${PYTHON:-}" "$ROOT/.python/bin/python3" python3 python3.14 python3.13 python3.12 python3.11 python3.10; do
    [ -n "$cand" ] || continue
    command -v "$cand" >/dev/null 2>&1 || continue
    if "$cand" -c "$PYCHECK" 2>/dev/null; then PY="$(command -v "$cand")"; break; fi
done
if [ -z "$PY" ]; then
    PY_URL=""
    PY_SHA256=""
    if [ -n "$PLATTFORM" ]; then
        eval "PY_URL=\"\${PYTHON_STANDALONE_URL_$PLATTFORM:-}\" PY_SHA256=\"\${PYTHON_STANDALONE_SHA256_$PLATTFORM:-}\""
    fi
    [ -n "$PY_URL" ] || fail "Kein Python zwischen $PYTHON_MIN und $PYTHON_MAX gefunden. Bitte eins installieren (z. B. brew install python@3.13) und das Setup neu starten."
    echo "    keins gefunden, lade ein eigenständiges Python nach .python/ (rund 30 MB)"
    TMP="$ROOT/.python.part"
    rm -rf "$TMP" "$ROOT/.python"
    mkdir -p "$TMP"
    curl -fL --progress-bar -o "$TMP/python.tar.gz" "$PY_URL"
    sha256_ok "$TMP/python.tar.gz" "$PY_SHA256" \
        || { rm -rf "$TMP"; fail "Prüfsumme des Python-Pakets stimmt nicht: $PY_URL"; }
    tar -xzf "$TMP/python.tar.gz" -C "$TMP"
    mv "$TMP/python" "$ROOT/.python"
    rm -rf "$TMP"
    PY="$ROOT/.python/bin/python3"
    "$PY" -c "$PYCHECK" || fail "Das geladene Python läuft hier nicht: $PY"
fi
echo "    $PY ($("$PY" -c 'import platform; print(platform.python_version())'))"

# --- ESP-IDF ---------------------------------------------------------------------------------
step "ESP-IDF $IDF_VERSION"
if [ -d "$IDF_DIR/.git" ]; then
    cur="$(git -C "$IDF_DIR" describe --tags --exact-match 2>/dev/null || true)"
    if [ "$cur" = "$IDF_VERSION" ]; then
        echo "    schon da"
    else
        echo "    wechsle von ${cur:-unbekannt} auf $IDF_VERSION"
        git -C "$IDF_DIR" fetch --depth 1 origin tag "$IDF_VERSION"
        git -C "$IDF_DIR" checkout -q "$IDF_VERSION"
        git -C "$IDF_DIR" submodule update --init --recursive --depth 1
    fi
else
    mkdir -p "$ROOT/.idf"
    git clone --depth 1 --branch "$IDF_VERSION" --recursive --shallow-submodules \
        https://github.com/espressif/esp-idf.git "$IDF_DIR"
fi

# Statt install.sh (holt alle Werkzeuge für den Chip) nur die aus IDF_TOOLS. Was fehlt, meldet
# ESP-IDF beim Aktivieren nur noch als Warnung (tools/idf setzt IDF_SKIP_TOOLS_CHECK=1).
TOOLS="${IDF_TOOLS//,/ }"
step "ESP-IDF-Werkzeuge: $TOOLS"
# shellcheck disable=SC2086
IDF_PATH="$IDF_DIR" "$PY" "$IDF_DIR/tools/idf_tools.py" install --targets="$IDF_TARGET" $TOOLS
step "Python-Umgebung von ESP-IDF (enthält auch pyserial und pyelftools für txwprog.py)"
IDF_PATH="$IDF_DIR" "$PY" "$IDF_DIR/tools/idf_tools.py" install-python-env
# Pillow brauchen nur die Werkzeuge fürs Gehäuse (tools/cad, tools/render, tools/messblatt.py)
ENVPY="$(ls "$IDF_TOOLS_PATH"/python_env/idf*_env/bin/python 2>/dev/null | head -n 1 || true)"
[ -n "$ENVPY" ] || fail "Die Python-Umgebung von ESP-IDF ist nicht entstanden (.idf/tools/python_env)."
"$ENVPY" -c "import PIL" 2>/dev/null || "$ENVPY" -m pip install --quiet --disable-pip-version-check pillow

step "ESP-IDF aufräumen"
for d in "$IDF_TOOLS_PATH"/tools/*/; do
    [ -d "$d" ] || continue
    name="$(basename "$d")"
    case ",$IDF_TOOLS," in
        *",$name,"*) ;;
        *) echo "    entferne Werkzeug $name"; rm -rf "$d" ;;
    esac
done
# Die heruntergeladenen Archive und der pip-Cache werden nach der Installation nicht mehr gebraucht.
rm -rf "$IDF_TOOLS_PATH/dist" "$ROOT/.idf/cache/pip"

# --- Programmer: Firmware für den ESP32-C3 ---------------------------------------------------
# Der Quelltext liegt in src/programmer/. Flashen bleibt Handarbeit (tools/idf flash), weil dafür der
# C3 am USB hängen muss.
step "Programmer-Firmware für den ESP32-C3 bauen"
mkdir -p "$ROOT/build"
if "$ROOT/tools/idf" build > "$ROOT/build/programmer-build.log" 2>&1; then
    echo "    build/programmer/txw-prog.bin ($(wc -c < "$ROOT/build/programmer/txw-prog.bin" | tr -d ' ') Byte)"
else
    tail -n 40 "$ROOT/build/programmer-build.log" >&2
    fail "Die Programmer-Firmware ließ sich nicht bauen, das ganze Protokoll steht in build/programmer-build.log."
fi

# --- Flash-Algorithmus -----------------------------------------------------------------------
ALGO="$ROOT/extern/flashalgo/txw81x_algo.elf"
step "Taixin-Flash-Algorithmus"
if [ ! -f "$ALGO" ] || ! sha256_ok "$ALGO" "$FLASHALGO_SHA256"; then
    mkdir -p "$(dirname "$ALGO")"
    curl -fsSL -o "$ALGO.part" "$FLASHALGO_URL"
    sha256_ok "$ALGO.part" "$FLASHALGO_SHA256" \
        || { rm -f "$ALGO.part"; fail "Prüfsumme des Flash-Algorithmus stimmt nicht: $FLASHALGO_URL"; }
    mv "$ALGO.part" "$ALGO"
fi
echo "    ${ALGO#"$ROOT"/} (Prüfsumme ok)"

# --- Kamera-Firmware: Taixin-SDK mit C-SKY-GCC -----------------------------------------------
# tools/fw --sdk holt das SDK, packt den Compiler aus und spielt unseren Patch ein, baut aber nicht.
# Außer unter Linux x86_64 geschieht das in einem Linux-Container (tools/linux), dafür muss Docker laufen.
step "Taixin-SDK OpenTXW81X mit C-SKY-GCC (${EFW_SDK_REF:0:7}) für die Kamera-Firmware"
SDK_FEHLT=""
if [ "$PLATTFORM" != LINUX_X86_64 ] && ! command -v docker >/dev/null 2>&1; then
    SDK_FEHLT="docker fehlt"
elif [ "$PLATTFORM" != LINUX_X86_64 ] && ! docker info >/dev/null 2>&1; then
    SDK_FEHLT="docker ist da, aber kein Docker-Dienst läuft"
fi
if [ -z "$SDK_FEHLT" ]; then
    [ "$PLATTFORM" = LINUX_X86_64 ] || echo "    im Linux-Container (tools/linux)"
    "$ROOT/tools/fw" --sdk 2>&1 | sed 's/^/    /'
else
    echo "    übersprungen: $SDK_FEHLT. Den C-SKY-GCC gibt es nur für Linux x86_64, hier läuft er in einem"
    echo "    Linux-Container. OrbStack installieren und starten (brew install --cask orbstack), dann ./setup.sh"
    echo "    noch einmal; alles andere ist dann schon da."
fi

# --- SolidCraft: 3D-CAD für das Gehäuse ------------------------------------------------------
# Nur nötig, wenn man das Gehäuse ändern will; die Druckdateien liegen fertig in cad/druck/.
# Das AppImage lädt man selbst; tools/solidcraft entpackt es nach .solidcraft/app (kein FUSE nötig).
step "SolidCraft für das Gehäuse (nur zum Ändern nötig)"
if [ "$OS" != Linux ]; then
    echo "    übersprungen: SolidCraft gibt es nur als Linux-AppImage. Die Druckdateien liegen fertig in cad/druck/."
elif sc="$("$ROOT/tools/solidcraft" --version 2>&1)"; then
    echo "    $(echo "$sc" | tail -n 1), entpackt in .solidcraft/app"
else
    echo "    übersprungen: $(echo "$sc" | head -n 1)"
    echo "    Sobald das AppImage da ist, entpackt es der erste Aufruf von tools/solidcraft."
fi

# --- Fertig ----------------------------------------------------------------------------------
step "Fertig. Belegt: .idf $(du -sh "$ROOT/.idf" | cut -f1), extern $(du -sh "$ROOT/extern" 2>/dev/null | cut -f1)"
echo "    Programmer auf den C3 flashen:   tools/idf flash"
echo "    Kamera ansprechen:               tools/txw id"
echo "    Original-Firmware sichern:       tools/txw dump lokal/dumps/stock1.bin"
if [ -z "$SDK_FEHLT" ]; then
    echo "    Kamera-Firmware bauen:           tools/fw"
else
    echo "    Kamera-Firmware bauen:           erst Docker einrichten und ./setup.sh noch einmal (siehe oben)"
fi
[ "$OS" = Linux ] && echo "    Gehäuse neu rechnen:             tools/cad (Maße in cad/gehaeuse.py)"
if [ "$OS" = Linux ] && ! id -nG | tr ' ' '\n' | grep -qx dialout; then
    echo
    echo "    Hinweis: Zum Flashen braucht dein Benutzer Zugriff auf die serielle Schnittstelle:"
    echo "             sudo usermod -aG dialout \"\$USER\"   (danach ab- und wieder anmelden)"
fi
