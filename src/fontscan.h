#ifndef AATEXT_FONTSCAN_H
#define AATEXT_FONTSCAN_H

/*
 * Font diagnostics for AATextPrefs: checks every .otag file in FONTS:
 * (all directories of the assign) and the font file it names, the way
 * AAText's automatic detection finds them. Only reads; changes nothing.
 */

#include <exec/types.h>

#include "prefs.h"
#include "fontfile.h"

enum
{
    AA_DIAG_OK = 0,         /* font file where the .otag says */
    AA_DIAG_MOVED,          /* found only in FONTS:/SYS: (volume renamed) */
    AA_DIAG_MISSING,        /* font file not found anywhere */
    AA_DIAG_BADFILE,        /* exists, but not a TrueType/OpenType file */
    AA_DIAG_BADOTAG,        /* .otag unreadable or names no font file */
    AA_DIAG_OTHER,          /* outline font of another engine (bullet...) */
    AA_DIAG_NUM
};

/* AADiagEntry.charset besides AA_CHARSET_* */
#define AA_CS_NONE    (-1)  /* no code page in the .otag */
#define AA_CS_OWN     (-2)  /* a table that is none of the known sets */
#define AA_CS_UNKNOWN (-3)  /* .otag not read */

struct AADiagEntry
{
    char  name[AA_NAME_LEN];            /* font name, without .otag */
    char  display[64];                  /* "Verdana Bold Italic" from the
                                           .otag's OT_Family and style
                                           tags, or "" */
    char  otag[AA_FONTFILE_LEN];        /* the .otag file */
    char  want[AA_FONTFILE_LEN];        /* font file named in the .otag */
    char  found[AA_FONTFILE_LEN];       /* where it is (MOVED, OK) */
    char  engine[16];
    char  enginever[16];                /* <engine>.library version or "" */
    char  enginelabel[32];              /* "ttf 47.3", "ttf ?" if no library */
    LONG  facenum;
    UBYTE status;                       /* AA_DIAG_... */
    UBYTE codepage;                     /* the .otag has a code page */
    BYTE  charset;                      /* which: AA_CHARSET_*, or
                                           AA_CS_NONE / _OWN / _UNKNOWN */
    BYTE  nearcharset;                  /* AA_CS_OWN: the closest set */
    UBYTE neardiff;                     /* and how many codes differ */
    UBYTE bboxheight;                   /* OT_Spec4_Metric 0 or missing:
                                           height from the bounding box */
    UBYTE widecells;                    /* fixed width with OT_SpaceFactor
                                           1.0: cells one em wide
                                           (AATextManager before 0.30) */
    /* read from the font file when a repair needs them (once) */
    UBYTE namedone;                     /* the fields below are set */
    UBYTE fontread;                     /* the font file could be read */
    UBYTE emoji;                        /* a colour emoji font */
    UBYTE fixed;                        /* fixed width, as FreeType says */
    ULONG spacefactor;                  /* OT_SpaceFactor it should have */
    char  newname[32];                  /* the name AATextManager installs
                                           the face as now ("Ubuntu
                                           Bold"), "" if unknown; for
                                           AA_REPAIR_NAME */
};

/*
 * Scan FONTS: into out (room for max entries), fonts with problems
 * first, then by name. A font name found in more than one directory of
 * the assign is listed once, as diskfont.library uses the first.
 * Returns the number of entries, or -1 if FONTS: cannot be read.
 */
LONG aa_ScanFonts(struct AADiagEntry *out, LONG max);

/*
 * Version of a library ("1.3" for name "freetype2.library") into buf
 * (len bytes), without opening it: from the $VER string of
 * LIBS:<name>, or if there is none from the library list when it is
 * loaded. FALSE if neither. Used for the outline engines' libraries
 * (ttf.library, freetype2.library, aatext.library...).
 */
BOOL aa_LibVersion(const char *name, char *buf, LONG len);

enum
{
    AA_FIX_OK = 0,
    AA_FIX_NOTHING,         /* nothing to repair */
    AA_FIX_READ,            /* the .otag cannot be read or rebuilt */
    AA_FIX_BACKUP,          /* the backup cannot be written */
    AA_FIX_WRITE,           /* the .otag cannot be written; backup kept */
    AA_FIX_NAME             /* not renamed: the new name is taken, or
                               renaming failed (nothing renamed) */
};
#define AA_FIX_NOTMOVED AA_FIX_NOTHING

/* repairs (AARepair.what, aa_RepairNeeded()) */
#define AA_REPAIR_PATH      1   /* moved font file: point at where it is */
#define AA_REPAIR_CODEPAGE  2   /* no code page: add the one of charset */
#define AA_REPAIR_ENGINE    4   /* engine "aatext" (before 2.15) -> engine */
#define AA_REPAIR_HEIGHT    8   /* height from the bounding box -> hhea */
#define AA_REPAIR_WIDTH    16   /* fixed width, cells one em wide: the
                                   font's advance / em as OT_SpaceFactor */
#define AA_REPAIR_CHARSET  32   /* code page of another set -> charset */
#define AA_REPAIR_NAME     64   /* old lower case name ("ubuntubold") ->
                                   the full name ("Ubuntu Bold"): renames
                                   .otag, .font (and .otag.bak) */

struct AARepair
{
    ULONG what;             /* AA_REPAIR_* wanted */
    LONG  charset;          /* AA_CHARSET_* for AA_REPAIR_CODEPAGE */
    const char *engine;     /* for AA_REPAIR_ENGINE: "freetype2" */
};

/*
 * Which of r->what apply to e: only fonts that are OK or MOVED; code
 * pages and engine only for the FreeType engines (freetype2, aatext),
 * whose .otag tags are known; the engine only from "freetype2"; the
 * height (OT_Spec4_Metric bounding box -> hhea) only for those too. The
 * name: FreeType engines whose name is not the one AATextManager gives
 * the face now, if no other font has that name (the font file is read
 * once, into e->newname).
 */
ULONG aa_RepairNeeded(struct AADiagEntry *e, const struct AARepair *r);

/*
 * Repair e's .otag as aa_RepairNeeded() says. The original is first
 * copied to <otag>.bak, unless that exists already (the oldest original
 * is kept); its name is left in backup (AA_FONTFILE_LEN bytes). With
 * AA_REPAIR_NAME the font is renamed last (e->name and e->otag change).
 * e is checked again afterwards. Returns AA_FIX_...
 */
LONG aa_RepairOTag(struct AADiagEntry *e, const struct AARepair *r,
                   char *backup);

/*
 * Point a moved font's .otag at the file where it was found (e->found,
 * e.g. FONTS:_ttf/x.ttf): aa_RepairOTag() with AA_REPAIR_PATH only.
 */
LONG aa_FixOTag(struct AADiagEntry *e, char *backup);

#endif
