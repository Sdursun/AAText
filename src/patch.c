/*
 * AAText - patch installation, removal and the C side of the hook.
 */

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/tasks.h>
#include <graphics/rastport.h>
#include <graphics/gfxbase.h>
#include <graphics/text.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stddef.h>
#include <string.h>

#include "patch.h"
#include "render.h"
#include "metrics.h"
#include "debug.h"

#define AA_MAX_TASKS 32

/* permstub.s */
extern UBYTE aa_PermBlock[], aa_PermBlockEnd[];
extern UBYTE aa_PermText[], aa_PermTextLength[], aa_PermTextExtent[],
             aa_PermTextFit[];

/* stub.s */
extern LONG aa_CallTextLength(APTR fn, struct RastPort *rp, CONST_STRPTR s,
                              LONG count, struct GfxBase *gfx);
extern LONG aa_CallTextExtent(APTR fn, struct RastPort *rp, CONST_STRPTR s,
                              LONG count, struct TextExtent *te,
                              struct GfxBase *gfx);
extern ULONG aa_CallTextFit(APTR fn, struct RastPort *rp, CONST_STRPTR s,
                            LONG len, struct TextExtent *te,
                            const struct TextExtent *cte, LONG dir,
                            LONG bitwidth, LONG bitheight,
                            struct GfxBase *gfx);

/* permstub.s must lay out its template like struct AAPatchBlock */
typedef char aa_check_use[offsetof(struct AAPatchBlock, usecount) == 56 ? 1 : -1];
typedef char aa_check_hook[offsetof(struct AAPatchBlock, hook) == 60 ? 1 : -1];
typedef char aa_check_orig[offsetof(struct AAPatchBlock, orig) == 76 ? 1 : -1];
typedef char aa_check_size[sizeof(struct AAPatchBlock) == 148 ? 1 : -1];

static struct AAPatchBlock *aa_Block;
static BOOL aa_Measuring;

/* Tasks currently inside the hook, for reentrancy protection. */
static struct Task *aa_BusyTasks[AA_MAX_TASKS];

#ifdef DEBUG
/*
 * Per-task statistics: which tasks call Text(), whether they are DOS
 * processes and how much stack they have left. Printed on removal.
 */
#define AA_MAX_STATS 64

struct TaskStat
{
    struct Task *task;
    char         name[24];
    UBYTE        type;          /* NT_TASK or NT_PROCESS */
    ULONG        calls;
    ULONG        stacksize;
    LONG         minfree;       /* lowest free stack seen, -1 = unknown */
};

static struct TaskStat aa_Stats[AA_MAX_STATS];
static ULONG aa_CallCount;
static ULONG aa_StatsOverflow;

static void CopyName(char *dst, const char *src, int size)
{
    int i;

    if (!src)
        src = "?";
    for (i = 0; i < size - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

static void RecordCall(struct Task *me)
{
    struct TaskStat *st = NULL;
    UBYTE *sp = (UBYTE *)&st;   /* approximate current stack pointer */
    LONG spfree;
    int i;

    if (sp >= (UBYTE *)me->tc_SPLower && sp <= (UBYTE *)me->tc_SPUpper)
        spfree = sp - (UBYTE *)me->tc_SPLower;
    else
        spfree = -1;

    aa_CallCount++;

    Forbid();
    for (i = 0; i < AA_MAX_STATS; i++)
    {
        if (aa_Stats[i].task == me)
        {
            st = &aa_Stats[i];
            break;
        }
        if (!aa_Stats[i].task)
        {
            st = &aa_Stats[i];
            st->task = me;
            CopyName(st->name, me->tc_Node.ln_Name, sizeof(st->name));
            st->type = me->tc_Node.ln_Type;
            st->stacksize = (UBYTE *)me->tc_SPUpper - (UBYTE *)me->tc_SPLower;
            st->minfree = spfree;
            Permit();
            kprintf("AAText: new caller \"%s\" %s stack=%ld free=%ld\n",
                    st->name, st->type == NT_PROCESS ? "process" : "TASK",
                    st->stacksize, spfree);
            Forbid();
            break;
        }
    }
    if (st)
    {
        st->calls++;
        if (spfree >= 0 && (st->minfree < 0 || spfree < st->minfree))
            st->minfree = spfree;
    }
    else
        aa_StatsOverflow++;
    Permit();
}

static void PrintStats(void)
{
    int i;

    kprintf("AAText: --- Text() callers: %ld calls total ---\n", aa_CallCount);
    kprintf("AAText: %-24s %-7s %8s %8s %8s\n",
            (ULONG)"task", (ULONG)"type", (ULONG)"calls",
            (ULONG)"stack", (ULONG)"minfree");
    for (i = 0; i < AA_MAX_STATS && aa_Stats[i].task; i++)
    {
        struct TaskStat *st = &aa_Stats[i];

        kprintf("AAText: %-24s %-7s %8ld %8ld %8ld\n",
                (ULONG)st->name,
                (ULONG)(st->type == NT_PROCESS ? "process" : "TASK"),
                st->calls, st->stacksize, st->minfree);
    }
    if (aa_StatsOverflow)
        kprintf("AAText: (%ld calls from tasks not in table)\n",
                aa_StatsOverflow);
}
#endif

/*
 * Patched graphics.library functions. All four vectors point at the
 * permanent stubs; Text() is always hooked, the three measuring
 * functions only when a font uses real metrics.
 */
enum { P_TEXT, P_TEXTLENGTH, P_TEXTEXTENT, P_TEXTFIT, P_COUNT };

static const WORD patch_lvo[P_COUNT] = { -60, -54, -690, -696 };
#ifdef DEBUG
static const char *const patch_name[P_COUNT] =
{
    "Text", "TextLength", "TextExtent", "TextFit"
};
#endif
static UBYTE *const patch_stub[P_COUNT] =
{
    aa_PermText, aa_PermTextLength, aa_PermTextExtent, aa_PermTextFit
};
static APTR aa_Orig[P_COUNT];   /* copy of aa_Block->orig[] */

/*
 * Call the original Text() (or whatever was in the vector before us)
 * with its register arguments.
 */
static inline void CallOrigText(struct RastPort *rp, CONST_STRPTR string,
                                LONG count, struct GfxBase *gfx)
{
    register struct RastPort *_a1 __asm("a1") = rp;
    register CONST_STRPTR     _a0 __asm("a0") = string;
    register LONG             _d0 __asm("d0") = count;
    register struct GfxBase  *_a6 __asm("a6") = gfx;

    __asm volatile ("jsr (%4)"
                    : "+r" (_d0), "+r" (_a0), "+r" (_a1)
                    : "r" (_a6), "a" (aa_Orig[P_TEXT])
                    : "d1", "cc", "memory");
}

/*
 * Mark the task as being inside the hook. Returns FALSE if it already
 * is (we were re-entered through a function we called ourselves) or if
 * the table is full; the caller must then pass straight through.
 */
static BOOL EnterTask(struct Task *me)
{
    struct Task **freeslot = NULL;
    int i;

    Forbid();
    for (i = 0; i < AA_MAX_TASKS; i++)
    {
        if (aa_BusyTasks[i] == me)
        {
            Permit();
            return FALSE;
        }
        if (!aa_BusyTasks[i] && !freeslot)
            freeslot = &aa_BusyTasks[i];
    }
    if (freeslot)
        *freeslot = me;
    Permit();

    return freeslot != NULL;
}

static void LeaveTask(struct Task *me)
{
    int i;

    /* A single aligned long write is atomic, no Forbid() needed. */
    for (i = 0; i < AA_MAX_TASKS; i++)
    {
        if (aa_BusyTasks[i] == me)
        {
            aa_BusyTasks[i] = NULL;
            break;
        }
    }
}

/* Called from the permanent Text() stub with the original register arguments. */
void aa_TextHook(struct RastPort *rp, CONST_STRPTR string, LONG count,
                 struct GfxBase *gfx)
{
    struct Task *me = FindTask(NULL);

    if (!EnterTask(me))
    {
        CallOrigText(rp, string, count, gfx);
        return;
    }

#ifdef DEBUG
    RecordCall(me);
#endif

    if (!aa_RenderText(rp, string, (UWORD)count, me))
        CallOrigText(rp, string, count, gfx);

    LeaveTask(me);
}

/*
 * Measuring hooks. They decide by font only (see aa_RealMetrics()), call
 * no patched function and never wait on graphics locks, so they need no
 * reentrancy tracking.
 */
LONG aa_TextLengthHook(struct RastPort *rp, CONST_STRPTR string, LONG count,
                       struct GfxBase *gfx)
{
    struct AAMetricsCtx m;

    if (aa_RealMetrics(rp, FindTask(NULL), &m))
        return aa_MLength(&m, string, (UWORD)count);
    return aa_CallTextLength(aa_Orig[P_TEXTLENGTH], rp, string, count, gfx);
}

LONG aa_TextExtentHook(struct RastPort *rp, CONST_STRPTR string, LONG count,
                       struct TextExtent *te, struct GfxBase *gfx)
{
    struct AAMetricsCtx m;

    if (aa_RealMetrics(rp, FindTask(NULL), &m))
    {
        aa_MExtent(&m, string, (UWORD)count, te);
        return te->te_Width;
    }
    return aa_CallTextExtent(aa_Orig[P_TEXTEXTENT], rp, string, count, te,
                             gfx);
}

ULONG aa_TextFitHook(struct RastPort *rp, CONST_STRPTR string, LONG len,
                     struct TextExtent *te, const struct TextExtent *cte,
                     LONG dir, LONG bitwidth, LONG bitheight,
                     struct GfxBase *gfx)
{
    struct AAMetricsCtx m;

    if (aa_RealMetrics(rp, FindTask(NULL), &m))
        return aa_MFit(&m, string, (UWORD)len, te, cte, (WORD)dir,
                       (UWORD)bitwidth, (UWORD)bitheight);
    return aa_CallTextFit(aa_Orig[P_TEXTFIT], rp, string, len, te, cte, dir,
                          bitwidth, bitheight, gfx);
}

/*
 * Create the permanent block: copy the template, register it and point
 * the vectors at it. Called in Forbid(); the hooks are still NULL, so
 * every call is passed straight through from the first moment on.
 */
static struct AAPatchBlock *CreateBlock(struct GfxBase *gfx)
{
    ULONG size = aa_PermBlockEnd - aa_PermBlock;
    struct AAPatchBlock *b;
    LONG i;

    b = AllocMem(size, MEMF_PUBLIC);
    if (!b)
        return NULL;
    CopyMem(aa_PermBlock, b, size);
    b->magic = AA_PATCH_MAGIC;
    b->version = AA_PATCH_VERSION;
    b->size = (UWORD)size;
    b->usecount = 0;
    for (i = 0; i < P_COUNT; i++)
    {
        b->hook[i] = NULL;
        b->entry[i] = (UWORD)(patch_stub[i] - aa_PermBlock);
    }
    b->owner = NULL;
    strcpy(b->name, AA_PATCH_NAME);
    CacheClearU();

    /* orig[] must be valid before the first caller arrives: Forbid() */
    for (i = 0; i < P_COUNT; i++)
        b->orig[i] = SetFunction((struct Library *)gfx, patch_lvo[i],
                                 (APTR)((UBYTE *)b + b->entry[i]));
    CacheClearU();

    memset(&b->sem, 0, sizeof(b->sem));
    b->sem.ss_Link.ln_Name = b->name;
    b->sem.ss_Link.ln_Pri = 0;
    AddSemaphore(&b->sem);  /* also initialises it */
    return b;
}

LONG aa_Install(struct GfxBase *gfx, BOOL measuring)
{
    struct AAPatchBlock *b;
    BOOL created = FALSE;
    LONG i;

    Forbid();
    b = (struct AAPatchBlock *)FindSemaphore((STRPTR)AA_PATCH_NAME);
    if (b)
    {
        if (b->magic != AA_PATCH_MAGIC || b->version != AA_PATCH_VERSION)
        {
            Permit();
            return AA_INST_VERSION;
        }
        if (b->owner)
        {
            Permit();
            return AA_INST_BUSY;
        }
    }
    else
    {
        b = CreateBlock(gfx);
        if (!b)
        {
            Permit();
            return AA_INST_NOMEM;
        }
        created = TRUE;
    }
    for (i = 0; i < P_COUNT; i++)
        aa_Orig[i] = b->orig[i];
    aa_Block = b;
    aa_Measuring = measuring;
    b->owner = FindTask(NULL);
    /* the hooks go live last, all in one Forbid() */
    b->hook[P_TEXT] = (APTR)aa_TextHook;
    if (measuring)
    {
        b->hook[P_TEXTLENGTH] = (APTR)aa_TextLengthHook;
        b->hook[P_TEXTEXTENT] = (APTR)aa_TextExtentHook;
        b->hook[P_TEXTFIT] = (APTR)aa_TextFitHook;
    }
    Permit();

    D(("AAText: patch block at %lx (%s), measuring %ld\n", (ULONG)b,
       (ULONG)(created ? "new" : "found"), (LONG)measuring));
    for (i = 0; i < P_COUNT; i++)
        D(("AAText: %s() stub %lx, original at %lx\n",
           (ULONG)patch_name[i], (ULONG)((UBYTE *)b + b->entry[i]),
           (ULONG)b->orig[i]));
    (void)created;
    return AA_INST_OK;
}

void aa_Remove(void)
{
    struct AAPatchBlock *b = aa_Block;
    LONG i;

    if (!b)
        return;
    Forbid();
    for (i = 0; i < P_COUNT; i++)
        b->hook[i] = NULL;
    Permit();

    /*
     * New callers pass straight through now. Wait for those still in a
     * hook; once the counter is 0 nobody can be in our code: the stubs
     * raise it before they read the hook pointer and lower it only after
     * the hook has returned to them.
     */
    while (b->usecount)
        Delay(2);

    Forbid();
    b->owner = NULL;
    Permit();
    aa_Block = NULL;

#ifdef DEBUG
    PrintStats();
    aa_PrintRenderStats();
#endif
    D(("AAText: hooks removed, stubs stay at %lx\n", (ULONG)b));
}

BOOL aa_MeasuringPatched(void)
{
    return aa_Measuring;
}

void aa_PatchInfo(struct GfxBase *gfx, struct AAPatchInfo *pi)
{
    struct AAPatchBlock *b;
    LONG i;

    memset(pi, 0, sizeof(*pi));
    Forbid();
    b = (struct AAPatchBlock *)FindSemaphore((STRPTR)AA_PATCH_NAME);
    if (b && b->magic == AA_PATCH_MAGIC)
    {
        pi->block = b;
        pi->version = b->version;
        pi->size = b->size;
        pi->vectors = -1;
        if (b->version == AA_PATCH_VERSION)
        {
            pi->active = b->hook[P_TEXT] != NULL;
            pi->vectors = 0;
            for (i = 0; i < P_COUNT; i++)
                if (*(APTR *)((UBYTE *)gfx + patch_lvo[i] + 2) ==
                    (APTR)((UBYTE *)b + b->entry[i]))
                    pi->vectors++;
        }
    }
    Permit();
}
