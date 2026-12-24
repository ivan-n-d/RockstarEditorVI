// What a person wears, kept by the game and put on a stand-in, the way ViceHook's outfitSave and outfitApply do it
// (MIT; the natives and the request function were found with VISE). VI_CREATE_OUTFIT_COLLECTION gives a collection and
// VI_COPY_PED_TO_COLLECTION fills it from a person; later the game is asked to load the collection's look (an engine
// function, recognised by its first bytes), COLLECTION_APPEARANCE gives that look, REQUEST_LOADED says when it is there
// (a frame or a few), and the apply-item-to-ped native puts it on a ped. All of it works in the run of the game the
// collection was made in only: the number of one saved in a file would mean anything in another.
#include "studio.h"
#include "sites.h"
#include <mutex>
#include <map>

namespace look {
using namespace game;

bool ready() {
    static int s = 0;
    if (!s) { s = siteOk(S_OUTFIT_REQUEST) ? 1 : -1; }
    return s > 0;
}

// The person's appearance component, the way the copy native's core looks it up first; 0 where there is none
static uintptr_t appearanceOf(uintptr_t ped) {
    static int known = -1;
    if (known < 0) known = siteOk(S_PED_APPEARANCE);
    if (!known || !ped) return 0;
    __try { return fn<uintptr_t (*)(uint32_t)>(S_PED_APPEARANCE.rva)(rd<uint32_t>(ped + 0x9C)); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

uint32_t save(uintptr_t ped) {
    if (!ready() || !appearanceOf(ped)) return 0;  // one without an appearance component yet (not there, low detail): the native would write through nothing
    if (!nativeHandler(N::OUTFIT_MAKE) || !nativeHandler(N::OUTFIT_COPY_PED)) return 0;
    Ent h = handleOf(ped);
    if (!h) return 0;
    uint32_t c = call<uint32_t>(N::OUTFIT_MAKE);
    if (!c || (c & 0xFFFF) == 0xFFFF) return 0;  // 0xFFFF at the end is the game's "none"
    if (!call<bool>(N::OUTFIT_COPY_PED, h, c)) { call(N::OUTFIT_RELEASE, c); return 0; }
    return c;
}

// The collections made so far, by the clip they were made for and its tracks' order: a collection's number is good in the run of the
// game it was made in, and not written to a file, so the editor is given them back whenever the clip is read again in that run (seen
// in game on 2026-12-22: a clip opened a second time dressed nobody, for it came from its file). Kept until the game is left.
static std::mutex g_mutex;
static std::map<std::string, std::vector<uint32_t>> g_session;

void keep(const std::string& clip, const Clip& c) {
    std::lock_guard<std::mutex> l(g_mutex);
    std::vector<uint32_t>& v = g_session[clip];
    v.clear();
    for (const auto& t : c.tracks) v.push_back(t.outfit);
}
void recall(Clip& c) {
    if (c.session != sessionId()) return;
    std::lock_guard<std::mutex> l(g_mutex);
    auto i = g_session.find(c.id);
    if (i == g_session.end()) return;
    size_t n = std::min(i->second.size(), c.tracks.size());
    size_t back = 0;
    for (size_t k = 0; k < n; k++)
        if (i->second[k] && !c.tracks[k].type) c.tracks[k].outfit = i->second[k], back++;
    if (back) logf("what they wore: given back to \"%s\" for %zu people (kept since it was recorded)", c.id.c_str(), back);
}

void begin(Dress& d, uint32_t outfit) {
    d = {};
    if (!ready() || !outfit || !nativeHandler(N::OUTFIT_LOOK) || !nativeHandler(N::OUTFIT_LOADED) || !nativeHandler(N::OUTFIT_WEAR)) return;
    d.outfit = outfit;
    d.at = nowSec();
    __try {  // first the load of the collection's look: bool request(collection, owner, onLoaded, onFailed), owner 6 as the game's script-side loads pass it; no callbacks: 32 zero bytes each
        alignas(32) static const uint8_t none[32] = {};
        d.asked = fn<bool (*)(uint32_t, uint8_t, const void*, const void*)>(S_OUTFIT_REQUEST.rva)(outfit, 6, none, none);
    } __except (EXCEPTION_EXECUTE_HANDLER) { d.asked = false; }
    Ent look = call<Ent>(N::OUTFIT_LOOK, outfit);  // then the look: 12 bytes of it; the game leaves the rest of the cells as it was
    d.item.a = look.a;
    d.item.b = look.b & 0xFFFFFFFFull;
    if (!d.item.a && !d.item.b) { d.state = -1; return; }
    d.state = 1;
}

// Each tick: true on the tick a stand-in is dressed (3) or given up (-1), false while it goes on.
bool step(Dress& d, Ent ped) {
    if (d.state == 2) {  // put on: the ped's look is rebuilt a frame or two later
        if (nowSec() - d.at <= 0.2) return false;
        d.state = 3;
        return true;
    }
    if (d.state != 1) return false;
    double now = nowSec();
    if (now - d.at > (d.asked ? 5 : 1)) { d.state = -1; return true; }  // loaded in 1 to 4 frames in VISE's tests; one not asked for loads in no time or never
    if (!call<bool>(N::OUTFIT_LOADED, d.item.a, d.item.b)) return false;
    bool on = call<bool>(N::OUTFIT_WEAR, ped, d.item, (uint64_t)0);
    d.at = now;
    d.state = on ? 2 : -1;
    return !on;
}
int released() { return 0; }

// ---- what a person wears, piece by piece (clips of version 12) -----------------------------------------------------------------
// As ViceHook's pedWornKeys does it (MIT). The look object of a person by the id at +0x9C (ViceHook's "metaped") holds a count at
// +0x160 and, from +0x168, blocks of three entries of 0x28 bytes: an entry's first qword is the piece's definition (+0x50 its item,
// +0x54 its category), and at +8 a record. A piece's key is 12 bytes that start with the item and end in 0xFF: in the record's first
// 0x20 bytes, or made by the game's key builder (the item, the body's gender, the record's pack) with byte 10 = 0x0F, as the game's
// own equip asks. A key is good in any run of the game, where a collection's number is not. Every read under a guard.
struct Slice { const uint32_t* categories; uint32_t count, reserved; };
static bool sites() {
    static int ready = -1;
    if (ready < 0) ready = siteOk(S_METAPED) && siteOk(S_ITEM_KEY) ? 1 : 0;
    return ready != 0;
}
static bool sites2() {
    static int ready = -1;
    if (ready < 0) ready = sites() && siteOk(S_METAPED_REMOVE) && siteOk(S_ASSET_RESIDENT) && siteOk(S_ASSET_REQUEST) && nativeHandler(N::OUTFIT_WEAR) ? 1 : 0;
    return ready != 0;
}
static int readWorn(uintptr_t ped, std::vector<WornKey>& out) {  // the reading itself: called under a guard
    uint32_t ecs = rd<uint32_t>(ped + 0x9C);
    uintptr_t meta = fn<uintptr_t (*)(uint32_t)>(S_METAPED.rva)(ecs);
    if (!meta) return 0;
    uint32_t count = rd<uint32_t>(meta + 0x160);
    if (count > 512) return -1;
    uintptr_t model = rd<uintptr_t>(ped + 0x20);
    uint32_t g = model >= 0x10000 ? rd<uint32_t>(model + 0x264) : 0;
    uint32_t gender = g != 0 && g != 0xF6A70676u ? 1u : 0u;
    for (uint32_t i = 0; i < count; i++) {
        uintptr_t block = rd<uintptr_t>(meta + 0x168 + (uintptr_t)(i / 3) * 8);
        uintptr_t entry = block + (uintptr_t)(i % 3) * 0x28;
        uintptr_t def = rd<uintptr_t>(entry), record = rd<uintptr_t>(entry + 8);
        uint32_t item = rd<uint32_t>(def + 0x50);
        WornKey k{};
        k.category = rd<uint32_t>(def + 0x54);
        bool has = false;
        for (uint32_t at = 0; record >= 0x10000 && at <= 0x20 && !has; at += 4)
            if (rd<uint32_t>(record + at) == item && *(const uint8_t*)(record + at + 11) == 0xFF) { memcpy(k.key, (const void*)(record + at), 12); has = true; }
        if (!has && item) {
            uint32_t pack = record >= 0x10000 ? rd<uint32_t>(record + 4) : 0;
            alignas(16) uint8_t o[16] = {};
            fn<void (*)(uint8_t*, uint32_t, uint32_t, uint32_t)>(S_ITEM_KEY.rva)(o, item, gender, pack);
            o[10] = 0x0F;
            if (*(uint32_t*)o == item && o[11] == 0xFF) { memcpy(k.key, o, 12); has = true; }
        }
        if (has) out.push_back(k);
    }
    return (int)count;
}
int worn(uintptr_t ped, std::vector<WornKey>& out) {
    out.clear();
    if (!ped || !sites()) return -1;
    int n = -1;
    __try { n = readWorn(ped, out); } __except (EXCEPTION_EXECUTE_HANDLER) { n = -1; }
    if (n < 0) out.clear();
    return n;
}
// The engine's calls of the dressing by keys, each under a guard of its own (a function with a guard holds no object to destroy)
static int assetResident(const uint8_t* key) {
    __try { return fn<bool (*)(const uint8_t*)>(S_ASSET_RESIDENT.rva)(key) ? 1 : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static bool removeCategories(uintptr_t ped, const Slice* s) {
    __try { fn<void (*)(uintptr_t, const Slice*, void*, uint8_t)>(S_METAPED_REMOVE.rva)(ped, s, nullptr, 0x1D); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static bool assetRequest(uint8_t* out, const uint8_t* key, uintptr_t ped) {
    __try {
        V3 p;
        Quat q;
        transformOf(ped, p, q);
        alignas(16) uint8_t none[64] = {};
        alignas(16) float pos[4] = {p.x, p.y, p.z, 0.f};
        fn<void* (*)(uint8_t*, const uint8_t*, uint32_t, const float*, const void*, const void*)>(S_ASSET_REQUEST.rva)(out, key, 0, pos, none, none + 32);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// With the test "okeys": a stand-in of a clip of another session, dressed by the keys of the recording's pieces, as ViceHook's
// pedWornEquip does it. First its own pieces of the categories the recording has come off (the game's own removal), then each piece
// of the recording: its asset asked for until the game has it, and the apply-item-to-ped native. One piece a tenth of a second: the
// look is rebuilt a frame or two after each. 0 while it goes on, 1 dressed, -1 given up (twelve seconds at the most).
// A piece off a person by its item: the game's own taking off (ViceHook's pedWornRemove)
static bool removeItem(uintptr_t ped, uint32_t item) {
    __try { fn<void (*)(uint32_t, uint32_t, uint32_t)>(S_METAPED_REMOVE_ITEM.rva)(rd<uint32_t>(ped + 0x9C), item, 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
constexpr size_t kLeastPieces = 8;  // fewer in the recording: the look is the model's own (a body of 90 to 145 bones has two to six), and the stand-in has that model
// With the test "okeys": a stand-in of a clip of another session, dressed by the keys of the recording's pieces, as ViceHook's pedWornEquip
// does it. First its own pieces that the recording has not are taken off, one at a time (in build 82 the pieces of whole categories were
// cleared at once and a body whose look is its model's came out naked: the user, 2026-12-24); then each piece of the recording it does
// not wear yet: its asset asked for until the game has it, and the apply-item-to-ped native. One piece a tenth of a second: the look
// is rebuilt a frame or two after each. A piece the native was asked for five times and that is not worn is left. 0 while it goes on,
// 1 dressed, -1 given up (forty seconds at the most). Build 84: the assets of all the pieces are asked for at once (askedAt), while
// its own pieces come off; each piece's tries are kept by themselves (pieceTries).
int byKeys(Keys& k, uintptr_t ped, const std::vector<WornKey>& want) {
    if (k.state == 1) {
        k.state = sites2() && siteOk(S_METAPED_REMOVE_ITEM) ? 2 : -1;
        k.t0 = nowSec();
        if (k.state == 2 && want.size() < kLeastPieces) { k.state = 3; return 1; }  // the stand-in is as its model has it
    }
    if (k.state != 2) return k.state == 3 ? 1 : -1;
    double now = nowSec();
    if (now - k.t0 > 40) { k.state = -1; return -1; }
    if (now - k.done < 0.1) return 0;
    std::vector<WornKey> mine;
    if (worn(ped, mine) < 0) { k.state = -1; return -1; }  // what it wears now: the item in the first four bytes of each key
    if (k.askedAt.size() != want.size()) { k.askedAt.assign(want.size(), -1e9); k.pieceTries.assign(want.size(), 0); }
    std::vector<uint8_t> there(want.size(), 0);
    for (size_t i = 0; i < want.size(); i++) {  // (build 84) the assets of all the pieces it does not wear yet are asked for at once, its own pieces coming off meanwhile: one asked for after another took about a second each (person 1 of the clip of 00:36: 16 asks, 19.8 s; "very slowly", the user)
        bool wears = false;
        for (const WornKey& m : mine) wears |= memcmp(m.key, want[i].key, 4) == 0;
        if (wears || k.pieceTries[i] >= 5) continue;
        alignas(16) uint8_t key[16] = {};
        memcpy(key, want[i].key, 12);
        int resident = assetResident(key);
        if (resident < 0) { k.state = -1; return -1; }
        there[i] = (uint8_t)resident;
        if (!resident && now - k.askedAt[i] >= 1) {  // asked for again a second on, until the game has it
            k.askedAt[i] = now;
            k.asked = now;
            k.asks++;
            alignas(16) uint8_t out[16] = {};
            if (!assetRequest(out, key, ped)) { k.state = -1; return -1; }
        }
    }
    for (const WornKey& m : mine) {  // its own pieces the recording has not: one off at a time, a quarter of a second between (the look is rebuilt)
        uint32_t item;
        memcpy(&item, m.key, 4);
        bool recorded = false;
        for (const WornKey& w : want) recorded |= memcmp(w.key, m.key, 4) == 0;
        if (recorded) continue;
        if (k.at == (size_t)item && k.tries >= 3) continue;  // asked off three times and still worn: left on
        if (!removeItem(ped, item)) { k.state = -1; return -1; }
        if (k.at != (size_t)item) { k.at = (size_t)item; k.tries = 0; }
        k.tries++;
        k.done = now + 0.15;
        k.removed++;
        k.waiting = item;
        return 0;
    }
    for (size_t i = 0; i < want.size(); i++) {
        if (k.pieceTries[i] >= 5) continue;  // asked for five times and not worn: left
        bool wears = false;
        for (const WornKey& m : mine) wears |= memcmp(m.key, want[i].key, 4) == 0;
        if (wears) continue;
        uint32_t item;
        memcpy(&item, want[i].key, 4);
        k.waiting = item;
        if (!there[i]) return 0;  // the game has its asset not yet
        uint64_t lo, hi;
        memcpy(&lo, want[i].key, 8);
        memcpy(&hi, want[i].key + 8, 4);
        bool on = call<bool>(N::OUTFIT_WEAR, handleOf(ped), game::Ent{lo, hi}, (uint64_t)1);  // apply-item-to-ped: the piece by its key, the flag 1 as the game's own equip passes it
        k.done = now;
        k.at = i;
        k.given++;
        k.pieceTries[i]++;
        k.tries = k.pieceTries[i];
        if (!on) k.refused++;
        if (k.pieceTries[i] >= 5) k.unworn++;
        return 0;
    }
    k.state = 3;
    k.waiting = 0;
    return 1;
}

// The dev command "outfit" ("look" is the mouse look of the tests): what save gives for one person, step by step, and the collection given back at once: a try of the
// natives on one person before a recording asks them for everybody near the camera.
void tryOne(uintptr_t ped) {
    if (!ready()) { logf("outfit: this build's request function is not recognised: outfits stay off"); return; }
    uintptr_t look = appearanceOf(ped);
    Ent h = handleOf(ped);
    logf("outfit: person %p: appearance component %s, handle %s", (void*)ped, look ? "there" : "none: not asked, the copy native would write through nothing", h ? "yes" : "none");
    if (!look || !h || !nativeHandler(N::OUTFIT_MAKE) || !nativeHandler(N::OUTFIT_COPY_PED)) return;
    uint32_t c = call<uint32_t>(N::OUTFIT_MAKE);
    logf("outfit: the game gave collection 0x%08X", c);
    if (!c || (c & 0xFFFF) == 0xFFFF) return;
    bool copied = call<bool>(N::OUTFIT_COPY_PED, h, c);
    Ent item = call<Ent>(N::OUTFIT_LOOK, c);
    logf("outfit: what it wears copied: %d; the collection's look %016llX %08X, loaded %d", (int)copied, (unsigned long long)item.a, (unsigned)item.b,
         nativeHandler(N::OUTFIT_LOADED) ? (int)call<bool>(N::OUTFIT_LOADED, item.a, item.b & 0xFFFFFFFFull) : -1);
    if (nativeHandler(N::OUTFIT_RELEASE)) call(N::OUTFIT_RELEASE, c);
    logf("outfit: the collection given back");
}
}  // namespace look
