/*
 * AATextManager - font information for the .otag, read with FreeType.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_ADVANCES_H
#include FT_TRUETYPE_TABLES_H

#ifdef AA_USE_AATEXTLIB
/* FreeType from freetype2.library 2.x; the program opens FreeType2Base */
#include <proto/freetype2.h>
#endif

#include "fontinfo.h"
#include "emojiface.h"
#include "charsets.h"

/*
 * OT_SpaceWidth is the space advance in units of 8820 per em: that is
 * what FTManager wrote for Verdana (720/2048 em -> 3100) and Source
 * Sans 3 (200/1000 em -> 1764), rounded down.
 * (Where 8820 comes from is not known; not verified for other fonts.)
 */
#define AA_SPACE_UNITS  8820

/* diskfont/diskfonttag.h OTS_* values */
static ULONG StemWeight(UWORD w)
{
    if (w <= 150) return 40;        /* OTS_Thin */
    if (w <= 250) return 56;        /* OTS_ExtraLight */
    if (w <= 350) return 72;        /* OTS_Light */
    if (w <= 450) return 120;       /* OTS_Book (FTManager: regular) */
    if (w <= 550) return 136;       /* OTS_Medium */
    if (w <= 650) return 152;       /* OTS_SemiBold */
    if (w <= 750) return 184;       /* OTS_Bold */
    if (w <= 850) return 200;       /* OTS_ExtraBold */
    return 216;                     /* OTS_Black */
}

/* diskfont/diskfonttag.h OTH_* values, usWidthClass 1..9 */
static ULONG HorizStyle(UWORD w)
{
    static const UBYTE h[9] = { 16, 48, 80, 112, 144, 176, 208, 240, 240 };

    return (w >= 1 && w <= 9) ? h[w - 1] : 144;     /* OTH_Normal */
}

/* The whole file in memory (FreeType streams are off in AAText's build). */
static UBYTE *LoadFile(const char *path, LONG *len)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    UBYTE *buf = NULL;
    LONG n;

    if (!fh)
        return NULL;
    Seek(fh, 0, OFFSET_END);
    n = Seek(fh, 0, OFFSET_BEGINNING);
    if (n > 0 && (buf = AllocVec(n, MEMF_ANY)) && Read(fh, buf, n) != n)
    {
        FreeVec(buf);
        buf = NULL;
    }
    Close(fh);
    *len = n;
    return buf;
}

static void CopyName(char *dst, const char *src, LONG max)
{
    strncpy(dst, src ? src : "", max - 1);
    dst[max - 1] = 0;
}

BOOL aa_GetFontInfo(const char *path, LONG facenum, struct AAFontInfo *info)
{
    FT_Library lib;
    FT_Face face;
    FT_Fixed adv = 0;
    FT_UInt gi;
    TT_OS2 *os2;
    UBYTE *buf;
    LONG len;
    BOOL ok = FALSE;

    memset(info, 0, sizeof(*info));
    if (!(buf = LoadFile(path, &len)))
        return FALSE;
    if (len >= 4 && buf[0] == 'w' && buf[1] == 'O' && buf[2] == 'F')
        info->webfont = buf[3] == 'F' ? AA_WEBFONT_WOFF :
                        buf[3] == '2' ? AA_WEBFONT_WOFF2 : AA_WEBFONT_NONE;
    if (FT_Init_FreeType(&lib))
    {
        FreeVec(buf);
        return FALSE;
    }
    if (!FT_New_Memory_Face(lib, buf, len, facenum, &face))
    {
        CopyName(info->family, face->family_name, sizeof(info->family));
        CopyName(info->style, face->style_name, sizeof(info->style));
        info->numfaces = face->num_faces;
        info->bold = (face->style_flags & FT_STYLE_FLAG_BOLD) != 0;
        info->italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
        info->fixed = FT_IS_FIXED_WIDTH(face) != 0;
        info->scalable = FT_IS_SCALABLE(face) != 0;
        info->emoji = aa_IsEmojiFace(face) != 0;
        info->unitsperem = face->units_per_EM;
        info->weight = info->bold ? 700 : 400;
        info->width = 5;

        os2 = (TT_OS2 *)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
        if (os2 && os2->version != 0xFFFF)
        {
            if (os2->usWeightClass >= 1 && os2->usWeightClass <= 1000)
                info->weight = os2->usWeightClass;
            if (os2->usWidthClass >= 1 && os2->usWidthClass <= 9)
                info->width = os2->usWidthClass;
            /* PANOSE latin text: serif styles 2..10, sans 11..13 */
            info->serif = os2->panose[0] == 2 &&
                          os2->panose[1] >= 2 && os2->panose[1] <= 10;
        }

        gi = FT_Get_Char_Index(face, ' ');
        if (gi && !FT_Get_Advance(face, gi, FT_LOAD_NO_SCALE, &adv))
            info->spaceadvance = adv;
        else
            info->spaceadvance = info->unitsperem / 4;

        info->stemweight = StemWeight(info->weight);
        info->horizstyle = HorizStyle(info->width);
        info->slantstyle = info->italic ? 1 : 0;    /* OTS_Italic */
        if (info->unitsperem)
            info->spacewidth = info->spaceadvance * AA_SPACE_UNITS /
                              info->unitsperem;
        info->spacefactor = 0x10000;
        if (info->fixed && info->unitsperem && info->spaceadvance)
            info->spacefactor = (info->spaceadvance << 16) /
                                info->unitsperem;
        ok = info->family[0] != 0;
        FT_Done_Face(face);
    }
    FT_Done_FreeType(lib);
    FreeVec(buf);
    return ok;
}

LONG aa_FontMissing(const char *path, LONG facenum, LONG charset,
                    UBYTE *codes)
{
    FT_Library lib;
    FT_Face face;
    UBYTE *buf;
    LONG len, n = -1, c;

    if (!(buf = LoadFile(path, &len)))
        return -1;
    if (!FT_Init_FreeType(&lib))
    {
        if (!FT_New_Memory_Face(lib, buf, len, facenum, &face))
        {
            n = 0;
            for (c = 0x21; c <= 0xFF; c++)
            {
                if ((c >= 0x7F && c <= 0xA0) || c == 0xAD)
                    continue;
                if (!FT_Get_Char_Index(face, charset >= 0 ?
                        aa_CharsetToUnicode((UBYTE)charset, (UBYTE)c) :
                        (ULONG)c))
                    codes[n++] = (UBYTE)c;
            }
            FT_Done_Face(face);
        }
        FT_Done_FreeType(lib);
    }
    FreeVec(buf);
    return n;
}

/* ASCII letters, case ignored */
static BOOL SameWord(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return FALSE;
    return !*a && !*b;
}

/*
 * src into dst (room for max bytes) with only letters, digits, '-' and
 * single spaces: no characters that AmigaDOS (':' '/') or its patterns
 * ('#' '?' '*' '(' ...) or a Shell command line ('"' ';') treat
 * specially, and only ASCII, as the old FTManager names. Returns the
 * length.
 */
static LONG CleanName(char *dst, const char *src, LONG max, BOOL spaces)
{
    LONG n = 0;

    for (; *src && n < max - 1; src++)
    {
        char c = *src;

        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-')
            dst[n++] = c;
        else if ((c == ' ' || c == '_') && spaces && n > 0 &&
                 dst[n - 1] != ' ')
            dst[n++] = ' ';
    }
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '-'))
        n--;
    dst[n] = 0;
    return n;
}

void aa_FontBaseName(const struct AAFontInfo *info, char *buf, LONG max)
{
    static const char *const plain[] =
        { "Regular", "Normal", "Book", "Roman", "Plain", "Standard" };
    char fam[64], sty[64];
    LONG lf, ls, i;

    lf = CleanName(fam, info->family, sizeof(fam), TRUE);
    ls = CleanName(sty, info->style, sizeof(sty), TRUE);
    for (i = 0; i < (LONG)(sizeof(plain) / sizeof(plain[0])); i++)
        if (SameWord(sty, plain[i]))
            ls = sty[0] = 0;
    if (!lf)
    {
        /* no family name: the style alone, or nothing */
        CleanName(buf, sty, max, TRUE);
        return;
    }
    /*
     * "Family Style" in max - 1 characters. Too long: the family loses
     * its spaces first, then its end; the style stays whole, so the
     * faces of one family keep different names.
     */
    if (ls && lf + 1 + ls > max - 1)
        lf = CleanName(fam, info->family, sizeof(fam), FALSE);
    if (ls && ls > max - 1 - 2)                 /* style alone too long */
        ls = CleanName(sty, sty, max - 2, TRUE);
    if (lf + (ls ? 1 + ls : 0) > max - 1)
        lf = ls ? max - 1 - 1 - ls : max - 1;
    fam[lf] = 0;
    while (lf > 0 && (fam[lf - 1] == ' ' || fam[lf - 1] == '-'))
        fam[--lf] = 0;
    strcpy(buf, fam);
    if (ls)
    {
        if (lf)
            strcat(buf, " ");
        strcat(buf, sty);
    }
}

void aa_FontLegacyName(const struct AAFontInfo *info, char *buf, LONG max)
{
    const char *s[2];
    LONG n = 0, i;

    s[0] = info->family;
    s[1] = info->style;
    for (i = 0; i < 2; i++)
    {
        const char *p;

        for (p = s[i]; *p && n < max - 1; p++)
        {
            char c = *p;

            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                buf[n++] = c;
        }
    }
    buf[n] = 0;
}
