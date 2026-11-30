/*
 * ft2pngemoji - a window full of PNG colour emoji (CBDT/CBLC or sbix
 * fonts, e.g. Noto Color Emoji or OpenMoji), drawn with freetype2.library.
 *
 *   ft2pngemoji [FONT <file>] [SIZE <pixels>] [LIB <name>]
 *
 * Bitmap colour fonts hold every emoji as a PNG picture in a few fixed
 * sizes ("strikes"), which FreeType does not scale. This program picks
 * the smallest strike at least as big as the wanted size (else the
 * biggest), decodes each emoji with FT_LOAD_COLOR and scales it down
 * itself with a box filter, the way any program has to.
 *
 * Shows the emoji page by page on an RTG screen (15 bit or more); the
 * status line says how long the page took. Click an emoji to see its
 * Unicode value. Keys: cursor left/right or Backspace/Space turn the
 * pages, Esc quits. Without FONT it looks for NotoColorEmoji.ttf, then
 * OpenMoji-color-cbdt.ttf next to the program, in ../Fonts (as in the
 * archive) and in FONTS: and FONTS:_ttf.
 *
 * Build (gcc, from the Developer drawer of the archive):
 *   m68k-amigaos-gcc -m68020 -O2 -noixemul -Iinclude -o ft2pngemoji Examples/ft2pngemoji.c
 * Needs freetype2.library 2.15.0.1 or newer (PNG support).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/timer.h>
#include <proto/freetype2.h>

#include <stdio.h>
#include <string.h>

/* FreeType and libpng need more stack than a Shell gives by default */
unsigned long __stack = 65536;

/* cybergraphics.library: the two calls this program uses */
#define RECTFMT_RGBA 1UL

ULONG cgx_ReadPixelArray(struct Library *base, APTR dst, ULONG dstx,
                         ULONG dsty, ULONG dstmod, struct RastPort *rp,
                         ULONG srcx, ULONG srcy, ULONG width, ULONG height,
                         ULONG fmt);
ULONG cgx_WritePixelArray(struct Library *base, APTR src, ULONG srcx,
                          ULONG srcy, ULONG srcmod, struct RastPort *rp,
                          ULONG dstx, ULONG dsty, ULONG width, ULONG height,
                          ULONG fmt);

/* stack arguments (C order, base first) -> A0 D0 D1 D2 A1 D3 D4 D5 D6 D7;
   ReadPixelArray is at LVO -120, WritePixelArray at -126 */
__asm__(
    "        .text\n"
    "        .even\n"
    "        .globl  _cgx_ReadPixelArray\n"
    "_cgx_ReadPixelArray:\n"
    "        movem.l %d2-%d7/%a6,-(%sp)\n"
    "        move.l  32(%sp),%a6\n"
    "        move.l  36(%sp),%a0\n"
    "        movem.l 40(%sp),%d0-%d2\n"
    "        move.l  52(%sp),%a1\n"
    "        movem.l 56(%sp),%d3-%d7\n"
    "        jsr     -120(%a6)\n"
    "        movem.l (%sp)+,%d2-%d7/%a6\n"
    "        rts\n"
    "        .globl  _cgx_WritePixelArray\n"
    "_cgx_WritePixelArray:\n"
    "        movem.l %d2-%d7/%a6,-(%sp)\n"
    "        move.l  32(%sp),%a6\n"
    "        move.l  36(%sp),%a0\n"
    "        movem.l 40(%sp),%d0-%d2\n"
    "        move.l  52(%sp),%a1\n"
    "        movem.l 56(%sp),%d3-%d7\n"
    "        jsr     -126(%a6)\n"
    "        movem.l (%sp)+,%d2-%d7/%a6\n"
    "        rts\n");

struct Library *FreeType2Base;
struct Library *CyberGfxBase;
struct Library *GadToolsBase;
struct Device *TimerBase;

static const char Template[] = "FONT/K,SIZE/K/N,LIB/K";
enum { A_FONT, A_SIZE, A_LIB, A_COUNT };

static const char *const FontPaths[] =
{
    "PROGDIR:NotoColorEmoji.ttf",
    "PROGDIR:/Fonts/NotoColorEmoji.ttf",
    "FONTS:NotoColorEmoji.ttf",
    "FONTS:_ttf/NotoColorEmoji.ttf",
    "PROGDIR:OpenMoji-color-cbdt.ttf",
    "PROGDIR:/Fonts/OpenMoji-color-cbdt.ttf",
    "FONTS:OpenMoji-color-cbdt.ttf",
    "FONTS:_ttf/OpenMoji-color-cbdt.ttf",
    NULL
};

static STRPTR SizeLabels[] =
{
    (STRPTR)"16 px", (STRPTR)"24 px", (STRPTR)"32 px", (STRPTR)"48 px",
    (STRPTR)"64 px", NULL
};
static const LONG Sizes[] = { 16, 24, 32, 48, 64 };
#define NUM_SIZES 5

enum { GID_PREV = 1, GID_NEXT, GID_SIZE, GID_STATUS };

struct EmojiView
{
    struct Window *win;
    FT_Face face;
    ULONG *codes;           /* characters with a glyph, Unicode values */
    UWORD *glyphs;          /* and their glyph indexes */
    LONG count;             /* number of them */
    LONG size;              /* wanted pixel size */
    LONG strike;            /* selected strike, its ppem */
    LONG ppem;
    LONG first;             /* index of the first emoji on the page */
    LONG top;               /* first pixel row below the gadgets */
    LONG cols, rows, cell;  /* grid of the page */
    BOOL rtg;               /* the screen is RTG, 15 bit or more */
    struct Gadget *status;
    UBYTE *scaled;          /* scaled glyph, BGRA */
    ULONG freq;             /* E-clock ticks a second */
    char text[96];
};

static ULONG Ticks(void)
{
    struct EClockVal e;

    ReadEClock(&e);
    return e.ev_lo;
}

/*
 * Box filter: premultiplied BGRA src (sw x sh, pitch) to dst (dw x dh,
 * 4 bytes a pixel). Each target pixel averages the source pixels it
 * covers; enlarging repeats pixels.
 */
static void Scale(const UBYTE *src, LONG sw, LONG sh, LONG pitch,
                  UBYTE *dst, LONG dw, LONG dh)
{
    LONG x, y, sx, sy;

    for (y = 0; y < dh; y++)
    {
        LONG y0 = y * sh / dh, y1 = (y + 1) * sh / dh;

        if (y1 <= y0)
            y1 = y0 + 1;
        for (x = 0; x < dw; x++)
        {
            LONG x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            ULONG b = 0, g = 0, r = 0, a = 0, n;

            if (x1 <= x0)
                x1 = x0 + 1;
            n = (x1 - x0) * (y1 - y0);
            for (sy = y0; sy < y1; sy++)
            {
                const UBYTE *p = src + sy * pitch + x0 * 4;

                for (sx = x0; sx < x1; sx++, p += 4)
                {
                    b += p[0];
                    g += p[1];
                    r += p[2];
                    a += p[3];
                }
            }
            dst[0] = b / n;
            dst[1] = g / n;
            dst[2] = r / n;
            dst[3] = a / n;
            dst += 4;
        }
    }
}

/* Blends premultiplied BGRA (w x h) at x, y (window coordinates), clipped
   to the grid area: out = src + dst * (255 - a) / 255. */
static void Blend(struct EmojiView *v, const UBYTE *src, LONG w, LONG h,
                  LONG x, LONG y)
{
    struct Window *win = v->win;
    LONG sw = w, i, j, sx = 0, sy = 0;
    LONG minx = win->BorderLeft, miny = v->top;
    LONG maxx = win->Width - win->BorderRight;
    LONG maxy = win->Height - win->BorderBottom;
    UBYTE *buf;

    if (x < minx)
        sx = minx - x;
    if (y < miny)
        sy = miny - y;
    if (x + w > maxx)
        w = maxx - x;
    if (y + h > maxy)
        h = maxy - y;
    if (w - sx <= 0 || h - sy <= 0)
        return;
    buf = AllocVec(w * h * 4, MEMF_ANY);
    if (!buf)
        return;
    cgx_ReadPixelArray(CyberGfxBase, buf, sx, sy, w * 4, win->RPort,
                       x + sx, y + sy, w - sx, h - sy, RECTFMT_RGBA);
    for (j = sy; j < h; j++)
    {
        const UBYTE *s = src + (j * sw + sx) * 4;
        UBYTE *d = buf + (j * w + sx) * 4;

        for (i = sx; i < w; i++, s += 4, d += 4)
        {
            ULONG a = s[3];

            d[0] = s[2] + d[0] * (255 - a) / 255;
            d[1] = s[1] + d[1] * (255 - a) / 255;
            d[2] = s[0] + d[2] * (255 - a) / 255;
        }
    }
    cgx_WritePixelArray(CyberGfxBase, buf, sx, sy, w * 4, win->RPort,
                        x + sx, y + sy, w - sx, h - sy, RECTFMT_RGBA);
    FreeVec(buf);
}

static void SetStatus(struct EmojiView *v, const char *text)
{
    strncpy(v->text, text, sizeof(v->text) - 1);
    v->text[sizeof(v->text) - 1] = 0;
    GT_SetGadgetAttrs(v->status, v->win, NULL, GTTX_Text, (ULONG)v->text,
                      TAG_DONE);
}

static LONG PerPage(const struct EmojiView *v)
{
    return v->cols * v->rows;
}

/* the smallest strike with at least size ppem, else the biggest */
static void SelectStrike(struct EmojiView *v)
{
    FT_Face f = v->face;
    LONG i, best = -1, bestppem = 0, big = 0, bigppem = 0;

    for (i = 0; i < f->num_fixed_sizes; i++)
    {
        LONG ppem = (f->available_sizes[i].y_ppem + 32) >> 6;

        if (ppem >= v->size && (best < 0 || ppem < bestppem))
        {
            best = i;
            bestppem = ppem;
        }
        if (ppem > bigppem)
        {
            big = i;
            bigppem = ppem;
        }
    }
    if (best < 0)
    {
        best = big;
        bestppem = bigppem;
    }
    v->strike = best;
    v->ppem = bestppem ? bestppem : v->size;
    if (f->num_fixed_sizes > 0)
        FT_Select_Size(f, best);
}

/* the grid for the window's size; keeps the first emoji on the page */
static void Layout(struct EmojiView *v)
{
    struct Window *win = v->win;
    LONG w = win->Width - win->BorderLeft - win->BorderRight;
    LONG h = win->Height - win->BorderBottom - v->top;

    v->cell = v->size + v->size / 3;
    v->cols = w / v->cell;
    v->rows = h / v->cell;
    if (v->cols < 1)
        v->cols = 1;
    if (v->rows < 1)
        v->rows = 1;
    v->first -= v->first % PerPage(v);
}

static void DrawPage(struct EmojiView *v)
{
    struct Window *win = v->win;
    struct RastPort *rp = win->RPort;
    LONG i, n = PerPage(v), drawn = 0, pp, pages;
    LONG x0 = win->BorderLeft, y0 = v->top;
    ULONG t0, tdec = 0, tall;
    char s[96];

    SetAPen(rp, 0);
    RectFill(rp, x0, y0, win->Width - win->BorderRight - 1,
             win->Height - win->BorderBottom - 1);
    if (!v->rtg)
    {
        SetStatus(v, "Needs an RTG screen (15 bit or more)");
        return;
    }
    if (!v->count)
    {
        SetStatus(v, "No emoji in this font");
        return;
    }
    t0 = Ticks();
    for (i = 0; i < n && v->first + i < v->count; i++)
    {
        LONG cx = x0 + (i % v->cols) * v->cell;
        LONG cy = y0 + (i / v->cols) * v->cell;
        FT_GlyphSlot slot = v->face->glyph;
        FT_Bitmap *bm = &slot->bitmap;
        LONG dw, dh;
        ULONG t = Ticks();

        if (FT_Load_Glyph(v->face, v->glyphs[v->first + i], FT_LOAD_COLOR))
            continue;
        tdec += Ticks() - t;
        if (bm->pixel_mode != FT_PIXEL_MODE_BGRA || !bm->width || !bm->rows)
            continue;
        /* the strike's ppem becomes the wanted size */
        dw = (bm->width * v->size + v->ppem / 2) / v->ppem;
        dh = (bm->rows * v->size + v->ppem / 2) / v->ppem;
        if (dw < 1 || dh < 1 || dw > 4 * v->size || dh > 4 * v->size)
            continue;
        Scale(bm->buffer, bm->width, bm->rows, bm->pitch, v->scaled, dw, dh);
        Blend(v, v->scaled, dw, dh, cx + (v->cell - dw) / 2,
              cy + (v->cell - dh) / 2);
        drawn++;
    }
    tall = Ticks() - t0;

    pp = PerPage(v);
    pages = (v->count + pp - 1) / pp;
    sprintf(s, "Page %ld/%ld, %ld emoji: %lu ms (decode %lu ms)",
            (long)(v->first / pp + 1), (long)pages, (long)drawn,
            (unsigned long)(tall / (v->freq / 1000)),
            (unsigned long)(tdec / (v->freq / 1000)));
    SetStatus(v, s);
}

static void Click(struct EmojiView *v, LONG mx, LONG my)
{
    LONG col, row, i;
    char s[96];

    if (!v->count || mx < v->win->BorderLeft || my < v->top)
        return;
    col = (mx - v->win->BorderLeft) / v->cell;
    row = (my - v->top) / v->cell;
    if (col >= v->cols || row >= v->rows)
        return;
    i = v->first + row * v->cols + col;
    if (i >= v->count)
        return;
    sprintf(s, "U+%04lX  glyph %u  (%ld of %ld), strike %ld ppem",
            (unsigned long)v->codes[i], v->glyphs[i], (long)i + 1,
            (long)v->count, (long)v->ppem);
    SetStatus(v, s);
}

static void Turn(struct EmojiView *v, LONG pages)
{
    LONG first = v->first + pages * PerPage(v);

    if (first < 0 || first >= v->count)
        return;
    v->first = first;
    DrawPage(v);
}

/* characters that are not pictures of their own: joiners, variation
   selectors, the keycap mark, tag characters */
static BOOL Invisible(FT_ULong c)
{
    return (c >= 0x200B && c <= 0x200F) || c == 0x20E3 ||
           (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0000 && c <= 0xE007F);
}

/* every character from U+00A9 on, as emoji fonts map hardly any below */
static BOOL CollectCodes(struct EmojiView *v)
{
    FT_ULong code;
    FT_UInt gi;
    LONG n = 0, pass;

    for (pass = 0; pass < 2; pass++)
    {
        n = 0;
        for (code = FT_Get_First_Char(v->face, &gi); gi;
             code = FT_Get_Next_Char(v->face, code, &gi))
        {
            if (code < 0xA9 || Invisible(code))
                continue;
            if (pass)
            {
                v->codes[n] = code;
                v->glyphs[n] = gi;
            }
            n++;
        }
        if (!pass)
        {
            v->codes = AllocVec(n * sizeof(ULONG) + 4, MEMF_ANY);
            v->glyphs = AllocVec(n * sizeof(UWORD) + 2, MEMF_ANY);
            if (!v->codes || !v->glyphs)
                return FALSE;
        }
    }
    v->count = n;
    return TRUE;
}

static struct Gadget *MakeGadgets(struct Screen *scr, APTR vi,
                                  struct Gadget **glist, struct EmojiView *v)
{
    struct NewGadget ng;
    struct Gadget *g;
    LONG fh = scr->Font->ta_YSize, bh = fh + 6, i;
    LONG size = 0;

    for (i = 0; i < NUM_SIZES; i++)
        if (Sizes[i] == v->size)
            size = i;
    g = CreateContext(glist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr = scr->Font;
    ng.ng_VisualInfo = vi;
    ng.ng_TopEdge = scr->WBorTop + fh + 1 + 4;
    ng.ng_LeftEdge = scr->WBorLeft + 4;
    ng.ng_Height = bh;

    ng.ng_Width = 4 * fh;
    ng.ng_GadgetText = (UBYTE *)"<";
    ng.ng_GadgetID = GID_PREV;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += ng.ng_Width + 4;
    ng.ng_GadgetText = (UBYTE *)">";
    ng.ng_GadgetID = GID_NEXT;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += ng.ng_Width + 4;
    ng.ng_Width = 7 * fh;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = GID_SIZE;
    g = CreateGadget(CYCLE_KIND, g, &ng, GTCY_Labels, (ULONG)SizeLabels,
                     GTCY_Active, size, TAG_DONE);
    ng.ng_LeftEdge += ng.ng_Width + 4;
    ng.ng_Width = 36 * fh;
    ng.ng_GadgetID = GID_STATUS;
    g = CreateGadget(TEXT_KIND, g, &ng, GTTX_Border, TRUE,
                     GTTX_Text, (ULONG)"", TAG_DONE);
    v->status = g;
    v->top = ng.ng_TopEdge + bh + 4;
    return g;
}

static const char *FindFont(const char *arg)
{
    LONG i;

    if (arg)
        return arg;
    for (i = 0; FontPaths[i]; i++)
    {
        BPTR lock = Lock((STRPTR)FontPaths[i], ACCESS_READ);

        if (lock)
        {
            UnLock(lock);
            return FontPaths[i];
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    LONG args[A_COUNT] = { 0 };
    struct RDArgs *rda = NULL;
    struct EmojiView view;
    struct Screen *scr = NULL;
    struct Gadget *glist = NULL;
    struct timerequest tr;
    APTR vi = NULL;
    FT_Library lib = NULL;
    const char *libname = "freetype2.library", *font;
    static char title[128];
    int rc = RETURN_OK;
    BOOL done = FALSE, timer = FALSE;

    memset(&view, 0, sizeof(view));
    view.size = 32;
    if (argc)
    {
        rda = ReadArgs((STRPTR)Template, args, NULL);
        if (!rda)
        {
            PrintFault(IoErr(), (STRPTR)"ft2pngemoji");
            return RETURN_FAIL;
        }
        if (args[A_LIB])
            libname = (const char *)args[A_LIB];
        if (args[A_SIZE])
            view.size = *(LONG *)args[A_SIZE];
        if (view.size < 8 || view.size > 128)
            view.size = 32;
    }

    if (!OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK,
                    (struct IORequest *)&tr, 0))
    {
        struct EClockVal e;

        timer = TRUE;
        TimerBase = tr.tr_node.io_Device;
        view.freq = ReadEClock(&e);
    }
    FreeType2Base = OpenLibrary((STRPTR)libname, 2);
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 37);
    view.scaled = AllocVec(4 * 128 * 4 * 128 * 4, MEMF_ANY);
    if (!timer || !FreeType2Base || !GadToolsBase || !view.scaled)
    {
        if (argc)
            printf("ft2pngemoji: needs %s 2, gadtools.library and "
                   "timer.device\n", libname);
        rc = RETURN_FAIL;
        goto out;
    }
    font = FindFont(args[A_FONT] ? (const char *)args[A_FONT] : NULL);
    if (!font || FT_Init_FreeType(&lib) ||
        FT_New_Face(lib, font, 0, &view.face))
    {
        if (argc)
            printf("ft2pngemoji: cannot open the font %s\n",
                   font ? font : "NotoColorEmoji.ttf");
        rc = RETURN_ERROR;
        goto out;
    }
    if (!FT_HAS_COLOR(view.face) || view.face->num_fixed_sizes < 1)
    {
        if (argc)
            printf("ft2pngemoji: %s has no colour bitmaps (CBDT/sbix); "
                   "for COLR fonts use ft2emoji\n", font);
        rc = RETURN_ERROR;
        goto out;
    }
    SelectStrike(&view);
    if (!CollectCodes(&view))
    {
        rc = RETURN_ERROR;
        goto out;
    }

    scr = LockPubScreen(NULL);
    if (!scr || !(vi = GetVisualInfo(scr, TAG_DONE)) ||
        !MakeGadgets(scr, vi, &glist, &view))
    {
        rc = RETURN_ERROR;
        goto out;
    }
    view.rtg = CyberGfxBase && GetBitMapAttr(scr->RastPort.BitMap,
                                             BMA_DEPTH) >= 15;
    snprintf(title, sizeof(title), "ft2pngemoji - %s %s",
             view.face->family_name, view.face->style_name);
    view.win = OpenWindowTags(NULL,
        WA_Left, 40, WA_Top, 40,
        WA_Width, scr->Width * 2 / 3 < 640 ? scr->Width : scr->Width * 2 / 3,
        WA_Height, scr->Height * 2 / 3 < 400 ? scr->Height : scr->Height * 2 / 3,
        WA_MinWidth, 200, WA_MinHeight, view.top + 80,
        WA_MaxWidth, ~0, WA_MaxHeight, ~0,
        WA_Title, (ULONG)title,
        WA_ScreenTitle, (ULONG)"ft2pngemoji - PNG colour emoji with freetype2.library",
        WA_PubScreen, (ULONG)scr,
        WA_Gadgets, (ULONG)glist,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE, WA_Activate, TRUE,
        WA_SmartRefresh, TRUE,
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_MOUSEBUTTONS |
                  IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_REFRESHWINDOW |
                  BUTTONIDCMP | CYCLEIDCMP,
        TAG_DONE);
    UnlockPubScreen(NULL, scr);
    scr = NULL;
    if (!view.win)
    {
        rc = RETURN_ERROR;
        goto out;
    }
    GT_RefreshWindow(view.win, NULL);
    Layout(&view);
    DrawPage(&view);

    while (!done)
    {
        struct IntuiMessage *msg;

        WaitPort(view.win->UserPort);
        while ((msg = GT_GetIMsg(view.win->UserPort)))
        {
            ULONG cls = msg->Class;
            UWORD code = msg->Code;
            WORD mx = msg->MouseX, my = msg->MouseY;
            struct Gadget *gad = (struct Gadget *)msg->IAddress;

            GT_ReplyIMsg(msg);
            switch (cls)
            {
            case IDCMP_CLOSEWINDOW:
                done = TRUE;
                break;
            case IDCMP_REFRESHWINDOW:
                GT_BeginRefresh(view.win);
                GT_EndRefresh(view.win, TRUE);
                break;
            case IDCMP_NEWSIZE:
                Layout(&view);
                DrawPage(&view);
                break;
            case IDCMP_MOUSEBUTTONS:
                if (code == SELECTDOWN)
                    Click(&view, mx, my);
                break;
            case IDCMP_RAWKEY:
                if (code == 0x4F)           /* cursor left */
                    Turn(&view, -1);
                else if (code == 0x4E)      /* cursor right */
                    Turn(&view, 1);
                break;
            case IDCMP_VANILLAKEY:
                if (code == 27)
                    done = TRUE;
                else if (code == ' ')
                    Turn(&view, 1);
                else if (code == 8)
                    Turn(&view, -1);
                break;
            case IDCMP_GADGETUP:
                if (gad->GadgetID == GID_PREV)
                    Turn(&view, -1);
                else if (gad->GadgetID == GID_NEXT)
                    Turn(&view, 1);
                else if (gad->GadgetID == GID_SIZE && code < NUM_SIZES)
                {
                    view.size = Sizes[code];
                    SelectStrike(&view);
                    Layout(&view);
                    DrawPage(&view);
                }
                break;
            }
        }
    }

out:
    if (view.win)
        CloseWindow(view.win);
    if (glist)
        FreeGadgets(glist);
    if (vi)
        FreeVisualInfo(vi);
    if (scr)
        UnlockPubScreen(NULL, scr);
    if (view.face)
        FT_Done_Face(view.face);
    if (lib)
        FT_Done_FreeType(lib);
    if (view.codes)
        FreeVec(view.codes);
    if (view.glyphs)
        FreeVec(view.glyphs);
    if (view.scaled)
        FreeVec(view.scaled);
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    if (CyberGfxBase)
        CloseLibrary(CyberGfxBase);
    if (FreeType2Base)
        CloseLibrary(FreeType2Base);
    if (timer)
        CloseDevice((struct IORequest *)&tr);
    if (rda)
        FreeArgs(rda);
    return rc;
}
