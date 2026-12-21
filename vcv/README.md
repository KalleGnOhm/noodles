# SoftNorns module for VCV Rack

Audio, notes and clock between VCV Rack 2 and SoftNorns running on the same computer.
Start SoftNorns first, then add the module (brand "SoftNorns").

- **IN / OUT:** audio into norns and back.
- **V/OCT, GATE, VEL (top):** notes to norns. They arrive on the MIDI device "virtual".
- **FROM NORNS:** what a script sends to the "virtual" MIDI device, as V/Oct, gate, velocity.
- **CLOCK, RESET:** set PARAMS > CLOCK > source to "host" on norns. Pulses per beat: right-click.
- **LINK** lights when connected. **BUSY** means a DAW plugin or another module has SoftNorns.

Build (MSYS2 MINGW64 shell, Rack SDK in `../deps-win/rack-sdk/Rack-SDK`): `make`.
Install: copy `plugin.dll`, `plugin.json` and `res` to `%LOCALAPPDATA%\Rack2\plugins-win-x64\SoftNorns`.
