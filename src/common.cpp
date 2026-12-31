#include "common.h"
#include <cstdarg>
#include <share.h>

HMODULE g_self;
std::recursive_mutex g_lock;
Config g_cfg;

std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::filesystem::path dataDir() {
    static std::filesystem::path p = [] {
        wchar_t b[1024];
        GetModuleFileNameW(g_self, b, 1024);
        auto d = std::filesystem::path(b).parent_path() / L"RockstarEditor";
        std::error_code ec;
        std::filesystem::create_directories(d, ec);
        return d;
    }();
    return p;
}
static std::filesystem::path sub(const wchar_t* n) {
    auto d = dataDir() / n;
    std::error_code ec;
    std::filesystem::create_directories(d, ec);
    return d;
}
std::filesystem::path clipsDir() { return sub(L"Clips"); }
std::filesystem::path projectsDir() { return sub(L"Projects"); }
std::filesystem::path videosDir() {
    if (!g_cfg.videoDir.empty()) {
        std::filesystem::path d = wide(g_cfg.videoDir);
        std::error_code ec;
        std::filesystem::create_directories(d, ec);
        if (std::filesystem::is_directory(d, ec)) return d;
    }
    return sub(L"Videos");
}

void logf(const char* fmt, ...) {
    static std::mutex m;
    static FILE* f = [] {  // the log of the run before is kept as RockstarEditor.prev.log: a run that ends in a crash keeps its last lines
        std::error_code ec;
        auto p = dataDir() / L"RockstarEditor.log";
        if (std::filesystem::file_size(p, ec) > 0 && ec.value() == 0) {
            std::filesystem::remove(dataDir() / L"RockstarEditor.prev.log", ec);
            std::filesystem::rename(p, dataDir() / L"RockstarEditor.prev.log", ec);
        }
        return _wfsopen(p.c_str(), L"w", _SH_DENYWR);
    }();
    char line[2048];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    std::lock_guard<std::mutex> l(m);
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d  %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line);
    fflush(f);
}

double nowSec() {
    static LARGE_INTEGER fq = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) / double(fq.QuadPart);
}

// ---- settings ---------------------------------------------------------------------------------------------
static std::wstring iniPath() { return (dataDir() / L"config.ini").wstring(); }
template <class F> static void fields(F f) {
    f("keys", "record", g_cfg.keyRecord);
    f("keys", "cancel", g_cfg.keyCancel);
    f("keys", "editor", g_cfg.keyEditor);
    f("recording", "pose_rate", g_cfg.poseRate);
    f("recording", "max_peds", g_cfg.maxPeds);
    f("recording", "max_vehicles", g_cfg.maxVehicles);
    f("recording", "radius", g_cfg.radius);
    f("recording", "max_seconds", g_cfg.maxSeconds);
    f("recording", "max_memory_mb", g_cfg.maxMemoryMB);
    f("recording", "audio", g_cfg.recordAudio);
    f("recording", "parked_throttle", g_cfg.parkedThrottle);
    f("recording", "record_lod_hold", g_cfg.recordLodHold);
    f("recording", "doors", g_cfg.doors);
    f("recording", "wheels", g_cfg.recordWheels);
    f("recording", "damage", g_cfg.recordDamage);
    f("playback", "wheels", g_cfg.spinWheels);
    f("playback", "wheel_dust", g_cfg.wheelDust);
    f("playback", "damage", g_cfg.playDamage);
    f("recording", "weapons", g_cfg.weapons);
    f("recording", "force_anim", g_cfg.forceAnim);
    f("recording", "outfits", g_cfg.outfits);
    f("recording", "explosions", g_cfg.explosions);
    f("recording", "grenade_as", g_cfg.grenadeAs);
    f("playback", "clear_world", g_cfg.clearWorld);
    f("playback", "native_seat", g_cfg.nativeSeat);
    f("playback", "adopt_people", g_cfg.adoptPeople);
    f("playback", "adopt_vehicles", g_cfg.adoptVehicles);
    f("playback", "adopt_objects", g_cfg.adoptObjects);
    f("recording", "clear_blood", g_cfg.clearBlood);
    f("recording", "particles", g_cfg.particles);
    f("playback", "particle_turn", g_cfg.particleTurn);
    f("recording", "faces", g_cfg.recordFaces);
    f("playback", "faces", g_cfg.playFaces);
    f("faces", "step", g_cfg.faceStep);
    f("diag", "probe_natives", g_cfg.probeNatives);
    f("diag", "probe_roundtrip", g_cfg.probeRoundtrip);
    f("playback", "actor_lod", g_cfg.actorLod);
    f("playback", "garment_bind", g_cfg.garmentBind);
    f("playback", "frozen_world", g_cfg.frozenWorld);
    f("playback", "live_time", g_cfg.liveTime);
    f("playback", "sweep_all", g_cfg.sweepAll);
    f("playback", "pose_copies", g_cfg.poseCopies);
    f("playback", "keep_default", g_cfg.keepDefault);
    f("playback", "hands", g_cfg.hands);
    f("playback", "seat_pose", g_cfg.seatPose);
    f("playback", "tilt_fix", g_cfg.tiltFix);
    f("playback", "no_spawn", g_cfg.noSpawn);
    f("playback", "outfit_keys", g_cfg.outfitKeys);
    f("playback", "actor_ragdoll", g_cfg.actorRagdoll);
    f("playback", "actor_place", g_cfg.actorPlace);
    f("playback", "actor_inert", g_cfg.actorInert);
    f("playback", "actor_no_idle", g_cfg.actorNoIdle);
    f("playback", "actor_tasks", g_cfg.actorTasks);
    f("playback", "actor_invincible", g_cfg.actorInvincible);
    f("playback", "visible_hold", g_cfg.keepVisible);
    f("playback", "vehicle_lod", g_cfg.vehicleLod);
    f("playback", "light_world", g_cfg.lightWorld);
    f("playback", "light_streets", g_cfg.lightStreets);
    f("playback", "light_vehicles", g_cfg.lightVehicles);
    f("playback", "police_lights", g_cfg.policeLights);
    f("playback", "paused_speed", g_cfg.pausedSpeed);
    f("playback", "actor_freeze", g_cfg.actorFreeze);
    f("playback", "actor_collision", g_cfg.actorCollision);
    f("playback", "actor_warp", g_cfg.actorWarp);
    f("playback", "actor_velocity", g_cfg.actorVelocity);
    f("playback", "actor_loose", g_cfg.actorLoose);
    f("playback", "actor_cloth", g_cfg.actorClothFeed);
    f("playback", "actor_lod_hold", g_cfg.actorLodHold);
    f("playback", "lod_hook", g_cfg.lodHook);
    f("playback", "lod_after", g_cfg.lodAfter);
    f("playback", "force_update", g_cfg.forceUpdate);
    f("playback", "lod_skeleton", g_cfg.lodSkeleton);
    f("camera", "speed", g_cfg.camSpeed);
    f("camera", "sensitivity", g_cfg.camSens);
    f("export", "ffmpeg", g_cfg.ffmpeg);
    f("export", "video_folder", g_cfg.videoDir);
    f("dev", "commands", g_cfg.devCommands);
    f("dev", "diagnostics", g_cfg.diagnostics);
    f("dev", "console", g_cfg.console);
    f("dev", "console_port", g_cfg.consolePort);
    f("config", "migrated_to", g_cfg.migratedTo);
}
static bool readIni(const char* s, const char* k, std::string& out) {
    wchar_t b[1024];
    GetPrivateProfileStringW(wide(s).c_str(), wide(k).c_str(), L"\x01", b, 1024, iniPath().c_str());
    if (b[0] == 1) return false;
    out = utf8(b);
    return true;
}
struct Rd {
    void operator()(const char* s, const char* k, int& v) { std::string t; if (readIni(s, k, t)) v = (int)strtol(t.c_str(), nullptr, 0); }
    void operator()(const char* s, const char* k, float& v) { std::string t; if (readIni(s, k, t)) v = (float)atof(t.c_str()); }
    void operator()(const char* s, const char* k, bool& v) { std::string t; if (readIni(s, k, t)) v = atoi(t.c_str()) != 0; }
    void operator()(const char* s, const char* k, std::string& v) { readIni(s, k, v); }
};
struct Wr {
    void put(const char* s, const char* k, const std::string& v) {
        WritePrivateProfileStringW(wide(s).c_str(), wide(k).c_str(), wide(v).c_str(), iniPath().c_str());
    }
    void operator()(const char* s, const char* k, int& v) { char b[32]; snprintf(b, 32, strcmp(s, "keys") ? "%d" : "0x%02X", v); put(s, k, b); }
    void operator()(const char* s, const char* k, float& v) { char b[32]; snprintf(b, 32, "%g", v); put(s, k, b); }
    void operator()(const char* s, const char* k, bool& v) { put(s, k, v ? "1" : "0"); }
    void operator()(const char* s, const char* k, std::string& v) { put(s, k, v); }
};
static std::filesystem::file_time_type written() {  // when config.ini was last written
    std::error_code ec;
    auto t = std::filesystem::last_write_time(iniPath(), ec);
    return ec ? std::filesystem::file_time_type{} : t;
}
static std::filesystem::file_time_type g_written;
void saveConfig() {
    fields(Wr{});
    g_written = written();  // what the mod wrote is nothing to read again
}
void loadConfig() {
    fields(Rd{});
    if (g_cfg.migratedTo < 101) {  // build 101: a file of an earlier build pinned its defaults — the three sessions of 30.12 ran with actor_freeze=1, seat_pose=0, no_spawn=0, actor_cloth=0 and the builds 97–99 never took effect there (test-results-30-12-build99.md). These four keys go back to the defaults of build 97; once, logged, with a copy of the file before it
        std::error_code ec;
        auto p = iniPath();
        std::filesystem::copy_file(p, std::filesystem::path(p).parent_path() / L"config.ini.bak", std::filesystem::copy_options::skip_existing, ec);
        logf("config.ini migrated to the defaults of build 97 (a file of an earlier build pinned them; the sessions of 30.12 ran with those): actor_freeze %d -> 0, seat_pose %d -> 1, no_spawn %d -> 1, actor_cloth %d -> 1%s",
             (int)g_cfg.actorFreeze, (int)g_cfg.seatPose, (int)g_cfg.noSpawn, (int)g_cfg.actorClothFeed, ec ? "" : "; the file before it is config.ini.bak");
        g_cfg.actorFreeze = false;
        g_cfg.seatPose = true;
        g_cfg.noSpawn = true;
        g_cfg.actorClothFeed = true;
        g_cfg.migratedTo = 101;
    }
    if (g_cfg.migratedTo < 111) {  // build 111 (T2): doors recorded and played by default; a file of an earlier build pinned doors=0 (the experimental gate). Once, logged.
        logf("config.ini migrated to build 111: doors %d -> 1 (recorded and opened on playback by default, T2), weapons %d -> 1 (what people hold is captured and played)", (int)g_cfg.doors, (int)g_cfg.weapons);
        g_cfg.doors = true;
        g_cfg.weapons = true;
        g_cfg.migratedTo = 111;
    }
    g_cfg.poseRate = std::clamp(g_cfg.poseRate, 5.f, 120.f);
    g_cfg.maxPeds = std::clamp(g_cfg.maxPeds, 1, 60);
    g_cfg.maxVehicles = std::clamp(g_cfg.maxVehicles, 1, 150);
    g_cfg.maxSeconds = std::clamp(g_cfg.maxSeconds, 5, 1800);
    g_cfg.radius = std::clamp(g_cfg.radius, 10.f, 1000.f);
    if (g_cfg.forceAnim) logf("force_anim is off in this build: the native it asked made the game hang and go down (2026-12-22)");
    g_cfg.forceAnim = false;  // whatever the file says: it is written back as off
    saveConfig();
}
// What was changed in config.ini since the mod last wrote or read it goes for from now on (checked twice a second); not
// while a recording runs (BUSY), where a rate or a radius would change underfoot: then afterwards.
void configWatch(bool busy) {
    static double next;
    double now = nowSec();
    if (now < next) return;
    next = now + 0.5;
    auto t = written();
    if (t == std::filesystem::file_time_type{} || t == g_written) return;
    if (busy) return;
    loadConfig();
    logf("config.ini read again");
}

// ---- maths ------------------------------------------------------------------------------------------------
Quat normalize(Quat q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(l > 1e-8f)) return {};
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
Quat conj(Quat a) { return {-a.x, -a.y, -a.z, a.w}; }
Quat mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
V3 rotate(Quat q, V3 v) {
    V3 u{q.x, q.y, q.z};
    V3 t = cross(u, v) * 2.f;
    return v + t * q.w + cross(u, t);
}
Quat slerp(Quat a, Quat b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) { b = {-b.x, -b.y, -b.z, -b.w}; d = -d; }
    float wa = 1 - t, wb = t;
    if (d < 0.9995f) {
        float th = std::acos(d), s = std::sin(th);
        wa = std::sin((1 - t) * th) / s;
        wb = std::sin(t * th) / s;
    }
    return normalize(Quat{a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}
Quat quatFromBasis(V3 r, V3 f, V3 u) {  // columns: right = X, forward = Y, up = Z
    float m00 = r.x, m10 = r.y, m20 = r.z, m01 = f.x, m11 = f.y, m21 = f.z, m02 = u.x, m12 = u.y, m22 = u.z;
    float t = m00 + m11 + m22;
    Quat q;
    if (t > 0) {
        float s = std::sqrt(t + 1) * 2;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4};
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        float s = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        float s = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s};
    }
    return normalize(q);
}
void basisFromQuat(Quat q, V3& r, V3& f, V3& u) {
    r = rotate(q, {1, 0, 0});
    f = rotate(q, {0, 1, 0});
    u = rotate(q, {0, 0, 1});
}
Quat quatFromEuler(V3 r) {
    Quat yaw{0, 0, std::sin(r.z / 2), std::cos(r.z / 2)}, pitch{std::sin(r.x / 2), 0, 0, std::cos(r.x / 2)},
        roll{0, std::sin(r.y / 2), 0, std::cos(r.y / 2)};
    return normalize(mul(mul(yaw, pitch), roll));
}
V3 eulerFromQuat(Quat q) {
    V3 r, f, u;
    basisFromQuat(q, r, f, u);
    float pitch = std::asin(std::clamp(f.z, -1.f, 1.f));
    if (std::abs(f.z) > 0.9999f) return {pitch, 0, std::atan2(r.y, r.x)};
    return {pitch, std::atan2(-r.z, u.z), std::atan2(-f.x, f.y)};
}

// The game's name hash (task 7, build 104): what VI_GET_VEHICLE_PART_ID_FROM_NAME and VI_GET_VEHICLE_PARTS_OF_TYPE
// take as the name or type of a part. The words themselves are in common.h (kPartWords).
uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; s++) {
        h += (uint8_t)*s;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}
const char* const kPartWords[] = {"bumper", "bonnet", "hood", "boot", "trunk", "door", "fender", "quarter", "roof", "windshield",
                                  "window", "mirror", "headlight", "taillight", "wheel", "wing", "grille", "splash_guard", "exhaust",
                                  "chassis", "engine", "body", "door_lf", "door_rf", "door_lb", "door_rb", "front_bumper", "rear_bumper",
                                  "hood_vent", "engine_bonnet", "windscreen", "bodywork", "panel", "frame", "underbody", "sill",
                                  "skirt", "flap", "lid", "door_front", "door_rear"};
