## First time on your PC

1. Unzip to a short folder such as `C:\SoftNorns`, on your own disk (not a USB stick).
2. Install your soundcard maker's **ASIO driver** if it has one.
3. Double-click **SoftNorns.exe**. These programs are not signed, so Windows may warn you:
   **More info > Run anyway**, if you trust the person who sent them.
4. If the Windows firewall asks, SoftNorns only needs to talk to itself on your PC.

Everything needed is in this folder; nothing else has to be installed. You need 64-bit
Windows 10 or 11. You do not need a grid or a MIDI controller.

For the DAW plugin, double-click **Install plugin.cmd** once (with your DAW closed) and allow it
when Windows asks. It copies the plugin to `C:\Program Files\Common Files\VST3`, so the "add the
`vst3` folder" step above is not needed; just re-scan in your DAW.

Crow, serial devices and gamepads do not work yet.

## License and source

SoftNorns for Windows is based on [Verdandi](https://github.com/ha1dcre/verdandi), a macOS port of norns.
This is an unofficial port, not affiliated with monome. It contains norns and SuperCollider
(GPL-3.0), JACK2 (GPL/LGPL), MSYS2 libraries and tools (various open licenses), Microsoft's
C++ runtime and Steinberg's VST3 SDK code (MIT). The source of norns with the Windows changes
is in `softnorns`, further changes in `sources`. `Licenses/PACKAGES.txt` lists every
bundled part with its license and where to get its source; the license texts are beside it. Unchanged upstream sources:
github.com/supercollider/supercollider (3.14.1), github.com/jackaudio/jack2 (1.9.22),
github.com/monome/maiden (1.1.5) and packages.msys2.org.
