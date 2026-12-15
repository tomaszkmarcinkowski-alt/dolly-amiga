# Dolly: terminology in localized windows

Use the terms familiar from AmigaOS for standard actions. Keep the shortcuts
and any trailing three dots when a gadget opens a secondary window. Follow
the operation's semantics: cancelling a choice is not the same as stopping an
operation already writing sectors. Leave product names, driver names, device
paths and filesystem/type identifiers unchanged.

| Action | Polish | Czech | German | Finnish | Swedish | French | Italian |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Use | Użyj | Použít | Benutzen | Käytä | Använd | Utiliser | Usa |
| Cancel | Anuluj | Zrušit | Abbrechen | Peruuta | Avbryt | Annuler | Annulla |
| Save | Zapisz | Uložit | Speichern | Tallenna | Spara | Enregistrer | Salva |
| Close | Zamknij | Zavřít | Schließen | Sulje | Stäng | Fermer | Chiudi |
| Continue | Kontynuuj | Pokračovat | Weiter | Jatka | Fortsätt | Continuer | Continua |
| Resume | Wznów | Pokračovat | Fortsetzen | Jatka | Fortsätt | Reprendre | Riprendi |
| About... | O programie... | O programu... | Über... | Tietoja... | Om... | À propos... | Informazioni... |

The [Workbench manual](https://wiki.amigaos.net/wiki/AmigaOS_Manual%3A_Workbench_Preferences)
defines Save, Use and Cancel as distinct actions. The
[AmigaOS Translation Guidelines](https://wiki.amigaos.net/wiki/Translation_Guidelines)
cover reuse of familiar terms, shortcuts and testing word lengths. The
[ATO-CZ terminology guide](https://www.amigaportal.cz/filedata/fetch?id=110445)
and the [documented Polish Locale controls](https://www.exec.pl/magazyn/amigazyn-04.pdf#page=14)
give direct references for those languages. For the other five languages
these are working terms, cross-checked where possible against classic Amiga
application catalogs; the exact text of the AmigaOS 3.2 catalog for each
language has not yet been verified. In an isolated WinUAE profile, compare
Dolly's common gadgets against Prefs and a native file requester in each
installed language, preserving the distinct meanings above.

## Offline reference check

The exact AmigaOS 3.2 system catalog binaries have not yet been compared.
Do not treat examples from older systems as evidence about that release.

| Language | System or Amiga evidence examined | Scope |
| --- | --- | --- |
| Polish | [Classic Locale window, Amigazyn 4](https://www.exec.pl/magazyn/amigazyn/Amigazyn-04.pdf#page=14) | `Użyj` in the historical Polish Locale UI. |
| Czech | [ATO-CZ translation guide](https://www.amigaportal.cz/filedata/fetch?id=110445) | Recommended standard action captions and menu conventions, including `Použít`, `Zrušit` and `Uložit`. |
| German | [Classic Workbench Locale screenshot, Amigazyn 6](https://www.exec.pl/magazyn/amigazyn/Amigazyn-06.pdf#page=86) | `Benutzen`, `Speichern`, `Abbrechen` in the pictured Workbench. |
| Swedish | [Workbench Locale screenshot, Datormagazin 1994/07](https://dmzarkivet.se/pdf/199407.pdf#page=33) | `Använd`, `Spara`, `Avbryt` in the pictured Workbench. |
| Italian | [Workbench Preferences screenshots, Amiga Magazine 59](https://amigamagazine.info/pdf/AM_59.pdf#page=27) | `Usa`, `Salva`, `Annulla` in the pictured Workbench. |
| French | [French AmigaOS 4.1 installation manual](https://www.amiga-ng.org/resources/Sam440/Installation_AmigaOS_4.1_Sam440EP_French.pdf#page=16) and [classic ShapeShifter catalog](https://github.com/lainejones/ShapeShifter/tree/v3.20) | ScreenMode 4.1 uses `Enregistrer` and `Annuler`. ShapeShifter uses `Sauver` for Save. Keep the Dolly wording until the 3.2 system catalog settles this. |
| Finnish | [Classic ShapeShifter Finnish translation](https://github.com/lainejones/ShapeShifter/tree/v3.20) | The application uses `Talleta` and `Peru`. These differ from Dolly's `Tallenna` and `Peruuta`; the application does not establish Workbench 3.2 terminology. |

The labels of equivalent controls in Dolly are checked for consistency, but
do not force identical translations where the caption is a menu noun in one
view and an action verb in another. For example, French `Undelete` is an
operation name in the main selector and a verb on the actual recovery
button. A standard word match also does not qualify typography or fit.

For the next offline pass, extract only `prefs.catalog`, `workbench.catalog`
and, where present, the matching ASL catalog from lawfully supplied Locale
media, read-only. Compare like system versions and action semantics. The
`python3 tools/inspect_amiga_catalog.py prefs.catalog --contains <word>`
prints the file version, language bytes, chosen codeset and matched IDs; no
ROM or emulator is required. If a classic catalog has CSET 0 and the encoding
is known to differ, pass `--encoding` explicitly. Do not ship any of the reference catalogs with
Dolly.
