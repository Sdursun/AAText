#ifndef AATEXT_FONTINFO_H
#define AATEXT_FONTINFO_H

/*
 * What AATextManager needs to know about a font file to write its .otag:
 * names, style, weight and width class, spacing. Read with FreeType: in
 * AATextManager from freetype2.library, in the host tests from the static
 * FreeType (same source, see Makefile).
 */

#include <exec/types.h>

struct AAFontInfo
{
    char  family[64];
    char  style[64];
    LONG  numfaces;         /* faces in the file (.ttc: more than 1) */
    BOOL  bold, italic, fixed, serif;
    BOOL  emoji;            /* colour emoji font (CBDT/sbix bitmaps, or
                               COLR without letters): no use as an Amiga
                               text font, see aa_IsEmojiFace() */
    UWORD weight;           /* OS/2 usWeightClass, 400 if unknown */
    UWORD width;            /* OS/2 usWidthClass 1..9, 5 if unknown */
    UWORD unitsperem;
    ULONG spaceadvance;     /* advance of the space, font units */
    ULONG spacefactor;      /* OT_SpaceFactor (16.16): for fixed width
                               fonts diskfont makes each cell this many
                               ems wide, so the advance / em there; 1.0
                               for the others */

    /* the same as .otag values */
    ULONG stemweight;       /* OT_StemWeight */
    ULONG horizstyle;       /* OT_HorizStyle */
    ULONG slantstyle;       /* OT_SlantStyle */
    ULONG spacewidth;       /* OT_SpaceWidth */
};

/*
 * Read face number face of the font file at path. FALSE if FreeType
 * cannot open it (not a font, missing, or FreeType not available).
 */
BOOL aa_GetFontInfo(const char *path, LONG face, struct AAFontInfo *info);

/*
 * The name a face is installed as (FONTS:<name>.font/.otag), as it shows
 * in Font prefs and font requesters: family and style with their case
 * and spaces, "Ubuntu Bold"; a regular style is left out ("Ubuntu").
 * ASCII letters, digits, '-' and single spaces only; at most max-1
 * characters (too long: the family is shortened, the style kept).
 */
void aa_FontBaseName(const struct AAFontInfo *info, char *buf, LONG max);

/*
 * The name AATextManager used before 0.50, as FTManager: family and
 * style, lower case, letters and digits only ("ubunturegular"); at most
 * max-1 characters. To find fonts installed so.
 */
void aa_FontLegacyName(const struct AAFontInfo *info, char *buf, LONG max);

#endif
