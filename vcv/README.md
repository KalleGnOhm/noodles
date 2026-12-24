# Noodles module for VCV Rack

Audio, notes, clock and modulation between VCV Rack 2 and Noodles on the same computer, with
norns' screen, keys, encoders and buttons on the panel. Adding the module starts Noodles (run
`Noodles.exe` once first); brand "Noodles".

- **Screen and controls:** drag an encoder or use the wheel, hold a key, click the buttons.
  GRID, ARC, KEYS, CROW and MAIDEN open in windows of their own, as in Noodles.
- **TO NORNS** (upper box) is what goes in, **FROM NORNS** (lower box) what comes out.
- **MOD 1-4:** CV to norns as 14-bit CC 1-4, up to 50 times a second. Assign them in PARAMETERS > MAP, one cable at a
  time. Range 0 to 10 V, or -5 to 5 V (right-click).
- **IN / OUT:** audio into norns and back.
- **V/OCT, GATE, VEL (upper row):** notes to norns. They arrive on the MIDI device "virtual".
- **FROM NORNS:** what a script sends to the "virtual" MIDI device, as V/Oct, gate, velocity, pitch bend (BEND, -5 to 5 V), channel pressure (PRESS)
  and CC 1 to 4.
- **CLOCK, RESET:** set PARAMS > CLOCK > source to "host" on norns. Pulses per beat: right-click.
- **LINK** lights when connected. **BUSY** means a DAW plugin or another module has Noodles.

**GRID, ARC, CC and XY** (top row) add their module to the right of Noodles, in the order you press them; press again to remove it.
**Noodles XY** is a module of its own: an X/Y pad for script parameters, three per axis (click a slot), with CV in and out.

Build (MSYS2 MINGW64 shell, Rack SDK in `../deps-win/rack-sdk/Rack-SDK`): `make`.
Install: copy `plugin.dll`, `plugin.json` and `res` to `%LOCALAPPDATA%\Rack2\plugins-win-x64\Noodles`.
