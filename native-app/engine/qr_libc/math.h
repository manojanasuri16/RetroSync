/* RetroSync native: math.h for quirc only (see qr_libc.h) */
#ifndef RS_QR_MATH_H
#define RS_QR_MATH_H
#include "qr_libc.h"
#define sqrt(v) qr_sqrt(v)
/* quirc only rounds pixel coordinates (single precision, QUIRC_FLOAT_TYPE
 * float): round half away from zero in float, instead of a double rint,
 * which with software floating point costs several double operations per
 * mapped point */
static inline float qr_rintf(float v)
    {
    if (!(v < 1e9f && v > -1e9f))
        return v;                  /* huge or NaN: as is (quirc rejects it later) */
    return (float)(int)(v >= 0 ? v + 0.5f : v - 0.5f);
    }
#define rint(v) qr_rintf(v)
static inline float qr_fabsf(float v) { return v < 0 ? -v : v; }
#define fabs(v) qr_fabsf(v)
#endif
