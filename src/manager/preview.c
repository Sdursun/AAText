/*
 * AATextManager - preview of a font file before it is installed.
 * See preview.h.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include <proto/freetype2.h>

#include "preview.h"
#include "../cgx.h"
#include "../charsets.h"
#include "../prefs.h"

static struct Library *CyberGfxBase;
static UBYTE *cov;              /* coverage 0-255, PV_WIDTH x PV_HEIGHT */
static UBYTE *cov3;             /* subpixel: 3 x PV_WIDTH x PV_HEIGHT */
static UBYTE subpixel;          /* PV_SUBPIXEL_... */
static LONG covw;               /* columns of the buffer AddGlyph() fills */
static BOOL antialias = TRUE;   /* off: one colour, as AAText's "antialias off" */
static UBYTE *rgb;              /* RTG: 3 bytes a pixel (with CGX only) */
static UBYTE *pens;             /* palette screens: a pen per pixel */
static struct BitMap *tbm;      /* WritePixelLine8()'s one line bitmap */
static enum { PV_NONE, PV_RGB, PV_PAL } mode;

/* coverage steps on palette screens, as AAText's "aga on" */
#define PAL_STEPS 3

/* sample lines: pixel size and which text (0 alphabet, 1 sentence,
   2 the font's family and style name, without the size in front) */
#define LINE_NAME 2
static const struct { UBYTE size, sentence; } lines[] =
{
    { 16, LINE_NAME }, { 14, 0 }, { 10, 1 }, { 14, 1 }, { 20, 1 }, { 28, 1 }
};
#define NUM_LINES (sizeof(lines) / sizeof(lines[0]))
#define GAP 3

BOOL pv_Init(void)
{
    /* cybergraphics.library only for RTG screens: palette screens need
       nothing but graphics.library */
    CyberGfxBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 40);
    if (CyberGfxBase)
        rgb = AllocVec(PV_WIDTH * PV_HEIGHT * 3, MEMF_ANY);
    cov = AllocVec(PV_WIDTH * PV_HEIGHT, MEMF_ANY);
    pens = AllocVec(PV_WIDTH * PV_HEIGHT, MEMF_ANY);
    return cov && pens;
}

void pv_Cleanup(void)
{
    if (tbm)
        FreeBitMap(tbm);
    if (pens)
        FreeVec(pens);
    if (cov)
        FreeVec(cov);
    if (cov3)
        FreeVec(cov3);
    cov3 = NULL;
    if (rgb)
        FreeVec(rgb);
    if (CyberGfxBase)
        CloseLibrary(CyberGfxBase);
    tbm = NULL;
    pens = cov = rgb = NULL;
    CyberGfxBase = NULL;
}

LONG pv_NeededHeight(void)
{
    LONG i, h = GAP;

    for (i = 0; i < (LONG)NUM_LINES; i++)
        h += lines[i].size * 3 / 2 + GAP;   /* line height of most fonts */
    return h < PV_HEIGHT ? h : PV_HEIGHT;
}

/*
 * Next character of s as Unicode: the texts come from the catalog,
 * which tools/mkcatalog.pl writes in ISO-8859-9 (English is ASCII)
 */
static ULONG NextChar(const UBYTE **s)
{
    return aa_CharsetToUnicode(AA_CHARSET_LATIN5, *(*s)++);
}

/* "Family Style" of the face, as FreeType gives the names (ASCII from
   the name table, other bytes taken as ISO-8859-1) */
static void FaceName(FT_Face face, char *buf, LONG size)
{
    const char *fam = face->family_name ? face->family_name : "";
    const char *sty = face->style_name ? face->style_name : "";
    LONG n = 0;

    while (*fam && n < size - 1)
        buf[n++] = *fam++;
    if (*sty && n < size - 2)
    {
        buf[n++] = ' ';
        while (*sty && n < size - 1)
            buf[n++] = *sty++;
    }
    buf[n] = 0;
}

static ULONG PenRGB(struct Screen *scr, UBYTE pen)
{
    ULONG c[3];

    GetRGB32(scr->ViewPort.ColorMap, pen, 1, c);
    return ((c[0] >> 24) << 16) | ((c[1] >> 24) << 8) | (c[2] >> 24);
}

/* one glyph's coverage added at pen position x, baseline y (neighbouring
   glyphs may overlap) */
static void AddGlyph(UBYTE *buf, FT_GlyphSlot g, LONG x, LONG y)
{
    FT_Bitmap *b = &g->bitmap;
    LONG r, c, px, py;

    for (r = 0; r < (LONG)b->rows; r++)
    {
        py = y - g->bitmap_top + r;
        if (py < 0 || py >= PV_HEIGHT)
            continue;
        for (c = 0; c < (LONG)b->width; c++)
        {
            LONG a = b->buffer[r * b->pitch + c], v;

            if (!antialias)     /* as AAText: half covered or more */
                a = a >= 128 ? 255 : 0;
            UBYTE *d;

            px = x + g->bitmap_left + c;
            if (!a || px < 0 || px >= covw)
                continue;
            d = buf + py * covw + px;
            v = *d + a;
            *d = v > 255 ? 255 : v;
        }
    }
}

/*
 * The pen for bg + (fg - bg) * step / PAL_STEPS: the nearest palette
 * colour if it is within a quarter of the bg-fg distance of the mix,
 * else no mix (as AAText's MixPen() in render.c).
 */
static UBYTE MixPen(struct ColorMap *cm, const ULONG *pal, LONG ncol,
                    UBYTE bgpen, UBYTE fgpen, LONG step)
{
    ULONG c[3];
    LONG mix[3], span = 0, dist = 0, i;
    UBYTE pen;

    for (i = 0; i < 3; i++)
    {
        LONG b = pal[bgpen * 3 + i] >> 24;
        LONG f = pal[fgpen * 3 + i] >> 24;

        mix[i] = b + (f - b) * step / PAL_STEPS;
        c[i] = (ULONG)mix[i] * 0x01010101;
        span += (f - b) * (f - b);
    }
    pen = (UBYTE)FindColor(cm, c[0], c[1], c[2], ncol - 1);
    for (i = 0; i < 3; i++)
    {
        LONG d = (LONG)(pal[pen * 3 + i] >> 24) - mix[i];

        dist += d * d;
    }
    if (dist * 16 > span)
        return step * 2 >= PAL_STEPS ? fgpen : bgpen;
    return pen;
}

/* coverage -> pens for a palette screen of depth bits; FALSE: no memory */
static BOOL ToPens(struct Screen *scr, LONG depth, UBYTE bgpen, UBYTE fgpen)
{
    struct ColorMap *cm = scr->ViewPort.ColorMap;
    LONG ncol = 1L << depth, i;
    UBYTE step[PAL_STEPS + 1];
    ULONG *pal;

    if (ncol > cm->Count)
        ncol = cm->Count;
    if (bgpen >= ncol || fgpen >= ncol ||
        !(pal = AllocVec(ncol * 3 * sizeof(ULONG), MEMF_ANY)))
        return FALSE;
    GetRGB32(cm, 0, ncol, pal);
    step[0] = bgpen;
    for (i = 1; i < PAL_STEPS; i++)
        step[i] = MixPen(cm, pal, ncol, bgpen, fgpen, i);
    step[PAL_STEPS] = fgpen;
    FreeVec(pal);

    {
        UBYTE pen[256];         /* coverage -> pen: no division a pixel */

        for (i = 0; i < 256; i++)
            pen[i] = step[(i * PAL_STEPS + 127) / 255];
        for (i = 0; i < PV_WIDTH * PV_HEIGHT; i++)
            pens[i] = pen[cov[i]];
    }

    /* one line bitmap of the screen's depth for WritePixelLine8() */
    if (tbm && GetBitMapAttr(tbm, BMA_DEPTH) != (ULONG)depth)
    {
        FreeBitMap(tbm);
        tbm = NULL;
    }
    if (!tbm)
        tbm = AllocBitMap(PV_WIDTH, 1, depth, 0, NULL);
    return tbm != NULL;
}

/*
 * Subpixel coverage -> per channel coverage in rgb[] (0-255, R G B
 * order) and its mean in cov[]. FreeType's light LCD filter
 * (0x00 0x55 0x56 0x55 0x00: a third of each neighbour), so the colour
 * fringes match AAText's.
 */
static void FilterLCD(void)
{
    LONG y, x, k;

    for (y = 0; y < PV_HEIGHT; y++)
    {
        const UBYTE *s = cov3 + y * PV_WIDTH * 3;

        for (x = 0; x < PV_WIDTH; x++)
        {
            LONG sum = 0;

            for (k = 0; k < 3; k++)
            {
                LONG i = x * 3 + k;
                LONG v = s[i] * 0x56;

                if (i > 0)
                    v += s[i - 1] * 0x55;
                if (i < PV_WIDTH * 3 - 1)
                    v += s[i + 1] * 0x55;
                v >>= 8;
                if (v > 255)
                    v = 255;
                rgb[(y * PV_WIDTH + x) * 3 +
                    (subpixel == PV_SUBPIXEL_BGR ? 2 - k : k)] = v;
                sum += v;
            }
            cov[y * PV_WIDTH + x] = sum / 3;
        }
    }
}

/* coverage -> colour of each channel between bg and fg: 768 divisions
   instead of three a pixel (a 68020 needs a second for the buffer) */
static UBYTE mixlut[3][256];

static void MakeMix(ULONG fg, ULONG bg)
{
    LONG k, a;

    for (k = 0; k < 3; k++)
    {
        LONG f = (fg >> (16 - 8 * k)) & 0xFF;
        LONG b = (bg >> (16 - 8 * k)) & 0xFF;

        for (a = 0; a < 256; a++)
            mixlut[k][a] = b + (f - b) * a / 255;
    }
}

/* per channel coverage in rgb[] -> RGB between bg and fg */
static void ToRGBLCD(ULONG fg, ULONG bg)
{
    UBYTE *p = rgb, *end = rgb + PV_WIDTH * PV_HEIGHT * 3;

    MakeMix(fg, bg);
    for (; p < end; p += 3)
    {
        p[0] = mixlut[0][p[0]];
        p[1] = mixlut[1][p[1]];
        p[2] = mixlut[2][p[2]];
    }
}

/* coverage -> RGB between bg and fg (0xRRGGBB) */
static void ToRGB(ULONG fg, ULONG bg)
{
    UBYTE *p = rgb;
    LONG i;

    MakeMix(fg, bg);
    for (i = 0; i < PV_WIDTH * PV_HEIGHT; i++, p += 3)
    {
        UBYTE a = cov[i];

        p[0] = mixlut[0][a];
        p[1] = mixlut[1][a];
        p[2] = mixlut[2][a];
    }
}

/* the whole file in memory (freetype2.library has streams, but the
   buffer keeps this the same as fontinfo.c) */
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

void pv_SetAntialias(BOOL on)
{
    antialias = on;
}

void pv_SetSubpixel(UBYTE m)
{
    subpixel = m <= PV_SUBPIXEL_BGR ? m : PV_SUBPIXEL_OFF;
}

BOOL pv_Render(struct Screen *scr, const char *path, LONG facenum,
               const char *alphabet, const char *sentence)
{
    FT_Library lib;
    FT_Face face;
    UBYTE *file, fgpen = 1, bgpen = 0;
    LONG len, i, y = GAP, depth;
    BOOL lcd;
    char name[128];

    mode = PV_NONE;
    if (!cov || !path)
        return FALSE;
    if (!(file = LoadFile(path, &len)))
        return FALSE;
    if (FT_Init_FreeType(&lib))
    {
        FreeVec(file);
        return FALSE;
    }
    if (FT_New_Memory_Face(lib, file, len, facenum, &face))
    {
        FT_Done_FreeType(lib);
        FreeVec(file);
        return FALSE;
    }

    {
        struct DrawInfo *dri = GetScreenDrawInfo(scr);

        if (dri)
        {
            fgpen = dri->dri_Pens[TEXTPEN];
            bgpen = dri->dri_Pens[BACKGROUNDPEN];
            FreeScreenDrawInfo(scr, dri);
        }
    }
    /* subpixel: three times as wide (FT_Set_Transform), filtered and
       mixed per channel afterwards; palette screens take the mean */
    depth = GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    lcd = antialias && subpixel != PV_SUBPIXEL_OFF && rgb;
    if (lcd && !cov3)
        cov3 = AllocVec(PV_WIDTH * 3 * PV_HEIGHT, MEMF_ANY);
    if (!cov3)
        lcd = FALSE;
    if (lcd)
    {
        FT_Matrix m = { 3 << 16, 0, 0, 1 << 16 };

        FT_Set_Transform(face, &m, NULL);
        memset(cov3, 0, PV_WIDTH * 3 * PV_HEIGHT);
        covw = PV_WIDTH * 3;
    }
    else
        covw = PV_WIDTH;
    memset(cov, 0, PV_WIDTH * PV_HEIGHT);

    FaceName(face, name, sizeof(name));
    for (i = 0; i < (LONG)NUM_LINES && y < PV_HEIGHT; i++)
    {
        const UBYTE *s;
        char label[8];
        LONG x = lcd ? 12 : 4, pass;
        BOOL isname = lines[i].sentence == LINE_NAME;

        if (FT_Set_Pixel_Sizes(face, 0, lines[i].size))
            break;
        y += (face->size->metrics.ascender + 63) >> 6;
        label[0] = '0' + lines[i].size / 10;
        label[1] = '0' + lines[i].size % 10;
        label[2] = ' ';
        label[3] = ' ';
        label[4] = 0;
        for (pass = isname ? 1 : 0; pass < 2; pass++)
        {
            s = (const UBYTE *)(!pass ? label : isname ? name :
                                lines[i].sentence ? sentence : alphabet);
            while (*s && x < covw)
            {
                ULONG c = isname ? *s++ : NextChar(&s);

                /* one colour as in AAText: hinted for it, rendered grey
                   (AddGlyph cuts it at 50%); FT_LOAD_RENDER would give
                   a 1 bit bitmap with this target */
                /* no embedded bitmaps (Wine Tahoma has 1 bit strikes):
                   AAText draws the outlines, its FreeType has no sbits */
                if (antialias ?
                        FT_Load_Char(face, c, FT_LOAD_RENDER |
                                     FT_LOAD_TARGET_LIGHT |
                                     FT_LOAD_NO_BITMAP) :
                        (FT_Load_Char(face, c, FT_LOAD_TARGET_MONO |
                                      FT_LOAD_FORCE_AUTOHINT |
                                      FT_LOAD_NO_BITMAP) ||
                         FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL)))
                    continue;
                AddGlyph(lcd ? cov3 : cov, face->glyph, x, y);
                x += (face->glyph->advance.x + 32) >> 6;
            }
        }
        y += ((-face->size->metrics.descender + 63) >> 6) + GAP;
    }
    if (lcd)
        FilterLCD();
    /* palette screens: pens; RTG: RGB */
    if (depth <= 8)
    {
        if (ToPens(scr, depth, bgpen, fgpen))
            mode = PV_PAL;
    }
    else if (rgb && depth >= 15)
    {
        if (lcd)
            ToRGBLCD(PenRGB(scr, fgpen), PenRGB(scr, bgpen));
        else
            ToRGB(PenRGB(scr, fgpen), PenRGB(scr, bgpen));
        mode = PV_RGB;
    }

    FT_Done_Face(face);
    FT_Done_FreeType(lib);
    FreeVec(file);
    return TRUE;
}

void pv_Draw(struct RastPort *rp, LONG left, LONG top, LONG width,
             LONG height, UBYTE bgpen, UBYTE textpen, const char *notrtg)
{
    LONG depth = rp->BitMap ? GetBitMapAttr(rp->BitMap, BMA_DEPTH) : 0;
    BOOL rtg = CyberGfxBase && rgb && depth >= 15 &&
               cgx_GetCyberMapAttr(CyberGfxBase, rp->BitMap,
                                   CYBRMATTR_ISCYBERGFX);
    LONG w = width < PV_WIDTH ? width : PV_WIDTH;
    LONG h = height < PV_HEIGHT ? height : PV_HEIGHT;
    LONG r;

    if (width <= 0 || height <= 0)
        return;
    SetAPen(rp, bgpen);
    RectFill(rp, left, top, left + width - 1, top + height - 1);
    if (depth > 8 && !rtg)
    {
        /* 9-14 bit, or true colour without cybergraphics.library */
        SetAPen(rp, textpen);
        SetDrMd(rp, JAM1);
        Move(rp, left + 4, top + 4 + rp->TxBaseline);
        Text(rp, (CONST_STRPTR)notrtg, strlen(notrtg));
        return;
    }
    if (mode == PV_RGB && rtg)
        cgx_WritePixelArray(CyberGfxBase, rgb, 0, 0, PV_WIDTH * 3, rp,
                            left, top, w, h, RECTFMT_RGB);
    else if (mode == PV_PAL && depth <= 8 &&
             GetBitMapAttr(tbm, BMA_DEPTH) == (ULONG)depth)
    {
        struct RastPort temprp;

        InitRastPort(&temprp);
        temprp.BitMap = tbm;
        for (r = 0; r < h; r++)
            WritePixelLine8(rp, left, top + r, w, pens + r * PV_WIDTH,
                            &temprp);
    }
}
