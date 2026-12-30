# Particle effects (ptfx) in build 1.0.2.1: how to record and replay them

Research report, 2026-12-22. Read-only analysis of `game_scarlett_master.exe` (Xbox Series 1.0.2.1); all addresses are RVAs
(`game+…`). Each statement is marked **[V]** (seen in the disassembly, instruction quoted) or **[I]** (inferred from the
code shape, other builds, or the native DB). Tools: `tools/exe_tool.py` and my own scripts kept next to this report
(`db.py`, `t.py`; `t.py f <rva>` prints an annotated listing with the rip-relative targets resolved).

---

## 0. Verdict

**A generic record/replay of particle effects is feasible, with one hook.**

- Every effect the engine starts (script, weapon, impact, deferred starts) ends in one function, **`game+0xB6C9D0`
  ("rule Start")**: 217 call sites in 217 functions (108 `call` + 109 tail `jmp`) **[V]**. 214 of them create the rule in the
  same function; the other 3 are restart paths (the per-frame update `0x397460`, `0x511D60`, `0x60A3F0`) **[V]**.
- A rule is a 0x10A0-byte object that holds everything needed to replay the effect: the effect definition (name hash at
  `def+0x230`), the final world matrix (`+0x210`..`+0x24F`, built inside Start), the scale (`+0x35C`), axis-invert flags
  (`+0x388`), user parameters (`+0x3B0..`), the attached entity (`+0x400`/`+0x424`) **[V]**.
- Rules live in a pool of 511 slots that is walkable from the outside (`[game+0xA92EA38]`, stride 0x10A0, allocated bitmap
  in the header at `[game+0xA92EA20]+0x440`) **[V]** — a polling recorder like the one for explosions is possible too.
- The asset of an effect is found by walking the loaded-asset registry (`[game+0x7BBC048]`, hashes at `[game+0x7BBBC40]`)
  **[V]**; the effect name alone is what the start natives look up, across all loaded assets **[V]**.
- The six start natives are identified with full parameter lists (rotation in **radians**, last int = **seed**) **[V]**.
- Muzzle flashes: weapon effects are started through the same rule/Start path (weapon-info fx lists, fx slot 0x74, fx
  functions `0x338A110`/`0x338A1A0`, `0x3384D50`, …) **[V]**; which of them is the muzzle flash is data, not code **[I]**.
- Blood is **not** particles: the blood natives feed a per-ped "damage decal" state and a decal queue **[V]**. Bullet
  decals: not resolved (the decal system is separate; a `ptxu_Decal` updater exists in the binary, so impact effects can
  carry their own decals **[I]**).

Not found / open: the rotation order used by the natives (needed to turn a recorded matrix back into Euler angles), the
central "add decal" function, the explosion-type table (optional item, not researched).

---

## 1. The path every effect takes

```
 script:  USE_PARTICLE_FX_ASSET ──► [game+0x92D793C] = assetHash            (core 0x3C21790)   [V]
          START_* (6 natives, §2) ──► 0x3C22EE0 / 0x3C220E0 ──► 0x29E84E0 ──► 0x2985040
                                                                 │
 engine:  0x58310 FindOrCreateRule(key24, fxName, &created, 0, 0, seed)  ◄─┘   (127 call sites)      [V]
            └► 0x2983F50 ─► 0x18AC660 (def by name in all loaded assets) ─► 0x2983CD0 ─► 0x4ADEAF0 ─► 0x7B8090 (pool alloc) ─► ctor 0x7B81E0(rule, def, seed)
          0x108D5B0 CreateRuleByName(fxName, seed)                               (88 call sites)      [V]
            └► same lookup, then 0x2983CD0 (no key table)
          set transform: 0x4E911F0 / 0x4E90590 / 0xB6C670 / 0xD507D0 / 0x1180580  (§4)
          set params:    0x4E90390(rule, paramHash, value), 0x4E90470(rule, &colour)
          START:         0xB6C9D0(rule)                                           (217 sites)         [V]
            ├─ 0x50A73A0(rule, 1): compose final world matrix → +0x210..+0x24F  (copy kept at +0xA80, +0x250)
            ├─ 0x4AD8960 / random: lifetime roll → +0x360 (range def+0x80..+0x84)
            ├─ [rule+0x2C3] = 1 (state "started"), [+0x2A4]=0, [+0x2B0]=0, [+0x3C0] |= 4   (+0x42A = 1 is set by the script path before Start)
            ├─ 0x50EC380(rule): copies the final matrix (+0xA80..) into a per-buffer state slot at +0xCD0 + idx×0x1E0
            │   (idx = byte at [game+0xA943AB0]; 0x16A bytes cleared by 0x5F40560)
            └─ for each sub-rule of the effect: 0x53D0400(sub+0x1E0)
 per frame: 0x397460(rule): state 0 → Start (deferred start); state 1 → 0x70C80 (stop sub-rules); state ≥2 → sub vt[3]
```

Evidence for Start being the funnel **[V]**: `callers`/`jmps` on `0xB6C9D0` → 108 + 109 sites, 217 distinct pdata functions;
214 of these also call `0x58310`, `0x108D5B0`, `0x2983CD0` or `0x7B8090`. The three that do not are `0x397460`
(`cmp byte [rsi+0x2c3],0; je 0x3974cc` → `call 0xb6c9d0`), `0x511D60`, `0x60A3F0`.

The rule is created before the transform is set, so **the hook must read the rule after the original Start has run** (the
final matrix is composed inside Start).

"One rule per key": keyed callers only Start when the rule was newly created (`cmp byte [rsp+0x3f],1; jne ret` in
`0x195780`, `0xD50700`, `0x3390EE0`, …) **[V]**; the key's third qword is an "fx slot" (`bone + 0x74` for weapon-fire
effects in `0x338A1A0`, `index + 0x22` for weapon impacts in `0x1953E0`, a script slot id for scripts) **[V]**. So the
same effect is not restarted while the previous one lives; recording Starts therefore records exactly what was shown.

---

## 2. The natives

Script cells are 8 bytes; an `entity` and a `vector3` take **two** cells (16 bytes) (`SET_ENTITY_VELOCITY`: `vmovups
[rax]` for the entity, `[rax+0x10]` for the vector) **[V]**.

### 2.1 State and asset

| Native | Id | Handler → core | What it does |
|---|---|---|---|
| USE_PARTICLE_FX_ASSET | 3DCB22ED5EF24F80 | 0x3C18490 → 0x3C21790 | `mov dword [game+0x92D793C], esi` **[V]**. **One-shot**: both start cores reset it (`mov dword [game+0x92D793C],0` at 0x3C22FEE and 0x3C22219) **[V]**. The hash itself is only tested for zero (0x29E84E0 `test ebp,ebp`); the effect is looked up **by name in every loaded asset** (0x18AC660 → 0x55B39D0) **[V]**. With 0 the engine asks 0x405A270 for the asset bound to the calling script and falls back to the asset `default` (joaat `E4DF46D5`; `0x405A330(out, script, 0xE4DF46D5)`); if that is not found the start fails **[V]**. |
| REQUEST_NAMED_PTFX_ASSET | 43F2B1700D4DCAC4 | 0x4469F80 → 0x446BB40 | looks the asset up in the hash table `[game+0x7BBAA28]`/`[game+0x7BBAA18]`, builds a request (0x29E8800) and registers it with the resource system (`call [rax+0x98]`) **[V]**. |
| HAS_NAMED_PTFX_ASSET_LOADED | 6EC70A299A448D0D | 0x4469640 → 0x446CA30 | `0x2983B20(asset)` ≠ 0 = loaded; walks the registry (§6) **[V]**. |
| REMOVE_NAMED_PTFX_ASSET | 61E37E5D0DF7997D | 0x4469D90 → 0x446BED0 | releases the request **[V]**. |
| SET_PARTICLE_FX_OVERRIDE | 6163816A418EE5E9 | 0x3C15A00 → 0x3C248B0 | table at `[game+0xA9246F0]`, read by 0x58310 and 0x108D5B0 through 0x7B9250(name) → `[rec+4]` **[V]**. |
| RESET_PARTICLE_FX_OVERRIDE | 0818D210D8B4C254 | 0x3C11E80 → 0x3C28AF0 | removes the entry **[I]**. |
| SET_PARTICLE_FX_NON_LOOPED_COLOUR | 9A885CA49F47A412 | 0x3C168C0 → 0x2984F80 | `[game+0x7BBCCCC/D0/D4] = r,g,b` **[V]**. |
| SET_PARTICLE_FX_NON_LOOPED_ALPHA | 58FD9315175CA6C7 | 0x3C16870 → 0x2984FA0 | `[game+0x7BBCCD8] = a` **[V]**. These pending values (also a pending scale at 0x7BBCCDC and an evolution colour at 0x7BBCCE0..) are consumed by 0x2984DD0 (→ `0x4E90470` colour into `+0x300`, alpha into `+0x30C`, scale into `+0x35C`) which only the **void** start family calls (0x2984C40, reached from 0x3C220E0) **[V]**; the int family does not apply them **[V]** (no reference). |

### 2.2 Start natives (all in this build; names from the VISE native-map catalog)

| Handler | Id | Cells | Core | Effect | Returns |
|---|---|---|---|---|---|
| 0x3C16E50 | **GRAPHICS::_START_PTFX_LOOPED_AT_COORD** (98DF1D7AC33CD18C) | 11 | 0x3C230B0 → 0x3C22EE0 | at coord | int = script slot id |
| 0x3C16F00 | **GRAPHICS::_START_PTFX_LOOPED_ON_ENTITY_BONE** (4F8D9BFB6F7973B3) | 14 | 0x3C23010 → 0x3C22EE0 | on entity, bone | int |
| 0x3C16FD0 | **GRAPHICS::_START_PTFX_LOOPED_ON_ENTITY** (5841BD5608DDAE5F) | 13 | 0x3C22E40 → 0x3C22EE0 | on entity (bone −1) | int |
| 0x3C178A0 | **GRAPHICS::_TRIGGER_PARTICLE_FX_NON_LOOPED_AT_COORD** (AEF262DAD70A4BA1) | 11 | 0x3C222E0 → 0x3C220E0 | at coord | void (`mov qword [rax],0`) |
| 0x3C17950 | **GRAPHICS::_START_PARTICLE_FX_NON_LOOPED_ON_ENTITY_BONE** (57CE79C1E5D77DA6) | 14 | 0x3C22240 → 0x3C220E0 | on entity, bone | void |
| 0x3C17A30 | **GRAPHICS::_START_PARTICLE_FX_NON_LOOPED_ON_ENTITY** (ECCBF9DEA3198DF7) | 13 | 0x3C22040 → 0x3C220E0 | on entity | void |

Parameter lists, as the handlers read the cells **[V]** (0x3C16E50, 0x3C16F00, 0x3C16FD0):

```
at coord       ( int fxName, vector3 pos, vector3 rot, float scale, bool bX, bool bY, bool bZ, cell p8 (not read), int seed )
on entity      ( int fxName, entity e, vector3 offset, vector3 rot, float scale, bool bX, bool bY, bool bZ, cell p8 (not read), int seed )
on entity bone ( int fxName, entity e, int boneIndex, vector3 offset, vector3 rot, float scale, bool bX, bool bY, bool bZ, cell p8 (not read), int seed )
```

- Cell reads at +0,+8,+0x18,+0x28,+0x30,+0x38,+0x40,+0x50 (at coord): `mov ecx,[rax]` (fxName), `vmovups [rax+8]`
  (pos), `vmovups [rax+0x18]` (rot), `vmovss xmm3,[rax+0x28]` (scale), `mov ebx,[rax+0x30]`, `r11d=[rax+0x38]`,
  `r10d=[rax+0x40]` (the three `test r,r; setne` bools), `mov r9d,[rax+0x50]` (seed). The cell at +0x48 is never read
  **[V]** — pass 0.
- **rot is in radians**: 0x1180580 (Euler → rotation matrix) range-reduces with the constant 2/π (`[game+0x6159C48] =
  0.63662`: `vmulss xmm2,xmm1,xmm0` → `vcvttps2dq`), no π/180 anywhere **[V]**.
- **The last int is a seed**: it reaches the constructor as `r8d` (`0x7B8090: mov r8d,edx; mov rdx,rcx; call 0x7b81e0`),
  where `test edi,edi; cmovne ecx,edi` overrides the default seed taken from a global counter (`lock xadd
  [game+0xA92EA50]`) **[V]**. Pass 0 for a random seed.
- Scale is clamped to [0, 50] (`vminss xmm0,[game+0x6159C64]=50.0`; `vcmpltss … 0` → `vandnps`) **[V]**.
- bools bX/bY/bZ become axis-invert bits 1/2/4 in `[rule+0x388]` (`or r15b,2`, `lea eax,[rcx+4]`, `mov [rbx+0x388],al`
  in 0x2985040); 0x50A73A0 negates the corresponding matrix column **[V]**.
- Which family is which **[I]**: the **int** family goes through 0x58310 and rejects effects whose `def+0x50 ≠ −1`
  (`cmp [rax+0x50],-1; setne al; xor dl,1; test al,dl; jne fail` in 0x2983F50); the **void** family goes through
  0x108D5B0 and requires `def+0x50 ≠ −1`, and applies the pending colour/alpha/scale. By GTA V's naming that is the
  LOOPED family (int, handles for STOP/REMOVE/SET_…_LOOPED_*) and the NON_LOOPED family (void). No network code was
  found in either (the virtuals at vtable+0x220/+0x228 are empty stubs `ret` at 0x4380) **[V]**.
- The handle family: `GRAPHICS::STOP_PARTICLE_FX_LOOPED` F774ECC4DD68F0C5 (0x3C17540 → 0x3C22590, `0x2985450(id,0)`),
  `GRAPHICS::REMOVE_PARTICLE_FX` 863676D6BA6A670A (0x3C114D0 → 0x3C296C0, `0x2985450(id,1)`), `GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST`
  9E1770D5622A500A (→ 0x2985470), `GRAPHICS::SET_PARTICLE_FX_LOOPED_SCALE` 672F6C48E561E3F2 (→ 0x2985630: slot → rule handle →
  `movss [rax+0x35c],scale` clamped), `GRAPHICS::REMOVE_PARTICLE_FX_IN_RANGE` 359DC497784A6FA1 (→ 0x1785AC0(pos, radius)) **[V]**.
  The second bool of STOP/REMOVE is not read by the handler **[V]**.
- `GRAPHICS::_SET_VOLUME_RENDER_SETTINGS` (0x992FCF3F04AF2EBD, 0x3C16A10, 12 args) is **not** a start native: its core 0x3C23310 takes an enum 1..6 and a
  manager at `[game+0x9AAE570]`; it never touches 0x92D793C or the ptfx manager **[V]**.

Script-side engine call (what the natives end in) **[V]**:

```
void* 0x29E84E0( result* r /*16+ bytes: vtable at +0 (0x690F550), slot id at +0x10*/,
                 u32 fxName, u32 assetHash /*only tested for 0*/, entity* e /*0 = at coord*/,
                 int boneIndex /*-1 = none*/, float3* pos /*16 B*/, float3* rot /*16 B, radians*/,
                 float scale, bool bX, bool bY, bool bZ, int seed )
int   0x2985040( u32 fxName, entity* e, int bone, float3* pos, float3* rot, float scale, bool bX, bool bY, bool bZ, int seed )
```
0x2985040 allocates a script slot (0x2985260), builds the key `{0x1ffff, 0x10000000, slotId}`, calls 0x58310, and on
success attaches (`0x4E90590`) or sets the world matrix (`0x4E911F0(rule,&pos,&identityMatrix)`, `[rule+0x400]=2`), sets
offset (`0xD507D0`), Euler rotation (`0x1180580`), axis bits, scale, then Start.

---

## 3. Hook points (candidates)

| Function | Signature | Sites | What you get there |
|---|---|---|---|
| **0xB6C9D0 Start** | `void __fastcall (rule*)`, no stack args, result unused by callers | **217** (108 call + 109 jmp) in 217 functions | the finished rule: name hash, matrix, scale, flags, attach, params — **the recording hook** |
| 0x58310 FindOrCreateRule | `(key24* rcx, u32 fxName edx, bool* created r8, u8 r9, bool stack, int seed) → rule*` | 127 | fxName + key, before the transform is set |
| 0x108D5B0 CreateRuleByName | `(u32 fxName ecx, int seed edx) → rule*` | 88 | name, before transform |
| 0x4E90590 AttachToEntityBone | `(rule*, entity*, int bone, u32 flags, bool)` → 0x4E90900 | 158 | **entity pointer + bone index** of an attached effect (the rule only keeps the entity *id* at +0x424) |
| 0x4E911F0 SetWorldMatrix | `(rule*, float3* posInOut, matrix34* m)` | 87 | matrix written to +0x190 |
| 0x4E90390 SetUserParam | `(rule*, u32 paramHash, float value)` | not counted | named parameters (values are bytes at +0x3B0+i) |
| 0x397460 RuleUpdate | `(rule*)` | 10 | per-frame state machine; could observe "stopped" |

Suggested: hook **0xB6C9D0** (primary) and **0x4E90590** (to capture entity/bone); optionally poll the pool (§7) as a
safety net, like `watch()` does for explosions. Start reads no TLS itself **[V]** (its callees 0x50A73A0, 0x4AD8960,
0x50EC380, 0x53D0400 take only the rule), but the keyed path around it uses a reader lock and TLS flags
(`[tls+0x860/0x861]`, `[game+0x7BBCC98]`), so treat it like the explosion hook: record under `__try`, queue under a
mutex, return the original's `rax`.

---

## 4. Rule object (0x10A0 bytes), offsets seen in code

| Offset | Meaning | Evidence |
|---|---|---|
| +0x000 | pointer to the effect definition (`def`), refcount at `def+0x10` | ctor 0x7B8656 `mov [rsi],rbx; lock inc [rbx+0x10]` **[V]** |
| +0x008..+0x184 | 32 slots of 0xC bytes, one per sub-rule (u16 0xffff init) | ctor; `lea rdi,[rsi+8]; add rdi,0xc` in 0x397460 **[V]** |
| +0x190..+0x1BF | matrix A (world matrix of the attachment, or identity) | 0x4E911F0 `vmovups [rcx+0x190],ymm0/[rcx+0x1b0]` **[V]** |
| +0x1C0 | A's translation | 0x4E911F0 `vsubps xmm0,xmm0,[rcx+0x1c0]` **[V]** |
| +0x1D0..+0x1FF | rotation matrix (from Euler 0x1180580, or copied by 0xB6C670) | **[V]** |
| +0x200..+0x20F | offset position | 0xD507D0 `vmovaps [rcx+0x200],xmm0` **[V]** |
| +0x210,+0x220,+0x230 | **final world rotation rows** (3×16 B) — written inside Start | 0x50A73A0 `vmovaps [rcx+0x210],xmm0` … **[V]** |
| +0x240..+0x24F | **final world position** — written inside Start | 0x50A73A0 `vmovaps [rcx+0x240],xmm7` **[V]** |
| +0x250..+0x27F, +0x280.. | previous-frame copies (used for a "moved" test, `or [rsi+0x3c0],2`) | 0x50A73A0 **[V]** |
| +0x2A0 | random seed | ctor **[V]** |
| +0x2C3 | state: 0 new, 1 started, 2/3 updating | 0xB6C9D0 `mov byte [rsi+0x2c3],1`; 0x397460 **[V]** |
| +0x300 | colour override (xyz; w kept) | 0x4E90470 `vblendps …,[rcx+0x300],8` **[V]** |
| +0x30C | alpha override | 0x2984E46 `vmovss [rsi+0x30c],xmm0` **[V]** |
| +0x35C | **scale** (clamped 0..50) | 0x2984D8A, 0x2985630 **[V]** |
| +0x360 | lifetime roll (def+0x80..+0x84) | 0xB6C9D0 **[V]** |
| +0x388 | axis-invert bits: 1 = X, 2 = Y, 4 = Z | 0x50A73A0 `test al,1/2/4` → column negation **[V]** |
| +0x3B0..+0x3B9 | user parameters, one byte each (0..255), index = position in the def's param list (the ctor zeroes 0x3B0..0x3B9; an index ≥ 12 would run into the flags dword at 0x3BC — not seen) | 0x4E90390 `lea rax,[rsi+rax+0x3b0]; mov [rax],cl`; ctor 0x7B83F5 **[V]** |
| +0x3BC | flags dword (bits 0x40 during creation, 0x20 attached, …) | 0x2983F50, 0x4E90BE9 **[V]** |
| +0x3C0 | flags byte (|= 4 in Start, |= 2 when moved) | 0xB6C9D0 **[V]** |
| +0x3A0 | evolution colour | 0x2984EB5 **[V]** |
| +0x400 | 1 = attached to an entity, 2 = at world coords | 0x4E9090C, 0x2985162 **[V]** |
| +0x424 | id of the attached entity (`[entity+0xA0]`) | 0x4E90963 `mov [rdi+0x424],r14d` **[V]** |
| +0x42A | set to 1 at Start by the script path | 0x29851E3 **[V]** |
| +0xA80..+0xAAF | copy of the final matrix made in Start | 0x50A739F/0x50A7519 **[V]** |
| +0xC3C | zeroed in Start | 0xB6CAA8 **[V]** |

Transform setters **[V]**: `0x4E911F0(rule, float3* pos, matrix34* m)` → A = m, pos = m.pos − A_old.pos;
`0xB6C670(rule, matrix34* rot_and_pos /*0x40 B*/)` → +0x1D0..+0x20F directly; `0xD507D0(rule, float3*)` → +0x200;
`0x1180580(rule, float3* eulerRadians)` → +0x1D0. Composition in 0x50A73A0: `final.rot = A.rot × R`,
`final.pos = A.pos + A.rot × (R.pos + [+0x2F0])`.

Attach **[V]**: `0x4E90590(rule, entity, bone, flags, bool)` → `0x4E90900(rule, entity, bone, &{&boneIdx, 1}, flags, bool)`
sets `+0x400 = 1`, `+0x424 = [entity+0xA0]`,
registers the rule in a per-entity table (`[game+0x87598C0/8]`, records `{ruleHandle, entityScriptHandle, cap, count,
handles[10], …, boneIndex at +0x38}`) via 0x52303E0; the bone index lives in that record, not in the rule.

---

## 5. The effect definition (`def`, pointed to by rule+0)

| Offset | Meaning | Evidence |
|---|---|---|
| +0x10 | refcount | ctor 0x7B8659 **[V]** |
| +0x28 | pointer, refcount at +0x18 | ctor 0x7B8660/0x7B8669 **[V]** |
| +0x38 | array of sub-rule pointers; +0x40 u16 count | 0x397460 `mov rax,[rax+0x38]; movzx ecx,word [rax+0x40]` **[V]** |
| +0x48 | user-parameter list `{ptr array, u16 count at +8}`, entries 0x18 B with a u32 name hash at +0 | 0x4E90390/0x4E90430 `cmp [rcx],r8d; add rcx,0x18` **[V]** |
| +0x50 | **class**: −1 = "keyed/looped-capable", otherwise "one-shot" | 0x2983F50 vs 0x108D5B0 **[V]**, meaning **[I]** |
| +0x78, +0x7C | lifetime range (also 0x4AD8960) | 0xB6CA31/0xB6CA39 **[V]** |
| +0x80, +0x84 | second range used for the lifetime roll | 0x4AD8D8 **[V]** |
| +0x230 | **effect name hash** (after the override table) | 0x298400C `cmp dword [rax+0x230],ebp` (ebp = fxName); 0x2984916 **[V]** |

A def is an entry of its asset's rule list (§6): one def per (asset, effect) pair, shared by all rules of that effect.
Known user-parameter name: `F997622B` = joaat `"speed"` **[V]** (string table in the exe). Others seen in the impact
helper (`FDAFB23B`, `35369828`, `431375E1`, `6CE0A51A`, `EA0151DC`, `A2E41EBA`, `B19506B0`) have no string in the exe
(names live in the asset data) **[V]**.

---

## 6. Asset registry (how to get the asset of a def)

- Loaded-asset bitmaps: `[game+0x7BBBC00/08/10/18]` ("registered") minus `[game+0x7BBBC20/28/30/38]`; slot = group×64 +
  bit, 4 groups → ≤ 256 assets; `0x55B39D0(fn)` iterates them (`andn rbx,[0x7BBBC20],[0x7BBBC00]`, `tzcnt`) **[V]**.
- Asset name hashes: `*(u32*)( [game+0x7BBBC40] + 8 + 4*slot )`; asset objects: `*(void**)( [game+0x7BBC048] + 8 + 8*slot )`
  (0x2983BD0: `mov edx,[rdx+rax*4+8]`, `mov rax,[r9+rax*8+8]`) **[V]**.
- Each asset object: `+0x28` → rule list `{ +0x20: u32 sorted name hashes, +0x28: u16 count, +0x30: def pointers }`
  (0x2983BD0 binary search) **[V]**.
- So `def → (assetHash, effectHash)`: walk the loaded slots, for each asset walk its def pointers. Cache the result per
  def pointer (defs are refcounted; rebuild the cache when a pointer is no longer found).
- Per-slot `u16[256]` at `[game+0x7BBB9E0]` (0x55B39D0 passes its value to the callback) — purpose not determined **[I]**.

---

## 7. The list of active effects (rule pool)

| Item | Value | Evidence |
|---|---|---|
| objects base | `[game+0xA92EA38]` | 0x7B818D `mov rcx,[game+0xA92EA38]`, `imul rax,rsi,0x10a0` **[V]** |
| stride | 0x10A0 | `imul rax,rax,0x10a0` in 0x4E40400 **[V]** |
| count | 511 usable (byte size 0x212F60 = 511 × 0x10A0; bitmap has 512 bits) | 0x4E98420 `lea rdx,[rax+0x212f60]` **[V]** |
| header | `[game+0xA92EA20]`, 0x4C0 bytes: u16 generation map at +0 (512), **allocated bitmap at +0x440 (8 qwords)**, "hidden/locked" bitmap at +0x480 (8 qwords) | 0x7B8090, 0x4ADE380 (frees 0x4C0 / 0x980 / 0x212F60) **[V]** |
| rule by handle | `0x4E40400(handle)` → rule* or 0 (`bt [hdr+(idx>>6)*8+0x440],idx`) | **[V]** |
| handle by pointer | `0x4E98420(rule)` → handle = idx \| gen<<16 | **[V]** |
| the engine's own walk | 0x4F11D80: `r15 = ~hdr[+0x480+8q] & hdr[+0x440+8q]`, `tzcnt`, idx = bit + 64·q | **[V]** |
| other globals | `[game+0xA92EA28]` index array (0x980 B), `[game+0xA92EA40]`, `[game+0xA92EA48]` | 0x4ADE380 **[V]** |

A poller: `hdr = *(byte**)(base+0xA92EA38-0x18)` (= `[game+0xA92EA20]`), `objs = *(byte**)(base+0xA92EA38)`; for q in
0..7, `m = *(u64*)(hdr+0x440+8q) & ~*(u64*)(hdr+0x480+8q)`; for each bit b: slot i = 64q+b, rule = objs + i×0x10A0.
"Allocated" = created and not yet freed; the manager's update (0x4ADEB10–0x4ADF234, uses 0x4E40400 heavily) frees
finished rules **[I]**.

Key → rule table (for the keyed family): entries 0x20 B `{key[24], ruleHandle u32 +0x18, valid +0x1C, flag +0x1D,
nameLo +0x1E}` at `[game+0x7BBCC60]` (mask `[game+0x7BBCC58]`, lock `[game+0x7BBCC98]`, slot pool
`[game+0x7BBCC80/88/94]`) **[V]**. Script slots: `[game+0x7BBCCC0]`, 0x28 B records (ids 1..128; `+0x20` id, `+0x24`
lock, `+0x25` stop/remove flag), 0x2985260/0x2985320/0x2985450 **[V]**.

---

## 8. Recording design (proposed)

**Hook Start (0xB6C9D0)**; call the original first, then snapshot under `__try`:

```
struct FxCaught {
  double   t;                      // nowSec()
  uint32_t asset, effect;          // effect = [def+0x230]; asset via §6 (resolve on the worker, not in the hook)
  uint8_t  cls;                    // [def+0x50] == -1 ? LOOPED : ONESHOT
  float    rot[9], pos[3];         // rule+0x210..+0x23F (rows), rule+0x240
  float    scale;                  // rule+0x35C
  uint8_t  axis;                   // rule+0x388
  uint8_t  attached;               // rule+0x400 == 1
  uint64_t entity;                 // from the attach hook (0x4E90590), 0 if at coord
  int      bone;                   // from the attach hook
  float    offset[3], lrot[9];     // rule+0x200, rule+0x1D0 (bone-relative placement, for attaching to a stand-in)
  uint8_t  params[12];             // rule+0x3B0..+0x3BB (only the first `count` of the def's param list are meaningful)
  float    colour[3], alpha;       // rule+0x300, rule+0x30C when overridden (flag dword +0x3BC/…: check before use)
  uint32_t seed;                   // rule+0x2A0
  void*    rule;                   // to pair with the attach hook and the pool poller
};
```

- In the hook only copy POD fields (≤ 0x80 bytes) and push to a mutex-guarded vector (cap 4096, as `fx::take`).
- Resolve `def → asset` and `entity ptr → the mod's entity` on the worker each tick (the mod already maps pointers to
  its tracks). Filter by distance from the camera using `pos`.
- Attach hook (0x4E90590): keep a small map `rule* → {entity*, bone}` (the rule pointer is stable for the rule's life);
  the Start hook looks it up, the poller removes stale entries.
- Safety net (optional): poll the pool (§7) each tick, and for every slot that became allocated since the last tick and
  whose rule was not seen by the hook, snapshot it the same way (it will have state ≥ 1). This catches anything that
  reaches the pool without passing Start — none was found statically, so this is only a check.
- For looped effects (cls = LOOPED) also record when the rule ends (pool bit cleared or `+0x2C3` reset) so playback
  knows when to call STOP/REMOVE.

What the hook does **not** give: sub-rule state, velocities, and anything not routed through a rule (none found).

## 9. Replay design (proposed)

**By natives (recommended first):**

1. `REQUEST_NAMED_PTFX_ASSET(asset)`; wait `HAS_NAMED_PTFX_ASSET_LOADED(asset)` (the start only finds effects in
   loaded assets).
2. `USE_PARTICLE_FX_ASSET(asset)` **before every start** (one-shot).
3. One-shot (the void family; also honours colour/alpha):
   `SET_PARTICLE_FX_NON_LOOPED_COLOUR/ALPHA` when recorded; then `AEF262DAD70A4BA1(effect, pos, rot, scale, bX, bY, bZ, 0, seed)`
   / `ECCBF9DEA3198DF7(effect, entity, offset, rot, …)` / `57CE79C1E5D77DA6(effect, entity, bone, offset, rot, …)`.
   Loop-capable (the int family): `98DF1D7AC33CD18C` / `5841BD5608DDAE5F` / `4F8D9BFB6F7973B3`, keep the handle,
   `STOP_PARTICLE_FX_LOOPED(handle, 0)` or `REMOVE_PARTICLE_FX(handle, 0)` at the recorded end.
4. World effects: `pos = rule+0x240`, `rot = Euler(rule+0x210 3×3)` — **the rotation order is the open point**; until it
   is derived from 0x1180580, replay with `rot = 0` for effects whose look does not depend on orientation, or use the
   engine way (below) which takes a matrix. Attached effects: prefer `on entity bone` with the stand-in's bone and the
   recorded `offset`/`lrot`, so a muzzle flash follows the gun; fall back to world coords when the stand-in has no such bone.

**By engine call (exact matrix, experimental):** for one-shot effects only: `rule = 0x108D5B0(effect, seed)`;
`0xB6C670(rule, &m)` with `m` = 0x40 bytes `{rot rows 3×16, pos 16}` taken from rule+0x210..; `[rule+0x35C] = scale`;
`[rule+0x388] = axis`; optionally `0x4E90590(rule, entity, bone, 0, false)`; then `0xB6C9D0(rule)`. Must run
on the game's update thread (the mod's tick), not on the worker. Loop-capable effects would need a key through 0x58310
(`{0x1ffff, 0x10000000, id}` collides with script ids) — use the natives for those.

## 10. Muzzle flashes

- Weapon information carries effect lists that are started on the ped through the generic path **[V]**:
  `0x338A110(ped)`: component by `+0x9C`, flag `+0x34` bit 0, weapon object via `[handler+0x288]` → 0x4F54FA0 →
  0x4F205D0 → weapon info `rdi` with `+0x1A4` (has list), `+0x1A8` (array of 0xC-B entries `{u32 fxName, u32 boneA,
  u32 boneB}`), `+0x1B0` (u16 count); for each entry `0x338A1A0(ped, entry, 0)`.
- `0x338A1A0`: key `{pedHandle, pedPtr, 0x74}` (fx slot 0x74 = `bone + 0x74`), `0x58310(key, fxName, …)`, two bone
  positions from `0x5025B00` (the weapon fx info getter, 97 callers), a matrix from their direction and midpoint
  (0x10CCEC0), `0xB6C670`, `0x4E90590(rule, ped, 0, …)`, Start **[V]**.
- Other weapon fx functions that end in Start: 0x3384D50 (from 0x1D5DC4E), 0x3388400 (from 0xCFA647), 0x3388930 (from
  0xCFA599), 0x338ABC0 (from 0x4ED24C1/514/56F), 0x338AF90, 0x339CCC0, 0x339D2D0, 0x3371510; the weapon-impact
  helper 0x1953E0 → 0x195780 (key `{0x1ffff, listPtr, index+0x22}`, user params `speed` etc.) **[V]**.
- Weapon-fire direction with spread (0x3389D10, called from the big weapon function 0x10307E0–0x10316BD) feeds these **[V]**.
- Conclusion: muzzle flashes are ptfx rules started like everything else, so the Start hook records them **[I: the
  effect names are data]**. Verify in game by logging Starts while firing.

## 11. Blood and decals

| Native | Core | Behaviour | Evidence |
|---|---|---|---|
| APPLY_PED_BLOOD_DAMAGE_BY_ZONE 4D5D9DF525455468 | 0x4BC6910 → 0x4BEF5D0 → 0x6CF720 | ped component by `+0x9C`; four float cells `(f1, f2, f3, f4)`: `f1 > 0` is accumulated in the ped's blood state (`+0x970`, `+0x974`, `+0x97C`), `f4` is compared with `2.0` (an integer-valued type) | **[V]**; the zone enum values are not in the handler |
| CLEAR_PED_BLOOD_DAMAGE 5A5BA7E8701DD98A | 0x4BC7CA0 → 0x5E8F500 | clears that state | **[V]** |
| CLEAR_PED_DAMAGE_DECAL_BY_ZONE 1033B5D5ADC38651 | 0x4BC7D10 → 0x4BEE760(comp, zone1, zone2) | two int cells | **[V]** |
| _ADD_BLOOD_POOL 05D13387 | 0x3C04360 → 0x3C394C0 → 0x337EE50 | builds a 0x60-B request, `0x57C46D0(0,&pos,&req)` then `0x57C4360(&req)` which copies it into the staging struct at `[game+0xA9AF0F0]` | **[V]** (2 callers each) |
| _ADD_BLOOD_POOLS_FOR_PED 20317316 | 0x3C04430 → 0x3C39370 → 0x17DECC0(comp, 1) | per-ped blood pools | **[V]** |
| SET_ENTITY_NOWEAPONDECALS 7C4165E239B1A688 | 0x3C26290 | bit 21 of `[entity+0xB0]` | **[V]** |
| ADD_PETROL_TRAIL_DECAL_INFO 2FC2D1758CCAB049 | 0x3C37C30 → 0x39D2580 | decal system | **[V]** |
| REMOVE_DECALS_IN_RANGE FD6FD4BF7921A605 | 0x1785AE0 | sphere query object (vtable 0x13B2690) → `0x1785BF0` | **[V]** |
| REMOVE_DECAL D14F4477B658DFAA | 0x3C29DC0 → `0x1785BF0({type 4, id})` | command dispatcher with 6 types (jump table `[game+0x67598CC]`), 12 callers | **[V]** |

- Blood is a separate "damage decal" state on the ped plus a decal queue — **not** through the ptfx rule system **[V]**.
  To replay blood: call `APPLY_PED_BLOOD_DAMAGE_BY_ZONE` on the stand-in when the original ped's blood state changes
  (poll `comp+0x970/+0x974/+0x97C` on recorded peds); the argument meaning needs an in-game test.
- The central "add decal" function was **not** identified: `0x1785BF0` is a query/removal dispatcher; the blood pool
  request goes to a staging struct. Decal rendering (`vfx_decal_standard_new`, `vfx_proj_decal_*`) is separate **[V: strings]**.
- Bullet-hole decals: a `ptxu_Decal` updater exists in the binary **[V: string]**, so impact effects can emit their own
  decals **[I]**; if so they are replayed with the impact effect. Open.

## 12. Explosion kinds

Not researched (optional item). The existing explosion recorder is unaffected by this report.

## 13. Risks

- Start may be called from worker threads (locks/TLS around the keyed path): keep the hook minimal, SEH-guard the reads.
- The rule pointer is only valid during the call: copy in the hook, never keep it for later (except as a key in the attach map).
- Asset resolution by registry walk is O(assets × effects) — cache per def pointer.
- Replay by natives needs radians Euler; rotation order unknown → first experiment replays with `rot = 0` or the engine way.
- One-shot `USE_PARTICLE_FX_ASSET`: forgetting it between two starts makes the second look up the `default` asset.
- Effects whose asset is no longer loaded at replay time are silently not started (`0x18AC660` finds nothing) — request and check first.
- "Hidden" rules (bitmap +0x480 set) are excluded by the engine's walk; a poller should do the same.
- Particle systems created directly in the ptx layer without a rule (if any exist) would not pass Start. None was found
  statically — every fx-start helper in the weapon/impact code creates a rule — but the search was by call graph from
  the known entry points, not exhaustive over the ptx layer. The pool poller (§8) is the check for this.

## 14. Minimal in-game experiment

1. Install the Start hook (0xB6C9D0) with logging only: each Start → `t, [def+0x230], [def+0x50], pos(+0x240), scale,
   attached(+0x400), seed`, plus a count per second.
2. Fire a pistol at a wall and at a ped, and reload: expect several Starts per shot (muzzle, impact/blood, shell), each
   with the impact ones at the wall/ped position and the muzzle one attached to the player (`+0x400 = 1`).
3. Walk the asset registry once (§6) and print `(asset hash, effect hash)` per def; resolve the logged Starts to
   (asset, effect). Keep the list: these are the names the replay needs.
4. Replay one logged impact by natives: `REQUEST_NAMED_PTFX_ASSET`, wait loaded, `USE_PARTICLE_FX_ASSET`, then
   `AEF262DAD70A4BA1(effect, pos, 0,0,0, scale, 0,0,0, 0, seed)` (void at-coord) and, for a `def+0x50 == -1` effect,
   `98DF1D7AC33CD18C` + `STOP_PARTICLE_FX_LOOPED`. Both should show the effect.
5. Then test orientation: replay a muzzle flash with the recorded matrix turned into Euler with candidate orders
   (XYZ, ZYX, …) and keep the one that matches; or call `0x108D5B0` + `0xB6C670` + `0xB6C9D0` with the recorded matrix.

---

### Appendix A — how the addresses were derived

- Natives by id: `tools/exe_tool.py natives` (same scan as the mod's `scanNatives`), cached in `natives_cache.pkl`.
- Handler cores: each handler reads its cells from `[rsi]` and `call`s the core; cores are listed in §2.
- Rip-relative targets were resolved with capstone (`t.py` prints `; [game+X]`), not by hand.
- Call counts: `E8 rel32` scan (`callers`) and `E9 rel32` scan (`jmps`); function bounds from `.pdata`.
- `joaat` lookups: every string token in `.rdata`/`.data` hashed (`joaat.pkl`); `F997622B` → `speed`, `E4DF46D5` → `default`,
  `2BA79B52` → `Muzzle` (the latter appears only in the string table, not in code).

### Appendix B — globals

| Global | Meaning |
|---|---|
| game+0x92D793C | current ptfx asset (one-shot), set by USE_PARTICLE_FX_ASSET |
| game+0xA92DA40 | ptfx manager singleton (59 references); its vtable pointer is at game+0x6B16378 (vtable 0x63F9CD0) |
| game+0xA92EA20 / 0xA92EA38 | rule pool header / objects |
| game+0xA92EA50 | default seed counter |
| game+0x7BBBC00..38, 0x7BBBC40, 0x7BBC048 | asset registry |
| game+0x7BBCC58/60/80/88/94/98 | key table, key slot pool, lock |
| game+0x7BBCCC0 | script slots |
| game+0x7BBCCCC..0x7BBCD30 | pending colour/alpha/scale/evolution for the next one-shot |
| game+0xA9246F0 | SET_PARTICLE_FX_OVERRIDE table |
| game+0x87598C0/C8 | per-entity rule table |
| game+0x9AAE570 | the manager used by `GRAPHICS::_SET_VOLUME_RENDER_SETTINGS` (not ptfx) |
