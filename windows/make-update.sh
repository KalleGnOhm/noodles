#!/bin/bash
# Makes Noodles-Update.exe beside the repository, to put over an installed Noodles. Run as
# make-installer.sh is: in an MSYS2 UCRT64 shell, with the programs and the VCV module built
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
top="$(dirname "$repo")"

NOZIP=1 "$repo/windows/make-package.sh"

echo "== update"
cd "$repo/windows"
makensis -V2 "-DPKG=$(cygpath -w "$top/package/Noodles")" "-DVCV=$(cygpath -w "$repo/vcv/dist/Noodles")" \
    "-DOUT=$(cygpath -w "$top/Noodles-Update.exe")" update.nsi
du -sh "$top/Noodles-Update.exe"
