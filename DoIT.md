# Do zrobienia (DoIT)

Lista rzeczy, których port jeszcze nie robi albo robi po swojemu (zgadywane wartości, nasze dodatki). Dopisujemy tu
wszystko, co wyłapiemy w trakcie pracy. Przed poprawianiem danego systemu zajrzyj tutaj. Po zrobieniu punkt usuń
(albo przenieś do `CHANGELOG.md` jako poprawkę).

Oznaczenia: **[brak]** – nie ma tego w porcie; **[zgad]** – jest, ale wartości lub zachowanie zgadywane (nie z DLL ani
`.pak`); **[nasze]** – dodatek portu, którego oryginał nie ma (do sprawdzenia, czy usunąć); **[dane]** – czekamy na
plik lub log od użytkownika.

Kolejność w każdej sekcji: najpierw **[brak]**, potem **[częściowo]**, **[dane]**, **[zgad]**, **[nasze]**, na końcu notatki.
Spis sekcji: Walka: śmierć, ogłuszenie, ciosy, wartości · Statusy i ochrony · Magia, przemiany, przywołania · Percepcja, skradanie, reakcje NPC · SI, rutyny, stworzenia, nawigacja · Prawo i porządek: przestępstwa, kradzież, pokoje, miasta · Drużyna, prowadzenie, arena · Rozmowy i zadania · Interakcje, rzemiosło, pulpity, handel, przedmioty · Łuk i kusza · Sterowanie, HUD, ekwipunek, ustawienia · Interpreter `Script_Game.dll` i zdarzenia silnika · Świat: oświetlenie, pogoda, efekty · Dźwięk · Wydajność i grzanie · Zapis i import z PC · Źródła zewnętrzne (do sprawdzania faktów).

## Walka: śmierć, ogłuszenie, ciosy, wartości

- **[nasze]** (Fix 1720) Zejście z rzeczy bez wyjścia (daszek, stos drewna): powierzchnia poniżej 16 m², krawędź do 400 cm. Gra nie ma takiego kodu – tam nikt na
  daszek nie wejdzie. Wybór krawędzi: najbliższa celu.
- **[nasze]** (Fix 1722) `CanFallDown`: liczona tylko dolna kula kapsuły ludzi (promień 35, środek 32,5 cm nad stopami) i tylko powierzchnie, na których da się stać;
  gra sprawdza cały kształt z każdą kolizją. Wyciąganie z podłogi: 17 promieni, min. 12 trafień 20–150 cm nad stopami na jednej wysokości.
- **[nasze]** (Fix 1728) Schody jako pochylnia dla ciała bohatera i kamery: średnia podłogi na 70 cm w przód i w tył, szpary do 30 cm zamknięte, uskoki oddawane sprężyną 9/s
  (`src/walkview.h`). Gra: ciało po stopniu `PutToGround` (0x100e94f0). W ruchu stopy są do ok. 25 cm od stopnia wysokiego na 40 cm: brakuje stawiania stóp na stopniach.
- **[nasze]** (Fix 1726) Czas klatki: medianą 9 klatek, nadmiar ponad 1,5 zwykłej klatki pominięty, wygładzanie 0,2.
- **[nasze]** (Fix 1729, 1732) Odległość kamery: sprężyna 12/s i 6/s, przed ścianą 30/s, najbliższe miejsce trzymane 0,7 s, patrzenie 0,15 i 0,35 s naprzód, rzeczy wąskie (45 cm obok
  wolne z obu stron) przepuszczane.
- **[nasze]** (Fix 1737) Odstęp bohatera od ścian bocznych: promień z szablonu + 2 cm, odsuwanie do 150 cm/s (stojąc 80), ściany w pasie 75–165 cm nad stopami. Gra sprawdza całą kapsułę w PhysX
  na swoich kształtach kolizji, port na siatkach modeli. NPC nie są tak odsuwani.
- **[nasze]**, życzenie użytkownika (Fix 1766): pierwsze trafienie neutralnej osoby to ostrzeżenie, drugie w ciągu 10 s – walka (`combat::firstBlow`). W grze ostrzega tylko spokojny przyjaciel i widz walki. Trafienia w ciągu 0,5 s to jeden cios (dwa ostrza, czar). Ostrzeżony wraca do rutyny po 3 s (Fix 1771; w grze 10 s).
- **[nasze]** (Fix 1764) Wrogi bez wezwania skryptu bierze bohatera na cel do 1500 cm bez pytania o wzrok (w grze tylko percepcja: 2000 cm, wzrok albo słuch). Wezwanie gaśnie po 4 s, gdy
  postać nie dostała się do walki; cel dużo wyżej lub niżej pomijany.
- **[nasze]** (Fix 1763) Powrót uwięzionego bohatera: 1,5 s bez wyjścia, 24 miejsca co 1 m, 400 cm/s przez skałę. Łata na brak pełnej kapsuły PhysX; przyczyny wejścia (Fix 1761) ważniejsze.
- **[nasze]** (Fix 1738) Przy ścianie bliższej niż ok. 30 cm ręka z bronią idzie przed tułów (24 lub 34 cm do przodu).
- **[nasze]** (Fix 1735) Miejsce dla ostrza przy ścianie (`src/combat/blade_room.h`): ręka do 30 cm bliżej ciała, ostrze obrócone do 150°, zapas 3–5 cm, nowe miejsce co 50 ms, przejście
  60 ms, powrót 0,2 s. Postać stoi wtedy spokojnie, bez `Ambient_Loop`. Nie dotyczy broni schowanej, tarczy, łuku ani postaci poza walką; przedramię nie pomaga nadgarstkowi.
- **[brak]** (Fix 1723) Kamera gry (`gCCameraAI_PS`): punkt patrzenia (0x10025410), pozycja kamery goniona stałą 20 (`UpdateCameraPosition` 0x10026350), odległość stałą
  75 (0x10026860), obrót 10 i 5, zapas od ścian 17,5 cm (`MaintainWallDistance` 0x1002aa10). Działa tylko w całości, bo gra obraca kamerę za głową bohatera; sama
  wysokość z tych wzorów wygląda źle (Fix 1725). **[zgad]** stałe z konstruktora (0x10030a78–0x10030aca); szablon `PC_Camera` nie sprawdzony.
- **[brak]** (Fix 1718) Orkowie przy pracy (stół alchemiczny, pulpit) nie mają ruchów wejścia i wyjścia; port gra je tylko ludziom.

- **[nasze]** (Fix 1442) Ślad ciosu dla broni bez `eCStrip_PS` w szablonie (gra rysuje go tylko dla broni, które go mają: według logu 22.12 miecze 1H/2H i strzała, 48 szablonów; topory, maczugi, broń orków i bełt – bez): wartości z tych szablonów i kolor z OpenGothic touch-ui (150, 160, 175). `src/weapon_trails.cpp`, `oursStrip`. Zostaje na życzenie użytkownika (22.12), także wstęga bełtów.
- **[zgad]** (Fix 1442) `SegmentLifeTime` > 0 skraca ślad o odcinek co `life / MaxSegmentCount` (w grze 0x10275b70 skraca o drogę; znane szablony mają 0). `FinalBlend` inny niż 6 rysowany jako mieszanie. Ślad trwa w stanach Windup/Strike/Recover ciosu (w grze: od początku do końca komendy `_AI_*Attack`).
- **[nasze]** (Fix 1251-1252) Bohatera zawsze można zabić: żaden potwór go nie oszczędza, na żadnym poziomie trudności
  i poziomie postaci (wg gracza, który zna grę). Skrypt `CanBeKilled` (Script_Game.dll 0x1002da00) ma gałąź dla gracza
  poniżej 3. poziomu na łatwym/średnim – nie jest używana; gdy `IsDeadlyDamage` skryptu daje 0, a nasza ocena 1,
  bierzemy naszą. Ludzie dalej tylko powalają (obie oceny 0).

- **[nasze]** Ragdoll bez PhysX (Fix 420, 1218): gra używa `eCNovodexPhysicsController` (Engine.dll 0x1003d120) z ustawień
  fizyki aktora (kształty i ograniczenia stawów – nieczytane). U nas cząstki w węzłach, bez ograniczeń kątów w stawach;
  podparcie cząstki: powierzchnia pod nią albo spadek do 250 cm (`movement::canUpdateRagdollFloor`) `[zgad]`; obrót węzła
  z pary dzieci o największym kącie, poniżej sin 0,2 ze średniego kierunku `[zgad]`.
- **[nasze]** Fix 1216: osoba obrócona ciosem bohatera przeciw niemu (`AssessAgressor`, powód 9) jest w walce portu
  postronną z bohaterem jako jedynym celem; inni dołączają tylko przez percepcje skryptów. Strony walki portu
  (drużyny 0/1/2) to nadal przybliżenie `GetAttitude`.
- **[nasze]** Fix 1192: spokojne postacie wchodzą do walki portu dopiero przy zamachu bohatera (do 350 cm przed nim, na 4 s). W grze cios trafia każdego, kogo dotknie broń (`OnTouchDamage`), bez takiego okna.
- **[brak]** `Defeat` (0x10027510) po ogłuszeniu – reszta: `CleanUpPlunderInv` (0x1001c380) przy każdym pokonaniu
  (`GeneratePlunderInvFromTreasureSets` z `Game.dll` losuje raz, `GeneratedPlunder`; port też, przy pierwszym
  przeszukaniu), `FUN_100a7ca0` (zwolnienie miejsca interakcji/kotwicy pokonanego).
  Zrobione: upuszczenie z rąk, `LastFightAgainstPlayer`, `GiveXP`, `LastPlayerCrime` 2 (Fix 1129–1130), `AttackReason` 0
  (Fix 862), liczniki `OnNPCDefeated` zadań Defeat i areny (`recordQuestOpponent`), `ZS_FetchWeapon` – powrót po broń
  (`npcFetchWeapon`), `EnableStatusEffects(4,false)` przy powodach 0/15/17/18 (Fix 1396). Okrzyku „BattleWon” w
  `Script_Game.dll` nie ma (sprawdzone 22.12) – wcześniejszy wpis był błędny; zwycięzca mówi `StartSayAttackEnd` (Fix 809).
- **[zrobione]** ~~Korekta lidera drużyny, wyjątek Talchefa przy `Kill`~~ (Fix 1482). (`DefeatedByPlayer` i `GiveXP` przy ogłuszeniu: Fix 1129.)
- ~~Osobne animacje `ZS_Unconscious` (LieKnockOut), `ZS_LieKnockDown`, `ZS_PiercedKO`~~ – Fix 1397. **[zgad]** wybór
  ruchu upadku z bronią w ręku: `Defeat` wytrąca broń w tej samej chwili, port szuka najpierw ruchu z bronią, potem
  `None_None`; przesunięcie ciała ruchem upadku jak przy zachwianiu (`reelCarryScale`).
- **[brak]** ~~Własne ruchy `HeavyParadeStumble`, `ParadeStumbleR`, `SitKnockDown_GetUpAttack` / `_GetUpParade` (port
  gra zachwianie z boku ciosu, `ParadeStumbleL` i zwykłe wstawanie)~~ – Fix 1625: `HeavyParadeStumble` (0x10043490) gra
  `StumbleL` (28) / `StumbleR` (27), `ParadeStumble` (0x10046f80) `ParadeStumbleL` (23) / `R` (22) – strona z bieżącego
  ruchu parującego (`_L.` w nazwie pliku), nie z ciosu; wstawanie z ciosem/paradą czytane od dawna (wpis był nieaktualny);
  pozy P1–P3 (port stoi w P0, `HitDirection` zwykłego ciosu zawsze 1);
  ~~akrobatyczne uniki `ZS_Evade*`~~ (Fix 1625: nic ich nie woła – `PS_Melee_Loop` bohatera nie ma polecenia 58 Evade,
  `Game.dll` / `Engine.dll` nie znają nazw; ruchy `Hero_Evade*` i `Perk_Acrobatic` przy upadku to co innego); bajt opcji
  +0x1eb (parada po 0,3 s, efekty zderzenia, faza `Recover` reakcji).
- **[brak]** Numery slotów `gESlot` przyjęte po kolejności nazw w Game.dll (1 RightHand … 9 Armor); port zakłada
  przedmiot ze slotu po jego rodzaju (pancerz, tarcza, broń), nie po numerze slotu.
- **[brak]** Nienauczone stosy umiejętności (wszystkie czary i perki z `InventoryAssureStartupItems`) – port liczy tylko
  nauczone; jakość pochodni (8) i slot 6 Orkowej zguby (port zakłada ją jako broń) bez znaczenia w porcie.
- **[częściowo] Walka NPC (`ZS_Attack`, Fix 764–783).** Przeniesione: maszyna stanów ruchu (`Goto`, `Sprint`, `GoBack`,
  `StrafeLeft/Right`, `TurnLeft/Right`, `Wait`, `WaitForFlee`, `WaitOnShore`, `WaitForDialog`, `ChangePosition`), wywołania
  zwrotne `OnAttack_*`, `GetCombatWalkMode`, porzucenie pościgu, parada, `CanHit`, gałąź zwierząt (51 / 70 / 40), tryb +0x48,
  `ZS_Attack_DrinkPotion` (warunki klasy, życia, zasięgu, trybu walki i broni celu; stan picia, animacja, zużycie mikstury
  i `ModAttrib` HP), wstawanie z ciosem / paradą (cios z `getUpBlow`), łucznicy (`FAI_Ranged`,
  `ZS_Attack_Shoot`, `_AI_Shoot`, liczenie strzał: `AssureItems` 10–19 przy każdym wejściu, jedna strzała na strzał, `_AI_Reload`
  = `_AI_HoldItems`), magowie (`FAI_Magic`, `ZS_Attack_Cast`, `_AI_Cast`: pociski, `MagicInstant` przez interpreter skryptów,
  `MagicSummon` stanów obszarowych fali / deszczu / mgły; wybór mocy `FUN_10052a10`; mana NPC = 1000 bez ubytku),
  `FAI_Misted` (status 0x40 ustawia mgła `ZS_Mist` w `magic.cpp`), klasyczna gałąź `FAI_Active` (`FUN_1004e940`,
  `FUN_10007030`, `FUN_10006e60`, `FUN_100071b0`), łuk NPC trzymany w `Slot_LeftHand_Weapon`. Wybór ruchów `PierceAttack` /
  `HackAttack` / `SimpleWhirl` / `WhirlAttack` / `FinishingAttack` jest (silnik: Fix 794–798;
  rodzaj wybiera cios tylko z własnym ruchem, `HackAttack` na plikach `FinishingAttack`, Fix 1744). **Brak:** `ZS_Evade*` (w archiwach nie ma ruchów `Hero_Evade*`), przywoływanie stworzeń przez
  NPC zrobione w Fix 954 (powód ataku `Enemy` zgadywany), nakładki animacji łuku NPC jako górna część ciała (grane jako cały ruch), strzała
  na cięciwie NPC, uniki celu przed strzałą, stan animacji 15 (`FAI_Active` 0x1004ee00), `ZS_Attack_Cast` czeka na zatrzymanie
  celu. **Zgadywane:** test `CanEvade` (promień 100 cm zamiast siatki nawigacji), tempo wywołań (0,1 s), prędkość kroków wstecz
  i na boki bez ruchu w nazwie (150), lot strzały NPC (jak bohatera; HitMultiplier od Fix 964 z szablonu strzały, `_AI_Shoot` go nie ustawia, a bez wartości w szablonie 1 – zgadywane), mnożnik sprintu 1,4 gdy
  szablon nie podaje, początek zegara gry, 10 s przerwy po porzuceniu celu, cios wstawania (`getUpBlow`: zwykły `Attack`
  na początku drugiego ruchu wstawania, jeśli cel w zasięgu i łuku; test silnika `_AI_GetUpAttack` w `Game.dll` nieczytany),
  promień i czas mgły dla NPC (1000 cm, 20 s bez bonusu `FUN_100580c0`), cel czaru obszarowego NPC (pozycja celu), czy łuk
  NPC ma te same przesunięcia chwytu co bohatera.
  **Do sprawdzenia w grze:** zwierzęta po pierwszym ciosie zawsze szarżują (`SprintAttack` → `PowerAttack`) – dosłownie z `FAI_Active`.
- **[częściowo]** Dobijanie leżących: port obsługuje `_AI_FinishingAttack` dla nieprzytomnego własnego celu NPC
  przy potwierdzonych powodach 12/13/19/20 (`HasAttackReasonToKill`, 0x100103b0) oraz akcję `FinishingAttack` (15).
  Powody 10/11 zależne od `GetZoneAttitudeToPlayer` pozostają **[dane]**.
- **[częściowo]** Fix 682: zwykły cios nie trafia leżącego nieprzytomnego (`ZS_Unconscious`), a `FinishingAttack`
  (akcja 15) zabija wyłącznie nieprzytomny cel. Zwykłe siedzenie (`ZS_SitKnockDown`) nie wystarcza. Strzały nadal
  trafiają leżących.
- **[częściowo]** Czary w `AssessHit` (Fix 1148): `IsDeadlyDamage` dla czaru sprawdzone (0x1002aeb0: zabija, chyba że
  `CanBeKilled` fałsz – jak w porcie); `FUN_10007250`, siła × 2 pocisku czaru NPC, ścieżka 3 × 2 – zrobione. Brak:
  trudny poziom dla pocisków-przedmiotów (0x1002c7xx: `ftol` wartości nieodczytanej), wzór alternatywnego balansu dla
  czaru obszarowego humanoida NPC od poziomu 2 (`DAT_10107768`, `DAT_101075a0`), `GetPlayerSkillDamageBonus` dostaje
  w DLL cios już podwojony przez `FUN_10007250` (port liczy go od obrażeń broni). **[zgad]** typ obrażeń 0 (None)
  traktowany jak 1 (DLL: 0 = brak obrażeń; broń portu bez odczytanego typu mogłaby stać się nieszkodliwa); ogień na
  gatunki 22, 48, 52 wpada w DLL w gałąź lodu (brak `return` – czytane dosłownie: ogień na golema ognia × 2);
  zamrożenie ofiary ciosu wręcz nie jest przekazywane (tylko pociski i czary).
- **[częściowo]** Szybkość ruchów walki z `0x100042a0`: od Fix 885 chory NPC ×0,75 i Arena na trudnym ×1,25 działają w walce wręcz; od Fix 995 także ruchy dystansowe NPC (strzał, napinanie kuszy ×1,5) i rzucanie czarów (`rules::rangedMoveSpeed`). W trybie
  alternatywnym kara za wytrzymałość liczona jako stosunek (baza+kara)/baza – nasze odczytanie.
- **[zgad]** Fix 1062: głowa z kośćmi twarzy pokazywana na czas kwestii (ruch ust), nie od `StartFacialAnimation` gry
  (kiedy dokładnie skrypty ją wołają – nieodczytane). Bohater nadal ma zawsze głowę animowaną (`makeHero`). Zgadywanie głowy animowanej z nazw (Fix 1014, 1026) i numeru wariantu z nazwy części
  (Fix 1016) zostaje tylko dla postaci bez części głowy z `eCVisualAnimation_PS`.
- **[zgad]** Fix 1373: obrazek materiału głowy z dopiskiem `_New` (Milten) zastępowany obrazkiem siatki, gdy ten jest w grze –
  nowy nie pasuje do UV siatki; reguła silnika nieodczytana.
- **[zgad]** Fix 1368: części postaci z `sysdyn` (głowa, włosy, broda) brane po macierzy świata do 300 cm od postaci;
  właściwe byłoby drzewo encji (`eCNode`, liczba dzieci), nieodczytane.
- **[zgad]** Fix 906: wariant skóry twarzy NPC jest odrzucany, gdy jego alfa nie przypomina maski otworów na oczy
  obrazu bazowego (próg: różnica udziału przezroczystych tekseli > max(2 pkt, ½ udziału bazowego)). Prawdziwa reguła
  gry (jak wariant dostaje oczy i brodę) nieodczytana; sprawdzić w logu liniami `face variant` i `head part:`.
- **[zgad]** Fix 1130: `MemorizePlayerCrime(…, 2)` w `Defeat` sprawdza powód ataku pokonanego zamiast powodu bohatera (port go nie prowadzi).
- **[zgad]** Arena (Fix 683): 20 s leżenia i +15 życia na sekundę według `AttackReason` 18 z `SendToArena` (gra patrzy
  na `LastPlayerAR` 0x12, którego port nie prowadzi).
- **[zgad]** Nastawienie liczy `GetAttitude` z `Script_Game.dll` (Fix 561), ale z danych portu. Przybliżone są:
  miasto postaci (z nazwy sektora zamiast pola `Enclave` szablonu, GUID); dopasowanie encji `gCEnclave_PS` do miasta po
  nazwie; `GetCurrentTarget` postaci tylko gracz albo nikt (walki NPC między sobą skrypt widzi jako brak celu);
  `LastFightAgainstPlayer` bez Cancel (3) i Friendly (5) z `ZS_Attack_End`. Bez `Script_Game.dll` – nasze przybliżenie
  (wróg portu 4, reszta 2).
- **[zgad]** Boss = `gENPCType` 2 + miasto postaci (zamiast enklawy).
- **[zgad]** Nieprzytomny ma 1 punkt życia (w porcie 0 = martwy; w grze 0).
- **[zgad]** Po śmierci bohatera po 6 s otwiera się wybór zapisu – jak robi to oryginał, nie odczytano.
- **[zgad]** Fix 878: poza użytkownika jak w `DetectFinalTargetAsOffset`. Nieodczytane są: stała obrotu
  `DAT_10308578` (przyjęto pół obrotu), numeracja `gEDirection` (4 = prawo) i wybór jednej z kilku póz (port bierze
  pierwszą; silnik – najbliższą w strefie nawigacji). Kowadła i inne stanowiska (`Cell::anvils`) nie mają jeszcze
  zapisanej pozy.
- **[zgad]** Powrót wytrzymałości (opóźnienie 0,8 s, ¼ przy paradzie, ×1,6 w spoczynku); odległość odskoku 150 cm,
  gdy ruch nie niesie (koszty parady i odskoku, okno parady 0,5 s – odczytane, Fix 633–634).
- **[zgad]** Obrót bohatera do celu przy podniesieniu parady: 0,2 s (`SetAlignmentTarget` w `PS_Melee_Parade` – szybkość nieodczytana, Fix 1745).
- **[nasze]** Tarcza i pochodnia: gdy brakuje pliku `Shield_1H` / `Torch_1H`, gra ruch jednej broni (Fix 1747).
- **[zgad]** „Odczucie walki” (Fix 410): zatrzymania przy trafieniu, odrzut żywych (`livingHitImpulse`, oryginał
  tego nie ma – Fix 490 na życzenie gracza), wygięcie kości przy trafieniu (`bone_hits.h`), impuls do lalki.
- **[zgad]** Kształt tarczy (kula), długość ostrza z siatki (przybliżenie, nie kształt PhysX), masa ciała bez
  `TotalMass` z objętości kapsuły.
- **[zgad]** Fix 1172: każda postać ma domyślny `WeaponTrigger` (kapsuła ruchu, długość i promień +100,
  `CreateDependantShapes` 0x100e8370). Szablony mają własne kształty grupy 7 (1225 w `skan.txt`), od Fix 1666 czytelne
  (`g3::templateShapes`), ale port ich jeszcze nie używa. Czworonogi (bajt +0x16 `gCCharacterMovement_PS`) dostają w grze pudełko z granic modelu powiększone
  o 50 / 25 cm (min. 150), port daje im tę samą kapsułę. Promień kapsuły ruchu jest z szablonu (Fix 1666), wysokość 160/180
  to nadal wartość portu. Trafienie bohatera także kształtem ruchu
  (grupa 6, gałąź `iStack_430` w `OnTouchDamage`) mieści się w `WeaponTrigger`, osobno nie sprawdzane.
- **[zgad]** Ruch odskoku wybierany po słowie w nazwie; prędkość chodu w paradzie bez ruchu 160 cm/s.
- **[zgad]** Bieg w walce 450 cm/s (ludzie, orkowie), 500 (zwierzęta); kolejka atakujących (nasze, dla czytelności –
  w grze biją wszyscy).
- **[zgad]** Bez wytrzymałości (poniżej 1) brak ciosu (`minStaminaToAct`) – `_AI_Attack` tego nie sprawdza; czy
  sprawdza to sterowanie gracza w silniku, nie odczytano.
- **[zgad]** Odmowa założenia przedmiotu bez wymagań (Fix 539): komunikat `HUD_MissingAttrib` i „DoesntWork” jak w
  skryptach; czy silnik (`gCInventory_PS::CanEquip`) pokazuje ten sam – nieodczytane. `DamageHitMultiplier` z
  szablonu tylko w logu (silnik może go ustawiać przy każdym ciosie).
- **[zgad]** Ochrona własna bohatera (`PROT_*`) dodawana do ochrony pancerza – nasze odczytanie (start: 0, Fix 533).
- **[nasze]** Fix 914: po powaleniu bohatera (`ZS_Unconscious`) wszyscy, także z `HasAttackReasonToKill`, kończą walkę i wracają
  do rutyny (na PC nikt go nie dobija, nagrania użytkownika). Port nie ma `FinishingAttack` na bohaterze; powód, dla którego
  `HasAttackReasonToKill` wychodzi tu na tak (nastawienie stref?), nieustalony.
- **[nasze]** Fix 1068/1069: wczytywanie komórek po kawałku (ok. 4 ms na klatkę), pliki siatek, materiałów i obrazków oraz
  postaci czytane i rozpakowywane w tle. Na wątku głównym zostaje rozbiór obrazków (mipy), budowa buforów i wysyłka do
  karty; drzewa (`.spt`), animowane obiekty (`.xact`) i włosy/brody postaci nadal czytane na miejscu.
- **[nasze]** Napad na Ardeę: Hamlar (i towarzysze) walczą z orkami z przepisu portu (`defender`, `militia`); w grze
  wysyłają ich skrypty. Cel wybierają już według `FUN_1000a070` (Fix 1150), bez przydziałów z Fix 450.
- **[nasze]** Pierwsze trafienie pokojowego człowieka przez bohatera zgłasza `Attack` bez sprawdzania zasłonięcia.
- **[nasze]** Kamera (Fix 535–536): wiązka 9 promieni, zapas 25 cm; rośliny i płoty przy kamerze wycinane rastrem
  (60–170 cm). Kamery gry (`gCCameraAI`?) nie odczytano.
- **`DropHandItems`** (Fix 784, 787, 788) działa dla zabitego,
  pokonanego (`Defeat`) i uśpionego (`ZS_MagicSleep`) NPC oraz bohatera (śmierć, `Defeat`, nieudany `It_Stollengrollen`): broń z
  prawej ręki i tarcza z lewej spadają, leżą jako przedmioty do podniesienia i są w zapisie. **[zgad]** kształt upadku (nie PhysX).
  Brak: drugiej broni w lewej ręce NPC (port zna tylko prawą), upuszczania przy `_AI_UseInventoryItem` innych przedmiotów NPC,
  `FUN_100247f0` / `FUN_10024c20` są osobnymi funkcjami (Fix 799), ale zerują tylko to, co port ma (stan zamrożenia, narzędzie pracy).
- **[do sprawdzenia]** Fix 874/883/1150: strefy SI Reddock. Logi z 12.12 są sprzed Fix 883 (brak linii
  `cell …: AI zones`), więc nie wiadomo, czy komórki świata je mają. Fix 1155 szuka właściciela także wśród encji samej
  komórki i nazywa w logu strefy bez znalezionego właściciela (`… owner GUID … not found …`). Potrzebny nowy log z
  wejścia do Reddock.
- **Testy bez gry (Fix 1202):** `combat_check` (moduł `src/combat`, `ninja check_combat`) i `ctest` przechodzą w całości.
  Poza zasięgiem testów (potrzebują `World` z `src/fight.cpp` / `viewer.cpp`, więc tylko test w grze): Fix 1197 (orkowie
  napadu walczą dalej z innymi, gdy bohater padnie – `FightImpl`/`World`), Fix 1192/808 (pierwszy cios w spokojnego –
  ostrzeżenie `ZS_ReactToDamage`, drugi – walka; okno wejścia do walki i reakcje są w `fight.cpp`/`world.cpp`/`viewer.cpp`).
  `g3check` i `x86check` wymagają plików gry / `Script_Game.dll`, nie są w `ctest`.

## Statusy i ochrony

- **[nasze]** (Fix 1444) Dym po wypaleniu postaci: `VFX_Env_Smoke_Torch_01` z kłębami 1,0–1,2 s, 12/s, przez 1,8 s (razem ok. 3 s) – życzenie użytkownika; gra po zgaszeniu nic nie pokazuje. `World::startBurnSmoke` w `src/fight.cpp`. Od Fix 1449 także bohater. Fix 1445: dym także w trakcie palenia (20/s, 1,0–1,4 s, 1,6 s po zgaszeniu), ogień płonącej postaci na 3 kościach zamiast 6 (`startBodyEffect`). Fix 1446: na 1 kości. Fix 1447: w skali 1/3 (ok. 0,5 m zamiast 1,5 m, `Particles::setScale`). Fix 1449: ogień i dym na środku ciała (średnia kapsuł kości), bohater też (90 cm nad stopami – zgadywane). Fix 1448: dym 4,6 s po zgaszeniu, kłęby żyją dłużej o czas na +30 cm wysokości (szacunek bez krzywej prędkości).
- **[brak]** Lód z pocisków (czary Ice ze ścieżką 3) i ogień z czarów na bohatera (`Perk_ResistHeat`/`ResistCold`).
  Ogień ze strzał bohatera jest od Fix 660, ze strzał NPC (także na bohatera) od Fix 1167, z broni wręcz bohatera od Fix 656,
  z broni wręcz NPC (ogień i lód, także na bohatera) od Fix 1399.
- **[zgad]** Fix 1400: obrażenia od lawy (`gCDamage_PS` encji statycznej) – dotyk to podłoże pod stopami (promień w dół
  na siatkę encji), cios przy pierwszym kroku i co 1 s. Jak często silnik zgłasza dotyk i czy przez skrypt (`OnTouchDamage`
  zaczyna od grupy kolizji zadającego 1/6) – `Game.dll`. Tylko bohater i NPC w walce portu. Śmiertelny cios zabija
  (`kill`), nie ogłusza – `IsDeadlyDamage` bez zadającego nieodczytane. Gdy siatka lawy nie ma trójkątów stałych, log
  `has no solid triangles` i brak obrażeń.
- **[brak]** Pochodnia w ręku: płonąca (`Quality` 8, `gCTouchDamage_PS` z `OnTouchDamage`, `gCDamage_PS` 10 Impact/Blade)
  podpala trafionego przez `CanBurn` (przedmiot z jakością 0x8, życie po ciosie < 100). Port nie ma pochodni w ręku.
- **[brak]** Choroba (status 8): jakość 0x2 mają pięści zombie, rozpruwacza, warana i trolla (Fix 1405, `FUN_1000b200`);
  drugi warunek `CanBeDiseased` to `gCMagic_PS` zadającego (pole +0x94, czar). Stanu choroby i skutków (regeneracja 1
  zamiast 10, prędkość × `DAT_101075e0`) port nie ma.
- **[zgad]** Fix 1407: bohater bez napastnika (albo w pojedynku / na arenie) przy życiu < 1 od trucizny/ognia pada
  nieprzytomny – dalsza część reguły gry (`CanBeKilled` gracza, `GetAttitude` do siebie) nie odczytana do końca. „Bieżący
  napastnik” = osoba walki portu celująca w bohatera. Leżący nieprzytomny nie traci życia od statusu (nasze).
- **[zgad]** Fix 1408: mikstura z czarem zużywana od razu na początku rzutu (kiedy znika w `PS_MagicPotion`, nieodczytane);
  rzut jak czar portu (ruch rzucania, nie ruch picia). Który szablon to odtrutka i jaki ma czar – z danych gry (log `use …`).
- **[nasze]** Fix 1409: turkusowy pulsujący pasek życia zatrutego bohatera i zielone krawędzie ekranu (efekt na postaci usunięty w Fix 1717).
- **[zgad]** Fix 1410: ramka `IP_Feedback.fx` – kształt to nasza maska z szumu dopasowana do zrzutów PC (tekstur i kodu
  shadera gry nie użyto), narastanie od progu `Render.FeedbackHPThreshold` do zera życia, szarość już 35 % przy progu,
  bicie ~1/s; kto co klatkę ustawia natężenia (`SetFeedbackIntensity1/2`) – `Game.dll`. Gdy `ge3.ini` nie ma kluczy:
  próg 0,25 i natężenia 1,0. Brak rozmycia krawędzi (`IP_EdgeBlur.fx`). Fix 1621: natężenia według `Game.dll`
  0x100a5a50 (próg + 1/(maks. życia/100)³, przy truciźnie I2 = 1 − I1, I1 = max), a przy włączonym przebiegu końcowym
  feedback rysuje `shader/post.frag` z maską gry `G3_Masked_Urban.dds` (rozmycie ku środkowi, szarość, barwa) – nasza
  ramka zostaje tylko bez przebiegu końcowego albo bez tej tekstury.
- **[brak]** Alternatywny balans: połowa obrażeń w walce z powodem `Arena` (18) i mnożnik pocisków na trudnym poziomie –
  port nie ma powodu ataku Arena ani pocisków w walce.
- **[brak]** Hełmy: do `PROT_*` bohatera liczone są pancerz, tarcza i biżuteria; port nie ma osobnego slotu hełmu.
- **[częściowo]** `Script_Game.dll.c` potwierdza, że `FUN_1002d530` uruchamia `eff_magic_firespell_target_01`
  dla trafionego celu, a `FUN_10058fd0` wybiera `eff_magic_icespell_target_01..03`; `FUN_10059160` zatrzymuje
  efekt lodu i uruchamia odpowiadający mu `eff_magic_icespell_burst_01..03`. Nie potwierdza to jednak obsługi
  tych efektów przez port ani ich parametrów z szablonów VFX.
- **[dane]** Efekty statusowe nadal nie mają potwierdzonych czasów procesu (`−5 życia co sekundę` pozostaje
  zgadywaniem). Po udostępnieniu `Engine.dll` sprawdzić proces/status i wiązanie `gCEffectCommandSpawnEntity`
  (BoneName, CoordinateSystem, AutoKill, Offset); z danymi gry uruchomić
  `python tools/probki.py efekty "Library/g3.efm" "Templates/VFX/.*" --data <katalog-Data>` (albo z `--list`,
  by uzyskać nazwy) i `python tools/skan.py --data <katalog-Data> --only "(Library/g3.efm|Templates/VFX/)"`.
  Oczekiwane logi portu: `fx: effect …` z nazwą
  efektu oraz `fx: template …: particles …`; dla kości potrzebny jest dodatkowy jednorazowy log nazwy kości,
  CoordinateSystem i transformu w chwili uruchomienia. Bez DLL / szablonów nie ustalać czasu, offsetu ani trajektorii.
  Fix 903 dodał test parsera `gCEffectCommandSpawnEntity` i log efektu z nazwą kości, `CoordinateSystem`, zakresem
  `Offset` oraz GUID szablonu. Sama implementacja śledzenia kości nadal czeka na potwierdzony enum `gEEffectLink`
  i transform w `Engine.dll`.
- **[zgad]** Zamrożenie trzyma bieżącą pozę zachwiania (port zaczyna reakcję na cios przed `AssessHit`), gra zamiast
  zachwiania od razu `ZS_Freeze`. Po rozmrożeniu NPC wraca do walki (gra: `ZS_Smalltalk_Partner_Loop`).
- **[zgad]** Losowanie 1–2 % ciosu przy pełnej ochronie (alternatywny balans) – generator portu zamiast
  `Entity::GetRandomNumber(2)`.
- **[zgad]** Karta postaci pokazuje liczbę z `GetProtectionForHUD` bez „%” – wygląd na PC do porównania.

## Magia, przemiany, przywołania
- **[nasze]** (Fix 1273) Podpalenie i zamrożenie 5 s (gra: 121 s gry podpalenie, max(5, cios/20)×12 s gry zamrożenie), efekt na do 6 kapsułach kości ofiary (gra: jeden spawn na kości z g3.efm, np. Hero_Right_Leg_Leg_2), wczytanie gasi efekty ognia i lodu. Na prośbę gracza.

- **[nasze]** ~~Fix 1188: runa / zwój / kamień teleportu z paska rzuca się od razu~~ (usunięte w Fix 1663: jak na PC pasek
  tylko bierze runę do ręki, a rzuca przycisk ataku). Fix 1188: po `MagicTeleport` port urywa
  resztę ruchu rzucania (End/Recover) i nie przechodzi do `PS_Magic_Reload` → `PS_Magic_Loop` – w DLL widać tylko
  `HoldStacks(FindStackIndex(2), -1)` i `AniState` 2 przed `Entity::Teleport`; czy oryginał dogrywa ruch po teleporcie,
  nie sprawdzone na PC **[zgad]**.
- **[brak]** Fix 1146: ~~`ZS_Hailstorm_FadeIn` tworzy `Wth_Hailstorm` przy graczu także dla burzy rzuconej przez NPC –
  port tworzy strefę pogody tylko dla czaru bohatera~~ – Fix 1471. Strefa w DLL zjeżdża w pionie (`MoveTo` pozy gracza przesuniętej o
  wektor `DAT_1011977c` × pozostały czas); port przenika ją współczynnikiem mieszania (wektor nieodczytany).
- **[brak] Efekty czarów (Fix 704–713, `docs/walka.md`):** skrypty `MagicPoison`, `MagicDisease`, `MagicFear`, `MagicCharm`,
  `MagicBloodlust`, `MagicWordOfControl`, `MagicTameAnimal`, `MagicHealOther`, `MagicOpenLocks`, `MagicRefresh`, `MagicDispel`,
  `MagicCallAnimals`, `MagicHypnosis`, `MagicTelekinesis` (przedmiot) i `MagicSpeedUp` / `MagicKeepStamina` biegną w
  interpreterze (sprawdzone na oryginalnym `Script_Game.dll` w `x86check`) – w grze nie sprawdzone. Telekineza na
  mechanizm: od Fix 1149 drzwi w ognisku (`PSMover::Toggle`); innych `gCMover_PS` (dźwignie, kraty) port nie czyta; telekineza celuje tylko w przedmiot w ognisku (do
  2,3 m), nie w dowolny przedmiot w polu widzenia; `MagicHypnosis`, `MagicSummonArmyOfCuteness`, `MagicSpeedUp`,
  `MagicKeepStamina` nie mają szablonu czaru w grze (woła je inny skrypt lub przedmiot) – port wywoła je tylko natywnie
  (króliki) albo gdy któryś przedmiot ich zażąda.
  **[zgad]**: jednostka prędkości `PSRigidBody::HoverTo` (przyjęte cm/s); koszt sprintu liczony jako ciągły na sekundę,
  a gra odejmuje go raz na sekundę (`OnTick`); `PartyMemberType` 1 dla członka drużyny bez zapisu ze skryptów fabuły;
  `CanGoto` (Fix 1140) jak `gCNavigationMap` tylko tam, gdzie port zna strefę punktu – gdzie indziej własne `findPath`.
- **[brak] Przywołańcy:** zapis niesie pozycję, szablon, życie (Fix 736) i listę przedmiotów `e.inventory` (Fix 743; port nie daje przywołańcom własnych przedmiotów, broń bierze z zestawów skarbu szablonu przy walce, więc lista jest dziś pusta). Odwołanie (Fix 734,
  0x10054770): `ZS_RagDollDead` (upadek), poza zasięgiem `AIMode 9`, sterowani (typ 4, pole `Npc::controlled` – ustawia
  `MagicWordOfControl` / `MagicTameAnimal`, Fix 705) – `GO_ControlDismiss`. Stany `ZS_Summoned` (37 funkcji) dotyczą encji czarów
  obszarowych (Fix 699); przywołańcy-ludzie używają zwykłych stanów drużyny.
- **[częściowo] Magia – dalsze części (Fix 691–699 dały rzucanie z paska, pociski, `MagicInstant`, przywołania i czary obszarowe;
  Fix 744–757 `CanCast` (z `Spl_AnimalForm` i `Spl_DuskToDawn`), PowerCast przez przytrzymanie, `PS_Magic_Reload`, `FlameSword`, mgłę, światło,
  bańkę czasu (także dla bohatera), sen i ogłuszenie z potknięciem, pogodę `Wth_Hailstorm`, stan `PS_Magic` / `_Jump` / `_Sneak`,
  `PS_Magic_Summon_Abort`, rzucanie z księgi zaklęć; Fix 892 dodał brakujące cele bohatera czarów obszarowych i warunek
  parady kosturem NPC, a Fix 895 rozszerzył parę bohatera na `UseType` 0xc/0xf).** Zrobione w Fix 954–955: przywoływanie stworzeń przez NPC (powód ataku `Enemy` zgadywany), ochrony żywiołowe NPC (wszystkie sześć rodzajów, ±10 poziomu wg trudności), podpalenie/zamrożenie bohatera czarami NPC i `MagicBurn`/`MagicFreeze` (z `Perk_ResistHeat`/`Perk_ResistCold`), `ZS_Misted` (obrót ku rzucającemu). **Brak:** `_AI_StandUp` w `ZS_Misted` (port nie ma pozy siedzącej NPC tu), wybór sojusznika dla `MagicHealOther` przez NPC – **w DLL go nie ma** (jedyne użycie `Spl_HealOther` w SI to warunek celu bohatera 0x100aa4a0, reszta to zestawy debugowe); `ZS_Freeze` bohatera tylko wstrzymuje ruch i animację (zgadywane: efekt `eff_magic_icespell_target_01`, rozmrożenie bez efektu rozbicia); obrażenia palenia bohatera 5/s jak u NPC (zgadywane). Przemiany i wędrówka duszy: Fix 724–743, czary NPC: Fix 776, 781.
  **[zgad]**: bez `ShootVelocity` 2000 cm/s (sama jednostka z `Game.dll`, Fix 1102); `FindSpawnPose` (miejsce przywołania: 2 m od bohatera, kilku w kole);
  stan `ZS_*` encji czaru szukany wśród napisów jej szablonu; ciało przywołańca z postaci świata o tej nazwie albo
  `G3_<Słowo>_Body_01`; promień mgły (1000 cm, gdy DLL nie podaje `DAT_10107680`); tor światła (50 cm, 220 cm nad bohaterem);
  bańka czasu: działa na postacie (nie na bohatera), skala liniowo od `MinDistance` do `MaxDistance`, w walce i w planie
  dnia, nie w ruchach z innych systemów; „może odebrać percepcję” w `AssessMist` = żywa postać bez snu; przytrzymanie
  PowerCast tylko palcem na slocie paska (nie z inwentarza ani klawiszem).
- **[zgad]** `Entity::FindSpawnPose` (Fix 724, 730, 736): pętla, tabela dziewięciu kandydatów, trzy przebiegi (podniesienie
  1, 101, 201 cm), stałe 150 / ×1,5 / 100 odczytane z oryginalnego `Script.dll`. Nadal zgadywane: który z dwóch poziomych
  kierunków macierzy jest „przed”, a który „w bok” (przyjęte: A przed, B w prawo), podniesienie 1 / +100 (wartości z wydania
  CP), promień ciała z `personRadius` portu zamiast pudełka encji, test „wolnego miejsca” (podłoga + czysta linia + brak
  osoby, nie `HasEntityFreePlace` fizyki).
- **[zgad]** Przemiana (Fix 725–726, 731, 736): `DAT_101074f0` = 60 s (oryginał: odczytane); czas liczony co klatkę
  (gra: co sekundę, 0x100b0a10); Confirm = przycisk akcji bez fokusu. Walka zwierzęcia (Fix 730): osobny bojownik z ruchami
  i bronią zwierzęcia, życie w proporcji `StartTransform` / `EndTransform` (Fix 736: obrażenia liczone od maksimum zwierzęcia;
  gdy szablon nie podaje maksimum, bierzemy je z poziomu jak dla każdego stwora), poziom bohatera, doświadczenie z zabójstw
  trafia do bohatera. Ochrona początkującego wyłączona przez `IsTransformed` (Fix 736, `CanBeKilled` 0x1002da00, wiązanie
  `PSNpc::IsTransformed`). Gatunek 0x17 (`SetTreatWaterAsSolid`, Fix 736): powierzchnia wody jest podłogą, bohater nie pływa –
  **[zgad]** odczyt flagi; gałąź `TransformBack` z tą flagą w dekompilacji jest przesłonięta (zerowana przed użyciem), nie
  przeniesiona. Kamera przy dużych gatunkach (Fix 742): gra nie ma osobnej reguły – skrypty (`Script_Game.dll`) wołają tylko `PSCamera::SetMode`, a tryby mają stałe parametry z `Camera_PC_Camera.tple`; rozmiar ciała wpływa tylko na pozycję głowy w kamerze pierwszej osoby (`GetHeadMat`), której port nie ma. `SendPerceptionTransform` (Fix 736): bohater i zwierzę są jednym ciałem,
  cele wrogów nie wymagają przepięcia (liczone w logu).
  Oswajanie: `World::canTameAnimal` (`CanTameAnimal` 0x1005e800) sprawdza gatunek dla `MagicTameAnimal`
  (czar: Fix 705).
- **Wędrówka duszy (Fix 727, 732, 736):** czas −1 (do Confirm), przezroczystość 0,2 i `SetTimeScale` 0,55 – wartości z
  oryginalnego `Script_Game.dll` (0x10107550/54/58). Duch półprzezroczysty (rastrowanie), animacja 0,55×, nie jest
  odpychany przez ludzi (grupa 0x10). Ciało (status 0x200) jest celem dla wrogów, cios w nie = `ReturnToBody`
  (0x100b4f50). `PS_Ghost_Jump` jako stan: skok ducha to ten sam wzlot co zwykły (log). Kamera tryb 2 (Fix 742): z
  `Camera_PC_Camera.tple`, tryb `CamModeRanged` – odległość 300, punkt celu +50…120, FOV 60…65 (wartości pliku); **[zgad]** FOV jako kąt pionowy, odległość bezwzględna.
- **Świt do zmierzchu (Fix 728, 733):** współczynnik zegara 3840 / 12 = 320 (oryginał potwierdzony), `timer.fTimeScale=0,3`
  mnoży czas klatki. `SetMovementConstraints(_DAT_101074cc)` zapisuje 360, nie zatrzymuje – stanie bohatera (`heroBusy`) jest
  naszym dodatkiem. Kamera tryb 2 jak u ducha (Fix 742).

## Percepcja, skradanie, reakcje NPC

- **[brak] Reakcje NPC (reszta):** `SendPerceptionCmdAttack` / `CmdFollow`: żaden DLL ich nie woła po nazwie (tylko
  rejestracja) – nie wiadomo, kiedy silnik je wysyła. `EnterZone` port wysyła sam (Fix 811), opis w Fix 1131.
- **[brak]** Harmonogram `AssessActivePerception` – w `Game.dll` brak napisów harmonogramu; 0,5 s portu jest nasze (zasięg
  od Fix 1616 to ROI 4000 cm, nie 20 m).
  `AssessPlayer`/`AssessCmdFollow`/`AssessPrey` to pusta funkcja 0x10056a80 – nie ma czego przenosić. Nadawca
  `SendPerceptionCmdAttack` (0x10031ff0) nieznany. (Percepcja walki NPC–NPC: Fix 1160.)
- **[częściowo]** `SendPerceptionMurder` po zabiciu przez bohatera zwierzęcia lub potwora – Fix 1612 (gra wysyła ją przy
  każdej śmierci, `DoLogicalDamage`). **[nasze]** Orkowie zabici przez bohatera nadal bez niej: port liczy morderstwo dla
  miasta, w którym się stało (`crime.<miasto>.4`), a nie dla enklawy świadka – raider zabity w Ardei liczyłby się jako
  morderstwo w Ardei. Przy zabójcy-NPC: każda ofiara (Fix 1160).
- **[częściowo]** `ZS_Attack` / `ZS_Flee` z celem-NPC z `AssessActivePerception` – Fix 1607 (wróg 12, zdobycz 14, panika).
  **[nasze]** Bez bitew, które port rozdziela sam (najazd na Ardeę, bitwy miast: `World::npcInPortBattle`), i bez ataku na
  towarzysza bohatera – poza bandytami (Fix 1630: `GetOutlawAttitude` 4, gra sprawdza je przed regułami drużyny). **[nasze]** Wrogie stworzenia bez celu pytają percepcję tylko wobec NPC (Fix 1608: wobec bohatera
  decyduje walka portu, która bierze każde wrogie stworzenie do 2500 cm); wrogie postacie-ludzie poza walką – nie pytają.
- **[zgad]** Fix 1160 / 1609: zlecenie z percepcji odrzucane dalej od bohatera niż `Entity.ROI` (4000, 9000 w najeździe) –
  silnik prowadzi postacie w swoim ROI; `GetCurrentAttacker` NPC bez przypisanego napastnika = jego cel w walce.
- **[nasze]** Fix 1610: dobijanie NPC przez NPC (`ZS_Attack_End` → `ZS_Attack_FinishingAttack` przy `HasAttackReasonToKill`)
  czeka na podejście najwyżej 10 s, potem atak się kończy; bez ruchu `FinishingAttack` danego rodzaju – koniec ataku od razu;
  postaci `Immortal` nie dobija (`OnAI_FinishingAttack` nie pyta `CanBeKilled` – postacie fabuły muszą zostać).
  Bez ~~odzywki „FinishingMove”~~ (Fix 1626) i `_AI_Parade` przed ciosem (0x10018860).
- **[brak]** Skradanie z zaklęciem w ręce: ~~`Hero_Sneak_None_Cast`~~ (Fix 1473); ~~`Staff_Cast` (kostur i runa naraz) – nie~~ (Fix 1476). Pochodni
  i kostura bohater nie nosi z własnymi ruchami (kostur gra jako broń 1H); zestawy skradania są podpięte (Fix 792).
- **[brak]** ~~`Hero_Sneak_*_Ambient_Loop` nieużywany (port stoi w `Move_Stand`)~~ – Fix 1475 (reguła `Game.dll` 0x100d9940, każda
  postawa bohatera). **[zgad]** Próg ponownego wyboru: 0,2 s portu zamiast `AnimationBlending.DefaultFadeTime` z pliku
  konfiguracji gry. ~~**[brak]** NPC nadal stoją w `Move_Stand` z naszym odstępem `Ambient_Ambient` – ta sama reguła silnika ich dotyczy.~~
  – Fix 1614 (ludzie i każdy zestaw rodzaju z plikami `Ambient_Loop`; ten sam próg 0,2 s portu **[zgad]**; gesty mówienia
  nadal nasze, zaczynają się od `Move_Stand`).
- **[brak]** ~~`Staff_Cast` (kostur w lewej, runa w prawej – nazwy z użyć slotów 1 i 2 ręki, 0x100dac70): cały zestaw
  rzucania, chodu i potknięć bohatera (`Hero_Stand_Staff_Cast_*`, ~80 plików) nieprzeniesiony~~ – Fix 1476 (ruch, rzucanie,
  skradanie). Zostało: potknięcia, upadki i parada (`Staff_Cast_P0_*Stumble*`, `Fall_*`, `Parade_Begin`) – walka bohatera z runą
  ich nie wybiera. **[zgad]** Przełożenie kostura do lewej ręki bez ruchu; powrót do prawej ruchem dobycia z pleców.
  **[brak]** Kostur w lewej bez runy: przycisk ataku bije pięściami (co gra robi w tym stanie – nieodczytane).
- **[brak]** Nieprzeniesione:
  - stan bohatera `PS_Ranged` (gałąź `Perk_Sneak_2` u stworzeń);
  - efekty statusu 0x40/0x80;
  - ~~reakcje percepcji wobec innych postaci poza walką (sloty liczy DLL, port wykonuje te wobec gracza, przy czarach i
    w percepcjach walki – Fix 1160).~~ – Fix 1607–1608; `ZS_Threaten` stworzenia wobec NPC – Fix 1615; wrogie postacie-ludzie poza walką i cały zasięg ROI – Fix 1616.
- **[częściowo]** Parada magii kosturem bohatera i maga NPC (`gEClass` 1) jest obsługiwana od Fix 892/895.
  Opcja +0x1ea: sprawdzone (Fix 955) – `AssessHit` czyta ją tylko przy sile ciosu, ochronie jako liczbie, połowie obrażeń areny i regeneracji; parady magii (kostur) nie dotyczy. Dotyczy wyboru `Cast`/`PowerCast` gatunku 6 (`FUN_10052a10`, zrobione).
- **[zgad] Reakcje NPC (Fix 805–811):** `HasSVMBlock("Watchfight")` według próbek `SVM_<głos>_Cheer*` (bloki SVM nieczytane);
  punkt widza na arenie – najbliższy wolny `Spectator` w 3000 cm; `ZS_GotoPlayerZone` dochodzi na 300 cm; `CanEvade(2)` w
  `ZS_WatchFight_Loop` przyjęte jako prawda; tempo nakładki oklasków (0,9–1,1) nieużyte; oklaski dla zwycięzcy-NPC, potem
  rutyna; akcje parady 20 / 21 według siły ciosu (24 odczytane).
- **[zgad]** Prędkość skradania 160 cm/s tylko awaryjnie, gdy brak plików ruchu. Z plikami: 150 cm/s z nazwy
  `Hero_Sneak_None_None_P0_Move_Walk_N_*_150` (nazwy potwierdzone listą `lista_SNEAK`).
- **[zgad]** Skradanie z wyciągniętym mieczem (`PS_Melee_Sneak` 0x100809c0, AniState 4): zestawu `Hero_Sneak` 1H/2H gra nie ma,
  port gra chód wyciągniętej broni z prędkością skradania. Tabela póz broni `DAT_10118ac0` jest wypełniana w czasie działania, w
  dekompilacji nie ma zapisu do niej (Fix 800: nieodtworzona; poza po `gEUseType` rozpoznaje port). Stała `_DAT_101074cc` tylko w logu.
- **[zgad]** `ZS_FetchWeapon` (Fix 801): NPC idzie po broń zwykłym krokiem (nie walczący; limit 40 s jest nasz). Czas `Entity::Decay`
  broni Demona: w `Engine.dll` zanik jest bez licznika czasu (zbiór właściwości od razu oznaczony jako zanikający), więc znika
  od razu (Fix 802). Efekt `eff_creature_<szkielet>` z `PipiStumble`
  (nazwa po rodzaju; nie znaleziono pliku). `ZS_MagicHypnosis` nie istnieje w porcie.
- **[zgad]** Gest „warn” w `ZS_Threaten` to nazwa animacji zadania. Gra woła `gEAction` 121 Warn, nazwa ruchu
  nieodczytana.
- ~~**[zgad]** `ZS_RansackBody` (przeszukiwanie ciał, `world.cpp`): kto przeszukuje (przyjaciele bohatera, ludzie Ardei,
  towarzysze), jakie ciała (ludzie i orkowie z drugiej strony), zasięg 15 m, 3 s na kolanach i ruch klęczenia z
  modlitwy (nazwa ruchu `gEAction` 66 nieodczytana) – nasze.~~ – Fix 1613: kto i kogo według `WantToRansack` (0x100117c0)
  z `ZS_Attack_End`, także bohater (połowa złota). Zostało **[zgad]**: ~~3 s na kolanach (port gra pętlę klęczenia, nie ruch
  fazy `gEAction` 66, którego długości nie zna)~~ (Fix 1627: `gEAction` 66 to `Take` – ludzie grają `Take_Begin` i `Take_End`
  bohatera przez ich długość; 3 s klęczenia zostają tylko dla orków bez tych plików); **[nasze]**: ciało nieosiągnięte w 12 s porzucone, przeszukujący poza ROI
  odpuszcza, komunikat „N złota oddano” na ekranie (własnego tekstu gry nie odczytano); `ZS_FetchWeapon` po przeszukaniu
  tylko jako podniesienie własnej upuszczonej broni (`npcFetchWeapon`), cel zastępczy (ciało) nieużywany.
- **[nasze/zgad] Ciosy specjalne `PS_Melee` (Fix 794-798):** silnik ma `PierceAttack`, `HackAttack`, `SimpleWhirl`, `WhirlAttack`,
  `FinishingAttack` (koszty, opóźnienia `OnAI_*`, parady). Dotyk: przycisk ataku przytrzymany z parowaniem (> 100 ms) to
  Pierce (1H) / Hack / Finishing, krótkie dotknięcie to zwykły cios; Hack puszczony w 0,2 s to Whirl - **mapowanie jest nasze**
  (w grze to klawisze). **[nasze]** przycisk `HackAttack` bez pliku `FinishingAttack` gra ruch `PowerAttack` (w grze nic); fazy `WhirlAttack` (Raise + Hit)
  i `SimpleWhirl` (Hit) czytane z nazw plików, nie z ciała `_AI_WhirlAttack`; `SimpleWhirl` z `PowerAttack` (dwie bronie 1H)
  nie jest wysyłany (port nie ma drugiej broni 1H); `ZS_PierceStumble` (reakcja na Pierce) i `ResetOnUntouch` wirowania
  nie są przeniesione. Wybór ciosów przez NPC (`SelectCombatMove`): Fix 769.
- **[nasze]** `kindParades` (fight.cpp): kto w ogóle trzyma parade – lista rodzajów. W grze rozstrzyga `IsInParadeMode`
  (AniState 4 + poza `IsInParadePose`) i `IsInFistMode`; poza główna (`GetPrimaryPose`) nie jest w porcie liczona z rąk.
- **[nasze]** `AssessActivePerception` co 0.5 s ~~tylko do 2000 cm od bohatera~~ (od Fix 1616: w całym ROI, 4000 cm). Gra
  woła ją z pętli stanów dnia każdej postaci w ROI. Strażnicy bram są pominięci (zostają w `guardsUpdate`).

## SI, rutyny, stworzenia, nawigacja

- [zgad] (Fix 1363) Postacie z `gCNPC_PS` bez plików ciała w rekordzie dostają ciało rodzaju po nazwie
  (`G3_<Słowo>_Body_01`). Jak gra składa ich wygląd (szablon `.lrtpl`?), nie jest odczytane. Do sprawdzenia
  w logu: linia `(Fix 1363)` z listą pominiętych.

- **[zgad]** (Fix 1321) Ogniska mają kolizję: ścianę o promieniu 100 cm wokół środka, od −40 do +140 cm. Siatki ognisk nie mają
  części stałej, a jakiego kształtu używa gra, nie odczytano. Bohater piecze z odległości 203 cm (gCNavOffset_PS).
- **[nasze]** (Fix 1755–1756, 1767) Opcja „Minimalizowanie gry”, „wstecz” = ekran główny, usługa czekającej gry (`WaitService`) i niegasnący ekran – życzenie użytkownika, nie usuwać. W tle port nie robi automatycznego zapisu.
- **[nasze]** (Fix 1773) Port sam nie wybiera na cel spokojnej osoby towarzyszowi ani towarzysza spokojnej osobie (`noFight`, `canRetaliate`); gra rozstrzyga to przez `GetAttitude`. Po walce z bohaterem
  towarzysz wraca do drużyny, gdy nie jest już wrogiem – `AssessAgressor` i `AssessTarget` (0x10031470) nie ruszają `PartyLeader`.
- **[nasze]** (Fix 1752–1753) Dwie osoby siedzące nie bliżej niż 130 cm od siebie (punkty gry przy ognisku Hamlara są co najmniej 186 cm od siebie);
  przyjaciele mają miejsca z fabuły portu, nie z rutyny, więc pierwszeństwo mają oni, a mieszkaniec szuka innego punktu. W grze wygrywa ten, kto był pierwszy.
- **[nasze]** (Fix 1321) Gorn przy ognisku Hamlara siedzi na ziemi, tak jak chciał użytkownik. Na PC stał (`ZS_HangAround_Stand`) i rozmawiał z FreeSlave_05.
- **[zgad]** (Fix 1311) Przyjaciele przy ognisku Hamlara po bitwie o Ardeę: co 240 s zamieniają się miejscami, a co 90 s ten,
  który stoi, rozmawia 120 s z najbliższym uwolnionym niewolnikiem (`FreeSlave_xx`, do 7 m). Z loggera PC wiadomo tylko,
  że zamiana jest (między 40 s a 320 s po bitwie) i że Gorn i Milten rozmawiali z FreeSlave_05. Odstępy czasu zgadnięte.
  Na miejscu pieczenia mięso piecze tylko Milten, reszta siedzi tam na ziemi (na PC Gorn siedział) – też zgadnięte.
- **[zgad]** (Fix 1226) Stada ptaków (`gCFlock_PS`): lądowanie bez fizyki (opadanie 300 cm/s, ląduje 30 cm nad ziemią),
  lot trzymany 30 cm nad ziemią, prędkość najwyżej 1000 cm/s (właściwość innego zestawu nieodczytana), ciało bohatera
  w sferze stada z 50 cm. Brak: `StartAni`/`FallAni`/`MoveAni`, kolizje ptaków z przeszkodami w locie (tylko punkt
  podróży sprawdzany linią), śmierć ptaka trafionego w locie (`IsDead` + ragdoll).

- **[brak] Rutyny z DLL (reszta po Fix 820–827):**
  - `ZS_Guard_Loop`: broń z szablonu `FUN_1000b120`, akcja 122;
  - ~~percepcja wobec innych postaci (ofiara, wróg, ucieczka) poza czarami i percepcjami walki (Fix 1160) – walka portu
    wiąże wrogość z bohaterem (`docs/walka.md`, „Rutyny, drużyny NPC, komentarze”).~~ – Fix 1607–1609.
- **[brak]** Z `NavigationMap.xnav` nieużywane: strefa przedmiotów użytkowych (3e), nakładające się koła (3c).
  Użyte od Fix 1139–1143: siatka (1, `GetZone`), klastry (`CanGoto`), PrefPath (uproszczone), ujścia ścieżek (3d).
- ~~**[brak]** Rutyny zwierząt: tabela godzin jest (`World::routineTime`, Fix 628), ale zwierzęta nie przechodzą przez
  `planDay` (brak ich punktów). Pełne wiązanie punktów według `RoutineNames`.~~ – wpis nieaktualny: punkty i rutyny stworzeń
  są od Fix 949 (`readCreaturePlaces`, `creatures.cpp`, wpis „Stworzenia – punkty” niżej). `ZS_Herd` i `ZS_Goblin_*` gra
  sama nie woła (wpisy niżej) – nie do przenoszenia.
- **[brak]** Pełne stany i animacje `CurrentTask` dla postaci z mniej niż dwoma punktami. (Stan 30.12: we wszystkich logach
  takie postacie mają z pliku świata tylko `ZS_HangAround`, który port już prowadzi stanami DLL – Fix 820; inne zadania
  nie wystąpiły.)
- **[częściowo] Stworzenia – punkty (Fix 949):** punkty rutyn stworzeń są szukane raz za ekranem ładowania
  (`readCreaturePlaces`); z co najmniej dwoma punktami działają `ZS_AnimalSleep` (+ `OnAnimalSleep`) i `ZS_Monster` /
  `ZS_Monster_Roam`. Ile stworzeń ma punkty i jakich typów – nieznane, dopóki log nie pokaże linii `creature places: …`.
  `ZS_Herd` i `ZS_Goblin_*` są w DLL, ale nic ich nie woła (gobliny idą gałęzią zwierząt `SelectRoutineTask`, punkty
  89–91 dają `ZS_Ambient`) – port też ich nie woła. Tak samo bez pracy (sprawdzone ponownie przy Fix 1002):
  `ZS_WaitForDawn` (0x1005e760, pusta funkcja), `ZS_NavEval` (+`_Loop`, tylko edytor), `OnGateGuard` (0x10086cb0: co
  0,1 s czasu stanu `FUN_100295f0` – port robi to samo w `guardsUpdate`).
  - **[zgad]** `ZS_AnimalSleep` bez drogi do punktu → `ZS_Ambient` (jak `ZS_Monster`; koniec dojścia nieodczytany);
  - **[zgad]** `OnAnimalSleep` sprawdzane co 0,5 s, pion ± 400 cm; po pobudce z postawą 6 (Panic) port zostawia ucieczkę
    percepcji; reakcja silnika na `AssessTarget(7)` = atak portu;
  - **[nasze]** nowy cel przy zmianie `GetRoutineTime` (jak `planDay` ludzi), nie po 2160 s.
- **[częściowo]** Strefy nawigacji z GUID są czytane tylko z plików `navzone` / `navpath` / `_nav_` (od Fix 1780 wszystkie
  z `gCNavZone_PS`, nie tylko o nazwie „NavZone”); czy `.xnav` zna jeszcze inne, pokaże log `navareas … N of its M zones`. Punkt poza znanymi strefami: `CanGoto` wraca do własnego szukania drogi.
- **[częściowo]** Kotwice (`gCAnchor_PS`): `gCInteraction_PS.AnchorPoint` grupuje punkty interakcji rutyny i
  `HaveABreak` rozpoznaje cel z kotwicą. Nadal brak wyboru punktu docelowego kotwicy, `UserCount`/`MaxUsers`,
  wędrówki (typ 1) i patrolu (typ 2); dane gry są rzadkie.
- **[zgad] Fix 957–961:** lista informacji osoby bez informacji
  PC_Hero; `ZS_Lee_Teleport` bez ruchu rzucania i przedmiotu w ręce (tylko teleport gracza); `ZS_FollowNPC` biegnie
  ponad 600 cm (argumenty `_AI_Goto_Ext` nieodczytane); `ZS_TravelToDestination` liczy cel jak rutyna dnia.
- **[zgad] Rutyny dnia (Fix 820–827, `src/routine.cpp`):**
  - punkty interakcji `gCInteraction_PS.AnchorPoint` są czytane i przy kotwicy wybierane z jej grupy;
    bez kotwicy nadal przybliżamy strefę promieniem 1000 cm (w DLL nieznalezione; strefę punktu daje teraz
    `navGetZone`, Fix 1139, jeszcze tu nieużyte); `HaveABreak` omija przerwę przy kotwicy;
  - gesty rozmowy to przybliżenie: zwykle `Say_Ambient`, czasem gest przypisany nazwie NPC; ruchu dla konkretnej
    kwestii nie da się ustalić z danych dostępnych w porcie, a gesty gniewu, smutku i błagania nie są dobierane;
  - punkty: pas wysokości ± 300 cm (nasze, w DLL nieznalezione); „bohater na punkcie” = suma kół DCC (Fix 1144),
    od którego punktu liczona odległość – zgadywane;
  - Fix 1141: punkt nieosiągnięty = `GotoStatus` 11, stan kończy się bez czynności; próg `DAT_10308028` nieodczytany
    (port: 150 cm); statusu 15 (`ZS_Deadlock`, 3 s szukania `FindWay`) planer portu nie daje;
  - `SendPerceptionPreach`: zasięg 2000 cm; strażnik bramy = NPC z punktem straży;
  - głaz orków: faza = długość ruchu albo 3 s;
  - `_AI_EnjoyItems` (Fix 1328): u siedzących przy ognisku `use_begin`/`use_loop`/`use_end` co 2–6 s (przerwa zgadywana),
    faza 4 = Begin i 6 = End odczytane z kolejności, wyliczenie faz nie spisane; w rutynach dnia od Fix 1332;
  - `_AI_Enjoy` na siedząco (Fix 1325, nasze): przedmiot bez własnego ruchu siedzenia z nim w plikach jest losowany
    ponownie z listy `FUN_1000b010`, a bez żadnego takiego ruchu postać siedzi z pustymi rękami. Na PC: nieodczytane,
    jaki ruch gra daje do przedmiotu bez pasującego pliku;
  - ruch siedzenia z przedmiotem (Fix 1331): według `gEUseType` szablonu (Bowl, Bread, Cup, Fruit, Meat, Potion, Smoke);
    do butelki (21 Bottle) gra nie ma pliku siedzenia, więc nie jest dawana na siedząco; `HoldRight_Begin/End` grane
    w rutynach od Fix 1332 (u przyjaciół przy ognisku jeszcze nie), `Ambient_Ambient` port jeszcze nie gra;
  - wejście/wyjście z czynności w rutynach (Fix 1332): `_Begin`/`_End` jak u bohatera; przy kilku wariantach pliku wybór
    nasz (bez broni, przodem); przerwanie rutyny reakcją (rozmowa, walka) nie gra wstawania; korzeń ruchu siadania nie
    przesuwa postaci (stoi już w pozie `gCNavOffset_PS`) – do sprawdzenia, czy nie „skacze”;
  - ~~efekty klatek ruchu (Fix 1334): port nie czyta, w której klatce ruchu gra uruchamia efekt (`UpdateFrameEffects`);
    kowadło raz na pętlę, piła w połowie pętli – zgadywane; pozostałe prace (rąbanie, kilof, miotła, bęben orków) bez
    dźwięku~~ – Fix 1617: efekty klatek z nagłówka `.xmot` (kowadło i piła w klatkach ruchu, gdy je ma; zgadywane czasy
    tylko bez nich); `PS_Interact_SawLog` wzorowane na innych pracach, treść nieodczytana;
  - **[nasze]** (Fix 1617) efekty klatek, które port dalej uruchamia sam (świst ciosu, łuk Fix 1481, kroki, fale Fix 1618,
    wyciąganie broni, drzwi, beczka i zsuwanie bohatera), są w klatkach pomijane (linia `the port's own trigger` w logu);
    znaczniki `[F]`/`[R]` i przedrostek `aktor:` port obcina przed szukaniem w `g3.efm` (jak czyta je moduł efektów gry –
    nieodczytane); aktor z `aktor:` porównywany z nazwą/rodzajem postaci (pliku aktora port nie trzyma);
  - `HasSVMBlock("Speech")`: według próbek `svm_<głos>_speech*`;
  - `OnSleep`: „strefa SI typu 1” = dom prywatny bohatera;
  - akcja 122 Ambient = stanie;
  - pliki ruchów według słowa akcji (pętla `hero_*`; u orków ruchy ich rodzaju, mogą brakować).
- **[zgad]** Stworzenia (Fix 700–703): `GetRandomNavigationPoint` – punkt losowy w kole na ziemi (nawigacji silnika
  nie czytamy); ~~prędkość chodu 150 i biegu 450 cm/s~~ (Fix 1653: `ForwardSpeedMax` z szablonu i tryb ruchu); utknięcie 3 s kończy dojście;
  pliki ruchów EatGround/Warn/SleepGround szukane po nazwie akcji (pętla). Walka stworzenia o ciało z innym NPC
  (`OnEatBody_Perception` wobec innych) i polowanie na inne stworzenia (`AssessTarget` 14 Prey) – zostają silnikowi
  walki portu (tylko wobec bohatera).
- **[zgad]** Fix 1139: domyślne `TopToleranz` / `BottomToleranz` (gdy plik ich nie ma) = 400 cm (`DAT_103080fc`,
  `DAT_102baea0` nieodczytane). W plikach z próbek zawsze są. Fix 1142: wybór PrefPath i wejście w nią uproszczone
  (stałe `DAT_10308118/20/28/40/48`, `DAT_10308340` nieodczytane). Fix 1143: rzut na brzegi ujścia ograniczony do
  0,1–0,9 (zgadywane).
- **[zgad]** Graf dróg z `.xnav` (Fix 514): węzeł połączenia przyczepiany do najbliższego punktu ścieżki z plików
  `.node` (do 10 m) – nasze, bo port nie zna GUID-ów ścieżek z `.node`; droga powrotna idzie wzdłuż punktów
  ścieżki, prosto tylko gdy koniec nie znalazł ścieżki. Wejście w graf: połączenia w strefie, w której stoi NPC, i
  6 najbliższych punktów w 40 m (nasze; gra szuka strefy przez `GetZone`).
- **[zgad]** Kolizja ze świata to trójkąty modeli, nie kształty gry: `eCCollisionShape_PS` z gotowymi siatkami
  `.xnvmsh` (`_compiledPhysic.pak`) nie jest czytane. Części z maską alfa liczą się do kolizji tylko u encji z
  kształtem kolizji (Fix 515) – które z nich gra naprawdę blokuje, nie wiadomo.
- **[zgad]** Tolerancja wysokości NegZone / kół w `blocked`: od Fix 1139 pasmo wysokości ich strefy; ± 4 m zostaje
  tylko dla NegZone / koła ze strefy, której port nie czyta.
- **[zgad]** Rutyny dnia (`World::planDay`): tabela godzin 0–6 sen, 6–20 praca, 20–24 odpoczynek; jednostka czasu
  czekania (2160 jako sekundy gry) zgadywana.
- **[zgad]** Narzędzia pracy (Fix 626): siekiera drwala w prawej ręce (gra daje ją przez `_AI_HoldInventoryItems`,
  slot nieodczytany); położenie przedmiotu w slocie bez przesunięć z szablonu. `ZS_Break` i `_AI_Enjoy` – Fix 820–827.
- **[zgad]** Fix 1087: `ZS_HealSelf` po walce (`ContinueRoutine`, życie ≤ 60 %) leczy od razu, bez ruchu rzucania
  `It_Spell_Healing` ani picia mikstury; członek drużyny bez mikstury i nie klasy 1 / 2 – nic (co robi `_AI_UseItem` bez
  przedmiotu, nieodczytane). `ZS_HealSelf_Cast` (0x100a6cb0: przy `FUN_10003240` = 3, czyli konfiguracji broni 6 =
  magia po `_AI_HoldItems It_Spell_Healing`; cel = ona sama, `GetCastAction`, 0x2d tylko w 20 % jako PowerCast, `_AI_Cast`,
  potem `ContinueRoutine`) – leczenie jest, ruchu rzucania NPC poza walką port nie gra.
- **[nasze]** Bez `.xnav` stare łączenie końców ścieżek (8 m, końce w jednej strefie) – tylko zapas; gra zawsze ma `.xnav`.
- **[nasze]** Gdy omijanie NegZones / kół przeszkód nie pozwala dojść do celu, droga jest liczona drugi raz bez nich
  (Fix 516). Gra tego nie robi (`FindWay` bez drogi → status 10), ale jej postacie idą przez strefę omijaniem, nie siatką
  portu. Od Fix 1140 bez drugiego liczenia, gdy strefy startu i celu leżą w różnych sieciach (status 9).

## Prawo i porządek: przestępstwa, kradzież, pokoje, miasta
- **[nasze]** (Fix 904–905, 1314) Skrzynia bez strefy SI z właścicielem nadal ma naszą regułę zastępczą: kto ją widzi z 10 m, atakuje (powód 5). Skrypt gry (`IsBotheredByPlayerTheftOf` 0x10030840) tam nikogo nie wzywa. Zostaje na życzenie użytkownika (1.01) – nie usuwać. Taka sama reguła dla przedmiotów (Fix 1349) usunięta w Fix 1684.
- **[nasze]** (Fix 1348) Podpowiedzi wymagań po odpowiedziach na wieści strażnika (przekupstwo/tłumaczenie/prowokacja) i brak „Koniec” w tej chwili rozmowy (odczyt `ChildMode` – zgadywany).
- **[zgad]** (Fix 1347) Odpowiedzi bohatera na wieści strażnika (`DIA_BRIBE`/`DIA_EXCUSE`/`DIA_PROVOKE`) pokazywane tylko w rozmowie ze strażnikiem albo szefem (`NpcType` 1/2).
- **[zgad]** (Fix 1346) Z ważnych rozmów bohatera (`PC_Hero`, typ 1) do każdej postaci dołączane są tylko te z warunkiem 31/32 (wieści o przestępstwach). Co dokładnie `GetInfoList` dołącza – nieodczytane.
- **[zgad]** (Fix 1340) Blok SVM `GuardAndBoss` (`HasSVMBlock`, potrzebny `HasGuardNews`) = głos ma nagrania `KnownTheft`/`FirstTheft`/`KnownMurder`/`FirstMurder`. Bloków SVM port nie czyta.
- **[zgad]** (Fix 915) Reakcja na intruza (minięcie strażnika bramy bez reputacji 75): reaguje cała strona strażników w 30 m (też król i niewolnicy w zamku Vengardu). Kto naprawdę reaguje w `ZS_ReactToZone` – do sprawdzenia z nagraniem z PC.
- **[nasze]** (Fix 1260) Przyjaciele bohatera (Gorn, Milten, Lester, Lares, Lee, Diego, po nazwie encji) mają go za neutralnego: nie atakują za przestępstwo (kradzież, skrzynia, morderstwo, powalenie, strefa); tylko pojedynek (17) i arena (18). Na prośbę gracza – w żadnym trybie gry się na niego nie rzucali; reguły z DLL nie odczytano.

- **[nasze]** (Fix 1450) Intruz miasta puszczony, gdy bohater jest ≥ 5 m poza strefami z właścicielem (poziom ≥ 2), mierzone do krawędzi strefy (życzenie użytkownika). Gra: `OnAttack` 0x100147c0 – nastawienie strefy, w której bohater stoi (≠ 3 → `WaitForFlee`), bez progu 5 m; port wciąż trzyma intruza bramą (Fix 915). `World::heroOutsideOwnedZones`.
- **[nasze]** (Fix 1451) Strażnik bramy patrzy na bohatera z 4 m (Fix 1452; było 20 m) i zagaduje z 2 m (gra: rozmowa w 500 cm, `DAT_10107420`; obracania się nie ma) – życzenie użytkownika. `kGuardSpeak` w `src/viewer_crime.cpp`.
- **[brak]** ~~`FinishingAttack` (`Action` 15), `LastFightAgainstPlayer`~~ (bohater od Fix 1289, NPC – Fix 1610), efekty stanu
  (`HasStatusEffects`) i jakość przedmiotu (`GetQuality`). `IsDropped` rozpoznaje przedmioty upuszczone przez NPC,
  także po wczytaniu zapisu; pozostałe źródła upuszczania nie są jeszcze obsługiwane.
- **[do sprawdzenia]** Ucieczka orków z Ardei (Fix 1221–1225, 1686): na PC biegną za wioskę na NE między punktami ok. (96430, −7620) i
  (92720, −5920) (`docs/walka.md`) bez przerwy, od nikogo. Port bierze te same dwa punkty gry (Fix 1686) – do sprawdzenia w
  logu, czy do nich dobiega. **[nasze]**: punkt nieosiągalny dla portu pomijany (gra tego nie ma), droga z `navRoute` / `roadRoute`,
  wyjście najpierw jedną z dwóch bram (życzenie użytkownika, Fix 1688 – nie usuwać), a za bramą bieg do Vengardu i bieganie wokół
  jego bariery magicznej, po zewnętrznej stronie (życzenie użytkownika, Fix 1692/1695, zapasowo miejsce 150 m od bramy: Fix 1702 – nie usuwać; 50 m, 10 m i 4 miejsca – nasze), droga do bram z mapy wyjść (`ardea_exits.cpp`, Fix 1754: pola 50 cm, kwadrat 160 m), ochrona ludzi Ardei, aż ork wyjdzie ze wsi.
- **[zgad]** (Fix 1314) Reddock nie miało u nas stref z właścicielem (Fix 1780: ma 8, pod nazwą „Nav_Zone”; gdy log potwierdzi, że
  działają, ta zastępcza reguła może być zbędna). Obserwowanie (`ZS_ObserveSuspect`) przy cudzej skrzyni robią
  ci, którzy widzieliby kradzież (zasięg i widoczność jak przy kradzieży), gdy bohater celuje w skrzynię z 3 m albo przy niej klęczy.
  Na PC tak było (Marlo, Sebastian), ale co to uruchamia w silniku, nie wiadomo. Atakujący czekają, aż bohater odejdzie
  od skrzyni (`ZS_Attack_WaitForDialog`, jak Marlo na PC); warunku z `OnAttack` nie odczytano.
- **[zgad]** `ZS_Flee`: strefa punktu z położenia (`navGetZone`), jak `GetZone` w `CompileStaticNavigationScene`, ale
  porównanie sieci na sieci portu (`roads.areas[].cluster`). Zapas `GetEntities` to encje, które port zna: punkty
  interakcji, siedzenia, punkty ucieczki oraz skrzynie, drzwi, łóżka, pulpity, kowadła, kapliczki, głazy i rzeczy do
  użycia wczytanych komórek, w ROI bohatera (inne encje `gCInteraction_PS` – nieczytane). Prędkość sprintu / biegu bez
  `ForwardSpeedMax` / `FastModifier` w szablonie: 450 (500) × 1,4 (zapasy walki; domyślne wartości klasy nieodczytane).
  `GoBack` biegnie prosto od napastnika (cel jego `_AI_Goto_Ext` typ 2 nieodczytany). Koniec ucieczki, gdy napastnik
  leży (nasze). Przerwa kwestii 5 s na postać (nasze; rodzaje przerw 0x1000bc20 nieodczytane). Zwierzęta
  (`IsAmbientCreature`, `CanAttack` 0x10057ce0) po ciosie nie uciekają.
- **[brak]** `GetProtection` z DLL – gałąź
  zrównoważenia alternatywnego czyta obiekt zbroi silnika wprost; zostaje `rules::heroProtection`. Reszta
  `AssessHit` z DLL (zatrzymanie w kodzie CRT 0x100bee3a).
- **[brak]** Polecenia rozmów jeszcze bez wersji portu (odczytane, `docs/walka.md`): `Wear`,
  `FullStop`, `Humanize`, `Excuse` / `Bribe` / `SayGuardNews` / `SayBossNews` (polecenia SI `_AI_*`),
  `DecreaseRevolCount` (`PoliticalCrimeCount`), `MoveTo` (37: `Entity::MoveTo(Entity2)` – w danych rozmów nieużywane), `Set*Point`.
  **[zgad] Spawn** (56, Fix 1213, odczyt z surowej DLL – `docs/walka.md` „Spawn”): kąty `wrot`/`lrot` w radianach i ze znakiem
  obrotu portu, pokazywany tylko obrót Y; obrót encji świata (nie postaci) przy `lrot` = 0; przedmiot ma ciało sztywne (spada
  jak upuszczony, bez `SetLinearVelocity(0,200,0)` przy `wposg`/`lposg`), VFX i postać nie (promień w dół 1000 cm);
  `GetWord`/`CountWords` przycinają i pomijają puste słowa, `Contains` z wielkością liter. **[brak]** szablony spoza VFX,
  przedmiotów i postaci/stworzeń znanych portowi (log `-> not made`); VFX to sam emiter cząsteczek, nie trwała encja (nie wraca po wczytaniu);
  zabite postacie ze Spawn nie zostają w zapisie jako ciała. `ShowPicture` tylko z obrazów `g3.igl`
  (inne nazwy – log `not in g3.igl`). `Use` postaci i `SaySound` bez ruchu. `SetSlavery/Mob/PartyEnabled` i `SetClass`
  tylko zapamiętane (warunki rozmów, które je czytają, jeszcze nie).
- **[częściowo] Fix 1002** `ZS_ObserveSuspect` (0x1001e570): siedząca/leżąca/klęcząca postać (AniState 6–9), która ma
  bohatera w polu widzenia (`IsInFOV`), zostaje na miejscu i po końcu obserwacji wraca do tego, co robiła. **[zgad]**
  pole widzenia = półprzestrzeń przed postacią (kąt `IsInFOV` nieodczytany). **[brak]** obrót głowy
  (`SetLookAtTarget`) – port nie ma patrzenia głową dla postaci. `ZS_ReactToZone`: `_AI_SelectWeapon` (broń w ręku) nie pokazany;
  okrzyk `FUN_1000baf0` gra zawsze (warunek nieodczytany).
- **[dane]** Pokój, którego właściciela (GUID) nie znaleźliśmy, jest pomijany – tak jak w DLL (Fix 1155: najpierw encje
  tej samej komórki). Potrzebny log z wejścia do Reddock: linie `cell …: AI zones …` i `… owner GUID … not found`.
- **[zgad]** `IsFreeLOS`: postać 180 cm wysokości, oczy 135 cm nad stopami (gra: ¾ wysokości pudła modelu, pudeł nie
  czytamy); promień zatrzymuje tylko statyczny świat (gra: też postacie i rzeczy ruchome).
- **[zgad]** `GetZone` zna tylko pokoje z właścicielem; inne strefy nawigacji skrypty widzą jako brak (wtedy liczy się
  linia wzroku). Wolna strefa mniejsza od strzeżonej daje „brak”, jak w grze (Fix 1780); wysokości też z gry.
- **[zgad]** Które zestawy właściwości ma postać gry: 14, 21, Damage, EventFilter, 108 zostawione włączone.
- **[zgad]** `CombatState` = 1 dla walczących z bohaterem.
- **[zgad]** Fix 1154: komunikat `gCInfo_PS::Give` – łącznik między liczbą a nazwą przedmiotu („N x ”) i kolejność
  przy złocie („N ” + `GO_GoldTaken`) nieczytelne w dekompilacji. **[brak]** Postać przemieniona (`IsTransformed`) –
  inna gałąź `GetTheft` pominięta.
- **[zgad]** `gCSVMManager::GetStringID` zwraca sam klucz (używa go tylko `_AI_Say`); `FormatSampleName` składa
  `SVM_<głos>_<klucz>`. Ruch ust kwestii SVM port bierze z `.xlip` o nazwie pliku dźwięku (Fix 663); samo
  `StartFacialAni` silnika (mimika poza ustami) pomijane.
- **[zgad]** Powód ataku w walce, którą port zaczyna sam: 9 `ReactToDamage`, gdy cel atakuje tę postać (albo
  bohater ją uderzył), inaczej 12 `Enemy` (gra ustawia go w `AssessHit` / `AssessTarget` – tych port nie woła).
  Okrzyk raz na 3 s na postać (nasze), dalej przerwa 0x1000bc20 z DLL. Same okrzyki walki milczą (Fix 1690, życzenie użytkownika).
- **[zgad]** Powód ataku postaci znany tylko, gdy ustawiły go skrypty z DLL; wrogowie portu (bandyci, potwory) mają
  0 None. Fokus bohatera dla `AssessMurder`: postać, z którą może mówić / ciało do przeszukania.
- **[zgad]** `InfoWait`: `ID1` w milisekundach (licznik jednostki skryptu rośnie o czas klatki × stałą Game.dll
  0x10308038, nieodczytaną). Log `info …: InfoWait N` – porównać długość pauzy z PC.
- **[zgad]** Kto widzi bohatera w pokoju (`zonesUpdate`): żywe, spokojne postacie do 1500 cm, ±400 cm w pionie, z wolną
  linią – zasięgów percepcji silnika nie odczytano; co 0,5 s.
- **[zgad]** `GetDirectionTo`: wektor w układzie świata (y w górę); układ gry nieodczytany. `PlayerFame` miasta =
  reputacja `ModReputEnc` o jego nazwie. `GetPoliticalFame` od Fix 680 czyta sławę stronnictwa trzymaną przez port.
- **[zgad]** Spanie (Fix 615): właściciel rozmów łóżka = nazwa modelu (sprawdzić z `story: infos with Sleep by owner`);
  ruchy łóżka wybierane po nazwach (`hero bed motions`), miejsce = początek obiektu łóżka, kierunek = jego oś z (jak
  ławki); ściemnienie ekranu nasze; odłożenie pochodni nie grane; nazwy `FO_Bed` / `FO_SleepGround` zgadywane (inaczej
  „Łóżko” / „Posłanie”). Łóżko zajęte przez postać nie jest sprawdzane.
- **[nasze]** Bez DLL morderstwo liczy się tylko przy zabiciu pokojowej osoby (świadkowie do 15 m, jak inne
  przestępstwa).
- **[nasz dodatek]** Fix 671: obserwowanie i wyrzucanie z domu tylko w prywatnych domach (wybór użytkownika). Reakcja
  na broń od Fix 875 działa wszędzie do 700 cm, jak w `Script_Game.dll` (0x1002f780).
  Fix 904 dodaje fallback kradzieży na otwartym terenie: brak strefy AI nie usuwa przestępstwa, jeśli można
  przypisać enklawę najbliższej osoby; widoczny żywy NPC w promieniu 10 m i 3 m wysokości uruchamia reakcję
  Kradzież 3.
  Fix 905 dodaje fallback śledzenia kradzieży skrzyń i usuwa błędne werbowanie spokojnych NPC do walki tylko
  dlatego, że bohater dobył broń. Po ogłuszeniu bohatera wcześniejsze walki są kończone; przeciwnik nie powinien
  automatycznie ponawiać ataku po wstaniu.
- **Miasta i powstania (Fix 812–819 – z `Script_Game.dll`; zostało):**
  - **[zgad]** `FindSpawnPose`/`StartGoto` do gracza: dalecy członkowie miasta (do 10) nie idą sami, tylko dołączają do
    bitwy miasta portu (jej walczący szukają wrogów w całym mieście – nasze odległości z Ardei).
  - **[zgad]** Fix 1150: `OnRevolutionAttack` / `FUN_1000a070` dla obrońców napadu i powstania (Hamlar, towarzysze):
    „wróg” to druga drużyna walki portu zamiast `GetAttitude` 4–5; bez gałęzi strzelców (`FUN_10003240` == 1), bez
    podziału wrogów według rodzaju broni (2/3 najpierw) i bez celu z `PSFocus` gracza (port go nie prowadzi).
    Orkowie napadu wybierają cel dalej walką portu (bohater i drużyna 0 w 30 m).
  - **[zgad]** `ZS_Applaud` po `ZS_RevolutionSuccess`: gest rozmowy 2,5 s (długość stanu nieodczytana tutaj).
  - **[zgad]** `DeliveryAmounts` brakujące w pliku `.quest`: 1 (wartość domyślna nieodczytana).
  - **[brak]** `NotifyEnclave` powód 1 (`_AI_Excuse`) – port nie ma `_AI_Excuse`; spis zadań `gCQuestManager_PS`
    (zadanie 7 FollowNpc członka, za którym szedł gracz → 6 Lost) – `GetInstance` daje 0.
  - **[częściowo]** Muzyka `HandleMusicSituation`: rewolucja gra przy bitwie miasta portu (`battleAt`, nie przy każdym członku miasta w statusie 1); zwycięstwo od Fix 996 czeka na członka miasta w 30 m od gracza (jak w DLL), raz (MusicPlayed).
  - **[zgad]** Członkowie bez znalezionej encji miasta (GUID `Enclave` spoza plików z `gCEnclave_PS`): miasto ich sektora.
  - **[dane]** Fix 862: GUID miasta to własny identyfikator encji (`eCEntity::ReadV63` → `eCNode::Read`), zapisany
    przed jej nazwą i macierzami, więc należy do encji *za* nim (wcześniej port brał poprzednią: Ardea → „Vangard”).
    Sprawdzić w logu: `enclave GUIDs: … by the town's own ID before its matrices`, `enclave of Ardea_Orkboss: … -> Ardea`,
    `NotifyEnclave … reason 2 … = 1` i `IsDeadlyDamage PC_Hero -> Orc_GameStartRaider_* = 1`. Uwaga: zmienia też
    przypisanie wszystkich innych miast (liczby członków w linii `enclave members`).
  - **[zgad]** Fix 869: test z 12.12 pokazał, że wzór Fix 862 nie trafił żadnego miasta („0 by the town's own ID”), a
    GUID najeźdźców dalej szedł do „Vangard” (pierwsze wystąpienie GUID-u to odwołanie, nie własny identyfikator).
    Teraz port sprawdza wszystkie wystąpienia i bierze to, po którym macierze encji stoją 24–56 bajtów dalej. Okno
    jest nasze (zgadywane). Prawdziwy odstęp i odstęp z odczytanych flag są w logu (`enclave of Ardea_Orkboss: … [own ID
    …, matrices N bytes on (flags read give M)]`). Gdy N ≠ M, poprawić odczyt flag `eCEntity::ReadV63` i zawęzić okno.
  - **[zgad]** Fix 864: `PSCharacterMovement::IsJumping` = bohater nad ziemią i poza wodą (port nie odróżnia skoku od
    spadania).
  - **[brak]** `Attack Revolution` przy bossie: `NotifyEnclave` z powodem 1 (Fix 831 nadaje tylko powód 19).
  - Najazd na Ardeę: status 2 z `NotifyEnclave` kończy najazd (`freedKnown`); zostaje też nasz warunek „wszyscy
    najeźdźcy leżą” jako zapas.
- `AddEnclaveTheftCount` (0x10060930) liczy kradzież przy podniesieniu przedmiotu (`PS_Normal_Take`) i przy zamknięciu
  skrzyni (`PS_Interact_Chest_Loop`) według DLL, bez świadków (Fix 836). **[brak]** Wywołania z innych skryptów
  (interpreter DLL) są tylko w logu (`SetPoliticalPlayerCrime` działa od Fix 842).
- **[gra]** Reakcja na pokój: `GetZoneAttitudeToPlayer` (0x1000f410) daje 1 (przyjazny) dla pokoju, którego właścicielem
  jest osoba, a nie miasto (właściciel bez `PSEnclave`) – wtedy `AssessPlayerZone` i `AssessPlayerEnterZone` nic nie
  robią. Reagują tylko pokoje miast. W domach osób działa ocena kradzieży (`IsBotheredByPlayerTheftOf`).

## Drużyna, prowadzenie, arena

- **[nasze]** Fix 1604 (prośba użytkownika): w trakcie walki bohatera na arenie (walka `OnArena` albo jej `ZS_Attack_Arena_End`, bohater w strefie areny) nikt poza przeciwnikiem nie atakuje bohatera – każde „atakuj bohatera” (`npcAttackHero`) i przypadkowy cios bohatera w widza zamienia się w oglądanie (`ZS_WatchFight` z miejscem widza), bez przestępstwa. Gra: widzowie walki z powodem 17/18 tylko komentują (`AssessDefeat` 0x10029fb0), ale cios w widza dałby `AssessAgressor`. Po walce widzowie klaszczą zwycięzcy i wracają do rutyn (gra: `ZS_Applaud` → `ZS_ObserveSuspect`, koniec po odejściu bohatera na 700 cm). Przyczyna ataków „po wygranej” z 25.12 nieznana (brak logu) – ta reguła je wyłącza.
- **[brak]** Fix 884: ~~w `OnTick` (0x100b0520) nie ma choroby (+1) ani temperatury miejsca (+2 bez `Perk_ResistHeat` /
  `Perk_ResistCold`) – port daje wtedy +10~~ – choroba Fix 1468, temperatura Fix 1474. Odnawianie życia (0x100b0360) i many (0x100b0790) przeniesione w Fix
  1085–1086; brak w nich bariery magicznej (−10) i zatrucia bohatera (−5), bo port ich nie ma u bohatera.
- **[zgad]** Fix 1153: tłum (`MobEnabled`) dalej niż 62000 cm od `Fireclan` odchodzi; pole +0x290 modułu z
  `FUN_100012e0` (rzutowanie na `eCWeatherAdmin`, znaczenie nieodczytane) port bierze jako ≠ 1. Sprawdzane raz na
  sekundę (w grze w wywołaniu zwrotnym stanu).
- **[zgad]** Bieg czy chód towarzysza i przewodnika (`_AI_Goto_Ext`, argumenty 0x10011e40 nieodczytane): port biegnie
  ponad 6 m. Wyjście z `ZS_GuidePlayer_Wait` po zbliżeniu bohatera na 800 cm jest z gry; „w polu widzenia” = przed
  przewodnikiem (połowa), kąt `Entity::IsInFOV` nieodczytany.
- **[zgad]** Członkowie drużyny dołączeni przez historię portu (bez `partytype`) są traktowani jak typ 1 Party
  (limit jednego w `CanJoinPlayerParty`, czekanie po teleporcie).
- **[zgad]** Wiadomość `WaitPlayerParty` to `GO_SlaveDismiss` – taki klucz podaje DLL, choć nazwa sugeruje niewolnika.
- Fix 1010 `[zgad]`: koniec stanu intruza 15 m od minionego stanowiska strażnika (po zewnętrznej stronie); wyjątek Kap Dun usunięty (Fix 1786). W `AssessActivePerception` (0x100295f0) strażnik każdego miasta atakuje (powód 10) dopiero po drugim ostrzeżeniu, gdy bohater jest o 80 cm bliżej punktu straży; kto obejdzie go bokiem, tego zatrzymują dopiero ludzie strefy (`ZS_ReactToZone`).
- **[nasze]** (Fix 1786, życzenie użytkownika) Strażnik bramy sam nie atakuje także w Kap Dun; po wejściu do strzeżonego domu reaguje strona strażników w 30 m (`ZS_ReactToZone`, atak po 8 s), puszcza 5 m za strefą. DLL: strażnik atakuje z powodem 10 (0x100295f0).
- **[zgad]** (Fix 1789) Głosy i odgłosy walki sprzed wczytania milkną od razu (oryginał wyłącza warstwy świata; czy z nimi milkną dźwięki encji, nie odczytano). Muzyka gra dalej (Fix 1687).
- **[nasze]** (Fix 1787) Podwórza strzeżone pod gołym niebem: `ZS_ReactToZone` ze skryptów działa tylko w miastach bez własnej strefy (Braga, Trelis); w pozostałych robi to łańcuch intruza (Fix 915).
- **[nasze]** (Fix 1784) Punkt rutyny, którego nie ma w plikach świata: gdy nie znaleziono żadnego z trzech, postać stoi u siebie (gra liczy same ustawione identyfikatory i próbuje iść do `None`).
- Fix 1042 `[zgad]`: intruz, który stał już w strefie miasta, przestaje nim być po wyjściu ze strefy którąkolwiek stroną i 15 m od stanowiska (bez warunku „zewnętrznej strony”). Dobicie intruza (powód 11): `GetZoneAttitudeToPlayer` liczone z miasta właściciela strefy, gdy właścicielem jest osoba (szef miasta, np. Varek) – w DLL osoba bez `PSEnclave` daje 1 i oszczędza bohatera; `Entity::GetAIZoneOwner` z `Script.dll` nieodczytane (do sprawdzenia po dekompilacji `Script.dll`).
- Fix 1009 `[zgad]`: strażnik bramy uznaje bohatera za wychodzącego (Behind), gdy jest bliżej środka miasta (średnie miejsce jego mieszkańców) niż punkt strażnika.
- Fix 915 `[zgad]`: miasto uznajemy za strefę intruza dopiero po minięciu strażnika (Behind), promień miasta 60 m wokół środka i zasięg reakcji 30 m to nasze; na PC strefą jest miasto jako strefa `PSEnclave` (wejście bohatera, `AssessPlayerEnterZone`), jej wielokąta port nie czyta. Zabicie przy powodzie 11 bez ruchu `FinishingAttack` (animacji dobicia).
- Fix 917 `[zgad]`: porzucenie pościgu z powodem 11 po wyjściu z miasta wg logu PC; dokładny warunek DLL i strefa miasta (nie 60 m od środka) do odczytania z logu stref (Fix 916).
- Fix 918 `[zgad]`: strefa miasta = największa zewnętrzna strefa typu 0 o poziomie ≥ 2 i polu ≥ 200 m2; właściciel strefy (osoba, np. Varek) nie jest sprawdzany, choć wg DLL o reakcji decyduje `PSEnclave`.
- **[zgad]** Krwawy ekran przy niskim życiu (Fix 944): próg 30%, siła i puls zgadnięte; w DLL nie znaleziono progu ani obrazka efektu
  (może być w zasobach GUI/efektów, `skan.py` pokaże nazwy z `blood`/`vignette`). Do poprawy po porównaniu z PC.
- **[zgad]** Fix 965: właściciel GUID-u szablonu wybierany regułą (miejsce własnego GUID-u w nagłówku, potem najmniej GUID-ów);
  przy teleporcie nie przenosimy `Smn_Light`, nie gasimy `Smn_Mist`, nie zdejmujemy `Smn_Timebubble`.
- **[nasze]** Członek drużyny poza zasięgiem przetwarzania (`Entity.ROI`) staje obok bohatera. Skrypty gry tego nie
  robią, a co robi silnik z członkami daleko – nieodczytane. Od Fix 686 nie dzieje się to w zasięgu wzroku.
- **[nasze]** Fix 976, 1643–1645: ognik (opcja) nie należy do Gothic 3 – odtwarza `Union_Ognik.vdf` (`docs/formats.md`). Nasze w nim:
  przedmiot u Sebastiana (5000 złota, sprzedaż 1500) zamiast klawiszy LSHIFT+F5; miękka kropka zamiast `AURA.TGA` / `GROUNDFOG.TGA`
  i przygaszenie cząsteczek pod HDR; brak dźwięków `WSP_*`; kolizja promieniem 25 cm; przelot nad tym, co niższe od 136 cm, i 30 s (albo
  do odejścia bohatera o 5 m) pomijania każdej rzeczy, do której nie doleciał (Fix 1685); odsunięcie od kamery na 1,5 m; „Złoto i inne” jako opcja. **[zgad]** wysokość środka ciała bohatera 90 cm, `shpDim` kuli jako promień.
- **[nasze]** Fix 1713: ognik zostawia cudze. Strefy `gCAIZone_PS` z danych; poza nimi nasze: pokoje miast bez właściciela, 8 m od miejsca
  spania i 4 m od domowego miejsca pracy / straganu żyjącej niewrogiej postaci (punkty dnia), 1 m zapasu przy ścianie. Gra sama takich
  miejsc (Reddock, Braga, Mora Sul, Okara) za cudze nie uważa – kradzież bohatera bez zmian.
- Fix 942: klucze linii strażnika bramy (`DontGoFurther`, `ISaidDontGoFurther`) dopasowane po nazwach do opisu użytkownika `[zgad]`; podział na 2 ostrzeżenia też. Fix 938: dobijanie bohatera przy powodach 12/13/19/20 wg `HasAttackReasonToKill`; strażnik bramy (10) nadal tylko powala `[nasze]` (PC). Fix 936: koniec ataku od razu po wyjściu ze strefy `[nasze]` (PC: czekają w WaitForFlee ok. 6 s). Fix 934: GetZone nie sprawdza wysokości dla stref z `UnlimitedHeight`, ale w logu każda strefa ma `no` (czytnik albo znaczenie do sprawdzenia); limit ±250 cm `[zgad]`. 

## Rozmowy i zadania

- **[nasze]** Fix 1569–1572 (menedżer zadań z `Game.dll`, opis w `docs/formats.md`, „Menedżer zadań”): Report (1) –
  rozmowa Delivery otwarta tylko u postaci z listy z niepełnym licznikiem (gra: samo Running; u nas się nie powtarza),
  Report bez `DeliveryEntities` kończy się rozmową (gra nic by nie liczyła); zliczani powaleni i zabici to różne osoby
  (`recordQuestOpponent`, gra liczy każde zdarzenie); zapasowe sprawdzanie celów co 0,5 s (`storyUpdate`) zostaje dla
  starych zapisów, a własne reguły portu (DriveAway przez powalenie, BringNpc 20 m, EnterArea 7 m bez strefy nawigacji)
  kończą tylko zadania bez rozmowy Delivery (gra BringNpc bez takiej rozmowy nie kończy wcale). Powalenie celu areny
  liczy się tylko w arenie w walce (gra: przy zadaniu Running gdziekolwiek).
- **[zgad]** Fix 1572: odległości warunku Delivery (BringNpc 2000 cm, FollowNpc 500 cm) liczone od pozycji encji celu
  w plikach świata, gdy nie jest postacią (`World::entityPos`, pierwsze znalezione miejsce o tej nazwie); drużyna
  bohatera = znacznik `G3A_Party_<postać>` portu (gra: `gCParty_PS` z przywódcą-graczem). **[nasze]** FollowNpc: rozmowa
  oddania otwarta także, gdy przewodnik portu skończył prowadzenie (`G3A_Arrived_`), choćby stanął dalej niż 500 cm.
- **[nasze]** Fix 1573: FollowNpc, gdy port nie znajdzie `DestinationEntity` w plikach świata – rozmowa oddania czeka
  na dojście przewodnika (`G3A_Arrived_`); gra przy braku celu otwiera ją od razu (u niej cel zawsze istnieje).
- **[nasze]** Fix 1574: tester rozmów (`test dialogs`, strażnik co 2 s, sprawdzenie po wczytaniu) – narzędzie testowe
  portu, gra go nie ma. Liczy na założeniach przejścia fabuły (Fix 1204); „zamknięta na zawsze” według przejść
  `gCQuest_PS::SetStatus` (0x10157840) i warunków `AreConditionsFulfilled`.
- **[zgad]** Fix 1577: przejście fabuły bierze w rozmowie pierwszy wybór z menu (rozmowy ważne, potem `SortInfosCbk`:
  typ warunku, `SortID`) – gracz może wybrać inaczej; wzajemnie wykluczające się wybory i tak są w osobnych gałęziach.
- **[nasze]** Fix 1576: rozmowy z folderu `Test_Quests/` uznane za testowe twórców (nazwa folderu z danych; osoby
  `Auftraggeber`, `FidelCastro`, `Talkmaster` nie stoją w żadnym pliku świata) – przejście i tester ich nie grają.
- **[nasze]** Fix 1578: „niepewne” w testerze rozmów – nieosiągnięte stąd, ale niezamknięte na zawsze według stanu gry.
- **[nasze]** Fix 1575: strażnik rozmów ważnych – progi 6 m i 20 s (osoba z otwartą rozmową typu 1/2 obok bohatera,
  która nie zaczęła rozmowy) to nasze progi testowe; zasięgu `AssessActivePerception` z DLL nie odczytano.
- **[zgad]** Fix 1207: podniesienie ze świata liczy w `OnReceiveItem` ilość stosu (gra w `InsertStack` podaje 1 – dla
  pojedynczych rzeczy świata to samo); czy podnoszenie idzie przez `InsertStack`, czy `TransferItemsTo` – nieodczytane.
  Zużycie przedmiotu (jedzenie, użycie) nie zmniejsza liczników (to nie przeniesienie – `DeleteItems`/zużycie nie woła
  `NotifyQuestManager` w odczytanym kodzie). Nazwy przedmiotów porównywane bez wielkości liter (gra: `bCString ==`).
  Log: `quest: <zadanie> Delivery to PC_Hero fulfilled (N x przedmiot) - CheckDeliveryEntitiesStatus …` i
  `quest: <zadanie> (HasItems to …) OnReceiveItem …: counters …`.
- **[nasze]** Fix 1207: gra zapisana przed Fix 1207 nie ma liczników otrzymanych przedmiotów – raz, przy wczytaniu, zadania
  HasItems do `PC_Hero` (Open/Running/Lost) biorą jako liczniki to, co bohater ma w torbie (log `quest: loaded game:
  HasItems quests to PC_Hero counted from the bag`).
- ~~Liczniki `OnNPCDefeated` (typ 3 poza areną)~~ – są (`Dialogs::recordQuestOpponent` w `onDefeat`), sprawdzone 22.12. (`OnNPCKilled`: Fix 1136, `OnSpellCast`: Fix 1137,
  `OnEnter`: Fix 851, `OnEnclaveStateChanged`: Fix 700, `OnReceiveItem`: Fix 1207 – podniesienie, łup, handel, `Give` w rozmowie;
  `DropStack` bohatera – port nie ma wyrzucania przedmiotów.)
- **[dane]** Fix 1204–1205: przejście fabuły (`test story`, `story.txt`) czeka na pierwszy przebieg na danych gry – sprawdzić
  liczby rozmów osiągniętych, gałęzie `side:*` / `end:*` i listę „GDZIE FABUŁA UTYKA”; przyczyny [a] to rzeczy do zrobienia.
- **[zgad]** Fix 1137: `OnSpellCast` porównuje `SpellName` z nazwą szablonu czaru bez wielkości liter (bCString::Compare
  nieodczytany); tylko czary bohatera z celem-postacią. Log `quest: gCQuestManager_PS::OnSpellCast`.
- **[zgad]** Fix 1135: `PERM_NEWS` ustawiany przy każdej rozmowie (w grze w `ZS_Talk` gracza – czy ten stan biegnie też,
  gdy rozmowę zaczyna postać, nieodczytane).
- **[zgadywane, Fix 624]** Arena: obszar areny = strefa nawigacji o nazwie `DestinationEntity` albo (Fix 1785) własny
  wielokąt tej encji; bez niego okrąg miejsc widzów wokół niej, a bez nich 1000 cm (zgadnięte). Porażka bohatera (`OnNPCDefeated` → Lost) i śmierć
  przeciwnika (`OnNPCKilled` → Failed) od Fix 689. Stan areny w zapisie od Fix 1794. `gCArena_PS::Status`
  (ustawiany przez silnik) port zastępuje własnym sprawdzaniem obszaru.
- **[zgad]** Nazwy w nagrodach: `PoliticalSuccess` / `EnclaveSuccess` jako klucze reputacji portu (te same co
  `ModReputPol` / `ModReputEnc`?), `AttribSuccess` przez `attribByTag` (inne nazwy → `NOT MAPPED` w logu).
- **Rozmowy (Fix 841–846):** warunki 1, 23, 30, 34–39, 40–53 i polecenia strażnika/szefa (`_AI_SayGuardNews`,
  `_AI_SayCrimeInvestigation`, `_AI_SayBossNews`, `_AI_Excuse`, `_AI_Bribe`, `GetGuardAttackReason`) według DLL.
  - **[brak]** `Set{Sleeping,Working,Relaxing}Point` (29–31), `DoLoot` (44): tylko w logu – port nie zna punktów
    rutyny postaci, a okna łupu w rozmowie nie ma. (`OpenDoor` od Fix 1132.) `Wear` postaci (nie bohatera)
    też tylko w logu.
  - **[częściowo]** `PSInfoManager::ChildMode` (po udanej wymówce/łapówce false): DLL importuje tylko zapis (notowany); port nie ma trybu rozmów podrzędnych,
    po rozmowie i tak wraca do wszystkich wyborów.
  - `AddQuestLog`: wpisy są odkładane do `OnEndInfo` i dzielone po `#`; dokładna obsługa nietypowych pustych części
    pozostaje do potwierdzenia w DLL.
  - **[zgad]** `CanAttack` bez DLL: przyjmowane true (warunek Animal 36 wtedy zamknięty, `EndDialogTimestamp`
    zapisywany po każdej rozmowie). `HasGuardNews` bez DLL: Type 1 i poziom kradzieży lub morderstw > 0 (bez
    `IsGuard` i bloku SVM `GuardAndBoss`).
  - **[zgad]** Napisy kwestii SVM w rozmowie: klucz tekstu z nazwy próbki, potem `SVM_<głos>_<klucz>`,
    `SVM_<klucz>`, sam klucz (`gCSVMManager::GetStringID` nieodczytane do końca); długość z `.xlip` albo z tekstu.
  - **[zgad]** `FUN_1000ba50` (najwyższy poziom przestępstw strażnika) bez sprawdzenia bloku SVM `GuardAndBoss`.
- **[zgad]** Fix 1204: przejście fabuły – przyczyny [b] „zdarzenie, którego nic nie ustawia” spoza listy z Fix 1138 mogą
  być skryptami `Script_Game.dll`, których port nie zna (wtedy [a]). Fix 1208: zadanie „przynieś” do `PC_Hero` przejście
  zamyka regułą `OnReceiveItem` (jak gra i port); „przynieś” do postaci bez rozmowy oddania – [c] (kończy je oddanie tej
  postaci w handlu, którego przejście nie gra).
- **[dane]** Fix 1210: zadania, do których odwołują się rozmowy, a pliku `.quest` nie ma (np. `Innos_Power`) – czytnik zadań
  jest teraz jak `eCConfigFile` gry; po teście sprawdzić w logu `quests: referenced by infos, no quest file (…)` (z nazwami
  plików o podobnej nazwie) i `quests: N files read … other .quest files in the folder`. Bez pliku gra też nie ma zadania
  (`GetQuest` = null), więc przejście liczy je jako [b]. **[zgad]** wzorzec listy plików w `LoadQuestsFromInis` nieczytelny
  (port: każdy `.quest` w folderze `g3_world_01/` i każdy `*_quest_g3_world_01.quest`); znak komentarza w `eCConfigFile::ReadFile`
  (wskaźnik nieczytelny) przyjęty jako `;`.
- **[nasze]** Fix 1204: założenia przejścia fabuły (nie z gry, to narzędzie testu): rozmowy osoba po osobie w kolejności
  `SortID`, zachłannie (pierwsza otwarta wygrywa – wybory poza stronami i zakończeniami rozstrzyga kolejność danych);
  `Permanent` mówione raz; bohater zawsze w mieście rozmowy (`Folder`); cele typów 2–13 osiągnięte, gdy zadanie biegnie,
  „zabij” – cel martwy; brakujące przedmioty zadań i rozmów, zdarzenia skryptów/`UseFunc`, złoto `GoldCost`, sława 75
  (EnclaveFriend/PoliticalFriend) – przyjęte; warunki sytuacyjne (0, 4, 16, 17, 18, 26, 27, 31, 32, 34–39 i Join/Dismiss
  bohatera) nie grane. Gałęzie: strona = zadania z jej `PoliticalSuccess` bez zadań z jej `PoliticalFailure`, plus
  pomijanie ustawiających `ConditionPlayerKnowsNot` łańcucha celu (łańcuch z wszystkimi możliwymi źródłami – przybliżenie
  w górę); zakończenie = rozmowa z `EndGame` (do 12 gałęzi). Kolejność założeń: dopiero po wyczerpaniu rozmów.
- **[gra] martwe zdarzenia gry** (Fix 1138): zdarzenia z `ConditionPlayerKnows`, których nie ustawia żadna rozmowa ani
  skrypt `Script_Game.dll` / `Game.dll` (brak ich nazw w dekompilacji): `BUG`, `BUGGY`, `Hoshi_Raus`, `Hohi_Raus`,
  `Raus_Info`, `PARANOIA`, `ForSave`, `ROLESWITCH`, `sh_DeadInfoFile`, `Nogame_Outro`, `NoGameInfo`, `NoGameInfo_Outro`,
  `dasistueberfluessig`, `Xardas_DiesesEndeIstUeberfluessig`, `Russel_MAULKORB_UBERFLUESSIGEINFO`,
  `OvertimeImArsch_BugFix`, `Olivier_Test` – nazwy testowe i „überflüssig”, w grze martwe. Bez źródła w DLL także:
  `Xardas_Supply`, `Tippler_Tapdancer`, `Tippler_Price`, `Leif_NoFriend`, `LardoQuest`, `Denpok_GetMeatFromGambal`,
  `Alter_Mist_Mattes` – **[dane]** mogą być `UseFunc` rzeczy świata (spis komórek: linia raportu
  `story: game events set outside the infos`), inaczej też martwe. `PultBenutzt`, `ChestOpen`, `AnvilUsed`,
  `GrindstoneUsed` to najpewniej `UseFunc` pulpitu, skrzyni, kowadła, kamienia szlifierskiego – raport policzy je po
  wczytaniu ich komórek (Fix 1592: obiekty lokacji od razu przy starcie; rzeczy sektorów statycznych dopiero po
  wczytaniu komórki). 24.12: żadna z tych nazw nie występuje w `Script_Game.dll`, `Game.dll` ani `Engine.dll` (ASCII i
  UTF-16), więc jeśli nie są `UseFunc`, w grze też nic ich nie ustawia (`ChestOpen` / `AnvilUsed` / `GrindstoneUsed` /
  `LardoQuest` czekają rozmowy NEWM1001–1008 z `Infos.pak`).
- **[nasze]** Fix 1588: droga boga w przejściu fabuły nie omija zadania innego boga, które sama zaczyna (rozmowa
  czekająca na zdarzenie z rozmów własnych zadań boga albo `RunQuest` w nich) – reguła przejścia, nie gry.

## Interakcje, rzemiosło, pulpity, handel, przedmioty

- **[brak]** (Fix 1464) ~~`ZS_PiercedDead`: własny ruch nie wczytywany~~ – Fix 1465–1466 (warianty `_N_Back` – kierunek z tyłu z opisu nazw, nie z `_AI_PierceStumble`; flaga w zapisie od Fix 1797). `Perk_Assassin` na postać bez `CanBeKilled`: w grze życie 0 bez śmierci, port daje zwykły cios. `AIMode` 0 z `World::npcAiMode` (rutyna portu) – reakcje portu (strefy, obserwacja broni) mogą go zmienić wcześniej niż w grze. `IsInFOV` tylko w poziomie (wysokość pominięta).
- **[zgad]** (Fix 1463) Miejsce przy beczce z wodą i palenisku bez `gCNavOffset_PS`: pół szerokości modelu + 35 cm; dźwięk i efekt picia na początku pętli (zdarzenia klatek ruchu nieczytane).
- **[nasze]** (Fix 1461) Palenisko kowala (UseType 58) do użycia przez gracza: w grze PS_Interact (0x1006da40) kieruje je do `default` (ContinueRoutine). Stan PS_Interact_Forge z DLL odgrywany na życzenie użytkownika, bez _AI_HoldItems (młot, miecz) – Fix 1462; klucz nazwy `FO_Forge` zgadywany. Beczka z wodą: który plik ruchu daje GetAni akcji – nie odczytane (początek + jedna pętla).
- (Fix 1459) Gdy szablon pochodni ma własny efekt: efekt gry w skali 1 w miejscu `Offset`; poniższe [nasze] tylko dla efektu zastępczego `eff_item_torch_01`.
- **[nasze]** (Fix 1456) Płomień pochodni w ręce: skala 0,4 (`kTorchFxScale`, Fix 1457), 10 cm nad końcem pochodni (`kTorchFlameLift`), cząstki płomienia niesione z pochodnią (dym nie).
- **[nasze]** (Fix 1455) Pochodnia bez broni w prawej ręce: ruchy gry `Torch_None` w lustrze, przełożenie do lewej przy wyciąganiu broni (w czasie przejścia ruchów, 0,2 s) – życzenie użytkownika.
- (Fix 1454) Z ruchami gry pochodnia jest w lewej ręce jak w grze; poniższe [nasze] z Fix 1453 zostaje tylko, gdy w plikach brak ruchów `Hero_Stand_Torch_None_P0_Move_*`.
- **[nasze]** (Fix 1453) Pochodnia bez broni w prawej ręce (gra: zawsze lewa, FUN_10002550 case 0x18) – życzenie użytkownika; trzymana pionowo w gnieździe dłoni (ruchy `Torch` nieużywane). **[zgad]** chowana przy pływaniu.

- **[nasze]** Fix 1169: okno smażenia zamyka się samo bez surowego mięsa (gra zostawia pustą stronę `OpenFry`).
- **[zgad]** Kamienna tablica (Fix 1693): `Begin` i jedna pętla, który plik daje `GetAni(97)` – nieodczytane; stany z
  `UseFunc` tablicy nieobsłużone (zawsze `BS_NothingNew`). Klucze nazw `FO_PickOre`, `FO_SawLog` … – zgadnięte (inaczej polskie). `UsedByPlayer` żyły zapamiętane jako `G3A_Used_<id>` w zapisie.
- **[brak]** Kuźnia (58) i posłanie (75) nie mają gałęzi gracza w `PS_Interact` – port nadal kładzie bohatera na
  posłaniu (75) – do sprawdzenia na PC.
- **Ognisko (Fix 834, 1157, 1158):**
  - **[zgad]** Suwak ilości przy stosie > 1 sztuki: w DLL tylko w trybie strony 3 (`FUN_1008a4f0`, pole +0x1a4) – że to
    strona smażenia, nie odczytane. Suwak zastąpiony przyciskami −10/−1/+1/+10 (nasze, ekran dotykowy).
  - **[zgad]** Lista okna: tylko surowe mięso i chrząszcze (`It_Meat_Raw`, `It_Meatbug_Raw`) – co pokazuje
    `gCHUDListCtrlInvTransforms` (cały ekwipunek czy filtr), nieodczytane; inne stosy i tak nic nie dają.
  - **[zgad]** Mięso i kij w dłoniach: poza slotu ręki bez przesunięcia przedmiotu (jak narzędzia NPC).
  - **[brak]** Dźwięk smażenia: skrypt go nie gra, w grze pewnie z ruchu (zdarzenia ruchów `.xmot` port nie czyta).
    Log `PS_Interact_Campfire: sounds of motions sfx_ani_* about frying …` wypisuje raz nazwy kandydatów z archiwów.
- **[brak]** Losowanie `NothingNew_00..02` – generator portu (gra: własny `Random`, nieodczytany); przyrost atrybutu
  w toaście (`PrintAddValue` gry ma swój wygląd – nieodczytany). Nazwa `FO_Bookstand` zgadnięta.
- **[brak]** Użycie pulpitu zapisywane po id z modelu i pozycji (nie GUID encji); `UsedByPlayer` z pliku tylko czytany.
- **[brak]** `BS_Chronicles`: `SetSectorStatus G3_Nordmar_01_Monastery_Chronicles_Story_01` – czy port ma osoby/obiekty
  w tym sektorze, nie sprawdzone.
- **[brak]** Skrypt przedmiotu (`gCItem_PS::ExecuteScript`, Game.dll 0x100b9df0: `SetGameEvent`, `RunQuest`,
  `AddQuestLog`, `ShowGameMessage`… przy użyciu przedmiotu) – port go nie czyta; listy mogą w grze ustawiać zdarzenia.
- **[brak]** Rzemiosło: ruchy przy stanowiskach grają tylko bez broni w ręku (kolejny ruch przy zamknięciu okna: brak `End`), brak dźwięku stołu alchemicznego (kocioł: `sfx_ani_couldron_stir_*`, kamień: `sfx_inv_sharpen_*` – wybór wariantu zgadywany). Jakość: zrobione tylko ostrzenie (kamień); trucizna: zgadywane tempo −5 życia/s (od Fix 654 warunki `CanBePoisoned` jak w grze); okno wyboru broni zastąpione bronią w ręku lub najsilniejszą z plecaka, jakość per wpis a nie per sztuka (rozdzielenie stosów wymaga zmian w kilkunastu miejscach liczących przedmioty po nazwie: handel, wyposażenie, pasek; log `quality: … is a stack of N` ostrzega), receptury z jakością ≠ 0 blokowane.
- **[brak]** Mikstura z zaklęciem (`UseType` 16 z `Spell`) to w grze `PS_MagicPotion`; port stosuje tylko jej
  `ModAttrib` i pisze to w logu.
- **[brak]** `OnPlayerCanTransfer` (blokada przy przemianie), `PlayerOpenBook/Letter/Map`, `_AI_TakeItem`,
  `_AI_TransferItem` – bez zmian w porcie.
- **[zgad]** Kierunek obrotu kwaternionu `OffsetPose` wybierany według tego, który patrzy na skrzynię.
- **[zgad]** Dźwięk jedzenia według `UseType` (18 mięso, 17/19 owoc, 20 chleb, 23 miska, reszta `munch`): silnik
  wybiera go z ruchu `_AI_UseInventoryItem`, tego kodu nie czytaliśmy. Palenie (32) gra ruch jedzenia.
- **[zgad]** `OnWantsToSell` dotyczy w grze przedmiotów wygenerowanych u kupca (`IsGenerated`); port traktuje tak
  wszystkie jego towary. Odmowa zdejmuje pancerz z oferty i przerywa całą wymianę (w grze odmowa dla jednego stosu).
- **[zgad]** Przyjazność kupca liczona raz przy otwarciu handlu (`GetAttitude` == 1 w interpreterze); bez DLL
  zawsze nieprzyjazny.
- **[nasze]** Bohater „jest na miejscu” w promieniu 8 cm; po 5 s (zablokowany) otwiera tam, gdzie stoi; obrót w
  miejscu 2,5 rad/s jak przy obracaniu za kamerą. Jak gra prowadzi gracza do `OffsetPose` (prędkość, bieg czy chód,
  tolerancja) – nieodczytane. `AniDirection` tylko w logu. Inne obiekty (kowadło, pulpit, posąg) dalej bez podejścia.
- **Interakcje bohatera (Fix 832–839):**
  - Działa (z DLL): drzwi (`PS_Interact_Door`, `OpenAni` / `CloseAni` modelu), siedziska (`SitThrone`, `SitStool`,
    `SitBench`) i wyjście przyciskiem akcji (`ExitInteract`), fajka wodna, ognisko z oknem smażenia
    (`OnPlayerFryStack`), skarb pirata (łopata, kopanie, łup), przedmioty stanowisk (`AssureItems`), siła z głazu,
    liczenie kradzieży (`FUN_10060930`), `OnItemReceived` (Book_CPT), efekt strzały w ziemi.
  - **[zgad]** Klucze nazw w celowniku (`FO_SitThrone`, `FO_Door`, …): jak przy stanowiskach, polskie zapasowe nazwy są nasze.
  - **[zgad]** Kolizja otwartych drzwi: z ostatniej pozy animacji modelu (gra ma kontroler fizyki mobilnego obiektu).
  - **[zgad]** Nazwy plików ruchów bohatera (`_P0_<Akcja>_<Faza>_`, w stanie `_Ambient_Loop_` / `_Stand_Begin_`): szukane po
    nazwach, wybór w logu `hero interact motions`.
  - **[zgad]** `_AI_Action(DigGround, 10)`: 10 traktowane jako sekundy.
  - **[zgad]** `IsBasket`: po nazwie modelu skrzyni (nazwa encji nie jest czytana); tylko log, bo port nie ma efektów klatek ruchu.
  - **[zgad]** `GetGeneratedStackCount`: liczone są wszystkie stosy okna skrzyni.
  - **[zgad]** Strefa kradzieży: miasto strefy zamiast enklawy jej właściciela (`GetAIZoneOwner`).
  - **[nasze]** Brak `gCNavOffset_PS`: bohater używa rzeczy tam, gdzie stoi.
  - **[brak]** Przedmioty w rękach bohatera (miecz i młot, chochla) nie są rysowane; od Fix 1158 rysowane
    są mięso i kij przy ognisku oraz łopata przy skarbie pirata (`HoldStacks`), od Fix 1173 jedzenie i picie z ekwipunku
    (`_AI_UseInventoryItem`: przedmiot w prawej ręce na czas ruchu).
  - **[zgad]** Fix 1173: ułożenie jedzenia / mikstury w dłoni = poza `Slot_RightHand_Weapon` (przesunięcia nieczytane);
    stos lewej ręki zostaje w grze, gdy para `UseType` jest w tablicy `FUN_10002d30` (`DAT_10118ac0`, nieodczytana) –
    port przy jedzeniu nie ma nic w lewej ręce.
  - **[brak]** NPC pijący miksturę w walce (`ZS_Attack_DrinkPotion` → `_AI_UseItem` 0x1004da70) nie trzyma jej w ręce:
    tej funkcji nie ma w dekompilacji (Ghidra nie utworzyła jej pod tym adresem).
  - **[brak]** Kamera 5 i AIMode 6 interakcji.
  - **[brak]** Bohater nie zamyka drzwi (tak samo w DLL: otwartych nie używa).
  - **Drzwi a NPC (Fix 1161):** w DLL żaden skrypt NPC nie otwiera drzwi (`PSDoor::Open` wołają tylko `PS_Interact_Door`
    bohatera, `OpenDoor` z rozmów i telekineza). Nawigacja omija ścieżkę pod zamkniętymi drzwiami (`OpenStatus`), a
    drzwi otwiera tylko wyzwalacz `gCMover_PS` przy dotyku – według danych drzwi (`ReactToTouch`, `RecognizesNPCs`,
    `MoverTouchBehavior`). Wartości tych pól w danych nieznane: sprawdzić w logu (`door … trigger: …`) albo w `skan.py`.
    - **[zgad]** Dotyk: punkt uderzenia kroku NPC w pudełku modelu drzwi ± 15 cm (gra: kontakt fizyki); koniec dotyku:
      NPC dalej od pudełka niż jego promień + 15 cm.
    - **[zgad]** Drzwi na ścieżce: środek pudełka drzwi w promieniu odcinka ścieżki (bez promieni 100 cm), wysokość
      ± 300 cm; pierwszeństwo stref w `GetZone` i szukanie wokół pudełka pominięte.
    - **[nasze]** Gdy jedyna droga prowadzi przez zamknięte drzwi, gra kończy `FindWay` statusem 10 („closed door”);
      port i tak prowadzi NPC do drzwi (bez obsługi porażki `Goto` w rutynach).
    - **[brak]** Dotyk drzwi przez bohatera (`RecognizesPlayers`), `RecognizesEntityName`, `FireDelaySec`,
      `MaxCountPerEntity`, `gCTouchDamage_PS::TriggerTarget`; odwrócenie ruchu drzwi w trakcie (port gra jeden ruch
      drzwi naraz); `MaxActivationCount` nie trafia do zapisu (bez znaczenia: w danych gry tylko -1 i 0, `skan.py`).
  - **[dane]** `AssureItems` daje `It_Sword` przy kowadle oraz `It_Stick` / `It_Meat` przy ognisku, gdy ich brak (tak jest w DLL).
    Sprawdzić w grze, czy to nie są przedmioty-rekwizyty widoczne w ekwipunku.
  - `PS_Interact_Forge` i `PS_Interact_CarryStone*` w DLL nic nie woła.
  - Pochodni w ręce port nie ma. `PS_QuickUse`, `_AI_UseItem`, `_AI_TransferItem` i `BS_Book*` zostają w dotychczasowej
    postaci portu (nie przerabiane w tej paczce).
  - Rzucania przedmiotów (`OnItemTouchesCharacter` / `Item` są w DLL puste) nie ma.

## Łuk i kusza

- **[brak]** Kamera celowania (tryb 2 w `PS_Ranged`), (animacja cięciwy i dźwięki: Fix 1481) skradanie z łukiem/kuszą (`PS_Ranged_Sneak`,
  `PS_Ranged_CrossBowSneak_Loop`), skok z łukiem (`PS_Ranged_Jump`), klawisz przeładowania (0x27) na ekranie.
- **[zrobione]** Fix 1402–1403: obrażenia pocisków jak `AssessHit` – NPC siła (strzała i łuk się nie liczą), bohater
  (strzała + łuk) × naciąg, ×2 głowa, + jakość strzały + perki + zręczność/2. `GetPlayerSkillDamageBonus` dostaje w porcie
  `DamageAmount` broni w ręce zamiast ciosu po naciągu (gra: cios + jakość) **[zgad]**.
- **[zgad]** Fix 1166: `FuncOnTargetHit` z szablonu strzały uruchamiany tylko dla strzału bohatera w osobę, z wiązaniem
  portu (self = bohater, other = cel); gra: self = trafiony, other = pocisk. Które strzały mają `EffectPointImpact` /
  `EffectTargetHit` / `FuncOnTargetHit` – wyjdzie z logu (`gCProjectile_PS of …`); obszaru wybuchu w DLL nie ma
  (`DoExplode` pusty), więc port go nie dodaje.
- **[częściowo]** Podstawowe strzelanie NPC istnieje (`FAI_Ranged`, `npcShoot`, `ZS_Attack_Shoot`).
  Do sprawdzenia z DLL i dokończenia: `_AI_Reload`/uzupełnianie amunicji, naprowadzanie pocisku NPC na kręgosłup celu
  (ścieżka 0), animacje oraz zachowanie amunicji. Nie opisuj już portu jako walczącego wyłącznie wręcz.
- **[dane]** Miasta i zdarzenia: `gCMagicBarrier_PS` (patrz wyżej, potrzebny raport `skan.py`), `OnResetPlayer`, `OnCheatDefeat`, `ZS_Land`, `OnExit_Gorn` – bez raportu i nowych ustaleń z DLL nic nie dodano (Fix 964).
- **[zgad]** Grawitacja lotu 981 cm/s² (scena PhysX gry nieodczytana); tłumienie 0,01 z gry. Lot najwyżej 10 s (nasze).
- **[zgad]** Strzała wbita w świat zostaje 60 s (gra: 60000 ms dla przyczepienia do ciała; dla świata nieodczytane).
  W ciele postaci trzyma się w układzie jej korzenia (gra: na kości), najwyżej 8, nie w głowie.
- **[zgad]** Głowa (×2) = górne 15 % wysokości człekokształtnego; gra pyta, czy trafiona kość ma w nazwie `_Head`.
- **[zgad]** Ciało postaci przy trafieniu = pionowy walec (promień `personRadius`, 180 cm osoba, 160 × skala stwór).
- **[zgad]** Reakcja trafionego jak na zwykły cios (`Action::Attack`); `OnHit` dostaje akcję strzelającego – dla pocisku
  nieodczytane. Mnożnik ×2 przy `FUN_10007250 == 2` w `AssessHit` – nieodczytane, czego dotyczy; nie zrobione.
- **[zgad]** Start pocisku: ręka z amunicją + kierunek celowania × 100 cm (gra: poza przedmiotu − jego oś Z × 100;
  osie przedmiotu w szkielecie portu nieznane). Model strzały obrócony osią Z wzdłuż lotu (oś modelu nieodczytana).
- **[nasze]** Fix 1711 (życzenie użytkownika): krzyżyk celowania (`g3_hud_crossshair`, `GUI2::ShowCrossHair` / `SetCrossHairSize`) nie jest
  rysowany.
- **[nasze]** Fix 1712 (życzenie użytkownika): przycisk rodzaju strzał / bełtów przy dobytym łuku / kuszy; kolejność z `FUN_10002af0`, rodzaje
  spoza niej na końcu. Podmiana strzały już nałożonej bez animacji – jak po `EquipStackToSlot(stos, 0xe)`.
- **[zgad]** Mieszanie póz celowania Fwd/Up/Down liniowo wg kąta `dot(góra, kierunek)`; przenikanie nakładek 0,1 s.
- **[zgad]** Kusza po strzale przeładowuje się sama (gra: `PS_Ranged_Walk` czeka na akcję 0x27/0x2a – kto ją wysyła po
  strzale, nieodczytane). Po napięciu kusza od razu wraca do celowania (`PS_Ranged_Reload` → `PS_Ranged_Aim`, z gry).
- **[zgad]** Puszczenie przycisku w trakcie `Raise` (łuk jeszcze podnoszony) strzela zaraz po wejściu w naciąg – gra w
  `PS_Ranged_Aim` akcji nie sprawdza. Naciąg liczony od początku `PS_Ranged_PowerAim` także w `Aim_Loop` (lokalny
  callback `OnPowerAim_Loop`; czy `GetStateTime` zeruje się przy zmianie stanu – nieodczytane).
- **[zgad]** Przeładowanie kuszy: po `Cock_Begin` (z szybkością perków) port gra jeszcze `Reload_Begin/_End` – które
  ruchy gra `_AI_HoldInventoryItems`, nieodczytane. Łuk: `Reload_Begin` (bez strzały) + `Reload_End` (ze strzałą).
- **[zgad]** Fix 1088: ruchy `_None_` łuku / kuszy, gdy w ręce nie ma amunicji (`ranged.nocked` portu); kiedy dokładnie gra
  przełącza zestaw – nieodczytane (zgodnie z nazwami ruchów).
- **[nasze]** Punkt celowania szukany od miejsca promienia kamery obok bohatera, najdalej 200 m; trafiony daleko NPC
  zostaje w walce 30 s do 95 m (walka portu bierze tylko bliskich).

## Sterowanie, HUD, ekwipunek, ustawienia

- **[nasze]** Fix 1751 (życzenie użytkownika): blokada celu jako ustawienie, nie klawisz `gESessionKey_Lock`; kamera ustawia się za bohaterem na wprost wroga; progi 30° / 75° / 10 m są nasze (`docs/walka.md`).
- **[zgad]** (Fix 1234, 1642) Mapa dziennika: położenia znaków są w `g3.gui.res`, ale nazwa atrybutu z numerem kontrolki
  nieznana (plik czyta `GUI.dll`, której nie mamy) – port szuka atrybutu, pod którym stoją numery 0x4fb2…, potem nazw miejsc.
  Bez nich: znak namalowany rozpoznawany po kolorach (próg 0,08 zgadnięty), a nienamalowany stoi w środku ludzi miasta.
  Obraz mapy: `g3_hud_view_world_back` nazwany w widoku (Fix 1806). Że jest rozciągany na pole widoku, wynika z 20 znaków
  wspólnych z `G3_Map_World`: po rozciągnięciu skala wychodzi jednakowa w obu osiach (różnica 3%), bez niego nie (20%); kod rysowania jest w `GUI.dll`, której nie mamy. Bez tego obrazu port bierze
  `g3_hud_maps_03` i dorysowuje brakujące znaki (Fix 1802; **[nasze]** próg „znak już namalowany” 0,04).
- **[zgad]** (Fix 1803) Rzeczy w slotach ciała postaci (włosy, zarost, głowa, ciało: 4, 15–17) nie trafiają do łupu; czy gra daje
  zdjąć zbroję ze slotu ciała, nieodczytane.
- **[nasze]** (Fix 124, 1805) Kupiec z zestawem `TS_Trader…_General` ma zawsze strzały (50) i bełty (30), gdy nie ma ich w zestawach.
- **[brak]** (Fix 1804) `RefreshWeaponry` (0x100ab9b0): ktoś pokonany przez bohatera (człowiek, ork) przy ponownym wejściu w zasięg
  dostaje losową gorszą broń (opcja `eSSetupEngine` +0x1ea). Jakość „zużyta” (0x100) broni z zestawu `Weaponry` nie przechodzi do łupu.
  Pozycje okienka miejsca z reputacją pod zegarem (Y 532 / 566) wzięte z nagrania.
- **[nasze]** (Fix 1229, 1234) Złota ramka wokół znaku wybranego miejsca.
- **[nasze]** (Fix 1235, 1716, 1721) Dźwięk przy ukończonym zadaniu – życzenie użytkownika: dźwięk awansu ściszony do 25% albo plik gracza
  `Gothic3Android/zadanie.wav`. Gra przy zmianie stanu zadania nie odtwarza dźwięku.
- **[nasze]** Fix 1189: przy powalonym (nieprzytomnym) albo martwym bohaterze wszystkie przyciski i pasek szybkiego wyboru są
  zablokowane i wyszarzone, działa tylko pauza (reguła użytkownika; na PC klawisze po prostu nic nie robią w
  `ZS_Unconscious`/śmierci). Siedzący po powaleniu (`ZS_SitKnockDown`) nie jest blokowany – wstaje klawiszem ataku/parady.
- **[zgad]** Fix 1189: blokada rozmowy z leżącym według `AssessTalk` (0x10030d50: zadanie `ZS_Unconscious` /
  `ZS_FetchWeapon`, `IsFrozen`); wcześniejszy warunek tej funkcji (`HasInfo` przy polu `iStack_53c` == 0, przed sprawdzeniem
  zadania) nieodczytany – port go pomija. Stan „zamrożony” nie jest jeszcze sprawdzany przy rozmowie.
- **[nasze]** Fix 1190: przyciski szybkiego zapisu i wczytania (5 miejsc `quicksave1..5.sav` po kolei, wczytanie
  najnowszego). Gra ma jeden `QuickSave` (`gCGUIManager::HandleMessage` 0x1007d9e0, komunikaty 0x8001/0x8002). Warunki
  `gCSession::IsSaveAllowed` (0x101743a0): pola sesji +0x28 i flaga +0xa4 właściwości 0x3c gracza nieodczytane – port
  sprawdza tylko: w grze, bez rozmowy/strony, bohater żywy i nie powalony, świat wczytany.
- **[zgad]** Fix 1187: filtry rodzajów w torbie poza bronią rozpoznają przedmiot po nazwie szablonu (`It_Shield`, `It_Ring`/`It_Am`, `It_Scroll`, `It_Spell`, `It_Potion`, `It_Plant`, `It_Key`…), nie po właściwości gry. Torba bez wybranego przedmiotu i strona statystyk rozciągnięte do paska bocznego (nasze).
- **[nasze]** Fix 1186: filtry rodzajów broni w torbie (Wszystkie / Jednoręczna / Dwuręczna / Łuki i kusze) – gra ich nie ma.
- **[nasze]** Fix 1184–1185: podział na okno torby (Przedmioty, Dokumenty, Zadania) i okno postaci (Statystyki, Umiejętności,
  Zaklęcia) z przyciskiem z ludzikiem – na PC jest jedno okno ze stronami `PS_HUD` (widok postaci na stronie ekwipunku
  i umiejętności, `Game.dll` nie ma `gCHUDPageCharacter`). Strona statystyk liczy się dla skryptów jako strona 7
  (Inventory) **[zgad]**. Położenia i rozmiary torby (14..614, 7 kolumn), widoku przedmiotu (624..936, wys. 560),
  przycisków (150 × 42) i rozciągnięcie obrazów widoków (środek rozciągnięty, brzegi 40–48 jedn.) – nasze; ikona strony
  statystyk na pasku bocznym to ikona przycisku (w `g3_hud_icons_00` nie znaleźliśmy obrazka postaci).
- **[brak]** Fix 1183: obrazek przedmiotu bez `Texture` – gra bierze nazwę z tablicy według `Category`
  (`GetIconFileNames` 0x100c0ae0, `DAT_103f3c10`, dane DLL nieodczytane); port rysuje miniaturę modelu. Szara wersja
  `<ikona>_Grey` (stos o liczbie 0) nieużywana. Widok przedmiotu na PC może pokazywać obracany model
  (`EnableItemRendering`) – nieodczytane, port pokazuje ikonę.
- **[nasze/zgad]** Fix 1182: strony opcji na obrazie `g3_hud_view_menu_options_video_back` (`g3_hud_backgrounds_08.dds`) dla wszystkich grup – osobnych obrazów dźwięku (05) i wydajności (04) nie używamy; zakładamy, że ramka, panel i zwój „Wróć” są na tym obrazie (do sprawdzenia na zrzucie). Suwak (linia, znaczniki kroków, kwadratowy uchwyt) i ciemny panel pod wierszami rysuje port – elementu suwaka z `theme_g3.thm` (`theme_g3_element_*`) nie czytamy; układ kolumn z zrzutu PC (nazwa do 440, suwak 462–644, wartość od 666 w jednostkach strony 1024 × 768), wiersze wyższe niż na PC (50 jedn.) i przewijane. Strony gry (`IDD_MENU_OPTIONS_*` z `g3.gui.res`, położenia kontrolek) nieodczytane; grupy portu (Rozgrywka, Testy i logi, Ognik) nie mają odpowiednika w grze.
- **[zgad]** Fix 1170: `_AI_TakeItem` – port ma jedno miejsce na broń białą i łuk/kuszę (`weapon`), więc podniesiony łuk zakłada się tylko bez broni; w grze łuk ma osobny slot 7 i zakłada się obok miecza.
- **[brak]** Strony umiejętności/zaklęć tylko pokazują – nauka nadal u nauczyciela; zaklęć nie da się stąd rzucić
  ani położyć na pasek.
- **[częściowo] Interfejs gry:** natywne strony portu blokują sterowanie i walkę podczas ekwipunku, mapy, dziennika
  i handlu; kategoria kupca oraz pojedynczy/hurtowy handel są obsługiwane. HUD aktualizuje paski z atrybutów bohatera,
  pokazuje nazwę fokusu (bez krzyżyka celowania, Fix 1711) i pasek życia przeciwnika w walce. Komunikaty `PrintGameMessage`
  trafiają teraz do kolejki HUD (maks. 10, `DecayDelaySeconds=3`); zachowane kolory typów są z palety portu.
  Fix 953: `GUI2::Open<Page>`/`ClosePage` dla stron portu (inwentarz, umiejętności, czary, zadania, mapa, księga, list); niedowiązane: `OpenTrade`, `OpenLoot`, `OpenAlchemy`, `OpenSmithing`, `OpenCooking`, `OpenFry`, `OpenBless`, `OpenPoison`, `OpenSharpen`, `OpenDialog`, `ToggleQuickSlots`. Brakuje pełnej konfiguracji kanałów `log.ini` (w tym
  `Battle.L0–L2`) i `PSInfoManager::ChildMode`. `PlayerOpenMap` nadal otwiera stronę Dokumenty; zgodność z osobną
  stroną Map z gry wymaga potwierdzenia na zrzucie z PC.
- **[zgad]** Fokus czaru bez namierzenia (Fix 1104): osoba najbliżej środka widoku według miary przycisku celu
  (`rangedLockScore`); fokus gry w `PS_Magic` (`PSFocus`, tryb kamery 2) nieodczytany.
- **[zgad]** Chód z runą (Fix 1077): bez ruchów `Hero_Stand_None_Cast_P0_Move_*` ręka z runą nałożona na chód bez broni
  (nasze); czy gra ma ten zestaw – sprawdzić linię logu `hero moving with a rune`.
- **[zgad]** Wybór poziomu trudności jest w menu Inne portu, nie w oknie trudności gry (nazwy już z
  `HUD_Difficulty_*`, Fix 541).
- **[zgad]** Trofea zwierząt (Fix 585): przedmiot z `TS_Trophy_*` tylko przy nauczonych `RequiredSkill1..2` – nasze
  odczytanie pól szablonu; kod silnika (rozkład `Trophy`) do sprawdzenia w `Game.dll`. Liczba trofeów (Min/Max
  stosów) jak przy innych zestawach.
- **[zgad]** Poziom walki bohatera (Fix 586) dla topora / 2H / halabardy (`Perk_Axe_*`) i kija (`Perk_Staff_*`) –
  grupy z `GetPlayerSkillDamageBonus`; w 0x1002afc0 nie sprawdzone. Dwie bronie 1H (Fix 1165): `Perk_1H1H_SecretBonus` 2, `Perk_1H1H_2` 1.
- **[zgad]** `SayKeepItUp` (Fix 605, 607): okrzyk SVM `KeepItUp` nauczyciela – pliki są dla każdego głosu, ale że
  polecenie gra właśnie je (i bez napisu) – z nazwy polecenia; kod w `Game.dll` nieczytany. Usta poruszają się
  od Fix 663, według `.xlip`.
- **[zgad]** Join/Dismiss (Fix 618): `Join` wymaga `PartyEnabled` (przesunięcie +0x29), skutek jak `JoinPlayerParty` –
  gałęzie `OnEndInfo` 14/15 do odczytu w `Game.dll`. `PartyEnabled` ustawione w plikach świata/szablonach (bez
  `SetPartyEnabled`) – nieczytane; polecenie konsoli `SetPartyEnabled` nadal od razu każe iść za bohaterem.
- **[zgad]** Lekcje nauki jako kwestie `PC_Hero` (Fix 591): menu, `Powrót`, powtarzalność lekcji atrybutów i powrót
  do góry w nowej rozmowie – nasze; sprawdzić w logu (`lessons …`) i na PC, jak wygląda lista nauki.
- **[zgad]** Okno umiejętności i księga (Fix 592–593): położenia siatek, nagłówków i opisu zmierzone na zrzutach z
  PC (`g3.gui.res` nie odczytany). Nienauczony perk: drugi obrazek ikony z `g3.igl` (`icon …: variants …` w logu), a bez niego
  ikona pod szarą zasłoną; brak ikon `Perk_1H1H_Se…` i ~~`Perk_OrcHunter…`~~ (Fix 1469: zostaje w siatce, ikona szukana po nazwie bez podkreśleń [zgad]) (przyczyna w `skill icon …`). Księga pokazuje tylko nauczone zaklęcia; miejsce księgi na stronie (środek) zgadywane.
  Puste pola siatek rysowane przez port – jeśli tło już je ma, będą ciemniejsze.
- **[nasze]** Strona Dokumenty (Fix 595, 1807): widoki z `g3.gui.res`, ale kolor atramentu i czerwień braków nasze (plik nie podaje
  koloru), lista po prawej mierzona na zrzucie z PC, wielkości pisma 14,5 i 17 oraz odstępy wierszy z tego samego zrzutu; tekst
  księgi bez prawej strony przechodzi na nią. Mapa świata bez obrazu `Bitmap` – z `g3_hud_maps_03.dds` (wybór po nazwie).
- **[nasze]** Strzałka bohatera na mapie dziennika: widok `gCHUDViewWorld2` jej nie ma; położenie przeliczane ze znaków wspólnych
  z `G3_Map_World`, dokładność kilka pikseli (Fix 1802).
- **[zgad]** Dokumenty:
  `Header`/`LeftText`/`RightText` czytane jako indeks napisu (u16) – jeśli w logu puste, inny zapis
  `eCLocString` w szablonach.
- **[zgad]** Fix 1095: księga zaklęć bez `Spell_template_*`, `Spell_teleport_*`, `Spell_transform_*` (nie porównane z PC);
  ikony czarów bez `Texture` w szablonie stosu dobierane po podobnej nazwie obrazka.
- **[zgad]** Fix 1115: przedmioty sektora włączonego przez fabułę zostają w świecie po jego wyłączeniu w trakcie gry (po wczytaniu zapisu już nie, Fix 1797).
- **[zgad]** Fix 1119: separatory `;` na krawędziach tekstów tabeli napisów odcinane (podział kolumn w `eCLocAdmin::ReadUnicode`
  nieodczytany do końca).
- **[zgad]** Fix 1123: slajdy ekranu wczytywania losowane z `g3_hud_slides_00..43.dds` (gui.pak; lista plików gracza: dokładnie
  te 44, innych `hud_slide` nie ma), arkusze miniatur pomijane po czarnej prawej części.
- **[zgad]** Fix 1124/1125: progi pustego nagrania (0,3 s, 1500 B/s, plik < 5200 B) i arkusza miniatur (85 % czerni po prawej). Gra wylicza `G3_HUD_Slide_%02d.tga` od 00 do pierwszego brakującego (Game.dll 0x1008ef0b, strona
  `HUD_Page_Slideshow`) – czy ekran wczytywania bierze te same, nieodczytane.
- **[nasze]** Sterowanie bohaterem: własne (ekran dotykowy), bez `OnPlayerGameKeyPressed` i jego funkcji (`OnPlayerAction`,
  `OnPlayerSneak`, `OnPlayerJump`, `OnPlayerSelectWeapon` …). `OnPlayerUseQuickSlot` i `OnPlayerPotionQuickUse` – Fix 858–859.
- **[nasze]** Łupienie ciała (Fix 1078): broń chowana, przyklęknięcie, potem okno; kolejność i limit 3 s nasze.
- **[nasze]** Okrzyki SVM bez napisów na ekranie (Fix 609, życzenie gracza) – czy gra na PC je podpisuje, nie
  sprawdzone.
- **[nasze]** Przewijanie palcem listy wyborów w rozmowie (Fix 597) – zamiast kółka myszy z PC.
- **[nasze]** Fix 1093: okienko obecnych atrybutów przy nauce.
- **[nasze]** Fix 1112: bohater posadzony ciosem wstaje sam po 3 s (w DLL czeka na polecenie gracza).
- **[nasze]** Fix 1120: lektor dialogów (syntezator mowy telefonu); płeć głosu po nazwie głosu postaci `[zgad]`; okrzyki SVM
  i rozmowy NPC między sobą nie są czytane.
- **Ekwipunek i HUD (Fix 856–861):** według DLL działają:
  - bramka okien (`OnHUDHandleInput`, `PS_HUD`);
  - wymagania z premią jakości i umiejętnościami (`OnPlayerGetEquipBonus`, `CanEquip`);
  - obrażenia w oknie (`OnPlayerGetDamage`);
  - szybkie sloty (`OnPlayerAssignStackKey`, `OnPlayerUseQuickSlot`), mikstury (`OnPlayerPotionQuickUse`);
  - `OnPlayerCanTransfer`.

  Z analizy `ekwipunek.txt`:
  - **[zrobione, częściowo]** Wybór strzał i bełtów w kolejności z `FUN_10002af0`, komunikat `MissingItem`,
    nakładanie `ModAttrib` przedmiotów zużywalnych, blokada otwierania HUD podczas animacji jedzenia/picia,
    generowanie łupów skrzyń i ciał oraz podstawowe liczenie kradzieży i percepcja świadków już działają.
  - **[zrobione]** Przy założeniu łuku, kuszy, broni dwuręcznej, kostura, pięści lub specjalnej broni prawidłowo
    zdejmowana jest założona tarcza; tarcza nie daje się założyć do broni innej niż jednoręczna.
  - **[zrobione, ograniczone danymi]** Stworzenia bez broni z zestawu skarbów dostają ukryte statystyki broni
    naturalnej (`Fist`, `TrollFist`, miecz demona lub topór ogra), jeśli jej szablon znaleziono w danych gry.
    Fix 1352: także bez żadnego zestawu z bronią (ogry), a broń z modelem jest trzymana w ręce. **[zgad]** Które
    gatunki dostają który przedmiot (po nazwie) – nie potwierdzone w DLL.
    Znalezionych statystyk broni nie zastępuje fallback, gdy nie udało się załadować jej modelu; brakujący
    `DamageType` jest jawnie logowany, a istniejący typ obrażeń pozostaje bez zmian.
  - **[częściowo]** Dwie bronie 1H (Fix 1165): druga broń do lewej ręki według `FUN_10002550` (przypadki 2 i 9) i
    `FUN_10003650`. Zostało:
    - tabela póz `FUN_10002d30` (`DAT_10118ac0`) jest budowana w czasie działania – nieodczytana; port dopuszcza
      parę tylko jako 1H + 1H;
    - ten sam szablon w obu rękach niemożliwy (port trzyma jeden stos na szablon, brak `SplitStack`);
    - **[zgad]** obrażenia ciosu zawsze z broni prawej ręki; czy gra przy trafieniu lewym ostrzem liczy jej
      `DamageAmount` (`gCTouchDamage`, `Game.dll`) – nie sprawdzone;
    - ruchy pary `Hero_*_1H_1H_*`: ciosy i Recovery tylko z plików pary albo ich wersji `Fwd`, jak
      `sAICombatMoveStart` 0x1016abb0 (Fix 1175). **[nasz dodatek]** ruchy niebędące ciosami (np.
      `QuickStumble`, którego para nie ma) nadal zastępowane jednoręcznymi – gra nie gra wtedy nic; lista w logu
      `hero two 1H set`. **[brak]** postawa i chód w pozie P1 (`Stand_1H_1H_P1_Move_*`, `Parade_1H_1H_P1_*`,
      `Ambient_Loop`): po ciosie kończącym się w P1 gra zostaje w P1 (`GetPrimaryPoseExt` 0x10144230: P2→P0, P3→P1
      poza ciosami), port wraca do postawy P0; `Parade_1H_1H_P0_Move_Run_*`, `Move_Turn90_*` – nieużywane;
    - **[brak]** która broń rani przy parze: `_AI_QuickAttack` 0x10048340 przy parze i pozie P1 włącza smugę innego
      slotu (lewej ręki), na końcu oba sloty do grupy kolizji 5 – port rani zawsze prawym ostrzem;
    - **[do sprawdzenia]** „lewy miecz zwisa” (wideo 18.12): linia `hero two 1H in …` (Fix 1175) pokaże kierunek osi Z
      obu ostrzy; przy odwrotnym znaku lewego – obrót modelu w `Slot_LeftHand_Weapon` (jak gra to robi, nieodczytane);
    - `IsInParadePose` (0x1000d980: poza 1 lub 2 przy parze) – port nie sprawdza pozy parady;
    - `ZS_HeavyParadeStumble` 0,7 i cios mocy 0,9 przy parze tylko w zwykłej grze; alternatywna równowaga (0x101075a0
      0,9 / 0x10107608) – nieprzeniesiona;
    - **[zgad]** lewa broń na plecach: ten z `Slot_MeleeBackLeft`/`Slot_MeleeBackRight`, którego nie używa prawa broń.
  - **[brak]** Losowe narzędzia niewolników/robotników przy aktywacji enklawy: brakuje potwierdzonego warunku
    wyzwolenia tego `AssureItems` i źródłowego generatora losowego; rutynowe narzędzia pracy są już rysowane.
  - **[częściowo]** Liczniki enklaw i ostrzeżenia straży są przekazywane skryptom gry, gdy DLL jest dostępna;
    progi i eskalacja do statusu przestępcy nie mają niezależnego fallbacku portu.

  Zostało:
  - **[brak]** Osobne okno mapy (`PlayerOpenMap`, strona 1): port otwiera Dokumenty; mapa jest widoczna na stronie
    zadań, ale jej osobny układ wymaga porównania ze zrzutem z PC.
  - **[częściowo]** `OnToggleQuickSlots` (0x1006ca70: tylko `GUI2::ToggleQuickSlots`): od Fix 1003 opcja „Pasek szybki: widoczny/ukryty” (Sterowanie, `quickbar=` w `settings.ini`) chowa pasek i jego dotyk; na PC jest to klawisz, na telefonie nie ma przycisku na ekranie (decyzja o układzie – do ustalenia).
  - **[nasze]** Przyciski mikstur (Fix 1162) zamiast klawiszy 0x2d–0x2f: położenie obok torby, obrazek i liczba sztuk,
    ukrywanie bez mikstury i opcja „Przyciski mikstur” – na PC są tylko klawisze.
  - **[brak]** `IsFrozen` bohatera w bramce okien (port nie ma zamrożenia bohatera), `PS_StopForMenu` bez czekania
    500 ms (ekran i tak zatrzymuje bohatera), kamera w trybie 5 i `AIMode` 6.
  - **[brak]** `PS_HUD_Equip` / `PS_HUD_UnEquip` (`LastWeaponConfig`, `_AI_EquipInventoryWeapons`), kostur w slocie 1
    (`_AI_TransferItem`), pochodnia i pięść na szybkim slocie.
  - **[brak]** `SplitStack` przy przypisaniu do slotu: port trzyma sloty po nazwie szablonu, nie po stosie.
  - **[zgad]** Bit jakości 0x80 (premia −10 do wymagań, +10 obrażeń): nazwa nieodczytana.
  - **[zgad]** Czar runy nauczony: `G3A_Skill_<Spell_X>` z nazwy `It_Spell_X` albo `Spl_X` (port nie ma listy
    `HasLearnedSpell`); duch podróży duszy otwiera okna (czy ma status 0x10 – nieodczytane).
  - **[zgad]** Upadek w bramce okien: `!onGround` bohatera (także w skoku).

- **[częściowo]** Fix 1203: testy scenariuszy w grze (`test scenarios`, `docs/testy.md`) – nie mają szybszej pętli logiki
  bez rysowania (logika klatki jest w `Viewer::render` razem z rysowaniem), więc biegną w czasie rzeczywistym (ok. 3–6 min
  całość). Scenariusze zależą od miejsca: `raid` tylko na początku nowej gry w Ardei, `campfire` przy ognisku (40 m),
  `perception` przy zwierzęciu Angry/Hostile (60 m), `calm` przy spokojnej postaci (40 m) – inaczej SKIP. Brak scenariuszy:
  pojedynek z Toporkiem, uwolnienie niewolników/Kliffa (wymagają zapisu w danym miejscu fabuły i przebiegu rozmów –
  do dodania, gdy użytkownik przyśle zapis z tego miejsca), Fix 1198 jako osobny scenariusz (sprawdzany ogólnie w każdym
  scenariuszu: nieprzytomny w stanie Idle > 1 s = FAIL).
- **[nasze]** Fix 1203: limity czekania scenariuszy (25 s na cel orków, 60 s na powalenie, 3–12 s leżenia, 15 s na reakcję
  zwierzęcia, 9 m od zwierzęcia, 110 cm od postaci przy ciosie, 10 % / 8 % życia przed powaleniem, 180 s na scenariusz) są
  wartościami testu, nie gry. Ustawienie sytuacji przesuwa bohatera bez ekranu wczytywania (tylko w teście).

## Interpreter `Script_Game.dll` i zdarzenia silnika

- **[częściowo] Inne wersje `Script_Game.dll` (Fix 1199, 1212):** skrypty idą po nazwach, funkcje pomocnicze i stałe są
  szukane po kodzie (`docs/formats.md`, „Wersje `Script_Game.dll`”). Na plikach 1.60 (2 457 600 B i 2 568 192 B) przez
  `x86check --version`: 830 / 833 z 874 skryptów, 3/3 funkcji pomocniczych, 42/46 stałych. **Zostaje (etap 2):** test w grze
  na 1.60 (percepcja, wilk atakuje; linia `scriptdll: version`). W 1.60 brakuje m.in. `ZS_Stunned*`, `ZS_Evade*`,
  `MagicSpeedUp` / `MagicKeepStamina` / `MagicHypnosis` / `MagicStun` / `MagicSummon*`, `PS_Magic_QuickCast`, `ZS_ReactToZone`
  (2 457 600 B): port ich wtedy nie woła (log `not in this Script_Game.dll`), a części z nich używa po swojemu. Nie wiadomo, co gra
  1.60 robi w ich miejscu. **[zgad]** Dla czterech stałych, których 1.60 nie ma albo ma inne (0x10107450 `OnAttack_GoBack`,
  0x10107680 `MagicBloodlust`, 0x101076b0 / 0x101073e0 `FAI_Active` i woda w `OnTick`), port bierze wartości z 1.75.
  `FAI_Active` i `MagicBloodlust` w 1.60 są zbudowane inaczej (nieodczytane). Nie są szukane: tablice skoków w
  `switchCaseCalls` (szukane po kodzie i tak), stałe czytane wprost przez interpreter (to kod samej DLL, więc zawsze jej własne).
- **[błąd, 1.75]** `tc(0x10107550)` (sekundy podróży duszy, Fix 725) czyta najpierw `double`. W 1.75 pod tym adresem leży
  `float` −1, a jako `double` wychodzi ok. 5,5·10⁻⁵, co mieści się w zakresie [−1,5; 3600]. Port bierze więc
  5,5·10⁻⁵ zamiast −1 (`MagicSoulTravel` przekazuje `float` do `StartTransform`). Fix 1212 nie zmienia zachowania 1.75 –
  do poprawy osobno.
- **[częściowo] Interpreter – importy silnika (Fix 865–868, 997):** `x86check` (874 funkcje skryptów na sucho) pokazuje
  114 brakujących funkcji silnika (Fix 997; wcześniej 127; starsze liczby 142/187 są nieaktualne); w całej tabeli
  importów `Script_Game.dll` (943) bez funkcji hosta zostaje 466 (`x86check DLL --unbound`; większość to konstruktory
  `bCObjectRefBase`, stany `ZS_*` / `PS_*` liczone natywnie w porcie i telemetria). Od Fix 997 wartość, którą skrypt zapisał do
  właściwości piszącej tylko skryptami (`PSNpc Ransacked`, `DefeatedByPlayer`, `ManaUsed`, `LastDistToTarget`,
  `PSRoutine StatePosition` / `TaskPosition` / `CommandTime`, `PSNavigation IsOnDestination`, `PSDamage DamageAmount` /
  `DamageHitMultiplier`, `PSPlayerMemory BookOf*` / `TalkedTo*` / `LPAttribs` ...), jest czytana z powrotem przez getter
  (na encję; 0 przed zapisem; przebieg na sucho nic nie zapisuje). Nadal bez semantyki (potrzebny stan silnika, nie
  zgadujemy): `PSRoutine::GetStateTime` / `GetTaskTime` (rosnący czas stanu), `gCScriptAdmin::RunScriptFunction`,
  `Entity::Spawn` / `FindSpawnPose` / `PSInteraction::SetOwner` (przywołania liczy port sam), `PSNavigation::GetGotoStatus` /
  `StopAIGoto` / `SetCurrentDestinationPoint`, `PSCharacterControl::IsPressed` / `PressedKey` (klawisze), `PSInventory`
  zestawy skarbu / `HoldStacks` / `EquipStackToSlot`, `PSItem::IsRobe` / `GetGoldValue`, `PSMagic` właściwości szablonu czaru,
  `PSQuestManager::OnNPCKilled` / `RunQuest`, `bCUnicodeString` (konstruktory, `Format`, sklejanie).
- **[zgad] Tryb ruchu (Fix 867):** port zna tylko tryby bohatera: spadanie 13, pływanie 7, brodzenie 10, skradanie 2;
  na lądzie zwraca 0 (wartości chodu i biegu w `gECharMovementMode` nieodczytane), u ludzi zawsze 0.
- **[zgad] Modyfikator atrybutów (Fix 865):** `GetModifier` atrybutu = suma ModAttrib noszonej biżuterii (port wlicza je
  do `attr.*`); modyfikatory z mikstur i perków port wlicza wprost do wartości bazowej.
- **[zrobione, nie sprawdzone z DLL] Fix 947:** wiązania `GUI2::GetActivePage` / `IsAnyPageOpen` (strona z `Viewer::gamePage`) i
  `PSCharacterMovement::GetLastMovementMode` (tryb przed ostatnią zmianą, tylko bohater; ludzie 0). Brakujących funkcji silnika
  (`x86check`, 874 skrypty na sucho): 142 → 134 (`GUI2::IsMenuOpen`; Fix 948: `PSDamageReceiver` HitPointsMax / StaminaPoints / StaminaPointsMax, `PSPlayerMemory IsConsumingItem`, `GUI2::ShowCrossHair`); sprawdzone na DLL: wiązania i skrypt `PlayerOpenInventory`
  czytają stronę (`X86_PAGE`). **[zgad]** które ekrany portu to „menu” gry (strona 0x11) i że zakładka
  dokumentów to strona Map/Book/Letter ostatnio otwarta. Fix 948: stamina osoby – port jej nie trzyma, odczyt liczy się jako brak funkcji silnika (0); `IsConsumingItem` czyta wartość zapisaną przez skrypt, a bez niej animację jedzenia portu; `ShowCrossHair` tylko zapisane (celownik rysuje port). **Fix 951:** odczyty stosów bohatera (`PSInventory` GetAmount, GetQuality, FindStackIndex, GetSlotFromStack ...; indeks = miejsce w torbie, złoto poza stosami **[zgad]**, `IsMissionItem`/`IsPermanent` zawsze false **[zgad]**). **Fix 952:** `DeleteItems`, `DeleteStack`, `SetAmount`, `CreateItems` dla bohatera (tylko gdy działa skrypt). **[brak]** `ConsumeItems` (port ma własną ścieżkę jedzenia/mikstur; dublowanie podwoiłoby efekt), `EquipStack`, `UnEquipStack`, `EquipStackToSlot`, `SplitStack`, `MergeStacks`, `HoldStacks`, `AssureItemsEx`..., stosy postaci (poza liczbą), `PSItem::IsRobe`/`GetGoldValue`. Dalej brakuje m.in. `PSRoutine::GetStateTime` / `StatePosition`
  (port nie prowadzi stanów `ZS_*` w interpreterze), `Entity::Spawn` / `FindSpawnPose` / `PSInteraction::SetOwner`.
- **Zdarzenia silnika (Fix 847–855) – zostało:**
  - **[brak]** `OnResetPlayer` (`0x100aff20`: czyści trzy zestawy zadań/celów przez `FUN_10035660/36440/35e10`, AIMode 0, `ForceGroundAlignment` wył., `ContinueRoutine`; w porcie bez wyzwalacza), `OnCheatDefeat` (`0x100ab120`: FullStop, cel pusty, zadanie `ZS_Unconscious` dla gatunku 0 i 5, inaczej `ZS_RagDollDead`; brak polecenia
    konsoli), `ZS_Land` (akcja 0x3c, `ZS_Talk` przy rozmowie), `IsFirstPersonCameraAllowed` (port bez kamery 1. osoby),
    `GetAniStateByAction` (silnik portu ma własne stany ruchu), `OnExit_Gorn` (`0x100b1620`: tylko ustawia `ExitROIScript` na pusty ciąg; port nie ma ROI ze skryptem wyjścia), reszta `OnTouchDamage`
    (wybór trafionego przy dotyku ostrza), ostrzeżenie `GO_ArenaWarning` z `OnEnterArea` dla NPC (arena portu ma swoje).
  - **[zgad]** `GetDCCRadius` (Fix 1144) służy omijaniu postaci w drodze (`moveTo`); rozpychanie ciał w kontakcie
    zostaje na `personRadius`. Zgadywane: suma kół obu, mnożnik punktu ominięcia 1,1 (`DAT_10308048`), pas ± 2 m.
  - **[zgad]** strefa, w której stoi postać: `World::navZoneAt` (najmniejsza `gCNavZone_PS`, tolerancja wysokości 400 cm
    nasza); `Respawn` bez `CanEvade` (wolne miejsce przyjęte) i bez sprawdzenia wody; czas śmierci nie jest zapisywany
    w stanie gry (po wczytaniu liczony od nowa); zadania typu 8 z celem, który nie jest strefą: dalej nasze 7 m.

## Świat: oświetlenie, pogoda, efekty

- **[nasze]** (Fix 1339, 1344) Pochodnie (`eff_item_torch*`) płoną od 20:00 do 6:00, w dzień tylko dymią (życzenie użytkownika; w grze płoną cały czas). Płomień z siatki (materiał `prop_torch`) tylko dla modeli bez własnego `gCEffect_PS`.
- **[nasze]** (Fix 1343) Bufor cząstek 3000 naraz; przy przepełnieniu rysowane najbliższe kamerze. Limit gry nieodczytany.
- **[brak]** Światło wypalone w wierzchołkach siatek świata (`vCol1.rgb × 4`, `XFX_VERTEXLIGHTMAP`) i światła statyczne
  obiektów z AO wierzchołka – port liczy światła statyczne jak dynamiczne (spadek z `ge_default.fx`, AO = 1).
  Do sprawdzenia, który strumień koloru siatki to `vCol1`.
- **[brak]** Połysk od świateł punktowych (mają `colSpecular`) nierysowany – tylko od słońca.
- ~~**[zgad]** Połysk (Fix 1159): wzór i wykładnik~~ – Fix 1810: z `ge_default.fx` (`CalcPhongSpecular`, `docs/formats.md`).
  Kolor odbić słońca `LightSpecularColor` × `Intensity` – odczytane (Fix 1814, 0x100e7c70). **[nasze]** połysk ziemi przytłumiony
  (× 0,40, śnieg × 0,12), bo z krzywą obrazu portu dawał białe plamy. **[zgad]** zostaje: współrzędne mapy połysku = współrzędne mapy koloru poza podłożami (Fix 1809 czyta je osobno);
  materiał z `EnableSpecular` ze źródłem innym niż próbnik, stała, ich iloczyn albo warstwy podłoża – bez połysku.
  Rozmiar `bCGuid` w strumieniu (16 albo 20 B) rozpoznawany z pliku. Opcja „Połysk powierzchni” – nasza.
- **[nasze]** Wygląd śniegu i przejść podłoży (Fix 1811, życzenie użytkownika – nie usuwać bez prośby): `snowLook`, `snowHeight`
  i postrzępiona granica w `shader/mesh.frag`; śnieg rozpoznawany po nazwie obrazu (`rules::snowPicture`). Wypukłości
  podłoży ×1,6 jak reszta świata w porcie (gra: 1).
- **[nasze]** Gałęzie uderzone bronią (Fix 1824, życzenie użytkownika – nie usuwać bez prośby): `src/treehit.*`, `treeShake` w
  `shader/grassbend.glsl`; wszystkie liczby nasze, dźwięk strzały w śniegu wybrany przez nas, dla liści szukana jest nazwa kroku w trawie.
- **[nasze]** Gałęzie zatrzymujące bohatera (Fix 1827, życzenie użytkownika – nie usuwać bez prośby): `branchesHold`, `heroThroughTrees`,
  `treehit::coreOf`; 55 % zasięgu liści, przeciskanie po 1 s, rozchylanie 42 cm – liczby nasze. Dotyczy tylko bohatera.
- **[nasze]** Zaspa przy uskoku terenu (Fix 1825, 1831): nachylenie ok. 60°, do 160 cm, wygładzona na dwóch kolumnach w każdą stronę.
- **[nasze]** Zapominanie walki o broń (Fix 1830, życzenie użytkownika – nie usuwać bez prośby): `combat::forgetsGivenUp`, powody 6 i 8.
- **[nasze]** Śnieg nad szczelinami terenu (Fix 1823): `closeGaps`, do 35 cm w każdą stronę.
- **[nasze]** Pustynia (Fix 1836–1838, życzenie użytkownika – nie usuwać bez prośby): tylko przy opcji „Ziemia i skały: ulepszone” i tyle, ile pogody
  miejsca należy do Varantu (`eEAmbientClimate` 2). `withFog` (`shader/common.glsl`): za `FogEnd` ziemia i kraina o małej szczegółowości zostawia 48% swojego
  światła (mniej z odległością), mgła przechodzi w kolor nieba za nią. Zmarszczki 12 i 41 cm, fale 1,9 i 26 m, na krainie dalekiej 26 i 90 m
  (`sandWaves`), iskry (`crystals`), smugi (`sandStream`, 6,8 m/s), pył z grzbietów, zasłony i ziarna (`src/sandwind.cpp`), kierunek wiatru (stały),
  jasny brzeg śladu – kształt i liczby nasze. Gra nie ma w kodzie żadnej z tych rzeczy; z plików gry są: która warstwa to piasek (nazwy obrazków
  materiału), waga warstw w wierzchołkach, `FogStart`/`FogEnd`/`FogColor`, stan `Sandstormy`.
  Ciąg dalszy (Fix 1840–1842, też życzenie użytkownika): piasek przy murach (`src/sanddrift.cpp`: do 42 cm, do 175 cm od ściany, siatka 20 cm, zasięg 24 m;
  za ścianę uchodzi stromy trójkąt kolizji sięgający 30 cm nad piasek), drżenie powietrza i miraż (`shader/post.frag`), burza piaskowa (kolor pyłu, widoczność
  25–45 m, ławice w `withFog`, chmury w `src/sandwind.cpp`) – kształt, kolory i liczby nasze; z gry jest tylko to, kiedy trwa stan `Sandstormy`.
- **[nasze]** Burza z piorunami (Fix 1844–1846, życzenie użytkownika – nie usuwać bez prośby): `src/thunder.cpp` (kiedy, kształt, dźwięk), `src/lightning.cpp`
  (rysowanie), `Viewer::updateThunder`. Gra nie ma jej wcale (stany pogody z deszczem: tylko `Rainy`; w Engine.dll i Game.dll nic o piorunach w pogodzie).
  Nasze są wszystkie liczby: 40% dni z deszczem (doba od 6 do 6), 0,35–4,5 km, co 4,5–26 s, błysk 2–3 razy, grzmot 7–10 s. Piorun nikogo nie rani.
- **[nasze]** Ziemia i skały „ulepszone” (Fix 1819, życzenie użytkownika – nie usuwać bez prośby): kafle w dwóch przesuniętych
  miejscach (`spotted`, pomysł I. Quileza), ziarno pod nogami (`grainOf`, `grainXY`: ok. 1,3 m na kafel, siła 0,55 i 0,45, zanik
  4,5–15 m); które tekstury, mówi `rules.h` `groundGrain` po nazwie. Z gry (Fix 1817–1818, zawsze): druga tekstura koloru i druga wypukłość.
- **[nasze]** Gruby śnieg wokół bohatera i wydeptane ścieżki (Fix 1815–1816, życzenie użytkownika – nie usuwać bez prośby):
  `src/snowfield.cpp`, `src/snow_ground.cpp`, bit 17 w `shader/mesh.vert`. Wszystkie liczby nasze: 16 cm ± 20%, zasięg 23 m, ścieżka
  15 min, ogniska 95 cm, dach = coś ponad 250 cm nad ziemią. Gra ma tylko obrazek śniegu. Ścieżki nie trafiają do zapisu.
- **[nasze]** Padający śnieg (Fix 1812–1813, życzenie użytkownika): daleki śnieg do 30 m, rozmiary płatków ± 45%, prószenie
  w Nordmarze między opadami gry.
- ~~**[brak]** Z `WeatherStates.g3ws` nieużywane: chmury (grubość, kolor), Glow.~~ – Fix 1620: `CloudColor` i
  `CloudThickness` barwią i kryją chmury. **[zgad]** kształt chmur dalej z szumu portu (tekstury `CloudTexture1/2` encji
  `eCSkydome_PS` nieczytane), jaśniejsza strona od słońca – nasza; kolor do 2,0 (zapis 8-bitowy). Glow nieużywany.
- **[zgad]** Mgła (Fix 1168): odległość = głębokość widoku (D3D bez mgły zasięgowej; bajt `eCWeatherAdmin` +0x294 →
  `eSGfxFogData` +1 nieustalony), daleka płaszczyzna = odległość widzenia portu (gra: `FarClippingPlaneLowPoly`
  25000/50000/100000 cm). Czy mgła D3D obejmuje kopułę nieba – nieodczytane (port nie mgli nieba; możliwy szew, gdy
  FogColor ≠ HazeColor). Cząsteczki i ogień bez mgły.
- **[brak]** Burza piaskowa Varantu i mgła: stany bez cząsteczek (tylko dźwięk wiatru) – gra ma tu pewnie mgłę i
  chmury, których port nie rysuje.
- **[nasze] Wygląd bariery Vengardu** (Fix 1705, życzenie użytkownika – nie usuwać): wszystko ponad materiał gry w `shader/barrier.frag`
  (od znacznika „ours from here”) ma liczby dobrane na podglądzie. **[zgad]** składowa Opacity (port: czerwień; potrzebny `ge_default.fx`).
- **[zgad/nasze] Bariera magiczna Vengardu** (zrobiona: Fix 1696–1699, opis `docs/walka.md`): dotyk liczony z odległości od trójkątów modelu (30 cm,
  raz na sekundę), nie z fizyki; blokowanie wzroku i kamery bez odczytanych grup kolizji; −10 życia tylko dla bohatera i postaci w walce; bez
  zerowania `CurrentAttacker`.
- **[dane]** Właściwości szablonów świateł i efektów dynamicznych pozostają niepotwierdzone bez dostępu do DLL i danych
  `.pak`. Nie wpisano sztucznie `EffectPhase`, `Period`, `SpecularColor`, `CastShadows` ani kolorów i zasięgów
  pochodni: potrzebne są logi szablonów i porównanie z PC.
- **[dane]** Jasność Reddock (jaskinia): po strefach pogody (Fix 546) porównać z PC; potem skala 0,4.
- **[dane]** Encja opadów `eCPrecipitation_PS` (tekstura, kafelki, kostka, kierunek): port szuka jej w plikach
  świata (`.wrldat`, `.wrldatasc`, `.wrl`, `.lrentdat`); gdy nie znajdzie (linia `weather: precipitation entity not
  found`), krople są białe z alfą 0,5 (nasze). Wtedy poprosić o `python probki.py swiat "\.wrldat$" "\.wrldatasc$"`.
- **[zgad]** Spadek światła punktowego z odległością (`(1 − d/Range)²`) i migotanie pochodni – nasze; `Effect`
  (`eEDynamicLightEffect`), `EffectPhase/Period`, `SpecularColor`, `CastShadows` świateł nieczytane. Statyczne
  światła (`eCStaticPointLight_PS`) gra wypala w oświetlenie modeli – port liczy je jak dynamiczne.
- **[zgad]** Strefy pogody (Fix 546): kolejność według objętości z promienia / rozmiaru (gra: pudełko encji), stan
  bazowy strefy bez `WeatherEnvironment` = stan krainy (odczyt `FUN_10290340` niepewny). Od Fix 1839 strefy z całego
  świata (gra: gdy pudełko encji wchodzi w zasięg przetwarzania). Dwa pudełka Myrtany po 4–5 km przy Kap Dun port pomija nad
  krainą o innym środowisku – **[nasze]**: w grze przykrywają je mniejsze strefy, a dokładnej kolejności nie sprawdzono.
- **[nasze]** Środowisko krainy (Fix 1181): port wybiera je według krainy – od Fix 1839 z nazwy najbliższego
  kawałka terenu (`…_landscape_…`), przedtem z najbliższej osoby z miasta; gra daje resztę
  1 − suma pierwszemu środowisku listy, a krainy pewnie nadają wielkie strefy. Środowisko strefy bez stanów: port daje
  stan krainy, gra nie dodaje nic (czynnik liczony do sumy – ciemniej) – nie przeniesione. Sekwencery środowisk innych niż
  bieżące port przelicza tylko, gdy strefa ich używa (gra: wszystkie co klatkę); zapis gry trzyma tylko sekwencer krainy.
- **[zgad]** HDR (Fix 550): nie wiadomo, czy gra na PC ma HDR włączony (`EnableHDR`, opcje) – port zawsze mapuje tony
  z `IP_HDRI.fx`. ~~Bloom (`IP_MaskHighLights`, `BloomImage`) nierysowany.~~ Fix 1621: bloom rysowany (maska jasnych
  miejsc na ¼ ekranu, rozmycie 13 tekseli, aberracja). Ogień i cząsteczki (`fire.frag`,
  `particle.frag`) bez mapowania tonów. Sekcja `ge3.ini` wartości `Render.HDR*` przyjęta jako `Engine.Setup`.
- **[zgad]** Efekty (Fix 557): opcja jak suwak Bloom gry (0 wył., 1 Bloom, 2 HDR); ~~bloom nierysowany, więc „Bloom”
  = obraz bez mapowania tonów (`PS_Bloom`: tylko saturate).~~ Fix 1621: „Bloom” = bloom z `Render.Bloom*`, „HDR” = mapowanie
  tonów i bloom z `Render.HDRGlow*`. Nie wiadomo, czy przy wyłączonym HDR silnik zmienia
  natężenie świateł – port bierze te same wartości. Domyślnie HDR (preset `VeryHigh`; `High` i `Medium` mają Bloom 1).
  `ColorGrading` = 0 we wszystkich presetach `ge3.ini` gracza – ~~tablica kolorów `G3_Color_LUT_*` nieprzeniesiona~~
  (Fix 1621: przeniesiona, opcja „Korekcja kolorów”, domyślnie wyłączona jak w presetach).
  Rampa gamma bez suwaka gamma (g = 1), nie obejmuje HUD ani ognia / cząsteczek.
- **[zgad]** Osie BackLight / SunLight półkuli (Fix 548/551) przybliżone kierunkiem słońca; GroundLight (encja
  `eCHemisphere_PS`) nieczytany. Skybox gry (`ge_skydome.fx`) nieprzeniesiony – niebo portu.
- **[zgad]** Kształt łuku słońca i księżyca portu (gra: nachylenie 60°/50° względem encji `World_MCP`); czas zgodny.
- **[zgad]** Ziemia pod opadami szukana pionowo (`groundHeight`), gra śledzi promień wzdłuż `Direction`.
- **[zgad]** Klimat materiału kroków (efekty `eff_step_*`) dalej według krainy, nie z pogody.
- ~~(Fix 1629, odczyt) Kroki na skórze (materiał 7) i glinie (8) – cisza: `g3.efm` nie ma tych efektów, a gra nie szuka
  zastępstwa (`gCEffectSystem::StartEffect` 0x10060850). Zastępcze `earth_01` portu (Fix 1030) usunięte razem z podwójną
  drogą kroków bohatera.~~ – błędny odczyt, poprawione w Fix 1631: materiał zamienia wcześniej
  `FindFloorWaterCeiling` (0x100eb030) – poza Wood, Water, Stone, Earth, Snow, Grass, Damage, Sand każdy to Earth.
- **[zgad]** (Fix 1631) Podłoże z materiałem 0 (None) w porcie: według klimatu (Varant piasek, Nordmar śnieg). Gra przy
  trafionym podłożu z None dałaby Earth, ale port nie zna materiału terenu z siatek sektorów (też 0), więc klimat zostaje.
- **[nasze]** (Fix 1631) Pula dźwięków efektów: 32 głosy (gra: 64 kanały FMOD na wszystkie dźwięki, `System::init`
  w `eCAudioSystem::Create`); `nosound.ogg` (pusty plik efektów) nie zajmuje głosu.
- **[zgad]** `drawFires` – zgadywane płomienie, używane tylko gdy brak mapy efektów.
- **[nasze]** (Fix 1632) Mewy wyciszone na życzenie gracza: każdy dźwięk z „seagull” w nazwie (`silencedByUser`,
  `src/ambience.h`). W grze ich słychać – do zdjęcia, gdy głośność dalekich dźwięków będzie jak na PC.
- **[nasze]** (Fix 1706) Ptaki stad (`gCFlock_PS`, mewy) poza walką na życzenie gracza: bez celu łuku / czaru, pociski przez nie
  przelatują, `enlist` ich nie przyjmuje. Co gra robi z trafioną mewą, nieodczytane (`gCBoid` nie ma walki, ma `IsDead`).
- **[nasze]** (Fix 1707) Dźwięk rzutu teleportu przeniesiony do nowego miejsca (`World::moveEffectSounds`). W grze
  `EffectCasterCast` rusza tuż przed `MagicTeleport`, jeszcze w starym miejscu.
- **[nasze]** (Fix 1709) Ogniska, kominki, misy i pochodnie, których efekt nie ma w plikach własnego `eCAudioEmitter_PS`, dostają trzask
  ze źródła ognia gry (`SFX_Env_Fire_01.wav`, pętla, 1 / 25 / 25000). Źródła dźwięku: najwyżej 8 naraz, wejście i wyjście przez 0,5 s,
  nowy głos co 0,13 s, a słuchacz to bliższe z dwojga: kamera (jak w grze) albo klatka piersiowa bohatera.
- **[zgad]** (Fix 1633) Ślady efektów (`eCDecal_PS`): nazwy właściwości szablonu przyjęte jak nazwy pól `Engine.dll`
  bez `m_` i liter typu (log wypisuje, które znalazł); kolejność kątów `DirectionOffset` (yaw, pitch, roll);
  `UseEntityDirection` w porcie: obrót postaci (gdy efekt go podaje) albo normalna dotkniętej powierzchni (broń o świat),
  inaczej sam punkt; `LifeTime` ≤ 0 – ślad zostaje do wyparcia przez nowsze.
- **[nasze]** (Fix 1633) Ślady przycinane do trójkątów kolizji portu (gra: siatki widoczne encji statycznych, z
  `CreateOnDynamicEntities` też ruchomych – port tego nie rozróżnia); najwyżej 64 ślady i 1500 wierzchołków na ślad,
  12000 razem; ściany ustawione wzdłuż kierunku rzutu (|cos| < 0,2) pominięte; ślad uniesiony 1 cm nad powierzchnię.
  Raport `skan.txt` nie ma klasy `eCDecal_PS` w żadnym szablonie, więc ślady mogą w danych gry w ogóle nie występować
  (Fix 1637).
- **[nasze]** (Fix 1638) `OnItemTouchesLevel` broni w ręku: port sprawdza ostrze (odcinek smugi) i drogę jego czubka, gra
  cały kształt kolizji broni; efekt w punkcie zetknięcia, nie przy encji broni.


## Dźwięk

- **[nasze]** (Fix 1628) Dźwięki efektów (kroki, ciosy, efekty klatek ruchów, wyciąganie broni) mają wspólnie 12 głosów;
  przy pełnej puli nowy wypiera najcichszy grający, gdy jest głośniejszy, w przeciwnym razie przepada. Liczba i zasada
  nasze – system dźwięku gry (kanały, priorytety) nieodczytany.

- ~~**[brak]** Polecenia rozmów `PlayMusic` / `SaySound`: obsługi nie znaleziono w DLL (napis tylko w `Script_Game`).~~
  – nieaktualne: `SaySound` (2) gra dźwięk `ID1` (`viewer.cpp`), `PlayMusic` (47) to domyślna gałąź – w grze nic.
  **[brak]** ruch `Entity1` przy `SaySound`.
- ~~**[brak]** Dźwięk pływania `eff_ani_swim_sound_01` (wyzwalacz w DLL nieodczytany; nie dodano zgadywanego czasu).~~
  – Fix 1617: efekt klatek ruchu (jeśli ruch pływania go ma – log `frame effect`); fale `SetEffectsByMode` – Fix 1618.
- **[zgad]** (Fix 1618) Fale przy pływaniu/brodzeniu: brodzenie – emitery na powierzchni wody pod bohaterem (gra: przesunięcie
  113 cm od początku encji, 0x103084c8); pływanie jak w grze od Fix 1680 (−128 cm od stóp + 285 cm z szablonu = 2 cm nad taflą); dźwięki efektu czasu trwania (runtime) nieodtwarzane; u NPC brak (port nie każe im pływać).
- ~~**[brak]** Kto uruchamia `eff_voi_fight_stumble_01..03` (stęknięcia przy zachwianiu) i `eff_ani_eat_*`/`drink_*`:
  tych nazw nie ma w `Script_Game.dll` ani `Game.dll` – pewnie zdarzenia ruchów `.xmot`, nieczytane.~~ – Fix 1617
  (efekty klatek z nagłówka `.xmot`, `UpdateFrameEffects` 0x1002eff0).
- ~~**[brak]** Przerwy między kwestiami SVM według rodzaju (0x1000bc20: kategorie z różnymi czasami) – nieodczytane,
  port mówi każdą.~~ – nieaktualne: zrobione w Fix 807 (`ScriptDll::svmPause`).
- **[nasze]** Muzyka (Fix 1176): ponowione `TriggerFollow` dostaje nowy stan, a pusta kolejka przy grającym fragmencie
  ponawia jego następstwo. Gra ma tu błąd (zdarzenia ze starym stanem usuwane jako nieaktualne → fragment dogrywa do
  końca i startuje od wstępu); port go nie odtwarza.
- **[nasze]** Muzyka gra dalej za błyskiem teleportu i w konsoli (Fix 1180); głośność muzyki 0,4 (opcji gry nie czytamy).
- ~~**[brak]** Muzyka w menu przed grą: gra robi to sekwencerem (`myrtana`/`title`, potem `explore` przy zamknięciu menu,
  `Game.dll` FUN_100905e0); port gra plik `myrtana_title_day_01` w pętli od początku.~~ – Fix 1619 (sekwencer, gdy jest
  gotowy; wcześniej plik). Na ekranie wczytywania utwór tytułowy – zgadywane (Fix 1108).
- **[częściowo]** Muzyka miast: `gCEffectCommandMusicTrigger` z `g3.efm` trafia teraz do sekwencera; lokacja
  `cityAt` nadal jest ustawiana co klatkę jako fallback. Zwycięstwo (`TriggerVictory`) przy uwolnieniu miasta
  nadal wynika z historii portu, a nie stanu enklawy 2 i `MusicPlayed`.
- **[zgad]** Strefa wody: parser odczytuje `RadiusOffset` i `SquareRadius` z komórek; port przelicza
  `SquareRadius` pierwiastkiem na promień. Wzory i progi dźwięków pochodzą z `UpdateWaterSounds`
  (Game.dll 0x101bab90); trzeba potwierdzić w logu telefonu odległości i poziomy `water_coast_01.ogg`,
  `water_oceanwaves_01.ogg` oraz `water_river_01.ogg`.
- **[zgad]** Muzyka (Fix 567–570): głośność 0,4 (opcja głośności muzyki gry nieodczytana).
- **[zgad]** Głośność dźwięków otoczenia: `Volume × MinDistance / odległość` – nasza interpretacja wygaszania FMOD.
- **[zgad]** Upadek (Fix 521, 636): wzór i gałęzie z `OnMovementModeChanged`, ale czas spadania wynika z naszej
  grawitacji `kGravity` = 2200 cm/s² (grawitacja gry jest w `Engine.dll`/PhysX, nieodczytana). Od której wysokości
  boli – sprawdzić na PC. `ZS_Acrobat` bez ruchu (akcja 0x3c ruchu walki, nazwa nieodczytana); efekt stanu 0x80 i
  gatunek 0x17 pominięte.
  - (Fix 1037) **[zgad]** Spadanie bez skoku: grawitacja 981 cm/s² (skok dalej 2200, aż zejdzie 50 cm poniżej
    miejsca wybicia). **[zgad]** Grunt bardziej stromy niż 70° to urwisko: bohater spada, zamiast się zsuwać, a
    upadek liczy się od początku spadania (silnik gry: PhysX, nieodczytany). `ZS_HeavyLand`: `Fall_Hit` z DLL
    (GetAni akcja 0x3c, faza 3); **[zgad]** po nim `Fall_Recover`.
- **[zgad]** Pływanie (Fix 522, 637): bohater trzyma się tak, że węzeł głowy w pozie pływania jest na powierzchni;
  wynurzanie/zanurzanie 300 cm/s – nasze. Na co działa `SlowModifier` przy brodzeniu – port mnoży prędkość lądową.
  Kamera nad wodą – nasza. Broń chowana przy wejściu (`HoldStacks(-1,-1)`); że nie da się jej wyciągnąć w wodzie –
  nasze (obsługa klawiszy w `PS_Swim_Loop` nieodczytana). Gaszenie płonącego (`eff_magic_firespell_target_01`) i
  utrata pochodni – port nie ma płonięcia ani pochodni w ręce. Zanurzenie mierzone jako głębokość wody
  nad dnem pod bohaterem (gra pyta encję wody, pole +0x18c – odczyt niepewny).
- **[zgad]** Głazy orków (Fix 523, 642): kolejność Tilt → Hold → Lift potwierdzona; kolejność faz Begin/Loop/End – po
  nazwach; głaz się nie rusza (ruchy `_I_` głazu nieodtwarzane); `FO_OrcBoulder` jako nazwa – zgadnięty klucz.
- **[zgad]** Zsuwanie (Fix 1635): przyspieszenie na zboczu `981·sin(kąt)` bez tarcia (gra: PhysX); efekt po ślizgu
  gaśnie, zamiast znikać od razu; podłoże w locie szukane do 10 m niżej. **[nasze]** próg utknięcia 2 cm na 1/60 s. Gdy
  szablon bohatera nie ma kątów – brak zsuwania i zwalniania na zboczach.
- **[zgad]** Wytrych (Fix 520): ~~animacja otwierania zamka (`gEAction_Lockpick` = 100) nieodtwarzana – bohater klęka
  jak przy zwykłej skrzyni~~ – Fix 1472 (Begin+Loop+End po kolei i klękanie `Kneel_Begin` przed nim – zgadywane); `FUN_10032a90` (czy ktoś widzi włamanie) pominięte.
- **[zgad]** Głębokość pływania i brodzenia z szablonu bohatera (Fix 639: `SwimDepth`, `StepHeight`); gdy go brak –
  200 / 65 cm z większości szablonów. Powierzchnia wody = części modeli z materiałem wody (po nazwie materiału: `water`, `ocean`, `river`, albo `eCShaderWater`; bez wodospadów, Fix 1671) – nasze.
- **[nasze]** Muzyka menu: osobny utwór `myrtana_title_day_01.ogg` tylko do chwili, gdy sekwencer jest gotowy (Fix 1619;
  gra: od razu sekwencer). Stare pętle muzyki w `Ambience` grają tylko bez `g3.mul` / dekodera Ogg.
- **[nasze]** Stare tła portu (dzień, noc, wiatr) i losowe ptaki – grają tylko bez `g3.ams`; do usunięcia, gdy
  `g3.ams` zawsze działa.

## Wydajność i grzanie
- **[nasze]** (Fix 1277/1278) Bez filmów (logotypy, wstęp, napisy końcowe) i bez opcji Filmy – gra PC je odtwarza; wyłączone na prośbę gracza po awarii sterownika u testera (odtwarzacz Bink).
- **[nasze]** (Fix 1270) Profile jakości wg testu wydajności gracza (nie ge3.ini gry, które były pod PC).
- **[nasze]** (Fix 1268) Przerzedzanie roślin z odległością (1/3 i 2/3 zasięgu, zanikanie 5 m) – gra tego nie robi: eCVegetation_GridNode::CacheInGeometry (0x1027d830) bierze co N-tą wg VegetationQuality i piecze cały węzeł siatki w jeden bufor (jedno rysowanie na teksturę), bez zależności od odległości. Na prośbę gracza.
- **[nasze]** (Fix 1267) Rośliny w dwóch przebiegach (głębia, potem kolor Equal) i bez reliefu/połysku – do sprawdzenia testem wydajności (Trawa: pełna vs brak) i na oko (dziury lub migotanie trawy = różna głębia w przebiegach).
- **[nasze]** (Fix 1266) Połysk zawsze wł., strefa daleka wył., Hi-Z wył. (opcje zdjęte po teście Fix 1264).
- **[nasze]** (Fix 1264/1265) Test wydajności: Opcje → Testy i logi → „Test wydajności” (na stałe, na prośbę gracza).
- **[nasze]** (Fix 1261) Cienie jak w OpenGothic-Android (daleka kaskada na telefonach): rzeczy o promieniu < 50 cm dalej niż 15 m od bohatera i postacie dalej niż 30 m nie rzucają cienia. Progi nasze (OpenGothic: 1 m / 30 m w swojej kaskadzie 51 m); gra PC rzuca cienie wszystkich. Do oceny na oko, czy nie widać znikania cieni.
- **[nasze]** (Fix 1262) Pomijanie zasłoniętych (Hi-Z, wzór: OpenGothic `hiz_pot.comp` + `visibility_pass.comp`): głębia świata zmniejszana na GPU do siatki 8×8 pikseli (`shader/hiz.comp`), odczytywana przez procesor po 2 klatkach (bufor Readback, bez czekania); komórki, kwadraty, obiekty i postacie całkiem za nią nie są rysowane. Test w starym widoku; gdy kamera przesunęła się > 150 cm albo obróciła > ~4° – bez testu w tej klatce. Do sprawdzenia: wyskakiwanie obiektów zza rogów, czy zysk w miastach/górach. Dalej możliwe: obcinanie po klastrach na GPU (drawIndirect), też dla cieni.

- **[nasze]** (Fix 1258) Opcja „Oświetlenie świata”: najwyższe `LightIntensity` słońca z pogody x1 / x2 / x2,5 / x3 (x3 = wartość gry bez przycinania); domyślnie x2 jak w Fix 1256. Na prośbę gracza – gra PC nie ma takiej opcji.
- **[nasze]** (Fix 1258) Świat (`World::init`: postacie, dialogi, miejsca, ~5 s) wczytywany na osobnym wątku za filmami i menu, jak OpenGothic (`Gothic::implStartLoadSave`, wątek „Loading thread”); menu od razu. Nowa gra / wczytanie przed końcem: ekran wczytywania, aż świat będzie gotowy. Do sprawdzenia: menu Wczytaj (opisy zapisów) zanim świat jest gotowy.
- **[nasze]** (Fix 1256) Słońce najwyżej ×2: `LightIntensity` pogody (słonecznie 3) przycinane do 2 – na prośbę gracza,
  bo rośliny (normalne w górę) wychodziły blade i żółte przy pełnym słońcu. Prawdziwa przyczyna to zapewne
  oświetlenie roślin (`MeshShading`, shader `ge_vegetation.fx` nie odczytany) – do sprawdzenia, czy po odczycie tę
  granicę da się zdjąć.

- **[nasze]** (Fix 1254) Krawędzie wycinanych tekstur: dzielenie koloru przez alfę (usuwa czarną obwódkę przy
  filtrowaniu) tylko dla tekstur z czarnymi przezroczystymi tekselami. Tekstury z kolorowymi (np.
  `G3_Nature_Plant_Grass_06`, jasnozielone) – bez dzielenia; próg jasności 0,06 [zgad]. Gra tego dzielenia nie robi
  (to nasz dodatek z Fix „no dark fringes”).

- **[zgad]** (Fix 1253) Kolor roślin: kolor wpisu `eCVegetation_PS` (ostatnie `u32` rekordu) jest kolorem wierzchołków
  geometrii roślin (`CacheInGeometry` 0x1027d830). Port mnoży nim teksturę; jak dokładnie `ge_vegetation.fx` go używa
  (np. × 2, tylko RGB), nie odczytano.

- **[nasze]** (Fix 1250) Odległość widzenia 2 km (ustawienie 4) – na prośbę do testu wydajności; gra PC ma najwyżej
  `FarClippingPlane` z ge3.ini (VeryHigh port: 1 km, Fix 1110/1111). Mgła pogody dalej ściąga koniec widoku, gdy jej
  `FogEnd` jest bliżej.

- **[nasze]** (Fix 1248) Start: pliki ludzi (`*_npc_*.lrentdat`, `sysdyn_*`, stwory) czytane i parsowane na wątkach,
  do 8 naraz (wcześniej po kolei, ~2 s z 6,2 s `world init` przed utworzeniem okna – szary ekran). Kolejność
  przyjmowania ludzi bez zmian.

- **[nasze]** (Fix 1247) Mapa cieni: obiekt pomijany, gdy jego kula, widziana od słońca, leży całkiem poza kwadratem mapy
  (wcześniej koło 1,5× połowy kwadratu wokół jego środka – rogi koła poza mapą). Ten sam obraz cieni, mniej trójkątów.

- **[nasze]** (Fix 1246) Bohater skinowany na GPU (`mesh_skin.vert`, jak postacie od Fix 1063): co klatkę idą tylko
  macierze kości zamiast skinowania ~10 tys. trójkątów na CPU i kopiowania całego bufora wierzchołków. Bohater i to, co
  trzyma, rysowani przed światem w przebiegu brył (test głębi odrzuca świat za nim); jako duch (podróż duszy) – po
  świecie, jak dotąd, bo jego przezroczystość potrzebuje tła.

- **[zgad]** (Fix 1245) Światła punktowe na obiekt: test zasięgu gry (`IsObjectInRange`, wirtualna metoda pod vtable
  +0x164 klas świateł) nie odczytany – port sprawdza, czy kula zasięgu światła dotyka kuli obiektu. Gra rysuje w jednym
  przebiegu najwyżej 2 światła punktowe (warianty `XFX_POINTLIGHT0/1`); port nie przycina do 2 (wszystkie światła
  z zestawu obiektu, do 16 w scenie), bo nie odczytano, jak gra rysuje obiekt z większą liczbą świateł.

- **[brak]** Fix 1063: bohater, skrzynie i drzwi nadal animowane na procesorze (tylko NPC na karcie graficznej).
- **[brak]** ~~Głębia ostrości (`DepthOfField`, `Render.DOFStart` / `DOFEnd`; filtr `eCIPImageFilterDOF::Create` 0x10115ab0
  z shaderem `IP_DOF.fx`), `Noise`, `Antialiasing`,~~ (Fix 1621) `LensFlare` ~~, `ColorGrading`~~ opcji gry (`Feedback` od Fix 1410);
  `ShadowQuality` 1–4 – poziomy silnika nieodczytane (port: 1024 / 2048). ~~Do DOF potrzebne próbki shaderów `IP_*.fx`.~~
- **[zgad]** Fix 1621, przebieg końcowy (`shader/post.frag`): maska bloomu liczona z obrazu po mapowaniu tonów i rampie
  gamma (gra: przed rampą); rozmycie krawędzi to nasz uproszczony filtr z progami gry (0,375 / 0,0625 / 0,25), nie pełny
  algorytm gry; skala szumu = rozmiar ekranu / 128 (gra: rozmiar bufora); niebo ma głębię dalekiej płaszczyzny, więc jest
  całkiem rozmyte (jak w grze, jeśli niebo pisze tam głębię – niesprawdzone). Kolejność etapów jak gra, ale gdy w jednym
  przebiegu są szum/tablica i rozmycie feedbacku, rozmycie czyta obraz sprzed szumu. Antialiasing i Noise presetów
  Medium/High: gdy `ge3.ini` gracza ich nie ma – 0 (zgadywane).
- (Fix 1617, odczyt) `TextureQuality` 1..3 gry = etap `LOD-Quality` 0..2 (Game.dll 0x100af5f0: `GetLoDQualityStage` 1 → 2,
  2 → 3, inaczej 1; suwak 1..3) – „Jakość tekstur: wysoka” portu to już poziom 3 gry. Filtrowanie „anizotropowe” portu:
  Tempest ustawia `maxAnisotropy` urządzenia (Adreno 16× = `TextureFilter` 4 gry); 2× / 4× gry niedostępne.
- **[zgad]** (Fix 1168) Zanikanie roślin: stałe `FadeOutStart` 0,65–0,75 (`DAT_10488730`, `DAT_105ef9ac` – druga w
  `.data`) i K = 255 (`_DAT_10488480`) nieodczytane ponownie z DLL (brak DLL pod ręką); wzór `ge_vegetation.fx` (alfa ×
  saturate((END − odległość) / (d + ext))) i odległość do kamery przyjęte; części roślin bez testu alfy nie zanikają.
  **[zgad]** Kolejność kęp przy przerzedzaniu: gra sortuje wpisy węzła siatki 1000 cm (`SortCompareEntry`), port numeruje
  w kolejności wczytania w komórce.
- **[brak]** Skinowanie postaci wciąż na CPU (gra robi to na GPU) i osobne wywołanie rysowania na każdą część
  modelu (do 7000 na klatkę w miastach) – instancjonowanie jeszcze nie zrobione.
- **[brak]** Kolizja w miastach do 900 tys. trójkątów (`collision_tris`) – do sprawdzenia, czy promień jej budowy
  nie jest za duży.
- **[brak]** Grupy `NoMip=true` w `imagequality.ini` (`_Intern`, `Startscreen`, `__GUI_*`): w DLL flaga jest zapisywana odwrotnie
  (wartość `false` daje 1), więc `Min` może przycinać także takie obrazy; port zostawia je w całości (nie sprawdzone).
- **[zgad]** Fix 1071: `VisualLoDFactor` / `ObjectCullFactor` encji (eCEntity +0x128 / +0x12c) i kontekstu (eCContextBase +0x48 /
  +0x4c) = 1,0 (wartości domyślne); dane encji z plików świata nieczytane. Które encje silnik odcina po zasięgu (flagi
  0x8000000 / 0x10000000) zamiast po wielkości – nieustalone: port odcina po wielkości tylko statyczne obiekty komórek.
  `ObjectDetails.fRangedBaseLoDOffset`, `fLowPolyObjectDistanceCulling`, `enuMeshLoDQualityStage` nieużyte. Zanikanie
  obiektów (alfa w paśmie 0,6–1,0 T) rysowane w całości `[nasze]`. Własne ustawienia (profil „własna”): ObjectDetails z
  odległości widzenia `[nasze]`.
- **[nasze]** Odległości rysowania (Fix 1057, porównanie w `docs/plan_rysowania_swiata.md` pkt 8): gra – szczegółowe
  obiekty do `DistanceHigh.fFarClippingPlane` 6000 / 8000 / 10000 cm, świat niskiej szczegółowości do
  `DistanceLow` 25000 / 50000 / 100000 cm; port – szczegółowe komórki do 300 / 450 / 600 m, horyzont od 200 m.
- **[nasze]** (Fix 1053) Instancing komórek świata: obraz powinien być identyczny jak wcześniej – do porównania
  zrzutami przed/po (Ardea, start gry; wybrzeże ok. 86134,14216). Pozycja wierzchołka liczona `viewProj · (model · p)`
  na karcie zamiast `(model·viewProj)` z CPU – możliwe drobne różnice głębi (migotanie nakładających się części);
  woda jeszcze bez instancingu; cienie instancyjne od Fix 1054.
- **[nasze]** (Fix 1055) Uproszczenie drzew na odległość: co rysuje niższy poziom (pień + konary + ½ kart, pień + ¼
  kart) – nasze, bo port buduje drzewa sam zamiast SpeedTree. Wzór przejścia z `Engine.dll` (0x102c5b80), granice z
  plików odczytane w Fix 1833 (tokeny 2003 i 2001 × wysokość w metrach), ale port nadal używa naszych 6000/20000 cm, bo jego dalsze poziomy
  są uboższe niż w SpeedTree. Wartości gry: log `tree …: its LoD in the game`.
- **[nasze]** (Fix 1052) Obiekty za małe, by je było widać (promień poniżej 0,3% / 0,2% / 0,12% odległości przy zasięgu niskim / średnim / wysokim, ok. 3 / 2 / 1,3 px), nie są rysowane. Progi dobrane przez nas, nie z gry.
- **[nasze]** (Fix 1051) Opcja testowa „Test - sam świat” (Wydajność): postacie nierysowane, bez logiki postaci, skryptów, straży i walki. Nie zapisywana; tylko do pomiaru, ile kosztuje sam świat.
- **[nasze]** (Fix 1049) Postacie dalej niż 80 m (2× Entity.ROI) aktualizowane co 16. klatkę zamiast co 4. Poza zasięgiem
  i tak są stawiane od razu u celu, a stworzenia nic nie robią. Dane bohatera do walki (ochrona, perki) liczone
  ponownie tylko przy zmianie ekwipunku, torby lub wiedzy, i co sekundę.
- **[nasze]** (Fix 1048) Wskazówki wydajności Androida (`APerformanceHint`, Android 13+): sesja z głównym wątkiem
  i wątkami roboczymi, cel = czas klatki z limitu (bez limitu 120 Hz), co klatkę zgłaszany czas pracy. System podnosi
  taktowanie rdzeni, gdy klatka nie mieści się w celu. Wpływu na grzanie jeszcze nie mierzono.
- **[nasze]** (Fix 1047) „Rozdzielczość 3D” (Opcje → Wydajność; 100 / 85 / 70 / 55%): obraz 3D rysowany w mniejszej
  rozdzielczości i rozciągany na ekran, HUD w pełnej. Profile jakości: niska 70%, średnia 85%, wysoka i bardzo wysoka 100%.
- **[nasze]** (Fix 1046) „Odległość widzenia” ustala też, jak często pozowane są dalsze postacie w polu widzenia:
  wysoka – od 12 / 20 m co 2. / 3. klatkę; średnia – od 8 / 15 / 25 m co 2. / 3. / 4.; niska – od 6 / 12 / 20 m.
- **[nasze]** (Fix 1041) Wątki robocze (rdzenie − 2, najwyżej 3) liczą pozę i skórowanie postaci; zderzenia, ragdoll,
  drgnięcia, broń w rękach, wysyłka siatek i cała logika SI zostają na głównym wątku. Wątki nie są przypięte do rdzeni.
  Wyłącznik: Opcje → Wydajność → „Wielowątkowość postaci” (Fix 1047: przeniesione z Grafiki). Rysowanie świata (Vulkan, Tempest) dalej na jednym wątku.
- **[nasze]** (Fix 1040) Testy podłoża: promień pionowy liczony osobną drogą (kwadrat trójkąta z góry, potem wysokość
  płaszczyzny – ten sam wynik co Möller–Trumbore, sprawdzony na 200 tys. losowych trójkątów). `groundHeight` pamięta
  1024 ostatnie odpowiedzi po dokładnym (x, z, yMax), czyszczone przy każdej przebudowie siatki zderzeń.
- **[nasze]** (Fix 1038) Animacja postaci w polu widzenia: poza 12 m poza i skórowanie co drugą klatkę, poza 20 m co
  trzecią (wcześniej poza 20 m co drugą). Gra animuje na GPU i takiego ograniczenia nie ma. Wpływy kości upakowane do
  początku tablicy (`Influence::pack`) – to samo skórowanie, tylko bez przeglądania pustych 17 miejsc.
- **[nasze]** Mapa cieni rysowana co drugą klatkę (między nimi zostaje stara z jej macierzą) – cienie ruchomych
  postaci odświeżają się ~20 razy na sekundę.
- **[nasze]** Postać poza widokiem (z zapasem 7 m) nie jest pozowana ani skinowana; dalej niż 20 m – co drugą klatkę.

## Zapis i import z PC


Pierwszy etap: bohater (miejsce, poziom, atrybuty, ekwipunek, założone rzeczy, pasek, umiejętności, zadania).
Brakuje (nie znalezione w zapisie): doświadczenia i punktów nauki (XP = minimum poziomu, LP 0), godziny i dnia,
odbytych rozmów (`known=` informacji), wpisów dziennika, reputacji, drużyny i stanu świata (zabici, skrzynie,
podniesione przedmioty, sektory historii). Zgadywane: `QuickSlot` 1..9 → miejsca 1..9, 0 → dziesiąte; gESlot
5/6 (plecy) jako założona broń.

- Fix 1647, 1795: zapis portu nie pamięta u postaci: kroku rozmowy ze strażą, `LastAttackerEntity` (ustawia go każdy cios, zanim
  ktokolwiek go odczyta), `CombatState`, kto używa którego obiektu (`gCInteraction_PS` `User`); bez stanu `ZS_*` z listy Fix 1795
  rutyna rusza według godziny.
- **[nasze]** Fix 1798: `CurrentAttacker` powalonego = ten, kto zadał ostatni cios (`ZS_Attack_End`); kto po `CancelAttack` ma do bohatera
  postawę 4 i więcej albo jest wrogiem z plików świata, zostaje wrogi (o nim decyduje walka portu, nie percepcja).
- **[nasze]** Fix 1799: efekt zapisanej chmury czaru zaczyna się po wczytaniu od początku; w grze `eCEffect` ma własny czas.
- **[zgad]** Fix 1646: `PutToGround` – końce mieszania współczynnika B (10 stojący, 2 w biegu), grawitacja 981 cm/s²;
  **[nasze]** granica 20 m, brak ruchu spadania u NPC (spada w swojej pozie).
- **[nasze]** Fix 1648: trawa uginająca się pod postaciami – w grze tego nie ma, wszystkie liczby nasze.

## Źródła zewnętrzne (do sprawdzania faktów)

- `georgeto/gothic3sdk` (GPL-3.0): nagłówki klas z eksportów DLL z offsetami pól (`GE_ASSERT_PROPERTY`), np.
  `g3/Engine/include/g3sdk/Engine/ge_precipitation_ps.h`, `ge_weatheradmin.h`, `ge_weatherzone_ps.h`; wyliczenia
  `EngineEnum.h`. Offsety `eCPrecipitation_PS` zgadzają się z naszym odczytem z Ghidry.
- `georgeto/g3dit` (GPL-3.0, Java): czytniki `.lrentdat`/`.node`/`.secdat` (`LrentNode`), nawigacji `.xnav`
  (`NavMap`: NavZone, NegZone, NavPath, PrefPath), opisy właściwości wszystkich klas (`classes/desc/CD.java`), wyliczenia
  (`enums/G3Enums.java`). Według niego czytamy już `.xnav` (Fix 513).
- Licencja GPL-3.0: kodu nie kopiujemy (port musiałby przejść na GPL), bierzemy tylko fakty (nazwy, układy pól,
  formaty) i sprawdzamy je w DLL i `.pak`.
- [nasze] Fix 1284: cache enklaw (`cache-enklawy.txt`) – nasz skrót czasu startu, nie ma go w oryginale. Jeśli mod zmieni pliki encji bez zmiany liczby plików, trzeba usunąć plik ręcznie.
- [nasze] Fix 1285: cache miejsc kreatur i punktów ucieczki (`cache-miejsca.txt`, `cache-ucieczka.txt`) – jak cache enklaw z Fix 1284; po zmianie plików encji przez mod bez zmiany liczby plików usunąć pliki ręcznie.
- [nasze] Fix 1287: skala obrazu 3D zmniejszana na ekranach większych niż 2608x1200 (ta sama liczba pikseli co na telefonie, na którym mierzono profile).
- [zgad] Fix 1292: ostrze drugiej broni jednoręcznej ma długość ostrza pierwszej (eCStrip_PS lewej broni nieczytany).
- [zgad] Fix 1293: przypisanie zadań do miasta w dzienniku po mieście rozmówców (gCHUDViewLocation2 w Game.dll nieodczytany). [nasze] Przyciski „Główne”/„Wszystkie” na mapie dziennika.
- [nasze] Fix 1300: mnożnik granic LoD drzew 1,5 / 2 dla „Wysokich” / „Bardzo wysokich” (cienie ×1); prawdziwe granice LoD silnika nieodczytane.
- [nasze] Fix 1301: profil „Ultra” (wszystkie wartości nasze: 2 km, 3D 100 %, trawa 100 m i przerzedzanie od 1/2, 3/4, drzewa LoD ×3, cienie małych rzeczy 30 m i ludzi 60 m, mapa cieni 4096). Zostało z planu: tekstury 3, anizotropia 16×, lasy horyzontu, drzewa za ostatnim LoD.
- **[zgad]** Fix 1376: drogi bogów w przejściu fabuły po nazwie zadań (`Innos_*`, `Adanos_*`, `Beliar_*`); wybór filmu zakończenia (skrypt `Script_Game.dll`) nieodczytany – port przy `EndGame` puszcza tylko napisy końcowe.
- **[zgad]** Fix 1379/1382: zadanie zabicia innego boga dozwolone w drodze boga, gdy ofiara nie daje ani nie kończy zadań tego boga (przybliżenie „kogo droga potrzebuje żywego”; opis drogi Adanosa od gracza).
- **[zgad]** Fix 1380: przejście fabuły wkłada przedmioty zadania „przynieś” do obiektu-celu (nie postaci, np. piec `Erzofen`) przez jego użycie; skrypt gry nieodczytany.
- **[zgad]** Fix 1383: rozmowa z obiektem z własnymi rozmowami (piec `Erzofen`) otwierana „użyj” jak przy posągu boga, bez animacji; interakcja z `Objects_Interacts_Story_Erzofen.tple` nieodczytana.
- ~~**[zgad]** Fix 1387: `SelfIllumination` materiału dodawane do koloru po oświetleniu (`kolor × światło + źródło`); jak robi to `ge_default.fx` (`XFX_PS_SELFILLUMINATION`), nieodczytane – poprosić o `ShaderMaterial/Effects/ge_default.fx` (`Materials.pak`). Rysowane z grafu tylko: 1–2 warstwy jednego obrazka z przewijaniem, mieszane alfą wierzchołka; światło własne = kolor × (alfa × w + stała). Inne układy (rotator, oscylator, mapy normalnych z przewijaniem) – nie, log `not drawn`.~~ – Fix 1388: potwierdzone w `ge_default.fx` (SelfIllumination dodawane do koloru po świetle i połysku, przed mgłą, poza dodatkowym przebiegiem świateł)
- **[brak]** Skóra (`eCShaderSkin`): źródło `SubSurface` i `SubSurfaceRollOff` (światło przenikające skórę) nierysowane; wzór `XFX_PS_SUBSURFACE` w `ge_default.fx` nieodczytany.
- **[nasze]** Fix 1760: „Szczegóły postaci” i wszystkie ich liczby (odległości klatek ruchu, cieni, przesunięcie mipmap −0,5 / +0,5 / +1,25).
- **[nasze]** Fix 1757, 1772: rozsuwanie walczących, dwojga stojących głęboko w sobie i łba stojącego stworzenia z ciała bohatera; w grze stojącego nie przesuwa nic.
- **[zgad]** Fix 1392/1393: lightmapa typu Mixed – wierzchołek bez własnego światła (czarny w `.xlmp`) zostaje przy świetle portu (światła statyczne obiektu), bo w grze oświetla go obrazek lightmapy, którego port nie rysuje. Pula kolorów lightmap: najwyżej 8 M kolorów (32 MB), potem budowana od nowa z wczytanych komórek **[nasze]**. Obiekty rysowane pojedynczo (duchy) i niższe poziomy szczegółów – bez lightmapy.
- **[zgad]** Fix 1395: rozmowa typu 3/4 z rodzicem, której pierwsza linia nie jest gracza (ani `Description`), wykonuje się sama po rodzicu zamiast być wyborem – ze wzoru danych (310 rodziców); gałąź `gCInfoManager_PS` w `Game.dll` do odczytu (potrzebny `Game.dll`). Pięć takich rozmów bez rodzica (`FILLER644`, `FILLER675`, `FILLER281`, `SKALVERAM331`, `FanQHumanF162`) zostaje wyborami.
- **[nasze]** Fix 1412: podnoszenie przedmiotu przerywane po 4 s (zabezpieczenie przed zablokowaniem bohatera).
- **[zgad]** Fix 1415: strona bramy (wchodzi/wychodzi) od środka stref miasta o `SecurityLevel` 2–3, gdy punkt strażnika jest poza nimi; inaczej od średniego położenia mieszkańców (Fix 1009). Jak robi to gra (Behind/Front strażnika `ZS_Guard`), nieodczytane.
- **[zgad]** Fix 1418: miejsce efektu pracy (iskry, wióry) = najniższe położenie narzędzia w pętli ruchu; w grze efekt przypięty do zdarzenia ruchu, nieodczytane.
- **[zgad]** Fix 1422: miejsce iskier/wiórów = wierzch modelu kowadła / kozła z kłodą; w grze efekt przypięty do zdarzenia ruchu (kość?), nieodczytane.
- **[zgad]** Fix 1423: kiedy w pętli ruchu startuje efekt pracy – nadal stały rytm (zdarzenia klatek ruchu `.xmot`, tablica pod +0x4c zasobu ruchu, nieczytane); przy szablonie bez przesunięcia miejsce z Fix 1422; czy w rozmowie gra przerywa pracę – nieodczytane (port: praca trwa, bez obrotu).
- **[zgad]** Fix 1424: przerwanie czynności przy rozmowie (ruch wyjścia, potem ta sama część od nowa) – na podstawie opisu użytkownika z PC; `ZS_Talk` (odczytany w Fix 1694) każe stojącemu tylko obrócić się do bohatera.
- **[nasze]**, życzenie użytkownika (Fix 1694): siedzący nie zmienia pozy w rozmowie także z bohaterem za plecami (gra: poza `IsInFOV` wstaje) i trzyma dalej swoją rzecz (gra: odkłada).
- **[zgad]** Fix 1425: wyjście z pulpitu = `_Begin` od tyłu (brak `_End` w plikach; jak gra kończy pulpit u NPC – nieodczytane).
- **[zgad]** Fix 1429: odbicie `eCColorSrcCubeSampler` rysowane światłem nieba (hemisfera) zamiast sześciennej tekstury gry.
- **[zgad]** Fix 1432: układ ścian tekstury sześciennej w `.ximg` (wybierany gładszy z dwóch) i orientacja ścian D3D w osiach świata portu.
- **[zgad]** Fix 1433: `ZS_ObserveSuspect` przy skrzyni nie kończy się po przekroczeniu `DAT_101074c4`, dopóki bohater jest przy skrzyni (koniec obserwacji na PC nieodczytany).
- **[nasze]** Fix 1434: wywar w kotle (tarcza na 4/5 wysokości, obrazek i kolor z portu) – w plikach gry nie znaleziony.
- ~~**[nasze]** Fix 1436: próg ciosu mocy na ekranie dotykowym 200 ms~~ – Fix 1437: znowu 100 ms jak w grze, z regułą puszczenia przycisku z DLL.
- ~~**[nasze]** Fix 1438: dwie bronie 1H – każde stuknięcie w trakcie ciosu daje cios mocy~~ – Fix 1439: tylko szybkie (do 300 ms).
- **[nasze]** Fix 1439: dwie bronie 1H – stuknięcie do 300 ms po poprzednim daje cios mocy („świder”), wolniejsze zwykłe ciosy; próg 300 ms zgadywany między tempem 6/s a 2/s użytkownika. Fix 1440: ten świder zawsze z P0 (`P0_PowerAttack_*_R`).
- **[brak]** (Fix 1468) Choroba bohatera nie jest zapisywana w zapisie gry (jak trucizna); spowolnienie ruchów walki chorego (× 0,75) tylko u NPC, jak w `FUN_100042a0`.
- **[zgad]** (Fix 1470) Stan snu NPC (`AIMode` 7) w porcie: tylko na miejscu do spania (`rtnStage` 2) i w czarze snu; skradanie z bronią białą jako `AniState` 4 jak w `host.aniState`. Łup śpiącego: w grze stan `PS_GonnaLoot`, ten sam co przy ciele – port idzie tą samą drogą co przeszukanie ciała.

- **[nasze]** Fix 1477: pochodnie świata z efektem pochodni z ręki (`It_Torch_Burning`) zamiast `eff_item_torch_01` – życzenie użytkownika.
- **[zgad]** Fix 1477: obrazek `Perk_OrcHunter` – gdy `g3.igl` nie ma własnego, obrazek `OrcSlayer`; właściwy do ustalenia z logu.
- **[zgad]** Fix 1480: wpis `Perk_Acrobatic` w oknie umiejętności bez szablonu gry (kategoria 6); obrazek Łowcy orków = `it_perk_orcslayer`.
- **[zgad]** Fix 1481: `RevertPlayingAni(…, 100)` po strzale jako 0,1 s; dźwięk naciągu (efekt z `sfx_ani_fight_bow_draw_*`) odtwarzany razem z `_Cock` broni i u NPC; strzał NPC z `eff_ani_fight_bow_shoot_01` (`_AI_Shoot` nie ma efektu); cięciwa łuku opuszczonego bez strzału wraca.
- **[częściowo]** Fix 1483: „Nowa gra” bez ponownego wczytania świata – resetowane: rutyny, stan miast ze skryptów, miejsca przyjaciół; pamięć statyczna emulowanego `Script_Game.dll` (liczniki stanów) zostaje z poprzedniej gry (nieprzeszkadzające wg dotychczasowych logów). Pełne odtworzenie świata (`World` od nowa) byłoby pewniejsze, ale wymaga przebudowy powiązań przeglądarki ze światem.
- **[zgad]** Fix 1484: punkt docelowy orka najazdu (`GetCurrentDestinationPoint`) wybierany według pory dnia jak w `planDay` (praca 6–20, odpoczynek 20–24, sen 0–6, inaczej punkt pracy) – nie widziane w logu PC; bieg 450 cm/s, gdy szablon nie podaje `ForwardSpeedMax` (zapas walki). Orkowie daleko od bohatera (poza walką portu, >90 m) nie biegną – gra też nie liczy postaci poza zasięgiem przetwarzania.
- **[zgad]** Fix 1485: `FUN_1000a070` dla orków najazdu – gracz liczony jako jedna z postaci `GetNPCs`, wybór co 0,5 s (czas nieodczytany), wynik `GetAttitude` trzymany 2 s; **[brak]** gałąź łuczników (`FUN_10003240` == 1) i pływanie/nurkowanie celu. Bez skryptów: wrogiem bohater i strona obrońców.
- **[nasze]** Fix 1487: zmiana broni NPC (biała ↔ łuk/kusza) natychmiast, bez ruchów chowania i dobywania; sprawdzana co 0,5 s w walce (gra: na początku `ZS_Attack` i w jego wywołaniach). **[brak]** łuki z ekwipunku encji (`e.inventory`) – tylko zestawy skarbów; gałąź magów `FUN_1004a030` (klasa 1) i lodowego golema bez zmian.
- **[nasze]** Fix 1488: cel wybierany sam przy dobytym łuku/kuszy (ocena przycisku namierzania; `PSFocus` gry w trybie kamery 2 nieodczytany) i krótkie stuknięcie strzału = pełny naciąg i strzał (ułatwienie dotykowe; na PC trzeba trzymać).
- **[nasze]** Fix 1597: podczas najazdu na Ardeę sojusznik powalony przez bohatera nie zapamiętuje ataku (gra: `Defeat`
  0x10027510 → `MemorizePlayerCrime(…, 2)`), skrypty DLL też nie zapisują mu przewinienia; XP za pierwsze powalenie
  zostaje.
- **[nasze]** Fix 1601: walka o Ardeę trwa dla portu także po uwolnieniu wsi, dopóki któryś ork najazdu walczy albo ucieka w promieniu 90 m od Ardei (nasza granica). Od Fix 1773 służy to tylko
  niezapamiętywaniu przewinień (Fix 1597).
- **[nasze]** Fix 1490: wybór celu orków wręcz „wolny w 10 m, inaczej najbliższy” zamiast `FUN_10001880`/`FUN_10008b30` (życzenie użytkownika).
- **[zgad]** Fix 1491: ork bez własnego punktu `AttackPoint` dostaje najbliższy wolny punkt 108 z plików miasta; skąd nawigacja gry bierze punkt docelowy orków najazdu – nieodczytane (ich punkty rutyny w logu puste).
- **[zgad]** Fix 1492: NPC strzela tylko nakładką „fwd” (bez odmian up/down wg kąta do celu, które ma bohater); wygaszanie 0,1 s nasze.
- **[nasze]** Fix 1496: przy śmierci najpierw ruch upadku, potem fizyka ciała z 1/3 pchnięcia – zastępstwo fizyki PhysX gry (`ZS_RagDollDead`, tryb ruchu 0xe), której solver portu nie odtwarza.
- **[nasze]** Fix 1497: wygięcie najbliższej kości przy trafieniu w `WeaponTrigger` (do 60 cm) i sprężyna „mięśni” (omega/zeta według części ciała, kość nadrzędna 30 ms później) – w grze tego nie ma, wszystkie liczby zgadywane.
- **[nasze]** Fix 1498: NPC bez siadania po ciosie, bohater siada tylko po PowerAttack/HackAttack/WhirlAttack, ork pada przy 10% życia – wbrew `OnHit` (siła ≥4 sadza człowieka i orka), na życzenie gracza.
- **[nasze]** Fix 1668 (zamiast Fix 1499): ostrze trzymane poza ciałami cofnięciem ręki (grubość ostrza 2 cm, dotyk 2 cm, najwyżej 60 cm, 15 i 4 m/s; rękojeść wspólna do 16 cm; ciało bez kapsuł kości – jedna 25 cm).
- **[nasze]** Fix 1670: pysk i ogon cofane od ścian (połowa szerokości 12 cm, min. 3 m/s, do 25 m od bohatera, cel rutyny przy ścianie zaliczony z odległości pyska + 20 cm).
- **[nasze]** Fix 1667: kości trzymane poza ciałem drugiego (luz 3 cm, przednie łapy 12 cm, najwyżej 5,5 m/s).
- **[nasze]** Fix 1666: przód ciała stworzenia do głowy modelu, odległość od celu dłuższa o `bodyExtra`, szerokość o ściany jak przed poprawką; masa ciała nadal ze zgadywanej kapsuły gatunku.
- **[nasze]** Fix 1500: upadek przy śmierci zwolniony 1,8× z krzywą 0,5u+0,5u² i przejściem z ostatniej pozy 0,6 s (zamiast 0,2 s) – w grze upadek to fizyka PhysX.
- **[nasze]** Fix 1501: odrzut zabitego (1,5× pchnięcia, 120–320 cm/s, wygaszanie 0,35 s) i wygięcie tułowia/głowy/ramion w locie (0,45 rad, narastanie 0,12 s) – zastępstwo impulsu i stawów PhysX.
- **[nasze]** Fix 1503: ragdoll z mięśniami – przyciąganie węzłów do pozy ruchu upadku (35% na 1/60 s, słabnie 1−u²), start od ciosu z pchnięciem 120–320 cm/s; zastępstwo stawów PhysX.
- **[zgad]** Fix 1504: odrzut ragdolla 2,5× pchnięcia (250–550 cm/s, 1/5 w górę), tarcie 0,8 na krok, wzniesienie podłoża do 40 cm. Gra: sprężyny stawów `BoneJointSpring` 20050 / tłumienie 0.001 (dane z `skan.txt`) – jeszcze nieprzeniesione (port ma przyciąganie do pozy z Fix 1503).
- **[zgad]** Fix 1505: podrzut zabitego 300–450 cm/s w górę + 1/5 pchnięcia w poziomie; mięśnie puszczają po lądowaniu (1/4 węzłów na ziemi) w 0,3 s.
- **[zgad]** Fix 1507: sprężystość ciała na ziemi 0,18 na krok, dopasowanie kształtu do pozy leżenia z obrotem (zastępstwo sprężyn stawów `BoneJointSpring` 20050 z gry).
- **[zgad]** Fix 1509: kierunek odrzutu = od punktu trafienia przez oś ciała + kierunek ciosu; poziomo 0,35 pchnięcia + 80·blisko trafienia + 120·wysokość nad biodrami.
- **[nasze]** Fix 1512: punkt trafienia na kapsule kości najbliższej ostrzu (do 160 cm), nie na WeaponTrigger z gry.
- **[nasze]** Fix 1513–1514: ciało stałe po sprężystości (dopasowanie kształtu k=1 wokół piersi, ziemia podnosi całą bryłę) – w grze stawy PhysX.
- **[nasze]** Fix 1515: trafienie czeka na dotknięcie kości (6 cm) albo najbliższy punkt; krok ataku do 60 cm (300 cm/s) – w grze trafia już dotknięcie WeaponTrigger.
- **[zgad]** Fix 1516: tarcie leżącego ciała 0,35 s (sprężyste) / 0,06 s (stałe); ~~spoczynek 0,8 s po zesztywnieniu~~ (zastąpione w Fix 1520).
- **[nasze]** Fix 1519: odrzut NPC (przesunięcie z ruchu zachwiania i pchnięcie ciosu) razy 0,5 (`Tuning::npcKnockbackScale`). `CalcAniVelocity` w grze nie ma takiego mnożnika; zmiana na życzenie, bo 200 cm u orków wyglądało za dużo.
- **[nasze]** ~~Fix 1496–1521 (ciało zabitego: spowolnienie, rzut, mięśnie, ragdoll)~~ wyłączone w Fix 1522 (`kNpcDeathAsHero`); fizyka ciała jak w grze (PhysX, `Future.md`) dalej brak.
- **[nasze]** Fix 1520: zabity leżący bez ruchu 3 s (wolniej niż 5 cm/s) puszcza mięśnie i leży bezwładnie. Bryła niespokojna przez 6 s też je puszcza. Progi zgadywane; w grze jest ragdoll PhysX ze sprężynami stawów (`BoneJointSpring`, zob. `Future.md`).
- **[nasze]** Fix 1521: rzut z napiętymi mięśniami (Fix 1505) także dla stworzeń bez animacji upadku; mięśnie trzymają pozę konania na ziemi albo leżenia.
- **[nasze]** Fix 1523–1524: fioletowy przycisk szybkiego łupu także przy skrzyniach bez wytrycha. Przy ciele zabiera też broń w promieniu 50 cm. W grze tego nie ma (rozszerzenie quickloot z Fix 983).
- **[nasze]** Fix 1525: szybki łup skrzyni bez animacji klęczenia, wieka i klucza; broń przy ciele w promieniu 100 cm.
- **[brak]** Fix 1526: nowa gra przywraca stan portu, ale nie wczytuje świata od nowa jak `gCWorld::RestartWorld`. Coś, co trzymamy na postaciach poza listami z Fix 1518/1526/1527, mogłoby zostać z poprzedniej gry. Przy następnym takim zgłoszeniu szukać w `World::startPlaces` / `Viewer::resetMemories`.
- Fix 1673 **[nasze]** (prośba użytkownika): fale morza (8 długości 1–29 m, do 130 cm, ostre grzbiety), piana, prześwit grzbietów, iskry słońca, kolory głębi (światło na dnie i zmarszczki jezior usunięte w Fix 1675). Powierzchnia modelu jest najwyższym miejscem fal; linia horyzontu i gra (pływanie, głębokość) zostają przy płaskiej tafli. Morze rozpoznawane po `ocean` albo `water_sea` w nazwie materiału.
- Fix 1682 **[nasze]**: piana morza (czoło fali przy głębokości 1,5–25 cm, okres ok. 8 s, rwane płaty na grzbietach); gra nie ma piany na morzu.
- Fix 1681 **[nasze]** (prośba użytkownika): plusk wody – krople, mgiełka, piana (`src/splash.h`: 50 / 110 / 210 cm w górę; próg biegu 280 cm/s, upadku 200 cm/s, od 15 cm głębokości), dźwięk `eff_ani_dropinwater_01` przy upadku do płytkiej wody, liczba kręgów. Gra ma dźwięki kroków i `ZS_DiveIn` oraz fale `SetEffectsByMode`.
- Fix 1683 **[nasze]** (prośba użytkownika): plusk ciał (środek kości schodzi pod taflę szybciej niż 90 cm/s, woda od 15 cm; dźwięk `eff_ani_dropinwater_01` od 200 cm/s), łap (bieg i sprint, do 100 cm głębokości), strzał i broni; wielkości według promienia ciała, stopy i modelu. Z gry: `eff_col_arrow_water_01` **[zgad]** (nazwa z `OnItemTouchesLevel` i materiału wody; czy tafla liczy się tam jako „level”, nieodczytane).
- Fix 1680 **[nasze]**: cząsteczki za taflą (pod wodą, za wodospadem) są przez nią zasłonięte w całości, bo rysują się po wodzie.
- Fix 1675 **[zgad]** / **[nasze]**: jednostki z Fix 1672 są już odczytane. Zostało: znak kąta obrotu map fal; dno przechodzi przez jedną przezroczystość (średnia z trzech barw), liczoną dla przeciętnego gruntu, bo obraz pod wodą jest już po krzywych; niebo w odbiciu to gradient portu, nie kopuła gry; mapy fal rzeki na materiałach `eCShaderDefault` z wodą w nazwie (`River_02`…`26`, `Oasis`, `Water`); zielonkawy kolor głębi jezior i granat morza.
- Fix 1676 **[brak]**: głębia siatek `…depth…` nie bierze udziału w liczeniu brzegu wody; encje z `Enabled` / `RenderingEnabled` 0 w pliku są rysowane (log `entity … RenderingEnabled 0`).
- Biel fal przyboju na morzu (Fix 1679) **[zgad]**: jasność to `Specular` × `DirLight.colSpecular`; `Engine.dll` 0x10241e80 tylko przepisuje kolor z opisu światła, a miejsce, gdzie ten opis powstaje (czy z `Intensity`), nie jest znalezione. Port mnoży przez `Intensity`.
- Fix 1674 **[nasze]**: wodospad dodawany jest przez a + b − a·b na obrazie po krzywych (gra dodaje przed `IP_HDRI`), bez połysku 0,25 i mapy normalnych; która alfa wierzchołka (strumień 4) jest tą z materiału – przyjęte jak w terenie.
- Fix 1656 **[nasze]**: mokre ciało po wyjściu z wody (gra nie ma takiego efektu); czas schnięcia 90 s, przyciemnienie (0,52), odbicie nieba (3% + 40% na krawędziach, 35% koloru), odblask słońca (35%; Fix 1665) i nierówna krawędź to nasze liczby. Bez wyłącznika na prośbę użytkownika. Pod wodą bez połysku (Fix 1678).
- Fix 1653 **[nasze]**: postać zwalnia (do 1/4), dopóki nie odwróci się w stronę drogi; jak gra prowadzi ją po łuku (`ProcessMovements`), nie jest odczytane.
- Fix 1655 **[nasze]**: ktoś, kto wypadnie z walki leżąc (sektor wyłączony), leży jeszcze 5 s i wstaje.
- Fix 1834 **[nasze]**: w powietrzu bohater wchodzi na krawędź do 55 cm (na ziemi 65 jak w grze); ciało sprawdzane na 67–130 cm zamiast kształtu PhysX.
- Fix 1835 **[nasze]**: wychodzenie osób ze środka pulpitu, kowadła itp. (wolne miejsce wokół, krok 130 cm/s, poza wzrokiem od razu); w grze kształty nigdy się nie nakładają, a co robi osoba z zajętym miejscem, jest odczytane tylko częściowo.
- Fix 1658 **[nasze]**: ślady stóp na piasku (kształt, 31 × 13 cm, u orków 1,35×, 60 s, 640 sztuk, 18–26 m, ciemność 0,42) i rozpoznawanie piasku po nazwie materiału.
- Fix 1657 **[nasze]**: płynąc w bok, bohater obraca się w stronę ruchu (gra nie ma takiego ruchu, jej zachowania nie odczytano).
- Fix 1659–1660 **[nasze]**: ślady na śniegu (kolor, ciemność 0,38) i stworzeń: rysunek stopy według gatunku (lista `soleOf` w `src/footprints.cpp`), stopa = wierzchołki kończyny w dolnych 4% wysokości modelu, postawienie nogi = zejście do dolnej 1/5 jej drogi w ruchu.
