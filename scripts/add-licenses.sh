#!/usr/bin/env bash
# Puts the license texts into a folder that is about to be packed: LICENSE.txt (whose it is, where the source code is, the
# AGPL) and THIRD-PARTY-LICENSES.txt. Every package needs both. build-windows.ps1 does the same in PowerShell.
#
#   scripts/add-licenses.sh <folder> "ST Sat 0.3.4" <plug-in's repo folder, or a link> [...]
#
# A repo folder becomes a link to the very commit that is built; this shell's own is always added.
set -euo pipefail

[[ $# -ge 3 && -d "$1" ]] || { echo "usage: $0 <folder> <name and version> <repo folder or link> ..." >&2; exit 1; }
SHELL_DIR="$(cd "$(dirname "$0")/.." && pwd)"
STAGE="$1"; NAME="$2"; shift 2

link() { # repo folder -> https://github.com/<owner>/<repo>/tree/<commit>
    local url commit
    if [[ ! -e "$1/.git" && "$(basename "$1")" == "$(basename "${GITHUB_REPOSITORY:-/}")" ]]; then
        # GitHub's checkout has no .git when the machine had no git yet (the Linux workflow's container)
        url="$GITHUB_SERVER_URL/$GITHUB_REPOSITORY"; commit="$GITHUB_SHA"
    else
        url="$(git -C "$1" remote get-url origin)" && commit="$(git -C "$1" rev-parse HEAD)" || return 1
    fi
    url="$(sed -E 's#^git@github\.com:#https://github.com/#; s#^https://[^@/]*@#https://#; s#\.git$##' <<< "$url")"
    [[ "$url" == https://* && -n "$commit" ]] || return 1
    echo "$url/tree/$commit"
}

{
    while IFS= read -r line; do
        case "$line" in
            @PRODUCT@) echo "$NAME" ;;
            @SOURCE@)
                for source in "$@" "$SHELL_DIR"; do
                    url="$source"
                    if [[ -d "$source" ]]; then url="$(link "$source")" || { echo "no source link for $source" >&2; exit 1; }; fi
                    echo "  $url"
                done ;;
            *) echo "$line" ;;
        esac
    done < "$SHELL_DIR/resources/licenses/PACKAGE.txt"
    cat "$SHELL_DIR/LICENSE"
} > "$STAGE/LICENSE.txt"
cp "$SHELL_DIR/resources/licenses/THIRD-PARTY-LICENSES.txt" "$STAGE/"
