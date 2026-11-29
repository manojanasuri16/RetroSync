/* RetroSync native: stdint.h for quirc only (estlib and GCC 3.4 have none) */
#ifndef RS_QR_STDINT_H
#define RS_QR_STDINT_H
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
#define UINT8_MAX 255
#define UINT16_MAX 65535
#define UINT32_MAX 4294967295U
#endif
