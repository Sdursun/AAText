/*
 * AAText - font diagnostics: check the .otag files in FONTS:.
 * See fontscan.h.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/utility.h>

#include <stdio.h>
#include <string.h>

#include "fontscan.h"
#include "otag.h"
#include "otagfile.h"
#include "charsets.h"
#include "fontinfo.h"

#define MAX_OTAG (64 * 1024)

static void Copy(char *dst, const char *src, LONG size)
{
    LONG i;

    for (i = 0; i < size - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

static BOOL EndsWith(const char *s, const char *suffix)
{
    LONG ls = strlen(s), lx = strlen(suffix);

    return ls > lx && !Stricmp((CONST_STRPTR)s + ls - lx,
                               (CONST_STRPTR)suffix);
}

/* TrueType, OpenType (CFF) or collection? Looks at the first 4 bytes. */
static BOOL IsFontFile(const char *path)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    UBYTE h[4];
    BOOL ok = FALSE;

    if (!fh)
        return FALSE;
    if (Read(fh, h, 4) == 4)
        ok = (h[0] == 0 && h[1] == 1 && h[2] == 0 && h[3] == 0) ||
             !memcmp(h, "true", 4) || !memcmp(h, "OTTO", 4) ||
             !memcmp(h, "ttcf", 4);
    Close(fh);
    return ok;
}

/* Engines AAText can use: TrueType/OpenType through FreeType (ttf.library,
   TTEngine, freetype2.library, and aatext.library, its name before 2.15). */
static BOOL KnownEngine(const char *engine)
{
    return !engine || !Stricmp((CONST_STRPTR)engine, (CONST_STRPTR)"ttf") ||
           !Stricmp((CONST_STRPTR)engine, (CONST_STRPTR)"aatext") ||
           !Stricmp((CONST_STRPTR)engine, (CONST_STRPTR)"ttengine") ||
           !Strnicmp((CONST_STRPTR)engine, (CONST_STRPTR)"freetype", 8);
}

/* Append " word" to e->display, unless the family has it already
   ("Abadi MT Condensed Light") or there is no room. */
static void AddWord(struct AADiagEntry *e, const char *word)
{
    LONG n = strlen(e->display), w = strlen(word), i;

    for (i = 0; i + w <= n; i++)
        if (!Strnicmp((CONST_STRPTR)(e->display + i), (CONST_STRPTR)word, w))
            return;

    if (n + 1 + (LONG)strlen(word) < (LONG)sizeof(e->display))
    {
        e->display[n] = ' ';
        strcpy(e->display + n + 1, word);
    }
}

/*
 * "Verdana Bold Italic": OT_Family with a style made from OT_StemWeight,
 * OT_SlantStyle and OT_HorizStyle (the diskfonttag.h OTS_/OTH_ values,
 * as AATextManager and FTManager write them). Left empty without
 * OT_Family.
 */
static void DisplayName(struct AADiagEntry *e, struct AAOTagFile *f)
{
    struct AAOTagItem *m = aa_OTagFind(f, OT_Family);
    ULONG w;
    LONG n;

    e->display[0] = 0;
    if (!m || !m->ind || !m->indlen || !m->ind[0])
        return;
    n = m->indlen < sizeof(e->display) ? m->indlen : sizeof(e->display) - 1;
    memcpy(e->display, m->ind, n);
    e->display[n] = 0;

    if ((m = aa_OTagFind(f, OT_StemWeight)))
    {
        w = m->data;
        if (w <= 40)       AddWord(e, "Thin");
        else if (w <= 56)  AddWord(e, "ExtraLight");
        else if (w <= 104) AddWord(e, "Light");
        /* OTS_Book (FTManager) or OTS_Medium (other installers) for
           regular weight */
        else if (w <= 136) ;
        else if (w <= 168) AddWord(e, "SemiBold");
        else if (w <= 184) AddWord(e, "Bold");
        else if (w <= 200) AddWord(e, "ExtraBold");
        else               AddWord(e, "Black");
    }
    if ((m = aa_OTagFind(f, OT_HorizStyle)))
    {
        if (m->data <= 112)
            AddWord(e, "Condensed");
        else if (m->data >= 176)
            AddWord(e, "Expanded");
    }
    if ((m = aa_OTagFind(f, OT_SlantStyle)) && m->data)
        AddWord(e, "Italic");
}

/* which known set the code page table is, or the closest one */
static void WhichCharset(struct AADiagEntry *e, const UWORD *page)
{
    LONG cs, c, best = 129;

    e->charset = AA_CS_OWN;
    for (cs = 0; cs < aa_NumCharsets; cs++)
    {
        LONG diff = 0;

        /* 0 in a table: undefined, as the set's own undefined codes */
        for (c = 0x80; c < 0x100; c++)
            if ((ULONG)(page[c] ? page[c] : c) != aa_CharsetToUnicode(cs, c))
                diff++;
        if (diff < best)
        {
            best = diff;
            e->nearcharset = cs;
        }
    }
    e->neardiff = best;
    if (!best)
        e->charset = e->nearcharset;
}

static void Check(struct AADiagEntry *e, UBYTE *buf)
{
    static struct AAOTagInfo ot;
    BPTR fh, lock;
    LONG len = 0;

    e->charset = AA_CS_UNKNOWN;

    fh = Open((CONST_STRPTR)e->otag, MODE_OLDFILE);
    if (fh)
    {
        len = Read(fh, buf, MAX_OTAG);
        Close(fh);
    }
    if (len <= 0 || !aa_ParseOTag(buf, len, &ot))
    {
        /* other engines (bullet) name their files differently */
        e->status = len > 0 && ot.engine && !KnownEngine(ot.engine)
                    ? AA_DIAG_OTHER : AA_DIAG_BADOTAG;
        if (len > 0 && ot.engine)
            Copy(e->engine, ot.engine, sizeof(e->engine));
        return;
    }
    if (ot.engine)
        Copy(e->engine, ot.engine, sizeof(e->engine));
    e->facenum = ot.facenum;
    e->codepage = ot.hascodepage;
    if (ot.hascodepage)
        WhichCharset(e, ot.codepage);
    else
        e->charset = AA_CS_NONE;
    {
        static struct AAOTagFile f;
        struct AAOTagItem *m;

        e->bboxheight = aa_OTagLoad(&f, buf, len) &&
                        (!(m = aa_OTagFind(&f, OT_Spec4_Metric)) ||
                         m->data == OT_METRIC_GLOBALBBOX);
        e->widecells = f.count && (m = aa_OTagFind(&f, OT_IsFixed)) &&
                       m->data && (m = aa_OTagFind(&f, OT_SpaceFactor)) &&
                       m->data == 0x10000;
        if (f.count)
            DisplayName(e, &f);
    }
    Copy(e->want, ot.fontfile, sizeof(e->want));

    lock = aa_LockFontFile(ot.fontfile, e->found);
    if (!lock)
    {
        e->found[0] = 0;
        e->status = KnownEngine(ot.engine) ? AA_DIAG_MISSING : AA_DIAG_OTHER;
        return;
    }
    UnLock(lock);
    if (!KnownEngine(ot.engine))
        e->status = AA_DIAG_OTHER;
    else if (!IsFontFile(e->found))
        e->status = AA_DIAG_BADFILE;
    else
        e->status = strcmp(e->found, e->want) ? AA_DIAG_MOVED : AA_DIAG_OK;
}

/* Add the .otag files of one directory; FALSE when out is full. */
static BOOL ScanDir(BPTR dir, struct AADiagEntry *out, LONG max, LONG *n,
                    struct FileInfoBlock *fib, UBYTE *buf)
{
    char dirname[AA_FONTFILE_LEN];

    if (!NameFromLock(dir, (STRPTR)dirname, sizeof(dirname)) ||
        !Examine(dir, fib))
        return TRUE;
    while (ExNext(dir, fib))
    {
        const char *fn = (const char *)fib->fib_FileName;
        struct AADiagEntry *e;
        LONG i, nl;

        if (fib->fib_DirEntryType > 0 || !EndsWith(fn, ".otag"))
            continue;
        nl = strlen(fn) - 5;
        if (nl >= AA_NAME_LEN)
            nl = AA_NAME_LEN - 1;

        /* the first directory of the assign wins, as in diskfont */
        for (i = 0; i < *n; i++)
            if (!Strnicmp((CONST_STRPTR)out[i].name, (CONST_STRPTR)fn, nl) &&
                !out[i].name[nl])
                break;
        if (i < *n)
            continue;
        if (*n == max)
            return FALSE;

        e = &out[(*n)++];
        memset(e, 0, sizeof(*e));
        Copy(e->name, fn, nl + 1);
        Copy(e->otag, dirname, sizeof(e->otag));
        AddPart((STRPTR)e->otag, (CONST_STRPTR)fn, sizeof(e->otag));
        Check(e, buf);
    }
    return TRUE;
}

static BOOL Problem(const struct AADiagEntry *e)
{
    return e->status != AA_DIAG_OK && e->status != AA_DIAG_OTHER;
}

/* Sort order: fonts with problems first, then by name. */
static BOOL Before(const struct AADiagEntry *a, const struct AADiagEntry *b)
{
    if (Problem(a) != Problem(b))
        return Problem(a);
    return Stricmp((CONST_STRPTR)a->name, (CONST_STRPTR)b->name) < 0;
}

/*
 * Version of the library diskfont opens for an engine ("ttf" ->
 * ttf.library), "" if it is not installed. Few engines, many fonts:
 * the answers are remembered for one scan.
 */
#define MAX_ENGINES 8

static struct { char name[16]; char ver[16]; } engines[MAX_ENGINES];
static LONG numengines;

static void EngineVersion(const char *engine, char *ver)
{
    char lib[32];
    LONG i;

    for (i = 0; i < numengines; i++)
        if (!Stricmp((CONST_STRPTR)engines[i].name, (CONST_STRPTR)engine))
        {
            strcpy(ver, engines[i].ver);
            return;
        }
    snprintf(lib, sizeof(lib), "%s.library", engine);
    if (!aa_LibVersion(lib, ver, 16))
        ver[0] = 0;
    if (numengines < MAX_ENGINES)
    {
        Copy(engines[numengines].name, engine, 16);
        strcpy(engines[numengines].ver, ver);
        numengines++;
    }
}

LONG aa_ScanFonts(struct AADiagEntry *out, LONG max)
{
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
    UBYTE *buf = AllocVec(MAX_OTAG, MEMF_ANY);
    struct DevProc *dp = NULL;
    LONG n = 0, dirs = 0, i, j;

    if (!fib || !buf)
    {
        if (fib)
            FreeDosObject(DOS_FIB, fib);
        FreeVec(buf);
        return -1;
    }
    aa_LoadCharsetFiles();          /* code pages of LIBS:Charsets too */

    /* every directory of a multi-directory assign */
    while ((dp = GetDeviceProc((CONST_STRPTR)"FONTS:", dp)))
    {
        if (dp->dvp_Lock)
        {
            dirs++;
            if (!ScanDir(dp->dvp_Lock, out, max, &n, fib, buf))
                break;
        }
        if (!(dp->dvp_Flags & DVPF_ASSIGN))
            break;
    }
    FreeDeviceProc(dp);

    /* not an assign (or a handler without a lock): the plain way */
    if (!dirs)
    {
        BPTR lock = Lock((CONST_STRPTR)"FONTS:", ACCESS_READ);

        if (lock)
        {
            dirs++;
            ScanDir(lock, out, max, &n, fib, buf);
            UnLock(lock);
        }
    }

    FreeVec(buf);
    FreeDosObject(DOS_FIB, fib);
    if (!dirs)
        return -1;

    numengines = 0;
    for (i = 0; i < n; i++)
        if (out[i].engine[0])
        {
            EngineVersion(out[i].engine, out[i].enginever);
            snprintf(out[i].enginelabel, sizeof(out[i].enginelabel), "%s %s",
                     out[i].engine,
                     out[i].enginever[0] ? out[i].enginever : "?");
        }

    /* problems first, then by name (a few hundred entries at most) */
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && Before(&out[j], &out[j - 1]); j--)
        {
            static struct AADiagEntry t;

            t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

static BOOL WriteAll(const char *path, const UBYTE *data, LONG len)
{
    BPTR fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    BOOL ok;

    if (!fh)
        return FALSE;
    ok = Write(fh, (APTR)data, len) == len;
    if (!Close(fh))
        ok = FALSE;
    return ok;
}

/* engines that read the FreeType .otag tags (FTManager's) */
static BOOL FreeTypeEngine(const char *engine)
{
    return !Stricmp((CONST_STRPTR)engine, (CONST_STRPTR)"freetype2") ||
           !Stricmp((CONST_STRPTR)engine, (CONST_STRPTR)"aatext");
}

static BOOL FontPath(char *buf, const char *dir, const char *name,
                     const char *ext);

/*
 * e->newname is not taken by another font in e's directory: no other
 * .otag or .font of that name ("Arial" may be a font of its own, of
 * another engine). The same file in other case does not count.
 */
static BOOL NameFree(const struct AADiagEntry *e)
{
    static const char *const ext[2] = { ".otag", ".font" };
    char dir[AA_FONTFILE_LEN], from[AA_FONTFILE_LEN], to[AA_FONTFILE_LEN];
    LONG i;

    Copy(dir, e->otag, sizeof(dir));
    *PathPart((CONST_STRPTR)dir) = 0;
    for (i = 0; i < 2; i++)
    {
        BPTR a, b;
        BOOL taken;

        if (!FontPath(from, dir, e->name, ext[i]) ||
            !FontPath(to, dir, e->newname, ext[i]))
            return FALSE;
        if (!(b = Lock((CONST_STRPTR)to, ACCESS_READ)))
            continue;
        a = Lock((CONST_STRPTR)from, ACCESS_READ);
        taken = !a || SameLock(a, b) != LOCK_SAME;
        if (a)
            UnLock(a);
        UnLock(b);
        if (taken)
            return FALSE;
    }
    return TRUE;
}

/*
 * What the font file itself says (once): the name aa_FontBaseName()
 * gives the face, colour emoji or not, fixed width and the space
 * factor it should have.
 */
static void NewName(struct AADiagEntry *e)
{
    static struct AAFontInfo fi;

    if (e->namedone)
        return;
    e->namedone = 1;
    e->newname[0] = 0;
    e->fontread = aa_GetFontInfo(e->found[0] ? e->found : e->want,
                                 e->facenum, &fi);
    if (!e->fontread)
        return;
    e->emoji = fi.emoji;
    e->fixed = fi.fixed != 0;
    e->spacefactor = fi.spacefactor;
    if (!fi.emoji)
        aa_FontBaseName(&fi, e->newname, 26);   /* 30 - ".otag" */
}

ULONG aa_RepairNeeded(struct AADiagEntry *e, const struct AARepair *r)
{
    ULONG what = 0;

    if (e->status != AA_DIAG_OK && e->status != AA_DIAG_MOVED)
        return 0;
    if ((r->what & AA_REPAIR_PATH) && e->status == AA_DIAG_MOVED)
        what |= AA_REPAIR_PATH;
    if ((r->what & AA_REPAIR_CODEPAGE) && !e->codepage &&
        r->charset >= 0 && r->charset < aa_NumCharsets &&
        FreeTypeEngine(e->engine))
        what |= AA_REPAIR_CODEPAGE;
    if ((r->what & AA_REPAIR_CHARSET) && e->codepage &&
        r->charset >= 0 && r->charset < aa_NumCharsets &&
        e->charset != r->charset && FreeTypeEngine(e->engine))
        what |= AA_REPAIR_CHARSET;
    /* fonts installed before the library was renamed freetype2.library */
    if ((r->what & AA_REPAIR_ENGINE) && r->engine &&
        !Stricmp((CONST_STRPTR)e->engine, (CONST_STRPTR)"aatext") &&
        Stricmp((CONST_STRPTR)r->engine, (CONST_STRPTR)e->engine))
        what |= AA_REPAIR_ENGINE;
    if ((r->what & AA_REPAIR_HEIGHT) && e->bboxheight &&
        FreeTypeEngine(e->engine))
        what |= AA_REPAIR_HEIGHT;
    /* only if the repair changes something: a proportional font the
       .otag calls fixed (Arial seen), or a fixed one with a narrower
       advance; not colour emoji fonts (no use as Amiga fonts) */
    if ((r->what & AA_REPAIR_WIDTH) && e->widecells &&
        FreeTypeEngine(e->engine))
    {
        NewName(e);
        if (e->fontread && !e->emoji &&
            (!e->fixed || e->spacefactor != 0x10000))
            what |= AA_REPAIR_WIDTH;
    }
    if ((r->what & AA_REPAIR_NAME) && FreeTypeEngine(e->engine))
    {
        NewName(e);
        if (e->newname[0] && strcmp(e->newname, e->name) && NameFree(e))
            what |= AA_REPAIR_NAME;
    }
    return what;
}

/* dir/name+ext into buf (AA_FONTFILE_LEN); FALSE if too long */
static BOOL FontPath(char *buf, const char *dir, const char *name,
                     const char *ext)
{
    char leaf[64];

    if (strlen(name) + strlen(ext) >= sizeof(leaf))
        return FALSE;
    strcpy(leaf, name);
    strcat(leaf, ext);
    Copy(buf, dir, AA_FONTFILE_LEN);
    return AddPart((STRPTR)buf, (CONST_STRPTR)leaf, AA_FONTFILE_LEN);
}

/*
 * Rename the font e from e->name to e->newname in the directory of its
 * .otag: .otag, .font, .otag.bak and a directory of bitmap sizes, those
 * that exist. Nothing is renamed if a new name is taken by another file
 * (the same file in other case is fine: FFS renames "ubuntu" to
 * "Ubuntu"); a failed rename undoes the ones before.
 */
#define NUM_EXT 4

static LONG RenameFont(struct AADiagEntry *e)
{
    static const char *const ext[NUM_EXT] =
        { ".otag", ".font", ".otag.bak", "" };
    static char dir[AA_FONTFILE_LEN], from[NUM_EXT][AA_FONTFILE_LEN],
                to[NUM_EXT][AA_FONTFILE_LEN];
    UBYTE there[NUM_EXT];
    LONG i;

    Copy(dir, e->otag, sizeof(dir));
    *PathPart((CONST_STRPTR)dir) = 0;
    for (i = 0; i < NUM_EXT; i++)
    {
        BPTR a, b;
        BOOL taken;

        if (!FontPath(from[i], dir, e->name, ext[i]) ||
            !FontPath(to[i], dir, e->newname, ext[i]))
            return AA_FIX_NAME;
        a = Lock((CONST_STRPTR)from[i], ACCESS_READ);
        b = Lock((CONST_STRPTR)to[i], ACCESS_READ);
        there[i] = a != 0;
        taken = b && (!a || SameLock(a, b) != LOCK_SAME);
        if (a)
            UnLock(a);
        if (b)
            UnLock(b);
        if (taken)
            return AA_FIX_NAME;
    }
    if (!there[0])
        return AA_FIX_NAME;
    for (i = 0; i < NUM_EXT; i++)
        if (there[i] && !Rename((CONST_STRPTR)from[i], (CONST_STRPTR)to[i]))
        {
            while (--i >= 0)
                if (there[i])
                    Rename((CONST_STRPTR)to[i], (CONST_STRPTR)from[i]);
            return AA_FIX_NAME;
        }
    Copy(e->name, e->newname, sizeof(e->name));
    Copy(e->otag, to[0], sizeof(e->otag));
    return AA_FIX_OK;
}

/*
 * A copy of the .otag in buf with the repairs in what, into out. The
 * font file goes into the tag that held the old path (OT_Spec1_FontFile,
 * or for other engines the string aa_ParseOTag() found); nothing else
 * changes. Returns the new size, 0 on error.
 */
static ULONG Apply(const UBYTE *buf, ULONG len, const struct AADiagEntry *e,
                   const struct AARepair *r, ULONG what, UBYTE *out, ULONG max)
{
    static struct AAOTagFile f;
    static struct AAOTagInfo ot;
    static UWORD page[256];
    struct AAOTagItem *spec;
    LONG i;

    if (!aa_ParseOTag(buf, len, &ot) || !aa_OTagLoad(&f, buf, len))
        return 0;
    if (what & AA_REPAIR_PATH)
    {
        for (i = 0; i < f.count; i++)
            if (f.items[i].ind && f.items[i].indlen &&
                !strcmp((const char *)f.items[i].ind, ot.fontfile))
                break;
        if (i == f.count ||
            !aa_OTagSetString(&f, f.items[i].tag, e->found))
            return 0;
    }
    if (what & (AA_REPAIR_CODEPAGE | AA_REPAIR_CHARSET))
    {
        aa_CharsetPage(r->charset, page);
        if (!aa_OTagFind(&f, OT_Spec2_CodePage) &&
            (spec = aa_OTagFind(&f, OT_SpecCount)))
            spec->data++;
        if (!aa_OTagSetData(&f, OT_Spec2_CodePage, page, sizeof(page)))
            return 0;
    }
    if ((what & AA_REPAIR_HEIGHT) &&
        !aa_OTagSet(&f, OT_Spec4_Metric, OT_METRIC_ASCEND))
        return 0;
    if ((what & AA_REPAIR_ENGINE) &&
        !aa_OTagSetString(&f, OT_Engine, r->engine))
        return 0;
    if (what & AA_REPAIR_WIDTH)
    {
        static struct AAFontInfo fi;

        /* the advance from the font itself, and whether it is fixed
           width at all: an .otag that called a proportional font fixed
           (seen: Arial) kept OT_SpaceFactor 1.0 and stayed listed */
        if (!aa_GetFontInfo(e->found[0] ? e->found : e->want, e->facenum,
                            &fi) ||
            !aa_OTagSet(&f, OT_IsFixed, fi.fixed ? 1 : 0) ||
            !aa_OTagSet(&f, OT_SpaceFactor, fi.spacefactor))
            return 0;
    }
    return aa_OTagSave(&f, out, max);
}

LONG aa_RepairOTag(struct AADiagEntry *e, const struct AARepair *r,
                   char *backup)
{
    UBYTE *buf, *out;
    LONG len = 0, newlen, result = AA_FIX_OK;
    ULONG what = aa_RepairNeeded(e, r);
    BPTR fh, lock;

    backup[0] = 0;
    if (!what)
        return AA_FIX_NOTHING;
    if (what == AA_REPAIR_NAME)
    {
        /* only the name: the .otag stays as it is, no backup */
        result = RenameFont(e);
        if (result == AA_FIX_OK && (buf = AllocVec(MAX_OTAG, MEMF_ANY)))
        {
            e->want[0] = e->found[0] = e->engine[0] = 0;
            e->namedone = 0;
            Check(e, buf);
            FreeVec(buf);
        }
        return result;
    }
    buf = AllocVec(MAX_OTAG * 2, MEMF_ANY);
    if (!buf)
        return AA_FIX_READ;
    out = buf + MAX_OTAG;

    if ((fh = Open((CONST_STRPTR)e->otag, MODE_OLDFILE)))
    {
        len = Read(fh, buf, MAX_OTAG);
        Close(fh);
    }
    newlen = len > 0 && len < MAX_OTAG
             ? Apply(buf, len, e, r, what, out, MAX_OTAG) : 0;
    if (!newlen)
        result = AA_FIX_READ;
    else
    {
        Copy(backup, e->otag, AA_FONTFILE_LEN - 4);
        strcat(backup, ".bak");
        lock = Lock((CONST_STRPTR)backup, ACCESS_READ);
        if (lock)
            UnLock(lock);       /* keep the oldest original */
        else if (!WriteAll(backup, buf, len))
            result = AA_FIX_BACKUP;
        if (result == AA_FIX_OK && !WriteAll(e->otag, out, newlen))
            result = AA_FIX_WRITE;
        /* the .otag is repaired; the name goes last (the backup with it) */
        if (result == AA_FIX_OK && (what & AA_REPAIR_NAME))
        {
            result = RenameFont(e);
            if (result == AA_FIX_OK)
            {
                Copy(backup, e->otag, AA_FONTFILE_LEN - 4);
                strcat(backup, ".bak");
            }
        }
    }
    if (result != AA_FIX_BACKUP && result != AA_FIX_READ)
    {
        /* check again what is on disk now */
        e->want[0] = e->found[0] = e->engine[0] = 0;
        e->namedone = 0;
        Check(e, buf);
    }
    FreeVec(buf);
    return result;
}

LONG aa_FixOTag(struct AADiagEntry *e, char *backup)
{
    static const struct AARepair path = { AA_REPAIR_PATH, -1, NULL };

    return aa_RepairOTag(e, &path, backup);
}

/* "2.0" from "$VER: freetype2.library 2.15 (8.11.2026)" */
static BOOL VersionFromVer(const char *ver, char *buf, LONG len)
{
    LONG n = 0;

    while (*ver && *ver != ' ')         /* the name */
        ver++;
    while (*ver == ' ')
        ver++;
    while (n < len - 1 && ((*ver >= '0' && *ver <= '9') || *ver == '.'))
        buf[n++] = *ver++;
    buf[n] = 0;
    return n > 0;
}

BOOL aa_LibVersion(const char *name, char *buf, LONG len)
{
    static UBYTE chunk[4096 + 64];
    char path[64];
    struct Library *lib;
    BPTR fh;
    LONG got, keep = 0, i;
    BOOL found = FALSE;

    /* the $VER string of the file first, as "Version LIBS:<name>" shows
       it: some libraries report another number once loaded (ttf.library
       0.8.5 says 10.85), and the result should not depend on that. Read
       4 KB at a time; the last 64 bytes are kept so that a string across
       two reads is found. */
    buf[0] = 0;
    snprintf(path, sizeof(path), "LIBS:%s", name);
    if ((fh = Open((CONST_STRPTR)path, MODE_OLDFILE)))
    {
        while (!found && (got = Read(fh, chunk + keep, 4096)) > 0)
        {
            got += keep;
            for (i = 0; i + 6 < got && !found; i++)
                if (!memcmp(chunk + i, "$VER: ", 6))
                {
                    char ver[64];
                    LONG k;

                    for (k = 0; k < 63 && i + 6 + k < got &&
                                chunk[i + 6 + k]; k++)
                        ver[k] = chunk[i + 6 + k];
                    ver[k] = 0;
                    found = VersionFromVer(ver, buf, len);
                }
            keep = got > 64 ? 64 : got;
            memmove(chunk, chunk + got - keep, keep);
        }
        Close(fh);
    }
    if (found)
        return TRUE;

    /* no file or no $VER (e.g. in ROM): the loaded library's numbers */
    Forbid();
    lib = (struct Library *)FindName(&SysBase->LibList,
                                     (CONST_STRPTR)name);
    if (lib)
        snprintf(buf, len, "%ld.%ld", (long)lib->lib_Version,
                 (long)lib->lib_Revision);
    Permit();
    return lib != NULL;
}
