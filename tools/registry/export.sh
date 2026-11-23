#!/usr/bin/env bash
# Writes this project's entry into a clone of the Seeed Sticky Playground registry (decision D42):
#   <registry>/firmwares/inkpulse/firmware.json, README.md   from tools/registry/
#   <registry>/firmwares/inkpulse/assets/preview.jpg         from tools/registry/preview.jpg (a real photo of the Sticky)
#   <registry>/firmwares/inkpulse/source/                     LICENSE, README.md, src/, targets/sticky/ at <ref>,
#                                                             plus LICENSE in targets/sticky/ (the validator wants it)
# Usage: tools/registry/export.sh <registry-clone> [<ref>, default v<version> if tagged, else HEAD]
# Then, in the registry clone: npm ci && npm test && npm run validate
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
here="$root/tools/registry"
reg="${1:?usage: $0 <registry-clone> [ref]}"
[[ -d "$reg/firmwares" ]] || { echo "$reg: not a registry clone (no firmwares/)" >&2; exit 1; }

ver="$(tr -d '[:space:]' < "$root/targets/sticky/version.txt")"
if [[ $# -ge 2 ]]; then
    ref="$2"
elif git -C "$root" rev-parse -q --verify "refs/tags/v$ver" >/dev/null; then
    ref="v$ver"
else
    ref=HEAD
    echo "warning: no tag v$ver; exporting HEAD" >&2
fi
[[ "$ref" != HEAD || -z "$(git -C "$root" status --porcelain)" ]] ||
    echo "warning: uncommitted changes are not exported (source comes from $ref)" >&2

ref_ver="$(git -C "$root" show "$ref:targets/sticky/version.txt" | tr -d '[:space:]')"
newest="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["flash"]["versions"][0]["version"])' "$here/firmware.json")"
[[ "$ref_ver" == "$newest" ]] ||
    { echo "version.txt at $ref is $ref_ver but firmware.json's newest version is $newest" >&2; exit 1; }

dest="$reg/firmwares/inkpulse"
rm -rf "$dest/source"
mkdir -p "$dest/source" "$dest/assets"
git -C "$root" archive "$ref" LICENSE README.md src targets/sticky | tar -x -C "$dest/source"
cp "$dest/source/LICENSE" "$dest/source/targets/sticky/LICENSE"
cp "$here/firmware.json" "$here/README.md" "$dest/"
if [[ -f "$here/preview.jpg" ]]; then
    cp "$here/preview.jpg" "$dest/assets/preview.jpg"
else
    echo "warning: tools/registry/preview.jpg is missing; the validator needs assets/preview.jpg" >&2
fi
grep -q "TODO" "$dest/README.md" && echo "warning: README.md still has TODOs (device test record)" >&2

echo "Exported $ref ($ref_ver) to $dest"
