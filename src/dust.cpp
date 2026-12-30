// Dust, dirt, sand, grass and spray from recorded wheel motion (Vice Editor by
// ttolerantss, MIT). This is cosmetic: it never drives the vehicle or its wheels.
#include "dust.h"
#include "ground.h"
#include "wheels.h"

namespace dust {
using game::Ent;
namespace {
int g_dusts = 0;

void stop(Fx& f) {
    if (f.handle) {
        game::call<void>(N::FX_STOP, f.handle, false);
        --g_dusts;
    }
    f = Fx{};
}

Fx* effect(Wheel& w, int slot, uint32_t name, bool wanted, Ent vehicle, V3 foot, float heading, float size) {
    Fx& f = w.fx[slot];
    if (f.handle && !game::call<bool>(N::PTF_EXISTS, f.handle)) stop(f);
    if (f.handle && (!wanted || f.name != name)) stop(f);
    if (!wanted || !name) return nullptr;
    if (f.name != name) { f.tries = 0; f.next = 0; }
    if (!f.handle) {
        if (f.tries >= 5 || nowSec() < f.next || g_dusts >= 96) return nullptr;
        ++f.tries;
        f.next = nowSec() + 0.5;
        f.name = name;
        uint32_t core = joaat("core");
        game::call(N::PTF_USE_ASSET, core);
        V3 turn{0.f, 0.f, heading * kPi / 180.f};
        f.handle = game::call<int>(N::FX_ON_ENTITY, name, vehicle, foot, turn, size, false, false, false, false, 0);
        if (f.handle <= 0) return nullptr;
        ++g_dusts;
    }
    f.tries = 0;
    V3 turn{0.f, 0.f, heading * kPi / 180.f};
    game::call(N::FX_OFFSETS, f.handle, foot, turn);
    return &f;
}

void evolve(int handle, uint32_t name, float value) { game::call<void>(N::FX_EVOLVE, handle, name, value, false); }

void findSpots(Ent vehicle, State& s, V3 place, Quat turn) {
    static const char* const names[4] = {"wheel_lf", "wheel_rf", "wheel_lr", "wheel_rr"};
    s.spots = 0;
    bool has[4] = {};
    for (int i = 0; i < 4; ++i) {
        int bone = game::call<int>(N::BONE_BY_NAME, vehicle, joaat(names[i]));
        if (bone < 0) continue;
        V3 world = game::call<V3>(N::ENTITY_BONE_POSITION, vehicle, bone);
        V3 l = rotate(conj(turn), world - place);
        has[i] = std::abs(l.x) < 3.f && std::abs(l.y) < 8.f && std::abs(l.z) < 3.f && std::abs(l.y) > 0.1f;
        s.spot[i] = l;
    }
    if (has[0] && has[1] && has[2] && has[3]) s.spots = 4;
    else if (has[0] && has[2] && !has[1] && !has[3]) {
        s.spots = 2;
        s.spot[1] = s.spot[2];
    }
}
} // namespace

void clear(State& s) {
    for (auto& w : s.wheel) {
        stop(w.fx[0]); stop(w.fx[1]);
        w.looked = w.known = false;
    }
}

void update(Ent vehicle, State& s, V3 place, Quat turn, V3 velocity, const float* spin, bool playing) {
    if (!g_cfg.wheelDust || !playing) { clear(s); return; }
    if (!vehicle) return;
    if (s.spots < 0) findSpots(vehicle, s, place, turn);
    if (!s.spots) return;
    float r = wheels::radius(vehicle);
    V3 cam = game::call<V3>(N::FINAL_CAM_COORD);
    float away = length(place - cam);
    if (r <= 0.f || away > 600.f) { clear(s); return; }
    uint32_t core = joaat("core");
    if (!game::call<bool>(N::PTF_ASSET_LOADED, core)) { game::call(N::PTF_ASSET_REQUEST, core); return; }
    V3 right = rotate(turn, V3{1, 0, 0}), ahead = rotate(turn, V3{0, 1, 0}), up = rotate(turn, V3{0, 0, 1});
    float rs = dot(velocity, right), fs = dot(velocity, ahead);
    float groundSpeed = sqrtf(rs * rs + fs * fs), size = dust::size(r);
    bool bike = s.spots == 2, rain = ground::wet();
    float tire = wheels::width(vehicle), width = size > 0.f ? unit(tire) / size : 1.f;
    for (int i = 0; i < s.spots; ++i) {
        Wheel& w = s.wheel[i];
        V3 l = s.spot[i];
        V3 world = place + right * l.x + ahead * l.y + up * l.z;
        float gone = std::abs(world.x - w.at.x) + std::abs(world.y - w.at.y) + std::abs(world.z - w.at.z);
        if (!w.looked || gone > 0.7f) {
            uint32_t material = 0;
            w.looked = true;
            w.at = world;
            w.known = ground::under(vehicle, world, w.rule, material);
        }
        const Rule& rule = w.rule;
        V3 foot{l.x, l.y, l.z - r};
        float high = camAngle(rule, world.x - cam.x, world.y - cam.y, world.z - cam.z);
        Way way = dust::way(bike, rs, fs);
        bool rolling = w.known && away < rule.rollRange && dust::on(w.fx[0].handle != 0, groundSpeed, rule.rollFrom);
        if (Fx* f = effect(w, 0, rule.roll, rolling, vehicle, foot, heading(rs, fs), size)) {
            evolve(f->handle, joaat("width"), width);
            evolve(f->handle, joaat("groundspeed"), part(groundSpeed, rule.rollFrom, rule.rollFull));
            evolve(f->handle, joaat("wetness"), rain ? 1.f : 0.f);
            evolve(f->handle, 0xAA03196Eu, way.a);
            evolve(f->handle, 0x760E1B35u, way.b);
            evolve(f->handle, joaat("camangle"), high);
        }
        float slide[2] = {};
        if (spin) sliding(rs, fs, spin[i], r, slide);
        float slip = spin ? sqrtf(slide[0] * slide[0] + slide[1] * slide[1]) : 0.f;
        bool slipping = w.known && !rule.burn && away < rule.slipRange &&
                        dust::on(w.fx[1].handle != 0, slip, std::max(1.f, rule.slipFrom));
        if (Fx* f = effect(w, 1, rule.slip, slipping, vehicle, foot, heading(slide[0], slide[1]), size)) {
            evolve(f->handle, joaat("width"), width);
            evolve(f->handle, joaat("slip"), part(slip, rule.slipFrom, rule.slipFull));
            evolve(f->handle, joaat("wetness"), rain ? 1.f : 0.f);
            evolve(f->handle, joaat("speed"), part(groundSpeed, rule.speedFrom, rule.speedFull));
            evolve(f->handle, 0xAA03196Eu, way.a);
            evolve(f->handle, 0x760E1B35u, way.b);
        }
    }
}
} // namespace dust
