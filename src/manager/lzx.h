#ifndef AATEXTMANAGER_LZX_H
#define AATEXTMANAGER_LZX_H

/*
 * LZX decompression as cabinet (.cab) files use it, written from the
 * format's description (Microsoft's [MS-PATCH] LZX DELTA specification
 * and the cabinet file format): for the Microsoft core fonts, whose
 * installers hold LZX cabinets.
 */

#include <exec/types.h>

/*
 * Decode a cabinet folder's LZX stream: in is the data of all its
 * CFDATA blocks one after the other (inlen bytes), wbits the window
 * size from the folder's compression type (15..21). Exactly outlen
 * bytes go to out, which is also the window (so it must hold the whole
 * folder). x86 call translation (E8) is undone. FALSE if the stream is
 * damaged.
 */
BOOL lzx_Decode(const UBYTE *in, ULONG inlen, UBYTE *out, ULONG outlen,
                LONG wbits);

#endif
