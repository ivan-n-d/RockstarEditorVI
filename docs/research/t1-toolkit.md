# T1 research toolkit (build 111) — investigate the jerk from many angles, not jsync alone

> The user ran `jsync` ~100 times across builds with no change. jsync answers only ONE question: "where is the
> entity vs the recording, and its up-vector". The jerk at the animation→ragdoll transition and on player contact
> needs the OTHER questions answered. This is the suite, what each tells, and how to combine them.
> All commands go in `dev.txt` (word + args, space-separated). Log: `mods\RockstarEditor\RockstarEditor.log`.

## The symptom (root, read every session)

The body jerks **during the animation→ragdoll transition and back**, and **when the player's leg/arm/any part
contacts it**. Two distinct mechanisms likely: (a) the engine's character controller / physics fights the mod's
placement at the transition; (b) player-limb contact impulses. Investigate them separately.

## New instruments (build 111)

### `jphys <seconds> [PersonN]` — the flagship: full physics state of ONE body, every tick
Picks the watched stand-in (nearest on-foot replaying, or that Person number). Each tick logs:
- `gap dx dy dz (m)` — entity place vs recording place (jsync's question, kept for continuity);
- `up rec … body …` — the recording's up-vector vs the engine's (the upright fight);
- `vel vx vy vz (speed …)` — **the engine's actual velocity vector** (read from the physics component
  `0x50BB780` → `0x4E40A00`, verified by disassembly) + the scalar speed native;
- `frozen N rag N dead N` — **read back from the engine**, not what we set;
- `rec state N seat N` — the recording's state key at that time.
Plus apart lines: `RAGDOLL a->b` (the engine's own transition), `FROZEN a->b (we did not ask)`, `DEAD a->b`,
`VELOCITY SPIKE … (the engine pushed it)` when the velocity jumps >0.5 m/s tick-to-tick.

**Answers:** is the engine imparting velocity (the "push up at 3.5 m/s")? does it ragdoll/freeze the body despite
our flags? is the entity moved or just the pose? at exactly which clip time does the transition happen?
**Use:** `jphys 20 9` before the fall (~51 s of clip 09.11.53), watch the fall and the lying body.

### `jflags <seconds>` — flag-revert scanner across ALL stand-ins
Each tick reads frozen/ragdoll/dead of every stand-in and logs **only when one changes**. Marks
`(ragdoll although we forbid it)` when ragdoll turns on while `actor_ragdoll=0`.
**Answers:** the build-107 hypothesis "the engine returns the flags" — WHICH bodies, at WHICH times, does the
engine ragdoll/freeze/kill despite what we set? If no line appears, the flags are NOT being reverted (rule that out).
**Use:** `jflags 30` over a clip with falls and contacts.

### `jcontact <seconds>` — the player↔stand-in contact audit
Each tick, for stand-ins within 4 m of the player: distance, player speed, `HAS_ENTITY_COLLIDED_WITH_ANYTHING`,
the stand-in's velocity vector. Logs `CONTACT begins …`, per-tick while it lasts, `contact ends …`.
**Answers:** the second symptom — does the game actually register a contact when the player's limb touches the
stand-in? what velocity does the stand-in get at that moment? does it coincide with the visible jerk?
**Use:** `jcontact 30`, walk the player into/over a lying body.

## Existing instruments (keep using, they answer other questions)

| Command | Question |
|---|---|
| `jsync <s> [N]` | entity place + up vs recording, per tick; `put` line right after the write (did the place take?) |
| `jcatch <s>` | the SKELETON's bones vs the recording (is it the pose or the entity that moves?) |
| `jjerk <s> [N]` | the root bone's local + object transform each tick (the root flash) |
| `collide <s>` | does the game find ANY collision on the bodies (0 of N → collision is not it) |
| `skel [N]` | the skeleton's bones, parents, name hashes (which bones are off) |
| `hold <s>` | `SET_GAME_PAUSED` for s seconds — what goes on while the world is held (does the sim stop?) |
| `jrate` / `jslots` / `jtrace <n>` | pose-job rates per body (is the body animated every frame or at LOD rate?) |

## A/B switches (isolate the cause by turning one thing off)

| Command | What it isolates |
|---|---|
| `aplace 0` | the mod stops PLACING bodies (pose continues). Jerk stops → the placement fight is the cause; continues → the pose/engine animation |
| `nopose 1` | the mod stops writing the POSE. Jerk stops → the pose write is involved; continues → the entity placement |
| `afreeze 1` / `afreeze 0` | frozen vs unfrozen hold (the engine fights a frozen lying body differently) |
| `acollide 1` / `acollide 0` | collision on/off (does contact matter?) |
| `arag 1` / `arag 0` | ragdoll allowed/forbidden (does letting the engine ragdoll settle it?) |
| `acloth 0` | cloth feed off (hair/cloth — NOT the jerk, but keep as background control) |

## A suggested investigation run (clip 09.11.53, Person 9 falls ~53.2–53.8 s)

1. `jphys 25 9` opened at ~50 s — watch the fall: does a VELOCITY SPIKE or RAGDOLL transition line appear at the
   jerk? is the gap in the entity (placement) or does jcatch show the bones off (pose)?
2. `jflags 30` over the same — does the engine ragdoll/freeze Person 9 despite our flags? at what time?
3. `jcontact 30` — walk the player over the lying body (~54–57 s): CONTACT begins? what velocity does the body get?
4. A/B: repeat the fall with `aplace 0` then `nopose 1` — which one stops the jerk?
5. `arag 1` over the fall — does letting the engine ragdoll (Redemption's model) settle the body?

Each step answers a different question; together they localise the cause instead of re-running jsync. The fix
follows the evidence (build-111's `downNow` transition warp is the first hypothesis; the toolkit verifies it).

## What the build-111 fix changes (and how to verify it)

`downNow` (scene.cpp): a person tilted >45° OR in ragdoll/dead state OR moving >0.5 m/tick is **warped** to its
place and told **no velocity** — so the engine's controller gets no foothold between ticks at the transition.
Verify with `jphys`: at the fall, the VELOCITY SPIKE lines should disappear (no velocity told) and the gap should
stay ~0. If the jerk remains WITH no velocity spike and gap ~0, the cause is elsewhere (pose/contact) — use jcatch
and jcontact. **Hair/cloth must stay right** (the fix does not touch the pose/copies/cloth feed).