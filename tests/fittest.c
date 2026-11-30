/*
 * fittest - TextLength(), TextExtent() and TextFit() of strings in the
 * Workbench screen's font, as a gadget sizes and cuts its label: does
 * the string fit the width TextLength() gives it?
 *
 *   fittest TEXT/M
 */

#include <exec/types.h>
#include <graphics/text.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/diskfont.h>

#include <stdio.h>
#include <string.h>

struct Library *DiskfontBase;

int main(void)
{
    LONG args[1] = { 0 };
    struct RDArgs *rda = ReadArgs((CONST_STRPTR)"TEXT/M", args, NULL);
    struct Screen *scr;
    struct TextFont *tf;
    struct RastPort rp;
    STRPTR *t;

    if (!rda)
        return 20;
    DiskfontBase = OpenLibrary((CONST_STRPTR)"diskfont.library", 36);
    scr = LockPubScreen(NULL);
    if (!scr || !DiskfontBase)
        return 20;
    tf = OpenDiskFont(scr->Font);
    printf("font %s %d\n", scr->Font->ta_Name, scr->Font->ta_YSize);
    InitRastPort(&rp);
    SetFont(&rp, tf);
    for (t = (STRPTR *)args[0]; t && *t; t++)
    {
        struct TextExtent te, fe;
        LONG len = strlen((char *)*t), w = TextLength(&rp, *t, len), fit;

        TextExtent(&rp, *t, len, &te);
        fit = TextFit(&rp, *t, len, &fe, NULL, 1, w, 32767);
        printf("\"%s\": length %ld, extent %d..%d (width %d), fit %ld of %ld"
               " in %ld (fit extent %d..%d)\n", (char *)*t, (long)w,
               te.te_Extent.MinX, te.te_Extent.MaxX, te.te_Width,
               (long)fit, (long)len, (long)w, fe.te_Extent.MinX,
               fe.te_Extent.MaxX);
    }
    CloseFont(tf);
    UnlockPubScreen(NULL, scr);
    CloseLibrary(DiskfontBase);
    FreeArgs(rda);
    return 0;
}
