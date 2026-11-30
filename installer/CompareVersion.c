/*
 * CompareVersion - for Install-AAText: is a library in the archive newer
 * than the installed one?
 *
 *   CompareVersion INSTALLED/A,NEW/A,VAR/K
 *
 * Reads the "$VER: name a.b.c.d (date)" strings of both files and
 * compares the numbers part by part, missing parts counting as 0:
 * 2.15 < 2.15.0.5 < 2.15.0.7 < 2.16. The Installer's getversion and
 * copylib see only version.revision (2.15 for all of them), so they
 * cannot tell a new freetype2.library build from an old one.
 *
 * Sets the environment variable VAR (default AAText-libcheck) to
 *   newer   NEW is newer, or INSTALLED is missing or has no version
 *   same    the same version
 *   older   INSTALLED is newer: keep it
 * and always returns 0 (a failing command could stop the Installer).
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <string.h>

#define MAX_PARTS 6

const char Version[] __attribute__((used)) =
    "$VER: CompareVersion 1.1 (30.11.2026)";

/* the numbers of the file's $VER string; FALSE if none */
static BOOL ReadVersion(const char *path, LONG *num)
{
    /* static, not on the stack: the Installer's (run) gives a command a
       4 KB stack, and this buffer alone overflowed it (Software Failure
       80000004, reported with Install-markdown_dt) */
    static UBYTE buf[4096 + 64];
    BPTR fh;
    LONG len, keep = 0, i, n;
    BOOL found = FALSE;

    for (i = 0; i < MAX_PARTS; i++)
        num[i] = 0;
    if (!(fh = Open((CONST_STRPTR)path, MODE_OLDFILE)))
        return FALSE;
    /* read in blocks; the last 64 bytes of a block are kept, so a $VER
       string across two blocks is found too */
    while (!found && (len = Read(fh, buf + keep, 4096)) > 0)
    {
        len += keep;
        for (i = 0; i + 6 <= len; i++)
        {
            UBYTE *p;

            /* '$' apart: a "$VER: " literal here would come before our
               own version string and the Version command would take it */
            if (buf[i] != '$' || memcmp(buf + i + 1, "VER: ", 5))
                continue;
            if (len - i < 64 && len == keep + 4096)
                break;              /* may be cut: next block */
            p = buf + i + 6;
            while (p < buf + len && *p > ' ')
                p++;                /* the name */
            while (p < buf + len && *p == ' ')
                p++;
            for (n = 0; n < MAX_PARTS && p < buf + len &&
                        *p >= '0' && *p <= '9'; n++)
            {
                while (p < buf + len && *p >= '0' && *p <= '9')
                    num[n] = num[n] * 10 + (*p++ - '0');
                if (p < buf + len && *p == '.')
                    p++;
                else
                {
                    n++;
                    break;
                }
            }
            found = n > 0;
            break;
        }
        if (found)
            break;
        keep = len > 64 ? 64 : len;
        memmove(buf, buf + len - keep, keep);
    }
    Close(fh);
    return found;
}

int main(void)
{
    LONG args[3] = { 0, 0, 0 };
    LONG old[MAX_PARTS], new[MAX_PARTS], i;
    struct RDArgs *rda;
    const char *result = "newer", *var = "AAText-libcheck";

    rda = ReadArgs((CONST_STRPTR)"INSTALLED/A,NEW/A,VAR/K", args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (CONST_STRPTR)"CompareVersion");
        return RETURN_OK;
    }
    if (args[2])
        var = (const char *)args[2];
    if (ReadVersion((const char *)args[0], old) &&
        ReadVersion((const char *)args[1], new))
    {
        result = "same";
        for (i = 0; i < MAX_PARTS; i++)
            if (old[i] != new[i])
            {
                result = new[i] > old[i] ? "newer" : "older";
                break;
            }
    }
    SetVar((CONST_STRPTR)var, (CONST_STRPTR)result, -1,
           GVF_GLOBAL_ONLY | LV_VAR);
    FreeArgs(rda);
    return RETURN_OK;
}
