#!/bin/bash
# Makes a self-contained copy of Noodles for another PC: package/Noodles beside the
# repository, and Noodles-Windows.zip. Run in an MSYS2 UCRT64 shell after everything is
# built. No scripts, data or settings of this PC go in, except the small dawtest script.
set -euo pipefail
command -v git >/dev/null || PATH="$PATH:$(cygpath -u "${GITDIR:-L:\\Git\\cmd}")" # git for Windows, not an MSYS2 package here
repo="$(cd "$(dirname "$0")/.." && pwd)"
top="$(dirname "$repo")"
out="$top/package/Noodles"
sc="${SUPERCOLLIDER:-/j/SuperCollieder}"
jack="${JACKDIR:-/c/Program Files/JACK2}"
libjack=/c/Windows/libjack64.dll
redist="$(ls -d "/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Redist/MSVC/"*/x64/Microsoft.VC143.CRT | tail -1)"

rm -rf "$top/package"
mkdir -p "$out"

echo "== source and norns"
cd "$repo"
{ git ls-files --recurse-submodules; git ls-files --others --exclude-standard; } | sort -u |
    while IFS= read -r f; do
        if [ -f "$f" ]; then
            mkdir -p "$out/noodles/$(dirname "$f")"
            cp "$f" "$out/noodles/$f"
        fi
    done

echo "== programs"
b="$out/noodles/build-windows"
s="$out/deps-win/build-msvc/server/scsynth"
mkdir -p "$b" "$s" "$out/vst3"
cp build-windows/{Noodles,ws-wrapper,daw-bridge}.exe "$b/"
# their MSYS2 libraries; SDL2 loads SDL3 itself, which ldd cannot see
for exe in "$b"/*.exe; do ldd "$exe" | awk '$3 ~ /^\/ucrt64\// {print $3}'; done | sort -u | xargs -I{} cp {} "$b/"
cp /ucrt64/bin/SDL3.dll "$libjack" "$b/"
cp ../deps-win/build-msvc/server/scsynth/{scsynth.exe,sndfile.dll,libfftw3f-3.dll} "$s/"
cp "$sc"/{vorbisenc,vorbis,ogg,FLAC,opus,mpg123,libmp3lame}.dll "$s/" # what sndfile.dll needs
cp "$libjack" "$redist"/{vcruntime140.dll,vcruntime140_1.dll,msvcp140.dll} "$s/"
cp -r build-windows/Noodles.vst3 "$out/vst3/"
cp "build-windows/launcher/Noodles.exe" "$out/"
cp "windows/Install plugin.cmd" "$out/"

echo "== audio server"
j="$out/runtime/jack"
mkdir -p "$j/tools"
cp "$jack"/{jackd.exe,libjackserver64.dll} "$libjack" "$j/"
cp -r "$jack/jack" "$j/"
cp "$jack"/tools/{jack_lsp,jack_connect}.exe "$libjack" "$j/tools/" # run.ps1 uses lsp, Crone.sc connect

echo "== SuperCollider"
cp -r "$sc" "$out/runtime/supercollider"
rm -rf "$out/runtime/supercollider/"{HelpSource,translations,unins*}

echo "== shell for norns' system commands"
m="$out/runtime/msys/usr/bin"
mkdir -p "$m" "$out/runtime/msys/tmp"
tools="bash sh ls cp mv rm mkdir rmdir cat head tail wc sort uniq tr cut date df du sleep touch basename dirname env printf grep sed awk find xargs tar gzip"
for t in $tools; do cp "/usr/bin/$t.exe" "$m/" 2>/dev/null || true; done
for exe in "$m"/*.exe; do ldd "$exe" | awk '$3 ~ /^\/usr\/bin\// {print $3}'; done | sort -u | xargs -I{} cp {} "$m/"

echo "== norns home"
h="$out/norns-home"
mkdir -p "$h/dust/code" "$h/dust/audio" "$h/dust/data" "$h/maiden"
cp -r "$top/norns-home/maiden/"{maiden.exe,maiden.yaml,app} "$h/maiden/"
cp -r "$top/norns-home/dust/code/dawtest" "$h/dust/code/"

echo "== guide and sources"
cp -r windows/guide "$out/guide"
{
    sed '/^## Setting up another PC/,$d' windows/SETUP.md
    cat windows/package-notes.md
} > "$out/README - Start here.md"
mkdir -p "$out/sources"
cp -r "$top/deps-win/libmonome" "$out/sources/libmonome"
rm -rf "$out/sources/libmonome/.git"
git -C "$top/deps-win/supercollider" diff > "$out/sources/supercollider-3.14.1.patch"
git -C "$top/deps-win/maiden" diff > "$out/sources/maiden.patch"

echo "== licenses"
/ucrt64/bin/python3.exe -I "$(cygpath -w "$repo/windows/licenses.py")" collect "$(cygpath -w "$out")" \
    "$(cygpath -w "$repo")" "$(cygpath -w "$sc")" "$(cygpath -w /)"

if [ -n "${NOZIP:-}" ]; then exit 0; fi # make-installer.sh wants the folder only

echo "== zip"
cd "$top/package"
rm -f "$top/Noodles-Windows.zip"
/c/Windows/System32/tar.exe -a -cf "$(cygpath -w "$top/Noodles-Windows.zip")" Noodles
du -sh "$out" "$top/Noodles-Windows.zip"
