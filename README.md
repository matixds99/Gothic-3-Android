# Gothic-3-Android

Otwarta, pisana od zera reimplementacja silnika Genome pozwalająca uruchomić
**Gothic 3** na Androidzie (Vulkan, sterowanie dotykowe). Aplikacja nazywa się **G3 Android**. Gra jest grywalna od
początku: cały świat, postacie z planem dnia, rozmowy z dubbingiem, zadania, walka wręcz i na odległość, magia, handel,
nauka i zapis gry. Logika oryginału jest odtwarzana własnym kodem z odczytanych wzorów `Script_Game.dll` / `Game.dll` /
`Engine.dll`; część skryptów biegnie w interpreterze kodu x86 na pliku `Script_Game.dll` z kopii gry gracza.

> **Projekt fanowski.** Gothic 3 jest znakiem towarowym i utworem THQ Nordic GmbH; grę stworzyło studio Piranha Bytes.
> Projekt nie jest z nimi związany ani przez nie wspierany. Do gry potrzebna jest własna, legalnie kupiona kopia
> Gothic 3 (Steam, GOG). Repozytorium i APK nie zawierają danych gry ani kodu oryginalnej gry – zobacz
> [Prawa autorskie i licencje](#prawa-autorskie-i-licencje) i [NOTICE.md](NOTICE.md).

## Stan prac

*Stan na 21 grudnia 2026, po Fix 1301 (szczegóły w [CHANGELOG.md](CHANGELOG.md), braki i wartości zgadywane
w [DoIT.md](DoIT.md)). Optymalizacja i ustawienia graficzne zakończone – dalej fabuła.*

### Formaty danych gry

| Element | Format | Stan |
|---|---|---|
| Archiwa | `.pak` (G3V0), łatki `.p00`…, mody `.mod` / `.m00`… (np. Quest Pack, Content Pack) | ✅ |
| Teksty / dialogi | `stringtable.ini` (UTF-16), tabela Quest Packa | ✅ |
| Szablony obiektów | `.tple` (GENOMFLE) | ✅ większość; ⏳ wariant `GENOMETP` |
| Siatki statyczne | `.xcmsh` | ✅ geometria, UV, normalne, uproszczone modele na odległość |
| Materiały | `.xshmat` | ✅ właściwości, mieszanie, wycinanie, mapy normalnych; ⏳ połączenia węzłów shaderów |
| Tekstury | `.ximg`, DDS interfejsu (DXT1/3/5) | ✅ (na Adreno zostają w DXT) |
| Drzewa | `.spt` (SpeedTree) | ✅ pnie, gałęzie, liście, poziomy szczegółów z pliku |
| Świat / sektory | `.node`, `.sec`, `.lrent`, `.lrentdat` | ✅ obiekty, postacie, skrzynie, światła, warstwy fabularne |
| Postacie | `.xact` | ✅ szkielety, skórowanie (na karcie graficznej), głowy z mimiką, warianty strojów |
| Animacje | `.xmot` | ✅ ruchy postaci, przedmiotów i drzwi, ruch ust w rozmowach |
| Filmy | `.bik` (Bink) | ✅ dekoder z OpenGothic (LGPL 2.1+, na podstawie FFmpeg); filmy startowe i napisy końcowe wyłączone (sterowniki części telefonów padały na nich) |
| Logika gry | `Script_Game.dll` | ⏳ odtwarzana ze wzorów własnym kodem; część skryptów wykonuje interpreter x86 na DLL z folderu gracza ([docs/walka.md](docs/walka.md)) |

### Rozgrywka

| System | Stan |
|---|---|
| Świat | ✅ cały świat z doczytywaniem w tle, pora dnia, pogoda, niebo, woda, ogień, światła, cienie, trawa, świat niskiej szczegółowości do 1 km |
| Bohater | ✅ chód, bieg, sprint, skok, upadek z wysokości, brodzenie i pływanie, skradanie, siadanie, spanie, jedzenie i picie |
| Walka wręcz | ✅ broń jedno- i dwuręczna, kombinacje, silny cios, parada, tarcza, powalenie, dobijanie, ogłuszenie; ⏳ część wartości stroiona z nagrań PC |
| Łuk i kusza | ✅ bohater i NPC, amunicja; ⏳ szczegóły przeładowania i balansu |
| Magia | ✅ runy, zwoje, księga zaklęć, nauka czarów, pociski, czary obszarowe, przywołania, PowerCast, parada kosturem; ⏳ części efektów (np. telekineza na mechanizmy) |
| SI postaci | ✅ plan dnia, percepcja, straże, przestępstwa i strefy, bitwy o miasta, drużyna i towarzysze, arena; ⏳ niektóre stany `ZS_*` |
| Rozmowy i zadania | ✅ dialogi z dubbingiem (lektor syntezatora dla kwestii bez nagrań), warunki, dziennik, nauczyciele, historia |
| Ekwipunek i handel | ✅ ekwipunek jak w oryginale, pancerze, biżuteria, pasek szybkiego wyboru, handel z wymianą jak na PC, kradzież kieszonkowa |
| Skrzynie, drzwi, zamki | ✅ łup losowany jak w `Game.dll`, klucze, wytrychy, drzwi z animacją, przeszukiwanie ciał |
| Rozwój postaci | ✅ doświadczenie, poziomy, atrybuty, perki, rzemiosło (kowadło, alchemia), odnawianie życia i many jak w skryptach |
| Zapis gry | ✅ miejsca z miniaturami; ⏳ import zapisu z PC (pierwszy etap: bohater) |
| Interfejs | ✅ HUD i menu z grafik gry (wczytywanych z plików gracza), sterowanie dotykowe z edytorem układu, dziennik z mapą, zadaniami miast i przewijaniem, profile jakości z `ge3.ini` + „Ultra” |

### Wydajność i grafika

- **Start:** świat wczytuje się za menu na osobnym wątku (menu nie zacina się); wynik jednorazowych odczytów (enklawy,
  miejsca stworzeń, punkty ucieczki) zapisywany w `Gothic3Android/cache-*.txt` – od drugiego startu świat gotowy w ok. 5 s
  zamiast ok. 27 s.
- **Rysowanie:** instancje z poziomami szczegółów drzew, trawy i modeli, trawa w dwóch przejściach i przerzedzana
  z odległością, cienie przycięte dla drobnych i dalekich obiektów, animacja postaci na karcie graficznej, postacie poza
  `Entity.ROI` usypiane jak w silniku.
- **Profile „Jakości grafiki”:** niska / średnia / wysoka / bardzo wysoka – wartości z `ge3.ini` gry (odległość, szczegóły
  obiektów, trawa, tekstury, cienie, efekty), dobrane testem wydajności na telefonie; **ultra** – dodatek portu ponad
  oryginał (2 km, rozdzielczość 3D 100 %, trawa 100 m, pełne korony drzew 3× dalej, mapa cieni 4096). Większe ekrany
  dostają rozdzielczość 3D przeliczaną po liczbie pikseli.
- **Pomiary (Snapdragon 8 Elite Gen 5, Adreno 840, 120 Hz):** ze sterownikiem telefonu ok. 55–80 fps na „bardzo
  wysokich”; ze sterownikiem **Turnip** (wczytywanym przez launcher OpenGothic-Android, „Sterownik GPU”) 112–120 fps,
  także na „ultra”. Dłuższa gra na „ultra” mocno grzeje telefon – na co dzień zalecane „wysokie”.
- **Testy w grze** (Opcje → Testy i logi): „Test wydajności” (wszystkie profile i opcje, plik `test-wydajnosci.txt`)
  i „Test renderowania” (kroki rysowania, wykrywa błędy sterownika, `test-renderowania.txt`); po crashu w rysowaniu gra
  sama włącza poziomy bezpiecznego rysowania.

Szczegóły i dalsze pomysły: [docs/plan_rysowania_swiata.md](docs/plan_rysowania_swiata.md).

## Aplikacja na Androida

Gra wczytuje dane prosto z archiwów `.pak` gry (i modów `.mod`) i od razu pokazuje menu główne (świat dochodzi w tle, z paskiem postępu przy wejściu do gry).

**Sterowanie:** gałka ruchu po lewej, rozglądanie przesunięciem palca, przyciski akcji (atak, parada, skok, sprint,
broń, ekwipunek, pasek szybkiego wyboru) – układ do zmiany w opcjach. Na PC mysz i klawiatura.

**Dane gry:** skopiuj na telefon cały folder `Data` z własnej kopii Gothic 3 (z łatkami `.p00`, `.p01`… i ewentualnymi modami
`.mod`; filmy z `Data/Video`) w dowolne miejsce. Pierwszy ekran aplikacji
prosi o dostęp do plików i pozwala wskazać folder gry albo jego folder `Data` (foldery z danymi oznaczone ★).
Wybór zapisuje się w `g3path.txt` w folderze aplikacji. Czerwony ekran = nie znaleziono danych;
log jest w `<folder Gothic 3>/Gothic3Android/Gothic3-log.txt` (obok `Data`, tam też zapisy gry w `saves/`); gdy tego folderu nie da się zapisać – w `Download/Gothic3-log.txt`.
Pliki gry zostają na telefonie: aplikacja tylko je czyta, obok `Data` zapisuje wyłącznie własne pliki (`Gothic3Android`:
log, zapisy, pamięć podręczna), a samodzielny APK nie ma nawet uprawnienia do internetu.

**Budowanie w Termuxie** (z gotowym środowiskiem OpenGothic-Android): `./build-g3.sh` – za pierwszym razem pobiera Tempest
i konfiguruje CMake tym samym toolchainem co `~/OpenGothic-Android/build/android`. APK trafia do `Download/Gothic3.apk`.

**Wbudowane w OpenGothic-Android:** ten sam silnik jest też trzecią grą w jednej aplikacji
[OpenGothic-Android](https://github.com/borsuczyna/OpenGothic-Android) (kafelek „Gothic 3” obok Gothic 1 i 2). Repozytorium jest tam
podmodułem `g3/` i buduje się jako osobny projekt CMake do biblioteki `libgothic3.so` (cel `gothic3`), uruchamianej w osobnym
procesie. Launcher gospodarza pozwala wybrać własny sterownik Vulkan (Turnip, paczka `.zip` z `meta.json`); linia `GPU:` w logu
gry mówi, o jaki sterownik prosił launcher i który faktycznie działa. Tempest bierze wtedy z OpenGothic-Android (ten sam commit, już załatany jego nowszą łatką), więc CMake dostaje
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

Narzędzia działają na plikach z własnej kopii gry. Rozpakowane i przekonwertowane pliki (modele, tekstury, dźwięki,
teksty) nadal należą do THQ Nordic: służą tylko do analizy – nie publikuj ich i nie dodawaj do repozytorium, zgłoszeń
ani PR-ów. `tools/ghidra` dekompiluje lokalnie DLL z własnej kopii gry; DLL i wynik dekompilacji zostają poza
repozytorium, a do repozytorium trafia tylko własny opis (adresy, zasady, wartości) w `docs/`. `tools/g3logger` to
zastępczy `Script_Game.dll` dla gry na PC: ładuje oryginał z folderu gracza i zapisuje jego wywołania (obserwacja
działającej gry).

## Plan

1. ✅ Loader świata, renderer Vulkan, sterowanie dotykowe.
2. ✅ Postacie, animacje, rozmowy, zadania.
3. ✅ Walka (wręcz, łuk, kusza), magia, handel, rzemiosło, drzwi i zamki.
4. ✅ Wydajność, szybki start i ustawienia graficzne (profile z `ge3.ini` + „Ultra”).
5. ⏳ Fabuła: przejście głównego wątku i zadań miast od początku do końca, jak w oryginale.
6. ⏳ Dopracowanie: brakujące stany SI i efekty czarów, wartości zgadywane zastępowane odczytanymi z DLL ([DoIT.md](DoIT.md)).
7. ⏳ Import zapisu z PC (dalsze etapy).

## Prawa autorskie i licencje

- **Gra.** Gothic 3 i Gothic 3: Zmierzch Bogów są znakami towarowymi i utworami THQ Nordic GmbH; gry stworzyło studio
  Piranha Bytes. Projekt jest fanowski, niezwiązany z THQ Nordic ani Piranha Bytes i przez nie niewspierany. Nazwa
  Gothic 3 mówi tylko, z jaką grą port działa. Aplikacja nazywa się „G3 Android”, a jej ikona została wygenerowana dla
  projektu (nie jest logo ani grafiką gry).
- **Kod portu:** licencja [MIT](LICENSE). Obejmuje tylko kod tego repozytorium, nie grę ani jej dane.
- **Dane i pliki programu gry.** Repozytorium i APK nie zawierają danych gry (archiwa, modele, tekstury, dźwięki,
  teksty, skrypty) ani kodu oryginalnej gry; wszystko to aplikacja czyta w czasie działania z kopii gracza. Skrypty gry
  (`Script_Game.dll`) wykonuje własny interpreter x86 projektu (`src/x86`, `src/gamedll.cpp`), a funkcje silnika, które
  wywołują, są napisane w projekcie (`Engine.dll` i `Game.dll` nie są ładowane). DLL nie jest nigdzie kopiowany,
  zapisywany ani wysyłany. Na potrzeby współdziałania repozytorium zawiera tylko nazwy i adresy funkcji skryptów
  (`src/gamescript_index.inc`), adresy i wartości części stałych oraz nazwy importowanych funkcji silnika. Działanie
  gry jest opisane własnymi słowami (`docs/`: adresy, zasady, wartości); kod z dekompilacji nie jest publikowany.
- **Kod z innych projektów** (szczegóły w [NOTICE.md](NOTICE.md)):
  - dekoder filmów Bink (`lib/bink`) z [OpenGothic](https://github.com/Try/OpenGothic) (`common/bink`), oparty na
    dekoderze z FFmpeg – dlatego licencja **LGPL 2.1 lub nowsza**, nie MIT
    ([lib/bink/COPYING.LGPLv2.1](lib/bink/COPYING.LGPLv2.1), autorzy w [lib/bink/README.md](lib/bink/README.md));
  - [Tempest](https://github.com/Try/Tempest) (MIT), pobierany do `lib/Tempest`, z łatką `patches/tempest-opengothic.patch`
    z [OpenGothic-Android](https://github.com/matixds99/OpenGothic-Android) (MIT);
  - [miniz](https://github.com/richgel999/miniz) (MIT), `lib/miniz`;
  - fragmenty OpenGothic i OpenGothic-Android (MIT; OpenGothic © 2019 Try, autorzy OpenGothic-Android): most do
    syntezatora mowy (`src/tts.cpp`, `android/java/org/gothic3/android/Tts.java`), przeliczanie barw klatek filmu
    (`shader/bink.frag`), profile śladów strzał (`src/ranged.cpp`); `shader/link_shaders.cmake` z przykładów Tempesta (MIT);
  - ikony przycisków: [assets/icons/CREDITS.md](assets/icons/CREDITS.md) (MIT, CC0; tam też uwaga o Font Awesome, CC BY 4.0);
  - z projektów na GPL (`gothic3sdk`, `g3dit`) bierzemy tylko fakty (nazwy, układy pól, formaty), sprawdzone w DLL i
    `.pak`; ich kodu nie kopiujemy.
- **W aplikacji:** ekran „O projekcie” podaje właściciela gry i licencje; każdy APK zawiera w `assets/licenses` pliki
  `LICENSE`, `NOTICE.md` i licencję `lib/bink`.
- **Dla współtwórców:** nie dodawaj plików gry (archiwów, rozpakowanych modeli, tekstur, dźwięków, tekstów dialogów),
  DLL gry ani wyników dekompilacji – ani do repozytorium, ani do zgłoszeń i PR-ów. Kod z innych projektów tylko na
  zgodnej licencji i z podaniem źródła (komentarz w kodzie i wpis w [NOTICE.md](NOTICE.md)).

## Próbki plików gry na telefonie (Termux)

```
termux-setup-storage            # raz: dostęp do pamięci telefonu
pkg install python
cd ~/Gothic/g3/tools
python probki.py NAZWA "WZORZEC" ["WZORZEC" ...]
```

Wynik trafia do `Download/probki_NAZWA.zip`. To pliki gry z Twojej kopii: służą tylko do prywatnej analizy – nie
publikuj ich i nie dodawaj do repozytorium, zgłoszeń ani PR-ów. Z opcją `--list` skrypt zapisuje same nazwy i rozmiary
plików (`Download/lista_NAZWA.txt`, bez danych gry) – taką listę można przesłać.
