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
