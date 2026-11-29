/* RetroSync native: a tiny C interface around quirc, so the C++ code needs
 * neither quirc.h nor stdint.h. Built as C99 with the quirc sources
 * (Symbian: rsqrdecode.lib, see build.sh). */
#ifndef RS_QR_GLUE_H
#define RS_QR_GLUE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rs_qr rs_qr;

rs_qr* rs_qr_new(void);
void   rs_qr_free(rs_qr* q);

/* Looks for QR codes in an 8-bit grayscale frame (0 = black, 255 = white,
 * w x h pixels, stride bytes per row). Copies the payload of the first code
 * that decodes into out (NUL terminated, at most outMax - 1 bytes) and
 * returns its length; 0 when nothing decoded; -1 out of memory or bad size.
 * *seen (may be NULL) gets the number of QR candidates found in the frame,
 * so the UI can say "hold still" when one is seen but does not decode yet. */
int rs_qr_scan(rs_qr* q, const unsigned char* gray, int w, int h, int stride,
               char* out, int outMax, int* seen);

/* The same, with what was found: finder patterns (capstones), candidate
 * grids, and the quirc error of the last grid that did not decode (0 if
 * none failed; rs_qr_strerror() names it). */
typedef struct rs_qr_info
    {
    int capstones;
    int grids;
    int err;
    } rs_qr_info;
int rs_qr_scan_ex(rs_qr* q, const unsigned char* gray, int w, int h, int stride,
                  char* out, int outMax, rs_qr_info* info);
const char* rs_qr_strerror(int err);

#ifdef RS_QR_PROFILE
/* PC benchmark only: float maps, fixed-point maps, fitness evaluations,
 * grids fitted since the last reset */
void rs_qr_profile(unsigned long out[4], int reset);
#endif

#ifdef __cplusplus
}
#endif

#endif
