# Plan: nowy sposób rysowania świata (wydajność)

Stan na 15.12.2026, po Fix 1052. Dokument dla kolejnej sesji pracy nad portem.
Zasady repo (CLAUDE.md) obowiązują dalej: wartości gry tylko z plików gry, nasze dodatki `[nasze]`,
zgadywane `[zgad]`, wpisy w DoIT.md, każda poprawka z własnym numerem w CHANGELOG.md (sprawdzić numer
na `origin/dev` przy wypychaniu).

## 1. Co już wiemy (pomiary z telefonu)

Telefon: Snapdragon 8 Elite Gen 5, Adreno 840, ekran 2608x1200, 120 Hz.

Test „sam świat” (Fix 1051: bez postaci, logiki, skryptów i walki) i liczniki z Fix 1052
(`profile: draw_binds ... world_calls= world_tris= world_objects= too_small=`):

| Widok | world_calls | world_tris | FPS |
|---|---|---|---|
| w dół / na morze | 150–300 | 0,2 mln | 103–107 |
| na ląd | 1800–3700 | 1,0–2,2 mln | 58–81 |

Wnioski:
- FPS zależy prawie wyłącznie od tego, ile świata jest w kadrze. Postacie i logika to mniejsza część.
- Rozdzielczość 3D (55–100%), cienie i limit nic nie zmieniają: karta nie jest ograniczona pikselami.
- Procesor: `draw_split_ms world=` 4–6 ms przy ~3000 wywołań, czyli ~2 µs na wywołanie (Tempest: push
  constants + rekord rysowania na każdą część każdego obiektu).
- Karta: ~2 mln trójkątów na klatkę, `gpu_wait` + `present` ~4–6 ms niezależnie od rozdzielczości.
- Dodatkowo `logic_split_ms rest=` 2–3 ms nawet w teście „sam świat” (do zbadania osobno, pkt 6).

Cel: na lądzie < 500 wywołań i < 0,7 mln trójkątów; wtedy 100+ fps poza miastem.

## 2. Gdzie jest kod rysowania

- `src/world.cpp`, `World::draw(...)` (szukaj `void World::draw(`):
  - lambda `culled` – zasięg, `maxDist*vegScale` roślin, `sizeCull` (Fix 1052), frustum `seen`;
  - lambda `drawOne` – na każdą część (`mesh->parts`) osobne `enc.setPushData(push)` + `enc.draw(vbo,ibo,first,count)`;
    w `push.model` czwarta kolumna niesie parametry: `[3]` cutoff, `[7]` odległość mgły, `[11]` skala UV,
    `[15]` tryb (wiatr 3/4, teren 2, woda 1, mieszane 5–7, duch +100);
  - lambda `drawCells` – w przejściu pełnym zbiera `visCache` (wskaźniki na `Instance` ze wszystkich komórek)
    i **sortuje je co klatkę** po teksturze i siatce; przejścia mieszane i wodne używają tej samej listy;
  - dalej: `horizon` (świat niskiej szczegółowości), bohater, pociski, przedmioty, postacie (lista `people`).
- `World::drawShadow(...)` – to samo dla mapy cieni (każda część osobno).
- `src/world.h`: `struct Part` (first, count, tex, tex2, normal, cutoff, uvScale, sway, water, blend, drawGen...),
  `struct GpuMesh` (vbo, ibo, parts, center, radius, passMask), `struct Instance` (mesh, model, center, radius,
  maxDist, noRelief, ghost), `struct Cell` (instances), `struct Push` (mvp, model – 2 x mat4), `struct SceneUbo`.
- `shader/mesh.vert` / `mesh.frag` – `layout(push_constant) Push { mat4 mvp; mat4 model; }`,
  `binding 2` Scene UBO; `gl_Position = push.mvp * vec4(p,1)`; świat: `push.model * vec4(p,1)`.
  Macierze gry są wierszowe i wysyłane bez zmian: w GLSL czytane kolumnowo dają poprawne `M * v`.
- `src/viewer.cpp`: potoki `pso` (~linia 112), `psoWater` (~120), `psoShadow` (~205);
  ramka w `Viewer::render()` – `world->draw(...)` dwa razy (pełny świat, potem woda), `MaxFramesInFlight = 2`
  (`viewer.h`), bufory na ramkę indeksowane `frame` (wzór: `sceneUbo[frame]`).
- Liczniki: `World::Stats` (`calls, tris, instances, sizeCulled`), linia profilu w `Viewer::render()`
  (szukaj `profile: draw_binds`).

## 3. Krok 1 (największy zysk): instancing

**Stan (Fix 1053): zrobione punkty 1–6** – `World::draw` → `drawCells` grupuje `visCache` po (siatka, `noRelief`),
modele do `instBuf[instSlot]` (Upload-heap SSBO, sloty 0/1 = klatki w locie, 2 = zrzuty/miniatury zapisu),
`drawInstanced` rysuje część × wszystkie instancje (`psoInst`, `psoBlendInst`, `psoAddInst`; duch po staremu).
`SceneUbo.viewProj` (C++ i `common.glsl`) wypełniane w trzech miejscach `Viewer`. Pomiar (15.12): na lądzie
`world_calls` 340–770 zamiast 1800–3700, obraz bez zmian. **Pkt 7 (cienie) – Fix 1054**: `drawShadow` grupuje komórki
tak samo (`shadow_inst.vert`, `Scene.shadowVP`, bufory `shadowInstBuf`).

Ten sam model (drzewo, kamień, kępa trawy, płot) występuje setki razy. Rysować go jednym wywołaniem.

Tempest (`Engine/graphics/encoder.h` w Try/Tempest) już to umie:
- `enc.draw(vbo, ibo, offset, count, firstInstance, instanceCount)`;
- `StorageBuffer` (`device.ssbo(...)`) i `enc.setBinding(id, storageBuffer, offset)`;
- w shaderze `gl_InstanceIndex` (w Vulkanie zawiera już `firstInstance`).

Plan:
1. **Dane instancji**: na ramkę jeden `StorageBuffer` (po jednym na `MaxFramesInFlight`, rosnący
   z zapasem, np. x1,5) z tablicą `struct InstData { mat4 model; vec4 extra; }` – `model` z czwartą kolumną
   wyzerowaną do (0,0,0,1), `extra.x` duch (alpha lub -1), `extra.y` noRelief. Wypełniać na CPU w `drawCells`
   i wysyłać raz na ramkę (`update`). Uwaga: Tempest `StorageBuffer::update` kopiuje pod mutexem strony –
   jedna duża kopia na ramkę, nie wiele małych.
2. **Grupowanie**: zamiast sortować `visCache` co klatkę, zbudować grupy `mesh -> lista instancji`
   (np. `std::unordered_map<const GpuMesh*, std::vector<uint32_t>>` czyszczony bez zwalniania pamięci,
   albo sort po `mesh` jak teraz, ale wtedy kolejne instancje tej samej siatki leżą obok siebie).
   Dla każdej grupy: zapisać instancje kolejno do bufora, zapamiętać `first` i `n`.
3. **Rysowanie**: na grupę i część: jedno `setPushData` (parametry części: cutoff, mgła, UV, tryb – w
   `push.model` jak teraz, ale `push.mvp` niepotrzebne) i jedno
   `enc.draw(mesh->vbo, mesh->ibo, part.first, part.count, first, n)`.
4. **Shader**: nowy `shader/mesh_inst.vert` (kopia `mesh.vert`): `layout(binding = 5, std430) readonly buffer
   Inst { InstData inst[]; };` (numer wiązania sprawdzić z `mesh.frag` – wolne miejsce); `mat4 M = inst[gl_InstanceIndex].model;`
   świat `M * vec4(p,1)`, `gl_Position = scene.viewProj * world`. Do `SceneUbo` (C++ w `world.h` i GLSL)
   dodać na końcu `float viewProj[16]` (std140, mat4 – wyrównanie 16 B, uważać na kolejność pól po obu
   stronach) i wypełniać w `Viewer::render()` (`lastVp`). Parametry części dalej z `push.model[..][3]`.
   Wiatr (`mode 3/4`) liczy `wp` z `M` instancji – działa bez zmian. Dodać shader do `shader/CMakeLists.txt`
   / `link_shaders.cmake` jak pozostałe.
5. **Nowy potok** `psoInst` w `viewer.cpp` (ten sam `RenderState` co `pso`, wierzchołek `mesh_inst.vert`,
   fragment `mesh.frag`). Woda i przejścia mieszane mogą na początku zostać po staremu (jest ich mało).
6. **Co zostaje po staremu**: postacie (skinning, ich siatki są per postać), bohater, pociski, przedmioty
   na ziemi, horyzont, części mieszane (kolejność rysowania), woda. Najpierw instancing tylko dla
   `drawCells` w przejściu pełnym.
7. **Cienie**: `drawShadow` tak samo (osobny `shadow_inst.vert` albo ten sam z flagą) – zysk mniejszy, bo
   mapa cieni rysowana co drugą klatkę, ale przy cieniach „wysokie” warto.
8. **Kontrola**: linia `profile: draw_binds` – `world_calls` powinno spaść z ~3000 do kilkuset przy tym
   samym `world_objects`. Obraz musi wyglądać identycznie (porównać zrzuty przed/po w tym samym miejscu:
   Ardea, start gry; wybrzeże ok. 86134,14216).

Ryzyka: limit rozmiaru SSBO (kilka tysięcy instancji x 80 B = setki KB – w porządku), wyrównanie std430
dla `mat4`+`vec4` (80 B, OK), zgodność `gl_InstanceIndex` z `firstInstance` na Adreno (Vulkan: wlicza
`firstInstance` – OK; gdyby nie, dodać `firstInstance` do push).

## 4. Krok 2: mniej trójkątów – drzewa na odległość

**Stan (Fix 1055):** `Engine.dll`: `eCWraper_SpeedTreeRT::UpdateLoD` (0x1020b050) wpisuje kamerę i woła
`CSpeedTreeRT::ComputeLodLevel` (0x102c5b80): LoD = 1 − (d − near)/(far − near), przycięte. Blok LoD `.spt`: 9000
początek, 9001 koniec, 9002/9003/9004/9009 po 4 B, 9005 podblok „engine lod” (0x102c6e50, tokeny 9007–9014).
Port: `GpuMesh::lodNear/lodFar/lodAt`, `Part::lodCount` (przedrostki indeksów), grupy instancji według LoD.
Pozostało: sprawdzić w logu `tree LoD …`, czy 9002/9003 to odległości; ewentualnie mniej trójkątów trawy (krok 3).

- Drzewa SpeedTree (`.spt`, w logu `tree ...: N levels, T triangles, L leaf cards`) mają 400–21 800
  trójkątów i są rysowane zawsze w pełnej postaci.
- Sprawdzić w plikach gry, czy `.spt` / `eCSpeedTree_PS` mają poziomy LOD lub odległości LOD
  (SpeedTree RT 4.x ma `LodLevels`, `LodRange` – jeśli są w pliku, użyć ich; to wartości gry).
- Jeśli nie ma: `[nasze]` – dalej niż ~60–80 m rysować tylko pień i co drugą/trzecią kartę liści
  (osobny zakres indeksów zbudowany przy wczytaniu: `Part` z mniejszym `count`), a dalej niż ~200 m
  sam pień albo nic dla małych drzew (`sizeCull` już część usuwa).
- Kontrola: `world_tris` z ~2 mln do < 0,8 mln na lądzie.

## 5. Krok 3: trawa i małe rośliny

**Stan (Fix 1056):** zamiast `[nasze]` rzedzenia – wartości gry: co n-ta kępa według `VegetationQuality` (0x1027d830,
tablica {4, 2, 1}) i zasięg `VegetationViewRange` z `ge3.ini` (4000 / 5000 / 6500 / 7500); opcja „Trawa” = profile gry.
Zanikanie alfą (FadeOutStart 65–75 % zasięgu) – jeszcze nie.

- `Instance.maxDist` (rośliny) x `vegScale` (opcja „Trawa”: 0,55 / 1 / 1,6). Przy instancingu trawa
  będzie tania w wywołaniach, ale nadal droga w trójkątach i nakładaniu się (przezroczystość z alpha-test).
- `[nasze]` rzedzenie z odległością: dalej niż połowa `maxDist` rysować co drugą kępę (stały wybór po
  indeksie, żeby nie migało), opcjonalnie skrócić `maxDist` na „niskich”.

## 6. Pozostałe koszty (po krokach 1–3)

- `logic_split_ms rest=` 2–3 ms nawet w teście „sam świat”: w `Viewer::render()` między `fence.wait()` a
  `profSplit.logic` są: `updateWeather`, `updatePrecipitation`, `updateChest`, `updateDoors`,
  `interactUpdate`, `storyUpdate`, `engineEventsTick`, `sleepUpdate`, `takeShouts`, strumieniowanie
  komórek. Zmierzyć dopisując pola do istniejącej linii `logic_split_ms` (nie dodawać nowych loggerów).
- `visCache` – przejście przez wszystkie instancje wszystkich komórek (60–80 tys.) co klatkę. Po
  instancingu: trzymać listy per komórka już pogrupowane po siatce (budowane raz przy wczytaniu komórki).
- `present` 2–4 ms: swapchain FIFO; sprawdzić liczbę obrazów swapchaina (3 zamiast 2 pozwala CPU nie
  czekać na vsync).
- Postacie w mieście: `pose_skin` 4–5 ms – dalsze postacie pozować rzadziej (Fix 1046 już robi część).

## 7. Zrobione w tej serii (Fix 1036–1052) – w skrócie

- 1039 / łatka Java (EngineActivity) – 120 Hz działa (pomiary 103–107 fps).
- 1040 szybkie zapytania o podłoże; 1041 pula wątków do pozowania postaci; 1046 LOD animacji.
- 1047 rozdzielczość 3D; 1048 `APerformanceHint` (sesja przyjęta na telefonie).
- 1049 dalekie postacie co 16. klatkę, dane walki bohatera z pamięci; 1050 walka tylko dla wczytanych postaci.
- 1051 opcja „Test - sam świat”; 1052 pomijanie obiektów za małych + liczniki wywołań/trójkątów.

Wszystkie poza 1039/1047/1048/1051/1052 (sprawdzone pomiarami) – „kompiluje się, w grze nie sprawdzone”
w sensie szczegółów działania; ogólnie gra po nich działa (logi z 15.12).

## 8. Ustawienia graficzne: port a `ge3.ini` / `Game.dll` (Fix 1057)

`gCGameApp::OnInitializeEngine` (`Game.dll` 0x1000c980) czyta profil z `[Options.Custom]` (wartości jak w
`[Options.Low|Medium|High|VeryHigh]`) i liczby z `[Option.Sliders]`. Przykład: `DistanceHigh` 2 → `_Medium`,
3 → `_High`, inaczej `_Low`, ograniczone do 50000 (0x103085d0).

| opcja gry | Low / Medium / High / VeryHigh | co znaczy (ge3.ini) | port | zgodność |
|---|---|---|---|---|
| DistanceHigh | 1 / 2 / 3 / 3 | odcięcie szczegółowych obiektów 6000 / 8000 / 10000 cm | „Odległość widzenia” 300 / 450 / 600 m (szczegółowe komórki) | **nie** – port rysuje szczegółowy świat 5–6× dalej |
| DistanceLow | 1 / 2 / 3 / 3 | odcięcie świata niskiej szczegółowości 25000 / 50000 / 100000 cm | horyzont od 200 m (`loadRadius`) do odległości widzenia | **nie** |
| ObjectDetails | 1 / 2 / 3 / 4 | `fScreenObjectDistanceCulling` 0,045 / 0,02 / 0,008 / 0,002, `fRangedBaseLoDOffset` −200 / 100 / 400 / 800, LoD siatek i animacji 0 / 0 / 2 / 2 | `sizeCull` 0,003 / 0,002 / 0,0012 z odległości widzenia (nasze, Fix 1052) | **nie** – wzór `ScreenObjectDistanceCulling` w `Engine.dll` nieodczytany |
| TextureQuality | 1 / 2 / 2 / 3 | `imagequality.ini` LOD-Quality | „Jakość tekstur” 0 / 1 / 1 / 2 | tak |
| TextureFilter | 0 / 1 / 2 / 4 | liniowe, anizotropia 2× / 4× / 16× | od Fix 1057: liniowe / anizotropowe (Tempest: bez poziomu) | częściowo |
| VegetationQuality / ViewRange | 0 / 1 / 3 / 3 i 1 / 2 / 3 / 4 | co n-ta kępa, 4000–7500 cm | „Trawa” (Fix 1056) | tak |
| ShadowQuality | 0 / 1 / 3 / 4 | (poziomy cieni silnika – nieodczytane) | „Cienie” wył. / mapa 1024 / 2048 | częściowo (0 → wył., reszta nasza) |
| Bloom | 0 / 1 / 1 / 2 | wył. / Bloom / HDR | od Fix 1057 profil ustawia „Efekty” | tak |
| DepthOfField | 0 / 0 / 1 / 1 | głębia ostrości (`Render.DOFStart` 2000, `DOFEnd` 12000) | „Głębia ostrości” (Fix 1622) | tak |
| Antialiasing, Noise, ColorGrading | 0,0,0 / … / VeryHigh: 1,1,0 | EdgeBlur, ziarno, tablica kolorów | „Wygładzanie krawędzi”, „Szum obrazu”, „Korekcja kolorów” (Fix 1622–1623) | tak (Medium/High z `ge3.ini` gracza, bez niego 0) |
| Feedback | VeryHigh: 1 | ramka małego życia i trucizny | zawsze (Fix 1410, Fix 1624 w przebiegu końcowym) | częściowo (bez opcji) |
| LensFlare | 0 we wszystkich | – | brak | **brak** |
| – | – | – | „Relief tekstur”, „Strefa daleka”, „Rozdzielczość 3D” | nasze (gra ich nie ma) |

Największa rozbieżność to odległości: gra rysuje szczegółowe obiekty tylko do 60–100 m, a dalej świat niskiej
szczegółowości do 250–1000 m. Port ma szczegółowe komórki do 300–600 m. Przeniesienie wymaga, żeby horyzont zaczynał
się od `fFarClippingPlane`, a nie od 200 m (łaty horyzontu mają ~340 m, `Render.PrefetchGridCellSizeLowPoly` 34000,
więc odcinanie po środku łaty zostawiłoby dziury) – osobny krok.

## 9. Dalej: uproszczone modele i odcinanie małych obiektów jak w silniku (odczytane częściowo)

- Fix 1058: `visCache` po kwadratach komórek (`Cell::chunks`, 1250 cm, rośliny osobno) – pkt 6 planu.
- `.xlmsh` (`eCResourceMeshLoD_PS`): port bierze tylko pierwszy poziom. Wybór poziomu w silniku:
  `eCRenderContextMesh::CalculateLoDStage` (`Engine.dll` 0x101d9080) – wartość `eSEntityLoDInfoDesc[0]` (pole LoD)
  porównana z tablicą 0x104263d8 {0,25; 0,04125; 0,007812; 0,003407; 0,00095}: > 0,04125 → poziom 0, do 0,0078 → 1,
  do 0,0034 → 2, do 0,00095 → 3, mniej → ostatni (ograniczone liczbą poziomów). Pole LoD
  (`eCFrustumElementItem::CalculateLoDArea` 0x101a2f00) = [baza kadru +0x1a4] × [pole obiektu na ekranie, pole 0
  elementu] × [encja +0x128] × [siatka +0x48 – `LoDScale`?].
- Odcinanie małych obiektów: `eCFrustumFilter::CullSmallObjects` (0x101ac6d0): próg = [encja +300] × [filtr +0x34 –
  `ScreenObjectDistanceCulling`?] × [siatka +0x4c]; pole ≥ próg – widoczny, w paśmie `DAT_10488760` poniżej – zanika,
  niżej – odcięty.
- Brakuje: jak silnik liczy „pole obiektu na ekranie” (pole 0 `eCFrustumElementItem`, wypełniane w bazie kadru) i co
  leży w polach encji +0x128 / +300 – bez tego progi gry nie dają się przenieść. Potem: wczytać poziomy `.xlmsh` jako
  osobne `GpuMesh`, wybierać według tablicy, odcinać według `ObjectDetails` (zamiast `sizeCull`).

## 10. Uproszczone modele i małe obiekty jak w silniku (Fix 1071)

Porównanie loggerem PC (Fix 1070): oryginał na niskich 130–470 tys. trójkątów na klatkę, port 0,6–1,5 mln. Odczytane z
`Engine.dll`:

- `eCFrustumFilter::CalculateAreaFactor` (0x101ac5a0): A = π·(r / g)², obcięte do 0..1; r – promień kuli encji (+0x100),
  g – głębokość środka wzdłuż kierunku widoku (0 → 1e-5);
- `eCFrustumElementItem::CalculateLoDArea` (0x101a2f00): v = `GlobalVisualLoDFactor` (baza +0x1a4) · A · `VisualLoDFactor`
  encji (+0x128) · `VisualLoDFactor` kontekstu (`eCContextBase` +0x48); oba ostatnie domyślnie 1,0;
- `eCRenderContextMesh::CalculateLoDStage` (0x101d9080): progi 0,25 / 0,04125 / 0,007812 / 0,003407 / 0,00095;
- `eCFrustumFilter::CullSmallObjects` (0x101ac6d0): T = `ScreenObjectDistanceCulling` · `ObjectCullFactor` encji (+0x12c) ·
  kontekstu (+0x4c); A ≥ T – widoczny, 0,6·T..T – zanika, niżej – odcięty;
- `ge3.ini [Option.Sliders]`: `ObjectDetails.fGlobalVisualLoDFactor` 0,01 / 0,01 / 0,01 / 1,0 (Low..VeryHigh) – poza
  „bardzo wysokimi” obiekt nawet na cały ekran ma co najwyżej poziom 1; `fScreenObjectDistanceCulling` 0,045 / 0,02 / 0,008 /
  0,002.

## 11. Drzewa w silniku – instancing i LoD (Fix 1109, odczyt Engine.dll)

- `eCRenderContextSpeedTree::Render` (0x101e78f0) tylko dopisuje drzewo do kolejki jego modelu
  (`eCSpeedTreeRenderBuffer::AddToRenderQueue` 0x10206cd0). `eCSpeedTreeRenderBuffer::Render` (0x10206dd0) sortuje
  kolejkę (`SortInstances` 0x10206d40: najpierw liczba całkowita +0xac kopii, potem jej LoD) i rysuje kolejno gałęzie,
  liście-frondy i liście (`RenderBranches/Fronds/Leafs`) z `eEShaderMaterialInstancing` – kopie tego samego poziomu
  jednym wywołaniem (sprzętowy instancing D3D9, częstotliwość strumienia `0x40000000 | n`). Port robi to samo od
  Fix 1053–1055 (grupy instancji według LoD).
- Liście (`RenderLeafs` 0x10207510): każda kopia ma dwa poziomy liści (+0x88/+0x90 i +0xc4/+0xcc) z wagą – przejście
  między poziomami przez zanikanie alfą. Port od Fix 1113: karty pomijane przez następny poziom zanikają progiem alfy na
  ostatnich 10 % zakresu (pasmo nasze).
- Billboardy: `GetBillboardGeometry` (0x1020b140) woła tylko `eCVegetation_Mesh::SetResourceMesh` (0x10288d00) –
  rośliny systemu roślinności; drzewa jako encje billboardów nie mają.
- `ComputeLodLevel` (0x102c5b80): odległość od kamery (0x10602e50) do drzewa, LoD = 1 − (d − [+0x44]) /
  ([+0x40] − [+0x44]), przycięte do 0..1. `+0x40` (daleka) z tokenu 16009, `+0x44` (bliska) z 16010 pliku `.spt`
  (parser bloku 16000 w 0x102c76xx).

## 12. Plan: lepszy świat na profilach „Wysokie” i „Bardzo wysokie” (21.12.2026)

Zgłoszenie użytkownika po teście z innym sterownikiem graficznym (zaimportowanym jak w OpenGothic): na nowym
sterowniku telefon trzyma 120 fps prawie wszędzie, więc dotychczasowy limit był w dużej części kosztem sterownika
Adreno, a nie silnika. Zapas wydajności chcemy oddać w obraz – **tylko w profilach „Wysokie” i „Bardzo wysokie”**
(oraz „Własne”, gdy gracz sam podniesie suwaki). „Niskie” i „Średnie” zostają bez zmian (telefony ze zwykłym
sterownikiem, tester z Adreno 840 i sterownikiem V@0842.19.11).

Wzór: zrzut z Winlatora (PC, ustawienia wysokie) – pełne drzewa daleko na wzgórzach, gęsty las na horyzoncie,
trawa do kilkudziesięciu metrów. U nas drzewa przerzedzają się i znikają wcześniej, a dalekie zbocza są gołe.

Kolejność: **najpierw drzewa**, potem tekstury, na końcu trawa – po każdym kroku test wydajności (Testy i logi →
„Test wydajności”) na obu sterownikach i porównanie zrzutów w tym samym miejscu (wybrzeże pod Ardeą, widok na las).

### 12.1 Drzewa dalej (krok 1)

Stan: drzewa SpeedTree mają poziomy LoD z pliku `.spt` (tokeny 16009 / 16010, Fix 1109), zanikanie liści między
poziomami (Fix 1113), odcinanie małych obiektów `sizeCull` (Fix 1052/1071) i cienie przycięte z odległością (Fix 1261).

Do zrobienia:
1. Sprawdzić w logu (`tree LoD …`, `profile: draw_binds … too_small=`), co dziś usuwa dalekie drzewa: zasięg
   komórek („Odległość widzenia”), `sizeCull`, koniec ostatniego poziomu LoD czy przerzedzenie roślin (Fix 1268 –
   drzewa nie powinny go dostawać; sprawdzić, czy `InstGroup.veg` nie obejmuje drzew).
2. Dla „Wysokich”/„Bardzo wysokich”: progi odcinania jak w grze na tych ustawieniach – `ge3.ini [Option.Sliders]`
   `ObjectDetails.fScreenObjectDistanceCulling` 0,008 / 0,002 i `fGlobalVisualLoDFactor` (sekcja 10), zamiast naszego
   `sizeCull`. To wartości gry, nie nasze.
3. Drzewo za ostatnim poziomem LoD rysowane dalej w najtańszej postaci (ostatni poziom liści, bez cienia) aż do końca
   odległości widzenia, zamiast znikać. `[nasze]`, jeśli silnik tak nie robi – sprawdzić w `eCSpeedTreeRenderBuffer`
   (0x10206dd0), czy gra odcina drzewa na `+0x40` (daleka odległość LoD), czy rysuje je dalej.
4. Świat niskiej szczegółowości (horyzont, `.xlmsh` low-poly): sprawdzić, czy łaty horyzontu mają własne lasy
   (na zrzucie z Winlatora daleki las wygląda na część horyzontu). Jeśli tak – rysować je na tych profilach do
   `DistanceLow` gry (50000 / 100000 cm, sekcja 8).
5. Kontrola: `world_tris`, `inst_calls`, `shadow_tris`, fps z linii `profile:` przed i po; zrzut porównawczy.

### 12.2 Lepsze tekstury (krok 2)

Stan: „Jakość tekstur” 0 / 1 / 2, profile {1, 2, 2, 2}; gra (`TextureQuality`) ma na „Bardzo wysokich” 3
(`imagequality.ini` LOD-Quality – sekcja 8).

Do zrobienia:
1. Odczytać, co LOD-Quality 3 zmienia w grze (`imagequality.ini`, czytnik w `Engine.dll`): pełna rozdzielczość
   bez zrzucania poziomów mip, większy limit rozmiaru, inne tekstury dalekie?
2. Dodać poziom 3 „pełne” tylko dla „Bardzo wysokich” (i „Wysokich”, jeśli pamięć pozwoli). Sprawdzić
   `process_rss_kib` w linii `profile:` – na telefonie nie przekraczać ~1,5 GB.
3. Filtrowanie: `TextureFilter` gry 2× / 4× / 16× (anizotropia) – w Tempest tylko wł./wył.; sprawdzić, czy da się
   ustawić poziom anizotropii dla tych dwóch profili.

### 12.3 Trawa dalej (krok 3, „zobaczymy co będzie”)

Stan: zasięg trawy z `VegetationViewRange` gry (4000 / 5000 / 6500 / 7500 cm, Fix 1056), przerzedzanie z odległością
(Fix 1268: co druga kępa za 1/3 zasięgu, co czwarta za 2/3, 5 m zanikania), dwa przejścia (Fix 1267).

Do zrobienia (tylko „Wysokie”/„Bardzo wysokie”):
1. Przesunąć progi przerzedzania dalej (np. 1/2 i 3/4 zasięgu) albo wyłączyć pierwsze przerzedzenie – `[nasze]`.
2. Ewentualnie zasięg ponad wartość gry – tylko jeśli test pokaże zapas i obraz wyraźnie zyska; oznaczyć `[nasze]`.
3. Kontrola: czas GPU świata z testu wydajności (trawa kosztowała 5,2 → 9,9 ms na starym sterowniku).

### 12.4 Zasady tej serii

- Każdy krok osobną poprawką z numerem; zmiany profili w `applyQualityProfile` (`viewer.cpp`) i wpis w DoIT.md.
- Wartości z gry (`ge3.ini`, `Engine.dll`) mają pierwszeństwo przed naszymi; nasze oznaczone `[nasze]`.
- Domyślne ustawienia i „Niskie”/„Średnie” bez zmian; bezpieczne rysowanie (poziomy 1–4) może wyłączyć nowości.
- Do logu: wersja sterownika obok nazwy GPU (dopisana do istniejącej linii `GPU:`), żeby testy z dwóch sterowników
  dało się odróżnić.

## 13. Plan: profil „Ultra” (21.12.2026)

Pomysł użytkownika po teście na sterowniku Turnip (112–120 fps na „Bardzo wysokich”, Adreno 840). Podział:

- **„Niskie” … „Bardzo wysokie”** – tylko wartości gry (`ge3.ini [Options.*]`, `[Option.Sliders]`, sekcja 8), czyli to, co
  daje oryginał. Nasze dodatki z nich wychodzą.
- **„Ultra”** – piąty profil, w całości `[nasze]`: wszystko ponad oryginał, dla mocnych telefonów (Turnip, nowe Adreno).
  W ustawieniach i w DoIT.md opisany wprost jako dodatek portu, nie ustawienie gry.

Stan profili dziś (`Viewer::applyQualityProfile`): odległość {1,2,2,3}, tekstury {1,2,2,2}, trawa {0,1,2,3}, cienie
{0,1,1,1}, relief 1, efekty {1,2,2,2}, filtrowanie 1, rozdzielczość 3D {55%, 70%, 70%, 85%}; drzewa ×1,5 / ×2 na
„Wysokich” / „Bardzo wysokich” (Fix 1300).

**Stan (Fix 1301):** zrobione U1 (bez rysowania drzew za ostatnim LoD), U2 (bez lasów horyzontu), U3, U5. Zostało: U1.4,
U2.3, U4 (tekstury 3, anizotropia). „Wysokie”/„Bardzo wysokie” znów same wartości gry.

**Odczyt przy Fix 1617 (U4):** suwak `TextureQuality` gry ma zakres 1..3 i odpowiada etapowi `LOD-Quality` 0..2 pamięci
obrazów (Game.dll 0x100af5f0: `GetLoDQualityStage` 1 → 2, 2 → 3, inaczej 1) – „pełnych” tekstur ponad `LOD-Quality.High`
gra nie ma, a „Jakość tekstur: wysoka” portu to już `TextureQuality` 3. Filtrowanie „anizotropowe” portu idzie przez
Tempest z `maxAnisotropy` urządzenia (Adreno: 16× = `TextureFilter` 4 gry); 2× / 4× gry wymagałyby zmiany Tempesta.
Zostają U1.4 i U2.3.

### 13.1 Krok U1 – sam profil i drzewa

1. `ActQuality` / „Jakość grafiki”: piąta pozycja „ultra” (`q` 0..4, `settings.quality` zapisywane jak dotąd; stare
   `settings.ini` bez zmian). Test wydajności (`benchSteps`) dostaje „Profil: ultra”.
2. „Ultra” = „Bardzo wysokie” + dodatki niżej. Przy ręcznej zmianie suwaka profil przechodzi na „własne” (jak dziś).
3. Drzewa: mnożnik granic LoD z Fix 1300 przeniesiony z „Wysokich”/„Bardzo wysokich” do „Ultra” (×2, potem próba ×3);
   „Wysokie”/„Bardzo wysokie” wracają do granic ×1. Cienie drzew ×1 (jak Fix 1300).
4. Drzewa za ostatnim poziomem LoD rysowane do końca odległości widzenia w najtańszej postaci (bez cienia) – sprawdzić
   najpierw, czy dziś znikają (log `trees_lod`, `too_small`), i czy gra robi to samo (`eCSpeedTreeRenderBuffer` 0x10206dd0).
5. Kontrola: zrzut w tym samym miejscu co dla „Bardzo wysokich” (wzgórza pod Ardeą / wybrzeże), fps z linii `profile:`.

### 13.2 Krok U2 – rozdzielczość i odległość

1. Rozdzielczość 3D „Ultra” 100 % (na 2608x1200 bez skalowania; większe ekrany – Fix 1287 przelicza po liczbie pikseli).
2. Odległość widzenia 2 km (opcja „2 km”, dziś tylko ręcznie).
3. Horyzont (świat niskiej szczegółowości): sprawdzić, czy łaty `.xlmsh` mają lasy (daleki las z nagrania Winlatora);
   jeśli tak – rysować je na „Ultra” do `DistanceLow` gry „High” (100000 cm).

### 13.3 Krok U3 – trawa

1. Zasięg trawy ponad 75 m gry (`VegetationViewRange` „VeryHigh”): 90–100 m `[nasze]`.
2. Przerzedzanie (Fix 1268) od 1/2 i 3/4 zasięgu zamiast 1/3 i 2/3.
3. Kontrola czasu: trawa była najdroższą rzeczą na sterowniku telefonu (5,2 → 9,9 ms GPU).

### 13.4 Krok U4 – tekstury i filtrowanie

1. Tekstury poziom 3 („pełne”, bez zrzucania poziomów mip) – najpierw odczytać `TextureQuality` 3 gry (`imagequality.ini`,
   LOD-Quality, sekcja 12.2). Pamięć: `process_rss_kib` w linii `profile:` do ~1,5 GB.
2. Anizotropia 16× (`TextureFilter` 4 gry na „VeryHigh”), jeśli Tempest pozwala ustawić poziom (dziś tylko wł./wył.).

### 13.5 Krok U5 – cienie

1. Mapa cieni 4096 zamiast 2048 (pamięć 64 MB przy 32 bitach – sprawdzić format).
2. Dalsze cienie drzew i małych obiektów: progi Fix 1261 (`kShadowSmallFar` 15 m, `kShadowPeopleFar` 30 m) ×2 na „Ultra”.

### 13.6 Zasady

- Każdy krok osobną poprawką; po każdym zrzut i log na Turnipie. Dalej tylko gdy fps zostaje blisko 120 (limit ekranu).
- Na sterowniku telefonu „Ultra” może być za ciężkie – opis opcji mówi to wprost; bezpieczne rysowanie (poziomy 1–4)
  wyłącza dodatki „Ultra” tak jak inne nowości.
- Turnip nie daje znaczników czasu GPU (`gpu_ms none`) – miarą są fps, `frame_ms_p95` i `uncapped_estimate_fps`.
