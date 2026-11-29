// RetroSync native: QR decoding and the pairing payload (see qr_scan.h).
#include "qr_scan.h"
#include "qr_glue.h"
#include "qr_libc/qr_libc.h"
#include "rs_core.h"

RsQrDecoder::RsQrDecoder()
    : iQ(rs_qr_new()), iSeen(0), iWork(0), iBlocks(0), iCols(0), iWorkCap(0), iBlockCap(0), iColCap(0)
    {
    }

RsQrDecoder::~RsQrDecoder()
    {
    rs_qr_free(iQ);
    qr_free(iWork);
    qr_free(iBlocks);
    qr_free(iCols);
    }

int RsQrDecoder::Decode(const unsigned char* gray, int w, int h, int stride, char* out,
                        int outMax)
    {
    iSeen = 0;
    if (!iQ)
        return -1;
    return rs_qr_scan(iQ, gray, w, h, stride, out, outMax, &iSeen);
    }

const char* rs_qr_variant_name(int aVariant)
    {
    switch (aVariant)
        {
        case RS_QV_PLAIN: return "plain";
        case RS_QV_ADAPTIVE: return "adaptive";
        case RS_QV_SHARPEN: return "sharpened";
        case RS_QV_ZOOM: return "centre 2x";
        case RS_QV_INVERT: return "inverted";
        default: return "?";
        }
    }

const char* rs_qr_error_name(int aErr)
    {
    return aErr ? rs_qr_strerror(aErr) : "none";
    }

bool RsQrDecoder::ReserveCols(int w, int** aCols)
    {
    if (w > iColCap)
        {
        qr_free(iCols);
        iCols = (int*)qr_malloc((qr_size_t)w * sizeof(int));
        iColCap = iCols ? w : 0;
        if (!iCols)
            return false;
        }
    *aCols = iCols;
    return true;
    }

bool RsQrDecoder::Reserve(int w, int h)
    {
    int need = w * h;
    if (need > iWorkCap)
        {
        qr_free(iWork);
        iWork = (unsigned char*)qr_malloc((qr_size_t)need);
        iWorkCap = iWork ? need : 0;
        if (!iWork)
            return false;
        }
    return true;
    }

int RsQrDecoder::Pass(const unsigned char* img, int w, int h, int stride, char* out,
                      int outMax, RsQrStats* st)
    {
    rs_qr_info info;
    int n = rs_qr_scan_ex(iQ, img, w, h, stride, out, outMax, &info);
    st->attempts++;
    if (info.capstones > st->capstones)
        st->capstones = info.capstones;
    if (info.grids > st->grids)
        st->grids = info.grids;
    if (info.err)
        st->err = info.err;
    return n;
    }

// the 1st and 99th percentile -> 0 and 255 (a lookup table)
static void stretch_lut(const unsigned char* gray, int w, int h, int stride, unsigned char* lut)
    {
    unsigned hist[256];
    rs_memset(hist, 0, sizeof(hist));
    // every other pixel of every other row is plenty for a histogram
    int n = 0;
    for (int y = 0; y < h; y += 2)
        {
        const unsigned char* row = gray + y * stride;
        for (int x = 0; x < w; x += 2)
            {
            hist[row[x]]++;
            n++;
            }
        }
    int cut = n / 100;
    int lo = 0, hi = 255, acc = 0;
    while (lo < 255 && acc + (int)hist[lo] <= cut)
        acc += hist[lo++];
    acc = 0;
    while (hi > 0 && acc + (int)hist[hi] <= cut)
        acc += hist[hi--];
    if (hi - lo < 8)
        {
        // flat picture: nothing to stretch
        for (int i = 0; i < 256; i++)
            lut[i] = (unsigned char)i;
        return;
        }
    int range = hi - lo;
    for (int i = 0; i < 256; i++)
        {
        int v = i <= lo ? 0 : i >= hi ? 255 : ((i - lo) * 255 + range / 2) / range;
        lut[i] = (unsigned char)v;
        }
    }

const unsigned char* RsQrDecoder::MakeVariant(const unsigned char* gray, int w, int h,
                                              int stride, int aVariant)
    {
    if (aVariant == RS_QV_PLAIN)
        return gray;
    if (!Reserve(w, h))
        return 0;
    unsigned char* dst = iWork;
    unsigned char lut[256];
    if (aVariant == RS_QV_INVERT)
        {
        for (int y = 0; y < h; y++)
            {
            const unsigned char* s = gray + y * stride;
            unsigned char* d = dst + y * w;
            for (int x = 0; x < w; x++)
                d[x] = (unsigned char)(255 - s[x]);
            }
        return dst;
        }
    stretch_lut(gray, w, h, stride, lut);
    if (aVariant == RS_QV_SHARPEN)
        {
        // unsharp mask, p + 1.5 (p - mean5x5): the edges a defocused lens
        // spreads over 2-3 pixels get steep again (sliding column sums)
        int* col = 0;
        if (!ReserveCols(w, &col))
            return 0;
        for (int x = 0; x < w; x++)
            col[x] = 0;
        // col[x] = sum of rows y-2..y+2 (clamped) at column x
        for (int y = 0; y < h; y++)
            {
            if (y == 0)
                {
                for (int x = 0; x < w; x++)
                    {
                    int c = 0;
                    for (int j = -2; j <= 2; j++)
                        {
                        int yy = j < 0 ? 0 : j >= h ? h - 1 : j;
                        c += gray[yy * stride + x];
                        }
                    col[x] = c;
                    }
                }
            else
                {
                int ya = y - 3 < 0 ? 0 : y - 3, yb = y + 2 >= h ? h - 1 : y + 2;
                const unsigned char* ra = gray + ya * stride;
                const unsigned char* rb = gray + yb * stride;
                for (int x = 0; x < w; x++)
                    col[x] += rb[x] - ra[x];
                }
            const unsigned char* s = gray + y * stride;
            unsigned char* d = dst + y * w;
            int sum = 3 * col[0] + col[1] + col[2];          // x = -2..2, clamped
            for (int x = 0; x < w; x++)
                {
                int mean = (sum * 2621 + 32768) >> 16;      // / 25
                int v = s[x] + ((3 * (s[x] - mean)) >> 1);
                if (v < 0)
                    v = 0;
                else if (v > 255)
                    v = 255;
                d[x] = lut[v];
                int xa = x - 2 < 0 ? 0 : x - 2, xb = x + 3 >= w ? w - 1 : x + 3;
                sum += col[xb] - col[xa];
                }
            }
        return dst;
        }
    if (aVariant == RS_QV_ZOOM)
        {
        // the centre half of each side, twice as big (bilinear, integer)
        int cw = w / 2, ch = h / 2;
        int x0 = (w - cw) / 2, y0 = (h - ch) / 2;
        for (int y = 0; y < h; y++)
            {
            int sy = y >> 1;
            const unsigned char* r0 = gray + (y0 + sy) * stride + x0;
            const unsigned char* r1 = (y & 1) && sy + 1 < ch ? r0 + stride : r0;
            unsigned char* d = dst + y * w;
            for (int x = 0; x < w; x++)
                {
                int sx = x >> 1;
                int sx1 = (x & 1) && sx + 1 < cw ? sx + 1 : sx;
                int v = r0[sx] + r0[sx1] + r1[sx] + r1[sx1];
                d[x] = lut[(v + 2) >> 2];
                }
            }
        return dst;
        }
    // RS_QV_ADAPTIVE: mean of the surrounding 3x3 blocks, minus a little
    int bs = (w < h ? w : h) / 16;
    if (bs < 8)
        bs = 8;
    int bw = (w + bs - 1) / bs, bh = (h + bs - 1) / bs;
    int need = 2 * bw * bh;
    if (need > iBlockCap)
        {
        qr_free(iBlocks);
        iBlocks = (int*)qr_malloc((qr_size_t)need * sizeof(int));
        iBlockCap = iBlocks ? need : 0;
        if (!iBlocks)
            return 0;
        }
    int* mean = iBlocks;
    int* local = iBlocks + bw * bh;
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++)
            {
            int xa = bx * bs, ya = by * bs;
            int xb = xa + bs < w ? xa + bs : w, yb = ya + bs < h ? ya + bs : h;
            int sum = 0;
            for (int y = ya; y < yb; y++)
                {
                const unsigned char* s = gray + y * stride;
                for (int x = xa; x < xb; x++)
                    sum += lut[s[x]];
                }
            mean[by * bw + bx] = sum / ((xb - xa) * (yb - ya));
            }
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++)
            {
            int sum = 0, n = 0;
            for (int j = by - 1; j <= by + 1; j++)
                for (int i = bx - 1; i <= bx + 1; i++)
                    if (i >= 0 && j >= 0 && i < bw && j < bh)
                        {
                        sum += mean[j * bw + i];
                        n++;
                        }
            local[by * bw + bx] = sum / n - 6;
            }
    for (int y = 0; y < h; y++)
        {
        const unsigned char* s = gray + y * stride;
        unsigned char* d = dst + y * w;
        const int* lrow = local + (y / bs) * bw;
        for (int x = 0; x < w; x++)
            d[x] = lut[s[x]] < lrow[x / bs] ? 0 : 255;
        }
    return dst;
    }

int RsQrDecoder::DecodeVariant(const unsigned char* gray, int w, int h, int stride,
                               int aVariant, char* out, int outMax, RsQrStats* aStats)
    {
    RsQrStats dummy;
    RsQrStats* st = aStats ? aStats : &dummy;
    rs_memset(st, 0, sizeof(*st));
    st->variant = aVariant;
    iSeen = 0;
    if (!iQ || !gray || w < 21 || h < 21 || stride < w)
        return -1;
    const unsigned char* img = MakeVariant(gray, w, h, stride, aVariant);
    if (!img)
        return -1;
    int n = Pass(img, w, h, img == gray ? stride : w, out, outMax, st);
    iSeen = st->grids;
    st->result = n > 0 ? RS_QR_OK : st->grids > 0 ? RS_QR_SEEN : RS_QR_NONE;
    return n;
    }

int RsQrDecoder::DecodeRobust(const unsigned char* gray, int w, int h, int stride, char* out,
                              int outMax, unsigned aJob, int aMaxAttempts, RsQrStats* aStats)
    {
    RsQrStats dummy;
    RsQrStats* st = aStats ? aStats : &dummy;
    rs_memset(st, 0, sizeof(*st));
    iSeen = 0;
    if (!iQ || !gray || w < 21 || h < 21 || stride < w)
        return -1;
    if (aMaxAttempts < 1)
        aMaxAttempts = 1;
    // the plain picture, the variant of this job, then (only when a grid
    // was seen and failed) the ones most likely to fix that
    int order[RS_QV_COUNT + 2];
    int n = 0;
    order[n++] = RS_QV_PLAIN;
    order[n++] = 1 + (int)(aJob % (RS_QV_COUNT - 1));
    order[n++] = RS_QV_SHARPEN;
    order[n++] = RS_QV_ADAPTIVE;
    order[n++] = RS_QV_ZOOM;
    bool tried[RS_QV_COUNT];
    for (int i = 0; i < RS_QV_COUNT; i++)
        tried[i] = false;
    int r = 0;
    for (int i = 0; i < n && st->attempts < aMaxAttempts; i++)
        {
        int v = order[i];
        if (tried[v])
            continue;
        if (i >= 2 && st->grids == 0)
            break;                       // nothing seen: do not spend more on this frame
        tried[v] = true;
        st->variant = v;
        const unsigned char* img = MakeVariant(gray, w, h, stride, v);
        if (!img)
            return -1;
        r = Pass(img, w, h, img == gray ? stride : w, out, outMax, st);
        if (r != 0)
            break;
        }
    iSeen = st->grids;
    st->result = r > 0 ? RS_QR_OK : st->grids > 0 ? RS_QR_SEEN : RS_QR_NONE;
    return r;
    }

// --------------------------------------------------------------------------
// camera frames to luminance

static inline int luma(const unsigned char* row, int format, int x)
    {
    int r, g, b;
    if (format == RS_PIX_RGB565)
        {
        unsigned v = row[2 * x] | (row[2 * x + 1] << 8);
        r = (v >> 8) & 0xF8;
        g = (v >> 3) & 0xFC;
        b = (v << 3) & 0xF8;
        }
    else if (format == RS_PIX_RGB444)
        {
        unsigned v = row[2 * x] | (row[2 * x + 1] << 8);
        r = ((v >> 8) & 0xF) * 17;
        g = ((v >> 4) & 0xF) * 17;
        b = (v & 0xF) * 17;
        }
    else if (format == RS_PIX_BGR24)
        {
        const unsigned char* p = row + 3 * x;
        b = p[0];
        g = p[1];
        r = p[2];
        }
    else
        {
        const unsigned char* p = row + 4 * x;
        b = p[0];
        g = p[1];
        r = p[2];
        }
    // 0.299 R + 0.587 G + 0.114 B, full range
    return (77 * r + 150 * g + 29 * b + 128) >> 8;
    }

void rs_qr_to_gray(const void* src, int format, int w, int h, int strideBytes, int step,
                   unsigned char* dst)
    {
    const unsigned char* base = (const unsigned char*)src;
    if (step <= 1)
        {
        for (int y = 0; y < h; y++)
            {
            const unsigned char* row = base + y * strideBytes;
            for (int x = 0; x < w; x++)
                *dst++ = (unsigned char)luma(row, format, x);
            }
        return;
        }
    int ow = w / step, oh = h / step;
    int nn = step * step;
    for (int y = 0; y < oh; y++)
        {
        const unsigned char* r0 = base + (step * y) * strideBytes;
        for (int x = 0; x < ow; x++)
            {
            int s = 0;
            const unsigned char* r = r0;
            for (int j = 0; j < step; j++, r += strideBytes)
                for (int i = 0; i < step; i++)
                    s += luma(r, format, step * x + i);
            *dst++ = (unsigned char)((s + nn / 2) / nn);
            }
        }
    }

// --------------------------------------------------------------------------
// the payload

static const char KPrefix[] = "RETROSYNC1;";

// decimal digits only, no sign, no leading zero (except "0"), at most maxDigits
static bool parse_dec(const char* s, int n, int maxDigits, int& out)
    {
    if (n < 1 || n > maxDigits)
        return false;
    if (n > 1 && s[0] == '0')
        return false;
    int v = 0;
    for (int i = 0; i < n; i++)
        {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10 + (s[i] - '0');
        }
    out = v;
    return true;
    }

static bool parse_host(const char* s, int n, char* out)
    {
    int oct[4];
    int part = 0, start = 0;
    for (int i = 0; i <= n; i++)
        {
        if (i == n || s[i] == '.')
            {
            if (part > 3 || !parse_dec(s + start, i - start, 3, oct[part]) || oct[part] > 255)
                return false;
            part++;
            start = i + 1;
            }
        }
    if (part != 4)
        return false;
    // not "this network", loopback, multicast, reserved or broadcast
    if (oct[0] == 0 || oct[0] == 127 || oct[0] >= 224)
        return false;
    RsStr h;
    for (int i = 0; i < 4; i++)
        {
        if (i)
            h.AddC('.');
        h.AddInt(oct[i]);
        }
    rs_memcpy(out, h.c(), h.Len() + 1);
    return true;
    }

static bool name_char(char c)
    {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == ' ' || c == '.' || c == '_' || c == '-';
    }

static int parse_fields(const char* data, int len, RsPairing* out)
    {
    if (!data || len <= 0)
        return RS_PAIR_EEMPTY;
    // a trailing CR / LF from a sloppy generator is harmless; drop it
    while (len > 0 && (data[len - 1] == '\n' || data[len - 1] == '\r'))
        len--;
    if (len <= 0)
        return RS_PAIR_EEMPTY;
    if (len > RS_PAIR_MAX_PAYLOAD)
        return RS_PAIR_ELONG;
    for (int i = 0; i < len; i++)
        {
        unsigned char c = (unsigned char)data[i];
        if (c < 0x20 || c > 0x7e)
            return RS_PAIR_ECHAR;
        }
    int pl = sizeof(KPrefix) - 1;
    if (len < pl || rs_strncmp(data, KPrefix, pl) != 0)
        return RS_PAIR_EPREFIX;
    bool haveH = false, haveP = false, haveK = false, haveN = false;
    int pos = pl;
    while (pos <= len)
        {
        int e = pos;
        while (e < len && data[e] != ';')
            e++;
        const char* f = data + pos;
        int fl = e - pos;
        if (fl == 0)
            {
            // one trailing ';' is tolerated, an empty field in the middle is not
            if (e == len && pos == len && pos > pl)
                break;
            return RS_PAIR_EFIELD;
            }
        int eq = 0;
        while (eq < fl && f[eq] != '=')
            eq++;
        if (eq == 0 || eq == fl)
            return RS_PAIR_EFIELD;
        const char* v = f + eq + 1;
        int vl = fl - eq - 1;
        if (eq == 1 && f[0] == 'h')
            {
            if (haveH)
                return RS_PAIR_EDUP;
            haveH = true;
            if (!parse_host(v, vl, out->host))
                return RS_PAIR_EHOST;
            }
        else if (eq == 1 && f[0] == 'p')
            {
            if (haveP)
                return RS_PAIR_EDUP;
            haveP = true;
            if (!parse_dec(v, vl, 5, out->port) || out->port < 1 || out->port > 65535)
                return RS_PAIR_EPORT;
            }
        else if (eq == 1 && f[0] == 'k')
            {
            if (haveK)
                return RS_PAIR_EDUP;
            haveK = true;
            if (vl != 32)
                return RS_PAIR_EKEY;
            for (int i = 0; i < 32; i++)
                {
                char c = v[i];
                if (c >= 'A' && c <= 'F')
                    c = (char)(c + 32);
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                    return RS_PAIR_EKEY;
                out->key[i] = c;
                }
            out->key[32] = 0;
            }
        else if (eq == 1 && f[0] == 'n')
            {
            if (haveN)
                return RS_PAIR_EDUP;
            haveN = true;
            // trim spaces, then check
            while (vl > 0 && v[0] == ' ')
                {
                v++;
                vl--;
                }
            while (vl > 0 && v[vl - 1] == ' ')
                vl--;
            if (vl > RS_PAIR_NAME_MAX)
                return RS_PAIR_ENAME;
            for (int i = 0; i < vl; i++)
                {
                if (!name_char(v[i]))
                    return RS_PAIR_ENAME;
                out->name[i] = v[i];
                }
            out->name[vl] = 0;
            }
        else
            {
            // a field a later version may add: the key must look like one
            for (int i = 0; i < eq; i++)
                {
                if (!(f[i] >= 'a' && f[i] <= 'z'))
                    return RS_PAIR_EFIELD;
                }
            }
        pos = e + 1;
        }
    if (!haveH || !haveP || !haveK)
        return RS_PAIR_EMISSING;
    if (!out->name[0])
        rs_memcpy(out->name, "Computer", 9);
    return RS_PAIR_OK;
    }

int rs_parse_pairing(const char* data, int len, RsPairing* out)
    {
    if (!out)
        return RS_PAIR_EEMPTY;
    rs_memset(out, 0, sizeof(*out));
    int r = parse_fields(data, len, out);
    if (r != RS_PAIR_OK)
        rs_memset(out, 0, sizeof(*out));
    return r;
    }

const char* rs_pairing_error(int code)
    {
    switch (code)
        {
        case RS_PAIR_OK: return "OK";
        case RS_PAIR_EEMPTY: return "Empty code";
        case RS_PAIR_ELONG: return "Code too long";
        case RS_PAIR_ECHAR: return "Code has invalid characters";
        case RS_PAIR_EPREFIX: return "Not a RetroSync pairing code";
        case RS_PAIR_EFIELD: return "Malformed pairing code";
        case RS_PAIR_EDUP: return "Malformed pairing code (repeated field)";
        case RS_PAIR_EHOST: return "Bad server address in the code";
        case RS_PAIR_EPORT: return "Bad port in the code";
        case RS_PAIR_EKEY: return "Bad pairing key in the code";
        case RS_PAIR_ENAME: return "Bad server name in the code";
        case RS_PAIR_EMISSING: return "Pairing code is incomplete";
        default: return "Unknown error";
        }
    }
