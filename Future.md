# Future – czego port jeszcze nie ma

Krótka lista w punktach: czego brakuje w porcie względem gry na PC. Zebrana 21.12.2026 z `DoIT.md` (wpisy **[brak]**), `docs/plan_rysowania_swiata.md`, `docs/testy.md`, `docs/wydajnosc.md`, `docs/walka.md` i otwartych zgłoszeń z
rozmów. Szczegóły (adresy w DLL, przyczyny) są w `DoIT.md`; tu tylko lista do odhaczania.

Zasady:
- Zrobione: skreślić i dopisać numer poprawki, np. `- ~~Osobne animacje ogłuszenia~~ (Fix 1400)`. Skreślonych nie usuwać.
- Nowy brak wyłapany w pracy: dopisać w swojej sekcji (i szczegóły w `DoIT.md`).

## Zgłoszenia z gry (otwarte)

- Ulepszenia grafiki (życzenie użytkownika „jak na 2027”; śnieg i przejścia podłoży gotowe: Fix 1808–1813). ~~Mapa detali podłoży, druga mapa wypukłości gór Nordmaru, ukrycie powtórzeń tekstur na dużych polach, skały~~ (Fix 1817–1819). Dalej: ładniejsza trawa i drzewa, mury (głębia `eCTexCoordSrcBumpOffset`, niżej), śnieg leżący na dachach i drzewach w czasie opadów.
- Szczeliny w terenie (Fix 1823): zakrywa je tylko gruby śnieg do 23 m od bohatera. Poza śniegiem i w kolizji zostają; nie wiadomo, czy są w plikach gry, czy gubi je port (czeka na współrzędne z logu).
- Korony drzew dla kamery (kule i pudła bloku 12000 `.spt`, grupa `Camera_Obstacle`, Fix 1826): w grze zatrzymują kamerę, port jeszcze nie.
- Granice LoD drzew z gry (tokeny 2003 i 2001 `.spt`, Fix 1833) – użyć ich razem z ładniejszymi dalszymi poziomami drzew; rozmiar drzew losowany przez grę w granicach tokenu 2007 (port bierze środek).
- Uskoki terenu (Fix 1825) poza śniegiem i dalej niż gruby śnieg: nadal widać przez nie tło. Potrzebne siatki `G3_Nordmar_Landscape_Cell_112/113`, żeby ustalić, czy ścianki nie ma w pliku gry, czy gubi ją port.
- Inne postacie i zwierzęta nie ruszają gałęzi i przez nie przechodzą (Fix 1827: tylko bohater).
- Gałęzie (Fix 1824): strzały, czary i przechodzące postacie ich nie ruszają; cień się nie rusza; gałązki bez liści (drewno) stoją; śnieg z gałęzi nie ubywa.
- Mury: gra przesuwa teksturę według wysokości i kierunku patrzenia (`eCTexCoordSrcBumpOffset`, `Engine.dll` 0x1025b090; właściwość `OffsetAmount` s: stałe s, 0x1048849c − s i obie × 0x10488550; wysokość z kanału źródła koloru, `XFX_TANGENTSPACE_EYE`), np. `G3_Architecture_Wall_Stone_09_B`. Port rysuje je płasko.
- Druga tekstura koloru kładziona po drugim zestawie współrzędnych siatki (Fix 1817): port ma w wierzchołku jeden zestaw, więc jej nie rysuje (log: `by the second texture coordinates`).
- Gruby śnieg (Fix 1815–1816): powyżej 23 m zostaje płaski obrazek; ścieżki nie są w zapisie gry i nie zasypuje ich padający śnieg; nogi i broń bohatera nie zostawiają bruzdy między krokami; lądowanie po skoku i przewrót nie wgniatają śniegu.
- Połysk świateł punktowych i statycznych: wzór odczytany (Fix 1810), brakuje `SpecularColor` świateł.
- Log 5b59e882, linia `inventory:`: 17 GUID-ów w torbach postaci, których port nie zna jako przedmiotów.
- `RefreshWeaponry` (0x100ab9b0): człowiek albo ork pokonany przez bohatera wraca z losową gorszą bronią; jakość „zużyta” (0x100) broni w łupie (Fix 1804).
- Skóra postaci: światło przenikające (`SubSurface` z `eCShaderSkin`), potrzebny wzór z `ge_default.fx`. Twarze ruszają się tylko w rozmowie (Fix 1062); mruganie nieodczytane.
- ~~Wygląd NPC: twarze i włosy~~ (Fix 1368: postacie fabularne z `sysdyn` dostają swoje części – wariant twarzy, włosy, brodę; test w `check.md`).
- ~~Woda: wzór shadera `ge_water.fx`~~ (Fix 1675). Zostało: załamanie dna na falach (`Distortion`, potrzebna kopia obrazu) i kopuła nieba gry w odbiciu (`eCColorSrcSkydomeSampler`). Nasze fale nie podnoszą linii horyzontu, łodzi ani pływających.
- ~~Plusk (Fix 1681): powalone i martwe ciała, stworzenia, wrzucone przedmioty i strzały (`eff_col_arrow_water_01`) wpadają do wody bez rozbryzgu.~~ Fix 1683. Zostało: kręgi nie załamują odbicia w tafli; pociski czarów i ptaki ze stad bez plusku; strzała leci pod wodą bez hamowania, a broń tonie od razu na dno (czy w grze tafla zatrzymuje pocisk, nieodczytane); pliki `VFX_Env_Watersplashes_01` (kafelki deszczu z gry) nieobejrzane.
- Fale brodzenia (Fix 1680): gra kładzie je 113 + 5 cm nad punktem encji bohatera; czy i jak idą za głębokością wody, nieodczytane (port: na tafli).
- Stopy na stopniach (Fix 1731): na schodach ciało idzie po pochylni, więc stopa bywa do ok. 20–25 cm nad stopniem albo w nim. Brakuje stawiania stóp (kolano i kostka do wysokości stopnia).
- ~~Urkrass w magazynie Kap Dun: przyczyna nieznana (czeka na log z Fix 1782 albo próbki `kap_dun`).~~ Fix 1783 (próbki: nie ma go w plikach miasta).
- Postać, której `Routine` w pliku świata nie jest pierwszą z `RoutineNames` (kilka na całą grę: Braga, MoraSul_Revolution, PreStart), zaczyna u nas od pierwszej.
- Strefy poziomu 3 pod gołym niebem (Faring – zamek, Ishtar; Fix 1787): w grze pytają tylko o reputację u strony miasta, u nas intruzem jest dopiero ten, komu brakuje i jej, i reputacji miasta (Fix 1780).
- Strefa własna całego miasta (Montera, Geldern, Silden, Faring, Bakaresh, Ben Erai, Ishtar): reaguje strona strażników w 30 m (Fix 915), w grze każdy, kto bohatera widzi (`AssessPlayerZone` 0x1002fca0). Po Fix 1787 można przejść na regułę gry.
- ~~Arena po wczytaniu zapisu w trakcie walki: stan walki nie jest zapisywany.~~ Fix 1794.
- ~~Zapis gry, czego jeszcze brak względem oryginału (Fix 1792): stan `ZS_*` postaci i jej cel (`CurrentTask`, `CurrentTarget`), wytrzymałość postaci, podpalenie i zamrożenie~~ – Fix 1795–1796. Mana postaci nie jest brakiem: `GetMana` (0x10035d40) daje NPC zawsze 1000; krok sceny czaru bohatera też nie – gra go zeruje przy wczytaniu (`GameReset` 0x101641b0).
- ~~Zapis gry, co zostaje (Fix 1797): pociski w locie i chmury czarów (mgła, deszcz ognia, bańka czasu) – gra zapisuje je jako encje; zamglenie (`Misted`) i spowolnienie kończą się z nimi. Cele i stany istot przywołanych oraz dodanych przez rozmowę. Poza ciała ułożona przez ragdoll (po wczytaniu leży w ostatniej pozie ruchu). Kto jest czyim celem w walce stron bez osobnego powodu (wybiera znów najbliższego).~~ – Fix 1799 (pociski, chmury), 1800 (istoty), 1801 (cele). Poza ciała nie jest brakiem: ragdoll jest wyłączony od Fix 1522, ciało leży w końcu ruchu śmierci, a ten jest w zapisie od Fix 1797. Efekt chmury po wczytaniu gra od początku, nie od swojej sekundy.
- ~~`LastPlayerAR`, `LastFightComment`, `Discovered` (`gCNPC_PS`): skrypty je ustawiają, port tylko wypisuje w logu, a odczyt daje 0. Przez to `IsUpset` (0x100115d0) zawsze mówi „nie”: w grze ktoś, komu bohater przerwał walkę (`LastFightAgainstPlayer` 3), atakuje go znowu przy następnym spotkaniu. Najpierw `SetAttackReason` (0x100371c0) w walce portu, potem zapis.~~ – Fix 1798.
- Siadanie i pogawędki stojących bez zajęcia (`idleLife`) tylko dla postaci z plików miast.
- Strażnik bramy a strefa (Fix 1781): w grze także on reaguje na bohatera w strefie poziomu 2/3 (`AssessPlayerZone` 0x1002fca0 przed gałęzią strażnika w 0x100295f0), u nas tylko pilnuje bramy.
- NegZony stref przy drogach prowadzących i uciekających (`roadRoute`): strefę przecina się prosto, przeszkody omija dopiero szukanie drogi z bliska.
- Punkt rutyny „zajęty” (Fix 1776): port patrzy, czy ktoś na nim stoi, gra – czy ma użytkownika (`PSInteraction::GetUser`, `UserCount` kotwicy, `IsFreeDestination` 0x100a9d00). Przechodzień na punkcie wstrzymuje u nas właściciela.
- Encje wyłączone w pliku świata (`Enabled` = 0, Fix 1676): log z 1.01.2027 ma dwie grupy, przy -75900,3200,38500 i -76600,3600,40500 (wóz, kufle, wiadra, beczki, skrzynie, worki, talerze). Gra ich nie rysuje, dopóki ktoś ich nie włączy: znaleźć w DLL, kto to robi, i dopiero wtedy ukryć.
- ~~Morze: cienkie jasne kreski (słabsze po Fix 1677) – obejrzeć prawdziwe mapy `G3_Special_Water_01_Normal_01/03/04`.~~ Fix 1679: to fale przyboju z gry, `Normal_04`.
- Padanie od ciosu w plecy: gra ma osobne ruchy `LieKnockDown_Begin_N_Back` i `LieKnockOut_Begin_N_Back` (ludzie i orkowie, próbki z 1.01.2027), port zawsze gra `N_Fwd`. Do nich `…_Die_Begin_N_Back`.
- Ciosy specjalne z pozy P1 (`Hero_Parade_1H_1H_P1_PierceAttack_…`, `…_P1_FinishingAttack_…`, tarcza `Shield_1H_P1`): gra bierze ruch z pozy, w której bohater stoi, port zawsze P0. Tarcza: Fix 1747 (najpierw P1).
- Parada: w zwykłej SI (`AIMode` wyłączone) parują też `PierceAttack` / `WhirlAttack` / `FinishingAttack` w trakcie ruchu, a `SprintAttack` przy włączonej nie daje się sparować (`CanParade` 0x1000d480). Postawa bohatera z tarczą po paradzie (P1) – port wraca do P0, więc każda parada zaczyna się od `Parade_Begin`.
- `SimpleWhirl` (akcja 6): `Game.dll` nazywa go `WhirlAttack`, port gra pliki `TwirlAttack`, których żadna DLL nie woła po nazwie. Sprawdzić, co gra pokazuje na PC.
- `OnTouchDamage` (0x100b47b0) dla ciosów NPC: gra porównuje nastawienia celu i dotkniętego (równe 2 → bez ciosu), port używa swoich stron walki.
- `DoLogicalDamage` (0x100b4f50): gracz bije w walce gatunek 2, gdy jego `GetLastHitTimestamp` > 180 → cios bez skutku i stempel zerowany. Sens nieodczytany, port tego nie ma.
- Ruchy bohatera z tarczą: z 246 plików `Hero_*_Shield_1H_*` port nie używa 170 (log 1.01.2027, `hero shield motions`), m.in. upadki i leżenie (`LieKnockDown_Shield_1H`), pozy P1–P3.
- NPC z tarczą i z dwiema broniami: port nie zna ich lewej ręki (parada tarczą, `SimpleWhirl`, ruchy `Shield_1H` / `1H_1H`).
- ~~Powieszeni w Gocie (`Gotha_Hang`): szubienica i poza powieszonego~~ – to nie ludzie, tylko punkty świata (Fix 1739).
- ~~Oczy NPC jako szare owale bez tęczówki~~ (Fix 1368: głowy z wariantem; zrzuty 21.12 z tęczówkami).
- ~~Twarz Miltena: obrazek `…_New_S1` z materiału nie pasuje do siatki głowy~~ (Fix 1373: obrazek siatki).
- ~~NPC atakują dalej po powaleniu bohatera – gra po ogłuszeniu odpuszcza (`Defeat` niżej).~~ (sprawdzone w logach 22–23.12: Fix 882/978 działa, Fix 1482)
- Obrażenia od dotknięcia pochodni i ognia (`OnTouchDamage` przedmiotów) – lawa: Fix 1400; ogień broni NPC: Fix 1399. Zostało: pochodnia w ręku bohatera i NPC (płonąca ma jakość 8 i `gCTouchDamage_PS`, więc cios nią podpala; port nie ma pochodni w ręku).

## Walka

- `Defeat` po ogłuszeniu: zostało `CleanUpPlunderInv` przy każdym pokonaniu i `FUN_100a7ca0` (Fix 1396: trucizna; reszta była wcześniej; „BattleWon” nie istnieje w DLL).
- ~~Korekta lidera drużyny i wyjątek Talchefa przy `Kill`.~~ (Fix 1482)
- ~~Osobne animacje `ZS_Unconscious`, `ZS_LieKnockDown`, `ZS_PiercedKO`~~ (Fix 1397).
- ~~Ruchy `HeavyParadeStumble`, `ParadeStumbleR`, `SitKnockDown_GetUpAttack/_GetUpParade`~~ (Fix 1625: `HeavyParadeStumble` nie ma własnego ruchu – gra gra `StumbleL`/`R`; strona `ParadeStumbleR`/`L` i potknięcia po ruchu parującego; wstawanie z ciosem/paradą port czyta od dawna); pozy P1–P3; ~~uniki `ZS_Evade*`~~ (Fix 1625, odczyt: nic ich nie woła – ani `PS_Melee_Loop` bohatera, ani `Game.dll` / `Engine.dll`; nie do przenoszenia, jak `ZS_Herd`).
- ~~`FinishingAttack` (dobijanie, `Action` 15) i `LastFightAgainstPlayer`.~~ (wpis nieaktualny: bohater dobija od Fix 1289,
  `LastFightAgainstPlayer` jest w `ZS_Attack_End`; dobijanie NPC przez NPC – Fix 1610)
- ~~Dobijanie przy powodach 10/11 (`GateGuard`, `Intruder` – postawa strefy wobec gracza, `FUN_1000f410`) i odzywka
  „FinishingMove” z `ZS_Attack_FinishingAttack` (0x10018860).~~ (Fix 1626)
- Sloty `gESlot` po numerze (dziś po rodzaju przedmiotu); osobny slot hełmu.
- Nienauczone stosy czarów i perków z `InventoryAssureStartupItems`.
- Iskry i krew w miejscu trafienia (punkt trafienia jest tylko w logu).
- Powód ataku `Arena` (połowa obrażeń) i pociski w walce na trudnym poziomie.

## Statusy i magia

- Lód z czarów-pocisków; ogień z czarów na bohatera (`Perk_ResistHeat` / `ResistCold`). ~~Ogień i lód z broni NPC~~ (Fix 1399).
- Choroba (status 8): stan i skutki (regeneracja, prędkość); jakość 0x2 pięści zombie/rozpruwacza/warana/trolla już jest (Fix 1405).
- ~~Bariera magiczna Vengardu: rysowanie, kolizja i odrzut (`OnToucheBarrier`)~~ (Fix 1696–1698).
- ~~Bariera magiczna Vengardu: prawdziwy materiał i lepszy wygląd~~ (Fix 1704–1705).
- ~~Bariera magiczna (−10) w odnawianiu życia~~ (Fix 1699); ~~zatrucie bohatera (−5)~~ (Fix 1406–1407); temperatura miejsca i choroba w `OnTick`.
- Znak trucizny bohatera na HUD jak w oryginale (`Game.dll`); na razie nasz (Fix 1409).
- ~~`Wth_Hailstorm` także dla burzy rzuconej przez NPC.~~ – Fix 1471
- `Smn_Light` / `Smn_Mist` / `Smn_Timebubble` przy teleporcie.
- Efekty trzymania czaru: `EffectCasterHold` / `EffectItemHold` (np. `eff_magic_teleport_hold_01` na runie w ręce, faza 1 w `_AI_StartCastPhase` 0x10039760) – port je czyta, ale nie pokazuje; rysuje je tylko w zastępstwie pocisku.
- ~~Mikstura z zaklęciem (`PS_MagicPotion`) – dziś tylko jej `ModAttrib`.~~ (Fix 1408)

## Percepcja, SI, rutyny

- ~~`SendPerceptionMurder` przy zabiciu zwierzęcia lub potwora przez bohatera.~~ (Fix 1612; orkowie nadal bez niej – liczenie
  morderstwa dla miasta zamiast enklawy świadka)
- ~~`ZS_Attack` NPC na NPC z `AssessActivePerception` poza walką (wróg, ofiara zwierzęcia).~~ (Fix 1607–1609)
- ~~`AssessActivePerception` w całym zasięgu ROI (4000 cm) – port pyta tylko postacie do 2000 cm od bohatera (nasze, koszt
  interpretera); wrogie postacie-ludzie (bandyci) poza walką nie pytają wcale (Fix 1608 – tylko stworzenia).~~ (Fix 1616)
- ~~`ZS_Threaten` stworzenia wobec NPC (slot 4: po 5 s albo bliżej niż 700 cm `AssessTarget` 7) – dziś zostawiony walce portu.~~ (Fix 1615)
- Reakcje percepcji wobec innych postaci poza walką; efekty statusu 0x40/0x80; `PS_Ranged` bohatera w percepcji.
- ~~`ZS_RansackBody` według DLL (kto przeszukuje, bohater też).~~ (Fix 1613) Zostało: ~~ruch fazy `gEAction` 66 (klęknięcie i
  wstanie) zamiast pętli klęczenia~~ (Fix 1627: 66 to `Take`, fazy Begin/End); `ZS_FetchWeapon` z ciałem jako celem zastępczym (port podnosi tylko własną broń).
- Skradanie ~~z zaklęciem w ręce~~ (Fix 1473) i ~~z kosturem razem z runą (`Hero_Sneak_Staff_Cast`)~~ (Fix 1476); ~~pętla `Hero_Sneak_*_Ambient_Loop`~~ (Fix 1475).
- ~~Kostur i runa naraz – cały zestaw `Hero_Stand_Staff_Cast_*` (rzucanie, chód, potknięcia; nazwy z użyć slotów rąk, `Game.dll` 0x100dac70).~~ – Fix 1476 (bez potknięć i upadków z runą).
- ~~Stanie NPC według reguły silnika (`Game.dll` 0x100d9940: `Ambient_Loop`, raz na 7 `Ambient_Ambient`) zamiast `Move_Stand`.~~ (Fix 1614)
- ~~Rutyny zwierząt przez `planDay` (punkty według `RoutineNames`).~~ (wpis nieaktualny: są od Fix 949, `creatures.cpp`;
  `ZS_Herd` i `ZS_Goblin_*` gra sama nie woła)
- Pełne stany `CurrentTask` dla postaci z mniej niż dwoma punktami.
- `NavigationMap.xnav`: strefy przedmiotów użytkowych (3e) i nakładające się koła (3c).

## Prawo, rozmowy, zadania

- Polecenia rozmów bez wersji portu: `Wear`, `FullStop`, `Humanize`, `SayBossNews`, `DecreaseRevolCount`, `MoveTo`, `Set*Point`.
- `GetProtection` i reszta `AssessHit` z DLL.
- `IsDropped` dla innych źródeł upuszczania; bohater nie wyrzuca przedmiotów (`DropStack`).
- ~~Liczniki `OnNPCDefeated` (typ 3 poza areną).~~ – Fix 1570 (licznik i `CheckDeliveryEntitiesStatus` od razu po powaleniu).
- Zadania z `Game.dll`, czego port jeszcze nie ma (po Fix 1569–1572): `gCQuest_PS::OnLeave` – przeciwnik z listy zadania
  areny wychodzi z areny w walce → licznik + 1 (wygrana); `OnNPCDefeated` areny poza samą areną; `Validate` i
  komunikaty błędnych zadań; `StopBringNPC` po rozmowie BringNpc dla postaci spoza drużyny (Party/Slavery/Mob wyłączane
  tylko w znacznikach portu).
- ~~Naprawa rozmów (Fix 1593) odblokowuje tylko pierwszą rozmowę utraconego łańcucha. Nie obejmuje łańcuchów, których pierwsza
  rozmowa jest już powiedziana, a zamyka się coś dalej, ani rozmów zamkniętych wyborem, którego gracz żałuje (na to:
  `knows` / `forget` w konsoli trybu testowego).~~ – Fix 1600: naprawa rozmów usunięta (prośba użytkownika); przyczyny takich
  strat usuwamy w samej grze (Fix 1601–1602).

- ~~Wielki piec rudy w kopalni Nordmaru (ok. 60700, 13300, 128800): brak lawy i ognia (na PC lejąca się lawa, płomienie, para) – zrzuty 21.12; z `lista_piec`: materiał `G3_Nordmar_MineLava_01_A.xshmat` (obrazki `G3_Nordmar_MineLava_01_Diffuse/Normal/Specular_01`), efekty `VFX_Env_Fire_LavaFire_01` / `LavaBurst_01` – próbki do odczytania. Spalenie artefaktów działa (Fix 1383–1385, efekty rozmów `eff_event_fireoven_*` grają); brak stałej lawy i ognia oraz górnej części pieca (lej nad piecem nie widoczny w porcie, zrzut 21.12). Z próbek `piec2`: lawa to modele `Melter_Lava_01_01` / `_Lava_Lake_01_01` z materiałem `G3_Nordmar_MineLava_01_A` (dwie przewijane warstwy, `eCColorSrcCombiner` typ 2 i 0, stała 0.196); port rysuje tylko pierwszą teksturę bez przewijania i bez świecenia (Fix 1386 – ślad w logu). ~~Potrzebne `Engine.dll`: `eCShaderDefault::Read`, `eCColorSrcCombiner`, `eCTexCoordSrcScroller`.~~ Fix 1387: graf odczytany, lawa przewijana i świecąca. Nadal brak: płomienie i para nad piecem. Próbki 22.12: szablonów `VFX_Env_Fire_LavaFire_01` / `LavaBurst_01` nie używa żaden efekt `g3.efm` ani encje `HammerClan_Dynamic_Objects_01`, `Outdoor_HammerClan_Dynamic_Objects_01` czy `Landscape_Locations_01_ADD_SpG`; główny plik sektora tej nazwy nie istnieje; obiekty kopalni (`Hammerclan_Mine_Dynamic_Objects_01`) też ich nie mają, za to mają punkt `Erzofen_Effekt` nad lawą (Fix 1389: efekty rozmowy grają tam). Najpewniej płomienie na PC to te efekty rozmowy, nie stały ogień. Przy okazji: wszystkie 595 efektów `g3.efm` czytane bez nieznanych poleceń. Szablon pieca `Objects_Interacts_Story_Erzofen.tple`: `gCInteraction_PS` UseType 116, FocusWorldOffset y −400.~~ – Fix 1387 (lawa przewijana i świecąca), Fix 1389 (ogień i wybuch nad lawą w punkcie `Erzofen_Effekt`); stałych płomieni gra tam nie stawia
- ~~Wielki piec `Erzofen` (droga Adanosa, `Adanos_DestroyArtefacts`): włożenie artefaktów Adanosa do pieca w grze – jak gra je przenosi (skrypt użycia, DLL) nieodczytane, port tego nie obsługuje (Fix 1380 – tylko przejście fabuły).~~ – Fix 1383: piec jako obiekt z rozmowami, artefakty oddawane w rozmowie (tak robi gra: `FILLER31` zabiera je przedmiotami warunku); sprawdzone 21.12

## Interakcje, rzemiosło, przedmioty

- ~~Pochodnia (Fix 1453): ruchy gry z pochodnią (`Hero_Stand_Torch_None_P0_HoldLeft_Begin/End`, `Hero_Stand_Torch_1H_P0..P3_*`, `Hero_Sneak_Torch_None`)~~ – Fix 1454.
- Pochodnia: picie mikstury z pochodnią (`Hero_Stand_Torch_Potion_*`), pochodnia u NPC w nocy, ~~zapis pochodni w ręce w zapisie gry~~ (Fix 1788).
- ~~Ruchy czynności: żyła rudy, kłoda, bęben, ruszt, beczka, tablica (dziś tylko obrót i efekt od razu)~~ – beczka Fix 1461, reszta Fix 1693.
- Kamienna tablica: stany podane w `UseFunc` (port zna tylko `BS_NothingNew`).
- Patrzenie postaci (`SetLookAtTarget`): siedzący rozmówca w grze obraca głowę do bohatera, port nie.
- Interpreter DLL: brak importu `PSInteraction::PropertyUseType` (odczyt), woła go `AssessTalk` (log 1.01, `Orc_Scout_06`).
- Mapa wyjść (Fix 1754) jest tylko dla Ardei; w innych wsiach uciekający i idący za daleko od bohatera nadal szukają drogi tylko w kwadracie 35 m wokół niego.
- ~~Ocalały ork z Ardei zapisany w połowie drogi do Vengardu rusza dalej dopiero, gdy bohater się do niego zbliży.~~ Fix 1795.
- ~~Perki spoza złodziejskich nieobsługiwane w porcie: `Perk_Hunter_1/2`, `Perk_OrcHunter`, `Perk_ImmuneToDisease`~~ – Fix 1467 (łowca: typ pocisku w `GetPlayerSkillDamageBonus`), Fix 1468 (choroba bohatera). ~~Ruch `ZS_PiercedDead` (Fix 1464)~~ – Fix 1465.
- Rzemiosło: ruchy z bronią w ręku, `End` po zamknięciu okna, dźwięk stołu alchemicznego, jakość poza ostrzeniem.
- Skrypt przedmiotu (`gCItem_PS::ExecuteScript`: `SetGameEvent`, `RunQuest`, `AddQuestLog` przy użyciu).
- `OnPlayerCanTransfer`, `PlayerOpenBook/Letter/Map`, `_AI_TakeItem`, `_AI_TransferItem`.
- Pulpity zapisywane po GUID encji (dziś po modelu i pozycji); `UsedByPlayer` z pliku tylko czytany.
- Losowanie `NothingNew_00..02` jak w grze; wygląd `PrintAddValue`.

## Łuk i kusza

- Kamera celowania (tryb 2 `PS_Ranged`). ~~Animacja cięciwy, dźwięki strzału~~ (Fix 1481).
- Skradanie i skok z łukiem/kuszą; przycisk przeładowania na ekranie.
- ~~Przycisk wyboru rodzaju strzał i bełtów~~ (Fix 1712).
- ~~NPC wybierają łuk/kuszę albo broń białą według odległości~~ (Fix 1487). Łuk NPC: nakładki górnej części ciała, strzała na cięciwie, cięciwa łuku NPC (`_Cock` na jego broni). ~~Dźwięki strzału NPC~~ (Fix 1481).

## Interfejs

- Przepis na broń: wiersz „+10” w wartościach wyrobu (`gCHUDTableItemStats`, `Game.dll` 0x100a4980; nazwa wiersza nieodczytana).
- ~~Układ okien dokumentów z `g3.gui.res`~~ (Fix 1807).
- `g3.gui.res` czytany jest w grze tylko dla mapy dziennika (Fix 1642); położenia pozostałych okien (dziennik, handel, ekwipunek, opcje)
  są wpisane w kod albo zgadnięte – można je brać z tego samego pliku.
- ~~Skrzynie bez strefy z właścicielem: nasza reguła zastępcza (atak świadków) zamiast reguły gry – do decyzji użytkownika (Fix 1684 zmienił tylko przedmioty).~~ Zostaje: decyzja użytkownika z 1.01 (realistyczna).
- Ognik bez dźwięków lotu (`WSP_FLARE1`, `WSP_WHOSH1–3`): to pliki Gothic 2, nie ma ich w `Union_Ognik.vdf` ani w Gothic 3.
- Ikony przedmiotów bez `Texture` z tablicy `Category` gry (dziś miniatura modelu); szara ikona `_Grey`.
- Strony umiejętności i zaklęć: rzucanie i kładzenie zaklęć na pasek z tych stron.

## Świat, światło, pogoda

- Cząstki (Fix 1459, odczytane, nieodgrywane): `BlendBetweenSubdivisions` (płynne przejście klatek), `UseRotationFrom`, `UseRevolution` (+ `RevolutionCenterOffset`, `RevolutionsPerSecond`), `StretchToEmitter`, `VelocityDirectionFrom` – działanie z Engine.dll `eCParticle_PS::Spawn` 0x10150530 / `Update` 0x101509f0.
- ~~Światło wypalone w wierzchołkach (`vCol1 × 4`) – Fix 1392/1393: kolory `.xlmp` dla każdego postawionego obiektu (GUID encji z komórki).~~
- Obrazki lightmap typu Mixed (`eCLightmapBitmap`: kawałki tekstury na współrzędnych lightmapy, `CreateLightmapUVGroups`) – w nich większość światła ścian lochów (`…SP01_S01_01`: 4079 obrazków); kierunek padania światła (`vTex7`, połysk ze światła statycznego).
- ~~Rim light (`XFX_PS_RIMLIGHT`)~~ (Fix 1391, kolor skóry Fix 1759); połysk od świateł punktowych.
- ~~Chmury (grubość, kolor) z `WeatherStates.g3ws`~~ – Fix 1620 (kolor i krycie; tekstury chmur encji `eCSkydome_PS` nieczytane). Glow: ~~`Render.HDRGlowIntensity` dalej nieużywany~~ (Fix 1621: `Render.HDRGlow*` to bloom przy HDR); `GlowIntensity` stanów pogody dalej nieużywany.
- Tekstury chmur nieba (`eCSkydome_PS`: `CloudTexture1/2`, `CloudSize1/2`, `CloudDirection`) – gdzie leży encja nieba (lista `probki.py`).
- ~~Burza z piorunami i grzmotami~~ (Fix 1844–1845, nasza; gra jej nie ma). Zostaje: przechodnie chowający się przed deszczem.
- ~~Burza piaskowa Varantu~~ (Fix 1842, wygląd nasz) i mgła z cząsteczkami.
- Grafika pustyni (życzenie użytkownika): ~~dalekie wydmy z cieniem zamiast płaskiej żółtej plamy~~ (Fix 1836), ~~drobne zmarszczki i iskrzenie piasku,
  głębsze ślady~~ (Fix 1837), ~~piasek niesiony wiatrem nad ziemią i z grzbietów wydm~~ (Fix 1838), ~~nawiany piasek przy murach~~ (Fix 1840), ~~falowanie gorącego
  powietrza w oddali~~ (Fix 1841), ~~zamieć piaskowa (stan `Sandstormy` gry)~~ (Fix 1842). Zostaje: odciski w nawianym piasku przy murach (ślady leżą na
  ziemi pod nim), falowanie powietrza przy wyłączonych efektach obrazu.
- Dalekie góry i lasy Myrtany i Nordmaru: kraina o małej szczegółowości za `FogEnd` też jest tam jedną plamą koloru mgły; to samo rozwiązanie co na pustyni
  (Fix 1836) dałoby im głębię, po sprawdzeniu Varantu w grze.
- Światło własne materiałów z bardziej złożonym grafem (log 22.12, `not drawn`): kryształy (`g3_nature_crystal_green_01_b`), kocioł (`g3_objects_interact_cauldron_01_a`), beczka metalowa, przedmioty (`g3_objects_items_02_a`), śnieg (`SelfIllumination` z osobnego obrazka – maska). Potrzebne: ogólne liczenie grafu (sampler z innym obrazkiem, łącznik z próbką) w shaderze albo wypiekanie do tekstury; log był ograniczony do 60 materiałów (Fix 1390 zostawia w nim tylko te ciekawe).

## Dźwięk

- ~~Dźwięki efektów stojących w świecie (`gCEffect_PS`: ogniska, pochodnie) i pochodni w ręce bohatera: gra gra je raz przy starcie efektu (Fix 1707 tylko dla czarów i postaci).~~ – Fix 1708–1709 (zwykłe dźwięki efektów i pętle `eCAudioEmitter_PS`).
- Szablony z `eCAudioEmitter_PS`, których nie stawia żaden czytany efekt ani encja (w szablonach jest ich 55, głównie wodospady `SFX_Env_Waterfall_*`, `sfx_env_water_*`): gdzie gra ich używa, nie wiadomo; zagrają same, gdy efekt je postawi (Fix 1708).
- ~~`PlayMusic` / `SaySound` z rozmów.~~ – już były: `SaySound` gra dźwięk `ID1`, `PlayMusic` to domyślna gałąź `IS_Running_ProcessInfo` (w grze nic) – sprawdzone przy Fix 1617.
- ~~Dźwięk pływania `eff_ani_swim_sound_01`.~~ – Fix 1617 (efekt klatek ruchu pływania) i Fix 1618 (fale `SetEffectsByMode`).
- ~~Stęknięcia przy zachwianiu i dźwięki jedzenia/picia (zdarzenia ruchów `.xmot`).~~ – Fix 1617 (efekty klatek z nagłówka `.xmot`).
- Efekty klatek, które port dalej uruchamia sam (świst ciosu, łuk, kroki, wyciąganie broni bohatera, drzwi, beczka): przejść na klatki ruchów, gdy log Fix 1617 pokaże, które ruchy je mają.
- ~~Przerwy między kwestiami SVM według rodzaju.~~ – już było (Fix 807, `ScriptDll::svmPause`, tablica 0x1000bc20).
- ~~Muzyka menu sekwencerem gry (`myrtana`/`title`, potem `explore`).~~ – Fix 1619.

## Interpreter i skrypty na żywo (plan z Fix 1531–1536)

Fix 1568: kod Fix 1531–1567 usunięty z gry na prośbę użytkownika (port gra bez interpretera na żywo); skreślone niżej
punkty nie są już w porcie.

Od Fix 1553 plan pracy z DLL prowadzimy w `x86.md` (otwarte punkty niżej przeniesione tam). Szczegóły: `docs/walka.md`,
„Interpreter x86 na żywo”.

- ~~Etap 1: szybszy interpreter, efekty ze skryptów (`EffectSystem::StartEffect` w miejscu, `ExistsEffect`, `PSEffect::*`), konsola `dll` / `prop`, wartości skryptów w zapisie.~~ (Fix 1531–1536)
- ~~Etap 2: jednostka przetwarzania skryptów portu (`gCScriptProcessingUnit::ProcessScript`, `Game.dll` 0x1016f120): stos stanów w pamięci interpretera, `RunScriptState` / `RunScriptFunction` / callbacki po nazwie, `StateTime` / `TaskTime`. Najpierw w cieniu (na sucho, obok stanów portu, porównanie w logu)~~ (Fix 1537–1540, 1545–1548; w cieniu).
- ~~Etap 2b: stany z DLL na żywo rodzinami (ustawienie): najpierw rutyny ludzi (`ZS_Smith`, `ZS_Guard`, `ZS_HangAround`…), gdy log cienia pokaże, że idą jak na PC. Do tego w jednostce: `PSNavigation::GetGotoStatus` (stany `ZS_WaitForFreeDestination` / `ZS_Deadlock`), `PSInventory::HoldStacks` / `EquipStackToSlot` (przedmioty w rękach w nazwie ruchu), druga encja `PlayAni`, `other` jednostki, skala czasu +0x168, `GetSleepingPoint` i inne brakujące funkcje silnika (`x86check`: 89).~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Etap 3: animacje ze skryptów – `Entity::GetAni` (nazwa jak `GetAniName`, `Game.dll` 0x1016f840) oraz `StartPlayAni` / `sAIPlayAniInstr` na ruchach portu (wczytanie `.xmot` po nazwie dla dowolnej postaci).~~ (Fix 1541–1544; na postaci tylko z `shadow live on`).
- ~~Etap 3b: tabela kierunków ruchu (`Fwd` …), poza z `gCNPC_PS::GetPrimaryPoseExt` (dziś `P0`), wybór wariantu ruchu jak w grze (`eCAnimationAdmin::GetAniVariation` / `SetAniVariationMax` z `Engine.dll`; dziś pierwszy plik), aktor stworzeń (dziś tylko ludzie, „Hero”).~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Przedmioty w rękach ze skryptów: ekwipunek jednostki, `HoldStacks`, ręce w nazwie ruchu, przedmioty widoczne na postaci (Fix 1549). Dalej: `GetLeft/RightEquipSlot` (dokąd wraca stos z ręki), `AssureItemsEx` (dwa ostatnie argumenty), w jednostce `GetGotoStatus`, `SetCurrentDestinationPoint`, `GetEntities`, `EnableCollisionWith`, `ForceNextPose`, `ResetInteractAnimation`, `GetVelocity` (najczęstsze braki w logu z telefonu).~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Koszt cienia na telefonie: ok. 2 s procesora na minutę dla 6 jednostek (35 mln instrukcji x86) – pamięć podręczna zdekodowanych instrukcji (etap 6) albo rzadsze klatki jednostek daleko od bohatera.~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Etap 4: ruch i walka ze skryptów – `sAIGotoInstr` / `sAIWaitInstr` / `sAICombatMoveInstr` na `moveTo` i walkę portu.~~ (Fix 1551: walka wręcz ludzi; przełącznik wł./wył. Fix 1552)
- ~~Etap 4b: dalsza część walki ze skryptów – łuk i magia (`sAIPrepareAimInstr`, `sAIPlayAimInstr`, `ZS_Attack_Shoot` / `_Cast`), stworzenia (aktor inny niż „Hero”), reakcje na ciosy z `AssessHit` skryptu (potknięcia, `ZS_Stunned`, `_AI_Die`) zamiast portu, obrażenia ze skryptu, przesunięcie rodzajów celu 5/6 `sAIGotoStart`, chód w rutynie z `sAIGotoInstr` zamiast planu dnia portu (`planDay`).~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Etap 5: `Music::Trigger*` (`HandleMusicSituation`) i `PSCamera` (stany `PS_*`) z DLL.~~ (przeniesione do `x86.md`, Fix 1553)
- ~~Etap 6: szybszy interpreter – pamięć podręczna zdekodowanych instrukcji (dziś ok. 65 mln instrukcji/s w kontenerze).~~ (przeniesione do `x86.md`, Fix 1553)
- ~~`PSEffect` broni w ręku i pocisków (`Shoot`, `ZS_Attack_Shoot`: efekty łuku) – encja broni nie ma pola `Effect` (Fix 1533).~~ (przeniesione do `x86.md`, Fix 1553)

## Grafika i jakość (plan rysowania świata)

- Drzewa za ostatnim poziomem LoD do końca odległości widzenia (U1.4 – najpierw sprawdzić `eCSpeedTreeRenderBuffer`).
- Lasy horyzontu na łatach `.xlmsh` (U2.3).
- ~~Tekstury poziomu 3 („pełne”, `TextureQuality` 3) i anizotropia 16× (U4).~~ – odczyt przy Fix 1617: suwak `TextureQuality` gry 1..3 to etap `LOD-Quality` 0..2 (Game.dll 0x100af5f0), więc „wysoka” portu = poziom 3 gry; „anizotropowe” portu = maksimum urządzenia (Tempest `maxAnisotropy`, Adreno 16×). Poziomów 2×/4× Tempest nie daje.
- Progi odcinania gry `fScreenObjectDistanceCulling` / `fGlobalVisualLoDFactor` zamiast naszego `sizeCull`.
- ~~Głębia ostrości, `Noise`,~~ `LensFlare`, ~~`ColorGrading`,~~ poziomy `ShadowQuality` 1–4 z silnika. ~~DOF to filtr `eCIPImageFilterDOF` z shaderem `IP_DOF.fx` (Engine.dll 0x10115ab0) – potrzebne próbki shaderów `IP_*.fx` (`Feedback` jest od Fix 1410).~~ – Fix 1621 (głębia ostrości, bloom, rozmycie krawędzi, szum, tablica kolorów, feedback z maską gry). Zostaje `LensFlare` i poziomy cieni.
- Wypalanie świateł edytora (`IP_CreateLightmaps.fx` z próbek `ipfx`): zanik światła punktowego (natężenie / odległość) × (1 − (d/R)²) i cienie PCF – porównać ze światłami punktowymi portu (`nearLights`), które mają własny zanik.

## Wydajność

- Skinowanie bohatera, skrzyń i drzwi na GPU (dziś tylko NPC).
- Instancjonowanie części modeli postaci (do 7000 wywołań na klatkę w miastach).
- Kolizja w miastach (do 900 tys. trójkątów): promień budowy; kolizja z `.xnvmsh`.
- Rzadsza aktualizacja dalekich postaci.
- ~~Wywar w kotle (`g3_objects_interact_cauldron_01_a`, SelfIllumination z kombinatora) – czeka na log z Fix 1428.~~ Fix 1429 (przybliżenie)
- ~~Sześcienna tekstura odbić `eCColorSrcCubeSampler` (Fix 1429 rysuje zamiast niej światło nieba).~~ Fix 1432
- Ragdoll jak w grze: stawy kuliste z ograniczeniami (`eCSphericalJointDesc`, `eCJointLimitPairDesc` w `Engine.dll`) i sprężyny `BoneJointSpring` 20050 / `BoneJointSpringDamping` 0.001 z `eCVisualAnimation_PS` zamiast przyciągania do pozy (Fix 1503); odczytać z `FUN_1003d120` (kontroler `eCNovodexPhysicsController`) ograniczenia kątów i masy. (Tryb DLL z Fix 1559 usunięty w Fix 1568.)
- Polecenie rozmowy `Wear` u postaci (Diego: `Wear Body_Hunter_01` po oddaniu pancerza): port nie zmienia ubrania NPC (Fix 1530).
- Sterowanie drążkiem w czasie ślizgu: `ProcessPhysicsMovements` (`Game.dll` 0x100e5110) dodaje ruch gracza, gdy nie pcha pod górę (Fix 1635 tego nie ma).
- Skala prędkości na zboczach dla NPC i stworzeń (`CalcGroundSlopeTransScale` 0x100ebc80, najmniej 0,3) – dziś tylko bohater (Fix 1635).
- Import zapisu z PC: czytać krótkie zapisy klas według Fix 1647 (`docs/formats.md`): `gCPlayerMemory_PS` (XP, punkty nauki, `PlayerKnows`, przestępstwa), `gCClock_PS` (dzień i godzina), `gCDamageReceiver_PS` i macierze postaci (zabici, położenia). Potrzebny przykładowy zapis z PC.
- ~~Zapis portu: stan `ZS_*` postaci (`CurrentTask`, `CurrentState`) i encje celów, jak `gCScriptRoutine_PS` / `gCNPC_PS` gry (Fix 1647 zapisuje miejsce, życie i nastawienie).~~ Fix 1795.
- Ruch spadania NPC (tryb 13): postać spada w swojej pozie (Fix 1646).
- ~~Tryb rozmów podrzędnych (`ChildMode`, `GetChildInfoList` 0x101ce750): po rozmowie z dostępnymi dziećmi menu to tylko one, jedna pozycja wykonuje się sama; zastąpi zgadywane Fix 1395 i 1348. Razem z tym pełne `IsPermanent` (typy 0 i 4, warunki 52 i 53, wszystkie rozmowy gracza) – opis w `docs/zadania.md` (Fix 1649).~~ Fix 1652.
- Rozmowy typu 1 (Important) w trakcie rozmowy: `GetInfoList` bierze je tylko na jej początku (0x101cd830), potem tylko typy 7 i 2; port mówi też nowe typu 1 od razu. Typ 7 z jego odstępem godzin (`AreConditionsFulfilled`, koniec) i zwykłe rozmowy PC_Hero (warunek 3) w menu każdej postaci – nie zrobione (lista w logu: `dialogues: the infos of PC_Hero`).
- Ruch nóg (Fix 1653): mieszanie przodu z bokiem (`Game.dll` 0x100db690) i start od nowa przy ostrym skręcie (0x10308548); to samo mieszanie według prędkości u bohatera (ma tempo według prędkości, ale nie mieszanie); obrót w miejscu ruchem `Turn` (0x100d9d80).
- Wyhamowanie (`MoveDecceleration`) także przy dojściu do miejsca rutyny (Fix 1654 ma je tylko towarzysz).
- Mokre ciało (Fix 1656): broń, tarcza i pochodnia zostają suche; deszcz nie moczy; ~~stan nie jest w zapisie~~ (Fix 1797, tylko bohater).
- Ślady stóp (Fix 1658): ~~stworzenia (łapy, kopyta, racice), śnieg w Nordmarze~~ (Fix 1659–1660); miejsca, gdzie piasek albo śnieg przechodzi w skałę lub trawę (wagi w wierzchołkach; drugi obraz czytany od Fix 1808), ślady obu stóp po lądowaniu.
- Efekty `eff_step_human_*_sand` i `_snow` z `g3.efm`: w żadnym logu ich jeszcze nie było; sprawdzić w Varancie i Nordmarze, co zawierają.
- Ciała (Fix 1666–1668): kształty grupy 7 (`WeaponTrigger`) z szablonów zamiast domyślnych; wysokość kapsuły ruchu w walce; ~~pysk i ogon długiego stworzenia o ściany (kolizja ze światem liczy koło); lewe ostrze przy dwóch broniach jednoręcznych~~ (Fix 1669–1670); NPC z dwiema broniami 1H (druga broń nierysowana); tarcza i kostur NPC poza ciałami; bohater zmieniony w zwierzę (kapsuły kości).
- ~~Muzyka tytułowa z pliku (gdy gra ją port, zanim wstanie sekwencer) jest ucinana na końcu pierwszego ładowania; w grze sekwencer przechodzi z `title` w `explore` przejściem (Fix 1687 robi to już dla muzyki granej sekwencerem).~~ – Fix 1689.
