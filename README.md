# Gothic-3-Android

Otwarta, pisana od zera reimplementacja silnika Genome pozwalająca uruchomić
**Gothic 3** na Androidzie (Vulkan, sterowanie dotykowe). Gra jest już grywalna w dużej części: cały świat,
postacie, rozmowy, zadania i walka mieczem; logika oryginału jest odtwarzana z odczytanych wzorów.

> Wymagana własna kopia Gothic 3. Repozytorium nie zawiera żadnych danych gry – zobacz [NOTICE.md](NOTICE.md).

## Stan prac

*Stan na 6 grudnia 2026, po Fix 293 (szczegóły w [CHANGELOG.md](CHANGELOG.md)).*

### Formaty danych gry

| Element | Format | Stan |
|---|---|---|
| Archiwa | `.pak` (G3V0) | ✅ odczyt i rozpakowywanie |
| Teksty / dialogi | `stringtable.ini` (UTF-16) | ✅ |
| Szablony obiektów | `.tple` (GENOMFLE) | ✅ większość; ⏳ wariant `GENOMETP` (115 plików) nieczytany |
| Siatki statyczne | `.xcmsh` | ✅ geometria, UV, normalne; ⏳ kilka modeli z nietypowym nagłówkiem (szubienica, bariera magiczna, trybuna areny) |
| Materiały | `.xshmat` | ✅ właściwości, tryb mieszania (`BlendMode`), próg wycinania (`MaskReference`); ⏳ połączenia węzłów |
| Tekstury | `.ximg` (DXT1/DXT5) | ✅ |
| Świat / sektory | `.node`, `.sec`, `.lrent` | ✅ obiekty, postacie, skrzynie, światła; ⏳ `.lrentdat` w wariancie `GENOMEDL` (9 plików) |
| Postacie | `.xact` | ✅ szkielety, skórowanie, głowy, pancerze, sloty broni i tarczy |
| Animacje | `.xmot` | ✅ ruchy postaci i przedmiotów (wieka skrzyń), ruch ust w rozmowach |
| Logika gry | `Script_Game.dll` | ⏳ odtwarzana ze wzorów odczytanych z DLL ([docs/walka.md](docs/walka.md)) |

### Rozgrywka

| System | Stan |
|---|---|
| Świat | ✅ cały świat z doczytywaniem komórek, pora dnia, niebo, woda, ogień i światła nocą, przezroczyste i świecące materiały (pajęczyny, wodospady) |
| Bohater | ✅ chód, bieg, sprint, skok, upadek, podnoszenie przedmiotów, jedzenie i picie, klękanie przy skrzyni |
| Walka wręcz | ✅ miecz jednoręczny: dobywanie i chowanie, kombinacja trzech ciosów, parada, trafienia tylko przy zetknięciu ostrza z ciałem; ⏳ odczucie trafienia stroimy z nagrań z PC (Fix 280–293); ❌ broń dwuręczna bohatera, łuk, kusza, magia |
| Tarcza | ⏳ zakładanie, na plecach i na ręce, wspólne dobycie z mieczem (Fix 281, 283); brak ochrony przy bloku |
| SI postaci | ✅ plan dnia, rozmowy, walka (wybór ruchu jak w `Script_Game.dll`), bitwy o miasta, nieumarli; ⏳ stany `ZS_*` poza walką |
| Rozmowy i zadania | ✅ dialogi gry z dubbingiem, warunki, dziennik, nauczyciele, początek historii |
| Ekwipunek i handel | ✅ ekwipunek jak w oryginale, pancerze, biżuteria, pasek szybkiego wyboru, handel |
| Skrzynie i zamki | ✅ zawartość, klucze, animacja wieka; ❌ minigra wytrycha |
| Rozwój postaci | ✅ doświadczenie, poziomy, atrybuty, perki z nauki; ⏳ działanie części perków |
| Zapis gry | ✅ 5 miejsc z miniaturami |
| Jeszcze nie ma | drzwi, książki i listy, rzemiosło (przepisy), stada zwierząt, cząsteczki (krew, smuga za mieczem) |

## Aplikacja na Androida (przeglądarka świata, wersja 0.2)

Wczytuje świat prosto z archiwów `.pak` gry i pozwala swobodnie latać kamerą. Start jest pod Geldern, komórki świata
doładowują się wokół kamery w trakcie lotu, a dalej widać uproszczony świat.

**Sterowanie:** lewa połowa ekranu – wirtualna gałka ruchu (dalej od środka = szybciej), prawa połowa – rozglądanie.
Na PC to samo myszą oraz W/A/S/D, Q/E (dół/góra), Shift (szybciej).

**Dane gry:** skopiuj na telefon folder `Data` z Gothic 3 (wystarczą `Projects_compiled.*`, `_compiledMesh.*`,
`_compiledMaterial.*`, `_compiledImage.*`, razem z plikami `.p00`, `.p01`…) w dowolne miejsce. Pierwszy ekran aplikacji
prosi o dostęp do plików i pozwala wskazać folder gry albo jego folder `Data` (foldery z danymi oznaczone ★).
Wybór zapisuje się w `g3path.txt` w folderze aplikacji. Czerwony ekran = nie znaleziono danych;
log jest w `<folder Gothic 3>/Gothic3Android/Gothic3-log.txt` (obok `Data`, tam też zapisy gry w `saves/`); gdy tego folderu nie da się zapisać – w `Download/Gothic3-log.txt`.

**Budowanie w Termuxie** (z gotowym środowiskiem OpenGothic-Android): `./build-g3.sh` – za pierwszym razem pobiera Tempest
i konfiguruje CMake tym samym toolchainem co `~/OpenGothic-Android/build/android`. APK trafia do `Download/Gothic3.apk`.

**Wbudowane w OpenGothic-Android:** ten sam silnik jest też trzecią grą w jednej aplikacji
[OpenGothic-Android](https://github.com/borsuczyna/OpenGothic-Android) (kafelek „Gothic 3” obok Gothic 1 i 2). Repozytorium jest tam
podmodułem `g3/` i buduje się jako osobny projekt CMake do biblioteki `libgothic3.so` (cel `gothic3`), uruchamianej w osobnym
procesie. Tempest bierze wtedy z OpenGothic-Android (ten sam commit, już załatany jego nowszą łatką), więc CMake dostaje
`-DG3_TEMPEST_DIR=<lib/Tempest gospodarza> -DG3_TEMPEST_PATCHED=ON` i nie nakłada `patches/tempest-opengothic.patch`. Folder gry silnik
dostaje tak samo jak tutaj: w `g3path.txt` w folderze aplikacji (`getExternalFilesDir`), zapisuje go launcher gospodarza. Samodzielny
APK (`build-g3.sh`) działa jak dotąd.

**Budowanie na PC:** `cmake -S . -B build && cmake --build build`, uruchomienie: `build/gothic3/gothic3 "D:/…/Gothic 3/Data"`.
Wymaga Vulkan SDK (nagłówki i `glslangValidator`). Program `g3check` sprawdza odczyt pojedynczych plików.

## Narzędzia (Python 3)

W katalogu `tools/` znajdują się skrypty do badania danych gry:

```
python tools/g3pak.py Strings.pak            # lista plików w archiwum
python tools/g3pak.py Strings.pak out        # rozpakowanie do katalogu out
python tools/genomfle.py plik.tple           # właściwości szablonu / materiału
python tools/xcmsh.py model.xcmsh model.obj  # siatka -> OBJ
python tools/ximg.py tekstura.ximg           # tekstura -> DDS (+ PNG z Pillow)
python tools/g3node.py sektor.node           # obiekty sektora: siatka + macierz świata
python tools/g3world.py --meshes meshout --materials mat --images img --out geldern.glb geldern_cells Geldern_City  # fragment świata -> .glb
```

## Plan

1. ✅ Loader świata i podgląd mapy.
2. ✅ Aplikacja na Androida: renderer Vulkan, sterowanie dotykowe.
3. ✅ Postacie i animacje.
4. ⏳ Rozgrywka: walka (strojenie trafień, tarcza, inne bronie), SI, interakcje (drzwi, książki, rzemiosło, wytrych).
5. Dekompilacja `Script_Game.dll` / `Game.dll` (angr) dla brakujących systemów.

## Licencja

Kod źródłowy: [MIT](LICENSE). Gothic 3 i jego dane należą do THQ Nordic – [NOTICE.md](NOTICE.md).

## Próbki plików gry na telefonie (Termux)

```
termux-setup-storage            # raz: dostęp do pamięci telefonu
pkg install python
cd ~/Gothic-3-Android/tools
python probki.py NAZWA "WZORZEC" ["WZORZEC" ...]
```

Wynik trafia do `Download/probki_NAZWA.zip`. Pliki gry służą tylko do analizy – nie publikuj ich.

**Kod z innych projektów:** dekoder filmów Bink (`lib/bink`) pochodzi z OpenGothic (https://github.com/Try/OpenGothic,
licencja MIT); jak podaje jego autor, oparty jest na kodzie biblioteki ffmpeg (LGPL 2.1+) – szczegóły w `lib/bink/README.md`.
