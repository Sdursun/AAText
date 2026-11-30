/*
 * Character sets from files: the tables codesets.library reads from
 * LIBS:Charsets (and AmigaOS 4/MorphOS from LOCALE:Charsets). See
 * charsets.h. The format, as in codesets.library's own files:
 *
 *   Standard=windows-1253
 *   AltStandard=CP1253
 *   Name=windows-1253
 *   Characterization=_("Greek (Windows)")
 *   # comments
 *   0xA2	0x0386	#GREEK CAPITAL LETTER ALPHA WITH TONOS
 *   0x81	      	#UNDEFINED
 *
 * Tabs or spaces between the columns; a code without a Unicode value is
 * undefined.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>

#include "charsets.h"

#define MAX_FILE  (32 * 1024)       /* codesets' tables are about 10 KB */

struct LoadedSet
{
    UWORD high[128];
    char name[32];
    char label[64];
};

static BOOL loaded;

/* names of files whose table is a known set ("windows-1250" = cp1250):
   aa_FindCharset() takes them too */
#define MAX_ALIASES 16
static char aliasname[MAX_ALIASES][32];
static LONG aliasset[MAX_ALIASES], numaliases;

static LONG Hex(const char **pp)
{
    const char *p = *pp;
    LONG v = 0, n = 0;

    if (p[0] != '0' || (p[1] | 0x20) != 'x')
        return -1;
    for (p += 2;; p++, n++)
    {
        char c = *p;

        if (c >= '0' && c <= '9')
            v = v * 16 + c - '0';
        else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')
            v = v * 16 + (c | 0x20) - 'a' + 10;
        else
            break;
    }
    *pp = p;
    return n ? v : -1;
}

static BOOL SameName(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return FALSE;
    return !*a && !*b;
}

/* the value of "key=value" at line into dst; "_(\"...\")" unwrapped */
static void Value(const char *line, const char *key, char *dst, LONG len)
{
    LONG k = strlen(key), n = 0;
    const char *p;

    if (strncmp(line, key, k) || line[k] != '=' || dst[0])
        return;
    p = line + k + 1;
    if (p[0] == '_' && p[1] == '(' && p[2] == '"')
        p += 3;
    while (*p && *p != '\n' && *p != '\r' && *p != '"' && n < len - 1)
        dst[n++] = *p++;
    dst[n] = 0;
}

/* parse one table file into s; FALSE if it is no usable 8-bit set */
static BOOL Parse(char *text, struct LoadedSet *s, const char *file)
{
    char *line, *nl, std[32];
    LONG mapped = 0;

    memset(s, 0, sizeof(*s));
    std[0] = 0;
    for (line = text; line && *line; line = nl)
    {
        const char *p = line;
        LONG code, uni;

        if ((nl = strchr(line, '\n')))
            *nl++ = 0;
        Value(line, "Standard", std, sizeof(std));
        Value(line, "Name", s->name, sizeof(s->name));
        Value(line, "Characterization", s->label, sizeof(s->label));
        /* "0xA1<tab>0x2018" or, in some of codesets' files,
           "=A1<tab>U+2018" */
        if (*p == '=')
        {
            char hex[8];

            hex[0] = '0';
            hex[1] = 'x';
            strncpy(hex + 2, p + 1, 2);
            hex[4] = 0;
            p = hex;
            code = Hex(&p);
            p = line + 3;
        }
        else
            code = Hex(&p);
        if (code < 0)
            continue;
        if (code > 0xFF)
            return FALSE;           /* not an 8-bit set */
        while (*p == ' ' || *p == '\t')
            p++;
        if (p[0] == 'U' && p[1] == '+')
        {
            char hex[10];
            LONG n = 0;

            hex[0] = '0';
            hex[1] = 'x';
            for (p += 2; n < 6 && ((*p >= '0' && *p <= '9') ||
                                   ((*p | 0x20) >= 'a' && (*p | 0x20) <= 'f'));
                 p++, n++)
                hex[2 + n] = *p;
            hex[2 + n] = 0;
            p = hex;
        }
        uni = Hex(&p);
        if (uni > 0xFFFF)
            return FALSE;
        if (code < 0x80)
        {
            /* AAText takes the printable ASCII codes as they are; the
               control codes 0x00-0x1F do not matter (IBM866 has
               symbols there) */
            if (code >= 0x20 && code < 0x7F && uni >= 0 && uni != code)
                return FALSE;
            continue;
        }
        if (uni > 0)
        {
            s->high[code - 0x80] = uni;
            mapped++;
        }
    }
    if (std[0])
        strcpy(s->name, std);       /* "Standard" is the name to keep */
    if (!s->name[0])
    {
        strncpy(s->name, file, sizeof(s->name) - 1);
        if (strchr(s->name, '.'))
            *strchr(s->name, '.') = 0;  /* "cp1251.txt" -> "cp1251" */
    }
    /* label as the built-in ones: "windows-1253 (Greek)", from the
       Characterization "Greek (Windows)" */
    {
        char what[64];
        LONG n = strlen(s->label);

        if (n > 2 && s->label[n - 1] == ')' && strchr(s->label, '('))
        {
            n = strrchr(s->label, '(') - s->label;
            while (n > 0 && s->label[n - 1] == ' ')
                n--;
        }
        s->label[n] = 0;
        strcpy(what, s->label);
        strcpy(s->label, s->name);
        if (what[0] && strlen(s->label) + strlen(what) + 4 < sizeof(s->label))
        {
            strcat(s->label, " (");
            strcat(s->label, what);
            strcat(s->label, ")");
        }
    }
    return mapped > 0 && !strchr(s->name, ' ');
}

/* already known: the same name, or the same table (then its name is
   kept as another name of that set) */
static BOOL Known(const struct LoadedSet *s)
{
    LONG i, c;

    for (i = 0; i < aa_NumCharsets; i++)
    {
        if (SameName(aa_CharsetNames[i], s->name))
            return TRUE;
        for (c = 0; c < 128; c++)
        {
            UWORD a = aa_CharsetTables[i][c], b = s->high[c];

            /* 0 means "the code itself" in both */
            if ((a ? a : c + 0x80) != (b ? b : c + 0x80))
                break;
        }
        if (c == 128)
        {
            if (numaliases < MAX_ALIASES)
            {
                strcpy(aliasname[numaliases], s->name);
                aliasset[numaliases++] = i;
            }
            return TRUE;
        }
    }
    return FALSE;
}

static void LoadDir(const char *dirname, char *text)
{
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
    struct LoadedSet *s = NULL;
    char path[256];
    BPTR dir = Lock((CONST_STRPTR)dirname, ACCESS_READ);

    if (dir && fib && Examine(dir, fib))
    {
        while (ExNext(dir, fib) && aa_NumCharsets < AA_MAX_CHARSETS)
        {
            BPTR fh;
            LONG len;

            if (fib->fib_DirEntryType > 0 || fib->fib_Size >= MAX_FILE)
                continue;
            strcpy(path, dirname);
            AddPart((STRPTR)path, fib->fib_FileName, sizeof(path));
            if (!(fh = Open((CONST_STRPTR)path, MODE_OLDFILE)))
                continue;
            len = Read(fh, text, MAX_FILE - 1);
            Close(fh);
            if (len <= 0)
                continue;
            text[len] = 0;
            if (!s && !(s = AllocVec(sizeof(*s), MEMF_ANY)))
                break;
            if (!Parse(text, s, (const char *)fib->fib_FileName) || Known(s))
                continue;
            /* kept for the program's life: the tables are tiny */
            aa_CharsetTables[aa_NumCharsets] = s->high;
            aa_CharsetNames[aa_NumCharsets] = s->name;
            aa_CharsetLabels[aa_NumCharsets] = s->label;
            aa_NumCharsets++;
            s = NULL;
        }
    }
    if (s)
        FreeVec(s);
    if (dir)
        UnLock(dir);
    if (fib)
        FreeDosObject(DOS_FIB, fib);
}

LONG aa_LoadCharsetFiles(void)
{
    char *text;
    struct Process *me = (struct Process *)FindTask(NULL);
    BOOL proc = me->pr_Task.tc_Node.ln_Type == NT_PROCESS;
    APTR win = proc ? me->pr_WindowPtr : NULL;

    if (loaded)
        return aa_NumCharsets;
    loaded = TRUE;
    if (!proc || !(text = AllocVec(MAX_FILE, MEMF_ANY)))
        return aa_NumCharsets;      /* DOS needs a process */
    me->pr_WindowPtr = (APTR)-1;    /* no "insert volume" requesters */
    LoadDir("LIBS:Charsets", text);
    LoadDir("LOCALE:Charsets", text);
    me->pr_WindowPtr = win;
    FreeVec(text);
    return aa_NumCharsets;
}

LONG aa_FindCharset(const char *name)
{
    LONG i;

    for (i = 0; i < aa_NumCharsets; i++)
        if (SameName(aa_CharsetNames[i], name))
            return i;
    aa_LoadCharsetFiles();
    for (i = 0; i < aa_NumCharsets; i++)
        if (SameName(aa_CharsetNames[i], name))
            return i;
    for (i = 0; i < numaliases; i++)
        if (SameName(aliasname[i], name))
            return aliasset[i];
    return -1;
}
