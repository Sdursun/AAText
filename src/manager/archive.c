/*
 * AATextManager - one file out of a .zip or .tar.gz archive. See
 * archive.h.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

#include <zlib.h>

#include "archive.h"

#define CHUNK 16384

/* little endian, as .zip stores its numbers */
static ULONG Get16(const UBYTE *p) { return p[0] | (p[1] << 8); }
static ULONG Get32(const UBYTE *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((ULONG)p[3] << 24);
}

struct Arc
{
    BPTR in, out;
    UBYTE *ibuf, *obuf;             /* packed input, inflate output */
    UBYTE *cbuf;                    /* .tar: a file's bytes to write */
    z_stream z;
    BOOL zopen;
    char *error;
    LONG errlen;
};

static BOOL Fail(struct Arc *a, const char *why)
{
    snprintf(a->error, a->errlen, "%s", why);
    return FALSE;
}

static BOOL WriteOut(struct Arc *a, const UBYTE *p, LONG n)
{
    if (n > 0 && Write(a->out, (APTR)p, n) != n)
        return Fail(a, "cannot write the font file");
    return TRUE;
}

/* ---- .zip ---------------------------------------------------------- */

/*
 * csize bytes of entry data from the current position of a->in, stored
 * (method 0) or deflated (8), to a->out; the result must be usize bytes
 * with crc.
 */
static BOOL ZipCopy(struct Arc *a, ULONG method, ULONG csize, ULONG usize,
                    ULONG crc)
{
    ULONG left = csize, done = 0, mycrc = crc32(0L, Z_NULL, 0);
    int zr = Z_OK;

    if (method == 8)
    {
        memset(&a->z, 0, sizeof(a->z));
        if (inflateInit2(&a->z, -MAX_WBITS) != Z_OK)
            return Fail(a, "no memory to unpack");
        a->zopen = TRUE;
    }
    else if (method != 0)
        return Fail(a, "unknown packing method in the .zip");

    while (left > 0 && zr != Z_STREAM_END)
    {
        LONG n = Read(a->in, a->ibuf, left < CHUNK ? left : CHUNK);

        if (n <= 0)
            return Fail(a, "the archive is cut short");
        left -= n;
        if (method == 0)
        {
            mycrc = crc32(mycrc, a->ibuf, n);
            done += n;
            if (!WriteOut(a, a->ibuf, n))
                return FALSE;
            continue;
        }
        a->z.next_in = a->ibuf;
        a->z.avail_in = n;
        do
        {
            LONG got;

            a->z.next_out = a->obuf;
            a->z.avail_out = CHUNK;
            zr = inflate(&a->z, Z_NO_FLUSH);
            if (zr != Z_OK && zr != Z_STREAM_END && zr != Z_BUF_ERROR)
                return Fail(a, "the archive is damaged");
            got = CHUNK - a->z.avail_out;
            mycrc = crc32(mycrc, a->obuf, got);
            done += got;
            if (!WriteOut(a, a->obuf, got))
                return FALSE;
        } while (a->z.avail_out == 0 && zr != Z_STREAM_END);
    }
    if (done != usize || mycrc != crc)
        return Fail(a, "the archive is damaged (checksum)");
    return TRUE;
}

static BOOL Zip(struct Arc *a, const char *member)
{
    LONG size, tail, i, mlen = strlen(member);
    ULONG cdoff, cdsize, entries, n;
    UBYTE *cd, *p, *end, *eocd = NULL;
    BOOL ok = FALSE;

    /* the end of central directory record, in the last 64 KB + 22 */
    Seek(a->in, 0, OFFSET_END);
    size = Seek(a->in, 0, OFFSET_BEGINNING);
    tail = size < CHUNK ? size : CHUNK;
    if (size < 22 || Seek(a->in, size - tail, OFFSET_BEGINNING) < 0 ||
        Read(a->in, a->ibuf, tail) != tail)
        return Fail(a, "not a .zip file");
    for (i = tail - 22; i >= 0; i--)
        if (Get32(a->ibuf + i) == 0x06054b50)
        {
            eocd = a->ibuf + i;
            break;
        }
    if (!eocd)
        return Fail(a, "not a .zip file (no directory)");
    entries = Get16(eocd + 10);
    cdsize = Get32(eocd + 12);
    cdoff = Get32(eocd + 16);
    if (cdoff + cdsize > (ULONG)size || !(cd = AllocVec(cdsize, MEMF_ANY)))
        return Fail(a, "the .zip directory is damaged");
    if (Seek(a->in, cdoff, OFFSET_BEGINNING) < 0 ||
        Read(a->in, cd, cdsize) != (LONG)cdsize)
    {
        FreeVec(cd);
        return Fail(a, "the .zip directory is damaged");
    }

    Fail(a, "the font is not in the archive");
    for (p = cd, end = cd + cdsize, n = 0; n < entries && p + 46 <= end; n++)
    {
        ULONG nlen = Get16(p + 28), xlen = Get16(p + 30), clen = Get16(p + 32);

        if (Get32(p) != 0x02014b50 || p + 46 + nlen > end)
            break;
        if (nlen == (ULONG)mlen && !memcmp(p + 46, member, mlen))
        {
            ULONG method = Get16(p + 10), crc = Get32(p + 16);
            ULONG csize = Get32(p + 20), usize = Get32(p + 24);
            ULONG local = Get32(p + 42);
            UBYTE lh[30];

            /* the data starts after the local header's own name/extra */
            if (Seek(a->in, local, OFFSET_BEGINNING) < 0 ||
                Read(a->in, lh, 30) != 30 || Get32(lh) != 0x04034b50 ||
                Seek(a->in, Get16(lh + 26) + Get16(lh + 28),
                     OFFSET_CURRENT) < 0)
                Fail(a, "the archive is damaged");
            else
                ok = ZipCopy(a, method, csize, usize, crc);
            break;
        }
        p += 46 + nlen + xlen + clen;
    }
    FreeVec(cd);
    return ok;
}

/* ---- .tar.gz ------------------------------------------------------- */

/*
 * The next n bytes of the unpacked stream into dst (dst NULL: skipped),
 * through a->obuf. FALSE at the end or on an error.
 */
static BOOL GzRead(struct Arc *a, UBYTE *dst, ULONG n, ULONG *pos,
                   ULONG *have)
{
    while (n > 0)
    {
        ULONG take;

        if (*pos == *have)
        {
            int zr;

            if (a->z.avail_in == 0)
            {
                LONG got = Read(a->in, a->ibuf, CHUNK);

                if (got <= 0)
                    return Fail(a, "the archive is cut short");
                a->z.next_in = a->ibuf;
                a->z.avail_in = got;
            }
            a->z.next_out = a->obuf;
            a->z.avail_out = CHUNK;
            zr = inflate(&a->z, Z_NO_FLUSH);
            if (zr != Z_OK && zr != Z_STREAM_END && zr != Z_BUF_ERROR)
                return Fail(a, "the archive is damaged");
            *pos = 0;
            *have = CHUNK - a->z.avail_out;
            if (!*have && zr == Z_STREAM_END)
                return Fail(a, "the font is not in the archive");
            continue;
        }
        take = *have - *pos;
        if (take > n)
            take = n;
        if (dst)
        {
            memcpy(dst, a->obuf + *pos, take);
            dst += take;
        }
        *pos += take;
        n -= take;
    }
    return TRUE;
}

/* octal number of a tar header field (leading spaces allowed) */
static ULONG Octal(const UBYTE *p, LONG len)
{
    ULONG v = 0;

    for (; len > 0 && *p == ' '; p++, len--)
        ;
    for (; len > 0 && *p >= '0' && *p <= '7'; p++, len--)
        v = v * 8 + (*p - '0');
    return v;
}

static BOOL TarGz(struct Arc *a, const char *member)
{
    static UBYTE hdr[512];
    static char name[260], longname[256];
    ULONG pos = 0, have = 0;

    memset(&a->z, 0, sizeof(a->z));
    if (inflateInit2(&a->z, 16 + MAX_WBITS) != Z_OK)  /* gzip */
        return Fail(a, "no memory to unpack");
    a->zopen = TRUE;
    longname[0] = 0;

    for (;;)
    {
        ULONG size, skip;
        UBYTE type;

        if (!GzRead(a, hdr, 512, &pos, &have))
            return FALSE;
        if (!hdr[0])
            return Fail(a, "the font is not in the archive");
        size = Octal(hdr + 124, 12);
        type = hdr[156];
        skip = (size + 511) & ~511;

        if (type == 'L')                /* GNU: the next entry's long name */
        {
            ULONG keep = size < sizeof(longname) - 1 ? size
                                                     : sizeof(longname) - 1;

            if (!GzRead(a, (UBYTE *)longname, keep, &pos, &have) ||
                !GzRead(a, NULL, skip - keep, &pos, &have))
                return FALSE;
            longname[keep] = 0;
            continue;
        }
        if (longname[0])
            strcpy(name, longname);
        else if (!memcmp(hdr + 257, "ustar", 5) && hdr[345])
            snprintf(name, sizeof(name), "%.155s/%.100s", hdr + 345, hdr);
        else
            snprintf(name, sizeof(name), "%.100s", hdr);
        longname[0] = 0;

        if ((type == '0' || type == 0) && !strcmp(name, member))
        {
            ULONG left = size;

            while (left > 0)
            {
                ULONG n = left < CHUNK ? left : CHUNK;

                if (!GzRead(a, a->cbuf, n, &pos, &have) ||
                    !WriteOut(a, a->cbuf, n))
                    return FALSE;
                left -= n;
            }
            return TRUE;
        }
        if (!GzRead(a, NULL, skip, &pos, &have))
            return FALSE;
    }
}

/* ---- both ---------------------------------------------------------- */

BOOL arc_Extract(const char *archive, const char *member, const char *dest,
                 char *error, LONG len)
{
    struct Arc a;
    UBYTE magic[4];
    BOOL ok = FALSE;

    memset(&a, 0, sizeof(a));
    a.error = error;
    a.errlen = len;
    error[0] = 0;
    if (!(a.in = Open((CONST_STRPTR)archive, MODE_OLDFILE)))
        return Fail(&a, "cannot open the archive");
    a.ibuf = AllocVec(CHUNK, MEMF_ANY);
    a.obuf = AllocVec(CHUNK, MEMF_ANY);
    a.cbuf = AllocVec(CHUNK, MEMF_ANY);
    if (!a.ibuf || !a.obuf || !a.cbuf)
        Fail(&a, "no memory to unpack");
    else if (Read(a.in, magic, 4) != 4)
        Fail(&a, "the archive is empty");
    else if (!(a.out = Open((CONST_STRPTR)dest, MODE_NEWFILE)))
        Fail(&a, "cannot write the font file");
    else
    {
        Seek(a.in, 0, OFFSET_BEGINNING);
        if (magic[0] == 'P' && magic[1] == 'K')
            ok = Zip(&a, member);
        else if (magic[0] == 0x1f && magic[1] == 0x8b)
            ok = TarGz(&a, member);
        else
            Fail(&a, "not a .zip or .tar.gz file");
    }
    if (a.zopen)
        inflateEnd(&a.z);
    if (a.out && !Close(a.out))
        ok = ok ? Fail(&a, "cannot write the font file") : FALSE;
    if (!ok && a.out)
        DeleteFile((CONST_STRPTR)dest);
    Close(a.in);
    FreeVec(a.ibuf);
    FreeVec(a.obuf);
    FreeVec(a.cbuf);
    return ok;
}
