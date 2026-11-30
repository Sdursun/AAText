/*
 * hbemoji - emoji sequences (flags, skin tones, ZWJ families, keycaps)
 * through harfbuzz.library and freetype2.library, as harfbuzz_SDK.txt
 * describes it: shape with HarfBuzz, draw the glyph indexes with
 * FreeType.
 *
 *   hbemoji FONT/A,SIZE/K/N,FULL/S
 *
 * Without FULL the HarfBuzz face is a small font file in memory built
 * from the tables shaping needs, read with FT_Load_Sfnt_Table (the way
 * the SDK suggests for big emoji fonts); FULL reads the whole file
 * instead, to compare. For each sequence it prints the glyphs (index,
 * cluster, advance in font units, the same as tests/hbemoji.py on a PC)
 * and then loads each glyph with FT_LOAD_COLOR | FT_LOAD_RENDER: size,
 * pixel mode and a checksum. Bitmap fonts (CBDT, sbix) use their first
 * strike, outline/COLR fonts SIZE pixels (default 32). Lines starting
 * with '#' (times, memory, stack) are not compared with the PC.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include <stdio.h>
#include <string.h>

#include <proto/harfbuzz.h>
#include <proto/freetype2.h>
#include FT_TRUETYPE_TAGS_H

struct Library *HarfBuzzBase;
struct Library *FreeType2Base;
struct Device *TimerBase;

unsigned long __stack = 65536;

struct Seq
{
    const char *name;
    ULONG len;
    ULONG cp[8];
};

static const struct Seq seqs[] =
{
    { "smile",          1, { 0x1F600 } },
    { "heart+VS16",     2, { 0x2764, 0xFE0F } },
    { "flag TR",        2, { 0x1F1F9, 0x1F1F7 } },
    { "flag DE",        2, { 0x1F1E9, 0x1F1EA } },
    { "thumbs+tone",    2, { 0x1F44D, 0x1F3FD } },
    { "keycap #",       3, { 0x0023, 0xFE0F, 0x20E3 } },
    { "rainbow flag",   4, { 0x1F3F3, 0xFE0F, 0x200D, 0x1F308 } },
    { "woman+tone+pc",  4, { 0x1F469, 0x1F3FD, 0x200D, 0x1F4BB } },
    { "family 4",       7, { 0x1F468, 0x200D, 0x1F469, 0x200D,
                             0x1F467, 0x200D, 0x1F466 } },
    { "two smiles",     2, { 0x1F600, 0x1F600 } },
};
#define NUM_SEQS (sizeof(seqs) / sizeof(seqs[0]))

/* tables HarfBuzz may use for shaping emoji, sorted by tag */
static const FT_ULong Tables[] =
{
    TTAG_GDEF, TTAG_GPOS, TTAG_GSUB, TTAG_OS2, TTAG_cmap, TTAG_head,
    TTAG_hhea, TTAG_hmtx, TTAG_maxp
};
#define NUM_TABLES (sizeof(Tables) / sizeof(Tables[0]))

static void Put16(UBYTE *p, ULONG v) { p[0] = v >> 8; p[1] = v; }
static void Put32(UBYTE *p, ULONG v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

/* a font file holding only the tables above that the face has */
static UBYTE *BuildFont(FT_Face face, ULONG *size)
{
    FT_ULong len[NUM_TABLES];
    ULONG i, n = 0, total, off, sr = 1, es = 0;
    UBYTE *buf, *rec;

    total = 12;
    for (i = 0; i < NUM_TABLES; i++)
    {
        len[i] = 0;
        if (FT_Load_Sfnt_Table(face, Tables[i], 0, NULL, &len[i]))
            len[i] = 0;
        if (len[i])
        {
            n++;
            total += 16 + ((len[i] + 3) & ~3);
        }
    }
    if (!n || !(buf = AllocVec(total, MEMF_ANY | MEMF_CLEAR)))
        return NULL;
    while (sr * 2 <= n)
    {
        sr *= 2;
        es++;
    }
    Put32(buf, 0x00010000);
    Put16(buf + 4, n);
    Put16(buf + 6, sr * 16);
    Put16(buf + 8, es);
    Put16(buf + 10, n * 16 - sr * 16);
    rec = buf + 12;
    off = 12 + 16 * n;
    for (i = 0; i < NUM_TABLES; i++)
    {
        FT_ULong l = len[i];
        ULONG sum = 0, k;

        if (!l)
            continue;
        if (FT_Load_Sfnt_Table(face, Tables[i], 0, buf + off, &l))
        {
            FreeVec(buf);
            return NULL;
        }
        for (k = 0; k < len[i]; k += 4)
            sum += (buf[off + k] << 24) | (buf[off + k + 1] << 16) |
                   (buf[off + k + 2] << 8) | buf[off + k + 3];
        Put32(rec, Tables[i]);
        Put32(rec + 4, sum);
        Put32(rec + 8, off);
        Put32(rec + 12, len[i]);
        rec += 16;
        off += (len[i] + 3) & ~3;
    }
    *size = total;
    return buf;
}

static UBYTE *ReadAll(const char *name, ULONG *size)
{
    BPTR fh = Open((CONST_STRPTR)name, MODE_OLDFILE);
    UBYTE *buf = NULL;
    LONG len;

    if (!fh)
        return NULL;
    Seek(fh, 0, OFFSET_END);
    len = Seek(fh, 0, OFFSET_BEGINNING);
    if (len > 0 && (buf = AllocVec(len, MEMF_ANY)))
    {
        if (Read(fh, buf, len) != len)
        {
            FreeVec(buf);
            buf = NULL;
        }
    }
    Close(fh);
    *size = len;
    return buf;
}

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

/* E-clock ticks to microseconds (no floating point) */
static ULONG Micro(ULONG ticks, ULONG freq)
{
    return ticks * 1000 / (freq / 1000);
}

int main(void)
{
    static const char template[] = "FONT/A,SIZE/K/N,FULL/S";
    LONG args[3] = { 0, 0, 0 };
    struct RDArgs *rda;
    struct timerequest tr;
    struct Task *me = FindTask(NULL);
    struct EClockVal t0, t1;
    FT_Library lib = NULL;
    FT_Face ftface = NULL;
    UBYTE *data = NULL;
    ULONG size = 0, freq, i, mem0, mem1, stackmax = 0;
    hb_blob_t *blob;
    hb_face_t *face;
    hb_font_t *font;
    unsigned upem;
    LONG px;
    int rc = RETURN_OK, single = 0;

    rda = ReadArgs((CONST_STRPTR)template, args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (CONST_STRPTR)"hbemoji");
        return RETURN_FAIL;
    }
    px = args[1] ? *(LONG *)args[1] : 32;
    if (OpenDevice((CONST_STRPTR)"timer.device", UNIT_ECLOCK,
                   (struct IORequest *)&tr, 0))
    {
        FreeArgs(rda);
        return RETURN_FAIL;
    }
    TimerBase = tr.tr_node.io_Device;
    freq = ReadEClock(&t0);

    HarfBuzzBase = OpenLibrary((CONST_STRPTR)"harfbuzz.library", 15);
    FreeType2Base = OpenLibrary((CONST_STRPTR)"freetype2.library", 2);
    if (!HarfBuzzBase || !FreeType2Base)
    {
        printf("hbemoji: needs harfbuzz.library 15 and freetype2.library 2\n");
        rc = RETURN_FAIL;
        goto out;
    }
    printf("# %.*s\n# %.*s\n",
           (int)strcspn((const char *)HarfBuzzBase->lib_IdString, "\r\n"),
           (const char *)HarfBuzzBase->lib_IdString,
           (int)strcspn((const char *)FreeType2Base->lib_IdString, "\r\n"),
           (const char *)FreeType2Base->lib_IdString);
    mem0 = AvailMem(MEMF_ANY);

    if (FT_Init_FreeType(&lib) ||
        FT_New_Face(lib, (const char *)args[0], 0, &ftface))
    {
        printf("hbemoji: FreeType cannot open %s\n", (const char *)args[0]);
        rc = RETURN_ERROR;
        goto done;
    }
    if (ftface->num_fixed_sizes > 0)
    {
        FT_Select_Size(ftface, 0);
        printf("# FreeType: strike %ldx%ld\n",
               (long)ftface->available_sizes[0].width,
               (long)ftface->available_sizes[0].height);
    }
    else
        FT_Set_Pixel_Sizes(ftface, 0, px);

    ReadEClock(&t0);
    if (args[2])
        data = ReadAll((const char *)args[0], &size);
    else
        data = BuildFont(ftface, &size);
    ReadEClock(&t1);
    if (!data)
    {
        printf("hbemoji: cannot read the font for HarfBuzz\n");
        rc = RETURN_ERROR;
        goto done;
    }
    printf("# HarfBuzz font in memory: %lu bytes (%s), %lu us\n",
           (unsigned long)size, args[2] ? "whole file" : "shaping tables",
           (unsigned long)Micro(t1.ev_lo - t0.ev_lo, freq));

    blob = hb_blob_create((const char *)data, size, HB_MEMORY_MODE_READONLY,
                          NULL, NULL);
    face = hb_face_create(blob, 0);
    upem = hb_face_get_upem(face);
    font = hb_font_create(face);
    hb_font_set_scale(font, upem, upem);
    printf("font: %lu glyphs, %u units per em\n",
           (unsigned long)hb_face_get_glyph_count(face), upem);

    for (i = 0; i < NUM_SEQS; i++)
    {
        hb_buffer_t *buf = hb_buffer_create();
        hb_glyph_info_t *info;
        hb_glyph_position_t *pos;
        unsigned n, k;
        ULONG tshape;

        ReadEClock(&t0);
        hb_buffer_add_utf32(buf, seqs[i].cp, seqs[i].len, 0, -1);
        hb_buffer_set_language(buf, hb_language_from_string("en", -1));
        hb_buffer_guess_segment_properties(buf);
        hb_shape(font, buf, NULL, 0);
        ReadEClock(&t1);
        tshape = t1.ev_lo - t0.ev_lo;

        info = hb_buffer_get_glyph_infos(buf, &n);
        pos = hb_buffer_get_glyph_positions(buf, &n);
        printf("%s: %lu chars -> %u glyph%s\n", seqs[i].name,
               (unsigned long)seqs[i].len, n, n == 1 ? "" : "s");
        if (n == 1 && seqs[i].len > 1)
            single++;
        for (k = 0; k < n; k++)
        {
            FT_Error err;
            ULONG unused, used;
            UBYTE mark;

            printf("  g=%lu c=%lu ax=%ld\n", (unsigned long)info[k].codepoint,
                   (unsigned long)info[k].cluster, (long)pos[k].x_advance);

            StackFill(me);
            ReadEClock(&t0);
            err = FT_Load_Glyph(ftface, info[k].codepoint,
                                FT_LOAD_COLOR | FT_LOAD_RENDER);
            ReadEClock(&t1);
            unused = StackUnused(me);
            used = (UBYTE *)&mark - (UBYTE *)me->tc_SPLower - unused;
            if (used > stackmax)
                stackmax = used;
            if (err)
                printf("#   FreeType error %ld\n", (long)err);
            else
            {
                FT_Bitmap *b = &ftface->glyph->bitmap;
                ULONG sum = 0, j;

                for (j = 0; j < b->rows * (ULONG)b->pitch; j++)
                    sum = sum * 31 + b->buffer[j];
                printf("#   FreeType %ldx%ld mode %ld%s sum %08lx, "
                       "%lu us, stack %lu\n",
                       (long)b->width, (long)b->rows, (long)b->pixel_mode,
                       b->pixel_mode == FT_PIXEL_MODE_BGRA ? " BGRA" : "",
                       (unsigned long)sum,
                       (unsigned long)Micro(t1.ev_lo - t0.ev_lo, freq),
                       (unsigned long)used);
            }
        }
        printf("# shaping %lu us\n", (unsigned long)Micro(tshape, freq));
        hb_buffer_destroy(buf);
    }

    hb_font_destroy(font);
    hb_face_destroy(face);
    hb_blob_destroy(blob);
    printf("# %d sequences became one glyph; most stack in FT_Load_Glyph "
           "%lu bytes\n", single, (unsigned long)stackmax);

done:
    if (data)
        FreeVec(data);
    if (ftface)
        FT_Done_Face(ftface);
    if (lib)
        FT_Done_FreeType(lib);
    mem1 = AvailMem(MEMF_ANY);
    printf("# free memory before %lu, after %lu (%ld)\n",
           (unsigned long)mem0, (unsigned long)mem1, (long)(mem1 - mem0));
out:
    if (FreeType2Base)
        CloseLibrary(FreeType2Base);
    if (HarfBuzzBase)
        CloseLibrary(HarfBuzzBase);
    CloseDevice((struct IORequest *)&tr);
    FreeArgs(rda);
    return rc;
}
