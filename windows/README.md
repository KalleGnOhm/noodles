# SoftNorns on Windows (work in progress)

Based on [Verdandi](https://github.com/ha1dcre/verdandi), a macOS port of norns.

## Needs
- MSYS2 with, from the `ucrt64` repository: gcc clang cmake ninja pkgconf go SDL2 cairo freetype
  lua53 liblo nng libsndfile fftw
- JACK2 (`C:\Program Files\JACK2`) and SuperCollider 3.14.1
- scsynth built from SuperCollider's source with `-DAUDIOAPI=jack` (the official one has no
  JACK backend), by default in `..\deps-win\build`
- submodules: `git submodule update --init --recursive`

## Build (MSYS2 UCRT64 shell, in the repository)
    CC=clang CXX=clang++ cmake -S windows -B build-windows -G Ninja && ninja -C build-windows

## Run (PowerShell)
    .\windows\run.ps1 -Device 'ASIO::ASIO Fireface USB'

The audio runs at 44.1 kHz; `-Rate 48000` for the rate norns itself uses. Away from 48 kHz,
files are converted to the engine rate as softcut loads them; a script that corrects the speed
of non-48k files itself would then correct twice.
Live input starts off; the button left of GRID switches it (OFF / MIC), and the choice is
kept. Right-click it to pick the input pair (or one input for both sides); that is kept too.
`-Inputs 3,4` sets it for one run. Without a choice it uses inputs 1 and 2.
`-Dummy` runs without sound. The norns home (dust, logs) is `..\norns-home`.
maiden is started if `<norns home>\maiden\maiden.exe` exists: build monome/maiden with
`patches/maiden-windows.patch` and add the web app from its v1.1.5 release.

Computer keys: 1 2 3 = K1-K3, Q/W A/S Z/X = E1-E3.

## MIDI
Uses WinMM (`device_midi_winmm.inc`); ports are rescanned once a second. A port another program
holds may not open. Windows has no virtual ports: norns' "virtual" port receives the DAW's MIDI from the VST3 plugin; a
loopback driver's ports appear as devices. Tested with an Electra One: input, output, and
unplugging and replugging. A device's further ports are named "name 2", "name 3".

## Grid and arc
libmonome, built from `..\deps-win\libmonome` (monome/libmonome at the commit
`macos/setup-deps.sh` pins) with `monome_platform_win.c` in place of its Windows layer.
Close serialosc and other programs using the device first.

## Start by double-click
`ninja -C build-windows launcher` builds `launcher/SoftNorns.exe`; copy it to the folder that holds
this repository. On the first start it asks for the soundcard, sample rate and buffer size (`choose-device.ps1`)
and saves them in `softnorns-device.txt` beside it. Later they are changed with SETUP in the norns
window, which restarts SoftNorns. The launcher has no window; what run.ps1 prints is in
`norns-home\launcher.log`.

## VST3 plugin
Two plugins in one file: **SoftNorns** (instrument) and **SoftNorns FX** (effect). Like the Mac's
AUv3 they do not run norns themselves: start run.ps1 first, then the DAW's audio, MIDI, tempo and
transport go to that norns and its output comes back. One instance at a time has norns; further
ones pass audio through.

Build (needs `github.com/steinbergmedia/vst3sdk` with submodules in `../deps-win/vst3sdk`):
`ninja -C build-windows vst3` gives `build-windows/SoftNorns.vst3`. Copy that folder to a VST3
path of the DAW (in Reaper: Preferences > Plug-ins > VST, add the path, Re-scan).

`daw-bridge` is `macos/auv3/auv3_bridge.c` built for Windows; run.ps1 starts it. The plugin talks
to it by UDP on 127.0.0.1:10200 (`bridge_protocol.h`); the DAW's MIDI arrives at norns' "virtual"
port. Timing core test: `ninja -C build-windows bridge-core-test`.

While a plugin instance is loaded it keeps norns, also when the DAW is stopped or the plugin is
bypassed; remove it (or set it offline) to get norns back on the audio interface.

The plugin has no window of its own; the safety buffer is its one parameter.

## Script builder (maiden > blocks)
Needs the npm packages `blockly` and `fengari-web` (versions and checksums in
`macos/setup-deps.sh`), unpacked under `../deps-win/npm`. With maiden in the norns home, from Git
Bash in this repository (`python3` must be on the path):

    macos/install-blocks.sh ../norns-home/maiden ../deps-win/npm/blockly-13.3.0 ../deps-win/npm/fengari-web-0.1.4

Then http://127.0.0.1:5000/maiden/blocks/.

## Sound server built with Microsoft's compiler
`powershell -ExecutionPolicy Bypass -File windows/build-scsynth-msvc.ps1` (needs Visual Studio
Build Tools with C++) gives `../deps-win/build-msvc/server/scsynth/scsynth.exe`, which run.ps1
then uses. It shares memory with the official sclang, so PolySub, the level polls and
`Bus:getSynchronous` work. With a MinGW-built server run.ps1 turns the sharing off instead
(windows/sc/NoSharedMemory.sc) and those do not.

## Not ported yet
Crow, serial and gamepads; typing into scripts from the computer keyboard;
the virtual device windows; menus, file dialogs, app and
system audio input, the updater;
an installer.

## Known limits
- With a MinGW-built scsynth shared memory is off; build it with MSVC (above).
