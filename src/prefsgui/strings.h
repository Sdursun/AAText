#ifndef AATEXTPREFS_STRINGS_H
#define AATEXTPREFS_STRINGS_H

/*
 * User interface strings of AATextPrefs. English is built in; other
 * languages come from aatextprefs.catalog (locale.library). The IDs are
 * part of the catalog format: never renumber, only append. A "_" marks
 * a button's keyboard shortcut. Retired IDs, never to be reused:
 * 2 (Fonts tab), 18 (Test button), 22 (placeholder page), 72-115
 * (Diagnostics tab, moved to AATextManager in 0.24), 138 (mappings
 * needed a restart until 0.40).
 * Translations: catalogs/<language>.ct, compiled by tools/mkcatalog.pl.
 */

#include <exec/types.h>

#define AA_STRINGS \
    S(MSG_WINDOW_TITLE,     0,  "AAText Preferences") \
    S(MSG_TAB_APPEARANCE,   1,  "Appearance") \
    S(MSG_TAB_PROGRAMS,     3,  "Programs") \
    S(MSG_TAB_ADVANCED,     4,  "Advanced") \
    S(MSG_GAMMA,            5,  "Gamma") \
    S(MSG_HINTING,          6,  "Hinting") \
    S(MSG_HINT_NORMAL,      7,  "Normal (font's own hints)") \
    S(MSG_HINT_NONE,        8,  "None (smoothest)") \
    S(MSG_HINT_LIGHT,       9,  "Light (soft but clean)") \
    S(MSG_HINT_FULL,        10, "Full (crispest)") \
    S(MSG_REAL,             11, "Real character widths") \
    S(MSG_REAL_NOTE,        12, "Changes layouts; takes effect after AAText is restarted.") \
    S(MSG_PREVIEW,          13, "Preview") \
    S(MSG_PREVIEW_LINE1,    14, "The quick brown fox jumps over the lazy dog") \
    S(MSG_PREVIEW_LINE2,    15, "0123456789 (illustrate) WAVE mmm") \
    S(MSG_SAVE,             16, "_Save") \
    S(MSG_USE,              17, "_Use") \
    S(MSG_CANCEL,           19, "_Cancel") \
    S(MSG_STATUS_RUNNING,   20, "%s is running.") \
    S(MSG_STATUS_STOPPED,   21, "AAText is not running: settings are only saved.") \
    S(MSG_RESTART_TITLE,    23, "AAText Preferences") \
    S(MSG_RESTART_TEXT,     24, "Real character widths and kerning change when\nAAText is restarted (e.g. at the next reboot).") \
    S(MSG_OK,               25, "OK") \
    S(MSG_WRITE_ERROR,      26, "Cannot write %s.") \
    S(MSG_STATUS_TESTED,    27, "Changes are shown live - Save or Use keeps them.") \
    S(MSG_STATUS_OLD,       28, "The running AAText is too old for live changes.") \
    S(MSG_PREVIEW_FONT,     29, "Screen font: %s %ld") \
    S(MSG_PREVIEW_PLAIN,    30, "Screen font: %s %ld (AAText off: plain text)") \
    S(MSG_PROGRAMS_INFO,    31, "AAText leaves the text of these programs alone:") \
    S(MSG_PROGRAM,          32, "Program") \
    S(MSG_ADD,              33, "Add") \
    S(MSG_REMOVE,           34, "Remove") \
    S(MSG_RUNNING,          35, "Add a running program...") \
    S(MSG_LIST_FULL,        36, "The list is full (%ld programs).") \
    S(MSG_AUTODETECT,       37, "Find TrueType fonts automatically (.otag)") \
    S(MSG_CACHE,            38, "Glyph cache (KB)") \
    S(MSG_CACHE_USED,       39, "In use: %ld KB, %ld characters") \
    S(MSG_OFFSCREEN,        40, "Workbench colours for off-screen bitmaps") \
    S(MSG_CHARSET,          41, "Character set") \
    S(MSG_CHARSET_LATIN1,   42, "ISO-8859-1 (Western European)") \
    S(MSG_CHARSET_LATIN5,   43, "ISO-8859-9 (Turkish)") \
    S(MSG_CHARSET_NOTE,     44, "For fonts without a code page in .otag. Save and Use set ENV:ftcodepage too.") \
    S(MSG_FTCODEPAGE_ASK,   46, "ENV:ftcodepage holds a code page that is not in the list.\nReplace it with %s?\n(freetype2.library uses it too.)") \
    S(MSG_REPLACE_KEEP,     47, "Replace|Keep") \
    S(MSG_FTCODEPAGE_FAIL,  49, "Cannot write ENV:ftcodepage.") \
    S(MSG_PICK,             50, "Choose...") \
    S(MSG_PICK_TITLE,       51, "Program AAText should leave alone") \
    S(MSG_MENU_PROJECT,     52, "Project") \
    S(MSG_MENU_OPEN,        53, "Open...") \
    S(MSG_MENU_SAVEAS,      54, "Save As...") \
    S(MSG_MENU_QUIT,        55, "Quit") \
    S(MSG_MENU_EDIT,        56, "Edit") \
    S(MSG_MENU_DEFAULTS,    57, "Reset To Defaults") \
    S(MSG_MENU_LASTSAVED,   58, "Last Saved") \
    S(MSG_MENU_RESTORE,     59, "Restore") \
    S(MSG_OPEN_TITLE,       60, "Open AAText preferences") \
    S(MSG_SAVEAS_TITLE,     61, "Save AAText preferences as") \
    S(MSG_READ_ERROR,       62, "Cannot read %s.") \
    S(MSG_KERNING,          63, "Kerning (with real widths)") \
    S(MSG_CHARSET_LATIN2,   64, "ISO-8859-2 (Central European)") \
    S(MSG_CHARSET_LATIN3,   65, "ISO-8859-3 (South European)") \
    S(MSG_CHARSET_LATIN4,   66, "ISO-8859-4 (North European)") \
    S(MSG_CHARSET_LATIN9,   67, "ISO-8859-15 (Western European, euro)") \
    S(MSG_CHARSET_LATIN10,  68, "ISO-8859-16 (South-Eastern European)") \
    S(MSG_CHARSET_CP1250,   69, "Windows-1250 (Central European)") \
    S(MSG_CHARSET_CYRILLIC, 70, "ISO-8859-5 (Cyrillic)") \
    S(MSG_CHARSET_KOI8R,    71, "KOI8-R (Russian)") \
    S(MSG_DIAG_MANAGER,    116, "_Fonts (AATextManager)...") \
    S(MSG_DIAG_NOMANAGER,  117, "Cannot start %s.") \
    S(MSG_AGA,             118, "Antialiasing on palette (AGA) screens") \
    S(MSG_MANAGER_NOTE,    119, "Installing, repairing and checking fonts: AATextManager.") \
    S(MSG_ANTIALIAS,       120, "Antialiasing (off: TrueType text with sharp edges)") \
    S(MSG_SUBPIXEL,        121, "Subpixel (LCD)") \
    S(MSG_SP_OFF,          122, "Off (gray)") \
    S(MSG_SP_RGB,          123, "RGB - LCD shown 1:1, not scaled") \
    S(MSG_SP_BGR,          124, "BGR - LCD shown 1:1, not scaled") \
    S(MSG_FONTMEM,         125, "Font files (KB, 0: no limit)") \
    S(MSG_FONTMEM_USED,    126, "Loaded: %ld KB, %ld files") \
    S(MSG_TAB_MAPPINGS,    127, "Font mappings") \
    S(MSG_MAP_INFO,        128, "These bitmap fonts are drawn with a TrueType font; their character widths stay.") \
    S(MSG_MAP_COL_FONT,    129, "Bitmap font") \
    S(MSG_MAP_COL_FILE,    130, "TrueType file") \
    S(MSG_MAP_COL_PX,      131, "Pixel size") \
    S(MSG_MAP_ADD,         132, "Add...") \
    S(MSG_MAP_CHANGE,      133, "Change...") \
    S(MSG_MAP_PX,          134, "Pixel size (0: automatic)") \
    S(MSG_MAP_FONTTITLE,   135, "Bitmap font to draw with TrueType") \
    S(MSG_MAP_FILETITLE,   136, "TrueType font file for it") \
    S(MSG_MAP_FULL,        137, "The list is full (%ld mappings).") \
    S(MSG_MAP_AUTO,        139, "automatic") \
    S(MSG_MENU_ABOUT,      140, "About...") \
    S(MSG_MENU_ABOUTMUI,   141, "About MUI...") \
    S(MSG_MENU_SETTINGS,   142, "Settings") \
    S(MSG_MENU_MUISETTINGS, 143, "MUI...") \
    S(MSG_MENU_HELP,       144, "Help...") \
    S(MSG_ABOUT_TEXT,      145, "%s\n\nAntialiased TrueType text for AmigaOS 3.2\n(AmigaOS 3.1, 3.5 and 3.9: not tested)\n\nCopyright (C) 2026 Serkan Dursun\nMIT License\nhttps://github.com/Sdursun/AAText\n\nFreeType (C) The FreeType Project (FTL)\nReal metrics code derived from AROS (APL)") \
    S(MSG_HELP_NOFILE,     146, "The documentation is not installed:\n%s\n\nInstall it with Install-AAText (\"Documents\").") \
    S(MSG_CHARSET_AMIGAE2, 147, "Amiga-E2 (Czech, Slovak)") \
    S(MSG_LCDFILTER,       148, "LCD filter") \
    S(MSG_LF_LIGHT,        149, "Light - sharper") \
    S(MSG_LF_DEFAULT,      150, "Default - fewer coloured fringes") \
    S(MSG_LF_NONE,         151, "None - sharpest, most colour") \
    S(MSG_REALSTYLES,      152, "Bold and italic from the font's own files") \
    S(MSG_DIRECTREAD,      153, "Read screen") \
    S(MSG_DR_AUTO,         154, "Automatic - the faster way") \
    S(MSG_DR_ON,           155, "Directly - faster on PiStorm") \
    S(MSG_DR_OFF,          156, "ReadPixelArray - faster on WinUAE") \
    S(MSG_FALLBACK,        157, "Fallback font") \
    S(MSG_FALLBACK_NONE,   158, "(none)") \
    S(MSG_FALLBACK_PICK,   159, "Choose...") \
    S(MSG_FALLBACK_OFF,    160, "None") \
    S(MSG_FALLBACK_TITLE,  161, "TrueType file for characters a font does not have") \
    S(MSG_FALLBACK_NOTE,   162, "Characters a font does not have are drawn from this file instead of a box.") \
    S(MSG_MENU_SLOWCPU,    163, "For Slow CPUs (68020/030)")


#define S(id, n, s) id = n,
enum { AA_STRINGS };
#undef S
/* one more than the highest ID (lines need not be in ID order) */
#define S(id, n, s) char id##_n[n + 1];
union AAStringsMax { AA_STRINGS };
#undef S
#define AA_NUM_STRINGS ((LONG)sizeof(union AAStringsMax))

/* Open the catalog; language NULL = the user's preferred languages. */
void InitStrings(const char *language);
void FreeStrings(void);
/* The catalog's language ("türkçe"), NULL for the built-in English */
const char *StringsLanguage(void);
const char *GetString(LONG id);

#endif
