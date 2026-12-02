/*
 * overdraw: draws a label the way IntuiText draws an underscored one,
 * "Save" in JAM1 and then the "S" again, underlined, on top of it; and
 * next to it "Save" alone for comparison. With AAText the S of the
 * first must look like the S of the second (plus the underline).
 * Usage: overdraw [seconds]   (window stays open that long, default 10)
 */
#include <exec/types.h>
#include <intuition/intuition.h>
#include <graphics/text.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <stdlib.h>

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

int main(int argc, char **argv)
{
    struct Window *win;
    struct RastPort *rp;
    LONG secs = argc > 1 ? atol(argv[1]) : 10;
    WORD y;

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
    if (!IntuitionBase || !GfxBase)
        return 20;
    win = OpenWindowTags(NULL, WA_Left, 100, WA_Top, 100, WA_Width, 300,
                         WA_Height, 120, WA_Title, (ULONG)"overdraw",
                         WA_DragBar, TRUE, WA_DepthGadget, TRUE,
                         WA_SmartRefresh, TRUE, TAG_DONE);
    if (!win)
        return 20;
    rp = win->RPort;
    SetAPen(rp, 1);
    SetDrMd(rp, JAM1);
    y = win->BorderTop + 20 + rp->TxBaseline;

    /* left: "Save", then "S" underlined over it */
    Move(rp, 20, y);
    Text(rp, "Save", 4);
    SetSoftStyle(rp, FSF_UNDERLINED, AskSoftStyle(rp));
    Move(rp, 20, y);
    Text(rp, "S", 1);
    SetSoftStyle(rp, 0, AskSoftStyle(rp));

    /* right: "Save" once */
    Move(rp, 150, y);
    Text(rp, "Save", 4);

    /* second row: the same string drawn three times at one place */
    Move(rp, 20, y + 30);
    Text(rp, "Save", 4);
    Move(rp, 20, y + 30);
    Text(rp, "Save", 4);
    Move(rp, 20, y + 30);
    Text(rp, "Save", 4);
    Move(rp, 150, y + 30);
    Text(rp, "Save", 4);

    Printf("window at %ld,%ld, rows at %ld and %ld\n", (LONG)win->LeftEdge,
           (LONG)win->TopEdge, (LONG)y, (LONG)(y + 30));
    Delay(secs * 50);
    CloseWindow(win);
    CloseLibrary((struct Library *)GfxBase);
    CloseLibrary((struct Library *)IntuitionBase);
    return 0;
}
