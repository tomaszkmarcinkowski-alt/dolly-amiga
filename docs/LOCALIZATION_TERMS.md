# Dolly: terminology in localized windows

Use the terms familiar from AmigaOS for standard actions. Keep the shortcuts
and any trailing three dots when a gadget opens a secondary window. Follow
the operation's semantics: cancelling a choice is not the same as stopping an
operation already writing sectors. Leave product names, driver names, device
paths and filesystem/type identifiers unchanged.

| Action | Polish | Czech | German | Finnish | Swedish | French | Italian |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Use | Użyj | Použít | Benutzen | Käytä | Använd | Utiliser | Usa |
| Cancel | Poniechaj | Zrušit | Abbrechen | Peruuta | Avbryt | Annuler | Annulla |
| Save (preferences) | Zapisz | Uložit | Speichern | Tallenna | Spara | Sauver | Salva |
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
give historical references. See below for the newer catalog comparison.

## Offline check against AmigaOS 3.2

The supplied Locale-DE, Locale-FR, Locale-IT, Locale-PL and Locale-SE disks
were opened read-only. The comparisons use their AmigaOS 3.2
`prefs.catalog`, `workbench.catalog`, `libs.catalog`, `system.catalog`
and `rawbinfo.catalog` (47.x). The original disk images were not changed.
No system catalog is redistributed with Dolly.

| Reference | What Dolly follows |
| --- | --- |
| Prefs 19–21 | Save, Use and Cancel. Polish Cancel is `Poniechaj`; leave `Przerwij` for aborting an active operation. French preferences use `Sauver`, not `Enregistrer`. |
| Workbench 207 / System 6033–6034 | An active interruption and Continue differ from dismissing a dialog (e.g. French `Interrompre` vs `Annuler`). |
| Prefs 17059 / Libs 1082–1083 | French selection gadget `Sélectionner`. The French file requester title uses different wording; `Choisir un fichier...` remains appropriate for the action that opens it. |
| Libs 1042–1048 / Workbench 45, 63–68 | German `Datenträger` for the volume, and Amiga drawer terms `Tiroir`, `Cassetto`, `Låda`. Keep filesystem-specific distinctions where the Workbench term conflates two objects (e.g. Italian physical disk vs. logical volume). |
| Rawbinfo 21 | French `Enregistrer` also occurs in 3.2. Dolly keeps it for file and log output rather than replacing every occurrence with `Sauver`. |
| Polish 47.x catalogs | The examined Polish preferences, Workbench and library catalogs declare CSET 5 (ISO-8859-2). Dolly retains both ISO-8859-2 and AmigaPL variants; this comparison does not imply the encoding of another installation. |

No Finnish system catalog was supplied; the existing Finnish translation is
unchanged. Czech remains based on the ATO-CZ guide, not a 3.2 media comparison.
The checks here establish wording, not typography, display fit or runtime
language selection. Those still need WinUAE.

The labels of equivalent controls in Dolly are checked for consistency, but
do not force identical translations where the caption is a menu noun in one
view and an action verb in another. For example, French `Undelete` is an
operation name in the main selector and a verb on the actual recovery
button. A standard word match also does not qualify typography or fit.

To repeat the offline check, read only the required catalog files from the
reference media. The command
`python3 tools/inspect_amiga_catalog.py prefs.catalog --id 21`
prints the version, language bytes, chosen codeset and selected entry. If a
classic catalog has CSET 0 and a known different encoding, pass
`--encoding` explicitly. Do not copy reference catalogs into the release.
