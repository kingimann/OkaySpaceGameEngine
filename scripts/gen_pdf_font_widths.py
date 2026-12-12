#!/usr/bin/env python3
"""Make okayscript/okay/pdf/widths.okay (okay.pdf.widths): the advance widths of the 14 standard PDF fonts, from Adobe's
Core14 AFM files kept unchanged in third_party/adobe-core14-afm/ (Adobe's licence, MustRead.html, beside them; the
owner allowed them from CTAN on 2026-12-12, https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7641768738).

  python3 scripts/gen_pdf_font_widths.py [--check]

For each font the widths (thousandths of the font size) of the byte codes 32 to 255 that okay.pdf writes:
  - the 12 Latin fonts (Helvetica, Times, Courier in four styles): okay.pdf writes the characters U+0020 to U+007E and
    U+00A0 to U+00FF as WinAnsiEncoding bytes of the same number; each byte's glyph name comes from the table of
    ISO 32000-1 Annex D.2 ("Latin character set and encodings"), typed below from the standard; its width is that
    glyph's WX in the font's AFM file (found by name: the AFM's own codes are StandardEncoding's);
  - Symbol and ZapfDingbats: their built-in encodings, so a byte's width is the WX of the AFM entry with that code
    (0 where the font has no glyph for the byte).
Codes 127 to 159 are never written by okay.pdf (it writes '?' instead), so their widths are 0.
--check: exit 1 when the generated file differs from the one in the repository (it is not rewritten).
Standard library only. The AFM format: Adobe's "Adobe Font Metrics File Format Specification" version 4.1 (the
StartCharMetrics section: `C code ; WX width ; N name ; ...` lines). Our own script.
"""
import hashlib
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AFM_DIR = os.path.join(ROOT, "third_party", "adobe-core14-afm")
OUT = os.path.join(ROOT, "okayscript", "okay", "pdf", "widths.okay")

# okay.pdf's Font enum order (okayscript/okay/pdf.okay).
FONTS = ["Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
         "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
         "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique",
         "Symbol", "ZapfDingbats"]
BUILT_IN = {"Symbol", "ZapfDingbats"}

# WinAnsiEncoding's glyph names for the bytes 32 to 126 (ISO 32000-1 Annex D.2: in WinAnsi, 39 is quotesingle and 96
# is grave, unlike StandardEncoding).
ASCII_NAMES = ("space exclam quotedbl numbersign dollar percent ampersand quotesingle parenleft parenright asterisk plus "
               "comma hyphen period slash zero one two three four five six seven eight nine colon semicolon less equal "
               "greater question at A B C D E F G H I J K L M N O P Q R S T U V W X Y Z bracketleft backslash "
               "bracketright asciicircum underscore grave a b c d e f g h i j k l m n o p q r s t u v w x y z "
               "braceleft bar braceright asciitilde").split()
# ... and 160 to 255 (Annex D.2 note: WinAnsi also encodes space at 240 octal (160) and hyphen at 255 octal (173)).
HIGH_NAMES = ("space exclamdown cent sterling currency yen brokenbar section dieresis copyright ordfeminine "
              "guillemotleft logicalnot hyphen registered macron degree plusminus twosuperior threesuperior acute mu "
              "paragraph periodcentered cedilla onesuperior ordmasculine guillemotright onequarter onehalf "
              "threequarters questiondown Agrave Aacute Acircumflex Atilde Adieresis Aring AE Ccedilla Egrave Eacute "
              "Ecircumflex Edieresis Igrave Iacute Icircumflex Idieresis Eth Ntilde Ograve Oacute Ocircumflex Otilde "
              "Odieresis multiply Oslash Ugrave Uacute Ucircumflex Udieresis Yacute Thorn germandbls agrave aacute "
              "acircumflex atilde adieresis aring ae ccedilla egrave eacute ecircumflex edieresis igrave iacute "
              "icircumflex idieresis eth ntilde ograve oacute ocircumflex otilde odieresis divide oslash ugrave uacute "
              "ucircumflex udieresis yacute thorn ydieresis").split()
assert len(ASCII_NAMES) == 95 and len(HIGH_NAMES) == 96


def read_afm(path):
    """(widths by name, widths by code) from an AFM file's StartCharMetrics section."""
    by_name, by_code = {}, {}
    inside = False
    with open(path, encoding="latin-1") as f:
        for line in f:
            line = line.strip()
            if line.startswith("StartCharMetrics"):
                inside = True
                continue
            if line.startswith("EndCharMetrics"):
                break
            if not inside or not line:
                continue
            fields = {}
            for part in line.split(";"):
                words = part.split()
                if len(words) >= 2:
                    fields[words[0]] = words[1]
            code = int(fields["C"])
            width = int(round(float(fields["WX"])))
            name = fields.get("N", "")
            if name:
                by_name[name] = width
            if code >= 0:
                by_code[code] = width
    return by_name, by_code


def font_version(path):
    with open(path, encoding="latin-1") as f:
        for line in f:
            if line.startswith("Version "):
                return line.split(None, 1)[1].strip()
    return "?"


def widths_of(font):
    by_name, by_code = read_afm(os.path.join(AFM_DIR, font + ".afm"))
    row = []
    for code in range(32, 256):
        if font in BUILT_IN:
            row.append(by_code.get(code, 0))
        elif code <= 126:
            row.append(by_name[ASCII_NAMES[code - 32]])
        elif code >= 160:
            row.append(by_name[HIGH_NAMES[code - 160]])
        else:
            row.append(0)
    return row


def generate():
    rows = [widths_of(f) for f in FONTS]
    digest = hashlib.sha256()
    for f in FONTS:
        with open(os.path.join(AFM_DIR, f + ".afm"), "rb") as fh:
            digest.update(fh.read())
    lines = [
        "module okay.pdf.widths",
        "",
        "// Generated by scripts/gen_pdf_font_widths.py from third_party/adobe-core14-afm/ (Adobe's Core14 AFM files,",
        "// CTAN fonts/adobe/afm/Adobe-Core35_AFMs-314.tar.gz, unchanged; Adobe's licence in MustRead.html beside them).",
        "// Do not edit: run the script again. SHA-256 of the 14 files in order: " + digest.hexdigest()[:32] + "...",
    ]
    versions = [f"{f} {font_version(os.path.join(AFM_DIR, f + '.afm'))}" for f in FONTS]
    for k in range(0, len(versions), 4):
        lines.append(("// Font versions: " if k == 0 else "//   ") + ", ".join(versions[k:k + 4]) + ("." if k + 4 >= len(versions) else ","))
    lines += [
        "// The advance width, in thousandths of the font size, of each byte code 32 to 255 as okay.pdf writes it, for",
        "// each of the 14 fonts in okay.pdf's Font order (224 a font). Copyright of the metrics: Adobe Systems",
        "// Incorporated (see each AFM file's Notice line); used as its licence allows.",
        "",
        f"unsigned short[{14 * 224}] kWidths = [",
    ]
    for f, row in zip(FONTS, rows):
        lines.append(f"    // {f}")
        for k in range(0, 224, 16):
            lines.append("    " + ", ".join(str(w) for w in row[k:k + 16]) + ",")
    lines[-1] = lines[-1].rstrip(",")
    lines += [
        "]",
        "",
        "// The width of byte `code` in font number `font` (okay.pdf's Font as an int); 0 outside 32 to 255.",
        "public function Width(int font, unsigned int code) -> unsigned int {",
        "    if (font < 0 || font > 13 || code < 32 || code > 255) {",
        "        return 0",
        "    }",
        "    return kWidths[(font as unsigned long) * 224 + ((code - 32) as unsigned long)] as unsigned int",
        "}",
        "",
    ]
    return "\n".join(lines)


def main():
    text = generate()
    if "--check" in sys.argv[1:]:
        with open(OUT, encoding="utf-8") as f:
            same = f.read() == text
        print("gen_pdf_font_widths: " + ("up to date" if same else "differs: run the script"))
        return 0 if same else 1
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print(f"gen_pdf_font_widths: wrote {OUT} ({len(text)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
