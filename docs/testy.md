# Testy

## Testy bez gry (`ctest`, `ninja check_combat`)

Programy z `tests/` (walka na zastępczych ciałach, NPC, materiały, zadania i przejście fabuły na sztucznym grafie – Fix
1206…) – nie potrzebują plików gry. Przed commitem
zmian walki: `ninja check_combat` (musi skończyć się „all passed”).

## Przejście fabuły (Fix 1204–1205)

Symulacja całego grafu rozmów i zadań bez grania – sprawdza, czy fabuła gdzieś nie utyka. Działa na kopii stanu rozmów
(`Dialogs::State`), zadań i torby bohatera; świat i gra gracza nie są ruszane. Kod: `src/story.cpp` (`StoryWalk`),
wywołanie: `Viewer::storyTest` (`src/scenario.cpp`).

### Uruchomienie

- konsola: `test story` – od początku nowej gry (pusty stan rozmów i zadań, pusta torba, wszyscy żywi);
  `test story here` – od stanu tej gry (rozmowy, zadania, torba, martwe postacie);
- albo w ustawieniach **Testy i logi → Przejście fabuły** („uruchom”, od początku gry).

Trwa sekundy (na komputerze z 4600 sztucznymi rozmowami i 17 gałęziami ok. 0,7 s); gra w tym czasie stoi. Wynik: linie
`STORY …` w logu i krótki plik `Gothic3Android/story.txt` – ten plik odsyła użytkownik.

### Jak liczy

1. Pętla do punktu stałego, osoba po osobie („rozmowa”): otwarte rozmowy tej osoby (warunki jak w grze –
   `Dialogs::open`, czyli `gCInfo_PS::AreConditionsFulfilled` w porcie; miejsce: bohater jest w mieście z `Folder`
   rozmowy) są „mówione” po kolei (najpierw cel gałęzi, potem `SortID`); po rozmowie `TalkedToPlayer` (koniec `Hello`).
   Jednorazowe raz, `Permanent` też tylko raz (drugi raz nic nowego nie daje). End / NothingToSay / Back / StepBack
   liczą się jako osiągnięte, nic nie robią.
2. Powiedziana rozmowa robi to, co port: `GoldCost` (`gCInfo_PS::Execute`), polecenia zmieniające stan rozmów
   (`Give`/`GiveAll`/`Erase`/`Wear`/`Use` – torba; `SetGameEvent`/`ClearGameEvent`; `RunQuest`/`SucceedQuest`/`FailQuest`/
   `CloseQuest`/`CancelQuest` z przejściami `gCQuest_PS::SetStatus` 0x10157840 i nagrodami sławy; `SetTeachEnabled`,
   `SetTradeEnabled`, `SetPartyEnabled`/`SetMobEnabled`/`SetSlaveryEnabled`, `JoinPlayer`, `SetChapter`, `ModReput*`,
   `SetRevolutionEnabled`/`SetRaidEnabled`, `EndGame`), `Dialogs::told` (Activator/Reactivator → Running, Delivery →
   Success), `OnDelivery` HasItems (oddanie przedmiotów), Join/Dismiss/MobJoin/SlaveJoin/MobDismiss właściciela, DoCancel.
   Polecenia, które ruszają tylko świat (rutyny, sektory, drzwi, efekty, dźwięki), nic tu nie zmieniają.
3. Gdy nic się już nie otwiera – część świata jako **założenia** (linie `STORY all assumed: …`):
   - zadanie aktywne typu 2/3/4/5/6/8/10/11/13 (zabij, pokonaj, przepędź, arena, przyprowadź, dojdź, uwolnij miasto,
     rzuć czar): cel osiągnięty (`G3A_Goal_<zadanie>`), zadanie bez rozmowy kończącej → Success; przy „zabij” cele
     (`DeliveryEntities`) są od tej chwili martwe – ich rozmowy się zamykają;
   - typ 0 (przynieś): brakujące `DeliveryEntities` w torbie; typ 7 (prowadzenie): przewodnik doszedł (`G3A_Arrived_`);
   - rozmowa czeka tylko na przedmiot (`CondItems`): przedmiot znaleziony; na zdarzenie, które ustawia skrypt albo
     `UseFunc` rzeczy świata (`storyEventSource`, Fix 1138): zdarzenie ustawione;
   - za mało złota na `GoldCost`/oddanie: złoto zarobione; EnclaveFriend/PoliticalFriend: sława 75 przyjęta.
   Potem znów punkt 1, aż nic nowego.
4. **Gałęzie** (każda na osobnej kopii): `all` – wszystko, co się otworzy, w kolejności danych; `side:<strona>` dla każdej
   strony z `PoliticalSuccess` zadań – cel: rozmowy kończące jej zadania, pomijane: kończące zadania z `PoliticalFailure`
   tej strony i rozmowy ustawiające to, co zamyka cel (`ConditionPlayerKnowsNot` w łańcuchu celu, porażka/anulowanie
   potrzebnych zadań); `end:<osoba>/<rozmowa>` dla każdej rozmowy z `EndGame` (do 12) – pomijane pozostałe zakończenia i to,
   co zamyka to jedno.

### Wynik (`story.txt`)

Dla każdej gałęzi: rozmowy osiągnięte z wszystkich (osobno: sytuacyjne, zamknięte wyborem gałęzi, po fakcie), zadania
ukończone/nieudane/aktywne, zakończenia (`EndGame`) i rozdziały (`SetChapter`), liczba założeń według rodzaju, dla gałęzi
innych niż `all` różnica ukończonych zadań, cel gałęzi nieosiągnięty, **aktywne zadania, które się nie zamykają** (z
przyczyną: co blokuje rozmowę kończącą). Na końcu **GDZIE FABUŁA UTYKA**: rozmowy nieosiągnięte w żadnej gałęzi, z
przyczyną źródłową (blokada śledzona wstecz: rodzic → zdarzenie → kto je ustawia → zadanie → kto je zaczyna/kończy …):

- **[a] brak w porcie** – warunek nieznany `Dialogs::open`, cel typu zadania, którego port nie pilnuje, zadanie
  „przynieś” bez rozmowy oddania (gra może je kończyć `OnReceiveItem`/`CheckDeliveryEntitiesStatus`, portu brak);
- **[b] tak samo w oryginale** – warunek, którego gra nie otwiera (1, 23, 30, 40–49), zdarzenie, którego nic nie
  ustawia (z listy martwych z Fix 1138 albo bez źródła – wtedy może to być skrypt, którego port nie zna), zadania bez
  rozmowy startu/końca, Delivery u złej osoby;
- **[c] założenie symulacji** – warunki sytuacyjne (przestępstwa, strażnik, drużyna, nauka, handel, czas – nie grane),
  postać martwa (w zapisie albo zabita dla zadania), `Hello` po pierwszej rozmowie, przedmiot, którego nie wolno mieć;
- [x] wybór gałęzi i [d] po fakcie – liczone, nie wypisywane jako utknięcia.

Ostatnia linia: polecenia osiągniętych rozmów, których port nie wykonuje.

### Ograniczenia

Kolejność „rozmów” jest zachłanna (pierwsza otwarta wygrywa), więc wybory wykluczające poza stronami i zakończeniami
rozstrzyga kolejność danych. Atrybuty, poziom, pora dnia nie są warunkami rozmów w grze (wymagania nauki sprawdza
`Execute` – lekcje są sytuacyjne). `ClearChildren` nie jest obsługiwane (port też go nie ma). Wynik mówi, gdzie graf się
nie domyka – nie zastępuje grania (walka, prowadzenie, skrypty świata). Lista w `DoIT.md` („Rozmowy i zadania”).

## Testy scenariuszy w grze (Fix 1203)

Sprawdzają rzeczy, które wymagają prawdziwego świata (World, walka portu, skrypty `Script_Game.dll`, zapis), na
telefonie z danymi gry gracza.

### Uruchomienie

- konsola (tryb testowy): `test scenarios` – wszystkie po kolei; `test <nazwa> [postać]` – jeden;
- albo w ustawieniach **Testy i logi → Testy scenariuszy** (stuknięcie „uruchom”).

W trakcie nie dotykać ekranu: otwarcie pauzy, torby albo konsoli przerywa testy (wynik FAIL „przerwany przez gracza”,
kopia gry się wczytuje). Okienka wskazówek i rozmowy, które wejdą w drogę, są zamykane.

### Kopia gry

Przed pierwszym scenariuszem gra zapisuje się do `Gothic3Android/saves/scenario_backup.sav` (zwykły zapis portu).
Po każdym scenariuszu i na końcu ta kopia jest wczytywana – każdy scenariusz zaczyna od tego samego stanu, a gra gracza
zostaje taka, jak przed testem. Scenariusz `quicksave` odkłada szybkie zapisy gracza (`quicksave1..5.sav` i miniatury) do
`saves/scenario_qs/` i przywraca je razem z datami plików (kolejność rotacji się nie zmienia). Kopia `scenario_backup.sav`
zostaje na dysku.

### Wynik

W logu:

```
SCENARIO <nazwa>: begins (1 of 7, Fix …)
SCENARIO <nazwa>: step N - waits for: …
SCENARIO <nazwa>: PASS (co widział) [Fix …, czas s]
SCENARIO <nazwa>: FAIL – <co było, czego oczekiwano, które linie logu obejrzeć> [Fix …, czas s]
SCENARIO <nazwa>: SKIP – <dlaczego nie dało się go tu uruchomić>
SCENARIOS: N passed, M failed, K skipped
```

oraz krótki plik `Gothic3Android/scenarios.txt` (data, rozmiar `Script_Game.dll`, linie wyników, podsumowanie) – ten plik
odsyła użytkownik.

### Czas

Świat biegnie w czasie rzeczywistym: logika klatki (`World::updateNpcs`, walka, skrypty) jest wykonywana w
`Viewer::render` razem z rysowaniem (pozy postaci są liczone do buforów tej klatki), więc szybszej pętli samej logiki
nie ma. Czekania liczą sekundy gry (bez czasu ekranu wczytywania); limit jednego scenariusza 180 s gry / 300 s
rzeczywistych. Przewijanie czasu i nieśmiertelność z konsoli są na czas testów wyłączone. Całość: ok. 3–6 min.

### Scenariusze

Ustawienie sytuacji idzie funkcjami portu jak przyciski gracza – logika, którą test sprawdza, nie jest omijana.
Liczby czekania i odległości są wartościami testu (nie gry).

| nazwa | poprawki | gdzie | co robi | co sprawdza |
|---|---|---|---|---|
| `raid` | 1189, 1191, 1196, 1197, 1198 | początek nowej gry, Ardea (do 90 m od środka) | życie bohatera do 8 %, czeka na cios orka | obrońcy napadu: tylko Hamlar (`militia`/`defender`); niewolnicy `Slave_*` poza walką; cele orków (`npcFightTarget`): bohater, towarzysz albo Hamlar; ogłuszenie (nie śmierć); po ogłuszeniu ork walczy z kimś innym; nieprzytomny 3–12 s (gracz 5 s, `FUN_10007790`); po wstaniu stan walki `idle` i przyciski odblokowane (`heroDownLock`) |
| `calm [postać]` | 808, 1192 | spokojna osoba do 40 m (bez punktu straży), albo podana | bohater 110 cm przed nią, broń wyciągnięta, cios (wciśnięcie ataku) co 1,5 s | pierwszy cios: zadanie `ZS_ReactToDamage`; drugi: walka (wrogi albo cel = bohater); życie bohatera do 10 % – powalenie bez zabicia; wstaje |
| `quicksave` | 1190 | wszędzie | +137 złota, szybki zapis, −50 złota i 4 m w bok, szybkie wczytanie | zapis trafił do wolnego/najstarszego miejsca i jest najnowszy; po wczytaniu złoto i miejsce (< 150 cm) jak w zapisie |
| `rune` | 1188 | wszędzie | runa teleportu z ekwipunku (wyuczona) albo zwój (z ekwipunku lub dany do testu) na pasek (miejsce 0), użycie jak klawiszem paska | teleport > 10 m; przez 3 s: brak runy w ręce, PS_Magic wyłączony, nic wybranego; brak linii `PS_Magic_Reload 0x1007ca40` |
| `campfire` | 1157, 1169, 1174 | ognisko (UseType 88) do 40 m | bohater 150 cm od ogniska, użycie jak przyciskiem akcji – bez surowego mięsa, potem z 2× `It_Meat_Raw` | bez mięsa brak okna smażenia; z mięsem okno otwarte i nadal otwarte po 0,8 s; smażenie (jak stuknięcie w oknie) daje +2 `It_Meat_Fried`, 0 surowego, okno zamyka się samo |
| `perception [postać]` | 646, 1199 | zwierzę `GetAttitudeToPlayer` 3 Angry (albo 4 Hostile) do 60 m | jedno wywołanie `AssessActivePerception` na sucho, bohater 9 m od zwierzęcia, broń schowana | `Script_Game.dll` = 1 265 664 B; `AssessActivePerception` (0x100295f0) dochodzi do końca; w 15 s `ZS_Threaten` albo atak |
| `dual` | 1165, 1175, 1201 | wszędzie | `Perk_1H1H_1` (dany, jeśli brak), dwie bronie 1H (z ekwipunku albo dane), druga do lewej ręki, wyciągnięcie | druga broń w lewej ręce (`dualWield`); walka na ruchach pary; `Attack`, `QuickAttackR`, `QuickAttackL` z plików `_1h_1h_` |

W każdym scenariuszu: bohater nieprzytomny (`ZS_Unconscious`) w stanie walki Idle ponad 1 s to FAIL („słup soli”,
Fix 1198).

### Czego jeszcze nie ma

Pojedynek z Toporkiem, uwolnienie niewolników i Kliffa – potrzebują zapisu w tym miejscu fabuły i przebiegu rozmów
(do dodania z zapisem od użytkownika). Lista w `DoIT.md` (sekcja „Sterowanie, HUD, ekwipunek, ustawienia”).

## Sprawdzenie zawartości świata (Fix 1355)

Czy port wczytuje świat tak jak pliki gry: rośliny (`eCVegetation_PS`), obiekty stałe i ich położenie.

1. W grze konsola `test content`. Port w tle (minuta–dwie, gra działa dalej) czyta jeszcze raz każdy plik komórki
   (`G3_World_01_x…_CStat.node`) tym samym kodem, którym wczytuje komórki. Zapisuje `Gothic3Android/content.txt`:
   dla każdego pliku i siatki liczbę obiektów i roślin oraz sumę ich położeń, na końcu siatki bez pliku w archiwach.
   Po zakończeniu w logu linia `content: … (Fix 1355)`.
2. W Termux: `cd ~/Gothic/g3/tools && python sprawdz.py` (opcje: `--content PLIK`, gdy content.txt jest gdzie
   indziej; `--only REGEX` dla części plików). Skrypt czyta te same pliki z archiwów własnym parserem i zapisuje
   `Download/sprawdz.txt`. Sam content.txt szuka w `Gothic3Android/` obok `Data`, potem w `Download/`.

Co pokazuje `sprawdz.py`:

- rośliny czytane jako tabela (rekordy po 44 B jeden za drugim) w porównaniu z tym, co przyjmuje test portu (szuka
  pojedynczych rekordów: kwaternion jednostkowy, skale 0,05–20, ostatni bajt 0xff); rekordy pomijane przez port z
  przyczyną; czy u32 przed tabelą to liczba rekordów (potwierdzenie układu);
- dla każdej pary (plik, siatka): inna liczba albo ta sama liczba w innych miejscach (średnie położenie);
- obiekty z pliku, których port nie ma, i odwrotnie (drzewa `.spt` i animowane `.xact` port bierze z innych bloków,
  więc porównywane są tylko `.xcmsh` / `.xlmsh`);
- siatki bez pliku w archiwach;
- (Fix 1361) w komórkach i warstwach miejsc (`_shyb.node`, `.lrentdat`): efekty, światła, rzeczy do użycia
  (`UseType`), zamki (stan/trudność), drzwi (stan), zestawy skarbów, przedmioty `It_*` – liczba i położenie na plik;
- (Fix 1361) postacie: encje z `gCNPC_PS` w plikach postaci, których port nie czyta; osoby odczytane, których świat
  nie ma (albo ma mniej); osoby w świecie spoza plików postaci.

Bez content.txt skrypt sprawdza tylko własny odczyt (rośliny pomijane przez test portu). Wynik: same nazwy plików i
siatek oraz liczby.
