/* RetroSync native: string.h for quirc only (see qr_libc.h) */
#ifndef RS_QR_STRING_H
#define RS_QR_STRING_H
#include "qr_libc.h"
#define memset(d, c, n) qr_memset((d), (c), (n))
#define memcpy(d, s, n) qr_memcpy((d), (s), (n))
#define memmove(d, s, n) qr_memmove((d), (s), (n))
#endif
