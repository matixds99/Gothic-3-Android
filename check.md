# Check – testy i sprawdzenia, które nie są jeszcze wyjaśnione

Lista w punktach: rzeczy zrobione w porcie (albo podejrzane), których działania nie potwierdził jeszcze test w grze, log,
porównanie z PC ani odczyt z DLL. Zebrana 21.12.2026 z `DoIT.md` (**[dane]**, **[do sprawdzenia]**), `docs/walka.md`
i otwartych spraw z rozmów. Braki w porcie są w `Future.md`.

Zasady:
- Wyjaśnione: skreślić i dopisać wynik i numer poprawki, np. `- ~~Ucieczka orków z Ardei~~ – zgodne z PC (log 22.12)`.
  Skreślonych nie usuwać.
- Każdy punkt mówi, czego potrzeba: log (i jaka linia), nagranie z PC, raport `skan.py`, lista `probki.py`, DLL.

## Postacie i walka
- Fix 1807 (kompiluje się, w grze nie sprawdzone): strona dokumentów – księga, list, przepis (składniki, wymagana wiedza) i mapa ze
  strzałką obróconą w stronę, w którą patrzy bohater; tekst nie wychodzi poza kartkę. Log: `document …: kind … picture … (Fix 1807)`.
- Fix 1802–1806 (kompiluje się, w grze nie sprawdzone): (1) dziennik, mapa: obraz `g3_hud_view_world_back`, każde miasto jeden raz,
  znaki na swoich miejscach, strzałka bohatera tam, gdzie stoi; log `journal map: … its picture: … g3_hud_backgrounds_15.dds`. (2) Nowa gra, Ardea: w łupie herszta orków
  mapa świata; log `inventory: …` przy wczytaniu (ile GUID-ów nie jest przedmiotem portu) i `searched Ardea_Orkboss … own: It_Map_World`.
  (3) Inne ciała: broń z zestawu i 1–4 rzeczy; `searched …` mówi, co z którego zestawu. (4) Handlarz po ponad 24 h gry: `goods of … refreshed`.

- Fix 1769 (kompiluje się, w grze nie sprawdzone): trafić raz strzałą spokojnego buntownika i poczekać 3 s (Fix 1771): wraca do swojego zajęcia. Log: `react: … ZS_ReactToDamage_End (TaskTime over 3 s, ours; the game 10)`, potem
  `ends ZS_ReactToDamage… (nobody fights the hero), ContinueRoutine`; `fights the hero - ZS_WatchFight` tylko przy prawdziwej walce obok.
- Fix 1770 (kompiluje się, na telefonie nie sprawdzone): „Minimalizowanie gry” = nie, wyjść do ekranu głównego, uruchomić ponownie: w logu `last run: the system: … EXIT_SELF`, nie `SIGNALED (2), status 11`.
- ~~Fix 1768 (test z prawdziwą strzałą przechodzi, w grze nie sprawdzone): trafić strzałą, a potem mieczem spokojnego buntownika w Reddock i orka w obozie – pyta „co robisz?”, nikt nie atakuje;
  drugie trafienie w ciągu 10 s – walka. Log: `react: … struck by the hero for the first time (attitude 2, …): a warning`, bez `AssessAgressor - fights back` po pierwszym trafieniu.~~ – użytkownik i log: ostrzeżenie działa, ale ostrzeżony nie wracał do rutyny – Fix 1769.
- ~~Fix 1767 (kompiluje się z Tempestem portu i z kopią nagłówka z OpenGothic-Android, na telefonie nie sprawdzone): w OpenGothic-Android „Minimalizowanie gry” = tak, potem ekran główny,
  lista aplikacji, gest „wstecz”, zgaszony ekran – powrót do gry w tym samym miejscu, z dźwiękiem. Przy „nie” gra się zamyka. Log: `background: option Minimalizowanie gry = tak … (told to the Tempest
  of OpenGothic-Android …)`, `the window goes away - the game waits`, `the window is back`. Gdy po dłuższym czasie w tle gra zaczyna się od nowa: `last run: the system: … LOW_MEMORY` – zabrał ją Android.~~ – użytkownik i log: działa (`the window goes away - the game waits`, `the window is back`).
- ~~Fix 1766 (kompiluje się, w grze nie sprawdzone): trafić strzałą, bełtem i mieczem spokojnego buntownika w Reddock: pyta „co robisz?”, nikt nie atakuje; drugie trafienie w 10 s – walka. Trafić kogoś, kto bije
  dzika: walczy dalej z dzikiem. Log: `react: … struck by the hero for the first time (attitude …, AIMode …): a warning`, potem `struck again after its warning`. Porównanie z PC: czy neutralny buntownik
  (reputacja poniżej 75) naprawdę atakuje po pierwszym ciosie, jak mówi `AssessAgressor`.~~ – log użytkownika: ostrzeżenie nigdy się nie włączało (trafiony miał już bohatera za cel), poprawione w Fix 1768.
- Fix 1765 (kompiluje się, w grze nie sprawdzone): dać się trafić łucznikowi kilka razy – pasek życia spada i zostaje niżej. Log: kolejne `ranged: arrow of … struck the hero: hit, life A -> B` zaczynają się tam, gdzie poprzednie
  skończyło, i `ranged: the hero's life … kept after the projectiles`. Także: śmierć od strzały, strzała w tarczę (wytrzymałość), trafienie w przemianie, czar maga.
- Fix 1764 (kompiluje się, w grze nie sprawdzone): w Reddock zaatakować Coppera 15–25 m od ogniska i zabić go: ci do 20 m, którzy słyszą albo widzą, ruszają od razu (dalsi niż 20 m nie muszą – tak jest w DLL).
  To samo po powaleniu bohatera i jego wstaniu. Log: `goes for hero at N cm (sent by a script …)` z N ponad 1500, `ZS_Attack: sent at the hero again`, `perception: … from N cm, Fix 1764`. Czy nie
  zbiega się za dużo wrogów naraz i czy nie spadają klatki.
- Fix 1761–1763 (kompiluje się, w grze nie sprawdzone): w jaskini Reddock (ok. 68130, −12040) bić mieczem tuż przy skale: bohater nie wchodzi w nią ani na nią. Zapis testera z pułapki, jeśli jest: po 1,5 s
  wychodzi sam. Zejście po stromej skale, walka w drzwiach i na schodach: czy nic go nie zatrzymuje bez powodu. Log: `fight: the hero's step not onto the rock …`, `fall: no lower for 0.3 s …`, `caught: …`
  (`caught` przy zwykłej grze to błąd do zgłoszenia, z miejscem).
- Wyłączenia gry 1.01.2027 o 22:16 i 22:19: w logu z 22:19+ system podaje dwa razy `SIGNALED (2), status 11` (błąd pamięci), a strażnik awarii `between frames`. Miejsce nieznane. Potrzebny
  `Gothic3Android/Gothic3-log-poprzedni.txt` wysłany zaraz po takim wyłączeniu, przed następnym uruchomieniem więcej niż raz.
- Fix 1846 (kompiluje się, w grze nie sprawdzone; obejrzane na podglądzie nieba): `weather burza` w dzień – ciemne chmury i dal, biały błysk bliskiego pioruna, a potem
  widać samego pioruna; czy błysk nie jest za mocny nocą.
- Fix 1844–1845 (kompiluje się, w grze nie sprawdzone): burza z piorunami, konsola `weather burza` (2 godziny gry; opcja Deszcz włączona). (1) pioruny stoją za
  górami i domami, nie przed nimi, a ich dół nie wisi w powietrzu; (2) błysk rozjaśnia świat na ułamek sekundy, nie razi, po otwarciu menu nie zostaje;
  (3) grzmot po błysku, później przy dalekim; głośność przy deszczu i muzyce; (4) czy brzmi jak grzmot na głośniku telefonu. Log: `thunderstorm (ours, Fix
  1844): begins…`, `thunderstorm: a bolt … km away …`, `thunder (Fix 1845): …` – tu widać, czy gra ma własny dźwięk.
- Fix 1843 (kompiluje się, w grze nie sprawdzone): pył schodzący z grzbietu wydmy ma kolor piasku, nie żółty.
- Fix 1839–1842 (film i log 2.01: punkt 1 działa – 369 stref, pustynia włączona, daleko bez żółtej plamy, muzyka z miejsca; punkt 2 – równe 45 kl./s przy limicie
  45; falowanie powietrza włączone, na filmie (18:20, niskie słońce) niewidoczne; burza piaskowa na filmie 358364 działa i wygląda dobrze; piasku przy murach z bliska jeszcze nie oceniono): pustynia dalej.
  (1) żółta plama: odejść 200–300 m od Al Shedim w wydmy – daleki piasek z cieniem, muzyka Varantu, bez żółtej mgły; granica Varantu i Myrtany bez
  nagłego skoku kolorów; miasta mają nadal swoją pogodę. Log: `weather zones of the whole world (… Fix 1839): N`, `weather: land environment Varant`,
  `desert (ours…)` bez `off` na otwartej pustyni. Pierwszy start czyta strefy raz (`cache-strefy.txt`); (2) płynność: efekty pustyni działają teraz w
  całym Varancie, a nie tylko przy miastach; (3) piasek przy murach ruin: nie wystaje w środku budynków ani na schodach, nie miga, nie wyskakuje z bliska.
  Log: `sand drifts (ours, Fix 1840): N of M tiles …, a tile read in … ms`; (4) w południe horyzont lekko faluje, bohater i HUD nie. Log: `post effects … heat
  over the desert (ours, Fix 1841)`; (5) konsola `weather sandstorm` na pustyni: kolor pyłu, widoczność 25–45 m, płynność; pod dachem i w jaskini nie wieje.
- Fix 1836–1838 (test 2.01: przy Al Shedim działa, telefon użytkownika bez spadku; na otwartej pustyni było wyłączone → Fix 1839; reszta punktów do obejrzenia): pustynia, opcja „Ziemia i skały: ulepszone”.
  (1) dalekie wydmy mają cień i gubią się w kolorze nieba, bez żółtej plamy; czy nie widać szwu między ziemią a daleką krainą ani wyskakujących drzew;
  (2) zmarszczki pod nogami nie migoczą w biegu, nie są za mocne przy niskim słońcu, iskry są delikatne; ślady bohatera i zwierząt są **na pustyni w
  ogóle** (przedtem tylko na plaży) i wyglądają na wgłębione; na skale i kamiennych płytach ich nie ma; (3) smugi piasku płyną po ziemi w porywach, pył
  schodzi z grzbietów wydm, nic nie leci przez mury i pod dachem; (4) płynność w Varancie przed i po (opcja włączona/wyłączona). Log: `desert (ours,
  Fix 1836-1838): …`, `sand wind (ours, Fix 1838): wind …, N crests found …, triangles of sand …`, `ground g3_desert_…: …, sand 1.0/0.5 (Fix 1837)`.
- ~~Fix 1834–1835~~ (potwierdzone 2.01: „Saturas i schody naprawione”): (1) schody ruin na pustyni przy Saturasie: bohater wchodzi po nich biegiem i krokiem bez
  skakania, nie zapada się, nie wpada pod spód; niskie skrzynie i ławy do 65 cm są teraz wchodzone jak w grze (przedtem do 55 cm) – czy nigdzie
  nie przeszkadza; stoły (ok. 80 cm) nadal zatrzymują. Log: `walk: at … a surface more than 65 cm over his feet before him … (Fix 1834)` tylko przy
  rzeczach, pod które nie da się wejść; (2) Saturas stoi przed kamienną tablicą, nie w niej. Log: `routine: Saturas stands in … task …, point …: set / steps N cm out of it (Fix 1835)`
  – z tej linii będzie też wiadomo, który stan go tam zostawiał.
- Fix 1828–1833 (kompiluje się, w grze nie sprawdzone): (1) Reddock z wyciągniętą bronią: ostrzeżenie, drugie ostrzeżenie, atak; po ucieczce i
  powrocie ze schowaną bronią nikt nie atakuje. Log: `fight: … AttackReason 6 stays (Fix 1828)`, `stays at the hero on another level (Fix 1829)`,
  `it lets go and only watches him when he comes back (ours, Fix 1830)`; nigdzie `AttackReason 12` u ludzi, którym bohater nic nie zrobił; (2) krawędź zaspy w
  Nordmarze gładka – ~~potwierdzone 2.01 („Luka naprawiona”)~~; (3) drzewa: wysokość jak na PC (zrzut tego samego miejsca), pnie zatrzymują; log `tree …: size N cm (2006: …; the port had …)`, `trunk N cm
  wide` – czy pasuje do rysowanego pnia i czy postacie nie klinują się na drzewach.
- Fix 1825–1827: (1) ~~szpara w śniegu przykryta zaspą~~ – działa (zrzut 2.01), krawędź z ząbkami: Fix 1831; (2) ~~pnie zatrzymują~~ – nie, złe jednostki:
  Fix 1832; (3) ~~gałęzie rozchylają się i trzymają~~ – działa (2.01), log
  `branches: the hero goes through …`, `walk: the branches of … in the way`; do sprawdzenia: czy krzaki nie przeszkadzają w zwykłym chodzeniu i w walce.
- Fix 1821–1824 (kompiluje się; 1821 sprawdzone na plikach z próbek SNIEG, w grze nie sprawdzone): (1) wszystkie tekstury ostrzejsze i nie
  „pływają” przy oddalaniu – twarze, pancerze, trawa, domy; czy gdzieś nie migoczą za mocno; (2) ~~Kap Dun bez różowych wstęg~~ – potwierdzone 2.01; (3) ~~miejsce
  szarej „piły” w śniegu zakryte, log `snow: a gap of the ground N cm wide at x,y,z` (współrzędne potrzebne, żeby ustalić, czy dziura jest
  też w plikach gry)~~ – szpara została, przyczyna inna: Fix 1825; (4) ~~miecz przez gałęzie: ruch, sypiący się śnieg, dźwięk, log `branches: the weapon of …`~~ – działa (log 2.01: świerk, 30 cm, `eff_col_arrow_snow_01`).
- Fix 1817–1819 (kompiluje się; shader obejrzany w podglądzie, ale tekstury skał i mapa plam były zastępcze, w grze nie sprawdzone):
  (1) trawa i ziemia mają z daleka duże, łagodne plamy i nie widać kafli; (2) skały i góry Myrtany – wyraźniejsze i zwykle ciemniejsze niż
  dotąd (druga skała z gry), czy nie za ciemne; (3) ostrość pod nogami; (4) mury i domy z mapą brudu – czy nic nie wygląda źle; (5) przełącznik
  „Ziemia i skały” i jego koszt w teście wydajności. Log: `ground … second picture drawn`, `second relief drawn`, `grain x…`,
  `its colour not understood …` (te materiały do odczytania), `second pictures of the colour drawn: N`.
- ~~Grubość śniegu, brzeg z trawą, brak białych plam, ślady, 45 klatek~~ – działa (nagranie 358331, „według mnie okej”); zostają podłogi domów,
  namiotów i mostów oraz ogniska. Fix 1814–1816 (kompiluje się; kształt i shader obejrzane w podglądzie na siatkach z próbek SNIEG, w grze nie sprawdzone): (1) w
  Nordmarze śnieg sięga postaciom po kostki, przy trawie i skałach kończy się nierównym brzegiem; (2) za bohaterem, ludźmi i zwierzętami
  zostają dziury po stopach; (3) w domach, namiotach i na mostach śnieg nie przebija przez podłogę, nie leży pod dachem; (4) przy
  ogniskach stopiony, zioła i przedmioty na ziemi widać; (5) na skałach i zboczach nie ma białych plam; (6) płynność przed i po, czy nie
  przycina w biegu. Log: `snow (ours, Fix 1815): the look …`, `… tiles of thick snow …`, `snow (ours, Fix 1816): pressed down …`.
- ~~(1) przejście śniegu w trawę~~ – działa (zrzuty 358323, 358325, 358326); (4) białe plamy na skałach – Fix 1814. Reszta:
  Fix 1808–1813 (kompiluje się; shader obejrzany w podglądzie na siatkach i obrazach z próbek SNIEG, w grze nie sprawdzone): (1) granica Myrtany i Nordmaru – śnieg przechodzi w trawę postrzępionym brzegiem, bez ostrych trójkątów; (2) śnieg z bliska: zmarszczki, błękitny cień, iskry w słońcu, nie jednolita biel, w nocy nie świeci; (3) inne przejścia: piasek–skała, ścieżka–trawa, góry; (4) połysk pancerzy, murów i skał nie za mocny (nowy wzór, Fix 1810); (5) w Nordmarze konsola `weather snowy` i `weather snowstorm` – śnieg widać też daleko, nie pada pod dachem; bez polecenia czasem prószy; (6) liczba klatek na śniegu przed i po. Log: `terrain material … second …` (druga nazwa inna niż pierwsza), `ground …: … (Fix 1809)`, `weather: precipitation starts: …`.
- Fix 1798–1801 (kompiluje się, w grze nie sprawdzone; `IsUpset`, `SetAttackReason` i `CancelAttack` sprawdzone na `Script_Game.dll` w interpreterze, zapis i odczyt linii w teście): (1) ukraść coś przy kimś albo uderzyć go, uciec daleko – odpuszcza i wraca do siebie (`CancelAttack (0x1001a4d0 …)`); wrócić od razu – atakuje znowu (`IsUpset (0x100115d0) …`), wrócić po godzinie gry – spokój; to samo z zapisem i wczytaniem po ucieczce; (2) czy bandyci, potwory i orkowie nadal atakują jak dotąd; (3) zapisać z mgłą, deszczem ognia albo bańką czasu i strzałą w ścianie – po wczytaniu trwają (`load: … clouds of spells as when saved`), a wczytanie zapisu sprzed czaru je usuwa; (4) zapisać z przywołanym stworem w walce – po wczytaniu dalej walczy z tym samym, do drużyny nie dołącza obce zwierzę; (5) zapisać w bitwie – walczący mają tych samych przeciwników (`… as when saved (CurrentTarget, Fix 1801)`).
- Fix 1793–1797 (kompiluje się, w grze nie sprawdzone), na nowym zapisie: (1) kupić coś u handlarza, zapisać, dokupić, wczytać – towar jak w chwili zapisu; nowa gra – towar od nowa; (2) zapisać w trakcie walki na arenie i gdy przeciwnik czeka – po wczytaniu to samo, bez leczenia; (3) zapisać, gdy ktoś goni bohatera, ktoś ucieka, strażnik ostrzega – po wczytaniu robią to dalej, bez powtórzonego okrzyku; (4) zapisać, gdy ktoś płonie, jest zamrożony albo śpi od czaru, i gdy płonie bohater; (5) ciało zabitego od tyłu leży tak samo. Log: `save: the goods of …`, `load: the goods of …`, `load: … people go on with what they did: …`, `load: … again: …`, `arena: … as saved`.
- Fix 1788–1792 (kompiluje się, w grze nie sprawdzone), na nowym zapisie (stare nie mają tych linii): (1) zapisać z bronią schowaną, wyjąć, wczytać – schowana; i odwrotnie; to samo z pochodnią i runą; (2) wczytać w trakcie ciosu, czaru albo przy otwartej skrzyni – bohater stoi spokojnie; (3) naostrzyć broń, zapisać, wczytać – dalej naostrzona; (4) postacie po wczytaniu zaczynają zajęcia od nowa, polegli leżą, nikt nie stoi w pozie sprzed wczytania. Log: `save: the weapon …`, `hero: fresh …`, `poses: …`, `load: the weapon …`.
- ~~Fix 1787~~ (potwierdzone: „Poprawki działają, strefy naprawione”): (1) log po starcie: `arenas: …` – każda arena ma mieć `its own zone, N points, M m2`; (2) wejść do cudzego domu w dowolnym mieście: domownicy patrzą na bohatera, w strzeżonym bez reputacji wypraszają (`ZS_ReactToZone`), po wyjściu wracają do zajęć; (3) `town zones: …` w każdym odwiedzonym mieście, `owners named` z nazwą miasta, nie osoby. Sprawdzić też kradzież w domu – reaguje tylko ten, kto widzi.
- ~~Fix 1786~~ (potwierdzone: „Poprawki działają, strefy naprawione”): Kap Dun z reputacją poniżej 75 – wejść mimo ostrzeżeń: orkowie patrzą i każą wyjść, atak dopiero po 8 s; wyjść i odejść 5 m – odpuszczają. Log: `guard Tangach: … an intruder in kap_dun`, `intruder: kap_dun: …`, `attacks the intruder`, `lets the intruder go` / `the intruder out of the zone`. Stary zapis z trwającym najazdem: `guard raid: kap_dun: … ends`.
- Fix 1785 (kompiluje się, w grze nie sprawdzone): arena w Kap Dun i Reddock – wyjść w trakcie walki: napis i porażka zadania. Log: `arena: SendToArena …` ma mówić `its own zone: N points, M m2`; jeśli `no zone of its own` – poprosić o `python probki.py SYSDYN "(?i)sysdyn_.*\.lrentdat$"`.
- Fix 1784 (test przechodzi, w grze nie sprawdzone): Urkrass, Fadi, Grobock i Darmok po 20:00 i w nocy zostają w okolicy Kap Dun. Log: linie `day: …` bez punktów na drugim końcu świata, `places of kap_dun: 61 of …`.
- Fix 1780–1781 (testy przechodzą, w grze nie sprawdzone): z reputacją poniżej 75 obejść Tangacha łukiem – odzywa się (`guard Tangach: the hero goes round him`), a w domu Uruka ktoś każe wyjść (`zone: the hero is in kap_dun/Nav_Zone …
  security 2`, `ZS_ReactToZone`). Po zmianie stref (wszystkie, nie 426) obejrzeć też: chodzenie NPC przez drzwi w Varancie, Nordmarze, Okarze i Reddock (`day: … stuck`), reakcje w Reddock, Bakaresh, Ishtar i Silden,
  czy prowadzący (Gorn, Diego) i uciekający orkowie idą jak dotąd. Log: `navareas …` (powinno być ponad 2300 stref), `owned rooms of …`, `navigation of …`.
- Fix 1783 (kompiluje się, w grze nie sprawdzone): Urkrass w dzień i po 20:00 – czy chodzi do swoich miejsc. Nowa gra w Ardei: Diego, Milten, Gorn i Lester są przy bohaterze przed najazdem i po nim, a potem siedzą przy ognisku. Obozy bandytów
  i orków: nikt nie stoi w ścianie ani nie ucieka z obozu. Zwolniony towarzysz wraca do siebie. Pierwsze uruchomienie czyta miejsca z plików świata w tle (potem `cache-miejsca.txt`). Log: `places of the people of no town's file: N people and orcs, M with two places or more …`.
- Fix 1782 (kompiluje się): podejść do Urkrassa w magazynie w dzień i po 20:00. Log: `day: Urkrass stands at …` – trzy miejsca z użyciem i stanem. Od tego zależy, czy brakuje mu rutyny, czy miejsce jest zajęte.
- Fix 1775 (test przechodzi, w grze nie sprawdzone; w logu z 2.01 `fame 0 of 75` zgodne z zapisem): wczytać zapis z reputacją w Kap Dun i podejść do Tangacha przed domem Uruka. Od 75 wpuszcza (`guard Tangach: lets the hero in, fame in kap_dun N`), poniżej mówi, ile
  naprawdę brakuje, i pokazuje „Kap Dun”. Osobno: przy reputacji poniżej 75 obejść go i wejść do środka – ludzie w domu (strefa `SecurityLevel` 2) powinni zareagować `ZS_ReactToZone`.
- Fix 1776 (kompiluje się, w grze nie sprawdzone): porozmawiać z Urkrassem w dzień i po 20:00, zostać chwilę w pobliżu. Log: `talk: Urkrass after the talk (ContinueRoutine …)` z punktami work/rest/sleep. Jeśli żaden nie
  leży w wejściu do magazynu, przyczyna jest gdzie indziej (próbki `kap_dun`). Porównanie z PC: gdzie stoi przed rozmową i po niej, o której godzinie.
- Fix 1778: próg domu ze schodkami w Kap Dun (nagranie 2.01): czy bohater już nie miga. Log: `walk: on stairs at … his feet are … cm under the ramp`.
- ~~Fix 1777: rozmowa z Jensem (myśliwy przy wejściu do Kap Dun). Log: `say Jens/… recording none (…)` – czy nagrania są puste, w innym formacie, czy nie ma ich po polsku.~~ Wynik: kwestie bez `INFO_` w identyfikatorze (Fix 1779).
- Fix 1779 (test przechodzi, w grze nie sprawdzone): rozmowa z Jensem od początku do końca: każda kwestia ma głos. Log: `say Jens/… SKALVERAM351 … recording info_…`.
- Fix 1774 (kompiluje się, w grze nie sprawdzone): podejść z Harekiem do Gamala w Kap Dun: Gamal sam zaczyna rozmowę i go odbiera, okno Hareka się nie otwiera. Log: `Harek of the hero's party listens
  to the talk with Gamal`, potem `talk with Gamal`.
- Fix 1773 (kompiluje się, w grze nie sprawdzone): najazd na Ardeę i walka obok Gorna. Cios w Hamlara z bliska: najpierw ostrzeżenie, drugi w ciągu 10 s – walka; po niej `… against the hero over: …`.
  Strzała w towarzysza dwa razy: walczy, a potem znów idzie za bohaterem. Czy najazd nie zamienia się w bójkę z mieszkańcami po jednym przypadkowym ciosie.
- Fix 1772 (kompiluje się, w grze nie sprawdzone): biegać wokół siedzących przy ognisku w Ardei i wpadać na stojących: nikt się nie przesuwa. Log: `bodies: the hero against … not pushed`; nie
  powinno być `… stands beside the hero and was moved …`. Czy ktoś nie blokuje bohatera w ciasnym przejściu (drzwi, schody).
- ~~Fix 1757: biegać wokół siedzących przy ognisku w Ardei i wpaść na stojących: nikt się nie przesuwa.~~ – nie działało (użytkownik, 1.01.2027): drugie rozsuwanie ciał w silniku walki, Fix 1772.
- Fix 1758–1760 (kompiluje się, w grze nie sprawdzone): NPC z bliska przy „Szczegóły postaci” wysokie, średnie i niskie (zrzut z każdego), najlepiej w słońcu i wieczorem. Czy skóra nie świeci za
  mocno na krawędziach, a drewno, kamień i zbroje nie błyszczą jak plastik. Log: `people detail: …`, `people material …: gloss …; the rim of the skin …`, `specular (Fix 1159): 100 materials, N with gloss`
  (było 10). Spadek klatek w obozie: linie `profile:`.
- ~~Fix 1751 (kompiluje się, w grze nie sprawdzone): blokada celu w walce (Ustawienia → Rozgrywka). Walka z 2–3 wrogami: cel nie zmienia się sam, kamera wraca za bohatera,
  obrót kamery palcem na innego przełącza, daleko w bok – puszcza; sprint nie ciągnie kamery. Log: `focus lock on …`, `focus lock off … - powód`. Wyłączona: jak przed 1751.~~ – działa według użytkownika (1.01.2027).
- ~~Fix 1748–1750: walczyć z orkami obok Gorna, także mierząc w niego. Log: `PC_Hero -> Gorn: the blade passes, no blow - …`,
  brak `target of the hero -> Gorn`; po strzale w niego `AssessAgressor …: it goes on against its foe`. Czy orka stojącego obok da się normalnie trafić. Spokojny Gorn bez wrogów
  w pobliżu: pierwszy cios `ZS_ReactToDamage`, drugi – walka.~~ – ciosy przechodzą przez Gorna i nie atakuje (użytkownik, 1.01.2027). Zostaje: łuk i czary, `ranged/magic: focus …` nie na walczącym przyjacielu.
- Fix 1743–1747: ~~parada bohatera i orka~~ – działa według użytkownika (1.01.2027). Jęk: w logu przy każdym z 5 dobić (`StartSaySVM dead`, 1 plik). Parowanie tarczą działa (użytkownik, 1.01.2027). Zostaje pochodnia.
  - dobity ork jęczy: `<ork> StartSaySVM dead`; przy `sounds svm_…_dead: 0 files` trzeba listy plików głosu;
  - parada bohatera: `raises the parade from P0: it holds at once`, potem `holds the blow of …`; gdy cios przejdzie, `does not stop the HackAttack … only with a shield`;
  - `HackAttack` orka ma zamach (`hackattack: Raise … Hit …` przy starcie, także w zestawie orka);
  - ork paruje co któryś cios: `Orc_… raises the parade` i `Orc_… holds the blow of PC_Hero`. Jeśli dalej rzadziej niż na PC – log loggera z PC;
  - ~~tarcza: `hero shield motions (Fix 1747)`, ile plików i które nieużyte; parada z tarczą~~ – działa, 170 z 246 plików nieużytych (`Future.md`); z pochodnią i mieczem to samo do sprawdzenia.
- ~~Fix 1740–1742, jedna broń~~ – działa według użytkownika (1.01.2027). Zostają dwuręczna, dwie bronie i ludzie: dobić leżącego orka i człowieka jedną bronią, dwuręczną i dwiema, z bliska i z 3 m. Jeden ruch, miecz w środek ciała, przeciwnik ginie w chwili
  pchnięcia i nie wstaje. Log: `FinishingAttack: N cm from the one lying, the thrust comes down at 200 cm: steps N cm back/forward`, `killed lying (…)`. Przy starcie pliki ciosów: `(Fix 1740)`.
  Obejrzeć też `PierceAttack`, `SimpleWhirl` i `WhirlAttack` (jedna broń, dwuręczna, orkowie): mają teraz `Raise`/`Recover` tylko ze swojej nazwy.
- Fix 1713 (kompiluje się, w grze nie sprawdzone): ognik w domu, na podwórku i w Reddock niczego nie bierze; poza osadą, siarkę w kopalni i rośliny na
  dworze bierze dalej. Log: `wisp: leaves <rzecz>, someone's: in the room … / where <kto> sleeps (… cm)`. Czy nie zostawia za dużo (podwórka miast).
- ~~Fix 1714: skrobanie pióra przy ukończonym zadaniu~~ – odrzucone przez użytkownika, usunięte w Fix 1715.
- ~~Fix 1722: Jared w deskach podestu~~ – naprawione według użytkownika (1.01.2027). W logu wyciągnięty z podłogi też `Orc_Scout_01` (81 cm) – nieobejrzane.
- ~~Fix 1723: kamera na schodach~~ – gorzej: bohater skacze na ekranie i zostaje 60 cm niżej. Zastąpione przez Fix 1725.
- ~~Fix 1724: numer wersji w logu~~ – jest (`port: up to Fix 1724`).
- ~~Fix 1725: kamera na schodach~~ – nadal skakała (log 1.01, do 44 cm w klatce): zacięcia gry, szpary między stopniami, przybliżanie kamery. Zastąpione przez Fix 1726–1729.
- ~~Fix 1726–1730: schody i ostrze przy ścianie~~ – nie zadziałały (log i nagranie 1.01): wygładzona wysokość ciała była nadpisywana przed rysowaniem (Fix 1731), nowe dźwięki zacinały
  obraz na ok. 30 ms (Fix 1733), a obrócone ostrze wchodziło w trofeum i w głowę (Fix 1735).
- ~~Fix 1731–1734: kamera na schodach~~ – potwierdzone przez użytkownika („Kamera po schodach już naprawiona!”).
- ~~Fix 1736~~ (potwierdzone: „Naprawione!”): zejść z pomostu w Geldern poza krawędź – bohater ma spaść. Wczytany zapis, w którym stał w powietrzu, zaczyna się upadkiem.
- Fix 1737 (kompiluje się, w grze nie sprawdzone): chodzić wzdłuż ścian, przez drzwi i wąskie przejścia, stać przy ścianie i w kącie. Log: `walk: his middle N cm too near to a wall`.
  Sprawdzić, czy nigdzie nie blokuje przejścia i nie drży między dwiema ścianami.
- Fix 1727: po awarii log nadal kończy się liniami sprzed niej i `CRASH: …` (zapis z osobnego wątku).
- ~~Fix 1738~~ (potwierdzone: „Naprawione!”, log: ostrze w ścianie w 0 klatkach): to samo miejsce co niżej, dociśnięty do ściany; `blade room: no free place mostly; the walls round his middle …` mówi, gdzie miejsca nadal brak.
- Fix 1735 (kompiluje się, w grze nie sprawdzone): to samo miejsce przy trofeum w Geldern, obrót przy ścianie, cios w ścianę (iskry i dźwięk), broń dwuręczna i dwie bronie. Log
  `blade room: … drawn beside something for N frames: in it in 0, through himself in 0, no free place in 0`. Nadgarstek może być mocno wygięty (`turned by at most`).
- Fix 1718 (kompiluje się, w grze nie sprawdzone): podejść do szamana orków w Geldern przy księdze albo stole alchemicznym i zagadać – bez awarii. Log:
  nie powinno być `motion: … is not of its … motions`; jeśli jest, wskazuje następne takie miejsce.
- Fix 1719–1720 (kompiluje się, w grze nie sprawdzone): ork przy szopie w Geldern nie wchodzi na daszek, a stojący tam z zapisu schodzi. Log: `npc: … stands on a
  thing with no way off it … over its edge, … cm down`, potem `ground: … fell …`. Przy okazji: schody, mosty i pomosty u NPC, drużyna za bohaterem, odwrót
  orków z Ardei (ta sama reguła podłogi).
- ~~Fix 1715: dżingiel przy ukończonym zadaniu~~ – zastąpiony na życzenie użytkownika w Fix 1716.
- ~~Fix 1716: dźwięk awansu na 50% przy ukończonym zadaniu~~ – zagrał (log z 1.01.2027: `volume 0.65 x 0.50`), dla użytkownika za głośny: Fix 1721.
- Fix 1721 (kompiluje się, w grze nie sprawdzone): to samo na 25%. Log: `quest sound: playing eff_event_levelup_01: … x 0.25`; przy awansie z zadania
  `quest sound: not played: the level up sounds now`.
- Fix 1717 (kompiluje się, w grze nie sprawdzone): ukąszenie krwiopijcy bez dźwięku i zielonego efektu na bohaterze, trucizna dalej odbiera życie. Log:
  `the hero poisoned by … no effect started, Fix 1717`; w logu brak `fx: eff_inv_poison_01 … (poisoned hero)`.
- Fix 1711–1712 (kompiluje się, w grze nie sprawdzone): łuk i kusza bez krzyżyka; z dobytą bronią nad przyciskiem strzału przycisk z obrazkiem
  i liczbą strzał, stuknięcie daje następny rodzaj, także w trakcie naciągania (strzała na cięciwie zmienia się od razu); po schowaniu broni
  znika; wybór wraca po wczytaniu. Log: `ranged: the button of the kinds of ammunition: … -> …; in the bag: …`.
- Fix 1693 (kompiluje się, w grze nie sprawdzone): żyła siarki / rudy z kilofem – ok. 10 s kopania i dopiero wtedy bryły; przycisk akcji
  przerywa bez rudy. Także piła przy kłodzie, ruszt, bęben orków, tablica. Log: `PS_Interact_PickOre (0x10072830)` z numerami ruchów
  `begin / loop`, potem `dug 10 s`. Czy kilof leży w dłoni dobrze, czy słychać uderzenia (`frame effect … pickore`).
- Fix 1684 (kradzież, log 1.01): kompiluje się, w grze nie sprawdzone. Podnieść bryłę siarki w kopalni pod Geldern przy niewolnikach –
  nikt nie atakuje; w logu `theft: SendPerceptionTakeItem it_sulfurnugget … nobody minds` i `no indoor room with an owner here`, bez
  `theft indoors`. W domu w Geldern przy świadku kradzież nadal działa (`room … SecurityLevel 1; did: […]`). Konsola `theft` w obu
  miejscach: lista „wolno” / „cudze” – porównać z PC.
- Fix 1685 (ognik): bierze bryły siarki i inne duże rzeczy (`wisp took it_sulfurnugget`); przelatuje nad płotem i stołem; co zostawił,
  a bohater podniósł sam – linia `wisp: the hero took … the wisp left it: <powód>`. Skrzynie i żyły rudy: ognik ich nie otwiera (w modzie też nie).

- Fix 1625–1627 (potknięcia w paradzie, dobijanie 10/11 i `FinishingMove`, przeszukiwanie z ruchem `Take`, 30.12):
  kompiluje się, w grze nie sprawdzone. Do sprawdzenia (odesłać `Gothic3-log.txt`):
  - parowanie ciosów przeciwnika: na początku walki `parade +++(+)` w linii ruchów (czwarty plus – `ParadeStumbleR`);
    po sparowanym ciosie `ParadeStumble -> ParadeStumbleR (22)` albo `L (23)`, przy mocnym `HeavyParadeStumble -> StumbleR
    (27)` / `L (28)` – obie strony powinny się pojawiać, zależnie od ruchu parującego;
  - strażnik bramy (zaatakowany przy bramie): `GateGuard (10), the zone … attitude N` – przy 1 tylko powala, przy innej
    dobija; poza strefą miasta `GateGuard (10), the hero in no zone … spares him`; porównać z PC;
  - NPC dobija człowieka albo orka: `ZS_Attack_FinishingAttack … says FinishingMove (Fix 1626)` i słychać odzywkę; przy
    zwierzęciu `no line: not a humanoid`; bohater dobity: `says FinishingMove (ZS_Attack_FinishingAttack, Fix 1626)`;
  - przeszukiwanie ciała: `ransack: X bends down to … (gEAction 66 Take, phase 4 Begin, N ms …)` – schyla się, nie klęczy;
    wstaje ruchem, nie skokiem; orkowie `kneels at … no Take file of its kind`.

- Fix 1613–1616 (przeszukiwanie ciał, stanie NPC, groźba stworzeń, percepcja, 30.12): kompiluje się, w grze nie
  sprawdzone. Do sprawdzenia (odesłać `Gothic3-log.txt`):
  - daj się powalić (nie zabić) komuś w mieście albo bandytom: `ransack: X ZS_Attack_End, the hero down: WantToRansack the
    hero 1 … - ZS_RansackBody`, X podchodzi, klęka, `takes N of the hero's M gold`, `RansackGold_0…`, na ekranie
    „N złota oddano”, złota o połowę mniej. Gdy bohater wstanie wcześniej: `OnRansackBody: the hero is up … ContinueRoutine`.
    Mag albo paladyn: `WantToRansack … 0 - gEClass 1 Mage / 2 Paladin`; przyjaciel (Gorn, Diego…): `his Friend, gENPCType 3`;
  - NPC powalający NPC (bez dobijania): `WantToRansack <ciało> 1`, potem `took N gold of M from …`; zabity: `… is dead
    (AIMode not 8) … ContinueRoutine` bez podchodzenia. Hamlar po najeździe na Ardeę nie powinien już chodzić po ciałach orków;
  - stanie: w logu po wczytaniu `standing still (Fix 1614, 0x100d9940): N Ambient_Loop, M Ambient_Ambient` i pierwsze
    `npc stands still (0x100d9940): …`; na ekranie stojący ludzie i orkowie lekko się ruszają (oddech, przestępowanie),
    a co kilka ruchów drapią się / przeciągają. Mówiący nadal gestykulują;
  - stworzenie wobec NPC: `ZS_Threaten towards <NPC> (AssessActivePerception slot 4 Angry …; Fix 1615)`, gest ostrzeżenia,
    potem `ZS_Threaten_Loop: attacks <NPC>` i walka (albo `… cm away, over DAT_10107588` – odejście);
  - bandyci bez celu: `… towards the hero: hostile to him - the port's fight (Fix 1608/1616)` raz na postać; ich ataki na
    zwierzęta i ludzi obok (`AssessTarget, AttackReason 12`); percepcja do 40 m od bohatera (Fix 1616) – czy klatka nie
    zwalnia w miastach (`zones:` w logu – czas rundy).
  Ryzyko: rabunek bohatera po każdym powaleniu (tak jak w grze), więcej walk NPC daleko od bohatera.
- Fix 1607–1612 (SI NPC wobec NPC, 30.12): kompiluje się, w grze nie sprawdzone. Do sprawdzenia w logu po zwykłej grze
  (las, farmy, okolice miast; odesłać `Gothic3-log.txt`):
  - `perception: X ZS_Attack towards Y (AssessTarget, AttackReason 12, AssessActivePerception of X)` – człowiek lub ork
    atakuje potwora obok (12 Enemy), drapieżnik zdobycz (14 Prey, np. wilk ścierwojada); `ZS_Flee from Y (AssessActivePerception …)`
    – ucieczka (6 Panic). Czy walka wygląda jak na PC (nikt nie stoi, ofiara się broni, potem `ZS_EatBody`);
  - wrogie stworzenie bez celu: `… towards the hero: a hostile creature - the port's fight (Fix 1608)` tylko raz na stworzenie;
    czy dziki / gobliny nie odciągają się od bohatera dziwnie;
  - `left to the port's fight - a battle the port shares out itself (Fix 1607)` w najeździe na Ardeę i bitwach miast: walka
    jak dotąd, bez nowych przepychanek celów (najazd przejść do końca);
  - `dropped: N cm from the hero, outside the region of interest 4000` zamiast 2500 (Fix 1609);
  - dobijanie: `ZS_Attack_End: its foe X lies … - ZS_Attack_FinishingAttack (0x10018860, Fix 1610)`, potem
    `FinishingAttack kills X lying down`; albo `would finish …, but …` z przyczyną;
  - `leaves its foe … for …, who struck it (OnTouchDamage 0x100b47b0, Fix 1611)` – uderzony przez bohatera porzuca zdobycz;
  - zabicie zwierzęcia: `crime: <zwierzę> killed by the hero: SendPerceptionMurder …` (Fix 1612); kura, świnia albo krowa
    przy chłopie – `Livestock of … in <miasto>` i atak właściciela (`AttackReason 2`), jak na PC.
  Ryzyko: więcej walk przy bohaterze (koszt klatki), mieszkańcy miast rzucający się na potwory, które bohater przyprowadzi.

- Fix 1606 (kradzież, log 27.12): zerwać roślinę w Reddock obok strażników, także pod drzewem lub daszkiem – nikt nie
  atakuje; w logu `a plant under a roof, no AI zone with a SecurityLevel: no theft (Fix 1606 …)` zamiast `theft indoors: …`.
  ~~Przedmiot (nie roślina) zabrany w domu nadal widziany jak dotąd (Fix 1349).~~ Reguła usunięta w Fix 1684.

- Fix 1603–1604 (arena, tester 25.12): walka na arenie (zadanie typu Arena). Sprawdzić:
  - Fix 1603: przeciwnik, który posadzi bohatera mocnym ciosem, zostaje przy nim i walczy po wstaniu (log `keeps PC_Hero as
    its target while it sits`); nie wychodzi z areny;
  - Fix 1604: nikt z widzów nie dołącza (log `arena: … watches it instead (ZS_WatchFight, Fix 1604)` zamiast `goes for
    PC_Hero` u innych niż przeciwnik); po napisie wygranej / przegranej `arena: the fight over - N watchers applaud …` i widzowie
    wracają do swoich zajęć; nikt nie atakuje bohatera po walce. Log 27.12: widzowie OK (`watchers applaud`), ale
    pokonany Copper stał bez upadku → Fix 1605;
  - Fix 1605: pokonany przeciwnik pada i leży ok. 20 s (log `Copper lies beaten - stays down …`), nie chodzi zaraz po walce.

- ~~Fix 1563–1567~~ (usunięte z gry w Fix 1568, test nieaktualny) (walka ze skryptów, przełącznik „Interpreter DLL” włączony): nowa gra, napad orków w Ardei, nie dotykać
  ekranu przez pierwsze 20 s. Na oko: Gorn, Milten, Diego i orkowie ruszają do siebie i walczą od razu, nikt nie stoi
  naprzeciw przeciwnika; orkowie z toporami. Sprawdzić w logu:
  - Fix 1563: `dll: IsFreeLOSKneeHeight X -> Y: free, N cm` (większość `free`, `blocked` tylko za przeszkodą) i
    `dll: CanEvade X (gEDirection d from Y): yes/no - …` (przy `no` podany powód: ściana, brak ziemi, koło innej postaci);
  - Fix 1563–1565: w pierwszych 2–3 s walki linie `ZS_Attack of its scripts: action N started` u Gorna, Miltena i
    orków; nie ma już ok. 10 s przerwy między `state ZS_Attack_Goto` a pierwszym ciosem;
  - Fix 1564 / 1566: `CombatState 1 (attacks: FUN_100014f0 …)` u jednych, `CombatState 0 (waits …)` u innych, ze
    zmianami w trakcie walki (gra przydziela miejsce atakującego, 1 napastnik na cel albo 2–3 na bohatera);
  - Fix 1566: co 10 s `dll fight: X in 10 s its scripts ordered N moves of the fight …` – N > 0 u każdego walczącego
    (0 przy żywym przeciwniku obok = dalej stoi);
  - Fix 1567: `holds … right It_Axe_Orc_01` (albo inna broń orka z `_Orc` w nazwie) zamiast `right Fist`; podać, jeśli
    któryś ork dalej ma `Fist`, razem z linią `npc …: weapon set …` tego orka.

- ~~Fix 1557–1561~~ (usunięte z gry w Fix 1568, test nieaktualny) – log 24.12 (nowa gra, Ardea): jednostki walki trzymane (25 × `driven by its scripts`, 46 ciosów ze
  skryptów, `ZS_Attack_End` raz), ale NPC stały ok. 10 s (→ Fix 1563–1565), orkowie z pięściami – Fix 1558 nie działał
  (→ Fix 1567); `reaction carries … at one speed` jest (Fix 1561), strzał w głowę jest (Fix 1560, bełt w Miltena); linii
  `ragdoll dll` brak (nikt nie zginął) – punkty Fix 1559 i ocena odrzutu czekają na kolejny log. Pierwotny opis testu:
- ~~Fix 1557–1561~~ (usunięte z gry w Fix 1568, test nieaktualny) (walka z DLL, przełącznik „Interpreter DLL” włączony): ta sama walka (orkowie w Ardei, kilku naraz, łuk na
  koniec). Sprawdzić w logu:
  - Fix 1557: `dll fight: X driven by its scripts` pojawia się raz na postać na całą walkę, a nie co kilka klatek; mniej
    linii `no longer driven … not among the 6 nearest`; dużo linii `action N started` (ciosy ze skryptów); po końcu walki
    i nowym wrogu `ZS_Attack anew in its unit: a foe again after ZS_Attack_End`; `ZS_Attack_End in its scripts` raz na
    walkę (wcześniej Hamlar 102 razy);
  - Fix 1558: orkowie wyciągają topór, nie pięści (`holds right …` z nazwą broni, nie `Fist`), Hamlar kilof;
  - Fix 1561: `reaction carries 200 cm over 615 ms …, at one speed 325 cm/s (EnableCombatMovementFromSPU, Fix 1561)`; na
    oko ork odsuwa się równo przez cały ruch, bez szarpnięcia na początku. Jeśli dalej za daleko w porównaniu z PC –
    nagranie z PC (Winlator) potknięcia orka: odległość 200 cm jest z nazwy ruchu, a gra czyta ją jako odległość
    (`sAICombatMoveStart`);
  - Fix 1559: przy zabiciu `ragdoll dll: X AddForceAtPos 15000 (the weapon …: along its blade from the hilt) at the node
    … : 80 kg, the body … cm/s (up …), turning … rad/s, its nodes up to … cm/s, the ground took … kg m/s; joint springs
    20050: its limbs held to the pose of its fall motion`, potem `lies on the ground after … s` i `at rest after … s`.
    Ciało ma paść bez lotu w górę, kończyny w pozie upadku (nie jak deska); podać, czy obroty (`turning`) nie są za
    szybkie na oko;
  - Fix 1560: strzał w głowę z łuku: `ranged: … struck X in the head (the bone …_Head…, N cm from the ray: "_Head", the
    blow x 2, Fix 1560)`; strzał w tułów: nazwa innej kości, bez `in the head`;
  - ~~`G3_Ani_Blendings.txt`: czy jest w danych gry~~ – lista `probki.py` pusta (użytkownik 24.12): gra go nie ma,
    każdy ruch 0,2 s (Fix 1562). Fix 1562: w walce linie `ani blend: … -> …_begin_…: 0.100 s, a _Begin_ of the fight` i
    raz `ge3.ini AnimationBlending.DefaultFadeTime …` (wartość z pliku albo „not in the file”).

- ~~Fix 1554–1556 (walka z DLL)~~ – log 24.12: `fight dll: on` działa, sprężyny 20050 / tłumienie 0,001 u wszystkich
  (domyślne silnika), pliku `G3_Ani_Blendings.txt` brak w archiwach; NPC stoją i nie atakują (→ Fix 1557–1558), orkowie
  odlatują za daleko po ciosie (→ Fix 1561), ragdolle lecą w powietrze (→ Fix 1559). Pierwotny opis testu:
- ~~Fix 1554–1556~~ (usunięte z gry w Fix 1568, test nieaktualny) (walka z DLL, przełącznik „Interpreter DLL” włączony): walka jednym mieczem jednoręcznym z kilkoma
  przeciwnikami (np. orkowie w Ardei albo bandyci). Sprawdzić w logu:
  - `fight dll: on - hitstop 0 …` raz po wczytaniu (przy wyłączeniu przełącznika `fight dll: off …`);
  - przy ciosach brak linii `blade … bones` (trafienia w kości wyłączone) i brak `only reels … Fix 1498` (NPC może usiąść
    po silnym ciosie, siła 4+);
  - `ani blend: G3_Ani_Blendings.txt: N motions with their own blending` i kilka linii `ani blend: A -> B: T s, …`; jeśli
    `no G3_Ani_Blendings.txt` – podać nazwę pliku z `probki.py` (`python probki.py BLEND "blending" --list`);
  - przy zabiciu `ragdoll dll: … BoneJointSpringEnabled …` (czy wartość jest w pliku świata) i `ragdoll dll: … AddForceAtPos
    15000 … at the node …`; ciało pada jako ragdoll od razu, bez podrzutu;
  - na oko: ciosy bez zatrzymania klatki, trafiony cofa się tylko ruchem zachwiania, przejścia ruchów płynne. Porównać z
    nagraniem z PC (Winlator), jeśli jest.

- Fix 1461: beczka z wodą – ruch picia, +10 życia; palenisko – podpis, młot i miecz w rękach, ruch pracy do przycisku akcji. Log: linie `PS_Interact_DrinkWaterBarrel`, `PS_Interact_Forge` (czy ruchy znalezione: `begin … loop …`). – beczka: „bohater nie wie, co zrobić” (użytkownik 22.12); lista przyszła – ruchy były czytane, brakowało miejsca przy beczce → Fix 1463.
- Fix 1462: palenisko bez młota w rękach.
- Fix 1529–1530: Lester rozmawia od pierwszego spotkania (w logu nie ma `ConditionOwnerNearEntity … > 500` przy BPANKRATZ31451). Pancerz od Diego ma przycisk „Załóż” i wygląd. Sprawdzić, czy przy pierwszym szukaniu encji (`entity … at …`) nie ma przycięcia.
- Fix 1526–1528: po „Nowej grze” Hamlar i Lester rozmawiają (`memories reset (a new game …)`). Jeśli dalej odmawiają, przyczyna jest w logu: `talk with … refused by AssessTalk: LastPlayerCrime …, infos open …; closed: …`. Uwaga: zapis 9 ma u Hamlara zapamiętane przestępstwo (`GetPlayerCrime Hamlar = 2`, czyli atak), więc w tym zapisie Hamlar odmawia zgodnie z regułą gry.
- Fix 1525: szybki łup skrzyni bez klęczenia i bez otwierania wieka (`no kneeling and no lid`); broń do 100 cm od ciała.
- Fix 1523–1524: fioletowy przycisk pojawia się przy skrzyni bez zamka (lub z kluczem) i zabiera wszystko. Przy ciele zabiera też broń leżącą obok (`K weapons lying within 50 cm`). Sprawdzić, że przy skrzyni z zamkiem przycisku nie ma.
- Fix 1522: zabity NPC upada jak bohater, za każdym razem tak samo (`falls as the hero … no ragdoll (Fix 1522)`), bez rzutu, bez szmacianej lalki, bez zastygania w powietrzu.
- ~~Fix 1519–1521~~ (części o ciele zabitego wyłączone w Fix 1522; połowa odrzutu żywych zostaje): orkowie i ludzie po ciosie cofają się o połowę mniej niż wcześniej (`reaction carries 100 cm` zamiast 200 u orków), bohater bez zmian. Zabity leżący bez ruchu 3 s puszcza mięśnie i leży jak trup (`its muscles let go, it lies as a corpse (Fix 1520)`), potem `at rest`. Stworzenia bez animacji upadku też są podrzucane (`its muscles held to its dying on the ground / its lying (Fix 1505/1521)`).
- Fix 1518: po „Nowej grze” Diego, Gorn, Milten i orkowie stoją jak na początku gry, orkowie z bronią (`new game: all … moved back`, brak `finds its weapon gone`).
- Fix 1517: orkowie po ciosie cofają się jak bohater (`reaction carries … scale 1.000000`); sprawdzić, czy ok. 2 m przy zachwianiu nie jest za dużo.
- Fix 1515–1516: miecz dotyka ciała przed trafieniem, atakujący robi krok do przodu (`blade reached … it touches the bone`, mało `the blow ended` z dużym N cm); walka nie stała się trudniejsza (tyle samo trafień); zabity leży w miejscu (`lies still as a solid body`, brak `still moving after 8 s`).
- Fix 1512–1514: krew i ugięcie kości w miejscu trafienia na ciele (`struck … inside on bone`); zabity odlatuje od trafienia przez pierś (`off its chest`), po sprężystości leży jako sztywna bryła bez rozsypywania kończyn (`a solid body now`), bez drgania i zapadania się w ziemię.
- Fix 1510–1511: po wczytaniu zapisu zabici nadal lecą jak szmaciane lalki (`killed again: … reset`), odrzut o połowę słabszy.
- Fix 1509: zabity odlatuje od strony trafienia mieczem i ląduje na boku/ramieniu (`thrown away from the struck place`).
- Fix 1508: 2 s po dotknięciu ziemi ciało przestaje być sprężyste (`no spring any more`).
- Fix 1507: zabity po upadku przewraca się w całości na bok lub plecy, bez rozsypywania kończyn; zatrzymuje się (`at rest after` < 8 s), bez drgania.
- Fix 1506: zabity nie odbija się od ziemi; `touches the ground after` ok. 0,6–0,9 s.
- Fix 1505: zabity podskakuje w górę (ok. 60–100 cm), spada sztywno i wiotczeje po uderzeniu o ziemię (`lands after N s`); nie odlatuje od bohatera.
- Fix 1504: zabity leci dalej, ląduje na ziemi i nie wisi w powietrzu; w logu `at rest after` poniżej 8 s; gdy jest `still moving after 8 s`, odesłać log (najszybszy węzeł, wysokość nad ziemią).
- Fix 1502–1503: zabity od razu leci jako szmaciana lalka z napiętymi mięśniami (`thrown with its muscles tense`, potem `muscles let go`), trzyma kształt upadku i wiotczeje przy ziemi; bez przenikania przez teren i ściany.
- ~~Fix 1501: odrzut niewidoczny~~ – poprawione w Fix 1502 (model nie szedł za pozycją). Fix 1501: zabity ork odlatuje w kierunku ciosu i w locie wygina tułów od miejsca trafienia (głowa i ręce w tyle); log `fall: … thrown …`, `fall: … muscles: …`; sprawdzić, czy nie przenika przez ściany i czy wygięcie nie wygląda dziwnie.
- Fix 1500: zabity ork/NPC przewraca się widocznie (ok. 2,5 s: powolne przechylenie, potem szybszy upadek), nie leży od razu; log `… over M ms, slowed as a body toppling`.
- Fix 1498–1499: najazd – orkowie i NPC tylko się chwieją (`only reels`), bohater siada tylko po mocnym ciosie orka, ork przy ≤10% życia pada (`at a tenth of its life`, potem śmierć lub nieprzytomność); ~~ostrze bohatera i NPC zatrzymuje się na ciele~~ (zastąpione w Fix 1668).
- Fix 1497: przy trafieniach mieczem ciało przeciwnika (ręka, głowa, tułów) ugina się w miejscu ciosu i sprężyście wraca; w logu `bends with the blow` przy większości trafień, nie tylko kilku.
- ~~Fix 1495: mocny cios przewraca orka~~ – zmienione na życzenie w Fix 1498 (NPC tylko się chwieją). Fix 1496: zabity człowiek/ork najpierw upada ruchem, potem leży (`fell by its motion … the ragdoll from its end`), bez zapadania się w miejscu.
- Fix 1493–1494: nowa gra – brak zamrożenia 4–5 s (`AttackPoints … ms, once per town` tylko raz); pierwsza `slow frame` z podziałem czasu – odesłać log, żeby znaleźć przyczynę zamrożenia 1–2 s.
- Fix 1492: NPC z łukiem/kuszą (Diego w najeździe) – przy strzale ciało proste, nogi w postawie łuku, ręce naciągają; w logu `the aim motions (_O_) over the upper body, the legs in the ranged stance` i przy ruchach ludzi `stance S…`.
- Fix 1490–1491 (najazd; ~~1489: cios w niewolnika bez `AssessAgressor`~~ – usunięte, Fix 1773): orkowie: `nearest free foe within 10 m` / `joins the nearest`; rozmieszczenie: `raid: AttackPoints (gEUseType 108) of ardea: N` – jeśli N = 0, punktów ataku nie ma w plikach Ardei (wtedy poprosić o `python skan.py --only AttackPoint`).
- Fix 1488: z łukiem/kuszą patrzeć na NPC – sama pojawia się nazwa i pasek życia, bez przycisku namierzania; strzała trafia w niego. Krótkie stuknięcie strzału łukiem – pełny naciąg i strzał (`ranged: the shot button tapped`, potem `the bow fully drawn after 1.95 s`).
- Fix 1487: NPC z łukiem i bronią białą (myśliwi, strażnicy, orkowie zwiadowcy) – z daleka (>10 m) strzelają, z bliska (<7 m) zmieniają na broń białą; w logu `npc …: weapons … and …` i `_AI_SelectWeapon: … (bow)/(melee)`.
- Fix 1486: najazd – linie `FUN_1000a070 (OnRevolutionAttack, raider): … room for one more attacker` / `all its attackers there`; przy bohaterze najwyżej tylu orków naraz, ilu pozwala trudność.
- Fix 1485: najazd na Ardeę – w logu `FUN_1000a070 (OnRevolutionAttack, raider): <cel> - … GetAttitude 4/5`; po powaleniu bohatera orkowie przechodzą na Diego/Gorna/Miltena/Lestera albo niewolników. Jeśli niewolnicy nigdy się nie pojawiają jako cel – skrypt daje orkom do nich nastawienie < 4 (wtedy porównać z PC).
- Fix 1484: nowa gra w Ardei – w logu `raid: the routine points of the people of …: N of M found`, przy każdym orku `ZS_RevolutionAttack: _AI_Goto_Ext to its AttackPoint … (108)` albo `no AttackPoint … (none of its K routine points found)`; orkowie rozbiegają się po wiosce i czekają (`at its AttackPoint … waits for a foe`). Jeśli wszędzie `no AttackPoint` – punkty nie mają `UseType` 108 albo leżą w innym pliku: odesłać log.
- Fix 1483: wczytać zapis po Ardei, potem „Nowa gra” – Diego, Milten, Gorn (i Lester) przy bohaterze w Ardei podczas najazdu; w logu `story reset (a new game…)` z ich rutynami (Braga, Monastery, GothaPrison) i `raid roster: companions 4` z pozycjami w Ardei (ok. 88000,-11000).
- Fix 1482: zabić w walce przywódcę grupy (np. obozu bandytów) – linia `party: … killed (killed in the fight…)`; zabić Talchefa w kopalni – orkowie kopalni ruszają (`Talchef dead - SetRoutine Mine_Attack`; czy któryś nie ma tej rutyny).
- Fix 1481: łuk/kusza – czy cięciwa się napina przy naciągu i wraca po strzale; kusza napięta po przeładowaniu; dźwięk naciągu; NPC-łucznicy słychać przy strzale. Log: `ranged: the string of …` (czy pozy powstały), `ranged: the effects of g3.efm with sounds of bows: …` (który efekt ma naciąg).
- ~~Fix 1480: okno umiejętności – 6 ikon w „Inne zdolności” (Akrobatyka pierwsza), głowa orka przy Łowcy orków.~~ (sprawdzone 23.12 – zgodne z PC)
- ~~Fix 1479: „Inne zdolności”~~ (log 23.12: Perk_Acrobatic bez szablonu, obrazek nadal napisem → Fix 1480) – 6 ikon jak na PC (która brakowała: linia `skills view: not among …` w logu); Łowca orków – obrazek głowy orka zamiast „orchunt”.
- ~~Fix 1478: okno umiejętności – ten sam układ ikon co na zrzucie z PC (bojowe: 1H×3, dwa ostrza×2, Pogromca orków; Inne: 6 ikon), bez „?”.~~ (sprawdzone 23.12 – zgodne z PC)
- ~~Fix 1477: pochodnie w mieście nocą~~ (pochodnie: sprawdzone 23.12 – działa, ogień jak w ręce, bez poprawek wysokości; obrazek Łowcy orków dalej napisem → Fix 1479) – ogień jak w ręce bohatera? Okno umiejętności – obrazek przy Łowcy orków zamiast „orchunt”. Odesłać log: linie `fx: the torches of the world burn with …` i `skill icon Perk_OrcHunter: …` (lista obrazków – prawdziwy obrazek do podstawienia).
- Fix 1476: kostur dobyty, wybrać runę – czy kostur jest w lewej dłoni (dobrze trzymany, nie obrócony), runa w prawej, ruchy stania/chodu/skradania i rzucania z kosturem; schować runę – kostur zostaje w lewej; dobyć broń – kostur wraca do prawej. Log: `hero staff …`, `Hero_Stand_Staff_Cast`, `Hero_Stand_Staff_None`.
- Fix 1475: stanie w miejscu – bez broni, z bronią, w skradaniu, w wodzie: czy ruchy stania płynnie przechodzą jeden w drugi (bez szarpnięć co kilka sekund) i czy co jakiś czas jest „przeciąganie się” (`Ambient_Ambient`). Porównać z PC. Log: `hero standing …`, `hero stands still (0x100d9940) …`.
- Fix 1474: pustynia w południe / Nordmar nocą bez perku odporności – wolniejsza wytrzymałość. Log: `stamina: OnTick (0x100b0520) 2 a second (heat … / cold …)`; jeśli nigdy się nie pojawia – podać temperaturę z logu pogody.
- Fix 1473: runa w ręce i skradanie – inne ruchy niż bez broni (ręka z runą). Log: `hero sneak with a rune …`, `set Hero_Sneak_None_Cast`.
- Fix 1472: zamknięta skrzynia (klucz albo wytrych) – bohater klęka, gra ruch wytrycha, potem otwiera; drzwi – ruch wytrycha stojąc. Czy ruchy pasują do siebie (przeskok przy klękaniu?). Log: `hero lockpick motions …`, `_AI_Unlock: Lockpick …`.
- Fix 1471: mag-NPC rzucający burzę gradową – czy pogoda nad bohaterem się zmienia. Log: `(a storm of …, Fix 1471)`.
- Fix 1470: nocą skradać się do śpiącego (z `Perk_MasterThief`, np. konsolą) – „Zwłoki”/imię w skupieniu, przeszukanie, okno łupu. Bez perku albo bez skradania – brak. Sprawdzić też, czy śpiący odmawia rozmowy (`SleepRefuse`) i czy po przebudzeniu ma broń. Log: `master thief: …`, `loot body: … asleep (AIMode 7)`.
- Fix 1469: okno umiejętności – `Perk_OrcHunter` w „Zdolnościach łowieckich”: jaka ikona (log `skill icon Perk_OrcHunter`; gdy kafelek z nazwą – odesłać linię z listą obrazków perków), porównać z PC.
- Fix 1467: strzał z łuku z `Perk_Hunter_1/2` w zwierzę / `Perk_OrcHunter` w orka – większe obrażenia. Log: `GetPlayerSkillDamageBonus (use 4 - the projectile …) = N`; z kuszy `use 7` (perki kuszy).
- Fix 1468: choroba bohatera (czar choroby od skryptu): wytrzymałość +1/s, z `Perk_ImmuneToDisease` – `not diseased`. Brak w grze przeciwnika zarażającego – sprawdzić, skąd przychodzi (log `the hero diseased`).
- Fix 1466: ofiara skrytobójstwa – zatoczenie i upadek na twarz (`_N_Back`). Log: `ZS_PiercedDead (Fix 1465/1466): PierceStumble_N_Back + , LiePiercedDead fall + N_Back lying +`.
- Fix 1465: ofiara skrytobójstwa pada ruchem gry (zatoczenie po pchnięciu, upadek `LiePiercedDead`), bez ragdolla. Log: `ZS_PiercedDead (Fix 1465): LiePiercedDead fall + lying +` (czy pliki znalezione) i `ZS_PiercedDead <postać>: …`.
- Fix 1464: `give Perk_KnockOut` / `give Perk_Assassin` w konsoli (albo nauka u nauczyciela, jeśli któryś uczy), skradanie za mieszkańcem w rutynie: mocny cios pałką/obuchem z tyłu – powalony bez obrażeń; pchnięcie z tyłu – zabity od razu. Log: `knocks … down from behind`, `kills … from behind`, przy niepowodzeniu `… is an ordinary one: its AIMode N` / `it sees him`. Sprawdzić też, czy nauczyciele w grze uczą tych perków.
- Fix 1463: beczka z wodą – podejście i obrót do beczki, picie, dźwięk wody, +10 życia. Log: `use … standing outside the station, N cm`, `PS_Interact_DrinkWaterBarrel: drinking - … effect …`, `drunk, HitPoints a -> b`.
- ~~Fix 1460: broń dwuręczna (też topór, halabarda) – chodzenie, bieg, wyciąganie i walka obiema rękami (ruchy `Hero_Stand_None_2H_*`); pochodnia znika przy wyciąganiu takiej broni. W logu `hero 2H motions (Fix 1460)` (ile ruchów własnych) i `hero weapon motions`.~~ – działa (użytkownik 22.12); dalsze testy od graczy później
- ~~Fix 1459: pochodnia w ręce z własnym efektem gry (`eff_item_torch_02`?) i jego `Offset` – czy płomień ma kształt jak na PC, czy wysokość i wielkość dobre (zrzut + log: linie `hero torch:`).~~ – działa „super” (użytkownik 22.12)
- ~~Fix 1458: kształt płomienia pochodni w ręce – odesłać log z linią `hero torch: the emitters (Fix 1458)` i `fx: effect … (the hero's torch)` (wziąć pochodnię raz); z niego poprawka kształtu.~~ – rozwiązane w Fix 1459 (własny efekt pochodni)
- ~~Fix 1457: płomień pochodni o 10 cm wyżej (od połowy głowicy) i mniejszy (x0,4) – zrzut.~~ – wysokość dobra (użytkownik 22.12); kształt płomienia → Fix 1458
- ~~Fix 1456: płomień pochodni w ręce – mniejszy (x0,5), idzie z pochodnią bez smugi; dym zostaje za nią.~~ – działa (użytkownik 22.12); wysokość i rozmiar → Fix 1457
- ~~Fix 1455: pochodnia bez broni w prawej ręce (ruchy gry w lustrze); wyciągnięcie miecza – szybkie przełożenie do lewej i wyciągnięcie; schowanie – pochodnia wraca do prawej. Czy przełożenie wygląda płynnie, czy ręka trzyma ją prosto (zrzut), czy chód w bok / obrót idą w dobrą stronę.~~ – przełożenie z prawej do lewej działa (użytkownik 22.12, nagranie); ogień za duży i ze smugą → Fix 1456
- ~~Fix 1454: ruchy z pochodnią – wzięcie (ręka unosi pochodnię), chodzenie, bieg, skradanie, wyciągnięcie i schowanie miecza z pochodnią, cios mieczem z pochodnią w lewej, schowanie pochodni. Czy pochodnia leży w lewej dłoni prosto (nie bokiem ani do góry nogami) – zrzut; w logu `hero torch motion files no role takes` (co jeszcze nieużyte) i `the end N cm over his feet`.~~ – działa; prawa ręka bez broni → Fix 1455
- ~~Fix 1453: pochodnia – z paska i z ekwipunku („Do ręki” / „Schowaj”): bez broni w prawej ręce, z ogniem i dymem na końcu i światłem dookoła; po wyciągnięciu miecza w lewej, po schowaniu znowu w prawej; broń dwuręczna albo łuk chowają pochodnię. Sprawdzić, czy pochodnia nie jest odwrócona albo przesunięta w dłoni i czy ogień jest na jej końcu (zrzut). W logu linie `hero torch:`.~~ – działa (użytkownik 22.12, po Fix 1454–1459)
- ~~Fix 1452: strażnik bramy obraca się do bohatera z 4 m (zagaduje z 2 m) – czy odległość dobra.~~ – dobra (użytkownik 22.12)
- ~~Fix 1451: podejść do bramy Montery bez reputacji – strażnik ma się obrócić z ok. 20 m i przy 2 m powiedzieć „Stój! …” (pierwsze ostrzeżenie); nikt nie krzyczy „intruz”, dopóki bohater nie przejdzie dalej po drugim ostrzeżeniu. W logu `before the gate (Fix 1451)` i `watches the hero coming`. Sprawdzić też Faring i Geldern (wyjście przez bramę bez zatrzymania).~~ – działa (test użytkownika 22.12); obserwowanie z 20 m za daleko → Fix 1452
- Fix 1450: wejść do Montery bez reputacji, poczekać na „wynoś się”, wyjść 5 m poza strefę (albo uciec w trakcie walki). W logu `lets the intruder go …` i `the intruder out of the zone (Fix 1450)`; orkowie mają stanąć, popatrzeć i wrócić do rutyny. Na PC: z jakiej odległości od strefy naprawdę odpuszczają.
- ~~Fix 1449: ogień i dym na środku ciała NPC (stojącego i leżącego) oraz na bohaterze (dać się podpalić, np. ogniem z pułapki albo czarem) – zrzuty.~~ – działa (test użytkownika 22.12, ostatecznie Fix 1449: „działa idealnie”)
- ~~Fix 1448: dym 4,6 s po zgaszeniu i 30 cm wyżej – sprawdzić linię `burn smoke: puffs rise …` w logu i wygląd.~~ – działa (test użytkownika 22.12, ostatecznie Fix 1449: „działa idealnie”)
- ~~Fix 1447: płomienie płonącej postaci w skali 1/3 – czy ok. 0,5 m wysokości (zrzut).~~ – „ogień jest już idealnie” (użytkownik, 22.12)
- ~~Fix 1446: ogień na 1 kości – czy teraz dobrze.~~ – działa (test użytkownika 22.12, ostatecznie Fix 1449: „działa idealnie”)
- ~~Fix 1445: ogień na 3 kościach i dym już w trakcie palenia – czy proporcja ognia i dymu dobra (zrzut).~~ – działa (test użytkownika 22.12, ostatecznie Fix 1449: „działa idealnie”)
- ~~Fix 1444, dym po wypaleniu: podpalić kogoś mieczem ognistym i poczekać, aż zgaśnie. W logu `burn smoke: <postać> smokes on N bone(s) …`. Sprawdzić, czy dym widać, czy nie jest za gęsty ani za jasny i czy znika po ok. 3 s.~~ – działa (test użytkownika 22.12, ostatecznie Fix 1449: „działa idealnie”)
- ~~Fix 1442–1443, ślad broni i strzał: zadać kilka ciosów mieczem, dwiema broniami 1H i strzelić z łuku. W logu `items: N templates with eCStrip_PS …` (ile szablonów i których broni / strzał), `weapon trail: …` przy pierwszym ciosie każdej broni, `ranged trail: …` przy pierwszym strzale. Sprawdzić, czy wstęga ciągnie się za ostrzem, nie jest za jasna i znika po ciosie. Na PC (Winlator) zobaczyć, czy zwykły miecz bez `eCStrip_PS` ma jakiś ślad – jeśli nie, nasz ślad **[nasze]** wyłączyć albo dać do ustawień. Z logu odczytać też, czy `SpawnMode` 1 (odcinek co klatkę) przy 30–60 kl./s daje podobną długość jak na PC.~~ – działa (test użytkownika 22.12: ślady broni i strzał w grze w porządku)
- ~~Fix 1442, ślad **[nasze]** dla broni bez `eCStrip_PS`: na PC (Winlator) sprawdzić, czy zwykły miecz ma jakiś ślad; jeśli nie – zostawić jako nasz dodatek albo dać do ustawień. Log 22.12 (`items: 48 templates with eCStrip_PS`): ślad z gry mają miecze 1H i 2H (np. `it_1h_sword_01`, `it_2h_executioner_01`, 5 odcinków, kolor biały, alfa 0,5 → 0) i strzała; topory, maczugi, broń orków (`it_axe_bardiche_01`, `it_axe_orc_01`) i bełt – nie, tam rysuje się nasz. Do sprawdzenia na PC: czy topór i bełt są tam bez śladu.~~ – decyzja użytkownika 22.12: nasz ślad zostaje dla toporów, maczug, broni orków i bełtów
- Fix 1405–1408, trucizna: dać się ugryźć krwiopijcy (bohater bez `Perk_ImmuneToPoison`) – log `hidden natural weapon Fist … quality 0x4 (… Fix 1405)` przy wejściu w walkę, `the hero poisoned by Fist of Bloodfly … (Fix 1406)`, życie spada o 5 na sekundę przez 30 s; wypić odtrutkę – `use …: PS_MagicPotion … (Fix 1408)` i `the hero no longer poisoned`. Walka z asasynem (zatruty miecz): zatrucie tylko po pchnięciu/cięciu z góry. Zatruty NPC z małym życiem: pada nieprzytomny albo ginie (`knocked out by the poison` / `killed by the poison`, Fix 1407). Na PC: czy krwiopijca zatruwa każdym ukąszeniem i ile trwa trucizna. Fix 1409–1410: zielony efekt przy zatruciu, turkusowy pasek życia, poszarpana zielona ramka (trucizna) i czerwona z szarym obrazem (niskie życie) – porównać ze zrzutami PC; w logu `ge3.ini: feedback (IP_Feedback.fx) HPThreshold …` (czy wartości są z pliku) – czy widać i czy znikają po odtrutce; jak oryginał pokazuje truciznę (zrzut z PC).

- Fix 1402–1404, łuki i kusze: odesłać nowy `weapons.txt` (część „Luki i kusze”: wartości łuków, kusz, strzał i bełtów). W logu przy trafieniu strzałą NPC `NPC: its strength …, the arrow and the bow not counting (AssessHit, Fix 1402)`, strzałą bohatera z jakością `+ GetQualityBonus of quality … (Fix 1403)`. Na PC: czy orkowy łucznik zabiera tyle życia co cios wręcz tego samego orka; czy wybuchowa strzała rani kogoś obok trafionego (DLL: nie).

- ~~Fix 1398–1400, broń i ogień: `weapons.txt` obok `settings.ini` (po wczytaniu gry albo `weapons` w konsoli) – odesłać; czy wartości zgadzają się z PC (ten sam miecz, ta sama siła). Log: `weapons (Fix 1398)`, `DamageHitMultiplier … (Fix 1399)`, walka z NPC z ognistym/lodowym mieczem (`set burning by … of …`), lawa pieca w Nordmarze (`touch damage:` przy wczytaniu i przy wejściu, czy nie ma `has no solid triangles`). Na PC: jak szybko lawa zabiera życie (raz czy co chwilę).~~ – log 22.12: lawa rzeki (500) i jeziora (10 000 000) zabija bohatera (`touch damage: the hero on …`), brak `has no solid triangles`; `weapons.txt` 95 broni, wszystkie `DamageHitMultiplier` 1. Zostaje: walka z NPC z ognistym/lodowym mieczem i tempo lawy na PC.

- ~~Fix 1371/1372: archiwa plików Miltena~~ (lista 21.12: wszystko w podstawowych `.pak`, bez łatek).
- Fix 1373: twarz Miltena z bliska (powinna być jak na PC) i kolor jego włosów (plik: ciemnobrązowe; u nas jasne?);
  w logu `head material G3_Animation_Head_Special_Milten_01: … kept (Fix 1373)`.
- ~~Fix 1368, części postaci fabularnych~~ (log 21.12: 553 postacie z częściami, Hamlar i bohater dobrze na zrzutach): w logu `people of the story (sysdyn): N with their parts …` – Lares, Marius, Hamlar,
  Harek… z `head`/`hair`/`beard`; zrzut ich twarzy z bliska; czy nikt nie dostał cudzych włosów (tak było w Fix 104).
- ~~Fix 1369, Gotha: `Gotha_Hang` / `Gotha_Patrol_Down` leżą martwi; kobiece ciało z męską głową~~ – wyjaśnione (log 1.01.2027): to punkty, nie ludzie. Usunięte w Fix 1739.
- ~~Fix 1739~~ (potwierdzone: „Z Gotha naprawione”): w Gocie nie ma tej postaci; w logu obie nazwy na liście `entities without gCNPC_PS`. Stary zapis wczytuje się z tymi samymi poległymi.
- ~~Szare oczy (Fix 1370)~~ (zrzuty 21.12: oczy dobre; materiał oczu bez odczytanych źródeł, 0,55 zostaje): obrazek oczu ciemny (biel 0,41) × nasze 0,55 – w linii `head pixels … eyes` źródła `Diffuse` /
  `SelfIllumination` / `Specular` materiału `G3_Animation_Head_Eyes_01`; potem zdecydować o 0,55.
- ~~Szare oczy bez tęczówki: linie `head pixels … eyes: … iris …` i `head pixels … transparent texels …, BlendMode …` z logu,
  zrzut twarzy z bliska w dzień.~~ (log 21.12: źrenica na środku obrazka, twarz bez przezroczystości – dalej Fix 1370).
- Po jednym `Orc_Scout_03` i `Orc_Warrior_11` nie ma w świecie – log: linia `people: … left out … (Fix 1363)`.
- Stworzenia z ciałem po nazwie (Fix 1363): czy wyglądają jak w grze – zrzut chrząszczy z `SysDyn`.
- Broń i HP demona, trolla, golema i smoka w porównaniu z PC (demon i troll: broń dobierana po nazwie).
- Zwierzęta po pierwszym ciosie zawsze szarżują (`SprintAttack` → `PowerAttack`) – porównać z PC.
- Fix 1375, `test raid` na początku nowej gry: `SCENARIO raid: PASS`; w logu po `loaded game` znów `raid roster: Slave_0N … stays out of the raid` i `raid roster: defenders 1 Hamlar`.
- ~~Fix 1376, `test story`: gałęzie `god:Innos`, `god:Adanos`, `god:Beliar` – linie `ZADANIA BOGA …` i `zakończenie gry: tak/NIE` dla każdej drogi.~~ (story.txt 21.12: Innos 3/3 i koniec gry, Beliar 4/4 i koniec gry, Adanos 1/4 – Fix 1377)
- ~~Fix 1377, `test story`: `STORY god:Adanos: ZADANIA BOGA ukończone 4 z 4`, bez `person Xardas killed for quest Beliar_KillXardas` w tej gałęzi.~~ (story.txt 21.12: Xardas żyje, ale `Adanos_DestroyArtefacts` Obsolete – Fix 1378)
- Fix 1396–1397, walka: dać się powalić (zwykłym ciosem, mocnym ciosem, pchnięciem) i powalić kilku NPC; bohater i NPC upadają na plecy/bok (LieKnockOut, LieKnockDown, LiePiercedKO), nie siadają, leżą i wstają ruchem z leżenia; w logu `goes down by ZS_…`, `ways down (Fix 1397): …` (czy są litery F L U) i `starts standing up`. Czy po powaleniu bohatera NPC przestają bić (linie `ZS_Attack_End (the hero down)`) – zgłoszenie z `Future.md`; zatruty NPC pokonany w pojedynku: `its poison ends`.
- Fix 1395, rozmowy (np. Gorn w Ardei, Roland w Gotha, Ashton): po kwestii bohatera rozmówca mówi dalej sam, w menu nie ma już kwestii rozmówcy; w logu `talk: … goes on with …`. Czy nic się nie zapętla i czy niczego nie brakuje (porównać z PC).
- Fix 1394, rozmowy: porozmawiać z kimś, wybrać kwestię, którą powiedział rozmówca zamiast bohatera (zapamiętać, która), odesłać log: linie `dialogues: Entity1 of …`, `… choices of the player whose first spoken line is not his` i `say …` z tej kwestii.
- Fix 1392/1393, wioska Nordmaru i kopalnia Młota (`goto Erzofen`): domy, kamienie, skóry, piec jaśniejsze przy ogniach jak na PC, nic czarnego ani za jasnego; w logu `lightmaps (Fix 1393): …`, linie `lightmap …: Mixed, … lit`, ile jest `none in Lightmaps.pak` / `the GUID of its entity not read` / `does not fit` (przysłać kilka), czy nie ma co chwila `the pool built anew`. Płynność przy wczytywaniu komórek.
- Fix 1391, dowolne miejsce: krawędzie ścian, skał i postaci patrzące bokiem do kamery jaśniejsze jak na PC (porównać ze zrzutem z Winlatora); w logu `ge3.ini: rim light start 0.65, end 2.20, intensity 1.00 (XFX_PS_RIMLIGHT, Fix 1391)` albo wartości z `ge3.ini`. Czy nic nie jest za jasne (śnieg, woda).
- ~~Fix 1389, nowa gra albo wczytanie przed rozgrzaniem pieca: wybuch ognia (`FILLER11`) i spalenie artefaktów (`FILLER31`) nad lawą, nie przy piecu; w logu `dialog StartEffect eff_event_fireoven_burst_01 [Erzofen_Effekt] at the entity Erzofen_Effekt (Fix 1389)` i `entity Erzofen_Effekt at 61867,13505,128774`.~~ – wynik 22.12: `entity Erzofen_Effekt at 61867,13505,128774`, oba efekty nad lawą (zrzut)
- ~~Fix 1387, `goto Erzofen`: lawa pieca jasna i płynąca w dół (dwie warstwy z różną szybkością); w logu `material graph g3_nordmar_minelava_01_a.xshmat: … lerp … SelfIllumination … (Fix 1387)`. Także: czy połysk innych materiałów się nie zepsuł (`specular (Fix 1159): … with gloss` – więcej materiałów z połyskiem niż wcześniej) i jakie inne materiały mają graf (wodospady, magia).~~ – wynik 22.12: lawa świeci i płynie (zrzut), wygląda jak na PC
- Fix 1386, `goto Erzofen`: linie `material … (Fix 1386)` – czy jest `g3_nordmar_minelava_01_a.xshmat` (model lawy pieca jest wczytywany i rysowany) i jakie inne materiały z przewijaniem.
- ~~Fix 1385, piec: `quest Adanos_DestroyArtefacts run`, `give AdanosArt`, `give rude`, rozmowa z piecem; w logu `closed:` przy `FILLER11` / `FILLER31` – czy brakuje przedmiotów (`items …`), czy po oddaniu pojawia się `Burn_Ofen`.~~ – wynik 21.12: `give rude` dało artefakty, It_Fokus, 50 It_IronOreNugget, It_StabOben_01; FILLER11 (Burn_Ofen, eff_event_fireoven_burst_01) i FILLER31 przeszły, Adanos_DestroyArtefacts Success, Xardas FILLER28 Destroy_Success
- ~~Fix 1384, `give AdanosArt`: 5 artefaktów w ekwipunku (linia `give quest items` w logu), potem oddanie ich piecowi `Erzofen` i zaliczenie `Adanos_DestroyArtefacts`.~~ – wynik 21.12: 5 artefaktów, oddane piecowi, zadanie zaliczone
- ~~Fix 1383, piec `Erzofen` (`goto Erzofen`): w logu `talk objects (Fix 1383): … Erzofen@61387,13400,128770`; celownik na piecu, „użyj” otwiera rozmowę (`talk object Erzofen`); jakie opcje pokazuje, czy da się włożyć artefakty.~~ – wynik 21.12: 20 obiektów z rozmowami, rozmowa z piecem działa
- ~~Fix 1382, `test story`: nagłówek `== god:Adanos`: `Beliar_KillRhobar` i `Innos_KillZuben` wśród dozwolonych, `Beliar_KillXardas` wśród omijanych; oba zabójstwa ukończone w tej gałęzi.~~ – wynik 22.12: oba zabójstwa dozwolone, Beliar_KillRhobar ukończone; Adanos 3 z 4 (Adanos_OpenGateXardasDead to wariant przy martwym Xardasie), zakończenie gry
- Fix 1381, konsola `goto Erzofen`: przeniesienie do pieca, w logu `entity Erzofen at … UseType N`; co się dzieje przy próbie użycia pieca / rozmowy z nim (zrzut, log).
- ~~Fix 1380, `test story`: w `god:Adanos` założenie `object: … put into Erzofen for quest Adanos_DestroyArtefacts`, zadanie ukończone, dalej `Adanos_OpenGate`.~~ – wynik 22.12: 5 założeń `object`, Adanos_DestroyArtefacts i Adanos_OpenGate ukończone
- Fix 1379, `test story`: w nagłówku `== god:Adanos` `Beliar_KillRhobar` wśród dozwolonych, `Beliar_KillXardas` wśród omijanych; `Beliar_KillRhobar` i `Adanos_DestroyArtefacts` ukończone.
- Fix 1378, `test story`: `god:Adanos` – `Adanos_DestroyArtefacts` i `Adanos_OpenGate` ukończone (3 z 4: `Adanos_OpenGateXardasDead` to wariant wykluczający), `zakończenie gry: tak`; inaczej nazwa rozmowy w `zamknięte przez …`.
- Pojedynek z Toporkiem: w logu po `AssessHit: last life of Topork` → `SendPerceptionDefeat` bez `AttackReason … 8`,
  potem `Defeat … AttackReason 17 -> 0`; orkowie nie atakują, Topork wraca do rutyny.
- Najazd na Ardeę: w logu `-> Ardea [own ID …]`, `NotifyEnclave … reason 2 … = 1`, `IsDeadlyDamage PC_Hero -> Orc_GameStartRaider_* = 1`.
- ~~Ucieczka orków z Ardei (Fix 1221–1225): cele `ZS_Flee_GotoFleePoint` w porównaniu z pozycjami z PC~~ – zrzut 1.01: dwaj
  stali 20 m od wsi; przyczyna w porcie (własne „bramy Ardei”), poprawione w Fix 1686, test niżej.
- ~~Fix 1686: po śmierci bossa ocalali orkowie biegają między dwoma miejscami za wsią~~ – zrzut 1.01: jeden krążył po wsi i nie
  szukał bramy; poprawione w Fix 1688.
- ~~Fix 1688: każdy ocalały ork wybiega ze wsi bramą, a za nią biega między punktami i nie staje. Log: `ZS_Flee_GotoFleePoint to Ardea west/east gate`, `its way: N points …`, `is out of Ardea (Fix 1688)`, potem `no attacker: the nearest …`. Gdy któryś krąży: linie `stalled` i `cannot reach`. Po zapisie i wczytaniu: `ContinueRoutine (0x100a5ea0) of freed Ardea …`.~~ – log 1.01 i użytkownik: naprawione (dalej cel Vengard, Fix 1692).
- ~~Fix 1692~~ – użytkownik i log: orkowie biegną do Vengardu. Było: po zwycięstwie w Ardei ocalały ork wychodzi bramą i biegnie do Vengardu. Log:
  `flee: Vengard (Fix 1692…)` z długością drogi od obu bram, `ZS_Flee_GotoFleePoint to Vengard`. Gdy stoi po drodze: linia `held on the
  road to Vengard at X,Z`.
- ~~Fix 1756 (na telefonie nie sprawdzone): „Minimalizowanie gry” = tak, potem gest „wstecz”, ekran główny, lista aplikacji, wiadomość, zgaszony ekran – po
  każdym powrót do gry. Przy „nie” gra ma się zamknąć. Gdyby nadal się zamykała: uruchomić ją jeszcze raz i przysłać log – linie `last run: …` mówią,
  kto ją zamknął (`LOW_MEMORY` – brak pamięci, `CRASH_NATIVE` – błąd, `USER_REQUESTED` – zamknięta z listy aplikacji, `onPause, finishing true` – „wstecz”),
  i `Gothic3-log-poprzedni.txt`.~~ – użytkownik: nadal się zamykała. Ta poprawka działa tylko w samodzielnym APK portu (`build-g3.sh`); dla OpenGothic-Android Fix 1767.
- ~~Fix 1755 (test użytkownika: gra nadal się zamykała, druga część w Fix 1756): wyjść do ekranu głównego i wrócić, otworzyć wiadomość, zgasić i zapalić ekran – w menu,
  w grze, podczas wczytywania i filmu; gra wraca z obrazem i dźwiękiem w tym samym miejscu. Log: `background: the window goes away - the game waits`,
  `the window is back, the swapchain made anew WxH`. Opcja „nie” zamyka ją. Gdy brakuje obu linii, a gra zniknęła po długim czasie w tle –
  zamknął ją Android z braku pamięci (tego port nie zatrzyma). Jeśli gra zamyka się bez minimalizowania: log i `settings.ini.crashed` od testera.~~ – grę zamykał Tempest OpenGothic-Android, zanim ten kod ruszył; dalej Fix 1767.
- Fix 1754 (kompiluje się, test bez gry przechodzi, w grze nie sprawdzone): po zwycięstwie w Ardei każdy ocalały ork wybiega jedną z bram; nikt nie
  stoi pod palisadą ani na sianie. Log: `exits of Ardea: squares … to the west gate N, to the east gate M … ms` – gdy N albo M to 0, kolizja
  zamyka tę bramę (podać log); ile ms trwa na telefonie i czy gra wtedy nie przycina; `flee: … its way on foot to the gate: N points, M cm`,
  `held on its way to the gate at X,Y,Z` (gdzie się zatrzymał), potem `is out of Ardea`.
- Fix 1752–1753 (kompiluje się, w grze nie sprawdzone): przy ognisku Hamlara nikt nie siedzi w kimś innym, także po zamianie miejsc (co 240 s)
  i po wczytaniu zapisu; przyjaciele siadają na miejscach i nie drepczą przy nich. Log: `makes room for`, `no room to roast at`.
- Fix 1702: gdy w logu `NO way to Vengard: away from Ardea instead`, ork ma uciec tam, a nie krążyć koło bram (kompiluje się, w grze nie sprawdzone).
- Fix 1708–1710 (kompiluje się, w grze nie sprawdzone): (1) trzask przy ognisku i kominku, w nocy (20:00–6:00) przy pochodniach i z
  pochodnią w ręce; cichnie z odległością; czy głośność jest dobra. Log: `sound emitter: template … has eCAudioEmitter_PS` (które
  efekty mają dźwięk w plikach), `sound emitter: sfx_env_fire_01… of eff_…: … volume` z końcówką `eCAudioEmitter_PS` albo `ours`,
  co 30 s `sound emitters: N near, N heard, N playing`. Gdy cisza: `no audio file for SFX_Env_Fire_01.wav` z listą plików `sfx_env_*`;
  (2) czy przy wczytaniu w mieście nie ma naraz wielu dźwięków zapalania (efekty świata grają teraz swoje `PlaySound`).
- Fix 1706–1707 (kompiluje się, w grze nie sprawdzone): (1) mewy: z łukiem w ręce brak `focus Seagull…`, strzała przelatuje, mewa nie
  atakuje. (2) teleport i inne czary: słychać ładowanie i rzut. Log: w linii `eff_magic_teleport_load_01 … (cast load)` ma być `sound …`
  (gdy brak – efekt gry nie ma dźwięku), `teleport: N sounds of the cast taken along`, `fx sound: sfx_magic_… volume … ms long`.
  Ześlizg i pływanie też dostały dźwięk startu efektu – czy się nie powtarza na brzegu.
- ~~Fix 1703–1705~~ – film i zrzut użytkownika: bariera wygląda dobrze („nie mogę się napatrzyć”), 39–45 klatek. Zostało: kręgi po dotknięciu
  i strzale, wygląd w nocy.
- ~~Fix 1700–1701~~ – log i zrzuty użytkownika: bariera znaleziona i narysowana, orkowie dobiegli pod Vengard. Było: test z 1.01 pokazał, że bariery nie było (`not found`, `bad header`), a orkowie nie mieli
  drogi (`no way`). Log: `magic barrier (Fix 1696): … in g3_world_01_x…_cstat.node … drawn`, a gdy nie: `bad header (class …, base …)` z bajtami
  nagłówka; `flee: Vengard … by the roads from the west gate of Ardea N m (… separate pieces of the roads, … gaps crossed)`; szubienica
  `g3_object_gallows_01` bez `not loaded`. Wygląd i zachowanie: punkty Fix 1695 i 1696–1699 niżej.
- Fix 1696–1699 (strefa przy ścianie, efekt i −10 życia na sekundę potwierdzone w logu; wygląd: Fix 1704–1705 wyżej; zostało): nie da się
  przejść, ~~odrzut i efekt przy dotyku~~ (log 1.01: `touched it`, bohater odrzucony i poza ścianą), runa teleportu do środka, czy ludzie w mieście nie stoją w jej ścianie. Log: `magic barrier (Fix 1696): … radius N`, `of N people of
  Vengard M start within its wall`, `magic barrier material … graph`, `touched it at … ZS_Stumble (StumbleR, carried back)`, `within its wall`.
- ~~Fix 1695~~ – log: trzech orków dobiegło i krąży wokół bariery. Było: ork biega wokół bariery Vengardu, nie wchodzi do środka. Log: `its magic barrier … radius
  N cm` (albo `no barrier read` – wtedy granica miasta), `N spots round it`, `at Vengard …, N cm outside its barrier: runs about there`.
- Fix 1694 (kompiluje się, w grze nie sprawdzone): zagadać kogoś smażącego przy ognisku, na ławce, na stołku – nie rusza się z
  miejsca, po rozmowie mięso nadal nad ogniem. Log: `talk: … seated (AniState 6..9): stays in its pose`, `roasting: the meat …`.
- Fix 1687: zapis wczytany w trakcie walki – muzyka walki gra na ekranie ładowania i jeszcze chwilę po nim, potem ścisza się i
  przechodzi w spokojną. Log: `music: loaded - the sequencer goes on from … fight …`, potem `trigger explore` i `transition …`.
  To samo po śmierci bohatera i przy nowej grze z menu.
- ~~Fix 1689: nowa gra – muzyka najazdu na Ardeę od pierwszych sekund; walka z każdym przeciwnikiem od razu. Log: `the title goes on in the sequencer from …`, `fragment myrtana_revolution_day_00 … from 9212 ms` (nie 0 ms); `nothing playing - …` tylko wyjątkowo.~~ – log 1.01 i użytkownik: naprawione.
- ~~Fix 1691: po uwolnieniu Ardei bez przycięcia (log: brak `slow part zonesUpdate` powyżej 300 ms; przy ładowaniu `places of the infos and quests: N of M`). Rozmowy zależne od bohatera w pobliżu: log `info: GetDistOwnerToEntity … to PC_Hero`.~~ – log 1.01 i użytkownik: naprawione.
- ~~Fix 1690: w walce słychać ciosy i jęki, bez zawołań; log `svm: the cry of a fight … silent`. Złodziej / intruz i widzowie areny dalej mówią.~~ – log 1.01 i użytkownik: naprawione.
- „Lewy miecz zwisa” przy dwóch broniach 1H – log: linia `hero two 1H in …` (Fix 1175).
- Strzał w kogoś: kto to `self` i `other` w skrypcie trafienia pociskiem (`docs/walka.md`, wiązanie zgadywane).
- Nagroda za zadanie z `It_Gold 300`, `GiveXP 50` (Fix 618/620) – sprawdzić w grze.

## Prawo i miasta

- Strefy SI Reddock (Fix 874/883/1150/1155): log z wejścia do Reddock, linie `cell …: AI zones` i `… owner GUID … not found`.
- Reakcja na intruza przy bramie (Fix 915): kto reaguje w `ZS_ReactToZone` – porównać z PC.

## Rozmowy i zadania

- ~~Pierwszy przebieg `test story` na danych gry: liczby rozmów, gałęzie `side:*` / `end:*`, „GDZIE FABUŁA UTYKA”.~~ (story.txt 21.12: 3860 z 5291 rozmów, 504 zadania zakończone, jedna blokada [a] – Fix 1374)
- ~~Fix 1374, `test story`: w `story.txt` założenie `script: BS_Chronicles … used (Dargoth_Chronicles known): RunQuest PC_Hero_FindChumanas, SucceedQuest PC_Hero_FifthTemple`, brak blokady `c8, quest PC_Hero_FifthTemple`.~~ (story.txt 21.12 22:36: `script 1` we wszystkich gałęziach, blokad [a] 0, zadań ukończonych 506 zamiast 504)
- Zadania bez pliku `.quest` (`Innos_Power`): log `quests: referenced by infos, no quest file (…)`.
- Pojedynek z Toporkiem, uwolnienie niewolników i Kliffa jako testy scenariuszy – potrzebny zapis z tego miejsca fabuły.
- Fix 1569–1572 (menedżer zadań z `Game.dll`): w logu po zabiciu / powaleniu celu zadania linie
  `quest: gCQuestManager_PS::OnNPCKilled …` / `… OnNPCDefeated … counter - Success` i komunikat „Zadanie wypełnione” od
  razu (Defeat, arena, DriveAway, SpellCast); walka na arenie kończy się stanem Success (rozmowa nagrody otwarta); rozmowy
  oddania: `quest-core: info … OnDelivery …` (Kill / Arena: „nothing for this type”); przyprowadzenie postaci (BringNpc)
  – rozmowa oddania otwiera się do 20 m od celu, z postacią w drużynie; stary zapis z wygraną areną – linia
  `loaded game: Arena quests Won -> Success`. Odesłać też `story.txt` z `test story` (liczby zadań i rozmów vs 21.12).
- Fix 1573–1574 (zgłoszenie 24.12: brak raportu Javiera „Ardea wolna”): po wczytaniu gry linie `DIALOGS loaded game: …`
  i `dialogs.txt` – czy łańcuch z korzeniem `Hamlar/FILLER864` (`Gorn_ShowReddock` Success) jest w „UTRACONE ŁAŃCUCHY”.
  Nowa gra: wypytać Hamlara po uwolnieniu Ardei, iść z Gornem – w logu `entity FP_Reddock at …` (port znalazł cel)
  albo `entity FP_Reddock: not in …` (nie znalazł: rozmowa Gorna czeka na dojście, Fix 1573), na miejscu
  `quest-core: info … OnDelivery FollowNpc` dopiero w Reddock, potem rozmowa z Javierem (`FILLER938`). Bez rozmowy z
  Hamlarem strażnik powinien zgłosić stratę od razu po zakończeniu zadania Gorna (`DIALOGS watch: closed for good just
  now`) – porównać z PC, czy tam po dojściu z Gornem Hamlar nadal daje to zadanie.
- Fix 1575: po kilku rozmowach w mieście w `dialogs.txt` sekcja „NIE ODPALIŁY SIĘ W TEJ GRZE” i linie `DIALOGS talk` /
  `DIALOGS important` / `DIALOGS absent` – sprawdzić na PC kilka zgłoszonych: czy tam ta rozmowa jest w tym miejscu
  (miejsce z Folder to reguła zgadywana portu) i czy osoba sama zaczyna rozmowę. Czy buntownicy Ardei (sektor wyłączony)
  nie wychodzą już jako utraceni. (24.12, nowa gra, przed rozmowami: sekcja „OTWARTE, ALE OSOBY NIE MA” działa –
  osoby testowe twórców i `Ardea_Spawn_Point`, `G3_Object_Interact_Bed_06`; utraconych z Ardei brak; rozmów w świecie
  jeszcze nie było – reszta czeka)
- ~~Fix 1576–1580: `test story` od nowej gry i `test dialogs` na początku nowej gry. W `story.txt` w każdej gałęzi
  `testowe twórców, Test_Quests, pominięte: N` (ok. 490); nie ma już `Mannig_Men4Okara [d] … Running already` (skrót
  `sh/BPANKRATZ31792`); porównać liczby (rozmowy, zadania ukończone, „GDZIE FABUŁA UTYKA” [a]/[b]) z 24.12 – nowe blokady
  [a] to braki, które skróty twórców dotąd ukrywały. `dialogs.txt` na początku nowej gry: `UTRACONYCH 0`, brak Pyrana
  w utraconych; nagłówek `(Fix 1574-1578)`; w „OTWARTE, ALE OSOBY NIE MA” bez `Auftraggeber`, `Talkmaster`, `FidelCastro`,
  `sh`; przy `Ardea_Spawn_Point` / `G3_Object_Interact_Bed_06` „encja … jest w plikach świata” albo „ani encja”.~~
  – wynik 24.12 14:07: `pominięte: 397`, bez `Mannig_Men4Okara`, [a] 0 rozmów; `dialogs.txt`: `UTRACONYCH 0`,
  `niepewnych 0`, bez Pyrana i osób testowych, przy `Ardea_Spawn_Point` / `G3_Object_Interact_Bed_06` „ani encja”.
  Skutek uboczny: bez skrótu `sh/BPANKRATZ31836` droga Beliara straciła zakończenie gry (`zakończenie gry: NIE`) –
  Fix 1588.
- Fix 1588–1591: `test story` od nowej gry. `== god:Beliar …` w nagłówku `rozpoczynane na tej drodze: Innos_KillZuben`,
  linia `ZADANIA BOGA ukończone 4 z 4 … zakończenie gry: tak (PC_Hero/BPANKRATZ31835)`; w `god:Adanos` i `side:Reb` /
  `side:Nrd` w „CEL GAŁĘZI NIEOSIĄGNIĘTY” bez `Adanos_Gate/SKALVERAM3174`, `sh/KALVERAMX230/234/235`, `Wenzel/NEWM0020`,
  `Kliff/BPANKRATZ31306`, `Kent/BPANKRATZ31165` (zamiast nich `inne zakończenia zadań już ukończonych pominięte: N`);
  w „GDZIE FABUŁA UTYKA” (b) bez `Dismiss: Aila/Silvio/Orknarok/Cyrus in the party: nothing sets it` – w (c) jako
  `taken in by the hero's Join PC_Hero/SKALVERAM336`. `test dialogs`: przy `Ardea_Spawn_Point` albo „pojawia się dopiero
  przez Spawn w rozmowie …”, albo „ani Spawn w rozmowach” (wtedy w oryginale tak samo nie ma czego zapytać).
- Fix 1592: na nowej grze w logu `story: game events set outside the infos (N)` z N > 0 (wcześniej 0) – które zdarzenia
  i z jakich rzeczy; w `story.txt` w (b) mniej „nothing sets it (… no UseFunc of the cells read)”, w założeniach `event`.
- ~~Fix 1593–1594: naprawa rozmów na zapisie z Reddock~~ (naprawa usunięta w Fix 1600) – 24.12 15:40 (`dialogfix.txt`): odblokowana
  `Hamlar/FILLER864 [c19 Gorn_ShowReddock]`, wraca 4 z 4 rozmów łańcucha (FILLER936, FILLER937, FILLER939), zadanie
  `Hamlar_gotoReddock`, kopia gry zapisana, utraconych 6 → 2 (zostawione dwie pojedyncze: Riordian/FILLER408,
  Treslott/BPANKRATZ31769). W łańcuchu brak meldunku Javiera FILLER938 – Fix 1596. Dalej do sprawdzenia w grze niżej.
- ~~Fix 1596: `zakończenie zadania: Javier/FILLER938 …`~~ – 24.12 (log 6a693f1d): „po odblokowaniu osiągalna; osoba:
  Javier (reddock, 47 m)”. W grze Hamlar mimo otwartej FILLER864 („infos open yes”) odmawiał rozmowy: `LastPlayerCrime 2`
  (HasCrimeRefuse) od powalenia go w walce o Ardeę 23.12 (log 053229d1) – Fix 1597–1599. Brak Javiera w łańcuchu: przejście
  od tego stanu zakłada zabicie Javiera w `Kan_KillKingAndAllRebells` (c), więc jego rozmowa trafiła do „niepewnych”.
- ~~Fix 1598: „Naprawa rozmów” przebacza Hamlarowi~~ – Fix 1600: naprawa rozmów usunięta przed testem (prośba użytkownika).
- Fix 1599: na zapisie z Hamlarem `test dialogs` – w „OTWARTE, ALE OSOBA ODMAWIA ROZMOWY” Hamlar (atak, LastPlayerCrime 2),
  w logu `DIALOGS refuses Hamlar …`.
- ~~Fix 1597, 1601–1602: nowa gra, walka o Ardeę do samego końca, także za uciekającymi orkami. W logu po uwolnieniu wsi
  `raid: Ardea is free, but … still flees near it - its people stay the hero's friends of the raid` (od Fix 1686 tylko do
  pierwszego punktu ucieczki danego orka) i na końcu `raid: no
  raider fights or flees near Ardea any more`; przy ciosie obok Hamlara albo niewolnika żadnego `PC_Hero hits Hamlar` /
  `Slave_…`, za to (gdy ostrze otrze się o strefę broni kogoś postronnego) `the blade touches the WeaponTrigger only - not
  his foe, it passes (Fix 1602)`. Gdyby jednak kogoś powalił: `beaten by the hero during the raid on Ardea - no
  MemorizePlayerCrime`. Po walce Hamlar rozmawia, a jego FILLER864 jest do wzięcia przed końcem prowadzenia przez Gorna.
  Sprawdzić też, że orki dalej da się trafić tak jak wcześniej (żadnych „passes” przy orkach).~~ – Fix 1773: ciosy nie omijają już ludzi Ardei; zostało tylko
  niezapamiętywanie przewinień w czasie najazdu (Fix 1597): po walce Hamlar ma rozmawiać.
- Fix 1595: lista „Wczytaj grę” i „Zapisz grę”: najnowszy zapis na górze, szybkie zapisy wymieszane według daty, puste
  na końcu; wczytanie i usunięcie biorą ten zapis, który jest zaznaczony.
- ~~(Fix 1593–1594, plan pierwszego testu) Najpierw `fix dialogs
  check` (albo `test dialogs`: przy łańcuchu Hamlara linia „NAPRAWA ROZMÓW może ją odblokować”), potem przycisk „Naprawa
  rozmów”. W `dialogfix.txt` w „ODBLOKOWANE” `Hamlar/FILLER864 [c19 Gorn_ShowReddock]` z „wraca z nią … (Hamlar/FILLER936;
  Javier/FILLER938 …)” i zadaniem `Hamlar_gotoReddock`; w logu `DIALOGFIX`. W grze: Hamlar ma znów rozmowę, po niej
  zadanie `Hamlar_gotoReddock`, a Javier meldunek o uwolnieniu Ardei. Do sprawdzenia też: odblokowanie zostaje po
  zapisie i wczytaniu; `fix dialogs undo` je cofa; w „ZOSTAWIONE” nic, co na PC byłoby nadal dostępne (gdyby było –
  opis, które).~~ – wynik wyżej (24.12 15:40).
- Fix 1584–1586 (po zbudowaniu APK): pod ikoną „G3 Android”, w launcherze nagłówek „G3 Android” i nota o THQ Nordic;
  w menu „O projekcie” osiem wierszy mieści się na ekranie także przy największej „Skali interfejsu”, „Wróć” widoczne;
  APK zawiera licencje (Termux: `unzip -l Download/Gothic3.apk | grep licenses` – cztery pliki). Kafelek portu w
  launcherze OpenGothic-Android ma nazwę z tamtego repozytorium (nie zmieniana tutaj).
- Fix 1581–1582: w logu walki zamiast `at 2147483647 cm` prawdziwa odległość; linia `SetPartyLeader: unsupported member
  … (nazwa) or leader … (nazwa)` – kogo skrypt chciał przypisać (do ustalenia, który skrypt to robi).

## Interakcje i przedmioty

- Kuźnia (58) i posłanie (75): czy bohater ma je w `PS_Interact` – sprawdzić na PC.
- `BS_Chronicles`: czy port ma osoby i obiekty sektora `G3_Nordmar_01_Monastery_Chronicles_Story_01`.
- Postać przy obiekcie w pozie `gCNavOffset_PS`: czy nie „skacze” przy dojściu.
- Rozkład trofeów (`Trophy`) w `Game.dll` i premia `GetPlayerSkillDamageBonus` w 0x1002afc0.
- `DamageAmount` dotknięcia (`gCTouchDamage`, `Game.dll`) – nie sprawdzone.
- **[DLL]** `gCMagicBarrier_PS`, `OnResetPlayer`, `OnCheatDefeat`, `ZS_Land`, `OnExit_Gorn` – potrzebny raport `skan.py`.

## Statusy i magia

- Czasy efektów statusu (−5 życia/s zgadywane) i wiązanie `gCEffectCommandSpawnEntity` – potrzebny `Engine.dll`
  i `python tools/probki.py efekty …`.
- Telekineza i czary sprawdzone tylko w interpreterze (`x86check`), w grze nie.
- `ZS_Acrobat` (akcja 0x3c, nazwa ruchu nieodczytana) i efekt stanu 0x80 – sprawdzić na PC.

## Świat i grafika

- ~~Fix 1642 (brakujące znaki na mapie dziennika)~~ – zrzut 2.01.2027: znaki podwójne, poprawione w Fix 1802 (sprawdzenie na górze listy). Było: otworzyć „Zadania”, dotknąć Reddock
  i Okary, odesłać zrzut i log – linia `journal map: N of 25 places; g3.gui.res: …`: `… controls … by the numbers 0x4fb2.. of X`
  (położenia z pliku gry, X to nieznana dotąd nazwa atrybutu) albo `no view with the controls` z przykładami atrybutów (wtedy
  znaki stoją w środkach miast); `painted on the map` / `drawn:` / `not found:`. Porównać ze zrzutem mapy z PC.
- Fix 1643–1645 (ognik jak w `Union_Ognik.vdf`): kompiluje się, w grze nie sprawdzone. Kupić u Sebastiana, wypuścić, odesłać log
  (linie `wisp:`: `let out`, `found the item/the body … cm away`, `wisp took`, `wisp searched`, `put behind the hero … left: …`).
  Na oko z Gothic 2: wielkość i jasność kuli (przygaszenie pod HDR jest nasze; sprawdzić z Bloom/HDR), smuga w locie, gwiazda przy
  rzeczy, wysokość lotu, napisy z prawej (czy nie zachodzą na przyciski).

- Fix 1621–1624 (przebieg końcowy, kompiluje się, w grze nie sprawdzone): log `post effects: pictures` – czy
  `G3_Noisy_Urban.tga` (128x128), `G3_Color_LUT_HDR/LDR.tga` (256x16) i `G3_Masked_Urban.dds` (512..1024) wczytane;
  `post effects (Fix 1621): ...` – które etapy działają i ile przebiegów; `ge3.ini: post effects` – wartości DOF/bloom/szumu
  i presety gracza. Na oko porównać z PC (Winlator): bloom przy jasnym niebie i ogniu, rozmycie dali (DOFStart 2000 cm z
  ge3.ini gracza), ziarno w ciemnych miejscach, ramka feedbacku przy małym życiu i truciźnie (czerwona/zielona, rozmycie
  ku środkowi). Wydajność: test „Testy i logi” z włączonymi i wyłączonymi efektami (5–7 przebiegów pełnoekranowych
  na Adreno). Czy na PC niebo jest rozmyte przez głębię ostrości.
- Fix 1624: próg feedbacku = `Render.FeedbackHPThreshold` + 1/(maks. życia/100)³ – przy 200 życia ramka od ok. 33 %;
  porównać z PC, od ilu punktów życia pojawia się ramka.

- Fix 1635–1636 (ślizg po zboczu, kompiluje się, w grze nie sprawdzone): w logu `hero movement … SteepGroundAngleMin …
  Max … GroundSlopeTransInertia …` i `hero slide motions: … facing down (Begin) N, facing up (End) N` (obie liczby ≥ 0).
  Pod górę bohater zwalnia od 20°, a przy ok. 47° i więcej zjeżdża; biegiem w dół ślizg od ok. 40°. Linie `ZS_Slide: ground
  … -> motion Slide_…`, `SetEffectsByMode (0x100e7c50, Fix 1635): 12 slide … N emitters`, `ZS_Slide: ends after … s, … cm …`
  z przyczyną. Czy nie zwalnia za bardzo na schodach i nie ślizga się na kamieniach; porównać z PC prędkość zjazdu.
- Fix 1637–1638 (efekty, broń o świat, kompiluje się, w grze nie sprawdzone): `fx: effects of a weapon on the level …`
  (lista nazw – odesłać), `fx: template … (no vfx in its name, Fix 1637)`, cios w ścianę i w ziemię: `OnItemTouchesLevel: the
  blade of PC_Hero (…, material N …) touched the level (material M …) -> eff_col_weaponhitslevel_…`; iskry albo pył i dźwięk.
- Fix 1635–1636 (ślizg), wynik z logu a2072f08: ruchy `slide_begin`/`slide_end` znalezione, ale bohater ani razu nie
  wszedł w ślizg (brak linii `ZS_Slide`) – trzeba zejść po stromym zboczu.
- Log a2072f08 przejrzany w całości (Fix 1640–1641): poza zamknięciem gry nic groźnego; najdłuższa klatka 1185 ms tuż po
  wczytaniu, potem 41–44 kl./s, pamięć 638 MB (szczyt 799 MB). Pełzacz: `xnav … goal not reached` przy drodze do bohatera
  na skałach (droga liczona drugi raz bez przeszkód) – do wyjaśnienia, czy trafia do bohatera.
- ~~Zamknięcie gry w walce z pełzaczem w kopalni Reddock (log a2072f08, `bladeTouchesLevel`)~~ – Fix 1640; do sprawdzenia
  w grze: ciosy w ściany, skrzynie i belki w kopalni, bez zamknięcia gry.
- Fix 1637–1638, wynik z logu a2072f08: ~~lista nazw~~ – `g3.efm` ma metal i wood na water, stone, earth, wood; cios mieczem
  w glinę dał `metal_earth_01` z dwoma szablonami cząsteczek. Czy pył widać na ekranie – czeka na gracza.
- Fix 1639, wynik z logu a2072f08: wyciągnięcie i schowanie z paska (`quick slot 1`) uruchamia `eff_ani_fight_draw_1hsword_01` i `undraw`
- Fix 1639 (dźwięk broni, kompiluje się, w grze nie sprawdzone): wyciąganie i chowanie z paska szybkiego wyboru słychać tak
  jak z przycisku, pojedynczo; w logu `fx: effect eff_ani_fight_draw_… / undraw_…`.
- Fix 1632–1634 (mewy, ślady efektów, broń o świat, kompiluje się; gracz: efektów ślizgu i broni o przeszkodę nie widać –
  poprawki Fix 1635–1638):
  - mew nie słychać; w logu raz `sound …seagull…: silenced on the player's wish (seagulls, Fix 1632)` albo
    `fx sound: … silenced …`;
  - ~~`fx: the other templates indexed for the marks of the effects (eCDecal_PS): N GUIDs in M ms on a thread (Fix 1633)`~~
    (Fix 1637: indeks usunięty, bierze go `templateFileOf`);
  - przy ślizgu po zboczu, krwi, ciosie w ścianę: `fx: template NAZWA: decal OBRAZ, size …, picture … (Fix 1633)` i
    w linii efektu `mark NAZWA` (albo `(no surface in its box)`); szablony bez śladu: `neither particles nor a mark …
    its properties [...]` – odesłać te linie (czego jeszcze port nie czyta). Na ekranie: ślad ślizgu na ziemi, plama krwi,
    rysa na ścianie, znikają po czasie szablonu;
  - cios w ścianę albo ziemię: `OnItemTouchesLevel: the blade of … touched the level (material N) ->
    eff_col_weaponhitslevel_… (Script_Game.dll 0x100b5c20, Fix 1634 …)`, iskry/pył i dźwięk; czy na PC broń też iskrzy
    przy ciosie w ziemię ~~i czy pojedynczo na cios~~ (Fix 1638: kilka zetknięć na cios, log z PC);
  - wydajność: brak przycięcia klatek przy wielu śladach (64 najwięcej).
- Fix 1631 (materiał podłoża, głośność efektów, kompiluje się, w grze nie sprawdzone): kroki bohatera słychać w Reddock;
  w logu raz `steps: floor material 8 (clay) -> 5 Earth (… 0x100eb030 …; Fix 1631)` i linie `fx sound: … - Volume …,
  MinDistance …, MaxDistance …, N cm from the camera: volume …` (głośność kroków); mniej `sounds: 32 effect voices busy`.
  Porównać z PC, czy dalekie dźwięki (kury, mewy) nie są za głośne.
- Fix 1629–1630 (kroki, bandyci, kompiluje się, w grze nie sprawdzone):
  - kroki bohatera pojedyncze (nie dublowane), ~~na skórze i glinie cisza jak w grze~~ (Fix 1631: błąd – gra daje tam
    Earth);
    stworzenia (dzik, wilk, pełzacz) słychać przy chodzie; lądowanie po skoku: `hero landed after … EFF_Step_Human_Land_…
    started` (albo `not in g3.efm`);
  - bandyci: przy towarzyszu `… a companion of the hero, but GetOutlawAttitude 4 … (Fix 1630)`; bandyci atakują mieszkańców
    i orków (`perception: X ZS_Attack towards Y (AssessTarget, AttackReason 12 …)`) i dobijają leżących
    (`ZS_Attack_FinishingAttack`); mieszkańcy tak samo wobec bandytów. Wymaga `Script_Game.dll` w folderze gry.
- Fix 1628 (pula dźwięków efektów; ~~wyciąganie i chowanie broni z przycisku~~ – słychać, z paska nie: Fix 1639): dźwięk wyciągania i chowania broni znowu
  słychać, także w obozie pełnym ludzi; log `sounds: 12 effect voices busy - the quietest one cut for … / dropped …`
  (które dźwięki przepadają) i co 30 s suma; `fx sound: … beyond its MaxDistance` – dźwięki poza zasięgiem kamery.
  Czy obcięcie cichego dźwięku nie trzeszczy.
- Fix 1617–1620 (dźwięk i niebo, kompiluje się, w grze nie sprawdzone): log `frame effect (UpdateFrameEffects 0x1002eff0,
  Fix 1617)` – które ruchy mają efekty klatek i czy grają (jedzenie, picie, kowadło, piła, stęknięcia); czy nic nie gra
  podwójnie; `SetEffectsByMode (0x100e7c50, Fix 1618)` przy wejściu do wody – fale widoczne przy bohaterze; muzyka menu
  głównego (`music: the main menu by the sequencer`); niebo – linia `weather:` z `CloudColor`/`CloudThickness` i wygląd
  chmur przy różnej pogodzie (porównać z PC).

- Jasność Reddock (jaskinia) po strefach pogody (Fix 546) – porównać z PC.
- Encja opadów `eCPrecipitation_PS`: gdy log mówi `weather: precipitation entity not found`, lista
  `python probki.py swiat "\.wrldat$" "\.wrldatasc$"`.
- Kolory i zasięgi świateł i pochodni (`EffectPhase`, `Period`, `SpecularColor`, `CastShadows`) – logi szablonów i PC.
- Który strumień koloru siatki to `vCol1` (światło wypalone).
- Rośliny w dwóch przebiegach (Fix 1267): test wydajności „Trawa: pełna / brak”, na oko dziury lub migotanie.
- Drzewa: co usuwa dalekie drzewa – log `tree LoD …`, `profile: draw_binds … too_small=` (czy 9002/9003 to odległości).
- `NoMip=true` w `imagequality.ini`: czy `Min` przycina też takie obrazy.
- Kolizja w miastach do 900 tys. trójkątów: czy promień jej budowy nie jest za duży (log `collision_tris`).

## Interpreter DLL

- ~~Fix 1531–1532~~ (usunięte z gry w Fix 1568, test nieaktualny): szybszy interpreter, zachowanie bez zmian (raport `x86check` taki sam jak przed). W logu `profile: slow part` mniej czasu skryptów; brakujące funkcje silnika w liniach skryptów jak dotąd.
- ~~Fix 1533~~ (usunięte z gry w Fix 1568, test nieaktualny): efekty ze skryptów – linie `scriptfx:` (czary: `MagicSoulTravel`, bariera magiczna, `ReturnToBody`). Sprawdzić, czy efekt nie pokazuje się podwójnie (efekt portu i efekt skryptu) i czy znika (`StopEffect` / `StopRuntimeEffect`). Linia `scriptfx: StartEffect … no place` to miejsce odrzucone (zero albo dalej niż 100 m).
- ~~Fix 1534~~ (usunięte z gry w Fix 1568, test nieaktualny): konsola `dll AssessTalk Hamlar` (na sucho) i `dll ZS_Smith Keldron` (pierwszy krok stanu): wynik, `zmienia:`, `bez funkcji silnika`; linia `dll: … (Fix 1534)`. Czas na telefonie (µs) do porównania z kontenerem (AssessTalk ok. 17 µs).
- ~~Fix 1535~~ (usunięte z gry w Fix 1568, test nieaktualny): `prop hero`, `prop Hamlar crime`, potem `prop Hamlar LastPlayerCrime 0` – czy Hamlar potem rozmawia; linie `prop: … (Fix 1535)`.
- ~~Fix 1536~~ (usunięte z gry w Fix 1568, test nieaktualny): przeszukać ciało (`Ransacked`), zapisać, wczytać – w logu `values the scripts wrote on people restored from the save … (Fix 1536)`, a ciało dalej przeszukane według skryptów.
- ~~Fix 1537–1548~~ (usunięte z gry w Fix 1568, test nieaktualny) (jednostka skryptów w cieniu): podejść w Vengardzie albo Ardei do ludzi w rutynie i pobyć 1–2 min. W logu linie `shadow:`:
  - `state ZS_…` / `task …`: czy stany z DLL pasują do tego, co postać robi w porcie (kowal: `ZS_Smith_Anvil`, strażnik: `ZS_Guard_Loop`, śpiący: `ZS_Sleep_Bed` / `ZS_Sleep_Loop`);
  - `plays Hero_… -> <plik> (N ms…)` albo `plays …: no such motion in the game's files`: czy ruchy ze skryptów mają pliki w grze;
  - `ContinueRoutine set no task`, `no unit: its state …`, `not ours yet`, `the goal of the walk … (the longest wait, ours)`, `lines of the units not written` – rzeczy do poprawy;
  - co minutę `shadow: N units …, x86 instructions, ms`: koszt na telefonie (w kontenerze 0,03–0,09 s procesora na minutę gry jednej postaci);
  - w podsumowaniu stos każdej jednostki: czy nie rośnie bez końca (poza łańcuchem `_AI_LoopAction`, który zwija się po czasie komendy).
- ~~Fix 1540~~ (usunięte z gry w Fix 1568, test nieaktualny): konsola `shadow` (lista jednostek), `shadow Keldron` (stan, stos, czasy, co czeka), `shadow off` / `shadow on`.
- ~~Fix 1544~~ (usunięte z gry w Fix 1568, test nieaktualny): konsola `shadow live on` przy kowalu / strażniku / śpiącym: czy ruch ze skryptu (np. `Anvil_Loop`) wygląda dobrze na postaci, nie skacze między ruchem portu a ruchem skryptu, nie zostaje po odejściu (`shadow live off` wraca do ruchów portu). Linia `shadow live: 300 motions…` – osiągnięty limit plików.
- ~~Fix 1545~~ (usunięte z gry w Fix 1568, test nieaktualny): `dll ContinueRoutine Keldron` – dochodzi do końca (wcześniej zatrzymany przez `abort`). Na sucho poza jednostką zadania nie ustawia (lista `GetMembers(true)` bez samej postaci, Fix 1546 tylko w jednostce).
- ~~Fix 1549–1550~~ (usunięte z gry w Fix 1568, test nieaktualny) (przedmioty w rękach, przełącznik): w „Testy i logi” sprawdzić „Interpreter DLL (postacie)” (domyślnie „animacje i przedmioty”; po wczytaniu DLL w logu `dll units: the shadow and the motions and items …`). Przy ludziach w rutynie (`ZS_HangAround`, kowal, ognisko) w logu:
  - `shadow: … holds left X (…), right Y (… Fix 1549)`: przedmiot w ręce ze skryptów (np. `It_FakeBread`, `It_FakeCup_Clay`, młot kowala);
  - `plays Hero_Stand_None_Bread_P0_HoldRight_Begin…` / `…_Use_Begin…` z plikiem gry (wcześniej brak plików dla `None_None`);
  - `tools: … (its scripts, Fix 1549)`: przedmiot widoczny w ręce postaci – czy w tej ręce, co trzeba, i czy znika po `HoldRight_End`;
  - czy ruch i przedmiot nie migają, gdy postać zaczyna iść (wtedy wraca ruch portu);
  - „cień (tylko log)” – postacie jak przed Fix 1544, log `shadow:` nadal; „wyłączony” – brak linii `shadow:` i koszt w podsumowaniu 0.
- ~~Fix 1553~~ (usunięte z gry w Fix 1568, test nieaktualny) (przełącznik obejmuje całą nową pracę z DLL): z „Interpreter DLL” wyłączonym rzucić czar albo zrobić coś, co w logu dawało `scriptfx: …` – teraz `the option Interpreter DLL is off - not started (Fix 1553)`; wyłączenie w trakcie gry: `scriptfx: N effects of the scripts on entities stopped (the option Interpreter DLL off …)`; konsola `dll AssessTalk hero <postać> live` – „tylko na sucho”, `prop hero <właściwość> <wartość>` – „tylko odczyt”. Percepcja, straże i przestępstwa działają jak przy włączonym.
- ~~Fix 1551–1552~~ (usunięte z gry w Fix 1568, test nieaktualny) (walka ze skryptów, przełącznik wł./wył.): w „Testy i logi” „Interpreter DLL” (od Fix 1553 ta nazwa) ma tylko „wyłączony” / „włączony”; po wczytaniu DLL `dll units: on: … and their fight (…, Fix 1552)`. Walka wręcz z człowiekiem (np. strażnik, bandyta), w logu:
  - `dll fight: X driven by its scripts: ZS_Attack in its unit (Fix 1551)` przy wejściu w walkę;
  - `shadow: X fights: Attack / PowerAttack / QuickAttackL / Parade … the port's fighter carries it out` i `fight: X ZS_Attack of its scripts: action N started` – czy ciosy idą, czy nie za często / za rzadko w porównaniu z PC (nagranie z Winlatora);
  - `the port: its fighter's move N over` po każdym ciosie; `not over in the port after 5 s` – ruch nie wystartował (do poprawy);
  - `goes to … goal kind 7/8/2/3/4 … the port's fight walks it` – kroki w bok i do tyłu; `at the ring of its foe` przy dojściu;
  - `CanHit: no fight of the port`, `no longer driven by its scripts`, `its unit faulted` – rzeczy do poprawy;
  - czy NPC nie stoi bezczynnie (zasada „nikt nie stoi”), czy zasłona nie wisi bez końca; z wyłączonym przełącznikiem walka jak przed Fix 1551.

- Wiązania `GUI2::GetActivePage` / `IsAnyPageOpen` (Fix 947) – zrobione, nie sprawdzone z DLL.
- Inna wersja `Script_Game.dll` niż oryginalna: adresy funkcji – log `scriptdll: …`.
- Fix 1411: bandyci po powaleniu bohatera dobijają go (log `GetOutlawAttitude 4 … (Fix 1411)` i `the hero is killed`); zwykli mieszkańcy / świadkowie bójki nadal tylko powalają (`test calm`); powalenie trucizną bez przycięcia klatki.
- Fix 1412: podniesienie miecza w trakcie walki (po powaleniu) – bohater potem chodzi; w logu `hero take: cut by the fight's motion` zamiast stałego `busy 1`.
- Fix 1413: cios bandyty w ostatnie życie bohatera zabija od razu (log `IsDeadlyDamage … GetOutlawAttitude 4 … (Fix 1413)`), bez powalenia.
- Log PC 22.12 (do porównania z portem w tym samym miejscu): krwiopijca – `PowerAttack` 34, `Attack` 17, `EnableStatusEffects` (trucizna) po pierwszym ciosie, bohater w `ZS_Stumble` (port: 26 i „knocked to sitting”) – sprawdzić rodzaj reakcji przy `PowerAttack` krwiopijcy; skrzynia przy właścicielu (`FreeSlave_Normal_05`): `AttackReason` 5, okrzyk `HandsOff`, potem `ZS_Attack_WaitForFlee`; kradzież z rozmowy u `RebTrader_01`: `AttackReason` 4, `DirtyThief`; skrzynia w Vengardzie bez świadka – tylko `SetCrimeCount` miasta, później strażnik `Vangard_KingsGuard_02` po rozmowie: `KnownPlayerCrime` 3, `AttackReason` 4, `DirtyThief`. Prośba: log portu z tych samych miejsc.
- Fix 1414: Vengard – po minięciu strażnika bramy nikt nie reaguje jak na intruza (log `intruder: vangard: no AI zone … (Fix 1414)`); Faring/Montera nadal jak dotąd.
- Fix 1415: Geldern – przy wejściu przez bramę strażnik zaczyna rozmowę odmowy (log `guard Orc_Geldern_Guard_01: the hero on the outer side … (Fix 1415)`, potem `starts refusal dialogue`); wyjście z miasta tą bramą bez zatrzymania.
- Fix 1416: Vengard – Keldron przy kowadle (nie w nim), drwal przy koźle piłuje kłodę, piekący przy ognisku trzyma mięso nad ogniem; w logu `its object loaded, set to its pose of use` i `roasting: … (Fix 1330/1416)`.
- Fix 1417: Geldern – po minięciu drugiego ostrzeżenia `intruder: geldern: … people start ZS_ReactToZone`, bez natychmiastowego `the hero left the town's zone`; Grok/orkowie reagują.
- Fix 1418: iskry kowala i wióry spod piły przy narzędziu, opadają (w logu szablonów `acceleration`, `collision`; gdy przyspieszenie 0 – sprawdzić z PC).
- Fix 1419: przyjść do Vengardu z daleka – Keldron i drwal przy obiektach (log `its object loaded, set to its pose of use`).
- Fix 1420: iskry przy obuchu młota na kowadle, wióry przy zębach piły na kłodzie (log `at the tool's lowest vertex`; gdy `middle (no vertices kept)` – model narzędzia bez wierzchołków w pamięci).
- Fix 1421: iskry na kowadle pod młotem, wióry przy pile na kłodzie (log `work effect (Fix 1418/1420/1421)`: wysokość 40–170 cm, odległość przed postacią).
- Fix 1422: iskry na wierzchu kowadła, wióry na kłodzie przed drwalem (log `work effect (Fix 1422): … cm over its feet, … cm from it`).
- Fix 1423: iskry i wióry na kowadle/kłodzie (log `work effect (Fix 1423)`, linie szablonów `…sparks_01.tple` / `…shavings_01.tple` z `start offset`; przy `no offset in the template` miejsce z Fix 1422); zagadani kowal i drwal pracują dalej zwróceni do obiektu.
- ~~Fix 1424: zagadać Keldrona, drwala, Sebastiana przy pulpicie – ruch wyjścia, rozmowa twarzą do bohatera, po rozmowie powrót do czynności z ruchem wejścia.~~ działa (użytkownik 22.12)
- ~~Fix 1425: zagadać Sebastiana przy pulpicie – kończy czytanie (ruch od tyłu), potem odwraca się; po rozmowie podchodzi do pulpitu z ruchem wejścia. Kowal/drwal: widoczny ruch wyjścia przed rozmową.~~ działa (użytkownik 22.12)
- ~~Fix 1426: podejść do skrzyni Sebastiana, gdy czyta – kończy czytanie, potem się odwraca i ostrzega; po reakcji wraca do pulpitu.~~ działa po Fix 1433 (użytkownik 22.12)
- ~~Fix 1427: ekran wczytywania z arkuszem `g3_hud_slides_39` (Quest Pack) – obrazek bez paska u góry~~ – arkusze `_40`/`_41` dobrze, `_43` źle (obrazki bez czarnego paska), poprawka Fix 1441.
- Fix 1428: podejść do kotła (np. w Ben Sala) i odesłać log – linia `material graph g3_objects_interact_cauldron_01_a.xshmat` z drzewem SelfIllumination.
- Fix 1429: kocioł, złoto, posągi – połysk odbicia; w logu `SelfIllumination the reflection: cube {…}` (jaki plik ma próbnik sześcienny).
- ~~Fix 1430: Sebastian przy pulpicie (nie w środku); przy skrzyni Sebastian kończy czytanie i po reakcji wraca z ruchem wejścia; strażnicy bez „resetu”.~~ działa po Fix 1433 (użytkownik 22.12)
- ~~Fix 1431: stać przy skrzyni Sebastiana / Marla – obserwujący patrzą stale, bez obracania się w kółko; po odejściu wracają do czynności.~~ działa po Fix 1433 (użytkownik 22.12)
- Fix 1432: kocioł / złoto – odbicie z `G3_Misc_Cubemap_01`; w logu linie `env cube …` (układ, średni kolor); czy odbicie nie jest odwrócone (góra/dół, lewo/prawo) względem PC.
- ~~Fix 1433: przy skrzyni Sebastian kończy czytanie i patrzy na bohatera bez „czytania w powietrzu”; strażnicy patrzą cały czas~~ działa (użytkownik 22.12); nadal: w logu `draw: g3_objects_interact_cauldron_01_a … (Fix 1433)` – tryb odbicia kotła; zrzut kotła z PC do porównania.
- Fix 1434: kocioł – wywar zasłania chochlę, nie wystaje poza ścianę; czy wysokość dobra (linia `cauldron …: the soup [ours] at …`).
- Fix 1435: kolor wywaru zbliżony do G2 NB (zgaszony szarozielony), bąbelki gładkie.
- Fix 1436: dwa miecze – szybkie stuknięcia dają zwykłe ciosy na zmianę (`Attack P0>p1`, potem `P1>p0`), nie „świder”; cios mocy dopiero przy przytrzymaniu. W logu linie `attack key let go after N ms` i `attack key during the blow`.
- Fix 1437: puszczenie przycisku w ciosie mocy (do 0,2 s zwykły cios, do 0,5 s `SimpleWhirl`), puszczenie w `PierceAttack` do 0,7 s – `QuickAttack`; linie `attack key let go N ms into …`.
- Fix 1438: dwa miecze, szybkie stuknięcia – cios mocy za każdym razem; jedna broń bez zmian.
- Fix 1439: dwa miecze – szybkie stuknięcia (ok. 6/s) świder bez przerw, wolne (ok. 2/s) ciosy na zmianę; linie `two 1H: a quick tap (N ms after the last)`.
- Fix 1440: dwa miecze, szybkie stuknięcia – świder zawsze w tę samą stronę (`P0_PowerAttack_*_R`), także po zwykłym ciosie; linia `the twirl of quick taps from P0`.
- Fix 1441: ekran wczytywania z arkuszem `g3_hud_slides_43` – jeden obrazek w ramce, bez fragmentu następnego; w logu `g3_hud_slides_43 … 3 x 2 runs … (1 parted …)`.
- Fix 1646 (log 31.12: `Reddock_Orc_Warrior_02 stood 62 cm in the air … put on the floor` – działa; zostaje obejrzenie pomostów i wież): ork ze zrzutu (obóz z ławką i ogniskiem) i inni stoją na ziemi. Log: `ground: <kto> stood N cm in the air at X,Z (<stan>): put on the floor`; `fell N cm to the floor` – ktoś spadł w trakcie gry. Czy nikt nie zapada się pod pomost, wieżę, schody albo most (wtedy przysłać linie `ground:` i zrzut).
- Fix 1647: zapisać grę obok rannego albo ściganego i wczytać: to samo miejsce, życie i nastawienie. Log: `save: N of M people and creatures changed …`, `load: N of N saved people and creatures back at their place …`. Czy zapis nie przycina gry (plik większy o kilkadziesiąt–kilkaset KB). Stary zapis wczytuje się jak dotąd.
- Fix 1648: trawa rozchyla się pod bohaterem i NPC, za biegnącym prostuje się z kołysaniem; log `grass: gives way …`. Czy liczba klatek w gęstej trawie nie spadła (wyłącznik w Opcje → Grafika) i czy kępy nie migoczą.
- ~~Fix 1649: Kliff (Reddock) po „Idziesz ze mną do Reddock” – w menu ma być osobna pozycja zaproszenia; po niej wstaje i idzie za bohaterem. Log: `party: Kliff … SlaveryEnabled 1 … SlaveJoin … shown`, `info … c29: JoinPlayerSlavery Kliff: … follows the hero`, `bring Kliff_BringHimToJavierJavier: Kliff follow 1`. Przy Javierze rozmowa oddania, potem Kliff zostaje w Reddock. Z logu: `dialogues: the infos of PC_Hero: …` – które rozmowy bohatera port jeszcze pomija.~~ – pójście za bohaterem potwierdzone nagraniem 31.12; oddanie Javierowi jeszcze nie sprawdzone.
- Fix 1650: towarzyszowi powiedzieć „poczekaj” – stoi; zapis i wczytanie – dalej czeka; „chodź ze mną” – znowu idzie. Log: `info … c34: WaitPlayerParty …`.
- Fix 1651: Copper i Joey (Reddock) przed pierwszą walką mają jedno wyzwanie; po przegranej – powtórkę.
- Fix 1652: po pytaniu z odpowiedziami widać tylko odpowiedzi, potem wraca główne menu; nauczyciele: menu nauki, „Wstecz”; strażnik z pretensjami: przekup, wymówka, prowokacja. Gdy dwie opcje nadal są takie same – linia `talk: choices of … that read the same` mówi, które to rozmowy (mogą być takie w samej grze).
- Fix 1653: chód mieszkańców, orków i zwierząt – stopy nie ślizgają się, bez szarpnięć przy zmianie chodu i biegu, także w walce (podchodzenie, cofanie, bok). Log: `gait (Game.dll 0x100dae20 …): … walk N cm/s … run N cm/s`: jeśli prędkość 0, nazwa pliku jej nie ma. Czy ktoś nie utyka częściej (zwalnianie przy zawracaniu jest nasze).
- Fix 1654: Kliff biegnie za bohaterem, wyhamowuje parę metrów za nim i nie zmienia co chwilę kroku; rusza najpóźniej po sekundzie.
- Fix 1655: powalony (np. Topork, arena) leży 30 s (arena 20 s) i raz wstaje, bez drugiego upadku. Log: `gets up after ZS_Unconscious`, `starts standing up (…_Stand_Begin)`, `stands again (Fix 1655)`.
- ~~Fix 1656: po brodzeniu mokre nogi, po pływaniu cały bohater; schnie około 90 s. Czy kolor i połysk wyglądają dobrze w dzień i w nocy, czy linia nie migocze. Log: `wet (ours, Fix 1656): the hero wet up to N cm / wet all over / is dry again`.~~ – działa, ale świecił na niebiesko: poprawione w Fix 1661.
- ~~Fix 1657: pływanie wyraźnie szybsze (jak bieg), ruch szybkiego pływania, w bok i na skos bohater obraca się w stronę płynięcia; głowa nad wodą. Log: `hero water: swim (mode 7) … feet 155 cm under … speed 400 cm/s`.~~ – animacje w wodzie działają (potwierdzone 31.12).
- ~~Fix 1658: ślady na piasku za bohaterem, ludźmi i orkami (zatoka ze zrzutu 31.12, Varant). Czy leżą pod stopami, nie migoczą, nie są za ciemne w nocy. Log: `footprint (ours, Fix 1658): … in the sand at …`, `collision: … sand N` (N = 0 na piasku: nazwa materiału nieznana – podać miejsce); `footprint: … leaves a mark of its own` – gra ma tu własny ślad.~~ – ślady na piasku działają (potwierdzone 31.12).
- Fix 1659: ślady na śniegu w Nordmarze – widoczne, nie za ciemne w dzień i nie świecą w nocy. Log: `collision: … snow N`, `footprint (ours, Fix 1658): … in the snow`.
- Fix 1660: ślady stworzeń (wilk, dzik, jeleń, ścierwojad, pełzacz, troll…) – leżą pod nogami, rozmiar i kierunek palców pasują, także w biegu. Log: `footprint: the feet of <gatunek> …` (kości i rozmiary; `none` = nie znaleziono stóp), `the feet come down at …%`, `footprint (ours, Fix 1660): …`.
- ~~Fix 1661: po wyjściu z wody bez niebieskiej obwódki i plastikowych błysków, mokre widoczne jako ciemniejsze; w dzień, w cieniu i w nocy.~~ – niebieskiej obwódki brak, ale efektu nie było widać (31.12): Fix 1664.
- ~~Fix 1664: mokre ubranie widać z kamery w grze (ciemniejsze, miękki połysk), bez niebieskiej obwódki i plastikowych plam, nie świeci w nocy.~~ – za słabe (31.12): Fix 1665.
- ~~Fix 1665: mokry bohater jak w pierwszej wersji (odbicia widoczne), ale obwódka mniej niebieska; także w nocy.~~ – przyjęte przez użytkownika na razie (31.12), ewentualna zmiana później.
- Fix 1662–1663: runa teleportu na pasku: „Na pasek” w torbie, ikona w miejscu paska, dotknięcie bierze ją do ręki (także z bronią w ręce), drugie chowa, przycisk ataku teleportuje. Log: `quick slot: It_Teleport_… -> slot N`, `quick slot N: … -> PS_Magic: in the hand, cast with the attack button`.
- Fix 1666: log `bodies: … Movement shape of … -> radius …, front …` – czy kształty z szablonów się czytają (nie `no Movement shape read` / `shapes not understood`; wtedy linia pokazuje liczby do ustalenia układu). Zębacz, wilk, dzik, ścierwojad i większe: nie wchodzą łbem w bohatera, stają przed nim, nadal trafiają (`fight: … hits`), nie blokują się na siebie nawzajem; walka ludzi i orków z bliska bez zmian.
- Fix 1667: przy ugryzieniu i skoku stworzenie cofa się płynnie, bez drgania i ślizgania; log `bodies: … cm in the hero … it goes back`.
- Fix 1668: ostrza bohatera, ludzi i orków (1H, 2H, halabarda) suną przed ciałem, nie przez nie; ręka i łokieć nie wykręcają się; trafienia dalej się liczą; log `blade stop: … held out of …` (ile cofnięte, ile zabrakło).
- Fix 1669: dwie bronie 1H – lewe ostrze sunie przed ciałem jak prawe, lewa ręka się nie wykręca, trafienia lewą się liczą; log `blade stop: the hero's left arm …`.
- Fix 1670: stworzenia przy murach, skałach, w jaskiniach i przy płotach – pysk i ogon nie wchodzą w ścianę, bez drgania i bez utykania (szczególnie wąskie przejścia i jaskinie, świnie i krowy w zagrodach); log `bodies: … its snout … in a wall … moved off …`, przy `no room to move off` podać miejsce.
- ~~Fix 1671: wodospad – biała, płynąca w dół woda zamiast niebieskiej płachty, w nocy nie świeci, nie da się w nim „pływać”; lilie wodne widać jak rośliny. Log: `waterfall material g3_myrtana_water_falls_01_a… graph …` (czy jest ruchoma warstwa).~~ Test użytkownika: biała ściana – poprawione w Fix 1674.
- ~~Fix 1674: wodospad – płynące, przezroczyste smugi, skała za nim widoczna. Log: `waterfall material … graph 15 elements …` i `waterfall mesh … vertex colour alpha …` (zakres alfy od 0 do 1; gdy `none`, brzegi będą ostre).~~ Test użytkownika (nagranie): wodospad płynie, skała za nim widoczna.
- ~~Fix 1672: log `water material … eCShaderWater: FresnelConstant …; StaticBump …; FlowingBump …` dla rzeki i morza – czy obie mapy mają `kind 1` albo `2` i ruch różny od 0; staw ma być wyraźnie wodą (odbicie nieba, ruch), dno widać przy brzegu.~~ Test użytkownika: jezioro działa, ale z czarną plamą cienia wieży – Fix 1675.
- ~~Fix 1675: jeziora i rzeki – brak cienia na tafli, miękki brzeg, ruch fal, prąd rzeki w dobrą stronę. Log: `water material … eCShaderWater …; pictures: …(DXT5)` (cztery obrazy, żaden `MISSING`), `water mesh … two sets of uv, vertex colour alpha …`, `water bump map … % over 0.2` (gdy duży, woda może być za biała).~~ Test użytkownika: bez cienia, ale z płatami siatki głębi i kreskami na morzu – Fix 1676, 1677.
- ~~Fix 1676: plaża i wodospad bez płatów; nogi i trawa pod wodą bez bieli. Log: `depth pass only: …`, `entity … RenderingEnabled 0 …` (co gra trzyma wyłączone).~~ Test użytkownika (1.01.2027): płatów nie ma, trawa dobra, siatki głębi w logu; nogi nadal białe – Fix 1678.
- ~~Fix 1677: morze z bliska i z góry bez długich linii. Log: `water mesh … a picture N x N cm` dla `ocean` i `river`.~~ Test użytkownika: przyjęte; zostały krótkie, słabsze kreski (`Future.md`).
- Fix 1678: nogi w stawie ciemne pod taflą, bez bieli i pasków; po wyjściu z wody połysk jak dotąd; pływanie i NPC w wodzie.
- ~~Fix 1679: jasne grzbiety na morzu biegną wzdłuż brzegu i toczą się do plaży (nie od niej); otwarte morze bez nich, z miękkimi plamami. Czy nie są za jasne w porównaniu z PC.~~ Test użytkownika (1.01.2027): morze przyjęte („fajnie”); piana do poprawy – Fix 1682.
- Fix 1680: brodząc w stawie i płynąc widać kręgi na tafli wokół bohatera (nie w powietrzu); deszcz, dym i ogień na tle wody widoczne, nie prześwitują przez skały, domy ani bohatera; mgiełka przy wodospadzie nie ucina się ostro. Log: `SetEffectsByMode … emitters on the water surface`.
- Fix 1681: skok z pomostu do głębokiej wody, skok do płytkiej, wbiegnięcie i bieg płycizną – krople, piana, kręgi; w nocy krople nie świecą; liczba klatek. Log: `water splash (Fix 1681…)`, potem `water splash: dive / body / step at … (przyczyna), light …`.
- Fix 1683: powalić kogoś w płytkiej wodzie (jeden plusk, nie kilka), zwierzę biegnące płycizną, strzał z łuku w wodę, broń wypadająca z ręki nad wodą; brodzący i stojący nie chlapią sami. Log: `water splash: body at … (…'s body goes into the water at N cm/s), x skala`, `OnItemTouchesLevel: … into the water at …, eff_col_arrow_water_01` (albo `no eff_col_arrow_water_01`), `water splash: step … (a wolf runs in water)`.
- Fix 1682: piana przy brzegu faluje i nie ma prostej krawędzi na piasku; na morzu rwane płaty zamiast siatki; liczba klatek przy morzu.
- Fix 1673: morze przy Ardei i z góry – fale, piana, odblaski; czy nie migocze w oddali, czy przy brzegu, filarach i bohaterze nie ma dziur ani schodków; płynący bohater nie wisi nad wodą; liczba klatek przy patrzeniu na morze (przed zmianą / po).
