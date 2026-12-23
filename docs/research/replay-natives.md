# Natives for replay: world cleanup, objects and doors, semantic replay of people

Build: Xbox Series 1.0.2.1, `game_scarlett_master.exe`. All addresses are RVAs in that image.
"Verified" = read in the executable (listing quoted or address given). "Inferred" = a meaning I gave to a
field or a flag from its use; no game test was run (nothing was run: this is offline reading only).

Research tooling (this folder): `nat.py` (native table + disassembly), `an.py <hex-id>` (handler, core, and an
automatic null-check audit of every component lookup: reproduces the FORCE_PED_AI_AND_ANIMATION_UPDATE crash),
`lookups.py` (all component-lookup functions by column). Per-native dumps: `an_<NAME>.txt`.

## 0. Summary

**How a native reads its arguments (verified, common to every handler looked at).**
`rcx` = NativeContext {args*, ret*, argc, retc}. If `argc < 0` the handler writes its own id to `ret` and
returns (that is how the mod binds them). Otherwise: `args = [rcx]`; a lock is taken (`0x4B40`, released by the
tail-jump `0x4D9DAB0`), then the handler reads the cells: **8 bytes each**, an entity = 2 cells (16 bytes, the
"Ent {a,b}" of the mod), a Vector3 = 2 cells (x,y in the first, z in the second), an int/bool/float = the low
dword of one cell (`+0x10` = first parameter after an entity, `+0x18` the next, ...). A bool is read as
`cmp dword [..], 0 / setne`. A native that returns writes `[ret]` (`[rsi+8]`). An entity parameter whose first
cell is 0 is passed to the core as a null pointer, never looked up.

**Two handler shapes.** (a) The handler resolves the entity itself (`call 0x526E340` for a ped) and passes the
entity pointer or null to the core; the core must then check `rcx`. (b) The handler copies the handle and the
core starts with a lookup. Either way a bad handle gives null, and the first instruction of nearly every core
is `test rcx,rcx / je return`.

**Handle -> entity resolvers (verified by the type hash they pass to the vtable `is-a` call).**
`0x526E340` ped (hash 0x94821659), `0xD35050` vehicle (0xF820AAA9), `0x133BBD0` object (0x9CEC50B6),
`0x350170` "physical entity" (ped, vehicle or object: 0xB1389614), `0x7BA630` any entity (0x291DD2F1),
`0xC51680` (0x9423CDDB, the one GET_ENTITY_MODEL uses). All call the ref lookup `0x4372D0` under its own lock
(the mod's `S_REF_LOOKUP`), then `vtable[1](entity, hash)`; they return null for a wrong type.

**The crash pattern, precisely.** Every component is fetched by a function of one shape (253 of them):
```
mov eax,ecx ; and eax,0x3E0000 ; cmp eax,<0x60000 ped | 0x40000 veh | 0x80000 obj> ; jne -> xor eax,eax ; ret
and ecx,0x1FFFF ; imul ecx,[stride] ; mov rax,[table] ; add ecx,COLUMN ; movzx eax,word [rax+rcx*2]
cmp rax,0xFFFF ; je -> xor eax,eax ; ret            ; 0xFFFF = the entity has no such component
mov rcx,[manager] ; imul rax,[rcx+0x10*COL+8] ; add rax,[rcx+0x10*COL] ; ret
```
so **every lookup can return null** and the caller must test it. FORCE_PED_AI_AND_ANIMATION_UPDATE (core
`0x4BEC7B0`) does not: `call 0x4FA1860 ; mov rcx,rax ; call 0x1FB81D0` whose first instruction is
`or byte [rcx+0xE5B],0x80`, and at `0x4BEC808` `or byte [rax+0xE60],0x10` with no test at all. The same
shape was found in this pass in: **PLAY_ENTITY_SCRIPTED_ANIM** (`0x44F2DC5`: `call 0x4FA1860 ; mov rcx,rax ;
call 0x58AE6E0` = `or byte [rcx+0xE5A],4`), **GET_VEHICLE_PED_IS_ENTERING / GET_SEAT_PED_IS_TRYING_TO_ENTER**
(`0x2146671` / `0x4BE8D75`: `call 0x4DA10F0 ; mov rcx,[rax+0x650]`), **IS_PED_ON_FOOT** (`0x2144B3D`:
`call 0x4DA10F0 ; test byte [rax+0x3C0],4`), **_DOOR_SYSTEM_CHECK_ACTION_FLAG** (`0x3CE2B23`:
`call 0x4FBBE70 ; ... movzx eax,byte [rax+rcx+0x90]`), and the **vehicle** component col 8 in
FREEZE_ENTITY_POSITION (`0x3C32781`; the game never tests a vehicle's own components). Avoid those or guard them by reading
the component first (the mod can call the lookup functions itself: they are leaves, take the id dword at
entity+0x9C, and return null).

**Verdicts (most important).** Safe on any ped incl. street peds: IS_PED_RUNNING / WALKING / SPRINTING / STILL /
STRAFING (motion component col 0x44, checked), IS_PED_IN_ANY_VEHICLE, IS_PED_SITTING_IN_ANY_VEHICLE,
IS_PED_IN_VEHICLE (transport component col 0x47, checked), IS_PED_RAGDOLL (col 0x56, checked), IS_PED_DEAD_OR_DYING
(a global byte table indexed by the ped id: no component at all), IS_ENTITY_DEAD, GET_ENTITY_SPEED,
GET_SEAT_PED_IS_USING, GET_PED_CURRENT/DESIRED_MOVE_BLEND_RATIO, all the IS_/GET_ entity natives, all the
density setters, DISABLE/ENABLE_AMBIENT_ROAD_POPULATION, CLEAR_AREA (no entity argument), DELETE_OBJECT,
ACTIVATE_PHYSICS, SET_ENTITY_DYNAMIC, the anim request natives. Unsafe: PLAY_ENTITY_SCRIPTED_ANIM (the crash
pattern, and its struct parameter is not decoded), GET_VEHICLE_PED_IS_ENTERING, GET_SEAT_PED_IS_TRYING_TO_ENTER,
IS_PED_ON_FOOT, _DOOR_SYSTEM_CHECK_ACTION_FLAG; GET_VEHICLE_PED_IS_USING reaches the unsafe path when the ped
is entering a vehicle. Commands for stand-ins (the mod's own peds): SET_PED_INTO_VEHICLE (seat -1 = driver,
-2 = first free seat, 0.. = passenger), _WARP_PED_OUT_OF_VEHICLE (instant), TASK_GO_TO_COORD_ANY_MEANS /
TASK_FOLLOW_NAV_MESH_TO_COORD / TASK_GO_STRAIGHT_TO_COORD (the last with a packed parameter block, see 3.2),
TASK_STAND_STILL, TASK_PAUSE, TASK_ACHIEVE_HEADING, TASK_LEAVE_ANY_VEHICLE, SET_PED_CAN_RAGDOLL,
_FORCE_PED_DEATH. World cleanup: DISABLE_AMBIENT_ROAD_POPULATION(true, true) removes the road-population
records (two ambient peds each) at once and is script-scoped; CLEAR_AREA's vehicle pass (flag bit 8) deletes
only non-mission vehicles in the sphere, never the player's vehicle, through the same function as DELETE_VEHICLE,
and its flag bits 24 / 26 destroy the road-population chain of the whole map (ambient peds only, by their ids).
Doors of the door system are objects: the door record (hash table at `0x7C22888`) holds the object's id at
+0x2C and the open amount as a half-float at +0xEA.

## 1. Entity and component facts used below (verified unless marked)

Entity (CPhysicalEntity, all kinds):
- `+0x00` vtable; `+0x09C` dword id (bits 17..21 = kind: 0x60000 ped, 0x40000 vehicle, 0x80000 object;
  low 17 bits = pool index); `+0x30` byte kind (2 vehicle, 3 ped, 4 object) [IS_ENTITY_A_PED 0x20843B0 etc.];
  `+0x70` Vector3 position; `+0xE8` dword flags: `& 0x380000 == 0x180000` = mission entity [IS_MISSION_ENTITY
  0x20843F0]; population type = `(flags >> 2) & 0x3FFFF` [GET_ENTITY_POPULATION_TYPE 0x3C2FD10].
- Physics component: lookup `0x50BB780` (the mod's `S_PHYSICS_COMPONENT`); used by GET_ENTITY_SPEED (0x2084A20),
  ACTIVATE_PHYSICS, SET_ENTITY_DYNAMIC, FREEZE_ENTITY_POSITION, all of which test it.

Ped components (lookup RVA -> what it holds; "col" = the lookup's column in the component table):
- col 0x44 `0x4D9F7C0`: locomotion. `+0x08` owner; `+0x1318` float; `+0x1490` sub-struct whose `+0xC` dword
  is the gait state read by IS_PED_RUNNING/WALKING: **0 = still, 1 = walk, 2 = ?, 3 = run, 5 = "mounted"**
  (0x4E63790 tests 3, 0x4E63810 tests 1, 0x4E63860 tests 2; state 5 defers to the vehicle: 0x142CD10,
  0x3C93A30, 0x3C93AA0). `+0x1540` Vector3 (desired move vector, inferred). IS_PED_STILL reads `+0x149C`
  (!= 0 => not still) and then a 5 cm threshold (const 0x6159FA0 = 0.05).
- col 0x47 `0x4DD7540`: transport (seats). `+0x10` bit 5 (0x20) = seated in a vehicle, then `+0x898` = the
  vehicle entity [0x4DD7510, 0x4E589B0]; `+0x10` bit 11 (0x800) = "using", then `+0x8E8` = the vehicle;
  `+0x11` bit 3 = entering/using a vehicle (IS_PED_SPRINTING 0x20F443C); `+0x38 & 0xA0` = entering, `+0x578`
  = vehicle being entered [0x4FD7720]; `+0x12 bit 5 | +0x39 bit 1` = exiting, `+0x578` = vehicle [0x3A7840];
  `+0x4E4` dword (seat being entered, inferred). **Created on demand** by `0x1B61240` when `0x1B612C0(id)`
  (IS_PED_ON_VEHICLE, SET_PED_INTO_VEHICLE, _WARP_PED_OUT_OF_VEHICLE go through it).
- col 0x46 `0x4DA10F0`: seat container (exists on peds and vehicles). `+0x650` = a record with `+0x188` =
  seat being tried (GET_SEAT_PED_IS_TRYING_TO_ENTER); `+0x350` dword per seat, `+0x352` word type tag,
  `+0x3B8` count, `+0x3C0` bit 2 = "has riders" [IS_PED_SITTING_IN_ANY_VEHICLE, IS_PED_ON_FOOT].
- col 0x56 `0x50F21C0`: ragdoll. `+0x4AC & 0xF == 6` = ragdolling [IS_PED_RAGDOLL 0x2144AC9].
- col 0x25 `0x4FA1860` (dup `0x5006B00`): the "AI/animation detail" component FORCE_PED_AI_AND_ANIMATION_UPDATE
  writes (`+0xE5B |= 0x80`, `+0xE60 |= 0x10`, `+0xE5A |= 4`, `+0xE61 |= 1` in SET_PED_INTO_VEHICLE's warp).
  Per docs/notes.md absent on street peds. IS_PED_STOPPED (`+0xE58` bit 1), SHOOTING, FALLING, JUMPING,
  CLIMBING, SWIMMING read it **with** a null test, so they are safe but answer false on a ped without it.
- col 0x40 `0x4EF6280`: task tree (every TASK_* native, SET_PED_KEEP_TASK). col 0x06 `0x4F12500`,
  col 0x07 `0x50A16E0` appearance, col 0x33 `0x4DA6540` (player link: `+0x10A0` -> `+0x3D30` = the vehicle
  the player uses, 0x138B9E0), col 0x1A `0x4FDF400`, col 0x2C `0x4E63D10`, col 0x32 `0x4EDA820`.

Ped life state without any component: `0x4E23940(id)` = `byte [ [0x7C331D8] ][id & 0x1FFFF]`; states 5 and 6
= dead or dying [`0x4E23920`: `(state - 5) < 2`]. The mod can poll this table itself (safeRead the pointer at
game+0x7C331D8, then the byte by id) instead of calling a native per ped.

Vehicle: col 0x0F `0x4F1BF10` (the mod's `S_VEHICLE_COMPONENT`, doors); col 0x0D `0x4DB6340` (`+0x6A0` bit 3 =
kept by CLEAR_AREA); col 8 `0x4E2A320`; seats: `0x4EB3780(vehicleId)` -> `+0x08` seat layout
(`+0x83D` byte = number of seats), `+0x40` occupant array: dword ped id at `+0x44 + 4*i`, i < 16, 0x1FFFF =
empty [`0x4DB6390`, `0x4DB6280`, `0x4DB62A0`]. Internal index 0 = driver, i >= 1 = passenger seat i-1.

## 2. Tables

Columns: native, id, parameters as the handler reads them (meaning), handler RVA, core RVA, verdict with evidence.
"Safe" = entity and every component tested before use on all paths I read. "Guarded" = safe on the paths read,
with a pointer that is not tested but that the game itself never tests either (a vehicle's own component), or
safe only for a kind of entity. "Unsafe" = a null component or null entity is dereferenced on a reachable path.

### 2.1 World cleanup

| native | id | parameters (cells) | handler | core | verdict |
|---|---|---|---|---|---|
| CLEAR_AREA | 0x15882A4EC477D569 | Vector3 pos (+0x00..0x0F), float radius (+0x10), **int64 flags** (+0x18 read as a qword: 64 bits) | 0x3E82F40 | 0x5A9A300 -> 0x1D17C90 | **Safe**: no entity argument; builds a sphere request (vtable 0x6719470, z from 0xFDBA70 if below -200) and runs passes by flag bits (see 5). |
| DISABLE_AMBIENT_ROAD_POPULATION | 0x577DA37A39233D5C | bool p0 (+0x00), bool p1 (+0x08) | 0x44FE260 | 0x451A520 -> 0x31088C0 | **Safe**. Adds {script token, p0, p1} to the list at 0x7F4AC80 (count 0x7F4AC7C); if p1: `0x30FCEC0` (removes the population of every area in the list at 0xA951D00) and one-shot bytes 0x7F563AE=1, 0x7F563AD=0. Script-scoped. |
| ENABLE_AMBIENT_ROAD_POPULATION | 0x1ADD715E436F420B | none | 0x44FE670 | 0x451A2A0 -> 0x3108C00 | **Safe**. Removes the calling script's entry; when no script is left: 0x7F563AD=1, 0x7F563AE=0. |
| SET_PED_DENSITY_MULTIPLIER_THIS_FRAME | 0x20E10293D13ADD21 | float | 0x4BD8960 | 0x4BE15A0 | **Safe** (global setter, the mod already uses it). |
| SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME | 0x5E3FC76785AA9EBC | float | 0x4BDB5E0 | 0x4BDF5B0 | **Safe**. |
| SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME | 0x03D84ECC9F9C8B14 | float | 0x4A92990 | 0x4A9E360 | **Safe**. |
| SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME | 0x6F1E15F3E06E2BBB | float | 0x4A90FD0 | 0x4AA0520 | **Safe**. |
| SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME | 0xC729E2B501205689 | float | 0x4A908C0 | 0x4AA0E80 | **Safe**. |
| SET_AMBIENT_VEHICLE_RANGE_MULTIPLIER_THIS_FRAME | 0xFA3FF61B2CBDA50C | float | 0x4A8E170 | 0x4AA4180 | **Safe** (inferred name). |
| SET_BLOCKING_OF_NON_TEMPORARY_EVENTS_FOR_AMBIENT_PEDS_THIS_FRAME | 0xBB7A09AC66EE0B5D | bool | 0x4BD5C60 | - | not read; a per-frame global by its name (inferred). |
| IS_MISSION_ENTITY | 0xB24B442EEC7E6F09 | entity | 0x3C0D820 | 0x20843F0 | **Safe**: any-entity resolver tested; `(ent+0xE8) & 0x380000 == 0x180000`. |
| GET_ENTITY_POPULATION_TYPE | 0x492847A4521D779D | entity -> uint | 0x3C0A5A0 | 0x3C2FD10 | **Safe**: `bextr 0x412` of ent+0xE8 (bits 2..19), then 0x3C2FD60 (mapping not read). |
| GET_ENTITY_TYPE | 0x5B994B1F68096953 | entity -> uint | 0x3C0A9E0 | 0x5DAB0D0 -> 0x10C8610 | **Safe**: 1 ped, 2 vehicle, 3 object, 0 unknown (kind byte +0x30). |
| IS_ENTITY_A_PED / _VEHICLE / IS_ENTITY_AN_OBJECT | 0xD225B15A307E896E / 0xA03313B33C26950B / 0x5C8A0210F5D85AB9 | entity | 0x3C0D880 / 0x3C0D8E0 / 0x3C0D940 | 0x20843B0 / 0x2084370 / 0x3C2CCA0 | **Safe**: physical-entity resolver tested, kind byte == 3 / 2 / 4. |
| DELETE_OBJECT | 0x78DD3D9C6CE6EBD9 | entity* (one cell, pointer to the handle) | 0x4C12DE0 | 0x19BAF90 | **Safe** (never dereferences null): zero handle -> zeroes the caller's handle and returns; object null -> same; then the script record (script id at 0xAAE383C, `0x4E8F430`), its owner must be the current thread (`0xA54D90`), then the removal `0x19BB030`; the handle is zeroed in every case. Note the script id global is **0xAAE383C** here (notes say 0xAAD383C). |
| DELETE_VEHICLE / DELETE_PED (mod) | 0x73B58F071DF56F62 / 0x066C9A3A33F10EBF | entity* | - | 0x9EA7E0 / 0x124D700 | The removal the game itself uses (CLEAR_AREA's vehicle pass calls 0x9EA7E0; the road-population destructor calls 0x124D700). Already in the mod. |

There is no CLEAR_AREA_OF_PEDS / _VEHICLES / _OBJECTS in this build's table (searched; only CLEAR_AREA and
CLEAR_HD_AREA). "REMOVE_..." natives are decals, IPLs, blips, groups, not ambient entities.

### 2.2 Detecting what a person is doing

| native | id | parameters | handler | core | verdict / what it reads |
|---|---|---|---|---|---|
| IS_PED_RUNNING | 0xE890D75D3AD79003 | ped | 0x44C1430 | 0x20F4490 | **Safe** (`test rcx` 0x20F4494, `test rax` 0x20F44A4). col 0x44 gait == 3 (or 5 -> 0x142CD10). |
| IS_PED_WALKING | 0xD464F8E521B3E7B4 | ped | 0x44C09C0 | 0x20F44C0 | **Safe**. gait == 1. |
| IS_PED_SPRINTING | 0xD3F03E97A81BA832 | ped | 0x44C14B0 | 0x20F4420 | **Safe** (all three lookups tested). col 0x47 bit 3 set -> the vehicle's col 0x44; else the ped's col 0x44 -> 0x4EEA720(comp, 1, 0). |
| IS_PED_STILL | 0x1070FE7F53D6DAC1 | ped | 0x44C0940 | 0x173AA90 | **Safe**. col 0x44 `+0x149C == 0` and displacement <= 0.05 m between two samples (0x4ECFE0 / 0x5033E90 positions). |
| IS_PED_STRAFING | 0xD21B81F61BA480DD | ped | 0x44C1530 | 0x20F43F0 -> 0x50A1410 | **Safe**. |
| IS_PED_STOPPED | 0x0B475DEBACF6BB09 | ped | 0x4BD19B0 | 0x2144950 -> 0xB5B960 | **Safe but needs col 0x25**: `+0xE58` bit 1; false when the component is absent. |
| GET_ENTITY_SPEED | 0x5ACC207E04945AEF | entity -> float | 0x3C0A900 | 0x2084A20 | **Safe**: entity and physics component tested; length of `0x4E40A00` velocity (0 if none). |
| GET_PED_DESIRED_MOVE_BLEND_RATIO | 0x357AEC127AE82B59 | ped -> float | 0x44BF300 | 0x44F5840 | **Safe**. col 0x44, `0x1083180(owner, &out, comp+0x1490, [comp+0x1318])`, returns out[1]. |
| GET_PED_CURRENT_MOVE_BLEND_RATIO | 0x2D3AC8F409FE9A1E | ped, float* outCurrent (+0x10), float* outDesired (+0x18) -> bool | 0x4BCC240 | 0x4BE9FE0 | **Safe**: outDesired = cell 3, outCurrent = cell 2 (note the order); false if ped or col 0x44 missing, else writes both floats. Pass pointers as cells (`Cells::p((uint64_t)&f)`), 16-byte aligned. |
| IS_PED_IN_ANY_VEHICLE | 0xE2DA35F466854298 | ped, bool p1, bool p2, bool p3 -> bool | 0x4BF5E90 | 0xB435F0 -> 0xB43640 -> 0xB436B0 | **Safe** (the mod's IS_IN_VEHICLE). Needs the col 0x47 component (else false); true if seated (0x4DD7510), else if p1: entering counts (0xA88AC0), else if p2: the exiting case (0xA88AF0); p3 is read but unused. |
| IS_PED_SITTING_IN_ANY_VEHICLE | 0x124601077D955A79 | ped -> bool | 0x4BF6260 | 0x5E8FC30 | **Safe** (ped, col 0x47 and col 0x46 all tested). Seated, or riding as a passenger of a "transport" ped (seat array col 0x46 +0x350), or 0x4DD7510. |
| IS_PED_IN_VEHICLE | 0xD86446245C11B5F8 | ped, vehicle, bool p2 (unused), bool p3 (exiting counts), bool p4 (entering counts) | 0x4BF5FA0 | 0x14A1BE0 | **Safe**. Seated vehicle (0x4DD7510) == the given vehicle; p4 -> 0xA88AC0, p3 -> 0xA88AF0. |
| IS_PED_ON_VEHICLE | 0x8671A054988DD514 | ped, bool | 0x4BF5C80 | 0x4C069B0 | **Safe but stateful**: mode 4 of 0xB436B0 may *create* the col 0x47 component (0x1B61240). 865 bytes, all lookups tested. |
| IS_PED_ON_FOOT | 0x4C80A64DFE011982 | ped | 0x4BD1280 | 0x2144AF0 | **Unsafe**: after col 0x47 is present and not seated, `call 0x4DA10F0 ; test byte [rax+0x3C0],4` (0x2144B3D) with no test. Use `!IS_PED_IN_ANY_VEHICLE` instead. |
| GET_SEAT_PED_IS_USING | 0xDDD5FF1AB18934A8 | ped -> int | 0x4BF4CF0 | 0x2146820 | **Guarded**: ped and col 0x47 tested (null -> -3); the vehicle's seat component (0x4EB3780) is not tested before `lea rcx,[rax+0x40]` (0x214684E), but a vehicle always has it. Returns internal index - 1: **-1 = driver, 0.. = passenger, -3 = not seated**. |
| GET_VEHICLE_PED_IS_USING | 0xE5D157829F6B52FE | ped, bool p1 -> entity | 0x4BF5050 | 0x9AD450 | **Guarded / avoid**: makes a script handle (0x2A6520 mode 2 = the mod's handleOf: a record per vehicle); when not seated and !p1 it calls 0x2146630 (the unsafe GET_VEHICLE_PED_IS_ENTERING core). Read the vehicle by memory instead (col 0x47 +0x898). |
| GET_VEHICLE_PED_IS_ENTERING | 0x27C85A0306D96E51 | ped, bool -> entity | 0x4BF4FC0 | 0x2146630 | **Unsafe**: `call 0x4DA10F0 ; mov rcx,[rax+0x650]` (0x2146676) with no test. |
| GET_SEAT_PED_IS_TRYING_TO_ENTER | 0x29BE432D90B37A53 | ped -> int | 0x4BCE880 | 0x4BE8D40 | **Unsafe**: same deref at 0x4BE8D7A. |
| IS_PED_GETTING_INTO_A_VEHICLE | 0xA8DDB87144F9D4D4 | ped | 0x4BF5B70 | 0x4C07690 -> 0x2146630 | **Unsafe** (reaches the same deref). Use IS_PED_IN_ANY_VEHICLE(ped, true, ...) for "entering". |
| GET_PED_IN_VEHICLE_SEAT | 0x8F49AC9944BF22DD | vehicle, int seat -> entity | 0x4A85110 | 0x4AAE900 | **Safe** (vehicle and seat component tested) but **makes a script handle** for the ped found (0x2A6520 mode 2). seat -1 = driver, 0..14 = passengers, else none. |
| IS_PED_DEAD_OR_DYING | 0x7736AFC7CCE82124 | ped, bool p1 (read by the handler, not used by the core) | 0x4BD0030 | 0x2144F30 -> 0x4E23920 | **Safe, no component**: life-state table; returns **true for a null handle**. |
| IS_ENTITY_DEAD | 0x18AFB44582A4E077 | entity | 0x3C0DDB0 | 0x2084330 -> 0x437550 | **Safe** (true for null). Ped: life state 5/6, else a task check (col 0x1A, tested); object: health via col 0x0C (tested); vehicle: 0x528E7F0 or col 1 `+0x222` bit 0 (tested). |
| IS_PED_FATALLY_INJURED | 0xA912A57F27C6BAF8 | ped | 0x4BD0580 | 0x2144E00 -> 0x437460 | **Safe** (true for null): life state, else 0x4F54FE0 (component tested). |
| IS_PED_RAGDOLL | 0xA7E3A4AAB81B1688 | ped | 0x4BD1410 | 0x2144A90 | **Safe**: col 0x56 tested; `[+0x4AC] & 0xF == 6`. |
| IS_PED_SHOOTING | 0x32F80E5ECB9E97D7 | ped | 0x4BD1930 | 0x2144960 | **Safe but needs col 0x25** (checked): false on a ped without it. |
| IS_PED_GETTING_UP | 0x0D0FF113D58B1E2A | ped | 0x44C0660 | 0x5E53590 | **Safe** (col 0x46, 0x44, 0x56 all tested). |
| IS_PED_IN_MELEE_COMBAT | 0xE152AEA6B1DF64D3 | ped | 0x4BD0AF0 | 0x2144CD0 | **Guarded**: ped, col 0x46 and col 0x44 tested; the task-tree walk (0x4E238F0 -> 0x4E591D0) reads col 0x12 `+0x15A` at 0x4E5925B without a test - the same walk every TASK_* native goes through, so the game assumes col 0x12 on every ped with a task tree. |
| IS_PED_FALLING / JUMPING / CLIMBING / SWIMMING | 0x0E3B205C046D5EFD / 0xFF5F4068312543A6 / 0xB74019DCAC1734B0 / 0xED6A4B3D621CD89C | ped | 0x4BD0500 / 0x4BD0EA0 / 0x4BCFF40 / 0x4BD1AB0 | 0x2144E40 / 0x4BE7660 / 0x2144F70 / 0x21448F0 | **Safe but need col 0x25** (all checked). |
| IS_PED_USING_ANY_SCENARIO | 0x7F07AEBCA854B5CF | ped, bool | 0x445FC30 | 0x20F3240 | **Safe** (col 0x3C tested). |
| FORCE_PED_AI_AND_ANIMATION_UPDATE | 0xEDB7D5E5DDF7BC7F | ped, bool, bool | 0x4BC9FF0 | 0x4BEC7B0 | **Unsafe** (known): col 0x25 untested at 0x4BEC7D7 and 0x4BEC808; col 0x06 passed untested to 0x123D500. |

### 2.3 Commands for people (playback on stand-ins)

| native | id | parameters | handler | core | verdict / meaning |
|---|---|---|---|---|---|
| SET_PED_INTO_VEHICLE | 0x61E3F9C208A4F29D | ped, vehicle, int seat | 0x4BF8EA0 | 0x4C03010 -> 0x4C03030 -> 0x4C03280 | **Guarded, verified meaning**: needs the ped's transport component (0xB436B0 mode 4, created if needed) and a vehicle that passes 0x14A1C90; seat -1 -> internal 0 (**driver**), seat -2 -> first free seat from 0, seat >= 0 -> internal seat+1 (**passenger**); the seat must be valid (0x51EDEB0) and empty, else nothing happens. Does nothing silently on any failure. The vehicle's seat component is not tested (0x4C030B9, 0x4C03314). Ends in 0x1628870(transport, vehicle, seat, 16, -1.0) or a queued job (0x2E5B80) when the thread context asks for it. |
| _WARP_PED_OUT_OF_VEHICLE | 0x44C88ED01F49E127 | ped | 0x4BFAA50 | 0x4BFAE70 | **Safe (instant)**: guarded by 0xB436B0 mode 4, so the untested col 0x47 read at 0x4BFAE91 cannot be null; if seated and +0x898 set: 0x78D0C0(comp, 0x200000010) removes the ped from the seat at once. |
| TASK_WARP_PED_INTO_VEHICLE | 0xEE3A097B6582F6EB | ped, vehicle, int seat | 0x4BFA240 | 0x2145EF0 | **Guarded**: a task (0x1A5F680 path); 517 bytes, lookups tested. |
| TASK_LEAVE_ANY_VEHICLE | 0xC090DDB8AFB2AB20 | ped, int flags (+0x10), int timeoutMs (+0x18, * 0.001 s) | 0x44C7440 | 0x44E2330 -> 0x44E1F00 | **Guarded** (task path). The ped opens the door and gets out, animated. Flags meaning not decoded (GTA V: 16 = get out at once, inferred). |
| TASK_LEAVE_VEHICLE | 0x5B6F41FD2C24319E | ped, vehicle, int flags, entity p3, any p4, int p5 (door) | 0x44C74A0 | 0x44E1EA0 -> 0x44E1F00 | **Guarded** (same path). |
| TASK_GO_TO_COORD_ANY_MEANS | 0x8705C177A43BB734 | ped, Vector3 target, float speed, Vehicle (0 = none, resolved by 0xD35050), bool (read, unused), int style (+0x40), float (+0x48) | 0x44C5EF0 | 0x44E6760 | **Guarded** (task path; the task tree is taken through 0x1A5F680). Normal cell layout. Routes with the navmesh (inferred from the name). |
| TASK_FOLLOW_NAV_MESH_TO_COORD | 0xB1BB46ECEA2C5862 | ped, float (the table says 3 cells: ped + 1; the core 0x56DCF50 is 1366 bytes and not decoded) | 0x44C56C0 | 0x56DCF50 | **Not decoded**: do not use until the parameter block is read. |
| TASK_GO_STRAIGHT_TO_COORD | 0xB0E190742894A84B | ped + a **packed 96-byte block** copied raw from +0x10 (see 3.2) | 0x44C5BE0 | 0x44E7260 | **Guarded** (task path), but the layout is not one value per cell: see 3.2 before calling. |
| TASK_ACHIEVE_HEADING | 0x6780E0C26C46C5C8 | ped, float heading (radians, +0x10), int timeoutMs (+0x18) | 0x44C42E0 | 0x5E53090 | **Guarded** (task path). |
| TASK_STAND_STILL | 0x126CE6A66E641EC1 | ped, int timeMs | 0x44C84E0 | 0x5E52B90 | **Guarded**. |
| TASK_PAUSE | 0x4F356FBD18C5D992 | ped, int timeMs | 0x44C76D0 | 0x44E13D0 | **Guarded**. |
| TASK_CLEAR_LOOK_AT | 0x4E646976F07FB0E2 | ped | 0x44BD2A0 | 0x44F7770 | **Guarded** (ped resolved; col 0x29 tested at 0x44F77E4). |
| SET_PED_CAN_RAGDOLL | 0xA95AB1D54ED7C88F | ped, bool | 0x4BD83B0 | 0x4BE1B40 -> 0x2D8FFD0 | **Safe on the paths read**: ped and col 0x56 tested at entry; sets the ragdoll state (+0x4AC), false = block; the activation 0x2D8FFD0 tests col 0x06 and its `+0x30` (0x2D9004A, 0x2D90053) before use. Already used by the mod. |
| SET_RAGDOLL_BLOCKING_FLAGS | 0x988D727BD996A138 | ped, int flags | 0x4BDB3B0 | 0x4BDF6B0 -> 0x4BDF700 | **Safe** (ped resolved and tested). |
| CLEAR_RAGDOLL_BLOCKING_FLAGS | 0x302FF5B42792EFE0 | ped, uint flags | 0x4BC8860 | 0x4BEE130 | **Safe** (ped and col 0x06 tested). |
| _FORCE_PED_DEATH | 0xA2BACC75E3178AAF | ped, entity killer (nullable), uint weaponKey | 0x4BCA070 | 0x4BEC6F0 | **Guarded**: ped tested; builds a damage event (0x1CA4000 with the killer and the key) and applies it with 0x2B831E0(ped, 1, &event); the lookups on that path are tested. For stand-ins only. |
| PLAY_ENTITY_SCRIPTED_ANIM | 0xB818030E885E113A | entity, struct* (undecoded) | 0x44C15B0 | 0x44F2930 | **Unsafe**: col 0x25 passed untested to 0x58AE6E0 (`or byte [rcx+0xE5A],4`, 0x44F2DCD), col 0x06 untested at 0x44F2CC9. The struct is not decoded either. Not usable. |
| IS_ENTITY_PLAYING_ANIM | 0x593B6EB7211B62A3 | entity, int dict, int clip, int p3 -> bool | 0x3C0E3E0 | 0x3C2C2E0 -> 0x5C30A10 | **Safe** (entity resolved, components by kind, tested). |
| GET_ENTITY_ANIM_CURRENT_TIME | 0x61D7758C9D8ADFC7 | entity, int dict, int clip -> float | 0x3C09840 | 0x3C31080 | **Safe** (same). |
| STOP_ANIM_TASK / STOP_ENTITY_ANIM | 0x2BF15FF56800C95E / 0x79216EA6879A6E26 | entity, int dict, int clip, float | 0x44C41A0 / 0x3C17410 | 0x44EC5A0 / 0x3C22710 | **Safe** (same). |
| STOP_ANIM_PLAYBACK | 0x2DC73A2E11F7366D | entity, int, bool | 0x44C4140 | 0x44EC740 | **Safe**. |
| REQUEST_ANIM_DICT / HAS_ANIM_DICT_LOADED / DOES_ANIM_DICT_EXIST | 0xCDE06B4B579D5D52 / 0xFF64BF35D8009017 / 0xF280EAF2AC80BB34 | int dict (hash) | 0x4469DE0 / 0x4469400 / 0x4468BB0 | 0x446BE10 / 0x446CCC0 / 0x446D550 | **Safe** (no entity). |
| REQUEST_CLIP_SET / HAS_CLIP_SET_LOADED | 0x857DFED91089EE4A / 0x25E33C4DE0DC2949 | int | 0x4469E30 / 0x44694C0 | 0x446BD10 / 0x446CB90 | **Safe**. |
| SET_BLOCKING_OF_NON_TEMPORARY_EVENTS | 0x9268240B607556B2 | ped, bool | 0x4BD5CB0 | 0x13CE0A0 -> 0x13CE0E0 | **Safe** (ped resolved and tested). Already used. |
| TASK_SET_BLOCKING_OF_NON_TEMPORARY_EVENTS | 0x677CE2966F2DEA9E | ped, bool | 0x44C80C0 | 0x44DF260 | **Guarded** (task path). |
| SET_PED_KEEP_TASK | 0xF043FD1068E2C789 | ped, bool | 0x4BD95E0 | 0x2144690 | **Safe** (ped and task tree tested). |
| FREEZE_ENTITY_POSITION | 0x294E68AB82610485 | entity, bool | 0x3C08A00 | 0x3C32630 | **Guarded**: entity and physics component tested; ped path via 0x51CCAF0 (tested); the vehicle path reads the vehicle's col 8 untested at 0x3C32781 (`test byte [rcx+0x14],2`), which the game never tests on a real vehicle. Counted per call on a person (notes). |
| SET_ENTITY_COORDS | 0xF9F5FD94F97BC258 | entity, Vector3, bool p3, bool p4, bool p5, bool p6, float p7 | 0x3C13760 | 0x5C30260 -> 0x5C302B0 -> 0x5C30320 | **Safe** (entity and components by kind tested). Internal call 0x5C30320(handle, pos, p3, p4, p5, p6, p7, true, FLT_MAX). Meaning of p3..p7 inferred: p3/p4 axis keep flags (GTA V xAxis/yAxis/zAxis), p5/p6 clear-area and "dead" flags, p7 a radius. The mod's own `setTransform` is simpler and already works. |
| SET_ENTITY_COORDS_NO_OFFSET | 0x53E25C7ADC65CCAE | entity, Vector3, bool, bool, float | 0x3C136D0 | 0x5872C60 -> 0x1B74440 | **Safe** (all lookups tested). |
| _SET_ENTITY_COORDS_AND_HEADING | 0x41ED1695DFC41002 | entity, Vector3, float heading (+0x20), bool (+0x28), bool (+0x30), float (+0x38) | 0x3C13640 | 0x3C27A50 | **Safe** (all tested). |

### 2.4 Objects and doors

| native | id | parameters | handler | core | verdict / meaning |
|---|---|---|---|---|---|
| VI_CREATE_OBJECT_ASYNC (mod) | 0xB5D931480F975EE7 | 11 cells (see spawn.cpp) | 0x4C129C0 | - | already used. |
| DELETE_OBJECT | 0x78DD3D9C6CE6EBD9 | entity* | 0x4C12DE0 | 0x19BAF90 | **Safe** (2.1). |
| ACTIVATE_PHYSICS | 0x0F1DF8CF8EFCEE52 | entity | 0x44FBB70 | 0x5E54090 | **Safe**: entity (kind 2/3/4) and physics component tested; 0x15A7A10(phys+8, [0xAB440C8]). |
| SET_ENTITY_DYNAMIC | 0x09931CBB0403BB8C | entity, bool | 0x3C138E0 | 0x3C278B0 | **Safe**: entity and physics component tested. true: if the draw handler allows (byte +0x156 == 1) 0x5DFAF0, else 0x15A7A10; false: physics->vtable[0x30](phys, [0x9FEDDA8]). |
| SET_OBJECT_PHYSICS_PARAMS | 0x218206F00920916F | object, float (+0x10), float (+0x18), Vector3 (+0x20..0x2F), Vector3 (+0x30..0x3F), float (+0x40), float (+0x48), float (+0x50) | 0x4C17450 | 0x4C19780 | **Guarded**: object resolved by 0x133BBD0 and tested, `[obj+0x38]` and the draw handler tested; when the first float > 0 the physics component (0x50BB780) is dereferenced untested at 0x4C19850 (`mov rcx,[rax+8]`) - fine for an object with physics. GTA V meaning of the 7 values (mass, gravity..., inferred); the rest of the 694 bytes not read. |
| SET_ACTIVATE_OBJECT_PHYSICS_AS_SOON_AS_IT_IS_UNFROZEN | 0x106F150ABF9EC807 | object, bool | 0x4C16A20 | 0x4C1A670 | **Safe**: object (0x133BBD0) and object col 0x0A (0x4DD11E0) tested; flips bit 0 of +0x304. |
| HAS_OBJECT_BEEN_BROKEN | 0xB633BC1D754048F3 | object, bool | 0x4C13EE0 | 0x4C1EB80 | **Guarded** (object resolved). |
| GET_CLOSEST_OBJECT_OF_TYPE | 0xB6C9BC961EBC05DD | Vector3, float radius, uint model, bool, bool, bool -> entity | 0x4C132F0 | 0x4C20020 -> 0xF5EEC0 | **Guarded**: lookups tested on the paths read; **makes a script handle** for the object found (0x2A6520). |
| DOES_OBJECT_OF_TYPE_EXIST_AT_COORDS | 0x0BE8DEC0405B71D0 | Vector3, float, uint model, bool | 0x4C12EB0 | 0x4C203C0 | **Safe** (no handle made). |
| SET_FORCE_OBJECT_THIS_FRAME | 0x791B61620AC7F7E6 | Vector3, float | 0x4C16CC0 | 0x4C1A510 | **Safe**; meaning not decoded (inferred: force the objects of a sphere to update). |
| _IS_MODEL_AN_OBJECT | 0xF3059961D8B11E46 | uint model -> bool | 0x44605A0 | 0x4482590 | **Safe** (no entity). |
| GET_ENTITY_MODEL (mod) | 0x6DEF2C9A2589560C | entity -> uint | 0x3C0A460 | 0xC51630 | **Safe** (resolver tested; notes describe the rest). |
| DOOR_SYSTEM_GET_IS_PHYSICS_LOADED | 0x03F702CB2068322B | uint64 key (read as a qword) -> bool | 0x3CD02B0 | 0x3CE3B40 | **Safe**: record = 0x686700(key); null -> false; entity of record+0x2C (0x54AA3E0) non-null -> true. |
| IS_DOOR_CLOSED | 0xEEBA5EB63ACE1175 | uint64 key -> bool | 0x3CD3FE0 | 0x3CE1310 | **Safe**: record null -> false; **half-float at record+0xEA** (the open amount) converted, sign-normalised, `< 0.005` -> closed. |
| _DOOR_SYSTEM_CHECK_ACTION_FLAG | 0x4F3FC8D791D557F4 | uint64 key, int n -> bool | 0x3CD1970 | 0x3CE2AF0 | **Unsafe**: object col 5 (0x4FBBE70) read untested at 0x3CE2B23 (`byte [comp+0x90+n/8] bit n%8`). |
| _DOOR_SYSTEM_CLEAR_FORCED_OPEN_PLAYER | 0x14F139BAADCF40CB | uint64 key | 0x3CCE4E0 | 0x3CEA760 -> 0x17CA600 | **Safe**: record by key (0x686700 or the second table 0x135EE40), only when record+0x22 bit 1 is clear: 0x2C17EF0(obj, 0xFF). |
| SET_PED_IS_IGNORED_BY_AUTO_OPEN_DOORS | 0x2291AF73CC59F274 | ped, bool | 0x4BD9360 | 0x4BE0E50 | **Safe** (ped and col 0x20 tested). |

Not in this build (searched): GET/SET_STATE_OF_CLOSEST_DOOR_OF_TYPE, DOES_DOOR_OF_TYPE_EXIST..., DOOR_SYSTEM_SET_*,
PLAY_OBJECT_*, any "object animation" native, TASK_PLAY_ANIM, SET_PED_TO_RAGDOLL (ragdoll is reached through
SET_PED_CAN_RAGDOLL + a task or _FORCE_PED_DEATH).

## 3. Recipes (B)

Guard common to every detection call: `ENTITY_EXISTS` (the mod's) and a non-zero handle first; every native
above returns false / -3 / does nothing for a null entity, so the guard is for the script-attachment table
(2.2: GET_VEHICLE_PED_IS_USING and GET_PED_IN_VEHICLE_SEAT make handles), not for crashes.

### 3.1 Detection while recording (per tracked person, each tick; ~30 Hz is enough, no need to sample faster)
1. **Dead / dying**: `IS_PED_DEAD_OR_DYING(ped)` first (no component; cheapest) -> state DEAD. (Or poll the
   byte table at game+0x7C331D8 by the id at ped+0x9C: 5 or 6.)
2. **Ragdoll**: `IS_PED_RAGDOLL(ped)` -> RAGDOLL (true also for a corpse that is still settling).
3. **In a vehicle**: `IS_PED_IN_ANY_VEHICLE(ped, false, false, false)` -> IN_VEHICLE, then
   `GET_SEAT_PED_IS_USING(ped)` (-1 driver, 0.. passenger). The vehicle itself: read col 0x47 `+0x898` by
   memory (lookup 0x4DD7540 on the id at +0x9C, byte +0x10 bit 5), or `GET_VEHICLE_PED_IS_USING(ped, false)`
   once per change of state (it makes a handle). `IS_PED_IN_ANY_VEHICLE(ped, true, false, false)` true but
   not seated = ENTERING.
4. **On foot**: gait from the motion component, all null-safe: `IS_PED_STILL(ped)` -> IDLE;
   `IS_PED_WALKING(ped)` -> WALK; `IS_PED_RUNNING(ped)` -> RUN; `IS_PED_SPRINTING(ped)` -> SPRINT. Speed for
   the replay: `GET_ENTITY_SPEED(ped)` (m/s) sampled while the state holds; record the heading from the
   transform the mod already records. Optional: `GET_PED_CURRENT_MOVE_BLEND_RATIO(ped, &cur, &des)` (one call
   for both ratios; pointers in cells 2 and 3).
5. Do **not** use IS_PED_ON_FOOT, GET_VEHICLE_PED_IS_ENTERING, GET_SEAT_PED_IS_TRYING_TO_ENTER,
   IS_PED_GETTING_INTO_A_VEHICLE (unchecked component reads). IS_PED_SHOOTING / JUMPING / FALLING / CLIMBING /
   SWIMMING / STOPPED are safe but blind on a ped without col 0x25 (street peds far from the player, per the
   notes): record them, but treat "false" as "unknown" when the component is absent (the mod can test
   `0x4FA1860(id)` by memory and store "component absent").
6. Changing states: write a state only when it differs from the previous sample; store {tick, state,
   position, heading, speed, vehicle handle (as the mod's track index), seat}.

### 3.2 Playback per state (stand-ins are the mod's own peds: mission entities with all components)
- **IDLE**: `TASK_STAND_STILL(ped, timeMs)` (or `TASK_PAUSE(ped, timeMs)`); unfreeze, collision on. Heading
  via `TASK_ACHIEVE_HEADING(ped, radians, timeoutMs)` if it changed.
- **WALK / RUN / SPRINT toward a point**: `TASK_GO_TO_COORD_ANY_MEANS(ped, Vector3 target, speed, 0, false,
  0, 0.f)` with the recorded speed (1.0 walk, 2.5-3.0 run, inferred from GTA V's move speeds; use the recorded
  GET_ENTITY_SPEED instead of guessing); re-issue when the recorded target moves more than a few metres or the
  ped reaches it. For a straight line without the navmesh: TASK_GO_STRAIGHT_TO_COORD, whose parameters are a
  **packed block**, not cells (verified from the core 0x44E7260 reading at +0x14, +0x18, +0x1C, +0x24):
  `args+0x00` Vector3 target (x +0, y +4, z +8); `+0x10` float speed; `+0x14` int timeoutMs (-1 = none);
  `+0x18` byte bool (inverted into task+0x2FD); `+0x1C` float (task+0x2F4); `+0x20` float (used when the
  second vector is zero); `+0x24` Entity (16 bytes; an entity to go to instead of the point; null = use the
  point); `+0x34..0x3F` not read; `+0x40` Vector3 (if not all zero: 0x125BEF0(&target, &v)); `+0x50` int.
  To call it, write those bytes into 12 consecutive cells with `Cells::p()` of packed qwords. Inferred
  meaning of every field but the positions; test with a dev command before relying on it.
- **IN_VEHICLE**: `SET_PED_INTO_VEHICLE(ped, vehicle, seat)` with the recorded seat (-1 driver, n passenger;
  -2 = any free seat when the exact one is taken). Nothing happens if the seat is occupied or the vehicle is
  not enterable, so check with `IS_PED_IN_VEHICLE(ped, vehicle, false, false, false)` next tick and retry
  with -2. When the stand-in was teleported by the mod it must first be warped out of any vehicle:
  `_WARP_PED_OUT_OF_VEHICLE(ped)` (instant, safe). To animate the exit instead: `TASK_LEAVE_ANY_VEHICLE(ped, 0, 0)`.
  While seated, the mod's pose override must not fight the seat animation: either keep posing the body (the
  game's seat idle under it) or stop overriding and let the game animate, with the vehicle driven as now.
- **RAGDOLL / DEAD**: `SET_PED_CAN_RAGDOLL(ped, true)` then `_FORCE_PED_DEATH(ped, killerOrNull, weaponKey)`
  (the game's own kill: it starts the death/ragdoll task), and let the body fall; freeze it
  (`FREEZE_ENTITY_POSITION(ped, true)`) once the recorded body comes to rest, or keep posing it (current
  behaviour). For a living ragdoll (knocked down) without death: SET_PED_CAN_RAGDOLL(true) plus the pose
  override already produces it in the current build (inferred; the mod has CAN_RAGDOLL).
- Every command native above is a one-shot; none needs calling per frame. Re-issue a task only when the
  recorded state segment changes.

## 4. World cleanup notes (C)

**DISABLE_AMBIENT_ROAD_POPULATION(p0, p1)** (what the mod calls NO_ROAD_POPULATION / ROAD_POPULATION), verified:
- per script: the calling thread's token is stored with {p0, p1} in the list at 0x7F4AC80 (8-byte records),
  so the disable lasts as long as that script and ENABLE removes it again (when the list becomes empty the
  one-shot byte 0x7F563AD is set).
- **p1 = true also removes what the road population already made**: 0x30FCEC0 (every population area in the
  list at 0xA951D00 -> 0x30F42B0) and then, from the same one-shot, 0x3108940 destroys the chain at 0x7F4AC48
  whose destructor (0x3106B10) deletes **two peds per record** by their ids through the ped removal 0x124D700.
  These are the population manager's own peds: mission entities are not in that chain (inferred from the
  structure; the deletion is by the record's stored ids, not by area).
- So "disable(true, true)" clears the ambient road peds of the whole map at once (not only the clip's area),
  and keeps them from coming back while the mod's thread lives; the density multipliers stay needed for
  scenario peds, vehicles and parked cars (the mod's `noPopulationNow`).

**CLEAR_AREA(pos, radius, flags)**: flags is a 64-bit value; the core 0x1D17C90 runs these passes (verified
structure, inferred meaning where marked):
- bit 8 set -> 0x3119E00: **vehicles**. Walks the global vehicle list (0xA4A82D0+0x1F68, count 0xA4AA234);
  for each vehicle that is a real vehicle (0x6CA320) and not flagged (0x4FF8F50: vehicle col 0x0D `+0x6A0`
  bit 3), **not the player's** (0x138B9E0: the player ped's col 0x33 `+0x10A0 -> +0x3D30`), not in the
  global keep list (0xC60560 on 0x99AAD30), **not a mission entity** (`(ent+0xE8) & 0x380000 == 0x180000`),
  and not of the kind `(ent+0xB4) & 0x3E == 0xE`: inside the sphere -> removed by 0x311A040, which calls
  0x9EA7E0 (DELETE_VEHICLE's removal) on the vehicle and its occupants' chain. So: **ambient vehicles only;
  the player's vehicle, mission vehicles and the mod's stand-ins' vehicles are kept** (verified).
- bits 11, 12-13, 22 -> a code `0x10 + bit11 + 4*(bits 12-13) + 0x20*bit22` to 0x2672ED0 -> 0x5806250 with
  the code's bits 9, 10, 11 split out, plus 0x100/0x200/0x400/0x800 set from four filter bytes that come from
  flag bits 15-18 (mask C) and bits 19-22, 29-31 (masks A/B). Meaning not decoded: four classes of
  population (inferred: peds, vehicles, parked cars, objects).
- bit 0 -> 0x1785BF0, 0x1785C80, 0x5EDB9D0, 0x5CC3030 (other managers); bit 2 -> 0x3344650; bits 14/31 ->
  0x2BFF5C0 or 0x2B02290 (interior-related, inferred).
- A second context struct (at rsp+0x40 of the core: kind dword +0x30 = 2, +0x20 = the request, +0x28 =
  a filter built from flag bits 3, 4, 5, 6 (inverted), 9 (inverted), 16, 17, 33, bit 34 (`shr r14,0x21`) and
  the four masks A = bits 19, 20, 22, 30; B = bits 19, 21, 22, 29, 31; C = bits 15..18; D = bits 24, 25, 26, 28)
  goes to 0x1C2AFE0, a generic "population records" cleanup whose option bytes +0x3A..+0x3D come from mask D
  (lanes: 0 = bit 28, 1 = bit 26, 2 = bit 25, 3 = bit 24; 0x1D18170..0x1D181B2). **With bit 24 or bit 26 set,
  byte +0x3D is 1 and 0x1C2AFE0 calls 0x3108940 (0x1C2B201), which destroys the whole road-population chain
  at 0x7F4AC48 - two ambient peds per record, by their ids through 0x124D700 - with no sphere test**; both
  bits set also set +0x3C (a second option, not read). (Verified structure; that those records are the
  ambient road peds is inferred from section 4's first paragraph.) 0x2035E20 then removes entries of the
  list at 0x8D3BE68 that are inside the sphere (what the list holds was not identified).
- What was not shown: whether any pass deletes **objects** (the mod's stand-in objects, e.g. the clip's loose
  objects) or parked cars, and the exact bits for "peds in the sphere". Until decoded, use CLEAR_AREA only
  with flags whose pass is known (bit 8 for vehicles), and delete peds/objects the way the mod does now
  (handleOf + AS_MISSION_ENTITY + DELETE_*, by IS_MISSION_ENTITY false), which is exact and keeps the mod's
  own entities.

**Recommended cleanup for a clip** (all with verified behaviour): keep the density multipliers at 0 (already),
call `DISABLE_AMBIENT_ROAD_POPULATION(true, true)` once when the editor opens (ambient road peds of the whole
map go, none come back while the mod's thread lives), `CLEAR_AREA(area centre, radius, 1 << 8)` for the
ambient vehicles of the area, and for objects the mod's own walk: `IS_MISSION_ENTITY` false -> delete. Do not
call ENABLE until the clip is closed. OPEN: whether DISABLE_... with p1 also removes parked cars (it removes
"road population", the area list; parked cars may be a different manager: bit 15-18 classes of CLEAR_AREA).

## 5. Doors

- The door system (verified): `0x686700(key)` is a hash lookup under the lock at 0x7C22980/0x7C22988 in a
  table of buckets at `0x7C22888` (count dword at `0x7C22880`), bucket = `(key >> 7) & (count-1)`, bucket
  size 0x110 = 16 fingerprint bytes (key & 0x7F) + 16 entries of 16 bytes {qword key, record*}. Record:
  `+0x22` flags (bit 1 = "forced open by player" family, inferred), `+0x2C` **dword id of the door's
  object entity** (0x54AA3E0 resolves it: a door of the door system is an entry in the object pool), `+0xEA`
  **half-float open amount** (IS_DOOR_CLOSED: |amount| < 0x005). The key is a 64-bit hash from map data,
  which the mod does not have; to find the record of an object, walk the table (under the lock, or guarded)
  and match record+0x2C against the object's id at +0x9C.
- A shop swing door that is not in the door system is still an object with physics (the pool already shows
  0..14 moving objects per second near the camera, notes). Either way: **record it as a moved object**
  (model by GET_ENTITY_MODEL, transform per tick while it moves), and replay it by freezing the existing
  object (`FREEZE_ENTITY_POSITION(obj, true)`: object path 0x3C326E5) and driving its transform with the
  mod's `setTransform`; unfreeze when the clip ends. No door-system native is needed for replay; the
  three safe door natives only read (IS_DOOR_CLOSED, GET_IS_PHYSICS_LOADED) or clear a forced-open state.
- Recording which objects moved: walk the object pool (the mod's `live(Pool::Object)`), compare positions
  (entity+0x70) between ticks, keep those that moved > 2 cm, skip `IS_MISSION_ENTITY` true ones that are the
  mod's own; model by `modelNative` (notes: the pool slot's draw handler is not the object's for objects).

## 6. Open questions

1. Does a street ped near the player have col 0x25? The notes say no for the peds that crashed
   FORCE_PED_AI_AND_ANIMATION_UPDATE; IS_PED_SHOOTING etc. depend on it. Test in game: read `0x4FA1860(id)`
   for a few near peds. If absent for all ambient peds, shooting/jumping/falling detection needs another
   source (e.g. the task tree, col 0x40).
2. TASK_GO_STRAIGHT_TO_COORD's packed block and TASK_FOLLOW_NAV_MESH_TO_COORD's parameters: verify with a dev
   command (one ped, one call, log whether it walks).
3. The four population classes of CLEAR_AREA (bits 15-22, 29-31) and whether any pass removes objects or
   parked cars: needs 0x5806250 and 0x50CB0E0 read.
4. Seat numbering for TASK_* natives that take a seat (TASK_ENTER_VEHICLE, TASK_SHUFFLE_TO_NEXT_VEHICLE_SEAT):
   assumed the same as SET_PED_INTO_VEHICLE (-1 driver).
5. Whether DISABLE_AMBIENT_ROAD_POPULATION(true, true) removes parked cars and scenario peds (not read).
6. PLAY_ENTITY_SCRIPTED_ANIM's struct and a safe way to play a clip on a ped (the only animation-playing
   native in the table): needs the struct layout; until then the pose override stays.
7. The object that "moved" might be the game's own debris (a broken prop, a knocked bin): the mod should
   only replay objects whose model is not a fragment/debris (test in game).
