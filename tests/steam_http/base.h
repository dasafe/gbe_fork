#pragma once
// Stand-ins for storage and callbacks. The SDK interfaces and HTTP implementation are real.
#ifdef _WIN32
#include "process_web_activity.h"
#include <windows.h>
#else
#include <strings.h>
#define _stricmp strcasecmp
#endif
#include "network_diagnostics.h"
#include <cstring>
#include <algorithm>
#include <mutex>
#include <filesystem>
#include <string>
#include <map>
#include <fstream>
#include <thread>
#include <cassert>
#include "isteamhttp.h"
#include "isteamhttp001.h"
#include "isteamhttp002.h"
#define PRINT_DEBUG(...)
#define PRINT_DEBUG_ENTRY()
#define PRINT_DEBUG_TODO()
#define PATH_SEPARATOR "/"
std::recursive_mutex global_mutex;
struct Settings {
    bool steamhttp_live_requests = true;
    NetworkDiagnostics net_diag;
    bool download_steamhttp_requests = false;
    bool disable_networking = false;
    bool force_steamhttp_success = false;
    struct Game { unsigned AppID(){return 123;} };
    Game get_local_game_id(){return {};}
};
struct SteamCallResults {
    SteamAPICall_t reserveCallResult(){return 1;}
    void addCallResult(SteamAPICall_t,int,void*,unsigned){}
};
struct SteamCallBacks {
    HTTPRequestCompleted_t last{};
    void addCBResult(int id,void *data,unsigned){if(id==last.k_iCallback)last=*(HTTPRequestCompleted_t*)data;}
};
namespace Local_Storage {
    std::string get_game_settings_path(){return "./";}
    std::string get_user_appdata_path(){return "./";}
    std::string sanitize_string(std::string s){return s;}
    int get_file_data(std::string,char* buf,unsigned,int){memcpy(buf,"old",3);return 3;}
}
unsigned file_size_(std::string path) { return path.find("missing") == std::string::npos ? 3 : 0; }
std::string get_full_program_path(){return {};}
namespace common_helpers {
    std::string to_absolute(std::string_view,std::string){return {};}
    bool str_cmp_insensitive(const char*a,const char*b){return !_stricmp(a,b);}
}
