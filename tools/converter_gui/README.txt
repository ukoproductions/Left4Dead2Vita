Left 4 Dead 2 Vita Converter
============================

This turns the files of YOUR OWN copy of Left 4 Dead 2 (Steam, PC) into the files the
"Left 4 Dead 2 Vita" app reads on a PS Vita. No game files come with this program.

1. Unzip this folder anywhere. Keep all the .exe files together.
2. Run L4D2VitaConverter.exe.
3. Left 4 Dead 2 folder: usually found by itself through Steam. If it is not, click Browse
   and pick the folder that holds left4dead2.exe, for example
       C:\Program Files (x86)\Steam\steamapps\common\Left 4 Dead 2
   You can also drag that folder onto the window, or onto L4D2VitaConverter.exe.
4. Output folder: where to write the result (Browse, or drag a folder onto the window).
5. Tick the maps you want.
6. Click Convert. A map takes about 15 to 20 seconds on a fast PC; the first time, the sounds
   and characters come on top. The log shows each step.
7. When it finishes, copy the "l4d2vita" folder from the output folder to ux0:data\ on
   your Vita (VitaShell: FTP or USB), so that it becomes ux0:data\l4d2vita.

Install the app itself (the .vpk) with VitaShell as usual.

Notes
- Folder names with non-English letters (é, ü, Cyrillic, ...) may not work yet. If a step
  fails, try an output folder like C:\L4D2Vita.
- Updating from an earlier version: use the same output folder and maps and press Convert. Steps
  already done are skipped and only what is new runs. For 0.66.0 that is every map, the HUD, the
  particles, the animated props and the new step "Dialogue and music": about 20 minutes for all
  the maps. Then copy the l4d2vita folder to the Vita again.
- "Quiet background music" adds the game's quiet pieces, about 1 GB. Untick it to save the space;
  all the other music is in "Dialogue and music".
- Every Vita that plays together needs the same version of the app.
- Converting again overwrites the files in the output folder.
