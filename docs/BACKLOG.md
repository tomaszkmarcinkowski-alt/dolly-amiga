# Dolly — Product Backlog (wersja publiczna)

**80 wstępnych user stories** (szacunki punktów i przydziały do etapów są orientacyjne). Główne śledzenie wybranych prac: [GitHub Issues](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues). Pełny backlog nie oznacza, że wszystkie zadania są już utworzone jako Issues.

**Zasada:** MVP i aktywne M0–M8 są osobne od [post-MVP Dolly Flock Manager](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/7).


## Bieżący stan prototypów

[Surface Scan](SURFACE_SCAN.md) jest przyjętym prototypem odczytowym.
[Create Image](CREATE_IMAGE.md) zapisuje RAW, HDF i jednoplikowe DLY na
oddzielny cel. Otwarte pozostają między innymi walidacja rzeczywistych
kontrolerów, ADF, weryfikacja obrazu po zapisie i operacje przywracania.

## Opcjonalny backup metadanych dla Unformat

Kandydat Alpha 13 obsługuje wersjonowany plik z metadanymi i
sumami kontrolnymi danych plików dla płaskich obrazów DOS/0–3. Po
weryfikacji może odzyskać historyczną zawartość do nowego obrazu.
Próby GUI pozostają warunkiem wydania. Rozszerzenie na kolejne układy
oraz ewentualna kompresja są dalszymi zadaniami. Backup opisuje stan
z chwili zapisu, nie jest warunkiem Unformat i nie służy do wznawiania
przerwanej operacji.
Szczegóły: [Disk Vet po Alpha 10](DISK_VET_ALPHA11.md#optional-metadata-backup-not-a-prerequisite).

## Epic: Architecture

### DOL-001 — Kontrakt BlockDevice

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 5

**User story:** Jako programista chcę mieć funkcję „Kontrakt BlockDevice”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Backend pamięciowy odrzuca odczyt i zapis poza granicami bez naruszenia danych.

### DOL-002 — Hostowe testy na obrazach syntetycznych

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 8

**User story:** Jako tester chcę mieć funkcję „Hostowe testy na obrazach syntetycznych”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Golden fixtures OFS/FFS dają identyczne wyniki i nigdy nie zapisują źródła.

### DOL-003 — Powtarzalna kompilacja dla 68000

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 5

**User story:** Jako programista chcę mieć funkcję „Powtarzalna kompilacja dla 68000”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Czyste środowisko kompiluje program wykonywalny AmigaOS 2.04.

### DOL-004 — Wspólna OperationSession

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Wspólna OperationSession”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przełączenie Wizard → Full GUI zachowuje wszystkie parametry i historię.

### DOL-005 — Wersjonowane API pluginów

**Priorytet:** P1 · **Etap:** M0 · **Story Points:** 5

**User story:** Jako autor pluginu chcę mieć funkcję „Wersjonowane API pluginów”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Niekompatybilna wersja kończy się komunikatem zamiast awarii.

## Epic: Devices

### DOL-006 — Otwieranie device/unit i rozpoznawanie komend

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Otwieranie device/unit i rozpoznawanie komend”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Probe istniejącego sterownika pokazuje obsługiwane komendy i ograniczenia.

### DOL-007 — NSD i TD64

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „NSD i TD64”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Sektor ponad 4 GiB czytany poprawnie wyłącznie po potwierdzeniu możliwości.

### DOL-008 — RDB i listy powiązane

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „RDB i listy powiązane”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** RDB z PART/FSHD daje prawidłowe zakresy i DOS type.

### DOL-009 — Ochrona przed uszkodzonym i cyklicznym RDB

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Ochrona przed uszkodzonym i cyklicznym RDB”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Cykliczna lista PART kończy analizę kontrolowanym błędem.

### DOL-010 — MBR z partycją 0x76

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik PiStorm chcę mieć funkcję „MBR z partycją 0x76”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** RDB wewnątrz MBR jest prezentowany z prawidłowym offsetem.

### DOL-011 — Hybrydowy MBR/RDB

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Hybrydowy MBR/RDB”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Współistniejące lub nachodzące zakresy są rozpoznawane i zgłaszane.

### DOL-012 — Wstępna analiza GPT

**Priorytet:** P1 · **Etap:** M1 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Wstępna analiza GPT”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Obecność GPT jest wykrywana bez funkcji zapisu GPT.

### DOL-013 — Ręczny offset i geometria

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 5

**User story:** Jako ekspert chcę mieć funkcję „Ręczny offset i geometria”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Ręczne ustawienia nadpisują sugestię, a wynik jest ponownie walidowany.

### DOL-014 — Topologia unit/kontroler i overlap

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Topologia unit/kontroler i overlap”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Wspólne fizyczne urządzenie źródła/celu/scratch wywołuje ostrzeżenie.

## Epic: RAW

### DOL-015 — Zgodność ADF/HDF/RAW

**Priorytet:** P0 · **Etap:** M2 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Zgodność ADF/HDF/RAW”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przywrócony obraz na zgodnym celu jest bajtowo identyczny.

### DOL-016 — Sektorowe obrazowanie z buforowaniem

**Priorytet:** P0 · **Etap:** M2 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Sektorowe obrazowanie z buforowaniem”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Każdy prawidłowo odczytany zakres dociera do wyniku.

### DOL-017 — Retry odczytu, zapisu i weryfikacji

**Priorytet:** P0 · **Etap:** M2 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Retry odczytu, zapisu i weryfikacji”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Limit retry jest przestrzegany i raportowany dla LBA.

### DOL-018 — Weryfikacja zapisu read-back

**Priorytet:** P0 · **Etap:** M2 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Weryfikacja zapisu read-back”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Rozbieżny sektor celu jest zgłaszany z numerem LBA.

### DOL-019 — Wznawianie obrazowania RAW

**Priorytet:** P1 · **Etap:** M2 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Wznawianie obrazowania RAW”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Po wznowieniu czytane są tylko brakujące zakresy.

### DOL-020 — Raport nieodczytanych sektorów

**Priorytet:** P0 · **Etap:** M2 · **Story Points:** 5

**User story:** Jako archiwista chcę mieć funkcję „Raport nieodczytanych sektorów”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Raport rozróżnia źródłowe dane, fill i pominięte zakresy.

## Epic: DOLY

### DOL-021 — Binarny format IFF FORM DOLY

**Priorytet:** P0 · **Etap:** M3 · **Story Points:** 8

**User story:** Jako programista chcę mieć funkcję „Binarny format IFF FORM DOLY”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Publiczna specyfikacja definiuje dokładne offsety i endian pól.

**Stan:** opisano i wdrożono jednoplikowy [IFF DOLY v1/v2](IFF_FORMAT.md). Segmentacja, wznawianie i mapy błędów pozostają osobnymi pozycjami.

### DOL-022 — Jednoplikowy DLY

**Priorytet:** P0 · **Etap:** M3 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Jednoplikowy DLY”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Roundtrip danych i checksum po kompresji/dekompresji jest zgodny.

**Stan prototypu:** DLY v1 oraz v2 Fast i Compact zapisują sektory z CRC32. Niezależna dekompresja obrazów z FS-UAE potwierdziła zgodność. Zintegrowany odczyt i przywracanie obrazu pozostają otwarte.

### DOL-023 — Segmentowanie dużych obrazów

**Priorytet:** P0 · **Etap:** M3 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Segmentowanie dużych obrazów”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Manifest wskazuje wszystkie kompletne segmenty po przekroczeniu limitu.

### DOL-024 — Kodeki NONE/SPARSE/DEFLATE

**Priorytet:** P0 · **Etap:** M3 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Kodeki NONE/SPARSE/DEFLATE”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Każdy kodek zachowuje oryginalną długość i dane.

### DOL-025 — CRC i odbudowa indeksu

**Priorytet:** P0 · **Etap:** M3 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „CRC i odbudowa indeksu”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Urwany ostatni chunk nie niszczy wcześniej poprawnych chunków.

### DOL-026 — Import przez xadmaster.library

**Priorytet:** P2 · **Etap:** M3 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Import przez xadmaster.library”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Zgodne archiwum jest czytane przez opcjonalny adapter.

## Epic: OFSFFS

### DOL-027 — Rozpoznawanie DOS0–DOS7

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Rozpoznawanie DOS0–DOS7”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Każdy DOS type jest rozpoznawany na wzorcowym obrazie.

### DOL-028 — Rootblock, checksum i bitmapy

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Rootblock, checksum i bitmapy”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Uszkodzona bitmapa daje raport bez zmiany źródła.

### DOL-029 — Przypisywanie bloków do plików

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 13

**User story:** Jako użytkownik chcę mieć funkcję „Przypisywanie bloków do plików”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Błędny LBA jest mapowany na ścieżkę lub jawne UNKNOWN.

### DOL-030 — FREE/FILE_DATA/METADATA/UNKNOWN

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „FREE/FILE_DATA/METADATA/UNKNOWN”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Błąd w wolnej przestrzeni ma klasyfikację i poziom zaufania.

### DOL-031 — Osierocone nagłówki i rekonstrukcja drzew

**Priorytet:** P1 · **Etap:** M4 · **Story Points:** 13

**User story:** Jako ratownik danych chcę mieć funkcję „Osierocone nagłówki i rekonstrukcja drzew”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Odzysk trafia wyłącznie na wskazany bezpieczny cel.

### DOL-032 — DirCache i długie nazwy

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 13

**User story:** Jako użytkownik AmigaOS 3.2 chcę mieć funkcję „DirCache i długie nazwy”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Nazwy i odwołania DOS6/DOS7 są prawidłowe.

## Epic: SMART

### DOL-033 — Estimator minimalnej pojemności celu

**Priorytet:** P0 · **Etap:** M5 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Estimator minimalnej pojemności celu”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Uwzględnione są dane oraz metadane wymagane na mniejszym celu.

### DOL-034 — Przebudowa OFS/FFS przy zmianie rozmiaru

**Priorytet:** P0 · **Etap:** M5 · **Story Points:** 13

**User story:** Jako użytkownik chcę mieć funkcję „Przebudowa OFS/FFS przy zmianie rozmiaru”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Smart Clone na innej pojemności przechodzi niezależną walidację.

### DOL-035 — Bootowalność i RDB po migracji

**Priorytet:** P1 · **Etap:** M5 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Bootowalność i RDB po migracji”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Klon zachowuje uzgodnione informacje rozruchowe.

### DOL-036 — Used Blocks Only

**Priorytet:** P1 · **Etap:** M5 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Used Blocks Only”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Obraz po odtworzeniu zachowuje pełny logiczny filesystem.

## Epic: DOCTOR

### DOL-037 — Raport DiskDoctor bez zapisu

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Raport DiskDoctor bez zapisu”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Analiza wadliwego woluminu nie zapisuje żadnego bloku źródła.

### DOL-038 — Plan napraw bitmap i łańcuchów

**Priorytet:** P0 · **Etap:** M6 · **Story Points:** 13

**User story:** Jako użytkownik chcę mieć funkcję „Plan napraw bitmap i łańcuchów”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przed Repair widoczne są adresy, ryzyka i skutki proponowanych zmian.

### DOL-039 — Naprawa po jawnym potwierdzeniu

**Priorytet:** P0 · **Etap:** M6 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Naprawa po jawnym potwierdzeniu”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Odmowa potwierdzenia oznacza zero zapisów.

## Epic: GUI

### DOL-040 — GadTools GUI

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 13

**User story:** Jako użytkownik OS2.04 chcę mieć funkcję „GadTools GUI”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Wszystkie funkcje rdzenia dostępne bez ReAction.

### DOL-041 — ReAction frontend

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 13

**User story:** Jako użytkownik OS3.2 chcę mieć funkcję „ReAction frontend”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Nowszy GUI działa, gdy wymagane klasy są obecne.

### DOL-042 — Wizard z przejściem do pełnego GUI

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 8

**User story:** Jako początkujący chcę mieć funkcję „Wizard z przejściem do pełnego GUI”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przejście z kreatora zachowuje sesję.

### DOL-043 — Ekran własny i publiczny Intuition

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Ekran własny i publiczny Intuition”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Dolly nie zamyka ekranu używanego przez inne okna.

### DOL-044 — Sheep Counter PAL 320×256

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 8

**User story:** Jako użytkownik 68000 chcę mieć funkcję „Sheep Counter PAL 320×256”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Własny lekki ekran pokazuje mapę i status operacji.

### DOL-045 — Liczniki retry/błędów w siatce

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Liczniki retry/błędów w siatce”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Komórki mapy pokazują skrócone liczniki i szczegóły.

### DOL-046 — Owca na aktualnym bloku

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 3

**User story:** Jako użytkownik chcę mieć funkcję „Owca na aktualnym bloku”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przesunięcie owcy nie niszczy koloru/statusu komórki.

### DOL-047 — Automatyczny Sheep Counter po bezczynności

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Automatyczny Sheep Counter po bezczynności”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Po timeout ekran monitorowania uruchamia się bez utraty zadania.

## Epic: UX

### DOL-048 — Stały pasek statusu z priorytetami

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „Stały pasek statusu z priorytetami”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Błąd krytyczny zawsze ma pierwszeństwo przed żartem.

### DOL-049 — Opcjonalny sample beczenia ~22 kHz

**Priorytet:** P2 · **Etap:** M7 · **Story Points:** 3

**User story:** Jako użytkownik chcę mieć funkcję „Opcjonalny sample beczenia ~22 kHz”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Przy niskim Chip RAM sample jest pomijany z komunikatem.

### DOL-050 — locale.library z fallbackiem

**Priorytet:** P0 · **Etap:** M7 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „locale.library z fallbackiem”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Polski katalog działa, a starszy OS dostaje wbudowany fallback.

## Epic: Safety

### DOL-051 — DecisionManager i pewność detekcji

**Priorytet:** P0 · **Etap:** M1 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „DecisionManager i pewność detekcji”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Wątpliwe offsety mają uzasadnienie, pewność i możliwość korekty.

### DOL-052 — Dolly Gone Berserk

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 8

**User story:** Jako ekspert chcę mieć funkcję „Dolly Gone Berserk”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Niebezpieczne nadpisanie wymaga osobnego jawnego potwierdzenia.

## Epic: Scratch

### DOL-053 — Dyskowy ScratchStore dla małego RAM

**Priorytet:** P0 · **Etap:** M4 · **Story Points:** 8

**User story:** Jako użytkownik Amigi z małą pamięcią chcę mieć funkcję „Dyskowy ScratchStore dla małego RAM”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Indeksy są przetwarzane bez przekroczenia budżetu RAM.

### DOL-054 — AddBuffers po zgodzie

**Priorytet:** P1 · **Etap:** M7 · **Story Points:** 5

**User story:** Jako użytkownik chcę mieć funkcję „AddBuffers po zgodzie”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Bufory zmieniają się wyłącznie za zgodą i są przywracane, gdy bezpieczne.

### DOL-055 — Grupowanie I/O na wspólnej magistrali

**Priorytet:** P2 · **Etap:** M7 · **Story Points:** 8

**User story:** Jako użytkownik chcę mieć funkcję „Grupowanie I/O na wspólnej magistrali”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Planista ogranicza przełączenia bez zmiany wyników.

## Epic: Release

### DOL-056 — Publiczny workflow GitHub Scrum

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 5

**User story:** Jako współtwórca chcę mieć funkcję „Publiczny workflow GitHub Scrum”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Issues/PR template i kryteria akceptacji są dostępne publicznie.

### DOL-057 — MIT i Retroware

**Priorytet:** P0 · **Etap:** M0 · **Story Points:** 3

**User story:** Jako użytkownik chcę mieć funkcję „MIT i Retroware”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Brak prezentu nigdy nie ogranicza funkcji.

### DOL-058 — Walidacja sprzętowa i wydanie

**Priorytet:** P0 · **Etap:** M8 · **Story Points:** 13

**User story:** Jako tester chcę mieć funkcję „Walidacja sprzętowa i wydanie”, aby bezpiecznie i przewidywalnie wykonywać zadanie zgodnie z jej przeznaczeniem.

**Kryterium akceptacji:** Krytyczne testy z macierzy realnych Amig są zakończone i udokumentowane.

---

**Uwaga o aktualności:** M0 zawiera już częściowe implementacje wybranych historii. Szczegółowy status należy sprawdzać w Issues i [SPRINT_M0](SPRINT_M0.md), a nie w samych estymacjach backlogu.


## Epic: Storage safety / MaxTransfer diagnostics

### DOL-059 — Sprawdzanie de_MaxTransfer dla każdej partycji

**Priorytet:** P1 · **Etap:** M0/M1 · **Story Points:** 3 · [Issue #11](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/11)

**User story:** Jako użytkownik klonujący lub diagnozujący dysk Amigi chcę znać wartość MaxTransfer na każdej partycji i otrzymać ostrzeżenie, gdy przekracza konserwatywne `0x1FE00`, aby uniknąć ryzyka cichego uszkodzenia danych na niektórych konfiguracjach IDE.

**Akceptacja:** Raport pokazuje HEX i bajty, rozróżnia wartość `0x1FE00`, większą, mniejszą, zerową i niedostępną; ostrzega bez automatycznej zmiany. Uwzględnia profil sterownika, gdy jest znany. Nie utożsamia filesystemowego `de_MaxTransfer` z limitem pojedynczej operacji surowego I/O.

**Stan:** wstępna diagnostyka hostowa i CLI dodana; porównanie z aktywnymi mountlistami i profilami sterowników pozostaje otwarte.


## Epic: Diagnostics UX / Information

### DOL-060 — Information: szczegółowy inwentarz dowolnego obiektu

**Priorytet:** P1 (wstępnie) · **Etap:** M5 (UI), możliwość wcześniejszego prototypu CLI · **Story Points:** do rozbicia · [Issue #13](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/13)

**User story:** Jako użytkownik Dolly chcę otworzyć okno **Information** dla wybranego urządzenia, dysku, obrazu, partycji, woluminu lub systemu plików, by zobaczyć możliwie kompletne informacje techniczne, geometrię, właściwości, stan i zdiagnozowane niespójności.

**Akceptacja:** pola pogrupowane kontekstowo; źródło i status wiarygodności każdego pomiaru; Hex/bajty/LBA i inne jednostki, dane kontrolera oraz urządzenia, RDB/MBR, MaxTransfer/Mask, filesystem; niewspierane dane oznaczone jako nieznane. Okno tylko do odczytu, na małej pamięci 68000, z oddzielnym uruchamianiem kosztownych analiz, opcją kopiowania informacji i wersją CLI.

**Uwagi:** diagnostyka i informacja, nie naprawa. Wynik nie certyfikuje bezpieczeństwa dysku. Wspólne dane Inventory mogą kiedyś służyć Flock Managerowi, ale nie przenosimy tam żadnych prywatnych informacji automatycznie.


### DOL-061 — Komunikaty dla użytkownika przy problemach z DMA

**Priorytet:** P0 (bezpieczeństwo) · **Etap:** M0 / przed dopuszczeniem fizycznego I/O · [Issue #8](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/8)

**User story:** Jako użytkownik Dolly chcę otrzymać jasne, widoczne ostrzeżenie, kiedy program wykryje nieznany profil DMA, bufor poza maską adresową, niewłaściwe wyrównanie lub brak odpowiedniej pamięci, aby wiedzieć, dlaczego operacja została zatrzymana i co należy sprawdzić.

**Akceptacja:**
- Dla każdej odmowy operacji z powodu DMA: **kod diagnostyczny + zrozumiały komunikat + możliwa przyczyna + 1–3 konkretne, bezpieczne kroki rozwiązania problemu**.
- Jeśli rozwiązanie zależy od kontrolera i sterownika, komunikat ma wyraźnie wskazać co sprawdzić i nie podawać niezweryfikowanej wartości `Mask`, `MaxTransfer` czy `Alignment`.
- Wspólne wskazówki naprawcze wykorzystywane przez CLI, przyszłe GadTools i logi; brak automatycznej zmiany ustawień.
- Wersje EN/PL, z zachowaniem kodu błędu do wyszukiwania w dokumentacji; docelowo lokalizacja przez katalog Locale.
- Ostrzeżenie jest dostępne w CLI i przyszłym oknie GadTools; nie może ginąć jako anonimowe `EINVAL` lub `EUNSUPPORTED`.
- Program **zatrzymuje operację**, nie podejmuje samodzielnie ryzykownych prób innych masek, wyrównań ani zmiany ustawień.
- Komunikat odróżnia *niepotwierdzoną zgodność DMA* od *faktycznego uszkodzenia danych*; nie twierdzi, że dane są uszkodzone.
- W logu zachować urządzenie/unit oraz kod problemu, a adresy/maski ujawniać tylko w diagnostyce zaawansowanej, bez prywatnych danych.
- Przewidzieć lokalizację PL/EN (Locale), testy poprawności callbacku także na fake Exec, przypadki braku bufora.
- **Status:** wdrożono strukturalny katalog przyczyn i podpowiedzi, przenośne `dolly-dma-advice` CLI (w tym cel do kompilacji m68k), testy katalogu i ścieżki CLI dodane do CMake. Rzeczywiste okno GadTools, pełny CI i test AmigaOS pozostają otwarte.


## Epic: Modular GUI / low-resolution safety

### DOL-062 — GadTools jako jedyne GUI MVP; architektura niezaleznych backendow po MVP

**Priorytet:** P1 dla architektury, P0 dla 640×256 · **Etap:** MVP M3/M5 (GadTools), dodatkowe backendy poza MVP · [Issue #14](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/14)

**User story:** Dolly w MVP udostepnia tylko GadTools na AmigaOS 2.04+/68000; ReAction i MUI beda rozwijane i dostarczane jako oddzielne opcjonalne moduly dopiero po MVP.

**Zalozenia:** niezalezny od GUI core, wersjonowany interfejs backendu, bez wymuszonych zaleznosci na ReAction/MUI, czytelny fallback do GadTools w razie niedostepnosci pluginu. Dopiero po sprawdzeniu natywnego ABI projektujemy wczytywanie modulow. Kazde okno, dialog i komunikat GadTools musi miescic sie w 640×256 przy Topaz/8 z uwzglednieniem obramowania, tytulu i przyciskow; dlugie informacje dzielimy na strony.

**Font:** domyslnie rzeczywisty systemowy Screen Font; opcjonalny font ustawiony przez uzytkownika w Dolly ma pierwszenstwo, jesli okno sie miesci. W przeciwnym razie najpierw font ekranu, ostatecznie Topaz/8 i uklady kompaktowe. Gdy nawet to nie miesci sie bezpiecznie — odmowa otwarcia wadliwego okna i alternatywne powiadomienie/CLI.

**Status:** przenosny kalkulator geometrii/fallbacku, kontrakt GUI i testy graniczne sa opublikowane; rzeczywiste okna i plugin loader jeszcze nie sa zaimplementowane.

### DOL-063 — Powiadomienia o zmianie ekranu, fontu i ponowne przeliczanie GUI

**Priorytet:** P0 (niedopuszczenie do przyciecia kontrolek) · **Etap:** M3/M5 · [Issue #15](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/15)

**User story:** Dolly reaguje na zmiany ScreenMode i Screen Font, zamykanie/otwieranie ekranu publicznego oraz zmiany fontu w swoich preferencjach. Po zdarzeniu ponownie mierzy ekran, font, ramki i okna, zachowuje stan i wybiera bezpieczny layout.

**Implementacja:** AmigaDOS V36+ `StartNotify` dla `ENV:sys/screenmode.prefs` i `ENV:sys/screenfont.prefs`; niezalezny od systemu mechanizm laczenia zdarzen; `screennotify.library` jako **opcjonalny** adapter cyklu zycia ekranu, a nie wymagana biblioteka. Sam `IDCMP_NEWPREFS` nie wykrywa wszystkich zmian fontu/ekranu.

**Akceptacja:** brak uzywania starych wskaznikow `Screen*`; po zmianie ekran i fonty pozyskiwane na nowo, a GUI przebudowywane dopiero gdy ekran jest dostepny. Bez dodatkowej biblioteki nadal dziala powiadamianie o preferencjach, ponowne mierzenie przy otwarciu/aktywacji/zmianie rozmiaru; nie obiecujemy wykrycia kazdego zdarzenia zamkniecia ekranu w takim trybie. Sprawdzic OS 2.04, 3.1, 3.1.4 i 3.2 pod WinUAE.

**Status:** opublikowano model zdarzen, testy i eksperymentalny adapter AmigaDOS; natywna kompilacja i `screennotify.library` API niepotwierdzone.


### DOL-064 — Wspolny katalog programu przez AmigaDOS Assign DOLLY:

**Priorytet:** P1 · **Etap:** M0 (kontrakt sciezek), pozniejsze wydania (integracja runtime) · [Issue #16](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/16)

**User story:** Jako uzytkownik Dolly chce przechowywac program, konfiguracje, katalogi lokalizacyjne, dokumentacje i ewentualne przyszle pluginy w jednym katalogu dostepnym przez `DOLLY:`, niezaleznie od aktualnego katalogu powloki.

**Akceptacja:** `DOLLY:` jest jedynym logicznym rootem zasobow; przenosny mechanizm budowania sciezek odrzuca przeskoki `../`, bezposrednie sciezki `SYS:`, bledne segmenty i nadmierne dlugosci. Backend AmigaDOS ma weryfikowac, czy przypisanie wskazuje poprawny katalog, a w razie braku wyjasnic uzytkownikowi procedure naprawcza. Nie przestawiac Assign automatycznie na przypadkowy katalog. Systemowe `LIBS:`, `FONTS:` i `LOCALE:` nie sa nadpisywane.

**Stan:** `dolly_paths` + test GCC/Clang/ASan/UBSan lokalnie PASS; natywne rozwiazywanie Assign i test AmigaOS nadal otwarte.

### DOL-065 — Klasyczny skrypt instalacyjny Installer

**Priorytet:** P1 · **Etap:** przed pierwszym wydaniem do instalacji (po M0) · [Issue #16](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/16)

**User story:** Jako uzytkownik AmigaOS chce zainstalowac Dolly w wybranym katalogu, utworzyc przypisanie `DOLLY:` i opcjonalnie zapisac je w `S:User-startup`, z zachowaniem dotychczasowych ustawien oraz mozliwoscia bezpiecznej aktualizacji.

**Akceptacja:** uzyc **klasycznego Commodore Installer**, nie pythonowej Installation Utility z OS4. Instalacja binarki i zasobow, pytanie o nadpisanie istniejacego Assign, opt-in dla trwalego wpisu w User-startup, bez duplikatow i z kopia zapasowa; aktualizacja, uninstall i obnizenie wymagan na dyskietkowych Amigach. Nie zakladac obecnoci programu Installer na kazdym czystym OS 2.04; udostepnic instrukcje instalacji recznej, jesli potrzebna.

**Stan:** wymagania i `docs/INSTALLATION.md` zapisane; skrypt Installer pozostaje do wykonania po M0.

## Epic: Post-MVP GUI backends

### DOL-066 — Opcjonalny zewnetrzny backend ReAction

**Priorytet:** P2 · **Etap:** wyłącznie po MVP · [Issue #14](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/14)

**User story:** Jako uzytkownik nowszego systemu chce osobno doinstalowac backend ReAction bez zmiany silnika Dolly i bez uzalezniania wydania podstawowego od klas ReAction.

**Akceptacja:** odrebny modul/pakiet, kompatybilnosc ABI, rozpoznanie dostepnych klas, mozliwosc powrotu do GadTools, PL/EN, obsluga zmiany Screen Font i niski narzut pamieci. Nie jest warunkiem zadnego wydania MVP.

### DOL-067 — Opcjonalny zewnetrzny backend MUI

**Priorytet:** P2 · **Etap:** po MVP, w dalszym rozwoju · [Issue #14](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/14)

**User story:** Jako uzytkownik posiadajacy MUI chce w przyszlosci osobno zainstalowac backend GUI dla Dolly, przy niezmienionym silniku oraz pelnej dostepnosci GadTools.

**Akceptacja:** niezalezny modul i zaleznosci, jawne wykrywanie instalacji MUI, bezpieczny fallback do GadTools, brak narzutu w standardowym MVP, mozliwosc uzycia `DOLLY:Plugins/`. Nastepny etap po podstawowym wydaniu.


## Epic: Optional resources and verified device knowledge

### DOL-068 — Missing, unreadable or incompatible DOLLY: files never block other features

**Priority:** P0 (safety, predictable startup) · **Stage:** M0 contract; MVP integration · [Issue #17](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/17)

**User story:** Dolly identifies each missing or invalid optional file, gives its complete `DOLLY:` path, names the feature that is disabled and suggests how to restore it. Other features and the GadTools MVP can still start.

**Mandatory version gate:** Every optional resource must match the exact **current Dolly release/build ID** **and its expected format/API version**, and its own integrity / binding to its version metadata must be verified. An absent, unreadable, corrupted, unversioned, older or newer file is **never loaded**, even if the file name is correct; only its dependent feature is disabled. Messages distinguish these failure types (for example, "Plik z innego stada — wersja nie pasuje!"). A future native provider must inspect the actual resource bytes, not just a neighboring sidecar or a file name.

**Acceptance:** No message for an optional add-on which was not requested; concise dialog at 640×256 with details/pagination, exact affected path, required and found version when known, affected capability and safe reinstallation/update guidance. Existing core operations remain available; any physical DMA path remains blocked if the only profile was rejected. Do not automatically download, replace or force-load incompatible data.

**Status:** a pure C99 optional-resource manifest and strict version/format/integrity decision path are in source and tests; native file probing and the real startup/GadTools integration remain open.

### DOL-069 — Versioned, sourced controller databases for DMA help and later auto-configuration

**Priority:** P1 for read-only help; P2 for optional automatic configuration · **Stage:** M0 design, MVP diagnosis if validated, advanced changes post-MVP · [Issue #18](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/18)

**User story:** If a device has a DMA or transfer problem, Dolly searches a compatible database in `DOLLY:Plugins/Devices/` and shows the **known problem description, original evidence/reference, matched controller, driver and revision**, then suggests safe diagnostic steps without guessing values.

**Acceptance:** device/vendor documentation or carefully documented real hardware tests, database release/build ID, format/schema version, integrity checks, detailed hardware and driver matching, provenance/confidence, contradiction handling. Unmatched/ambiguous/unverified versions fall back to generic DMA help, not to universal unverified parameters. A verified database match never enables raw DMA operations by itself. Automatic profile selection requires independent runtime verification and explicit safety rules; no user-visible "safe" guarantee based solely on plugin text.

**Status:** initial profile matcher and sourced DMA advice composition are in source, with example synthetic profiles and tests; real curated hardware entries, native loader, versioned database package and GUI integration remain open.


## M0 integrity, boot rescue and controlled device configuration

### DOL-070 — Integralność programu i dodatków: wersja + CRC32

**Priorytet:** P0 dla poprawnego startu, P1 dla paczki wydaniowej · **Etap:** M0/MVP · [Issue #19](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/19)

**Decyzja:** **identyfikator wydania + suma kontrolna CRC32** bez podpisów cyfrowych. **Dla programu głównego wersja i CRC32 są zapisane w samym pliku wykonywalnym, bez zewnętrznego manifestu.** Numer wersji AmigaOS udostępniamy także poprzez standardowy znacznik `$VER:` zgodny z poleceniem `Version`. Po linkowaniu narzędzie wstawia sumę do ustalonego pola; podczas obliczania CRC32 to jedno pole traktujemy jako osiem zer ASCII. Dla dodatków sprawdzamy CRC32 i wersję przed załadowaniem. Dodatki dodatkowo weryfikują format/API.

**Program główny:** pakiet jest sprawdzany przed dystrybucją, a **sam główny program Dolly** po rozpoczęciu działania odczytuje swój rzeczywisty plik wykonywalny i sprawdza wersję, długość oraz CRC32 **przed udostępnieniem operacji dyskowych**. Program nie może samodzielnie udowodnić autentyczności własnego pliku; manifest z tej samej paczki chroni jedynie przed **przypadkowym uszkodzeniem** lub przypadkową podmianą, nie celowym atakiem.

**Dodatki:** błędne CRC32, inny rozmiar, niezgodne wydanie i niezgodne API skutkują wyłączeniem tylko zależnej funkcji oraz dokładnym ostrzeżeniem: ścieżka, przyczyna, konsekwencje i sposób naprawy. GadTools i core nadal startują. Baza urządzeń odrzucona za błąd CRC nie może ustawiać parametrów DMA.

**Stan:** przenośny streaming CRC32, generator i offline weryfikator manifestu, testy oraz logika odmowy użycia niezgodnych plików dodane do źródeł. Prototyp wewnętrznego pola CRC32 i procedury strumieniowej samokontroli jest gotowy, ale brak natywnego odnajdywania własnego pliku, integracji startowej i testu WinUAE. Nie powstanie osobny bootstrap ani runtime manifest programu głównego.

### DOL-071 — Minimalna dyskietka ratunkowa Dolly z GadTools

**Priorytet:** P2 · **Etap:** przygotowanie po M0, pełne wydanie w dalszym etapie · [Issue #20](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/20)

**Cel:** oddzielny wariant **Dolly Rescue**: maksymalnie mały program z obowiązkowym GadTools, podstawową diagnostyką i bezpiecznymi odczytami. Stworzyć powtarzalny proces przygotowania bootującej dyskietki DD 880 KiB lub obrazu ADF, mierzący miejsce na pliki i wymagania pamięci.

**Akceptacja:** ograniczyć zależności do minimum, nie dołączać dodatkowych GUI, ciężkich bibliotek, rozbudowanych baz i zbędnych katalogów. Wariant ma obsługiwać brakujące dodatki i CRC32/wersję. Uwzględnić wymagane komponenty AmigaOS i ich licencje — bez nieuprawnionej redystrybucji Workbencha/Kickstartu. Testy w WinUAE 68000/2.04 i na rzeczywistym komputerze. Nie deklarować, że cały pakiet się zmieści, dopóki nie zostanie zbudowany i zmierzony.

### DOL-072 — Wprowadzanie konfiguracji z baz urządzeń do ustawień Dolly

**Priorytet:** P1/P2 · **Etap:** M0 model propozycji, użycie po niezależnej walidacji sprzętu · [Issue #21](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/21)

**Cel:** baza kontrolerów (o potwierdzonym wydaniu/CRC32/API) może podpowiadać i przygotowywać **lokalne ustawienia Dolly**, zamiast ograniczać się do ogólnych porad. Zmiana pokazuje ustawienie przed/po, źródło wiedzy i wymaga zgody użytkownika.

**Ograniczenia:** w obecnym M0 dopuszczamy wyłącznie propozycję zmniejszenia lokalnego rozmiaru transferu — zgodną z rozmiarem sektora, limitem 64 KiB oraz dokładnie rozpoznanym modelem/sterownikiem/rewizją. Bez automatycznej zmiany Mask, ustawień AmigaDOS, RDB lub sprzętu; profil nigdy sam nie autoryzuje DMA. Dodać rollback, wykrywanie konfliktów, rozdzielenie danych obserwowanych od deklarowanych i testy realnych kontrolerów przed aktywacją automatyczną.

**Stan:** model propozycji i testy jednostkowe dodane do repozytorium; faktyczna aplikacja ustawień/GUI i walidacja kontrolera pozostają otwarte.


## Epic: RDB safety, media-capacity adaptation and recovery

### DOL-073 — Backup i Restore RDB (pełny obraz metadanych)

**Priorytet:** P1 · **Etap:** Backup: MVP po M0; Restore: MVP wyłącznie po pełnej weryfikacji zapisów · [Issue #22](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/22)

**Cel:** wykonać niezależną kopię wszystkich istotnych metadanych RDB i móc je odtworzyć po awarii lub błędnej konfiguracji. Backup to operacja odczytu; Restore to operacja zapisu wymagająca ścisłych zabezpieczeń.

**Zakres:** zachować surowe bloki i ich pierwotne offsety, strukturę `RDSK`, `PART`, `FSHD`, `LSEG`, `BADB` oraz bloki zarezerwowane/nieznane w granicach ustalonych podczas audytu; utrwalić pojemność, rozmiar bloku, geometrię, kontener whole-disk lub MBR `0x76`, checksummy i CRC32 kopii. Nie zakładać, że sam nagłówek RDSK stanowi kompletną kopię.

**Bezpieczeństwo:** Restore wymaga weryfikacji nośnika docelowego, kopii aktualnego RDB, podglądu planowanych zmian blok po bloku, jawnego potwierdzenia, zapisu z późniejszym odczytem weryfikującym, procedury odzyskiwania po przerwanym zapisie. Nie obiecywać atomowości. W przypadku niezgodnej pojemności nie wykonywać Restore bez osobnej, bezpiecznej analizy.

**Status:** Information zapisuje surową kopię zarezerwowanego obszaru RDB na obsługiwanym dysku oraz sektor LBA 0 dla klasycznego MBR z partycjami podstawowymi. Restore RDB ma ograniczoną ścieżkę offline dla ROM scsi.device i zgodnych metadanych RDSK/PART. Restore MBR oraz przywracanie metadanych na cele o zmienionym układzie pozostają otwarte.

#### Restore RDB i Restore MBR — wymagania przed wdrożeniem

- Zweryfikować format i integralność kopii, tożsamość urządzenia i jednostki docelowej, rozmiar sektora, pojemność oraz zgodność zakresów partycji. Ustalić procedurę dla zamontowanych woluminów i przerwania operacji.
- Przed zapisem pokazać urządzenie docelowe i zakres nadpisywanych sektorów. Wyjaśnić, że błędna lub niezgodna kopia może uniemożliwić rozruch albo dostęp do danych. Wyjaśnić, że kopia tablicy partycji nie obejmuje zawartości partycji.
- Zaplanować kopię bieżącej tablicy, świadome potwierdzenie po podglądzie zmian, odczyt weryfikujący po zapisie i procedurę odzyskiwania po błędzie. Uwzględnić, że Restore MBR nadpisuje również kod rozruchowy w LBA 0.
- **GPT — opcjonalne.** Rozważyć oddzielnie obsługę nagłówków i tablic GPT, w tym kopii zapasowej na końcu dysku i ich sum kontrolnych.

### DOL-074 — Wykrywanie RDB niezgodnego z rzeczywistą pojemnością nośnika

**Priorytet:** P0/P1 · **Etap:** M0 (model analizy), MVP (odczyt/diagnostyka) · [Issue #23](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/23)

**Cel:** wykrywać sytuacje po zapisaniu obrazu RAW na kartę SD/dysk o pojemności większej lub mniejszej od nośnika źródłowego. Porównać **faktyczną pojemność urządzenia lub kontenera** z deklarowaną geometrią RDB i zakresem wszystkich partycji.

**Klasyfikacja:** `zgodne`, `większy nośnik / końcowe miejsce niewykorzystane`, `mniejszy nośnik / wyjście partycji lub metadanych poza koniec`, `niespójna geometria`, `nieznane / brak wiarygodnej pojemności`. Raportować rozbieżności w bajtach, LBA i (gdy sensowne) cylindrach, z pochodzeniem każdego pomiaru.

**Pułapki:** RDB zapisany wewnątrz partycji MBR typu `0x76` musi być oceniany według granic **tego kontenera**, a nie swobodnego obszaru całej karty; hybrydowy MBR+RDB, inne systemy plików, bloki zarezerwowane i nieznane obszary mają być uwzględniane. Nie nazywać obszaru „wolnym do zapisu”, dopóki nie wykluczono istniejących danych. Ostrzeżenie i bezpieczne porady w Information/CLI/GadTools 640×256.

**Status:** backlog, **brak nowej implementacji**; wykorzystać obecny parser RDB i częściowy audyt kolizji.

### DOL-075 — Dopasowanie RDB do większego nośnika bez zmiany istniejących partycji

**Priorytet:** P1 · **Etap:** po ukończeniu DOL-073 i DOL-074; MVP tylko po dowiedzeniu bezpieczeństwa, w przeciwnym razie późniejszy etap · [Issue #24](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/24)

**Cel:** po odtworzeniu mniejszego obrazu RAW na większym urządzeniu w sposób kontrolowany poprawić odpowiednie parametry geometrii/zakresu RDB, aby **udostępnić dotychczas niewykorzystaną końcową pojemność jako przestrzeń nieprzydzieloną** za ostatnią partycją.

**Zasady:** istniejące partycje, ich początki/końce i dane pozostają nietknięte; **nie powiększać automatycznie** ostatniej partycji ani systemu plików. Obowiązkowo: audyt układu, uwzględnienie zaokrąglenia do cylindrów, reserved RDB area, ograniczeń sterownika i granic MBR; kopia RDB, podgląd „przed/po”, jawna zgoda, zapis sum kontrolnych RDB i weryfikacja po zapisie. Nie zwiększać zagnieżdżonego RDB poza partycję MBR; rozszerzenie kontenera MBR stanowi odrębną operację.

**Status:** backlog, **bez implementacji i bez zgody na wykonywanie zapisów w M0**.

### DOL-076 — Redukcja partycji z zachowaniem danych dla mniejszego nośnika

**Priorytet:** P2 · **Etap:** **wyłącznie po MVP** · [Issue #25](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/25)

**Cel:** w przyszłości umożliwić migrację obrazu RAW na mniejszy dysk/kartę przez rzeczywiste zmniejszenie partycji i, gdy trzeba, bezpieczne przemieszczenie bloków danych oraz przebudowanie metadanych obsługiwanego systemu plików.

**Warunki:** nie sprowadzać redukcji do zmiany `de_HighCyl` w `PART`; bez analizy wszystkich bloków użytych, katalogów, plików, bitmap i struktur filesystemu spowodowałoby to utratę danych. Wymagać zdrowego, obsługiwanego, niezamontowanego wolumenu, silnie zalecanej pełnej kopii (możliwej do pominięcia po osobnym potwierdzeniu ryzyka), trybu dry-run, wykonalnego planu relokacji, potwierdzenia użytkownika i możliwości odzyskania po przerwanym zapisie. Osobna implementacja dla OFS/FFS i dla ewentualnych filesystemów pluginowych; nie obsługiwać nieznanych systemów plików przez zgadywanie.

**Status:** backlog badawczo-rozwojowy, **post-MVP**.

### DOL-077 — Audyt bitmap i odwołań do bloków poza fizycznym zakresem nośnika

**Priorytet:** P1 jako osobny inspektor tylko do odczytu; P2 jako zależność DOL-076 · **Etap:** MVP wyłącznie jeśli zweryfikowany; rozbudowa po MVP · [Issue #25](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/25)

**Cel:** stwierdzić, czy bitmapy alokacji i faktyczne struktury filesystemu zawierają wpisy lub referencje do bloków **poza fizyczną pojemnością nośnika** albo poza rozważanym, mniejszym rozmiarem partycji.

**Wymagania:** analizować osobno deklarowane granice `PART`, zakres bitmapy, bloki oznaczone jako zajęte, rzeczywiste odwołania z nagłówków plików/katalogów/list rozszerzeń oraz bloki metadanych i samej bitmapy. Raportować stany: `alokacja poza granicą`, `referencja poza granicą`, `bitmapa niespójna`, `nie można zbadać`. **Sama bitmapa z wolnymi bitami nie dowodzi braku danych**, zwłaszcza przy błędach lub nieobsługiwanym filesystemie. Brak zapisu w pierwszym etapie, testy na syntetycznych OFS/FFS i uszkodzonych obrazach, ostrzeżenia o niepewności.

**Status:** backlog, **brak implementacji**.


### DOL-078 — Proponowanie obrazu bezpieczeństwa przed każdą operacją destruktywną

**Priorytet:** P0 dla wszystkich przyszłych funkcji zapisujących · **Etap:** M0 — kontrakt, później integracja z operacjami zapisu · [Issue #26](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/26)

**User story:** Przed potencjalnie destruktywną zmianą Dolly proponuje wykonanie kopii/obrazu **modyfikowanego obiektu**: RDB, partycji, wolumenu, kontenera MBR lub całego dysku — z wyjaśnieniem, co dokładnie obejmuje kopia i co będzie można z niej odtworzyć.

**Kryteria akceptacji:**
- Określić rzeczywisty zakres modyfikacji (LBA, bajty, urządzenie) i minimalny **wystarczający** zakres kopii. Dla zmiany metadanych RDB zalecana kopia RDB; dla redukcji/relokacji danych — zalecany pełny obraz danych, których zmiana może dotknąć.
- W komunikacie podać szacowaną wielkość i miejsce zapisu; nie dopuścić do zapisu kopii na obszar, który operacja nadpisze. Gdy nie da się ustalić niezależności celu — odmówić ryzykownej operacji.
- Tworzyć kopię strumieniowo, weryfikować jej długość i CRC32 (w miarę możliwości ponownie odczytać plik z nośnika docelowego). Błąd, brak miejsca, przerwanie, niezgodna suma albo niekompletny obraz powodują silne ostrzeżenie, możliwość ponowienia kopii lub wybrania innej lokalizacji; użytkownik może również **świadomie kontynuować bez kopii** po dodatkowym potwierdzeniu ryzyka.
- **Każda kopia jest opcjonalna**, także przy Restore RDB, przebudowie RDB oraz relokacji/redukcji partycji. Domyślnie proponujemy wykonanie kopii, z silnym zaleceniem; pominięcie wymaga osobnego świadomego potwierdzenia możliwości nieodwracalnej utraty danych. Brak kopii nie znosi pozostałych kontroli bezpieczeństwa.
- Komunikaty wyjaśniają konsekwencje, zawierają instrukcję odzyskania danych, są dostępne w CLI oraz GadTools (640×256, Topaz/8) i nie pozwalają przypadkowo pominąć ostrzeżenia, ale zawsze oferują świadomy wybór kontynuacji bez kopii.
- Działa jako wspólny mechanizm dla wszystkich przyszłych zapisów; **nie przerywa ani nie opóźnia operacji wyłącznie odczytowych**.

**Zasada:** backup jest mocno zalecany, lecz nigdy nie jest obowiązkowym warunkiem uruchomienia operacji. Można kontynuować bez kopii po osobnym potwierdzeniu. **Stan:** wymaganie i Issue zapisane; **brak implementacji oraz testów sprzętowych**. Nie włączać zapisu na urządzeniach w M0.


## Epic: Montowanie obrazów i wirtualne napędy

### DOL-079 — Montowanie obrazów pod AmigaOS 3.2+ przez trackfile.device

**Priorytet:** P1 · **Etap:** MVP po dopracowaniu M0 i natywnego GUI · [Issue #27](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/27)

**Cel:** montować obrazy utworzone lub odczytane w Dolly jako wirtualne dyskietki, korzystając z wbudowanego w AmigaOS 3.2 mechanizmu **`trackfile.device` / `DAControl`**, bez dodatkowego sterownika na tym systemie.

**Zakres formatów:**
- **ADF i zgodne surowe obrazy dyskietek RAW** — montaż bezpośredni dopiero po potwierdzeniu geometrii i zgodności z systemowym mechanizmem ADF.
- **XAD** — rozpakowanie kompatybilnego archiwum/obrazu do tymczasowego, poprawnego ADF; nie zakładać, że `trackfile.device` rozumie XAD bezpośrednio. Wymagany opcjonalny obsługiwany dekompresor.
- **IFF DOLY** — strumieniowa ekstrakcja/reonstrukcja do ADF wyłącznie wtedy, gdy zawartość rzeczywiście reprezentuje obsługiwaną dyskietkę; błędy sektorów, niekompletne zakresy i dane odzyskane nie mogą być ukrywane.
- **RAW/HDF całych dysków i RDB** — osobny przypadek badawczy; wbudowana obsługa ADF w OS 3.2 **nie dowodzi** obsługi obrazów dysków twardych.

**Działanie:** przed montażem sprawdzić wersję AmigaOS, obecność `trackfile.device`/`DAControl`, typ obrazu, geometrię i możliwość bezpiecznego przygotowania pliku tymczasowego. Zaimplementować montowanie, wykrycie nazwy jednostki, wysuwanie/odmontowanie, kontrolę zajętego wolumenu i usuwanie plików tymczasowych dopiero po potwierdzonym odmontowaniu. Domyślnie chronić obraz źródłowy przed zapisem; jeśli backend nie umożliwia gwarantowanego montażu tylko do odczytu, używać odrębnej kopii roboczej z jasnym komunikatem. Odrzucać niekompletne obrazy bez ukrywania ryzyka.

**GUI:** GadTools 640×256 i Topaz/8, czytelny komunikat o nieobsługiwanym typie/niedostępnym komponencie, podpowiedź co zrobić; brak ReAction/MUI w MVP.

**Status:** wyłącznie backlog, **nie zaimplementowano montowania ani jego testów w WinUAE**. Oficjalne możliwości OS 3.2 potwierdzone jedynie dla ADF: [Hyperion — AmigaOS 3.2](https://www.hyperion-entertainment.com/index.php/where-to-buy/direct-downloads/327-amigaos-32).

### DOL-080 — Wirtualne napędy w starszych AmigaOS (po MVP)

**Priorytet:** P2 · **Etap:** **wyłącznie po MVP** · [Issue #28](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/28)

**Cel:** opracować opcjonalne backendy montowania dla AmigaOS 2.04–3.1, analizując m.in. **`fmsdisk.device` (FMS)** i **`diskimage.device`**, w zależności od wymaganej wersji systemu oraz CPU. Nie uzależniać podstawowego programu od tych sterowników i nie instalować ich bez pytania. Niektóre wersje `diskimage.device` wymagają MC68020+, dlatego nie można automatycznie założyć zgodności z bazowym MC68000.

**Zakres:** rozpoznanie API i licencji, niezależne sterowniki (lub adaptery), montowanie i odmontowanie ADF/RAW, konwersja XAD/DOLY tylko tam, gdzie możliwa, osobne wsparcie HDF/RDB jeśli sterownik rzeczywiście je obsługuje. Przy braku mechanizmu wyświetlać jasny komunikat o niedostępnej funkcji i kontynuować normalne działanie Dolly.

**Status:** backlog post-MVP; brak implementacji.


## M1.35 — operacje kontekstowe i dalszy rozwój kopiowania (listopad 2026)

### DOL-081 — File → File: kopiowanie obrazów i konwersja między formatami

**Priorytet:** P1 · **Etap:** po stabilizacji selektorów i backendu zapisu · **Status:** backlog, bez konwersji w M1.35.

**Cel:** umożliwić użycie pliku jako Source i jako Destination w operacji Copy. Dwie osobne ścieżki działania: wierne kopiowanie pliku oraz konwersja formatów obrazów, gdy parser wejściowy i writer wyjściowy obsługują dany format. Kandydaci: RAW, HDF z/bez RDB (rozróżniać znaczenie struktury), ADF oraz IFF DOLY. Sama zmiana rozszerzenia nigdy nie jest konwersją.

**Warunki:** wykrycie formatu z zawartości, możliwość ustawienia wyjściowego formatu, walidacja pojemności/geometrii, obsługa błędów i przerwania bez uszkodzenia źródła, wykrywanie tej samej ścieżki, bezpieczny plik tymczasowy i zatwierdzenie dopiero po ukończeniu. Unsupported/incompatible format => jawne odrzucenie. W pierwszym kroku GUI pokazuje File → File w Copy, natomiast silnik pozostaje demonstracyjny.

### DOL-082 — Jawny wybór metody kopiowania

**Priorytet:** P1 · **Etap:** przed wdrożeniem faktycznego kopiowania · **Status:** backlog.

**Cel:** po wyborze Source i Destination użytkownik wybiera metodę: domyślnie sektor-po-sektor (Raw/Exact), opcjonalnie pomijanie pustych bloków / sparse (tylko gdy semantyka formatu na to pozwala), w przyszłości kopiowanie użytych bloków (wymaga zweryfikowanego filesystemu). Dla File → File rozdzielić Exact copy i Convert image; wybór metody nie może sugerować możliwości, których odpowiedni backend nie posiada.

**Warunki:** metoda dobierana i weryfikowana przez niezależną macierz możliwości backendów, niezależne od typu operacji Retry/Verify, weryfikacja zgodności rozmiaru i struktury, blokada nakładających się zakresów, wyraźne ostrzeżenia dla destrukcyjnych operacji Berserk. Opcje niewspierane pozostają nieaktywne; UI nie uruchamia niezaimplementowanej metody.

### DOL-083 — Disk Vet: source-only punkt wejścia do DiskDoctor

**Priorytet:** P1 · **Etap:** po implementacji analizy i planowania napraw · **Status:** w M1.35 tylko pozycja Operation i Source Cycle.

**Cel:** nowa żartobliwa nazwa interfejsowa **Disk Vet** z opisem "filesystem first aid", powiązana z istniejącym epikiem DOCTOR (m.in. DOL-037 oraz DOL-038). Dopuszczalne wskazanie Source jako Physical, Partition, Logical lub plik obrazu. Destination nie jest wymagane w obecnym szkielecie. Docelowo możliwy bezpieczny recovery na inny nośnik, ale wyłącznie jako osobny, zatwierdzony workflow.

**Warunki:** w M1.35 Start dla Disk Vet bezwarunkowo wyłączony; żadnych zapisów, napraw ani fałszywych raportów. W przyszłości wymagane odczytowe rozpoznanie FS, podgląd planu napraw, kopia bezpieczeństwa, świadoma zgoda przed zapisem.

### DOL-084 — Centralna polityka Operation → Source/Destination i Berserk

**Priorytet:** P0 dla GUI · **Etap:** M1.35 oraz późniejsze rozszerzenia · **Status:** M1.35 implementuje filtrowanie dla Normal.

**Cel:** zachować GadTools Cycle Operation na górze głównego okna, a Source/Destination Cycle budować z maski dozwolonych DollyEndpointMode; dokładne mapowanie indeksu Cycle na identyfikator trybu. W Normal: Copy Unit→Unit, Partition→Partition, Logical→Logical, File→File; Restore File→Unit/Partition; Create image Unit/Partition/Logical→File; Scan i Inventory source-only; Disk Vet source-only. Destination pozostaje niedostępne, dopóki Source nie wybierze zgodnego typu.

**Warunki:** istniejące niezgodne wybory zachować do poprawienia, ale blokować Start; nie usuwać ich po zmianie Operation. Berserk jest na razie wyłącznie parametrem polityki (bez przełącznika w GUI i bez zezwolenia na zapis). W przyszłości jawne potwierdzenia operacji wyjątkowych oraz sprawdzanie geometrii, wspólnych zakresów i aliasów urządzeń.

### DLRP — otwieranie checkpointów i wznawianie operacji

[Issue #73](https://github.com/tomaszkmarcinkowski-alt/dolly-amiga/issues/73)

- `Project > Resume operation...` supports version 1 single-file Create
  Image and version 2 Restore and sector-copy checkpoints.
- Consider a stronger media identifier for a future checkpoint version,
  especially when the failed batch overwrites the final destination anchor.

### Review IFF library usage

The classic `iffparse.library` API is available from AmigaOS V36. It
handles IFF structure, padding, and final lengths for ordinary
streams. DLRP still needs Dolly's field, range, and CRC checks.
Resuming a partly written DOLY also needs the exact committed
boundary and writer state from the checkpoint. The documented
library API offers ordinary stream parsing and writing. Supporting
that recovery model would require a Dolly-specific adapter while
the desktop tool still needs the portable implementation.

Keep the shared code for DLRP and DOLY. This decision is based on
format behavior and portability. Comparative memory and I/O
measurements remain open. [Classic API examples](https://wiki.amigaos.net/wiki/IFF_Source_Code)
[Stream handling](https://wiki.amigaos.net/wiki/IFFParse_Library)
[Chunk writing](https://wiki.amigaos.net/wiki/Writing_IFF)


### Diagnostyczna sonda ATA/SCSI poza sterownikiem

**Status:** opcjonalne, odłożone do czasu zakończenia prób konfiguracji
dysków i emulatorów. Rozważyć osobną sondę tylko do odczytu dla
wbudowanego ATA A600/A1200, uruchamianą w środowisku zapewniającym
wyłączność na kanał IDE. Porównać surowe pola CHS/LBA z ATA IDENTIFY
z READ CAPACITY(10), wynikiem TD_GETGEOMETRY i metadanymi RDB.
Dla natywnego SCSI ocenić potrzebę osobno dla konkretnych kontrolerów.

## Dolly desktop image tools

The `dolly-image` CLI prototype and a Windows, macOS and Linux CI matrix
are available. Conversion and joining of an image larger than 4 GiB
passed on Linux. Validation on the other platforms and a graphical
application remain planned.

- Provide a Windows, macOS and Linux application to convert, split, join and verify RAW/HDF and IFF DOLY images.
- Use IFF DOLY for split images and share Dolly's manifest format. Preserve sector order and limit each file, including headers, to 2 GiB minus one byte.
- Validate completeness, member order, lengths and checksums. Verify the complete round trip above 4 GiB in both directions between Dolly and the desktop tool.


### Resume Smart Copy from DLRP

Record the approved range plan and position in the current range, or
verify both by analyzing the source again on resume. Smart Copy's
copied byte count alone is insufficient to locate its cursor.

### Operation summaries

Surface Scan, Create Image, all Copy modes and Restore Image display
a result after a started operation completes, stops or fails. The
result includes both endpoints, processed sectors and bytes, and the
counters applicable to the operation. Information shows export
sizes for Backup RDB and Backup MBR and separate comparison,
verified-write and final verification counters for Restore RDB.

### Operation time and transfer rate

The main window and Sheep Counter show elapsed time and the live
payload rate when there is room. The result records elapsed time,
active time and the average payload rate. Create Image also reports
the output file size. FS-UAE exercised both progress wells with
Topaz 9, and host tests cover the caption width thresholds. Native
timing during split-part recovery and checks with proportional fonts
remain open.

### Destination mounting after a write

Collect independent Rename and Keep decisions for RDB names and volume
labels. Offer **Mount destination volumes** in the final summary, with
its initial state controlled by Settings.

Use the verified target's DosEnvec and a compatible handler from
FileSystem.resource. Check the current DOS list for collisions and an
existing handler covering the same range. Report mounting independently
of the copy result. The initial scope is supported OFS/FFS partitions.

### Filesystem health check before resize

Implement after Disk Vet provides a filesystem analysis and repair module.
Run its read-only health check on the source filesystem before resizing
and show the result in Warning Review. Provide a **Skip** button for the
current operation and a **Skip filesystem health check before resize**
control in Settings, disabled by default. Record a skipped check in the
operation summary. Keep the resize format and bounds checks mandatory.

### Adapt destination RDB partition settings before copying

Smart Copy and Clone and resize show an eligible layout mismatch in
Destination RDB plan. The preview stages the PART in memory and checks
the exact DosType handler's FSHD/LSEG chain. **Apply RDB** is available
for supported ROM scsi.device targets on a unit separate from the
source. It requires a ten-second approval, a verified backup and an
offline target. The update writes and verifies the single PART sector,
then verifies the full reserved RDB area. Dolly attempts a verified
rollback if the write fails and the rest of the RDB and unit state
still match. Restore RDB accepts the recovery image for the inverse
single-PART change.

Qualify backup, application, rollback, mount and boot on disposable
RDB images. Different physical block settings (`de_SizeBlock`), sector
origin or reservations remain outside the supported plan. The user
reselects the destination after applying the metadata change and starts
the copy separately. The existing destination filesystem may be
inaccessible until then.

### ShapeShifter HFS and HFS Plus media

Use the [ShapeShifter media assessment](SHAPESHIFTER_HFS_RESEARCH.md)
to scope read-only recognition and equal-size FileDisk/DeviceDisk
round trips first. Test complete Apple Partition Map disks separately.
Prototype resizing on staged copies after the equal-size round trip
is verified in a Macintosh guest.

A flat HFS Standard FileDisk maps to a dedicated RDB partition used as
a ShapeShifter DeviceDisk; it needs no inner Apple Partition Map or
on-disk Macintosh driver. Keep any explicitly selected virtual SCSI disk
layout separate from this flat path. For whole Apple disks and their
on-disk driver, see [DOL-087](#dol-087--macintosh-kopiowanie-obrazów-partycji-shapeshiftera-i-całych-dysków).
Use the existing Amiga device and unit for raw I/O bounded to the
selected RDB partition; no AmigaDOS mount or additional Amiga driver
is required for the flat path.

Before import, probe the destination filesystem with read-only I/O and
require approval in Warning Review before overwriting the RDB partition.
Show the detected filesystem or probe result and reuse the existing
ten-second destructive confirmation.

### PFS and SFS copy and resize support

After Alpha 3.9, finish the remaining resize and runtime mount work with
the currently supported block sizes first. Qualify additional filesystem
block sizes after those gaps are closed.

Read-only allocation previews in **Clone and resize** and **Smart Copy**
cover bounded PFS bitmap indexes and SFS/0 version 3 roots. Smart Copy
reports merged range counts and checks the selected destination.
See [the AmiPart review](AMIPART_REVIEW.md).
Smart Copy writes supported PFS/3 layouts with 512-byte blocks and
compact or super-index bitmaps, with optional destination relabeling
and mounting. Extend native qualification to additional ROM and
controller configurations. Equal-size SFS/2 Smart Copy is qualified with the 512-byte
version 4 layout and SmartFilesystem 1.279 under AROS m68k. Extend the
test matrix to larger block sizes and images with files over 4 GiB.
Qualify SFS/2 growth and shrink with more layouts.
Qualify SFS/2 relabeling and runtime mounting
with other handler versions and configurations. Investigate safe shutdown
of a mounted SFS/2 destination when its handler refuses ACTION_DIE.
SFS/0 Smart
Copy requires a clean transaction marker and stages both roots for a move.
Qualify Smart Copy with other block sizes and controller configurations.
Its SFS/0 mount option uses a resident handler and checks the destination
label, including labels assigned by the optional rename step. Use the
PFS/3 resize preview to check allocation, index limits, the reserved
bitmap and deleted-file references. PFS/3 staging adds and removes
bitmap pages and indexes without converting between compact and
super-index mode. Qualify Smart Copy and resize of volumes with stored geometry in the
AmigaOS batch. PFS/2 has a read-only allocation review with 512- to
4096-byte filesystem blocks. Qualify it with volumes formatted by PFS3AIO 20
before adding a PFS/2 writer. Test the optional large-file mode
separately. PFS3AIO stores a format-time DosEnvec in the root
extension and can import its geometry through HighCyl on a zero-LowCyl
mount. For nonzero-LowCyl RDB partitions, Smart Copy and resize validate the
destination DosEnvec and update the stored geometry in the copy.
See [PFS3AIO geometry loading](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/volume.c#L1060-L1089).
The flat-image qualification distinguishes the handlers. PFS3AIO 19.2
required a matching Mountlist, while PFS3AIO 20.0 built from the
referenced revision mounted a flat clone with a stale HighCyl. Keep
zero-LowCyl support scoped to a future flat-image resize workflow.
An RDB partition clone must leave the reserved RDB region intact.
Extend qualification of the native
PFS/3 resize writer, relabeling and runtime mounting beyond PFS3AIO 19.2
on Kickstart 37.350 under FS-UAE.
The native SFS/0 resize prototype adds and removes consecutive bitmap
pages. It can relocate the bitmap into the added space during growth
or into consecutive free blocks in the retained area during shrink.
Qualify SFS/0 shrink with other handler versions and recycle-bin layouts.
Extend qualification of SFS/0 resize relabeling and runtime mounting
beyond SmartFilesystem 1.279 on AROS m68k under FS-UAE.
Disk Vet remains deferred.

### Optional SFS recycle-bin purge before resize

Warning Review already reports the recycled file count and allocated
size. A blocked SFS/0 v3 or SFS/2 v4 shrink can verify extent placement
with bounded directory chains and bounded trees for extents and objects.
The review also compares the minimum sizes implied by block placement
before and after removing the verified file data alone. Dolly can stage
the direct purge and resize for bounded multi-level object and extent
indexes, up to 16 linked administrative map blocks with 32-block records,
and recycle directories with an allocated hash table. Qualify layouts
beyond the current map, index and directory limits. The working-copy
path remains available when the direct layout checks fail.

Keep recycled files by default. For the working-copy path, use the native
SFS handler to purge the bin on the isolated copy, then recheck its clean
transaction marker and run the resize planner again. Preserve the source
volume even if the user opts in. Use the filesystem's normal deletion
path so directory records, extent ownership and allocation counters stay
consistent.

The desktop `prepare-sfs-purge` command creates and verifies a
separate working image when the source analysis shows a potential
benefit. Its verified per-file plan records the object identity,
logical length, allocated blocks and blocks obstructing the shrink.
Use this plan to identify the handler's deletion targets on the
working copy. `check-sfs-purge` checks a full offline working image or a
flat partition image relocated to zero, verifies the block changes and
stages the proposed shrink in memory. Full disk copies require identical
lengths and bytes outside the selected partition. `finish-sfs-purge`
can export the staged volume to a new, read-back-verified RAW partition
image. Native **Clone and resize** can save a verified flat working file
and later open it under an exclusive DOS lock after a manual purge.
Automate handler attachment, deletion and shutdown once Dolly has an isolated file-backed device
that works on the supported AmigaOS versions. The published
[`diskimage.device` HDF port](https://aminet.net/package/disk/misc/diskimage.m68k-aos)
52.35 requires AmigaOS 3.0 or newer and a 68020-class CPU. On AROS
m68k, raw attach, write, readback and eject worked with a device
handle held throughout. SmartFilesystem 1.279 mounted the flat
partition image and removed the recycled file, but refused
`ACTION_DIE` after a successful flush and inhibit. Require a
verified handler shutdown before ejecting the working image or
using it as a resize source. AmigaOS 2.04 needs separate coverage.
See the [driver and handler test](TEST_MATRIX.md#sfs-working-image-device-and-handler-lifecycle).
[`filedisk.device` as shipped with ImageMount](https://aminet.net/package/disk/misc/ImageMount)
keeps the virtual mount until reboot and does not supply the required
detach step. [FileMount 1.21](https://aminet.net/package/disk/misc/filemount121)
depends on exposing a contiguous FFS file through its underlying
physical driver. [FMS 5.01](https://aminet.net/package/disk/misc/fmsdisk)
documents virtual floppy units under a shared FMS: assign.

SmartFilesystem 1.279 on AROS m68k can permanently delete individual
files from `.recycled`. The single-file fixture finished at TROK and
the host planner verified the lower minimum size. Another fixture
retained TRST even after successful ACTION_FLUSH and Inhibit and a
restart. Keep that case blocked until a handler-supported procedure
for reaching a clean marker has been qualified. See the [test matrix](TEST_MATRIX.md#sfs2-handler-mediated-recycle-bin-purge).

In Warning Review, show the number of recycled files, estimated total
recoverable space, verified reclaimable space at or beyond the proposed
end root, and current and projected minimum destination sizes. Report
whether the selected destination would fit and explain any remaining
blockers, such as live data or metadata beyond the boundary. Use estimates
only where marked and offer purge only after establishing which blocks
it would reclaim. Require explicit confirmation of permanent removal
from the working copy and preserve the normal destination overwrite
review. Treat PFS deleted-file entries as a separate case because their
references can point at blocks already reused by live files.

PFS3AIO tests deleted-file data extents against the allocation bitmap.
When an extent has been reused, the handler clears the deleted entry
and releases its anode chain for reuse. The reused data blocks retain
their allocation. Dolly's resize preflight reports entries pointing to
allocated data separately from entries extending past the destination.
The resize preflight detects shared chains among deleted entries and
checks ordinary and rollover files in allocated directory blocks when
it finds reused or out-of-range deleted references. Deleted-file chains
may not use reserved anodes. The preflight counts special entries whose
ownership it has not checked. The preflight also attempts a bounded
walk from the root directory anode and reports an incomplete walk.
Qualify nested directories and account for special entries and hard
links before using these checks as proof of exclusive ownership.
For a destination-only cleanup during resize, prove
that each anode to release belongs exclusively to the discarded entry.
Treat data-block overlap as expected after reuse and shared anode IDs
or an incomplete ownership check as reasons to block the cleanup.
Verify that an affected entry disappears, an unaffected deleted file
remains recoverable, live files retain their contents and the source
image retains its SHA-256. Qualify compact and split anode numbering.
See [PFS3AIO deleted-file validation](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/directory.c#L4851-L4886)
and [anode release](https://github.com/tonioni/pfs3aio/blob/4db84fb19c7f602d3b48f476a80fd0fc5b2fd6f0/anodes.c#L557-L582).

### Load filesystem modules on demand

Optional modules use `DOLLY:Plugins/*.plugin` and embedded descriptors.
Dolly loads the selected Amiga HUNK segment with `LoadSeg()` and owns raw
I/O and write approval. The [plugin ABI](PLUGIN_API.md) is in use by
`ffs.plugin` and by `pfs.plugin` for Smart Copy and resize, and by
`sfs.plugin` for Smart Copy and resize, including recycle-bin recovery.
Verify discovery and the complete
load/release lifecycle on AmigaOS 2.04 and MC68000, and measure executable
size, package size and memory with each module unloaded and in use.

### About window

Implemented under **Project > About**. The information view reuses the
resizable Warning Review window and reports the Dolly build, detected CPU,
free memory, and compatible plugins discovered at startup. It reports each
plugin's embedded revision and current load state. Opening About leaves
plugin load state unchanged.

### DOL-085 — Research i zewnętrzny rejestr obejść dla sterowników dyskowych

**Status:** backlog. Niezależne od domknięcia Unformat. Nie wprowadzamy
listy dozwolonych sterowników w Disk Vet.

1. Zebrać udokumentowane lub odtwarzalne problemy ze stabilnością I/O.
   Zacząć od wymagań DMA (Chip/Fast RAM, 24-bitowe adresowanie, maska,
   wyrównanie i przekroczenie granicy bufora), `MaxTransfer` i ograniczeń
   rozmiaru pojedynczego żądania. Dodatkowo sprawdzić, gdzie ma to znaczenie,
   zgodność 32/64-bitowych komend i zachowanie buforowania oraz flush.
   Dla każdego problemu zapisać źródło, objaw, dotknięte operacje i zakres:
   kontroler, rewizja sprzętu, nazwa i wersja sterownika, firmware i AmigaOS.
   Wyraźnie rozdzielić wyniki WinUAE, sprzętu i niezweryfikowane zgłoszenia.
2. Utworzyć wersjonowany rejestr w osobnym pliku danych, aktualizowanym
   niezależnie od binarki Dolly. Każdy wpis ma mieć warunek dopasowania,
   opis problemu, sprawdzone obejście, źródło i poziom weryfikacji. Oprzeć
   projekt na [istniejącym prototypie profili DMA](DMA_SAFETY.md#source-grounded-controller-guidance-dol-069).
   Brak wpisu, niejednoznaczność albo niepoprawny plik nie zmieniają
   domyślnej ścieżki I/O. Zweryfikowany wpis może dostarczyć ostrzeżenie
   lub ograniczenie dla konkretnej konfiguracji; nie omija wspólnych
   kontroli i nie przyznaje uprawnienia do zapisu.

**Warunek ukończenia:** da się rozróżnić wersję dotkniętą od niedotkniętej;
testy pokrywają dopasowanie, brak dopasowania, konflikt wpisów, błędny plik
i podanie źródła zastosowanego obejścia w logu.

### DOL-086 — Clone and resize: klonowanie na mniejszy obiekt z realokacją danych

**Status:** adaptery relokacji są w Clone and resize dla obsługiwanych
układów OFS/FFS, PFS/3, SFS/0, SFS/2 i HFS Standard. Kandydat Alpha 13
poszerza zakres o większe bloki OFS/FFS, większe wolumeny PFS/3,
wielopoziomowe drzewa SFS oraz ścieżkę HFS Standard poza 4 GiB.
Narzędzia hostowe obsługują także dopasowane płaskie obrazy. Nowe
warianty muszą przejść oddzielne testy właściwych ścieżek przed wydaniem.
Geometrie, dla których nie można niezależnie potwierdzić własności
bloków lub bezpiecznego zapisu, pozostają zablokowane.
Zobacz [mechanizm relokacji](BLOCK_RELOCATION.md). To nie jest
konwersja między systemami plików ani kasowanie plików, by zwolnić miejsce.

Klonowanie ma być możliwe także wtedy, gdy aktywne dane wykraczają poza
nowy koniec wolumenu, o ile mieszczą się wraz z metadanymi systemu plików
w dostępnym miejscu obiektu docelowego. Dolly ma przed zapisem policzyć
minimalny rozmiar, zaplanować przeniesienie zajętych bloków do wolnych
zakresów w nowych granicach i przebudować odwołania, mapy przydziału oraz
metadane zależne od rozmiaru. Sam licznik wolnych bloków nie wystarcza:
plan musi uwzględniać geometrię, fragmentację i wymagania metadanych.
Gdy relokacja nie jest potrzebna, zachowujemy dotychczasową ścieżkę.
Przy braku miejsca lub niepewnej własności bloków odmawiamy przed zapisem.

**Warunek ukończenia:** dla każdego wariantu odtworzyć klon z danymi poza
nową granicą, potwierdzić zgodność treści i metadanych oraz poprawność
map przydziału, a dla zbyt małego celu wykazać odmowę bez modyfikacji.
Źródło i obszary poza celem pozostają nietknięte.

### DOL-087 — Macintosh: kopiowanie obrazów, partycji ShapeShiftera i całych dysków

**Status:** wybór i eksport wolumenu APM, kopiowanie do płaskiej partycji,
klon całego APM oraz budowa dysku z FileDisk lub DeviceDisk są wdrożone.
WinUAE potwierdził klon na większy cel oraz DeviceDisk → cały dysk APM;
poprzedni build potwierdził też rozruch Mac OS 8.1 przez Direct SCSI.
Zakres zapisu całej mapy: niehybrydowe APM i sektory 512 B.
Zakres: Mac OS do 8.1 włącznie, nośniki używane w ShapeShifterze. Wykorzystać istniejące Copy/Create Image/Restore Image
i jedną wtyczkę HFS. Nie zmieniać zakresu DOL-086.

- Pozwolić kopiować w obie strony między plikiem obrazu Macintosha,
  dedykowaną partycją Amigi używaną jako DeviceDisk i całym dyskiem.
  Rozpoznawać płaski FileDisk oraz obraz całego dysku z Apple Partition
  Map (APM). Przy przejściu od dysku/APM do płaskiego celu wybierać
  konkretny wolumen; odróżnić ekstrakcję wolumenu od klonowania całej
  mapy z partycjami. Nie usuwać ani nie scalać partycji automatycznie.
- Rozróżnić płaski wolumen udostępniony jako FileDisk lub DeviceDisk
  od całego dysku Macintosh wystawionego gościowi jako SCSI. Dla dysku startowego SCSI
  zachować przy klonowaniu lub prawidłowo zbudować Driver Descriptor
  Map, APM i partycję z kompatybilnym sterownikiem `Apple_Driver*`.
  Nie dokładać tego sterownika do płaskiego DeviceDisk. Zweryfikować
  zgodność i prawa do dystrybucji; bez odpowiedniej licencji użyć
  jawnie wskazanego kompatybilnego sterownika z nośnika użytkownika
  albo odmówić utworzenia wariantu startowego.
- Przed zapisem potwierdzić typ, geometrię, granice i zawartość celu.
  Zmiana mapy całego dysku wymaga osobnego Warning Review. Ścieżka
  partycyjna nie modyfikuje zewnętrznego RDB ani sąsiadów.

**Warunek ukończenia:** przejścia w obie strony między trzema typami na
kopii testowej, z niezależnym porównaniem wolumenów i mapy przy klonie
całego dysku. Oddzielnie sprawdzić odczyt i zimny start Mac OS 8.1
w ShapeShifterze dla DeviceDisk i całego startowego dysku SCSI.
Brak zgodnego sterownika lub zbyt mały cel nie może skutkować zapisem
w wariancie startowym.

### DOL-088 — Information: zmiana folderu startowego Classic Mac OS

**Status:** Bless w miejscu dla FileDisk, partycji RDB/DeviceDisk i
wolumenów na dyskach oraz obrazach APM. Przy kilku wolumenach Apple_HFS
Dolly prosi o wybór. HFS Standard zmienia główny MDB; czyste
HFS+/HFSX bez dziennika zmieniają wyłącznie metadane Classic w głównym
nagłówku. Bez zmiany blessingu OS X i bez obietnicy startu HFS+/HFSX
na 68k. Testy nośników wykonujemy na kopiach.

**Warunek ukończenia:** na kopii testowej z dwoma folderami systemowymi
sprawdzić zmianę i odczyt nowego blessingu po ponownym otwarciu oraz
osobno potwierdzić zimny start z wybranego folderu w ShapeShifterze.

### DOL-089 — Warning Review: przeciągana belka między panelami

**Status:** zaimplementowane w kandydacie Alpha 13; obowiązuje
[matryca testów natywnych](WARNING_REVIEW_SPLITTER.md).

**Zakres:** Warning Review jako pierwszy widok. Przeciągnięcie pionowej
belki zmienia szerokość listy ostrzeżeń i panelu treści bez zmiany
rozmiaru okna. Pozostałe okna poza zakresem pierwszego wdrożenia.

**Warunek ukończenia:** własny separator Intuition/GadTools, bez
zależności od ReAction. Minimalna szerokość obu paneli wynika z
czcionki; przeciąganie pokazuje położenie belki, a układ zmienia się
po puszczeniu. Zaznaczenie, przewinięcie, kolejność ostrzeżeń,
zatwierdzenia i liczniki czasu pozostają bez zmian. Sprawdzić
640×256 z Topaz/8 i dłuższymi tłumaczeniami, także po zmianie
rozmiaru okna. Zachować ścieżkę zgodną z AmigaOS 2.04.

### DOL-090 — Okna: zapas miejsca, diagnostyka i Topaz/8

**Status:** zaimplementowane w kandydacie Alpha 13; obowiązuje
[matryca testów natywnych](DOL090_WINDOW_QA.md).

**Zakres:** przejrzeć wszystkie okna Dolly. Wyliczać minimum i wygodny
rozmiar startowy osobno, na podstawie rzeczywistej czcionki, przetłumaczonych
etykiet, kontrolek i obramowania Intuition. Tam, gdzie ekran na to pozwala,
zachować zapas między rozmiarem minimalnym a dostępnym. Przy małym ekranie
zwijać lub przewijać treść pomocniczą zamiast obcinać istotne etykiety,
ukrywać przyciski lub blokować otwarcie okna.

**Diagnostyka:** rozróżnić brak szerokości, brak wysokości oraz błąd samego
otwierania okna. Jeśli okno jest za duże, przeliczyć je z Topaz/8 i ponowić
próbę bez zmiany zapisanych preferencji użytkownika. Jeśli nadal się nie
mieści, użyć krótkiego requestera niezależnego od tego okna lub wypisać
komunikat w CLI. Podać nazwę okna, przyczynę, wymagany i dostępny rozmiar
oraz informację o próbie z Topaz/8. Nie mylić problemu z rozmiarem z błędem
alokacji lub otwierania z innej przyczyny.

**Warunek ukończenia:** testy w 640×256 z Topaz/8, z większą czcionką, na
niestandardowej geometrii i z dłuższymi tłumaczeniami. Zweryfikować przypadek
udanego ponowienia z Topaz/8 i przypadki niemożliwego otwarcia w obu
wymiarach. Wszystkie istotne kontrolki muszą pozostać dostępne.

**Stan prac nad DOL-090 (Alpha 13):** okno główne, wybór źródła/celu,
Settings, Information, Sheep Counter, dziennik, opcje Surface Scan oraz
Disk Vet i jego okno wyboru, Warning Review oraz krótkie i przewijane
komunikaty rozróżniają błędy wymiarów i otwierania. W razie braku
miejsca próbują z Topaz/8 bez nadpisywania preferencji. Do zamknięcia
pozostają [testy zintegrowanego GUI](DOL090_WINDOW_QA.md), w tym próby
nietypowych ekranów w WinUAE.
