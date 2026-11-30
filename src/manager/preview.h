#ifndef AATEXTMANAGER_PREVIEW_H
#define AATEXTMANAGER_PREVIEW_H

/*
 * Preview of a font that is not installed yet: sample lines in a few
 * sizes, rendered with FreeType (freetype2.library) into an RGB buffer in
 * the program's own process. The gadget's render hook only copies that
 * buffer to the window (WritePixelArray), so FreeType never runs on
 * Intuition's small stacks. RTG screens (RGB) and palette screens
 * (nearest palette colours, as AAText's "aga on").
 */

#include <exec/types.h>
#include <intuition/intuition.h>
#include <graphics/rastport.h>

#define PV_WIDTH   1280         /* the buffer; the box shows what fits */
#define PV_HEIGHT  192

/* Buffers (and cybergraphics.library if there); FALSE: no preview. */
BOOL pv_Init(void);
void pv_Cleanup(void);

/*
 * Render font file path (face) for screen scr in its text and
 * background colours: an alphabet line and a sentence in a few sizes
 * (texts from the catalog, ISO-8859-9) under a line with the font's
 * family and style name; path NULL clears it. FALSE if the font cannot be
 * read (the box then stays empty).
 */
BOOL pv_Render(struct Screen *scr, const char *path, LONG face,
               const char *alphabet, const char *sentence);

/* Antialiased (default) or one colour, for the next pv_Render(). */
void pv_SetAntialias(BOOL on);

/* Subpixel (LCD) rendering as AAText's "subpixel" setting, for the next
   pv_Render(); RTG screens only, palette screens show it grey. */
enum { PV_SUBPIXEL_OFF, PV_SUBPIXEL_RGB, PV_SUBPIXEL_BGR };
void pv_SetSubpixel(UBYTE mode);

/* Draw the buffer into box of rp (from the render hook). */
void pv_Draw(struct RastPort *rp, LONG left, LONG top, LONG width,
             LONG height, UBYTE bgpen, UBYTE textpen,
             const char *notrtg);

/* Height of the box that shows every line. */
LONG pv_NeededHeight(void);

#endif
