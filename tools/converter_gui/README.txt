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
5. Tick the maps you want. c1m1_hotel is the map the Vita app is tested with; other maps
   may not fit in the Vita's memory yet.
6. Click Convert. One map takes a few minutes. The log shows each step.
7. When it finishes, copy the "l4d2vita" folder from the output folder to ux0:data\ on
   your Vita (VitaShell: FTP or USB), so that it becomes ux0:data\l4d2vita.

Install the app itself (the .vpk) with VitaShell as usual.

Notes
- Folder names with non-English letters (é, ü, Cyrillic, ...) may not work yet. If a step
  fails, try an output folder like C:\L4D2Vita.
- Converting again overwrites the files in the output folder.
