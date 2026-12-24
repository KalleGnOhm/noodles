# Noodles

**norns on Windows.** Noodles runs [norns](https://monome.org/docs/norns/), the sound computer by
monome, on a Windows PC: as a program, which you can also play from your DAW or from VCV Rack 2.

## One norns, three ways to reach it

**The Noodles program is the norns.** It runs the scripts and makes the sound. The VST3 bridge and
the VCV Rack bridge are **not norns by themselves**: they connect to the program. They carry
audio, notes, clock and knobs back and forth, and show the norns window inside your DAW or Rack.

| | Standalone | VST3 bridge | VCV Rack bridge |
|---|---|---|---|
| Runs the scripts | yes | no, the program does | no, the program does |
| Needs Noodles installed | it is Noodles | yes, and starts it for you | yes, and starts it for you |
| Audio input from | your soundcard | the DAW track (**Noodles FX**) | the bridge's IN L / IN R jacks |
| Sound goes | to your soundcard | to the DAW track | to the bridge's jacks |

In both bridges, norns gets its audio input from the DAW or from Rack, not from your
soundcard's inputs.

What this means in practice:

- **Scripts that work on incoming sound** (effects, loopers, granular) need **Noodles FX** in your
  DAW. The **Noodles** instrument has no audio input: use it for scripts that make their own sound.
- **One at a time.** There is one norns, so only one bridge can use it. A second copy in
  the same project does not give you a second norns.
- **Same sample rate** in your DAW and in Noodles.
- **It runs live.** A safety buffer in the VST3 bridge covers hiccups; raise it if the sound crackles.

An unofficial port, **not made or supported by monome**, built on
[Verdandi](https://github.com/ha1dcre/verdandi), the macOS port.

- [Getting scripts](GETTING-SCRIPTS.md): find them at [splines.cc](https://splines.cc/) or in the
  [lines library](https://llllllll.co/tags/c/library/18/norns/15)
- [A script does not work: what we need](GETTING-SCRIPTS.md#a-script-does-not-work-what-we-need)
- [Report a problem](../../issues/new/choose) (please ask here, not at monome)
- [What was changed for Windows](windows/CHANGES.md)
- [Credits](CREDITS.md): the people whose work this is. The Windows port was built with Claude, Anthropic's AI

## Windows 11 and Windows 10

Made and tested on **Windows 11**. The **SYS** input, which records what your other programs play,
needs Windows 11; on Windows 10 it may stay silent. Everything else is meant to work on 64-bit
Windows 10 too, but has had less testing there.

## As a controller for your hardware norns

Press **HARD** and Noodles becomes the screen, keys and knobs of a real norns over Wi-Fi. The sound
stays on the norns, and nothing is installed on it.

- K1-K3, E1-E3, the computer keys and the 16 knobs work the script on the norns.
- The on-screen **grid** and **arc** can play it, so you do not need real ones.
- **KEYS**, your MIDI controller and your DAW's notes play it.
- It works from the program, the VST3 bridge and the VCV Rack bridge.
- **SETUP** sends a script to the norns, or fetches one from it.

> **Tested only with the [Norns Shield Pro](https://freepoet.co.uk/norns-shield-pro) built by freepoet.** Other norns should work,
> but have not been tried. This project is not connected to freepoet.

## The program

The norns screen, keys and knobs, a volume knob and 16 knobs for your script's settings.

<p align="center"><img src="windows/guide/standalone.png" width="700" alt="The Noodles window"></p>

## The grid and the arc

No hardware needed: both are on screen. Real ones work too.

<p align="center"><img src="windows/guide/grid.png" width="600" alt="The on-screen grid"></p>
<p align="center"><img src="windows/guide/arc.png" width="600" alt="The on-screen arc"></p>

## The X/Y pad

One finger moves up to six of the script's parameters, each as much as you like.

<p align="center"><img src="windows/guide/xy.png" width="360" alt="The X/Y pad"></p>

## Mods

Norns mods work: get them in maiden, turn them on in SYSTEM > MODS, and restart Noodles.

<p align="center"><img src="windows/guide/mods.png" width="700" alt="The MODS page in Noodles"></p>

## An Electra One as a control surface

Only if you have an **Electra One mk2**: it can be Noodles' buttons, keys and knobs, a 16 x 8 grid, a four ring arc,
16 knobs and the X/Y pad. The installer has the mod and the preset: see [how to set it up](windows/electra/README.md).

<p align="center">
  <img src="windows/guide/electra-noodles.png" width="420" alt="Electra One: NOODLES page">
  <img src="windows/guide/electra-grid.png" width="420" alt="Electra One: GRID page">
  <img src="windows/guide/electra-arc.png" width="420" alt="Electra One: ARC page">
  <img src="windows/guide/electra-cc.png" width="420" alt="Electra One: CC page">
  <img src="windows/guide/electra-xy.png" width="420" alt="Electra One: XY page">
</p>

## In your DAW

**Noodles** (instrument) and **Noodles FX** (effect), tested with Reaper and Ableton. Add one to a
track and it starts the program. Use **Noodles FX** for effect scripts: it sends the track's audio
into norns. The 16 knobs can be automated like any plugin's. A script that sends MIDI, such as a
sequencer, can play the synths in your DAW.

<p align="center"><img src="windows/guide/plugin.png" width="700" alt="The Noodles plugin"></p>

## In VCV Rack 2

The module starts the program too. Patch audio, clock, reset, notes and four modulation inputs
into norns, and take back out on jacks its audio and what a script plays: notes, pitch bend,
pressure and CC 1-4.

<p align="center"><img src="windows/guide/module.png" width="600" alt="The Noodles module"></p>

With extra modules for CC, grid, arc and the X/Y pad:

<p align="center">
  <img src="windows/guide/module-cc.png" height="300" alt="CC expander">
  <img src="windows/guide/module-grid.png" height="300" alt="Grid module">
  <img src="windows/guide/module-arc.png" height="300" alt="Arc module">
  <img src="windows/guide/module-xy.png" height="300" alt="XY module">
</p>

---

Free, under the [GPL-3.0](LICENSE.txt).
VST is a registered trademark of Steinberg Media Technologies GmbH.
