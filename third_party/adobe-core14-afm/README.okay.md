# Adobe Core14 AFM files (font measurements of the 14 standard PDF fonts)

Unchanged copies of 14 of the 35 AFM files of Adobe's "Core 35 AFM Files with 314 Glyph Entries" set, with Adobe's
ReadMe (`MustRead.html`, its licence) beside them, as the licence requires ("the AFM files are not distributed without
this file").

- **What uses them:** `scripts/gen_pdf_font_widths.py` reads them and writes `okayscript/okay/pdf/widths.okay`
  (module `okay.pdf.widths`: the advance widths of the byte codes okay.pdf writes), which okay.pdf's `CharWidth`,
  `MeasureText` and `WrapText` use. Nothing else reads these files; they are not shipped as files.
- **Source:** CTAN, `https://mirrors.ctan.org/fonts/adobe/afm/Adobe-Core35_AFMs-314.tar.gz` (CTAN's copy of Adobe's
  original files; Adobe no longer serves its own `Core14_AFMs.zip`), downloaded 2026-12-12, SHA-256 of the archive
  `6e6c53064ef6f40891ad72c06fab9f3c8fdcda80e03c9d0b21244cb1d4bf030b`. Each file's own lines: Comment Creation Date
  1997, Adobe's copyright Notice, Version 001.008 (Symbol) to 003.000 (Courier).
- **Files taken:** `Courier`, `Courier-Bold`, `Courier-Oblique`, `Courier-BoldOblique`, `Helvetica`, `Helvetica-Bold`,
  `Helvetica-Oblique`, `Helvetica-BoldOblique`, `Times-Roman`, `Times-Bold`, `Times-Italic`, `Times-BoldItalic`,
  `Symbol`, `ZapfDingbats` (`.afm`), and `MustRead.html`. The other 21 fonts of the set are not used and not kept.
- **Licence:** Adobe's AFM licence in `MustRead.html` (use, copy and distribute for any purpose, with or without
  modification, keeping the copyright notices, not without that file, modifications noted). Quoted in
  `dist/THIRD_PARTY_NOTICES.txt` (item 13, section N); recorded in `docs/status/THIRD_PARTY.md`.
- **Allowed by the owner** on 2026-12-12 (third-party data tables, CLAUDE.md rule 19a): the AFM metrics
  (https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7641694530) and CTAN as their source
  (https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7641768738).
- **To update:** replace the files with a newer set from the same place, then `python3 scripts/gen_pdf_font_widths.py`
  (`--check` tells whether the generated table is current).
