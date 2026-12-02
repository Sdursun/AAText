#ifndef AATEXT_PATCH_H
#define AATEXT_PATCH_H

#include <exec/types.h>
#include <exec/semaphores.h>
#include <graphics/gfxbase.h>

/*
 * The permanent patch block (template in permstub.s). It is allocated by
 * the first AAText after boot, never freed and found again through its
 * public semaphore. The vectors of the four functions point at the stubs
 * inside it from then on; AAText only sets and clears the hook pointers.
 * The layout is shared with permstub.s and with every later AAText that
 * finds the block, so fields are only ever added in the reserved space,
 * with a new version number when the stubs themselves change.
 */
#define AA_PATCH_NAME     "AAText.patch"
#define AA_PATCH_MAGIC    0x41415450    /* 'AATP' */
#ifndef AA_PATCH_VERSION         /* -D for testing the mismatch path */
#define AA_PATCH_VERSION  1
#endif
#define AA_PATCH_FUNCS    4             /* Text, TextLength, TextExtent, TextFit */

struct AAPatchBlock
{
    struct SignalSemaphore sem;         /* ln_Name = name[] */
    UWORD           pad;
    ULONG           magic;              /* AA_PATCH_MAGIC */
    UWORD           version;            /* AA_PATCH_VERSION */
    UWORD           size;               /* bytes, code included */
    volatile LONG   usecount;           /* tasks inside a hook */
    APTR volatile   hook[AA_PATCH_FUNCS];   /* NULL: call the original */
    APTR            orig[AA_PATCH_FUNCS];   /* from SetFunction() */
    UWORD           entry[AA_PATCH_FUNCS];  /* stub offsets in the block */
    struct Task    *owner;              /* AAText process using it, or NULL */
    ULONG           reserved[7];
    char            name[16];
    /* the stub code follows */
};

/* aa_Install() results */
#define AA_INST_OK        0
#define AA_INST_NOMEM     1
#define AA_INST_VERSION   2     /* a block of another version is in memory */
#define AA_INST_BUSY      3     /* another AAText still uses the block */

/*
 * Attach to the patch block (creating it and patching graphics.library
 * on the first start after boot) and activate the Text() hook, with
 * measuring also the TextLength(), TextExtent() and TextFit() hooks
 * (real metrics mode). Returns AA_INST_...
 */
LONG aa_Install(struct GfxBase *gfx, BOOL measuring);

/*
 * Deactivate the hooks and wait until no task executes our code any
 * more; the program may then exit. The stubs stay in memory and pass
 * every call straight to the original functions until AAText starts
 * again. Always succeeds.
 */
void aa_Remove(void);

/* For the STATUS message. */
BOOL aa_MeasuringPatched(void); /* TextLength() etc. hooked too */

/* What "AAText STATUS" shows about the block; works without aa_Install(). */
struct AAPatchInfo
{
    APTR    block;      /* NULL: no block in memory */
    UWORD   version;    /* its layout version */
    UWORD   size;
    BOOL    active;     /* an AAText has its Text() hook set */
    LONG    vectors;    /* how many of the four vectors point at its stubs,
                           -1 if the version is not ours */
};

void aa_PatchInfo(struct GfxBase *gfx, struct AAPatchInfo *pi);

#endif
