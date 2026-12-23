#!/bin/bash
# Makes the installers beside the repository. Run in an MSYS2 UCRT64 shell after the
# programs and the VCV module (make dist in vcv/) are built.
#   Noodles-Setup-<version>.exe          the public one: no scripts, ever
#   Noodles-Setup-<version>-friends.exe  only with SCRIPTS=<a dust/code folder>: offers those
#                                        scripts as an extra to tick. Not for publishing.
# sc3-plugins (beside norns-home's scripts) goes in both, as on a norns.
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
top="$(dirname "$repo")"

NOZIP=1 "$repo/windows/make-package.sh"

# the number the window shows in its corner
version="$(sed -n 's/^#define NOODLES_VERSION "\(.*\)"/\1/p' "$repo/matron/src/platform/macos/device_skin.h")"
args=("-DVERSION=$version" "-DPKG=$(cygpath -w "$top/package/Noodles")" "-DVCV=$(cygpath -w "$repo/vcv/dist/Noodles")"
    "-DSC3=$(cygpath -w "$top/norns-home/dust/plugins/sc3-plugins")")

cd "$repo/windows"
public="$top/Noodles-Setup-$version.exe"
echo "== installer (public)"
makensis -V2 "${args[@]}" "-DOUT=$(cygpath -w "$public")" installer.nsi
du -sh "$public"
if [ -n "${SCRIPTS:-}" ]; then
    friends="$top/Noodles-Setup-$version-friends.exe"
    echo "== installer (friends, with scripts)"
    makensis -V2 "${args[@]}" "-DSCRIPTS=$(cygpath -w "$SCRIPTS")" "-DOUT=$(cygpath -w "$friends")" installer.nsi
    du -sh "$friends"
fi
