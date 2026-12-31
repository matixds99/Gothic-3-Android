# System zadań Gothic 3 – odczyt z `Game.dll` i stan portu (Fix 619)

Źródła: dekompilacja `Game.dll` (Ghidra 11.4), `Script_Game.dll` (skrypty), pliki `.quest` (INI) i rozmowy
(`gCInfo_PS`). Adresy to adresy funkcji w DLL. Oznaczenia: **[pewne]** – odczytane wprost z kodu; **[do potwierdzenia]**
– wynik zależy od fragmentu, którego dekompilacja nie pokazała; **[brak]** – nieodczytane, potrzebny dodatkowy plik.

## 1. Architektura w DLL

### Klasy i dane

- `gCQuestManager_PS` – lista zadań (`+0x14` tablica, `+0x18` liczba; `+0x90/+0x94` lista do `OnEnter`), wczytanie
  z plików `.quest` (`LoadQuestsFromInis`), operacje po nazwie: `RunQuest` 0x1015e170, `SucceedQuest` 0x1015e210,
  `FailQuest` 0x1015e250, `CloseQuest` 0x1015e1b0; zdarzenia świata przekazywane każdemu zadaniu: `OnNPCKilled`
  0x1015ed00, `OnNPCDefeated`, `OnReceiveItem`, `OnEnter` 0x1015ec20, `OnLeave`, `OnSpellCast`,
  `OnEnclaveStateChanged`.
- `gCQuest_PS` – jedno zadanie. Pola (przesunięcia z kodu, nazwy z właściwości i z ich użycia):

  | przes. | pole | pewność |
  |---|---|---|
  | +0x0c | `Name` | pewne (log „Quest %s”) |
  | +0x14 | `Type` (`gEQuestType`) | pewne |
  | +0x24 | `LogTopic` (`eCLocString`, tytuł) | pewne (`GetString` w komunikatach) |
  | +0x34 | `ExperiencePoints` | pewne (`GiveXP`) |
  | +0x3c / +0x40 | `PoliticalSuccess` / `Amount` | pewne (`GO_PoliticalFame_`) |
  | +0x44 / +0x48 | `EnclaveSuccess` / `Amount` | pewne (`GO_EnclaveFame`) |
  | +0x4c / +0x50 | `AttribSuccess` / `Amount` | pewne (`GetBaseValue`/`SetBaseValue`) |
  | +0x54 / +0x58 | `DeliveryEntities` (nazwy) / liczba | pewne |
  | +0x60 | `DeliveryAmounts` | pewne |
  | +0x6c / +0x70 | `DeliveryCounter` / liczba | pewne (komunikat „# of delivery entities is != # of delivery entity counters”) |
  | +0x78 | `DestinationEntity` | pewne |
  | +0x80 | `RunningTimeDays` | do potwierdzenia (`GO_QuestTimeLimit` z `$(day)`) |
  | +0x88 | `SpellName` | pewne (`OnSpellCast`) |
  | +0x98 / +0x9c | `PoliticalFailure` / `Amount` | pewne |
  | +0xa0 / +0xa4 | `EnclaveFailure` / `Amount` | pewne |
  | +0xac | `Status` (`gEQuestStatus`) | pewne |
  | +0xb0..+0xb8 | czas aktywacji (rok, dzień, godzina z `gCClock_PS`) | pewne |

- `gEQuestType`: 0 HasItems, 1 Report, 2 Kill, 3 Defeat, 4 DriveAway, 5 Arena, 6 BringNpc, 7 FollowNpc, 8 EnterArea,
  10 FreeEnclave, 11 Plunder, 12 Sparring, 13 SpellCast.
- `gEQuestStatus`: 0 Open, 1 Running, 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost, 7 Won.
  `IsSucceeded` (0x10156c70): 2 lub 7. `IsInFinalState` (0x101571c0): każdy poza 0, 1, 6.

### `gCQuest_PS::SetStatus` (0x10157840) – jedyne miejsce zmiany stanu

```
SetStatus(to):
  to == Open                      -> błąd, false
  to == Running   : wymaga Open albo Lost; zapisuje czas aktywacji;
                    komunikat GO_QuestRunning + tytuł (typ 7);
                    RunningTimeDays != 0 -> GO_QuestTimeLimit z $(day) (typ 12)
  to == Success/Won: wymaga Open albo Running; GO_QuestSuccess + tytuł (typ 8);
                    PoliticalSuccessAmount > 0: sława strony += kwota, najwyżej 100 (GO_PoliticalFame_<strona>, typ 11)
                    PoliticalFailureAmount > 0: sława strony -= kwota, nie poniżej 0 (typ 13)
                    AttribSuccess niepuste: BaseValue(atrybut) += kwota (typ 15)
                    EnclaveSuccess/Failure: PlayerFame miasta +/- kwota, 0..100 (GO_EnclaveFame, typ 10 / 13)
                    ExperiencePoints > 0: skrypt GiveXP(gracz, XP), gCInfoManager_PS::StartComment
                    nazwa "Ardea_Revolution": samouczek TUT_AfterFight (flaga 8 PlayerMemory)
  to == Failed    : wymaga Open albo Running; GO_QuestFailure tylko gdy było Running (typ 13)
  to == Obsolete  : wymaga Open
  to == Cancelled : wymaga Running; GO_QuestCancel (typ 12)
  to == Lost      : wymaga Running; GO_QuestCancel (typ 12)
  potem: Status = to; typy 5 i 12 (Arena, Sparring): gCArena_PS::SetStatus(Status == Running) encji DestinationEntity
```

**Artefakty:** Ghidra pokazała gałąź Success z `goto` do bloku z `GiveXP` i logiem „changed to status = Success”
po pętli miast. Kolejność XP a zapisu `Status` jest **do potwierdzenia**, ale skutek jest ten sam.

### Menedżer – polecenia rozmów

- `RunQuest`: tylko zadanie Open → Running (ostrzejsze niż `SetStatus`, które pozwala też z Lost).
- `SucceedQuest`: Open albo Running → Success.
- `FailQuest`: → Failed (ograniczenie `SetStatus`: z Open albo Running).
- `CloseQuest`: Open → Obsolete, inaczej → Cancelled. `gCQuest_PS::SetFailed` / `SetCancelled` (0x10158bf0 /
  0x10158c30) mają tę samą regułę „Open → Obsolete”.

### Rozmowy a zadania

- `gCInfo_PS::AreConditionsFulfilled` (0x101c3370) – warunki według `ConditionType` (opis w `docs/formats.md` i
  `docs/walka.md`).
- `gCInfo_PS::OnEndInfo` (0x101c1270) po rozmowie:
  - 6 Activator / 21 Reactivator → `SetStatus(Running)`, potem według typu:
    - 7 FollowNpc: inne trwające FollowNpc → Lost; skrypt `StartGuidePlayer`;
    - 6 BringNpc: `StartBringNPC` dla każdej postaci (w `Script_Game.dll` to **pusta funkcja** 0x10056a80);
    - 5 / 12 Arena: `SendToArena(postać, arena)`, `AIFullStop` + `AIContinueRoutine`;
  - 11 DoCancel → `SetCancelled`;
  - 14 / 15 / 28 / 29 / 33 / 34 → skrypty drużyny (Fix 617–618);
  - 26 / 27 → stan strażnika (opisane w `docs/walka.md`).
- `gCInfo_PS::OnDelivery` (0x101c2620) dla warunków 8 Delivery i 9 PartDelivery:
  - typ 0 HasItems: `PSInfoManager::Give` od gracza do właściciela rozmowy (`DeliveryAmounts − DeliveryCounter` każdego
    przedmiotu); jeśli celem nie jest bohater, `HUD_MissingItem` z `$(name)`, `$(value)`, `$(item)` dla brakujących
    (typ 12);
  - tylko 8, typy 1 Report i 4 DriveAway: licznik właściciela rozmowy +1, `CheckDeliveryEntitiesStatus`;
  - tylko 8, typy 3 Defeat, 6 BringNpc, 13 SpellCast: `SetStatus(Success)`; dla każdej postaci `StopBringNPC`
    (0x100a9370: `PartyEnabled` false, `DismissPlayerParty`) oraz `PartyEnabled`, `SlaveryEnabled`, `MobEnabled` = false;
  - tylko 8, typ 7 FollowNpc: `SetStatus(Success)`, `StopGuidePlayer`.

### Zdarzenia świata (cykl życia zadania)

Każde zdarzenie trafia do zadań w stanie Open, Running albo Lost (wyjątki opisane przy funkcjach).

- `OnNPCKilled` (0x10159110), dla każdej postaci poza `PC_Hero`:
  - typy 2, 3, 4: licznik postaci +1, potem `CheckDeliveryEntitiesStatus`;
  - zginęła `DestinationEntity`: typy 0 i 13 → Failed; typy 2, 3, 4 → Cancelled tylko przy alternatywnym balansie;
  - typ 1 Report: zginęła postać z listy z niepełnym licznikiem → Failed (Open → Obsolete);
  - typ 13: postać z listy (bez `gCNPC_PS` albo z `Species` 0 lub 5, `gCNPC_PS` +0x34; inny gatunek kończy
    funkcję) zabita przed czarem → Failed (Open → Obsolete);
  - typy 5 i 12: zginęła postać z listy → Failed (Open → Obsolete);
  - typ 6: zginęła przyprowadzana postać przed doprowadzeniem albo `DestinationEntity` → Failed (Open → Obsolete);
  - typ 7: zginął przewodnik przed dotarciem → Failed (Open → Obsolete).
- `OnNPCDefeated` (0x10159490):
  - typ 3: licznik +1, `CheckDeliveryEntitiesStatus`;
  - typy 5 i 12 w toku: pokonany bohater i jego zwycięzca na liście → Lost; pokonana postać z listy → licznik +1,
    `CheckDeliveryEntitiesStatus`.
- `OnReceiveItem` (0x10158c70), tylko typy 0 i 11:
  - typ 0: przedmiot przekazany `DestinationEntity` podnosi licznik, zabrany jej obniża;
  - typ 11 Plunder: odwrotnie (zabrany z `DestinationEntity`);
  - przy dodatniej zmianie `CheckDeliveryEntitiesStatus`.
- `OnEnter` (0x10158e20): typ 8, obszar = `DestinationEntity`, wchodzący = pierwsza postać z listy → licznik +1,
  `CheckDeliveryEntitiesStatus`.
- `OnLeave` (0x10158e90): typy 5 i 12; bohater wychodzi z areny w trakcie walki (`gCArena_PS` +0x18 == 1) → Lost;
  postacie z listy wychodzące z areny → licznik.
- `OnSpellCast` (0x1015acc0): czar = `SpellName`, typ 13, cel na liście → licznik +1, `CheckDeliveryEntitiesStatus`.
- `OnEnclaveStateChanged` (0x10159710): typ 10 FreeEnclave, miasto z listy → licznik +1, `CheckDeliveryEntitiesStatus`.
- `IsOvertime` (0x101570b0): limit `RunningTime*` (warunek rozmowy 4 Overtime).
- **[brak, częściowo]** `CheckDeliveryEntitiesStatus` (0x10156bb0): dla stanów Open, Running, Lost (typ 13 tylko
  Running), typy 0–13, skok przez tablicę `DAT_10156c50` z indeksami bajtowymi `DAT_10156c58`. Tablica adresów kończy
  się tam, gdzie zaczynają się indeksy, więc ma **dwa wpisy** – dwie gałęzie w ok. 0x64 bajtach kodu (0x10156bec–
  0x10156c4f): jedna porównuje liczniki z `DeliveryAmounts` i zmienia stan, druga wraca. Przydział typów do gałęzi
  wymaga surowych bajtów `Game.dll` (Fix 1136 – nadal nieodczytany). **Wniosek z wywołujących (Fix 1207):** typ 0 HasItems
  – `OnDelivery` tylko przekazuje przedmioty (`Give` → `TransferItemsTo` → `NotifyQuestManager` → `OnReceiveItem` →
  licznik → `CheckDeliveryEntitiesStatus`) i nie ustawia stanu, a zadania HasItems kończą się w grze; tak samo typ 1 Report
  (`OnDelivery`: licznik + 1 i to wywołanie). Oba muszą więc iść gałęzią liczników: wszystkie ≥ `DeliveryAmounts` → Success
  (`SetStatus` dopuszcza też Open → Success).
- Kto woła `gCQuestManager_PS::OnReceiveItem` (0x1015eaf0, przekazuje każdemu zadaniu z dwóch list +0x30 i +0xb4):
  `gCInventory_PS::InsertStack` (0x100b43c0: do właściciela ekwipunku od nikogo, ilość **1**), `DropStack` (0x100b4460) i
  `DropItemsFromStack` (0x100b4580: od właściciela do nikogo, ilość stosu / podana), `TransferItemsTo` (0x100b6e20) →
  `NotifyQuestManager` (0x100b4880: od dającego do biorącego, ilość > 0). Dopasowanie przedmiotu: nazwa szablonu
  (FUN_10155870 / FUN_101557e0: encja z `bCPropertyID`, w górę do korzenia / jedyne dziecko korzenia) == wpis
  `DeliveryEntities`.
- `gCInfo_PS::AreConditionsFulfilled`, warunek 8 Delivery: zadanie Running, potem tylko typy 0 (przedmioty u
  `DestinationEntity`), 3 (flaga pokonania `DestinationEntity`, +0xa4 `gCNPC_PS`), 6 (każda postać z listy w drużynie
  gracza i blisko celu) i 7 (każda postać z listy blisko `DestinationEntity`) mają dodatkowy warunek. Pozostałe typy
  (1, 2, 4, 5, 8, 10–13) – samo Running. Port dla nich czeka na `G3A_Goal_<zadanie>` (własne zabezpieczenie, póki
  `CheckDeliveryEntitiesStatus` nieodczytany).

### W porcie (Fix 1132–1138)

- `OnNPCKilled` (Fix 1136): `Viewer::questsOnNpcKilled` z `Kill` (0x1001bc30) – liczniki typów 2–4 i porażki jak
  wyżej (alternatywny balans wyłączony, więc typy 2–4 przy śmierci `DestinationEntity` nic). Log
  `quest: gCQuestManager_PS::OnNPCKilled (0x1015ed00) <postać>: …` i `quest-core: … -> Failed/Obsolete`.
- `OnSpellCast` (Fix 1137): `World::heroCastFire` po funkcji czaru (jak `_AI_StartCastPhase` 0x10039760) z nazwą celu
  i szablonu czaru; typ 13 – licznik celu, pełne liczniki → `G3A_Goal_` (rozmowa Delivery), bez rozmowy kończącej
  `checkDeliveryStatus` [zgad]. Log `quest: gCQuestManager_PS::OnSpellCast …`.
- Zdarzenia gry spoza rozmów (Fix 1133, 1135, 1138): `UseFunc` skrzyni (`PS_Interact_Chest` 0x10070210, też
  `PS_Normal_Loop` 0x100815f0), kamienia szlifierskiego (`PS_Interact_GrindStone` 0x10071530 – wcześniej pomijany),
  `PERM_NEWS` (`ZS_Talk` 0x10024ff0, krok 3, gracz jako self, przed `PSInfoManager::Start`). Spis zdarzeń w raporcie
  skryptów: `story: game events set outside the infos` (skrypty DLL i `UseFunc` wczytanych komórek).
- `OpenDoor` (Fix 1132): `PSDoor::Open` drzwi o nazwie encji `Entity1` (`World::openDoorNamed`); drzwi spoza pamięci –
  `dooropen.<nazwa>` w zapisie, otwarte przy wczytaniu komórki.
- `OnReceiveItem` (Fix 1207): `Viewer::questsOnReceiveItem(dający, biorący, przedmiot, n)` z regułą wspólną z przejściem
  fabuły (`Dialogs::onReceiveItem`, `Dialogs::deliveryResult`): `giveItem` (bohater bierze; dający z `itemFrom` – kupiec,
  postać w `Give`, zwłoki w łupie), `addTaken` (podniesienie ze świata), sprzedaż w handlu i `Give` od bohatera (bohater →
  postać). `checkDeliveryStatus` korzysta z `Dialogs::deliveryResult`. Log `quest: <zadanie> Delivery to <cel> fulfilled
  (N x przedmiot) - CheckDeliveryEntitiesStatus 0x10156bb0 after gCQuest_PS::OnReceiveItem 0x10158c70 (…): counters …`.

## 2. Wspólne mechaniki

- **Warunki rozmów:**
  - stan zadania: 5 Open, 6 Activator, 7 Running, 10 Success, 12 Failed, 13 Cancelled, 19 Ready, 20 Lost, 21 Reactivator,
    22 Won, 4 Overtime, 8 / 9 Delivery / PartDelivery;
  - `FinishedQuests` (`AreFinishedQuestsFinished`);
  - przedmioty (`CondItems`);
  - wiedza (`ConditionPlayerKnows` / `KnowsNot`, zdarzenia gry);
  - flagi rozmówcy (`gCDialog_PS`: Teach, Party, Mob, Slavery, Trade, TalkedToPlayer);
  - drużyna (`gCParty_PS`);
  - straż i przestępstwa;
  - strefy.
- **Zmiany stanu:** polecenia w skrypcie rozmowy (`IS_Running_ProcessInfo`, tabela 69 poleceń – `docs/walka.md`),
  potem `OnEndInfo` i `OnDelivery` według warunku rozmowy.
- **Zachowanie postaci:** drużyna (dołączenie, odprawienie, czekanie, tłum, niewolnicy), prowadzenie
  (`StartGuidePlayer` / `StopGuidePlayer`), arena (`SendToArena`), rutyna (`SetRoutine`, `Set*Point`), przestępstwa
  (`ResetCrime`), stronnictwo (`SetPAL`), klasa, miasto (`Raid`, `Revolution`).
- **Nagrody:** w `SetStatus(Success/Won)` – XP, sława stronnictwa, sława miasta i atrybut; w poleceniach rozmów – `Give`,
  `GiveXP`, `BoostAttribs`, `ModReputEnc` / `ModReputPol`, nauka. Kolejne zadania i rozmowy odblokowują się przez
  stany zadań i zdarzenia gry.

## 3. Stan portu i kolejność łatania

| element | gra | port przed Fix 619 | Fix 619 |
|---|---|---|---|
| stany | 8 (`gEQuestStatus`) | 4 (`NotStarted/Running/Success/Closed`) | pełny stan w `nums` (`qstatus.<zadanie>`), 4 stany dalej dla warunków |
| przejścia | reguły `SetStatus` | brak | `Viewer::questStatus` (odrzucone przejścia w logu) |
| komunikaty | Running, TimeLimit, Success, Failure (tylko z Running), Cancel | Running, Success, Failure | jak w grze |
| nagrody | XP, sława stronnictwa/miasta, atrybut | tylko XP | wszystkie (nazwy z pliku `.quest`; atrybut bez odpowiednika → log i raport) |
| `CloseQuest` / `FailQuest` | Open → Obsolete / z Open dozwolone | tylko z Running | jak w grze |
| DoCancel (11) | `SetCancelled` | brak | jest |
| Failed / Cancelled / Lost / Won / Reactivator | osobne stany | jeden „Closed” | osobne (stare zapisy: jak dotąd) |
| HasItems: oddanie | `Give` od gracza, liczniki, `HUD_MissingItem` | przedmioty zostawały u gracza | `qcount.<zadanie>.<i>`, `giveItem(-n)`, komunikat |
| Defeat / BringNpc / SpellCast: oddanie | `StopBringNPC`, flagi drużyny wyłączone | brak | jest |
| FollowNpc: aktywacja | inne FollowNpc → Lost | brak | jest |
| Arena: aktywacja / koniec | `SendToArena`, `gCArena_PS` | brak | log + raport jako brak |
| zdarzenia świata (liczniki) | `OnNPCKilled` … `OnEnclaveStateChanged` | własne sprawdzanie celów (`questGoals`, `G3A_Goal_`) | bez zmian – czeka na `CheckDeliveryEntitiesStatus` |

Kolejność dalszych prac:

1. Fundament (Fix 619): stany, przejścia, nagrody, `OnEndInfo` / `OnDelivery`, logowanie.
2. `CheckDeliveryEntitiesStatus` z samego `Game.dll` (deasemblacja tablicy skoków). Potem zdarzenia świata jako
   liczniki: `OnNPCKilled` i `OnNPCDefeated` z walki portu, `OnReceiveItem` z `Give` i handlu, `OnEnter` ze stref,
   `OnEnclaveStateChanged` z wyzwolenia miast. To zastąpi własne `questGoals`.
3. Porażki z `OnNPCKilled` (śmierć celu lub zleceniodawcy → Failed / Obsolete).
4. Arena (`SendToArena`, `gCArena_PS`, `OnLeave`), `SpellCast`.
5. Mapowanie nazw: `PoliticalSuccess` (wartości z plików `.quest` → klucze `GO_PoliticalFame_*` i reputacja
   `ModReputPol`), `AttribSuccess` (nazwy atrybutów `gCPlayerMemory_PS` → atrybuty portu).

## 4. Rdzeń w porcie (Fix 619)

- `Dialogs::State::status(zadanie)` – `gEQuestStatus` (z `nums`, dla starych zapisów z 4 stanów);
  `State::counter(zadanie, i)` – `DeliveryCounter`.
- `Viewer::questStatus(zadanie, do, dlaczego, z)` – reguły `SetStatus`, komunikaty, nagrody, stan portu.
- `Viewer::questChanged(zadanie, stan portu)` – dotychczasowe wywołania (rozmowy, historia) przechodzą przez
  `questStatus`.
- `Viewer::questAfterInfo(rozmowa)` – reszta `OnEndInfo` i `OnDelivery`.
- Polecenia `RunQuest`, `SucceedQuest`, `FailQuest`, `CloseQuest` (i portowe `CancelQuest`) – według
  `gCQuestManager_PS`.

Log (do szukania przy testach):

- `quest-core: <zadanie> <stan> -> <stan> (<przyczyna>): <nagrody>` – każda zmiana;
- `… refused (SetStatus 0x10157840)` – przejście, którego gra nie pozwala (stan portu wraca);
- `quest-core: info <rozmowa> c<warunek> quest <zadanie> type <typ>: …` – działania po rozmowie;
- `NOT MAPPED` – atrybut nagrody bez odpowiednika.

W panelu Skrypty i w raporcie skryptów: `SetStatus` (port) oraz braki `SendToArena`, `gCArena_PS::SetStatus`,
`AttribSuccess …`.

Ryzyka i co testować:

- **Stare zapisy:** bez `qstatus` warunki 12/13/20/21/22 działają jak dotąd; nowy stan pojawia się przy pierwszej
  zmianie zadania.
- **Podwójne zabieranie przedmiotów:** rozmowa Delivery typu HasItems z własnym `Give` tych przedmiotów od gracza.
  Log `OnDelivery HasItems, handed over: …` pokaże liczniki; sprawdzić ekwipunek po oddaniu.
- **Reactivator** przy znanym stanie wymaga teraz Lost i typu Arena. Zadania nie-arenowe, które port dotąd
  wznawiał, zostaną zamknięte (tak jest w grze).
- **`FailQuest` z Open** (dozwolone w grze) zamyka zadanie, którego bohater nie zaczął.
- **Nagrody sławy** używają nazw z plików `.quest` jako kluczy reputacji. Sprawdzić w logu, czy pasują do kluczy
  `ModReputPol` / `ModReputEnc`.

## 5. Rozmowy, nauka i kwestie SVM (Fix 663–668)

### `gCInfo_PS::Execute` (`Game.dll` 0x101c0a30)

Przed skryptem rozmowy, według `ConditionType`:

1. **16 Teach.**
   - Cena w punktach nauki: atrybut – `TeachAttribValue`, perk lub zaklęcie – `LearnPoints` szablonu. Bez nich
     999999 (0xf423f).
   - Przy zrównoważeniu alternatywnym (flaga ustawień silnika +0x1ea) STR, DEX i INT od 250 kosztują podwójnie.
   - Wymagania (0x100b5ff0):
     - `ReqSkill1` nauczony, inaczej komunikat `HUD_MissingSkill` (zaklęcie: `HUD_MissingSpell`) z
       `$(name)` = `FO_It_<nazwa>`;
     - każdy `ReqAttribN` ≥ wartość, inaczej `HUD_MissingAttrib` (`$(name)` = `ATTRIB_<tag>`, `$(value)`). Pole
       `ReqAttribNOp` nie jest używane.

     Gdy czegoś brak: `IS_Running_NoLearnRequirements`.
   - Potem cena > punkty bohatera → `IS_Running_NotEnoughLP`.
2. **17 Trade / 23 MasterThief.** Otwarcie handlu / plądrowania (`DoTrade` / `DoLoot`).
3. **`GoldCost` > 0** (każdy typ; przy lekcji STR/DEX/INT ≥ 250 i zrównoważeniu alternatywnym podwójnie):
   - brak stosu `It_Gold` co najmniej tej wielkości → `IS_Running_NotEnoughGold`;
   - inaczej złoto przechodzi do właściciela (0x101c6680).
4. **14 Join.** Skrypt `CanJoinPlayerParty`, odmowa → `IS_Running_NoParty`.
5. **24 EnclaveFriend.** `PlayerFame` miasta właściciela < 75 → `IS_Running_NoEnclaveReputation`.
6. **25 PoliticalFriend.** `PoliticalFame` bohatera u stronnictwa właściciela < 75 → `IS_Running_NoPoliticalReputation`.
7. Skrypt rozmowy, `IS_Running_ProcessInfo`.

`AreConditionsFulfilled` (0x101c3370; tablica indeksów 0x101c5e74, skoków 0x101c5de0):

- **Nie czyta `GoldCost`.** Rozmowa z ceną jest widoczna także bez złota.
- **Warunki 24 i 25 idą do gałęzi General (3).** O reputację gra pyta dopiero przy wykonaniu.

### Skrypty odmów (`Script_Game.dll`)

Każdy pokazuje komunikat gry, a potem rozmówca mówi kwestię (`_AI_SaySVM`, pierwszy argument to NPC; przy obiekcie
mówi bohater).

| skrypt | adres | komunikat | SVM |
|---|---|---|---|
| `IS_Running_NoLearnRequirements` | 0x100b6ae0 | `GO_NoLearnRequirements` (typ 6) | `NotReadyYet` |
| `IS_Running_NotEnoughLP` | 0x100b7bb0 | `GO_NotEnoughLP` (6) | `NotEnoughLP` |
| `IS_Running_NotEnoughGold` | 0x100b7850 | `GO_NotEnoughGold` | `NotEnoughGold` |
| `IS_Running_NoEnclaveReputation` | 0x100b6420 | `GO_RequiredEnclaveReputation` (`$(value)` 75, `$(name)` miasto) i `HUD_MissingPoints` (`$(value)` = 75 − sława), typ 17 | `No`, `NoFriendOfEnclave` (Ugrasal: kwestia `INFO_FILLER20060409010916`) |
| `IS_Running_NoPoliticalReputation` | 0x100b7270 | `GO_RequiredPoliticalReputation` (`$(name)` = `GO_PoliticalFame_PAL_<strona>`) i `HUD_MissingPoints`, typ 18 | `NoFriendOf` + `ORC`/`NRD`/`REB`/`MID`/`ASS`/`NOM`, potem `IDontTrustYou` |

### Odmowa rozmowy (`StartSayRefuseTalk` 0x10052280)

- `AIMode` 7 → `SleepRefuse`.
- Inaczej na zmianę (licznik `DAT_10118a84`: 0 → 1 → 2 → 0):
  - `FUN_10051a30`: strażnicy (`GuardRefuseFriend` / `GuardRefuse` / `NoMoreTroubleHere` według przestępstw
    i `GetSuspectComment`), `RevolutionHero`, nastawienie polityczne …, inaczej `NotNow`;
  - `FUN_10052080`: kobieta (`gEGender` 1) albo niewolnik (`IsSlave`) → `BetterGoNow`; przyjazny (`GetAttitude` 1)
    → `SeeYouLater`; inaczej `CertainlyBusy`;
  - `FUN_10052180`: to samo z `BetterNotTalk` / `TakeCare` / `DontDisturbMe`.

### W porcie

- **Fix 663.** Kwestie SVM poruszają ustami mówiącego według `.xlip` o nazwie pliku dźwięku.
- **Fix 664–665.** Odmowy z `Execute`. Rozmowy z ceną widoczne bez złota, warunki 24/25 jak General.
- **Fix 666.** Reputacja stronnictw na stronie zadań.
- **Fix 667.** Odmowa rozmowy z DLL w interpreterze (z `PropertyGender`, `GetSuspectComment`).

## 6. Handel i używanie przedmiotów (Fix 674–677)

### `OnPlayerGetGoldCost` (`Script_Game.dll` 0x1006b550)

Cena stosu = `max(1, trunc(GetGoldValue × f))`.

- **Bohater sprzedaje** (drugi argument to gracz): f2 = 0,3 (`0x10107438`); 0,6 (`0x101074e8`), gdy kupiec ma
  `TradeCategory` 1 (Valuable) i przedmiot `UseType` 31, albo `TradeCategory` 2 (Trophy) i `UseType` 41 lub 50.
  f1 = 1,0 (`0x101073e8`), z `Perk_Barter` 1,1 (`0x1010752c`); przyjazny kupiec (`GetAttitude` == 1) f1 += 0,1
  (`0x10107430`). f = f1 × f2; zrównoważenie alternatywne (setup +0x1ea): f −= 0,05 (`0x10107520`).
- **Bohater kupuje:** f = 1,0, z `Perk_Barter` 0,9 (`0x10107528`), przyjazny −0,1.

### `OnWantsToSell` (0x1006b020)

Pancerz (`UseType` 114) wygenerowany u kupca wymaga `PoliticalFame` u jego stronnictwa:

- zwykle: cena ≤ 10000 → 0, ≤ 65000 → 25, więcej → 50;
- zrównoważenie alternatywne: < 15001 → 0, < 22001 → 20, < 39001 → 25, < 79001 → 40, ≤ 120000 → 50, więcej → 60.

Za mało: `GO_RequiredPoliticalReputation` (`$(value)` próg,
`$(name)` nazwa stronnictwa), SVM `NoArmor`, odmowa. Wystarczy: SVM `Friend`.

### `OnPlayerUseStack` (0x10069d60)

Według `UseType`: 2–7, 9, 12, 24, 51, 52 → `PS_HUD_Equip`/`UnEquip`; 10, 11, 13, 14, 114 → pancerze i biżuteria;
15 → `PS_Magic`; 16 z zaklęciem → `PS_MagicPotion`, bez → jak 17; 17–23 i 32 → `PS_HUD_Use`
(`_AI_UseInventoryItem`); 44 → `PS_HUD_Use`; 54 → błogosławienie / trucizna broni.

### `GetQualityBonus` (0x1006af10)

Jakość 0x100 → −obrażenia/2; 0x20, 0x40, 0x80 → +10 każda (port: ostrzenie, błogosławienie, trucizna).

## Lista rozmów postaci i drużyna (`Game.dll`, Fix 1649)

- `gCInfoManager_PS::BuildMapInfosByOwners` (0x101cd2e0): rozmowy pogrupowane według właściciela, a na koniec listy
  każdego właściciela dopisane **wszystkie** rozmowy gracza (`g_strPlayerName`). Zostają te, których warunki są spełnione.
- `gCInfoManager_PS::GetInfoList` (0x101ce2f0): kolejno typ 0 (najwyżej jedna), 1 (jedna), 7, 2, potem 3 i 4 posortowane
  (`SortInfosCbk`). W głównej liście tylko rozmowy bez `Parent`.
- `OnInfoScriptFinished` (0x101cd5a0): po rozmowie, która ma dostępne dzieci (`AreChildInfosAvailable`), lista to **same
  dzieci** (`GetChildInfoList` 0x101ce750, `ChildMode`). Jedna pozycja na liście wykonuje się sama, bez menu.
  W tym trybie kolejność po każdej kwestii: `ClearChildren` (+0x90) oznacza rodzeństwo jako powiedziane; własne dzieci;
  inaczej pozostałe dzieci rodzica (nie po Back 52; po StepBack 53 poziom wyżej); inaczej lista główna (typy 7, 2, 3, 4).
  Zostaje sam End 51: wykonuje się od razu. End, Trade, MasterThief i NothingToSay prowadzą do `EndInfoManager`
  (0x101cda80), który w trybie podrzędnym tylko wraca do listy głównej, a poza nim kończy rozmowę. W porcie: Fix 1652
  (`Dialogs::nextUnder`, `children`). Typ 4 (menu) jest otwarty tylko, gdy `AreChildInfosAvailable` (0x101ce1f0).
- `gCInfo_PS::IsPermanent` (0x101c2ed0): wielorazowe są `Permanent`, typy 0 i 4, warunki 9, 51, 52, 53 i rozmowy gracza;
  tylko pozostałe `Execute` oznacza jako powiedziane.

| Warunek | Kiedy (`AreConditionsFulfilled`) | Po rozmowie (`OnEndInfo`) |
|---|---|---|
| 14 Join | `PartyEnabled`, przywódcą nie jest gracz albo `Waiting` | `JoinPlayerParty` |
| 15 Dismiss | przywódcą jest gracz i (`PartyEnabled` albo `PartyMemberType` 4) | `DismissPlayerParty` |
| 28 MobJoin | `MobEnabled`, przywódcą nie jest gracz albo `Waiting`, `Reto_FreeMine` w toku (albo nieznane) | `JoinPlayerMob` |
| 29 SlaveJoin | `SlaveryEnabled`, przywódcą nie jest gracz albo `Waiting` | `JoinPlayerSlavery` |
| 33 MobDismiss | `MobEnabled`, przywódcą jest gracz | `DismissPlayerMob` |
| 34 Wait | przywódcą jest gracz, nie `Waiting`, `PartyMemberType` nie 4 | `WaitPlayerParty` |
| 36 Animal | jak w `docs/walka.md` | `EndDialogTimestamp` = teraz |
