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
#include "lzx.h"

#define CHUNK 16384
#define WRAP  72                /* arc_FindText() line length */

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
    const char *path;               /* the archive's file name */
};

/*
 * The last cabinet folder unpacked: the Microsoft installers keep the
 * four styles of a family in one LZX folder, so the next font of the
 * same installer is copied from here instead of being unpacked again.
 * Known by the archive's name, size and date and the folder's number.
 */
static struct
{
    char path[256];
    ULONG size, folder, outlen;
    struct DateStamp date;
    UBYTE *out;
} cache;

void arc_FreeCache(void)
{
    if (cache.out)
        FreeVec(cache.out);
    memset(&cache, 0, sizeof(cache));
}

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

/* ---- cabinets (.cab, also inside a self-extracting .exe) ----------- */

/* the whole file in memory (AllocVec), NULL if it cannot be read */
static UBYTE *ReadWhole(struct Arc *a, ULONG *size)
{
    UBYTE *buf;
    LONG n;

    Seek(a->in, 0, OFFSET_END);
    n = Seek(a->in, 0, OFFSET_BEGINNING);
    if (n <= 0 || !(buf = AllocVec(n, MEMF_ANY)))
        return NULL;
    if (Read(a->in, buf, n) != n)
    {
        FreeVec(buf);
        return NULL;
    }
    *size = n;
    return buf;
}

/* "MSCF" and four zero bytes: a cabinet header */
static UBYTE *FindCab(UBYTE *buf, ULONG size)
{
    ULONG i;

    for (i = 0; i + 36 <= size; i++)
        if (buf[i] == 'M' && buf[i + 1] == 'S' && buf[i + 2] == 'C' &&
            buf[i + 3] == 'F' && !Get32(buf + i + 4))
            return buf + i;
    return NULL;
}

/* MSZIP: "CK" and a deflate block, each with the output before as its
   dictionary (at most 32 KB) */
static BOOL MsZip(struct Arc *a, const UBYTE *in, ULONG inlen, UBYTE *out,
                  ULONG outlen, const UWORD *ulen, ULONG nblocks)
{
    ULONG b, pos = 0;

    for (b = 0; b < nblocks; b++)
    {
        ULONG clen = in[0] | (in[1] << 8);      /* stored before each */
        int zr;

        in += 2;
        if (clen < 2 || clen > inlen || in[0] != 'C' || in[1] != 'K' ||
            pos + ulen[b] > outlen)
            return Fail(a, "the cabinet is damaged");
        memset(&a->z, 0, sizeof(a->z));
        if (inflateInit2(&a->z, -MAX_WBITS) != Z_OK)
            return Fail(a, "no memory to unpack");
        a->zopen = TRUE;
        if (pos)
            inflateSetDictionary(&a->z, out + pos - (pos < 32768 ? pos : 32768),
                                 pos < 32768 ? pos : 32768);
        a->z.next_in = (UBYTE *)in + 2;
        a->z.avail_in = clen - 2;
        a->z.next_out = out + pos;
        a->z.avail_out = ulen[b];
        zr = inflate(&a->z, Z_FINISH);
        inflateEnd(&a->z);
        a->zopen = FALSE;
        if (zr != Z_STREAM_END || a->z.avail_out)
            return Fail(a, "the cabinet is damaged");
        pos += ulen[b];
        in += clen;
        inlen -= clen + 2;
    }
    return TRUE;
}

static BOOL Cab(struct Arc *a, const char *member)
{
    ULONG size, cabsize, files, nfolders, nfiles, flags, i, pos;
    ULONG rfolder = 0, rdata = 0;
    UBYTE *buf, *cab, *p, *end;
    BOOL ok = FALSE;
    struct DateStamp date;
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);

    memset(&date, 0, sizeof(date));
    if (fib)
    {
        if (ExamineFH(a->in, fib))
            date = fib->fib_Date;
        FreeDosObject(DOS_FIB, fib);
    }
    if (!(buf = ReadWhole(a, &size)))
        return Fail(a, "cannot read the archive");
    if (!(cab = FindCab(buf, size)))
    {
        FreeVec(buf);
        return Fail(a, "no cabinet in the archive");
    }
    end = buf + size;
    cabsize = Get32(cab + 8);
    files = Get32(cab + 16);
    nfolders = Get16(cab + 26);
    nfiles = Get16(cab + 28);
    flags = Get16(cab + 30);
    if (cab + cabsize > end || (flags & 3))
    {
        FreeVec(buf);
        return Fail(a, "the cabinet is damaged or in parts");
    }
    end = cab + cabsize;
    pos = 36;
    if (flags & 4)                      /* reserved areas */
    {
        rfolder = cab[38];
        rdata = cab[39];
        pos = 40 + Get16(cab + 36);
    }

    Fail(a, "the font is not in the archive");
    for (p = cab + files, i = 0; i < nfiles && p + 16 < end; i++)
    {
        ULONG fsize = Get32(p), foff = Get32(p + 4), ifold = Get16(p + 8);
        const char *name = (const char *)p + 16;
        LONG nlen = strlen(name);

        p += 16 + nlen + 1;
        if (strcmp(name, member))
            continue;
        if (ifold >= nfolders)
        {
            Fail(a, "the cabinet is damaged");
            break;
        }
        {
            UBYTE *f = cab + pos + ifold * (8 + rfolder), *d;
            ULONG nblocks = Get16(f + 4), comp = Get16(f + 6), b;
            ULONG inlen = 0, outlen = 0;
            UBYTE *in, *out, *q;
            UWORD *ulen;

            /* the folder's data blocks: sizes first, then the data joined */
            for (d = cab + Get32(f), b = 0; b < nblocks; b++)
            {
                if (d + 8 + rdata > end)
                    break;
                inlen += Get16(d + 4);
                outlen += Get16(d + 6);
                d += 8 + rdata + Get16(d + 4);
            }
            if (b < nblocks || d > end || foff + fsize > outlen)
            {
                Fail(a, "the cabinet is damaged");
                break;
            }
            if (cache.out && cache.size == size && cache.folder == ifold &&
                cache.outlen == outlen && !strcmp(cache.path, a->path) &&
                !CompareDates(&cache.date, &date))
            {
                ok = WriteOut(a, cache.out + foff, fsize);  /* unpacked before */
                break;
            }
            in = AllocVec(inlen + 2 * nblocks + 2, MEMF_ANY | MEMF_CLEAR);
            out = AllocVec(outlen ? outlen : 1, MEMF_ANY);
            ulen = AllocVec(nblocks * sizeof(UWORD) + 2, MEMF_ANY);
            if (!in || !out || !ulen)
                Fail(a, "no memory to unpack");
            else
            {
                /* MSZIP keeps each block's size in front of it; LZX and
                   stored data are one stream */
                for (q = in, d = cab + Get32(f), b = 0; b < nblocks; b++)
                {
                    ULONG c = Get16(d + 4);

                    ulen[b] = Get16(d + 6);
                    if ((comp & 15) == 1)
                    {
                        *q++ = c;
                        *q++ = c >> 8;
                    }
                    memcpy(q, d + 8 + rdata, c);
                    q += c;
                    d += 8 + rdata + c;
                }
                switch (comp & 15)
                {
                case 0:
                    memcpy(out, in, outlen < inlen ? outlen : inlen);
                    ok = inlen == outlen;
                    if (!ok)
                        Fail(a, "the cabinet is damaged");
                    break;
                case 1:
                    ok = MsZip(a, in, q - in, out, outlen, ulen, nblocks);
                    break;
                case 3:
                    ok = lzx_Decode(in, inlen, out, outlen, (comp >> 8) & 31);
                    if (!ok)
                        Fail(a, "the cabinet is damaged (LZX)");
                    break;
                default:
                    Fail(a, "unknown packing method in the cabinet");
                }
                if (ok)
                    ok = WriteOut(a, out + foff, fsize);
                /* kept for the other fonts of this folder */
                if (ok && strlen(a->path) < sizeof(cache.path))
                {
                    arc_FreeCache();
                    strcpy(cache.path, a->path);
                    cache.size = size;
                    cache.date = date;
                    cache.folder = ifold;
                    cache.outlen = outlen;
                    cache.out = out;
                    out = NULL;
                }
            }
            FreeVec(in);
            FreeVec(out);
            FreeVec(ulen);
        }
        break;
    }
    FreeVec(buf);
    return ok;
}

BOOL arc_FindText(const char *archive, const char *marker, const char *dest)
{
    struct Arc a;
    char error[8];
    UBYTE *buf, *p, *s, *e;
    ULONG size, mlen = strlen(marker);
    BPTR fh;
    BOOL ok = FALSE;

    memset(&a, 0, sizeof(a));
    a.error = error;
    a.errlen = sizeof(error);
    if (!(a.in = Open((CONST_STRPTR)archive, MODE_OLDFILE)))
        return FALSE;
    buf = ReadWhole(&a, &size);
    Close(a.in);
    if (!buf)
        return FALSE;
    for (p = buf; p + mlen <= buf + size; p++)
        if (*p == (UBYTE)marker[0] && !memcmp(p, marker, mlen))
            break;
    if (p + mlen <= buf + size && (fh = Open((CONST_STRPTR)dest, MODE_NEWFILE)))
    {
        /* from the marker to the NUL after it, without the CRs; lines
           (Windows' paragraphs) wrapped at spaces to WRAP columns */
        char line[WRAP + 2];
        LONG n = 0;

        for (s = p, e = p; e < buf + size && *e; e++)
            ;
        ok = TRUE;
        for (; s <= e && ok; s++)
        {
            UBYTE c = s < e ? *s : '\n';

            if (c == '\r')
                continue;
            if (c == '\t')
                c = ' ';
            if (c != '\n')
                line[n++] = c;
            if (c == '\n' || n == WRAP + 1)
            {
                LONG cut = n, k;

                if (c != '\n')
                    for (k = n - 1; k > 0; k--)
                        if (line[k] == ' ')
                        {
                            cut = k;
                            break;
                        }
                ok = FWrite(fh, line, 1, cut) == cut && FPutC(fh, '\n') >= 0;
                /* the rest (after the space) starts the next line */
                k = cut < n && line[cut] == ' ' ? cut + 1 : cut;
                memmove(line, line + k, n - k);
                n -= k;
            }
        }
        if (!Close(fh))
            ok = FALSE;
    }
    FreeVec(buf);
    return ok;
}

/* ---- all ----------------------------------------------------------- */

BOOL arc_Extract(const char *archive, const char *member, const char *dest,
                 char *error, LONG len)
{
    struct Arc a;
    UBYTE magic[4];
    BOOL ok = FALSE;

    memset(&a, 0, sizeof(a));
    a.error = error;
    a.errlen = len;
    a.path = archive;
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
        else if ((magic[0] == 'M' && magic[1] == 'Z') ||
                 (magic[0] == 'M' && magic[1] == 'S' && magic[2] == 'C' &&
                  magic[3] == 'F'))
            ok = Cab(&a, member);
        else
            Fail(&a, "not a .zip, .tar.gz or .cab file");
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
