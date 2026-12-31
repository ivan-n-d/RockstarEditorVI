# Notes on the game, found while working on this fork

All of it is about the Xbox Series build 1.0.2.1 (`game_scarlett_master.exe`, PE timestamp `0x6AF783D4`) as vodka runs it.
Addresses are RVAs in the title image. Where a fact comes from another project it says so.

## Poses

- **Not `FORCE_PED_AI_AND_ANIMATION_UPDATE`** (`0xEDB7D5E5DDF7BC7F`): tried on 2026-12-22 with `force_anim`. Its
  handler (game+0x4BC9FF0) takes the person's component by the id at +0x9C (game+0x4FA1860), and with the first flag on
  calls game+0x1FB81D0, whose first instruction is `or byte [rcx+0xE5B], 0x80` with no look for nothing: for people in the
  street there is no such component, so it writes to 0xE5B. The mod's guard caught five of these, and the game hung and
  went down by its own emergency exit (game+0x29E0880: a write to 0 on purpose) at the first recording with it on. A
  native that faulted once is not asked again (game.cpp), and a fault in the game's code may leave a lock of it held.
- The pose routine (`eval_pose`) is called for every skeleton each frame, some 2,500 times a second in a street.
  The player and people near the camera answer nearly every request for their pose (96 to 100 %).
- **People off camera are animated by the game about 4 times a second:** a third of the requests answered, regular gaps
  of 0.23 to 0.29 s. Redemption Editor measured the same in Red Dead Redemption 2, and its `docs/research/peds-puppets.md`
  and `pose-bind-and-finalizer.md` say how it made the engine animate recorded people at full detail there. Not done here yet.
- **A body's layout changes while it is recorded**: the groups of its skeleton (the body's own, then one per garment) come
  and go with what is taken in hand and what a hit does to the clothes. In one 70 s clip with a fight in it the player
  had 1,065 frames of another layout (of 3,022 captured) and the two fighters 716 and 1,360. Until format 4 every such
  frame was thrown away and the person stood frozen from that moment on. Now each layout of a track has its own reference
  pose (up to 16 layouts a track; beyond that frames are left out and counted).
- Some "people" have no skeleton the mod can find (models `7FAA4948BF9821A5`, `B2C77AE94D15791C`,
  `11407CE84A6C4684`, `03BB33360683F90B`, animals most likely): no poses, and none needed.
- The player's skeleton has 881 bones in 12 groups (560 of them in the body). A pose key of the player is about 8 KB,
  because nearly every bone differs from the reference pose every time: 30 MB a minute.
- On playback the game may skip a puppet's animation update when it draws it at a low level of detail, and then the pose
  written just before the routine is not used (Redemption Editor's notes again): a puppet "blinks". LOD multiplier and
  always-prerender natives would be the remedy; they have no name in the native list yet.

## A vehicle's doors

Read in the executable, in the core of `IS_VEHICLE_DOOR_FULLY_OPEN` (handler `0x4A89FE0`, core `0x4AA78D0`):

- the vehicle's component, by the id at `+0x9C` (the lookup at `0x4F1BF10`), holds at `+0x30` as many door records of
  `0xC0` bytes as the dword at `+0x24` says;
- the index the door natives take is the dword at `+0x60` of a record (the finders at `0x51F88F0` and `0x99B8C0` look
  for it); its state object is the pointer at `+0x8`;
- how far open the door is, is the float at `+0x8` of the state; its byte at `+0x18` has bit 0 for fully open; the door's
  own flags are the dword at `+0x58` (bit 18: counts as open).
- `SET_VEHICLE_DOOR_CONTROL` (core `0x4A9DF90`) takes the vehicle types 0 to 14 that are bits of `0x707F`, and ends in
  the setter `0x1ABA480(door, ratio, 1, owner, ...)`, which sets flags, plays the door's sounds and makes events: not a
  thing to call every frame. On playback the mod asks for a door when its place moves by a fifth, or it opens or shuts.
- `SET_VEHICLE_DOOR_OPEN(veh, door, p1, p2)` (core `0x4A9DB30`) is the same setter with ratio 1.0 and `p1` as its mode.

## A vehicle's parts and damage (the natives DB, build 111)

Verified against the hub-root ViceHook repo (`ViceHook/data/native-names.json` + `natives-1794606036.json`;
query tool `tools/natives.py name|hash|cluster|rva`):

- **A part's id IS the joaat of its name.** `VI_GET_VEHICLE_PART_ID_FROM_NAME` (`0x282FA1C2890CEA5F`, takes
  `eia`) "writes its part id, which is the same hash"; false leaves the output alone. So a car answers only
  for the part names it actually has (model-specific) — `kPartWords` missing a car's names reads "none".
- `VI_GET_VEHICLE_PARTS_OF_TYPE` (`0x6E0B2C1768B0DA7B`, `eha`) fills a list with the **name hashes** of the
  parts of one type; scripts pass each entry on as the part id. Our `partIdsOf` reads them right.
- `VI_SET_VEHICLE_PART_DAMAGE` (`0x7D6D6C67FD875D32`, takes `eifbbei`): vehicle, part id, amount, byMax
  (amount is a share of the part's max), addSet (add vs set), the entity that did it, a number. "Passes the
  part and the amount to the **damage component**" — a direct write. Scripts pass a share 0..1 with byMax on
  and addSet off, or 0 to take the damage away. `SET_VEHICLE_ENGINE_HEALTH`/`SET_VEHICLE_BODY_HEALTH` use the
  same inner function. `VI_SET_VEHICLE_PARTS_OF_TYPE_DAMAGE` (`0xAE3C5DD8D5A27CA5`, `ehfbbei`) does it for
  every part of a type (scripts make a wreck with 1.0 over several types).
- `VI_GET_VEHICLE_PART_DAMAGE` (`0x3AF90116C7183177`, `ei`) reads the number SET writes (points, 1..1000);
  `VI_GET_VEHICLE_PART_DAMAGE_RATIO` (`0x5D3957FD8E8CFC2D`, `ei`) divides by the max, 0..1.
  `VI_SET_VEHICLE_PART_FIXED` (`0x39BF898F1305D8F6`, `ei`) takes a part's whole damage off.
- `VI_GET_VEHICLE_DEFORMATION_LEVEL` (`0x67DBA2EBEC606795`, `e`) is the average of the dent records, 0..1,
  read-only (no setter named). Whether replaying part damage recreates the visible dents is the in-game question.
- All are `inferred-descriptive` (ViceHook has not run them in game): the signatures are read off the handlers
  and the script calls, so the two-phase `probehurt` (as-is vs solid, reading ratio+deform after a delay) is
  what tells whether the write takes on a stand-in held out of the physics scene.

## Entities and scripts

- The game stops a script's spawns at what it owns as mission entities: 98 vehicles, 120 peds (ViceHook's findings on this
  build). A clip with 108 vehicles left 15 create tasks hanging ("a create task did not finish") and those vehicles never
  appeared.
- Who owns what, by natives: `IS_MISSION_ENTITY` (`0xB24B442EEC7E6F09`), `GET_ENTITY_SCRIPT`
  (`0x5B4D4934A2E49B9E`: the owning thread's id), `GET_HASH_OF_THIS_SCRIPT_NAME` (`0xCA4D7C2F8DB34762`).
- The object pool: some 2,300 objects in a street, about 700 of them within 125 m of the camera, and 0 to 14 of those
  moving in any second.
- `VI_CREATE_OBJECT_ASYNC` (`0xB5D931480F975EE7`, 11 cells), task type `0x5A67CA801EB43EC7`: see `src/spawn.cpp` and
  ViceHook's `docs/SPAWNING.md`. The create task loads the model itself: waiting for it with the mod's `requestModel`
  (made for peds and vehicles) never came to an end for an object.
- `VI_GIVE_ITEM_TO_PED_ASYNC` (`0xF6B90B9A3B4F8493`), task type `0x8DD851918FCDCCA4`: as ViceHook's `giveWeapon`.

## Hands

- `GET_CURRENT_PED_WEAPON` (`0x465FE2ABC5781BB4`), called as `(ped, &key, 0, 0)`, gives the key of what is in the hand;
  `0x5595784F` is "Unarmed" (the player). People in the street answered 0, `0x117C38E9` or `0x36570765`.
- `GET_WEAPON_OBJECT_FROM_PED` (`0x4BFA2EE339598764`) gives the weapon object; `GET_ENTITY_MODEL`
  (`0x6DEF2C9A2589560C`) its 64-bit model key.
- `GET_CURRENT_PED_WEAPON_ENTITY_INDEX` (`0x650F4A03C4C6F56C`) gave nothing for the pistol in the player's hand.
- In the first diagnostic build the player let go of what he held while a recording ran. Each second of it the game was
  asked the three natives above; the dev commands `hand1` to `hand3` asked them one at a time, and in game (2026-12-22)
  `hand2` made the player let go of the pistol and `hand1` did not: `GET_WEAPON_OBJECT_FROM_PED` is the one. Since then
  it is asked nowhere, and a recording asks the game nothing of the kind unless `weapons` is on, and then only
  `GET_CURRENT_PED_WEAPON`.

## Export

- FFmpeg's AMD encoders (`h264_amf`, `hevc_amf`: `-quality speed|balanced|quality`, and `-rc vbr_peak`, `cbr` or `cqp` with
  `-qp_i` and `-qp_p`) work on a Radeon RX 6800 with the FFmpeg in `C:\Program Files\FFmpeg`; Intel's (`h264_qsv`,
  `hevc_qsv`: `-preset`, `-global_quality`) need Intel's graphics. An encoder the machine lacks makes FFmpeg stop with
  "Could not open encoder before EOF": the mod says so, and to take a software one.

## Time

- The mod's tick runs once a game frame: 28 to 30 a second in these tests. vodka's frame generation doubles the presents.

## Garments

- A stand-in made for a clip gets whatever clothes the game picks, so its skeleton has other groups than the recording
  had. Clips before version 5 paired the garments by bone count, which on such a stand-in gave the pose of one garment to
  another of the same size: stretched clothes and hair, and legs posed by a coat (seen in game, 2026-12-22).
- Since version 5 a recording knows each garment by the address of its bone data (`Layout::ids`), and a garment of a
  stand-in gets the pose of the recording's only when it is that garment. In the same run of the game that is exact; in
  another the same clothes have other addresses, so garments go by index there only when every size lines up, and
  otherwise get nothing. Garments with no counterpart keep the game's own animation (`[playback] garment_bind`, `gbind`
  among the dev commands), which poses them as the model rests, with the recorded body.
- The remedy is the recorded outfit on the stand-in, ViceHook's route (`outfitSave`, `outfitApply`, its `src/spawn.cpp`;
  found with VISE): `VI_CREATE_OUTFIT_COLLECTION` (`0xF3C87E2F9F2FF6B1`), `VI_COPY_PED_TO_COLLECTION`
  (`0xB50C7619AE6B8700`, ped and collection), and later the engine's load of the collection's look (`outfit_request` of
  ViceHook's patterns, game+0x27993D0; called as `request(collection, 6, none, none)` with 32 zero bytes for a delegate
  that is none), `COLLECTION_APPEARANCE` (`0xAFA09F8BEEEE7FB7`, 12 bytes), "loaded" (`0xFCB8DFE9665755DB`), and
  `APPLY_ITEM_TO_PED` (`0x33E80177B03DA5B6`: ped, the look, 0). The number of a collection is good in the run of the
  game it was made in only: it is not written to clips. `src/look.cpp`.

## A thing's model

- `GET_ENTITY_MODEL` (game+0xC51630) takes the draw handler at +0x20 of the entity, the model's number at +0x5C of it,
  the record by that number from the model store (a pointer the game sets at game+0x76D5C98, the stride at
  game+0x76D5CA0; game+0x4E929D0), and the model's hash at +0x60 of the record. For people and vehicles the hash is at
  +0x60 of the handler itself too, which is what the mod reads (`modelOf`).
- For an object made by the dev command `obj` neither read is right: the slot the mod finds for the handle the create task
  gave answered "bush" and then "fence" (2026-12-22, twice), by the store "fence", while `GET_ENTITY_MODEL` on the same
  handle said the gurney. The slot is probably a thing the game makes before the object (its draw handler memory not
  its own), and several slots may answer to one handle; `obj` counts them now, and the object's model is asked by the
  native (`modelNative`). The dev command `objects` tells the three readings for the three nearest things.

## Deleting

- The engine's own removal of an object (game+0x1363EA0), asked for a slot the mod held, removed nothing (2026-12-22):
  the slot was not the object's (see "A thing's model"). Not asked any more.
- `DELETE_VEHICLE` (game+0x4AB70F0) looks at nothing: the engine's removal at once. `DELETE_PED` (game+0x1A232E0) and
  `DELETE_OBJECT` (game+0x19BAF90) look first at the entity's record for the script that is current (the script's number
  the game keeps at game+0xAAD383C; the record by game+0x4E8F440 of the record holder at entity+0x10), at whether its
  owner is the current thread, and `DELETE_OBJECT` at a flags byte at +0x70 of the record (bit 2: not removed); they say
  nothing when they will not. The dev command `obj` logs all three when the object stays, and then asks the engine's own
  removal (game+0x1363EA0).

## A held world

- `SET_GAME_PAUSED` (`0xD74E21B50513F772`, what GTA V's own editor holds the world with) is in this build (handler
  game+0x3E906E0, core game+0x3E96360). Pausing sets two one-shot bytes, "hold" at game+0x744627A and "let go" at
  game+0x744627B (the leaves game+0x2226A50 and game+0x2226A60), and marks the script that called it as one that goes on
  running (byte +0x39D of its thread, found by the table walk of game+0x29D5E60); letting go clears that byte on every
  thread. A routine of the frame (game+0x22265B0 ...) turns the one-shot bytes into the game's pause byte at
  game+0xABBE2E1, which some 900 places in the executable ask before they go on.
- What that holds is the whole simulation, the posing of skeletons too, and the mod's tick hangs on the native calls of
  scripts: an editor in a held world needs its own tick and to pose its actors itself. The dev command `hold <seconds>`
  measures what goes on meanwhile (the mod's ticks, the pose routine's calls, the frames).

## Cloth and hair

- In Red Dead Redemption 2 the hair, manes and tails are cloth pieces of the ped (128 handles of its variation object),
  simulated as vertices; Redemption Editor records bones only and lists "cloth vertices" among what it skipped ("no function
  that hands the vertices was found"). Nothing of the kind is recorded here either: a garment's bones are, by the pose
  routine; what the game simulates beyond them on a stand-in is its own.
- The people of the street have no garment bones at all (seen in clips of 2026-12-22/23: their skeletons are one group of 118 to
  131 bones, with at most a group of 2 to 8 beside it; the player's model has the body of 560 and ten garments of 69 to 5).
  So on a stand-in the clothes and the hair are simulated, never replayed: they are right only while the stand-in's own
  simulation runs every frame on the recorded body.
- How the game poses and simulates one skeleton in a frame (the image, 2026-12-23; `tools\decompile.py` of the research
  folder, C of every function):
  - the pose routine `game+0x4DA5740(skeleton, frame, out)` makes the bones of every group from the frame's channels; it is
    called by `0x4DA5670`, by the pose job `0x48AB3F0` (enqueued by `0x48AA100`) and by `0x329710`, `0x2BB4390`;
  - the scheduler `0x48B4840` of a skeleton first enqueues the copy job `0x48ADB00` (through `0x48ADBA0`), then the pose
    job. The copy job calls `0x4F180A0(dst, src, map, size, full, zero)`: selected bones by a table of pairs, or the whole
    buffer; the copies are what hair, lashes and cloth are worked out from (Kerosene's notes on the pose hook say so too);
  - the job `0x2BB3E70` copies the skeleton the same way (`0x4F180A0`, `0x5528170`) and runs the body's "expressions" on it,
    one call of `0x6E9390(expression, ...)` for each that passes three masks: `expr+0x7C & comp+0xE8`,
    `1 << (comp+0xA4 & 0x1F) & expr+0x7D`, and `expr+0x7E & 1 << (comp+0x98 - 1 + (comp+0x98 < 3))`: the third byte of
    the component looks like the body's LOD and each expression has the LODs it runs at. An expression off is a spring, a
    fit or a hair that does not follow.
- A skeleton's data: `+0x14` the count of groups, `+0x18 + 8*i` the data of a group, in it `+0x6C` (u16) the bones,
  `+0x18` the size of a hash table and `+0x20` the table (8 bytes a slot: name hash, bone index; 0xFFFFFFFF is empty),
  `+0x28` the bone records with the name hash at `+0x1C` (`0x47DC0` is the lookup, `0x746E0` finds a bone in all groups).

## A frozen ped

- The flag is bit 1 of the byte at `entity+0x36`: `_IS_ENTITY_FROZEN` (`0x3C0DE10`) reads it through `0x20842F0`. 85 functions
  test it (`test byte ptr [r+0x36], 2`). `FREEZE_ENTITY_POSITION` (`0x3C08A00`, core `0x3C32630`) does not write the bit
  itself: it looks a component up by the id at `+0x9C` (`0x50BB780`) and calls its virtual method at vtable `+0x1D8` with the
  flag. For a ped (type byte `+0x30` == 4) it compares the wanted flag with "flag `+0x31 & 0x41` or dword `+0x34 & 0x60000`",
  and when the wanted flag is "not frozen" and the ped sits somewhere (`0x4FFEA40` of the component of `0x4ED8740`) it ends
  in `0xA9AE40(ped, true, 0, 0)` or `0x5461E90(ped, true, 0)`.
- Entity types by the byte at `+0x30`: 2 and 3 are handled apart from 4 (a ped) in the freeze.

## Tools, in `tools/`

- `clipinfo.py "<clip>.rec" [--top N]`: what a clip holds, track by track (keys, poses and their pauses, layouts, doors,
  hands). Plain Python, nothing to install.
- `exe_tool.py <game_scarlett_master.exe> natives <id>...`: the native handlers by id in the title image (the mod's own
  method in `src/game.cpp`); `disasm <rva>` and `calls <rva>`: what a handler does; `bytes <rva> <n>`: a line for
  `src/sites.h`. Needs `pip install pefile capstone`. `find "<bytes with ? for any>"`: where a pattern is in the
  title image, as ViceHook writes its patterns.

## Clips

- A track without poses (a person the mod found no skeleton of) is written with no layout. Until 2026-12-22 the reader
  refused a clip with such a track in it ("can't be read"), and a clip recorded in a run was played from memory only:
  it opened in the run it was made in and never after. The reader takes no layouts as none now; the files were whole.
- Version 9 keeps the particle effects after the wrecks: a count, then each one field by field (82 bytes: time, place, three rows
  of the turn, asset, name, class, scale, seed, when it ended, the axis bits, what it was on, the track of it). The reader sorts
  them by time and drops them all if one is damaged. A track the file names (the vehicle a person sat in, the entity an effect was
  on) is put right when tracks with less than two places are dropped at the end of a recording, which was not done before for the
  vehicle (a track could have moved up a place).
- `tools/clipinfo.py` read the doings of version 8 in the wrong place (after the explosions, not in each track): put right, and it
  counts effects now.

## Handles and the game's table of script attachments

- `handleOf` asks the engine for an entity's script handle in the mode that **makes one** for an entity without (game+0x2A6520, third
  argument 2): with none found it calls game+0x445690, which looks for the entity's record for the script that is current and, with
  none, adds one (game+0xD3BB00) to the table of script attachments at game+0x95F84A0. Mode 0 looks only (`handleIfAny`).
- So a walk of a pool with `handleOf` adds a record for every entity in it. `pointerOf` walked the pool that way to find the entity of a
  create task's handle: for objects some 3,500 records a walk, and the dev command "obj" had two walks in one tick on 2026-12-22; the game
  stopped on its own trap (an `int3` the adding jumps to with no storage for the table, game+0xD3BBEF; ViceHook's crash report says
  0x80000003). `pointerOf` goes by the handle now, the way the natives do: the ref lookup game+0x4372D0, under its own lock.
- The walking had another fault: with a handle that several slots answer to (a thing the game makes before an object and the object), it
  took the first. By the lookup the natives get the object itself.

## Explosions

- Every explosion goes through game+0x1C581A0 (the record it takes, `bool`, `u32`), from 21 places: the cores of ADD_EXPLOSION
  (game+0x593BE00), ADD_OWNED_EXPLOSION and ADD_EXPLOSION_WITH_USER_VFX, projectiles, vehicles. It reads TLS and may be called from any
  thread. The record (0x140 bytes; filled by game+0x1C58060 and ADD_EXPLOSION's core): the kind at +0x00, the place at +0x10, the radius
  at +0x3C, another distance at +0x48, two flags at +0x54 and +0x55; ADD_EXPLOSION's core sets +0x137 to 1, the others leave it.
- Not every explosion goes through it: in game on 2026-12-22 a car's did and a grenade's did not. What the natives ask is the
  manager's list of what is exploding now: the core of IS_EXPLOSION_IN_SPHERE (game+0x25499C0) goes, under the manager's lock,
  through the 32 places at game+0x7645500, each a pointer to an explosion with its kind at +0x00 and its place at +0x60. `src/fx.cpp`
  reads that each tick of a recording (guarded, without the lock) and keeps what is new in it; the hook stays for radius and flags
  where it has them. Playback asks ADD_EXPLOSION(place, kind, 1.0, true, true, -1.0) as the game's own scripts do. Other particle
  effects (muzzle flashes, impacts) go another way: no START_PARTICLE_FX native is in the lists of this build.

## A frozen ped

- Seen again the same day: "collision on (second flag true), then unfrozen", three times over, left the player frozen (`_IS_ENTITY_FROZEN` 1); "unfrozen, then collision on (both flags false)" freed him. The landing does the second order.
- `FREEZE_ENTITY_POSITION` on a person is kept count of: the player is frozen on entering the editor and again as an actor of the clip,
  and one call with "no" left `_IS_ENTITY_FROZEN` true (seen in game, 2026-12-22); the second freed him.

## Addresses of garments' bone data

- Each body has its own: a stand-in dressed as recorded had groups of the very same sizes in the very same order, and of eight
  garments two addresses were alike and six not (2026-12-22). They tell the same body's garments apart and little more; garments of
  a body in the recording's clothes go by size.
- A garment without a pose of its own does not follow the body: left as the model rests, it stands where the entity is while the
  body lies down; left to the game's own animation, it goes with that (an idle stand) while the body does the recording's. So a
  stand-in's garments need the recording's pose, and that needs the recording's clothes.

## A grenade's explosion

- Kind 0, and seen only in the game's list (never in the hook): made again by ADD_EXPLOSION it is in the list and has no look. The
  look of a grenade's explosion is the projectile's own, which the clip does not have. `grenade_as` makes it as another kind.

## ADD_EXPLOSION's flags

- Made again as the hook saw them (first flag 1, second 0) the car's (kind 45) and the station's (7, 39) showed; made with the
  second flag 1 nothing showed: kinds 1 to 8 by hand (`bangs`), and a grenade's from the game's list. The second flag is kept 0.
- The list's explosion has only kind and place (so far); it is made again as (place, kind, 1.0, true, false, -1.0).

## Collections for the run of the game

- Not in the file, and the editor reads a clip from its file whenever its cache was dropped (the editor closed): the second time a
  clip was on stage it dressed nobody (2026-12-22). The recorder now remembers each clip's collections by its tracks' order, and
  the editor gives them back to a clip read again in the same run of the game.

## Garments off the skeleton out of the picture

- The game takes the garments off a person's skeleton when the person is not in the camera's picture, and for a moment
  after the person first appears: `skel()` then counts one group, the body's. In a clip of 2026-12-22 (68 s, 122 tracks):
  555 of 8,916 poses of people had the body only, in runs of one to five seconds, several people at once when the camera
  turned away; a person back in the picture had them again within a frame (not streamed: detached). A pose of the body
  only has nothing for the clothes, and on playback they stood on a body that sat or lay. The recorder keeps the garments
  of the pose before for such a pose. Not held: the first poses of a person that appears without its garments yet.
- Freezing, collision and warping made no difference to it or to the hair (seen in game, the dev commands afreeze,
  acollide, awarp): the hair is not a matter of how the actor is held.

## Loose things

- Tracks of type 2: places only. Found by looking at the object pool ten times a second while a recording runs (a place moved
  by 3 cm or more since the look before), written until still for a second; at most 64 a recording; what is within 1.5 m of a
  person recorded is left out. On playback the thing itself is moved when it is still there (it is made a mission entity of
  the mod's for the time, moved frozen, put back and given back after); else one is made by the create-object task.
- The game's list of things that are something's (doors of buildings among them) is not read yet: a door of a shop swung by
  the player was not moved on playback (seen in game, 2026-12-22).

## Natives for replay (the report `researcheplay-natives.md`)

- Every component lookup is of one shape (253 functions; the id at entity+0x9C, a table, `0xFFFF` = none) and can return
  nothing; the caller must test it. Unchecked: FORCE_PED_AI_AND_ANIMATION_UPDATE, PLAY_ENTITY_SCRIPTED_ANIM (game+0x44F2DC5:
  `or [rcx+0xE5A],4`), GET_VEHICLE_PED_IS_ENTERING, GET_SEAT_PED_IS_TRYING_TO_ENTER, IS_PED_ON_FOOT, IS_PED_GETTING_INTO_A_VEHICLE,
  _DOOR_SYSTEM_CHECK_ACTION_FLAG. Safe on any ped: IS_PED_RUNNING / WALKING / SPRINTING / STILL, IS_PED_IN_ANY_VEHICLE,
  IS_PED_IN_VEHICLE, IS_PED_SITTING_IN_ANY_VEHICLE, IS_PED_RAGDOLL, IS_PED_DEAD_OR_DYING (a byte table at game+0x7C331D8, no
  component), GET_ENTITY_SPEED, GET_SEAT_PED_IS_USING (-1 driver, 0.. passenger, -3 not seated).
- SET_PED_INTO_VEHICLE(ped, vehicle, seat): -1 the driver's seat, 0.. a passenger's, -2 the first free; nothing done when the
  seat is taken. _WARP_PED_OUT_OF_VEHICLE (0x44C88ED01F49E127): instant, safe.
- CLEAR_AREA(place, radius, u64 flags): flag 8 = the ambient vehicles of the sphere (not the player's, missions', the mod's;
  game+0x1D17C90); flags 24/26 destroy the road-population chain of the whole map. NO_ROAD_POPULATION(true, true) is
  DISABLE_AMBIENT_ROAD_POPULATION: script-scoped, and with the second flag it removes what the road population made.
- Doors of the door system are objects (table game+0x7C22888, record +0x2C = the object's id, +0xEA the open amount): a door
  that swings is a moved object, and goes by the loose things.
- Cells: an entity is two, a Vector3 two (x,y | z), an int, bool or float one.

## Particle effects (the report `docs\research\ptfx.md`)

- Every effect the engine starts, from scripts' natives, weapons, impacts or explosions, ends in one function, "start this rule":
  game+0xB6C9D0, `(rule*)`, called from 217 places (108 calls, 109 tail jumps). The rule is 0x10A0 bytes and complete only once the
  function has run (the place in the world is made in it): the hook calls the original first and copies then (ptx.cpp).
- In a rule: the effect's definition at +0 (the hash of its name at def+0x230; its class at def+0x50, -1 being the keyed family the
  engine itself uses for most of what weapons make, which the natives start with a handle), the final place and turn at +0x210..+0x24F
  (three rows of 16 bytes, then the place), the scale at +0x35C, the axis-invert bits at +0x388 (already applied to the rows), the seed
  at +0x2A0, +0x400 = 1 on an entity or 2 at a place, and the entity's id (the one at +0xA0 of it) at +0x424.
- The rules live in a pool of 511: the objects at game+0xA92EA38, the header at game+0xA92EA20 with the generation of each place (u16)
  at +0, the bitmap of the free places at +0x400 and of the taken ones at +0x440 (0x7B8090 takes a place, 0x4E98420 makes a handle of
  a rule). A rule is gone when its place is free or of another generation: so the recorder learns when a keyed effect ended.
- The asset an effect is in: 4 x 64 places, registered at game+0x7BBBC00 less unregistered at game+0x7BBBC20; the hash of each name
  at game+0x7BBBC40 (+8, 4 bytes a place), the asset at game+0x7BBC048 (+8, 8 bytes a place); the asset's +0x28 is its list of
  effects, the sorted names at +0x20, the count (u16) at +0x28, the definitions at +0x30 (0x2983BD0, 0x55B39D0). Walked at most once
  a second and kept by definition and name (ptx.cpp).
- The natives, named in the VISE native-map catalog (see `tools/names.py --native`): `GRAPHICS::USE_PARTICLE_FX_ASSET` 3DCB22ED5EF24F80 lasts one start; `STREAMING::REQUEST_NAMED_PTFX_ASSET`
  43F2B1700D4DCAC4 and `STREAMING::HAS_NAMED_PTFX_ASSET_LOADED` 6EC70A299A448D0D; at a place `GRAPHICS::_TRIGGER_PARTICLE_FX_NON_LOOPED_AT_COORD` AEF262DAD70A4BA1 (the family that ends by itself:
  nothing comes back) and `GRAPHICS::_START_PTFX_LOOPED_AT_COORD` 98DF1D7AC33CD18C (the keyed family: a handle), both (name, place, turn in radians, scale, invert x, y, z,
  a cell that is not read, seed), 11 cells; `GRAPHICS::REMOVE_PARTICLE_FX` 863676D6BA6A670A (handle, false) sets the flag of the handle's record
  (0x2985450); `GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST` 9E1770D5622A500A (handle). Both start cores test what they get (0x108D5B0 the definition
  and its class, 0x2984C40 the rule): an effect that is not found is not started, and nothing comes apart.
- Not found: the order the natives' angles are read in (0x1180580 makes the turn of them, in lanes). Effects are played unturned, or
  turned in the camera's order by `particle_turn`, to be told apart in game.
- Blood is not an effect: APPLY_PED_BLOOD_DAMAGE_BY_ZONE 4D5D9DF525455468 feeds a state on the ped (its component +0x970..) and a
  decal queue; the central "add a decal" function was not found.

## What the object pool holds (a clip of 2026-12-23, read with `tools\clipinfo.py` and `tools\names.py`)

- A vehicle's parts are objects of their own in the pool, going with it: five to eight to a car. Their models: litter and
  things of the cabin (`prop_am_rub_litter_31a`, `prop_am_water_raine_bottle_01a`, `prop_am_energy_junkenergy_can_01a`,
  `prop_am_snack_candy_bar_candybox_01a`), and pieces of the vehicle's own model (eight `shifter` objects where a van
  exploded). Redemption Editor's research on the engine's family says the same of a wagon's wheels (`vehicles-pieces.md`).
  Read as "moved" and made again as objects they were grey shells of cars, low-polygon, sinking: so a thing within 6.5 m of
  a vehicle is no loose thing, and no place is kept of it.
- An object of the pool rides with the gameplay camera: always 3 m behind and 1.5 m above the player, 6 m behind in a
  vehicle, model `C6FA8AA85ABC6724` (in no name list). Adopted by the clip, frozen and moved along, it took the player's
  body out of sight for the whole clip (the player "was not drawn"; the game's own answer to his visibility was not asked
  then, so the mod asks it every half second now and shows him again).
- A thing's model: `GET_ENTITY_MODEL`, as the dev command `obj` had shown. The hash at the draw handler is not an object's.
- Bodies without a skeleton are animals: squirrels, a rabbit, birds, a turtle and a snake were among the twenty-four
  "people", nine of them with nothing to pose them. Left after twenty asks.

## Particle effects: what a start is told of the asset

- 0x29E84E0 tests the asset hash for zero only. With zero it asks for the asset bound to the calling script (0x405A270) and,
  with none, starts nothing; with any other value the effect is looked up by its name in every asset loaded. A clip whose
  assets were all read as 0 (the registry's two arrays are the engine's own at game+0x7BBBC40 and game+0x7BBC048, not
  pointers to arrays) lost every effect that way. `core` (joaat `C27BFEA1`) is always loaded (Kerosene's research, in game).
- The start with a handle (0x2985040) gives 0 only when the game has no script slot, or when the rule could not be made
  (the effect not found); otherwise the slot's id, after starting it.
- The looped family's rules are made for a key `{0x1ffff, 0x10000000, slot}`: each start its own.

## The street's own people

- `IS_ENTITY_A_MISSION_ENTITY` is true of ordinary traffic and passers-by in this game (Kerosene's research, in game, and
  the clip of 2026-12-23 "kept" four of them): what tells a scene's cast is `GET_ENTITY_POPULATION_TYPE` (0x492847A4521D779D),
  1 to 5 the random kinds, 7 a mission's. `CLEAR_AREA` is not asked while the player sits in a vehicle.

## Names of hashes

- Models are known by the low 64 bits of MurmurHash3 x64 128 (seed 0) of the lower-case name, names by joaat:
  `player_story000_01` (Jason) `FBF1DAE41545B75D`, `shifter` `72B512241F9BB986`, `iota`, `coach`, `bobcatxl`,
  `reclaimer`. `tools\names.py` looks a hash up in the Vice Viewer VI name list (about a million names; not every object
  model is in it, and no effect name is). Sources read for this: Kerosene's research hub (kerosene.gg/research: hashes,
  peds, the Sandbox's particle natives, traffic and clearing the area, the camera), the Vice Hook line's `vicerpf` for the
  game's archives (RPF9), and Redemption Editor's research notes (puppets, animate-as-visible, vehicle pieces).

## A clip of 2026-12-23, second test (builds 17 and 18)

- Effects: the assets are found now (`core`, `B7B61ED2`, `48F634AD`, `3E273E61`...), 596 of the keyed family played with a handle,
  539 of them let go of again at their recorded end. The handles are few (128 script slots): in a fight they ran out within a
  second, so the ended ones are let go of as soon as `DOES_PARTICLE_FX_LOOPED_EXIST` says the game has none of them.
- Animals: 135 times "left out: no skeleton in 20 asks"; the same ones came back every ten seconds, so thirty now.
- A man who got into a car (person 8, vehicle 25): seated by `SET_PED_INTO_VEHICLE` and then "gone while the car drove on".
  The vehicle is placed by the recording, frozen, by the matrix setter; whether its seats carry a body along with that is
  not known. The body is placed by the recording too now, and the log tells how far it was found from where it belongs.
- The player after the editor: the freeze is a count. Each staging froze him once more in `hold()` and nothing took it off
  until the landing, which lets go twice: after three stagings one stayed ("frozen 1" at every step, "did not move"). `let()`
  takes hold's off for him, and the landing lets go until the game says he is not frozen.
- Build 93 applies the same state-based approach to `actorLoose`: repeated `FREEZE_ENTITY true` through `rehold()` could add
  counts before one `false` was sent to a lying NPC. For NPCs the count is a hypothesis to confirm with the new `frozen now`
  log lines, not a proven fact. `rehold()` also has to turn gravity back on for a ped whose `looseHold` is being cleared.
- Weapons of stand-ins: a give the game does not finish was asked for again at once, a task that never ended every thirty
  seconds (35 in half an hour). One refusal is enough for a stand-in now, and a task given up on is watched until it ends
  and let go then. The player's weapon is asked for in his hand again when the game has put it away.
- Not recorded yet (seen in this test): damage to vehicles (a stand-in's mod parts are restored only in part: "could not be
  restored in full (30 parts)"), bullet decals, blood, faces, projectiles in flight (a thrown grenade), the state of things
  knocked over before the clip; the recorded camera is not attached to the vehicle it followed (the car trembles in it).

## The turn of an effect (the dev command `ptxeuler`, in game 2026-12-23)

- 0x1180580(rule, float3* angles in radians) writes three vectors at rule+0x1D0. Asked with one angle at a time and with all
  three, they are the columns of Rz(z) · Rx(x) · Ry(y): the first angle turns about X (pitch), the second about Y (roll), the
  third about Z (yaw), and the turns are applied to a body as roll, then pitch, then yaw. That is the camera's order
  (`quatFromEuler`), so `eulerFromQuat(quatFromBasis(right, forward, up))` of the vectors a rule keeps at +0x210 gives the
  angles back: eight turns of the probe, three decimals, no difference.
- A person seated by `SET_PED_INTO_VEHICLE` in a vehicle that the matrix setter places is left where the seat took it: 28.7 m
  and 11.2 m behind where the recording had it (the same clip), and not drawn where the car drives. The vehicle is placed by
  `SET_ENTITY_COORDS_NO_OFFSET` from then on, the game's own command, which is what carries a seated body along (unverified
  in game at the time of writing).
- A stand-in's pistol: the task of `VI_GIVE_ITEM_TO_PED_ASYNC` never ends (four stand-ins, every one), so the synchronous
  `_GIVE_WEAPON_COLLECTION_TO_PED(ped, weapon, joaat "loadout")` is asked first (Kerosene arms its spawned bodyguards with that
  native's collections; with one weapon's hash it is a try).
- The world's traffic drove through a paused clip (an old one): the handles of the hidden ones are looked over now, since a
  handle is a record of the script thread that made it.

## The detail of a body (LOD)

- `SET_ENTITY_LOD_DIST` is the distance of being culled only: it writes the u16 at `entity+0x88`, and nothing of it reaches
  the detail (seen in game, 2026-12-22/23; `fn 0xF0F10` in the image). The detail is the **animation LOD: a byte on one
  component of the body's record** (0 the best ... 4 none): the record of a thing by the id at `+0x9C` (`game+0x4D9FA40`),
  the component of the type `dword [game+0xABBE8D0]` in it (six slots a type may sit in at `+0x18 + type*6`, the first
  taken one; the pointer at `+0xA0 + slot*8`), its LOD at `+0x98`, the LOD handed to the rest at `+0x11C`, a state at
  `+0xA4`, a category at `+0xE8`, flags at `+0x12` and `+0x119`. The getter `game+0x4F97B70(record, &lod)` has seventy
  consumers (the face among them), and the job of the expressions reads the byte itself.
- The engine measures from the position at `game+0xA02CF70` (`game+0x4F2B0E0(&float4)` unpacks it), not from the player;
  the face gives up beyond 40 m of it. When the LOD changes, the component's handler (`game+0x2B97830`, code 8) writes
  `+0x11C`, tells the other components (events 0xD, 0xE) and calls `game+0x6F6AD0(skeleton's owner, lod)`, which keeps the
  skeleton's own byte at `+0x1DF` and rebuilds its transforms.
- The mod holds the byte at 0 every tick for the people on stage (`[playback] actor_lod_hold 1`, `lod.cpp`) and for the people
  recorded (`[recording] record_lod_hold 1`), and calls `0x6F6AD0` itself when the engine had put another LOD there. With
  `[playback] lod_hook 1` the getter is made to answer 0 for their records too. `lodhold 0|1`, `lodhook 0|1`, `lodwatch n`
  among the dev commands; `lodwatch` logs, as it changes, the LOD of the n people nearest the viewer, the state and category
  bytes, how many frames ago the engine saw each (`game+0x4EDC640(record)`, `+0x2C` against the frame counter at
  `game+0xABBEEF40`) and the visible byte `entity+0xB8`. What was not read in the image: who writes the byte from what
  distance; `lodwatch` tells in game.
- Seen in game with build 21 (2026-12-23): the engine **puts its own LOD back every frame after the mod's tick** (129 times in
  four minutes with a clip on stage), so a byte written from the tick is not what the job of the expressions reads; the faces
  looked a little better, the hair and the cloth were as before. Two faults of the build, both gone in 22: the engine's call
  that hands the LOD to the skeleton (`0x6F6AD0`), made from the tick thread, stood against the animation jobs and the game
  stood still as a clip came on stage (now off: `lod_skeleton`, `lodskel`); and `lodwatch` read bodies whose components were
  moving and faulted on every tick until the mod stopped (now every read is under a guard). Holding the LOD of all the people
  recorded (150 and more) is off too (`record_lod_hold 0`): the world around came out in low detail after such a recording.
  Not tried yet: `lodhook 1` (the getter made to answer 0), which never reached the mod in that game.
- Build 22 in game (2026-12-23): no faults, no standstill; with `lodhook 1` on for a whole clip (the getter answered 0 for every
  person held) **the hair and the cloth were as before**: the LOD is not what stops them. So the detail is one thing (it helped
  the faces a little), and the hair and cloth of a stand-in are another. Known: the player, held the same way (frozen, placed
  every frame, skeleton overridden), keeps his clothes and hair right; street people's stand-ins do not; with `afreeze 0` the
  clothes were right once. Candidates, to tell apart in game: the stand-in made and dressed at run time; the street person's
  cloth worked out from the body's physics (a frozen body gives it no motion); garments that have no counterpart in the
  recording (`nopose`, `gbind`, `afreeze 0` with `acollide 1` and `avel 1`, and a look at a person "still here" beside a stand-in).

## The world's time and the hair and cloth

- **The cause of the hair and cloth that stayed where they were (seen in game, 2026-12-23):** while the editor is open the
  mod used to slow the world's time to a thousandth (`still(0.001)`), on pause and in the idle editor. The bodies were placed
  and posed by the recording all the same, but the hair, the cloth and the springs are worked out from the game's time, and
  with it standing they did not follow: the hair was left where the head had been, a shirt hung from the body to the ground
  ("catching up with the head a few times a second"). It hit the player as much as the stand-ins, which was the tell. The
  detail (LOD) was not it: with the getter made to answer 0 for every person held the hair and the cloth were as before.
- Now the world's time goes on (`[playback] live_time 1`) and the living world is kept out of the clip as Redemption Editor
  keeps it out (`docs\architecture.md` there: "live people, vehicles and story characters are removed, new spawns are denied"):
  the densities of the frame at 0 (as before), and twice a second while a clip is on stage the street's own people and vehicles
  of the sphere are deleted (`clearWorld(true)`; the actors', the player's and missions' kept; never what the player sits in).
  Seen in game the same day: a clip on pause, the man of the user's picture with his shirt on his body.
- With `live_time 0` all is as it was (the creep). `frozen_world` keeps its meaning for a clip that plays.
- Still open: people in the seats of the clip's vehicles not drawn until they get out (`vlod <multiplier>` tries
  `SET_VEHICLE_LOD_MULTIPLIER` on them); people who get into a vehicle in the clip gone from then on; the physics of loose
  objects not captured; what a clip of spawned things (Menyoo's) becomes.
- **"Two bodies at once" (the user saw it in game, 2026-12-23: on pause the body stood in the clip's pose while its cloth and
  hair played the idle animation, "a friend who is a suit"):** the engine poses the same bones once more into copies (the
  animation director's own frame among them: `0x4830690`, `0x4DA4D50`, `0x35B6940` and the other callers of `0x4DA5670` build a
  frame from the skeleton and call the pose routine on it), and hair, lashes and cloth are worked out from those. The hook
  knew a body only by the skeleton the slot follows, so the copies got the engine's own channels, the idle animation of a
  stand-in (and the player's own animation on him). The first argument of such an evaluation holds the same groups' bone data:
  now a replaying slot is found by them too (`findKindred`, `[playback] pose_copies 1`, `pcopies`), and the recording's pose
  goes into every evaluation of the body's bones. Never into a capture: a copy is only played into.
- Seen in game, 2026-12-23 (`lodwatch`, build 27/28, a clip on pause): people 33 to 40 m from the engine's viewer (`game+0xA02CF70`,
  unpacked by hand: the engine's own unpack at `0x4F2B0E0` faulted when called) are at **LOD 3** ("handed" 3), and the engine
  puts that back after the mod's tick every frame. With `ptrace` the same day: the bones of the held bodies are evaluated by the
  pose job only ~350 to 530 times a second for all of them (some ten times a second a body, not every frame), the copy job
  (`0x48ADB00`) runs ~7,000 times a second. So the pipeline of a held body runs at a LOD's low rate: the "catching up" of cloth
  and hair. Making the LOD 0 where the engine hands it to the skeleton (`0x6F6AD0`, hooked in build 28) changed nothing for
  those people: their "handed" byte still turns 3 by another way, and the skeleton's owner the report named (`[component of
  `game+0x99A9FE8` + 0x18]`) is not there for them. Not found yet: the instruction that writes the LOD byte each frame.
- `lodwatch` faulted on every tick in build 21 for two reasons, both gone: the viewer's function, and the skeleton's owner read
  without a guard.
- **Where the LOD comes from (a hardware breakpoint on the byte, in game, 2026-12-23; `lodw` is off since: the breakpoint on
  every thread took the game down twice):** almost everything that touches `comp+0x98` reads it. The one writer is the copying
  of a body's "detail" state into its animation component, `game+0x55B53D0(src, mask, dst)` (`dst+0x78` is the LOD byte with
  three more), called from `game+0x10E4630` at `+0x9C6` about nine times a second. The engine keeps the computed LOD apart and
  puts it into the component there. MinHook makes no trampoline for a function that starts with AVX instructions
  (`MH_ERROR_UNSUPPORTED_FUNCTION`), so the five bytes of that `call` are rewritten to go through the mod (`redirectCall` in
  lod.cpp: the code page opened for writing for a moment under a guard, the other threads standing still; a fault in that writing
  once left them standing still and took the game down), and the mod calls the callee itself and puts the LOD of a body held
  back to 0 right after. Seen in game the same day: people 33 to 40 m from the viewer at `LOD 0 (handed 0)`, no rewrite by the
  engine any more. What it did not change: the bones of the held bodies are still evaluated about ten times a second each
  (in the editor's free camera, which looks away from them); the copies that read a held body's bones became far fewer.
- Asking the engine to update a body's animation every tick (`force_update`, off): `game+0x58AE6E0(animComponent)` is the
  request FORCE_PED_AI_AND_ANIMATION_UPDATE makes, and `game+0x4FA1860(id)` the component (null-checked here). Through
  `game+0x4E7C6D0`, which takes more than the component, it took the game down at once. On: no fault, the frame rate the same,
  and in the free camera no more evaluations a second. Not tried in the picture.
- `tools\decompile.py` and `x.py` have a corpus now to grep beside them: `gta-6-decompile` (q8j-dev), the C of every function of
  this very executable (its SHA-256 starts `e95020b2fa4a721d`), 978 MB in the research folder; function names are placeholders
  and the paths of its translation units are guesses.
- **The state and the categories of a body (seen in game, 2026-12-23, `lodwatch`):** a person near the viewer in free roam has
  `LOD 0, state 0, category 07`; the people of a clip on stage had `LOD 3, state 4, category 00` (`comp+0xA4` the state,
  `comp+0xE8` the categories). The job of the expressions lets one run only with a category bit set and its state bit: with
  category 00 no expression runs at all, no hair, no cloth, no face, and their bones stay as the model rests. Since build 37 the
  held bodies get `state 0, category 07` with the LOD, in the same hook after the engine's copying and from the tick; the log
  then shows them as a body near the viewer. What the eye sees of it: not yet reported.
- The copies that draw a body from read from a ring of buffers of its own (0xD60 bytes a body of 107 bones), not from the bone
  array the mod keeps; `[skeleton]` itself moves over such buffers from frame to frame. The mod's `arr` is stale after a frame.
  Not gone into: which pass fills which of them.
- The sweep of the street's life: 450 m round the clip now (it was the radius of the config + 20): cars in low detail drove
  through the picture from beyond it.
- In the sessions launched from the console the player and the people in the picture are not drawn (hair is), and the log
  shows `visible byte 0` on them. The user sees the same builds drawn when he starts the game himself, and a minimized window
  changes nothing there; the launcher gives the game the same `series-s` profile. The cause is not known. Until it is, what is
  measured in such a session is not what the user's game does: his eye decides.
- **Not settled, and the fork of the whole matter (2026-12-23, evening):** is the hair and the cloth of a held body broken by what the
  mod writes into its bones, or by how the body is held (frozen, without collision, placed every frame, its tasks cleared)?
  Never told apart in game. Three looks tell it: `nopose 1` (nothing written: do hair and cloth look right on a body that
  plays its own idle?); with that, `afreeze 0`, `acollide 1`, `avel 1`; then `nopose 0`. What was found meanwhile: no body is
  doubled (`dupes`); the engine's second evaluation of a pose (`game+0x48AB040`, hooked in build 41) does not run for the
  people of a clip; a page guard showed the buffers the drawing copies read from filled by `game+0x55D45C0` (a conversion by
  a table, called from the job `game+0x48AB550`) and by the copy job. Build 43 leaves the bones the recording's animation
  left alone (about 200 of 870: `keep_default 1`, `kdef`) to the engine instead of making their channels "unset".
  The sweep takes every vehicle and person of the street within reach whatever kind they name (`sweep_all 1`): those that drove
  through the picture named another than 1 to 5. `mark <0|1>` turns every garment's bones one way, to see what follows them.
- **Ruled out in game by the user (2026-12-23, build 43, the log confirms the commands took: 63 actors unfrozen, collision on,
  velocity told):** the pose override (`nopose 1`), freezing, collision, the velocity: with none, with all, the hair and the
  cloth of a held body are as before. Also seen to change nothing: LOD 0, state 0, category 7, the visibility stamps, ragdoll
  allowed (build 44), the time of the world. A part of a lying man's trousers stands beside him and moves as a standing body's
  do. **A woman the player had beaten in the clip shot at him in the editor**: the people of a clip are not puppets, their
  brains live: `hold()` cleared the tasks of those in a vehicle only, once, and blocked events once.
- Build 46: the brain of a person on stage is stopped as Redemption Editor's puppets have none: `CLEAR_PED_TASKS_IMMEDIATELY`
  (`CLEAR_TASKS_NOW`) at the hold, and a sixth of the people looked at a tick (`IS_PED_SHOOTING`, `IS_PED_RUNNING_MELEE_TASK`,
  `IS_PED_IN_COMBAT` with no target, `IS_PED_RUNNING`, `IS_PED_WALKING`, `IS_PED_IN_WRITHE`): one found at work has its tasks
  cleared and its events blocked again (`actor_inert 1`, `ainert`, `brains` for the count). In a clip without a fight the
  count stayed 0; what the eye sees where brains did work: not yet reported.
- `aplace 0` (`actor_place 0`): the people of the clip are not placed by the recording at all (the pose goes on): the test of
  "the engine takes the placing for a teleport each tick and resets cloth and hair every time". Not yet looked at.
- Made and taken back the same day: `keep_default 1` (the bones the recording left alone given to the engine) drew stretched
  flickering textures; a placing only once in half a second for a standing body (a mistake of the moment, bodies would move in
  jerks).
- The agent's own rule now lives in `C:\Users\kreux\.config\opencode\instructions-rockstar-editor.md` (as the user asked):
  Redemption Editor and the other sources first, one hypothesis a build, the user's eye the judge.
- **Seen in a picture of the editor (2026-12-23, the test `lift 3`: the recorded pose raised 3 m at the root bone):** the shirts,
  the arms and the heads of two men went up with the pose the mod writes; **their trousers and shoes stayed on the ground**,
  the trousers stretched between. So a garment is drawn from another copy of the body\'s pose than the skin is, and that copy
  does not get what the mod writes into the frame. With the brain of the stand-in alive and its own idle going on under the
  recorded pose (and `aplace 0`, `nopose 1`, unfrozen: all "no change" by the user), that copy is fed by the stand-in\'s own
  animation. A puppet of Redemption Editor has no animation of its own: nothing rewrites the frame, and the pose written
  stays for everything that reads it.
- Build 49: the people of a clip play no animation of their own (`SET_PED_CAN_PLAY_AMBIENT_ANIMS` and
  `SET_PED_CAN_PLAY_AMBIENT_BASE_ANIMS` off at the hold and twice a second; `actor_no_idle 1`, `aidle 0|1`). Both natives
  bound, no fault in the mod\'s session; what the eye sees: not yet reported.
- The test `lift <m>` (the root bone raised) is off by default: it was left at 3 m in one session of the mod\'s, which is the
  picture of the men standing in the air.

## The early write, and why it took the game down (builds 50 to 58, 2026-12-23)

- **The thought (Modmee's, on Kerosene's page on the body shape):** the change has to reach the frame before the jobs read it, not inside
  the pose routine only: "two more hooks of the same kind (the copy job `0x048ADB00`, the pose job `0x048AB3F0`) carry the lift into the
  copies hair, lashes and cloth are worked out from". Kerosene's own hook there runs the game's code first and puts its change on top
  afterwards ("bone offsets go on top of the game's pose, and the skeleton's object-space transforms are rebuilt (`0x04DA4DB0`)"); from the
  pose job it only reads the frame's pointer and its table out of the registers at the call (`0x048AB43B`).
- **How a pass of a skeleton is built (the image; `ins.py` in the research folder's `tools` gives the instructions by RVA):** the scheduler `game+0x48B4840(task)`
  keeps a context on its stack (`0x55A2BB0` starts it: `+0x20` the body, the task's `+0x20`; `+0x28` its entity, the body's `+0x98`; `+0x30`
  the skeleton, the entity's `+8`), and calls the enqueuer of the copy jobs (`0x48ADBA0`) before that of the pose job (`0x48AA100`).
  - The frames of a pass are cut from a pool in one block (`0x4E7D5F0`), each `skeleton+0x34` bytes (`0x55D4450`: the offsets of the first
    eight of them), and the block goes back once the pass is done.
  - The copy job: the destination `+0x28`, the source `+0x30`, a table of pairs source > destination `+0x38` (a count, then 8 u16 an entry:
    four pairs; then one more count, of four pairs of single floats), "the whole buffer" `+0x40`, "filled first" `+0x48`, the size `+0x50`,
    and the pointer its timing goes to `+0x58`. It calls `0x4F180A0`, which copies whole or by the pairs. Put on by `0x48ADE40`,
    `0x48AEAA0`, `0x715F0`, `0x5C400`, `0x668B0`.
  - The pose job: the frame `+0x28`, the skeleton `+0x30`, the table `+0x38`, its timing `+0x40`; it calls the pose routine at `0x48AB43B`.
    Put on by `0x48AA630` only, which takes the second evaluation (`0x48AB040`) for it when the component's `+0x71` is set.
  - A job names its body by the pointer its timing goes to, less 0xB0: the body the scheduler was called for.
- **Seven builds went down, and why (larp's `D:\Games\GTA\data952987A\crashes.log`: a report a run, with the registers and the
  stack):** the early write of builds 50 to 56 went through frame addresses remembered from earlier evaluations for half a second. Those
  are pool memory, cut again for the next pass or for the engine's job structures, and the write put a body's pose over them. The pose
  job read its skeleton (`+0x30`) as `0x3f79986cbe639ade`, two floats, and the pose routine went down at `+0x49` (`mov eax, [rcx+0x14]`);
  a copy job read its timing pointer as floats and went down at `+0x2E` (`mov cl, [rax+0xC]`); a pose job once at `+0x1E` the same way.
  Windows' own log has nothing of these. So it was never the engine minding the moment or the content: "the rest pose instead of the
  marker" and "the fresh table" were shots in the dark, each built and run.
- Build 57's hook on the scheduler (`earlysch`) was never run in game: it looked for the skeleton at the body's `+0x60` (it is the entity's
  `+8`, the entity being the body's `+0x98`), and would have written through the remembered frames all the same. Gone in 58.
- **Build 58:** a job's own frame, skeleton and table are exact for each other, and only those are written through.
  - The pose job's hook notes, for the body it finds (by the skeleton, or by the groups' bone data as the second evaluation's hook does),
    the frame and the table as a pair behind a count, the size of a frame (`skeleton+0x34`), and the record by which a job names its body.
    `earlyp 1`: the recording goes into that frame before the job runs, written as the routine's hook writes it (`eraw 0`: the marker for
    "unset" instead of the rest pose).
  - The copy job's hook finds the body by the record its timing goes to; when its source is the very frame of the body's pose job and
    its size is a frame's, `earlyc 1` writes the recording into the source first, and the copy carries it on.
  - `jtrace <n>`: the next n jobs of the bodies held go into the log, a line a job (a pose: skeleton, frame, table, a frame's size, the
    body's record; a copy: destination, source, which of them is the pose frame, the table with its first pairs, the size). `jtrace` alone
    counts them. What it is to tell: whether the copies hair, lashes and cloth are worked out from are made from the pose job's frame
    (after it, or before it) or from another buffer; `earlyc` can be worth something in the first case only.
  - The three are off by default, and nothing of them has been seen in game yet.
  - The same build applies `nopose 1` to people: until 49 the test looked at vehicles and loose things only (`testNoPose && tr.type`,
    people are type 0), so "nopose: no change" of build 43 said nothing of the pose override. To be looked at again.

- **Seen in game by the user (2026-12-23, build 58):** `earlyp 1` (the recording into the pose job's frame before the job) changed nothing;
  `earlyc 1` as it was never wrote (it took a frame's size from `skeleton+0x34` of the pose job's skeleton, and there lies no size: the
  trace shows 0, 9, 10, 1933016223 there). **`nopose 1`, which reaches the people since build 50: they took an idle pose and animation
  and looped in it, and the clothes and the hair were in their place at once** (they could not turn or move: nothing placed a pose).
  `nopose 0`: the bodies went back to their recordings, the hair and part of the clothes stayed in the idle. So a body is held well
  enough (frozen, without collision, placed every tick, its brain stopped): what breaks the hair and the cloth is what the mod writes
  into the bones. "The pose override: ruled out" of build 43 is void, it never reached a person.
- **The job trace (`jtrace 40000`: 7109 passes of 31 bodies, 82 s; `jtrace.py` and `jpass.py` in the research folder's
  `research2\work\cloth`):** every pass of a body is built the same way. A whole copy fills the pass's pose frame from one buffer of
  the body (7048); one whole copy is made out of that frame back into the same buffer (7047) and one more into another of the body's
  buffers (6506); then the pose job poses the frame (7109); then a part of the frame is copied out by a table (7104: the first four
  channels and a block of 44). Other whole copies go between the body's other buffers. So the copies are made out of the pose frame
  before the pose job: what the mod writes into the frame inside the job never reaches them, and they carry the stand-in's own
  animation. That is Modmee's finding ("the copy job and the pose job carry the lift into the copies hair, lashes and cloth are
  worked out from").
- **Build 59 (`earlyc 1`, off by default):** the copy job's hook knows a body by the record its timing goes to and a pass by its
  shape: the whole copy from the body's "filled from" buffer is the fill (its destination is the pass's pose frame, its size a frame's),
  every copy whose source is that frame is made out of the pose frame. The recording goes into the frame once the fill is done (after
  the original copy: both copies out of the frame see it whole, whether they run one after the other or together), and again before
  each copy out of the frame; the pose job writes it a last time. Written only through a copy job's own source or destination and the
  pose job's own skeleton and table of the same body (a pair behind a count). Where the recording has nothing for a bone such a copy
  keeps what the engine has (`eraw 2`, the default; 1 the rest pose, 0 the marker). The pose job finds the fill of its pass among the
  last eight whole copies of the body and learns the buffer from it. To look at with it: `kdef 1` (the bones the recording left alone
  given to the engine in the pose job's write too), which drew stretched clothes in 43 when the copies still held the idle. Nothing
  of it seen in game yet.
- ScriptHook VI 0.8.1 (the user brought `D:\Games\GTA\scripthook`): a script host (a tick hook, a post-physics hook, natives, an
  overlay); none of the pose, copy and job addresses are in its DLL. Nothing for the cloth and hair there.

- **Seen in game by the user (2026-12-23, build 59, `earlyc 1`): the hair and the clothes sit as they should, eight parts in ten.** What
  is left: a blinking, people and their hair and clothes taking the idle state for a split second, at random, and stretched polygons when
  the camera turns. `kdef 1` and `eraw 0` after it: nothing more to the eye. The log of the run: of 182,344 passes the fill was known as
  it ran in 165,167 (nine in a hundred were not); of 309,148 copies made out of the pose frame before the pose job 228,733 were written
  and 80,415 passed by (bodies not replaying: actors out of the picture at the time, or seated by the game: 5 of 31 in the trace).
- **Why a fill was not known (`jpass2.py`, then `jsim.py`, which runs the hook's logic again over the trace):** the buffer a body's pose
  frame is filled from is not for good. In the trace every body changed it at the same moments (186 fills from one buffer, then 5 from
  another, then 71 from a third), and build 59 knew a fill by that buffer alone, so every change cost a pass, and its copies out of the
  frame with it. With a copy known by the pass instead (its source was written by a whole copy of the body since the body's last pose
  job) the same trace has 63 copies not known in 13,556, all but one in the first pass of each body, where no table is known yet.
- **Build 60 (`earlyc`, on by default: seen to help in game):** a copy is known as made out of the pose frame four ways: the fill named
  the frame (a whole copy out of the buffer the pass before was filled from); the source is the last pose frame and as large as a frame;
  the source was written by a whole copy of the body since its last pose job. The pose job, which knows its frame for certain, finds the
  fill of its pass among the whole copies since its last run (and so the buffer of the next pass) and counts the copies made out of the
  frame that were not known as they ran: `jtrace` says "not known as they ran", which is to stay near 0 in game if the blinking is gone.
  If the blinking stays with it at 0: the other whole copies of a pass (a scratch frame filled from the body's second buffer) and the
  part copied out after the pose are what is left to look at. Nothing of build 60 seen in game yet.

- **Seen in game by the user (2026-12-23, build 60): the blinking is gone, ninetynine in a hundred.** Left: harsh stretched polygons every
  time the camera turns, once up to the game going down (no report of it: neither larp's crashes.log nor Windows' has the run), and a
  new fault: a man's belly and forearms through his T-shirt (not that man only). The trace of 60 (60,000 jobs in 13 s, the camera
  turning): of 20,145 whole copies made out of pose frames 87 were not known as they ran (the first pass of a body, and a changed
  buffer); the buffer a body is filled from changes every pass while the camera turns; most bodies keep one table and one size.
- **The cause of the harsh artifacts and, most likely, of the crash: the pose job's hook knew a body by its bones too** (the spare way
  of the second evaluation's hook, `findKindred`: as many groups of the same sizes, and the address of a frame the body's pose frame
  had). Frames are pooled: in those 13 s it gave 40 pose jobs of other skeletons (other tables, other records of a body) to three
  bodies: slot 50 32 times (19 skeletons), slot 29 6 (7 skeletons, frames of 1600 to 2432 bytes), slot 4 2. Each such job put the
  other body's table and record into the slot: the copies of the body were then written by a table of another frame (stretched
  polygons), and with a table of a larger frame past the end of a smaller one (the crash, by all appearances: memory spoiled, no
  exception). Nothing of this was written by the routine's hook, which is why the builds before 59 had no such artifacts.
- **The belly through the shirt:** a bone of a garment the recording has no counterpart for is posed by the routine as the model
  rests (the marker), but in the copies out of the frame it kept what the engine had (`eraw 2`), the stand-in's own animation: the
  shirt hung from a body in another pose. Build 61: such a bone takes the rest pose in a copy out of the frame, as the routine poses it;
  a bone the recording has but left alone keeps what the engine has (a simulation drives it), unless `eraw 1`.
- **Build 61:** the pose job's hook takes the body's own pose jobs only (`find(st)`), and `findKindred` knows a body by the addresses
  of its groups' bone data only (by the frame's address no more, in the routine's hook and the second evaluation's too). The table
  goes with the bytes of the frame it is for (the fill of the pass, found at the pose job): a copy is written only when its frame is
  as large and its skeleton is the one the slot follows. `jtrace` counts the copies passed by each way (the frame of another size than
  the table's, no table yet, the body not replaying), and the log says once a second when a body's table gives way to another.
  Nothing of build 61 seen in game yet.

- **Seen in game by the user (2026-12-23, build 61): nothing changed.** The stretched polygons come with every turn of the camera as
  before; `eraw 1` and `eraw 2` do nothing for the skin through the clothes. The counters of the run are clean: of 210,223 whole copies
  made out of pose frames 188,488 were written, 276 were not known as they ran (one in a thousand), none passed by a frame of another
  size, none for want of a table, 21,735 with the body not replaying. So the artifacts are neither copies missed nor a foreign table.
- What the log of 61 shows: **a body's table gives way to another at times** (slot 9 four times in a minute between two tables of a frame of
  6,656 bytes; slot 12 between two of 5,952 and later to one of 3,824; twenty switches said in two and a half minutes, at most one a
  second by the log's own limit), which is when its detail changes. In the pass of a switch the copies out of the frame were written
  by the table of the pass before: some channels as the body will not read them, some left with the engine's own values.
- **Build 62:** (1) the commit: the pose job, which knows its frame and its table for certain, writes the recording again into the
  destination of every whole copy the pass made out of the frame, as large as the frame; (2) the test `tfill` (off): the copies are
  written by every channel a bone of the skeleton was read from of late (kept by the slot per frame size), not by the last table
  alone; (3) after every whole copy made out of a pose frame the copy is looked at: a float that is no number and no marker, or larger
  than 10,000, is logged with its place (what the stretched polygons come from is to show itself so); (4) when a table gives way, the
  first eight switches say how the two differ, bone by bone: alike, left by the new one, taken up by it, moved. Nothing of it seen in
  game yet.
- **The faces (FACE.md, read again):** facial animation is not in the skeleton the mod overrides. A facial component (ped-table
  sub-index 0x1B, `game+0x50BCCA0([ped+0x9C])`, a face object at `c+0x98` with the playing clips at `c+0x120`, `c+0x138`, the dict at
  `c+0xF4`) and a facial director (sub-index 0x1C, `game+0x51DC340(entity)`, idle clip at `x+0x340`, timers `x+0x310`, `x+0x314`) feed
  the expression pass (`game+0x2BB3E70`), which lays the face over the posed skeleton; the mod records inside the pose routine, before
  that pass. The facial functions ask the ped's LOD through the getter `game+0x4F97B70` and the director gives up beyond 40 m of the
  viewer (`game+0xA02CF70`): stone faces and soapy faces are that gate and the stand-in's own idle face, which has no clip of the
  recording in it. The way is FACE.md's: record the clips the game feeds a face (and their dict), play them on the stand-in
  (`PLAY_FACIAL_ANIM`, the director's start `game+0x434EB0`), with the LOD kept at 0. A feature of its own; not begun.
- **The skin through the shirt** is not the unset bones of the copies (`eraw`). Not known yet: whether the shirt's own cloth
  simulation is worked out at all for a body held (the expressions job gates springs, fit, hair and lashes by the component's LOD,
  category and state; the vertex cloth has a gate of its own, not found).

- **Seen in game by the user (2026-12-23, build 62): the artifacts and a rare twitch of the clothes and the hair stay; `tfill 1` does
  nothing for them; `lodhook 1`: the faces perhaps more detailed (not compared before).** The skin through the clothes stays.
- What the log of 62 told:
  - **Two tables of one body are two layouts.** Of a body with a frame of 5,952 bytes, two tables had of 313 bones' channels read in
    both: 2 alike, 156 left by the new one, 23 taken up by it, 332 moved (another body: 2, 180, 35, 427). So in the pass in which a
    body's table gives way, the copies out of its frame were written by a table of another layout: the recording scattered over other
    bones' channels (the commit of build 62 put it right a moment later, in its place). 122 switches in three minutes over about sixty
    bodies, and many at once when the camera turns (the detail of many bodies changes together). `tfill` wrote by stale channels of
    such layouts: worse than nothing.
  - The look for values that are no number was no look: 171,941 of 181,558 copies "held" one. A frame's last channels carry service
    words (0x4F97DE8B near the end of a 3,632-byte frame, in every body of that kind), and the player's frame has a 0xFFC00000 of the
    engine's own. Gone.
- **Where the table of a pass comes from (the image):** the pose job's table is `*(body + 0x88) + 0x20` (`0x5089470` gives body + 0x88),
    and before the pose job is made its enqueuer has the body's frame signature made again when the animation component holds a new
    state (`*(*(body + 0x98) + 0x80)` and its `+0x40` both there: `0x4E2ABB0` then writes body + 0x88). The copy jobs are put on just
    before that.
- **Build 63:** the copy job's hook reads the body's table itself (`*(body + 0x88) + 0x20`), after a short wait if the signature is
  still to be made again, and takes it only if every posed bone's channel lies in the frame; with it the copies are written by the
  table of the pass, not of the pass before. The commit stays. `jtrace` counts the copies met while the signature was to be made
  again, those written by a new table, and the passes whose pose job's table is not the one read from the body (that count is 0 or
  the reading is wrong). `tfill` is gone. Nothing of build 63 seen in game yet.
- **The skin through the clothes: the stand-ins are not dressed as the recording, and the user's thought was right.** The log of every
  run of another session than the clip's: `0 to be dressed as recorded`, and `pose slot N: ... 8 of its garments have no counterpart`
  for most bodies (slot 8: the recording has 13 groups, the stand-in 9 others). What a person wore is kept by the game in an outfit
  collection at the recording, and a collection's number is good in the run of the game it was made in only (`look.cpp`): a clip of
  an earlier session dresses nobody. A garment of the stand-in then takes the pose of another garment of the same size, or the rest
  pose. The way: ViceHook's `pedWornKeys` / `pedWornEquip` (vicehook-peddress.cpp, MIT): the 12-byte key of every piece a ped wears
  (the MetaPed look: `P_ENTITY_REF`, `P_METAPED`, the key builder `P_ITEM_KEY`), written into the clip, and put on the stand-in in
  any session by the apply-item-to-ped native (`_0x33E80177B03DA5B6`) after its own categories are removed. Not begun.
- `lodhook` (the LOD getter answering 0 for the people kept: 70 consumers, the facial system among them, FACE.md) is off by default;
  in build 22 it changed nothing of the hair and the cloth, which were then broken by the copies (builds 59 to 63), and the faces
  looked a little better. To be looked at again with the copies right.

- **Seen in game by the user (2026-12-23, build 63): the artifacts stay.** The counters: the body's table read at a copy is the pose job's
  (0 passes where it is not: the address is read right); but at a copy the body's signature was still to be made again in 199,491 of
  about 214,000: not a state that passes, the enqueuer of the pose job has the signature made again every time, after the copy jobs
  are put on. So a copy job never has the table of its pass (7 copies in all had a new one), and a write before the copies is by the
  table of the pass before: at each of the 73 switches of the run the recording went over other channels, and what the body's frame
  kept of it stayed there.
- **Build 64:** the recording goes into the copies at the pose job only (the commit: the frame's own table, into every whole copy the
  pass made out of the frame, as large as it). `earlyc 1` is that (the default); `earlyc 2` writes before the copies too (the test,
  as builds 59 to 63 did); `earlyc 0` off. The published copies are read a pass late by the engine in any case (a pass writes one of
  two and the next reads the other), so a pass of delay should show nowhere. With the diagnostics on, every pose job looks at the
  skeleton as the pass before and what followed it left it (a float in the bones' matrices that is no number or larger than 10,000:
  logged with the bone and its name, counted in `jtrace`). The test `prest`: the pose routine's write puts the rest pose where the
  recording has nothing, not the "unset" marker (the copies made out of the frame after the pose carry the marker as they are).
  Nothing of build 64 seen in game yet.
- The export of the user failed: FFmpeg could not open `hevc_nvenc` on his machine ("Could not open encoder before EOF"). The
  encoder is `[video] codec` in config.ini: 0 h264_nvenc, 1 hevc_nvenc, 2 av1_nvenc, 3 libx264, 4 libx265: a software one (3) is to
  be taken there. Not looked into further.

- **Seen in game by the user (2026-12-23, build 64): the artifacts stay**, with `prest 1` as without it; `earlyc 0` turns the hair
  and the clothes into "flying things" again (the stand-in's idle: as before build 59). A short clip exported: no artifacts in it (the
  camera moves slowly there). The user's pictures of them: long thin spikes of skin and of cloth out of one man's shoulder, twenty
  metres and more, the rest of him right; and flat planes of skin and cloth over the picture near the camera; once behind the camera,
  throwing ray-traced shadows and reflections, and that took the game down. The watchdog of 64 said every skeleton: the word at +0x1C
  of a bone's entry is its name (a hash), no float. Counters of the run: 89,056 passes committed (161,253 copies), 202 copies not
  known as they ran, 135 tables giving way, none read wrong from the body.
- **Where a body's passes come from (the image):** `0x4EDE870(animation object, a descriptor of 32 bytes)` keeps the descriptor
  (`+0x188..+0x1A0`), asks `0x4EDE8D0` whether the body may be updated now (a detail of 0 or 3 and a look at bodies it waits for,
  `0x4EDEA80`; else it is queued by `0x4EDEF10`), then `0x4EDEBA0` makes the task and calls `0x74780(global, the body, flags, task)`,
  which puts on the chain of jobs: the scheduler (the copy jobs and the pose job) only with a state of the task (`+0x61`:
  `!0x4EDEEF0` under the descriptor's flag 2), a cheap chain when `task+0x78` and `+0x80` are set. The animation object's record is the
  body's less 0x38, and its detail (`+0x10`: the body's less 0x28) goes into every job of the chain. **What makes a body's passes 30,
  22, 11, 5 or 2 a second was not found** in these functions.
- **The thought of the moment (not shown):** the expressions of a body held (springs: hair, lashes, the fit of cloth, the face) are
  let run every frame by the component's detail held at 0, while the body is posed a few times a second: they get a pose that jumps,
  and a hitched frame on top; a bone thrown off draws the skin and the cloth out of it. A body with few passes and no expressions,
  as the engine has it far off, shows nothing of it.
- **Build 65:** the watchdog skips the name and says a place farther than 20 m in a bone's first matrices (with the body's passes a
  second and its animation detail). `jslots`: the bodies' passes a second by the detail of their animation object, counted since
  `jtrace <n>` or the last `jslots`. The tests `animlod` (that detail held at 0 for the people on stage, from the tick) and `acat <n>`
  (the categories their expressions are let by: 07 as before, 0 none). A frame longer than 120 ms is said once a second. Nothing of
  build 65 seen in game yet.
- **Git (the user's word, 2026-12-23):** every build from 65 on is committed and pushed to his fork, `git@github.com:ivan-n-d/
  RockstarEditorVI.git` (the remote `fork`, the branch `main`; the key `id_github` in his `.ssh`); the work before it, never committed
  by him, went as one commit. `origin` (the author's) is not touched, and nothing is pushed with a force.

- **Seen in game by the user (2026-12-23, build 65): `animlod 1` took the game down at once.** larp's report: a read of 0x18 at `0x4E4D263`
  (from `0x4E4D042`, `0x4E4CE77`, `0x4E4CD31`, `0x2BA8BA7`, `0x556DF43`, the job `0x48B47C0` at `+0x34`, the job runner): with the
  animation object at detail 0 the engine runs that job for the body, and it goes through a list of the body's in which a place is left
  empty (`*entry == 0`). A body's way to that detail is the engine's own, with what it loads for it: the test is out (66).
- **`jslots` of that run: all the 53 bodies with pose jobs go by detail 3 in their animation object** (the first count's time was
  wrong: its "passes a second" is to be halved or less; right since 66).
- **The watchdog of 65 said 95 skeletons** (its limit: two a second). One and the same word, 0xFA82E6FB, in bone 562 of five bodies
  (its name 0xE6F7F08E) and 0xFB61FBB5 in bone 614 of another: the engine's own, no place. And others that are places: 42.5 m in bone
  170 of slot 7 (0x8D54EDE4), 86.9 in bone 167 of slot 18 (0x4601793A), 30.3 in bone 333 of slot 14 (0x28BFD429), and a NaN
  (0xFFC00000) in the second matrices of bone 229 of slot 45 (0xBDB21C4F) and of two more: bones thrown off, in bodies at detail 3.
- **The state of it, as the two facts give it:** a body held is drawn at its best, for the mod holds the component's byte at 0, and
  posed at detail 3, for the engine keeps the animation object's byte there (a job of the pass is made by that object, and the
  engine's own call that puts the detail there is not found). At detail 3 the engine poses few bones of a body and leaves the other
  entries as they were; the body is drawn with every garment: the stretched skin and the cloth. Not the recording, not the copies.
  What puts the bodies at 3 is not known: candidates are the freeze (`afreeze 0` then `jslots`: are they at 0 then?), and the engine's
  viewer being elsewhere than the camera of the editor (a scripted camera: `CREATE_CAMERA`, `RENDER_SCRIPT_CAMS`).
- **Build 66:** `animlod` does nothing; the watchdog passes over words of 1e30 and more, names the first three bones concerned and
  counts them; `jslots` counts from the first pass and says the bodies by their distance to the engine's viewer and the detail.
  Nothing of build 66 seen in game yet.

- **Seen in game by the user (2026-12-23, build 66): the artifacts stay after every command;** after one of them the twitching of the
  people became frequent and constant: the unfreeze (`afreeze 0`) sets bodies with physics against the placing of every tick.
- `jslots` of that run: 32 bodies with pose jobs before the unfreeze, 35 after, **all at detail 3 both times** (so the freeze is not
  what puts them there); 24 of the 32 at 20 to 40 passes a second, 8 slower (6 under 5). The distance table was read wrong (an
  entity's record, not the person: "40 m and more" for all of them means nothing; right since 67).
- The watchdog of 66 said 205 skeletons, and what it said was no place: the first set of a skeleton's entries is bone data (hashes;
  words that count down from one pass to the next, as 0x45B22AE0 to 0x4404226F in bone 15 of slot 15). The second set is where a
  NaN was seen in build 65 (bone 229 of slot 45, 57 of 28, 190 of 11): looked at as the matrices since 67, with a sample of both sets
  said once.
- **Found in the mod (2026-12-23): where the engine measures a body's detail from.** `SET_FOCUS_POS_AND_VEL` (the mod's `SET_FOCUS`)
  was called once, when the camera of the editor was made, at the camera's place of that moment (`scene.cpp`, `camera()`), and never
  again while the camera went wherever the clip or the user took it. The engine's viewer (`game+0xA02CF70`, "pos + sector*32") is its
  focus; a body's detail is measured from it, and every body of a clip away from the editor's opening place stood far from it: detail
  3 (few bones posed), passes few, the facial layers off beyond 40 m (FACE.md), the hair and the cloth worked out seldom. A script
  camera's focus is set every frame it renders.
- **Build 67:** the focus follows the camera of the editor every tick, with the camera's speed (`[playback]`... the dev command
  `ffocus`, on by default); `jslots` says the viewer, the camera and the player and the bodies' true distances; the watchdog looks at
  the second set of a skeleton's entries. Nothing of build 67 seen in game yet.

- **Seen in game by the user (2026-12-23, build 67): the artifacts stay; the faces are truly more detailed ("deep skin texture").**
  `jslots`: the engine's viewer is the camera of the editor now (0 m from it); the player 39 m from it; 32 bodies with pose jobs,
  **all at detail 3 and all 40 m and more from the viewer** (their true distances now), 20 of them at 20 to 40 passes a second and
  12 slower.
- The sample of a skeleton's entries: an entry is a quaternion, a place and a scale (12 floats); the first set is the bones' local
  transforms, the second their object ones. (The "name at +0x1C" of build 64 was the place's fourth float, an odd word in it.)
- The watchdog (273 lines) then said what a body at detail 3 is: hundreds of its entries the identity (0, 0, 0, 1) with a word that
  is no place in them. The engine poses few bones of such a body and leaves the rest.
- **So the artifacts:** a body 40 m and more from the camera is posed by the engine at detail 3, as any far person of the street is,
  and drawn at LOD 3 by it. The mod held its LOD at 0 (as at 21: every body of a clip at its best, that hair, cloth and faces be
  worked out): drawn with every garment over bones the engine had not posed. With every turn of the camera more of them came into
  the picture; an export of a slow camera had few of them in view. With the focus following the camera (67) the engine itself gives
  the bodies near the camera their best detail, faces first.
- **Build 68 (`lodnear`, on by default):** a body whose animation object goes by detail 2 or 3 is let to the engine's own detail: its
  LOD not held at 0, not stamped seen, the hold it had given back; held and stamped as before where the engine poses it at 0 or 1,
  and where no pose job of it was seen. `jslots` says how many ticks let bodies so. The watchdog says nothing more of bodies at
  detail 2 and 3. Nothing of build 68 seen in game yet.
- **Seen in game by the user (2026-12-24, build 68): the artifacts are gone completely.** The stretched skin and cloth came of the
  mod holding every body of a clip at LOD 0 while the engine posed the far ones at detail 3 (few bones), and of the engine's focus
  left where the camera was when the editor opened (67, 68). The user's task list is `docs/tasks.md` from this day.

## The person who vanished on getting into a car (build 69, 2026-12-24)

- **The user saw it:** a woman gets into a car and vanishes at once; the car drives off as if somebody sat at the wheel; her getting in is
  jerky. The log: "person 5: put into seat -1 of vehicle 28 at 15.53 s", and at once "seated in vehicle 28, but 79.7 m from where the
  recording has it: placed there too".
- **The clip told it (`tools\clipinfo.py`'s reader):** person 5 stood at (-1232, 7054) all the time; the vehicle her key named, track
  28, a parked one at (-1304, 7088), 79 m away, never moving; the car by her was track 23 (0.6 m). **Of 114 "in vehicle" keys of that
  clip not one named the vehicle the person sat in**; each named one five tracks further.
- **The recorder's fault (`recorder.cpp`, the save):** the tracks of people that could not be posed were taken out first, then those with
  less than two places, and only after the second lot were the numbers of the tracks others name put right (`went`, `put`): every track
  after the first lot kept a number too high by that lot's count (five here).
- **Build 69:** both lots go at once and the numbers are put right once. A clip of an earlier build is put right as it is read
  (`repairSeats` in clip.cpp, files before version 10): a key keeps its vehicle where that one stands within 8 m of the person at that
  moment, else the recorded vehicle nearest the person, within 6 m, is named; said in the log. On the old clip by the same rule: 70 keys
  put right, each by five tracks, the right vehicle 0.4 to 1.2 m from the person. And a person is put into a seat only where the recording
  has the vehicle within 8 m of it (`seat()`: "left on foot" otherwise): never drawn out of its place and back again. The user has
  deleted his clips and records new ones; nothing of build 69 seen in game yet.

- **Seen in game by the user (2026-12-24, builds 69 and 70): the person vanishing on getting into a car is gone.** Two things of the seating
  were left: the getting in is jerky ("as if the body changed poses for microseconds"), and after the clip was rewound a little the
  driver took the passenger's seat and the passenger the same.
- **The log of the second session told both.** "person 4: put into seat -1 of vehicle 23 at 19.37 s", and at once "seated in vehicle
  23, but 1.3 m from where the recording has it: placed there too" (person 9 at the clip's start: 1.5 m; person 5: 2.2 m): the
  body's place is read in the tick the game was asked to seat it, before the game has moved it from the door into the seat; the mod
  put it where the recording had it by hand (`setTransform`), which drew it out of the seat; when `IS_PED_IN_VEHICLE` said no, it was
  seated again (the cadence was a second), and so round: the game's pose in the seat, the recording's pose by the door, the game's.
  And on the third try of a piece of the recording `seatTries >= 2` took "the first free seat" (-2), and `seatTries` was not begun
  again for a key of the same time after a rewind: "person 4: put into seat -2 of vehicle 23" again and again, "person 5: the game
  would not seat it in vehicle 23 (seat -2)". The clip itself is sound: 30 pose keys a second through the getting in, one layout, no
  bone's place going A, B, A between three keys (`flicker.py` in the research folder).
- **Build 70:** the place of a body seated is looked at half a second after the game took it into the seat, and the body is put where
  the recording has it only when it is 5 m and more away (a vehicle with somebody in it is placed by the game's own command from
  then on, which carries a body along). The seat as recorded is asked for, six times over half a second each, and no other; the body
  is unfrozen before it is asked; the tries begin again when the body leaves a seat or the piece of the recording changes.
- **The first session: the game went down as a clip of the same session was put on stage** (22 stand-ins to be dressed). No report of
  it: neither larp's crashes.log nor Windows'. The last the mod said: "native 0xD91829BF21492ADE faulted (0xC0000005): not asked
  again" (`IS_PED_IN_WRITHE`, asked by the brain's check `inert()` of a stand-in just made and being dressed) and the end of the
  log. Never seen in a session that dressed nobody. The cause is not shown; the check is not made of a body two seconds old or one
  being dressed since build 70.

- **Seen in game by the user (2026-12-24, build 70): no crash; everybody takes its own seat, and rewinding changes nothing of it.** The
  animations are jerky all the same, and not only in a car: stand-ins are a little twitchy as they stand or walk, and any quick
  motion of theirs (sitting down on the ground, crouching, getting into a car) is ragged. The player is smooth ("perhaps a micro-jerk,
  not to be seen").
- **The thought of the moment:** the engine poses a stand-in, which has no animation of its own, about thirty times a second at its
  own uneven cadence (a pass with a pose job only when the body's `+0xd5 & 1` says there is something to pose: `0x48ADBA0`), and
  the player every frame: so whatever a stand-in does quickly steps. The ask of the engine to update a body's animation
  (`force_update`, `lod::askUpdate`: as FORCE_PED_AI_AND_ANIMATION_UPDATE asks) was made once, when a body was made (`hold()`), and
  never a tick again on playback: the note of 2026-23 that it "gave no more evaluations a second" was of a free camera on bodies at
  detail 3 (the focus left behind) and of an ask made once.
- **Build 71:** `fupdate 1` asks it every tick for the eight stand-ins nearest the camera (off by default). `jrate` says per body how
  often its pose job ran in the last two seconds and how even (the median and the longest interval, those over 45 ms), and how
  often another call of the engine's pose routine (4DA5670, 2BB4390, 329710) posed it since the count began; the first slot is the
  player's, as a rule. Nothing of build 71 seen in game yet.

- **Seen in game by the user (2026-12-24, build 71): `fupdate 1`: "at first as if smoother, light jerks left; after a few viewings strong jerks again": a body at
  the moment of an animation, or seated in a car, is thrown half a metre up and sideways for microseconds, as a blink.** And twice in
  the session the stretched polygons came from a passing car with people driving out from behind a building the camera already looked
  at (noted in the task list: bodies posed the first time, before the recording?).
- **`jrate` of that session.** The pose job runs 30 times a second for every body, the player's too: the thought that the player is
  posed every frame and a stand-in thirty times is wrong. Two things it showed instead: (1) the pose job runs twice at one stroke
  (every second stamp is the first one's twin); (2) **another call of the engine's pose routine, `0x4DA5670`, poses the stand-ins 35 to
  95 times a second and the player never** (the player: `2BB4390`, the expressions, 52 times); with `fupdate` the pose job fell to 5 to 7
  a second for the bodies near the camera and `4DA5670` rose (the ask was made 8,663 times).
- **What `0x4DA5670` is (the image):** `0x4830690`, `0x482A800`, `0x53DD470` and its other callers copy a body's skeleton into a scratch
  one, pose the scratch from a frame (`4DA5670(frame, scratch skeleton, table)`), rebuild its object transforms (`4DA4DB0`) and read a
  bone's matrix out of it (`0x4830850`): the engine asking where a bone is. It draws nothing. But since build 41 the mod, finding the
  body by the scratch skeleton's bone data (`findKindred`), wrote the recording into the frames of those too (`pose_copies`: "the copies
  hair, lashes and cloth are worked out from"), 35 to 95 times a second into the engine's scratch work on a stand-in, and never on
  the player: the stand-ins jerked in any quick motion, the player did not; `fupdate` made more of them, and the jerks grew.
- **Build 72:** `pose_copies` off (the default and `config.ini`): the scratch copies are left to the engine; hair and cloth follow by
  the commit at the pose job (builds 64 to 71 did that in game with the flag on, and the commit does not depend on it). `jjerk [seconds]
  [track]`: three seconds, a line a tick for the stand-in nearest the camera (its entity's place, the first posed bone's place in the
  skeleton, local and object), and a line a write of the recording into a frame of it with the call that posed it. `jrate` passes over
  the twin stamps and says them. Nothing of build 72 seen in game yet.

- **Seen in game by the user (2026-12-24, build 72): `pose_copies 0` changed nothing: the jerks stay.** So the scratch copies (`4DA5670` and its
  kin) never reach the picture; the hypothesis of build 72 is void. The pictures of that session, and the clip (person 8, a woman on the step
  by a garage; `C:\Users\kreux\AppData\Local\Temp\opencode\root8.py` reads a track's root bone):
  - sitting on the step (0 to 7 s, and 21 s to the kick): her body sunk by about the step's height: the pelvis in the step, the legs below the
    lower pavement. The recording: the origin at the standing height (29.668) and the root of her pose 0.82 m below it (on the step's top),
    turned 23 degrees about x; her feet on the lower pavement.
  - the frame after the kick: only her head above the ground (the body 0.8 m too low), then lying right, and from 41.2 s on (the ragdoll over)
    lying a little under the kerb. The recording: in the frame the ragdoll starts the origin drops 0.73 m in one key (37.473: 29.668, 37.506:
    28.941) while the pose key of the same time still has the old root (-0.816): **a hole of the capture** (the skeleton of that frame was the
    ragdoll's, not the animation's; the pose key follows one key later). Lying in the ragdoll: the origin on the ground (28.85) with the root at
    it. From 41.0 s: the origin back at 29.668 and the root 0.877 below it, turned 84 degrees (lying), which is when she is a little sunk.
  - So the body is right when its root is at its origin, and sunk when the root of the pose is far below it. The mod writes the root's place as
    any bone's (no rule of its own), and places the entity by the matrix without an offset: what sinks her is done after the mod's tick.
  - `jjerk` of the session before (build 72) caught person 4, seated by the game (replays 0): the entity 12 cm off the recorded place for 0.27 s
    and back. The recording did not move (the car stood): the note of the day before, "the game moves the seated body after the car", was wrong.
- **The thought (build 73): the leg IK of the engine.** It plants the feet where it probes the ground and moves the pelvis to let them reach; it
  runs for a person within 60 m of the viewer at LOD 0 to 1, not in a vehicle and not in a ragdoll (the gating, below). A person recorded had it
  switched off by its task (sitting on a step); the stand-in has no task, and the IK goes on over the recorded pose: the sitting woman sunk by
  the step (the pelvis lowered that the feet reached the lower pavement), a lying one a little, every quick motion of the legs fought. Why the
  player is smooth is not known.
  - Natives: `SET_PED_LEG_IK_MODE` (`0x900601423C690A47`, ped and a mode; handler `0x4BD9740`, core `0x4BE0C50`): the person's IK component
    (by the id at +0x9C, `0x531DDB0`) gets `(dword +0x648 & ~3) | mode` for a mode under 4. `SET_PED_CAN_ARM_IK` (`0xEC4B37BE93C4B292`),
    `SET_PED_CAN_HEAD_IK` (`0xD3AACF233EE3E7F6`), `FORCE_INSTANT_LEG_IK_SETUP` (`0x0592F83B12C38952`: `| 0x20` into byte +0x5A8).
    `tools\native_handler.py <hash>...` finds a native's handler as the mod binds them (the `cmp dword [rcx+10h],0 / js -> mov r64, id` of
    every function of .pdata).
  - `+0x648` is the component's **state** (0 off, 1 to 3 at work; the getter `0xA7C270`), moved by the component's own update (`0x18D860`,
    through `0x191E10`, which tells an object of a change): 0 to 1 when `0603290(..)` or a byte says so and `0x191E60()` does not forbid; 1 to
    3 and 3 to 0 by weights; 1 to 2 by `+0x654` and `+0x200`. `+0x5A8` are its flags: bit 0 stops the gating too, and **tasks set it while
    they run** (`0x360E020`: the component by the id, `byte +0x5A8 |= 1`; `0x11B29E0` the same): the engine's own "no IK while this task
    lasts".
  - The gating, two variants: `0x316100` (called from `0x315ED0`, `0x3400A00`) and `0x51D3360` (from `0x315FD0`, `0x3400A00`, `0x2020A80`):
    `if (flags & 1 || (state & 3) == 0) stop`; then the components by the id (`0x4FA1860`, `0x4DA28F0`, `0x4EF6280`, `0x4E63D10`, `0x4DD1230`,
    `0x50ED6C0`...), the LOD by the getter `0x4F97B70` (above 1: stop), the distance to the viewer (`0x4F2B0E0`) against 3552 squared
    (59.6 m: farther, stop).
  - Redemption Editor's `docs/research/peds-puppets.md` names a jerk of its own, `POSE_JERK causes=not_written`: the engine skipped the
    puppet's animation update in a frame, and the replay's pose was not written. Its remedies: a LOD multiplier and always-prerender;
    FORCE_PED_AI_AND_ANIMATION_UPDATE on a tick that finds no write; and the script thread writing the published pose into the skeleton
    every tick for a while after a skipped one (ApplyOverrideNow). A road to take if the IK is not the whole of it.
- **Build 73:**
  - `jcatch` (on by itself for 120 s as a clip comes on stage with diagnostics on; `jcatch [seconds]`): each tick every stand-in on foot that
    replays within 35 m of the camera is looked at: where the engine left the entity against where the mod put it the tick before (read
    before the placing), and how far the local transforms in its skeleton are from the recording (a guarded copy of the entries and of
    their table; against the slot's sample and the one of the tick before, the smaller: `pose::snapshot`, `pose::deviation`). A body 6 cm off
    its place or its root, or a bone 8 cm or 12 degrees off, is said of with its last twelve ticks and its IK component's state and flags
    (3 s apart at the least, 48 times at most); every two seconds one line of how many are off, with the player's own numbers for a measure
    of the comparison itself.
  - `aik 0`: `SET_PED_LEG_IK_MODE 0` and arm and head IK off for the stand-ins, told again every tick (the engine may put its state back);
    `aik 2`: the same and bit 0 of the component's flags set by hand every tick; `aik 1`: on again (`actor_no_ik` in the config). Off by
    default: an experiment.
  - `actor_ragdoll=0` in the user's config.ini (the experiment of build 44 gave nothing, and after the kick the game could throw the stand-in
    down by physics under the recorded pose). Nothing of build 73 seen in game yet.

- **Seen in game by the user (2026-12-24, build 73): `aik 0` and `aik 2` changed nothing: all jerk as before. And: "when she was kicked she fell by
  ragdoll and the body was right; as soon as the ragdoll ended she sank again, as if her zero point were a little below the ground";
  the feet of stand-ins are almost always a little under the ground; they twitch a little at rest; the player is fine.** The IK
  experiment is void: the component the mod found by `0x531DDB0` (as the core of SET_PED_LEG_IK_MODE does) is not the IK one on
  stand-ins: its `+0x648` read as text (`Char`, `COST`, `den_`), and the native's two bits went there. Taken out in 74. What the
  component of that type index is on a ped made by a script is not known.
- **What `jcatch` said (the log of build 73, 25 windows of 2 s):**
  - the entity is always where the mod put it the tick before (`0.00 m`; a seated one 0.13 and 0.18 now and then): the engine
    moves no body after the tick;
  - the skeleton as it stands at the tick is the recording: the root 0.00 to 0.01 off for most bodies in most windows (0.04 to 0.07
    on two, 0.09 at the start of the clip, before the first write);
  - what differs after the write: the bones of feet and shins (40 to 68 in bodies of 95 to 131 bones) turned 12 to 67 degrees with
    their places within millimetres; and the last bones of big bodies (534 to 595) far off now and then (0.1 to 31 m, 174 to 179
    degrees) on stand-ins and on the player alike: bones a simulation drives, and a measure of the comparison itself.
  - So neither the placing nor the write is what jerks or sinks a body: what the engine lays over them, or reads of them, is.
- **The sinking is the regression of build 72.** The user spoke of it first with 72 ("и вот ещё момент"), never before. In 72
  `pose_copies` was put off: the engine's other evaluations of a body's bones (`4DA5670` and its kin, 35 to 95 a second on
  stand-ins and never on the player: `jrate`) stopped getting the recording and saw the stand-in's own idle pose, a standing one.
  What a body stands on in the engine goes by those askings: a stand-in came out placed as a standing one: the feet a little under
  the ground, a sitting one sunk by the step, one lying after a ragdoll under the kerb, and one in a ragdoll (the origin on the
  ground, the root at it) right. The player has no such askings: right all along. **Build 74: `pose_copies` on again** (the default and
  `config.ini`). The jerks stayed with it off, so they are not these askings' doing alone: `jsync`, `jstack` and `jconv` are to tell.
- **The askings in the image:** `0x4830690`, `0x482A800` and `0x53DD470` are virtual methods of the animation component (vtables at
  `.rdata` `0x66804B0`: `482A800` at `+0x18`, and `0x6680538`: `4830690` at `+0x28`, `4830850` at `+0x30`), with no direct callers;
  `0x35B3B30` (which calls `35B6940`) and `0x7DFEC0` (which calls `53DD470`) are virtual too. `tools\ptrs.py <rva>...` finds where
  the image holds pointers to a function, in every section (x.py's find scans the code only). `0x4DA4C60` (which calls `4DA4D50`)
  is called from `0x48B4530`, `0x48B4960` (the scheduler's kin) and `0x4DA45D0`.
- **The conversion job `0x48AB550`** (the last step before the drawing copies: a page guard showed them filled by what it calls,
  `0x55D45C0`): a job of the pose job's shape, `+0x28` and `+0x30` two things, the table `+0x48`, a count `+0x50`, a flag `+0x58`;
  `0x55D45C0` transposes planes of quaternions, clamps them to [-1, 1], negates and normalizes: a conversion by a table from the
  frame into what the drawing reads. Its own table is at `.rdata` `0x668B410` with `48AB470`, `48AB530`, `48AB580` ... beside it.
  Hooked in 74 for `jconv` only.
- **Build 74:** `pose_copies` on; the IK experiment out; `jsync [seconds] [track]`: the timeline of the stand-in on foot nearest the
  camera that replays (or of that track): a line a tick (the wall clock, the engine's frame number `game+0xABBEEF40`, the clip time,
  the sample's number and the place), a line a pose job of it (the sample it read), a line an asking where its bones are (the
  sample it read, the place in the engine it came from); the slot keeps the number and the clip time of its sample (`sampleSeq`,
  `clipAt`, set by `setReplay`). `jstack [n]`: the next n askings of bodies that replay, their ways up as RVAs, a way once with its
  count. `jconv [n]`: the next n conversion jobs: a line for each of a body that replays (whether its `+0x28` or `+0x30` is the
  frame its pose job last posed or its bones), and their ways up. Nothing of build 74 seen in game yet.

- **Seen in game by the user (2026-12-24, build 74): the sinking is gone for everybody but one woman, whose legs are still under the ground**
  (by her picture: other shoes than the recording's, boots where there were sandals: the outfit of another session, task 8). The sitting
  one is right. All three commands were given; the jerks are as before; the frame of the ragdoll's start (only the head above the
  ground) stayed, as it was not touched.
- **`jsync` (person 5, walking, 3 s):** every tick of the mod gets its pose job 2 to 10 ms later with the same sample of the recording
  (number and clip time alike, 89 ticks and 90 jobs); the ticks are even (33 ms). The pose and the place of a body go in step: no skew
  between them. The frame number read at `game+0xABBEEF40` came out 0 all along: not a frame counter as read here, or not one that
  goes on in the editor. And: in those 3 s the engine did not ask once where the bones of that body are.
- **`jstack` (300 askings in 0.87 s, of bodies that replay): two ways up.** 225: `4DA5670` (the caller of the pose routine) < `4DA4D50`
  < `4DA4C60` < **`4DA45D0`** < `3D8AB10` < `3D8A7D0` < `2570310` < `221C1F0` < `2215EA0`; 73: the expressions job `2BB4390` <
  `221C1F0` < `2215EA0`. So the askings are `0x4DA45D0`: a ped's maintenance in a job. It clears a flag of the record, may go a way
  of probes (`4DA4AE0`), and unless the animation component's `+0x119` bit 3 is clear and the flag was clear, goes through the
  objects bound to the ped's skeleton (`4DA4C60`: count at skeleton `+0xC`, pointers at `+0x10 + 8*i`, each with its virtual `+0x10`
  given the animation component's frame at `+0x18`): an object poses a scratch skeleton of its own (at its `+0x60`: `4DA4D50` calls
  `4DA5670` with the frame and rebuilds the object transforms with `4DA4DB0`). The physics shape of a body and its cloth are among
  those objects, by the look of it; with `pose_copies` on they read the recording, off they read the stand-in's idle: the sinking of
  build 72. They ask of some bodies and not of others (none of person 5 in 3 s).
- **What `jcatch` showed in 73 and 74, read tick by tick (the tables of a body's bad moment):** the bones that go off are single
  ticks: ten ticks at 0, one tick with a bone turned 12 to 170 degrees or moved 0.14 to 5.6 m, then 0 again. The bones: 17, 40 to 46,
  50 to 72, 87 in bodies of 95 to 131 bones, 197, 404, 570 in big ones: by the skeleton's order the arms, the hands and the fingers
  (and in big bodies the face and the cloth). In the middle of the clip 20 to 38 % of the looks of some bodies were off. The root's
  own "off" in those lines is against the sample of the tick (a frame of motion in it), not an error.
- **The user's word on it (2026-12-24): the hands are not captured.** Right, and it is task 2: the hands and the face are laid over
  the base pose after the pose routine, where the mod captures; the recording has the base pose only, and a stand-in gets the
  engine's own layer for its hands, which jerks. The player's own layer agrees with what was recorded on him: smooth. The remedy is
  Redemption Editor's: take the final skeleton (after every layer) and write it last, over every layer.
- **The bone data of a skeleton (the image, `4DA4DB0`, `4DA4E20`):** the table at `arr + posed*0x60 + 0x30` has two halves of `posed`
  words: a bone's entry, and its parent's entry (`-1` for none); `4DA4DB0` rebuilds the object transforms through `4DA4E20` for every
  bone with an entry: object = parent's object * local (the local at the entry: turn at `+0`, place at `+0x10`, scale at `+0x20`). So
  the hierarchy can be read from it.
- **The last step before the drawing:** the job `0x48AB550` is a virtual method (a vtable at `.rdata` around `0x668B400`: `48AB470`,
  `48AB530`, `48AB550`, `48AB580`, `48AB5D0` ... beside it) that calls `0x55D45C0(+0x28, +0x30, the table at +0x48, the count at
  +0x50, the flag at +0x58)`. `0x55D45C0(dst, src, ...)`: reads planes of quaternions through `src[0..3]` (four bones at a time,
  0x20 bytes of each plane), transposes them, clamps to [-1, 1], negates and normalizes, and writes through `dst[0..3]`: a conversion
  from planes into what the drawing copies read. MinHook makes no trampoline for the job (it starts with `sub rsp,28h` and AVX at
  once: `MH_ERROR_UNSUPPORTED_FUNCTION` in 74); `0x55D45C0` starts with `sub rsp,0x288`, seven bytes: hooked in 75.
- **The first frame of a ragdoll, in the clip's numbers (person 8):** the place key at 37.473 s has the origin at 29.668 and the pose
  key of that time the root at -0.816; at 37.506 the origin is at 28.941 (on the ground) and the pose key still has the root at
  -0.816; at 37.538 the root is at -0.030. One key of the two that do not match. At the ragdoll's end (40.970) both change in one key.
  **Build 75:** where the origin jumps by a third of a metre up or down in a frame while the root of the pose stands still, the place
  key of that frame is left out at the capture (recorder.cpp), and `repairRebase` (clip.cpp) leaves such keys out as clips recorded
  before are loaded: the place goes on over two frames, with the pose.
- **Build 75 besides:** at a capture the frame against the skeleton it came from, as that stands at the tick (`pose::afterCapture`):
  said once for a person whose skeleton has bones other than the captured frame (`pose::Diff::off`: moved more than 5 cm or turned
  more than 20 degrees), and counted at the end of the recording. `jcatch` says which bones are off at a body's bad tick. `jconv`
  goes through `0x55D45C0` now, and the timeline of `jsync` has the conversions of its body: where the source and the destination
  of each lie against the frame its pose job last posed and its bones. Nothing of build 75 seen in game yet.

- **Seen in game by the user (2026-12-24, build 75, two sessions, four clips recorded): the jerks as before.** And:
  - the player at the 0th second of a clip sits a metre ahead of his seat, in the car's hood, for one frame (task 14);
  - **the player's foot pushes a stand-in lying on the ground under the ground, and he comes back when the foot leaves**; a stand-in
    knocked out by a blow was thrown 15 to 20 cm back in the middle of his fall and returned to where he was to be;
  - the game went down at the staging of the fourth clip of the first session (one recorded in that session: 29 of its people still
    here, 14 to make); the same clip in the second session: no crash.
- **The log of that staging (RockstarEditor.prev.log, 02:51:58):** "a frame of 82524 ms: the game stood still" (no stall: the time
  since the last show(), the editor showing no clip while a recording ran: the alarm is bounded to 30 s since build 76), then "pose
  slot 4 dressed: ...", then **"native 0xD91829BF21492ADE faulted (0xC0000005): not asked again"**: IS_PED_IN_WRITHE, the one
  native that faulted in task 9 too, in `inert()`; then "camera 516", and the log ends. larp's `crashes.log` has no report of it
  (the last is of 2026-12-23 23:31) and no `temp\*.crash.log` of that night exists. IS_PED_IN_WRITHE is not asked since build 76.
- **The new recordings, by the log:**
  - the ragdoll's first frame: the capture rule worked ("person 23: its origin jumped +0.42 m in a frame while its pose stood
    still: that place key left out"; 37: -0.73; 127: +0.48; 129: -0.82; 157: +0.77; 4: +0.80; 3: +0.83), and `repairRebase` at the
    load left out 1 key of the old clip of 00:22 and 11 of a clip recorded in the same session (the capture rule missed those);
  - "what the capture does not hold: of 28 people looked at, 0 had bones in the skeleton after the passes other than in the frame
    captured" (then 98, 235 and 290 people: 0 too). **The measure is blind to bones the frame gives no channel**: it compares
    bones with a recorded turn or place only.
  - read from the clips (`nocap.py` in the Temp folder): in bodies of 98 to 131 bones 27 to 48 bones are never captured in a whole
    clip, among them two chains of 10 to 11 bones (10 to 20 and 26 to 36 in a body of 131; 10 to 19 and 25 to 34 in one of 124):
    the fingers, by their place after the hands; in a body of 596 bones: 25, single ones. So the hands of a small stand-in are
    the engine's own.
- **`jcatch` in 75 (the bones off, named by index):** the chains 40 to 48, 54 to 66 and 74 to 96, in symmetric pairs 34 apart
  (40 with 74, 41 with 75, 42 with 76), turned 20 to 130 degrees with their places within a centimetre, on single ticks; at the
  start of a clip (0.00 s) whole chains, before the first write. `skel` (build 76) is to name them.
- **`jsync` once more (3 s, a walking body):** 80 ticks, 90 pose jobs, no asking. **The conversion `0x55D45C0` is refused by
  MinHook too** (`MH_ERROR_UNSUPPORTED_FUNCTION`: AVX after `sub rsp,0x288`): jconv has nothing to look at in this game.
- **Natives read in the image for collision (`tools\native_handler.py`):**
  - `SET_ENTITY_COLLISION` (`0xF6BAC47309907DF6`, handler `0x3C134D0`, core `0x3C27BA0`): for a ped (the type byte 3 here) it
    works on a table of 0x90-byte records at `51CCAF0(ped)`.
  - `SET_ENTITY_COMPLETELY_DISABLE_COLLISION` (`0xB7EC78A51FA7F137`, ped, a toggle, a flag; core `0x3C27B50`): the entity's
    virtual `+0x140(e, 0, 1, 0)` to disable and `+0x148(e, id, 1, 6)` to enable, and for a ped bit 21 (and 22) of the flags at
    `+0x234` of the component `0x4E63D10(id)`.
  - `SET_PED_CAN_RAGDOLL` (core `0x4BE1B40`: the component `0x50F21C0`, `0EC7D40(component, mode)`; the frame counter is the
    dword at `game+0xABBEEF40`). `SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT` (`0x16F545DA2066C11A`, core `0x4BE1BE0`): bit 2 of
    `+0x28` of the component `0x4EF6280(id)` set when the ped may not. `SET_RAGDOLL_BLOCKING_FLAGS`: the component `0x4F12500`.
  - `_INVERSE_KINEMATICS_SET_DISABLED_FOR_PED` (`0x0449C28DF1540E7D`, ped, a kind 0 to 5, a flag; core `0x3E93E80`) finds its
    component by `0x531DDB0` as the leg IK native does: so that lookup is the IK one, and what it gave on stand-ins in build 73
    is not explained. `HAS_ENTITY_COLLIDED_WITH_ANYTHING` (`0x38B06F0020E78AE1`).
  - Redemption Editor, `docs/research/peds-puppets.md`: "the puppet must stay an active physics body ..., but then the engine's
    physics pushes it off the recorded track. So the puppet ... collides with nothing else: its physics instance's include flags are
    restricted ..., so no pair with the map, peds, horses, vehicles or objects is ever formed."
- **The bone table of a skeleton:** `arr + posed*0x60 + 0x30` holds two halves of `posed` words: a bone's entry, then its parent's
  entry (`4DA4E20`: `movsx rcx, word [r15 + count*2]`); the object entries start at `arr + posed*0x60 + 0x30` less the table, at
  `arr + posed*0x30 + 0x30`.
- **Build 76:** `actor_no_contact` (on): `SET_ENTITY_COMPLETELY_DISABLE_COLLISION(h, on, false)` said both ways in `held()` and
  undone in `loose()`; `actor_no_impact` (on): `SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(h, false)` at the hold, undone in `loose()`.
  The dev commands `ocol 0|1`, `rpi 0|1`; `collide [seconds]`: HAS_ENTITY_COLLIDED_WITH_ANYTHING on every person on stage within
  40 m, a tick each; `skel [track]`: the bones of a body with their parents, the length of each rest place and the hash of each
  name. IS_PED_IN_WRITHE is not asked. Nothing of build 76 seen in game yet.

- **Seen in game by the user (2026-12-24, build 76): nothing changed.** The player's leg still "pushes" the woman under the ground;
  a man getting into a car was thrown off it for a frame and returned; and **after the editor the player fell through the ground**: the
  complete collision native's return does not give the player his ground back. `SET_ENTITY_COMPLETELY_DISABLE_COLLISION` is out since
  build 77: **not to be put on the player again as it was** (the restore in `loose()` is not enough).
- **`collide` (5 s twice): 28 of 1303 ticks found the player and person 33 colliding (at a seek, 23.88 to 23.91 s again and again),
  then 0 of 1128** with the complete native on. So no pair of a body with anything is formed, and the picture was the same: the
  "push under the leg" is not a collision.
- **What the "push under the leg" is (the clip of 02:45, person 33, `kick.py` in the Temp folder):** she sits still for 22.5 s; at
  23.71 s the player is 1.06 m from her and **the game drops her origin by 0.72 m in one frame** (29.668 to 28.944): the ragdoll
  begins as the kick lands. Between the place keys around it there are 66 ms, not 33: build 75 left that key out, so the place goes
  on over two frames and the body stands half-way down (0.36 m) for one frame: "sunk to the chest as the leg touches her" (the
  picture of build 76; with 72 the head alone was above ground: 0.73 m for one frame). At 24.34 s the origin jumps up again by 0.78
  (the ragdoll over: a gap of 67 ms too), at 29.80 down (36 ms, a consistent key), at 32.80 up (33 ms). The same in the other new
  clips: person 111 of 02:46 (52.01 down, 52.27 up), person 127 (53.84, 54.27, 54.91, 57.54), persons 2 and 3 of 02:51.
- **Build 77:** the place key of that frame is held where the body was (it goes on over the next frame, with the pose): at the
  capture (a person on foot whose origin did not go up or down in the fifth of a second before: a body thrown upward has its origin
  jump 0.4 to 0.9 m a frame with a pose that stands still, and builds 75 and 76 left keys out of persons 20 and 109 that way), and
  at the load: such a key held where the body was (`held`), and where 75 and 76 left one out (a gap of 66 ms with the pose still
  the old one a frame on and new at the end) a held key put in (`filled`). `rebase_sim.py` runs the rule over the clips: 1 held in
  the old one, 2, 5 and 3 filled in the new ones, nobody else.
- **A body is seated when the recording has it at its seat (build 77):** the picture of the man thrown off the car for a frame: he
  sat in the air beside the car, in the game's seated pose, while the recording still had him on his way from the door (the state
  is asked five times a second, the place moves for a second). `seat()` waits now until a quarter of a second ahead the recording
  has the body within 12 cm of where it is, unless the vehicle moves.
- **`skel` (person 33 of the clip of 02:51, a body of 920 bones):** the bones of the legs come first with their helpers, then the
  spine, the arms, the hands with their fingers. By the names the image itself keeps (their joaat is the hash in a bone's record:
  `names.joaat`): `SKEL_PELVIS` = `8133DE19` is bone 1 (the root, 0, above it), `SKEL_L_FOOT` = `3EC3BB37` bone 4, `SKEL_R_FOOT`
  = `AFCE3373` bone 40, `SKEL_L_HAND` = `A49BBD43` bone 117, `SKEL_R_HAND` = `B35ABA83` bone 342. So: 0 root, 1 pelvis, 2 to 4 the
  left thigh (0.11), calf (0.42), foot (0.42), 5 to 37 its helpers (toes: a bone with five children of 0.07 to 0.15; rolls and
  cloth of the leg), 38 to 74 the same on the right; 75 to 105 the trunk's helpers; 106 to 113 the spine (0.06 to 0.10 a bone),
  114 the left shoulder, 115 the upper arm (0.13), 116 the forearm (0.27), 117 the hand (0.26 from it), 118 to 163 its fingers and
  helpers; 339 to 342 the same on the right. **So the chains never captured in small bodies (10 to 20 and 26 to 36) are the
  helpers of the legs, led by simulation: the fingers are captured.** The note of build 75 ("the fingers, by their place after the
  hands") is void.
- **The catcher's measure had a fault in 75 and 76:** a bone with a turn and no recorded place gave 1e9 as the farthest, and every
  body was said off every tick (the dumps of 76 are full of "1000000000.000 off"). Mended in 77.
- **The off bones of small bodies (40 to 48, 54 to 66, 74 to 96) are not named yet:** the dump is of a big one. `skel` without a
  number takes the nearest stand-in on foot with at most 150 bones since 77.

- **Seen in game by the user (2026-12-24, build 77): the sitting woman is not sunk any more when kicked; the player stands on the ground
  after the editor.** Left: kicked at a run (she had got up), she went under the ground for a moment again; a man getting into a car did
  not jerk as he walked up and sat down, then "the entering seemed to speed up all at once" and he jerked until the car moved off;
  the man knocked out in the last clip jerked mid-fall but kept his place (the game's own, by the look of it).
- **The running kick (person 33 of the clip of 02:45, 29.805 s):** the same hole, with a body in motion. The pose key at 29.805 has the
  origin at 28.862 (0.80 m down) and the root still at -0.898 (the key before: -0.904: three centimetres apart, the woman bending
  forward as the kick lands); at 29.837 the root is at 0.007. The rule of 77 asked for the root to stand still within a centimetre,
  and let it be. **The rule of 78:** the origin jumps by 0.3 to 1.2 m in one frame, the jump is the body's own (the key before has
  none), and the root of the pose jumps by 0.3 m or more in the key after it: the place is held for that key. `rebase_sim2.py` over the
  clips: 1 held in the old one; 2 filled and 1 held (29.805) in 02:45; 5 filled in 02:46; 2 filled and 1 held in 02:51; the people
  thrown upward (20, 109) and the keys where place and pose change together are left alone.
- **The log of the seating (clip of 02:51): "person 1: put into seat -1 of vehicle 16" eleven times between 14.70 and 15.16 s** — the
  clip's time goes to and fro between them: the user sought about the moment, and each seek seats the body anew; not a loop in one
  play. No brain was stopped ("its own brain was" never said). The jerk while the car stood is not explained by the log: the catcher
  looks away from a body seated by the game.
- **`skel` on a small body (person 8, 108 bones, 74 of the body's own group):** the same names as in a big one, fewer helpers. The
  hashes meet the big body's: `41` = `FB61FBB5` (the shoulder), `42` = `3363E579` (the upper arm), `43` = `2396AAA9` (the forearm),
  `45` = `A49BBD43` = `SKEL_L_HAND`; on the right `62` = `B13045DC`, `63` = `0295D8F8`, `64` = `6AEA7A88`, `66` = `B35ABA83` =
  `SKEL_R_HAND`. So the chains that go off (40 to 48, 54 to 66) are the arms, and 74 and up are the stand-in's garments. A bone of
  an arm turned with the hand not moved is what an aim of the arm leaves (the shoulder and the elbow turn, the hand stays). The
  parent read from the second half of the table is not right on this body (the bones of the legs all show none): the half begins at
  the bone count (`+0x1D4`), not at the posed count (`+0x1D8`), or the small body's table is laid out otherwise; not gone into.
- **Build 78:** `repairRebase` by the rule above; a body is seated when the recording has it stopped at its seat (within 12 cm a
  quarter of a second ahead and a sixth behind, a moving vehicle except); a vehicle with somebody seated by the game is placed by
  the game's own command (`ENTITY_COORDS_NO_OFFSET`) be its step ever so small, and not set anew by the matrix setter while it stands
  still. For the arms the test is `acat 0` (the expressions of a body on stage let by no category: springs, fits, aims, hair, cloth
  and face all off): if the arms stop then, one of the expressions is it. Nothing of build 78 seen in game yet.

- **Seen in game by the user (2026-12-24, build 78): the sinking after a kick is gone for good; `acat 0` changed nothing in the
  arms; the entering of a car still ends "as if in one frame" and the body still jerks until the car moves. And the word that
  matters: the arms of stand-ins are "always in one pose, like a doll's ... frozen at the start of the recording, one hand as if
  with a phone, the other idle; once in the car every animation of the arms works"; the player's arms are right.**
- **The arms in the recording move** (`arms.py` over the clip of 03:55: shoulder, forearm and hand of the stand-ins turn 40 to
  120 degrees over it; the player's 50 to 86): the capture holds them. The player's slots are "dressed" (his garments take the
  recording's); a stand-in's are not.
- **The stand-ins' garments were never paired in another run of the game:** 170 stand-ins in the log of 2026-12-24, "N of its
  garments have no counterpart" for every one, with N all of them; among them bodies with every size the same as the recording's
  (`[98 10]`, `[145 156]`, `[228 48 7 6 1]`, `[560 69 51 43 32 24 22 16 13 5]` against `[... 13 9 5]`). The cause is
  `mapGroups`: a stand-in the mod did not dress is paired by the addresses of its garments' bone data and by nothing else, and
  addresses are another run's. So a big body's sleeves, jacket and hair (groups of 69, 51, 43 ... bones) stood as the model rests
  while the body moved inside: the arms "like a doll's".
- **Build 79:** clips of version 11 keep the hash of every bone's name per layout (`Layout::hashes`: read once a layout at the
  capture, `boneRecord + 0x1C`); a slot keeps the names of its skeleton's bones (`Slot::names`, made in `mapSkeleton`);
  `mapGroups(..., names)`: a stand-in's garment is paired with a recorded one whose bones are named as its and as many, wherever it
  comes in the look; a clip without names pairs the garments that line up by size one after another from the first (nothing after
  the first that differs). The self test holds the three cases. `tools\clipinfo.py` reads version 11.
- **Dressing a stand-in as recorded by the pieces' keys (task 8, part two), as ViceHook does it (`vicehook-peddress.cpp`,
  `vicehook-patterns.cpp`):** the ped's look object is the function of `S_PED_APPEARANCE` (ViceHook's "metaped") by the id at
  `+0x9C`; in it a count at `+0x160` and, from `+0x168`, pointers to blocks of three entries of `0x28` bytes: the piece's definition
  at `+0` (its item at `+0x50`, its category at `+0x54`), a record at `+8`. A piece's key is 12 bytes that start with the item and end
  in `0xFF`: in the record's first `0x20` bytes, or built by the game's key builder (`"item_key"`: `void(key, item, gender, pack)`,
  gender 1 when the model's `+0x264` is neither 0 nor `0xF6A70676`) with byte 10 = `0x0F`. To put a piece on a ped: the asset
  asked for (`"asset_request"`: `void*(out[12], key[12], 0, pos[4], none, none)`) until `"asset_resident"` says it is there, then
  `APPLY_ITEM_TO_PED(ped, key as two cells, 1)`; a piece comes off by `"metaped_remove_item"` (the id, the item, 0) or by categories
  (`"metaped_remove"`). There are no component-variation natives in this build.
- **The seat:** a body is seated a third of a second after the recording has it stopped at its seat (78: a sixth); the game's seat
  takes it at once, which is the end of the entering "in one frame". The jerks of a body seated by the game in a car that stands are
  not explained by the log; `jsync <seconds> <track>` takes a seated body by its track now, and its tick line says where the
  recording has the body, where it is, and whether it is seated and in a vehicle.

- **Seen in game by the user (2026-12-24, build 79; clips of 04:16, a fight by a food truck, and 05:01):** the arms of stand-ins move;
  what does not is the **palms: fingers and wrists do not bend, "like a doll's"**; one of the two fighters had his fists clenched.
  Clothes: "the very clothes the NPCs wore were recorded, and after a restart neither they nor the NPCs change" (by the log of 05:01
  every stand-in of the session is dressed as recorded, and every garment paired by its bones' names). A hand sticks out of the
  ground for a frame as a man is knocked down; the man in grey "flew up for a split second" (sitting, on all fours, sitting).
- **The hands, by the names in a clip of version 11 (`hands80.py`, `clipread.py` in the Temp folder).** Bone names are RDR2's:
  `SKEL_L_Hand` A49BBD43, `SKEL_R_Hand` B35ABA83, `SKEL_L_Finger00`..`43` (three or four segments a finger), `IK_*_Hand`
  (B14F571A / 04666F78), `PH_*_Hand` (3331F5D7 / 81D2D8BE), `MH_*_Wrist` (4298FC21 / 3D614003), `SKEL_Neck1` 5F057D66.
  - A small body (90 to 145 bones: most of the street) has **one bone of the fingers a hand** (`SKEL_L_Finger00` at 51 of 98) and its
    helpers (L: hand 45, ? 46, IK 47, ? 48–49, PH 50, Finger00 51, ? 52–56, Neck1 57; R the same from 66), and **the frame has no
    channel for them in any key**: in every small track "finger bones N, ever a turn 0". Their IK/PH bones have a channel in some keys.
  - A big body (560 bones: the player and the models E6903E92ED64AC62, 1F17FBDC7D53DFC8, 59D92C7037B22B6B, 30847711CF65FEC7,
    A408011B02B9EB48, ...) has every finger (`SKEL_L_Hand` 119, fingers 120–154 with two unnamed bones after each three, `IK_L_Hand`
    155, `PH_L_Hand` 163, `MH_L_Wrist` 181, `SKEL_Neck1` 216; R from 327, +208) and a channel for each in every key: the player's
    fingers turn 10 to 69 degrees over a clip, the fighters' 2 to 77.
  - So the stand-in of a small body gets its fingers as the model rests, and a big body's stand-in gets the recorded ones (the fists).
- **What the pose routine does (`physics_144da5740.c`):** per bone with an entry in the table it fetches the local turn, place and
  scale (`4DA5A80`: from the frame's channels, the bone's record where a lane is "unset") and writes both the local entry and the
  object one (parent's object * the local), parents first. `4DA4DB0(skeleton)` rebuilds every object entry out of the local ones
  (`4DA4E20` a bone: the entry's local, the parent by the table's second half), and is what `4DA4D50` calls after the pose routine:
  it is safe to call right after the routine, on the job's thread (its bytes: `56 57 48 83 EC 28 8B 81 D4 01 00 00 85 C0 7E 4A`;
  `S_POSE_OBJECTS`). 18 callers, among them the LOD setter `6F6AD0`.
- **The hole of the capture, once more (the clip of 04:16, person 5, the green sleeve; `fight80.py`, `flick80.py`).** Two keys, one
  frame each: 21.234 s, the ragdoll's first frame — the origin goes from 29.596 to 28.807 while the pose key still has the standing
  animation's root (-0.72 under the origin): the root in the world at 28.08 against 28.94 before and 28.81 after, the body 0.72 m
  under the ground; the rule of 77 to 79 wanted the root to stand still within a centimetre and it moved seven (the man bent as the
  blow landed). 21.934 s, in the ragdoll: one key holds the standing pose's root (-0.86) under the origin that stayed on the ground:
  27.89 against 28.73 on both sides. (Person 8 of that clip, ragdoll 17.80 to 18.87, is whole: its origin goes down gradually and the
  ragdoll's pose moves in every key; at the end origin and root change in one key.)
- **The rule of build 80 (`pose::holeKey`):** a key whose root in the world (the origin's place with the root bone's place turned by
  the origin's turn) is 0.3 m or more lower than in both the keys next to it. Where the origin jumped at that key the place is held
  where the body was; where it did not the pose key is the intruder and is taken out (`Track::erase`). `rebase_sim3.py` over the
  eight clips (about 380 people): seven keys and nothing else — 00.22 person 8 (37.506), 02.45 person 33 (29.805), 02.46 person 127
  (54.942), 02.51 person 3 (28.134), 04.16 person 5 (21.234 held, 21.934 dropped), 05.01 person 41 (28.488). At the capture it is
  seen a key late (when the key after it is there); at the load (`repairRebase`) it runs before the rule of 78, which stays for the
  gaps builds 75 and 76 left. The self test holds a clip with one hole of each kind.
- **People on a hoist sink (the clip of 04:16: persons 18, 30–32, 44, 50, one model 50781DF9655BC276, 124 bones; z from 32 to 54 m
  in pauses and rises).** The catcher: "the entity 0.5 to 2.2 m from where the mod put it the tick before (+0.00 +0.00 -N)", N
  growing while the clip stands on pause (-0.16, -0.97, -1.33, -1.48, -1.55): the engine lowers them every tick and the mod puts
  them back. Not explained.
- **Build 80:** the rule of the root at the capture and at the load; the measure of the bones of the hands at every capture of a
  recording (`handLook` in pose.cpp: the bones from `SKEL_x_Hand` to `SKEL_Neck1`, as many on the right; the entry's turn against
  the bone record's rest and against the capture before; the channel none / shared / the marker; said for each person and in all at
  the end of a recording); the test `hands 1` (off): those bones taken from the skeleton's entry as it stands when the routine is
  called (a frame late) or from a later evaluation of the same skeleton in that frame (`handFill`), and on playback written into the
  entries after the pose routine where no channel reaches them (`postHands`, then the engine's `4DA4DB0`); `jsync` writes its tick
  line for a body seated by the game too. Nothing of build 80 seen in game yet.

- **Seen in game by the user (2026-12-24, build 80; the clips of 05:01 and 04:16, both of earlier sessions):** the hand under the
  ground is gone and the man who "flew up" does not. Stand-ins come "in random clothes, even a random skin colour", a watch floats
  (task 8: by the log "0 to be dressed as recorded, 38 without their clothes kept": the mod never dressed a stand-in of another
  session; it showed now because both clips were recorded before). Cars that arrived from afar "slide like in Photoshop". A deputy
  (person 41 of 05:01) got out of his car "without any animation", held a pistol he never drew, and "lay and jerked"; without the
  pistol he lay still (the user proved the dependency).
- **The weapon in the hand.** `handKey` (recorder.cpp) asked GET_CURRENT_PED_WEAPON, whose core (`0x213CCD0(ref, u32* out, slot, bool)`)
  names the weapon of a slot whether it is drawn or not: a deputy's pistol on his belt was put into the stand-in's hand, and the
  game's own armed behaviour then fought the mod's placing of the lying body (the catcher, 26.6 to 27.8 s: "the entity 0.82 m from
  where the mod put it the tick before (-0.31 +0.37 +0.67)"). `_IS_PED_CURRENT_WEAPON_HOLSTERED` (`0x272EFAD142263DCA`, handler
  `0x4A89310`) is a plain getter: `record = 0x4F3A1D0(id at +0x9C)`, `weapon = 0x50975B0(record + 0x1410, 0)`, `byte +0x11C8 & 8`.
  `_GET_PED_CURRENT_HELD_WEAPON` (`0x213C790`): `*(component + 0x90)->+0x28`. **Build 81:** a holstered weapon is not put into a
  stand-in's hand (the hand key is 0 then); the count is said at the end of a recording.
- **A flash of the root (person 41, 28.354 to 28.522 s; `flash_sim.py`).** Five keys in which only bone 0 differs: turned 159 degrees
  (w 0.97 to 0.04) and moved 0.91 m, the other 549 bones as the body lay; the origin back at its standing height (28.493), the hole
  key at 28.488 among them; after the run the root's place is back (within 0.11 m) while its turn stays. The frame of those keys held
  the standing animation's root over the lying limbs: the body stood up on its root for a fifth of a second and lay back.
  **Build 81 (`repairFlash`, clip.cpp, at the load):** a run where the root alone turns 120 degrees or more and moves 0.3 m or more
  from the key before it, 0.3 s at the most, the other bones (the first 220) as they were, and the root's place back within 0.15 m
  after it: its pose keys are left out, its place keys held where the body was. Over eight clips: one run (this). Root flips that
  last longer are left (persons 66 and 67 of 00.22 at 43.4 s, 137 and 138 of 02.46, person 40 of 02.51: 0.4 to 1.0 s: not looked into).
- **`jsync 10 7` with build 80 (the clip of 04.16, person 7; 284 ticks, 193 of them seated).** On foot to the car: 0.00 to 0.07 m behind
  the recording (one tick). From 8.0 s the recording's origin goes down (29.50 to 29.04 at 8.54 s: he sits in) and the body stays at
  29.27: **the engine will not have a stand-in on foot lower than its standing height** (put lower every tick, back up every frame);
  seated by the game at 8.54 s (0.23 m at once). Seated while the car stands: within 1.1 cm. As the car drives: the seated body 0.05
  to 0.74 m behind the recording, 0.49 m when the clip is paused again (not a lag then: an offset). Whether it is the car (placed by
  ENTITY_COORDS_NO_OFFSET) or the seat is not known: build 81's jsync writes a line for the car too.
- **The getting out (person 41 of 05:01 against vehicle 36, in the car's frame):** the seat at (-0.44, 0.05, 0.27); from 13.6 s the
  recorded origin leaves it, 0.8 m by 14.7 s, the root rising from 0.33 below the origin to it; the state keys say "in vehicle" until
  14.09 and "walk" from 14.72. The mod kept the body in the game's seat until the state changed, then set it beside the car.
  **Build 81:** the place where the recording had the body in its car as it was seated is kept (`Actor::seatLocal`); when the recording
  has it 0.35 m or more from there, the body is taken out of the seat and posed by the recording (said once a state key).
- **The wheels of a car that came from afar (the clip of 05:01):** the skeleton of a car holds its wheels (vehicle 36: 362 + 4 + 33 +
  9 + 9 + 3 bones); pose keys: 23 to 27 a second near the player (vehicles 21, 23, 49, 55), 10 (35), 4.5 (26), 3 (27), and 0.7 to 3
  for those parked far off; the largest gaps 0.56 to 3.8 s. A car is animated by the engine seldom while it is 20 m and more from
  the player, so its wheels are still in the recording. Not begun.
- **Build 94 (T7): a recorded vehicle pose covers the wheel component.** Vice Editor does not give vehicles a pose slot at all
  (`ve/replay.cpp`, `activate`: only `a.kind != EntityKind::Vehicle` is driven); it places the car and writes the wheel component.
  Our playback used to replay every vehicle's recorded skeleton too, so a car the engine evaluated seldom kept stale wheel bones
  over the component's angle. While the component write succeeds, the vehicle's recorded pose is now left to the engine; if the
  component cannot be written, the old pose replay returns as the fallback.
- **Build 81 besides:** nothing else; the hands were not measured yet (no recording was made in the session of build 80).

- **Build 82: what a person wears, piece by piece, in the clip (format 12).** As ViceHook's `pedWornKeys` (MIT). The look object by the
  id at +0x9C is ViceHook's "metaped", `game+0xFE83B0` (`S_METAPED`: `mov eax, ecx; and eax, 0x3E0000; cmp eax, 0x60000; ...`; the
  mod's `S_PED_APPEARANCE` `0x50A16E0` and `S_ANIM_COMPONENT` `0x4FA1860` begin with the same bytes and are other functions of the
  same shape); in it a count of pieces at +0x160 and, from +0x168, blocks of three entries of 0x28 bytes; an entry's first qword is
  the piece's definition (+0x50 its item, +0x54 its category), at +8 a record. A piece's key is 12 bytes beginning with the item and
  ending in 0xFF: in the record's first 0x20 bytes, or made by the game's key builder (`S_ITEM_KEY` `0x1A67930`: `void(key[12],
  item, gender, pack)`, gender 1 when the model's (`ped + 0x20`) +0x264 is neither 0 nor 0xF6A70676; byte 10 = 0x0F as the game's
  equip asks). `look::worn(ped, out)` reads them under a guard; the recorder asks once a person within the radius, whatever the
  config says (`Live::wornAsked`), and the clip keeps `Track::worn` (a key and a category a piece; pieces without a key are not kept
  and are counted). `look::byKeys` (the test `okeys`, `[playback] outfit_keys`, off): the stand-in's own pieces of the categories the
  recording has are taken off by the game (`S_METAPED_REMOVE` `0x27AB720`: `void(ped, {u32* categories, u32 count, u32 pad}*, 0,
  0x1D)`), then each recorded piece it does not wear yet: `S_ASSET_RESIDENT` `0x19E4DD0` (`bool(key[12])`), else `S_ASSET_REQUEST`
  `0x7A0E80` (`void*(out[12], key[12], 0, pos[4], none, none)`, asked once a second) until it is there, then
  `APPLY_ITEM_TO_PED(ped, key in two cells, 1)`; one piece a tenth of a second; given up after twelve seconds. (Not used:
  `S_METAPED_REMOVE_ITEM` `0x19E50C0`, a piece by its item.) Every site's first 16 bytes are as in ViceHook's patterns of this build.
  `tools\\clipinfo.py` reads format 12; nothing of build 82 seen in game yet.
- **A fault of the self test, found on the way (build 82).** From 06:05 on `selftest.exe` died at once when started from the shell
  (0xC0000005 in `SystemTimeToFileTime`, an address ending in ...FFEC) and passed when started through cmd or under AddressSanitizer.
  Found with `dbg.exe` (a smallest debugger in the Temp folder: the debug API, the exception's place, the return addresses on the
  stack) and the linker's map (`LINK=/MAP:... /DEBUG`): `listClips()`'s sort. The clips the self test saves have no date (`made` is
  all zeros), `SystemTimeToFileTime` fails on them and leaves its result as it stood on the stack; the comparator compared that, in
  no order, and the insertion sort of the STL, which goes back unguarded while the comparator says "before", ran back before the
  first element. Old, from the first list; it showed now because the self test's clips stay in the folder until it ends and the
  garbage on the stack changed with the shell's environment. Mended: a date that is no date is one and the same. The self test keeps
  its clips with `KEEP_SELFTEST_CLIP=1`.
- **AddressSanitizer on the self test:** `CL=/fsanitize=address cmake --build build --config Release --target selftest --clean-first`
  with MSYS' path conversion off (`MSYS_NO_PATHCONV=1`), then the exe with the MSVC `bin\\Hostx64\\x64` in the PATH (it wants
  `clang_rt.asan_dynamic-x86_64.dll`). It found nothing here (the fault is a comparison of what was never written, and its own
  stack is other).

- **Seen in game by the user (2026-12-24, build 82; the clips of 11:38 and 11:53):** "nothing changed": a body lying on a kerb is
  "thrown up out of lying for split seconds, and its turn changes" (task 18); `okeys 1` "breaks NPCs: they spawn naked"; `hands 1`
  "no reaction" (typed after the recordings, in the editor: the test of 82 took only at a recording); clothes are kept in the
  session of the recording only.
- **The hands measured (build 82, the log of the clips of 11:38):** the bones of the hands the frame has no channel for are, in the
  small bodies, posed in the skeleton and move: person 4 "8 a key: other than the model rests 8 (up to 45 degrees), moved since the
  key before 20"; person 5 "7 a key: 12 (39 degrees), moved 28"; person 93 "30 a key: 238 (56 degrees), moved 455"; person 97 "19 a
  key: 48 (121 degrees), moved 92". Their channel in the frame is the "unset" marker (832, 754, 21093 looks), none `0x8000`. The
  player's 38 such bones (helpers of his hands) are at rest and still. So the engine poses them after the capture's point: they can
  be taken from the skeleton. **Build 83:** taken at every recording (`handTake`: the entry's turn as it stands when the routine is
  called; `Slot::taken`, a bit a bone, kept with the layout: `Layout::taken`, format 13); at playback a bone so marked is written
  only with `hands` (by its channel, or into the entries after the routine where it has none): the command can be given while a clip
  is looked at. `tools\\clipinfo.py` reads format 13.
- **`okeys 1` as it went (build 82, the clip of 11:38 seen from another session).** The pieces a person wears: a body of 90 to 145
  bones has 2 to 6 (categories AC82AD6B and 1D257212 mostly: the look is its model's), a body of 560 bones 16 to 55. The mechanism
  works for the latter: "person 42: 16 pieces put on, 0 refused, 4 asks (3.96 s)", "person 45: 36 pieces put on (5.48 s)". It went
  wrong so: (1) the clearing of whole categories was followed in the same pass by the reading of what the stand-in wears, which still
  listed the pieces just cleared: "person 14: dressed: 0 pieces put on, 2 categories cleared" (it was left without them); (2) for nine
  bodies of two pieces "94 pieces put on" in twelve seconds: the native took the piece every time and the body never wore it (why is
  not known: they were stripped and stayed so). **Build 83 (`byKeys`):** nothing is cleared; a stand-in's own piece the recording has
  not is taken off by its item (`S_METAPED_REMOVE_ITEM` `0x19E50C0`: `void(entity id, item, 0)`), one at a time, a quarter of a
  second between, and one asked off three times and still worn is left; a recording of fewer than eight pieces is not touched (the
  stand-in is as its model has it); a piece the native was asked for five times and that is not worn is left; forty seconds.
- **The bodies thrown up out of lying (task 18; `lying.py`, `around.py`, `timeline.py` in the Temp folder).** Person 1 of the clip of
  11:53 from 20.666 s: the origin at 28.893 with the root at it (lying) until 20.592, then the origin at 29.668 with the root 0.82 m
  under it, turned 117 degrees, and the limbs those of the last lying key to the degree and the centimetre, for seventeen seconds
  (the state says "idle" from 20.8). Person 2 of the clip of 11:38 from 20.068 s the same (96 degrees, 376 keys). The ragdoll is
  over, the body lies still, and the engine, not posing it, keeps the limbs of the ragdoll in the frame while it sets the body up as
  one that stands. **Build 83 (`repairStale`, clip.cpp, at the load):** a run after a lying key in which the root is 0.4 m or more
  under the origin, the origin rose 0.3 m or more, and the first 200 bones are as they lay (3 degrees, 3 cm): its pose keys are left
  out, its place keys held where the body lay. In the clips: 11.53 two runs (445 keys), 11.38 one (376), 02.45 one (49), 00.22 one
  (44). A body that gets up at once with other limbs (person 5 of 11:53 at 38.287 s: the limbs 173 degrees other in one key, the
  origin up 0.8 m) is left as recorded.
- **The seating by the recording (`jsync 10 4`, the clip of 11:38, person 4 in seat 0 of vehicle 22):** with the car standing the
  car is where the recording has it (0.00 m) and the body within 1.1 cm for seconds; "person 4: the recording has it away from its
  seat in vehicle 22 at 50.40 s: on foot again, posed by the recording" (build 81's rule at work).
- **What they held (build 81's rule, the recording of 11:38):** 228 looks found a weapon in its holster: not put into a stand-in's hand.

## Build 84 (2026-12-25): the moments the engine left a body without its animation; the seat waits for the limbs; the assets of the pieces asked for at once

- **The logs of the three sessions of build 83 (0033, 0039, the current one; summed up by the helper, `junior84_logs.txt` in the Temp folder).**
  - `jcatch`: the entity is where the mod put it and the skeleton equals the recording in every tick it looked at, person 2 through the
    getting into the car too (6.8 to 8.3 s of 11:53). The only body far off its recording was person 4 (bone 534, 1.22 m, 168 degrees,
    for five ticks after a rewind: a bone a simulation drives, as in build 73; not a jerk).
  - `rate`: in every window of five seconds 141 to 146 ticks of the mod on 150 to 151 game frames: **4 to 9 per cent of the frames have
    no tick** (none of the three natives the tick hangs on is called in them). In such a frame the clip time does not go on, in the next
    it makes two steps. A small unevenness over everything, which the player has not. Not mended: it wants a call of the mod's own every
    frame.
  - `okeys 1` in the session of 00:40 (the clip of 00:36, recorded in the session before): of 20 people one was dressed by the keys
    (person 1, 22 pieces: "16 pieces put on, 16 asks for an asset, 15 of its own pieces taken off", 19.77 s); the other 19 have 1 to 7
    pieces in the recording and are left as their model has them (the rule of 83: fewer than eight). The asks went one after another:
    a piece's asset was waited for before the next was asked for.
- **The lying bodies thrown (task 18): a second cause in the recording.** Person 1 of 11:53 lies from 16.5 s on (the origin on the
  ground, the root at it). From 18.290 to 19.790 s (45 keys) the frame has a turn of its own for 235 to 297 bones only, against 722
  before and 643 after: **487 bones are "unset"** (the marker) for that while and valued again at once (the helpers of the legs and the
  arms, the fingers, the springs), while the main bones go on being written (the ragdoll at rest). The camera left the body just then (1.9 m
  at 18.2 s, 7.4 m at 19.2 s, 12.3 m at 19.8 s): out of the picture for its animation, as Redemption Editor's `peds-puppets.md` says of
  a ped off screen ("its rows stay unwritten, and the finalizer takes the bind pose"). Played as it stands, the stand-in shows 487 bones
  at rest for a second and a half and snaps back: "the lying bodies are thrown, now in other directions" (the user, build 83). Two
  channels of the run go the other way: the bones 154 and 379 (right after `IK_L_Hand` 153 and `IK_R_Hand` 378) are written 1.67 m from
  where they were, turned 180 degrees, from two keys before the run, and are back at their old value to the bit after it.
  A sim of the rule over the clips (`quiet84b.py`): such runs are in every clip, a second or two long, 300 to 800 channels each: person 1
  of 11:53 twice (11.19 to 12.16 s, idle, 808 channels; 18.29 to 19.79, 819), person 1 of 00:36 (19.17 to 20.03, 678), person 2 of 11.38
  (11.01 to 12.30, 699), persons 75 and 79 of 11.38 (dead and ragdoll, 978 and more); person 5 of 11.53 walking 5.8 m from the camera
  (32.44 to 33.15 s: 589 bones with a turn to 346 and back, 478 channels).
- **`repairQuiet` (clip.cpp, at the load, after the three others).** A run of keys of one layout, three seconds at the most, in which a
  quarter or more of the turns are missing against the most within four seconds each way, the keys about the run whole (or the run ends
  in a gap of erased keys, or with the track: then the limbs stand as they were before). A channel "unset" through a stretch of the run
  and valued on both sides goes across from its value before to its value after (nlerp and lerp, written key by key: `Track::rekey`
  builds the key anew); a channel valued through the run that leaves its value of before (0.5 m or 120 degrees; the leaving is looked
  for three keys back) and is back at it after stands where it was. Over the clips, by the load: 11.53 five runs (2553 channels), 00.36
  four (729), 11.38 fifteen (4827) and six (264), 05.01 three (179). `Track::owned(k)` counts the bones with a turn of their own: a
  value kept in the key **or the reference pose's** (the first count, of the kept only, took the keys after a ragdoll for quiet: a
  lying body's turns are the reference's, not written out).
- **The seat (task 1).** The state is asked for five times a second; the recording has the last of the entering after the key that says
  "in a vehicle": person 2 of 11.53 was seated at 8.43 s while its limbs still turned 13 to 43 degrees a key until 8.66. Build 84: with
  the car standing the body waits while a bone turns more than ten degrees in a quarter of a second (the pose sampled at t and at
  t + 0.25), a second after the state key at the most; said once a state key ("the recording still has its limbs moving: the seat
  waits"). A moving car takes it at once, as before.
- **`okeys`: the assets of all the pieces asked for at once** (`look.cpp`, `Keys::askedAt`, `pieceTries`), while the stand-in's own
  pieces come off; each is asked for again a second on until the game has it; then the pieces are put on one a tenth of a second, as
  before; each piece's five tries kept by themselves (before, the tries were those of the piece waited for, and a piece left was asked
  again on the next call).
- **The self test grows by two clips** ("selftest quiet": a run in the middle, and a channel away and back; "selftest quiet end": a run
  that ends with the track). Two faults of index in the first `repairQuiet` were found by it and by AddressSanitizer (the key before
  the run read out of `pre`; the list of changes one key short): **after a change of the load, run the self test under AddressSanitizer
  with the real clips copied into `build/Release/RockstarEditor/Clips`** (it loads whatever lies there: five clips, 17 s, clean).
- **The reader in the Temp folder** reads format 13 now (`clipread.py`: a bitmap a layout of the bones taken from the skeleton). New
  there: `quiet84.py` (quiet runs in the ragdolls), `quiet84b.py` (the rule of the load over whole clips), `lying84.py` (three keys of
  one person against a start pose), `fling84.py` (bones that jump in one key), `bonenames84.py` (names of bones by candidates hashed
  with joaat). Bone indexes of a big body (person 1 of 11:53, layout 1, 918 bones): 0 `SKEL_ROOT`, 1 `SKEL_Pelvis`, 2 to 7 the left leg,
  10 `IK_L_Foot`, 19 `PH_L_Foot`, 38 to 43 the right leg, 46 `IK_R_Foot`, 55 `PH_R_Foot`, 106 to 111 the spine, 114 to 117 the left arm,
  118 to 148 the left fingers, 153 `IK_L_Hand`, 161 `PH_L_Hand`, 218 `SKEL_Neck1`, 339 to 342 the right arm, 378 `IK_R_Hand`. The Vice
  Viewer list has no bone names.
- **Not found by the logs:** what jerks through the getting into the car while the body is on foot (the skeleton is the recording at
  every tick looked at; the vehicle stands still to 7.86 s and is set anew each tick until the seating: the matrix setter on a standing
  car made a seated body jerk once (build 70), whether it tells on one on foot is not measured).
- **The helper's first task (2026-12-25): a summary of the three logs in nine questions, into `junior84_logs.txt` (1332 lines, the
  file written some fifteen to twenty minutes after the start).** Right in what I checked against the logs (the sections of the last
  session), in the format asked for; the table of the dressing (question 4) is mechanical (a person "as its model has it" is counted
  with 0.00 s), so its numbers are to be read, not taken. Good for: such extractions, with the questions numbered and the format given.

## Build 85 (2026-12-25): the pose of one key at the getting up; eight tickers and the count of the frames without a tick; the turn of a body in jsync

- **Seen in game with build 84 (the user, 2026-12-25, the session of 02:01):** people still jerk at falls, "in the clip with two people
  (00:36) less, it seems". The log of the session (summed up by the helper, `Temp/opencode/junior/log84_0201.txt`): 11:53 loaded with
  HOLES 2, STALE 2 (445), QUIET 5 (2553); 00:36 with HOLES 4, QUIET 4 (729). The seat: "person 2: the recording still has its limbs
  moving at 8.44 s: the seat waits", then "put into seat -1 of vehicle 21 at 9.04 s": the limbs did not quiet down in 0.6 s, and the limit
  seated it. `okeys 1` with the editor closed and opened again (no new start of the game): "person 1: dressed as recorded, piece by piece
  (5.50 s after it was made): 16 pieces put on, 16 asks for an asset, 13 of its own pieces taken off" (19.77 s before). `jcatch` found no
  body far from its recording at the falls of persons 1, 4 and 5 (their skeletons are the recording at the tick, as before).
- **The ends of the ragdolls in the recordings (`fallend84.py`, `spikes84.py`, `bumpflash_sim.py`).** At the end of every ragdoll the
  origin is raised a frame before the pose follows: the root 0.4 to 0.9 m in the air for one key (00:36 three times: 0.74, 0.40, 0.48 m;
  11:53 once, 0.82; 11.38 twice, 0.77 and 0.89). **These are held by the second branch of `repairRebase` since build 80** ("the place a
  frame ahead of the pose"): a sim of its rule over the raw clips holds six of the seven; the seventh (person 5 of 11:53 at 37.255 s) is a
  body truly thrown up 0.3 m for four keys. So it is not what jerks now. A rule for it was written and taken out the same hour: a sim of a
  new rule on a raw clip is to be read against the repairs the load already makes.
- **A pose of one key that does not belong** (`repairFlashKey`, clip.cpp, at the load, about the ragdolls): in 00:36, person 1, 19.300 s,
  the first key of the getting up has the arms as of one standing between two keys of the lying arms (82 degrees out and as much back in
  66 ms); the keys next to it agree. A bone turned 40 degrees or more since the key before, 80 percent of it or more back in the key
  after, the keys next to it within 40 percent (and the same of a place moved 0.15 m), is given the middle between its neighbours. In the
  clips: 00:36 one key (two bones), 11:53 one key (three bones). The self test grows by "selftest flash key".
- **The turn of a lying body was never measured.** In a ragdoll the entity's matrix is tilted: its up vector 13 degrees from the vertical
  in 00:36 (18.5 to 19.0 s), 41 in 11:53 (person 1, 20.5 s), 18 in person 5 (38.0 s). `jcatch` and `jsync` compare places only. Whether
  the engine lets a stand-in on foot keep a tilt is not known; if it does not, a lying stand-in is drawn turned by the tilt, and a body
  in a fall turns with it. **Build 85: jsync's tick line prints the up vector of the recording's matrix and of the body's as the engine left
  it** ("the up of the recording ... of the body ..."). `jsync 10 1` in 00:36 from 17.5 s tells it.
- **The frames without a tick (4 to 9 of 150 in three sessions).** The tick hung on three natives (PLAYER_PED_ID, GET_GAME_TIMER,
  GET_FRAME_TIME); in 27 frames of 141 GET_GAME_TIMER came first, and in some none of the three was called all frame. **Build 85: eight
  tickers** (+ GET_FRAME_COUNT, GET_PLAYER_PED, IS_PLAYER_PLAYING, DOES_ENTITY_EXIST; the mod's own calls of them go to the originals), and
  the rate line counts what began the frames and **the frames without a tick** (how many, in how many runs, the longest run), the ticks
  that came 45 ms or more after the one before, and what a tick costs. Only while the editor is open or a recording goes on. If frames
  without a tick remain with eight tickers, the game's scripts do not run in them, and the tick wants a place of its own in the engine.
- **The helper's first run as the agent `junior`** (reasoning low, the system prompt, 60 steps; watched: a reminder every two minutes, the
  watch script): one log, six questions. Begun 02:16:53, the file on disk at 02:20:47, done at 02:21:00: **four minutes, seven steps, the
  answer 488 characters in five lines** (the run before: fifty-five minutes, thirty-six steps, 48,693 characters). It wrote the file by a
  python command into its folder, not by write. One fault of reading: the column "turned" of its table has the number of the bone where
  the line says "bone N turned X degrees". A task is to say what a column is when the line has two numbers of one name.

## Build 86 (2026-12-25): the test "seatpose": a body seated by the game goes on with the recording's pose

- **Seen in game with build 85 (the user, 2026-12-25):** in 11:53 the getting into the car is much smoother now; one sharp transition is left,
  from the entering into the animation of one already seated, at "00:08:33" (the editor's time: seconds and frames; about 9.1 s, the moment
  the game's seat took the body: the limit of 0.6 s after the state key, 9.04 s in the log of 84). In 00:36 the seating is as jerky as
  before: there the man gets into a truck at the first seconds, and the player pulls him out after. `jsync 10 1` was typed. The rest is
  as it was.
- **What the transition is.** At the seat the mod stopped the replay (`clearReplay`) and the game's seat animation took the body at once:
  the recorded pose of the last key of the entering against the game's own seated pose. And a body seated from the first frames is the
  game's all along, jerked by whatever jerks that animation in a stand-in.
- **The test `seatpose`** (`[playback] seat_pose`, off; `seatpose 1` while a clip is looked at, scene.cpp): a body seated by the game keeps
  the recording's pose: the sample of the tick goes into its slot as for one on foot. The entering ends in the recorded seated pose (no
  jump), and the seated body is the recording's, not the game's. The seat itself is as before (the game holds the body in the car: the
  entity is not placed by the mod). Off: as in 85. What may tell against it is not known yet: the game's simulation on a seated body and
  its seat's own placing were the reasons to give a seated body to the game at first.
- **The jumps of the helper and the spring channels at the ragdolls' starts and ends are not garbage (`snap_sim.py`), and are not to be
  spread over keys.** About a ragdoll 40 to 99 channels of a person change in one key by more than a body can (the foot helpers 20 and
  57 by 125 to 180 degrees, or 1.7 m; the markers of the hands 154 and 379 by 180; the springs 527 to 559 by 75 to 180), and the new
  value stays; in walking the same channels move 0.05 m and 4 to 21 degrees a key. But they change at the moments the root is re-based
  (the first frame of the ragdoll, the origin raised at its end) and with it: a change of frame that the other channels of the key
  share. A rule to blend such a jump over a few keys was thought of and left: it would take the springs and the helpers out of step
  with the body's turn.

## Build 87 (2026-12-25): the turn a lying body loses is given to its bones (the test "tilt"); the street's life not to spawn (the test "nospawn"); the longest tick in the rate line

- **The log of build 85's session (03:23 to 03:32; summed up by the helper, `Temp/opencode/junior/log85.txt`, 1018 lines).**
  - **The turn of a lying body.** `jsync 10 1` in 00:36 over the fall of person 1 (294 lines of the tick): the recording's up vector is
    tilted up to 22.48 degrees off the vertical; **the body's is 0.00 all through the fall** (5.27 while it sat in the truck: the car's
    tilt, kept). Between the two vectors 2.92 degrees on the average, 22.48 at the most (18.79 s, 24.98 to 25.06 s). So the engine keeps a
    stand-in on foot upright whatever matrix the mod sets, and the pose, recorded in a tilted matrix, is drawn turned by the tilt: a body
    in a fall lies and turns wrong, and turns as the tilt changes. In 11:53 the tilt comes to 41 degrees (person 1, 20.5 s).
  - **The frames without a tick with eight tickers.** Outside the editor: none (184 frames, 184 ticks). With a clip on stage: 2 to 10 in
    every five seconds, each a run of one, 360 in the 92 windows; and in every such window as many ticks that came 66 to 140 ms after the
    one before (3 to 11): **they are the long frames of the game, in which no script runs at all** (none of the eight natives is called in
    them). Who began the frames: DOES_ENTITY_EXIST about 100 of 150, GET_FRAME_COUNT 25, GET_GAME_TIMER 20, the others single ones; so
    the three of before were not the limit. A tick costs 0.8 to 1.8 ms. All through the clips the sweep took 3 to 13 of the street's own
    people away twice a second (the game goes on spawning them: the road population alone is off), and the long frames come as often.
  - The seats: 11:53, person 2: "its limbs moving at 8.53 s: the seat waits", seated at 9.03 s (the limit); 00:36: person 1 seated in
    vehicle 22 at 11.05 s (after a wait from 10.44), persons 46 to 48 in vehicle 42 at 16.7 to 17.9 s, out again at 17.77, 16.79, 17.16 s.
- **The test `tilt`** (`[playback] tilt_fix`, off; `tilt 1` while a clip is looked at). Each tick, for a stand-in on foot that replays,
  the turn the engine took off its matrix since the tick before is found (the body's turn as it stands against the one the mod set then)
  and given to the pose: `setReplay` takes it, and the write turns the bones that hang straight off the entity (no parent: found once a
  skeleton by its table, `Slot::roots`; the root of the body, and the first bone of any garment so hung) by it, their turn and their place,
    in the pose frame and in the copies alike. So the body is drawn as the recording had it while the engine keeps its entity upright.
    A body seated by the game, a vehicle, the player: nothing. The first tick only remembers the turn. jsync's tick line says the turn
    given. It is a correction one tick old: right while the tilt changes slowly, as it does in a fall.
- **The test `nospawn`** (`[playback] no_spawn`, off; `nospawn 1`): while a clip is on stage the densities of the street's peds, scenario
  peds, vehicles, random and parked vehicles are set to 0 every tick (`SET_*_DENSITY_MULTIPLIER_THIS_FRAME`), so that nothing spawns for
  the sweep to take away. If the long frames go with the spawn and the sweep, they go with this.
- **The rate line** now says the longest tick of the window and whether the sweep of the street's life ran in it: whether the long frames
  are the mod's own work (a long tick with a sweep) or the engine's after it (a long frame, a short tick).
- **The helper's runs of the night.** The second launch died at once (`ECONNREFUSED`: after the game's session the server stood with its
  model unloaded, "residency cold_catalog"; the daemon was up a minute later, the model loaded again on the first request). The third:
  begun 03:36:40, the file on disk at 03:44, done 03:44:27: eight minutes with the cold load, forty steps, the answer 512 characters.
  It spent 36 steps picking the lines of the catcher field by field; at the thirty-sixth it was told to make a script instead, and
  wrote one of ten kilobytes in a step of 101 s. A task with many lines of one shape is to say from the first: one script, not a command
  a field. In the table of the catcher it kept the bone's number and its degrees apart this time.
- **The look of a small body in another session (task 8): no component natives in this build** (`Temp/opencode/junior/natives-look.txt`,
  by the helper: the native table has no DRAWABLE, COMPONENT, TEXTURE_VARIATION, PALETTE, HEAD_BLEND or FACE_FEATURE natives; ViceHook's
  peddress.cpp works by the metaped's items alone, as the mod does). So the look of a body of 90 to 145 bones is its model's own, with
  the 2 to 6 worn pieces the recording keeps of it: what differs in another session ("another altogether, a random skin colour") is what
  the game makes of the model when a ped of it is created. A road not taken yet: to ask the model's definition for its default items and
  to record them with the worn pieces, or to read every item of the metaped, whatever its category.

## The helper: a junior agent, a local model (the user's word, 2026-12-24; the standing order and the watch of 2026-12-25)

- **The standing order (the user, 2026-12-25): routine, simple and middle tasks are given to the junior agent, so that the main agent's tokens
  and the user's money are spared. It is to be used regularly and from the start of a work, not remembered when all else is done.**
- **Its first run (2026-12-25, `agent: general`, reasoning high; the session's messages by the server's API).** The task at 00:55:36 (three
  logs, nine questions, a file). The first step took 125 s (the model loading, the prompt read); twenty quick steps of 3 to 16 s; then
  **one step of seven minutes** before the write (the file of 96 KB on disk at 01:07:37, twelve minutes after the start); then eleven
  minutes of reading its own file back (two steps of seven and five and a half); then, from 01:24, "the file is written (1332 lines). Here
  is its text:" and **48,693 characters into the chat in twenty-seven minutes**, until the user interrupted (01:51). Thirty-six steps.
  What it made was right. **The user's word:** it thinks too long, and a model must not print the file it was asked to make into the chat:
  collect, write, say that the file is ready; perhaps reasoning low for such tasks. He stopped it himself and said to look in on it every
  couple of minutes while it works, for now.
- **The agent `junior`** (`C:/Users/kreux/.config/opencode/agents/junior.md`, a Markdown agent of OpenCode V2: picked up live; the server
  lists it by `opencode-cli api get /api/agent`). The body is its system prompt, in Russian: who it is; read the task once, a plan of three
  to six steps not printed; think briefly (two sentences before an action); one action a step; count by a command, not by eye; check the
  task against the result; only the files and folders named in the task; results only in `C:/Users/kreux/AppData/Local/Temp/opencode/junior/`;
  no git, installs, network, the game; a list of read-only commands; a command that failed is not repeated more than twice; "make a file":
  one call of write, then only `wc -l` and `head -3`, and the answer in the chat of at most six lines (path, lines and bytes, two to four
  numbers), **never the file's content**; "answer": by the task's points, a fact a line with its coordinates; nothing invented, "нет" where
  there is nothing, "(?)" where not sure; no questions (they are seen only after the answer), the assumptions in one line at the end; stop
  and say what is done when the work is over fifty steps or cannot go on. Frontmatter: `mode: subagent`, `model:
  ocak/Qwen4-35B-A3B-UD-IQ4_XS#low` (the provider Ocak, "Qwen 4 Q4XS"; the variants `low`, `high`, `xhigh`), `steps: 60` (on the last step
  the tools are taken away and it is asked to sum up). **No permissions of its own** (the first version, 2026-12-25 02:00, choked it: a list of read-only commands and closed folders; the user looked
  at it and said the agent is local and is to have every right, they may be of use; that file lies beside as `junior.md.bak-permissions`):
  the base policy of OpenCode and the user's own rules; the rules of the body are rules of the prompt. To take the agent away: delete the file.
- **How it is started:** `agent: junior` without a model for mechanical work (extraction, counting, tables, files); with `model:
  ocak/Qwen4-35B-A3B-UD-IQ4_XS#high` (the user named this model) for drafts of code and analysis. One log and up to five questions a
  task, the format given, the files named with their paths (it is to write the paths in its commands as the task has them: `D:/...`).
- **The watch (the user's order, 2026-12-25).** At every launch a reminder automation (`tools.automation.create`: a code action every two
  minutes that sends the main session a prompt with the junior's session id; `expires` in 45 minutes; `tools.automation.delete` when the
  junior is done). On every reminder `python C:/Users/kreux/AppData/Local/Temp/opencode/junior_watch.py <session id>`: the server's
  messages of the session (newest first there), the last steps with their tools and durations, and a verdict. `DUMP` (a long text in the
  chat) or `LONG` (25 minutes): `tools.opencode.session.interrupt` at once, the file is on disk. `A STEP RUNS` more than five minutes, or
  `STUCK` (three commands failed one after another): steer it with `tools.opencode.session.prompt` ("enough thinking, the next step";
  the second time interrupt). Tried on 2026-12-25 (the first run as the agent): two reminders came, both found it going on (a step of 0.3 minutes
  at the second); nothing to steer, nothing to interrupt; the automation deleted when it was done.
- Where the model is: the server "ocak" at `http://127.0.0.1:8090/v1`, OpenAI's shapes; `GET /health`, `GET /v1/models` (one model,
  `Qwen4-35B-A3B-UD-IQ4_XS`, text only, the engine native-vulkan). The server is the user's: never started, stopped or reloaded by the
  agent. It starts slowly (the model loads for about a minute, the prompt is read for one or two more at ~1000 tokens/s, ~45 tokens/s
  answering; the context 190k). It works on the user's PC and eats its resources: nothing heavyweight alongside it (no build, no analysis
  of clips by the main agent), and it is not started while the user tests a build in game unless he says so. One request at a time; a call
  by hand (`curl`) gets `-m`; `/slots` is gone (it was llama-server's).
- It gets the text of the task, not the repository; nothing of the user's secrets (keys, tokens) and nothing from outside the work.
  Every subagent starts with an empty context: the whole task goes into its prompt. What it answers is checked before use.
- **Lessons of the night's runs (2026-12-25).** A task with many lines of one shape is to say from the first that one script makes the
  table: it spent 36 steps picking the fields of the catcher's lines one command at a time, and told to write a script it wrote one in a
  step of 101 s. The agent's prompt has the rule now. Before a launch look at `/v1/models`: after a game's session the model lies
  unloaded (`residency cold_catalog`), the first request loads it (two minutes more); a server that is not there kills the launch at
  once (`ECONNREFUSED`): look again in a minute, then relaunch. A server that is there but cold takes the first step in two minutes
  and more: the first reminder finds nothing to say.
- Before (2026-12-24) it was `llama-server` (llama.cpp) at `http://127.0.0.1:8080`, one slot, the model `qwen4-35b-a3b-q3`
  (`Qwen4-35B-A3B-UD-IQ3_XXS`), `--reasoning-format deepseek`: the answer came in `reasoning` and `content`.
- **Builds 95–96 (29.12):** 95 — the vehicle's condition kept as Vice Editor keeps it (windows with a first-seen base,
  tyres, broken doors, siren, dirt; clip version 16, `DamageKey`), `jrate` lowered to one job per body so the sparse
  intervals of distant cars are said too. 96 — task 18: the cloth job hook (`0x048B0590`, set with the faces) now also
  feeds the recording into the cloth frame when the job's layout is the body's own and as large as its last pose job's
  table (`acloth`, off by default; the faces' `onCloth` still runs first, as in Vice Editor's `clothDetour`); task 20:
  T3's "vlod does not work" — the command was never run (no `dev: vlod` line in any log, and a bare `vlod` used to set
  0); the VISE probes loaded but logged no key events and had no heartbeat. Now a bare `vlod` reports its value,
  Settings has a Vehicle LOD Multiplier control, and the probe logs a heartbeat every 15 s, its first scan and NUMPAD
  presses. The build 95 DLL was verified before replacement: built == installed == reported (`9dd3c665…`) — no
  mismatch; build 96 installed as `b1be932f…`, ctest 2/2. Details: `build-95.md`, `build-96.md`.

- **Build 103 (30.12): the physics scene of Vice Editor, ported whole.** Session of 30.12 on build 102 (clip
  09.11.53, Person 9, two `jsync` windows) showed the lift is a per-tick fight: at the recorded fall the engine
  pushes the lying stand-in up at up to 3.5 m/s and holds it vertical (gap to the recording grows to 1.06 m), and
  after the fall a constant +0.3–0.4 m / UPDIFF 0.27 persists for seconds while the mod places it back every tick.
  The fresh Vice Editor source (0.1.5) has no ready fix for this — same architecture — but its working recipe differs
  from ours in five ways, all "the double is wholly out of the engine's physics scene":
  - `SET_ENTITY_COMPLETELY_DISABLE_COLLISION` (`0xB7EC78A51FA7F137`): their `makeActor` (replay.cpp:593) calls it
    **with (e, FALSE, TRUE)** and says TRUE makes actors still collide — in VI the bool reads as "collision ON", not
    "disable"; their `physicsBack` (replay.cpp:611) puts it back with **(e, TRUE, TRUE)**. Out of our code since build
    77 after the player fell through the ground once (the weak native alone does not clear the flag — bits 21/22 at
    +0x234 of component `0x4E63D10(id)`, see above). Build 103 puts it back: set once at the hold, never flipped
    (their vehicleclip.cpp:181: flipping corrupts the physics), **never on the player** (`held()` returns early for
    `g_me`; `rehold()` no longer touches him either — `afreeze 0` used to unfreeze the player against `hold()`'s own
    rule), restored first and with the strong call in `loose()`.
  - Gravity off for **every** double, not only people (`makeActor` does `nat::gravity(e, false)` before the isPed
    branch). Ours turned it off for peds only since build 90 — so after the config migration of build 101 (which
    turned `actor_freeze` on for everyone) the parked cars of the editor, unfrozen with gravity on and not re-placed
    while they stand still (`place` wants movement for vehicles), sank into the ground and took their seated people
    with them (the user, session of 30.12, T2/T6). Fixed in build 103.
  - `SET_ENTITY_VELOCITY` to **every** double every tick: the recorded one while it plays, zero while paused or
    scrubbed (`replay.cpp:2455`). The place write alone leaves the engine's own velocity running between placements;
    impulses pile up in it and the body is thrown (the 3.5 m/s above). People get it now too; the `actor_velocity`
    key of the builds 90–97 experiment goes unread. A seated body rides its car and is not told separately.
  - Drift read **after** the placement (their log line, replay.cpp:2447) — ours (`jsync`) read before it, which could
    not tell "the write did not take" from "the engine moved it between ticks". Build 103 adds the `sync: put` line.
  - Their doubles otherwise match ours already: mission entity, invincible, weak+strong collision off, gravity off,
    block events, ragdoll off, clear tasks, pose written at the pass entry. Nothing else per tick for peds — no
    freeze (deliberately: `leaveCars` unfreezes because "held in place, they stayed in the seat"), no tasks, no
    ragdoll after spawn.
  - On the watch flying with the body: their `posehook.cpp:277` leaves groups absent from the recording on the
    engine's own channels — for a body the engine holds upright those are the upright-idle transforms, an accessory
    then lives its own life. With the fight over the body (above) that should end by itself; cloth moves no entity in
    their source either (`pace.h`: cloth is simulated from movement and game time).

- **Build 104 (30.12): the vehicle's own damage state — clip v17, and two lessons from the session of 30.12.**
  - The part id space of a vehicle is **named, not indexed**: `VI_GET_VEHICLE_PART_ID_FROM_NAME` (0x282FA1C2890CEA5F,
    `b(E,i,Any)`, rva 0x2B78C00) "goes through the vehicle's list of parts and compares the hash" — the probe's
    indices 0..7 simply are not part ids, which is why every part probe answered nothing on a car with real damage
    (session of 30.12, T5). The reads themselves are alive (`f(E,i)` at 0x2B78F20/0x2B79000); what was missing was
    valid ids. Build 104 discovers them by asking `VI_GET_VEHICLE_PARTS_OF_TYPE` / `PART_ID_FROM_NAME` of 22 candidate
    words (common.h kPartWords), caches per model, and the probe logs the raw cells so the game's list layout can be
    read from a first run.
  - "STORE/RESTORE condition is broken" was premature: `VI_RESTORE_VEHICLE_CONDITION` (0x14E5F2782BB15189, `b(E,i,i)`)
    returned **true** — the native's success — and the log line ("the record taken away again") read that as a failure;
    no state was read after the restore. The dev command `probehurt` now does the honest A/B: store → read → hurt the
    body health (250) → read → restore(record, 0) → read → remove, one before/hurt/restored line per world car.
  - The whole-state setters are corroborated and safe: `GET/SET_VEHICLE_BODY_HEALTH` (0x81CC3E91BDEEC47A /
    0x0D73985FAA33551B) and engine (0xBC4DDF7E6F240053 / 0x74B9AB107423A466) — recorded numbers are put back as the
    same numbers whatever the scale. `VI_GET_VEHICLE_DEFORMATION_LEVEL` has no setter: dents follow the damage, and
    whether restore takes them back is one of the questions `probehurt` answers.
  - `VI_SET_VEHICLE_PART_DAMAGE` (0x7D6D6C67FD875D32, `v(E,i,f,B,B,E,i)`, rva 0x2B79400): the first bool multiplies
    the amount by the part's maximum, the second picks add vs set — but the last two arguments are unnamed in
    ViceHook's dictionary, so playback of part damage stays behind `playParts` (off) until the game has said the call
    takes them. Vice Editor itself keeps no per-part state at all (its recorder reads doors/steering/dirt and the
    damage bits we already ported in build 95) — this path is ours, built on the dictionary's evidence.
