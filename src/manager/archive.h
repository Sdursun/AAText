#ifndef AATEXTMANAGER_ARCHIVE_H
#define AATEXTMANAGER_ARCHIVE_H

/*
 * One file out of a .zip or .tar.gz archive, for the Download tab's web
 * fonts (fonts/webfonts.txt: "@<archive>:<path in it>"). zlib's inflate
 * does the work: .zip entries stored or deflated (read through the
 * central directory, so entries with data descriptors work too), .tar
 * inside gzip (ustar names and GNU long names).
 */

#include <exec/types.h>

/*
 * Copy member (its path in the archive, exactly) out of the archive
 * file to the file dest. FALSE with the reason in error (len bytes);
 * a partly written dest is deleted.
 */
BOOL arc_Extract(const char *archive, const char *member, const char *dest,
                 char *error, LONG len);

#endif
