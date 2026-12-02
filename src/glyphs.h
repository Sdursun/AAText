#ifndef AATEXT_GLYPHS_H
#define AATEXT_GLYPHS_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/tasks.h>
#include <graphics/text.h>

#include "prefs.h"

/* Table sizes; entries are allocated 64 at a time as they are needed. */
#define AA_MAX_FONTS    2048    /* bitmap font name + size entries */
#define AA_MAX_FACES    1024    /* TrueType files (loaded or not) */
#define AA_MAX_NAMES    2048    /* font names checked for a .otag */

/* A rendered glyph: 8 bit coverage (gamma corrected), pitch == width. */
struct AAGlyph
{
    struct MinNode  lru;        /* must be first: LRU list node */
    struct AAGlyph *next;       /* hash chain */
    struct AAFont  *font;
    UWORD  code;                /* Amiga character code; bold glyphs:
                                   code | smear << 8; LCD glyphs shifted
                                   by k subpixels: | k << 13 */
    WORD   left;                /* bitmap offset from pen position */
    /*
     * FreeType's bitmap_top: rows above the baseline *line*, so the
     * glyph's last row just above it is row top-1. On the Amiga,
     * tf_Baseline is the pixel row letters stand *on* (their bottom
     * row), so a glyph's first row goes to tf_Baseline + 1 - top.
     */
    WORD   top;
    UWORD  width;               /* pixels */
    UWORD  rows;
    WORD   advance;             /* pixels */
    UBYTE  lcd;                 /* subpixel: 3 values (R, G, B) per pixel,
                                   rows width * 3 bytes; else 1 value */
    ULONG  allocsize;
    UBYTE  data[];
};

/*
 * A bitmap font (name + size) drawn with a TrueType face: either mapped
 * in the prefs, or detected automatically from the font's .otag file.
 */
struct AAFont
{
    char   name[AA_NAME_LEN];   /* without directory and ".font" */
    UWORD  ysize;
    UWORD  pixelsize;           /* from prefs; 0 = automatic */
    UWORD  pxused;              /* pixel size chosen by aa_PrepareFont() */
    struct AAFace *face;
    APTR   ftsize;              /* FT_Size, created on first use */
    /*
     * FT_Size of the fallback face at pxused, for characters the face
     * does not have; created on first use, freed when the fonts are
     * reset (aa_GlyphsReconfigure()) or the entry is retired.
     */
    APTR   fbsize;
    /*
     * Characters (bit c) the face lacks that are drawn from the fallback
     * face. Real metrics: all the fallback has. Safe metrics: only those
     * whose fallback glyph fits the bitmap font's cell, the others keep
     * the face's "missing" box, so no text runs into its neighbours.
     * Set by aa_PrepareFont().
     */
    UBYTE  fbok[32];
    BOOL   prepared;
    BOOL   failed;
    BOOL   real;                /* real TrueType metrics */
    BOOL   mapped;              /* from a mapping in the prefs, not detected */
    /*
     * Replaced or removed while AAText runs (mappings changed): skipped by
     * every lookup. Entries are never freed, a Text() call may still use
     * this one; set under the glyph lock.
     */
    volatile BOOL retired;
    /*
     * Rows to add to tf_Baseline to reach the row the bitmap font's
     * letters actually sit on (measured from its glyph images; some
     * outline engines report a baseline that differs from where they
     * put the glyphs). Set by aa_PrepareFont().
     */
    WORD   yoffset;
    /*
     * Real metrics mode, allocated and filled by aa_PrepareFont() and
     * read-only after that (so measuring needs no lock): advance width
     * and horizontal ink extent [inkl, inkr) relative to the pen, per
     * character code.
     */
    WORD  *adv;
    WORD  *inkl;
    WORD  *inkr;
    /*
     * Units per pixel of adv, inkl, inkr and kern: 1, or 3 with subpixel
     * (LCD) antialiasing, where letters are placed at thirds of a pixel
     * and only the results of the measuring functions are rounded to
     * whole pixels (see metrics.c). Set with the tables.
     */
    UBYTE  sub;
    /*
     * Pair kerning in real metrics mode, from the 'kern' feature of the
     * font's GPOS table, else from its 'kern' table; NULL without
     * kerning. Same rules as adv: filled by aa_PrepareFont(), read
     * without a lock.
     */
    struct AAKern *kern;
    /*
     * Bold/italic text with the family's own faces (aa_StyledFont()):
     * such an entry has the name and size of its plain font (base) and a
     * face of the family; style is what that face provides (FSF_BOLD,
     * FSF_ITALIC). Never found by name, only through its base's styled[]
     * (AA_STYLE_...). Plain entries: base NULL, style 0.
     */
    struct AAFont *base;
    UBYTE  style;
    struct AAFont *styled[3];
};

/* Indexes of AAFont.styled[]: the styles asked for */
#define AA_STYLE_BOLD       0
#define AA_STYLE_ITALIC     1
#define AA_STYLE_BOLDITALIC 2

#define AA_MAX_KERN 32768       /* kerning pairs per font and size */

/*
 * Kerning pairs between character codes, in pixels (non-zero only).
 * Allocated for cap pairs; a later fill reuses the block in place (it
 * may be read meanwhile) and keeps at most cap pairs.
 */
struct AAKern
{
    UWORD first[257];           /* pairs of left code c: first[c]..first[c+1] */
    UWORD cap;
    struct { UBYTE right; BYTE px; } pair[1];   /* [cap], sorted by right;
                                                   px in 1/font->sub px */
};

/* Units of 1/s pixel to pixels: rounded down, up, to the nearest
   (halves up); right for negative values too. s is 1 or 3. */
static inline LONG aa_SubFloor(LONG v, LONG s)
{
    return v >= 0 ? v / s : -((-v + s - 1) / s);
}

static inline LONG aa_SubCeil(LONG v, LONG s)
{
    return -aa_SubFloor(-v, s);
}

static inline LONG aa_SubRound(LONG v, LONG s)
{
    return aa_SubFloor(2 * v + s, 2 * s);
}

/* Kerning between character codes a and b, in pixels / font->sub. */
static inline LONG aa_KernPair(const struct AAFont *font, UBYTE a, UBYTE b)
{
    const struct AAKern *k = font->kern;
    LONG i, end;

    if (!k)
        return 0;
    for (i = k->first[a], end = k->first[a + 1]; i < end; i++)
    {
        if (k->pair[i].right == b)
            return k->pair[i].px;
        if (k->pair[i].right > b)
            break;
    }
    return 0;
}

/*
 * Does this font use real metrics? Only proportional fonts do: programs
 * like the Shell (console.device) position fixed-width text by
 * tf_XSize cells, so fixed-width fonts always keep their cells, even
 * with "real on". Decided by the TextFont alone, so the measuring hooks,
 * Text() and font preparation always agree.
 */
static inline BOOL aa_UseReal(const struct AAFont *font,
                              const struct TextFont *tf)
{
    return font->real && (tf->tf_Flags & FPF_PROPORTIONAL);
}

/* Coverage of pixel x of row y of a glyph, one value (LCD: the mean). */
static inline UBYTE aa_GlyphCov(const struct AAGlyph *g, LONG x, LONG y)
{
    const UBYTE *p;

    if (!g->lcd)
        return g->data[y * g->width + x];
    p = g->data + (y * g->width + x) * 3;
    return (p[0] + p[1] + p[2]) / 3;
}

/* Gamma corrected coverage values, filled by aa_GlyphsInit(). */
extern UBYTE aa_GammaLUT[256];

/*
 * Load all TTF files named in the prefs into memory and open them with
 * FreeType. Must be called from a DOS process before the patch is
 * installed. Returns the number of usable font mappings.
 */
LONG aa_GlyphsInit(const struct AAPrefs *prefs, BOOL report);
void aa_GlyphsCleanup(void);

/* FALSE if aa_GlyphsInit() could not set up FreeType (e.g. no library). */
BOOL aa_GlyphsReady(void);

/*
 * Apply the settings that can change while AAText runs: gamma, hinting,
 * charset, cache size, automatic detection. Flushes the glyph cache and
 * sets fonts up again on next use. From AAText's own process only.
 */
void aa_GlyphsReconfigure(const struct AAPrefs *prefs);

/* Counts for the STATUS message: font entries, loaded files and their
   bytes, glyph cache bytes and glyphs. */
void aa_GlyphsStatus(LONG *numfonts, LONG *numfaces, ULONG *facebytes,
                     ULONG *bytes, ULONG *glyphs);

/*
 * Mapping for a TextFont, or NULL. Lock-free in the common case. With
 * automatic detection, an unknown font name is queued for the helper
 * process (see aa_SetHelper) and the caller waits until it is loaded
 * (input.device gets NULL meanwhile);
 * a detected font gets an entry for each size on first use.
 */
struct AAFont *aa_FindFont(struct TextFont *tf);

/*
 * The entry to draw and measure font with when algostyle (rp->AlgoStyle)
 * asks for bold and/or italic: one using the family's own bold, italic
 * or bold italic file if it is installed ("realstyles on", detected
 * fonts only), else font itself. *rest gets the styles still to be done
 * algorithmically (underline always; italic when only a bold face
 * exists, ...). May wait for the helper to find and load the file, like
 * aa_FindFont(). Glyph lock not held.
 */
struct AAFont *aa_StyledFont(struct AAFont *font, struct TextFont *tf,
                             UBYTE algostyle, UBYTE *rest);

/*
 * Automatic detection runs file I/O in AAText's own process: Text() may
 * be called by tasks that cannot use DOS (input.device). aa_FindFont()
 * signals the helper and waits (except on input.device); the helper
 * calls aa_ResolvePending(), then aa_WakeWaiters(). aa_SetHelper(NULL)
 * wakes all waiters and stops further waits.
 */
void aa_SetHelper(struct Task *task, ULONG sigmask);
LONG aa_ResolvePending(BOOL report);
void aa_WakeWaiters(void);

/*
 * TrueType files are kept in memory while a font that uses them is open.
 * Over the "fontmem" budget, files of fonts no longer open in the system
 * are freed, least recently used first; a freed file is loaded again
 * (by the helper, like detection) when its font is used again.
 * aa_GlyphsSetGfx() gives the font list to look at; without it nothing
 * is freed.
 */
struct GfxBase;
void aa_GlyphsSetGfx(struct GfxBase *gfx);

/*
 * Check font names without a usable .otag again (a font installed while
 * AAText runs); the next aa_ResolvePending() loads what is there now.
 */
void aa_RetryMissingFonts(void);

/* Queue a font name (as in tf_Message.mn_Node.ln_Name) for detection. */
void aa_RequestFont(const char *fontname);

/*
 * Font mappings changed (RELOAD/APPLY): retire the entries of mappings
 * that are gone or changed, add the new ones (a mapping replaces a
 * detected font of the same name and size). realok: the measuring
 * functions are patched, so mappings may use real metrics; without,
 * new "real" mappings use safe metrics and TRUE is returned (they need
 * a restart). AAText's own process only.
 */
BOOL aa_GlyphsSetMappings(const struct AAPrefs *old,
                          const struct AAPrefs *new, BOOL realok);

/* The TrueType file a font is drawn with (tests, diagnostics). */
const char *aa_FontFile(const struct AAFont *font);

/* All font entries, for preparing them at startup. */
LONG aa_FontCount(void);
struct AAFont *aa_FontAt(LONG i);

/*
 * Glyph access. All of the following must be called between
 * aa_LockGlyphs() and aa_UnlockGlyphs(), and nothing that may wait for
 * a layer or Intuition lock may be called while the lock is held.
 * Glyph pointers stay valid only until aa_UnlockGlyphs().
 */
void aa_LockGlyphs(void);
void aa_UnlockGlyphs(void);
BOOL aa_PrepareFont(struct AAFont *font, struct TextFont *tf);
struct AAGlyph *aa_GetGlyph(struct AAFont *font, UBYTE code);
/* the glyph made bold with smear pixels, see glyphs.c; NULL: blend twice */
struct AAGlyph *aa_GetBoldGlyph(struct AAFont *font, UBYTE code, LONG smear);
/* an LCD glyph k (0-2) subpixels further right, cached, see glyphs.c */
struct AAGlyph *aa_GetShiftedGlyph(struct AAGlyph *g, LONG k);

/* Current cache size, for tests and statistics (lock held). */
void aa_GetCacheStats(ULONG *bytes, ULONG *count);

#ifdef DEBUG
void aa_PrintGlyphStats(void);
#endif

#endif
