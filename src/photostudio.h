// The Photo Studio add-on's game-side picture features, ported into the editor (build 111):
// white  — some sessions never upload the engine's default white 1x1 texture, leaving every light that
//          lacks a pattern black (all vehicle lights, many lamps). Recreate it and substitute its slot.
// boards — guard the engine's picture boards against use-after-free of their cached texture pointers.
// groups — World / Street / Vehicle light dimming: scale brightness where the engine computes it.
// sirens — the flashing lights of police, ambulances and fire engines during playback (sound stays off).
// All are pure game-side hooks (same game build 1.0.2.1, stamp 0x6AF783D4); none touch the pose, the copies
// or the cloth feed, so hair and cloth are unaffected. Ported from RockstarEditorOriginal/.../studio/src.
#pragma once
#include "common.h"
#include "clip.h"

namespace photostudio {
bool install();                                   // game thread, once the image is found and natives bound: white + boards + groups + sirens hooks
void apply(const Clip& c, float t, const CamPose& cam);  // each shown frame, game thread, under g_lock: white, groups, sirens
void clear();                                     // the scene stopped being shown: let everything go
void report();                                    // boards' count, now and then (game thread)
void setDim(float world, float streets, float vehicles);  // the light-group scales (1: as the game has them)
void setPolice(int mode);                         // 0 auto (those that drive in the clip), 1 all, 2 none
float dimWorld(); float dimStreets(); float dimVehicles(); int police();
}