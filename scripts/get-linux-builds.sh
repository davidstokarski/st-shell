#!/usr/bin/env bash
# Collects the newest Linux builds of every ST plug-in from GitHub Actions into one archive to install from.
#
#   scripts/get-linux-builds.sh                   # newest passing build of main
#   scripts/get-linux-builds.sh --branch <name>   # ... of a branch (plug-ins without it use main)
#   scripts/get-linux-builds.sh --released        # the files of each plug-in's latest release instead (what the bundle uses)
#   scripts/get-linux-builds.sh --only "st-sat st-eq"
#
# Result: dist/ST-Plugins-Linux.tar.gz ("ST Plugins Linux/": install.sh, the .vst3s, the standalone programs). Unpack it on
# a Linux PC and run ./install.sh. See docs/LINUX.md. Needs `gh` (signed in).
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

NAME="ST Plugins Linux"
TMP="$(mktemp -d)"
trap 'rm -rf "${TMP:?}"' EXIT
STAGE="$TMP/stage/$NAME"
mkdir -p "$ROOT/dist" "$STAGE/Standalone programs"

newest() { # repo branch -> id of the newest passing run
    gh run list -R "$OWNER/$1" -w Linux -b "$2" -s success -L 1 --json databaseId --jq '.[0].databaseId // empty' 2>/dev/null || true
}

fetch() { # one plug-in, in its own folder
    local p="$1" id
    if [[ $RELEASED -eq 1 ]]; then
        gh release download -R "$OWNER/$p" -p "*[0-9]-Linux.tar.gz" -D "$TMP/$p" || { echo "$p: no Linux file on its latest release" > "$TMP/$p.missing"; return; }
    else
        id="$(newest "$p" "$BRANCH")"
        [[ -z "$id" && "$BRANCH" != main ]] && id="$(newest "$p" main)"
        if [[ -z "$id" ]]; then echo "$p: no passing Linux build" > "$TMP/$p.missing"; return; fi
        gh run download "$id" -R "$OWNER/$p" -n linux-vst3 -D "$TMP/$p"
    fi
    tar -xzf "$TMP/$p"/*.tar.gz -C "$TMP/$p"
}
for p in $PLUGINS; do fetch "$p" & done
wait

for p in $PLUGINS; do
    for dir in "$TMP/$p"/ST*/; do
        [[ -d "$dir" ]] || continue
        echo "  $(basename "$dir")"
        cp -R "$dir"*.vst3 "$STAGE/"
        find "$dir" -maxdepth 1 -type f -name 'ST *' -exec cp {} "$STAGE/Standalone programs/" \;
        if [[ -d "$dir/Helpers" ]]; then cp -R "$dir/Helpers" "$STAGE/Standalone programs/"; fi
    done
done
install -m 755 "$ROOT/resources/linux/install.sh" "$STAGE/install.sh"
SOURCES=()   # of released builds: the source of exactly that version
for p in $PLUGINS; do
    link="https://github.com/$OWNER/$p"
    if [[ $RELEASED -eq 1 ]]; then link="$link/tree/$(gh release view -R "$OWNER/$p" --json tagName --jq .tagName)"; fi
    SOURCES+=("$link")
done
"$ROOT/scripts/add-licenses.sh" "$STAGE" "The ST plug-ins" "${SOURCES[@]}"
cat "$TMP"/*.missing 2>/dev/null || true

# (macOS' tar would otherwise add its own "._" files)
COPYFILE_DISABLE=1 tar -C "$TMP/stage" -czf "$ROOT/dist/ST-Plugins-Linux.tar.gz" "$NAME"
ls -lh "$ROOT/dist/ST-Plugins-Linux.tar.gz" | awk '{print $5, $9}'
! ls "$TMP"/*.missing > /dev/null 2>&1
