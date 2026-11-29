/* RetroSync native: stdlib.h for quirc only (see qr_libc.h) */
#ifndef RS_QR_STDLIB_H
#define RS_QR_STDLIB_H
#include <stddef.h>
#include "qr_libc.h"
#ifndef NULL
#define NULL ((void*)0)
#endif
#define malloc(n) qr_malloc(n)
#define calloc(n, s) qr_calloc((n), (s))
#define free(p) qr_free(p)
static inline int qr_abs(int v) { return v < 0 ? -v : v; }
#define abs(v) qr_abs(v)
#endif
