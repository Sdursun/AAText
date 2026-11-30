/*
 * freetype2.library, PNG build: malloc() and free() for libpng.
 *
 * FreeType's PNG loader (sfnt/pngshim.c) creates its libpng reader with
 * png_create_read_struct(), so libpng allocates with malloc()/free().
 * libnix's malloc() keeps global state set up by a program's startup
 * code and is not safe in a shared library used by several tasks. These
 * take memory from exec instead (AllocVec is safe from any task); every
 * block libpng gets for a glyph is freed again before the glyph load
 * returns.
 */

#include <exec/memory.h>
#include <proto/exec.h>
#include <stddef.h>

void *malloc(size_t size)
{
    return AllocVec(size ? size : 1, MEMF_ANY);
}

void free(void *p)
{
    if (p)
        FreeVec(p);
}

/*
 * libpng calls abort() only if an error comes with no setjmp buffer set;
 * FreeType's loader always sets one. A library must never exit the
 * caller's process, so if it ever happens the task stops here.
 */
void abort(void)
{
    for (;;)
        Wait(0);
}
