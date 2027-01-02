# Walka według skryptów gry (`Script_Game.dll`)

> **Fix 400–401:** stara walka jest usunięta z kodu. Wzory i liczby opisane niżej zostają, bo korzysta z nich nowy moduł `src/combat` (sekcja „Nowy silnik walki” na końcu).

Odczytane narzędziem `tools/dis.py` z `scripts/Script_Game.dll` (wersja z Community Patchem). Plików DLL ani ich
deasemblacji nie trzymamy w repozytorium. Tu są tylko zasady i liczby, z których piszemy własny kod.

Gra ma dwa zestawy zasad SI, a przełącza je bajt ustawień silnika `eSSetupEngine+0x1EB`. To opcja
`[Game] AIMode` w `Ini/ge3.ini` („CPT extended A.I. mode”). U gracza jest `AIMode=true`, więc liczy się
zestaw rozszerzony. Obok `ExtendedContent=true` (prawdopodobnie `+0x1EA`, drugi zestaw wzorów obrażeń).

## Akcje walki (`gEAction`, kolejność z `Game.dll`)

0 None, 1 Attack, 2 PowerAttack, 3 QuickAttack, 4 QuickAttackR, 5 QuickAttackL, 6 SimpleWhirl, 7 TurnLeft,
8 TurnRight, 9 SprintAttack, 10 WhirlAttack, 11 PierceAttack, 12 JumpAttack, 13 RamAttack, 14 HackAttack,
15 FinishingAttack, 16 Parade, 17 ParadeR, 18 ParadeL, 19 ExitParade, 20 QuickParadeStumble, 21 ParadeStumble,
22 ParadeStumbleR, 23 ParadeStumbleL, 24 HeavyParadeStumble, 25 QuickStumble, 26 Stumble, 27 StumbleR,
28 StumbleL, 29 SitKnockDown, 30 GetUpAttack, 31 GetUpParade, 32 LieKnockDown, 33 LieKnockOut, 34 PierceStumble,
35 Die, 36 LieDead, 37 LiePiercedKO, 38 LiePiercedDead, 39 AbortAttack, 40 Aim, 41 Shoot, 42 Reload, 43 Cock,
44 Cast, 45 PowerCast, 46 MagicParade, 47 QuickCast, 48 Summon, 49 Heal, 50 Wait, 51 JumpBack, 52 Fwd, 53 Back,
54 Left, 55 Right, 56 Move, 57 Jump, 58 Evade, 59 Slide, 60 Fall, 61 Dive.

Dalej (po 62 `COMBATACTIONS_END`): 63 Use, 64 Equip, 65 Reach, 66 Take, 67 Drop, 68 Hold, 69 HoldLeft, 70 HoldRight,
71 Transfer, 72 FlameSword, 73 Fry, 74 Eat, 75 Drink, 76 Stand, 77 Sneak, 78 Kneel, 79 SitGround. Fazy `gEPhase`: 4 Begin,
5 Loop, 6 End.

`SelectCombatMove` zwraca właśnie te numery (np. 50 – czekaj, 51 – odskok, 7/8 – obrót, 9 – atak w sprincie).
0x10004f80(akcja) sprawdza, czy postać może wykonać daną akcję (np. czy ma do niej ruch).

### Potknięcia w paradzie, uniki, dobijanie (Fix 1625–1627)

- `_AI_ParadeStumble` (0x10046f80): akcja 21, `AniState` 4 (parada trzymana). Strona z ruchu, który parujący gra
  **teraz** (nazwa pliku z `_L.` – lewa): `ParadeStumbleL` (23), w przeciwnym razie `ParadeStumbleR` (22). Szybkość
  z `FUN_100042a0`. Port (Fix 1625): `MoveSet::paradeStumbleR` z `<Rodzaj>_Parade_None_<W>_P0_ParadeStumbleR_Hit_N_Fwd`;
  brak pliku R – gra L. Log: `fight: X ParadeStumble -> ParadeStumbleR (22) (0x10046f80, Fix 1625)`.
- `_AI_HeavyParadeStumble` (0x10043490): akcja 24, `AniState` 2 (wyjście z parady), bez własnego ruchu – gra
  `StumbleL` (28) przy `_L.` w bieżącym ruchu parującego, w przeciwnym razie `StumbleR` (27). Wcześniej port brał
  stronę ciosu atakującego. Log: `fight: X HeavyParadeStumble -> StumbleR (27) by its own motion (0x10043490, Fix 1625)`.
- `_AI_GetUpAttack` (0x10041bd0): `HitDirection` 1, akcja 30, wywołanie zwrotne `OnAI_GetUpAttack`. Ruchy wstawania
  z ciosem / paradą (`SitKnockDown_GetUpAttack`, `_GetUpParade`) port czyta i gra od dawna.
- `ZS_EvadeLoop` (0x1003fb00), `ZS_EvadeLeft/Right/Forward/Backward` (0x100401d0, 0x100405b0, 0x10040970,
  0x10040d10, `AI_Evade.cpp`): ruchy `Hero_Evade<Kierunek>___P0________P1_` (wariant Spin przy pozie 2 lub 4), koszt
  wytrzymałości, akcja 58 Evade, przesunięcie z ruchu z `TraceRayFirstHit`, na koniec `PS_Melee_Loop`. **Nic ich nie
  woła**: `PS_Melee_Loop` (0x1007e750) nie ma przypadku 0x3a, `Game.dll` i `Engine.dll` nie znają tych nazw, w
  `Script_Game.dll` są tylko ich własne funkcje i rejestracja (0x100d53e0..0x100d5500). Port ich nie dodaje (Fix 1625).
- `HasAttackReasonToKill` (0x100103b0) przy 10 GateGuard i 11 Intruder: cel = gracz i `GetZoneAttitudeToPlayer`
  (`FUN_1000f410`) strefy gracza ≠ 1. Strefa z właścicielem i jego miastem: `SecurityLevel` 3 – sława polityczna
  frakcji właściciela < 75 → 3; `SecurityLevel` 2 – `PlayerFame` miasta < 75 → 3; `SecurityLevel` 1 → 2; inaczej 1.
  Port (Fix 1626): 10 liczone jak 11 (wcześniej strażnik bramy nigdy nie dobijał – Fix 915, obserwacja z PC zgodna,
  gdy bohater stał poza strzeżoną strefą). Log: `fight: X: GateGuard (10), the zone … attitude N - …`.
- `ZS_Attack_FinishingAttack` (0x10018860): krok 1 – cel `IsHumanoid` (0x10010f20: gatunek 0 człowiek albo 5 ork) →
  odzywka SVM `FinishingMove` (0x1000baf0, od siebie do celu), potem `_AI_Parade`; krok 2 – `_AI_FinishingAttack`;
  krok 3 – `ZS_Attack_End`. Port (Fix 1626): odzywka przy dobijaniu NPC przez NPC i bohatera (jedna, od pierwszego).
- `OnRansackBody` (0x1001fd70): `gEAction` 66 = **Take**, faza 4 (Begin, schylenie), złoto i odzywka, faza 6 (End,
  wstanie), `sAIWaitInstr` 2000 ms, `ZS_FetchWeapon`. Port (Fix 1627): ludzie grają
  `Hero_Stand_None_None_P0_Take_Begin_N_Fwd` / `_Take_End_N_Fwd` przez ich długość; orkowie (bez tych plików)
  klęczą 3 s [zgad]. Log: `ransack: X bends down to Y (gEAction 66 Take, phase 4 Begin, N ms, …)`.

## Odległości

- `GetCombatMoveLength(akcja)` (0x100aa270): o ile ruch akcji przesuwa postać do przodu (cm).
  Attack 120, PowerAttack 180, QuickAttack/R/L 60, SimpleWhirl 120, SprintAttack 180, WhirlAttack 180,
  PierceAttack 120, HackAttack 120, QuickStumble/Stumble/R/L 100, GetUpAttack 120, PierceStumble 100,
  pozostałe −1 (brak). Zombie w ataku 150.
- `GetAttackRange(akcja)` (0x1004e940): odległość, z której postać zaczyna akcję =
  zasięg ciała + `GetCombatMoveLength(akcja)` (przy −1: 120).
  Zasięg ciała w zestawie rozszerzonym (gatunek): Golem 110, Goblin 140, Troll 300, Minecrawler 170,
  Scavenger 115, Wolf 170, Boar 180, Sabertooth 200, Shadowbeast 200, Bison 150, Rhino 150, Ripper 170,
  Lurker i SwampLurker 200 (150 przy akcji 3), Varan 200, Snapper 200, Alligator 200, Trex 300, Bloodfly 110,
  Gargoyle 200, Ogre 220, FireGolem i IceGolem 110, ScorpionKing 120, Dragon 300.
  Pozostali, w tym człowiek i ork: 200 z bronią, 50 z gołymi pięściami.
  W zestawie zwykłym: Troll, Trex, Dragon 300, reszta 200.
  Przykład: ork z toporem zaczyna zwykły atak z 3,2 m, szybki z 2,6 m, mocny z 3,8 m, a ruch ciosu niesie
  go do przodu o 1,2 m / 0,6 m / 1,8 m.
- `GetCloseRange` (0x1004eb70): bliska odległość walki 500 cm (Troll, Trex, Dragon 600).
- Pomocnicze 0x1000db00: „walczy pięściami” (przedmiot w prawej ręce ma `UseType` Fist 8 albo 55;
  minecrawler nigdy).

## Sposób poruszania się (`GetCombatWalkMode`, 0x1001b060)

Wynik: 1 chód, 2 bieg, 3 sprint. Powód ataku 14 → sprint. Zombie → chód. Scavenger, Boar, Sabertooth,
Rhino, Snapper → sprint. Pozostali (człowiek, ork, wilk…) → bieg.

## Parada (`CanParade`, 0x1000d480)

Postać może sparować cios, gdy (po warunkach broni w 0x1000d640 i 0x1000d870):
- cios nie jest `HackAttack` (14),
- w zestawie rozszerzonym cios nie jest też `PierceAttack` (11), `WhirlAttack` (10),
  `FinishingAttack` (15) ani `SprintAttack` (9),
- broniący widzi atakującego (`IsInFOV`).

## Pętla walki SI (`ZS_Attack_Loop`, 0x10014d70)

Co krok `SelectCombatMove(ja, cel)` zwraca ruch walki, a pętla przechodzi do stanu o tej nazwie:
`ZS_Attack_Goto`, `_GoBack`, `_StrafeLeft`, `_StrafeRight`, `_Wait`, `_Attack`, `_SimpleWhirl`,
`_PowerAttack`, `_WhirlAttack`, `_QuickAttack`, `_Parade`, `_PierceAttack`, `_HackAttack`, `_JumpBack`,
`_Shoot`, `_Cast`, `_DrinkPotion`, `_Sprint`, `_TurnLeft`, `_TurnRight`. W stanie `Goto` postać idzie
do celu sposobem z `GetCombatWalkMode` (wywołanie zwrotne `OnAttack_Goto`). Gdy cel ma mniej niż
`GetAttackRange`, idzie atak. Do picia mikstury w walce służy `It_Potion_Health`.

## Wybór ruchu (`SelectCombatMove`, 0x1004ec30)

- Cel w trybie SI 8 albo 9: nic (0).
- Własny efekt stanu 0x40: osobna funkcja 0x10050a20.
- Tryb walki postaci (0x10003240): 3 magia → 0x10050550, 2 dystans → 0x10050370.
- Wręcz: według `CombatState` postaci, 1 → 0x1004ee00 (walka z bliska), 0 → 0x1004ffb0.
- 0x1004ee00, zestaw rozszerzony (w trakcie odczytu): gdy postać stoi w stanie animacji 15 i cel jest bliżej
  niż 500 cm – odskok (51), jeśli może; dalej niż 600 – inna gałąź; pomiędzy – czekanie (50). Dalej: odległość do celu, losowanie 0–99, cel gracza, akcja celu (gdy cel
  zaczyna `SprintAttack`, odpowiedzią jest też akcja 9), czas od ostatniego trafienia (`GetLastHitTimestamp`,
  próg 120), `ZS_Attack_Sprint`, `CanHit`; osobne gałęzie dla gatunków 0, 1, 2, 4, 5, 8, 41, 50, 51.

### Gałąź wręcz w rozszerzonej SI (0x1004ee00), co już wiadomo

- Gatunki 0, 1, 2, 4, 5, 8, 41, 50, 51 (człowiek, szkielet, zombie, demon, ork, minecrawler, ogr,
  ScorpionKing, Stalker) idą do 0x1004fd00: najpierw pełny zestaw z punktacją (0x100067c0, niżej). Gdy da 0,
  a cel atakuje i postać jest w zasięgu jego ruchu, zestaw obronny (0x10007030). Potem zestaw ataku (0x10006e60).
- Dla reszty najpierw liczy obraz walki: 0x10007460 i 0x10006b30 wypełniają globalną strukturę 0x10118AF0
  (pola +0x3C, +0x40, +0x43, +0x48). Na niej opierają się dalsze decyzje: czy cel atakuje, czy jest w paradzie,
  jak dawno trafił.
- Jeśli cel to gracz i robi atak w sprincie (9), odpowiedzią też jest atak w sprincie. Atak w sprincie jest też
  wtedy, gdy postać ostatnio trafiono przynajmniej 120 jednostek czasu temu.
- `PSNpc::CanHit(eSSetupEngine+0x1EC)`: próg z ustawień silnika, prawdopodobnie `MinHitDuration=6` z `ge3.ini`.
  Od niego zależy, czy wolno już uderzyć.
- Wybór ataku: kolejno sprawdza, czy postać umie wykonać akcję (0x10004f80) i czy cel jest w jej zasięgu
  (`GetAttackRange` danej akcji). Kolejność prób: szybki atak (3), zwykły (1), mocny (2). Losowania: 0–99
  z progami 50, 70 i 40, a jeden próg zmienia się z polem +0x3C struktury walki.
- Stan animacji 2 lub 3 (faza ruchu 3) z dostępną akcją 56 (`Move`): ruch zamiast ataku.
- Zapasy: wynik 52 (`Fwd`, podejdź), 53 (`Back`, cofnij się) i 50 (`Wait`).
- Unik (`Entity::CanEvade`, kierunek 2): wynik 53.

## Punktowany wybór ruchu (rozszerzona SI, `AIMode=true`)

Struktura walki 0x10118AF0 jest liczona od nowa przy każdym wyborze.

- 0x10007460 zeruje strukturę, ustawia +0x38 = 3 (ile ruchów zostaje) i +0x3C = 5. Pole +0x41 (wolna linia
  wzroku) dostaje 1.
- 0x10006b30 wypełnia pola stanu:

  | Pole | Znaczenie |
  |---|---|
  | +0x40 | cel wykonuje atak (akcja 1–14) |
  | +0x44 | cel atakuje, a postać jest w zasięgu jego ruchu (`GetAttackRange` akcji celu) |
  | +0x43 | postać sięga celu: odległość ≤ swój `GetAttackRange(Attack)` − 25 |
  | +0x42 | cel to gracz |
  | +0x46 | postać jest w polu widzenia gracza |
  | +0x41 | wolna linia wzroku (`IsFreeLOS`) |
  | +0x47 | klasa postaci = 1 (`gEClass_Mage`) |
  | +0x48 | tryb: 2 domyślnie; 1, gdy 0x100019a0 i cel nie zajmuje się postacią. Gracz: jego `Focus` albo `CurrentAttacker` to nie ona; inny cel: jego `CurrentTarget` to nie ona |

- 0x100074e0 liczy +0x3C, szansę „błędu” (losowanie 0–54):
  - punkt wyjścia 5;
  - poziom trudności: łatwy +20, normalny +10, trudny 0;
  - poziom postaci < 2: +5 i najmniej 20; > 30: −5; > 70: jeszcze −5;
  - `AttackReason` 0x12: −10; mag: −5; drużyna, której przywódcą jest gracz: −10;
  - nigdy poniżej 0.
- Punktacja ruchu (0x100057d0). Ruch niedostępny (0x10004f80) dostaje 0.
  - Atak (1–14) zaczyna od −35, gdy `!CanHit(30)` albo gdy to bieżąca akcja.
  - Tryb 2, cel atakuje, postać w zasięgu jego ruchu, a gracz ją widzi:
    - parada i obroty +65;
    - zwykły, szybki, `SimpleWhirl` i `Whirl` +65, gdy sięga;
    - inne ataki +B, gdy sięga;
    - `Fwd` +B, `Back` +45+B (B = +0x3C);
    - `JumpBack`, `Left`, `Right` 0;
    - +0x38 = 12.
  - Tryb 2, cel nie atakuje albo postać poza zasięgiem jego ruchu: zwykły, szybki i obroty +75, gdy sięga, a parada 0.
    Gdy cel stoi w paradzie (akcja 16), osobna tablica.
  - Tryb 1 (cel zajęty kimś innym):
    - zwykły +65, szybki i `SimpleWhirl` +55, mocny i inne ataki +45, `Whirl` +45;
    - obroty +40+B (−10, gdy gracz jej nie widzi), `Back` +B;
    - parada 0.
- Dostępność parady (0x10005414): gatunki 0, 1, 2, 5, 8 (człowiek, szkielet, zombie, ork, minecrawler).
  Przeciw graczowi zawsze. Przeciw innym celom, gdy cel nie jest w stanie animacji 4 i skrypt `CanParadeMoveOf` się zgodzi.
- Ataki przeciw postaci niebędącej graczem wymagają `CanHit(MinHitDuration)` (`ge3.ini`: 6).
- Zachowanie (0x10006560):
  - zostaje ruch z punktami > B i ≥ najlepszy − 35, posortowany malejąco;
  - nowy najlepszy wyrzuca ruchy poniżej nowego progu;
  - ruchy z punktami 0 < p ≤ B idą na osobną listę „słabych”.
- Losowanie (0x100063c0):
  1. lista zostaje skrócona do +0x38 ruchów;
  2. z szansą B/55 dołączają słabe ruchy, z punktami najlepszego;
  3. waga 3 dla ruchu z punktami najlepszego, 1 dla ostatniego, 2 dla pozostałych; los.
  4. Gdy nic nie wyszło, brak linii wzroku i +0x45: `Back` (gdy `CanEvade`), inaczej `Fwd`.
- `GetLevelMax` (0x10036db0): `LevelMax` szablonu, trudny +10, łatwy −10, najmniej 1. W 0x100071b0 służy
  jako „spryt” (zombie 85, ±10 za poziom trudności, 0–100): w starszym wyborze (0x10007116) los < sprytu bierze
  najlepszy ruch, inaczej dowolny.
- Kolejność ocenianych ruchów:
  - pełny zestaw: `Fwd`, obroty, `Pierce`, `Power`, `Whirl`, `Hack`, `SimpleWhirl`, `Attack`, `Quick`, `Parade`, `JumpBack`, `Left`, `Right`, `Back`;
  - obronny: `Parade`, `JumpBack`, `Left`, `Right`, `Back`.
- W silniku: `g3::rules::combatMistake` i `g3::rules::duelMove` (gałąź „cel atakuje”). Wynik dla
  normalnego poziomu trudności:
  - zwykle: parada 27%, cios 53%, mocny cios i podejście po 5%, krok w tył 10%;
  - tuż po własnym ciosie: parada 38%;
  - poza zasięgiem własnego ciosu: parada 65%.

### Wolny ruch: cel nie atakuje (punktacja 0x100057d0, tryb 2)

Gdy cel nie atakuje albo postać jest poza zasięgiem jego ruchu, punkty zależą od tego, co cel robi (jego
`gEAction`). B to szansa „błędu” (+0x3C). Ataki (0x10004f50) to akcje 1–6, 9–11 i 14; obroty (7, 8), `JumpAttack`
i `RamAttack` atakami nie są. Atak dostaje −35, gdy `!CanHit(30)` albo gdy to bieżąca akcja.

| Cel robi | Akcje celu | Punkty |
|---|---|---|
| stoi, idzie, obraca się | 7, 8, 51–57, 59, 60 | Attack, Power, Quick, Whirl, Pierce, Hack +75; inne ataki +65+B; obroty i `Back` +B |
| paruje | 16–18, 31 | Pierce, Hack +75; inne ataki +45+B; obroty +45+B; `Fwd` +B |
| lekko się zatacza, celuje, czeka | 20–23, 25, 40–42, 48–50 | Attack, Quick, SimpleWhirl, Whirl +70; inne ataki +45+B; obroty i `Back` +B |
| mocno się zatacza | 24, 26–28, 34 | Attack, Power, Pierce, Hack +75; inne ataki +45+B; obroty i `Fwd` +B |
| reszta (leży, siedzi, wstaje, jego cios nie sięga…) | | ataki +65; obroty +B (+55+B, gdy postać nie ma zwykłego ataku); `Fwd` +B |

- Liczba zostawianych ruchów (+0x38): 12.
- Bez wolnej linii wzroku: obroty, `Back`, `Left`, `Right` +55, reszta 0.
- Gdy postać nie sięga celu (+0x43) i nie ma zagrożenia: tylko `Fwd` 85 (mag w trybie 1: `Back` 85).
- W silniku: `g3::rules::freeMove` (w chwili, gdy NPC w zasięgu decyduje o ciosie przeciw bohaterowi). Wynik dla
  normalnego poziomu trudności: przeciw stojącemu bohaterowi ciosy ~85%, obroty i krok w tył po ~4%; przeciw
  parującemu obejście (obroty) ~37%, a tuż po własnym ciosie ~60%; przeciw zataczającemu się ciosy ~85%.
- Dla gatunków 0, 1, 2, 4, 5, 8, 41, 50, 51 (0x1004fd00): gdy pełny zestaw nic nie wybierze – `Wait` (50).

### Zestaw ataku (0x10006e60) i „spryt” (0x100071b0)

- Ocenia Pierce, Power, Whirl, Hack, SimpleWhirl, Attack, Quick.
- Losuje A spośród wszystkich ocenionych na plus (lista +0x00; wypełniana tylko bez `AIMode`) i B spośród
  zostawionych (+0x0C).
- `GetLevelMax` (zombie 85; łatwy −10, trudny +10; 0–100): los 0–99 mniejszy od tej liczby → B, inaczej A.
  Z `AIMode=true` lista A jest pusta, więc postać atakuje z szansą `LevelMax`%, a inaczej wynik 0.
  (Poprawka do wcześniejszego opisu: to nie „los < sprytu bierze najlepszy”.)

## Trafienie (`OnHit`, 0x1002b580) i ruch w animacjach

**Ruch zapisany w nazwie animacji.** Animacje gry nie przesuwają korzenia szkieletu (miednica rusza się o kilkanaście centymetrów). To, jak daleko silnik niesie ciało w trakcie animacji, zapisane jest w liczbie na końcu nazwy pliku (`…_P<n>_<cm>[_L|_R|_U].xmot`):

| Animacja | Ruch | Czas |
|---|---|---|
| `Hero_Stand_None_1H_P0_Attack_Hit_N_Fwd/Left/Right` | 118 / 140 / 127 cm | 0,32 s |
| `Orc_Stand_None_2H_P0_Attack_Hit_N_Fwd/Left/Right` | 140 / 150 / 100 cm | 0,48 s |
| `Hero_Stand_None_1H_P0_StumbleL/R_Hit_N_Fwd` (cios z przodu) / `_N_Back` (z tyłu) | 100 / 90 cm | 0,4 s |
| `Hero_Stand_None_1H_P0_QuickStumble_Hit_N_Fwd` | 90 cm | 0,4 s (potem `Recover` 0,56 s) |
| `Orc_Stand_None_2H_P0_StumbleL/R_Hit_N_Fwd` / `_N_Back` | 200 / 90 cm | 0,8 / 0,4 s (potem `Recover` 0,16 s) |
| `Orc_Stand_None_2H_P0_QuickStumble_Hit_N_Fwd` | 200 cm | |
| `…_Parade_None_1H/2H_P0_ParadeStumbleL/R_Hit_N_Fwd` | 90 cm | |
| `Hero_Stand_None_1H_P0..P3_LieKnockDown_Begin_N_Fwd` | 150 cm | 1,2 s |
| `Orc_Stand_None_2H_P0_LieKnockOut_Begin_N_Fwd` | 200 cm | |

W silniku: `g3::motionMoveOf` (liczba z nazwy) i `Motion::move`. Przy zachwianiu i upadku ciało jest niesione równo przez cały czas animacji wzdłuż ciosu.

**Reakcja na cios.** Każdy cios, który nie został sparowany, przerywa to, co trafiona postać robiła (`FullStop`). Postać dostaje zadanie zależne od siły ciosu:

- **Siła ciosu.** `siła = moc ruchu + poziom walki bijącego − poziom walki trafionego (−1 z tarczą)`, najmniej 1 (0x1002b3a0 − 0x1002b470).
- **Moc ruchu** (0x1002b3a0):
  - Attack, SimpleWhirl, Whirl, Pierce: 2;
  - PowerAttack i SprintAttack: 4; z 1H w każdej ręce (`FUN_100040f0(2,2)`) 2 przy `StatePosition` < 2, inaczej 3
    (Fix 1165; wcześniej odczytane jako 2–3 dla wszystkich – w pseudokodzie bez pary przypadek przechodzi do 4 HackAttack);
  - gEAction 0x1e: 2;
  - Hack: 4;
  - szybkie ciosy, obroty i reszta: 0.
- **Poziom walki** (0x1002afc0):
  - postać: poziom ≥45 → 3, ≥30 → 2, ≥15 → 1, inaczej 0;
  - bohater: talent broni w ręku (jednoręczna: `Perk_1H_3` → 2, `Perk_1H_2` → 1, brak → 0; podobnie topór, kostur, `Perk_1H1H_*`).
- **Wybór reakcji** (0x1002d0c5):
  - siła <2: `ZS_QuickStumble`;
  - 2–3: `ZS_Stumble`;
  - ≥4 w walce wręcz: `ZS_SitKnockDown`.
- **Brak życia:**
  - siła <3: `ZS_LieKnockDown`;
  - siła ≥3: `ZS_Unconscious`;
  - pchnięcie (Pierce) przy braku życia: `ZS_PiercedDead`/`ZS_PiercedKO`.
- **Cios sparowany:** obrońca dostaje `ZS_ParadeStumble` (siła 1–2) albo `ZS_HeavyParadeStumble` (≥3).
- **Efekt zderzenia przy paradzie:**
  - `eff_col_wh_01_me_me` (metal o metal);
  - `eff_col_weaponhitslevel_metal_wood_01`.
- **Trafienie kością `_Head`:** obrażenia ×2.

## `OnHit` dokładniej: zatoczenie, obrażenia, `CanHit`

Odczytane z `Script_Game.dll` (0x1002b580–0x1002d150) i `Script.dll`.

**Zatoczenie (gdy zostało życie, a cios nie był sparowany; 0x1002ce6e–0x1002d119):**
- Trafiony w trakcie własnego `SprintAttack` (9) nie zatacza się wcale, obrażenia dostaje.
- Bez dobytej broni (tryb walki 0, 0x10003240) – zawsze `ZS_Stumble`.
- Gatunek inny niż człowiek (0) i ork (5) (0x10010f20; także szkielet, goblin i wszystkie zwierzęta) – zawsze `ZS_Stumble`.
- Człowiek i ork: siła ≥4 w walce wręcz → `ZS_SitKnockDown`; 2–3 → `ZS_Stumble`; <2 → `ZS_QuickStumble`.
- **Nie ma czasu odporności.** Każdy niesparowany cios zatacza od nowa (`FullStop` + `SetTask`). Nasze `staggerCool`
  (Fix 233) to własne obejście, nie zasada gry.
- W silniku: `g3::rules::reelOf`.

**Obrażenia (kolejność jak w kodzie):**
1. Stwór (nie człowiek i nie ork) bije człowieka lub orka, a żaden z nich nie jest graczem: obrażenia /5
   (stwór przywołany, `gEPartyMemberType` Summoned 5: /2), jeszcze przed ochroną (0x1002bff3–0x1002c07e).
   W silniku: `g3::rules::creatureBlowOnPerson`.
2. Trafienie kością głowy (0x1002af20): ×2.
3. Ochrona trafionego (0x1002de50): `obrażenia − obrażenia·ochrona/100`; u gracza w `ExtendedContent` wersja
   z odejmowaniem (opisana przy `afterProtection`).
4. Według akcji bijącego (0x1002c255, tablica skoków 0x1002d154):
   - `QuickAttack/R/L` – połowa;
   - `HackAttack` – ×2;
   - `PowerAttack` i `SprintAttack` – ×2 (z bronią w każdej ręce, `gEUseType` 2 w obu, tylko w ostatniej fazie ruchu, `StatePosition` 2);
   - reszta bez zmian; najmniej 0.

   W silniku: `g3::rules::blowByMove`. Jeszcze nieużywane, bo NPC grają każdy cios jako zwykły atak.
5. `ExtendedContent`: trafiony nie-gracz, a bijący z `AttackReason` Arena (18) – połowa.

`gEAttackReason` (kolejność z `Game.dll`): 0 None, 1 LeaveZone, 2 Livestock, 3 StopThief, 4 Theft,
5 UseInteractObject, 6 ReactToWeapon, 7 Angry, 8 StopFight, 9 ReactToDamage, 10 GateGuard, 11 Intruder, 12 Enemy,
13 Murder, 14 Prey, 15 DriveAway, 16 PlayerCommand, 17 Duel, 18 Arena, 19 Revolution, 20 Kill.

**`PSNpc::CanHit(x)` (`Script.dll` 0x1000bd00):**
- prawda, gdy pole +0x34 postaci = 2 albo `AttackReason` = 18 (Arena);
- prawda, gdy wyłączone są zarówno `ExtendedContent`, jak i `AIMode`;
- inaczej: `LastHitTimestamp + x ≤ teraz`, w sekundach zegara gry (`gCClock_PS::GetTimeStampInSeconds`);
  znacznik z przyszłości jest zerowany.

`LastHitTimestamp` bohatera działa jak licznik. Każdy cios gracza (`PS_Melee_*`, 0x1007eb4f) dodaje do niego
stałą: Attack +85, SimpleWhirl +90, QuickAttack +90, WhirlAttack +75, PowerAttack +60, PierceAttack i HackAttack +40.
Gdzie indziej (0x100b1167) licznik spada o 50 (najniżej 0). Do odczytania: kto ustawia znacznik postaciom
i jak szybko płynie zegar gry względem sekund.

## Upadek i śmierć: ciągi ruchów

Sprawdzone na plikach `.xmot` orka (położenie i obrót miednicy na początku i końcu):
- **Ciąg leżenia powalonego:** `<Rodzaj>_Stand_None_<broń>_P0_LieKnockDown_Begin_N_<strona>`, potem `<Rodzaj>_LieKnockDown_None_<broń>_P0_Die_Begin`, `…_Ambient_Loop` i `…_Stand_Begin` tej samej strony. Koniec upadku, całe umieranie i pętla leżenia mają tę samą pozę.
- **Ciąg martwego:** `…_LieDead_Ambient_Loop` to inna poza (ciało obrócone). Pasuje tylko po `…_Stand_…_LieDead_Begin`.
- **Strona:** `_N_Fwd` po ciosie z przodu (na plecy), `_N_Back` po ciosie z tyłu (na twarz).
- **Bez przeskoku:** broń i strona muszą być wspólne dla całego ciągu.
- **Stwory bez upadku:** większość zwierząt ma tylko `…_LieDead_…_Ambient_Loop`, bo w grze pada je fizyka (`ZS_RagDollDead`). U nas przejście do tej pozy trwa 0,6 s.

## Trafienie ostrzem i kształty kości (historyczne, stara walka)

Poniższy opis dotyczy starej walki usuniętej w Fix 400. Obecne trafienia opisuje sekcja Fix 426.

- Cios bohatera trafia tylko przy dotknięciu ciała ostrzem (od 30% do 92% ruchu ciosu; wcześniej od 10%, co z bliska dawało trafienie zaraz po zamachu). Bez dotknięcia jest chybieniem. Ostrze nie zatrzymuje się w ciele.
- Ciało to kształty kości albo, zapasowo, cała bryła: pionowa kapsuła od najniższej do najwyższej kości (promień 0,8 promienia postaci). To przybliżenie, bo w grze kształty liczy PhysX.
- Wypad ciosu sięga dalej, gdy cel jest poza zasięgiem ostrza (cel stoi dalej niż promień ciała + 70 cm); najwyżej 2,2× zwykłego wypadu.
- Kształty kości (`World::boneShapes`) są budowane w pozie spoczynkowej z siatki postaci:
  - wierzchołek należy do kości o największej wadze;
  - kapsuła kości biegnie od jej węzła do środka jej dzieci;
  - promień obejmuje 80% wierzchołków tej kości (od 3 do 60 cm);
  - kości z mniej niż 6 wierzchołkami i sloty nie mają kształtu.
- Cios z tyłu: kierunek ciosu zgodny z kierunkiem patrzenia (iloczyn > 0,3) → `StumbleL/R_Hit_N_Back`.
- Siła ≥4: `…_Stand_…_SitKnockDown…` (upadek do siadu), potem `…_SitKnockDown_…_Stand_…` (wstawanie).

## Odtwarzanie ciosu (`Game.dll`)

- Gra nie zmienia prędkości ani długości animacji ciosów. Każda faza gra z prędkością 1,0 przez całą długość
  pliku `.xmot` (`eCWrapper_emfx2Actor::GetMaxTime`). Cios składa się z faz `_Raise_` → `_Hit_` → `_Recover_`
  (np. `…_QuickAttackR_Hit_N_Fwd` i `…_QuickAttackR_Recover_N_Fwd`, `…_PowerAttack_Raise/Loop/Hit/Recover_…`).
- `SetPlaySpeed` w `Game.dll`:
  - 0x100da02b i 0x100da214: ruch typu 0x38 (obrót o kąt), prędkość = `GetMaxTime` / (kąt / 90°);
  - 0x1016df99, w `gCScriptProcessingUnit::sAICombatMoveItlLoop` (0x1016dd00), dla ruchu w stanie 0x39 z
    `_Raise_`, tylko gdy encja ma właściwość 0x2d o wartości 12 (nazwa nieodczytana). Wtedy gra wstawia
    `Attack` w nazwę po piątym `_`, a nową animację rozciąga na czas, który został z zamachu:
    `(GetMaxTime − GetPlayTime) / GetPlaySpeed`.
  - W tej samej pętli faza `_Begin_` przechodzi dalej po połowie swojej długości (`PlayTime ≥ 0,5·MaxTime`),
    a piąte słowo nazwy porównywane jest z tablicą nazw ruchów walki (0x103f75c4…0x103f7804, 144 wpisy).
- `Entity::SetTimeScale` w `Script_Game.dll` dotyczy tylko magii (zamrożenie, bańka czasu, duch bohatera), nie
  walki.

## Reakcja na broń: `AssessWarn` i `ZS_ReactToWeapon` (`Script_Game.dll`)

- `AssessWarn` (0x100318c0): reaguje człekokształtny (`IsHumanoid`), gdy cel jest w odległości ≤ 1000 cm (stała
  0x10107588). Zadanie `ZS_ReactToWeapon` (albo `ZS_ObserveSuspect`).
- `ZS_ReactToWeapon` (0x10021200): wstaje (`_AI_StandUp`), dobywa broni (`_AI_SelectWeapon`), mówi `WeaponDown`
  (`LookingForTroubleAgain`, gdy już walczył z graczem – `LastFightAgainstPlayer`; `StopMagic` przy czarze).
  Stan `ZS_ReactToWeapon_WaitForSecondWarn`.
- `…_WaitForSecondWarn` (0x10021830): po 4 s stanu (`GetStateTime`, stała 0x10107698) – broń schowana
  (`HasDangerousWeapon` = 0): `WiseMove`, koniec; inaczej `ISaidWeaponDown`, `SendPerceptionWarn` (ostrzega innych),
  stan `…_WaitForAttack`.
- `…_WaitForAttack` (0x100219f0): po kolejnych 4 s – schowana: `WiseMove`; inaczej `AssessTarget` z powodem
  6 ReactToWeapon (atak).
- `OnReactToWeapon` (0x100216e0): odległość < 1000 cm – `YesGetLost`, dalej – `WiseMove`; koniec.

Port (Fix 377, `World::reactToWeapon`): ludzie w pokoju (nie wrogowie, nie drużyna, nie bitwa o miasto). Nasze
uproszczenia: na raz mówi jeden głos (co najmniej 1,5 s przerwy), NPC nie dobywa broni przy ostrzeżeniu, orkowie
miast nie reagują, zmysły i ściany nie są czytane (w 10 m widzi).

**Fix 670–671.** Gałąź broni w `AssessActivePerception` (0x1002f780): tylko wobec gracza; odpada drużyna gracza,
typ NPC 3, odległość > 700 cm (DAT_101074c4), postawa 1 (przyjazna) i trzy flagi stanu postaci (0x100114c0,
0x10010e20, 0x100111a0). `HasDangerousWeapon` (0x10010630) gracza czyta tryb walki (0x10003240) z przedmiotów w
**slotach rąk** (`GetItemFromSlot`, 0x10002dd0): 1 wręcz (kostur, UseType 8, się nie liczy), 2 dystansowa, 3 czar
(oprócz czarów bóstwa 3 i kilku nazwanych, np. `Spl_Light`, `Spl_Cure`). Schowana broń wisi w innym slocie, więc ręce
są puste. Port podawał skryptowi slot prawej ręki zawsze (wyposażona broń, a po pierwszym ciosie broń z
`weapons[kHero]`), stąd ciągłe `WeaponDown` przy schowanej broni. Teraz sloty 1 i 2 są puste, gdy broń nie jest
dobyta (`host.heroWeaponDrawn`).

**Fix 1828–1830 (Reddock, log 2.01).** Ostrzeżenie → `ISaidWeaponDown` → atak z powodem 6 oraz dołączanie innych przez
`AssessFightSound` (0x1002a510) z powodem 8 to zachowanie gry. Błąd był w porcie: cel stojący wyżej wypadał i wracał, a każdy powrót
ustawiał powód 12 (zgadywany), czyli prawo do dobicia (`HasAttackReasonToKill` 0x100103b0: 12, 13, 19, 20; 10 i 11 według strefy) i
`IsUpset` przez 1,2 zamiast 0,24. Teraz w trwającej walce (`LastFightAgainstPlayer` 4) powód zostaje, a wysokość nie odbiera celu
(`OnAttack` 0x100147c0: koniec tylko przy braku celu, `AIMode` 8 i 9). **Nasze (życzenie użytkownika):** `CancelAttack` z powodem 6 lub 8
ustawia `LastFightAgainstPlayer` 0 zamiast 3, więc po powrocie bohatera jest najwyżej nowe ostrzeżenie. Strzała powala na śmierć
niezależnie od powodu (`IsDeadlyDamage`), tak samo w grze.

Wybór portu (nie z DLL): `ZS_ObserveSuspect` i `ZS_ReactToZone` są wykonywane tylko, gdy bohater stoi w prywatnym
domu (strefa wewnętrzna Type 1 z właścicielem), a `ZS_ObserveSuspect` tylko przez ludzi w tym samym domu. Wyjście
bohatera z domu kończy obserwowanie (`ContinueRoutine`).

**Fix 875–876.** `ZS_ReactToWeapon` działa wszędzie w promieniu 700 cm, jak w grze (wcześniej także tylko w domu;
log z 12.12: `Topork ZS_ReactToWeapon: not carried out (the hero is not in a private house)`). Fix 671 miał też błąd:
po przejściu sprawdzenia domu gałąź `else if`, która wykonuje reakcję (`npcZoneReact`), nie była osiągana, więc
`ZS_ObserveSuspect`, `ZS_ReactToZone` i `ZS_ReactToWeapon` z percepcji nie robiły nic nawet w domu. Teraz jest jeden
łańcuch stanów. Ślad: `scriptdll: <postać> ZS_ReactToWeapon: reacts to the hero` i w linii `perception:
AssessActivePerception for N people …; hero weapon drawn/away`.

## Okrzyki ataku: `StartSayAttackReason` / `StartSayAttackEnd`

`StartSayAttackReason` (0x100512d0), według `gEAttackReason`: 9 ReactToDamage `YouDareHitMe`, 13 Murder `Murder`,
4 Theft `DirtyThief`, 5 UseInteractObject `HandsOff`, 11 Intruder `Intruder`, 10 GateGuard `YouAskedForIt`,
1 LeaveZone `WhatDidYouDoInThere`, 2 Livestock `StopThis`, 8 StopFight `WillYouStopFighting`, wróg `DieEnemy_00..02`,
potwory `DieMonster_00..02` / `DieBigMonster`, arena `ArenaAttack`.

`StartSayAttackEnd` (0x10050cf0), po pokonaniu: 4 `ThiefDown`, 5 `NeverTouchOurStuffAgain`, 1/10/11
`AndNowGetOutOfHere` / `NeverEnterAreaAgain`, 2 `YouLearnedALesson`, 9 `NeverHitMeAgain`, 6
`YouBetterShouldHaveListened`, 8 `ThereIsNoFightingHere`; potwory `MonsterKilled_00..02`, `BigMonsterKilled`,
wróg `Victory_00..02`.

Port (Fix 375, 378): cios bohatera w spokojną postać – powód 9, `YouDareHitMe`, postać walczy; po powaleniu
bohatera najbliższy z walczących mówi zdanie końca według powodu (9, 6, 2). `ThereIsAFight` (stan `ZS_WatchFight`)
mówi przypadkowy widz w 15 m co najmniej co 8 s – odstęp nasz.

## Teleport: `MagicTeleport` (`Script_Game.dll` 0x100573d0)

Funkcja trafienia czaru (`FuncOnTargetHit` = `MagicTeleport` w 31 szablonach). Nazwa czaru (`PSInteraction::GetSpell`
→ `Entity::GetName`) bez pierwszych 4 znaków (`bCString::Delete(0,4)`, przedrostek `Spl_`) to nazwa encji celu:
`Entity::Teleport(nazwa)` dla gracza i drużyny (z wyjątkiem członków czekających: `WaitPlayerParty`,
`DismissPlayerParty`). Port (Fix 380, 388): czar przedmiotu z jego szablonu (`gCInteraction_PS.Spell`, `eCTemplateEntityProxy`, GUID
szablonu czaru), nazwa szablonu czaru od „Teleport” to encja celu; gdy szablonu nie ma – nazwa przedmiotu. Cel
szukany w plikach świata (`World::entityPos`, także `.lrentdat`); zwój znika, runa zostaje; bez many, ruchu
rzucania i efektu. Log: `teleport: <przedmiot> (spell <szablon>) -> <cel>`.

Fix 965 (z dekompilacji 0x100573d0): `PSInteraction::GetSpell` → `Entity::GetName` → `bCString::Delete(0, 4)` → nazwa encji;
`HoldStacks(FindStackIndex(2), -1)`, `AniState` z 0x10118ab4, drużyna jak wyżej, `Smn_Mist` gaśnie (`Decay`, status 0x40
zdjęty z postaci), `Smn_Timebubble` – `SetTimeScale(1)`, `Smn_Light` przenoszony razem z graczem i jego efekt
`eff_magic_light_source_01` uruchamiany od nowa, potem `Entity::Teleport` gracza. Kamień, runa i zwój teleportu z czarem
idą w porcie zwykłym rzucaniem (`heroCastStart`: ruch, efekty faz czaru z `gCMagic_PS`, mana), a w fazie Cast
`FuncOnTargetHit` `MagicTeleport` przenosi bohatera (`Viewer::teleportToSpellPlace`, nazwa czaru bez `Spl_` jak w DLL).
Przyczyna złego celu: szablon czaru szukany po GUID brał pierwszy plik, w którego pierwszych 400 bajtach stał ten GUID,
a nagłówek szablonu pochodnego ma też GUID szablonu bazowego (stan przeszukiwania był wspólny dla różnych podpowiedzi
nazwy). Teraz `World::templateFileOf`: wszystkie nagłówki raz, właściciel GUID-u to plik, gdzie stoi na miejscu własnego
GUID-u (miejsce wyliczone z GUID-ów występujących w jednym pliku), inaczej plik z najmniejszą liczbą GUID-ów. Log
`templates by GUID: …` i `template GUID … in N files: … -> …`. **[zgad]** reguła wyboru (pól nagłówka nie czytamy po
nazwie). Brak w porcie: `Smn_Light` / `Smn_Mist` / `Smn_Timebubble` przy teleporcie.

Fix 1188 (dokładniej z 0x100573d0): po `HoldStacks(FindStackIndex(2), -1)` idzie `FUN_10002e50(DAT_10118ab4, -1)` (dla
gracza zapisuje 0x10118ab4 bez zmian i 0x10118ab8 = −1) i `PropertyAniState = 2` (Stand), dopiero potem drużyna i
`Entity::Teleport`. Port: `World::heroCastEndTeleported` – reszta ruchu rzucania przerwana, prawa ręka pusta, bez
`PS_Magic_Reload` / `PS_Magic_Loop` (AutoReload). Licznik `heroRuneHideLeft` (`HoldRight_End`) odlicza w `magicUpdate`.

### Rozmowa z leżącym: `AssessTalk` (`Script_Game.dll` 0x10030d50) – Fix 1189

Gracz i postać: `PSNpc::IsFrozen` postaci → brak rozmowy. Gdy pole `iStack_53c` (nieodczytane) jest 0 i `HasInfo` – od razu
`ZS_Talk` obu. Dalej: skok (`IsJumping`) → nic; zadanie postaci `ZS_FetchWeapon` albo zawierające `ZS_Unconscious` → brak
rozmowy (wynik 0). Potem postawa (`FUN_1000e3b0` ≠ 4), strefa (`FUN_10052640` – `StartSayZoneRefuse`), `AIMode` postaci
różny od 3, 4, 5, nie przemieniona, `AIMode` gracza ≠ 10, gracz nie spada, nie płynie, nie nurkuje, `HasInfo` → `ZS_Talk`
(drużyna z wolną linią wzroku też). Port (Fix 1189): przycisk rozmowy nic nie robi przy postaci `knocked` albo z zadaniem
`ZS_Unconscious` / `ZS_FetchWeapon`.

### Szybki zapis (`Game.dll`) – Fix 1190

`gCGUIManager::HandleMessage` (0x1007d9e0): komunikat 0x8001 – gdy `gCSession::IsSaveAllowed` (0x101743a0), zapis pod nazwą
`QuickSave`, komunikat `HUD_QuickSave` (rodzaj 4), błąd `HUD_File_SaveFailed`; 0x8002 – gdy nie trwa rozmowa
(`gCInfoManager_PS` +0x14 ≠ 1) i nie jest otwarta żadna strona, wczytanie `QuickSave` (błąd `HUD_File_LoadFailed`).
`IsSaveAllowed`: rozmowa nie trwa, pole sesji +0x28 = 0, gracz nie martwy (`gCEntity::IsDead`), flaga +0xa4 właściwości
0x3c gracza ≠ 1. Lista plików strony zapisów (`gCHUDFileManager`, pole strony +0xd8): w trybie zapisu (+0xd8 = 1) `QuickSave` pominięty, przy wczytywaniu nazwany
`HUD_QuickSave_Game`. Port: 5 miejsc po kolei (nasze), lista wczytywania z nimi, lista zapisu bez nich.

## Ciosy z tyłu: `Perk_KnockOut` i `Perk_Assassin` (AssessHit 0x1002b580, Fix 1464)

Ścieżka ciosu w ręku (nie pocisk): gdy uderzony ma `AIMode` 0 (rutyna) i uderzający nie jest w jego polu widzenia
(`Entity::IsInFOV`: kierunek do drugiego w półprzestrzeni przed nim, kąt 90° – `DAT_10488874`):

- akcja 2 `PowerAttack` (akcję 9 `SprintAttack` skrypt zamienia wcześniej na 2), `gEDamageType` broni 1 (Impact)
  i `PSInventory::IsSkillActive(Perk_KnockOut)` → `FullStop`, `ZS_LieKnockDown`, bez obrażeń;
- akcja 11 `PierceAttack` i `Perk_Assassin` → `FUN_100358c0(ofiara, 0)` (życie 0), `FullStop`; potem
  `CanBeKilled` (0x1002da00: nie `Immortal`; gracz i `gENPCType` 3 na łatwym/średnim poziomie poniżej 3. poziomu bohatera
  – nie) i `IsHumanoid` (0x10010f20: `gESpecies` 0 lub 5) → `ZS_PiercedDead`, wynik 0x26; `CanBeKilled` bez
  człekokształtnego → droga śmierci 0x1002cd38; bez `CanBeKilled` – tylko `FullStop`.

Port: `CombatSystem::resolve` (`aiMode` z `World::npcAiMode`, perki bohatera z `heroHasPerk`). Ruch `LiePiercedDead`
(`ZS_PiercedDead`) nie jest wczytywany – ofiara pada ruchem śmierci. Gdy `CanBeKilled` jest fałszywe, port daje zwykły cios
(w grze życie zostaje ustawione na 0 bez śmierci – nie odtwarzamy).

## Kradzież u śpiących: `Perk_MasterThief` (`PS_Normal_Loop` 0x100815f0, Fix 1470)

Klawisz użycia (0x3f) na postaci w skupieniu, gałąź według jej `AIMode`:
- 8 / 9 (nieprzytomna, martwa) – zwykłe przeszukanie;
- **7 (śpi)** – gdy gracz ma `AniState` 4 albo 3 (`FUN_10001f10`: skradanie; port: skradanie z bronią białą lub
  zasłona to 4, inne skradanie 3), perk `Perk_MasterThief` i cel jest człekokształtny (`IsHumanoid` 0x10010f20, gatunek
  0/5): `CleanUpPlunderInv` (0x1001c380: łup z `TreasureSet`, nic u przywołanych), a gdy jest w nim stos kategorii
  innej niż 0 i 9 i nie towar handlarza – okno łupu jak przy ciele (stan `PS_GonnaLoot`); pusty – `FUN_1006f560`.
- `AIMode` 7 ustawia `ZS_Sleep` (0x1009ea00) przy łóżku / miejscu do spania (potem `ZS_Sleep_Bed` / `_Ground`,
  `ZS_Sleep_Loop`), a także czary snu i hipnozy (`ZS_MagicSleep`, `ZS_MagicHypnosis`).

Port: `World::npcAsleep` (stan rutyny `ZS_Sleep_Bed/_Ground` na miejscu albo czar snu) daje `AIMode` 7 także skryptom
(np. `StartSayRefuseTalk` → `SleepRefuse`, `AssessHit` – cios z tyłu ogłusza/zabija tylko w `AIMode` 0). Okradziony
śpiący zachowuje broń w ręce (nie jest częścią łupu). Dalej jak przy przeszukaniu ciała (`PS_GonnaLoot`).

## Śmierć czy nieprzytomność: `IsDeadlyDamage` (`Script_Game.dll` 0x1002db80)

`AssessHit` (0x1002b580), gdy cios zabiera resztę życia (życie ≤ obrażenia): `IsDeadlyDamage(trafiony, zadający)`
prawda → `ZS_RagDollDead` (śmierć na dobre); fałsz → `ZS_PiercedKO` (pchnięcie `gEAction` 11 człekokształtnego),
`ZS_Unconscious` (siła ciosu ≥3) albo `ZS_LieKnockDown`, a postać potem wstaje.

- **`CanBeKilled`** (0x1002da00): fałsz, gdy `gCNPC_PS.Immortal`; fałsz także dla gracza i postaci `gENPCType` 3
  (Friend) na poziomie trudności Easy/Medium, gdy poziom gracza < 3 i nie jest przemieniony (ochrona początkującego).
  Przy `CanBeKilled` fałsz `AssessHit` (0x1002cb89) tnie obrażenia ciosu do 30, a cios większy niż reszta życia nie
  zabiera nic.
- **`GetCurrentDifficulty`** (`Script.dll` 0x10015270): napis trudności z ustawień silnika: „Easy” 0, „Hard” 2,
  każdy inny 1 (Medium).
- **`gENPCType`** (`Game.dll`): 0 Personal, 1 Enclave, 2 Political, 3 Friend. `IsBoss` (0x10010bd0): ma enklawę
  i typ 2. `IsHumanoid` (0x10010f20): gatunek 0 (człowiek) albo 5 (ork).
- **`IsDeadlyDamage`**: fałsz, gdy brak zadającego albo `CanBeKilled` fałsz. Prawda: boss, imię `Xardas`, czar
  (`PSInteraction::GetSpell` zadającego, 0x1002aeb0). Pocisk bez czaru (0x1002af70: zadający ma własność pocisku
  i nie ma czaru; 0x1002af20 – pocisk z czarem): prawda, chyba że `DamageType` Impact (1) i trafiony człekokształtny.
  Inny zadający (broń w ręku): właściciel (`GetOwner`); prawda, gdy go brak albo jego akcja to `FinishingAttack` (15).
  Gdy trafiony i właściciel są człekokształtni – prawda tylko przy `GetAttitude(trafiony→właściciel)` 4 Hostile albo
  6 Panic, albo `GetAttitude(właściciel→trafiony)` 4. Gdy któryś nie jest człekokształtny – prawda.
  Czyli: człowiek lub ork pobity przez człowieka lub orka, z którym nie jest wrogi, traci przytomność; wróg ginie;
  zwierzę ginie i zabija.
  (Do Fix 506 opis brał 0x1002af70 za broń w ręku – błędnie: sprawdza pocisk, offset 0x70 encji.)
- `gEDamageType` (`Game.dll`): 0 None, 1 Impact, 2 Blade, 3 Missile, 4 Fire, 5 Ice, 6 Lightning, 7 Physics.
- **`ZS_Unconscious` / `ZS_LieKnockDown`** (0x10026cd0, 0x10026a30): `Defeat`, ruch walki 0x21 LieKnockOut / 0x20
  LieKnockDown, potem `ZS_Unconscious_Loop` (0x10026f70): co pełną sekundę +10 życia (do maksimum) i +10
  wytrzymałości (+15 życia przy `LastPlayerAR` 0x12). Czas leżenia (FUN_10007790): gracz i jego drużyna 5 s,
  `LastPlayerAR` 0x12 (Arena) 20 s, reszta 30 s. Gracz wstaje przez `ContinueRoutine`, NPC przez
  `ZS_Unconscious_End` (nie, gdy gracz przeszukuje jego ciało – strona GUI 7).

`HasAttackReasonToKill` (0x100103b0) – czy postać dobija leżącego: tylko swój obecny cel, `AttackReason` 12 Enemy,
13 Murder, 19 Revolution, 20 Kill zawsze; 10 GateGuard i 11 Intruder – gdy cel to gracz i nastawienie strefy do
gracza (`GetZoneAttitudeToPlayer`) ≠ 1; reszta (m.in. 9 ReactToDamage, 6 ReactToWeapon) – nie dobija.

**Port (Fix 506–508):**

- `CombatSystem::hit` przy ostatnim życiu woła `deadlyDamage` (jak `IsDeadlyDamage` dla broni w ręku – port nie ma
  w walce czarów ani pocisków) i `knockOut` (stan nieprzytomności z leczeniem `ZS_Unconscious_Loop`).
- `CanBeKilled`: `Immortal` i `Type` czytane z szablonu postaci; poziom trudności z `settings.ini` (`difficulty=`,
  0/1/2, domyślnie 1 jak w `GetCurrentDifficulty`) i z menu Inne.
- **Nasze przybliżenia:** port nie ma `GetAttitude`. Nastawienie NPC do gracza: 4, gdy postać jest wrogiem portu
  (`hostile`, najeźdźca), inaczej 2; między NPC: 4 dla stron w wojnie (drużyny), inaczej 2; członek drużyny gracza
  ma nastawienie 0 (jak przywódca – gracz). Enklawa bossa = miasto postaci. Nieprzytomny w porcie ma 1 życia (w porcie
  0 znaczy martwy). Wybór między `ZS_Unconscious` a `ZS_LieKnockDown` i `ZS_PiercedKO` używa tego samego powalenia
  i tych samych ruchów. Czas Areny (20 s, +15 życia na sekundę) od Fix 683, według `AttackReason` 18 z `SendToArena` (nie `LastPlayerAR`).
  Od Fix 682 zwykły cios omija leżącego nieprzytomnego (zabija go tylko `FinishingAttack`). Ochrona przed orkami z Fix 450 (towarzysze,
  pokojowi ludzie) zostaje jako nasza: ostatni cios orka ich tylko ogłusza.
- Usunięte nasze dodatki: próg 25% życia (bohater ↔ ludzie), ochrona bohatera przed orkami (zastąpiona
  `CanBeKilled`) i wstawanie bohatera po śmierci (dawniej po 6 s z połową życia). Po śmierci gra pokazuje „Nie żyjesz”,
  muzykę śmierci i po 6 s wybór zapisu do wczytania (czas i sposób – nasze).
- Skryptowe `Kill`, `_AI_Die`, `OnCheatKill`, `ZS_Dead`, `ZS_RagDollDead`, `ZS_PiercedDead` idą ścieżką śmierci
  (`World::killNpc`, `World::killHero`) – na dobre. `knocked` i `_AI_LieKnockDown`, `ZS_SitKnockDown`,
  `ZS_PiercedKO`, `ZS_LieKnockDown`, `ZS_Unconscious` – powalenie na czas, potem wstanie.
- Port (Fix 898): `_AI_FinishingAttack` i akcja 15 dobija wyłącznie nieprzytomny własny cel NPC przy powodach
  12/13/19/20. Zwykłe siedzenie nie jest celem dobijania. Warunki strefowe dla powodów 10/11 pozostają nieodczytane.
- Port (Fix 899): trzysekundowe przytrzymanie wejścia do dobijania wysyła akcję 15 tylko dla aktywnego focusu na leżącym,
  nieprzytomnym NPC w zasięgu `FinishingAttack`. Nadal nieprzeniesione są pełne `Defeat` (odzyskiwanie broni),
  `OnNPCKilled` i `DefeatedByPlayer`.
- Port (Fix 900): osobny przycisk `finish` z ikoną czaszki pojawia się tylko przy takim focusie; jego przytrzymanie
  przez 1 s uruchamia akcję 15. Zwykły przycisk ataku nie uruchamia już dobijania.
- Port (Fix 901): gdy percepcja skryptowa skrzyni nie zwróci świadka, port sprawdza właściciela wykrytej strefy AI
  przy skrzyni; właściciel NPC w promieniu 10 m dostaje awaryjnie atak z powodem 5 i okrzyk.

### `IsDeadlyDamage` z DLL (Fix 561)

Przy każdym ciosie `CombatSystem::hit` woła `deadlyScript`: `IsDeadlyDamage(trafiony, broń zadającego)` w interpreterze
(self = trafiony, other = broń w ręku z `DamageType` i `UseType` broni, właściciel = zadający). Odpowiedź skryptu jest
używana, gdy skrypt doszedł do końca i nie wołał brakującej funkcji silnika; inaczej zostaje nasza `deadlyDamage`.
Postawy liczy już `GetAttitude` gry (0x1000e3b0) z danych portu (stronnictwo, gatunek, miasto, drużyna, przestępstwa),
nie nasze przybliżenie. Log przy ciosie w ostatnie życie, raz dla pary i wyniku:
`scriptdll: IsDeadlyDamage A -> B (damage type …, use …) = 0/1 (Script_Game.dll, used; ours 0/1: …) [DIFFERENT]`.
W walce `fight: AssessHit: … IsDeadlyDamage false (Script_Game.dll IsDeadlyDamage false, ours …)`.

## Ochrona, statusy i obrażenia (Fix 652–657)

**Ochrona bohatera – `GetProtection` (0x1002de50).** Rodzaj z `gEDamageType` broni zadającego (typ − 1):
1 Impact → `GetProtectionImpact` (0x10034690), 2 Blade → `…Blade` (0x10034560), 3 Missile → `…Missile` (0x100347c0),
4 Fire → `…Fire` (0x100348c0), 5 Ice → `…Ice` (0x10034a10), 6 Lightning → `…Lightning` (0x10034b60), inne (0 None) → Impact.
`GetProtection<rodzaj>` bohatera: `PSPlayerMemory::GetProtection<rodzaj>` (Script.dll 0x10011290: `gCPlayerMemory_PS::GetValue("PROT_<rodzaj>")` –
wartość atrybutu: własna i dodatki noszonych rzeczy) × 0,4 (double 0x1020be78; alternatywny balans: /5), najwyżej 80;
ogień +10 z `Perk_ResistHeat`, lód +10 z `Perk_ResistCold` (po limicie 80). NPC: `LevelMax` (z poprawką trudności,
0x10036db0) × 1,5 (0x1020be68), najwyżej 80. Potem `GetProtection` (bohater, pancerz ze slotu 0x11):

| Balans | Szata + `Perk_LightArmor` | Nie szata (także bez pancerza) + `Perk_HeavyArmor` | Limit |
|---|---|---|---|
| zwykły | ×2 | + 1/4 | 90 |
| alternatywny (bajt 0x1ea) | + PROT pancerza / 5 | + PROT pancerza / 20 (tylko z pancerzem) | brak |

**Karta postaci – `GetProtectionForHUD` (0x1002ea60):** wartość `PROT_<rodzaj>` pamięci gracza bez × 0,4 i bez
limitu; zwykły balans: szata + LightArmor ×2, inaczej HeavyArmor + 1/4; alternatywny: + PROT pancerza (szata) albo
+ 1/4 PROT pancerza (HeavyArmor). Liczba, bez procentów.

**Obrażenia po ochronie – `AssessHit` (0x1002b580, 0x1002c21f):** cios − ochrona × cios / 100. Wyjątek w alternatywnym
balansie: trafiony to bohater (nie przemieniony), broń nie łuk/kusza (`FUN_1002af70`) ani czar – ochrona odejmowana jako
liczba; gdy zostaje < 1, a cios > 39 albo ruch to HackAttack (14), PowerAttack (2), SprintAttack (9): (`GetRandomNumber(2)`
+ 1) % ciosu. Dalej w alternatywnym balansie: `AttackReason` Arena (18) trafionego nie-bohatera → połowa (port nie zna
walk areny); pociski na trudnym poziomie – mnożnik nieodczytany (port nie ma pocisków w walce).
`OnDamage` (0x100ab220) tylko woła `AssessHit`. Łuk to `gEUseType` 5, kusza 6 (szablony gry), ich obrażenia Missile.

**Statusy po ciosie, który zabrał życie i zostawił je (`AssessHit` 0x1002c75c–0x1002c8f0):**

| Funkcja | Adres | Warunek | Skutek |
|---|---|---|---|
| `CanBurn` | 0x1002d530 | nie gatunki 3, 4, 7, 0x30, 0x31, 0x34; bohater bez `Perk_ResistHeat`; wręcz: broń z jakością 0x8 i życie − cios < 100; pocisk: typ Fire albo jakość 0x8 z mnożnikiem ≥ stałej 0x10107468, albo tor 3 | status 1, `eff_magic_firespell_target_01` |
| `CanBePoisoned` | 0x1002d180 | nie nieumarły (0x10010aa0); bohater bez `Perk_ImmuneToPoison`; NPC tylko bronią bohatera; jakość 0x4 i (łuk/kusza, obrażenia nie Blade, albo ruch PierceAttack 11 / HackAttack 14) | status 4 |
| `CanBeDiseased` | 0x1002d370 | jak wyżej, `Perk_ImmuneToDisease`, jakość 0x2 | status 8 |
| `CanFreeze` | 0x1002d7b0 | te same gatunki wyłączone, `Perk_ResistCold`, jakość 0x10 i życie − cios < 50; pocisk typu Ice | `ZS_Freeze` na max(5, cios/20) × 12 |

PierceAttack w człowieka/orka (0x10010f20) → `ZS_PierceStumble`. Statusy w procesie NPC: ogień gaśnie po 121 s zegara
gry albo w wodzie (0x100b0890), trucizna po `max(10, 60 − (LevelMax+Level)/2) × 12` s (bohater 30 × 12; 0x100b0930);
regeneracja życia −5 przy truciźnie i przy ogniu (0x100b0360). Sekundy to `gCClock_PS::GetTimeStampInSeconds` (zegar gry).

**Kolejność w `AssessHit`:** życie ofiary (`GetHitPoints` 0x10035560) czytane przed ustawieniem ciosu; `CanBurn` dla
każdego ciosu (też zabójczego); dalej tylko gdy ofiara przeżyła: siła reakcji < 1 → koniec; trucizna; PierceAttack
w humanoida → `ZS_PierceStumble`; choroba; `CanFreeze` → `ZS_Freeze` **zamiast** zachwiania (`ZS_QuickStumble`/`ZS_Stumble`/
`ZS_SitKnockDown`).

**Gatunki:** `IsBig` (0x10057de0) = 7, 21, 52 (nie zamarzają); `IsLarge` (0x10057ec0) = 8, 12–16, 20; `IsHumanoid`
(0x10010f20) = 0, 5; `IsAmbientCreature` (0x10010140) = 24–28, 30–32, 35–37, 42–47.

**`ZS_Freeze` (0x10058fd0):** `AIMode` 7, efekt `eff_magic_icespell_target_01` (humanoid albo stworzenie otoczenia),
`_03` (duży), inaczej `_02`; `EnableFrozen`, `SetTimeScale(0)`. **`ZS_Freeze_Loop` (0x10059160):** gdy minie
`TaskPosition` s od `TimeStampFrozen` – efekt zatrzymany, `eff_magic_icespell_burst_0N` (ten sam wybór),
`SetTimeScale(1.0)`, stan `ZS_Smalltalk_Partner_Loop`.

**Płonięcie (status 1):** `EnableStatusEffects(1)` + `StartRuntimeEffect eff_magic_firespell_target_01`; koniec
(0x100b0890) po 0x79 = 121 s zegara gry albo gdy `WaterY − FloorY` > `DAT_101073e0` (double, port czyta go z DLL przy
starcie) – `EnableStatusEffects(1,false)`, `StopRuntimeEffect`.

**Choroba (status 8):** `CanBeDiseased` – bohater bez `Perk_ImmuneToDisease`; NPC tylko od rzeczy bohatera; nie
nieumarły; jakość 0x2 broni albo nieodczytana właściwość zadającego (pole Entity +0x94). Skutki: regeneracja 0x100b0520
1 zamiast 10, prędkość ruchu w walce × `DAT_101075e0`; leczy `EnableDiseased(false)`. Żaden szablon broni nie ma jakości
0x2 (wartości `Quality` w grze: 0x40, 0x8, 0x4, 0x10). Druga droga to czar jako zadający (`MagicDisease` 0x10057160 –
`GetSpell` niepuste). Bohater (Fix 1467): `Perk_ImmuneToDisease` → nigdy; chory bez końca czasu (OnTick go nie kończy) do
`EnableDiseased(false)` (`MagicCureDisease`); wytrzymałość +1 na sekundę zamiast +10 (0x100b0520); spowolnienie ruchów
walki (`FUN_100042a0` × 0,75) dotyczy tylko NPC.

**Jakość przedmiotu:** `PSItem::GetQuality` – właściwość `gCItem_PS.Quality` (long) przedmiotu, przy stworzeniu z szablonu;
w porcie: szablon | to, co nałożono (trucizna, błogosławieństwo, ostrzenie).

**Zegar:** `gCClock_PS::SetFactor` jest w Game.dll wywoływane raz, z wartością 12,0 (odczytane z Game.dll gry, Fix 662):
12 s zegara gry na sekundę, więc ogień ≈ 10 s, zamrożenie max(5, cios/20) s, trucizna max(10, 60 − (LevelMax+Level)/2) s.

Port: ochrona bohatera i karta (Fix 652), rodzaj ochrony i alternatywny balans (Fix 653), trucizna wg `CanBePoisoned`
(Fix 654), jakość z szablonu (Fix 655), płonięcie i zamrożenie od broni bohatera wręcz (Fix 656), czasy statusów przez
zegar ×12 (Fix 657). Ślad w logu: `hero protection (PROT total -> GetProtection 0x1002de50, …): blade N -> M% (HUD K), …`,
przy ciosie `…, protection blade N% (damage type 2)`, przy truciźnie `fight: X poisoned … (CanBePoisoned: …)` albo
`fight: X not poisoned: …`, `fight: X (species S, life left L) set burning …` / `not set burning (…)`, `… frozen (CanFreeze …)`
/ `not frozen …`, `fight: X no longer burning: …`, `fight: X thawed …`, przy starcie
`scriptdll: burning ends in water deeper than N cm (0x101073e0 …)`.

## Kradzież: `SendPerceptionTakeItem` (`Script_Game.dll` 0x10032840, Fix 562)

Silnik woła ją, gdy ktoś bierze przedmiot (self = biorący, other = przedmiot; cel biorącego = przedmiot):

- dla każdej postaci z `GetNPCs`: przy `ZS_FetchWeapon` tylko kasuje cel; inaczej `CanReceivePerceptionFrom`
  (0x10031c80) i `AssessTakeItem` (0x10030620);
- **`AssessTakeItem`**: postać sama celuje w ten przedmiot → `FullStop` + `ContinueRoutine`. Inaczej: `AIMode` ≠ 4,
  przedmiot nie upuszczony (`IsDropped`), biorący to gracz, odległość ≤ 1000 cm (`DAT_10107588`), widzi go
  (0x10008f70: `IsInFOV`, potem ta sama strefa wnętrza albo `IsFreeLOS`), `IsBotheredByPlayerTheftOf` →
  0x10031470(postać, gracz, powód 4 Theft);
- **`IsBotheredByPlayerTheftOf`** (0x10030840): pokój z właścicielem w miejscu gracza (`GetIndoorOwnerZone`), nie
  `UseType` 17; nie przedmioty z `_Teleport_`, `Bolt`, `Arrow`, `It_Bacon`, `It_Gancka_Wood`, `It_WeaponPack` (chyba
  że postać ma stronnictwo 3); `It_Bradley_SlaveList`: tylko Bradley atakuje; nie przyjaciel (typ 3) ani członek
  drużyny gracza; właściciel pokoju: brak albo `FUN_1000f620(postać, właściciel)` = 1 (ta sama strona); skrzynia
  (`UseType` 106), do której gracz ma klucz – nie; `Tjalf_Room` po `Tjalf_Room_Plunder` – nie; `SecurityLevel` ≠ 0 →
  przeszkadza; przy 0 tylko rzeczy niebędące przedmiotami blisko punktu, do którego postać idzie;
- **0x10031470**: `AIMode` 9 → `ZS_Dead`. `AttitudeToPlayer2` = `FUN_1000f340`. Gdy `GetAttitude` ≠ 6 (panika) i
  `FUN_10057ce0` (może walczyć): `SetAttackReason`, `MemorizePlayerCrime` (powód 4–5 → przestępstwo 3 Theft, 13 → 4
  Murder) – świadek zapamiętuje `LastPlayerCrime`, miasto (`MemorizeEnclaveCrime` 0x10060670) `KnownPlayerCrime` przy
  przestępstwie ≥ 3; `CombatState` 1, cel = gracz, `ZS_Attack`. Inaczej `ZS_Flee`.

Port (Fix 562): `Viewer::takeItem` po podniesieniu woła `SendPerceptionTakeItem` (przedmiot: szablon, miejsce,
`UseType`, nieupuszczony). `ZS_Attack` → `World::npcAttackHero`; `ZS_Flee` → `World::npcFlee` (Fix 580).
`LastPlayerCrime`, `KnownPlayerCrime` i liczniki miasta idą do tych samych zmiennych co reszta przestępstw
(`lastcrime.*`, `knowncrime.*`, `crime.<miasto>.3`). Gdy ktoś zapamiętał kradzież, miasto liczy ją raz (jak
`crimesUpdate` – nasze). Log: `theft: SendPerceptionTakeItem It_… (Script_Game.dll): room … ; did: […]` i
`crime: Theft of … in …, seen by N; count …, level …`. Port nie miał wcześniej kradzieży.

**Co wolno wziąć (Fix 1684):** tylko powyższe reguły; sam dach nic nie znaczy. Strefa = `Entity::GetIndoorOwnerZone` (Script.dll
0x10019510) w miejscu bohatera: `gCAIZone_PS` typu 1 (wnętrze), `SecurityLevel` > 0, istniejący właściciel. `FUN_1000af20` (strefa
licznika `FUN_10060930`) to ta sama funkcja, więc licznik miasta też rośnie tylko w pokojach. Kopalnia pod Geldern i domy Reddock takich
stref nie mają. Konsola: `theft [metry]`.

**Źródła kradzieży (Fix 583–584):** w `Script_Game.dll` przestępstwo kradzieży powstaje przez:
- `SendPerceptionTakeItem` (0x10032840) – woła ją `PS_Normal_Take` (0x10082240, podnoszenie, także złota) i
  `MagicTelekinesis` (0x10056170); port: `Viewer::takeItem` → `theftPerception`;
- `SendPerceptionUseInteractObject` (0x10032a90) – `PS_Interact_Chest` (0x10070210) i szybkie otwarcie w
  `PS_Normal_Loop` (0x100815f0, `UseType` 106: zamknięta → `HUD_ChestLocked`; w walce `HUD_NotDuringBattle`; łup
  wygenerowany i pusty → bez percepcji);
- `PickPocket` (0x1003dd70), polecenie rozmowy: progi `LevelMax` 30 / 45 / 50 z `Perk_PickPocket_2/3`, szansa
  `GetTheft/2 − LevelMax + 85` przeciw `GetRandomNumber(100)`, złapany → 0x10031470(…, 4) i `PSInfoManager::End`;
  udany → `GeneratePickpocketInventory` (0x1003e1d0) dla zestawów `TreasureDistribution` 7, `PickedPocket`,
  `SetCrimeCount(3)+1` (bez tego przy alt. zrównoważeniu z `Perk_MasterThief`). Warunek rozmowy 18 w
  `gCInfo_PS::AreConditionsFulfilled` (Game 0x101c3370): `Perk_PickPocket_1`, `gCDialog_PS` +0x2c ≠ 1, zestaw 7.
  Log: `pickpocket: <postać> robbed: roll …, got …` / `pickpocket: … caught the hero …` / `… hero says TooHard`.

**Ucieczka `ZS_Flee` (Fix 580):** `ZS_Flee` (0x1001da80): `AIMode` ≠ 4 → kwestia `RunAway`, a gdy enklawa postaci ma
`Status` 2 – `RunRevolution` (przez 0x1000baf0); `AIMode` 4, 0x100247f0 (przerwanie czynności), `_AI_StandUp`; punkt
ucieczki 0x100086e0: `Entity::GetNearestFleePoint` (`gCNavigationMap` 0x10123120: punkty ucieczki strefy nawigacji,
co najmniej 1000 cm, `DAT_100fcf48`; najbliższy, najpierw po drugiej stronie napastnika), a bez niego z
`GetEntities` człekokształtni (`IsHumanoid`) albo punkty `UseType` 109 `Roam`: dalej od napastnika niż ona sama i
ponad 500 cm od niej (`DAT_10107420`); spośród bliższych jej niż napastnikowi najdalszy, inaczej najdalszy w ogóle.
Z punktem `SetAlternativeTarget` + `ZS_Flee_GotoFleePoint` (0x1001ddb0, `_AI_Goto_Ext`), bez – `ZS_Flee_GoBack`
(0x1001e230). Reakcje co 0,5 s stanu (`DAT_10107468` = 0.5): `OnFlee_GotoFleePoint` (0x1001dff0) – do 500 cm od
punktu: punkt (`GetAlternativeTarget`) nie jest None → `ZS_Flee`, inaczej `ZS_Flee_ObserveFollower` (odczyt z asemblera,
Fix 1686 – wcześniej błędnie „cel nadal jest”); `OnFlee_GoBack` (0x1001e470) – napastnik
ponad 2000 cm (`DAT_10107480`) → `ObserveFollower`; `ZS_Flee_ObserveFollower` (0x1001e130) – napastnik do 2000 cm →
`ZS_Flee`. `CanAttack` (0x10057ce0): ma dane NPC, nie `IsAmbientCreature` (0x10010140), gatunek ≠ 29 i spoza 33–34.
**Punkty ucieczki (Fix 1215, odczyt):** `gCNavigationMap::GetNearestFleePoint` (Game.dll 0x10123120) bierze listę
`+0xa4` mapy nawigacji, którą `CompileStaticNavigationScene` (0x101294d0) wypełnia encjami `gCInteraction_PS` z
`UseType` 115 (0x73) – osobnymi punktami ucieczki w danych świata. Warunki: uciekający stoi w strefie nawigacji
(`GetZone`, bez strefy – brak punktu), strefa punktu (`+0xb8` interakcji) ma ten sam numer sieci (`gCNavZone_PS` +0x100 /
`gCNavPath_PS` +0xc8), odległość 2D ≥ 1000 cm, punkt bliżej uciekającego niż napastnika; najbliższy z leżących „za”
uciekającym (iloczyn skalarny (ja − napastnik)·(punkt − napastnik) > 0), inaczej najbliższy z pozostałych.
Zapas `0x100086e0`: `Entity::GetEntities` (Script.dll 0x100145e0) to **encje interakcji w ROI**
(`gCInteractionAdmin::GetInteractionsInROI`, bez założonych przedmiotów), a pętla pomija te z `gCNPC_PS` (Entity +0x30,
typ 5) i `gCItem_PS` (+0x28, typ 0x30) – **nie ludzi**. `IsHumanoid` jest pytany o samego uciekającego: człowiek / ork
bierze dowolną taką encję, inny tylko punkty `UseType` 109. `GetDistanceTo` (3D). `_AI_Goto_Ext`: `GotoFleePoint` –
tryb 3 (sprint), typ 1 (do punktu); `GoBack` – tryb 2 (bieg), typ 2 (od bieżącego celu). Po dojściu `GotoFleePoint`
woła `ContinueRoutine`, ale `OnFlee_GotoFleePoint` (do 500 cm) daje wcześniej `ZS_Flee` – kolejny punkt.
Kwestia `RunAway` / `RunRevolution` tylko przy wejściu (AIMode ≠ 4).
Port: `World::npcFlee` / `fleePick` / `fleeStep`; zgadywane rzeczy w `DoIT.md`. Log: `flee: <postać> ZS_Flee from …`,
`flee: … StartSaySVM runaway (…)`, `flee: … ZS_Flee_GotoFleePoint to … at N cm`, `… ZS_Flee_GoBack …`,
`… ZS_Flee_ObserveFollower …`, `flee: … ends ZS_Flee (…)`.


**Ucieczka orków z Ardei na PC (log loggera, Fix 1221).** Logger PC (Fix 1219) na początku gry: po śmierci bossa
(`ZS_RevolutionAttack` → `SetTask ZS_Flee`) ocalali orkowie (`Orc_GameStartRaider_Warrior_01`, `_Scout_07`) wchodzą
w `ZS_Flee_GotoFleePoint` → `_AI_Goto_Ext` → `PSNavigation::SetCurrentDestinationPoint(Entity)` (encja punktu, bez
nazwy w logu) i biegną za wioskę na północny wschód. Pierwszy cel ok. (94260, 5160, −9360), potem na zmianę dwa
punkty: ok. (96430, 5075, −7620) i (92720, 5110, −5920). Gdy dobiegną, wchodzą znowu w `ZS_Flee` i biorą drugi
punkt – **bieganie w kółko za wioską to zachowanie oryginału**, niezależnie od bohatera (Fix 1686). Nikt nie
jest teleportowany (skoki ok. 2300–2550 cm w 5 s to bieg, nie przeskok), Milten zostaje w Ardei (`ZS_HangAround`).
Prędkość biegu ucieczki z tych pozycji: co najmniej ok. 510 cm/s (port: 400 cm/s, [zgad]; prawdziwą wartość wziąć
z ruchu sprintu w plikach animacji). Punkty to współrzędne z ruchu, nie z danych – port ma je znaleźć jako encje
`UseType` 115; linia `seats of ardea: … flee points N` w logu portu pokaże, czy je czyta.
**Punkty ucieczki całego świata, wybór, prędkość, koniec ucieczki (Fix 1222–1225, odczyt).**
- Skąd lista: każda encja świata z `gCInteraction_PS` rejestruje się w mapie nawigacji przy dodaniu zestawu
  (`gCInteraction_PS::OnPropertySetAdded` Game.dll 0x101b12d0 → `gCNavigationMap::RegisterInteractionPS` 0x10122fd0, lista
  +0x98 bez powtórzeń; szablony (`eCTemplateEntity`) pominięte; `OnPropertySetRemoved` 0x101b1290 wyrejestrowuje).
  `CompileStaticNavigationScene` (0x101294d0) daje każdej strefę (`GetZone` położenia → +0xb8, bez strefy „Critical
  freepoint” w logu gry i odwołanie puste), a na końcu przepisuje do listy +0xa4 te z `UseType` (+0x58) = 0x73 (115).
  Nie ma tu żadnego filtra pliku ani sektora: punkty ucieczki pochodzą z **całego świata**. Port (Fix 1222,
  `World::fleePointsWorld`): raz, za ekranem wczytywania (razem z `ownerZonesOutside`), czyta wszystkie pliki encji
  archiwów (`*.lrentdat`, `*.node`), punkty 115 dokłada do tych z plików miast (bez powtórzeń: 20 cm / 50 cm wysokości).
  `findUsables` najpierw sprawdza jednym przejściem, czy plik ma `UseType` o szukanej wartości. Siatka 40 m
  (`g3::FleePointIndex`, `src/g3/fleepoints.h`; nasza – gra przegląda całą listę) z numerem sieci strefy każdego punktu
  liczonym raz (`navGetZone`), gdy nawigacja jest wczytana.
- Wybór (`GetNearestFleePoint` 0x10123120, sprawdzony ponownie, Fix 1223): uciekający bez strefy – brak; numer sieci
  strefy punktu = numer sieci strefy uciekającego (`gCNavZone_PS` +0x100 / `gCNavPath_PS` +0xc8); odległość 2D² ≥ 1000²
  (`DAT_100fcf48` z 0x100086e0) i mniejsza od najlepszego punktu „za”; bliżej uciekającego niż napastnika (2D);
  „za” = (ja − napastnik)·(punkt − napastnik) > 0 (y = 0). Wynik nie zależy od kolejności listy: najbliższy „za”,
  inaczej najbliższy z reszty. **Reszta z napastnikiem nigdy nie zachodzi**: |p−s|² = |p−a|² − 2u·(p−a) + |u|² (u = s−a),
  więc punkt z u·(p−a) ≤ 0 jest zawsze bliżej napastnika – zostaje sam najbliższy punkt „za”. Port szuka pierścieniami
  siatki; test `npc_check` porównuje wynik z przejściem całej listy jak w grze.
- Po dojściu: `ZS_Flee_GotoFleePoint` (0x1001ddb0) ustawia `OnFlee_GotoFleePoint`, `_AI_Goto_Ext` (encja punktu, tryb 3,
  typ 1), a po końcu polecenia `ContinueRoutine`. `OnFlee_GotoFleePoint` (0x1001dff0) co 0,5 s (`0x10107468`): dalej niż
  500 cm (`0x10107420`, `GetDistanceTo` 3D) – czeka; bliżej: `StopAIGoto` i porównanie z None **punktu**
  (`GetAlternativeTarget`, esp+0xb0), nie bieżącego celu (esp+0x158) – poprawka odczytu z Fix 1686. Punkt zawsze jest,
  więc zawsze `ZS_Flee` (następny punkt); gałąź `SetAlignmentTarget` + `ZS_Flee_ObserveFollower` stąd nie pada. Sprint pokonuje 500 cm w
  < 1 s, więc `ContinueRoutine` z końca polecenia w praktyce nie pada – zgadza się z logiem PC (ciągła zmiana punktów).
  `ZS_Flee_ObserveFollower` (0x1001e130) co 0,5 s: cel skryptu bliżej niż 2000 cm (`0x10107480`) → `ZS_Flee`, inaczej
  zostaje – **bez limitu czasu** (Fix 1225 usuwa nasze 30 s). Poza zasięgiem przetwarzania gra nie liczy postaci, a
  `OnEnterProcessingRange` (0x100ab6c0) woła `ContinueRoutine` – port kończy ucieczkę z `ContinueRoutine`, gdy postać
  wypada z zasięgu bohatera.
- **Orkowie z Ardei uciekają od nikogo (Fix 1686).** `ContinueRoutine` (0x100a5ea0) przy `EnclaveStatus` 2 i postawie 1:
  postawa do gracza 6, `SetCurrentTarget(None)`, `ZS_Flee` (log PC: `SetCurrentTarget -`, `SetTask ZS_Flee`, dalej `target=-`).
  `GetTargetEntity` (0x1016f0a0) to bieżący cel, więc `GetNearestFleePoint` nie ma napastnika i bierze po prostu najbliższy
  punkt od 1000 cm w tej samej sieci. Za Ardeą są to na zmianę (92537, −5895) i (96640, −7578) – dokładnie dwa miejsca z logu
  PC. Orkowie biegają więc między nimi **bez końca, także gdy bohater nie goni**; w ucieczce (AIMode 4) cel się nie zmienia
  (`AssessFightSound`, `AssessDefeat`, `AssessMurder` wychodzą, `AssessAgressor` 0x10024490 daje `ZS_Flee` bez nowego celu).
  `GetDistanceTo(None)` (Script.dll 0x10015540) to odległość do początku świata, więc `GoBack` bez celu od razu przechodzi w
  `ObserveFollower`, z którego nikt go już nie wywoła.
  **Nasze, życzenie użytkownika (Fix 1692, nie usuwać):** za bramą ork nie biega między punktami gry, tylko biegnie do
  Vengardu: `roadRoute` od bramy do środka miasta (`vangard`, środek ludzi z plików świata), sprint `_AI_Goto_Ext`. Z bram
  brana jest ta na trasie (dłuższa droga liczy się na minus). Poza zasięgiem bohatera (ROI) idzie po drodze z tą samą
  prędkością bez kolizji. **Fix 1701:** cel to nie
  środek miasta, tylko pierwsze miejsce dróg do 50 m przed barierą, osiągalne od bramy (drogi za barierą nie łączą się z zewnętrznymi);
  przerwy między kawałkami dróg do 15, 40, 100 m na wprost (nasze).
  **Nasze, życzenie użytkownika (Fix 1702, nie usuwać):** gdy drogi tam nie dochodzą, celem jest punkt dróg co najmniej 150 m od bramy,
  najbliższy Vengardu; tam ork biega między miejscami do 50 m. **Fix 1695:** droga kończy się przed barierą magiczną – środek i promień z granic jej modelu
  (`G3_Myrtana_Vanguard_Magic_Barrier_01.xcmsh` w węźle `…Vangard_Magic_Barrier_01_SpG.node`), + `Thickness` 500 i nasze 500 cm.
  Stamtąd biega między miejscami wokół bariery: punkty ucieczki gry i punkty dróg do 50 m od niej, co najmniej 10 m od
  siebie; następne to jedno z czterech najbliższych od 10 m, z drogą omijającą barierę (gra brałaby zawsze najbliższe, więc
  wszyscy biegaliby między tymi samymi dwoma). Poza zasięgiem bohatera stoi i czeka na niego. Bez drogi: wybór gry jak niżej.
  **Nasze, życzenie użytkownika (Fix 1688):** zanim port użyje wyboru gry, ork wychodzi ze wsi jedną z dwóch bram (za każdą jest
  punkt ucieczki gry: (85070, −9745) i (96640, −7578)), do 180 cm od niego. Bez tego najbliższy punkt jest w linii prostej za
  palisadą i chód portu krąży po wsi. Za bramą nie staje już w oddali (to był błąd sprzed Fix 1686), tylko bierze punkty gry;
  od zachodu będą to punkty zachodnie, nie te z logu PC. Punkty do 9000 cm, gdy wszystkie zawiodą – od nowa od bram. Ocalały, który wchodzi w zasięg przetwarzania (także po wczytaniu zapisu) albo wstaje z powalenia, dostaje
  `ZS_Flee` z tego samego `ContinueRoutine`. **Nasze:** punkt, do którego port nie umie dojść, jest pomijany, a gdy
  zabraknie innych – wszystkie wracają; ochrona ludzi Ardei (`raidFightGoesOn`) trwa, aż uciekający wyjdzie ze wsi.
  Log: `flee: … ZS_Flee from nobody`, `… no attacker: the nearest at 1000 cm or more`.
- Prędkość (Fix 1224): tryb `_AI_Goto_Ext` 0–3 → tryb ruchu 2–5; `SetSpeedByMode` (0x100e9390): 3 `SlowModifier`,
  4 → 1, 5 `FastModifier`, mnożone przez `ForwardSpeedMax` szablonu (`gCCharacterMovement_PS`). `GotoFleePoint` (tryb 3)
  = `ForwardSpeedMax × FastModifier`, `GoBack` (tryb 2) = `ForwardSpeedMax`. Bez wartości w szablonie: 450 (ludzie,
  orkowie) / 500 i 1,4 – zapasy walki (`fight.cpp`), **zgadywane** (domyślnych wartości klasy nie odczytano). Na PC
  odcinek prosty między punktami: 2875 cm w 5 s (≈ 575 cm/s); przy `ForwardSpeedMax` 400 i `FastModifier` 1,5 wychodzi
  600 cm/s. Ruch korzenia animacji sprintu nie jest użyty (gra też liczy prędkość z właściwości).
- Log: `flee points: N in the world (… files; … new of … entity files read …), nearest to Ardea (x,z): nazwa@x,y,z
  (… cm, net …, plik) …`, `flee points: grid of N built …, K in no navigation zone`, `flee: … ZS_Flee_GotoFleePoint to
  nazwa@x,y,z (flee point, gCNavigationMap::GetNearestFleePoint: net …, the nearest beyond it …; K of N looked at) at
  … cm, _AI_Goto_Ext sprint V cm/s = ForwardSpeedMax … x FastModifier … (…)`, `flee: … ends ZS_Flee (out of the hero's
  reach: OnEnterProcessingRange …)`. Pozycje z PC (Fix 1221) nie są wpisane do kodu – porównać z linią `nearest to Ardea`.

**Okrzyki z walki portu (Fix 581):** gdy walka portu (`fight.cpp`) daje postaci cel, `World::attackStarted` →
`Viewer::sayAttackReasons` z `AttackReason` 9 (cel naciera na nią albo bohater ją uderzył) lub 12; tylko postacie
z `Voice`. Log: `scriptdll: <postać> StartSayAttackReason, AttackReason N (Script_Game.dll): [StartSaySVM …]`.

**Skrzynie (Fix 579, 582):** `PS_Interact_Chest` (0x10070210) przy każdym użyciu skrzyni (po `CanOpen`: bez zamka, kluczem albo wytrychem), przed `_AI_Unlock`
woła `SendPerceptionUseInteractObject` (0x10032a90; self = gracz, other = skrzynia): dla każdej postaci
`CanReceivePerceptionFrom` i `AssessUseInteractObject` (0x100316f0): cel postaci, `IsBotheredByPlayerTheftOf`,
`AIMode` ≠ 4, odległość ≤ 1000 cm (`DAT_10107588`), widzi (0x10008f70) → 0x10031470(postać, gracz, powód 5
`UseInteractObject`; przestępstwo 3 Theft). Wynik ≠ 0 → `PS_Interact_End` bez otwierania i bez zużycia wytrycha.
Port: `World::lockpickWatched` → `Viewer::lockpickPerception` (skrzynia jako przedmiot `UseType` 106). Log:
`theft: SendPerceptionUseInteractObject <model> (Script_Game.dll): returned N; did: […]` i `chest …:
PS_Interact_Chest: SendPerceptionUseInteractObject - seen, PS_Interact_End (no lockpick used)`.

**Okrzyki walki wyłączone (Fix 1690, nasze – życzenie użytkownika):** `Viewer::fightCrySilent`: `DieEnemy`, `DieMonster`,
`DieBigMonster`, `YouDareHitMe`, `IGetYouStill`, `StandStill`, `FinishingMove`, `ThereIsAFight`, a poza areną także `Cheer` i `Ooh`.
Log PC z najazdu na Ardeę: `AARGH` 184, `DEAD` 19, `DOWN` 5, `StandStill` 2, `FriendWon` 2, `DieEnemy` 1, `Cheer` 0. Przyczyna nadmiaru w
porcie: `attackStarted` przy każdym nowym celu; w grze tylko przy wejściu w `ZS_Attack` (`AIMode` ≠ 3) i za zgodą 0x1000bc20.

**Okrzyk powodu ataku (Fix 578):** `ZS_Attack` (0x10014480), gdy `AIMode` ≠ 3 i 0x1000bc20 pozwala, woła polecenie AI
`StartSayAttackReason` (0x100512d0; self = atakujący, other = cel): 0x100115d0 → `IGetYouStill`; dalej według
`AttackReason`: 13 `Murder`, 4 `DirtyThief`, 5 `HandsOff`, 11 `Intruder`, `WhatDidYouDoInThere`, `StopThis`,
`WillYouStopFighting`, `YouDareHitMe`, `YouAskedForIt`, `ArenaAttack`, `DieMonster_00..02`, `DieBigMonster`,
`DieEnemy_00..02`. Port woła je po ocenie przestępstwa dla postaci, które dostały `ZS_Attack` (`Viewer::sayAttackReasons`).
Log: `scriptdll: <postać> StartSayAttackReason (Script_Game.dll): [StartSaySVM <postać> <klucz>]` i
`scriptdll: <postać> StartSaySVM <klucz> (<głos>)`.

**Kwestie SVM w interpreterze (Fix 577):** `Entity::StartSaySVM(słuchacz, bCString klucz przez wartość, bool)` –
mówiący to self; `PSNpc::PropertyVoice` (bohater: `Player`), `gCSVMManager::GetInstance` (sam adres),
`FormatSampleName` (`SVM_<głos>_<klucz>`, tylko do ruchu twarzy), `GetStringID` [zgad: klucz],
`StartFacialAni` (pomijane). `gCScriptAdmin::CallScriptFromScript(nazwa, self, other, int)` uruchamia skrypt o tej
nazwie zagnieżdżony w interpreterze (`IsHumanoid` 0x10010f20 w 0x1000bc20).

**Napisy (Fix 576):** skrypty kopiują `bCString` w miejscu (`*(short*)(tekst-4) += 1`), destruktor jest wołany.
Tekst w interpreterze ma przed sobą dword licznika (niski short); `~bCString` zmniejsza go, zwalnia przy 0.

## Morderstwo, premia z umiejętności, powód ataku (Fix 563–566)

- **`SendPerceptionMurder`** (0x10032720, self = zabity): dla każdej postaci z `GetNPCs`, która może odebrać
  postrzeżenie, **`AssessMurder`** (0x1002eee0, self = świadek, other = zabity, zabójca = `GetCurrentAttacker`
  zabitego):
  - nic, gdy świadek sam jest napastnikiem zabitego albo ma `AIMode` 4 (Arena); przy `ZS_Attack` z celem
    w zabitego albo w zabójcę (u gracza: gdy ma świadka w `PSFocus`) – też nic;
  - odległość do zabitego i do zabójcy > 2000 cm (`DAT_10107480`) albo brak linii wzroku do obu → nic;
  - świadek w drużynie gracza (inny niż obaj) → nic; postawa do zabójcy 6 (panika) → `ZS_Flee`;
  - dalej według postaw (`GetAttitude`) do zabitego i zabójcy, `HasAttackReasonToKill(zabójca, zabity)`,
    stronnictwa / gatunku zabitego (0 i człowiek/ork/29 – bez reakcji), powodu ataku 20 (Kill): `Discovered` i
    0x10031470 z powodem 13 Murder (przestępstwo 4), 2 Livestock albo 8 StopFight; neutralny (2) w pewnych
    przypadkach `FUN_10051040`.
- Port (Fix 564): zabicie osoby przez bohatera trafia do `World::takeCrimes` jako 4; `crimesUpdate` woła
  `SendPerceptionMurder` (zabójca = bohater). Świadek: `LastPlayerCrime` 4, `ZS_Attack` na bohatera; miasto liczy
  morderstwo raz, gdy ktoś je zapamiętał. Bez DLL: morderstwo tylko pokojowej osoby (nasze). Log `crime: … killed by
  the hero: SendPerceptionMurder …`. Fix 1612: także zabite stworzenie (bez orków), miasto liczy rodzaj z
  `LastPlayerCrime` świadków (1 Livestock, 4 Murder) – opis w „SI NPC wobec NPC poza walką”.
- **`GetPlayerSkillDamageBonus`** (0x1002e410, self = broń bohatera, other = trafiony, param = cios przed premią):
  czar – premia równa ciosowi przy perku maga bóstwa czaru; pocisk (`FUN_1002af70`: zadający to przedmiot) – według
  `GetUseType` zadającego, czyli **pocisku**: 4 Arrow → `Perk_Bow_3` 25, `_2` +25, łowca + cios (`Perk_Hunter_1`, gdy
  `IsGame` 0x10057fc0: gatunki 11, 14, 15, 29; inaczej `Perk_Hunter_2`, gdy `IsAnimal` 0x10057bd0: 8–20, 22, 23, 29, 33,
  34, 39), `Perk_OrcHunter` +25 na orki (gatunek 5); każdy inny pocisk (7 Bolt) → `Perk_Crossbow_3` 25, `_2` +25 i nic
  więcej (łowca tylko z łuku). Port do Fix 1467 podawał typ broni (5 łuk, 6 kusza) – strzał z łuku dostawał perki kuszy;
  wręcz – broń w prawej ręce: 1H `Perk_1H_3` 25, `_2` +25 (dwie 1H: `Perk_1H1H_SecretBonus`, `_2`), topór / 2H /
  halabarda `Perk_Axe_3`/`_2`, kij `Perk_Staff_3`/`_2`; `Perk_OrcSlayer` +25 na orki, `Perk_Paladin` +25 na
  nieumarłych (0x10010aa0). `AssessHit` dodaje ją do ciosu bohatera (obok premii jakości 0x1006af10 i połowy siły).
  Port (Fix 565): `combat::DamageInput::skillBonus`, wcześniej 0. Jakość przedmiotów nieczytana (premia jakości 0).
- **`GetPlayerCrime`** (0x10036fd0) to `LastPlayerCrime` postaci. Port (Fix 566) bierze go ze skryptu w
  `guardContext`, z porównaniem w logu.
- **`HasAttackReasonToKill`** (0x100103b0): cel = drugi i powód 12 Enemy, 13 Murder, 19 Revolution, 20 Kill (10
  GateGuard / 11 Intruder wobec gracza – gdy postawa strefy ≠ 1). **`HasAttackReasonToWatch`** (0x10010550): 17
  Duel, 18 Arena, 20 Kill. Port (Fix 566): przy ogłuszeniu przez postać tylko log, co zrobiłaby gra; od Fix 1610 NPC
  dobija NPC (`ZS_Attack_FinishingAttack`), opis w „SI NPC wobec NPC poza walką”.
- `gEAttackReason`: 0 None, 1 LeaveZone, 2 Livestock, 3 StopThief, 4 Theft, 5 UseInteractObject, 6 ReactToWeapon,
  7 Angry, 8 StopFight, 9 ReactToDamage, 10 GateGuard, 11 Intruder, 12 Enemy, 13 Murder, 14 Prey, 15 DriveAway,
  16 PlayerCommand, 17 Duel, 18 Arena, 19 Revolution, 20 Kill. `gEAIMode` (wartości z rejestracji
  w `Game.dll`, Fix 643; wcześniej tu błędnie kolejność 0..9): 0 Routine, 1 Reaction, 3 Combat, 4 Flee, 5 Arena,
  6 Talk, 8 Down, 9 Dead, 10 Abandoned, 11 PlayerParty.
- `AssessPlayerSneaking` (0x1002f5b0) przeniesione w Fix 644–646 – opis w sekcji „Percepcja NPC” na końcu.
  `GetProtection` (0x1002de50): bez zrównoważenia alternatywnego to wzór z `rules::heroProtection` (szata ×2 z
  `Perk_LightArmor`, inaczej +¼ z `Perk_HeavyArmor`, najwyżej 90); z alternatywnym czyta `gCItem_PS` zbroi wprost z
  obiektu silnika (wirtualna `+0xec`, pola `+0xcc…`), czego interpreter nie odda. Reszta `AssessHit` zatrzymuje się w
  kodzie CRT (0x100bee3a).

## `ZS_HangAround` i `ZS_Smalltalk` (`Script_Game.dll` 0x10093de0, 0x1009f6c0)

- `ZS_HangAround` na punkcie z `gEUseType` 91 (Smalltalk): `0x10009790` szuka innej postaci w `ZS_HangAround` na
  punkcie Smalltalk w odległości ≤500 (stała 0x10107420), z nastawieniem politycznym (`GetPoliticalAttitude`);
  jest – obie dostają `ZS_Smalltalk` (pierwsza `ZS_Smalltalk_Leader`, druga `_Partner`); nie ma –
  `ZS_HangAround_DoNothing`. Na innych punktach `ZS_HangAround_Stand/Stool/Bench/SitGround/...`.
- `ZS_Smalltalk_Leader_Loop` (0x100a02e0): `_AI_SaySVM` z kwestią `Smalltalk_00..09` głosu postaci – każda z dziesięciu
  raz, zanim któraś się powtórzy (0x1000b6a0) – z gestem losowanym z {16, 20, 23, 24, 26}, potem czekanie
  3000 + 88·(0..8) ms. Koniec, gdy partner zniknie: `ContinueRoutine`.

Port (Fix 391): `World::idleLife` – para od razu po dojściu na punkty Smalltalk (≤5 m), mówią na zmianę (zgadnięte:
kwestie partnera w `_Partner_Loop` nieodczytane), dźwięk `SVM_<głos>_Smalltalk_0N` przy bohaterze. Log:
`smalltalk: <lider> (leader) and <partner> ...`.

## Do odczytania

1. Reszta gałęzi wręcz `SelectCombatMove` (0x1004ffb0, zestaw ataku 0x10006e60, tablice dla celu w paradzie),
   dostępność obrotów, wirów, `Pierce` i `Hack`.
2. Stany `ZS_Attack_*` (długości, czasy, warunki wyjścia) i `OnAttack_Positioning/Strafe/Turn`.
3. `OnHit` i `AssessHit`: jaki rodzaj zachwiania po trafieniu i po paradzie (Quick, zwykłe, Heavy, Pierce),
   kierunek trafienia.
4. Stany gracza `PS_Melee_*`: kombinacje ciosów bohatera, parada, odskok.

## Posągi bogów (`PS_Interact_Shrine`, `Script_Game.dll` 0x10072600)

Użycie posągu (`gEUseType_Shrine` = 107) odgrywa ruch akcji (`_AI_AniStateAction`), ustawia posągowi
`PSDialog::TeachEnabled` = prawda i otwiera z nim rozmowę (0x10030d50); po rozmowie zadanie `PS_Interact_End`.
Właścicielem kwestii w infos jest nazwa modelu: `G3_Object_Interact_Innos_Statue_01` (35 kwestii),
`G3_Object_Interact_Beliar_Statue_01` (32). Pulpit: `PS_Interact_Bookstand` (0x10073030).

## Pulpity i kamienne tablice (Fix 650–651)

Ścieżka gracza przy pulpicie (`gEUseType` 64 Bookstand; 99 Stoneplate tak samo):

1. `PS_Interact` (0x1006da40), gałąź 0x40/99: `UsedByPlayer` → `BS_NothingNew`.
2. `PS_Interact_Bookstand` (0x10073030): `_AI_ChangeAction`, ruch akcji 0x60 (`Hero_Stand_None_None_P0_BookStand_Begin/Loop`);
   puste `ScriptUseFunc` → `BS_NothingNew`; gracz i napis z `#` → `SetGameEvent(<część przed #>)` i `BS_NothingNew`;
   inaczej `SetState(ScriptUseFunc)`. (`PS_Interact_Stoneplate` 0x10073440 to samo z akcją 0x61.)
   Kto pracuje przy takiej rzeczy, idzie do jej pozy (`gCNavOffset_PS`, `DetectFinalTargetAsOffset`); od Fix 1835 także plan dnia ma ją za cel, nie
   środek rzeczy. **[nasze]** kto mimo to stoi w środku pulpitu, tablicy, kowadła, kotła, pieca, stołu alchemika albo beczki (np. jego miejsce jest
   zajęte), wychodzi przed nią albo na wolne miejsce wokół.
3. Stany `BS_*` – każdy czeka 500 ms (`sAIWaitInstr`), mówi `_AI_SaySVM` (głos `svm_player_<klucz>[_NN]_<język>.ogg`
   z `.xlip`), na końcu `UsedByPlayer` = prawda i `ContinueRoutine`:

| Stan | Adres | Kwestie | Daje |
|---|---|---|---|
| `BS_NothingNew` | 0x10064da0 | `NothingNew_00..02` (losowo jedna) | nic |
| `BS_AncientWisdom` | 0x10065080 | – | pierwsza nieskończona księga: Flood < 18, Rhobar < 8, Zuben < 8; inaczej `BS_NothingNew` |
| `BS_BookOfFlood` | 0x10065180 | `BookOfFlood_%02d` (licznik), następna; licznik +2 | `AddIntelligence` (0x10034160) |
| `BS_BookOfRhobar` | 0x100656f0 | `BookOfRhobar_%02d` ×2 (limit 8) | `AddIntelligence` |
| `BS_BookOfZuben` | 0x10065c40 | `BookOfZuben_%02d` ×2 (limit 8) | `AddIntelligence` |
| `BS_Alchemy` | 0x10066a00 | `AlchemyBook` | `AddAlchemy` (0x10034260, „ALC”) |
| `BS_Smith` | 0x10066ce0 | `SmithBook` | `AddSmithing` (0x10034360, „SMT”) |
| `BS_Chronicles` | 0x10066190 | bez zdarzenia `Dargoth_Chronicles`: `NotReadyYet` i koniec (pulpit nieużyty); z nim `Chronicles_00..03` | `RunQuest PC_Hero_FindChumanas`, `SucceedQuest PC_Hero_FifthTemple`, `SetSectorStatus G3_Nordmar_01_Monastery_Chronicles_Story_01` = prawda |

Przyrost atrybutu: 5, a 3 przy alternatywnym balansie (bajt ustawień silnika 0x1ea == 1);
`PSPlayerMemory::AddBaseValue` i `PrintAddValue` (napis „<atrybut> +N”).

Log portu: `bookstand: <ScriptUseFunc> -> <stan> (Script_Game.dll 0x…): text <pierwszy klucz>, gives …, hero says
svm_player_…, because <powód>` oraz `bookstand speech <klucz>: <plik>, subtitle <klucz>`.

## Indeks funkcji skryptu (`tools/skrypty.py`, `src/gamescript.*`)

`Script_Game.dll` przy starcie rejestruje każdą funkcję skryptu: kod startowy podaje plik źródłowy
(`.\Script\…\X.cpp`), nazwę i adres funkcji, a potem wywołuje rejestrator jej rodzaju:

| rejestrator | rodzaj | liczba | przykłady |
|---|---|---|---|
| 0x1000dfd0 | funkcje (zapytania i czynności) | 387 | `CanParade`, `Kill`, `GiveXP`, `AddStrength`, `MagicHeal`, `JoinPlayerParty` |
| 0x10012880 | stany (`ZS_*` rutyn i SI, `PS_*` gracza, `IS_*` rozmów; `_Loop`, `_End`) | 384 | `ZS_Attack`, `PS_Interact_Shrine` |
| 0x10037d90 | rozkazy SI | 55 | `_AI_Attack`, `_AI_Goto_Ext`, `_AI_TakeItem`, `_AI_Die` |
| 0x100127f0 | reakcje stanów (`On*`) | 45 | `OnAttack_Goto`, `OnFlee_GotoFleePoint` |
| 0x10086b10 | rutyny | 3 | `Rtn_Monster`, `Rtn_Dead`, `Rtn_Player` |

Polecenia skryptów rozmów wykonuje `Game.dll`: `SetGameEvent, PlaySound, Attack, AssessTarget, Give, GiveXP,
SetTeachEnabled, SetTradeEnabled, SetPartyEnabled, SetSleepingPoint, SetWorkingPoint, SetRelaxingPoint, SetRoutine,
SetGuardStatus, ClearGameEvent, SetSectorStatus, RunQuest, CloseQuest, StartEffect, ShowGameMessage, AddQuestLog`.

`tools/skrypty.py Script_Game.dll Game.dll > src/gamescript_index.inc` zapisuje indeks: same nazwy, adresy i nazwy
plików źródłowych (895 pozycji). `GameScript` (`src/gamescript.h`) wiąże z tymi nazwami nasze implementacje
(`Viewer::bindScript`). Rozmowy przekazują tam polecenia, których same nie obsługują, a konsola udostępnia
`script <Funkcja> [argumenty]` i `scripts [początek] [all]`. Funkcja z indeksu, która nie ma jeszcze implementacji,
zostawia w logu wpis przy pierwszym wywołaniu (Fix 298).

Fix 298 przejmuje trzy rozwiązania z `gamescript.cpp` w OpenGothic-Android (gałąź `touch-ui`, poprawki NB 52 i 241
oraz opóźnione wywołania `RX_CALLBACK*`). Tam brakujące funkcje zewnętrzne Daedalusa łapie domyślny handler maszyny
wirtualnej, a tutaj każde wywołanie po nazwie przechodzi przez `GameScript::call`:

- **brakujące funkcje**: pierwsze wywołanie zapisuje w logu wpis
  `script not implemented call [X] from <kto> (<argumenty>), <rodzaj> <plik>`, gdzie kto to `dialog <info>`,
  `console` albo `later`. Kolejne wywołania są tylko liczone. Co 5 minut i przy zapisie gry pojawia się podsumowanie
  `game script missing (5 min|save): N functions, M calls: …`, najczęściej wołane najpierw (25 pierwszych).
  Z jednego testu widać, co zrobić w następnej kolejności;
- **śledzenie wywołań**: plik `gscalls.cfg` w folderze `Gothic3Android` (nazwa funkcji w każdej linii albo `*` dla
  wszystkich) włącza zapis do `gscalls.txt` obok: `[ms] Nazwa self=… target=… (argumenty) from … -> done|missing
  wartość tekst`. Zapis kończy się po 200 000 liniach;
- **wywołania opóźnione**: `GameScript::callLater(wywołanie, ms, czekajNaKoniecRozmowy)`, wykonywane w `tick` co
  klatkę gry i rozmowy. W konsoli służy do tego `later <ms> <Funkcja> [argumenty]`.

### Atak na pokojową postać

Port pozwala bohaterowi trafić pokojową postać lub prowadzącego, ale nie towarzysza. Trafiona postać odpowiada
na atak; ta reakcja jest przybliżeniem, a nowa wrogość nie jest zapisywana. Wymagany jest kontakt ostrza, jeśli
jest znane; w przeciwnym razie używany jest zasięg zastępczy.

Towarzysze, także czekający członkowie drużyny, nie są wybierani jako cel walki i nie otrzymują obrażeń od ciosów
bohatera; przeciwnicy nadal mogą ich zranić. Z wyciągniętą bronią pomijani są również przy wyborze focusu
interakcji, bez zasłaniania pozostałych kandydatów; z bronią schowaną można z nimi rozmawiać. Focus walki
zmienia się z kierunkiem celowania. To ochrona na życzenie gracza, nie potwierdzona zasada oryginału.
Na orków najazdu Ardei reguła Knocked nie działa, dopóki najazd trwa. Gra (`OnHit`) sadza człowieka i orka przy sile
ciosu ≥4 wręcz (`ZS_SitKnockDown`); port na życzenie gracza (Fix 1498, nasze): NPC tylko się chwieją, bohater siada
tylko po PowerAttack/HackAttack/WhirlAttack, ork pada przy 10% życia (śmierć albo nieprzytomność wg `IsDeadlyDamage`).
Początkowi towarzysze zachowują tę ochronę po wyzwoleniu Ardei, dopóki pozostają w jej okolicy; później decyduje
rzeczywiste członkostwo w drużynie. Obrońcy nie wybierają własnej strony jako celu w odwecie.
Podczas najazdu obrońcy Ardei (w tym Hamlar) również są wykluczeni z celowania i trafień bohatera;
po zakończeniu najazdu wracają zwykłe zasady dotyczące pokojowych postaci.
Poza obszarem trwającego najazdu Ardei ciosy w obie strony między bohaterem a dowolnym NPC nie zabijają:
obrażenia zatrzymują się na 25% maksymalnego zdrowia, a rzeczywiste trafienie przy progu powoduje powalenie
na 5 sekund i wstawanie. Ta zasada nie zmienia walk między NPC ani skryptowego `Kill`.
Jeśli brakuje animacji upadku lub wstawania, log podaje brak, a stan powalenia nadal trwa 5 sekund.
Obszar najazdu to promień 90 m od centrum Ardei; gdy centrum nie jest znane, używane są pozycje startowe najeźdźców.
Gdy jeden towarzysz trafi drugiego, trafiony nie ustawia napastnika jako celu i nie kontratakuje; sam cios nadal
może zadać obrażenia i wywołać reakcję trafienia.
Towarzysz nie wybiera pokojowego człowieka jako celu, a pokojowy człowiek nie wybiera towarzysza. Ograniczenie
obowiązuje również przy bezpośrednim ustawieniu celu i przy rozstrzyganiu kolizji ciosu, nie tylko w wyborze celu AI.

Jeśli ork w zasięgu 15 m bohatera nie ma podparcia, a powierzchnia znajduje się 40–300 cm nad nim, silnik szuka
wolnego, widocznego miejsca 7 m od bohatera na tej samej wysokości i przenosi tam orka. Działa tylko dla tak
wykrytego braku podłoża, nie dla zwykłego zablokowania trasy. Gdy nie ma bezpiecznego miejsca, pozycja pozostaje
bez zmian, a log podaje przyczynę.
Podczas klipu uderzenia transform miecza obraca się wokół dłoni do 30° w płaszczyźnie postaci. Ruch ręki nadal
pochodzi z klipu gry; renderer i wykrywanie trafień używają tego samego obróconego transformu.

### Powstanie w Ardei

Z dostarczonego `Gothic3-log.txt` (migawka z uruchomienia) wynika 16 najeźdźców: `Ardea_Orkboss`,
`Orc_GameStartRaider_Warrior_01`–`05` oraz `Orc_GameStartRaider_Scout_01`–`10`.
Lista kandydatów na obrońców z tej migawki (35 unikalnych nazw, w tym postacie w wyłączonych sektorach):
`Slave_01`–`08`, `FreeSlave_02`, `FreeSlave_05`, `FreeSlave_Normal_01`–`05`, `RebElite_01`, `RebElite_03`–`04`,
`RebNovice_04`–`06`, `RebNovice_08`, `RebWarrior_01`, `RebWarrior_03`–`05`, `RebWarrior_07`–`10`,
`Reb_Babe_Peasant_01`–`02`, `RebTrader_02`, `RebSmith_01` oraz `Hamlar`. W chwili migawki aktywnych było
9 obrońców; pozostali byli oznaczeni jako nieobecni/wyłączeni w sektorze. Towarzysze w rosterze: `Diego`,
`Milten`, `Gorn`, `Lester` (Lester był poza obszarem aktywnej walki).

Nazwy nie wystarczają do uznania każdego kandydata za walczącego: rozstrzyga `PoliticalAlignment` z `.tple`
lub instancji (`3` Rebel, `8` Slave); inni mieszkańcy, kupcy i nomadzi pozostają pokojowi. `Hamlar` jest
wyjątkiem wymuszonym przez rolę obrońcy. Dostępny log nie zapisuje alignmentu każdego kandydata, więc nie
pozwala rzetelnie nazwać konkretnych pokojowych osób; nowy log `raid roster: peaceful Ardea persons` wypisuje
ich nazwy po odczycie alignmentu z instancji lub szablonu. W grze rozstrzyga to odczyt danych, nie prefiks nazwy.
Każdy aktywny towarzysz/obrońca dostaje jednego aktywnego orka, z przypisaniami równoważonymi między celami.
Po 3 s bez postępu w podejściu cel jest zwalniany i wybierany jest inny dostępny ork; poprzedni jest pomijany
przez 8 s, jeśli są alternatywy.
Ork zadaje bohaterowi, towarzyszowi i pokojowej osobie obrażenia, ale nie może obniżyć ich zdrowia poniżej 25%
maksimum. Ochrona obejmuje również pokojowych rebeliantów i niewolników broniących Ardei. Zwykłe trafienia powyżej
progu nie przewracają; gdy zdrowie osiąga 25% lub mniej, cel pada na 5 s przed próbą wstania. Po powaleniu ork
wybiera najbliższego żyjącego i stojącego przeciwnika w promieniu 10 m; gdy go nie ma, podchodzi do powalonego i
czeka przy nim, aż ten wstanie lub pojawi się inny przeciwnik. Dostępni przeciwnicy nadal zależą od drużyn,
reakcji na atak oraz załadowanych postaci.

## Rutyna dnia (`Game.dll`, `Script_Game.dll`)

Łańcuch wywołań w oryginale:

1. `gCNavigationAdmin::Process` (Game.dll 0x10120720) w każdej klatce woła
   `CallTheNextOnProcessRoutine` (0x101205a0). Ta przechodzi po kolei do 100 NPC na klatkę i dla każdego, który jest
   w zasięgu (ROI) i ma punkty wędrówki/patrolu **albo co najmniej dwa z trzech punktów** (`SleepingPoint` +0x48,
   `WorkingPoint` +0x20, `RelaxingPoint` +0x34 w `gCNavigation_PS`), uruchamia funkcję skryptu `OnProcessRoutine`.
   Kto ma mniej punktów, nie dostaje rutyny i zostaje tam, gdzie stoi w pliku świata, przy swoim zadaniu
   (`gCScriptRoutine_PS.CurrentTask`: `ZS_Guard`, `ZS_HangAround`, `ZS_Sleep`, `ZS_Smith` …).
   Funkcja nie rozróżnia, z którego pliku jest postać. Port do Fix 1782 szukał punktów tylko postaciom z plików miast
   (`*_npc_*`); od Fix 1783 także postaciom fabularnym (`sysdyn`, np. Urkrass) i obozom – razem ze stworzeniami
   (`World::readCreaturePlaces`).
2. `OnProcessRoutine` (Script_Game 0x100afa70): bez nawigacji → `ZS_HangAround`. Przy statusie enklawy 1/2 albo
   `AIMode` 8/9 nic nie robi. Gdy od dojścia na miejsce (`IsOnDestinationTimeStamp`) minęło mniej niż **2160 s**
   (120 s w trybie testowym skryptów, bajt 0x10118aaa), też nic nie robi. W przeciwnym razie woła
   `SelectRoutineDestination` (0x100a7050), a potem dla siebie i członków drużyny `StartGoto` do nowego celu
   (`GetTravellingWalkMode`) i `SelectRoutineTask`.
3. `SelectRoutineDestination` przez funkcję pomocniczą 0x10008600 wybiera punkt według `GetRoutineTime`:
   0 → `SleepingPoint`, 2 → `RelaxingPoint`, a dla 1 albo braku tamtego punktu → `WorkingPoint`. Jeśli punkt jest
   kotwicą (`gEAnchorType` 1: punkty wędrówki po nazwie, 2: patrol), bierze losowy wolny punkt interakcji
   (`MaxUsers`, `UserCount`). Gdy wolnego nie ma, w logu gry pojawia się „Can't find free destination for NPC”.
4. `GetRoutineTime` (0x100a99d0), czas świata w godzinach, rozgałęzienie według `gESpecies`:

| gatunki | sen (0) | praca (1) | odpoczynek (2) |
|---|---|---|---|
| 0 Human, 5 Orc | 0–6 | 6–20 | 20–24 |
| 9 Scavenger, 11 Boar, 14 Bison, 15 Rhino, 33 Pig, 34 Cow | 0–5 i 23–24 | 5–23 | – |
| 10 Wolf, 12 Sabertooth, 16 Ripper | 4–6 | reszta doby | – |
| 13 Shadowbeast | 6–20 | 20–6 | – |
| pozostałe | – | zawsze | – |

`gCScriptProcessingUnit::DetectDailyRoutineTask` (Game.dll 0x1016f6e0) uruchamia skryptową rutynę o nazwie z
`gCScriptRoutine_PS.Routine` (`Rtn_Monster`, `Rtn_Dead`, `Rtn_Player`), a gdy ta nazwa jest pusta, uruchamia
`ContinueRoutine` (0x100a5ea0). `ContinueRoutine` sprawdza kolejno: `AIMode` 9 → `ZS_Dead`, 8 → `ZS_StandUp`,
powstanie enklawy → `ZS_RevolutionAttack`, ucieczka enklawy → `ZS_Flee`, życie ≤ 60 % → `ZS_HealSelf`, gracz jako
cel po walce → `ZS_Attack`. W pozostałych przypadkach idzie do bieżącego celu. Punkty w plikach są tablicami według
`RoutineNames` (np. `Start`, a po `SetRoutine` kolejne nazwy); pojedyncze `WorkingPoint` itd. to punkt bieżącej
rutyny.

Port (`World::planDay`): godziny dla ludzi i orków według tabeli (0–6 sen, 6–20 praca, 20–24 odpoczynek). Orkowie
wykonują tę rutynę tylko w zasięgu ROI, poza walką i bitwą fabularną. Gdy nie
ma punktu danej pory, NPC idzie do punktu pracy. Rutynę dostaje tylko ten, kto ma co najmniej dwa punkty. Po dojściu
na miejsce czeka co najmniej 0,6 h czasu gry, zanim ruszy dalej: 2160 przyjęte jako sekundy czasu gry, a ta jednostka
jest zgadywana. Jeszcze nie przeniesione:
- losowy wolny punkt kotwicy;
- pełne wiązanie punktów według `RoutineNames` (początkowe rozwiązywanie może użyć innej rutyny);
- godziny i rutyny zwierząt.

Po wyzwoleniu Ardei jej mieszkańcy tracą flagę milicji (Fix 442), aby nie wracali samoczynnie do walki zamiast
rutyny; nowa gra przywraca początkową przynależność. Osoby z mniej niż dwoma punktami zachowują nazwę `CurrentTask`,
ale port nie odtwarza jeszcze wszystkich stanów i animacji tego zadania. Rutyny zwierząt, orków i kotwic pozostają
niepełne.

### Wybór stanu: `SelectRoutineTask` (Script_Game 0x100a9440)

Po wyborze celu skrypt wybiera stan ZS_ (Fix 305–307). Najpierw sprawdza kolejno:

| warunek | stan |
|---|---|
| arena | `ZS_Arena` |
| przewodnik | `ZS_GuidePlayer` |
| drużyna | `ZS_FollowPlayer` albo `ZS_WaitForPlayer`, gdy czeka |
| podróż | `ZS_TravelToDestination` |
| członek drużyny typu 4 | `ZS_FollowNPC` |

W pozostałych przypadkach stan zależy od typu użycia punktu docelowego (`gEInteractionUseType`, indeks
`use − 57` w tablicy skryptu). Dla ludzi:

| stan | typy użycia punktu |
|---|---|
| `ZS_Smith` | 57 Anvil, 58 Forge |
| `ZS_Grind` | 59 GrindStone |
| `ZS_Cook` | 60 Cauldron |
| `ZS_Barbecue` | 61 Barbecue |
| `ZS_Alchemy` | 62 Alchemy |
| `ZS_Study` | 63 Bookshelf, 64 Bookstand |
| `ZS_CarryStones` | 65 TakeStone, 66 DropStone |
| `ZS_Digger` | 67 PickOre, 68 PickGround, 69 DigGround |
| `ZS_Farmer` | 70 Field |
| `ZS_Woodwork` | 71 Repair, 72 SawLog |
| `ZS_Lumberjack` | 73 |
| `ZS_Sleep` | 74 Bed, 75 SleepGround |
| `ZS_SlaveBabe` | 76 CleanFloor, 77 Dance, 78 FanBoss |
| `ZS_Boss` | 79 Boss, 80 Throne, 81 Pace |
| `ZS_Bard` | 82 |
| `ZS_Preach` | 92 |
| `ZS_Guard` | 95 |
| `ZS_Trader` | 96 |
| `ZS_Pray` | 107 Shrine |
| `ZS_RunToAttackPoint` | 108 AttackPoint |
| `ZS_HangAround` | 83–91, 93, 94, 97–106 oraz każdy inny typ |

Orki (gatunek 5) dostają tę samą tablicę z dwiema zmianami: prace ludzi (65–73, 76–78, 82) dają `ZS_HangAround`,
a 98 OrcDance, 100 OrcDrum i 102 OrcBoulder dają `ZS_OrcParty`. Pozostałe gatunki: 75 → `ZS_AnimalSleep`,
103 EatGround albo 109 Roam → `ZS_Monster`, reszta → `ZS_Ambient`.

Port (`World::routineTask`, `World::planDay`): przy każdej zmianie pory dnia NPC dostaje stan swojego punktu i jego
część (`ZS_Smith` + `Anvil`, `ZS_HangAround` + `Bench`). Na miejscu gra pętlę ruchu tej czynności, czyli pliku
`hero_*_<czynność>_*.xmot`: kowadło, palenisko, kamień szlifierski, kocioł, rożen, alchemia, pulpit, pole, kopanie
rudy i ziemi, piła, naprawa, drwal, sprzątanie, wachlarz, taniec, fajka wodna, beczka z wodą, lutnia, skrzynia,
stołek, tron, klęczenie. Ruchy szuka się w archiwach według nazwy czynności; preferowana jest pętla bez broni,
przodem. To nasz wybór, bo nie odczytano, który plik bierze interakcja gry. Zgadywane:
- strażnik i handlarz stoją;
- szef trzyma ręce na biodrach;
- przy kapliczce NPC klęczy;
- półka z książkami używa ruchu pulpitu.

Kto nie ma rutyny (mniej niż dwa punkty), zachowuje stan z pliku świata (`gCScriptRoutine_PS.CurrentTask`, czytane w
`loadNpcEntities`). Podczas rozmowy z bohaterem pracujący przerywa ruch i patrzy na niego. Siedzący i śpiący zostają,
jak są.

Skrypty i konsola (`src/gamescript.cpp`):
- stany rutyn (`ZS_Smith` … `ZS_Ambient`) wysyłają postać do jej własnego punktu tego stanu, a gdy go nie ma,
  przyjmuje stan na miejscu (`ZS_Sleep` na ziemi, `ZS_Pray` na kolanach). Pora dnia trzyma go do następnej zmiany;
- `ZS_StandUp`: wstaje;
- `ZS_Attack`: atakuje bohatera;
- `ZS_Dead`, `ZS_RagDollDead`, `ZS_PiercedDead`: ginie;
- `ZS_FollowPlayer`: idzie z bohaterem;
- `ZS_WaitForPlayer`: zostaje na miejscu;
- `ZS_TravelToDestination <x z|postać>`: idzie tam i zostaje.

Pozostałe stany (`ZS_Flee`, `ZS_GuidePlayer`, `ZS_HealSelf`, reakcje `ZS_ReactTo*`, magia) dalej trafiają do listy
brakujących funkcji w logu.

### Narzędzia pracy i czasy czynności (Fix 626–627)

Stany pracy `Script_Game.dll` dają postaci przedmioty do rąk na dwa sposoby:
- `_AI_HoldItems` (0x10045f30): pierwszy szablon trafia do lewej ręki (`gESlot` 2), drugi do prawej (`gESlot` 1).
  Dwa jednakowe szablony (pałeczki do bębna) idą po jednym do każdej ręki (`AssureItems` 2 + `SplitStack`);
- `PSInventory::HoldStacks(lewa, prawa)` – `Game.dll` `gCInventory_PS::HoldStacks` (0x100b8370) woła
  `HoldStackRightHand` z drugim argumentem i `HoldStackLeftHand` z pierwszym.

| stan | lewa ręka | prawa ręka | akcja `_AI_Action` |
|---|---|---|---|
| `ZS_Smith_Anvil` (0x100a1250), `_Forge` | `It_Sword` | `It_Hammer_Smith` | 87, 89 |
| `ZS_Smith_Cool` | `It_Sword` | `It_Hammer_Smith` | 90 |
| `ZS_Smith_GrindStone`, `ZS_Grind` | `It_Sword` | – | 92 |
| `ZS_Cook`, `ZS_Alchemy_Cauldron` | – | `It_Scoop` | 93 |
| `ZS_Alchemy_Alchemy` | – | `It_Potion` | 95 |
| `ZS_Digger_PickOre` (0x1008f820), `_PickGround` | `It_Pickaxe` | – | 98, 103 |
| `ZS_Digger_DigGround` | `It_Shovel` | – | 104 |
| `ZS_Farmer_RakeField` | `It_Rake` | – | 108 |
| `ZS_Woodwork_SawLog` | – | `It_Saw` | 106 |
| `ZS_Woodwork_Repair` | – | `It_Hammer` | 105 |
| `ZS_Lumberjack` | – | `It_2H_Axe_Lumberjack` (`AssureItems` + `_AI_HoldInventoryItems`) | 107 |
| `ZS_Bard` | `It_Lute` | – | – |
| `ZS_CarryStones` | `It_CarryFront_Stone` | – | – |
| `ZS_SlaveBabe_CleanFloor` | – | `It_Brush` | 109 |
| `ZS_SlaveBabe_SweepFloor`, `ZS_Trader_SweepFloor` | `It_Broom` | – | 109 |
| `ZS_SlaveBabe_FanBoss` | `It_Fan` | – | 113 |
| `ZS_OrcParty_OrcDrum` | `It_DrumStick` | `It_DrumStick` | 85 |
| `ZS_HangAround_FryMeat` | `It_Meat` | `It_Stick` | 73 |

Czas akcji pracy: `(GetRandomNumber(3)+2)·60` s, czyli 2–4 minuty (10 s w trybie testowym skryptów, bajt
0x10118aaa). Potem stan wraca do stanu głównego (`ZS_Smith` …), który wybiera czynność według typu punktu:
`ZS_Smith` (0x100a0a40) 57 Anvil → `_Anvil`, 58 Forge → `_Forge`, 86 WaterBarrel → `_Cool`. Kowal nie zmienia
czynności sam: zmienia się tylko punkt rutyny.

`SelectRoutineDestination` (0x100a7050) i kotwice: gdy punkt rutyny ma w `gCInteraction_PS` kotwicę (`AnchorPoint`)
inną niż obecny cel albo kotwica jest typu 1 lub 2, kandydatami są punkty interakcji kotwicy; inaczej sam punkt.
Pętla 0x100a7a50 bierze **pierwszego** wolnego kandydata według `IsFreeDestination` (0x100a9d00: brak innego
użytkownika i `UserCount` < `MaxUsers` kotwicy, `MaxUsers` 0 = liczba jej punktów) i ustawia go przez
`SetCurrentDestinationPoint` (0x100a7ca0: zwalnia stary punkt, `UserCount` ±1). Losowanie (`GetRandomNumber`) jest
tylko przy kotwicy typu 1 (punkty wędrówki `GetRoamingPointsByName`); typ 2 to `GetNextPatrolPoint`. W danych gry
kotwice są rzadkie: w największym regionie 50 z 7978 punktów interakcji ma `AnchorPoint`, encji `gCAnchor_PS` jest
13 (`AnchorType` 0 albo 1, `MaxUsers` 0).

Port: `World::workTools` (tabela wyżej) i `World::npcTools`. Narzędzia są rysowane w slotach
`Slot_RightHand_Weapon` i `Slot_LeftHand_Weapon`, gdy postać stoi na swoim punkcie i gra ruch czynności. Nie dzieje
się to w drodze, w walce, w rozmowie z bohaterem ani po powaleniu. Log: `tools: <postać> ZS_Smith_Anvil holds left
It_Sword right It_Hammer_Smith`; gdy brak szablonu albo modelu – przyczyna. `World::routineTime` to cała tabela
`GetRoutineTime` (także dla gatunków zwierząt).

### `ZS_HangAround` i życie stojących (Fix 308–309)

`ZS_HangAround` (Script_Game 0x10093de0) działa tylko na punkcie docelowym rutyny:
- sprawdza użytkownika punktu (`PSInteraction::GetUser`);
- gdy punkt zajmuje ktoś inny, przechodzi do `ZS_Smalltalk` albo `ZS_HangAround_DoNothing`;
- gdy punkt jest wolny, idzie do niego (`_AI_Goto_Ext`, wywołanie zwrotne `OnGoto`), a potem według typu punktu
  wchodzi w `ZS_HangAround_Stool`, `_Bench`, `_SitGround`, `_FryMeat` lub `_Waterpipe`, a dla pozostałych w `_Stand`
  (z losowaniem `GetRandomNumber`).

Skrypt nie szuka wolnych ławek w okolicy. To jest nasz dodatek (`World::idleLife`), bo bez niego ludzie bez rutyny
tylko stali:
- miejsca do siedzenia miasta (UseType 83 Stool, 84 Bench, 88–90 przy ognisku/na ziemi) są czytane z plików miasta
  (`g3::findUsables`). W logu: `seats of X: N (stool, bench, ground by a fire)`;
- kto stoi bez zadania (pusty stan albo `ZS_HangAround` na stojąco; nie strażnik, handlarz ani pracujący), co
  20–60 s wybiera:
  - 45 %: wolne miejsce do 20 m od swojego miejsca. Siedzi 1–3 min i wraca. Gdy wolnego miejsca nie ma, stoi dalej;
  - 35 %: rozmowa z kimś stojącym do 3 m (`ZS_Smalltalk`). Obaj patrzą na siebie i na zmianę gestykulują 20–50 s;
- miejsce jest zajęte, jeśli siedzi na nim lub idzie do niego ktoś z rutyną, ktoś z nas albo stoi przy nim bohater;
- w nocy (0–6) nikt nie siada;
- zmiana pory dnia zwalnia miejsce;
- poza zasięgiem wzroku bohatera NPC przenosi się od razu, w zasięgu idzie normalnym krokiem;
- kto utknie i nie dojdzie do miejsca, stoi zamiast siedzieć w powietrzu.

Log: `life: X to the Bench …, N cm`, `life: X gets up`, `life: X and Y chat (ZS_Smalltalk)`. Czasy i proporcje są
nasze, nie z gry.

### Zaczepienie postaci bez rozmów (Fix 310)

Gdy postać nie ma dla bohatera żadnej rozmowy (brak otwartych infos), odpowiada jedną kwestią swojego głosu
(`Viewer::brushOff`). Zamiast komunikatu „nie ma nic do powiedzenia”:
- pliki to `SVM_<głos>_<klucz>[_NN]_<Język>.ogg` (głos z `Voice` szablonu). Klucze głosu są wypisywane do logu raz na
  głos (same nazwy): `svm of <głos>: N keys: …`;
- kwestię wybiera się po nazwie klucza: najpierw spokojne (`LeaveMeAlone`, `DontBother`, `GoAway`, `NoTime`, `Busy`,
  `WhatDoYouWant` …);
- od trzeciego zaczepienia w ciągu minuty: ostrzejsze (`Trouble`, `Warn`, `Enough`, `GetLost` …);
- podpis pochodzi z tablicy tekstów gry: próbowane są klucze nazwa pliku, `SVM_<głos>_<klucz>`, `SVM_<klucz>` i sam
  klucz. Gdy żadnego nie ma, pod imieniem jest „…”;
- postać odwraca się do bohatera (siedzący zostaje, jak siedzi) i gestykuluje.

Teksty i głosy pochodzą z plików gracza, nie z repozytorium. Zgadywane: nie odczytano, które SVM gra odtwarza w
`ZS_Talk` dla postaci bez infos, ani czy za natręctwo atakuje (u nas nie atakuje). Log: `brush off: X <klucz>
(N. time, <plik>, subtitle <klucz>|no subtitle)`.


## Koniec rozmowy i zadania (`gCInfo_PS::OnEndInfo`, Game.dll 0x101c1270)

Towarzysze (Fix 614, 617, 618) – trzy drogi dołączenia, każda: flaga `PSDialog` z polecenia rozmowy, warunek
rozmowy, gałąź `OnEndInfo`:

| flaga (polecenie, nr w `IS_Running_ProcessInfo`) | warunek rozmowy | po rozmowie |
|---|---|---|
| `PartyEnabled` (`SetPartyEnabled`, 24; +0x29) | 14 Join / 15 Dismiss | dołącza / odchodzi (port: `JoinPlayerParty` / `DismissPlayerParty`) |
| `MobEnabled` (`SetMobEnabled`, 25; +0x2a) | 28 MobJoin (+ `Reto_FreeMine` w toku) / 33 MobDismiss | `JoinPlayerMob` / `DismissPlayerMob` |
| `SlaveryEnabled` (`SetSlaveryEnabled`, 26; +0x2b) | 29 SlaveJoin | `JoinPlayerSlavery` (Kliff) |

Kwestie bohatera (`PC_Hero`) z tymi warunkami dotyczą rozmówcy. Zadanie `BringNpc` (6): Activator tylko ustawia
*Running*; postać przychodzi przez jedną z dróg wyżej, cel – postacie z `DeliveryEntities` bliżej niż 8 m od
`DestinationEntity` (port). Flagi startowe `PartyEnabled` z plików świata/szablonów – nieczytane.

Po wypowiedzeniu rozmowy gra przełącza się na jej warunku (`gEInfoCondType`; tablica skoków 0x101c25c0, indeksy
bajtowe 0x101c25f4 dla wartości 6..36):
- **6 Activator** i **21 Reactivator** (ta sama gałąź 0x101c12b9) ustawiają zadanie na *Running*
  (`gCQuest_PS::SetStatus(1)`). Gdy zadanie jest typu 7 (FollowNpc, prowadzenie):
  - szuka encji celu (inaczej w logu gry: „Destination entity not found”);
  - inne trwające zadania prowadzenia tego samego przewodnika dostają status 6;
  - uruchamia skrypt `StartGuidePlayer` (przewodnik, cel);
- osobne gałęzie mają 11 DoCancel, 14, 15, 16 Teach, 26–29, 33, 34 i 36;
- 19 Ready oraz pozostałe warunki nie zmieniają stanu zadania.

Port (Fix 311): `Dialogs::told` uruchamia zadanie dla 6 i 21. Reactivator jest otwarty, gdy zadanie nie trwa
i nie zostało wypełnione; ten warunek jest zgadywany. Zadanie prowadzenia wysyła przewodnika do celu
(`Viewer::storyUpdate`, log `story: Gorn leads to FP_Reddock (Gorn_ShowReddock) …`). Przewodnik omija przeszkody
(Fix 313) i co 20 s pisze w logu `guide: X leads, N m left`. Po dojściu pisze `guide: X arrived`, a potem podchodzi
do bohatera, żeby zamknąć zadanie.

Fix 312: przy każdej rozmowie log wypisuje zamknięte rozmowy postaci z powodem: `closed: NAZWA[cW tT: powód]`.
Powodem jest np. `after X`, `needs X`, nazwa zadania i jego stan albo `before it: <zadanie> <stan>`, gdy nie są
skończone zadania wymagane wcześniej (FinishedQuests). Gdy postać nie ma nic otwartego, log pisze
`talk with X: nothing open; closed: …`. Z tego widać, dlaczego fabuła stoi.

## Fabuła jako całość (Fix 316–318)

Rozmowy i zadania gra czyta z plików gracza w czasie działania (`compiledinfos`, pliki `.quest`, tablica tekstów).
Brakuje nie danych, tylko mechanizmów, które wykonują ich polecenia i sprawdzają warunki.

- **`SetRoutine <nazwa>`** (Fix 316). Postać przechodzi na rutynę o tej nazwie: `gCNavigation_PS.RoutineNames` (np.
  `Start`, `Reddock`). Tablice `WorkingPoints`, `RelaxingPoints` i `SleepingPoints` mają ten sam indeks.
  - Punkty są szukane w plikach miast z nazwy rutyny (`Gotha_Prison` → `gotha`) i miasta postaci. Razem z nimi
    wczytuje się nawigacja i miejsca do siedzenia tamtego miasta.
  - Pierwszy znaleziony punkt staje się domem. Przy jednym punkcie skrypt wysyła tam postać, a `planDay` rusza ją
    dopiero przy dwóch.
  - Zmienione rutyny trafiają do zapisu gry (`routine=`).
  - Nazwa, której postać nie ma: postać zostaje na miejscu, jak dotąd.
  - Log: `routine: X -> routine Reddock (1): N of M points found, home …`.
- **Polecenia rozmów** (Fix 317):
  - `SetTeachEnabled`: jak handel;
  - `ModReputEnc`: reputacja w grupie, zapisywana w grze;
  - `AddQuestLog`: wpis do dziennika;
  - `PlaySound`: dźwięk o tej nazwie;
  - `ShowPicture`, `StartEffect`, `SetGuardStatus`, `AssessTarget`, `Set*Point`: pomijane z wpisem w logu,
    rozmowa idzie dalej.
- **Przegląd fabuły po wczytaniu** (Fix 318, `Dialogs::census`):
  - liczby rozmów według warunku i warunki, które u nas nigdy się nie otwierają;
  - polecenia według liczby i te, których nie wykonujemy;
  - zadania według typu;
  - zdarzenia gry, których nie ustawia żadna rozmowa (ustawiają je skrypty albo świat);
  - symulacja od początku gry: wypowiedziana rozmowa daje swoją nazwę i zdarzenia oraz zaczyna i kończy zadania, aż
    nic nowego nie przybywa. Cele zadań typów, które pilnujemy, liczą się jako osiągalne.
  - Wynik: `story: reachable infos N of 4591 …; blocked by: [powód] liczba …`, czyli co blokuje najwięcej rozmów naraz.
    Według tej listy przenosimy kolejne mechanizmy.

### Wyliczenia rozmów i zadań (Fix 320, kolejność napisów w `Game.dll`)

`gEInfoCondType`:

| wartości | warunki |
|---|---|
| 0–9 | Crime, Fight, Hello, General, Overtime, Open, Activator, Running, Delivery, PartDelivery |
| 10–19 | Success, DoCancel, Failed, Cancelled, Join, Dismiss, Teach, Trade, PickPocket, Ready |
| 20–29 | Lost, Reactivator, Won, MasterThief, EnclaveFriend, PoliticalFriend, FirstWarn, SecondWarn, MobJoin, SlaveJoin |
| 30–39 | LongTimeNoSee, EnclaveCrime, PoliticalCrime, MobDismiss, Wait, Heal, Animal, Companion, NotFriend, NotFriendOrThief |
| 50–53 | NothingToSay, End, Back, StepBack |

`gEQuestType`: 0 HasItems, 1 Report, 2 Kill, 3 Defeat, 4 DriveAway, 5 Arena, 6 BringNpc, 7 FollowNpc, 8 EnterArea,
FreeEnclave (u nas 10), Plunder, Sparring (11), SpellCast.

`gEQuestStatus`: 0 Open, 1 Running, 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost, 7 Won.

Przegląd z logu: osiągalnych jest 4096 z 4591 rozmów. Najwięcej blokowały:
- c52 Back (83);
- zadania nieukończone (83), głównie typu Arena;
- c50 NothingToSay (22);
- c24 EnclaveFriend (18);
- c26 FirstWarn (11);
- c13 Cancelled (11).

Port:
- Cancelled i Lost: zadanie zakończone bez powodzenia;
- Won: powodzenie;
- Join i Dismiss: według tego, czy postać idzie z bohaterem;
<!-- coderabbit-ai-generated:v1 -->

<!-- coderabbit-ai-generated-section:v1:50997c889ab635f00a96eb935f68bc0a23c7fb7c48786b836d044bb9bb4d9d71 -->

- EnclaveFriend i PoliticalFriend wymagają 75 punktów reputacji odpowiednio w mieście i stronnictwie.
  Aktywny strażnik bramy pomija ostrzeżenia przy reputacji miasta od 75. Poniżej progu stosuje dialogi ostrzegawcze
  albo, gdy ich brak, odmawia wejścia i ostrzega bohatera ponownie, jeśli ten podejdzie bliżej.
  Rozmowy o przestępstwach pozostają dostępne niezależnie od reputacji.

<!-- /coderabbit-ai-generated:v1 -->
- Back: otwarte, gdy pod tą samą rozmową nadrzędną jest jeszcze inna otwarta;
- zadania Arena i Sparring: cel jak przy Defeat, czyli przeciwnik pokonany. To zgadywane, walki areny nie odczytano.

## Drogi i prowadzenie (Fix 322–324)

- **Sieć dróg** (`World::loadRoads`, przy pierwszym prowadzeniu). Wczytywane są wszystkie pliki nawigacji świata
  (`*navzone*`, `*navpath*`, `*_nav_*`, `_shyb.node`): ścieżki (`gCNavPath_PS`) dają punkty połączone po kolei.
  - Końce ścieżek bliżej niż 8 m (i nie dalej niż 3 m w pionie) są łączone.
  - Końce w jednej strefie (`gCNavZone_PS`, wielokąt; także na jej brzegu, do 3 m) są łączone ze sobą, bo strefę
    przechodzi się na wprost.
- **Trasa** (`roadRoute`): punkty najbliższe startu i celu (do 40 m), algorytm Dijkstry po odległości. Trasa ponad
  2,5 raza dłuższa od prostej (+30 m) jest odrzucana.
- **Przewodnik:**
  - idzie kolejnymi punktami drogi (zalicza punkt w promieniu 3 m), ostatni odcinek prosto do celu;
  - utknięty omija przeszkodę w stronę bieżącego punktu;
  - czeka, gdy bohater jest dalej niż 10 m, i rusza, gdy podejdzie na 6 m.
- **Doświadczenie za przeciwnika pokonanego przez towarzysza** (idzie z bohaterem, prowadzi go albo walczy po jego
  stronie): wzór `killXp` jak za własne zabicie. To zgadywane.

Fix 325–326 (nasze, zgadywane, nie z DLL):

- wejście do sieci: końce ścieżek strefy, w której stoi start/cel, plus 6 najbliższych punktów do 40 m;
- Dijkstra od wszystkich wejść startu (koszt początkowy = odległość od startu), koniec w wyjściu z minimalnym
  kosztem + odległość do celu;
- kara 4000 (40 m) za punkt do 15 m od żywego groźnego zwierzęcia (`kind` niepusty, nie ork, nie łagodne);
- (Fix 326, usunięte w Fix 327) punkt obok stada – za daleki, prowadził przez domy.

Fix 327: drogi gry nie łączą miast, więc przewodnik idzie trasą po terenie (`World::longPath`): siatka 3 m, A*,
krok w górę/dół ≤ 160 cm, `clearLine` między środkami, koszt ×11 do 18 m od groźnego zwierzęcia i ×3 do 30 m,
nieznana ziemia ×1,3; trasa liczona od nowa co 30 s i po ponownym utknięciu. Punkty co 15 m i na zakrętach
(≥ 6 m). Fix 332: `StartGuidePlayer` (Script_Game 0x100a9110) → 0x100a7ca0: `PSNavigation::SetCurrentDestinationPoint(cel)`,
`PSParty::SetPartyLeader(gracz)`; `ZS_GuidePlayer_Loop` (0x10013e90): `_AI_Goto_Ext` do `GetCurrentDestinationPoint`,
po `IsOnDestination` `SetAlignmentTarget(gracz)` i stan `ZS_GuidePlayer_Wait`. Cel = encja `FP_*` z plików świata.
Fix 330: komórki na ścieżkach gry ×0,5, krok ≤ 120 cm. Fix 331: kwestie właściciela `sh` (brak takiej postaci;
SetRoutine towarzyszy po raporcie Ardei, SetSectorStatus Ardei robi kwestia Javiera FILLER938) wykonywane bez
rozmowy, gdy się otworzą (tylko te z warunkiem). Fix 328: zbiórka przy ognisku powtarzana po wczytaniu (bez towarzyszy w drużynie, prowadzących i dalszych
niż 60 m).


## Nauka i handel (Fix 334–337)

- `gCInfo_PS::AreConditionsFulfilled` (Game 0x101c3370, skok po `ConditionType`):
  - 16 Teach (0x101c47cf): `gCDialog_PS` właściciela +0x28 `TeachEnabled`; atrybut kwestii (`TeachAttrib`, +0x88) na
    liście `TeachAttribs` nauczyciela (+0x14c) albo szablon `TeachSkill` (+0x7c) na liście `TeachSkills` (+0x158/0x15c,
    porównanie nazw szablonów); umiejętność: `!HasLearnedSkill && !HasLearnedSpell` (0x100b5fc0, 0x100b68f0);
  - 17 Trade (0x101c4936): `gCDialog_PS` +0x1c `TradeEnabled`.
- `OnEndInfo` przypadek 16 (0x101c16f8):
  - umiejętność: `LearnSkill` albo `LearnSpell`, punkty nauki −= `gCSkill_PS`+0x18 (LearnPoints) albo `gCMagic_PS`+0x8c
    (`SetLPAttribs`), komunikat `GO_Learned` + `FO_It_<nazwa>`, `GO_LearningPointsLeft` z `$(value)`;
  - atrybut: wartość + `TeachAttribValue` × (4 dla HP/MP/SP, inaczej 1), punkty nauki −= `TeachAttribValue`, przy
    fladze silnika +0x1ea (balans alternatywny) STR/DEX/INT ≥ 250 drugi raz.
- U nas: wymagania szablonu (`ReqSkill1`, `ReqAttrib*`), brak punktów i złota sprawdzane przy wyborze (zgadywane).
- Lekcje (Fix 591): kwestie z warunkiem 16 to kwestie posągów (ich właściciel) i wspólne kwestie `PC_Hero`; te
  drugie warunek sprawdza względem nauczyciela rozmowy. Menu lekcji (kwestia nadrzędna) i `Back` (52) – nasze
  odczytanie; lekcja atrybutu powtarzalna.
- Skutki nauki w porcie: siła – połowa do ciosu (`AssessHit`) i wymagania broni (`ReqAttrib`), zręczność – wymagania
  przedmiotów (łuków port w walce jeszcze nie ma); perki broni – poziom walki (0x1002afc0) i premia
  `GetPlayerSkillDamageBonus` (0x1002e410, skrypt gry). Poziom walki bohatera (Fix 586) z perków broni w prawej ręce:
  `gEUseType` 2 → `Perk_1H_*`, 3 / 51 / 52 → `Perk_Axe_*`, 12 → `Perk_Staff_*` (grupy jak w 0x1002e410; dla
  0x1002afc0 to nasze odczytanie).
- Trofea (Fix 585): przedmiot `gCItem_PS` ma `RequiredSkill1..2` (proxy szablonu umiejętności). Z zestawu
  `TS_Trophy_*` bohater dostaje przedmiot, gdy zna wszystkie jego wymagane umiejętności (perki polowania);
  sprawdzenie w kodzie silnika (rozkład `Trophy`) nieodczytane.

## Strażnicy i przestępstwa (Fix 343–345)

Wyliczenia (`Game.dll`): `gEGuardStatus` 0 Active, 1 FirstWarnGiven, 2 SecondWarnGiven, 3 Inactive, 4 Behind;
`gEPlayerCrime` 0 None, 1 Livestock, 2 Attack, 3 Theft, 4 Murder; `gENPCType` 0 Personal, 1 Enclave, 2 Political,
3 Friend.

`gCNPC_PS`: `LastPlayerCrime` +0x6c (wartość +0x70), `GuardPoint` +0x11c (proxy encji), `GuardStatus` +0x138
(wartość +0x13c), `LastDistToGuardPoint` +0x140.

Warunki (`AreConditionsFulfilled`):

| warunek | adres | prawda gdy |
|---|---|---|
| 0 Crime | 0x101c34f5 | `LastPlayerCrime` osoby == None |
| 26 FirstWarn | 0x101c4c1a | punkt straży istnieje i status == Active |
| 27 SecondWarn | 0x101c4c5f | status == FirstWarnGiven i odległość gracza od punktu < `LastDistToGuardPoint` − 80 |
| 31 EnclaveCrime | 0x101c351b | skrypt `HasGuardNews` (Script_Game 0x100bcf00) |
| 32 PoliticalCrime | 0x101c358d | skrypt `HasBossNews` (0x100bd050) |

`OnEndInfo` 26 / 27 (0x101c1c7f / 0x101c1d3d): status FirstWarnGiven / SecondWarnGiven oraz
`LastDistToGuardPoint` = obecna odległość gracza od punktu straży.

`SetGuardStatus` (polecenie rozmowy, Game 0x100ba4a6): „Active” → 0, „Inactive” → 3.

Strażnik bramy (`IsGateGuard`, Script_Game 0x10010e20): ma punkt straży i status różny od Inactive. Postrzeganie
(`AssessActivePerception` 0x100295f0):

- przy SecondWarnGiven, gdy gracz jest bliżej punktu niż `LastDistToGuardPoint` − 80, strażnik atakuje (powód 10);
- gdy gracz jest bliżej niż 500 cm, przy Active i graczu bliższym punktowi niż strażnik ustawia Behind; mając dla
  gracza ważną kwestię, zaczyna rozmowę (`AssessTalk`);
- dalej niż 500 cm: status znowu Active (o ile nie Inactive).

`HasGuardNews`: `IsGuard` (enklawa i typ 1), blok SVM „GuardAndBoss” oraz poziom kradzieży albo morderstwa > 0.
Poziom przestępstwa enklawy (0x1000b8b0, `PSEnclave`):

- 0, gdy wszystkie już omówiono (`SuspectComment` ≥ `CrimeCount`);
- 3, gdy typ ≤ `KnownPlayerCrime`;
- inaczej według liczby: morderstwo 1/2/3, pozostałe 20/40/60. Każdy próg liczy się tylko wtedy, gdy omówiono mniej
  niż ten próg.

U nas (zgadywane, opisane w kodzie):

- `HasBossNews` jak `HasGuardNews` dla typu 2;
- bloku SVM nie sprawdzamy;
- świadkami są żywe, spokojne osoby do 15 m;
- pierwsze trafienie pokojowego człowieka przez bohatera zgłasza `Attack`; brak sprawdzania zasłonięcia i pełnych
  reguł prowokacji, morderstwa oraz własności przedmiotów i kradzieży;
- `ResetCrime` czyści liczniki miasta;
- `SayGuardNews` / `SayBossNews` oznaczają wieści jako powiedziane.

## Logger skryptów na PC (`tools/g3logger`)

Zastępczy `Script_Game.dll` dla oryginalnej gry. Po wywołaniu prawdziwego `_ScriptInit@0` podmienia `fn` w pięciu
tablicach (`0x1011a1b0`: stany, polecenia SI, zdarzenia, rutyny, funkcje; wpis 12 bajtów `{name, fn, file}`) na
łączniki, które zapisują wejście i oddają sterowanie oryginałowi. Funkcje (`stdcall`, 16 bajtów argumentów) mają
podmieniany adres powrotu, żeby zapisać wynik. Wywołania silnika (`PSRoutine::SetState`, `Entity::StartGoto`,
`Kill`, `Teleport`, `StartSaySVM`, `PSNpc::SetCurrentTarget`, `PropertyAttackReason`, `PSNavigation::SetRoutine`,
`gCScriptAdmin::CallScriptFromScript`…) są podpinane w IAT oryginału. Nazwy encji czyta `eCEntity::GetName`
(Engine.dll), a encję z opakowania PS czyta `eCEntityPropertySet::GetEntity`. Instrukcja jest w
`tools/g3logger/README.md`.

### Co pokazał pierwszy log z PC (napad na Ardeę)

- Start: wszystkie postacie dostają `FullStop` + `StartGoto PC_Hero` (tryb 3), potem `SetTask`: orkowie
  `ZS_RevolutionAttack` (postawa 4), niewolnicy, Gorn, Milten, Diego `ZS_HangAround` (postawa 1), Hamlar `ZS_Boss`.
  Pary na punktach Smalltalk od razu `ZS_Smalltalk` (zgodnie z Fix 391).
- Walka: powód ataku 12 dla ludzi, 19 dla orków napadu, 13 dla orka, który wstał i atakuje bohatera.
  Każdy cios: `FullStop`, `SetTask ZS_Stumble`/`ZS_QuickStumble`/`ZS_SitKnockDown`, `StartSaySVM AARGH_0N`,
  `AddHitPoints(-N)`. Śmierć: `SetTask ZS_RagDollDead`, `StartSaySVM DEAD`. Powalenie: `DOWN`.
- Koniec walki: `ZS_Attack_End` → `_AI_StandUp` → `ZS_RansackBody` (ciało przeciwnika jako cel) →
  `ZS_ObserveSuspect` → `ContinueRoutine` → `AttackReason = 0`, `SetTask ZS_HangAround`, a potem znowu
  `ZS_Smalltalk` (Gorn z Miltenem).
- Ucieczka reszty orków (`ContinueRoutine` 0x100a5ea0): przy `PSNpc::GetEnclave` różnym od None czytany jest status
  enklawy (`PSEnclave::PropertyStatus`) i postawa wobec niej (0x1000f620):
  - status 1, postawa 1 lub 4 → `ZS_RevolutionAttack`;
  - status 2, postawa 1 → `ZS_Flee` (`AttitudeToPlayer2 = 6`).

  Wcześniej: `AIMode` 9 → `ZS_Dead`, `AIMode` 8 → `ZS_StandUp`. Status enklawy zmienia `ChangeEnclaveStatus`
  (0x100602d0). W logu zmienił się po śmierci ostatniego wojownika napadu, a zwiadowcy uciekli
  (`OnFlee_GotoFleePoint`). Ich przeciwnicy przeszli w `ZS_Attack_WaitForFlee` (Hamlar: `StandStill`), a potem
  w `ContinueRoutine`. Uwolnieni niewolnicy: `StartGoto Sit_Campfire` (tryb 1, krok) i `ZS_HangAround`.
  `WantToFlee` (0x100bd420) zawsze zwraca 0.
- `OnRansackBody` (0x1001fd70): ruch `gEAction` 66 (`Take`, Fix 1627), faza 4 (schylenie). Zabiera `It_Gold` z ciała, mówi
  `RansackGold_00..02` albo `ShitNoGold`, potem faza 6 (wstaje) i ewentualnie `ZS_FetchWeapon`.
  `WantToRansack` (0x100117c0): ciało powalone i bez `PropertyRansacked`, które od razu ustawia.

## Sprawdzenie z dekompilacją Ghidry (`tools/ghidra`)

Kod C z Ghidry potwierdza dotychczasowy odczyt `AssessHit` (0x1002b580, w tym pliku dotąd nazywanego `OnHit`)
z jednym wyjątkiem: cios stwora w człowieka lub orka (żaden z nich nie jest bohaterem) to **1/10** ciosu
(`imul 0x66666667; sar edx,2`), a nie 1/5. Przywołany stwór (`gEPartyMemberType` 5) zadaje 1/2.

Przebieg `AssessHit`, gdy cios nie zabija:
- **siła reakcji:**
  - czar → 2;
  - pocisk → 0 przy mnożniku trafienia < 0,6, inaczej 2;
  - wręcz → `hitForce` napastnika − poziom walki trafionego, co najmniej 1;
- **parada** (`CanParade`):
  - kosztuje staminę równą połowie ciosu; przy postawie parady trafionego (akcja 9, faza 2) 3/4 tego,
    a z `Perk_Shield_2` 1/2;
  - życie traci się tylko o brakującą staminę;
  - potem `ZS_ParadeStumble` przy sile < 3, `ZS_HeavyParadeStumble` przy ≥ 3;
  - paradę pocisku (tarcza, `CanParadeMissile`) opłaca się całym ciosem (z `Perk_Shield_2` połową);
- **bez parady, życie zostaje** (pierwsza pasująca reguła):
  - trafiony w swoim `SprintAttack` nie reaguje;
  - siła < 1 → `PipiStumble`;
  - `PierceAttack` w człowieka/orka → `ZS_PierceStumble`;
  - zamrożenie → `ZS_Freeze` na (obrażenia/20, co najmniej 5)·12;
  - bez broni w ręku albo nie człowiek/ork → `ZS_Stumble`;
  - siła > 3 w trybie walki 1 → `ZS_SitKnockDown`;
  - siła < 2 → `ZS_QuickStumble`;
  - inaczej → `ZS_Stumble`;
- **życie się kończy:**
  - `IsDeadlyDamage` → `ZS_RagDollDead`;
  - `PierceAttack` w człowieka → `ZS_PiercedKO`;
  - siła > 2 → `ZS_Unconscious`;
  - inaczej → `ZS_LieKnockDown`;
- **postać nie do zabicia** (`CanBeKilled` = 0, nie bohater): cios najwyżej 30, a 0, gdy byłby większy niż
  zostałe życie.

`ZS_Attack_Loop` (0x10014d70) – picie mikstury (ruch 0x31, `ZS_Attack_DrinkPotion`):
- warunki: klasa postaci (`gEClass`) inna niż 1 i 2, życie < 40%, w plecaku `It_Potion_Health`, cel dalej niż
  700 cm;
- po sprawdzeniu trybu walki: postać z bronią białą może pić, a pozostałe tylko wtedy, gdy cel nie ma
  `HasDangerousWeapon` (0x10010630).

Port (Fix 887): liczba mikstur pochodzi ze zbiorów skarbów NPC, ruch używa `Use_Begin` / `Use_End`, a leczenie
odczytuje `ModAttrib` HP przedmiotów. Tryb wręcz to UseType 2 lub 3. Gdy `gEClass` nie został odczytany, mikstura
nie jest używana i przyczyna trafia do logu. Wyjątki magiczne z `HasDangerousWeapon` nie są w pełni rozpoznane;
port ostrożnie traktuje tryb magii celu jako groźny.

`PS_Melee_Loop` (0x1007e7c0) – cel bohatera:
- cel z zablokowanego celu, jeśli jest w ±45° w poziomie i w pionie;
- inaczej postać w skupieniu (`GetFocusEntity`);
- inaczej bieżący napastnik do 500 cm.

### Fizyka trafienia na PC (Ghidra: `_AI_Stumble`, `Game.dll`)

- Gra nie odrzuca trafionego siłą i nie obraca go. `AssessHit` daje mu tylko zadanie (`ZS_Stumble`,
  `ZS_QuickStumble` …), a `_AI_Stumble` (0x1004ab00) gra ruch zachwiania przez `sAICombatMoveInstr`. Ciało niesie
  ruch animacji (`gCCharacterMovement_PS::CalcAniVelocity`), czyli odległość z nazwy pliku.
- Strona: `StumbleL` (akcja 28), gdy nazwa bieżącej animacji ciosu, który trafił, zawiera `_L.`, inaczej
  `StumbleR` (27).
- Kierunek ciosu (`PSRoutine::HitDirection`) ustawiają ruchy ataku (`_AI_Attack`, `_AI_QuickAttack`,
  `_AI_PowerAttack`, `_AI_PierceAttack`, `_AI_SimpleWhirl`, `_AI_GetUpAttack`).
- Nasze dawne dodatki usunięte w Fix 395, bo nie ma ich w grze: spowolnienie ostrza w ciele do 30% (worek
  treningowy), impuls 450 cm/s i obrót do 70°.

### Śmierć jako szmaciana lalka (`ZS_RagDollDead`, 0x1001c4a0)

Na nagraniu z PC zabity ork leci do tyłu wzdłuż ciosu i w ciągu około sekundy rozkłada się na ziemi. W grze robi to
`ZS_RagDollDead`:

- `PSCharacterMovement::SetMovementMode(0xe)`: ciało przechodzi w fizykę PhysX (ruch 14).
- Gdy jest ostatni zadający cios (`GetLastInflictor`): `PSAnimation::AddForceAtPos(siła, pozycja)`. Siła to oś
  „do przodu” macierzy broni zadającego (wiersz +0x20 pozy) razy wielkość, przyłożona w pozycji zadającego.
  Wielkość według `gEUseType` broni: 4 → 7000 (`0x10107748`), 7 → 10000 (`0x1010774c`), inne → 15000 (`0x10107750`).
- Inne gałęzie: gatunki 3 i 1 osobno; magia obszarowa: siła 80000 ze spadkiem 1 − d/500, co najmniej 0,2.
- `SetTimeScale(0.35)`, gdy tryb ruchu to 7. Potem `ZS_RagDollDead_Loop`.

W porcie (`World::ragdoll`, przywrócone dla nowego systemu walki w Fix 420) nie ma PhysX. Ciało to cząstki w
węzłach szkieletu, w przestrzeni modelu (model zostaje tam, gdzie postać padła):

- kości trzymają długość (Verlet, 8 przebiegów więzów na krok ≤ 1/60 s);
- węzły-bracia są połączone sztywno (barki, biodra); miękkie połączenie z dziadkiem (0,25) usztywnia stawy;
- grawitacja, ziemia pod każdą cząstką (`groundHeight` co 0,1 s) z tarciem;
- poza odbudowywana z cząstek: węzeł obrócony tak, żeby jego dzieci leżały przy swoich cząstkach;
- spoczynek po 0,5 s ruchu poniżej 2 cm/s albo po 6 s.
- zmiana czasu kroku przelicza prędkość cząstek; podczas pauzy zachowana jest ostatnia poza.

Zgadywane: prędkość ciosu zabójczego ×1,5, ograniczona do 80–160 cm/s dla całego ciała, lokalnie do 80 cm/s więcej
i 60 cm/s w górę w promieniu 90 cm od trafienia. Ogłuszeni nie stają się lalką. Brak ograniczeń kątów w stawach.

Fix 1218 (nasze, zgadywane): gra kładzie ciało przez `eCVisualAnimation_PS::SetRagDollEnabled` (Engine.dll 0x100323f0)
→ `EMotionFX::eCNovodexPhysicsController` (0x1003d120) z ustawień fizyki aktora – tego port nie czyta. Podparcie cząstki:
powierzchnia pod nią (także wyższa – stół, stopień) albo niższa do 250 cm; powierzchnia nad cząstką (cząstka w obiekcie)
i spadek głębszy niż 250 cm są odrzucane. Obrót węzła z dwojga dzieci o największym kącie (sin ≥ 0,2), inaczej ze
średniego kierunku. Log `ragdoll: … keeps its supporting floor of node …` podaje węzeł i odległość od niego.
Log: `ragdoll: … pushed up to N cm/s …`, `ragdoll: … at rest after T s (moved up to D cm)`.

### Pchnięcie ostrzem i obrót barku (Fix 397, nasze, zgadywane)

Wzór od użytkownika z gry na PC: bohater uderzając mieczem przesuwa przeciwnika ostrzem, a trafiony obraca się w
barkach o około 45°. Nie jest to odczytane z DLL (tam trafiony dostaje tylko ruch zachwiania z `_AI_Stumble`).

- **Gdzie trafia (nagranie z PC):** cięcia poziome i ukośne przez pierś i bark orka, na wysokości barków.
- **Pchnięcie przy trafieniu:** w kierunku ruchu ostrza zmieszanym pół na pół z kierunkiem od bohatera, czyli od
  miejsca trafienia. Prędkość to 30% prędkości ostrza, ograniczona do 250–480 cm/s (Fix 398; wcześniej 180–380).
  Wygasa ze stałą 0,1 s, co daje 25–48 cm, około pół kroku jak na PC (mechanizm `impX/impZ`, ściany zatrzymują).
- **Odchylenie torsu (Fix 398):** najniższy węzeł kręgosłupa pochyla górę ciała o 15° w stronę pchnięcia, z tym
  samym przebiegiem w czasie co obrót.
- **Cios zabójczy:** po nim szmaciana lalka (wyżej).
- **Ciągnięcie:** przez 0,25 s, dopóki ostrze jest w ciele (`bladeMeets`), ciało przesuwa się o 60% drogi ostrza w
  tym kierunku.
- **Obrót barku (`World::turnShoulders`):** węzły kręgosłupa (nazwy z `spine`) obracają się wokół osi pionowej,
  razem 45°, podzielone między węzły od korzenia w górę. Każdy obraca wszystko, co pod nim wisi: tors, ręce, głowę,
  broń. Obrót narasta przez 0,07 s, trzyma do 0,15 s i znika do 0,6 s. Kierunek wynika z tego, jak ostrze minęło
  środek ciała (moment siły), a bez miejsca trafienia z końcówki animacji ciosu (`_L`).
- **Ruch zachwiania** (`StumbleL/R`) gra dalej pod spodem.
- **Log:** `blade pushes … N cm/s (blade M cm/s) …, shoulders turned 45 deg left/right` i raz na postać
  `shoulders of …: K spine nodes`.


## Nowy silnik walki (`src/combat`, Fix 401)

Biblioteka `g3combat` w czystym C++, bez Tempesta i Vulkana. Świat, fizyka, animacje i HUD wchodzą przez interfejsy.

| Plik | Co robi |
|---|---|
| `types.h` | `Action`, `State`, `Outcome`, `Reel`, wektor |
| `data.h` | `FighterData`, `WeaponData`, `MoveData`/`MoveSet`, `Tuning` |
| `interfaces.h` | `ICombatWorldQuery`, `IPhysicsBody`, `IAnimationDriver`, `ICombatEvents`, `IHudCombatState`, `ICombatBrain` |
| `resources.*` | HP i wytrzymałość: koszty, odnawianie, flaga zmian dla HUD |
| `input_buffer.h` | kolejka dotknięć (do 4, świeże przez `inputBuffer` s), trzymanie parady |
| `hit_detection.*` | kapsuła, zasięg i łuk, przeciągnięcie ostrza (odległość odcinek–odcinek, 4–64 podkroki) |
| `damage.*` | obrażenia (`heroBlow`, `afterProtection`, `blowByMove`, `creatureBlowOnPerson`), zatoczenie (`hitStrength` → `reelOf`), PD (`killXp`), `CanParade` |
| `combat_system.*` | maszyna stanów, ruch ciosu i odrzutu, rozpychanie ciał, rozstrzyganie trafień, dane HUD |

Kolejność rozstrzygania trafienia:

1. Odskok w oknie `dodgeFrom`–`dodgeTo`: brak trafienia.
2. Parada i napastnik w polu widzenia (`CanParade`, ±90°):
   - pierwsze `parryWindow` s: parowanie, napastnik się zatacza (Quick), obrońca ma okno kontry `counterWindow` (cios bez zamachu i bez kosztu);
   - później: blok, koszt `costBlockHit`, obrażenia × `blockDamageFactor` (0, bo w grze parada zatrzymuje cios), odepchnięcie `ParadeStumble`;
   - za mało wytrzymałości: parada przebita, pełne obrażenia i co najmniej zatoczenie.
3. Trafienie: obrażenia według wzorów gry, zatoczenie Quick/Stumble/SitDown według `OnHit`, odrzut wzdłuż ciosu na długość ruchu (`moveLength` × `reelCarryScale`).
4. HP ≤ 0: `Dead` (`Fall`, potem `Dead` w pętli), `onDeath`, a gdy zabił bohater, to `onEnemyKilled(ofiara, killXp)`.

Gdzie podpiąć dane:

| Źródło | Dokąd |
|---|---|
| `.tple` (szablony) | `FighterData`: poziom, siła, ochrony, HP, gatunek, `CanParade`, tarcza; `WeaponData`: obrażenia, typ obrażeń, typ użycia |
| `.xact` (aktor) | kapsuła ciała (`radius`, `height`), kość/slot broni → `IAnimationDriver::weaponSegment`; z modelu broni `bladeFrom`/`bladeTo` |
| `.xmot` (ruchy) | `MoveData`: czas, `moveLength` (przesunięcie korzenia), strona `_L`/`_R`, okno trafienia `hitFrom`–`hitTo`; zestaw `MoveSet` z nazw ruchów (`_Raise_`, `_Hit_`, `_Parade_`, `Stumble`, `SitDown`, `Fall`, `Dead`) |
| `stringtable.ini` | `FighterData::title` (nazwa nad paskiem HP) |
| HUD | `CombatSystem::hud()` / `publish(IHudCombatState&)`, zmiany przez `onResourcesChanged` |
| fizyka (obecne kolizje `World` albo Jolt) | `IPhysicsBody::moveAndSlide` (ślizg po ścianach i stopniach), `ICombatWorldQuery::raycast`/`groundHeight` |

Wartości zgadywane (`Tuning`): koszty wytrzymałości (cios 8, silny 16, szybki 5, blok 10, parowanie 4, odskok 12),
odnawianie (18/s po 0,8 s, przy paradzie 25%), okno parowania 0,2 s, okno kontry 0,6 s, okno odskoku 5–45% ruchu,
odległość odskoku 150 cm (bez ruchu), bufor wejścia 0,35 s, przerwanie
powrotu po 40%, łuk trafienia ±75°, domyślne czasy stanów bez animacji (zamach 0,3 s, cios 0,45 s, powrót 0,3 s).
Do zastąpienia odczytem z `Script_Game.dll` / `Game.dll` (`gCCombatSystem_PS`, `gCCharacterMovement_PS`).

Test na komputerze: `combat_check` (cel CMake poza Androidem).

### Podpięcie do gry (`src/fight.cpp`, Fix 403–405)

- **Ruchy:** `World::fightMoves(rodzaj, …)` przypisuje bezpośrednio klipy `.xmot` z `.pak`: ataki mieczem (`attack_*`, `powerattack_*`, `quickattack{r,l}_*`), parowanie (`parade_begin`, `move_stand`, `paradestumblel_hit`), otrzymanie ciosu (`quickstumble_hit`, `stumble{l,r}_hit`) i unik (`jumpback`, `jump_back`, `backstep`, `sidestep`, `dodge`, `evade`, `jumpb`). Ataki są rozróżniane na zamach/trafienie/powrót i kombinację przód/lewo/prawo; zestawy są ładowane dla bohatera, ludzi, orków i stworzeń. Przy uruchomieniu log pokazuje konkretne wybrane nazwy plików albo brak klipu. Broń ruchów to ta, którą ma zwykły cios (ludzie `1h`, orkowie zwykle `2h`). Gdy PAK nie zawiera uniku, zachowuje się ruch ciała (150 cm). Przy zapasowym wykrywaniu zasięgiem okno trafienia to 15–85% ruchu ciosu (zgadywane).
- **Seria bohatera:** każde dotknięcie ataku zamawia jeden cios, najwyżej trzy w serii; w trakcie ciosu można zapamiętać pozostałe. Kolejny zaczyna się po zakończeniu bieżącego uderzenia albo podczas powrotu, a każde uderzenie ponownie sprawdza kontakt i paradę. Parowanie z zatoczeniem, powalenie lub schowanie broni usuwa zapamiętane ciosy. Log wskazuje numer ciosu i klip, a `fight motions` nazwy znalezionych plików. Buforowanie i przejścia stanowią przybliżenie portu, nie odczyt reguł oryginału.
- **Ciała:** NPC przesuwa się przez `stepNpc` (ściany, stopnie, bohater), a bohater promieniami na wysokości kolan i piersi z poślizgiem wzdłuż ściany. Wysokość nóg pochodzi z `groundHeight`.
- **Animacje:** NPC dostaje `fClip`/`fRate`/`fLoop`, a odtwarza je `fightNpcMotion`. Bohater dostaje `HeroAnim::fightClip`, który ma pierwszeństwo w `animateHero`. Gdy walka nie gra ruchu, NPC biegnie (`run`) albo stoi z bronią (`stand2`).
- **Powalenie i wstawanie:** dobierana jest para `SitKnockDown` i `Stand` dla tej samej broni. Jeśli brakuje jednego z ruchów, zamiast wstawania z nieosiągniętej pozy używane jest zatoczenie. Kolejne trafienia nie przerywają wstawania (przybliżenie portu). Log podaje wybrane nazwy i numery ruchów.
- **Skrypty `Kill` i `knocked`:** to oddzielne akcje. `Kill` przerywa powalenie, ustawia śmierć i nie wskrzesza bohatera ani nie przywraca mu HP; martwej postaci nie można powalić. `knocked` nie zeruje HP ani nie oznacza śmierci, tylko odtwarza upadek, pięć sekund leżenia i wstawanie. Działa na bohaterze, NPC, orkach i stworzeniach; walczący używają pary klipów z `MoveSet`, a pozostałe postacie używają swoich klipów gatunku z `.pak`. Tymczasowe wskrzeszenie bohatera po zwykłej śmierci w walce pozostaje osobnym uproszczeniem portu.
- **Okrzyki:** trafienie i śmierć używają kluczy `AARGH_00..02`, `DOWN` i `DEAD` (dokładnie: rozdział „Głos i dźwięki bohatera”), a przy znalezieniu przeciwnika ork używa `DIEENEMY` (wybór przybliżony). Głos pochodzi z właściwości `Voice` szablonu; log podaje klucz lub brak głosu.
- **Kto z kim:** drużyna 0 to bohater, sprzymierzeńcy i milicja, drużyna 1 to wrogowie (`hostile`), drużyna 2 to postronni (`kBystanders`). Do walki wchodzą wrogowie i przyjaciele do 25 m od bohatera, a przy wyciągniętej broni każdy do 9 m. Wychodzą powyżej 30 m albo po śmierci.
- **SI (`FightImpl::Brain`, zgadywana):**
  - w zasięgu uderza od razu: przerwa 0,35–1,25 s, krótsza dla lepszych; 15% silny cios, 15% szybki;
  - na nadchodzący cios: parada z szansą 35% + 15% × poziom walki albo odskok (8%, stworzenia bez parady 18%);
  - paradę trzyma, dopóki cios nadchodzi (co najmniej 0,35 s).
- **Bohater:**
  - wejście z viewer: cios, parada (przytrzymanie), odskok pod przyciskiem skoku z bronią w ręku;
  - wartości: poziom, siła, ochrona pancerza, obrażenia broni, poziom walki z `Perk_1H_2/3`;
  - HP i wytrzymałość wracają do `stats`, PD do `giveXp`.

## Nastawienie i muzyka (`GetAttitude.cpp`, `HandleMusicSituation`; Fix 406–409)

`GetAttitude` (0x1000e3b0) zwraca `gEAttitude` (0 None, 1 Friendly, 2 Neutral, 3 Angry, 4 Hostile, 5 Predator, 6 Panic). Kolejność:

1. Postać bez danych albo sam gracz jako „self”: 0.
2. NPC typu 3: nastawienie drugiego do gracza; członek drużyny ma nastawienie przywódcy (przywódca = self → 1).
3. `AIMode 4` z celem = drugi → 6.
4. `GetOutlawAttitude` (0x1000e900), potem `GetRevolutionAttitude` (0x1000ea50).
5. Ta sama drużyna (przywódca drugiego = self albo przywódca self = drugi) → **1 Friendly**. Dlatego towarzysze nigdy nie atakują bohatera.
6. Drugi to gracz: `GetAttitudeToPlayer` (0x1000ef00). Inni: `GetPoliticalAttitude` (0x1000f620), a gdy 0, to `GetSpeciesAttitude` (0x1000fbc0).

`GetPoliticalAttitude` (`gEPoliticalAlignment`: 1 Orc, 2 Nrd, 3 Reb, 4 Mid, 5 Ass, 6 Nom, 7 Out, 8 Slave, 9 Pirate; z enklawy, inaczej z NPC):

| Self | Hostile (4) | Neutral (2) | Friendly (1) |
|---|---|---|---|
| 2 Nordmarczyk | 3, 4, 6, 8 | 1, 5, 7 | 2, 9 |
| 3 Rebeliant | 2, 4, 6 | 1, 5, 7 | 3, 8, 9 |
| 4 | wszyscy poza 4, 9 | – | 4, 9 |

Pirat (9) wobec 7 → 2, wobec 9 → 1, wobec innych bierze nastawienie enklawy. Asasyn (5) wobec orka zależy od rozdziału (rozdział 2 → 4, inaczej 1). **Rebelianci i orkowie są dla siebie neutralni.** Wrogami stają się przez `GetRevolutionAttitude`:

- enklawa w statusie 1 (rewolucja) z `PropertyRevolution`;
- enklawa przełączona (`PropertySwitched`);
- najazd (`PropertyRaid`).

Tak działa początkowa walka w Ardei: enklawa Ardei w rewolucji, orkowie najazdu przeciw mieszkańcom, bohaterowi i jego drużynie. Po zwycięstwie enklawa przechodzi w status 2.

W porcie:

| Rola | Drużyna |
|---|---|
| bohater, sprzymierzeńcy, milicja | 0 |
| wrogowie (`hostile`) | 1 |
| postronni | 2 |

Najazd na Ardeę to `raiders` i `militia`. Walczy cała wioska do 90 m od bohatera, a strony szukają się na 30 m (nasze odległości). Towarzysz (idzie z bohaterem albo jest przyjacielem z Ardei do końca najazdu) atakuje orków do 15 m. To życzenie gracza, nie zasada gry, w której tak dzieje się tylko w rewolucji lub najeździe.

Towarzysze atakują też wrogie stworzenia i nieumarłych do 20 m, również przerywając podróż fabularną; po walce wracają do wykonywanego ruchu. W czasie najazdu pierwszeństwo ma przypisany ork, a potwór jest wybierany, gdy brak dostępnego celu z rajdu. Spokojne zwierzęta, powaleni i martwi nie są wybierani; osobne piętra są pomijane. Zasięg i wykrywanie według aktualnej wrogości są przybliżeniem portu, bez potwierdzenia identycznego zachowania oryginału. Działa to w obszarze aktywnej symulacji walki wokół bohatera.

Log z telefonu: 16 orków najazdu, 8 niewolników, Hamlar, Gorn, Diego i Milten dołączyli; po jednym orku
i niewolniku nie zapisano ciosu. Lester dołączał, lecz nie miał celu w pokazanym fragmencie. Sam log portu
nie dowodzi, że jest to pełny skład PC. Od Fix 430 `raid roster` podaje początkowe role, pozycje i wyłączone sektory,
a `fight: ... goes for ...` wskazuje faktycznie wybrany cel. Role i odległości są nadal przybliżeniem.

Od Fix 429 wybór celu ogranicza różnicę wysokości do większej z wartości 180 cm albo 40% odległości poziomej:
to **przybliżenie** pozwalające szukać celu na zboczu, nie odczyt nawigacji z gry. Zastępczy cios według zasięgu
wymaga także pionowego przecięcia wysokości ciał; znane ostrze nadal jest sprawdzane względem kapsuły.
`fight: ... ignores ... target candidates on another level` oznacza odrzucone cele.

Fix 428 usuwa przenoszenie postaci na najwyższe podłoże: może ono być dachem lub gruntem nad jaskinią.
Przy znanej podłodze ruch i rozpychanie odrzucają kroki bez podłoża lub w dół o ponad 80 cm; brak wczytanej kolizji
pod bieżącą pozycją nie blokuje ruchu. Wątpliwe pozycje są zapisywane jako `ground check: ...; no relocation`.
Postaci już utkniętej w zapisie mechanizm nie przenosi na powierzchnię; objazd odbywa się normalnym krokiem.

`HandleMusicSituation` (0x100b4070), tylko dla gracza i przy zamkniętym menu:

1. `AIMode 9` → sytuacja `"dead"`; zadanie `PS_Ghost` → `"soultravel"`.
2. Każdy NPC w promieniu √`0x10107648` = √9e6 = **30 m**:
   - z enklawy w statusie 1 → `TriggerRevolution` i koniec;
   - w statusie 2, jeszcze niegrany (`PropertyMusicPlayed`) → `TriggerVictory` raz i koniec;
   - w walce (`AIMode 3`) z celem = gracz albo członek jego drużyny → walka; dla Rhobara, Zubena, Kana, Xardasa i smoka → `TriggerShowdown`.
3. Na końcu: walka → `TriggerFight`, inaczej `TriggerExplore`.

W porcie (od Fix 568) wywołania idą do sekwencera muzyki (`src/music.cpp`, opis w `docs/formats.md`, „Muzyka”):
`triggerFight` / `triggerShowdown` / `triggerRevolution` / `triggerVictory` / `triggerSituation("dead")` /
`triggerExplore` co klatkę; sekwencer sam pomija wyzwalacz, gdy stan już pasuje. Walka zaczyna się od razu (czas 0)
fragmentem `<lokacja>_fight_<pora>_<wariant>`; powrót do eksploracji przy najbliższym wyjściu fragmentu, z przejściem.
Zwycięstwo: przy uwolnieniu miasta z historii portu (nie ze statusu enklawy 2 – nasze). Bez `g3.mul` – stare kawałki
z `Ambience` jak wcześniej.

## Jakość walki wręcz (Fix 410–414, nasze, zgadywane)

Wszystkie wartości poniżej są **nasze, zgadywane** pod ekran dotykowy (`combat::Tuning`, `src/combat/data.h`). Gra na PC
ich nie ma w tej postaci: celuje kursorem i kamerą, nie limituje atakujących. Do zastąpienia, jeśli znajdą się
w `Script_Game.dll` / `Game.dll`.

- **Soft lock (`targeting.h/.cpp`, `CombatSystem::softLock`)**:
  - Cel gracza jest wybierany w stożku ±60° (`softLockArc` 1.05 rad) do 450 cm od powierzchni ciała (`softLockRange`).
  - Ocena: odległość/zasięg + 0,7·kąt/stożek; obecny cel ma bonus `softLockStick` 0,35 i ×1,3 zasięgu i kąta; wrogowie dostają bonus 0,5.
  - Cel jest wybierany przy każdym ciosie oraz w stanie Idle i Block.
  - Gdy nikogo nie ma w stożku, zostaje dotychczasowy cel (≤ 9 m), a jeśli go nie ma, najbliższy z tych, którzy walczą z graczem.
  - Przyjaciele (ta sama drużyna) nigdy nie są celem.
- **Obrót**: w czasie zamachu i przez pierwsze 35% fazy trafienia (`turnUntil`) postać obraca się do celu z prędkością 9 rad/s (`turnRate`), ale tylko wtedy, gdy cel jest w stożku. Kontratak po parowaniu obraca od razu.
- **Spójność HUD z obrażeniami**:
  - Cios gracza (bez `cleave`) trafia cel, gdy ostrze go dotknie; bez danych ostrza wystarcza zasięg. W przeciwnym razie trafia pierwsze napotkane ciało, które od tej chwili staje się celem.
  - Pasek u góry ekranu (`hud().target`) pokazuje właśnie ten cel.
  - Postronny dostaje pasek dopiero wtedy, gdy walka go dotknie.
- **Zmęczenie**:
  - Cios przy SP poniżej kosztu, ale ≥ `minStaminaToAct`, nadal wychodzi, tylko wolniej (`tiredRate` 0,75) i słabiej (`tiredDamage` 0,6).
  - Unik wymaga pełnego kosztu.
  - (Do Fix 884: w postawie bez akcji regeneracja SP ×1,6, przy bloku ×0,25 – nasze; teraz bez mnożników, jak w `OnTick`.)
- **Parowanie**:
  - Okno parowania to pierwsze 0,2 s podniesienia bloku.
  - Udane parowanie wybija atakującego potknięciem `parryReel` (Stumble, mocniejszym niż szybkie) i daje parującemu okno kontry 0,6 s.
  - Zwykły blok: obrażenia ×0 (jak w skryptach), koszt 10 SP. Przy braku SP blok pęka.
- **Przerywanie (poise)**:
  - Trafienie w czasie zamachu zawsze przerywa cios (co najmniej szybkie potknięcie).
  - Od Fix 427 także lekkie trafienie w fazie uderzenia przerywa cios. Wcześniejszy wyjątek portu można przywrócić
    przez `poiseInStrike`, lecz nie wynika on z odczytanej logiki gry.
- **Żetony ataku (`attack_tokens.h/.cpp`)**:
  - Na jeden cel uderza naraz dowolnie wielu NPC (`attackTokens` = 1000, Fix 1034: skrypty gry nie mają takiego limitu, nagranie PC z Ardei pokazuje kilku orków bijących bohatera naraz; wcześniej 2 – nasze). Żetony zostają tylko dla zasięgu pościgu za bramą (`tokenApproachRange`).
  - Pierwszeństwo: kto jest w trakcie ciosu, potem ci, którzy najdawniej atakowali; przy równej kolejności
    dotychczasowi posiadacze i najbliżsi. To przybliżenie portu, bez ustalonego odpowiednika w grze (Fix 436).
  - Bez żetonu NPC nie zadaje ciosu, a blok i unik nadal może. Trzyma się `circleGap` 140 cm dalej niż zasięg i obchodzi cel bokiem (150 cm/s, przy przeszkodzie zmienia kierunek).
- **Ciasne miejsca**:
  - Kapsuły trzymają odstęp promień+promień+6 cm (`separationMargin`).
  - NPC, który biegnie do celu i przez 0,5 s nie robi postępu, obchodzi przeszkodę (`startDetour`) normalnym krokiem, bez teleportu.
- **Hitstop**:
  - Obie postacie zamierają na 0,06 s przy trafieniu, 0,05 s przy bloku, 0,10 s przy parowaniu i 0,12 s przy zabiciu.
  - Animacja stoi w miejscu (`IAnimationDriver::hold`): bohater `fightHold`, NPC `fHold`. Dotknięcia czekają w buforze.
- **Zdarzenia**:
  - `onHit`, `onBlocked`, `onParried`, `onStagger`, `onKill` (cios zabijający, każdy zabójca), `onTargetChanged`, `onHitstop`.
  - Do tego dotychczasowe `onDodged`, `onGuardBroken`, `onDeath`, `onEnemyKilled` (XP).

## Pchnięcie ciosem i dane fizyki (Fix 415–418)

**Czego gra nie robi.** Według `Script_Game.dll` żywy trafiony dostaje ruch zachwiania (`_AI_Stumble`, droga z
nazwy animacji, `CalcAniVelocity`). Siła działa na zabitego (`ZS_RagDollDead`). Dodatkowe pchnięcie żywych opisane
poniżej jest **nasze, zgadywane**. Fix 427 je wyłączył, a Fix 490 włączył z powrotem na prośbę gracza
(`Tuning::livingHitImpulse = true`; `false` zostawia tylko ruch zachwiania jak w grze). Animacja zachwiania nadal
przesuwa postać. `Tuning::hitImpulse` steruje także przybliżonym impulsem zabijającego ciosu.
Skala odrzutu orka 0,35, tempo cofania i hitstop nadal są przybliżeniami portu.
Przesłana wersja `Script_Game.dll`: `AssessHit` (0x1002b580) przerywa ruch i wybiera zachwianie, z wyjątkiem
trafionego w `SprintAttack`; `ZS_RagDollDead` (0x1001c4a0) wywołuje `AddForceAtPos`. Port nie obsługuje jeszcze
wszystkich tych wyjątków ani fizyki PhysX.

- **Impuls (`src/combat/impulse.h/.cpp`, `hitImpulse`)**:
  - Kierunek: od atakującego, w 30% zgięty bokiem według strony ciosu (`_L` rzuca w prawo atakującego, `_R` w lewo).
  - Pęd: 200 cm/s × 80 kg, mnożony przez rodzaj ciosu (silny ×1,6, szybki ×0,6), wynik (blok ×0,45, przebity blok ×1,3, zabicie ×1,4) i siłę: `0,8 + 0,004·STR` w granicach 0,8–1,4. Do tego √(masa atakującego / 80).
  - Prędkość = pęd / masa celu, × (1 − stabilność) × (1 − 0,5·ochrona obuchowa%). Poniżej 30 cm/s impuls zanika, maksimum to 350 cm/s.
- **Wektor odrzutu i wspólny krok ruchu (Fix 490, `CombatSystem::physicsStep` + `commitMove`)**:
  - Trafienie: `knockbackVel = kierunek × prędkość` z `hitImpulse` (masa, stabilność, ochrona obuchowa celu).
  - Stały krok fizyki walki 1/60 s (`Tuning::fixedStep`, najwyżej 5 kroków na klatkę): `knockbackVel·dt` trafia do
    kroku klatki (`moveAcc`), potem wygasa `exp(−dt/0,11 s)` (tarcie stóp, powrót do równowagi). Poniżej 5 cm/s
    ciało stoi; 200 cm/s daje razem około 22 cm.
  - Raz na klatkę ruch postaci (ruch ciosu albo zachwiania, `carry`) i odrzut idą **jednym** `moveAndSlide`:
    `(ruch + odrzut)·dt`. Dla NPC to `World::slideNpc`: prosto, z rzutem na ściany (raycast na wysokości kolan i piersi), na
    ciała innych NPC i bohatera, bez wejścia na stół czy skrzynię i bez zejścia z krawędzi. Dawniej `stepNpc`
    przy przeszkodzie skręcał chodem o 40° albo 80°.
  - Gdy świat przepuści mniej niż 60% kroku, z odrzutu odpada część skierowana w ścianę (zostaje ślizg wzdłuż niej),
    a od 150 cm/s jest zdarzenie `onWallImpact`.
  - W czasie hitstopu pchnięcie czeka, a startuje po nim.
- **Ciała między sobą (`separate`, `shareMomentum`)**:
  - Kapsuły rozpychane w stosunku mas (lżejszy ustępuje bardziej).
  - Jeśli jedno stoi przy ścianie, resztę bierze drugie.
  - Pchnięty, który wpada na innego, oddaje mu część pędu (zderzenie niesprężyste wzdłuż normalnej).
- **Parowanie i blok**: dodatkowy odrzut atakującego i impuls obrońcy działają tylko z `livingHitImpulse`;
  ruchy zachwiania pozostają aktywne bez nich.
- **Zdarzenia**:
  - `HitEvent` niesie `point` (punkt ostrza przy kontakcie albo zapasowo powierzchnia kapsuły od strony ciosu), `normal` i `impulse`.
  - Doszły `onImpulse` i `onWallImpact`.
  - Przy zabiciu `impulse` jest policzony dla szmacianej lalki, ale ciało martwego nie jest tu przesuwane.
- **Adaptery danych (`src/combat/game_data.h/.cpp`, `CombatDataAssembler`)**:

  | Archiwum | Interfejs | Stan |
  |---|---|---|
  | `_compiledPhysic.pak` | `IPhysicShapeSource` | **nie rozkodowane**. `main.cpp` wypisuje w logu, ile i jakich plików zawiera (same końcówki nazw). Kapsuły zostają z portu. Nazwy z `Engine.dll`: `eCCollisionShape_PS.ShapeType` (`eECollisionShapeType_Box/TriMesh/ConvexHull/None/Plane/Capsule/Sphere/Point`), grupy `eEShapeGroup_*` (`Movement`, `MeleeWeapon`, `ParadeSphere`, `Shield` …). Wartości liczbowe wyliczeń nie są odczytane. |
  | `Projects_compiled.*` / `.tple` | `ITemplateSource` | `eCRigidBody_PS.TotalMass` czytane przez bloki właściwości (`g3::templateFloat`). Bez niej masa z objętości kapsuły względem 80 kg / r 40 / h 180 (zgadywane). Inne nazwy klasy: `LinearDamping`, `AngularDamping`, `CenterOfMass`, `PhysicMaterial` (jeszcze nieużywane). |
  | `_compiledMesh.pak` | `IMeshSource` | Granice `.xcmsh` broni (`g3::loadMesh`). Bez `eCStrip_PS` ostrze to dalsze 70% najdłuższego boku, zgadywane. Służy do kontaktu; wstępny zasięg zostaje skryptowy (`GetAttackRange`). |
  | `_compiledAnimation.pak` | `IMotionSource` | `MoveSet` buduje już `World` z `.xmot`. Otwarte jest okno szkodliwe ciosu (`hitFrom/hitTo`), którego nie ma w czytanych częściach. |

- **Log**:
  - `fight: physics of X: capsule r R h H (port), mass M kg (template TotalMass | capsule volume, guessed)`;
  - `fight: X reaction carries N cm over T ms (animation|fallback; scale S)` — droga z nazwy ruchu albo zapasowe 40 cm;
  - `fight: X pushed N cm/s (hit|blocked|guard broken|parry recoil, mass M kg)`;
  - `fight: push of X over after D cm`;
  - `fight: X thrown against the world at N cm/s`;
  - `fight: blade of … from its bounds: L cm`;
  - `_compiledPhysic.pak: N files: …`.

### Kontakt widocznej broni (Fix 426)

- Punkt mocowania broni i obrót postaci są takie jak przy rysowaniu. Odcinek jest przeciągany między klatkami
  przeciw kapsule ciała; odległość i łuk są nadal wstępnym filtrem. Trafienie sprawdzane jest przez całą fazę ciosu.
- Końce odcinka pochodzą z `OffsetLeft` i `OffsetRight` szablonu, używanych przez efekt śladu. Ich użycie jako
  ostrza jest **przybliżeniem**, nie odczytem kształtu broni z PhysX. Gdy brak obu końców, dalsze 70% najdłuższej
  osi granic modelu to **zgadywane** ostrze. Promień ostrza 4 cm i kapsuły ciał także są przybliżone.
- Bez modelu, slotu lub danych ostrza zostaje wcześniejsze trafianie według zasięgu i łuku. Wybrany cel ma
  pierwszeństwo tylko gdy faktycznie dotyka go ostrze; inaczej cios może trafić inną napotkaną postać.
- Od Fix 437 kontakt nie przerywa już ciosu natychmiastowym powrotem: ruch trwa do końca albo przerwania przez
  trafienie lub paradę. Nie jest to symulacja zderzenia broni z siatką. Działa zachwianie; zgadywane dodatkowe
  odepchnięcie żywych jest domyślnie wyłączone od Fix 427.
  Hitstop zatrzymuje również mieszanie animacji. Nie gwarantuje to braku przenikania siatek przy każdej pozie.
- Log `fight: blade of …` podaje źródło ostrza lub zasięg zastępczy, a `fight: contact … animated blade` /
  `reach fallback` rozróżnia sposób wykrycia trafienia, bloku i parowania.
- **Synchronizacja portu (Fix 431–432):** przy znanym ostrzu i ruchu ciosu kolizja czeka, aż obliczona poza
  pochodzi z nowo wybranego ruchu; nie używa jeszcze pozy zamachu. Ostatnia dostępna poza ciosu jest sprawdzana
  przed przejściem do powrotu lub następnego ciosu. Log `fight: … waits for strike pose before blade contact`
  oznacza oczekiwanie na tę pozę. Nie zmienia to przybliżeń kształtu broni, reakcji ani sposobu zakończenia ciosu.
- **Game.dll:** `gCTouchDamage_PS::CanBeActivatedNow` (`0x100692f0`) sprawdza m.in. wyłączenie obrażeń,
  warunki bazowego wyzwalacza i obecność właściwości obrażeń. `TriggerTarget` (`0x100693b0`) wywołuje funkcję
  skryptową po kontakcie, a `OnUntouch` (`0x10069390`) może usuwać cel z listy wyzwolonych, zależnie od
  `ResetOnUntouch`. Same te funkcje nie ustalają kształtu kolizji broni ani momentu zakończenia animacji.

### Podłoże i dostępność walki (Fix 433–436)

- Korekta zagłębionego uczestnika najazdu działa tylko przed jego pierwszą pozą, w pobliżu bohatera, bez pobliskiej
  podłogi pod postacią i gdy powierzchnia nad nią leży blisko wysokości bohatera. To **przybliżenie**; postacie
  już widoczne nie są przenoszone, a postacie na innych poziomach nie powinny być podnoszone na powierzchnię.
- Przy braku pobliskiego podłoża ragdoll ustępuje animacji upadku. Przy znanym podłożu nagła zmiana wysokości
  podparcia o ponad 80 cm jest odrzucana; podparcie może pozostać nad krawędzią, więc nie jest to PhysX.
  Log `ragdoll: … keeps its supporting floor` podaje różnicę wysokości.
- Nieudana ścieżka czeka przed ponownym planowaniem; daje to innym postaciom dostęp do ograniczonej liczby obliczeń.
  Wybór bieżącego celu dostaje premię 20% odległości, aby NPC nie zmieniał go co klatkę. To **przybliżenie**.
- `fight: hero hit again … during stagger` oznacza kolejne trafienie, nie samoczynną animację. W `god` obrażenia są
  wyłączone, ale trafienia i reakcje pozostają aktywne.

### Wybór ruchów i koniec najazdu (Fix 438–440)

- Przy `AIMode` NPC walczący wręcz z bohaterem korzysta z punktacji `SelectCombatMove` (`0x1004ec30`,
  `0x100057d0`, wybór `0x100063c0`): dostępny zwykły, mocny i szybki atak lub parada zależnie od sytuacji.
  Log `fight: SelectCombatMove: … chose …` podaje numer, odległość i próg błędu. Dotychczasowe żetony ataku
  i odstępy decyzji pozostają **przybliżeniem**, podobnie jak wykrywanie zagrożenia i grupowanie zachwiań.
  Nie zaimplementowano jeszcze `CanHit` z zegarem gry, wszystkich punktowanych ruchów, łuczników NPC,
  magii, linii wzroku ani pełnej SI dla walk między NPC; te przypadki zachowują dotychczasowe zachowanie.
- Skok używa już wczytanego ruchu `jump_stand` dla aktualnej postawy lub zapasowego bez broni. Poza walką przycisk
  skoku działa także z dobytą bronią; podczas walki oznacza dotychczasowy odskok. Log podaje klip i czas skoku.
  Czas lotu i tempo animacji pozostają przybliżeniami portu.
- Reakcja na silne trafienie najpierw szuka osobnej pary `SitKnockDown`. Gdy brakuje jej dla używanej postawy, używa
  klipów `LieKnockDown` (upadek, leżenie i wstawanie) jako wyraźnie logowanego przybliżenia; postać nie podnosi się
  natychmiast, lecz odtwarza krótką pętlę leżenia.
- Wyzwolenie Ardei jest sprawdzane przed pozostałymi zdarzeniami fabuły, by wcześniejsze rozpoczęcie rozmowy nie
  pominęło komunikatu i muzyki. Wczytanie przywraca stan wyzwolenia z tego zapisu, a nowa gra go zeruje.
  Pokonani napastnicy liczą się również po wyłączeniu sektora; wyłączeni i żywi nie są liczeni. `story: Ardea freed`
  i `music of the victory` wskazują wykonanie albo przyczynę braku muzyki.

### Powalenie po prowokacji (Fix 445)

- Zwykły cios bohatera w pokojowego człowieka nie może zredukować jego zdrowia poniżej 1 i wymusza reakcję
  powalenia. Po pierwszym trafieniu taka postać pozostaje nieśmiercionośna wobec ataków bohatera także po tym,
  jak zacznie się bronić.
- Po zakończeniu animacji upadku postać leży przez 5 sekund, a potem odtwarza animację wstawania. Kolejne trafienie
  nie zeruje tego czasu ani nie rozpoczyna ponownie upadku. Reguła dotyczy zwykłej walki; `Kill`, `_AI_Die` i stany
  śmierci nadal używają bezpośredniej ścieżki zabicia NPC.

## `WeaponTrigger` – co musi dotknąć broń (Fix 1172)

- **`OnTouchDamage`** (`Script_Game.dll` 0x100b47b0, wołane przez `gCTouchDamage_PS` broni): bez trafienia, gdy
  grupa kolizji broni to 6 albo 1. Dalej (poza gałęzią `ZS_Attack_ChangePosition`, Fix 770, i wyborem celu) przegląda
  kształty dotykane przez broń: grupa 7 (`eEShapeGroup_WeaponTrigger`) albo 6 (`Movement`, gałąź z `iStack_430`, czyli
  przy graczu) → `DoLogicalDamage` (0x100b4f50). `PSCollisionShape::GetType` = 100 (typ zestawu właściwości) → `DoLogicalDamage` od razu.
- **Grupy kształtów** (`Engine.dll`, tablica nazw wyliczenia, indeks = przesunięcie / 4): 0 Undefined, 1 Static,
  2 Dynamic, 3 Shield, 4 MeleeWeapon, 5 Projectile, 6 Movement, 7 WeaponTrigger, 8 ParadeSphere, 9 Tree_Trunk,
  10 Tree_Branches, 11 Camera, 12 Movement_ZoneNPC, 13 HeightRepulsor, 14 Cloth, 15 PhysicalBodyPart,
  16 KeyframedBodyPart, 17 Camera_Obstacle, 18 Projectile_Level, 19 Trigger, 20 Door.
- **`gCCharacterMovement_PS::CreateDependantShapes`** (`Game.dll` 0x100e8370): postać bez kształtu grupy 7 („has no
  weapontrigger shape(s)! creating default shape”) dostaje go:
  - stojąca (bajt +0x16 = 0): kopia pierwszego kształtu ruchu, kapsuła `bCCapsule` (+0 długość walca, +4 promień) –
    obie wartości + `0x10308028` (100,0; ta sama stała co w `ShootVelocity`, Fix 1102), `DisableResponse`, grupa 7;
  - czworonóg (+0x16 = 1): pudełko zorientowane z granic modelu (połowy boków: × `DAT_102bc518` = 0,5), x/z +
    `_DAT_10308268` = 50 lub `_DAT_103083a0` = 25 (większa oś dostaje 25), y + 25, co najmniej `DAT_103080fc` = 150.
  - `CorrectWeaponTrigger` (0x100e4f90): co drugą klatkę, gdy postać nie stoi prosto, kształty grupy 7 typu 3/4
    (pudełko / kapsuła) obracane z powrotem do pionu.
- **Port** (`CombatSystem::weaponTrigger`, `strikes`): ostrze przeciągane między klatkami przeciw kapsule ruchu celu
  powiększonej jak wyżej (promień + 100, wysokość + 300, stopy 150 niżej – ten sam środek). Kości (Fix 491) dają tylko
  kość, punkt i ugięcie, gdy ostrze w nie trafi; samo dotknięcie `WeaponTrigger` też jest trafieniem (punkt na
  powierzchni ciała najbliżej miejsca dotyku). Zgadywane: domyślny kształt dla wszystkich (kształty grupy 7 stoją
  w szablonach – 1225 w `skan.txt` – od Fix 1666 dają się czytać, port ich jeszcze nie używa), kapsuła także dla czworonogów, ostrze z `OffsetLeft/Right` zamiast kształtu
  `MeleeWeapon` przedmiotu.

## Ciała postaci: kształt ruchu z szablonu (Fix 1666–1668)

- **Skąd rozmiar ciała:** `gCCharacterMovement_PS` rusza postać pierwszym kształtem grupy 6 (`Movement`) z
  `eCCollisionShape_PS` jej szablonu. `CreateDependantShapes` (`Game.dll` 0x100e8370) robi domyślny tylko wtedy, gdy go
  nie ma („has no movement shape(s)! creating default shape”): stojąca – kapsuła, promień 0,25 × większy bok granic modelu,
  walec = wysokość − 2 promienie, środek 0,5 × walec + promień; czworonóg – kapsuła położona (`GetRotatedAxisX` o 90°),
  walec 0,5 × większy bok, promień 0,5 × wysokość − 5, środek 0,5 × wysokość + 10. W `skan.txt` kształt ruchu ma 1224
  szablonów, więc domyślny jest rzadkością (port: dawne wartości według gatunku, zgadywane).
- **Zapis w `.tple`:** `eCCollisionShape::Read` (`Engine.dll` 0x1018bd30), opis w `docs/formats.md`.
- **Port:** `g3::templateShapes`, `World::readBody` (`src/bodies.cpp`), `combat::BodyOutline` (`src/combat/body_shape.h`):
  na ziemi odcinek wzdłuż kierunku patrzenia (przód, tył) z promieniem; stojąca ma sam promień. Używają go rozsuwanie ciał
  (`separateNpcs`, `CombatSystem::separate`), krok w walce i poza nią, droga bohatera (`bodyInWay`), zasięg i trafienie
  (cel w miejscu odcinka najbliższym bijącemu), pociski (`rayPerson`). Log: `bodies: … Movement shape of … -> radius …`.
- **Nasze:** przód stworzenia sięga co najmniej do najdalszego wierzchołka modelu (pozycja wyjściowa) minus promień; gdy
  przód jest dłuższy niż 0,6 zasięgu gatunku − 10 cm, stworzenie staje i bije o tę różnicę dalej (`combat::bodyExtra`);
  długie ciała rozsuwają się w walce najwyżej 5 m/s; o ściany postać nie jest szersza niż przed Fix 1666.
- **Kości (Fix 1667, nasze):** kapsuły kości walczących, stworzeń przy bohaterze i samego bohatera; głębokość ponad 3 cm
  (przednie łapy stworzenia ponad 12 cm, ręce ludzi i orków pomijane) cofa tego, kto wszedł, najwyżej 5,5 m/s. Log:
  `bodies: <kość> of <postać> N cm in the hero (<kość>)`.
- **Ostrze (Fix 1668, nasze, zamiast obrotu barku z Fix 1499):** odcinek ostrza (grubość 2 cm) cofany w stronę bijącego do
  powierzchni kapsuł każdego ciała w pobliżu (dotyk 2 cm, najwyżej 60 cm, 15 m/s w tył, 4 m/s z powrotem); dłoń zachowuje obrót,
  łokieć liczony z długości kości; druga ręka idzie razem, gdy trzyma rękojeść (16 cm). Log: `blade stop: … held out of …`.
- **Ostrze przy ścianie (Fix 1735, nasze):** promienie od środka ciała do nadgarstka i od nadgarstka wzdłuż ostrza (środek i cztery obok). Gdy coś trafią, `combat::BladeRoom` bierze
  najbliższe wolne miejsce: ręka bliżej ciała i inny kierunek ostrza, koszt to kąt od ruchu, droga ręki i kąt od tego, co już jest rysowane; własny tułów, głowa i nogi też je zajmują.
  `OnItemTouchesLevel` dostaje ostrze tam, gdzie prowadzi je ruch.
- **Odstęp od ścian (Fix 1737):** kapsuła ruchu bohatera ma promień 33 cm (`humans_master_pc_hero.tple`), więc jego środek nie bywa bliżej ściany. Port: `movement::outOfWalls`
  (`src/grounding.h`) po każdym kroku, z pominięciem ruchów walki i dojścia do przedmiotu.
- **Bohater w skale (Fix 1761–1763):** krok ciosu (`HeroBody::moveAndSlide`) i zjeżdżanie idą przez `World::bodyWall` (całe ciało, promień do 35 cm, 65–165 cm nad
  stopami), chód ma strażnika 12 cm wokół środka ciała.
  - `CanWalkOnFloor` (0x100ea420): kąt normalnej podłogi do pionu najwyżej `SteepGroundAngleMax` (+0x54; bohater 49). Port pyta o to w kroku ciosu w górę, tu i 30 cm dalej (to drugie nasze, dla schodów).
    Czy gra zwalnia ruch ciosu pod górę, nie odczytano.
  - `CheckChangedMovementStates` (0x100e5cd0), tryb 13: licznik +0x398 rośnie, gdy wysokość zmieniła się o mniej niż 2 cm w klatce (0x102bc524) albo prędkość w pionie jest dodatnia, inaczej wraca do 0.
    Ponad 0,3 s (0x103080bc) albo nowa podłoga: `CanSlide` → tryb 12, inaczej 4 lub poprzedni tryb (+0x104). Port: `Viewer::caughtUpdate`, `fallHeld`.
  - Nasze (`src/wayback.h`): po 1,5 s bez wyjścia powrót na ostatnie dobre miejsce (400 cm/s, przez to, co między nimi; do 6 m, potem najbliższa podłoga do 5 m, potem miejsce do 15 m).
- **Lewe ostrze (Fix 1669):** przy dwóch broniach 1H lewa ręka cofa się osobno tym samym sposobem; ostrze lewej broni
  (`eCStrip_PS` jej szablonu) także przy trafieniach (`offWeaponSegment`). Dotyczy bohatera: NPC z drugą bronią port nie rysuje.
- **Pysk i ogon o ściany (Fix 1670, nasze):** `World::endsOffWalls` po ruchu i ułożeniu kości: od środka ciała po dwie linie
  (± połowa szerokości pyska, najwyżej 12 cm) do najdalszego wierzchołka modelu z przodu i z tyłu oraz do najdalszej kości w
  walce; ściana (nachylenie jak w `clearLine`) przed końcem linii cofa ciało prostopadle do niej o to, co jest za nią
  (`combat::tipOutOfWall`, `bothEnds`), najwyżej 1,3 × prędkość stworzenia (min. 3 m/s). Stworzenia do 25 m od bohatera.
  `creatureGoto`: z pyskiem przy ścianie cel jest osiągnięty z odległości pyska + 20 cm. W grze robi to PhysX samym
  kształtem ruchu. Log: `bodies: … its snout N cm … in a wall … moved off …`.

## Trucizna, broń naturalna, odtrutka (Fix 1405–1408)

**Broń naturalna** – `FUN_1000b200` (wołana przy starcie ekwipunku, 0x1004xxxx/0x10051xxx/0x10054xxx): `AssureItems(szablon,
jakość, 1)` według `gESpecies`:

| Gatunek | Przedmiot | Jakość |
|---|---|---|
| 2 Zombie, 16 Ripper, 18 Varan | `Fist` | 0x2 (choroba) |
| 7 Troll | `TrollFist` | 0x2 |
| 22 FireVaran, 48 FireGolem | `Fist` | 0x8 (ogień) |
| 23 Bloodfly, 39 SwampLurker, 50 ScorpionKing | `Fist` | 0x4 (trucizna) |
| 49 IceGolem | `Fist` | 0x10 (lód) |
| 6 Goblin | `It_1H_Club_01` | 0x100 (uszkodzona) |
| 41 Ogre | `It_Axe_OgreMorningStar_01` | 0x100 |
| 51 Stalker | `It_Axe_SpikedClub_01` | 0x100 |
| 4 Demon | `It_2H_DemonSword_01` | 0 |
| 52 Dragon | `It_Spell_Fireball` | 0 |
| inne | `Fist` | 0 |

`OnTick` dodatkowo daje krwiopijcy stojącej na materiale podłoża 3 nowy `Fist` z jakością 4 w prawej ręce. Szablony `Fist` /
`TrollFist` leżą w `Action_Items` bez `Texture` i `GoldValue`.

**Zatrucie** – `AssessHit` (0x1002c9xx), gdy trafiony przeżył i siła reakcji ≥ 1: `CanBePoisoned` (0x1002d180, self =
trafiony, other = zadający, param = ruch 11 PierceAttack / 14 HackAttack) → `EnableStatusEffects(4, true)`:
- gracz z `Perk_ImmuneToPoison` – nie; NPC – tylko gdy właścicielem zadającego jest gracz albo zadający ma `gCMagic_PS`
  (pole Entity +0x94: czar `MagicPoison`, 0x10057000 woła `CanBePoisoned` z param 0);
- nieumarły (0x10010aa0) – nie;
- jakość zadającego 0x4 i (pocisk łuku/kuszy `FUN_1002af70`, albo typ obrażeń ≠ 2 Blade, albo ruch 11/14) – tak; zadający
  z `gCMagic_PS` – tak. **Bez losowania** – ostrze asasyna zatruwa każdym pchnięciem i cięciem z góry.

**Przebieg** – `OnTick` (0x100b0ef0) co sekundę: `AddHitPoints` z regeneracji 0x100b0360 (−5 trucizna, −5 ogień); koniec
trucizny 0x100b0930 po `max(10, 60 − (LevelMax+Level)/2) × 12` s zegara gry (bohater 30 × 12). Życie < 1 przy truciźnie albo
ogniu (zadanie bez „Dead”, AIMode ≠ 9):
- gracz z bieżącym napastnikiem o powodzie innym niż 0x11 (pojedynek) i 0x12 (arena) → `ZS_RagDollDead`;
- status 0x100 albo nie człowiek/ork (`FUN_10010f20`) → `ZS_RagDollDead`;
- inaczej `CanBeKilled` (0x1002da00) fałsz → zgaszenie ognia i trucizny, `ZS_Unconscious`; `GetAttitude(postać, gracz)`
  4 lub 5 → `ZS_RagDollDead`; inne → zgaszenie, `ZS_Unconscious`.

Zdejmują truciznę: `MagicCurePoison` (0x10053970, `IsPoisoned` → `EnablePoisoned(false)`), `MagicHealOther` (0x10056b20),
`Defeat` (0x10027510, powody 0/15/17/18), utrata przytomności z `OnTick`. **Mikstura z czarem** (`UseType` 16):
`PS_MagicPotion` (0x1007d870) – `_AI_HoldInventoryItems`, `PSItem::GetSpell`, `_AI_Cast` czaru (ruch `AnimActionCast`).

Zatrucie nie uruchamia żadnego efektu na trafionym (`eff_inv_poison_01` ma tylko `ApplyQuality`, 0x10068040, zatruwanie broni; Fix 1717).

Port (Fix 1405–1408): tabela w `rules::naturalWeapon`, zatrucie bohatera w `fightUpdate` (obsługa trafienia), tykanie
`CombatSystem::statusDamage` + `World::statusDeadly`, mikstura z czarem przez `heroCastStart` (kategoria 4, bez many).

## Obrażenia łuku i kuszy (Fix 1402–1404)

`Shoot` (0x10086450) tworzy pocisk z szablonu amunicji; jego `DamageAmount` = strzała + łuk, `HitMultiplier` = naciąg
(łuk: 0,2 zaraz po nałożeniu, `PS_Ranged_PowerAim` do 1,0 po 1,95 s: `min(1, t/1,95) × 0,8 + 0,2`; kusza zawsze 1,0).
`AssessHit` (0x1002b580) z pociskiem przedmiotu jako zadającym (`FUN_1002af70`):

1. `cios = (int)(DamageAmount × HitMultiplier)` (`FUN_100c9970`), ×2 gdy `FUN_10007250` = 2 (np. „Explosive”/„Fire” na
   szkieletach i lodowych golemach), ×2 gdy trafiona kość ma `_Head`.
2. **Bohater** (0x1002c0a0..0x1002c1d8): `+ GetQualityBonus(cios)` (0x1006af10: jakość 0x100 −cios/2, 0x20/0x40/0x80 po
   +10) `+ GetPlayerSkillDamageBonus(cios + jakość)` (0x1002e410) `+ zręczność/2` (`FUN_10033630`; dla zadającego, który
   nie jest pociskiem, siła/2 – `FUN_10033540`).
3. **NPC** (0x1002bf6x): `cios = GetStrength` – strzała i łuk się nie liczą. Tylko alternatywny balans (`eSSetupEngine`
   +0x1ea), poziom ≥ 2, człowiek/ork (`FUN_10010f20`), zadający nie pocisk łuku/kuszy i nie czar: na gracza pięści
   siła × 0,75 (0x101075e0), ork broń/7 (0x10107770) + siła × 0,75, inni broń/9 (0x10107768) + siła × 0,9 (0x101075a0);
   na innych pięści siła/2, reszta siła. Potem stwór na człowieka /10 (przywołany /2), czar NPC ×2.
4. Ochrona typu 3 (Missile) w procentach – alternatywny balans odejmuje ochronę jako liczbę tylko przy ciosie nie z
   pocisku łuku/kuszy (0x1002c21f). Tarcza (`FUN_100040f0(9,2)`) parując pocisk bierze cały cios w wytrzymałość
   (z `Perk_Shield_2` połowę).
5. `IsDeadlyDamage`: pocisk zabija, poza tępą strzałą (Impact) na człekokształtnym – ogłusza.

Kolejność w porcie (Fix 1765): `fightUpdate` → czary → pociski → `World::heroResourcesOut` → paski bohatera. Przed tą poprawką paski brały życie z końca `fightUpdate`, więc trafienie pocisku w bohatera znikało po klatce.

Strzały specjalne nie mają w DLL nic poza szablonem: `gCEntity::DoExplode` (0x1008f130) tylko zwraca `true`, więc
**wybuchowa strzała nie zadaje obrażeń obszarowych** – to jej `DamageAmount`, jakość 0x8 (podpala, `CanBurn` od
naciągu 0,5) i efekt `EffectPointImpact`/`EffectTargetHit`. Wartości wszystkich łuków, kusz, strzał i bełtów zapisuje
`weapons.txt` (Fix 1404).

## Dotyk zadającego, lawa i broń (Fix 1398–1400)

- **`OnTouchDamage`** (0x100b47b0) → **`DoLogicalDamage`** (0x100b4f50) → **`AssessHit`** (0x1002b580). `DoLogicalDamage`:
  zadający = przedmiot/encja z `gCDamage_PS`, napastnik = właściciel (`PSInteraction::GetOwner`; brak → `None`).
  `FUN_10007250` = 0 → bez obrażeń; bohater z `IsCheatGodEnabled` albo status 0x80 trafionego/napastnika → bez obrażeń;
  `AIMode` trafionego 5, 6, 8, 9 → bez; gracz w oknie GUI, pływający, nurkujący, `AniState` 0x10 / 0xF → bez. Potem
  `AssessHit` i reakcja: wynik 0x20/0x21/0x25 → `SendPerceptionDefeat`, 0x23/0x24/0x26 → `FUN_10032720`, inne →
  `FUN_100322f0`; efekt trafienia z materiałów fizyki obu kształtów; `SetLastInflictor`.
- **`AssessHit` bez napastnika:** `DamageAmount` × `DamageHitMultiplier` (całkowite, `FUN_100c9970`), × 2 gdy
  `FUN_10007250` = 2, × 2 przy kości `_Head`; siła, umiejętności i jakość dochodzą tylko przy napastniku-bohaterze.
  Port: `rules::envBlow` (potem ochrona jak zwykle).
- **`CanBurn`** (0x1002d530), zadający bez pocisku: przedmiot → jakość 0x8 i życie po ciosie < 100; nie przedmiot →
  `DamageType` 4 (Fire). Port: `rules::envBurns`. Gatunki 3, 4, 7, 0x30, 0x31, 0x34 i bohater z `Perk_ResistHeat` – nigdy.
- **Lawa (Fix 1400):** encje statyczne z samym `gCDamage_PS` (bez `gCTouchDamage_PS`); w próbkach komórek
  `G3_World_01_x55000y0z125000_CStat` / `x65000…`: `G3_Nordmar_Dungeon_SP01_Melter_Lava_Lake_01_01` (Fire, 5 000 000 × 2,0)
  i `…_Melter_Lava_01_01` (Fire, 500 × 1,0), materiał kształtu 19 (w `Engine.dll` lista `eEShapeMaterial` kończy się na 18 –
  nazwa nieznana). Kto zgłasza dotyk statycznej siatki – `Game.dll` (nieodczytane). Port: trójkąty kolizji takich
  encji niosą numer obrażeń (`Collision::dmg`), `World::groundDamage` (promień w dół spod stóp), cios przy pierwszym
  kroku i co 1 s **[zgad]**, bohater i NPC walki portu.
- **Broń wręcz (Fix 1399):** mnożnik `DamageHitMultiplier` broni zmieniają tylko stany łuku (`PS_Ranged_*`, 0x100837e0,
  0x10084b90, 0x10085550); broń wręcz ma mnożnik szablonu. Cios bohatera = `DamageAmount` × mnożnik + `GetQualityBonus` +
  siła / 2 + `GetPlayerSkillDamageBonus`; cios NPC = jego siła. `CanBurn` / `CanFreeze` pytają broń zadającego, więc
  ognisty/lodowy miecz NPC działa jak bohatera (także na bohatera). `weapons.txt` (Fix 1398) wypisuje wszystkie bronie
  wręcz z tymi wartościami.

## Ostrze kontra kości (Fix 491)

**Gry tego nie ma.** Gothic 3 łączy dotyk broni (`gCTouchDamage_PS`) z kształtem `WeaponTrigger` postaci w PhysX
(od Fix 1172 port robi to samo, kości zostały do miejsca trafienia i ugięcia) i odgrywa ruch zachwiania. Kapsuły na kościach, odgięcie kości i kontakt z bronią parady to nasze dodatki na prośbę gracza. Wszystkie
liczby są zgadywane; `Tuning::boneHits = false` przywraca jedną kapsułę ciała.

- **`WeaponBlade`** (`src/combat/bone_hits.h`): rękojeść i czubek w świecie teraz i w poprzedniej klatce, z gniazda
  dłoni (`Slot_RightHand_Weapon` szkieletu `.xact` w pozie `.xmot`) i ostrza szablonu (`WeaponData::bladeFrom/To`).
  Ma też promień i `attackInstanceId`, który rośnie z każdym ciosem (`Fighter::attackInstance`): ciało jest trafiane
  raz na zamach, a nowy zamach nie jest przeciągany od ostrza poprzedniego.
- **Przeciągnięcie** (`sweepBlade`): odcinek ostrza między klatkami w krokach nie dłuższych niż najcieńsza kapsuła
  plus ostrze (co najmniej 4, najwyżej 96). Szybki zamach przy 30 FPS nie przeskakuje ręki. Wygrywa najwcześniejszy
  kontakt. Wynik `HitContactResult`: `hitEntity`, `hitBoneId`, kość rodzica, część ciała, `hitPoint` na ostrzu,
  `swingDirection` (prędkość tego punktu ostrza, cm/s), czas w przeciągnięciu, miejsce na ostrzu.
- **`BoneHitCapsule`**: kapsuły dopasowane raz do szkieletu postaci (`fitBoneCapsules`, `World::fitHitCapsules`).
  - Każdy wierzchołek pozy wiązania należy do kości o największej wadze (co najmniej 0,4).
  - Kość z co najmniej 24 wierzchołkami dostaje kapsułę wzdłuż kości (w stronę dziecka z największą częścią siatki,
    inaczej wzdłuż najdłuższego rozrzutu). Promień to 70. percentyl odległości wierzchołków.
  - Najwyżej 24 kapsuły; gniazda (`Slot_*`) pomijane. Rodzic to najbliższy przodek z kapsułą.
  - Część ciała wynika z nazwy kości (`head`/`neck`, `spine`/`chest`, `pelvis`, `arm`/`hand`, `leg`/`foot`).
  - Co klatkę walki kapsuły są pozowane macierzą skórowania kości i macierzą postaci (`World::poseHitCapsules`).
  - Działa dla ludzi, orków i stworzeń bez listy nazw kości. Log raz na rodzaj: `fight: bones of …: N bone capsules: …`.
- **`SkeletonHitReaction`** (odgięcie): obrót wokół stawu kości trafionej i jej rodzica, wokół osi `góra × swingDirection`,
  czyli kość odchyla się w stronę cięcia. Najwięcej: głowa 0,45 rad, ręka 0,55, tułów 0,30, noga 0,20, miednica 0,15;
  rodzic dostaje połowę. Siła rośnie z prędkością ostrza (pełna przy 900 cm/s). Narastanie trwa 0,05 s, potem
  wygasanie `exp(−t/0,12 s)`, koniec po 0,5 s. Obrót jest nakładany na macierze skórowania kości i całego poddrzewa,
  przodkowie pierwsi (`World::applyFlinch`), przed skórowaniem i rysowaniem broni.
- **Reakcja ciała**: pchnięcie z Fix 490 idzie wzdłuż prawdziwej drogi ostrza w chwili kontaktu (w 30% zgiętej od
  kierunku atakującego). Hitstop trafienia 0,06 s (2–3 klatki). `HitEvent` niesie `point`, `bone`, `part`, `swing`
  pod efekty. Iskier i krwi jeszcze nie ma: port nie ma systemu cząsteczek, punkt trafia do logu `fight: contact …`.
- **Parada na broni** (`GuardShape`, `sweepBladeGuard`): gdy cel trzyma paradę i `CanParade` przepuszcza, ostrze
  jest najpierw sprawdzane z bronią broniącego (jego odcinek ostrza) i z tarczą bohatera (kula na siatce tarczy –
  zgadnięty kształt). Gdy dotknie jej wcześniej niż ciała: blok albo parowanie w tym punkcie, bez odgięcia kości.
  Przy bloku ostrze się odbija: cios kończy się od razu ruchem powrotu (`bounce`, zgadywane: w grze cios biegnie dalej),
  a przy parowaniu napastnik się zatacza. O samym bloku nadal decyduje `CanParade`, jak w grze.
- Bohater jako cel ma nadal jedną kapsułę (jego szkielet jest lustrzany i osobny).

## Efekty trafień (Fix 494, zastępuje zgadywane iskry i krew z Fix 492)

Efekty pochodzą z plików gry: nazwy efektów i ich polecenia z `Library/g3.efm`, cząsteczki z szablonów VFX
(`eCParticle_PS`), tekstury `.ximg`, dźwięki z archiwum (format: `docs/formats.md`, „Efekty”). Które efekty
uruchamiają skrypty, odczytano z `Script_Game.dll`:

- **DoLogicalDamage** (0x100b4f50): po `AssessHit` (0x1002b580, wynik w 0x100b5843 to reakcja `gEAction`) wybiera
  nazwę efektu w `switch` pod 0x100b46d0 i woła `EffectSystem::StartEffect(nazwa, encja)` (import 0x100e44e4) na
  encji, która zadała obrażenia (broń):

  | reakcja (gEAction) | efekt |
  |---|---|
  | 20 QuickParadeStumble | `eff_col_wh_01_me_me` |
  | 21 ParadeStumble | `eff_col_wh_02_me_me` |
  | 24 HeavyParadeStumble | `eff_col_wh_03_me_me` |
  | 25 QuickStumble | `eff_col_wh_01_me_fl` (sam dźwięk) |
  | 26 Stumble, 34 PierceStumble | `eff_col_wh_02_me_fl` |
  | 29 SitKnockDown, 32 LieKnockDown, 33 LieKnockOut, 35–38 (śmierć, leżenie) | `eff_col_wh_03_me_fl` |
  | 46 MagicParade | `eff_magicparade` |
  | pozostałe | brak |

- **AssessHit, gałąź parady** (0x1002c740–0x1002c7d8): oprócz pięści (0x1000db00) uruchamia `eff_col_wh_01_me_me`,
  gdy materiał fizyczny broni atakującego i przedmiotu w slocie 1 broniącego to 2 (metal), w przeciwnym razie
  `eff_col_weaponhitslevel_metal_wood_01`.
- Zawartość efektów (z `g3.efm`): `…_me_fl` 02/03 tworzą encję `VFX_Col_Fight_Blood_01` (krew), `…_me_me` tworzą
  `VFX_Col_Fight_Sparks_01` (iskry), każdy ma też polecenie dźwięku (`sfx_col_fight_wh_me_fl_*`,
  `sfx_col_fight_wh_me_me_*`, losowo według wagi).

**W porcie** (`src/fight.cpp` `hitEffect` / `paradeEffect`, `World::startEffect`):

- trafienie: reakcja `Quick` → 01_me_fl, `Stumble` → 02_me_fl, `SitDown` i zabicie → 03_me_fl, brak reakcji → brak
  efektu;
- blok i parowanie: `eff_col_wh_01_me_me` (AssessHit) oraz według siły ciosu (`rules::hitStrength`, ta sama co dla
  reakcji): poniżej 3 → 02_me_me, od 3 → 03_me_me; pięści – brak efektu;
- gdy brak mapy efektów, grają same dźwięki jak dotąd.

**Interpretacje (nie z plików):**

- efekt startuje w punkcie kontaktu ostrza, a nie na encji broni (kość i `CoordinateSystem` polecenia
  `SpawnEntity` nie są stosowane, `Offset` tak);
- `Script_Game.dll.c` potwierdza nazwy i wywołania efektów trafienia, ale nie implementację `SpawnEntity` w silniku.
  Przesłany `Script.dll.c` udostępnia właściwość `PSParticle::CoordinateSystem`, nie kod wiązania efektu z kością;
  odtworzenie pozycji i śledzenia wymaga `Engine.dll` oraz szablonów z `Templates/VFX`. Nie wyprowadzamy z tych
  dwóch DLL semantyki układów ani transformu kości.
- materiały broni nie są czytane: zakładamy metal, więc `metal_wood` nie występuje;
- znaczenie właściwości `eCParticle_PS` jak w emiterach cząsteczek Unreal Engine, który ta klasa kopiuje nazwa w
  nazwę (DrawStyle 1 = mieszanie z alfą, 6 = dodawanie; FacingDirection 1 = góra wzdłuż lotu, 4 = normalna rzutowania,
  inne = do kamery; AutomaticSpawning wyłączone = jednorazowy wyrzut MaxNumParticles; UseMaxCollisions = cząstka
  ginie po MaxCollisions zderzeniach z ziemią; StartSize = cały bok czworokąta – od Fix 496, wcześniej połowa, przez co
  cząstki były dwa razy za duże). `DepthTest 0` znaczy „nie zapisuje głębi”, a nie „bez testu głębi” – od Fix 496
  wszystkie cząstki są zasłaniane przez świat (wcześniej krew było widać przez ściany domów). Kod `Engine.dll` cząsteczek nie
  był czytany;
- kolejność krzywych za właściwościami (podział, obrót, prędkość, kolor, rozmiar) wynika z ich wymiarów (1,3,3,4,3)
  i wartości;
- zderzenia tylko z gruntem (wysokość ziemi jak dla postaci).

**Log:** `fx: effect map …: N effects`, `fx: N VFX templates indexed`, `fx: template NAZWA: particles: …`,
`fx: effect NAZWA at X Y Z (hit|block|parry …): sound … spawn SZABLON (N particles), live N`,
`fx: no effect for … (DoLogicalDamage starts none)`.

## Kroki przy paradzie (Fix 493)

- **Pchnięty w paradzie:** przyjęty blok odgrywa teraz ruch `ParadeStumble` (`<Rodzaj>_Parade_None_<W>_P0_
  ParadeStumbleL_Hit_N_Fwd`), a odsunięcie idzie razem z nim (droga jak dotąd z długości ruchu). Wcześniej postać
  przesuwała się w nieruchomej pozie trzymania parady. Po nim wraca trzymanie parady. W czasie tego ruchu nie ma
  parowania (okno parowania liczy się tylko od podniesienia parady). Log: `fight: X steps back with ParadeStumble (N ms)`.
- **Chód z paradą:** bohater i NPC, którzy idą z podniesioną paradą (bohater sterowany, NPC podchodzący albo
  odpychany), stawiają kroki. Kolejność:
  1. ruch gry `<Rodzaj>_Parade_None_<W>_P0_Move_Walk_N_<Fwd|Back|Left|Right>`, jeśli jest w archiwach;
  2. inaczej nogi z chodu postawy (`Stand_None_<W>_P0_Move_Walk_N_*`), a górna część ciała (od najniższej kości
     ze „spine” w nazwie w górę) z pozy trzymania parady (`Skeleton::overlayMasked`, przejście 0,15 s).
  Kierunek: bohater według drążka, NPC według swojej prędkości względem twarzy. Tempo kroków według prędkości.
- **Prędkość bohatera z paradą:** ograniczona do prędkości ruchu chodu (liczba w nazwie pliku), bez sprintu; gdy jej
  brak, 160 cm/s (zgadywane: limitu gry nie odczytano).
- Log: `hero fight motions: … parade walk ++++/----`, `hero parade walk: …`, `fight: X walks holding the parade: …`.

## Efekty wszędzie, część 1: kroki, broń, wytrych, awans (Fix 497–499)

Wszystko według DLL; zgadywane rzeczy wymienione osobno.

- **Kroki** (`Game.dll` 0x100dc5d0, nazwy 0x100dd0a0/0x100dd1e0/0x100dd320, materiał 0x100dd870):
  - dotyczy ruchów, których plik ma w nazwie `_Walk_`, `_Run_` albo `_Sprint_` (napisy 0x102f6ed8/…ed4/…ecc);
  - faza = czas odtworzenia / długość ruchu: po 0,1 (`0x10308130`) lewa stopa, po 0,6 (`0x10308308`) prawa;
  - nazwa `EFF_Step_<Human|Orc|Default>_<Walk|Run|Sprint>_<Left|Right>_<materiał>_01`; `Human` dla aktorów
    `Hero`, `Slave`, `Fat` (pierwsze słowo nazwy aktora), `Orc` dla orków, reszta `Default`. W `g3.efm` są tylko
    efekty `Human`, więc orkowie i zwierzęta nie mają tu kroków (gra też nic nie gra, gdy efektu nie ma);
  - materiał (`eEShapeMaterial`): 1 Wood, 2 Metal, 3 Water, 4 Stone, 5 Earth, 6 Ice, 7 Leather, 8 Clay, 9 Glass,
    10 Flesh, 11 Snow, 12 Debris, 13 Foliage, 14 Magic, 15 Grass, 19 Damage, 20 Sand; 0 i pozostałe według klimatu
    pogody (`eCWeatherAdmin::GetCurrentClimate`, Engine 0x10249140, pole +0x290): 1 Snow, 2 Sand, inaczej Earth;
  - materiał pod stopami gra bierze z kształtu kolizji, na którym stoi postać (pole ruchu +0xf8). W porcie: właściwość
    `Material` kształtu kolizji encji (`eCCollisionShape`, pierwszy kształt) przypisana trójkątom jej modelu.
- **Dobywanie i chowanie broni** (`Script_Game.dll` 0x10043720): dla przedmiotu w każdej ręce `DamageType` 2
  (ostrze) → `eff_ani_fight_<draw|undraw>_1hsword_01`, `DamageType` 1 (obuch) → `…_1hwood_01`, chyba że `UseType`
  to 8 (pięść) albo – w prawej ręce – 24 (pochodnia).
- **Wytrych** (`_AI_Unlock` 0x1004ca20): zużyty wytrych → `eff_event_lockpick_01`; otwarcie kluczem drzwi (`UseType`
  0x65) → `eff_ani_chest_unlock_01` (port nie ma drzwi).
- **Awans** (`GiveXP` 0x1004e160): `eff_event_levelup_01`.

**Interpretacje (nie z plików):**
- klimat miejsca nie występuje w plikach świata (właściwość `Climate` mają tylko dźwięki otoczenia `.ams`), więc
  Varant = 2 (piasek), Nordmar = 1 (śnieg), reszta 0;
- modele bez encji z kształtem kolizji (teren z siatek sektorów) mają materiał 0, czyli według klimatu.

NPC humanoidalni używają tych samych kontaktów stóp odczytanych z `Game.dll` (0,1 i 0,6 cyklu ruchu), materiału
pod stopami i efektów `EFF_Step_Human_*` co bohater. Pozostałe typy aktorów nie dostają efektu Human.

**Fix 1629:**
- stworzenia mają kroki w efektach klatek swoich ruchów (`eff_step_creature01_walk_earth_01`, `…_double_…`,
  `eff_step_minecrawler_*`; ludzkie ruchy ich nie mają) – Fix 1617 je pomijał jako „własne kroki portu”, teraz grają;
- lądowanie po skoku i upadku: `ProcessPhysicsMovements` (0x100e5110) → 0x100dd810 / 0x100dd460
  `EFF_Step_<Human|Orc|Default>_Land_<materiał>_01` (w wodzie materiał Water); `_Stop_` (0x100dd590) gra tylko wczytuje
  w `GetDependencies`, nie gra;
- bohater miał kroki z dwóch dróg naraz (kontakty z ruchu 0,1 / 0,6 i licznik drogi Fix 1030 co 75 / 115 / 150 cm) –
  zostały kontakty z ruchu, jak w grze.

**Fix 1631 – materiał podłoża i głośność:**
- `gCCharacterMovement_PS::FindFloorWaterCeiling` (`Game.dll` 0x100eb030) bierze materiał trafionego podłoża z raportu
  `eCPhysicsScene::TraceRayNearestHit` (+100) i zostawia tylko 1 Wood, 3 Water, 4 Stone, 5 Earth, 11 Snow, 15 Grass,
  19 Damage, 20 Sand; każdy inny (Metal, Ice, Leather, Clay, Glass, Flesh, Debris, Foliage, Magic, None) to 5 Earth.
  Bez trafienia – 0, nazwa wtedy według klimatu (0x100dd870). Ten sam materiał (pole +0xf8) biorą kroki, lądowanie
  i ślizg (`SetEffectsByMode` 12). Port tego nie robił: na glinie (Reddock) bohater szedł bezgłośnie. **[zgad]** None
  w porcie dalej według klimatu (teren z siatek sektorów nie ma materiału);
- `gCEffectCommandPlaySound::Execute` (0x100582c0) → `eCAudioModule::PlaySample3D` (`Engine.dll` 0x10054f80; grupa 3,
  `Volume`, `MinDistance`, `MaxDistance`): dźwięk 3D bez własnego spadku – domyślny logarytmiczny FMOD: pełny do
  `MinDistance`, dalej `MinDistance / odległość`, od `MaxDistance` już nie cichnie (`MinDistance / MaxDistance`);
  słuchacz przy kamerze (`eCAudioModule::UpdateListener` 0x100547b0). Port wcześniej nie grał dźwięku dalej niż
  `MaxDistance` i OpenAL ściszał go drugi raz (liniowo do zera przy `MaxDistance`);
- FMOD: 64 kanały (`FMOD::System::init`, `eCAudioSystem::Create`), `set3DSettings` z 100 (jednostek na metr).
- `gCEffect::Start` (0x1005e910) układa polecenia efektu według `TimeOffset` i od razu woła `Process(0)` (0x1005e980):
  dźwięk z przesunięciem 0 gra w chwili startu, w miejscu encji. Tak samo efekt stały (`gCEffect_PS::CreateEffect`
  0x10061210) i `StartRuntimeEffect` (0x10061320). `PlaySample3D` dostaje pusty kanał, więc `StopEffect` dźwięku nie ucina.
  Port do Fix 1707 pomijał dźwięki wszystkich efektów stałych (ładowanie czaru, pocisk, ześlizg, fale), a do Fix 1708 także
  ognisk i pochodni świata;
- `eCAudioEmitter_PS` (`Engine.dll`, Fix 1708): dźwięk stojący w świecie, na encji albo na szablonie, który stawia
  `gCEffectCommandSpawnEntity`. Domyślne (`ApplyDefaults` 0x10058140): `Volume` 1, `MinDistance` 1000, `MaxDistance` 1000000, tryb 2,
  `SecondsBetweenRepeats` 1–5, `RepeatProbability` 1–1, `MaxNumRepeats` 0–5. `OnProcess` (0x10057ef0), gdy kanał milczy: tryb 0 – raz;
  tryb 1 – pętla (`SetLoopMode` 2); tryb 2 – po przerwie losowanie z 0–1, przy wyniku poniżej `RepeatProbability` dźwięk, inaczej
  nowa przerwa; `UseMaxRepeats` ogranicza liczbę. `SpawnSound` (0x10058500): `set3DMinMaxDistance` i `setVolume`, spadek jak wyżej.
  W danych: tryb 1 w 53 z 63 źródeł; `SFX_Env_Fire_01.wav` na 6 encjach Nordmaru i 2 szablonach (1 / 25 / 25000).
  **[nasze]** (Fix 1709) Ogień bez własnego źródła dostaje te same wartości; 8 głosów naraz; słuchacz to bliższe z dwojga: kamera
  albo bohater;
- teleport: `_AI_StartCastPhase` (0x10039760), faza 5: `EffectCasterCast`, `EffectItemCast`, potem skrypt czaru
  (`MagicTeleport` 0x100573d0), który sam nie gra dźwięku (efekt `eff_magic_light_source_01` tylko przy istniejącym
  `Smn_Light`). **[nasze]** (Fix 1707) Port przenosi dźwięk rzutu za bohaterem.

**Log:** `fx: effect eff_step_human_walk_left_earth_01 … (step, material N)` (każda nazwa raz),
`fx: effect eff_ani_fight_draw_1hsword_01 … (draw NAZWA, damage type N, use type N)`,
`fx: effect eff_event_levelup_01 … (GiveXP: level up)`.

**Fix 1633–1634 – ślady efektów i broń o świat** (`src/decals.cpp`):
- `gCEffectCommandSpawnEntity` stawia szablon; gdy ma `eCDecal_PS`, jego `OnProcess`/`CreateDecals` (`Engine.dll`
  0x100722a0): macierz encji (z `UseEntityDirection`, inaczej samo położenie) razy macierz lokalna z `DirectionOffset`
  (obrót) i `Offset` (przesunięcie), skalowana przez `Size`; wiersze X (oś u), Y (kierunek rzutu), Z, ich długości to
  rozmiary. `eCDecalAdmin::CreateDecals` (0x1006f7a0): encje z siatką w kuli o promieniu największego rozmiaru (ruchome
  tylko z `CreateOnDynamicEntities`), dla każdej `eCDecal::Create` (0x1006e710): sześć płaszczyzn – wzdłuż X ± `Size.x`/2,
  wzdłuż Y×X ± `Size.y`/2, wzdłuż Y ± `Size.z`/2 – przycina trójkąty siatki (0x1006e1d0); u = (p−środek)·X / `Size.x` + 0,5,
  v = (p−środek)·(Y×X) / `Size.y` + 0,5 (0x10488548 = 0,5). Czasy `LifeTime`, `FadeInTime`, `FadeOutTime`, `AutoKill`.
  `gCEffectCommandCreateDecal::Execute` – w grze przestarzałe („do not use”).
- `gCItem_PS::OnTouch` (`Game.dll` 0x100ba810): przedmiot dotyka poziomu → `OnItemTouchesLevel` (`Script_Game.dll`
  0x100b5c20) z materiałem kształtu dotkniętego. Flaga +0x159 wycisza tylko grupę kolizji 6 (`Item_World`, rzecz leżąca);
  broń w ciosie ma grupę 7 (`Item_Attack`) i woła przy każdym zetknięciu. Tam: grupa 6/7; właściciel nie
  bohater i odległość² > 250000 (0x101073d8) – koniec; strzała → `eff_col_arrow_<materiał>_01` (zapas
  `eff_col_arrow_earth_01`); inaczej `eff_col_weaponhitslevel_` + materiał przedmiotu (`PSCollisionShape::GetPhysicMaterial`)
  + `_` + materiał poziomu + `_01` (0x100b5eaa), gdy brak w `g3.efm` (`ExistsEffect`) – `<poziom>_<przedmiot>_01`
  (0x100b5f47), potem `<przedmiot>_earth_01` (0x100b5feb).
- (Fix 1638) `eCCollisionShape::GetMaterialName` (`Engine.dll` 0x1018a880): 1 wood, 2 metal, 3 water, 4 stone, 6 ice,
  7 leather, 8 clay, 9 glass, 10 flesh, 11 snow, 12 debris, 13 foliage, 14 magic, 15 grass, 19 damage, 20 sand,
  21 movement, **każda inna (też None) – earth**. `GetPhysicMaterial` (`Script.dll` 0x100036f0): pierwszy kształt bez
  `DisableCollision` i `DisableResponse`.
- (Fix 1638) Grupa 7 od 0,25 s stanu ciosu (`OnAI_Attack` 0x10038580, stała 0x10107428), z powrotem 5 na końcu
  (`_AI_Attack` 0x100381a0). Log loggera z PC (bitwa w Ardei): kilka wywołań na jeden cios, o ziemię, schody, domy.
- Port: ostrze z animacji od 0,25 s ciosu i droga czubka od poprzedniej klatki → promień z kolizją świata; zetknięcie
  liczone, gdy ostrze wchodzi w poziom; materiał broni z `Material` (`eEShapeMaterial`) szablonu przedmiotu. **[nasze]**
  sprawdzane jest ostrze (jak smugi), nie cały kształt kolizji broni; efekt w punkcie zetknięcia.
- (Fix 1637) `gCEffectCommandSpawnEntity::Execute` (`Game.dll` 0x10054f40) bierze szablon po GUID, bez względu na nazwę
  pliku: cząsteczki (`eCParticle_PS`) czytane też z plików bez „vfx” w nazwie.

## Efekty wszędzie, część 2: emitery cząsteczek jak w Engine.dll i efekty świata (Fix 500–502)

**Emiter `eCParticle_PS`** (`Engine.dll`, odczytane z dekompilacji; `src/particles.cpp`):

- **ProcessParticles** 0x1014ffd0:
  - każda cząsteczka przez `Update`; martwa, gdy wiek > życie;
  - `RespawnDeadParticles` (0x1c): martwe zwalniają miejsce, inaczej zostają, więc emiter wyrzuca łącznie
    `MaxNumParticles`;
  - nowe: `AutomaticSpawning` (0x1d) wypełnia od razu wszystkie wolne miejsca, inaczej `acc += dt × ParticlesPerSecond`,
    rodzi się `int(acc)` (najwyżej wolne miejsca), `acc -= urodzone`;
  - wszystkie martwe i `AutoKill` (0x1f): emiter (encja) zabity.
- **SpawnParticle** 0x10150480: życie z `LifetimeRange`, wiek z `InitialAge`, miejsce z `StartBoxLocation` (kształt 0)
  albo punktu kuli `StartSphereRadius` (kształt 1) plus `StartLocationOffset`, prędkość `StartVelocity`, obrót
  `StartSpin`, szybkość obrotu `SpinsPerSecond` (każda oś odwrócona, gdy losowa liczba ≥ `SpinDirection`), rozmiar
  `StartSize` (`UniformSize`: wszystko jak x), klatka losowa (`GetRandomFrame` 0x1014f440) albo `CalcFrame`.
- **Update** 0x101509f0:
  - `pos += vel × współczynnik prędkości × dt`, `vel += Acceleration × dt`;
  - `MaxAbsoluteVelocity` ogranicza oś tylko, gdy nie jest 0;
  - `vel -= vel × losowa(VelocityLossRange) × dt`;
  - zderzenie: licznik + 1, śmierć, gdy licznik > losowa liczba całkowita z `MaxCollisions` (`UseMaxCollisions`),
    inaczej odbicie (×−1, stała 0x1048847c) i `vel -= vel × losowa(DampingFactor)`; `MinSquaredVelocity` > 0 zabija
    wolniejsze;
  - obrót `+= SpinsPerSecond × 360° × dt`.
- **Krzywe**: wartość = krzywa(część ułamkowa((Repeats + 1) × u)), u = wiek / życie (`…ScaleRepeats`).
- **CalcFrame** 0x1014f4e0: klatek (NumU+1) × (NumV+1); początek ≥ 0, koniec ≤ ostatnia;
  `klatka = min(koniec, początek + (koniec − początek + 1) × u)`, z `UseSubdivisionScale` – wartość krzywej.
- **CalcColorFactor** 0x1014f790: FadeIn do `FadeInEndTime`: k = 1 − wiek/koniec, rgb = 1 − k(1 − FaceInFactor.rgb),
  a = 1 − k·FaceInFactor.a; FadeOut od `FadeOutStartTime`: k = (wiek − start)/(życie − start), rgb = 1 − (1 −
  FaceOutFactor.rgb)k, a = 1 − k·FaceOutFactor.a; oba mnożone; kolor bez `UseColorScale` biały.
- **UpdateVertices** 0x10153630: rogi w (pivot ± 1.0) × rozmiar (stała 0x10426158 = 1.0) – `StartSize` to połowa boku
  (Fix 496 dzielił go jeszcze raz na pół: błąd), siatka UV (NumU+1) × (NumV+1) (wcześniej NumU × NumV: zły wycinek
  tekstury). `FacingDirection`: 0 kamera, 1 wzdłuż lotu (−prędkość), 2 płasko na `ProjectionNormal`, 3 na
  `ProjectionNormal` wzdłuż lotu, 4 w poprzek lotu.
- **ApplyRenderStatesFF** 0x10153000: `DepthTest` 0 (krew) rysuje bez testu głębi. Port zostawia test (Fix 496), bo
  krew była widać przez ściany domów – świadome odstępstwo.

**Efekty encji świata** (`gCEffect_PS`, `Game.dll` `CreateEffect` 0x10061210): efekt `Effect` w macierzy encji
przesuniętej o `Offset` (`bCVector`, w układzie encji), start przy `OnEnterProcessingRange`, zabicie przy
`OnExitProcessingRange`/`OnCacheOut`. Pochodnie, świece, ogniska, paleniska, misy, żar, robaczki, muchy.

**Nasze (nie z plików):**
- zasięg przetwarzania (Fix 503): `ge3.ini` `[Engine.Setup]` `Entity.ROI=4000` (wartość domyślna według komentarza
  w pliku) – start do 40 m; wyłączenie od 42 m według `ObjectDetails.fProcessingRangeFadeOutRange_VeryHigh=200`
  (że to ten próg – nasza interpretacja);
- jednorazowy efekt (trafienie, krok) kończy się po `MaxNumParticles` cząsteczkach i ich śmierci (w grze encja
  efektu żyje dalej);
- dźwięki efektów świata nie grają (zapętlone dźwięki otoczenia `g3.ams` – później);
- `Torch_HeatHaze_01` i inne szablony bez tekstury (zniekształcenie powietrza) nie są rysowane;
- zderzenia tylko z ziemią pod cząsteczką; `RelativeSpinPivot`, `VelocityDirectionFrom`, `Revolution`,
  `BlendBetweenSubdivisions`, rozgrzewka emitera nie są odgrywane; obrót quada z osi x `SpinsPerSecond`.
- zgadywane płomienie portu (`drawFires`) nie są rysowane, gdy jest mapa efektów; światła zostają.

**Log:** `fx: world effects started N, stopped N, on N, emitters N, particles N` (co najwyżej co 5 s),
`fx: effect eff_item_torch_01 at … (gCEffect_PS, entity in range): spawn VFX_… (25 max, 5/s)` (każda nazwa raz).

## Dźwięki otoczenia z `g3.ams` (Fix 504–505)

Według `Game.dll` (`gCAmbientModule`, `gCAmbientSequencer`, `gCAmbientLibrary`, `gCAmbientSoundList`):

- **Pora dnia** (0x100d6860, przy zmianie godziny): 6–7 Morning (0), 8–19 Day (1), 20–21 Evening (2), reszta Night (3).
  W `g3.ams` nie ma dźwięków wieczoru, więc 20–21 jest cicho (tak jak w grze).
- **Środowisko** (`UpdateEnvironment` 0x101b7c00): drzewa `eCSpeedTree_PS` rejestrują się przy wejściu w zasięg
  przetwarzania (`OnEnterProcessingRange` Engine 0x10216d20 → `Register` 0x101b7a20) ze swoim `AmbientEnvironment`
  (0 Forest, 1 Meadow, 2 Plain, 3 Mountain, 4 Coast, 5 Town); wygrywa typ z największą liczbą drzew, jeśli jest ich
  więcej niż 4, inaczej Plain.
- **Klimat**: `eCWeatherAdmin` +0x290 – klimat środowiska pogody (`WeatherStates.g3ws`) o największym udziale; 0
  Mediterranean, 1 Arctic, 2 Desert, 3 Cave.
- **Sekwencer** (`Process` 0x101ba9a0): rekord środowiska `klimat × 6 + środowisko`; mniej grających niż
  `MinNumSounds` – nowy dźwięk od razu; inaczej po odczekaniu, gdy grających mniej niż `MaxNumSounds` i losowa liczba
  ≤ `SpawnProbability` – nowy dźwięk, potem nowe opóźnienie losowe z `MinSpawnDelay`–`MaxSpawnDelay`.
- **Dźwięk** (`SpawnSound` 0x101baac0): losowy z pasujących (klimat, środowisko, pora), każdy liczony `Weight` razy
  (`FindSounds` 0x101bea20), w środku losowego zarejestrowanego drzewa (`FindObject` 0x101b9b40), najwyżej 16 kanałów
  (`Init` 0x101ba5f0), `PlaySample3D` z `Volume`, `MinDistance`, `MaxDistance`.

**Nasze (nie z plików):**
- klimat: dopóki port nie czyta `WeatherStates.g3ws` – według krainy (Nordmar Arctic, Varant Desert, reszta
  Mediterranean);
- głośność: `Volume × MinDistance / odległość` (najwyżej `Volume`) – zwykłe wygaszanie dźwięku 3D w FMOD,
  interpretacja; urządzenie dźwięku portu wygasza liniowo;
- drzewa liczone w promieniu `Entity.ROI` (4000) od bohatera, przeliczane dwa razy na sekundę; środek drzewa = środek
  jego modelu;
- szum wody przy brzegu i rzekach (`UpdateWaterSounds` 0x101bab90: `water_coast_01.ogg` według odległości od oceanu
  z nawigacji) – jeszcze nie;
- dotychczasowe tła portu (dzień, noc, wiatr) i losowe ptaki grają tylko bez `g3.ams`.

**Fix 505:** efekty `gCEffect_PS` i drzewa czytane też z obiektów statycznych sektorów (wcześniej tylko z lokacji).

**Log:** `ambient: …g3.ams: 28 sounds, 24 environments`, `ambient: climate …, environment … (trees a/b/c/d/e/f), Day:
N sounds (gCAmbientSequencer)` przy każdej zmianie, `ambient: bird_01.wav at N cm, volume …, playing n/max` (pierwsze 30).

## Głos i dźwięki bohatera (Fix 517–519)

Kwestie mówi `StartSaySVM` przez opakowanie 0x1000baf0: działa też dla gracza (bez ruchu twarzy), głos bohatera to
`Player` (`SVM_Player_<klucz>[_NN]_<Język>.ogg`). Przed kwestią 0x1000bc20 sprawdza `IsHumanoid` i przerwę według
kategorii (czasy z `.rdata`, kategorie nieodczytane – port ich nie stosuje).

**Walka:**
- `StartSayAargh` (0x100528a0): wspólny licznik 0x10118a88. Stan 0 → `AARGH_00`, dalej 1 albo 2
  (`GetRandomNumber(100) > 49` → 2); stany 1 i 2 → `AARGH_01` / `AARGH_02`, dalej 0 albo 2 (< 50 → 0). Wołają go
  `_AI_QuickStumble` (0x100489c0), `_AI_Stumble` (0x1004aaf0), `ZS_SitKnockDown` (0x10023530), `PipiStumble`,
  `ZS_Stunned` – tylko dla `IsHumanoid`.
- `DOWN`: `ZS_Unconscious` (0x10026cd0), `ZS_LieKnockDown` (0x10026a30), `ZS_PiercedKO` (0x10026630).
- `DEAD`: `ZS_RagDollDead` (0x1001c4a0), `ZS_PiercedDead` (0x1001b2d0).
- Port: `HitEvent::knockedOut` i `ICombatEvents::onKnockedOut` (ogłuszenie zamiast zachwiania), `FightImpl::shout`
  z bohaterem (głos `Player`, miejsce bohatera). Log: `fight: hero StartSaySVM <klucz> (Player)`.

**Czynności:**
- `CanOpen` (0x1006cfe0), zamki: klucz potrzebny i trudność < 1 albo > 3 → `NeedKey`; trudność > 3 → `Impossible`;
  bez wytrycha → `NeedLockpick` (bez klucza) / `NeedKeyOrLockpick`; bez `Perk_LockPick_1` → `NotEnoughLP` (napis
  0x10102bac), bez `_2` / `_3` → `TooHard` (0x101001b0). Obok komunikaty `HUD_MissingItem_Interact` /
  `HUD_MissingSkill`.
- `PS_Interact` (0x1006da40): z przeciwnikami (licznik > 0) → `HUD_NotDuringBattle` i `StartSayDoesntWork`
  (0x1006f660: `DoesntWork_00..02` losowo). Kapliczka (UseType 0x6b): `Innos_chosen` przy posągu z „Beliar” w nazwie,
  `Beliar_chosen` przy „Innos”, `Adanos_chosen` przy którymkolwiek → `No` i `ContinueRoutine`. Port sprawdza nazwę
  modelu zamiast nazwy encji. Wyczerpana żyła rudy (0x43) i pusty skarb (0x57) → `StartSayNothingToGet`
  (0x1006f560) – port tych czynności nie ma.
- `OnPlayerSynthRecipe` (0x1006a9f0): liczba możliwych 0 → `MissingIngredients` + `HUD_NoIngredients`; < 0 →
  `NotEnoughLP` + `HUD_MissingSkill`.
- Reszta kwestii bohatera z listy wywołań 0x1000baf0 (port nie ma tych systemów): `MissingItem` (łuk bez strzał,
  `OnPlayerUseQuickSlot` 0x10064450, 0x10002550), `LastOneGone` (`PS_Ranged_Shoot`), `PickBroke`
  (`PS_Interact_Chest`), `TooHeavy` (`OB_Light/Medium/Heavy`), `NotEnoughLP` (`OnPlayerUseStack`: trucizna bez
  `Perk_PoisonBlade`), `Impossible`/`TooHard` (magia, oswajanie).

**Woda i ruch (`Game.dll`):**
- `gCCharacterMovement_PS::CheckChangedMovementStates` (0x100e5cd0): zanurzenie > 1 → `OnFloorMaterialChanged(3)`
  (podłoże Water, kroki `eff_step_human_*_water_01` = `sfx_ani_swim_*`). Tryb 7 (pływanie): woda w miejscu głębsza niż
  `SwimDepth` i zanurzenie co najmniej progu brodzenia, albo zanurzenie ≥ `SwimDepth` (pływający: `SwimDepth − 10`);
  tryb 10 (brodzenie): zanurzenie ≥ progu (`max(SwimDepth − 50, 85)`; odczyt progu niepewny – Ghidra miesza zmienne).
- `SetEffectsByMode` (0x100e7c50): tryb 12 `eff_ani_slide_<materiał>` (zapasowo `_earth_01`), 7
  `eff_ani_swim_waves_01` (przesunięcie y −128), 10 `eff_ani_wade_waves_01` (y 113 albo `max(SwimDepth − 50, 85)`).
  Te efekty są tylko wizualne (w `g3.efm` bez dźwięku).
- `OnItemTouchesLevel` (Script_Game.dll 0x100b5c20) dla wody (Fix 1683): `eff_col_arrow_` + materiał poziomu (`GetPhysicMaterial`) + `_01`;
  materiał wody to 3 (`Water`), więc `eff_col_arrow_water_01`. Tak przy `PSInteraction::GetSpell` = None, inaczej `eff_col_weaponhitslevel_…`.
  Strzał innej postaci niż bohater tylko do 500 cm od niego. Czy tafla wody wywołuje to zdarzenie, nieodczytane.
- Wysokość fal pływania (Fix 1680): przesunięcie (0, −128, 0) (0x103084cc) + `StartLocationOffset` szablonu (0, 285, 0) = 157 cm
  nad stopami; przy `SwimDepth` 155 to 2 cm nad taflą, czyli początkiem encji są stopy. Brodzenie: 113 (0x103084c8; NPC
  `SwimDepth` − 50, nie mniej niż 85, 0x103084c0 / 0x10308278) + 5 cm z szablonu; `SetOffset` nie jest wołany
  nigdzie indziej niż przy zmianie trybu, więc jak fale trafiają na taflę płytszej wody, nie wiadomo.
- `gCAmbientSequencer::UpdateWaterSounds` (Game.dll 0x101bab90): odległość od oceanu to
  `max(0, odległość XZ od środka − promień)`; dla rzek stosunek odległości 3D do `1,25 × promień`. Gdy aktywne:
  `water_coast_01.ogg` przy odległości < 10000 cm, głośność `(1 − d/10000) × 0,3`;
  `water_oceanwaves_01.ogg` przy < 2000 cm, `(1 − d/2000) × 0,2`;
  `water_river_01.ogg` przy stosunku ≤ 1, `(1 − r × 1,4) × 0,18`.
  Port czyta strefy `gCWaterZone_PS` z komórek `.node`; środek wyznacza macierzą encji i `RadiusOffset`, a promień
  jako pierwiastek z `SquareRadius`.
- `OnMovementModeChanged` (Script_Game 0x100adbf0): tryb 13 (upadek) → 7 daje `ZS_DiveIn` (0x100af3e0), a ten
  `eff_ani_dropinwater_01` (`sfx_ani_fallinwater_01`). Upadek na ziemię: czas spadania t > 0,9 s (0x101075a0) →
  obrażenia `floor((t − 0,9)² · 160)` (0x10107660; potęga 0x100af980, `floor` 0x100c9710); z `Perk_Acrobatic`
  połowa i `ZS_Acrobat`; życie < 1 i `IsDeadlyDamage` → `ZS_RagDollDead`, inaczej `ZS_HeavyLand`. Port tego nie ma
  (własna grawitacja).
- Port (Fix 519): części wody modeli w osobnej liście kolizji (`World::waterHeight`), kroki na wodzie przy
  zanurzeniu > 1 cm, plusk przy przejściu stóp przez powierzchnię w spadaniu nad wodą ≥ 200 cm. Log: `collision: …
  water N`, `hero steps in water: N cm deep`, `hero dives in: …`.

## Wytrych, upadek, pływanie, głazy orków (Fix 520–523)

**Wytrych – `_AI_Unlock` (`Script_Game.dll` 0x1004ca20).** Zamek z kluczem, który bohater ma (`KeyAmount`, co
najmniej 1), otwiera się od razu (`eff_ani_chest_unlock_01` dla `UseType` 0x65). W przeciwnym razie:
`GO_LockpickUsed` (`PrintGameMessage`, ton 2), `eff_event_lockpick_01`, usunięcie jednego `It_Key_Lockpick`
(`AssureItems` + `DeleteItems`). Ryzyko, gdy `Difficulty` = 1 i brak `Perk_LockPick_2` albo `Difficulty` = 2 i brak
`Perk_LockPick_3`: wtedy `GetRandomNumber(100) > 0x46` (70) daje porażkę. Bez ryzyka zamek się otwiera
(`Status` = 1). `PS_Interact_Chest` (0x10070210): gdy po `_AI_Unlock` `Status` nadal 0 – SVM `PickBroke`,
`FUN_100079a0`, `PS_Interact_End`. Wymagania wcześniej sprawdza `CanOpen` (0x1006cfe0, Fix 518).

**Upadek – `OnMovementModeChanged` (0x100adbf0).** Z trybu 13 (spadanie) na ziemię: `t` = czas stanu `ZS_Fall`.
Gdy `t > 0,9` (0x101075a0): obrażenia `floor((t − 0,9)² · 160)` (0x10107660; `pow` 0x100af980, `floor` 0x100c9710),
z `Perk_Acrobatic` połowa i `ZS_Acrobat` (0x100aec20), `AddHitPoints(−dmg)` (0x10035b50). HP < 1 i
`IsDeadlyDamage` (0x1002da00) → `ZS_RagDollDead`, inaczej `ZS_HeavyLand` (0x100ae9b0, `GetAni` z akcją 0x3c).
Bez obrażeń w trybie boga, przy efekcie stanu 0x80 i gatunku 0x17. Z trybu 13 do 7 (pływanie): `ZS_DiveIn`
(0x100af3e0, `eff_ani_dropinwater_01`, potem `PS_Swim`); stała 0x10107658 = 7,45 s dotyczy nauki `Perk_Acrobatic`.
Grawitacji gry (PhysX w `Engine.dll`) nie czytamy – port: 2200 cm/s².

**Pływanie – `gCCharacterMovement_PS` (`Game.dll`).** Pola (eksportowane akcesory): `StepHeight` +0x1c,
`ForwardSpeedMax` +0x20, `SlowModifier` +0x44 (0,375), `FastModifier` +0x48 (1,5), `SneakModifier` +0x4c,
`SteepGroundAngleMin/Max` +0x50/+0x54, `SlideSpeedMax` +0x70, `JumpStartUpVelocity` +0x80, `SwimDepth` +0x8c (200),
tryb ruchu +0x100, poprzedni +0x104. `CheckChangedMovementStates` (0x100e5cd0): zanurzenie > 1 → podłoże = woda (3);
pływanie (7), gdy (`SwimDepth` ≤ +0xa0 − +0x9c i zanurzenie ≥ `StepHeight`) albo zanurzenie ≥ `SwimDepth`, albo
pływający i zanurzenie ≥ `SwimDepth` − 10 (0x10308188); brodzenie (10), gdy zanurzenie ≥ `StepHeight` (dla encji
z zestawem 0x16; inaczej 85, 0x10308278). Wyjście z wody: poprzedni tryb albo 4. `GetSpeedByMode` (0x100e9450):
2 → `SneakModifier`, 3 i 10 → `SlowModifier`, 5 → `FastModifier`, 14 → 0, pozostałe (także 7) → 1,0.
`SetSpeedByMode` (0x100e9390) wpisuje ten mnożnik do +0x160, a `GetCurrentMaxSpeedOfDir` (0x100eb800) mnoży przez niego
`ForwardSpeedMax` / `StrafeSpeedMax` / `BackwardSpeedMax` (+0x20 / +0x24 / +0x28); nachylenie (+0x380) nie działa w
trybach 6, 7, 8, 13. Pływanie ma więc pełną prędkość biegu i nie zna sprintu ani chodu (Fix 1657).
Wysokość pływającego – `PutToGround` (0x100e94f0): zamiast dna powierzchnia − `SwimDepth` (0x100e97e9: +0xa0 − +0x8c), gdy
postać nie jest pod dnem. Wygładzanie jak na lądzie: `e = Δ²/100000`, `f = (4e + 1)/(e + 1) · dt/(k · 0,025)`,
`k = 2 + 8·(1 − prędkość/ForwardSpeedMax)` w granicach 2–10 (0x102bc524, 0x10308008), `y = (y + f·cel)/(1 + f)`.
Skok (tryb 6) i utrata podłoża: `k = 2`.

**Głazy orków.** `gEUseType_OrcBoulder` = 102; akcje `gEAction_TiltOrcBoulder` 110, `HoldOrcBoulder` 111,
`LiftOrcBoulder` 112. Funkcje `ScriptUseFunc` dostają akcję i porównują siłę (`FUN_10033540`: `GetStrength`
gracza): `OB_Light` (0x100777b0) 111 → 100, 112 → 150; `OB_Medium` (0x100778e0) 150/200; `OB_Heavy` (0x10077a10)
200/250; `OB_Faring_Boulder` (0x10077b40) 200/250 i przy 112 zdarzenie `Faring_Boulder_Success`. Za mało siły:
SVM `TooHeavy`. Stany: `PS_Interact_TiltOrcBoulder` 0x100765b0, `HoldOrcBoulder` 0x10076c70, `LiftOrcBoulder`
0x10077210 (pętle i wywołania zwrotne obok – nieczytane).

## Ruch i czynności – pełny odczyt (Fix 636–642)

**`OnMovementModeChanged` (`Script_Game.dll` 0x100adbf0), wszystkie przejścia:**
- Na początku: gracz (gatunek ≠ 0x17) → `SetTreatWaterAsSolid(false)`. Flaga „leży” = zadanie `ZS_PiercedKO`,
  `ZS_LieKnockDown` albo zawierające `ZS_Unconscious`.
- 13 → 7 (upadek do wody): gracz z czasem stanu > 7,45 s (0x10107658) i bez `Perk_Acrobatic` → `TeachSkill`,
  `GO_Learned` + `FO_It_Perk_Acrobatic`; potem `ZS_DiveIn`.
- 13 → 10 (upadek do płytkiej wody): poprzednie zadanie z `ZS_Attack` → `ZS_Attack`; gracz w rozmowie → `ZS_Talk`;
  inaczej `ContinueRoutine`.
- 13 → ziemia: tryb boga, efekt stanu 0x80 albo gatunek 0x17 → bez obrażeń. `t` = czas stanu; `t > 0,9 s`
  (0x101075a0, double) → `dmg = (int)floor((t − 0,9)² · 160)` (0x10107660). Gdy `dmg ≠ 0`: z `Perk_Acrobatic` (i nie
  leży) `dmg /= 2` i `ZS_Acrobat`; `AddHitPoints(−dmg)` (0x10035b50 = `GetHitPoints` + `SetHitPoints` 0x100358c0,
  przycięte do 0…max). Z akrobatyką **bez** alternatywnego balansu (bajt 0x1ea ustawień) koniec – śmierci się nie
  sprawdza. Inaczej `GetHitPoints < 1` i `CanBeKilled` (0x1002da00) → `ZS_RagDollDead` (ostatni napastnik =
  bieżący). Potem z akrobatyką albo leżący – koniec, inaczej `ZS_HeavyLand` (napis 0x10105d10). Bez obrażeń: leżący –
  nic; poprzednie `ZS_Attack` → `ZS_Attack`; gracz w rozmowie → `ZS_Talk`; inaczej `ContinueRoutine`. `ZS_Land`
  (0x100ae740) nie jest stąd wołany.
- 12 → inny niż 6/7/13: jak wyżej (`ZS_Attack` / `ZS_Talk` / `ContinueRoutine`). 7 → inny niż 12/13: gracz
  `FullStop` i `ContinueRoutine`, NPC `FullStop`.
- Wejście w 13 → `ZS_Fall`, w 12 → `ZS_Slide`, w 7 (nie z 10) → gracz `PS_Swim`, **NPC `ZS_RagDollDead`**
  (`CanSwim` 0x100bd420 zawsze 0 – postacie nie pływają; port nie wprowadza NPC do głębokiej wody).
- `CanBeKilled` (0x1002da00): fałsz przy `Immortal`; dla gracza i postaci `gENPCType` 3 na Easy/Medium, gdy poziom
  gracza < 3 i nie jest przemieniony. Przy upadku bohater bez tej możliwości zostaje z 0 HP.

**Stany ruchu.** `ZS_Fall` (0x100ae560): `ForceNextPose`, akcja 0, `AniState` 2, pętla `GetAni(…, 0x3c)`.
`ZS_HeavyLand` (0x100ae9b0) i `ZS_Land`: ruch `GetAni(…, 0x3c)` raz, potem `ZS_Talk` (gracz w rozmowie) albo
`ContinueRoutine`. `ZS_Acrobat` (0x100aec20): `sAICombatMoveInstr` z akcją 0x3c, potem `ContinueRoutine` (port nie ma
tego ruchu – nazwy nieodczytane). `ZS_Slide` (0x100aee00): `ResetAll`, `ResetInteraction`, akcja 0x3b (59), `AniState`
2 → `ZS_Slide_Loop` (0x100aef10): wywołanie `OnSlide`, pętla `GetAni(…, 0x3b)`. `OnSlide` (0x100af0e0): klawisz 0x39
(spacja – skok) przy czasie stanu > 0,6 s (0x101074e8) → `PS_Slide_Jump` (0x100af1d0) → `_AI_Jump`. `ZS_DiveIn`
(0x100af3e0): `StopEffect`, `eff_ani_dropinwater_01`; gracz: `TransformBack` (gatunek ≠ 0), `ResetAll`, akcja 0,
`AniState` 0x1c, `HoldStacks(-1,-1)`, przedmiot w lewej ręce (`gESlot` 2) o `UseType` 24 (pochodnia) usunięty, ruch
`GetAni(…, 0x3c)`, potem `PS_Swim`; NPC → `ZS_RagDollDead`. `PS_Swim` (0x100af700): fokus wyczyszczony,
`EnableStatusEffects(1,false)`, zatrzymany `eff_magic_firespell_target_01` (płonący gaśnie), jak wyżej `TransformBack`,
`ResetAll`, `HoldStacks(-1,-1)`, pochodnia usunięta → `PS_Swim_Loop` (pusty).

**Zsuwanie – `gCCharacterMovement_PS` (`Game.dll`).** Właściwości (nazwy z setterów `gCCharacterMovement_PS::Set*`):
`ForwardSpeedMax` +0x20, `TurnSpeedMax` +0x2c, `TurnSpeedModifier` +0x30, `MoveAcceleration` +0x34,
`MoveDecceleration` +0x38, `TurnAcceleration` +0x3c, `TurnDecceleration` +0x40, `SlowModifier` +0x44,
`FastModifier` +0x48, `SneakModifier` +0x4c, `SteepGroundAngleMin` +0x50, `SteepGroundAngleMax` +0x54,
`WalkDownSpeedScale` +0x58, `SensorMinSlideAngle` +0x60, `SensorInertia` +0x68, `SlideInertia` +0x6c,
`SlideSpeedMax` +0x70, `GroundSlopeTransInertia` +0x74, `AniVelocityInertia` +0x78, `JumpStartUpVelocity` +0x80,
`JumpSteerScaleFactor` +0x84, `FallSteerScaleFactor` +0x88, `SwimDepth` +0x8c, `LastFallVelocity` +0x94.
- `CalcGroundSlopeTransScale` (0x100ebc80) → +0x380: kąt normalnej podłoża do pionu `a`, `frac = (a − Min)/(Max −
  Min)`. W stronę spadku (iloczyn z kierunkiem celu ≥ 0): `a ≤ Min` 1, do Max `frac·WalkDownSpeedScale + 1`
  (0x10308018 = 1,0), ponad Max `2·WalkDownSpeedScale`. Pod górę: 1, `1 − frac`, 0. Bez zestawu 0x16 najmniej 0,3.
  Wygładzanie normalnej (Fix 1635): `n += (podłoże − n) · dt / GroundSlopeTransInertia` (0,15 s we wszystkich
  szablonach), potem do długości 1; czynnik z 0x103080a8 = 4 i 0x103080b0 = 100000 dla normalnych jest równy 1.
  `GetCurrentMaxSpeedOfDir` (0x100eb800) mnoży przez skalę prędkość ruchu.
  `GetGroundSlopeTransScale` w trybach 6, 7, 8, 13 daje 1.
- `CanSlide` (0x100ea700): tylko z zestawem 0x16, bez flagi zestawu 5 (+0x1d0), +0x3c8 ≤ 0, nie w trybie 7, bez
  flagi +0xfc&4; podłoże wyżej niż stopy o > 2 (0x102bc524) → nie. `ratio = prędkość / ForwardSpeedMax` (w trybie 13
  = 1). Gdy nie (`cel zmieniony` i skala ≤ 1) i nie `a ≤ Max` → tak. Inaczej: cel zmieniony, skala < 0,3 (0x103080bc)
  i prędkość < `ForwardSpeedMax · 0,1` (0x10308130) → tak; skala ≥ 0,05 (0x103082b8): skala ≤ 1 → nie, `frac ≤ 0,7`
  (0x10308078) → nie, `ratio ≤ 0,3` → nie; reszta → tak.
- `SetMovementMode(12)` (0x100e7630): `SlideStartedFrontally` = normalna podłoża · kierunek patrzenia < 0,
  `PutToGround`. `ProcessPhysicsMovements` (0x100e5110): prędkość powyżej `SlideSpeedMax` przycinana. Efekt
  (`SetEffectsByMode`): `eff_ani_slide_` + `GetMaterialName`, zapasowo `eff_ani_slide_earth_01`.
- `CheckChangedMovementStates` (0x100e5cd0), tryb 12: `CanSlide` już nie pytane. Czas utknięcia (+0x398) rośnie, gdy
  postać przesunęła się w klatce o mniej niż 2,0 cm, inaczej 0. Koniec: utknięcie > 0,5 s, czas hamowania (+0x3c4)
  > 0,2 s (0x10308168) albo wygładzony kąt < 10° (0x10308008). Po utknięciu +0x3c8 = 2,0 s bez nowego ślizgu, liczone
  dopiero po przekroczeniu 50 cm/s (0x103084d8 = 2500, kwadrat). Podłoże do 2 × `StepHeight` niżej to jeszcze nie spadanie.
- `ProcessPhysicsMovements`, tryb 12: obrót w stronę normalnej (przeciwnej, gdy zaczął przodem pod górę); na podłożu do
  chodzenia i kącie < 0,7 · `SteepGroundAngleMax` (0x10308450) hamowanie: prędkość · (1 − t/0,2)²; na zbyt stromym czas
  hamowania 0. Drążek dodaje ruch, gdy nie jest skierowany pod górę.
- `ZS_Slide_Loop` (0x100aef10): `GetAni` akcji 59, faza 4 (Begin) albo 6 (End, gdy zaczął przodem pod górę), w pętli.
- Port (`Viewer::slopeUpdate`, `slideUpdate`, Fix 1635–1636): jak wyżej; „cel zmieniony” = drążek wychylony. **[zgad]**
  Przyspieszenie na zboczu `981·sin(a)` bez tarcia (fizyka PhysX nieodczytana); efekt po ślizgu gaśnie (żywe cząsteczki
  dożywają). **[nasze]** próg utknięcia 2 cm liczony na 1/60 s, niezależnie od liczby klatek. Drążek w czasie ślizgu
  nic nie robi (nieprzeniesione).

**`PS_Interact` (0x1006da40) – warunki przed czynnością** (gracz; przy wrogach `HUD_NotDuringBattle` i
`StartSayDoesntWork`). Komunikaty w linii gry tonem 13: `HUD_MissingItem_Interact` + nazwa, `HUD_MissingSkill` z
`$(name)`. Kwestie przez 0x1000baf0:

| UseType | Stan | Warunek | Odmowa |
|---|---|---|---|
| 57 Anvil | `PS_Interact_Anvil` | przepis `Craft` 3 (`FUN_1006cb20`), `It_Hammer_Smith` | `HL_Recipes_SMT` + `CantProduce`; `FO_It_Hammer_Smith` + `MissingItem` |
| 59 GrindStone | `…_GrindStone` | `Perk_SharpenBlade`, broń `DamageType` 2 (`FUN_1006cc70`) | `HUD_MissingSkill` + `DoesntWork_00`; `HUD_BladeWeapon` + `MissingItem` |
| 60 Cauldron | `…_Cauldron` | przepis `Craft` 7, `It_Scoop` | `HL_Recipes_Cooking` + `CantProduce`; `FO_It_Scoop` + `MissingItem` |
| 62 Alchemy | `…_Alchemy` | przepis `Craft` 5 | `HL_Recipes_ALC` + `CantProduce` |
| 64 Bookstand, 99 Stoneplate | `…_Bookstand`, `…_Stoneplate` | `UsedByPlayer` → `BS_NothingNew` | – |
| 67 PickOre | `…_PickOre` | `UsedByPlayer` → `StartSayNothingToGet`; `It_Pickaxe` | `FO_It_Pickaxe` + `MissingItem` |
| 72 SawLog | `…_SawLog` | `It_Saw` | `FO_It_Saw` + `MissingItem` |
| 87 PirateTreasure | `…_PirateTreasure` | pusty wygenerowany łup → `NothingToGet`; `It_Shovel` | `FO_It_Shovel` + `MissingItem` |
| 100 OrcDrum | `…_OrcDrum` | 2× `It_DrumStick` | `FO_It_Drumstick` + `MissingItem` |
| 101 Door, 106 Chest | `…_Door`, `…_Chest` | `CanOpen` (0x1006cfe0); otwarte drzwi – nic | (Fix 518) |
| 107 Shrine | `…_Shrine` | wybrany bóg (Fix 518) | `No` |
| 61, 74, 80, 83–86, 88, 102, 116 | Barbecue, SleepBed, SitThrone, SitStool, SitBench, UseWaterpipe, DrinkWaterBarrel, Campfire, TiltOrcBoulder, Talk | brak | – |

`UseType` 58 (Forge) i 75 (SleepGround) nie mają gałęzi dla gracza (`ContinueRoutine`); ich stany
(`PS_Interact_Forge`, `_SleepGround`) są tylko zarejestrowane. Stany czynności: narzędzie (`_AI_HoldItems`), akcja
(`_AI_ChangeAction` / `_AI_Action` / `_AI_AniStateAction`), `UseFunc` niepusty → `SetGameEvent(UseFunc)` gracza, potem
`PS_Interact_Loop` (Barbecue, SawLog, OrcDrum, Waterpipe, Campfire), `PS_Interact_WaitForExit` (siedziska) albo
`PS_Interact_End` (PickOre, DrinkWaterBarrel). `PS_Interact_PickOre` (0x10072830) →
`GeneratePickOreInventory` (0x10072d60) dla `TreasureSet1..5` żyły: zestaw o `gETreasureDistribution` 6 (Mining;
kolejność: Plunder, Unique, Trophy, Weaponry, Trade_Generate, Trade_Refresh, Mining, Pickpocket, Trade_NotRandom) –
każdy stos, ilość ×2 z `Perk_Mining`, `GO_Mining` (`$(value)`, `$(name)`, ton 3), `CreateItems`; potem
`UsedByPlayer = true`.

Ruchy tych stanów (Fix 1693): PickOre – `_AI_HoldItems("It_Pickaxe", "")` (lewa ręka), `_AI_Action(98, 10)`: 10 s czasu
stanu, potem ruda; Barbecue (0x10071db0) – puste ręce, akcja 94; SawLog (0x100736b0) – piła, akcja 106; OrcDrum
(0x10073ac0) – dwa `It_DrumStick`, akcja 85; Stoneplate (0x10073440) – akcja 97, `GetAni` zagrany raz, potem stan z
`UseFunc`, a przy pustym `BS_NothingNew`. Port: kilof wypada z rąk po przerwaniu i żyła zostaje cała; dźwięk i iskry z
klatek ruchu (Fix 1617). **[zgad]** tablica: `Begin` i jedna pętla; stany z `UseFunc` tablicy nieobsłużone.

`PS_Interact_Campfire` (0x10075760): `_AI_HoldInventoryItems -1 -1`, `_AI_AniStateAction`
SitGround (79), `AssureItems` `It_Stick` i `It_Meat` (po 1), `HoldStacks(It_Meat, It_Stick)` (mięso w lewej, kij w
prawej), `_AI_ChangeAction` Fry (73), `UseFunc`, `GUI2::OpenFry`, `PS_Interact_Loop`. `PS_Interact_PirateTreasure`
(0x100742a0): `AssureItems It_Shovel`, `HoldStacks(It_Shovel, -1)` (łopata w lewej), `GeneratePlunderInvFromTreasureSets`.

Okno smażenia (Fix 834, 1157): `gCGUIManager::OpenFry` (Game.dll 0x1007bf30) pokazuje okno ekwipunku na stronie 0xe
(`FUN_1008b340(0xe)`); strona to `gCHUDPageTransform2` (konstruktor 0x1008a190, lista `gCHUDListCtrlInvTransforms`).
Wybór stosu (`FUN_1008a4f0`, komunikat -0x72): ilość 1, a przy stosie > 1 sztuki i trybie strony 3 okno z suwakiem
(`FUN_1007e210`: `SetRange(1, ilość)`, `SetPos(ilość)`; tytuł `HL_Transfer`, przyciski `HUD_Ok` / `HUD_Cancel`; OK →
pozycja suwaka, Anuluj → nic). Potem `OnPlayerTransformStack` (Script_Game 0x1006a8d0): na stronie 0xe
`OnPlayerFryStack` (0x1006a740, argument {stos, ilość}): `It_Meatbug_Raw` → `CreateItems(It_Meatbug_Fried, ilość)`,
`It_Meat_Raw` → `CreateItems(It_Meat_Fried, ilość)`, potem `DeleteItems(stos, ilość)`; na innych stronach
`ApplyQuality` (0x10068040: trucizna, błogosławieństwo, ostrzenie); na końcu `ArrangeStacks`. Skrypt nie gra dźwięku.
Że tryb 3 to strona smażenia – zgadywane (pole +0x1a4 strony nie jest ustawiane w odczytanym kodzie). `PS_Interact_TiltOrcBoulder` (0x100765b0): pusty `UseFunc` → `OB_Light`, dalej
`PS_Interact_HoldOrcBoulder` → `PS_Interact_LiftOrcBoulder` → `…_Loop`, każdy może skończyć `PS_Interact_End`.

## Statystyki startowe, broń, wytrzymałość i szybkość ciosu (Fix 527–530)

### Statystyki startowe (Game.dll)

- `gCPlayerMemory_PS::CreateAttributes` (0x1014f1c0) tworzy statystyki `gCStat` HP, MP, SP i atrybuty `gCAttribute`
  STR, DEX, INT, SMT, THF, ALC, PROT_BLADE, PROT_IMPACT, PROT_MISSILE, PROT_FIRE, PROT_ICE, PROT_LIGHTNING.
  `ApplyDefaults`: BaseValue 100, Modifier 0, BaseMaximum 100 – prawdziwe wartości startowe są w danych.
- `gCPlayerMemory_PS::Read` (0x1014e580): przy wersji > 4 `ReadAttributes` (0x1014f580) – liczba, potem dla każdego
  nazwa (bCString) i obiekt właściwości (Tag, BaseValue, Modifier; statystyki także BaseMaximum, MaximumModifier).
- Wartość = BaseValue + Modifier (`gCAttribute::GetValue`), maksimum statystyki = BaseMaximum + MaximumModifier.
- Inne właściwości: XP (+0x54), LPAttribs (+0x58), LPPerks (+0x5c), Chapter (+0x94).
- `Script_Game.dll` nie ustawia wartości bazowych przy nowej grze (tylko `AddBaseValue` przy nauce).

### Obrażenia broni

- AssessHit (0x1002b580): cios = `DamageAmount × DamageHitMultiplier` (gCDamage_PS broni, rzutowanie na liczbę
  całkowitą `FUN_100c9970`), dalej premie i ochrona (`rules::heroBlow`, `afterProtection`).
- Szablon: `gCDamage_PS` DamageAmount (+0x1c), DamageManaMultiplier (+0x20), DamageHitMultiplier (+0x24),
  DamageType (+0x14), ManaUsed (+0x28); wymagania `gCItem_PS` ReqAttrib1..4Tag/Value.

### Koszt wytrzymałości (AddStaminaPoints w poleceniach `_AI_*`)

| Polecenie | Adres | Koszt |
|---|---|---|
| `_AI_Attack`, `_AI_QuickAttack`, `_AI_PierceAttack`, `_AI_SimpleWhirl` | 0x100381a0, 0x10048340, 0x10047210, 0x1004c4a0 | −10 (−12 przy Alternative Balancing, bajt ustawień +0x1ea) |
| `_AI_PowerAttack`, `_AI_HackAttack` | 0x10047c30, 0x10042ee0 | −20 |
| `_AI_WhirlAttack` | 0x1004dc20 | −40 |
| `ZS_EvadeLeft/Right/Forward/Backward` | 0x100401d0–0x10040d10 | 0 (nikt ich nie woła – Fix 1625) |

### Szybkość ruchu walki (`FUN_100042a0`)

Wynik idzie do `sAICombatMoveInstr` jako szybkość ruchu, po opłaceniu kosztu wytrzymałości.

**Zwykły tryb (i NPC):** stała szybkość dla akcji, wytrzymałość nie ma wpływu. Atak: 0,6 (lewa ręka pusta, tarcza,
pochodnia albo dwie 1H), 0,7 (2H, topór, kostur, halabarda), inaczej 1,0 (1,4 dla gatunku 2). Silny atak 1,5 / 1,0
(0,7 ork, 0,9 dwie 1H). SimpleWhirl i Stumble 1,3. Parada 1,3 (2,3 przy fladze ustawień +0x1eb). Zachwiania 2,0/1,5/1,0.
Rzucanie 1,6. Potem: chory NPC ×0,75 (0x101075e0), powód ataku Arena na trudnym ×1,25 (0x101075d8).

Mnożniki „potem” (chory, Arena) dotyczą **wszystkich** akcji, także dystansowych i rzucania. Napinanie kuszy (0x2b) u NPC to 1,5 (0x10107638). Port: `rules::rangedMoveSpeed` (Fix 995).

**Gracz z Alternative Balancing:** baza (jak wyżej) + kara zależna od wytrzymałości (SP):

| Akcja | Próg SP | Kara |
|---|---|---|
| Attack, Parade(R/L) | < 20 / < 50 | −0,10 / −0,05 |
| PowerAttack, HackAttack | < 30 / < 50 | −0,10 / −0,05 |
| QuickAttack(R/L) | < 20 / < 40 | −0,30 / −0,15 |
| SimpleWhirl, PierceAttack | < 20 / < 45 | −0,14 / −0,07 |
| WhirlAttack | < 40 / < 70 | −0,14 / −0,07 |
| ParadeStumble, HeavyParadeStumble, Stumble, PierceStumble | < 15 | −0,10 |
| QuickStumble | < 10 | −0,20 |

Port (`rules::combatStaminaSpeed`): bohater w trybie alternatywnym gra cios z szybkością (baza+kara)/baza – nasze
odczytanie, bo port nie stosuje samej bazy (patrz DoIT.md).

### Ekwipunek startowy i sloty (Fix 531–532)

- `_AI_Attack` nie sprawdza wytrzymałości przed ciosem: `AddStaminaPoints(-koszt)`, potem `GetStaminaPoints` dla
  szybkości (0x100042a0) i zwykły cios. Port nie ma już „zmęczonego ciosu”.
- `gCInventorySlot` (Game.dll): Template +0xc (eCTemplateEntityProxy), Item +0x18 (eCEntityProxy), Slot +0x34
  (gESlot: None, RightHand, LeftHand, EquipLeftHand, Beard, BackLeft, BackRight, Bow, Crossbow, Armor, Belt, Amulet,
  Ring1, Ring2, Ammo, Hair, Head, Body, Helmet – kolejność nazw w Game.dll). `gCInventoryStack`: Amount +0x3c,
  Quality +0x40, QuickSlot +0x44, SortIndex +0x48, Type +0x4c (gEStackType: Normal, Treasure, Merchandise),
  Learned +0x54.

### Start nowej gry (Fix 533–534)

- `OnGameStartUp` (0x100ad180): Chapter 1, rutyna Larsona „Start”, enklawa Ardea, zadanie `Xardas_FindXardas`,
  `SpawnEntity("Ardea_Spawn_Point")`, potem bohater: SetHitPointsMax/SetHitPoints 200, SetManaPointsMax/SetManaPoints
  100, SetStaminaPointsMax/SetStaminaPoints 100 (150 przy +0x1ea == 1), SetStrength 100, SetDexterity 100,
  SetIntelligence 0, SetSmithing 10, SetTheft 10, SetAlchemy 10, SetProtection* 0, LPAttribs 0, `InventoryPopulate`.
- `InventoryPopulate` (0x10079820) → `InventoryAssureStartupItems` (0x100784a0). `PSInventory::AssureItemsEx`
  (Script.dll 0x10006e00): `AssureItems(szablon, jakość, ilość)`, `SetStackHotKey(klawisz, -1 brak)`, `SetLearned`.
  Przedmioty (ilość, klawisz): Fist, It_1H_OrcSlayer_01 (1, 1), It_Torch_Burning (jakość 8, 1, 2), It_Bow_Hunting
  (1, 3), Arrow (50, 4), It_Potion_Health (10, 5), It_Gold 123, It_Key_Lockpick 3, It_Potion_Mana 5, It_Scroll_Light 1,
  It_Scroll_Fireball 3, It_Scroll_HealOther 1; potem stosy wszystkich czarów i perków, nauczone: It_Perk_PotionHP,
  Bow_1, Smith_1, 1H_1, LockPick_1, Sneak_1. Na końcu `EquipStackToSlot(stos Orkowej zguby, 6)`.
- Encja PC_Hero w świecie (sysdyn) ma tylko sloty głowy i ciała i dwa stosy bez szablonu – nie atrybuty ani przedmioty.

## Pokoje z właścicielem, spanie, funkcje silnika (Fix 610–613)

**`AssessActivePerception`** (0x100295f0) po kolei: ważna rozmowa z bohaterem do 2000 cm (`HasImportantInfo`,
0x10030d50), ucieczka (`ZS_Flee`), reakcja na wroga (0x10031470 z powodem `LastPlayerAR`), zjadanie ciała
(`ZS_EatBody`), wróg 0xe, towarzysze (typ członka 5 → powód 0xc), **pokój bohatera (0x1002fca0)**, zagrożenie
(`ZS_Threaten`), 0x1002f780, strażnik bramy (`LastDistToGuardPoint` − 80 → atak z powodem 10), skradanie (0x1002f5b0 →
`ZS_ReactToSneak`), komentarz (`HasCommentInfo` → `StartComment`).

**0x1002fca0** (bohater w pokoju):

- tylko gdy inny jest graczem; nic, gdy jeden prowadzi drużynę drugiego albo bohater przemieniony (poza nastawieniem
  3–5 z 0x1000fbc0);
- strefa bohatera (`GetZone`) z właścicielem (`GetAIZoneOwner`), nastawienie strefy 0x1000f410 ≠ 1, `SecurityLevel` ≠ 0;
- 0x1000f410: poziom 3 – sława polityczna gracza (`GetPoliticalFame` stronnictwa miasta) < 75 → 3; poziom 2 –
  `PlayerFame` miasta < 75 → 3; poziom 1 → 2;
- poziom 2 lub 3 i postać po stronie właściciela (0x1000f620 == 1): gdy |y| kierunku (`GetDirectionTo`) ≤ stała
  0x10107590 → `ZS_ReactToZone`, inaczej nic; w pozostałych przypadkach `ZS_ObserveSuspect`.

**`ZS_ObserveSuspect`** (0x1001e570 / `_Loop` 0x1001e8b0): bez celu i po rozmowie – `ContinueRoutine`; `AIMode` 1;
strażnik bramy → `ZS_Guard`; siedząca (`AniState` 6–9) i widząca cel zostaje (`SetLookAtTarget`), inaczej
`_AI_StandUp` i `SetAlignmentTarget`. Pętla: co 1 s siedząca, która przestała widzieć → od nowa; nie strażnik i cel
dalej niż 700 cm (0x101074c4) → `ContinueRoutine`. Po `TaskTime` > 0x101073ec pilnuje dalej, gdy cel jest w jej
pokoju (strefa typu 1) i nie jest jej przyjacielem, śpi w łóżku do 500 cm (`UseType` 0x4a / 0x4b) albo skrada się
(`AniState` 4) / 0x10001f10; inaczej `ContinueRoutine`.

**`ZS_ReactToZone`** (0x10021dd0): okrzyk `GetLost` (0x1000baf0, po nim 0x10032bd0), `AIMode` 1, `_AI_StandUp`,
`SetAlignmentTarget`, `_AI_SelectWeapon`, callback `OnReactToZone`. Pętla (0x100224c0): co 1 s cel dalej niż 500 cm
(0x10107420) → `_AI_Goto_Ext` do niego. `OnReactToZone` (0x100221c0): blisko – `StopAIGoto`; `TaskPosition` 0 i
`TaskTime` > 0x101073ec: bohater wciąż w strefie z właścicielem i poziomem ≥ 2 → `ISaidGetOutOfHere`,
`TaskPosition` 1, inaczej koniec (0x1001a4d0); `TaskPosition` 1 i `TaskTime` > 0x10107534: wciąż tam → `FullStop` i
atak (0x10031470) z powodem 0xb `Intruder`, inaczej koniec.

**Strefy**: 0x1002fca0 to `AssessPlayerZone`; `GetZoneAttitudeToPlayer` (0x1000f410): właściciel strefy z `PSEnclave`
(miasto) – poziom 3: `GetPoliticalFame` < 75 → 3, poziom 2: `PlayerFame` < 75 → 3, poziom 1 → 2; inaczej (osoba albo brak
miasta) 1 – wtedy brak reakcji. `SendPerceptionEnterZone` (0x10033170): dla postaci z `GetNPCs`, które mogą odebrać
percepcję (0x10031c80), `AssessPlayerEnterZone` (0x10030000): strefa bohatera ≠ strefa postaci, jej miejsce snu leży w tej
strefie, `GetZoneAttitudeToPlayer` ≠ 1, odległość (0x10008bd0) → `FullStop`, cel bohater, `ZS_GotoPlayerZone`.

**Spanie**: `PS_Interact_SleepBed` (0x10075d40) – pochodnia (`UseType` 0x18) odłożona, `_AI_HoldInventoryItems`
(-1, -1), `_AI_AniStateAction` 0x53; bez ważnej rozmowy łóżka (0x10030d50) `PlayerSleep(8)` i `PS_Interact_End`.
`_SleepGround` (0x100760f0) też `PlayerSleep(8)`. `AssessTalk` (0x10030d50) z łóżkiem: gdy encja bez `PSNpc` ma
rozmowy dla gracza (`HasInfo`) – obie strony `ZS_Talk` (rozmowa z łóżkiem; jej polecenia `Sleep <godzina>`). `PlayerSleep` (0x10076440): czas świata do godziny 8 (gdy już po
niej: + 0x10107678, doba), `SetPlayingTime` o tyle dalej, `SetHitPoints(GetHitPointsMax)`, to samo dla wytrzymałości
i many. `CanSleep` (0x1000e060): gatunki 0, 5, 6, 9–20, 22, 33, 34, 39, 41, 51.

**Polecenia rozmów** (Fix 614): wykonuje je stan `IS_Running_ProcessInfo` (0x100b7f10, ok. 20 KB; Ghidra z limitem
1800 s na funkcję). Nazwy poleceń to tablica `{bCString, numer}` pod 0x10119a20 (wypełniana przy starcie od 0x100e27f5),
`switch` po numerze (`ja` > 0x44, skoki 0x100bcd90). Wspólne: `bool1` = `GetInteger(ID1)` ≠ 0 albo `ID1` zawiera „rue”,
`bool2` tak samo z `ID2`; puste polecenie → komunikat „empty command line!”.

| nr | polecenie | co robi gra |
|---|---|---|
| 0 | Say | linia rozmowy |
| 2 | SaySound | ruch `Entity1` i dźwięk `ID1` (0x10049510) |
| 3 | SayKeepItUp | `KeepItUp_00..04` losowo; `_AI_SaySVM` (`Entity1` → `Entity2`) tylko gdy `Entity1` nie jest bohaterem i ma zestaw nawigacji (+0x30) |
| 4 / 5 | SayBossNews / SayGuardNews | `_AI_SayBossNews` / `_AI_SayGuardNews` (`Entity1`, `Entity2`) |
| 6 / 7 | SayConfirm / SayHoldingPosition | `StartSayConfirm` 0x10051680 / `StartSayHoldingPosition` 0x100517c0, czeka |
| 8 / 9 | Excuse / Bribe | `_AI_Excuse` / `_AI_Bribe` (Fix 843, niżej) |
| 10 | PickPocket | `PickPocket` 0x1003dd70 (`Entity1`, `Entity2`) |
| 11 | Attack | powód z `ID1`: Duel 17, Enemy 12, Guard `GetGuardAttackReason`, ReactToWeapon 6, Revolution (albo `IsBoss`) 19 z `NotifyEnclave`, inne 20; Xardas: `Type` 0; `AssessTarget` 0x10031470 |
| 12 | GiveXP | `GiveXP` 0x1004e160 (gracz, `GetInteger(ID1)`) |
| 14 | Wear | `FindStackIndex(ID1)` w `Entity1`, brak → `CreateItems(ID1, 1)` (jakość szablonu), `EquipStack` |
| 13 | Give | `GetLargestStackForTransfer`, brak → `CreateItems`; `PSInfoManager::Give`; od nie-bohatera `PurgeItems` |
| 15 | Use | `AssureItems(ID1, 1)` dla `Entity1`, `_AI_UseInventoryItem` |
| 16 | Heal | życie `Entity2` do maksimum, ruch gEAction 0x31 |
| 17 | OpenDoor | `PSDoor::Open` encji `Entity1` (gdy ma drzwi) |
| 18 | SetClass | `PSNpc::Class`: Mage 1, Paladin 2, Warrior 3, Ranger 4 |
| 19 | SetPAL | `PoliticalAlignment`: Orc 1, Nrd 2, Reb 3, Mid 4, Ass 5, Nom 6, Out 7, Slave 8, Pir 9, None 0; Reb dla „Wenzel”: `Type` 3, bez miasta, `KapDun.Raid` = true; None dla „Zuben”: `Type` 0 |
| 21 | Sleep | `PlayerSleep(Entity1, GetInteger(ID1))`, potem `PSInfoManager::End` |
| 22–26 | Set{Teach,Trade,Party,Mob,Slavery}Enabled | właściwość `PSDialog` `Entity1` = `bool1` |
| 27 / 28 | SetRevolutionEnabled / SetRaidEnabled | `PSEnclave` `Entity1` (gdy nie None) = `bool1` |
| 29–31 | Set{Sleeping,Working,Relaxing}Point | `PSNavigation` `Entity1` ← `Entity2` |
| 32 | FullStop | `PSRoutine::FullStop` `Entity1` |
| 33 | SetRoutine | `PSNavigation::SetRoutine(ID1)`; gdy `AIMode` ≠ 6 (Talk): `FullStop` i `ContinueRoutine` |
| 43 / 44 | DoTrade / DoLoot | `FUN_1006c4c0` / `FUN_1006bfd0` (`Entity1`, `Entity2`), stan `IS_Idle_Trade` |
| 42 | StartEffect | `EffectSystem::StartEffect(ID1, Entity1)` |
| 45 | ShowPicture | `GUI2::ShowPicture(ID1)` → `gCGUIManager`: bitmapa o tej nazwie w widoku 0x10 |
| 46 | ShowSubtitle | `GUI2::ShowSubtitle(Text)` |
| 47, 20, 50 | PlayMusic, SetEnclave, Back | domyślna gałąź – nic |
| 48 | InfoWait | `sAIWaitInstr` na `GetInteger(ID1)` (licznik: czas klatki × stała Game 0x10308038) |
| 49 | EndGame | `G3_Credits2.bik`, `G3_Credits.bik`, koniec programu |
| 51 | End | `PSInfoManager::End` |
| 52 | BoostAttribs | STR: `AddStrength` 25, `AddSmithing` 25, `AddHitPointsMax` 50; DEX: `AddDexterity` 25, `AddTheft` 25, `AddStaminaPointsMax` 50; INT: `AddIntelligence` 25, `AddAlchemy` 25, `AddManaPointsMax` 50; XAR (tylko eSSetupEngine 0x1ea = 1): +5 STR/DEX/INT, +20 trzech maksimów |
| 53 | SetChapter | `PSPlayerMemory::Chapter` = `GetInteger(ID1)` |
| 56 | Spawn | Fix 1213, odczyt z surowej DLL 1.75 (gałąź 0x100bae4d–0x100bb92b, tablica skoków 0x100bcd90): `gCSession::SpawnEntity(ID1, –, false)` tworzy encję z szablonu `ID1`, potem `SetLinearVelocity(0,0,0)` i `SetWorldPosition`; miejsce z `ID2` (niżej, „Spawn”); bez czekania, za każdym razem nowa encja |
| 37 | MoveTo | `Entity1` (gdy nie `IsDead`) `Entity::MoveTo(Entity2)` – natychmiast, bez czekania (0x100bcbd6); w danych rozmów nieużywane |
| 54 | Erase | `GetInteger(ID2)` ≥ 1 → `PurgeItems(ID1, ID2)` z `Entity1` |
| 55 | StartRevolution | miasto `Entity1` (`GetEnclave`): `Raid` = true, `Status` = 1 |
| 58 | AddQuestLog | domyślna gałąź – wpis robi `gCInfo_PS::OnEndInfo` (Game 0x101c1270) |
| 62 | Humanize | `Entity1` (gdy ma `PSNpc`): `Immortal` = nie `bool1` |
| 67 | ResetCrime | miasto `ID1`: `KnownPlayerCrime` 0, `CrimeCount`/`SuspectComment` typów 4 i 3 = 0, `Status` (≠ 2) = 0, `Revolution` false; przy `Status` 1 ludzie miasta (`AIMode` ≠ 9): `LastPlayerAR`, `AttackReason`, `LastPlayerCrime`, `LastFightAgainstPlayer` = 0, cel None, `CombatState` 0, `AIMode` 1 i `ContinueRoutine` (gdy ≠ 8) |
| 68 | DecreaseRevolCount | stronnictwo `ID1` (Orc, Reb, Ass): `PoliticalCrimeCount` − `ID2` (≥ 0), `SuspectComment` tyle samo, `PoliticalPlayerCrime` false |

### Spawn – polecenie rozmowy (Fix 1213)

`IS_Running_ProcessInfo` 0x100b7f10, gałąź 56 (0x100bae4d; dekompilacja funkcji się nie udaje – odczyt z deasemblacji).
Pola: `ID1` – nazwa szablonu, `Entity1` – encja odniesienia (`GetEntity1` → `gCInfo_PS::FindEntityFromString` Game
0x101c30e0: „Player” bohater, słowa właściciela rozmowy, inaczej po nazwie; jej nazwa szukana jeszcze raz
`eCSceneAdmin::GetEntityByName`), `ID2` – miejsce. Przykład z danych: `Spawn VFX_Magic_DestroyEvil_Impact_01
lpos=0.0/0.0/0.0 [Javier]`.

1. `ID2` puste albo bez żadnego z napisów `wpos`, `lpos`, `wrot`, `lrot` (`bCString::Contains`), `Entity1` znalezione i `ID1`
   niepuste: pozycja świata `Entity1`; encja bez `eCRigidBody_PS` (`GetPropertySet(13)`, vtable +0xec):
   `TraceRayNearestHit` z tej pozycji o (0, −1000, 0) (stała 0x10107794 = −1000,0, flagi 0x83), trafienie → pozycja trafienia;
   `SetWorldPosition` (vtable +0xd4). Obrót bez zmian (szablonu).
2. Inaczej `ID2` dzielone na słowa po `#` (0x10103598), słowo = `klucz=x/y/z` (`=` 0x1010711c, `/` 0x10107130, `GetFloat`):
   - słowo 0: `wpos` – pozycja świata; `lpos` – pozycja `Entity1` (nieznalezione: wektor zerowy) przesunięta (`Translate`);
     `wposg` / `lposg` – to samo i na ziemię; inny klucz albo brak słowa – pozycja gracza (`gCSession::GetPlayer`);
   - słowo 1: `wrot` – własny obrót encji (`GetLocalRotation`) obrócony `RotateAxisX/Y/Z` i `Normalize`; `lrot` – obrót
     lokalny `Entity1` (nieznalezione: jednostkowy) obrócony tak samo; `SetLocalRotation`; inny klucz – bez obrotu;
   - na ziemię (`wposg`/`lposg`): z ciałem sztywnym `SetLinearVelocity(0, 200, 0)` (0x10107790 = 200,0), bez – promień w dół
     jak w p. 1.

Klucze porównywane bez wielkości liter (`CompareNoCase`); słowo położenia tylko na miejscu 0, obrotu tylko na 1.
`gCSession::SpawnEntity` (Game 0x10173070): `GetTemplateEntityByName`, `CreateDynamicEntity` warstwy systemowej,
`CreateFromTemplate`; przy `false` pozycja przed kamerą – zaraz nadpisana przez skrypt.

Port (`World::infoSpawn`, `g3::rules::infoSpawnPlan`): szablon VFX (cząsteczki, `vfxTemplateByName`), przedmiot (spada jak
upuszczony, do podniesienia) albo postać / stworzenie (`spawnCreature`, własna strona i stosunek do bohatera, zapis
`infospawn=`). **Zgadywane:** jednostki i znak kątów `RotateAxis*` (radiany, znak obrotu portu; pokazywany tylko obrót Y),
przedmiot ma ciało sztywne, VFX i postać nie (szablony nieczytane), `GetWord`/`CountWords` przycinają słowa i pomijają puste,
`Contains` z wielkością liter, obrót encji świata (nie postaci) przy `lrot` = 0, `SetLinearVelocity(0,200,0)` przedmiotu
pominięte. Rodzaj szablonu port wybiera po plikach, które zna (gra tworzy każdy szablon).

### Rozmowy: warunki, strażnik, szef, wymówka i łapówka (Fix 841–846)

Nazwy poleceń (tablica od 0x100e27f5 `Script_Game.dll`, numery jak `switch`): 0 Say, 1 SaySVM, 2 SaySound,
3 SayKeepItUp, 4 SayBossNews, 5 SayGuardNews, 6 SayConfirm, 7 SayHoldingPosition, 8 Excuse, 9 Bribe, 10 PickPocket,
11 Attack, 12 GiveXP, 13 Give, 14 Wear, 15 Use, 16 Heal, 17 OpenDoor, 18 SetClass, 19 SetPAL, 20 SetEnclave, 21 Sleep,
22–26 Set{Teach,Trade,Party,Mob,Slavery}Enabled, 27 SetRevolutionEnabled, 28 SetRaidEnabled, 29–31
Set{Sleeping,Working,Relaxing}Point, 32 FullStop, 33 SetRoutine, 34 SetGuardStatus, 35 SetGameEvent, 36 ClearGameEvent,
37 MoveTo, 38 SetSectorStatus, 39 RunQuest, 40 CloseQuest, 41 SucceedQuest, 42 StartEffect, 43 DoTrade, 44 DoLoot,
45 ShowPicture, 46 ShowSubtitle, 47 PlayMusic, 48 InfoWait, 49 EndGame, 50 Back, 51 End, 52 BoostAttribs, 53 SetChapter,
54 Erase, 55 StartRevolution, 56 Spawn, 57 ShowGameMessage, 58 AddQuestLog, 59 ModReputPol, 60 ModReputEnc, 61 Grant,
62 Humanize, 63 JoinNPC, 64 GiveAll, 65 JoinPlayer, 66 FailQuest, 67 ResetCrime, 68 DecreaseRevolCount.
Nazwa spoza tablicy (np. `Desciption` w danych – literówka) idzie do domyślnej gałęzi, jak linia bez polecenia (Fix 1134,
1211) **[zgad: wynik nieudanego wyszukania w tablicy nieodczytany]**. Etykieta wyboru to tekst pierwszej linii skryptu, jakiekolwiek
jej polecenie (`gCInfo_PS::GetDialogDescription`, Game 0x101c60b0).
Argumenty `_AI_*` poleceń 4, 5, 8, 9: `Entity1` → +4, `Entity2` → +0xac. W `_AI_SaySVM` (argumenty z `FUN_1003e480`)
mówi encja +4 do encji +0xac.

**Warunki** (`gCInfo_PS::AreConditionsFulfilled`, Game 0x101c3370): `ConditionType` > 0x35 albo odległość większa
niż 500 cm (0x10308328, gdy `ConditionOwnerNearEntity`) → false. Tablica indeksów 0x101c5e74, adresy 0x101c5de0:
- 3, 24, 25, 50 NothingToSay, 51 End, 52 Back, 53 StepBack → 0x101c50a2 (ogólne: przedmioty, wiedza);
- 1 Fight, 30 LongTimeNoSee, 40–49 → 0x101c349f (`return false`);
- 23 MasterThief: skrypt `HasMasterThiefInfo` (0x100bd420, zwraca 0; `HasLongTimeNoSeeInfo` to samo);
- 34 Wait (0x101c471c): `gCParty_PS` rozmówcy, `Waiting` (+0x38) ≠ 1, `PartyMemberType` (+0x34) ≠ 4, przywódca
  (+0x14) = gracz;
- 35 Heal (0x101c475a): skrypt `HasHealInfo` (0x100bd2c0): przywódca drużyny = gracz, gracz ma `It_Potion_Health`
  (`FindStackIndex`), `FUN_10010f20` (gatunek 0 albo 5);
- 36 Animal (0x101c4d2f): skrypt `CanAttack` (0x10057ce0) = 0, `gCDialog_PS` `EndDialogTimestamp` (+0x18) ≤ 0 albo
  zegar − on ≥ 48 h (0x10308568 = 48,0). Zegar `gCClock_PS`: (Year × 365 + Day) × 24 + Hour.
  `EndDialogTimestamp` = `GetPlayingTime` w `ZS_Talk_Loop` (0x10025870), gdy rozmówca `CanAttack`;
- 37 Companion (0x101c4e51): `PartyMemberType` 1–3, przywódca = gracz;
- 38 NotFriend (0x101c4ea3): `gCNPC_PS` `Type` (+0x4c) ≠ 3, `Species` (+0x34) 0 albo 5, nie członek drużyny gracza
  (typ ≠ 0 i przywódca gracz), `TimeStampTransformed` (+0x19c) ≠ bieżąca godzina zegara;
- 39 NotFriendOrThief (0x101c4f99): jak 38 i `TradeCategory` (`gCDialog_PS` +0x24) ≠ 1.
Przesunięcia z rejestracji właściwości (`bTPropertyContainer` enum: wartość = przesunięcie + 4): `gCNPC_PS` Gender
+0x2c, Species +0x34, PoliticalAlignment +0x3c, Class +0x44, Type +0x4c, LastPlayerCrime +0x70, TimeStampTransformed
+0x19c; `gCDialog_PS` EndDialogTimestamp +0x18, TradeCategory +0x24, PickedPocket +0x2c.

**Lista wyborów i koniec** (`gCInfoManager_PS`): `GetInfoList` (0x101ce2f0) usuwa duplikaty 51, 17, 23, 50
(`RemoveDuplicatedInfos`), NothingToSay zostaje tylko, gdy oprócz niego jest tylko End. `OnInfoScriptFinished`
(0x101cd5a0): po rozmowie z warunkiem 51, 50, 17, 23 albo typu 0 → `EndInfoManager`.
`IS_Idle_Trade` (0x100b6320): gdy `!GUI2::IsAnyPageOpen` → `IS_Running_ProcessInfo`, `OnCommandCompleted(false)`.
`IS_Running_SelectInfo` (0x100bd4e0) i `IS_Idle_Closed` (0x100b6280): tylko pozycja stanu, bez logiki.
`HasCrimeRefuse` (0x100bd1e0): rozmówca ma enklawę, `Type` 0 (Personal) i `LastPlayerCrime` ≠ 0 (port: `AssessTalk`, Fix 706).

**Poziom przestępstwa** `FUN_1000b8b0` (typ w EAX: 3 Theft, 4 Murder; enklawa postaci): `SuspectComment` ≥
`CrimeCount` → 0; `KnownPlayerCrime` ≥ typ → 3; liczba ≥ 3 (morderstwo) / 60 → 3; `SuspectComment` < 2 / 40 i liczba
≥ 2 / 40 → 2; `SuspectComment` < 1 / 20 i liczba ≥ 1 / 20 → 1; inaczej 0. `FUN_1000ba50`: blok SVM `GuardAndBoss`,
najwyższy poziom typów 0–4. `FUN_1000b840`: `SuspectComment` = `CrimeCount`.

**`_AI_SayGuardNews`** (0x1003a3c0; +4 strażnik S, +0xac gracz G; globalne a70 liczba, a74 morderstwo, a78
kradzież, a7c najwyższy – zerowane): S `Halt`; morderstwo poziom 3 → a70+1, a74 = 3, omówione, S `KnownMurder`, inaczej
kradzież 3 → a78 = 3, S `KnownTheft`; a70 = 1 i `ba50` > 0 → G `Interrupted`; potem kolejno (morderstwo 2, kradzież 2,
morderstwo 1, kradzież 1): a70 = 1 i `ba50` > 0 i ten poziom → S `ThereIsMore`; S `SecondMurder` / `SecondTheft` /
`FirstMurder` / `FirstTheft`; a70+1, a74/a78 = poziom, omówione, `_AI_SayCrimeInvestigation(a70, poziom)`. Na końcu
a7c = max(a74, a78); a7c = 1 → G `No`, zdarzenia `DIA_BRIBE`, `DIA_EXCUSE`, `DIA_PROVOKE` czyszczone, S `WeObserveYou`;
inaczej te trzy zdarzenia ustawione.
**`_AI_SayCrimeInvestigation`** (0x1003be50; +0x154 = a70, +0x158 = poziom): a70 1 → S `DoYouKnowSomething` (poziom 1)
/ `BetYouAreResponsible` (2); a70 2 → `DoYouKnowSomethingOfThisThen` / `BetYouAreResponsibleForThatToo`; potem, gdy
`ba50` ≥ 1 i a70 = 1: G `No` (1) / `Interrupted` (2).
**`GetGuardAttackReason`** (0x1003d050): a74 = a7c → 19 (Revolution); a78 = a7c → 4 (Theft); inaczej 0.

**`_AI_SayBossNews`** (0x1003c490; +4 szef B, +0xac gracz): n = `PoliticalCrimeCount` stronnictwa szefa; a80 = 1 (n < 2),
2 (n = 2), 3 (n > 2). B `BadNews`; 1: B `FirstEnclaveCrime`, `WillKillSuspect`; 2: B `SecondEnclaveCrime`,
`WillKillAllSuspects`, G `WhatDoYouMean`, B `YouKnowTheAnswer`; 3: B `WillTakeNoMoreRisks`, `KillAllSuspectsNow`.
Na końcu `PoliticalSuspectComment` = n; przy 3: `PoliticalPlayerCrime` = true, `NotifyEnclave(gracz, szef, 1)`,
`AssessTarget(szef, gracz, 19)`, `PSInfoManager::End`. `HasBossNews` (0x100bd050): `IsBoss`, blok `GuardAndBoss`,
`PoliticalCrimeCount` > `PoliticalSuspectComment` i bez `PoliticalPlayerCrime`. `PoliticalPlayerCrime` ustawia
w skryptach tylko to miejsce (i `DecreaseRevolCount` czyści); czyta je `GetAttitudeToPlayer` (0x1000ef00) → 4.

**`_AI_Excuse`** (0x1003d130; +4 gracz, +0xac strażnik): wymówka = `IsSkillActive(Perk_Excuse)`; gdy a7c > 2:
r = `GetRandomNumber(130)`, zostaje tylko przy r < 118 (0x76) i r ≤ `FUN_100339f0` (`GetTheft` gracza; przemieniony:
10 − …). G `NoIdea`; udana: S `GuardRefuse`, S `NextTimeYoureGuilty` (a7c < 3) / `WeObserveYou`, `ChildMode` = false,
koniec. Nieudana: S `IDontBelieveYou`, r = `GetGuardAttackReason`; r = 19 → `NotifyEnclave(gracz, strażnik, 1)`;
`AssessTarget(strażnik, gracz, r)`, `PSInfoManager::End`.
**`_AI_Bribe`** (0x1003d7d0): udana = a7c < 3. G `LetsForgetThis`; udana: S `ThisTimeYoureLucky`, `NoMoreTroubleHere`,
`ChildMode` = false; inaczej S `No` i atak jak przy wymówce.

Port (Fix 843): `Viewer::talkAiCommand` – kroki skryptu po kolei (`talk.svm`), każdy liczy poziomy w swojej chwili;
kwestie SVM z plików `SVM_<głos>_<klucz>`. Log: `talk: _AI_SayGuardNews …`, `talk svm: … says …`,
`talk: _AI_Excuse … believed`, `talk: _AI_Bribe … taken / refused`, `talk: … AssessTarget (0x10031470) …`.

### HUD, ekwipunek i szybkie sloty (`PS_HUD.cpp`, Fix 856–861)

**Strony okna (`PS_HUD` 0x10068860).** `PlayerOpen<Strona>` ustawia numer strony (`DAT_10118a8c`), drugą encję
(`DAT_101197d8`) i stan `PS_HUD`. Numery `PS_HUD` → `GUI2::Open…`:

| Nr | Strona | Funkcja | | Nr | Strona | Funkcja |
|---|---|---|---|---|---|---|
| 0 | `ClosePage` | – | | 9 | Dialog | `PlayerOpenDialog` 0x1006bcf0 |
| 1 | Map | `PlayerOpenMap` 0x1006c0c0 (aktywna 2 → 0) | | 10 | Loot | `PlayerOpenLoot` 0x1006bfd0 |
| 2 | Book | `PlayerOpenBook` 0x1006bc00 | | 11 | Alchemy | `PlayerOpenAlchemy` 0x1006c5c0 |
| 3 | Letter | `PlayerOpenLetter` 0x1006bee0 | | 12 | Cooking | – |
| 4 | Skills | `PlayerOpenSkills` 0x1006c2c0 (aktywna 3 → 0) | | 13 | Smithing | `PlayerOpenSmithing` 0x1006c6b0 |
| 5 | Spells | `PlayerOpenSpells` 0x1006c3c0 (aktywna 1 → 0) | | 14 | Bless | `PlayerOpenBless` 0x1006c890 |
| 6 | Quests | `PlayerOpenQuests` 0x1006c1c0 (aktywna 4 → 0) | | 15 | Poison | `PlayerOpenPoison` 0x1006c7a0 |
| 7 | Inventory | `PlayerOpenInventory` 0x1006bde0 | | 16 | Sharpen | – |
| 8 | Trade | `PlayerOpenTrade` 0x1006c4c0 | | 17 | Fry | `PlayerOpenFry` 0x1006c980 |

„Aktywna N → 0”: gdy `GUI2::GetActivePage` jest już tą stroną (`gEGamePage` N), strona się zamyka.

Wejście do `PS_HUD`:
- przemieniony (`IsTransformed`, status 0x10) → `ContinueRoutine`, okno się nie otwiera;
- załadowany czar (`DAT_10118a6c`) → `StopEffect`, `ManaUsed` = 0;
- `AIMode` 6, kamera w trybie 5 (Inventory);
- w slocie 1 (`FindStackIndex(1)`) `UseType` 12 (Staff) → `_AI_TransferItem`;
- tryb rąk (`FUN_10002dd0` → tabela `FUN_10002d30` po parze `UseType` prawej i lewej ręki) różny od 2 (`PS_Normal`) →
  `_AI_HoldInventoryItems(-1, -1)`: broń wraca na miejsce;
- `ArrangeStacks`, potem `GUI2::Open…`.

`PS_HUD_Loop` (0x10069040): gdy żadna strona nie jest otwarta i w slocie 2 jest `UseType` 12 (Staff) lub 24 (Torch) –
`FUN_1000c150`, potem `ContinueRoutine`.

**Klawisze okien (`OnHUDHandleInput` 0x100699d0).** Klawisze sesji (`gESessionKey`):

| Klawisz | Działanie |
|---|---|
| 31 InventoryMode | `PS_StopForMenu` (0x1006cdc0: `StopMovement`, czekanie 500 ms, aż prędkość = 0), potem `PlayerOpenInventory` |
| 32 JournalModeLog | Quests |
| 33 JournalModeCharScreen | Skills |
| 34 JournalModeMagBook | Spells |
| 35 JournalModeMap | Map |

Okna się nie otwierają, gdy:
- `IsFalling`;
- trwa `PS_Magic` poza `PS_Magic_Loop`, z przedmiotem `Cast` w ręce;
- `IsSwimming` albo `IsDiving`;
- `IsConsumingItem`;
- `IsFrozen`;
- `AIMode` 6 bez otwartej strony;
- zadanie `PS_Interact`.

Na stronie łupu (strona aktywna 7) klawisz 44 robi `TransferAllTo` i `ClosePage`.

**Wymagania (`OnPlayerGetEquipBonus` 0x1006b840).** Zwraca −10 przy bicie jakości 0x80, inaczej 0.

`gCInventory_PS::CanEquip` (Game 0x100b7dc0):
- każde z `ReqAttrib1..4` + premia, nie mniej niż 0, potem `CalcMissingValue`;
- `RequiredSkill1..2` przez `IsSkillActive`.

`PSInventory::PrintMissingRequirements` (Script.dll 0x10007280) wypisuje komunikaty (typ 13):
- `HUD_MissingSkill` (`$(name)` = `FO_It_<umiejętność>`);
- `HUD_MissingAttrib` (`$(name)` = `ATTRIB_<tag>`, `$(value)`).

Widok przedmiotu (Game 0x100a3720) też pyta o premię.

**Obrażenia w oknie (`OnPlayerGetDamage` 0x1006ae30, z Game 0x100a4270).** `DamageAmount`, przy 0x100 połowa, +10 za
każdy z bitów 0x20, 0x40, 0x80 – ten sam wynik co `GetQualityBonus`.

**Przenoszenie (`OnPlayerCanTransfer` 0x1006b3f0, z Game 0x100a0c70).** Fałsz, gdy:
- gracz ma status 0x80 (duch, `MagicSoulTravel`);
- skąd = gracz, a dokąd ma `PSNavigation` (postać).

**Ręce i broń (`FUN_10002d30`).** Przy założeniu broni wymagającej pustej drugiej ręki port zdejmuje założoną
tarczę: `UseType` 3, 5, 6, 8, 0xc, 0x33 i 0x34. Tarcza (`UseType` 9) jest dopuszczona tylko z jednoręczną bronią
(`UseType` 2) albo bez broni. Pełna tabela `FUN_10002d30` nie jest odczytana.

**Dwie bronie 1H (Fix 1165).** Sloty: 1 RightHand, 2 LeftHand (trzymane w rękach), 5 BackLeft, 6 BackRight (założone).
- `FUN_10002550` (użycie stosu z paska i ekwipunku, `OnPlayerUseStack` 0x10069d60), przypadek `UseType` 2:
  - stos w lewej ręce → lewa pusta, prawa bez zmian; stos w prawej → obie puste (pochodnia w lewej zostaje);
  - `IsSkillActive(Perk_1H1H_1)` i 1H w prawej ręce (`FUN_10003370`) → nowy do lewej, prawa zostaje;
  - perk i 1H na BackRight (inny stos) → nowy do lewej, BackRight do prawej;
  - bez perku: nowy do prawej, w lewej tarcza z BackLeft albo nic.
- przypadek 9 (tarcza): tarcza do lewej przy 1H w prawej (albo na BackRight).
- `FUN_10003650` (`PS_HUD_UnEquip` 0x100694b0): zdjęcie 1H z BackRight zdejmuje też 1H albo tarczę z BackLeft.
- `OnPlayerUseStack`: przy ilości > 1 `SplitStack` – w grze dwie sztuki tego samego miecza; port nie.
- Para `FUN_100040f0(2,2)` (lewa 2, prawa 2):
  - poziom walki 0x1002afc0: `Perk_1H1H_SecretBonus` 2, `Perk_1H1H_2` 1, inaczej 0 (perki `Perk_1H_*` się nie liczą);
  - `GetPlayerSkillDamageBonus` 0x1002e410: `SecretBonus` 25, `_2` +25;
  - szybkość 0x100042a0: Hit ciosu mocy 0,9 (0x10107528), `HeavyParadeStumble` 0,7 (0x10107634); alternatywna
    równowaga: Hit ciosu mocy 0,9 (0x101075a0), `HeavyParadeStumble` 0x10107608 (nieodczytana);
  - moc ciosu 0x1002b3a0: PowerAttack/SprintAttack 2/3 według `StatePosition` (bez pary 4);
  - `OnHit` 0x1002c271: PowerAttack/SprintAttack podwojony tylko przy `StatePosition` 2 (bez pary zawsze);
  - `CanParadeMoveOf` 0x1000d640: z bajtem opcji +0x1eb cios mocy bijącego parą paruje tylko tarcza;
  - `IsInParadePose` 0x1000d980: poza 1 albo 2.
- Port: `Viewer::offWeapon` (zapis `offweapon=`, import gESlot 5), model w `Slot_LeftHand_Weapon` / na plecach,
  dobycie `Hero_Stand_1H_1H_P0_Hold_Begin/_End`, ruchy walki i chodu z plików `_1H_1H_` (inaczej jednej broni),
  `FighterData::dualWield`.
- Nazwa ruchu (`gCScriptProcessingUnit::GetAniName`, `Game.dll` 0x1016f840): `<Aktor>_<Stan>_<Lewa>_<Prawa>_<Poza>_
  <Akcja>_<Faza>_<N|O>_<Kierunek>_00`, gdzie Lewa/Prawa to `g_ppszUseTypes[UseType]` stosu ze slotu 2 (LeftHand) i 1
  (RightHand), `None`, gdy slot pusty (albo akcja 0x3c). Przy parze 1H każdy ruch ma więc słowo `1H_1H` – bez
  zastępstwa w samej funkcji. Port (Fix 1171): dla każdej roli najpierw plik pary (także prefiksy zapisane od razu z
  `1H_1H`, np. `Stand_1H_1H_P0_WhirlAttack`), Recover według pozy z `Stand_1H_1H_Pn_*` przed jednoręcznymi, siad
  i leżenie po powaleniu z plików, których trzecie słowo to trzymana lewa ręka (`None` przy jednej broni, `1H` przy
  parze).
- Szukanie ruchu (`sAICombatMoveStart`, `Game.dll` 0x1016abb0): nazwa z `GetAniName` + rozszerzenie;
  `IsAnimationMissed` albo brak `QueryMotionDataEntity` → `AddMissingAnimation`, w nazwie 9. słowo (kierunek)
  zamienione na `Fwd` i drugie szukanie; znów brak → `AddMissingAnimation`, funkcja zwraca false (polecenie
  przepada). Innego zastępstwa nie ma (ani `None` lewej ręki, ani innej pozy/broni). Port (Fix 1175): przy parze role
  ciosów (`*attack_*`) i Recovery tylko z pary, z tym zastępstwem `Fwd`. Fix 1201: rolą ciosu jest każda z `attack`
  w nazwie akcji, także `QuickAttackR` / `QuickAttackL` (`quickattackr_` nie zawiera `attack_`, więc wcześniej dostawały
  zastępstwo jednoręczne lub 2H). Reguła jest w `src/combat/move_names.cpp` (`lookUpFightMotion`, Fix 1202) i ma test
  w `combat_check` na sztucznej liście nazw.
- `GetPrimaryPoseExt` (`Game.dll` 0x10144230): dla akcji 1, 3, 4, 5, 0x19–0x1c w fazie 3 (Recover) poza surowa
  (+0x1a0), inaczej sprowadzona do P0–P3 (wartości 2/6/10/14/18 → P1, 3/7/11/15/19 → P2, 4/8/12/16/20 → P3); dla
  akcji spoza ciosów (1–5, 0x10–0x12, 0x19–0x1c, 0x7a, 0x38 w fazach 0xc/0xf) P2 → P0 i P3 → P1, zapisane jako
  bieżąca poza.
- Para – pozy końcowe ciosów z nazw plików: P0 Fwd > p1, P0 Left > p0, P0 Right > p11, P1 Fwd > p0, P1 Left > p21,
  P1 Right > p31, PowerAttack P0 > p0, P1 > p1; Recovery `P11/P21/P31_Attack_Recover`, `P61_QuickAttackL_Recover`.
  Para nie ma póz P2/P3 (poza `P3_QuickAttackL_Hit`), `Attack_Raise_N_Fwd`, `HackAttack`, Raise wirowania i ciosu
  kończącego.

**Przycisk ataku na dotyku (Fix 1436).** Gra: przycisk bez parady trzymany > 100 ms to `PowerAttack`
(`PropertyDurationPressedMSecs`, `OnPlayerAction` 0x10062480), puszczony wcześniej – `Attack`. Port na ekranie dotykowym:
próg 200 ms **[nasze]** (`Tuning::powerHold`), bo stuknięcie palcem trwa 80–150 ms i przy dwóch mieczach drugie
stuknięcie dawało cios mocy zamiast kolejnego ciosu. Fix 1437: znowu 100 ms jak w grze, z regułą puszczenia
przycisku (ta sama funkcja, przycisk puszczony w stanie):
- `PS_Melee_PowerAttack`: czas stanu ≤ 0,2 s (`_DAT_101076c8`, double) → `FullStop`, `PS_Melee_Attack`; ≤ 0,5 s
  (`_DAT_10107468`) i `FUN_100041a0` (w ręce `UseType` 2 albo 0x18) → `FullStop`, `PS_Melee_SimpleWhirl`, inna broń →
  `PS_Melee_Attack`; dłużej – bez zmian;
- `PS_Melee_PierceAttack` / `PS_Melee_FinishingAttack`: czas stanu ≤ 0,7 s (`DAT_10107634`) → `FullStop`,
  `PS_Melee_QuickAttack`;
- `PS_Melee_HackAttack`: ≤ 0,2 s → `PS_Melee_WhirlAttack` (było już wcześniej).
Fix 1438 **[nasze]**: przy dwóch broniach 1H stuknięcie w trakcie ciosu to następny `PowerAttack` (prośba użytkownika).
Fix 1439 **[nasze]**: tylko stuknięcie do 300 ms po poprzednim (`Tuning::dualFastTap`); przerywa zwykły cios zaczęty
mniej niż 300 ms wcześniej; puszczenie przycisku go nie zamienia (reguła Fix 1437 pominięta).
Fix 1440 **[nasze]**: ten cios mocy zawsze z P0 (`Hero_Stand_1H_1H_P0_PowerAttack_*_R`), nie z pozy końca poprzedniego
ciosu (P1 dawało `_L`, obrót w drugą stronę).

**Broń naturalna NPC.** `AssureItems` używa statystyk z szablonu przedmiotu znalezionego w danych gry. Jeżeli szablon
broni z zestawu skarbów istnieje, ale modelu nie udało się załadować, fallback broni naturalnej nie nadpisuje jej
statystyk. Brak `DamageType` w szablonie jest odnotowany w logu; kod zachowuje dotychczasowy typ obrażeń.

**Szybkie sloty – przypisanie (`OnPlayerAssignStackKey` 0x1006b900).**
- Wolno tylko z `gEUseType`: 1H, 2H, Arrow, Bow, CrossBow, Bolt (2–7), Shield 9, Staff 12, Cast 15, Potion…Bowl
  (16–23), Torch 24, Smoke 32, Letter 44, Halberd 51, Axe 52.
- Inny typ: efekt `eff_inv_deny_01`, bez przypisania.
- Runa (kategoria 9) z czarem: tylko po `HasLearnedSpell`.
- Potem `AssignStackToQuickSlot`. Ze stosu wyposażenia (`FUN_100037d0`) do slotu idzie jedna sztuka (`SplitStack`).

**Szybkie sloty – użycie (`OnPlayerUseQuickSlot` 0x10064450).** Klawisze `QuickUse0..9` dają akcje 0x83–0x8c
(`OnPlayerGameKeyPressed` 0x10061640). Przebieg:
- nic, gdy `IsTransformed` albo `AniState` 3 (Sneak) lub 4 (Parade);
- typy 2–9, 12, 15, 24, 51, 52:
  - najpierw `PrintMissingRequirements`;
  - strzały tylko z łukiem (5) w ręce (albo w `PS_Ranged_Aim_Loop`), bełty tylko z kuszą (6);
  - runa bez nauczonego czaru – nic;
  - potem `FUN_10002550` (ręce, tryb) i zadanie według trybu: 2 `PS_Normal`, 4 `PS_Melee`, 5 `PS_Ranged` (bez amunicji
    SVM `MissingItem`), 6 `PS_Magic`, 7 – `EquipStackToSlot(0xe)`;
- Potion z czarem: `PS_MagicPotion`;
- typy 16–23 i 32: `PS_QuickUse`;
- Letter kategorii 3: stan `PS_QuickUse`;
- reszta: nic.

**Mikstury (`OnPlayerPotionQuickUse` 0x10064b50).** Klawisze 0x2d–0x2f dają akcje 0x8d–0x8f. Po kolei 0
`It_Potion_Health`, 1 `It_Potion_Mana`, 2 `It_Potion_Stamina` (`FindStackIndex(szablon, -1, true)`) → `PS_QuickUse`.
Te same warunki (przemiana, Sneak, Parade).

**Inne.**
- `OnToggleQuickSlots` (0x1006ca70): `GUI2::ToggleQuickSlots`, klawisz 0x2b.
- `HasRecipes` (0x1006cb20): przepis `PSRecipe::Craft` danej kategorii w plecaku.
- `HasBladeWeapon` (0x1006cc70): przedmiot o `DamageType` 2.
- Oba sprawdza `PS_Interact` (Fix 832–839).
- `OnPlayerFryStack` (0x1006a740): `It_Meatbug_Raw` → `_Fried`, `It_Meat_Raw` → `_Fried`.
- `OnPlayerTransformStack` (0x1006a8d0): na stronie 0xe smażenie, inaczej `ApplyQuality` (0x10068040).
- `PS_HUD_Equip` (0x100691a0): `_AI_EquipInventoryWeapons`, `LastWeaponConfig` po trybie rąk 4/5/6 → 0/1/2, `MergeStacks`.
- `PS_HUD_UnEquip` (0x100694b0): przy zdjęciu przedmiotu z ręki `_AI_HoldInventoryItems(-1,-1)`.
- `OnReturnFromMenu` (0x100b0070):
  - bohater dostaje `StatePosition` −2;
  - każda postać przelicza `Get/SetStaminaPointsMax` i `HitPointsMax`, zachowując procent;
  - u postaci nie zależą od menu (`GetHitPointsMax`: 20 × poziom, min. 100), więc w porcie to nic nie zmienia.

**Funkcje silnika** (port, `src/gamedll.cpp`): `PSEnclave::PropertyRaid` / `PropertyRevolution` (bool, zapisywane
w grze), `PropertyPlayerFame`, `PSPlayerMemory::PropertyChapter`, `PSNpc::PropertyLastFightTimestamp` (float),
`Entity::GetDirectionTo` (wektor jednostkowy).

## Drużyna: tłum, niewolnicy (Fix 617–618)

`gCInfo_PS::OnEndInfo` (Game 0x101c1270) po rozmowie z warunkiem: 14 → `JoinPlayerParty`, 15 → `DismissPlayerParty`,
28 → `JoinPlayerMob`, 29 → `JoinPlayerSlavery`, 33 → `DismissPlayerMob`, (34) → `WaitPlayerParty`. Warunki
(`AreConditionsFulfilled` 0x101c3370; `gCDialog_PS` +0x28 Teach, +0x29 Party, +0x2a Mob, +0x2b Slavery; `gCParty_PS`
rozmówcy +0x14 przywódca, +0x34 typ członka, +0x38 `Waiting`): 14 – `PartyEnabled`; 28 – `MobEnabled`, nie idzie z graczem
(przywódca ≠ gracz albo czeka), zadanie `Reto_FreeMine` w stanie 1; 29 – `SlaveryEnabled`, nie idzie z graczem; 33 –
`MobEnabled` i drużyna.

Skrypty dołączenia (`JoinPlayerParty` 0x100a8480, `JoinPlayerMob` 0x100a8900, `JoinPlayerSlavery` 0x100a8d30):
`PartyMemberType` = 5 → 0x100a82a0 (przywódca gracz, `Waiting` false, `FullStop`, `ZS_FollowPlayer`); inaczej
`PrintGameMessage(GO_PartyJoin / GO_MobJoin / GO_SlaveJoin, $(name) = GetFocusName, typ 8)`, 0x100a7ca0 (zwolnienie
punktu: `SetUser(None)`, `UserCount` − 1, cel None), `SetPartyLeader(gracz)`, `Waiting` false, `PartyMemberType` 1 / 2 / 3.
Odprawienie (`DismissPlayerParty` 0x100a8690, `DismissPlayerMob` 0x100a8b10): typ 5 → 0x100a83e0 (nieodczytane);
inaczej `PrintGameMessage(GO_PartyDismiss / GO_MobDismiss, typ 7)`, przywódca None, `TimeStampTransformed` = czas gry,
`Waiting` false; `DismissPlayerParty` dla typu 4 `FullStop` + `ContinueRoutine`, inaczej 0x100a7ca0 i typ 0;
`DismissPlayerMob` od razu typ 0.

### Drużyna i prowadzenie (Fix 684–690)

- `gEPartyMemberType` (`Game.dll`): 0 None, 1 Party, 2 Mob, 3 Slave, 4 Controlled, 5 Summoned. Typ 5 to przywołaniec
  (wcześniej opisany tu błędnie jako towarzysz z historii): 0x100a82a0 przy dołączeniu, 0x100a83e0 przy odprawieniu
  (`FullStop`, `ZS_RagDollDead`; poza zasięgiem `AIMode` 9 Abandoned; przywódca None, `Waiting` false).
- **`CanJoinPlayerParty`** (0x100a80a0, wołane przez `gCInfo_PS::Execute` przy warunku 14): typ 5 zawsze tak.
  Inaczej dla każdego członka drużyny gracza typu 1: idzie z graczem (`Waiting` false) i jest w zasięgu przetwarzania
  → nie (`IS_Running_NoParty` 0x100b6e00: `GO_NoParty`, typ komunikatu 13, SVM `JoinRefuse`); czeka albo jest daleko →
  `DismissPlayerParty`. Za bohaterem idzie naraz jeden członek typu 1 (tłum i niewolnicy osobno).
- **`WaitPlayerParty`** (0x100a8f40): typ 5 → 0x100a8340 (nieodczytane); inaczej `GO_SlaveDismiss` (typ 7),
  `Waiting` true, `FullStop`, `ZS_WaitForPlayer`.
- **`StartGuidePlayer`** (0x100a9110): 0x100a7ca0, przywódca gracz. **`StopGuidePlayer`** (0x100a9200): tylko gdy
  przywódcą jest gracz – przywódca None, `TimeStampTransformed` = czas gry. **`StopBringNPC`** (0x100a9370):
  `PartyEnabled` false, `DismissPlayerParty`.
- **`ZS_FollowPlayer`** (0x10012990): `AIMode` 11 PlayerParty, `_AI_StandUp`, `_AI_HoldInventoryItems`, callback
  `OnFollowPlayer`, `ZS_FollowPlayer_Loop`. Pętla (0x100131f0) co 1 s: dalej od gracza niż odstęp → `_AI_Goto_Ext`.
  Odstęp (0x10012d40) = (miejsce wśród członków, którzy idą – nie czekają i nie są w `ZS_WaitForPlayer`, w kolejności
  `PSParty::GetMembers` – + 3) × 150 cm (0x10107560): pierwszy 450 cm, drugi 600 cm…
- **`OnFollowPlayer`** (0x10012f50): `AssessActivePerception`, cel nieosiągnięty, twarzą do gracza; w odstępie →
  `StopAIGoto`. Gracz pływa albo nurkuje → `ZS_WaitForPlayer`. Tłum (`MobEnabled`) dalej niż 62000 cm (0x10107788) od
  enklawy `Fireclan` (i pole +0x290 ≠ 1) → przywódca None, typ 0, `TooFarFromMeetingPoint`, `ContinueRoutine`.
- **`ZS_WaitForPlayer`** (0x10014200): `AIMode` 11, twarzą do gracza, `ZS_WaitForPlayer_Loop` (0x10014330) co 1 s:
  przywódca nie gracz albo gracz już nie pływa → `ContinueRoutine` (dalej za graczem).
- **`ZS_GuidePlayer`** (0x10013b20): `AIMode` 11, `_AI_HoldInventoryItems`, `OnGuidePlayer`, pętla (0x10013e90):
  `_AI_Goto_Ext` do `GetCurrentDestinationPoint`; u celu twarzą do gracza i `ZS_GuidePlayer_Wait`. `OnGuidePlayer`
  (0x10013d60): gracz dalej niż 1000 cm (0x10107588) i poza polem widzenia albo nie bliżej celu niż przewodnik →
  `ZS_GuidePlayer_Wait`. `ZS_GuidePlayer_Wait` (0x100140f0): nie u celu i gracz bliżej niż 800 cm (0x101075b0) →
  dalej.
- **`MagicTeleport`** (0x100573d0): teleport tylko bohatera (i `Smn_Light`); członkowie drużyny typu 1–3
  `WaitPlayerParty`, typu 0 i 5 `DismissPlayerParty`, typu 4 przywódca None i `ContinueRoutine`.
- **`GetFollowTime`** (0x10010240) to nie towarzysze: czas pościgu w `ZS_Attack` (0x100158c0) i `ZS_WatchFight` przed
  `*_WaitForFlee`: wilk (gatunek 10) 15 s przy sprincie gracza, inaczej 20 s; przy opcji +0x1eb nie-człowiek/nie-ork
  9 s; reszta 5 s.

### Arena (Fix 689)

- **`ZS_Arena`** (0x100119a0): `AIMode` 5 Arena, `AttackReason` 18, `_AI_Goto_Ext` do celu, pełne życie i
  wytrzymałość, `RefreshWeaponry`, twarzą do gracza, `_AI_SelectWeapon`, `OnArena`, `ZS_Arena_Loop`.
- **`OnArena`** (0x10011e60): strefa gracza = cel → `AssessTarget` z powodem 18.
- **`ZS_Arena_Loop`** (0x10011f40): arena celu (`GetAnchorPoint`) ma `gEArenaStatus` 0 None (bohater wyszedł) →
  `YouLeftTheArena`, `GO_ArenaWarning` (typ 13), `FullStop`, `AttackReason` 18, napastnik None, cel gracz,
  `ZS_Attack_Arena_End`.
- **`ZS_Attack_Arena_End`** (0x1001ae70): czekanie 700 ms, `AttackReason` 0, napastnik None, `ZS_Attack_End`.
- Koniec pojedynku bez zabijania: obie strony nie są sobie wrogie, więc `IsDeadlyDamage` daje ogłuszenie
  (`ZS_Unconscious`, na arenie 20 s i +15 życia na sekundę, Fix 683). `gCQuest_PS::OnNPCDefeated`: pokonany bohater →
  Lost, pokonany przeciwnik → licznik (sukces); `OnNPCKilled`: zabity przeciwnik → Failed; `OnLeave`: bohater wyszedł
  w trakcie walki → Lost.


## Log PC z loggera (g3dll-log, ~20 min: Ardea → Reddock) – ustalenia (Fix 622–623)

- **Obracanie się do bohatera** (`ZS_ObserveSuspect`) uruchamia `AssessActivePerception` (0x100295f0), wołane z
  `OnWork`, `OnFollowPlayer`, `OnGuidePlayer` i pętli stanów (nie przez silnik, więc logger nie widzi samego wywołania,
  tylko `SetTask ZS_ObserveSuspect`). Kolejność: ważna informacja w ≤ 2000 cm (`AssessTalk`), ucieczka, cel walki,
  ciało do zjedzenia, drużyna, **`AssessPlayerZone`** (0x1002fca0), `ZS_Threaten`, **`AssessPlayerWeapon`**
  (0x1002f780; `ZS_ObserveSuspect` tylko u niewolnika – stronnictwo 8 – inaczej `ZS_ReactToWeapon`), strażnik bramy,
  `AssessPlayerSneaking`, komentarz (`StartComment`).
- `AssessPlayerZone` pyta `Entity::GetZone` bohatera (Script.dll 0x10019410: strefa nawigacji, **każdy `Type`**), potem
  właściciel (`GetAIZoneOwner`), `GetZoneAttitudeToPlayer` ≠ 1 i `SecurityLevel` ≠ 0; przy 2/3 i właścicielu tej samej
  strony (0x1000f620 == 1) i różnicy wysokości ≤ 330 cm (DAT_10107590) `ZS_ReactToZone`, inaczej `ZS_ObserveSuspect`.
  Na PC w Reddock (Sebastian, RebWarrior_07) – port nie miał tam stref: pliki nawigacji Reddock nie mają `_reddock_` w
  nazwie, a port brał tylko wnętrza (`Type` 1). Fix 622: strefy z właścicielem każdego typu (`GetZone`), także z plików
  spoza miast (`World::ownerZonesOutside`); kradzież dalej tylko wnętrza (`GetIndoorOwnerZone`). Log:
  `owned zones outside the towns' files (Fix 622, GetZone): N, owners named M, Type …; files …` i
  `owned rooms of <miasto> …, SecurityLevel …, Type …`.
- **Spanie** na PC: `_AI_Goto_Ext` do łóżka, `PS_Interact_SleepBed` (`gEAction` 83, `GetAniStateByAction` = 10 –
  leży), **potem** `ZS_Talk` z łóżkiem; polecenie `Sleep` (ID1 = godzina): `SetManaPoints`, `ContinueRoutine` →
  `PS_Normal` (wstaje). Fix 623: port w tej kolejności (najpierw się kładzie, rozmowa łóżka na leżąco; rozmowa bez
  wyboru godziny – wstaje). Log: `sleep: … lies down first …`, `sleep: lies in the bed: the talk of the bed`.
- **Kliff** na PC: `SetGameEvent Kliff_IsFree`, `Kliff_WantsToGoReddock`, `SetSlaveryEnabled true` (z tym
  `StartBringNPC(Kliff, Javier)`, pusta funkcja), wybór bohatera `SaySVM CmdSlaveJoin` → `JoinPlayerSlavery`:
  `SetPartyLeader`, `Waiting`, `PartyMemberType` = 3; koniec rozmowy → `ContinueRoutine` → `ZS_FollowPlayer`
  (`AIMode` 11). W Reddock rozmowa z Javierem: `SetPAL Reb`, `SetRoutine Reddock`, `SetSlaveryEnabled false`, `Give
  It_Gold 300`, `GiveXP 50`. Port robi to od Fix 618/620 – do sprawdzenia w grze.
- **Sektory Ardei**: w rozmowie z Javierem (`Javier_HisDuties`) `SetSectorStatus G3_Myrtana_01_Ardea_NPC_02 true` i
  `…_NPC_01 false`.

## Walka wręcz jak w `Script_Game.dll` i `Game.dll` (Fix 629–635)

Odczytane z dekompilacji: `PS_Melee` (0x1007e280), `PS_Melee_Loop` (0x1007e750), `PS_Melee_Attack` (0x1007eee0),
polecenia `_AI_Attack` (0x100381a0), `_AI_QuickAttack` (0x10048340), `_AI_PowerAttack` (0x10047c30),
`_AI_Parade` (0x10046810), `_AI_JumpBack` (0x10046560), wywołania zwrotne `OnAI_Attack` (0x100385e0),
`OnAI_QuickAttack` (0x10048830), `OnAI_PowerAttack`, `OnAI_Parade` (0x10046d80), stany zachwiania
(`ZS_Stumble` 0x10022710, `ZS_QuickStumble` 0x10022cd0, `ZS_ParadeStumble` 0x10023210, `ZS_HeavyParadeStumble`
0x100229b0, `ZS_SitKnockDown` 0x10023530 i `_Loop` 0x10023950), `AssessHit` (gałąź parady 0x1002c48d–0x1002c8bd),
`CanParade` (0x1000d480), `CanParadeMoveOf` (0x1000d640), `IsInParadeMode` (0x1000d870). Z `Game.dll`:
`gCScriptProcessingUnit::sAICombatMoveInstr` (0x101696e0), `sAICombatMoveStart` (0x1016abb0), `sAICombatMoveItlLoop`
(0x1016dd00), `sAICombatMoveStartRecover` (0x1016e360).

### Fazy ruchu walki

Tablica `g_pstrPhaseString` (`Game.dll` 0x103f7808, wypełniana przy starcie, 0x10217b9c):
0 `Raise`, 1 `Hit`, 2 `Aim`, 3 `Recover`, 4 `Begin`, 5 `Loop`, 6 `End`, 7 `Full`.

Tablica `g_pstrPoseString` (0x103f7878): 0 `None`, 1 `P0`, 2 `P1`, 3 `P2`, 4 `P3`.

Nazwa pliku ruchu: `<Aktor>_<AniState>_<UseType L>_<UseType R>_<poza startowa>_<akcja>_<faza>_N_<strona>_00_%_00_<poza końcowa>_<cm>[_L|_R].xmot`, np. `Hero_Stand_None_1H_P0_PowerAttack_Hit_N_Fwd_00_%_00_P1_125_R`.

| Polecenie | Grane fazy | SP |
|---|---|---|
| `_AI_Attack`, `_AI_QuickAttack`, `_AI_SimpleWhirl`, `_AI_WhirlAttack` | `Hit` | −10 / −10 / −10 / −40 (Attack i Quick −12 w trybie alternatywnym) |
| `_AI_PowerAttack` | `Raise`, potem `Hit` | −20 (po `Raise`) |
| `_AI_PierceAttack`, `_AI_HackAttack`, `_AI_FinishingAttack` | `Raise`, `Hit`, `Recover` | −10 / −20 / 0 |
| `_AI_Parade` | `Begin` | 0 |
| `_AI_JumpBack` (akcja 51) | `Hit` | −10 |
| zachwiania (`_AI_Stumble`, `_AI_QuickStumble`, `_AI_ParadeStumble`, `_AI_HeavyParadeStumble`) | `Hit` | 0 |

- **Recover.** Po fazie `Hit` silnik sam uruchamia `Recover` (`sAICombatMoveStartRecover`: `_Hit_` → `_Recover_`, poza bieżąca) i ją puszcza (właściciel ruchu 6). Polecenie się kończy, a każde następne przerywa `Recover` od razu. Nie ma kombinacji 1-2-3 ani mocniejszego trzeciego ciosu.
- **Strona ruchu (`sAICombatMoveStart`)** liczona jest przy każdej fazie:
  - cel w zakresie ±45° (cos ≥ 0,7071, `Game.dll` 0x10308538) → `Fwd`;
  - inaczej `Left` / `Right` według znaku iloczynu wektorowego kierunku patrzenia i kierunku do celu;
  - cel za plecami (> 0,75π, 0x10308530) → według `HitDirection` rutyny (0 `Left`, 1 `Right`);
  - brak pliku dla strony → `Fwd` (zamiana dziewiątego słowa nazwy).
- **HitDirection:**
  - `_AI_Attack` ustawia je według pozy: P0, P2 → 1; P1, P3 → 0.
  - `_AI_QuickAttack` przy pozie P0: przy 0 gra `QuickAttackR` i ustawia 1, w przeciwnym razie gra `QuickAttackL` i ustawia 0. Szybkie ciosy idą więc na przemian R, L.
- **Obrót do celu** (tylko akcje ataku): prędkość kątowa = kąt do celu / czas ruchu (`GetMaxTime` / szybkość). Postać patrzy na cel, gdy ruch się kończy.
- **Krok:** długość z nazwy pliku (słowo 13) na czas ruchu.
- **`_Begin_`:** po połowie długości (`0x10308048` = 0,5) faza się kończy, a `AniState` jest ustawiane z akcji.

### Kiedy broń rani

- `OnAI_Attack`: gdy czas stanu przekroczy 0,25 s (0x10107428), broń dostaje grupę kolizji 7 i czyszczoną listę trafionych.
- `OnAI_QuickAttack` i `OnAI_PowerAttack`: po 0,1 s (0x10107430). Przy silnym ataku wywołanie zwrotne jest ustawiane dopiero po `Raise`, więc broń rani od początku `Hit`.
- Koniec polecenia (koniec `Hit`): grupa 5, broń przestaje ranić. `Recover` nie rani.
- `PowerAttack` z dwiema broniami: po 1 s `StatePosition` 2 (podwójne obrażenia).

### Polecenia gracza

- `PS_Melee_Loop` w każdym kroku bierze pierwsze polecenie z listy gracza (0x10118d54) i przechodzi do `PS_Melee_<akcja>`. Każdy cios dodaje stałą do `LastHitTimestamp`.
- Lista ma jedno miejsce: nowe polecenie czyści ją i dopisuje siebie (0x10007940). Polecenie jest zdejmowane, gdy rusza (`FUN_100079a0` na początku `_AI_*`).
- Cel gracza: obiekt z wejścia w zakresie 45° azymutu i elewacji (0x10107718), inaczej fokus, inaczej ostatni cel do 500 cm.
- `_AI_Attack` i `_AI_JumpBack` liczą `GetStaminaPoints < 1`, ale wyniku nie używają: brak blokady przy zerowej wytrzymałości.

### Parada (`AssessHit`)

- **Kiedy trzyma.** `_AI_Parade` gra `Parade_Begin`. `OnAI_Parade` ustawia `AniState` 4 (parada trzyma, `IsInParadeMode`) dopiero po 0,5 s stanu (0x10107468; 0,3 s, 0x10107708, z bajtem opcji +0x1eb). Cios we wcześniejszą paradę wchodzi jak w każdego.
- **Brak parowania.** Nie ma okna parowania, kontry ani odrzutu atakującego: atakujący nic nie dostaje.
- **`CanParade`:** `CanParadeMoveOf`, `IsInParadeMode`, akcja ≠ `HackAttack`, przy opcji +0x1eb też ≠ Pierce/Whirl/Finishing/Sprint, atakujący w polu widzenia (`IsInFOV`).
- **`CanParadeMoveOf`:**
  - pięści parują tylko pięści, obaj człekokształtni;
  - broni nie paruje się pięściami;
  - `PierceAttack` i `HackAttack` tylko tarczą;
  - `PowerAttack` tak (przy opcji +0x1eb dwie bronie tylko tarczą).
- **Koszt w wytrzymałości:** `−(cios/2)`, gdzie cios to obrażenia przed ochroną i mnożnikiem ruchu.
  - Z tarczą (`FUN_100040f0(9,2)`) koszt to `k − k/4`.
  - Bohater z `Perk_Shield_2` płaci `k/2`.
  - Czego zabraknie w SP, idzie z życia: `AddHitPoints(min(0, SP + koszt))`.
- **Reakcja**, jeśli obrońca dalej żyje:
  - siła ciosu < 3 → `ZS_ParadeStumble` (akcja 20/21, `ParadeStumbleL/R` według `_L.` ruchu ciosu, `AniState` 4, parada zostaje);
  - siła ≥ 3 → `ZS_HeavyParadeStumble` (akcja 24, `AniState` 2, parada puszczona).
  - Jeśli życie spadło do zera, dalej idzie zwykła gałąź trafienia.
- **Wariant z opcją +0x1eb:** efekt `eff_col_wh_01_me_me` / `…metal_wood_01` i faza `Recover` reakcji.

### Odskok i uniki

- `PS_Melee_JumpBack` → `_AI_JumpBack`: akcja 51, faza `Hit`, −10 SP. Odskok nie ma czasu, w którym nic nie trafia: chroni tylko droga ruchu.
- `ZS_EvadeLeft/Right/Forward/Backward` (0x100401d0…) to akrobatyczne uniki bohatera (`Hero_EvadeLeft___P0________P1_`, `…LeftSpin…` przy pozie P1/P3), bez kosztu. Łączą się, gdy z ruchu zostało mniej niż połowa (0x10107408). Port ich nie ma.

### Powalenie do siadu (`ZS_SitKnockDown`)

- Gra `SitKnockDown_Begin` (faza 4, akcja 29), raz pozę siedzenia (`sAIPlayAniInstr`, akcja 0x1d), potem `ZS_SitKnockDown_Loop`.
- **NPC wstaje od razu:**
  - `ZS_SitKnockDown_GetUpParade` (31), gdy cios był `PowerAttack`, `PierceAttack` albo `HackAttack`;
  - inaczej `ZS_SitKnockDown_GetUpAttack` (30).
- **Gracz:** wstaje według swojego polecenia (atak → `GetUpAttack`, parada → `GetUpParade`), do tego czasu siedzi.

### W porcie

- `CombatSystem::startAction`:
  - fazy jak w tabeli: Attack i Quick od razu `Hit`, Power `Raise` + `Hit`;
  - strona ruchu z `sideOf`, obrót z `aimAt` / `turn`;
  - log `fight: X Attack Left (Hit), harms after 250 ms, turns N deg/s`.
- `strikes`: rani od `harmAfter` (0,25 / 0,1 / 0,1 s czasu ciosu) do końca `Hit`.
- **Kolejne polecenia:** `finishStrike` bierze następne polecenie po `Hit`, `Recover` przerywa każde polecenie. Gracz ma jedno polecenie w kolejce, najnowsze.
- `resolve`, parada:
  - działa po 0,5 s (`paradeReady`);
  - koszt połowy ciosu z `blowBeforeProtection`, tarcza i `Perk_Shield_2`, brak SP z życia;
  - `ParadeStumble` / `HeavyParadeStumble`;
  - log `holds the blow … stamina -N … -> ZS_ParadeStumble` i `parade … not held yet (N of 500 ms, OnAI_Parade)`.
- Odskok −10 SP, bez nietykalności.
- Siad po ciosie: NPC wstaje po upadku i jednym siedzeniu, gracz na swoje polecenie (`gets up (ZS_SitKnockDown_GetUpAttack)`).
- **Usunięte (nasze, sprzeczne z grą):**
  - okno parowania 0,2 s z kontrą 0,6 s i odrzutem atakującego;
  - koszty parady 10 / 4;
  - kombinacja 1-2-3 z mnożnikiem 1,25 i wymuszonym zachwianiem po trzecim ciosie;
  - przerwanie `Recover` dopiero od 40%;
  - nietykalność odskoku 5–45%;
  - obrót 9 rad/s;
  - odbicie ostrza od parady (Fix 491).

**Zostaje do przeniesienia:**
- wybór ruchu NPC (`SelectCombatMove` / `FAI_Active` / `FAI_Passive`): czas trzymania parady przez NPC jest nasz;
- osobne ruchy `HeavyParadeStumble`, `GetUpAttack` / `GetUpParade`;
- `PierceAttack`, `HackAttack`, `SimpleWhirl`, `WhirlAttack`, `FinishingAttack`;
- uniki akrobatyczne;
- pozy P1–P3 (port stoi w P0).

## Maszyna stanów ZS_Attack (Fix 764–768)

Odczytane ze `Script_Game.dll` (dekompilacja Ghidry, wersja oryginalna): `ZS_Attack` (0x10014480), `OnAttack` (0x100147c0),
`ZS_Attack_Loop` (0x10014d70), stany 0x100154e0–0x1001a380, `GetCombatWalkMode` (0x1001b060), `FUN_10010240`
(czas pościgu), `SelectCombatMove` (0x1004ec30) i `FAI_Active` (0x1004ee00). Z `Game.dll`: `sAIGotoStart` (0x10169b30).
Implementacja: `FightImpl::Brain` w `src/fight.cpp` (`select`, `act`, `loopStep`), pomocnicze wzory w `g3::rules`
(`combatWalkMode`, `chaseGiveUp`, `canHit`, `AttackMove`, `AttackConst`).

### Ruchy `SelectCombatMove` i stany, do których prowadzą (`ZS_Attack_Loop`)

| Ruch (`gEAction`) | Stan | Co robi |
|---|---|---|
| 1, 2, 3 | `_Attack`, `_PowerAttack`, `_QuickAttack` | `_AI_Attack` / `_AI_PowerAttack` / `_AI_QuickAttack`, potem `SetLastHit` i `Loop` |
| 6, 10, 11, 14 | `_SimpleWhirl`, `_WhirlAttack`, `_PierceAttack`, `_HackAttack` | te trzy ostatnie najpierw `_AI_Parade`; **nie ma ich w porcie** (brak ruchów w `CombatSystem`) |
| 9 | `_Sprint` albo `_PowerAttack` | ustawia akcję 9; `GetAttackRange(9)` mniejsze od odległości → `Sprint`, inaczej `PowerAttack` |
| 16 | `_Parade` | `_AI_Parade`; gdy akcja celu to cios (1–6, 9–11, 14) – `sAIWaitInstr` 2000 ms (parada trzyma co najmniej tyle) |
| 41 (0x29), 44 (0x2c), 49 (0x31) | `_Shoot`, `_Cast`, `_DrinkPotion` | **nie ma ich w porcie** |
| 50 (0x32) | `_Wait` | `sAIWaitInstr` 100 ms, `Loop` |
| 51 (0x33) | `_JumpBack` | `_AI_JumpBack` (odskok, w porcie `Action::Dodge`) |
| 52 (0x34) | `_Goto` | `sAIGotoInstr` typ 1 (do celu), tryb z `GetCombatWalkMode`; wywołanie `OnAttack_Goto` |
| 53 (0x35) | `_GoBack` | typ 2 (od celu), tryb 2; tylko gdy `CanEvade(cel, 2)`; wywołanie `OnAttack_GoBack` |
| 54, 55 (0x36, 0x37) | `_StrafeLeft`, `_StrafeRight` | typ 7 / 8, tryb 2; `OnAttack_Strafe` |
| 7, 8 | `_TurnLeft`, `_TurnRight` | typ 3 / 4 (wokół celu), tryb 2; `OnAttack_Turn` |
| 56 (0x38) | `_Sprint` | typ 1, tryb 3, zeruje `TaskTime` |

`sAIGotoInstr` (struktura: encja celu, tryb, typ): typ 1 – cel to encja (idzie do niej), 2 – od niej (odwrócony kierunek),
3 i 4 – punkt z boku (iloczyn wektorowy kierunku do celu i pionu), 5–8 – boczne punkty względem celu i postaci. Tryb:
0, 1, 2, 3 → tryb ruchu postaci 2, 3, 4, 5 (`SetMovementMode`; z `GetCombatWalkMode`: 1 chód, 2 bieg, 3 sprint).
`ZS_Attack_ChangePosition` (typ 1, tryb 2, wywołanie `OnAttack_Positioning`: dalej niż 500 cm (`0x10107420`) trwa
najwyżej 1 s, bliżej – `TurnLeft` / `TurnRight`, gdy `CanEvade(3 / 4)` i ruch 7 / 8 dostępny) **nie jest przeniesiony**: nie
woła go żaden ruch z `SelectCombatMove`, tylko inne funkcje (0x100b47b0).

### Wywołania zwrotne

- `OnAttack_Goto` (0x100158c0): najpierw `OnAttack`; potem, gdy powód ataku ≠ 11 (Intruder) i `GetTaskTime` > `FUN_10010240` →
  `ZS_Attack_WaitForFlee`; inaczej `SelectCombatMove` i przejście według tabeli wyżej (ruchy 0, 52–55 nic nie zmieniają, 56
  zostaje w `Sprint`, 50 wraca do `Loop`).
- `OnAttack_GoBack` (0x100165b0): po `StateTime` > `0x10107450` pyta `SelectCombatMove`; wynik 53 zeruje czas stanu, inaczej `Loop`.
- `OnAttack_Strafe` (0x10016a10), `OnAttack_Turn` (0x10016e50): po `StateTime` > `0x10107488` `Loop`; do tego czasu bez nowego wyboru.
- `OnAttack` (0x100147c0): cel w trybie 9 / 8 albo brak celu – `ZS_Attack_End`; `AIMode` 6 (rozmowa) – `ZS_Attack_WaitForDialog`
  (stoi, dopóki trwa rozmowa); cel pływa albo nurkuje – `ZS_Attack_WaitOnShore`; powód 15 (Prey) – `ZS_EatBody` przy celu
  dalej niż `0x101075b0`; atak na kogoś trzeciego (`FUN_1000e3b0`, `FUN_1000a070`) – nowy cel i `StartSayAttackReason`.

### Porzucenie pościgu (`ZS_Attack_WaitForFlee`, 0x1001a230 i `_Loop` 0x1001a380)

- `FUN_10010240` (czas, który wolno gonić): wilk (gatunek 10) 20 s (15 s, gdy gracz sprintuje), przy rozszerzonej SI
  (bajt opcji +0x1eb, `AIMode`) każdy, kto nie jest człowiekiem ani orkiem, 9 s, reszta 5 s. Powód ataku 11 nigdy nie
  porzuca. `TaskTime` liczy od początku `Goto` / `Sprint`.
- Stan: zeruje `LastDistToTarget`, człowiek i ork mówią `StandStill` (z powodem 11 `YesGetLost`), potem co `0x10107468` (0,5 s):
  cel w zasięgu `0x10107480` i dalej niż poprzednio → patrzy dalej; w zasięgu, ale nie oddala się → `ZS_Attack_Loop` (walka trwa);
  poza zasięgiem → `FUN_1001a4d0` (koniec ataku: `AIMode` 1, walka z graczem Cancel 3, `ContinueRoutine`).
- `ZS_Attack_WaitOnShore` (0x1001a0f0): co sekundę – cel dalej w wodzie i w zasięgu `0x10107588` (1000 cm) → czeka dalej; dalej →
  `FUN_1001a4d0`; cel wyszedł z wody → `Loop`.

### `FAI_Active` (0x1004ee00), rozszerzona SI – co przeniesione

- Gatunki 0, 1, 2, 4, 5, 8, 41, 50, 51: pełny zestaw punktowany (0x100067c0, wcześniej Fix 438–440), gdy nic – `Wait` (50).
  Teraz dla **każdego** celu (dotąd tylko dla bohatera z bliska) i z ruchami: `Goto` (52) przy braku zasięgu, obroty (7, 8) +65 przy
  nadchodzącym ciosie (rozdział „Punktowany wybór ruchu”), krok w tył (53) tylko gdy `CanEvade`.
- Cel to gracz, a postać nie jest z gatunków punktowanych: ruch 9 (`SprintAttack`), gdy jej bieżąca akcja to 9 albo
  `GetLastHitTimestamp` > 0x77 (to **znacznik czasu zegara gry w sekundach**, nie czas od trafienia: warunek jest spełniony
  po drugiej minucie gry, jeśli postać kiedykolwiek trafiła) i tryb walki (+0x48) ≠ 1. Dalej niż zasięg akcji 9 – `Sprint`, w
  zasięgu – `PowerAttack`.
- `CanHit` (`Script.dll` 0x1000bd00): zegar gry (sekundy) ≥ znacznik ostatniego trafienia + argument; argument to `MinHitDuration`
  z `ge3.ini` (6) albo 30 w punktacji (−35 do ataków). Zegar gry biegnie 12× szybciej od rzeczywistego (`kClockFactor`), więc
  6 → 0,5 s, 30 → 2,5 s. Zawsze prawda przy powodzie ataku 18 (Arena) i bez rozszerzonej SI. `SetLastHit` woła koniec każdego
  stanu ciosu.
- `FAI_Ranged` (0x10050370): cel w zasięgu `0x10107480` z wolną linią wzroku → ruch 41 (`Shoot`); bez linii wzroku – inny cel
  (`FUN_1000a070`); poza zasięgiem – 52. **Nieprzeniesione** (łucznicy NPC).

### Co w porcie jest zgadywane (Fix 764–768)

- Stałe wywołań zwrotnych `0x10107450` (0,5 s), `0x10107488` (1 s), `0x10107480` (2000 cm) – wartości w wersji Community Patch
  nie zostały znalezione (tamta wersja ma inny układ stanów); port czyta je z DLL gracza przy starcie (log
  `scriptdll: ZS_Attack constants`) i zostawia swoje, gdy odczyt jest niesensowny. `0x10107420` (500), `0x10107468` (0,5),
  `0x10107588` (1000) – wartości z innych funkcji, tej samej stałej.
- Tempo wywołań zwrotnych (co 0,1 s), prędkości ruchu: chód = krok ruchu `Move_Walk_N_Fwd` (nazwa pliku), wstecz i na boki =
  krok `Move_Walk_N_Back/Left/Right` postawy (150 cm/s, gdy nazwa nie podaje), bieg 450 / 500 cm/s, sprint 1,4 × bieg.
- `Entity::CanEvade` (nawigacja) – czysta droga 2 m promieniem na wysokości kolan; „tryb walki” (+0x48) – cel nie walczy z postacią
  (jego `target` to nie ona); zegar gry zaczyna od 0 przy starcie sesji; sprint gracza nieśledzony (zawsze 20 s dla wilka).
- Po `FUN_1001a4d0` postać przez 10 s nie bierze tego celu na nowo (nasze: w grze wróci ją percepcja i `AssessTarget`).

## Percepcja NPC, skradanie i reakcje (Fix 643–648)

Odczytane ze `Script_Game.dll` (dekompilacja Ghidry), wartości wyliczeń z rejestracji w `Game.dll`.

### Wyliczenia (rejestracja w `Game.dll`)

- `gEAIMode`: 0 Routine, 1 Reaction, 3 Combat, 4 Flee, 5 Arena, 6 Talk, 8 Down, 9 Dead, 10 Abandoned,
  11 PlayerParty.
- `gEAniState`: 2 Stand, 3 Sneak, 4 Parade, 5 Kneel, 6 SitGround … 10 SleepBed, 27 Wade, 28 Swim, 29 Dive.
- `gEAction`: 77 Sneak, 121 Warn, 122 Ambient, 127 WatchFight, 128 Cheer, 129 SuperCheer.
- `gELastFightAgainstPlayer`: 0 None, 1 Lost, 2 Won, 3 Cancel, 4 Running, 5 Friendly.

### Tabela percepcji (`FUN_100092f0`)

Dla każdej postaci gra liczy 10 slotów (po 0xac bajtów od `DAT_10118d70`, odległości w `DAT_10118e18`). W każdym
slocie jest najbliższa postrzegana postać danego rodzaju:

| slot | kto | zasięg (`FUN_10009180`) |
|---|---|---|
| 0 | gracz | 2000 (`DAT_101074c0`) |
| 1 | ten, kto ze mną walczy (`AIMode` 3, `CombatState` 1, cel = ja) albo `AIMode` 5 | 4000 (`DAT_101074c8`) |
| 2, 3 | nastawienie 1 Friendly, 2 Neutral | 700 (`DAT_101074c4`) |
| 4 | nastawienie 3 Angry | 1000 (`DAT_100fcf48`) |
| 5, 6, 7 | nastawienie 4 Hostile, 5 Prey, 6 Panic | 2000 |
| 8 | nieodkryte ciało (`AIMode` 8/9, nie `Discovered`) | 1000 |
| 9 | ciało przy nastawieniu 5 (do zjedzenia) | 1000 |

### Zmysły (`FUN_10008bd0`: A postrzega B)

- Nie postrzega, gdy: gracz ma cheat niewidzialności (`IsCheatInvisibleEnabled`); B ma efekt statusu 0x80/0x40;
  A ma efekt 0x40; B pływa albo nurkuje; A jest w `AIMode` 11, a B nie jest graczem; |y| wektora `GetDirectionTo`
  przekracza 1000.
- Stworzenie (A nieczłekokształtny) nie postrzega gracza dalej niż na 1000 cm (`DAT_10107588`), gdy ten jest w
  `AniState` 4, w `AniState` 3 (skradanie, `FUN_10001f10`) albo ma `Perk_Sneak_2` i jest w stanie z „PS_Ranged”
  w nazwie. Poza tym stworzenie postrzega zawsze (`FUN_100090a0`).
- Człowiek lub ork:
  - wzrok (`FUN_10008f70`): `IsInFOV`, a do tego ta sama strefa typu 1 (wnętrze) albo `IsFreeLOS`;
  - słuch (`FUN_10009100`): do 1000 cm, gdy B nie jest w `AniState` 3 ani 4 i nie stoi (`IsStanding`).

### `AssessActivePerception` (0x100295f0)

Kolejność gałęzi:

1. ważna rozmowa do 2000 cm (`DAT_10107480`);
2. slot 7 → `ZS_Flee`;
3. `IsUpset(gracz)` → `AssessTarget` (0x10031470) z `LastPlayerAR`;
4. slot 9 → `ZS_EatBody` (stworzenia);
5. slot 6 → `AssessTarget`, powód 14 Prey;
6. drużyna i slot 5 → powód 12 Enemy;
7. `AssessPlayerZone` (0x1002fca0);
8. slot 4 → `ZS_Threaten` – **tylko stworzenia**: `IsHumanoid(self)` ≠ 0 przeskakuje tę gałąź (0x10029aad, `jne`; poprawione w Fix 701, wcześniej zapisane odwrotnie);
9. `AssessPlayerWeapon` (0x1002f780);
10. strażnik bramy: `LastDistToGuardPoint − 80` (`DAT_10107778`) → powód 10 GateGuard;
11. gracz bliżej niż 500 cm (`DAT_10107420`): `HasCrimeRefuse`, `HasImportantInfo` …;
12. `AssessPlayerSneaking` (0x1002f5b0);
13. gracz bliżej niż 700 cm: `HasCommentInfo` → `StartComment`.

### Skradanie

- **`AssessPlayerSneaking`** (0x1002f5b0): wszystkie warunki naraz:
  - bohater jest w `AniState` 3 albo 4;
  - postać nie jest w `AIMode` 1 ani 2;
  - `GetAttitude` ≠ 1;
  - odległość ≤ 700;
  - postać go widzi (`FUN_10008f70`).

  Wtedy `FullStop`, cel = gracz, `ZS_ReactToSneak`.
- **`ZS_ReactToSneak`**:
  - `AIMode` 1;
  - SVM „WhatsThisSupposedToBe”, a po nim `SendPerceptionWarn` (0x10032bd0);
  - `_AI_StandUp`, `SetAlignmentTarget`;
  - po 200 ms `ZS_ObserveSuspect`.
- `Perk_Sneak_2` działa tylko w gałęzi stworzeń (stan „PS_Ranged”). Port nie ma tego stanu bohatera, więc tej gałęzi nie
  odtwarza.

### `ZS_Threaten` (0x100260f0, pętla 0x10026440)

- Na początku: `AIMode` 1, `_AI_HoldInventoryItems(-1,-1)`, `_AI_StandUp`, `SetAlignmentTarget`.
- W pętli, po kolei:
  1. bliżej niż 700 cm → `AssessTarget(7 Angry)`;
  2. dalej niż 1000 cm → `ContinueRoutine`;
  3. `TaskTime` > 5 (`DAT_101073f4`) → `AssessTarget(7)`;
  4. inaczej gest `gEAction` 121 Warn.

### `ZS_ReactToWeapon`

1. SVM `WeaponDown`.
2. Po 4 s, jeśli broń schowana → `WiseMove`.
3. Jeśli nie, `ISaidWeaponDown` i `SendPerceptionWarn`.
4. Po kolejnych 4 s → `AssessTarget(6 ReactToWeapon)`.

### Nastawienie

- **`GetAttitudeToPlayer`** (0x1000ef00):
  - przyjaciel typu 3 albo ta sama drużyna → 1;
  - członek typu 4 z innym przywódcą → 2;
  - typ 5 → 4;
  - przemieniony → 0;
  - pirat (stronnictwo 9) bierze stronnictwo enklawy;
  - `PoliticalPlayerCrime` → 4;
  - boss: `GetPoliticalFame` < 75 → 2, inaczej 1;
  - nie strażnik, enklawa z `KnownPlayerCrime` 4 i ta sama strona → 3;
  - `LastPlayerCrime` 3 albo `LastFight` 1/3 → 3;
  - strażnik lub enklawa: `KnownPlayerCrime` 3 → 3; `PlayerFame` < 75 → 2, inaczej 1.
- **`GetOutlawAttitude`** (0x1000e900): stronnictwo 7 wobec człekokształtnego spoza 7 i 9 → 4, w obie strony.
- **`GetFocusNameAttitude`** (0x1000f340) = `GetAttitude(self, gracz)`.
- **`IsUpset`** (0x100115d0): wymaga, żeby:
  - postać była graczem;
  - `LastFightTimestamp` > 0;
  - `LastFightAgainstPlayer` = 3 Cancel;
  - bohater nie był przemieniony.

  Okno zależy od `LastPlayerAR`:
  - 2–6, 8–10: w ciągu 0.24 (`DAT_10107490`);
  - 12, 13: w ciągu 1.2 (`DAT_10107498`);
  - 20: zawsze.

  `GetPlayingTime` (Script.dll 0x1001a000) liczy godziny gry z minutami jako setnymi (Fix 805): 0.24 = 24 minuty
  gry, 1.2 = godzina i 20 minut.
- **Port (Fix 1798):** `LastPlayerAR` trzyma magazyn właściwości skryptów (ustawia go `SetAttackReason` z DLL i powody portu wobec bohatera),
  więc `IsUpset` liczy DLL. `CancelAttack` (0x1001a4d0; self, other): other to gracz → `LastFightAgainstPlayer` 3 (nie, gdy jest przemieniony)
  i `LastFightTimestamp` (0x100113d0); zawsze `AIMode` 1, `ContinueRoutine`. Wołają: `ZS_Attack_WaitForFlee_Loop` (0x1001a380), `OnReactToZone`
  (0x100221c0), `OnExitProcessingRange` (0x100acdd0, gdy `LastFightAgainstPlayer` = 4) z celem, a `ZS_Attack_WaitOnShore_Loop` (0x1001a0f0) bez
  celu – wtedy bez pamięci. `World::cancelAttack`, `World::lastFightTick`. Potem postać nie jest już wroga (chyba że postawa ≥ 4), a o nowym
  ataku decyduje jej `AssessActivePerception`. `StartSayAttackReason` pada przed `LastFightAgainstPlayer` = 4, stąd `IGetYouStill`.
- **`IsTemporaryFriendlyToPlayer`** (0x100114c0): `LastFight` 5 Friendly w ciągu 1.2 (`DAT_101074a0`).

### `CallHelp` (0x100332e0, woła silnik po ataku)

- Gdy `AttackReason` wołającego to 3..5 → nic.
- Inaczej dla każdej postaci z `GetNPCs`, jeśli spełnia wszystko naraz:
  - `CanReceivePerceptionFrom`;
  - `IsGuard` (0x10010ce0);
  - nastawienie 1 do ofiary i nie 1 do napastnika;
  - odległość ≤ 1000.

  Wtedy `AssessTarget(npc, napastnik, 3 StopThief)`.
- **`CanReceivePerceptionFrom`** (0x10031c80) wyklucza:
  - gracza i samego siebie;
  - `AIMode` 9, 8, 7 (przy param 0), 6 i 10;
  - efekty statusu;
  - `ZS_FetchWeapon` i `ZS_Unconscious`.

### W porcie

- Interpreter x86 (`src/gamedll.cpp`), Fix 643:
  - import `g_fPosInfinity` = +∞ (bez tego tabela percepcji była pusta);
  - `rand` z CRT zastąpiony LCG 214013/2531011, jak w MSVC;
  - `FUN_10001280` (nazwa klasy przez `type_info`, zatrzymanie w CRT) zwraca „gCScriptAdmin”;
  - `GetNPCs` zawiera gracza;
  - nowe funkcje silnika: `IsSwimming`, `IsDiving`, `IsStanding`, `GetCurrentState`, `IsCheatInvisibleEnabled`,
    `PropertyAIMode` (z `World::npcAiMode`).
- `Viewer::zonesUpdate` (Fix 646) woła `AssessActivePerception` co 0.5 s:
  - dla spokojnych ludzi i orków do 2000 cm od bohatera;
  - strażników bram pomija (zostają w `guardsUpdate`).
- `ZS_Threaten`, `ZS_ReactToSneak` i `ZS_ReactToWeapon` wykonuje świat (`npcZoneReact` 3/4/5).
- `SendPerceptionWarn` i `CallHelp` idą z DLL (Fix 645, 647).
- Później przeniesione: `ZS_WatchFight`, `AssessFightSound` / `CheerFight`, `AssessDefeat` (Fix 806–809), także dla walk
  dwóch NPC (Fix 1160, sekcja „Percepcja walki NPC–NPC”); `HasImportantInfo` / `HasCommentInfo` (Fix 970).

## Walka dystansowa: łuk i kusza bohatera (Fix 658–662)

Źródło: `PS_Ranged.cpp` w `Script_Game.dll` (stany gracza `PS_Ranged_*`, `Shoot`, `OnGetAimAngle`, `OnPowerAim_Loop`),
`AssessHit` (0x1002b580) z pociskiem, `gCProjectile_PS` i `gCGUIManager::SetCrossHairSize` w Game.dll. Port:
`src/ranged.cpp`, `CombatSystem::missileHit`, `World::missileStrike` (fight.cpp), `g3::rules::RangedConst` (rules.h).

### Stany gracza

| Stan | Adres | Co robi |
|---|---|---|
| `PS_Ranged` | 0x100837e0 | AIMode 6, kamera tryb 2, `LastWeaponConfig` 1; amunicja w ręce: kusza → mnożnik 1,0, celownik, `Aim_Loop`; łuk → 0,2; bez niej: kusza `PS_Ranged_Aim` / łuk `PS_Ranged_Reload` |
| `PS_Ranged_Walk(_Loop)` | 0x10083f80 / 0x10084080 | celownik wył.; akcja 0x27 → `Reload`, 0x28 → `Aim`, 0x29 → kusza `Shoot` / łuk `Aim`, 0x2a → `Reload`, 0x4d → `Sneak` |
| `PS_Ranged_Aim` | 0x100844a0 | akcja 0x28, AniState 2; pusty slot → `StartSay MissingItem` → `Walk`; celownik, faza `Raise` (`sAIPlayAimInstr`, szybkość `FUN_100042a0`); kusza → `Aim_Loop`, łuk → `PowerAim` |
| `PS_Ranged_PowerAim` | 0x10084830 | lokalny callback `OnPowerAim_Loop`, efekt `eff_ani_fight_bow_raise_01`, animacja cięciwy na przedmiocie, faza `PowerRaise`; potem `Aim_Loop` |
| `OnPowerAim_Loop` | 0x10084b90 | `HitMultiplier = min(1, czas/DAT_101076d0) × DAT_10107508 + DAT_101076c8`; 0x27 → `Reload`, 0x29 → `Shoot` |
| `PS_Ranged_Aim_Loop` | 0x10084d60 | 0x27 → `Reload`, 0x29 → `Shoot`, 0x4d (kusza) → `Sneak`, szybkie sloty 0x83–0x8f |
| `PS_Ranged_Shoot` | 0x100850e0 | akcja 0x29, faza `Hit`, `Shoot()`, faza `Recover`; brak amunicji (`FUN_10002af0` < 0) → `StartSay LastOneGone`, `LastWeaponConfig` 0, ręce opróżnione, `PS_Normal`; kusza → `Walk`, łuk → `Aim_Reload` |
| `PS_Ranged_Aim_Reload` | 0x10085550 | łuk: akcja 0x2a; brak strzał → `Reload`; faza `Begin`, `HoldRightStack` (mnożnik 0,2), faza `End`; potem 0x28 → `PowerAim`, 0x29 → `Shoot`, inaczej `Walk` |
| `PS_Ranged_Reload` | 0x100859a0 | kusza z bełtem (gEUseType 7): akcja 0x2b (napinanie) z szybkością `FUN_100042a0`; `_AI_HoldInventoryItems`; kusza → 1,0 i `PS_Ranged_Aim`, łuk → 0,2 i `Walk` |
| `Shoot` | 0x10086450 | pocisk z szablonu amunicji w slocie; szczegóły niżej |
| `OnGetAimAngle` | 0x10083300 | kąt celowania i rozmiar celownika; szczegóły niżej |

Fazy (`g_pstrPhaseString`, Game.dll): 0 Raise, 1 Hit, 2 Aim, 3 Recover, 4 Begin, 5 Loop, 6 End, 7 Full. Ruchy bohatera
(pliki `.xmot`): `Hero_Stand_Bow_Arrow_P0_Aim_Raise/_PowerRaise/_Aim_O_{Fwd,Up,Down}`, `…_Bow_None_P0_Aim_Recover_O_*`,
`…_Reload_Begin_O_*` (pusta ręka), `…_Bow_Arrow_P0_Reload_End_O_*`, `…_CrossBow_None_P0_Cock_Begin_O_Fwd`, dobycie lewą ręką
`…_None_P0_HoldLeft_Begin/_End_N_Fwd`, chodzenie `…_Bow_Arrow_P0_Move_*` / `…_CrossBow_Bolt_P0_Move_*`. Fazy `Hit` dla łuku
gra nie ma (brak pliku). `_O_` to nakładki górnej części ciała; port kładzie je na nogi chodzenia i miesza Fwd z Up/Down
wg kąta celowania. Sloty szkieletu: `Slot_Bow`, `Slot_CrossBow` (plecy), `Slot_LeftHand_Weapon` (w ręce),
`Slot_RightHand_Weapon` (strzała).

### Akcje (gEAction)

0x27 przeładuj (z `FUN_10002e50(-1,-1)`), 0x28 Aim, 0x29 Shoot, 0x2a Reload, 0x2b napinanie kuszy. Port: wciśnięcie
ataku = 0x28, puszczenie = 0x29. Typ broni: `FUN_100032b0` = gEUseType broni w ręce przy konfiguracji 5 (dystansowa):
5 łuk, 6 kusza; amunicja 4 strzała, 7 bełt.

### Stałe (adresy wersji zdekompilowanej; wartość CP w nawiasie)

| Adres | Znaczenie | CP |
|---|---|---|
| `DAT_101076d0` | czas pełnego naciągu (s) | 1,95 |
| `DAT_10107508` | skala mnożnika naciągu | 0,8 |
| `DAT_101076c8` | mnożnik bazowy naciągu | 0,2 |
| `DAT_101073e8` | mnożnik kuszy | 1,0 |
| `DAT_100fcee8` | mnożnik świeżo nałożonej strzały | 0,2 |
| `DAT_10107418` | `ShootVelocity` = mnożnik × to | 200 |
| `DAT_101074f8` | tłumienie liniowe i kątowe pocisku | 0,01 |
| `DAT_100fcf04` | przesunięcie startu wzdłuż osi Z przedmiotu (cm) | 100 |
| `DAT_10107440` / `DAT_10107510` | odległość punktu celowania obcięta do [100, 4000] | 100 / 4000 |
| `DAT_10107518` / `DAT_10107638` | szybkość napinania kuszy z `Perk_Crossbow_3` / `_2` (NPC zawsze `_2`) | 2,0 / 1,5 |
| `DAT_10107468` | najmniejszy mnożnik, przy którym strzała ognista podpala (`CanBurn`) | 0,5 |

Port czyta je z `Script_Game.dll` gracza przy starcie (najpierw jako double, potem float, w rozsądnym zakresie; inaczej
wartość CP) – log `scriptdll: PS_Ranged constants: …`.

### Celowanie (`OnGetAimAngle`)

Gracz: punkt `PSCamera::GetScreenCenterPickPoint`, kierunek od (poza przedmiotu − oś Z × 100) do niego, znormalizowany;
kąt celowania = `dot(góra, kierunek)`. `GUI2::SetCrossHairSize(1 − clamp(odległość, 100, 4000) / 4000)`; w Game.dll
(`gCGUIManager::SetCrossHairSize` 0x1007d9b0 → 0x100a6bf0) rozmiar okna celownika między dwoma wartościami zasobu GUI.
NPC: cel = środek wysokości ramki celu × `DAT_10107508` albo pozycja + (0, `DAT_10107500`, 0); bez przedmiotu kąt
`DAT_10107518`.

### Strzał (`Shoot`) i pocisk (`gCProjectile_PS`)

- zatrzymuje `eff_ani_fight_bow_raise_01`, cofa animację łuku, tworzy pocisk z szablonu amunicji w slocie, efekt
  `eff_ani_fight_bow_shoot_01`, właściciel = strzelający, `CollisionShape(7,5)`, `TouchBehavior` 3;
- gracz: `PathStyle` 2 (ciało PhysX, balistyczny lot), `ShootVelocity` = mnożnik × 200, tłumienie 0,01, kierunek do
  punktu celowania; NPC: kierunek pozy i `SetTarget` (ścieżka 0, naprowadzanie na kość kręgosłupa celu);
- `ManaUsed` 0, `Quality` = jakość stosu, `DamageAmount` = obrażenia pocisku + `DamageAmount` broni; NPC: amunicja +1;
- zdejmuje jedną sztukę ze slotu, przy reszcie `EquipStackToSlot(następny, 0xe)`; zwraca, czy zostało więcej niż jedna;
- `OnTouch`: wbija się (`AddAttachment` na 60000 ms, gdy nie w gracza ani głowę i mniej niż 8 przyczepionych), kolizja
  wyłączona; orientacja wzdłuż przesunięcia (`LookAt`).

Wybór amunicji `FUN_10002af0`: stos w slocie 0xe, gdy pasuje (`FUN_10002d80` > 0); inaczej pierwszy z listy: łuk
`Arrow`, `PoisonArrow`, `FireArrow`, `ExplosiveArrow`, `BluntArrow`, `SharpArrow`; kusza `Bolt`, `Bolt_Sharp`.
Szybkość ruchu `FUN_100042a0`: zwykły balans – napinanie kuszy (0x2b) gracza: `Perk_Crossbow_3` → 2,0, `_2` → 1,5, inaczej
1,0; NPC 1,5; inne akcje 1,0; chory NPC × `DAT_101075e0`, arena na trudnym × `DAT_101075d8`. Alternatywny balans: 0x28 i
0x2a → 1, 0x2b jak wyżej, reszta wg wytrzymałości.

### Trafienie (`AssessHit` z pociskiem)

- cios = `DamageAmount × HitMultiplier` (ftol); × 2, gdy `FUN_10007250 == 2` (nieodczytane, czego dotyczy); × 2, gdy
  trafiona kość ma w nazwie `_Head`;
- bohater: + premia jakości + premia umiejętności (`GetPlayerSkillDamageBonus` 0x1002e410) + połowa zręczności, gdy
  zadającym jest przedmiot (`FUN_1002af70`; inaczej połowa siły); czary ze ścieżką 3 × 2;
- parada pocisku: tylko z tarczą (`FUN_100040f0(9,2)`), parada trzymana (`FUN_1000d870`), strzelający w polu widzenia
  (`FUN_1000de80`); koszt wytrzymałości = cały cios (z `Perk_Shield_2` połowa), potem `ParadeStumble`;
- `IsDeadlyDamage`: pocisk-przedmiot zabija, pocisk typu Impact (strzała tępa) człekokształtnego tylko ogłusza;
- ochrona (Fix 894): typy obrażeń 1–6 wybierają odpowiednio Impact, Blade, Missile, Fire, Ice i Lightning (`GetProtection`
  0x1002de50); bohater przekazuje do walki wszystkie sześć obliczonych ochron, również żywiołowych;
- `CanBePoisoned`: pocisk dystansowy zatruwa przy jakości 0x4 (`PoisonArrow`); `CanBurn`: jakość 0x8 i
  `HitMultiplier ≥ DAT_10107468`.

### Strzały specjalne i koniec `gCProjectile_PS::OnTouch` (Fix 1166–1167)

- `Shoot` (0x10086450) i `_AI_Shoot` tworzą pocisk z **szablonu samej amunicji** (`Entity::Spawn` z `GetTemplate`), więc
  jego `gCProjectile_PS` pochodzi z szablonu strzały/bełtu. Skrypt ustawia tylko `PathStyle`, `TouchBehavior` 3,
  `ShootVelocity`, tłumienie, `DamageHitMultiplier`, `Quality` (stos) i `DamageAmount` (+ łuk);
- koniec `gCProjectile_PS::OnTouch` (`Game.dll` 0x10152650): dotknięty bez `gCNPC_PS` (świat) – skrypt
  `OnProjectileTouchsLevel` (0x100b5ac0: cel bliżej niż obecny wróg → `ZS_Attack_ChangePosition`) i efekt
  `EffectPointImpact` (+0x6c) w miejscu pocisku; dotknięta postać – efekt `EffectTargetHit` (+0x70) i, gdy niepuste,
  `FuncOnTargetHit` (+0x74) z self = dotknięty, other = pocisk;
- **obszaru i obrażeń wybuchu w DLL nie ma**: `gCEntity::DoExplode` (0x1008f130) to wspólna funkcja zwracająca tylko
  `true`, `gCDamage_PS` nie ma promienia, a `Script_Game.dll` zna strzały specjalne tylko z nazwy: kolejność amunicji
  (`FUN_10002af0`), „Explosive” jak „Fire” na szkielety i lodowe golemy (`FUN_10007250`), jakość 0x8 w `CanBurn`
  (`ExplosiveArrow` podpala jak ognista). Reszta różnic (obrażenia, typ – tępa Impact ogłusza człekokształtnych,
  `IsDeadlyDamage`; ostra/`Bolt_Sharp` – inne `DamageAmount`/typ) to wartości szablonów;
- `CanBurn` pyta tylko o zadającego (jakość, mnożnik), nie o strzelającego – strzała NPC też podpala, także bohatera
  (bez `Perk_ResistHeat`).

Port: `ItemTemplate::projImpactFx/projTargetFx/projOnHit` (szablony o `UseType` 4/7), `World::ammoTouchLevel` /
`ammoTouchCharacter` (`src/ranged.cpp`). `FuncOnTargetHit` strzały uruchamiany tylko dla strzału bohatera w osobę, z
wiązaniem portu (self = bohater, other = cel) – w grze self = trafiony, other = pocisk (zgadywane, do sprawdzenia).

Ochrony Fire/Ice/Lightning NPC nie są jeszcze odczytywane z danych postaci. Stany podpalenia i zamrożenia po trafieniu
czarem NPC nie są też stosowane do bohatera; efekty na NPC są obsługiwane w `missileStrike`.

Port (Fix 658–662):
- Fix 658: zestawy ruchów łuku i kuszy, dobycie lewą ręką na `Slot_Bow`/`Slot_CrossBow` ↔ `Slot_LeftHand_Weapon`,
  nakładki faz na górną część ciała;
- Fix 659: maszyna stanów `PS_Ranged_*`, celownik HUD, `MissingItem`/`LastOneGone`, szybkość napinania z perkami;
- Fix 660: pocisk z lotem (prędkość × 100 cm/s, grawitacja 981 cm/s², tłumienie, wbijanie), `CombatSystem::missileHit`
  (wzór ciosu, głowa, zręczność, parada tarczą, `IsDeadlyDamage`), trucizna i ogień ze strzał;
- Fix 661: amunicja z ekwipunku w kolejności `FUN_10002af0` i wybór stosu do slotu, stałe z DLL;
- Fix 662: tempo zegara 12 odczytane z Game.dll;
- Fix 1711–1712: celownik HUD nie jest rysowany (życzenie użytkownika); przycisk rodzaju amunicji ustawia slot 0xe (jak `OnPlayerUseQuickSlot`
  0x10064450 dla strzał i bełtów), kolejność z `FUN_10002af0`; stos w ręce wymienia się od razu.

Zgadywane i brakujące rzeczy: `DoIT.md`, sekcja „Łuk i kusza”.
### Szybkość ruchów walki w porcie (Fix 669)

`rules::combatMoveSpeed` (`Script_Game.dll` 0x100042a0, zwykła gra i NPC). Wartość idzie do `sAICombatMoveInstr`,
a `sAICombatMoveStart` wpisuje ją do opisu ruchu (+0x13c) jako szybkość odtwarzania i dzieli przez nią `GetMaxTime`
przy kroku i obrocie. `Recover` po `Hit` dostaje tę samą szybkość (+0x160).

| Akcja | Szybkość | Stała |
|---|---|---|
| Attack z 1H w prawej (lewa pusta, tarcza, pochodnia, druga 1H) | 0,6 | 0x101074e8 |
| Attack z 2H, kosturem, toporem, halabardą | 0,7 | 0x10107634 |
| Attack, gatunek 2 | 1,4 | 0x101075f4 |
| PowerAttack: `Raise` / `Hit` (argument 0 / 1) | 1,5 / 1,0 (ork 1,0 / 0,7, dwie 1H 0,9) | 0x10107638, 0x10107528 |
| SprintAttack | 1,5 | |
| SimpleWhirl, Parade (16–18), Stumble/R/L | 1,3 | 0x101075f0 |
| ParadeStumble/R/L, QuickStumble | 2,0 | 0x10107518 |
| HeavyParadeStumble | 1,0 (dwie 1H 0,7) | |
| reszta (QuickAttack, JumpBack…) | 1,0 | 0x101073e8 |

`FUN_100040f0(a, b)`: przedmiot w lewej ręce ma `gEUseType` a, w prawej b. NPC: chory ×0,75 (0x101075e0), walka na
Arenie na trudnym ×1,25 (0x101075d8) – port tego nie ma. NPC bez typu broni bierze go z ruchów, które gra
(`_1H_` → 2, `_2H_` → 3, `_Fist_` → 8).

### Kombinacja przez pozy (Fix 672)

- `gCNPC_PS::TrackCurrentPose` (`Game.dll` 0x10144420):
  - poza główna (+0x1a0) to poza z 4. słowa nazwy bieżącego ruchu, a poza końcowa (+0x1a4) z 12. słowa;
  - kodowanie: `Pn_` → n+1, `Pxy` → 5 + 4x + y;
  - po połowie ruchu (0x10308048 = 0,5, ruch nie od tyłu) zamieniają się: poza główna = końcowa;
  - `ForceNextPose` (+0x1b0) wymusza pozę.
- `GetPrimaryPoseExt(akcja, faza)` (0x10144230):
  - dla Attack, Quick (3–5) i zachwiań 25–28 przy fazie 3 (`Recover`) zwraca pozę surowo;
  - w pozostałych przypadkach mapuje kody na 1 P0 / 2 P1 / 3 P2 / 4 P3 według ostatniej cyfry;
  - dla akcji spoza listy (Attack, Power, Quick, Parade 16–18, zachwiania, 0x7a) P2 → P0, P3 → P1.
- `GetAniName` wstawia tę pozę do nazwy (`<Aktor>_Stand_None_<W>_<poza>_<akcja>_<faza>_…`). Brak pliku → `Fwd`, dalej brak → `AddMissingAnimation` i polecenie się nie wykonuje.
- `sAICombatMoveStartRecover` buduje nazwę `Recover` z pozą dla fazy 3.
- **Okno kombinacji:** wynika z tego, że ruch zmienia pozę w połowie. Cios przed połową `Recover` zaczyna się w pozie końcowej poprzedniego cięcia, później w P0.
- **W porcie:**
  - `MoveSet::posed` (P1–P3), `MoveData::startPose` / `endPose` z nazw;
  - `CombatSystem::poseNow`;
  - `startAction` wybiera cios z pozy, `finishStrike` wybiera `Recover` z pozy.
  - Gdy pliku dla pozy brak, port gra cios z P0 (gra by odmówiła polecenia) i pisze `has no blow from Pn`.
- **Pliki bohatera 1H (lista `ciosy_pozy`, Fix 673):**
  - `Attack_Hit` Fwd: P0→P1→P2→P3→P0.
  - Left: P0→P2, P1→P12, P2→P22, P3→P32. Right: P0→P1, P1→P10, P2→P21, P3→P30.
  - `Recover`: P0/P1/P2/P3 Fwd, P1 Right, P2 Left, P10/P30 Right, P12/P22/P32 Left. Każdy kończy się w swojej pozie.
  - `QuickAttackL/R` z P0 kończą w P0. Z P1 L → P50, z P2 R → P60, z P3 L → P70 (kody 0x16–0x18 → P0).
  - Pliki `Raise` są dla każdej pozy, ale `_AI_Attack` ich nie gra.
  - Kombinacja trwa, dopóki gra powrót. Postawa (P0) ją kończy.

## Kto zabija, a kto powala – scenariusze według DLL (Fix 678–680)

Decyduje `IsDeadlyDamage` (0x1002db80), które port uruchamia w interpreterze `Script_Game.dll` (Fix 561). Wynik
zależy od danych, które port podaje funkcjom silnika.

| Scenariusz | Co liczy DLL | Wynik |
|---|---|---|
| Potwór bije człowieka/orka albo człowiek potwora | któryś nie jest człekokształtny (`IsHumanoid` 0x10010f20: gatunek 0 lub 5) | śmierć |
| Boss (`IsBoss` 0x10010bd0: miasto i `gENPCType` 2) albo `Xardas` | od razu prawda | śmierć (chyba że `CanBeKilled` fałsz: `Immortal`) |
| Gracz bije pokojowego mieszkańca | `GetAttitude(ofiara→gracz)`: `GetAttitudeToPlayer` (0x1000ef00) – bez przestępstw 2, po walce Lost/Cancel 3 | powalenie (ZS_Unconscious, 30 s) |
| Kradzież | `LastPlayerCrime` 3 (kradzież) → 3 Angry; miasto zna przestępstwo 4 i stronnictwo przyjazne → 3 | powalenie |
| Morderstwo / przestępstwo polityczne | `GetPoliticalPlayerCrime` stronnictwa → 4 Hostile | śmierć |
| NPC bije gracza | `GetAttitude(NPC→gracz)` = 4? (wróg polityczny, przestępstwo, powstanie miasta) | 4: śmierć gracza; inaczej gracz powalony 5 s |
| Najazd na Ardeę / odbijanie miasta | `GetRevolutionAttitude` (0x1000ea50): miasto postaci w statusie 1, jej stronnictwo wobec stronnictwa miasta (`GetPoliticalAttitude` z miastem), `Revolution`, `Raid`, `Switched` | strony powstania wrogie (4) → śmierć; reszta – stronnictwa (rebelianci i orkowie neutralni → powalenie) |
| Drużyna gracza | ten sam przywódca → 1 Friendly | powalenie |
| Uciekający (`AIMode` 4) przed tym, kto go goni | 6 Panic | śmierć |

`GetPoliticalAttitude` bierze stronnictwo samej postaci (miasta tylko dla piratów 9 i dla encji miasta). Stronnictwo
miasta liczy się w `GetRevolutionAttitude`, gdzie postać jest porównywana ze swoim miastem.

**Dane w porcie:**
- `gCEnclave_PS` z plików `.lrentdat` (`g3::loadEnclaves`, `World::enclaveData`): Status (w plikach 24 miasta, 2 ze statusem 1), PoliticalAlignment, Raid, Revolution, Switched. Zmiany ze skryptów mają pierwszeństwo.
- `LastFightAgainstPlayer` (`gELastFightAgainstPlayer`: 0 None, 1 Lost, 2 Won, 3 Cancel, 4 Running, 5 Friendly):
  - `ZS_Attack` (0x10014480) na gracza → 4;
  - `Defeat` (0x10027510) → 1 / 2;
  - `CancelAttack` (0x1001a4d0) → 3;
  - `ZS_Attack_End` (0x1001a610) → 2, gdy gracz leży, albo 5, gdy atakujący celu to gracz;
  - `OnWatchFight` → 5;
  - `ChangeEnclaveStatus` → 0.
  Port ustawia 4, 1, 2, 3 i 5 (Fix 1798).
- `GetPoliticalFame` z reputacji stronnictw portu.

## Magia (Fix 691–695)

### Dane czaru: `gCMagic_PS` (szablony `Spells/…_Spl_*.tple`, 106 czarów)

| Pole | Wartości w danych | Znaczenie |
|---|---|---|
| `MinManaCost` / `MaxManaCost` | 0…120 | mana fazy Load / Power |
| `CastType` (`gECastType`) | 0 (11), 1 (4), 2 (91) | → akcja w `GetCastAction` |
| `SpellType` (`gESpellType`) | 0 (5), 1 (81), 2 (20) | 0 MagicProjectile, 1 MagicInstant, 2 MagicSummon |
| `SpellTarget` | 0 (81), 1 (25) | 0 rzucający, 1 jego cel |
| `SpellDeity` | 0 Adanos, 1 Beliar, 2 Innos, 3 brak | premia z perku |
| `FuncOnCast` | MagicInstant, MagicSummon, MagicProjectile albo pusto | funkcja fazy Cast |
| `FuncOnTargetHit` | MagicTeleport, MagicTransform, MagicHeal, MagicFrostWave… | skrypt efektu |
| `Effect{Caster,Item,Target}{Load,Hold,Cast,Power}` | `eff_magic_*` | efekty faz |
| `AnimActionCast` | Summon, Manipulate, Heal, Transform, FlameSword | ruch rzucania |
| `Spawn` | GUID szablonu | pocisk albo przywołany |
| `ReloadDelaySeconds` | 0,2 | |

### Rzucanie (`Script_Game.dll`)

- **`GetCastAction` (0x10052a10):**
  - `Spl_Flamesword` → akcja 72;
  - `CastType` 0 → QuickCast 47, 2 → Summon 48;
  - `CastType` 1 → Cast 44, gdy mana < `MaxManaCost`, inaczej PowerCast 45 (gatunek 6 przy opcji 0x1ea tylko Cast).
- **`OnMagicHandleInput` (0x1007d360):** wciśnięcie klawisza 0xf daje akcję z `GetCastAction`. Puszczenie w `PS_Magic_PowerCast` przed 0,7 s (0x101076d8) zmienia akcję na `PS_Magic_Cast`. Klawisz 0x10 to przywołanie i parada kosturem.
- **`PS_Magic_Cast` / `QuickCast` / `PowerCast`:** `_AI_Cast`, potem `PS_Magic_Loop` albo `PS_Magic_Reload`.
- **`_AI_Cast_Begin` (0x10038ae0) i `_AI_Cast_Execute` (0x10039180):** fazy 0 → 2 → ruch (`GetAniEx` akcji i fazy, szybkość z 0x100042a0) → 4 → 5 → 0.
- **`_AI_StartCastPhase` (0x10039760):**

  | Faza | Co się dzieje |
  |---|---|
  | 0 | zeruje czar, cel i `ManaUsed` |
  | 1 | efekty *Hold* |
  | 2 | `ManaUsed = MinManaCost`, `AddManaPoints(−Min)` (nie dla kategorii 4 Alchemy), efekty *Load* |
  | 3 | przerwanie: mana wraca |
  | 4 | `ManaUsed = MaxManaCost`, dopłata `Min − Max`, efekty *Power* |
  | 5 | efekty *Cast* (*TargetCast* nie przy przywołaniu); stos o ilości < 2, nie `Permanent`, zdejmowany ze slotu; `FuncOnCast` albo według `SpellType`; `PSQuestManager::OnSpellCast` |

- **`MagicInstant` (0x10052c40):** `FuncOnTargetHit` na celu (przy `Spl_Hypnosis` na rzucającym).
- **`MagicProjectile` (0x10052db0):**
  - pocisk z `Spawn` z pozycji przedmiotu w ręce, właściciel = rzucający, grupa kolizji 7, cel;
  - `PathStyle` 3 (naprowadzanie) przy PowerCast 45, inaczej 0;
  - kierunek = przód rzucającego (+0,01 w górę);
  - `ManaUsed` pocisku = rzucającego.

### Obrażenia i śmierć

- **`AssessHit` (0x1002bcd6–0x1002bd59), bohater rzuca czar:**
  1. cios = `DamageAmount × DamageHitMultiplier` pocisku (×2 w głowę);
  2. pocisk z czarem: `min(cios, 100) × 2`;
  3. premia: `ManaUsed` 0 → cios × 2,0 (0x10107518), inaczej cios × INT / 100 (0x10107440);
  4. `GetPlayerSkillDamageBonus` (0x1002e410): + cios, gdy bohater ma perk bóstwa (Innos `Perk_Firemage`, Adanos `Perk_Watermage`, Beliar `Perk_Darkmage`);
  5. na koniec ochrona celu według rodzaju obrażeń.
- **`IsDeadlyDamage`:** czar zabija zawsze, chyba że `CanBeKilled` fałsz.
- **`CanBurn` (0x1002d530) / `CanFreeze` (0x1002d7b0):**
  - pocisk Fire 4 / Ice 5 z `PathStyle` 3, czyli tylko PowerCast;
  - obrażenia nie-pocisku Fire / Ice;
  - odporne gatunki 3, 4, 7, 48, 49, 52; bohater z `Perk_ResistHeat` / `Perk_ResistCold`.
- **`GetPlayerSpellDurationBonus` (0x100580c0):** tylko dla gracza: z perkiem bóstwa czaru zwraca `czas × 0,5` (0x10107408), który dolicza się do czasu (deszcz ognia, grad). **`GetTransformDuration` (0x100582a0):** wzór niżej w „Przemiany, wędrówka duszy, Świt do zmierzchu”.

### Stany ofiar

| Stan / czar | Działanie | Czas |
|---|---|---|
| `ZS_MagicSleep` (0x10059350, `_Loop` 0x10059720) | ruch akcji 0x7a; NPC po przebudzeniu: `WhatWasThat` i `ZS_FetchWeapon` | NPC 30 s (0x10107688), gracz 5 s (0x101073f4) |
| `ZS_Stunned` (0x1005dd70, `_Loop` 0x1005e300) | `_AI_Stumble`, potem `ZS_Stunned_End`: wstaje i `ZS_Attack` na napastnika | 8 s (0x10107534) |
| `MagicStun` (0x10058cb0) | wszyscy w 1200 cm (0x10107690) poza drużyną, martwymi i leżącymi | → `ZS_Stunned` |
| `ZS_Freeze` / `_Loop` (0x10058fd0 / 0x10059160) | `TimeStampFrozen` + pozycja zadania (czas); na koniec `eff_magic_icespell_burst_01/02/03` według gatunku | jak `AssessHit`: max(5, cios/20) × 12 sekund gry |
| `MagicFreeze` / `MagicBurn` | tylko `EnableFrozen` / `EnableBurning` | |
| `MagicHeal` | `AddHitPoints(max − teraz)` | |
| `MagicSleep` | warunek 0x1000e060, `FullStop`, `SetTask ZS_MagicSleep` | |

Czary obszarowe (`MagicHeatWave`, `FrostWave`, `ShockWave`, `Meteor`, `IceBomb`, `DestroyEvil`) w skryptach to jedna pusta funkcja 0x10056a80. Działają przez stany encji tworzonych przez `MagicSummon` i `MagicAreaDamageTick` – sekcja niżej.

### Przywołania i czary obszarowe (Fix 696–699)

- **`MagicSummon` (0x100530e0):** szablon `Spawn` czaru tworzony w pozie celu, bez celu przez `Entity::FindSpawnPose`
  rzucającego (porażka: „MagicSummon -> Could not find spawn pose.”). `Smn_Light` najpierw zabija istniejące `Smn_Light`.
  Właściciel = rzucający, czar ustawiony, `EffectTargetCast` na nowej encji, potem `FuncOnTargetHit(rzucający, nowa)`;
  `ManaUsed` jej `gCDamage_PS` = rzucającego. Encja żyje według swojego stanu `ZS_*`.
- **0x10054770 (odwołanie przywołańców):** członkowie drużyny rzucającego z `PartyMemberType` 5 (Summoned): `FullStop`,
  `ZS_RagDollDead`; sterowani (4): `GO_ControlDismiss`. Wywoływane przed każdym przywołaniem – jeden naraz.
- **0x10055210 (szablon, poza, bez efektu):** `FindSpawnPose` przy rzucającym (porażka: „SummonPartyMonster -> Could not
  find spawn pose”), `MoveTo`, efekt `EffectTargetCast`, `PSParty::Add`, `Waiting` fałsz, `PartyMemberType` 5,
  `PartyEnabled`. Rzucający NPC: jego przynależność i `AssessTarget` jego celu w 2000 cm (0x10107480); gracz:
  `ZS_FollowPlayer`.

| Skrypt | Adres | Co przywołuje |
|---|---|---|
| `MagicSummonDemon` | 0x100554e0 | Demon |
| `MagicSummonSkeleton` | | Skeleton_Sword |
| `MagicSummonGolem` | | Golem |
| `MagicSummonGoblin` | | Goblin |
| `MagicSummonArmyOfDarkness` | 0x100558a0 | N × Skeleton + N × SlaveZombie; N = 3 (INT < 250), 4 (250–299), 5 (≥ 300) |
| `MagicSummonMonster` | | tylko NPC Runak: Shadowbeast |
| `MagicSummonCompanion` | 0x10055b90 | szablon `Spawn` czaru |
| `MagicSummonLightning`, `MagicSummonMist` | 0x10056a80 | nic (pusta funkcja) |

**`MagicAreaDamageTick` (0x1005a0a0)**, parametry `{rodzaj obrażeń, fala, podstawa, los, szansa %, promień wewnętrzny,
promień, obrażenia w środku, na brzegu}`:

- kandydaci z `GetEntitiesByDistance` encji czaru: bez niej samej, właściciela, nie-NPC, martwych, drużyny właściciela
  (lider celu = właściciel albo lider właściciela = cel); w promieniu (fala: z parametru, deszcz: 1000, 0x100fcf48);
- fala: bez tych w promieniu wewnętrznym (gdy ≠ 0). Pusto → 0 i stan przechodzi w `ZS_Decay`. Inaczej najbliższy,
  obrażenia `round(środek + odl / promień × (brzeg − środek))`, promień wewnętrzny = odl + 5 (0x10107540);
- deszcz: `los(100) > szansa + min(5 × liczba, 70)` → nic; inaczej losowy cel, `los(los) + podstawa`;
- czar NPC w walce uwzględnia też bohatera w zasięgu, jeśli rzucający nie należy do drużyny gracza; czar bohatera
  i czar sprzymierzeńca nie dodają bohatera jako celu. Wcześniej `areaHitHero` istniała, ale lista kandydatów nigdy
  nie zawierała bohatera.
- `Entity::DoDamage(cel, encja, obrażenia, rodzaj)` → `gCEntity::DoDamage` (`Game.dll` 0x100666d0) ustawia
  `DamageAmount` i `DamageType` encji i woła `OnDamage` celu: `AssessHit` z encją czaru jako zadającym (czar, nie pocisk:
  0x1002af20 sprawdza własność pocisku, więc bez `min(cios,100) × 2`).

| Stan | Tabela | Rodzaj | Tryb | Liczby | Czas |
|---|---|---|---|---|---|
| `ZS_Meteor` (0x1005b750) | 0x10117030 | 4 Fire | fala | promień 500, 1000 → 1 | czeka 500 ms, potem co klatkę do pustki |
| `ZS_Lightning` (0x1005ba70) | 0x10117054 | 6 Lightning | fala | 500, 1000 → 1 | jak wyżej |
| `ZS_IceBomb` (0x1005bd90) | 0x1011700c | 3 Missile | fala | 1000, 600 → 1 | co klatkę do pustki |
| `ZS_Heatwave` (0x1005b230) | 0x10116fc4 | 4 Fire | fala | 1000, 400 → 1 | co klatkę (pierścień w `StatePosition`) |
| `ZS_Frostwave` (0x1005b4c0) | 0x10116fe8 | 5 Ice | fala | 1000, 200 → 1 | jak wyżej |
| `ZS_Firerain` (0x1005af30) | 0x10117078 | 4 Fire | deszcz | 50 + los(50), 33% | co 400 ms przez `TaskPosition` = 8 + los(4) s (premia perka 0: Fix 1147) |
| `ZS_Hailstorm` (0x1005a640) | 0x1011709c | 6 Lightning | deszcz | 50 + los(50), 33% | `Wth_Hailstorm`, 3 s narastania, 8 + los(4) s (+50%) co 400 ms w pozie gracza, 3 s wygasania |

`ZS_Mist`, `ZS_Light`, `ZS_Timebubble` – Fix 744–753, sekcja „Stany czarów i PS_Magic” niżej.

**W porcie (`src/magic.cpp`):** `World::magicSummon`, `magicSummonFunc`, `dismissSummons`, `spawnCreature`,
`areaSpellFromState`, `areaSpellStep`; obrażenia przez `World::areaHit` (`fight.cpp`) → `CombatSystem::missileHit`
z `projectile = false`. Stan encji czaru: pierwszy napis `ZS_*` jej szablonu (log `magic: Spl_… state ZS_…`).
**Zgadywane:** `FindSpawnPose` (2 m przed bohaterem, kilku przywołańców w kole), ciało przywołańca z postaci świata
o nazwie szablonu (albo `<nazwa>_NN`), inaczej `G3_<Słowo>_Body_01`.

### W porcie

- `g3::loadSpellTemplate` i `World::spellInfo`: szablon czaru i z `Spawn` obrażenia, rodzaj, mnożnik, `ShootVelocity` oraz efekt pocisku.
- `src/magic.cpp`: `heroCastStart` (z paska: runa albo zwój), fazy 2 i 5, ruch `Hero_Stand_…_P0_<akcja>_<faza>` (wczytywany przy starcie, log `hero cast motions:`), pocisk czaru (bez grawitacji, naprowadzanie przy PowerCast).
- `FuncOnTargetHit` i inne funkcje efektu uruchamiane w interpreterze `Script_Game.dll` (`World::spellScript`). Nowe funkcje silnika: `PSNpc::Enable/Is{Burning,Frozen,Poisoned,Diseased}`, `EnableStatusEffects`; `SetTask` `ZS_MagicSleep` / `ZS_Stunned`.
- **Zgadywane:**
  - bez `ShootVelocity` 2000 cm/s. Jednostka `ShootVelocity` odczytana (Fix 1102): km/h – `gCProjectile_PS::GetDirection`
    (`Game.dll` 0x10151e30) daje prędkość ciała = kierunek × `ShootVelocity` × 0,2777778 (0x10308178, 1/3,6) × 100
    (0x10308028), w cm/s; `ShootIteration` (0x101523a0) wpisuje ją do ciała. Kula ognia (100) leci 2778 cm/s, strzała
    przy pełnym naciągu (200) 5556 cm/s. Efekt lotu: napis `eff_*` szablonu pocisku inny niż `EffectPointImpact` /
    `EffectTargetHit`, które gra pokazuje przy trafieniu (Fix 1103);
  - (wymóg many ≥ `MinManaCost` nie jest zgadywany: sprawdza go `CanCast` 0x100798d0, Fix 744);
  - ruch rzucania wybierany po nazwie;
  - sen jako powalenie, ogłuszenie jako bezruch;
  - stuknięcie zawsze daje Cast (brak przytrzymania na PowerCast).

## Stworzenia: postawa gatunku, dzień, sen, jedzenie ciał (Fix 700–703)

Wszystko z `Script_Game.dll`; tablice skoków funkcji gatunków odczytane wprost z DLL (indeks bajtowy + tablica
adresów, wartości zwracane w każdej gałęzi), stałe zmiennoprzecinkowe z `.rdata`.

### Funkcje gatunków (`gESpecies`)

| funkcja | adres | prawda dla gatunków |
|---|---|---|
| `IsHumanoid` | 0x10010f20 | 0, 5 |
| `IsUndead` | 0x100112f0 | 1, 2 |
| `IsEvil` | 0x10010aa0 | nieumarli, 3, 4, 38, 48, 49, 50 |
| `IsAmbientCreature` | 0x10010140 | 24–28, 30–32, 35–37, 42–47 |
| `CanEatGround` | 0x1000e2a0 | 9–22, 29, 33, 34, 39, 52 |
| `IsAnimal` | 0x10057bd0 | 8–20, 22, 23, 29, 33, 34, 39 |
| `IsBig` | 0x10057de0 | 7, 21, 52 |
| `IsLarge` | 0x10057ec0 | 8, 12–16, 20 |
| `IsGame` | 0x10057fc0 | 11, 14, 15, 29 |
| `GetTravellingWalkMode` | 0x100a9c00 | 2 (bieg): 8, 9, 10, 14, 15, 19; reszta 1 (chód) |

`IsLivestock` (0x10011010, self, other): `other` musi być człekokształtny; 30 Chicken i 33 Pig → tak; 34 Cow → tak,
chyba że stronnictwo krowy ≠ 1 i nazywa się `Montera_Cow_01`; inne gatunki: self nie człekokształtny i
`GetAttitude(other, self)` = 1.

### `GetSpeciesAttitude` (0x1000fbc0)

Liczone, gdy `GetAttitude` (0x1000e3b0) nie rozstrzygnie wcześniej: dla gracza `GetAttitudeToPlayer` (0x1000ef00)
zwraca 0 u stworzenia bez stronnictwa, `GetPoliticalAttitude` też 0 – decyduje gatunek. `gEAttitude`: 1 Friendly,
2 Neutral, 3 Angry, 4 Hostile, 5 Predator, 6 Panic.

Self nieczłekokształtny i bez stronnictwa (`PoliticalAlignment` < 1):
- other stworzenie otoczenia → 2; ten sam gatunek → 1 (wobec gracza 2);
- self zły (`IsEvil`): other zły → 1, człekokształtny → 4, inaczej 2;
- 6 Goblin: człekokształtny → 4; 7, 41, 51 → 1; 17, 39 → 3;
- 7 Troll, 41 Ogre, 51: człekokształtny → 4; 6 → 1;
- 8 Minecrawler, 11 Boar: człekokształtny → 4;
- 9 Scavenger, 15 Rhino, 18 Varan, 20 Alligator, 22 FireVaran, 23 Bloodfly: człekokształtny → 3;
- 29 Deer: człekokształtny → 6;
- 10 Wolf, 12 Sabertooth, 13 Shadowbeast, 16 Ripper, 19 Snapper: człekokształtny → 3; 9, 11 → 5;
- 17 Lurker, 39 SwampLurker: człowiek (0) → 4; 6 → 5;
- 21 Trex, 52: człekokształtny → 3; 14, 15 → 5;
- reszta → 2.

Self człekokształtny albo ze stronnictwem: stronnictwo 4 wobec gracza → 2; other zły → 4; other 12 o nazwie `Zuben`
→ 2; other 6, 7, 8, 10–13, 16–22, 39, 41, 51, 52 → 4; reszta → 2.

Z percepcji (`AssessActivePerception`, tabela slotów wyżej) wynika zachowanie wobec bohatera: postawa 4 – atak
(slot 5, `AssessTarget` 12 Enemy), 3 – `ZS_Threaten` (slot 4, tylko stworzenia: do 700 cm atak, ponad 1000 cm koniec,
po 5 s atak), 6 – `ZS_Flee` (slot 7), 2 – nic. Drapieżnik (5) wobec ciała → `ZS_EatBody` (slot 9).

### Dzień stworzenia

`Rtn_Monster` (0x10086a10) to `ContinueRoutine`. `SelectRoutineTask` (0x100a9440) daje stworzeniu: punkt docelowy z
`UseType` 75 → `ZS_AnimalSleep`, 103/109 → `ZS_Monster`, inaczej (także bez punktu) → `ZS_Ambient`.

- **`ZS_Ambient`** (0x10088610): stworzenie nie otoczenia dostaje wywołanie zwrotne `OnGoto` (0x10086d50 =
  `AssessActivePerception`). `_AI_StandUp`, puste ręce (mucha krwiopijca na wodzie: `Fist`), `StartPosition`
  (przy pierwszym razie miejsce, gdzie stoi), idzie tam sposobem `GetTravellingWalkMode`, potem
  `GetRoutineTime` 0 → `ZS_Ambient_Sleep`, inaczej `ZS_Ambient_Loop`.
- **`ZS_Ambient_Loop`** (0x10088c40): tylko 33 Pig i 34 Cow idą do `GetRandomNavigationPoint` wokół startu,
  promień 0x10088420: `GetRandomNumber(200)` + 300 (double 0x10107670 = 300,0; stworzenie otoczenia + 200,
  0x10107418). Potem `_AI_Action(GetAmbientAction, czas 0x100076e0)` i znów `ZS_Ambient`.
- **`GetAmbientAction`** (0x100884c0): 9, 14, 15, 33 – `GetRandomNumber(100)` < 80 → 117 EatGround; 11, 29, 34 –
  < 50 → 117; inaczej 122 Ambient. Czas (0x100076e0): stworzenie otoczenia 10 + `GetRandomNumber(11)` s,
  inne 30 + `GetRandomNumber(31)` s (tryb testowy 10).
- **`ZS_Ambient_Sleep`** (0x10089410): `_AI_AniStateAction` 84 SleepGround; `_Loop` (0x10089660): `_AI_Action` 122
  przez 30–60 s, po `StateTime` > 60 s (double 0x101074f0) – `GetRoutineTime` ≠ 0 → `ZS_Ambient` (wstaje).
  Wywołanie zwrotne zostaje `OnGoto`: śpiący w `ZS_Ambient` dalej postrzega.
- **`ZS_AnimalSleep`** (0x100898c0, punkt 75): idzie na punkt, `_AI_AniStateAction`, wywołanie zwrotne
  **`OnAnimalSleep`** (0x10089f20): bohater bliżej niż 1000 cm (0x10107588), skradający się (`AniState` 3/4) – 500 cm
  (0x10107420); z `Perk_Sneak_2` skradanie (albo stan `PS_Ranged`) nie budzi wcale; `GetAttitude` ≠ 1, 2 →
  `FullStop`, `AssessTarget(7 Angry)`. `ZS_AnimalSleep_SleepGround` (0x1008a150): po 60 s `ContinueRoutine`.
- **`ZS_Monster`** (0x100987c0, punkt 103/109): idzie na punkt (`OnGoto`), potem `OnWork` i
  `ZS_Monster_Roam` (0x10098ed0): `_AI_Action(GetAmbientAction, 30 + GetRandomNumber(31))`; bez drogi → `ZS_Ambient`.
- **`ZS_Herd`** (0x100971d0): punkt 103 → `ZS_Herd_EatGround` (0x10097590, akcja 117), 104 → `ZS_Herd_DrinkWater`
  (0x100977a0, akcja 118), 30–60 s; bez punktu je na miejscu. Nie ustawia go żadna rutyna ani `CurrentTask` w danych.
- **`ZS_EatBody`** (0x1001d1f0): wywołanie zwrotne `OnEatBody_Perception`, idzie do ciała (cel alternatywny), na
  222 cm (double 0x101076a0) `ZS_EatBody_Loop` (0x1001d850): `_AI_Action` 117 przez (`GetRandomNumber(3)`+2)·60 s,
  potem `ContinueRoutine`. **`OnEatBody_Perception`** (0x1001d5a0): postrzegany ze slotów 7, 6, 5, 4, 3 bliżej niż
  500 cm → `AssessTarget(15 DriveAway)`.
- **`ZS_Goblin`** (0x100920d0): punkt 89 → losowo (`GetRandomNumber(2)`) `ZS_Goblin_FryMeat` (0x100924c0:
  `AniStateAction` 79 SitGround, lewa `It_Meat`, prawa `It_Stick`, akcja 73, 30–60 s), 90 → `ZS_Goblin_SitGround`
  (0x10092a90: akcja 122, 30–60 s), 91 → `ZS_Goblin_Smalltalk` (0x10092f00: po 60 s `ContinueRoutine`); bez
  punktu `ZS_Goblin_Banana`. Gobliny (gatunek 6) idą jednak gałęzią zwierząt `SelectRoutineTask`, a w danych nikt
  nie ma `ZS_Goblin` jako `CurrentTask`.
- Puste w DLL: `WantToEat`, `WantToFlee` (0x100bd420, 0), `AssessPrey` (0x10056a80, 1).

`gEAction` (napisy `Game.dll`): 79 SitGround, 84 SleepGround, 117 EatGround, 118 DrinkWater, 121 Warn, 122 Ambient.

Port (`World::creatureAttitude`, `World::creatureStep`, `g3::rules` – funkcje gatunków):
- postawa wobec bohatera z `speciesAttitude` zamiast dawnej listy słów z nazw („bird”, „sheep”, „deer” …):
  wrogi (4) walczy jak dotąd (silnik walki portu), pozostałe czekają na percepcję;
- percepcja: `Viewer::zonesUpdate` woła `AssessActivePerception` z DLL także dla stworzeń (nie otoczenia, nie przy
  jedzeniu); `ZS_Threaten` stworzenia idzie przez `npcZoneReact`/`zoneStep` (Fix 645) z ruchem `warn`, `ZS_EatBody`
  przez `World::npcEatBody`, `ZS_Flee` jak u ludzi;
- dzień: `ZS_Ambient` z punktem startu, spacer świń i krów, akcje 117/122 z czasami z DLL, sen według
  `GetRoutineTime`, wstawanie po 60 s;
- ruchy: chód wszystkich rodzajów i `<rodzaj>_stand_none_none_p0_{eatground,drinkwater,warn}_…`,
  `<rodzaj>_sleepground_…` (log `creature motions of …`);
- trasy bohatera (`longPath`, `roadRoute`) omijają stworzenia o postawie 3 i 4 zamiast listy słów.
- punkty rutyn (Fix 949, `World::readCreaturePlaces`, `creatureStep`): GUID-y `WorkingPoints` / `RelaxingPoints` /
  `SleepingPoints` wszystkich stworzeń szukane raz w plikach świata (`_shyb.node`, `.lrentdat`) za ekranem ładowania.
  Z co najmniej dwoma punktami: cel według `GetRoutineTime` (0 sen, 2 odpoczynek, inaczej praca), stan według
  `UseType` celu – 75 `ZS_AnimalSleep` (dojście, 84 SleepGround, `OnAnimalSleep`: 1000 cm, skradanie 500 cm,
  `Perk_Sneak_2` przy skradaniu albo łuku – nic, postawa ≠ 1, 2 → `AssessTarget` 7; po 60 s `ContinueRoutine` = leży
  dalej), 103/109 `ZS_Monster` (dojście, `ZS_Monster_Roam`: `GetAmbientAction` przez 30 + `GetRandomNumber(31)` s, bez
  drogi → `ZS_Ambient`), inne → `ZS_Ambient`. Dojście jak u ludzi (`findPath`, obchodzenie po 1,5 s utknięcia, po
  ośmiu próbach brak drogi), bez teleportu. Log: `creature places: …`, `creature …: ZS_Monster (SelectRoutineTask …)`,
  `… ZS_AnimalSleep_SleepGround …`, `… ZS_Monster_Roam …`, `… OnAnimalSleep …`, `… no way to …`.
Log: `creature <rodzaj> (gESpecies N, …): GetSpeciesAttitude to the hero …`, `creature … ZS_Ambient …`,
`… ZS_Ambient_Loop _AI_Action 117 EatGround for N s …`, `… ZS_Ambient_Sleep …`, `creature: … ZS_EatBody …`,
`perception: <stworzenie> AssessActivePerception = … [ZS_Threaten …]`.

  - (sen i ogłuszenie, PowerCast przez przytrzymanie: od Fix 744–753 jak niżej);

### Stany czarów i PS_Magic (Fix 744–753)

**Stany bohatera `PS_Magic_*` (`PS_Magic.cpp`):**

| Stan | Adres | Co robi (odczytane) | W porcie |
|---|---|---|---|
| `PS_Magic_QuickCast` / `_Cast` / `_PowerCast` / `_Summon` | 0x1007ad30 / 0x1007b0a0 / 0x1007b410 / 0x1007bee0 | stos 1 (ręka) → czar przedmiotu → `CanCast` (0x100798d0); nie → `PS_Magic_Loop`; poza widokiem z pierwszej osoby `SetAlignmentTarget` na cel (Summon: bez celu), `SetMovementConstraints` (0x101074cc), `StopMovement`, `_AI_Cast` z `AnimActionCast` / `AnimActionPowerCast`, potem `PS_Magic_Reload`; Summon: po `Spl_SoulTravel` / `Spl_DuskToDawn` osobne ścieżki | `World::heroCastStart` / `heroCastFire` |
| `CanCast` | 0x100798d0 | gracz (nie w trybie boga): mana < `MinManaCost` → efekt `eff_magic_fizzle_01` i koniec; `SpellTarget` 1 bez celu i `CastType` ≠ 1 → `StartSayDoesntWork` + fizzle; `Spl_DestroyEvil` tylko na celu z `IsEvil`; `Spl_AnimalForm` (gatunki 8–0x14, 0x16, 0x17, 0x1a, 0x27 odpadają) i `Spl_DuskToDawn` (godzina między 0x101073fc a 0x101073f8) mają własne warunki | mana, brak celu, `DestroyEvil`; `AnimalForm` i `DuskToDawn` – Fix 724–743 |
| `PS_Magic_PowerCast` | 0x1007b410 | jak Cast z akcją 45 i `AnimActionPowerCast`; `OnMagicHandleInput` (0x1007d360): puszczenie przed 0,7 s (0x101076d8) zamienia ją w `PS_Magic_Cast` | palec na slocie paska = klawisz; log `PowerCast … held` / `let go` |
| faza 4 Power | 0x10039760 | `ManaUsed` = `MaxManaCost`, dopłata `Max − Min`, efekty *Power* | `heroCastFire` przy akcji 45 |
| `PS_Magic_FlameSword` | 0x1007b780 | akcja 0x48 (72), `AniState` 2, `_AI_StartCastPhase(2)`, ruch, `AssureItems(It_1H_MagicFlameSword_01)`, `HoldStacks` (miecz w ręce), `SetSpell(None)`, `ManaUsed` 0; fazy 5 nie ma, więc nie wywołuje `FuncOnCast` ani nie zużywa stosu | `heroWield` (viewer: `giveItem` + `equipWeapon`) |
| `PS_Magic_Summon_Abort` | 0x1007c2f0 | `_AI_StartCastPhase(3)` (mana wraca), ruch akcji 0x30 odtworzony (`StartPlayAni`), `PS_Magic_Reload` | brak: port nie ma puszczania klawisza przywołania w trakcie ruchu |
| `PS_Magic_StaffParade` (+ `_Loop`) | 0x1007c630 / 0x1007c8c0 | `_AI_Parade`; pętla czyta pierwszą akcję kolejki: 0x2c → `PS_Magic_Cast`, 0x2d → `PowerCast`, 0x30 → `Summon`, 0x39 → `Jump`, 0x48 → `FlameSword`, inaczej (gdy nic nie wciśnięte) `PS_Magic_Loop` | brak: port nie ma stanu z runą w ręce ani parady kosturem |
| `PS_Magic_Reload` | 0x1007ca40 | `_AI_StartCastPhase(0)`; `IsAutoReload` fałsz → `PS_Normal` (runa schowana); `HoldStacks`, faza 1 (efekty *Hold*), czeka `GetReloadDelay` (`ReloadDelaySeconds`), `PS_Magic_Loop` | `heroCastReloadLeft`: kolejny czar dopiero po `ReloadDelaySeconds` (we wszystkich szablonach 0,2 s i `AutoReload` prawda) |
| `PS_Magic_Jump` | 0x1007cf80 | `_AI_Jump` w trybie magii | brak (skok bohatera z runą w ręce) |
| `PS_Magic_Sneak` | 0x1007d190 | `AniState` 4 (humanoid i `FUN_10003240` = 1) albo 3, `SetMovementMode(3)`, `PS_Magic_Loop` | brak |
| `_AI_Cast` / `_Begin` / `_Execute` | 0x10038710 / 0x10038ae0 / 0x10039180 | fazy 0 → 2 → ruch fazy → 4 → 5; czar zmieniony w trakcie → faza 0 | odpowiednik w `magicUpdate` |

**Stany encji czarów (`ZS_Summoned.cpp`).** Czas `TaskPosition` jest w sekundach; porównanie `TaskPosition < TaskTime` kończy stan
(`ZS_Decay`). `GetPlayerSpellDurationBonus` (0x100580c0) dostaje tu encję czaru i `None`, więc zawsze daje 0 (Fix 1147).

| Stan | Adres (`_Loop`) | Działanie | Czas |
|---|---|---|---|
| `ZS_Mist` | 0x1005ca10 (0x1005cc50) | najpierw inne encje `ZS_Mist` / `ZS_Mist_NoAggro` → `ZS_Decay`; pętla: `MagicMistTick` (0x1005c820) co 1000 ms | 0x14 = 20 s (premia perka 0: Fix 1147) |
| `MagicMistTick` | 0x1005c820 | każda postać (`GetNPCs`): kwadrat odległości od mgły > `DAT_10107680` (double) i ma status 0x40 → status zdjęty; w środku i bez statusu → status 0x40 włączony po `AssessMist` | |
| `AssessMist` | 0x1005d040 | `CanReceivePerceptionFrom` (0x10031c80) prawda i `AIMode` ≠ 4, ≠ 7; `AIMode` 3 → tylko `FullStop`; `GetAttitude` = 1 (Friendly) wobec rzucającego → `FullStop`, `SetCurrentTarget` = rzucający, `ZS_Misted`; inaczej `FullStop` i `AssessTarget(…, 9)` (ReactToDamage) | |
| `ZS_Misted` / `_Loop` | 0x1005d1e0 / 0x1005d410 | `AIMode` 1, `_AI_StandUp`, `IsOnDestination` fałsz, `SetAlignmentTarget` = rzucający; pętla: status 0x40 zdjęty → `ContinueRoutine` | |
| `FAI_Misted` | 0x10050a20 | wybór ruchu postaci ze statusem: magiczna broń (typ 3) w zasięgu 700 (0x101074c4) → akcja 44 Cast; dystansowa (2) → 41 Shoot; walka wręcz tylko w zasięgu ciosu (`FUN_1004e940`), inaczej 50 Wait | |
| `ZS_Mist_End` | 0x1005cf40 | status 0x40 zdjęty u wszystkich postaci, `ZS_Decay` | |
| `ZS_Mist_NoAggro` (+ `MagicMistTickNoAggro` 0x1005d4d0, `AssessMistNoAggro` 0x1005dbf0) | 0x1005d6c0 (0x1005d900) | to samo bez gałęzi `AssessTarget` (zostaje tylko `ZS_Misted` dla przyjaznych) | jak Mist |
| `ZS_Light` | 0x1005c020 (0x1005c190) | pętla co klatkę: czas minął → `ZS_Decay`; inaczej `MoveTo` punktu przy pozie właściciela (sinus i cosinus `TaskTime`, pod sufitem – 0x10107548), przesunięcie o 2 × czas klatki drogi do niego | (8 + los(4)) × 10 s (premia perka 0: Fix 1147) |
| `ZS_Timebubble` | 0x1005c4e0 (0x1005c690) | skrypt tylko odlicza (co 1000 ms) i kończy `ZS_Decay`; bańką jest właściwość `gCTimeZone_PS` szablonu `Smn_Timebubble` (`TimeScale` 0,2, `MinDistance` 400, `MaxDistance` 1400) | jak Light |
| `MagicTimeBubble` | 0x100566b0 | tylko odczyt nazw, zwraca 1 (nic nie robi) | |
| `ZS_WaitForMeteor` | 0x1005a000 | pusty (zwraca 1) | |
| `ZS_Hailstorm_FadeIn` | 0x1005a700 | pozycja gracza, szablon `Wth_Hailstorm` (`eCWeatherZone_PS`: nadpisuje światło, mgłę, niebo) z `Entity::Spawn`, `SetUser`, `ZS_Hailstorm_FadeIn_Loop` | |
| `ZS_Stunned_Loop` | 0x1005e300 | akcja 0x7a (Ambient) w pętli; `TaskTime` > 0x10107534 → `ZS_Stunned_End` | 8 s |
| `ZS_MagicSleep_Loop` | 0x10059720 | akcja 0x7a (Ambient) pozy SleepGround (`AniState` 0x54); co sekundę stanu: gracz po `TaskTime` > 5 s (0x101073f4) `ContinueRoutine`, NPC po > 0x10107688 (30 s) `WhatWasThat` + `ZS_FetchWeapon` | 30 s |
| `ZS_MagicHypnosis` / `_Loop` | 0x100599d0 / 0x10059da0 | jak sen (AIMode 7, kolizja 0xd, `_AI_AniStateAction` 0x54), czas 0x101074f0; nikt w `Script_Game.dll` nie ustawia tego stanu (`MagicHypnosis` 0x100543b0 daje `ZS_MagicSleep` każdemu w 2000 cm poza drużyną i postaciami w `AIMode` 2, 3, 6, 8, 9, 0xb) | |

**W porcie (Fix 744–753):**
- `World::heroCastStart` (`CanCast`, `GetCastAction`, faza 2), `heroCastFire` (faza 4 i 5, `FlameSword`), `magicUpdate` (przytrzymanie 0,7 s, `PS_Magic_Reload`);
  viewer: palec na slocie paska = klawisz rzucania (`castTouch`, `World::heroCastHold`).
- `World::spellEntityStep` / `mistTick` (`src/magic.cpp`): stany `ZS_Mist`, `ZS_Light`, `ZS_Timebubble` jako encje czaru (`AreaSpell::kind`).
  Mgła: status `Npc::misted` – postać stoi (planDay wstrzymany) albo, w walce, nie rusza do wroga (`fight.cpp`: brak podejścia, atakuje w zasięgu);
  nieprzyjazny wobec bohatera bez walki dostaje `npcAttackHero` i `attackStarted(9)`. Bańka: `Npc::timeScale` (czas postaci w `updateNpcs`)
  i `CombatSystem::setTimeScale` (myślenie, ciosy i kroki walki).
- `World::spellTaskOnNpc` (`fight.cpp`): sen = leżenie w pozie `sleepground` (`Npc::spellClip`, pętla ruchu Ambient) przez 30 s, ogłuszenie = bezczynność z animacją
  Ambient przez 8 s (`CombatSystem::idleFor`); czasy z `DAT_` w DLL, gdy da się je odczytać.
- Log: `magic: CanCast 0x100798d0 says no …`, `magic: PowerCast … held`, `magic: phase 4 Power …`, `magic: PS_Magic_Reload …`,
  `magic: PS_Magic_FlameSword …`, `magic: … (ZS_Mist_Loop …)`, `magic: MagicMistTick: … in the mist`, `fight: … is misted (FAI_Misted …)`,
  `magic: ZS_Timebubble: N people in the time zone`, `magic: … lies asleep … motion N`, `magic: … is out of ZS_MagicSleep_Loop`.

**Dalsze części (Fix 751–757):**
- `Wth_Hailstorm` (szablon `eCWeatherZone_PS`: koło 200..400 cm, środowisko Myrtana, `LightIntensity` i `AmbientIntensity` tryb 2 x0,4, nadpisane Fog / Sky / Haze / Cloud, `CloudThickness` 3):
  `ZS_Hailstorm_FadeIn` (0x1005a700) tworzy go w pozycji gracza, `FadeIn_Loop` (0x1005a860) przesuwa go za graczem. Port: `World::dynZones`
  (`loadWeatherZoneTemplate` w `items.cpp`), `WeatherZone::fade` (0..1: 3 s wejścia, 3 s wyjścia) mnoży współczynnik mieszania w `viewer.cpp`.
- `PS_Magic` (0x10079e20): AIMode 6, kamera 2, ostrość wyczyszczona, `LastWeaponConfig` 2, `_AI_StandUp`, AIMode 3, `PS_Magic_Reload` → `PS_Magic_Loop`
  (0x1007a590). `PS_Magic_Jump` (0x1007cf80: `_AI_Jump`, z powrotem do pętli), `PS_Magic_Sneak` (0x1007d190: AniState 3, a dla humanoida 4, `SetMovementMode(3)`).
  Port: `World::heroMagicEnter` przy pierwszym rzucie, `heroMagicEvent("jump" / "sneak")` z viewera, `heroMagicLeave` przy dobyciu broni.
  Same stany i log – port nie rysuje runy w dłoni.
- `PS_Magic_Summon_Abort` (0x1007c2f0): `_AI_StartCastPhase(3)` (0x10039760, case 3: oddaje `ManaUsed`, zdejmuje czar i cel, zatrzymuje efekty Hold / Load),
  potem `PS_Magic_Reload`. Port: `World::heroCastAbort`.
- `CanCast` (0x100798d0): `Spl_AnimalForm` – gatunek celu (`PSNpc::PropertySpecies`) 8..0x14, 0x16, 0x17, 0x1a, 0x27 przechodzi, inny: `StartSayDoesntWork` bez efektu
  fizzle; `Spl_DuskToDawn` – nie, gdy `Entity::GetWorldTime` leży ściśle między `DAT_101073fc` a `DAT_101073f8` (dzień). Same warunki; czary: Fix 724–743 (`src/transform.cpp`).
- `ZS_Stunned` (0x1005dd70): humanoid `_AI_Stumble` (0x1004aaf0, akcja 0x1a, AniState 2, ruch StumbleL/R), inny: akcja 0x1d; `ZS_Stunned_End` (0x1005e4d0):
  `_AI_StandUp`, potem `ZS_Attack` na obecnego napastnika, gdy żyje, inaczej wraca rutyna. Sen: `WhatWasThat` i `ZS_FetchWeapon` (0x1001fe70).
  Port: `CombatSystem::stumble`, `npcAttackHero` po ogłuszeniu, linia logu po śnie.
- Bańka czasu a bohater: `Smn_Timebubble` ma `IsEnabled` 1, `RecognizesPlayers` 1, `RecognizesNPCs` 1 (czytane przez `templateBool`), więc czas bohatera
  też płynie wolniej (`World::heroTimeScale`, `tickWalk(dt*...)`).
- Promień mgły: `MagicMistTick` w wersji Community Patch czyta kwadrat 1000,0 (adres CP 0x10208bcc) – 1000 cm potwierdzone.
- Nie ruszane tutaj (osobna praca): `CanParadeMagic`, `HasStaffMagicParade`, `PS_Magic_StaffParade`.
- Log: `magic: PS_Magic 0x10079e20`, `PS_Magic_Jump`, `PS_Magic_Sneak`, `PS_Magic_Summon_Abort`, `magic: spell book - …`, `magic: Spl_DuskToDawn …`,
  `magic: CanCast … Spl_AnimalForm`, `magic: … ZS_Stunned_End`, `magic: … WhatWasThat + ZS_FetchWeapon`, `Smn_Timebubble time zone: IsEnabled …`.

**Fix 758–762:**
- Runa w dłoni: pierwszy rzut w `PS_Magic` gra `hero_stand_none_cast_p0_holdright_begin` (dobycie runy do prawej ręki, siatka z szablonu przedmiotu `It_*`
  w slocie `Slot_RightHand_Weapon`, jak strzała), potem ruchy czaru (`cast`, `powercast`, `quickcast`, `summon`, `heal`, `manipulate`, `transform`, `flamesword`
  tego samego zestawu `hero_stand_none_cast`); klawisz broni chowa runę ruchem `holdright_end`. Nazwy ruchów z listy plików gry.
- `Entity::GetWorldTime` (Game.dll 0x1016faa0): zegar encji `World_MCP`: godziny + minuty x 0,01 + 0,0001 (zegar „gg.mm”: 13:30 to 13,30). Progi `Spl_DuskToDawn`
  w oryginalnej `Script_Game.dll`: float 6,0 (0x101073fc) i 20,0 (0x101073f8): nie rzuci się od 6:00 do 20:00.
- Stałe 0x10107548 / 0x10107540 = double 20,0 / 5,0 (współdzielone literały, używane też gdzie indziej, np. 20 cm głębokości wody).

**ZGADYWANE (Fix 744–762):**
- światło `ZS_Light_Loop`: odczytane z oryginalnej DLL: przesunięcie (A sin t, B sin 2t, A sin t), A = 20,0 (0x10107548), B = 5,0 (0x10107540), `FUN_100c9880` to `sin` (w kodzie jest `fsin`), cel dogania z prędkością 2 x czas klatki, wysokość trzymana 20 pod sufitem (`GetCeilingY`, w porcie nie ma). Zgadywane: która składowa jest wysokością (przyjęta środkowa) i wysokość bazowa nad bohaterem (220 cm; DLL skaluje (0,1,0) wartością nieodczytaną);
- skala bańki rośnie liniowo od `MinDistance` do `MaxDistance` (`MaxDistType` nieodczytane);
- `CanReceivePerceptionFrom` w `MagicMistTick` = żywa postać bez snu i ogłuszenia; `AIMode` 3 / 4 / 7 z nazw stanów (4 = walka);
- czas hipnozy 0x101074f0 i czasy snu / ogłuszenia z .rdata, gdy DLL jej nie podaje: 30 s i 8 s z dokumentacji;
- pozycja przywołania mgły i światła: jak inne przywołania (`FindSpawnPose` zgadywany);
- `PS_Magic_Summon_Abort`: nic go nie wywołuje – w `Script_Game.dll` jest tylko wpis w tablicy stanów (0x100dcd90), nazwy nie ma w żadnym przejściu ani w `Game.dll` / `Engine.dll`; `PS_Magic_Summon` kończy się na `PS_Magic_Loop`, `PS_GhostSummoner`, `PS_DuskToDawn` albo `PS_Magic_Reload`. Port przerywa ładowanie czaru, gdy bohater oberwie, upadnie lub zginie (nasz dodatek);
- `PS_Magic`: stan trwa od pierwszego rzutu do klawisza broni (chowa runę) albo dobycia broni; to, co kończy go w oryginale, nie odczytane; ułożenie runy w dłoni to pozycja slotu `Slot_RightHand_Weapon` bez własnego przesunięcia; rzucanie z księgi zaklęć (drugie dotknięcie wybranego) to nasz dodatek;
- `_AI_Stumble` w ogłuszeniu gra tylko u humanoidów z ruchami StumbleL/R (reszta bez ruchu).
### Pętle czarów obszarowych, skrypty czarów, mnożniki (Fix 1145–1149)

**Pętle (`ZS_Summoned.cpp`).** Wejścia stanów ustawiają czas i przechodzą do pętli: `ZS_Meteor` (0x1005b750) i `ZS_Lightning`
(0x1005ba70) czekają 500 ms, `ZS_Heatwave` / `ZS_Frostwave` / `ZS_IceBomb` od razu; pętle fal `ZS_HeatWave_Loop` 0x1005b2f0,
`ZS_FrostWave_Loop` 0x1005b580, `ZS_Meteor_Loop` 0x1005b8a0, `ZS_Lightning_Loop` 0x1005bbc0, `ZS_IceBomb_Loop` 0x1005be50:
pierścień wewnętrzny z `PropertyStatePosition` (liczba całkowita) do tabeli, `MagicAreaDamageTick`, wynik 0 → `ZS_Decay`,
inaczej pierścień z powrotem do `StatePosition` (zaokrąglony) i `sAIWaitInstr` 1 ms (HeatWave) albo 0 ms – raz na klatkę.
`ZS_Firerain_Loop` 0x1005b0a0: `TaskTime` > `TaskPosition` → `Decay`, inaczej tick i 400 ms. `ZS_Hailstorm_Loop` 0x1005aad0:
`StateTime` > `TaskPosition` → `StopEffect`, `TaskPosition` 3, `ZS_Hailstorm_FadeOut_Loop`; inaczej tick wokół encji czaru,
`MoveTo` strefy pogody (`User`) do pozy gracza, 400 ms. `ZS_WaitForMeteor` (0x1005a000) jest pusty.

**`MagicAreaDamageTick` (0x1005a0a0):** kandydaci z `GetEntitiesByDistance` encji czaru: odpada sama encja, właściciel
(`GetOwner`), encja bez zestawu postaci (+0x30), martwy (`IsDead`), kandydat, którego przywódca drużyny to właściciel, i
kandydat będący przywódcą właściciela; dalej promień (fala: z tabeli, deszcz: 0x100fcf48) i pierścień fali. Fala: najbliższy,
`round(środek + d / promień × (brzeg − środek))`, pierścień = d + 5,0 (0x10107540). Deszcz: szansa + min(5 × liczba, 70)
wobec `GetRandomNumber(100)`, losowy kandydat, `GetRandomNumber(los) + baza`. `DoDamage(cel, encja czaru, obrażenia, typ)`.

**`GetPlayerSpellDurationBonus` (0x100580c0):** premia (perk bóstwa) tylko, gdy pierwsza encja to gracz, a druga ma
`PSMagic`; wszystkie sześć wywołań (`ZS_Firerain`, `ZS_Hailstorm_FadeIn_Loop`, `ZS_Mist`, `ZS_Light`, `ZS_Timebubble`, …)
podaje encję czaru i `None` – zawsze 0 (przy obu możliwych kolejnościach argumentów).

**Skrypty czarów z listy:** pusta funkcja 0x10056a80 (zwraca 1) to `MagicHeatWave`, `MagicFrostWave`, `MagicShockWave`,
`MagicBlessWeapon`, `MagicDestroyEvil`, `MagicMeteor`, `MagicIceBomb`, `MagicSummonFlameSword` (oraz `MagicSummonLightning`,
`MagicSummonMist`, `MagicDuskToDawn`) – działanie tych czarów daje `MagicSummon` / `MagicProjectile`, `PS_Magic_FlameSword`,
`CanCast` (`Spl_DestroyEvil`) i przedmiot błogosławieństwa (viewer). `MagicTimeBubble` (0x100566b0) tylko czyta nazwy.
W interpreterze biegną: `MagicCharm` (0x10056770: postawy wobec gracza, powód ataku, `StartSayDoesntWork`), `MagicCureDisease`
(0x10053a90: `IsDiseased` / `EnableDiseased`), `MagicDisease` (0x10057160: `CanBeDiseased` 0x1002d370, `EnableStatusEffects(8)`,
percepcja 9), `MagicFear` (0x10056010: `FullStop`, `SetTask`), `MagicPoison` (0x10057000: 0x1002d180, `EnableStatusEffects(4)`),
`MagicRefresh` (0x100572d0: mana 0x10035d40 / 0x10036140) – ich importy są w `gamedll.cpp`. Na bohaterze port ma tylko
podpalenie i zamrożenie (trucizna i choroba bohatera – `DoIT.md`).

**Mana NPC:** `GetMana` (0x10035d40) bez `PSPlayerMemory` zwraca 1000, `FUN_10036140` dodaje manę tylko z `PSPlayerMemory` –
NPC ma 1000 i nic nie traci (odczytane, nie nasze).

**SI magów:** `ZS_HealSelf` (0x100a6820) → po `_AI_HoldItems It_Spell_Healing` i `FUN_10003240` = 3 (konfiguracja 6) →
`ZS_HealSelf_Cast` (0x100a6cb0): cel = ona sama, `GetCastAction`, przy 0x2d tylko 20 % PowerCast, `_AI_Cast`, `ContinueRoutine`.
`PS_GhostSummoner_Loop` (0x10067fa0) pusta.

**`AssessHit` (0x1002b580) – mnożniki (Fix 1148):** `DoLogicalDamage` (0x100b4f50) przed nim: `FUN_10007250` = 0 → koniec bez
obrażeń. W `AssessHit` cios = `ftol(DamageAmount × HitMultiplier)`, × 2 przy `FUN_10007250` = 2, × 2 głowa; atakujący nie-gracz
(albo przemieniony) z `PSNpc`: cios = siła (`FUN_10033540`; w alternatywnym balansie od poziomu 2 osobne wzory), stwór na
człowieka / 10 (przywołaniec / 2), pocisk czaru (0x1002af20) × 2; gracz: pocisk czaru min(cios, 100) × 2, premia many/INT,
`GetQualityBonus`, `GetPlayerSkillDamageBonus`; potem dla wszystkich pocisk czaru ze ścieżką 3 × 2, ochrona.
`FUN_10007250` (typ obrażeń / gatunek): Impact na 1 i 3 → 2; Missile na 1 i 49 → 0 (1, gdy nazwa ma Fire/Explosive), na 3 i
48 → 0; Fire na 49 → 2, na 22 / 48 / 52 → dalej jak Ice (w DLL brak `return`); Ice: zamrożony → 0, 48 → 2, 49 → 0; Lightning
na 3 → 2; None → 0; reszta 1. `IsDeadlyDamage` (0x1002db80): `CanBeKilled` (0x1002da00) fałsz → nie; boss, Xardas, damager
z czarem (0x1002aeb0) → tak; pocisk Impact na humanoida → nie; inaczej postawy – jak w porcie.

**Telekineza (Fix 1149):** `MagicTelekinesis` (0x10056170): cel z `PSMover` (+0x9c) → `PSMover::Toggle` i koniec;
przedmiot nie w ekwipunku → `HoverTo`. `gCMover_PS::Toggle` (Game 0x101a7130): stan 0/1 → wirtualna 0x170, 2/3 → 0x16c
(zamknij / otwórz), bez zamka. Port: drzwi w ognisku (`World::castMoverToggle` → `doorToggle` bez efektu interakcji).

## Magia: skrypty efektów czarów (Fix 704–708)

Skrypty z `MagicAdanos.cpp`, `MagicBeliar.cpp`, `MagicInnos.cpp` i `MagicMisc.cpp` (`Script_Game.dll`) biegną w
interpreterze (`World::spellScript`: `self` = bohater, `other` = cel: osoba, bohater, zamek `ScriptDll::kLock` albo
nic). Port nie przepisuje ich logiki, tylko odpowiada na to, o co pytają silnik: `src/gamedll.cpp` (bindowania)
i `Viewer` (host). Liczby (promienie, progi) interpreter czyta sam z `.rdata`; port zapisuje je w logu
(`scriptdll: constants of the spell scripts`), żeby można je było wpisać tutaj po pierwszym teście.

### Silnik dla skryptów czarów (Fix 704)

- `IsValid` zestawów `PSPlayerMemory`, `PSDamageReceiver`, `PSNavigation`, `PSItem`, `PSMover`, `PSMagic`, `PSLock`,
  `PSDamage`, `PSEnclave`: prawda, gdy opakowanie w `Entity` trzyma uchwyt (osoba, bohater, miasto, zamek – nie przedmiot).
- `PSPlayerMemory::GetIntelligence` (INT bohatera), `PSNpc::PropertyLevelMax`, `PSNpc::PropertyClass`
  (`gEClass`, 1 = mag; z szablonu postaci), `PSDamageReceiver::PropertyHitPoints` (odczyt i zapis), `AddManaPoints`.
- `Entity::GetEntitiesByDistance` (osoby w pobliżu, bohater i stojące czary obszarowe, od najbliższego),
  `GetSquareDistanceTo`, `CanGoto` (**ZGADYWANE**: prawda, gdy oba miejsca znane – drogi silnika nie odczytano),
  `Entity::Decay` (czar obszarowy kończy się: `World::decayAreaSpell`).
- `PSInteraction::GetSpell` bohatera podczas rzutu daje encję czaru (`kSpell`: zestawy Interaction i Magic),
  `PSMagic::PropertyEffectTargetCast` – efekt celu z szablonu czaru; `EffectSystem::StartEffect` (po nazwie albo
  z pozą) uruchamia go na osobie.
- Zapisy właściwości, których port nie trzyma (`PSNpc` Class, Level, Type, PoliticalAlignment, DefeatedByPlayer,
  LastFightComment; `PSDialog` PartyEnabled; XP i inne): zapisywane tylko w `did` wywołania.
- Pobieracze nazw klas (`FUN_10001280` i około stu trzydziestu takich samych, jeden na klasę, każdy woła
  `bCClassNameBase::UnMangle`) są zastępowane tak samo, na każdej wersji DLL (`type_info::name` z biblioteki
  C potrzebuje pamięci wątku Windows). Log: `scriptdll: N more getters of class names replaced`.

### Funkcje (adres w `Script_Game.dll` z `src/gamescript_index.inc`)

| Funkcja | Adres | Co robi (z dekompilacji) |
|---|---|---|
| `MagicDispel` | 0x10053460 | parametr 4 / 5 / 6: encje w promieniu (kwadrat `DAT_10107694`) z `PSDamage` o `DamageType` 5 / 4 / 6 kończą się (`Decay`); zamrożona osoba (4) i płonąca (5) tracą stan |
| `MagicCure` | 0x10053870 | życie do maksimum (`FUN_10035560` / `FUN_10035660` / `FUN_10035b50`) |
| `MagicCureDisease` | 0x10053a90 | `IsDiseased` → `EnableDiseased(false)` |
| `MagicCallAnimals` | 0x10054160 | liczba zwierząt z INT: ≤ 200 → 1, 201–300 → 2, ≥ 301 → 3; z osób od najbliższej: nie cel, nie rzucający, `AttackReason` ≠ 0x10, widziana (`FUN_10031c80`), w promieniu (`DAT_10107764`), `IsAnimal` i `CanAttack`, `CanGoto(cel)` → `FUN_10031470(…, 0x10)` – atakuje cel |
| `MagicHypnosis` | 0x100543b0 | osoby od najbliższej (`GetNPCs`), `AIMode` poza 2, 3, 6, 8, 9, 11, w 2000 cm (`DAT_10107480`) i poza drużyną rzucającego, `FUN_1000e060`: efekt celu, `FullStop`, `ZS_MagicSleep` |
| `CanControl` | 0x100549a0 | tylko bohater; `AIMode` 0, 1 lub 7; `FUN_10010bd0` prawda albo klasa = mag → `Impossible`; `FUN_10010e20` prawda i INT bohatera < 200 → `TooHard`; gatunek 5 (ork) też wymaga INT ≥ 200; dozwolone gatunki 0, 5, 6, inne `Impossible` (odzywa się bohater) |
| `MagicWordOfControl` | 0x10054c00 | `CanControl`; `FUN_100518f0` (okrzyk `CmdFollow_02`); odprawia poprzednich (0x10054770); komunikat `GO_ControlJoin` (8); `PSParty::Add`, `Waiting` fałsz, `PartyMemberType` 4 (Controlled), `FullStop`, `ZS_FollowPlayer` |
| `MagicTameAnimal` | 0x10054e70 | jak wyżej, z `FUN_1005e800` (`CanTameAnimal`) zamiast `CanControl`; reszta drużyny zostaje pod pierwszym jej członkiem |
| odprawa | 0x10054770 | członek typu 4: komunikat `GO_ControlDismiss` (13), `SetPartyLeader(None)`, `ContinueRoutine` w zasięgu; typ 5: `FullStop`, `ZS_RagDollDead`, poza zasięgiem `AIMode` 9 |
| `MagicBloodlust` | 0x10055cb0 | cel nie może być magiem ani wskazanym przez `FUN_10010bd0`; z osób wokół celu pierwsza z `PSNavigation`, w promieniu (`DAT_10107680`), niewskazana przez `FUN_10010140`: cel `FullStop` i `ZS_Attack` przeciw niej (`AttackReason` 0x11) |
| `MagicFear` | 0x10056010 | `FUN_10055eb0`: nie `IsBig`, nie `IsEvil`, nie `IsBoss`, klasa ≠ mag → `FullStop`, `ZS_Flee`; inaczej `AttackReason` 9 i atak na rzucającego |
| `MagicCharm` | 0x10056770 | cel w walce (`AIMode` 3), niewskazany przez `FUN_10010bd0`: `AttitudeToPlayer2`, `LastPlayerAR`, `AttackReason`, `LastFightAgainstPlayer`, `LastPlayerCrime`, `LastFightTimestamp` = 0, `LastFightComment` fałsz, okrzyk `WhatWasThat`; inaczej atak (9) |
| `MagicSummonArmyOfCuteness` | 0x10056950 | odprawa, potem króliki (`Rabbit`): INT < 250 → 6, 250–299 → 7, ≥ 300 → 8, bez efektu (natywnie w `magicSummonFunc`) |
| `MagicHealOther` | 0x10056b20 | cel z `PSNavigation`: zdejmuje truciznę, chorobę, ogień, lód (`EnableStatusEffects` 4, 8, 1, 2) i leczy do maksimum; inaczej 0 |
| `MagicOpenLocks` | 0x10056c40 | zamek zamknięty (`Status` 0): trudność < 1 – klucz w szablonie (`GetKey`) blokuje; trudność < 5 bez klucza → `Status` 1, inaczej `Impossible`; brak zamka: `DoesntWork_02` |
| `MagicPoison` / `MagicDisease` | 0x10057000 / 0x10057160 | `FUN_1002d180` / `FUN_1002d370` (odporność: perk `Perk_ImmuneToPoison` / `Perk_ImmuneToDisease` bohatera) – bez niej `EnableStatusEffects` 4 / 8 (choroba odbiera też wytrzymałość: `FUN_10036680`); w obu cel atakuje rzucającego (`AttackReason` 9) |
| `MagicRefresh` | 0x100572d0 | mana do maksimum (`FUN_10035d40`, `FUN_10035e10`, `FUN_10036140`) |
| `IsAnimal` | 0x10057bd0 | gatunki 8–20, 22, 23, 29, 33, 34, 39 (`gESpecies`) |
| `CanAttack` | 0x10057ce0 | nie `FUN_10010140` i gatunek poza 29, 33, 34 |
| `IsBig` / `IsLarge` / `IsGame` | 0x10057de0 / 0x10057ec0 / 0x10057fc0 | gatunki 7, 21, 52 / 8, 12–16, 20 / 11, 14, 15, 29 |
| `MagicSpeedUp` | 0x10058a30 | tylko bohater: `PSInteraction::UsedByPlayer` prawda, `SecondsTransformRemain` = max(0, (`FUN_10036440` − 200) / 2) + `DAT_101074f0` (60); skutek: `FUN_100b0520` (zmiana wytrzymałości na tyknięcie) przy sprincie z `UsedByPlayer` daje −1 zamiast −10 |
| `MagicKeepStamina` | 0x10058b70 | tylko bohater: `GuardStatus` 0, `LastDistToGuardPoint` = ten sam czas; oba liczniki odlicza `OnTick` (0x100b0ef0 → 0x100b0dc0) o `DAT_101074d8` (= 1,0) na tyknięcie; przy `GuardStatus` 0 `AddStamina` (0x10036900) bohatera nic nie zmienia (jak przy cheacie boga); po upływie czasu `GuardStatus` 3 |
| `MagicTelekinesis` | 0x10056170 | cel z `PSMover` → `Toggle` (port nie ma ruchomych mechanizmów: **nieprzeniesione**); przedmiot nienałożony (`PSItem::IsEquipped` fałsz): w tej samej strefie co bohater `SendPerceptionTakeItem` (0x10032840: świadkowie kradzieży), grupa kolizji 6, kolizja włączona, `PSRigidBody::HoverTo` (Script.dll 0x100128e0) do punktu: pozycja bohatera + oś `at` jego pozy (wiersz 2 macierzy, `add eax,0x20` przed 0x1001d170) × `DAT_1010779c` (250) + 150 w górę (`DAT_10107560`, double) z prędkością `DAT_10107798` (220) |

Puste w DLL (0x10056a80, zwracają 1): `MagicHeatWave`, `MagicFrostWave`, `MagicShockWave`, `MagicSummonLightning`,
`MagicSummonMist`, `MagicBlessWeapon`, `MagicDestroyEvil`, `MagicMeteor`, `MagicIceBomb`, `MagicSummonFlameSword`.

### W porcie

- Kontrola i oswajanie (Fix 705): `PSParty::Add`, `PartyMemberType` 4 i 5 (`World::npcPartyType` / `setNpcPartyType`),
  `ZS_FollowPlayer` (`npcCalm` + `setFollow`), `ZS_RagDollDead` (`dismissSummon`). Log: `magic: … PartyMemberType 4`,
  `scriptdll: … ZS_FollowPlayer`.
- Żądza krwi (Fix 706): `ZS_Attack` przeciw osobie – `World::npcForceFoe`, w pętli walki (`fight.cpp`) cel wymuszony
  przez czar zastępuje wybór według drużyn, dopóki cel żyje. Strach: `ZS_Flee` (jak dotąd), urok: zerowanie pamięci walki.
- Leczenie, zamki (Fix 707): `World::setNpcHitPoints` (życie osoby), `setCastLock` / `lockInfo` / `setLockStatus` (skrzynia
  w ognisku: `Status` i `Difficulty` z pliku świata, klucz z `KeyTemplate`); odblokowana czarem skrzynia otwiera się bez
  wytrycha (`spellUnlocked`, niezapisywane w grze).
- Liczniki i ich skutek (Fix 708, 713): `OnTick` (0x100b0ef0) biegnie dla bohatera raz na sekundę czasu rzeczywistego
  (`gCNPCAdmin::TickNPCs` Game.dll 0x10142ab0: odstęp = float 1,0 z 0x102baf94 × double 1000 z 0x10308038 ms). Woła
  0x100b0dc0: przy `UsedByPlayer` `SecondsTransformRemain` maleje o `DAT_101074d8` (1,0), do 0, wtedy `UsedByPlayer` fałsz;
  przy `GuardStatus` 0 tak samo `LastDistToGuardPoint`, po 0 `GuardStatus` 3. Wytrzymałość na tyknięcie (0x100b0520, wołana
  z `OnTick` i stosowana przez `AddStamina` 0x10036900): sprint −10 (z `Perk_Sprinter` −5; z równoważeniem alternatywnym,
  bajt ustawień +0x1ea, −8 / −4), z `UsedByPlayer` −1; `GuardStatus` 0 – żadnej zmiany. Port: `Viewer::heroTickT` liczy
  sekundy, sprint kosztuje tę liczbę **na sekundę** (ciągłe przybliżenie tyknięcia; wcześniej 12 na sekundę – liczba
  wymyślona), a przy `MagicKeepStamina` wytrzymałość stoi (również w walce). Log: `stamina: sprinting costs …`.
- Telekinezja (Fix 711): cel to przedmiot w ognisku (`Focus` bez flag osoby, skrzyni, łóżka…; cel −4 w `heroCast`), skrypt
  w interpreterze dostaje `kItem` (z `PSItem`, `PSRigidBody`), `PSRigidBody::HoverTo` → `World::hoverCastItem`. Ruch jak
  `eCRigidBody_PS::ProcessMovement` (Engine.dll 0x10178c10, `SetMoverGoal` 0x101794a0): prędkość ku celowi, wielkość od 0,2 ×
  prędkość (0x10488780 = 0,2) do pełnej na 100 cm (0x10488468 = 100), powyżej 1000 cm (0x10488658) rośnie o
  (d − 1000) / 200 + 1 do d = 3000 (0x10488778, 0x10488770, 0x10426158 = 1); cel osiągnięty, gdy przebyta droga równa się
  odległości z początku (`GetMoverGoalReached` 0x10178f20). Log: `magic: MagicTelekinesis: … hovers to …`.
- Droga i zasięg (Fix 712): `Entity::CanGoto` (Script.dll 0x10019700 → `gCNavigationMap::CanGoto`) – port: własne
  `findPath` (droga kończy się w 150 cm od celu), log `magic: CanGoto (…)`; `GetEntitiesByDistance` / `IsInProcessingRange`:
  `UpdateEntityLists` (0x10014490) bierze interakcje w ROI silnika, czyli `Entity.ROI` z `ge3.ini` (4000) – port: osoby
  w tym zasięgu, bohater i czary obszarowe (rzeczy leżące pominięte, żaden skrypt czarów o nie nie pyta).
  `PartyMemberType`: typ zapisany przez skrypty fabuły (`partytype.<imię>` z `partyScript`: 1, 2, 3), 4 / 5 z czarów.
- Żądza krwi (Fix 710): `AssessTarget` (0x10031470, w interpreterze): `GetAttitude` ≠ 6 i `CanAttack` → `AttackReason` 0x11,
  `SetCurrentTarget`, `ZS_Attack`; inaczej `ZS_Flee` (port ucieka od tej osoby). Walka bierze cel czaru, a ścigany broni się
  niezależnie od drużyn; powód 0x11 idzie do `StartSayAttackReason`.
- Skrzynie otwarte czarem (Fix 709): zapis `spellunlock=<id>` w pliku zapisu, wczytywany przy `loadGame`.
- **Nadal zgadywane:** jednostka prędkości `HoverTo` (przyjęte cm/s), przybliżenie ciągłe kosztu sprintu zamiast tyknięć co
  sekundę, `PartyMemberType` 1 dla członka bez zapisu fabuły, miejsce królików (jak inne przywołania).
- **Nieprzeniesione:** cel telekinezy będący mechanizmem (`PSMover::Toggle`: port nie ma ruchomych mechanizmów),
  `MagicSoulTravel` i przemiany (inna paczka).

**Stałe skryptów czarów** (z oryginalnego `Script_Game.dll`, sekcja `.rdata`; typ tak, jak je czyta kod):

| adres | typ | wartość | użycie |
|---|---|---|---|
| 0x10107694 | float | 6250000 (25 m, kwadrat) | `MagicDispel`: zasięg |
| 0x10107764 | float | 625000000 (250 m, kwadrat) | `MagicCallAnimals`: zasięg |
| 0x10107680 | double | 1000000 (10 m, kwadrat) | `MagicBloodlust`: odległość kandydata na wroga |
| 0x10107480 | double | 2000 | `MagicHypnosis`: zasięg (i morderstwo: 20 m) |
| 0x1010779c | float | 250 | `MagicTelekinesis`: odległość przed bohaterem |
| 0x10107560 | double | 150 | `MagicTelekinesis`: wysokość nad pozycją |
| 0x10107798 | float | 220 | `MagicTelekinesis`: prędkość `HoverTo` |
| 0x101074f0 | double | 60 | `MagicSpeedUp` / `MagicKeepStamina`: stały dodatek do czasu (s) |
| 0x101074d8 | double | 1,0 | `OnTick`: ubytek liczników na tyknięcie |
| 0x10107558 / 0x10107554 / 0x10107550 | float | 0,2 / 0,55 / −1 | duch wędrówki duszy: alfa, skala czasu, czas przemiany (0x10107550: `fld dword` 0x100565e4, `movss` 0x1007a699 – port czyta tylko jako float, Fix 1214) |
## Przemiany, wędrówka duszy, Świt do zmierzchu (Fix 724–729)

Funkcje `Script_Game.dll` (adresy z dekompilacji zwykłego wydania) i `Script.dll` (`Entity::…`). Kod portu: `src/transform.cpp`
(`FindSpawnPose`, przemiany, dusza, Świt do zmierzchu, zapis), podpięcie w `src/magic.cpp` (`magicSummonFunc` woła
`magicTransformFunc`), rysowanie i AI w `src/world.cpp` (`Npc::puppet`).

### `Entity::FindSpawnPose` (`Script.dll` 0x1001a180)

Szuka wolnego miejsca dla nowego ciała (argumenty: macierz wyniku, encja odniesienia, `bool`, `ushort` miejsce):

- ostatni argument (miejsce, `> 8` → minus 8) to pierwszy z dziewięciu kandydatów: 0 = własna poza ciała, 1..8 = osiem miejsc
  dookoła; po dojściu do 8 kolejny pierścień zaczyna od 0;
- pierścień to odległość od odniesienia: rozmiar ciała (większy bok pudełka encji) nie mniej niż minimum (`DAT_10036b90`),
  powiększana po każdym pierścieniu o rozmiar × `DAT_10036b98`; sześć pierścieni, całość powtarzana do trzech razy
  (odległość wraca do `DAT_10034274`); nic wolnego → `false`;
- kandydat jest dobry, gdy scena fizyki ma dla ciała wolne miejsce (`HasEntityFreePlace`), dla postaci chodzącej da się na
  podłodze stanąć (`CanStandAtGoal`, `FindFloorWaterCeiling`), a przy encji odniesienia promień do miejsca nie trafia w przeszkodę;
  odniesienie `None` (`MagicSummon`) pomija promień;
- `MagicSummon` (0x100530e0) wołaną z odniesieniem `None` i miejscem 0, przywołania `0x10055210` z miejscem k = 1, 2, …
  kolejnych przywołańców (stąd osiem miejsc), `MagicTransform` / `TransformBack` z miejscem 0.

**Pętla i tabela (odczytane z kodu, oryginał i CP zgodne, Fix 736):** kandydat k to miejsce odniesienia przesunięte o d wzdłuż
osi A i B jego macierzy i o podniesienie L w górę: 0 – własna poza; 1 +A; 2 +B; 3 −A; 4 −B; 5 +A+B; 6 +A−B; 7 −A−B;
8 −A+B. d = większy bok pudełka ciała, nie mniej niż 150; po każdym pierścieniu d += rozmiar × 1,5; sześć pierścieni;
potem d wraca do 100, L rośnie o 100 (1, 101, 201 cm) i znów sześć pierścieni, razem trzy przebiegi; potem `false`.
Stałe z oryginalnego `Script.dll` (`.rdata`): 0x10036b90 = 150,0 (float), 0x10036b98 = 1,5 (double), 0x10034274 = 100,0,
0x10036ba0 = 10,0 (dopełnienie pudełka pozycji), 0x10036b8c = 0,95 (argument `HasEntityFreePlace`), 0x10036b88 = −100000
(długość promienia w dół). Podniesienie 1,0 i krok 100 – z wydania CP (w tabeli oryginału nieodnalezione).
Test kandydata: promień od odniesienia do kandydata nie trafia w nic (`TraceRayFirstHit`, flaga 1), potem dla ciała bez
ruchu postaci `HasEntityFreePlace`, dla postaci `CanStandAtGoal` + `FindFloorWaterCeiling`, na koniec promień w dół ustala wysokość.

**W porcie** (`World::findSpawnPose`): wszystkie liczby jak wyżej. **ZGADYWANE**: która z osi poziomych (A, B) jest „przed”,
a która „w bok” (przyjęto A przed, B w prawo: przód, prawo, tył, lewo, potem przekątne); test miejsca własny: podłoga w 150 cm
od odniesienia (`groundHeight`), czysta linia na wysokości piersi (`clearLine`), brak osoby (`npcBlocks`; ciała przemian
się nie liczą). Rozmiar ciała: `personRadius` portu (z rodzaju modelu), nie pudełko encji.
Ślad w logu: `FindSpawnPose failed: …`, w przywołaniach `not spawned (FindSpawnPose: …)`.

### Rozpoznanie zwierząt

- **`IsAnimal` (0x10057bd0)**: `gESpecies` 8–0x14, 0x16, 0x17, 0x1d, 0x21, 0x22, 0x27.
- **`IsLarge` (0x10057ec0)**: gatunki 8, 0xc, 0xd, 0xe, 0xf, 0x10, 0x14.
- **`CanTransformInto` (0x1005ea30)**: jest cel, jest zwierzęciem (`IsAnimal`) i nie jest gatunkiem 0x21; inaczej bohater mówi
  `Impossible`, zwraca 0 (`MagicAnimalForm` wtedy pokazuje efekt `CAST_FAIL`).
- **`CanTameAnimal` (0x1005e800)**: jest cel; nie-zwierzę → `Impossible`; gatunki 8, 0xc, 0xd, 0x10, 0x14 tylko z INT ≥ 100
  (inaczej `TooHard`); reszta zwierząt bez warunku. Port: funkcja w `World::canTameAnimal`, nikt jej jeszcze nie woła
  (oswajanie to osobny system).

### Przemiana: `MagicTransform` (0x10057880), `MagicAnimalForm` (0x10053bb0)

Czary `Spl_Transform_*` (18: alligator, bison, bloodfly, boar, firewaran, lion, lurker, meatbug, minecrawler, rhino, ripper,
sabertooth, scavenger, shadowbeast, snapper, swamplurker, waran, wolf): `FuncOnCast` `MagicInstant`, `FuncOnTargetHit`
`MagicTransform`, `CastType` 2 (akcja Summon), `SpellTarget` 0, `Spawn` = zwierzę. `MagicAnimalForm` – jeden czar, cel to
encja w fokusie, a zwierzę to szablon fokusa. Kolejność:

1. tylko dla gracza; `FindSpawnPose` ciała zwierzęcia przy bohaterze, porażka → efekt `CAST_FAIL`, zwraca 0;
2. zwierzę spawnowane tam, `GetTransformDuration`; przy `MagicTransform` przedmiot kategorii 3 (runa, zwój) daje `-1`
   (do Confirm), mikstura (kategoria 4) czas; `MagicAnimalForm` zawsze czas;
3. `SendPerceptionTransform` (0x10053f40): każdy, kto może dostać percepcję od bohatera (`CanReceivePerceptionFrom`
   0x10031c80), a miał go za cel (cel sojuszu, bieżący, alternatywny), dostaje zwierzę;
4. `Entity::StartTransform(bohater, zwierzę, czas, false)` (`Script.dll` 0x1001afe0): bohater wyłączony (`Enable` i kolizja
   `false`), `SecondsTransformRemain` = czas, zwierzę przejmuje sterowanie (`StartTakeOver`), dostaje status 0x10 (przemieniony),
   poziom bohatera i życie w tej samej proporcji (życie zwierzęcia × życie / maksimum bohatera); ekwipunek wstrzymany
   (`HoldStacks(-1,-1)`), zadanie zwierzęcia `PS_Melee`.

**`GetTransformDuration` (0x100582a0):** `t = max(INT − 60, 0) + DAT_101074f0` sekund, × 0,5 (0x10107408) gdy cel to gatunek
duży (`IsLarge`); dla gracza × 1,0 (0x101073e8), × 2,0 (0x10107518) z `Perk_Druid`, plus 0,5 (0x10107408) z `Perk_Watermage`
(czynnik mnoży czas). Zwraca liczbę całkowitą. `DAT_101074f0` – **ZGADYWANE** 60 s, gdy z DLL telefonu nic sensownego
(`scriptdll: transform constants:` w logu pokazuje, co przeczytano).

**Koniec przemiany:** `0x100b0a10` (co sekundę): gdy `SecondsTransformRemain` ≠ −1, zmniejsza o `DAT_101074d8` (1 s), przy 0
woła skrypt `TransformBack`. Klawisz Confirm (`OnPlayerConfirm`, 0x10064340): przy przemienionym (`IsTransformed`) status 0x80
(duch) → `ReturnToBody`, inaczej `TransformBack`. **`TransformBack` (0x10058610):** `FindSpawnPose` dla bohatera przy zwierzęciu
(porażka → zostaje zwierzęciem, zwraca 0), `SendPerceptionTransform`, `SecondsTransformRemain` 0, `Entity::EndTransform`
(status 0x10 i 0x200 zdjęte, bohater włączony, życie w proporcji), zwierzę ma gatunek 0x28 i tryb AI 9 i jest usuwane (`Decay`);
doświadczenie zdobyte w przemianie wraca na poziom (przy przekroczeniu progu poziom + 1, +10 PN); gatunek 0x17 w wodzie
wraca bez szukania miejsca.

**W porcie:** zwierzę to „kukła” (`Npc::puppet`, brak AI, poza walką): ustawiana co klatkę na poza bohatera, ruch chód albo bieg
rodzaju (progi prędkości 300 i 450 cm/s – nasze), bohater (ukryty) steruje nią i walczy własnym ciałem (ruchy walki
zwierzęcia nieprzeniesione). `FindSpawnPose` z kandydatem 0 = poza bohatera, więc zwykle bez skoku. Konfirm = przycisk akcji
bez fokusu (nasze). Czas liczony co klatkę, nie co sekundę. Ślad: `transform:` w logu.

### Wędrówka duszy: `MagicSoulTravel` (0x10056440), `ReturnToBody` (0x10058470), `PS_Ghost`, `PS_GhostSummoner`

Czar `Spl_SoulTravel` (`FuncOnTargetHit` `MagicSoulTravel`, efekt celu `eff_magic_soultravel_ghost_01`). Skrypt (tylko gracz):
szablon `PC_Hero_Ghost` w pozie bohatera, `SetAlpha` (`DAT_10107558`), `SetTimeScale` (`DAT_10107554`), grupa kolizji 0x10,
kolizja z ciałem wyłączona, status ducha 0x80, status 0x200 na ciele, `StartTransform(ciało, duch, DAT_10107550, true)` (ciało
**nie** jest wyłączane), efekty `eff_magic_soultravel_screenfx_01` i `_ghost_01`, zadanie ducha `PS_Ghost`. Po zakończeniu
rzucania `PS_Magic` (0x1007c2f0, po `LastSpell` = `Spl_SoulTravel`) daje ciału `FullStop` i zadanie `PS_GhostSummoner`.

- **`PS_Ghost` (0x100673f0):** tryb AI 6, kamera tryb 2, `_AI_ChangeAction`, `_AI_HoldInventoryItems(-1,-1)` (puste ręce), fokus
  wyczyszczony, `_AI_StandUp`, stan `PS_Ghost_Loop`. **`PS_Ghost_Loop` (0x10067900):** ustawia fokus i cel, klawisz skoku
  (0x39) → `PS_Ghost_Jump` (0x10067a70: `_AI_Jump`).
- **`PS_GhostSummoner` (0x10067c80):** ciało: tryb AI 10, `_AI_HoldInventoryItems(-1,-1)`, `_AI_StandUp`, `PS_GhostSummoner_Loop`
  (0x10067fa0, pusta pętla: stoi).
- **`ReturnToBody` (0x10058470, Confirm):** duch przestawiony (`EndTransform`, gatunek 0x28, tryb AI 9, `Decay`), gracz = ciało
  (`Entity::GetPlayer`), efekt `eff_magic_soultravel_end_01`, status 0x200 zdjęty, `PS_Normal`. Po upływie czasu woła się
  `TransformBack` (0x10058610) i to **ciało** idzie do ducha (`FindSpawnPose` przy nim).

`DAT_10107550` (czas duszy), `DAT_10107558` (przezroczystość ducha) i `DAT_10107554` nieczytelne w tej wersji: **czas ZGADYWANY**
60 s (z DLL telefonu, jeśli sensowny). Port: bohater jest duchem (własny model; **bez przezroczystości i przenikania ludzi**),
ciało to kukła z ciałem bohatera (`G3_Hero_Body_Player`, głowa `G3_Head_Hero_Hero_01`) stojąca na miejscu rzucenia, broń schowana;
Confirm → bohater wraca do ciała; po czasie ciało idzie do ducha. Ślad: `soul travel:` w logu.

### `PS_DuskToDawn` (0x10066fc0) i `PS_DuskToDawn_Loop` (0x100671d0)

Czar `Spl_DuskToDawn` (`FuncOnTargetHit` `MagicDuskToDawn` – skrypt **pusty**, 0x10056a80 zwraca 1); po rzucaniu `PS_Magic` daje
bohaterowi zadanie `PS_DuskToDawn`: tryb AI 6, kamera tryb 2, fokus wyczyszczony, `SetMovementConstraints(_DAT_101074cc)`
(bohater stoi), `PSClock::SetFactor(_DAT_10107530)` (zegar świata biegnie szybciej), godzina zapamiętana
(`DuskToDawnStartHour`), komenda konsoli `timer.fTimeScale=0.3`, stan `PS_DuskToDawn_Loop`. Pętla: gdy zapamiętana godzina
< 9: kończy, gdy godzina > 8 (czyli o 9:00); gdy ≥ 9 (rzucone wieczorem): po północy (godzina < 8) zapamiętuje tę godzinę i dalej
czeka na 9:00. Koniec: współczynnik zegara `_DAT_100fcef4` (1,0), `timer.fTimeScale=1.0`, życie (`GetHitPointsMax` → `SetHitPoints`),
wytrzymałość (`GetStaminaPointsMax` → `SetStaminaPoints`) i mana (`GetManaPointsMax` → `SetManaPoints`) do maksimum,
`ContinueRoutine`.

**W porcie:** `World::duskToDawnStart` / `transformUpdate`: zegar `Viewer::clockFactor` (mnożnik szybkości doby), bohater nie
chodzi (`heroBusy`), po 9:00 życie, wytrzymałość i mana pełne. **ZGADYWANE:** `_DAT_10107530` (współczynnik) = 30; `timer.fTimeScale`
(zwolnienie silnika do 0,3) **nieprzeniesione**; kamera i ograniczenia ruchu (`_DAT_101074cc`) pominięte.

### `OnPlayerTransformStack` (0x1006a8d0)

Mimo nazwy to nie przemiana magiczna: obsługa przeciągania stosu w oknie ekwipunku (`GUI2::GetActivePage` 0xe → 0x1006a740,
inaczej 0x10068040, potem `ArrangeStacks`). Należy do HUD i ekwipunku, tu nieprzeniesiona.

### Przywołańce: zapis i wczytanie (Fix 729)

Zapis gry: linie `summon=<szablon> x y z yaw` (żyjący przywołańcy, `Npc::summoned`), `form=<pozostało s> <szablon>` (przemiana),
`soul=<pozostało s> x y z yaw` (wędrówka duszy, poza ciała). Wczytanie (`World::magicReset` przy `reviveAll`, potem
`magicRestore`): przywołańcy znów idą za bohaterem (`setFollow 1`, ZS_FollowPlayer), przemiana zaczyna się od nowa w pozie bohatera
z zapisanym czasem. Martwi przywołańcy i kukły nie wchodzą do `dead=` / `story=` (indeksy nie istnieją po wczytaniu).


### Dodatki do przemian (Fix 730–735)

- **Walka w postaci zwierzęcia (Fix 730):** zwierzę ma w `FightImpl` własnego bojownika (`puppet`, `World::formFightSync`), na
  ciele bohatera, bez `Brain`; klawisze walki kieruje do niego (`control()`), ruchy i broń bierze z jego szablonu
  (`PS_Melee` zwierzęcia). Wrogowie nadal celują w bohatera, życie jest wspólne (w grze `StartTransform` ustawia życie
  zwierzęcia proporcjonalnie – nieprzeniesione), poziom = poziom bohatera. Ślad: `transform: PS_Melee of …`.
- **Chód zwierzęcia (Fix 731):** zamiast progów 300/450 cm/s zwierzę używa chodu bohatera (`heroStepGait`).
- **Duch (Fix 732):** `MagicSoulTravel` – przezroczystość `DAT_10107558` (CP: 0,2) jako rastrowanie w `shader/mesh.frag`
  (tryb modelu 100 + alfa), `SetTimeScale` `DAT_10107554` (CP: 0,55) mnoży krok animacji bohatera, grupa kolizji 0x10 =
  duch nie jest odpychany przez ludzi (`separateNpcs`). Czas `DAT_10107550` (CP: −1 = do Confirm).
- **Świt do zmierzchu (Fix 733):** `PSClock::SetFactor` `_DAT_10107530` / `_DAT_100fcef4` jako stosunek (CP: 3840 / 12 = 320),
  `timer.fTimeScale` = 0,3 (literał w kodzie) mnoży czas klatki (`Viewer::engineTimeScale`), po 9:00 wraca 1,0.
  `SetMovementConstraints(_DAT_101074cc)` zapisuje tylko liczbę (CP: 360) – nie jest zatrzymaniem.
- **Odwołanie przywołańców (Fix 734, 0x10054770):** typ 4 – komunikat `GO_ControlDismiss`, lider brak, rutyna trwa;
  typ 5 – `FullStop`, zadanie `ZS_RagDollDead` (0x1001c4a0, `SetMovementMode 0xe`), lider brak, `Waiting` fałsz, poza zasięgiem
  przetwarzania `AIMode 9` (zanik). Ślad: `summon: ZS_RagDollDead for …`, `summon: GO_ControlDismiss for …`.
- **Oswajanie (Fix 735):** `World::canTameAnimal` publiczne (gatunek zwierzęcia, 8/0xc/0xd/0x10/0x14 wymaga INT ≥ 100,
  komunikaty „Impossible” / „TooHard”) dla `MagicTameAnimal` (Fix 705).

### Dodatki do przemian, część druga (Fix 736–743)

- **Stałe oryginału (odczyt z `.rdata` oryginalnego `Script_Game.dll`):** 0x10107550 = −1,0 (czas wędrówki duszy: do Confirm),
  0x10107554 = 0,55 (`SetTimeScale` ducha), 0x10107558 = 0,2 (przezroczystość ducha), 0x10107530 = 3840,0 i 0x100fcef4 = 12,0
  (`PSClock::SetFactor` Świtu do zmierzchu i powrót: stosunek 320), 0x101074f0 = 60,0 (double; podstawa `GetTransformDuration`),
  0x101074cc = 360,0 (argument `SetMovementConstraints`), 0x10107748 = 7000,0, 0x10107400 / 0x10107404 = 100000 / −220000.
  Wartości z wydania CP były takie same. Port czyta je też w czasie działania (z awaryjnymi tymi samymi liczbami).
- **`StartTransform` / `EndTransform` (`Script.dll` 0x1001afe0 / 0x1001b230):** zapamiętują życie bohatera i jego maksimum;
  zwierzę dostaje poziom bohatera i życie = maksimum zwierzęcia × życie bohatera / maksimum bohatera; po powrocie odwrotnie.
  W porcie życie jest jedno (bohatera), ale zmiana o D punktów zwierzęcia to D / maksimum zwierzęcia całego życia (Fix 736).
  `EndTransform` wyłącza statusy 0x10 (przemieniony) i 0x200 (ciało duszy).
- **`IsTransformed`:** wyłącza ochronę początkującego w `CanBeKilled` (0x1002da00): bohater przemieniony w postać zwierzęcia
  lub ducha może zginąć na łatwym i średnim poniżej poziomu 3.
- **`SendPerceptionTransform` (0x10053f40):** dla każdego NPC, który postrzega rzucającego: cel dopasowania, cel bieżący i
  alternatywny, gdy był rzucającym, zamieniany na nowe ciało. W porcie bohater i zwierzę to jedno ciało – nic nie trzeba
  przepinać, log liczy walczących.
- **`TransformBack` (0x10058610):** doświadczenie zebrane jako zwierzę wraca do bohatera; gdy przekracza próg następnego poziomu
  (`FUN_1004e800`), +1 poziom, +10 punktów nauki (+5 życia przy zrównoważonej grze, +1 przy `Perk_Learn`). Port liczy
  doświadczenie jednym licznikiem, więc poziom rośnie przy zdobyciu.
- **Status 0x200 (ciało duszy):** `MagicSoulTravel` ustawia go na ciele, `ReturnToBody` zdejmuje; w 0x100b4f50 trafione ciało
  z 0x200 wywołuje `ReturnToBody(PC_Hero_Ghost)` zamiast `AssessHit`. Port: ciało jest celem (zawodnik drużyny gracza),
  jego pierwsza strata życia kończy wędrówkę.
- **`PS_Ghost` (0x100673f0), `PS_Ghost_Loop` (0x10067900), `PS_Ghost_Jump` (0x10067a70):** `AIMode` 6, kamera tryb 2, puste
  ręce, wyczyszczone cele, `_AI_StandUp`; pętla przechodzi w `PS_Ghost_Jump` (`_AI_Jump`) przy akcji 0x39. Kamera tryb 2 – patrz niżej (Fix 742).
- **`SetTreatWaterAsSolid` (gatunek 0x17):** `0x10080cc0` i `0x100adbf0` zerują flagę dla innych gatunków; w porcie przemiana w
  gatunek 0x17 daje wodę jako podłogę (odczyt flagi ZGADYWANY).
- **Zapis przywołańców:** linia `summon=` niesie też życie i maksimum (Fix 736).

### Tryby kamery (Fix 742–743)

- **`gCCameraAI_PS::SetMode(gECameraMode,…)` (`Game.dll` 0x1002c4b0):** tabela skoków wybiera parametry trybu z właściwości
  `PC_Camera`: 0 `CamModeNormal`, 1 `Melee`, 2 `Ranged`, 3 `Magic`, 4 `Dialog`, 5 `Inventory`, 6 `Swim`, 7 `Dive`, 8 `Interaction`,
  9 `Fall`, 10 `Death`, dalej tryby pierwszej osoby i rozmowy. Tryb 5 (`PS_HUD`, ekwipunek) potwierdza kolejność.
- **Parametry (`Essentials/Camera/Camera_PC_Camera.tple`, szablon `GENOMETP`, 29 obiektów `gCCameraModeParams` po 470 B):**
  `VeloTrans`, `VeloRot`, `BestRange`, `MinRange`, `MinRangeOnMove`, `MaxRange`, kąty `Azi` i `Elev` (najlepszy, min, max),
  `RotOffset*`, `TargetOffset{X,Y,Z}{Min,Max}Range`, `CamOffset*`, `FOVMinRange`, `FOVMaxRange`, `TargetOrientationIsRelevant`,
  `IsDialogPreset`. Wartości trybu 2 (`CamModeRanged`): `BestRange` 300, `MinRange` 200, `MinRangeOnMove` 300, `MaxRange` 1500,
  `BestElev` 30°, `TargetOffsetY` 50 (blisko) … 120 (daleko), `RotOffsetX` 0 … −3, `FOV` 60 … 65. Dla porównania `CamModeNormal`:
  `BestRange` 150, FOV 65 … 55; `CamModeMelee`: 450, FOV 60 … 65; `CamModeMagic`: 150, FOV 45.
- **Kto prosi o tryb 2:** `PS_Ghost` (0x100673f0) i `PS_DuskToDawn` (0x10066fc0) wołają `PSCamera::SetMode(2, true, true)`
  (jest też tryb 2 w 0x10079e20, 0x1007e280, 0x10080cc0, 0x100837e0 – innych stanach, nieprzeniesionych tu).
- **Port:** `World::cameraMode` czyta te wartości z pliku, `Viewer` (w `tickWalk`) przy duchu i Świcie do zmierzchu ustawia
  odległość = `BestRange`, punkt celu podniesiony o `TargetOffsetY` interpolowane od miejsca `BestRange` między `MinRange` a
  `MaxRange` (jak FOV) i FOV (kąt pionowy; ZGADYWANE, że to pion – 1 radian portu leży między 55° i 65° trybu normalnego), z
  łagodnym przejściem 3/s (nasze). Poza tym trybem kamera portu zostaje własna (330 cm, 1 radian) – jej odległość nie jest
  odczytana z `CamModeNormal` (150), nie zmieniamy. Ślad w logu: `camera: mode 2 (CamModeRanged) from …`, `camera: N camera modes read`.
- **Kamera przy dużych gatunkach:** skrypty (`Script_Game.dll`) wołają z kamery tylko `PSCamera::SetMode`,
  `IsInFirstPerson`, `EnableTempFirstPerson`, `EnableSpecialBowMode`, `GetScreenCenterPickPoint` – żadnej reguły dla gatunku.
  Silnik używa stałych parametrów trybu; rozmiar ciała (`GetWorldNodeBoundary`) liczy się tylko w `GetHeadMat` (kamera
  pierwszej osoby). Więc w trzeciej osobie duże zwierzę ma taką samą kamerę jak człowiek – port nic nie zmienia.
- **Zapis przywołańców (Fix 743):** `summon=` niesie też listę przedmiotów (`guid ilość` po życiu). Port nie daje przywołańcom
  własnych przedmiotów (broń z zestawów skarbu szablonu przy `armNpc`), więc lista jest dziś pusta; zapis i odczyt są gotowe.
## Walka bohatera: stany `PS_Melee_*`, skradanie z bronią, upuszczanie przedmiotów (Fix 784–786)

Odczytane z `Script_Game.dll` (dekompilacja, adresy jak w `gamescript_index.inc`). Port ma te stany od dawna w
`src/combat` i `src/fight.cpp`; tu zapisano, co robią w grze, i co dodano.

### Stany `PS_Melee_*` (PS_Melee.cpp)

- `PS_Melee_Attack` 0x1007eee0, `_SimpleWhirl` 0x1007f180, `_PowerAttack` 0x1007f420, `_QuickAttack` 0x1007f6c0: to samo
  cztery razy. Krok 1: `PSNpc::GetCurrentTarget`; poza widokiem z pierwszej osoby `SetAlignmentTarget(cel)` i
  `PSCharacterControl::SetMovementConstraints(DAT_101074cc)` (stała nieodczytana: nie ma jej w dostępnej kopii DLL;
  port obraca bohatera do celu własnym sposobem, `heroFightInput`). Potem polecenie `_AI_Attack` / `_AI_SimpleWhirl` /
  `_AI_PowerAttack` / `_AI_QuickAttack` (jak `RunScriptFunction`, czeka do końca ciosu). Krok 2: `SetState("PS_Melee_Loop")`.
- `PS_Melee_WhirlAttack` 0x1007fe70, `_PierceAttack` 0x100800c0, `_HackAttack` 0x10080310: jak wyżej, ale bez
  wyrównania do celu i bez `SetMovementConstraints`: `_AI_WhirlAttack` / `_AI_PierceAttack` / `_AI_HackAttack`, potem `PS_Melee_Loop`.
- `PS_Melee_Parade` 0x1007f960: wyrównanie i `SetMovementConstraints` tylko gdy jest cel (`!= None`) i nie pierwsza
  osoba; `_AI_Parade`; `PS_Melee_Loop`.
- `PS_Melee_Jump` 0x100807b0 i `PS_Ranged_Jump` 0x10085eb0: tylko `_AI_Jump`, bez następnego stanu (stan kończy się
  razem z poleceniem; sterowanie wraca do stanu nadrzędnego).
- `PS_Melee_Sneak` 0x100809c0: polecenie (`FUN_10012530`), potem dla gracza `DAT_10118ab1 = 1`, dla gatunku 0 (człowiek)
  `PSRoutine::AniState` = 4, gdy `FUN_10003240` == 1, inaczej 3 (Sneak), `SetMovementMode(3)`, `SetState("PS_Melee_Loop")`.
  `FUN_10003240` (0x10003240) to klasa pozy broni: 1 melee (poza 4), 2 dystansowa (5), 3 magia (6), 0 zwykła; z niej
  korzystają też `AssessAgressor` (stany `PS_Melee` / `PS_Ranged` / `PS_Magic` / `PS_Normal`) i `PS_Ranged_Sneak`.
  Skradanie z wyciągniętym 1H / 2H daje więc AniState 4 (jak parada), nie 3 (Fix 792).
  `PS_Ranged_Sneak` 0x100860c0: to samo bez pętli melee; dla kuszy (`FUN_100032b0` == 6, `gEUseType` 6)
  `GUI2::ShowCrossHair(false)`, `Entity::EnableAutoAiming(false)` i stan `PS_Ranged_CrossBowSneak_Loop`; dla łuku
  `PS_Ranged_Walk_Loop`. `PS_Ranged_CrossBowSneak_Loop` 0x10086320: ustawia fokus (`PSFocus`) i wraca do `PS_Ranged`,
  gdy `DAT_10118ab1 == 0`.
  **Nieodczytane:** tabela póz broni `DAT_10118ac0` (pary `gEUseType` prawej i lewej ręki -> poza; `FUN_10002dd0`,
  `FUN_10002d30`) jest budowana w czasie działania i nie ma jej w dekompilacji; port rozpoznaje pozę po `gEUseType` broni
  w ręce (2, 3 melee; łuk i kusza dystansowa).

### Sprawdzenia parady (CanParade.cpp)

- `IsInParadeMode` 0x1000d870: AniState == 4 i `IsInParadePose`.
- `IsInParadePose` 0x1000d980: poza główna (`PSNpc::GetPrimaryPose`) musi być 2 przy tarczy w lewej i 1H w prawej
  (`FUN_100040f0(9,2)`), 1 albo 2 przy 1H+1H (2,2) lub pięściach (0,8), w pozostałych przypadkach 1.
- `IsInFistMode` 0x1000db00: gatunek != 8 (Minecrawler) i `gEUseType` przedmiotu w slocie == 8 (pięści) albo 0x37.
- `CanParadeMissile` 0x1000de80: tarcza (`FUN_100040f0(9,2)`), parada trzymana (`IsInParadeMode`), strzelający w polu
  widzenia (`Entity::IsInFOV`). Port: `CombatSystem::resolve` z `missile_` (Fix 658–662), bez zmian.
- `HasStaffMagicParade` 0x1000dc20: klasa 0xc/0xf w rękach (kostur) i: bohater z perkiem `Perk_StaffMagic`
  albo NPC o `gEClass` 1. `CanParadeMagic` 0x1000dd70: to + `IsInParadeMode` + pole widzenia. W `AssessHit` (0x1002c4xx)
  czar zatrzymany kosturem kosztuje całą siłę ciosu w wytrzymałości (przy opcji 0x1ea przeliczoną przez
  `FUN_10033720`), potem `ZS_ParadeStumble`. **Port tego nie robi** (bohater nie nosi kostura; NPC nie rzucają czarów).
- `HasBladeWeapon` 0x1006cc70: któryś stos w ekwipunku ma `DamageType` 2 (ostrze). Używa go ostrzenie na kamieniu
  (`PS_Interact`, UseType 0x3b, `Perk_SharpenBlade`); port ma to w `viewer.cpp` (kamień szlifierski, już wcześniej).

### Upuszczanie przedmiotów (ZS_Stumble.cpp)

- `DropHandItems` 0x10024d10: bierze przedmioty z dwóch slotów rąk. Przedmiot spada (`PSInventory::DropItemsFromSlot`),
  gdy `FUN_10010970` (0x10010970) mówi tak: kategoria != 0 i `gEUseType` jest jednym z: 2 (1H), 3 (2H), 5 (łuk), 6 (kusza),
  9 (tarcza), 0xc (kostur), 0x18 (pochodnia), 0x33, 0x34. Gatunek 4 (Demon) dodatkowo `Entity::Decay` (przedmiot znika).
  Na końcu `PSInventory::HoldStacks(-1,-1)`; dla gracza odświeża interfejs (`FUN_10002e50`).
- `RemoveNonCombatItems` 0x10024ef0: zwraca 0, gdy poza broni (`FUN_10002dd0`) to 2 albo 4–6; w przeciwnym razie
  `HoldStacks(-1,-1)` (odkłada przedmioty pracy z rąk) i 1.
- Wołają je: `Kill` 0x1001bc30, `ZS_PiercedDead` 0x1001b2d0, `Defeat` 0x10027510, `ZS_MagicSleep` 0x10059350,
  `ZS_MagicHypnosis` 0x100599d0 (`RemoveNonCombatItems` + `DropHandItems`), `_AI_UseInventoryItem` 0x1004cdd0 (tylko Drop);
  samo `RemoveNonCombatItems` także stany `ZS_Stumble` 0x10022710 i inne.
- `AssessAgressor` 0x10024490 i `PipiStumble` 0x10022f70 (wołane z `ZS_Stumble` i `AssessHit`): nie przeniesione; `PipiStumble`
  wywołuje `RemoveNonCombatItems` i `AssessAgressor`.

**W porcie (`src/dropitems.cpp`, Fix 784, 787, 788):**
- Kolejność w grze (`Kill`, `ZS_PiercedDead`, `Defeat`, `ZS_MagicSleep`): `FUN_100247f0` (zerowanie stanu: ambient, cel
  spojrzenia, ograniczenia ruchu `_DAT_101074cc`, celownik, zdjęcie zamrożenia), `FUN_10024c20` (reset animacji
  interakcji), `RemoveNonCombatItems`, `DropHandItems`. Port: `World::removeNonCombatItems` (narzędzia pracy znikają z rąk;
  z bronią w ręce, poza 4–6, nic nie robi) i `World::dropNpcHandItems` / `dropHeroItem`.
- Kto upuszcza: zabity NPC (`Kill`, w `updateNpcs`), pokonany (`Defeat`: `onKnockedOut` w `fight.cpp`), uśpiony
  (`ZS_MagicSleep`: `World::spellTaskOnNpc`), bohater: śmierć, `Defeat`, nieudane użycie `It_Stollengrollen`
  (`_AI_UseInventoryItem`: `GetStaminaPointsMax` < 200 – `DropHandItems` i powalenie `DOWN`; ≥ 200 – zdarzenie
  `Ugolf_StollengrollenSuccess`, `Ugolf_StollengrollenRunning` zdjęte). `ZS_MagicHypnosis` (0x100599d0) – port nie ma
  tego stanu, bohater nie dostaje czarów od NPC (brak wywołania).
- Co spada: broń w prawej ręce (typ użycia z szablonu: `rules::dropsFromHand`, FUN_10010970), u bohatera także tarcza z
  lewej ręki (gdy broń wyciągnięta; wyjęta z plecaka) i łuk / kusza. Gatunek 4 (Demon): broń znika (`Entity::Decay`, czas
  nieodczytany – ZGADYWANE: od razu).
- Spadanie: z pozycji dłoni, grawitacja 981 cm/s², ostrze poziomo (odcinek ostrza z szablonu), tarcza cienką stroną do góry,
  środek 3 cm nad ziemią (kształt ZGADYWANY, gra używa PhysX). Po wylądowaniu rzecz to prawdziwy przedmiot komórki
  (`Cell::items`): podnosi się go przyciskiem akcji, zapis gry ma wiersze `dropped=<id> <16 liczb macierzy> <model>`
  (`World::landedItems` / `setLandedItems`), po wczytaniu komórki wraca na miejsce (`placeLanded`). Broń, która wypadła z ciała,
  jest wycięta z jego łupu (`Npc::droppedName`).
- `ZS_FetchWeapon` (stan po `ZS_MagicSleep` i `Defeat`): ten, kto wstał, wraca po swoją broń. Port nie prowadzi go po
  ziemi: 4 s po wstaniu broń jest znów w ręce, o ile bohater jej nie zabrał (NASZE, ZGADYWANE; dziennik `ZS_FetchWeapon`).
- Log: `DropHandItems (0x10024d10): ...`, `DropHandItems: ... lies at ... an item to pick up`, `RemoveNonCombatItems`.

**`AssessAgressor` 0x10024490 (Fix 789, `fight.cpp`):** po ciosie w człowieka / zwierzę: bohater (gracz) wraca do stanu
`PS_Melee` / `PS_Ranged` / `PS_Magic` / `PS_Normal` według klasy pozy broni (w porcie stan wynika z wyciągniętej
broni, nic do zrobienia). NPC w walce (AIMode 3): zostaje przy celu, jeśli to ten, który go atakował ostatnio
(`GetLastAttacker`) albo nie ma celu; inaczej nowym celem jest ten, kto uderzył (`FUN_10031470`, powód 9). Port: tylko dla ciosów
bohatera w NPC walczącego z kimś innym (log `AssessAgressor (0x10024490): ...`). Pozostałe gałęzie (AIMode 4 `ZS_Flee`, 0 / 2
`ZS_ReactToDamage`, bohater jako lider drużyny) obsługuje reszta portu albo należą do reakcji NPC.
**`PipiStumble` 0x10022f70:** `RemoveNonCombatItems`; człowiek (`IsHumanoid`) mówi AARGH (`StartSayAargh`), inne stworzenie
uruchamia efekt `eff_creature_<szkielet>` (port: po rodzaju, ZGADYWANE; efektu o takiej nazwie nie znaleziono w plikach);
potem `AssessAgressor`. W porcie wpięte w obsługę zachwiania w `fight.cpp`.

**Parada magii kosturem (Fix 790):** `HasStaffMagicParade` (0x1000dc20): kostur (para typów użycia 0xc, 0xf) i bohater z
`Perk_StaffMagic` albo NPC o `gEClass` 1. `CanParadeMagic` (0x1000dd70): to + parada trzymana (`IsInParadeMode`) + atakujący
w polu widzenia. W `AssessHit` czar zatrzymany tak kosztuje cały cios (bez połowy, bez bonusu tarczy), potem `ZS_ParadeStumble`.
Port: `FighterData::staffParade` (bohater: `Perk_StaffMagic` i `UseType` 0xc albo 0xf w ręce; NPC: `gEClass` 1 i kostur
`UseType` 0xc albo 0xf w ręce), `CombatSystem::resolve` dla pocisku czaru. Log walki potwierdza aktywny warunek
`HasStaffMagicParade` dla maga NPC. Opcja +0x1ea (przeliczenie przez `FUN_10033720`) nie przeniesiona.

**Skradanie (Fix 785, 786, 791, 792):** zestawy `Hero_Sneak_Bow_None` / `_Bow_Arrow` / `_CrossBow_None` / `_CrossBow_Bolt`
(amunicja na cięciwie), `Hero_Sneak_Staff_None` (kostur 0xc), `Hero_Sneak_Torch_None` (pochodnia 0x18 w ręce); `None_Cast` i
`Staff_Cast` (czar w ręce) nie są użyte, bo port nie ma `PS_Magic` z dobyciem runy. Z bronią białą gra nie ma zestawu: chód
wyciągniętej broni z prędkością skradania (ZGADYWANE). Kusza w skradaniu (`PS_Ranged_Sneak` / `_CrossBowSneak_Loop`):
bez celownika, bez celowania i strzału (wejście ignorowane). AniState przy skradaniu z wyciągniętym 1H / 2H: 4.
Stała `_DAT_101074cc` (`SetMovementConstraints`) – port zapisuje w logu jej wartość z DLL użytkownika
(`scriptdll: PS_Melee SetMovementConstraints constant`), nie używa jej.

**Ciosy specjalne i skok:** opisane niżej (Fix 794-803).

## Ciosy specjalne `PS_Melee`, skok, drobne funkcje (Fix 794-803)

Stałe czytane z oryginalnego `Script_Game.dll` (adresy zgodne z dekompilacją): `0x10107508` = 0,8 s (double; opóźnienie
`OnAI_PierceAttack`), `0x10107428` = 0,25 s (float; `OnAI_SimpleWhirl`, `OnAI_WhirlAttack`), `0x101077a0` = 1,2 s (float; po tym
czasie `OnAI_FinishingAttack` dobija leżącego), `0x10107478` = 300 cm (zasięg `FinishingAttack` z klawisza), `0x101076c8` = 0,2 s
(próg puszczenia klawisza: `HackAttack` -> `WhirlAttack`), `0x10107634` = 0,7 (puszczenie po `Pierce`/`Finishing` -> `QuickAttack`;
nieużywane), `0x101074cc` = 360. Port czyta je w czasie działania (`scriptdll: special attacks (PS_Melee) constants`).

| Polecenie | gEAction | SP | Fazy | Szkodzi po | Adresy |
|---|---|---|---|---|---|
| `PierceAttack` | 11 | -10 (-12 alt.) | Raise, Hit, Recover | 0,8 s | `_AI_PierceAttack` 0x10047210, `OnAI_PierceAttack` 0x10047970 |
| `HackAttack` | 14 | -20 | Hit | od razu | `_AI_HackAttack` 0x10042ee0, `OnAI_HackAttack` 0x100433d0 |
| `SimpleWhirl` | 6 | -10 (-12) | Hit, Recover (pliki `TwirlAttack`) | 0,25 s | `_AI_SimpleWhirl` 0x1004c4a0, `OnAI_SimpleWhirl` 0x1004c890 |
| `WhirlAttack` | 10 | -40 | Raise, Hit (**zgad**), Recover | 0,25 s | `_AI_WhirlAttack` 0x1004dc20, `OnAI_WhirlAttack` 0x1004e070 |
| `FinishingAttack` | 15 | 0 | Raise, Hit, Recover | od razu; zabija po 1,2 s leżącego (AIMode 8) | `_AI_FinishingAttack` 0x10041400, `OnAI_FinishingAttack` 0x10041900 |

- Pliki ruchów: `<Aktor>_Parade_None_<Broń>_P0_<Akcja>_<Faza>_N_Fwd` (para 1H: `_Parade_1H_1H_P0_`, wirowanie 1H: `_Stand_1H_1H_P0_WhirlAttack`).
  `HackAttack` bierze pliki `FinishingAttack` broni dwuręcznej (Fix 1744: tabela nazw `Game.dll`, sekcja „Parada, `HackAttack` i tarcza”);
  ruch `PowerAttack` zostaje tylko pod przyciskiem bohatera, gdy pliku nie ma [nasze].
- Parady (`CanParadeMoveOf` 0x1000d640, `CanParade` 0x1000d480): `Pierce` i `Hack` paruje tylko tarcza; z opcją +0x1eb nie paruje się
  `Pierce`, `Whirl`, `Finishing`. Wirowanie (`Whirl`, `SimpleWhirl`) bije dookoła, `Finishing` tylko leżącego.
- Sterowanie (`OnPlayerAction` 0x10062480): klawisz ataku trzymany razem z klawiszem parady dłużej niż 100 ms to `FinishingAttack`
  (cel leży, w zasięgu), inaczej `PierceAttack` (broń 1H w slocie 1, `FUN_10004260`) albo `HackAttack`; krótsze niż 201 ms to zwykły
  `Attack`; `HackAttack` puszczony w 0,2 s zamienia się w `WhirlAttack`. **Mapowanie na dotyk (przycisk ataku przy trzymanym parowaniu)
  jest nasze.** Nie przeniesiono `SimpleWhirl` z puszczonego `PowerAttack` (wymaga dwóch broni 1H).
- `PS_Melee_Jump` 0x100807b0 i `PS_Ranged_Jump` 0x10085eb0 uruchamiają tylko `_AI_Jump` 0x10046220 i nie ustawiają stanu po nim; port
  loguje skok jako ten stan (`hero jump: PS_Melee_Jump ... -> _AI_Jump`).
- `FUN_100247f0` (reset postaci) i `FUN_10024c20` (`ResetInteractAnimation`, `SetGroundBias`): `World::resetCharacterState` i
  `World::resetInteractAnimation`, wołane przed `DropHandItems`; zerują tylko to, co port ma.
- `GetPrimaryPose` NPC: `World::npcPrimaryPose` (poza ruchu walki, `TrackCurrentPose`). Tabela póz `DAT_10118ac0` (trójki użycie
  prawe, lewe, poza; wartości 4-6 to klasy melee / ranged / magia) jest zapełniana w czasie działania; w dekompilacji nie ma zapisu do
  niej, więc nie została odtworzona.
- `Entity::Decay` (broń Demona): wywołuje wirtualne `Decay` encji, które przestawia zbiory właściwości na zanikanie bez licznika czasu -
  port usuwa broń od razu.
- `ZS_FetchWeapon`: NPC idzie po upuszczoną broń zwykłym krokiem i ją podnosi (limit 40 s jest nasz).

### Dobijanie leżącego (Fix 1740–1741)

- `_AI_FinishingAttack` (0x10041400): akcja 15, `AniState` 4 (`Parade`), fazy `Raise`, `Hit`, `Recover`. Nazwę ruchu składa `GetAniName`; gdy
  pliku nie ma, `sAICombatMoveStart` (0x1016abb0) próbuje tylko kierunku `Fwd`, potem `AddMissingAnimation` i faza przepada. Para 1H i pochodnia mają
  pliki tylko `Hit` i `Recover`. Jedna broń 1H też nie ma `Raise` (próbki, Fix 1742):
  zamach jest w samym `Hit` (1,4 s), dłonie z mieczem dochodzą do ziemi ok. 180 cm przed bohaterem po 1,2 s. `Raise` mają tylko broń dwuręczna (0,96 s), kostur i orkowie.
- `OnAI_FinishingAttack` (0x10041900) działa od fazy `Hit`; gdy `StateTime` > 1,2 s (0x101077a0), a cel ma `AIMode` 8: efekt `eff_col_wh_03_me_fl` na broni,
  `FullStop` celu, cel bez `CurrentTarget`, napastnik jako `CurrentAttacker`, powiadomienie widzących (0x10032720), zadanie `ZS_Dead`.
- `ZS_Dead` (0x1001b770) gra `_AI_Die` w stanie, w którym postać jest, więc leżący nie wstaje. Port: `LieKnockDown_…_Die_Begin`; `LieKnockOut_…_Die_Begin` też (Fix 1742);
  bez pliku zostaje poza leżenia.
- Krok fazy `Hit` (`sAICombatMoveStart` 0x1016b7ec, tylko akcja 15): (odległość 2D od celu − liczba z nazwy ruchu) / czas `Hit`, ze znakiem, w stronę celu. Liczba to
  odległość, w której spada pchnięcie: 1H, para, tarcza i pochodnia 200, 2H 100, kostur 50, ork 50. Stojący bliżej się cofa (Fix 1742).
- `Recover` (`sAICombatMoveStartRecover` 0x1016e360): `_Hit_` → `_Recover_`, a poza to bieżąca (koniec `Hit`): `Parade_None_2H_P0_FinishingAttack_Hit_…_P1` →
  `Parade_None_2H_P1_FinishingAttack_Recover`, tak samo `PierceAttack` 1H. `TwirlAttack` 1H nie ma `Recover`.

## Ruchy specjalne w SI NPC (Fix 769)

`FAI_Active` (0x1004ee00) zwraca także ruchy 6 (`SimpleWhirl`), 10 (`WhirlAttack`), 11 (`PierceAttack`), 14 (`HackAttack`),
15 (`FinishingAttack`). Port: punktacja w `g3::rules::duelMove`/`freeMove`, wysyłka `combat.input(id, Action::X)`.
Silnik ciosów (ruchy `*_Parade_*`, koszty, obrażenia): Fix 794–798. Rodzaj wybiera cios tylko, gdy ma jego ruch
(`MoveSet::special`) i właściwą bronią; `HackAttack` gra pliki `FinishingAttack` (Fix 1744).

## NPC: reszta `ZS_Attack` (Fix 770–776)

**ChangePosition (Fix 770).** `OnTouchDamage` (0x100b47b0 → 0x100b4a38): trafiony w `ZS_Attack` przez wroga nie dalszego niż
obecny cel, SI zmienia cel i wchodzi w `ZS_Attack_ChangePosition` (0x10015fa0: `Goto` typ 1 tryb 2 z wywołaniem
`OnAttack_Positioning`). Wywołanie (0x10016190): przy odległości ≥ `0x10107420` (500) idzie dalej najwyżej 1 s, potem
`ZS_Attack_Loop`; bliżej – `ZS_Attack_TurnLeft` gdy `CanEvade(3)` (i `FUN_10004f80(7)`), `TurnRight` gdy `CanEvade(4)`.

**Wstawanie (Fix 771).** `ZS_SitKnockDown_GetUpAttack` (0x10023af0) / `_GetUpParade` (0x10023e50) wołają `_AI_GetUpAttack`
(0x10041bd0, akcja 0x1e) / `_AI_GetUpParade` (0x100420e0), gdy `FUN_10003240` = 1 (broń biała w ręku), inaczej `_AI_StandUp`.
Ruchy: `Hero_SitKnockDown_<W>_<W>_P0_GetUpAttack_Raise/_Hit`, `P1_GetUpAttack_Recover`; `GetUpParade_Hit/_Recover`. Port: osoby
grają je po siedzeniu; obrażeń od ciosu wstawania nie ma (nieprzeniesione). `ZS_Evade*` (0x1003fb00…0x10040d10): ruchy
`Hero_Evade{Left,Right,Forward,Backward}…` nie istnieją w archiwach – nie do przeniesienia.

**Gałąź zwierząt `FAI_Active` (Fix 772).** Po `FUN_10007460` / `FUN_10006b30` (kontekst: +0x40 miała akcję 1..14, +0x43 w zasięgu
`GetAttackRange(1) - 25`, +0x48 tryb: 1 gdy ≥ 2 innych walczy z tym celem i to nie ten, którego cel patrzy; +0x3c = 5): stan
`ZS_Attack_Sprint` – poza zasięgiem sprint (0x38), w zasięgu `CanHit` → Quick (3) / Attack (1) / Power (2), inaczej 0x33;
poza stanem sprintu: zasięg + tryb 2 → rolka < 51 Attack, < 70 Quick/Power, < 40 Power, potem obrót 7 / 8 (rolka < 51 → 8); tryb 1 →
rolka < `0x32 - B`; brak zasięgu → Goto (0x34) albo Sprint (0x38). Część „akcja + tryb 2 + faza celu” (0x1004f5dd) odczytana
częściowo (zgadywane: wynik 0x33 / 0x34).

**Mikstura (Fix 773, dopięcie portu Fix 887).** `ZS_Attack_Loop` (0x10014d70) po `SelectCombatMove`: klasa ≠ 1, 2,
`FUN_100357a0` (% życia) < 40, `PSInventory::HasItems("It_Potion_Health")`, `FUN_10003240` = 1 (broń biała) lub
cel bez groźnej broni (`FUN_10010630`), odległość > `0x101074c4` (700) → ruch 0x31 →
`ZS_Attack_DrinkPotion` (0x10018c50: `_AI_UseItem`). Port: minimalna liczba mikstur z zestawów skarbów NPC,
`Hero_Stand_None_Potion_P0_Use_Begin/_End` i `ModAttrib` HP. Tryb magii celu traktowany jest zachowawczo jako groźny,
bo pełna lista wyjątków `HasDangerousWeapon` nie jest odczytana.

**Stałe z oryginalnego `Script_Game.dll` (Fix 774).** `0x10107420` 500 (double), `0x10107450` 0,4 (double), `0x10107488` 0,6 (double),
`0x1010746c` 600 (float), `0x10107588` 1000, `0x10107480` 2000 (double), `0x10107468` 0,5 (float), `0x101076b0` 25, `0x101073e0` 75,
`0x10107560` 150, `0x10107668` 120, `0x101074c4` 700 (float), `0x10107720` 350 (float), `0x1010771c` 1175 (float), `0x10107418` 200.
`Entity::CanEvade` (`Script.dll` 0x10018820) liczy punkt `GetEvadeDestination` (0x10018870): kierunek do celu, typ 1 ku celowi, 2 od, 3 / 4
iloczyn wektorowy z (0,±1,0) = w bok, razy `DAT_10034274` = 100 cm; potem `gCNavigationMap::CanEvade` (Game.dll 0x10132650: `CanGoto`, strefa,
okręgi kolizji). Port zastępuje siatkę nawigacji promieniem 100 cm. Prędkości: `SetSpeedByMode` (Game.dll 0x100e9390): tryb 3 (marsz)
`SlowModifier`, 4 (bieg) 1, 5 (sprint) `FastModifier`; prędkość = `ForwardSpeedMax` szablonu × mnożnik.

**Łucznicy (Fix 775).** `SelectCombatMove` (0x1004ec30): broń w ręku (`FUN_10003240`) 2 → `FAI_Ranged` (0x10050370): odległość ≤ 2000 i
`IsFreeLOS` → 0x29, bez linii – inny cel (`FUN_1000a070`; port: Goto), dalej Goto. `ZS_Attack_Shoot` (0x10018ed0): kusza – ruch 0x2b, `AssureItems`
Arrow / Bolt 10–19, `EnableAutoAiming`, fazy `sAIPlayAimInstr` Raise (tempo 1), PowerRaise, `Shoot` (0x10086450), Recover. `_AI_Shoot` (0x1004a710):
`PSProjectile::Shoot` ze `PathStyle` 0 dla NPC (gracz 2). Zgadywane: HitMultiplier 1, lot jak strzały bohatera, celowanie prosto w pierś
z poprawką na grawitację.

**Magowie (Fix 776).** `FAI_Magic` (0x10050550): czar ze stosu 1 ekwipunku; `SpellTarget` 1: bliżej niż 350 – odskok (`CanEvade(2)` i los 8/10) lub rzut (`CanHit`);
dalej niż 2000 – Goto; potem w połowie przypadków trzyma 1175; w końcu z wolną linią (wysokość kolan) rzut albo czekanie (los > 80 lub brak `CanHit`), bez linii – Goto.
Kolejność niektórych skoków w dekompilacji niepewna (zgadywane). `ZS_Attack_Cast` (0x10019990): `FUN_10052a10` wybiera akcję czaru (0x2c; 0x2d moc 1 na 5 lub gatunek 0x31),
`_AI_Cast`. `FAI_Misted` (0x10050a20; status 0x40): w zasięgu 700 rzuca / strzela, inaczej czeka (0x32).

## NPC: reszta walki (Fix 777–783)

- **Klasyczne `FAI_Active`** (`0x1004ee00`, opcja +0x1eb wyłączona). Zasięg `FUN_1004e940` = 200 (300 dla gatunków 7, 0x15, 0x34)
  + zasięg akcji `FUN_100aa270` (Attack / Pierce / Hack / 6 / 0x1e: 120; Power / 9 / 10: 180; 3 / 4 / 5: 60; 0x19–0x1c, 0x22: 100;
  brak: 120; Attack zwierzęcia gatunku 2: 150). Przepływ: cel bije i dystans ≤ jego zasięg → zbiór obronny `FUN_10007030`
  (16, 51, 54, 55, 53); inaczej dystans ≤ własny zasięg: widoczność (`FUN_1004e8d0`) → zbiór zaczepny `FUN_10006e60`
  (11, 2, 10, 14, 6, 1, 3), bez widoczności `Wait` 0x32; poza zasięgiem 0x35 gdy `CanEvade(2)`, inaczej 0x34. Oba zbiory:
  `FUN_10006560` zachowuje ruchy o wyniku > 0 i najlepsze; losuje się jeden z wszystkich i jeden z najlepszych, najlepszy z szansą
  `FUN_100071b0` = `GetLevelMax` (gatunek 2: 85) ±10 wg trudności, 0..100 (`pickClassic` w `rules.h`).
- **Strzały NPC.** `AssureItems(Arrow / Bolt, 0, 10 + rnd(10))` przy każdym wejściu w `ZS_Attack_Shoot`; `_AI_Reload` (0x1004a4f0)
  tylko zarejestrowane, żaden skrypt go nie woła (= `_AI_HoldItems` z wyłączeniem kolizji).
- **Mana NPC i moc.** `GetMana` (`FUN_10035d40`) zwraca 1000 dla postaci bez `PlayerMemory`, nic nie jest odejmowane.
  `FUN_10052a10`: `Spl_Flamesword` 0x48; `CastType` 0 → 0x2f, 2 → 0x30; `CastType` 1 → 0x2d, o ile `MaxManaCost` ≤ mana (inaczej 0x2c).
  `ZS_Attack_Cast` gra `PowerCast` przy 0x2d z szansą 20 % (gatunek 0x31 zawsze). `manaUsed` = `MaxManaCost` dla mocy.
- **Mgła.** `ZS_Mist` (0x1005ca10), pętla 1000 ms `MagicMistTick` (0x1005c820): status 0x40 dla postaci w promieniu 1000 cm
  (`0x10107680` = 1e6 jako kwadrat), koniec `ZS_Mist_End` (0x1005cf40). Czas = 20 s + bonus `FUN_100580c0` (u nas bez bonusu, zgadywane).
  `AssessMist` (0x1005d040) wysyła ofiarę do `ZS_Misted`.
- **Cios wstawania** (`ZS_SitKnockDown_GetUpAttack`, 0x10023af0 → `_AI_GetUpAttack` 0x10041bd0): zgadywane – jeden zwykły `Attack`
  na początku drugiego ruchu, test silnika nieczytany.
- **Łuk NPC:** `Slot_LeftHand_Weapon`. Nakładki górnej części ciała i strzała na cięciwie: nie zrobione.

## Reakcje NPC i percepcja walki (Fix 805–811)

**Czas gry (Fix 805).** `Entity::GetPlayingTime` (`Script.dll` 0x1001a000) liczy godziny gry z `gCClock_PS`:
Rok × 365 × 24 + Dzień × 24 + Godzina + Minuta × 0,01 + 0,0001 (minuty jako setne, tak jak w grze). Pola zegara:
Rok +0x14, Dzień +0x18, Godzina +0x1c, Minuta +0x20, Sekunda +0x24. Z tej jednostki korzystają `IsUpset`,
`IsTemporaryFriendlyToPlayer` i `SetLastFightTimestamp`.

**Wyliczenia (`Game.dll`).**
- `gEAIMode`: 0 Routine, 1 Reaction, 2 (bez nazwy, oglądanie walki), 3 Combat, 4 Flee, 5 Arena, 6 Talk, 8 Down, 9 Dead,
  10 Abandoned, 11 PlayerParty.
- `gELastFightAgainstPlayer`: 0 None, 1 Lost, 2 Won, 3 Cancel, 4 Running, 5 Friendly.
- `gEAction` (wycinek): 20 QuickParadeStumble, 21 ParadeStumble, 24 HeavyParadeStumble, 25 QuickStumble, 26 Stumble,
  29 SitKnockDown, 32 LieKnockDown, 33 LieKnockOut, 35/36/38 umieranie, 37 LiePiercedKO; 119 ArmsCrossed,
  120 HandsOnHips, 121 Warn, 122 Ambient, 123 Think, 124 Pee, 125 Say, 126 Listen, 127 WatchFight, 128 Cheer,
  129 SuperCheer, 130 Applaud.
- `gEUseType`: 91 Smalltalk, 92 Preach, 93 Spectator, 94 Stand, 97 Listener, 109 Roam.

**Przerwy kwestii SVM (Fix 807).** Tablica float w `Script_Game.dll` pod 0x1011957c (jedna na rodzaj kwestii), zapisywana
przez 0x1000baf0, sprawdzana przez `FUN_1000bc20` (czas gry, godziny):

| rodzaj | przerwa | kwestie |
|---|---|---|
| 1, 4, 11 | 0,006 | 4 YouDisturbedMySlumber |
| 3, 5, 6, 8, 9, 10, 13 | 0,0018 | 3 StartSayAttackEnd, 6 ThereIsAFight / Cheer / HeavyHit, 8 WhyAreYouInHere, 9 YesGetLost, 10 WhatAreYouDoing |
| 7, 14 | 0,12 | 7 DefeatComment, 14 WiseMove |
| 12 | 0,012 | – |

Port czyta i zapisuje tę tablicę w pamięci interpretera (`ScriptDll::svmPause`), więc skrypty i stany portu dzielą przerwy.

**Dodatki interpretera (Fix 806).** `PSNpc::GetLastAttacker`, `Get/SetAlternativeTarget`, `Entity::HasSVMBlock`; tryb SI
ustawiony w wywołaniu jest czytany z powrotem w tym samym wywołaniu, a wywołujący może podać tryb ofiary (8 leży, 9 martwa).
`GetCurrentTarget` / `GetAlternativeTarget` widza walki zwracają walczących, których ogląda.
`HasSVMBlock("Watchfight")` – **zgadywane**: port nie czyta bloków SVM, więc głos ma blok, gdy są próbki `SVM_<głos>_Cheer*`.

**`AssessAgressor` (0x10024490, Fix 808).** Ofiara to gracz → `PS_Melee` / `Ranged` / `Magic` / `Normal`. AIMode 3 →
`AssessTarget` 9; AIMode 4 → `ZS_Flee`; AIMode 0 z `GetAttitude` ≠ 1 (Friendly) albo AIMode inny niż 0 i 2 →
`SetCurrentTarget` + `AssessTarget(9)`; AIMode 0 przyjazny albo AIMode 2 → `ZS_ReactToDamage`. Port woła ją, gdy bohater
uderzy spokojną postać: gdy wybierze `ZS_ReactToDamage`, nie ma przestępstwa ani walki. Drugi cios w trakcie reakcji
(AIMode 1) daje walkę.

**`ZS_ReactToDamage` (0x10020820, Fix 808).** Wejście: kwestia WhatAreYouDoing (rodzaj 10), AIMode 1, zwrot do celu,
`AniState` 2, `_AI_SelectWeapon`, callback `OnReactToDamage`, potem `_Loop`.
- `OnReactToDamage`: dystans > 700 (`0x101074c4`; 3000 `0x100fcee4`, gdy bohater ma broń dystansową albo magię) albo
  TaskTime > 10 s (`0x10107780`) → `_End`. [nasze], życzenie użytkownika (Fix 1771): w porcie 3 s.
- `_Loop` co 0,1 s (`0x10107470`): dystans ≥ 550 (`0x10107598`) → zwrot; bliżej → `_GoBack` (`_AI_Goto_Ext`, bieg 2, od celu 2).
- `OnGoBack`: dystans ≤ 300 (`0x10107478`) – dalej się cofa, inaczej `_Loop`.
- `_End` (0x10021070): CombatState 0; `FUN_10001880` szuka postaci z CombatState 1, AIMode 3 i bohaterem jako celem →
  `ZS_WatchFight` (cel bohater, druga strona ta postać), inaczej `ContinueRoutine`. Cel jest warunkiem (`combat::fightsHim`, Fix 1769):
  samo wrogie nastawienie daleko w świecie nie jest walką z bohaterem.

**`ZS_WatchFight` (0x10027950, Fix 809).**
- `IsBoss` (0x10010bd0) → od razu `ContinueRoutine`.
- AIMode 0, obaj walczący to ludzie i żaden nie ucieka → kwestia ThereIsAFight (rodzaj 6).
- AIMode 2, `_AI_StandUp`, `_AI_HoldInventoryItems(-1, -1)`.
- Arena (walczący w AIMode 5 albo z `AttackReason` 18) → `_Spectator`, inaczej `_Loop`.
- `OnWatchFight`: walczący w AIMode 8/9 → drugi jest zwycięzcą; zwycięzca bohater → widz dostaje
  `LastFightAgainstPlayer` 5 i znacznik czasu; potem `SetCurrentTarget(zwycięzca)` i `ZS_Applaud`. Walka na arenie, a
  bohater poza strefą areny → `ContinueRoutine`.
- `_Loop` co 0,1 s: cel – bliższy z walczących; > 650 (`0x10107594`) → `_Goto` (chód 1; 2 przy walce ludzi na arenie);
  < 550 → `_GoBack` (gdy `CanEvade(2)`); inaczej stoi.
- `_GoBack`: cofa się, aż dystans > 600 (`0x1010746c`).
- `OnGoto` co 0,5 s (`0x10107468`): < 600 → `_Loop`; TaskTime > `GetFollowTime` (wilk 20 s, przy sprincie bohatera 15 s;
  inni 5 s) → `_WaitForFlee`.
- `_WaitForFlee_Loop` co 1 s: > 2000 (`0x10107480`) → rutyna; bliżej niż ostatnio → `_Loop`.
- `_Spectator` (0x10028ef0): punkt `Spectator` (`FUN_10008190(0x5d)`), losowy chód 0 → 3, 1 → 2, 2 → 1; `_Spectator_Loop`
  zwraca się do bliższego walczącego.

**`CheerFight` (0x10028bb0).** Człowiek z `HasSVMBlock("Watchfight")`, który ogląda ofiarę (cel albo drugi cel). Globalny
licznik 0–2. Akcja 29 / 34 przy liczniku 0–1 → HeavyHit; akcje 20, 21, 24, 25, 26: przyjazny ofierze i napastnikowi →
Cheer_NN, przyjazny ofierze, a nie napastnikowi → Ooh_NN, nieprzyjazny ofierze → Cheer_NN.

**Percepcja ciosu (Fix 809, `DoLogicalDamage` 0x100b4f50).** Wynik `AssessHit` 32 / 33 / 37 → `SendPerceptionDefeat`
(0x10032600); 35 / 36 / 38 → `SendPerceptionMurder`; reszta → `SendPerceptionFightSound(ofiara, None, reakcja)` (0x100322f0).
`SendPerceptionFightSound`: każda postać z `CanReceivePerceptionFrom(N, V, 1)`: AIMode 2 – gdy napastnik jest człowiekiem i
postawa N do V jest 1 → AIMode 0 i `AssessFightSound`, potem `CheerFight` (człowiek); inaczej `AssessFightSound(N, V, 0)`
(0x1002a510: zasięg 2000, 4000 w czasie rewolucji → WatchFight, Flee albo `AssessTarget` 8/12/16/3). Wszystko to wykonuje
interpreter, stany portu wykonują wynikowe `SetTask`.
Akcje portu: ruch odrzutu None → 0, Quick → 25, Stumble → 26, SitDown → 29; zbicie / parada → 24 przy sile ≥ 3, inaczej
**zgadywane** 21 przy sile 2 i 20 przy sile 1 (`CheerFight` traktuje je tak samo).
- `AssessDefeat` → `AssessTarget` 16 / 8, `StartSayDefeatComment` albo `ZS_Flee`.
- `StartSayDefeatComment`: los 10 > 7 → nic; inaczej StupidMotherFucker / NotBad / FriendLost / FriendWon (rodzaj 7).
- `StartSayAttackEnd` (0x10050cf0): z `ZS_Attack_End` (0x1001a610), gdy cel leży (8) albo nie żyje (9), rodzaj 3:
  Victory_NN, MonsterKilled, ThiefDown itd.

**`IsUpset` / `IsTemporaryFriendlyToPlayer`.** `IsTemporaryFriendlyToPlayer`: `LastFight` 5 i różnica czasu < 1,2
(`0x10107498`). `IsUpset`: `LastFight` 3, nieprzemieniony, `LastPlayerAR` 2–6 lub 8–10 z różnicą < 0,24 (`0x10107490`),
12 / 13 z różnicą < 1,2 (`0x101074a0`), 20 → tak.

**Strefy i broń (Fix 810, 811).**
- `ZS_ObserveWeapon`: AIMode 1, StandUp, SelectWeapon, `ZS_ObserveSuspect`.
- `ZS_Applaud` (0x1001f2c0): AIMode 1; puste ręce → nakładka `gEAction` 130 z tempem 0,9–1,1 (`0x101075a0` / `0x101075a8`);
  potem `ZS_ObserveSuspect`.
- `ZS_ObserveZonePlayer`: AIMode 1, WhyAreYouInHere (8), `ZS_ObserveSuspect`.
- `ZS_ReactToFootsteps`: AIMode 1, YouDisturbedMySlumber (4), StandUp, `ZS_ObserveSuspect` (z `OnSleep`, paczka rutyn).
- `ZS_GotoPlayerZone` (0x10030280): AIMode 1, StandUp, `_AI_Goto_Ext(bohater, bieg 2, do 1)`; na miejscu `AssessPlayerZone`
  (0x1002fca0) = 0 → `ZS_ObserveZonePlayer`.
- `OnReactToWeapon`: dystans > 1000 (`0x10107588`) → YesGetLost (9) i koniec; broń schowana → WiseMove (14) i koniec.
- `ZS_ReactToWeapon_End` (0x10021b40): `_AI_HoldInventoryItems(-1, -1)`, czekanie 200 ms, `ZS_ObserveSuspect`.

**Polecenia drużyny.** `SendPerceptionCmdAttack` / `CmdFollow`: członkowie drużyny gracza → `AssessCmdAttack` (cel w
skupieniu → `AssessTarget` 16) / `AssessCmdFollow` (pusta, zwraca 1, tak jak `AssessPlayer`). Żaden DLL nie woła po
nazwie `SendPerceptionCmdAttack`, `CmdFollow` ani `EnterZone` (tylko rejestracja); `Preach` woła `ZS_Preach_SVM` (paczka rutyn).

**Zgadywane w porcie.** Punkt widza najbliższy wolny w 3000 cm; `ZS_GotoPlayerZone` kończy dojście w 300 cm;
`CanEvade(2)` przyjęte jako prawda; tempo nakładki oklasków nieużyte; oklaski dla zwycięzcy-NPC i potem rutyna;
akcje parady 20 / 21; `HasSVMBlock` według próbek Cheer.

## Miasta, powstania, odmowy rozmowy (Fix 812–819)

`gEEnclaveStatus`: 0 Routine, 1 Attack, 2 Flee. Członek miasta: postać, której `gCNPC_PS Enclave` (GUID) wskazuje
encję z `gCEnclave_PS` (`PSEnclave::GetMembers`).

**`NotifyEnclave` (0x1005ef70)** – self: ten, kto działa (zabójca, napastnik, gracz); other: członek miasta; miasto =
`PSNpc::GetEnclave(other)`. Wołają: `Kill` (0x1001bc30, powód 0), `AssessTarget` (0x10031470: powód ataku 9
ReactToDamage → 3, 12 Enemy → 2), `_AI_Excuse` (1), `OnGameStartUp` (0x100ad180, 2: Ardea).

| Krok | Warunek |
|---|---|
| wyjście | brak miasta; miasto `Faring` i other `Orc_Scout_05/06`, `Orc_Warrior_12`; status miasta 2 |
| powód 1 | `KnownPlayerCrime` = 4 (Murder), dalej |
| powód 2 | `Raid` i status 0 i `GetPoliticalAttitude(other, miasto)` = 1, inaczej wyjście |
| powód 3 | self to gracz albo jego drużyna, status 0, postawa other do miasta 1 i `IsBoss(self)` (0x10010bd0), inaczej wyjście |
| powód 0 | zabójca z drużyny gracza i zabity wierny (postawa 1) i zabity nie `Montera_Orc_02..05` (0x1005eea0) → `CrimeCount[4]` + 1; dalej, gdy `KnownPlayerCrime` = 4 albo status ≠ 0, albo zabity to boss (`IsBoss`) przy nieukończonym `Beliar_Contact` |

Dla każdego członka (nie None, z `gCNPC_PS`):
- jego przywódca to gracz → wypada z drużyny (`SetPartyLeader` None, `TimeStampTransformed`, Waiting false, typ 0);
- przywódca gracza to on → gracz traci przywódcę, zadanie typu 7 Running → 6 Lost (spis zadań menedżera – w porcie brak), `FullStop`, `ContinueRoutine`;
- `Zuben` z przynależnością 0 → 5 (Ass) i typ 2;
- postawa do miasta (`GetPoliticalAttitude`): AIMode 6, 9, 8 i postawa 1 – tylko licznik wszystkich wiernych; inaczej
  lista: w zasięgu przetwarzania (`IsInProcessingRange`) postawa 1 → A, 4 → B; poza zasięgiem 1 → C, 4 → D; wierni z A i
  C liczą się też jako aktywni.

Nowy status: **aktywni × 5 < wszyscy wierni → 2**, inaczej 1 → `ChangeEnclaveStatus` (0x100602d0).

- **Status 1 i zmiana:**
  - A i B: `FullStop`, `ContinueRoutine`;
  - do 10 − |A| z C i do 10 − |B| z D (najbliżsi gracza): `FullStop`, `SetGroundBias` None, AniState 2, `StartGoto(gracz, 3)`.
- **Status 2 i zmiana:**
  - A: z przedmiotem misji (`IsMissionItem`, `gCItem_PS MissionItem`) przynależność 7, inaczej `FullStop`, `ContinueRoutine`, a przy mieście o przynależności 7 (nie `Nrd_BigMine`) przynależność 1;
  - B (poza AIMode 9 i 8): `FullStop`, cel = gracz, `ZS_RevolutionSuccess`;
  - C: z przedmiotem misji przynależność 7, inaczej `Kill`, poza (−220000, 101000, 101000) (0x10107404, 0x10107714), Species 40, AIMode 9, AniState 0x13, `MoveTo`, `Decay`;
  - D: `FullStop`, `ContinueRoutine`, a poza walką (AIMode ≠ 3) zwalnia miejsce (UseType 0x39…0x6b: `SetUser` None, `UserCount` − 1);
  - miasto o przynależności 7 (nie `Nrd_BigMine`) → 1.

**`ChangeEnclaveStatus` (0x100602d0)** – bez zmiany: 0. Status 2: `PSQuestManager::OnEnclaveStateChanged`,
`PoliticalCrimeCount` strony miasta + 1 (nie dla `Ardea`). Status 0: `PlayerFame` 100, `KnownPlayerCrime` 0,
`CrimeCount` i `SuspectComment` 0..4 na 0, Raid i Revolution false; członkowie o przynależności ≠ 7: przynależność
miasta, `LastPlayerAR`, `AttackReason`, `LastFightAgainstPlayer`, `LastPlayerCrime` 0, `LastFightComment` false,
`LastFightTimestamp` 0. Zawsze: `Status` = nowy, wynik 1.

**`ContinueRoutine` (skrypt 0x100a5ea0)** – `PSRoutine::ContinueRoutine` → `gCScriptRoutine_PS::AIContinueRoutine`
(Game.dll 0x10164400, `DetectDailyRoutineTask`): AIMode 9 → `ZS_Dead`; 8 → nic; inaczej `ResetAll` i miasto: status 1
i postawa 1 lub 4 → `ZS_RevolutionAttack`; status 2 i postawa 1 → `ZS_Flee`.

**Stany:**
- `ZS_RevolutionAttack` (0x10060bb0): AIMode 1, `_AI_StandUp`, `_AI_SelectWeapon`, wywołanie zwrotne `OnRevolutionAttack`, przy punkcie z UseType 0x6c `_AI_Goto_Ext`, potem `_Loop` (0x10061140, pusty).
- `OnRevolutionAttack` (0x10061090): cel z `FUN_1000a070` (najbliższy z `GetAttitude` 4–5; 2500 cm 0x10107710, 500 cm 0x10107420, 2000 cm 0x10107480) → `AssessTarget(cel, 19 Revolution)`.
- **`FUN_1000a070` (Fix 1150)** – nowy cel:
  - `Waiting` → None. Już walczy (`AIMode` 3, `CombatState` 1) i cel nadal ma sens (np. walczy z nim, < 500 cm) → None (zostaje przy swoim).
  - Kandydaci: `GetNPCs` posortowani według odległości (`SortEntityListByDistanceTo`). Pomijani: on sam, `AIMode` 6/8/9, `Waiting`, pływający i nurkujący. Przegląd kończy się na 2500 cm.
  - Wróg: `GetAttitude(self, kandydat)` 4–5.
  - Poza drużyną gracza, walka wręcz: wróg, który atakuje jego, z `IsFreeLOS` (on → wróg) – od razu. Inaczej najbliższy wróg < 2000 cm z `IsFreeLOS` (wróg → on). Inaczej None.
  - W drużynie gracza (przywódca = gracz), gdy nie walczy: wróg w walce (`AIMode` 3) z postawą 4–5 do gracza, który atakuje gracza (najpierw rodzaj broni `FUN_10003240` 2/3, potem inne). Dalej cel z `PSFocus` gracza (gdy gracz jest w trybie walki), a na końcu wróg, który atakuje jego.
  - Strzelec (`FUN_10003240` == 1, poza drużyną, gdy nie walczy): wróg z największym `FUN_10008b30` – nieprzeniesione.
- **Port (Fix 1150):** obrońcy napadu (Hamlar, towarzysze) wybierają cel według powyższego; „wróg” to druga drużyna walki portu.
  Przydziały orków z Fix 450 (najmniej przydzielonych, zmiana po 3 s bez postępu) usunięte. Log:
  `fight: <postać> FUN_1000a070 (OnRevolutionAttack, …): <cel> - <powód>, N foes within 2500 cm`.
- **Fix 1151:** usunięta nasza ochrona towarzyszy i pokojowych ludzi przed ostatnim ciosem orka (Fix 450). `IsDeadlyDamage`
  takiego przypadku nie ma. Decydują `CanBeKilled` (Friend przy poziomie bohatera < 3) i postawy, a z DLL – jej odpowiedź.
- **`SetAttackReason` (0x100371c0, Fix 1152):**
  - Gdy walczy (`AIMode` 3) z tym samym celem i ma wyższy `AttackReason` niż nowy, zostaje przy nim (wynik 0).
  - Inaczej `AttackReason` = nowy, a gdy celem jest gracz, także `LastPlayerAR` (wynik 1).
  - Port stosuje to do własnych powodów (kradzież przy skrzyni 5, przełamana brama 10). Log: `SetAttackReason <postać> N (…): kept M` / `… set`.
- **`OnFollowPlayer`, tłum (Fix 1153):** gdy członek tłumu odchodzi, port pisze w logu `OnFollowPlayer: <postać> (MobEnabled) N cm from Fireclan > 62000 …`.
- **`GeneratePickpocketInventory` (0x1003e1d0, Fix 1154):**
  - Każdy zabrany stos: `PSInfoManager::Give` (osoba → gracz) i `AddEnclaveTheftCount(gracz, osoba, 1)`.
  - Do tego `SetCrimeCount(Theft) + 1` w samym `PickPocket`.
  - `gCInfo_PS::Give` (Game.dll 0x101c6820): złoto od gracza `GO_GoldGiven` (ton 2), do gracza `GO_GoldTaken` (3). Inny przedmiot: [ilość > 1] `FO_<szablon>` + `GO_ItemGiven` (2) / `GO_ItemTaken` (3). Między innymi postaciami bez komunikatu.
- `ZS_RevolutionSuccess` (0x100611e0): AIMode 1, `ResetAll`, `ResetInteraction`, `RemoveNonCombatItems`, `SetAlignmentTarget(gracz)`, `_AI_StandUp`, `_AI_HoldInventoryItems(-1,-1)`, `ZS_Applaud`.
- `HandleMusicSituation` (0x100b4070): członek w 3000 cm (0x10107648 = 9 000 000 w kwadracie) z miasta w statusie 1 → `Music::TriggerRevolution`; status 2 bez `MusicPlayed` → `MusicPlayed` = true i zwycięstwo.

**Zadania (Game.dll):**
- `gCQuestManager_PS::OnEnclaveStateChanged` (0x1015edc0) → `gCQuest_PS::OnEnclaveStateChanged` (0x10159710): typ 10 FreeEnclave (bez `DeliveryEntities`: „QuestType FreeEnclave requires 1 delivery entity”); `DeliveryCounter[i]` + 1, gdy `DeliveryEntities[i]` to nazwa miasta; potem `CheckDeliveryEntitiesStatus`.
- `CheckDeliveryEntitiesStatus` (0x10156bb0): status Open, Running albo Lost (typ 13 tylko Running), typ ≤ 13; tablica skoków 0x10156c50 / 0x10156c58: typ 9 nic, reszta – wszystkie liczniki ≥ `DeliveryAmounts` → `SetStatus` 2 Success (typ 12: 7 Won).

**`AssessTalk` (0x10030d50)** – gracz i postać (nie zamrożona):
1. postać ma informację, a nikt nie walczy → obaj `ZS_Talk`;
2. `HasCrimeRefuse` (0x100bd1e0: typ Personal i `LastPlayerCrime` ≠ 0) → `StartSayCrimeRefuse` (0x100524c0): po kradzieży (3) DontStealAnything / TheftRefuse / GetLost, inaczej LeaveMeAlone / AngryRefuse / GetLost (licznik 0x10118a84 0→1→2→0);
3. strefa punktu pracy z `GetZoneAttitudeToPlayer` 3 i właścicielem, do którego postać ma postawę 1 → `StartSayZoneRefuse` (0x10052640): `SecurityLevel` 3 – NoFriendOfORC/NRD/REB/MID/ASS/NOM według przynależności właściciela (inaczej No), inaczej NoFriendOfEnclave, potem DontDisturbMe, GetLost;
4. AIMode nie 3/4/5, nieprzemieniona, gracz nie spada, nie pływa → z informacją `ZS_Talk` (także drużyna gracza w polu widzenia), bez niej `StartSayRefuseTalk`.

**W porcie:**
- `World::readEnclaveGuids`: GUID → encja miasta (`findEntities` w plikach z `gCEnclave_PS`), `npcEnclave`, `enclaveMembers`, `enclavePosition`.
- Interpreter (`src/gamedll.cpp`): powyższe funkcje silnika, `ContinueRoutine` z początkiem skryptu 0x100a5ea0 (postawa liczona przez `GetPoliticalAttitude` z DLL).
- `Viewer::notifyEnclave`: po klatce walki (kolejka śmierci `World::takeKilled` i `notifyQueue`). `Viewer::enclaveStateChanged`, `checkDeliveryStatus`, `AssessTalk` w `talkBegin`.
- Bitwy portu: `World::enclaveStatusChanged` (status 1 – bitwa trwa, 2/0 – koniec), `npcRevolutionAttack` (strona po postawie).
- Ślady w logu: `enclave members:`, `enclave: NotifyEnclave …`, `enclave: <miasto> Status a -> b`, `ZS_RevolutionAttack`, `ZS_RevolutionSuccess`, `taken out of the world`, `OnEnclaveStateChanged`, `CheckDeliveryEntitiesStatus`, `talk: AssessTalk`.
- Zgadywane – patrz `DoIT.md` („Miasta i powstania”).

## Rutyny dnia: stany `ZS_*` z DLL (Fix 820–827)

Kod: `src/routine.cpp` (`World::routineStep` / `routineDispatch`), wołany z `planDay`, gdy NPC stoi u celu
rutyny (`walk==2`). Zastępuje nasze ruchy z `planDay` i losowe siadanie z `idleLife`.

### Punkty interakcji

- Punkty miast: `gCInteraction_PS` z `UseType` 57–109. Pominięte: 87 (bez znaczenia w rutynach), 101 i 108 (punkt
  ataku). Duplikaty jednego typu w promieniu 20 cm są łączone. W logu: `seats of …, interaction points N`.
- `FUN_10007c90` buduje tablicę (`DAT_10118acc`, krok 0xa8 na typ użycia): najbliższy wolny (`IsFreeDestination`)
  punkt każdego typu. Gdy cel ma `AnchorPoint`, szuka wśród punktów tej kotwicy; bez kotwicy szuka w tej samej
  strefie, w promieniu `DAT_10107588` = **1000 cm** od celu.
- `FUN_1000cce0` / `FUN_10008090` dodają punkt do listy losowania, `FUN_10008190` zwraca wpis tablicy.
- `FUN_10008490`: k-ty najbliższy wolny punkt tego samego typu (rolnik, stolarz, zamiatanie).
- Port (Fix 886) odczytuje GUID `AnchorPoint` celu i punktów interakcji. Przy kotwicy filtruje po tym GUID i szuka
  w całej jej grupie; bez kotwicy pozostaje przybliżenie strefy: promień 1000 cm i różnica wysokości do 300 cm.
  `gCAnchor_PS` jako punkt docelowy, pojemność `MaxUsers`/`UserCount` i kolejność patrolu nie są jeszcze przeniesione.

### Czasy

| funkcja | czas |
|---|---|
| `FUN_100076b0` (długi) | (rnd(3)+2)·60 s = 120–240 s |
| `FUN_10007690` (średni) | rnd(31)+30 s = 30–60 s |
| przerwa | rnd(11)+10 s = 10–20 s |
| tryb testowy (`DAT_10118aaa`) | wszystkie 10 s |

- `_AI_Action` (0x100375d0) powtarza akcję do upływu `StateTime`.
- `_AI_Enjoy`: `_AI_HoldItems("", przedmiot)` (prawa ręka), potem `_AI_EnjoyItems` (`GetAni` Use 63, fazy 4 i 6).
- Przedmiot (`FUN_1000b010`):
  - ork, rnd(4): FakeWine / Meat / FakeCup_Gold / FakeOrcPipe;
  - niewolnik (`gEPoliticalAlignment` 8), rnd(4): FakeRice / FakeBread / FakeCup_Clay / FakeJoint;
  - inny człowiek, rnd(9): FakeWine, FakeRice, FakeJoint, FakeCup_Silver, FakeJoint, Meat, FakeApple, FakeBread,
    FakeJoint;
  - w pozostałych przypadkach Meat.

### Wybór stanu (`SelectRoutineTask`)

- Człowiek, według `gEUseType` celu:

  | typ użycia | stan |
  |---|---|
  | 57/58 | Smith |
  | 59 | Grind |
  | 60 | Cook |
  | 61 | Barbecue |
  | 62 | Alchemy |
  | 63/64 | Study |
  | 65/66 | CarryStones |
  | 67–69 | Digger |
  | 70 | Farmer |
  | 71/72 | Woodwork |
  | 73 | Lumberjack |
  | 74/75 | Sleep |
  | 76–78 | SlaveBabe |
  | 79–81 | Boss |
  | 82 | Bard |
  | 92 | Preach |
  | 95 | Guard |
  | 96 | Trader |
  | 107 | Pray |
  | reszta | HangAround |

- Ork: tylko 57–64, 74/75, 79–81, 92, 95, 96 i 107, plus 98/100/102 → OrcParty.

### Stany

- **ZS_HangAround:**
  - kandydaci: (człowiek) 83 i 85, potem 84, 90, 89, 94; przy pierwszym wejściu też 91;
  - wybór:
    - 83 → Stool;
    - 84 → Bench;
    - 85 → Waterpipe;
    - 89 → FryMeat (rnd(2)==0, człowiek), inaczej SitGround;
    - 90 → SitGround;
    - reszta → Stand;
  - brak kandydata → punkt celu: brak punktu → Stand, wolny → idzie, zajęty → DoNothing 200 ms i `ContinueRoutine`;
  - 91 → szukanie partnera (`FUN_10009790`). Rozmowa prowadzącego kończy się po `StateTime` > `0x10107668` = **120 s**.
- **ZS_Break:**
  - lista: 83×2 (człowiek), 84×2, 90, 94×2, 105, 106, 86×2; pusta → `ContinueRoutine`;
  - Stool, Bench i SitGround: `AniState` 80 / 81 / 79 i `_AI_Enjoy(It_Joint)`, 10–20 s;
  - Stand: `_AI_Enjoy(It_Joint)`;
  - Pee: akcja 124, 10 s;
  - Chest: Kneel 78 i akcja 99, 10–20 s;
  - WaterBarrel: akcja 91, 10–20 s.
- **HaveABreak** (0x1008c390): punkt celu z kotwicą → `ContinueRoutine`, inaczej `ZS_Break`. Port pomija przerwę,
  gdy odczytał kotwicę celu. Wołają go Barbecue, Bard,
  Cook, Grind, Lumberjack, Digger (PickOre, PickGround, DigGround) i Woodwork_SawLog.
- **ZS_Smith:** `TaskPosition`++ przy każdym wejściu:
  1. Forge (89, 30–60 s);
  2. Anvil (87, 120–240 s);
  3. Forge;
  4. Anvil;
  5. WaterBarrel Cool (90, 10 s), potem `ContinueRoutine`.

  Brak kowadła → `ZS_Idiot`. Przedmioty `It_Sword` i `It_Hammer_Smith`.
- **Study:** 64×2, 63 → Bookstand (96, 120–240 s) albo Bookshelf (120, 30–60 s).
- **Trader:** 96×3, 64, 63, 106, (człowiek) 76:
  - Stand: rnd(2)<1 → 120, inaczej 119; 120–240 s;
  - Bookstand: 96, 30–60 s;
  - Bookshelf: 120, 30–60 s;
  - Chest: 78 i 99, 10–20 s;
  - SweepFloor: miotła, 109, 30–60 s.
- **Alchemy:** 62×2, 64, 60 → mikstura 95 / pulpit 96 / chochla 93; każde 30–60 s.
- **Woodwork:**
  - 72 SawLog: piła, 106, 120–240 s, potem przerwa;
  - 71 Repair: młotek, 105, 30–60 s w 3 punktach.
- **SlaveBabe:**
  - 76 SweepFloor: 3 punkty;
  - 77 Dance: 114, 120–240 s;
  - 78 FanBoss: wachlarz, 113, 120–240 s.

  Dance i FanBoss wracają do stanu nadrzędnego.
- **OrcParty:**
  - 100 Drum: 85, 120–240 s, pałki;
  - 98 OrcDance: 114, 120–240 s;
  - 102 Boulder: `AniState` 110, potem 111, potem 112, potem StandUp;
  - 93 Spectator: 119, 30–60 s.
- **Boss:**
  - 80 Throne: 82 i `_AI_Enjoy`, 120–240 s;
  - 79 Stand;
  - 81 Pace: Think 123 przez 5 s, potem następny punkt, aż do 120–240 s.
- **Sleep:**
  - 74/75: bliższy punkt, `AniState` 83 / 84;
  - `Sleep_Loop` co `0x101074f0` = **60 s**: gdy `GetRoutineTime` ≠ 0 → SVM `Awake` i `ContinueRoutine`.
- **Digger**, według typu użycia celu:
  - 67: kilof, 98, 120–240 s, potem przerwa;
  - 68: kilof, 103, 120–240 s, potem przerwa;
  - 69: łopata, 104, 120–240 s, potem przerwa;
  - 86: beczka, 91, 30–60 s.
- **Farmer:** rnd(2) → RakeField (grabie, 108) albo FieldWork (116), po 30–60 s w 3 punktach.
- **Grind, Cook, Bard, Lumberjack, Barbecue:**
  - Grind: 92, miecz;
  - Cook: 93, chochla;
  - Bard: 63, lutnia;
  - Lumberjack: 107, siekiera;

  te cztery trwają 120–240 s, potem przerwa. Barbecue: 94, 30–60 s, potem przerwa.
- **Pray_Shrine:** Kneel 78, czekanie 10 s.
- **Preach:**
  - `HasSVMBlock("Speech")` → `Preach_SVM`, inaczej `AutoPreach` (120 przez 120–240 s);
  - `Preach_SVM`: `SendPerceptionPreach(1)` przed Speech_00, Speech_05 i Speech_08, `SendPerceptionPreach(0)` po
    Speech_09, potem `ContinueRoutine`;
  - `SendPerceptionPreach`: wolne punkty Listener (97) dostają NPC, którzy spełniają wszystkie warunki:
    - `AIMode` 0;
    - nie są w `ZS_Listen`;
    - nie są strażnikami bram;
    - nie są niewolnikami.

    Ci przechodzą w `ZS_Listen`. Z argumentem 0 słuchacze dostają `ContinueRoutine`;
  - `Listen_Loop`: rnd(100)<50 → 120, inaczej 119, 30–60 s, w kółko.
- **ZS_Idiot:** `_AI_Enjoy(It_Carrot)` 10–20 s, potem `ContinueRoutine`. **ZS_Deadlock:** to samo bez `ContinueRoutine`.
- **OnSleep:** budzi śpiącego, gdy spełnione są wszystkie warunki:
  - `FUN_1000e3b0` ≠ 1;
  - jest wolna linia wzroku;
  - odległość ≤ 1000;
  - `FUN_10009100`: bohater nie jest w `AniState` 4/3 i nie stoi (`IsStanding`);
  - strefa:
    - bohater w strefie SI typu 1 → tylko gdy śpiący jest w tej samej strefie;
    - inaczej odległość ≤ `0x10107420` = **500**.

  Pobudka: `FullStop`, cel = bohater, `ZS_ReactToFootsteps` (`AIMode` 1, SVM `YouDisturbedMySlumber`).
- **EndGoto:**
  - `GotoStatus` 6 → `ZS_WaitForFreeDestination`: co 1 s; gdy bohater jest dalej niż `0x10107560` = **150 cm** od celu
    → `ContinueRoutine`;
  - status 15 → `ZS_Deadlock`.
- **NavEval:** kończy się po `0x101073f4` = **5 s** bez celu.

### Zgadywane w porcie

- Kotwic (`gCAnchor_PS`) nie czytamy:
  - szukanie zawsze w promieniu 1000 cm;
  - `HaveABreak` zawsze daje przerwę.
- Pas wysokości punktów ± 300 cm.
- „Bohater na punkcie” = 60 cm.
- Fix 950: punkt nieosiągnięty po obchodzeniu przeszkód (`planDay`) traktujemy jak `GotoStatus` 15 → `ZS_Deadlock`
  (marchewka 10–20 s w kółko do następnego celu); znaczenia statusów `sAIGotoInstr` nie odczytano.
- Zasięg `SendPerceptionPreach` 2000 cm; strażnik bramy = NPC z punktem straży.
- Długość faz głazu orków = długość ruchu albo 3 s.
- `_AI_EnjoyItems`: port (Fix 1328) gra przy ognisku `use_begin`, `use_loop`, `use_end` z rzeczą co 2–6 s (przerwa nasza); od Fix 1332 także w rutynach dnia (`ZS_HangAround_Stool/_Bench/_SitGround/_Stand`, `ZS_Boss_Throne`, `ZS_Break_*`, `ZS_Idiot`). Ruch według pozycji i `gEUseType` przedmiotu: `Hero_<SitGround|SitStool|SitBench|SitThrone|Stand>_None_<Bowl|Bread|Cup|Fruit|Meat|Potion|Smoke>_P0_<Ambient_Loop|Use_Begin|Use_End|HoldRight_Begin|HoldRight_End>`. Wejście i wyjście z czynności jak u bohatera: `_P0_<słowo>_Begin`, na końcu `_P0_<słowo>_End` albo `Hero_<słowo>_…_P0_Stand_Begin` (wstawanie); wybór pliku przy kilku wariantach nasz.
- `HasSVMBlock("Speech")` według próbek `svm_<głos>_speech*`.
- „Strefa SI typu 1” = dom prywatny bohatera.
- Akcja 122 Ambient = zwykłe stanie.

### Nieprzeniesione

- Guard_Loop: broń z szablonu `FUN_1000b120` i akcja 122, 120–240 s.
- FollowNPC, Talk_Loop, Lee_Teleport, Guide i TravelToDestination_Loop, HandleControlledReturnHome, CanThreaten i
  CanEatGround (w rutynach).
- `ZS_HangAround_Pee` i `SlaveBabe_CleanFloor` są w DLL, ale dyspozytory ich nie wołają.

## Najazd na Ardeę, powalony bohater, pojedynki (Fix 828–831)

- **Dlaczego orkowie najazdu giną.** `IsDeadlyDamage` (0x1002db80) przy broni w ręce: prawda, gdy `GetAttitude(trafiony, gracz)` daje 4 lub 6 albo `GetAttitude(gracz, trafiony)` daje 4. Dla orka najazdu wrogość daje `GetRevolutionAttitude` (0x1000ea50, drugi jest graczem):
  - status miasta 1 i ork wierny miastu (postawa 1) → 4;
  - status 0 i Raid albo Revolution → 3 (Angry), czyli bez śmierci.

  Status 1 daje `NotifyEnclave` z `OnGameStartUp` (powód 2: Raid, status 0, `GetPoliticalAttitude(herszt, miasto)` = 1).
- **Członkowie spoza plików miast:** GUID `Enclave` szukany we wszystkich plikach `.lrentdat`, encja nazwana jak miasto (`World::readEnclaveGuids`). Od Fix 840 dotyczy to każdego nieznalezionego GUID-u, także postaci z miastem sektora (orkowie najazdu mieli „Vangard”).
- **`IsDeadlyDamage` 0x1002db80** (self = trafiony, other = broń): `FUN_1002da00` (`Immortal` → 0; gracz lub typ Friend 3 na łatwym / normalnym poziomie przy poziomie gracza < 3 i bez przemiany → 0), potem `FUN_10010bd0` (enklawa i typ Political 2 → od razu 1), potem Xardas → 1, w końcu postawy (4 / 6 → 1, inaczej 0).
- **`ZS_SitKnockDown_Loop` (0x10023950).** Gracz: pierwsza akcja z kolejki poleceń gracza (0x10118d54, liczba 0x10118d58): 0x1e → `ZS_SitKnockDown_GetUpAttack`, 0x1f → `GetUpParade`, inaczej siedzi dalej. NPC: według akcji ciosu (2, 0xb, 0xe → parada, inaczej atak).
- **Polecenie `Attack` z rozmów** (`IS_Running_ProcessInfo` 0x100b7f10, napisy 0x10106fd8…): `GetID1` Duel → 0x11, Enemy → 0xc, Guard → `GetGuardAttackReason` (0x1003d050), ReactToWeapon → 6, Revolution → 0x13 (przy bossie też `NotifyEnclave` z powodem 1), inaczej 0x14; potem `AssessTarget(Entity1, Entity2, powód)`.

### Miasto herszta, koniec walki po ogłuszeniu (Fix 862–864)

- **Własny GUID encji** (`Engine.dll` `eCEntity::ReadV63` 0x10225840): `u16` wersja `eCEntity` (31…0x53), `eCNode::Read`
  (`u16` 1, `bCPropertyID`: GUID + 4 bajty), flagi (`Enable`, `EnableRendering`, `DisableProcessing`, 2 × bool, bool gdy
  wersja < 0x3f, picking, kolizja, bool, `float` alfa, `u16`, `u8`, `Lock`, bool gdy wersja > 0x39, bool gdy ≥ 0x28),
  nazwa (`u16`), potem dwie macierze. Przy wersji 0x53 macierze zaczynają się 40 bajtów za początkiem GUID.
  `g3::findEntities` rozpoznaje ten wzór i przypisuje GUID encji za nim (`GuidEntity::own`). Dzięki temu
  `PSNpc::GetEnclave(Ardea_Orkboss)` = Ardea i `NotifyEnclave(…, 2)` z `OnGameStartUp` ustawia status 1.
- **`Defeat` (0x10027510)** na końcu: `AttackReason` pokonanego = 0 (wcześniej AIMode 8, `LastFightAgainstPlayer`,
  `CombatState` 0).
- **`ZS_Unconscious_End` (0x10027360):** AIMode 1, kolizja grupa 4, okrzyk (`NextTimeYoureInForIt` / `OhMyHead`),
  `SetCurrentTarget None`, `SetAlternativeTarget`, `ZS_FetchWeapon`.
- **`ZS_FetchWeapon` (0x1001fe70):** AIMode 1, `_AI_StandUp`, `_AI_Goto_Ext` do broni (gdy jest i niedaleko,
  `DAT_10107480`), `RansackWeapon`, `_AI_TakeItem`, na końcu `ContinueRoutine`. Walka się kończy; port wywołuje
  `npcCalm` po skończeniu ruchu wstawania (członków drużyny pomija – ich rutyną jest chodzenie za bohaterem).

## Interakcje bohatera `PS_Interact_*` (Fix 832–839)

Źródło: `Script_Game.dll` (dekompilacja Ghidry), `Game.dll` (`gCDoor_PS`, `gCMover_PS`, `gCInventory_PS`),
`Engine.dll` (`UpdateFrameEffects`).

### Wejście: `PS_Interact` 0x1006da40

- Wrogowie przy bohaterze: `HUD_NotDuringBattle` + `StartSayDoesntWork`, `ContinueRoutine`.
- Drzwi (0x65) i skrzynia (0x6a): `CanOpen` 0x1006cfe0 – ta sama logika zamka (klucz, wytrych, `_AI_Unlock`).
  `PSDoor::IsOpen` → `ContinueRoutine` (otwartych drzwi bohater nie używa).
- Skarb pirata (0x57): `IsGeneratedPlunder` i 0 stosów → `StartSayNothingToGet`; bez `It_Shovel` →
  `HUD_MissingItem_Interact` + `FO_It_Shovel`.
- Potem `SetAlignmentTarget None`, czekanie na koniec ruchu, `StopMovement`, lokalny callback `OnInteract_Loop`,
  `_AI_Goto_Ext` do punktu (`gCNavOffset_PS`), kamera 5, AIMode 6 i stan według `gEUseType`: 57 Anvil, 59 GrindStone,
  60 Cauldron, 61 Barbecue, 62 Alchemy, 64 Bookstand, 67 PickOre, 72 SawLog, 74 SleepBed, 80 SitThrone, 83 SitStool,
  84 SitBench, 85 UseWaterpipe, 86 DrinkWaterBarrel, 87 PirateTreasure, 88 Campfire, 99 Stoneplate, 100 OrcDrum,
  101 Door, 102 TiltOrcBoulder, 106 Chest, 107 Shrine, 116 Talk; inne → `ContinueRoutine`.

### `gEAction` / `gEPhase` (kolejność nazw w `Game.dll`, None = 0)

- `gEAction`:
  - 63 Use, 73 Fry, 78 Kneel, 79 SitGround, 80 SitStool, 81 SitBench, 82 SitThrone;
  - 85 OrcDrum, 86 Waterpipe, 87 Anvil, 88 OrcAnvil, 89 Forge, 92 GrindStone, 93 Cauldron, 95 Alchemy;
  - 99 OpenChest, 100 Lockpick, 101 OpenDoor, 102 ExitInteract, 104 DigGround;
  - 110 / 111 / 112 Tilt / Hold / LiftOrcBoulder, 122 Ambient, 129+ QuickUse0…
- `gEPhase` (tabela 0x103f7808): 0 Raise, 1 Hit, 2 Aim, 3 Recover, 4 Begin, 5 Loop, 6 End, 7 Full, 8 Walk, 9 Run,
  10 Sprint, 11 Far, 12 Stand, 13 StrafeL, 14 StrafeR, 15 Turn90, 16 Ambient, 17 Proud.

### Pętle i wyjście

- **`OnInteract_Loop` 0x10070080 / `PS_Interact_WaitForExit` 0x1006f760:** pierwsze polecenie gracza (lista
  `DAT_10118d54`) równe 0x66 ExitInteract → `FUN_100079a0`, `FullStop`, `PS_Interact_End`. W porcie ExitInteract to
  przycisk akcji.
- **`OnInteract_HUD_Loop` 0x10070150** (akcje 73 / 87 / 92 / 93 / 95): gdy nie jest otwarta żadna strona GUI →
  `FUN_1000c150`, `FUN_10007a00`, `FullStop`, `PS_Interact_End`.
- **`PS_Interact_Loop` 0x1006fde0:** każdy przebieg gra `GetAni(akcja, rnd(100) < 10 ? Ambient (16) : Loop (5))`.
- **`PS_Interact_End` 0x1006f880:**
  - `EnableCollisionWith(cel)`, `ChangeAction`;
  - `HoldInventoryItems -1 -1` (chyba że `FUN_10002dd0` == 2);
  - `MergeStacks`, `_AI_StandUp`, `ContinueRoutine`;
  - `DAT_10118b42` (stan klawisza skradania zapisany przez `OnPlayerSneak` 0x10063a00, zerowany w `OnInit` 0x100ad820):
    ustawiony → `ContinueRoutine` i akcja 0x4d Sneak (`FUN_10007940`), znów skradanie; wyczyszczony → `FUN_10001e20(0)`
    (skradanie wyłączone) i `ContinueRoutine`. Port: stan klawisza = przełącznik przycisku chodu (Fix 1163).

### Drzwi (Fix 832)

- **`PS_Interact_Door` 0x10070970:** `_AI_Unlock`, potem `GetAni(OpenDoor 0x65, Begin)`, potem
  `IsOpen ? Close(false) : Open(false)` i `eff_ani_door_open_01`. Dalej `GetAni(0x65, End)`, `UseFunc` jako zdarzenie gry
  (tylko gracz) i `PS_Interact_End`.
- **`gCDoor_PS`** dziedziczy po `gCMover_PS`:
  - `PSDoor::Open` / `Close` wołają vtable +0x16c / +0x170;
  - `IsOpen` czyta +0x118 == 0 (`gEDoorStatus`: 0 otwarte, 1 zamknięte).
- **`gCMover_PS::Open` 0x101a7780** gra `OpenAni` (+0x104), **`Close` 0x101a7a70** gra `CloseAni` (+0x108):
  - kierunek jest w +0x10c, `CreatePhysicsController` (kolizja idzie za animacją);
  - `gEMoverState`: 0 OPEN, 1 OPENING, 2 CLOSED, 3 CLOSING;
  - pusta nazwa animacji: nic się nie dzieje; brak ruchu: ostrzeżenie „C: could not trigger mover %s: animation %s not found”.
- **Drzwi a nawigacja i NPC (Fix 1161):**
  - Skrypty (`Script_Game.dll`) nie mają otwierania drzwi przez NPC: `PSDoor::Open` / `Close` tylko w
    `PS_Interact_Door` (bohater), `OpenDoor` (IS 17) i `PSMover::Toggle` telekinezy.
  - `gCDoor_PS::OnPropertySetAdded` → `gCNavigationAdmin::RegisterDoorPS` (0x1011e620, lista +0x20/+0x24).
    `CompileNavigationScene` (0x1011ed90): środek pudełka drzwi (x, z pudełka, y encji) → `GetZone`; gdy to ścieżka,
    zapisana w `gCDoor_PS` +0x120 (`NavPathEntityProxy`), inaczej próby w siatce punktów pudełka, bez ścieżki –
    „Critical Door” w raporcie.
  - `gCNavigationAdmin::Process` (0x10120720), co klatkę przed `CallTheNextOnProcessRoutine`: ścieżka drzwi
    `gCNavPath_PS` +0xb8 (`OpenStatus`, `SetOpenStatus` 0x10112950) = `Status` drzwi (+0x118) != 1. `Invalidate` /
    `GameReset` ścieżki dają 1.
  - `FindWay` (0x1012efc0): start albo cel na ścieżce z `OpenStatus` 0 → „Failed way detection (closed door)”,
    `GotoStatus` 10 albo 14 – chyba że cel nawigacji (+0x150) ma `gCDoor_PS` (0x46). Wewnętrzne `FindWay`
    (0x10131090) pomija ścieżki z `OpenStatus` 0.
  - `gCDoor_PS::OnNotifyPropertyValueChangedExitEx` (0x100cc020): `Status` ustawia `MoverState` (0 → 0 OPEN, inaczej
    2 CLOSED); zmiana `MoverState` włącza kolizję szkieletu tylko w stanie 2 CLOSED (wywołanie z edytora/właściwości).
- **Wyzwalacz drzwi (`eCTrigger_PS`, Engine.dll; Fix 1161):**
  - `OnTouch` (0x1007da90) tylko z `ReactToTouch` (+0x24) → `ActivateTrigger(…, 3)` (0x1007d0f0); `OnUntouch` (0x1007dab0)
    → `DeactivateTrigger(…, 4)` (0x1007d6e0, wymaga `IsEnabled` +0x1c i `SendUntrigger` +0x22). `OnTrigger` – zdarzenie 1
    (`ReactToTrigger` +0x23), `OnIntersect` – 5 (+0x26).
  - `CanBeActivatedNow` (0x1007ce70): `IsEnabled`, `MaxActivationCount` (+0x1e) różne od 0, brak opóźnienia
    (+0x18 == -1), czas `RetriggerWaitSec` (+0x48 → +0xbc) minął, `MaxCountPerEntity` (+0x20), dla kształtu kolizji
    grupa i `RecognizesShapeGroup`; rozpoznanie: `RecognizesObjects` +0x30 (typ 0), `RecognizesPlayers` +0x31 (1),
    `RecognizesNPCs` +0x32 (2), inaczej tylko nazwa (`RecognizesEntityName` +0x2c).
  - `ActivateTrigger`: `FireDelaySec` (+0x44) > 0 – odłożone; `MaxActivationCount` − 1 (gdy nie −1), następny czas =
    teraz + `RetriggerWaitSec`, potem `TriggerTarget` (vtable +0x160).
  - `gCMover_PS::PostInitializeProperties` (0x101a7500): `ReactToTouch` 0, `ReactToTrigger` 1, `MoverState` 2,
    `MoverTouchBehavior` 0, +0x10c 0, `IgnoreOpenTouches` (+0x10d) 1, `ForceAlwaysVisible` (+0x10e) 1.
  - `gCMover_PS::TriggerTarget` (0x101a6ff0): najpierw `gCTouchDamage_PS::TriggerTarget` (gdy +0xe9 == 0). Zdarzenie 3
    (dotyk): `MoverTouchBehavior` (+0x100) != 0 i (`IgnoreOpenTouches` != 1 albo stan CLOSED/CLOSING): 1 – OPEN/OPENING
    → `Close`, CLOSED/CLOSING → `Open`; 2 – licznik dotyków +0x110 + 1 i prędkość ruchu 0. Inne zdarzenie → vtable +0x17c.
  - `gCMover_PS::UntriggerTarget` (0x101a7180): zdarzenie 4 i `MoverTouchBehavior` 2 – licznik − 1, przy 0 prędkość 1;
    inaczej `MoverBehavior` (+0xf8) 2 i OPEN/OPENING → `Close` (pusty `CloseAni` → vtable +0x178).
  - `gCMover_PS::Toggle` (0x101a7130): `MoverBehavior` 0/1 – OPEN/OPENING → `Close`, CLOSED/CLOSING → `Open`; 2 – tylko
    `Open` z CLOSED/CLOSING.
  - `gCMover_PS::OnProcess` (0x101a7240): koniec ruchu (prędkość 0) w OPENING/CLOSING ustawia stan i `SetIsOpen`
    (vtable +0x174), `gCDoor_PS::SetIsOpen` (0x100cbf80) zapisuje `Status` (0 otwarte, 1 zamknięte).
  - Port: dotyk = krok NPC zablokowany promieniem trafiającym w pudełko modelu drzwi (± 15 cm, zgadywane); koniec
    dotyku – NPC dalej niż jego promień + 15 cm od pudełka. Log `door …: touched by …`, `… off it …`.
- Port: `OpenAni` / `CloseAni` / `MoverState` / `Status` są czytane z encji. Model drzwi jest skórowany jak wieko skrzyni,
  a na końcu zapisany w ostatniej pozie (rysowanie i kolizja). Stan drzwi jest w zapisie (`door.<id>`: 1 otwarte,
  2 zamknięte, 4 otwarty zamek).

### Siedziska, fajka, ognisko, stanowiska (Fix 833–835, 838)

- **SitThrone 0x100745d0 / SitStool 0x100749e0 / SitBench 0x10074df0:** `_AI_HoldInventoryItems -1 -1`,
  `_AI_AniStateAction` 0x52 / 0x50 / 0x51, `UseFunc` jako zdarzenie, potem `PS_Interact_WaitForExit`.
- **UseWaterpipe 0x10075200:** ręce puste, AniState 0x4f SitGround, `ChangeAction` 0x56, `UseFunc`, potem `PS_Interact_Loop`.
- **Campfire 0x10075760:** ręce puste, AniState 0x4f, `AssureItems(It_Stick,0,1)`, `AssureItems(It_Meat,0,1)`,
  `HoldStacks`, `ChangeAction` Fry, `UseFunc`, `GUI2::OpenFry`, potem `PS_Interact_Loop`.
  - **`OnPlayerFryStack` 0x1006a740** (stos, ilość): It_Meatbug_Raw → It_Meatbug_Fried, It_Meat_Raw → It_Meat_Fried
    (`CreateItems` + `DeleteItems`).
  - `PlayerOpenFry` 0x1006c980 otwiera stronę `PS_HUD` 0x11.
- **`gCInventory_PS::AssureItems` 0x100b5cc0** (`Game.dll`; przedmiot, jakość, ilość): szuka stosów tej jakości;
  gdy jest ich mniej niż ilość → `CreateItems` brakującej liczby.
- **Anvil 0x10070e90:** `AssureItems(It_Hammer_Smith,0,1)`, `AssureItems(It_Sword,0,1)`, `HoldStacks(miecz, młot)`,
  `ChangeAction`, `UseFunc`, `GUI2::OpenSmithing`, potem `PS_Interact_Loop`.
- **Cauldron 0x10071970:** `_AI_HoldItems(It_Scoop, "")`, `OpenCooking`. **Alchemy 0x100721c0:**
  `_AI_HoldItems(It_Potion, "")`, `OpenAlchemy`.
- **PirateTreasure 0x100742a0:** `AssureItems(It_Shovel)` w ręce, `_AI_Action(DigGround 0x68, 10)`,
  `GeneratePlunderInvFromTreasureSets`, `UseFunc`, `PlayerOpenLoot` 0x1006bfd0.
- **Forge 0x100711f0:** zarejestrowany, ale nic go nie woła (`PS_Interact` nie ma dla niego `gEUseType`).

### Głazy orków (Fix 839)

- **Tilt 0x100765b0:** ręce puste, AniState 0x6e; pusta `UseFunc` staje się `OB_Light`; od razu `HoldOrcBoulder`.
- **Hold:** `CallScriptFromScript(UseFunc, 0x6f)`; wynik 0 → `PS_Interact_End`, inaczej AniState 0x6f →
  `LiftOrcBoulder`. **Lift:** to samo z 0x70 → `LiftOrcBoulder_Loop`.
- **`LiftOrcBoulder_Loop` 0x10077490:** gdy `UsedByPlayer` == false:
  - `FUN_10033f60(…, 5)`, czyli `PSPlayerMemory::AddBaseValue("STR", 5)` i `PrintAddValue("STR", 5)`;
  - potem `UsedByPlayer = true`.
- `TiltOrcBoulder_Loop` i `HoldOrcBoulder_Loop` są tylko rejestrowane.

### Kradzież (Fix 836)

- **`FUN_10060930` (`AddEnclaveTheftCount`)** (self = gracz, other, ilość):
  - flaga ustawień silnika 0x1ea (alternatywny balans) i `Perk_MasterThief` → bez przestępstwa;
  - other to NPC → jego enklawa;
  - inaczej strefa SI przy bohaterze (`FUN_1000af20`) z `SecurityLevel` ≠ 0 → `GetAIZoneOwner` → enklawa;
  - `CrimeCount(Theft 3) += ilość`, bez świadków.
- **`PS_Normal_Take` 0x10082240:** przedmiot inny niż `It_Bradley_SlaveList` → `FUN_10060930(…, 1)`, potem
  `SendPerceptionTakeItem`, potem `_AI_TakeItem`.
- **`PS_Interact_Chest_Loop` 0x10070830:** po zamknięciu GUI liczba zabranych stosów =
  `DAT_10118a94 − GetGeneratedStackCount`; gdy > 0 → `FUN_10060930(bohater, skrzynia, zabrane)`.
- Zastępuje to naszą regułę „miasto liczy kradzież, gdy ktoś ją widział”.

### Zdarzenia przedmiotów (Fix 837)

- **`OnItemTouchesLevel` 0x100b5c20:**
  - tylko grupy kolizji 6 / 7;
  - nie od bohatera i odległość² > `DAT_101073d8` = 250000 (500 cm) → nic;
  - strzała → `eff_col_arrow_<materiał>_01`, a gdy go nie ma, `eff_col_arrow_earth_01`;
  - inne → `eff_col_weaponhitslevel_<mat>_<mat>_01` (walka portu).
- **`OnItemTouchesCharacter` / `Interactable` / `Item`:** puste (zwracają 1).
- **`OnItemReceived` 0x100b60b0:** silnik woła ją tylko dla nazw z `Book_CPT`:
  - efekty `eff_event_druidheal_01` i `eff_magic_armyofdarkness_load_01`;
  - `SetSectorStatus` true: It_Book_CPT_01..04 → CPT_Quest_NPC_01..04, It_Book_CPT_Teleport → CPT_Quest_NPC_05.
- **`IsBasket` 0x100782e0:** woła ją tylko `Engine.dll` `UpdateFrameEffects` 0x1002eff0. Przy akcji 99, gdy nazwa celu ma
  „ChestPod”, zamienia „Chest” na „Basket” w nazwach efektów klatek ruchu. Port nie ma efektów klatek, więc tylko log.
- **`PS_Interact_CarryStone` / `_Loop` / `_End`:** tylko rejestrowane, nic ich nie woła.

## Zdarzenia świata i silnika (Fix 847–855)

Kiedy silnik woła zdarzenia (`Game.dll`):

| Zdarzenie | Gdzie |
|---|---|
| `OnEnterProcessingRange` | `gCNPC_PS::OnEnterProcessingRange` 0x101b0fd0 |
| `OnEnterArea` / `OnLeaveArea` | `gCNavigation_PS` 0x1010adc0 (zmiana bieżącej strefy), 0x1010dfe0 (`OnPreProcess`) |
| `OnResetPlayer` | zdarzenie `gCSession` 0x10172170: zatrzymanie, tryb ruchu 4, skrypt |
| `OnPlayerChanged` | `gCSession::SetPlayer`, `Stop`, `CreatePlayerEntity` |
| `OnProjectileTouchsLevel` | `gCProjectile_PS::OnTouch` 0x10152650 |
| `OnCharacterTouchesCharacter` | 0x101450a0 |
| `OnTouchDamage` | dotyk ostrza (`gCDamage`); część z `ZS_Attack_ChangePosition` – Fix 770 |
| bariera | `gCMagicBarrier_PS` (kształt `gEMagicBarrierShape`, `Thickness`, skrypty `OnEnterScript`, `OnLeaveScript`, `OnInScript`, `OnToucheBarrier`) – `OnProcess` 0x100d3080 |
| kamera, unikanie | `IsFirstPersonCameraAllowed` z `IsInFirstPerson` 0x1002cb60; `GetDCCRadius` z `gCNavigation_PS::OnPreProcess` |

**Bariera:** kula = środek i największy wymiar granic encji ± `Thickness`; postać „w ścianie” między promieniem − grubość a promieniem + grubość → `UpdateStatus` (0x100d2f70): pierwszy raz `OnEnterScript` (`OnEnterMagicBarrier`: efekt `eff_magic_barriere` na żywej postaci), co klatkę `OnInScript`, po wyjściu `OnLeaveScript` (`StopRuntimeEffect`). Dotyk: `OnToucheBarrier` (0x1005ed60: `FullStop`, ostatni napastnik, `ZS_Stumble`, efekt `eff_touch_magic_barriere`).

**Port (Fix 1696–1699, `src/barrier.cpp`, `World::barrierTick`):**
- `GetMaxExtend` to **połowa** najdłuższego boku: `eCAOTreeNode::Build` (`Engine.dll` 0x100f973e) dzieli nim pudełko na dwie części. Promień = połowa najdłuższego boku pudełka modelu w świecie.
- Miejsce (Fix 1700): siatka `G3_Myrtana_Vanguard_Magic_Barrier_01.xcmsh` w komórce świata pod Vengardem (`_cstat.node`); plik
  `g3_myrtana_city_vangard_magic_barrier_01_spg.node` to pozostałość edytora w starszym formacie.
- Rysowanie: BlendMode 7 jak wodospady (dodawane przed krzywą tonów), przy `DisableLighting` własnym światłem. Graf materiału – w logu.
- Kolizja: trójkąty modelu (siatki `.xnvmsh` port nie czyta). Zatrzymuje też pociski, kamerę i wzrok; które grupy fizyki gra tu liczy – nieodczytane. Kopuła nie jest podłożem.
- Dotyk: `ZS_Stumble` bez napastnika = `StumbleR`, cofa od kierunku patrzenia na odległość z ruchu (bez połowienia z Fix 1519), efekt na dotykającym. Nasze: 30 cm zapasu, najwyżej raz na sekundę. Nieprzeniesione: zerowanie napastnika.
- Wygląd (Fix 1704): materiał gry w `shader/barrier.frag` (opis `docs/formats.md`, graf koloru), rysowany w przebiegu wody nad głębią
  świata. Na nim nasze ulepszenia (Fix 1705, życzenie użytkownika – nie usuwać): gładka kula, powłoka, krawędź, włókna, błyskawice, linia
  styku z ziemią, kręgi po dotknięciu i po strzale, drżenie przed bohaterem; `BarrierUbo.look.w` = 0 zostawia sam materiał gry.
- Strefa `UpdateStatus` = status 0x100: efekt `eff_magic_barriere`, w `OnTick` −10 życia/s. `OnTick` zabija tylko zatrutych i płonących, więc bariera nie (port: nie niżej niż 1). Życie tracą bohater i postacie w walce portu.

**Skrypty:**
- `OnInit` (0x100ad820): zeruje zmienne skryptów (przełączniki 0x10118aac…, kolejkę poleceń gracza 0x10118d54, tablice 0x1011957c…). `OnPlayerChanged` (0x10061580): pamiętany gracz None, `GUI2::UpdatePlayer`. `OnPlayerScriptFinished` (0x100af9c0): `IsConsumingItem` false. `OnResetPlayer` (0x100aff20): życie, wytrzymałość i mana do pełna, AIMode 0, `ForceGroundAlignment` false, `ContinueRoutine`.
- `OnEnterProcessingRange` (0x100ab6c0): `FullStop`; martwy (AIMode 9) → `Respawn`; inaczej (poza celem: `ForceNextPose`, AniState 2) `RefreshHitPoints` (0x100ab840: NPC – wytrzymałość i życie do maksimum), `RefreshWeaponry`, `ContinueRoutine`.
- `Respawn` (0x100ac3c0), `GetPlayingTime` w godzinach gry:

  | Krok | Warunek |
  |---|---|
  | czas | od `LastFightTimestamp` (< 0,2 0x101076c8 → ustaw teraz) 120 h (0x10107500), duże (`IsBig`) 240 h (0x10107760) |
  | przedmiot misji | nigdy |
  | szansa 80 | stworzenie otoczenia (0x10010140) |
  | szansa 60 | Alligator, Bloodfly, Boar, Deer, Lurker, SandLurker, Scavenger, Snapper, GreenSnapper, Varant_Snapper_01, SwampLurker, Waran |
  | szansa 40 | Bison, LonghairBison, Goblin, Ripper, Lion, Lioness, Rhino, LonghairRhino, Sabertooth, Shadowbeast, IceWolf, Schakal, Warg, Wolf |
  | porażka | inni 0; rzut ≥ szansa albo status 0x100 / 1 → Species 40, `MoveTo` (−220000, 100000, 100000) – znika |
  | gracz < 30 m | (0x10107648) później |
  | ludzie | nie-stworzenie otoczenia i żywy człowiek/ork w 25 m (0x10107710) → znika (na lądzie z wolnym miejscem; w wodzie > 20 cm 0x10107548 bez tego sprawdzenia) |
  | powrót | usuwa wygenerowany łup, AIMode 0, `RefreshHitPoints`, `RefreshWeaponry`, w miejscu śmierci; zeruje `DefeatedByPlayer`, `LastFightTimestamp`, `LastPlayerAR`, `LastFightAgainstPlayer`, `LastPlayerCrime`, `AttitudeToPlayer2`, napastników i cele |

- `OnEnterArea` (0x100ab310):
  - gracz z „alternatywnym celem” (arena opuszczona) → `PSQuestManager::OnLeave` areny i cel None;
  - NPC: `Lago_Slave_03` w `Nav_Zone_Lago_Stollen` → `SetGameEvent Emaciated_Ready`;
  - walczący z powodem 18 poza swoją areną → `GO_ArenaWarning`;
  - każdy: `PSQuestManager::OnEnter(postać, strefa)` → `gCQuest_PS::OnEnter` (0x10158e20): typ 8 EnterArea, cel = strefa, `DeliveryEntities[0]` = postać → licznik + 1, `CheckDeliveryEntitiesStatus`.
- `OnLeaveArea` (0x100ad9a0): gracz z areny w walce → alternatywny cel = arena; `Lago_Slave_03` → `ClearGameEvent Emaciated_Ready`; `PSQuestManager::OnLeave` (typy 5 / 12 – arena).
- `OnProjectileTouchsLevel` (0x100b5ac0): strzał NPC trafił w świat nie dalej od strzelca niż jego cel, strzelec w `ZS_Attack` → `ZS_Attack_ChangePosition`.
- `ZS_Unconscious_End` (0x10027360): AIMode 1, grupa kolizji 4, los(100) > 49 i `GetAttitude(ja, napastnik)` ≠ 1 → `NextTimeYoureInForIt`, inaczej `OhMyHead`; cel None, `ZS_FetchWeapon`.
- `ZS_Dead_Loop` (0x1001ba30) / `ZS_RagDollDead_Loop` (0x1001d070): gdy ciało stoi, DCC wyłączone, grupa kolizji 13 (bez kolizji) – w porcie martwi już nie zderzają się z nikim; `ZS_Dead_Loop` gra akcję 0x7a.
- `CleanUpPlunderInv` (0x1001c380): gatunek 4 – zdejmowane stosy usuwane; nie przywołaniec (typ 5) → `GeneratePlunderInvFromTreasureSets`.
- `ZS_Land` (0x100ae740): akcja 0x3c, potem gracz z biegnącą rozmową → `ZS_Talk`, inaczej `ContinueRoutine`.
- `IsFirstPersonCameraAllowed` (0x100aaef0): nie AIMode 8/9 i nie `ZS_LieKnockDown`/`ZS_SitKnockDown`.
- `GetDCCRadius` (0x100aa3a0): gatunek 7 → 120, stworzenie otoczenia → 20, inni 60.
- `GetAniStateByAction` (0x100aa030): akcja → AniState (0x10→4, 0x1d→0xf, 0x20→0x10, 0x21→0x11, 0x23→0x12/0x13/0x15 wg obecnego, 0x24→0x13, 0x25→0x14, 0x26→0x15, 0x4c…0x52 → 2, 3, 5, 6, 7, 8, 9).
- `GetXPNext` (0x1004e800): (L+2)·0,5·500·(L+1) – jak `rules::nextLevelXp`.
- `IsDroppableWeapon` (0x10010970): kategoria ≠ 0 i UseType 2, 3, 5, 6, 9, 0xc, 0x18, 0x33, 0x34.
- `OnCheatDefeat` (0x100ab120): człowiek/ork → `ZS_Unconscious`, inni → `ZS_RagDollDead`. `OnExit_Gorn` (0x100b1620): pusty `ExitROIScript`. `ZS_TravelToDestination_Loop` (0x10012380): czeka 5000 ms, `SetPartyLeader`.
- Puste: `OnCharacterTouchesInteractable`, `OnInMagicBarrier` (0x10056a80, 1), `CanSwim` (0x100bd420, 0); `OnCharacterTouchesCharacter` tylko pyta `IsPlayer`/`IsNPC`, zwraca 1.

**W porcie:**
- `Viewer::engineEventsTick` co klatkę: czas gry, `OnInit…` po rozpoczęciu/wczytaniu (interpreter), `World::processingRangeTick` (ROI), `ZS_Unconscious_End`, `World::areaTick` co 250 ms dla bohatera, `Lago_Slave_03` i pierwszych `DeliveryEntities` zadań typu 8.
- `World::respawnCheck`, `npcProjectileTouchesLevel` (`ranged.cpp`), `areaChanged`.
- Interpreter: `PSNavigation::GetCurrentZone`/`GetLastZone`, `PSItem::GetCategory`.

## Interpreter: atrybuty `PSPlayerMemory`, tryb ruchu, czas świata (Fix 865–868)

- **Atrybuty (Script.dll, metody `PSPlayerMemory`):** każda metoda podaje znacznik `gCPlayerMemory_PS` i jedną
  operację. `Get*` = `GetValue` (baza + modyfikator), `Set*` = `SetBaseValue`, `Add*` = `AddBaseValue`, `*Max` =
  `GetMaximum` / `SetMaximum` / `AddMaximum` (`AddMaximum` podnosi maksimum i wartość), `Get*Percent` = wartość /
  maksimum × 100 (stała 0x10036b50 = 100.0). Znaczniki: `HP`, `MP`, `SP`, `STR`, `DEX`, `INT`, `ALC`, `SMT`, `THF`,
  `PROT_BLADE`, `PROT_IMPACT`, `PROT_MISSILE`, `PROT_FIRE`, `PROT_ICE`, `PROT_LIGHTNING`. Postać ogólna:
  `GetValue/GetMaximum/GetModifier/GetBaseValue/SetValue/SetMaximum/SetModifier/SetBaseValue/AddValue/AddModifier/
  AddMaximum/AddBaseValue(bCString tag)`. W porcie: atrybuty = `attr.*`, ochrony = `heroProtTotal` (wartość) i
  `attr.prot` (baza), HP/MP/SP = `stats`.
- **`gCPlayerMemory_PS` tylko u gracza (Fix 866):** zestaw typu 0x3c leży w `Entity` +0x38 (`Entity::AttachTo`
  0x10013e80). U ludzi interpreter zeruje ten wskaźnik, więc skrypt `GetHitPointsMax` (0x10035660) idzie gałęzią NPC
  (poziom × 20, co najmniej 100), jak w grze.
- **`GetDiffToPlayerLevel` (Script_Game 0x10036eb0):** 0 dla gracza, inaczej poziom postaci (`FUN_10036b40`) minus
  `PropertyLevel` gracza; działa w interpreterze na już podpiętych importach.
- **Tryb ruchu (Fix 867):** `gCCharacterMovement_PS` +0x100 (Game.dll): `IsSneaking` == 2, `IsSwimming` == 7,
  `IsDiving` == 8, `IsFalling` == 13 (0x100e82e0–0x100e8310); brodzenie 10. Opakowania w Script.dll
  (`PSCharacterMovement` 0x10002f80, 0x10003330–0x10003350; `Entity` 0x10019320, 0x100193a0) zwracają 0 / false bez
  zestawu.
- **Fix 868:** `Entity::IsDead` (0x10019210) = `AIMode` == 9; `Entity::GetWorldTime` (0x10019dc0) = godzina + minuta ×
  0,01 (0x10036b40) + stała 0x10036b38, czyli czas gry bez dni i lat; `bCMessageAdmin::OnMessage` – ostrzeżenia
  skryptów (np. „MagicSummon -> Could not find spawn pose.”) trafiają do logu jako `scriptdll: GE_MESSAGE`;
  `PSPlayerMemory PropertyXP` = doświadczenie bohatera.
- Pokrycie (`x86check`, 874 skrypty na sucho): brakujących funkcji silnika 187 → 142, zatrzymanych skryptów 8 (bez zmian).

## Śmierć orków w Ardei i pojedynek z Toporkiem (Fix 869–870, notatki z 12.12)

**1. Orkowie z najazdu na Ardeę nie giną, tylko padają nieprzytomni (Fix 869).**

- **Log:** `IsDeadlyDamage PC_Hero -> Orc_GameStartRaider_* = 0` (z DLL), podczas gdy port liczy 1 („attitude 4/0”).
- **`IsDeadlyDamage`, gałąź ciosu bronią (0x1002dd23).** Cios jest śmiertelny, gdy:
  - broń nie ma właściciela, albo
  - bijący wykonuje akcję 15 (Finishing), albo
  - bijący lub trafiony nie jest człekokształtny (0x10010f20), albo
  - `GetAttitude(bijący→trafiony)` (0x1000e3b0) daje 4 Hostile lub 6 Panic, albo
  - `GetAttitude(trafiony→bijący)` daje 4.
- **Wartości gEAIMode zarejestrowane w Game.dll:** 0 Routine, 1 Reaction, 3 Combat, 4 Flee, 5 Arena, 6 Talk, 8 Down, 9 Dead.
- **`GetAttitude` (0x1000e470):**
  - zwraca 6 (Panic), gdy postać ucieka (AIMode 4) przed swoim `CurrentTarget`;
  - dalej sprawdza kolejno 0x1000e900, `GetRevolutionAttitude` 0x1000ea50 i 0x1000ef00.
- **`GetRevolutionAttitude` (0x1000ea50)** czyta enklawę NPC: `Switched`, `Raid`, `Revolution`, `Status` oraz jej
  `PoliticalAlignment` (ebx: gałęzie 1, 2, 4). Hostile (4) wychodzi w 0x1000ee71…0x1000ee94.
- **Przyczyna w porcie:** GUID enklawy najeźdźców (`a5ddbeff…`) był przypisany miastu **Vangard** (alignment 3). Dla
  alignment 3 żadna gałąź nie pasuje i wychodzi Angry (3); w logu `GetAttitude 3`. Log z 12.12: `enclave GUIDs: 26
  towns, 0 by the town's own ID` – wzór Fix 862 (własny GUID encji przed jej flagami i macierzami) nie trafił ani
  razu. `g3::findEntities` brało pierwsze wystąpienie GUID-u w pliku, a to bywa odwołaniem innej encji (np.
  `gCNPC_PS Enclave` postaci; tak samo 217 GUID-ów „found as entities that are no town”: Diego, Lukjan… to postacie,
  które się do nich odwołują).
- **Fix 869:**
  - `findEntities` przegląda wszystkie wystąpienia (poza listami punktów rutyny). Pierwszeństwo ma to, przed którym
    stoi `u16` wersji `eCEntity` (0x1f…0x53) i `u16` 1 (`eCNode::Read`), a macierze następnej encji są 24–56 bajtów
    dalej. To jest własny identyfikator tej encji. Okno 24–56 jest **zgadywane**: odczytane flagi dają dla wersji 0x53
    40 bajtów, ale dokładne porównanie nie trafiało.
  - Każda encja ma jeden własny identyfikator. Jeśli miasto ma już własny GUID, inny GUID przypisany mu tylko przez
    odwołanie zostaje odrzucony (`enclave GUIDs dropped, their town has another own ID: …`) i szukany jeszcze raz we
    wszystkich plikach encji.
  - Log: `enclave of Ardea_Orkboss: GUID … -> <miasto> [own ID | first reference in <plik>, N places, u16 before A B,
    matrices G bytes on (flags read give S)]`. Gdy G ≠ S, odczyt flag `eCEntity::ReadV63` jest jeszcze błędny.
- **Do sprawdzenia w następnym logu:** `-> Ardea [own ID …]`, `NotifyEnclave … reason 2 … = 1`,
  `IsDeadlyDamage PC_Hero -> Orc_GameStartRaider_* = 1`. Jeśli dalej `first reference`, potrzebna jest dekompilacja
  0x1000ea50 / 0x1000f620 i `eCEntity::ReadV63` (DLL do scratchpadu).

**2. Pojedynek z Toporkiem (Reddock): orkowie atakują bohatera po wygranej (Fix 870).**

- **Odczyt logu:** linie `fight: Kliff joins` / `Reddock_Orc_Scout_02 joins` oznaczają tylko rejestrację postaci w
  systemie walki portu (przy wejściu w zasięg), a nie dołączenie do pojedynku. W trakcie pojedynku świadkowie
  zachowują się jak w grze: `ZS_WatchFight`, okrzyki `Ooh`/`Cheer`.
- **Prawdziwy błąd** pojawia się po ogłuszeniu Toporka. Port wołał najpierw `Defeat` (0x10027510): `LastFightAgainstPlayer`
  Lost, upuszczenie broni, `AttackReason` 17 → 0. Dopiero potem szło `SendPerceptionDefeat`. Skrypt percepcji widział
  więc Toporka bez powodu pojedynku i orkowie-świadkowie dostawali `AssessTarget` z powodem 8 (StopFight):
  `[AttackReason Reddock_Orc_Scout_02 8] [SetTask … ZS_Attack]`. Kliff stawał po stronie bohatera
  (`ZS_Attack towards Reddock_Orc_Scout_02`). Topork po wstaniu (`ZS_Unconscious_End`, cel None) widział z percepcji
  bohatera w walce i znowu atakował z powodem 8 (`WillYouStopFighting`).
- **W grze** `DoLogicalDamage` (0x100b4f50) woła `SendPerceptionDefeat` zaraz po `AssessHit`, w tym samym wywołaniu.
  `Defeat` jest częścią stanu `ZS_Unconscious` / `ZS_LieKnockDown` (0x10026cd0 / 0x10026a30), który `AssessHit`
  tylko ustawia, więc wykonuje się później. Kolejność wynika z budowy tych funkcji; nie sprawdzono jej na loggerze z PC.
- **Fix 870:** `onKnockedOut` (fight.cpp) najpierw woła `SendPerceptionDefeat`, a potem robi to, co należy do `Defeat`.
  Port nie ma własnej reguły „przy pojedynku nikt nie dołącza”: o reakcji świadków decyduje skrypt z DLL (`AssessDefeat`
  i, przez `ZS_WatchFight`, `HasAttackReasonToWatch` 0x10010550: Duel, Arena, Kill).
- **Do sprawdzenia w następnym logu:** po `AssessHit: last life of Topork` najpierw `perception: Topork
  SendPerceptionDefeat = …` bez `AttackReason … 8`, potem `Defeat (0x10027510): Topork AttackReason 17 -> 0`. Orkowie
  nie atakują, a Topork po `ZS_Unconscious_End` wraca do rutyny. Jeśli orkowie dalej atakują, trzeba odczytać
  `AssessDefeat` z dekompilacji.

## Test z 12.12 (drugi): niewolnicy, pulpit, łóżko, kradzież, broń (Fix 871–877)

- **Fix 869 zadziałał:** `enclave of Ardea_Orkboss: … -> Ardea [own ID …, matrices 39 bytes on (flags read give 40)]`,
  `NotifyEnclave … reason 2 … = 1`, orkowie napadu giną. Odstęp 39 zamiast odczytanych 40 bajtów: odczyt flag
  `eCEntity::ReadV63` jest o jeden bajt za długi (do poprawienia przy następnej pracy z `Engine.dll`).
- **Fix 871, niewolnicy w Ardei:** `IsDeadlyDamage` z DLL daje teraz 1 dla ciosu orka w niewolnika. To wynik danych:
  orkowie mają miasto Ardea (status 1, Raid, Revolution), a `CanBeKilled` (0x1002da00) chroni tylko typ 3 (Friend)
  przy poziomie bohatera < 3, a niewolnicy nie mają typu 3 (port też nie widział u nich `CanBeKilled false`,
  tylko własną ochronę „protected from orcs (ours)”). Według logu z PC niewolnicy przy napadzie dostają `ZS_HangAround` i nie walczą;
  `NotifyEnclave(…, 2)` wysyła tylko orków. Do walki wysyłał ich nasz Fix 450 (`assigned to Ardea raider`). Teraz
  nikt z Ardei oprócz Hamlara nie jest wysyłany przez port; log `raid roster: <postać> (PoliticalAlignment N) stays
  out of the raid`.
- **Fix 872, pulpit:** `ZS_Study_Bookstand` stawiał Sebastiana w początku obiektu pulpitu (log: `0 cm`, pozycja
  Sebastiana = pozycja pulpitu). Ruchy gry nie przesuwają korzenia, więc ciało stało w pulpicie. Miejsce użytkownika
  to `gCNavOffset_PS` (`Game.dll`: `OffsetPose` – `bTValArray<bCMotion>`, `AniDirection`, `OffsetCircle`). Pulpity
  zapisują teraz tę pozę, a `routineGoto` dla punktu 64 stawia tam czytelnika. Log: `routine: <postać> to <punkt>
  (use 64): its gCNavOffset_PS pose …` i `bookstand … gCNavOffset_PS` / `no gCNavOffset_PS`.
- **Fix 873, łóżko bohatera:** bohater stał na początku łóżka, ale trzymanie stóp na podłożu stawiało go na wierzchu łóżka (kolizja),
  a ruch leżenia dodawał swoją wysokość: około metra za wysoko. W łóżku wysokość bohatera to teraz wysokość początku
  łóżka (jak u śpiących z rutyn). Log `sleep: … at x,y,z (the bed's origin, …; the ground under him N cm higher)`.
- **Fix 874, kradzież w Reddock:** `IsBotheredByPlayerTheftOf` (0x10030840) dla skrzyni wymaga strefy SI przy
  skrzyni z `SecurityLevel` ≠ 0 (albo właściciela strefy z postawą 1); bliskość punktu rutyny liczy się tylko dla
  przedmiotów bez `gCInteraction_PS`. Port nie miał w Reddock żadnej strefy z właścicielem (`theft count: no AI zone
  with a SecurityLevel here`), więc nikt nie reagował. Strefy są teraz szukane także w plikach lokacji.
- **Fix 877:** suchy przebieg wszystkich funkcji skryptów (raport, sekcja 4) zajmował 17 s pierwszej klatki gry
  (`slow frame: 18177 ms (game, 5 s)`); teraz idzie przy pierwszym raporcie pauzy albo przycisku raportu.

### Poza użytkownika i wstawanie (Fix 878–879, trzeci test z 12.12)

- **Fix 872 nie wystarczył:** Sebastian stał na pulpicie. Poza `gCNavOffset_PS` (88 cm od pulpitu) była dobra, ale
  chodzenie wchodzi na powierzchnie do 160 cm wyżej, więc postać stanęła na wierzchu pulpitu. Łóżko (Fix 873): bohater
  na początku łóżka, a ruch leżenia przesuwa ciało w bok, więc leżał obok łóżka.
- **Silnik** (`gCNavigationMap::DetectFinalTargetAsOffset`, `Game.dll` 0x101375f0): wybiera pozę `OffsetPose` w strefie
  nawigacji najbliższą postaci; pozycja = macierz świata obiektu × pozycja pozy; obrót = obrót obiektu × kwaternion
  pozy, potem `bCMatrix::RotateAxisY(DAT_10308578)`. Stałej nie odczytano. Przyjęto pół obrotu, bo wtedy każda poza
  skrzyń i pulpitów patrzy na swój obiekt (sam kwaternion patrzy od niego: cos −1). `AniDirection[i]` trafia do
  `gCNavigation_PS` (+0x20c); bez wpisu – 1, a przy pozie lustrzanej 3 i 4 są zamieniane (para lewo/prawo; które jest
  które – **zgadywane**: 4 = `_N_Right`).
- **Port:** `World::engineNavPose`, `World::interactPoseAt` (pulpity, rzeczy `Cell::uses`, łóżka z wczytanych komórek).
  `routineGoto` prowadzi każdy punkt rutyny z taką pozą na nią, a `routineStart` stawia tam postać na wysokości pozy.
  Bohater w łóżku: poza łóżka, wysokość pozy trzymana, ruchy z lewej lub prawej strony według `AniDirection`.
  Log: `routine: <postać> to <punkt> (use N): its gCNavOffset_PS pose …, yaw … (…, AniDirection …)`, `… at its pose,
  height a -> b` i `sleep: … (its gCNavOffset_PS pose (…), side left/right, yaw …)`.
- **Fix 879:** wstanie po ogłuszeniu kończy walkę od razu w systemie walki (`onWokeUp`). Wcześniej robił to dopiero
  widok gry, a w trakcie rozmowy wcale.

### Czwarty test z 12.12 (Fix 880–883)

- **Łóżko i ławy** działają według Fix 878.
- **Pulpit (Fix 880):** Sebastian stał w pozie z danych (lokalnie 0, 0, 88), patrząc na pulpit, ale po stronie bez
  księgi. W tej pozie grunt jest 117 cm wyżej (log: `height 1175 -> 1058`), czyli poza leży na pulpicie. Silnik
  (`DetectFinalTargetAsOffset`) bierze tylko pozę, której punkt leży w strefie nawigacji (`Test3DPointInZone`),
  najbliższą postaci. Port czyta teraz wszystkie pozy i kierunki. Za odpowiednik strefy uznaje pozę z podłogą (grunt
  w 35 cm od wysokości pozy) i bierze najbliższą. Gdy żadna z danych tego nie spełnia, bierze pozę obróconą o pół obrotu
  wokół rzeczy (**nasze, zgadywane**). Log: `… N poses, took [the turned] #k …; #0 on the thing (ground N cm) …`.
- **Bohater bity bez końca (Fix 881):** w `AssessHit` ograniczenie ciosu przy `CanBeKilled` = fałsz (najwyżej 30,
  a cios ponad resztę życia nic nie zabiera) obowiązuje tylko, gdy trafiony to nie gracz (`victim != GetPlayer()`).
  Gracz bierze cały cios i, skoro `IsDeadlyDamage` daje fałsz, pada nieprzytomny. Port stosował ograniczenie także do
  bohatera, więc stał z 2 punktami życia.
- **Fix 882:** po powaleniu bohatera walczący z nim kończą walkę (`ZS_Attack_End`: `AttackReason` 0, okrzyk
  `StartSayAttackEnd`), chyba że `HasAttackReasonToKill` – wtedy gra by go dobiła (`FinishingAttack`, brak w porcie).
- **Reddock bez stref (Fix 883):** Fix 874 przejrzał 269 plików lokacji i znalazł tylko `Faring_Arena_City`. Strefy SI
  są teraz szukane także w plikach komórek świata przy ich wczytaniu (log `cell …: AI zones …`). Bez strefy z
  właścicielem i `SecurityLevel` ani `AssessPlayerZone` (obserwowanie w domu), ani `IsBotheredByPlayerTheftOf`
  (kradzież ze skrzyni) nie reagują – tak samo w grze.

### Wytrzymałość (Fix 884)

- **Przyczyna braku zużycia:** sprint odejmował 10/s co klatkę w `Viewer::tick` (ok. 0,17 na klatkę), a
  `fightUpdate` przenosi wartość do systemu walki dopiero przy różnicy > 0,5, a potem nadpisuje nią `stats.sta`. Ubytek
  każdej klatki znikał, a do tego system walki dodawał własne odnawianie (18/s po 0,8 s – nasze).
- **W grze:** `OnTick` (0x100b0ef0) każdej postaci co sekundę (gdy AIMode ≠ 9; przy równoważeniu alternatywnym nie przy
  otwartej stronie GUI) woła `AddStamina` (0x10036900) z wartością 0x100b0520. Dla postaci innej niż gracz: +10. Dla
  gracza: sprint −10 (`Perk_Sprinter` −5; przy równoważeniu alternatywnym −8 / −4), z `UsedByPlayer` (MagicSpeedUp) −1;
  skok 0; choroba +1; upał / zimno bez `Perk_ResistHeat` / `Perk_ResistCold` (temperatura miejsca, +0xd0) +2; w
  pozostałych przypadkach +10. Przy `GuardStatus` 0 (MagicKeepStamina) `AddStamina` nic nie zmienia.
- **Port:** `Viewer::heroStaminaTick` co sekundę (`heroTickT`); zmiana trafia do `stats.sta` po wymianie z walką, więc
  walka przejmuje ją w następnej klatce. System walki nie odnawia już wytrzymałości bohatera, a postaciom odnawia
  10/s bez opóźnienia i bez mnożników. Brak w porcie: choroby i temperatury miejsca (te przypadki dają +10). Log:
  `stamina: OnTick (0x100b0520) N a second (…), now a/b` przy każdej zmianie wartości.

### Życie i mana bohatera w `OnTick` (Fix 1085–1086)

- `OnTick` (0x100b0ef0) co sekundę: `AddHitPoints` (0x10035b50) z 0x100b0360, potem (AIMode ≠ 9; przy zrównoważeniu
  alternatywnym bez otwartej strony GUI) `AddStamina` z 0x100b0520 i `AddManaPoints` (0x10036140) z 0x100b0790.
- **0x100b0360 (życie):** tylko gracz (AIMode ≠ 9, przy alt. bez strony GUI), inaczej 0. `Perk_MasterGladiator`: 5;
  przy alt.: AIMode 3 → 0, inaczej `HitPointsMax / 80` (mnożenie przez 0x66666667, przesunięcie 5), wartość ≥ 6 → 5.
  Bez perku: `gEAniState` 6 SitGround, 7 SitStool, 8 SitBench, 9 SitThrone → `HitPointsMax / 100` (0x51eb851f), ≥ 6 → 5;
  inne stany 0. Na końcu −10 w barierze magicznej (`IsInMagicBarrier`), −5 przy truciźnie, −5 przy ogniu (dla każdej postaci).
- **0x100b0790 (mana):** tylko gracz z `Perk_MasterMage`: 5; przy alt. `ManaPointsMax / 100`, < 1 → 1, ≥ 6 → 5. Bez
  perku 0 – mana bohatera sama się nie odnawia.
- **Port:** `Viewer::heroRegenTick` obok `heroStaminaTick`; siedzenie = `heroUse.type` 80/83/84 (tron, stołek, ława),
  85/88 (fajka wodna, ognisko: `SitGround`). Ogień bohatera liczy walka (−5/s), bariera: Fix 1699 niżej.

### `ZS_HealSelf` po walce (Fix 1087)

- `ContinueRoutine` (0x100a5ea0), gałąź po walce: `FUN_100357a0` (procent życia, `HitPoints·100 / HitPointsMax`) < 61 i
  `CanHealSelf` (0x100a66b0) → `SetCurrentTarget(None)`, `SetTask ZS_HealSelf`.
- `CanHealSelf`: przywódca drużyny postaci to gracz → 1; `gEClass` 1 albo 2 → 1; inaczej `HasItems(It_Potion_Health, 1)`.
- `ZS_HealSelf` (0x100a6820): `_AI_StandUp`, AIMode 0; klasa 1 / 2: `_AI_HoldItems It_Spell_Healing` i rzucenie
  (`MagicHeal`: `AddHitPoints(max − teraz)`), pozostali `_AI_UseItem It_Potion_Health`; potem `FUN_10003240` = 3 →
  `ZS_HealSelf_Cast`, inaczej `ContinueRoutine`.
- Port: przy wyjściu postaci z walki (`fightUpdate`, lista `gone`), od razu, bez ruchów.

### Kradzież kieszonkowa – doświadczenie (Fix 1089)

`PickPocket` (0x1003dd70) po udanej kradzieży przy zrównoważeniu alternatywnym (bajt ustawień +0x1ea = 1): `GiveXP`
(0x1004e160) z `LevelMax / 7` (0x1003e169: `imul 0x92492493`, `sar 2`), gdzie `LevelMax` to wartość z progów (≥ 50 → 50).

## Przywołania stworzeń przez NPC (Fix 954)

`MagicSummonDemon` (0x100554e0), `…Skeleton` (0x100555d0), `…Golem` (0x100556c0), `…Goblin` (0x100557b0): `FUN_10054770` (odwołanie
poprzednich członków drużyny typu 5), potem `FUN_10055210(szablon, poza, bez efektu)`. Dla rzucającego innego niż gracz: nowy
stworzony kopiuje `PoliticalAlignment` rzucającego, trafia do jego drużyny (typ 5, `Waiting` false); gracz w odległości
≤ 2000 cm (`DAT_10107480`, double) od niego → `AssessTarget(nowy, gracz, AttackReason rzucającego)`, inaczej `Entity::Kill`.
Port: `World::magicSummonFunc(..., caster)`, wywoływane z `npcCast`. `AttackReason` rzucającego **[zgad]**: 12 (Enemy).

## Magia NPC – ochrony, statusy bohatera, ZS_Misted (Fix 955)

- `GetProtectionBlade/Impact/Missile/Fire/Ice/Lightning` (0x10034560, 0x10034690, 0x100347c0, 0x100348c0, 0x10034a10, 0x10034b60) dla osoby
  innej niż gracz: `FUN_10036db0` = `LevelMax` (+10 przy trudności 2, −10 przy 0, min. 1) × 1,5 (double `DAT_10107448`), najwyżej 0x50;
  gracz: ochrona pamięci gracza × 0,4 (`DAT_10107450`), +10 z `Perk_ResistHeat` (ogień) / `Perk_ResistCold` (lód).
- `CanBurn` / `CanFreeze` czytają gracza wprost: `Perk_ResistHeat` / `Perk_ResistCold` wyłącza status. `MagicBurn` (0x10056e60) i `MagicFreeze`
  (0x10056f30) to `PSNpc::EnableBurning/EnableFrozen(true)` na celu (drugiej encji), więc także na bohaterze.
- `ZS_Misted` (0x1005d1e0): AIMode 1, `_AI_StandUp`, `SetAlignmentTarget(self, rzucający)`; `ZS_Misted_Loop` (0x1005d410) wraca do rutyny, gdy status 0x40 zniknie.
- `FUN_10052a10`: gatunek 6 przy bajcie 0x1ea == 1 daje 0x2c (zwykły `Cast`), nigdy `PowerCast`. W `AssessHit` bajt 0x1ea nie dotyczy parady magii.
- `MagicHealOther` (0x10056b20) leczy cel i zdejmuje statusy 1, 2, 4, 8; w skryptach SI nie ma wyboru sojusznika przez NPC.
## Rutyny, drużyny NPC, komentarze (Fix 957–961, dekompilacja `Script_Game.dll` i `Game.dll`)

Sprawdzone w DLL (adresy wersji z gry użytkownika):

- **`SelectRoutineTask`** (0x100a9440), kolejność gałęzi (napisy z `.rdata`): arena → `ZS_Arena`; przywódcą drużyny
  gracza jest postać → `ZS_GuidePlayer`; przywódcą postaci jest gracz → `ZS_FollowPlayer` / `ZS_WaitForPlayer`
  (`Waiting`); **przywódcą postaci jest ona sama → `ZS_TravelToDestination`**; **`PartyMemberType` 4 i przywódca nie
  None → `ZS_FollowNPC`**; dalej typ punktu celu. Gałąź stworzeń: cel ≠ None i `UseType` 0x4b → `ZS_AnimalSleep`,
  0x67 / 0x6d → `ZS_Monster`, inaczej `ZS_Ambient` (potwierdza Fix 949).
- **`ZS_TravelToDestination`** (0x10012140): `AIMode` 0, `_AI_Goto_Ext` do `GetCurrentDestinationPoint`, potem
  `_Loop` (0x10012380): `sAIWaitInstr` 5000 ms i `SetPartyLeader(None)`.
- **`ZS_FollowNPC`** (0x10013450): `_AI_StandUp`, `_AI_HoldInventoryItems(-1, -1)`, callback `OnFollowNPC`
  (0x10013790: `AssessActivePerception`, twarzą do przywódcy, w odstępie `StopAIGoto`), `_Loop` (0x10013880): co
  sekundę (`StateTime` > 1) dalej od przywódcy niż odstęp → `_AI_Goto_Ext`. Odstęp jak u `ZS_FollowPlayer`
  (0x10012d40): (miejsce wśród idących członków + 3) × 150 cm.
- **`Kill`** (0x1001bc30): przywódca zabitego → None; jego członkowie: jeden → None, więcej → wszyscy oprócz pierwszego
  dostają pierwszego za przywódcę (pierwszy zostaje przy zabitym). `MagicTameAnimal` (0x10054e70) – to samo z resztą
  stada oswojonego zwierzęcia.
- **`HandleControlledReturnHome`** (0x10042bc0, woła `EndGoto`): `PartyMemberType` 4, przywódca nie gracz, u celu
  (`IsOnDestination`) → typ 0. `DismissPlayerParty` kontrolowanych (0x10054770) daje tylko `GO_ControlDismiss`,
  przywódcę None i `ContinueRoutine` – typ 4 zostaje aż do dojścia.
- **`ZS_CarryStones`** (0x1008e8c0): `_AI_StandUp`; bez celu `ZS_Idiot`; cel 66 DropStone: callback `OnWork`,
  `_AI_HoldItems` z `It_CarryFront_Stone`; inaczej (65 TakeStone) `OnGoto` i puste ręce; `_AI_Goto_Ext` do celu, u celu
  `ContinueRoutine`.
- **`ZS_Talk_Loop`** (0x10025870), koniec rozmowy z graczem (menedżer rozmów już nie działa): `CanAttack` (0x10057ce0)
  = 0 → `ContinueRoutine`; inaczej `EndDialogTimestamp`, potem: `Lee` z wydarzeniem `LEE_TELEPORT` → `ClearGameEvent`,
  `ZS_Lee_Teleport` (0x10025c00: `_AI_StandUp`, `_AI_HoldItems It_Teleport_VangardTempel`, `_AI_Cast`, czar
  `MagicTeleport` przenosi gracza, `ContinueRoutine`); punkt straży i `GuardStatus` ≠ 3 (0x10010e20) albo ostatnie
  zadanie `ZS_Sleep` / `ZS_ObserveSuspect` → `ZS_ObserveSuspect`; reszta `ContinueRoutine`.
- **`gCInfoManager_PS`** (`Game.dll`): `gEInfoType` 0 Refuse, 1 Important, 2 News, 3 Info, 4 Parent, 5 Comment.
  `HasImportantInfo` (0x101ce8a0): otwarta (nie powiedziana albo `End` 51, warunki spełnione) Important → tak, chyba
  że jest otwarta Refuse (nie 50 NothingToSay, nie PC_Hero) → nie. `HasCommentInfo` (0x101ceb20): nie, gdy
  `HasImportantInfo`; inaczej otwarta Comment. `StartComment` (0x101cdcd0): pierwsza otwarta Comment osoby jest
  wykonywana bez okna rozmowy (flaga +0x1e). `StartInfoManager` (0x101cd830) otwiera rozmowę od razu, tam gdzie stoją.
  `AssessActivePerception`: gracz do 2000 cm i `HasImportantInfo` → `AssessTalk` (0x10030d50) → `ZS_Talk` obu; do 700 cm
  `HasCommentInfo` → `StartComment`.
- **Nic do zrobienia:** `CanThreaten` (0x1000e180: gatunki 6–23, 39, 41, 51, 52) i `CanEatGround` – w `Script_Game.dll`
  tylko rejestracja, `Game.dll` ich nie woła; `ZS_NavEval` (0x100bd580: `FullStop`, po 5 s bez celu `ContinueRoutine`)
  ustawia tylko edytor (`gCSessionEditor::OnNavigateMode`); `ZS_Herd`, `ZS_Goblin_*` – nikt ich nie woła.

Port:

- Fix 957 `ZS_CarryStones`: `routineTask` daje część `TakeStone` / `DropStone`, kamień w ręce tylko w drodze do 66.
- Fix 958 koniec rozmowy (`Viewer::talkEnd`): teleport Lee (`Viewer::magicTeleport`, wydzielony z `castTeleport`) i
  `ZS_ObserveSuspect` (`npcZoneReact` 1). Log `talk: … ZS_Talk_Loop: …`.
- Fix 959 `Npc::controlledHome`: odprawiony kontrolowany ma typ 4, aż dojdzie do punktu startu albo celu rutyny. Log
  `party: … HandleControlledReturnHome …`.
- Fix 960 drużyny NPC: własne ID encji postaci (`NpcEntry::guid`), `PartyLeaderEntity` → `Npc::leader`
  (`World::resolveParties`, log `parties: …`), `World::partyStep` (`ZS_TravelToDestination`, `ZS_FollowNPC`), `Kill` w
  `killNpc`, interpreter: `GetPartyLeader` / `SetPartyLeader` / `GetMembers` także między postaciami. Ile postaci ma
  przywódcę w danych – pokaże log.
- Fix 961 informacje: `Dialogs::hasImportantInfo` / `commentInfo`, wiązania interpretera, `ZS_Talk` z percepcji otwiera
  rozmowę (`talkBegin`), komentarz gra `Viewer::commentUpdate` (głos, usta, polecenia, na końcu powiedziana).
  Tekstu komentarza nie wyświetlamy – na PC też go nie ma (potwierdził użytkownik). **[zgad]** lista informacji osoby
  bez informacji PC_Hero (gra bierze ją z mapy według nazwy, `FUN_101d0e90` dwa razy).
- **Nie przeniesione:** reakcje percepcji wobec innych postaci (atak na ofiarę, ucieczka od innego NPC) poza czarami.
  Walka portu wiąże wrogość z bohaterem (`Npc::hostile`); bez osobnego wroga-postaci łowca po polowaniu zaatakowałby
  gracza.

## Strzał NPC – `_AI_Shoot` (Fix 964)

`_AI_Shoot` (0x1004a710): `Action` 0, strzała wypada z gniazda (`DropItemFromSlot`), `SetOwner(strzelec)`, bez kolizji ze strzelcem i łukiem,
`TargetDirection` z instrukcji celowania, `PathStyle` **0 dla osoby (2 dla gracza)**, `PSProjectile::Shoot`. Skrypt **nie ustawia** `HitMultiplier`:
zostaje ten z szablonu strzały (`DamageHitMultiplier`), a prędkość to `HitMultiplier` × stała `ShootVelocity` (0x10107418). Port: szablon,
a gdy go nie ma – 1 (zgadywane, log to mówi). Ruchy z pustą ręką po strzale (`_None_`) i `_AI_Reload` (= `_AI_HoldItems`): bez zmian.

## Łup skrzyń – rodzaje zestawów skarbów (Fix 1106)

`gCInventory_PS::GeneratePlunderInvFromTreasureSets` (Game.dll 0x100b71f0): raz na pojemnik (`GeneratedPlunder`),
`TreasureSet1..5` po kolei przez `gCTreasureSet_PS::GeneratePlunderInventory` (0x101b4d90), według `+0x18`
`TreasureDistribution`:

- **0 Plunder:** N = `MinTransferStacks` (+0x1c) .. `MaxTransferStacks` (+0x20) losowo; równe → ta liczba, poniżej 1 → 1.
  N razy losowy stos zestawu (ze zwracaniem), ilość `n` stosu: n > 1 → `rand % (n − n/2 + 1) + n/2`.
- **1 Unique:** spośród stosów z `GetTransactionAmount` = 0 (własny ekwipunek szablonu zestawu – jeden dla świata) ten o
  najmniejszym `GoldValue` (zbiór właściwości 0x30 = `gCItem_PS`, +0x1c = `GetGoldValue`); brak takiego → losowy.
  Ilość jak wyżej, potem `SetTransactionAmount(stos, ilość)`. To ciężkie skrzynie: kolejne otwarte dają coraz droższe
  przedmioty.
- **2 Trophy:** każdy stos; `UseType` 0x1e / 0x29 / 0x32 tylko z `Perk_TrophyTeeth` / `Skin` / `Fur` gracza.
- **6 Mining:** każdy stos, ×2 z `Perk_Mining`.
- inne: nic (`false`).
- Po zestawach: 7 % szans (`FUN_101f1760() % 100 < 7`) na `It_Carrot`, gdy encja ma zbiór 0x1e (`gCNPC_PS`) z polem +0x34
  = 0x1c (gatunek 28 `Rabbit`). Port: Fix 1804.

### Ekwipunek i łup postaci, towary handlarzy (Fix 1803–1805)

- `gCInventory_PS` encji w plikach świata: własne `TreasureSet1..5` (liczą się one, nie szablon o nazwie postaci) i stosy
  `gCInventorySlot` (`Amount`, `Quality`, `Template`, `Item` – encja założonej rzeczy, `Slot`). `Slot` 0 = w torbie (np. mapa świata
  herszta z Ardei), 4 / 15 / 16 / 17 = zarost, włosy, głowa, ciało.
- Broń: `RefreshWeaponry` (0x100ab9b0, przy wejściu w zasięg) → 0x100ac1c0: pierwszy z pięciu zestawów o rozkładzie 3
  (`Weaponry`); każdy stos `AssureItems` (jakość | 0x100 poza strzałami i bełtami, `UseType` 4 / 7), na postać `EquipStack`,
  broń jednoręczna (`UseType` 2) po jednej do każdej ręki.
- `Kill` / `Defeat` → `CleanUpPlunderInv` (0x1001c380): demon (`Species` 4) traci założone stosy; nie przywołaniec → łup z zestawów.
- Okno łupu pokazuje stos, gdy jego rodzaj (+0x50, `gEStackType`) nie jest 2 (Merchandise), a `gEItemCategory` nie jest 0 (None)
  ani 9 (Spellbook): 0x100a0b00; tak samo skupienie na ciele (`FindFocusEntity` 0x1006da20).
- Handel: `ZS_Talk` (0x10024ff0) → `GenerateTradeInvFromTreasureSets` (raz, `GeneratedTrade`): rozkład 4 `Trade_Generate` –
  min..max razy losowy stos, n/2..n; 8 `Trade_NotRandom` – wszystkie. Przy pierwszej rozmowie i ponad 24 h (0x10107678) po
  `EndDialogTimestamp`: `RefreshTradeInventory` (0x101b53d0), rozkład 5 `Trade_Refresh` – każdy stos, którego handlarz ma mniej niż
  n/2, dostaje n/2..n sztuk.

Port: `World::plunderOf`; stan Unique `World::uniqueTaken` („<zestaw>|<GUID>” → ilość), w zapisie linie `unique=`.

## Pokonanie i percepcja (Fix 1129–1131)

- `Defeat` (0x10027510), kolejność w grze: przy powodzie ataku napastnika 0/15/17/18 `EnableStatusEffects(4,false)`
  pokonanego; `StopEffect`; `ResetCharacter` (0x100247f0), `ResetInteraction` (0x10024c20), `RemoveNonCombatItems`
  (0x10024ef0), `DropHandItems` (0x10024d10); AIMode 8, `CanBePushedWhileIdle` false; gracz bije nie-`IsGuard`
  (0x10010ce0) i nie-`IsBoss` (0x10010bd0) poza powodami 17/18 → `MemorizePlayerCrime(gracz, pokonany, 2)`;
  `PSQuestManager::OnNPCDefeated`; napastnik gracz albo jego drużyna i `DefeatedByPlayer` false → `GiveXP(pokonany,
  napastnik, -1)` i `DefeatedByPlayer` true, nieprzemieniony → `LastFightAgainstPlayer` 1; pokonany gracz →
  napastnik `LastFightAgainstPlayer` 2, inaczej pokonany `CombatState` 0; `SetCurrentDestinationPoint` (0x100a7ca0),
  `CleanUpPlunderInv` (0x1001c380); `AttackReason` 0.
- `GiveXP` (0x1004e160): nic, gdy ofiarą jest gracz albo `PartyMemberType` 5; tylko napastnik gracz lub drużyna;
  poziom × 10, co najmniej 50 (stworzenie otoczenia `FUN_10010140`: 25). `Kill` (0x1001bc30) woła `GiveXP` tylko przy
  `DefeatedByPlayer` false – jedno XP za osobę.
- Port: Fix 1129 – XP przy pierwszym ogłuszeniu (`combat::killReward`, ten sam wzór), zabicie pokonanego bez XP; flaga
  `defeatedbyplayer.<encja>` w stanie rozmów (zapisywana), `Respawn` (0x100ac3c0) czyści ją z `LastPlayerCrime`.
  Fix 1130 – `LastPlayerCrime` 2 pokonanego; **[zgad]** powód 17/18 brany z pokonanego, nie z bohatera. Fix 1597
  **[nasze]**: podczas najazdu na Ardeę sojusznik bohatera (`World::raidFriendOfHero`) nie zapamiętuje ataku – ani z
  `Defeat`, ani z `MemorizePlayerCrime` skryptów. `LastPlayerCrime` zapisują w `Script_Game.dll`: 0x10037080
  (`MemorizePlayerCrime`, tylko w górę), a zerują: 0x10056770 (`MagicCharm`), 0x100602d0 (`ChangeEnclaveStatus` 0),
  0x100ac3c0 (`Respawn`); `Game.dll` ma tylko akcesory. Fix 1601 **[nasze]**: trwa to, dopóki ork
  najazdu walczy albo ucieka w promieniu 90 m od Ardei – także po `NotifyEnclave` → Ardea status 2. Omijanie ludzi Ardei przez
  ciosy bohatera (Fix 1489, 1601) i wyjątek dla samego `WeaponTrigger` (Fix 1602) usunięte w Fix 1773: `OnTouchDamage` 0x100b47b0
  uderza każdego, kogo broń dotknie, poza przypadkami z Fix 1748.
  Log: `Defeat (0x10027510): … DefeatedByPlayer, GiveXP N`, `OnEnemyKilled …: DefeatedByPlayer already - no XP`,
  `Defeat (0x10027510): MemorizePlayerCrime(the hero, …, 2 Attack)`.
- `StartSayDefeatComment` (0x10051040, z `AssessDefeat` 0x10029fb0) działa w interpreterze: komentarz według
  `GetAttitude` (StupidMotherFucker / NotBad / FriendLost / FriendWon), `random(10) > 7` → bez komentarza. Log z testu
  pokazał `StartSaySVM FriendLost`.
- Percepcja (Fix 1131, tylko opis): `AssessPlayer`, `AssessCmdFollow`, `AssessPrey` → 0x10056a80, pusta funkcja.
  `AssessAttack` (0x10031b70) wołane z `AssessTarget` (0x10031470) przy `CombatState` 1 celu; `AssessCmdAttack`
  (0x10029e70) atakuje cel gracza (tryb 3, powód 0x10) dla NPC z liderem-graczem – nadawca `SendPerceptionCmdAttack`
  (0x10031ff0) nieznany; `AssessPlayerEnterZone` (0x10030000) → `ZS_GotoPlayerZone` (port: Fix 811).
  `AssessActivePerception` wołają `OnFollowPlayer`, `OnFollowNPC`, `OnGuidePlayer`, `OnRansackBody`, `OnReactToDamage`,
  `OnGateGuard` (co `DAT_10107470` s), `OnGoto`/`OnWaitForPlayer` (każde wywołanie).

## Percepcja walki NPC–NPC (Fix 1160)

Gra nie ma osobnej ścieżki dla walki dwóch NPC: `DoLogicalDamage` (0x100b4f50) po każdym `AssessHit` wysyła percepcję
niezależnie od tego, kto bił (gracz, NPC, zwierzę):

- wynik 32 / 33 / 37 → `SendPerceptionDefeat` (0x10032600), 35 / 36 / 38 → `SendPerceptionMurder` (0x10032720),
  reszta → `SendPerceptionFightSound` (0x100322f0) z reakcją jako parametrem; self = ofiara, napastnik =
  `PSNpc::GetCurrentAttacker` ofiary.
- Odbiorcy: `Entity::GetNPCs` (postacie w ROI silnika) przefiltrowane przez `CanReceivePerceptionFrom` (0x10031c80):
  nie gracz, nie nadawca, `AIMode` ≠ 9, 8, 6, 10 (7 tylko przy param 1 – dźwięk walki), bez efektów 0x40 / 0x80, nie
  w `ZS_FetchWeapon` / `ZS_Unconscious*` (wyjątek: Wilson przy zadaniach `Wilson_KillWolves` / `Wilson_GoHunting`).
- `AssessFightSound` (0x1002a510): nic, gdy odbiorca jest napastnikiem, ma `AIMode` 2, 3 albo 4, ofiara `AIMode` 4,
  napastnik None albo `IsBoss`. Zasięg do ofiary lub napastnika 2000 cm, 4000 cm przy mieście w stanie 1 (rewolucja)
  i `GetRevolutionAttitude` 1 / 4. Członek drużyny gracza (nie czekający, bez powodów 0x11 / 0x12 i nie `IsLivestock`):
  gdy przywódca bije – `AssessTarget(ofiara, 16)`, gdy przywódca jest ofiarą – `AssessTarget(napastnik, 16)`. Reszta:
  `HasAttackReasonToWatch` (0x10010550) któregoś walczącego → człowiek `ZS_WatchFight` (cel ofiara, drugi cel
  napastnik); inaczej według `GetAttitude` do ofiary i napastnika: `IsLivestock` ofiary przy AIMode 0 →
  `AssessTarget(napastnik, 2)`; przyjaciel ofiary (nie napastnika) → `AssessTarget(napastnik, …)` z powodem według
  `AttackReason` napastnika (0/6/8/9 → 8 StopFight albo 12 Enemy, 3–5 i `IsGuard` → 3, 11/12/19 → ten sam, 13 → 12);
  przyjaciel napastnika (nie ofiary) → `AssessTarget(ofiara, …)` według `AttackReason` ofiary tak samo; panika (6) →
  `ZS_Flee` od tego, kogo się boi; człowiek niezaangażowany → `ZS_WatchFight`.
- `AssessDefeat` (0x10029fb0) i `AssessMurder` (0x1002eee0): zasięg 2000 cm (`DAT_10107480`) i wolna linia wzroku
  (`IsFreeLOS`) do ofiary albo napastnika; `AssessTarget` 16 / 8 / 13 / 2 albo `ZS_Flee` przy panice;
  `StartSayDefeatComment` (0x10051040).
- `AssessTarget` (0x10031470) kończy się `SetCurrentTarget` + `ZS_Attack` (powód w `AttackReason`).

Port:
- Ciosy, zbicia, ogłuszenia między NPC już wcześniej wołały `SendPerceptionFightSound` / `SendPerceptionDefeat` (każdy
  uczestnik walki portu ma indeks), ale wynikowe `ZS_Attack` / `ZS_Flee` wobec NPC były odrzucane („left to the port's
  fight”). Teraz w czasie tych percepcji (`Viewer::fightPerceiving`) `ZS_Attack` z celem-NPC ustawia przeciwnika
  (`World::npcForceFoe`, pole `spellFoe` jak przy Żądzy krwi, powód z `AttackReason`, bez wrogości do gracza), a
  `ZS_Flee` – ucieczkę od tego NPC (`npcFlee`). Postać z takim przeciwnikiem i sam przeciwnik dołączają do walki portu,
  `AIMode` 3 od razu (żeby kolejne ciosy nie wciągały jej ponownie).
- Fix 1217: koniec `ZS_Attack` przy „przeciwnik leży” to `Defeat` przeciwnika (AIMode 8: `ZS_Unconscious` /
  `ZS_LieKnockDown`), nie posadzenie ciosem (`ZS_SitKnockDown` – zachwianie, wstaje i walczy dalej). Wcześniej każdy
  ork posadzony ciosem kończył ataki wszystkich, a każdy następny cios w niego wciągał ich z powrotem
  (`SendPerceptionFightSound` → `AssessTarget`). Log: `… ZS_Attack_End: its foe … is down (lying: Defeat, AIMode 8)`.
- Fix 1216: osoba, którą cios bohatera obrócił przeciw niemu (`AssessAgressor` 0x10024490 → `AssessTarget` z powodem 9),
  walczy tylko z bohaterem; w stronach walki portu zostaje wśród postronnych (`Npc::heroFoeOnly`). Pozostali reagują
  tylko przez percepcje skryptów (w logu testera: cios bohatera w Hamlara – nic, cios Hamlara w Diego – Gorn
  `ZS_WatchFight`). Wcześniej przechodziła na stronę wrogów (drużyna 1) i przyjaciele z Ardei bili Hamlara.
  Log: `fight: … struck by the hero, fights him now - its foe is the hero alone … (AssessAgressor reason 9, Fix 1216)`.
- Śmierć zadana przez NPC → `SendPerceptionMurder(ofiara, zabójca)` po klatce walki (`onNpcKilled`), tak jak dla
  gracza, bez liczenia przestępstw miasta (`LastPlayerCrime` dotyczy tylko gracza).
- `GetCurrentTarget` NPC walczącego z innym NPC zwraca tego NPC (wcześniej gracza albo None).
- **[zgad]** Koniec takiego `ZS_Attack`: przeciwnik leży (AIMode 8) albo nie żyje → `ZS_Attack_End` i rutyna; dobijanie
  przy `HasAttackReasonToKill` – Fix 1610 (niżej). Przeciwnik dalej od bohatera niż `Entity.ROI` (4000; do Fix 1609:
  2500 cm portu; 9000 w najeździe) albo poza walką portu → zlecenie odrzucone.
- Koszt: percepcja idzie jak w grze, raz na cios; odbiorcy to `GetNPCs` portu (do 64 najbliższych bohatera w ROI).
  Pętle przerywa sam skrypt: odbiorca w `AIMode` 3 (walczy) albo 2 (ogląda) nie dostaje `AssessFightSound` drugi raz.
- Log: `perception: <ofiara> SendPerceptionFightSound (gEAction N, attacker <napastnik>) = …`, `perception: X ZS_Attack
  towards Y (AssessTarget, AttackReason R, SendPerceptionFightSound of A vs V)`, `perception: X ZS_Flee from Y (…)`,
  `perception: V killed by K: SendPerceptionMurder …`, `perception: X ZS_Attack_End: its foe Y is down/dead/gone`.

## SI NPC wobec NPC poza walką (Fix 1607–1612)

- **`AssessActivePerception` wobec NPC (Fix 1607):** gałęzie slotów (tabela percepcji wyżej) z celem innym niż gracz są
  wykonywane jak percepcje walki (Fix 1160): slot 7 (Panic) → `ZS_Flee` od niego, slot 6 (Predator, zdobycz) →
  `AssessTarget(…, 14 Prey)`, slot 5 (Hostile) poza drużyną gracza → `AssessTarget(…, 12 Enemy)` (członek drużyny typu 5:
  cel z innego slotu). Wynik `AssessTarget` (0x10031470) – `ZS_Attack` (`World::npcForceFoe`, cel w walce portu) albo
  `ZS_Flee` (`World::npcFlee`). Postawy z `GetAttitude` (0x1000e3b0, gatunki wyżej): ludzie i orkowie wobec potworów 4,
  wilk wobec 9/11 – 5, jaszczur (17, 39) wobec 6 – 5, T-rex wobec 14/15 – 5.
  **[nasze]** Pominięte: bitwy, które port rozdziela sam (`World::npcInPortBattle`: najeźdźca, milicja, obrońca, ork miasta
  w trwającej bitwie) i towarzysz bohatera jako cel – poza bandytami (Fix 1630, niżej). Zasięg pytania: od Fix 1616 całe
  ROI (`Entity.ROI`, 4000 cm), wcześniej 2000 cm.
- **Bandyci (Fix 1630, odczyt):** `GetAttitude` (0x1000e3b0) po wyjątkach (puste encje, bohater jako `self`, typ 3 Friend,
  `AIMode` 4 – 6) najpierw pyta `GetOutlawAttitude` (0x1000e900): `self` ze stronnictwem 7 (Outlaw), drugi nie 7 i nie 9
  (Pirate) i człekokształtny (`IsHumanoid` 0x10010f20: gatunek 0 albo 5) – 4 (wróg); to samo odwrotnie. Dopiero potem reguły
  drużyny i stronnictw. Bandyci są więc wrogami każdego człowieka i orka spoza bandytów i piratów, także bohatera i jego
  towarzyszy: slot 5 (Hostile) `AssessActivePerception` → `AssessTarget` 12 Enemy → `ZS_Attack`, a leżący wróg z powodem
  12 jest dobijany (`HasAttackReasonToKill`, Fix 1610; bohater – Fix 1411). Zabicie bandyty: `AssessMurder` świadków nic nie
  liczy (postawa do zabitego 4). Port: wszystko przez interpreter `Script_Game.dll`; wyjątek portu dla towarzysza bohatera
  nie obejmuje już par z `GetOutlawAttitude` 4. Log: `… a companion of the hero, but GetOutlawAttitude 4 … (Fix 1630)`.
- **Wrogie stworzenia (Fix 1608):** w grze stworzenie w `ZS_Ambient` ma wywołanie zwrotne `OnGoto` = `AssessActivePerception`
  (0x10086d50). Port daje każdemu wrogiemu `AIMode` 3, więc pętla percepcji je pomijała. Teraz pyta te, które nie mają celu
  w walce (`World::npcFightTarget` = −2), z `AIMode` 0 dla skryptu (`aiModeHint`). Wykonywane są tylko reakcje wobec NPC
  i ciał (`ZS_EatBody`); wobec gracza decyduje walka portu (bierze każde wrogie stworzenie do 2500 cm).
- **Zasięg (Fix 1609):** walka z percepcji (przeciwnik `spellFoe` i jego przeciwnik) obejmuje postacie do `Entity.ROI`
  od bohatera (`World::roi`, `ge3.ini`, domyślnie 4000), utrzymywane do ROI + 500 cm.
- **Dobijanie (Fix 1610):** `ZS_Attack_End` (0x1001a610) z celem w `AIMode` 8 i `HasAttackReasonToKill` (0x100103b0:
  własny cel, powód 12, 13, 19, 20) → `ZS_Attack_FinishingAttack` (0x10018860: odzywka „FinishingMove” przy człekokształtnym,
  `_AI_Parade`, potem cios). Port: atakujący trzyma leżący cel (`combat::finishesLyingFoe`), podchodzi i w 300 cm
  (`0x10107478`) zadaje `FinishingAttack` (`OnAI_FinishingAttack` 0x10041900: po `_DAT_101077a0` zabija leżącego, `FUN_10032720`).
  **[nasze]** 10 s na dojście; rodzaj bez ruchu `FinishingAttack` kończy atak; postaci `Immortal` nie dobija. Zwierzęta i potwory i tak nie ogłuszają
  (`AssessHit`: któryś nie jest człekokształtny → śmierć).
- **Cel zmieniony ciosem (Fix 1611):** `OnTouchDamage` (0x100b47b0 → 0x100b4a38) – uderzony podczas walki z innym, gdy
  uderzający nie jest dalej niż obecny cel, bierze go za cel; port przenosi to też na `spellFoe` (bohater: cel z drużyn).
- **Zabite zwierzę (Fix 1612):** `SendPerceptionMurder` (0x10032720) także po zabiciu przez bohatera stworzenia (bez orków –
  **[nasze]**, liczenie przestępstw dla miasta zamiast enklawy). `AssessMurder` (0x1002eee0), w skrócie:
  - postawa świadka do zabójcy 6 → `ZS_Flee`; do zabójcy 1 i zabitego ≠ 1, albo do zabójcy 2 i zabitego 3/4, albo zabójca
    None → `FUN_10051040` (odzywka: tylko gdy zabity był celem świadka, 80 %: `StupidMotherFucker`, `NotBad`, `FriendLost` …);
  - nic, gdy `HasAttackReasonToKill(zabójca, zabity)`, zabity ze stronnictwem 0 i gatunku 0/5/29, zabity z `AttackReason` 20,
    albo świadek z drużyny gracza (lub `gENPCType` 3) a zabójca to gracz;
  - świadek nieczłekokształtny: zabity mu przyjazny → 13 Murder; świadek człekokształtny i zabity nie: zabity przyjazny albo
    `IsLivestock(zabity, świadek)` → 2 Livestock; obaj człekokształtni: przyjazny → 13, ta sama enklawa i strona
    (`FUN_1000f620` = 1) → 8 StopFight; potem `Discovered` zabitego i `AssessTarget(świadek, zabójca, powód)`.
  Miasto liczy rodzaj z `LastPlayerCrime` świadków (1 Livestock, 4 Murder).

## Przeszukiwanie, stanie, groźba wobec NPC (Fix 1613–1616)

**`ZS_RansackBody` (Fix 1613).**
- `ZS_Attack_End` (0x1001a610), przy `CombatState` 1 i celu różnym od None:
  - najpierw dobijanie (`AIMode` celu 8, `HasAttackReasonToKill`, `CanBeKilled` → `ZS_Attack_FinishingAttack`, Fix 1610);
  - potem przywołany stwór obcego (`PartyMemberType` 5, lider nie gracz) → `Kill`;
  - potem `WantToRansack` (0x100117c0): przy zgodzie `CombatState` 0, `SetCurrentTarget` ciało, `SetTask ZS_RansackBody`;
    inaczej `CombatState` 0, `sAIWaitInstr` 2000 ms i `ContinueRoutine`.
- `WantToRansack` (0x100117c0) zwraca 1, gdy:
  - cel nie jest None i nie ma `PSNpc::PropertyRansacked`;
  - obaj spełniają `FUN_10010f20` (`gESpecies` 0 Human albo 5 Orc);
  - nie (cel to gracz i przeszukujący ma `gENPCType` 3 Friend);
  - `gEClass` przeszukującego różna od 1 (Mage) i 2 (Paladin).
  Przy zgodzie od razu ustawia celowi `Ransacked = true` (jeden przeszukujący na ciało).
- `ZS_RansackBody` (0x1001f7c0):
  - `AIMode` 1, callback `OnRansackBody`, `_AI_Goto_Ext` do ciała;
  - na miejscu dalej niż 200 cm (`DAT_10107418`) albo `AIMode` ciała różny od 8 → `ContinueRoutine`;
  - inaczej `SetTaskTime` 0, ruch `GetAni` akcji 0x42 (66) i `sAIPlayAniInstr`;
  - `It_Gold` ciała: brak → `ShitNoGold`; inaczej `RansackGold_00/01/02` (`GetRandomNumber(3)`) i `TransferAmountTo`
    połowy (całość, gdy połowa < 1) do przeszukującego;
  - znów ruch akcji 66 (wstanie), `sAIWaitInstr` 2000 ms, cel None, cel zastępczy = ciało, `SetTask ZS_FetchWeapon`.
- `OnRansackBody` (0x1001fd70): woła `AssessActivePerception`. Gdy cel nie jest None i jego `AIMode` ≠ 8 (wstał albo zginął):
  `FullStop`, cel None, `ZS_ObserveSuspect`. Bez celu ten od razu przechodzi w `ContinueRoutine`
  (log PC: Ardea_OutNovice_03 wobec bohatera, 128,8 s).
- `PropertyRansacked = false`: `Rtn_Player` (0x10086ba0, bohater wstaje) i `ContinueRoutine` (0x100a5ea0).
- Port (`npc_flee.cpp`, `World::ransackWish` / `ransackStep`): wołane przy `Defeat` NPC przez NPC (`fight.cpp`, zdarzenie
  powalenia) i przy powaleniu bohatera (pętla Fix 882, tylko gdy go nie dobijają). Złoto bohatera: `Viewer::gold`.
  **[zgad]** 3 s na kolanach. **[nasze]** porzucenie ciała po 12 s, komunikat na ekranie.

**Stanie NPC (Fix 1614).** Ta sama reguła `Game.dll` 0x100d9940 co u bohatera (Fix 1475): bez ruchu i obrotu
`GetAni` akcji 122 (Ambient) w fazie Loop, a raz na 7 (`rand() % 7 == 6`) w fazie Ambient; nowy wybór, gdy zostało ≤ czasu
przejścia i ruch jest dłuższy niż 2 przejścia + 0,1 s (0x10308130). Port: ludzie (`hero_stand_none_none_p0_ambient_loop_*`)
i każdy zestaw rodzaju z plikami `<rodzaj>_stand_none_none_p0_ambient_loop_*`. **[zgad]** przejście 0,2 s portu.

**`ZS_Threaten` wobec NPC (Fix 1615).** Slot 4 (Angry, 1000 cm) `AssessActivePerception` tylko u stworzeń. Stan jak wobec
bohatera (`ZS_Threaten` 0x10026290, `ZS_Threaten_Loop` 0x10026440):
- bliżej niż 700 cm (`DAT_101074c4`) albo `TaskTime` > 5 s (`DAT_101073f4`) → `AssessTarget` 7;
- dalej niż 1000 cm (`DAT_10107588`) → `ContinueRoutine`.
Port: `World::npcThreatenNpc`, `Npc::zoneFoe`; atak przez `npcForceFoe` (walka NPC z NPC, Fix 1160).

**Zasięg ataku na bohatera (Fix 1764).** `ZS_Attack` (0x10014480) ustawia `AIMode` 3 i idzie do `ZS_Attack_Loop`, `OnAttack` (0x100147c0) kończy go tylko przy celu None, `AIMode` 8 / 9,
intruzie, arenie, zjadaniu ciała i wodzie – odległości nie sprawdza żaden; dalekiego pościgu pilnuje czas (`FUN_10010240`). Zasięg daje percepcja: `AssessActivePerception` 2000 cm,
`AssessFightSound` 2000 cm od ofiary lub napastnika (4000 w rewolucji), `AssessMurder` i `AssessDefeat` 2000 cm z wolną linią wzroku. Port: `Npc::heroCall` (ustawia `npcAttackHero` i wynik
`AssessActivePerception` wrogiego w rutynie) → cel i dołączenie do walki w całym ROI (`combat::heroSeekRange`); bez wezwania zostaje 1500 cm [nasze]. Skrypty dostają `AIMode` 3 tylko
od walczących (`combat::hostileAiMode`). Cel na innym poziomie (`sameCombatArea`: ponad 180 cm i 0,4 odległości w pionie) nadal pomijany [nasze].

**Zasięg percepcji (Fix 1616).** Runda `AssessActivePerception` portu obejmuje postacie do `Entity.ROI` (4000 cm, `ge3.ini`),
a wrogie postacie-ludzie bez celu pytają jak wrogie stworzenia (Fix 1608).

**Nie do przenoszenia.** `ZS_Herd` (0x100971d0) i `ZS_Goblin` (0x100920d0) nie są wołane przez żadną funkcję
`Script_Game.dll` (zob. „Dzień stworzenia”).

## Nawigacja `gCNavigationMap` (`Game.dll`, Fix 1139–1144)

**`GotoStatus`** (`gCNavigation_PS` +0x21c; `SetGotoStatus` 0x1010cf30, `GetGotoStatus` 0x1010cf50). Znaczenia z
komunikatów `FindWay` (0x1012efc0) i `RunNPCNavigation` (0x10133120):

| Status | Kto ustawia | Znaczenie |
|---|---|---|
| 0 | `FindWay` / `RunNPCNavigation` | brak celów, cel osiągnięty |
| 1 | `sAIGotoStart` / `sAIGotoItlLoop` | w drodze |
| 2, 5 | `FindWay` | start w pozie `gCNavOffset_PS` / „na miejscu” (`(status != 2) - 1 & 5`) |
| 3 | `FindWay` | bohater poza nawigacją (`PlayerGotoOutOfNavArea`) |
| 6 | `CorrectDCCPositions` (0x10132a10) | cel zajęty: inny w odległości sumy promieni DCC obu → `ZS_WaitForFreeDestination` |
| 7 / 8 | `FindWay` | zła strefa albo indeks sieci startu / celu |
| 9 | `FindWay` | „Different net indices for start and destination zones” |
| 10 | `FindWay` | „Failed way detection” (zamknięte drzwi / błąd wewnętrzny) |
| 11 | `RunNPCNavigation` | „Failed to reach final destination”: droga przebyta, cel dalej niż `DAT_10308028` (nieodczytane) |
| 12, 13 | `sAIGotoStart` | (start polecenia) |
| 14 | `FindWay` | nie ma encji / strefy o ID startu lub celu |
| 15 | `FindWay` | wewnętrzne `FindWay` (0x10131090) szukało ponad 3 s („DEADLOCK PREVENTION”) → `EndGoto` daje `ZS_Deadlock` |

`EndGoto` (`Script_Game.dll` 0x10042880): 0 – `CanBePushedWhileIdle` false; 6 – `ZS_WaitForFreeDestination` (bohater:
`ContinueRoutine`); 15 – `FullStop`, punkty snu / pracy / odpoczynku na None, `ZS_Deadlock`; pozostałe – tylko nazwa do
komunikatu i wynik `IsOnDestination`. Fałsz kończy stan bez jego czynności (np. `ZS_Barbecue` 0x1008a210 skacze na
koniec); następny cel daje `OnProcessRoutine` (`CallTheNextOnProcessRoutine` 0x101205a0, po kolei do 100 postaci).

**`CanGoto`** (0x101322a0, z `Entity::CanGoto` `Script.dll` 0x10019700: bool 4 = true, bool 5 =
`GetDontUseLimitedNavPaths`): `GetZone` obu punktów (cel z odrzuceniem wewnętrznej NegZone); ta sama strefa → tak;
inaczej indeks sieci strefy (`gCNavZone_PS` +0x100) / ścieżki (`gCNavPath_PS` +0xc8) obu równy i różny od 0 → tak.
`FindWay` tylko przy bool 5. Indeksy sieci = klastry `.xnav` (3b2 strefy, 3d ścieżki).

**`GetZone`** (0x1012c620): komórka siatki `.xnav` (1) → strefy z pasma wysokości
(`CalcAbsHeightDiffFlagAndPrioFlag` 0x101178d0: średnia ± rozrzut punktów, czyli najniższy − `BottomToleranz` ..
najwyższy + `TopToleranz`; `CalcZoneHeights` 0x101179c0) i wielokąta (`Test3DPointInZone` 0x10117180), najmniejszy
`Radius`; bez strefy – ścieżki (`Test3DPointOnPath` 0x10111ad0: podwójny walec dwóch punktów i ich promieni).
Domyślne `TopToleranz` / `BottomToleranz` (`Create` 0x10117ee0: `DAT_103080fc`, `DAT_102baea0`) – nieodczytane (brak
binarki DLL); flagi `LinkInnerArea` / `LinkInnerTopArea` / `LinkInnerBottomArea` (+0x3c..0x3e, domyślnie 0):
pierwszeństwo dla punktu w paśmie, nad nim i pod nim – strefa z pierwszeństwem jest brana także poza pasmem, a po niej
tylko inne z pierwszeństwem (od Fix 1780, `rules.h` `ZoneBand` / `ZonePick`, także dla pokoi i stref z właścicielem).

**`FormatSampleName`** (`gCSVMManager`, `Game.dll` 0x1018bb90): z identyfikatora tekstu usuwa `INFO_` i składa
`INFO_<głos>_<postać>_<klucz>_<język>`. Identyfikator bez `INFO_` daje więc nagranie tak samo (Fix 1779).

**PrefPath** (`RunPreferredPath` 0x101339d0, `gCNavigation_PS::TestPreferredPathUse` 0x1010bcb0 → waga
1 / (d + `DAT_10308340`), `gCPrefPath_PSObj::TestPreferredPathUse` 0x10140bb0, `FillNextForPreferredPath`
0x1010bdc0): odcinek w strefie musi trafić w walec całej drogi (środek, `Radius`), wejście – pierwszy kawałek drogi
(walec dwóch punktów), wyjście – punkt najbliższy celu w stożku ku niemu; punkty między nimi idą przed cel.

**Wejście w ścieżkę** (`RunNavPathEnterAndExitCorrection` 0x10133d00): punkt wejścia / wyjścia przesunięty na rzut
pozycji na odcinek brzegów (`.xnav` 3d), ograniczony `DAT_103081e0` / `DAT_103085a0` (nieodczytane).

**Omijanie postaci** (`DetectEvades` 0x10134740): do 10 obrotów (strefa, NegZones, przeszkody encji), po 6. strona
odwrócona, po 8. komunikat „ping<->pong”; punkt ominięcia `gCCollisionCircle_PSObj::CalculateEvade` 0x1013b230:
prostopadle do odcinka od środka koła, promień × `DAT_10308048` (nieodczytane). Promień koła osoby – `GetDCCRadius`
(`Script_Game.dll` 0x100aa3a0): gatunek 7 → 120, `IsAmbientCreature` → 20, reszta 60.

**Port:** `World::navGetZone`, `navCanGoto`, `prefPathWay`, `dccRadius` (`src/world.cpp`), `World::canGoto`
(`src/magic.cpp`), stan 4 rutyny (`src/routine.cpp`). Zgadywane: tolerancje wysokości bez wartości w pliku (400 cm),
próg 150 cm statusu 11, zakres rzutu na brzegi 0,1–0,9, mnożnik ominięcia 1,1, suma promieni obu kół, wybór PrefPath
(pierwsza trafiona), wejście w PrefPath próbkowane co 1/16 odcinka.


## Ptaki – stada (`gCFlock_PS`, `gCBoidsAdmin`, `gCBoid` w `Game.dll`, Fix 1226)

Mewy (`Seagull_GroundFlock`, `Seagull_SkyFlock`) nie mają stanów `ZS_*` ze skryptów: porusza nimi silnik jako stado
(„boidy”). Szablon ptaka ma `gCFlock_PS` z właściwościami (domyślne z `PostInitializeProperties` 0x101ae990):
`IsGround` (stado naziemne), `SeekMemberDist` 1000, `NeighbourDist` 200, `POIVeloScale` 1, `NeighbourVeloScale` 1,
`FreeWillPropabilitySecsMin/Max` 0,5 / 2, `RoamPropabilitySecsMin/Max` 3,5 / 10, `DistanceDampener` 1, ruchy
`RoamAni`, `Roam2Ani`, `ScatterAni`, `StartAni`, `LandAni`, `PerchAni`, `FallAni`, `MoveAni`.

- `gCBoidsAdmin::RegisterFlock` (w zasięgu przetwarzania) / `FindAssembly`: ptak dołącza do stada tego samego gatunku
  w pobliżu, pierwszy jest przywódcą (`IsLeader`).
- **[nasze]** (Fix 1706, życzenie użytkownika) Ptak stada nie jest celem łuku ani czaru, pociski przez niego przelatują i nie wchodzi do walki.
- `gCBoid::AddFlock` 0x101ac900: stado naziemne zaczyna na ziemi (stan 2) na 40–200 s, stado powietrzne lata (stan 1).
- `gCBoid::CheckStateChanges` 0x101ad390: naziemne siedzi (później 20–120 s), lata 5–120 s, ląduje znów; powietrzne lata
  zawsze. Stan 3 (rozproszenie) trwa 10 s, potem wraca stan poprzedni.
- `gCBoid::CheckInterventions` 0x101ad2a0: sfera stada (środek, najdalszy ptak) do 500 cm – gdy jest w niej istota innego
  gatunku (także bohater), stado się rozprasza.
- `gCBoid::FindTravelPoint` 0x101abe90: punkt przed przywódcą z losowym skrętem (naziemne 300–500 cm, powietrzne
  1000–2000 cm, start z ziemi w górę), wznoszenie kierunku –0,2..0,2; naziemne najwyżej 80 m od miejsca startu i 15 m
  nad bohaterem; punkt 100 cm nad ziemią; do 20 prób.
- `gCBoid::Process` 0x101ab660: prędkość przywódcy – do punktu 600 cm/s plus unik; pozostałych – do środka stada
  ((środek − ja) / 100 × `POIVeloScale`), własna prędkość, unik od sąsiadów bliżej niż `NeighbourDist` ((ja − on) / 30),
  wyrównanie prędkości ((średnia − moja) / 8 × `NeighbourVeloScale`); rozproszenie z ziemi – w górę co najmniej
  300 cm/s; ograniczenie prędkości (wartość innego zestawu właściwości, bez niego 1000 cm/s).
- `gCFlock_PS::Process` 0x101af1f0: na zmianę podąża (`RoamPropabilitySecs`) i leci po swojemu
  (`FreeWillPropabilitySecs`); w locie co jakiś czas szybuje (`Roam2Ani` 2 s, opadanie 9,81·t², `DistanceDampener`),
  chyba że ziemia jest bliżej niż 150 cm.

Zgadywane w porcie: lądowanie (silnik spuszcza ptaka fizyką; port: opadanie 300 cm/s), wysokość lotu nad ziemią
(port trzyma 30 cm), ograniczenie prędkości 1000 cm/s, ciało bohatera w sferze stada liczone z 50 cm.

## Kradzież w Reddock na PC – logger miasta (21.12)

Log `g3dll-log` z loggera w trybie miasta: Ardea → Reddock, godzina gry 12:00–13:10, potem 20:00. Trzy kradzieże,
za każdym razem bohater przyłapany i powalony.

**1. Skrzynia maga w chacie Sebastiana (`G3_Object_Interact_Animated_Unique_Mage`), 156–205 s.**
- Gdy bohater wchodzi do chaty, Sebastian, a 2 s później RebWarrior_07, przechodzą w `ZS_ObserveSuspect` (patrzą na
  bohatera, `AIMode 1`).
- Bohater otwiera skrzynię (`Rtn_Player`, target skrzynia). Obaj dostają `AttackReason = 5` (UseInteractObject), wchodzą
  w `ZS_Attack`, a RebWarrior_07 mówi `HandsOff`.
- Za drugim razem bohater zostaje powalony (`DOWN`). RebWarrior_07 w `ZS_Attack_End` mówi `NeverTouchOurStuffAgain`.

**2. Skrzynia u Marla (`G3_Object_Interact_Animated_Chest_01`), 224–235 s.**
- Marlo i RebNovice_05 (strażnik) w `ZS_ObserveSuspect` 3–4 s przed otwarciem.
- Przy otwarciu oba dostają `AttackReason = 5` i wchodzą w `ZS_Attack`. RebNovice_05 mówi `HandsOff`. Obaj od razu
  przechodzą w `ZS_Attack_WaitForDialog` (`LastFightAgainstPlayer = 4`, `StatePosition` 1 → 0).
- Po ~3 s Marlo zadaje silny cios (`_AI_PowerAttack`, 22 obrażeń).
- **W chwili trafienia bohatera** trzech następnych (RebWarrior_07, RebNovice_06, RebWarrior_09) dostaje
  `AttackReason = 3` i atakuje.
- Bohater powalony. Marlo zabiera złoto (`ZS_RansackBody`, `RansackGold_01`).

**3. Kieszonkowa kradzież u RebNovice_09, 290–313 s.**
- RebNovice_02, RebNovice_09 i Javier przechodzą w `ZS_ObserveSuspect`.
- RebNovice_09 rozmawia z bohaterem: polecenia `SayGuardNews`, potem `Description` i `Excuse`; `SetSuspectComment`.
- Kradzież (`Rtn_Player`, target RebNovice_09, `_AI_TransferItem` od niego): RebNovice_09 dostaje `AttackReason = 4`,
  mówi `DirtyThief`, a enklawa Reddock zapisuje `KnownPlayerCrime = 3`.
- **1,5 s później** siedmioro mieszkańców (Reb_Babe_Peasant_01, RebNovice_10, Copper, Norris, RebNovice_02,
  RebNovice_06, Joey) dostaje `AttackReason = 3` i atakuje.
- Bohater powalony po ~4 s. RebNovice_09 mówi `FriendWon`.

**Rutyny mieszkańców Reddock (12:30 i 20:00, `ZS_*` z linii `person`):**

| Postać | Stan |
|---|---|
| Javier | `ZS_Boss_Pace` (chodzi) |
| Brenton | `ZS_Boss_Stand` |
| Marlo | `ZS_Trader_Stand` |
| Sebastian | `ZS_Study_Bookstand` |
| RebNovice_03, RebNovice_04 | `ZS_Woodwork_SawLog` |
| RebNovice_06 | `ZS_Woodwork_Repair` |
| RebWarrior_01, RebWarrior_07, RebNovice_01, RebNovice_02, RebNovice_05, Joey | `ZS_Guard` |
| Norris, RebWarrior_06, Reb_Babe_Peasant_02 | `ZS_HangAround_Bench` |
| Copper, RebWarrior_09 | `ZS_HangAround_SitGround` |
| RebNovice_10 | `ZS_HangAround_Stand` (wcześniej `_Stool`) |
| Gelford + Reddock_Rebel_01 | `ZS_Smalltalk` (Leader/Partner) przy 74700, −14000 |

`world time` z loggera to godzina gry (12.05 = 12:03). Pozycje punktów w `places` z chwili, gdy bohater wchodził do
Reddock, są błędne (punkty innych miejsc albo jeszcze niewczytane, np. `Sit_Ground at -74944,5013,-304`). Prawidłowe
są te późniejsze, np. `Smalltalk at 74731,3043,-14876`. Logger oznacza je teraz jako `far` (Fix 1313).

## Bandyci dobijają (Fix 1411)

- `GetOutlawAttitude` (`Script_Game.dll` 0x1000e900), wołana na początku `GetAttitude` (0x1000e3b0): gdy `PoliticalAlignment`
  jednej strony = 7 (Outlaw), a drugiej ≠ 7 i ≠ 9, a ta druga to człowiek lub ork (`FUN_10010f20`: `Species` 0 lub 5) → 4 (wrogi).
- Port: powód Enemy (12) dobija powalonego bohatera, gdy `GetOutlawAttitude(NPC, bohater)` = 4 (bandyci); w pozostałych
  przypadkach jak w Fix 939 (tylko po morderstwie, `GetPlayerCrime` 4).
- `ZS_Attack_End` przy powaleniu bohatera (Fix 978) tylko dla postaci w zasięgu `Entity.ROI`.

## Intruz w mieście tylko przy strefie o bezpieczeństwie 2–3 (Fix 1414)

- `GetZoneAttitudeToPlayer` (0x1000f410): właściciel strefy (`GetAIZoneOwner`) musi mieć `PSEnclave`; `SecurityLevel` 3 →
  `GetPoliticalFame(PoliticalAlignment miasta)` < 75 → 3; 2 → `PlayerFame` miasta < 75 → 3; 1 → 2; inaczej 1.
- Port: miasto bez strefy o `SecurityLevel` ≥ 2 (Vengard: 9 pokoi o poziomie 1) nie oznacza bohatera jako intruza po
  minięciu strażnika bramy.


## Ślad broni – `eCStrip_PS` (Fix 1442–1443)

`Engine.dll`:
- `eCStrip_PS::Initialize` 0x10276950 – domyślne: OffsetLeft (0,0,−100), OffsetRight (0,0,100), StartColor/EndColor (1,0,0),
  StartAlpha/EndAlpha 1, SegmentsPerSecond 10, SegmentLifeTime 1, MaxSegmentCount 10, SpawnMode 1, FinalBlend 1, Enabled.
  Pola: 0x14 StartColor, 0x24 StartAlpha, 0x28 EndColor, 0x38 EndAlpha, 0x3c OffsetLeft, 0x48 OffsetRight, 0x54 SegmentsPerSecond,
  0x58 SegmentLifeTime, 0x5c MaxSegmentCount, 0x64 SpawnMode (`eEStripSpawning`), 0x6c FinalBlend, 0x70 Texture, 0x74 Enabled.
- `OnUpdatedWorldMatrix` 0x102766c0, `OnTransform` 0x10276c20: SpawnMode 1 – odcinek przy każdym ruchu broni.
  `OnProcess(float,matrix)` 0x10276c40: SpawnMode 0 – co klatkę; 2 – co 1/SegmentsPerSecond; SegmentLifeTime ≠ 0 – skracanie
  ogona 0x10275b70 (czas/życie).
- `PushSegment` 0x10276b40: OffsetLeft i OffsetRight przez macierz broni; 0x102759c0 wstawia na początek (droga do poprzedniego
  dla każdej strony), przy pełnej pojemności 0x10275b10 usuwa najstarszy.
- `UpdateVertices` 0x10277210: 2 wierzchołki na odcinek, t = droga dotąd / cała droga (osobno lewa i prawa strona), kolor i alfa
  `Start + (End − Start)·t`, uv (t, 0) z lewej i (t, 1) z prawej.
- `ApplyFinalBlend` 0x102776a0: 6 – źródło 5, cel 2 (alfa źródła, dodawanie); 1 – 5/6; 3 – 9/3; 5 – 1/4; 7 – 1/2; 2, 4, inne – 2/6, 2/4, 2/1.
- `OnNotifyPropertyValueChangedExitEx` 0x10276590: każda zmiana właściwości (też Enabled) opróżnia ślad.

`Script_Game.dll`: `PSStrip::PropertyEnabled` = true na broni prawej ręki (i lewej, gdy `FUN_100041a0`) na początku
`_AI_Attack` 0x100381a0, `_AI_PowerAttack` 0x10047c30, `_AI_QuickAttack` 0x10048340, `_AI_PierceAttack` 0x10047210,
`_AI_HackAttack` 0x10042ee0, `_AI_SimpleWhirl` 0x1004c4a0, `_AI_WhirlAttack` 0x1004dc20, `_AI_FinishingAttack` 0x10041400,
`_AI_GetUpAttack` 0x10041bd0; false na ich końcu i w `ResetAll` 0x100247f0 (ZS_ParadeStumble, ZS_HeavyParadeStumble).
`Shoot` 0x10086450 ustawia true na wystrzelonym pocisku.

Port (`src/weapon_trails.cpp`): ślad w stanach Windup/Strike/Recover ciosu, odcinek co klatkę (SpawnMode 0/1), ostrze z
`WeaponData::bladeFrom/To` (OffsetLeft/Right albo granice modelu). Broń bez `eCStrip_PS` – ślad nasz (DoIT).

## Pochodnia w ręce (Fix 1453)

`Script_Game.dll` FUN_10002550 (wzięcie stosu do rąk; sloty: 1 prawa ręka, 2 lewa ręka; wynik do FUN_10002e50(lewa, prawa)):

- `gEUseType` 0x18 Torch: pochodnia do lewej ręki; prawa zostaje, gdy FUN_10002d80 > 0; pochodnia już w lewej → lewa pusta (schowana);
- 2 (1H) przy pochodni w lewej: pochodnia zostaje, miecz do prawej (z Perk_1H1H_1 drugi miecz nie wchodzi do lewej);
- 3 (2H), 8 (pięść), 0x33 (halabarda), 0x34 (topór): lewa pusta; 5/6 (łuk, kusza): łuk do lewej; 0xc (kostur): obie ręce;
- 9 (tarcza) i 0xf (runa): zob. kod; runa nie rusza lewej ręki.

Ruchy gry: `Hero_Stand_Torch_None_P0_HoldLeft_Begin/End`, `Hero_Stand_Torch_1H_P0..P3_Hold*`, `Hero_Stand_Torch_Potion_*`,
`Hero_Sneak_Torch_None_*` – pochodnia zawsze w lewej. Port: bez broni w prawej (życzenie użytkownika), pionowo w gnieździe
dłoni, efekt szablonu albo `eff_item_torch_01`, światło 750 cm (`src/hero_torch.cpp`).

Fix 1454 – ruchy: `Hero_Stand_Torch_None_P0_Move_*` (bez broni), `Hero_Stand_Torch_1H_P0_Move_*` (z mieczem),
`…_HoldLeft_Begin/_End` (wzięcie / schowanie pochodni), `Hero_Stand_Torch_1H_P0_HoldRight_Begin/_End` (miecz przy pochodni),
walka `Hero_Stand_Torch_1H_*` (trzecie słowo nazwy = lewa ręka, jak przy dwóch 1H), `Hero_Sneak_Torch_None`.

Fix 1455 – port (życzenie użytkownika): bez broni pochodnia w prawej ręce, ruchy `Torch_None` w lustrze (macierze kości
odbite względem płaszczyzny x = 0 ciała, kości Left ↔ Right; chód w bok i obroty zamienione); przy wyciąganiu broni do lewej.

## Stanie w miejscu – `Ambient_Loop` (Fix 1475, `Game.dll`)

- `gCCharacterMovement_PS::ProcessMovementAnimation` (0x100e1a50): prędkość ≥ 0,01 (0x10308118) w trybie ruchu 2/3/4/5/7/10
  → ruch chodu (0x100da480); obrót (|+0x15c| albo |+0x10c|/klatka ≥ 10, 0x10308188) → 0x100d9d80 (`Move_Turn90`, faza 15);
  inaczej 0x100d9940 – stanie.
- 0x100d9940: gdy slot 0 nie ma ruchu (właściciel ruchu 2/3/10/11) albo ruch stania dobiega końca (zostało ≤ czasu przejścia
  i ruch dłuższy niż 2 przejścia + 0,1 s, 0x10308130), albo zmieniła się postawa: `GetAni` (0x100dac70) z akcją 122, fazą
  `Loop` (5) albo – gdy bajt +0x20 = 0 (nigdzie nie ustawiany na 1) i `rand() % 7 == 6` – `Ambient` (16), wariant losowy (−1),
  `AmbientAction` z `gCScriptRoutine_PS` (+0x50: 0 Ambient, 1 Listen; 2 = nazwa akcji). Brak pliku: nic nowego.
- Nazwa (0x100d94b0): `<aktor>_<AniState>_<użycie slotu 2>_<użycie slotu 1>_<pozycja>_<AmbientAction albo akcja>_<faza>_N_<kierunek>_<wariant 2 cyfry>_`
  – użycia z `gCInventory_PS::GetStackFromSlot` (rodzaj użycia < 0x39), pozycja 0x19 = `GetPrimaryPoseExt`.
- Tablica faz `g_pstrPhaseString` (wypełniana w `Game.dll` około 0x10217c10): 0 Raise, 1 Hit, 2 Aim, 3 Recover, 4 Begin, 5 Loop, 6 End, 7 Full, 8 Walk, 9 Run,
  10 Sprint, 11 Far, 12 Stand, 13 StrafeL, 14 StrafeR, 15 Turn90, 16 Ambient, potem gesty rozmów (Proud, Approve…).
- Czas przejścia `GetStandardAniFadeTime` = `AnimationBlending.DefaultFadeTime` z pliku konfiguracji gry (`Engine.dll`) –
  w porcie jego własne 0,2 s.

## Kostur i runa – `Staff_Cast` (Fix 1476)

- `FUN_10002550` (`Script_Game.dll`): stosy dla rąk przy wyborze przedmiotu (lewa = slot 2, prawa = slot 1; wynik w
  0x10118ab4 / 0x10118ab8 przez `FUN_10002e50`, czytany przez `PS_Magic` w `_AI_HoldInventoryItems`). `FUN_10003340` =
  `gEUseType` slotu 2, `FUN_10003370` = slotu 1.
- Przypadek 15 (Cast, runa): runa już w prawej → lewa = slot 2, prawa = −1 (runa schowana, kostur zostaje w lewej); inaczej
  lewa = slot 1, gdy w prawej kostur (12), albo slot 2, gdy kostur w lewej, albo nic; prawa = runa.
- Przypadek 12 (kostur): kostur w prawej → lewa = kostur, prawa = −1; w prawej runa i kostur nie w lewej → lewa = kostur,
  prawa = runa; inaczej prawa = kostur (dobyty).
- Nazwa ruchu (`Game.dll` 0x100dac70 → 0x100d94b0): użycie slotu 2, potem slotu 1 → `Hero_<AniState>_Staff_Cast_…`,
  `_Staff_None_…`.

## Cięciwa i dźwięki łuku (Fix 1481)

- `PS_Ranged_PowerAim` 0x10084830 (łuk), `PS_Ranged_Reload` 0x100859a0 (kusza), `ZS_Attack_Shoot` 0x10018ed0 (NPC: łuk przy `FUN_100040f0(5,4)`, kusza przy `(6,0)` z akcją 0x2b): `Entity::StartPlayAni(przedmiot, GetResourceName + "_Cock", FUN_100042a0)`; napis `_Cock` pod 0x100fe068 (odwołania 0x1001908f, 0x10019629, 0x10050e5c, 0x10084973, 0x10085aea).
- `Shoot` 0x10086450 i `ResetAll` 0x100247f0: `RevertPlayingAni(przedmiot, DAT_100fcf04 = 100.0)`; `Shoot` startuje `eff_ani_fight_bow_shoot_01`, `_AI_Shoot` 0x1004a710 – żadnego efektu (tylko `PSProjectile::Shoot`).
- `eff_ani_fight_bow_raise_01`: `StartRuntimeEffect` na przedmiocie (łuk), zatrzymywany w `Shoot`/`ResetAll`.
- Pliki: `<model>_Cock.xmot` i `<model>_Relax.xmot` każdego łuku i kuszy; `_Relax` w skryptach nieużywany. Dźwięki `foley/ani/fight/ranged/sfx_ani_fight_bow_draw_01..10`, `…_shoot_01..08`.

## `Kill` – drużyna i Talchef (Fix 1482)

`Kill` 0x1001bc30: `LastFightTimestamp`, `StopEffect`, `ResetAll` i trzy porządki, AIMode 9; lider zabitego None; członkowie jego drużyny (`GetMembers`): jeden – `SetPartyLeader(None)`, więcej – członkowie 2..n dostają pierwszego za lidera. Bohater zabity: `GO_GameOver`. `OnNPCKilled`. Zabity o nazwie `Talchef`: `Mine_Warrior_01..03`, `Mine_Elite_01..03`, `Mine_Scout_01..02` – `SetRoutine("Mine_Attack")`. Doświadczenie (`FUN_1004e160`), gdy zabójca to bohater albo jego lider drużyny to bohater, a `DefeatedByPlayer` jeszcze nie ustawione. Potem `NotifyEnclave` (`FUN_1005ef70`), `FUN_100a7ca0`, `CleanUpPlunderInv` (`FUN_1001c380`).

## Najazd na Ardeę: punkty ataku orków (Fix 1484)

- `ContinueRoutine` (0x100a5ea0): miasto postaci ze statusem 1 i nastawieniem 1 lub 4 → `ZS_RevolutionAttack`; status 2 i nastawienie 1 → `ZS_Flee`.
- `ZS_RevolutionAttack` (0x10060bb0): `AIMode` 1, `_AI_StandUp`, `_AI_SelectWeapon`, `SetTaskCallback("OnRevolutionAttack")`, potem
  `PSNavigation::GetCurrentDestinationPoint` i `PSInteraction::GetUseType` punktu: 0x6c = 108 = `gEUseType_AttackPoint`
  (109. nazwa `gEUseType_*` w `Game.dll`) → `_AI_Goto_Ext` do punktu z argumentami 2 i 1 (tryb 2: bieg, `ForwardSpeedMax` × 1;
  typ 1), na końcu `SetState("ZS_RevolutionAttack_Loop")`. Inny typ punktu – bez ruchu.
- `ZS_RevolutionAttack_Loop` (0x10061140): nic poza licznikiem kroku – postać czeka.
- `OnRevolutionAttack` (0x10061090): cel z `FUN_1000a070`, `AssessTarget(cel, 0x13)` – walka portu (Fix 1150).
- Port: punkty rutyny (`WorkingPoints`/`RelaxingPoints`/`SleepingPoints`) orków najazdu szukane raz (pliki miasta, `sysdyn_`,
  reszta `.lrentdat`/`_shyb.node`); punkt pory dnia (zgadywane jak `planDay`), gdy `UseType` 108 – bieg tam bez przeciwnika,
  powrót po walce (Fix 1197: `ZS_Attack_End` → `ContinueRoutine` → `ZS_RevolutionAttack`).

## Najazd: wybór celu orków (Fix 1485)

`FUN_1000a070` (`Script_Game.dll`), wołana z `OnRevolutionAttack` (0x10061090), dla postaci spoza drużyny gracza z bronią
wręcz: zwraca None, gdy postać już walczy (`AIMode` 3, `CombatState` 1, cel jest); inaczej `Entity::GetNPCs` +
`SortEntityListByDistanceTo`, pętla kończy się na pierwszej postaci w odległości ≥ 2500 cm (`DAT_10107710`, `GetDistanceTo`
3D); pomija siebie, `AIMode` 6/8/9, `PSParty Waiting`, `IsSwimming`, `IsDiving`. Wróg: `GetAttitude(ja, on)` 4–5.
Wróg, którego bieżący cel to ja, z `IsFreeLOS(ja → on)` – od razu; inaczej pierwszy (najbliższy) wróg < 2000 cm
(`DAT_10107480`) z `IsFreeLOS(on → ja)`. Gałąź łuczników (`FUN_10003240` == 1) dzieli wrogów według `FUN_10008b30` i na
końcu bierze gracza w 2500 cm z nastawieniem ≥ 4 – nie przeniesiona. Powalony bohater (`AIMode` 8) wypada z listy, więc
orkowie przechodzą na kolejnych wrogów (zgodne z nagraniem PC: bohater powalony, nie dobity, potem towarzysze i niewolnicy).

## Wybór broni NPC (Fix 1487)

`_AI_SelectWeapon` (kod pod 0x10049600, rejestracja 0x100d6350) woła `FUN_1004a030`: 1 broń biała, 2 dystansowa, 3 magia.
Nie-mag (`gEClass` ≠ 1): brak celu → 1; `GetDistanceTo` < 700 (`DAT_101074c4`) → 1; < 1000 (`DAT_10107588`) → obecny tryb
(`FUN_10003240`, 0 → 1); dalej: `gEClass` 2 (paladyn) → 3, gatunek celu 1/3/48/49 (szkielet, golem, ognisty, lodowy golem)
→ 1, inaczej 2. Lodowy golem (gatunek 0x31) ma osobną gałąź (750 cm, `CanCast(600)`). Mag (klasa 1): człekokształtny cel
bliżej niż 400 – gracz dalej niż 250 i `FUN_1004a370` → magia, inaczej `CanEvade`; < 470 i tryb 1 → 1.
Tryb 2: `FindStackIndex` stosu dystansowego, brak → broń biała. Tryb 3: `FUN_10049890` (czary według imienia/gatunku).

## FUN_1000a070 – gałąź wręcz (Fix 1486)

`FUN_10001880(cel)`: NPC (bez gracza) z `CombatState` 1, `AIMode` 3 i celem = ten cel. `FUN_10008b30(cel)`: 1; dla gracza
przy bajcie ustawień 0x1ea == 1 albo 0x1eb ≠ 0: trudność 1 → 2, 2 → 3. Wręcz (tryb 1): wróg atakujący mnie – od razu;
inaczej pierwszy wróg z liczbą atakujących < dozwolonej, potem pierwszy pełny, na końcu gracz (≤ 2500, `GetAttitude` ≥ 4,
nie `AIMode` 6/8/9). Strzelec/mag: najbliższy < 2000 z `IsFreeLOS`.

- `gCCharacterMovement_PS::CalcAniVelocity` (`Game.dll` 0x100e1cd0): prędkość postaci z przesunięcia korzenia ruchu między klatkami (wygładzona), dla każdego gatunku tak samo – port: `carryTotal` = `moveLength` ruchu × `reelCarryScale` (1), także dla orków (Fix 1517); od Fix 1519 u NPC (nie u bohatera) razy `npcKnockbackScale` 0,5 – nasza zmiana na życzenie, w grze jej nie ma.

## Interpreter x86 na żywo: efekty, konsola `dll` / `prop`, plan stanów `ZS_*` (Fix 1531–1536)

> **Fix 1568:** kod portu opisany w tej części usunięty z gry na prośbę użytkownika (port gra bez interpretera DLL na
> żywo i bez przełącznika „Interpreter DLL”). Odczyty z DLL (adresy, warunki, wzory, stałe) zostają jako opis gry.

Pytanie: czy interpreter `Script_Game.dll` może czytać skrypty wprost i zmieniać wartości gry w czasie gry, i czy może
tak jak PC ustawiać animacje i efekty. Odpowiedź z pomiarów i z dekompilacji `Game.dll`:

**Pomiary** (kontener Claude, fałszywy świat `x86check`; telefon będzie miał inne liczby):
- `Script_Game.dll` 1.75: 874 skrypty po nazwie (387 funkcji, 384 stany, 55 poleceń SI `_AI_*`, 45 callbacków, 3 rutyny)
  i 21 poleceń informacji `IS_*`. Na sucho do końca 866, zatrzymane 8. Brakujących funkcji silnika 114 → 111 (Fix 1533).
- Importy: 943, z funkcją hosta 469 → 475 (Fix 1533), 12 zmiennych, bez funkcji hosta 462 → 456.
- 387 funkcji na sucho z `self` = postać: 286 do końca bez braków, 101 trafia na brakującą funkcję silnika.
- Szybkość: ok. 40 → 65 mln instrukcji x86/s (Fix 1531). `AssessActivePerception`: 5679 instrukcji i 855 wywołań silnika
  (prawie same konstruktory, destruktory, przypisania i porównania `Entity`), 140 → 93 µs; `AssessTalk` 25 → 17 µs.
  Przed Fix 1531 jedna trzecia czasu szła na dwa odczyty `steady_clock` przy każdym wywołaniu importu, a dużo na
  43–60 zapisów po 4 bajty w `fillEntity` przy każdej encji. Teraz: licznik procesora (`cntvct_el0` / `rdtsc`),
  jeden zapis całej encji, szybkie ścieżki `r32`/`w32` w obrębie strony.
- Port woła na żywo (zmiany w świecie, `scriptActs`): `AssessPlayerZone`, `AssessAgressor`, `AssessTalk`, `AssessTarget`,
  `StartSayAttackEnd`, `NotifyEnclave`, `StartSayRefuseTalk`, `OnInit` / `OnPlayerChanged` / `OnPlayerScriptFinished`,
  skrypty przestępstw (`viewer_crime.cpp`) i skrypty czarów bohatera i NPC (`FuncOnTargetHit`: `Magic*`). Razem port woła
  po nazwie 29 skryptów (reszta tylko po wynik, np. `IsDeadlyDamage`); stany `ZS_*` / `PS_*` są przeniesione do C++.

**Funkcje** (387) już działają przez interpreter. **Stany** (384), **polecenia SI** (55) i callbacki potrzebują portowej
wersji jednostki przetwarzania skryptów z `Game.dll`. Na PC wygląda to tak:
- `gCScriptRoutine_PS::OnProcess` → `gCScriptProcessingUnit::ProcessScript` (0x1016f120), co klatkę: czas stanu i zadania
  rośnie o czas klatki × lokalna skala czasu (+0x168) × `DAT_10308038`; najpierw sprawdza trwającą instrukcję SI (+0x74);
  potem pętla po wierzchu stosu: wpis stanu (bajt 1) → `gCScriptAdmin::RunScriptState`, wpis funkcji albo polecenia SI →
  `RunScriptFunction` (wpis zdjęty, gdy zwróci 1); potem `RunLocalCallback` / `RunTaskCallback`, `UpdateTaskTime` /
  `UpdateStateTime`; pusty stos → `DetectDailyRoutineTask`.
- `SetCurrentAIState` (0x1016f5b0): stos od nowa z jednym wpisem stanu; zeruje `StatePosition`, `StateTime`,
  `CurrentState`, `CurrentBreakBlock`.
- Stos `bTObjStack<gScriptRunTimeSingleState>` = {wskaźnik, liczba, pojemność}; wpis 0x18 B: +0 pozycja (int), +4 nazwa
  (`bCString`), +8 bajt „stan”, +0xc obiekt argumentów, +0x10 lokalny callback (`bCString`, przepisany z poprzedniego wpisu).
- Stany to korutyny: punkty wznowienia (`StatePosition`) mają numery z licznika globalnego `DAT_1011a058`, nadawane raz.
  Przykład: `ZS_HangAround` (0x10093de0) kładzie na stos `_AI_HoldInventoryItems` z obiektem
  `gSArgsFor__AI_HoldInventoryItems`, potem `SetState` według UseType (0x53 stołek, 0x54 ławka, 0x55 fajka wodna, 0x59
  pieczenie mięsa / siedzenie, 0x5a siedzenie na ziemi, inaczej stanie). Pierwszy krok na sucho (`dll ZS_HangAround`, Fix
  1534) zatrzymywał się na `gCScriptAdmin::RunScriptFunction`; od Fix 1537 port ma jednostkę (sekcja „Jednostka skryptów”
  niżej).
- Instrukcje SI (`Game.dll`, wołane z DLL): `sAIWaitInstr` (0x10169280: czas czekania w +0x98 / +0x9c, ustawia +0x74),
  `sAIGotoInstr` (0x10169310: nawigacja +0x128, ruch +300, `GetGoalReached`), `sAIPlayAniInstr`, `sAICombatMoveInstr`,
  `sAIPlayAimInstr`, `sAIPrepareAimInstr`, `sAIOutputInstr`. Liczba funkcji DLL, które ich używają: `sAIWaitInstr` 41,
  `sAIPlayAniInstr` 37, `sAICombatMoveInstr` 22, `sAIGotoInstr` 13, `sAIPlayAimInstr` 5; `Entity::GetAni` 38;
  `Entity::StartPlayAni` 8 (`ZS_Attack_Shoot`, `_AI_Say_Ex`, `_AI_UseInventoryItem`, `PS_Interact_Bookstand`,
  `PS_Interact_Stoneplate`, `PS_Magic_Summon_Abort`, `PS_Ranged_PowerAim`, `PS_Ranged_Reload`).
- **Animacje** idą prawie zawsze ze stanów (`sAIPlayAniInstr` z nazwą z `GetAni`), więc wymagają tej jednostki. Nazwę
  składa `gCScriptProcessingUnit::GetAniName` (0x1016f840) z części rozdzielonych `_`: drugie słowo nazwy aktora
  (`eCWrapper_emfx2Actor::GetActorName`), stan ruchu (`g_pstrAniStateString`, zestaw 0x2d), użycie przedmiotu w slocie 2
  i w slocie 1 (`g_ppszUseTypes`, indeks do 0x38, inaczej `None`; bez ekwipunku albo przy akcji 0x3c: `None_None`), poza
  (`gCNPC_PS::GetPrimaryPoseExt`, `g_pstrPoseString`; bez `gCNPC_PS`: `P0`), akcja (`g_pstrActionString`), dalsza część
  z argumentu, `N` / `O` (flaga) i reszta (kolejność argumentów w dekompilacji częściowo niepewna). Port składa nazwy ruchów
  po swojemu (`world.cpp`); ten wzór będzie potrzebny dopiero ze stanami z DLL.

**Efekty ze skryptów (Fix 1533)** – wywołania w `Script_Game.dll`:
- `EffectSystem::StartEffect` (na encji albo w miejscu z `bCMatrix`, pozycja +0x30): 28 funkcji, m.in. `ZS_RagDollDead`,
  `AssessHit`, `_AI_StartCastPhase`, `_AI_HoldInventoryItems`, `_AI_Unlock`, `GiveXP`, `MagicSummon`, `MagicAnimalForm`,
  `MagicHypnosis`, `MagicTransform`, `ReturnToBody`, `ZS_Freeze_Loop`, `ZS_Stunned`, `OnToucheBarrier`, `OnPlayerUseStack`,
  `PS_Interact_Door`, `Shoot`, `ZS_DiveIn`, `DoLogicalDamage`, `OnItemTouchesLevel`, `OnItemReceived`;
  `EffectSystem::ExistsEffect`: 1 (`OnItemTouchesLevel`).
- `PSEffect::StartEffect`: 7 (`_AI_StartCastPhase`, `MagicTeleport`, `ZS_Freeze`, `ZS_Decay`, `ZS_Hailstorm_Loop`,
  `ZS_Mist_Loop`, `ZS_Mist_NoAggro_Loop`); `PSEffect::StopEffect`: 20 (`Kill`, `Defeat`, `ResetAll`, `AssessHit`,
  `_AI_StartCastPhase`, `ZS_Evade*`, `MagicSummon`, `MagicTeleport`, `ZS_Freeze_Loop`, `PS_HUD`, `PS_Magic_FlameSword`,
  `OnExitProcessingRange`, `ZS_DiveIn`, `PS_Swim`, `OnTick` …); `PSEffect::StartRuntimeEffect`: 6 (`ZS_Attack_Shoot`,
  `AssessHit`, `_AI_Parade`, `MagicSoulTravel`, `OnEnterMagicBarrier`, `PS_Ranged_PowerAim`); `PSEffect::StopRuntimeEffect`:
  7 (`ResetAll`, `OnLeaveMagicBarrier`, `PS_Magic_Loop`, `Shoot`, `PS_Swim`, `OnTick` …).
- Inne „ustawienia w grze”: `Music::Trigger` 1 (`HandleMusicSituation`), `PSCamera` 21 funkcji (stany `PS_*`).
- `gCEffect_PS` (`Game.dll`): `StartEffect` (0x100614e0) – jeden efekt encji: ta sama nazwa nic nie robi, inna zatrzymuje
  poprzedni, zawsze `true`; `StartRuntimeEffect(nazwa, bCVector*)` (0x10061320) – mapa efektów po nazwie, `true` przy
  niepustej nazwie; `StopRuntimeEffect(nazwa, bool)` (0x100613e0) – `false`, gdy go nie ma; `StopAllRuntimeEffects`
  (0x10061440).
- Port: `World::scriptEffect` (start i stop według tych reguł; efekt idzie za postacią, `scriptEffectsTick`),
  `World::effectExists`, efekt w miejscu z macierzy. Działa tylko w skrypcie wołanym na żywo (`scriptActs`); na sucho
  wpis `did` mówi, co by się stało. **[nasze]** Miejsce zerowe albo dalej niż 100 m od bohatera jest odrzucane (log
  `scriptfx: StartEffect … no place`), bo brakująca funkcja silnika daje śmieciową pozycję. Pole `Effect` (+0x90) encji
  postaci ma teraz uchwyt (wcześniej 0, więc `PSEffect` na postaciach trafiało w pustą encję). **[zgad]** Że postać gry ma
  `gCEffect_PS`, wynika z tego, że skrypty go na niej wołają (`Kill` i `Defeat` na ofierze, `ZS_Freeze`, `_AI_Parade`);
  żaden skrypt nie sprawdza +0x90 na 0. Broń w ręku nadal bez `Effect`: `Shoot` / `ZS_Attack_Shoot` (efekty łuku) idą w
  pustą encję.

**Konsola (Fix 1534–1535):**
- `dll <Funkcja> [postać] [druga] [liczba] [live]` – funkcja na sucho (wypisuje zmiany jako `zmienia: …`) albo na żywo
  (`live`); stan albo polecenie SI – pierwszy krok od pozycji 0, zawsze na sucho (`ScriptDll::stepOnce`). Domyślnie
  `self` = bohater; jedna podana postać: ona jest `self`, bohater `other`. Wypisuje wynik, instrukcje, µs, zmiany i
  brakujące funkcje silnika (`m.missLog`, Fix 1532); log `dll: … (Fix 1534)`.
- `prop <postać|hero> [filtr]` – 112 getterów, które importuje DLL, wywołanych jak przez skrypt; typ wyniku z nazwy
  importu (`M` float w st(0), `_N` / `K` / `J` / `H` / `I` / wyliczenie w eax, `bCString` i `Entity` przez ukryty
  wskaźnik). `prop <kto> <Właściwość> <wartość>` – setter (100 importów; typ argumentu `M`, `K`/`J`/`H`/`I`, `_N`, `W4`,
  `VbCString`) od razu w grze; np. `prop Hamlar LastPlayerCrime 0`. Setter bez funkcji hosta tylko liczy wywołanie
  (komunikat to mówi). Log `prop: … (Fix 1535)`.

**Zapis (Fix 1536):** wartości, które skrypty zapisały we właściwościach postaci i bohatera (Fix 997: `Ransacked`,
`DefeatedByPlayer`, `StatePosition`, `TaskPosition` …), idą do zapisu jako `sprop=wartość indeks encja Prop@Klasa` i
wracają po wczytaniu, po `resetMemories` (postać pod tym samym indeksem, gdy ma tę samą encję, inaczej pierwsza o tej
nazwie). Silnik trzyma je w encji, więc są też w zapisie PC.

**Plan dalszych etapów** – w `Future.md` (sekcja „Interpreter i skrypty na żywo”).

## Jednostka skryptów: stany `ZS_*`, polecenia `_AI_*` i animacje ze skryptów w cieniu (Fix 1537–1550)

> **Fix 1568:** kod portu opisany w tej części usunięty z gry na prośbę użytkownika (port gra bez interpretera DLL na
> żywo i bez przełącznika „Interpreter DLL”). Odczyty z DLL (adresy, warunki, wzory, stałe) zostają jako opis gry.

Portowa wersja `gCScriptProcessingUnit` z `Game.dll` (`src/script_unit.cpp`). Jedna jednostka na postać. Obiekt jednostki
(0x200 B) i stos leżą w pamięci interpretera, więc skrypty czytają i piszą je jak na PC. Na razie tylko **w cieniu**: na
sucho, obok stanów portu, a log mówi, co skrypty zrobiłyby. Tryb `live` pokazuje na postaci tylko animacje ze skryptów.

**Obiekt jednostki** (z dekompilacji `Game.dll`; port trzyma w nim stos, resztę w strukturze C++):
- stos: +4 wpisy, +8 liczba, +0xc pojemność;
- zadanie: +0x10 nazwa, +0x14 callback zadania (oba `bCString`, konstruktor 0x10168ec0), +0x18 licznik ms callbacku.
  `RunTaskCallback` (0x1016f4e0) woła callback, gdy licznik ≥ 1000 (`DAT_10308038`), potem zeruje licznik. Liczbę callbacków
  na klatkę ogranicza `s_u32MaxTaskCallbacks`: po limicie callback czeka do następnej klatki. Port: co 1000 ms, bez limitu
  na klatkę **[brak]**;
- encje: +0x20 self, +0x3c other (`eCEntityProxy`; `SetSelfEntity` 0x1016f080, `SetOtherEntity` 0x1016f0e0).
  `GetTargetEntity` (0x1016f0a0) bierze cel z zestawu 0x1e postaci self (+0xa8). Port daje `other` = brak **[zgad]**;
- czasy: +0x5c ms zadania, +0x60 ms stanu;
- +0x64 blokada (ustawia ją tylko `DetectDailyRoutineTask(true)`), +0x68 zadanie złapane w czasie blokady (`bCString`);
- instrukcja SI: +0x74 trwająca, +0x94 bajt „zrobione”, +0x98 ms od jej startu, +0x9c limit;
- ruch (`sAIPlayAniStart`): +0x78 encja, która gra ruch (`eCEntityProxy`), +0x150 nazwa ruchu, +0x15c nakładka (1, gdy
  bajt +0x19 argumentów to 1 albo nazwa zawiera `_O_`);
- +0x168 lokalna skala czasu (`SetLocalTimeScale`);
- reszta pól (+0x108 proxy, +0x134 … +0x14c, +0x16c proxy) nieodczytana.

**Wpis stosu** (0x18 B):
- pola: +0 pozycja, +4 nazwa, +8 bajt „stan”, +0xc obiekt argumentów, +0x10 lokalny callback, +0x14 = 1000.0f
  (`DAT_100fcf48`, skrypty go nie czytają);
- nowy wpis: `FUN_101631a0` / `FUN_100126f0`;
- usunięcie: `FUN_10163230` / `FUN_10012780`. Kolejno: destruktor argumentów (vtable[0] z 0), `DeleteObject`, potem
  callback i nazwa;
- skrypt kładzie wpis przez `FUN_10012530` + `FUN_10012680`. Tablica rośnie o max(4, poj >> 3), krok najwyżej 0x400;
- wpis położony przez skrypt dostaje nazwę, bajt „stan” 0, obiekt `gSArgsFor_<polecenie>` i callback z wpisu pod
  spodem.

**`gCScriptAdmin::RunScriptFunction`** (0x101604e0):
- nazwa niezarejestrowana: komunikat, zwraca `true`, wpisu nie zdejmuje;
- inaczej woła `fn(stos, jednostka)`. Gdy wynik `al == 1`, wywołuje `FUN_101627b0` (usuwa wpis o indeksie liczba − 1, czyli
  wierzch; indeks liczony po wywołaniu, 0x101605ef) i zwraca `true`;
- `RunScriptState` (0x101603d0) zwraca `al` stanu;
- callback dostaje samą jednostkę;
- `RunScriptFunction` wołają tylko stany (250, w tym polecenia informacji `IS_*`, zarejestrowane jako stany) i polecenia
  SI (27): 615 miejsc wywołania w 277 funkcjach.

**`ProcessScript`** (0x1016f120), co klatkę:
1. Czas: ms = czas klatki × max(+0x168, eps) × 1000 (`DAT_10308038` = 1000.0). Dodawany do +0x5c, +0x60 i +0x98.
2. Gdy `CurrentTask` rutyny różni się od +0x10: `AISetTask(zadanie rutyny, false)`.
3. Trwająca instrukcja (+0x74): wywołanie `fn(0, jednostka, 0)`. Gdy dalej trwa: `RunLocalCallback`, `RunTaskCallback`,
   czasy i koniec klatki.
4. Pętla po wierzchu stosu:
   - pusta nazwa: koniec pętli;
   - stan: `SetCurrentBreakBlock(pozycja)` i uruchomienie.
     - `true`: pozycja 0. Gdy stara pozycja > 0, wierzch (już nowy) jeszcze raz, potem `RunTaskCallback` i koniec klatki.
     - `false`: callbacki i koniec klatki;
   - funkcja: `RunScriptFunction`. Przy `false` callbacki i koniec klatki, przy `true` pętla dalej.
5. Pusty stos albo pusta nazwa: `DetectDailyRoutineTask(false)`.

**Zadanie i stan:**
- `AISetTask` (0x1016ee60):
  - przy blokadzie: zadanie złapane;
  - przy `false`: `SetLastTask(CurrentTask)`, `SetCurrentTask`, `TaskPosition` 0, czyści +0x14, +0x10 = nazwa,
    `TaskTime` 0, `SetCurrentAIState`. **Nie sprawdza, czy nazwa jest ta sama**: każde `SetTask` zaczyna zadanie od nowa;
  - `gCScriptRoutine_PS::AISetTask` (0x10164350) woła je wprost.
- `SetCurrentAIState` (0x1016f5b0): stos od nowa (5 miejsc), jeden wpis stanu; zeruje `StatePosition`, `StateTime`,
  `CurrentBreakBlock`.
- `DetectDailyRoutineTask` (0x1016f6e0): pusta rutyna (+0x14) oznacza skrypt `ContinueRoutine` (`gCScriptAdmin`
  vtable+0xbc: nazwa, self, 0, 0). Zarejestrowane rutyny to tylko `Rtn_Monster`, `Rtn_Dead` i `Rtn_Player`, więc ludzie
  zawsze idą przez `ContinueRoutine`.
- Czasy: `StateTime` (właściwość rutyny +0x24) = +0x60 / 1000.0 (`UpdateStateTime` 0x1016f450); `AISetStateTime` (0x1016ed10)
  mnoży przez 1000. Port: `GetStateTime` / `GetTaskTime` jednostki w sekundach.

**Instrukcje SI** (stdcall `(argumenty, jednostka, przerwij)`, 12 B):
- `sAIWaitInstr` (0x10169280): argumenty {+0 encja, +4 ms}; trwa, dopóki +0x98 < +0x9c. Port: dokładnie tak.
- `sAIGotoInstr` (0x10169310): argumenty {+0 bajt, +4 kto (0 = od razu koniec), +8 cel, +0xc wektor, +0x18 chód,
  +0x1c rodzaj celu (1 = encja)}. `sAIGotoItlLoop` (0x1016ca70) kończy, gdy nawigacja (+0x128) ma `IsOnDestination`
  (+0x105) = 1, a status +0x21c nie jest 1 / 2. `IsOnDestination` ustawia nawigacja silnika (`RunNPCNavigation`
  0x10133120, `FindWay` 0x1012efc0).
  - Port **[nasze]**: koniec, gdy postać stoi do 150 cm (płasko) od celu albo postać portu jest na swoim miejscu (cel to
    jej punkt pracy, Fix 1548), najpóźniej po 60 s. Po dojściu jednostka ustawia `IsOnDestination` = 1, jak nawigacja
    silnika. Bez tego `ZS_Guard` szedł do punktu co klatkę od nowa.
- `sAIOutputInstr` (0x101693e0): argumenty {+0 mówiący, +4 klucz}; limit (długość + 10) × 100 ms, zawsze co najmniej
  klatka. Port nic nie mówi (na sucho).
- `sAIPlayAniInstr` (0x10169560): argumenty {+0 encja (0 = koniec), +4 druga, +8 nazwa, +0xc sekundy (limit × 1000),
  +0x10 pętla, +0x14 1.0f (`DAT_101073e8`), +0x18, +0x19 nakładka}.
  - `sAIPlayAniStart` (0x1016a360) przy `false` kończy od razu; inaczej co najmniej klatka.
  - `sAIPlayAniItlLoop` (0x1016d800): czeka, aż minie limit, potem do końca pętli ruchu (`StopAtLoopEnd`).
  - Ruch `_Begin_` w połowie długości (`DAT_10308048` = 0,5): słowo 5 nazwy (akcja, `GetWord` liczy od 0) w
    `g_pstrActionString` od indeksu 1, skrypt `GetAniStateByAction` (0x100aa030; encja, 0, akcja), wynik r ustawia
    `AniState`, gdy (r − 2) < 0x1c.
- `sAICombatMoveInstr`, `sAIPrepareAimInstr`, `sAIPlayAimInstr`, `sAIHUDWaitInstr`: w porcie **[brak]**, kończą się od
  razu (linia `not ours yet` raz na stan).

**Odczytane przy okazji (Fix 1545–1548):**
- `ContinueRoutine` (0x100a5ea0):
  - wymaga `IsGameRunning` (vtable aplikacji +0x270; `gCGameApp` z tabelą pod 0x102bea4c, funkcja 0x10013d40) i
    `!IsEditorRunning` (+0x26c). Inaczej woła `_abort`. Port dawał 0 dla całej tabeli, więc `ContinueRoutine` zawsze
    kończył się `abort` (x86check: 866 → 868 skryptów do końca, Fix 1545);
  - zadanie dnia (`FUN_100a9440`: `ZS_Smith`, `ZS_HangAround` … według `GetCurrentDestinationPoint` i jego `UseType`) daje
    każdemu z `PSParty::GetMembers(true)` (0x100a62a2 kładzie 1) poza graczem. Port: w jednostce lista zaczyna się od samej
    postaci (Fix 1546) **[zgad]**: znaczenie flagi (`Script.dll` nieodczytany).
- `_AI_Goto_Ext` (0x10042220) pyta cel o +0x28 (`PSItem`) i +0x30 (`PSNavigation`):
  - przedmiot: `PSInteraction::SetUser`;
  - postać: idzie do niej;
  - punkt: sprawdza `IsOnDestination`, a na końcu `EnableCollisionWith`;
  - przy przedmiocie i postaci ostatni krok zeruje `IsOnDestination`;
  - `FUN_10042880` (stany pytają go po Goto) zwraca `IsOnDestination`; `GetGotoStatus` 6 daje
    `ZS_WaitForFreeDestination`, 0xf `ZS_Deadlock`.
  - Port: punkt rutyny (uchwyt 0xD1) miał każde słowo `Entity` ustawione, więc był przedmiotem i postacią naraz. Teraz ma
    tylko `Interaction` (+0x1c) (Fix 1547) **[zgad]**: inne zestawy właściwości punktów.
- `ZS_HangAround_DoNothing` (0x10096f60): `_AI_StandUp`, Wait 200 ms, `ContinueRoutine`. Postać bez punktu z UseType pyta
  o zadanie co 200 ms (tak jest w grze).
- `_AI_LoopAction` (0x100375d0):
  - krok 1: dopóki `StateTime` ≤ początek + czas komendy (argumenty +0x158 i +0x15c), gra ruch pętli raz (`PlayAni`) i
    zwraca `false`; po czasie zwraca `true`;
  - krok 2: kładzie nowe `_AI_LoopAction` (z `CommandTime` = teraz) i je uruchamia;
  - każde powtórzenie to wpis więcej na stosie, a po czasie komendy cały łańcuch zwija się w jednej klatce. Strażnik
    pętli portu: wielkość stosu + 64.
- UseType punktu rutyny (Fix 1548): `PSInteraction::GetUseType` punktu (0xD1) daje `UseType` miejsca postaci z planu dnia
  portu (`World::npcPlaceUse`: `Npc::place` jak w `planDay`). Bez tego `ContinueRoutine` dawał kowalowi `ZS_Idiot` /
  `ZS_HangAround`. Z nim w próbie: kowadło 57 daje `ZS_Smith_Anvil` (`Anvil_Begin`, potem `Anvil_Loop`), łóżko 74 daje
  `ZS_Sleep_Bed`, a po nim `ZS_Sleep_Loop` (AniState `SleepBed`).

**Nazwy ruchów** (Fix 1541): `Entity::GetAni` / `GetOverlayAni` / `GetAniEx` składają nazwę wzorem `GetAniName` (wyżej):
- aktor: „Hero” dla ludzi;
- AniState: z jednostki, inaczej z portu;
- użycie przedmiotów w rękach: z ekwipunku jednostki (Fix 1549, niżej): lewe słowo to `UseType` stosu w slocie 2
  (`LeftHand`), prawe – w slocie 1 (`RightHand`); puste ręce `None`;
- poza `P0`, kierunek `Fwd` **[zgad]**: tabela kierunków nieznaleziona.

Plik ruchu w grze (`sAIPlayAniStart` 0x1016a360), kolejno:
1. `eCAnimationAdmin::GetAniVariation` (`Engine.dll`) dokleja wariant do nazwy, potem rozszerzenie ruchu
   (`GetNativeFileExt`);
2. gdy pliku brak (`IsAnimationMissed` / `QueryMotionDataEntity`): nazwa bez wariantu;
3. potem słowo 2 nazwy (lewa ręka) zamienione na `None`;
4. brak wszystkich: `AddMissingAnimation` i instrukcja kończy się od razu.

Port (Fix 1542, `World::scriptMotionFile`): pierwszy plik gry zaczynający się od nazwy, potem to samo z lewą ręką `None`.
**[zgad]** Wariant: pierwszy plik zamiast `GetAniVariation` (nieodczytane).
`StartPlayAni` / `StartPlayAniEx` / `StopPlayAni` zapisują ruch jednostki (Fix 1543; **[zgad]** pętla = nie).

**Port: cień** (Fix 1540):
- `Viewer::scriptShadowTick` co klatkę obsługuje 6 najbliższych ludzi do 25 m w rutynie: AIMode 0, żywi, nie w rozmowie,
  nie idący za bohaterem **[nasze]**;
- zadanie rutyny (`CurrentTask`) to stan portu (`Npc::task`, np. `ZS_Smith`). Zmiana w porcie daje `AISetTask`. Gdy
  skrypty trzymają inne zadanie 30 s obok portowego, jednostka wraca do portowego **[nasze]**;
- gdy `ContinueRoutine` nie ustawi zadania przy pustym stosie: zadanie portu **[nasze]**;
- jednostka działa na sucho, nic w świecie się nie zmienia. Co skrypty zapiszą o swojej postaci (wartości do 4 B), to
  czytają z powrotem z jednostki (Fix 1537); `SetCurrentTarget` też;
- log `shadow:`: każda rzecz raz na jednostkę, do 60 linii na jednostkę i 150 na minutę dla wszystkich (postać z
  `shadow <postać>` bez limitu). Co minutę podsumowanie: jednostki, instrukcje x86, ms i stos każdej;
- nowa gra i wczytanie czyszczą jednostki;
- konsola: `shadow [on|off]`, `shadow live on|off`, `shadow <postać>`.

**Przedmioty w rękach** (Fix 1549): ekwipunek jednostki (`Unit::inv`, stosy: szablon, ilość, slot, `UseType`,
kategoria) z pliku świata postaci (`World::npcItemList`: ekwipunek, potem sloty), najwyżej 250 stosów. Funkcje
`PSInventory` w jednostce działają na nim, ekwipunek portu się nie zmienia (sucho). Wzory z `Game.dll`
(`gCInventory_PS`):
- `gESlot` (napisy `Game.dll`): 0 None, 1 RightHand, 2 LeftHand, 3 EquipLeftHand, 4 Beard, 5 BackLeft, 6 BackRight,
  7 Bow, 8 Crossbow, 9 Armor, 10 Belt, 11 Amulet, 12 Ring1, 13 Ring2, 14 Ammo, 15 Hair, 16 Head, 17 Body, 18 Helmet;
- `HoldStacks(l, r)` 0x100b8370: najpierw `HoldStackRightHand(r)`, potem `HoldStackLeftHand(l)`. Stos, który był w ręce,
  wraca do swojego slotu (`GetLeft/RightEquipSlot`), potem slot ręki odpięty i stos przypięty. Port: wraca do slotu
  z pliku świata, a gdy tam była ręka – do 0 **[zgad]** (`GetLeft/RightEquipSlot` nieodczytane);
- `EquipStackToSlot` 0x100b80e0: wymaga kategorii ≠ 0 i `UseType` ≠ 0; odpina slot docelowy i dotychczasowy slot stosu;
- `UnEquipStack` 0x100b8310: fałsz, gdy stos nie jest w slocie, inaczej odpina jego slot;
- `AssureItems` 0x100b5cc0: liczy stosy szablonu i jakości (bez towaru); indeks pierwszego takiego stosu (albo stosu
  w slocie 0); gdy jest ich mniej niż trzeba – `CreateItems(brakujące)`. `AssureItemsEx`: dwa ostatnie argumenty
  pomijane **[zgad]**;
- `SplitStack(stos, n)` 0x100b5ec0: n sztuk do nowego stosu (indeks), -1 gdy stos nie ma więcej niż n;
- `FindStackIndex(slot)`, `FindStackIndex(Template, po, bez założonych)`, `GetUseType`, `GetCategory`, `GetAmount`,
  `GetSlotFromStack`, `GetTemplateItem` / `GetItemFromSlot` (uchwyt przedmiotu 0xB6 z `PSInteraction::GetUseType` i
  `PSItem::GetCategory`), `DeleteItems` / `ConsumeItems` (ilość maleje, stos zostaje), `SwapSlots`; `MergeStacks` /
  `SortStacks` / `ArrangeStacks` nic nie robią **[zgad]**;
- `Template(const Template&)`, `Template::operator bCPropertyID&` i `Template == bCPropertyID` (porównanie nazw): bez
  kopii szablonu `_AI_Enjoy` (0x1003ed84) podawał `_AI_HoldItems` pusty przedmiot;
- `eCEntity::IsRenderingEnabled` dla postaci jednostek: prawda **[zgad]**; `_AI_HoldItems` (0x10045f30) czeka, gdy postać
  nie jest rysowana.

`_AI_HoldInventoryItems` (0x10043720), argumenty +0xac (stos lewej ręki) i +0xb0 (prawej), kolejne kroki:
1. Para `UseType` (lewa, prawa) w tabeli par (`FUN_10003820`, wypełniana przy starcie DLL i w `OnInit`, wyszukiwanie
   0x10002d30). Rodzaj 0 albo 7 (para nieznana) kończy polecenie bez zmiany rąk.
2. Gdy lewy stos jest dziś w prawej ręce: `_AI_TransferItem`.
3. Odłożenie tego, co jest w rękach, a nie ma w nich zostać: `_AI_HoldLeft/RightInventoryItem_Base` z -1 albo
   `_AI_HoldInventoryItems_Base` (Action 0x2a dla `UseType` 4 i 7, inaczej 0x44).
4. Wzięcie: `_AI_HoldRightInventoryItem_Base` (gdy lewa już się zgadza), `_AI_HoldLeftInventoryItem_Base` (gdy prawa)
   albo `_AI_HoldInventoryItems_Base`. Każde gra ruch `Hold…_Begin` / `_End`, a w środku woła `HoldRightStack` /
   `HoldLeftStack` / `HoldStacks`.

W próbie: `ZS_HangAround` (`_AI_Enjoy`) bierze `It_FakeBread` do prawej (`Hero_Stand_None_Bread_P0_HoldRight_Begin`),
gra `Hero_Stand_None_Bread_P0_Use_Begin` / `_End` i odkłada; kowal przy kowadle (`PS_Interact_Anvil`, `HoldStacks`) gra
`Anvil_Begin` / `Anvil_Loop` z obiema rękami zajętymi.

Port, live: przedmioty ze slotów 2 i 1 jednostki widać w rękach postaci (`World::setScriptItems`, w `npcTools` przed
narzędziami planu dnia; log `tools: … (its scripts, Fix 1549)`).

**Ustawienie** (Fix 1550, od Fix 1552 tylko wł./wył., od Fix 1553 cała nowa praca z DLL – lista w `x86.md`): „Testy i
logi” → „Interpreter DLL”: `wyłączony` /
`włączony` (domyślnie, klucz `dllunits` w `settings.ini`, dawne 1 i 2 = włączony). Włączony: jednostki, ich ruchy i
przedmioty na postaciach oraz walka ze skryptów (etap 4). Konsola `shadow on|off` zmienia ustawienie; `shadow live
[on|off]` tylko na tę sesję. Log `dll units: … (…, Fix 1552)`.

### Etap 4: walka ze skryptów (Fix 1551)

Instrukcje walki w `Game.dll`:
- **`sAICombatMoveInstr`** (0x101696e0), argumenty: `+0` postać (0: koniec od razu), `+4` cel, `+8` `gEAction`, `+0xc`
  `bCString` faza (`g_pstrPhaseString`, `_AI_Attack` daje `Hit`), `+0x10` float szybkość (`FUN_100042a0`: choroba /
  arena). `sAICombatMoveStart` (0x1016abb0): akcja do jednostki +0x154, kierunek `Fwd` albo `Left`/`Right`/`Back` z
  iloczynu skalarnego z wrogiem, ruch `GetAniName(akcja, faza, kierunek)`; nazwa z `_Hit_` idzie dalej w
  `sAICombatMoveStartRecover` (0x1016e360); pętla `sAICombatMoveItlLoop` (0x1016dd00).
- Wołają ją: `_AI_Attack` (0x100381a0: akcja 1, faza Hit, `PropertyAction` 1, `AniState` 2, `AddStaminaPoints` −10 / −12,
  callback `OnAI_Attack`), `_AI_PowerAttack`, `_AI_QuickAttack`, `_AI_Parade`, `_AI_JumpBack`, `_AI_PierceAttack`,
  `_AI_HackAttack`, `_AI_SimpleWhirl`, `_AI_WhirlAttack`, `_AI_FinishingAttack`, `_AI_GetUpAttack/Parade`, a także reakcje
  (`_AI_Stumble`…, `_AI_Die`, AssessHit, `ZS_SitKnockDown`, `ZS_Unconscious`, `ZS_Stunned`…).
- **`sAIGotoInstr`** (0x10169310) / **`sAIGotoStart`** (0x10169b30), argumenty: `+0` jest wektor, `+4` kto idzie, `+8`
  encja celu, `+0xc` wektor, `+0x18` `gEWalkMode`, `+0x1c` rodzaj celu. Tryb chodu → tryb ruchu: 0→2, 1→3, 3→5, inne→4
  (`SetSpeedByMode` 0x100e9390: 2 → szablon +0x4c, 3 i 10 → +0x44, 5 → +0x48, 6 → +0x84, 0xd → +0x88, 0xe → 0, 4 → 1,0).
  Rodzaj 1: za encją; 2–8: punkt 100 cm (0x102baea0) od idącego w kierunku względem d (kierunek do celu): 2 od celu,
  3 d×(0,1,0) = (−dz,0,dx), 4 d×(0,−1,0), 5/6 bok z przesunięciem, 7/8 bok z odwrotnym przesunięciem. Koniec przy
  `GetGoalReached`.
- Stany `ZS_Attack_*` (tryb chodu, rodzaj): `Goto` 0x10015640 (`GetCombatWalkMode`, 1), `Sprint` 0x10015d90 (3, 1),
  `ChangePosition` 0x10015fa0 (2, 1), `GoBack` 0x100163d0 (2, 2), `StrafeLeft` 0x10016690 (2, 7), `StrafeRight`
  0x10016850 (2, 8), `TurnLeft` 0x10016ab0 (2, 3), `TurnRight` 0x10016c80 (2, 4).

Port (`src/script_unit.cpp`, `src/fight.cpp` `Brain::dllThink`, `Viewer::dllFightBridge`, `World::DllFight`):
- przełącznik włączony: do 6 postaci najbliżej bohatera do 25 m; walczący wręcz (wojownik walki portu z wrogiem, AIMode 3)
  przed ludźmi w rutynie; ich jednostka dostaje zadanie `ZS_Attack` (nowa jednostka przy wejściu w walkę);
- cios / zasłona / unik z `sAICombatMoveInstr` idzie do wojownika jako akcja portu (1 Attack, 2 PowerAttack, 3–5
  QuickAttack, 9 SprintAttack → PowerAttack, 6 SimpleWhirl, 10 WhirlAttack, 11 PierceAttack, 14 HackAttack, 15
  FinishingAttack, 16–18 Parade, 51 JumpBack), gdy wojownik jest wolny (Idle albo zasłona); koniec instrukcji, gdy wróci do
  Idle (zasłona: gdy podniesiona); inne akcje (potknięcia, śmierć) – koniec od razu, reakcje robi port;
- dojście z `sAIGotoInstr` w walce → `AttackMove`: 1 Goto (tryb chodu 3: Sprint), 2 GoBack, 3/5 TurnLeft, 4/6 TurnRight,
  7 StrafeLeft, 8 StrafeRight; ruch wykonuje blok ruchu walki portu; koniec przy pierścieniu zasięgu (Goto) albo po 90 cm /
  3 s / zablokowaniu (pozostałe);
- zasłona trzymana, dopóki skrypty są w `ZS_Attack_Parade`; `ZS_Attack_End` po co najmniej 2 s walki kończy walkę portu;
- `PSNpc::CanHit(ms)`: `g3::rules::canHit` ze znacznikiem ostatniego ciosu wojownika (`SetLastHit` skryptów też go
  ustawia); `StaminaPoints`/`Max` postaci: wytrzymałość wojownika; `GetPrimaryPose`/`Ext`: poza ruchu wojownika;
- prowadzony przez skrypty nie czeka na żeton ataku (`CombatSystem::setTokenFree`);
- `g_pstrPhaseString` (import danych `Game.dll` 0x103f7808, w interpreterze wyzerowana pamięć) wypełniony nazwami
  `gEPhase` z inicjalizatora `Game.dll` (`kPhase`): `_AI_Attack` daje `Hit`, `_AI_PowerAttack` `Raise`;
- obrażenia, trafienia, ruchy i reakcje (AssessHit) – port (wzory z DLL jak dotąd); łuk i magia – mózg portu.

Próba (`unit7`, `FIGHT=150`): `ZS_Attack` → `ZS_Attack_Loop` → miecz (`HoldRight It_Sword`) → kolejno `Attack`, `PowerAttack`,
`QuickAttackL`, `Parade`, z `CanHit` i `Wait` 100 ms między ciosami (wcześniej pętla na niedowiązanym `CanHit`).

**Port: live** (Fix 1544; domyślnie włączony od Fix 1550):
- ruch, który jednostka gra (`sAIPlayAniInstr` / `StartPlayAni`), pokazany na postaci stojącej na swoim miejscu (`walk`
  2, poza walką i rozmową): w pętli, gdy instrukcja się powtarza, inaczej zatrzymany na końcu;
- pliki wczytywane przy pierwszym użyciu na koniec `npcMotions` (najwyżej 300) i dowiązywane do szkieletów
  (`World::bindNewMotions`, także w pamięci układów `boundCache`).

**Brak / zgadywane w jednostce:**
- **[brak]** instrukcje celowania (`sAIPrepareAimInstr`, `sAIPlayAimInstr`); walka tylko wręcz (Fix 1551); druga encja `PlayAni`; skala czasu +0x168 (= 1); `other` (brak); ruch
  postaci (Goto tylko czeka na port); `GetLeft/RightEquipSlot` (Fix 1549: slot z pliku świata);
- **[zgad]** argumenty `StartPlayAni` (`VbCString`, int, bool, float, …: kolejność z nazwy importu); kierunek `Fwd`; poza
  `P0`.

**Pomiary** (kontener Claude, program próbny z jedną postacią; telefon będzie wolniejszy):
- 60 s gry jednej jednostki: `ZS_HangAround` ok. 227 tys. instrukcji x86, `ZS_Guard` 205 tys., `ZS_Smith` przy kowadle
  ok. 49 tys. na 10 s;
- `ZS_Sleep` bez łóżka 3,1 mln: stan co klatkę od nowa, tak też w grze bez punktu;
- czas procesora: 0,03–0,09 s na minutę gry jednej jednostki;
- x86check: 868 / 874 do końca (było 866), zatrzymanych 6 (było 8), brakujących funkcji silnika 89 (było 111). Importy z
  funkcją hosta: 532 (było 475; nakładka właściwości jednostki dowiązuje też gettery bez funkcji hosta, a te poza jednostką
  nadal zgłaszają brak).


## Walka z DLL: profil walki, przejścia ruchów, ragdoll (Fix 1554–1556)

> **Fix 1568:** kod portu opisany w tej części usunięty z gry na prośbę użytkownika (port gra bez interpretera DLL na
> żywo i bez przełącznika „Interpreter DLL”). Odczyty z DLL (adresy, warunki, wzory, stałe) zostają jako opis gry.

Działa tylko z przełącznikiem „Interpreter DLL” (`settings.dllUnits`, `World::setDllCombat`). Wyłączenie przywraca
wartości portu.

### Profil walki wręcz (Fix 1554, `FightImpl::applyDll`)

- **Zatrzymanie klatki:** w grze go nie ma. `SetTimeScale` w `Script_Game.dll` wołają tylko `ZS_RagDollDead`
  (0x1001c4a0, 0,35 przy trybie ruchu 7), 0x10056440 i `ZS_Freeze` (0x10058fd0). `hitstopHit/Block/Kill` = 0.
- **Odrzut żywych:** tylko ruch zachwiania (`gCCharacterMovement_PS::CalcAniVelocity`, `Game.dll` 0x100e1cd0, cały
  ruch korzenia). Pchnięcie żywego (Fix 490) i połowa odrzutu NPC (Fix 1519) to dodatki portu: wyłączone.
- **Trafienie:** ostrze dotyka kapsuły `WeaponTrigger` celu (kapsuła ruchu powiększona o 100 cm, Fix 1172), nie kości.
  Trafienia w kości (Fix 491, 1515) wyłączone.
- **Cel gracza:** ±45° azymutu i elewacji (0x10107718), inaczej ostatni cel do 500 cm.
- **Siadanie od ciosu:** `OnHit` (0x1002ce6e) sadza człowieka i orka przy sile 4+, bez względu na to, kto jest
  trafiony i jakim ruchem. Ork pada dopiero bez życia. Zmiany z Fix 1498 wyłączone.

### Przejścia ruchów (Fix 1555)

- `eCAnimationAdmin::Initialize` (`Engine.dll`) czyta z archiwów `G3_Ani_Blendings.txt`:
  - bez `*Version 1` plik jest pomijany;
  - wpis to `*Entry-> <nazwa> <liczba> <liczba>`;
  - klucz to nazwa do znaku `%`, wielkimi literami; przy powtórzeniu zostaje pierwszy wpis.
- `GetAniIntroBlending` (0x100213a0) i `GetAniExtroBlending` (0x10021450) szukają klucza w dwóch mapach (+0x28 i +0x38).
  Wynik to bajt / 15,0 (0x10488808), czyli klatki przy 15 kl./s. Bez wpisu: domyślne +0x58 = 0,2 s (0x10426ddc).
- `sAICombatMoveStart` (`Game.dll` 0x1016abb0): ruch `_Begin_` przejmuje w 0,1 s (0x102baeec), inny w min(wyjście
  starego, wejście nowego). Poza walką port bierze wejście nowego ruchu.
- **[zgad]** pierwsza liczba wpisu to wejście, druga wyjście.
- Fix 1562: lista `probki.py` użytkownika nie zawiera żadnego pliku z „blending” w nazwie, więc w danych gry nie ma
  `G3_Ani_Blendings.txt`. `Initialize` zapisuje wtedy „Can't open G3_Ani_Blendings.txt !” i mapy zostają puste, więc
  każdy ruch przechodzi w czasie +0x58.
  - +0x58 ustawia `Invalidate` (0x10020910) na 0,2 s (0x10426ddc).
  - Ustawiacz `SetStandardAniFadeTime` (0x100214f0) nie ma wywołań w `Engine.dll`, `Game.dll` ani `Script_Game.dll`.
  - `ge3.ini` `[Engine.Setup]` `AnimationBlending.DefaultFadeTime` silnik czyta do `eSSetupEngine` +0xe0
    (`OnInitializeEngine` 0x1000c3e0), ale nic go stamtąd nie przekazuje. `PhysicControllerDistance` (+0xe4, domyślnie
    2000, 0x104885b4) tak samo. W porcie `DefaultFadeTime` tylko w logu, `PhysicControllerDistance` nieczytane.
  - Ruch `_Begin_` w `sAICombatMoveStart` dostaje 0,1 s. Port trzyma nazwy małymi literami, więc szuka `_begin_` (przed
    Fix 1562 warunek nie działał).

### Ragdoll (Fix 1556)

- `AssessHit` → `ZS_RagDollDead`. W trybie DLL zabity NPC zawsze dostaje ragdolla, od razu (bez Fix 1522).
- `ZS_RagDollDead` (0x1001c4a0) woła `eCVisualAnimation_PS::AddForceAtPos` (`Engine.dll` 0x10031c40). Siła zależy od
  `gEUseType` tego, co zabiło: 4 Arrow – 7000 (0x10107748), 7 Bolt – 10000 (0x1010774c), inne – 15000 (0x10107750).
  Kierunek to oś „do przodu” pozy (wiersz +0x20), miejsce to pozycja tego, co zabiło.
- `FUN_100415c0`:
  - przechodzi po ciałach fizyki ragdolla (liczba +0x18, tablica +0x14);
  - pozycja ciała × 100 (0x10488468) daje cm; wybiera ciało najbliższe miejsca siły;
  - woła `NxActor::addForceAtPos(siła, miejsce × 0,01, NX_FORCE)` (vtable +0x104) tylko dla niego;
  - pomija wszystko, gdy ustawione są flagi +0x120 / +0x121.
  - Jednostki PhysX to metry (0x105e5d6c = 0,01).
- ~~Port: prędkość całego ciała = siła × 1/60 s / 80 kg (melee 312 cm/s, bełt 208, strzała 146), rozłożona od
  najbliższego węzła na resztę wagą 1/(1+d/30 cm) (suma pędu zachowana). Bez podrzutu. **[zgad]** krok, masa, rozkład,
  kierunek (kierunek ciosu portu).~~ Zastąpione w Fix 1559 (impuls bryły sztywnej, ostrze broni, masa szablonu – niżej).
- Sprężyny stawów: właściwości `eCVisualAnimation_PS` `BoneJointSpringEnabled` (bool, +0x4c), `BoneJointSpring`
  (float, +0x50), `BoneJointSpringDamping` (float, +0x54); settery `Engine.dll` 0x1000a610 / 0x1000a640 / 0x1000a670.
  Port czyta je z bloku właściwości encji postaci (`NpcEntry::jointSpring*`). Wyłączone – ciało bezwładne, włączone –
  mięśnie portu. Siła tylko w logu. **[brak]** przeniesienie na rozwiązywacz portu: sterownik Novodex z
  `SetRagDollEnabled` (0x100323f0 → `FUN_1003d120`) nie jest jeszcze zbadany. (Fix 1559: sprężyny 20050 trzymają pozę ruchu upadku.)
- Log: `fight dll: …`, `ani blend: …`, `ragdoll dll: …`.

## Walka z DLL, dalej: jednostki, ragdoll, głowa, ruchy walki (Fix 1557–1561)

> **Fix 1568:** kod portu opisany w tej części usunięty z gry na prośbę użytkownika (port gra bez interpretera DLL na
> żywo i bez przełącznika „Interpreter DLL”). Odczyty z DLL (adresy, warunki, wzory, stałe) zostają jako opis gry.

### Jednostki walki (Fix 1557–1558)

- Log 24.12 (najazd na Ardeę): jednostki skryptów walczących powstawały i znikały po 0–21 klatkach (zwiadowcy orków 42
  razy). Przyczyną był ranking 6 najbliższych zmieniający się co klatkę. Każda nowa jednostka zaczynała `ZS_Attack` od
  początku, z wyciąganiem broni (`HoldRight_Begin` / `_End`, 360 + 400 ms). W całej walce było ok. 10 ciosów ze skryptów.
- **[nasze]** Prowadzona jednostka zostaje, dopóki postać jest wśród 10 najbliższych walczących i do 1,5 s bez wroga
  portu. Budżet 6 jednostek zostaje.
- `ZS_Attack_End`: gdy port znów ma wroga dla postaci, a jednostka siedzi w `ZS_Attack_End` co najmniej 1 s, jednostka
  zaczyna `ZS_Attack` od nowa. Koniec walki zgłaszany jest portowi raz.
- Fix 1558: w ekwipunku jednostki (`npcItemList`) jest broń z zestawów skarbów (w grze kładzie ją tam `AssureItems` przy
  pojawieniu się postaci). Dzięki temu `ZS_Attack_Loop` (`HoldRightStack`) wyciąga topór orka zamiast pięści.

### `ZS_RagDollDead` w całości (Fix 1559)

`ZS_RagDollDead` (`Script_Game.dll` 0x1001c4a0):
- Gałąź „z przedmiotem” (to, co zabiło, ma właściwość interakcji: +0x70): siła = oś „do przodu” pozy przedmiotu (wiersz
  +0x20) × 7000 (Arrow, 0x10107748), 10000 (Bolt, 0x1010774c) albo 15000 (inne, 0x10107750), w miejscu przedmiotu.
  - Broń w ręku: miejsce to rękojeść w dłoni, kierunek wzdłuż ostrza. W porcie: odcinek ostrza `WeaponBlade` (rękojeść →
    czubek, oś Z broni).
- Gałąź „bez przedmiotu” (pięści, pazury). Siła zależy od akcji napastnika (`PropertyAction`):

  | Akcja | Siła | Adres | Wysokość | Adres |
  |---|---|---|---|---|
  | inne | 15000 | 0x10107750 | 150 cm | 0x10107738 |
  | PowerAttack (2) | 17000 | 0x10107734 | 180 cm | 0x10107730 |
  | Quick (3–5) | 10000 | 0x1010774c | 80 cm | 0x1010756c |
  | Pierce (0xb) | 5000 | 0x1010772c | 0 cm | – |
  | Hack (0xe) | 20000 | 0x101076c4 | 80 cm | 0x1010756c |

  - Kierunek: od napastnika do miejsca ofiary podniesionego o wysokość z tabeli. Siła działa w tym miejscu.
  - Ludzie i orki dostają siłę w całości (0x1001cf3d).
  - Szkielet (`gESpecies` 1) dostaje × 0,4 (0x100fcf08).
  - Małe zwierzęta (`FUN_10010140`: `gESpecies` 0x18–0x1c, 0x1e–0x20, 0x23–0x25, 0x2a–0x2f) dostają × 0,4, a miejsce
    jest pod nimi: wysokość × −2,0 (0x101075a0).
- `Smn_HeatWave` / `Smn_Meteor`: siła promieniowa 80000 (0x10107740) × (1 − odległość / 500 cm, 0x10107420), poniżej 0,2
  (0x10107558) brak. W porcie jeszcze nie zrobione (`x86.md`).
- Potem, w trybie ruchu 7 (pływanie): `SetTimeScale` 0,35 (0x10107724). Stan `ZS_RagDollDead_Loop`: gdy prędkość 0,
  wyłącza `DCC` i ustawia grupę zderzeń 13.

Port:
- impuls = siła × 1/60 s;
  - krok: domyślne `PhysicFPS` 60 (0x105e36a4), `eCPhysicsScene::SetSimulationFPS`;
  - masa: `TotalMass` szablonu postaci;
- impuls przyłożony w węźle najbliższym miejsca siły. Pominięte są węzły bez ciała PhysX: `Slot_*`, `_End`, palce, twarz
  **[zgad]**;
- ruch bryły sztywnej:
  - prędkość środka v = J / M;
  - obrót ω = I⁻¹ (r × J); I to tensor bezwładności węzłów o równych masach **[zgad]**;
  - ziemia pod stopami nie przepuszcza (impulsy w górę w węzłach do 5 cm od najniższego, 4 przejścia) **[nasze]**,
    zamiast kontaktu PhysX;
- sprężyny stawów:
  - `BoneJointSpring` 20050 to domyślne silnika (konstruktor `eCVisualAnimation_PS`, 0x10488800); tłumienie 0,001;
  - napęd stawu PhysX ciągnie kość do pozy z animacji; przy takiej sztywności kończyny trzymają pozę ruchu upadku
    (`c.mats`, jak mięśnie z Fix 1503), a ciało leci i obraca się tak, jak dał impuls (dopasowanie kształtu obrócone
    rozkładem biegunowym, także w powietrzu);
  - udział na krok 1 − exp(−ω₀ h), ω₀ = √(k / I) **[zgad: I węzła = jego masa × (30 cm)²]**: 0,996 dla 80 kg na 40
    węzłów;
  - wyłączone sprężyny: ciało bezwładne;
  - mięśnie portu (Fix 1503–1514) w trybie DLL wyłączone;
- „Leży na ziemi”, gdy węzeł klatki piersiowej jest do 45 cm od podłoża. Od tej chwili hamowanie poślizgu jak w Fix 1516.
  Wcześniej trą tylko węzły dotykające ziemi.
- Log: `ragdoll dll: X AddForceAtPos F (…) at the node N d cm from its place: M kg, the body V cm/s (up …), turning W
  rad/s, its nodes up to … cm/s, the ground took … kg m/s; joint springs 20050: its limbs held to the pose of its fall
  motion, 0.996 a step (ZS_RagDollDead, Fix 1559)`.

### Trafienie w głowę po kości (Fix 1560)

- `AssessHit` (0x1002b580), przy 0x1002bb6x: gdy kształt zderzenia pocisku ma typ 100, `PSCollisionShape::GetTouchingBone`
  daje nazwę kości.
  - Gdy nazwa zawiera `_Head` (`bCString::Contains(…, 0)`, z wielkością liter), cios × 2.
  - Dotyczy każdego gatunku, nie tylko ludzi i orków.
- Port w trybie DLL: trafiona kość to węzeł szkieletu najbliższy torowi pocisku. Pominięte są węzły `Slot`, `_End`,
  palce i twarz **[zgad]**: kształty kości nie są czytane.
  - Dotyczy NPC (`rayPerson`) i bohatera (`rayHero`).
  - Log: `ranged: … struck X in the head (the bone …, N cm from the ray: "_Head", the blow x 2, Fix 1560)`.

### Ruchy walki ze stałą prędkością (Fix 1561)

- `sAICombatMoveStart` (`Game.dll` 0x1016abb0) czyta słowo 13 nazwy ruchu (podział `_`, np. `…_n_fwd_00_%_00_p0_200`)
  jako odległość w cm (`bCString::GetFloat`).
  - Czas ruchu: `GetMaxTime` / prędkość instrukcji (+0x10).
  - Prędkość = odległość / czas, kierunek do celu (+0xfc). Dla potknięć (gEAction 0x19–0x1c, 0x20–0x22, 0x24–0x26) z
    `Fwd` w nazwie kierunek jest odwrócony (× −1, 0x1030805c).
  - Prędkość trafia do `EnableCombatMovementFromSPU` (0x100ea0c0, składowa Y = 0).
  - `ProcessControledTranslation` (0x100e2410) dodaje ją co klatkę bez zmiany. Ruch staje, gdy tryb ruchu w następnym
    miejscu nie jest 3 ani 10, albo przy celu ataku (+0x394).
- Odległość potknięcia orka 200 cm jest więc z gry, ale gra pokonuje ją równo: 325 cm/s przez 615 ms.
  - Port niósł ciało krzywą 1 − (1 − u)³: na początku 3 × szybciej niż średnio (975 cm/s). Stąd wrażenie zbyt mocnego
    odrzutu.
  - W trybie DLL `Tuning::combatMoveLinear`: stała prędkość dla każdego ruchu walki (krok ciosu, potknięcie, odskok).
  - Test: `combat_check` (Fix 1561).

## `ZS_Attack` ze skryptów: linia wzroku, uniki, miejsce atakującego, wybór broni (Fix 1563–1567)

> **Fix 1568:** kod portu opisany w tej części usunięty z gry na prośbę użytkownika (port gra bez interpretera DLL na
> żywo i bez przełącznika „Interpreter DLL”). Odczyty z DLL (adresy, warunki, wzory, stałe) zostają jako opis gry.

Log 24.12 (nowa gra, napad na Ardeę, przełącznik „Interpreter DLL” włączony): 6 postaci prowadzonych skryptami (Gorn,
Milten, Diego, Hamlar, dwaj wojownicy orków) stało ok. 10 s w `ZS_Attack_Goto` bez ciosu. Ork „puszczony” dopiero po
wypadnięciu z 6 jednostek, kiedy przejęła go walka portu. Interpreter zgłaszał brak `IsFreeLOSKneeHeight` (14 ×),
`CanEvade` (14 ×) i `GetGotoStatus` (2 ×).

### Wybór ruchu (`Script_Game.dll`)

- `OnAttack_Goto` (0x100158c0), lokalne wywołanie co klatkę:
  - co 1 s (`StatePosition`) `OnAttack` (`FUN_100147c0`);
  - cel `None` → `ZS_Attack_End`;
  - sprawdzenie ucieczki;
  - `SelectCombatMove` (`FUN_1004ec30`): ciosy → `StopAIGoto` i stan ciosu, reszta → dalej idzie.
- `SelectCombatMove`:
  - `AIMode` 8/9 → 0;
  - rodzaj broni (`FUN_10003240`): 3 → `FUN_10050550` (magia), 2 → `FUN_10050370` (łuk);
  - wręcz według `PSNpc.CombatState`: 0 → `FUN_1004ffb0` (bierna), 1 → `FUN_1004ee00` (czynna).
- Linia wzroku `FUN_1004e8d0`:
  - do 200 cm (0x10107418, double 200) `IsFreeLOS`;
  - dalej `IsFreeLOSKneeHeight`.
  - Pierścień walki portu to max(rA + rT + 10, 0,6 × zasięg + rA + rT), ok. 205 cm. Brak funkcji oznaczał więc: nigdy
    nie widzi celu, nie atakuje (w logu 218 i 223 cm; ruszyło dopiero przy 188 cm).
- Bierna SI `FUN_1004ffb0`:
  - własny cios (`FUN_10006e60`) tylko jako odpowiedź na ruch przeciwnika (`PSRoutine.Action` 1–6, 9, 10, 11, 14),
    w zasięgu i z linią wzroku;
  - inaczej odległość < 350 (0x10107720, float) → 0x35 (w tył), > 450 (0x101077a8, double) → 0x34 (do celu);
  - pomiędzy: obrót 7 / 8, jeśli `FUN_10004f80` pozwala (`CanEvade`), inaczej 0x32 (czekaj).
- Zasięg ataku `FUN_1004e940`:
  - klasyczna SI (`eSSetupEngine` +0x1eb == 0): 200, dla gatunków 7 / 0x15 / 0x34 300;
  - rozszerzona: tabela według gatunku;
  - do tego długość ruchu `FUN_100aa270` (−1 → 0x78).

### Miejsce atakującego (`CombatState`)

- `FUN_100014f0` (z `OnAttack`, gdy `CombatState` == 0):
  - `FUN_10001880` liczy napastników celu: `GetNPCs` z `CombatState` 1, `AIMode` 3 i tym samym celem;
  - `FUN_10008b30` to największa liczba napastników: 1, na bohatera 2 (trudność 1) albo 3 (trudność 2), gdy
    `eSSetupEngine` +0x1ea == 1 albo +0x1eb ≠ 0;
  - mniej → `CombatState` 1;
  - pełno → zabiera miejsce napastnikowi z `AIMode` ≠ 3 albo dalszemu niż własna odległość + 100 (0x10107440,
    double) i dalej niż 75 (0x101076b8, float) od siebie; tamten dostaje 0, ten 1; nikogo takiego → 0.
- Port (Fix 1564):
  - zapis i odczyt właściwości innej postaci z jednostką skryptów idzie do jej jednostki (wcześniej ginął);
  - postać bez jednostki: odczyt „walczy z bohaterem” (zgadywane);
  - `PSRoutine.Action` innej postaci: ostatni ruch walki portu (`Brain::lastMove`); bohater: blok 16, zamach / cios /
    powrót według `combat::gameAction`.
- Fix 1565: bajt +0x1eb (`[Game] AIMode`) = `World::aiModeCP`, jak walka portu (przy wyłączonym przełączniku 0).

### Funkcje silnika (Fix 1563)

- `IsFreeLOSKneeHeight` (`Script.dll` 0x10018e40):
  - `TraceRayFirstHit` z maską 9 od postaci do drugiej, obie pominięte, obie podniesione o `StepHeight`
    (`gCCharacterMovement_PS` +0x1c) + `DAT_10036b80` (bez ruchu postaci `DAT_10036b78`);
  - wynik: brak trafienia;
  - port: promień walki portu 50 cm nad stopami (stałe nieodczytane, potrzebny plik `Script.dll`).
- `CanEvade` (0x10018820) → `GetEvadeDestination` (0x10018870):
  - kierunek do drugiej postaci, płaski, znormalizowany (brak: „do przodu” macierzy świata);
  - `gEDirection` 1 d, 2 −d, 3 d × (0,1,0), 4 d × (0,−1,0), 5 / 6 bok + d, 7 / 8 bok − d (znormalizowane);
  - razy `DAT_10034274` (port: 100 cm, zgadywane), od miejsca postaci.
- Potem `gCNavigationMap::CanEvade` (`Game.dll` 0x10132650):
  - `CanGoto` do punktu;
  - `GetZone` punktu musi dać 1;
  - w strefie: `TestStretchAgainstNegZones`, `TestStretchAgainstCollCircles`, `TestPointAgainstDCCs`;
  - na ścieżce: tylko `TestPointAgainstDCCs`;
  - `TestPointAgainstDCCs`: punkt zły, gdy bliżej niż promień drugiego koła + własny od innego włączonego koła
    (`GetDCCRadius`: gatunek 7 → 120, otoczenie → 20, reszta 60).
- Port (`World::canEvade`):
  - `navCanGoto`;
  - promień świata statycznego 50 cm nad ziemią wzdłuż odcinka i ziemia w punkcie, zamiast ujemnych stref i kół
    zderzeń (zgadywane);
  - koła innych postaci (różnica wysokości < 200 cm) i bohatera (60).
- `GetGotoStatus` (0x10009e20 → `gCNavigation_PS` +0x21c):
  - port: 1, gdy jednostka idzie (`sAIGotoInstr`), inaczej 0; bez nawigacji 0xc;
  - stanów 6 (`ZS_WaitForFreeDestination`) i 0xf (`ZS_Deadlock`, `FUN_10042880`) port nie daje.

### Wybór broni (Fix 1567)

- `ZS_Attack_Loop` (0x10014d70) uruchamia `_AI_SelectWeapon` (0x10049600):
  - `FUN_1004a030` daje rodzaj walki (próg odległości 700, 0x101074c4, float);
  - wręcz: `FUN_10049e50`, czyli stosy według slotów (`FindStackIndex` gESlot 1, 2, 5, 6) i `FUN_1000c1b0`.
- `FUN_1000c1b0` (ludzie i orkowie) przechodzi stosy: `GetCategory` == 1, nie `IsStackMerchandise`, według `UseType`:
  - 2 (jednoręczna): nie ork (wyjątek: Angar, sojusz 5 → dwie bronie: `SplitStack`, sloty 6 i 5);
  - 3 / 0x33 / 0x34: ork tylko z `_Orc` w nazwie, człowiek tylko bez (`Entity::GetName` przedmiotu i
    `bCString::Contains(…, 0)`); wybrana broń → `EquipStackToSlot(…, 6)` (BackRight);
  - 9, 0xc: nie ork.
  - Bez broni: `FUN_1000b4c0` (niewolnicy, rozruch obozu), `FUN_1000b190` (trol), `FUN_1000b200` – broń naturalna
    gatunku, u ludzi i orków `Fist`.
- Błąd portu:
  - `GetName` uchwytu stosu jednostki dawał pusty napis;
  - nazwy przedmiotów szły z indeksu archiwów małymi literami (`it_axe_orc_01`);
  - skutek: ork zawsze z pięściami.
- Teraz `GetName` stosu = nazwa szablonu, ekwipunek jednostki z pisownią z archiwum (`Vfs::originalName`,
  `World::itemGameName`).
- Sprawdzenie bez gry: `x86check <Script_Game.dll> --fight` (`X86_ORCITEM=it_axe_orc_01` – dawny wynik `Fist`).

### Symulacja `x86check --fight` (Fix 1566)

- Dwie postacie, człowiek (gatunek 0) i ork (5), cel nawzajem, walka 10 s z prawdziwymi skryptami `ZS_Attack`.
- Most jak `Viewer::dllFightBridge`:
  - chód do celu 450 cm/s do pierścienia 205 cm;
  - w bok / w tył 150 cm/s;
  - ruch walki 0,5 s.
- Wyniki przy 205 cm:
  - `X86_OLD=1` (stan sprzed Fix 1563): 0 ciosów u obu;
  - po Fix 1563–1565: 16 (człowiek) i 7 (ork) w 10 s.
- Przy 500 cm: dojście i pierwszy cios po 0,3 s.

## Wysokość postaci nad podłogą (`gCCharacterMovement_PS`, Fix 1646)

Gra co klatkę, także gdy postać stoi (`CheckChangedMovementStates`, `Game.dll` 0x100e5cd0):

1. `FindFloorWaterCeiling` (0x100eb030): promień w dół ze stóp podniesionych o `StepHeight` + 2 (0x10308118). Gdy nic nie
   trafi, drugi z wysokości postaci, a na końcu z 400 cm nad stopami (0x10308098, ostrzeżenie „did not find a
   ground-entity”). Bez podłogi grawitacja postaci jest wyłączana („lost ground for nsc”).
2. Podłoga niżej niż `StepHeight` (przy ślizgu 2 ×) i jest miejsce (`CanFallDown` 0x100ea650) – tryb ruchu 13, spadanie
   fizyką, najwyżej 1500 cm/s (0x10308544, `ProcessPhysicsMovements` 0x100e5110).
3. Inaczej `PutToGround` (0x100e94f0): d – ile brakuje, f = d² / 100000, k = (4f + 1) / (f + 1) × dt / (0,025 × B),
   stopy = (k × podłoga + stopy) / (k + 1); B od 2 do 10 według prędkości.

Port: `World::settleNpc` i `src/grounding.h` (`settleOnFloor`). `StepHeight` 65 dla wszystkich (1240 z 1255 szablonów, 15
ma 60). **[zgad]** B = 10 dla stojącego i 2 w pełnym biegu (w pseudokodzie końce mieszania są zgubione); grawitacja 981 cm/s²
(scena PhysX, nieczytana). **[nasze]** Postać, która dopiero weszła w zasięg, staje na podłodze od razu; głębiej niż 20 m
albo przy niedoczytanych komórkach zostaje; siedzący na ławce, stołku, tronie i leżący w łóżku nie są ruszani; przy pozie
użycia rzeczy tylko w dół.

Szpara w podłodze (Fix 1722): gdy podłogi nie ma w zasięgu `StepHeight`, `CheckChangedMovementStates` (0x100e5cd0) pyta `CanFallDown` (0x100ea650): czy każdy kształt
postaci ma wolne miejsce (`HasShapeFreePlace`, skala 1). Nie ma – gra zapisuje „lost ground but can't fall down”, ustawia +0x260 i `PutToGround` nic nie robi: postać
zostaje na swojej wysokości. Port: `World::floorHolds` (dolna kula kapsuły: 35 cm, środek 32,5 cm nad stopami; szpara do ok. 26 cm trzyma).

Stopnie (Fix 1834): `StepHeight` bohatera to 65 cm (`humans_master_pc_hero.tple`; 65 u prawie wszystkich), a promień podłogi z `FindFloorWaterCeiling`
(0x100eb030) zaczyna się 2 cm wyżej. Port miał u bohatera 55 cm (nasze) i pytał o podłogę tylko w jednym punkcie przed nim: krzywy stopień ok. 55 cm
przepuszczał go pod spód. Teraz `movement::stepWay` (`src/grounding.h`) idzie po podłodze co 10 cm: każda próbka może być o `StepHeight` wyżej niż
poprzednia, zatrzymuje dopiero większy skok. **[nasze]** w powietrzu dalej 55 cm; bohater nie wchodzi tam, gdzie jakaś powierzchnia przecięłaby mu
ciało między 67 a 130 cm (w grze pilnuje tego kształt PhysX).

Kamera (odczytana w Fix 1723, w porcie nieużywana od Fix 1725): `UpdatePlayerPosition` (0x10025410) dzieli drogę głowy na część wzdłuż wzroku i w poprzek. Z e = różnica² / 10000 i
k = dt / (T · 0,025), T = 2 (+0x370): wzdłuż f = k · (3e₂ + 1) / (e₂ + 1) (e₂ z samej części w poprzek), w poprzek f = k · (e + 0,1) / (e + 2); gdy cel idzie ku kamerze,
e zmniejszone o 0,1 · droga wzdłuż wzroku. Nowa wartość = (stara + f · cel) / (1 + f). Gra obraca przy tym kamerę za punktem
patrzenia; port nie, więc bohater uciekał z kadru. Port: schody jako pochylnia dla ciała i kamery (`walkview::stairGround`, Fix 1728, nasze).

Chodzenie (Fix 1719, `World::walkFloor`): podłoga po kroku jest szukana tak samo, od stóp + `StepHeight` + 2 (punkt 1), a gdy pod stopami nie ma nic – z 400 cm
nad nimi. Głębsza niż `StepHeight` nie jest brana od razu: postać spada (punkt 2). **[nasze]** Krok dłuższy niż 65 cm (postacie daleko, ruszane raz na wiele
klatek) może wznieść się o tyle, ile ma długości. Dotąd port brał powierzchnie do 120–160 cm nad stopami, więc ork wszedł na daszek szopy.

## Kogo można przesunąć (Fix 1757)

- `gCCharacterMovement_PS` ma `CanBePushedWhileIdle` (+0x90): domyślnie 0 (`PostInitializeProperties` 0x100ed110), 0 we
  wszystkich szablonach i encjach z `skan.txt`.
- `ProcessControledMovements` (`Game.dll` 0x100e2390): po ruchu, obrocie i podłodze, gdy prędkość jest 0, a właściwość 0, ciało
  PhysX dostaje flagę 0xe (zamrożona pozycja X, Y, Z). Nikt go wtedy nie przesunie.
- Skrypty: początek `_AI_Goto` (`Script_Game.dll` 0x10042220) ustawia 1, koniec (`EndGoto` 0x10042880) 0; także 0 przy śmierci
  (0x1001b2d0, 0x1001bc30) i `Defeat` (0x10027510). Popchnąć da się więc tylko idącego.
- Port (`movement::pushShare`, `World::pushWeight`): „idzie” znaczy, że w ostatnich dwóch klatkach zrobił własny krok (`stepNpc`). **[nasze]** W walce
  jak dotąd: stojący ustępuje mało, idący w pełni (rozsuwanie walczących, Fix 1667). Fix 1772: ta sama zasada w `CombatSystem::separate`
  (`IPhysicsBody::givesWay`) – przyjaciele, milicja i towarzysze są na liście walki zawsze, więc tamto rozsuwanie ruszało ich także w rutynie. **[nasze]** Dwoje stojących głębiej niż 25 cm w
  sobie jest rozsuwanych, a łeb stojącego stworzenia nadal cofa się z ciała bohatera.

## Ruch nóg według prędkości, towarzysz, wstawanie (Fix 1653–1655)

**Ruch nóg** (`Game.dll`, `gCCharacterMovement_PS::ProcessMovementAnimation` 0x100e1a50 → 0x100da480):
- Tryby 2, 3, 4, 5, 7, 10 i prędkość co najmniej 2 cm/s (0x10308118); wolniej – stanie albo obrót w miejscu.
- `CalcAniVelocity` (0x100e1cd0): `f = (4e + 1)/(e + 1) · dt/(AniVelocityInertia · 0,025)`, `e = |Δv|²/100000`,
  `v = (v + f·v₀)/(1 + f)`. `AniVelocityInertia` 5 we wszystkich szablonach.
- 0x100dae20 (przód/tył), 0x100db250 (boki): ruchy `gEAction` 0xc Stand, 8 Walk, 9 Run, 10 Sprint; prędkość ruchu to
  ostatnia liczba nazwy pliku (0x100dade0), stanie 0. `v` poniżej chodu: Stand i Walk z wagą `v/chód`; między ruchami
  `(v − a)/(b − a)`; powyżej ostatniego: on sam, tempo `v/jego prędkość`.
- 0x100dc1d0: wspólna długość kroku `T = Σ wᵢTᵢ`, tempo ruchu `i` = `Tᵢ/T · v/V`, gdzie `V = Σ wᵢTᵢvᵢ/T`; przy zmianie
  ruchu czas przenoszony proporcjonalnie (`GetPlayTime`/`GetMaxTime`).
- 0x100db690 miesza jeszcze przód z bokiem według kierunku. Port bierze jeden, silniejszy kierunek.
- Ruch od nowa, gdy cosinus kąta zmiany kierunku < 0,6427 (0x10308548). Tego port nie robi.
- Szablony: `MoveAcceleration` 1000, `MoveDecceleration` −500, `TurnSpeedMax` 200 (nieliczne 250 i 180).
  `GetBrakingDistance` (0x100e8180) = `v²/(2·|MoveDecceleration|)`: z biegu 400 cm/s 160 cm.

**Tryby `_AI_Goto_Ext`** (argumenty kładzione przed 0x10012930, wskaźniki +0x154 tryb i +0x158): `ZS_FollowPlayer_Loop`,
`ZS_FollowNPC_Loop`, `ZS_GuidePlayer_Loop` – 2, 1 (bieg); rutyny dnia – 1, 1 (chód); `ZS_Flee_GotoFleePoint` – 3, 1.

**Wstawanie**: `ZS_Unconscious_End` (0x10027360) ustawia `AIMode` 1, cel None i `SetTask("ZS_FetchWeapon")`; ta
(0x1001fe70) najpierw `_AI_StandUp`, potem broń albo `ContinueRoutine`. Leżący przestaje więc walczyć przed ruchem
wstawania. W porcie zostaje na liście walczących (`knockedInCombat`), aż `State::KnockDown` się skończy.

## Cel posadzony ciosem a koniec ataku (Fix 1603)

- **`OnAttack`** (0x100147c0), wołane w `ZS_Attack_Loop`: `FullStop` i `ZS_Attack_End`, gdy bieżący cel to None albo
  ma `AIMode` 9 (Dead) lub 8 (Down – ustawia je `Defeat` w `ZS_Unconscious` / `ZS_LieKnockDown`). Posadzenie ciosem
  (`ZS_SitKnockDown`) nie zmienia `AIMode`, więc atak trwa.
- **`ZS_Attack_End`** (0x1001a610): przy celu w `AIMode` 8 i `HasAttackReasonToKill` – `ZS_Attack_FinishingAttack`;
  inaczej następny wróg z `FUN_1000a070` (`AssessTarget` z powodem 9 / 12 Enemy / 14 / 19), a bez niego:
  `StartSayAttackEnd`, `LastFightAgainstPlayer` 2 (gracz pokonany) albo 5, `LastFightTimestamp`, `_AI_StandUp`,
  `_AI_HoldInventoryItems`, `ZS_RansackBody` (gdy `WantToRansack` 0x100117c0), inaczej czekanie 2000 ms i
  `ContinueRoutine`.
- **`AssessDefeat`** (0x10029fb0, widz): nic, gdy widz jest napastnikiem albo widz lub pokonany ma `AIMode` 4;
  członek drużyny gracza – `AssessTarget` 16 poza pojedynkiem (17) i areną (18); w 2000 cm z linią wzroku:
  `HasAttackReasonToWatch` pokonanego albo napastnika (17, 18, 20) – tylko `StartSayDefeatComment`; widz przyjazny (1)
  pokonanemu, a nie napastnikowi – `AssessTarget` 8 StopFight na napastnika; panika (6) – `ZS_Flee`.
- **`ZS_Applaud`** (0x1001f2c0): `AIMode` 1, gest oklasków, potem zawsze `ZS_ObserveSuspect`.
- Port: wybór celu (`consider` w `fight.cpp`) odrzuca tylko cel nieprzytomny (`unconscious`), a nie każdy w stanie
  `KnockDown`. Ślad w logu: `keeps … as its target while it sits`.
- **Fix 1604 (prośba użytkownika):** w czasie walki bohatera na arenie (`ArenaFight` w fazie walki albo
  `ZS_Attack_Arena_End`, bohater w strefie areny) `World::npcAttackHero` i cios bohatera w nie-wroga kierują postać do
  `ZS_WatchFight` (część `_Spectator`) zamiast do walki – zgodnie z tym, że widzowie walk z powodem 17/18 w grze tylko
  komentują; odstępstwo od gry: cios w widza nie daje `AssessAgressor`. Koniec walki: widzowie `ZS_Applaud`, potem
  rutyna (gra: `ZS_ObserveSuspect`, który kończy się `ContinueRoutine` po oddaleniu bohatera na 700 cm).

## Rozmowa z kimś zajętym – `ZS_Talk` (Fix 1694)

`ZS_Talk` (0x10024ff0), osoba zagadana: `AIMode` 6, `StopMovement`, `_AI_HoldInventoryItems -1 -1` (nie przy rodzaju
trzymania 2 ani 3 z `UseType` 0x2f w ręce), potem:

- `AniState` 6–9 (SitGround, SitStool, SitBench, SitThrone) **i** rozmówca w polu widzenia (`IsInFOV`) → bez `_AI_StandUp`;
  w innym razie `_AI_StandUp` (po `ZS_Sleep` najpierw `YouDisturbedMySlumber`);
- nadal `AniState` 6–9 → `SetLookAtTarget` (sama głowa); inaczej `SetAlignmentTarget` (obrót) i `IsOnDestination` = false;
- `AmbientAction` 1, `ZS_Talk_Loop` (0x10025870) do końca rozmowy, potem `ContinueRoutine`.

`ZS_HangAround_FryMeat` (0x10095490) to `_AI_AniStateAction` 79 i akcja 73, a fajka wodna 79 i 86, czyli stan SitGround: port
uznawał je za stojące. Port (Fix 1694): siedząca część rutyny zostaje w pozie, ruch trwa. **[nasze]** także z bohaterem za
plecami i z rzeczą w ręce (życzenie użytkownika); głowa się nie obraca (port nie ma patrzenia postaci).

## Parada, `HackAttack` i tarcza (Fix 1743–1747)

**Kiedy parada trzyma – `_AI_Parade` (0x10046810).** Stan `AniState` 4 (`IsInParadeMode` 0x1000d870) zależy od pozy, w której
stoi parujący (`GetPrimaryPoseExt` dla akcji 16):

| Lewa ręka | Poza | Co robi |
|---|---|---|
| bez tarczy | P0 | `AniState` 4 od razu, bez ruchu |
| tarcza | P1 | od razu |
| para 1H albo pięści | P1 | od razu |
| reszta (tarcza w P0, jedna broń w P1, P2, P3) | | `Parade_Begin` z `OnAI_Parade` (0x10046d80): trzyma po 0,5 s (0x10107468), przy +0x1eb po 0,3 s, a gdy ruch skończy się wcześniej – z jego końcem (0x10046c94) |

Port: `CombatSystem::raiseParade`; `Tuning::altParade` = `[Game] AIMode`. `PS_Melee_Parade` (0x1007f960) ustawia bohatera do celu
(`SetAlignmentTarget`); szybkość obrotu nieodczytana, w porcie 0,2 s [zgad].

**Czego nie da się sparować – `CanParadeMoveOf` (0x1000d640):** `PierceAttack` (11) i `HackAttack` (14) tylko tarczą (`UseType` 9 w lewej,
1H w prawej); przy +0x1eb także cios mocy pary broni; pięści tylko pięściami. `CanParade` (0x1000d480): akcja **parującego** ≠ 14, przy
+0x1eb także ≠ 10, 11, 15, a akcja **atakującego** ≠ 9 (`SprintAttack`; port zamienia go w `PowerAttack`, więc da się go sparować).
Nie ma w porcie: w zwykłej SI parowania samym ciosem `PierceAttack` / `WhirlAttack` / `FinishingAttack` (mają `AniState` 4).

**Kiedy NPC wybiera paradę:** `FUN_10006b30` +0x40 = `gEAction` przeciwnika jest ciosem (cały cios), +0x44 = przeciwnik sięga; wtedy parada,
obroty i zwykłe ciosy mają po 65 punktów (`FUN_100057d0`), więc ork paruje co któryś cios, nie każdy. `FUN_10004f80` dla akcji 16: gatunki
0, 1, 2, 5, 8, `AniState` ≠ 4 i `CanParadeMoveOf`. `ZS_Attack_Parade` (0x10017c00) trzyma ją 2000 ms, gdy przeciwnik bije.

**`HackAttack` (`_AI_HackAttack` 0x10042ee0):** `Raise`, −20 wytrzymałości, `Hit` (rani od początku, `OnAI_HackAttack` 0x100433d0), `Recover`.
Nazwy ruchów: `g_pstrActionString` (`Game.dll` 0x103f75c0, wypełniana od 0x102174d2): 14 i 15 = „FinishingAttack”, 6 i 10 = „WhirlAttack”;
„TwirlAttack” nie występuje jako nazwa ruchu. Kto może (`FUN_10004f80`): gatunki 0, 1, 2, 5; 14 i 10 – `UseType` 3, 0xc, 0x33, 0x34;
11 – 1H; 15 – dwuręczna albo 1H; 6 – para 1H.

**Jęk:** `_AI_Die` (0x1003e510) zaczyna się od `StartSaySVM` `DEAD`, przed ruchem umierania; idą przez nią `ZS_Dead` (0x1001b770) i dobijanie.

**Tarcza:** trzecie słowo nazwy ruchu to lewa ręka: `Hero_Stand_Shield_1H_*`, `Hero_Parade_Shield_1H_P1_*`. Koszt parady z tarczą ¾ połowy ciosu,
z `Perk_Shield_2` połowa (`AssessHit` 0x1002c656).

## Kogo cios bohatera omija i kogo bierze fokus (Fix 1748–1750)

Cel bohatera w walce wręcz to postać z fokusu: `PS_Melee_Loop` (0x1007e750) co obieg `SetCurrentTarget(GetFocusEntity)`.

**`OnTouchDamage` (0x100b47b0)** – dotknięty przez broń bohatera, po kolei:

1. członek drużyny napastnika (`PSParty::GetMembers`), który nie jest jego celem → bez ciosu (0x100b48b6);
2. celem dotkniętego jest napastnik → cios; pocisk gracza → cios;
3. dotknięty w walce (`AIMode` 3):
   - w fokusie ktoś inny: `AttitudeToPlayer2` fokusu > dotkniętego, a jego nastawienie 1–3 → bez ciosu; jeden z nich jest przywódcą drużyny drugiego → bez ciosu;
   - dotknięty jest w fokusie albo fokus pusty: jego cel ma do gracza 4 (Hostile), a on sam < 4 → bez ciosu (0x100b4c8f);
4. dotknięty nie walczy, w fokusie ktoś inny: `GetAttitude` dotkniętego < fokusu i < 4 → bez ciosu (0x100b4e1b).

**`DoLogicalDamage` (0x100b4f50)**, broń wręcz gracza (też `IsInFOV`), dotknięty w `AIMode` 3: nastawienie 1 → cios tylko, gdy walczy z graczem
albo jego drużyną; nastawienie 2 i nie jest celem gracza → tak samo. Pocisk czaru: to samo dla nastawienia 1. Strzały: bez warunku.

**`GetFocusEntityPriority` (0x100aa4a0)**, −1 = nigdy:

| Postać | `PS_Melee` | `PS_Ranged`, `PS_Magic` |
|---|---|---|
| martwa | −1 | −1 |
| leżąca (`AIMode` 8) | 3, gdy gracz trzyma paradę, inaczej −1 | −1 |
| nastawienie 1, nie walczy z graczem | −1 | 1 spokojna, −1 w walce |
| spokojna (nie `AIMode` 3) | 1 | 1 |
| bije ten sam cel co gracz, drużyna | −1 | −1 |
| walczy z graczem | 3 | 3 |
| w walce, nastawienie 4 / 3 / 2 i 6 | 3 / 2 / 1 | 2 / 2 / 1 (6: 2) |

`Spl_HealOther`: 0 dla każdego, kto nie ma nastawienia 4–6.

**`AssessAgressor` (0x10024490)**, `AIMode` 3, uderzył gracz: `gENPCType` 3 (Friend) albo przywódca drużyny = gracz → `AssessTarget` własnego celu (9).
Spokojny: `GetAttitude` 1 → `ZS_ReactToDamage`, inaczej `AssessTarget` gracza (9). Dotyczy to także członka drużyny i ludzi Ardei – od Fix 1773 bez naszych wyjątków. `AssessTarget` (0x10031470) nie rusza `PartyLeader`.

**`AssessTalk` (0x10030d50) a drużyna (Fix 1774).** Gdy rozmówca ma co powiedzieć, każdy z `PSParty::GetMembers` gracza (towarzysze zawsze, sam gracz tylko z wolną linią do rozmówcy) dostaje `SetCurrentTarget(rozmówca)` i
`ZS_Talk`; potem `ZS_Talk` z celem gracz dostaje sam rozmówca. `ZS_Talk` (0x10024ff0) woła `PSInfoManager::Start` tylko dla gracza; towarzysz staje i zwraca się do swojego celu (`SetAlignmentTarget`).

**Ostrzeżenie po pierwszym trafieniu (Fix 1766).** W grze `AssessAgressor` woła się dopiero na końcu zachwiania, więc `AssessFightSound` (0x1002a510) widzi trafionego jeszcze w `AIMode` 0 i przy
`GetAttitude`(trafiony, napastnik) = 1 nic nie robi (tak samo przy `AIMode` 2): świadkowie nie reagują. Port ustawia `ZS_ReactToDamage` od razu, dlatego przy ostrzeżeniu nie wysyła dźwięku walki.
[nasze], życzenie użytkownika (`combat::firstBlow`, `World::heroFirstBlow`): to samo dla neutralnych (`GetAttitude` 2) i dla przyjaznych poza `AIMode` 0. Zajęty walką z kimś innym tylko woła
`WhatAreYouDoing` i bije dalej swojego wroga (cel, który dał mu dopiero sam cios bohatera, nie jest jego własnym wrogiem – `combat::hasOwnFoe`, Fix 1768). Drugie trafienie w ciągu 10 s (`TaskTime` `ZS_ReactToDamage`, 0x10107780) idzie do `AssessAgressor`. Nastawienia 3–6, ucieczka i arena: jak w DLL.

**Blokada fokusu (Fix 1751)**, `gCFocus_PS` w `Game.dll`:

- `OnAction` (0x1006e8e0): klawisz `gESessionKey_Lock` (0x27) ustawia `FocusLocked`; szablony: `FocusLocked` = 0, `FocusLockMaxDistance` = 2000;
- `FindFocusEntity` (0x1006da20): przy `FocusLocked` nie szuka nowej postaci, zostaje obecna, dopóki nie jest martwa (`IsDead`) i jest nie dalej niż
  `FocusLockMaxDistance`; potem fokus pusty i `FocusLocked` = 0;
- `PS_Melee_Loop` (0x1007e750): postać z fokusu bierze, gdy jest do 45° (0x10107718) w bok i w pionie; w walce `SetAlignmentTarget(cel)` – gracz obraca się do niego;
- `gCCameraAI_PS` (`OnProcess` 0x100215c0, `GetCurrentWishedRotation` 0x10024810) nie czyta fokusu: kamera gry nie idzie za celem.

Port (`CombatSystem::heldFocus`): ustawienie „Blokada celu w walce” zamiast klawisza. [nasze], życzenie użytkownika: wróg przed bohaterem łapie się sam; kamera prostuje się za
bohaterem (200°/s, `TurnSpeedMax` szablonów), nie podczas obracania palcem ani sprintu; puszczenie także, gdy cel jest ogłuszony albo przestał być wrogiem; obrót kamery
o ponad 30° na innego wroga przełącza, o ponad 75° puszcza; gdy trzymany jest dalej niż 10 m, przejmuje ten, kto atakuje bohatera.

**Port** (`combat/friends.h`): fokus = miękki cel (`softLock`). [nasze]: wróg portu (strona 1) liczy się jako Hostile, także gdy skrypty dają mniej;
leżący w wyborze celu jak dotąd (dobijanie ma własny cel); ciosy NPC – dotychczasowe strony portu, nie warunki z `OnTouchDamage`.

## Rutyna po rozmowie i zajęty punkt (Fix 1776)

- `ZS_Talk_Loop` (0x10025870): strażnik z punktem albo ostatnie zadanie `ZS_Sleep` / `ZS_ObserveSuspect` → `ZS_ObserveSuspect`, reszta
  `ContinueRoutine` (0x100a5ea0). Ta po sprawdzeniu walki, enklawy i życia zeruje `AIMode` i woła `SelectRoutineDestination` (0x100a7050) –
  bez warunku 2160 s, który ma tylko `OnProcessRoutine` (0x100afa70) – potem `StartGoto` i `SelectRoutineTask` (0x100a9440).
- `SelectRoutineDestination`: punkt pory dnia (0x10008600; brak → `WorkingPoint`), wolny według `IsFreeDestination` (0x100a9d00). Gdy wolnego nie
  ma, zostaje stary cel, a `OnProcessRoutine` próbuje znowu po 2160 s.
- Port: `World::routineAfterTalk`, `Npc::placeTaken` w `World::planDay`. Nasze: punkt jest „zajęty”, gdy ktoś stoi na nim ciałem
  (`routineSpotOccupied`); gra patrzy na `PSInteraction::GetUser` i licznik kotwicy.

## Klucz sławy miasta (Fix 1775)

`PSEnclave::PropertyPlayerFame` to jedna liczba na miasto. Port trzyma ją pod nazwą: `.quest` i rozmowy piszą `KapDun`, `Enclave_Lago`, pliki świata
`kap_dun`, `lago`. `rules::fameKey` usuwa wielkość liter, `_`, spacje i początkowe `Enclave`. Komunikat odmowy
(`IS_Running_NoEnclaveReputation` 0x100b6420): `GO_RequiredEnclaveReputation` z `$(value)` 75 i `$(name)` = `PSEnclave::GetDisplayName`, potem
`HUD_MissingPoints` z 75 − sława.

## Punkty rutyn, arena i Kap Dun (Fix 1784–1786)

- Punkt rutyny to encja o własnym identyfikatorze z listy `WorkingPoints` / `RelaxingPoints` / `SleepingPoints`. `CallTheNextOnProcessRoutine`
  (`Game.dll` 0x101205a0) liczy ustawione identyfikatory (`bCPropertyID::IsValid`, co najmniej 2), nie znalezione encje; pomocnik
  `SelectRoutineDestination` (0x10008600) bierze punkt pory dnia, a gdy encji nie ma – `WorkingPoint`. Port: `g3::findOwnEntities`,
  `World::routinePoints`. Część identyfikatorów w plikach nie ma encji nigdzie (Kap Dun: 21 z 82).
- Arena: `OnArena` (0x10011e60) – strefa gracza jest areną celu → atak z powodem 18; `OnLeaveArea` (0x100ad9a0) i `OnEnterArea`
  (0x100ab310) → `gCQuest_PS::OnLeave` (`Game.dll` 0x10158e90): zadanie Lost. Strefa i `gCArena_PS` są na jednej encji, poza plikami nawigacji.
  Port: `World::entityZone` czyta jej `Point` (macierz świata – pierwsza z dwóch), `Viewer::inArena`.
- Kap Dun ma tylko strzeżone domy (`gCAIZone_PS` typ 1, `SecurityLevel` 2), bez strefy całego miasta. Nastawienie 3 (0x1000f410) obowiązuje
  w domu, więc port uznaje bohatera za intruza dopiero w nim; koniec 5 m za strefą [nasze]. `OnAttack` (0x100147c0): powód 11 i strefa
  gracza o nastawieniu ≠ 3 → `ZS_Attack_WaitForFlee`.
- Właściciel strefy miasta (`gCAIZone_PS` Owner) to encja miasta z `gCEnclave_PS` (próbki Kap Dun: ten sam identyfikator co `Enclave` 60 osób).
  0x1000f410 pyta właśnie ją: poziom 3 – `GetPoliticalFame` strony miasta, 2 – `PlayerFame`, obie poniżej 75 → 3; poziom 1 → 2; inaczej 1.

Strefy miast (z logów, Fix 1787; poziom 2 = reputacja miasta, 3 = reputacja u jego strony):

| Miasto | Układ |
| --- | --- |
| Montera, Geldern, Silden, Bakaresh, Ben Erai | własna strefa poziomu 2 (1299, 481, 424, 1285, 852 m²) |
| Faring | dzielnica poziomu 2 (790 m²) i zamek poziomu 3 (956 m²) |
| Ishtar | całość poziomu 3 (do 1297 m²) |
| Kap Dun, Trelis, Mora Sul, Lago | tylko domy i małe podwórza poziomu 2 |
| Braga | dwa podwórza poziomu 2 (113 i 70 m²), bez strażnika bramy |
| Ardea, Reddock, Okara, Nemora, Gotha, Ben Sala, Vengard | tylko poziom 1: mieszkańcy patrzą, nikt nie wyprasza |
