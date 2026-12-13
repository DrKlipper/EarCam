#!/usr/bin/env bash
# EarCam: alles löschen, was nicht aus dem Repository kommt
#
# Entfernt, was setup.sh und die Skripte in tools/ geholt oder gebaut haben: .idf/, .python/,
# .solidcraft/, extern/, build/ und einzelne erzeugte Dateien. Genau genommen alles, was Git laut
# .gitignore ignoriert. Immer stehen bleiben der Ordner lokal/ (Sicherungen der Original-Firmware,
# Mitschnitte) und neue Dateien, die noch nicht in Git sind. Danach holt ./setup.sh alles wieder.
#
#   ./clean.sh            zeigt, was gelöscht wird, und fragt nach
#   ./clean.sh --ja       löscht ohne Rückfrage
#   ./clean.sh --zeigen   zeigt nur an und löscht nichts
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
cd "$ROOT"

MODUS=fragen
case "${1:-}" in
    "") ;;
    --ja) MODUS=ja ;;
    --zeigen) MODUS=zeigen ;;
    -h|--help) sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unbekannte Option: $1 (siehe ./clean.sh --help)" >&2; exit 2 ;;
esac

# Was wegkommt: mit Git alles Ignorierte. Ohne Git (als ZIP geladen, oder der Ordner steckt in einem
# anderen Repository) die feste Liste dessen, was setup.sh und die Skripte in tools/ anlegen.
KANDIDATEN=()
NEU=()
if command -v git >/dev/null 2>&1 && [ "$(git rev-parse --show-toplevel 2>/dev/null || true)" = "$ROOT" ]; then
    # Zeilenweise statt mit mapfile: Das fehlt der Bash 3.2 von macOS
    while IFS= read -r -d '' p; do KANDIDATEN+=("$p"); done \
        < <(git ls-files -z --others --ignored --exclude-standard --directory)
    while IFS= read -r -d '' p; do NEU+=("$p"); done < <(git ls-files -z --others --exclude-standard --directory)
else
    for p in .idf .python .solidcraft extern build src/programmer/sdkconfig src/programmer/sdkconfig.old \
             src/programmer/managed_components src/programmer/build; do
        [ -e "$p" ] && KANDIDATEN+=("$p")
    done
fi

# lokal/ bleibt, was auch immer in der Liste steht. Dazu ein Netz gegen Pfade, die aus dem Ordner zeigen.
WEG=()
for p in ${KANDIDATEN[@]+"${KANDIDATEN[@]}"}; do
    p="${p%/}"
    case "$p" in
        ""|.|..|/*|../*|*/../*|*/..) echo "Übersprungen, unerwarteter Pfad: $p" >&2; continue ;;
        lokal|lokal/*) continue ;;
    esac
    [ -e "$p" ] || [ -L "$p" ] || continue
    WEG+=("$p")
done

if [ "${#WEG[@]}" -eq 0 ]; then
    echo "Nichts zu löschen: Im Ordner liegt nur, was aus dem Repository kommt, und lokal/."
    exit 0
fi

echo "Wird gelöscht:"
for p in "${WEG[@]}"; do
    printf '  %6s  %s\n' "$(du -sh -- "$p" 2>/dev/null | cut -f1)" "$p"
done
echo "Bleibt:"
[ -d lokal ] && printf '  %6s  %s\n' "$(du -sh lokal 2>/dev/null | cut -f1)" "lokal/"
for p in ${NEU[@]+"${NEU[@]}"}; do
    printf '  %6s  %s  (neu, noch nicht in Git)\n' "$(du -sh -- "$p" 2>/dev/null | cut -f1)" "$p"
done
echo "          und alles, was im Repository liegt"

if [ "$MODUS" = zeigen ]; then
    exit 0
fi
if [ "$MODUS" = fragen ]; then
    [ -t 0 ] || { echo "Keine Eingabe möglich. Zum Löschen ohne Rückfrage: ./clean.sh --ja" >&2; exit 1; }
    printf 'Wirklich löschen? [j/N] '
    read -r antwort
    case "$antwort" in
        j|J|y|Y) ;;
        *) echo "Nichts gelöscht."; exit 0 ;;
    esac
fi

VORHER="$(du -sk . 2>/dev/null | cut -f1)"
for p in "${WEG[@]}"; do
    rm -rf -- "$p"
done
NACHHER="$(du -sk . 2>/dev/null | cut -f1)"
echo "Gelöscht: ${#WEG[@]} Einträge, $(( (VORHER - NACHHER) / 1024 )) MB frei geworden."
echo "Wieder einrichten: ./setup.sh"
