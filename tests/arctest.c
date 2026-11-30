/*
 * arctest - AATextManager's archive code on the Amiga: takes files out
 * of a .zip, .tar.gz or cabinet (.cab, self-extracting .exe) and prints
 * the size and CRC-32 of each, to compare with the files another tool
 * unpacked on a PC.
 *
 *   arctest ARCHIVE/A,TO/A,MEMBERS/M
 *
 * Build: with src/manager/archive.c, lzx.c and zlib (Makefile: arctest).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include <stdio.h>
#include <string.h>
#include <zlib.h>

#include "../src/manager/archive.h"

struct Device *TimerBase;

int main(void)
{
    LONG args[3] = { 0, 0, 0 };
    struct RDArgs *rda;
    struct timerequest tr;
    STRPTR *m;
    static char dest[256], error[160];
    static UBYTE buf[16384];
    int rc = RETURN_OK;
    ULONG freq;

    rda = ReadArgs((CONST_STRPTR)"ARCHIVE/A,TO/A,MEMBERS/M", args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (CONST_STRPTR)"arctest");
        return RETURN_FAIL;
    }
    if (OpenDevice((CONST_STRPTR)"timer.device", UNIT_ECLOCK,
                   (struct IORequest *)&tr, 0))
        return RETURN_FAIL;
    TimerBase = tr.tr_node.io_Device;
    {
        struct EClockVal e;

        freq = ReadEClock(&e);
    }
    for (m = (STRPTR *)args[2]; m && *m; m++)
    {
        struct EClockVal t0, t1;
        BOOL ok;

        snprintf(dest, sizeof(dest), "%s", (char *)args[1]);
        AddPart((STRPTR)dest, FilePart(*m), sizeof(dest));
        ReadEClock(&t0);
        ok = arc_Extract((char *)args[0], (char *)*m, dest, error,
                         sizeof(error));
        ReadEClock(&t1);
        if (!ok)
        {
            printf("%s: FAILED: %s\n", (char *)*m, error);
            rc = RETURN_ERROR;
            continue;
        }
        {
            BPTR fh = Open((CONST_STRPTR)dest, MODE_OLDFILE);
            ULONG crc = crc32(0L, Z_NULL, 0), size = 0;
            LONG n;

            while (fh && (n = Read(fh, buf, sizeof(buf))) > 0)
            {
                crc = crc32(crc, buf, n);
                size += n;
            }
            if (fh)
                Close(fh);
            printf("%s %lu %08lx %lu ms\n", (char *)*m, (unsigned long)size,
                   (unsigned long)crc,
                   (unsigned long)((t1.ev_lo - t0.ev_lo) / (freq / 1000)));
        }
    }
    arc_FreeCache();
    CloseDevice((struct IORequest *)&tr);
    FreeArgs(rda);
    return rc;
}
