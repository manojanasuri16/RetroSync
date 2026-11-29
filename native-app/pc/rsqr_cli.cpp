// RetroSync native: command-line driver for the QR code, so tests/test_qr.py
// can feed it camera-like frames and hostile payloads.
//
//   rsqr_cli decode W H FILE        FILE = W*H bytes of luminance
//   rsqr_cli convert FMT W H STRIDE STEP FILE
//                                   FMT 565|444|bgr24|bgrx32: frame -> gray, then decode
//   rsqr_cli parse FILE             FILE = the payload bytes
//   rsqr_cli robust W H FILE [MAXATT [FRAMES]]
//                                   DecodeRobust as on the phone, the same frame fed
//                                   as FRAMES consecutive jobs until one decodes;
//                                   prints "FOUND|NONE <result> <ms> <jobs> <attempts>
//                                   <capstones> <grids> <variant> <fmaps> <xmaps> <fits>"
//   rsqr_cli variant V W H FILE     one picture variant (0 plain .. 4 inverted)
//
// decode/convert print "FOUND <seen> <ms>" and the payload on the next line,
// or "NONE <seen> <ms>"; parse prints "OK host|port|key|name" or "ERR code msg".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../engine/qr_scan.h"
#include "../engine/qr_glue.h"

static unsigned char* slurp(const char* path, long& size)
    {
    FILE* f = fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char* b = (unsigned char*)malloc(size ? size : 1);
    if (b && fread(b, 1, size, f) != (size_t)size)
        {
        free(b);
        b = 0;
        }
    fclose(f);
    return b;
    }

static double now_ms()
    {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
    }

static int decode(const unsigned char* gray, int w, int h)
    {
    RsQrDecoder d;
    if (!d.Ok())
        {
        printf("ERR nomem\n");
        return 2;
        }
    char out[512];
    double t0 = now_ms();
    int n = d.Decode(gray, w, h, w, out, sizeof(out));
    double ms = now_ms() - t0;
    if (n > 0)
        {
        printf("FOUND %d %.1f\n", d.Seen(), ms);
        fwrite(out, 1, n, stdout);
        printf("\n");
        return 0;
        }
    printf("NONE %d %.1f\n", d.Seen(), ms);
    return n < 0 ? 2 : 1;
    }

static int robust(const unsigned char* gray, int w, int h, int maxAtt, int frames)
    {
    RsQrDecoder d;
    if (!d.Ok())
        {
        printf("ERR nomem\n");
        return 2;
        }
    char out[512];
    unsigned long prof[4] = {0, 0, 0, 0};
#ifdef RS_QR_PROFILE
    rs_qr_profile(prof, 1);
#endif
    RsQrStats st;
    int n = 0, job = 0, attempts = 0, caps = 0, grids = 0;
    double t0 = now_ms();
    for (job = 0; job < frames; job++)
        {
        n = d.DecodeRobust(gray, w, h, w, out, sizeof(out), (unsigned)job, maxAtt, &st);
        attempts += st.attempts;
        if (st.capstones > caps)
            caps = st.capstones;
        if (st.grids > grids)
            grids = st.grids;
        if (n != 0)
            break;
        }
    double ms = now_ms() - t0;
#ifdef RS_QR_PROFILE
    rs_qr_profile(prof, 1);
#endif
    int jobs = job < frames ? job + 1 : frames;
    printf("%s %d %.2f %d %d %d %d %s %lu %lu %lu\n", n > 0 ? "FOUND" : "NONE", st.result, ms,
           jobs, attempts, caps, grids, n > 0 ? rs_qr_variant_name(st.variant) : "-", prof[0],
           prof[1], prof[2]);
    if (n > 0)
        {
        fwrite(out, 1, n, stdout);
        printf("\n");
        return 0;
        }
    return n < 0 ? 2 : 1;
    }

int main(int argc, char** argv)
    {
    if ((argc >= 5 && argc <= 7) && !strcmp(argv[1], "robust"))
        {
        int w = atoi(argv[2]), h = atoi(argv[3]);
        int maxAtt = argc > 5 ? atoi(argv[5]) : 3;
        int frames = argc > 6 ? atoi(argv[6]) : 5;
        long size = 0;
        unsigned char* b = slurp(argv[4], size);
        if (!b || size < (long)w * h)
            {
            printf("ERR file\n");
            return 2;
            }
        int r = robust(b, w, h, maxAtt, frames);
        free(b);
        return r;
        }
    if (argc == 6 && !strcmp(argv[1], "variant"))
        {
        int v = atoi(argv[2]), w = atoi(argv[3]), h = atoi(argv[4]);
        long size = 0;
        unsigned char* b = slurp(argv[5], size);
        if (!b || size < (long)w * h)
            {
            printf("ERR file\n");
            return 2;
            }
        RsQrDecoder d;
        char out[512];
        RsQrStats st;
        double t0 = now_ms();
        int n = d.DecodeVariant(b, w, h, w, v, out, sizeof(out), &st);
        double ms = now_ms() - t0;
        free(b);
        printf("%s %d %.1f\n", n > 0 ? "FOUND" : "NONE", st.grids, ms);
        if (n > 0)
            {
            fwrite(out, 1, n, stdout);
            printf("\n");
            return 0;
            }
        return n < 0 ? 2 : 1;
        }
    if (argc == 5 && !strcmp(argv[1], "decode"))
        {
        int w = atoi(argv[2]), h = atoi(argv[3]);
        long size = 0;
        unsigned char* b = slurp(argv[4], size);
        if (!b || size < (long)w * h)
            {
            printf("ERR file\n");
            return 2;
            }
        int r = decode(b, w, h);
        free(b);
        return r;
        }
    if (argc == 8 && !strcmp(argv[1], "convert"))
        {
        const char* f = argv[2];
        int fmt = !strcmp(f, "565") ? RS_PIX_RGB565 : !strcmp(f, "444") ? RS_PIX_RGB444 :
                  !strcmp(f, "bgr24") ? RS_PIX_BGR24 : RS_PIX_BGRX32;
        int w = atoi(argv[3]), h = atoi(argv[4]), stride = atoi(argv[5]), step = atoi(argv[6]);
        long size = 0;
        unsigned char* b = slurp(argv[7], size);
        if (!b || size < (long)stride * h)
            {
            printf("ERR file\n");
            return 2;
            }
        int ow = step == 2 ? w / 2 : w, oh = step == 2 ? h / 2 : h;
        unsigned char* g = (unsigned char*)malloc(ow * oh);
        rs_qr_to_gray(b, fmt, w, h, stride, step, g);
        int r = decode(g, ow, oh);
        free(g);
        free(b);
        return r;
        }
    if (argc == 3 && !strcmp(argv[1], "parse"))
        {
        long size = 0;
        unsigned char* b = slurp(argv[2], size);
        if (!b)
            {
            printf("ERR file\n");
            return 2;
            }
        RsPairing p;
        int r = rs_parse_pairing((const char*)b, (int)size, &p);
        free(b);
        if (r != RS_PAIR_OK)
            {
            printf("ERR %d %s\n", r, rs_pairing_error(r));
            return 1;
            }
        printf("OK %s|%d|%s|%s\n", p.host, p.port, p.key, p.name);
        return 0;
        }
    fprintf(stderr, "usage: rsqr_cli decode W H FILE | convert FMT W H STRIDE STEP FILE | "
                    "parse FILE\n");
    return 2;
    }
