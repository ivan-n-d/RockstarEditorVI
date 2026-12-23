// The detail the engine gives a body, held at its best for the people of a clip.
#pragma once
#include "common.h"

namespace lod {
// What the engine keeps of one body: its record among all things, the component that holds the LOD, the owner of its skeleton
struct View {
    uintptr_t row = 0, comp = 0, skelObj = 0;
    uint8_t before = 0xFF;  // the LOD when the holding began (0xFF: not held)
    uint8_t held = 0xFF;    // and what it was at the start of the last tick held
};
// Finds it for a person; false when the body has none of it (nothing to hold)
bool view(uintptr_t ped, View& v);
// Holds the person's LOD at 0 every tick it is called. True when the engine had put its own LOD back since the tick before
// (then what asks the LOD through the getter still sees the engine's, unless lod_hook is on). False with nothing to hold.
bool hold(uintptr_t ped, View& v);
extern std::atomic<bool> animLodOn;  // the test animlod
void animLodHold(uintptr_t body);  // with the test on: the detail of the body's animation object held at 0
// What was before the holding goes back on the person; nothing when the person is gone or was never held
void release(uintptr_t ped, View& v);
// "Seen this frame": the engine keeps a body it has just seen fully there, its garments on its skeleton and animated every
// frame; one out of the picture loses them (they were missing from every recording of people off camera, 2026-12-23)
void seen(uintptr_t ped);
// "Update this body's animation now": asked every tick for the people on stage, and while recording for those in the picture
void askUpdate(uintptr_t ped);
void guardTrace(uintptr_t at, float seconds);  // the dev command "gtrace <hex address>": for that long every access to the page of the address is caught, with the instruction and the stack
void writers(float seconds);  // the dev command "lodw": for that long every write to the LOD byte of a held body is caught (a hardware breakpoint) and logged with its place in the engine
void watch(int n);  // the dev command "lodwatch n": the n people nearest the viewer, their detail logged as it changes
void tick();        // the watch's pass
}  // namespace lod
