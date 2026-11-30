/*
 * AATextManager - LZX decompression for cabinet files. See lzx.h.
 *
 * The stream, as the format describes it:
 * - bits come in 16 bit little endian words, the most significant bit
 *   first;
 * - at the start one bit: x86 call translation on, then its 32 bit size;
 * - blocks: 3 bits type (1 verbatim, 2 aligned offset, 3 uncompressed),
 *   24 bits uncompressed size;
 * - verbatim and aligned blocks carry Huffman code lengths (aligned: 8
 *   lengths of 3 bits first; then the main tree in two parts and the
 *   length tree, each through a 20 symbol pretree, as differences to
 *   the lengths of the block before);
 * - main tree symbols: 0..255 literals, above that a match: low 3 bits
 *   the length (7: more from the length tree), the rest the position
 *   slot (0..2 repeat the last three offsets);
 * - uncompressed blocks: padding to a 16 bit boundary, the three
 *   repeated offsets, the bytes, a pad byte after an odd size;
 * - every 32768 output bytes (a frame, one CFDATA block of the cabinet)
 *   the bit stream is aligned to 16 bits.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>

#include "lzx.h"

#define FRAME        32768
#define MIN_MATCH    2
#define NUM_CHARS    256
#define PRETREE_SYMS 20
#define LENGTH_SYMS  249
#define ALIGNED_SYMS 8
#define MAX_SLOTS    50                         /* window 2^21 */
#define MAIN_SYMS    (NUM_CHARS + MAX_SLOTS * 8)
#define FAST_BITS    10

/* ---- bits ------------------------------------------------------------ */

struct Bits
{
    const UBYTE *p, *end;
    ULONG buf;                  /* the next bits at the top */
    LONG left;                  /* how many are in buf */
};

static void Need(struct Bits *b, LONG n)
{
    while (b->left < n)
    {
        ULONG w = 0;

        /* past the end: zeros (the caller sees the overrun) */
        if (b->p + 1 < b->end)
            w = b->p[0] | (b->p[1] << 8);
        b->p += 2;
        b->buf |= w << (16 - b->left);
        b->left += 16;
    }
}

static ULONG Get(struct Bits *b, LONG n)          /* n <= 16 */
{
    ULONG v;

    if (!n)
        return 0;
    Need(b, n);
    v = b->buf >> (32 - n);
    b->buf <<= n;
    b->left -= n;
    return v;
}

static ULONG GetLong(struct Bits *b, LONG n)      /* n <= 32 */
{
    return n > 16 ? (Get(b, n - 16) << 16) | Get(b, 16) : Get(b, n);
}

/* ---- Huffman trees ------------------------------------------------- */

struct Tree
{
    LONG nsyms;
    UWORD count[17];            /* codes of each length */
    UWORD sorted[MAIN_SYMS];    /* symbols by code */
    UWORD fast[1 << FAST_BITS]; /* symbol << 5 | length; 0xffff: longer */
};

/* canonical codes from the lengths; FALSE if they are no valid code */
static BOOL Build(struct Tree *t, const UBYTE *len, LONG nsyms)
{
    UWORD offs[18], next[17];
    ULONG code = 0;
    LONG i, l;

    t->nsyms = nsyms;
    memset(t->count, 0, sizeof(t->count));
    for (i = 0; i < nsyms; i++)
        t->count[len[i]]++;
    t->count[0] = 0;
    offs[1] = 0;
    for (l = 1; l <= 16; l++)
    {
        offs[l + 1] = offs[l] + t->count[l];
        next[l] = code;
        code = (code + t->count[l]) << 1;
    }
    for (i = 0; i < nsyms; i++)
        if (len[i])
            t->sorted[offs[len[i]]++] = i;

    /* table for codes up to FAST_BITS long */
    for (i = 0; i < (1 << FAST_BITS); i++)
        t->fast[i] = 0xffff;
    for (i = 0; i < nsyms; i++)
    {
        ULONG c, n;

        if (!(l = len[i]))
            continue;
        c = next[l]++;
        if (c >= (1UL << l))
            return FALSE;           /* over-subscribed */
        if (l > FAST_BITS)
            continue;
        c <<= FAST_BITS - l;
        for (n = 1UL << (FAST_BITS - l); n > 0; n--, c++)
            t->fast[c] = (i << 5) | l;
    }
    return TRUE;
}

/* the next symbol, -1 if the bits are no code */
static LONG Decode(struct Bits *b, const struct Tree *t)
{
    ULONG bits, first = 0, index = 0;
    UWORD e;
    LONG l;

    Need(b, 16);
    bits = b->buf >> 16;
    e = t->fast[bits >> (16 - FAST_BITS)];
    if (e != 0xffff)
    {
        b->buf <<= e & 31;
        b->left -= e & 31;
        return e >> 5;
    }
    for (l = 1; l <= 16; l++)
    {
        ULONG c = bits >> (16 - l), n = t->count[l];

        if (c - first < n)
        {
            b->buf <<= l;
            b->left -= l;
            return t->sorted[index + c - first];
        }
        index += n;
        first = (first + n) << 1;
    }
    return -1;
}

/* ---- the decoder --------------------------------------------------- */

struct Lzx
{
    struct Bits b;
    struct Tree pre, main, length, aligned;
    UBYTE mainlen[MAIN_SYMS], lengthlen[LENGTH_SYMS];
    UBYTE prelen[PRETREE_SYMS], alignedlen[ALIGNED_SYMS];
    ULONG base[MAX_SLOTS];
    UBYTE extra[MAX_SLOTS];
    LONG slots;
};

/*
 * lens[first..last-1] through a pretree: 0..16 a new length (the
 * difference to the old one, mod 17), 17/18 runs of zeros, 19 a run of
 * one new length.
 */
static BOOL ReadLengths(struct Lzx *z, UBYTE *lens, LONG first, LONG last)
{
    LONG i;

    for (i = 0; i < PRETREE_SYMS; i++)
        z->prelen[i] = Get(&z->b, 4);
    if (!Build(&z->pre, z->prelen, PRETREE_SYMS))
        return FALSE;
    for (i = first; i < last;)
    {
        LONG c = Decode(&z->b, &z->pre), n;

        if (c < 0)
            return FALSE;
        if (c == 17 || c == 18)
        {
            n = c == 17 ? Get(&z->b, 4) + 4 : Get(&z->b, 5) + 20;
            while (n-- > 0 && i < last)
                lens[i++] = 0;
        }
        else if (c == 19)
        {
            UBYTE v;

            n = Get(&z->b, 1) + 4;
            if ((c = Decode(&z->b, &z->pre)) < 0 || c > 16)
                return FALSE;
            v = (lens[i] + 17 - c) % 17;
            while (n-- > 0 && i < last)
                lens[i++] = v;
        }
        else
        {
            lens[i] = (lens[i] + 17 - c) % 17;
            i++;
        }
    }
    return TRUE;
}

/* undo the x86 call translation of the frame at out (size bytes) */
static void UnTranslate(UBYTE *out, ULONG start, ULONG size, LONG filesize)
{
    UBYTE *p = out + start, *end = p + size - 10;
    LONG cur = start;

    while (p < end)
    {
        LONG abs, rel;

        if (*p++ != 0xe8)
        {
            cur++;
            continue;
        }
        abs = p[0] | (p[1] << 8) | (p[2] << 16) | ((ULONG)p[3] << 24);
        if (abs >= -cur && abs < filesize)
        {
            rel = abs >= 0 ? abs - cur : abs + filesize;
            p[0] = rel;
            p[1] = rel >> 8;
            p[2] = rel >> 16;
            p[3] = rel >> 24;
        }
        p += 4;
        cur += 5;
    }
}

static BOOL Run(struct Lzx *z, UBYTE *out, ULONG outlen)
{
    ULONG pos = 0, frameend = FRAME, r0 = 1, r1 = 1, r2 = 1;
    LONG remaining = 0, type = 0, length = 0, filesize = 0, i;
    ULONG transfrom = ~0UL;      /* first frame with translation */

    if (Get(&z->b, 1))
        filesize = GetLong(&z->b, 32);

    while (pos < outlen)
    {
        if (remaining <= 0)
        {
            /* a pad byte after an odd uncompressed block */
            if (type == 3 && (length & 1))
                z->b.p++;
            type = Get(&z->b, 3);
            length = remaining = (Get(&z->b, 16) << 8) | Get(&z->b, 8);
            if (type == 2)
            {
                for (i = 0; i < ALIGNED_SYMS; i++)
                    z->alignedlen[i] = Get(&z->b, 3);
                if (!Build(&z->aligned, z->alignedlen, ALIGNED_SYMS))
                    return FALSE;
            }
            if (type == 1 || type == 2)
            {
                if (!ReadLengths(z, z->mainlen, 0, NUM_CHARS) ||
                    !ReadLengths(z, z->mainlen, NUM_CHARS,
                                 NUM_CHARS + z->slots * 8) ||
                    !Build(&z->main, z->mainlen, NUM_CHARS + z->slots * 8) ||
                    !ReadLengths(z, z->lengthlen, 0, LENGTH_SYMS) ||
                    !Build(&z->length, z->lengthlen, LENGTH_SYMS))
                    return FALSE;
                /* translation starts with the first block that can
                   hold an E8 byte */
                if (z->mainlen[0xe8] && transfrom == ~0UL)
                    transfrom = pos / FRAME;
            }
            else if (type == 3)
            {
                /* 1..16 bits of padding to a 16 bit boundary, then bytes */
                Need(&z->b, 16);
                if (z->b.left > 16)
                    z->b.p -= 2;
                z->b.buf = 0;
                z->b.left = 0;
                if (z->b.p + 12 > z->b.end)
                    return FALSE;
                r0 = z->b.p[0] | (z->b.p[1] << 8) | (z->b.p[2] << 16) |
                     ((ULONG)z->b.p[3] << 24);
                r1 = z->b.p[4] | (z->b.p[5] << 8) | (z->b.p[6] << 16) |
                     ((ULONG)z->b.p[7] << 24);
                r2 = z->b.p[8] | (z->b.p[9] << 8) | (z->b.p[10] << 16) |
                     ((ULONG)z->b.p[11] << 24);
                z->b.p += 12;
                if (transfrom == ~0UL)
                    transfrom = pos / FRAME;
            }
            else
                return FALSE;
            if (!remaining)
                return FALSE;
        }

        if (type == 3)
        {
            ULONG n = remaining;

            if (n > outlen - pos)
                n = outlen - pos;
            if (z->b.p + n > z->b.end)
                return FALSE;
            memcpy(out + pos, z->b.p, n);
            z->b.p += n;
            pos += n;
            remaining -= n;
            while (frameend <= pos)
                frameend += FRAME;      /* no bits to align */
            continue;
        }

        /* one literal or match of a verbatim or aligned block */
        {
            LONG m = Decode(&z->b, &z->main), len, slot;
            ULONG off;

            if (m < 0)
                return FALSE;
            if (m < NUM_CHARS)
            {
                out[pos++] = m;
                remaining--;
            }
            else
            {
                m -= NUM_CHARS;
                len = m & 7;
                slot = m >> 3;
                if (len == 7)
                {
                    LONG f = Decode(&z->b, &z->length);

                    if (f < 0)
                        return FALSE;
                    len += f;
                }
                len += MIN_MATCH;

                if (slot == 0)
                    off = r0;
                else if (slot == 1)
                {
                    off = r1;
                    r1 = r0;
                    r0 = off;
                }
                else if (slot == 2)
                {
                    off = r2;
                    r2 = r0;
                    r0 = off;
                }
                else
                {
                    LONG ex = z->extra[slot];
                    ULONG v = 0;

                    if (type == 2 && ex >= 3)
                    {
                        LONG a;

                        v = GetLong(&z->b, ex - 3) << 3;
                        if ((a = Decode(&z->b, &z->aligned)) < 0)
                            return FALSE;
                        v += a;
                    }
                    else
                        v = GetLong(&z->b, ex);
                    off = z->base[slot] + v - 2;
                    r2 = r1;
                    r1 = r0;
                    r0 = off;
                }
                if (off > pos || !off || pos + len > outlen)
                    return FALSE;
                {
                    UBYTE *d = out + pos, *s = d - off;

                    pos += len;
                    remaining -= len;
                    while (len-- > 0)
                        *d++ = *s++;
                }
            }
        }

        /* a frame is complete: the bits go on at a 16 bit boundary */
        if (pos >= frameend)
        {
            Get(&z->b, z->b.left & 15);
            while (frameend <= pos)
                frameend += FRAME;
        }
        if (z->b.p > z->b.end + 4)
            return FALSE;               /* read past the data */
    }

    if (filesize && transfrom != ~0UL)
    {
        ULONG f;

        for (f = transfrom; f < 32768 && f * FRAME < outlen; f++)
        {
            ULONG size = outlen - f * FRAME;

            if (size > FRAME)
                size = FRAME;
            if (size > 10)
                UnTranslate(out, f * FRAME, size, filesize);
        }
    }
    return TRUE;
}

BOOL lzx_Decode(const UBYTE *in, ULONG inlen, UBYTE *out, ULONG outlen,
                LONG wbits)
{
    struct Lzx *z;
    LONG i;
    BOOL ok;

    if (wbits < 15 || wbits > 21)
        return FALSE;
    if (!(z = AllocVec(sizeof(*z), MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    z->b.p = in;
    z->b.end = in + inlen;

    /* position slots: base offsets and extra bits */
    for (i = 0; i < MAX_SLOTS; i++)
    {
        z->extra[i] = i < 4 ? 0 : (i < 36 ? i / 2 - 1 : 17);
        z->base[i] = i ? z->base[i - 1] + (1UL << z->extra[i - 1]) : 0;
    }
    z->slots = wbits == 21 ? 50 : wbits == 20 ? 42 : wbits * 2;

    ok = Run(z, out, outlen);
    FreeVec(z);
    return ok;
}
