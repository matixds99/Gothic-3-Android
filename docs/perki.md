# Perki – gdzie działają w porcie

Przegląd z 23.12 (po Fix 1472): wszystkie nazwy `Perk_*` z `Script_Game.dll` (70) i miejsce, gdzie gra je sprawdza.
„Interpreter” – funkcja skryptu biegnie w porcie w interpreterze oryginalnego `Script_Game.dll`, więc perk działa bez
osobnego kodu portu. „Dane” – perk jest wymaganiem z szablonów `.tple` (broń `RequiredSkill1..2`, przepis
`gCRecipe_PS`, trofea), port czyta je ogólnie. Nazwy opisów z internetu, których nie ma w grze („Cichy łowca”, „Łowca
paladynów”, „Wzmacnianie pancerzy”, osobne „Skórowanie gadów”), pominięte.

| Perk | Gdzie w grze | Port |
|---|---|---|
| `Perk_1H_1`, `Perk_Axe_1`, `Perk_Staff_1`, `Perk_Bow_1`, `Perk_Crossbow_1`, `Perk_Shield_1` | dane (wymagania broni, poziom walki 0x1002afc0) | `canEquip`, poziom walki (Fix 586) |
| `Perk_1H_2/_3`, `Perk_Axe_2/_3`, `Perk_Staff_2/_3`, `Perk_1H1H_2`, `Perk_1H1H_SecretBonus`, `Perk_OrcSlayer`, `Perk_Paladin` | `GetPlayerSkillDamageBonus` 0x1002e410 | interpreter (Fix 565) |
| `Perk_Bow_2/_3`, `Perk_Hunter_1/_2`, `Perk_OrcHunter` | to samo, gałąź strzały (`gEUseType` 4) | interpreter, typ pocisku od Fix 1467 |
| `Perk_Crossbow_2/_3` | premia (bełt), napinanie `FUN_100042a0`, `_AI_HoldRightInventoryItem_Base` | interpreter + `ranged.cpp` |
| `Perk_1H1H_1` | `FUN_10002550`, `_AI_TakeItem`, `OnPlayerUseQuickSlot` | druga broń 1H (Fix 1165) |
| `Perk_Shield_2` | `AssessHit`, 0x1002b470 | stałe walki (`shieldPerk2`) |
| `Perk_StaffMagic` | `HasStaffMagicParade` | parada kosturem |
| `Perk_Firemage`, `Perk_Watermage`, `Perk_Darkmage` | premia czaru, czas czaru, przemiana | `magic.cpp`, `transform.cpp` |
| `Perk_Druid` | `GetTransformDuration` | `transform.cpp` |
| `Perk_MasterMage` | many w `OnTick` 0x100b0790 | regeneracja many |
| `Perk_MasterGladiator` | życie w `OnTick` 0x100b0360 | regeneracja życia |
| `Perk_Sprinter` | wytrzymałość 0x100b0520 | `heroStaminaTick` |
| `Perk_Learn` | `GiveXP`, `TransformBack` | `awardXp` |
| `Perk_LightArmor`, `Perk_HeavyArmor` | `GetProtection(ForHUD)` | `heroProtection` |
| `Perk_ResistHeat`, `Perk_ResistCold` | `CanBurn` / `CanFreeze`, ochrona, wytrzymałość w upale/zimnie | statusy; wytrzymałość w upale/mrozie Fix 1474 |
| `Perk_ImmuneToPoison` | `CanBePoisoned` | Fix 1406 |
| `Perk_ImmuneToDisease` | `CanBeDiseased` | Fix 1468 |
| `Perk_KnockOut`, `Perk_Assassin` | `AssessHit` | Fix 1464–1466 |
| `Perk_LockPick_1/_2/_3` | `CanOpen`, `_AI_Unlock` | `lockCheck`, ruch wytrycha Fix 1472 |
| `Perk_PickPocket_1/_2/_3` | warunek rozmowy, `PickPocket` | `viewer_crime.cpp` |
| `Perk_Sneak_1/_2` | skradanie, postrzeganie stworzeń | skradanie (Fix 644), `creatures.cpp` |
| `Perk_Acrobatic` | `OnMovementModeChanged` | upadki |
| `Perk_Barter` | `OnPlayerGetGoldCost` | ceny |
| `Perk_Excuse` | `_AI_Excuse` | wymówki |
| `Perk_MasterThief` | `PickPocket`, `AddEnclaveTheftCount`, `PS_Normal_Loop` | alternatywny balans; kradzież u śpiących Fix 1470 |
| `Perk_Mining` | `GeneratePickOreInventory` | wydobycie |
| `Perk_PoisonBlade` | `OnPlayerUseStack` | zatruwanie ostrza |
| `Perk_SharpenBlade` | `PS_Interact`, 0x10068040 | ostrzenie |
| `Perk_Smith_1/_2/_3`, `Perk_PotionHP/MP/Perm/Poison/Transform`, `Perk_FireArrow`, `Perk_PoisonArrow`, `Perk_SharpArrow`, `Perk_ExplosiveArrow` | dane (`ReqSkill` przepisu) | rzemiosło, wymaganie przepisu |
| `Perk_TrophyFur`, `Perk_TrophySkin`, `Perk_TrophyTeeth` | dane (`RequiredSkill` trofeów) | łupy zwierząt |
| `Perk_Orcslayer` | tylko nazwa w napisach (szablon `It_Perk_Orcslayer`) | to samo co `Perk_OrcSlayer` |

Zostało (nie perk, ale z tych samych opisów): `Hero_Sneak_*_Ambient_Loop` (kiedy silnik gra go zamiast `Move_Stand` –
nieodczytane, `DoIT.md`). Temperatura dla `Perk_ResistHeat/Cold`: Fix 1474.

## Kolejność w oknie umiejętności (Fix 1478)

Gra nie sortuje stosów perków (`gCInventoryStack::CompareSkill`, `Game.dll` 0x100c2860, zwraca 0). Siatki pokazują je w kolejności dodania przez `InventoryAssureStartupItems` (`Script_Game.dll` 0x100784a0), każdy w siatce swojej kategorii (`gESkillCategory`). `Perk_1H1H_SecretBonus` na PC u nowej postaci niewidoczny – port pokazuje go dopiero po nauczeniu (zgadywane, warunek w grze nieodczytany).
