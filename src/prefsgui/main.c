/*
 * AATextPrefs - preferences program for AAText (ReAction).
 *
 * Reads ENV:AAText.prefs (or ENVARC:), shows the settings on three tabs
 * and talks to a running AAText through its message port (aamsg.h):
 *
 *   change  gamma and hinting are APPLYed at once (live preview)
 *   Use     write ENV:AAText.prefs, then RELOAD
 *   Save    write ENVARC: and ENV:AAText.prefs, then RELOAD
 *   Cancel  if anything was applied, APPLY the settings AAText had before
 *
 * Shell options: LANGUAGE=<name> (e.g. türkçe) overrides the locale,
 * PUBSCREEN=<name> opens the window on that public screen.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/var.h>
#include <dos/dostags.h>
#include <exec/execbase.h>
#include <intuition/intuition.h>
#include <intuition/classusr.h>
#include <intuition/gadgetclass.h>
#include <graphics/text.h>
#include <utility/hooks.h>
#include <libraries/locale.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/utility.h>
#include <proto/window.h>
#include <proto/layout.h>
#include <proto/clicktab.h>
#include <proto/chooser.h>
#include <proto/slider.h>
#include <proto/checkbox.h>
#include <proto/label.h>
#include <proto/button.h>
#include <proto/space.h>
#include <proto/listbrowser.h>
#include <proto/string.h>
#include <proto/integer.h>
#include <proto/asl.h>
#include <libraries/asl.h>

#include <classes/window.h>
#include <gadgets/layout.h>
#include <gadgets/clicktab.h>
#include <gadgets/chooser.h>
#include <gadgets/slider.h>
#include <gadgets/checkbox.h>
#include <gadgets/button.h>
#include <gadgets/space.h>
#include <gadgets/listbrowser.h>
#include <gadgets/string.h>
#include <gadgets/integer.h>
#include <images/label.h>
#include <reaction/reaction_macros.h>
#include <clib/alib_protos.h>

#include <stdio.h>
#include <string.h>

#include "../prefs.h"
#include "../prefswrite.h"
#include "../aaclient.h"
#include "../charsets.h"
#include "../manager/preview.h"
#include "../guihelp.h"
#include "core.h"
#include "strings.h"

static const char version[] __attribute__((used)) =
    "$VER: AATextPrefs 0.57 (02.12.2026)";
/* stack the Shell gives the program (V47); the icon asks for the same */
static const char stackcookie[] __attribute__((used)) = "$STACK:16384";

#define ENV_PREFS     "ENV:AAText.prefs"
#define ENVARC_PREFS  "ENVARC:AAText.prefs"

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *UtilityBase, *DiskfontBase;
struct Library *WindowBase, *LayoutBase, *ClickTabBase, *ChooserBase,
               *SliderBase, *CheckBoxBase, *LabelBase, *ButtonBase,
               *SpaceBase, *ListBrowserBase, *StringBase, *IntegerBase,
               *AslBase;
/* FreeType for the mapping preview (optional: no preview without it) */
struct Library *FreeType2Base;

enum
{
    GID_TABS = 1, GID_GAMMA, GID_GAMMAVAL, GID_HINTING, GID_REAL,
    GID_PREVIEW, GID_FONTINFO, GID_STATUS, GID_SAVE, GID_USE, GID_CANCEL,
    GID_BLACKLIST, GID_PROGNAME, GID_ADD, GID_REMOVE, GID_RUNNING,
    GID_AUTO, GID_OFFSCREEN, GID_AGA, GID_CACHE, GID_CACHEUSED, GID_FONTMEM, GID_FONTMEMUSED, GID_CHARSET,
    GID_PICKFILE, GID_KERNING, GID_ANTIALIAS, GID_SUBPIXEL, GID_LCDFILTER,
    GID_MANAGER,
    GID_MAPLIST, GID_MAPADD, GID_MAPCHANGE, GID_MAPREMOVE, GID_MAPPX,
    GID_MAPPREVIEW, GID_REALSTYLES, GID_DIRECTREAD,
    GID_FALLBACK, GID_FBPICK, GID_FBNONE,
    GID_COUNT
};

/* chooser order -> AA_HINT_... value */
static const UBYTE hint_order[4] =
{
    AA_HINT_NORMAL, AA_HINT_LIGHT, AA_HINT_NONE, AA_HINT_FULL
};

static struct Gadget *gads[GID_COUNT];
static Object *winobj, *pages;
static struct Window *win;
static struct List maplb;
static struct List tablist, hintlist, blacklb, runlist, charsetlist,
                   subpixlist, lcdflist, drlist;

static char statustext[320];
static char gammatext[8];
static char fontinfo[80];
static char cacheused[64];
static char fontmemused[64];


static struct TextFont *previewfont;
static struct Hook previewhook;

/* ------------------------------------------------------------------ */

static BOOL OpenLibs(void)
{
    static const struct { struct Library **base; const char *name; } libs[] =
    {
        { (struct Library **)&IntuitionBase, "intuition.library" },
        { (struct Library **)&GfxBase,       "graphics.library" },
        { &UtilityBase,  "utility.library" },
        { &DiskfontBase, "diskfont.library" },
        { &WindowBase,   "window.class" },
        { &LayoutBase,   "gadgets/layout.gadget" },
        { &ClickTabBase, "gadgets/clicktab.gadget" },
        { &ChooserBase,  "gadgets/chooser.gadget" },
        { &SliderBase,   "gadgets/slider.gadget" },
        { &CheckBoxBase, "gadgets/checkbox.gadget" },
        { &LabelBase,    "images/label.image" },
        { &ButtonBase,   "gadgets/button.gadget" },
        { &SpaceBase,    "gadgets/space.gadget" },
        { &ListBrowserBase, "gadgets/listbrowser.gadget" },
        { &StringBase,   "gadgets/string.gadget" },
        { &IntegerBase,  "gadgets/integer.gadget" },
        { &AslBase,      "asl.library" },
    };
    ULONG i;

    for (i = 0; i < sizeof(libs) / sizeof(libs[0]); i++)
    {
        *libs[i].base = OpenLibrary((CONST_STRPTR)libs[i].name, 40);
        if (!*libs[i].base)
        {
            Printf((CONST_STRPTR)"AATextPrefs: cannot open %s\n",
                   (ULONG)libs[i].name);
            return FALSE;
        }
    }
    return TRUE;
}

static void CloseLibs(void)
{
    struct Library **bases[] =
    {
        &AslBase, &IntegerBase, &StringBase, &ListBrowserBase, &SpaceBase,
        &ButtonBase, &LabelBase, &CheckBoxBase, &SliderBase,
        &ChooserBase, &ClickTabBase, &LayoutBase, &WindowBase, &DiskfontBase,
        &UtilityBase, (struct Library **)&GfxBase,
        (struct Library **)&IntuitionBase
    };
    ULONG i;

    for (i = 0; i < sizeof(bases) / sizeof(bases[0]); i++)
    {
        if (*bases[i])
            CloseLibrary(*bases[i]);
        *bases[i] = NULL;
    }
}

/* Tab page of a gadget (0-3), -1 for the gadgets outside the pages. */
static LONG PageOf(LONG gid)
{
    if ((gid >= GID_GAMMA && gid <= GID_FONTINFO) || gid == GID_KERNING ||
        gid == GID_ANTIALIAS || gid == GID_SUBPIXEL || gid == GID_LCDFILTER ||
        gid == GID_REALSTYLES)
        return 0;
    if ((gid >= GID_BLACKLIST && gid <= GID_RUNNING) || gid == GID_PICKFILE)
        return 1;
    if ((gid >= GID_AUTO && gid <= GID_CHARSET) || gid == GID_MANAGER ||
        gid == GID_DIRECTREAD || (gid >= GID_FALLBACK && gid <= GID_FBNONE))
        return 2;
    if (gid >= GID_MAPLIST && gid <= GID_MAPPREVIEW)
        return 3;
    return -1;
}

static ULONG CurrentPage(void)
{
    ULONG page = 0;

    if (gads[GID_TABS])
        GetAttr(CLICKTAB_Current, (Object *)gads[GID_TABS], &page);
    return page;
}

/*
 * Change a gadget's attributes. Gadgets on a hidden tab page go through
 * the page object, so that they do not draw over the shown page; the
 * others are set directly and draw themselves.
 * No varargs: a tag list taken from the address of a stack argument
 * gave wrong values (garbage text in a button).
 */
static void SetGad2(LONG gid, Tag tag1, ULONG data1, Tag tag2, ULONG data2)
{
    struct TagItem tags[3];

    tags[0].ti_Tag = tag1;
    tags[0].ti_Data = data1;
    tags[1].ti_Tag = tag2;
    tags[1].ti_Data = data2;
    tags[2].ti_Tag = TAG_DONE;
    if (!win || !gads[gid])
        return;
    if (PageOf(gid) >= 0 && PageOf(gid) != (LONG)CurrentPage())
    {
        SetPageGadgetAttrsA(gads[gid], pages, win, NULL, tags);
        return;
    }
    SetGadgetAttrsA(gads[gid], win, NULL, tags);
    if (gid == GID_REAL || gid == GID_KERNING || gid == GID_AUTO ||
        gid == GID_OFFSCREEN || gid == GID_AGA || gid == GID_ANTIALIAS ||
        gid == GID_REALSTYLES)
    {
        /* checkbox.gadget does not redraw itself on GA_Selected; erase
           first, or its (antialiased) label is drawn over itself */
        struct Gadget *g = gads[gid];

        EraseRect(win->RPort, g->LeftEdge, g->TopEdge,
                  g->LeftEdge + g->Width - 1, g->TopEdge + g->Height - 1);
        RefreshGList(g, win, NULL, 1);
    }
}

static void SetGad(LONG gid, Tag tag, ULONG data)
{
    SetGad2(gid, tag, data, TAG_IGNORE, 0);
}

/* ------------------------------------------------------------------ */
/* Talking to AAText                                                   */
/* ------------------------------------------------------------------ */

static void SetStatus(const char *text)
{
    if (text != statustext)
        snprintf(statustext, sizeof(statustext), "%s", text);
    SetGad(GID_STATUS, GA_Text, (ULONG)statustext);
}

static void QueryAAText(void)
{
    switch (pc_Query())
    {
        case PC_RUNNING:
            snprintf(statustext, sizeof(statustext),
                     GetString(MSG_STATUS_RUNNING), pc.version);
            SetStatus(statustext);
            break;
        case PC_STOPPED:
            SetStatus(GetString(MSG_STATUS_STOPPED));
            break;
        default:
            SetStatus(GetString(MSG_STATUS_OLD));
            break;
    }
}

static void ShowRestartNote(void)
{
    struct EasyStruct es;

    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)GetString(MSG_RESTART_TITLE);
    es.es_TextFormat = (UBYTE *)GetString(MSG_RESTART_TEXT);
    es.es_GadgetFormat = (UBYTE *)GetString(MSG_OK);
    EasyRequestArgs(win, &es, NULL, NULL);
}

/* APPLY or RELOAD; shows the restart note if AAText asks for it. */
static void Send(UWORD cmd, const struct AAPrefs *p)
{
    if (pc_Send(cmd, p) == PC_RESTART && cmd != AACMD_APPLY)
        ShowRestartNote();
}

static BOOL WritePrefsFile(const char *path, const char *template_path)
{
    char msg[160];

    if (pc_Write(path, template_path))
        return TRUE;
    snprintf(msg, sizeof(msg), GetString(MSG_WRITE_ERROR), path);
    SetStatus(msg);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Window                                                              */
/* ------------------------------------------------------------------ */

/* Draw sample text with the screen font; AAText renders it. */
static ULONG PreviewRender(struct Hook *hook, Object *obj,
                           struct gpRender *gpr)
{
    struct RastPort *rp = gpr->gpr_RPort;
    struct IBox *box = NULL;
    struct DrawInfo *dri = gpr->gpr_GInfo ? gpr->gpr_GInfo->gi_DrInfo : NULL;
    LONG y;

    GetAttr(SPACE_AreaBox, obj, (ULONG *)&box);
    if (!rp || !box)
        return 0;

    SetAPen(rp, dri ? dri->dri_Pens[BACKGROUNDPEN] : 0);
    RectFill(rp, box->Left, box->Top, box->Left + box->Width - 1,
             box->Top + box->Height - 1);
    if (previewfont)
        SetFont(rp, previewfont);
    SetAPen(rp, dri ? dri->dri_Pens[TEXTPEN] : 1);
    SetDrMd(rp, JAM1);

    y = box->Top + 4 + rp->TxBaseline;
    {
        const char *line1 = GetString(MSG_PREVIEW_LINE1);
        const char *line2 = GetString(MSG_PREVIEW_LINE2);

        Move(rp, box->Left + 8, y);
        Text(rp, (CONST_STRPTR)line1, strlen(line1));
        Move(rp, box->Left + 8, y + rp->TxHeight + 4);
        Text(rp, (CONST_STRPTR)line2, strlen(line2));
    }
    return 0;
}

static void RefreshPreview(void)
{
    if (win)
        RefreshPageGadget(gads[GID_PREVIEW], pages, win, NULL);
}

/*
 * The gamma slider moves in steps of 0.05 (level = gamma100 / 5). A value
 * from the file that is not on a step is kept until the slider is moved.
 */
#define GAMMA_STEP 5

static LONG GammaLevel(UWORD gamma100)
{
    return (gamma100 + GAMMA_STEP / 2) / GAMMA_STEP;
}

/*
 * Read the settings back from the gadgets. The code value that comes
 * with WMHI_GADGETUP is not reliable for every event, so the gadgets'
 * current state is always used.
 */
static void ReadGadgets(void)
{
    ULONG v = 0;

    if (GetAttr(SLIDER_Level, (Object *)gads[GID_GAMMA], &v) &&
        (LONG)v != GammaLevel(pc.cur.gamma100))
        pc.cur.gamma100 = v * GAMMA_STEP;
    if (GetAttr(CHOOSER_Selected, (Object *)gads[GID_HINTING], &v))
        pc.cur.hinting = hint_order[v & 3];
    if (GetAttr(GA_Selected, (Object *)gads[GID_REAL], &v))
        pc.cur.autoreal = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_KERNING], &v))
        pc.cur.kerning = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_AUTO], &v))
        pc.cur.autodetect = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_OFFSCREEN], &v))
        pc.cur.offscreen = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_AGA], &v))
        pc.cur.aga = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_ANTIALIAS], &v))
        pc.cur.antialias = v != 0;
    if (GetAttr(GA_Selected, (Object *)gads[GID_REALSTYLES], &v))
        pc.cur.realstyles = v != 0;
    if (GetAttr(CHOOSER_Selected, (Object *)gads[GID_SUBPIXEL], &v))
        pc.cur.subpixel = v <= AA_SUBPIXEL_BGR ? v : AA_SUBPIXEL_OFF;
    if (GetAttr(CHOOSER_Selected, (Object *)gads[GID_LCDFILTER], &v))
        pc.cur.lcdfilter = v <= AA_LCDFILTER_NONE ? v : AA_LCDFILTER_DEFAULT;
    if (GetAttr(CHOOSER_Selected, (Object *)gads[GID_DIRECTREAD], &v))
        pc.cur.directread = v <= AA_DIRECT_OFF ? v : AA_DIRECT_AUTO;
    if (GetAttr(INTEGER_Number, (Object *)gads[GID_CACHE], &v))
        pc.cur.cachekb = v;
    /* 0: no limit; otherwise at least 1 MB, as the prefs file allows */
    if (GetAttr(INTEGER_Number, (Object *)gads[GID_FONTMEM], &v))
        pc.cur.fontmemkb = v && v < 1024 ? 1024 : v;
    if (GetAttr(CHOOSER_Selected, (Object *)gads[GID_CHARSET], &v))
        pc.cur.charset = v < (ULONG)aa_NumCharsets ? v : AA_CHARSET_LATIN1;
}

/* "In use: 5 KB, 52 characters" from AAText's STATUS */
static void UpdateCacheUsed(void)
{
    ULONG cbytes, glyphs, fbytes;
    LONG files;

    cacheused[0] = fontmemused[0] = 0;
    if (pc_Usage(&cbytes, &glyphs, &fbytes, &files))
    {
        snprintf(cacheused, sizeof(cacheused), GetString(MSG_CACHE_USED),
                 (long)((cbytes + 1023) / 1024), (long)glyphs);
        snprintf(fontmemused, sizeof(fontmemused),
                 GetString(MSG_FONTMEM_USED), (long)((fbytes + 1023) / 1024),
                 (long)files);
    }
    if (win)
    {
        SetGad(GID_CACHEUSED, GA_Text, (ULONG)cacheused);
        SetGad(GID_FONTMEMUSED, GA_Text, (ULONG)fontmemused);
    }
}

static void UpdateGammaText(void)
{
    snprintf(gammatext, sizeof(gammatext), "%ld.%02ld",
             (long)(pc.cur.gamma100 / 100), (long)(pc.cur.gamma100 % 100));
    if (win)
        SetGad(GID_GAMMAVAL, GA_Text, (ULONG)gammatext);
}

/*
 * A setting changed: let AAText use it at once and redraw the preview.
 * Real widths need a restart, so AAText keeps its own value.
 */
static void LiveApply(void)
{
    BOOL wasrunning = pc.running;

    ReadGadgets();
    UpdateGammaText();
    if (!wasrunning)
        return;
    if (!pc_LiveApply())
    {
        SetStatus(GetString(MSG_STATUS_STOPPED));
        return;
    }
    SetStatus(GetString(MSG_STATUS_TESTED));
    RefreshPreview();
    UpdateCacheUsed();
}

/* ------------------------------------------------------------------ */
/* Programs tab                                                        */
/* ------------------------------------------------------------------ */

/* Show cur.blacklist in the list browser. */
static void ShowBlacklist(void)
{
    LONG i;

    if (win)
        SetGad(GID_BLACKLIST, LISTBROWSER_Labels, ~0UL);
    FreeListBrowserList(&blacklb);
    for (i = 0; i < pc.cur.numblack; i++)
    {
        struct Node *n = AllocListBrowserNode(1,
                             LBNCA_Text, (ULONG)pc.cur.blacklist[i], TAG_DONE);
        if (n)
            AddTail(&blacklb, n);
    }
    if (win)
        SetGad2(GID_BLACKLIST, LISTBROWSER_Labels, (ULONG)&blacklb,
                LISTBROWSER_Selected, (ULONG)-1);
}

static void AddProgram(const char *name)
{
    char msg[80];

    switch (pc_AddProgram(name))
    {
        case PC_ADDED:
            ShowBlacklist();
            if (win)
                SetGad(GID_PROGNAME, STRINGA_TextVal, (ULONG)"");
            LiveApply();
            break;
        case PC_FULL:
            snprintf(msg, sizeof(msg), GetString(MSG_LIST_FULL),
                     (long)AA_MAX_BLACKLIST);
            SetStatus(msg);
            break;
    }
}

/*
 * Choose a program file. Only its name is kept: AAText matches the
 * process name (Workbench start) or the command name (Shell) without
 * a path, so the program need not be running now.
 */
/* the fallback font's file, or "(none)" */
static char fallbacktext[AA_PATH_LEN];

static void ShowFallback(void)
{
    snprintf(fallbacktext, sizeof(fallbacktext), "%s", pc.cur.fallback[0] ?
             pc.cur.fallback : GetString(MSG_FALLBACK_NONE));
    SetGad(GID_FALLBACK, GA_Text, (ULONG)fallbacktext);
    SetGad(GID_FBNONE, GA_Disabled, !pc.cur.fallback[0]);
}

static void LiveApply(void);

static void PickFallback(void)
{
    struct FileRequester *fr;
    char path[AA_PATH_LEN];

    fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_Window, (ULONG)win,
                             ASLFR_TitleText,
                                 (ULONG)GetString(MSG_FALLBACK_TITLE),
                             ASLFR_InitialDrawer, (ULONG)"FONTS:_ttf",
                             ASLFR_InitialPattern,
                                 (ULONG)"#?.(ttf|otf|ttc|otc)",
                             ASLFR_DoPatterns, TRUE,
                             ASLFR_RejectIcons, TRUE,
                             ASLFR_SleepWindow, TRUE,
                             TAG_DONE);
    if (!fr)
        return;
    if (AslRequest(fr, NULL) && fr->fr_File && fr->fr_File[0])
    {
        snprintf(path, sizeof(path), "%s", (const char *)fr->fr_Drawer);
        if (AddPart((STRPTR)path, fr->fr_File, sizeof(path)))
        {
            snprintf(pc.cur.fallback, sizeof(pc.cur.fallback), "%s", path);
            ShowFallback();
            LiveApply();
        }
    }
    FreeAslRequest(fr);
}

static void PickProgram(void)
{
    struct FileRequester *fr;

    fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_Window, (ULONG)win,
                             ASLFR_TitleText, (ULONG)GetString(MSG_PICK_TITLE),
                             ASLFR_InitialDrawer, (ULONG)"SYS:",
                             ASLFR_RejectIcons, TRUE,
                             ASLFR_SleepWindow, TRUE,
                             TAG_DONE);
    if (!fr)
        return;
    if (AslRequest(fr, NULL) && fr->fr_File && fr->fr_File[0])
        AddProgram((const char *)fr->fr_File);
    FreeAslRequest(fr);
}

static void RemoveProgram(void)
{
    ULONG sel = ~0UL;

    GetAttr(LISTBROWSER_Selected, (Object *)gads[GID_BLACKLIST], &sel);
    if ((LONG)sel < 0 || (LONG)sel >= pc.cur.numblack)
        return;
    pc_RemoveProgram(sel);
    ShowBlacklist();
    LiveApply();
}




static void FillRunning(void)
{
    struct Node *n;
    LONG i;

    if (win)
        SetGad(GID_RUNNING, CHOOSER_Labels, ~0UL);
    while ((n = RemHead(&runlist)))
        FreeChooserNode(n);
    pc_FillRunning();
    for (i = 0; i < pc.numrunning; i++)
        if ((n = AllocChooserNode(CNA_Text, (ULONG)pc.runnames[i], TAG_DONE)))
            AddTail(&runlist, n);
    if (win)
        SetGad(GID_RUNNING, CHOOSER_Labels, (ULONG)&runlist);
}

/* ------------------------------------------------------------------ */
/* Advanced tab                                                        */
/* ------------------------------------------------------------------ */

/* Labels of the character set chooser, in AA_CHARSET_* order */
static const LONG charset_msg[AA_BUILTIN_CHARSETS] =
{
    MSG_CHARSET_LATIN1, MSG_CHARSET_LATIN2, MSG_CHARSET_LATIN3,
    MSG_CHARSET_LATIN4, MSG_CHARSET_LATIN5, MSG_CHARSET_LATIN9,
    MSG_CHARSET_LATIN10, MSG_CHARSET_CP1250, MSG_CHARSET_CYRILLIC,
    MSG_CHARSET_KOI8R, MSG_CHARSET_AMIGAE2
};

/* a set's name in the list: from the catalog, or as LIBS:Charsets has
   it ("windows-1253 (Greek)") */
static const char *CharsetLabel(LONG i)
{
    if (i < 0 || i >= aa_NumCharsets)
        i = 0;
    return i < AA_BUILTIN_CHARSETS ? GetString(charset_msg[i])
                                   : aa_CharsetLabels[i];
}



/*
 * ENV:ftcodepage (ENVARC: too with archive) to the chosen character set.
 * A code page that is not one of ours is replaced only when the user
 * agrees. FALSE if a file could not be written (shown in the status
 * line).
 */
static BOOL WriteCodePage(BOOL archive)
{
    char msg[80];

    if (pc_CodePageForeign())
    {
        struct EasyStruct es;
        ULONG arg = (ULONG)CharsetLabel(pc.cur.charset);

        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (UBYTE *)GetString(MSG_WINDOW_TITLE);
        es.es_TextFormat = (UBYTE *)GetString(MSG_FTCODEPAGE_ASK);
        es.es_GadgetFormat = (UBYTE *)GetString(MSG_REPLACE_KEEP);
        if (EasyRequestArgs(win, &es, NULL, &arg) != 1)
            return TRUE;
    }
    switch (pc_WriteCodePage(archive))
    {
        case PC_CP_ENVFAIL:
            SetStatus(GetString(MSG_FTCODEPAGE_FAIL));
            return FALSE;
        case PC_CP_ARCFAIL:
            snprintf(msg, sizeof(msg), GetString(MSG_WRITE_ERROR),
                     "ENVARC:ftcodepage");
            SetStatus(msg);
            return FALSE;
    }
    return TRUE;
}

/* "Screen font: XEN 8", without the ".font" */
static void MakeFontInfo(const struct TextAttr *ta)
{
    char name[AA_NAME_LEN];
    char *dot;

    snprintf(name, sizeof(name), "%s", ta->ta_Name ? (char *)ta->ta_Name : "");
    if ((dot = strstr(name, ".font")))
        *dot = 0;
    snprintf(fontinfo, sizeof(fontinfo),
             GetString(pc.running ? MSG_PREVIEW_FONT : MSG_PREVIEW_PLAIN),
             name, (long)ta->ta_YSize);
}

/* The key after '_' in a label, lower case; 0 if there is none. */
static ULONG ShortcutKey(LONG msg)
{
    const char *s = strchr(GetString(msg), '_');

    return s && s[1] ? ToLower((UBYTE)s[1]) : 0;
}

static void AddTab(struct List *list, LONG msg, ULONG number)
{
    struct Node *n = AllocClickTabNode(TNA_Text, (ULONG)GetString(msg),
                                       TNA_Number, number, TAG_DONE);
    if (n)
        AddTail(list, n);
}

static void AddChoice(struct List *list, LONG msg)
{
    struct Node *n = AllocChooserNode(CNA_Text, (ULONG)GetString(msg),
                                      TAG_DONE);
    if (n)
        AddTail(list, n);
}

/* ------------------------------------------------------------------ */
/* Font mappings tab                                                   */
/* ------------------------------------------------------------------ */

static struct ColumnInfo mapcols[] =
{
    { 34, NULL, 0 }, { 50, NULL, 0 }, { 16, NULL, 0 }, { -1, NULL, 0 }
};
/* column texts of the list, kept while it shows */
static char mapfont[AA_MAX_MAPPINGS][AA_NAME_LEN + 8];
static char mappx[AA_MAX_MAPPINGS][12];
static struct Hook mappreviewhook;
static BOOL pvready;            /* pv_Init() done */

static LONG MapSelected(void)
{
    ULONG sel = ~0UL;

    if (gads[GID_MAPLIST])
        GetAttr(LISTBROWSER_Selected, (Object *)gads[GID_MAPLIST], &sel);
    return (LONG)sel >= 0 && (LONG)sel < pc.cur.nummaps ? (LONG)sel : -1;
}

/* the selected mapping's TrueType file in the preview, or nothing */
static void MapPreview(void)
{
    LONG sel = MapSelected();

    if (!win || !FreeType2Base)
        return;
    if (!pvready && !(pvready = pv_Init()))
        return;
    if (sel >= 0)
        pv_Render(win->WScreen, pc.cur.map[sel].ttfpath, 0,
                  GetString(MSG_PREVIEW_LINE1), GetString(MSG_PREVIEW_LINE2));
    else
        pv_Render(win->WScreen, NULL, 0, NULL, NULL);
    if (CurrentPage() == 3)
        RefreshGList(gads[GID_MAPPREVIEW], win, NULL, 1);
}

static ULONG MapPreviewRender(struct Hook *hook, Object *obj,
                              struct gpRender *gpr)
{
    struct DrawInfo *dri = gpr->gpr_GInfo ? gpr->gpr_GInfo->gi_DrInfo : NULL;
    struct IBox *box = NULL;

    GetAttr(SPACE_AreaBox, obj, (ULONG *)&box);
    if (gpr->gpr_RPort && box && pvready)
        pv_Draw(gpr->gpr_RPort, box->Left, box->Top, box->Width,
                box->Height, dri ? dri->dri_Pens[BACKGROUNDPEN] : 0,
                dri ? dri->dri_Pens[TEXTPEN] : 1, "");
    return 0;
}

/* the selection's pixel size in its gadget, Change/Remove usable */
static void MapSelectionChanged(void)
{
    LONG sel = MapSelected();

    SetGad2(GID_MAPPX, INTEGER_Number, sel >= 0 ? pc.cur.map[sel].pixelsize : 0,
            GA_Disabled, sel < 0);
    SetGad(GID_MAPCHANGE, GA_Disabled, sel < 0);
    SetGad(GID_MAPREMOVE, GA_Disabled, sel < 0);
    MapPreview();
}

/* Show cur.map in the list browser; sel is the entry to select or -1. */
static void ShowMappings(LONG sel)
{
    LONG i;

    if (win)
        SetGad(GID_MAPLIST, LISTBROWSER_Labels, ~0UL);
    FreeListBrowserList(&maplb);
    for (i = 0; i < pc.cur.nummaps; i++)
    {
        const struct AAMapping *mp = &pc.cur.map[i];
        struct Node *n;

        snprintf(mapfont[i], sizeof(mapfont[i]), "%s %ld", mp->fontname,
                 (long)mp->ysize);
        if (mp->pixelsize)
            snprintf(mappx[i], sizeof(mappx[i]), "%ld", (long)mp->pixelsize);
        else
            snprintf(mappx[i], sizeof(mappx[i]), "%s",
                     GetString(MSG_MAP_AUTO));
        n = AllocListBrowserNode(3,
            LBNA_Column, 0, LBNCA_Text, (ULONG)mapfont[i],
            LBNA_Column, 1, LBNCA_Text, (ULONG)mp->ttfpath,
            LBNA_Column, 2, LBNCA_Text, (ULONG)mappx[i],
            TAG_DONE);
        if (n)
            AddTail(&maplb, n);
    }
    if (win)
    {
        SetGad2(GID_MAPLIST, LISTBROWSER_Labels, (ULONG)&maplb,
                LISTBROWSER_Selected, (ULONG)sel);
        MapSelectionChanged();
    }
}

/*
 * Add a mapping (replace < 0) or change entry replace: the bitmap font
 * from the font requester, then its TrueType file. Changed mappings
 * apply when AAText is restarted.
 */
static void EditMapping(LONG replace)
{
    struct FontRequester *fo;
    struct FileRequester *fr;
    struct AAMapping m;
    char name[AA_NAME_LEN + 8], path[AA_PATH_LEN];
    LONG len;
    BOOL ok = FALSE;

    if (replace < 0 && pc.cur.nummaps == AA_MAX_MAPPINGS)
    {
        char msg[80];

        snprintf(msg, sizeof(msg), GetString(MSG_MAP_FULL),
                 (long)AA_MAX_MAPPINGS);
        SetStatus(msg);
        return;
    }
    if (replace >= 0)
        m = pc.cur.map[replace];
    else
        memset(&m, 0, sizeof(m));

    /* the bitmap font and its size */
    snprintf(name, sizeof(name), "%s.font", replace >= 0 ? m.fontname
                                                         : "topaz");
    fo = AllocAslRequestTags(ASL_FontRequest,
                             ASLFO_Window, (ULONG)win,
                             ASLFO_TitleText,
                                 (ULONG)GetString(MSG_MAP_FONTTITLE),
                             ASLFO_InitialName, (ULONG)name,
                             ASLFO_InitialSize, replace >= 0 ? m.ysize : 8,
                             ASLFO_SleepWindow, TRUE,
                             TAG_DONE);
    if (!fo)
        return;
    if (AslRequest(fo, NULL) && fo->fo_Attr.ta_Name)
    {
        snprintf(m.fontname, sizeof(m.fontname), "%s",
                 (const char *)fo->fo_Attr.ta_Name);
        len = strlen(m.fontname);
        if (len > 5 && !Stricmp((CONST_STRPTR)m.fontname + len - 5,
                                (CONST_STRPTR)".font"))
            m.fontname[len - 5] = 0;
        m.ysize = fo->fo_Attr.ta_YSize;
        ok = TRUE;
    }
    FreeAslRequest(fo);
    if (!ok)
        return;

    /* its TrueType file */
    ok = FALSE;
    fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_Window, (ULONG)win,
                             ASLFR_TitleText,
                                 (ULONG)GetString(MSG_MAP_FILETITLE),
                             ASLFR_InitialDrawer, (ULONG)"FONTS:_ttf",
                             ASLFR_InitialPattern,
                                 (ULONG)"#?.(ttf|otf|ttc|otc)",
                             ASLFR_DoPatterns, TRUE,
                             ASLFR_RejectIcons, TRUE,
                             ASLFR_SleepWindow, TRUE,
                             TAG_DONE);
    if (!fr)
        return;
    if (AslRequest(fr, NULL) && fr->fr_File && fr->fr_File[0])
    {
        snprintf(path, sizeof(path), "%s", (const char *)fr->fr_Drawer);
        if (AddPart((STRPTR)path, fr->fr_File, sizeof(path)))
        {
            snprintf(m.ttfpath, sizeof(m.ttfpath), "%s", path);
            ok = TRUE;
        }
    }
    FreeAslRequest(fr);
    if (!ok)
        return;

    if (replace < 0)
        replace = pc_AddMapping(&m);
    else
        pc_SetMapping(replace, &m);
    ShowMappings(replace);
    LiveApply();
}

static void RemoveMapping(void)
{
    LONG sel = MapSelected();

    if (sel < 0)
        return;
    pc_RemoveMapping(sel);
    ShowMappings(-1);
    LiveApply();
}

static void MapPixelSize(void)
{
    LONG sel = MapSelected();
    ULONG v = 0;

    if (sel < 0)
        return;
    GetAttr(INTEGER_Number, (Object *)gads[GID_MAPPX], &v);
    if (!pc_SetMapPixel(sel, v))
        return;
    ShowMappings(sel);
    LiveApply();
}

static Object *MappingsPage(void)
{
    LONG lineh = previewfont ? previewfont->tf_YSize : 8;

    mapcols[0].ci_Title = (STRPTR)GetString(MSG_MAP_COL_FONT);
    mapcols[1].ci_Title = (STRPTR)GetString(MSG_MAP_COL_FILE);
    mapcols[2].ci_Title = (STRPTR)GetString(MSG_MAP_COL_PX);

    return VLayoutObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, TRUE,

        LAYOUT_AddImage, LabelObject,
            LABEL_Text, (ULONG)GetString(MSG_MAP_INFO),
            LABEL_Underscore, 0,
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, gads[GID_MAPLIST] = (struct Gadget *)ListBrowserObject,
            GA_ID, GID_MAPLIST,
            GA_RelVerify, TRUE,
            LISTBROWSER_Labels, (ULONG)&maplb,
            LISTBROWSER_ColumnInfo, (ULONG)mapcols,
            LISTBROWSER_ColumnTitles, TRUE,
            LISTBROWSER_ShowSelected, TRUE,
        End,
        CHILD_MinHeight, lineh * 5 + 8,

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_EvenSize, TRUE,
                LAYOUT_AddChild, gads[GID_MAPADD] = (struct Gadget *)ButtonObject,
                    GA_ID, GID_MAPADD, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_MAP_ADD),
                End,
                LAYOUT_AddChild, gads[GID_MAPCHANGE] =
                                 (struct Gadget *)ButtonObject,
                    GA_ID, GID_MAPCHANGE, GA_RelVerify, TRUE,
                    GA_Disabled, TRUE,
                    GA_Text, (ULONG)GetString(MSG_MAP_CHANGE),
                End,
                LAYOUT_AddChild, gads[GID_MAPREMOVE] =
                                 (struct Gadget *)ButtonObject,
                    GA_ID, GID_MAPREMOVE, GA_RelVerify, TRUE,
                    GA_Disabled, TRUE,
                    GA_Text, (ULONG)GetString(MSG_REMOVE),
                End,
            End,
            CHILD_WeightedWidth, 0,
            LAYOUT_AddChild, SpaceObject, End,
            LAYOUT_AddChild, gads[GID_MAPPX] = (struct Gadget *)IntegerObject,
                GA_ID, GID_MAPPX,
                GA_RelVerify, TRUE,
                GA_TabCycle, TRUE,
                GA_Disabled, TRUE,
                INTEGER_Minimum, 0,
                INTEGER_Maximum, 255,
                INTEGER_Number, 0,
                INTEGER_Arrows, TRUE,
            End,
            CHILD_WeightedWidth, 0,
            CHILD_MinWidth, 80,
            Label(GetString(MSG_MAP_PX)),
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, VLayoutObject,
            LAYOUT_BevelStyle, BVS_GROUP,
            LAYOUT_Label, (ULONG)GetString(MSG_PREVIEW),
            LAYOUT_AddChild, gads[GID_MAPPREVIEW] =
                             (struct Gadget *)SpaceObject,
                GA_ID, GID_MAPPREVIEW,
                SPACE_MinHeight, FreeType2Base ? pv_NeededHeight() : lineh,
                SPACE_RenderHook, (ULONG)&mappreviewhook,
            End,
        End,
        CHILD_WeightedHeight, 0,
    End;
}

static void FreeLists(void)
{
    struct Node *n;

    while ((n = RemHead(&tablist)))
        FreeClickTabNode(n);
    while ((n = RemHead(&subpixlist)))
        FreeChooserNode(n);
    while ((n = RemHead(&lcdflist)))
        FreeChooserNode(n);
    while ((n = RemHead(&drlist)))
        FreeChooserNode(n);
    while ((n = RemHead(&hintlist)))
        FreeChooserNode(n);
    while ((n = RemHead(&runlist)))
        FreeChooserNode(n);
    while ((n = RemHead(&charsetlist)))
        FreeChooserNode(n);
    FreeListBrowserList(&blacklb);
    FreeListBrowserList(&maplb);
}

static Object *ProgramsPage(void)
{
    LONG lineh = previewfont ? previewfont->tf_YSize : 8;

    return VLayoutObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, TRUE,

        LAYOUT_AddImage, LabelObject,
            LABEL_Text, (ULONG)GetString(MSG_PROGRAMS_INFO),
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, gads[GID_BLACKLIST] =
                         (struct Gadget *)ListBrowserObject,
            GA_ID, GID_BLACKLIST,
            GA_RelVerify, TRUE,
            LISTBROWSER_Labels, (ULONG)&blacklb,
            LISTBROWSER_ShowSelected, TRUE,
            LISTBROWSER_AutoFit, TRUE,
        End,
        CHILD_MinHeight, lineh * 6 + 8,

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_PROGNAME] = (struct Gadget *)StringObject,
                GA_ID, GID_PROGNAME,
                GA_RelVerify, TRUE,
                GA_TabCycle, TRUE,
                STRINGA_MaxChars, AA_NAME_LEN - 1,
                STRINGA_TextVal, (ULONG)"",
            End,
            Label(GetString(MSG_PROGRAM)),
            /* even size: a short label like "Add" is not left too
               tight for fonts that measure narrower than they draw */
            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_EvenSize, TRUE,
                LAYOUT_AddChild, gads[GID_ADD] = (struct Gadget *)ButtonObject,
                    GA_ID, GID_ADD, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_ADD),
                End,
                LAYOUT_AddChild, gads[GID_REMOVE] =
                                 (struct Gadget *)ButtonObject,
                    GA_ID, GID_REMOVE, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_REMOVE),
                End,
            End,
            CHILD_WeightedWidth, 0,
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_RUNNING] = (struct Gadget *)ChooserObject,
                GA_ID, GID_RUNNING,
                GA_RelVerify, TRUE,
                CHOOSER_DropDown, TRUE,
                CHOOSER_Title, (ULONG)GetString(MSG_RUNNING),
                CHOOSER_Labels, (ULONG)&runlist,
                CHOOSER_MaxLabels, PC_MAX_RUNNING,
            End,
            LAYOUT_AddChild, gads[GID_PICKFILE] = (struct Gadget *)ButtonObject,
                GA_ID, GID_PICKFILE, GA_RelVerify, TRUE,
                GA_Text, (ULONG)GetString(MSG_PICK),
            End,
            CHILD_WeightedWidth, 0,
        End,
        CHILD_WeightedHeight, 0,
    End;
}

static Object *AdvancedPage(void)
{
    return VLayoutObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, TRUE,

        LAYOUT_AddChild, gads[GID_AUTO] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_AUTO,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_AUTODETECT),
            GA_Selected, pc.cur.autodetect,
        End,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, gads[GID_OFFSCREEN] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_OFFSCREEN,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_OFFSCREEN),
            GA_Selected, pc.cur.offscreen,
        End,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, gads[GID_AGA] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_AGA,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_AGA),
            GA_Selected, pc.cur.aga,
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, gads[GID_DIRECTREAD] = (struct Gadget *)ChooserObject,
            GA_ID, GID_DIRECTREAD,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, (ULONG)&drlist,
            CHOOSER_Selected, pc.cur.directread,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_DIRECTREAD)),

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_CACHE] = (struct Gadget *)IntegerObject,
                GA_ID, GID_CACHE,
                GA_RelVerify, TRUE,
                GA_TabCycle, TRUE,
                INTEGER_Minimum, 32,
                INTEGER_Maximum, 16384,
                INTEGER_Number, pc.cur.cachekb,
                INTEGER_Arrows, TRUE,
            End,
            CHILD_WeightedWidth, 0,
            CHILD_MinWidth, 100,
            LAYOUT_AddChild, gads[GID_CACHEUSED] = (struct Gadget *)ButtonObject,
                GA_ID, GID_CACHEUSED,
                GA_ReadOnly, TRUE,
                /* no key underscore: texts may contain "_" (Fonts/_ttf) */
                GA_Underscore, 0,
                GA_Text, (ULONG)cacheused,
                BUTTON_BevelStyle, BVS_NONE,
                BUTTON_Justification, BCJ_LEFT,
            End,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_CACHE)),

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_FONTMEM] = (struct Gadget *)IntegerObject,
                GA_ID, GID_FONTMEM,
                GA_RelVerify, TRUE,
                GA_TabCycle, TRUE,
                INTEGER_Minimum, 0,
                INTEGER_Maximum, 262144,
                INTEGER_Number, pc.cur.fontmemkb,
                INTEGER_Arrows, TRUE,
            End,
            CHILD_WeightedWidth, 0,
            CHILD_MinWidth, 100,
            LAYOUT_AddChild, gads[GID_FONTMEMUSED] =
                             (struct Gadget *)ButtonObject,
                GA_ID, GID_FONTMEMUSED,
                GA_ReadOnly, TRUE,
                GA_Underscore, 0,
                GA_Text, (ULONG)fontmemused,
                BUTTON_BevelStyle, BVS_NONE,
                BUTTON_Justification, BCJ_LEFT,
            End,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_FONTMEM)),

        LAYOUT_AddChild, gads[GID_CHARSET] = (struct Gadget *)ChooserObject,
            GA_ID, GID_CHARSET,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, (ULONG)&charsetlist,
            CHOOSER_Selected, pc.cur.charset,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_CHARSET)),
        LAYOUT_AddImage, LabelObject,
            LABEL_Text, (ULONG)GetString(MSG_CHARSET_NOTE),
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_FALLBACK] = (struct Gadget *)ButtonObject,
                GA_ID, GID_FALLBACK,
                GA_ReadOnly, TRUE,
                GA_Underscore, 0,       /* paths: FONTS:_ttf/... */
                GA_Text, (ULONG)fallbacktext,
                BUTTON_Justification, BCJ_LEFT,
            End,
            LAYOUT_AddChild, gads[GID_FBPICK] = (struct Gadget *)ButtonObject,
                GA_ID, GID_FBPICK, GA_RelVerify, TRUE,
                GA_Text, (ULONG)GetString(MSG_FALLBACK_PICK),
            End,
            CHILD_WeightedWidth, 0,
            LAYOUT_AddChild, gads[GID_FBNONE] = (struct Gadget *)ButtonObject,
                GA_ID, GID_FBNONE, GA_RelVerify, TRUE,
                GA_Text, (ULONG)GetString(MSG_FALLBACK_OFF),
                GA_Disabled, !pc.cur.fallback[0],
            End,
            CHILD_WeightedWidth, 0,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_FALLBACK)),
        LAYOUT_AddImage, LabelObject,
            LABEL_Text, (ULONG)GetString(MSG_FALLBACK_NOTE),
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, SpaceObject, End,     /* takes the spare height */

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddImage, LabelObject,
                LABEL_Text, (ULONG)GetString(MSG_MANAGER_NOTE),
            End,
            LAYOUT_AddChild, SpaceObject, End,
            LAYOUT_AddChild, gads[GID_MANAGER] = (struct Gadget *)ButtonObject,
                GA_ID, GID_MANAGER, GA_RelVerify, TRUE,
                GA_Text, (ULONG)GetString(MSG_DIAG_MANAGER),
            End,
            CHILD_WeightedWidth, 0,
        End,
        CHILD_WeightedHeight, 0,
    End;
}

static LONG HintIndex(UBYTE hinting)
{
    LONG i;

    for (i = 0; i < 4; i++)
        if (hint_order[i] == hinting)
            return i;
    return 0;
}

/*
 * The font installer, SYS:System/AATextManager; it runs on its own
 * (asynchronously).
 */
static void StartManager(void)
{
    static const char path[] = "SYS:System/AATextManager";
    char msg[sizeof(statustext)];
    BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    BPTR in = 0, out = 0;

    /* an asynchronous SystemTags() succeeds even when the program is
       missing, so look first */
    if (lock)
    {
        UnLock(lock);
        in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
        out = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    }
    if (in && out &&
        SystemTags((CONST_STRPTR)path, SYS_Input, in, SYS_Output, out,
                   SYS_Asynch, TRUE, NP_StackSize, 16384, TAG_DONE) == 0)
        return;             /* the new process closes in and out */
    if (in)
        Close(in);
    if (out)
        Close(out);
    snprintf(msg, sizeof(msg), GetString(MSG_DIAG_NOMANAGER), path);
    SetStatus(msg);
}

static Object *AppearancePage(void)
{
    LONG previewh = (previewfont ? previewfont->tf_YSize : 8) * 2 + 16;

    return VLayoutObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, TRUE,

        LAYOUT_AddChild, HLayoutObject,
            LAYOUT_AddChild, gads[GID_GAMMA] = (struct Gadget *)SliderObject,
                GA_ID, GID_GAMMA,
                GA_RelVerify, TRUE,
                SLIDER_Min, 50 / GAMMA_STEP,
                SLIDER_Max, 400 / GAMMA_STEP,
                SLIDER_Level, GammaLevel(pc.cur.gamma100),
                SLIDER_Orientation, SLIDER_HORIZONTAL,
            End,
            LAYOUT_AddChild, gads[GID_GAMMAVAL] = (struct Gadget *)ButtonObject,
                GA_ID, GID_GAMMAVAL,
                GA_ReadOnly, TRUE,
                GA_Underscore, 0,
                GA_Text, (ULONG)gammatext,
                BUTTON_BevelStyle, BVS_NONE,
            End,
            CHILD_WeightedWidth, 0,
            CHILD_MinWidth, 48,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_GAMMA)),

        LAYOUT_AddChild, gads[GID_ANTIALIAS] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_ANTIALIAS,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_ANTIALIAS),
            GA_Selected, pc.cur.antialias,
        End,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, gads[GID_REALSTYLES] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_REALSTYLES,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_REALSTYLES),
            GA_Selected, pc.cur.realstyles,
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, gads[GID_SUBPIXEL] = (struct Gadget *)ChooserObject,
            GA_ID, GID_SUBPIXEL,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, (ULONG)&subpixlist,
            CHOOSER_Selected, pc.cur.subpixel,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_SUBPIXEL)),

        LAYOUT_AddChild, gads[GID_LCDFILTER] = (struct Gadget *)ChooserObject,
            GA_ID, GID_LCDFILTER,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, (ULONG)&lcdflist,
            CHOOSER_Selected, pc.cur.lcdfilter,
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_LCDFILTER)),

        LAYOUT_AddChild, gads[GID_HINTING] = (struct Gadget *)ChooserObject,
            GA_ID, GID_HINTING,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, (ULONG)&hintlist,
            CHOOSER_Selected, HintIndex(pc.cur.hinting),
        End,
        CHILD_WeightedHeight, 0,
        Label(GetString(MSG_HINTING)),

        LAYOUT_AddChild, gads[GID_REAL] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_REAL,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_REAL),
            GA_Selected, pc.cur.autoreal,
        End,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, gads[GID_KERNING] = (struct Gadget *)CheckBoxObject,
            GA_ID, GID_KERNING,
            GA_RelVerify, TRUE,
            GA_Text, (ULONG)GetString(MSG_KERNING),
            GA_Selected, pc.cur.kerning,
        End,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddImage, LabelObject,
            LABEL_Text, (ULONG)GetString(MSG_REAL_NOTE),
        End,
        CHILD_WeightedHeight, 0,

        LAYOUT_AddChild, VLayoutObject,
            LAYOUT_BevelStyle, BVS_GROUP,
            LAYOUT_Label, (ULONG)GetString(MSG_PREVIEW),
            LAYOUT_AddChild, gads[GID_PREVIEW] = (struct Gadget *)SpaceObject,
                GA_ID, GID_PREVIEW,
                SPACE_MinHeight, previewh,
                SPACE_MinWidth, 360,
                SPACE_RenderHook, (ULONG)&previewhook,
            End,
            LAYOUT_AddChild, gads[GID_FONTINFO] = (struct Gadget *)ButtonObject,
                GA_ID, GID_FONTINFO,
                GA_ReadOnly, TRUE,
                GA_Underscore, 0,
                GA_Text, (ULONG)fontinfo,
                BUTTON_BevelStyle, BVS_NONE,
                BUTTON_Justification, BCJ_LEFT,
            End,
            CHILD_WeightedHeight, 0,
        End,
    End;
}

enum
{
    MENU_OPEN = 1, MENU_SAVEAS, MENU_QUIT, MENU_DEFAULTS, MENU_LASTSAVED,
    MENU_RESTORE, MENU_ABOUT, MENU_HELP, MENU_SLOWCPU
};

/* The standard Prefs menus; labels are filled in by OpenWin(). */
static struct NewMenu menu[] =
{
    { NM_TITLE, NULL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, "O",  0, 0, (APTR)MENU_OPEN },
    { NM_ITEM,  NULL, "A",  0, 0, (APTR)MENU_SAVEAS },
    { NM_ITEM,  NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, "?",  0, 0, (APTR)MENU_ABOUT },
    { NM_ITEM,  NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, "Q",  0, 0, (APTR)MENU_QUIT },
    { NM_TITLE, NULL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, "D",  0, 0, (APTR)MENU_DEFAULTS },
    { NM_ITEM,  NULL, "L",  0, 0, (APTR)MENU_LASTSAVED },
    { NM_ITEM,  NULL, "R",  0, 0, (APTR)MENU_RESTORE },
    { NM_ITEM,  NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, NULL, 0, 0, (APTR)MENU_SLOWCPU },
    { NM_TITLE, NULL, NULL, 0, 0, NULL },
    { NM_ITEM,  NULL, "H",  0, 0, (APTR)MENU_HELP },
    { NM_END,   NULL, NULL, 0, 0, NULL }
};

static void LocalizeMenu(void)
{
    static const LONG labels[] =
    {
        MSG_MENU_PROJECT, MSG_MENU_OPEN, MSG_MENU_SAVEAS, 0,
        MSG_MENU_ABOUT, 0, MSG_MENU_QUIT,
        MSG_MENU_EDIT, MSG_MENU_DEFAULTS, MSG_MENU_LASTSAVED,
        MSG_MENU_RESTORE, 0, MSG_MENU_SLOWCPU,
        MSG_MENU_SETTINGS, MSG_MENU_HELP
    };
    ULONG i;

    for (i = 0; i < sizeof(labels) / sizeof(labels[0]); i++)
        if (labels[i])
            menu[i].nm_Label = (CONST_STRPTR)GetString(labels[i]);
}

static BOOL OpenWin(struct Screen *scr)
{
    LONG i;

    LocalizeMenu();
    ShowFallback();             /* no window yet: only fills the text */
    AddTab(&tablist, MSG_TAB_APPEARANCE, 0);
    AddTab(&tablist, MSG_TAB_PROGRAMS, 1);
    AddTab(&tablist, MSG_TAB_ADVANCED, 2);
    AddTab(&tablist, MSG_TAB_MAPPINGS, 3);
    AddChoice(&subpixlist, MSG_SP_OFF);
    AddChoice(&subpixlist, MSG_SP_RGB);
    AddChoice(&subpixlist, MSG_SP_BGR);
    AddChoice(&lcdflist, MSG_LF_LIGHT);
    AddChoice(&lcdflist, MSG_LF_DEFAULT);
    AddChoice(&lcdflist, MSG_LF_NONE);
    AddChoice(&drlist, MSG_DR_AUTO);
    AddChoice(&drlist, MSG_DR_ON);
    AddChoice(&drlist, MSG_DR_OFF);
    AddChoice(&hintlist, MSG_HINT_NORMAL);
    AddChoice(&hintlist, MSG_HINT_LIGHT);
    AddChoice(&hintlist, MSG_HINT_NONE);
    AddChoice(&hintlist, MSG_HINT_FULL);
    aa_LoadCharsetFiles();          /* LIBS:Charsets too */
    for (i = 0; i < aa_NumCharsets; i++)
    {
        struct Node *n = AllocChooserNode(CNA_Text, (ULONG)CharsetLabel(i),
                                          TAG_DONE);
        if (n)
            AddTail(&charsetlist, n);
    }
    ShowBlacklist();
    FillRunning();

    previewhook.h_Entry = (HOOKFUNC)(APTR)HookEntry;
    previewhook.h_SubEntry = (HOOKFUNC)(APTR)PreviewRender;
    mappreviewhook.h_Entry = (HOOKFUNC)(APTR)HookEntry;
    mappreviewhook.h_SubEntry = (HOOKFUNC)(APTR)MapPreviewRender;
    ShowMappings(-1);

    winobj = WindowObject,
        WA_Title, (ULONG)GetString(MSG_WINDOW_TITLE),
        WA_ScreenTitle, (ULONG)GetString(MSG_WINDOW_TITLE),
        WA_PubScreen, (ULONG)scr,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_Activate, TRUE,
        /* simple refresh whatever ReAction prefs say: with smart refresh
           the pages were drawn wrong until the window was resized */
        WA_SimpleRefresh, TRUE,
        WA_SmartRefresh, FALSE,
        WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_VANILLAKEY |
                  IDCMP_MENUPICK | IDCMP_REFRESHWINDOW,
        WINDOW_NewMenu, (ULONG)menu,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_ParentGroup, VLayoutObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, TRUE,

            LAYOUT_AddChild, gads[GID_TABS] = (struct Gadget *)ClickTabObject,
                GA_ID, GID_TABS,
                GA_RelVerify, TRUE,
                CLICKTAB_Labels, (ULONG)&tablist,
                CLICKTAB_Current, 0,
                CLICKTAB_PageGroup, pages = PageObject,
                    PAGE_Add, AppearancePage(),
                    PAGE_Add, ProgramsPage(),
                    PAGE_Add, AdvancedPage(),
                    PAGE_Add, MappingsPage(),
                End,
            End,

            LAYOUT_AddChild, gads[GID_STATUS] = (struct Gadget *)ButtonObject,
                GA_ID, GID_STATUS,
                GA_ReadOnly, TRUE,
                GA_Underscore, 0,
                GA_Text, (ULONG)statustext,
                BUTTON_BevelStyle, BVS_NONE,
                BUTTON_Justification, BCJ_LEFT,
            End,
            CHILD_WeightedHeight, 0,

            LAYOUT_AddChild, HLayoutObject,
                LAYOUT_EvenSize, TRUE,
                LAYOUT_AddChild, gads[GID_SAVE] = (struct Gadget *)ButtonObject,
                    GA_ID, GID_SAVE, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_SAVE),
                End,
                LAYOUT_AddChild, gads[GID_USE] = (struct Gadget *)ButtonObject,
                    GA_ID, GID_USE, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_USE),
                End,
                LAYOUT_AddChild, gads[GID_CANCEL] = (struct Gadget *)ButtonObject,
                    GA_ID, GID_CANCEL, GA_RelVerify, TRUE,
                    GA_Text, (ULONG)GetString(MSG_CANCEL),
                End,
            End,
            CHILD_WeightedHeight, 0,
        End,
    End;

    if (!winobj)
        return FALSE;
    win = (struct Window *)DoMethod(winobj, WM_OPEN, NULL);
    return win != NULL;
}

/* ------------------------------------------------------------------ */

/* A button or its key; TRUE when the window is to close. */
static BOOL Action(ULONG id)
{
    switch (id)
    {
        case GID_GAMMA:
        case GID_HINTING:
            LiveApply();
            break;

        case GID_REAL:
        case GID_KERNING:
            ReadGadgets();
            break;

        case GID_AUTO:
        case GID_OFFSCREEN:
        case GID_AGA:
        case GID_ANTIALIAS:
        case GID_REALSTYLES:
        case GID_SUBPIXEL:
        case GID_LCDFILTER:
        case GID_DIRECTREAD:
        case GID_CACHE:
        case GID_FONTMEM:
        case GID_CHARSET:
            LiveApply();
            break;

        case GID_TABS:
        {
            ULONG page = 0;

            GetAttr(CLICKTAB_Current, (Object *)gads[GID_TABS], &page);
            if (page == 1)
                FillRunning();
            else if (page == 2)
                UpdateCacheUsed();
            else if (page == 3)
                MapPreview();
            break;
        }

        case GID_MAPLIST:
            MapSelectionChanged();
            break;

        case GID_MAPADD:
            EditMapping(-1);
            break;

        case GID_MAPCHANGE:
            if (MapSelected() >= 0)
                EditMapping(MapSelected());
            break;

        case GID_MAPREMOVE:
            RemoveMapping();
            break;

        case GID_MAPPX:
            MapPixelSize();
            break;

        case GID_ADD:
        {
            STRPTR text = NULL;

            GetAttr(STRINGA_TextVal, (Object *)gads[GID_PROGNAME],
                    (ULONG *)&text);
            if (text)
                AddProgram((const char *)text);
            break;
        }

        case GID_MANAGER:
            StartManager();
            break;

        case GID_PICKFILE:
            PickProgram();
            break;

        case GID_FBPICK:
            PickFallback();
            break;

        case GID_FBNONE:
            pc.cur.fallback[0] = 0;
            ShowFallback();
            LiveApply();
            break;

        case GID_REMOVE:
            RemoveProgram();
            break;

        case GID_RUNNING:
        {
            ULONG sel = ~0UL;

            GetAttr(CHOOSER_Selected, (Object *)gads[GID_RUNNING], &sel);
            if ((LONG)sel >= 0 && (LONG)sel < pc.numrunning)
                AddProgram(pc.runnames[sel]);
            break;
        }

        case GID_USE:
            ReadGadgets();
            if (WritePrefsFile(ENV_PREFS, ENV_PREFS) && WriteCodePage(FALSE))
            {
                Send(AACMD_RELOAD, NULL);
                return TRUE;
            }
            break;

        case GID_SAVE:
            ReadGadgets();
            /* ENVARC: keeps its own comments and mappings */
            if (WritePrefsFile(ENVARC_PREFS, ENVARC_PREFS) &&
                WritePrefsFile(ENV_PREFS, ENVARC_PREFS) &&
                WriteCodePage(TRUE))
            {
                Send(AACMD_RELOAD, NULL);
                return TRUE;
            }
            break;

        case GID_CANCEL:
            if (pc.tested)
                Send(AACMD_APPLY, &pc.before);
            return TRUE;
    }
    return FALSE;
}

/* Show cur in every gadget and let AAText use it. */
static void ShowPrefs(void)
{
    SetGad(GID_GAMMA, SLIDER_Level, GammaLevel(pc.cur.gamma100));
    SetGad(GID_HINTING, CHOOSER_Selected, HintIndex(pc.cur.hinting));
    SetGad(GID_REAL, GA_Selected, pc.cur.autoreal);
    SetGad(GID_KERNING, GA_Selected, pc.cur.kerning);
    SetGad(GID_AUTO, GA_Selected, pc.cur.autodetect);
    SetGad(GID_OFFSCREEN, GA_Selected, pc.cur.offscreen);
    SetGad(GID_AGA, GA_Selected, pc.cur.aga);
    SetGad(GID_ANTIALIAS, GA_Selected, pc.cur.antialias);
    SetGad(GID_REALSTYLES, GA_Selected, pc.cur.realstyles);
    SetGad(GID_SUBPIXEL, CHOOSER_Selected, pc.cur.subpixel);
    SetGad(GID_LCDFILTER, CHOOSER_Selected, pc.cur.lcdfilter);
    SetGad(GID_DIRECTREAD, CHOOSER_Selected, pc.cur.directread);
    SetGad(GID_CACHE, INTEGER_Number, pc.cur.cachekb);
    SetGad(GID_FONTMEM, INTEGER_Number, pc.cur.fontmemkb);
    SetGad(GID_CHARSET, CHOOSER_Selected, pc.cur.charset);
    ShowFallback();
    ShowBlacklist();
    ShowMappings(-1);
    LiveApply();
}

/* Read a prefs file into the window. */
static void LoadPrefs(const char *path)
{
    static struct AAPrefs p;    /* ~6.5 KB: not on the stack */

    if (aa_ReadPrefs(&p, path, FALSE))
    {
        CopyMem(&p, &pc.cur, sizeof(pc.cur));
        ShowPrefs();
    }
    else
    {
        char msg[160];

        snprintf(msg, sizeof(msg), GetString(MSG_READ_ERROR), path);
        SetStatus(msg);
    }
}

/* ASL requester for Open / Save As; TRUE with the full path in buf. */
static BOOL AskFile(LONG title, BOOL save, char *buf, LONG len)
{
    struct FileRequester *fr;
    const char *drawer = "SYS:Prefs/Presets";
    BPTR lock = Lock((CONST_STRPTR)drawer, ACCESS_READ);
    BOOL ok = FALSE;

    if (lock)
        UnLock(lock);
    else
        drawer = "SYS:";
    fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_Window, (ULONG)win,
                             ASLFR_TitleText, (ULONG)GetString(title),
                             ASLFR_InitialDrawer, (ULONG)drawer,
                             ASLFR_InitialFile, (ULONG)"AAText.prefs",
                             ASLFR_DoSaveMode, save,
                             ASLFR_RejectIcons, TRUE,
                             ASLFR_SleepWindow, TRUE,
                             TAG_DONE);
    if (!fr)
        return FALSE;
    if (AslRequest(fr, NULL) && fr->fr_File && fr->fr_File[0])
    {
        snprintf(buf, len, "%s", fr->fr_Drawer ? (char *)fr->fr_Drawer : "");
        ok = AddPart((STRPTR)buf, fr->fr_File, len);
    }
    FreeAslRequest(fr);
    return ok;
}

/* Program, version, author, licences */
static void ShowAbout(void)
{
    struct EasyStruct es;
    ULONG arg = (ULONG)(version + 6);       /* after "$VER: " */

    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)GetString(MSG_WINDOW_TITLE);
    es.es_TextFormat = (UBYTE *)GetString(MSG_ABOUT_TEXT);
    es.es_GadgetFormat = (UBYTE *)GetString(MSG_OK);
    EasyRequestArgs(win, &es, NULL, &arg);
}

/* The documentation in the window's language */
static void ShowHelp(void)
{
    const char *path = gh_HelpFile(StringsLanguage());
    struct EasyStruct es;
    ULONG arg = (ULONG)path;

    if (gh_ShowFile(path))
        return;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)GetString(MSG_WINDOW_TITLE);
    es.es_TextFormat = (UBYTE *)GetString(MSG_HELP_NOFILE);
    es.es_GadgetFormat = (UBYTE *)GetString(MSG_OK);
    EasyRequestArgs(win, &es, NULL, &arg);
}

/* A menu item; TRUE when the window is to close. */
static BOOL MenuAction(ULONG id)
{
    static char path[AA_PATH_LEN];

    switch (id)
    {
        case MENU_OPEN:
            if (AskFile(MSG_OPEN_TITLE, FALSE, path, sizeof(path)))
                LoadPrefs(path);
            break;

        case MENU_SAVEAS:
            ReadGadgets();
            /* comments and font mappings come from the file in use */
            if (AskFile(MSG_SAVEAS_TITLE, TRUE, path, sizeof(path)))
                WritePrefsFile(path, ENV_PREFS);
            break;

        case MENU_QUIT:
            return Action(GID_CANCEL);

        case MENU_DEFAULTS:
            aa_DefaultPrefs(&pc.cur);
            ShowPrefs();
            break;

        case MENU_SLOWCPU:
            aa_SlowCPUPrefs(&pc.cur);
            ShowPrefs();
            break;

        case MENU_LASTSAVED:
            LoadPrefs(ENVARC_PREFS);
            break;

        case MENU_RESTORE:
            CopyMem(&pc.orig, &pc.cur, sizeof(pc.cur));
            ShowPrefs();
            break;

        case MENU_ABOUT:
            ShowAbout();
            break;

        case MENU_HELP:
            ShowHelp();
            break;
    }
    return FALSE;
}

int main(int argc, char **argv)
{
    char language[AA_NAME_LEN] = "", pubname[MAXPUBSCREENNAME + 1] = "";
    struct Screen *scr = NULL;
    ULONG sigmask = 0, keys[3];
    BOOL done = FALSE;
    int rc = RETURN_FAIL;

    NewList(&tablist);      /* FreeLists() must work on every path */
    NewList(&hintlist);
    NewList(&subpixlist);
    NewList(&lcdflist);
    NewList(&drlist);
    NewList(&blacklb);
    NewList(&runlist);
    NewList(&charsetlist);

    if (argc)
    {
        LONG args[2] = { 0, 0 };
        struct RDArgs *rda = ReadArgs((CONST_STRPTR)"LANGUAGE/K,PUBSCREEN/K",
                                      args, NULL);

        if (rda)
        {
            if (args[0])
                strncpy(language, (const char *)args[0], sizeof(language) - 1);
            if (args[1])
                strncpy(pubname, (const char *)args[1], sizeof(pubname) - 1);
            FreeArgs(rda);
        }
    }

    if (!OpenLibs())
        goto out;
    FreeType2Base = OpenLibrary((CONST_STRPTR)"freetype2.library", 2);
    InitStrings(language[0] ? language : NULL);

    pc_Init();
    UpdateGammaText();
    QueryAAText();
    UpdateCacheUsed();

    /* the named screen, else the default one (as Prefs programs do) */
    if (pubname[0])
        scr = LockPubScreen((CONST_STRPTR)pubname);
    if (!scr)
        scr = LockPubScreen(NULL);
    if (!scr)
        goto out;
    previewfont = OpenDiskFont(scr->Font);
    MakeFontInfo(scr->Font);

    if (!OpenWin(scr))
        goto out;
    UnlockPubScreen(NULL, scr);
    scr = NULL;

    GetAttr(WINDOW_SigMask, winobj, &sigmask);
    keys[0] = ShortcutKey(MSG_SAVE);
    keys[1] = ShortcutKey(MSG_USE);
    keys[2] = ShortcutKey(MSG_CANCEL);
    while (!done)
    {
        ULONG sigs = Wait(sigmask | SIGBREAKF_CTRL_C);
        ULONG result;
        UWORD code;

        if (sigs & SIGBREAKF_CTRL_C)
            break;
        while ((result = DoMethod(winobj, WM_HANDLEINPUT, &code)) !=
               WMHI_LASTMSG)
        {
            ULONG key;

            switch (result & WMHI_CLASSMASK)
            {
                case WMHI_CLOSEWINDOW:
                    done |= Action(GID_CANCEL);
                    break;

                case WMHI_GADGETUP:
                    done |= Action(result & WMHI_GADGETMASK);
                    break;

                case WMHI_MENUPICK:
                {
                    UWORD mc = result & WMHI_MENUMASK;

                    while (mc != MENUNULL && !done)
                    {
                        struct MenuItem *item = ItemAddress(win->MenuStrip,
                                                            mc);
                        if (!item)
                            break;
                        done |= MenuAction((ULONG)GTMENUITEM_USERDATA(item));
                        mc = item->NextSelect;
                    }
                    break;
                }

                case WMHI_VANILLAKEY:
                    key = ToLower(result & WMHI_KEYMASK);
                    if (key == 0x1b)        /* Esc */
                        done |= Action(GID_CANCEL);
                    else if (key && key == keys[0])
                        done |= Action(GID_SAVE);
                    else if (key && key == keys[1])
                        done |= Action(GID_USE);
                    else if (key && key == keys[2])
                        done |= Action(GID_CANCEL);
                    break;
            }
        }
    }
    rc = RETURN_OK;

out:
    if (winobj)
        DisposeObject(winobj);
    FreeLists();
    if (pvready)
        pv_Cleanup();
    if (FreeType2Base)
        CloseLibrary(FreeType2Base);
    FreeType2Base = NULL;
    if (previewfont)
        CloseFont(previewfont);
    if (scr)
        UnlockPubScreen(NULL, scr);
    FreeStrings();
    CloseLibs();
    return rc;
}
