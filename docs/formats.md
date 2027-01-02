# Formaty plików Gothic 3 (Genome)

Opis uzyskany przez analizę plików (wersja z Community Patchem). Wszystkie liczby little-endian.

## `.pak` – archiwum G3V0

Nagłówek (48 B):

| Typ | Pole |
|---|---|
| u32 | version (0) |
| char[4] | `G3V0` |
| u32 | revision |
| u32 | encryption |
| u32 | compression |
| u32 | reserved |
| u64 | offset danych |
| u64 | offset katalogu głównego |
| u64 | rozmiar archiwum |

Wpis (zaczynając od katalogu głównego):

```
u64 created, accessed, modified (FILETIME)
u64 size (0)
u32 attributes        // 0x10 = katalog
katalog: str name, u32 folderCount, foldery..., u32 fileCount, pliki...
plik:    u64 offset, u64 sizeStored, u64 sizeRaw,
         u32 encryption, u32 compression (0 = brak, 2 = zlib),
         str name (ścieżka względna), str sourcePath
str = u32 długość (bez NUL), znaki + NUL (brak znaków gdy długość 0)
```

## GENOMFLE – kontener serializacji

```
char[8] "GENOMFLE", u16 version, u32 offset tablicy napisów, dane...
tablica napisów: u32 0xDEADBEEF, u8 version, u32 count, count × (u16 len, znaki cp1252)
```

Blok właściwości (w danych):

```
u16 0x1E, u32 count,
count × (u16 nameIdx, u16 typeIdx, u16 0x1E, u32 size, size bajtów)
```

Typy proste: `float`, `int`/`long` (4 B), `bool`/`char` (1 B), `short` (2 B),
`bCString` i `b*ResourceString` (u16 indeks napisu), `bCVector` (3 × float),
`bTPropertyContainer<enum …>` (u16 version + u32 wartość).

Część plików `.tple` nie ma opakowania GENOMFLE i zaczyna się od `GENOMETP` (np. przedmioty umiejętności
`Items_Skills_*_It_Perk_*`, część efektów):

```
char[8] "GENOMETP", u16 0x3E, u16 1, u8 1, u32 count, count × (u16 len, znaki) – własna tablica napisów,
dalej dane z blokami właściwości jak w GENOMFLE (indeksy u16 do tej tablicy)
```

Szablony GENOMFLE zawierają ten sam nagłówek `GENOMETP` zaraz za nagłówkiem pliku, ale ich „tablica” to kolejne
indeksy u16 (0, 1, 2…) do tablicy napisów GENOMFLE.

### Pulpity i kowadła

`gCInteraction_PS` zawiera `UseType` (64 dla pulpitu, 57 dla kowadła),
`ScriptUseFunc` (`bCString`) i `UsedByPlayer` (`bool`). W szablonach i w instancjach
(`*_Dynamic_Objects_01_SHyb.node`) właściwość nazywa się `ScriptUseFunc`, nie `UseFunc`
(do Fix 650 port szukał `UseFunc` i żaden pulpit ani głaz nie miał działania). Czytnik
zachowuje właściwości obecne w instancji; brak `ScriptUseFunc` jest odróżniany od pustego
pola (dla gry oba znaczą `BS_NothingNew`).

W świecie (wszystkie `.node`/`.lrentdat`) jest 104 obiektów `UseType` 64: 24× `BS_Alchemy`,
21× `BS_AncientWisdom`, 1× `BS_Chronicles` (klasztor w Nordmarze), 58 z pustym polem.
Kamienne tablice Varantu (`G3_Object_Interact_Stoneplate_01/02.xcmsh`) też mają `UseType` 64,
więc idą przez `PS_Interact_Bookstand`; `UseType` 99 (`Stoneplate`) nie występuje w świecie.
Regały (`UseType` 63, 20 obiektów) bez działania gracza – tylko `ZS_Study` NPC.
Głazy orków (102): `OB_Heavy` ×6, `OB_Medium` ×2, `OB_Faring_Boulder` ×1.

Kolejność skryptów i ich liczby – `docs/walka.md`, „Pulpity i księgi”. Użycie zapisuje się
po identyfikatorze wyliczonym z modelu i pozycji zaokrąglonej do centymetra (`G3A_Bookstand_<id>`
w zdarzeniach zapisu) – przybliżenie, a nie GUID encji; liczniki ksiąg jako `num=… book.flood`,
`book.rhobar`, `book.zuben`.

Chram włącza nauczanie przy rozpoczęciu rozmowy; listy dozwolonych atrybutów
i umiejętności są wyszukiwane w szablonie o nazwie modelu chramu. Jeśli szablon
lub listy nie są dostępne, brakujące dane są zgłaszane w logu, a nieznane
umiejętności nie są odblokowywane. Nie odczytuje się jeszcze nadpisań instancji.

`PS_Interact_Anvil` (0x10070e90) otwiera okno kowalstwa. Parser
`gCRecipe_PS` odczytuje `Craft`, do czterech składników (GUID i ilość),
`ReqSkill1`, `ReqAttrib1Tag/Value`, wynik, ilość i jakość. Kowadło pokazuje
posiadane przepisy z `Craft=3`; wytwarzanie sprawdza umiejętność, cechę i
sumaryczne ilości składników, zużywa je i dodaje wynik. Zdarzenie z `UseFunc`
jest zapisywane. Nie są jeszcze odtwarzane wyposażenie narzędzi ani animacja
kucia; jakość wyniku różna od zera jest jawnie blokowana, bo przedmioty portu
nie przechowują jakości. Szablony można sprawdzić poleceniem
`g3check recipe plik.tple`.

Kocioł (60) i stół alchemiczny (62) używają tego samego okna. `Craft` to `gESkillCategory` (kolejność nazw w
`Game.dll`: 0 Combat, 1 Hunting, 2 Magic, 3 Smithing, 4 Theft, 5 Alchemy, 6 Misc, 7 Cooking). W danych (zweryfikowane `g3check recipe` na 60 szablonach z `Templates.pak`): 3 – 12 receptur,
5 – 46, 7 – 2. `Script_Game.dll`: `PS_Interact_Cauldron` (0x10071970) woła `GUI2::OpenCooking`, a funkcja 0x1006cb20
liczy możliwe receptury danej kategorii (3, 5, 7). `PS_Interact_Barbecue` (0x10071db0) i `PS_Interact_Forge` (0x100711f0) nie otwierają żadnego okna.
`PS_Interact_GrindStone` (0x10071530) otwiera `GUI2::OpenSharpen`: ostrzenie to jakość przedmiotu (`PSInventory::ApplyQuality`,
flaga 0x20; trucizna 0x4, błogosławieństwo – inne), wymaga `Perk_SharpenBlade` (inaczej `HUD_MissingSkill` i
`StartSayDoesntWork`), przy już naostrzonej broni `HUD_AlreadySharp`, efekt `eff_inv_sharpen_01`. Port przechowuje jakość
przy wpisie ekwipunku (`quality=` w zapisie); kamień ostrzy broń w ręku (bez okna wyboru, nic się nie zużywa).
`GetQualityBonus` (0x1006af10): 0x100 → −podstawa/2, 0x20, 0x40, 0x80 → +10 każda; dodawane do obrażeń broni.
Użycie na broni (`OnPlayerUseStack` 0x1006a2f6, przypadek 0x36; `ApplyQuality` w 0x10068040): `It_Potion_Poison` z
`Perk_PoisonBlade` (inaczej `HUD_MissingSkill` + `NotEnoughLP`) → 0x4, `It_Scroll_BlessWeapon` → 0x40, runa
`It_Spell_BlessWeapon` przy wyuczonym `Spl_BlessWeapon` → 0x40 za 100 many; zużywa się mikstura/zwój. Broń z jakością 0x8/0x10 →
`HUD_AlreadyMagic`. Port bierze broń z ręki, a bez niej najsilniejszą broń białą z plecaka. Skutek zatrucia w walce: `PSNpc::EnablePoisoned` (silnik), czas trwania
`max(10, 60 − (LevelMax+Level)/2) × 12` s (0x100b0520); `AssessHit` ustawia status 4 po ciosie, który zabrał życie (`CanBePoisoned` 0x1002d180: ofiara bez odporności; zatruta broń (0x4) zatruwa, gdy cios jest pociskiem albo typ obrażeń ≠ 2 (Blade) albo czwarty parametr ≠ 0 – ten parametr AssessHit ustawia na 1 dla wartości 0xb/0xe nieustalonego wyliczenia; dla zwykłego cięcia mieczem wynik wychodzi więc fałszywy, czego port NIE odtwarza: zatruwa każdym ciosem – zgadywane); status obniża regenerację życia procesu NPC (0x100b0360) o 5. Port: −5 życia na sekundę, nie poniżej 1 (zgadywane tempo; gra ogłusza zamiast zabijać).
Ruchy bohatera w archiwach: `Hero_Stand_1H_Tool_P0_Anvil_{Begin,Loop,Ambient}`, `Hero_Stand_None_Potion_P0_Alchemy_{Begin,Loop}`,
`Hero_Stand_None_Tool_P0_Cauldron_{Begin,Loop,Ambient}`; dźwięk kowadła `sfx_ani_anvil_A00` (oraz `_soft_A00/A01`).
Port gra `Begin` i pętlę `Loop` (bez końca) przez cały czas, gdy okno stanowiska jest otwarte (`kneelKind` 4–6), o ile bohater nie ma broni w ręku; dźwięk kowadła gra przy wykuciu.

## `.xcmsh` – siatka statyczna (`eCResourceMeshComplex_PS`)

Napisy zapisane bezpośrednio (u16 długość + znaki). Nagłówek klasy: `u16 1, u8 0, u16 verA, u16 verB, u32 size`.
Gdy `verA == 1` (większość siatek z `_compiledMesh.pak`), dalej jest nazwa obiektu, GUID (16 B) i u32. Gdy `verA == 0x51` (bariera
Vengardu, szubienica; Fix 1703), dalej GUID i u32 bez nazwy; 0x52 i 0x53 nie mają nic (odczytane z plików, nie z DLL).
Trzeci wariant jest opakowany w GENOMFLE: wszystkie napisy (klasa, właściwości, materiały) są wtedy indeksami u16 do tablicy napisów.
Po nagłówku klasy i właściwościach
(`BoundingBox`, `ResourcePriority`) część klasy, `eCResourceMeshComplex_PS::Read` (`Engine.dll` 0x101cd960, Fix 1700):
`u16` wersja klasy, `eCResourceBase_PS::Read` (0x101b19f0: `u16` wersja; od 0x17 `u32`; poniżej 0x1E jeszcze `u16`, a gdy ono > 1 – bool),
`float`, `u32` liczba. Wersja klasy od 0x22: submeshe w pliku; poniżej: same nazwy plików siatek (`AddMeshFile`). Gdy nagłówka nie da się
odczytać, port szuka pierwszego submesha po jego budowie (nasze). Każdy submesh:

```
u16, u32, bCBox (6 × float), u32 size, str material (.xshmat)
u32 streamCount, strumienie:
  u32 type, u16 1, u8 1, u32 count, dane
```

| type | zawartość | rozmiar elementu |
|---|---|---|
| 0 | indeksy (lista trójkątów) | u32 |
| 1 | pozycje | 3 × float |
| 3 | normalne | 3 × float |
| 4 | nieznane | 4 B |
| 5 | kolor wierzchołka (D3DCOLOR) | 4 B |
| 12 | UV0 | 2 × float |
| 15, 73 | dodatkowe UV | 2 × float |
| 64 | tangenty | 3 × float |

Submesh czyta `eCMeshElement::Read` (`Engine.dll` 0x101c1580): `u16 wersja`, `u32` (w Myrtanie często 466, ale to
zwykła wartość, nie znacznik – w Varancie inna, przez co szukanie po „466” gubiło wszystkie submeshe poza pierwszym),
`bCBox`, `u32`, materiał, `u32` liczba strumieni i strumienie (`eCVertexStructArrayBase`). Po strumieniach, zależnie od wersji:

```
wersja > 2: dwie tablice u32 (u8, u32 n, n × u32)                         – 0x101bdf70
wersja > 1: u8, u32 n, n × {dwie tablice u32, bCVector, bCMatrix, bCVector2} – 0x101c1d10
wersja > 3: u32 n, n × {bCSphere, u32, u32}, potem jeszcze jedna tablica u32  – 0x101d1f60
```

Kolejny submesh zaczyna się zaraz po tych danych (rozmiar `bCSphere` przyjęty jako 16 B: wektor i promień).

## `.xlmsh` – siatka z poziomami szczegółowości

`eCResourceMeshLoD_PS`: nagłówek jak w `.xcmsh` (nazwa, GUID), właściwości `LoDScale`, `BoundingBox`,
`ResourcePriority`, potem u32 liczba poziomów i nazwy plików `.xcmsh` (od najdokładniejszego, np. `…_LOD1.xcmsh`).

## Teren

Teren to zwykłe siatki `G3_Myrtana_Landscape_Cell_NNN.xcmsh` rozstawione w komórkach `_CStat.node` razem z budynkami,
z osobnym submeshem dla każdego rodzaju podłoża (trawa, ścieżka, żwir, skała...). UV terenu są w metrach
(pozycja / 100), a materiały skalują je węzłem `eCTexCoordSrcScale` (`Scale`, bCVector2, np. 0.05 = powtórzenie co 20 m).
Warstwy podłoża stykają się krawędziami (wspólne wierzchołki). Warstwy przejściowe (np. `Forest_01_01_A`, `Gravel_02_A`)
mają materiał z dwiema teksturami koloru mieszanymi węzłem `eCColorSrcBlend` według `eCColorSrcVertexColor`:
waga = alpha strumienia typu 4 (0 = pierwsza tekstura, 255 = druga, np. trawa na granicy z warstwą trawy).
**Warstwy (Fix 1808–1809):** `eCColorSrcBlend` stoi osobno w źródłach `Diffuse`, `Specular`, `SpecularPower` i `Normal`, a
każdy próbnik ma własną skalę: śnieg kolor × 0,05, wypukłości i połysk × 0,143 (w `Trans_Grass_Snow` kolor śniegu × 0,5).
`SelfIllumination` śniegu to jego mapa połysku (w przejściu × alfa wierzchołka), dodawana do światła; połysk śniegu =
mapa + stała, trawy = stała × kolor.
**Druga tekstura koloru (Fix 1817):** `Diffuse` bywa iloczynem dwóch próbników (`eCColorSrcCombiner`, `CombinerType` 2 „( a * b )”),
każdy ze swoją skalą: trawa × 0,1428 razy `G3_Misc_Detailmap_01` × 0,025 (raz na 40 m – duże plamy, nie drobne szczegóły), mury × mapa
brudu (`DirtMap`), góry Myrtany `Wall_Stone_02` × `Wall_Stone_03`. Zestaw współrzędnych wskazuje składnik tylko tego węzła drogi, który
nie ma już własnego źródła (`eCTexCoordSrcProxy` 0x1025f110, 0x1025f170); składnik pozostałych nic nie znaczy.
**Druga wypukłość (Fix 1818):** `Normal` warstwy bywa `eCColorSrcBlend` dwóch map według stałej (góry Nordmaru: `Misc_Stone_02` × 0,05
i `Nature_Wall_Stone_12` × 0,1428 po 0,5).
Tekstura `G3_Misc_Detailmap_01` nie jest kolorem podłoża (samodzielnie). Punkt zaczepienia kafelka bywa
daleko od jego geometrii, więc o wczytaniu decyduje bryła otaczająca. Pliki `G3_Myrtana_Landscape_0x_SpG.node`
odwołują się do siatek, których nie ma w danych gry (pozostałość po edytorze).

## Połysk (`ge_default.fx`) – Fix 1810

`CalcPhongSpecular`: P = `SpecularPower` × 128 (bez źródła 0,5 × 128), R = odbicie kierunku do oka,
saturate((0,1591549 P + 0,3183098) × max(1e-5, L·R)^P × N·L / max(1e-5, N·E)); cień własny saturate(4 N·L) z normalną
wypukłości. Kolor = `Diffuse` × światło + połysk × `Specular` + `SelfIllumination`, potem mgła. Światło punktowe ma ten
sam połysk z `colSpecular`. Rekord światła kierunkowego (`eCLightSet::UpdateIllumination` 0x100e7c70): `colDiffuse` = `Color` ×
`Intensity`, `colSpecular` = `SpecularColor` × `Intensity` (pola +0x24, +0x34, +0x44). Światło statyczne: kolor × (połysk × 2) – obu port jeszcze nie rysuje.

## `.xshmat` – materiał

GENOMFLE z grafem węzłów: shader (`eCShaderDefault`, `eCShaderSkin` z rim lightingiem),
samplery tekstur (`eCColorSrcSampler` – diffuse, normal, specular), cubemapy
(`eCColorSrcCubeSampler`), stałe kolory, combinery. Węzły łączone przez GUID.

W częściach postaci port używa mapy nazwanej `_Normal` z materiału, gdy jest ona jednoznaczna;
mapa jest przypisana do części, a nie do tekstury koloru, ponieważ kilka głów może używać tego samego atlasu.
Przy wielu różnych mapach normalnych graf połączeń nie jest jeszcze rozstrzygany: port zapisuje ostrzeżenie
i korzysta z dotychczasowego doboru według nazwy tekstury koloru.
Renderowanie modeli NPC tymczasowo nie używa map normalnych, także przy włączonym reliefie, ponieważ obecny shader
powoduje na nich widoczne artefakty; relief świata, bohatera i wyposażenia nadal zależy od ustawienia gracza.

Z 1150 materiałów 651 to GENOMFLE (tablica napisów), 499 ma właściwości zapisane wprost (`u16` długość + nazwa,
`u16` długość + typ, `u16 0x1E`, `u32` rozmiar, dane) – nagłówek `01 00 01 01`. Tryb mieszania `BlendMode`
(`eEShaderMaterialBlendMode`, wartości z `tools/skan.py` po wszystkich materiałach):

| wartość | liczba | znaczenie (z nazw materiałów) |
|---|---|---|
| 0 | 562 | zwykły, nieprzezroczysty |
| 1 | 71 | wycinany: próg `MaskReference`/255 (liście, flagi, płoty, strzechy, trawa) |
| 2 | 15 | przezroczysty (alfa): pajęczyny, flagi, gradienty, mgiełka gorąca, woda (woda rysowana osobno) |
| 7 | 3 | dodający światło: wodospady, kryształ, bariera magiczna |

`MaskReference` bywa też przy trybie 0 (twarze, mikstury) – tam służy do wycięcia oczu w twarzy, nie całej części.

## `.ximg` – tekstura

```
GENOMFLE, ..., "G3IMG", u16 2, u16,
u32 width, u32 height, 4 × u32,
char[4] fourCC (DXT1/DXT3/DXT5), u32, u32 dataSize, u32,
dane DXT z mipmapami (od najmniejszej, odwrotnie niż w DDS)
```

`dataSize` = floor(rozmiar mipa 0 × 4/3) – to mniej, niż jest w pliku (Fix 1821): poziomy 4×4, 2×2 i 1×1 zajmują po całym bloku, więc
prawdziwy łańcuch (od 1×1) jest dłuższy o 14 bajtów (DXT1) albo 27 (DXT5) i kończy się 9 bajtów przed końcem pliku. Kto liczy początek od
`dataSize`, czyta każdy poziom dwa bloki za wcześnie. Normal mapy w DXT5 w układzie „DXT5nm”
(X w kanale alpha, Y w zielonym, Z do wyliczenia).

## `stringtable.ini`

UTF-16 LE, sekcje `[LocAdmin_Languages]`, `[LocAdmin_Strings]`. Każda wartość zawiera
10 języków rozdzielonych `;;` (kolejność z klucza `Languages`, polski jest 8.).

Próbkę kluczy interfejsu związanych z XP, poziomem, nauką, zadaniami i dziennikiem można zebrać w Termux:
`cd ~/Gothic-3-Android/tools && python skan_napisow.py`. Wynik `Download/napisy_g3.txt` zawiera wybrane krótkie
wartości i znaczniki, nie całą tabelę. `--data FOLDER` wskazuje folder gry, a `--out PLIK` zmienia ścieżkę wyniku.
Skan nie pokazuje czasu, pozycji ani stylu wyświetlania komunikatu. Wynik może zawierać teksty gry i służy wyłącznie
do prywatnej analizy.

## Świat: `.wrl`, `.sec`, `.node`, `.lrent`

Świat `G3_World_01` jest podzielony na sektory (katalogi z plikiem `.sec`):

- **Statyczna geometria** (budynki, skały, teren): siatka komórek 10 000 × 10 000 jednostek w
  `G3_World_01/SysDyn_{9A103CC2-…}/G3_World_01_x{X}y0z{Z}_CStat.node` (2177 komórek).
- **Sektory lokacji** (`Myrtana/Geldern_City/...`): obiekty dynamiczne, przedmioty, strefy nawigacji
  (`*_SHyb.node`) oraz NPC (`.lrent` + `.lrentdat`).
- Oś Y jest pionowa. Geldern leży w okolicy X −63 000…−43 000, Z 36 000…50 000, Y ≈ 3 200…4 000.

`.node` to drzewo encji w kontenerze GENOMFLE. Rekord encji (wersja 0x53) zawiera m.in.:

```
u16 0x53, u16 1, GUID (16 B), flagi,
float4x4 macierz lokalna, float4x4 macierz świata (wiersze, translacja w ostatnim wierszu),
bbox świata, bbox lokalny, bbox, 2 × sfera (środek + promień), ...,
u16 1, u32 liczba zestawów właściwości, zestawy właściwości (jak w .tple)
```

Siatka obiektu jest w zestawie `eCVisualMeshStatic_PS` (`ResourceFileName`, np. `G3_Object_Torch_01.xcmsh`).
Narzędzie `tools/g3node.py` wypisuje obiekty jako `siatka;16 wartości macierzy świata`.

Sektor (`<nazwa>.sec`, `gCSector`): po właściwościach (`Marked`, `Freezed`, `Locked`, `VisualLoDFactor`, `ObjectCullFactor`, `IsPersistable`) leży `u16 0x1B` i bajt włączenia – ostatni bajt przed tablicą napisów (jej położenie: `u32` pod 10). W Ardei `…_Ardea_NPC_01` ma 1, `…_Ardea_NPC_02` (mieszkańcy po odbiciu miasta) 0; włącza go dialog poleceniem `SetSectorStatus <sektor> true`. Plik `.lrent` sektora (`gCDynamicLayer`) i `.wrl` (`gCWorld`) flagi nie mają.

Szablony postaci (`Templates/NPC/…/<plik>_<nazwa>.tple`): `gCNPC_PS` ma `Level` (najeźdźcy Ardei: wojownik 10, zwiadowca 5, herszt 15; Gorn 20), `Species` (5 – ork), `PoliticalAlignment`, `TreasureSet1..5` (np. `TS_Weaponry_Orc_Halberd`); `HitPoints`/`HitPointsMax` w szablonie to 1 – życie liczy gra. Broń: `gCDamage_PS.DamageAmount` w szablonie przedmiotu (`It_Axe_OrcSword_01`: 125). Zestaw skarbów (`…_TS_Weaponry_Orc_Axe.tple`, `gCTreasureSet_PS` z `TreasureDistribution`, `MinTransferStacks`, `MaxTransferStacks` – 0: wszystkie) ma w `gCInventory_PS` stosy `gCInventoryStack` (`Amount`, `Template` – `eCTemplateEntityProxy`: u16, u8, GUID); np. `TS_Plunder_Orc_Warrior`: 50 × `It_Gold`, `It_Booze`, `It_Plant_Health_03`, 2..4 stosy; `TS_Trophy_Wolf`: `It_Wolf_Fur`, `It_Teeth`, `It_Meat_Raw`. Przedmioty wskazuje przez GUID szablonu po bajtach `17 00 00 00 01 00 01`; własny GUID szablonu przedmiotu stoi po `u32 0x3E` ok. 700 bajtów od początku (`TS_Weaponry_Orc_Axe` → `It_Axe_Orc_01`, 150, `G3_Weapon_Orc_Axe_01.xcmsh`; `TS_Weaponry_Gorn` → `It_Axe_BarbarianAxe_01`). Ruchy walki stworów: `<Rodzaj>_Stand_None_Fist_P0_Attack_Raise/Hit_N_Fwd_*` (orkowie także `_None_2H_`), `…_None_None_P0_StumbleL/R_Hit_N_Fwd_*`, `<Rodzaj>_LieKnockDown_None_None_P0_Die_Begin_N_Fwd_*` i `…_Ambient_Loop_N_Fwd_*`, zwierzęta `<Rodzaj>_LieDead_None_None_P0_Ambient_Loop_*`.

Dźwięki walki (`Sound`, katalog `foley/`): świst `sfx_ani_fight_whoosh_{01,light,normal,power,axe_01..06}`, trafienia `sfx_col_fight_wh_me_fl_01..07` (metal w ciało), `sfx_col_fight_wh_me_me_0x_A0y` (metal w metal), `sfx_col_fight_hit_axe/staff_*`, dobycie `sfx_ani_fight_draw_sword_01..04`, schowanie `sfx_ani_fight_undraw_sword_01..07`. Okrzyki: `SVM_<głos>_<klucz>[_NN]_<Język>.ogg` (głos z `Voice` szablonu, np. `Orc_Warrior_Dumb`; bohater `Player`). Muzyka (`Music`, `fragments/`): śmierć `myrtana_dead_day_01`, tytuł `myrtana_title_day_01`, napisy `myrtana_extro_day_01`, rewolucja `myrtana_revolution(won)_day_01`, zwiedzanie `<miejsce>_explore_day/night_0x`. Muzyka walki: `fragments/<kraina>_fight_day_0x.ogg` (`myrtana`, `varant`, `arena`, `dungeon`, `orcmine01/02`).

Zdarzenia: `Script_Game.dll` w `GiveXP` uruchamia `eff_event_levelup_01` (plik `Sound/event/sfx_event_levelup_01.ogg`); przy próbie otwarcia zamka wytrychem uruchamia `eff_event_lockpick_01` (plik `Sound/event/sfx_event_lockpick_01.ogg`). Port odtwarza efekty przy odpowiadających zdarzeniach. Próbka `sfx_event_jingle_01.ogg` nie ma jeszcze potwierdzonego zdarzenia wywołującego. Od Fix 1716 port gra przy ukończonym zadaniu dźwięk awansu, od Fix 1721 na 25% jego głośności (nasze).

Plan dnia: encja osoby (`gCNavigation_PS`) ma `Routine` (`Start`), `WorkingPoints`, `RelaxingPoints`, `SleepingPoints` – każde (`bTValArray<bCPropertyID>`): `u8 1`, `u32 n`, n × 20 bajtów (`bCPropertyID`: GUID encji i 4 bajty; rozmiary 25/45/65 B w raporcie gry dla 1–3 rutyn). Element n-ty to miejsce rutyny n-tej z `RoutineNames`. Encje miejsc leżą w węzłach miasta (`G3_Myrtana_01_Ardea_Dynamic_Objects_01_SHyb.node`): nazwa to czynność albo przedmiot (`Smalltalk`, `Guard`, `Stand`, `Pace`, `RepairHut`, `Clean_Floor`, `Sit_Campfire`, `Trader`, `Pee`, `Forge`, `G3_Object_Interact_Stool_01`, `…_Bench_01`, `…_Anvil_01`, `…_Cauldron_01`, `…_Bookstand_01`), a `gCInteraction_PS.UseType` (`gEUseType`) jej rodzaj (np. 83 stołek, 84 ławka, 88 ognisko, 89 siedzenie przy ognisku, 91 rozmowa, 94 stanie, 95 warta, 81 przechadzka, 57 kowadło, 58 kuźnia). Własny GUID encji (`eCNode::Read` w `eCEntity::ReadV63`, Engine.dll 0x10225840) stoi przed jej nazwą i macierzami: `u16` wersja `eCEntity`, `u16` 1, GUID + 4 bajty, flagi, nazwa, macierze (przy wersji 0x53 – 40 bajtów za początkiem GUID). Wcześniejszy pomiar (~617 bajtów za początkiem macierzy) Engine.dll nie potwierdza – mogło to być odwołanie, nie własny GUID (Fix 862). Nawigacja (`…_NavZones_01_SHyb.node`): strefy `gCNavZone_PS` (`Point` – wielokąt, `ZoneIsCCW`) i ścieżki `gCNavPath_PS` (`Point`, `Radius`, `ZoneAEntityID`/`ZoneBEntityID`).

## Encje dynamiczne: `.lrentdat`

GENOMFLE z nagłówkiem `GENOMEDLS`. `SysDyn_{9A103CC2-…}.lrentdat` (80 MB) zawiera encje całego świata: przedmioty
(`gCItem_PS` + `eCVisualMeshDynamic_PS`), drzwi, światła, skydome (`eCSkydome_PS`), słońce (`eCDirectionalLight_PS`),
pogodę, menedżery zadań i dialogów. Encje poza światem (np. w ekwipunkach) mają pozycje daleko poza mapą.
Pliki `*_NPC_0x.lrentdat` miast zawierają postacie (`gCNPC_PS`, `gCInventory_PS`, `eCVisualAnimation_PS`, `.xmot`).

## Drzewa: `.spt`

Komórki `_CStat.node` zawierają `eCSpeedTree_PS` z `ResourceFilePath` (`bCSpeedTreeResourceString`) = plik `.spt`
z `Speedtrees.pak` (SpeedTree RT – opis proceduralny, nie siatka).

## Roślinność: `eCVegetation_PS`

W komórkach `_CStat.node`. Właściwości (`ViewRange` 5000, `FadeOutStart`, `GridNodeSize`), potem tablica
`eCVegetation_Mesh` (`MeshFilePath` – pełna ścieżka do `.xcmsh`, `MeshShading`, `MinSpacing`, `WindStrength`, `DoubleSided`),
a za nią węzły siatki z instancjami po 44 B: `u16 0, u16 indeks siatki, float3 pozycja, kwaternion (x,y,z,w),
float skala XZ, float skala Y, u32 kolor (ARGB)`.

Kolor wpisu (Fix 1253): `eCVegetation_GridNode::CacheInGeometry` (Engine.dll 0x1027d830) buduje geometrię komórki
roślin wierzchołkami po 40 B: pozycja, normalna (dla `MeshShading` = 1, `EntryOrientation`, z orientacji wpisu), kolor
wpisu (+0x28 wpisu w pamięci), UV i waga wiatru (wysokość² × `WindStrength`). Kolor trafia więc do każdego wierzchołka
rośliny. Port: `tex.rgb ×` kolor wpisu w `mesh.frag` (przez `M[0][3]` instancji) – [zgad] mnożenie przez kolor
wierzchołka, tekst `ge_vegetation.fx` nie odczytany.

## Kolejność poziomów mip w `.ximg`

Poziomy mip są zapisane od najmniejszego do największego: pełny obraz jest na końcu danych, a nie na początku.
Odczyt od początku dawał przesunięty obraz (na górze widać było pomniejszone kopie) i śmieci zamiast mniejszych
poziomów, co psuło atlasy tekstur roślin i dawało paski na teksturach oglądanych z daleka.

## SpeedTree `.spt` (Speedtrees.pak)

Strumień tokenów `i32` (1000–30000) z wartościami: napis (`i32` długość + znaki), 4, 1 albo 0 bajtów (rozmiar wynika
z tego, gdzie zaczyna się następny token). `1000` „__IdvSpt_02_”, `2000` kora (.tga), `2001` daleka i
`2003` bliska granica LoD (`CTreeEngine` +0x40 i +0x44; `Read` 0x1020b200 mnoży je przez wysokość drzewa w metrach), `2005` ziarno losowania,
`2006` rozmiar drzewa (+0x4c) i `2007` jego zmienność (+0x50; 0x102c5c20, Fix 1833). `Read` liczy drzewo z `SetToScaling(100)`
(0x1042677c), więc plik jest w metrach. Poziomy gałęzi (pień, konary, gałązki, poziom liści) zaczynają się od `6000`:
`6004` długość, `6005` promień (ułamki rozmiaru), `6007` kąt od rodzica w stopniach, każde jako
`BezierSpline min max wariancja { punkty }`; `6008` podział obwodu, `6009` podział długości, `6010`/`6011` od–do
na rodzicu, gdzie wyrastają dzieci, `6012` ile ich jest. `4003` tekstura liści, `4005` wielkość karty liści (wektor,
ułamki rozmiaru, domyślnie 0,12; 0x102d21c0), `3000` nieustalone (+0x20 grupy liści),
`14002` tekstura „frond”.

Blok `12000` – kolizja drzewa (czytanie 0x102b8720, `CreateCollisionShape` 0x1020ac60, `CreateEntityCollsionGeometry` 0x10216fb0 w
`Engine.dll`; Fix 1826): dowolnie wiele wpisów, potem `12001`. Wpis: `12002` kula (x, y, z, promień), `12003` kapsuła (x, y, z, promień,
wysokość), `12004` pudło (x, y, z, trzy rozmiary); `float`, metry, z w górę; silnik zamienia miejsce na
(−x, z, y) i mnoży wszystko przez 100 (0x102b4bc0; Fix 1832). Kapsuła: linia od podanego miejsca w górę o
`max(wysokość − 2·promień, 0,0001)`, materiał `Wood` (1), grupa 9 (`eEShapeGroup_Tree_Trunk`). Kula i pudło: grupa 17
(`eEShapeGroup_Camera_Obstacle`) z `SetDisableResponse(true)`, czyli nie zatrzymują nikogo. Encja dostaje grupę kolizji 12. Plik bez bloku:
drzewo bez kolizji (ostrzeżenie, usunięty `eCCollisionShape_PS`).

Uwaga: kawałek 16 (opis pliku: 8 bajtów, potem trzy napisy z długością `u32` – program, plik źródłowy, data) bywa krótszy w nagłówku niż jego treść (`G3_Head_Hero_Diego_01.xact`: 128 zamiast 152); jego koniec liczy się po napisach.

## Aktorzy `.xact` (postacie: szkielet, ciało, głowa) – w toku

GENOMFLE, potem blok `FXA ` (EMotion FX): `u8` wersja główna, `u8` poboczna, dalej fragmenty
`u32 id, u32 rozmiar, u32 wersja, dane`. Szkielet bohatera: 112 kości (fragment `0` w wersji 3: pozycja `float3`,
obrót kwaternion, kwaternion obrotu skali, skala `float3`, 3 liczby, nazwa i nazwa rodzica jako `u32` długość + tekst).
Ciało (`G3_Hero_Body_Player.xact`): `16` informacje, `6`/`7` materiały (nazwy tekstur), `3` siatka
(węzeł, liczba wierzchołków pierwotnych i rozdzielonych, indeksy, podsiatki, warstwy), `4` wagi kości.
Po nagłówku siatki 4 B, potem kolejno podsiatki: `u8` materiał (numer fragmentu `6`, od 0), `u8`, `u16`, `u32` indeksy, `u32` wierzchołki, wierzchołki (28 B + 8 B na każdą warstwę uv, liczba warstw w 6. polu nagłówka siatki; przy jednej 36 B: `u32` wierzchołek pierwotny, pozycja, normalna, uv na warstwę) i indeksy `u32` liczone od początku podsiatki. Fragment `6` to materiał (nazwa `.xshmat` na końcu), następne `7` podają jego obrazy (diffuse, normal, specular). Wagi (`4`): `u32` węzeł, potem dla każdego wierzchołka pierwotnego `u8` liczba wpływów i tyle razy `u16` kość, `u16`, `float` waga. Siatki są w przestrzeni postaci (y w górę, cm, przód +z), w pozie spoczynkowej.
Wagi (`4`) odnoszą się do węzłów tego samego pliku; głowa ma własną kopię szkieletu (te same nazwy kości), więc szkielet postaci to węzły ciała i głowy złączone po nazwie.
Narzędzie: `tools/xact.py`.

## Ruchy `.xmot` (animacje postaci)

Nagłówek (Fix 1617, `eCResourceAnimationMotion_PS::DoLoad` Engine.dll 0x10025bc0; zapis `DoSave` 0x10025fd0): `GENOMFLE`,
`u16` wersja, `u32` położenie tablicy napisów (`0xDEADBEEF`, `u8`, `u32` liczba, napisy `u16` długość + znaki), potem
`u16` wersja zasobu (5), `u32`, `u32` (`float`), `u64` data źródła, `u32` jego rozmiar, przy wersji ≥ 3 drugie `u64`
(data), przy wersji ≥ 2 **efekty klatek**: `u16` liczba i dla każdego `u16` klatka (25 kl./s – `DoSave` przelicza klatki
źródła, 25 gdy plik ich nie podaje) i `u16` indeks nazwy efektu (`g3.efm`) w tablicy napisów; na końcu `u32` rozmiar
danych EMotion FX, które zaczynają się od `LMA `. `eCVisualAnimation_PS::UpdateFrameEffects` (0x1002eff0) uruchamia
efekty, których klatka leży między klatką widzianą ostatnio a obecną (czas × 25), na encji aktora: nazwa z `[F]` tylko
przy odtwarzaniu wstecz pomijana, z `[R]` – w przód; nazwa z `:` tylko dla aktora o tej nazwie przed `:`; w aktorze
`Golem` napis `specialgolem` zamieniany na `icegolem` / `firegolem` / `stonegolem` (nazwa encji z `Ice` / `Fire`).

Dalej blok `LMA ` (EMotion FX), 3 bajty wersji, dalej fragmenty `u32 id, u32 rozmiar, u32 wersja`:
- `1` (wersja 3): węzeł ruchu: pozycja `float3`, obrót kwaternion `x,y,z,w`, skala `float3`, 40 B nieużywanych, nazwa (`u32` długość + tekst).
- `2` (wersja 1): klucze poprzedniego węzła: `u32` liczba, 4 znaki rodzaju, klucze. `LR` obrót: `float` czas (s) + kwaternion (20 B). `LP` pozycja: czas + `float3` (16 B).

Hierarchia ruchu jest uboższa niż aktora: nie ma węzłów pomocniczych `…_ROOT` / `…_END`, więc przekształcenie węzła liczy się względem najbliższego przodka, którego ruch też ma (np. `Hero_Spine_Spine_1` względem `Hero_ROOT`). Kości skóry ciała są wszystkie w ruchu. Ruchy stoją w miejscu (bez przesunięcia postaci). Liczba na końcu nazwy to prędkość w cm/s (`Move_Walk` 160, `Move_Run` 400, `Move_Sprint` 600). Bohater: `Hero_Stand_None_None_P0_Move_Stand/Walk/Run/Sprint_N_Fwd`, bezczynne `…_Ambient_Ambient_N_Fwd_00..10`.

## Ogień i światła w obiektach lokacji

W plikach `…_SHyb.node` (obiekty dynamiczne lokacji) encje mogą mieć poza siatką:
- `gCEffect_PS`, właściwość `Effect` (indeks w tablicy napisów): nazwa efektu, np. `eff_env_fire_campfire_02`, `eff_env_fire_fireplace_01`, `eff_item_torch_01`, `eff_env_fire_candle_01`, `eff_env_misc_glowworms_01`, `eff_env_misc_flies_01`.
- `eCStaticPointLight_PS`, właściwość `Color` (`bCFloatColor`): po wersji trzy `float` r, g, b (ogień ok. 0.99, 0.77, 0.53).

Zasięg i wysokość płomienia silnik dobiera po rodzaju efektu.

## Przedmioty

Szablony (`Templates.pak`, `…_It_<Nazwa>.tple`) mają tablicę napisów i bloki właściwości jak węzły świata. Przedmiot ma `gCItem_PS`: `Amount` (long), `GoldValue` (long), `Category` (enum `gEItemCategory`), `Texture` (`bCString`, nazwa ikony `.tga`). Model w świecie: `ResourceFileName` z `eCVisualMeshDynamic_PS`. Przedmioty leżące w świecie silnik rozpoznaje po nazwie modelu (ten sam model ma czasem kilka szablonów: najpierw szablony świata, potem fabularne, na końcu „Fake”).

Teksty (`Strings.pak`, `stringtable.ini`): UTF-16 LE, sekcja `[LocAdmin_Strings]`, wiersze `KLUCZ=angielski;;włoski;;…`, kolejność języków w `Languages=` sekcji `[LocAdmin_Languages]`. Nazwa przedmiotu: `FO_<szablon>`, opis: `ITEMDESC_<szablon>`.

Mapa (`gCMap_PS`, np. `Maps_Story_It_Map_World.tple`): `Bitmap` (`G3_Map_World.tga`), `WorldTopLeft` i `WorldBottomRight` (`bCVector`, x i z rogów obrazu w cm; dla mapy świata −236416, 171128 i 121239, −186527: kwadrat ok. 3,58 km, +z w górę obrazu, +x w prawo), dalej znaczniki `MAP_World_<kraina>_<miejsce>` (miasta, jaskinie, farmy). Sprawdzone na Ardei (x 91000, z −11000 → 467, 260 na mapie 510 px; znak miasta leży w 464, 259).

Ikony przedmiotów leżą w arkuszach `gui.pak` (`icons/compiled/g3_hud_it_*.dds`). Spis obrazków jest w `g3.igl`
(lista grup `eCImageAdmin`: `Game.dll` 0x1007b220 wywołuje `eCImageAdmin::LoadGroupList` 0x10108d70 z `Engine.dll`):
opcjonalnie GENOMFLE (napisy jako indeksy u16), u32 liczba grup, ich nazwy (`bCString`), potem każda grupa
(`eCImageGroup::Read` 0x1010d640): u32 wersja 2, 4 × `bCString`, `bCPoint`, `bCRect`, pole czytane wirtualnie, 2 × u32,
i32 liczba obrazków, każdy: `bCString` nazwa pliku `.tga`, `bCString` arkusz (`compiled/…_NN.dds`), `bCRect` (lewo,
góra, prawo, dół) na arkuszu. Port szuka rekordów obrazków (nazwa, arkusz, prostokąt) w całym pliku.
Ikona stosu w listach HUD: `gCInventoryStack::GetIconFileNames` (`Game.dll` 0x100c0ae0) – pole `Texture` `gCItem_PS`
(zestaw właściwości 0x30, +0x2c); pusta → nazwa z tablicy według `Category` (+0x28, `DAT_103f3c10`); druga nazwa to ta
sama z dopiskiem `_Grey` (`GetIcon` 0x100c0a40 bierze ją dla stosu o liczbie 0). `CreateIcons` (0x100c0a60) tworzy z nich
bitmapy, lista ekwipunku wstawia je przez `FUN_100a2c90` (`CFFGFCImageList::ReplaceImage`). Od Fix 1183 port rysuje tak każdy
przedmiot. Strony HUD w `Game.dll`: `gCHUDPage{Inventory,Skills,Spells,Documents,Quests,Loot,Trade,Synth,Transform,Dialog,…}`;
osobnej strony postaci nie ma – widok `gCHUDViewCharacter2` jest częścią stron ekwipunku i umiejętności.
Klucze opisu umiejętności / zaklęcia w widoku przedmiotu: `HUD_Req_<znacznik atrybutu>`, `HUD_Req_Skill`, `HUD_Req_MP`
(`gCMagic_PS` `MinManaCost`).

## Postacie (NPC)

Pliki `*_NPC_*.lrentdat` lokacji: encje osób (macierz położenia jak u obiektów). Tuż przed macierzami encji leży `u16` – indeks jej nazwy w tablicy napisów (`Hamlar`, `RebSmith_01`, `Orc_GameStartRaider_Warrior_01`). Imię wyświetlane w grze to tekst `FO_<nazwa>` ze `stringtable.ini` (`FO_RebSmith_01` = „Kowal”, `FO_Slave_01` = „Niewolnik”, `FO_Hamlar` = „Hamlar”). Szablon postaci (`Templates/NPC/…/<nazwa>.tple`) ma pusty `gCNPC_PS.Description`; `gCInteraction_PS.FocusNameBone` = `Head_Head_End` (imię nad głową), `gCFocus_PS.NormalModeCharacterScanRange` = 500 cm.

Za osobą leżą jej części – encje w pobliżu początku układu (0,0,0 albo −100,0,100), nazwane tym, czym są: `Hair_Head_07_Myrtana_01_S06` (włosy), `Beard_Head_02_Fat_01_S05` (broda), `Head_Fat_02_S02` (obraz twarzy: `G3_Animation_Head_Fat_02_S02`), `Head_Hero_Babe_01`, `Fat_Body_Smith` (ciało). Zakres osoby sięga przez jej części do następnej osoby.

Gniazda osoby (po bloku `eCVisualAnimation_PS`, nieodczytany jeszcze zapis): indeksy napisów zaraz za `G3_Hero_Skeleton.fxa` – głowa (`G3_Head_Fat_Myrtana_02.fxa`), głowa animowana (`…_Animated_…`), ciało (`G3_Hero_Body_FatSmith.fxa`), ruch (`.xmot`). Szukanie tych napisów w całym zakresie encji daje fałszywe trafienia (bajty innych pól wyglądające jak indeksy, np. `G3_Head_Hero_Myrtana_01.fxa` u kobiet). Napisy z rozszerzeniem `.FXA` wielkimi literami to odwołania szablonów. Numer głowy zgadza się z numerem we włosach i brodzie (`Hair_Head_09_…` na `G3_Head_Hero_Myrtana_09`). Stwory: w zakresie encji napis ciała `G3_<Rodzaj>_Body_*.fxa` (`G3_Orc_Body_Warrior`, `G3_Goblin_Body_01`, `G3_Lurker_Body_01`, `G3_Wolf_Body_01`, `G3_Scavenger_Body_01`), orkowie dodatkowo `G3_Orc_Skeleton.fxa` i głowę `G3_Orc_Head_Head01.fxa` / `…_Animated.fxa` (z `_LipSync.xmot`); części orka (`Orc_Head_S13`, `Orc_Body_Warrior_Outlaw`) to encje przy 0,0,0 jak u ludzi. Ruchy rodzaju: `<Rodzaj>_Stand_None_None_P0_Move_Stand_N_Fwd_00_%_00_P0_0.xmot` i `…_P0_Ambient_*`. Orkowie z Ardei (`Ardea_Orkboss`, `Orc_GameStartRaider_Warrior_0x`) są w `…_Ardea_NPC_01`, stwory fabularne w osobnych plikach (`…_StoryLurker`, `…_HogarOrks`), reszta w SysDyn. Encje świata (sysdyn) nie mają części – postacie fabularne mają włosy w siatce głowy.

Głowy postaci fabularnych (`G3_Head_Hero_Gorn_01.xact`) mają tylko dwie podsiatki: twarz (`G3_Human_Gorn__Face_01`) i włosy (`…__Hair_01`), bez osobnej siatki oczu (`…_b`) i bez kości oczu. Gałki oczne to dwie rozłączne kule w siatce twarzy (u Gorna po 94 wierzchołki, ok. 3,5 cm, x ±2…5, y 182–185), obie z tym samym prostokątem uv obrazu twarzy (0–0,27 × 0,84–0,99). Obraz jest rzutowany na kulę na wprost (u ≈ 0,134 − 0,108·dx, v ≈ 0,915 − 0,06·dy dla kierunku od środka kuli), przód kuli trafia w środek źrenicy – w pozie spoczynkowej oczy patrzą prosto. Zwykłe głowy (`G3_Head_Hero_Myrtana_*`) mają trzy podsiatki: `G3_Animation_Head_Main_01` (twarz z otworami oczu w geometrii), `…_Eyes_01` (oczy, obraz `G3_Animation_Head_Eyes_01_S1..S8` 256², źrenica na środku) i `…_Mouth_01`; oczy także patrzą prosto w pozie spoczynkowej. Gałki są przypięte do `Hero_Head_Head_1`.

Szablony `NPC/__Master_Humans/HumanBodyParts_FacialStuff_<napis>.tple`; siatki `G3_Items_Head_Stuff_01/G3_Animation_Head_<Hair|Beard>_<grupa>_<nr>_<styl>.xcmsh` (grupy Myrtana 01–09, Fat 01–02, Slave 01–03, Woman 01; style 01–03, u kobiet 01–05), obrazy kolorów `G3_Animation_Head_Hair_Myrtana_01_S1..S10` (S00..S09 w nazwie).

## Interfejs (`gui.pak`)

W `g3.gui.res` oryginalny interfejs deklaruje krój `Times New Roman`, dostarczany przez system Windows, a nie jako plik fontu w `.pak`. Port próbuje załadować `Gothic 3.ttf` z głównego katalogu `Data` albo `Data/Fonts`; gdy pliku brakuje lub jest nieprawidłowy, korzysta z osadzonego w Tempest kroju Roboto. Czcionka Gothic 3 nie jest kopiowana do repozytorium ani binarium.

- `resources/g3.gui.res` – tekst XML: `<dialogs>` z oknami (`IDD_PAGE_*` strony 1024 × 768, `IDD_VIEW_*` widoki, `IDD_MENU_*` ekrany menu). Okno ma `GUI.Window.Placement="lewo,góra,prawo,dół"` (kontrolki względem okna), `GUI.Window.Class` (Static, Button, TabCtrl, ListCtrl, ProgressBar, Slider), obraz tła `GUI.View.Bitmap` / `GUI.Static.Bitmap` (np. `g3_hud_view_inventory_back.tga`), czcionkę (Times New Roman, wysokość −19 = 19 px, waga 700). Narzędzie: `tools/guires.py`, w porcie `src/g3/guires.*` (Fix 1642).
- Mapa dziennika (`Game.dll`): strona zadań `gCHUDViewQuests2` (0x10084a00) tworzy widok świata `gCHUDViewWorld2` (0x10084f30, dialog 0x7559 = 30041) w miejscu kontrolki 0x4fb1 i widok miejsca `gCHUDViewLocation2` (dialog 0x757c = 30076: 0x5000 nazwa, 0x5001 „Reputacja”, 0x5002 wartość, 0x4fff obraz) w miejscu 0x4ffe. Każde miejsce to przycisk; `OnCommand` (0x10088f00, tablica 0x10089004): 0x4fb2 + i = miejsce i dla i 0..20 (kolejność alfabetyczna jak w tablicy nazw 0x103f2938: Ardea … Trelis), 0x4fc8 Vangard, 0x4fc9 WolfClan, 0x4fcb Main, 0x4fca World; 0x502b i 0x502a to napisy pod Main i World. Na `g3_hud_maps_03` namalowana jest tylko część znaków. Nazwa atrybutu z numerem kontrolki nieznana (plik czyta `GUI.dll`): port znajduje go po numerach i zapisuje w logu (`journal map: … g3.gui.res: …`).
- Mapa dziennika: `IDD_VIEW_WORLD_2` (442 × 392, `gCHUDViewWorld2` 0x10085000; w dzienniku 38,46–480,438) ma tło `GUI.View.Bitmap` = `g3_hud_view_world_back` (`g3_hud_backgrounds_15`, 1,1, 580 × 599) i 25 przycisków 18 × 18 z `GUI.Static.Bitmap` = `g3_hud_icon_location_*` (`GUI.Window.ID` 20402–20427) i napisy Main / World (20523 / 20522) (Fix 1806). `G3_Map_World` (`g3_hud_maps_03`, 1,1, 510 × 510) to zwój mapy z ekwipunku, ma 20 znaków namalowanych; `G3_Map_Caves` (513,1) to ta sama kraina bez znaków. Położenie przycisku na `G3_Map_World`: x × 1,267 − 3, y × 1,538 − 41 pikseli (środkowe wartości z 20 znaków).
- Dokumenty w `g3.gui.res` (Fix 1807): `IDD_VIEW_DOCUMENT_2` 14,16–635,654 (`g3_hud_view_document_back`), `IDD_VIEW_DOCUMENTS_2` 634,16–946,654. Księga `IDD_VIEW_BOOK_2` 24,83–625,587: nagłówek 20538 (36,33–280,77), lewa 20539 (36,89–280,471), prawa 20540 (326,33–570,471). List `IDD_VIEW_LETTER_2` 158,81–491,588: nagłówek 20535 (11,33–323,58), tekst 20536 (20,71–308,485). Przepis `IDD_VIEW_RECIPE_2` w tym samym miejscu: nazwa 20438 (6,28–318,53), obraz 20439 (38,60–102,128), opis 20440 (114,60–286,132), wartości 20441 (38,138–286,288), składniki 20442/20444 (6,295–318,324 / 38,331–286,401), wiedza 20443/20445 (6,408–318,433 / 38,440–286,476). Mapa `IDD_VIEW_MAP_2` 36,51–612,619, obraz 576 × 568. Pismo: `GUI.Window.Font.Height` −19 nagłówki (pogrubione, pochyłe), −14 teksty. Dolne bity `GUI.Window.Style`: 1 środek, 4 środek w pionie, 0x20 jeden wiersz.
- Przepis w `Game.dll` (0x1007f500): `FO_`/`ITEMDESC_` rzeczy z `ResultItem`; składniki (0x100a4b10) od czwartego do pierwszego: „%3u x ” + nazwa i „%3u x ” + `HUD_In_Inventory` (0x100a4c10); `ReqSkill1` jako `FO_It_<nazwa>`, bez niego ukryte. Mapa (`gCHUDStaticMap` 0x100a8770, `gCMap_PS::CalcUV` 0x101a42e0): `G3_HUD_Arrow.tga` 32 × 32 obrócona (0x100a87f0), obok `G3_HUD_Marker.tga` z napisem dla znaku miejsca (0x100a8a60).
- Obrazy `.tga` widoków są spakowane w arkusze `icons/compiled/g3_hud_backgrounds_NN.dds` (1024², DXT5, odstęp 1 px); prostokąty obrazów na arkuszach są w `g3.igl`. 00–08: całe ekrany 1024 × 768 (03 – zapis i wczytywanie ze skrzynią, 07 – wczytywanie z wojownikiem i mapą, 01/02 – tytuł), 09 – dziennik (937 × 638), 10 – ekwipunek (312 × 638; 11 – lista łupu `IDD_VIEW_LOOT_POOL`: tytuł, przyciski „Alles nehmen” 26,42–146,78 i „Schliessen” 166,42–286,78, lista 26,88–286,568, złoto na dole; strona `IDD_PAGE_LOOT`: łup 14,16, przedmiot 368,16, ekwipunek 688,16) oraz umiejętności (621 × 638), 13 – księga zaklęć, 14 – postać (312 × 638: doświadczenie, atrybuty, ochrona), 15 – mapa świata, list, przepis, 16 – księga, pasek boczny (62 × 499), handel, przedmiot (287 × 350), 17 – rozmowa, potwierdzenie, ilość, pasek szybkiego wyboru (540 × 56), ramka paska stanu (201 × 19), przyciski i obrazy pory dnia (158 × 34). Miejsca w silniku: `src/hudart.h`.
- Handel zachowuje ramki widoków kupca i bohatera z arkusza 16 oraz ramkę szczegółów przedmiotu; układ trzech kolumn dopasowuje się do proporcji ekranu. Po zaznaczeniu towaru kupca można natychmiast kupić jedną sztukę albo cały pozostały stos; zakup wymaga odpowiedniej ilości złota. „Wyjdź” wraca do rozmowy.
- Wnętrze ramki szczegółów jest rozjaśnione jednolitym tłem, aby zachować czytelność tekstu; obwódka z arkusza 16 pozostaje narysowana z oryginalnej tekstury.
- `icons/compiled/g3_hud_icons_00.dds` – kompas, ikony stron paska bocznego (skrzynia, wojownik, księga, mapa, pióro, wyjście), kategorii ekwipunku (miecz, tarcza, zwój, flakon, narzędzia), znaczki zadań, czerwony pasek wczytywania (128 × 13).
- `icons/compiled/g3_hud_it_<kategoria>_00.dds` – ikony przedmiotów w siatce co 66 px (ok. 15 w rzędzie), bez spisu nazw; na arkuszu broni brakująca ikona ma napis „Shield Round” – kolejność nie jest alfabetyczna (arkusz dokumentów: najpierw trzy mapy `It_Map_*`, potem księgi i listy na przemian), a arkusze mają więcej ikon niż nazw w szablonach (np. 148 zdolności na 72 nazwy `IT_Perk_*`); `gui.pak` nie ma spisu ikon.
- `themes/g3/compiled/theme_g3.thm` (GENOMFLE) + `theme_g3_00.dds` (2048²): elementy kontrolek; nazwy elementów (`theme_g3_element_*.bmp`) w tablicy napisów, rekordy po 0xF9 B od 0x337, w każdym prostokąt `lewo,góra,prawo,dół` na arkuszu (rekord k należy do napisu k+1). Kamienne tekstury są barwione przez kontrolki.
- Menu opcji (`Game.dll` 0x10090f50, strona opcji): przyciski `HUD_Menu_Options_Performance`, `_Video`, `_Audio`, `_Controls`, `_Difficulty`, `HUD_Menu_Back`; obrazy stron z `g3.igl`: `g3_hud_view_menu_options_back` (01), `_options_video_back` (08), `_options_audio_back` (05), `_performance_back` (04), `_difficulty_back` (04). Teksty suwaków: `HUD_Performance_*` (Low/Medium/High/VeryHigh/Custom, TextureQuality, ShadowQuality, TextureFiltering, VegetationQuality…), `HUD_Slider_Value_On/Off/Bloom/DepthOfField`. Port (Fix 1182) rysuje wszystkie grupy na obrazie 08.
- Teksty interfejsu w `stringtable.ini`: `HL_*` (nagłówki, np. `HL_INV_Weapons` „Broń”, `HL_Attributes`), `ATTRIB_*` (atrybuty i ochrona), `GO_Level`, `GO_XP`, `GO_XPNext`, `GO_LearningPoints`, `HUD_GoldAmount`, `HUD_GoldValue`, `HUD_File_*` (Zapisz, Wczytaj, Usuń, „Zapis gry nr”, „Nowy zapis”), `HUD_Menu_Back`. Próg kolejnego poziomu: 500 · (L+1)(L+2)/2.

## Dialogi (`compiledinfos_G3_World_01.bin`)

GENOMFLE: `u16 1, u32 liczba` (4591), potem rozmowy jedna po drugiej (`u16 0x53, u16 0x53, u32 rozmiar`, blok właściwości `gCInfo_PS`, 32 właściwości): `Name` (BPANKRATZ31089), `SortID` (kolejność wyborów), `Owner` (kto mówi: nazwa encji postaci, np. `Hamlar`; `PC_Hero` – rozmowy wspólne, np. `BPANKRATZ30` „Koniec”), `Parent` (dostępna dopiero po tej), `Quest`, `ConditionType` (`gEInfoCondType`), `Type` (`gEInfoType`), `GoldCost`, `ConditionPlayerKnows` / `ConditionPlayerKnowsNot` (`bTObjArray<bCString>`: u8 wersja, u32 liczba, indeksy napisów – nazwy rozmów i zdarzeń gry), `CondItems` + `CondItemAmounts` (`bTValArray<unsigned long>`), `CondSecondaryNPC`, `Permanent`, `ClearChildren`, `Folder`, `InfoScript`.

`InfoScript` (`bTPropertyObject<gCInfoScript_PS>`): `u16 0x53, u32 rozmiar`, blok z `InfoScriptLines` (u8 wersja, u32 liczba, dla każdej linii 3 B, `u16 0x53, u32 rozmiar`, blok `gCInfoScriptLine_PS`: `Command`, `Description`, `Entity1`, `Entity2`, `ID1`, `ID2`, `Text` – `eCLocString` = klucz w `stringtable.ini`), `CurrentScriptLine`, `ScriptIsRunnig`. Polecenia (od najczęstszych): Say, SetGameEvent, Description (etykieta wyboru), Give (Entity1 daje ID1 w liczbie ID2 osobie Entity2), SaySVM, GiveXP (ID1), End, SetRoutine, ClearGameEvent, SetTeachEnabled, SetTradeEnabled, ModReputEnc, Attack, CloseQuest, RunQuest, ShowSubtitle, ShowPicture...

`Type`: 1 i 2 – postać zaczyna sama, 3 (i 4) – wybór gracza (etykieta: pierwsza linia gracza), 0 i 5 – komentarze. Fix 1395: w pliku 15 540 poleceń `Say` (+87 `say`): `Entity1` = `player` 5372, `npc` 10246, raz `Lester`, raz puste. 337 rozmów typu 3 zaczyna się od `Say [npc]`, 332 z nich ma rodzica: to dalszy ciąg wypowiedzi rozmówcy po rodzicu (310 rodziców; jedno dziecko albo kilka o wykluczających się warunkach). Port wykonuje je sam, bez menu (zgadywane, `Game.dll` nieodczytany). `ConditionType` – wartości wyliczenia `gEInfoCondType` z `Game.dll` (rejestracja nazw z liczbami): 0 Crime, 1 Fight, 2 Hello, 3 General, 4 Overtime, 5 Open, 6 Activator, 7 Running, 8 Delivery, 9 PartDelivery, 10 Success, 11 DoCancel, 12 Failed, 13 Cancelled, 14 Join, 15 Dismiss, 16 Teach, 17 Trade, 18 PickPocket, 19 Ready, 20 Lost, 21 Reactivator, 22 Won, 23 MasterThief, 24 EnclaveFriend, 25 PoliticalFriend, 26 FirstWarn, 27 SecondWarn, 28 MobJoin, 29 SlaveJoin, 30 LongTimeNoSee, 31 EnclaveCrime, 32 PoliticalCrime, 33 MobDismiss, 34 Wait, 35 Heal, 36 Animal, 37 Companion, 38 NotFriend, 39 NotFriendOrThief, 50 NothingToSay, 51 End, 52 Back, 53 StepBack (40–49 nieużywane). Sprawdzanie w `gCInfo_PS::AreConditionsFulfilled` (0x101c3370; Hello – postać jeszcze nie rozmawiała z graczem (bajt +0x14 jej `gCDialog_PS`, `TalkedToPlayer`; ustawia go `gCInfoManager_PS::EndInfoManager` (0x101cda80) dopiero na końcu rozmowy, obu jej stronom poza graczem); Teach, Join, MobJoin, Dismiss – flagi `gCDialog_PS` postaci (+0x28, +0x29, +0x2a) i jej drużyna (do opracowania); pola `gCQuest_PS`: +0x14 `Type`, +0xac stan, +0x58 liczba `DeliveryEntities`, +0x78 `DestinationEntity`): Open i Activator – zadanie w stanie Open i `FinishedQuests` zakończone (`AreFinishedQuestsFinished`: żadne nie jest Open, Running ani Lost; dla areny dodatkowo stan areny); Running i DoCancel – Running; Success – Success; Failed – Failed; Cancelled – Cancelled; Lost – Lost; Won – Won; Ready – Open albo Running; Reactivator – Lost i typ Arena; Overtime – Running i minął `RunningTimeDays`; Delivery – Running, a według typu: HasItems – właściciel rozmowy to `DestinationEntity` i gracz ma wszystkie `DeliveryEntities`, Defeat – `DestinationEntity` pokonany, BringNpc – wszystkie `DeliveryEntities` blisko celu, FollowNpc – blisko `DestinationEntity`, pozostałe typy – sam stan Running; PartDelivery – Running, typ HasItems, gracz ma część przedmiotów, ale nie wszystkie. Na końcu wspólne warunki: `CondItems` (ilość 0 znaczy: gracz nie może mieć tego przedmiotu) i dalsze listy (do opracowania). Zadania zaczynają się głównie przez rozmowy z warunkiem 6 (tylko 57 poleceń RunQuest).

Lista rozmów (`gCInfoManager_PS::GetInfoList`, 0x101ce2f0; pola `gCInfo_PS`: +0x0c `Name`, +0x10 `SortID`, +0x14 `Owner`, +0x18 `InfoGiven`, +0x1c `Parent`, +0x20 `Quest`, +0x28 `ConditionType`, +0x30 `Type`): brane są informacje jednej postaci (rozmówcy, a gdy nie ma żadnych – drugiej strony), tylko z `Parent` pustym albo nie (zależnie od wywołania) i jeszcze niepowiedziane (`InfoGiven`; wyjątek: End). Kolejno: pierwsza spełniona typu 0, pierwsza typu 1, wszystkie typu 7, wszystkie typu 2, wszystkie typu 3 i 4. Te ostatnie są sortowane (`SortInfosCbk`, 0x101cde00): rosnąco według `ConditionType`, potem informacje gracza (`Owner` = gracz) za informacjami postaci, potem rosnąco według `SortID`. `RemoveDuplicatedInfos` zostawia tylko pierwszą z End (51), Trade (17), MasterThief (23) i NothingToSay (50). NothingToSay zostaje tylko wtedy, gdy poza nią jest najwyżej End.

Pliki źródłowe tych samych rozmów: `Infos/G3_World_01/<Name>_info_G3_World_01.info` (tekst INI: `InfoScript_Commands=Say;Say;Give;...`, `InfoScript_Entities1=player;npc;...`, `InfoScript_Texts=...`). Głos: `<Język>_ogg/INFO_<głos>_<postać>_<klucz bez INFO_>_<Język>.ogg` (np. `Polish_ogg/INFO_Orc_Warrior_Hard_Gunock_BPANKRATZ31089_Polish.ogg`), ruch ust: `<Język>_LipSyncData/…xlip`, okrzyki: `SVM_<głos>_<nazwa>_NN`. Narzędzie: `g3check info compiledinfos_G3_World_01.bin Hamlar`.

## Ruch ust (`.xlip`, `_LipSync.xmot`)

Głowy w dwóch wersjach: zwykła (`G3_Head_Fat_Myrtana_02.xact`) i z kośćmi twarzy (`G3_Head_Fat_Animated_02.xact`, w gniazdach osoby zaraz za zwykłą): te same siatki, dodatkowe węzły `Hero_Head_Jaw_A/B`, `Hero_Head_Upper_Jaw_*`, `Hero_Head_Upper_Lip_*`, `Hero_Head_Down_Lip_*`, `Hero_Head_mid_Lip_*`, `Hero_Head_UpDown_*`, `Hero_Head_Upper_EyeBrown_*`, `Slot_Hair`, `Slot_Beard`, `Slot_Helmet`. Postacie fabularne: `G3_Head_Hero_Gorn_01` / `G3_Head_Hero_Gorn_Animated_01`.

`<głowa Animated>_LipSync.xmot`: ruch o 15 klatkach co 0,04 s (0,56 s); klucze mają tylko kości twarzy (ścieżki ciała bez kluczy), klatka N to poza ust N.

`Speech_<Język>.pak`: `<Język>_LipSyncData/INFO_<głos>_<postać>_<klucz>_<Język>.xlip` – GENOMFLE, `u16 1`, `u32 liczba`, potem `liczba × (f32 czas w s, u32 poza 1–13)` (np. 51 zmian w 4 s kwestii); obok `<Język>_ogg/…ogg` z nagraniem.

Jak gra składa z tego ruch (`eCWrapper_emfx2Motion::CreateLipSyncMotion`, `Engine.dll` 0x10052cb0): dla każdej ścieżki ruchu `_LipSync` mającej co najmniej 14 kluczy (położenia, obrotu albo skali) tworzy nową ścieżkę, w której każda głoska z `.xlip` (`eSPhone`: 8 bajtów, czas i rodzaj) daje klucz w chwili głoski o wartości klucza nr *rodzaj* ścieżki źródłowej. Silnik ruchu przechodzi między kluczami płynnie (interpolacja), więc usta przechodzą z pozy w pozę, a nie przeskakują. Ruch gra `eCVisualAnimation_PS::PlayFacialMotion` (0x10030a20), uruchamia go `Entity::StartFacialAni` (`Script.dll` 0x10016b70).

## Zadania (`*_quest_G3_World_01.quest`)

Pliki źródłowe `Quests/G3_World_01/<Name>_quest_G3_World_01.quest` (ok. 590, bez wersji skompilowanej), tekst INI z sekcją `[Quest]`: `Name`, `Type` (`gEQuestType` z `Game.dll`: 0 HasItems – przynieś przedmioty, 1 Report – zanieś wiadomość, 2 Kill, 3 Defeat, 4 DriveAway, 5 Arena, 6 BringNpc – przyprowadź postać, 7 FollowNpc – idź za postacią, 8 EnterArea, 10 FreeEnclave – wyzwól miasto, 11 Plunder, 12 Sparring, 13 SpellCast; 9 nieużywane), stan zadania (`gEQuestStatus`: 0 Open, 1 Running, 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost, 7 Won), `LogTopic` (tytuł w dzienniku: klucz `stringtable.ini`, np. `QUEST_FILLER5` „Znajdź Xardasa!”), `ExperiencePoints` (nagroda), `PoliticalSuccess` + `PoliticalSuccessAmount` (reputacja), `EnclaveSuccess`, `AttribSuccess`, `Folder` (np. `Myrtana/Ardea_City/`), `DeliveryEntities` + `DeliveryAmounts` (przedmioty, postacie, cel), `DestinationEntity` (komu oddać / dokąd), `RunningTimeDays` (limit czasu), `FinishedQuests`. Czytanie (Fix 1210) jak `gCQuest_PS::Read` (Game 0x10159bc0) przez
`eCConfigFile` (Engine: `ReadFile` 0x102a2120, `GetValue` 0x1029fe10): linia przycinana; `[nazwa]` zaczyna sekcję
(porównanie bez wielkości liter); inaczej klucz = słowo przed `=`, wartość = słowo po nim (oba przycięte); wartości z
sekcji `Quest`, klucze bez wielkości liter, pierwszy wpis wygrywa; listy dzielone `;`, słowa przycinane; `SpellName` tylko
przy `Type` 13. `LoadQuestsFromInis` (0x1015e610) bierze pliki z `Data/Quests/<świat>/` (`GetQuestDir` 0x1015e550), przy
powtórzonej nazwie zostaje pierwsza („Duplicated quest name”).

Zadanie zaczyna się rozmową z warunkiem 6 (albo poleceniem `RunQuest`), kończy rozmową z warunkiem 8 (warunek 9 oznacza częściową dostawę) – dla typu 1 rozmową z postacią z `DeliveryEntities` (Hamlar_gotoReddock: Javier „Hamlar przysłał mnie”), dla typu 0 gdy gracz ma przedmioty. Dziennik gry pokazuje przy zadaniu kwestie rozmów z tym zadaniem (`Quest`, bez `SuppressLog`). Teksty: `HUD_Quests`, `HUD_Quest_Running/Success/Failed`, `HUD_NoQuestSelected`, `GO_QuestRunning` („Nowe zadanie”), `GO_QuestSuccess`, `GO_QuestFailure`, `GO_PoliticalFame_PAL_*` (reputacja). Strona: `IDD_VIEW_QUESTS` (tło: atlas 09, mapa świata `g3_hud_maps_03.dds` – 1024 × 512, dwie mapy 510 × 510: ze znakami miast od 1,1 i czysta od 513,1; `g3_hud_maps_00..02` – mapy okolic 512 × 512), obrazki pory dnia w atlasie 17 (158 × 34: 573,606 dzień, 733,606 świt, 774,501 zmierzch, 774,537 noc).

Port odczytuje limity `RunningTimeYears`, `RunningTimeDays` i `RunningTimeHours`: warunek rozmowy Overtime
otwiera się po ich przekroczeniu dla trwającego zadania (`gCQuest_PS::IsOvertime`, 0x101570b0). Brak limitu
nie powoduje przeterminowania. Dla celów Kill, Defeat i BringNpc port sprawdza każdą wskazaną postać; cele
z liczbą większą niż jeden nie są jeszcze śledzone. Dotychczasowa obsługa DriveAway, Arena i Plunder przez
powalenie jest przybliżeniem; Sparring i SpellCast nie mają jeszcze automatycznej obsługi celu. Pozostałe warunki,
stany i nagrody inne niż XP nadal wymagają dalszego podłączenia.

### Menedżer zadań `Game.dll` (Fix 1569–1572, odczyt bajtów i dekompilacji)

- **Liczniki** (`gCQuest_PS` +0x6c, po jednym na `DeliveryEntities`) podnoszą zdarzenia `gCQuestManager_PS` → `gCQuest_PS`:
  `OnNPCKilled` 0x10159110 (typy 2, 3, 4: każda pozycja o nazwie zabitego +1), `OnNPCDefeated` 0x10159490 (typ 3 w każdym
  stanie; typy 5 i 12 tylko Running: pozycja o nazwie powalonego +1; bohater powalony przez pozycję areny → Lost 6),
  `OnEnter` 0x10158e20 (typ 8: `DestinationEntity` = strefa, pierwsza pozycja = wchodzący), `OnLeave` 0x10158e90 (typy 5,
  12: bohater wychodzi z areny w walce, `gCArena_PS` +0x18 = 1 → Lost; pozycja wychodzi z areny → +1),
  `OnEnclaveStateChanged` 0x10159710 (typ 10), `OnReceiveItem` 0x10158c70 (typy 0, 11), `OnSpellCast` 0x1015acc0 (typ 13),
  `gCInfo_PS::OnDelivery` 0x101c2620 (typy 1, 4: pierwsza pozycja o nazwie właściciela rozmowy +1). Po każdej zmianie
  `CheckDeliveryEntitiesStatus`.
- **`CheckDeliveryEntitiesStatus`** 0x10156bb0: tylko stan Open, Running albo Lost (typ 13 tylko Running); tablica skoków
  0x10156c50 (0x10156bf0 liczniki, 0x10156c47 koniec), bajty indeksów 0x10156c58 dla typów 0–13: `0,0,0,0,0,0,0,0,0,1,0,0,0,0`
  – wszystkie typy poza 9 idą do liczników. Wszystkie liczniki ≥ `DeliveryAmounts` → `SetStatus` Won (7) dla typu 12
  (0x10156c16), inaczej Success (2). Zadanie kończy się od razu w świecie, bez rozmowy.
- **`OnDelivery`** (rozmowa z warunkiem 8 opowiedziana; tablica 0x101c2bac, bajty indeksów 0x101c2bbc dla typów 1–13:
  `0,3,1,0,3,1,2,3,3,3,3,3,1`): typ 0 – przekazanie brakujących przedmiotów (`Give`, potem `OnReceiveItem`) i
  `HUD_MissingItem`; typy 1, 4 – licznik właściciela +1 i sprawdzenie; typy 3, 6, 13 – `SetStatus` Success i dla każdej
  pozycji `StopBringNPC`, `PartyEnabled`/`SlaveryEnabled`/`MobEnabled` = 0; typ 7 – Success i `StopGuidePlayer`; typy 2, 5,
  8, 10, 11, 12 – nic (kończą je liczniki).
- **Warunki rozmów** (`gCInfo_PS::AreConditionsFulfilled` 0x101c3370): Delivery (8) – zadanie Running (0x101c3b54), potem
  tablica 0x101c5eac dla typów 0–7: typ 0 – właściciel = `DestinationEntity` i gracz ma wszystko
  (`HaveNPCsAllRequiredItems`); typ 3 – postać `DestinationEntity` (`GetNPC`) ma `DefeatedByPlayer` (`gCNPC_PS` +0xa4),
  brak takiej postaci → prawda; typ 6 – każda pozycja w drużynie gracza (zestaw własności 0x4d, przywódca +0x14 = gracz)
  i najwyżej **2000 cm** od `DestinationEntity` (double 0x10308408); typ 7 – każda znaleziona pozycja najwyżej **500 cm**
  od `DestinationEntity` (double 0x10308328); pozostałe typy (1, 2, 4, 5, 8–13) – samo Running. PartDelivery (9) –
  Running, typ 0, gracz ma część przedmiotów. Success (10) – stan dokładnie 2 (0x101c4033), Won (22) – dokładnie 7
  (0x101c412d).
- **Odstępstwa portu (nasze):** Report (1) – rozmowa otwarta tylko u pozycji z niepełnym licznikiem (nie powtarza się);
  Report bez `DeliveryEntities` kończy się rozmową; zliczani powaleni / zabici to różne osoby (`recordQuestOpponent`);
  zapasowe sprawdzanie celów co 0,5 s (`storyUpdate`) dla starych zapisów i własne reguły portu (DriveAway przez powalenie,
  BringNpc 20 m, EnterArea 7 m bez strefy) tylko dla zadań bez rozmowy Delivery; FollowNpc z celem, którego port nie
  znajduje w plikach świata – rozmowa czeka na dojście przewodnika (Fix 1573; gra przy braku celu otwiera ją od razu).

## Postacie: wyliczenia gCNPC_PS

Czytnik encji zachowuje także `PoliticalAlignment`, `Species`, `AttitudeToPlayer2`, `LastPlayerCrime` i `Enclave`
z `gCNPC_PS`, `AIMode`, `CurrentState`, `LastTask` z `gCScriptRoutine_PS` oraz `PartyLeaderEntity`,
`PartyMemberType`, `Waiting` z `gCParty_PS`. Brak właściwości różni się od obecnej wartości zerowej lub pustej
referencji. Gatunek i przynależność instancji mają pierwszeństwo przed szablonem. Odczytane identyfikatory
przywódców nie są jeszcze wiązane z encjami; członkostwo w drużynie bohatera jest na razie obsługiwane przez
polecenia skryptów, niezależnie od danych `PartyLeaderEntity`, `PartyMemberType` i `Waiting` z instancji.

Kolejność wartości wyliczeń jest taka, jak kolejność ich nazw w napisach `Game.dll` (sprawdzone na szablonie
Hamlara: `PoliticalAlignment = 8` to niewolnik, `Species = 0` to człowiek).

- `gEPoliticalAlignment`: 0 None, 1 Orc, 2 Nrd, 3 Reb, 4 Mid, 5 Ass, 6 Nom, 7 Out, 8 Slave, 9 Pirate
- `gEAttitude`: 0 None, 1 Friendly, 2 Neutral, 3 Angry, 4 Hostile, 5 Predator, 6 Panic
- `gESpecies`: 0 Human, 1 Skeleton, 2 Zombie, 3 Golem, 4 Demon, 5 Orc, 6 Goblin, 7 Troll, 8 Minecrawler,
  9 Scavenger, 10 Wolf, 11 Boar, 12 Sabertooth, 13 Shadowbeast, 14 Bison, 15 Rhino, 16 Ripper, 17 Lurker, 18 Varan,
  19 Snapper, 20 Alligator, 21 Trex, 22 FireVaran, 23 Bloodfly, 24 Lizard, 25 Fish, 26 Meatbug, 27 Vulture,
  28 Rabbit, 29 Deer, 30 Chicken, 31 Molerat, 32 Snake, 33 Pig, 34 Cow, 35 Spider, 36 Turtle, 37 Bird,
  38 Gargoyle, 39 SwampLurker, 40 EMPTY_B, 41 Ogre, 42 Ray, 43 Scorpion, 44 Seagull, 45 Walrus, 46 Whale,
  47 Eagle, 48 FireGolem, 49 IceGolem, 50 ScorpionKing, 51 Stalker, 52 Dragon
- `gEAIMode`, `gEAttackReason` (m.in. `Revolution`), `gEEnclaveStatus` (Routine, Attack, Flee): nazwy w `Game.dll`.
  `gCEnclave_PS` ma pola `Raid` i `Revolution`: powstanie miasta (Ardea_Revolution), w którym niewolnicy
  i rebelianci walczą z orkami.

## Biblioteki gry (same nazwy, bez kodu – `tools/eksporty.py`)

- `scripts/Script_Game.dll` nie eksportuje nic: to skrypty gry, które korzystają z API `Script.dll`. Ich logika (wzory obrażeń, ceny, nauka) jest skompilowana – nie odtwarzamy jej z kodu maszynowego, wartości bierzemy z danych (szablony), a wzory są własne. Same napisy pokazują, co skrypty robią:
  - stany AI `ZS_*` (np. `ZS_Attack`, `ZS_Attack_Parade`, `ZS_Flee`, `ZS_FollowPlayer`, `ZS_GuidePlayer`, `ZS_Trader_*`, `ZS_HealSelf`, `ZS_RansackBody`, `ZS_EatBody`, `ZS_Arena`),
  - zdarzenia `On*` (`OnDamage`, `OnHit`, `OnPlayerGetDamage`, `OnPlayerPotionQuickUse`, `OnAttack_*`), funkcje `Get*`/`Is*`/`Can*` (`GetAttitude`, `GetAttackRange`, `IsBoss`, `IsGuard`, `CanParade`, `WantToFlee`),
  - ochrony: `PROT_BLADE`, `PROT_IMPACT`, `PROT_MISSILE`, `PROT_FIRE`, `PROT_ICE`, `PROT_LIGHTNING` (`Get/Set/AddProtection*`),
  - umiejętności (perki): przedmioty `It_Perk_*` (np. `1H_1..3`, `Shield_1..2`, `LightArmor`, `HeavyArmor`, `Barter`, `Smith_1..3`, `PotionHP`, `Sneak_1..2`, `Acrobatic`, `Sprinter`, `Hunter_1..2`, `Paladin`, `Firemage`…), nauka `TeachSkill`/`SetTeachEnabled`, handel `DoTrade`/`SetTradeEnabled`/`GenerateTradeInvFromTreasureSets`,
  - komunikaty `GO_*` (`GO_LevelUp`, `GO_Learned`, `GO_XP`, `GO_NoLearnRequirements`) i `HUD_MissingAttrib`/`HUD_MissingSkill`.
- `Script.dll` eksportuje API skryptów (2141 nazw): klasy `Entity`, `PSNpc`, `PSInventory` (np. `EquipStack`, `UseStack`, `TeachSkill`, `HasLearnedSkill`, `GenerateTradeInvFromTreasureSets`), `PSItem` (`IsFullBody`, `IsRobe`, `GetQuality`, `GetSkill`), `PSSkill` (`GetRequiredSkill`), `PSDamage`, `PSDamageReceiver`, `PSRoutine`, `PSParty`, `PSQuestManager`…
- `Game.dll`: zestawy własności `gC*_PS` (m.in. `gCArmorSet_PS`, `gCDamage_PS`, `gCDamageReceiver_PS`, `gCSkill_PS`, `gCRecipe_PS`, `gCLock_PS`, `gCArena_PS`), wyliczenia `gEAction_*`, `gEAniState_*`, `gEAttackReason_*`, `gEAIMode_*`; pola szablonów przedmiotów: `Damage`, `DamageType`, `DamageAmount`, `DamageHitMultiplier`, `Modifiers`, `ReqAttrib1..4Tag/Op/Value`, `RequiredSkill1..2`; napisy atrybutów w tabeli napisów: `ATTRIB_*`, `ATTRIBTAG_*`, `ATTRIBDESC_*`; plik `data/workspace/skilladmin.txt`.
- `GUI.dll`, `Dialogs.dll`, `SCM.dll`: okna, okna błędów edytora, moduł SCM – bez znaczenia dla rozgrywki.

## Atrybuty i umiejętności

- `Workspace/skilladmin.txt` (INI): `Attrib.Count=25` – tagi `Hitpoints, Mana, Stamina, Strength, Dexterity, Intelligence, Endurance, Prot_Blade, Prot_Impact, Reputation_ORC/REB/ASS/NRD/MID/NOM/Gladiator/Thief/Hunter/Smith/Alchemist/Mage, Prot_Missile, Prot_Ice, Prot_Fire, Prot_Lightning` (z `Enum=ATT_*`, `Cap=`; `Cap` to wartość logiczna czytana przez `gCStatsAdmin::Read` 0x10189ef0 – przy niej `gCAttrib::Cap` 0x10186f20 przycina bieżącą wartość do maksimum i od dołu do minimum; to nie limit nauki: `gCInfo_PS::OnEndInfo` 0x101c1270 podnosi przy nauce razem `SetMaximum` i `SetBaseValue`); `Trait.Count=6` – `Lockpick1..3`, `Pickpocket1..3`. W szablonach skróty `STR`, `DEX`, `INT`… (`ReqAttrib*Tag`).
- Przedmiot umiejętności `Items_Skills_<grupa>_It_Perk_<nazwa>.tple` (kategoria 10, obrazek `IT_Perk_*.tga`) wskazuje polem `Skill` (GUID) na szablon umiejętności `Skills/Skills_Passive/Skills_Passive_<grupa>_Perk_<nazwa>.tple` (`gCSkill_PS`): `Tag` (np. `1H_1`, `LightArmor`), `LearnPoints` (5), `ReqAttrib1..4Tag/Value` (np. `STR` 100, `INT` 100), `ReqSkill1` (GUID), `Category` (`gESkillCategory`: 0 Combat, 1 Hunting, 2 Magic, 3 Smithing, 4 Theft, 5 Alchemy, 6 Misc, 7 Cooking –
kolejność napisów w kodzie rejestracji `Game.dll`), `SortOrder`; zaklęcia także `SpellDeity` (`gESpellDeity`
0 Adanos, 1 Beliar, 2 Innos, 3 None, rejestracja 0x102095d0).
- Okno umiejętności `Game.dll` (0x10085da0) ma 7 nagłówków grup w tej kolejności: `HL_Skills_STR`, `HL_Skills_DEX`,
  `HL_Skills_INT`, `HL_Skills_SMT`, `HL_Skills_THF`, `HL_Skills_ALC`, `HL_Skills_Misc` (pola okna 0x198..0x1f8);
  księga zaklęć (0x100872c0): `HL_Adanos`, `HL_Beliar`, `HL_Innos`. Dokument (`gCHUDViewDocument2::SetStack`) czyta
  z przedmiotu `gCBook_PS`, `gCLetter_PS`, `gCRecipe_PS` lub `gCMap_PS`: `Header`, `LeftText`, `RightText`, `Bitmap`,
  przy mapie `WorldTopLeft` / `WorldBottomRight`.
- Zbroje `Items_Story/ArmorItems_Story_It_Armor_*.tple` to tylko zaślepki fabuły (kategoria 0, `GoldValue` 0, wszystko puste). Prawdziwe zbroje to szablony części ciała `NPC/__Master_Humans/HumanBodyParts_Body_Body_<nazwa>.tple` (także `…_Fat_Body_*`, `…_Slave_Body_*`): `gCItem_PS` z kategorią 2, ceną (`Leather` 1000, `RebBandit` 5000, `Paladin` 150000), obrazkiem `IT_Armor_*.tga` (po nim łączą się z przedmiotem `It_Armor_*`), ochroną w `ModAttrib1..3` (`PROT_BLADE`/`PROT_IMPACT`/`PROT_MISSILE`, np. skórzana 10/10/5, lekka rebelianta 20/20/10, paladyn 100/100/100), ciałem `G3_Hero_Body_*.fxa` (napis w szablonie) i `MaterialSwitch` (odmiana tekstury tego samego ciała), `Robe` dla szat.

## Wzory ze skryptów (`Script_Game.dll`, odczytane narzędziem `tools/dis.py`)

Funkcje skryptów są rejestrowane po nazwie (`push` grupy, `push` nazwy, `push` funkcji) – `dis.py --find <nazwa>` podaje adres. Flaga ustawień silnika (bajt `eSSetupEngine+0x1EA`) przełącza dwa zestawy wzorów (zwykły i drugi, „alternatywny”).

- `GetProtection` (ochrona celu przed rodzajem obrażeń, w procentach): dla bohatera ochrona z zapisu pamięci gracza (np. `GetProtectionImpact`) × 0,4 (drugi zestaw: / 5), u postaci bez pamięci gracza wartość z ich atrybutów × 1,5; najwyżej 80. Potem zbroja w gnieździe 0x11: szata (`Robe`) i aktywna umiejętność `Perk_LightArmor` – ochrona ×2; zwykła zbroja i `Perk_HeavyArmor` – ochrona + 1/4. Wynik najwyżej 90.
- `AssessHit` (trafienie): gdy bije bohater – obrażenia broni (`DamageAmount`) × `DamageHitMultiplier` szablonu ciosu, ×2 przy trafieniu w kość z `_Head` (pociski), magia: ×2 do 100 i × inteligencja/100 przy zużytej manie; dalej `GetQualityBonus` + `GetPlayerSkillDamageBonus` + połowa siły (z bronią dystansową połowa zręczności). Gdy bije postać: jej siła (`GetStrength`); w drugim zestawie, od poziomu 2: pięść siła/2, broń siła×0,75 (+ poziom/7 u gatunku 5), inaczej siła×0,9 + poziom/9; człowiek przeciw stworowi: /2 w drużynie, inaczej /5. Następnie ochrona celu (`GetProtection`): obrażenia − obrażenia×ochrona/100 (drugi zestaw: − ochrona; gdy nic nie zostaje, a cios był słaby lub mocny – 1–2 % obrażeń). Według ruchu atakującego (`gEAction`): szybkie ciosy (`QuickAttack`, `R`, `L`) ½, `PowerAttack` i `SprintAttack` ×2 przy spełnionym warunku, `HackAttack` ×2. Ujemne obrażenia → 0.
- Doświadczenie (`GiveXP`): 10 × `Level` zabitego, najmniej 50 (stworzenia: 25); drugi zestaw: stworzenia 10, gatunki 0x21/0x22 – 20. Potem × ustawienie doświadczenia (`eSSetupEngine+0x1F0`) / 500, zaokrąglone, × 5. Komunikat `GO_XP` + " + " + liczba (`PrintGameMessage`); awans: `GO_LevelUp`, efekt `eff_event_levelup_01`, +10 punktów nauki (+1 z `Perk_Learn`).
- Parada (`CanParade`, `OnHit`): broniący się może sparować, gdy ma atakującego w polu widzenia (`IsInFOV`), nie zajmuje go inna czynność (akcja 14) i cios nie jest z rodzajów nie do sparowania (akcje 9, 10, 11, 15 – przy włączonym ustawieniu `eSSetupEngine+0x1EB`); sparowany cios: efekt `eff_col_wh_01_me_me` (metal o metal), przy mocnym ciosie broniący się zatacza się (`ZS_ParadeStumble`; tarcza z `Perk_Shield_2` chroni przed tym).
- Początek gry (`OnGameStartUp`): Larson dostaje plan dnia `Start`, enklawa `Ardea` – przynależność, `Raid` i `Revolution` włączone, potem `NotifyEnclave(Ardea, Ardea_Orkboss, 2)` (zdarzenie 2 przy włączonym `Raid` rusza członków enklawy), zadanie `Xardas_FindXardas`, potem `gCSession::SpawnEntity("Ardea_Spawn_Point", …)` (`Game.dll` 0x10173070: encja z szablonu o tej nazwie, ustawiona metodą wirtualną 0xd4 – położenie) i przestawienie jej na (−22708, −647, −43033). To daleko od Ardei (ok. 88000, 5160, −10500), więc nie jest to miejsce bohatera, tylko punkt z szablonu (do czego służy – nieodczytane). Bohater zaczyna tam, gdzie w plikach świata stoi jego encja `PC_Hero`: w `G3_World_01/SysDyn_{9A103CC2-4190-4DB3-9618-0419E5445AAD}.lrentdat`, (87985, 5146, −10197), kierunek 2,080 rad (odczytane narzędziem `tools/encja.py`). Ma ciało `G3_Hero_Body_Player.fxa`. Okno wskazówki `TUT_Fight` (tekst z `stringtable.ini`) otwiera skrypt przez `GUI2::OpenTutorial` (0x1007e5ae) raz, przy włączonej fladze samouczka 0x100000 (`PSPlayerMemory::IsTutorialEnabled`/`EnableTutorial`); pozostałe: `TUT_Spell`, `TUT_Bow`, `TUT_AfterFriends`, `TUT_AfterLester`. `Game.dll` otwiera `TUT_Start` na początku nowej gry (0x1017413a) i `TUT_AfterFight` po zadaniu `Ardea_Revolution` (0x10158624). Lista kluczy `TUT_` w `Game.dll`: `Start`, `AfterFight`, `Charscreen`, `Dialog`, `Inventory`, `Loot`, `Maps`, `MissionLog`, `Slideshow`, `Spellbook`, `Trade`, `Synth_Alchemy/Cooking/Smithing`, `Transform_Bless/Fry/Poison/Sharpen`.
- Postacie (`GetLevel`, `GetLevelMax`, `GetCurrentLevel`, `GetHitPointsMax`, `GetStrength`, `GetProtection*`): z szablonu `Level` i `LevelMax` (poziom trudności: trudny +10, łatwy −10, normalny bez zmian, najmniej 1). Bieżący poziom = `Level` + poziom bohatera, najwyżej `LevelMax`. Życie = max(100, 20 × `LevelMax`). Siła = 10 + 1,5 × bieżący poziom – to też obrażenia ciosu postaci (broń w ręku się nie liczy). Ochrona przed każdym rodzajem ciosów = 1,5 × `LevelMax`, najwyżej 80%.

## Ustawienia gry (`Gothic 3/Ini`)

Silnik czyta przy starcie pliki z folderu `Ini` gry gracza (nic z nich nie trafia do repozytorium):

- `ge3.ini` (tekst INI, komentarze po `;`): `[Engine.Setup]` `Version` (1.75 – Community Patch), `Entity.ROI` (zasięg w cm, w którym gra przetwarza postacie i obiekty ruchome; domyślnie 4000), `Camera.FOV`, `AnimationBlending.DefaultFadeTime`; `[Game]` `AIMode` (rozszerzone A.I. Community Patcha), `ExtendedContent`, `MinHitDuration` (0–15), `XPModifier`, `QuickLoot`; `[Camera]` `fRelax*`, `fMaxDistToPlayer`; `[Option.Sliders]` odległości rysowania (bliskie obiekty 6000/8000/10000, uproszczone dalekie 25000/50000/100000, roślinność 4000–7500); `[Language]` `Text`, `Audio`. U nas: `Entity.ROI` wyznacza zasięg, w którym postacie się ruszają i walczą; reszta trafia do logu.
- `imagequality.ini`: `[Mounts]` – grupy obrazów i ich foldery (`Level=data/Materials/Images/G3_Level`, `Items`, `Animation`, `Speedtree`, `Sky`, `MasterHuman` ...); `[LOD-Quality.Low|Medium|High]` – stopień każdej grupy (`Low`, `Normal`, `High`); `[<grupa>.<stopień>]` – `MipMapCount` (ile największych poziomów mip pominąć), `Min` (poziom mip szerszy lub wyższy niż `Min` jest pomijany, o ile numer poziomu < `MipMapCount` – `eCImageCache::IsMipmapStageAllowed`, Engine.dll 0x101f1f80; ini nie ma wpisów per plik), `NoMip`. U nas: opcja „Jakość tekstur” (niska/średnia/wysoka) wybiera `LOD-Quality.*`; grupa obrazu – po folderze w ścieżce w `_compiledImage` albo po początku nazwy pliku, inaczej `RootDir`.

## Skrzynie (gCInteraction_PS, gCInventory_PS, gCLock_PS)

Skrzynia w plikach lokacji (`.lrentdat`) to encja z trzema zestawami właściwości:

- `gCInteraction_PS`: `UseType` (`gEUseType`; skrzynia = 106 = 0x6a, pulpit `Bookstand` = 64, regał `Bookshelf` = 63, stół alchemiczny 62, zbieranie z ziemi `PickGround` = 68, roślina-przedmiot `Plant` = 17, posąg boga `Shrine` = 107; kolejność nazw `gEUseType_*` w napisach `Game.dll` daje wartości od 0; rejestracja wyliczenia w `Game.dll` 0x1021dfc0),
  `ScriptUseFunc`, `AnchorPoint`, `Owner`;
- `gCInventory_PS`: `TreasureSet1`..`TreasureSet5` (`bCString`, nazwy zestawów łupów `TS_...`) oraz własne stosy
  (`eCTemplateEntityProxy` szablonu przedmiotu z `Amount`, w rekordach przy początku układu współrzędnych);
- `gCLock_PS`: `Status` (`gELockStatus`: 0 `Locked`, 1 `Unlocked`; `Game.dll` 0x100ce160 / 0x100ce100),
  `Difficulty` (int), `Key` (`eCTemplateEntityProxy`), `KeyAmount` (int).

- `gCNavOffset_PS` (Fix 571): `OffsetPose` (`bTValArray<bCMotion>`: `u8 1`, `u32 n`, n × (bCVector pozycja,
  bCQuaternion x y z w) – 33 B dla jednej) i `AniDirection` (`bTValArray<gEDirection>`: `u8 1`, `u32 n`, n × u32),
  `OffsetCircle` (bool). Pozycja i obrót użytkownika w układzie encji (macierz encji: wektory wierszowe). W szablonach
  skrzyń jedna poza. Port: bohater idzie na tę pozycję i obraca się według kwaternionu. Którą stroną obrotu silnik
  stosuje kwaternion, nie odczytano: port bierze ten wariant (obrót albo odwrotny), który patrzy na skrzynię.
  Funkcje `Game.dll`: `gCNavigationMap::DetectFinalTargetAsOffset`, `gCNavigation_PS::SetInteractObject`
  0x1010cf00.

Model skrzyni: `eCVisualAnimation_PS.ResourceFilePath` (`bCAnimationResourceString`) = `G3_Chest_Body_Chest.FXA`
(także `_Chest_02`, `_Chest_03`, `_ChestPod_01/02`) – aktor `.xact` jak ciało stwora (wieko otwiera ruch). Szablony:
`Objects/Interacts/Objects_Interacts_G3_Object_Interact_Animated_Chest_*.tple` (np. `_01`: `TS_Treasure_Small`,
zamek otwarty, `Difficulty` −1; `_02`: zamknięty, trudność 1). Mumie to ludzie: ciało `G3_Hero_Body_Mummy`, głowa
`G3_Head_Hero_AncientMummy_01`; kapłan nieumarłych `G3_Hero_Body_UndeadPriest`; zombie `G3_SlaveZombie_Body_01`
albo `G3_Hero_Body_SlaveZombie`. Szablony nieumarłych Gothy: `NPC/_Monster/SlaveZombie_Gotha_SlaveZombie_01/02`,
`Skeleton_Gotha_Skeleton_01/02`, `Demon_Gotha_Demon_01`.

Gotha na początku gry (próbki sektorów): `G3_Myrtana_01_Gotha_NPC_01` (włączony) – 23 orków przy bramie
(ok. x 34000–38700, z 39600–44200); `G3_Myrtana_01_Gotha_NPC_02` (wyłączony, flaga 0 w `.sec`) – 30 rebeliantów i
uwolnionych niewolników (Gotha po odbiciu). Nieumarli też są w `Gotha_NPC_01` (37: `Gotha_SlaveZombie_01/02`, `Gotha_Skeleton_01/02`; `encja.py`): ciało na
szkielecie człowieka (`G3_Hero_Body_SlaveZombie.fxa`, `G3_Hero_Body_Skeleton.fxa`) za blokiem
`eCVisualAnimation_PS`, bez gniazd osoby (`G3_Hero_Skeleton.fxa`) i bez głowy, ruchy `Hero_*` (np.
`Hero_Sneak_1H_…`), broń z `TS_Weaponry_Zombie_Club` / `TS_Weaponry_Skeleton_Sword/Shield`. Demon `Gotha_Demon_01` jest w SysDyn.
`Gotha_Patrol_Down` i `Gotha_Hang` (też SysDyn) to punkty bez `gCNPC_PS`, nie zwłoki (Fix 1739).

Zestaw łupów (`gCTreasureSet_PS`): `TreasureDistribution` (`gETreasureDistribution`: Plunder, Unique, Trophy,
Weaponry, Trade_Generate, Trade_Refresh, Mining, Pickpocket, Trade_NotRandom), `MinTransferStacks`,
`MaxTransferStacks`.

Reguła otwarcia zamka (`Script_Game.dll` 0x1006d000):

1. brak zamka albo `Status` = 1 – otwarta;
2. jest `Key` i bohater ma go co najmniej `max(1, KeyAmount)` sztuk – otwarta;
3. jest `Key`, bohater go nie ma, a `Difficulty` ≤ 0 albo > 3 – komunikat „brak klucza” (`NeedKey`);
4. `Difficulty` > 3 – nie do otwarcia wytrychem (`Impossible`);
5. brak `It_Key_Lockpick` – `NeedLockpick` (albo `NeedKeyOrLockpick`, gdy zamek ma klucz);
6. bez umiejętności `Perk_LockPick_1` – `HUD_MissingSkill` z nazwą `FO_It_Perk_LockPick_1` (`NotEnoughLP`);
7. `Difficulty` 2 wymaga `Perk_LockPick_2`, 3 – `Perk_LockPick_3` (`TooHard`);
8. potem gra uruchamia otwieranie wytrychem; gdy się nie uda, wytrych pęka (`PickBroke`, 0x10070588).


## Skrypty gry w interpreterze x86 (Fix 359–361)

`Script_Game.dll` (PE32, baza 0x10000000, sekcje `.text` `.rdata` `.data` `.rsrc` `.reloc`) jest czytany w czasie
działania z folderu gry i wykonywany przez nasz interpreter (`src/x86`). Do repozytorium trafia tylko interpreter
i nasze wersje funkcji silnika (`src/gamedll.cpp`).

- **Importy**: 938 (Script.dll 691, SharedBase.dll 101, KERNEL32 61, Engine.dll 57, Game.dll 28). Każda funkcja
  dostaje własny adres-pułapkę (0xFFE00000 + 16·n). Skok tam wywołuje naszą funkcję, potem zdejmujemy adres powrotu
  i, przy `__thiscall`/`__stdcall`, argumenty. Zmienne (`None`, `world`, `music`, `gui2`, `g_fPosInfinity`,
  `g_iDefaultMessagePriority` i zmienne statyczne z nazwą dekorowaną `…@@2…`) dostają własną, wyzerowaną pamięć.
- **Rozmiar argumentów z nazwy MSVC**: `?nazwa@klasa@@` + dostęp (`Q` publiczna, `S` statyczna, `Y` globalna …)
  + kwalifikator `this` + konwencja (`A` cdecl – czyści wołający; `E` thiscall, `G` stdcall – czyści wołany) + typ
  zwracany + argumenty (`@`/`Z` na końcu, `X` = brak). 4 bajty: typy proste, wskaźniki, referencje, wyliczenia
  `W4`. 8 bajtów: `N` double, `_J`/`_K`. Cyfry to odwołania do wcześniejszych typów argumentów, a w nazwach do
  wcześniejszych nazw. Klasa zwracana przez wartość: ukryty wskaźnik jako pierwszy argument, wraca w `eax`.
- **Klasy przez wartość**: `Entity` 0xa8, `Template` 0x14, `bCString`/`bCUnicodeString` 4, `bCVector` 12,
  `bCVector2` 8, `bCQuaternion` 16, `bCMatrix` 64. `bCPropertyID` ma 20 bajtów (potwierdzone rozmiarami `WorkingPoints` w raporcie gry); rozmiar `bCGuid` (20) jest zgadnięty.
- **Funkcje skryptów**: rejestrowane w konstruktorach statycznych: `push ".\Script\Plik.cpp"`, `push "Nazwa"`,
  `push funkcja`, `call rejestrator` (osobny rejestrator dla Function, State, AiCommand, Callback …). Jedyny eksport
  to `_ScriptInit@0`, który zwraca tablicę zarejestrowanych skryptów. Funkcja rodzaju Function: `__stdcall`,
  `(gCScriptProcessingUnit*, Entity* self, Entity* other, int)`, `ret 0x10`. Gdy self/other = 0, skrypt pyta
  `GetSelfEntity`/`GetOtherEntity`.
- **Entity**: obiekt wartościowy z Script.dll, złożony z nakładek na zestawy właściwości (`PSNpc` pod +0x34 itd.).
  U nas pola zestawów, które encja ma, trzymają uchwyt (Fix 558, niżej): 0 = None, 0xE0000000|(npc+1) = postać,
  0xE0FFFFFF = bohater, 0xD0000000|(npc+1) = punkt straży postaci.
- **Pamięć gościa**: strony po 64 KiB, stos 1 MiB pod 0x7F000000, TIB (`fs:`) pod 0x7F000000 (łańcuch SEH pusty),
  sterta od 0x20000000.

### Zestawy właściwości w `Entity` (Fix 558)

`Entity::AttachTo` (Script.dll 0x10013e80) zeruje 0xa8 bajtów i dla każdego zestawu właściwości encji wpisuje jego
wskaźnik pod przesunięcie według `GetPropertySetType` (wyliczenie `eEPropertySetType`, numery z funkcji
`*_PS::GetPropertySetType` w `Game.dll` / `Engine.dll`). Skrypty sprawdzają, czy pole jest różne od 0, np. czy encja
jest pociskiem (+0x70), miastem (+0x84) albo przedmiotem (+0x28).

| Przes. | Typ | Zestaw | | Przes. | Typ | Zestaw |
|---|---|---|---|---|---|---|
| +0 | – | `eCEntity*` | | +0x54 | 68 | Dialog |
| +4 | 45 | ScriptRoutine | | +0x58 | 77 | Party |
| +8 | 100 | VisualAnimation | | +0x5c | 78 | Anchor |
| +0xc | 14 | ? | | +0x60 | 79 | Letter |
| +0x10 | 32 | Clock | | +0x64 | 80 | Book |
| +0x14 | 70 | Door | | +0x68 | 81 | Map |
| +0x18 | 59 | Focus | | +0x6c | 109 | Recipe |
| +0x1c | 49 | Interaction | | +0x70 | 83 | Projectile |
| +0x20 | 55 | InfoManager | | +0x74 | 53 | QuestManager |
| +0x24 | 31 | Inventory | | +0x78 | 85 | Strip |
| +0x28 | 48 | Item | | +0x7c | 87 | Particle |
| +0x2c | 69 | Lock | | +0x80 | 24 | CameraAI |
| +0x30 | 5 | Navigation | | +0x84 | 62 | Enclave (z `FUN_1000f620`) |
| +0x34 | 30 | NPC | | +0x88 | 63 | Arena |
| +0x38 | 60 | PlayerMemory | | +0x8c | 94 | AIZone |
| +0x3c | 13 | RigidBody | | +0x90 | 96 | Effect |
| +0x40 | 22 | CharacterControl | | +0x94 | 101 | Magic |
| +0x44 | 21 | ? | | +0x98 | 102 | Skill |
| +0x48 | 51 | Damage | | +0x9c | 103 | Mover |
| +0x4c | 52 | DamageReceiver | | +0xa0 | 39 | EventFilter |
| +0x50 | 50 | TouchDamage | | +0xa4 | 108 | ? |

Port wypełnia teraz tylko zestawy, które dany rodzaj encji ma (uchwyt pod przesunięciem, reszta 0):

- postać i bohater: +4, +8, +0xc, +0x18, +0x1c, +0x24, +0x30, +0x34, +0x38, +0x3c, +0x40, +0x44, +0x48, +0x4c, +0x54,
  +0x58, +0xa0, +0xa4 (czy postać gry ma 14, 21, Damage, EventFilter i 108 – zgadnięte, zostawione jak dotąd);
- broń w ręku (uchwyt 0xB0000000|(npc+1), bohatera 0xB0FFFFFF): Interaction, Item, Damage;
- podnoszony przedmiot (0xA0000001): Interaction, Item;
- pokój z właścicielem (0x90000000|(nr+1)): AIZone;
- świat, miasta, punkty postaci: wszystkie (jak dotąd).

Wcześniej każda postać miała wszystkie pola, więc np. `FUN_1000f620` (porównanie stronnictw) brał ją za miasto.

### Pokoje z właścicielem: `gCAIZone_PS` (Fix 559)

Strefy nawigacji (`gCNavZone_PS` w `*_navzone*.lrentdat`) mają czasem `gCAIZone_PS` (`Game.dll` 0x1012c070):
`Type` (`gEZoneType`), `SecurityLevel` (`gESecurityLevel`: 0 None, 1 Public, 2 Enclave, 3 Political) i `Owner`
(`eCEntityProxy`, 23 bajty: 1, ?, 1, GUID 16 bajtów). `Entity::GetIndoorOwnerZone` (Script.dll 0x10019510) zwraca
strefę w miejscu encji z `SecurityLevel` > 0, `Type` 1 (wnętrze) i istniejącym właścicielem. Port czyta te trzy
właściwości w `loadNavigation`; właściciela szuka po GUID-zie wśród postaci miasta (`*_npc_*.lrentdat`), potem w
innych encjach miasta i w `sysdyn`. Log: `owned rooms of <miasto> (gCAIZone_PS, GetIndoorOwnerZone): N, owners named M
(people K), SecurityLevel …; e.g. …`. Od Fix 1780 strefę poznaje się po właściwościach `gCNavZone_PS` (`LinkInnerArea`
…), nie po nazwie encji: w plikach 422 nazywają się `Nav_NavZone 1 Edge`, a 1943 `Nav_Zone`, kilkadziesiąt ma własne
nazwy. Wysokość i wybór przy nakładaniu: `GetZone` (`docs/walka.md`).

### Trzeci zestaw: przestępstwa, kradzież, walka (Fix 560)

- `PSNpc`: `Immortal`, `LastFightAgainstPlayer` (port: zawsze None – zgadnięte), `HasStatusEffects` (port nie ma
  zatrucia itd.: false), `CombatState` (1, gdy walczy z bohaterem – zgadnięte), setter `LastPlayerCrime`.
- `PSPlayerMemory`: `Get/SetPoliticalPlayerCrime`. `Entity::GetCurrentDifficulty` (ustawienie portu).
- `PSRoutine` `Action` (port nie zna `FinishingAttack` 15: 0 – zgadnięte), `SetTask` wykonywane podczas kradzieży.
- `PSDamage` `DamageType`, `PSInteraction` `GetOwner`/`GetUseType`/`GetSpell` (broń w ręku, przedmiot; czary: brak),
  `PSItem` `IsDropped`/`GetQuality` (0)/`GetSpell`, `PSInventory` `HasItems`/`IsSkillActive` (bohater),
  `PSLock::GetKey`.
- `PSEnclave` `KnownPlayerCrime`, `Get/SetCrimeCount`, `SetSuspectComment` (zapis).
- `Entity`: `IsInFOV` (Engine.dll `eCEntity::IsInFOV`: azymut i elewacja do środka pudła drugiej encji ≤ 90°,
  `DAT_10488874`), `IsFreeLOS` (promień od środków pudeł podniesionych o ¼ wysokości pudła przy pudłach niższych niż
  350 cm, `DAT_10488b78`, `DAT_104887f8` = 0,25; u nas postać ma 180 cm, więc 135 cm nad stopami – zgadnięte; tylko
  statyczny świat zatrzymuje promień), `GetZone` (tylko pokoje z właścicielem – reszta stref jako brak),
  `GetIndoorOwnerZone` (pokój bez znanego właściciela pomijany), `GetAIZoneType`/`SecurityLevel`/`Owner` (postać po
  nazwie, inaczej miasto).
- `eCApplication::GetEngineSetup`: wyzerowana struktura (bajt 0x1ea czyta `AddEnclaveTheftCount`).
- `ScriptDll::missingInCall`: brakujące funkcje silnika wołane w ostatnim wywołaniu. Wynik skryptu jest wtedy
  odrzucany i zostaje nasz.
- `x86check --trace NAZWA[:SELF[:OTHER[:PARAM]]]`, NAZWA albo `0xADRES` (funkcje pomocnicze bez nazwy), SELF/OTHER:
  `npc`, `npc2`, `hero`, `item`, `weapon`, `heroweapon`, `none`.

### Czwarty zestaw (Fix 563)

`PSRoutine` `AniState` (port: zawsze 2 Stand – nie ma skradania; zgadnięte dla siedzących itd.), `PSNpc`
`AttackReason` (getter z tego, co ustawiły skrypty; setter zapamiętuje), `Discovered`, `GetCurrentAttacker` z mapy
`ScriptDll::attackers` (ofiara → zabójca na czas wywołania), `PSFocus::GetFocusEntity` (postać w fokusie bohatera),
`PSInventory` `GetItemFromSlot`, `FindStackIndex`, `GetUseType(stos)`, `GetTemplateItem` – rzeczy bohatera według
`gESlot` (1 RightHand: broń ciosu, 2 LeftHand: tarcza, 17 Body: zbroja; indeks stosu = numer slotu; uchwyt
0xB2000000|slot); `eSSetupEngine` bajt 0x1ea = zrównoważenie alternatywne (`AssessHit` odejmuje wtedy ochronę
liczbowo, jak `rules::afterProtection`).

### Drugi zestaw funkcji silnika (Fix 487)

Według rankingu `scriptdll: coverage` dowiązane: `PSNpc::GetEnclave` (miasto postaci), `Entity::GetNPCs` (żywe
postacie w promieniu 40 m od bohatera, najbliższe pierwsze – promień zgadnięty), `SortEntityListByDistanceTo`,
`PSParty` `PartyMemberType` (`gEPartyMemberType`: 0 None, 1 Party, 2 Mob, 3 Slave, 4 Controlled, 5 Summoned – kolejność
nazw w `Game.dll`) i `GetMembers`, `GetCurrentTarget`/`GetCurrentAttacker` (bohater, gdy postać z nim walczy;
walki postaci między sobą skrypty widzą jako brak celu – zgadnięte), `PropertyLevel`, `PSPlayerMemory`
`Get/SetHitPoints`, `…StaminaPoints`, `…ManaPoints` (bohater: jego punkty; postać: jej życie), `PSRoutine`
`GetCurrentTask`, `SetState`/`SetTask`/`ContinueRoutine`/`AIMode`/`AmbientAction` (tylko zapis w `did`: nasz plan dnia
robi to sam), `PSNavigation::GetCurrentDestinationPoint` (punkt pracy – zgadnięte dla innych punktów),
`eCLocString`, `bCUnicodeString` (wskaźnik na tekst UTF-16, jak `bCString`), `GUI2::PrintGameMessage`, settery
`AttitudeToPlayer2`, `AttackReason`, `LastPlayerAR`, `CombatState`, `SetCurrentTarget`, `Kill`, `SetCollisionGroup`,
`SetAlignmentTarget`, `SetLookAtTarget` (postać się odwraca), `GetFocusName`, `eCApplication::IsInitialised`/`GetInstance`.

- **Tablice silnika** (`bTValArray`, `bTObjArray`): `{dane, liczba, pojemność}` (liczba pod +4 – odczytane z
  `0x1000cc90`, zmiany rozmiaru tablicy `Entity` po 0xa8 bajtów). Brakująca funkcja zwracająca tablicę przez wartość
  oddaje teraz pustą (12 bajtów zer). Wcześniej zerowane były 4 bajty, a liczba zostawała losowa (`ZS_Woodwork_Repair`
  niszczył 50 tys. `Entity` po `Entity::GetEntities`).
- **Obiekt aplikacji**: `ContinueRoutine` woła wirtualną funkcję 155 (`+0x26c`) z `eCApplication::GetInstance`. W
  vtable `eCApplication` z `Engine.dll` to zaślepka zwracająca false (ten sam adres co pozycja 156). U nas każda
  pozycja wskazuje na `xor eax,eax; ret` – dobre dla funkcji bez argumentów, dla reszty zgadnięte.
- **Pokrycie** (`x86check`, sztuczne postacie): dowiązane importy 103 → 150, brakujące funkcje silnika 327 → 288,
  do końca 864 → 865 z 874. Zostało 9 zatrzymań: 6× pamięć przy 0 (pierwsze `MagicAreaDamageTick` po `GetSpell`),
  3× skok w obszar importów (pierwsze `BS_BookOfFlood`, to kod CRT przy `GetProcAddress`, błędnie przypisany do
  skryptu). Zatrzymanie podaje teraz funkcje silnika wołane najczęściej przed nim.
- **Pierwsza funkcja gry wykonywana z DLL w grze**: `IsGateGuard` (`0x10010e20`) decyduje w `guardsUpdate`, czy
  strażnik pilnuje bramy. Test na telefonie: 16 z 16 zgodnych z naszą wersją. Nasza wersja (status straży różny od
  None) zostaje, gdy DLL nie ma albo skrypt się zatrzyma. Ślad: `scriptdll: IsGateGuard <postać> = N
  (Script_Game.dll, used; ours M, guard status S)`, przy różnicy `DIFFERENT`.

### Rodzaje skryptów i ich wywołanie (Fix 366–368)

Rodzaj skryptu wynika z rejestratora, z którym skrypt się zgłasza (wzorce: `IsGateGuard`, `ZS_Arena`, `_AI_Action`,
`OnArena`, `Rtn_Dead`). W tej wersji: 387 Function, 384 State, 55 AiCommand, 45 Callback, 3 Routine.

| rodzaj | argumenty (`__stdcall`) | `ret` |
|---|---|---|
| Function | `(gCScriptProcessingUnit*, Entity* self, Entity* other, int)` | 0x10 |
| State (`ZS_*`, `BS_*`), AiCommand (`_AI_*`) | `(stos stanów*, gCScriptProcessingUnit*)`; stos = `{wpisy*, liczba}`, wpis 0x18 bajtów, ostatni to bieżący stan | 8 |
| Callback (`On*`), Routine (`Rtn_*`) | `(gCScriptProcessingUnit*)` | 4 |

### OnEnclaveSectorRefresh (`OnTick.cpp`, wołany z `OnTick` bohatera)

Kolejno dla miast (`PSEnclave::GetEnclave(nazwa)`):
- **Nrd_BigMine**: `Status == 2` (Flee), niezmienione (`Switched`), bohater dalej niż 200 m. Wtedy Jorn, Lisk, Mort,
  Thorald, gdy ich przywódcą drużyny jest bohater: plan dnia `BigMine_Success`, przywódca None, `MobEnabled`.
- **Ardea**: `PoliticalAlignment == 3` (Reb) albo (`== 1` Orc i `Status == 2`), niezmienione, bohater dalej niż
  420 m (`0x101076c0` = 42000). Wtedy:
  - Diego: plan dnia `Braga`;
  - Gorn: `GothaPrison`; jeśli `Gorn_ShowReddock` trwa, zadanie jest zamykane (`CloseQuest`); Gorn opuszcza drużynę
    (`SetPartyLeader(None)`, `FullStop`);
  - Milten: `Monastery`, dostaje `It_FiremageCup`;
  - Lester: `AlShedim`, a przy wykonanym `PC_Hero_AlShedim_TempleKey_02` dostaje `It_AlShedim_TempleKey_02`;
  - każdy jest przenoszony (`Entity::MoveTo`) na swój punkt pracy, 15 cm do przodu i 15 cm w górę;
  - na końcu `Switched = true`.
- **Faring, Geldern, KapDun, Montera, Silden, Trelis, AlShedim** (i dalej Bakaresh …): `Status == 2`, bohater dalej
  niż 200 m. Wtedy `PoliticalAlignment` zostaje zmienione, sektor `G3_…_<Miasto>_NPC_01` wyłączony, a `…_NPC_02`
  włączony. W Monterze Otis, Mason i Daryl dostają plan dnia `Montera_Free`. Nemora, Okara, Reddock, Vangard: jeden
  sektor `_NPC_01`.

U nas: `Status` = 2, gdy miasto jest uwolnione (`G3A_Freed_<miasto>`); `PoliticalAlignment` = 1, dopóki skrypt go nie
zmieni; `Switched` nie jest zapisywane, więc po wczytaniu skrypt działa ponownie, gdy bohater się oddali. `MoveTo`
wykonujemy tylko poza wzrokiem bohatera (ponad 100 m od miejsca, z którego postać znika, i od tego, w którym się
pojawia). Inaczej postać idzie tam swoim planem dnia.

## Efekty (`Library/g3.efm`, szablony VFX z `eCParticle_PS`) – Fix 494

Czytnik: `src/g3/effects.h/.cpp`.

**g3.efm** (nagłówek `GENOMFLE` jak w innych plikach z tablicą napisów na końcu):

- `u16` wersja (2), `u32` liczba efektów;
- efekt: `u16` nazwa (indeks w tablicy napisów), `u16` 1, `u32` liczba poleceń;
- polecenie: bajty `01 00 01 01 00 01`, `u16` klasa (napis), bajty `01 00 00 53 00 53 00`, `u32` rozmiar, potem blok
  właściwości (`u16` 0x1E, `u32` liczba, wpisy `u16` nazwa, `u16` typ, `u16` 0x1E, `u32` rozmiar, dane) i dane klasy;
- klasy:
  - `gCEffectCommandPlaySound`: Volume, MinDistance, MaxDistance, TimeOffset; dane `u16` wersja, `u32` n, n ×
    (`u16` plik, `f32` waga). Wybór pliku jest ważony; dźwięk jest odtwarzany przestrzennie.
  - `gCEffectCommandPlayVoice`: Sample, Volume, MinDistance, MaxDistance, TimeOffset. `(voice)` w Sample zastępuje
    głos encji wywołującej efekt.
  - `gCEffectCommandMusicTrigger`: Location, Situation, DayTime, Variation, Transition, TransitionMode, Exit,
    Entrance, ConnectIn, ConnectOut, IsStopTrigger, WaitForBegin i TimeOffset; parametry trafiają do
    `gCMusicSequencer::Trigger`.
  - `gCEffectCommandSpawnEntity`: TemplateEntity (`eCTemplateEntityProxy`: `u16` 1, `u8` 1, 16 bajtów GUID
    szablonu, 4 bajty zera), BoneName, CoordinateSystem, AutoKill, Offset (`bCRange3`) i TimeOffset; dane `01 00`.
    Port odczytuje i loguje te pola oraz testuje parser. Położenie i śledzenie emitera po BoneName nie są wykonywane,
    dopóki enum `gEEffectLink` i transform z `Engine.dll` nie zostaną potwierdzone; nie wymyśla się tu układu ani
    trajektorii.
    Emitery są uruchamiane po ich przesunięciu czasu.
  Pozostałe polecenia, m.in. CreateDecal, Earthquake, KillEntity, ModifyEntity i TriggerEntity, nie są odtwarzane.
- `gCEffectCommandSequence::Read` (Game.dll 0x10051a80) sortuje polecenia po `TimeOffset`; port odkłada dźwięk,
  głos i wyzwalacz muzyki do wskazanego czasu, a cząsteczki obsługują to samo przesunięcie.
- `Script_Game.dll.c` potwierdza wywołania nazw efektów przez skrypty, m.in. `eff_magic_firespell_target_01`,
  `eff_magic_icespell_target_01..03` i `eff_magic_icespell_burst_01..03`. Nie określa to działania poleceń
  `SpawnEntity`; przesłany `Script.dll.c` potwierdza jedynie dostęp do `PSParticle::CoordinateSystem`. Do potwierdzenia
  BoneName, CoordinateSystem i śledzenia emitera potrzebny jest kod `Engine.dll` oraz odpowiadające szablony VFX.

**eCParticle_PS** (w `.tple` szablonu VFX): blok właściwości z nazwami jak w emiterach Unreal Engine (MaxNumParticles,
ParticlesPerSecond, AutomaticSpawning, LifetimeRange, StartLocationShape, StartBoxLocation, StartSphereRadius,
StartLocationOffset, StartVelocity, VelocityLossRange, Acceleration, MaxAbsoluteVelocity, UseVelocityScale,
FacingDirection, ProjectionNormal, UniformSize, StartSize, UseSizeScale, Spinning, StartSpin, SpinsPerSecond,
ImageOrMaterialFileName, DrawStyle, NumU, NumV, SubdivisionStart, SubdivisionEnd, UseRandomSubdivision, FadeIn/FadeOut,
UseColorScale, DepthTest, UseCollision, UseMaxCollisions, MaxCollisions, DampingFactor). Za blokiem: `u16` 2, potem
5 krzywych, każda: `u32` 1, `u32` bajty, `u32` liczba kluczy, klucze (czas 0..1 i wartości). Wymiary 1, 3, 3, 4, 3:
podział tekstury, obrót, prędkość, kolor (r g b a), rozmiar. Znaczenie właściwości odczytane z `Engine.dll`
(Fix 500–501): `docs/walka.md`, „Efekty wszędzie, część 2” (przesunięcia pól, adresy funkcji, wzory). Czytane też:
FaceInFactor/FaceOutFactor (`bCFloatAlphaColor`, ostatnie 16 bajtów: r g b a), UseSubdivisionScale, …ScaleRepeats,
MinSquaredVelocity, SpinDirection, AutoKill.

**g3.ams** (`Library`, Fix 504): `GENOMFLE`, `u16` 2, `u16` 1, `u32` liczba dźwięków, rekordy `gCAmbientSound` w tej
samej obwolucie co polecenia `g3.efm` (`01 00 01 01 00 01`, `u16` klasa, `01 00 00 53 00 53 00`, `u32` rozmiar, blok
właściwości: Climate/Environment/DayTime – `bTPropertyContainer<enum>` 6 bajtów, Sample `bCString`, Volume,
MinDistance, MaxDistance `float`, Weight `int`, Duration `long`; na końcu `u16` 1), potem `u16` 1, `u32` 24 i 24
rekordy `gCAmbientEnvironment` (MinNumSounds, MaxNumSounds `int`, MinSpawnDelay, MaxSpawnDelay, SpawnProbability
`float`) w kolejności klimat × 6 + środowisko. Drzewa: `eCSpeedTree_PS` `AmbientEnvironment` (`bTPropertyContainer`).

**gCEffect_PS** (encje świata): `Effect` (napis, nazwa w `g3.efm`), `Offset` (`bCVector`, ostatnie 12 bajtów).

**gCDamage_PS** (encje świata, Fix 1400): blok `DamageType` (`gEDamageType`, 6 B), `DamageAmount` (`long`),
`DamageManaMultiplier`, `DamageHitMultiplier` (`float`), `ManaUsed`. Odróżniany od `gCDamageReceiver_PS` (też ma
`DamageAmount`) obecnością `DamageHitMultiplier`. Na statycznych siatkach lawy pieca w Nordmarze (ogień 500 × 1,0 i
5 000 000 × 2,0); `gCTouchDamage_PS` przy nich nie ma.

## Pogoda (`Library/WeatherStates.g3ws`) – Fix 509

Czyta `Engine.dll` `eCWeatherAdmin::LoadWeatherStates` (0x1028c870). Napisy to indeksy u16 do tablicy na końcu
pliku GENOMFLE (część napisów ma po NUL śmieci – ucinamy).

```
"GENOMFLE" u16 1, u32 offset tablicy napisów
"GEWS" u16 wersja (2), u32 liczba stanów
  stan = obiekt właściwości eCWeatherStates:
    15 bajtów nagłówka (u16 1, u8 1, u16 klasa, u16 1, u16 0, u16 1, u8 0, u16 wersja, u16 wersja), u32 rozmiar reszty
    u16 0x1E, u32 liczba właściwości; każda: u16 nazwa, u16 typ, u16 0x1E, u32 rozmiar, wartość
      (cząsteczki deszczu i śniegu: ParticlesPerSecond, SpeedMinMax, Size, DirectionScale, ..., LoopSample, LoopVolume)
    eCWeatherStates::Read (0x102918a0): u16 wersja (7), u16 nazwa, skale (offset w obiekcie):
      LightDiffuseColor 0x50, LightSpecularColor 0x5c, LightIntensity 0x68, AmbientBackLightColor 0x80,
      AmbientGeneralColor 0x8c, AmbientIntensity 0x98, FogColor 0xa4, FogStart 0xb0, SkyColor 0xc8, HazeColor 0xd4,
      [w>1] FogEnd 0xbc, [w>2] ([w<5] skala pominięta) CloudThickness 0xe0, CloudColor 0xec,
      [w>=4] GlowIntensity 0xf8, [w>=6] ShadowDensity 0x74, [w>6] Temperature 0x104
u32 liczba środowisk; środowisko (eCWeatherEnvironment::Read 0x1028fdf0):
  u16 wersja (3), u16 nazwa, u8 1, u32 n, n × (u16 stan, f32 szansa, f32 min, f32 max czasu w dniach),
  u16 MusicLocation, u32 Climate (eEAmbientClimate)
```

Skala (`eCFloatScale::Read` 0x1015f850, `eCColorScale::Read` 0x1015f470): u32 wersja 1, u32 rozmiar, gdy rozmiar:
u32 liczba, rekordy (klucz, wartość) albo (klucz, r, g, b, a). `CalcValue`: pierwszy klucz ≥ t; równy – jego wartość;
większy – liniowo między nim a poprzednim; brak – ostatnia wartość; pusta skala – 1.

Klucz to pora doby 0–1 (0 = północ): `gCClock_PS::OnProcess` (Game.dll 0x100d6d40) ustawia
`eCWeatherAdmin::SetCurrentDayTime(rok×365 + dzień + sekundy/86400)`, a `eCWeatherStates::SetCurrentDayTime`
(0x102915c0) bierze część ułamkową.

Plik gry: 8 stanów (Sunny, Rainy, Foggy, Sunny/Snowy/Snowstorm(Nordmar), Sunny/Sandstormy(Varant)), 5 środowisk:
Myrtana (klimat 0: Sunny 0,75, Rainy 0,2, Foggy 0,05), Magic_HailStorm, Varant (2), Nordmar (1), Cave (3).

`eCWeatherEnvironment::Process` (0x1028f780): na początku stan o największej szansie, na jego najdłuższy czas. Gdy
przejście się skończy: każdy inny stan o szansie > 0 losuje r = rand/32767; przy r ≤ szansa wygrywa największe
r/szansa, czas przejścia losowy z [min, max]. Stan = bieżący × (1 − w) + następny × w, w = (czas − początek)/czas
przejścia.

`eCWeatherAdmin::Process` (0x1028d070): środowisko ze stref `eCWeatherZone_PS` świata (bez strefy – pierwsze);
światło kierunkowe: `Color` = LightDiffuse, `SpecularColor`, `ShadowDensity`; `eCHemisphere_PS`: AmbientGeneral,
`BackLight` (mieszanka z kątem słońca), `Intensity` = AmbientIntensity, `SunLight`; mgła: FogColor, FogStart, FogEnd
(przycięte do zasięgu widzenia); niebo: SkyColor, HazeColor, chmury. Słońce świeci od 0,25 do 0,9167 doby (6:00–22:00),
łuk (t − 0,25)/0,6667 × π − π/2, nachylenie 60°; księżyc od 22:00 do 6:00, ((t + 1 − 0,9167) mod 1)/0,3333, 50°.

**Mgła (Fix 1168).** Stan pogody w `eCWeatherAdmin` (+0x34, `eCWeatherState`): kolory i liczby mieszane wagami stanów
(`FUN_102905e0` mnoży, `FUN_10290510` dodaje): +0x00 LightDiffuse, +0x10 LightSpecular, +0x20 LightIntensity, +0x28
AmbientBackLight, +0x38 AmbientGeneral, +0x48 AmbientIntensity, **+0x4c FogColor, +0x5c FogStart, +0x60 FogEnd**, +0x64
SkyColor, +0x74 HazeColor, +0x88 CloudColor. Koniec `Process`: daleka płaszczyzna `F` = `FarClippingPlaneLowPoly`
(moduł +0x12c) przy świecie niskiej szczegółowości, inaczej `FarClippingPlane` (+0x108; flaga +0x117 = brak świata
niskiej szczegółowości, `Engine.dll` 0x10016017); gdy FogEnd > F: start = FogStart / FogEnd × F, koniec = F. Wynik idzie
jako `eSGfxFogData` (28 B: +0 włączona 1, +1 bajt admina +0x294 – mgła zasięgowa?, +4 kolor ARGB 8888 z FogColor,
+8 1, +0xc tryb, +0x10 start, +0x14 koniec) do `eCGfxFog` obu baz frustum kamery (+0xe8, +0xec → +0x138).
`eCDX9Device::SetFog` (0x100a26e0): przy trybie 3 (D3DFOG_LINEAR) ustawia start i koniec. Port: mgła liniowa od
głębokości widoku, kolor FogColor (`shader/common.glsl` `fogAt`), F = odległość widzenia portu. Kopuła nieba
(`eCShaderSkyDome::GetDeclarations` 0x1024d030) nie deklaruje mgły – port nie mgli nieba.

**Zanikanie roślin (Fix 1168).** `eCVegetation_PS::OnRender` (0x1027e8a0): gdy `ViewRange` różni się od zasięgu opcji
(`eCVegetationAdmin` +0x38), `FadeOutStart` (+0x1c) = zasięg × `FUN_1005a260(DAT_10488730, DAT_105ef9ac)` (rand()/RAND_MAX
między nimi; 0,65 i 0,75 według Fix 1056 – do ponownego odczytu z DLL), `ViewRange` (+0x18) = zasięg.
`NotifyPropertyValueChangedExitEx` (0x1027eda0) i `Read` (0x1027f130) dają siatce `AlphaDisolve` = (FadeOutStart,
ViewRange) (+0x48, +0x4c), `eCVegetation_Grid::Render` (0x1027c9a0) – shaderowi `AlphaDisolveStart` / `End` (+0xd8,
+0xdc). `eCShaderVegetation::OnNotifyPropertyValueChangedExitEx` (0x10249c70): d = End − Start, ext = d / (K / AlphaRef)
(K = `_DAT_10488480`, przyjęte 255), stała `XFX_VEGETATION_ALPHADISOLVEEND` = End + ext,
`XFX_VEGETATION_ALPHADISOLVESTARTDIFFERENCE` = 1 / (d + ext) (przy d ≤ ε stała `DAT_1042612c`). Wzór w `ge_vegetation.fx`
nieodczytany; port: alfa × saturate((END − odległość) / (d + ext)) przed testem alfy.

**Strefy pogody (`eCWeatherZone_PS`, Engine.dll; Fix 546).** Właściwości (offset w obiekcie): `Shape` 0x14
(`eEWeatherZoneShape`: 0 2D_Circle, 1 2D_Rect, 2 3D_Sphere, 3 3D_Box), `InnerRadius` 0x1c, `OuterRadius` 0x20,
`InnerExtends` 0x24, `OuterExtends` 0x30, `WeatherEnvironment` 0x3c, potem pary `…Overwrite` (`eEWeatherZoneOverwrite`:
0 None, 1 Overwrite, 2 Modulate, 3 Add) i wartość: `LightIntensity` 0x40/0x48, `LightDiffuseColor` 0x4c/0x54,
`LightSpecularColor` 0x64/0x6c, `AmbientBackLightColor` 0x7c/0x84, `AmbientGeneralColor` 0x94/0x9c,
`AmbientIntensity` 0xac/0xb4, `FogColor` 0xb8/0xc0, `FogStart` 0xd0/0xd8 (nazwa `FogStartrOverwrite`), `FogEnd`
0xdc/0xe4 (`FogEndrOverwrite`), `SkyColor` 0xe8/0xf0, `HazeColor` 0x100/0x108, `CloudColor` 0x118/0x120,
`CloudThickness` 0x130/0x138 (`CloudThicknessrOverwrite`), `MusicLocation` 0x13c.

- Rejestracja: `OnEnterProcessingRange` / `OnExitProcessingRange` → `eCWeatherAdmin::RegisterWeatherZone` 0x1028cf00
  / `UnregisterWeatherZone`; lista sortowana według objętości pudełka encji, najmniejsza pierwsza (0x1028cff0).
- `GetBlendFactor` 0x10296db0: koło 0x102967f0 (odległość w xz od środka encji) i kula 0x10296a80: 1 w `InnerRadius`,
  0 za `OuterRadius`, liniowo pomiędzy. Prostokąt 0x102968e0 (osie x, z) i skrzynka 0x10296b60 (x, y, z): punkt w
  przestrzeni encji (odwrócona macierz), wartości bezwzględne; poza `OuterExtends` 0, w `InnerExtends` 1, inaczej
  1 − √Σ((|p| − inner)/(outer − inner))² po osiach, gdzie obie różnice > epsilon.
- `eCWeatherAdmin::Process` 0x1028d070: dla każdej strefy, której pudełko zawiera punkt (gracz albo kamera), i
  czynnika > 0: czynnik przycięty do 1 − suma; `AddWeatherStateBlending` 0x102970b0 – stan środowiska strefy (gdy ma
  `WeatherEnvironment` ze stanami) albo stan bazowy, `DoOverwrites` 0x10296ed0, dodany × czynnik; środowisko strefy
  dostaje czynnik (`AddWeatherStateBlendFactor`). Suma ≥ 1 (stała 0x1042612c = 1,0) kończy; reszta 1 − suma idzie na
  środowisko domyślne. Klimat (`eEAmbientClimate`) – środowiska o największym czynniku (gdy strefa nie ma
  `MusicLocation`).
- Środowisko strefy (Fix 1181): `AddWeatherStateBlending` bierze je przez `eCWeatherAdmin::GetWeatherEnvironmentByName`
  – jeden obiekt na nazwę z listy administratora (+0x180), każdy przeliczany raz na klatkę (`eCWeatherEnvironment::Process`
  dla wszystkich). Strefa o środowisku `Myrtana` daje więc ten sam stan co reszta świata. Środowisko znalezione, ale bez
  bieżącego/następnego stanu (+0x18/+0x1c puste): nic nie dodaje, a czynnik i tak wchodzi do sumy. Reszta 1 − suma idzie
  na **pierwsze** środowisko listy (bez listy – środowisko domyślne admina +0x18c). Wygładzania w czasie nie ma: udział
  strefy zależy tylko od odległości (zanik = OuterRadius − InnerRadius, np. koła `Myrtana` wokół wiosek: 100 cm),
  w czasie zmienia się tylko przejście między stanami środowiska (czas losowany z [min, max]).

**Port (Fix 509, strefy Fix 546):** `g3::loadWeatherLibrary`, `g3::WeatherSequencer`, `g3::WeatherZone`,
`Viewer::updateWeather`/`lighting`. Środowisko bazowe według krainy (nordmar → Nordmar, varant → Varant, reszta
Myrtana), od Fix 1839 z nazwy najbliższego kawałka terenu; strefy z całego świata, czytane raz w tle
(`World::readWeatherZones`: pliki `.node` i `.lrentdat`, pamięć `cache-strefy.txt`), do tego czasu z wczytanych komórek
(`World::loadedWeatherZones`). Kolejność stref według objętości z promienia /
rozmiaru zewnętrznego (gra: pudełko encji). Stan bazowy strefy bez środowiska (`FUN_10290340` stanu administratora)
port bierze jako stan krainy – odczyt niepewny. Jeden sekwencer na środowisko (Fix 1181): strefa o środowisku krainy
bierze sekwencer krainy, zmiana krainy zachowuje sekwencer poprzedniej pod jej nazwą.
Słońce = LightDiffuse × LightIntensity × 0,4, otoczenie = AmbientGeneral × AmbientIntensity × 0,4 (0,4 – nasze:
shader portu nie ma HDR gry), niebo: SkyColor w zenicie, HazeColor przy horyzoncie (też mgła portu). Kształt łuku
słońca – portu. Nieużywane jeszcze: FogStart/End, chmury, Glow (specular od Fix 1159).

**Światło dnia (Fix 547–549, asembler `eCWeatherAdmin::Process`):** kąt słońca (księżyca) na łuku
g = łuk × π − π/2; zanik E = (π/2 − |g|)/(π/2 − 60°) w 0..1 (0x10488700 = 60) – pełne światło dalej niż 30° od
horyzontu. Światło kierunkowe (`eCDirectionalLight_PS`, 0x1028da3c): `Color` = LightDiffuse, `SpecularColor`,
`Intensity` = LightIntensity × E, `ShadowDensity` stanu. Półkula (`eCHemisphere_PS`, 0x1028db79), A = 0,5 + 0,5 E
(0x10488548 = 0,5): `GeneralAmbient` = AmbientGeneral, `Intensity` = AmbientIntensity, `BackLight` =
AmbientBackLight × A + LightDiffuse × LightIntensity × (1 − E) × (1 − A), `SunLight` = AmbientBackLight × (1 − A) +
LightDiffuse × LightIntensity × (1 − E) × A. `eCHemisphere_PS::UpdateSHHemisphere` (0x100ecf50): harmoniki sferyczne
2 pasm (4 współczynniki); GeneralAmbient × Intensity × 0,282095 do stałego, światła kierunkowe (`FUN_100edbf0`)
× 0,282095 do stałego i × 0,488603 × oś do liniowych – BackLight wzdłuż osi (od strony odwrotnej do słońca), SunLight
po `bCVector::Invert` (od słońca), GroundLight z (0, −1, 0). Domyślne półkuli: GeneralAmbient (0,6 0,6 0,7), BackLight
(0,7 0,4 0), Intensity 1. Ocena harmonik i mapowanie tonów są w plikach shaderów gry (`IP_HDRI.fx`: `fExposure`,
`fGamma`).

**Światło wypalone (`Lightmaps.pak`, `.xlmp`) i rim light (Fix 1391, `Engine.dll`, `ge_default.fx`):**

- `Lightmaps.pak`: 11 233 plików `<model>_{GUID}.xlmp`, jeden na postawiony obiekt (3369 modeli; 217 z nich stawianych
  wiele razy, np. `G3_Object_Stone_05` × 2641). `eCResourceLightmap_PS::Read` (0x101cbb70): u16 wersja (≥ 4), `eCResourceBase_PS`,
  float, ścieżka modelu (bCString; pusta = brak), u32 `eELightmapType` (0 PerVertex, 1 Mixed), float skala (wersja > 1),
  u32 liczba elementów (podsiatek), dla każdego bool + `eCLightmap`, na końcu (wersja > 2) bool + siatka AO.
- `eCLightmap::Write` (0x101d3e90): u16 3, u8 1, u32 n, n × 4 B (kolor wierzchołka = `vCol1` shadera), u8 1, u32 m,
  m × 12 B (kierunek padania światła = `vTex7`), u16 liczba bitmap, bitmapy (`eCLightmapBitmap`, typ Mixed).
- `ge_default.fx` (`XFX_VERTEXLIGHTMAP`): światło statyczne = `vCol1.rgb × 4`, do niego otoczenie (SH) × `vCol1.a` (AO
  wierzchołka) × `VDAScale(N·E)`, potem słońce, światła punktowe, rim light; połysk ze światła statycznego wzdłuż
  `vTex7`. Fix 1392/1393: port czyta kolory wierzchołków.
- Plik (9 próbek z 22.12, każda czyta się do końca): GENOMFLE, obiekt `eCResourceLightmap_PS` z jedną właściwością
  (`ResourcePriority`), potem `Read`: u16 4, u16 + u32, float, ścieżka modelu (indeks napisu), u32 typ (próbki: 1 Mixed),
  float 0,04, u32 liczba elementów = podsiatek modelu. Liczby kolorów = wierzchołki podsiatek w tej samej kolejności,
  kolor D3DCOLOR (BGRA), alfa = AO wierzchołka modelu. W dużych ścianach lochu kolory prawie czarne – światło jest w obrazkach.
- `eCLightmapBitmap::Read` (0x101d46c0): u32 0x11223344, u16, 5 × u32 (dwa ostatnie: szerokość, wysokość), u32 rozmiar +
  piksele BGRA, a gdy pikseli > 0 jeszcze u32 rozmiar + dane; bez liczby magicznej pierwsze u32 to pole, potem 4 × u32,
  u32 rozmiar + piksele. To kawałki tekstury na współrzędnych lightmapy – port ich nie rysuje.
- GUID z nazwy `.xlmp` to GUID encji w skompilowanej komórce świata (`Projects_compiled/G3_World_01/SysDyn_{…}/
  G3_World_01_x…_CStat.node`): `u16 0x53, u16 1, GUID` (16 bajtów, pierwsze trzy pola little-endian), potem 21 bajtów, a za
  nimi macierze lokalna i światowa obiektu (GUID = początek macierzy − 39). Sprawdzone na 9 z 9 próbek (Fix 1393).
- Rim light: `XFX_PS_RIMLIGHT` zawsze w `eCShaderDefault::GetDeclarations` (0x10242cb0) i `eCShaderSkin` (0x10254b80).
  `colRimLight` = (`Render.RimLightStart` 0,65, `Render.RimLightEnd` 2,2, `Render.RimLightIntensity` 1,0, 1) z `ge3.ini`
  `[Engine.Setup]` (`OnInitializeEngine` 0x1000c3e0). Dla `bRimLightSkin` = 0: światło += (clamp(światło, 0, 0,5) × r + g) ×
  smoothstep(r, g, 1 − N·E) × b. Skóra z `EnableRimLighting` i własnym kolorem (`OnNotifyPropertyValueChangedExitEx`
  0x10255b60): światło += światło × kolor.rgb × (1 − N·E)^kolor.a × 5.
  Port: Fix 1759 (`MaterialInfo::skinRim`; kolor.a = `RimPower`). `fSubSurfaceRollOff` = 1 − `SubSurfaceRollOff`; wzór
  `XFX_PS_SUBSURFACE` nieodczytany.
- Źródło `Specular` jako iloczyn (Fix 1758): `eCColorSrcCombiner` typu 2 z próbnika i stałych. Sprawdzone na próbce
  `G3_Nature_Plant_WaterLily_01_A`. Port rysuje jeden obrazek × stałe, ewentualnie ten sam obrazek drugi raz (kanał alfa); dwa różne
  obrazki i suma – bez połysku, graf w logu. Materiał skóry (`eCShaderSkin::Read` 0x10255ce0) ma 7 pośredników.
- Graf w drugim zapisie (bez `GENOMFLE`): nagłówek elementu jak wyżej, ale klasa jako u16 długość + napis; treść zaczyna się od
  nazwy klasy, GUID (16 B) i 4 bajtów, potem blok właściwości z nazwami i typami jako napisy; GUID elementu też 36 B przed końcem.

**Graf koloru materiału (Fix 1387, `Engine.dll`):**

- Elementy grafu zapisane jako obiekty: u8 1, u8 0, u8 1, u16 klasa (tablica napisów), u8 1, u16 0, u16 wersja, u16
  wersja, u32 rozmiar, potem blok właściwości, potem własny `Read` (pośredniki), a na końcu `eCShaderEllementBase::Read`:
  u16 1, u16 1, GUID elementu (16 B), bajt ważności i 3 bajty wypełnienia, prostokąt edytora (16 B). Pośrednik
  (`eCColorSrcProxy::Read` 0x1025f220): u32 składowa i `bCGuid` = 16 B + bajt ważności (0/1) + 3 bajty wypełnienia, które
  bywają niezerowe (stary czytnik połysku przez to ich nie znajdował). Nieważny GUID (bajt 0) to brak źródła.
- Liczba pośredników po bloku właściwości (po u16 wersji): `eCShaderDefault` 6 albo 7 (Diffuse, Opacity,
  SelfIllumination, Specular, SpecularPower, Normal, Distortion od wersji 2), `eCColorSrcCombiner` 2 (Color1, Color2;
  `Read` 0x102653a0), `eCColorSrcBlend` 3 (Color1, Color2, Blend; `GetProxyAt` 0x10264420), `eCColorSrcSampler` 1
  (współrzędne), `eCTexCoordSrcScroller` 1 (`Read` 0x102629a0).
- Kod HLSL elementów: `eCColorSrcBlend::GetImplementation` (0x10264260) `lerp( Color1, Color2, Blend )`;
  `eCColorSrcCombiner::GetImplementation` (0x102650c0) według `CombinerType` (`eEColorSrcCombinerType`): 0 Add
  `( a + b )`, 1 Subtract `( a - b )`, 2 Multiply `( a * b )`, 3 Max, 4 Min; `eCTexCoordSrcScroller::GetVSImplementation`
  (0x10262740) `( uv + przesunięcie )`, przesunięcie z `SetTime` (0x102628f0) = frac(Direction × Rate × t / 1024) × 1024
  (stałe 0,0009765625 i 1024 w `.rdata`), t w sekundach (`eCShaderMaterialAdmin::Process` 0x102388b0: `GetTickCount`
  / 1000 dla każdego elementu z czasem).
- Przykład – lawa pieca rudy w Nordmarze (`G3_Nordmar_MineLava_01_A`): Diffuse = lerp(obrazek lawy przewijany 0,01/s w
  −v, ten sam obrazek 0,05/s w −v, alfa koloru wierzchołka); SelfIllumination = Diffuse × (alfa wierzchołka + stała
  0,196); Normal = lerp dwóch map normalnych tak samo przewijanych; Specular nieważny. `ge_default.fx` (Fix 1388): SelfIllumination
  dodawane do koloru po świetle i połysku (nie w dodatkowym przebiegu świateł), potem mgła.

- Bariera Vengardu (`G3_Special_Magic_Barrier_01`, `eCShaderDefault`, BlendMode 7, z oświetleniem; Fix 1704): Diffuse = obraz
  `…_04` czytany w miejscu z `eCTexCoordSrcColor` (pośredniki ColorU i ColorV, `Read` 0x1025c2f0; `GetPSImplementation` 0x1025c140:
  współrzędne z dwóch kolorów) – czerwień `Wolkentest_02` (skala 2 × 2, `eCTexCoordSrcRotator` typu 1: 0,01745 rad/s wokół 0,5; 0,5)
  i czerwień `Wolkentest_01` (skala 4 × 4, `eCTexCoordSrcOscillator` typu 0: amplituda 0,2, 0,01/s, faza 0,1). SelfIllumination =
  obraz `…_05`, Opacity = `…_04`.r + `…_05` (`eCColorSrcCombiner` typ 0; składowa 0 = wszystkie). Którą składową tej sumy bierze
  `ge_default.fx`, nie jest odczytane – port bierze pierwszą (czerwień), jak HLSL przy obcięciu do jednej liczby [zgad]. Siatka: dokładna
  kula o promieniu 180 m, 252 punkty, 1000 trójkątów (dwie strony), UV: u = 5 · długość − 1,25, v = −3 · szerokość (0–1 od dołu).

**Shadery gry (`.fx` w archiwach, Fix 550–553; tekst nie trafia do repozytorium):**

- `ge_globals.fx` `CalcSHLight2rd`: otoczenie = c0 + c1·n.x + c2·n.y + c3·n.z (współczynniki jak wyżej, bez stałych
  splotu) – GeneralAmbient daje 0,282095·G·I, światło półkuli L·I·(0,282095 + 0,488603·cos).
- `ge_default.fx` PS: kolor = tekstura × (światło statyczne + SH(n) × AO wierzchołka × VDAScale(N·E) + słońce +
  światła punktowe), VDAScale(x) = 0,25x + 0,75; słońce (`CalcDirLight`) = colDiffuse × max(N·L, 0) × cień, cień =
  max(0, s × gęstość + (1 − gęstość)) (`vecShadowDensity` = (gęstość, 1 − gęstość)); przy mapie normalnych cień ×
  saturate(4·N·L). Światło dynamiczne (`CalcPSPointLight`): saturate(1 − d/r) × N·L. Światła statyczne obiektów
  (`XFX_INSTANCELIGHTMAP`, 4 na obiekt, w wierzchołkach): max(AO − d²/r², 0) × N·L; siatki świata mają światło
  wypalone w kolorze wierzchołka (`vCol1.rgb × 4`, `XFX_VERTEXLIGHTMAP`) – port go nie czyta. Potem mgła
  lerp(colFog, kolor, mgła).
- Woda (Fix 1672, `Engine.dll`): `eCShaderWater` (konstruktor 0x1024f120, efekt `ge_water`). Właściwości i wartości
  domyślne (`PostInitializeProperties` 0x10250110): `EnableSpecular` (+0xc0), `FresnelConstant` (+0xc4, 0,02037),
  `ShoreFadingScale` (+0xc8, 0,2), `ReflectionColor` (+0xcc, biały), `DepthRedHalfLife` / `Green` / `Blue` (+0xdc, 80 /
  90 / 120), `DepthScale` (+0xe8, 1). `OnNotifyPropertyValueChangedExitEx` (0x1024ff10) podaje shaderowi:
  `vecWaterConstants` = (1 − F, F, ShoreFadingScale, DepthScale), `colReflectionModulate` = ReflectionColor,
  `vecDepthColorHalfLife` = 1 / połowiczne zaniki. Zapis (`Read` 0x10250230): u16 wersja, pośredniki Diffuse,
  StaticBump, FlowingBump, Specular, SpecularPower, Reflection, od wersji 2 Distortion, potem `eCShaderBase::Read`
  (inna kolejność niż w `GetProxyNameAt`). Definicje (`GetDeclarations` 0x1024f4e0): `XFX_SHOREFADING` przy BlendMode ≠ 0,
  `XFX_SPECULAR`, po jednej na każdy pośrednik. Współrzędne obrazu: `eCTexCoordSrcScale` (`Scale`, mnoży),
  `eCTexCoordSrcScroller` (`Direction` × `Rate` × czas, dodaje), jeden w drugim (`Read` 0x102618c0 / 0x102629a0: u16,
  pośrednik, element). Wartości w grze (5 materiałów): DepthScale 2,5; Fresnel 0,22 (4) i 0,02; brzeg 40, 75, 0,2;
  zaniki 0,033 / 0,044 / 0,04 (4) i 80 / 90 / 120.
- Wzór wody (Fix 1675, `ge_water.fx`): mapa fal = lerp(FlowingBump, StaticBump, alfa koloru wierzchołka), x w alfie, y w
  zieleni. Grubość wody d = różnica głębokości widoku (cm) × 0,0001 × DepthScale, obcięta do 0–1 (`SetDepthOutputOffset`
  0x10237230). Alfa przy brzegu = √(d × ShoreFadingScale) (przy 2,5 i 40 pełna od 1 m); zanik barwy = e^(−d / HalfLife)
  (do 1/e po 132 / 176 / 160 cm). Fresnel = F + (1 − F)(1 − N·V)^5. Kolor = lerp(lerp(dno × zanik, odbicie nieba ×
  ReflectionColor, Fresnel), Diffuse × słońce × N·L × 0,5, alfa Diffuse); bez `Distortion` dno nie jest mieszane. Odblask =
  Specular × (N·H^(SpecularPower × 128) + smoothstep(1; 0,98; z mapy fal)). Mapy cienia shader nie ma. Na końcu mgła.
- Mapy fal (Fix 1679, zmierzone na plikach gry; x w alfie, y w zieleni): `G3_Special_Water_01_Normal_01`, `_02`, `_03` – drobne
  fale bez kierunku, `_04` (1024 x 1024) – przybój: dwa pasy długich poziomych grzbietów, między nimi gładko. Średnie
  nachylenie 0,05–0,07, największe 0,2–0,4. Człon `smoothstep( 1, 0.98, z )` daje pełną biel od nachylenia 0,2, a połowę od
  0,14, więc białe są głównie grzbiety `_04`. W `G3_Myrtana_Water_Ocean_01_A` `_04` jest w `FlowingBump` (alfa wierzchołka 0,
  przy brzegu), `_01` i `_03` w `StaticBump` (alfa 1, otwarte morze).
- Flagi encji (Fix 1676, `eCEntity::ReadV63` 0x10225840, `ReadV83` 0x10225f40): po GUID (16) i PropertyID (4) bajty
  Enabled, RenderingEnabled, ProcessingDisabled, dwa dalsze, Picking, Collision, alfa (float), u16, u8, Locked, osobny
  przebieg głębi, jeden dalszy, nazwa (u16), macierze. Bity w +0x3c: RenderingEnabled 4, Enabled 8, głębia 0x2000000.
  `eCFrustumDatabase::ExtractFromEntity` (0x1019f970) wymaga bitów 0x10010c, a encji z 0x2000000 nie dodaje do widocznych:
  siatki `G3_…_Rivermesh_…_Depth_…` (materiał `G3_Myrtana_Rivermesh_Depth_01_A`, `eCShaderWater` bez żadnego źródła) nie
  trafiają na ekran. Gdzie gra rysuje ich głębię, nie jest odczytane (przypuszczenie: tekstura głębi, z której liczy się brzeg).
- Współrzędne obrazów wody: składowa pośrednika = zestaw UV siatki (0 – strumień 12, 1 – strumień 15;
  `ms_arrVertexStreamToStructMap` 0x104263f0: 4 = vCol0 (D3DFVF_DIFFUSE), 5 = vCol1, od 12 co trzy kolejne zestawy UV).
  `eCTexCoordSrcOscillator::SetTime` 0x1025d4d0: sin(2π(Rate·t + Phase)) × Amplitude, typ 0 dodane, 1 i 2 jako mnożnik
  1 + …, 3 losowe; `eCTexCoordSrcRotator` 0x1025f910: typ 0 stały Angle, 1 Angle·t, 2 kołysanie wokół Angle; środek w Offset.
  Znak kąta obrotu w obrazie jest zgadywany.
- `eCColorSrcCombiner` (0x102650c0): typ 0 suma, 1 różnica, 2 iloczyn, 3 większe, 4 mniejsze. `BlendMode`
  (`SetShaderRenderStates` 0x1023d0e0): 2 = alfa / 1 − alfa, 7 = alfa / 1 (dodane światło). Wodospad
  `G3_Myrtana_Water_Falls_01_A` (Fix 1674): kolor = mniejsze z dwóch obrazów (skala 0,6 × 0,4, ruch (−0,02; −0,9) × 0,55;
  skala 0,2 × 0,1, ruch (0,01; −0,2) × 0,4), Opacity = alfa tego × alfa koloru wierzchołka, BlendMode 7.
- Połysk materiału (Fix 1159, `Engine.dll`): `eCShaderDefault::GetDeclarations` (0x10242cb0) definiuje `XFX_SPECULAR`
  tylko przy `EnableSpecular` (bajt +0xc8), zawsze `XFX_PS_RIMLIGHT`, a `XFX_PS_SPECULAR` / `XFX_PS_SPECULARPOWER` /
  `XFX_PS_NORMAL` – gdy pośrednik ma źródło (kod HLSL źródła z jego metody +0x98 ze składową). Pośredniki
  (`GetProxyNameAt`): `eCShaderDefault` 0x102437b0 – Diffuse, Opacity, SelfIllumination, Specular, SpecularPower,
  Normal, Distortion; `eCShaderSkin` 0x10255690 – jak wyżej, 6 = SubSurface; `eCShaderLeaf` 0x102578a0 – Diffuse,
  Specular, SpecularPower, Normal; `eCShaderWater` 0x1024fd70 – StaticBump, FlowingBump, Specular, SpecularPower,
  Diffuse, Reflection, Distortion. Zapis (`eCShaderDefault::Read` 0x10243ca0): u16 wersja (2; Distortion od 2), po
  kolei pośredniki `eCColorSrcProxy::Read` (0x1025f220: u32 składowa, `bCGuid`), potem `eCShaderBase::Read`
  (0x1023d9e0: u16, element bazowy, u32 liczba elementów i elementy jako obiekty z właściwościami). Element
  (`eCShaderEllementBase::Read` 0x102404f0): u16 1, GUID (token), prostokąt edytora. `eCColorSrcSampler::Read`
  (0x1026a530): u16, pośrednik współrzędnych, u32, potem element; `eCColorSrcConstant::Read` (0x1026d9d0): u16, u16,
  element; właściwości stałej `Color` (+0x48) i `Alpha` (+0x54). Składowa `eEShaderColorSrcComponent`
  (`GetSwizzle` 0x102635e0): 0 całość, 1 .rgb, 2 .r, 3 .g, 4 .b, 5 .a. Światło kierunkowe w shaderze: `colDiffuse`,
  `colSpecular`, `vecInvDir` (punktowe: `colDiffuse`, `colSpecular`, `vecPosAndInvRange`). Pogoda
  (`eCWeatherAdmin::Process` 0x1028d070): `SpecularColor` (+0x34) światła = `LightSpecularColor` stanu bez mnożenia,
  `Intensity` (+0x44) osobno. Port: `g3::loadMaterial` (`MaterialInfo::specular`, `specularPower`),
  `World::specularOf`, `shader/mesh.frag` (wzór Phonga – zgadywany, patrz `DoIT.md`).
- `IP_HDRI.fx` `PS_HDRIBloom` (cały obraz): c = 1 − exp(−fExposure·c); lum = c·(0,212 0,715 0,072); a =
  saturate((lum·fBSThreshold)²); c = lerp((1 1 1,6)·lum·fBSIntensity, c, a); winieta c × (1 − |uv − 0,5|²)^fVignette;
  c = c^fGamma; bloom dodawany c += bloom·(1 − c). Wartości: `ge3.ini` `Render.HDRExposure`, `HDRGamma`,
  `HDRVignette`, `HDRBlueShiftThreshold`, `HDRBlueShiftIntensity`; domyślne `Engine.dll` (0x10488590…): 2,85, 0,6,
  0,3, 4,0, 1,0.

- Jasność / kontrast / gamma (opcje gry): rampa gamma ekranu, nie shader. Suwak −100…100 (`Game.dll` 0x100b0370
  `SetRange(-100,100)`) × 0,01 × skala z `ge3.ini` `[Options.Gamma]` (`BrightnessScaling` domyślnie 0,2 –
  0x103d8604, `ContrastScaling` 0,075 – 0x103d8730, `RedScaling`/`GreenScaling`/`BlueScaling`) idzie do
  `eCGfxMixerAdmin::SetMasterBrightness` / `SetMasterContrast` / `SetMaster*Gamma` (0x100b01f0; zapis w
  `[Options.Video]` `Brightness`, `Contrast`, `GammaRed/Green/Blue`). `UpdateGammaRamp` (`Engine.dll` 0x1008d1c0),
  dla t = i/255, i = 0…255: wyjście = ((t^g · 255 − 127) · k + 127 + 255 · b) · 257, obcięte do 0…65535, gdzie
  b = jasność (master + efekt), k = exp(3 · kontrast), g = exp(−3 · gamma) dla każdego kanału (stałe −3, 3, 255,
  127, 257 w 0x104887c8, 0x104885b8, 0x10488480, 0x104887c0, 0x104887b8).
- Przetwarzanie końcowe z presetów `[Options.Low/Medium/High/VeryHigh/Custom]`: m.in. `Bloom`, `DepthOfField`,
  `ColorGrading`, `Noise`. `ColorGrading` = tablica kolorów `G3_Color_LUT_HDR.tga` (z HDR) albo
  `G3_Color_LUT_LDR.tga`, 256×16 (16³), przez `IP_Noise_ColorLUT.fx` (technika `ColorLUT`;
  `eCPostProcessingEffectMain::Create`, `Engine.dll` 0x1019…).
- Suwak `Bloom` (`Game.dll` 0x100abb60): 0 – nic, 1 – bloom (`eSSetupEngine` +0x117), 2 – bloom i HDR (+0x140;
  napisy `HUD_Slider_Value_EffectBloom` / `EffectHDR`). Bez HDR `IP_HDRI.fx` używa techniki `Bloom` (`PS_Bloom`:
  obraz sceny + bloom, saturate) – bez mapowania tonów, ekspozycji, gammy i winiety. Presety w `ge3.ini`:
  `Low` 0, `Medium` 1, `High` 1, `VeryHigh` 2.

### Przebieg końcowy obrazu (`eCPostProcessingEffectMain`, Engine.dll) – Fix 1621–1624

Odczyt z `Engine.dll` / `Game.dll` i próbek `IP_*.fx` (wersje Community Patch); port ma własne shadery
(`shader/post.frag`, `post_bloom.frag`) z tymi wzorami i liczbami.

- **Łańcuch** (`Create` 0x1019c090): obraz → [maska jasnych (¼ szer. × ¼ wys., `shr 2`) → rozmycie poziome → pionowe]
  → HDRI (obraz + bloom) → DOF (+ obraz głębi) → EdgeBlur → Noise/ColorLUT → Feedback → złożenie. Flagi z ustawień
  aplikacji: +0xa0 DOF, +0xa1 Bloom, +0xa2 HDR (wymusza bloom), +0xa4 EdgeBlur (int), +0xa8 Noise, +0xa9 Feedback,
  +0xaa ColorLUT.
- **Obrazy** (`_compiledImage.pak`, folder `_special`, zwykłe `.tga`/`.dds`): `G3_Noisy_Urban.tga` – tylko 128×128;
  `G3_Masked_Urban.dds` – 512..1024; `G3_Color_LUT_HDR.tga` (z HDR) / `G3_Color_LUT_LDR.tga` – tylko 256×16. Inny rozmiar:
  efekt pominięty.
- **Wartości domyślne** (`Invalidate` 0x1019bdc0 i `eSSetupEngine`): `Render.DOFStart` 1000, `DOFEnd` 12000,
  `DOFMaxBlur` 2; `Render.BloomThreshold` 0,59, `BloomIntensity` 1,6, `BloomAberration` 2,75; `Render.HDRGlowThreshold`
  0,69, `HDRGlowIntensity` 3,0, `HDRGlowAberration` 2,75 (z HDR maska bloomu bierze te – `CreateEngine`);
  `Render.NoiseThreshold` 7, `NoiseIntensity` 0,15; feedback: natężenia 0, czerwień 0,6, zieleń 0,4, szarość 0,5.
  Pogoda nie zmienia tych wartości.
- **Maska jasnych**: c · max(c·(0,3 0,59 0,11) − próg, 0) · mnożnik, nasycone (wariant HDR najpierw mapuje tony).
- **Rozmycie**: 13 tekseli w 7 odczytach liniowych, przesunięcia 0, ±1,4117647, ±3,2941176, ±5,1764706 teksela, wagi
  0,19648255 / 0,29690696 / 0,09447040 / 0,01038136; najpierw w poziomie, potem w pionie, krok = 1 / rozmiar ¼ obrazu.
- **Złożenie bloomu**: przesunięcie = aberracja × (1/szer., 1/wys. bloomu) × jasność bloomu; czerwień bloomu czytana
  przesunięta w jedną stronę, błękit w drugą; c += b·(1 − c), nasycone.
- **DOF**: materiały piszą głębię d = (z − near)/(far − near) (`SetDepthOutputOffset`, `Game.dll` 0x100acac0);
  `SetFocalRange` (0x1019cc90) = (1/(e − s), −s/(e − s)) dla s = DOFStart/(far − near), e = DOFEnd/(far − near), więc
  rozmycie = nasycone(((z − near) − DOFStart)/(DOFEnd − DOFStart)). `PreExecuteFilterShader` (0x10115740): promień
  = rozmycie × `DOFMaxBlur` pikseli, 8 punktów dysku (x, y): (−0,286573 0,763830), (0,527837 −0,085868),
  (−0,040088 0,536087), (−0,670445 −0,179949), (−0,419418 −0,616039), (0,440453 −0,639399), (−0,757088 0,349334),
  (0,574619 0,685879) × (1/szer., 1/wys.). Dla każdego: kolor zmieszany ze środkiem według rozmycia punktu, waga 1, gdy
  punkt nie ostrzejszy od środka, inaczej jego rozmycie; suma / suma wag.
- **EdgeBlur** (opcja `Antialiasing`): filtr wygładzania po jasności (kanał zielony), progi: kontrast 0,375 najjaśniejszego
  sąsiada, minimum 0,0625, wygładzenie pojedynczego piksela 0,25; port ma własny, prostszy filtr z tymi progami.
- **Noise** (`PreExecuteFilterShader` 0x1011a3b0): powtórzenia = rozmiar obrazu / 128, przesunięcie co klatkę o kolejną
  z 32 par (0x104267d8: (0 0), (0,01001 4,508683), (1,546434 6,469924), …, (5,417646 0,449721)); c += (szum − 0,5) ·
  max(1 − jasność, 1e‑5)^NoiseThreshold · NoiseIntensity.
- **ColorLUT**: 16 plasterków 16×16 obok siebie, czerwień w poziomie, zieleń w pionie, plasterek według błękitu (dwa
  sąsiednie mieszane).
- **Feedback** (`G3_Masked_Urban.dds`, kanał zielony): rozmycie ku środkowi, 10 odczytów, skala 1 + maska·(−0,1·I1)·(i/11);
  potem odbarwienie o min(Gray, I1 − I2) i mieszanie z barwą lerp((0,9 0 0)·Red, (0,4 0,9 0,2)·Green, I2) o maska·I1.
  Natężenia co klatkę z paska życia (`Game.dll` 0x100a5a50, tylko gdy feedback włączony): f = maks. życia / 100
  (0x10308028 = 100,0), próg = `Render.FeedbackHPThreshold` + 1/f³; I1 = życie/maks. < próg ? 1 − życie/(maks.·próg) : 0;
  zatruty (bit 4 statusu encji paska, pasek wtedy zielony 0x103f2a94): I2 = 1 − I1, I1 = max(I1, I2).
- `IP_CreateLightmaps.fx` – wypalanie świateł w edytorze (zanik światła punktowego (natężenie/odległość)·(1 − (d/R)²),
  cienie PCF); w grze nieużywany.

Kolejność stref pogody: `eCWeatherAdmin::Process` sortuje je `qsort` (FUN_1028cff0) po `bCBox::GetVolume` pudełka
encji; `eCWeatherZone_PS::GetBoundary` (0x10295f80): koło i kula – pudełko o połowie boku `OuterRadius`, prostokąt
i pudełko – `OuterExtends`, a kształty płaskie (koło, prostokąt) mają wysokość od −g_fHuge do +g_fHuge, więc
zawsze idą po wszystkich strefach 3D.

Port: `shader/common.glsl` (`hemisphere`, `toneMap`, `pointLights`, `gammaRamp`), `shader/mesh.frag`, `water.frag`,
`sky.frag`.

Światła punktowe na obiekt (Fix 1245): gra nie daje każdemu pikselowi wszystkich świateł sceny. Każdy oświetlany obiekt
(`eCIlluminated_PS`) ma swój zestaw `eCLightSet`: `eCIlluminationAdmin::GetEffectedDynamicLights` (Engine.dll
0x100e4d60) przechodzi po włączonych światłach dynamicznych (bajt +0x14) i bierze tylko te, których metoda z vtable
+0x168 (`IsObjectInRange`, 0x100eb840 → vtable +0x164) mówi, że obiekt jest w zasięgu; z listy robi `QueryLightSet`
(wspólne zestawy) i `SetLightSet`. `eCLightSet::UpdateIllumination` (0x100e7c70) rozdziela je na punktowe (typ 0x10:
kolor × intensywność, specular × intensywność, pozycja, zasięg) i reflektory (0x11). Shadery mają warianty
`XFX_POINTLIGHT0` / `XFX_POINTLIGHT1` (`eCMaterialEffectCache::LoadPoolEffects_Standard_0`, 0x10136390 – przypadki
2 i 5: jedno lub dwa światła punktowe, 6: kierunkowe + punktowe) oraz `XFX_LIGHTPOINT0..2` / `XFX_VS_POINTLIGHT0..2`
w wierzchołkach – czyli w jednym przebiegu najwyżej 2 światła punktowe na piksel.
Port: `World::lightMaskOf` – maska (bit na światło z `nearLights`) tych, których kula zasięgu dotyka kuli obiektu;
idzie w `model[1][3]` (bit 0 – roślina, bity 1..16 – światła), `pointLights` w `shader/common.glsl` liczy tylko te.

### Opady (`eCPrecipitation_PS`) – Fix 511

Właściwości stanu (przed `eCWeatherStates::Read`; offset w obiekcie stanu): `ParticlesPerSecond` int 0x0c,
`SpeedMinMax` 0x10, `Size` 0x18, `DirectionScale` 0x20, `CurrentTextureTile` 0x24, `SpawnPointDizzer` 0x28,
`JitterPower` 0x2c, `JitterSpeed` 0x30, `SplashDuration` 0x34, `SplashTextureTile` 0x38, `SplashSizeScale` 0x3c,
`LoopSample`, `LoopVolume` 0x48. W pliku gry: Rainy 3100/s, prędkość 800–1000, Size 1, DirectionScale 14, kafelek 2,
rozbryzg 0,4 s kafelek 3 rosnący o 25, `rain_medium_01.ogg` 0,85; Snowy(Nordmar) 1000/s, 80–100, Size 3, kafelek 1,
Jitter 50 / 0,02, rozbryzg 0,5 s; Snowstorm(Nordmar) 1200/s, 100–200, Size 4, Jitter 100 / 0,01,
`wind_highplaces_01.ogg`; Sandstormy(Varant) bez cząsteczek, `wind_varant_01.ogg` 0,3.

`eCWeatherAdmin::Process` (0x1028d070): encja opadów świata (wskaźnik przez `eCEntityProxy` w admin+0x18). Dla stanu,
którego współczynnik mieszania (stan+0x110) > 0,5 (0x104884d8): `ParticlesPerSecond` = zaokrąglone
(w − 0,5) × 2 × wartość stanu, reszta właściwości przepisana; dźwięk `LoopSample` z głośnością (w − 0,5) × 2 ×
`LoopVolume` (`StartSound`/`StopSound`, FMOD `setVolume`).

Pola encji (settery 0x100e4110–0x100e4440): `Texture` 0x14, `PrecipitationCubeSize` 0x18, `MaxParticles` 0x1c,
`ParticlesPerSecond` 0x20, `Direction` 0x24, `SpeedMinMax` 0x30, `Size` 0x38, `MaxSpawnPoints` 0x40,
`DirectionScale` 0x44, `TextureTileCountU`/`V` 0x48/0x4c, `CurrentTextureTile` 0x50, `SpawnPointDizzer` 0x54,
`JitterPower` 0x58, `JitterSpeed` 0x5c, `SplashDuration` 0x60, `SplashTextureTile` 0x64, `SplashSizeScale` 0x68.
Domyślne (`PostInitializeProperties` 0x102946c0): kostka 1000, 3000 cząstek, 500 punktów, kierunek (0, −1, 0),
prędkość 800–1000, Size 0,2, DirectionScale 5, JitterSpeed 2, Dizzer 20, kafelki 1 × 1. Materiał
(`CreateShader` 0x10292f70): `BlendMode` 2, bez oświetlenia, kolor 0xFFFFFFFF.

`Update` (0x10293190): punkty startu losowe w kostce ± `PrecipitationCubeSize` wokół kamery, przenoszone, gdy z niej
wyjdą; ziemia punktu – promień od 12 kostek nad nim wzdłuż `Direction`, długość 22 kostki (0x10488b50/48). Kropla
startuje na linii punktu: od wejścia w kostkę + kostka × (rand × 1,8 + 0,1) (0x10488b60, 0x10488768), rozrzut
± `SpawnPointDizzer`; pominięta, gdy wychodzi poza kostkę albo już za ziemią (pod dachem). Leci `Direction` ×
prędkość; poza kostką × 1,2 (0x10488b68) znika; za ziemią – rozbryzg na `SplashDuration`, rośnie o `SplashSizeScale`
na sekundę, kafelek `SplashTextureTile`, albo znika. Czworokąt do kamery: `Size.x` w poprzek, `Size.y` wzdłuż
kierunku na ekranie × (długość kierunku na ekranie × `DirectionScale` + 1), rozbryzg bez wydłużenia. Kołysanie
(asembler przy 0x102941ac): x + sin((x + y) × `JitterSpeed`) × `JitterPower`, z + cos((y + z) × `JitterSpeed`) ×
`JitterPower`. Kafelek t: u = (t mod U)/U, v = (t div U)/V.

**Port (Fix 511):** `fx::Precipitation` (`src/precipitation.cpp`), `g3::findPrecipitationSetup` (szuka bloku z
`PrecipitationCubeSize` i `TextureTileCountU` w `.wrldat`, `.wrldatasc`, `.wrl`, `.lrentdat`), `World::setPrecipitation`,
`Ambience::weatherLoop`. Różnice: ziemia punktu szukana pionowo (`groundHeight`), nie wzdłuż `Direction`; bez encji
w plikach – białe krople z alfą 0,5 (nasze), bo tekstura opadów jest właśnie w tej encji.
Nasze dodatki (Fix 1812–1813): drugi, rzadszy śnieg w kostce ± 30 m i prószenie w Nordmarze między opadami gry.

## Nawigacja (`NavigationMap.xnav`) – Fix 513

Czyta `Game.dll` `gCNavigationMap::ReadLists` (0x10126810). Układ rekordów potwierdzony z edytorem g3dit (georgeto,
GPL-3.0; wzięte tylko fakty o formacie, czytnik jest nasz). Plik GENOMFLE (napisy – indeksy u16 do tablicy na końcu).
Lista (`bTArray`) = 1 bajt + i32 liczba. GUID = 20 bajtów (16 GUID + 4). Proxy (`eCPropertySetProxy`) = u16 wersja,
bool + u16 nazwa klasy, u16 wersja, bool + GUID.

```
"GE3-NAV-MAP" i32 3, i32 0                    (inna wersja: "Unsupported xnav-file version!")
1   siatka: lista X × lista Z × lista proxy (gCNavZone_PS / gCNavPath_PS w komórce);
    f32 minX, maxX, minZ, maxZ, rozmiar komórki X, Z
2   NegZone: lista punktów vec3 (świat), f32 promień, vec3 środek, bool ccw, GUID strefy, GUID własny
3a  koła przeszkód (gCCollisionCircle_PS): lista vec3, lista f32 promieni (1 koło albo 2 = kapsuła),
    i32 typ (gENavObstacleType: 0 Obstacle, 1 Climbable), lista GUID stref, GUID, f32 wysokość obiektu
3b1 PrefPath: lista vec3, lista f32 promieni punktów, f32 promień, vec3 środek, GUID strefy
3b2 strefa: proxy, i32 klaster, listy i32 indeksów: NegZone, koła, PrefPath
3c  nakładające się koła: i32 indeks, lista (GUID strefy, lista i32)
3d  ścieżka: proxy, i32 klaster, vec3 × 6 (strefa A: środek, brzeg 1, brzeg 2; strefa B: to samo)
3e  przedmiot użytkowy: proxy obiektu, proxy strefy
3f/g obiekt nawigacji: proxy, bool ścieżka, 1 bajt, u16 liczba, i32 indeksy połączeń
3h  połączenie: vec3 punkt, proxy strefy, proxy ścieżki
4   punkt drogi (jeden na połączenie): 1 bajt, u16 liczba, (f32 odległość, bool droga powrotna, 3 bajty, i32 indeks)
```

**Port (Fix 513):** `g3::loadNavigationMap` (`src/g3/navmap.cpp`), wczytywane przy pierwszym `findPath`;
`NavigationMap::blocked` – punkt w NegZone (wielokąt xz, ± 4 m wysokości) albo w kole lub kapsule typu Obstacle.
`findPath` nie wchodzi w takie pola (chyba że start albo cel leży w nich). Siatka, PrefPath i przejścia ścieżek są
czytane; od Fix 1139–1143 używane: siatka (`GetZone`), klastry (`CanGoto`), PrefPath i ujścia ścieżek (opis w
`docs/walka.md`, „Nawigacja `gCNavigationMap`”). Fix 1139: z encji stref i ścieżek w `.node` czytany jest jej GUID
(jak `findEntities`), `Radius` (strefa: float, ścieżka: `bTValArray<float>`), `TopToleranz`, `BottomToleranz`. Fix 516: gdy przez te pola cel jest nieosiągalny, `findPath` liczy drogę drugi raz
bez nich (nasze).

**Kolizja (Fix 515):** gra zderza się z kształtami `eCCollisionShape_PS` encji (siatki `.xnvmsh` w
`_compiledPhysic.pak`, nieczytane). Port bierze trójkąty modelu: części zwykłe zawsze, części z maską alfa
(`MaskReference`, `BlendMode` maskowany, przezroczyste bloki DXT) tylko u encji, które mają `eCCollisionShape_PS`
(odczytana właściwość `Material` kształtu). Rośliny, woda i materiały mieszane (`BlendMode` 2 i 7) – bez kolizji.

**Fix 514 – graf dróg:** `World::loadRoads` bierze węzły z sekcji 3h (punkt, gdzie ścieżka wchodzi do strefy) i
krawędzie z sekcji 4 (punkt drogi i-tego połączenia: indeksy innych połączeń, odległość z pliku; droga powrotna –
drugi koniec tej samej ścieżki). Węzeł łączy się z najbliższym punktem ścieżki z `.node` (do 10 m), więc droga
powrotna idzie po punktach ścieżki; prosto tylko, gdy któryś koniec ścieżki nie znalazł.

## Pamięć bohatera (`gCPlayerMemory_PS` encji PC_Hero) – Fix 527

Przy wersji zestawu > 4 po właściwościach idą atrybuty (`ReadAttributes`, Game.dll 0x1014f580): u32 liczba, potem dla
każdego bCString (nazwa) i obiekt właściwości `gCAttribute` / `gCStat` – zwykły blok właściwości (u16 0x1E, u32 liczba,
właściwości): `Tag` (bCString, indeks napisu), `BaseValue`, `Modifier` (long), dla statystyk `BaseMaximum`,
`MaximumModifier`. Port czyta te bloki w zakresie encji PC_Hero (`g3::loadNpcEntities`, `NpcEntry::attribs`) oraz
`XP`, `LPAttribs`, `LPPerks` z samego zestawu.

## Muzyka (`Library/g3.mul`, `gCMusicModule` / `gCMusicSequencer` z `Game.dll`) – Fix 567–570

**Plik.** `gCMusicLibrary::Read` 0x100f4020: u16 wersja (2: najpierw lista wyzwalaczy `gCMusicTrigger`), lista
fragmentów (każdy z blokiem punktów `gCMusicLinkSequence`, posortowane po id przez `stricmp`), lista przejść. Bloki
właściwości jak w innych bibliotekach. Próbki zapisane jako `.wav`, w `Music.pak` są jako `.ogg`. Wczytuje go
`gCMusicModule::PostInitialize` 0x10100f80. Kod: `src/g3/music.cpp`, `src/music.cpp`.

- `gCMusicStream`: `Sample`, `Volume`, `LeadInEnd`, `LeadOutBegin`, `Duration`, `Shuffled` (używane jako „już
  wybrany”).
- `gCMusicFragment`: `Location`, `Situation`, `DayTime`, `Variation`, `NextVariation`; id = `%s_%s_%s_%s`.
- `gCMusicLink`: `Offset` (ms), `ConnectIn`, `ConnectOut`, `IsPriority`, `Type` (`gEMusicLink`: 0 Exit, 1 Entrance,
  2 Loop, 3 Generic).
- `gCMusicTransition`: `ConnectIn`, `ConnectOut`, `FadeInBegin/End`, `FadeOutBegin/End`, `Offset`, `Timing`.

**Wyzwalacz `gSMusicTrigger`:** +4 lokacja, +8 sytuacja, +0xc pora, +0x10 wariant, +0x14 tryb przejścia
(`gEMusicTransition`: 0 None, 1 MatchingConnector, 2 SpecifiedConnector, 3 SpecifiedTransition), +0x18 czas
(`gEMusicTriggerTime`: 0 Immediately, 1 NextExit, 2 NextPriorityExit, 3 EndOfFragment), +0x1c pozycja
(`gEMusicFragmentPosition`: 0 Begin, 1 Current, 2 LoopEntrance, 3 RandomEntrance), +0x20/+0x24 złącza, +0x28 nazwa
przejścia, +0x2c stop, +0x2d czekanie na początek. Konstruktor domyślny FUN_1004fd40: tryb 1, czas 1, pozycja 0.

**Wywołania:**

| Funkcja | Sytuacja | Pozycja | Czas | Tryb | Czekanie |
|---|---|---|---|---|---|
| `Music::TriggerFight` (Script.dll 0x1001c820) | fight | 0 | 0 | 0 | nie |
| `TriggerExplore` (0x1001c8a0) | explore | 3 | 1 | 1 | nie |
| `TriggerRevolution` (0x1001c920) | revolution | 0 | 0 | 1 | nie |
| `TriggerShowdown` (0x1001c9a0) | showdown | 0 | 0 | 1 | nie |
| `TriggerVictory` (0x1001ca20) | revolutionwon | 0 | 1 | 1 | tak |
| `TriggerSituation` (0x1001caa0) | dowolna | 0 | 1 | 1 | nie |
| `gCMusicModule::SetLocation` (0x10100ee0) | – (lokacja) | 3 | 1 | 1 | nie |
| `gCMusicModule::SetDayTime` (0x10100e30) | – (pora) | 0 | 3 | 1 | nie |

- `gCMusicModule::Process`: co klatkę `SetLocation(eCWeatherAdmin::GetCurrentMusicLocation)` (+0x28c), potem
  `StartDueEvents` i `UpdateChannels`.
- Lokacja z pogody (`Engine.dll` `eCWeatherAdmin::Process` 0x1028d070): strefa (od najmniejszej) o udziale > 0,5
  (`DAT_104884d8`) z niepustym `MusicLocation`, późniejsza nadpisuje; inaczej `MusicLocation` środowiska o
  największym udziale; domyślnie `Myrtana`.
- Pora (`gCClock_PS::OnProcess` 0x100d6d40, przy zmianie): godzina < 6 Night, 6–7 Dawn, 8–19 Day, 20–21 Dusk,
  ≥ 22 Night.
- Stan domyślny (`g_strDefaultMusic*`): lokacja `myrtana`, sytuacja `explore`, pora `day`, wariant `00`.
- Skrypt: `HandleMusicSituation` (Script_Game 0x100b4070) – zob. `docs/walka.md`.

**Sekwencer.**

- `Trigger` 0x100febd0:
  - bez stop: gdy główny kanał gra i stan już pasuje (`IsInState`: każde niepuste pole równe, bez wielkości liter) –
    nic;
  - ze stop: gdy nic nie gra – nic;
  - gdy czeka na początek (+0x45) – nic;
  - po utworze, który czekał na początek (+0x46), czas = 3;
  - potem `ExecuteTrigger`, `ApplyState` (niepuste pola do stanu).
- `ExecuteTrigger` 0x100fec60:
  - fragment `FindFragment`; ten sam co grający i są zdarzenia → usunięcie zdarzeń i `TriggerFollow`;
  - nic nie gra → fragment od razu od 0;
  - inaczej:
    - wyjście starego fragmentu według czasu (`FindNextExit`: pierwszy punkt typu 0/3 po bieżącej chwili, dla czasu 2
      tylko priorytetowe; czas 3: ostatni typu 0/3);
    - wejście nowego według pozycji (0: pierwsze wejście typu 1/3, 2: pętla typu 2, 3: losowe 1/3);
    - przejście `FindTransition`, rozkład w czasie FUN_100ff1f0 i dwa zdarzenia (przejście, fragment).
- `FindFragment` 0x100fdfd0:
  - puste pola ze stanu, wszystkie pasujące fragmenty;
  - wybór z sekwencją 0: pierwszy niewybrany, oznaczony; wszystkie wybrane → zerowanie i od nowa;
  - brak → zastępstwa FUN_100fda80 po kolei: wariant `00`, pora `day`, lokacja `myrtana`, sytuacja `explore`.
- `FindTransition` 0x100fe150:
  - tryb 1: złącza wejścia nowego i wyjścia starego; tryb 2: z wyzwalacza; tryb 3: po nazwie;
  - brak albo tryb 0: złącza 666/666;
  - pasuje, gdy `(a==0 || in==0 || in==a) && (b==0 || out==0 || out==b)`.
  - Gdy czas ≠ 0, a rozkład nie wychodzi, `FindFallback` 0x100fe290 szuka późniejszego wyjścia, którego złącze nadal
    pasuje.
- Rozkład FUN_100ff1f0. Oznaczenia: X wyjście, E wejście, T `Offset` przejścia, cur – chwila głównego kanału.
  - Z przejściem, gdy cur+T ≤ X:
    - przejście od X−T;
    - fragment od X−T z przesunięciem E−T (gdy T ≤ E), inaczej od X−E z przesunięciem 0.
  - Z przejściem, gdy cur+T > X: wszystko od cur (wynik 1).
  - Wyciszanie: wejścia, gdy pierwsze wejście < E; wyjścia, gdy X < ostatnie wyjście.
  - Bez przejścia: fragment od X−E bez wyciszania (wynik 2).
- `StartDueEvents` 0x100fe920:
  - jedno zdarzenie na klatkę, gdy główny kanał doszedł do jego chwili (nic nie gra: od razu);
  - zdarzenie niepasujące już do stanu – usunięte.
  - Fragment: na drugim kanale od przesunięcia, głośność = `Volume`; zamiana kanałów, usunięcie zdarzeń,
    `TriggerFollow`.
  - Przejście: od `LeadInEnd` na kanale przejść.
- `TriggerFollow` 0x100ff040: wariant = `NextVariation`, czas 3 (ostatnie wyjście), pozycja 0 (ten sam wariant: 2),
  tryb 0. Dzięki temu muzyka gra bez przerw.
- `UpdateChannels` 0x100fdf40:
  - w trakcie przejścia głośność starego = `Volume` × `CalcSrcVolume` (1 do `FadeOutBegin`, liniowo do 0 przy
    `FadeOutEnd`), nowego × `CalcDstVolume` (0 do `FadeInBegin`, liniowo do 1 przy `FadeInEnd`);
  - po końcu przejścia stary kanał i przejście stop.
- Strumienie (`gCMusicFragment::CreateSound` 0x100f2530, `gCMusicTransition::CreateSound` 0x100f7960): tryb FMOD
  przekazywany wprost (`eCAudioSound::Create` 0x10055f60) – fragment 0xc9 = `LOOP_OFF|2D|SOFTWARE|CREATESTREAM`,
  przejście 0xc8 (bez pętli). Fragment sam się nie zapętla: pętlę daje tylko zdarzenie `TriggerFollow`.
  `gCMusicChannel::QueueFragment` 0x100fc140 startuje go wstrzymanego (`Play(-1, true, …)`), `SetVolume(Volume)`,
  `SetPosition(przesunięcie)`; `StartNextStream` 0x100fc3c0 zatrzymuje poprzedni strumień kanału i wznawia nowy.
- **Gubiona pętla (Fix 1176).** `Trigger` woła `ExecuteTrigger` przed `ApplyState`, więc zdarzenia z ponownego
  `TriggerFollow` (gałąź „następny fragment już gra”, np. vistapoint/fight → zastępstwo `myrtana_fight`) dostają stan
  sprzed wyzwalacza. `StartDueEvents` usuwa je jako nieaktualne, kolejka pustoszeje, fragment dogrywa do końca pliku
  i po nim wyzwalacz lokacji zaczyna go od 0. Gra robi tak samo; port **(nasze)** wpisuje tym zdarzeniom nowy stan,
  a gdy po usunięciu nieaktualnego zdarzenia kolejka jest pusta, a fragment gra – ponawia jego `TriggerFollow`.
- Menu (`Game.dll` FUN_100905e0, główne menu): przy otwarciu `EnableAutoUpdate(false)` (bez lokacji z pogody); bez
  świata (`gCSession` +0x1c == 0) `SetLocation("myrtana")` + `SetSituation("title")` (tryb 1, czas 1, pozycja 0);
  przy zamknięciu bez świata `SetSituation("explore")`, auto-aktualizacja z powrotem. `gCHUDMenu::Mute` 0x1009ea50
  wycisza grupy kanałów 1, 3, 4 (muzyka to grupa 2 – gra dalej). Muzykę (grupa 2) wyciszają tylko strony 0xb/0xc
  (FUN_1008cf00, FUN_1008ebf0). Port gra w menu przed grą własną pętlę pliku `myrtana_title_day_01` (nie przez sekwencer).
- **Wczytywanie zapisu i nowa gra (Fix 1687, odczyt).** `gCHUDFileManager::LoadGame` (0x100a9a10) i `NewGame` (0x100a9740)
  nie zatrzymują ani nie zerują sekwencera: `gCMusicSequencer::Invalidate` / `Destroy` nie są tam wołane, `gCSession::Stop`
  (0x101741c0) muzyki nie dotyka. Na czas ładowania świat (+200) dostaje funkcję 0x100a9560 (pasek postępu), która za
  każdym razem woła `StartDueEvents` i `UpdateChannels` – utwór gra dalej, ze swoją pętlą i zaczętym przejściem. Nowych
  wyzwalaczy nie ma, bo skrypty stoją. Po wczytaniu `HandleMusicSituation` (0x100b4070) prosi o `Explore`, gdy nikt w 30 m
  nie walczy z bohaterem: tryb 1, czas 1 (najbliższe wyjście) – muzyka walki dogrywa do wyjścia i ścisza się według
  `FadeOutBegin`–`FadeOutEnd` przejścia. Port: bez `reset()` i bez zapętlania jednego utworu na ekranie ładowania;
  log `music: loaded - the sequencer goes on from …`.
- **Start z ciszy (Fix 1689).** Gdy główny kanał nie gra, `ExecuteTrigger` (0x100fec60) kolejkuje fragment od 0 ms, a nie od
  wejścia; pierwsze wejścia utworów leżą ok. 10 s w pliku. W grze sekwencer gra od menu, więc walka zawsze trafia na
  `E − T` (wejście minus punkt zgrania przejścia). Port przejmuje muzykę tytułową z pliku do sekwencera
  (`takeOverTitle`, log `the title goes on in the sequencer from …`); **nasze**: wyzwalacz „od razu” (czas 0) z ciszy też zaczyna od `E − T`.
- Po zwycięstwie (`WaitBegin`, +0x45/+0x46) gra nie przyjmuje wyzwalaczy do startu utworu, a następny wykonuje na jego ostatnim
  wyjściu – walka zaraz po uwolnieniu miasta zmienia muzykę dopiero, gdy utwór zwycięstwa się skończy (odczyt 0x100febd0).
- Pozycja stref pogody: `eCWeatherAdmin::SetPlayerPosition` 0x1028c390 z `gCCameraAI_PS::OnProcess` (pozycja
  bohatera), inaczej kamera aplikacji. Udział strefy do progu 0,5 liczony po przycięciu do 1 − suma (Fix 1178).


## Interpreter: strony HUD i poprzedni tryb ruchu (Fix 947)

- `GUI2::GetActivePage` (`Script.dll` 0x1001bd80, `?GetActivePage@GUI2@@QAE?AW4gEGamePage@@XZ`, thiscall bez argumentów,
  wynik w EAX) woła `gCGUIManager::GetActivePage` (`Game.dll` 0x1007b490): strona menu otwarta → 0x11, inaczej strona
  (`gEGamePage`, tabela w `docs/walka.md`), brak → -1; bez sesji -1.
- `GUI2::IsAnyPageOpen` (0x1001bdb0, `?IsAnyPageOpen@GUI2@@QAE_NXZ`) → `gCGUIManager::IsAnyPageOpen` (0x1007b4c0): menu albo
  strona ≠ -1; bez sesji `false`. Port: `Host::activePage` = `Viewer::gamePage()`; bez tej funkcji hosta oba importy
  zostają niedowiązane (skrypty zgłaszają je jako brakujące, nie dostają zmyślonej odpowiedzi).
- `PSCharacterMovement::GetLastMovementMode` (`Script.dll` 0x10002f90, bez komponentu 0) → `gCCharacterMovement_PS` 0x100e7fb0:
  pole +0x104, które `SetMovementMode` (0x100e7630) wypełnia starym trybem (+0x100) przy zmianie. Port: `Viewer::trackMoveMode`
  (bohater); ludzie 0 (port nie ma ich trybu).
- Test: `x86check <Script_Game.dll>` (wiązania, `GetActivePage`/`IsAnyPageOpen` z `X86_PAGE`, `PlayerOpenInventory` czyta stronę).

## Interpreter: stosy ekwipunku bohatera (Fix 951)

- `gCInventory_PS` (`Game.dll`): stosy w tablicy (+0x30/+0x34); stos: slot `gESlot` (+0x38, 0 brak), ilość (+0x3c), skrót klawisza (+0x44),
  tryb generowany/handlowy (+0x50). `PSInventory` (`Script.dll` 0x10006480…): `GetAmount`, `GetSlotFromStack`, `IsGenerated` (+0x50 ≠ 0),
  `IsStackMerchandise` (+0x50 == 2), `GetQuality` (`GetCombinedQuality`), `GetTemplate` (Template zwracany przez wskaźnik wyniku),
  `FindStackIndex(slot)` (pierwszy stos z tym slotem, -1), `FindStackIndexByQuickSlot` (skrót ≥ 0, -1).
- `FindStackIndex(Template, po, bez noszonych)` (0x10006c20 → `FUN_100c3ac0`): pierwszy stos tego szablonu o indeksie > `po` (-1: od początku);
  z flagą pomijane stosy w slocie.
- Port: `Host::heroStackCount/heroStack` = torba `Viewer::inventory` (jeden stos na nazwę), slot noszonego 1/2/17, klawisz `(miejsce+1)%10`.
  Indeks ≥ `ScriptDll::kLegacyStack` (0x7000) to dawny model „slot jako stos” (broń ciosu spoza torby). Uchwyt stosu bohatera 0xB3000000|indeks.
- Test: `x86check <DLL>` (sekcja `stacks:`).
- Zmiany (Fix 952): `DeleteItems(stos, n)` (`PSInventory` 0x10006b10 → `gCInventory_PS` 0xb5ea0 → `FUN_100c38e0`): zły indeks / n < 1 / n większe niż stos →
  false; stos stały (permanent) bez zmian (true); n równe stosowi usuwa go tylko gdy `IsDisposable` (slot +0x38 == 0), inaczej false; klawisz szybkiego slotu
  czyszczony, gdy stos znika. `CreateItems(szablon, jakość, n)` (0x10006ce0 → `FUN_100c3700`): stos tego samego szablonu, jakości i typu dostaje przedmioty,
  inaczej nowy; -1 dla nieprawidłowego szablonu lub n < 1. `DeleteStack` (0xb5e90 → `FUN_100c3c20`), `SetAmount` (0xb5b40, 0 = usuń stos).

## Interpreter: otwieranie stron (Fix 953)

- `GUI2::Open<Page>` / `ClosePage` (`Script.dll` → `gCGUIManager`): strony `gEGamePage` 7 Inventory, 4 Skills, 5 Spells, 6 Quests, 1 Map, 2 Book, 3 Letter, 0 = zamknięcie.
  Skrypty `PS_HUD` wołają je po bramce i przełączeniu (`PlayerOpen<Page>`). Port: `Host::openPage(strona, stos)` = `Viewer::openGamePage`; księga/list/mapa
  z uchwytu stosu 0xB3 zaznacza ten przedmiot w zakładce dokumentów (Map → zakładka Map). Wynik: czy strona się otworzyła (ClosePage: czy jakaś była otwarta).


## Zapis gry z PC (`.g3savcpx` / `.g3savcpxdat`, Fix 986)

Community Patch zapisuje parę plików: `<nazwa>.g3savcpx` (nagłówek `GENOMESG`: nazwa zapisu, świat `G3_World_01`,
data, obrazek `G3IMG`) i `<nazwa>.g3savcpxdat` (świat). Gra bez patcha: `.g3savcp` / `.g3savcpdat`. `Game.dll`
sprawdza w `gCWorld::gCSaveGameHeader::Read`, czy zapis zrobiono wersją NORMAL czy EXTENDED patcha.

Plik świata: `GENOMFLE`, u32 rozmiar po rozpakowaniu, u16, u16, strumień zlib. Po rozpakowaniu (ok. 40 MB):
u16 1, u32 przesunięcie tablicy napisów, dynamiczna warstwa świata, a pod przesunięciem u8 1, u32 liczba, napisy
(u16 długość + znaki). Dane jak w `.lrentdat`: bloki właściwości (u16 0x1E, u32 liczba, potem u16 nazwa, u16 typ
– indeksy tablicy – u16 0x1E, u32 rozmiar, dane), przed blokami encji dwie macierze 4×4 (świat, lokalna).

Co port czyta (`src/g3/pcsave.cpp`):
- bohater: blok `gCNPC_PS` z `Voice` = `Player`; `Level`, `LastSpell`; jego miejsce: dwie macierze przed nim;
- po nim jego `gCInventory_PS`: stosy (`Amount`, `QuickSlot`, `Learned`, `Template` – eCTemplateEntityProxy
  `01 00 01` + GUID, `Slot` – gESlot: 0 None, 1 RightHand, 2 LeftHand, 3 EquipLeftHand, 4 Beard, 5 BackLeft,
  6 BackRight, 7 Bow, 8 Crossbow, 9 Armor, 10 Belt, 11 Amulet, 12 Ring1, 13 Ring2, 14 Ammo, 15 Hair, 16 Head,
  17 Body, 18 Helmet), `gCInventorySlot` (`Template`, `Item`, `Slot`), atrybuty `gCAttribute` (`Tag`, `Modifier`,
  `Value`) i `gCStat` (z `BaseMaximum`, `MaximumModifier`); koniec na `gCDialog_PS` (`TalkedToPlayer`);
- zadania: blok z jedną właściwością `Quests` (gCQuestManager_PS), w nim bloki `gCQuest_PS` (`Name`, `Status` –
  gEQuestStatus: 0 Open, 1 Running, 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost, 7 Won).

Nie znalezione jeszcze: doświadczenie i punkty nauki, godzina i dzień, odbyte rozmowy, stan świata.

### Co gra zapisuje (odczyt z `Engine.dll` / `Game.dll`, Fix 1647)

`gCWorld::SaveGameWorld` (`Game.dll` 0x1019c6b0) tworzy oba pliki, warstwy dynamiczne zapisuje
`eCEntityDynamicContext::WriteSaveGame` (`Engine.dll` 0x1021d460; odczyt `ReadSaveGame` 0x1021d850):

1. encje z plików świata: liczba, potem dla każdej GUID, rozmiar, krótki zapis `eCDynamicEntity::WriteSaveGame`. Przy
   odczycie szukana po GUID; nieznana jest pomijana („entity not found”);
2. encje powstałe w grze: liczba, GUID rodzica, GUID własny, rozmiar, cała encja. Usunięte nie są zapisywane.

`eCDynamicEntity::WriteSaveGame` (0x10229a70): u16 0x53; bool „położenie zmienione” – gdy tak, obie macierze (lokalna i
świata, czyli pełne położenie i obrót), 3 pudełka i 2 kule granic; u8 liczba klas właściwości, każda: u16 wersja, u8
typ, u32 rozmiar, dane. Bez zmiany położenia encja zostaje tam, gdzie ma ją plik świata.

Które klasy – `GetSaveGameRelevance`: 0 pominięta, 1 własny krótki zapis (`WriteSaveGame` klasy), 2 cała.

| Zapis | Klasy |
|---|---|
| 0 | domyślnie wszystkie, m.in. `gCCharacterMovement_PS`, `gCAnchor_PS`, `gCAIZone_PS`, `gCTouchDamage_PS` |
| 1 | `gCClock`, `gCDamageReceiver`, `gCInfoManager`, `gCInteraction`, `gCLock`, `gCNPC`, `gCNavigation`, `gCPlayerMemory`, `gCScriptRoutine`, `gCStatistics`, `eCCollisionShape` |
| 2 | `gCArena`, `gCDialog`, `gCDoor`, `gCEnclave`, `gCInventory`, `gCItem`, `gCMover`, `gCParty`, `gCQuestManager`, `gCSectorPersistence`, `eCForceField`, `eCLinkContainer`, `eCTrigger`, `eCVisualAnimation` |

Krótkie zapisy (kolejność pól):

- `gCDamageReceiver_PS` (0x1003b8e0): `HitPoints`, `HitPointsMax`, `StaminaPoints`, `StaminaPointsMax`, `ManaPoints`, `ManaPointsMax`;
- `gCNPC_PS` (0x10144e90): `Level`, `LevelMax`, `PoliticalAlignment`, `Class`, `Type`, `Enclave`, `AttitudeToPlayer`,
  `LastPlayerCrime`, `AttackReason`, `LastPlayerAR`, `LastFightAgainstPlayer`, `LastFightTimestamp`, `LastDistToTarget`,
  `DefeatedByPlayer`, `Ransacked`, `Discovered`, `LastFightComment`, encje `CurrentTarget`, `CurrentAttacker`,
  `AlternativeTarget`, `LastAttacker`, `CombatState`, `GuardStatus`, `LastDistToGuardPoint`, `StatusEffects` i ich
  czasy (`TimeStampFrozen` … `TimeStampTransformed`), `Immortal`;
- `gCNavigation_PS` (0x1010ddb0): `StartPosition`, `WorkingPoint`, `RelaxingPoint`, `SleepingPoint`, `Routine`, encje
  celu i stref, `LastUseableNavigationPosition` ze strefą;
- `gCScriptRoutine_PS` (0x10164aa0): `Routine`, `CurrentTask`, `TaskTime`, `TaskPosition`, `LastTask`, `CurrentState`,
  `AniState`, `Action`, `AmbientAction`, `AIMode`. Czasu i kroku stanu (`StateTime`, `StatePosition`) nie ma:
  `GameReset` (0x101641b0) zeruje je i zaczyna zapisany stan od początku;
- `gCInteraction_PS` (0x101b1210): `Owner`, `User`, `UsedByPlayer`, `UseFunc`, `EnterROIScript`, `ExitROIScript`;
- `gCPlayerMemory_PS` (0x1014e740): m.in. `PlayerKnows`, zdarzenia, przestępstwa i sława według stronnictw, `XP`,
  `LPAttribs`, `LPPerks`, `Chapter`, atrybuty;
- `gCClock_PS` (0x100d6cb0): pięć liczb czasu i mnożnik; `gCInventory_PS` (0x100b3630): `GeneratedPlunder`, `GeneratedTrade`.

Zapis portu (`Viewer::saveGame`, tekstowy) ma od Fix 1647 linie `npcstate=1` i `npc=<numer> <x y z> <zwrot> <życie>
<życie max> <flagi> <LastFightAgainstPlayer> <trucizna> <PoliticalAlignment> <Type> <encja>` dla żywych, którzy się
zmienili. Flagi (nasze): 1 nastawienie inne niż na początku, 2 wrogi, 4 walka nie na śmierć, 8 wrogi tylko bohaterowi, 16 choroba,
32 przeszukany.
Od Fix 1788–1792 także: `hands=<broń wyjęta> <kij w lewej> <chód> <skradanie>`, `torch=<przedmiot>`, `rune=<przedmiot>`, `quality=<flagi>
<przedmiot>`, `disarmed=<numer> <id przedmiotu> <nazwa>`, `attackreason=<gEAttackReason> <numer> <encja>`, `townside=<strona> <miasto>`,
`townswitched=<0/1> <miasto>`, `script=<właściwość>@<klasa> <4 bajty> <numer> <encja>` (`@hero`: bohater).
Od Fix 1793–1797 także: `goods=<numer> <encja>⇥<ile> <przedmiot>…` (handlarz z wylosowanym towarem), `arenafight=<faza: 1 czeka, 2 walczy,
4 kończy> <numer> <encja>`, w `body=` na końcu `<zabity od tyłu> <zabity leżąc: -1, 0..2>`, w `herostatus=` po chorobie `<podpalenie s>
<zamrożenie s> <mokry: wysokość, ilość, woda>` oraz `npcdoes=<numer> <encja>⇥<co>=<wartości>…` z polami: `foe=<gEAttackReason> <numer> <encja>`,
`hero=1` (walczy z bohaterem), `stamina=`, `warned=<s>` (drugi cios po ostrzeżeniu), `flee=<odwrót z Ardei> <przed kim>`, `ransack=<kogo>`,
`watch=<arena> <kogo>`, `watch2=<kogo>`, `zone=<stan 1..6, 8> <TaskPosition> <TaskTime> <poza strefą> <siedzi>`, `potions=`, `ammo=`, `burn=<s>`,
`freeze=<s> <rodzaj>`, `spell=<1 sen, 2 ogłuszenie, 3 hipnoza> <s>`; `@hero` bohater, `@none` nikt. Od Fix 1800–1801 także `target=<kogo>`
(cel bez osobnego powodu), a dla istot z linii `summon=` / `infospawn=` `mood=<wrogi> <nie na śmierć> <tylko bohater> <LastFightAgainstPlayer>
<trucizna>`, `owner=<kto przywołał>`, `waits=1`; ich kluczem zamiast `<numer> <encja>` jest `+<kolejność w zapisie> <encja>` (też w `script=` i
`attackreason=`). Od Fix 1799 `shot=` (pocisk w locie albo wbity: nazwa, miejsce, prędkość, kierunek, czas, flagi 1 czar, 2 wbity, 4 perk, 8
`PathStyle` 3, 16 cichy efekt, mnożnik, obrażenia, typ, `UseType`, jakość, mana, kto, za kim, w kim, miejsce na ciele, skrypt i efekty) oraz `cloud=`
(stan `ZS_*`, szablon, miejsce, czas, następny takt, długość, pierścień fali, trafienia, mana, perk, mnożnik, cichy, kto, efekt). Many postaci nie ma: `GetMana` (0x10035d40)
daje NPC zawsze 1000.
`gCWorld::LoadGameWorld` (0x1019d170): wyłącza wszystkie warstwy dynamiczne, wczytuje je od nowa, usuwa encje z listy usuniętych i dopiero
czyta zapisane encje – nic z poprzedniej rozgrywki nie zostaje.

Zapisany stan `ZS_*` zaczyna się od początku, jak po `GameReset` (Fix 1795). Postać bez takiego stanu zaczyna rutynę według godziny od
miejsca, gdzie stała.

### Interpreter: właściwości zapisywane tylko przez skrypty (Fix 997)

Importy `??4Property…` (zapis) bez własnej obsługi w porcie są zapisywane w logu (`change`). Jeśli DLL importuje też getter
`??BProperty…` tej samej właściwości (klasa + nazwa), getter oddaje ostatnią wartość zapisaną przez skrypt dla tej encji
(≤ 4 bajty: float `M`, bool `_N`, liczby `K/J/H/I`, wyliczenia `W4`, w getterze `?AW4` – rozpoznawane od Fix 1798); przed zapisem 0; przebieg na sucho nic nie zapamiętuje.
Właściwości z własną obsługą (życie, stan walki, `LastFightTimestamp` itd.) mają pierwszeństwo. Stany `ZS_*` / `PS_*` pozostają
natywne w porcie (nie biegną w interpreterze), więc ich `GetStateTime` / `GetTaskTime` nie są podpinane bez stanu silnika.

## Postać NPC jako zestaw części (Fix 1059–1060)

Postać w `*.lrentdat` to encja główna (jej `eCVisualAnimation_PS` ma `ResourceFilePath` = szkielet, np.
`G3_Hero_Skeleton.FXA`) i jej części trzymane przy początku układu (0,0,0): ciało (`G3_Hero_Body_*.FXA`), głowa
(encja `Head_<typ>_<nr>_S<k>`), włosy, broda. Ciało i głowa mają własne `eCVisualAnimation_PS`:

- `ResourceFilePath` – plik aktora (`G3_Head_Hero_Myrtana_04.FXA`);
- `FacialAnimFilePath` – głowa z kośćmi twarzy (`G3_Head_Hero_Myrtana_Animated_04.FXA`), u ciała pusta;
- `MaterialSwitch` – wariant obrazków `_S1.._Sn` (indeks 0 = `_S1`, `eCColorSrcSampler::SetSwitch` 0x1026a150).

`eCVisualAnimationFactory::AddBodyPart` (Engine.dll 0x1003a270) dokłada aktora części do aktora postaci
(0x102e4b00 → 0x102e4b50): węzeł o nazwie już obecnej zostaje z postaci, nowe są dopisywane pod rodzica. Głowa z
kośćmi twarzy wchodzi zamiast zwykłej tylko na czas animacji twarzy (`StartFacialAnimation` 0x1003a780,
`StopFacialAnimation` 0x1003a8d0).

W `sysdyn_*.lrentdat` (postacie fabularne) części są dziećmi postaci: macierz lokalna (druga) przy początku układu, macierz
świata (pierwsza, `eCEntity::ReadV63` 0x10225a76) – przy postaci. Przy początku układu leżą tam też całe postacie trzymane
poza światem, razem z własnymi częściami; ich macierz świata jest gdzie indziej. Port bierze część tylko wtedy, gdy jej
macierz świata jest do 300 cm od postaci na każdej osi (Fix 1368, `[zgad]`: drzewo `eCNode` nie jest czytane).

## Archiwa modów (Fix 1116)

`.mod` (i łatki `.m00`…) mają ten sam format co `.pak`. Port dokłada je po wszystkich archiwach gry, więc plik moda
zastępuje plik gry o tej samej nazwie. Kolejność `.pak` → `.p00…` → `.mod` → `.m00…` przyjęta [zgad: kolejność silnika
dla modów nieodczytana]. Gdy mod podmienia `Script_Game.dll`, port czyta DLL gracza – adresy funkcji wpisane w port
(z oryginalnej wersji) mogą wtedy wskazywać inne funkcje: do sprawdzenia w logu (`scriptdll: …`). Od Fix 1212
skrypty idą po nazwach, a stałe i dane są szukane po kodzie (sekcja „Wersje `Script_Game.dll`”).

## Wersje `Script_Game.dll` (Fix 1212)

Port powstał na `Script_Game.dll` 1 265 664 B (FileVersion 1.75.20108.14, Community Patch / Enhanced Edition) –
**wersja wzorcowa**. Wszystkie adresy w kodzie, `docs/walka.md` i `src/gamescript_index.inc` są z niej. Sprawdzone
też dwie kompilacje 1.60 (FileVersion 1.60.25931.29): 2 457 600 B (styczeń 2008, wersja testera) i 2 568 192 B
(wrzesień 2008). W obu skrypty leżą pod innymi adresami, a kod woła funkcje przez tablicę skoków (`jmp rel32`) –
adres ze skanu nazw to wtedy taki skok, a `ScriptDll::followThunk` przechodzi do treści.

Jak port znajduje elementy (`ScriptDll::checkVersion`, `src/gamedll.cpp`):

- **(A) skrypty z nazwą** (rejestracja z `.\Script\…cpp`): mapa nazwa → adres ze skanu wczytanej DLL. Wszystkie
  wywołania skryptów idą po nazwie, także te, które wcześniej szły po adresie: `AssessActivePerception` (0x100295f0),
  `AssessPlayerZone` (0x1002fca0), `AssessTarget` (0x10031470), `GetPoliticalAttitude` (0x1000f620, wołany w
  `NotifyEnclave`). Wersja jest wzorcowa, gdy ma 1 265 664 B i każda nazwa wypada pod adresem z indeksu. Tylko w niej
  nazwa, której skan by nie znalazł, dostaje adres z indeksu. Skrypt, którego w DLL nie ma, nie jest wołany; log
  podaje to raz: `scriptdll: <nazwa> not in this Script_Game.dll`. Polecenie `trace 0xADRES` działa tylko w wersji wzorcowej.
- **(B) funkcje pomocnicze i dane:**
  - `rand` z biblioteki C: wzorzec kodu (LCG 214013 / 2531011), jak od Fix 643. Jedno trafienie w każdej wersji.
  - Pobieranie nazwy klasy (`FUN_10001280` i podobne): od Fix 704 szukane po kodzie (wywołanie
    `bCClassNameBase::UnMangle` tuż po `mov eax,[flagi]` na początku funkcji). W 1.75 są 4 takie funkcje, w 1.60
    135 / 157. Wszystkie mają ten sam kształt i każda jest celem wywołania, więc wzorzec jest jednoznaczny.
  - Tablica przerw między kwestiami SVM (`ScriptDll::svmPause`; w 1.75 tablica 15 liczb `float` pod 0x1011957c):
    1.75 – `OnInit` zeruje jej 15 słów jedno po drugim, a funkcja przerw wołana z `ZS_Attack` (`FUN_1000bc20`)
    czyta ją po indeksie. W 1.60 tablica jest osobnym obiektem w `.data`: `ZS_Attack` podaje go funkcji przerw w `ecx`
    (`mov ecx, obiekt`), ta czyta `[edi+esi*4]` i trzyma stałą przerwy 0x101075d0, a `OnInit` przekazuje ten sam
    adres funkcji, która go przygotowuje. Port przyjmuje obiekt tylko przy jednym kandydacie. Gdy tablicy nie ma,
    port liczy przerwy we własnej tablicy (kwestie skryptów i portu nie dzielą wtedy przerwy). Przypisanie rodzajów
    do przerw jest w 1.60 takie samo: 1, 4, 11 / 3, 5, 6, 8–10, 13 / 7, 14 / 12.
- **Stałe** (`ScriptDll::constant`, 46 adresów z tabeli `kConsts`): każda ma adres w 1.75, typ (`float`/`double`),
  wartość z 1.75 i skrypty, które jej używają (z dekompilacji; przy funkcji `FUN_` są to skrypty, które ją wołają).
  W innej wersji port szuka w kodzie tych skryptów, a potem funkcji przez nie wołanych, adresu poza `.text` z tą samą
  wartością. W 1.60 stałe 600 i 700 są ładowane jako liczby całkowite (`fild`), więc port bierze je też w tej postaci.
  Nie znalazł – wartość z 1.75 (w logu w `missing`). Port nigdy nie czyta adresu z 1.75 w innej wersji: wersja testera
  miała tam 0xCDCDCDCD. Gdy port pyta o drugą szerokość (najpierw `double`, potem `float`), dostaje „nie liczbę”
  i sprawdza drugą.

Różnice 1.60 względem 1.75 znalezione tym sposobem (opis, bez kodu):

- Brakuje 44 skryptów (2 457 600 B) / 41 (2 568 192 B), m.in. `ZS_Stunned*`, `ZS_Evade*` (tylko w 2 457 600 B),
  `ZS_Attack_Sprint` / `_TurnLeft` / `_TurnRight` / `_ChangePosition` / `_Arena_End`, `OnAttack_Positioning`,
  `OnAttack_Turn`, `ZS_FollowNPC*`, `ZS_TravelToDestination*`, `ZS_MagicHypnosis*`, `ZS_Mist_NoAggro*`,
  `MagicHypnosis`, `MagicSpeedUp`, `MagicKeepStamina`, `MagicStun`, `MagicSummon*`, `PS_Magic_QuickCast`,
  `ZS_ReactToZone` (tylko w 2 457 600 B). Są za to skrypty testowe i starsze (`ZS_Hunt`, `ZS_InspectBody`, `ZS_Burn`,
  `AssessBody`, `AssessDoor`, `TA_TestRoutine_*`, …).
- `OnAttack_GoBack` porównuje z inną liczbą (0,1 zamiast 0,4 w 0x10107450). `MagicBloodlust` porównuje z liczbą
  `float` 1000 zamiast `double` 10⁶ (0x10107680) – znaczenie (odległość czy jej kwadrat) nieodczytane. `FAI_Active`
  jest zbudowany inaczej: nie ma marginesów 25 / 75 / 150 (0x101076b0, 0x101073e0, 0x10107560), są inne odległości.
  Głębokość wody gaszącej płonącego (0x101073e0, `OnTick`) nieznaleziona. Port używa dla nich wartości z 1.75.
- Przebieg na sucho (`x86check`): 1.75 – 866 z 874 skryptów do końca; 1.60 – 862 z 874 i 868 z 880.
  `AssessActivePerception` dochodzi do końca w obu wersjach.

Sprawdzanie wersji bez gry: `x86check <Script_Game.dll> --version` (cel `x86check` w CMake, uruchamiany ręcznie,
nie w `ctest`). Wypisuje linię na każdą stałą (gdzie znaleziona albo „not found”), tablicę SVM, skrypty z indeksu,
których ta wersja nie ma, oraz skrypty wołane przez port po nazwie. Wynik dla 1.75: 874/874 skryptów pod adresami
z indeksu, 3/3 funkcji pomocniczych, 46/46 stałych pod adresami z 1.75.

### Warunek `ConditionOwnerNearEntity` (Fix 1529)

`gCInfo_PS::AreConditionsFulfilled` (`Game.dll` 0x101c3370): gdy `ConditionOwnerNearEntity` nie jest pusty, a `GetDistOwnerToEntity` (0x101c2f10) > 500.0 (double 0x10308328), rozmowa jest zamknięta. `GetDistOwnerToEntity`: właściciel i encja przez `eCSceneAdmin::GetEntityByName`; odległość `eCEntity::GetDistanceToEntity` × 0,25 (float 0x10308284), gdy encja ma `gCNPC_PS` (typ zestawu 0x1e), inaczej × 1,0; brak którejś encji: 99999.0 (0x10308280). Encje są szukane po nazwie (`GetEntityByName`); `PC_Hero` to gracz tam, gdzie stoi, a odległość do osoby liczy się × 0,25 (czyli 20 m). Port brał do Fix 1691 `PC_Hero` z pliku świata, czyli miejsce startu gry.

## Kształt kolizji w szablonie (Fix 1666)

`eCCollisionShape` w `eCCollisionShape_PS` pliku `.tple` / `.lrentdat` (`eCCollisionShape_PS::Read` `Engine.dll` 0x1017fde0:
u16 wersja, u32 liczba kształtów; każdy `eCCollisionShape::Read` 0x1018bd30). Po bloku właściwości (`ShapeType`
`eECollisionShapeType`, `Group` `eEShapeGroup`, `Material`…):

- u16 `FileVersion` (74 w prawie wszystkich),
- 1 / 6 (siatka): bCString nazwy, od wersji 32 u16 numer zasobu,
- 3 pudełko `bCOrientedBox`: środek (3 float), połowy boków (3), macierz (9),
- 4 kapsuła `bCCapsule`: długość walca, promień, macierz (9; wiersz 1 = oś), środek (3),
- 5 kula `bCSphere`: promień, środek,
- 7 punkt `bCVector`,
- potem `bCObjectRefBase::Read`, od wersji 34 granice (`bCBox`), od 61 ostatnie położenie (`bCVector`) – port ich nie czyta.

Kolejność pól w strumieniu jest wzięta z układu w pamięci i ze starszych wersji (`SharedBase.dll`, gdzie jest zapis tych klas,
nie mamy); `g3::templateShapes` sprawdza, czy macierz jest obrotem, a kształt niezrozumiany wypisuje w logu.

## Ognik (`Union_Ognik.vdf`, dodatek do Gothic 1/2)

Nie jest to plik Gothic 3; opis służy opcji „Ognik” portu (Fix 1643–1645). Adresy: `UNION_WISP_H.DLL`, część dla Gothic 2 NK.

- Postać `OgnikKing` („Płomyk”), model `OGNIKKING_G2` z jedną kością BIP01, jej środek ciała 135,95 cm nad ziemią. Ruch postoju `S_FISTRUN`: 50 klatek po 25/s, kość między 64 a 87 cm nad ziemią.
- `OGNIKKING` (PFX): 200/s, `SPHERE` 15, `dirMode NONE`, życie 500 ±100 ms, 50 × 50 → ×0,001, biały, `ADD`, alfa 0 → 255 (z ini DLL), `AURA.TGA`. `LIGHTSTAR_WISP` (przy znalezionej rzeczy): 25/s przez 3 s, `POINT`, kierunek losowy 0,01 cm/ms, życie 2000 ±100 ms, 1 × 15 → ×20, `VELO3D`, biały, `ADD`, alfa 255 → 0, `GROUNDFOG.TGA`.
- Co klatkę (0x10010f50): szukanie co 250 ms w 2000 cm od ognika (0x10010120) – przedmioty dozwolone opcjami i widoczne, ciała martwe albo nieprzytomne z czymś nienoszonym, brane bliższe z obu; lot (0x10010400) krokiem ms × 0,9036144 (0x100171a0), gdy dalej niż 50 cm od rzeczy (0x100171a4) albo 200 cm od bohatera (0x100171a8); krok krótszy niż połowa liczy się jako postój; zabranie (0x10010590) od 200 cm.
- Wolna linia (0x7418e0) jest pytana z samym przedmiotem jako argumentem; to, że pomija jego własną bryłę, jest **[zgad]** (kod `Gothic2.exe` nieczytany). Port: trafienie w promień modelu przedmiotu liczy się jak on sam (Fix 1685).
- Powrót 200 cm za bohatera (0x10010d90): dalej niż 3500 cm (0x100171b0) albo 2000 ms postoju.
- Napisy: 0x1000fb20 (prawa krawędź 0x1f38 z 0x2000, środek wysokości) „Szukanie.” / „Coś znaleziono!”; 0x1000fa00 „nazwa: przedmiot xN”.
- Port (Fix 1713, nasze): opcja pomieszczeń nazywa się „Kradnie (domy, cudze)”; wyłączona zostawia to, co `World::ownedPlace` uzna za cudze (strefy `gCAIZone_PS` z właścicielem, pokoje miast, okolice łóżek i domowych miejsc pracy żyjących, niewrogich postaci), oraz nieprzytomnych niebędących wrogami.
