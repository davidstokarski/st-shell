#!/usr/bin/env bash
# Adds the Linux builds to plug-ins' existing GitHub releases. The Linux side of release-windows.sh, used the same way.
#
#   scripts/release-linux.sh st-sat [st-eq ...]
#   scripts/release-linux.sh --dry-run st-sat
#   scripts/release-linux.sh --ref main st-sat    # the newest commit of main instead of the release's own commit
#   scripts/release-linux.sh --bundle             # the public plug-ins in one archive, onto st-shell's latest bundle release
#
# For each repo: takes the archive that the Linux workflow built and tested for the release's own commit, and uploads it
# as <Slug>-<version>-Linux.tar.gz and <Slug>-Linux.tar.gz (the stable name for download links). With --ref, the version
# must still be the release's.
set -euo pipefail

OWNER="${ST_GITHUB_OWNER:-davidstokarski}"
PUBLIC="st-eq st-sat st-dc st-comp st-split st-sample st-master st-mb st-vox st-dn st-ag st-synth st-guitar st-bass st-trust st-rider"
DRY=0; REF=""; BUNDLE=0
while [[ "${1:-}" == --* ]]; do
    case "$1" in
        --dry-run) DRY=1; shift ;;
        --ref) REF="$2"; shift 2 ;;
        --bundle) BUNDLE=1; shift ;;
        *) echo "unknown option $1" >&2; exit 1 ;;
    esac
done
[[ $# -gt 0 || $BUNDLE -eq 1 ]] || { echo "usage: $0 [--dry-run] [--ref <branch>] [--bundle] <repo> ..." >&2; exit 1; }
TMP="$(mktemp -d)"
trap 'rm -rf "${TMP:?}"' EXIT

for repo in "$@"; do
    tag="$(gh release view -R "$OWNER/$repo" --json tagName --jq .tagName)"
    sha="$(gh api "repos/$OWNER/$repo/commits/${REF:-$tag}" --jq .sha)"
    run="$(gh run list -R "$OWNER/$repo" -w Linux -c "$sha" -s success -L 1 --json databaseId --jq '.[0].databaseId // empty')"
    if [[ -z "$run" ]]; then
        echo "$repo $tag: no passing Linux run for ${sha:0:7} (gh workflow run Linux -R $OWNER/$repo --ref ${REF:-$tag})" >&2
        exit 1
    fi
    gh run download "$run" -R "$OWNER/$repo" -n linux-vst3 -D "$TMP/$repo"
    archive="$(ls "$TMP/$repo"/*-"${tag#v}"-Linux.tar.gz)"
    stable="${archive%-"${tag#v}"-Linux.tar.gz}-Linux.tar.gz"
    cp "$archive" "$stable"
    echo "==> $repo $tag: $(basename "$archive"), $(basename "$stable")"
    [[ $DRY -eq 1 ]] || gh release upload "$tag" "$archive" "$stable" -R "$OWNER/$repo" --clobber
done

if [[ $BUNDLE -eq 1 ]]; then
    root="$(cd "$(dirname "$0")/.." && pwd)"
    tag="$(gh release view -R "$OWNER/st-shell" --json tagName --jq .tagName)"
    "$root/scripts/get-linux-builds.sh" --released --only "$PUBLIC"
    stable="$root/dist/ST-Plugins-Linux.tar.gz"
    n="$(tar -tzf "$stable" | grep -c '\.vst3/$')"
    [[ "$n" == "$(wc -w <<< "$PUBLIC" | tr -d ' ')" ]] || { echo "bundle has $n plug-ins, expected: $PUBLIC" >&2; exit 1; }
    dated="$root/dist/ST-Plugins-${tag#bundle-}-Linux.tar.gz"
    cp "$stable" "$dated"
    echo "==> st-shell $tag: $(basename "$dated"), $(basename "$stable")"
    [[ $DRY -eq 1 ]] || gh release upload "$tag" "$dated" "$stable" -R "$OWNER/st-shell" --clobber
fi
