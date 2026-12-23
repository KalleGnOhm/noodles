# Electra One as a grid

An Electra One mk2 can be a 16 x 8 grid for Noodles: the script's lights show on the screen and
the pads are touched like keys. Tested on a mk2 only.

## Setting it up
1. In the Electra One app, **Import project** and pick `noodles-grid.epr`.
2. Open the project, go to the **Lua** tab, and replace what is there with the contents of
   `noodles-grid.lua`. Save, and send it to the Electra.
3. **Quit the Electra One app.** Windows lets only one program use the Electra's MIDI ports.
4. In Noodles: SYSTEM > MODS, select `electragrid`, turn E3 to add it, and restart Noodles.
5. Load a script that uses a grid.

The installer puts these files in the `electra` folder where Noodles is installed, and the mod
in `norns-home\dust\code\electragrid`.

## Using it
- The grid takes slot 1. A real or on-screen grid there keeps working beside it.
- The bottom line of the screen, "tap here for the menu", opens the Electra's main menu.
- A script can name pads: see the top of `electragrid/lib/mod.lua`.
