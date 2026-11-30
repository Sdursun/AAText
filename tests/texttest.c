/*
 * texttest - opens a window on the Workbench screen and draws sample
 * lines with Text() in the given font, for testing AAText with any font
 * without changing the system's font preferences.
 *
 *   texttest <name.font> <size> [seconds] [style] [text] [pubscreen]
 *
 * style: optional letters b (bold), i (italic), u (underlined), applied
 * to the last line with SetSoftStyle(); j draws all lines in JAM2 with
 * pen 1 on pen 2 (the background cell is filled). The window closes after the
 * given number of seconds (default 10), with its close gadget or Ctrl-C. "text"
 * replaces the first line ("-": the default text; "-e2": all three lines
 * in Amiga-E2, Czech and Slovak, for "charset amiga-e2"; "-gr": Greek in
 * Windows-1253, for "charset windows-1253"). "pubscreen" opens the
 * window on that public screen instead of the Workbench, e.g. AATEST
 * from tests/pubscreen.c for palette (AGA) screens. After each line,
 * cp_x is checked against TextLength() and marked with a short line
 * (pen 3).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/types.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/diskfont.h>

struct Library *DiskfontBase;

/* ISO-8859-9 text (this file is UTF-8; the bytes are written as escapes) */
static const char *const lines[] =
{
    "The quick brown fox jumps over the lazy dog",
    "Pijamal\xFD hasta ya\xF0\xFDz \xFE" "of\xF6re \xE7" "abucak g\xFCvendi.",
    "\xC7\xD0\xDD\xD6\xDE\xDC \xE7\xF0\xFD\xF6\xFE\xFC 0123456789 (illustrate) WAVE mmm",
};

/* Windows-1253 (Greek), for "charset windows-1253" from LIBS:Charsets:
   text "-gr" */
static const char *const lines_gr[] =
{
    "\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1 \xEA\xFC\xF3\xEC\xE5, \xE5\xEB\xEB\xE7\xED\xE9\xEA\xDC \xE3\xF1\xDC\xEC\xEC\xE1\xF4\xE1",
    "\xC1\xC2\xC3\xC4\xC5\xC6\xC7\xC8\xC9\xCA\xCB\xCC\xCD\xCE\xCF\xD0\xD1\xD3\xD4\xD5\xD6\xD7\xD8\xD9 \xA2\xB8\xB9\xBA\xBC\xBE\xBF",
    "\xE1\xE2\xE3\xE4\xE5\xE6\xE7\xE8\xE9\xEA\xEB\xEC\xED\xEE\xEF\xF0\xF1\xF2\xF3\xF4\xF5\xF6\xF7\xF8\xF9 \xDC\xDD\xDE\xDF\xFC\xFD\xFE \xFA\xFB",
};

/* Amiga-E2 (Czech and Slovak), for "charset amiga-e2": text "-e2" */
static const char *const lines_e2[] =
{
    "P\xEA\xEDli\xEE \xF9lu\xEFou\xE7k\xFD k\xFB\xF1 \xFAp\xEBl \xF0\xE1"
        "belsk\xE9 \xF3" "dy",
    "K\xE8" "de\xE3 \xEE\xEF" "astn\xFD" "ch \xF0" "at\xE3ov u\xE7\xED pri "
        "\xFAst\xED V\xE1hu m\xE2kveho ko\xF1" "a",
    "\xC7\xCA\xCE\xD9\xCF\xD0\xD1\xC3\xC2\xDB\xCB \xE7\xEA\xEE\xF9\xEF\xF0"
        "\xF1\xE3\xE2\xFB\xEB \xF4\xE4\xE8 \xAAquote\xBA \xDE \xFE",
};

int main(int argc, char **argv)
{
    struct TextAttr ta;
    struct TextFont *tf;
    struct Window *win;
    struct RastPort *rp;
    ULONG style = 0;
    BOOL jam2 = FALSE;
    int secs, i, y, w = 0;

    if (argc < 3)
    {
        printf("usage: texttest <name.font> <size> [seconds] [style]\n");
        return 10;
    }
    secs = argc > 3 ? atoi(argv[3]) : 10;
    if (argc > 4)
    {
        if (strchr(argv[4], 'b')) style |= FSF_BOLD;
        if (strchr(argv[4], 'i')) style |= FSF_ITALIC;
        if (strchr(argv[4], 'u')) style |= FSF_UNDERLINED;
        if (strchr(argv[4], 'j')) jam2 = TRUE;
    }

    DiskfontBase = OpenLibrary((CONST_STRPTR)"diskfont.library", 36);
    if (!DiskfontBase)
        return 20;
    ta.ta_Name = (STRPTR)argv[1];
    ta.ta_YSize = atoi(argv[2]);
    ta.ta_Style = 0;
    ta.ta_Flags = 0;
    tf = OpenDiskFont(&ta);
    if (!tf)
    {
        printf("cannot open %s %s\n", argv[1], argv[2]);
        CloseLibrary(DiskfontBase);
        return 10;
    }

    win = OpenWindowTags(NULL,
                         WA_Left, 20, WA_Top, argc > 6 ? 20 : 200,
                         WA_InnerWidth, argc > 6 ? 560 : 640,
                         argc > 6 ? WA_PubScreenName : TAG_IGNORE,
                             (ULONG)(argc > 6 ? argv[6] : NULL),
                         WA_InnerHeight, (tf->tf_YSize + 6) * 4 + 8,
                         WA_Title, (ULONG)argv[1],
                         WA_DragBar, TRUE, WA_DepthGadget, TRUE,
                         WA_CloseGadget, TRUE, WA_Activate, TRUE,
                         WA_SmartRefresh, TRUE,
                         WA_IDCMP, IDCMP_CLOSEWINDOW,
                         TAG_DONE);
    if (!win)
    {
        CloseFont(tf);
        CloseLibrary(DiskfontBase);
        return 20;
    }
    rp = win->RPort;
    SetFont(rp, tf);
    SetAPen(rp, 1);
    SetDrMd(rp, jam2 ? JAM2 : JAM1);
    SetBPen(rp, 2);

    y = win->BorderTop + 4 + tf->tf_Baseline;
    for (i = 0; i < 3; i++)
    {
        BOOL e2 = argc > 5 && !strcmp(argv[5], "-e2");
        BOOL gr = argc > 5 && !strcmp(argv[5], "-gr");
        const char *s = e2 ? lines_e2[i] : gr ? lines_gr[i] :
                        (i == 0 && argc > 5 && strcmp(argv[5], "-")) ?
                        argv[5] : lines[i];
        LONG x0 = win->BorderLeft + 8, tl;

        if (i == 2 && style)
            SetSoftStyle(rp, style, AskSoftStyle(rp));
        Move(rp, x0, y);
        Text(rp, (CONST_STRPTR)s, strlen(s));
        tl = TextLength(rp, (CONST_STRPTR)s, strlen(s));
        if (rp->cp_x != x0 + tl)
            printf("line %d: cp_x moved %d, TextLength %ld\n", i + 1,
                   rp->cp_x - (int)x0, (long)tl);
        SetAPen(rp, 3);
        Move(rp, rp->cp_x, y + 2);
        Draw(rp, rp->cp_x, y + 4);
        SetAPen(rp, 1);
        if (tl > w)
            w = tl;
        y += tf->tf_YSize + 6;
    }
    printf("%s %d: drawn, widest line %d pixels\n", argv[1], tf->tf_YSize, w);

    for (i = 0; i < secs * 10; i++)
    {
        struct IntuiMessage *m = (struct IntuiMessage *)GetMsg(win->UserPort);

        if (m)
        {
            ReplyMsg((struct Message *)m);
            break;
        }
        if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
            break;
        Delay(5);
    }

    CloseWindow(win);
    CloseFont(tf);
    CloseLibrary(DiskfontBase);
    return 0;
}
