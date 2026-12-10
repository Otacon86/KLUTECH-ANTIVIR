# KLUTECH ANTIVIR

**Version:** 2027 v0.2612
**Autor:** Otacon86

KLUTECH ANTIVIR ist ein kleines On-Demand-Scanprojekt mit getrennten
Programmen für MS-DOS, Windows 95/98 und einem optionalen
Windows-2000/XP-Zweig. Es ist ein historisches Lern-
und Demonstrationsprojekt, kein vollständiger oder aktueller Virenschutz.
Die enthaltene Beispielsignatur ist harmlos und erkennt keine Schadsoftware.
Verwende das Programm nicht als Ersatz für aktuelle Sicherheitssoftware.

## Funktionen und Grenzen

- **MS-DOS (`KAVDOS`):** Scanner für MS-DOS ab Version 6.00 auf Systemen mit
  `i386+`-Prozessor und mindestens 4 MB RAM. Beim Programmstart wird die
  Signaturdatenbank (`TESTDOS.DAT` bzw. `KAVDOS.DAT`) schreibgeschützt (`"rb"`)
  in den XMS-Speicher geladen (ohne XMS wird im Fenster ein Hinweis auf
  `HIMEM.SYS` angezeigt). KAVDOS bietet ein CP437-Textfenster (`0xB800`) mit
  Menüauswahl (`0`–`4`), Prozentbalken und Zählern sowie den direkten
  Kommandozeilen-Scan mit **ESC**-Abbruch und 8.3-Dateinamen.
- **Windows 95/98 (`KAVWIN`):** Win32-GUI für Systeme ab `i486` und
  mindestens 16 MB RAM mit Auswahl eines Laufwerks oder Verzeichnisses,
  Fortschrittsanzeige, Zähler für geprüfte Dateien und Funde sowie
  Abbruchmöglichkeit. Nach jedem Scan zeigt ein Ergebnisdialog geprüfte und
  übersprungene Dateien sowie Fundpfade und Signaturnamen; Details sind auf
  zwölf Funde begrenzt. Ein kurzer Systemklang wird am Scan-Ende angefordert.
  Ohne explizite Datenbank bevorzugt KAVWIN `VIRENDB\KAVEXT.HDB` und
  `VIRENDB\KAVEXT.NDB`, danach `VIRENDB\KAVWMINI.DAT` oder
  `VIRENDB\KAVDOS.DAT`. Die Retro-Icons werden als klassische, unkomprimierte
  ICO-Ressourcen eingebunden.
- **Windows 2000/XP-Zweig:** Separater Build-Zweig für Windows 2000 und
  Windows XP, der die gemeinsame Datenbankstruktur nutzt und auf einem
  entsprechend ausgestatteten x86-System mit ausreichend Arbeitsspeicher
  läuft.
- **KAVAUTO:** optionaler Tray-Wächter ohne sichtbares Hauptfenster. Er wartet
  ereignisbasiert auf Dateiänderungen in den konfigurierten Ordnern und scannt
  nur ausgewählte ausführbare Dateitypen bis 4 MB.
- KAVDOS und der DAT-Fallback von KAVWIN/KAVAUTO laden einfache
  `.dat`-Signaturen aus `VIRENDB\`. Das gemeinsame Format `NAME=HEXBYTES`
  wird verwendet. KAVDOS begrenzt die Datenbank auf 4.096 Signaturen und
  262.144 Bytes; die Windows-Mini-Datenbank darf bis zu 1.228.800 Bytes groß
  sein.
- KAVWIN kann einzelne ClamAV-`.hdb`- und `.ndb`-Dateien oder einen Ordner mit
  solchen Dateien als Programmargument verwenden. Es werden nur Teilmengen
  der ClamAV-Formate unterstützt.

## Disketten- und ZIP-Version

Die **Diskettenversion (1,44 MB)** kann KAVWIN, KAVAUTO, KAVDOS,
`README.TXT`, `LICENSE` und die kompakten Datenbanken in `VIRENDB\` enthalten.
KAVWIN verwendet `KAVWMINI.DAT`, KAVDOS benötigt `KAVDOS.DAT` bzw.
`TESTDOS.DAT`. Die Programme liegen in den Plattformordnern unter `BIN\`.
Quellcode, Build-Werkzeuge und große ClamAV-Datenbanken gehören nicht auf die
Diskette. Einen eventuell vorhandenen älteren Ordner `virendb\HDB\` nicht in
die Floppy-Ausgabe übernehmen.

Die **ZIP-Version** enthält das vollständige Projekt mit KAVDOS-, KAVWIN- und
KAVAUTO-Quellcode, Builddateien, Icons, Dokumentation und Werkzeugen zur
Datenbankpflege. Die generierten Datenbanken unter `VIRENDB\` werden lokal
aus ClamAV-Dateien erstellt und nicht ins Repository eingecheckt.

Beide Varianten verwenden dieselbe kompakte KAV-DAT-Syntax. Die ZIP-Version
enthält nicht automatisch eine vollständige oder aktuelle ClamAV-Datenbank.

## Systemanforderungen und Build

- **MS-DOS (`KAVDOS`):** MS-DOS ab 6.00, `i386+`-Prozessor, mindestens 4 MB RAM
  sowie XMS-Speicherverwaltung (z. B. `HIMEM.SYS`).
- **Windows 95/98 (`KAVWIN` / `KAVAUTO`):** Windows 95 oder Windows 98,
  mindestens `i486`-Prozessor und mindestens 16 MB RAM.
- **Windows 2000/XP (W2K-Zweig):** Windows 2000 oder Windows XP auf einem
  kompatiblen x86-System mit ausreichend Arbeitsspeicher.
- **Build:** Open Watcom V2 (`D:\WATCOM`) mit `wcl`, `wcl386`, `wmake` und
  `wrc`, sowie Python 3.8 oder neuer.

Im Projektverzeichnis `build.bat` oder `wmake` ausführen:

```bat
wmake