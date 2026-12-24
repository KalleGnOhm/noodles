# Noodles (Windows port): what was done, step by step

Work log for the `windows-port` branch, on top of Verdandi 0.1.11 (the macOS port of norns).
Building is described in `README.md`, setting up and using it in `SETUP.md`.

The app, launcher and plugin are named **Noodles** (renamed from Verdandi 2026-12-21), and the
repository's folder is `noodles`. Plugin IDs and internal identifiers keep the old name. Older
entries say Verdandi.

## 1. Getting norns to run
- matron, crone and ws-wrapper build with MSYS2 UCRT64 (clang, CMake, Ninja).
- A Windows platform layer (`matron/src/platform/windows`) stands in for the macOS and Linux parts.
- scsynth is built with MSVC (`build-scsynth-msvc.ps1`); audio goes through JACK2.
- `/home/we` paths are translated in Lua (`lua/core/virtual_home.lua`).
- The maiden editor runs with a small patch (`patches/maiden-windows.patch`).

## 2. Audio, MIDI and grid
- Audio device, sample rate (44.1 kHz works) and buffer size picker; live input with a choice of inputs.
- MIDI through WinMM, a monome grid over its serial port.
- DAW tempo sync.

## 3. Window and controls
- On-screen norns; the computer keyboard works the keys and encoders (arrows and Enter for menus).
- A virtual grid window (64/128/256, latch on right-click, TURN for scripts that use it sideways).
  With no real grid connected it takes slot 1.
- A separate screen refresh thread, and merged redraws so busy scripts no longer freeze the window.

- Virtual arc (4 rings), keyboard (MIDI device "Noodles keys") and crow windows, from the ARC,
  KEYS and CROW buttons (`vpanes.cc`). Real crow hardware is not supported; the Mac's second arc
  is not ported.

- Black look by default (the Mac's dark flat style, `skin_theme.h`), dark title bars; right-click beside
  the controls for aluminium. The choice is kept in `.skin` in the norns home. The black look on Windows
  has keycap buttons, larger knobs, E2/E3 and K2/K3 centred, and the name under the screen. Arc knobs turn
  by dragging up and down.

- VCV Rack module (`vcv/`), using the plugin's bridge; norns' "virtual" MIDI output now goes back through
  the bridge (UDP 10203).

- The plugin's window shows the norns screen with K1-K3 and E1-E3 (shared memory and UDP 10204,
  `remote_protocol.h`) and starts Noodles when it is not running (the launcher records its path in
  `HKCU\Software\Noodles`).

## 4. Plugin and packaging
- VST3 instrument and effect, with a panel of 16 knobs that send MIDI CC.
- `Start Verdandi.exe` launcher; `make-package.sh` makes a self-contained zip.

## 5. Fixes found by running scripts
- Asking whether a folder exists (`io.open` on a folder) works as on norns.
- Script chunk names keep their `/home/we` path.
- Scripts that draw in `refresh()` no longer show a black screen.
- `/tmp` means one folder (`%TEMP%/norns-tmp`) for Lua and the shell.
  (matron already runs `os.execute` and `io.popen` in bash; do not wrap them again.)

## 6. Add-ons installed on the development PC (not part of this repository)
These are third-party downloads that live beside the repository:
- sc3-plugins 3.14.1, and mi-UGens, f0plugins, XPlayBuf, super-bufrd, IBufWr, pulseptr,
  triangleptr, supercollider-cd-skip and portedplugins, in `dust/plugins`.
- BBCut2 2.1 (https://composerprogrammer.com/code/bbcut2.1.tar.gz, GPL): its class folder goes in
  `dust/plugins/bbcut2`. Remove AnalyseEvents2, AutoTrack and DrumTrack: sc3-plugins has them.
- audiowaveform 1.10.2 for Windows (bbc/audiowaveform), for paracosms: put the exe in
  `../deps-win/audiowaveform/` as `audiowaveform-real.exe`, next to `extras/audiowaveform/audiowaveform`.

## 7. Extras kept here
- `extras/beatrepeat/`: a test script for BBCut2. Copy the folder to `dust/code/`.
- `extras/audiowaveform/audiowaveform`: wrapper that lets the Windows build read `.dat` files.

## Change made to a user script (not in this repository)
- form_without_matter: two `include` paths (`lib/parameters.lua`, `lib/norns_ui.lua`) no longer
  start with `norns.state.shortname`.

## Not yet verified or done
- `make-package.sh` has not been run since the add-ons and last fixes, and does not yet include
  `../deps-win/audiowaveform`.
- `Noodles.exe` opens no console window. A SETUP button (`settings_win.cc`) picks the
  soundcard, buffer size and sample rate, and Noodles restarts to use them.
- The VST3 plugin draws the same window as Noodles, with the 16 knobs under it.
- The plugin's knobs are behind an arrow in the corner, and send 14-bit CC (n and n+32).
- `lua/core/menu/params.lua`: a mapped CC 0-31 takes its fine part from CC 32-63 that follows
  it (14 bit), for the plugin and other high resolution controllers.

## 0.1.1
- VST3 plugin: MIDI output, so a script that sends to the "virtual" device can play the DAW's synths.
- VCV module: BEND, PRESS and CC 1-4 jacks. FROM NORNS now sits under TO NORNS, jack for jack.
- Manual: playing hardware synths and the DAW's synths from a script.

## 0.1.2
- Mods work: SYSTEM > MODS was always empty, because the search for them was not translated
  from `/home/we`.
- An Electra One mk2 can be a 16 x 8 grid: the `electragrid` mod and its preset (`windows/electra`),
  offered by the installer.

## 0.1.4
- The dots on the arc knobs no longer jump while you turn them, or wander on a ring whose lights move by themselves.
  They follow the lights while the X/Y pad or a CC knob moves.

## 0.1.3
- Electra One: touch the middle of a knob on the ARC page to push it.
- The dot on an on-screen arc knob is the same in the program, the plugin and Rack. It moves when you turn
  the ring from any of them, the Electra One or a MIDI controller, and follows the ring's lights when the X/Y pad
  or a CC knob moves the same parameter.
- X/Y pad: three of the script's parameters each way, each with an amount set by dragging. In the program, the
  plugin and VCV Rack (new Noodles XY module).
- Plugin: grid, arc and X/Y pad open as windows of their own.
- VCV module: GRID, ARC, CC and XY buttons add and remove their modules.
- Electra One: one preset, "Noodles", with five pages: NOODLES, GRID, ARC, CC and XY. It replaces "Noodles grid".
- What you move on the Electra moves on screen, and amounts follow both ways.
- HARD: the knobs and X/Y pad follow what the hardware norns runs, and start with the settings you have here.
