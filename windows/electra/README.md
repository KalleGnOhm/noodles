# Noodles on an Electra One

An Electra One mk2 becomes a control surface for Noodles. Tested on a mk2 only.

| Page | What it is |
|---|---|
| **NOODLES** | the buttons along the top of Noodles, E1-E3, K1-K3, volume and mute |
| **GRID** | a 16 x 8 grid: the script's lights, and the pads are keys |
| **ARC** | a four ring arc |
| **CC** | Noodles' 16 knobs |
| **XY** | the X/Y pad, its slots and how much the pad moves each |

## Setting it up
1. In the Electra One app, **Import project** and pick `noodles.epr`.
2. Open the project, go to the **Lua** tab, and replace what is there with the contents of
   `noodles.lua`. Save, and send it to the Electra.
3. **Quit the Electra One app.** Windows lets only one program use the Electra's MIDI ports.
4. In Noodles: SYSTEM > MODS, select `electragrid`, turn E3 to add it, and restart Noodles.

Start Noodles before other programs that use the Electra, so it gets the ports.

Coming from 0.1.2: the old "Noodles grid" preset goes with the old mod. Import this one.

The installer puts these files in the `electra` folder where Noodles is installed, and the mod
in `norns-home\dust\code\electragrid`.

## Using it
- The bar along the bottom changes page; **Electra One Main Menu** opens the Electra's own.
- Knobs and X/Y slots get their parameters in Noodles (right-click one). On the XY page, slide a
  finger along a slot to set how much the pad moves it.
- The grid takes slot 1. A real or on-screen grid there keeps working beside it.
- A script can name pads: see the top of `electragrid/lib/mod.lua`.
