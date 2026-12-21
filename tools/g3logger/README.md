# G3 DLL Logger (PC)

Zastępczy `Script_Game.dll` dla **oryginalnej gry na PC**. Ładuje prawdziwy `Script_Game.dll`, przekazuje mu
wszystko bez zmian i zapisuje do pliku, co skrypty robią w czasie gry:

- wejścia do stanów SI `ZS_*`, poleceń `_AI_*`, zdarzeń `On*` i rutyn `Rtn_*` (kto, z kim, jaki cel);
- funkcje (`Is*`, `Can*`, `Get*`…) z argumentami i wynikiem;
- wywołania silnika ze skryptów: `PSRoutine::SetState/SetTask/FullStop/ContinueRoutine`, `Entity::StartGoto`,
  `Kill`, `Teleport`, `StartSaySVM`, `PSNpc::SetCurrentTarget`, powód ataku, postawa wobec gracza,
  `PSNavigation::SetRoutine`, `gCScriptAdmin::CallScriptFromScript/RunScriptFunction`;
- co jakiś czas pozycję bohatera;
- **każdą inną funkcję silnika**, którą woła oryginał (Script.dll, Game.dll, Engine.dll): wszystkie są liczone, a te
  z fragmentem nazwy z `ImportInclude` zapisywane (`~ POSTAĆ: nazwa`; przypisanie właściwości `??4Property…` z
  wartością, np. `LastPlayerCrime = 3`) – kradzież, przestępstwa, drużyna, ekwipunek, efekty, komunikaty;
- **statystykę** co `StatsEverySeconds` s: ile razy wołano każdy skrypt i każdą funkcję silnika (`stats scripts …`,
  `stats engine …`) – co gra naprawdę uruchamia w danym miejscu;
- **polecenia skryptów rozmów** (`# dialog command Give id1=… id2=…`), które wykonuje `IS_Running_ProcessInfo`.

Log służy do porównania z portem: te same miejsca (np. Ardea, rozmowy w mieście, walka) na PC i na telefonie.
Logger nie zmienia działania gry. Zapisuje tylko nazwy skryptów, nazwy encji i liczby, bez danych gry.

## Instalacja (ta sama wersja `Script_Game.dll`, co analizowana w `docs/walka.md`)

1. W folderze gry utwórz katalog `G3Logger` (obok `scripts`, `Data`).
2. Przenieś oryginalny `scripts\Script_Game.dll` do `G3Logger\Script_Game_orig.dll`.
3. Skopiuj `Script_Game.dll` loggera do `scripts\`.
4. Opcjonalnie skopiuj `g3logger.ini` do `G3Logger\` i zmień ustawienia.
5. Uruchom grę. Log jest zapisywany do `G3Logger\g3dll-log.txt` i zaczyna się od nowa przy każdym uruchomieniu.

Odinstalowanie: usuń logger z `scripts\` i przenieś `Script_Game_orig.dll` z powrotem jako
`scripts\Script_Game.dll`.

Jeżeli brakuje `Script_Game_orig.dll`, w logu jest linia `ERROR`, a gra nie ma skryptów. Przy pierwszych liniach
logu widać, ile funkcji silnika i wywołań udało się podpiąć (`engine functions`, `engine calls watched`,
`scripts watched`).

## Gdzie uciekają orki (Watch)

Obserwowane postacie są zapisywane **niezależnie od `Radius`**, także daleko od bohatera, poza jego otoczeniem
(ROI). Dzięki temu widać, dokąd uciekają orki najazdu na Ardeę i gdzie potem stoją.

1. Instalacja jak wyżej. Skopiuj też `g3logger.ini` do `G3Logger\` (domyślne ustawienia już obserwują orków i
   przyjaciół):

   ```
   Watch=Milten,Diego,Gorn,Lester,Orc_GameStartRaider,Ardea_Orkboss
   WatchEverySeconds=5
   ```

   `Watch` to fragmenty nazw po przecinku (np. `Orc_GameStartRaider` obejmuje `Orc_GameStartRaider_Scout_01` i
   pozostałe), `WatchEverySeconds` – co ile sekund zapisać pozycję. `WatchJumpCm` (domyślnie 2000) – większy skok
   między dwoma odczytami jest zapisany jako przeskok.
2. W grze: **nowa gra**, walka z orkami w Ardei. Pozwól części orków uciec (nie goń ich). Poczekaj 2–3 minuty w
   miejscu. Potem w konsoli `goto` do Miltena albo do orków i postój tam chwilę.
3. Odeślij `G3Logger\g3dll-log.txt`.

Linie w logu:

```
  65.000 watch Orc_GameStartRaider_Scout_03 pos 92097,5217,-9631 state ZS_Flee_GotoFleePoint routine ? dist-to-hero 1830
  66.100 watch Orc_GameStartRaider_Scout_03 state ZS_Flee at 92097,5217,-9631 other=PC_Hero at 91000,5200,-9500 target=- at -
  70.000 watch Orc_GameStartRaider_Scout_03 jumped from 92097,5217,-9631 to 40211,9010,2210 (52000 cm in 5 s)
  75.000 watch Ardea_Orkboss gone from 89106,5145,-10916 (GetEntity finds no entity of this name)
  66.200   * Orc_GameStartRaider_Scout_03: StartGoto NAZWA (x,y,z) walk mode 3 = 1 [watch at 92097,5217,-9631]
```

Na początku logu linia `watch: … GetEntity 1, bCString(char*) 1, UpdateEntityLists 1, ms_arrEntities 1` mówi, czy
logger znalazł potrzebne funkcje silnika (0 = brak, wtedy postacie bez linii `watch … pos`). Postać spoza otoczenia
bohatera jest znana po nazwie dopiero wtedy, gdy raz była blisko albo pojawiła się w wywołaniu skryptu – dlatego
logger trzeba mieć włączony od początku najazdu.

## Co robią postacie przy bohaterze (walka w Ardei, rutyny)

Co `NearEverySeconds` s (domyślnie 10) logger wypisuje każdą postać w promieniu `NearRadius` cm (domyślnie 1000 = 10 m)
od bohatera: jej stan SI, zadanie, rutynę, dokąd idzie (ostatni `StartGoto` z miejscem i czasem) i jej cel walki:

```
 130.000 near: 4 people within 1000 cm of the hero at 88010,5105,-11200
 130.000 near Gorn at 88364,5105,-11080 (380 cm): state ZS_Attack (6 s, with Orc_GameStartRaider_Scout_04) task ZS_Attack routine Start goto Orc_GameStartRaider_Scout_04 at 88900,5110,-10950 (1 s ago) target Orc_GameStartRaider_Scout_04
 130.000 near Hamlar at 89120,5140,-9750 (900 cm): state ZS_HangAround (40 s, with -) task ZS_HangAround routine Start goto - target -
```

Postać jest „znana”, gdy raz weszła w stan skryptów (`ZS_*`) albo silnik ustawił jej stan, zadanie, rutynę, cel lub
drogę – dlatego logger trzeba mieć włączony od początku. Odpowiedniki w logu portu: `fight:`, `routine:`, `day:`, `follow:`.

**Test w Ardei:** nowa gra, walka z najazdem orków, potem zostań 2–3 minuty przy ognisku Hamlara i przejdź się po wiosce
(kowadło, ławy, chaty). Odeślij `G3Logger\g3dll-log.txt`; porównam linie `near` z tym, co robią postacie w porcie.

## Co rysuje silnik (porównanie wydajności z portem)

Co `RenderStatsEverySeconds` s (domyślnie 5) linia:

```
  65.000 render: 118.3 frames/s (engine GetFPS 118.0), per frame: draw calls 640 (max 702), visual triangles 410k (max 480k), visual vertices 300k - eCDX9Device counters
```

Liczniki `eCDX9Device::ms_u32NumDrawCalls` / `ms_u32DrawnVisualIndices` / `ms_u32DrawnVisualVertices` (`Engine.dll`), zerowane przez
`SwapScreen` na końcu każdej klatki; osobny wątek loggera zagląda do nich co 1 ms i bierze wartość tuż przed wyzerowaniem
(pełna klatka, bez rzeczy narysowanych w jej ostatniej milisekundzie). Odpowiedniki w logu portu: `world_calls` i
`world_tris` w linii `profile: draw_binds`.

## Format logu

```
  12.345 > state ZS_HangAround self=NAZWA other=- target=-       wejście do skryptu
  12.346   * NAZWA: SetState ZS_Smalltalk_Leader                  wywołanie silnika (wcięcie = zagnieżdżenie)
  12.350   IsXyz(self=NAZWA other=NAZWA arg=0) = 1                funkcja z wynikiem
```

```
  12.351   ~ NAZWA: ??4PropertyLastPlayerCrime@PSNpc@@QAEAAV01@ABW4gEPlayerCrime@@@Z = 3 (4.2e-45)   inna funkcja silnika
  12.352   # dialog command SetGameEvent id1=Kliff_IsFree id2=                                        polecenie rozmowy
  60.000 stats scripts (60 s, 87 different): ZS_HangAround x412 IsGateGuard x300 ...                   statystyka
  60.000 stats engine (60 s, 210 different): ?GetPosition@Entity@@... x9123 ...
```

Czas jest w sekundach od startu. Powtórzenia tego samego wywołania tej samej postaci są zwijane (`RepeatMs`), a
zapisywane są tylko postacie w promieniu `Radius` cm od bohatera.

## Budowanie

`build.sh` (MinGW `i686-w64-mingw32-g++`). Jedyny eksport to `_ScriptInit@0`, tak jak w oryginale. Każdy wpis
pięciu tablic skryptów jest zamieniany na krótki łącznik (`push i; jmp g3_entry`). Wywołania silnika są
podpinane przez tablicę importów oryginału (IAT).

## Katalog skryptów (bez gry)

`tools/skrypty_katalog.py <Script_Game.dll>` wypisuje dla każdego skryptu (i funkcji pomocniczych, które wołają)
wołane skrypty, funkcje silnika, napisy (stany, polecenia SI, klucze SVM, szablony, zdarzenia) i stałe liczbowe
z `.rdata`. Wymaga `pip install pefile capstone`. Wynik (same nazwy i liczby) zostaje poza repozytorium. Razem z
logiem loggera daje obraz logiki gry: katalog mówi, co skrypt *może* zrobić, log – co zrobił w danym miejscu gry.

## Miasto: rutyny NPC (g3logger_miasto.ini)

Ustawienia do śledzenia mieszkańców miasta: gdzie pracują, odpoczywają i śpią, o której godzinie tam idą, z kim
rozmawiają.

1. Instalacja jak wyżej. Skopiuj `g3logger_miasto.ini` do `G3Logger\` i **zmień nazwę na `g3logger.ini`**.
2. W grze idź do miasta (np. Montera albo Vengard). Postój w kilku miejscach: przy kuźni, na rynku, w karczmie,
   przy bramie, po minucie albo dwie w każdym. Najlepiej przeczekaj tam zmianę dnia na wieczór i noc
   (po 20:00 postacie idą odpoczywać, przed 6:00 spać). Czekanie przy łóżku albo kilka minut gry wystarczy.
3. Odeślij `G3Logger\g3dll-log.txt`.

Nowe linie:

```
 120.000 hero at 12345,300,-4567 (world time 0.712, playing time 3600.0)
 135.000 near: 6 people within 2000 cm of the hero at ... (world time ..., playing time ...)
 135.000 near Kowal_01 at ... : state ZS_Smith (40 s, with -) task ... routine ... goto ... target - places Work_Smith at 1,2,3 x2 (world time 0.70..0.71, state ZS_Smith); ...
 240.000 people: 23 seen near the hero so far (world time ..., playing time ...)
 240.000 person Kowal_01 last at ... state ... task ... routine ... places ...
```

- `world time` i `playing time` to surowe wartości z `Entity::GetWorldTime` i `Entity::GetPlayingTime`. Dzięki nim
  można dopasować godziny w grze do miejsc rutyn. Port przelicza je sam.
- `places` to każdy punkt, do którego postać szła (`StartGoto`): nazwa, pozycja, ile razy, czas gry pierwszego
  i ostatniego wyjścia oraz stan w tym czasie.
- Linie `person ...` co `PeopleEverySeconds` s zbierają wszystkich spotkanych dotąd mieszkańców, także tych, od
  których bohater już odszedł.

Postać pojawia się w liniach `near` dopiero po pierwszym wywołaniu skryptu albo silnika, które logger widzi. Kto
stoi bez ruchu od wczytania gry, może się nie pokazać.
