/*
 * AAText - TrueType faces, font detection, glyph rendering and cache.
 *
 * FreeType is only ever called on AAText's own stack (StackSwap), since
 * Text() callers such as input.device have only ~3 KB of stack left, and
 * only while aa_GlyphSem is held. That one semaphore also protects the
 * glyph cache, the shared render stack and additions to the font and
 * name tables. While it is held, no graphics/layers/intuition function
 * is called, so it can never take part in a deadlock with layer locks
 * held by our callers.
 *
 * Fonts are found in two ways: explicit mappings from the prefs file,
 * and automatic detection: an outline font installed with a font manager
 * has a .otag file next to its .font file, naming the TrueType file and
 * the code page. Reading it needs DOS, so Text() only queues the font
 * name and AAText's own process (the helper) resolves it.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <graphics/text.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <math.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_LCD_FILTER_H
#include FT_MODULE_H
#include FT_ADVANCES_H
#include FT_SIZES_H
#include FT_DRIVER_H
#include FT_TRUETYPE_TABLES_H
#include FT_TRUETYPE_TAGS_H

#ifdef AA_USE_AATEXTLIB
/*
 * USE_AATEXTLIB=1 build: FreeType comes from freetype2.library 2.x. The
 * proto file turns every FreeType call into a call through the library
 * vector; it must follow the FreeType headers.
 */
#include <proto/freetype2.h>
struct Library *FreeType2Base;
#endif

/* src/ft/aa_ftsystem.c (internal FreeType API, not in public headers) */
FT_Memory FT_New_Memory(void);
void FT_Done_Memory(FT_Memory memory);

#include "glyphs.h"
#include "otag.h"
#include "charsets.h"
#include "fontfile.h"
#include "debug.h"
#include "gposkern.h"
#include "emojiface.h"

#define AA_STACK_SIZE   (32 * 1024)
#define AA_HASH_SIZE    256
#define AA_MAX_FONTFILE (8 * 1024 * 1024)
#define AA_MAX_OTAG     (64 * 1024)

enum { FACE_BROKEN = 0, FACE_LOADED, FACE_UNLOADED };

struct AAFace
{
    char    path[AA_PATH_LEN];
    APTR    data;               /* the whole file while FACE_LOADED */
    ULONG   size;
    FT_Face face;               /* NULL unless FACE_LOADED */
    LONG    facenum;
    volatile UBYTE state;       /* FACE_... */
    volatile UBYTE reload;      /* unloaded, and Text() wants it again */
    volatile ULONG lastuse;     /* aa_UseTick of its last use */
    BOOL    hascodepage;
    BOOL    envpage;            /* .otag without one: ENV:ftcodepage */
    UWORD   codepage[256];      /* from the .otag: character -> Unicode */
    /*
     * Detected fonts: the faces of the same family for bold, italic and
     * bold italic text (AA_STYLE_...), NULL where the family has none.
     * Looked for by the helper on the first styled Text() (stylestate),
     * loaded only when used.
     */
    struct AAFace *style[3];
    volatile UBYTE stylestate;  /* STYLE_... */
};

enum { STYLE_UNKNOWN = 0, STYLE_QUEUED, STYLE_DONE };

enum { NAME_PENDING = 1, NAME_READY, NAME_NONE };

/* A font name checked (or queued) for automatic detection. */
struct AAName
{
    char           name[AA_NAME_LEN];
    char           otag[AA_PATH_LEN];
    volatile UBYTE state;
    struct AAFace *face;
};

/* stub.s */
extern LONG aa_CallOnStack(struct StackSwapStruct *sss,
                           LONG (*func)(APTR), APTR arg);

UBYTE aa_GammaLUT[256];

static struct SignalSemaphore aa_GlyphSem;
static APTR aa_Stack;
static FT_Memory aa_FTMemory;
static FT_Library aa_FTLib;

/*
 * Tables only grow while AAText runs. An entry is filled completely
 * before the count is raised, so readers can scan them without a lock.
 * They are allocated in chunks of AA_CHUNK entries that never move, so
 * a pointer to an entry stays valid. Faces are only added by AAText's
 * own process.
 */
#define AA_CHUNK 64

static struct AAFace *aa_FaceChunk[AA_MAX_FACES / AA_CHUNK];
static volatile LONG aa_NumFaces;
static struct AAFont *aa_FontChunk[AA_MAX_FONTS / AA_CHUNK];
static volatile LONG aa_NumFonts;
static struct AAName *aa_NameChunk[AA_MAX_NAMES / AA_CHUNK];
static volatile LONG aa_NumNames;

#define FACE(i) (&aa_FaceChunk[(i) / AA_CHUNK][(i) % AA_CHUNK])
#define FONT(i) (&aa_FontChunk[(i) / AA_CHUNK][(i) % AA_CHUNK])
#define NAME(i) (&aa_NameChunk[(i) / AA_CHUNK][(i) % AA_CHUNK])

/* Entry n of a chunked table (allocated if new), or NULL if it is full
   or there is no memory. Called before the count is raised. */
static APTR NewEntry(APTR *chunks, LONG maxchunks, LONG n, ULONG size)
{
    LONG c = n / AA_CHUNK;

    if (c >= maxchunks)
        return NULL;
    if (!chunks[c] && !(chunks[c] = AllocVec(size * AA_CHUNK,
                                             MEMF_ANY | MEMF_CLEAR)))
        return NULL;
    return (UBYTE *)chunks[c] + (n % AA_CHUNK) * size;
}

static void FreeChunks(APTR *chunks, LONG maxchunks)
{
    LONG c;

    for (c = 0; c < maxchunks; c++)
    {
        if (chunks[c])
            FreeVec(chunks[c]);
        chunks[c] = NULL;
    }
}

/* Loaded files: their bytes, the budget ("fontmem"), the use clock */
static ULONG aa_FaceBytes;
static ULONG aa_FaceLimit = AA_DEFAULT_FONTMEM_KB * 1024;
static volatile ULONG aa_UseTick;

/* the system's font list (graphics.library); NULL: nothing is freed */
static struct GfxBase *aa_Gfx;

void aa_GlyphsSetGfx(struct GfxBase *gfx)
{
    aa_Gfx = gfx;
}

static UBYTE aa_Charset;
static BOOL aa_AutoDetect;
static BOOL aa_AutoReal;
static BOOL aa_Kerning = TRUE;        /* fixed while AAText runs, like real */
static BOOL aa_RealStyles = TRUE;     /* see aa_StyledFont() */
/*
 * The fallback face (prefs "fallback"): characters a font does not have
 * are drawn from it. Kept loaded (TrimFaces() skips it); replaced only
 * by aa_GlyphsReconfigure(), under the glyph lock.
 */
static struct AAFace *aa_Fallback;

/*
 * aa_FindFont() runs for every Text() call, also for fonts AAText leaves
 * alone, and compares names against all fonts and detected names. This
 * cache remembers recent answers. aa_FontGen changes whenever an answer
 * could change (font added, name resolved, settings, font failed); an
 * entry from another generation is ignored. The full font name is
 * compared, since a closed TextFont's memory may be reused for another
 * font. Entries are read and written inside Forbid(), Text() runs on
 * any task.
 */
#define AA_LOOKUP_SLOTS 64
#define AA_LOOKUP_NAME  64

static volatile ULONG aa_FontGen = 1;

static struct
{
    struct TextFont *tf;
    ULONG  gen;
    UWORD  ysize;
    struct AAFont *font;        /* NULL: AAText leaves this font alone */
    char   name[AA_LOOKUP_NAME];
} aa_Lookup[AA_LOOKUP_SLOTS];
static UBYTE aa_Hinting;
/*
 * Antialiasing off: glyphs are loaded with FreeType's hinting for one
 * colour output (aa_MonoFlags) and their coverage is cut at 50% (our
 * build has no "raster" module for FT_RENDER_MODE_MONO); the advance
 * tables keep
 * aa_LoadFlags, so widths and layouts do not change with the setting.
 */
static BOOL aa_AntiAlias = TRUE;
/* subpixel: LCD glyphs (3 values a pixel), only with antialiasing */
static UBYTE aa_Subpixel = AA_SUBPIXEL_OFF;
static UBYTE aa_LcdFilter = AA_LCDFILTER_DEFAULT;
static FT_Int32 aa_MonoFlags = FT_LOAD_TARGET_MONO | FT_LOAD_FORCE_AUTOHINT |
                               FT_LOAD_NO_BITMAP;

/*
 * FT_Load_Glyph() flags for every glyph load - rendering, real metrics
 * tables and size selection alike, so measured and drawn widths agree.
 * Set from the "hinting" preference in aa_GlyphsInit().
 */
static FT_Int32 aa_LoadFlags = FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP;
/*
 * ENV:ftcodepage: 256 big-endian UWORDs, character code -> Unicode.
 * freetype2.library uses it for fonts whose .otag has no code page;
 * otherwise it maps 1:1 (ISO-8859-1), as AAText's charset default does.
 */
static UWORD aa_EnvCodePage[256];
static BOOL aa_HaveEnvCodePage;

static struct Task *aa_HelperTask;
static ULONG aa_HelperSig;

/*
 * Text() callers waiting for the helper to load a font (WaitHelper()).
 * The list is only touched inside Forbid(); the nodes live on the
 * waiters' stacks.
 */
struct AAWaiter
{
    struct AAWaiter *next;
    struct Task     *task;
    volatile BOOL    done;
};
static struct AAWaiter *aa_Waiters;
#define AA_WAIT_ROUNDS 3

static struct AAGlyph *aa_Hash[AA_HASH_SIZE];
static struct MinList aa_LRU;           /* most recently used first */
static ULONG aa_CacheBytes;
static ULONG aa_CacheCount;
static ULONG aa_CacheLimit = AA_DEFAULT_CACHE_KB * 1024;

#ifdef DEBUG
static ULONG stat_hits, stat_misses, stat_evictions, stat_missing;
#endif

/*
 * Character code -> Unicode. Detected fonts carry the code page of
 * their .otag file; mapped fonts use the "charset" preference
 * (tables in charsets.c).
 */
static ULONG ToUnicode(const struct AAFace *face, UBYTE c)
{
    if (face->hascodepage)
        return face->codepage[c] ? face->codepage[c] : c;

    return aa_CharsetToUnicode(aa_Charset, c);
}

static int ToLower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static BOOL StrEq(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return *a == *b;
}

static BOOL StrIEq(const char *a, const char *b)
{
    while (*a && ToLower(*a) == ToLower(*b))
    {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void StrCopy(char *dst, const char *src, int size)
{
    int i;

    for (i = 0; i < size - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

static LONG StrLen(const char *s)
{
    LONG n = 0;

    while (s[n])
        n++;
    return n;
}

/* Length of s without a trailing ".font" (any case). */
static LONG StemLen(const char *s)
{
    LONG len = StrLen(s);

    if (len > 5 && s[len - 5] == '.' && StrIEq(&s[len - 4], "font"))
        len -= 5;
    return len;
}

/* "Work:Fonts/Arial.font" -> "Arial" */
static void BaseName(const char *src, char *dst)
{
    const char *p = src;
    LONG len, i;

    for (; *src; src++)
        if (*src == ':' || *src == '/')
            p = src + 1;
    len = StemLen(p);
    if (len > AA_NAME_LEN - 1)
        len = AA_NAME_LEN - 1;
    for (i = 0; i < len; i++)
        dst[i] = p[i];
    dst[i] = 0;
}

/* Must hold aa_GlyphSem: there is only one render stack. */
static LONG RunOnRenderStack(LONG (*func)(APTR), APTR arg)
{
    struct StackSwapStruct sss;

    sss.stk_Lower = aa_Stack;
    sss.stk_Upper = (ULONG)aa_Stack + AA_STACK_SIZE;
    sss.stk_Pointer = (APTR)sss.stk_Upper;
    return aa_CallOnStack(&sss, func, arg);
}

/* ------------------------------------------------------------------ */
/* Loading (AAText's own process only)                                 */
/* ------------------------------------------------------------------ */

static void ReportError(BOOL report, const char *fmt, LONG a, LONG b)
{
    LONG args[2];

    D((fmt, a, b));
    if (!report || !Output())
        return;
    args[0] = a;
    args[1] = b;
    VPrintf((CONST_STRPTR)fmt, args);
}

/* Read a whole file into AllocVec() memory; NULL on error. */
static APTR ReadFile(const char *path, ULONG maxsize, ULONG *sizep)
{
    BPTR fh;
    struct FileInfoBlock *fib;
    LONG size = -1;
    APTR data;

    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return NULL;
    fib = AllocDosObject(DOS_FIB, NULL);
    if (fib)
    {
        if (ExamineFH(fh, fib))
            size = fib->fib_Size;
        FreeDosObject(DOS_FIB, fib);
    }
    if (size <= 0 || (ULONG)size > maxsize ||
        !(data = AllocVec(size, MEMF_ANY)))
    {
        Close(fh);
        return NULL;
    }
    if (Read(fh, data, size) != size)
    {
        Close(fh);
        FreeVec(data);
        return NULL;
    }
    Close(fh);
    *sizep = size;
    return data;
}

/*
 * Apply aa_Hinting: load flags for every glyph load, and the TrueType
 * interpreter version (a library-wide property, so it is set back to
 * v40 for the other modes). On the render stack, glyph lock held.
 *
 * Subpixel glyphs are loaded for the LCD target: the v40 interpreter
 * then runs in its ClearType mode instead of the grayscale one, and the
 * autohinter (fonts without hints of their own) leaves the horizontal
 * direction alone instead of moving stems to whole pixels, which would
 * throw away the third-of-a-pixel positions. "full" (v35) hints the
 * horizontal direction too, which gives coloured fringes: with subpixel
 * it is the same as "normal".
 */
static LONG SetHintingOnStack(APTR arg)
{
    BOOL lcd = aa_AntiAlias && aa_Subpixel != AA_SUBPIXEL_OFF;
    FT_UInt version = aa_Hinting == AA_HINT_FULL && !lcd ?
                      TT_INTERPRETER_VERSION_35 : TT_INTERPRETER_VERSION_40;

    FT_Property_Set(aa_FTLib, "truetype", "interpreter-version", &version);
    /* subpixel: FreeType's LCD filter ("lcdfilter"; light: less blur,
       default: fewer coloured fringes) */
    FT_Library_SetLcdFilter(aa_FTLib,
        aa_LcdFilter == AA_LCDFILTER_DEFAULT ? FT_LCD_FILTER_DEFAULT :
        aa_LcdFilter == AA_LCDFILTER_NONE ? FT_LCD_FILTER_NONE :
        FT_LCD_FILTER_LIGHT);

    switch (aa_Hinting)
    {
        case AA_HINT_NONE:
            aa_LoadFlags = FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP;
            break;

        case AA_HINT_LIGHT:
            /* autofit module: vertical-only hinting, any font (for the
               autohinter the LCD target is the same) */
            aa_LoadFlags = FT_LOAD_TARGET_LIGHT | FT_LOAD_FORCE_AUTOHINT |
                           FT_LOAD_NO_BITMAP;
            break;

        default:    /* normal (v40) and full (v35): the font's own hints */
            aa_LoadFlags = (lcd ? FT_LOAD_TARGET_LCD : FT_LOAD_DEFAULT) |
                           FT_LOAD_NO_BITMAP;
            break;
    }
    return 0;
}

static LONG InitLibraryOnStack(APTR arg)
{
    FT_Error err = FT_New_Library(aa_FTMemory, &aa_FTLib);

    if (err)
        return err;
    FT_Add_Default_Modules(aa_FTLib);
    return SetHintingOnStack(NULL);
}

/*
 * LoadFace(): no outlines to draw text with. AAText renders outlines
 * only: bitmap-only fonts (BDF, PCF, CBDT/sbix emoji) and colour emoji
 * fonts without letters (emojiface.h) are left to the system. Without
 * PNG support AAText's FreeType does not even mark CBDT fonts as colour
 * fonts, so the scalable test is what catches them here.
 */
#define AA_ERR_EMOJI 0x7FFF

static LONG OpenFaceOnStack(APTR arg)
{
    struct AAFace *f = arg;
    LONG err = FT_New_Memory_Face(aa_FTLib, f->data, f->size, f->facenum,
                                  &f->face);

    if (!err && (!FT_IS_SCALABLE(f->face) || aa_IsEmojiFace(f->face)))
    {
        FT_Done_Face(f->face);
        f->face = NULL;
        err = AA_ERR_EMOJI;
    }
    return err;
}

static LONG DoneLibraryOnStack(APTR arg)
{
    FT_Done_Library(aa_FTLib);
    return 0;
}

/*
 * Find or load a TrueType face. ot (may be NULL) supplies the code page.
 * Takes the glyph lock only around FreeType, never around file I/O.
 */
/*
 * Like freetype2.library: a detected font whose .otag has no code page
 * uses ENV:ftcodepage when it is set. Called with aa_GlyphSem held.
 */
static void SetEnvCodePage(struct AAFace *f)
{
    if (!f->envpage)
        return;
    f->hascodepage = aa_HaveEnvCodePage;
    if (aa_HaveEnvCodePage)
        CopyMem(aa_EnvCodePage, f->codepage, sizeof(f->codepage));
}

/* Read ENV:ftcodepage into buf; TRUE if it is set and complete. */
static BOOL ReadEnvCodePage(UWORD *buf)
{
    return GetVar((CONST_STRPTR)"ftcodepage", (STRPTR)buf,
                  256 * sizeof(UWORD),
                  LV_VAR | GVF_BINARY_VAR | GVF_DONT_NULL_TERM) ==
           (LONG)(256 * sizeof(UWORD));
}

static LONG DoneFaceOnStack(APTR arg)
{
    FT_Done_Face(((struct AAFace *)arg)->face);
    return 0;
}

/*
 * Free a loaded file. Its fonts lose their FreeType sizes (freed with
 * the face) and are set up again after a reload; their real metrics
 * tables and cached glyphs stay. AAText's own process only.
 */
static void UnloadFace(struct AAFace *f)
{
    LONG i;

    ObtainSemaphore(&aa_GlyphSem);
    for (i = 0; i < aa_NumFonts; i++)
    {
        struct AAFont *font = FONT(i);

        if (font->face == f)
        {
            font->prepared = FALSE;
            font->ftsize = NULL;
        }
    }
    RunOnRenderStack(DoneFaceOnStack, f);
    f->face = NULL;
    f->state = FACE_UNLOADED;
    aa_FontGen++;               /* cached lookups see it unloaded */
    ReleaseSemaphore(&aa_GlyphSem);

    FreeVec(f->data);
    f->data = NULL;
    aa_FaceBytes -= f->size;
    D(("AAText: unloaded %s (%ld KB loaded now)\n", (ULONG)f->path,
       aa_FaceBytes / 1024));
}

/* Base names of the fonts open in the system right now */
#define AA_MAX_OPEN 256
static char aa_Open[AA_MAX_OPEN][AA_NAME_LEN];
static LONG aa_NumOpen;

static void BaseName(const char *src, char *dst);

static void CollectOpenFonts(void)
{
    struct Node *node;

    aa_NumOpen = 0;
    if (!aa_Gfx)
    {
        aa_NumOpen = AA_MAX_OPEN;   /* unknown: everything counts as open */
        return;
    }
    Forbid();
    for (node = aa_Gfx->TextFonts.lh_Head; node->ln_Succ &&
         aa_NumOpen < AA_MAX_OPEN; node = node->ln_Succ)
        /* closed fonts stay in the list until memory is flushed */
        if (node->ln_Name && ((struct TextFont *)node)->tf_Accessors)
            BaseName(node->ln_Name, aa_Open[aa_NumOpen++]);
    Permit();
}

static BOOL IsOpen(const char *name)
{
    LONG i;

    for (i = 0; i < aa_NumOpen; i++)
        if (StrIEq(aa_Open[i], name))
            return TRUE;
    return FALSE;
}

/* Is a font that uses face f open in the system? */
static BOOL FaceInUse(const struct AAFace *f)
{
    LONG i;

    if (aa_NumOpen == AA_MAX_OPEN)
        return TRUE;            /* list incomplete: keep everything */
    for (i = 0; i < aa_NumFonts; i++)
        if (FONT(i)->face == f && IsOpen(FONT(i)->name))
            return TRUE;
    for (i = 0; i < aa_NumNames; i++)
        if (NAME(i)->face == f && IsOpen(NAME(i)->name))
            return TRUE;
    return FALSE;
}

/*
 * Over the budget: free the least recently used files whose fonts are
 * not open, never keep. Files still in use stay, even over the budget.
 */
static void TrimFaces(const struct AAFace *keep)
{
    if (!aa_FaceLimit || aa_FaceBytes <= aa_FaceLimit)
        return;
    CollectOpenFonts();
    while (aa_FaceBytes > aa_FaceLimit)
    {
        struct AAFace *oldest = NULL;
        LONG i;

        for (i = 0; i < aa_NumFaces; i++)
        {
            struct AAFace *f = FACE(i);

            if (f != keep && f != aa_Fallback && f->state == FACE_LOADED &&
                (!oldest || f->lastuse < oldest->lastuse) && !FaceInUse(f))
                oldest = f;
        }
        if (!oldest)
            break;
        UnloadFace(oldest);
    }
}

/* Read and open f's file; FACE_BROKEN if that fails. Own process. */
static BOOL LoadFace(struct AAFace *f, BOOL report)
{
    LONG err;

    f->data = ReadFile(f->path, AA_MAX_FONTFILE, &f->size);
    if (!f->data)
    {
        ReportError(report, "AAText: cannot load %s\n", (LONG)f->path, 0);
        f->state = FACE_BROKEN;
        return FALSE;
    }

    ObtainSemaphore(&aa_GlyphSem);
    err = RunOnRenderStack(OpenFaceOnStack, f);
    if (!err)
    {
        f->lastuse = ++aa_UseTick;
        f->state = FACE_LOADED;
        aa_FontGen++;
    }
    ReleaseSemaphore(&aa_GlyphSem);
    if (err == AA_ERR_EMOJI)
        ReportError(report, "AAText: %s has no outlines (bitmap or "
                    "emoji font), left to the system\n", (LONG)f->path, 0);
    else if (err)
        ReportError(report, "AAText: FreeType error %ld opening %s\n",
                    err, (LONG)f->path);
    if (err)
    {
        FreeVec(f->data);
        f->data = NULL;
        f->face = NULL;
        f->state = FACE_BROKEN;
        return FALSE;
    }
    aa_FaceBytes += f->size;
    D(("AAText: loaded %s: \"%s\" %s, %ld glyphs, %ld units/em, %ld KB "
       "loaded\n", (ULONG)f->path, (ULONG)f->face->family_name,
       (ULONG)(f->face->style_name ? f->face->style_name : ""),
       f->face->num_glyphs, (LONG)f->face->units_per_EM,
       aa_FaceBytes / 1024));
    TrimFaces(f);
    return TRUE;
}

/*
 * The face entry for path/facenum; load: loaded (NULL if that fails),
 * else only the entry, loaded when Text() first uses it (as a file freed
 * over the budget). ot (may be NULL) supplies the code page. Takes the
 * glyph lock only around FreeType, never around file I/O. AAText's own
 * process only.
 */
static struct AAFace *FaceEntry(const char *path, LONG facenum,
                                const struct AAOTagInfo *ot, BOOL load,
                                BOOL report)
{
    struct AAFace *f;
    LONG i;

    for (i = 0; i < aa_NumFaces; i++)
    {
        f = FACE(i);
        if (f->facenum == facenum && StrEq(f->path, path))
        {
            if (!load)
                return f->state != FACE_BROKEN ? f : NULL;
            if (f->state == FACE_UNLOADED)
                LoadFace(f, report);
            return f->state == FACE_LOADED ? f : NULL;
        }
    }

    f = NewEntry((APTR *)aa_FaceChunk, AA_MAX_FACES / AA_CHUNK, aa_NumFaces,
                 sizeof(*f));
    if (!f)
    {
        ReportError(report, "AAText: too many TrueType files (%ld)\n",
                    AA_MAX_FACES, 0);
        return NULL;
    }

    StrCopy(f->path, path, AA_PATH_LEN);
    f->facenum = facenum;
    f->face = NULL;
    f->data = NULL;
    f->state = load ? FACE_BROKEN : FACE_UNLOADED;
    f->reload = FALSE;
    f->size = 0;
    f->lastuse = 0;
    f->style[0] = f->style[1] = f->style[2] = NULL;
    f->stylestate = STYLE_UNKNOWN;
    /* the semaphore: aa_GlyphsReconfigure() may replace the ENV table */
    ObtainSemaphore(&aa_GlyphSem);
    f->hascodepage = ot && ot->hascodepage;
    f->envpage = ot && !ot->hascodepage;
    if (f->hascodepage)
        CopyMem((APTR)ot->codepage, f->codepage, sizeof(f->codepage));
    else
        SetEnvCodePage(f);
    ReleaseSemaphore(&aa_GlyphSem);
    aa_NumFaces++;          /* failed loads are remembered too */

    if (!load)
        return f;           /* loaded when Text() first asks for it */
    return LoadFace(f, report) ? f : NULL;
}

/*
 * Find or load a TrueType face. ot (may be NULL) supplies the code page.
 * Takes the glyph lock only around FreeType, never around file I/O.
 * AAText's own process only.
 */
static struct AAFace *GetFace(const char *path, LONG facenum,
                              const struct AAOTagInfo *ot, BOOL report)
{
    return FaceEntry(path, facenum, ot, TRUE, report);
}

/*
 * A font found for Text(): its file loaded? Unloaded: ask the helper to
 * load it again and leave this text to the bitmap font meanwhile, as for
 * a font seen for the first time (*final FALSE: not cached).
 */
static struct AAFont *Usable(struct AAFont *font, BOOL *final)
{
    struct AAFace *f;

    if (!font || font->failed || font->retired)
        return NULL;
    f = font->face;
    if (f->state == FACE_LOADED)
    {
        f->lastuse = ++aa_UseTick;
        return font;
    }
    if (f->state == FACE_UNLOADED)
    {
        *final = FALSE;
        if (!f->reload)
        {
            f->reload = TRUE;
            if (aa_HelperTask)
                Signal(aa_HelperTask, aa_HelperSig);
        }
    }
    return NULL;
}

/*
 * Append a font entry; base, style: see AAFont. Caller holds aa_GlyphSem
 * or is still in init.
 */
static struct AAFont *AddFontEx(const char *name, UWORD ysize, UWORD px,
                                BOOL real, struct AAFace *face, BOOL mapped,
                                struct AAFont *base, UBYTE style)
{
    struct AAFont *f;

    f = NewEntry((APTR *)aa_FontChunk, AA_MAX_FONTS / AA_CHUNK, aa_NumFonts,
                 sizeof(*f));
    if (!f)
        return NULL;
    StrCopy(f->name, name, AA_NAME_LEN);
    f->ysize = ysize;
    f->pixelsize = px;
    f->real = real;
    f->face = face;
    f->ftsize = NULL;
    f->fbsize = NULL;
    memset(f->fbok, 0, sizeof(f->fbok));
    f->prepared = FALSE;
    f->failed = FALSE;
    f->mapped = mapped;
    f->retired = FALSE;
    f->adv = f->inkl = f->inkr = NULL;
    f->kern = NULL;
    f->yoffset = 0;
    f->sub = 1;
    f->base = base;
    f->style = style;
    f->styled[0] = f->styled[1] = f->styled[2] = NULL;
    aa_NumFonts++;          /* publish after the entry is complete */
    aa_FontGen++;
    return f;
}

static struct AAFont *AddFont(const char *name, UWORD ysize, UWORD px,
                              BOOL real, struct AAFace *face, BOOL mapped)
{
    return AddFontEx(name, ysize, px, real, face, mapped, NULL, 0);
}

/* Coverage -> gamma corrected coverage. Uses floating point: call it
   from AAText's own process, never from Text(). */
static void MakeGammaLUT(UWORD gamma100, UBYTE *lut)
{
    double gamma = gamma100 / 100.0;
    LONG i;

    for (i = 0; i < 256; i++)
        lut[i] = (UBYTE)(pow(i / 255.0, 1.0 / gamma) * 255.0 + 0.5);
}

LONG aa_GlyphsInit(const struct AAPrefs *prefs, BOOL report)
{
    LONG i, err;

    InitSemaphore(&aa_GlyphSem);
    aa_LRU.mlh_Head = (struct MinNode *)&aa_LRU.mlh_Tail;
    aa_LRU.mlh_Tail = NULL;
    aa_LRU.mlh_TailPred = (struct MinNode *)&aa_LRU.mlh_Head;
    aa_CacheLimit = prefs->cachekb * 1024;
    aa_FaceLimit = prefs->fontmemkb * 1024;
    aa_Charset = prefs->charset;
    aa_AutoDetect = prefs->autodetect;
    aa_AutoReal = prefs->autoreal;
    aa_Kerning = prefs->kerning;
    aa_RealStyles = prefs->realstyles;
    aa_Hinting = prefs->hinting;
    aa_AntiAlias = prefs->antialias;
    aa_Subpixel = prefs->subpixel;
    aa_LcdFilter = prefs->lcdfilter;

    aa_HaveEnvCodePage = ReadEnvCodePage(aa_EnvCodePage);
    D(("AAText: ENV:ftcodepage %s\n",
       (ULONG)(aa_HaveEnvCodePage ? "found" : "not set")));

    MakeGammaLUT(prefs->gamma100, aa_GammaLUT);

#ifdef AA_USE_AATEXTLIB
    FreeType2Base = OpenLibrary((CONST_STRPTR)FREETYPE2LIBNAME, FREETYPE2LIBVERSION);
    if (!FreeType2Base)
    {
        ReportError(report, "AAText: this version needs %s %ld or newer "
                    "(LIBS:)\n", (LONG)FREETYPE2LIBNAME, FREETYPE2LIBVERSION);
        return 0;
    }
#endif
    aa_Stack = AllocVec(AA_STACK_SIZE, MEMF_ANY);
    aa_FTMemory = FT_New_Memory();
    if (!aa_Stack || !aa_FTMemory)
    {
        ReportError(report, "AAText: out of memory\n", 0, 0);
        return 0;
    }

    ObtainSemaphore(&aa_GlyphSem);
    err = RunOnRenderStack(InitLibraryOnStack, NULL);
    ReleaseSemaphore(&aa_GlyphSem);
    if (err)
    {
        aa_FTLib = NULL;
        ReportError(report, "AAText: FreeType initialisation failed\n", 0, 0);
        return 0;
    }

    if (prefs->fallback[0])
        aa_Fallback = GetFace(prefs->fallback, 0, NULL, report);

    for (i = 0; i < prefs->nummaps; i++)
    {
        const struct AAMapping *m = &prefs->map[i];
        struct AAFace *face = GetFace(m->ttfpath, 0, NULL, report);

        if (face)
            AddFont(m->fontname, m->ysize, m->pixelsize, m->real, face,
                    TRUE);
    }
    return aa_NumFonts;
}

static void FlushCache(void)
{
    LONG i;

    if (!aa_LRU.mlh_Head)       /* aa_GlyphsInit() never ran */
        return;
    while (aa_LRU.mlh_TailPred != (struct MinNode *)&aa_LRU)
    {
        struct AAGlyph *g = (struct AAGlyph *)aa_LRU.mlh_Head;

        Remove((struct Node *)&g->lru);
        FreeMem(g, g->allocsize);
    }
    for (i = 0; i < AA_HASH_SIZE; i++)
        aa_Hash[i] = NULL;
    aa_CacheBytes = 0;
    aa_CacheCount = 0;
}

/*
 * Forget every prepared size, so fonts are set up again on next use with
 * the current hinting and code page (real metrics tables included).
 * On the render stack, glyph lock held.
 */
static LONG ResetFontsOnStack(APTR arg)
{
    LONG i;

    for (i = 0; i < aa_NumFonts; i++)
    {
        struct AAFont *f = FONT(i);

        f->prepared = FALSE;    /* first: measuring hooks re-prepare */
        if (f->ftsize)
            FT_Done_Size((FT_Size)f->ftsize);
        f->ftsize = NULL;
        if (f->fbsize)
            FT_Done_Size((FT_Size)f->fbsize);
        f->fbsize = NULL;
        f->failed = FALSE;
    }
    aa_FontGen++;
    return 0;
}

void aa_GlyphsReconfigure(const struct AAPrefs *prefs)
{
    UBYTE lut[256];
    UWORD *page = AllocVec(256 * sizeof(UWORD), MEMF_ANY);
    BOOL havepage = page && ReadEnvCodePage(page);
    struct AAFace *fallback = NULL;
    LONG i;

    MakeGammaLUT(prefs->gamma100, lut);
    if (prefs->fallback[0] && aa_FTLib)
        fallback = GetFace(prefs->fallback, 0, NULL, FALSE);

    ObtainSemaphore(&aa_GlyphSem);
    CopyMem(lut, aa_GammaLUT, sizeof(lut));
    /* ENV:ftcodepage may have been written since (AATextPrefs) */
    if (page)
    {
        aa_HaveEnvCodePage = havepage;
        if (havepage)
            CopyMem(page, aa_EnvCodePage, sizeof(aa_EnvCodePage));
        for (i = 0; i < aa_NumFaces; i++)
            SetEnvCodePage(FACE(i));
    }
    aa_Charset = prefs->charset;
    aa_AutoDetect = prefs->autodetect;
    aa_RealStyles = prefs->realstyles;
    aa_CacheLimit = prefs->cachekb * 1024;
    aa_FaceLimit = prefs->fontmemkb * 1024;
    aa_FontGen++;
    aa_Hinting = prefs->hinting;
    aa_AntiAlias = prefs->antialias;
    aa_Subpixel = prefs->subpixel;
    aa_LcdFilter = prefs->lcdfilter;
    if (aa_FTLib)
    {
        RunOnRenderStack(SetHintingOnStack, NULL);
        FlushCache();
        /* frees the sizes on the old fallback face before it changes */
        RunOnRenderStack(ResetFontsOnStack, NULL);
    }
    aa_Fallback = fallback;
    ReleaseSemaphore(&aa_GlyphSem);
    if (page)
        FreeVec(page);
    TrimFaces(NULL);            /* the budget may be smaller now */
    D(("AAText: reconfigured: gamma %ld, hinting %ld, cache %ld KB\n",
       (LONG)prefs->gamma100, (LONG)prefs->hinting, prefs->cachekb));
}

void aa_GlyphsStatus(LONG *numfonts, LONG *numfaces, ULONG *facebytes,
                     ULONG *bytes, ULONG *glyphs)
{
    LONG i, n = 0;

    ObtainSemaphore(&aa_GlyphSem);
    for (i = 0; i < aa_NumFaces; i++)
        if (FACE(i)->state == FACE_LOADED)
            n++;
    *numfonts = aa_NumFonts;
    *numfaces = n;
    *facebytes = aa_FaceBytes;
    *bytes = aa_CacheBytes;
    *glyphs = aa_CacheCount;
    ReleaseSemaphore(&aa_GlyphSem);
}

BOOL aa_GlyphsReady(void)
{
    return aa_FTLib != NULL;
}

void aa_GlyphsCleanup(void)
{
    LONG i;

    FlushCache();

    if (aa_FTLib)
    {
        ObtainSemaphore(&aa_GlyphSem);
        RunOnRenderStack(DoneLibraryOnStack, NULL);   /* frees faces/sizes */
        ReleaseSemaphore(&aa_GlyphSem);
        aa_FTLib = NULL;
    }
    for (i = 0; i < aa_NumFaces; i++)
    {
        struct AAFace *f = FACE(i);

        if (f->data)
            FreeVec(f->data);
        f->data = NULL;
        f->face = NULL;
        f->state = FACE_BROKEN;
    }
    for (i = 0; i < aa_NumFonts; i++)
    {
        struct AAFont *f = FONT(i);

        if (f->adv)
            FreeVec(f->adv);       /* inkl/inkr share it */
        f->adv = NULL;
        if (f->kern)
            FreeVec(f->kern);
        f->kern = NULL;
    }
    aa_NumFaces = aa_NumFonts = aa_NumNames = 0;
    aa_FaceBytes = 0;
    FreeChunks((APTR *)aa_FaceChunk, AA_MAX_FACES / AA_CHUNK);
    FreeChunks((APTR *)aa_FontChunk, AA_MAX_FONTS / AA_CHUNK);
    FreeChunks((APTR *)aa_NameChunk, AA_MAX_NAMES / AA_CHUNK);

    if (aa_FTMemory)
        FT_Done_Memory(aa_FTMemory);
    aa_FTMemory = NULL;
    if (aa_Stack)
        FreeVec(aa_Stack);
    aa_Stack = NULL;
#ifdef AA_USE_AATEXTLIB
    if (FreeType2Base)
        CloseLibrary(FreeType2Base);
    FreeType2Base = NULL;
#endif
}

/* ------------------------------------------------------------------ */
/* Automatic detection                                                 */
/* ------------------------------------------------------------------ */

void aa_SetHelper(struct Task *task, ULONG sigmask)
{
    Forbid();
    aa_HelperSig = sigmask;
    aa_HelperTask = task;
    Permit();
    /* without a helper nobody would wake them */
    if (!task)
        aa_WakeWaiters();
}

void aa_WakeWaiters(void)
{
    struct AAWaiter *w;

    Forbid();
    while ((w = aa_Waiters))
    {
        struct Task *task = w->task;

        /* the node is on the waiter's stack: done with it before done */
        aa_Waiters = w->next;
        w->done = TRUE;
        Signal(task, SIGF_SINGLE);
    }
    Permit();
}

/*
 * Wait until the helper has gone through the fonts it was asked to
 * load. FALSE: this task must not wait, the caller falls back to the
 * bitmap font as before. input.device does not wait: the mouse pointer
 * would stop while a font loads (menus, user's decision 2026-11-02).
 *
 * The helper does no graphics, layer or Intuition calls while loading
 * and shows no requesters (pr_WindowPtr -1), so a caller holding layer
 * locks cannot block it. SIGF_SINGLE is what exec's semaphores wait on;
 * nobody else waits on it here, it is cleared before use.
 */
static BOOL WaitHelper(void)
{
    static struct Task *inputtask;
    struct Task *me = FindTask(NULL);
    struct AAWaiter w;

    if (!inputtask)
        inputtask = FindTask((CONST_STRPTR)"input.device");
    if (me == inputtask)
        return FALSE;

    w.task = me;
    w.done = FALSE;
    Forbid();
    if (!aa_HelperTask || me == aa_HelperTask)
    {
        Permit();
        return FALSE;
    }
    w.next = aa_Waiters;
    /* unlinked by aa_WakeWaiters() before done is set and we return */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-pointer"
    aa_Waiters = &w;
#pragma GCC diagnostic pop
    SetSignal(0, SIGF_SINGLE);
    Signal(aa_HelperTask, aa_HelperSig);
    while (!w.done)
        Wait(SIGF_SINGLE);
    Permit();
    return TRUE;
}

static LONG FindFontName(const char *base)
{
    LONG i, n = aa_NumNames;

    for (i = 0; i < n; i++)
        if (StrIEq(NAME(i)->name, base))
            return i;
    return -1;
}

/*
 * .otag path for a font name: next to the .font file if the name has a
 * directory, otherwise in FONTS:.
 */
static void OTagPath(const char *fontname, const char *base, char *dst)
{
    const char *p;
    LONG len = 0, i;
    BOOL hasdir = FALSE;

    for (p = fontname; *p; p++)
        if (*p == ':' || *p == '/')
            hasdir = TRUE;

    if (hasdir)
    {
        len = StemLen(fontname);
        if (len > AA_PATH_LEN - 6)
            len = AA_PATH_LEN - 6;
        for (i = 0; i < len; i++)
            dst[i] = fontname[i];
    }
    else
    {
        CopyMem("FONTS:", dst, 6);
        len = 6;
        for (i = 0; base[i] && len < AA_PATH_LEN - 6; i++)
            dst[len++] = base[i];
    }
    CopyMem(".otag", dst + len, 6);
}

void aa_RequestFont(const char *fontname)
{
    char base[AA_NAME_LEN];
    BOOL added = FALSE;

    if (!fontname || !aa_AutoDetect)
        return;
    BaseName(fontname, base);
    if (!base[0] || FindFontName(base) >= 0)
        return;

    ObtainSemaphore(&aa_GlyphSem);
    if (FindFontName(base) < 0)
    {
        struct AAName *n = NewEntry((APTR *)aa_NameChunk,
                                    AA_MAX_NAMES / AA_CHUNK, aa_NumNames,
                                    sizeof(*n));

        if (!n)
        {
            ReleaseSemaphore(&aa_GlyphSem);
            return;
        }

        StrCopy(n->name, base, AA_NAME_LEN);
        OTagPath(fontname, base, n->otag);
        n->face = NULL;
        n->state = NAME_PENDING;
        aa_NumNames++;
        added = TRUE;
    }
    ReleaseSemaphore(&aa_GlyphSem);

    if (added && aa_HelperTask)
        Signal(aa_HelperTask, aa_HelperSig);
}

/* Read a .otag file and load the TrueType file it names. */
static struct AAFace *ResolveName(struct AAName *n, BOOL report)
{
    struct AAOTagInfo *ot;
    struct AAFace *face = NULL;
    UBYTE *buf;
    ULONG size;

    buf = ReadFile(n->otag, AA_MAX_OTAG, &size);
    if (!buf)
    {
        D(("AAText: auto: %s: no .otag, bitmap font\n", (ULONG)n->name));
        return NULL;
    }
    ot = AllocVec(sizeof(*ot), MEMF_ANY);
    if (ot && aa_ParseOTag(buf, size, ot))
    {
        char path[AA_PATH_LEN];
        const char *file = ot->fontfile;
        BPTR lock;

        lock = aa_LockFontFile(file, path);
        if (lock)
        {
            UnLock(lock);
            D(("AAText: auto: %s -> %s (engine \"%s\")\n", (ULONG)n->name,
               (ULONG)path, (ULONG)(ot->engine ? ot->engine : "?")));
            face = GetFace(path, ot->facenum, ot, report);
        }
        else
            ReportError(report, "AAText: %s: font file %s not found\n",
                        (LONG)n->otag, (LONG)file);
    }
    else
        D(("AAText: auto: %s: no TrueType file in .otag\n", (ULONG)n->name));

    if (ot)
        FreeVec(ot);
    FreeVec(buf);
    return face;
}

/*
 * Looking for a family's bold and italic files: .otag files in the same
 * directory whose name starts like the plain font's (cheap to list, and
 * every installer names a family's files alike: Arial, ArialBold,
 * arialbd, DejaVuSans-Bold, ...), with the same OT_Family. Weight and
 * slant from OT_StemWeight and OT_SlantStyle (diskfonttag.h: OTS_Medium
 * 128, OTS_Bold 184; slant 0 upright).
 */
#define STYLE_PREFIX    3       /* characters of the name compared */
#define OTS_MEDIUM      128
#define OTS_BOLD        184

static ULONG WeightOf(ULONG w)
{
    return w == AA_OTAG_NONE ? OTS_MEDIUM : w;
}

/* What a .otag of the family is good for: AA_STYLE_... or -1; *score:
   lower is closer to what that style asks for. */
static LONG StyleOf(const struct AAOTagInfo *plain,
                    const struct AAOTagInfo *ot, ULONG *score)
{
    ULONG w0 = WeightOf(plain->weight), w = WeightOf(ot->weight);
    BOOL italic = ot->slant != AA_OTAG_NONE && ot->slant != 0;
    BOOL bold = w >= w0 + 32;

    if (!ot->family || !StrIEq(ot->family, plain->family))
        return -1;
    /* Condensed Bold is no bold for the normal width */
    if (ot->width != plain->width &&
        (ot->width == AA_OTAG_NONE || plain->width == AA_OTAG_NONE ||
         ot->width + 16 < plain->width || ot->width > plain->width + 16))
        return -1;
    if (bold)
    {
        *score = w > OTS_BOLD ? w - OTS_BOLD : OTS_BOLD - w;
        return italic ? AA_STYLE_BOLDITALIC : AA_STYLE_BOLD;
    }
    if (italic && w + 24 >= w0 && w <= w0 + 24)
    {
        *score = w > w0 ? w - w0 : w0 - w;
        return AA_STYLE_ITALIC;
    }
    return -1;
}

/* Is name a .otag file that starts like plain (not plain itself)? */
static BOOL StyleCandidate(const char *name, const char *plain)
{
    LONG len = StrLen(name), i;

    if (len < 6 || !StrIEq(name + len - 5, ".otag") || StrIEq(name, plain))
        return FALSE;
    for (i = 0; i < STYLE_PREFIX; i++)
        if (!plain[i] || ToLower(name[i]) != ToLower(plain[i]))
            return FALSE;
    return TRUE;
}

/* Read a .otag; *bufp to be freed with FreeVec(). */
static BOOL ReadOTag(const char *path, struct AAOTagInfo *ot, UBYTE **bufp)
{
    ULONG size;

    *bufp = ReadFile(path, AA_MAX_OTAG, &size);
    if (!*bufp)
        return FALSE;
    if (aa_ParseOTag(*bufp, size, ot))
        return TRUE;
    FreeVec(*bufp);
    *bufp = NULL;
    return FALSE;
}

/*
 * Find the bold, italic and bold italic faces of face's family (see
 * above) and set face->style[]; the files are not loaded yet. Helper
 * process only.
 */
static void ResolveStyles(struct AAFace *face, BOOL report)
{
    struct StyleWork
    {
        struct AAOTagInfo plain, ot;
        struct FileInfoBlock fib;
        char   dir[AA_PATH_LEN];
        char   path[AA_PATH_LEN];
        char   best[3][AA_PATH_LEN];
        ULONG  score[3];
    } *w;
    struct AAFace *found[3] = { NULL, NULL, NULL };
    struct AAName *n = NULL;
    UBYTE *plainbuf = NULL, *buf;
    const char *file;
    LONG i, dirlen = 0;
    BPTR lock;

    for (i = 0; i < aa_NumNames && !n; i++)
        if (NAME(i)->state == NAME_READY && NAME(i)->face == face)
            n = NAME(i);
    /* FileInfoBlock must be longword aligned: AllocVec() is */
    w = AllocVec(sizeof(*w), MEMF_ANY);
    if (!n || !w || !ReadOTag(n->otag, &w->plain, &plainbuf) ||
        !w->plain.family)
        goto done;
    /* a bold or italic face itself gets no other faces */
    if (WeightOf(w->plain.weight) >= OTS_BOLD - 16 ||
        (w->plain.slant != AA_OTAG_NONE && w->plain.slant != 0))
        goto done;

    /* the .otag's directory and its file name */
    for (i = 0; n->otag[i]; i++)
        if (n->otag[i] == ':' || n->otag[i] == '/')
            dirlen = i + 1;
    CopyMem(n->otag, w->dir, dirlen);
    w->dir[dirlen] = 0;
    file = n->otag + dirlen;
    for (i = 0; i < 3; i++)
    {
        w->best[i][0] = 0;
        w->score[i] = 0xFFFFFFFFUL;
    }

    lock = Lock((CONST_STRPTR)(dirlen ? w->dir : ""), ACCESS_READ);
    if (lock && Examine(lock, &w->fib))
    {
        while (ExNext(lock, &w->fib))
        {
            const char *name = (const char *)w->fib.fib_FileName;
            ULONG score = 0;
            LONG st;

            if (w->fib.fib_DirEntryType >= 0 || !StyleCandidate(name, file) ||
                dirlen + StrLen(name) >= AA_PATH_LEN)
                continue;
            CopyMem(w->dir, w->path, dirlen);
            StrCopy(w->path + dirlen, name, AA_PATH_LEN - dirlen);
            if (!ReadOTag(w->path, &w->ot, &buf))
                continue;
            st = StyleOf(&w->plain, &w->ot, &score);
            if (st >= 0 && score < w->score[st])
            {
                w->score[st] = score;
                StrCopy(w->best[st], w->path, AA_PATH_LEN);
            }
            FreeVec(buf);
        }
    }
    if (lock)
        UnLock(lock);

    /* entries for the best files; loaded when Text() uses them */
    for (i = 0; i < 3; i++)
    {
        BPTR fl;

        if (!w->best[i][0] || !ReadOTag(w->best[i], &w->ot, &buf))
            continue;
        fl = aa_LockFontFile(w->ot.fontfile, w->path);
        if (fl)
        {
            UnLock(fl);
            found[i] = FaceEntry(w->path, w->ot.facenum, &w->ot, FALSE,
                                 report);
        }
        D(("AAText: %s %s: %s -> %s\n", (ULONG)n->name,
           (ULONG)(i == AA_STYLE_BOLD ? "bold" :
                   i == AA_STYLE_ITALIC ? "italic" : "bold italic"),
           (ULONG)w->best[i], (ULONG)(found[i] ? w->path : "not found")));
        FreeVec(buf);
    }

done:
    ObtainSemaphore(&aa_GlyphSem);
    for (i = 0; i < 3; i++)
        face->style[i] = found[i];
    face->stylestate = STYLE_DONE;
    aa_FontGen++;
    ReleaseSemaphore(&aa_GlyphSem);
    if (plainbuf)
        FreeVec(plainbuf);
    if (w)
        FreeVec(w);
}

/* see glyphs.h */
struct AAFont *aa_StyledFont(struct AAFont *font, struct TextFont *tf,
                             UBYTE algostyle, UBYTE *rest)
{
    struct AAFace *face = font->face;
    struct AAFont *sf;
    UBYTE provided;
    LONG want, idx, round;
    BOOL final;

    *rest = algostyle;
    if (!aa_RealStyles || font->mapped || font->base ||
        !(algostyle & (FSF_BOLD | FSF_ITALIC)) ||
        (tf->tf_Style & (FSF_BOLD | FSF_ITALIC)))   /* styled already */
        return font;

    /* the family's files known? (asked for once, by the helper) */
    for (round = 0; face->stylestate != STYLE_DONE; round++)
    {
        if (face->stylestate == STYLE_UNKNOWN)
        {
            face->stylestate = STYLE_QUEUED;
            if (aa_HelperTask)
                Signal(aa_HelperTask, aa_HelperSig);
        }
        if (round >= AA_WAIT_ROUNDS || !WaitHelper())
            return font;
    }

    want = (algostyle & FSF_BOLD) ? ((algostyle & FSF_ITALIC) ?
                                     AA_STYLE_BOLDITALIC : AA_STYLE_BOLD)
                                  : AA_STYLE_ITALIC;
    idx = want;
    provided = want == AA_STYLE_BOLD ? FSF_BOLD :
               want == AA_STYLE_ITALIC ? FSF_ITALIC : FSF_BOLD | FSF_ITALIC;
    /* bold italic without such a file: bold (sheared) or italic (smeared) */
    if (!face->style[idx] && want == AA_STYLE_BOLDITALIC)
    {
        idx = face->style[AA_STYLE_BOLD] ? AA_STYLE_BOLD : AA_STYLE_ITALIC;
        provided = idx == AA_STYLE_BOLD ? FSF_BOLD : FSF_ITALIC;
    }
    if (!face->style[idx])
        return font;

    sf = font->styled[idx];
    if (!sf || sf->retired || sf->face != face->style[idx])
    {
        ObtainSemaphore(&aa_GlyphSem);
        sf = font->styled[idx];
        if (!sf || sf->retired || sf->face != face->style[idx])
        {
            sf = AddFontEx(font->name, font->ysize, 0, font->real,
                           face->style[idx], FALSE, font, provided);
            if (sf)
                font->styled[idx] = sf;
        }
        ReleaseSemaphore(&aa_GlyphSem);
        if (!sf)
            return font;
    }

    /* its file loaded? else the helper loads it, as for a new font */
    for (round = 0; ; round++)
    {
        final = TRUE;
        if (Usable(sf, &final))
            break;
        if (final || round >= AA_WAIT_ROUNDS || !WaitHelper())
            return font;
    }
    *rest = algostyle & ~provided;
    return sf;
}

void aa_RetryMissingFonts(void)
{
    LONG i;

    ObtainSemaphore(&aa_GlyphSem);
    for (i = 0; i < aa_NumNames; i++)
        if (NAME(i)->state == NAME_NONE)
            NAME(i)->state = NAME_PENDING;
    /* a bold or italic file may have been installed too */
    for (i = 0; i < aa_NumFaces; i++)
        if (FACE(i)->stylestate == STYLE_DONE)
            FACE(i)->stylestate = STYLE_UNKNOWN;
    aa_FontGen++;
    ReleaseSemaphore(&aa_GlyphSem);
}

LONG aa_ResolvePending(BOOL report)
{
    LONG i, done = 0;

    for (i = 0; i < aa_NumNames; i++)
    {
        struct AAName *n = NAME(i);

        if (n->state != NAME_PENDING)
            continue;
        n->face = ResolveName(n, report);
        n->state = n->face ? NAME_READY : NAME_NONE;
        aa_FontGen++;
        done++;
    }
    /* families of fonts drawn bold or italic (aa_StyledFont()) */
    for (i = 0; i < aa_NumFaces; i++)
    {
        if (FACE(i)->stylestate == STYLE_QUEUED)
        {
            ResolveStyles(FACE(i), report);
            done++;
        }
    }
    /* files freed over the budget that Text() wants again */
    for (i = 0; i < aa_NumFaces; i++)
    {
        struct AAFace *f = FACE(i);

        if (f->reload && f->state == FACE_UNLOADED)
        {
            LoadFace(f, report);
            done++;
        }
        f->reload = FALSE;
    }
    return done;
}

/* ------------------------------------------------------------------ */
/* Text() path                                                         */
/* ------------------------------------------------------------------ */

static LONG LookupSlot(const struct TextFont *tf)
{
    return ((ULONG)tf >> 4) & (AA_LOOKUP_SLOTS - 1);
}

/* TRUE with *font set if the cache knows the answer for tf. */
static BOOL LookupCached(struct TextFont *tf, const char *fontname,
                         struct AAFont **font)
{
    LONG s = LookupSlot(tf), i;
    BOOL hit = FALSE;

    Forbid();
    if (aa_Lookup[s].tf == tf && aa_Lookup[s].gen == aa_FontGen &&
        aa_Lookup[s].ysize == tf->tf_YSize)
    {
        const char *a = aa_Lookup[s].name;

        for (i = 0; a[i] && a[i] == fontname[i]; i++)
            ;
        if (!a[i] && !fontname[i])
        {
            *font = aa_Lookup[s].font;
            hit = TRUE;
        }
    }
    Permit();
    if (hit && *font)
    {
        if ((*font)->failed || (*font)->retired)
            *font = NULL;
        else    /* unloading a file changes aa_FontGen: it is loaded */
            (*font)->face->lastuse = ++aa_UseTick;
    }
    return hit;
}

static void LookupStore(struct TextFont *tf, const char *fontname, ULONG gen,
                        struct AAFont *font)
{
    LONG s = LookupSlot(tf), i;

    for (i = 0; fontname[i]; i++)
        if (i == AA_LOOKUP_NAME - 1)
            return;                 /* too long to remember */
    Forbid();
    aa_Lookup[s].tf = tf;
    aa_Lookup[s].gen = gen;
    aa_Lookup[s].ysize = tf->tf_YSize;
    aa_Lookup[s].font = font;
    for (i = 0; (aa_Lookup[s].name[i] = fontname[i]); i++)
        ;
    Permit();
}

static struct AAFont *FindFontUncached(struct TextFont *tf,
                                       const char *fontname, BOOL *final);

struct AAFont *aa_FindFont(struct TextFont *tf)
{
    const char *fontname = tf->tf_Message.mn_Node.ln_Name;
    struct AAFont *font;
    ULONG gen;
    BOOL final;
    LONG round;

    if (!fontname)
        return NULL;
    /*
     * A font seen for the first time (or unloaded since): wait for the
     * helper to load it, else this text would stay in the bitmap font
     * until something redraws it (Font prefs preview, new screen
     * titles). A few rounds: a wait may end just before our request.
     */
    for (round = 0; ; round++)
    {
        if (LookupCached(tf, fontname, &font))
            return font;
        gen = aa_FontGen;           /* before looking: a change voids it */
        font = FindFontUncached(tf, fontname, &final);
        if (final)
        {
            LookupStore(tf, fontname, gen, font);
            return font;
        }
        if (round >= AA_WAIT_ROUNDS || !WaitHelper())
            return font;
    }
}

/*
 * The real lookup. *final is FALSE while the answer may still change
 * without aa_FontGen changing, i.e. while the name is being detected.
 */
static struct AAFont *FindFontUncached(struct TextFont *tf,
                                       const char *fontname, BOOL *final)
{
    char base[AA_NAME_LEN];
    struct AAFont *font = NULL;
    LONG i, n;

    *final = TRUE;
    BaseName(fontname, base);

    n = aa_NumFonts;
    for (i = 0; i < n; i++)
    {
        struct AAFont *f = FONT(i);

        if (!f->retired && !f->base && f->ysize == tf->tf_YSize &&
            StrIEq(f->name, base))
            return Usable(f, final);
    }

    if (!aa_AutoDetect)
        return NULL;

    i = FindFontName(base);
    if (i < 0)
    {
        aa_RequestFont(fontname);
        *final = FALSE;
        return NULL;
    }
    if (NAME(i)->state != NAME_READY)
    {
        *final = NAME(i)->state == NAME_NONE;
        return NULL;
    }

    /* detected face, first time in this size: add an entry */
    ObtainSemaphore(&aa_GlyphSem);
    for (n = 0; n < aa_NumFonts; n++)
    {
        if (!FONT(n)->retired && !FONT(n)->base &&
            FONT(n)->ysize == tf->tf_YSize && StrIEq(FONT(n)->name, base))
        {
            font = FONT(n);
            break;
        }
    }
    if (!font)
        font = AddFont(base, tf->tf_YSize, 0, aa_AutoReal, NAME(i)->face,
                       FALSE);
    ReleaseSemaphore(&aa_GlyphSem);

    return Usable(font, final);
}

static BOOL SameMapping(const struct AAMapping *a, const struct AAMapping *b)
{
    return a->ysize == b->ysize && a->pixelsize == b->pixelsize &&
           a->real == b->real && StrIEq(a->fontname, b->fontname) &&
           StrEq(a->ttfpath, b->ttfpath);
}

static BOOL HasMapping(const struct AAPrefs *p, const struct AAMapping *m)
{
    LONG i;

    for (i = 0; i < p->nummaps; i++)
        if (SameMapping(&p->map[i], m))
            return TRUE;
    return FALSE;
}

static LONG DoneSizeOnStack(APTR arg)
{
    FT_Done_Size((FT_Size)arg);
    return 0;
}

/*
 * Retire the live entries for name/ysize: only mapped ones, or all.
 * Their FreeType size goes (set up again if the entry comes back); their
 * real metrics tables stay, the measuring hooks read them unlocked.
 * Glyph lock held.
 */
static void RetireFonts(const char *name, UWORD ysize, BOOL mappedonly)
{
    LONG i;

    for (i = 0; i < aa_NumFonts; i++)
    {
        struct AAFont *f = FONT(i);

        if (!f->retired && f->ysize == ysize && StrIEq(f->name, name) &&
            (f->mapped || !mappedonly))
        {
            f->retired = TRUE;
            f->prepared = FALSE;
            if (f->ftsize && f->face->face)
                RunOnRenderStack(DoneSizeOnStack, f->ftsize);
            f->ftsize = NULL;
            if (f->fbsize && aa_Fallback && aa_Fallback->face)
                RunOnRenderStack(DoneSizeOnStack, f->fbsize);
            f->fbsize = NULL;
        }
    }
}

/* A retired mapped entry exactly like this one, to use again (a mapping
   switched back), so changing back and forth does not grow the table */
static struct AAFont *RetiredLike(const struct AAMapping *m,
                                  const struct AAFace *face, BOOL real)
{
    LONG i;

    for (i = 0; i < aa_NumFonts; i++)
    {
        struct AAFont *f = FONT(i);

        if (f->retired && f->mapped && !f->base && f->face == face &&
            f->ysize == m->ysize && f->pixelsize == m->pixelsize &&
            f->real == real && !f->failed && StrIEq(f->name, m->fontname))
            return f;
    }
    return NULL;
}

BOOL aa_GlyphsSetMappings(const struct AAPrefs *old,
                          const struct AAPrefs *new, BOOL realok)
{
    BOOL restart = FALSE;
    LONG i;

    /* gone or changed: back to the bitmap font (or detection) */
    ObtainSemaphore(&aa_GlyphSem);
    for (i = 0; i < old->nummaps; i++)
        if (!HasMapping(new, &old->map[i]))
            RetireFonts(old->map[i].fontname, old->map[i].ysize, TRUE);
    aa_FontGen++;
    ReleaseSemaphore(&aa_GlyphSem);

    /* new: their files loaded here, then the entries */
    for (i = 0; i < new->nummaps; i++)
    {
        const struct AAMapping *mp = &new->map[i];
        struct AAFace *face;
        BOOL real = mp->real;

        if (HasMapping(old, mp))
            continue;
        if (real && !realok)
        {
            real = FALSE;       /* safe metrics until AAText restarts */
            restart = TRUE;
        }
        face = GetFace(mp->ttfpath, 0, NULL, FALSE);
        ObtainSemaphore(&aa_GlyphSem);
        RetireFonts(mp->fontname, mp->ysize, FALSE);    /* detected too */
        if (face)
        {
            struct AAFont *again = RetiredLike(mp, face, real);

            if (again)
                again->retired = FALSE;
            else
                AddFont(mp->fontname, mp->ysize, mp->pixelsize, real, face,
                        TRUE);
        }
        aa_FontGen++;
        ReleaseSemaphore(&aa_GlyphSem);
        D(("AAText: mapping %s %ld -> %s %s\n", (ULONG)mp->fontname,
           (LONG)mp->ysize, (ULONG)mp->ttfpath,
           (ULONG)(face ? "added" : "not loadable")));
    }
    return restart;
}

const char *aa_FontFile(const struct AAFont *font)
{
    return font && font->face ? font->face->path : "";
}

LONG aa_FontCount(void)
{
    return aa_NumFonts;
}

struct AAFont *aa_FontAt(LONG i)
{
    return (i >= 0 && i < aa_NumFonts) ? FONT(i) : NULL;
}

void aa_LockGlyphs(void)
{
    ObtainSemaphore(&aa_GlyphSem);
}

void aa_UnlockGlyphs(void)
{
    ReleaseSemaphore(&aa_GlyphSem);
}

struct PrepareReq
{
    struct AAFont   *font;
    struct TextFont *tf;
};

/* Height of character ch above the baseline in 1/4096 em, 0 if missing. */
static LONG EmHeight(FT_Face f, ULONG ch)
{
    FT_UInt gi = FT_Get_Char_Index(f, ch);

    if (!gi || !f->units_per_EM ||
        FT_Load_Glyph(f, gi, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING))
        return 0;
    return f->glyph->metrics.horiBearingY * 4096 / f->units_per_EM;
}

/*
 * Pixel size for the fallback face so its letters match the font's at
 * px: the same x-height and capital height (on average), within half to
 * twice px. A script font's small x-height would otherwise make the
 * fallback letters stand out.
 */
static LONG FallbackPx(FT_Face face, FT_Face fb, LONG px)
{
    LONG sum = 0, n = 0, i, fbpx;
    static const UBYTE probe[2] = { 'x', 'H' };

    for (i = 0; i < 2; i++)
    {
        LONG hf = EmHeight(face, probe[i]), hb = EmHeight(fb, probe[i]);

        if (hf > 0 && hb > 0)
        {
            sum += px * hf * 16 / hb;       /* px in 1/16 */
            n++;
        }
    }
    if (!n)
        return px;
    fbpx = (sum / n + 8) / 16;
    if (fbpx < (px + 1) / 2)
        fbpx = (px + 1) / 2;
    if (fbpx > px * 2)
        fbpx = px * 2;
    return fbpx > 0 ? fbpx : px;
}

/*
 * Unicode character u is not in font's face: the fallback face with the
 * font's size active, and u's glyph index there (*gi). NULL when there
 * is no fallback, the font is the fallback itself or the fallback lacks
 * u too. Creates font->fbsize on first use, at FallbackPx(). On the render
 * stack, glyph lock held.
 */
static FT_Face FallbackFace(struct AAFont *font, ULONG u, FT_UInt *gi)
{
    FT_Face fb;

    if (!aa_Fallback || aa_Fallback == font->face || !aa_Fallback->face ||
        !font->pxused)
        return NULL;
    fb = aa_Fallback->face;
    *gi = FT_Get_Char_Index(fb, u);
    if (!*gi)
        return NULL;
    if (!font->fbsize)
    {
        FT_Size size;

        if (FT_New_Size(fb, &size))
            return NULL;
        FT_Activate_Size(size);
        if (FT_Set_Pixel_Sizes(fb, 0, FallbackPx(font->face->face, fb,
                                                 font->pxused)))
        {
            FT_Done_Size(size);
            return NULL;
        }
        font->fbsize = size;
    }
    else
        FT_Activate_Size((FT_Size)font->fbsize);
    return fb;
}

/* Width of a character cell in the bitmap font, as Text() advances. */
static LONG CellWidth(struct TextFont *tf, UBYTE c)
{
    LONG idx;

    if (c < tf->tf_LoChar || c > tf->tf_HiChar)
        return -1;
    idx = c - tf->tf_LoChar;
    if (tf->tf_CharSpace)
        return ((WORD *)tf->tf_CharSpace)[idx] +
               (tf->tf_CharKern ? ((WORD *)tf->tf_CharKern)[idx] : 0);
    return tf->tf_XSize;
}

/*
 * Pick the pixel size whose advance widths best match the bitmap font,
 * so glyphs fill the original cells. Measured on letters and digits.
 */
static LONG AutoPixelSize(FT_Face face, struct TextFont *tf)
{
    static const char sample[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    LONG sum_bm = 0, sum_ft = 0, px;
    const char *s;

    for (s = sample; *s; s++)
    {
        LONG w = CellWidth(tf, (UBYTE)*s);
        FT_UInt gi = FT_Get_Char_Index(face, (UBYTE)*s);
        FT_Fixed adv;

        if (w <= 0 || !gi)
            continue;
        if (FT_Get_Advance(face, gi, FT_LOAD_NO_SCALE, &adv))
            continue;
        sum_bm += w;
        sum_ft += adv;
    }
    if (sum_ft <= 0)
        return tf->tf_YSize;

    px = (sum_bm * face->units_per_EM + sum_ft / 2) / sum_ft;
    if (px < 4)
        px = 4;
    if (px > 255)
        px = 255;
    return px;
}

/*
 * Top and bottom ink rows of a character in the bitmap font's glyph
 * image (tf_CharData), or FALSE if it has none.
 */
static BOOL InkRows(struct TextFont *tf, UBYTE c, LONG *top, LONG *bottom)
{
    const UBYTE *data = tf->tf_CharData;
    ULONG loc;
    LONG idx, bit0, w, x, y;

    if (!data || !tf->tf_CharLoc || (tf->tf_Style & FSF_COLORFONT) ||
        c < tf->tf_LoChar || c > tf->tf_HiChar)
        return FALSE;
    idx = c - tf->tf_LoChar;
    loc = ((ULONG *)tf->tf_CharLoc)[idx];
    bit0 = loc >> 16;
    w = loc & 0xFFFF;

    *top = -1;
    for (y = 0; y < tf->tf_YSize; y++)
    {
        const UBYTE *row = data + y * tf->tf_Modulo;

        for (x = 0; x < w; x++)
        {
            LONG b = bit0 + x;

            if (row[b >> 3] & (0x80 >> (b & 7)))
            {
                if (*top < 0)
                    *top = y;
                *bottom = y;
                break;
            }
        }
    }
    return *top >= 0;
}

/*
 * The row the bitmap font's letters really sit on: the lowest ink row of
 * letters without descenders. Returns tf_Baseline if it cannot be
 * measured (e.g. colour fonts).
 */
static LONG MeasureBaseline(struct TextFont *tf, LONG *capheight)
{
    static const char flat[] = "HEIxzn0";
    const char *s;
    LONG base = -1, top, bottom;

    *capheight = 0;
    for (s = flat; *s; s++)
    {
        if (!InkRows(tf, (UBYTE)*s, &top, &bottom))
            continue;
        if (bottom > base)
            base = bottom;
        if (*s == 'H')
            *capheight = bottom - top + 1;
    }
    return base >= 0 ? base : tf->tf_Baseline;
}

/*
 * Rows of a rendered glyph that look solid (some pixel at least 50%
 * coverage): what the eye reads as the letter's height. Faint
 * antialiasing rows at the edges do not count.
 */
static LONG SolidRows(const FT_Bitmap *bm)
{
    LONG rows = 0, x, y;

    for (y = 0; y < (LONG)bm->rows; y++)
    {
        const UBYTE *row = bm->buffer + y * bm->pitch;

        for (x = 0; x < (LONG)bm->width; x++)
        {
            if (row[x] >= 128)
            {
                rows++;
                break;
            }
        }
    }
    return rows;
}

/*
 * Pixel size at which the TrueType 'H' is capheight pixels tall, or 0.
 * Hinting may round the result by a pixel; the neighbours are checked.
 */
static LONG CapPixelSize(FT_Face face, LONG capheight)
{
    FT_UInt gi = FT_Get_Char_Index(face, 'H');
    static const BYTE tries[3] = { 0, -1, 1 };  /* exact estimate first */
    LONG units, px, best = 0, besterr = 1000, i;

    if (!gi || FT_Load_Glyph(face, gi, FT_LOAD_NO_SCALE))
        return 0;
    units = face->glyph->metrics.height;
    if (units <= 0)
        return 0;
    px = (capheight * face->units_per_EM + units / 2) / units;

    for (i = 0; i < 3; i++)
    {
        LONG p = px + tries[i], h, err;

        if (p < 4 || FT_Set_Pixel_Sizes(face, 0, p) ||
            FT_Load_Glyph(face, gi, aa_LoadFlags) ||
            FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL))
            continue;
        h = SolidRows(&face->glyph->bitmap);
        err = h > capheight ? h - capheight : capheight - h;
        if (err < besterr)
        {
            besterr = err;
            best = p;
        }
    }
    return best;
}

#define KU16(p) ((UWORD)(((p)[0] << 8) | (p)[1]))

/* The codes whose glyph is gi: [*lo, *hi) in the (glyph, code) list. */
static void CodesOfGlyph(const ULONG *map, LONG n, UWORD gi,
                         LONG *lo, LONG *hi)
{
    LONG a = 0, b = n;

    while (a < b)               /* first entry with glyph >= gi */
    {
        LONG m = (a + b) >> 1;

        if ((map[m] >> 8) < gi)
            a = m + 1;
        else
            b = m;
    }
    *lo = a;
    while (a < n && (map[a] >> 8) == gi)
        a++;
    *hi = a;
}

/*
 * Kerning pairs being collected: rows of left codes in ascending order,
 * each row sorted by right code, as struct AAKern lays them out.
 * first[c] is 0xFFFF until row c (or a later one) starts.
 */
struct KernRows
{
    UWORD first[257];
    LONG  total, cap;
    UBYTE *pair;                /* right, px; grows by doubling */
};

static void RowsStart(struct KernRows *r, UBYTE code)
{
    LONG c;

    /* left codes without pairs up to this one start here too */
    for (c = 0; c <= code; c++)
        if (c == code || r->first[c] == 0xFFFF)
            r->first[c] = r->total;
}

static BOOL RowsAdd(struct KernRows *r, UBYTE right, LONG px)
{
    if (r->total >= AA_MAX_KERN)
        return FALSE;
    if (r->total == r->cap)
    {
        LONG cap = r->cap ? r->cap * 2 : 1024;
        UBYTE *p = AllocVec(cap * 2, MEMF_ANY);

        if (!p)
            return FALSE;
        if (r->pair)
        {
            CopyMem(r->pair, p, r->total * 2);
            FreeVec(r->pair);
        }
        r->pair = p;
        r->cap = cap;
    }
    r->pair[r->total * 2] = right;
    r->pair[r->total * 2 + 1] = (UBYTE)(BYTE)px;
    r->total++;
    return TRUE;
}

/*
 * Copy the collected rows into font->kern: a new block of exactly the
 * pairs found, or the existing block in place (measuring may read it
 * meanwhile), keeping at most its capacity.
 */
static void RowsInstall(struct AAFont *font, struct KernRows *r)
{
    struct AAKern *k = font->kern;
    LONG c, total = r->total;

    for (c = 0; c < 256; c++)           /* rows after the last one */
        if (r->first[c] == 0xFFFF)
            r->first[c] = total;
    r->first[256] = total;
    if (!k)
    {
        if (!total)
            return;
        k = AllocVec(sizeof(*k) + (total - 1) * sizeof(k->pair[0]),
                     MEMF_ANY);
        if (!k)
            return;
        k->cap = total;
    }
    else if (total > k->cap)
        total = k->cap;
    for (c = 0; c <= 256; c++)
        k->first[c] = r->first[c] < total ? r->first[c] : total;
    for (c = 0; c < total; c++)
    {
        k->pair[c].right = r->pair[c * 2];
        k->pair[c].px = (BYTE)r->pair[c * 2 + 1];
    }
    font->kern = k;
}

/* Units per pixel of the kerning being built (AAFont.sub). */
static LONG aa_KernSub = 1;

static LONG KernPx(LONG units, FT_Fixed scale)
{
    LONG px = (FT_MulFix(units, scale) * aa_KernSub + 32) >> 6;

    return px < -128 ? -128 : px > 127 ? 127 : px;
}

/*
 * One pass over the format 0 subtables of the 'kern' table: count
 * (pairs == NULL) or store every pair between our character codes whose
 * kerning is not 0 pixels at this size; count[] holds the fill
 * positions, first[] the row ends.
 */
static void KernPass(const UWORD *first, UBYTE *pairs, const UBYTE *t,
                     ULONG len, const ULONG *map, LONG nmap, FT_Fixed scale,
                     UWORD *count)
{
    ULONG off = 4;
    LONG nt = len >= 4 ? KU16(t + 2) : 0;

    while (nt-- > 0 && off + 14 <= len)
    {
        const UBYTE *st = t + off;
        ULONG stlen = KU16(st + 2);
        UWORD cov = KU16(st + 4);
        LONG npairs, i;

        if (stlen < 14 || off + stlen > len)
            break;
        off += stlen;
        /* format 0, horizontal, no minimum or cross-stream values */
        if ((cov >> 8) != 0 || (cov & 7) != 1)
            continue;
        npairs = KU16(st + 6);
        if ((ULONG)(14 + npairs * 6) > stlen)
            npairs = (stlen - 14) / 6;

        for (i = 0; i < npairs; i++)
        {
            const UBYTE *p = st + 14 + i * 6;
            LONG px = KernPx((WORD)KU16(p + 4), scale);
            LONG l0, l1, r0, r1, l, r;

            if (px == 0)
                continue;
            CodesOfGlyph(map, nmap, KU16(p), &l0, &l1);
            if (l0 == l1)
                continue;
            CodesOfGlyph(map, nmap, KU16(p + 2), &r0, &r1);
            for (l = l0; l < l1; l++)
            {
                UBYTE lc = map[l] & 0xFF;

                for (r = r0; r < r1; r++)
                {
                    if (!pairs)
                        count[lc]++;
                    else if (count[lc] < first[lc + 1])
                    {
                        pairs[count[lc] * 2] = map[r] & 0xFF;
                        pairs[count[lc] * 2 + 1] = (UBYTE)(BYTE)px;
                        count[lc]++;
                    }
                }
            }
        }
    }
}

/* Pairs from the 'kern' table (version 0, format 0 subtables). */
static void KernTable(struct AAFont *font, FT_Face face, const ULONG *map,
                      LONG nmap)
{
    struct KernRows r;
    UWORD count[256];
    FT_ULong len = 0;
    UBYTE *t;
    LONG i, total;

    if (FT_Load_Sfnt_Table(face, TTAG_kern, 0, NULL, &len) || len < 4)
        return;
    t = AllocVec(len, MEMF_ANY);
    if (!t)
        return;
    if (FT_Load_Sfnt_Table(face, TTAG_kern, 0, t, &len) || KU16(t) != 0)
        goto out;               /* only the version 0 (Microsoft) table */

    /* count the pairs per left code, then lay out the rows */
    memset(&r, 0, sizeof(r));
    memset(count, 0, sizeof(count));
    KernPass(NULL, NULL, t, len, map, nmap, face->size->metrics.x_scale,
             count);
    for (i = 0, total = 0; i < 256; i++)
    {
        LONG c = count[i];

        if (total + c > AA_MAX_KERN)
            c = AA_MAX_KERN - total;        /* the rest is dropped */
        r.first[i] = total;
        count[i] = total;                   /* fill position */
        total += c;
    }
    r.first[256] = total;
    if (total && !(r.pair = AllocVec(total * 2, MEMF_ANY)))
        goto out;
    r.total = r.cap = total;
    KernPass(r.first, r.pair, t, len, map, nmap,
             face->size->metrics.x_scale, count);

    /* sort each left code's pairs by right code for aa_KernPair() */
    for (i = 0; i < 256; i++)
    {
        LONG a, b;

        for (a = r.first[i] + 1; a < r.first[i + 1]; a++)
        {
            UBYTE rc = r.pair[a * 2], px = r.pair[a * 2 + 1];

            for (b = a; b > r.first[i] && r.pair[(b - 1) * 2] > rc; b--)
            {
                r.pair[b * 2] = r.pair[(b - 1) * 2];
                r.pair[b * 2 + 1] = r.pair[(b - 1) * 2 + 1];
            }
            r.pair[b * 2] = rc;
            r.pair[b * 2 + 1] = px;
        }
    }
    RowsInstall(font, &r);
    if (r.pair)
        FreeVec(r.pair);
out:
    FreeVec(t);
}

/* ---- GPOS pair kerning ----------------------------------------------- */

/* The GPOS reader is shared with freetype2.library (gposkern.h). For a
   whole font, format 2 subtables get the class of every right code. */
struct GPSub
{
    ULONG  off;                 /* PairPos subtable in the GPOS table */
    UWORD  lookup;              /* position in the lookup order */
    UWORD *c2;                  /* format 2: class of each right code */
};

static LONG GPSubtables(const UBYTE *t, ULONG len, const UWORD *lk, LONG nl,
                        const UWORD *glyph, LONG n, struct GPSub *sub)
{
    struct GPSubtable *st = AllocVec(GP_MAX_SUBS * sizeof(*st), MEMF_ANY);
    LONG ns = 0, i, c, k;

    if (!st)
        return 0;
    k = gp_Subtables(t, len, lk, nl, st);
    for (i = 0; i < k; i++)
    {
        sub[ns].off = st[i].off;
        sub[ns].lookup = st[i].lookup;
        sub[ns].c2 = NULL;
        if (st[i].format == 2)
        {
            ULONG cd2 = st[i].off + KU16(t + st[i].off + 10);

            if (!(sub[ns].c2 = AllocVec(n * sizeof(UWORD), MEMF_ANY)))
                continue;
            for (c = 0; c < n; c++)
                sub[ns].c2[c] = gp_Class(t, len, cd2, glyph[c]);
        }
        ns++;
    }
    FreeVec(st);
    return ns;
}

/*
 * Kerning from GPOS into r; FALSE if the font has no GPOS 'kern'
 * feature (then the 'kern' table is used, as HarfBuzz does). code/glyph:
 * our n character codes with a glyph, ascending; map: (glyph << 8 | code)
 * sorted by glyph.
 */
static BOOL KernGPOS(FT_Face face, const UBYTE *code, const UWORD *glyph,
                     LONG n, const ULONG *map, struct KernRows *r)
{
    FT_ULong len = 0;
    UBYTE *t = NULL;
    UWORD lk[GP_MAX_LOOKUPS];
    struct GPSub *sub = NULL;
    LONG *acc = NULL;
    UBYTE *done = NULL;
    WORD index[256];            /* code -> position in code[], -1 */
    LONG nl, ns = 0, i, j, s;
    BOOL ok = FALSE;

    if (FT_Load_Sfnt_Table(face, TTAG_GPOS, 0, NULL, &len) || len < 10 ||
        !(t = AllocVec(len, MEMF_ANY)) ||
        FT_Load_Sfnt_Table(face, TTAG_GPOS, 0, t, &len) ||
        !(nl = gp_KernLookups(t, len, lk)))
        goto out;
    ok = TRUE;                  /* a GPOS 'kern' feature: no 'kern' table */
    sub = AllocVec(GP_MAX_SUBS * sizeof(*sub), MEMF_ANY);
    acc = AllocVec(n * sizeof(*acc), MEMF_ANY);
    done = AllocVec(n, MEMF_ANY);
    if (!sub || !acc || !done)
        goto out;
    ns = GPSubtables(t, len, lk, nl, glyph, n, sub);
    for (i = 0; i < 256; i++)
        index[i] = -1;
    for (i = 0; i < n; i++)
        index[code[i]] = i;

    for (i = 0; i < n; i++)
    {
        LONG lookup = -1;

        memset(acc, 0, n * sizeof(*acc));
        for (s = 0; s < ns; s++)
        {
            ULONG st = sub[s].off;
            UWORD vf1 = KU16(t + st + 4), vf2 = KU16(t + st + 6);
            LONG vsz = gp_ValueSize(vf1) + gp_ValueSize(vf2);
            LONG ci = gp_Coverage(t, len, st + KU16(t + st + 2), glyph[i]);

            if (sub[s].lookup != lookup)
            {
                lookup = sub[s].lookup;
                memset(done, 0, n);     /* each lookup applies anew */
            }
            if (ci < 0)
                continue;
            if (!sub[s].c2)             /* format 1: listed pairs */
            {
                ULONG ps;
                LONG np, rec = 2 + vsz, k;

                if (ci >= KU16(t + st + 8) ||
                    !gp_In(len, st + 10 + ci * 2, 2))
                    continue;
                ps = st + KU16(t + st + 10 + ci * 2);
                if (!gp_In(len, ps, 2))
                    continue;
                np = KU16(t + ps);
                if (!gp_In(len, ps + 2, np * rec))
                    continue;
                for (k = 0; k < np; k++)
                {
                    ULONG pr = ps + 2 + k * rec;
                    LONG a, b, m;

                    CodesOfGlyph(map, n, KU16(t + pr), &a, &b);
                    for (m = a; m < b; m++)
                    {
                        j = index[map[m] & 0xFF];
                        if (j < 0 || done[j])
                            continue;
                        done[j] = 1;
                        acc[j] += gp_XAdvance(t, len, pr + 2, vf1);
                    }
                }
            }
            else                        /* format 2: class pairs */
            {
                UWORD n1 = KU16(t + st + 12), n2 = KU16(t + st + 14);
                UWORD k1 = gp_Class(t, len, st + KU16(t + st + 8), glyph[i]);
                ULONG row = st + 16 + (ULONG)k1 * n2 * vsz;

                if (k1 >= n1)
                    continue;
                for (j = 0; j < n; j++)
                {
                    if (done[j] || sub[s].c2[j] >= n2)
                        continue;
                    done[j] = 1;
                    acc[j] += gp_XAdvance(t, len, row + sub[s].c2[j] * vsz,
                                         vf1);
                }
            }
        }

        RowsStart(r, code[i]);
        for (j = 0; j < n; j++)
        {
            LONG px = acc[j] ? KernPx(acc[j], face->size->metrics.x_scale)
                             : 0;

            if (px && !RowsAdd(r, code[j], px))
                break;
        }
    }

out:
    if (sub)
    {
        for (s = 0; s < ns; s++)
            if (sub[s].c2)
                FreeVec(sub[s].c2);
        FreeVec(sub);
    }
    if (acc)
        FreeVec(acc);
    if (done)
        FreeVec(done);
    if (t)
        FreeVec(t);
    return ok;
}

/*
 * Pair kerning for real metrics mode: the GPOS 'kern' feature, else the
 * 'kern' table. gidx: glyph of each code. Render stack.
 */
static void BuildKerning(struct AAFont *font, FT_Face face,
                         const UWORD *gidx)
{
    struct KernRows r;
    ULONG map[256];
    UBYTE code[256];
    UWORD glyph[256];
    LONG n = 0, i, j;

    /* (glyph << 8 | code), sorted by glyph, for the glyph -> codes lookup */
    for (i = 0; i < 256; i++)
    {
        ULONG e;

        if (!gidx[i])
            continue;
        code[n] = i;
        glyph[n] = gidx[i];
        e = ((ULONG)gidx[i] << 8) | i;
        for (j = n; j > 0 && map[j - 1] > e; j--)
            map[j] = map[j - 1];
        map[j] = e;
        n++;
    }

    memset(&r, 0, sizeof(r));
    memset(r.first, 0xFF, sizeof(r.first));     /* no row yet */
    if (KernGPOS(face, code, glyph, n, map, &r))
    {
        RowsInstall(font, &r);
        if (r.pair)
            FreeVec(r.pair);
    }
    else
        KernTable(font, face, map, n);

    D(("AAText: %s %ld: %ld kerning pairs\n", (ULONG)font->name,
       (LONG)font->ysize,
       font->kern ? (LONG)font->kern->first[256] : 0L));
}

/*
 * Highest ink row above the baseline (in pixels, at the face's current
 * size) of the capitals of the font's character set: A-Z and the codes
 * 0xC0-0xDE, where the accented capitals are in the Latin sets.
 */
static LONG CapitalsTop(struct AAFont *font, FT_Face face)
{
    LONG c, top = 0;

    for (c = 'A'; c <= 0xDE; c++)
    {
        FT_UInt gi;

        if (c > 'Z' && c < 0xC0)
            continue;
        gi = FT_Get_Char_Index(face, ToUnicode(font->face, c));
        if (gi && !FT_Load_Glyph(face, gi, aa_LoadFlags))
        {
            LONG t = (face->glyph->metrics.horiBearingY + 63) >> 6;

            if (t > top)
                top = t;
        }
    }
    return top;
}

/*
 * The largest size up to px at which the capitals' ink stays within
 * room rows above (and on) the baseline. The face is at size px.
 */
static LONG FitAccents(struct AAFont *font, FT_Face face, LONG room, LONG px)
{
    LONG top = CapitalsTop(font, face), fit;

    if (top <= room || room <= 0)
        return px;
    fit = px * room / top;      /* heights scale with the size */
    while (fit > 4)
    {
        if (FT_Set_Pixel_Sizes(face, 0, fit))
            break;
        if (CapitalsTop(font, face) <= room)
            break;
        fit--;
    }
    if (fit < 4)
        fit = 4;
    FT_Set_Pixel_Sizes(face, 0, px);    /* the caller sets the result */
    return fit;
}

/*
 * font->fbok: which of the characters the face lacks come from the
 * fallback. Safe metrics: only where the fallback glyph's advance fits
 * the bitmap font's cell (half as wide again, plus a pixel), else it
 * would overlap its neighbours. On the render stack, glyph lock held,
 * font's size set up.
 */
static void FallbackChars(struct AAFont *font, struct TextFont *tf)
{
    FT_Face face = font->face->face;
    BOOL real = aa_UseReal(font, tf);
    LONG c;

    memset(font->fbok, 0, sizeof(font->fbok));
    for (c = '!'; c < 256; c++)
    {
        ULONG u = ToUnicode(font->face, c);
        FT_UInt fgi;
        FT_Face fb;

        if (FT_Get_Char_Index(face, u) || !(fb = FallbackFace(font, u, &fgi)))
            continue;
        if (!real)
        {
            LONG idx = (c < tf->tf_LoChar || c > tf->tf_HiChar) ?
                       tf->tf_HiChar - tf->tf_LoChar + 1 : c - tf->tf_LoChar;
            LONG cell = tf->tf_CharSpace ?
                        ((WORD *)tf->tf_CharSpace)[idx] +
                        (tf->tf_CharKern ? ((WORD *)tf->tf_CharKern)[idx] : 0)
                        : tf->tf_XSize;
            LONG adv;

            if (FT_Load_Glyph(fb, fgi, aa_LoadFlags))
                continue;
            adv = (fb->glyph->advance.x + 32) >> 6;
            if (adv > cell + cell / 2 + 1)
                continue;
        }
        font->fbok[c >> 3] |= 1 << (c & 7);
    }
}

static LONG PrepareOnStack(APTR arg)
{
    struct PrepareReq *r = arg;
    struct AAFont *font = r->font;
    FT_Face face = font->face->face;
    FT_Size size;
    LONG px;

    LONG capheight, measured = MeasureBaseline(r->tf, &capheight);

    /* made again at the size chosen now (always the current fallback's:
       a new fallback resets every font first) */
    if (font->fbsize)
        FT_Done_Size((FT_Size)font->fbsize);
    font->fbsize = NULL;

    if (FT_New_Size(face, &size))
        return FALSE;
    FT_Activate_Size(size);

    /*
     * Safe metrics: match the bitmap font's widths, letters must fit its
     * cells. Real metrics: widths come from the TrueType font anyway, so
     * match the capital height and the text keeps the size of the
     * original font.
     */
    if (font->base)                 /* bold/italic file: the plain size */
        px = font->base->pxused;
    else if (font->pixelsize)
        px = font->pixelsize;
    else if (aa_UseReal(font, r->tf) && capheight > 0)
        px = CapPixelSize(face, capheight);
    else
        px = 0;
    if (px <= 0)
        px = AutoPixelSize(face, r->tf);
    if (FT_Set_Pixel_Sizes(face, 0, px))
    {
        FT_Done_Size(size);
        return FALSE;
    }
    font->ftsize = size;
    font->pxused = px;

    /*
     * Real metrics: advance and ink extent of every character code, with
     * the same load flags as RenderOnStack() so widths and drawing agree.
     */
    if (aa_UseReal(font, r->tf))
    {
        LONG c;

        if (!font->adv)
        {
            font->adv = AllocVec(3 * 256 * sizeof(WORD), MEMF_ANY);
            if (!font->adv)
            {
                font->ftsize = NULL;
                FT_Done_Size(size);
                return FALSE;
            }
            font->inkl = font->adv + 256;
            font->inkr = font->adv + 512;
        }
        UWORD gidx[256];
        /*
         * Subpixel glyphs: tables in thirds of a pixel, from the
         * unrounded (linear) advances, so letters keep the spacing of
         * the design and are placed at thirds of a pixel. Otherwise
         * whole pixels, from the hinted advances.
         */
        LONG s = aa_AntiAlias && aa_Subpixel != AA_SUBPIXEL_OFF ? 3 : 1;

        font->sub = s;
        for (c = 0; c < 256; c++)
        {
            ULONG u = ToUnicode(font->face, c);
            FT_UInt gi = FT_Get_Char_Index(face, u);
            FT_Face lf = face;      /* the face the character comes from */
            FT_Glyph_Metrics *gm;

            gidx[c] = gi;           /* kerning: never with fallback ones */
            if (!gi && c > ' ')
            {
                FT_UInt fgi;
                FT_Face fb = FallbackFace(font, u, &fgi);

                if (fb)
                {
                    lf = fb;
                    gi = fgi;
                }
            }
            gm = &lf->glyph->metrics;
            if (FT_Load_Glyph(lf, gi, aa_LoadFlags))
            {
                font->adv[c] = font->inkl[c] = font->inkr[c] = 0;
                continue;
            }
            if (s == 1)
            {
                font->adv[c] = (lf->glyph->advance.x + 32) >> 6;
                font->inkl[c] = gm->horiBearingX >> 6;
                font->inkr[c] = (gm->horiBearingX + gm->width + 63) >> 6;
            }
            else
            {
                /* linearHoriAdvance: 16.16 pixels */
                font->adv[c] = (lf->glyph->linearHoriAdvance * s +
                                0x8000) >> 16;
                font->inkl[c] = (gm->horiBearingX * s) >> 6;
                font->inkr[c] = ((gm->horiBearingX + gm->width) * s + 63)
                                >> 6;
            }
        }
        /* not FT_HAS_KERNING(): that only means a 'kern' table */
        aa_KernSub = s;
        if (aa_Kerning && FT_IS_SFNT(face))
            BuildKerning(font, face, gidx);
        aa_KernSub = 1;
    }

    /*
     * Vertical position: put our baseline where the bitmap font's
     * letters actually stand, so text stays centred in title bars etc.
     */
    {
        struct TextFont *tf = r->tf;
        LONG off = measured - tf->tf_Baseline;
        LONG limit = tf->tf_YSize / 2;

        if (off > limit)
            off = limit;
        if (off < -limit)
            off = -limit;
        font->yoffset = off;

        /* an automatic size must leave the accents of capitals in the
           cell, or they are cut off (Č, Ě, İ, Å). Not with real metrics:
           the widths above were measured at px (and the size matches
           the capital height there already). */
        if (!font->pixelsize && !font->base && !aa_UseReal(font, r->tf))
        {
            LONG fit = FitAccents(font, face, tf->tf_Baseline + off + 1, px);

            if (fit < px && !FT_Set_Pixel_Sizes(face, 0, fit))
            {
                D(("AAText: font %s/%ld: %ldpx -> %ldpx, accents fit\n",
                   (ULONG)font->name, (LONG)font->ysize, px, fit));
                px = fit;
                font->pxused = px;
            }
        }

#ifdef DEBUG
        {
            FT_UInt gi = FT_Get_Char_Index(face, 'H');
            LONG ftcap = 0;

            if (gi && !FT_Load_Glyph(face, gi, aa_LoadFlags))
                ftcap = (face->glyph->metrics.horiBearingY + 32) >> 6;
            kprintf("AAText: font %s/%ld: baseline=%ld measured=%ld "
                    "(offset %ld), cap height bitmap=%ld TrueType=%ld\n",
                    (ULONG)font->name, (LONG)font->ysize,
                    (LONG)tf->tf_Baseline, measured, off, capheight, ftcap);
        }
#endif
    }

    D(("AAText: font %s/%ld: baseline=%ld xsize=%ld -> %s %ldpx "
       "(asc=%ld desc=%ld)%s\n",
       (ULONG)font->name, (LONG)font->ysize, (LONG)r->tf->tf_Baseline,
       (LONG)r->tf->tf_XSize, (ULONG)face->family_name, px,
       (LONG)(size->metrics.ascender >> 6),
       (LONG)(size->metrics.descender >> 6),
       (ULONG)(aa_UseReal(font, r->tf) ? " real metrics" : "")));

    FallbackChars(font, r->tf);
    return TRUE;
}

BOOL aa_PrepareFont(struct AAFont *font, struct TextFont *tf)
{
    struct PrepareReq r;

    if (font->prepared)
        return TRUE;
    if (font->failed)
        return FALSE;
    if (!font->face->face)      /* file freed: loaded again on request */
        return FALSE;
    /* a bold/italic file is set up at its plain font's size */
    if (font->base && !aa_PrepareFont(font->base, tf))
        return FALSE;

    r.font = font;
    r.tf = tf;
    if (RunOnRenderStack(PrepareOnStack, &r))
        font->prepared = TRUE;
    else
    {
        font->failed = TRUE;
        aa_FontGen++;           /* aa_FindFont() answers change */
    }
    return font->prepared;
}

struct GlyphReq
{
    struct AAFont  *font;
    UBYTE           code;
    struct AAGlyph *glyph;
};

static LONG RenderOnStack(APTR arg)
{
    struct GlyphReq *r = arg;
    FT_Face face = r->font->face->face;
    FT_GlyphSlot slot;
    FT_Bitmap *bm;
    struct AAGlyph *g;
    FT_UInt gi;
    ULONG allocsize, u;
    LONG x, y, w, rows;
    BOOL lcd;

    FT_Activate_Size((FT_Size)r->font->ftsize);

    u = ToUnicode(r->font->face, r->code);
    gi = FT_Get_Char_Index(face, u);
    if (!gi && (r->font->fbok[r->code >> 3] & (1 << (r->code & 7))))
    {
        /* not in the font: from the fallback font, else the box */
        FT_UInt fgi;
        FT_Face fb = FallbackFace(r->font, u, &fgi);

        if (fb)
        {
            face = fb;
            gi = fgi;
        }
#ifdef DEBUG
        else
            stat_missing++;
#endif
    }
    slot = face->glyph;
    /* one colour: the autohinter's strong hinting (no font bytecode, which
       may fail on the render stack); if that fails, the normal load */
    if ((aa_AntiAlias || FT_Load_Glyph(face, gi, aa_MonoFlags)) &&
        FT_Load_Glyph(face, gi, aa_LoadFlags))
        return FALSE;
    lcd = aa_AntiAlias && aa_Subpixel != AA_SUBPIXEL_OFF;
    if (FT_Render_Glyph(slot, lcd ? FT_RENDER_MODE_LCD : FT_RENDER_MODE_NORMAL))
        return FALSE;

    bm = &slot->bitmap;
    w = lcd ? bm->width / 3 : bm->width;
    rows = bm->rows;
    if (bm->pixel_mode != (lcd ? FT_PIXEL_MODE_LCD : FT_PIXEL_MODE_GRAY))
        w = rows = 0;

    allocsize = sizeof(struct AAGlyph) + w * rows * (lcd ? 3 : 1);
    g = AllocMem(allocsize, MEMF_ANY);
    if (!g)
        return FALSE;

    g->font = r->font;
    g->code = r->code;
    g->left = slot->bitmap_left;
    g->top = slot->bitmap_top;
    g->width = w;
    g->rows = rows;
    g->advance = (slot->advance.x + 32) >> 6;
    g->allocsize = allocsize;
    g->lcd = lcd;

    for (y = 0; lcd && y < rows; y++)
    {
        const UBYTE *src = bm->buffer + y * bm->pitch;
        UBYTE *dst = g->data + y * w * 3;

        if (aa_Subpixel == AA_SUBPIXEL_BGR)     /* store R, G, B always */
            for (x = 0; x < w; x++, src += 3, dst += 3)
            {
                dst[0] = aa_GammaLUT[src[2]];
                dst[1] = aa_GammaLUT[src[1]];
                dst[2] = aa_GammaLUT[src[0]];
            }
        else
            for (x = 0; x < w * 3; x++)
                dst[x] = aa_GammaLUT[src[x]];
    }
    for (y = 0; !lcd && y < rows; y++)
    {
        const UBYTE *src = bm->buffer + y * bm->pitch;
        UBYTE *dst = g->data + y * w;

        if (!aa_AntiAlias)      /* one colour: half covered or more */
            for (x = 0; x < w; x++)
                dst[x] = src[x] >= 128 ? 255 : 0;
        else
            for (x = 0; x < w; x++)
                dst[x] = aa_GammaLUT[src[x]];
    }

    r->glyph = g;
    return TRUE;
}

/* Hash bucket of a glyph. */
static inline ULONG HashOf(struct AAFont *font, UBYTE code)
{
    return (code ^ ((ULONG)font >> 4)) & (AA_HASH_SIZE - 1);
}

/* Remove the least recently used glyph from cache, hash and memory. */
static void EvictOldest(void)
{
    struct AAGlyph *g = (struct AAGlyph *)aa_LRU.mlh_TailPred;
    struct AAGlyph **pp;

    if (!g->lru.mln_Pred)       /* list empty */
        return;

    for (pp = &aa_Hash[HashOf(g->font, g->code)]; *pp; pp = &(*pp)->next)
    {
        if (*pp == g)
        {
            *pp = g->next;
            break;
        }
    }
    Remove((struct Node *)&g->lru);
    aa_CacheBytes -= g->allocsize;
    aa_CacheCount--;
    FreeMem(g, g->allocsize);
#ifdef DEBUG
    stat_evictions++;
#endif
}

struct AAGlyph *aa_GetGlyph(struct AAFont *font, UBYTE code)
{
    ULONG h = HashOf(font, code);
    struct AAGlyph *g;
    struct GlyphReq r;

    for (g = aa_Hash[h]; g; g = g->next)
    {
        if (g->font == font && g->code == code)
        {
#ifdef DEBUG
            stat_hits++;
#endif
            /* most recently used goes to the front (inline: this runs
               for every character drawn, library calls cost too much) */
            if ((struct MinNode *)g != aa_LRU.mlh_Head)
            {
                struct MinNode *n = &g->lru;

                n->mln_Pred->mln_Succ = n->mln_Succ;
                n->mln_Succ->mln_Pred = n->mln_Pred;
                n->mln_Succ = aa_LRU.mlh_Head;
                n->mln_Pred = (struct MinNode *)&aa_LRU.mlh_Head;
                aa_LRU.mlh_Head->mln_Pred = n;
                aa_LRU.mlh_Head = n;
            }
            return g;
        }
    }

#ifdef DEBUG
    stat_misses++;
#endif
    r.font = font;
    r.code = code;
    r.glyph = NULL;
    if (!font->face->face)
        return NULL;
    if (!RunOnRenderStack(RenderOnStack, &r))
    {
        if (r.glyph || !(g = AllocMem(sizeof(*g), MEMF_ANY | MEMF_CLEAR)))
            return NULL;
        g->font = font;
        g->code = code;
        g->allocsize = sizeof(*g);
        r.glyph = g;
    }

    g = r.glyph;
    g->next = aa_Hash[h];
    aa_Hash[h] = g;
    AddHead((struct List *)&aa_LRU, (struct Node *)&g->lru);
    aa_CacheBytes += g->allocsize;
    aa_CacheCount++;

    /*
     * Evict from the tail, never the glyph just added. Safe: every user
     * of glyph pointers holds aa_GlyphSem, and callers use each glyph
     * before asking for the next one.
     */
    while (aa_CacheBytes > aa_CacheLimit &&
           aa_LRU.mlh_TailPred != (struct MinNode *)g)
        EvictOldest();

    return g;
}

/*
 * The glyph of code made bold: the glyph and itself smear pixels to the
 * right in one, each value a + b - ab/255. That is what blending the
 * glyph twice gives (graphics.library draws bold that way), so bold
 * text looks the same but is blended once. Kept in the cache like any
 * glyph, under the code | smear << 8 (codes are 8 bits; same hash
 * bucket as the plain glyph, never found by aa_GetGlyph()). NULL: no
 * memory, or a smear this cache does not make; the caller then blends
 * the plain glyph twice. Glyph lock held.
 */
struct AAGlyph *aa_GetBoldGlyph(struct AAFont *font, UBYTE code, LONG smear)
{
    ULONG h = HashOf(font, code);
    UWORD key;
    struct AAGlyph *g, *b;
    LONG ch, w, x, y, c, gw;
    ULONG size;

    if (smear < 1 || smear > 16)
        return NULL;
    key = code | (smear << 8);
    for (b = aa_Hash[h]; b; b = b->next)
    {
        if (b->font == font && b->code == key)
        {
            if ((struct MinNode *)b != aa_LRU.mlh_Head)
            {
                Remove((struct Node *)&b->lru);
                AddHead((struct List *)&aa_LRU, (struct Node *)&b->lru);
            }
            return b;
        }
    }

    g = aa_GetGlyph(font, code);
    if (!g || !g->width || !g->rows)
        return g;                       /* nothing to smear */
    ch = g->lcd ? 3 : 1;
    gw = g->width;
    w = gw + smear;
    size = sizeof(*b) + w * g->rows * ch;
    if (!(b = AllocMem(size, MEMF_ANY)))
        return NULL;
    *b = *g;
    b->code = key;
    b->width = w;
    b->allocsize = size;
    for (y = 0; y < g->rows; y++)
    {
        const UBYTE *src = g->data + y * gw * ch;
        UBYTE *dst = b->data + y * w * ch;

        for (x = 0; x < w; x++)
            for (c = 0; c < ch; c++)
            {
                ULONG a = x < gw ? src[x * ch + c] : 0;
                ULONG s = x >= smear ? src[(x - smear) * ch + c] : 0;

                *dst++ = a + s - (a * s + 127) / 255;
            }
    }

    b->next = aa_Hash[h];
    aa_Hash[h] = b;
    AddHead((struct List *)&aa_LRU, (struct Node *)&b->lru);
    aa_CacheBytes += size;
    aa_CacheCount++;
    while (aa_CacheBytes > aa_CacheLimit &&
           aa_LRU.mlh_TailPred != (struct MinNode *)b)
        EvictOldest();
    return b;
}

/*
 * An LCD glyph (plain or bold) moved right by k subpixels, k 1 or 2,
 * one pixel wider. Since every subpixel is a value of its own, this is
 * the glyph rendered k thirds of a pixel further right (the LCD filter
 * does not depend on the position). Kept in the cache under
 * g->code | k << 13 (bold smear uses bits 8-12), so text drawn at
 * thirds of a pixel costs no more than text at whole pixels once the
 * three phases are cached. g itself if k is 0, g is no LCD glyph, or
 * there is no memory. Glyph lock held; g may be evicted by this call.
 */
struct AAGlyph *aa_GetShiftedGlyph(struct AAGlyph *g, LONG k)
{
    ULONG h, size;
    UWORD key;
    struct AAGlyph *d;
    LONG gw, nw, y;

    if (k <= 0 || k > 2 || !g->lcd || !g->width || !g->rows)
        return g;
    key = g->code | (k << 13);
    h = HashOf(g->font, (UBYTE)g->code);
    for (d = aa_Hash[h]; d; d = d->next)
    {
        if (d->font == g->font && d->code == key)
        {
            if ((struct MinNode *)d != aa_LRU.mlh_Head)
            {
                struct MinNode *n = &d->lru;

                n->mln_Pred->mln_Succ = n->mln_Succ;
                n->mln_Succ->mln_Pred = n->mln_Pred;
                n->mln_Succ = aa_LRU.mlh_Head;
                n->mln_Pred = (struct MinNode *)&aa_LRU.mlh_Head;
                aa_LRU.mlh_Head->mln_Pred = n;
                aa_LRU.mlh_Head = n;
            }
            return d;
        }
    }

    gw = g->width;
    nw = gw + 1;
    size = sizeof(*d) + nw * g->rows * 3;
    if (!(d = AllocMem(size, MEMF_ANY)))
        return g;
    *d = *g;
    d->code = key;
    d->width = nw;
    d->allocsize = size;
    for (y = 0; y < g->rows; y++)
    {
        const UBYTE *src = g->data + y * gw * 3;
        UBYTE *dst = d->data + y * nw * 3;
        LONG i;

        for (i = 0; i < k; i++)
            *dst++ = 0;
        for (i = 0; i < gw * 3; i++)
            *dst++ = *src++;
        for (i = k; i < 3; i++)
            *dst++ = 0;
    }

    d->next = aa_Hash[h];
    aa_Hash[h] = d;
    AddHead((struct List *)&aa_LRU, (struct Node *)&d->lru);
    aa_CacheBytes += size;
    aa_CacheCount++;
    while (aa_CacheBytes > aa_CacheLimit &&
           aa_LRU.mlh_TailPred != (struct MinNode *)d)
        EvictOldest();
    return d;
}

void aa_GetCacheStats(ULONG *bytes, ULONG *count)
{
    *bytes = aa_CacheBytes;
    *count = aa_CacheCount;
}

#ifdef DEBUG
void aa_PrintGlyphStats(void)
{
    kprintf("AAText: glyph cache: %ld hits, %ld misses, %ld evictions, "
            "%ld glyphs, %ld of %ld bytes, %ld chars without glyph\n",
            stat_hits, stat_misses, stat_evictions, aa_CacheCount,
            aa_CacheBytes, aa_CacheLimit, stat_missing);
}
#endif
