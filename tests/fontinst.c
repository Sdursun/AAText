/*
 * fontinst - installs a font file the way AATextManager does (its
 * aa_InstallFont), into any fonts directory, for tests that must not
 * touch FONTS:.
 *
 *   fontinst FILE <font file> FONTS <dir/> [LIB <freetype2.library path>]
 *
 * Prints the result and what aa_GetFontInfo found (family, fixed width,
 * the name of the .font/.otag).
 *
 * Build: linked with AATextManager's objects (see the Makefile target
 * fontinst).
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <string.h>

#include "../src/fontinstall.h"

struct Library *FreeType2Base;

int main(void)
{
    static const char *const result[] =
    {
        "OK", "NOTFONT (FreeType cannot read it)", "EXISTS", "COPYFAIL",
        "WRITEFAIL", "EMOJI (colour emoji font, not installed)"
    };
    LONG args[3] = { 0, 0, 0 };
    struct RDArgs *rda;
    struct AAInstall in;
    LONG rc;

    rda = ReadArgs((STRPTR)"FILE/A,FONTS/A,LIB/K", args, NULL);
    if (!rda)
    {
        PrintFault(IoErr(), (STRPTR)"fontinst");
        return RETURN_FAIL;
    }
    FreeType2Base = OpenLibrary((STRPTR)(args[2] ? (char *)args[2] :
                                         "freetype2.library"), 2);
    if (!FreeType2Base)
    {
        printf("fontinst: no freetype2.library 2\n");
        FreeArgs(rda);
        return RETURN_FAIL;
    }
    memset(&in, 0, sizeof(in));
    aa_InstallDefaults(&in);
    in.source = (const char *)args[0];
    in.fonts = (const char *)args[1];
    in.engine = "freetype2";
    in.charset = -1;
    in.overwrite = TRUE;
    rc = aa_InstallFont(&in);
    printf("fontinst: %s -> %s\n", in.source,
           rc >= 0 && rc <= 5 ? result[rc] : "?");
    if (rc == AA_INSTALL_OK)
        printf("  name %s, family \"%s\", fixed %ld, font file %s\n",
               in.name, in.info.family, (long)in.info.fixed, in.fontfile);
    CloseLibrary(FreeType2Base);
    FreeArgs(rda);
    return rc == AA_INSTALL_OK ? RETURN_OK : RETURN_ERROR;
}
