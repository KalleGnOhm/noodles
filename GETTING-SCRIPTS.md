# Getting scripts into Noodles

Noodles comes without scripts. They are made by the norns community, each by its own author, and
there are a few ways to get them.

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

## From a norns you own

With the norns on the same network: **SETUP > Get a script from norns**.

## Samples

Drop audio files on the Noodles window. They land in `norns-home\dust\audio\dropped`.

## If a script will not load

- **It has its own sound engine** (a `.sc` file): close Noodles and open it again.
- **It says something is missing and offers to download it:** many of those downloads are made for
  the norns' own processor and do not run on Windows.
- **Still stuck?** [Report it](../../issues/new/choose) and say which script.
