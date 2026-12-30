// Faces: reading and writing the numbers a ped's face is shaped from (facedata.h, facetrack.h), beside the body poses.
// Ported from Vice Editor by ttolerantss (MIT), ve/facehook.h of 0.1.5-test9 (2026-12-28); the steps, the slot pairing and
// the counters are theirs, the hooks ours (MinHook) and the binding adapted to the pose slots of this mod (task 2а).
//
// faces record and play in config.ini. faceStep says where a face is written, added up: 1 the cloth job, 2 the pose job,
// 4 the step that shapes the face up close. It is read in the latest of them that runs for someone.
//
// Each of the pose slots (pose.h) has a face beside it, so whoever's pose is watched or driven has their face watched or
// driven. The steps run on the game's worker threads; bind, latest and set on the mod's own.
#pragma once
#include <cstdint>
#include <string>
#include "facedata.h"

namespace face {

bool recording();  // [recording] faces=1
bool playing();    // [playback] faces=1

void install();    // the shape and cloth steps, once; bind asks for it. The pose step needs no hook: it runs with the pose job's own (pose.cpp)
void poseStepOn();  // pose.cpp: its pose job hook is on, so the pose step runs with it

// From the jobs (worker threads). onPoseJob: the slot pose.cpp found for this job. onCloth: from the cloth job's detour.
void onPoseJob(int slot, uintptr_t job);
void onCloth(uintptr_t job);

// From the mod's threads: a face beside a pose slot, watched (drive false) or driven (true).
void bind(int slot, uint64_t state, bool drive);
void unbind(int slot);

bool latest(int slot, Now& out);   // of a watched one; false if nothing new came since the last time
void set(int slot, const Now& now);  // of a driven one: what its passes write into the frame from now on

std::string describe();  // the counters of the log

}  // namespace face
