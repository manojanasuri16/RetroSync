// RetroSync native: choosing phone folders to sync (pure logic, no OS calls,
// so the PC tests cover it): phone path normalising and safety checks
// (drive roots, system folders, the app's own data, duplicates and nesting),
// server folder names made from a phone path, and the "Add common folders"
// presets.
//
// Phone paths are Symbian paths ("E:\Images") whatever the build platform.
#ifndef RS_FOLDERS_H
#define RS_FOLDERS_H

#include "rs_config.h"

// "e:/Images\\" -> "E:\Images"; "E:" -> "E:\". false when it is not
// <letter>:\... or holds characters FAT does not allow
bool rs_local_norm(const char* in, RsStr& out);

enum
    {
    RS_LOCAL_OK = 0,
    RS_LOCAL_BAD,        // not a drive path
    RS_LOCAL_ROOT,       // C:\ or E:\ itself
    RS_LOCAL_SYSTEM,     // \sys, \private, \resource, \system (or inside)
    RS_LOCAL_APPDATA,    // RetroSync's own settings folder or its native-data
    RS_LOCAL_SAME,       // already synced as another folder
    RS_LOCAL_INSIDE,     // inside a folder that is already synced
    RS_LOCAL_CONTAINS    // holds a folder that is already synced
    };

// checks 'local' against the config; 'except' = index of the folder being
// edited (-1 for a new one); *other gets the index of the clashing folder
int rs_local_check(const RsConfig& cfg, const char* local, int except, int* other);
// a sentence for people (ASCII)
const char* rs_local_check_text(int code);

// [A-Za-z0-9 ._-] only, others become "_", no leading/trailing space or dot,
// at most 40 bytes, "folder" when nothing is left
void rs_folder_safe(const char* in, RsStr& out);
// the server folder name for a phone path: "<phone>-<last part>" when the
// phone has a name (other than the default "phone"), else "<last part>";
// a drive other than E: adds "-<letter>" ("N82-Images-C" for C:\Data\Images)
void rs_folder_auto_name(const char* phoneName, const char* local, RsStr& out);
// 'base', or base-2, base-3 ... so no other folder (but 'except') has it
void rs_folder_unique(const RsConfig& cfg, const char* base, int except, RsStr& out);

// adds 'local' with an automatic name; returns the new folder's index or
// -code (code from rs_local_check)
int rs_folder_add_auto(RsConfig& cfg, const char* local, int mode);

struct RsPreset
    {
    const char* label;       // what it is
    const char* path;
    int ticked;              // ticked by default
    };
int rs_preset_count();
const RsPreset& rs_preset(int i);
// which presets to offer: present[i] says whether preset i exists on the
// phone; offer gets the ones that exist and pass rs_local_check, skipped the
// ones that exist but are already synced (or clash)
void rs_presets_offer(const RsConfig& cfg, const bool* present, RsVec<int>& offer,
                      RsVec<int>& skipped);

#endif
