// RetroSync native: config.txt (same format as rssync.Config).
#include "rs_config.h"

RsConfig::RsConfig(RsPlatform& plat)
    : port(RS_DEFAULT_PORT), name("phone"), autoSync(1), interval(0), chunk(RS_CHUNK), iap(0),
      generatedDevice(0),
      iPlat(plat)
    {
    }

RsConfig::~RsConfig()
    {
    ClearFolders();
    }

void RsConfig::ClearFolders()
    {
    for (int i = 0; i < folders.Count(); i++)
        delete folders[i];
    folders.Clear();
    }

void RsConfig::StateDir(RsStr& out) const
    {
    RsStr dir(path);
    int i = dir.RFindC(iPlat.Sep());
    if (i >= 0)
        dir.Truncate(i);
    else
        dir.Clear();
    rs_path_join(iPlat, dir.c(), "native-data", out);
    }

static bool to_int(const RsStr& v, int& out)
    {
    rs_i64 n;
    if (!rs_parse_int(v.c(), n))
        return false;
    out = (int)n;
    return true;
    }

void RsConfig::Set(const RsStr& k, const RsStr& v)
    {
    if (k.Eq("server"))
        server = v;
    else if (k.Eq("port"))
        to_int(v, port);
    else if (k.Eq("key"))
        key = v;
    else if (k.Eq("device"))
        device = v;
    else if (k.Eq("name"))
        name = v;
    else if (k.Eq("auto_sync"))
        autoSync = (v.Eq("0") || v.Eq("no") || v.Eq("off")) ? 0 : 1;
    else if (k.Eq("interval"))
        to_int(v, interval);
    else if (k.Eq("chunk"))
        to_int(v, chunk);
    else if (k.Eq("iap"))
        to_int(v, iap);
    else if (k.Eq("server_name"))
        serverName = v;
    }

int RsConfig::Load()
    {
    RsStr data;
    ClearFolders();
    if (rs_read_file(iPlat, path.c(), data, 1024 * 1024) == 0)
        {
        RsFolder* current = 0;
        int pos = 0;
        while (pos < data.Len())
            {
            int e = data.FindC('\n', pos);
            if (e < 0)
                e = data.Len();
            RsStr line = data.Sub(pos, e - pos);
            pos = e + 1;
            line.Strip();
            if (line.Empty() || line.At(0) == '#')
                continue;
            if (line.At(0) == '[' && line.Last() == ']')
                {
                RsStr head = line.Sub(1, line.Len() - 2);
                current = 0;
                if (head.StartsWith("folder:"))
                    {
                    current = new RsFolder;
                    if (current)
                        {
                        current->name = head.Sub(7);
                        folders.Append(current);
                        }
                    }
                continue;
                }
            int i = line.FindC('=');
            if (i < 0)
                continue;
            RsStr k = line.Sub(0, i);
            RsStr v = line.Sub(i + 1);
            k.Strip();
            v.Strip();
            if (!current)
                Set(k, v);
            else if (k.Eq("local"))
                current->local = v;
            else if (k.Eq("mode"))
                current->mode = rs_mode_from(v.c());
            else if (k.Eq("ignores"))
                current->SetIgnores(v.c());
            else if (k.Eq("mirror_delete"))
                current->mirrorDelete =
                    (v.Eq("1") || v.Eq("yes") || v.Eq("on") || v.Eq("true")) ? 1 : 0;
            }
        // folders without a phone path are dropped, as in rssync.Config.load
        for (int i = folders.Count() - 1; i >= 0; i--)
            {
            if (folders[i]->local.Empty())
                RemoveFolder(i);
            }
        }
    generatedDevice = 0;
    if (device.Empty())
        {
        MakeDevice();
        generatedDevice = 1;
        }
    return 0;
    }

void RsConfig::MakeDevice()
    {
    RsStr base;
    const char* n = name.Empty() ? "phone" : name.c();
    for (int i = 0; n[i]; i++)
        {
        char c = n[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (rs_isalnum(c) || c == '-')
            base.AddC(c);
        else if (c == ' ')
            base.AddC('-');
        }
    if (base.Empty())
        base = "phone";
    static const char hex[] = "0123456789abcdef";
    unsigned a = iPlat.Random();
    unsigned b = iPlat.Random();
    base.AddC('-');
    for (int s = 12; s >= 0; s -= 4)
        base.AddC(hex[(a >> s) & 15]);
    for (int s = 12; s >= 0; s -= 4)
        base.AddC(hex[(b >> s) & 15]);
    device = base;
    }

int RsConfig::Save()
    {
    RsStr dir(path);
    int i = dir.RFindC(iPlat.Sep());
    if (i > 0)
        {
        dir.Truncate(i);
        iPlat.MkDirs(dir.c());
        }
    RsStr o;
    o.Add("# RetroSync settings. Written by the app, safe to edit.\n");
    o.Add("server = ").Add(server).AddC('\n');
    o.Add("port = ").AddInt(port).AddC('\n');
    o.Add("device = ").Add(device).AddC('\n');
    o.Add("name = ").Add(name).AddC('\n');
    o.Add("key = ").Add(key).AddC('\n');
    o.Add("auto_sync = ").AddInt(autoSync).AddC('\n');
    o.Add("interval = ").AddInt(interval).AddC('\n');
    o.Add("chunk = ").AddInt(chunk).AddC('\n');
    if (iap)
        o.Add("iap = ").AddInt(iap).AddC('\n');
    // the Python app ignores both lines (and drops them when it saves)
    if (!serverName.Empty())
        o.Add("server_name = ").Add(serverName).AddC('\n');
    RsStr ign;
    for (int f = 0; f < folders.Count(); f++)
        {
        RsFolder* fo = folders[f];
        o.Add("\n[folder:").Add(fo->name).Add("]\n");
        o.Add("local = ").Add(fo->local).AddC('\n');
        o.Add("mode = ").Add(rs_mode_name(fo->mode)).AddC('\n');
        fo->IgnoresText(ign);
        o.Add("ignores = ").Add(ign).AddC('\n');
        // native only, written only when on: the Python app and RetroSync
        // native 1.0.4 and older skip keys they do not know (and the Python
        // app drops the line when it saves)
        if (fo->mirrorDelete)
            o.Add("mirror_delete = 1\n");
        }
    return rs_write_file_atomic(iPlat, path.c(), o);
    }

RsFolder* RsConfig::Folder(const char* folderName) const
    {
    int i = IndexOf(folderName);
    return i >= 0 ? folders[i] : 0;
    }

int RsConfig::IndexOf(const char* folderName) const
    {
    for (int i = 0; i < folders.Count(); i++)
        {
        if (folders[i]->name.Eq(folderName))
            return i;
        }
    return -1;
    }

void RsConfig::RemoveFolder(int i)
    {
    if (i < 0 || i >= folders.Count())
        return;
    delete folders[i];
    folders.RemoveAt(i);
    }
