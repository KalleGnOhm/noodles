# Getting scripts into Noodles

Noodles comes without scripts. They are made by the norns community, each by its own author, and
there are a few ways to get them.

## Where to find them

- **[splines.cc](https://splines.cc/)**: a community catalog of monome scripts, with search and filters.
- **[The lines library](https://llllllll.co/tags/c/library/18/norns/15)**: each norns script's own thread on the
  monome community forum, with notes, videos and help from its author.

Copy the script's `;install` line there, then use **SETUP > Install a script from a link**. Please keep problems that
only happen in Noodles [here](../../issues/new/choose), not with the script's author or monome.

## From the catalog (the easiest)

1. Press **MAIDEN**. The norns editor opens in your browser.
2. Open the catalog, pick a script and press install.
3. On the Noodles window, press K3 on **SELECT** and load it.

## From a link

Many scripts are shared as a line like `;install https://github.com/name/script`.

1. Copy the line, or just the link.
2. In Noodles press **SETUP** and choose **Install a script from a link**.
3. The link you copied is already filled in. Press **Install**.

Pasting the same line into maiden's command line does the same.

## Your own, or a folder you already have

Put the folder in `norns-home\dust\code` inside the Noodles folder, so that you get
`norns-home\dust\code\myscript\myscript.lua`. It shows up the next time you open **SELECT**.

No code wanted? The **blocks** button in maiden builds a script from blocks.

## After getting a script: restart

It is a good idea to **restart norns after fetching a script**, before loading it. A script with its
own sound engine will not run until you do. Any of these works:

- **HOME > SYSTEM > RESTART**: Noodles starts again by itself.
- **HOME > SLEEP**: Noodles closes. Open it again.
- **Close the program** and open it again.

In your DAW or VCV Rack, if the screen says Noodles is not running, click it to start it.

## From a norns you own

With the norns on the same network: **SETUP > Get a script from norns**.

## Samples

Drop audio files on the Noodles window. They land in `norns-home\dust\audio\dropped`.

## If a script will not load

- **It has its own sound engine** (a `.sc` file): restart (see above).
- **It says something is missing and offers to download it:** many of those downloads are made for
  the norns' own processor and do not run on Windows.

## A script does not work: what we need

[Report it](../../issues/new/choose) and choose **A script does not work**. To fix it we need:

1. The script's **name and link** (the `;install` line or its web page).
2. Your **Noodles version**, from the top corner of the window.
3. What the norns **screen** says: a screenshot or a photo.
4. The **error text**: load the script, press **MAIDEN** and copy the pane at the bottom.
5. **`norns.log` and `sclang.log`** from the `norns-home` folder, copied right after it failed.
6. What you **did** and what you **expected**.
7. Your **setup**: Windows 10 or 11; program, VST3 or VCV Rack; grid, arc or MIDI controller.

Logs can show your Windows user name, so look through them before posting.
