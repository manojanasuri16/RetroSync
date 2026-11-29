// RetroSync native: POSIX implementation of RsPlatform, used to run the
// portable engine on a PC against the real retrosyncd (tests/).
#include "rs_posix.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

class PosixFile : public RsFile
    {
public:
    PosixFile(int fd) : iFd(fd) {}
    ~PosixFile() { close(iFd); }
    int Read(void* buf, int n)
        {
        ssize_t r = read(iFd, buf, n);
        return r < 0 ? -1 : (int)r;
        }
    int Write(const void* buf, int n)
        {
        const char* p = (const char*)buf;
        while (n > 0)
            {
            ssize_t r = write(iFd, p, n);
            if (r <= 0)
                return -1;
            p += r;
            n -= (int)r;
            }
        return 0;
        }
    int Seek(rs_i64 off) { return lseek(iFd, (off_t)off, SEEK_SET) < 0 ? -1 : 0; }
    rs_i64 Size()
        {
        struct stat st;
        return fstat(iFd, &st) < 0 ? -1 : (rs_i64)st.st_size;
        }
private:
    int iFd;
    };

class PosixSocket : public RsSocket
    {
public:
    PosixSocket(int fd) : iFd(fd) {}
    ~PosixSocket() { close(iFd); }
    int Send(const void* buf, int n)
        {
        const char* p = (const char*)buf;
        while (n > 0)
            {
            ssize_t r = send(iFd, p, n, MSG_NOSIGNAL);
            if (r <= 0)
                return -1;
            p += r;
            n -= (int)r;
            }
        return 0;
        }
    int Recv(void* buf, int max)
        {
        ssize_t r = recv(iFd, buf, max, 0);
        return r < 0 ? -1 : (int)r;
        }
private:
    int iFd;
    };

class PosixUdp : public RsUdp
    {
public:
    PosixUdp(int fd) : iFd(fd) {}
    ~PosixUdp() { close(iFd); }
    int SendTo(const char* host, int port, const void* buf, int n)
        {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        if (inet_pton(AF_INET, host, &a.sin_addr) != 1)
            return -1;
        return sendto(iFd, buf, n, 0, (struct sockaddr*)&a, sizeof(a)) < 0 ? -1 : 0;
        }
    int RecvFrom(void* buf, int max, int timeoutMs, RsStr& fromHost)
        {
        struct pollfd p;
        p.fd = iFd;
        p.events = POLLIN;
        int r = poll(&p, 1, timeoutMs);
        if (r <= 0)
            return r;
        struct sockaddr_in a;
        socklen_t al = sizeof(a);
        ssize_t n = recvfrom(iFd, buf, max, 0, (struct sockaddr*)&a, &al);
        if (n < 0)
            return -1;
        char h[64];
        inet_ntop(AF_INET, &a.sin_addr, h, sizeof(h));
        fromHost = h;
        return (int)n;
        }
private:
    int iFd;
    };

PosixPlatform::PosixPlatform(bool echo) : iEcho(echo)
    {
    srand((unsigned)time(0) ^ (unsigned)getpid());
    }

char PosixPlatform::Sep() { return '/'; }

int PosixPlatform::Stat(const char* path, rs_i64* size, rs_i64* mtime)
    {
    struct stat st;
    if (stat(path, &st) != 0)
        return RS_NONE;
    if (size)
        *size = (rs_i64)st.st_size;
    if (mtime)
        *mtime = (rs_i64)st.st_mtime;
    return S_ISDIR(st.st_mode) ? RS_DIR : RS_FILE;
    }

int PosixPlatform::ListDir(const char* path, RsDirSink& sink)
    {
    DIR* d = opendir(path);
    if (!d)
        return -1;
    struct dirent* e;
    while ((e = readdir(d)) != 0)
        {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        RsStr full(path);
        full.AddC('/').Add(e->d_name);
        struct stat st;
        if (stat(full.c(), &st) != 0)
            continue;
        sink.Entry(e->d_name, S_ISDIR(st.st_mode), (rs_i64)st.st_size, (rs_i64)st.st_mtime);
        }
    closedir(d);
    return 0;
    }

RsFile* PosixPlatform::Open(const char* path, int mode)
    {
    int fl = O_RDONLY;
    if (mode == RS_WRITE)
        fl = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode == RS_APPEND)
        fl = O_WRONLY | O_CREAT | O_APPEND;
    int fd = open(path, fl, 0644);
    if (fd < 0)
        return 0;
    return new PosixFile(fd);
    }

int PosixPlatform::Remove(const char* path) { return unlink(path) == 0 ? 0 : -1; }

int PosixPlatform::Rename(const char* from, const char* to)
    {
    // Symbian's rename does not replace: behave the same here so the PC tests
    // exercise the same code paths
    struct stat st;
    if (stat(to, &st) == 0)
        return -1;
    // tests: RS_TRASH_OTHER_DRIVE=1 makes moves into a trash folder fail, as a
    // rename from C: to E: does on the phone
    if (getenv("RS_TRASH_OTHER_DRIVE") && strstr(to, "/trash/"))
        return -1;
    return rename(from, to) == 0 ? 0 : -1;
    }

int PosixPlatform::MkDirs(const char* path)
    {
    RsStr p(path);
    for (int i = 1; i <= p.Len(); i++)
        {
        if (i == p.Len() || p.At(i) == '/')
            {
            RsStr part = p.Sub(0, i);
            struct stat st;
            if (stat(part.c(), &st) == 0)
                {
                if (!S_ISDIR(st.st_mode))
                    return -1;
                continue;
                }
            if (mkdir(part.c(), 0755) != 0 && errno != EEXIST)
                return -1;
            }
        }
    return 0;
    }

int PosixPlatform::RmDir(const char* path) { return rmdir(path) == 0 ? 0 : -1; }

int PosixPlatform::SetMtime(const char* path, rs_i64 mtime)
    {
    struct utimbuf u;
    u.actime = (time_t)mtime;
    u.modtime = (time_t)mtime;
    return utime(path, &u) == 0 ? 0 : -1;
    }

rs_i64 PosixPlatform::Now() { return (rs_i64)time(0); }

rs_i64 PosixPlatform::NowMs()
    {
    struct timeval tv;
    gettimeofday(&tv, 0);
    return (rs_i64)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    }

void PosixPlatform::Stamp(RsStr& out)
    {
    time_t t = time(0);
    struct tm lt;
    localtime_r(&t, &lt);
    char b[32];
    strftime(b, sizeof(b), "%Y%m%d-%H%M%S", &lt);
    out = b;
    }

unsigned PosixPlatform::Random() { return (unsigned)rand(); }

RsSocket* PosixPlatform::Connect(const char* host, int port, int timeoutSec, RsStr& err)
    {
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = 0;
    char ps[16];
    snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) != 0 || !res)
        {
        err = "unknown host";
        return 0;
        }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        {
        freeaddrinfo(res);
        err = "no socket";
        return 0;
        }
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0)
        {
        err = strerror(errno);
        close(fd);
        freeaddrinfo(res);
        return 0;
        }
    freeaddrinfo(res);
    struct timeval tv;
    tv.tv_sec = timeoutSec;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return new PosixSocket(fd);
    }

RsUdp* PosixPlatform::OpenUdp()
    {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    return new PosixUdp(fd);
    }

void PosixPlatform::Log(const char* msg)
    {
    if (iEcho)
        fprintf(stderr, "LOG %s\n", msg);
    }
