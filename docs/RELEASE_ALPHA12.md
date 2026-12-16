# Dolly Alpha 12

## What's new

- **HFS repair:** Disk Vet checks Classic HFS structures and fixes specific, verified metadata faults. Eligible repairs can run in place; a supported two-sector FileDisk repair has an external journal for recovery after interruption.
- **HFS+ to HFS:** Copy qualified HFS+ volumes to HFS Standard, keeping data and resource forks, Classic Finder metadata, and the startup folder where supported. Choose Roman or Central European names; Dolly flags unsupported features rather than silently discarding them.
- **Startup folder:** In Information, see the detected Mac OS versions and which System Folder is blessed. Choose another eligible Classic System Folder and update the selected volume in place.
- **Cloning and resizing:** Copy between Macintosh images and ShapeShifter partitions, select an individual HFS volume from an Apple Partition Map, or clone a supported whole APM disk. Clone and Resize can grow or shrink supported HFS Standard layouts.
- **ShapeShifter 3.20+:** For a DeviceDisk of at least 2 GiB or one extending beyond the first 4 GiB, Dolly warns that Laine Jones's ShapeShifter 3.20 or newer is required. Older versions can corrupt data. Dolly needs NSD 64-bit read/write support for writes past 4 GiB; TD64-only write paths are not qualified.
- **Interface:** More room for device and partition information, clearer lists and labels, and related warnings gathered in one Warning Review where possible.
- **Localization:** Optional AmigaOS catalogs provide first-pass machine translations into Polish, Czech, German, Finnish, Swedish, French and Italian. Polish is included in AmigaPL and ISO-8859-2. English is built in; some low-level diagnostic messages remain in English.

## Co nowego

- **Naprawa HFS:** Disk Vet sprawdza klasyczny HFS i naprawia wybrane, jednoznacznie rozpoznane błędy metadanych. Tam, gdzie to możliwe, naprawia wolumen w miejscu. Obsługiwaną naprawę dwóch sektorów w obrazie FileDisk można zabezpieczyć osobnym dziennikiem.
- **Konwersja HFS+ → HFS:** Dolly kopiuje obsługiwane wolumeny do HFS Standard, zachowując obie części plików (data i resource fork), klasyczne metadane Findera i folder startowy, jeśli to możliwe. Można wybrać Roman lub CE; Dolly ostrzega o elementach, których nie da się przenieść.
- **Folder startowy:** W Information widać wykryte wersje Mac OS i aktualny folder startowy. Inny obsługiwany folder można ustawić bezpośrednio na wybranym wolumenie.
- **Klonowanie i zmiana rozmiaru:** Kopiowanie między obrazem Macintosha a partycją ShapeShiftera, wybór wolumenu z mapy APM oraz klonowanie obsługiwanych całych dysków APM. Obsługiwane wolumeny HFS Standard można przy klonowaniu powiększyć lub zmniejszyć.
- **ShapeShifter 3.20+:** Dla partycji DeviceDisk od 2 GiB lub sięgających poza pierwsze 4 GiB dysku Dolly ostrzega, że potrzebna jest wersja 3.20 lub nowsza z gałęzi Laine’a Jonesa. Starsza wersja może uszkodzić dane. Do zapisu poza 4 GiB Dolly wymaga NSD z odczytem i zapisem 64-bitowym.
- **Interfejs:** Więcej miejsca na dane dysku i partycji, czytelniejsze listy oraz grupowanie powiązanych ostrzeżeń w jednym oknie Warning Review.
- **Lokalizacja:** Opcjonalne katalogi z pierwszą wersją tłumaczeń maszynowych na polski, czeski, niemiecki, fiński, szwedzki, francuski i włoski. Polski jest dostępny w AmigaPL i ISO-8859-2. Angielski pozostaje wbudowany; część niskopoziomowych komunikatów nie jest tłumaczona.

## Scope and testing

Classic Macintosh startup support targets Mac OS through 8.1. HFS repair is not a general repair utility for HFS+ or HFSX. The host regression suite and MC68000 build passed. Representative GUI and Mac startup checks ran in WinUAE on disposable images or partitions; no physical-hardware or AmigaOS 2.x qualification is claimed for this release. The stock Czech system installation and its legacy font are not qualified. Use copies for repair and write operations.

[Installation](INSTALLATION.md#install-dolly-alpha-12) · [Localization and font setup](LOCALIZATION.md) · [ShapeShifter and HFS details](SHAPESHIFTER_HFS_RESEARCH.md) · [Disk Vet repair scope](DISK_VET_REPAIR_COVERAGE.md)
