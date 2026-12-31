# Studio add-on porting map (RockstarEditorStudio.dll → our fork)

Date: 2026-12-31. Analysis only — no source changed, no git, no build.

Sources read in full: `RockstarEditorOriginal/RockstarEditorVI/studio/README.md`, `THIRD_PARTY.md`,
all 23 files of `studio/src/` and both `studio/tests/`. Our fork side: `src/clip.h`, `src/clip.cpp`
(Track::at, trackTarget), `src/game.h`, `src/game.cpp` (pools/handles/transform), `src/common.h`,
`src/sites.h`, `src/studio.h`, `src/scene.cpp` (Actor, keepHands, keepDoors), `src/pose.h`,
`src/car.h`, `src/car.cpp` (light natives), `src/ui.cpp` (Menu, Popup/askText, fly, editScreen),
`src/editor.cpp` / `src/exporter.cpp` (show/complete call sites), `src/spawn.cpp` (spawn API).

Legend: **[V]** verified by reading the cited file/line. **[A]** assumption/inference, marked as such.
All RVAs are `game_scarlett_master.exe 1.0.2.1` relative (game stamp `0x6AF783D4` — identical in the
add-on's `game.cpp:14` and our `game.cpp:16` **[V]**, so every game-side address/hash below is portable
as-is). "Host" = DominoGTA's `RockstarEditor.dll` build `kStamp=0x6B336A02, kImage=0x293000` (`fork.h:7`).

---

## 1. Architecture overview

The add-on is a **separate DLL** dropped next to the host editor. It never modifies the host file;
it binds by hardcoded RVAs (`fork.h`), checks the host PE timestamp+size (`known()`, `main.cpp:186`),
and MinHooks both game functions and host functions. Two threads matter:

- **game/tick thread** — all entity work, natives, `lights/objects/weapons/sirens/effects/groups::apply`,
  driven from the hook of the host's per-frame "show clip" function `kShow`.
- **picture/present thread** — all UI (`page.cpp`, `objectpage.cpp`, `guides.cpp`), driven from hooks of
  the host's tab bar / row / menu / fly functions. Shared state passes under `g_lock`
  (`common.h:58`, same design as our `common.h:162`).

Data flow per shown frame (`hkShow`, `main.cpp:123`): `weapons::apply` → host `g_show` →
`weapons::hold` → under `g_lock`: `sync()` sidecar setups, `setupOf(entry)` → `white::apply`,
`lights::apply`, `groups::apply`, `sirens::apply`, `effects::apply`, `objects::apply`.
`hkTick` (`main.cpp:154`) clears everything when the scene stops being shown (1.5 s grace).
`hkSave` (`main.cpp:175`) writes the `.studio` sidecar after the host saves its project.

### Initialization flow (`main.cpp start()`, line 206)

1. Wait up to 120 s for `GetModuleHandleW(L"RockstarEditor.dll")` (600 × 200 ms).
2. `known(mod)`: PE `TimeDateStamp == 0x6B336A02` and `SizeOfImage == 0x293000`, else stay off.
3. `game::waitForImage()`: find title image by stamp `0x6AF783D4` (module list, then VirtualQuery
   walk), scan `.pdata` for native handlers (ViceHook method: `cmp dword [rcx+10h],0 / js` → cold
   block with `mov r64, id`; ambiguous ids dropped), require > 1000 bound natives (`game.cpp:40-91`).
4. `MH_Initialize()`.
5. `objects::makeRoom()` — **before the game builds its pools**: hook pool-maker `0x16CBE00` to grow
   the script-records pool (each `0x78`) from 400 to 2000 when called from `0x5B49FD7` (`objects.cpp:84-90,336`).
6. `Sleep(1500)` — lets the host install its own hooks first.
7. Install game-side modules in order: `white`, `lights`, `effects`, `groups`, `boards`, `objects`
   (each verifies 16 leading bytes of every game function it uses before hooking).
8. `quietF11()` — byte-patch host `kF11=0xB467C`: `83 FF 7A` (`cmp edi, VK_F11`) → `83 FF FF`, so the
   host's fake F11 press during export (which vodka turns into a screenshot) compares against a
   nonexistent key (`main.cpp:195-205`). Our fork already solves this differently
   (`exporter::alertKey`, `studio.h:238`) — **do not port this patch** [A: our mechanism covers it].
9. Hook host `kShow=0xA4020`, `kTick=0xCB350`, `kSaveProject=0x7DB30`, then `installPage()`
   (`page.cpp:338`): hooks `kText, kRow, kMenu, kExportRows, kFly, kSetTab, kTabBar` — tab bar last,
   "it is what makes the tab reachable".

### Host binding contract (`fork.h`) — all host RVAs [V]

Data: `kScreen 0x24B784, kProject 0x24B788, kEntries 0x24B7C8, kDirty 0x24B7E0, kEntry 0x24B7E4,
kPlayhead 0x24B7E8, kFlying 0x24B7F4, kFlyCam 0x24B7F8, kCam 0x24B820, kOpen 0x24B750,
kScale 0x24B8E0, kWidth 0x24B8E4, kPopup 0x24B8F0, kExportEntries 0x24B670, kScriptCam 0x263FCC,
kMoving 0x278EA4, kHideUi 0x278EA7, kDrawList 0x278ED8, kTab 0x278EE0, kSliderHeld 0x278F60,
kWasFlying 0x278F6C`.

Functions: `kShow 0xA4020, kTick 0xCB350, kFly 0xDC230, kTabBar 0xEBA80, kSetTab 0xE90B0,
kMenu 0xCDA80, kRow 0xE7F00, kChoice 0xD1BA0, kSlider 0xE20B0, kExportRows 0xD92C0,
kSaveProject 0x7DB30, kText 0xE1450, kTextWidth 0xE18B0, kBox 0xD19B0, kGradient 0xD0010,
kOver 0xE2910, kClicked 0xFD9D0, kMouseDown 0xFDB00, kIo 0xFBA70, kPad 0xB36A0, kKeycap 0xDD490,
kTrack 0x82E80, kTrackName 0xED7C0, kAsk 0xD0EE0`.

Host struct layouts the add-on reads raw (none match our fork):
- `CamPose` 0x24 `{V3 pos; Quat q; float fov=50, focus}` — ours identical shape but field named `rot`
  (`clip.h:106`) [V].
- `Entry` 0xC0: `std::string clip, name` (0x20 each), `float in, out` at 0x40/0x44. Ours: `Entry`
  with extra fadeIn/fadeOut/volume/marks (`clip.h:160`) — use by reference, never by offset.
- `Clip` tracks span at **+0xF8** `{begin,end}`, stride **0x278**; Track byte 0 = is-vehicle;
  **held span +0x78** of `Held{float from; uint32 weapon, armed}`; **path span +0x90** of
  `PathKey{float t; V3 p; Quat q}` (0x20, the weapon's own recorded path); **pose +0x198**.
  Ours: `Clip.tracks` `std::vector<Track>`; `Track.type` (0 ped/1 vehicle/2 thing), `hand`
  (`HandKey{t,key}`, no `armed` flag), `pose` (`pose::Track`), **no weapon path track at all** [V].
- `Actor` 0x320: `int track` at 0, `uintptr_t ent` at +8, `Span<StandIn> standIns` at **+0x30**,
  held-weapon `Ent` at **+0x120**, u64 at +0x15C, int at +0x160 ("astray" counter), byte at +0x200
  ("gave up on the bare model"). Ours: `scene.cpp:18` `Actor` — completely different, no standIns [V].
- `StandIn` 0x38: `{uint32 weapon; int birth; double asked; uintptr_t ent; int gen, pad; Ent h` at
  0x20; `bool shown, plain, failed` at 0x30..}. **No equivalent in our fork** [V].
- Host actor span `kActors=0x264510`, player entity `kPlayer=0x264550` (used by sirens/weapons/dev).

### Our-fork equivalent table (verified)

| Add-on needs | Host source | Our equivalent |
|---|---|---|
| native call / base / safeRead / fn | own `game.cpp` | `game::call<R>`, `game::base`, `game::fn<rva>`, `game::safeRead` (`game.h`) — same design, same stamp [V] |
| track pos+yaw at t (`kTrack`) | `0x82E80` | `trackTarget(c,i,t,p,yaw)` `clip.cpp:999` (yaw-only, matches host semantics per `main.cpp:31` comment); full quat: `Track::at` `clip.cpp:61` [V] |
| track is vehicle | Track byte 0 | `c.tracks[i].type == 1` (`clip.h:72`) [V] |
| track name (`kTrackName`) | `0xED7C0` | `trackName(c,i)` `ui.cpp:496` ("Person/Vehicle/Thing N") [V] |
| track count / tracks span | Clip+0xF8 | `c.tracks.size()` / `c.tracks[i]` [V] |
| held weapon keys | Track+0x78 | `Track::handAt(t)` `clip.cpp:263`, `HandKey` (no `armed`) [V] |
| spawn/poll/drop (`kBegin 0xECB0/kPoll 0xF960/kDropBirth 0xED50`) | host fns | `game::beginSpawn/pollSpawn/dropSpawn` `spawn.cpp:186/220/230`, `Pool::Object` [V] |
| give weapon (`kGive 0xEEB0`), draw (`kDraw 0x99820`) | host fns | `game::beginGive` `spawn.cpp:202`; `N::SET_CURRENT_PED_WEAPON 0xAB6883F352096D4D` [V] |
| entity↔handle (`kEntity 0xB6E0`, `kHandle 0xC020`) | host fns | `game::pointerOf`, `game::handleOf` (mode 2) / `handleIfAny` (mode 0) `game.cpp:166-184` [V] |
| delete / alive / list / free (`kDelete 0xB4B0, kAlive 0xD220, kList 0xC240, kFree 0x2BF0`) | host fns | `game::deleteEntity`, `game::slotOf` (index\|generation), `game::live(Pool)` [V] |
| where / put (`kWhere 0xD2D0, kPut 0xCF00`) | host fns | `game::transformOf` / `game::setTransform` — same entity layout (+0x40 basis, +0x70 pos, +0x7C cell) and same 32 m cell split (`game.cpp:220-244`) [V] |
| skeleton (`kSkeleton 0xD200`) | host fn | `game::skeletonOf` (`S_PED_SKELETON 0x4e258a0`) [V] |
| mark-as-ours (`kMark 0x21060`) | host fn | no direct fn; our pattern is `N::AS_MISSION_ENTITY` via `game::own` (`scene.cpp:1163`) [A: semantics differ, rework] |
| quat→attach angles (`kAngles 0x5930`) | host fn | `eulerFromQuat` (`common.h:46`) [A: must verify the ATTACH native's angle convention matches; our ptx work verified the same Z-Y-X order for effect natives, `g_cfg.particleTurn`] |
| pose at t (`kPoseAt 0x526E0`), bone lookup (`kBoneIn 0x507C0`) | host fns | `pose::Track::sample(t,bones,layout)` (`pose.h:38`); bone records 0x50 stride, hash at +0x1C (`pose.cpp:349-405`) [V] |
| weapon path at t / path bone (`kPathAt 0x729D0, kPathBone 0x72C60`) | host fns | **no data source** — our clips do not record weapon transforms [V] |
| stand-in creation (`kStandIn 0xA7C80`) | host fn | **no equivalent** — our `keepHands` (`scene.cpp:1224`) arms stand-ins via natives instead [V] |
| export-ready hook (`kComplete 0x97C70`) | host fn | extend `scene::complete()` (`studio.h:26`, used by `exporter.cpp:579,668`) [V] |
| show/tick/save hooks (`kShow/kTick/kSaveProject`) | host fns | direct calls: `scene::show` from `editor.cpp:110,124` & `exporter.cpp:488`; tick = `editor.cpp runTick`; save = `saveProject`/`saveNow` [V] |
| screen/project/entry/playhead/cam/dirty | host globals | `ed::s` (`studio.h:247-264`: screen, project, entry, t, cam, fly, flying, dirty) [V] |
| script camera handle (`kScriptCam`) | `0x263FCC` | `scene.cpp` static `g_cam` (line 100) — needs an accessor [V] |
| draw list / IO / scale / popup / slider-held / hide-ui / moving | host globals | ui.cpp `D`, `ImGui::GetIO()`, `K`, `g_pop.on`, (no slider-held: our Menu is key-driven), `g_hideUi`, `g_moving` [V] |
| rows/choice/slider/menu/text-box wrappers | `kRow/kChoice/kSlider/kMenu/kAsk` | ui.cpp `Menu::row/number/choice/toggle` (154-205), `askText` (78) [V] |
| fly camera (`kFly` + `kFlyCam/kFlying/kWasFlying`) | host fn+globals | ui.cpp `fly(dt,e,c)` (565) writing `s.fly/s.flying` — refactor to accept a pose override for flyLight/flyObject [V] |
| object pool pointer (`kObjects 0x0ABBE2E8` in lights) | game data | `game::pool(Pool::Object)` reads exactly `0xABBE2E8`, same header layout (storage+0, stride+8, cap+0xC, flags+0x28, mask+0x30) (`game.cpp:135-148`) [V] |

Natives already in our `N::` that the add-on also uses [V]: `PLAYER_PED_ID 0x6471F11FF69D8A77`,
`SET_ENTITY_VISIBLE 0x37B27ED0E86B4B03`, `SET_ENTITY_ALPHA 0xE2618458F20896D4`,
`SET_ENTITY_COLLISION 0xF6BAC47309907DF6`, `FREEZE_ENTITY 0x294E68AB82610485`,
`SET_ENTITY_LOD_DIST 0x58378840A04BF80F`, `BONE_BY_NAME 0x3893EDB145357016`,
`ENTITY_BONE_POSITION 0xCB97E35A7D305AF1`, `CURRENT_PED_WEAPON 0x465FE2ABC5781BB4`,
`WEAPON_OBJECT_OF_PED 0x4BFA2EE339598764`, `HAS_PED_GOT_WEAPON 0x770BD74372134FD0`,
`SIREN_ON 0x2BD8340A7E0612F6`, `ENTITY_EXISTS 0xD1F0E9882BD42914`,
`SET_CAM_MOTION_BLUR 0x9BE7E061BA0276EC`, `SET_CAM_FOCUS_DISTANCE 0xE48A98CDEE0CD449`.
Natives the add-on uses that are **absent from our src** (grep verified, add to `N::`):
ATTACH `0x54F86920946442C7`, DETACH `0x4071352C9B321629`, IS_OBJECT `0xF3059961D8B11E46`,
shape-test PROBE `0x5CE1AA79C886F927` / PROBE_RESULT `0xAEF704E212175383`, weapon VALID
`0xA30CCB4C6C838EE9`, CAM_DOF `0x0B0E404D1B486BA1` / CAM_DOF_CLEAR `0x2CF00221E03938D8`,
the whole Photo-Studio light set, the FX_PLAY family, GUIDE/GUIDE_STYLE (lists per file below).

### Known semantic mismatches (verify before porting)

1. **Unarmed hash**: add-on `kUnarmed = 0xA2719263` (`weapons.cpp:13`); our `scene.cpp:16`
   `kUnarmed = 0x5595784F` ("what GET_CURRENT_PED_WEAPON says of an empty hand"). Different hashes —
   the host's held-key domain vs our recorder's. Check which domain our `HandKey.key` uses before
   comparing. [V both values; A: they name the same concept in different hash domains]
2. **SET_SIREN**: add-on `0x1B9107B9A2DDFF65` (`sirens.cpp:10`) vs our `N::SET_SIREN 0xBF8DB1700AE93DC1`
   (`game.h:141`, used at `scene.cpp:1447`). Same game build, two different natives both called
   "set siren" — semantics/signatures must be checked, not assumed. `SIREN_ON` is identical. [V]
3. **handleOf mode**: host wrapper uses mode **200** (`sirens.cpp:17`, `weapons.cpp:54`,
   `objects.cpp:51`); ours mode **2** (`game.cpp:167`). Our `handleIfAny` (mode 0) exists because
   walking pools with handle-creation overflowed the game's script-attachment table and trapped it
   (`game.cpp:174-177` comment). **Any port that walks pools (sirens, objects::actorOf, lookAhead)
   must use `handleIfAny`, not `handleOf`.** [V]
4. **Recording coverage**: our fork records vehicle light groups (`car::LightKey`, `Track::lightsAt`)
   and the siren bit (`DamageKey.bits>>24`, `recorder.cpp:635`, played at `scene.cpp:1446`). The
   add-on assumes clips record neither (`sirens.cpp:1-3`). Its "Auto" heuristic (drives > 5 m in first
   10 min) can be replaced by recorded data in our fork. [V]
5. **No weapon path in our clips**: grip learning (`weapons.cpp learn`) consumes the host's recorded
   weapon path + pose; our format v17 has neither weapon transforms nor an `armed` flag. [V]
6. **Yaw-only attachment frames**: host `kTrack` returns "a turn about the up axis" (`main.cpp:31`);
   use `trackTarget` (yaw-only) for `frameOf`, not `Track::at` (full quat), or attached lights/props
   will tilt with bodies. [V]

---

## 2. Per-file analysis

### boards.cpp — difficulty: EASY (pure game-side, drop-in)
- **Purpose**: guards the engine's "picture boards" (texture-flipbook screens) against use-after-free:
  a board caches texture pointers without owning them; when the game frees them mid-display the next
  step reads freed memory. Before each step, re-look-up every picture and empty the list if stale.
- **Game-side**: MinHook of `kStep 0x00CFBF70` (board step). Byte-verified helpers: `0x00CFC0F0`
  (fill list), `0x00CFC260` (next picture), `0x04E34680` (record by entity id at ent+0x9C),
  `0x050385B0` (is shape loaded), `0x04E3EE00` (set has pictures), `0x002E7220` (picture by name hash).
  Struct reads: Board `{room,count @0,4; pictures @8; nameRoom,names @0x10,0x14; name @0x18}`;
  record+0x10 → shape; shape+0x48 = texture-set id (mask 0x1FFFFFFF); picture+0x28 = resource ptr.
  SRWLOCK serializes steps; AV during step is swallowed (board itself freed). `report()` logs counts.
- **Host couplings**: none. Uses only `game::base/safeRead`, `logf`, `nowSec`.
- **Data/UI**: none.
- **Port**: copy as-is against our `game::`; add the 7 sites to `sites.h` with their 16-byte checks
  (already quoted in the file). `tests/boardtest.cpp` maps the exe with
  `DONT_RESOLVE_DLL_REFERENCES` and exercises the guard offline — portable test, worth keeping.

### catalogue.cpp / catalogue.h — difficulty: EASY (pure data)
- **Purpose**: the object catalogue: 19 categories (`kPropGroups`, first/count indices) and 4773
  model names (`kProps`), names only. From Kerosene `data/objects.txt` via VISE (MIT, THIRD_PARTY.md).
- **Game/host deps**: none. `catalogue.h` declares `modelHash/propTitle/findProps/typedModel` but
  they are **defined in setup.cpp** [V].
- **Data**: compile-time const arrays; groups sum to 4773 (selftest checks). No runtime file.
- **Port**: copy both files unchanged.

### common.cpp / common.h — difficulty: EASY (merge/dedupe)
- **Purpose**: V3/Quat math (slerp, mul, conj, rotate, quatFromBasis, quatFromEuler Z-Y-X,
  eulerFromQuat), logging to `RockstarEditorStudio.log`, `dataDir()/projectsDir()`, utf8/wide,
  `g_lock` recursive mutex, `nowSec`.
- **Deps**: none game/host. Our `common.h/.cpp` already contains the identical math and helpers
  (same lineage) plus `joaat` and `Config` [V].
- **Port**: do not duplicate — use our common; keep the add-on's separate log file name if desired.
  Note the add-on's `eulerFromQuat` returns `{pitch, roll, yaw}` with roll from `atan2(-r.z,u.z)` —
  compare against ours before reuse (both files claim the same convention; ours is the reference).

### dev.cpp — difficulty: MEDIUM (optional, dev-only)
- **Purpose**: `STUDIO_DEV` builds only: reads one-shot commands from `RockstarEditor\studio-dev.txt`
  (open, key, wait, overlay, drop, count, slow, far, gap, gun, siren, studio, objects, tab, time,
  play, cam, ui, mouse, check, props, answer, save, moving, var, fx, potency, setup, info), plus a
  vectored exception handler that logs FAULT stacks with editor+RVA/studio+RVA names, and exported
  `StudioOff()` (disable all hooks).
- **Host couplings**: `fork::at` on `kTab/kPlayhead/kFlying/kMoving/kCam/kScreen/kOpen/kEntry/kEntries/kScriptCam`,
  plus raw host RVAs `0xCAB50` (open-editor fn), `0x2662A9` (overlay byte), `0x278EA0` (key int),
  `0x24B7EC` (playing byte). Drives `weapons/sirens/lights/objects` dev hooks.
- **Port**: optional last. Our fork already has a dev console (`dev::start/tick`, `research.cpp`)
  and `input::virtualKey/virtualMouse` — reimplement commands there instead of porting the file.

### effects.cpp — difficulty: MEDIUM (mostly game-side; two host rebinds)
- **Purpose**: Photo Studio filters/picture sliders written into the engine **time cycle** after its
  own update each frame (so they revert when we stop), plus the lens: DOF, motion blur, focus guide,
  and the named "PhotoMode_Sharpness" effect.
- **Game-side**: MinHook `kUpdate 0x052A9590` (timecycle update; 16-byte check quoted). Data:
  `kFrame 0x0AB48D40` (float array of current values, index < 4096), `kNames 0x0764B2C8` (ptr to
  `{joaat, index}` pairs), `kNameCount 0x0764B2D0` (u16, filled during load; waited up to 120 s).
  Ops: Blend/Warm/Add/Scale/Most on named vars (`postfx_color_grading_alt_*`,
  `postfx_white_balance_*`, `postfx_vignette_intensity`, `postfx_noise`, `postfx_intensity_bloom`,
  `postfx_lens_flares_intensity`, `chrom_aberration_coeff[2]`, `postfx_uv_transform_flip_x`,
  `postfx_local_exposure_*`, `lens_dist_coeff`, `postfx_desaturation`, `postfx_exposure`,
  `postfx_exposure_adaptation_reset` (10-frame reset on exposure change), the 27-name `kWorld[]`
  list scaled by `fx.world`, `brdf_glints_global_microfacet_density` ≤ .5 below world .25,
  `postfx_exposure_max` ≤ 1+5·world).
  Natives: CAM_DOF `0x0B0E404D1B486BA1` (packed 0x20 `CamDof{fnum,lo,hi,focal,focalLo,focalHi,useFnum,...}`),
  CAM_DOF_CLEAR `0x2CF00221E03938D8`, FOCUS_DISTANCE `0xE48A98CDEE0CD449`, MOTION_BLUR
  `0x9BE7E061BA0276EC`, GUIDE `0x644F42ECD6C19481`, GUIDE_STYLE `0x120682EEA28614CE` (12 floats),
  FX_PLAY `0x4750A74C6472A2B3`, FX_STOP `0x0A91EC79125A3413`, FX_PLAYING `0x651F95D81107C58A`,
  FX_STRENGTH `0xA4D48DB9354B22D2`, FX_POTENCY `0xE923AD9F068D0F54` (dev). Lens math: 24 mm sensor,
  `fNumber = 1.4·(22/1.4)^aperture`, `focal = 12/tan(fov/2)`, hyperfocal sharp range.
- **Host couplings**: `fork::track(clip, x.focusOn, t, ...)` for focus-on-track (→ `trackTarget`);
  `scriptCam` int passed from `at<int>(kScriptCam)` (→ expose `scene::g_cam`); `Fx` is add-on-owned.
- **Data/UI**: `Fx` struct (setup.h); `kFilters[11]` names; rows drawn by page.cpp.
- **Port**: hook + var engine drop-in; rebind the two host reads. DOF needs our script-camera handle.

### game.cpp / game.h — difficulty: EASY (reuse ours)
- **Purpose**: title-image discovery, native binding by `.pdata` scan, guarded `callNative`
  (bad-hash blacklist after 5 faults), `Cells` argument packing, `call<R>`.
- **Host couplings**: none. Our `game.h/.cpp` is the same design with the same stamp and more
  (sites, pools, spawns, `replaceNative`). The add-on's `Ent{a,b}` matches ours.
- **Port**: keep ours; the add-on code compiles against our `game::` with minor signature checks
  (our `Cells::add(void*)` non-const vs add-on `const void*` — trivial).

### groups.cpp — difficulty: EASY (pure game-side)
- **Purpose**: World/Street/Vehicle light dimming. Scales brightness where the engine computes it:
  per-light near camera, instanced copies, glow glass/tubes, and the far-away aggregate. Studio
  lights and user-placed lamp objects are exempt (`keep()`).
- **Game-side**: four MinHooks, each 16-byte-checked: `kBrightness 0x00225B60`
  (`(light, float* out, u64, u64)`; owner ptr at light+0xE8), `kDescribe 0x0013B5A0`
  (`(thing, owner, out, float* brightness, ...)`; only scale when return address == `kCopiesAsk
  0x002A4D9C` — other callers already scaled), `kGlow 0x0509EB20` (owner at thing+0x100, brightness
  at out+0xC), `kFar 0x035CCBE0` (after it, multiply floats `kFarMap 0x08981F9C` by world scale and
  `kFarVehicles 0x08981FAC` by vehicle scale). Classification: owner[0x30]==2 → Vehicles; ==4 +
  street-lamp shape heuristic (model bbox at model+0x30/+0x40: hi.z≥4, lo.z≥−1.5, narrow footprint
  ≤2.5; light z at light+0x78 vs owner+0x78: up≥3.5, ≥.6·hi.z, ≤hi.z+1) → Streets; else World.
  Hooks run on several engine threads — atomics only.
- **Host couplings**: none direct; `own` pointer comes from `lights::holder()`, `keep()` list from
  objects.cpp (both add-on-owned).
- **Port**: drop-in. Exemption wiring stays inside the ported modules.

### guides.cpp — difficulty: HARD (UI merge + fly refactor; math portable)
- **Purpose**: in-picture overlays never exported: light cones/reach/rings, drag handles (centre dot,
  3 axis arrows, aim ring), object boxes/rotation rings, composition grids and frame guides;
  fly-the-light / fly-the-object by reusing the editor's camera flight.
- **Game-side**: none (pure projection math + ImGui draw list).
- **Host couplings** (all UI): `at<ImDrawList*>(kDrawList)`, `fn<ImGuiIO*()>(kIo)`, `scale()`
  (kScale), `kMouseDown/kClicked` for mouse, `kPopup` and `kSliderHeld` for "free mouse" test,
  `kText` for labels, `kMoving/kHideUi`; `fly()` swaps `at<CamPose>(kFlyCam)`, `kFlying`,
  `kWasFlying` around the host `kFly(dt, entry, clip)` call, then diffs start/end pose to get
  move/turn/tilt/roll/zoom deltas. `static_assert`s on host ImGuiIO offsets (DisplaySize 8,
  MousePos 0xE0, MouseWheel 0xF0, KeyCtrl 0xFC) — irrelevant once we use our ImGui directly.
- **Our equivalents**: ui.cpp `D`/`K`/`W`/`H`/`P()`, `ImGui::GetIO()`, `input::down`, `g_pop.on`,
  `g_moving`, `g_hideUi`; our `fly(dt,e,c)` (ui.cpp:565) writes `s.fly` — refactor it to fly an
  arbitrary CamPose (or extract the input→delta core) instead of the global-swap trick.
  Projection uses `n.cam.fov` and `basisFromQuat` — same math as ours.
- **Port**: rewrite the binding layer (~15 call sites), keep all geometry/drag code. The fly
  refactor is the only delicate part (our fly also writes markers on release — must be inhibited
  while flying a light/object).

### lights.cpp — difficulty: MEDIUM (big game mechanism, small host surface)
- **Purpose**: the game's own Photo Studio "managed lights" without entering photo mode (which would
  pause the game). Up to 5 lights per clip; presets, shapes, colours, intensity; keeps the invisible
  holder object alive near the camera; forces the engine to build/rebuild lights after seeks.
  Technique from ViceEditor (MIT).
- **Game-side** (all 16-byte-checked, `lights.cpp:77-86`):
  - Hook `kBegin 0x02361930` (manager begin): when our flag `g_asked` is set, skip the photo-mode
    start (`*m=0`) and call only `kPresetsFn 0x02361A20` (load presets).
  - Hook `kIsPhoto 0x04EEC1E0` ("is photo mode", `cmp ecx,2; sete al`): answer true only for two
    return addresses — `kLitAsks 0x02362133` (light builder) and `kLampAsks 0x017BE125+5` (lamp
    drawer, only while the lamp guide is on). Everyone else hears false.
  - Direct calls: `kAttach 0x02361D60` (attach manager to holder object), `kDelete 0x035C4BA0`
    (delete holder entity by handle), `kRecord 0x05162130` (record by id), `kRebuild 0x035C9E90`
    (rebuild object), `kUpdate 0x02361430` (recompute lights).
  - Data: `kManager 0x0A02D000` (ptr to manager: +0x24 light count, +0x28 array stride 0x90
    [+0x80/+0x81 dirty bytes, +0x88 description ptr], +0x48 holder handle; `kNoHolder 0x1FFFF`);
    `kObjects 0x0ABBE2E8` (object pool — same as our `game::pool(Pool::Object)`). Holder entity:
    +0x70 pos, +0x7C int16 cell (×32 m), +0x9C id; record +0x2C count/+0x30 array, per-light +0xA4
    built-word (0x7FFE = not built); rec[0x59] |= 2 asks rebuild.
  - Natives (29): ACTIVATE `0x8A1A5522F534D835`, ADD `0x11368BCD95E31E73`, REMOVE `0xF29380B47E3A6801`,
    PRESET_COUNT `0x93E605BB2CA1AE3F`, PRESET_MAX `0xF4B208C4B724634B`, PRESET `0x0321DB0FF7E8A7FE`,
    POS `0x6DE1B7DFF88BCCBE`, DIR `0xC0BACCE30B51C3D2`, TANGENT `0x36689205015F57C6`,
    COLOUR `0x35C71FAC24C9D519`, INTENSITY `0x30C8ED8D2018A988`, FALLOFF `0x7EB0DE33FDE2E64E`,
    VISIBLE `0xE998671F8936516F`, PRESET_CURVE `0x97A19F4DC914609B`, AREA_SCALED `0xE3CE3A8A20411C7B`,
    AREA_H `0x96E1A749575028DD`, AREA_W `0xF01696A418381024`, EASING `0x1D77FD96640D7676`,
    TYPE `0x878AF648126F5AA0`, INNER `0x58ED5B3D7759DB80`, OUTER `0x7F915646B0FA53CA`,
    RECT_LEFT `0x68AB1A770D784686`, RECT_RIGHT `0xBC6DD5B70B37AD93`, RECT_BOTTOM `0x83F2E001054E1B01`,
    RECT_TOP `0xDCB62106D19F9F6E`, EDITING `0x6FA839AEDCE7E1F0`, PICKED `0x52D6F505B13A14A4`,
    ENABLE_PED `0xC69645F312B47851`, DISABLE_PED `0xE9017602FFA7F6F6`, PLAYER_PED `0x6471F11FF69D8A77`.
    Brightness = EASING(PRESET_CURVE(preset), level/100, .001, PRESET_MAX(preset)) × (w·h if
    AREA_SCALED). Setter spam is suppressed by a per-light `sent[24]` cache (every setter makes the
    engine relayout). `usable()` brings the system up over ≥.5 s + preset-count frames; reading
    presets too early crashes. ENABLE_PED on the player while in use (photo mode normally hides it).
  - Holder maintenance: `renew()` (holder gone → mark all descriptions freed, kUpdate),
    `attachAgain()` (delete old holder, kAttach new, re-dirty), `keepHolder()` (re-create when >100 m
    from camera), `mend()` (builtState==0 → rec[0x59]|=2 + kRebuild), `update()` (run kUpdate when
    dirty bytes set — the editor holds the engine loop still, so we do its step ourselves).
- **Host couplings**: only `frameOf()` → `fork::track` / camera pose (→ `trackTarget`),
  `trackIsVehicle` for aim chest-height (+.35 m). `Light/Setup/CamPose` are add-on-owned types.
- **Data/UI**: `Light` struct + `kPresets[6]` (title hashes `0xE86B776B` Stage Light, `0x8B228D7F`
  Reflector, `0x88C6A4A7` Camera Flash, `0xE3A00975` Ring Light, `0x05FCF8DE` Softbox, `0x1FA6C67D`
  Bulb) in setup.cpp; lamp guide via EDITING/PICKED natives.
- **Port**: mechanism copies verbatim; rebind frameOf; call `lights::apply/clear` from our tick
  around `scene::show`. The is-photo return-address filter is game-side and stays valid.

### main.cpp — difficulty: HARD (rewrite as integration; concepts simple)
- **Purpose**: DllMain worker, host build check, sidecar persistence, the three host hooks
  (show/tick/save), screen watching, setup↔entry matching.
- **Host couplings**: everything in §1's flow: `kShow/kTick/kSaveProject` hooks; export detection by
  return-address window `0xC1470..0xC1835` inside kShow callers; `at<ProjectHead>(kProject)`
  (`{std::string file,name}`) for the sidecar path `Projects/<file>.studio` (only if matching
  `.rproj` exists); `at<int>(kScreen)` (≤2 = menus → drop loaded setups; ==3 project menu →
  `projectShown()` load; ==4 edit); `at<Entries>(kEntries/kExportEntries)` for `sync()` and
  `setupOf(entry)` (pointer-into-span index); `at<uint8_t>(kDirty)=1` for `changed()`;
  `kTab==3 && g_ui.studio && !kHideUi` editing gate; `kOpen`, `kScriptCam`.
- **Data**: `.studio` sidecar read/write via `readSetups/writeSetups` (setup.cpp), atomic
  tmp+rename; `matchSetups` re-associates setups after cut/split/trim/delete/move.
- **Our integration points** [V]: apply chain after `scene::show` in `editor.cpp:110,124` (edit) and
  `exporter.cpp:488` (export — replace return-address export detection with `exporter::active()`);
  clear-on-idle in our tick (editor.cpp runTick) mirroring hkTick's 1.5 s grace; sidecar save inside
  `saveNow`/`saveProject`; `setupOf` keyed by `ed::s.entry` + clip id (our exporter works on a copy
  of the project — pass setups along or key by clip id, not pointer). `g_now` (Now struct) filled
  from `ed::s` under g_lock in ui draw instead of hkFly.
- **Port**: rewrite ~200 lines against our source; keep `sync/matchSetups/load/save` logic intact.
  Do **not** port `quietF11` (our exporter already handles the F11 alert, `studio.h:238`).

### objectpage.cpp — difficulty: MEDIUM (rows map 1:1; needs tab infra)
- **Purpose**: Objects tab rows: Place (category/search/ghost preview/"Same as in View"), Edit
  (move/ground/camera, XYZ nudge, turn/tilt/roll, size/opacity, follows/held-by, timed visibility,
  sight distance, duplicate/delete/use-in-all), Sets (save/load `.objects` files).
- **Game/host couplings**: via add-on APIs only (`objects::add/choose/inView/seen/toGround/setRide`,
  `trackIsVehicle/trackCount`, `fork::at<uint8_t>(kMoving)`), host text box `ask` (→ our `askText`,
  ui.cpp:78 — exact signature match), host row wrappers via `Rows` (→ our `Menu`). `Rows::lit()/
  near_()/skip()` read the host menu's raw state (`(int*)m)[6]` etc.) to drive the ghost preview only
  for the highlighted, on-screen row — our `Menu` exposes `selected()` and `m.top/shown`
  (ui.cpp:153,148) so this maps cleanly [V].
- **Data**: Object Sets = `RockstarEditor\Object Sets\<name>.objects`, same text format as sidecar
  but one Setup `{clip="set", out=1, props}`; filename sanitization, never overwrite (appends " 2"…).
  Load appends props up to kMaxProps=100.
- **UI**: `objectRows` chooses Place/Edit/Sets page; `objectMenu()` returns the menu-id string used
  for scroll/selection persistence ("objects"+group+search / "objectsedit" / "objectsets") — our
  `Menu` already keys `g_menus` by id string [V].
- **Port**: mechanical translation of ~40 row calls to `Menu::row/number/choice/toggle`; ghost
  preview needs the "is this row lit and visible" adapter.

### objects.cpp — difficulty: MEDIUM
- **Purpose**: spawns/places/attaches up to 100 game objects per clip on the game thread; ghost
  preview at screen centre while choosing; "same as in view" ray-pick of world objects; ground
  snapping; bone attachment to peds; export gating; script-records pool headroom.
- **Game-side**:
  - `makeRoom()`: hook pool-maker `kPoolMake 0x16CBE00`; when return address == `kRecordsMade
    0x5B49FD7` and each==0x78 and size<2000 → size=2000. Records pool ptr `kRecords 0x7BC4FD8`
    (+0xC size, +0x10 used; code check at `kRecordsUse 0xCB594D`). `crowded()` refuses new objects
    when spare < max(100, size/6); `spare()<40` evicts the newest object.
  - Fade list `kFades 0x765A750`: 96 × `Fade{ent,alpha,frame,once}` (code check `kFadesUse
    0x25F65F4`); the editor fills it with fully-visible actors, so an idle slot is evicted
    (ALPHA_RESET on its handle) when an object needs transparency.
  - Natives: FREEZE/COLLISION/VISIBLE/ALPHA `0xE2618458F20896D4`/ALPHA_RESET `0xB88626548BB4610B`/
    LOD_DIST `0x58378840A04BF80F`/ATTACH `0x54F86920946442C7` (h, who, bone, pos, euler-rad,
    false,false,false,false, 2)/DETACH `0x4071352C9B321629`/BONE `0x3893EDB145357016`/
    IS_OBJECT `0xF3059961D8B11E46`/PROBE `0x5CE1AA79C886F927` (from, to, -1, Ent{}, 4)/
    PROBE_RESULT `0xAEF704E212175383` (h, &hit, at[4], normal[4], &Ent, false; ==2 && hit).
  - Entity reads: model ptr at e+0x20, bbox lo/hi at model+0x30/+0x40, hash at model+0x60
    (same as our `game::modelOf`); `put()` writes basis+scale and 32 m cell remainder exactly like
    our `game::setTransform` [V].
- **Host couplings**: spawn family (`kBegin/kPoll/kDropBirth/kDelete/kAlive/kHandle/kWhere/kPut/
  kList/kFree` — all have our `game::` equivalents, §1 table); `kComplete 0x97C70` hook
  (`hkComplete` returns false while `weapons::waiting()` or objects settling, 25 s cap) → extend
  our `scene::complete()`; `fork::track/trackIsVehicle` for frames; `actorOf()` finds the live
  entity nearest the recorded pos by walking `list(pool)` (→ `game::live`, **handleIfAny**);
  `setupOf(entry)`/`changed()` (→ our sidecar layer).
- **Data/UI**: `Prop` (setup.h), `Seen/Look` cross-thread snapshots under g_lock; `kParts[9]` bone
  names (`ph_r_hand`, `ph_l_hand`, `skel_head`, `skel_spine3`, `skel_pelvis`, `skel_r_foot`,
  `skel_l_foot`, `skel_neck0`) — joaat via our `joaat`.
- **Port**: rebind ~12 wrappers; keep lifecycle/ghost/ray/attach logic. Our `beginSpawn` already
  handles model load + script-thread ownership (`spawn.cpp`), matching the host's contract
  (birth id → poll → entity) [V]. Verify pool-record headroom interplay with our `kMostOf` caps.

### page.cpp — difficulty: HARD (biggest UI merge)
- **Purpose**: the Studio tab itself: Lights/Camera/Picture pages of rows, plus the tab-bar hijack
  that makes Studio/Objects reachable, and the per-frame UI capture (`g_now`).
- **Host couplings** (all of them):
  - Hooks: `kTabBar 0xEBA80` (redraws bar with 6 places CAMERA/EFFECTS/CLIP/STUDIO/OBJECTS/EXPORT;
    maps shown 3/4 → real tab 3 = host Export), `kSetTab 0xE90B0` (Q/E cycling through 6 places;
    return address `kCycleBack 0xD5AB8`识别), `kExportRows 0xD92C0` (draws our page instead of
    export rows when studio()), `kRow 0xE7F00` (suppresses host export rows when caller in
    `kPageFrom 0xD8B23..kPageTo 0xD8E63`), `kMenu 0xCDA80` (renames menu id to
    studiolights/studiocamera/studiopicture/objectMenu() for scroll state; calls `projectShown()`),
    `kFly 0xDC230` (fills `g_now{entry,clip,cam=at(kCam),t=at(kPlayhead),setup}`; routes
    flyLight/flyObject; draws guides), `kText 0xE1450` (renames "MOVING THE CAMERA" banner).
  - Drawing helpers called by RVA: `kBox/kKeycap/kTextWidth/kOver/kClicked/kGradient/kPad/kChoice/
    kSlider/kAsk`; globals `kTab/kMoving/kHideUi`.
  - `Rows` adapter (studio.h:94) reads host menu internals for lit/near/skip.
- **Our fork**: **no tab bar exists** — `editScreen()` (ui.cpp:647) is a single Menu (clip or marker)
  + timeline [V]. Port = add a tab strip to editScreen (or a top-level "Studio/Objects" menu entry)
  and draw the three pages with our `Menu`; `Rows` becomes a thin adapter over `Menu`
  (row→row, choice→choice, slider→number, toggle→toggle, who→trackName choice). `hkFly`'s capture
  becomes direct fill of `g_now` from `ed::s` in draw; `hkText` rename becomes a string choice in
  our moving-banner (ui.cpp:686). Return-address filters disappear entirely (we own the callers).
- **Data/UI content**: lightRows (add/select/move/preset/intensity/falloff/HSV/type/angles/area/
  rotation/follows/point-at/duplicate/delete + world/street/vehicle sliders + police lights +
  guides/lamp toggles), cameraRows (DOF/focus-on/aperture/f-stop/shutter/grid/frame guides),
  pictureRows (11 filters + 13 sliders + sharpness/mirror/reset), "Use for All Clips".
- **Port**: the row content translates almost line-by-line; the hook machinery is deleted, not
  ported. This is the largest single merge but low mystery — full source on both sides.

### setup.cpp / setup.h — difficulty: EASY (pure logic/data)
- **Purpose**: `Setup{clip,in,out,lights,props,fx}`; presets; HSV→RGB; direction/angle helpers;
  the `.studio` text serializer with clamping (`tidy`), clip-change matching (`matchSetups`),
  prop pose math (`poseOf/setPose/lowest/rayBox`), `modelHash` (MurmurHash3 x64-128 low half,
  lowercased, `\`→`/`), `propTitle`, `findProps`, `typedModel`, `newPropId`.
- **Deps**: none host/game. `g_setups` global lives here.
- **Data format** (writeSetups/readSetups): header `rockstar-editor-vi-studio 1`; per clip
  `clip <in> <out> <name>`; `light k=v…` (24 fields: on ride target aim x y z pitch yaw roll preset
  type inner outer w h recth rectv level reach colour hue sat val); `object 0x<16hex> <name> k=v…`
  (16 fields: on ride target part x y z pitch roll yaw scale opacity sight timed from until);
  `picture k=v…` (27 fx fields). Floats `%.9g`; parse tolerant (atof, clamps, NaN rejected,
  ≤5 lights/≤100 props). `matchSetups`: 4 passes (both ends → one end → split-share → same-count
  fallback), nearest-in-order wins.
- **Port**: copy unchanged; selftest.cpp covers it (including 20 000 mutation fuzz iterations) —
  keep the test.

### sirens.cpp — difficulty: MEDIUM
- **Purpose**: flashing lights of police/ambulance/fire vehicles during playback; sound stays off.
  Auto = on for vehicles that drive (>5 m bbox over first 10 min sampled at .5 s); On = all; Off = none.
- **Game-side**: `lightsOf` = fn `0x4E9DBE0` (*(u32*)(e+0x9C)) → vehicle light component;
  `hasMode` = fn `0x3D1DDC0` (l+0x6C id, l+0x70 u64, mode hash); mode hashes at `kModes 0x065462B0`
  ([1] and [2] both present = flashes). Natives: SIREN_ON `0x2BD8340A7E0612F6`, SET_SIREN
  `0x1B9107B9A2DDFF65` (**differs from ours — §1 mismatch 2**), MUTED `0xA8F21F3C1960BF50`,
  NO_DRIVER `0x4691430DE010F97C`, ENGINE `0x3465D18749B305EB`, EXISTS `0xD1F0E9882BD42914`.
  On: ENGINE(true,true,false) + NO_DRIVER(true) + MUTED(true) + SET_SIREN(true); off reverses engine.
  Dev-only RVAs: `0x6BD80` (power), `0x19B8030` (force mode), `0x509F480` (lamp list), l[0x61] bit 2.
- **Host couplings**: `fork::at<Span>(kActors 0x264510)` stride 0x320, `track=*(int*)a`,
  `ent=*(uintptr_t*)(a+8)`; `kHandle 0xC020` (mode 200); `fork::trackIsVehicle/track/trackName`.
- **Our rebind**: iterate `scene::g_actors` (needs an accessor; Actor.track/.ptr/.pool [V]) or
  `game::live(Pool::Vehicle)` matched to tracks by position; `game::handleIfAny` for handles;
  `trackTarget` for the drives-test. **Design choice**: our clips already record the siren bit
  (`DamageKey.bits>>24`) and light groups — prefer recorded state over the Auto heuristic, keep
  Auto only for old clips. Also our `keepDamage` already sets sirens on playback
  (`scene.cpp:1446`) — avoid double-driving.
- **Port**: medium; mostly iteration rebinding + one native-hash verification.

### studio.h — difficulty: EASY (header, adapt)
- **Purpose**: the add-on's internal API surface (namespaces lights/white/effects/groups/sirens/
  objects/weapons/boards, `Placed/Rows/Ui/Now`, `g_ui/g_now`, `setupOf/changed/projectShown/
  installPage/drawGuides/propFrame/flyLight/flyObject`, dev externs).
- **Port**: keep as the ported modules' contract; replace `fork.h` include with our headers;
  `fork::Clip` → `Clip`, `fork::Entry` → `Entry`, `fork::CamPose` → `CamPose`.

### weapons.cpp — difficulty: HARD (deepest coupling; partial redesign needed)
- **Purpose**: (a) replace the host's grey bare-model weapon stand-ins with the **real weapon
  object** (with parts) without touching the player's inventory; (b) fix held weapons to the hand
  with a grip **learned from the recording** instead of following a slightly-off recorded path.
- **The unseen-ped trick** (`fetch`, line 86), step by step with what each step needs:
  1. `begin(modelOf(actor), actorPos - {0,0,25})` — host `kBegin 0xECB0` spawn of an unseen ped
     25 m below, model like the holder's. → our `game::beginSpawn(Pool::Ped, model, at, 0)`.
  2. `poll(birth,&ped)` — host `kPoll 0xF960`; `alive(kPeds,ped,&gen)` — host `kAlive 0xD220`.
     → our `pollSpawn` + `slotOf`.
  3. `handleOf(ped)` — host `kHandle 0xC020`; COLLISION(false,false,false), FREEZE(true) natives.
     → our `handleOf` (single entity, mode 2 fine) + same natives in `N::`.
  4. `order(kGive 0xEEB0, h, weapon)` — host give-weapon wrapper; then poll CURRENT
     `0x465FE2ABC5781BB4` until held==weapon; if not drawn, `order(kDraw 0x99820)`; if not
     owned, HAS_WEAPON `0x770BD74372134FD0` check and re-give. → our `beginGive`/
     `N::SET_CURRENT_PED_WEAPON`/`N::HAS_PED_GOT_WEAPON` (keepHands already does this dance,
     `scene.cpp:1224`).
  5. `TAKE = WEAPON_OBJECT_OF_PED 0x4BFA2EE339598764` → the real weapon object Ent;
     `entityOf` — host `kEntity 0xB6E0` → our `pointerOf`. Then `sendAway` (drop birth, destroy
     ped via host `kDelete 0xB4B0` → our `deleteEntity`), max 3 concurrent, 3 tries, 15 s patience.
  6. Install into the host StandIn: FREEZE/COLLISION/VISIBLE(false,false) on the object, drop the
     old bare-model birth, destroy old stand-in entity, `mark(e,true)` — host `kMark 0x21060`
     (ownership flag; → our AS_MISSION_ENTITY pattern [A]), write `s.ent/s.h/s.gen`, clear
     `shown/plain/failed`, and clear Actor+0x200 / +0x15C (host "gave up" state).
     **None of these Actor/StandIn fields exist in our fork.**
  7. `unhide` (line 59): weapons have a draw-gate the script can't reach — call vtable+0x1E0
     `(e, 4, true, true)` unless e+0x34 bit 0 set. Game-side, portable.
  - Player special case (`apply`, line 244): never give the player a weapon; instead pre-create
    host stand-ins via `kStandIn 0xA7C80 (Actor*, track, weapon)` for recorded-but-unowned weapons
    every 6th frame, so the host shows them; `waiting()` gates export up to 25 s.
- **Grip learning** (`learn`, line 183): reads host Track held span (+0x78) and path span (+0x90);
  for ≤400 sampled times when this weapon was armed: `recorded()` (line 158) calls host
  `kPathAt 0x729D0` (weapon path pos/quat at t), `kPathBone 0x72C60` (which bone the path rides),
  `kPoseAt 0x526E0` (pose track at +0x198 → bone list), `kSkeleton 0xD200` (entity skeleton),
  `kBoneIn 0x507C0` (bone transform in person frame); composes weapon-in-hand transform, scales by
  real-vs-recorded forearm length (BONE `0x3893EDB145357016` on `skel_r_hand`/`skel_r_forearm`
  joaat, BONE_AT `0xCB97E35A7D305AF1`); `aGrip()` plausibility (≈90° to hand, palm-ahead box);
  clusters within 1.2 cm / 6°, averages the biggest cluster; `known` if ≥4 and ≥4% (or all).
  `hold()` (line 272) then ATTACHes the held weapon Ent (host Actor+0x120) to the holder's hand
  bone with the learned offset and `anglesOf` — host `kAngles 0x5930` quat→game-attach-angles;
  zeroes Actor+0x160 so the host doesn't count it astray.
- **Our-fork reality**: no StandIn mechanism, no weapon path in clips, no `armed` flag, different
  Actor. Part (a) is largely moot if our native-given weapons are already real objects [A — verify
  in game]; part (b) needs **new recording data** (weapon entity transforms per sample, or accept
  the game's default grip). The unseen-ped fetch itself is fully rebuildable from our spawn/give/
  weapon-object natives. Dev-only extras: game RVAs `0x4e3bfa0/0x4e8f430/0x92ab4d4/0x4eaa5a0/
  0x4dd11b0` (draw-switch mask/gate), natives `0x4035EC575E89D2A4`, `0x14AD5039F891B91F`,
  `0xA89B909E4BE89767`, `0xB36896BA43D65676`, `0x40A63F48119529C5`, `0x12D3576537BEEAC2`.
- **Port**: last, and as a redesign: either extend our recorder with weapon paths (format bump) or
  ship only the fetch+attach with a default grip. Do not attempt a field-by-field translation.

### white.cpp — difficulty: EASY (pure game-side)
- **Purpose**: some sessions never upload the engine's default white 1×1 texture (made too early),
  leaving every light that lacks a pattern black (all vehicle lights, many lamps, studio lights).
  Recreate the white pixel once the GPU is up and substitute its slot in packed light data.
- **Game-side**: `kCreate 0x05204E60` (texture create; jmp-thunk bytes checked), called with name
  hash `0x7C1D5B0E93A6F248`, 14-byte `Kind{w=h=depth=1,dims=1,format=28(RGBA8),swizzle=0xFF,mips=1}`,
  pixels = `~0u` (4 bytes). `kDefault 0x09F361D0` (ptr to default texture), `kSlots 0x0A943AA8`
  (GPU slot table, 32-byte entries; slot = (resource−slots)/32, resource = tex+0x28 → +0x18).
  Hook `kPack 0x002E72C0` (light pack): after original, replace out+0x74[0..1] slot ids equal to
  the default's with ours. 3-frame settle wait.
- **Host couplings**: none.
- **Port**: drop-in; add sites with byte checks.

---

## 3. Cross-cutting deep dives

### Photo Studio pipeline (lights + white + groups + effects + sirens)
Per shown frame, in order: `white::apply` (fix missing white pixel) → `lights::apply` (managed
lights: activate once, add/remove to match ≤5, per-light diffed setters, holder upkeep, forced
update/mend) → `groups::apply(world,streets,vehicles, lights::holder())` (brightness hooks scale
by ownership; studio holder + placed lamps exempt via `groups::keep`) → `sirens::apply` →
`effects::apply` (timecycle ops swapped under mutex, written inside the hooked timecycle update;
DOF/blur on the script cam; sharpness named effect; focus guide) → `objects::apply`.
Sky/sun/emissive dimming is **effects.cpp** (`kWorld[]` scale vars), not groups.cpp; groups only
touches actual light sources. All clear paths run from hkTick when the scene stops.

### Objects + catalogue + sets
Catalogue is compile-time data (4773 names, 19 groups; Kerosene→VISE, MIT). Model hashes are
MurmurHash3-x64-128-low of the lowercased name (selftest vectors:
`prop_am_barrel_wood_01a → 0xB2FE9823B284FCE5`). Placement uses the host spawner (our
`beginSpawn`), frozen + no-collision, positioned by basis-matrix write in 32 m cells (our
`setTransform`), opacity via the 96-entry fade list eviction trick, LOD via SET_ENTITY_LOD_DIST,
hand attachment via ATTACH native + joaat bone names. Persistence: per-project `.studio` sidecar
(text, §setup.cpp) + reusable `Object Sets\*.objects`. Export waits via the hooked completeness
check (our `scene::complete()`), 25 s cap.

### Weapons
See weapons.cpp section: unseen-ped fetch (spawn below → give → draw → TAKE weapon object →
destroy ped) + grip learned from recorded weapon path vs pose, applied by ATTACH each frame after
the host places everything. Our fork lacks both the StandIn scaffolding and the weapon-path
recording; the fetch is rebuildable, the learning needs new clip data.

---

## 4. Recommended port order

Purely game-side (minimal risk, no editor UI needed; can be validated with dev commands first):

1. **Foundation**: keep our `game.h/common.h`; add the new native hashes to `N::` and the new
   function sites (with the add-on's 16-byte signatures) to `sites.h`. Copy `setup.cpp/h`,
   `catalogue.cpp/h` + `tests/selftest.cpp` unchanged.
2. **boards.cpp** + **white.cpp** — drop-in crash guards; immediate value, zero UI.
   (boardtest.cpp gives an offline verification path.)
3. **groups.cpp** — drop-in dimming hooks; drive scales from dev commands/config until UI exists.
4. **effects.cpp** — timecycle hook + lens; rebind focusOn→trackTarget, scriptCam→scene accessor.
5. **lights.cpp** — the managed-light mechanism; rebind frameOf→trackTarget. Lamp/guides UI later.
6. **objects.cpp** game layer — makeRoom, spawn/place/attach/fade/ray logic on our `game::`
   (use `handleIfAny` in pool walks); export gate into `scene::complete()`.
7. **sirens.cpp** — rebind actor iteration; verify SET_SIREN hash mismatch; prefer our recorded
   siren bit over Auto; coordinate with `keepDamage` to avoid double-driving.

Needs our editor UI (source-level merges, no hooks):

8. **Sidecar integration** (main.cpp's load/save/sync/matchSetups) into `saveNow`/`saveProject`
   and `ed::s`; `g_now` filled from `ed::s` in draw.
9. **Tab infrastructure + page.cpp** — add Studio/Objects tabs to `editScreen()`; `Rows` adapter
   over `Menu`; translate lightRows/cameraRows/pictureRows.
10. **objectpage.cpp** — Place/Edit/Sets rows over `Menu` + `askText`; ghost-preview lit/visible
    adapter.
11. **guides.cpp** — draw-list overlays on our `D/K/IO`; refactor `fly()` for flyLight/flyObject.
12. **weapons.cpp** — last, as redesign (recorder extension for weapon paths, or fetch+default-grip
    only). Verify in game whether our native-given weapons already render as real objects first.
13. **dev.cpp** — optional; reimplement commands on our existing dev console.

### Hardest couplings (ranked)
1. **weapons.cpp** — host StandIn/Actor raw fields (+0x30/+0x120/+0x15C/+0x160/+0x200), 18 host
   RVAs, and grip data our clip format doesn't contain. Redesign, not translation.
2. **page.cpp** — 7 host UI hooks + return-address windows + tab-number hijack; our editScreen has
   no tabs. Largest UI merge (but fully source-owned on both sides).
3. **main.cpp** — host screen/entry/project globals and export detection by return address;
   rewrite as direct integration.
4. **guides.cpp** — host draw-list/IO/mouse globals and the fly-camera global-swap trick.
5. **objects.cpp / sirens.cpp** — host spawn/entity wrappers (all have verified our-equivalents)
   and the host actor span; mechanical but many call sites; handle-mode trap (§1 mismatch 3).

### Open questions / unverified
- Exact semantics of the two SET_SIREN hashes and the two unarmed hashes (§1 mismatches 1–2).
- Whether host `kAngles` output equals our `eulerFromQuat` for the ATTACH native (test in game).
- Whether our native-given weapons already appear as real objects (makes weapons part (a) moot).
- Host `kMark` semantics vs our AS_MISSION_ENTITY ownership pattern.
- Interaction of the 2000-slot records-pool enlargement with our spawn caps (`kMostOf`) — likely
  beneficial, measure.
- The add-on's `fork::Entry` rest-bytes (0x48..0xC0) are never read beyond in/out — confirmed by
  grep of all uses; our richer Entry is safe to pass by reference.