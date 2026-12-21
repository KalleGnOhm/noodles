# Noodles on Windows: getting started

norns on your PC, with your soundcard, a monome grid, and a VST3 plugin for your DAW.
An unofficial port and a work in progress, based on
[Verdandi](https://github.com/ha1dcre/verdandi), a macOS port of norns.

## Start it

1. Double-click **Noodles.exe**.
2. The first time, type the number of your soundcard, then pick 44100 or 48000 Hz and a
   buffer size: the same as your soundcard driver's own buffer (256 is usual).
   To choose again later, press any key within 3 seconds of starting.
3. The norns window opens. To stop, close it.

**Which soundcard?** Pick an **ASIO** one if it is listed (least delay); install the driver
from your soundcard's maker if it is not. Entries marked "output only" give no live input.

## The norns window

| Control | Mouse | Computer keys |
|---|---|---|
| K1, K2, K3 | click the keys | 1, 2, 3 |
| E1, E2, E3 | the knobs | Q/W, A/S, Z/X |
| Volume | the OUT fader (double-click: 0 dB), MUTE | |
| Live input | the button left of GRID: OFF / MIC (right-click: which inputs) | |

Keys 1, 2 and 3 stay pressed as long as you hold them, so you can do long presses and hold
several at once (the mouse can only hold one). Shift with an encoder key turns 5 steps. The
norns window has to be in front.

Turn your speakers down before switching MIC on with a microphone connected.

## Scripts

- Play: in the norns window, **SELECT**, then a script.
- Edit: open http://127.0.0.1:5000/maiden in your browser.
- Add your own: put it in `norns-home\dust\code\<name>\<name>.lua`.
- Make one without writing code: the orange **blocks** button in maiden. Press **guide** for
  a lesson.

## Grid

Plug it into the PC's USB and close serialosc if you run it. If it stays dark:
**SYSTEM > DEVICES > GRID**, port **1**, pick your grid.

## MIDI

Controllers are found when you plug them in. Choose them in **SYSTEM > DEVICES > MIDI**.

## Virtual devices

The **GRID**, **ARC**, **KEYS** and **CROW** buttons open on-screen devices. Press again to close.

- **Arc:** drag a knob up or down, or use the mouse wheel, to turn it (Shift for fine); right-click to push.
- **Keys:** click the keys (right-click holds a note), or type on A-row keys with the window in front;
  Z/X change octave, C/V velocity. Scripts see it as the MIDI device "Noodles keys".
- **Crow:** drag an input up or down to set its voltage, double-click for 0 V, right-click for a gate.

## Look

Noodles is black. Right-click beside the controls to switch between **Black** and **Aluminium**.

## In your DAW (tested with Reaper)

1. Once: **Preferences > Plug-ins > VST**, add the `vst3` folder, **Re-scan**.
2. Start Noodles first, then the DAW.
3. Add **Noodles** (instrument) or **Noodles FX** (effect) to a track.

- Use the same sample rate in the DAW and in Noodles.
- In Reaper, turn on **Prevent anticipative FX** in the track's performance options.
- The DAW's MIDI arrives as the device **virtual**.
- Tempo sync: **PARAMETERS > CLOCK > source > host**. Scripts that use the norns clock follow.
- One plugin at a time connects. While it is loaded, Noodles's sound goes to the DAW; remove
  the plugin to hear Noodles directly again.

## If something is wrong

| Problem | Try |
|---|---|
| "JACK or Noodles is already running" | Close the other copy; if none is visible, restart the PC |
| No sound | Choose the soundcard again; check the OUT fader and MUTE |
| Crackles or distortion | Set your soundcard driver's buffer and Noodles's (press a key at start) to the same size; try 512 |
| Crackles only in the DAW | Raise the plugin's **Safety Buffer** |
| The plugin only passes audio through | Start Noodles; remove other copies of the plugin |
| Anything else | The logs are in the `norns-home` folder |

## Setting up another PC

**There is no installer yet**, and copying the folder is not enough. A new PC needs JACK2,
SuperCollider 3.14.1, MSYS2 and Microsoft's C++ runtime, installed where Noodles looks for
them, plus the programs built for this port. For building it yourself, see [README.md](README.md).

Crow, serial devices and gamepads do not work yet.

## License

norns and SuperCollider are under the GPL. If you pass the programs on, pass the source code on
too, including the Windows changes.
