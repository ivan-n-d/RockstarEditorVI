# Objects port — what was written, rebinds, integration, unverified items

Date: 2026-12-31. Port of the Photo Studio add-on's **Objects** feature into our fork.
Source: `RockstarEditorOriginal/RockstarEditorVI/studio/src/{objects,objectpage,setup,catalogue}.cpp/h` (+ `main.cpp`
sidecar glue, `lights.cpp:12` frameOf). Map: `studio-addon-analysis.md` (read in full). No existing file was edited;
no git, no main-DLL build.

## Files written (all NEW)

| File | Content |
|---|---|
| `src/objects.h` | public API (`namespace objects`), `objN` native hashes, `Seen`/`Look`, the `Rows` UI bridge |
| `src/catalogue.h/.cpp` | copied **unchanged** (19 groups / 4773 names; includes resolve to our `common.h`) |
| `src/setup.h` | copied unchanged (Setup/Light/Fx/Prop/Ride/kParts, serializer + math declarations) |
| `src/setup.cpp` | copied unchanged except an added `#include <cstdlib>` and a port header comment; `g_setups` lives here |
| `src/objects.cpp` | game layer on our `game::` API + sidecar glue (`setupOf/changed/syncSetups/saveSetups/dropSetups`) + `frameOf/propFrame` |
| `src/objectpage.cpp` | Place/Edit/Sets rows over `objects::Rows`; `drawPage`, `menuId`, `choosingNow`, `takeMoveRequest`, `bindRows` |
| `tools/objsetup_selftest.cpp` | the add-on's `tests/selftest.cpp` copied unchanged (serializer, hash vectors, catalogue sums, matchSetups, pose math, 20 000-iteration mutation fuzz) |
| `tools/objsetup_selftest.exe` | built offline, see Verification |

## Verification done

- `tools/objsetup_selftest.exe` (cl /std:c++20 /EHsc, linked `setup.cpp + catalogue.cpp + common.cpp`):
  **all checks passed**, exit 0. Covers `modelHash("prop_am_barrel_wood_01a") == 0xB2FE9823B284FCE5` (+2 more vectors),
  group indices summing to 4773, round-trip/clamping/fuzz of the `.studio` text format, `matchSetups` cut/split/trim/delete.
- `cl /c /std:c++20 /EHa /W3 /I src /I third_party/imgui /I third_party/minhook/include src/objects.cpp src/objectpage.cpp`
  → **exit 0, no warnings**. Compile-check only; the main DLL was NOT built (per task).
- Not verified in game: everything below marked [A].

## Host → our rebinds (every one)

| Add-on (host RVA / global) | Our port |
|---|---|
| `kBegin 0xECB0` | `game::beginSpawn(Pool::Object, model, at, heading)` — id ≥ 1; refusal/failure arrives via poll (spawn.cpp never returns 0 in practice, guarded anyway) |
| `kPoll 0xF960` | `game::pollSpawn` (0 pending / 1 there / −1 failed — same shape the add-on logic expects) |
| `kDropBirth 0xED50` | `game::dropSpawn` |
| `kDelete 0xB4B0` + `kMark 0x21060` | `game::deleteEntity(e, Pool::Object)` — it already does handle + `AS_MISSION_ENTITY` + `DELETE_OBJECT` in the owner thread; no separate mark |
| `kAlive 0xD220` (pool, e, &gen) | `game::slotOf` — `Live.gen`/`Actor.gen` (int) became `uint32_t slot` = index \| generation bits (`0x07FE0000`, game.cpp:163); liveness = `slotOf(...) && slot == saved` |
| `kWhere 0xD2D0` | `game::transformOf` inside `__try` + finite checks (our transformOf reads unguarded) |
| `kPut 0xCF00` (basis·scale + 32 m cells) | scale 1 → `game::setTransform`; scale ≠ 1 → local `put()` reproducing game.cpp's `setMatrix` (vtable+0x170, same args) with scaled basis rows, fourth lane kept. Game-side, not a host RVA. [A: fourth-lane scale semantics] |
| `kHandle 0xC020` mode 200 | single entities we act on: `game::handleOf` (mode 2). Fade-list eviction: `game::handleIfAny` (mode 0, no record made) — **deviation**: if the idle entity has no handle the reset is skipped instead of creating a record. The editor's actors all have handles, so it should find one |
| `kList 0xC240` / `kFree 0x2BF0` | `game::live(Pool)` — **no handles made in any pool walk** (actorOf, lookAhead); the trap of 2026-12-22 (game.cpp:174) |
| `kComplete 0x97C70` hook (`hkComplete`) | `objects::settling()` — polled, 25 s cap, same `g_waiting/g_waitFrom` logic; `weapons::waiting()` term dropped (weapons not ported) |
| `fork::track` (host `kTrack 0x82E80`) | `trackTarget(c, i, t, p, yaw)` — **yaw-only**, per map mismatch 6; used in `frameOf` and `actorOf` |
| `fork::trackIsVehicle` (Track byte 0) | `c.tracks[i].type == 1`; extended: type 2 (loose thing) is carried by transform like a vehicle (`frameNow`'s `car` = type != 0), and `actorOf` looks in `Pool::Object` for it [A: extension, add-on clips had no things] |
| `fork::trackCount` | `c.tracks.size()` |
| `fork::trackName` (`kTrackName 0xED7C0`) | local replica `trackNameOf` in objectpage.cpp (ui.cpp's trackName is static there); same "Player / Person N / Vehicle N / Thing N" |
| `setupOf(entry)` / `changed()` / `sync/load/save` (main.cpp, host globals) | sidecar glue in objects.cpp against `ed::s.project` / `ed::s.dirty`; `setupOf` by address-in-entries for the edit screen, fallback by clip+in+out for the exporter's copy [A: duplicate clip+ends would be ambiguous] |
| `g_now` / `g_ui` (host UI globals) | `drawPage(c, e, t, cam)` parameters; page/prop selection are objectpage.cpp statics (`g_page`, `g_prop`) |
| `Rows` host-menu adapter (`(int*)m)[6]` internals) | `objects::Rows` virtual bridge with exactly Menu's signatures; `selected()` ↔ `Menu::selected()`, `onScreen()` ↔ `m.i ∈ [m.top, m.top+shown)`, `skip()` ↔ `m.i++`. **Not named `near`: windows.h `#define near` empties it** |
| host `ask` (`kAsk 0xD0EE0`) | `Rows::askText` → ui.cpp `askText(title, now, done)` (exact signature) |
| `groups::keep(lamps, n)` | internal atomic lamp array + `objects::lampOwners(out, most)` accessor — the photostudio sibling port must consume it (its `g_kept` is file-local) |
| local `joaat` | our `joaat` (common.h) |
| `fork::CamPose.q` | `CamPose.rot` (our clip.h) |
| `quietF11`, host build check, MinHook of host fns | not ported (our exporter handles F11; no host) |
| `STUDIO_DEV` blocks (devCheck/devCount/DevTime/g_ever) | dropped; our dev console can be wired later |

## Natives / sites added (in OUR files only)

- `objN` in objects.h: ATTACH `0x54F86920946442C7`, DETACH `0x4071352C9B321629`, IS_OBJECT `0xF3059961D8B11E46`,
  PROBE `0x5CE1AA79C886F927`, PROBE_RESULT `0xAEF704E212175383`, ALPHA_RESET `0xB88626548BB4610B`.
  From `N::`: FREEZE_ENTITY, SET_ENTITY_COLLISION, SET_ENTITY_VISIBLE, SET_ENTITY_ALPHA, SET_ENTITY_LOD_DIST, BONE_BY_NAME.
- Game sites in objects.cpp, all byte-checked via `safeRead` before use (sites.h untouched):
  pool-maker `0x16CBE00` (12 bytes) + its records call-site `0x5B49FD7` (10 bytes at −5), records pool ptr
  `0x7BC4FD8` with code check `0xCB594D` (7 bytes), fade list `0x765A750` with code check `0x25F65F4` (7 bytes).
  Same stamp `0x6AF783D4`, portable as-is. `makeRoom()` MinHooks the pool-maker (400→2000 when each==0x78);
  MinHook is already initialized by editor.cpp:599.

## Integration steps (for the primary; none done here)

1. **CMakeLists.txt**: add `src/objects.cpp src/objectpage.cpp src/setup.cpp src/catalogue.cpp` to the RockstarEditor
   library (line 8–9 list). Optionally an `objsetup` test target like the existing `selftest`
   (`tools/objsetup_selftest.cpp src/setup.cpp src/catalogue.cpp src/common.cpp`).
2. **Startup** (editor.cpp worker, after `game::waitForImage()` / MH_Initialize, before the game builds pools):
   `objects::makeRoom();` then `objects::install();`.
3. **Shown frame** (editor.cpp:110,124 after `scene::show`, and exporter.cpp:488):
   `objects::apply(e, c, t, cam, objects::choosingNow());` — game thread. `e` is the entry being shown
   (exporter's copy works via the setupOf fallback).
4. **Idle clear** (editor.cpp runTick, mirroring hkTick's 1.5 s grace): `objects::clear();` when the scene stops
   being shown.
5. **Export gate** (scene.cpp `complete()`, line 2334): `return ... && !objects::settling();`.
6. **Sidecar save** (ui.cpp `saveNow` / clip.cpp `saveProject` path): after the project saves OK,
   `Lock l(g_lock); objects::syncSetups(); objects::saveSetups();`. On project close: `objects::dropSetups();`
   (apply/drawPage call syncSetups themselves; load is automatic once per project).
7. **editScreen** (ui.cpp:647): add an Objects entry/tab. Menu is ui.cpp-local, so wrap it:

   ```cpp
   struct ObjRows : objects::Rows {
       Menu& m; explicit ObjRows(Menu& m) : m(m) {}
       int row(const std::string& l, const std::string& v, bool adj, const char* tip, uint32_t icon, bool en) override
           { return (int)m.row(l, v, adj, tip, icon, en); }
       bool number(const char* l, float& v, float s, float lo, float hi, const char* f, const char* tip) override
           { return m.number(l, v, s, lo, hi, f, tip); }
       bool choice(const char* l, int& v, int n, const char* const* names, const char* tip) override
           { return m.choice(l, v, n, names, tip); }
       bool toggle(const char* l, bool& v, const char* tip) override { return m.toggle(l, v, tip); }
       bool selected() const override { return m.selected(); }
       bool onScreen() const override { return m.i >= m.m.top && m.i < m.m.top + m.shown; }
       void skip() override { m.i++; }
       void askText(const std::string& t, const std::string& n, std::function<void(const std::string&)> d) override
           { ::askText(t, n, d); }
   };
   // in editScreen, where the Objects page is shown:
   Menu n(objects::menuId(), mx, 148, mw, 17, act);
   ObjRows rows(n);
   objects::drawPage(rows, c, e, s.t, s.cam);
   about(n.help, mx, n.end(), mw);
   ```
   (`Menu::Hit` values None/Enter/Left/Right = 0..3 match `objects::RowHit`.) The 4-arg
   `objects::drawPage(c,e,t,cam)` also works after `objects::bindRows(&rows)`.
8. **Lamp exemption**: photostudio.cpp's groups `keep` is file-local; expose it (or call it from its apply) with
   `objects::lampOwners(...)` so placed objects are never dimmed.
9. **Move Object**: the row sets a request (`objects::takeMoveRequest()`); the actual fly-the-object needs the
   guides.cpp port (fly refactor). Until then the row does nothing visible.
10. Docs: add the selftest to `docs/tools.md`, the new files to `docs/architecture.md`, and a game-test package to
    `docs/actual_tests.md` (not done here — no existing file was edited, per task).

## Unverified / guesses (marked [A] in code too)

1. **ATTACH angle convention**: assumed our `eulerFromQuat` order (pitch, roll, yaw; Z-Y-X) equals the host's
   `kAngles` output. Map flags this; our ptx work verified the order for effect natives only. Test in game.
2. **Scaled placement**: fourth matrix lane kept as `setTransform` does; scaled basis rows as the add-on wrote.
   Fourth-lane semantics not verified. Test a Size ≠ 1 prop in game.
3. **Heading units** for `beginSpawn`: degrees, as the add-on passed to the same game native; our existing callers
   all pass 0, so no in-fork confirmation.
4. **IS_OBJECT** takes the model hash as a pointer-sized cell (`(void*)model`) — as the add-on did; same Cells design.
5. **boxOf model hash at +0x60 for objects**: game.cpp:186 warns a dev-spawned object's slot gave a leftover
   handler's hash. lookAhead walks real live slots, so it should be right, but a wrong name falls back to `0x…`.
6. **Fade-list eviction with handleIfAny** (deviation): skips the reset if the idle entity has no handle.
   Fade struct layout (24 bytes × 96) and both code checks are the add-on's, same stamp — not re-verified here.
7. **setupOf fallback** by clip+in+out for the exporter's copy: ambiguous if two entries share clip and ends.
8. **Type-2 thing targets** carried by transform (extension of the add-on's ped/vehicle-only logic).
9. **Records-pool enlargement (2000) vs our spawn caps** (`kMostOf`): map says likely beneficial — measure.
10. **Slider power curves** lost: our `Menu::number` is linear (Shift ×5); the add-on's Size/Seen-From sliders had
    a power parameter. Steps kept as-is.
11. `makeRoom` must run before the game builds its records pool; if too late it logs and stays off (objects still
    work, with the stock 400 records and the crowded()/spare() guards).