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
   rozmowy) są „mówione” po kolei (najpierw cel gałęzi, potem rozmowy ważne – typ 1/2, osoba zaczyna sama – i wybory w
   kolejności menu gry: `SortInfosCbk` 0x101cde00 – typ warunku, potem `SortID`; Fix 1577, wcześniej sam `SortID`); po
   rozmowie `TalkedToPlayer` (koniec `Hello`). Rozmowy testowe twórców (folder `Test_Quests/…`: osoby `Auftraggeber`,
   `FidelCastro`, `Talkmaster`, skróty `sh` z `Test_Quests/Storyhelper`) są pomijane i liczone osobno (Fix 1576: wcześniej
   przejście mówiło ich 358 – uruchamiały i kończyły zadania, dawały przedmioty zadań i zdarzenia zakończeń od razu).
   Przejście od nowej gry zaczyna z torbą i umiejętnościami `InventoryAssureStartupItems` (Fix 1579).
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
   potrzebnych zadań); `god:Innos` / `god:Adanos` / `god:Beliar` (Fix 1376: zadania `<Bóg>_*` jako cel, zakończenia zadań pozostałych bogów omijane; linia `ZADANIA BOGA`; Fix 1588: nie omija zadania innego boga, które ta droga sama zaczyna – rozmową czekającą na zdarzenie z rozmów własnych zadań boga albo `RunQuest` w nich; droga Beliara zabija Zubena w `Innos_KillZuben` po `Beliar_chosen`, dopiero to daje `Beliar_Zuben_OK`, `Epilog_Beliar` i `EndGame`; nagłówek: `rozpoczynane na tej drodze`); `end:<osoba>/<rozmowa>` dla każdej rozmowy z `EndGame` (do 12) – pomijane pozostałe zakończenia i to,
   co zamyka to jedno.

### Wynik (`story.txt`)

Dla każdej gałęzi: rozmowy osiągnięte z wszystkich (osobno: sytuacyjne, testowe twórców, zamknięte wyborem gałęzi, po fakcie), zadania
ukończone/nieudane/aktywne, zakończenia (`EndGame`) i rozdziały (`SetChapter`), liczba założeń według rodzaju, dla gałęzi
innych niż `all` różnica ukończonych zadań, cel gałęzi nieosiągnięty (Fix 1589: bez innych zakończeń zadań, które w tej
gałęzi już ukończyła inna rozmowa – tylko ich liczba), **aktywne zadania, które się nie zamykają** (z
przyczyną: co blokuje rozmowę kończącą). Na końcu **GDZIE FABUŁA UTYKA**: rozmowy nieosiągnięte w żadnej gałęzi, z
przyczyną źródłową (blokada śledzona wstecz: rodzic → zdarzenie → kto je ustawia → zadanie → kto je zaczyna/kończy …):

- **[a] brak w porcie** – warunek nieznany `Dialogs::open`, cel typu zadania, którego port nie pilnuje, zadanie
  „przynieś” bez rozmowy oddania (gra może je kończyć `OnReceiveItem`/`CheckDeliveryEntitiesStatus`, portu brak);
- **[b] tak samo w oryginale** – warunek, którego gra nie otwiera (1, 23, 30, 40–49), zdarzenie, którego nic nie
  ustawia (z listy martwych z Fix 1138 albo bez źródła – wtedy może to być skrypt, którego port nie zna), zadania bez
  rozmowy startu/końca, Delivery u złej osoby;
- **[c] założenie symulacji** – warunki sytuacyjne (przestępstwa, strażnik, drużyna, nauka, handel, czas – nie grane),
  postać martwa (w zapisie albo zabita dla zadania), `Hello` po pierwszej rozmowie, przedmiot, którego nie wolno mieć,
  `Dismiss` towarzysza, którego bierze do drużyny wspólna rozmowa bohatera `Join` / `SlaveJoin` / `MobJoin` (wybór gracza,
  Fix 1590; wcześniej [b] „nothing sets it”);
- [x] wybór gałęzi i [d] po fakcie – liczone, nie wypisywane jako utknięcia.

Ostatnia linia: polecenia osiągniętych rozmów, których port nie wykonuje.

### Ograniczenia

Kolejność „rozmów” jest zachłanna (pierwsza otwarta wygrywa), więc wybory wykluczające poza stronami i zakończeniami
rozstrzyga kolejność danych. Atrybuty, poziom, pora dnia nie są warunkami rozmów w grze (wymagania nauki sprawdza
`Execute` – lekcje są sytuacyjne). `ClearChildren` nie jest obsługiwane (port też go nie ma). Wynik mówi, gdzie graf się
nie domyka – nie zastępuje grania (walka, prowadzenie, skrypty świata). Lista w `DoIT.md` („Rozmowy i zadania”).

## Tester rozmów (Fix 1574)

Sprawdza, czy w tej grze nie przepadły rozmowy, które da się powiedzieć w przejściu od nowej gry, i dlaczego.

### Uruchomienie

- konsola: `test dialogs`; przycisk „Tester rozmów” w „Testy i logi”;
- sam po wczytaniu gry (linie `DIALOGS loaded game: …` w logu);
- strażnik w trakcie gry: co 2 s, gdy zmieni się stan rozmów (powiedziane, zadania, zabici), sprawdza, czy rozmowa
  potrzebna innym (ustawia zdarzenie albo jest rodzicem innych, zaczyna zadanie, którego nic innego nie zaczyna) zamknęła
  się na zawsze. Wtedy od razu liczy całość, pisze w logu `DIALOGS watch: closed for good just now …` i nowe łańcuchy,
  a na ekranie pokazuje komunikat „Tester rozmów: utracone rozmowy …”.

### Jak liczy

Dwa przejścia fabuły (jak `test story`, gałąź „all”): od nowej gry (raz na sesję, ok. 0,1 s na PC, ok. 0,3 s na
telefonie) i od stanu tej gry. Rozmowa **utracona** = osiągalna od nowej gry, nieosiągalna stąd i nie powiedziana.
Każdą utraconą rozmowę łańcuch warunków prowadzi wstecz do **korzenia**: rozmowy, która sama zamknęła się na zawsze
(np. `Hamlar/FILLER864`, warunek 19 „Ready”: tylko przy zadaniu `Gorn_ShowReddock` otwartym albo trwającym). Rozmowy
z jednym korzeniem są jedną grupą, razem z zadaniami, których już nie da się zacząć.

„Zamknięta na zawsze” według zasad gry: osoba nie żyje; zadanie w stanie, z którego `gCQuest_PS::SetStatus` nie wraca
(Success, Failed, Obsolete, Cancelled, Won), a warunek chce innego; zdarzenie, którego rozmowa nie może znać, ustawione
i żadna rozmowa go nie czyści.

Grupa jest utracona tylko wtedy, gdy jej korzeń jest zamknięty na zawsze w stanie tej gry (Fix 1578). Gdy przejście stąd
nie dochodzi do rozmowy, ale nic w stanie gry jej nie zamyka (przejście poszło inną drogą, np. inny Activator tego samego
zadania), grupa trafia do sekcji „NIEPEWNE” i nie liczy się jako utracona. Przykład z 24.12 (nowa gra): pięć mikstur many
bohatera otwierało u Pyrana drugi Activator, przejście kończyło `Pyran_BringPotions` przed wyborem nagrody i tester
zgłaszał nagrodę jako utraconą.

### Wynik (`Gothic3Android/dialogs.txt`)

- podsumowanie: rozmowy, osiągalne od nowej gry, powiedziane, osiągalne stąd, utracone, otwarte teraz;
- **UTRACONE ŁAŃCUCHY**: korzeń, kategoria i przyczyna, co przepadło razem z nim, droga wstecz („Javier/… <- Hamlar/… <-
  Hamlar/…”), zadania, których już nie da się zacząć. Kategorie: [d] kolejność gry (zamknęła się, zanim ją powiedziano –
  sprawdzić na PC, czy w tym miejscu fabuły jest jeszcze dostępna; jeśli tak, błąd portu), [x] wybór, [c] śmierć albo
  założenie, [a] port, [b] tak samo w grze;
- pojedyncze utracone (inne zakończenia, powitania);
- **NIEPEWNE**: przejście z tego stanu ich nie osiąga, ale nic ich nie zamyka (nie utracone; korzeń i przyczyna z przejścia);
- **ZADANIA AKTYWNE**: czym kończy się teraz każde trwające zadanie (rozmowa oddania otwarta teraz, a jeśli nie – dlaczego;
  liczniki);
- rozmowy otwarte teraz według osób (gdyby bohater stał przy tej osobie).

### Rozmowy, które nie odpalają się w świecie (Fix 1575)

Przejście fabuły widzi tylko warunki rozmów. Co blokuje rozmowę w samym świecie, tester łapie w trakcie gry, a w
`dialogs.txt` jest to sekcja „NIE ODPALIŁY SIĘ W TEJ GRZE”:

- **przy każdej rozmowie**: rozmowy tej osoby otwarte według fabuły (bohater w miejscu rozmowy, bez świata), a w tej
  rozmowie zamknięte, z przyczyną (miejsce – Folder, zgadywane przez port; `ConditionOwnerNearEntity` 500 cm; cel oddania
  mierzony w świecie; odmowa `AssessTalk`); w logu `DIALOGS talk …`;
- **rozmowy ważne** (typ 1 Important, 2 News – osoba zaczyna sama): otwarta 20 s, osoba do 6 m od bohatera (bez broni
  w ręku), a rozmowy nie zaczęła; w logu `DIALOGS important …` ze stanem osoby (śpi, siedzi, rozmawia z kimś,
  tylko bohater zaczyna). Progi 6 m i 20 s są nasze;
- **osoby nieobecne**: rozmowy otwarte teraz, których osoby nie ma w świecie, nie żyje albo jest w wyłączonym sektorze
  (z rozmowami, które go włączają); w logu `DIALOGS absent …`. Właściciel, który nie jest ani osobą, ani rzeczą z
  rozmowami, jest szukany jako encja w plikach świata (raz na sesję): „BRAK OSOBY: encja … jest w plikach świata” albo
  „BRAK W ŚWIECIE … ani encja w plikach świata” (Fix 1580); gdy jakaś rozmowa tworzy go poleceniem `Spawn` (szablon
  ID1), „pojawia się dopiero przez Spawn w rozmowie …” z informacją, czy ta rozmowa już była (Fix 1591). Rozmowy testowe twórców nie są tu wypisywane. Przy zadaniach aktywnych: gdzie są osoby, u których się
  kończą (miasto, odległość). Osoby z otwartymi rozmowami, które odmawiają rozmowy, bo pamiętają przewinienie bohatera
  (`LastPlayerCrime`), są w „OTWARTE, ALE OSOBA ODMAWIA ROZMOWY” (Fix 1599).

### Ograniczenia

Te same założenia co `test story` (zabicie, przyprowadzenie, dojście, przedmioty świata – brane jako zrobione), więc
„osiągalne stąd” jest raczej za szerokie niż za wąskie: tester nie zgłosi straty, którą tylko gra w świecie by spowodowała.
Rozmowy sytuacyjne (handel, nauka, przestępstwa, drużyna) nie są liczone. Tester nie wykryje rozmowy, którą port
otwiera, a gra by nie otworzyła, ani rozmowy zamkniętej od samego początku gry przez błąd warunku w porcie: takie
pokazuje `test story` w „GDZIE FABUŁA UTYKA” (kategoria [a]).

## Naprawa rozmów (Fix 1593)

Odblokowuje rozmowy, które ta gra straciła tylko przez kolejność: zadanie poszło dalej, zanim bohater zapytał. Przykład:
rozmowa Hamlara FILLER864 ma warunek Ready zadania `Gorn_ShowReddock` – otwarta tylko, gdy to zadanie jeszcze się nie
zaczęło albo trwa (tak samo w oryginale: `AreConditionsFulfilled`, `Game.dll` 0x101c3370). Gdy Gorn doprowadzi bohatera
do Reddock, zanim ten porozmawia z Hamlarem, rozmowa zamyka się na zawsze, a z nią `Hamlar_gotoReddock` i meldunek u
Javiera, że Ardea jest wolna. To dodatek portu, nie zasada gry.

### Uruchomienie

- konsola: `fix dialogs` (odblokowuje), `fix dialogs check` (tylko lista), `fix dialogs undo` (cofa odblokowania),
  `fix dialogs restore` (wczytuje kopię sprzed naprawy); przycisk „Naprawa rozmów” w „Testy i logi” (jak `fix dialogs`);
- `test dialogs` przy każdym utraconym łańcuchu pisze, czy naprawa może go odblokować (Fix 1594).

### Co odblokowuje

Z utraconych łańcuchów testera rozmów tylko te, których pierwsza rozmowa (korzeń):

- ma warunek Open (5), Activator (6), Ready (19) albo Running (7) swojego zadania,
- a to zadanie teraz trwa, jest ukończone albo wygrane (poszło dalej, nie przepadło),
- jej osoba żyje, nie zna zdarzenia, którego rozmowa nie może znać (wybór), i ta sama osoba nie powiedziała już innej
  odpowiedzi na to samo pytanie (to samo zadanie, warunek i rodzic – dwie drogi albo dwie nagrody),
- a przejście fabuły ze wszystkimi odblokowaniami do niej dochodzi.

Przebacza (Fix 1598) osobom, których rozmów fabuła potrzebuje (rozmowy odblokowanych łańcuchów, odblokowane wcześniej,
otwarte teraz rozmowy zadań), a które odmawiają każdej rozmowy, bo pamiętają przewinienie bohatera (`LastPlayerCrime`:
`AssessTalk` → `HasCrimeRefuse`): atak albo szkodę w zwierzętach – nie kradzież ani zabójstwo. Tak było z Hamlarem,
powalonym przypadkowym ciosem w walce o Ardeę.

Nie odblokowuje: innych zakończeń i porażek zadania (Delivery, Success, Failed, Cancelled, Lost, Won), rozmów zadań
nieudanych, anulowanych i przedawnionych, rozmów zmarłych, rozmów pojedynczych (nic od nich nie zależy). Lista z
przyczyną w „ZOSTAWIONE”.

### Jak działa

Odblokowanie to nazwa `G3A_Unlocked_<rozmowa>` w wiedzy bohatera, zapisywana w zapisie gry jak inne zdarzenia. Warunek
takiej rozmowy liczy się jak General; rodzic, zdarzenia (`knows` / `knowsNot`), przedmioty, miejsce i „już powiedziana”
obowiązują dalej. Przed pierwszą zmianą gra zapisuje kopię `saves/dialogfix_backup.sav`. Odblokowanie zostaje w grze
po zapisaniu.

### Wynik (`Gothic3Android/dialogfix.txt`)

Nagłówek (ile grup utraconych, ile do odblokowania, kopia gry), „ODBLOKOWANE” (rozmowa, przyczyna, gdzie jest osoba, co
wraca razem z nią, zadania znów do zdobycia, zakończenia tych zadań – Delivery, PartDelivery, `SucceedQuest` – z tym,
czy po odblokowaniu są osiągalne (Fix 1596), dlaczego była zamknięta), „ZOSTAWIONE” z przyczyną i liczba utraconych
rozmów po naprawie. W logu linie `DIALOGFIX`.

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
