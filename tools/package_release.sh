#!/usr/bin/env bash
# Builds the release firmware (both games, -DINKPULSE_APP=game) in a fresh build directory and packages it:
#   dist/inkpulse-<version>-merged.bin   one image written at offset 0x0 (bootloader, partition table, app)
#   dist/inkpulse-<version>-SHA256SUMS
# The version comes from targets/sticky/version.txt (ESP-IDF reads it as the app version).
# Activate ESP-IDF v6.1 first. Usage: tools/package_release.sh
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
proj="$root/targets/sticky"
build="$proj/build-release"
dist="$root/dist"

# The activate script makes idf.py a shell function, which a script does not inherit: call idf.py through its Python.
[[ -n "${IDF_PATH:-}" && -n "${IDF_PYTHON_ENV_PATH:-}" ]] || { echo "ESP-IDF is not active: activate ESP-IDF v6.1 first" >&2; exit 1; }
idf() { "$IDF_PYTHON_ENV_PATH/bin/python" "$IDF_PATH/tools/idf.py" "$@"; }

ver="$(tr -d '[:space:]' < "$proj/version.txt")"
[[ "$ver" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "version.txt: '$ver' is not X.Y.Z" >&2; exit 1; }

if [[ -n "$(git -C "$root" status --porcelain)" ]]; then
    echo "warning: the working tree has uncommitted changes; this package will not match a commit" >&2
fi
if ! git -C "$root" tag --points-at HEAD | grep -qx "v$ver"; then
    echo "warning: HEAD is not tagged v$ver" >&2
fi

rm -rf "$build"
idf -C "$proj" -B "$build" -DINKPULSE_APP=game build
built_ver="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["project_version"])' "$build/project_description.json")"
[[ "$built_ver" == "$ver" ]] || { echo "built app version '$built_ver' differs from version.txt '$ver'" >&2; exit 1; }

mkdir -p "$dist"
out="$dist/inkpulse-$ver-merged.bin"
idf -C "$proj" -B "$build" merge-bin -o "$out"
(cd "$dist" && shasum -a 256 "$(basename "$out")" > "inkpulse-$ver-SHA256SUMS")

echo
echo "Packaged $ver:"
ls -l "$out"
cat "$dist/inkpulse-$ver-SHA256SUMS"
