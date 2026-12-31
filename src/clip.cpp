#include "clip.h"
#include <fstream>
#include <sstream>

const char* const kBlendNames[kBlends] = {"None", "Linear", "Smooth", "Ease In / Out"};
const char* const kShakeNames[kShakes] = {"None", "Handheld", "Vehicle", "Explosion", "Drunk"};

std::string fmtTime(float s) {
    s = std::max(0.f, s);
    int cs = (int)std::lround(s * 100);
    char b[32];
    snprintf(b, sizeof b, "%02d:%02d.%02d", cs / 6000, cs / 100 % 60, cs % 100);
    return b;
}
std::string safeName(std::string s) {
    for (char& c : s) if (strchr("<>:\"/\\|?*=[]", c) || (unsigned char)c < 32) c = '_';
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s.empty() ? "Untitled" : s;
}

// ---- tracks -----------------------------------------------------------------------------------------------
static Quat near4(Quat a, Quat ref) { return a.x * ref.x + a.y * ref.y + a.z * ref.z + a.w * ref.w < 0 ? Quat{-a.x, -a.y, -a.z, -a.w} : a; }
template <class K> static size_t upper(const std::vector<K>& v, float t) {
    return std::upper_bound(v.begin(), v.end(), t, [](float a, const K& b) { return a < b.t; }) - v.begin();
}
// Through the places, not in straight lines from one to the next: those are some 30 ms apart, and a kink at each shows.
static bool warp(V3 a, V3 b, float dt) { return length(b - a) > 8.f + 120.f * dt; }
template <class K> static void between(const std::vector<K>& v, size_t b, float t, V3& p, Quat& q) {
    const K &k0 = v[b - 1], &k1 = v[b];
    float h = std::max(1e-5f, k1.t - k0.t), f = (t - k0.t) / h, f2 = f * f, f3 = f2 * f;
    Quat q1 = near4(k1.q, k0.q);
    auto sub = [](Quat a, Quat c, float s) { return Quat{(a.x - c.x) * s, (a.y - c.y) * s, (a.z - c.z) * s, (a.w - c.w) * s}; };
    auto mix = [](Quat a, float x, Quat c, float y) { return Quat{a.x * x + c.x * y, a.y * x + c.y * y, a.z * x + c.z * y, a.w * x + c.w * y}; };
    V3 s = (k1.p - k0.p) * (1 / h), m0 = s, m1 = s;
    Quat r = sub(q1, k0.q, 1 / h), n0 = r, n1 = r;
    auto close = [](const K& a, const K& c) { float d = c.t - a.t; return d > 1e-5f && d < 0.25f && !warp(a.p, c.p, d); };
    // One-sided tangents, weighted by the intervals: the tangent at k0 is the blend of the secant of this
    // interval and the slope from the key before, with the weight h / (g + h) on the one-sided slope. That
    // keeps the curve C1 at the key (the old code had it), and the blend is the one that does not overshoot
    // by the whole interval (00:36, clip 00:17.25: the body at 17.0 to 17.5 drawn 0.19 m off, the next
    // tick 0.0). The symmetric Catmull-Rom tangent (next - prev) / (g + h) is the average of the two
    // one-sided slopes, but the selftest measured it as a speed jump of 7.1 m/s of 30 on the same test
    // that the one-sided blend passed at 0.09: the tangent must be taken from the side the interval
    // belongs to, not from both neighbours, because the keys before and after are not of the same motion
    // (a body thrown, a seat taken). Where a neighbour is missing or far, the tangent falls back to the
    // secant of this interval, as before.
    if (b >= 2 && close(v[b - 2], k0)) {
        float g = k0.t - v[b - 2].t, w = h / (g + h);
        m0 = lerp(s, (k0.p - v[b - 2].p) * (1 / g), w);
        n0 = mix(r, 1 - w, sub(k0.q, near4(v[b - 2].q, k0.q), 1 / g), w);
    }
    if (b + 1 < v.size() && close(k1, v[b + 1])) {
        float g = v[b + 1].t - k1.t, w = h / (g + h);
        m1 = lerp(s, (v[b + 1].p - k1.p) * (1 / g), w);
        n1 = mix(r, 1 - w, sub(near4(v[b + 1].q, q1), q1, 1 / g), w);
    }
    float a0 = 2 * f3 - 3 * f2 + 1, a1 = (f3 - 2 * f2 + f) * h, a2 = -2 * f3 + 3 * f2, a3 = (f3 - f2) * h;
    p = k0.p * a0 + m0 * a1 + k1.p * a2 + m1 * a3;
    q = normalize(mix(mix(k0.q, a0, n0, a1), 1, mix(q1, a2, n1, a3), 1));
}
bool Track::at(float t, V3& p, Quat& q) const {
    if (x.empty()) return false;
    float a = std::min(from, x.front().t < 0.3f ? 0 : x.front().t - 0.05f);  // the first places are known a few frames into a recording
    if (t < a || t > std::max(to, x.back().t + 0.1f)) return false;
    size_t b = upper(x, t);
    if (b == 0) { p = x.front().p + vIn * (t - x.front().t); q = x.front().q; return true; }
    if (b == x.size()) { p = x.back().p + vOut * (t - x.back().t); q = x.back().q; return true; }
    const XKey &k0 = x[b - 1], &k1 = x[b];
    if (k1.t - k0.t > 1.f) {  // it was gone in between, or just not looked at
        if (type != 1 || length(k1.p - k0.p) > 0.3f) return false;
        p = k0.p; q = k0.q;
        return true;
    }
    if (warp(k0.p, k1.p, k1.t - k0.t)) { const XKey& k = t - k0.t < k1.t - t ? k0 : k1; p = k.p; q = k.q; return true; }
    between(x, b, t, p, q);
    return true;
}
CamPose Clip::gameCam(float t) const {
    CamPose c;
    if (cam.empty()) return c;
    size_t b = upper(cam, t);
    if (b == 0 || b == cam.size()) { const CamKey& k = b ? cam.back() : cam.front(); return {k.p, k.q, k.fov, 0}; }
    const CamKey &k0 = cam[b - 1], &k1 = cam[b];
    float f = (t - k0.t) / std::max(1e-5f, k1.t - k0.t);
    if (length(k1.p - k0.p) > 3.f + 120.f * (k1.t - k0.t)) { const CamKey& k = f < 0.5f ? k0 : k1; return {k.p, k.q, k.fov, 0}; }  // a cut
    between(cam, b, t, c.pos, c.rot);
    c.fov = lerp(k0.fov, k1.fov, f);
    return c;
}
size_t Clip::bytes() const {
    size_t n = cam.size() * sizeof(CamKey) + bangs.size() * sizeof(Bang) + fxs.size() * sizeof(FxKey);
    for (auto& t : tracks) n += t.x.size() * sizeof(XKey) + t.pose.bytes() + t.door.size() * sizeof(DoorKey) + t.hand.size() * sizeof(HandKey) + t.wheels.size() * sizeof(WheelKey) + t.steer.size() * sizeof(SteerKey) + t.damage.size() * sizeof(DamageKey);
    for (auto& k : faces) n += k.ids.size() * sizeof(face::Id) + k.t.size() * 4 + k.v.size() * 2;  // the faces (task 2а)
    return n;
}

// The clock is read when the recorder gets its turn, which is now earlier, now later in a frame: at 100 km/h 5 ms are 14 cm,
// and a car recorded that way twitches. All that moves at a tick is off by the same time though, so the time that really
// passed is the one all of it moved evenly for.
void steadyTimes(Clip& c) {
    const size_t n = c.cam.size();
    if (n < 20) return;
    std::vector<double> w(n, 0), g;
    for (size_t i = 1; i < n; i++) w[i] = std::max(1e-4, double(c.cam[i].t) - c.cam[i - 1].t);
    struct Run { size_t tick; std::vector<double> step; };  // step[k]: metres moved until that tick
    std::vector<Run> runs;
    for (auto& t : c.tracks) {
        Run r{};
        size_t was = 0;
        double moved = 0;
        auto done = [&] { if (r.step.size() > 8 && moved > 5) runs.push_back(r); r.step.clear(); moved = 0; };
        for (size_t k = 0; t.type == 1 && k < t.x.size(); k++) {
            size_t i = upper(c.cam, t.x[k].t);
            if (!i || std::abs(c.cam[i - 1].t - t.x[k].t) > 1e-4f) { done(); continue; }
            i--;
            if (!r.step.empty() && i != was + 1) done();
            if (r.step.empty()) { r.tick = i; r.step.push_back(0); }
            else { r.step.push_back(length(t.x[k].p - t.x[k - 1].p)); moved += r.step.back(); }
            was = i;
        }
        done();
    }
    if (runs.empty()) return;
    g = w;
    for (int pass = 0; pass < 10; pass++) {
        std::vector<double> a(n, 0), b(n, 0), drift(n, 0), sum(n + 1, 0);
        for (auto& r : runs)
            for (size_t k = 4; k + 3 < r.step.size(); k++) {
                double s = 0, d = 0;
                for (int j = -3; j <= 3; j++) if (j) { s += r.step[k + j]; d += g[r.tick + k + j]; }
                double v = s / d, f = v > 0 ? r.step[k] / v / w[r.tick + k] : 0;
                if (v < 2 || f < 0.4 || f > 2.5) continue;  // slow, or not a move
                a[r.tick + k] += v * v;
                b[r.tick + k] += v * r.step[k];
            }
        for (size_t i = 1; i < n; i++) { a[i] = (b[i] + 9 * w[i]) / (a[i] + 9); drift[i] = drift[i - 1] + a[i] - w[i]; }
        // in the long run the clock is right
        for (size_t i = 0; i < n; i++) sum[i + 1] = sum[i] + drift[i];
        auto mean = [&](size_t i) { size_t l = i > 12 ? i - 12 : 0, h = std::min(n, i + 13); return (sum[h] - sum[l]) / double(h - l); };
        for (size_t i = 1; i < n; i++) g[i] = std::max(0.5 * (g[i] + a[i] - (mean(i) - mean(i - 1))), w[i] * 0.3);
    }
    std::vector<CamKey> old = c.cam;
    double at = old[0].t, most = 0;
    for (size_t i = 1; i < n; i++) { at += g[i]; c.cam[i].t = float(at); most = std::max(most, std::abs(at - old[i].t)); }
    auto fix = [&](float& t) {
        size_t i = upper(old, t);
        if (i == 0) return;
        if (i == n) { t += c.cam[n - 1].t - old[n - 1].t; return; }
        float f = (t - old[i - 1].t) / std::max(1e-5f, old[i].t - old[i - 1].t);
        t = lerp(c.cam[i - 1].t, c.cam[i].t, f);
    };
    for (auto& t : c.tracks) {
        for (auto& k : t.x) fix(k.t);
        for (auto& k : t.lights) fix(k.t);
        for (auto& k : t.door) fix(k.t);
        for (auto& k : t.hand) fix(k.t);
        for (auto& k : t.wheels) fix(k.t);
        for (auto& k : t.steer) fix(k.t);
        for (auto& k : t.damage) fix(k.t);
        for (auto& k : t.pose.times) fix(k);
    }
    for (auto& f : c.fxs) {  // the effects too: their times were read by the same clock
        fix(f.t);
        if (f.end >= 0) fix(f.end);
    }
    fix(c.duration);
    logf("clip \"%s\": times made even from %zu moving vehicles, by up to %.0f ms", c.name.c_str(), runs.size(), most * 1000);
}

void extendTracks(Clip& c) {
    constexpr float kFar = 150, kStep = 0.2f, kGoing = 2.5f;  // metres from the camera; seconds; as long as a moving one is guessed
    int n = 0;
    for (int way = 0; way < 2; way++)
        for (auto& t : c.tracks) {
            if (t.type != 1 || t.x.size() < 4) continue;
            const XKey& k = way ? t.x.back() : t.x.front();
            V3 v;
            float span = 0;
            for (size_t i = 1; i < t.x.size() && span < 0.5f; i++) {
                const XKey& o = way ? t.x[t.x.size() - 1 - i] : t.x[i];
                span = std::abs(o.t - k.t);
                v = (o.p - k.p) * (1 / std::max(1e-4f, o.t - k.t));
            }
            bool parked = length(v) < 0.1f;
            if (parked) v = {};
            // those next to it all along (bikes in a row) are not in its way
            auto near_ = [](const Track& u, float at, V3 p) { V3 o; Quat q; return u.at(at, o, q) && length(o - p) < 2.5f; };
            std::vector<const Track*> others;
            for (auto& u : c.tracks) if (&u != &t && u.type == 1 && !near_(u, k.t, k.p)) others.push_back(&u);
            float at = k.t;
            for (;;) {
                float next = way ? std::min(at + kStep, c.duration) : std::max(at - kStep, 0.f);
                if (next == at || (!parked && std::abs(next - k.t) > kGoing)) break;
                V3 p = k.p + v * (next - k.t);
                if (length(p - c.gameCam(next).pos) > kFar) break;
                bool taken = false;  // another is there then
                for (auto* u : others) if (near_(*u, next, p)) { taken = true; break; }
                if (taken) break;
                at = next;
            }
            if (at == k.t) continue;
            n++;
            if (way) { t.to = at; t.vOut = v; }
            else { t.from = at; t.vIn = v; }
        }
    logf("clip \"%s\": %d vehicles are there for longer than they were recorded", c.name.c_str(), n);
}

// ---- clip files -------------------------------------------------------------------------------------------
uint64_t sessionId() {
    static uint64_t id = [] { FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u); return (uint64_t(c.dwHighDateTime) << 32 | c.dwLowDateTime) ^ GetCurrentProcessId(); }();
    return id;
}
constexpr uint32_t kMagic = 0x43365652, kVersion = 17;  // "RV6C"; 2: looks and lights of vehicles; 3: steady times; 4: poses in several layouts; 10: a person's "in vehicle" names the right vehicle, doors, hands; 5: garments known by their bone data; 6: explosions; 7: from when a vehicle is a wreck; 8: what people were doing; 9: particle effects; 14: the faces (task 2а), 15: each vehicle's wheels and steering (task 17), 16: a vehicle's condition — windows, tyres, broken doors, siren, dirt (task 7), 17: the vehicle's own damage state — whole damage, condition, deformation level, body and engine health, hurt parts by their ids (task 7, build 104)
struct Out {
    std::ofstream f;
    template <class T> void v(const T& x) { f.write((const char*)&x, sizeof x); }
    void s(const std::string& x) { v<uint32_t>((uint32_t)x.size()); f.write(x.data(), x.size()); }
    template <class T> void a(const std::vector<T>& x) { v<uint64_t>(x.size()); f.write((const char*)x.data(), x.size() * sizeof(T)); }
};
struct In {
    std::ifstream f;
    uint64_t size = 0;
    template <class T> void v(T& x) { f.read((char*)&x, sizeof x); }
    void s(std::string& x) { uint32_t n = 0; v(n); if (!f || n > 4096) { f.setstate(std::ios::failbit); return; } x.resize(n); f.read(x.data(), n); }
    template <class T> void a(std::vector<T>& x) {
        uint64_t n = 0;
        v(n);
        if (!f || n > size / sizeof(T)) { f.setstate(std::ios::failbit); return; }
        x.resize((size_t)n);
        f.read((char*)x.data(), n * sizeof(T));
    }
};
static std::filesystem::path clipPath(const std::string& id, const wchar_t* ext) { return clipsDir() / (wide(id) + ext); }

uint32_t Track::lightsAt(float t) const {
    uint32_t r = lights.empty() ? 0 : lights.front().on;
    for (auto& k : lights) { if (k.t > t) break; r = k.on; }
    return r;
}
const StateKey* Track::stateAt(float t) const {
    if (states.empty()) return nullptr;
    size_t b = upper(states, t);
    return &states[b ? b - 1 : 0];
}
const DoorKey* Track::doorsAt(float t) const {
    if (door.empty()) return nullptr;
    size_t b = upper(door, t);
    return &door[b ? b - 1 : 0];
}
const DamageKey* Track::damageAt(float t) const {
    if (damage.empty()) return nullptr;
    size_t b = upper(damage, t);
    return &damage[b ? b - 1 : 0];
}
float Track::doorEnd(size_t k, int door_) const {  // the current recorded sample, not the next one:
    // the look-ahead of build 106 made keepDoors ask for the *next* sample's ratio at once, so the
    // first target was already set before the door moved — then every following sample within 0.01 of
    // that target was never re-asked and the door stalled. Asking for the current sample only walks it
    // sample by sample; doorAsk re-asks on any change > 0.001.
    return door[k].ratio[door_];
}
const HandKey* Track::handAt(float t) const {
    if (hand.empty()) return nullptr;
    size_t b = upper(hand, t);
    return &hand[b ? b - 1 : 0];
}
DoorAsk doorAsk(float want, float asked, bool wasAsked) {
    bool shut = want < 0.02f, wasShut = asked < 0.02f;
    // Re-ask on any change > 0.001 (samples every ~80 ms move by ~0.01–0.05 per sample, so a 0.01 gate
    // would stall the door: every following sample within 0.01 of the first target was never re-asked).
    if (wasAsked && shut == wasShut && std::abs(want - asked) <= 0.001f) return kDoorNothing;
    return shut ? (wasAsked ? kDoorShut : kDoorNothing) : kDoorMove;  // one shut from the start needs no word
}
bool saveClip(Clip& c) {
    auto tmp = clipPath(c.id, L".tmp"), dst = clipPath(c.id, L".rec");
    {
        Out o{std::ofstream(tmp, std::ios::binary)};
        if (!o.f) { logf("the clip file can't be written"); return false; }
        o.v(kMagic); o.v(kVersion);
        o.s(c.name); o.v(c.duration); o.v(c.made); o.v(c.peds); o.v(c.vehicles); o.a(c.thumb);
        o.v(c.session); o.v(c.h); o.v(c.m); o.v(c.s); o.v(c.w1); o.v(c.w2); o.v(c.wp);
        o.a(c.cam);
        o.v<uint32_t>((uint32_t)c.tracks.size());
        for (auto& t : c.tracks) {
            o.v(t.type); o.v(t.player); o.v(t.model); o.v(t.ptr); o.v(t.slot);
            o.a(t.x);
            o.a(t.look.parts); o.v(t.look.kit); o.v(t.look.preset); o.v(t.look.plate); o.a(t.lights); o.a(t.door); o.a(t.hand); o.a(t.worn);  // (t.outfit is a number of this run of the game: never written)
            o.v<uint32_t>((uint32_t)t.states.size());  // people's doings, field by field, that no padding goes into the file
            for (const auto& s : t.states) { o.v(s.t); o.v(s.state); o.v(s.seat); o.v(s.speed); o.v(s.vehicle); }
            o.v<uint32_t>((uint32_t)t.pose.layouts.size());
            for (size_t k = 0; k < t.pose.layouts.size(); k++) {
                o.a(t.pose.layouts[k].groups); o.v(t.pose.layouts[k].bones); o.a(t.pose.layouts[k].ids);
                o.a(t.pose.layouts[k].hashes);
                o.a(t.pose.layouts[k].taken);
                o.a(t.pose.refs[k]);
            }
            o.a(t.pose.seg); o.a(t.pose.times); o.a(t.pose.offsets); o.a(t.pose.data);
            o.a(t.wheels); o.a(t.steer);  // version 15: the vehicle's own wheel component, not its rarely evaluated pose
            // version 17: the damage keys carry the vehicle's own state too, field by field (the file holds no padding of the struct);
            // a clip of version 16 and older is read by the old layout below and its new fields stay at their defaults
            o.v<uint64_t>(t.damage.size());
            for (const auto& d : t.damage) {
                o.v(d.t); o.v(d.bits); o.v(d.dirt); o.v(d.dmg); o.v(d.cond); o.v(d.deform); o.v(d.body); o.v(d.engine);
                uint32_t np = d.nParts < 16 ? d.nParts : 16;
                o.v(np);
                for (uint32_t p = 0; p < np; p++) { o.v(d.parts[p].id); o.v(d.parts[p].ratio); }
            }
        }
        o.v<uint32_t>((uint32_t)c.bangs.size());  // one after the other, that no padding of the struct goes into the file
        for (const auto& b : c.bangs) { o.v(b.t); o.v(b.p); o.v(b.type); o.v(b.radius); o.v(b.reach); o.v(b.a); o.v(b.b); }
        for (const auto& t : c.tracks) o.v(t.wrecked == -2.f ? -1.f : t.wrecked);  // one for each track, in their order
        o.v<uint32_t>((uint32_t)c.fxs.size());  // the particle effects, field by field as the explosions are
        for (const auto& f : c.fxs) { o.v(f.t); o.v(f.p); o.v(f.m); o.v(f.asset); o.v(f.effect); o.v(f.cls); o.v(f.scale); o.v(f.seed); o.v(f.end); o.v(f.axis); o.v(f.attached); o.v(f.entity); }
        auto fblob = face::write(c.faces);  // the faces last, in their own block (Vice Editor's FAC1, task 2а): clips of version 13 and older stop before it
        o.v<uint32_t>((uint32_t)fblob.size());
        if (!fblob.empty()) o.f.write((const char*)fblob.data(), (std::streamsize)fblob.size());
        o.f.flush();
        if (!o.f) { logf("writing the clip failed (disk full?)"); o.f.close(); std::error_code ec; std::filesystem::remove(tmp, ec); return false; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    c.fileSize = std::filesystem::file_size(dst, ec);
    logf("clip \"%s\" saved: %.1f s, %d peds, %d vehicles, %.1f MB", c.name.c_str(), c.duration, c.peds, c.vehicles, c.fileSize / 1048576.0);
    return !ec;
}
static bool readInfo(In& i, ClipInfo& c, uint32_t* version = nullptr) {
    uint32_t m = 0, ver = 0;
    i.v(m); i.v(ver);
    if (!i.f || m != kMagic || ver < 1 || ver > kVersion) return false;
    if (version) *version = ver;
    i.s(c.name); i.v(c.duration); i.v(c.made); i.v(c.peds); i.v(c.vehicles); i.a(c.thumb);
    if (c.thumb.size() != kThumbW * kThumbH) c.thumb.clear();
    c.fileSize = i.size;
    std::error_code ec;
    c.audio = std::filesystem::exists(clipPath(c.id, L".wav"), ec);
    return bool(i.f) && std::isfinite(c.duration);
}
static bool open(In& i, const std::filesystem::path& p) {
    std::error_code ec;
    i.size = std::filesystem::file_size(p, ec);
    i.f.open(p, std::ios::binary);
    return !ec && i.f;
}
// The frame where the engine puts the origin of a person on the ground (and, when the ragdoll is over, back to its standing height)
// a frame before the pose follows: so in the recording the place is the new one and the pose the old, and for that frame the body
// went under the ground (the user, 2026-12-24: "sunk to the chest as the player's leg touches her", a sitting woman; "she sinks
// again" at a running kick). Known by three things: the origin jumps by a third of a metre up or down in one frame; the jump is the
// body's own, not a body thrown (whose origin jumps a frame at a time); and the root of the pose jumps as much in the key after it.
// The place of that key is held where the body was: it goes on over the next frame, with the pose. Builds 75 and 76 left that key
// out instead: where the gap of two frames has the pose still the old one a frame on and new at its end, a held key is put in.
// The rule of build 77 wanted the root to stand still within a centimetre, and so let a body that was moving be (the woman bent
// forward as the running kick landed: her root moved three centimetres a key).
// Build 80: the rule of the root. A key whose root (the origin's place with the root bone's place in it) is 0.3 m or more lower than in
// both the keys next to it is a hole, whatever the root did before: where the origin jumped at that key the place is held where the body
// was, where it did not the pose key is the intruder and is taken out (a ragdoll that held the animation's pose for one key).
// Build 100: the place a frame ahead of the pose is now held up to the pose key the root comes up in, not only at the one key of the
// jump. The clip of 30.12 (track 7, 45.68 s): the ragdoll is over, the origin is back at its standing height in one key (+0.83 m, the
// turn vertical at once) while the pose is still the lying one; the pose came up two keys later -- its rate is about half of the place's
// (53 ms against a 26 ms step), past the old rule's 1.5 steps -- and in between the body went up with its limbs still lying, "thrown
// up for a moment" (the user, the frames f0120 to f0123 of the video of 30.12). Every place key up to that pose key is held where the
// body was; from it on the place and the pose go up together, as recorded.
static void repairRebase(Clip& c) {
    uint32_t held = 0, filled = 0, dropped = 0;
    std::vector<pose::Bone> s;
    std::vector<float> gaps;
    for (auto& t : c.tracks) {
        if (t.type != 0 || t.x.size() < 3 || t.pose.times.size() < 3) continue;
        gaps.clear();  // the place's own step: the smallest of its intervals, a dropped frame apart
        for (size_t i = 1; i < t.x.size(); i++) {
            float g = t.x[i].t - t.x[i - 1].t;
            if (g > 0.016f && g < 0.2f) gaps.push_back(g);
        }
        std::sort(gaps.begin(), gaps.end());
        float step = gaps.empty() ? 0.033f : gaps[gaps.size() / 10];
        auto root = [&](float at, V3& out) {
            if (!t.pose.sample(at, s) || s.empty() || s[0].ps != pose::kValue) return false;
            out = s[0].p;
            return true;
        };
        auto rootZ = [&](const XKey& key) {  // the root's height in the world at a place key; 1e9 where the pose track does not reach
            V3 r;
            if (!root(key.t, r) || key.t < t.pose.times.front() || key.t > t.pose.times.back() + 1e-3f) return 1e9f;
            return key.p.z + rotate(key.q, r).z;
        };
        for (size_t i = 2; i < t.x.size();) {
            const XKey k = t.x[i], p = t.x[i - 1], before = t.x[i - 2];
            float dz = k.p.z - p.p.z, way = length(k.p - p.p);
            if (i + 1 < t.x.size() && k.t - p.t < 2.f * step && p.t - before.t < 2.f * step) {
                float z0 = rootZ(before), z1 = rootZ(p), z2 = rootZ(k);
                if (z0 < 1e8f && z1 < 1e8f && z2 < 1e8f && pose::holeKey(z0, z1, z2)) {
                    if (std::abs(p.p.z - before.p.z) >= 0.3f) { t.x[i - 1].p = before.p; t.x[i - 1].q = before.q; held++; }
                    else {
                        size_t n = (size_t)(std::lower_bound(t.pose.times.begin(), t.pose.times.end(), p.t) - t.pose.times.begin());
                        if (n >= t.pose.times.size()) n = t.pose.times.size() - 1;
                        else if (n > 0 && p.t - t.pose.times[n - 1] <= t.pose.times[n] - p.t) n--;  // the nearer of the two keys about it
                        if (t.pose.times.size() > 2 && std::abs(t.pose.times[n] - p.t) < 0.6f * step) { t.pose.erase(n); dropped++; }
                    }
                    i++;
                    continue;
                }
            }
            if (!(std::abs(dz) > 0.3f && std::abs(dz) < 1.2f && std::abs(dz) >= 0.8f * way) || std::abs(p.p.z - before.p.z) >= 0.3f) { i++; continue; }
            float gap = k.t - p.t;
            V3 r0, r1, r2;
            if (gap > 1.5f * step && gap < 1.f) {  // builds 75 and 76: the key of that frame was left out
                if (root(p.t, r0) && root(p.t + step, r1) && root(k.t, r2) && length(r1 - r0) < 0.15f && length(r2 - r1) >= 0.3f) {
                    XKey h = p;  // the pose still the old one a frame on, new at the end of the gap
                    h.t = p.t + step;
                    t.x.insert(t.x.begin() + (std::ptrdiff_t)i, h);
                    filled++;
                    i += 2;
                    continue;
                }
            } else {
                size_t n = (size_t)(std::upper_bound(t.pose.times.begin(), t.pose.times.end(), k.t + 0.5f * step) - t.pose.times.begin());
                if (root(p.t, r0) && root(k.t, r1) && n < t.pose.times.size() && length(r1 - r0) < 0.15f) {  // the pose still the old one at the jump
                    // where the pose comes up: the first key from its own on the root is 0.3 m or more above it, within a quarter of a second
                    size_t m = n;
                    while (m < t.pose.times.size() && t.pose.times[m] - k.t <= 0.25f && !(root(t.pose.times[m], r2) && length(r2 - r1) >= 0.3f)) m++;
                    if (m < t.pose.times.size() && root(t.pose.times[m], r2) && length(r2 - r1) >= 0.3f)
                        for (size_t j = i; j < t.x.size() && t.x[j].t < t.pose.times[m] - 1e-4f; j++) {  // held up to it, the body where it was
                            t.x[j].p = p.p;
                            t.x[j].q = p.q;
                            held++;
                        }
                }
            }
            i++;
        }
    }
    if (held || filled || dropped) logf("the frames where the origin of a body was put on the ground or back up a frame before its pose followed, mended at the load: %u place keys held where the body was, %u gaps left by builds 75 and 76 filled, %u pose keys left out (a pose that did not go with its place)", held, filled, dropped);
}
// A flash of the root (the clip of 05:01, person 41, a deputy lying after a knock-down, 28.35 to 28.49 s). For five keys the frame held
// the root bone of a standing animation: turned 159 degrees and 0.9 m from where it lay, while every other bone stayed as the body
// lay, and the origin was back at its standing height; then the root's place was where it had been. On the screen the body stood up
// on its root for a fifth of a second and lay down again ("he lay and jerked", the user, 2026-12-24). Such a run of keys is left out,
// and the place held where the body was: the root alone turned by 120 degrees or more and moved 0.3 m or more from the key before the
// run; 0.3 s at the most; the other bones as they were; the root's place back within 0.15 m after the run. Over eight clips (about
// 380 people): this one run, and nothing else.
static void repairFlash(Clip& c) {
    uint32_t runs = 0, keys = 0;
    std::vector<pose::Bone> a, b, d;  // the key before the run, the run's first key, a key looked at
    auto turn = [](const Quat& x, const Quat& y) {
        float n = std::sqrt((x.x * x.x + x.y * x.y + x.z * x.z + x.w * x.w) * (y.x * y.x + y.y * y.y + y.z * y.z + y.w * y.w));
        if (!(n > 0.f)) return 0.f;
        return (float)(2.0 * std::acos(std::min(1.0, std::abs((double)(x.x * y.x + x.y * y.y + x.z * y.z + x.w * y.w) / n))) * 57.295779513);
    };
    for (auto& t : c.tracks) {
        if (t.type != 0 || t.pose.times.size() < 4) continue;
        pose::Track& p = t.pose;
        auto root = [&](size_t i) { return p.sample(p.times[i], d) && !d.empty() && d[0].qs == pose::kValue && d[0].ps == pose::kValue; };
        size_t s = 1;
        while (s + 1 < p.times.size()) {
            bool run = p.seg[s] == p.seg[s - 1] && p.sample(p.times[s - 1], a) && root(s);
            size_t e = s, n = s + 1;
            if (run) {
                b = d;
                run = turn(b[0].q, a[0].q) >= 120.f && length(b[0].p - a[0].p) >= 0.3f;
            }
            if (run) {
                while (n < p.times.size() && p.seg[n] == p.seg[s] && root(n) && turn(d[0].q, b[0].q) <= 20.f && length(d[0].p - b[0].p) <= 0.1f) n++;
                e = n - 1;  // the run is s .. e; n is the key after it
                run = n < p.times.size() && p.seg[n] == p.seg[s] && p.times[n] - p.times[s - 1] <= 0.3f && root(n) && length(d[0].p - a[0].p) <= 0.15f;
            }
            if (run) {  // the other bones stay as they were through the run
                size_t m = std::min(std::min(a.size(), b.size()), (size_t)220);
                for (size_t i = s; run && i <= e; i++) {
                    if (i == s) d = b;
                    else run = root(i);
                    for (size_t k = 1; run && k < m; k++) run = !(d[k].qs == pose::kValue && a[k].qs == pose::kValue) || turn(d[k].q, a[k].q) <= 20.f;
                }
            }
            if (!run) { s++; continue; }
            size_t j0 = t.x.size();  // the place key the run is held at: the last one at or before the key before the run
            for (size_t j = 0; j < t.x.size() && t.x[j].t <= p.times[s - 1] + 1e-4f; j++) j0 = j;
            if (j0 < t.x.size())
                for (auto& k : t.x)
                    if (k.t > p.times[s - 1] && k.t < p.times[n]) { k.p = t.x[j0].p; k.q = t.x[j0].q; }
            for (size_t i = s; i <= e; i++) p.erase(s);
            runs++;
            keys += (uint32_t)(e - s + 1);
            // s is the key that followed the run now, looked at against the key that preceded it
        }
    }
    if (runs) logf("the frames where a body's root alone stood up for a fifth of a second and lay back, mended at the load: %u runs, %u pose keys left out, the place held", runs, keys);
}
// A clip saved before build 69 names another vehicle in its "in vehicle" keys (the recorder's fault, said where it is mended):
// the vehicle a person sat in is the recorded vehicle whose place at that moment is the person's. Each such key is looked at: where
// the named vehicle stands within 8 m of the person it stays; else the recorded vehicle nearest the person, within 6 m, is named.
// A body that lay still after its ragdoll (the clips of 11:38 and 11:53, 2026-12-24: "they are thrown up out of lying for a moment,
// and their turn changes"). When the ragdoll is over the engine puts the body's origin back to its standing height and its root bone
// 0.8 m under it, as for one that stands; but the body lies still, and where the engine does not pose it (far, or out of the picture)
// the frame keeps the limbs of the ragdoll's last pose. So for keys on end the recording holds a standing root over lying limbs: on the
// screen the body swings up about its root (for seventeen seconds in the clip of 11:53). Where the limbs are as they lay (the first 200
// bones within 3 degrees and 3 cm) and the root keeps its standing place, such keys are left out and the place held where the body
// lay: it lies on as it lay until its limbs move again.
static void repairStale(Clip& c) {
    uint32_t runs = 0, keys = 0;
    std::vector<pose::Bone> a, b;  // the key before the run, a key looked at
    auto turn = [](const Quat& x, const Quat& y) {
        float n = std::sqrt((x.x * x.x + x.y * x.y + x.z * x.z + x.w * x.w) * (y.x * y.x + y.y * y.y + y.z * y.z + y.w * y.w));
        if (!(n > 0.f)) return 0.f;
        return (float)(2.0 * std::acos(std::min(1.0, std::abs((double)(x.x * y.x + x.y * y.y + x.z * y.z + x.w * y.w) / n))) * 57.295779513);
    };
    for (auto& t : c.tracks) {
        if (t.type != 0 || t.pose.times.size() < 3) continue;
        pose::Track& p = t.pose;
        size_t s = 1;
        while (s < p.times.size()) {
            // the body lay in the key before (its root at its origin) and has a standing root in this one, 0.4 m or more under the origin
            bool lie = p.seg[s] == p.seg[s - 1] && p.sample(p.times[s - 1], a) && p.sample(p.times[s], b) && !a.empty() && a.size() == b.size()
                       && a[0].ps == pose::kValue && b[0].ps == pose::kValue && a[0].p.z > -0.15f && b[0].p.z < -0.4f;
            size_t n = s;  // the run is s .. n - 1; n the first key that is not of it
            if (lie) {  // ... and its origin went up with it
                V3 w0, w1;
                Quat z;
                lie = t.at(p.times[s - 1], w0, z) && t.at(p.times[s], w1, z) && w1.z - w0.z > 0.3f;
            }
            if (lie) {
                while (n < p.times.size() && p.seg[n] == p.seg[s - 1] && p.sample(p.times[n], b) && b.size() == a.size() && b[0].ps == pose::kValue && b[0].p.z < -0.4f) {
                    bool same = true;  // the limbs as they lay
                    size_t m = std::min(a.size(), (size_t)200);
                    for (size_t k = 1; same && k < m; k++) {
                        if (a[k].qs == pose::kValue && b[k].qs == pose::kValue) same = turn(b[k].q, a[k].q) <= 3.f;
                        if (same && a[k].ps == pose::kValue && b[k].ps == pose::kValue) same = length(b[k].p - a[k].p) <= 0.03f;
                    }
                    if (!same) break;
                    n++;
                }
            }
            if (!lie || n == s) { s++; continue; }
            size_t j0 = t.x.size();  // the place key the run is held at: the last one at or before the key before the run
            for (size_t j = 0; j < t.x.size() && t.x[j].t <= p.times[s - 1] + 1e-4f; j++) j0 = j;
            float until = n < p.times.size() ? p.times[n] : 1e9f;
            if (j0 < t.x.size())
                for (auto& k : t.x)
                    if (k.t > p.times[s - 1] && k.t < until) { k.p = t.x[j0].p; k.q = t.x[j0].q; }
            for (size_t i = s; i < n; i++) p.erase(s);
            runs++;
            keys += (uint32_t)(n - s);
            // s is the key that followed the run now, looked at against the key that preceded it
        }
    }
    if (runs) logf("the bodies that lay still after their ragdoll while the engine set them up as standing, the limbs kept those of the ragdoll, mended at the load: %u runs, %u pose keys left out, the place held where the body lay", runs, keys);
}
// A pose for one key that does not belong (build 85; the clip of 00:36, person 1, 19.300 s, the first key of the getting up: the arms
// as of one standing between two keys of the lying arms, 82 degrees out and as much back in 66 ms). About the ragdolls (their state
// keys, a second and a half each way): a bone turned 40 degrees or more since the key before, 80 percent of it or more back in the
// key after, the keys next to it agreeing within 40 percent; and the same of a place moved 0.15 m. Such a bone in that key is given
// the middle between its values next to it (Track::rekey). Over four clips: this one key.
static void repairFlashKey(Clip& c) {
    uint32_t keys = 0, bones = 0;
    std::vector<pose::Bone> a, b, d;  // the key before, the key, the key after
    auto turn = [](const Quat& x, const Quat& y) {
        float n = std::sqrt((x.x * x.x + x.y * x.y + x.z * x.z + x.w * x.w) * (y.x * y.x + y.y * y.y + y.z * y.z + y.w * y.w));
        if (!(n > 0.f)) return 0.f;
        return (float)(2.0 * std::acos(std::min(1.0, std::abs((double)(x.x * y.x + x.y * y.y + x.z * y.z + x.w * y.w) / n))) * 57.295779513);
    };
    for (auto& t : c.tracks) {
        if (t.type != 0 || t.states.empty() || t.pose.times.size() < 3) continue;
        pose::Track& p = t.pose;
        std::vector<std::pair<float, float>> about;  // the ragdolls: from a second and a half before their state keys to as much after their end
        for (size_t i = 0; i < t.states.size(); i++) {
            if (t.states[i].state != kRagdoll) continue;
            float end = (i + 1 < t.states.size() ? t.states[i + 1].t : c.duration) + 1.5f;
            if (about.empty() || t.states[i].t - 1.5f > about.back().second) about.emplace_back(t.states[i].t - 1.5f, end);
            else about.back().second = std::max(about.back().second, end);
        }
        if (about.empty()) continue;
        auto within = [&](float at) {
            for (auto& w : about)
                if (at >= w.first && at <= w.second) return true;
            return false;
        };
        for (size_t s = 1; s + 1 < p.times.size(); s++) {
            if (!within(p.times[s]) || p.seg[s] != p.seg[s - 1] || p.seg[s + 1] != p.seg[s] || p.times[s] - p.times[s - 1] > 0.1f || p.times[s + 1] - p.times[s] > 0.1f) continue;
            if (!p.read(s - 1, a) || !p.read(s, b) || !p.read(s + 1, d) || a.size() != b.size() || a.size() != d.size()) continue;
            std::vector<pose::Track::Change> put;
            for (size_t k = 1; k < std::min(a.size(), (size_t)260); k++) {
                if (a[k].qs == pose::kValue && b[k].qs == pose::kValue && d[k].qs == pose::kValue) {
                    float out = turn(b[k].q, a[k].q);
                    if (out >= 40.f && turn(d[k].q, b[k].q) >= 0.8f * out && turn(d[k].q, a[k].q) <= 0.4f * out) {
                        float dot = a[k].q.x * d[k].q.x + a[k].q.y * d[k].q.y + a[k].q.z * d[k].q.z + a[k].q.w * d[k].q.w, g = dot < 0 ? -0.5f : 0.5f;
                        pose::Track::Change ch{(uint32_t)k, false, {}};
                        ch.v.q = normalize(Quat{a[k].q.x * 0.5f + d[k].q.x * g, a[k].q.y * 0.5f + d[k].q.y * g, a[k].q.z * 0.5f + d[k].q.z * g, a[k].q.w * 0.5f + d[k].q.w * g});
                        put.push_back(ch);
                    }
                }
                if (a[k].ps == pose::kValue && b[k].ps == pose::kValue && d[k].ps == pose::kValue) {
                    float way = length(b[k].p - a[k].p);
                    if (way >= 0.15f && length(d[k].p - b[k].p) >= 0.8f * way && length(d[k].p - a[k].p) <= 0.4f * way) {
                        pose::Track::Change ch{(uint32_t)k, true, {}};
                        ch.v.p = lerp(a[k].p, d[k].p, 0.5f);
                        put.push_back(ch);
                    }
                }
            }
            if (put.empty() || !p.rekey(s, put)) continue;
            keys++;
            bones += (uint32_t)put.size();
        }
    }
    if (keys) logf("the poses of one key that did not belong about the ragdolls (a limb out and back in two keys), mended at the load: %u keys, %u bones given the middle between their neighbours", keys, bones);
}
// A moment the engine did not animate a body that lay in the middle of a motion: out of the picture for its animation, or asleep in
// its ragdoll. For a second or two far fewer bones have a turn of their own in the keys, and the others are "unset" there, valued
// again after. Played as it stands, hundreds of its bones take the rest pose for that while and snap back (person 1 of the clip of
// 11:53, 18.3 to 19.8 s: 487 bones, as the player walked away from the body; "the lying bodies are thrown", the user, 2026-12-24).
// Known by the count: a run of keys of one layout, three seconds at the most, in which a quarter or more of the turns the keys about
// it have (four seconds each way) are missing, the keys about the run whole. A channel "unset" through a stretch of the run and valued
// on both sides of the stretch goes across from its value before to its value after; and one valued through the run that leaves its
// value of before by half a metre or 120 degrees and is back at it after (the markers of the hands' IK in that clip: 1.67 m away for
// a second and a half) stands where it was. Build 84.
static void repairQuiet(Clip& c) {
    uint32_t runs = 0, channels = 0;
    std::vector<pose::Bone> a, z;
    std::vector<std::vector<pose::Bone>> run, pre;
    std::vector<std::vector<pose::Track::Change>> put;
    auto turn = [](const Quat& x, const Quat& y) {
        float n = std::sqrt((x.x * x.x + x.y * x.y + x.z * x.z + x.w * x.w) * (y.x * y.x + y.y * y.y + y.z * y.z + y.w * y.w));
        if (!(n > 0.f)) return 0.f;
        return (float)(2.0 * std::acos(std::min(1.0, std::abs((double)(x.x * y.x + x.y * y.y + x.z * y.z + x.w * y.w) / n))) * 57.295779513);
    };
    constexpr size_t back = 3;  // how many keys before the run a channel's leaving its value is looked for
    for (auto& t : c.tracks) {
        if (t.type != 0 || t.pose.times.size() < 4) continue;
        pose::Track& p = t.pose;
        size_t N = p.times.size();
        std::vector<uint32_t> own(N), base(N, 0);
        for (size_t i = 0; i < N; i++) own[i] = p.owned(i);
        for (size_t i = 0; i < N; i++) {  // the most turns of their own among the keys of its layout within four seconds each way
            size_t lo = i, hi = i + 1;
            while (lo > 0 && p.seg[lo - 1] == p.seg[i] && p.times[i] - p.times[lo - 1] <= 4.f) lo--;
            while (hi < N && p.seg[hi] == p.seg[i] && p.times[hi] - p.times[i] <= 4.f) hi++;
            for (size_t j = lo; j < hi; j++) base[i] = std::max(base[i], own[j]);
        }
        auto quiet = [&](size_t i) { return own[i] * 4 <= base[i] * 3 && own[i] + 8 <= base[i]; };  // a quarter missing at the least, and eight bones
        size_t s = 1;
        while (s + 1 < N) {
            if (p.seg[s] != p.seg[s - 1] || !quiet(s) || quiet(s - 1)) { s++; continue; }
            size_t e = s;
            while (e + 1 < N && p.seg[e + 1] == p.seg[s] && quiet(e + 1)) e++;
            size_t n = e + 1;  // the key after the run
            bool whole = n < N && p.seg[n] == p.seg[s] && !quiet(n) && p.times[n] - p.times[s - 1] <= 3.f;
            // ...or the run ends in a gap (the keys after it taken out: a body that lay on, repairStale) or with the track: nothing to go over to, and the limbs stand as they were before
            bool open = !whole && (n >= N || p.times[n] - p.times[e] > 1.f);
            if (!(whole || open)) { s = n; continue; }
            bool ok = whole ? p.read(s - 1, a) && p.read(n, z) && !a.empty() && a.size() == z.size() : p.read(s - 1, a) && !a.empty();
            if (ok) {
                run.resize(e - s + 1);
                for (size_t i = s; ok && i <= e; i++) ok = p.read(i, run[i - s]) && run[i - s].size() == a.size();
            }
            if (ok) {  // the keys before the run that a channel's leaving its value is looked for
                pre.clear();
                for (size_t j = 1; j <= back && s > j && p.seg[s - 1 - j] == p.seg[s]; j++) {
                    pre.emplace_back();
                    ok = p.read(s - 1 - j, pre.back()) && pre.back().size() == a.size();
                }
            }
            if (ok) {
                const size_t first = s - 1 - pre.size();  // the earliest key anything is written to is the one after it
                put.assign(e - first + 1, {});  // a list of changes for each key from `first` to the last of the run
                size_t fixed = 0;
                for (size_t b = 0; b < a.size(); b++) {
                    for (int kind = 0; kind < 2; kind++) {
                        auto state = [&](const pose::Bone& o) { return kind ? o.ps : o.qs; };
                        auto same = [&](const pose::Bone& x, const pose::Bone& y) { return kind ? length(x.p - y.p) <= 0.005f : turn(x.q, y.q) <= 1.f; };
                        // "unset" through a stretch of the run and valued on both sides of the stretch: across, from the value before it to the value after
                        size_t i = 0;
                        while (i < run.size()) {
                            if (state(run[i][b]) != pose::kDefault) { i++; continue; }
                            size_t u = i;
                            while (i < run.size() && state(run[i][b]) == pose::kDefault) i++;
                            const pose::Bone& from = u ? run[u - 1][b] : a[b];
                            const pose::Bone& to = i < run.size() ? run[i][b] : open ? from : z[b];
                            size_t k0 = s - 1 + u, k1 = s + i;
                            if (state(from) == pose::kValue && state(to) == pose::kValue) {
                                for (size_t k = k0 + 1; k < k1; k++) {
                                    float f = (float)(k - k0) / (float)(k1 - k0);
                                    pose::Track::Change ch{(uint32_t)b, kind != 0, {}};
                                    if (kind) ch.v.p = lerp(from.p, to.p, f);
                                    else {
                                        float d = from.q.x * to.q.x + from.q.y * to.q.y + from.q.z * to.q.z + from.q.w * to.q.w, g = d < 0 ? -f : f, h = 1 - f;
                                        ch.v.q = normalize(Quat{from.q.x * h + to.q.x * g, from.q.y * h + to.q.y * g, from.q.z * h + to.q.z * g, from.q.w * h + to.q.w * g});
                                    }
                                    put[k - first].push_back(ch);
                                }
                                fixed++;
                            }
                        }
                        // valued before the run and after it, and in the keys between far from the value it is back at: they stand where that value was
                        if (open || state(a[b]) != pose::kValue || state(z[b]) != pose::kValue) continue;
                        size_t j = 0;  // the key s - 1 - j: the nearest one before the run that has the value of after
                        while (j <= pre.size() && !(j ? same(pre[j - 1][b], z[b]) : same(a[b], z[b]))) j++;
                        if (j > pre.size()) continue;  // no such key within the three looked for: not a leaving and a return
                        size_t h = s - 1 - j;
                        const pose::Bone& from = j ? pre[j - 1][b] : a[b];
                        float worst = 0.f;
                        bool valued = true;
                        for (size_t k = h + 1; valued && k < n; k++) {
                            const pose::Bone& o = k < s - 1 ? pre[s - 2 - k][b] : k == s - 1 ? a[b] : run[k - s][b];  // the keys before the run (s - 2 back), the one just before it, the run
                            valued = state(o) == pose::kValue;
                            worst = std::max(worst, kind ? length(o.p - from.p) : turn(o.q, from.q));
                        }
                        if (!valued || worst < (kind ? 0.5f : 120.f)) continue;
                        for (size_t k = h + 1; k < n; k++) put[k - first].push_back({(uint32_t)b, kind != 0, from});
                        fixed++;
                    }
                }
                if (fixed) {
                    for (size_t k = first + 1; k <= e; k++)
                        if (!put[k - first].empty()) p.rekey(k, put[k - first]);
                    runs++;
                    channels += (uint32_t)fixed;
                }
            }
            s = n;
        }
    }
    if (runs) logf("the moments the engine left a body without its animation in the middle of a motion (out of the picture for it, or asleep in its ragdoll), mended at the load: %u runs, %u channels carried across, from the limbs as they were before to those after", runs, channels);
}
static void repairSeats(Clip& c) {
    uint32_t right = 0, other = 0, none = 0;
    for (auto& t : c.tracks) {
        if (t.type != 0) continue;
        for (auto& s : t.states) {
            if (s.state != kInVehicle) continue;
            V3 p;
            Quat q;
            if (!t.at(s.t, p, q)) continue;
            V3 w;
            Quat z;
            if (s.vehicle >= 0 && s.vehicle < (int)c.tracks.size() && c.tracks[s.vehicle].type == 1 && c.tracks[s.vehicle].at(s.t, w, z) && length(w - p) <= 8.f) {
                right++;
                continue;  // the vehicle named stands by the person
            }
            int best = -1;
            float bestD = 6.f;
            for (size_t v = 0; v < c.tracks.size(); v++) {
                if (c.tracks[v].type != 1 || !c.tracks[v].at(s.t, w, z)) continue;
                float d = length(w - p);
                if (d < bestD) bestD = d, best = (int)v;
            }
            if (best >= 0) s.vehicle = best, other++;
            else none++;
        }
    }
    if (other || none)
        logf("a clip of an earlier build: %u of its \"in vehicle\" keys named another vehicle (the recorder's fault of before build 69): %u put right by the places, %u with no recorded vehicle near the person",
             other + none, other, none);
    if (g_cfg.diagnostics) logf("seats of the clip: %u keys name the vehicle the person sits in", right);
}

std::shared_ptr<Clip> loadClip(const std::string& id) {
    In i;
    auto c = std::make_shared<Clip>();
    c->id = id;
    if (!open(i, clipPath(id, L".rec")) || !readInfo(i, *c, &c->version)) return nullptr;
    i.v(c->session); i.v(c->h); i.v(c->m); i.v(c->s); i.v(c->w1); i.v(c->w2); i.v(c->wp);
    i.a(c->cam);
    uint32_t n = 0;
    i.v(n);
    if (!i.f || n > 4096) return nullptr;
    c->tracks.resize(n);
    for (auto& t : c->tracks) {
        i.v(t.type); i.v(t.player); i.v(t.model); i.v(t.ptr); i.v(t.slot);
        i.a(t.x);
        if (c->version >= 2) { i.a(t.look.parts); i.v(t.look.kit); i.v(t.look.preset); i.v(t.look.plate); i.a(t.lights); }
        if (c->version >= 4) { i.a(t.door); i.a(t.hand); for (auto& d : t.door) if (d.n > 8) d.n = 0; }
        if (c->version >= 12) i.a(t.worn);
        if (c->version >= 8) {
            uint32_t states = 0;
            i.v(states);
            if (!i.f || states > 4096) return nullptr;
            t.states.resize(states);
            for (auto& s : t.states) {
                i.v(s.t); i.v(s.state); i.v(s.seat); i.v(s.speed); i.v(s.vehicle);
                if (!i.f) return nullptr;
                if (!std::isfinite(s.t) || s.t < 0 || s.t > c->duration + 1 || s.state > kDead || !std::isfinite(s.speed) || s.vehicle >= (int32_t)c->tracks.size()) { t.states.clear(); break; }
            }
        }
        if (c->version >= 4) {
            uint32_t layouts = 0;
            i.v(layouts);
            if (!i.f || layouts > pose::Track::kMostLayouts) return nullptr;  // none: a person without a skeleton the mod can find, or a thing that left at once
            t.pose.layouts.resize(layouts);
            t.pose.refs.resize(layouts);
            for (uint32_t k = 0; k < layouts; k++) {
                i.a(t.pose.layouts[k].groups); i.v(t.pose.layouts[k].bones);
                if (c->version >= 5) i.a(t.pose.layouts[k].ids);
                if (c->version >= 11) i.a(t.pose.layouts[k].hashes);
                if (c->version >= 13) i.a(t.pose.layouts[k].taken);
                i.a(t.pose.refs[k]);
            }
            i.a(t.pose.seg);
        } else {  // one layout for the whole track
            t.pose.layouts.resize(1);
            t.pose.refs.resize(1);
            i.a(t.pose.layouts[0].groups); i.v(t.pose.layouts[0].bones);
            i.a(t.pose.refs[0]);
        }
        i.a(t.pose.times); i.a(t.pose.offsets); i.a(t.pose.data);
        if (c->version >= 15) { i.a(t.wheels); i.a(t.steer); }
        if (c->version >= 16) {
            if (c->version >= 17) {  // build 104: field by field, the way version 17 writes them
                uint64_t n = 0;
                i.v(n);
                if (!i.f || n > i.size / 36) i.f.setstate(std::ios::failbit);  // 36 bytes is the least a key can take (nine fields of four)
                for (uint64_t k = 0; k < n && i.f; k++) {
                    DamageKey d;
                    i.v(d.t); i.v(d.bits); i.v(d.dirt); i.v(d.dmg); i.v(d.cond); i.v(d.deform); i.v(d.body); i.v(d.engine); i.v(d.nParts);
                    if (d.nParts > 16) d.nParts = 16;  // a key that claims more parts than it can hold: the array is what there is
                    for (uint32_t p = 0; p < d.nParts && i.f; p++) { i.v(d.parts[p].id); i.v(d.parts[p].ratio); }
                    t.damage.push_back(d);
                }
            } else {  // version 16's layout: three fields a key, raw; its new fields stay at their defaults
                struct Old { float t; uint32_t bits; float dirt; };
                uint64_t n = 0;
                i.v(n);
                if (!i.f || n > i.size / sizeof(Old)) i.f.setstate(std::ios::failbit);
                for (uint64_t k = 0; k < n && i.f; k++) {
                    Old o16;
                    i.v(o16.t); i.v(o16.bits); i.v(o16.dirt);
                    t.damage.push_back({o16.t, o16.bits, o16.dirt});
                }
            }
        }
        if (!i.f) { logf("clip %s is cut short", id.c_str()); return nullptr; }
        bool wheelsOk = t.wheels.size() <= 100000 && t.steer.size() <= 100000;
        for (const auto& w : t.wheels) {
            wheelsOk &= std::isfinite(w.t) && w.t >= 0 && w.t <= c->duration + 1;
            for (int k = 0; k < kWheelCountMax; ++k) wheelsOk &= std::isfinite(w.angle[k]) && std::isfinite(w.spin[k]);
        }
        for (const auto& s : t.steer) wheelsOk &= std::isfinite(s.t) && s.t >= 0 && s.t <= c->duration + 1 && std::isfinite(s.value);
        if (!wheelsOk) { t.wheels.clear(); t.steer.clear(); }
        bool hurtOk = t.damage.size() <= 10000;  // the condition of a damaged file must not read outside its data either
        for (const auto& d : t.damage) hurtOk &= std::isfinite(d.t) && d.t >= 0 && d.t <= c->duration + 1 && std::isfinite(d.dirt);
        if (!hurtOk) t.damage.clear();
        // a damaged file must not read outside its data
        auto& p = t.pose;
        bool ok = p.layouts.size() == p.refs.size();
        uint32_t most = 0;
        for (size_t k = 0; ok && k < p.layouts.size(); k++) {
            uint64_t sum = 0;
            for (auto g : p.layouts[k].groups) sum += g;
            ok = p.refs[k].size() == p.layouts[k].bones && sum == p.layouts[k].bones && (p.layouts[k].ids.empty() || p.layouts[k].ids.size() == p.layouts[k].groups.size())
                && (p.layouts[k].hashes.empty() || p.layouts[k].hashes.size() == p.layouts[k].bones)
                && (p.layouts[k].taken.empty() || p.layouts[k].taken.size() == (size_t)((p.layouts[k].bones + 7) / 8));
            most = std::max(most, p.layouts[k].bones);
        }
        ok &= most > 0 && p.times.size() == p.offsets.size() && (c->version < 4 || p.seg.size() == p.times.size());
        for (auto s : p.seg) ok &= s < p.layouts.size();
        for (auto o : p.offsets) ok &= o + 2 * ((most + 7) / 8) <= p.data.size();
        if (!ok) p = {};
    }
    if (c->version >= 6) {
        uint32_t bangs = 0;
        i.v(bangs);
        if (!i.f || bangs > 4096) return nullptr;
        c->bangs.resize(bangs);
        for (auto& b : c->bangs) {
            i.v(b.t); i.v(b.p); i.v(b.type); i.v(b.radius); i.v(b.reach); i.v(b.a); i.v(b.b);
            if (!i.f) return nullptr;
            if (!finite3(b.p) || b.t < 0 || b.t > c->duration + 1 || !std::isfinite(b.radius) || !std::isfinite(b.reach)) { c->bangs.clear(); break; }
        }
    }
    if (c->version >= 7)
        for (auto& t : c->tracks) {
            i.v(t.wrecked);
            if (!i.f) return nullptr;
            if (!(t.wrecked >= -1.f && t.wrecked <= c->duration + 1.f)) t.wrecked = -1.f;
        }
    if (c->version >= 9) {
        uint32_t fxs = 0;
        i.v(fxs);
        if (!i.f || fxs > 8192) return nullptr;
        c->fxs.resize(fxs);
        for (auto& f : c->fxs) {
            i.v(f.t); i.v(f.p); i.v(f.m); i.v(f.asset); i.v(f.effect); i.v(f.cls); i.v(f.scale); i.v(f.seed); i.v(f.end); i.v(f.axis); i.v(f.attached); i.v(f.entity);
            if (!i.f) return nullptr;
            bool ok = finite3(f.p) && f.t >= 0 && f.t <= c->duration + 1 && f.effect && std::isfinite(f.scale) && std::isfinite(f.end) && f.entity < (int32_t)c->tracks.size();
            for (float v : f.m) ok &= std::isfinite(v);
            if (!ok) { c->fxs.clear(); break; }  // a damaged file: none, rather than some at a wrong place
            if (!(f.end >= -1.f && f.end <= c->duration + 1.f)) f.end = -1.f;
        }
        std::sort(c->fxs.begin(), c->fxs.end(), [](const FxKey& a, const FxKey& b) { return a.t < b.t; });
    }
    if (c->version >= 14) {
        uint32_t n = 0;
        i.v(n);
        if (!i.f || n > 32u * 1024 * 1024) return nullptr;  // a face block of that size is no faces
        if (n) {
            std::vector<uint8_t> blob(n);
            i.f.read((char*)blob.data(), (std::streamsize)n);
            if (!i.f || !face::read(blob.data(), blob.size(), c->faces)) return nullptr;
        }
        for (const auto& k : c->faces) {  // a damaged file: no faces at all, rather than some at a wrong person or time
            bool ok = (size_t)k.entity < c->tracks.size() && !k.t.empty();
            for (float t : k.t) ok &= t >= -0.001f && t <= c->duration + 1.f;
            if (!ok) { c->faces.clear(); break; }
        }
    }
    if (c->version < 3) steadyTimes(*c);
    if (c->version < 10) repairSeats(*c);
    repairRebase(*c);
    repairFlash(*c);
    repairStale(*c);
    repairFlashKey(*c);
    repairQuiet(*c);
    extendTracks(*c);
    c->objects = 0;
    for (const auto& t : c->tracks) c->objects += t.type == 2;
    return c;
}
std::vector<ClipInfo> listClips() {
    std::vector<ClipInfo> r;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(clipsDir(), ec)) {
        if (e.path().extension() != L".rec") continue;
        In i;
        ClipInfo c;
        c.id = utf8(e.path().stem().wstring());
        if (open(i, e.path()) && readInfo(i, c)) r.push_back(std::move(c));
    }
    std::sort(r.begin(), r.end(), [](const ClipInfo& a, const ClipInfo& b) {
        FILETIME x = {}, y = {};  // a date that is no date (a clip of the self test, a damaged file) makes the conversion fail and leave its
        if (!SystemTimeToFileTime(&a.made, &x)) x = {};  // result as it was: a comparison of what stood on the stack, in no order, and the
        if (!SystemTimeToFileTime(&b.made, &y)) y = {};  // sort ran back before its first element (the self test crashed by that, 2026-12-24)
        return CompareFileTime(&x, &y) > 0;
    });
    return r;
}
bool renameClip(const std::string& id, const std::string& name) {
    auto c = loadClip(id);
    if (!c) return false;
    c->name = name;
    return saveClip(*c);
}
void deleteClip(const std::string& id) {
    std::error_code ec;
    std::filesystem::remove(clipPath(id, L".rec"), ec);
    std::filesystem::remove(clipPath(id, L".wav"), ec);
}

// ---- timeline ---------------------------------------------------------------------------------------------
float Entry::speedAt(float t) const {
    float s = 1;
    for (auto& m : marks) if (m.t <= t + 1e-4f) s = m.speed;
    return std::clamp(s, 0.05f, 4.f);
}
// walks the pieces of constant speed between in and out
template <class F> static void pieces(const Entry& e, F f) {
    float a = e.in;
    while (a < e.out - 1e-4f) {
        float b = e.out;
        for (auto& m : e.marks) if (m.t > a + 1e-4f) { b = std::min(b, m.t); break; }
        if (!f(a, b, e.speedAt(a))) return;
        a = b;
    }
}
float Entry::length() const { return videoTime(out); }
float Entry::videoTime(float t) const {
    float v = 0;
    pieces(*this, [&](float a, float b, float s) { v += (std::clamp(t, a, b) - a) / s; return t > b; });
    return v;
}
float Entry::clipTime(float v) const {
    float r = out;
    pieces(*this, [&](float a, float b, float s) {
        float d = (b - a) / s;
        if (v <= d) { r = a + std::max(0.f, v) * s; return false; }
        v -= d;
        return true;
    });
    return r;
}
float Entry::fadeAt(float v) const {
    float f = 1, l = length();
    if (fadeIn > 0) f = std::min(f, v / fadeIn);
    if (fadeOut > 0) f = std::min(f, (l - v) / fadeOut);
    return std::clamp(f, 0.f, 1.f);
}
float Project::length() const { float l = 0; for (auto& e : entries) l += e.length(); return l; }
bool Project::find(float v, int& entry, float& in) const {
    for (int i = 0; i < (int)entries.size(); i++) {
        float l = entries[i].length();
        if (v < l || (i + 1 == (int)entries.size() && v <= l + 1e-3f)) { entry = i; in = std::clamp(v, 0.f, l); return true; }
        v -= l;
    }
    return false;
}

// ---- camera -----------------------------------------------------------------------------------------------
Quat lookRotation(V3 d) {
    d = normalize(d);
    return quatFromEuler({std::asin(std::clamp(d.z, -1.f, 1.f)), 0, std::atan2(-d.x, d.y)});
}
bool trackTarget(const Clip& c, int i, float t, V3& p, Quat& yaw) {
    if (i < 0 || i >= (int)c.tracks.size()) return false;
    const Track& tr = c.tracks[i];
    Quat q;
    if (!tr.at(std::clamp(t, tr.first(), tr.last()), p, q)) return false;
    V3 f = rotate(q, {0, 1, 0});
    float a = std::atan2(-f.x, f.y);
    yaw = {0, 0, std::sin(a / 2), std::cos(a / 2)};
    return true;
}
static CamPose world(const Marker& m, const Clip& c, float t) {
    CamPose r{m.pos, quatFromEuler(m.rot), m.fov, m.focus};
    V3 p;
    Quat y;
    if (trackTarget(c, m.attach, t, p, y)) { r.pos = p + rotate(y, m.pos); r.rot = mul(y, r.rot); }
    return r;
}
static Quat aim(const Marker& m, const Clip& c, float t, V3 from, Quat own) {
    V3 p;
    Quat y;
    if (!trackTarget(c, m.lookAt, t, p, y)) return own;
    if (c.tracks[m.lookAt].type == 0) p.z += 0.45f;  // a ped's chest rather than its hips
    return lookRotation(p - from);
}

CamPose evalCamera(const Entry& e, const Clip& c, float t, float shakeTime) {
    const auto& ms = e.marks;
    if (ms.empty()) return c.gameCam(t);
    int i = -1;
    for (int k = 0; k < (int)ms.size(); k++) if (ms[k].t <= t + 1e-4f) i = k;
    if (i < 0) { if (!ms[0].free) return c.gameCam(t); i = 0; }
    const Marker& a = ms[i];
    if (!a.free) return c.gameCam(t);
    CamPose r = world(a, c, t);
    const Marker* b = i + 1 < (int)ms.size() && t >= a.t ? &ms[i + 1] : nullptr;
    if (b && a.blend != kCut) {
        // the next marker may be the recorded camera: blend into where that camera is then
        auto at = [&](int k) { return ms[k].free ? world(ms[k], c, t) : c.gameCam(ms[k].t); };
        CamPose n = at(i + 1);
        float h = std::max(1e-4f, b->t - a.t), f = std::clamp((t - a.t) / h, 0.f, 1.f);
        Quat q0 = r.rot, q1 = near4(n.rot, q0);
        if (a.blend == kSmooth) {
            // cubic Hermite through the markers, with the slope at a marker taken from its neighbours (so the camera
            // does not stop at every marker); at a cut or the first and last marker the slope is that of the segment
            bool hasP = i > 0 && ms[i - 1].free && ms[i - 1].blend != kCut, hasN = i + 2 < (int)ms.size() && b->free && b->blend != kCut && ms[i + 2].free;
            CamPose p = hasP ? at(i - 1) : r, m = hasN ? at(i + 2) : n;
            float h0 = hasP ? std::max(1e-4f, a.t - ms[i - 1].t) : h, h1 = hasN ? std::max(1e-4f, ms[i + 2].t - b->t) : h;
            auto curve = [&](float vp, float v0, float v1, float vn) {
                float d = (v1 - v0) / h;
                float s0 = hasP ? ((v0 - vp) / h0 * h + d * h0) / (h + h0) : d;  // weighted by the other side's length
                float s1 = hasN ? (d * h1 + (vn - v1) / h1 * h) / (h + h1) : d;
                float f2 = f * f, f3 = f2 * f;
                return (2 * f3 - 3 * f2 + 1) * v0 + (f3 - 2 * f2 + f) * h * s0 + (-2 * f3 + 3 * f2) * v1 + (f3 - f2) * h * s1;
            };
            r.pos = {curve(p.pos.x, r.pos.x, n.pos.x, m.pos.x), curve(p.pos.y, r.pos.y, n.pos.y, m.pos.y), curve(p.pos.z, r.pos.z, n.pos.z, m.pos.z)};
            Quat qp = near4(p.rot, q0), qn = near4(m.rot, q1);
            r.rot = normalize(Quat{curve(qp.x, q0.x, q1.x, qn.x), curve(qp.y, q0.y, q1.y, qn.y), curve(qp.z, q0.z, q1.z, qn.z), curve(qp.w, q0.w, q1.w, qn.w)});
            r.fov = curve(p.fov, r.fov, n.fov, m.fov);
        } else {
            if (a.blend == kEase) f = f * f * (3 - 2 * f);
            r.pos = lerp(r.pos, n.pos, f);
            r.rot = slerp(q0, q1, f);
            r.fov = lerp(r.fov, n.fov, f);
        }
        if (a.focus > 0 && b->focus > 0) r.focus = lerp(a.focus, b->focus, f);
        if (a.lookAt >= 0 || (b->free && b->lookAt >= 0)) {
            Quat la = aim(a, c, t, r.pos, r.rot), lb = b->free ? aim(*b, c, t, r.pos, r.rot) : r.rot;
            r.rot = slerp(la, lb, f);
        }
    } else if (a.lookAt >= 0) r.rot = aim(a, c, t, r.pos, r.rot);

    if (a.shake != kNoShake && a.shakeAmount > 0) {
        struct S { float f, rot, pos; };
        static const S s[kShakes] = {{0, 0, 0}, {0.55f, 0.016f, 0.02f}, {6.f, 0.006f, 0.012f}, {9.f, 0.04f, 0.06f}, {0.3f, 0.09f, 0.12f}};
        auto noise = [&](float seed) {  // smooth, repeatable: the export shakes as the preview did
            float x = shakeTime * s[a.shake].f * 2 * kPi;
            return std::sin(x + seed) * 0.5f + std::sin(x * 2.17f + seed * 3.1f) * 0.3f + std::sin(x * 4.31f + seed * 5.7f) * 0.2f;
        };
        float k = a.shakeAmount;
        if (a.shake == kExplosionShake) k *= std::exp(-(t - a.t) * 1.6f);
        r.rot = mul(r.rot, quatFromEuler({noise(1) * s[a.shake].rot * k, noise(2) * s[a.shake].rot * 0.6f * k, noise(3) * s[a.shake].rot * k}));
        r.pos = r.pos + V3{noise(4), noise(5), noise(6)} * (s[a.shake].pos * k);
    }
    r.fov = std::clamp(r.fov, 1.f, 130.f);
    return r;
}

// ---- project files: plain text, one "key value" a line ------------------------------------------------------
static std::filesystem::path projPath(const std::string& f) { return projectsDir() / (wide(f) + L".rproj"); }
bool saveProject(Project& p) {
    if (p.file.empty()) {
        std::string b = safeName(p.name);
        std::error_code ec;
        p.file = b;
        for (int i = 2; std::filesystem::exists(projPath(p.file), ec); i++) p.file = b + " " + std::to_string(i);
    }
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(9);
    o << "rockstar-editor-vi-project 1\nname " << p.name << "\n";
    for (auto& e : p.entries) {
        o << "clip " << e.clip << "\nclipname " << e.name << "\nrange " << e.in << ' ' << e.out << "\nfade " << e.fadeIn << ' ' << e.fadeOut << "\nvolume " << e.volume << "\n";
        for (auto& m : e.marks)
            o << "marker " << m.t << ' ' << m.free << ' ' << m.pos.x << ' ' << m.pos.y << ' ' << m.pos.z << ' ' << m.rot.x << ' ' << m.rot.y << ' ' << m.rot.z << ' '
              << m.fov << ' ' << m.blend << ' ' << m.speed << ' ' << m.attach << ' ' << m.lookAt << ' ' << m.shake << ' ' << m.shakeAmount << ' ' << m.focus << "\n";
    }
    auto tmp = projectsDir() / (wide(p.file) + L".tmp");
    { std::ofstream f(tmp, std::ios::binary); f << o.str(); if (!f) return false; }
    return MoveFileExW(tmp.c_str(), projPath(p.file).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}
bool loadProject(const std::string& file, Project& p) {
    std::ifstream f(projPath(file), std::ios::binary);
    std::string line;
    if (!std::getline(f, line) || line.rfind("rockstar-editor-vi-project", 0) != 0) return false;
    p = {};
    p.file = file;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t sp = line.find(' ');
        std::string k = line.substr(0, sp), v = sp == std::string::npos ? "" : line.substr(sp + 1);
        std::istringstream s(v);
        s.imbue(std::locale::classic());
        if (k == "name") p.name = v;
        else if (k == "clip") { p.entries.emplace_back(); p.entries.back().clip = v; }
        else if (p.entries.empty()) continue;
        else if (k == "clipname") p.entries.back().name = v;
        else if (k == "range") s >> p.entries.back().in >> p.entries.back().out;
        else if (k == "fade") s >> p.entries.back().fadeIn >> p.entries.back().fadeOut;
        else if (k == "volume") s >> p.entries.back().volume;
        else if (k == "marker") {
            Marker m;
            s >> m.t >> m.free >> m.pos.x >> m.pos.y >> m.pos.z >> m.rot.x >> m.rot.y >> m.rot.z >> m.fov >> m.blend >> m.speed >> m.attach >> m.lookAt >> m.shake >> m.shakeAmount >> m.focus;
            if (!s) continue;
            m.blend = std::clamp(m.blend, 0, kBlends - 1);
            m.shake = std::clamp(m.shake, 0, kShakes - 1);
            p.entries.back().marks.push_back(m);
        }
    }
    for (auto& e : p.entries) std::stable_sort(e.marks.begin(), e.marks.end(), [](auto& a, auto& b) { return a.t < b.t; });
    return true;
}
std::vector<ProjectInfo> listProjects() {
    std::vector<std::pair<std::filesystem::file_time_type, ProjectInfo>> v;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(projectsDir(), ec)) {
        if (e.path().extension() != L".rproj") continue;
        Project p;
        if (!loadProject(utf8(e.path().stem().wstring()), p)) continue;
        v.push_back({e.last_write_time(ec), {p.file, p.name, (int)p.entries.size(), p.length(), p.entries.empty() ? "" : p.entries[0].clip}});
    }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    std::vector<ProjectInfo> r;
    for (auto& x : v) r.push_back(x.second);
    return r;
}
void deleteProject(const std::string& file) { std::error_code ec; std::filesystem::remove(projPath(file), ec); }
