# Fredoka with the Turkish letters it lacks, built from its own parts, one static file per weight
# Run with fonttools and brotli: python3 build.py "Fredoka[wdth,wght].ttf" . (the file is in google/fonts, ofl/fredoka)
import sys
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables._g_l_y_f import Glyph, GlyphComponent
from fontTools.varLib import instancer

source, out = sys.argv[1], sys.argv[2]

def center(glyf, name):
    glyph = glyf[name]
    glyph.recalcBounds(glyf)
    return (glyph.xMin + glyph.xMax) / 2, glyph.yMin

for weight in (300, 400, 500, 600, 700):
    font = instancer.instantiateVariableFont(TTFont(source), {"wght": weight, "wdth": 100})
    glyf, hmtx, cmap = font["glyf"], font["hmtx"], font.getBestCmap()
    # name, code, base, mark, extra x, y
    letters = [
        ("scedilla", 0x15F, "s", "uni0327", 0, None),
        ("Scedilla", 0x15E, "S", "uni0327", 0, None),
        ("gbreve", 0x11F, "g", "breve", 0, 0),
        ("Gbreve", 0x11E, "G", "breve", 0, 195),
        ("Idotaccent", 0x130, "I", "dotaccent", 0, 73),
    ]

    for name, code, base, mark, extra, y in letters:
        base_x, base_y = center(glyf, base)
        mark_x, _ = center(glyf, mark)
        # The cedilla hangs from the bottom of the letter like it does under ç
        if y is None:
            y = round(base_y + 11)
        glyph = Glyph()
        glyph.numberOfContours = -1
        glyph.components = []
        for part, x, dy in ((base, 0, 0), (mark, round(base_x - mark_x + extra), y)):
            component = GlyphComponent()
            component.glyphName, component.x, component.y, component.flags = part, x, dy, 0x4
            glyph.components.append(component)
        glyf[name] = glyph
        hmtx[name] = hmtx[base]
        for table in font["cmap"].tables:
            if table.isUnicode():
                table.cmap[code] = name

    # Setting a glyph in glyf already adds it to the order
    font.setGlyphOrder(font["glyf"].glyphOrder)
    font["maxp"].numGlyphs = len(font.getGlyphOrder())
    font["post"].formatType = 3.0
    font.flavor = "woff2"
    font.save(f"{out}/fredoka-{weight}.woff2")

    # The share image draws with satori, which reads woff but not woff2
    if weight in (500, 700):
        font.flavor = "woff"
        font.save(f"{out}/fredoka-{weight}.woff")
    print(weight, "ok")
