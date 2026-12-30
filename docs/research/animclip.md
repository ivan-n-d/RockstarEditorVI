# Animation clips in the Xbox Series 1.0.2.1 executable: how a script animation reaches the skeleton, and whether the mod can play its own clips

All addresses are RVAs in `game_scarlett_master.exe` (Xbox Series 1.0.2.1). "Verified" = read in the disassembly of the named function;
"inferred" = conclusion from structure, not seen directly. Tool output is left out; the helper used is
`C:\Users\kreux\AppData\Local\Temp\opencode\research\animclip_work\ac.py` (`f <rva>` listing, `c <rva>` callers, `x <rva>` lea-refs, `p <rva>` pointer-refs).

## 1. Verdict

**Playing a recorded motion as a real clip is the right design, but it is not ready to be built: the place where a clip keeps its
frame data was not found, so neither approach below can be estimated beyond a first experiment.**

- **Approach A (hijack a loaded clip's frame data)** is the only realistic one. Everything around the clip is mapped and usable:
  the dictionary lookup, the object that plays a clip on an entity, how a clip is attached by pointer (seen on the face path only),
  how time, fade and stop work.
  What is missing is the one pointer inside the clip that leads to the animation (channels, frames) and the format of that data
  (dense floats or quantised chunks). One in-game session with two hooks should settle it (section 7).
- **Approach B (build a clip from scratch)** is not realistic for a mod. No factory that makes a clip from data was found, the
  clip's vtable was not identified, and a clip is a refcounted streamed resource (header + two "property-list" arrays + the
  unknown animation) pinned through a dictionary handle. Hand-building all of that is weeks of guesswork with crash risk in
  the resource streaming. Revisit only if A shows the animation object is small and self-contained.
- Effort: experiment 1–2 days; A afterwards 1–2 weeks if the data is dense floats, 3–4 weeks if it is quantised (an encoder
  is needed); B 4–6 weeks and uncertain.
- Even with a working clip, cloth/hair following is only **inferred**: a scripted animation is a normal clip sampled by the normal
  pipeline, so cloth should treat it like any animation. It was not observed in game.

## 2. How a script animation reaches the skeleton (verified)

### 2.1 Natives and their cores

| native | id | handler | core | what it does |
|---|---|---|---|---|
| REQUEST_ANIM_DICT | CDE06B4B579D5D52 | 4469DE0 | 446BE10 | script hash → alias map (`fn_311360`) → dictionary table (`game+AB3CE78`) → streamer `[vtbl+0x98](self, &key, 0, …)` |
| HAS_ANIM_DICT_LOADED | FF64BF35D8009017 | 4469400 | 446CCC0 | same table → `fn_4D9EDB0` handle → `fn_446CA50` |
| DOES_ANIM_DICT_EXIST | F280EAF2AC80BB34 | 4468BB0 | 446D550 | same table, index valid |
| REMOVE_ANIM_DICT | AC5CC2B9B89CEBAF | 4469C50 | 446C130 | streamer `[vtbl+0xA8](self, 0xD, index, 0, &1)` |
| REQUEST_CLIP_SET / HAS_CLIP_SET_LOADED / REMOVE_CLIP_SET | 857DFED91089EE4A / 25E33C4DE0DC2949 / 1183290F7E805E4E | 4469E30 / 44694C0 / 4469CA0 | neighbours of the above | same store |
| PLAY_ENTITY_SCRIPTED_ANIM | B818030E885E113A | 44C15B0 | 44F2930 | allocates a scripted-anim request from pool `game+AB56668`, `fn_4A4E870(req, data)` fills it (4186 bytes), or gives task 0x97 via `fn_1A5F680` |
| IS_ENTITY_PLAYING_ANIM | 593B6EB7211B62A3 | 3C0E3E0 | 3C2C2E0 | `get_script_anim` + `fn_4A503F0(anim, dict, clip)` |
| GET_ENTITY_ANIM_CURRENT_TIME | 61D7758C9D8ADFC7 | 3C09840 | 3C31080 | `fn_52CB6A0(anim)`: float property `82D32A3C`, else `900AD3B2`, else `[anim+AA8]` |
| STOP_ENTITY_ANIM | 79216EA6879A6E26 | 3C17410 | 3C22710 | fade `fn_E28390(anim, fade, 0)` then `fn_13F1060(anim, 0, 0, 0)` |
| STOP_ANIM_TASK | 2BF15FF56800C95E | 44C41A0 | 44EC5A0 | `fn_E28390(anim, fade, 0xF)`, `[anim+520]=frame counter, +524=0, +528=1`; matching task type 1 → `fn_1098200(component)` |
| STOP_ANIM_PLAYBACK | 2DC73A2E11F7366D | 44C4140 | 44EC740 | `fn_13F1060(anim, flag, 0, 0)` |
| PLAY_FACIAL_ANIM | 5363FF121E19A357 | 4BD34E0 | 4BE5F00 | `clip = fn_385050(dict, clip)`; `fn_5D9AA60(faceComponent, clip, &params)` |
| HAS_ANIM_EVENT_FIRED | BFA0B5F8A7AE33B7 | 3C0CDE0 | — | not read |
| TASK_ENTER_ANIM_SCENE / IS_ENTITY_PLAYING_ANIM_SCENE | F9BD99BB3DCD64FD / 44F20B4EC549384F | 44C4C90 / 3C0E450 | — | not read |
| ENTITY::_HAS_ENTITY_BEEN_DAMAGED_BY_ANY_OF_TYPE (entity,int,int)→bool | 7907CD4D8D69CD89 | 3C0CFE0 | 3C2D830 | `fn_37FF4F0(component, dict, clip)` |
| GRAPHICS::_UPDATE_RENDER_TARGET_ON_ENTITY (entity,int,int)→int | 8322B5196D98C143 | 3C17F90 | 3C21A80 | always returns 1 (`fn_26175A0`); a "clear" of some kind |

There is **no** `TASK_PLAY_ANIM`, `PLAY_ENTITY_ANIM` or `SET_ENTITY_ANIM_CURRENT_TIME` in this build's native list (natives are laid
out alphabetically per namespace; the place between `TASK_PLANT_BOMB` 44C7AD0 and `TASK_EVASIVE_ANIM` 44C7B40 is empty, and the
`PLAY_*` group has only `PLAY_ENTITY_SCRIPTED_ANIM` and `PLAY_FACIAL_ANIM`). Body animations are started by
`PLAY_ENTITY_SCRIPTED_ANIM` (a struct parameter) or by unnamed natives around `3C19xxx–3C1Bxxx` that were not decoded.

### 2.2 Looking a clip up by hash (verified)

`clip* find_clip(u32 dictHash, u32 clipHash, bool useScriptTable)` — **0x1396220** (11 callers, among them the natives above):

- with the flag: dictionary hash → `fn_311360` alias table → **script dictionary table at `game+AB3CE78`**: entries of 12 bytes
  `{u32 key, u32 index | flags<<22, i32 next}`, buckets `i32*` at `game+AB3CE88`, bucket count `game+AB3CE90`; the index is
  `entry.index & 0x3FFFFF`, combined with the generation dword `game+AB3CE04` (`& 0x3F`) into a handle.
- without the flag: direct lookup in the global dictionary store `*[game+AB73AE8]`: a swiss table, `+0x20` bucket count,
  `+0x28` buckets of `0x110` bytes (16 control bytes, then 16 entries `{u32 hash, …}`), a dictionary object at `entry+0x14`.
- common tail: `fn_321DA90(handle)` (loaded?), `fn_4D9EDB0(game+[AB3CE00], &out, handle)` twice, `fn_4DA2320`, `fn_4DA2360`
  (valid), then the dictionary's own map at `dict+0x48` (buckets) / `dict+0x50` (count): chained entries of 24 bytes
  `{u64 key, clip* value, next*}`, key = `dictHash<<32 | clipHash` (or `clipHash` alone, or `dict->[+0x68]<<32 | clipHash`,
  by `dict->[+0x6C]` bits 0–2). Returns `value`.
- `clip* resolve_clip(u32* clipHash)` — **0x3854C0** (217 callers): the general entry; looks the clip hash up through an
  index table of `*[game+AB73AE8]->0x58`, then `fn_2BAE1F0(dictHash)` (script table → store `game+AB3CDF8` via `fn_4DA24A0`)
  and the same `dict+0x48` map, with a fallback dictionary.
- `clip* find_clip2(u32 dict, u32 clip)` — **0x385050**: handle route `fn_2E3F60(&h, dict, 1, 0xFFFF)` → `fn_385180(&h, clip)`.
- `get_script_anim(entref*, bool, bool listMode)` — **0x5C30A10**: ped = `fn_526E340(entref)`, component =
  `fn_4DA10F0(ped[+0x9C])`; `listMode` → `fn_4EB7520(component[+0x650], 1, 3)`; else `[[component+0x658]+0x28]` if its
  `type (… & 0x7FF) == 1`. Works for vehicles/objects too (other lookups).

**Dictionary object** (verified where marked):

| offset | meaning | evidence |
|---|---|---|
| +0x48 | `u64 → clip*` map, buckets | 1396220, 3854C0 |
| +0x50 | bucket count | same |
| +0x58, +0x60 | not read | — |
| +0x68 | u32, the dictionary's own hash (used as key prefix; read by `fn_435240` as `clip->[+0x18]->[+0x68]`) | 1396220, 435240 |
| +0x6C | byte flags: bit0 keys are clip hash only, bit1 use +0x68 as prefix | 1396220 |

### 2.3 Starting an animation on a ped (verified)

The object that plays a clip on an entity is called **ScriptAnim** here (at least `0xB38` bytes, pool `game+AB56668`, vtable
`0x66CB1E0`, second vtable `0x66CB600` at +0x100). The natives reach it only through `get_script_anim`.

`script_anim_play(anim, u32 dict, u32 clip, …, float blendIn, float blendOut, …)` — **0x1396820** → **0x1396E20**:
sets `[anim+AB8]=dict`, `[anim+ABC]=clip`; `clip = find_clip(dict, clip, [anim+118])`; builds a 0x200-byte **fragment**
(`fn_7478C0` init; vtables `0x66CC990` at +0 and `0x66CC998` at +0x30) and hands it to the clip holder at `anim+0x4C0`
(`fn_747520`), refcounting the clip (`lock inc [clip+0x10]`, `lock inc [[clip+0x18]+0x10]`).

`script_anim_start(anim, fragment*, ped*)` — **0x13956B0** (from the task start `fn_4A3E850`): if `fragment->[+0xA8]` is
not a clip pointer, finds it by `fragment->[+0x70]/[+0x74]`, then calls `script_anim_play` with the fragment's fields.

`script_anim_set_clip(anim, ped*, u32 dict, u32 clip, float rate, …)` — **0x4A4FAB0**: `find_clip(dict, clip, 0)`; stores the
clip as property `F0EA7F95` on the node's attribute bag (`fn_B9DF60(node->[+0x50], F0EA7F95, clip)`); float property
`8F498965 = rate`; reads the clip's duration from block `2770B939` (float property `2770B939`) into `anim+0x544`; stores the
clip refcounted at `anim+0x4F8`; `fn_42FA70(bag, 7B472E4B, 0.0)`, `fn_210930(bag, A083E038, flag)`; then `fn_4A3D080(anim, ped,
clip, …)` and `fn_821290(fn_5228FB0(anim))`.

The node (`[anim+0x1F8]`, or created by `fn_5228FB0` at `anim+0xA10`: vtable `0x63CBB20`, ctor `fn_382FF0`, pool
`game+AB6CAE0`) holds a clip pointer at `+0x780`; its method `fn_5158DF0` calls `clip->vtbl[0xD0]()` (tag list) and
`clip->vtbl[0x58]()` (a float).

**Facial route, by pointer, no dictionary lookup** (verified): `PLAY_FACIAL_ANIM` → `fn_5D9AA60(faceComponent, clip, &params)`
→ `fn_434EB0(exprObj = fn_51DC340(faceComponent->entity), clip, &params{0x28 bytes}, immediate)`:
`clip->vtbl[0x20]()` (float, used as the clip's duration: `speed = (p[0x0C]·dur − p[0x10]·dur) / (p[0x14] or 1.0)`),
refcount++, `fn_4351D0(faceObj, clip, tStart, tEnd, slot)` → slot = `faceObj + slot*0x38 + 0xDD0`, `fn_435240(slot, dictHash, clip)`
(pins the dictionary through the script table and `fn_2E3F60(&h, dictHash, 1, 0x11)`), `fn_6432D0(slot, clip, t0, t1)`:
`slot+0x20 = clip`, `+0x10 = t0`, `+0x14 = t1`, `+0x18 = flag`; tag range for the face from block `7B6A09AD`
(`fn_31A6070`, int properties `FE30E6F3` first, `606068C4` last).
`fn_434EB0` has 11 callers (face, mouth, `fn_4C60BF0`, `fn_4C60EC0`, `fn_4C61380`, `fn_584CF60`, …): it is the general
"put this clip pointer on that expression object" function, **not** a body function.

### 2.4 Time, blend, stop (verified)

- time: `fn_52CB6A0` reads float property `82D32A3C` (else `900AD3B2`) from the bag via `fn_4C8FD0(bag, &f, hash, 0)`,
  clamped to [0, 1]; fallback `[anim+0xAA8]` (set to 0 by `script_anim_start`).
- fade: `fn_E28390(anim, float fade, u8 prio)` only if `prio > [anim+0xA9C]`; sets `[anim+0xA98]`, walks a chain of
  neighbours (`[game+AB56668]->[0]` array, index `[anim+0xB24] & 0x1FFFF`) to level them too.
- stop: `fn_13F1060(anim, bool a, bool b, bool c)`: with `[anim+0x148]` set and `[anim+0xB29] & 2`: releases the dict handle
  (`fn_73530`, `fn_4DA3550`, `fn_315B960`), sets `[pedComponent+0x140] |= 0x80`, then `fn_4A37000(anim)`; otherwise sets
  flags `+0x138..+0x13B` and `+0x1F0`.

### 2.5 Sampling a clip at a time — **not found**

No function was identified that takes a clip and a time and writes channels into a frame. What is known about the frame side
(verified, from the mod's own hook): `eval_pose(state, frameBuffer, places)` 0x4DA5740 is called by the pose job
`fn_48AB3F0` (job object `{+0x28 frameBuffer, +0x30 state, +0x38 places}`; no direct callers, it is scheduled as a job) and by
`fn_4DA5670` (binding cache `fn_4E2ABB0`: `state+0x1B8` ↔ frame signature, `places` at `binding+0x20`). The signature object
(track id → channel) and the sampler that fills the buffer before the job are the missing link; see section 7.

## 3. The clip object

### 3.1 Layout (verified)

| offset | meaning | evidence |
|---|---|---|
| +0x00 | vtable; `vtbl[0]` = release(this, 1); `vtbl[0x20]` → float used as duration. `vtbl[0x58]` → float and `vtbl[0xD0]` → tag list were seen on the node's `+0x780` object, which shows the clip's `+0x40` list layout and is taken to be a clip (inferred) | 434EB0 (0x20), 5158DF0 (0x58, 0xD0), release sites 1396E20, 4A4FAB0 |
| +0x08 | not identified | — |
| +0x10 | u32 refcount (`lock inc/dec`) | 1396E20, 4A4FAB0, 434EB0 |
| +0x18 | pointer to the owning dictionary (own refcount at +0x10) | same; 435240 reads `[clip+0x18]->[+0x68]` |
| +0x20…+0x38 | not identified (candidates for the animation pointer) | — |
| +0x40 | pointer to the **tag list** | 4A4FA10, 2136580, 4DD6E40 |
| +0x48 | pointer to the **block list** | 4A4FAB0, 18284E0…, 31A6070 |

List header (both lists): `+0x1C` u32 `count | flags<<31`, `+0x20` i64 offset from `list+0x20` to the entries, `1` = none.

- tag entry, `0x50` bytes: `0x00..0x3F` property-set header, `+0x40` u32 tag type hash, `+0x44` u32, `+0x48` float start,
  `+0x4C` float end (sorted by start; binary search in `fn_4DD6E40`). Tag types seen: `E0C02E41`, `7848BCF4` (chosen by
  `fn_4A4D5B0(flags, obj, &out)`: the second only when `obj->[+0x3F0]` is set and `fn_31A8350(that)` is true), `7EA9DFC4`,
  `687AD00D`, `ED67E3F8`.
- block entry, `0x48` bytes: `0x00..0x3F` property-set header, `+0x40` u32 block hash, `+0x44` u32. Block hashes seen:
  `2770B939` (float property `2770B939` = duration, read into `anim+0x544`), `7B6A09AD` (face tag range), `1B763743`, `856F6777`.
- property-set header inside a tag/block: `+0x14` u32 count|flags, `+0x18` offset to 12-byte entries `{u32 name hash, u32 type,
  4-byte value}` (`fn_4D9E2F0` finds by hash, `fn_4DEBEE0` reads a float when type == 1), `+0x24` u32 count, `+0x28` offset to
  `0x20`-byte entries. This is the engine's generic property container (`fn_559040` = "return [+0x40]" appears in many classes).

The frame data is **not** in these two lists: they hold named properties and time ranges only. It must sit behind one of the
unidentified fields, most likely `+0x20` or `+0x28` (inferred by analogy with the older RAGE clip: animation pointer, tags, duration).

### 3.2 Dense or compressed? Not determined

Neither the animation object nor a reader of it was located. A scan for frame-index arithmetic with 20-bit masks found
`fn_528CDE0`/`fn_5290580` (0x528xxxx, `cvttss2si` + `div` by int fields at `+0xF0/+0xF4/+0xFC`, floats at `+0x110/+0x114`) but
these belong to an object with a transform (`+0x130` matrix), i.e. not obviously a clip animation.

### 3.3 Sharing and ownership (verified / inferred)

- A clip lives in a streamed dictionary; the dictionary is pinned by handle (`fn_4FEFC40(&holder+0xDC, handle, 0x11)` in
  `fn_747740`, released by `fn_4FEFC30`) and unpinned by `REMOVE_ANIM_DICT`. Everyone playing the same clip shares the same
  data (inferred: refcounted single object, no per-instance copies seen).
- Whether the pages are writable was not determined from the executable (Xbox memory is ordinary game memory; under the
  Recomp it depends on the emulator's page protection). Must be tested with `VirtualQuery` at runtime.

## 4. ScriptAnim object (fields read in this session, verified)

| offset | meaning | evidence |
|---|---|---|
| +0x00 / +0x100 | vtables `0x66CB1E0` / `0x66CB600` | 4A4E870 |
| +0x10 | ped pointer (stop path reads `[ped+0x9C]`) | 13F1060 |
| +0x118 | byte: dictionary lookup uses the script table | 4A503F0, 1396820 |
| +0x138, +0x139, +0x13A, +0x13B | stop request flags | 13F1060 |
| +0x148 | pointer (task ref) | 13F1060 |
| +0x1F0, +0x1F1 | flag bytes | 13F1060 |
| +0x1F8 | node; `node+0x50` = attribute bag | 5228DF0, 4A4FAB0 |
| +0x4C0 | clip holder: `+0` clip*, `+0xC8` fragment* (compared by `fn_4A503F0`) | 4A503F0, 747C20, 747740 |
| +0x4F8 | clip*, refcounted | 4A4FAB0, 2136580 |
| +0x500, +0x508, +0x510, +0x518, +0x51C | parameters copied from the script struct (`+0x510` bit 0 looped?, bit 20) | 4A4E870, 4A4FAB0 |
| +0x520, +0x524, +0x528 | frame counter, 0, 1 (stop bookkeeping) | 44EC5A0 |
| +0x534, +0x53C, +0x544 | floats; `+0x544` = clip duration | 1396E20, 4A4FAB0 |
| +0x588 | fragment* (dict hash +0x70, clip hash +0x74, blend-in +0xDC, blend-out +0xFC, clip* +0xA8) | 2136580, 13956B0 |
| +0xA10, +0xA18 | node (vtable `0x63CBB20`, clip at node+0x780) and its ref holder | 5228FB0, 57CDE20 |
| +0xA70, +0xA74 | dict/clip hashes used by stop | 13F1060 |
| +0xA98, +0xA9C | fade value, fade priority | E28390 |
| +0xAA8 | float: time fallback | 52CB6A0 |
| +0xAB8, +0xABC | dict hash, clip hash | 1396820, 44EC5A0 |
| +0xB24 | pool index or `0x1FFFF` | E28390 |
| +0xB28…+0xB31 | flag bytes | 13F1060, 4A4FAB0 |

Fragment (0x200 bytes, vtables `0x66CC990`/`0x66CC998`): `+0x70` dict hash, `+0x74` clip hash, `+0x78` two floats,
`+0xA8` clip*, `+0xDC` blend in, `+0xFC` blend out, `+0x1A0` int, `+0x1A4/1AC/1B4/1BC` four pointers, `+0x1C4/1C8` ints,
`+0x198/19C` ints, `+0x180` byte.

Script struct of `PLAY_ENTITY_SCRIPTED_ANIM` (`rdx = args[2]`; copies verified in `fn_4A4E870` with `data = rdx+8`):
`+0x08/+0x0C` u32 → fragment `+0x70/+0x74` (dict/clip hashes, inferred), `+0x10` double → `+0x78`, `+0x18` float → `+0x94`,
`+0x1C` u32 → `+0xC0`, `+0x20/+0x24` floats → blend in/out `+0xDC/+0xFC`, `+0x28` u32 → `+0x1A0`, `+0x2C` u64 → `+0x1C4`,
`+0x34` flags u32 → `+0x1B4` (bit 0 → `+0x1B8`), `+0x38/+0x40/+0x48` pointers → `+0x1A4/+0x1AC/+0x1BC` and `anim+0x500/510/508`,
`+0x50` float → `+0x11C` and `anim+0xAA0`, `+0x54` u32 → `anim+0xAF8`, `+0x58…+0x67` four floats (position),
`+0x68/+0x6C..` Euler rotation → quaternion, `+0x7C` u64 → `+0x188`, `+0x88` byte → `anim+0x118` (inverted).

## 5. Approach A — hijack a loaded clip

What would have to be patched once the animation pointer is known: the clip's frame data (and frame count / duration fields so
that `vtbl[0x20]` agrees), keeping the tag and block lists of the host clip. The dictionary handle pinning works unchanged
because `clip+0x18` still points at the real dictionary.

Problems: (1) the host clip is shared — a pedestrian playing the same clip would get the mod's motion; use a dictionary the mod
requests itself and a clip nobody else plays, or copy the clip object (`0x50` bytes + two lists, lists may stay in the resource)
into mod memory with the animation pointer replaced; (2) page protection unknown; (3) the format may be quantised; (4) the
duration getter `vtbl[0x20]` may compute from animation fields (not read); (5) `script_anim_set_clip` and `script_anim_play`
always start from `find_clip(dict, clip)` — a pointer-only body path was found only for the face (`fn_434EB0`).

## 6. Approach B — build a clip from scratch

No constructor or factory taking frame data was found. Candidates examined and rejected: the `0x1827xxx–0x182Axxx` module
(reads clip blocks by dict/clip hash), `fn_2CDEED0`/`fn_2CE00D0` (ped component), the ten vtables containing `fn_559040`
at +0xD0 (none has a float getter at +0x58 or +0x20 matching a clip), `fn_4830F80` at vtable `0x6680800+0x20`
(`[this+8] / [this+0x20]->vtbl[0x20]()`, a 7-slot wrapper, not confirmed as a clip). Without the vtable, a hand-built clip
cannot be released or queried safely. Not recommended.

## 7. Minimal in-game experiment (proposed)

1. Hook `fn_4A4FAB0` (script_anim_set_clip) and `fn_434EB0` (face_start_clip) with MinHook; log `clip*`, call
   `clip->vtbl[0x20]()` and `vtbl[0x58]()` and print both floats; dump 0x100 bytes of the clip and the vtable address.
2. From the dump: list every qword in `+0x08..+0x38` that is a pointer; for each, dump 0x80 bytes; `VirtualQuery` each page
   (protection). Record the vtable's address (the clip class vtable, missing so far).
3. Play `PLAY_FACIAL_ANIM(ped, dict, clip)` and a scripted anim on the player, record poses with the mod's recorder at the
   same time; in the dumps look for float arrays whose values track the recorded bone locals (quaternion components) — this
   identifies the animation object and whether the data is dense floats.
4. If dense: write one value, confirm the change in the skeleton; if quantised, stop and report the layout (chunk header,
   quantisation table) before deciding on an encoder.
5. Then test approach A on a dictionary requested by the mod only, with the copy-clip variant, driving it with the
   `script_anim_set_clip` sequence (property `F0EA7F95`, `anim+0x4F8`, duration) and scrubbing through property `82D32A3C`
   (inferred setter: `fn_42FA70(bag, 82D32A3C, time)`, the generic float setter used for the other hashes).

Risks: crash in the release path if refcounts are wrong (`vtbl[0]` frees through the dictionary); worker-thread pose jobs
reading while the mod writes (double-buffer the frame data); streaming may drop the dictionary if the handle is not pinned;
cloth following is inferred, not observed.

## 8. Relevant globals

| address | meaning | evidence |
|---|---|---|
| AB73AE8 | pointer to the dictionary store (swiss table) | 1396220, 3854C0 |
| AB3CDF8 | script-side dictionary store (`fn_4DA24A0` → pointer to a dictionary pointer) | 2BAE1F0, 1396220 |
| AB3CE00 | base index for dictionary handles | 1396220, 556E3C0 |
| AB3CE04 | generation dword for dictionary handles | same |
| AB3CE78 / 88 / 90 | script dictionary table: entries / buckets / bucket count | 446BE10, 1396220 |
| AB56668 | pool of ScriptAnim requests (array +0, stride +8, count +0x10, free head +0x20) | 44F2930 |
| AB6CAE0 | pool of script-task nodes | 5228FB0 |
| AAD44E0 | lock object taken around every native (`fn_4B40` / `fn_4D9DAB0`) | all handlers |
| ABBE7C0 | entity pool used by the task nodes | 5158DF0 |
| ABBEF40 | frame counter | 44EC5A0 |

## 9. Open questions

1. Where inside the clip is the animation pointer, and what is the animation's layout (frame count, rate, DOF list, frame
   stride)? Which of `+0x08`, `+0x20`, `+0x28`, `+0x30`, `+0x38`?
2. The clip class vtable (for `vtbl[0x20]`, `vtbl[0x58]`, `vtbl[0xD0]`, the evaluate method).
3. Which function fills the pose job's frame buffer (`fn_48AB3F0` reads `job+0x28`); the frame signature object and its
   "track id → channel" lookup.
4. Which unnamed natives play a body animation by dict/clip hash (around `3C19xxx–3C1Bxxx`, params `int, any`), and the
   struct the scripts pass to `PLAY_ENTITY_SCRIPTED_ANIM`.
5. Property-hash names (`F0EA7F95`, `82D32A3C`, `E0C02E41`, …): not joaat (case-sensitive or not); the dictionary was not
   identified, so names stay as hashes.
6. Whether scripted animations update cloth, and at what LOD/update rate off camera (see notes.md on the 4 Hz off-camera
   animation).
