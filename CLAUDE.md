# Gothic 3 Android – jak pracujemy

Port Gothic 3 na Androida: własny silnik w C++ (Tempest, Vulkan), który czyta pliki gry gracza (`.pak` z folderu
`Data`) w czasie działania. Logika oryginału (skrypty w `Script_Game.dll`) jest odtwarzana z odczytanych wzorów,
nie kopiowana.

## Zasady

- **ZŁOTA ZASADA: wszystkie zmienne, skrypty, funkcje, statystyki i inne wartości bierzemy tylko z plików gry –
  z DLL (`Script_Game.dll`, `Game.dll`, `Engine.dll`, dekompilacja Ghidry) oraz z danych `.pak`.** Nie wymyślamy
  własnych liczb ani zachowań. Gdy czegoś nie da się odczytać, piszemy to wprost (komentarz, `docs/`, odpowiedź)
  i szukamy dalej w DLL, zamiast zgadywać.
- **Odpowiadamy po polsku.** Kod i komentarze w kodzie po angielsku (styl istniejących komentarzy: opis tego, co
  robi gra i dlaczego), dokumentacja (`docs/`, `CHANGELOG.md`, `README.md`) po polsku.
- **Żadnych danych gry w repozytorium ani w odpowiedziach**: archiwa, tekstury, dźwięki, teksty dialogów,
  zawartość `Data`. Same nazwy plików i struktury formatów wolno opisywać.
- **DLL gry i ich deasemblacja zostają poza repozytorium.** Do repozytorium trafia tylko nasza implementacja i opis
  (`docs/walka.md`, `docs/formats.md`: adresy funkcji, wzory, wyliczenia).
- **Wierność oryginałowi**: wartości i wzory z plików gry (szablony `.tple`, `Script_Game.dll`, nazwy animacji),
  wygląd HUD jak na PC. Gdy coś jest zgadywane – napisać to wprost w komentarzu i w odpowiedzi.
- **OpenGothic** (MIT) może służyć za wzór, z podaniem źródła.
- **Bez widocznych teleportów**: postacie, które utkną, obchodzą przeszkodę normalnym krokiem.
- **Walka i SI**: cel to dynamika jak na PC (nagrania z Winlatora) – NPC reaguje od razu, nikt nie stoi bezczynnie.

- **Próbki wykorzystujemy w całości**: gdy użytkownik przysyła próbki, poza sprawą, dla której przyszły, sprawdzamy,
  co jeszcze w nich jest, a czego port nie czyta albo nie używa (inne klasy, właściwości, polecenia efektów, encje,
  materiały), i gdzie indziej w grze to samo by się przydało. Znalezione braki: od razu poprawka albo wpis w `Future.md`.
- **`DoIT.md`**: lista tego, czego port jeszcze nie robi, zgadywanych wartości i naszych dodatków. Przed poprawką
  systemu zajrzeć tam; co wyłapiemy – dopisać; co zrobione – usunąć z listy.
- **`Future.md` i `check.md` – warunek pracy.** `Future.md`: lista w punktach, czego port jeszcze nie ma; `check.md`:
  testy i sprawdzenia jeszcze niewyjaśnione (czeka na log, PC, DLL). Przed każdą pracą zajrzeć do obu. Zrobione albo
  wyjaśnione – skreślić (`~~…~~`) z numerem poprawki lub wynikiem, nie usuwać; nowy brak – dopisać do `Future.md`, nowe
  „kompiluje się, w grze nie sprawdzone” wymagające testu – do `check.md`. Zmiana tych plików idzie w tym samym commicie.
- **`x86.md`** – zapis odczytów i planu interpretera DLL na żywo. Kod z Fix 1531–1567 (jednostki skryptów, walka z DLL,
  przełącznik „Interpreter DLL”) usunięty w Fix 1568 na prośbę użytkownika: port gra bez niego.

## Git

- Pracujemy na gałęzi `dev`. Wysyłanie: `git -c push.negotiate=true push -q origin dev`.
- Najpierw `git pull --rebase origin dev`: zmiany przychodzą też z innych sesji.
- Kilka poprawek z jednej tury idzie w **jednym commicie** (każda nadal ma swój numer w `CHANGELOG.md`). Opis po
  angielsku: tytuł `Fix NNN-MMM: ...`, w treści po linii na poprawkę (`Fix NNN: ...`), na końcu linie atrybucji sesji.
- `CHANGELOG.md`: każda poprawka jako kolejny numer (`- Fix NNN: ...`, na górze sekcji `## Historia`), opis
  neutralny, po polsku, co się zmieniło i dlaczego. Numer = ostatni + 1.

## Budowanie i sprawdzanie

- W środowisku Claude: `cmake` w `/tmp/g3build` (Tempest z `/tmp/tempest-probe`), potem `ninja -k 0`. Linkowanie
  i część Tempesta nie przechodzą (brak nagłówków Vulkan/X11) – liczą się tylko błędy kompilacji naszych plików
  (`src/*.cpp`, `shader/*`). Sprawdzić, że `*.cpp.o` / `*.sprv` są nowsze od źródeł.
- **Testy bez gry:** przed commitem zmian walki (`src/combat/`, `fight.cpp`) uruchomić `ninja check_combat` (buduje
  i uruchamia `combat_check`, musi skończyć się „all passed”); wszystkie testy bez plików gry: `ctest` w katalogu
  budowania. Nieudany test: albo błąd kodu, albo zachowanie zmienione świadomie – wtedy poprawić oczekiwanie testu
  z komentarzem (która poprawka i dlaczego). Zgłoszenie użytkownika naprawione w `src/combat` dostaje test z numerem
  poprawki.
- Na telefonie (Termux): `build-g3.sh` buduje APK do `Download`.
- W odpowiedzi zawsze uczciwie: „kompiluje się, w grze nie sprawdzone”, dopóki użytkownik nie przetestuje.

## Testy użytkownika

Użytkownik gra na telefonie (Adreno 840) i odsyła:

- **log** `<folder Gothic 3>/Gothic3Android/Gothic3-log.txt` (tam też `settings.ini` i `saves/`; awaryjnie
  `Download/Gothic3-log.txt`). Log czytać w całości; nowe funkcje zostawiają w nim ślad (linie z nazwą rzeczy,
  liczbami, przyczyną), żeby po jednym teście było wiadomo, co zadziałało;
- **zrzuty ekranu i nagrania** (także z PC przez Winlator do porównań). Duże nagrania nie przejdą przez Dysk
  Google (pobieranie jako tekst) – lepiej klatki z `ffmpeg` albo krótkie części wysłane w rozmowie;
- **listy nazw plików gry** z `tools/probki.py` w Termux (uruchamiane w `~/Gothic/g3/tools`):

  ```
  python probki.py NAZWA "REGEX" [REGEX...] --list
  ```

  Wynik: `Download/lista_NAZWA.txt`, same nazwy (bez danych gry). Zawsze podawać pełne polecenie z NAZWĄ.
- **testy scenariuszy** (Fix 1203): w grze konsola `test scenarios` (albo `test raid`, `test calm [postać]`, `quicksave`, `rune`,
  `campfire`, `perception [postać]`, `dual`) lub przycisk „Testy scenariuszy” w ustawieniach „Testy i logi”. Grają się same
  na kopii gry (`saves/scenario_backup.sav`, wczytywana z powrotem), ok. 3–6 min; nie dotykać ekranu. Odesłać
  `Gothic3Android/scenarios.txt` i log (linie `SCENARIO`). `raid` tylko na początku nowej gry w Ardei. Opis: `docs/testy.md`;
- **przejście fabuły** (Fix 1204–1205): konsola `test story` (od początku gry) albo `test story here` (od stanu tej gry), lub
  przycisk „Przejście fabuły” w „Testy i logi”; liczy kilka sekund na kopii stanu rozmów. Odesłać `Gothic3Android/story.txt`
  (i log, linie `STORY`). Opis: `docs/testy.md`;
- **tester rozmów** (Fix 1574): konsola `test dialogs` albo przycisk „Tester rozmów” w „Testy i logi”; liczy się też sam po
  wczytaniu gry i pilnuje w trakcie gry (`DIALOGS watch`). Odesłać `Gothic3Android/dialogs.txt` (utracone rozmowy z
  przyczyną, czym kończą się trwające zadania) i log (linie `DIALOGS`). Opis: `docs/testy.md`;
- **naprawa rozmów** (Fix 1593): konsola `fix dialogs` (`check` – tylko lista, `undo`, `restore`) albo przycisk „Naprawa
  rozmów” w „Testy i logi”; odblokowuje łańcuchy utracone przez kolejność (zadanie poszło dalej, zanim bohater zapytał),
  kopia `saves/dialogfix_backup.sav`. Odesłać `Gothic3Android/dialogfix.txt` i log (linie `DIALOGFIX`);
- **raport całej gry** z `tools/skan.py` (`python skan.py`, wynik `Download/skan.txt`): klasy i właściwości szablonów,
  encji i materiałów z wartościami, wyliczenia, ruchy według aktora, nagłówki plików. Najpierw tu szukać, zanim
  poprosi się o próbki.

## Szybsza praca: najpierw dane, potem DLL

Cel: w jednej turze przenieść cały system gry (kilka–kilkanaście poprawek w jednym commicie), a nie jedną rzecz na
jeden test. Kolejność:

1. **Raport danych gry – `tools/skan.py`** (Termux: `cd ~/Gothic/g3/tools && python skan.py`, wynik
   `Download/skan.txt`; szybka próba `--only REGEX`, luźne pliki `--dir FOLDER`). Jeden przebieg po wszystkich
   archiwach: klasy `*_PS` z właściwościami, typami i wartościami (szablony, encje, materiały), wszystkie wartości
   wyliczeń, klasy encji według regionu, materiały według `BlendMode`/`MaskReference`, ruchy według aktora, nagłówki
   plików (nietypowe z nazwami). Same nazwy i liczby, teksty gry jako `<text>`. Z raportu wynika, **czego** jeszcze
   nie czytamy (klasy, właściwości, wartości wyliczeń, nieczytane modele). Najpierw szukać tutaj, zanim poprosi się
   o próbki albo log; o świeży raport prosić po większych zmianach czytników.
2. **Dekompilacja DLL** (`Script_Game.dll`, `Game.dll`, `Engine.dll`) – **jak** gra to robi. Pseudokod C zamiast
   czytania asemblera funkcja po funkcji: w środowisku Claude Ghidra 11.4 bez okna (`tools/ghidra/decompile.sh`, pobierana z wydań
   na GitHubie do scratchpadu, JDK 21 jest w systemie), `Game.dll` ma eksportowane nazwy klas i metod. DLL i wynik dekompilacji
   tylko w scratchpadzie, **nigdy w repozytorium** (scratchpad bywa czyszczony – wtedy poprosić o DLL ponownie). Do
   repozytorium trafia nasza implementacja i opis w `docs/walka.md` / `docs/formats.md` (adresy funkcji, wzory,
   wyliczenia), jak dotąd.

Z obu naraz: plan paczki (np. zamki z minigrą wytrycha, perki, stany SI `ZS_*`, handel), implementacja całego
systemu, jeden commit, jeden test użytkownika. Nowe rzeczy zostawiają ślad w logu, żeby jeden test wystarczył.

## Praca z Ghidrą

DLL przysyła użytkownik (Dysk Google albo w rozmowie). Trzymamy je w `<scratchpad>/dll/`, nigdy w repozytorium.

1. **Ghidra:** pobrać `ghidra_11.4.2_PUBLIC_20250826.zip` z wydań NationalSecurityAgency/ghidra na GitHubie i
   rozpakować do scratchpadu. JDK 21 jest w systemie.
2. **Dekompilacja wszystkiego naraz** (w tle, bo trwa długo; `sleep` jest zablokowany, czekać przez zadanie w tle):

   ```
   tools/ghidra/decompile.sh <scratchpad>/gh/ghidra_11.4.2_PUBLIC <scratchpad>/dll <scratchpad>/decomp
   ```

   Wynik: `decomp/<DLL>.c`, każda funkcja zaczyna się od `// ==== ADRES NAZWA`. Czas: `Script_Game.dll` ok. 7 min,
   `Script.dll` ok. 2 min, `Game.dll` i `Engine.dll` dłużej.
3. **Szukanie funkcji:**
   - nazwy skryptów (`ZS_*`, `_AI_*`, `On*`, `Is*`/`Can*`/`Get*`) i adresy są w `src/gamescript_index.inc`;
   - `Game.dll` i `Engine.dll` mają eksportowane nazwy klas i metod (`gCCharacterMovement_PS::…`, `PSAnimation::…`);
   - wywołania silnika ze `Script_Game.dll` idą przez importy, więc w pseudokodzie widać ich nazwy;
   - przydatne: wyciąć funkcję do `<scratchpad>/fight/NAZWA.c` i czytać po kawałku.
4. **Stałe:** liczby zmiennoprzecinkowe są w pseudokodzie jako adresy (`DAT_10107748`). Odczytać je z sekcji
   `.rdata` DLL (krótki skrypt w Pythonie w scratchpadzie) i zapisać wartość obok adresu w `docs/walka.md`.
5. **Do repozytorium:** tylko nasza implementacja i opis (adres funkcji, warunki, wzory, stałe, wyliczenia) w
   `docs/walka.md` / `docs/formats.md`. Bez kopiowania pseudokodu.
6. **Paczka dla użytkownika:** wynik dekompilacji można spakować i wysłać na jego Dysk Google, gdy o to poprosi.
   Wtedy plik idzie jako odwołanie `sha256:<hex>:<ścieżka>` z `disableConversionToGoogleType`.

Scratchpad bywa czyszczony. Wtedy poprosić o DLL ponownie i dekompilować od nowa.

## Jak poprawiamy grę (pętla)

1. **Wzór z PC:**
   - nagranie albo zrzuty z Winlatora (klatki z `ffmpeg`);
   - log loggera `tools/g3logger`. To zastępczy `Script_Game.dll` dla gry na PC: zapisuje stany `ZS_*`, polecenia
     `_AI_*`, wywołania silnika (`SetTask`, `Teleport`, powód ataku…) z czasem, kto i z kim. Instalacja w
     `tools/g3logger/README.md`, wynik `G3Logger\g3dll-log.txt`.
2. **Ustalić, co gra robi:**
   - z logu PC: które funkcje i w jakiej kolejności;
   - z dekompilacji: ich warunki i liczby;
   - z `skan.py`: wartości szablonów.
3. **Porównać z portem.** Szukać przede wszystkim naszych dodatków, które oryginał nie ma (przykład: „worek
   treningowy” z Fix 296 usunięty w Fix 395). Wartości zgadywane zastępować odczytanymi.
4. **Zaimplementować cały system naraz** (kilka poprawek w jednym commicie). Zgadywane rzeczy oznaczyć w
   komentarzu, w `docs/walka.md` i w odpowiedzi.
5. **Ślad w logu portu:** każda nowa rzecz pisze linię z nazwą funkcji gry, liczbami i przyczyną (np.
   `ragdoll: … pushed up to N cm/s`), żeby jeden test pokazał, co zadziałało.
6. **Sprawdzić kompilację** (sekcja wyżej), commit, push. Napisać „kompiluje się, w grze nie sprawdzone” i co
   użytkownik ma sprawdzić w logu.
7. **Test użytkownika:** log z telefonu i, gdy trzeba, ten sam fragment na PC z loggerem. Różnice wracają do kroku 2.

## Układ kodu

- `src/world.cpp/.h` – świat, postacie (wczytywanie, `updateNpcs`), animacje bohatera, kolizje, rysowanie.
  Logika postaci w osobnych plikach (klasa `World`, Fix 1315):
  - `src/npc_day.cpp` – plan dnia (`planDay`), miejsca siedzące, Smalltalk, `SetRoutine`/`SetTask`, punkty rutyn;
  - `src/routine.cpp` – stany rutyn z DLL u celu (`ZS_HangAround`, `ZS_Smith`…);
  - `src/npc_perception.cpp` – reakcje na bohatera (`ZS_ObserveSuspect`, strefy, broń, obrażenia);
  - `src/npc_flee.cpp` – przeszukiwanie ciał i ucieczka;
  - `src/npc_follow.cpp` – drużyna, prowadzenie, miejsca wskazane przez fabułę, przyjaciele bohatera;
  - `src/creatures.cpp` – stworzenia i stada ptaków;
  - `src/chests.cpp` – skrzynie, zamki, łupy, kieszenie, towary handlarzy;
  - `src/battles.cpp` – bitwy miast i Ardei; `src/enclaves.cpp` – miasta (PSEnclave), strefy z właścicielem;
  - `src/world_local.h` – stałe wspólne dla tych plików.
- `src/viewer.cpp/.h` – sterowanie, kamera, HUD, menu, rozmowy, dziennik, zapis/wczytanie.
  - `src/viewer_crime.cpp` – kradzieże, przestępstwa, strażnicy, bramy, strefy miast;
  - `src/viewer_story.cpp` – fabuła (`storyUpdate`: Ardea, przyjaciele przy ognisku).
- `src/dialog.cpp/.h` – warunki rozmów i zadań (`gEInfoCondType`), cele zadań.
- `src/g3/` – formaty plików gry (pak, xact, xmot, ximg, infos, przedmioty) i `rules.h` (wzory skryptów).
- `shader/` – GLSL (świat: `mesh.vert/frag`, woda, niebo, UI).
- `docs/formats.md` – formaty plików; `docs/walka.md` – walka i SI odczytane z `Script_Game.dll`.
- `tools/` – skrypty Pythona (archiwa, deasemblacja, listy nazw).
