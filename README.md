# Gothic-3-Android

Otwarta, pisana od zera reimplementacja silnika Genome pozwalająca uruchomić
**Gothic 3** na Androidzie (Vulkan, sterowanie dotykowe). Gra jest grywalna od początku: cały świat, postacie
z planem dnia, rozmowy z dubbingiem, zadania, walka wręcz i na odległość, magia, handel, nauka i zapis gry. Logika
oryginału jest odtwarzana z odczytanych wzorów `Script_Game.dll` / `Game.dll` / `Engine.dll`, część skryptów biegnie
w interpreterze kodu x86 z oryginalnej biblioteki.

> Wymagana własna kopia Gothic 3. Repozytorium nie zawiera żadnych danych gry – zobacz [NOTICE.md](NOTICE.md).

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
| Filmy | `.bik` (Bink) | ✅ dekoder z OpenGothic; filmy startowe i napisy końcowe wyłączone (sterowniki części telefonów padały na nich) |
| Logika gry | `Script_Game.dll` | ⏳ odtwarzana ze wzorów i interpretowana ([docs/walka.md](docs/walka.md)) |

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
| Interfejs | ✅ HUD i menu z grafik gry, sterowanie dotykowe z edytorem układu, dziennik z mapą, zadaniami miast i przewijaniem, profile jakości z `ge3.ini` + „Ultra” |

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

**Dane gry:** skopiuj na telefon cały folder `Data` z Gothic 3 (z łatkami `.p00`, `.p01`… i ewentualnymi modami
`.mod`; filmy z `Data/Video`) w dowolne miejsce. Pierwszy ekran aplikacji
prosi o dostęp do plików i pozwala wskazać folder gry albo jego folder `Data` (foldery z danymi oznaczone ★).
Wybór zapisuje się w `g3path.txt` w folderze aplikacji. Czerwony ekran = nie znaleziono danych;
log jest w `<folder Gothic 3>/Gothic3Android/Gothic3-log.txt` (obok `Data`, tam też zapisy gry w `saves/`); gdy tego folderu nie da się zapisać – w `Download/Gothic3-log.txt`.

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

## Plan

1. ✅ Loader świata, renderer Vulkan, sterowanie dotykowe.
2. ✅ Postacie, animacje, rozmowy, zadania.
3. ✅ Walka (wręcz, łuk, kusza), magia, handel, rzemiosło, drzwi i zamki.
4. ✅ Wydajność, szybki start i ustawienia graficzne (profile z `ge3.ini` + „Ultra”).
5. ⏳ Fabuła: przejście głównego wątku i zadań miast od początku do końca, jak w oryginale.
6. ⏳ Dopracowanie: brakujące stany SI i efekty czarów, wartości zgadywane zastępowane odczytanymi z DLL ([DoIT.md](DoIT.md)).
7. ⏳ Import zapisu z PC (dalsze etapy).

## Licencja

Kod źródłowy: [MIT](LICENSE), poza dekoderem filmów Bink w `lib/bink` – ten ma licencję LGPL 2.1 lub nowszą
([lib/bink/COPYING.LGPLv2.1](lib/bink/COPYING.LGPLv2.1)). Gothic 3 i jego dane należą do THQ Nordic – [NOTICE.md](NOTICE.md)
(tam też: jak port korzysta z `Script_Game.dll` gracza, nazwa „G3 Android” i ikona aplikacji, licencje w APK).

## Próbki plików gry na telefonie (Termux)

```
termux-setup-storage            # raz: dostęp do pamięci telefonu
pkg install python
cd ~/Gothic/g3/tools
python probki.py NAZWA "WZORZEC" ["WZORZEC" ...]
```

Wynik trafia do `Download/probki_NAZWA.zip`. Pliki gry służą tylko do analizy – nie publikuj ich.

**Kod z innych projektów:** dekoder filmów Bink (`lib/bink`) pochodzi z OpenGothic (https://github.com/Try/OpenGothic,
`common/bink`); jak podaje jego autor, oparty jest na kodzie biblioteki FFmpeg, dlatego ma licencję LGPL 2.1 lub nowszą,
nie MIT – szczegóły w `lib/bink/README.md`.
