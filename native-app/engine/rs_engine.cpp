// RetroSync native: the RS/1 client engine. A line-by-line port of the
// decisions in pys60/rssync.py; see rs_engine.h for what differs.
#include "rs_engine.h"

static const char* const KIgnoreNames[] = {
    ".retrosync", ".stfolder", ".stversions", ".stignore",
    "Thumbs.db", "desktop.ini", ".DS_Store", 0 };

int rs_mode_from(const char* s)
    {
    if (rs_strcmp(s, "sendonly") == 0)
        return RS_SENDONLY;
    if (rs_strcmp(s, "receiveonly") == 0)
        return RS_RECEIVEONLY;
    return RS_TWOWAY;
    }

const char* rs_mode_name(int mode)
    {
    if (mode == RS_SENDONLY)
        return "sendonly";
    if (mode == RS_RECEIVEONLY)
        return "receiveonly";
    return "twoway";
    }

const char* rs_mode_label(int mode)
    {
    if (mode == RS_SENDONLY)
        return "phone to computer";
    if (mode == RS_RECEIVEONLY)
        return "computer to phone";
    return "two-way";
    }

// --------------------------------------------------------------------------
// folder

bool RsFolder::Ignores(const char* rel) const
    {
    RsVec<RsStr> parts;
    rs_split(rel, '/', parts);
    for (int i = 0; i < parts.Count(); i++)
        {
        const RsStr& p = parts[i];
        for (int k = 0; KIgnoreNames[k]; k++)
            {
            if (p.Eq(KIgnoreNames[k]))
                return true;
            }
        if (p.Find(RS_PART_SUFFIX) >= 0 || p.EndsWith("~"))
            return true;
        for (int j = 0; j < ignores.Count(); j++)
            {
            if (rs_match(ignores[j].c(), p.c()))
                return true;
            }
        }
    if (parts.Count() == 0)
        return false;
    const RsStr& name = parts[parts.Count() - 1];
    for (int j = 0; j < ignores.Count(); j++)
        {
        if (rs_match(ignores[j].c(), name.c()) || rs_match(ignores[j].c(), rel))
            return true;
        }
    return false;
    }

void RsFolder::SetIgnores(const char* commaList)
    {
    ignores.Clear();
    RsVec<RsStr> parts;
    rs_split(commaList, ',', parts);
    for (int i = 0; i < parts.Count(); i++)
        {
        RsStr p = parts[i];
        p.Strip();
        if (!p.Empty())
            ignores.Append(p);
        }
    }

void RsFolder::IgnoresText(RsStr& out) const
    {
    out.Clear();
    for (int i = 0; i < ignores.Count(); i++)
        {
        if (i)
            out.Add(", ");
        out.Add(ignores[i]);
        }
    }

// --------------------------------------------------------------------------
// stats

RsStats::RsStats()
    : sent(0), got(0), bytesSent(0), bytesGot(0), deletedLocal(0), deletedRemote(0),
      conflicts(0), mirrorDeleted(0), mirrorPending(0), mirrorKept(0), mirrorBlocked(0)
    {
    }

RsStats::~RsStats()
    {
    for (int i = 0; i < errors.Count(); i++)
        delete errors[i];
    }

void RsStats::AddError(const char* rel, const char* msg)
    {
    RsError* e = new RsError;
    if (!e)
        return;
    e->rel = rel;
    e->msg = msg;
    if (!errors.Append(e))
        delete e;
    }

void RsStats::Summary(RsStr& out) const
    {
    out.Clear();
    RsStr hs;
    if (sent)
        {
        rs_human_size(bytesSent, hs);
        out.AddInt(sent).Add(" sent (").Add(hs).Add(")");
        }
    if (got)
        {
        if (!out.Empty())
            out.Add(", ");
        rs_human_size(bytesGot, hs);
        out.AddInt(got).Add(" received (").Add(hs).Add(")");
        }
    if (deletedLocal)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(deletedLocal).Add(" deleted here");
        }
    if (deletedRemote)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(deletedRemote).Add(" deleted there");
        }
    if (conflicts)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(conflicts).Add(" conflict(s) kept");
        }
    if (mirrorDeleted)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(mirrorDeleted).Add(mirrorDeleted == 1 ? " file" : " files")
            .Add(" removed because deleted on Android");
        }
    if (mirrorKept)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(mirrorKept).Add(" deleted on Android but changed here: sent again");
        }
    if (mirrorPending)
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(mirrorPending).Add(" deleted on Android wait for your OK (sync by hand)");
        }
    if (mirrorBlocked)
        {
        if (!out.Empty())
            out.Add(", ");
        out.Add(mirrorBlocked == 1 ? "Android folder looks empty: nothing deleted here"
                                   : "Android file list incomplete: nothing deleted here");
        }
    if (errors.Count())
        {
        if (!out.Empty())
            out.Add(", ");
        out.AddInt(errors.Count()).Add(" error(s)");
        }
    if (out.Empty())
        out = "Already in sync";
    }

// --------------------------------------------------------------------------
// connection

static const int KConnBuf = 16384;

RsConn::RsConn(RsSocket* sock)
    : iSock(sock), iBuf(new char[KConnBuf]), iStart(0), iEnd(0), iBroken(false)
    {
    }

RsConn::~RsConn()
    {
    delete[] iBuf;
    }

int RsConn::ReadLine(RsStr& out)
    {
    out.Clear();
    if (iBroken || !iBuf)
        return -1;
    for (;;)
        {
        for (int i = iStart; i < iEnd; i++)
            {
            if (iBuf[i] == '\n')
                {
                int e = i;
                if (e > iStart && iBuf[e - 1] == '\r')
                    e--;
                out.Add(iBuf + iStart, e - iStart);
                iStart = i + 1;
                return 1;
                }
            }
        if (iStart > 0)
            {
            rs_memmove(iBuf, iBuf + iStart, iEnd - iStart);
            iEnd -= iStart;
            iStart = 0;
            }
        if (iEnd >= KConnBuf)
            {
            iBroken = true;           // a line longer than 16 KB is not RS/1
            return -1;
            }
        int n = iSock->Recv(iBuf + iEnd, KConnBuf - iEnd);
        if (n == 0)
            {
            iBroken = true;
            return iEnd == 0 ? 0 : -1;
            }
        if (n < 0)
            {
            iBroken = true;
            return -1;
            }
        iEnd += n;
        }
    }

int RsConn::ReadExact(void* dst, int n)
    {
    char* d = (char*)dst;
    int have = iEnd - iStart;
    if (have > n)
        have = n;
    if (have > 0)
        {
        rs_memcpy(d, iBuf + iStart, have);
        iStart += have;
        d += have;
        n -= have;
        }
    while (n > 0)
        {
        int r = iSock->Recv(d, n);
        if (r <= 0)
            {
            iBroken = true;
            return -1;
            }
        d += r;
        n -= r;
        }
    return 0;
    }

int RsConn::Skip(int n)
    {
    char tmp[1024];
    while (n > 0)
        {
        int k = n > (int)sizeof(tmp) ? (int)sizeof(tmp) : n;
        if (ReadExact(tmp, k) < 0)
            return -1;
        n -= k;
        }
    return 0;
    }

int RsConn::Send(const void* data, int n)
    {
    if (iBroken)
        return -1;
    if (iSock->Send(data, n) < 0)
        {
        iBroken = true;
        return -1;
        }
    return 0;
    }

int RsConn::Line(const RsStr& text)
    {
    RsStr l(text);
    l.AddC('\n');
    return Send(l.c(), l.Len());
    }

// --------------------------------------------------------------------------
// helpers

void rs_safe_name(const char* name, RsStr& out)
    {
    // keep ASCII letters/digits and "-_. "; anything else (also each byte of a
    // non-ASCII character) becomes "_"
    out.Clear();
    const unsigned char* p = (const unsigned char*)name;
    while (*p)
        {
        unsigned char b = *p;
        if (b >= 0x80)
            {
            // one "_" per character, like Python's unicode isalnum() would
            // keep letters: we cannot tell letters apart here, so be safe
            int l = 1;
            if ((b & 0xE0) == 0xC0)
                l = 2;
            else if ((b & 0xF0) == 0xE0)
                l = 3;
            else if ((b & 0xF8) == 0xF0)
                l = 4;
            out.AddC('_');
            while (l-- > 0 && *p)
                p++;
            continue;
            }
        if (rs_isalnum((char)b) || b == '-' || b == '_' || b == '.' || b == ' ')
            out.AddC((char)b);
        else
            out.AddC('_');
        p++;
        }
    }

void rs_friendly(const char* code, const char* msg, RsStr& out)
    {
    out.Clear();
    if (rs_strcmp(code, "denied") == 0)
        out.Add("refused: ").Add(msg);
    else if (rs_strcmp(code, "nofolder") == 0)
        out = "the server has no folder with this name";
    else if (rs_strcmp(code, "busy") == 0)
        out = "the server is already syncing this folder";
    else if (rs_strcmp(code, "notfound") == 0)
        out = "file disappeared on the computer";
    else if (rs_strcmp(code, "badpath") == 0)
        out.Add("the server refused the path: ").Add(msg);
    else
        out = msg;
    }

static void server_msg(const RsStr* line, RsStr& out)
    {
    if (!line)
        {
        out = "connection lost";
        return;
        }
    if (line->StartsWith("ERR "))
        {
        int a = line->FindC(' ', 4);
        if (a >= 0)
            {
            RsStr code = line->Sub(4, a - 4);
            RsStr msg = line->Sub(a + 1);
            rs_friendly(code.c(), msg.c(), out);
            return;
            }
        out = line->Sub(4);
        return;
        }
    out = "unexpected answer: ";
    out.Add(*line);
    }

void rs_path_join(RsPlatform& plat, const char* a, const char* b, RsStr& out)
    {
    out = a;
    char sep = plat.Sep();
    if (!out.Empty() && out.Last() != sep)
        out.AddC(sep);
    RsStr bb(b);
    bb.Replace('/', sep);
    out.Add(bb);
    }

int rs_read_file(RsPlatform& plat, const char* path, RsStr& out, int maxBytes)
    {
    out.Clear();
    RsFile* f = plat.Open(path, RS_READ);
    if (!f)
        return -1;
    char buf[4096];
    int total = 0;
    for (;;)
        {
        int n = f->Read(buf, sizeof(buf));
        if (n < 0)
            {
            delete f;
            return -1;
            }
        if (n == 0)
            break;
        out.Add(buf, n);
        total += n;
        if (total > maxBytes)
            break;
        }
    delete f;
    return 0;
    }

int rs_write_file_atomic(RsPlatform& plat, const char* path, const RsStr& data)
    {
    RsStr tmp(path);
    tmp.Add(".tmp");
    plat.Remove(tmp.c());
    RsFile* f = plat.Open(tmp.c(), RS_WRITE);
    if (!f)
        return -1;
    int r = f->Write(data.c(), data.Len());
    delete f;
    if (r < 0)
        {
        plat.Remove(tmp.c());
        return -1;
        }
    if (plat.Rename(tmp.c(), path) == 0)
        return 0;
    plat.Remove(path);
    return plat.Rename(tmp.c(), path);
    }

bool rs_rel_ok(const char* rel)
    {
    if (!rel[0] || rel[0] == '/')
        return false;
    RsVec<RsStr> parts;
    rs_split(rel, '/', parts);
    for (int i = 0; i < parts.Count(); i++)
        {
        const RsStr& p = parts[i];
        if (p.Empty() || p.Eq(".") || p.Eq(".."))
            return false;
        for (int j = 0; j < p.Len(); j++)
            {
            unsigned char c = (unsigned char)p.At(j);
            if (c < 32 || c == 127 || c == ':' || c == '\\' || c == '*' || c == '?' ||
                c == '"' || c == '<' || c == '>' || c == '|')
                return false;
            }
        }
    return true;
    }

static bool same(const RsEntry* a, const RsEntry* b)
    {
    if (!a || !b)
        return false;
    if (a->size != b->size)
        return false;
    rs_i64 d = a->mtime - b->mtime;
    if (d < 0)
        d = -d;
    return d <= RS_MTIME_SLACK;
    }

// --------------------------------------------------------------------------
// session

RsSession::RsSession(RsPlatform& plat, const char* host, int port, const char* key,
                     const char* device, const RsFolder& folder, const char* stateDir,
                     RsCallbacks* cb, int chunk, int pipeline)
    : iPlat(plat), iHost(host), iPort(port > 0 ? port : RS_DEFAULT_PORT), iKey(key),
      iDevice(device), iFolder(folder), iStateDir(stateDir), iCb(cb), iChunk(chunk),
      iPipeline(pipeline), iConn(0), iSock(0), iMode(folder.mode), iRemoteMode(RS_TWOWAY),
      iTotal(0), iDone(0), iBuf(0),
      iMirror(folder.mirrorDelete != 0 && folder.mode == RS_SENDONLY), iKnown(0),
      iIndexComplete(false)
    {
    mirrorApproved = 0;
    if (iChunk < 4096)
        iChunk = RS_CHUNK;
    if (iChunk > RS_MAX_CHUNK)
        iChunk = RS_MAX_CHUNK;
    if (iPipeline < 1)
        iPipeline = 1;
    if (iPipeline > 8)
        iPipeline = 8;
    iBuf = new char[iChunk + 64];
    stats.folder = folder.name;
    RsStr safe;
    rs_safe_name(folder.name.c(), safe);
    safe.Add(".txt");
    RsStr sd;
    rs_path_join(iPlat, iStateDir.c(), "state", sd);
    rs_path_join(iPlat, sd.c(), safe.c(), iStatePath);
    rs_mirror_marker(iPlat, iStateDir.c(), folder.name.c(), iMirrorMarker);
    }

void rs_mirror_marker(RsPlatform& plat, const char* stateDir, const char* folder, RsStr& out)
    {
    RsStr safe;
    rs_safe_name(folder, safe);
    safe.Add(".mirror");
    RsStr sd;
    rs_path_join(plat, stateDir, "state", sd);
    rs_path_join(plat, sd.c(), safe.c(), out);
    }

int rs_mirror_limit(int known)
    {
    // more than max(10 files, 25 % of the files this phone knows are synced)
    int quarter = known / 4;
    return quarter > 10 ? quarter : 10;
    }

RsSession::~RsSession()
    {
    Close();
    delete[] iBuf;
    }

void RsSession::Say(const char* a, const char* b, const char* c)
    {
    RsStr m(a);
    if (b)
        m.Add(b);
    if (c)
        m.Add(c);
    iPlat.Log(m.c());
    }

bool RsSession::CheckCancel()
    {
    return iCb && iCb->Cancelled();
    }

void RsSession::Tick(const char* rel, int dir, rs_i64 fd, rs_i64 ft)
    {
    if (iCb)
        iCb->Progress(rel, dir, fd, ft, iDone, iTotal);
    }

void RsSession::LocalPath(const char* rel, RsStr& out) const
    {
    rs_path_join(iPlat, iFolder.local.c(), rel, out);
    }

void RsSession::Dirname(const char* path, RsStr& out) const
    {
    RsStr p(path);
    int i = p.RFindC(iPlat.Sep());
    if (i <= 0)
        out.Clear();
    else
        out = p.Sub(0, i);
    }

// ---- scanning the phone

class RsScanSink : public RsDirSink
    {
public:
    RsScanSink(const RsFolder& f, const char* rel, RsFileMap& out)
        : iFolder(f), iRel(rel), iOut(out) {}
    void Entry(const char* name, bool isDir, rs_i64 size, rs_i64 mtime)
        {
        RsStr r;
        if (!iRel.Empty())
            r.Add(iRel).AddC('/');
        r.Add(name);
        if (iFolder.Ignores(r.c()))
            return;
        if (isDir)
            iDirs.Append(r);
        else
            iOut.AddUnsorted(r.c(), size, mtime);
        }
    const RsFolder& iFolder;
    RsStr iRel;
    RsFileMap& iOut;
    RsVec<RsStr> iDirs;
    };

void RsSession::Scan(const char* rel, RsFileMap& out)
    {
    RsStr path;
    if (*rel)
        LocalPath(rel, path);
    else
        path = iFolder.local;
    RsScanSink sink(iFolder, rel, out);
    if (iPlat.ListDir(path.c(), sink) != 0)
        return;
    for (int i = 0; i < sink.iDirs.Count(); i++)
        Scan(sink.iDirs[i].c(), out);
    }

// ---- state file: "enc(rel)\tsize\tmtime\n" per file

int RsSession::LoadState()
    {
    iState.Clear();
    RsStr data;
    if (rs_read_file(iPlat, iStatePath.c(), data, 64 * 1024 * 1024) != 0)
        return 0;
    int pos = 0;
    RsVec<RsStr> bits;
    RsStr line;
    RsStr rel;
    while (pos < data.Len())
        {
        int e = data.FindC('\n', pos);
        if (e < 0)
            e = data.Len();
        line = data.Sub(pos, e - pos);
        pos = e + 1;
        if (line.Last() == '\r')
            line.Truncate(line.Len() - 1);
        if (line.Empty())
            continue;
        rs_split(line.c(), '\t', bits);
        if (bits.Count() != 3)
            continue;
        rs_i64 size, mtime;
        if (!rs_parse_int(bits[1].c(), size) || !rs_parse_int(bits[2].c(), mtime))
            continue;
        if (!rs_dec(bits[0].c(), rel))
            continue;
        iState.AddUnsorted(rel.c(), size, mtime);
        }
    iState.Sort();
    return 0;
    }

int RsSession::SaveState()
    {
    RsStr dir;
    Dirname(iStatePath.c(), dir);
    if (!dir.Empty())
        iPlat.MkDirs(dir.c());
    RsStr out;
    RsStr e;
    for (int i = 0; i < iState.Count(); i++)
        {
        RsEntry* en = iState.At(i);
        rs_enc(en->path.c(), e);
        out.Add(e).AddC('\t').AddInt(en->size).AddC('\t').AddInt(en->mtime).AddC('\n');
        }
    return rs_write_file_atomic(iPlat, iStatePath.c(), out);
    }

// ---- the whole thing

int RsSession::Run()
    {
    if (!iBuf)
        {
        error = "out of memory";
        return RS_ESYNC;
        }
    LoadState();
    // A missing phone folder (memory card out) must not look like "the user
    // deleted everything": only a folder that never synced is created here.
    if (iPlat.Stat(iFolder.local.c(), 0, 0) != RS_DIR)
        {
        if (iState.Count() == 0 && iPlat.MkDirs(iFolder.local.c()) == 0)
            {
            Say("created ", iFolder.local.c());
            }
        else
            {
            error = "the phone folder is missing: ";
            error.Add(iFolder.local);
            return RS_ESYNC;
            }
        }
    RsFileMap local;
    Scan("", local);
    local.Sort();
    RsStr m("local: ");
    m.AddInt(local.Count()).Add(" file(s)");
    Say(m.c());
    int r = Connect();
    if (r != RS_OK)
        return r;
    RsFileMap remote;
    RsFileMap tomb;
    iKnown = iState.Count();
    r = ReadIndex(remote, tomb);
    if (r == RS_OK)
        {
        m = "remote: ";
        m.AddInt(remote.Count()).Add(" file(s), ").AddInt(tomb.Count()).Add(" deletion(s)");
        Say(m.c());
        RsVec<Op*> plan;
        r = Plan(local, remote, tomb, plan);
        if (r == RS_OK && iMirror)
            MirrorGuard(plan, remote);
        if (r == RS_OK)
            {
            PlanTotal(plan, local, remote);
            r = Execute(plan);
            if (r == RS_OK)
                Commit();
            }
        for (int i = 0; i < plan.Count(); i++)
            delete plan[i];
        }
    Close();
    // the first sync with mirrored deletions asks before deleting anything;
    // after one that went through (nothing waiting, nothing refused) the
    // marker says "past the first sync". Turning the option off forgets it.
    if (iMirror && r == RS_OK && !stats.mirrorPending && !stats.mirrorBlocked)
        {
        if (iPlat.Stat(iMirrorMarker.c(), 0, 0) != RS_FILE)
            {
            RsStr dir;
            Dirname(iMirrorMarker.c(), dir);
            if (!dir.Empty())
                iPlat.MkDirs(dir.c());
            RsStr body("mirror deletions on since ");
            RsStr stamp;
            iPlat.Stamp(stamp);
            body.Add(stamp).AddC('\n');
            if (rs_write_file_atomic(iPlat, iMirrorMarker.c(), body) == 0)
                Say("mirror deletions: first sync done, from now on only big batches ask");
            }
        }
    else if (!iMirror && iPlat.Stat(iMirrorMarker.c(), 0, 0) == RS_FILE)
        iPlat.Remove(iMirrorMarker.c());
    if (SaveState() != 0)
        Say("could not save state");
    return r;
    }

int RsSession::Connect()
    {
    RsStr err;
    iSock = iPlat.Connect(iHost.c(), iPort, 60, err);
    if (!iSock)
        {
        error = "cannot reach ";
        error.Add(iHost).AddC(':').AddInt(iPort);
        if (!err.Empty())
            error.Add(" (").Add(err).Add(")");
        return RS_ESYNC;
        }
    iConn = new RsConn(iSock);
    RsStr encName;
    rs_enc(iFolder.name.c(), encName);
    RsStr g(RS_PROTO " ");
    g.Add(encName).AddC(' ').Add(iDevice).AddC(' ').Add(iKey);
    iConn->Line(g);
    RsStr line;
    int n = iConn->ReadLine(line);
    if (n <= 0)
        {
        error = "server closed the connection";
        return RS_ESYNC;
        }
    if (!line.StartsWith("OK "))
        {
        if (line.StartsWith("ERR "))
            server_msg(&line, error);
        else
            error = line;
        return RS_ESYNC;
        }
    RsVec<RsStr> bits;
    rs_split(line.c(), ' ', bits);
    iRemoteMode = RS_TWOWAY;
    if (bits.Count() > 2)
        iRemoteMode = rs_mode_from(bits[2].c());
    serverName = iHost;
    if (bits.Count() > 3)
        {
        serverName.Clear();
        for (int i = 3; i < bits.Count(); i++)
            {
            if (i > 3)
                serverName.AddC(' ');
            serverName.Add(bits[i]);
            }
        }
    stats.server = serverName;
    Say("connected to ", serverName.c(),
        iRemoteMode == RS_TWOWAY ? " (twoway)" :
        (iRemoteMode == RS_SENDONLY ? " (sendonly)" : " (receiveonly)"));
    return RS_OK;
    }

int RsSession::ReadIndex(RsFileMap& remote, RsFileMap& tomb)
    {
    iConn->Line(RsStr("INDEX"));
    RsStr line;
    RsVec<RsStr> bits;
    RsStr rel;
    rs_i64 lines = 0;
    iIndexComplete = false;
    for (;;)
        {
        int n = iConn->ReadLine(line);
        if (n <= 0)
            {
            error = "server closed while sending the file list";
            return RS_ESYNC;
            }
        if (line.StartsWith("END"))
            {
            // "END <count>": both servers count every F and X line
            rs_i64 want = -1;
            if (line.Len() > 4 && rs_parse_int(line.c() + 4, want) && want == lines)
                iIndexComplete = true;
            break;
            }
        lines++;
        rs_split(line.c(), ' ', bits);
        rs_i64 size = 0, mtime = 0;
        if (bits.Count() != 4 || !rs_parse_int(bits[2].c(), size) ||
            !rs_parse_int(bits[3].c(), mtime))
            {
            error = "bad file list line: ";
            error.Add(line);
            return RS_ESYNC;
            }
        if (!rs_dec(bits[1].c(), rel))
            {
            error = "bad path in the file list: ";
            error.Add(bits[1]);
            return RS_ESYNC;
            }
        if (!rs_rel_ok(rel.c()))
            {
            // PROTOCOL.md: paths never contain "..", ":" or control
            // characters, and both sides reject them
            Say("refused unsafe path from the server: ", bits[1].c());
            continue;
            }
        if (iFolder.Ignores(rel.c()))
            continue;
        if (bits[0].Eq("F"))
            remote.AddUnsorted(rel.c(), size, mtime);
        else if (bits[0].Eq("X"))
            tomb.AddUnsorted(rel.c(), 0, 0);
        }
    remote.Sort();
    tomb.Sort();
    return RS_OK;
    }

// ---- decide what to do: phone, computer, and what they agreed last time

int RsSession::Plan(RsFileMap& local, RsFileMap& remote, RsFileMap& tomb, RsVec<Op*>& plan)
    {
    bool sendOnly = iMode == RS_SENDONLY || iRemoteMode == RS_RECEIVEONLY;
    bool recvOnly = iMode == RS_RECEIVEONLY || iRemoteMode == RS_SENDONLY;
    RsFileMap* maps[4] = { &local, &remote, &tomb, &iState };
    int idx[4] = { 0, 0, 0, 0 };
    // state changes are applied after the walk (the walk reads iState)
    RsFileMap setLater;
    RsVec<RsStr> forgetLater;
    int result = RS_OK;
    for (;;)
        {
        const char* minp = 0;
        for (int k = 0; k < 4; k++)
            {
            if (idx[k] < maps[k]->Count())
                {
                const char* p = maps[k]->At(idx[k])->path.c();
                if (!minp || rs_strcmp(p, minp) < 0)
                    minp = p;
                }
            }
        if (!minp)
            break;
        RsStr rel(minp);
        RsEntry* e[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; k++)
            {
            if (idx[k] < maps[k]->Count() && maps[k]->At(idx[k])->path.Eq(rel.c()))
                {
                e[k] = maps[k]->At(idx[k]);
                idx[k]++;
                }
            }
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        RsEntry* l = e[0];
        RsEntry* r = e[2] ? 0 : e[1];
        RsEntry* b = e[3];
        bool lc = !same(l, b);
        bool rc = !same(r, b);
        int kind = -1;
        RsEntry* src = 0;
        if (!lc && !rc)
            continue;
        if (!lc && rc)
            {
            if (!r)
                {
                if (!sendOnly)
                    kind = OP_DEL_LOCAL;
                else if (iMirror && e[2] && !e[1])
                    {
                    // a backup folder, deleted on Android (an X line, not just
                    // missing), unchanged here since this phone synced it
                    kind = OP_MIRROR_DEL;
                    }
                }
            else if (!sendOnly)
                {
                kind = OP_PULL;
                src = r;
                }
            }
        else if (lc && !rc)
            {
            if (!l)
                {
                if (!recvOnly)
                    kind = OP_DEL_REMOTE;
                }
            else if (!recvOnly)
                {
                kind = OP_PUSH;
                src = l;
                }
            }
        else if (!l && !r)
            {
            forgetLater.Append(rel);
            }
        else if (!l)
            {
            if (!sendOnly)
                {
                kind = OP_PULL;
                src = r;
                }
            }
        else if (!r)
            {
            if (!recvOnly)
                {
                kind = OP_PUSH;
                src = l;
                if (iMirror && e[2] && b)
                    {
                    stats.mirrorKept++;
                    Say("deleted on Android but changed on this phone since it was sent, "
                        "sending it again instead: ", rel.c());
                    }
                }
            }
        else if (same(l, r))
            {
            setLater.Set(rel.c(), l->size, l->mtime);
            }
        else if (sendOnly)
            {
            kind = OP_PUSH;
            src = l;
            }
        else if (recvOnly)
            {
            kind = OP_PULL;
            src = r;
            }
        else
            {
            kind = OP_CONFLICT;
            src = r;
            }
        if (kind < 0)
            continue;
        Op* op = new Op;
        if (!op)
            {
            error = "out of memory";
            result = RS_ESYNC;
            break;
            }
        op->kind = kind;
        op->rel = rel;
        op->size = src ? src->size : 0;
        op->mtime = src ? src->mtime : 0;
        plan.Append(op);
        }
    for (int i = 0; i < forgetLater.Count(); i++)
        iState.Remove(forgetLater[i].c());
    for (int i = 0; i < setLater.Count(); i++)
        iState.Set(setLater.At(i)->path.c(), setLater.At(i)->size, setLater.At(i)->mtime);
    if (result == RS_OK)
        {
        if (plan.Count() == 0)
            Say("nothing to do");
        else
            {
            RsStr m("plan: ");
            m.AddInt(plan.Count()).Add(" operation(s)");
            Say(m.c());
            }
        }
    return result;
    }

void RsSession::PlanTotal(RsVec<Op*>& plan, RsFileMap& local, RsFileMap& remote)
    {
    rs_i64 total = 0;
    for (int i = 0; i < plan.Count(); i++)
        {
        Op* op = plan[i];
        RsEntry* e = 0;
        if (op->kind == OP_PUSH)
            e = local.Find(op->rel.c());
        else if (op->kind == OP_PULL || op->kind == OP_CONFLICT)
            e = remote.Find(op->rel.c());
        if (e)
            total += e->size;
        }
    iTotal = total;
    iDone = 0;
    }

// ---- do it

void RsSession::Fail(const char* rel, const char* what)
    {
    RsStr m("failed to ");
    m.Add(what).AddC(' ').Add(rel).Add(": ").Add(iOpErr);
    Say(m.c());
    stats.AddError(rel, iOpErr.c());
    }

int RsSession::Execute(RsVec<Op*>& plan)
    {
    RsVec<Op*> pushes;      // borrowed pointers, except conflict copies (owned)
    RsVec<Op*> owned;
    int result = RS_OK;
    for (int i = 0; i < plan.Count(); i++)
        {
        if (plan[i]->kind == OP_PUSH)
            pushes.Append(plan[i]);
        }
    // What the computer has first (so the folder fills up), then ours.
    for (int i = 0; i < plan.Count() && result == RS_OK; i++)
        {
        Op* op = plan[i];
        if (op->kind != OP_PULL && op->kind != OP_CONFLICT)
            continue;
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        int r = RS_OK;
        if (op->kind == OP_CONFLICT)
            {
            RsStr crel;
            r = RenameConflict(op->rel.c(), crel);
            if (r == RS_OK && !crel.Empty())
                {
                RsStr cp;
                LocalPath(crel.c(), cp);
                rs_i64 sz = 0, mt = 0;
                iPlat.Stat(cp.c(), &sz, &mt);
                iState.Set(crel.c(), sz, mt);
                Op* p = new Op;
                if (p)
                    {
                    p->kind = OP_PUSH;
                    p->rel = crel;
                    p->size = sz;
                    p->mtime = mt;
                    owned.Append(p);
                    pushes.Append(p);
                    }
                stats.conflicts++;
                Say("conflict: kept phone copy as ", crel.c());
                }
            }
        if (r == RS_OK)
            r = Pull(op->rel.c(), op->size, op->mtime);
        if (r == RS_ECANCEL)
            result = RS_ECANCEL;
        else if (r != RS_OK)
            {
            Fail(op->rel.c(), "receive");
            if (iConn->Broken())
                break;
            }
        }
    for (int i = 0; i < plan.Count() && result == RS_OK && !iConn->Broken(); i++)
        {
        Op* op = plan[i];
        if (op->kind != OP_DEL_LOCAL)
            continue;
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        if (DeleteLocal(op->rel.c()) == RS_OK)
            stats.deletedLocal++;
        else
            Fail(op->rel.c(), "delete here");
        }
    for (int i = 0; i < pushes.Count() && result == RS_OK && !iConn->Broken(); i++)
        {
        Op* op = pushes[i];
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        int r = Push(op->rel.c(), op->size, op->mtime);
        if (r == RS_ECANCEL)
            result = RS_ECANCEL;
        else if (r != RS_OK)
            Fail(op->rel.c(), "send");
        }
    for (int i = 0; i < plan.Count() && result == RS_OK && !iConn->Broken(); i++)
        {
        Op* op = plan[i];
        if (op->kind != OP_MIRROR_DEL)
            continue;
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        if (MirrorTrash(op->rel.c()) == RS_OK)
            stats.mirrorDeleted++;
        else
            Fail(op->rel.c(), "move to the trash");
        }
    for (int i = 0; i < plan.Count() && result == RS_OK && !iConn->Broken(); i++)
        {
        Op* op = plan[i];
        if (op->kind != OP_DEL_REMOTE)
            continue;
        if (CheckCancel())
            {
            result = RS_ECANCEL;
            break;
            }
        if (DeleteRemote(op->rel.c()) == RS_OK)
            stats.deletedRemote++;
        else
            Fail(op->rel.c(), "delete there");
        }
    if (result == RS_OK && iConn->Broken())
        Say("connection lost, the rest waits for the next sync");
    for (int i = 0; i < owned.Count(); i++)
        delete owned[i];
    return result;
    }

int RsSession::RenameConflict(const char* rel, RsStr& crel)
    {
    crel.Clear();
    RsStr src;
    LocalPath(rel, src);
    if (iPlat.Stat(src.c(), 0, 0) == RS_NONE)
        return RS_OK;
    RsStr stamp;
    iPlat.Stamp(stamp);
    RsStr dev = iDevice.Sub(0, 12);
    // split_ext(): the extension is the last ".x" of the file name, not a
    // leading dot
    RsStr r(rel);
    int slash = r.RFindC('/');
    int dot = r.RFindC('.');
    RsStr stem, ext;
    if (dot > slash + 1)
        {
        stem = r.Sub(0, dot);
        ext = r.Sub(dot);
        }
    else
        stem = r;
    RsStr name;
    name.Add(stem).Add(".sync-conflict-").Add(dev).AddC('-').Add(stamp).Add(ext);
    RsStr full;
    LocalPath(name.c(), full);
    int n = 2;
    while (iPlat.Stat(full.c(), 0, 0) != RS_NONE)
        {
        name.Clear();
        name.Add(stem).Add(".sync-conflict-").Add(dev).AddC('-').Add(stamp).AddC('-')
            .AddInt(n).Add(ext);
        LocalPath(name.c(), full);
        n++;
        }
    if (iPlat.Rename(src.c(), full.c()) != 0)
        {
        iOpErr = "cannot rename for the conflict copy";
        return RS_ESYNC;
        }
    crel = name;
    return RS_OK;
    }

int RsSession::ReplaceFile(const char* src, const char* dst)
    {
    if (iPlat.Rename(src, dst) == 0)
        return 0;
    iPlat.Remove(dst);
    return iPlat.Rename(src, dst);
    }

int RsSession::DrainGets(int outstanding)
    {
    RsStr line;
    while (outstanding-- > 0)
        {
        if (iConn->ReadLine(line) <= 0)
            return -1;
        if (line.StartsWith("DATA "))
            {
            rs_i64 n = 0;
            if (!rs_parse_int(line.c() + 5, n) || n < 0 || iConn->Skip((int)n) < 0)
                return -1;
            }
        }
    return 0;
    }

int RsSession::Pull(const char* rel, rs_i64 size, rs_i64 mtime)
    {
    RsStr target;
    LocalPath(rel, target);
    RsStr d;
    Dirname(target.c(), d);
    if (!d.Empty() && iPlat.Stat(d.c(), 0, 0) != RS_DIR && iPlat.MkDirs(d.c()) != 0)
        {
        iOpErr = "cannot create the folder";
        return RS_ESYNC;
        }
    RsStr part(target);
    part.Add(RS_PART_SUFFIX);
    RsStr meta(part);
    meta.Add(".meta");
    rs_i64 offset = 0;
    rs_i64 psize = 0;
    if (iPlat.Stat(part.c(), &psize, 0) == RS_FILE)
        {
        RsStr want;
        if (rs_read_file(iPlat, meta.c(), want, 200) == 0)
            {
            want.Strip();
            RsVec<RsStr> bits;
            rs_split(want.c(), ' ', bits);
            rs_i64 ws = -1, wm = -1;
            if (bits.Count() == 2 && rs_parse_int(bits[0].c(), ws) &&
                rs_parse_int(bits[1].c(), wm) && ws == size && wm == mtime)
                {
                offset = psize;
                if (offset >= size)
                    offset = 0;
                }
            }
        }
    if (offset == 0)
        {
        iPlat.Remove(part.c());
        RsFile* f = iPlat.Open(part.c(), RS_WRITE);
        if (!f)
            {
            iOpErr = "cannot create the file";
            return RS_ESYNC;
            }
        delete f;
        RsStr m;
        m.AddInt(size).AddC(' ').AddInt(mtime);
        RsFile* mf = iPlat.Open(meta.c(), RS_WRITE);
        if (mf)
            {
            mf->Write(m.c(), m.Len());
            delete mf;
            }
        Tick(rel, RS_DIR_PULL, 0, size);
        }
    else
        {
        RsStr hs;
        rs_human_size(offset, hs);
        Say("resuming ", rel, (RsStr(" at ").Add(hs)).c());
        Tick(rel, RS_DIR_PULL, offset, size);
        }
    RsFile* f = iPlat.Open(part.c(), RS_APPEND);
    if (!f)
        {
        iOpErr = "cannot write the file";
        return RS_ESYNC;
        }
    RsStr encRel;
    rs_enc(rel, encRel);
    // keep up to iPipeline GET requests in flight: the phone's Wi-Fi round
    // trip is then paid once per batch instead of once per chunk
    rs_i64 reqOff = offset;
    rs_i64 expLen[8];
    int qHead = 0;
    int queued = 0;
    RsStr line;
    RsStr reqs;
    while (offset < size)
        {
        if (CheckCancel())
            {
            delete f;
            return RS_ECANCEL;
            }
        reqs.Clear();
        while (queued < iPipeline && reqOff < size)
            {
            rs_i64 want = size - reqOff;
            if (want > iChunk)
                want = iChunk;
            reqs.Add("GET ").Add(encRel).AddC(' ').AddInt(reqOff).AddC(' ').AddInt(want)
                .AddC('\n');
            expLen[(qHead + queued) % 8] = want;
            queued++;
            reqOff += want;
            }
        if (!reqs.Empty() && iConn->Send(reqs.c(), reqs.Len()) < 0)
            {
            delete f;
            iOpErr = "connection lost";
            return RS_ESYNC;
            }
        int n = iConn->ReadLine(line);
        if (n <= 0)
            {
            delete f;
            iOpErr = "connection lost";
            return RS_ESYNC;
            }
        rs_i64 exp = expLen[qHead];
        qHead = (qHead + 1) % 8;
        queued--;
        if (!line.StartsWith("DATA "))
            {
            server_msg(&line, iOpErr);
            DrainGets(queued);
            delete f;
            return RS_ESYNC;
            }
        rs_i64 got = 0;
        if (!rs_parse_int(line.c() + 5, got) || got <= 0 || got > iChunk)
            {
            iOpErr = got <= 0 ? "empty chunk" : "chunk too big";
            delete f;
            return RS_ESYNC;      // the stream is out of step now: Broken() soon
            }
        if (iConn->ReadExact(iBuf, (int)got) < 0)
            {
            delete f;
            iOpErr = "connection lost";
            return RS_ESYNC;
            }
        if (f->Write(iBuf, (int)got) < 0)
            {
            delete f;
            iOpErr = "cannot write the file (memory full?)";
            DrainGets(queued);
            return RS_ESYNC;
            }
        offset += got;
        iDone += got;
        Tick(rel, RS_DIR_PULL, offset, size);
        if (got != exp && offset < size)
            {
            // a short answer in the middle: re-ask from where we are
            if (DrainGets(queued) < 0)
                {
                delete f;
                iOpErr = "connection lost";
                return RS_ESYNC;
                }
            queued = 0;
            qHead = 0;
            reqOff = offset;
            }
        }
    delete f;
    if (offset != size)
        {
        iOpErr = "got ";
        iOpErr.AddInt(offset).Add(" of ").AddInt(size).Add(" bytes");
        return RS_ESYNC;
        }
    iPlat.SetMtime(part.c(), mtime);
    if (ReplaceFile(part.c(), target.c()) != 0)
        {
        iOpErr = "cannot replace the old file";
        return RS_ESYNC;
        }
    iPlat.Remove(meta.c());
    rs_i64 sz = size, mt = mtime;
    iPlat.Stat(target.c(), &sz, &mt);
    iState.Set(rel, sz, mt);
    stats.got++;
    stats.bytesGot += size;
    RsStr hs;
    rs_human_size(size, hs);
    Say("got ", rel, (RsStr(" (").Add(hs).Add(")")).c());
    return RS_OK;
    }

int RsSession::Push(const char* rel, rs_i64 size, rs_i64 mtime)
    {
    RsStr src;
    LocalPath(rel, src);
    RsFile* f = iPlat.Open(src.c(), RS_READ);
    if (!f)
        {
        iOpErr = "cannot open the file";
        return RS_ESYNC;
        }
    RsStr encRel;
    rs_enc(rel, encRel);
    RsStr l("PUT ");
    l.Add(encRel).AddC(' ').AddInt(size).AddC(' ').AddInt(mtime);
    RsStr line;
    if (iConn->Line(l) < 0 || iConn->ReadLine(line) <= 0)
        {
        delete f;
        iOpErr = "connection lost";
        return RS_ESYNC;
        }
    if (!line.StartsWith("GO "))
        {
        delete f;
        server_msg(&line, iOpErr);
        return RS_ESYNC;
        }
    RsVec<RsStr> bits;
    rs_split(line.c(), ' ', bits);
    rs_i64 maxChunk = 0, offset = 0;
    if (bits.Count() > 1)
        rs_parse_int(bits[1].c(), maxChunk);
    if (bits.Count() > 2)
        rs_parse_int(bits[2].c(), offset);
    if (offset > size || offset < 0)
        offset = 0;
    int chunk = iChunk;
    if (maxChunk > 0 && maxChunk < chunk)
        chunk = (int)maxChunk;    // the server's limit wins (GO <maxchunk>)
    if (f->Seek(offset) != 0)
        {
        delete f;
        iOpErr = "cannot read the file";
        iConn->Line(RsStr("CHUNK 0"));
        iConn->ReadLine(line);
        return RS_ESYNC;
        }
    rs_i64 sent = offset;
    Tick(rel, RS_DIR_PUSH, sent, size);
    const int KHdr = 32;
    bool shorter = false;
    while (sent < size)
        {
        if (CheckCancel())
            {
            delete f;
            return RS_ECANCEL;
            }
        int want = chunk;
        if (size - sent < want)
            want = (int)(size - sent);
        int have = 0;
        while (have < want)
            {
            int n = f->Read(iBuf + KHdr + have, want - have);
            if (n <= 0)
                break;
            have += n;
            }
        if (have <= 0)
            {
            shorter = true;
            break;
            }
        // "CHUNK n\n" right in front of the data: one send per chunk
        RsStr h("CHUNK ");
        h.AddInt(have).AddC('\n');
        char* start = iBuf + KHdr - h.Len();
        rs_memcpy(start, h.c(), h.Len());
        if (iConn->Send(start, h.Len() + have) < 0)
            {
            delete f;
            iOpErr = "connection lost";
            return RS_ESYNC;
            }
        sent += have;
        iDone += have;
        Tick(rel, RS_DIR_PUSH, sent, size);
        }
    delete f;
    if (iConn->Line(RsStr("CHUNK 0")) < 0 || iConn->ReadLine(line) <= 0)
        {
        iOpErr = "connection lost";
        return RS_ESYNC;
        }
    if (shorter)
        {
        iOpErr = "file got shorter while sending";
        return RS_ESYNC;
        }
    if (!line.StartsWith("STORED"))
        {
        server_msg(&line, iOpErr);
        return RS_ESYNC;
        }
    rs_i64 sz = size, mt = mtime;
    if (iPlat.Stat(src.c(), &sz, &mt) == RS_NONE)
        {
        sz = size;
        mt = mtime;
        }
    iState.Set(rel, sz, mt);
    stats.sent++;
    stats.bytesSent += size;
    RsStr hs;
    rs_human_size(size, hs);
    Say("sent ", rel, (RsStr(" (").Add(hs).Add(")")).c());
    return RS_OK;
    }

static void strip_sep(RsStr& s, char sep)
    {
    while (s.Len() > 1 && s.Last() == sep)
        s.Truncate(s.Len() - 1);
    }

void RsSession::PruneEmpty(const char* dir)
    {
    char sep = iPlat.Sep();
    RsStr stop(iFolder.local);
    strip_sep(stop, sep);
    RsStr p(dir);
    strip_sep(p, sep);
    while (!p.Empty() && p.Len() > stop.Len() && p.StartsWith(stop.c()) && !p.Eq(stop.c()))
        {
        if (iPlat.RmDir(p.c()) != 0)
            return;
        RsStr up;
        Dirname(p.c(), up);
        p = up;
        }
    }

int RsSession::DeleteLocal(const char* rel)
    {
    RsStr target;
    LocalPath(rel, target);
    if (iPlat.Stat(target.c(), 0, 0) != RS_NONE)
        {
        RsStr safe;
        rs_safe_name(iFolder.name.c(), safe);
        RsStr stamp;
        iPlat.Stamp(stamp);
        RsStr a, b, dest;
        rs_path_join(iPlat, iStateDir.c(), "trash", a);
        rs_path_join(iPlat, a.c(), safe.c(), b);
        rs_path_join(iPlat, b.c(), stamp.c(), a);
        rs_path_join(iPlat, a.c(), rel, dest);
        RsStr dd;
        Dirname(dest.c(), dd);
        bool moved = iPlat.MkDirs(dd.c()) == 0 && iPlat.Rename(target.c(), dest.c()) == 0;
        if (!moved && iPlat.Remove(target.c()) != 0)
            {
            iOpErr = "cannot delete ";
            iOpErr.Add(rel);
            return RS_ESYNC;
            }
        RsStr td;
        Dirname(target.c(), td);
        PruneEmpty(td.c());
        Say("deleted here ", rel);
        }
    iState.Remove(rel);
    return RS_OK;
    }

int RsSession::DeleteRemote(const char* rel)
    {
    RsStr encRel;
    rs_enc(rel, encRel);
    RsStr l("DEL ");
    l.Add(encRel);
    RsStr line;
    if (iConn->Line(l) < 0 || iConn->ReadLine(line) <= 0)
        {
        iOpErr = "connection lost";
        return RS_ESYNC;
        }
    if (!line.StartsWith("DELETED"))
        {
        server_msg(&line, iOpErr);
        return RS_ESYNC;
        }
    iState.Remove(rel);
    Say("deleted there ", rel);
    return RS_OK;
    }

// ---- deleted on Android: mirrored to this phone (backup folders only)

// Drops every OP_MIRROR_DEL from the plan when the server's list looks wrong,
// or when the deletions need the user's OK and do not have it yet (the first
// sync with the option on, or more than rs_mirror_limit() at once).
void RsSession::MirrorGuard(RsVec<Op*>& plan, const RsFileMap& remote)
    {
    int n = 0;
    for (int i = 0; i < plan.Count(); i++)
        {
        if (plan[i]->kind == OP_MIRROR_DEL)
            n++;
        }
    if (n == 0)
        return;
    int limit = rs_mirror_limit(iKnown);
    bool armed = iPlat.Stat(iMirrorMarker.c(), 0, 0) == RS_FILE;
    int block = 0;
    bool ask = false;
    RsStr why;
    if (!iIndexComplete)
        block = 2;
    else if (remote.Count() == 0 && iKnown > 10)
        block = 1;
    if (remote.Count() == 0)
        {
        ask = true;
        why = "the Android folder has no files";
        }
    if (!armed)
        {
        ask = true;
        why = "first sync with the option on";
        }
    if (n > limit)
        {
        ask = true;
        why = "more than ";
        why.AddInt(limit).Add(" at once");
        }
    RsStr m("deleted on Android: ");
    m.AddInt(n).Add(" file(s) this phone sent and did not change since (")
        .AddInt(iKnown).Add(" known)");
    Say(m.c());
    bool drop = false;
    if (block)
        {
        stats.mirrorBlocked = block;
        drop = true;
        m = block == 1 ? "the Android folder lists no files while this phone has sent "
                       : "the file list from Android was incomplete; this phone has sent ";
        m.AddInt(iKnown).Add(": nothing deleted here");
        Say(m.c());
        }
    else if (ask && mirrorApproved < n)
        {
        stats.mirrorPending = n;
        drop = true;
        m = "not deleting them yet (";
        m.Add(why).Add("): waiting for the user's OK");
        Say(m.c());
        }
    else if (ask)
        {
        m = "the user said yes to ";
        m.AddInt(mirrorApproved).Add(": moving them to the trash");
        Say(m.c());
        }
    if (!drop)
        return;
    for (int i = plan.Count() - 1; i >= 0; i--)
        {
        if (plan[i]->kind == OP_MIRROR_DEL)
            {
            delete plan[i];
            plan.RemoveAt(i);
            }
        }
    }

int RsSession::CopyFile(const char* src, const char* dst)
    {
    RsFile* in = iPlat.Open(src, RS_READ);
    if (!in)
        return RS_ESYNC;
    RsFile* out = iPlat.Open(dst, RS_WRITE);
    if (!out)
        {
        delete in;
        return RS_ESYNC;
        }
    int r = RS_OK;
    for (;;)
        {
        int n = in->Read(iBuf, iChunk);
        if (n < 0)
            {
            r = RS_ESYNC;
            break;
            }
        if (n == 0)
            break;
        if (out->Write(iBuf, n) != 0)
            {
            r = RS_ESYNC;
            break;
            }
        }
    delete in;
    delete out;
    return r;
    }

// Moves one phone file to the trash (never erases it): a rename, or a copy
// that is checked before the original goes when the trash is on another drive.
int RsSession::MirrorTrash(const char* rel)
    {
    RsStr target;
    LocalPath(rel, target);
    RsEntry* b = iState.Find(rel);
    rs_i64 sz = -1, mt = 0;
    if (!b || iPlat.Stat(target.c(), &sz, &mt) != RS_FILE)
        {
        iOpErr = "the file is not there any more";
        return RS_ESYNC;
        }
    RsEntry now;
    now.size = sz;
    now.mtime = mt;
    if (!same(&now, b))
        {
        // changed while this sync ran: keep it, the next sync sends it
        iOpErr = "changed on the phone during the sync, kept";
        return RS_ESYNC;
        }
    RsStr safe;
    rs_safe_name(iFolder.name.c(), safe);
    RsStr stamp;
    iPlat.Stamp(stamp);
    RsStr a, c, dest;
    rs_path_join(iPlat, iStateDir.c(), "trash", a);
    rs_path_join(iPlat, a.c(), safe.c(), c);
    rs_path_join(iPlat, c.c(), stamp.c(), a);
    rs_path_join(iPlat, a.c(), rel, dest);
    RsStr dd;
    Dirname(dest.c(), dd);
    if (iPlat.MkDirs(dd.c()) != 0)
        {
        iOpErr = "cannot make the trash folder";
        return RS_ESYNC;
        }
    if (iPlat.Rename(target.c(), dest.c()) != 0)
        {
        // another drive (photos on C:, trash on E:): copy, check, then remove
        if (iPlat.Stat(dest.c(), 0, 0) != RS_NONE)
            {
            iOpErr = "the trash already has this file, kept";
            return RS_ESYNC;
            }
        rs_i64 csz = -1;
        if (CopyFile(target.c(), dest.c()) != RS_OK ||
            iPlat.Stat(dest.c(), &csz, 0) != RS_FILE || csz != sz)
            {
            iPlat.Remove(dest.c());         // our own half copy
            iOpErr = "cannot move it to the trash, kept";
            return RS_ESYNC;
            }
        iPlat.SetMtime(dest.c(), mt);
        if (iPlat.Remove(target.c()) != 0)
            {
            iOpErr = "cannot remove it (a copy is in the trash)";
            return RS_ESYNC;
            }
        }
    RsStr td;
    Dirname(target.c(), td);
    PruneEmpty(td.c());
    iState.Remove(rel);
    Say("removed here because deleted on Android: ", rel,
        (RsStr(" (moved to ").Add(dest).Add(")")).c());
    return RS_OK;
    }

void RsSession::Commit()
    {
    if (iConn->Broken())
        return;
    RsStr line;
    if (iConn->Line(RsStr("COMMIT")) < 0 || iConn->ReadLine(line) <= 0)
        {
        Say("commit: connection lost");
        return;
        }
    if (!line.StartsWith("OK "))
        {
        RsStr m;
        server_msg(&line, m);
        Say("commit: ", m.c());
        }
    else
        Say("commit ok: ", line.c() + 3);
    }

void RsSession::Close()
    {
    if (iConn)
        {
        if (!iConn->Broken() && iConn->Line(RsStr("BYE")) == 0)
            {
            // read up to the server's BYE, skipping answers still in flight
            // (a cancelled download), so the server has let go of the folder
            RsStr line;
            for (int i = 0; i < 16; i++)
                {
                if (iConn->ReadLine(line) <= 0 || line.StartsWith("BYE"))
                    break;
                if (line.StartsWith("DATA "))
                    {
                    rs_i64 n = 0;
                    if (!rs_parse_int(line.c() + 5, n) || iConn->Skip((int)n) < 0)
                        break;
                    }
                }
            }
        delete iConn;
        iConn = 0;
        }
    if (iSock)
        {
        delete iSock;
        iSock = 0;
        }
    }

// --------------------------------------------------------------------------
// finding the computer

int rs_discover(RsPlatform& plat, int port, int timeoutMs, const RsVec<RsStr>* extraHosts,
                RsVec<RsServerInfo*>& found, RsCallbacks* cb)
    {
    RsUdp* u = plat.OpenUdp();
    if (!u)
        return RS_ESYNC;
    const char* msg = RS_PROTO " DISCOVER\n";
    int ml = rs_strlen(msg);
    u->SendTo("255.255.255.255", port, msg, ml);
    u->SendTo("127.0.0.1", port, msg, ml);
    if (extraHosts)
        {
        for (int i = 0; i < extraHosts->Count(); i++)
            u->SendTo((*extraHosts)[i].c(), port, msg, ml);
        }
    rs_i64 end = plat.NowMs() + timeoutMs;
    char buf[513];
    RsStr from;
    for (;;)
        {
        if (cb && cb->Cancelled())
            break;
        rs_i64 left = end - plat.NowMs();
        if (left <= 0)
            break;
        if (left > 500)
            left = 500;
        int n = u->RecvFrom(buf, 512, (int)left, from);
        if (n <= 0)
            continue;
        buf[n] = 0;
        RsStr text(buf, n);
        text.Strip();
        RsVec<RsStr> bits;
        rs_split(text.c(), ' ', bits);
        if (bits.Count() < 3 || !bits[0].Eq(RS_PROTO))
            continue;
        rs_i64 sp = RS_DEFAULT_PORT;
        if (!rs_parse_int(bits[2].c(), sp))
            sp = RS_DEFAULT_PORT;
        bool dup = false;
        for (int i = 0; i < found.Count(); i++)
            {
            if (found[i]->host.Eq(from.c()) && found[i]->port == (int)sp)
                dup = true;
            }
        if (dup)
            continue;
        RsServerInfo* si = new RsServerInfo;
        if (!si)
            break;
        if (!rs_dec(bits[1].c(), si->name))
            si->name = bits[1];
        si->host = from;
        si->port = (int)sp;
        found.Append(si);
        }
    delete u;
    return RS_OK;
    }

int rs_probe(RsPlatform& plat, const char* host, int port, const char* key, const char* device,
             const char* folder, RsStr& nameOrError)
    {
    RsStr err;
    RsSocket* s = plat.Connect(host, port, 10, err);
    if (!s)
        {
        nameOrError = "cannot reach ";
        nameOrError.Add(host).AddC(':').AddInt(port);
        if (!err.Empty())
            nameOrError.Add(" (").Add(err).Add(")");
        return RS_ESYNC;
        }
    int result = RS_ESYNC;
    {
    RsConn c(s);
    RsStr enc;
    rs_enc(folder, enc);
    RsStr g(RS_PROTO " ");
    g.Add(enc).AddC(' ').Add(device).AddC(' ').Add(key);
    c.Line(g);
    RsStr line;
    if (c.ReadLine(line) <= 0)
        nameOrError = "no answer";
    else if (!line.StartsWith("OK "))
        server_msg(&line, nameOrError);
    else
        {
        RsVec<RsStr> bits;
        rs_split(line.c(), ' ', bits);
        nameOrError = host;
        if (bits.Count() > 3)
            {
            nameOrError.Clear();
            for (int i = 3; i < bits.Count(); i++)
                {
                if (i > 3)
                    nameOrError.AddC(' ');
                nameOrError.Add(bits[i]);
                }
            }
        c.Line(RsStr("BYE"));
        c.ReadLine(line);
        result = RS_OK;
        }
    }
    delete s;
    return result;
    }
