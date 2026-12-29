#!/usr/bin/env bash
# Builds the web installer site in $1 with the full image of every GitHub release.
# The images must be on the same site as the page: release downloads have no CORS headers.
# Needs gh (with GH_TOKEN in CI) and jq. Run from the repository root.
set -euo pipefail

out=${1:?usage: flasher/build-site.sh OUTDIR}
repo=${GITHUB_REPOSITORY:-poolski/xiao-wled-audio-sync}

rm -rf "$out"
mkdir -p "$out"
cp flasher/index.html "$out/"

# Newest first, without drafts.
tags=$(gh release list --repo "$repo" --exclude-drafts --limit 100 --json tagName --jq '.[].tagName')
versions=()
for tag in $tags; do
  mkdir -p "$out/$tag"
  if ! gh release download "$tag" --repo "$repo" --pattern '*-full.bin' --dir "$out/$tag"; then
    echo "skip $tag: no full image" >&2
    rm -rf "${out:?}/$tag"
    continue
  fi
  mv "$out/$tag"/*-full.bin "$out/$tag/xiao-audio-sync-full.bin"
  jq --arg v "$tag" '.version = $v' flasher/manifest.json > "$out/$tag/manifest.json"
  versions+=("$tag")
done

if [ ${#versions[@]} -eq 0 ]; then
  echo "no release has a full image" >&2
  exit 1
fi
printf '%s\n' "${versions[@]}" | jq -R . | jq -s . > "$out/versions.json"
ls -R "$out"
