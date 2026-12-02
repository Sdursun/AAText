#ifndef AATEXT_PREFS_H
#define AATEXT_PREFS_H

#include <exec/types.h>

#define AA_MAX_MAPPINGS   16
#define AA_MAX_BLACKLIST  32
#define AA_NAME_LEN       48
#define AA_PATH_LEN       256

#define AA_DEFAULT_CACHE_KB  256
/* memory for loaded TrueType files; 0 = no limit */
#define AA_DEFAULT_FONTMEM_KB 8192

enum
{
    /* same order as aa_CharsetNames in charsets.c */
    AA_CHARSET_LATIN1 = 0,      /* ISO-8859-1, AmigaOS default */
    AA_CHARSET_LATIN2,
    AA_CHARSET_LATIN3,
    AA_CHARSET_LATIN4,
    AA_CHARSET_LATIN5,          /* ISO-8859-9, Turkish */
    AA_CHARSET_LATIN9,
    AA_CHARSET_LATIN10,
    AA_CHARSET_CP1250,
    AA_CHARSET_CYRILLIC,        /* ISO-8859-5 */
    AA_CHARSET_KOI8R,
    AA_CHARSET_AMIGAE2          /* Amiga-E2, Czech and Slovak */
};

enum
{
    AA_HINT_NORMAL = 0,         /* font's own TrueType hints, v40 (default) */
    AA_HINT_NONE,               /* no hinting: smoothest, true to design */
    AA_HINT_LIGHT,              /* FreeType autohinter, vertical only */
    AA_HINT_FULL                /* classic TrueType hinting, v35: crisp */
};

/* One "bitmapfont size -> ttf [pixelsize]" line. */
struct AAMapping
{
    char  fontname[AA_NAME_LEN];    /* without ".font" */
    UWORD ysize;
    char  ttfpath[AA_PATH_LEN];
    UWORD pixelsize;                /* 0 = automatic */
    BOOL  real;                     /* real TrueType metrics */
};

/* subpixel (LCD) antialiasing on RTG screens: order of the subpixels */
enum { AA_SUBPIXEL_OFF = 0, AA_SUBPIXEL_RGB, AA_SUBPIXEL_BGR };
/* FreeType's LCD filter for subpixel glyphs: light (3 taps, sharper),
   default (5 taps, fewer coloured fringes), none */
enum { AA_LCDFILTER_LIGHT = 0, AA_LCDFILTER_DEFAULT, AA_LCDFILTER_NONE };
/* "directread": how the background under JAM1 text is read: measured
   once per pixel format (faster way), the locked bitmap where possible,
   or always ReadPixelArray() */
enum { AA_DIRECT_AUTO = 0, AA_DIRECT_ON, AA_DIRECT_OFF };

struct AAPrefs
{
    struct AAMapping map[AA_MAX_MAPPINGS];
    UWORD nummaps;
    UWORD gamma100;                 /* gamma * 100, default 80 */
    UBYTE charset;
    UBYTE hinting;                  /* AA_HINT_... */
    BOOL  offscreen;                /* use Workbench colours for bitmaps
                                       that belong to no screen */
    BOOL  autodetect;               /* find TTFs of outline fonts via
                                       their .otag files (default on) */
    BOOL  autoreal;                 /* real metrics for detected fonts */
    BOOL  kerning;                  /* pair kerning in real metrics mode */
    BOOL  realstyles;               /* bold/italic text with the family's
                                       own bold/italic TrueType files when
                                       installed, default on */
    BOOL  aga;                      /* antialiasing on palette (AGA)
                                       screens, default off */
    BOOL  antialias;                /* off: TrueType glyphs drawn sharp
                                       (one colour), default on */
    UBYTE subpixel;                 /* AA_SUBPIXEL_..., default off */
    UBYTE lcdfilter;                /* AA_LCDFILTER_..., default "default" */
    UBYTE directread;               /* AA_DIRECT_..., how the background
                                       is read, default auto */
    ULONG cachekb;                  /* glyph cache size in KB */
    ULONG fontmemkb;                /* loaded font files in KB, 0: any */
    char  blacklist[AA_MAX_BLACKLIST][AA_NAME_LEN];
    UWORD numblack;
    /* TrueType file for characters a font does not have; "" = none */
    char  fallback[AA_PATH_LEN];
};

/*
 * Read the preferences file. If path is NULL, ENV:AAText.prefs is tried
 * first, then ENVARC:AAText.prefs. Errors are reported with line numbers
 * to the Shell when report is TRUE. Returns FALSE if no file was found.
 */
BOOL aa_ReadPrefs(struct AAPrefs *prefs, const char *path, BOOL report);

/* The settings AAText uses without a preferences file. */
void aa_DefaultPrefs(struct AAPrefs *prefs);

/*
 * The faster settings for a 68020/030 (AATextPrefs: Edit menu): no
 * subpixel, the bitmap fonts' widths (no real metrics, no kerning),
 * light hinting, a 512 KB glyph cache. The rest of prefs is kept.
 */
void aa_SlowCPUPrefs(struct AAPrefs *prefs);

#endif
