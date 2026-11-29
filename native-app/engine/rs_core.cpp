// RetroSync native: portable building blocks. See rs_core.h.
#include "rs_core.h"

int rs_strlen(const char* s)
    {
    int n = 0;
    if (!s)
        return 0;
    while (s[n])
        n++;
    return n;
    }

int rs_strcmp(const char* a, const char* b)
    {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    while (*x && *x == *y)
        {
        x++;
        y++;
        }
    return (int)*x - (int)*y;
    }

int rs_strncmp(const char* a, const char* b, int n)
    {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (int i = 0; i < n; i++)
        {
        if (x[i] != y[i] || !x[i])
            return (int)x[i] - (int)y[i];
        }
    return 0;
    }

void rs_memcpy(void* d, const void* s, int n)
    {
    char* dd = (char*)d;
    const char* ss = (const char*)s;
    // word copy when both are aligned: this moves file data, keep it quick
    if ((((unsigned long)dd | (unsigned long)ss) & 3) == 0)
        {
        while (n >= 4)
            {
            *(unsigned int*)dd = *(const unsigned int*)ss;
            dd += 4;
            ss += 4;
            n -= 4;
            }
        }
    while (n-- > 0)
        *dd++ = *ss++;
    }

void rs_memmove(void* d, const void* s, int n)
    {
    char* dd = (char*)d;
    const char* ss = (const char*)s;
    if (dd == ss || n <= 0)
        return;
    if (dd < ss)
        {
        rs_memcpy(dd, ss, n);
        return;
        }
    while (n-- > 0)
        dd[n] = ss[n];
    }

void rs_memset(void* d, int c, int n)
    {
    char* dd = (char*)d;
    while (n-- > 0)
        *dd++ = (char)c;
    }

bool rs_isalnum(char c)
    {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

// --------------------------------------------------------------------------
// RsStr

RsStr::RsStr() : iBuf(0), iLen(0), iCap(0) {}

RsStr::RsStr(const char* s) : iBuf(0), iLen(0), iCap(0) { Add(s); }

RsStr::RsStr(const char* s, int n) : iBuf(0), iLen(0), iCap(0) { Add(s, n); }

RsStr::RsStr(const RsStr& o) : iBuf(0), iLen(0), iCap(0) { Add(o.c(), o.Len()); }

RsStr::~RsStr() { delete[] iBuf; }

RsStr& RsStr::operator=(const RsStr& o)
    {
    if (&o != this)
        {
        iLen = 0;
        Add(o.c(), o.Len());
        if (iBuf)
            iBuf[iLen] = 0;
        }
    return *this;
    }

RsStr& RsStr::operator=(const char* s)
    {
    if (s >= iBuf && iBuf && s < iBuf + iCap)
        {
        RsStr tmp(s);
        return *this = tmp;
        }
    iLen = 0;
    if (iBuf)
        iBuf[0] = 0;
    Add(s);
    return *this;
    }

bool RsStr::Reserve(int n)
    {
    if (n + 1 <= iCap)
        return true;
    int nc = iCap ? iCap : 16;
    while (nc < n + 1)
        nc = nc * 2;
    char* b = new char[nc];
    if (!b)
        return false;
    if (iLen)
        rs_memcpy(b, iBuf, iLen);
    b[iLen] = 0;
    delete[] iBuf;
    iBuf = b;
    iCap = nc;
    return true;
    }

void RsStr::Clear()
    {
    iLen = 0;
    if (iBuf)
        iBuf[0] = 0;
    }

void RsStr::Truncate(int n)
    {
    if (n < iLen && n >= 0)
        {
        iLen = n;
        iBuf[n] = 0;
        }
    }

RsStr& RsStr::Add(const char* s)
    {
    return Add(s, rs_strlen(s));
    }

RsStr& RsStr::Add(const char* s, int n)
    {
    if (n <= 0)
        {
        if (!iBuf)
            Reserve(0);
        return *this;
        }
    if (!Reserve(iLen + n))
        return *this;
    rs_memmove(iBuf + iLen, s, n);
    iLen += n;
    iBuf[iLen] = 0;
    return *this;
    }

RsStr& RsStr::AddC(char ch)
    {
    if (Reserve(iLen + 1))
        {
        iBuf[iLen++] = ch;
        iBuf[iLen] = 0;
        }
    return *this;
    }

RsStr& RsStr::AddInt(rs_i64 v)
    {
    char tmp[24];
    int n = 0;
    bool neg = v < 0;
    unsigned long long u = neg ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v;
    do
        {
        tmp[n++] = (char)('0' + (int)(u % 10));
        u = u / 10;
        }
    while (u);
    if (neg)
        AddC('-');
    while (n > 0)
        AddC(tmp[--n]);
    return *this;
    }

bool RsStr::StartsWith(const char* s) const
    {
    int n = rs_strlen(s);
    return n <= iLen && rs_strncmp(c(), s, n) == 0;
    }

bool RsStr::EndsWith(const char* s) const
    {
    int n = rs_strlen(s);
    return n <= iLen && rs_strncmp(c() + iLen - n, s, n) == 0;
    }

int RsStr::Find(const char* s, int from) const
    {
    int n = rs_strlen(s);
    for (int i = from; i + n <= iLen; i++)
        {
        if (rs_strncmp(iBuf + i, s, n) == 0)
            return i;
        }
    return -1;
    }

int RsStr::FindC(char ch, int from) const
    {
    for (int i = from; i < iLen; i++)
        {
        if (iBuf[i] == ch)
            return i;
        }
    return -1;
    }

int RsStr::RFindC(char ch) const
    {
    for (int i = iLen - 1; i >= 0; i--)
        {
        if (iBuf[i] == ch)
            return i;
        }
    return -1;
    }

RsStr RsStr::Sub(int from, int n) const
    {
    if (from < 0)
        from = 0;
    if (from > iLen)
        from = iLen;
    if (n < 0 || from + n > iLen)
        n = iLen - from;
    return RsStr(c() + from, n);
    }

void RsStr::Replace(char from, char to)
    {
    for (int i = 0; i < iLen; i++)
        {
        if (iBuf[i] == from)
            iBuf[i] = to;
        }
    }

static bool is_space(char c)
    {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

void RsStr::Strip()
    {
    int a = 0;
    while (a < iLen && is_space(iBuf[a]))
        a++;
    int b = iLen;
    while (b > a && is_space(iBuf[b - 1]))
        b--;
    if (a > 0)
        rs_memmove(iBuf, iBuf + a, b - a);
    if (iBuf)
        {
        iLen = b - a;
        iBuf[iLen] = 0;
        }
    }

void RsStr::Lower()
    {
    for (int i = 0; i < iLen; i++)
        {
        if (iBuf[i] >= 'A' && iBuf[i] <= 'Z')
            iBuf[i] = (char)(iBuf[i] + 32);
        }
    }

// --------------------------------------------------------------------------
// RsFileMap

RsFileMap::RsFileMap() : iItems(0), iCount(0), iCap(0) {}

RsFileMap::~RsFileMap()
    {
    Clear();
    }

void RsFileMap::Clear()
    {
    for (int i = 0; i < iCount; i++)
        delete iItems[i];
    delete[] iItems;
    iItems = 0;
    iCount = 0;
    iCap = 0;
    }

bool RsFileMap::Grow()
    {
    if (iCount < iCap)
        return true;
    int nc = iCap ? iCap * 2 : 64;
    RsEntry** n = new RsEntry*[nc];
    if (!n)
        return false;
    for (int i = 0; i < iCount; i++)
        n[i] = iItems[i];
    delete[] iItems;
    iItems = n;
    iCap = nc;
    return true;
    }

int RsFileMap::Lower(const char* path) const
    {
    int lo = 0;
    int hi = iCount;
    while (lo < hi)
        {
        int mid = (lo + hi) / 2;
        if (rs_strcmp(iItems[mid]->path.c(), path) < 0)
            lo = mid + 1;
        else
            hi = mid;
        }
    return lo;
    }

RsEntry* RsFileMap::Find(const char* path) const
    {
    int i = Lower(path);
    if (i < iCount && rs_strcmp(iItems[i]->path.c(), path) == 0)
        return iItems[i];
    return 0;
    }

bool RsFileMap::Set(const char* path, rs_i64 size, rs_i64 mtime)
    {
    int i = Lower(path);
    if (i < iCount && rs_strcmp(iItems[i]->path.c(), path) == 0)
        {
        iItems[i]->size = size;
        iItems[i]->mtime = mtime;
        return true;
        }
    if (!Grow())
        return false;
    RsEntry* e = new RsEntry;
    if (!e)
        return false;
    e->path = path;
    e->size = size;
    e->mtime = mtime;
    for (int j = iCount; j > i; j--)
        iItems[j] = iItems[j - 1];
    iItems[i] = e;
    iCount++;
    return true;
    }

void RsFileMap::Remove(const char* path)
    {
    int i = Lower(path);
    if (i < iCount && rs_strcmp(iItems[i]->path.c(), path) == 0)
        {
        delete iItems[i];
        for (int j = i; j + 1 < iCount; j++)
            iItems[j] = iItems[j + 1];
        iCount--;
        }
    }

bool RsFileMap::AddUnsorted(const char* path, rs_i64 size, rs_i64 mtime)
    {
    if (!Grow())
        return false;
    RsEntry* e = new RsEntry;
    if (!e)
        return false;
    e->path = path;
    e->size = size;
    e->mtime = mtime;
    iItems[iCount++] = e;
    return true;
    }

static void merge_sort(RsEntry** a, RsEntry** tmp, int n)
    {
    if (n < 2)
        return;
    if (n < 12)
        {
        for (int i = 1; i < n; i++)
            {
            RsEntry* v = a[i];
            int j = i - 1;
            while (j >= 0 && rs_strcmp(a[j]->path.c(), v->path.c()) > 0)
                {
                a[j + 1] = a[j];
                j--;
                }
            a[j + 1] = v;
            }
        return;
        }
    int h = n / 2;
    merge_sort(a, tmp, h);
    merge_sort(a + h, tmp, n - h);
    int i = 0, j = h, k = 0;
    while (i < h && j < n)
        {
        if (rs_strcmp(a[i]->path.c(), a[j]->path.c()) <= 0)
            tmp[k++] = a[i++];
        else
            tmp[k++] = a[j++];
        }
    while (i < h)
        tmp[k++] = a[i++];
    while (j < n)
        tmp[k++] = a[j++];
    for (i = 0; i < n; i++)
        a[i] = tmp[i];
    }

void RsFileMap::Sort()
    {
    if (iCount < 2)
        return;
    RsEntry** tmp = new RsEntry*[iCount];
    if (!tmp)
        return;
    merge_sort(iItems, tmp, iCount);
    delete[] tmp;
    // drop duplicates, the last one wins (like a dict assignment)
    int w = 0;
    for (int r = 0; r < iCount; r++)
        {
        if (w > 0 && rs_strcmp(iItems[w - 1]->path.c(), iItems[r]->path.c()) == 0)
            {
            delete iItems[w - 1];
            iItems[w - 1] = iItems[r];
            continue;
            }
        iItems[w++] = iItems[r];
        }
    iCount = w;
    }

// --------------------------------------------------------------------------
// wire encoding

static const char KHex[] = "0123456789ABCDEF";

void rs_enc(const char* path, RsStr& out)
    {
    out.Clear();
    for (const unsigned char* p = (const unsigned char*)path; *p; p++)
        {
        unsigned char b = *p;
        if ((b < 128 && rs_isalnum((char)b)) || b == '-' || b == '.' || b == '_' ||
            b == '~' || b == '/')
            {
            out.AddC((char)b);
            }
        else
            {
            out.AddC('%');
            out.AddC(KHex[b >> 4]);
            out.AddC(KHex[b & 15]);
            }
        }
    }

static int hexval(char c)
    {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
    }

bool rs_dec(const char* text, RsStr& out)
    {
    out.Clear();
    int n = rs_strlen(text);
    int i = 0;
    while (i < n)
        {
        char c = text[i];
        // rssync.dec(): "%" followed by two characters is an escape
        if (c == '%' && i + 2 < n)
            {
            int a = hexval(text[i + 1]);
            int b = hexval(text[i + 2]);
            if (a < 0 || b < 0)
                return false;
            out.AddC((char)(a * 16 + b));
            i += 3;
            continue;
            }
        out.AddC(c);
        i++;
        }
    return true;
    }

// --------------------------------------------------------------------------
// glob

static int u8len(unsigned char c)
    {
    if (c < 0x80)
        return 1;
    if ((c & 0xE0) == 0xC0)
        return 2;
    if ((c & 0xF0) == 0xE0)
        return 3;
    if ((c & 0xF8) == 0xF0)
        return 4;
    return 1;
    }

bool rs_match(const char* pat, const char* name)
    {
    if (rs_strcmp(pat, name) == 0)
        return true;
    int plen = rs_strlen(pat);
    int nlen = rs_strlen(name);
    int pi = 0, ni = 0, star = -1, mark = 0;
    while (ni < nlen)
        {
        int nl = u8len((unsigned char)name[ni]);
        if (ni + nl > nlen)
            nl = nlen - ni;
        int pl = 0;
        if (pi < plen)
            {
            pl = u8len((unsigned char)pat[pi]);
            if (pi + pl > plen)
                pl = plen - pi;
            }
        if (pi < plen && (pat[pi] == '?' ||
                          (pl == nl && rs_strncmp(pat + pi, name + ni, nl) == 0)))
            {
            pi += pat[pi] == '?' ? 1 : pl;
            ni += nl;
            }
        else if (pi < plen && pat[pi] == '*')
            {
            star = pi;
            mark = ni;
            pi++;
            }
        else if (star >= 0)
            {
            pi = star + 1;
            int ml = u8len((unsigned char)name[mark]);
            mark += ml;
            ni = mark;
            }
        else
            {
            return false;
            }
        }
    while (pi < plen && pat[pi] == '*')
        pi++;
    return pi == plen;
    }

// --------------------------------------------------------------------------
// numbers and text

bool rs_parse_int(const char* s, rs_i64& out)
    {
    int i = 0;
    while (s[i] == ' ')
        i++;
    bool neg = false;
    if (s[i] == '-' || s[i] == '+')
        {
        neg = s[i] == '-';
        i++;
        }
    if (s[i] < '0' || s[i] > '9')
        return false;
    rs_i64 v = 0;
    while (s[i] >= '0' && s[i] <= '9')
        {
        v = v * 10 + (s[i] - '0');
        i++;
        }
    while (s[i] == ' ')
        i++;
    if (s[i])
        return false;
    out = neg ? -v : v;
    return true;
    }

void rs_split(const char* s, char sep, RsVec<RsStr>& out)
    {
    out.Clear();
    int start = 0;
    int i = 0;
    for (;; i++)
        {
        if (s[i] == sep || s[i] == 0)
            {
            out.Append(RsStr(s + start, i - start));
            if (s[i] == 0)
                break;
            start = i + 1;
            }
        }
    }

static void add_tenths(rs_i64 tenths, const char* unit, RsStr& out)
    {
    out.AddInt(tenths / 10);
    out.AddC('.');
    out.AddInt(tenths % 10);
    out.AddC(' ');
    out.Add(unit);
    }

void rs_human_size(rs_i64 n, RsStr& out)
    {
    out.Clear();
    if (n < 0)
        n = 0;
    if (n < 1024)
        {
        out.AddInt(n);
        out.Add(" B");
        return;
        }
    const char* units[3] = { "KB", "MB", "GB" };
    rs_i64 div = 1024;
    for (int u = 0; u < 3; u++)
        {
        rs_i64 tenths = (n * 10 + div / 2) / div;
        if (tenths < 10240 || u == 2)
            {
            add_tenths(tenths, units[u], out);
            return;
            }
        div = div * 1024;
        }
    }

void rs_human_duration(rs_i64 sec, RsStr& out)
    {
    out.Clear();
    if (sec < 0)
        sec = 0;
    if (sec < 60)
        {
        out.AddInt(sec);
        out.AddC('s');
        return;
        }
    if (sec < 3600)
        {
        out.AddInt(sec / 60);
        out.Add("m ");
        if (sec % 60 < 10)
            out.AddC('0');
        out.AddInt(sec % 60);
        out.AddC('s');
        return;
        }
    out.AddInt(sec / 3600);
    out.Add("h ");
    rs_i64 m = (sec % 3600) / 60;
    if (m < 10)
        out.AddC('0');
    out.AddInt(m);
    out.AddC('m');
    }
