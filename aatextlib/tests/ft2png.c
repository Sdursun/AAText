/*
 * ft2png - colour bitmap glyphs (CBDT/CBLC or sbix, PNG inside) through
 * freetype2.library: does the library load them, and what does a glyph
 * cost. For the PNG test build (make PNG=1).
 *
 *   ft2png FONT <file> [FIRST <hex>] [COUNT <n>] [PX <pixels>] [LIB <name>]
 *
 * Opens the font, lists its bitmap strikes, selects the first one and
 * loads COUNT codes from FIRST (default 1F600, 80 codes) with
 * FT_LOAD_COLOR. Prints the pixel mode and size of the first glyph, the
 * time per glyph for decoding (FreeType/libpng) and for scaling the
 * BGRA bitmap down to PX pixels (default 16; a simple box filter, the
 * kind of work a program would have to do itself), and the free memory
 * before and after (leaks), and the most stack one FT_Load_Glyph used
 * (the stack is filled with a pattern before each call and checked
 * after it).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <proto/freetype2.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Library *FreeType2Base;
struct Device *TimerBase;

unsigned long __stack = 65536;

/* bytes of the stack below the current SP that were never written */
static ULONG StackUnused(struct Task *me)
{
    UBYTE *p = me->tc_SPLower;

    while (p < (UBYTE *)me->tc_SPUpper && *p == 0xA5)
        p++;
    return p - (UBYTE *)me->tc_SPLower;
}

static void StackFill(struct Task *me)
{
    UBYTE here;
    UBYTE *p = me->tc_SPLower;
    ULONG end = (ULONG)&here - 256;     /* our own frame stays */

    while ((ULONG)p < end)
        *p++ = 0xA5;
}

static ULONG Ticks(void)
{
    struct EClockVal e;

    ReadEClock(&e);
    return e.ev_lo;
}

/* box filter: BGRA premultiplied src (sw x sh) to dst (dw x dh) */
static void Scale(const FT_Bitmap *bm, UBYTE *dst, LONG dw, LONG dh)
{
    LONG x, y, sx, sy;
    LONG sw = bm->width, sh = bm->rows;

    for (y = 0; y < dh; y++)
    {
        LONG y0 = y * sh / dh, y1 = (y + 1) * sh / dh;

        for (x = 0; x < dw; x++)
        {
            LONG x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            ULONG s[4] = { 0, 0, 0, 0 }, n = 0;

            for (sy = y0; sy < y1; sy++)
            {
                const UBYTE *p = bm->buffer + sy * bm->pitch + x0 * 4;

                for (sx = x0; sx < x1; sx++, p += 4, n++)
                {
                    s[0] += p[0];
                    s[1] += p[1];
                    s[2] += p[2];
                    s[3] += p[3];
                }
            }
            if (!n)
                n = 1;
            dst[0] = s[0] / n;
            dst[1] = s[1] / n;
            dst[2] = s[2] / n;
            dst[3] = s[3] / n;
            dst += 4;
        }
    }
}

int main(void)
{
    static const char template[] = "FONT/A,FIRST/K,COUNT/K/N,PX/K/N,LIB/K";
    LONG args[5] = { 0, 0, 0, 0, 0 };
    struct RDArgs *rda;
    struct timerequest tr;
    FT_Library lib;
    FT_Face face;
    ULONG freq, first = 0x1F600, t0, tdec = 0, tscale = 0, topen;
    LONG count = 80, px = 16, i, ok = 0, missing = 0, failed = 0;
    ULONG mem0, mem1, stackmax = 0, stacksize;
    struct Task *me = FindTask(NULL);
    UBYTE *small;
    int rc = RETURN_OK;

    rda = ReadArgs((STRPTR)template, args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (STRPTR)"ft2png");
        return RETURN_FAIL;
    }
    if (args[1])
        first = strtoul((char *)args[1], NULL, 16);
    if (args[2])
        count = *(LONG *)args[2];
    if (args[3])
        px = *(LONG *)args[3];

    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK,
                   (struct IORequest *)&tr, 0))
    {
        FreeArgs(rda);
        return RETURN_FAIL;
    }
    TimerBase = tr.tr_node.io_Device;
    {
        struct EClockVal e;

        freq = ReadEClock(&e);
    }

    FreeType2Base = OpenLibrary((STRPTR)(args[4] ? (char *)args[4] :
                                         "freetype2.library"), 2);
    if (!FreeType2Base)
    {
        printf("ft2png: no freetype2.library 2\n");
        rc = RETURN_FAIL;
        goto out;
    }
    small = AllocVec(px * px * 4, MEMF_ANY);
    mem0 = AvailMem(MEMF_ANY);

    if (FT_Init_FreeType(&lib))
    {
        rc = RETURN_FAIL;
        goto close;
    }
    t0 = Ticks();
    if (FT_New_Face(lib, (char *)args[0], 0, &face))
    {
        printf("ft2png: cannot open %s\n", (char *)args[0]);
        FT_Done_FreeType(lib);
        rc = RETURN_FAIL;
        goto close;
    }
    topen = Ticks() - t0;
    printf("ft2png: %s %s, %ld glyphs, colour %s, scalable %s, open %lu ms\n",
           face->family_name, face->style_name, (long)face->num_glyphs,
           FT_HAS_COLOR(face) ? "yes" : "no",
           FT_IS_SCALABLE(face) ? "yes" : "no",
           (unsigned long)(topen * 1000 / freq));
    for (i = 0; i < face->num_fixed_sizes; i++)
        printf("  strike %ld: %ldx%ld, %ld ppem\n", (long)i,
               (long)face->available_sizes[i].width,
               (long)face->available_sizes[i].height,
               (long)(face->available_sizes[i].y_ppem >> 6));
    if (face->num_fixed_sizes > 0 && FT_Select_Size(face, 0))
        printf("ft2png: FT_Select_Size failed\n");

    for (i = 0; i < count; i++)
    {
        FT_UInt gi = FT_Get_Char_Index(face, first + i);
        FT_Error err;
        ULONG t;

        if (!gi)
        {
            missing++;
            continue;
        }
        StackFill(me);
        t = Ticks();
        err = FT_Load_Glyph(face, gi, FT_LOAD_COLOR);
        tdec += Ticks() - t;
        {
            UBYTE mark;
            ULONG used = (UBYTE *)&mark - (UBYTE *)me->tc_SPLower -
                         StackUnused(me);

            if (used > stackmax)
                stackmax = used;
        }
        if (err)
        {
            if (failed++ < 3)
                printf("  U+%lX: error %ld\n", (unsigned long)(first + i),
                       (long)err);
            continue;
        }
        if (!ok)
        {
            FT_Bitmap *b = &face->glyph->bitmap;
            ULONG sum = 0, k;

            for (k = 0; k < b->rows * (ULONG)b->pitch; k++)
                sum = sum * 31 + b->buffer[k];
            printf("  first glyph U+%lX: %ldx%ld, pixel mode %ld%s, "
                   "checksum %08lx\n", (unsigned long)(first + i),
                   (long)b->width, (long)b->rows, (long)b->pixel_mode,
                   b->pixel_mode == FT_PIXEL_MODE_BGRA ? " (BGRA)" : "",
                   (unsigned long)sum);
        }
        ok++;
        if (small && face->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA)
        {
            t = Ticks();
            Scale(&face->glyph->bitmap, small, px, px);
            tscale += Ticks() - t;
        }
    }

    FT_Done_Face(face);
    FT_Done_FreeType(lib);
    mem1 = AvailMem(MEMF_ANY);

    printf("ft2png: %ld loaded, %ld not in the font, %ld failed\n",
           (long)ok, (long)missing, (long)failed);
    if (ok)
    {
        /* microseconds a glyph; E-clock ticks / ok stay small enough */
        ULONG kf = freq / 1000;
        ULONG udec = tdec / ok * 1000 / kf, uscale = tscale / ok * 1000 / kf;

        printf("ft2png: decode %lu.%02lu ms a glyph, scale to %ld px "
               "%lu.%02lu ms a glyph (total decode %lu ms)\n",
               (unsigned long)(udec / 1000),
               (unsigned long)(udec % 1000 / 10), (long)px,
               (unsigned long)(uscale / 1000),
               (unsigned long)(uscale % 1000 / 10),
               (unsigned long)(tdec / kf));
    }
    stacksize = (UBYTE *)me->tc_SPUpper - (UBYTE *)me->tc_SPLower;
    printf("ft2png: most stack in one FT_Load_Glyph %lu bytes (of %lu)\n",
           (unsigned long)stackmax, (unsigned long)stacksize);
    printf("ft2png: free memory before %lu, after %lu (%ld)\n",
           (unsigned long)mem0, (unsigned long)mem1,
           (long)(mem1 - mem0));

close:
    if (small)
        FreeVec(small);
    CloseLibrary(FreeType2Base);
out:
    CloseDevice((struct IORequest *)&tr);
    FreeArgs(rda);
    return rc;
}
