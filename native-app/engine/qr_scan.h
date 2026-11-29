// RetroSync native: "Scan QR to pair". Finds and decodes a QR code in an
// 8-bit grayscale camera frame (quirc, third_party/quirc, ISC licence) and
// checks the pairing payload the server shows:
//
//   RETROSYNC1;h=<ipv4>;p=<port>;k=<32 hex chars>;n=<name>
//
// Portable (no STL, no libc): built with g++ for the tests and GCCE for the
// phone.
#ifndef RS_QR_SCAN_H
#define RS_QR_SCAN_H

struct rs_qr;

// What a decode found (DecodeRobust), for the log and the screen.
enum TRsQrResult
    {
    RS_QR_NONE = 0,       // no QR code candidate in the frame
    RS_QR_SEEN = 1,       // a candidate grid, but it did not decode
    RS_QR_OK = 2          // decoded (payload in out)
    };

// The picture variants DecodeRobust tries (all integer arithmetic):
enum TRsQrVariant
    {
    RS_QV_PLAIN = 0,      // as is (quirc's global Otsu threshold)
    RS_QV_ADAPTIVE,       // contrast stretched, local-mean threshold (uneven light)
    RS_QV_SHARPEN,        // contrast stretched + 5x5 unsharp mask (out of focus)
    RS_QV_ZOOM,           // centre half, stretched, upscaled 2x (small code)
    RS_QV_INVERT,         // light code on dark
    RS_QV_COUNT
    };

struct RsQrStats
    {
    int result;           // TRsQrResult
    int attempts;         // quirc passes run on this frame
    int capstones;        // most finder patterns seen in one pass
    int grids;            // most candidate grids in one pass
    int err;              // quirc error of the last grid that failed (0 none)
    int variant;          // the variant that decoded, or the last one tried
    };

class RsQrDecoder
    {
public:
    RsQrDecoder();
    ~RsQrDecoder();
    bool Ok() const { return iQ != 0; }
    // gray: w x h luminance bytes, stride bytes per row. Returns the payload
    // length (> 0) copied into out (NUL terminated), 0 if no code decoded,
    // -1 out of memory / bad size. Seen() = QR candidates in the last frame.
    // One plain quirc pass.
    int Decode(const unsigned char* gray, int w, int h, int stride, char* out, int outMax);
    // The same, trying picture variants with a bounded cost: the plain
    // picture, then one other variant chosen by aJob (consecutive frames
    // cycle through all of them), and when a candidate grid is seen but
    // does not decode, more variants on the same frame, at most
    // aMaxAttempts quirc passes in all. aStats (may be 0) says what happened.
    int DecodeRobust(const unsigned char* gray, int w, int h, int stride, char* out,
                     int outMax, unsigned aJob, int aMaxAttempts, RsQrStats* aStats);
    // One variant only (tests)
    int DecodeVariant(const unsigned char* gray, int w, int h, int stride, int aVariant,
                      char* out, int outMax, RsQrStats* aStats);
    int Seen() const { return iSeen; }
private:
    int Pass(const unsigned char* img, int w, int h, int stride, char* out, int outMax,
             RsQrStats* st);
    const unsigned char* MakeVariant(const unsigned char* gray, int w, int h, int stride,
                                     int aVariant);
    bool Reserve(int w, int h);
    bool ReserveCols(int w, int** aCols);
    rs_qr* iQ;
    int iSeen;
    unsigned char* iWork;     // w x h, the variant picture
    int* iBlocks;             // block means for the adaptive threshold
    int* iCols;               // column sums for the sharpening
    int iWorkCap;
    int iBlockCap;
    int iColCap;
    RsQrDecoder(const RsQrDecoder&);
    RsQrDecoder& operator=(const RsQrDecoder&);
    };

const char* rs_qr_variant_name(int aVariant);
const char* rs_qr_error_name(int aErr);

// Camera frame -> 8-bit luminance (what the decoder takes). step 1 keeps the
// size, step n > 1 divides both sides by n (averaging n x n) for big frames
// (stills). dst gets
// (w / step) x (h / step) bytes, tightly packed. Formats as the viewfinder
// bitmaps come: 16-bit RGB565 (EColor64K), 12-bit xRGB4444 (EColor4K),
// 24-bit BGR (EColor16M), 32-bit BGRx (EColor16MU / EColor16MA).
enum TRsPixelFormat { RS_PIX_RGB565, RS_PIX_RGB444, RS_PIX_BGR24, RS_PIX_BGRX32 };
void rs_qr_to_gray(const void* src, int format, int w, int h, int strideBytes, int step,
                   unsigned char* dst);

enum TRsPairError
    {
    RS_PAIR_OK = 0,
    RS_PAIR_EEMPTY,       // nothing there
    RS_PAIR_ELONG,        // longer than any valid payload
    RS_PAIR_ECHAR,        // control, non-ASCII or NUL bytes
    RS_PAIR_EPREFIX,      // not RETROSYNC1; (another QR code, a URL, ...)
    RS_PAIR_EFIELD,       // a field without '=' or an empty field
    RS_PAIR_EDUP,         // the same field twice
    RS_PAIR_EHOST,        // h= is not a usable IPv4 address
    RS_PAIR_EPORT,        // p= is not 1..65535
    RS_PAIR_EKEY,         // k= is not 32 hex characters
    RS_PAIR_ENAME,        // n= too long or with characters outside [A-Za-z0-9 ._-]
    RS_PAIR_EMISSING      // h, p or k missing
    };

#define RS_PAIR_MAX_PAYLOAD 160
#define RS_PAIR_NAME_MAX 24

struct RsPairing
    {
    char host[16];        // dotted quad, canonical (no leading zeros)
    int port;
    char key[33];         // lower case hex
    char name[RS_PAIR_NAME_MAX + 1];   // trimmed; "Computer" when not given
    };

// Parses and validates a payload (len bytes, not NUL terminated). On any
// error *out is cleared and the error code returned; nothing partial leaks.
int rs_parse_pairing(const char* data, int len, RsPairing* out);
const char* rs_pairing_error(int code);

#endif
