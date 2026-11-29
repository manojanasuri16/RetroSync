// RetroSync native: the C library functions quirc uses (qr_libc/qr_libc.h).
// Symbian: thin wrappers over User::Alloc and Mem:: (no Open C, no estlib).
// PC: the C library.
#include "qr_libc/qr_libc.h"

#ifdef __SYMBIAN32__
#include <e32std.h>

extern "C" void* qr_malloc(qr_size_t n)
    {
    return User::Alloc(n ? (TInt)n : 1);
    }

extern "C" void* qr_calloc(qr_size_t n, qr_size_t size)
    {
    if (size && n > (qr_size_t)0x7fffffff / size)
        return 0;
    TInt bytes = (TInt)(n * size);
    return User::AllocZ(bytes ? bytes : 1);
    }

extern "C" void qr_free(void* p)
    {
    User::Free(p);
    }

extern "C" void* qr_memset(void* d, int c, qr_size_t n)
    {
    Mem::Fill(d, (TInt)n, TChar((TUint)(c & 0xff)));
    return d;
    }

extern "C" void* qr_memcpy(void* d, const void* s, qr_size_t n)
    {
    Mem::Copy(d, s, (TInt)n);
    return d;
    }

extern "C" void* qr_memmove(void* d, const void* s, qr_size_t n)
    {
    Mem::Copy(d, s, (TInt)n);      // Mem::Copy allows overlapping areas
    return d;
    }

#else
#include <stdlib.h>
#include <string.h>

extern "C" void* qr_malloc(qr_size_t n) { return malloc(n ? n : 1); }
extern "C" void* qr_calloc(qr_size_t n, qr_size_t size) { return calloc(n ? n : 1, size ? size : 1); }
extern "C" void qr_free(void* p) { free(p); }
extern "C" void* qr_memset(void* d, int c, qr_size_t n) { return memset(d, c, n); }
extern "C" void* qr_memcpy(void* d, const void* s, qr_size_t n) { return memcpy(d, s, n); }
extern "C" void* qr_memmove(void* d, const void* s, qr_size_t n) { return memmove(d, s, n); }
#endif

// Newton's method; quirc only takes square roots of small positive numbers
// (distances in pixels), and this keeps the phone free of a maths library.
extern "C" double qr_sqrt(double v)
    {
    if (!(v > 0))
        return 0;
    double x = v >= 1 ? v : 1;
    for (int i = 0; i < 64; i++)
        {
        double nx = 0.5 * (x + v / x);
        if (nx >= x)
            break;
        x = nx;
        }
    return x;
    }
