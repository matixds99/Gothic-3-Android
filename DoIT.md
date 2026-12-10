# Do zrobienia (DoIT)

Lista rzeczy, których port jeszcze nie robi albo robi po swojemu (zgadywane wartości, nasze dodatki). Dopisujemy tu
wszystko, co wyłapiemy w trakcie pracy. Przed poprawianiem danego systemu zajrzyj tutaj. Po zrobieniu punkt usuń
(albo przenieś do `CHANGELOG.md` jako poprawkę).

Oznaczenia: **[brak]** – nie ma tego w porcie; **[zgad]** – jest, ale wartości lub zachowanie zgadywane (nie z DLL ani
`.pak`); **[nasze]** – dodatek portu, którego oryginał nie ma (do sprawdzenia, czy usunąć); **[dane]** – czekamy na
plik lub log od użytkownika.

## Percepcja i skradanie (Fix 629–634)

- **[zgad]** Prędkość skradania 160 cm/s tylko awaryjnie, gdy brak plików ruchu. Z plikami: 150 cm/s z nazwy
  `Hero_Sneak_None_None_P0_Move_Walk_N_*_150` (nazwy potwierdzone listą `lista_SNEAK`).
- **[brak]** Skradanie z pochodnią, kosturem, łukiem, kuszą i zaklęciem. Gra ma zestawy `Hero_Sneak_Torch_None`,
  `Staff_None/Cast`, `Bow_None/Arrow`, `CrossBow_None/Bolt` i `None_Cast`, port skrada się tylko bez broni. Zestawów
  1H/2H gra nie ma. Czy w oryginale można się skradać z wyciągniętym mieczem, nie odczytano.
- **[brak]** `Hero_Sneak_*_Ambient_Loop` nieużywany (port stoi w `Move_Stand`).
- **[zgad]** Gest „warn” w `ZS_Threaten` to nazwa animacji zadania. Gra woła `gEAction` 121 Warn, nazwa ruchu
  nieodczytana.
- **[nasze]** `AssessActivePerception` co 0.5 s tylko do 2000 cm od bohatera. Gra woła ją z pętli stanów dnia każdej
  postaci w ROI. Strażnicy bram są pominięci (zostają w `guardsUpdate`).
- **[brak]** Nieprzeniesione:
  - `HasImportantInfo` / `HasCommentInfo` / `StartComment` (zwracają 0);
  - `ZS_WatchFight`, `ZS_RansackBody`;
  - `AssessFightSound` / `CheerFight`;
  - `ZS_ObserveZonePlayer`, `ZS_ReactToFootsteps`, `AssessDefeat`;
  - stan bohatera `PS_Ranged` (gałąź `Perk_Sneak_2` u stworzeń);
  - efekty statusu 0x40/0x80;
  - percepcja między NPC (sloty 1–9 liczone tylko wobec gracza i postaci przy nim).
- **[zgad]** Jednostka `GetPlayingTime` w `IsUpset` / `IsTemporaryFriendlyToPlayer` (0.24 / 1.2) nieodczytana.

## Oświetlenie i pogoda

- **[zgad]** Spadek światła punktowego z odległością (`(1 − d/Range)²`) i migotanie pochodni – nasze; `Effect`
  (`eEDynamicLightEffect`), `EffectPhase/Period`, `SpecularColor`, `CastShadows` świateł nieczytane. Statyczne
  światła (`eCStaticPointLight_PS`) gra wypala w oświetlenie modeli – port liczy je jak dynamiczne.
- **[dane]** Jasność Reddock (jaskinia): po strefach pogody (Fix 546) porównać z PC; potem skala 0,4.

- **[zgad]** Strefy pogody (Fix 546): kolejność według objętości z promienia / rozmiaru (gra: pudełko encji), stan
  bazowy strefy bez `WeatherEnvironment` = stan krainy (odczyt `FUN_10290340` niepewny). Gdy log nie ma linii
  `weather zone at …`, strefy leżą w plikach, których port nie czyta – poprosić o listę plików z `eCWeatherZone_PS`.
- **[zgad]** HDR (Fix 550): nie wiadomo, czy gra na PC ma HDR włączony (`EnableHDR`, opcje) – port zawsze mapuje tony
  z `IP_HDRI.fx`. Bloom (`IP_MaskHighLights`, `BloomImage`) nierysowany. Ogień i cząsteczki (`fire.frag`,
  `particle.frag`) bez mapowania tonów. Sekcja `ge3.ini` wartości `Render.HDR*` przyjęta jako `Engine.Setup`.
- **[zgad]** Efekty (Fix 557): opcja jak suwak Bloom gry (0 wył., 1 Bloom, 2 HDR); bloom nierysowany, więc „Bloom”
  = obraz bez mapowania tonów (`PS_Bloom`: tylko saturate). Nie wiadomo, czy przy wyłączonym HDR silnik zmienia
  natężenie świateł – port bierze te same wartości. Domyślnie HDR (preset `VeryHigh`; `High` i `Medium` mają Bloom 1).
  `ColorGrading` = 0 we wszystkich presetach `ge3.ini` gracza – tablica kolorów `G3_Color_LUT_*` nieprzeniesiona.
  Rampa gamma bez suwaka gamma (g = 1), nie obejmuje HUD ani ognia / cząsteczek.
- **[zgad]** Osie BackLight / SunLight półkuli (Fix 548/551) przybliżone kierunkiem słońca; GroundLight (encja
  `eCHemisphere_PS`) nieczytany. Skybox gry (`ge_skydome.fx`) nieprzeniesiony – niebo portu.
- **[brak]** Światło wypalone w wierzchołkach siatek świata (`vCol1.rgb × 4`, `XFX_VERTEXLIGHTMAP`) i światła statyczne
  obiektów z AO wierzchołka – port liczy światła statyczne jak dynamiczne (spadek z `ge_default.fx`, AO = 1).
  Do sprawdzenia, który strumień koloru siatki to `vCol1`.
- **[brak]** Cień własny przy mapach normalnych (`saturate(4·N·L)`), specular (`CalcPhongSpecular`), rim light.
- **[brak]** Z `WeatherStates.g3ws` nieużywane: kolor odbić (specular), FogStart/FogEnd (mgła portu dalej od zasięgu
  rysowania), chmury (grubość, kolor), Glow.
- **[zgad]** Kształt łuku słońca i księżyca portu (gra: nachylenie 60°/50° względem encji `World_MCP`); czas zgodny.
- **[dane]** Encja opadów `eCPrecipitation_PS` (tekstura, kafelki, kostka, kierunek): port szuka jej w plikach
  świata (`.wrldat`, `.wrldatasc`, `.wrl`, `.lrentdat`); gdy nie znajdzie (linia `weather: precipitation entity not
  found`), krople są białe z alfą 0,5 (nasze). Wtedy poprosić o `python probki.py swiat "\.wrldat$" "\.wrldatasc$"`.
- **[zgad]** Ziemia pod opadami szukana pionowo (`groundHeight`), gra śledzi promień wzdłuż `Direction`.
- **[brak]** Burza piaskowa Varantu i mgła: stany bez cząsteczek (tylko dźwięk wiatru) – gra ma tu pewnie mgłę i
  chmury, których port nie rysuje.
- **[zgad]** Klimat materiału kroków (efekty `eff_step_*`) dalej według krainy, nie z pogody.

## Dźwięk

- **[brak]** Szum wody przy brzegu i rzekach: `Game.dll` `gCAmbientSequencer::UpdateWaterSounds` 0x101bab90 –
  wzory odczytane, brakuje stref wody: gra liczy odległość od zarejestrowanych encji `gCWaterZone_PS` (322 w plikach
  `.node`), których `MeshVisual` ma w nazwie `_Oceanmesh_` albo `_Rivermesh_` (`GetDistanceToOcean` 0x1011fc20,
  `GetDistanceToRiver` 0x1011fe10). Ocean: max(0, odległość 2D do środka − promień); rzeka: w promieniu×1,25,
  stosunek = odległość 3D / (promień×1,25). Dźwięki: `water_coast_01.ogg` gdy ocean < 10000, głośność
  (1−d/10000)×0,3; `water_oceanwaves_01.ogg` gdy ocean < 2000, (1−d/2000)×0,2; `water_river_01.ogg` gdy stosunek ≤ 1,
  max(0, (1−r×1,4)×0,18). Do zrobienia: czytanie `gCWaterZone_PS` (środek +0x30, promień +0x54) z komórek.
- **[zgad]** Muzyka (Fix 567–570): głośność 0,4 (opcja głośności muzyki gry nieodczytana).
- **[nasze]** Muzyka miast: gra ustawia lokację (trelis, braga…) przez `gCEffectCommandMusicTrigger` encji miasta –
  nieodczytane; port bierze miasto z `cityAt`, gdy biblioteka `g3.mul` ma muzykę tej lokacji. Zwycięstwo
  (`TriggerVictory`) przy uwolnieniu miasta z historii portu zamiast stanu enklawy 2 i `MusicPlayed`.
- **[brak]** Polecenia rozmów `PlayMusic` / `SaySound`: obsługi nie znaleziono w DLL (napis tylko w `Script_Game`).
- **[nasze]** Muzyka menu: osobny utwór `myrtana_title_day_01.ogg`, nie przez sekwencer (gra: lokacja `myrtana`,
  sytuacja `title`). Stare pętle muzyki w `Ambience` grają tylko bez `g3.mul` / dekodera Ogg.
- **[zgad]** Głośność dźwięków otoczenia: `Volume × MinDistance / odległość` – nasza interpretacja wygaszania FMOD.
- **[brak]** Kroki NPC (są tylko kroki bohatera).
- **[nasze]** Stare tła portu (dzień, noc, wiatr) i losowe ptaki – grają tylko bez `g3.ams`; do usunięcia, gdy
  `g3.ams` zawsze działa.
- **[brak]** Dźwięki bohatera, których port jeszcze nie ma, bo brakuje systemu (Fix 517–519):
  - dźwięk pływania `eff_ani_swim_sound_01` (kto go uruchamia – nieodczytane, pewnie zdarzenie ruchu);
  - `MissingItem` i `LastOneGone` (łuk bez strzał), `NotEnoughLP` przy zatruwaniu ostrza (`OnPlayerUseStack`).
- **[zgad]** Upadek (Fix 521): wzór obrażeń z `OnMovementModeChanged`, ale czas spadania wynika z naszej grawitacji
  `kGravity` = 2200 cm/s² (grawitacja gry jest w `Engine.dll`/PhysX, nieodczytana). Od której wysokości boli –
  sprawdzić na PC. `ZS_Acrobat` bez ruchu; `IsDeadlyDamage` (0x1002da00), efekt stanu 0x80 i gatunek 0x17 pominięte.
- **[zgad]** Pływanie (Fix 522): bohater trzyma się tak, że węzeł głowy w pozie pływania jest na powierzchni;
  wynurzanie/zanurzanie 300 cm/s – nasze. Na co działa `SlowModifier` (0,375) przy brodzeniu – port mnoży prędkość
  lądową. Kamera nad wodą – nasza. Walka i broń w wodzie nie są blokowane. Zanurzenie mierzone jako głębokość wody
  nad dnem pod bohaterem (gra pyta encję wody, pole +0x18c – odczyt niepewny).
- **[zgad]** Głazy orków (Fix 523): kolejność Tilt → Hold → Lift i faz Begin/Loop/End – po nazwach; głaz się nie
  rusza (ruchy `_I_` głazu nieodtwarzane); `FO_OrcBoulder` jako nazwa – zgadnięty klucz.
- **[zgad]** Wytrych (Fix 520): animacja otwierania zamka (`gEAction_Lockpick` = 100) nieodtwarzana – bohater klęka
  jak przy zwykłej skrzyni; `FUN_10032a90` (czy ktoś widzi włamanie) pominięte.
- **[brak]** Kto uruchamia `eff_voi_fight_stumble_01..03` (stęknięcia przy zachwianiu) i `eff_ani_eat_*`/`drink_*`:
  tych nazw nie ma w `Script_Game.dll` ani `Game.dll` – pewnie zdarzenia ruchów `.xmot`, nieczytane.
- **[zgad]** Jedzenie i picie: dźwięk wybierany po nazwie przedmiotu (mięso, owoc, chleb, miska, napój) – nasze.
- **[brak]** Przerwy między kwestiami SVM według rodzaju (0x1000bc20: kategorie z różnymi czasami) – nieodczytane,
  port mówi każdą.
- **[zgad]** Głębokość pływania 200 cm, brodzenie od 65 cm (`SwimDepth`, `StepHeight` szablonów); własnych wartości
  bohatera nie czytamy. Powierzchnia wody = części modeli z materiałem wody (po nazwie materiału: `water`, `ocean`, `river`) – nasze.

## Efekty i cząsteczki

- **[zgad]** `drawFires` – zgadywane płomienie, używane tylko gdy brak mapy efektów.

## Walka – śmierć, ogłuszenie, dobijanie

- **[brak]** Dobijanie leżących: `HasAttackReasonToKill` (0x100103b0) i `_AI_FinishingAttack`; akcja
  `FinishingAttack` (15) w `IsDeadlyDamage`.
- **[brak]** Pełne `Defeat` (0x10027510) po ogłuszeniu: zresetowanie celu, odzyskiwanie broni, okrzyk `BattleWon`.
- **[brak]** `OnNPCKilled`, `DefeatedByPlayer`, korekta lidera drużyny, wyjątek Talchefa przy `Kill`.
- **[brak]** Czas leżenia na Arenie (`LastPlayerAR` 0x12: 20 s, +15 życia na sekundę).
- **[brak]** Osobne animacje `ZS_Unconscious` (LieKnockOut), `ZS_LieKnockDown`, `ZS_PiercedKO` – port używa jednego
  powalenia (siadanie i wstawanie).
- **[brak]** Czary i pociski w walce (łuk, kusza, magia), a z nimi gałęzie `IsDeadlyDamage` dla czaru (zawsze zabija)
  i pocisku (Impact na człekokształtnym tylko ogłusza); mnożniki trudności Hard dla pocisków w `AssessHit`.
- **[zgad]** Nastawienie (`GetAttitude` 0x1000e3b0): port nie ma systemu nastawień. Przybliżenie: wróg portu = 4
  Hostile, reszta 2 Neutral; członek drużyny 0. Brak `GetAttitudeToPlayer`, `GetPoliticalAttitude`,
  `GetSpeciesAttitude`, `GetOutlawAttitude`, Panic (6).
- **[zgad]** Boss = `gENPCType` 2 + miasto postaci (zamiast enklawy).
- **[zgad]** Nieprzytomny ma 1 punkt życia (w porcie 0 = martwy; w grze 0).
- **[zgad]** Po śmierci bohatera po 6 s otwiera się wybór zapisu – jak robi to oryginał, nie odczytano.
- **[brak]** Przemiana bohatera (`IsTransformed`) – wyłącza ochronę początkującego.
- **[nasze]** Ochrona towarzyszy i pokojowych ludzi przed orkami (Fix 450) – ostatni cios orka ich tylko ogłusza.
- **[nasze]** Pierwsze trafienie pokojowego człowieka przez bohatera zgłasza `Attack` bez sprawdzania zasłonięcia.

## Walka – wartości zgadywane (`src/combat/data.h`, `Tuning`)

- **[zgad]** Koszty wytrzymałości: cios na paradzie 10, parowanie 4; powrót wytrzymałości (opóźnienie 0,8 s,
  ¼ przy paradzie); okno parowania 0,2 s; okno kontry 0,6 s; okno odskoku 5–45% ruchu, odległość 150 cm.
- **[zgad]** „Odczucie walki” (Fix 410): zatrzymania przy trafieniu, odrzut żywych (`livingHitImpulse`, oryginał
  tego nie ma – Fix 490 na życzenie gracza), wygięcie kości przy trafieniu (`bone_hits.h`), impuls do lalki.
- **[zgad]** Okno szkody ciosu 15–85% ruchu (gra bierze dotyk broni `gCTouchDamage_PS` przez cały ruch `_Hit_`).
- **[zgad]** Kształt tarczy (kula), długość ostrza z siatki (przybliżenie, nie kształt PhysX), masa ciała bez
  `TotalMass` z objętości kapsuły.
- **[zgad]** Ruch odskoku wybierany po słowie w nazwie; prędkość chodu w paradzie bez ruchu 160 cm/s.
- **[zgad]** Bieg w walce 450 cm/s (ludzie, orkowie), 500 (zwierzęta); kolejka atakujących (nasze, dla czytelności –
  w grze biją wszyscy).
- **[brak]** NPC grają każdy cios jako zwykły atak – `g3::rules::blowByMove` gotowe, nieużywane.
- **[zgad]** Bez wytrzymałości (poniżej 1) brak ciosu (`minStaminaToAct`) – `_AI_Attack` tego nie sprawdza; czy
  sprawdza to sterowanie gracza w silniku, nie odczytano.
- **[brak]** Numery slotów `gESlot` przyjęte po kolejności nazw w Game.dll (1 RightHand … 9 Armor); port zakłada
  przedmiot ze slotu po jego rodzaju (pancerz, tarcza, broń), nie po numerze slotu.
- **[brak]** Bazowe prędkości ruchów walki z `0x100042a0` (zwykły atak 1H 0,6, 2H 0,7, silny 1,5/1,0, wirowanie 1,3,
  parada 1,3/2,3, zachwiania 1,3–2,0; NPC: chory ×0,75, arena na trudnym ×1,25) – port gra ruchy z ich własną
  szybkością; nie wiadomo, czy gra mnoży przez nią szybkość pliku ruchu (`sAICombatMoveInstr`). Kara za wytrzymałość
  (tryb alternatywny) liczona jako stosunek (baza+kara)/baza – nasze odczytanie. Silny atak: flaga bazy 1,5 nieodczytana.
- **[zgad]** Odmowa założenia przedmiotu bez wymagań (Fix 539): komunikat `HUD_MissingAttrib` i „DoesntWork” jak w
  skryptach; czy silnik (`gCInventory_PS::CanEquip`) pokazuje ten sam – nieodczytane. `DamageHitMultiplier` z
  szablonu tylko w logu (silnik może go ustawiać przy każdym ciosie).
- **[zgad]** Ochrona własna bohatera (`PROT_*`) dodawana do ochrony pancerza – nasze odczytanie (start: 0, Fix 533).
- **[brak]** Nienauczone stosy umiejętności (wszystkie czary i perki z `InventoryAssureStartupItems`) – port liczy tylko
  nauczone; jakość pochodni (8) i slot 6 Orkowej zguby (port zakłada ją jako broń) bez znaczenia w porcie.
- **[nasze]** Kamera (Fix 535–536): wiązka 9 promieni, zapas 25 cm; rośliny i płoty przy kamerze wycinane rastrem
  (60–170 cm). Kamery gry (`gCCameraAI`?) nie odczytano.

## SI i rutyny

- **[brak]** Z `NavigationMap.xnav` nieużywane: PrefPath (drogi preferowane w strefie), przejścia ścieżek (3d),
  strefa przedmiotów użytkowych (3e), klastry (czy cel jest osiągalny), siatka stref (1).
- **[zgad]** Graf dróg z `.xnav` (Fix 514): węzeł połączenia przyczepiany do najbliższego punktu ścieżki z plików
  `.node` (do 10 m) – nasze, bo port nie zna GUID-ów ścieżek z `.node`; droga powrotna idzie wzdłuż punktów
  ścieżki, prosto tylko gdy koniec nie znalazł ścieżki. Wejście w graf: połączenia w strefie, w której stoi NPC, i
  6 najbliższych punktów w 40 m (nasze; gra szuka strefy przez `GetZone`).
- **[nasze]** Bez `.xnav` stare łączenie końców ścieżek (8 m, końce w jednej strefie).
- **[nasze]** Gdy omijanie NegZones / kół przeszkód nie pozwala dojść do celu, droga jest liczona drugi raz bez nich
  (Fix 516). Jak planer gry traktuje taki przypadek – nieodczytane.
- **[zgad]** Kolizja ze świata to trójkąty modeli, nie kształty gry: `eCCollisionShape_PS` z gotowymi siatkami
  `.xnvmsh` (`_compiledPhysic.pak`) nie jest czytane. Części z maską alfa liczą się do kolizji tylko u encji z
  kształtem kolizji (Fix 515) – które z nich gra naprawdę blokuje, nie wiadomo.
- **[zgad]** Tolerancja wysokości NegZone / kół w `blocked` (± 4 m) – nasza; gra sprawdza strefę, do której NPC
  należy (`GetZone`).

- **[zgad]** Rutyny dnia (`World::planDay`): tabela godzin 0–6 sen, 6–20 praca, 20–24 odpoczynek; jednostka czasu
  czekania (2160 jako sekundy gry) zgadywana.
- **[brak]** Kotwice (`gCAnchor_PS`): pierwszy wolny punkt interakcji kotwicy, `UserCount`/`MaxUsers`, wędrówka
  (typ 1) i patrol (typ 2) – odczytane (`docs/walka.md`), nieprzeniesione; w danych gry rzadkie.
- **[brak]** Rutyny zwierząt: tabela godzin jest (`World::routineTime`, Fix 628), ale zwierzęta nie przechodzą przez
  `planDay` (brak ich punktów). Pełne wiązanie punktów według `RoutineNames`.
- **[zgad]** Narzędzia pracy (Fix 626): siekiera drwala w prawej ręce (gra daje ją przez `_AI_HoldInventoryItems`,
  slot nieodczytany); położenie przedmiotu w slocie bez przesunięć z szablonu. `ZS_Break` (skręt `It_Joint`) i
  `_AI_Enjoy` nieprzeniesione.
- **[brak]** Pełne stany i animacje `CurrentTask` dla postaci z mniej niż dwoma punktami.
- **[brak]** Picie mikstur przez NPC w walce (większe: stan SI z animacją): `ZS_Attack_Loop` 0x10014d70 – klasa NPC
  (`gEClass`) nie 1 ani 2, `GetHitPointsPercent` < 40, ma `It_Potion_Health`, cel bez groźnej broni
  (`HasDangerousWeapon` 0x10010630) albo dalej niż 700 cm (0x101074c4) → `ZS_Attack_DrinkPotion` 0x10018c50.
  Też `CanHealSelf` 0x100a66b0 / `ZS_HealSelf` 0x100a6820 poza walką.

## Skrypty gry w interpreterze: przestępstwa, kradzież, walka (Fix 558–562)

- **[zgad]** `IsFreeLOS`: postać 180 cm wysokości, oczy 135 cm nad stopami (gra: ¾ wysokości pudła modelu, pudeł nie
  czytamy); promień zatrzymuje tylko statyczny świat (gra: też postacie i rzeczy ruchome).
- **[zgad]** `GetZone` zna tylko pokoje z właścicielem; inne strefy nawigacji skrypty widzą jako brak (wtedy liczy się
  linia wzroku). Wysokość pokoju ± 250 cm od średniej wierzchołków.
- **[zgad]** Które zestawy właściwości ma postać gry: 14, 21, Damage, EventFilter, 108 zostawione włączone.
- **[zgad]** `CombatState` = 1 dla walczących z bohaterem.
- **[brak]** Pokój, którego właściciela (GUID) nie znaleźliśmy w plikach miasta, jest pomijany – tam nikt nie widzi
  kradzieży. Log `owned rooms of …` podaje, ilu właścicieli nazwano.
- **[brak]** `FinishingAttack` (`Action` 15), `LastFightAgainstPlayer`, efekty stanu
  (`HasStatusEffects`), jakość przedmiotu (`GetQuality`), upuszczanie przedmiotów (`IsDropped` zawsze false).
- **[brak]** `AddEnclaveTheftCount` (0x10060930) i `SetPoliticalPlayerCrime` tylko w logu; licznik kradzieży miasta
  liczymy po swojemu (raz, gdy ktoś zapamiętał kradzież – nasze, jak `crimesUpdate`).
- **[brak]** Kradzież kieszonkowa: przy zrównoważeniu alternatywnym `GiveXP` po udanej kradzieży (ilość
  nieodczytana); `AddEnclaveTheftCount` przy przekazaniu przedmiotu tylko w opisie; komunikat `PSInfoManager::Give`
  – port daje przedmiot przez `giveItem`. Postać przemieniona (`IsTransformed`) – inna gałąź `GetTheft` pominięta.
- **[brak]** `MagicTelekinesis` (0x10056170) też woła `SendPerceptionTakeItem` – port nie ma tego czaru.
- **[brak]** `PS_Normal_Loop`: skrzynia nie otwiera się w walce (`HUD_NotDuringBattle`; warunek liczby wrogów
  nieodczytany).
- **[zgad]** `gCSVMManager::GetStringID` zwraca sam klucz (używa go tylko `_AI_Say`); `FormatSampleName` składa
  `SVM_<głos>_<klucz>` – tylko do ruchu twarzy, którego port nie gra (`StartFacialAni` pomijane).
- **[zgad]** Powód ataku w walce, którą port zaczyna sam: 9 `ReactToDamage`, gdy cel atakuje tę postać (albo
  bohater ją uderzył), inaczej 12 `Enemy` (gra ustawia go w `AssessHit` / `AssessTarget` – tych port nie woła).
  Okrzyk raz na 3 s na postać (nasze), dalej przerwa 0x1000bc20 z DLL.
- **[brak]** `ZS_Flee`: punkty ucieczki z nawigacji (`GetNearestFleePoint`, `gCNavigationMap`) i punkty `Roam`
  (`UseType` 109) nieczytane – ucieka tylko do innych ludzi. Kandydaci: postacie wczytane do 5000 cm (nasze:
  zasięgu `GetEntities` nie odczytano). `ZS_Flee_GoBack` biegnie prosto od napastnika (cel `_AI_Goto_Ext`
  nieodczytany), 400 cm/s jak towarzysze. Koniec `ObserveFollower` po 30 s z napastnikiem daleko, poza zasięgiem
  bohatera albo gdy napastnik leży (nasze – w DLL stan trwa). `RunAway` raz na 5 s na postać (nasze; rodzaje przerw
  0x1000bc20 nieodczytane). Uciekają tylko ci, którym skrypty dały `ZS_Flee` (świadkowie kradzieży i morderstwa);
  zwierzęta (`IsAmbientCreature`, `CanAttack` 0x10057ce0) po ciosie nie uciekają.
- **[brak]** `GetProtection` z DLL – gałąź
  zrównoważenia alternatywnego czyta obiekt zbroi silnika wprost; zostaje `rules::heroProtection`. Reszta
  `AssessHit` z DLL (zatrzymanie w kodzie CRT 0x100bee3a).
- **[brak]** Dobijanie (`HasAttackReasonToKill` → `_AI_FinishingAttack`): na razie tylko log przy ogłuszeniu.
- **[brak]** Premia jakości broni (0x1006af10, `GetQuality`): port nie czyta jakości przedmiotów.
- **[zgad]** Powód ataku postaci znany tylko, gdy ustawiły go skrypty z DLL; wrogowie portu (bandyci, potwory) mają
  0 None. Fokus bohatera dla `AssessMurder`: postać, z którą może mówić / ciało do przeszukania.
- **[nasze]** Bez DLL morderstwo liczy się tylko przy zabiciu pokojowej osoby (świadkowie do 15 m, jak inne
  przestępstwa).

## Pokoje z właścicielem, spanie, polecenia rozmów (Fix 610–613)

- **[zgad]** `InfoWait`: `ID1` w milisekundach (licznik jednostki skryptu rośnie o czas klatki × stałą Game.dll
  0x10308038, nieodczytaną). Log `info …: InfoWait N` – porównać długość pauzy z PC.
- **[brak]** Polecenia rozmów jeszcze bez wersji portu (odczytane, `docs/walka.md`): `Wear`, `OpenDoor` (`PSDoor::Open`),
  `FullStop`, `Humanize`, `Excuse` / `Bribe` / `SayGuardNews` / `SayBossNews` (polecenia SI `_AI_*`),
  `DecreaseRevolCount` (`PoliticalCrimeCount`), `Spawn`, `MoveTo`, `Set*Point`. `ShowPicture` tylko z obrazów `g3.igl`
  (inne nazwy – log `not in g3.igl`). `Use` postaci i `SaySound` bez ruchu. `SetSlavery/Mob/PartyEnabled` i `SetClass`
  tylko zapamiętane (warunki rozmów, które je czytają, jeszcze nie).
- **[zgad]** Kto widzi bohatera w pokoju (`zonesUpdate`): żywe, spokojne postacie do 1500 cm, ±400 cm w pionie, z wolną
  linią – zasięgów percepcji silnika nie odczytano; co 0,5 s.
- **[zgad]** `GetDirectionTo`: wektor w układzie świata (y w górę); układ gry nieodczytany. `PlayerFame` miasta =
  reputacja `ModReputEnc` o jego nazwie. `GetPoliticalFame` bez wersji portu (zgłoszony w raporcie).
- **[brak]** `ZS_ObserveSuspect`: siedząca postać, która widzi bohatera, w grze zostaje i patrzy głową – port ją
  podnosi. `ZS_ReactToZone`: `_AI_SelectWeapon` (broń w ręku) nie pokazany;
  okrzyk `FUN_1000baf0` gra zawsze (warunek nieodczytany).
- **[zgad]** Spanie (Fix 615): właściciel rozmów łóżka = nazwa modelu (sprawdzić z `story: infos with Sleep by owner`);
  ruchy łóżka wybierane po nazwach (`hero bed motions`), miejsce = początek obiektu łóżka, kierunek = jego oś z (jak
  ławki); ściemnienie ekranu nasze; odłożenie pochodni nie grane; nazwy `FO_Bed` / `FO_SleepGround` zgadywane (inaczej
  „Łóżko” / „Posłanie”). Łóżko zajęte przez postać nie jest sprawdzane.
- **[gra]** Reakcja na pokój: `GetZoneAttitudeToPlayer` (0x1000f410) daje 1 (przyjazny) dla pokoju, którego właścicielem
  jest osoba, a nie miasto (właściciel bez `PSEnclave`) – wtedy `AssessPlayerZone` i `AssessPlayerEnterZone` nic nie
  robią. Reagują tylko pokoje miast. W domach osób działa ocena kradzieży (`IsBotheredByPlayerTheftOf`).

## Zadania (Fix 619, `docs/zadania.md`)

- **[brak]** `gCQuest_PS::CheckDeliveryEntitiesStatus` (Game 0x10156bb0): gałęzie tablicy skoków po typie nieodczytane
  (potrzebny sam `Game.dll`). Do tego czasu cele bez rozmowy sprawdza port po swojemu (`questGoals`, `G3A_Goal_`), a
  liczniki zdarzeń świata (`OnNPCKilled`, `OnNPCDefeated`, `OnReceiveItem`, `OnEnter`, `OnSpellCast`,
  `OnEnclaveStateChanged`) nie są prowadzone.
- **[brak]** Porażki z `OnNPCKilled` (śmierć `DestinationEntity` / postaci z listy → Failed / Obsolete), `SpellCast`.
- **[zgadywane, Fix 624]** Arena: obszar areny = strefa nawigacji o nazwie `DestinationEntity` albo strefa, w której
  stoi encja o tej nazwie; bez strefy 1000 cm wokół (zgadnięte). Porażka bohatera na arenie (`OnNPCDefeated` → Lost)
  i stan areny po wczytaniu zapisu – jeszcze nie.
- **[zgad]** Nazwy w nagrodach: `PoliticalSuccess` / `EnclaveSuccess` jako klucze reputacji portu (te same co
  `ModReputPol` / `ModReputEnc`?), `AttribSuccess` przez `attribByTag` (inne nazwy → `NOT MAPPED` w logu).
- **[zgad]** Report / DriveAway: oddanie kończy zadanie od razu (w grze licznik + `CheckDeliveryEntitiesStatus`).

## Skrzynie – podejście (Fix 571)

- **[nasze]** Bohater „jest na miejscu” w promieniu 8 cm; po 5 s (zablokowany) otwiera tam, gdzie stoi; obrót w
  miejscu 2,5 rad/s jak przy obracaniu za kamerą. Jak gra prowadzi gracza do `OffsetPose` (prędkość, bieg czy chód,
  tolerancja) – nieodczytane. `AniDirection` tylko w logu. Inne obiekty (kowadło, pulpit, posąg) dalej bez podejścia.
- **[zgad]** Kierunek obrotu kwaternionu `OffsetPose` wybierany według tego, który patrzy na skrzynię.

## Interfejs i ustawienia

- **[zgad]** Wybór poziomu trudności jest w menu Inne portu, nie w oknie trudności gry (nazwy już z
  `HUD_Difficulty_*`, Fix 541).
- **[zgad]** Wymagania nauki u nauczyciela (`ReqSkill1`, `ReqAttrib*`, punkty, złoto) sprawdzane przy wyborze –
  zgadywane (atrybuty czytane dopiero od Fix 538).
- **[zgad]** Trofea zwierząt (Fix 585): przedmiot z `TS_Trophy_*` tylko przy nauczonych `RequiredSkill1..2` – nasze
  odczytanie pól szablonu; kod silnika (rozkład `Trophy`) do sprawdzenia w `Game.dll`. Liczba trofeów (Min/Max
  stosów) jak przy innych zestawach.
- **[zgad]** Poziom walki bohatera (Fix 586) dla topora / 2H / halabardy (`Perk_Axe_*`) i kija (`Perk_Staff_*`) –
  grupy z `GetPlayerSkillDamageBonus`; w 0x1002afc0 nie sprawdzone. Dwie bronie 1H (`Perk_1H1H_*`) – brak.
- **[zgad]** `SayKeepItUp` (Fix 605, 607): okrzyk SVM `KeepItUp` nauczyciela – pliki są dla każdego głosu, ale że
  polecenie gra właśnie je (i bez napisu) – z nazwy polecenia; kod w `Game.dll` nieczytany. Usta nauczyciela przy
  okrzyku się nie ruszają (są `SVM_…_KeepItUp_NN_*.xlip`, nieużywane).
- **[nasze]** Okrzyki SVM bez napisów na ekranie (Fix 609, życzenie gracza) – czy gra na PC je podpisuje, nie
  sprawdzone.
- **[zgad]** Join/Dismiss (Fix 618): `Join` wymaga `PartyEnabled` (przesunięcie +0x29), skutek jak `JoinPlayerParty` –
  gałęzie `OnEndInfo` 14/15 do odczytu w `Game.dll`. `PartyEnabled` ustawione w plikach świata/szablonach (bez
  `SetPartyEnabled`) – nieczytane; polecenie konsoli `SetPartyEnabled` nadal od razu każe iść za bohaterem.
- **[nasze]** Przewijanie palcem listy wyborów w rozmowie (Fix 597) – zamiast kółka myszy z PC.
- **[zgad]** Lekcje nauki jako kwestie `PC_Hero` (Fix 591): menu, `Powrót`, powtarzalność lekcji atrybutów i powrót
  do góry w nowej rozmowie – nasze; sprawdzić w logu (`lessons …`) i na PC, jak wygląda lista nauki.
- **[zgad]** Okno umiejętności i księga (Fix 592–593): położenia siatek, nagłówków i opisu zmierzone na zrzutach z
  PC (`g3.gui.res` nie odczytany). Nienauczony perk: drugi obrazek ikony z `g3.igl` (`icon …: variants …` w logu), a bez niego
  ikona pod szarą zasłoną; brak ikon `Perk_1H1H_Se…` i `Perk_OrcHunter…` (przyczyna w `skill icon …`). Księga pokazuje tylko nauczone zaklęcia; miejsce księgi na stronie (środek) zgadywane.
  Puste pola siatek rysowane przez port – jeśli tło już je ma, będą ciemniejsze.
- **[zgad]** Strona Dokumenty (Fix 595): położenia zmierzone na zrzucie z PC; tło lewego widoku (ciemna szyba z ramką)
  i tło listy (tło ekwipunku) nasze, obraz księgi szukany w `g3.igl` po nazwie lub rozmiarze (ok. 594 × 501 na
  arkuszu 16). Listu, przepisu i mapy nie widziałem na PC – układ tekstu jak w księdze.
- **[brak]** Dokumenty: obraz mapy (`gCMap_PS`, `WorldTopLeft`/`WorldBottomRight`) i `Bitmap` dokumentu nie są
  rysowane; `Header`/`LeftText`/`RightText` czytane jako indeks napisu (u16) – jeśli w logu puste, inny zapis
  `eCLocString` w szablonach.
- **[brak]** Strony umiejętności/zaklęć tylko pokazują – nauka nadal u nauczyciela; zaklęć nie da się stąd rzucić
  ani położyć na pasek.
- **[brak]** Limity atrybutów (`Cap=` w `skilladmin.txt`) przy nauce nie sprawdzane.

## Wydajność i grzanie (Fix 524–526, nasze)

- **[nasze]** Mapa cieni rysowana co drugą klatkę (między nimi zostaje stara z jej macierzą) – cienie ruchomych
  postaci odświeżają się ~20 razy na sekundę.
- **[nasze]** Postać poza widokiem (z zapasem 7 m) nie jest pozowana ani skinowana; dalej niż 20 m – co drugą klatkę.
- **[brak]** Skinowanie postaci wciąż na CPU (gra robi to na GPU) i osobne wywołanie rysowania na każdą część
  modelu (do 7000 na klatkę w miastach) – instancjonowanie jeszcze nie zrobione.
- **[brak]** Kolizja w miastach do 900 tys. trójkątów (`collision_tris`) – do sprawdzenia, czy promień jej budowy
  nie jest za duży.

## Źródła zewnętrzne (do sprawdzania faktów)

- `georgeto/gothic3sdk` (GPL-3.0): nagłówki klas z eksportów DLL z offsetami pól (`GE_ASSERT_PROPERTY`), np.
  `g3/Engine/include/g3sdk/Engine/ge_precipitation_ps.h`, `ge_weatheradmin.h`, `ge_weatherzone_ps.h`; wyliczenia
  `EngineEnum.h`. Offsety `eCPrecipitation_PS` zgadzają się z naszym odczytem z Ghidry.
- `georgeto/g3dit` (GPL-3.0, Java): czytniki `.lrentdat`/`.node`/`.secdat` (`LrentNode`), nawigacji `.xnav`
  (`NavMap`: NavZone, NegZone, NavPath, PrefPath), opisy właściwości wszystkich klas (`classes/desc/CD.java`), wyliczenia
  (`enums/G3Enums.java`). Według niego czytamy już `.xnav` (Fix 513).
- Licencja GPL-3.0: kodu nie kopiujemy (port musiałby przejść na GPL), bierzemy tylko fakty (nazwy, układy pól,
  formaty) i sprawdzamy je w DLL i `.pak`.

## Do sprawdzenia w następnym teście (log z telefonu)

- Fix 610–613: przy wczytaniu `scriptdll: zone reaction times: TaskTime … (0x101073ec), second warning … (0x10107534,
  as double …)` – czy liczby są sensowne (sekundy). Wejście do cudzego domu w mieście (np. Montera, Faring) →
  `zone: X perceives the hero in …: 0x1002fca0 = 1` i `zone: X ZS_ObserveSuspect` / `ZS_ReactToZone: says GetLost`;
  przy `engine functions missing: …` – lista do dorobienia. Ostatni cios → `IsDeadlyDamage … (Script_Game.dll, used`
  (już bez `not used: missing ??BPropertyRaid`). Łóżko → `sleep: PS_Interact_SleepBed …`. Raport: część 4 (przegląd
  przy starcie) i polecenia rozmów jako brakujące.

- Fix 598–600: `skill icon …` – czemu brak ikon perków (brak szablonu `It_…`, brak `Texture`, nazwa spoza
  `g3.igl`); `document It_Map_…: … (map drawn from …)`.
- Fix 595–596: karta 3 → `document It_…: kind N …, picture <nazwa> WxH` – czy księgi mają `kind 1`, a obraz księgi
  się znalazł; zakładki z ikonami.
- Fix 592–594: `g3.igl (eCImageAdmin::LoadGroupList): N images…` (jeśli `not found` albo 0 – plik ma inną nazwę lub
  zapis), `skills page: … (K with an icon in g3.igl) … back <arkusz> x,y wxh`, `spell book: …`, `icon it_perk_…:
  variants …`. Porównać okna ze zrzutami z PC.
- Fix 588–590: karta 1 → `skills page: N entries: HL_Skills_STR n …` (czy grupy nie są puste, czy wszystko nie
  trafia do Misc); karta 2 → `spell book: …`; karta 3, wybór dokumentu → `document It_…: Header '…' LeftText '…'`.
  Jeśli `LeftText ''` przy listach i księgach – teksty dokumentów zapisane inaczej niż u16.

- Fix 571: klik na skrzynię → `chest: to its gCNavOffset_PS pose X,Z (N cm away), yaw … deg: pose rotation …`, potem
  `chest: at its place (N cm off), turning … deg` i otwarcie. Jeśli zamiast tego `chest: opened where he stands (no
  gCNavOffset_PS in its record)` – encje skrzyń w plikach lokacji nie mają tej właściwości (trzeba brać z szablonu
  `.tple`). Sprawdzić, czy bohater stoi przodem do skrzyni (jak na PC).

- Fix 567–570: przy wczytaniu `music: …g3.mul: 62 fragments (… links), 42 transitions, 8 triggers`; potem
  `music: trigger …`, `music: fragment myrtana_explore_day_00 (….ogg) from N ms`, `music: state …`. Atak na
  bohatera → od razu `music: trigger fight (HandleMusicSituation) …` i `music: fragment …_fight_…`; po walce
  `trigger explore` i `transition ….ogg (fade in …)` przy najbliższym wyjściu fragmentu. Muzyka gra bez przerw.
  Szukać `not found`, `no fragment … fallbacks`, `not an Ogg Vorbis file`.

- Fix 563–566: zabicie osoby → `crime: … killed by the hero: SendPerceptionMurder (Script_Game.dll): did: …`
  (świadkowie `LastPlayerCrime … 4`, `ZS_Attack`) i `crime: Murder of …`; zabicie bandyty poza miastem → `nobody
  minds`. Cios bohatera → `scriptdll: GetPlayerSkillDamageBonus (use 2, on …) = 25/50` przy perkach 1H, obrażenia
  wyższe o tyle. Rozmowa ze strażnikiem → `scriptdll: GetPlayerCrime … (Script_Game.dll, used; ours …)`. Ogłuszenie
  przez NPC → `HasAttackReasonToKill …`.

- Fix 558–562: po wejściu do miasta `owned rooms of <miasto> (gCAIZone_PS, GetIndoorOwnerZone): N, owners named M`;
  podniesienie przedmiotu w cudzym domu przy domowniku → `theft: SendPerceptionTakeItem …` z `did: […LastPlayerCrime
  … 3 … SetTask … ZS_Attack]` i `crime: Theft of …`; poza domem `nobody minds`. Ostatni cios w walce →
  `scriptdll: IsDeadlyDamage … (Script_Game.dll, used; ours …)`; ważne linie z `DIFFERENT` i `not used: missing …`.

- Fix 543–544: linie `light … Range N, Intensity N, Color …` i w `cell …: … lights N (all cells: N with
  Range/Intensity, M guessed by the effect)`; nocą w Reddock ziemia i ściany przy pochodniach jaśniejsze.

- Fix 537: łuk myśliwski na miejscu 3 paska (log `InventoryAssureStartupItems` bez `no template:`).
- Fix 538–539: w opisie broni wiersze wymagań; założenie zbyt ciężkiej broni → komunikat i `equip refused: …`
  (np. z konsoli `give` mocnej broni); u nauczyciela wymagania atrybutów.
- Fix 540: skok do wody z dużej wysokości (ponad 7,45 s spadania) – `learned Perk_Acrobatic`.
- Fix 542: zapis i wczytanie – `weather: from the saved game: …`, pogoda ta sama co przed zapisem.

- Fix 535–536: przy ścianach, beczkach i w ciasnych chatach w Ardei obraz nie przenika przez ściany; krzak przy
  kamerze rzednie zamiast zasłaniać ekran. Jeśli „przenikanie” dotyczyło postaci (bohater lub NPC w beczkach,
  ścianach), to osobna sprawa – zrzut z miejscem.

- Fix 529–530: w walce koszt ciosu 10 (12 w trybie alternatywnym), silny 20; w trybie alternatywnym
  `blow speed by stamina (0x100042a0, sp …)`.

- Fix 520: skrzynia z wytrychem: `_AI_Unlock: It_Key_Lockpick used up, N left, lock opened|stays shut (PickBroke)`,
  przy ryzyku `chest …: _AI_Unlock difficulty 1, risky, roll N > 70: lockpick broke (PickBroke)` i głos.
- Fix 521: skok z wysokości: `hero landed: fell T s, damage … = N, hp …, ZS_HeavyLand` (i `hero fall motions: …`
  – czy jest ruch twardego lądowania). Porównać na PC, od jakiej wysokości bohater traci życie.
- Fix 522: `hero wade motions: …`, `hero swim motions: …`, `hero swim: feet N cm under the surface`; w wodzie
  `hero water: wade (mode 10)` / `swim (mode 7)` i `hero movement mode: swim (7), motions …`. Czy bohater pływa
  przy powierzchni (zrzut ekranu) i wychodzi na brzeg.
- Fix 523: `orc boulder … UseType 102, UseFunc OB_…` przy wczytaniu komórek, `hero orc boulder motions (N files)` i
  przy użyciu `orc boulder …: strength N, hold from …, lift from …: …`.
- Fix 518: zamknięta skrzynia: `chest …, stays shut: …, hero says needkey|needlockpick|…` i głos; w walce przy
  skrzyni `interaction refused: HUD_NotDuringBattle, hero says DoesntWork`; kowadło bez składników `anvil: … not made,
  hero says missingingredients`.
- Fix 519: `collision: … water N` (N > 0 przy wodzie), `hero steps in water: N cm deep` i plusk kroków; skok do
  głębokiej wody `hero dives in: water N cm deep`.

- Fix 515: w Ardei linia `collision: N triangles … , M of them alpha-tested parts of K models with a collision
  shape: <nazwy>` – czy wśród nazw są domy; NPC i bohater nie przechodzą przez drewniane ściany.

- Fix 514: `roads: the graph of NavigationMap.xnav: N links (M on a path), K connections …`; potem przy
  prowadzeniu (przewodnik, drużyna) `roads: way of …` zamiast `the roads of the start and of the goal do not meet`.

- Fix 506–508: śmierć ostateczna, ogłuszenie (`ZS_Unconscious` w logu), ochrona początkującego, `Immortal` przy
  wczytywaniu postaci.
- Fix 504–505: dźwięki otoczenia z `g3.ams`.
- Fix 511–512: deszcz i śnieg – linie `weather: precipitation …` (czy znaleziono encję, tekstura, kafelki),
  `precipitation starts/stops`, co godzinę `precipitation N drops`; dźwięk `rain_medium_01.ogg` w deszczu, wiatr w
  śnieżycy Nordmaru i w Varancie.
- Log z 9.12: brak błędów do poprawy. „Reddock_Boar_01 joins” kilka razy to stado dzików o tej samej nazwie;
  „possible cave or roof” w Reddock to skalny nawis nad osadą (bohater chodzi na tej samej wysokości).
- Fix 509–510: linie `weather:` (wczytany plik, zmiana stanu, co godzinę kolory słońca i otoczenia); Reddock o 18.

- **[brak]** Rzemiosło: ruchy przy stanowiskach grają tylko bez broni w ręku (kolejny ruch przy zamknięciu okna: brak `End`), brak dźwięku stołu alchemicznego (kocioł: `sfx_ani_couldron_stir_*`, kamień: `sfx_inv_sharpen_*` – wybór wariantu zgadywany). Jakość: zrobione tylko ostrzenie (kamień); trucizna: zgadywane tempo −5 życia/s i `CanBePoisoned` (0x1002d180) w grze zatruwa tylko pociskiem, nie-ostrzem albo przy parametrze 0xb/0xe, port zatruwa każdym ciosem; okno wyboru broni zastąpione bronią w ręku lub najsilniejszą z plecaka, jakość per wpis a nie per sztuka (rozdzielenie stosów wymaga zmian w kilkunastu miejscach liczących przedmioty po nazwie: handel, wyposażenie, pasek; log `quality: … is a stack of N` ostrzega), receptury z jakością ≠ 0 blokowane.
