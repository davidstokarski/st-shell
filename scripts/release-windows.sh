#!/usr/bin/env bash
# Adds the Windows builds to plug-ins' existing GitHub releases. Run after a plug-in's own scripts/release.sh (macOS).
#
#   scripts/release-windows.sh st-sat [st-eq ...]
#   scripts/release-windows.sh --dry-run st-sat
#
# For each repo: takes the zip that the Windows workflow built and tested for the release's own commit, and uploads it
# as <Slug>-<version>-Windows.zip and <Slug>-Windows.zip (the stable name for download links).
set -euo pipefail

OWNER="${ST_GITHUB_OWNER:-davidstokarski}"
DRY=0
[[ "${1:-}" == "--dry-run" ]] && { DRY=1; shift; }
[[ $# -gt 0 ]] || { echo "usage: $0 [--dry-run] <repo> ..." >&2; exit 1; }
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

for repo in "$@"; do
    tag="$(gh release view -R "$OWNER/$repo" --json tagName --jq .tagName)"
    sha="$(gh api "repos/$OWNER/$repo/commits/$tag" --jq .sha)"
    run="$(gh run list -R "$OWNER/$repo" -w Windows -c "$sha" -s success -L 1 --json databaseId --jq '.[0].databaseId // empty')"
    if [[ -z "$run" ]]; then
        echo "$repo $tag: no passing Windows run for ${sha:0:7} (gh workflow run Windows -R $OWNER/$repo --ref $tag)" >&2
        exit 1
    fi
    gh run download "$run" -R "$OWNER/$repo" -n windows-vst3 -D "$TMP/$repo"
    zip="$(ls "$TMP/$repo"/*-"${tag#v}"-Windows.zip)"
    stable="${zip%-"${tag#v}"-Windows.zip}-Windows.zip"
    cp "$zip" "$stable"
    echo "==> $repo $tag: $(basename "$zip"), $(basename "$stable")"
    [[ $DRY -eq 1 ]] || gh release upload "$tag" "$zip" "$stable" -R "$OWNER/$repo" --clobber
done
