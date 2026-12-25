# Third-party code

What this project uses and did not write. Everything else in this repository is its own code: Copyright (C) 2026 UKO_Productions, under the
GNU General Public License, version 3 or (at your option) any later version. The text is in `LICENSE`.

| Part | By | Licence | Used in |
|---|---|---|---|
| [vitaGL](https://github.com/Rinnegatamante/vitaGL) | Rinnegatamante | LGPL 3.0 | the app |
| [vitaShaRK](https://github.com/Rinnegatamante/vitaShaRK) | Rinnegatamante | LGPL 3.0 | the app |
| [SceShaccCgExt](https://github.com/bythos14/SceShaccCgExt) | bythos14 | LGPL 2.1 | the app |
| [math-neon](https://github.com/Rinnegatamante/math-neon) | Lachlan Tychsen-Smith | MIT | the app |
| [taiHEN](https://github.com/yifanlu/taiHEN) (its headers) | Yifan Lu | MIT | the app |
| [Squirrel 3.0.5](http://squirrel-lang.org/) (`third_party/squirrel3`) | Alberto Demichelis | MIT | the app, the tests |

What the compilers add:

| Part | By | Licence | Used in |
|---|---|---|---|
| [newlib](https://sourceware.org/newlib/), the C library of [VitaSDK](https://vitasdk.org/) | many | BSD and similar: `licenses/newlib-notices.txt` | the app |
| [mingw-w64](https://www.mingw-w64.org/), the C library for Windows | the mingw-w64 project | ZPL 2.1 and similar: `licenses/mingw-w64-runtime.txt` | the converter |
| libstdc++ and libgcc | the GCC project | GPL 3.0 with the GCC Runtime Library Exception | the app, the converter |

All of these licences allow their parts to be used in a program under the GPL 3.0.

**The LGPL parts.** The app is linked with vitaGL, vitaShaRK and SceShaccCgExt, unchanged, at the versions their submodules name. They are
covered by the GNU Lesser General Public License: version 3 for vitaGL and vitaShaRK, version 2.1 for SceShaccCgExt. The texts are in
`licenses/`: `LGPL-3.0.txt`, which builds on the GPL 3.0 in `LICENSE`, and `LGPL-2.1.txt`. The app's complete source is at
<https://github.com/ukoproductions/Left4Dead2Vita>. With it anybody can change one of these libraries and build the app with it again: change its
submodule and build as the README says. You may change the app for your own use and take it apart to find errors in such changes.

The app also needs `libshacccg.suprx`, Sony's shader compiler. It is not part of this project and is not included.

Left 4 Dead 2, its characters, names and pictures belong to Valve. None of its files are here. Where the game's own rules or file formats are
described, the documents under `docs/` say where each fact comes from. The public Source SDK was read for that; the code here was written anew.

## MIT licence notices

- math-neon: Copyright (c) 2015 Lachlan Tychsen-Smith
- taiHEN: Copyright (c) 2016 Yifan Lu
- Squirrel: Copyright (c) 2003-2014 Alberto Demichelis

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
