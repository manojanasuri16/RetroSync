// RetroSync native: config.txt, the same file and format as rssync.Config
// (pys60/rssync.py), so the Python and the native app can share settings.
#ifndef RS_CONFIG_H
#define RS_CONFIG_H

#include "rs_engine.h"

class RsConfig
    {
public:
    RsConfig(RsPlatform& plat);
    ~RsConfig();
    RsStr path;
    RsStr server;
    int port;
    RsStr device;
    RsStr name;
    RsStr key;
    int autoSync;
    int interval;          // minutes, 0 = off
    int chunk;
    int iap;               // native only: remembered access point, 0 = ask
    RsStr serverName;      // native only: the server's name from its pairing QR
    int generatedDevice;   // Load() made up a new device id (save it)
    RsVec<RsFolder*> folders;

    // where this app keeps its sync history and trash (not shared with the
    // Python app: <config dir>/native-data)
    void StateDir(RsStr& out) const;
    int Load();            // 0 ok (a missing file is ok too)
    int Save();
    void MakeDevice();
    RsFolder* Folder(const char* folderName) const;
    int IndexOf(const char* folderName) const;
    void AddFolder(RsFolder* f) { folders.Append(f); }
    void RemoveFolder(int i);
    void ClearFolders();
private:
    void Set(const RsStr& k, const RsStr& v);
    RsPlatform& iPlat;
    RsConfig(const RsConfig&);
    RsConfig& operator=(const RsConfig&);
    };

#endif
