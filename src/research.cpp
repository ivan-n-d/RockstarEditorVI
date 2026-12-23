// The developer's console: a socket of the mod's own on this machine (127.0.0.1, [dev] console_port, 47213 by default) that the
// one who develops the mod talks to while the game runs. A line comes in, a line (or more, then "ok") goes back:
//   nat <id> [cells]          a native, on the mod's tick: cells are 0x…, numbers, floats (with a point) or a vector x,y,z; the answer's first cells in hex
//   call <rva> [ints]         an engine function (game+<rva>) with up to four whole numbers, on the mod's tick; rax in hex. The developer's risk
//   read <addr> <n>           n bytes at an address, in hex (at most 4096), under a guard
//   write <addr> <hex>        bytes written (under a guard)
//   shot                      a picture of the screen (the dev command "shot"), its file's path
//   dev <line>                a line of dev.txt's commands, given at once
//   info                      where the editor is
// Off unless config.ini has [dev] console=1. `tools\gameconsole.py` is the client.
#include "studio.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <condition_variable>
#include <deque>
#include <thread>

namespace ed { void devCommand(const std::string& line); std::string saveShotIfReady(); }

namespace dev {
using namespace game;

struct Ask { std::string line, reply; bool done = false; };
static std::mutex g_m;
static std::condition_variable g_cv;
static std::deque<Ask*> g_todo;  // what waits for the tick, in order
static std::atomic<bool> g_on{false};
static std::atomic<int> g_connected{0};
static SOCKET g_listen = INVALID_SOCKET;

static std::string toHex(const void* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; i++) { uint8_t b = ((const uint8_t*)p)[i]; s += d[b >> 4]; s += d[b & 15]; }
    return s;
}
static bool unhex(const std::string& s, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) { int a = val(s[i]), b = val(s[i + 1]); if (a < 0 || b < 0) return false; out.push_back(uint8_t(a << 4 | b)); }
    return true;
}
static bool number(const std::string& s, uint64_t& v) {
    if (s.empty()) return false;
    char* e = nullptr;
    v = strtoull(s.c_str(), &e, s.rfind("0x", 0) == 0 ? 16 : 10);
    return e && !*e;
}

// apart, under a guard: nothing here may stop the game, and a function with a guard may hold nothing that has to be undone
static void onTick(Ask& a);
static uint64_t callEngine(uint32_t rva, const uint64_t* args, bool& ok) {
    __try {
        using F = uint64_t (__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
        uint64_t out = fn<F>(rva)(args[0], args[1], args[2], args[3]);
        ok = true;
        return out;
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; return 0; }
}
static bool writeMemory(void* ad, const void* p, size_t n) {
    __try { memcpy(ad, p, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void guarded(Ask* a) {
    __try { onTick(*a); } __except (EXCEPTION_EXECUTE_HANDLER) { a->reply = "err fault"; }
}

// The tick: what was asked for that needs it
static void onTick(Ask& a) {
    std::istringstream i(a.line);
    std::string c;
    i >> c;
    if (c == "nat") {
        std::string id;
        i >> id;
        uint64_t h = strtoull(id.c_str(), nullptr, 16);
        Cells cells;
        std::string x;
        while (i >> x) {
            size_t comma = x.find(',');
            if (comma != std::string::npos && x.find(',', comma + 1) != std::string::npos) {  // a vector
                V3 v{strtof(x.substr(0, comma).c_str(), nullptr), strtof(x.substr(comma + 1, x.find(',', comma + 1) - comma - 1).c_str(), nullptr), strtof(x.substr(x.find(',', comma + 1) + 1).c_str(), nullptr)};
                cells.add(v);
            } else if (x.find('.') != std::string::npos) cells.add(strtof(x.c_str(), nullptr));
            else { uint64_t v = 0; if (!number(x, v)) { a.reply = "err not a number: " + x; return; } cells.p(v); }
        }
        alignas(16) uint64_t ret[16] = {};
        bool ok = callNative(h, cells.c, cells.n, ret);
        a.reply = ok ? "ok " + toHex(ret, 32) : "err not called (unknown or disabled)";
    } else if (c == "call") {
        std::string r;
        i >> r;
        uint64_t rva = strtoull(r.c_str(), nullptr, 16), args[4] = {};
        int n = 0;
        std::string x;
        while (n < 4 && i >> x) { if (!number(x, args[n])) { a.reply = "err not a number: " + x; return; } n++; }
        bool ok = false;
        uint64_t out = callEngine(uint32_t(rva), args, ok);
        a.reply = ok ? "ok " + toHex(&out, 8) : "err the function faulted";
    } else if (c == "dev") {
        std::string line;
        std::getline(i >> std::ws, line);
        ed::devCommand(line);
        a.reply = "ok";
    } else if (c == "info") {
        a.reply = "ok " + scene::status() + " | editor " + (ed::s.open ? "open" : "closed") + ", screen " + std::to_string(ed::s.screen) + ", clip " + (ed::clip(ed::s.project.entries.empty() ? "" : ed::s.project.entries[ed::s.entry].clip) ? "loaded" : "none");
    } else a.reply = "err unknown";
}

void tick() {
    for (;;) {
        Ask* a = nullptr;
        {
            std::lock_guard<std::mutex> l(g_m);
            if (!g_todo.empty()) { a = g_todo.front(); g_todo.pop_front(); }
        }
        if (!a) return;
        guarded(a);
        {
            std::lock_guard<std::mutex> l(g_m);
            a->done = true;
        }
        g_cv.notify_all();
    }
}

static bool sendLine(SOCKET s, const std::string& t) { return ::send(s, t.data(), (int)t.size(), 0) != SOCKET_ERROR; }

static void serve(SOCKET s) {
    g_connected++;
    std::string buf;
    char in[4096];
    for (;;) {
        int n = recv(s, in, sizeof in, 0);
        if (n <= 0) break;
        buf.append(in, size_t(n));
        size_t e;
        while ((e = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, e);
            buf.erase(0, e + 1);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty()) continue;
            std::istringstream i(line);
            std::string c;
            i >> c;
            if (c == "read" || c == "write") {  // the console's own thread
                if (c == "read") {
                    std::string a, n;
                    i >> a >> n;
                    uint64_t ad = strtoull(a.c_str(), nullptr, 16), k = strtoull(n.c_str(), nullptr, 0);
                    if (!k || k > 4096) { if (!sendLine(s, "err 1 to 4096 bytes\n")) return; continue; }
                    std::vector<uint8_t> b(static_cast<size_t>(k) + 0u);
                    if (!safeRead((void*)ad, b.data(), size_t(k))) { if (!sendLine(s, "err not readable\n")) return; continue; }
                    if (!sendLine(s, "ok " + toHex(b.data(), b.size()) + "\n")) return;
                } else {
                    std::string a, h;
                    i >> a >> h;
                    uint64_t ad = strtoull(a.c_str(), nullptr, 16);
                    std::vector<uint8_t> b;
                    if (!unhex(h, b) || b.empty() || b.size() > 65536) { if (!sendLine(s, "err bytes\n")) return; continue; }
                    if (!sendLine(s, writeMemory((void*)ad, b.data(), b.size()) ? "ok\n" : "err not writable\n")) return;
                }
                continue;
            }
            if (c == "shot") {
                render::requestShot();  // taken at the next presents and written by the console's own thread: the mod's tick stands still in the game's menus
                std::string path;
                for (int w = 0; w < 100 && path.empty(); w++) {
                    Sleep(50);
                    path = ed::saveShotIfReady();
                }
                if (!sendLine(s, path.empty() ? "err no picture came" : "ok " + path + "\n")) return;
                continue;
            }
            Ask a;
            a.line = line;
            {
                std::lock_guard<std::mutex> l(g_m);
                g_todo.push_back(&a);
            }
            std::unique_lock<std::mutex> l(g_m);
            if (!g_cv.wait_for(l, std::chrono::seconds(5), [&] { return a.done; })) a.reply = "err no tick within 5 s (the game's scripts still)";
            auto todo = std::find(g_todo.begin(), g_todo.end(), &a);
            if (todo != g_todo.end()) g_todo.erase(todo);
            if (!sendLine(s, a.reply + "\n")) return;
        }
    }
    closesocket(s);
    g_connected--;
}

static void serveForever(int port) {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) { logf("console: winsock did not start"); return; }
    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(uint16_t(port));
    if (g_listen == INVALID_SOCKET || ::bind(g_listen, (sockaddr*)&a, sizeof a) || ::listen(g_listen, 1)) { logf("console: cannot listen on 127.0.0.1:%d", port); return; }
    logf("console: listening on 127.0.0.1:%d", port);
    for (;;) {
        SOCKET c = accept(g_listen, nullptr, nullptr);
        if (c == INVALID_SOCKET) { Sleep(200); continue; }
        serve(c);
    }
}
void start(int port) {
    if (g_on) return;
    g_on = true;
    std::thread([port] { serveForever(port); }).detach();
}
int connected() { return g_connected; }
}  // namespace dev
