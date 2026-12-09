// RetroSync native: choosing phone folders to sync (see rs_folders.h).
#include "rs_folders.h"

static char up(char c)
    {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }

static char low(char c)
    {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }

bool rs_local_norm(const char* in, RsStr& out)
    {
    RsStr s(in);
    s.Strip();
    s.Replace('/', '\\');
    out.Clear();
    if (s.Len() < 2 || s.At(1) != ':')
        return false;
    char d = up(s.At(0));
    if (d < 'A' || d > 'Z')
        return false;
    if (s.Len() > 2 && s.At(2) != '\\')
        return false;
    out.AddC(d).Add(":\\");
    int i = 3;
    while (i < s.Len())
        {
        char c = s.At(i++);
        unsigned char b = (unsigned char)c;
        if (b < 32 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|')
            {
            out.Clear();
            return false;
            }
        if (c == '\\' && out.Last() == '\\')
            continue;                      // doubled separator
        out.AddC(c);
        }
    while (out.Len() > 3 && out.Last() == '\\')
        out.Truncate(out.Len() - 1);
    // a part made of dots only ("..", ".") is not a folder name
    int start = 3;
    for (int k = 3; k <= out.Len(); k++)
        {
        if (k == out.Len() || out.At(k) == '\\')
            {
            bool dots = k > start;
            for (int j = start; j < k; j++)
                {
                if (out.At(j) != '.')
                    dots = false;
                }
            if (dots)
                {
                out.Clear();
                return false;
                }
            start = k + 1;
            }
        }
    return true;
    }

// a == b, ASCII case-insensitive (FAT)
static bool same(const char* a, const char* b)
    {
    while (*a && *b)
        {
        if (low(*a) != low(*b))
            return false;
        a++;
        b++;
        }
    return *a == *b;
    }

// 'inner' is strictly inside 'outer' (both normalised)
static bool inside(const char* inner, const char* outer)
    {
    int n = rs_strlen(outer);
    if (rs_strlen(inner) <= n)
        return false;
    for (int i = 0; i < n; i++)
        {
        if (low(inner[i]) != low(outer[i]))
            return false;
        }
    // "E:\" ends in a separator already
    return outer[n - 1] == '\\' || inner[n] == '\\';
    }

static bool same_or_inside(const char* a, const char* b)
    {
    return same(a, b) || inside(a, b);
    }

int rs_local_check(const RsConfig& cfg, const char* local, int except, int* other)
    {
    if (other)
        *other = -1;
    RsStr n;
    if (!rs_local_norm(local, n))
        return RS_LOCAL_BAD;
    if (n.Len() == 3)
        return RS_LOCAL_ROOT;
    // first part below the root
    RsStr first = n.Sub(3);
    int e = first.FindC('\\');
    if (e >= 0)
        first.Truncate(e);
    static const char* const sys[] = { "sys", "private", "resource", "system" };
    for (unsigned i = 0; i < sizeof(sys) / sizeof(sys[0]); i++)
        {
        if (same(first.c(), sys[i]))
            return RS_LOCAL_SYSTEM;
        }
    // this app's settings folder (holds config.txt) and its sync history
    RsStr dir(cfg.path);
    dir.Replace('/', '\\');
    int s = dir.RFindC('\\');
    if (s > 0)
        {
        dir.Truncate(s);
        RsStr nd, data;
        if (rs_local_norm(dir.c(), nd))
            {
            data = nd;
            data.Add("\\native-data");
            RsStr pydata(nd);
            pydata.Add("\\data");
            if (same(n.c(), nd.c()) || same_or_inside(n.c(), data.c()) ||
                same_or_inside(n.c(), pydata.c()))
                return RS_LOCAL_APPDATA;
            }
        }
    for (int i = 0; i < cfg.folders.Count(); i++)
        {
        if (i == except)
            continue;
        RsStr o;
        if (!rs_local_norm(cfg.folders[i]->local.c(), o))
            continue;
        int code = RS_LOCAL_OK;
        if (same(n.c(), o.c()))
            code = RS_LOCAL_SAME;
        else if (inside(n.c(), o.c()))
            code = RS_LOCAL_INSIDE;
        else if (inside(o.c(), n.c()))
            code = RS_LOCAL_CONTAINS;
        if (code != RS_LOCAL_OK)
            {
            if (other)
                *other = i;
            return code;
            }
        }
    return RS_LOCAL_OK;
    }

const char* rs_local_check_text(int code)
    {
    switch (code)
        {
        case RS_LOCAL_OK:
            return "OK";
        case RS_LOCAL_BAD:
            return "Not a folder on this phone. Pick one, e.g. E:\\Images.";
        case RS_LOCAL_ROOT:
            return "A whole drive cannot be synced. Pick a folder on it, e.g. E:\\Images.";
        case RS_LOCAL_SYSTEM:
            return "That is a system folder of the phone. Pick a folder with your own files.";
        case RS_LOCAL_APPDATA:
            return "That folder holds RetroSync's own settings and history. Pick another.";
        case RS_LOCAL_SAME:
            return "This folder is already synced.";
        case RS_LOCAL_INSIDE:
            return "This folder is inside a folder that is already synced.";
        case RS_LOCAL_CONTAINS:
            return "This folder holds a folder that is already synced. Remove that one first.";
        default:
            return "This folder cannot be used.";
        }
    }

void rs_folder_safe(const char* in, RsStr& out)
    {
    RsStr s;
    rs_safe_name(in, s);       // [A-Za-z0-9 ._-], one "_" per other character
    // no spaces or dots at the ends (Android trims them), at most 40 bytes
    int a = 0, b = s.Len();
    while (a < b && (s.At(a) == ' ' || s.At(a) == '.'))
        a++;
    while (b > a && (s.At(b - 1) == ' ' || s.At(b - 1) == '.'))
        b--;
    if (b - a > 40)
        b = a + 40;
    while (b > a && (s.At(b - 1) == ' ' || s.At(b - 1) == '.'))
        b--;
    out = s.Sub(a, b - a);
    if (out.Empty())
        out = "folder";
    }

void rs_folder_auto_name(const char* phoneName, const char* local, RsStr& out)
    {
    RsStr n;
    if (!rs_local_norm(local, n))
        n = local;
    int i = n.RFindC('\\');
    RsStr last = i >= 0 ? n.Sub(i + 1) : n;
    RsStr base;
    rs_folder_safe(last.c(), base);
    char drive = n.Len() >= 2 && n.At(1) == ':' ? up(n.At(0)) : 0;
    if (drive && drive != 'E')
        base.AddC('-').AddC(drive);
    out.Clear();
    RsStr phone(phoneName ? phoneName : "");
    phone.Strip();
    if (!phone.Empty() && !same(phone.c(), "phone"))
        {
        phone.Replace(' ', '-');
        RsStr sp;
        rs_folder_safe(phone.c(), sp);
        if (sp.Len() > 20)
            sp.Truncate(20);
        out.Add(sp).AddC('-');
        }
    out.Add(base);
    }

void rs_folder_unique(const RsConfig& cfg, const char* base, int except, RsStr& out)
    {
    out = base;
    for (int k = 2; k < 1000; k++)
        {
        int i = cfg.IndexOf(out.c());
        if (i < 0 || i == except)
            return;
        out = base;
        out.AddC('-').AddInt(k);
        }
    }

int rs_folder_add_auto(RsConfig& cfg, const char* local, int mode)
    {
    int code = rs_local_check(cfg, local, -1, 0);
    if (code != RS_LOCAL_OK)
        return -code;
    RsStr n, base, name;
    rs_local_norm(local, n);
    rs_folder_auto_name(cfg.name.c(), n.c(), base);
    rs_folder_unique(cfg, base.c(), -1, name);
    RsFolder* f = new RsFolder;
    if (!f)
        return -RS_LOCAL_BAD;
    f->name = name;
    f->local = n;
    f->mode = mode;
    if (!cfg.folders.Append(f))
        {
        delete f;
        return -RS_LOCAL_BAD;
        }
    return cfg.folders.Count() - 1;
    }

// shown as "<label>  <path>" (the drive letter tells card and phone memory
// apart); only the ones that exist on the phone are offered
static const RsPreset kPresets[] =
    {
    { "Photos", "E:\\Images", 1 },
    { "Videos", "E:\\Videos", 1 },
    { "Music", "E:\\Music", 0 },
    { "Sounds", "E:\\Sounds", 0 },
    { "Photos", "C:\\Data\\Images", 1 },
    { "Videos", "C:\\Data\\Videos", 1 },
    { "Sounds", "C:\\Data\\Sounds", 0 },
    // Nokia 808 (Belle): E: is mass memory, F: the memory card; DCIM only
    // shows up where the folder exists
    { "Camera", "E:\\DCIM", 1 },
    { "Camera", "F:\\DCIM", 1 },
    { "Photos", "F:\\Images", 1 },
    { "Videos", "F:\\Videos", 1 },
    { "Music", "F:\\Music", 0 },
    { "Sounds", "F:\\Sounds", 0 }
    };

int rs_preset_count()
    {
    return (int)(sizeof(kPresets) / sizeof(kPresets[0]));
    }

const RsPreset& rs_preset(int i)
    {
    return kPresets[i];
    }

void rs_presets_offer(const RsConfig& cfg, const bool* present, RsVec<int>& offer,
                      RsVec<int>& skipped)
    {
    offer.Clear();
    skipped.Clear();
    for (int i = 0; i < rs_preset_count(); i++)
        {
        if (!present[i])
            continue;
        if (rs_local_check(cfg, kPresets[i].path, -1, 0) == RS_LOCAL_OK)
            offer.Append(i);
        else
            skipped.Append(i);
        }
    }
