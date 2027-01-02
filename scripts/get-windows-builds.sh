#!/usr/bin/env bash
# Collects the newest Windows builds of every ST plug-in from GitHub Actions into one folder to install from.
#
#   scripts/get-windows-builds.sh                   # newest passing build of main
#   scripts/get-windows-builds.sh --branch <name>   # ... of a branch (plug-ins without it use main)
#   scripts/get-windows-builds.sh --released        # the files of each plug-in's latest release instead (what the bundle uses)
#   scripts/get-windows-builds.sh --only "st-sat st-eq"
#
# Result: dist/ST Plugins Windows/ (Install.cmd, the .vst3s, the standalone programs) and the same as a .zip.
# Copy it into a Windows PC or VM and double-click Install.cmd. See docs/WINDOWS.md. Needs `gh` (signed in).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OWNER="${ST_GITHUB_OWNER:-davidstokarski}"
PLUGINS="st-eq st-sat st-dc st-comp st-split st-sample st-master st-mb st-vox st-dn st-ag st-synth st-guitar st-bass st-trust st-rider"
BRANCH=main; RELEASED=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --branch) BRANCH="$2"; shift 2 ;;
        --only) PLUGINS="$2"; shift 2 ;;
        --released) RELEASED=1; shift ;;
        *) echo "unknown option $1" >&2; exit 1 ;;
    esac
done

NAME="ST Plugins Windows"
STAGE="$ROOT/dist/$NAME"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$ROOT/dist"
rm -rf "$STAGE"
mkdir -p "$STAGE/Standalone programs"

newest() { # repo branch -> id of the newest passing run
    gh run list -R "$OWNER/$1" -w Windows -b "$2" -s success -L 1 --json databaseId --jq '.[0].databaseId // empty' 2>/dev/null || true
}

fetch() { # one plug-in, in its own folder
    local p="$1" id
    if [[ $RELEASED -eq 1 ]]; then
        gh release download -R "$OWNER/$p" -p "*[0-9]-Windows.zip" -D "$TMP/$p" || { echo "$p: no Windows file on its latest release" > "$TMP/$p.missing"; return; }
    else
        id="$(newest "$p" "$BRANCH")"
        [[ -z "$id" && "$BRANCH" != main ]] && id="$(newest "$p" main)"
        if [[ -z "$id" ]]; then echo "$p: no passing Windows build" > "$TMP/$p.missing"; return; fi
        gh run download "$id" -R "$OWNER/$p" -n windows-vst3 -D "$TMP/$p"
    fi
    (cd "$TMP/$p" && for z in *.zip; do ditto -x -k "$z" .; done)
}
for p in $PLUGINS; do fetch "$p" & done
wait

for p in $PLUGINS; do
    [[ -d "$TMP/$p" ]] || continue
    for dir in "$TMP/$p"/ST*/; do
        echo "  $(basename "$dir")"
        cp -R "$dir"*.vst3 "$STAGE/"
        cp "$dir"*.exe "$STAGE/Standalone programs/"
        [[ -d "$dir/Helpers" ]] && cp -R "$dir/Helpers" "$STAGE/Standalone programs/"
    done
done
cp "$ROOT/resources/windows/Install.cmd" "$STAGE/"
SOURCES=()   # of released builds: the source of exactly that version
for p in $PLUGINS; do
    link="https://github.com/$OWNER/$p"
    if [[ $RELEASED -eq 1 ]]; then link="$link/tree/$(gh release view -R "$OWNER/$p" --json tagName --jq .tagName)"; fi
    SOURCES+=("$link")
done
"$ROOT/scripts/add-licenses.sh" "$STAGE" "The ST plug-ins" "${SOURCES[@]}"
cat "$TMP"/*.missing 2>/dev/null || true

(cd "$ROOT/dist" && rm -f ST-Plugins-Windows.zip && ditto -c -k --norsrc --noextattr --noqtn --keepParent "$NAME" ST-Plugins-Windows.zip)
echo "$STAGE"
ls -lh "$ROOT/dist/ST-Plugins-Windows.zip" | awk '{print $5, $9, $10, $11}'
! ls "$TMP"/*.missing > /dev/null 2>&1
