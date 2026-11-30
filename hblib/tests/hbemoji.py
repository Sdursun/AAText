# PC side of hblib/tests/hbemoji.c: the same emoji sequences shaped with
# HarfBuzz (uharfbuzz) from the whole font file, printed the same way.
# Lines starting with '#' differ and are left out.
#   python hbemoji.py font.ttf
import sys
import uharfbuzz as hb

SEQS = [
    ("smile", [0x1F600]),
    ("heart+VS16", [0x2764, 0xFE0F]),
    ("flag TR", [0x1F1F9, 0x1F1F7]),
    ("flag DE", [0x1F1E9, 0x1F1EA]),
    ("thumbs+tone", [0x1F44D, 0x1F3FD]),
    ("keycap #", [0x0023, 0xFE0F, 0x20E3]),
    ("rainbow flag", [0x1F3F3, 0xFE0F, 0x200D, 0x1F308]),
    ("woman+tone+pc", [0x1F469, 0x1F3FD, 0x200D, 0x1F4BB]),
    ("family 4", [0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467, 0x200D, 0x1F466]),
    ("two smiles", [0x1F600, 0x1F600]),
]

face = hb.Face(open(sys.argv[1], 'rb').read())
font = hb.Font(face)
font.scale = (face.upem, face.upem)
print(f"font: {face.glyph_count} glyphs, {face.upem} units per em")
for name, cps in SEQS:
    buf = hb.Buffer()
    buf.add_codepoints(cps)
    buf.language = 'en'
    buf.guess_segment_properties()
    hb.shape(font, buf)
    n = len(buf.glyph_infos)
    print(f"{name}: {len(cps)} chars -> {n} glyph{'' if n == 1 else 's'}")
    for g, p in zip(buf.glyph_infos, buf.glyph_positions):
        print(f"  g={g.codepoint} c={g.cluster} ax={p.x_advance}")
