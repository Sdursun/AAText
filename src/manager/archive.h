#ifndef AATEXTMANAGER_ARCHIVE_H
#define AATEXTMANAGER_ARCHIVE_H

/*
 * One file out of an archive, for the Download tab's web fonts and
 * Microsoft core fonts (fonts/webfonts.txt, mscorefonts.txt:
 * "@<archive>:<path in it>"): .zip entries stored or deflated (read
 * through the central directory, so entries with data descriptors work
 * too), .tar inside gzip (ustar names and GNU long names), and cabinets
 * (.cab, or inside a self-extracting .exe; stored, MSZIP or LZX, see
 * lzx.c). zlib's inflate does the deflate work.
 */

#include <exec/types.h>

/*
 * Copy member (its path in the archive, exactly) out of the archive
 * file to the file dest. FALSE with the reason in error (len bytes);
 * a partly written dest is deleted.
 */
BOOL arc_Extract(const char *archive, const char *member, const char *dest,
                 char *error, LONG len);

/*
 * The text in the file archive from marker to the next NUL byte (e.g.
 * the licence a Microsoft installer shows), to the file dest, without
 * CRs. FALSE if it is not there.
 */
BOOL arc_FindText(const char *archive, const char *marker, const char *dest);

/*
 * arc_Extract() keeps the last cabinet folder it unpacked (about 1 MB
 * for a Microsoft installer), for the next font of the same folder;
 * this frees it. Call it when the archives are deleted or at the end.
 */
void arc_FreeCache(void);

#endif
