/*
 * freetype2.library - the version string, compiled at every link with
 * LIB_BUILD (the build number) and LIB_DATE (see the Makefile).
 * Version 2.15.0.<build>: FreeType 2.15.0, then AAText's build number.
 * lib_Version/lib_Revision stay 2/15 (lib.h): OpenLibrary checks those.
 */

#include "lib.h"

#ifndef LIB_BUILD
#define LIB_BUILD 0
#endif
#ifndef LIB_DATE
#define LIB_DATE "01.01.2026"
#endif

#define STR2(x) #x
#define STR(x)  STR2(x)

const char LibId[] =
    "$VER: " LIB_NAME " 2.15.0." STR(LIB_BUILD) " (" LIB_DATE ") "
    LIB_FTVER "\r\n";
