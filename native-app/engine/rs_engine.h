// RetroSync native: the RS/1 client engine, a port of pys60/rssync.py.
//
// Same decisions as the Python engine (three-way compare against the last
// agreed state, conflicts kept as *.sync-conflict-* copies, deletions moved
// to the trash, .rssync-part resume) with two speed-ups that stay inside the
// protocol: downloads keep a few GET requests in flight, and each upload
// chunk goes out in one send.
//
// Everything here is synchronous; on the phone it runs in a worker thread.
#ifndef RS_ENGINE_H
#define RS_ENGINE_H

#include "rs_core.h"
#include "rs_platform.h"

#define RS_VERSION "1.0.7"
#define RS_PROTO "RETROSYNC/1"
#define RS_DEFAULT_PORT 8388
#define RS_DISCOVERY_PORT 8389
#define RS_CHUNK 32768
#define RS_MAX_CHUNK 65536
#define RS_MTIME_SLACK 2
#define RS_PART_SUFFIX ".rssync-part"

enum { RS_OK = 0, RS_ESYNC = -1, RS_ECANCEL = -2 };
enum { RS_TWOWAY = 0, RS_SENDONLY = 1, RS_RECEIVEONLY = 2 };
enum { RS_DIR_NONE = 0, RS_DIR_PULL = 1, RS_DIR_PUSH = 2 };

int rs_mode_from(const char* s);
const char* rs_mode_name(int mode);          // wire/config name
const char* rs_mode_label(int mode);         // for people

class RsFolder
    {
public:
    RsFolder() : mode(RS_TWOWAY), mirrorDelete(0) {}
    RsStr name;
    RsStr local;
    int mode;
    // "Delete on this phone when deleted on Android": only used when mode is
    // RS_SENDONLY (backup); config.txt "mirror_delete = 1" (see README)
    int mirrorDelete;
    RsVec<RsStr> ignores;
    bool Ignores(const char* rel) const;
    void SetIgnores(const char* commaList);
    void IgnoresText(RsStr& out) const;
private:
    RsFolder(const RsFolder&);
    RsFolder& operator=(const RsFolder&);
    };

class RsCallbacks
    {
public:
    virtual ~RsCallbacks() {}
    virtual bool Cancelled() = 0;
    virtual void Progress(const char* rel, int direction, rs_i64 fileDone, rs_i64 fileTotal,
                          rs_i64 done, rs_i64 total) = 0;
    };

struct RsError
    {
    RsStr rel;
    RsStr msg;
    };

class RsStats
    {
public:
    RsStats();
    ~RsStats();
    int sent, got;
    rs_i64 bytesSent, bytesGot;
    int deletedLocal, deletedRemote, conflicts;
    // mirrored deletions (backup folders with mirrorDelete on)
    int mirrorDeleted;     // phone files moved to the trash: deleted on Android
    int mirrorPending;     // deletions that wait for the user's OK (not done)
    int mirrorKept;        // deleted on Android but changed here: sent again
    int mirrorBlocked;     // the server's list looked wrong, nothing deleted:
                           // 1 = no files at all, 2 = list incomplete
    RsVec<RsError*> errors;
    RsStr server;
    RsStr folder;
    void AddError(const char* rel, const char* msg);
    void Summary(RsStr& out) const;
private:
    RsStats(const RsStats&);
    RsStats& operator=(const RsStats&);
    };

// buffered line + exact-byte I/O on a socket (Conn in rssync.py)
class RsConn
    {
public:
    RsConn(RsSocket* sock);
    ~RsConn();
    int ReadLine(RsStr& out);               // 1 line, 0 closed before a line, <0 error
    int ReadExact(void* dst, int n);        // 0 ok, <0 error
    int Skip(int n);
    int Send(const void* data, int n);
    int Line(const RsStr& text);            // adds "\n"
    bool Broken() const { return iBroken; }
private:
    RsSocket* iSock;
    char* iBuf;
    int iStart;
    int iEnd;
    bool iBroken;
    };

class RsSession
    {
public:
    RsSession(RsPlatform& plat, const char* host, int port, const char* key,
              const char* device, const RsFolder& folder, const char* stateDir,
              RsCallbacks* cb, int chunk, int pipeline);
    ~RsSession();
    int Run();                     // RS_OK (see stats.errors), RS_ESYNC (see error), RS_ECANCEL
    // mirrored deletions: how many the user has just confirmed (the
    // stats.mirrorPending of the sync before); 0 = none
    int mirrorApproved;
    RsStats stats;
    RsStr error;
    RsStr serverName;
private:
    struct Op
        {
        int kind;
        RsStr rel;
        rs_i64 size;
        rs_i64 mtime;
        };
    enum { OP_PULL, OP_PUSH, OP_DEL_LOCAL, OP_DEL_REMOTE, OP_CONFLICT, OP_MIRROR_DEL };

    void Say(const char* a, const char* b = 0, const char* c = 0);
    bool CheckCancel();
    void Tick(const char* rel, int dir, rs_i64 fd, rs_i64 ft);
    void LocalPath(const char* rel, RsStr& out) const;
    void Dirname(const char* path, RsStr& out) const;

    void Scan(const char* rel, RsFileMap& out);
    int LoadState();
    int SaveState();
    int Connect();
    int ReadIndex(RsFileMap& remote, RsFileMap& tomb);
    int Plan(RsFileMap& local, RsFileMap& remote, RsFileMap& tomb, RsVec<Op*>& plan);
    void PlanTotal(RsVec<Op*>& plan, RsFileMap& local, RsFileMap& remote);
    int Execute(RsVec<Op*>& plan);
    int Pull(const char* rel, rs_i64 size, rs_i64 mtime);
    int Push(const char* rel, rs_i64 size, rs_i64 mtime);
    int DeleteLocal(const char* rel);
    int DeleteRemote(const char* rel);
    void MirrorGuard(RsVec<Op*>& plan, const RsFileMap& remote);
    int MirrorTrash(const char* rel);
    int CopyFile(const char* src, const char* dst);
    int RenameConflict(const char* rel, RsStr& crel);
    void Commit();
    void Close();
    void Fail(const char* rel, const char* what);
    void ServerMsg(const RsStr& line, RsStr& out);
    int ReplaceFile(const char* src, const char* dst);
    void PruneEmpty(const char* dir);
    int DrainGets(int outstanding);

    RsPlatform& iPlat;
    RsStr iHost;
    int iPort;
    RsStr iKey;
    RsStr iDevice;
    const RsFolder& iFolder;
    RsStr iStateDir;
    RsStr iStatePath;
    RsCallbacks* iCb;
    int iChunk;
    int iPipeline;
    RsConn* iConn;
    RsSocket* iSock;
    RsFileMap iState;
    int iMode;
    int iRemoteMode;
    rs_i64 iTotal;
    rs_i64 iDone;
    char* iBuf;                    // one chunk (plus room for the CHUNK header)
    RsStr iOpErr;                  // why the last file operation failed
    bool iMirror;                  // mirrorDelete on and a backup folder
    int iKnown;                    // files in the state when the sync started
    bool iIndexComplete;           // END <count> matched the lines received
    RsStr iMirrorMarker;           // state/<folder>.mirror: past the first sync
    };

// discovery: [(name, host, port)]
struct RsServerInfo
    {
    RsStr name;
    RsStr host;
    int port;
    };

int rs_discover(RsPlatform& plat, int port, int timeoutMs, const RsVec<RsStr>* extraHosts,
                RsVec<RsServerInfo*>& found, RsCallbacks* cb);
// log in without syncing: RS_OK with the server's name, or RS_ESYNC with a message
int rs_probe(RsPlatform& plat, const char* host, int port, const char* key, const char* device,
             const char* folder, RsStr& nameOrError);

void rs_safe_name(const char* name, RsStr& out);
bool rs_rel_ok(const char* rel);   // no "..", ":", "\", control or FAT-illegal characters
void rs_friendly(const char* code, const char* msg, RsStr& out);
// state/<folder>.mirror under the state dir: exists once a sync with "delete
// on this phone when deleted on Android" on has finished (the first one asks)
void rs_mirror_marker(RsPlatform& plat, const char* stateDir, const char* folder, RsStr& out);
// the mass-delete limit: more than this many at once needs the user's OK
int rs_mirror_limit(int known);

// small helpers shared with the config code
int rs_read_file(RsPlatform& plat, const char* path, RsStr& out, int maxBytes);
int rs_write_file_atomic(RsPlatform& plat, const char* path, const RsStr& data);
void rs_path_join(RsPlatform& plat, const char* a, const char* b, RsStr& out);

#endif
