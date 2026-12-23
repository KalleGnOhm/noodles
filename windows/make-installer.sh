#!/bin/bash
# Makes Noodles-Setup.exe beside the repository. Run in an MSYS2 UCRT64 shell after the
# programs and the VCV module (make dist in vcv/) are built. SCRIPTS=<a dust/code folder>
# offers those scripts as an extra to tick; without it none go in.
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
top="$(dirname "$repo")"

NOZIP=1 "$repo/windows/make-package.sh"

# the number the window shows in its corner
version="$(sed -n 's/^#define NOODLES_VERSION "\(.*\)"/\1/p' "$repo/matron/src/platform/macos/device_skin.h")"
args=("-DVERSION=$version" "-DPKG=$(cygpath -w "$top/package/Noodles")" "-DVCV=$(cygpath -w "$repo/vcv/dist/Noodles")"
    "-DOUT=$(cygpath -w "$top/Noodles-Setup-$version.exe")")
if [ -n "${SCRIPTS:-}" ]; then args+=("-DSCRIPTS=$(cygpath -w "$SCRIPTS")"); fi

echo "== installer"
cd "$repo/windows"
makensis -V2 "${args[@]}" installer.nsi
du -sh "$top/Noodles-Setup-$version.exe"
