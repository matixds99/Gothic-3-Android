# Notice / Informacja prawna

**Gothic 3** and **Gothic 3: Forsaken Gods** are trademarks and copyrighted works of
**THQ Nordic GmbH** (Vienna, Austria). The games were developed by Piranha Bytes.
This project is not affiliated with, endorsed, sponsored or approved by THQ Nordic
or Piranha Bytes.

Gothic-3-Android is an independent, fan-made reimplementation of an engine able to
load Gothic 3 data files. It is written from scratch and is distributed under the
MIT license (see `LICENSE`), except the Bink video decoder in `lib/bink`, which is
licensed under the GNU LGPL 2.1 or later (see `lib/bink/README.md`). The MIT license
covers only the source code of this repository: not Gothic 3 and none of its game data.

- This repository and its releases **do not contain any game data** (archives,
  meshes, textures, sounds, texts, scripts) and **no code or binaries** of the
  original game.
- To use the project you need **your own, legally purchased copy** of Gothic 3
  (e.g. Steam or GOG). The application reads the files from your installation.
- Please do not upload or share files from the original game (`.pak`, extracted
  `.xcmsh`, `.ximg`, `.tple`, etc.) in issues, pull requests or releases.

**The game's own program files.** The scripts of the game (`Script_Game.dll`) are
read from the player's game folder at run time and executed by the project's own
x86 interpreter (`src/x86`, `src/gamedll.cpp`). The engine functions they call are
implemented by the project; `Engine.dll` and `Game.dll` are not loaded. The DLL is
never copied, stored or sent anywhere. For interoperability the repository holds
only the names and addresses of the script functions (`src/gamescript_index.inc`),
the addresses and values of some constants, and the names of the imported engine
functions. The behaviour of the game is described in our own words (`docs/`:
addresses, rules, values); no decompiled code is published. `tools/g3logger` is a
stand-in `Script_Game.dll` for the PC game: it loads the original from the player's
folder and logs its calls (observing the running program).

**Name and icon.** The app is called "G3 Android"; "Gothic 3" is used only to say
which game it works with. The app icon (`android/res/mipmap-*`) was generated for
this project; it is not a logo or artwork of Gothic 3, THQ Nordic or Piranha Bytes.

**Licenses in the app.** Every APK carries `LICENSE`, this file and the license of
`lib/bink` in `assets/licenses`; the "O projekcie" screen names them.

---

**Gothic 3** i **Gothic 3: Zmierzch Bogów** są znakami towarowymi i utworami chronionymi
prawem autorskim należącymi do **THQ Nordic GmbH**. Gry stworzyło studio Piranha Bytes.
Projekt nie jest powiązany z THQ Nordic ani Piranha Bytes ani przez nie wspierany.

- Kod projektu ma licencję MIT, poza dekoderem filmów Bink w `lib/bink` (LGPL 2.1 lub nowsza).
  Licencja MIT obejmuje tylko kod tego repozytorium, nie Gothic 3 ani jego dane.
- Repozytorium i wydania **nie zawierają żadnych danych gry** ani kodu oryginalnej gry.
- Do uruchomienia potrzebna jest **własna, legalnie kupiona kopia** Gothic 3 (Steam, GOG).
- Prosimy nie umieszczać plików z oryginalnej gry w zgłoszeniach, PR-ach ani wydaniach.

**Pliki programu gry.** Skrypty gry (`Script_Game.dll`) są czytane w czasie działania
z folderu gry gracza i wykonywane przez własny interpreter x86 projektu (`src/x86`,
`src/gamedll.cpp`). Funkcje silnika, które wywołują, są napisane w projekcie;
`Engine.dll` i `Game.dll` nie są ładowane. DLL nie jest nigdzie kopiowany, zapisywany
ani wysyłany. Na potrzeby współdziałania repozytorium zawiera tylko nazwy i adresy
funkcji skryptów (`src/gamescript_index.inc`), adresy i wartości części stałych oraz
nazwy importowanych funkcji silnika. Działanie gry jest opisane własnymi słowami
(`docs/`: adresy, zasady, wartości); kod z dekompilacji nie jest publikowany.
`tools/g3logger` to zastępczy `Script_Game.dll` dla gry na PC: ładuje oryginał z
folderu gracza i zapisuje jego wywołania (obserwacja działającego programu).

**Nazwa i ikona.** Aplikacja nazywa się „G3 Android”; nazwa Gothic 3 mówi tylko, z
jaką grą działa. Ikona aplikacji (`android/res/mipmap-*`) została wygenerowana dla
projektu; nie jest logo ani grafiką Gothic 3, THQ Nordic ani Piranha Bytes.

**Licencje w aplikacji.** Każdy APK zawiera `LICENSE`, ten plik i licencję `lib/bink`
w `assets/licenses`; ekran „O projekcie” je wymienia.

---

## Third-party code

- [Tempest](https://github.com/Try/Tempest) (MIT) – renderer and Android backend, fetched into `lib/Tempest`.
- `patches/tempest-opengothic.patch` and `cmake/tempestpatch.cmake` come from
  [OpenGothic-Android](https://github.com/matixds99/OpenGothic-Android) (MIT).
- [miniz](https://github.com/richgel999/miniz) (MIT) – zlib decompression, `lib/miniz`.
- Bink video decoder, `lib/bink` (LGPL-2.1-or-later) – from [OpenGothic](https://github.com/Try/OpenGothic)
  (`common/bink`, commit 972ba5b), based on the Bink decoder of FFmpeg (Copyright (c) 2007-2011 Peter Ross,
  (c) 2009 Daniel Verkamp, (c) 2009 Konstantin Shishkov). License text: `lib/bink/COPYING.LGPLv2.1`.
<!-- coderabbit-ai-generated:v1 -->

<!-- coderabbit-ai-generated-section:v1:31427948250cd2f5706b78c8eb3336c5125c5950bd70f66e056bdcdea2bddea0 -->

- `shader/link_shaders.cmake` comes from the examples of Tempest (MIT).
- The bridge to the speech synthesizer of the phone, `src/tts.cpp` and `android/java/org/gothic3/android/Tts.java`,
  is taken from [OpenGothic-Android](https://github.com/borsuczyna/OpenGothic-Android) (`common/utils/tts.cpp`, MIT).
- `shader/bink.frag` converts the YUV planes of a Bink frame as OpenGothic's `shader/bink/bink.frag` (MIT,
  copyright © 2019 Try).
- The icons of the touch controls: see `assets/icons/CREDITS.md` (MIT, CC0).
- From the GPL-3.0 projects `gothic3sdk` and `g3dit` (georgeto) only facts are taken (names, field layouts, file
  formats), checked against the DLLs and the `.pak` files; none of their code is copied.
- The arrow and bolt trail profiles in `src/ranged.cpp` are adapted from [NbTrail in OpenGothic-Android's `touch-ui` branch](https://github.com/matixds99/OpenGothic-Android/blob/c394c6c986ca9ebef2fce8338e75c028e6323b59/common/graphics/pfx/nbtrail.cpp) (MIT, copyright © 2019 Try). The trail textures are generated by the port.

<!-- /coderabbit-ai-generated:v1 -->
