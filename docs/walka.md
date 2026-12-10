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

`SelectCombatMove` zwraca właśnie te numery (np. 50 – czekaj, 51 – odskok, 7/8 – obrót, 9 – atak w sprincie).
0x10004f80(akcja) sprawdza, czy postać może wykonać daną akcję (np. czy ma do niej ruch).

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
  - PowerAttack i SprintAttack: 2–4, zależnie od fazy;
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
  i tych samych ruchów. Czas Areny (20 s) niezaimplementowany. Ochrona przed orkami z Fix 450 (towarzysze,
  pokojowi ludzie) zostaje jako nasza: ostatni cios orka ich tylko ogłusza.
- Usunięte nasze dodatki: próg 25% życia (bohater ↔ ludzie), ochrona bohatera przed orkami (zastąpiona
  `CanBeKilled`) i wstawanie bohatera po śmierci (dawniej po 6 s z połową życia). Po śmierci gra pokazuje „Nie żyjesz”,
  muzykę śmierci i po 6 s wybór zapisu do wczytania (czas i sposób – nasze).
- Skryptowe `Kill`, `_AI_Die`, `OnCheatKill`, `ZS_Dead`, `ZS_RagDollDead`, `ZS_PiercedDead` idą ścieżką śmierci
  (`World::killNpc`, `World::killHero`) – na dobre. `knocked` i `_AI_LieKnockDown`, `ZS_SitKnockDown`,
  `ZS_PiercedKO`, `ZS_LieKnockDown`, `ZS_Unconscious` – powalenie na czas, potem wstanie.
- Nie przeniesione: dobijanie z `HasAttackReasonToKill` / `_AI_FinishingAttack`, pełne `Defeat` (odzyskiwanie
  broni), `OnNPCKilled`, `DefeatedByPlayer`.

### `IsDeadlyDamage` z DLL (Fix 561)

Przy każdym ciosie `CombatSystem::hit` woła `deadlyScript`: `IsDeadlyDamage(trafiony, broń zadającego)` w interpreterze
(self = trafiony, other = broń w ręku z `DamageType` i `UseType` broni, właściciel = zadający). Odpowiedź skryptu jest
używana, gdy skrypt doszedł do końca i nie wołał brakującej funkcji silnika; inaczej zostaje nasza `deadlyDamage`.
Postawy liczy już `GetAttitude` gry (0x1000e3b0) z danych portu (stronnictwo, gatunek, miasto, drużyna, przestępstwa),
nie nasze przybliżenie. Log przy ciosie w ostatnie życie, raz dla pary i wyniku:
`scriptdll: IsDeadlyDamage A -> B (damage type …, use …) = 0/1 (Script_Game.dll, used; ours 0/1: …) [DIFFERENT]`.
W walce `fight: AssessHit: … IsDeadlyDamage false (Script_Game.dll IsDeadlyDamage false, ours …)`.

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
punktu: cel nadal jest → `ZS_Flee`, inaczej `ZS_Flee_ObserveFollower`; `OnFlee_GoBack` (0x1001e470) – napastnik
ponad 2000 cm (`DAT_10107480`) → `ObserveFollower`; `ZS_Flee_ObserveFollower` (0x1001e130) – napastnik do 2000 cm →
`ZS_Flee`. `CanAttack` (0x10057ce0): ma dane NPC, nie `IsAmbientCreature` (0x10010140), gatunek ≠ 29 i spoza 33–34.
Port: `World::npcFlee` / `fleePick` / `fleeStep`; zgadywane rzeczy w `DoIT.md`. Log: `flee: <postać> ZS_Flee from …`,
`flee: … StartSaySVM runaway (…)`, `flee: … ZS_Flee_GotoFleePoint to … at N cm`, `… ZS_Flee_GoBack …`,
`… ZS_Flee_ObserveFollower …`, `flee: … ends ZS_Flee (…)`.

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
  the hero: SendPerceptionMurder …`.
- **`GetPlayerSkillDamageBonus`** (0x1002e410, self = broń bohatera, other = trafiony, param = cios przed premią):
  czar – premia równa ciosowi przy perku maga bóstwa czaru; łuk/kusza – `Perk_Bow_3` 25, `_2` +25, łowca
  (`Perk_Hunter_1` dla gatunków 11, 14, 15, 29; `_2` dla 8–23, 29, 33, 34, 39) + cios, `Perk_OrcHunter` +25 na orki;
  wręcz – broń w prawej ręce: 1H `Perk_1H_3` 25, `_2` +25 (dwie 1H: `Perk_1H1H_SecretBonus`, `_2`), topór / 2H /
  halabarda `Perk_Axe_3`/`_2`, kij `Perk_Staff_3`/`_2`; `Perk_OrcSlayer` +25 na orki, `Perk_Paladin` +25 na
  nieumarłych (0x10010aa0). `AssessHit` dodaje ją do ciosu bohatera (obok premii jakości 0x1006af10 i połowy siły).
  Port (Fix 565): `combat::DamageInput::skillBonus`, wcześniej 0. Jakość przedmiotów nieczytana (premia jakości 0).
- **`GetPlayerCrime`** (0x10036fd0) to `LastPlayerCrime` postaci. Port (Fix 566) bierze go ze skryptu w
  `guardContext`, z porównaniem w logu.
- **`HasAttackReasonToKill`** (0x100103b0): cel = drugi i powód 12 Enemy, 13 Murder, 19 Revolution, 20 Kill (10
  GateGuard / 11 Intruder wobec gracza – gdy postawa strefy ≠ 1). **`HasAttackReasonToWatch`** (0x10010550): 17
  Duel, 18 Arena, 20 Kill. Port (Fix 566): przy ogłuszeniu przez postać tylko log, co zrobiłaby gra (dobijanie nie
  istnieje w porcie).
- `gEAttackReason`: 0 None, 1 LeaveZone, 2 Livestock, 3 StopThief, 4 Theft, 5 UseInteractObject, 6 ReactToWeapon,
  7 Angry, 8 StopFight, 9 ReactToDamage, 10 GateGuard, 11 Intruder, 12 Enemy, 13 Murder, 14 Prey, 15 DriveAway,
  16 PlayerCommand, 17 Duel, 18 Arena, 19 Revolution, 20 Kill. `gEAIMode` (wartości z rejestracji
  w `Game.dll`, Fix 629; wcześniej tu błędnie kolejność 0..9): 0 Routine, 1 Reaction, 3 Combat, 4 Flee, 5 Arena,
  6 Talk, 8 Down, 9 Dead, 10 Abandoned, 11 PlayerParty.
- `AssessPlayerSneaking` (0x1002f5b0) przeniesione w Fix 630–632 – opis w sekcji „Percepcja NPC” na końcu.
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
Na orków najazdu Ardei reguła Knocked nie działa: nie dostają upadku (cios daje najwyżej potknięcie), dopóki
najazd trwa.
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
- EnclaveFriend i PoliticalFriend: otwarte. To zgadywane, bo nie trzymamy jeszcze nastawienia grup;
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
- `OnRansackBody` (0x1001fd70): ruch `gEAction` 66, faza 4 (przyklęknięcie). Zabiera `It_Gold` z ciała, mówi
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
- gdy cel jest w trybie walki 1 i ma groźną broń (`HasDangerousWeapon`), postać nie pije.

Port tego jeszcze nie ma.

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
  - W postawie bez akcji (Idle) regeneracja SP jest ×1,6 (`regenIdleFactor`), przy trzymaniu bloku ×0,25.
- **Parowanie**:
  - Okno parowania to pierwsze 0,2 s podniesienia bloku.
  - Udane parowanie wybija atakującego potknięciem `parryReel` (Stumble, mocniejszym niż szybkie) i daje parującemu okno kontry 0,6 s.
  - Zwykły blok: obrażenia ×0 (jak w skryptach), koszt 10 SP. Przy braku SP blok pęka.
- **Przerywanie (poise)**:
  - Trafienie w czasie zamachu zawsze przerywa cios (co najmniej szybkie potknięcie).
  - Od Fix 427 także lekkie trafienie w fazie uderzenia przerywa cios. Wcześniejszy wyjątek portu można przywrócić
    przez `poiseInStrike`, lecz nie wynika on z odczytanej logiki gry.
- **Żetony ataku (`attack_tokens.h/.cpp`)**:
  - Na jeden cel uderza naraz najwyżej 2 NPC (`attackTokens`).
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
  Nie zaimplementowano jeszcze `CanHit` z zegarem gry, wszystkich punktowanych ruchów, trybu dystansowego,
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

## Ostrze kontra kości (Fix 491)

**Gry tego nie ma.** Gothic 3 łączy dotyk broni (`gCTouchDamage_PS`) z bryłą ciała w PhysX i odgrywa ruch
zachwiania. Kapsuły na kościach, odgięcie kości i kontakt z bronią parady to nasze dodatki na prośbę gracza. Wszystkie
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
- kroki tylko bohatera (NPC jeszcze nie);
- modele bez encji z kształtem kolizji (teren z siatek sektorów) mają materiał 0, czyli według klimatu.

**Log:** `fx: effect eff_step_human_walk_left_earth_01 … (step, material N)` (każda nazwa raz),
`fx: effect eff_ani_fight_draw_1hsword_01 … (draw NAZWA, damage type N, use type N)`,
`fx: effect eff_event_levelup_01 … (GiveXP: level up)`.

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

**Głazy orków.** `gEUseType_OrcBoulder` = 102; akcje `gEAction_TiltOrcBoulder` 110, `HoldOrcBoulder` 111,
`LiftOrcBoulder` 112. Funkcje `ScriptUseFunc` dostają akcję i porównują siłę (`FUN_10033540`: `GetStrength`
gracza): `OB_Light` (0x100777b0) 111 → 100, 112 → 150; `OB_Medium` (0x100778e0) 150/200; `OB_Heavy` (0x10077a10)
200/250; `OB_Faring_Boulder` (0x10077b40) 200/250 i przy 112 zdarzenie `Faring_Boulder_Success`. Za mało siły:
SVM `TooHeavy`. Stany: `PS_Interact_TiltOrcBoulder` 0x100765b0, `HoldOrcBoulder` 0x10076c70, `LiftOrcBoulder`
0x10077210 (pętle i wywołania zwrotne obok – nieczytane).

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
| `ZS_EvadeLeft/Right/Forward/Backward` | 0x100401d0–0x10040d10 | 0 |

### Szybkość ruchu walki (`FUN_100042a0`)

Wynik idzie do `sAICombatMoveInstr` jako szybkość ruchu, po opłaceniu kosztu wytrzymałości.

**Zwykły tryb (i NPC):** stała szybkość dla akcji, wytrzymałość nie ma wpływu. Atak: 0,6 (lewa ręka pusta, tarcza,
pochodnia albo dwie 1H), 0,7 (2H, topór, kostur, halabarda), inaczej 1,0 (1,4 dla gatunku 2). Silny atak 1,5 / 1,0
(0,7 ork, 0,9 dwie 1H). SimpleWhirl i Stumble 1,3. Parada 1,3 (2,3 przy fladze ustawień +0x1eb). Zachwiania 2,0/1,5/1,0.
Rzucanie 1,6. Potem: chory NPC ×0,75 (0x101075e0), powód ataku Arena na trudnym ×1,25 (0x101075d8).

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
| 8 / 9 | Excuse / Bribe | `_AI_Excuse` / `_AI_Bribe` |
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
| 42 | StartEffect | `EffectSystem::StartEffect(ID1, Entity1)` |
| 45 | ShowPicture | `GUI2::ShowPicture(ID1)` → `gCGUIManager`: bitmapa o tej nazwie w widoku 0x10 |
| 46 | ShowSubtitle | `GUI2::ShowSubtitle(Text)` |
| 47, 20, 50 | PlayMusic, SetEnclave, Back | domyślna gałąź – nic |
| 48 | InfoWait | `sAIWaitInstr` na `GetInteger(ID1)` (licznik: czas klatki × stała Game 0x10308038) |
| 49 | EndGame | `G3_Credits2.bik`, `G3_Credits.bik`, koniec programu |
| 51 | End | `PSInfoManager::End` |
| 52 | BoostAttribs | STR: `AddStrength` 25, `AddSmithing` 25, `AddHitPointsMax` 50; DEX: `AddDexterity` 25, `AddTheft` 25, `AddStaminaPointsMax` 50; INT: `AddIntelligence` 25, `AddAlchemy` 25, `AddManaPointsMax` 50; XAR (tylko eSSetupEngine 0x1ea = 1): +5 STR/DEX/INT, +20 trzech maksimów |
| 53 | SetChapter | `PSPlayerMemory::Chapter` = `GetInteger(ID1)` |
| 54 | Erase | `GetInteger(ID2)` ≥ 1 → `PurgeItems(ID1, ID2)` z `Entity1` |
| 55 | StartRevolution | miasto `Entity1` (`GetEnclave`): `Raid` = true, `Status` = 1 |
| 67 | ResetCrime | miasto `ID1`: `KnownPlayerCrime` 0, `CrimeCount`/`SuspectComment` typów 4 i 3 = 0, `Status` (≠ 2) = 0, `Revolution` false; przy `Status` 1 ludzie miasta (`AIMode` ≠ 9): `LastPlayerAR`, `AttackReason`, `LastPlayerCrime`, `LastFightAgainstPlayer` = 0, cel None, `CombatState` 0, `AIMode` 1 i `ContinueRoutine` (gdy ≠ 8) |
| 68 | DecreaseRevolCount | stronnictwo `ID1` (Orc, Reb, Ass): `PoliticalCrimeCount` − `ID2` (≥ 0), `SuspectComment` tyle samo, `PoliticalPlayerCrime` false |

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

## Percepcja NPC, skradanie i reakcje (Fix 629–634)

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
8. slot 4 → `ZS_Threaten` (tylko człekokształtni);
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

  Jednostka `GetPlayingTime` nieodczytana.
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

- Interpreter x86 (`src/gamedll.cpp`), Fix 629:
  - import `g_fPosInfinity` = +∞ (bez tego tabela percepcji była pusta);
  - `rand` z CRT zastąpiony LCG 214013/2531011, jak w MSVC;
  - `FUN_10001280` (nazwa klasy przez `type_info`, zatrzymanie w CRT) zwraca „gCScriptAdmin”;
  - `GetNPCs` zawiera gracza;
  - nowe funkcje silnika: `IsSwimming`, `IsDiving`, `IsStanding`, `GetCurrentState`, `IsCheatInvisibleEnabled`,
    `PropertyAIMode` (z `World::npcAiMode`).
- `Viewer::zonesUpdate` (Fix 632) woła `AssessActivePerception` co 0.5 s:
  - dla spokojnych ludzi i orków do 2000 cm od bohatera;
  - strażników bram pomija (zostają w `guardsUpdate`).
- `ZS_Threaten`, `ZS_ReactToSneak` i `ZS_ReactToWeapon` wykonuje świat (`npcZoneReact` 3/4/5).
- `SendPerceptionWarn` i `CallHelp` idą z DLL (Fix 631, 633).
- Nieprzeniesione:
  - `ZS_WatchFight`, `ZS_RansackBody`;
  - `AssessFightSound` / `CheerFight` (`SendPerceptionFightSound` 0x100322f0);
  - `ZS_ObserveZonePlayer`, `ZS_ReactToFootsteps`, `AssessDefeat`;
  - `HasImportantInfo` / `HasCommentInfo` zwracają 0.
