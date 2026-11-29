/* RetroSync native: quirc glue (see qr_glue.h). C99, no C library: the
 * headers quirc includes come from engine/qr_libc/. */
#include <stdlib.h>
#include <string.h>
#include "quirc.h"
#include "quirc_internal.h"
#include "qr_glue.h"

#ifdef RS_QR_PROFILE
unsigned long rs_qr_prof[4];

void rs_qr_profile(unsigned long out[4], int reset)
    {
    int i;
    for (i = 0; i < 4; i++)
        {
        out[i] = rs_qr_prof[i];
        if (reset)
            rs_qr_prof[i] = 0;
        }
    }
#endif

struct rs_qr
    {
    struct quirc* q;
    int w;
    int h;
    struct quirc_code* code;   /* ~4 KB and ~9 KB: on the heap, not the stack */
    struct quirc_data* data;
    };

rs_qr* rs_qr_new(void)
    {
    rs_qr* r = (rs_qr*)calloc(1, sizeof(rs_qr));
    if (!r)
        return NULL;
    r->q = quirc_new();
    r->code = (struct quirc_code*)malloc(sizeof(struct quirc_code));
    r->data = (struct quirc_data*)malloc(sizeof(struct quirc_data));
    if (!r->q || !r->code || !r->data)
        {
        rs_qr_free(r);
        return NULL;
        }
    return r;
    }

void rs_qr_free(rs_qr* r)
    {
    if (!r)
        return;
    if (r->q)
        quirc_destroy(r->q);
    free(r->code);
    free(r->data);
    free(r);
    }

int rs_qr_scan(rs_qr* r, const unsigned char* gray, int w, int h, int stride,
               char* out, int outMax, int* seen)
    {
    rs_qr_info info;
    int n = rs_qr_scan_ex(r, gray, w, h, stride, out, outMax, &info);
    if (seen)
        *seen = info.grids;
    return n;
    }

const char* rs_qr_strerror(int err)
    {
    return quirc_strerror((quirc_decode_error_t)err);
    }

int rs_qr_scan_ex(rs_qr* r, const unsigned char* gray, int w, int h, int stride,
                  char* out, int outMax, rs_qr_info* info)
    {
    int i, n, y, ow, oh;
    unsigned char* img;
    rs_qr_info dummy;
    if (!info)
        info = &dummy;
    info->capstones = 0;
    info->grids = 0;
    info->err = 0;
    if (!r || !gray || !out || outMax < 1 || w < 21 || h < 21 || w > 4096 || h > 4096 ||
        stride < w)
        return -1;
    out[0] = 0;
    if (w != r->w || h != r->h)
        {
        if (quirc_resize(r->q, w, h) < 0)
            {
            r->w = r->h = 0;
            return -1;
            }
        r->w = w;
        r->h = h;
        }
    img = quirc_begin(r->q, &ow, &oh);
    for (y = 0; y < h; y++)
        memcpy(img + y * w, gray + y * stride, (size_t)w);
    quirc_end(r->q);
    n = quirc_count(r->q);
    info->capstones = r->q->num_capstones;
    info->grids = n;
    for (i = 0; i < n; i++)
        {
        quirc_decode_error_t e;
        quirc_extract(r->q, i, r->code);
        e = quirc_decode(r->code, r->data);
        if (e == QUIRC_ERROR_DATA_ECC)
            {
            /* a mirrored picture (some viewfinders flip it) */
            quirc_flip(r->code);
            e = quirc_decode(r->code, r->data);
            }
        if (e != QUIRC_SUCCESS)
            info->err = (int)e;
        if (e == QUIRC_SUCCESS && r->data->payload_len > 0)
            {
            int len = r->data->payload_len;
            if (len > outMax - 1)
                len = outMax - 1;
            memcpy(out, r->data->payload, (size_t)len);
            out[len] = 0;
            return len;
            }
        }
    return 0;
    }
