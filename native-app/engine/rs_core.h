// RetroSync native: small portable building blocks (strings, arrays, file
// map, wire encoding). No STL and no C library: the same code builds with
// g++ on a PC (tests) and with GCCE 3.4 for Symbian S60 3rd Edition, where
// there is no libc unless Open C is installed.
#ifndef RS_CORE_H
#define RS_CORE_H

typedef long long rs_i64;

int  rs_strlen(const char* s);
int  rs_strcmp(const char* a, const char* b);      // unsigned bytes
int  rs_strncmp(const char* a, const char* b, int n);
void rs_memcpy(void* d, const void* s, int n);
void rs_memmove(void* d, const void* s, int n);
void rs_memset(void* d, int c, int n);
bool rs_isalnum(char c);                            // ASCII only

// Growable byte string, always NUL terminated. UTF-8 by convention.
class RsStr
    {
public:
    RsStr();
    RsStr(const char* s);
    RsStr(const char* s, int n);
    RsStr(const RsStr& o);
    ~RsStr();
    RsStr& operator=(const RsStr& o);
    RsStr& operator=(const char* s);

    const char* c() const { return iBuf ? iBuf : ""; }
    int Len() const { return iLen; }
    bool Empty() const { return iLen == 0; }
    char At(int i) const { return iBuf[i]; }
    char Last() const { return iLen ? iBuf[iLen - 1] : 0; }

    void Clear();
    void Truncate(int n);
    RsStr& Add(const char* s);
    RsStr& Add(const char* s, int n);
    RsStr& Add(const RsStr& s) { return Add(s.c(), s.Len()); }
    RsStr& AddC(char c);
    RsStr& AddInt(rs_i64 v);
    void SetAt(int i, char c) { iBuf[i] = c; }

    bool Eq(const char* s) const { return rs_strcmp(c(), s) == 0; }
    bool StartsWith(const char* s) const;
    bool EndsWith(const char* s) const;
    int Find(const char* s, int from = 0) const;
    int FindC(char ch, int from = 0) const;
    int RFindC(char ch) const;
    RsStr Sub(int from, int n = -1) const;
    void Replace(char from, char to);
    void Strip();                  // spaces, tabs, CR, LF at both ends
    void Lower();                  // ASCII

private:
    bool Reserve(int n);
    char* iBuf;
    int iLen;
    int iCap;
    };

template <class T> class RsVec
    {
public:
    RsVec() : iData(0), iCount(0), iCap(0) {}
    ~RsVec() { delete[] iData; }
    int Count() const { return iCount; }
    T& operator[](int i) { return iData[i]; }
    const T& operator[](int i) const { return iData[i]; }
    bool Append(const T& v)
        {
        if (iCount == iCap && !Grow())
            return false;
        iData[iCount++] = v;
        return true;
        }
    void RemoveAt(int i)
        {
        for (int j = i; j + 1 < iCount; j++)
            iData[j] = iData[j + 1];
        iCount--;
        }
    void Clear() { delete[] iData; iData = 0; iCount = 0; iCap = 0; }
private:
    bool Grow()
        {
        int nc = iCap ? iCap * 2 : 8;
        T* n = new T[nc];
        if (!n)
            return false;
        for (int i = 0; i < iCount; i++)
            n[i] = iData[i];
        delete[] iData;
        iData = n;
        iCap = nc;
        return true;
        }
    RsVec(const RsVec&);
    RsVec& operator=(const RsVec&);
    T* iData;
    int iCount;
    int iCap;
    };

// {relpath: (size, mtime)} kept sorted by path (byte order = code point order)
struct RsEntry
    {
    RsStr path;
    rs_i64 size;
    rs_i64 mtime;
    };

class RsFileMap
    {
public:
    RsFileMap();
    ~RsFileMap();
    int Count() const { return iCount; }
    RsEntry* At(int i) const { return iItems[i]; }
    RsEntry* Find(const char* path) const;
    bool Set(const char* path, rs_i64 size, rs_i64 mtime);
    void Remove(const char* path);
    void Clear();
    // bulk load: add in any order, then Sort() once
    bool AddUnsorted(const char* path, rs_i64 size, rs_i64 mtime);
    void Sort();
private:
    int Lower(const char* path) const;
    bool Grow();
    RsFileMap(const RsFileMap&);
    RsFileMap& operator=(const RsFileMap&);
    RsEntry** iItems;
    int iCount;
    int iCap;
    };

// wire encoding, identical to enc()/dec() in rssync.py and retrosyncd.py
void rs_enc(const char* path, RsStr& out);
bool rs_dec(const char* text, RsStr& out);      // false on a bad escape

// tiny glob, * and ?, on UTF-8 characters (same as rssync._match)
bool rs_match(const char* pat, const char* name);

bool rs_parse_int(const char* s, rs_i64& out);   // optional sign, digits only
void rs_split(const char* s, char sep, RsVec<RsStr>& out);

void rs_human_size(rs_i64 n, RsStr& out);
void rs_human_duration(rs_i64 sec, RsStr& out);

#endif
