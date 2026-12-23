// The detail the engine gives a body, held at its best for the people of a clip (docs\notes.md, "The detail of a body").
// One component of the body's record keeps the animation LOD in a byte (0 the best ... 4 none). A getter with seventy
// consumers reads it, and the job of the "expressions" (the face, the hair, the lashes, the fit of clothes) reads it itself.
// A body far from the viewer, or out of its picture, gets 3 or 4 and is worked out seldom or not at all: the faces look
// like soap, and cloth and hair catch up with the body a few times a second. SET_ENTITY_LOD_DIST is not it (the distance
// of being culled only, 2026-12-23). So the byte is held at 0 every tick for the people of the clip, and the LOD is handed
// to the skeleton's owner as the engine's own handler does.
#include "studio.h"
#include "sites.h"
#include "lod.h"
#include "MinHook.h"
#include <thread>
#include <TlHelp32.h>

namespace lod {
using namespace pose;

std::atomic<bool> animLodOn{false};  // the test animlod
using LodSetter = void (*)(uintptr_t, uint8_t);
using LodGetter = void (*)(uintptr_t, uint8_t*);
static LodGetter g_origGetter;
static bool g_hookTried = false;
static bool rd8(uintptr_t p, uint8_t& out) {
    __try { out = game::rd<uint8_t>(p); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void wr8(uintptr_t p, uint8_t v) {
    __try { *reinterpret_cast<volatile uint8_t*>(p) = v; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}  // the engine's threads read these
static std::atomic<uintptr_t> g_rows[256];  // the records held, for the getter's detour

static uintptr_t record(uint32_t id) {
    __try { return game::fn<uintptr_t (*)(uint32_t)>(S_ECS_RECORD.rva)(id); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
// A record's component of a type: the type may sit in six slots; the first taken one is it
static uintptr_t component(uintptr_t row, uint32_t type) {
    for (uint32_t k = 0; k < 6; k++) {
        uint8_t slot = game::rd<uint8_t>(row + 0x18 + type * 6 + k);
        if (slot != 0x1E) return game::rd<uintptr_t>(row + 0xA0 + (uintptr_t)slot * 8);
    }
    return 0;
}
// Under a guard: a body being made, dressed or let go has its components move under this
static bool viewUnguarded(uintptr_t ped, View& v) {
    uintptr_t r = record(game::rd<uint32_t>(ped + 0x9C));
    if (!r) return false;
    v.row = r;
    v.comp = component(r, game::rd<uint32_t>((uintptr_t)game::base + 0xABBE8D0));
    if (!v.comp) return false;
    uintptr_t second = component(r, game::rd<uint32_t>((uintptr_t)game::base + 0x99A9FE8));
    v.skelObj = second ? game::rd<uintptr_t>(second + 0x18) : 0;
    return true;
}
bool view(uintptr_t ped, View& v) {
    v = {};
    bool ok = false;
    __try { ok = viewUnguarded(ped, v); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    if (!ok) v = {};
    return ok;
}
// The LOD to the skeleton's owner: it looks itself whether anything changes, and rebuilds the skeleton then
static void tell(const View& v, uint8_t lod) {
    static int ready = -1;
    if (ready < 0) ready = game::siteOk(S_SKELETON_LOD);
    if (!v.skelObj || !ready) return;
    __try { game::fn<LodSetter>(S_SKELETON_LOD.rva)(v.skelObj, lod); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// The engine's own handing of the LOD to a body's skeleton (game+0x6F6AD0, on the engine's thread, right after it has put its
// own LOD into the byte): for a body held the LOD is made 0 there, and the byte is put back to 0 with it. From the tick the byte
// could not be held: the engine wrote its own after it every frame (a person 40 m from the viewer: LOD 3, seen in game, 2026-12-23).
static std::atomic<uintptr_t> g_skelOf[256], g_compOf[256];
static void rememberSkel(uintptr_t skelObj, uintptr_t comp) {
    if (!skelObj) return;
    for (size_t i = 0; i < 256; i++) {
        uintptr_t cur = g_skelOf[i].load(std::memory_order_relaxed);
        if (cur == skelObj) { g_compOf[i].store(comp, std::memory_order_relaxed); return; }
        if (cur == 0 && g_skelOf[i].compare_exchange_strong(cur, skelObj, std::memory_order_relaxed)) { g_compOf[i].store(comp, std::memory_order_relaxed); return; }
    }
}
static void forgetSkel(uintptr_t skelObj) {
    if (!skelObj) return;
    for (auto& k : g_skelOf)
        if (k.load(std::memory_order_relaxed) == skelObj) { k.store(0, std::memory_order_relaxed); return; }
}
using SkelLodFn = void (*)(uintptr_t, uint8_t);
static SkelLodFn g_origSkelLod;
static bool g_skelHookTried = false;
static void hkSkelLod(uintptr_t skelObj, uint8_t lod) {
    if (g_cfg.lodAfter && skelObj)
        for (size_t i = 0; i < 256; i++) {
            if (g_skelOf[i].load(std::memory_order_relaxed) != skelObj) continue;
            lod = 0;
            uintptr_t comp = g_compOf[i].load(std::memory_order_relaxed);
            if (comp) wr8(comp + 0x98, 0);
            break;
        }
    g_origSkelLod(skelObj, lod);
}
// A held body had its bones evaluated about ten times a second, not every frame (ptrace, 2026-12-23): the engine updates a
// body's animation when it is asked to, and a frozen body far from the player is asked seldom. What
// FORCE_PED_AI_AND_ANIMATION_UPDATE asks is asked here every tick, with a look for nothing where that native writes blind.
void askUpdate(uintptr_t ped) {
    static int ready = -1;
    if (ready < 0) ready = game::siteOk(S_ANIM_COMPONENT) && game::siteOk(S_ANIM_REQUEST) ? 1 : 0;
    if (!ready) return;
    uint32_t id = game::rd<uint32_t>(ped + 0x9C);
    uintptr_t c1 = 0;
    __try { c1 = game::fn<uintptr_t (*)(uint32_t)>(S_ANIM_COMPONENT.rva)(id); } __except (EXCEPTION_EXECUTE_HANDLER) { c1 = 0; }
    if (!c1) return;
    uint8_t a = 0, b = 0;
    if (!rd8(c1 + 0xE5A, a) || !rd8(c1 + 0xE60, b)) return;
    wr8(c1 + 0xE5A, uint8_t(a | 4));
    wr8(c1 + 0xE60, uint8_t(b | 0x10));
    __try {
        game::fn<void (*)(uintptr_t)>(S_ANIM_REQUEST.rva)(c1);
        askedUpdate.fetch_add(1, std::memory_order_relaxed);  // pose::askedUpdate, said by jrate
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// Where the LOD really comes from: the engine keeps a body's detail state apart and copies it into the component
// (game+0x55B53D0) about nine times a second; dst+0x78 is the LOD byte. Right after the copy, on the engine's own thread, the LOD of
// a body held is put back to 0.
static std::atomic<uintptr_t> g_compHeld[256];
static void rememberComp(uintptr_t comp) {
    if (!comp) return;
    for (auto& c : g_compHeld) {
        uintptr_t cur = c.load(std::memory_order_relaxed);
        if (cur == comp) return;
        if (cur == 0 && c.compare_exchange_strong(cur, comp, std::memory_order_relaxed)) return;
    }
}
static void forgetComp(uintptr_t comp) {
    for (auto& c : g_compHeld)
        if (comp && c.load(std::memory_order_relaxed) == comp) c.store(0, std::memory_order_relaxed);
}
using DetailCopyFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
static DetailCopyFn g_origDetailCopy;
// A call of the engine's made to go through the mod first: the five bytes of its `call rel32` are rewritten to reach the mod's
// function (through a jump placed near, when the mod is farther than 2 GB), and that one calls the callee itself. The other
// threads stand still for the writing of the five bytes, as they do for MinHook's own.
// the five bytes written with the code page opened for writing for a moment, under a guard: a fault here left every other
// thread standing still and took the game down (2026-12-23)
static bool writeCall(uint8_t* at, int32_t r) {
    __try {
        DWORD old = 0;
        if (!VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
        at[0] = 0xE8;
        memcpy(at + 1, &r, 4);
        DWORD back = 0;
        VirtualProtect(at, 8, old, &back);
        FlushInstructionCache(GetCurrentProcess(), at, 5);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static bool redirectCall(uint32_t callRva, void* mine) {
    uint8_t* at = game::base + callRva;
    if (at[0] != 0xE8) return false;
    uint8_t* dest = (uint8_t*)mine;
    intptr_t rel = (intptr_t)dest - (intptr_t)(at + 5);
    if (rel < -(intptr_t)0x80000000 || rel > 0x7FFFFFFF) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        uint8_t* tramp = nullptr;
        for (uintptr_t p = (uintptr_t)at - 0x70000000; p < (uintptr_t)at + 0x70000000 && !tramp; p += si.dwAllocationGranularity) {
            tramp = (uint8_t*)VirtualAlloc((void*)p, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (tramp && ((intptr_t)tramp - (intptr_t)(at + 5) < -(intptr_t)0x80000000 || (intptr_t)tramp - (intptr_t)(at + 5) > 0x7FFFFFFF)) { VirtualFree(tramp, 0, MEM_RELEASE); tramp = nullptr; }
        }
        if (!tramp) return false;
        tramp[0] = 0x48; tramp[1] = 0xB8;  // mov rax, mine
        memcpy(tramp + 2, &dest, 8);
        tramp[10] = 0xFF; tramp[11] = 0xE0;  // jmp rax
        FlushInstructionCache(GetCurrentProcess(), tramp, 12);
        dest = tramp;
    }
    int32_t r = (int32_t)((intptr_t)dest - (intptr_t)(at + 5));
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    std::vector<HANDLE> held;
    THREADENTRY32 te{}; te.dwSize = sizeof te;
    DWORD self = GetCurrentThreadId();
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (h && SuspendThread(h) != (DWORD)-1) held.push_back(h); else if (h) CloseHandle(h);
    }
    bool ok = writeCall(at, r);
    for (HANDLE h : held) { ResumeThread(h); CloseHandle(h); }
    CloseHandle(snap);
    return ok;
}
static void hkDetailCopy(uintptr_t src, uintptr_t mask, uintptr_t dst) {
    g_origDetailCopy(src, mask, dst);
    uintptr_t lod = dst + 0x78;
    for (auto& c : g_compHeld) {
        uintptr_t comp = c.load(std::memory_order_relaxed);
        if (comp && lod == comp + 0x98) {  // as a body near the viewer has it (seen in free roam, 2026-12-23: LOD 0, state 0, category 07): the
            wr8(lod, 0);               // people of a clip had state 4 and category 00, which lets no expression run: no hair, no cloth, no face
            wr8(lod + 0x0C, 0);         // comp+0xA4: the state
            wr8(lod + 0x50, 7);         // comp+0xE8: the categories
            return;
        }
    }
}
static void installSkelHook() {
    if (g_skelHookTried) return;
    g_skelHookTried = true;
    g_origDetailCopy = game::fn<DetailCopyFn>(S_DETAIL_COPY.rva);
    // the call of it where a body's detail goes into its animation component: its callee is looked at first
    uint8_t* at = game::base + 0x10E53F6;
    bool ok = false;
    if (game::siteOk(S_DETAIL_COPY) && at[0] == 0xE8 && at + 5 + *(int32_t*)(at + 1) == game::base + S_DETAIL_COPY.rva) ok = redirectCall(0x10E53F6, (void*)&hkDetailCopy);
    logf("the engine's copying of a body's detail into its component: %s", ok ? "its call goes through the mod now" : "not reached (the call is not where it was read to be)");
    MH_STATUS s = game::siteOk(S_SKELETON_LOD) ? MH_CreateHook(game::base + S_SKELETON_LOD.rva, (void*)&hkSkelLod, (void**)&g_origSkelLod) : MH_ERROR_NOT_CREATED;
    if (s == MH_OK) s = MH_EnableHook(game::base + S_SKELETON_LOD.rva);
    logf("the engine's handing of the LOD to a skeleton, hooked: %s", MH_StatusToString(s));
}
static void remember(uintptr_t row) {
    if (!row) return;
    for (auto& r : g_rows) {
        uintptr_t cur = r.load(std::memory_order_relaxed);
        if (cur == row) return;
        if (cur == 0 && r.compare_exchange_strong(cur, row, std::memory_order_relaxed)) return;
    }
}
static void forget(uintptr_t row) {
    for (auto& r : g_rows)
        if (r.load(std::memory_order_relaxed) == row) r.store(0, std::memory_order_relaxed);
}
// The getter made to answer 0 for the records held: what asks the LOD sees the best, not only the job of the expressions
static void hkGetter(uintptr_t row, uint8_t* out) {
    g_origGetter(row, out);
    if (!g_cfg.lodHook || !row) return;
    for (auto& r : g_rows)
        if (r.load(std::memory_order_relaxed) == row) { *out = 0; return; }
}
static void install() {
    if (g_hookTried) return;
    g_hookTried = true;
    MH_STATUS s = MH_CreateHook(game::base + S_LOD_GET.rva, (void*)&hkGetter, (void**)&g_origGetter);
    if (s == MH_OK) s = MH_EnableHook(game::base + S_LOD_GET.rva);
    logf("LOD getter hook: %s", MH_StatusToString(s));
}

// The detail the animation object of a body goes by (its record is the body's less 0x38, the byte at +0x10; the jobs of a pass are
// made by it). Holding it at 0 from the tick took the game down at once (2026-12-23, build 65): with it at 0 the job 0x48B47C0 ran
// for bodies held and went through a list of theirs with a place left empty (larp's crashes.log: 0x4E4D263, a read of 0x18). A
// body's way to that detail is the engine's own, with what it loads for it. Kept as a name for the dev command: it does nothing.
void animLodHold(uintptr_t body) { (void)body; }

bool hold(uintptr_t ped, View& v) {
    View n;
    if (!view(ped, n)) {
        forget(v.row);
        v = {};
        return false;
    }
    uint8_t now = 0;
    if (!rd8(n.comp + 0x98, now)) {
        forget(v.row);
        v = {};
        return false;
    }
    bool was = v.held != 0xFF && v.comp == n.comp;
    n.before = was ? v.before : now;
    n.held = now;
    v = n;
    remember(v.row);
    if (g_cfg.forceUpdate) askUpdate(ped);
    rememberComp(v.comp);
    rememberSkel(v.skelObj, v.comp);
    if (g_cfg.lodAfter) installSkelHook();
    wr8(v.comp + 0x98, 0);
    wr8(v.comp + 0x11C, 0);
    if (g_cfg.lodAfter) { wr8(v.comp + 0xA4, 0); wr8(v.comp + 0xE8, g_cfg.actorCategory); }  // the state and the categories of a body near the viewer (07; the test acat)
    uint8_t flag = 0;
    wr8(v.comp + 0x119, rd8(v.comp + 0x119, flag) ? uint8_t(flag | 8) : uint8_t(8));
    if (g_cfg.lodSkeleton && now != 0) tell(v, 0);  // off by default: the engine's call rebuilds the skeleton, and from the tick thread
    // it stood against the animation jobs (the game stood still as a clip came on stage, 2026-12-23)
    if (g_cfg.lodHook) install();
    return was && now != 0;
}
void release(uintptr_t ped, View& v) {
    if (v.held != 0xFF && v.comp) {
        View n;
        bool same = false;
        __try { same = view(ped, n) && n.comp == v.comp; } __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
        if (same) {  // still the same body: what was before goes back
            uint8_t b = v.before > 4 ? 4 : v.before;
            wr8(v.comp + 0x98, b);
            wr8(v.comp + 0x11C, b);
            tell(v, b);
        }
        forget(v.row);
        forgetComp(v.comp);
        forgetSkel(v.skelObj);
    }
    v = {};
}

// The watch: what the engine does with the detail of the people nearest its viewer, for the log. Every read of a person
// is under a guard: lodwatch faulted on every tick in game (2026-12-23) and the mod stopped.
struct Seen {
    uintptr_t ped = 0;
    float dist = -1.f;
    uint8_t lod = 255, told = 255, state = 0, cat = 0, flags = 0, vis = 0, skel = 255;
    int seen = -2;  // how many frames ago the engine saw it (-1: no record of it)
};
static bool placeOf(uintptr_t ped, V3& pos) {
    Quat q;
    __try { game::transformOf(ped, pos, q); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static uintptr_t stampRecord(uint32_t id) {
    __try { return game::fn<uintptr_t (*)(uint32_t)>(S_VIS_STAMP.rva)(id); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static std::atomic<uint32_t> g_noView{0}, g_fault{0};
static bool examine(uintptr_t ped, float dist, uint32_t frame, Seen& s) {
    __try {
        View v;
        if (!view(ped, v)) { g_noView.fetch_add(1, std::memory_order_relaxed); return false; }
        s = {};
        s.ped = ped;
        s.dist = dist;
        if (!rd8(v.comp + 0x98, s.lod) || !rd8(v.comp + 0x11C, s.told) || !rd8(v.comp + 0xA4, s.state) || !rd8(v.comp + 0xE8, s.cat) || !rd8(v.comp + 0x12, s.flags) || !rd8(ped + 0xB8, s.vis)) {
            g_fault.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        uintptr_t sk = 0;
        if (v.skelObj) game::safeRead((void*)(v.skelObj + 0x60), &sk, 8);  // what 6F6AD0 takes for the skeleton; guarded here
        s.skel = 255;
        if (sk) game::safeRead((void*)(sk + 0x1DF), &s.skel, 1);
        uintptr_t t = stampRecord(game::rd<uint32_t>(ped + 0x9C));
        s.seen = -1;
        if (t) {
            uint32_t at = 0;
            if (game::safeRead((void*)(t + 0x2C), &at, 4)) s.seen = (int32_t)(frame - at);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_fault.fetch_add(1, std::memory_order_relaxed); return false; }
}
static bool viewerPos(float* out) {
    uint8_t b[16];
    if (!game::safeRead(game::base + 0xA02CF70, b, 16)) return false;
    float f[4];
    int16_t sec[4];
    memcpy(f, b, 16);
    memcpy(sec, b + 12, 4);
    out[0] = f[0] + 32.f * sec[0];
    out[1] = f[1] + 32.f * sec[1];
    out[2] = f[2];
    out[3] = 0;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
static bool frameNow(uint32_t& out);
static void wr32(uintptr_t p, uint32_t v) {
    __try { *reinterpret_cast<volatile uint32_t*>(p) = v; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void seen(uintptr_t ped) {
    uint32_t frame = 0;
    if (!frameNow(frame)) return;
    __try {
        uintptr_t t = stampRecord(game::rd<uint32_t>(ped + 0x9C));
        if (t) wr32(t + 0x2C, frame);  // the record in which the engine stamps the frame a body was last seen in
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static bool frameNow(uint32_t& out) {
    __try { out = game::rd<uint32_t>((uintptr_t)game::base + 0xABBEEF40); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// ---- who writes the LOD byte: a hardware breakpoint on the byte (write, one byte) on every thread of the game, and the
// places in the engine it is written from (the instruction and the return addresses on the stack)
struct Writer { uintptr_t rip; uint32_t n; uint32_t values[8]; uintptr_t stack[6]; };
static Writer g_writers[24];
static std::atomic<uint32_t> g_writerN{0};
static std::atomic<bool> g_bpOn{false};
static std::atomic<uintptr_t> g_bpAddr{0};
static void noteWriter(uintptr_t rip, uintptr_t* rsp) {
    for (uint32_t i = 0; i < g_writerN.load(std::memory_order_relaxed); i++)
        if (g_writers[i].rip == rip) { g_writers[i].n++; uint8_t v = 0; if (rd8(g_bpAddr.load(std::memory_order_relaxed), v) && v < 8) g_writers[i].values[v]++; return; }
    uint32_t i = g_writerN.fetch_add(1, std::memory_order_relaxed);
    if (i >= 24) return;
    g_writers[i].rip = rip;
    g_writers[i].n = 1;
    for (auto& v : g_writers[i].values) v = 0;
    { uint8_t v = 0; if (rd8(g_bpAddr.load(std::memory_order_relaxed), v) && v < 8) g_writers[i].values[v]++; }
    uintptr_t base = (uintptr_t)game::base, k = 0;
    for (uintptr_t j = 0; j < 400 && k < 6; j++) {  // the return addresses on the stack: what in the engine led here
        uintptr_t v = 0;
        if (game::safeRead(rsp + j * 8, &v, 8) && v >= base + 0x1000 && v < base + 0x5F40000) g_writers[i].stack[k++] = v - base;
    }
    for (; k < 6; k++) g_writers[i].stack[k] = 0;
}
static LONG CALLBACK onBreak(PEXCEPTION_POINTERS ep) {
    CONTEXT* c = ep->ContextRecord;
    if (!g_bpOn.load(std::memory_order_relaxed) || ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(c->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
    c->Dr6 = 0;
    c->EFlags |= 1u << 16;  // resumed: the write goes on, not caught again
    __try { noteWriter((uintptr_t)c->Rip, (uintptr_t*)c->Rsp); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return EXCEPTION_CONTINUE_EXECUTION;
}
static void breakpointThreads(uintptr_t addr, bool on) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{}; te.dwSize = sizeof te;
    DWORD self = GetCurrentThreadId();
    int n = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == self) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        if (SuspendThread(h) != (DWORD)-1) {
            CONTEXT c{}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(h, &c)) {
                if (on) { c.Dr0 = addr; c.Dr7 = (c.Dr7 & ~0xF0003ULL) | 1 | (3ULL << 16); c.Dr6 = 0; }
                else { c.Dr7 &= ~1ULL; c.Dr0 = 0; }
                SetThreadContext(h, &c);
                n++;
            }
            ResumeThread(h);
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    logf("the breakpoint on the LOD byte %s on %d threads", on ? "set" : "taken off", n);
}
static void* g_bpHandler = nullptr;
void writers(float seconds) {
    logf("lodw: off (the hardware breakpoint on every thread took the game down twice, 2026-12-23)");
    return;
    static double until = 0;
    if (until) {  // off
        g_bpOn = false;
        breakpointThreads(g_bpAddr, false);
        until = 0;
        return;
    }
    uintptr_t addr = 0, comp = 0;
    for (int i = 0; i < 256 && !addr; i++) {
        uintptr_t sk = g_skelOf[i].load(std::memory_order_relaxed);
        comp = g_compOf[i].load(std::memory_order_relaxed);
        if (comp) { uint8_t v = 0; if (rd8(comp + 0x98, v)) addr = comp + 0x98; }  // a body held
    }
    for (int i = 0; i < 256 && !addr; i++) { comp = g_compOf[i].load(std::memory_order_relaxed); if (comp) addr = comp + 0x98; }
    if (!addr) { logf("lodw: no body is held now"); return; }
    g_writers[0] = {};
    for (auto& w : g_writers) { w.rip = 0; w.n = 0; }
    g_writerN = 0;
    g_bpAddr = addr;
    if (!g_bpHandler) g_bpHandler = AddVectoredExceptionHandler(1, &onBreak);
    g_bpOn = true;
    breakpointThreads(addr, true);
    until = nowSec() + seconds;
    uint8_t lod = 255;
    rd8(addr, lod);
    logf("lodw: every write to the LOD byte of a held body (component %p, now %d) is caught for %.0f s", (void*)(addr - 0x98), (int)lod, seconds);
    double end = until;
    auto t = std::thread([end] {  // ends by itself
        while (nowSec() < end) Sleep(20);
        if (g_bpOn.exchange(false)) {
            breakpointThreads(g_bpAddr, false);
            uint32_t n = std::min<uint32_t>(g_writerN.load(), 24);
            for (uint32_t i = 0; i < n && g_writers[i].n; i++) {
                char st[96];
                int k = 0;
                for (int j = 0; j < 6 && g_writers[i].stack[j]; j++) k += snprintf(st + k, sizeof st - k, "%s%X", j ? " " : "", (unsigned)g_writers[i].stack[j]);
                char vals[64];
                int m = 0;
                for (int v = 0; v < 8; v++)
                    if (g_writers[i].values[v]) m += snprintf(vals + m, sizeof vals - m, "%s%d×%u", m ? " " : "", v, g_writers[i].values[v]);
                logf("lodw: %u writes from game+%X (%s); the stack leads back through: %s", g_writers[i].n, (unsigned)(g_writers[i].rip - (uintptr_t)game::base), vals, st);
            }
            logf("lodw: done, %u places", n);
        }
    });
    t.detach();
}
// ---- a guard page over a buffer (the dev command "gtrace"): every access to its page, by any thread, is caught with the
// instruction and the return addresses on the stack. No thread is stopped for it: the page guard is re-armed from a single step
// after the instruction (the hardware breakpoints on every thread took the game down, 2026-12-23).
struct Hit { std::atomic<uintptr_t> rip{0}; std::atomic<uint32_t> n{0}; std::atomic<uint32_t> kind{0}; uintptr_t stack[6]; };
static Hit g_hits[64];
static std::atomic<uint32_t> g_hitN{0};
static std::atomic<uintptr_t> g_guardPage{0};
static std::atomic<uint32_t> g_guardOld{0};
static std::atomic<bool> g_guardOn{false};
static thread_local bool tl_rearm = false;
static void noteHit(CONTEXT* c, uint32_t kind) {
    uintptr_t rip = (uintptr_t)c->Rip;
    uint32_t n = g_hitN.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < n; i++)
        if (g_hits[i].rip.load(std::memory_order_relaxed) == rip) { g_hits[i].n.fetch_add(1, std::memory_order_relaxed); return; }
    uint32_t i = g_hitN.fetch_add(1, std::memory_order_relaxed);
    if (i >= 64) return;
    uintptr_t base = (uintptr_t)game::base, k = 0;
    for (uintptr_t j = 0; j < 300 && k < 6; j++) {
        uintptr_t v = 0;
        if (game::safeRead((void*)(c->Rsp + j * 8), &v, 8) && v >= base + 0x1000 && v < base + 0x5F40000) g_hits[i].stack[k++] = v - base;
    }
    for (; k < 6; k++) g_hits[i].stack[k] = 0;
    g_hits[i].kind = kind;
    g_hits[i].n = 1;
    g_hits[i].rip = rip;
}
static LONG CALLBACK onGuard(PEXCEPTION_POINTERS ep) {
    EXCEPTION_RECORD* er = ep->ExceptionRecord;
    CONTEXT* c = ep->ContextRecord;
    if (er->ExceptionCode == STATUS_GUARD_PAGE_VIOLATION) {
        uintptr_t page = g_guardPage.load(std::memory_order_relaxed);
        if (!page || er->ExceptionInformation[1] < page || er->ExceptionInformation[1] >= page + 0x1000) return EXCEPTION_CONTINUE_SEARCH;
        if (g_guardOn.load(std::memory_order_relaxed)) {
            __try { noteHit(c, (uint32_t)er->ExceptionInformation[0]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        c->EFlags |= 0x100;  // one instruction on, then a single step: there the guard is put back
        tl_rearm = true;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (er->ExceptionCode == EXCEPTION_SINGLE_STEP && tl_rearm) {
        tl_rearm = false;
        c->EFlags &= ~0x100u;
        DWORD old = 0;
        VirtualProtect((void*)g_guardPage.load(std::memory_order_relaxed), 0x1000, g_guardOld.load(std::memory_order_relaxed) | PAGE_GUARD, &old);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static void* g_guardHandler = nullptr;
void guardTrace(uintptr_t at, float seconds) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t page = at & ~(uintptr_t)(si.dwPageSize - 1);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery((void*)page, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE) { logf("gtrace: the page of %p is not a private page in use", (void*)at); return; }
    if (!g_guardHandler) g_guardHandler = AddVectoredExceptionHandler(1, &onGuard);
    for (auto& h : g_hits) { h.rip = 0; h.n = 0; }
    g_hitN = 0;
    DWORD old = 0;
    if (!VirtualProtect((void*)page, si.dwPageSize, PAGE_READWRITE, &old) || !old || (old & 0xFF) == PAGE_NOACCESS || (old & 0xFF) == PAGE_EXECUTE) { logf("gtrace: the page of %p is not to be read and written (%X)", (void*)at, old); return; }
    g_guardPage = page;
    g_guardOld = old;
    g_guardOn = true;
    VirtualProtect((void*)page, si.dwPageSize, old | PAGE_GUARD, &old);
    logf("gtrace: every access to the page of %p (from %p) is caught for %.0f s", (void*)at, (void*)page, (double)seconds);
    std::thread([page, seconds, si] {
        Sleep((DWORD)(seconds * 1000));
        if (!g_guardOn.exchange(false)) return;
        DWORD back = 0;
        VirtualProtect((void*)page, si.dwPageSize, g_guardOld.load(), &back);
        uint32_t n = std::min<uint32_t>(g_hitN.load(), 64);
        logf("gtrace: done, %u instructions touched the page", n);
        for (uint32_t i = 0; i < n && g_hits[i].rip.load(); i++) {
            char st[96];
            int k = 0;
            for (int j = 0; j < 6 && g_hits[i].stack[j]; j++) k += snprintf(st + k, sizeof st - k, "%s%X", j ? " " : "", (unsigned)g_hits[i].stack[j]);
            uintptr_t rip = g_hits[i].rip.load();
            bool inImage = rip >= (uintptr_t)game::base + 0x1000 && rip < (uintptr_t)game::base + 0x5F40000;
            char where[48];
            if (inImage) snprintf(where, sizeof where, "game+%X", (unsigned)(rip - (uintptr_t)game::base)); else snprintf(where, sizeof where, "another module (%p)", (void*)rip);
            logf("gtrace: %s x%u from %s; the stack leads back through: %s", g_hits[i].kind.load() == 0 ? "a read " : g_hits[i].kind.load() == 1 ? "a write" : "an execute", g_hits[i].n.load(), where, st);
        }
    }).detach();
}
static int g_watchN = 0;
static Seen g_seen[32];
void watch(int n) {
    g_watchN = std::clamp(n, 0, 32);
    for (auto& s : g_seen) s = {};
    logf("the detail of the %d people nearest the viewer is logged as it changes (lodwatch 0: off)", g_watchN);
}
void tick() {
    if (g_watchN <= 0) return;
    static double last = 0;
    if (nowSec() - last < 0.1) return;
    last = nowSec();
    float viewer[4];
    static bool saidViewer = false;
    bool gotViewer = viewerPos(viewer);
    if (!gotViewer && !saidViewer) { saidViewer = true; logf("lodwatch: the viewer's position could not be read (the engine's function faulted)"); }
    if (!gotViewer) return;
    static std::vector<std::pair<float, uintptr_t>> near_;  // the tick thread's own
    near_.clear();
    for (uintptr_t p : game::live(game::Pool::Ped)) {
        V3 pos;
        if (!placeOf(p, pos)) continue;
        near_.emplace_back(length(pos - V3{viewer[0], viewer[1], viewer[2]}), p);
    }
    std::sort(near_.begin(), near_.end());
    if (near_.size() > (size_t)g_watchN) near_.resize((size_t)g_watchN);
    uint32_t frame = 0;
    if (!frameNow(frame)) return;
    static double began = 0;
    static bool said = false;
    if (!began) began = nowSec();
    if (!said && nowSec() - began > 1.5) {
        said = true;
        logf("lodwatch: the viewer at %.1f %.1f %.1f; %zu people near enough to be looked at, %u without the component, %u reads faulted", viewer[0], viewer[1], viewer[2], near_.size(), g_noView.load(), g_fault.load());
    }
    for (auto& [dist, ped] : near_) {
        Seen s;
        if (!examine(ped, dist, frame, s)) continue;
        Seen* old = nullptr;
        for (auto& o : g_seen)
            if (o.ped == ped) { old = &o; break; }
        if (!old)
            for (auto& o : g_seen)
                if (!o.ped) { old = &o; break; }
        if (!old) continue;
        bool fresh = old->ped != ped;
        bool seenNow = s.seen <= 1, seenOld = old->seen <= 1;
        if (fresh || s.lod != old->lod || s.told != old->told || s.skel != old->skel || s.vis != old->vis || seenNow != seenOld || std::abs(s.dist - old->dist) >= 10.f) {
            logf("detail: person %p, %.0f m from the viewer: LOD %d (handed %d, the skeleton's %d), state %d, category %02X, flags %02X; seen %d frames ago, visible byte %d",
                 (void*)ped, dist, (int)s.lod, (int)s.told, (int)s.skel, (int)s.state, (int)s.cat, (int)s.flags, s.seen, (int)s.vis);
        }
        *old = s;
    }
}
}  // namespace lod
