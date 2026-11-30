#ifndef AATEXT_EMOJIFACE_H
#define AATEXT_EMOJIFACE_H

/*
 * Colour emoji fonts are no Amiga text fonts:
 *  - CBDT/sbix fonts (Noto Color Emoji, OpenMoji) hold PNG pictures in a
 *    few fixed sizes; their outlines, if any, are empty placeholders.
 *    AAText's FreeType cannot decode them, and at about 100 ppem they
 *    are far from any text size;
 *  - COLR fonts without letters (Twemoji Mozilla) draw nothing but the
 *    "missing glyph" box for text.
 * AAText leaves such fonts to the system and AATextManager does not
 * install them.
 *
 * Decided by the tables the font has, not by FT_HAS_COLOR: AAText's
 * FreeType is built without colour layers and embedded bitmaps, so it
 * never sets that flag. Include after FreeType's headers (and, with
 * freetype2.library, after <proto/freetype2.h>).
 */
#include FT_TRUETYPE_TABLES_H
#include FT_TRUETYPE_TAGS_H

static inline int aa_HasSfntTable(FT_Face face, FT_ULong tag)
{
    FT_ULong len = 0;

    return FT_IS_SFNT(face) && !FT_Load_Sfnt_Table(face, tag, 0, NULL, &len)
           && len > 0;
}

static inline int aa_IsEmojiFace(FT_Face face)
{
    if (aa_HasSfntTable(face, TTAG_CBDT) || aa_HasSfntTable(face, TTAG_sbix))
        return 1;
    return aa_HasSfntTable(face, TTAG_COLR) && !FT_Get_Char_Index(face, 'A');
}

#endif
