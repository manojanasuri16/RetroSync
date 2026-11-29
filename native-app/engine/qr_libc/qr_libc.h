/* RetroSync native: the few C library functions quirc needs, routed to
 * engine/qr_libc.cpp (User::Alloc / Mem:: on Symbian, the C library on the
 * PC). quirc is built with only this directory and the compiler's own
 * headers (stddef.h, limits.h, stdbool.h) on its include path, so it needs
 * no Open C or estlib on the phone. */
#ifndef RS_QR_LIBC_H
#define RS_QR_LIBC_H

// size_t without <stddef.h>: the same type, from the compiler itself
typedef __SIZE_TYPE__ qr_size_t;

#ifdef __cplusplus
extern "C" {
#endif

void* qr_malloc(qr_size_t n);
void* qr_calloc(qr_size_t n, qr_size_t size);
void  qr_free(void* p);
void* qr_memset(void* d, int c, qr_size_t n);
void* qr_memcpy(void* d, const void* s, qr_size_t n);
void* qr_memmove(void* d, const void* s, qr_size_t n);
double qr_sqrt(double v);

#ifdef __cplusplus
}
#endif

#endif
