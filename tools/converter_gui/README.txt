Left 4 Dead 2 Vita Converter
============================

This turns the files of YOUR OWN copy of Left 4 Dead 2 (Steam, PC) into the files the
"Left 4 Dead 2 Vita" app reads on a PS Vita, and makes the app itself, with the game's own
icon and start screen. No game files come with this program.

1. Unzip this folder anywhere. Keep L4D2VitaConverter.exe and the "app" folder together.
2. Run L4D2VitaConverter.exe.
3. Left 4 Dead 2 folder: usually found by itself through Steam. If it is not, click Browse
   and pick the folder that holds left4dead2.exe, for example
       C:\Program Files (x86)\Steam\steamapps\common\Left 4 Dead 2
   You can also drag that folder onto the window, or onto L4D2VitaConverter.exe.
4. Output folder: where to write the result (Browse, or drag a folder onto the window).
5. All maps are ticked. Untick the campaigns you don't want: everything together takes about
   8.5 GB, on the PC and on the Vita's memory card. One campaign takes about 4.5 GB, as the
   voices and most of the music are the same for all.
6. Click Convert. A map takes about 15 to 20 seconds on a fast PC; the first time, the sounds
   and characters come on top. The log shows each step.
7. When it finishes, copy the "l4d2vita" folder from the output folder to ux0:data\ on
   your Vita (VitaShell: FTP or USB), so that it becomes ux0:data\l4d2vita.
8. Copy l4d2vita-1.0.6.vpk from the output folder to the Vita too, and press X on it in
   VitaShell to install the app.

The Vita also needs libshacccg.suprx in ur0:data\ (Sony's shader compiler). Many homebrew games
need it, so it may be there already. The game says so at its start when it is missing.

Notes
- Folder names with non-English letters (é, ü, Cyrillic, ...) may not work yet. If a step
  fails, try an output folder like C:\L4D2Vita.
- Updating from an earlier version: use the same output folder and maps and press Convert. Steps
  already done are skipped and only what is new runs. From 1.0.1 to 1.0.5 that is the particle
  effects, the HUD's pictures and fonts, a small sound file, the game's texts, a few models and the
  app: some minutes. No map has to be converted again. From before 0.66.4 it is every map once more,
  about 20 minutes for all of them. Then copy the l4d2vita folder to the Vita again, and install the
  new app.
- "Quiet background music" adds the game's quiet pieces, about 1 GB. Untick it to save the space;
  all the other music is in "Dialogue and music".
- Every Vita that plays together needs the same version of the app: 1.0.6 plays only with 1.0.6.
- This is free software under the GNU GPL, version 3 or later. The text is LICENSE.txt in the download; the source is at
  https://github.com/ukoproductions/Left4Dead2Vita
- Converting again overwrites the files in the output folder.
