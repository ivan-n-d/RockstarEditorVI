# Rockstar Editor VI

A standalone Rockstar Editor for GTA VI: record what happens, then film it again with your own cameras and render it to
a video. For the Xbox Series build 1.0.2.1 run by vodka. It changes no game files.

## Install
Put `RockstarEditor.dll` in vodka's `mods` folder and start the game. Export needs FFmpeg:
it is found on the PATH, in `C:\Program Files\FFmpeg`, or as `ffmpeg.exe` next to the DLL. To remove the mod, delete the DLL.

Clips, projects, videos, settings and the log are in `mods\RockstarEditor\`.

## Keys
| In the game | |
|---|---|
| F1 | start recording; again to stop and save |
| F2 | open or close the editor |
| F3 | stop without saving |

| In the clip editor | |
|---|---|
| Space | play, pause |
| `,` `.` or mouse wheel | step through time (Shift: bigger steps) |
| M, Del | add a marker, delete the chosen one |
| PgUp PgDn | previous, next marker. Markers can be dragged on the timeline |
| Move Camera in the menu, F, or hold right mouse | free camera: W A S D, Q E, wheel = zoom, Z C X = roll, Shift fast, Alt slow |
| H | hide the menus |
| Ctrl+S, Esc | save the project, go back |

These three keys can be changed in the editor under Settings. vodka itself uses F5 to F8 and F10.

## Making a video
1. F1, play, F1.
2. F2 > Create New Project > Add Clip > Edit Clip.
3. Go to a moment, choose Move Camera, fly where you want it, press Enter, then M to add a marker. Repeat.
4. For each marker choose the blend to the next: None (a cut), Linear, Smooth or Ease In / Out. Also: playback speed, field of
   view, roll, look at, attach to, camera shake, focus distance.
5. Done > Export. Choose format (MP4, MKV, MOV, WebM, AVI, PNG pictures), codec, resolution, frame rate, bitrate or quality,
   and motion blur (samples per frame and shutter angle).

The game is stepped frame by frame during an export, so the video is even however slowly the game runs. More motion blur
samples take proportionally longer. Turn vodka's frame generation off for exports.

## With Menyoo
[Menyoo DX12](https://github.com/joeplenty/menyoo-dx12) can be loaded next to this mod, as `mods\MenyooDX12.dll` with its
`menyooStuff` folder beside it (tested with 4.3.1). Its usual keys F6, F7 and F9 are vodka's too; choose others in
`menyooStuff\menyooConfig.ini` (`open_key`, `waypoint_key`, `detached_cam_hotkey`), for example F4, F12 and Insert.
Vehicles spawned with it and the time set with it before a recording are part of the clip. While the editor is open Menyoo
gets no keys, and its menu, free camera and Object Spooner are turned off.

## Limits
- The world is recorded, not the game's state: people, their body movement and what they did, vehicles, loose things that move, explosions
  and particle effects, time of day and weather. Not recorded: blood and other decals, damage, the state of a thing (a door open, a thing broken).
- Body movement is kept for the 24 nearest people, the 100 nearest vehicles are recorded (Vehicles Recorded), and a clip
  ends after 3 minutes (all in Settings).
- A vehicle that was parked when first or last recorded stands there for the rest of the clip too; a moving one goes on
  straight ahead for up to 2.5 seconds, which is a guess. Older clips get this, and even timing, when they are loaded.
- A clip opened after a restart gets newly made people and vehicles: right model, place and movement, but clothes can
  differ. Vehicles keep their paint, parts, number plate and lights. Clips from before that was recorded have none of
  these: get in your car, open the editor and choose Use My Car's Look in the clip's menu.
- When graphics memory is full the game may keep vehicles in low detail. An export waits a few seconds for each one near
  the camera, then goes on; lower texture settings help.
- Keyboard and mouse only in the editor.
- Another game version: the mod checks the game at start and stays off if it does not match.

## This fork
Work on the limits above. What is in it, and the `config.ini` keys (the file is written with all of them on the first start):

- **A body that changes its layout goes on being recorded.** A person's skeleton changes when something is taken in hand or a hat is knocked off; the poses after that used to be thrown away, and the person stood frozen from that moment on. Clips keep poses in several layouts (version 4); older clips open as they are.
- **The clothes of a person the camera did not see are kept as they were last seen.** The game takes the garments off a person's skeleton when the person is out of the camera's picture (and for a moment after the person first appears): such a pose has the body only. In a clip of 2026-12-22 that was 6% of the poses of people, in runs of one to five seconds, and on playback the clothes stood on a body that sat or lay. Now such a pose keeps the garments of the pose before it.
- **Garments get the pose of the recording's same garment, and no other.** A stand-in in the recording's clothes (`outfits`, below), or a person recorded that still plays itself, has its garments paired by size in order (by index when every size lines up); the addresses of the garments' bone data are each body's own and tell only some of them apart. In other clothes nothing is guessed. Before, garments were paired by bone count whatever the stand-in wore, which gave a coat's pose to legs and one garment's to hair of the same size; and then, in other clothes, left as the model rests, which stood them up on a body lying down.
- **What people wore is put on their stand-ins** (`[recording] outfits`, 1). The game is asked to keep the look of each person recorded once it is in the picture near the camera, and a stand-in made for the clip is dressed with it, the way ViceHook's `outfitSave` and `outfitApply` do it; the dev command `outfit` tries the first half on the person nearest the camera. One that is recorded and still there plays itself; `[recording] clear_blood` (1) takes off it the blood it got since. The collections are kept for the run of the game: a clip read again from its file gets them back (before, the second time it dressed nobody).
- **Explosions are recorded and made again** (`[recording] explosions`, 1): while a recording runs the game's own list of what is exploding is read each frame (the 32 places `IS_EXPLOSION_IN_SPHERE` goes through), and each explosion new in it is kept with its kind and place, whatever made it (grenades, vehicles, scripts); the engine's "add an explosion" is hooked as well, for radius and flags where it has them. On playback the clip's go off again by `ADD_EXPLOSION` as the clip reaches them. Clips are version 6 and keep them after their tracks. Not yet: blood decals, the thrown grenade itself.
- **Particle effects are recorded and started again** (clips of version 9; `[recording] particles`, 1): every effect the game starts, by whatever way (weapons' muzzle flashes, impacts, blood sprays, fire and smoke), ends in one function of the engine, "start this effect" (`docs/notes.md`), which is hooked; while a recording runs each effect that starts within 100 m of the camera is kept with its name, the asset it is in, its place and turn, scale and seed, and when the game let it go. On playback each is started again where it was by the natives as the clip reaches it, as the explosions are; the engine's keyed family (most of what weapons make) gets a handle, which is let go of when the recorded one ended. Left out on purpose: the effects of an explosion (its look comes with `ADD_EXPLOSION`; a grenade's own is made as any other) and those on a vehicle from when it is a wreck (it burns by itself again). The asset of an effect is looked up in the engine's list of those loaded; when the clip does not know it, `core`, which is always loaded, is named to the start: with no asset named the engine starts nothing (every effect of a clip was lost that way on 2026-12-23). **Effects are turned as they were** (`[playback] particle_turn`, 1): the three vectors the engine kept of an effect's turn are given back as angles in the engine's own order, yaw about Z, then pitch about X, then roll about Y, as its function was asked in game (the dev command `ptxeuler`). Not yet: effects that were on an entity are played at the place they started, colour and named parameters of an effect.
- **Loose things that move are recorded and moved again**: ten times a second the objects within the recording's radius are looked at; one whose place moved gets a track of its own. Left out, with no place kept of them (a thing has to move on its own, away from all of these): what a person holds (that goes by the hands); what belongs to a vehicle, within 6.5 m of one (its wheels, doors and the litter of its cabin are objects of their own in the pool: taken, they came back as grey shells of cars and cars that were never in the clip, 2026-12-23); and what rides with the camera, within 8 m of the player (an object of the pool is always where the gameplay camera is: adopted by the clip, it took the player's body out of sight). A thing's model is asked of `GET_ENTITY_MODEL`. On playback the thing itself, if it is still there, is moved as the recording has it and put back after (`[playback] adopt_objects`, 1); otherwise one of its model is made for the clip and deleted after. Not yet: doors of buildings, damage to things, the state of a thing (open, broken).
- **Bodies no skeleton is found of are left out of a recording** (animals: squirrels, a turtle and a snake took nine of the twenty-four places for people in a clip of 2026-12-23, and their stand-ins stood as statues): after twenty asks without one, and for ten seconds after. Clips of older builds: such bodies are left out on the stage.
- **What people were doing is recorded** (clips of version 8): five times a second the game is asked of each person recorded whether it is dead, in a ragdoll, in a vehicle (which seat, which of the recorded vehicles), or on foot still, walking, running, sprinting, and how fast — natives checked in the executable for the crash that took the game down once (`docs/notes.md`).
- **People the recording has in a vehicle are put into that seat on playback** (`[playback] native_seat`, 1): `SET_PED_INTO_VEHICLE` into the clip's vehicle, checked with `IS_ENTITY_…` and tried again in the first free seat; from then on the game places and animates the person, with what it simulates on the body going with it, instead of the recording's pose. Out of the vehicle again by `_WARP_PED_OUT_OF_VEHICLE` when the recording has it so. Not the player.
- **The world's own life around the clip is let go when the clip is put on stage** (`[playback] clear_world`, 1): within the recording's radius of where the clip begins, the ambient vehicles are asked away by `CLEAR_AREA` (the player's, missions' and the mod's are kept; not while the player sits in a vehicle) and the street's own people deleted one by one, told from a scene's cast by `GET_ENTITY_POPULATION_TYPE` (1 to 5 the random kinds; `IS_ENTITY_A_MISSION_ENTITY` is true of ordinary traffic in this game). The road population, random trains and boats are let go on opening.
- **A vehicle that becomes a wreck in the recording becomes one on playback**: `IS_VEHICLE_DRIVEABLE` is asked of each vehicle recorded four times a second; from the moment it says no (twice in a row), the clip has it as a wreck, and the stand-in is made one then (`EXPLODE_VEHICLE`), that it burns and comes apart as it did. Not undone by seeking back: the stage is set anew by the dev command `restage`.
- **While a clip is on stage and paused the world's time runs whole** (`[playback] paused_speed`, 1; a thousandth before): what the game simulates on the actors, hair and cloth, went on standing still at a thousandth, torn wherever the picture had been sought.
- **The player is let go after the editor in three steps now** (unfrozen and collision on, his tasks cleared, unfrozen once more): seen in game, "collision on, then unfrozen" left him frozen where "unfrozen, then collision on" freed him; and once his tasks were what held him.
- **Vehicles recorded are not taken from the world as they are now** (`[playback] adopt_vehicles`, 0): a vehicle still there carried what it got since the recording (a window broken in game was broken in the clip). One is made for the clip, with the recorded look. People still play themselves (`[playback] adopt_people`, 1). Loose things are taken as they are (`adopt_objects`).
- **A bone the recording has no counterpart for is posed as the model rests** on playback (`[playback] garment_bind`, 1). Before, the game's own animation moved such bones with another body pose than the recorded one, and clothes and hair stretched between the two on a stand-in with other clothes. `gbind 0|1` among the dev commands compares the two.
- **Export: H.264 and H.265 by AMD and by Intel** besides NVIDIA's and the software ones.
- **What a script may own is kept to what the game allows** (98 vehicles, 120 peds): a clip with more vehicles used to leave create tasks hanging, and those vehicles never appeared.
- **The player is let go after the editor in steps**, each a way of letting go and the next 1.2 s after the one before, and each logged with whether the player moved since. Before, he could be left running on the spot until another character was chosen.
- **`config.ini` is read again while the game runs**: what is changed in the file goes for from now on, within two seconds.
- **Hot keys reach the mod while the game is in plain view with the pointer on it**, not only when its window has the focus: a screenshot tool or the editor of `dev.txt` may keep the focus, and until now no key reached the mod then.
- **The log of the run before is kept** as `RockstarEditor.prev.log`: a run that ends in a crash keeps its last lines.
- `[recording] parked_throttle` (1): a vehicle that stands still is asked for its pose twice a second only, unless a person recorded stands by it (a door's bones are the car's: asked for twice a second a door opened in slow steps). Off: at the pose rate.
- `[recording] grenade_as` (1): a grenade's explosion is of kind 0, and made by `ADD_EXPLOSION` that kind has no look of its own (seen in game). It is made as this kind instead; 1 looked the part. The dev command `bangs` lets kinds 1 to 8 off in a row before the camera.
- `[playback] paused_speed` (1): the world's time while a clip is on stage and paused.
- `[playback] actor_freeze` (1), `actor_collision` (0), `actor_warp` (0), `actor_velocity` (0): how the actors are held while a clip is on stage. As they always were: frozen and without collision, placed every frame. Experiments for what the game simulates on a body (hair, cloth), which on a held body is left behind or torn: with `actor_collision` 1 and `actor_freeze` 0 the game's physics goes with the actor, as Redemption Editor keeps its puppets active; with `actor_velocity` 1 its velocity is told to the physics each frame. The dev commands `acollide 1`, `afreeze 0`, `awarp 1`, `avel 1` switch them while the clip is on stage.
- `[playback] frozen_world` (0, an experiment): while a clip plays, the world's time is at a thousandth, as in the idle editor, instead of running with the clip. The actors are placed and posed by the recording either way; what the world does by itself (traffic, the police, hair and cloth) stands still.
- `[recording] doors` (0): a vehicle's doors are recorded and opened again on playback; the game is asked once for where a door is going and moves it there at its own pace. Run the dev command `doors` first: the log shows whether the doors were read right.
- `[recording] wheels` (1), `[playback] wheels` (1), `[playback] wheel_dust` (1): record each wheel, steering and suspension directly from the engine's wheel component (clip version 15), turn them on playback, and add cosmetic dust, dirt, sand, grass and spray from tyre slip. Older clips use the distance travelled instead. The same three options are in Settings.
- `[recording] weapons` (0, experimental): what people hold is recorded and put into their stand-ins' hands on playback. A stand-in made for the clip gets the item as the game's weapon cheats give it; nobody is left with anything.
- `[recording] force_anim`: **off, whatever the file says.** It asked `FORCE_PED_AI_AND_ANIMATION_UPDATE` for each person recorded; with people in the street that native writes through a component they have none of, and the first recording with it on hung the game and took it down (2026-12-22). The log's "taken of N asked for" stays, for the poses.
- `[dev] diagnostics` (1): the log tells what was recorded and played: each person's poses, the object pool, what each script owns.
- `[dev] commands` (0): lines of `dev.txt` in the mod's folder are commands, several to a line apart by commas. `objects` (the object pool, and what the 8 nearest people hold, over 2.5 s), `hand` (what they hold), `outfit` (the person nearest the camera: whether the game keeps what they wear, step by step), `owned` (what each script owns), `obj <model key>` (an object made 5 m from the camera, held 8 s, deleted; the log says why if the game will not delete it), `bang <kind>` and `bangs` (explosions before the camera, by `ADD_EXPLOSION`), `objects` (the object pool, and the model of the three nearest things three ways), `doors` (the player's vehicle's doors), `door <n>` (opens one, then shuts it), `unstick` (the player's landing by hand), `hold <seconds>` (the world held by `SET_GAME_PAUSED` for that long: the log says what went on meanwhile), `frozen 0|1` (the world creeps while a clip plays), `gbind 0|1` (bones without a counterpart: as the model rests, or the game's own animation), `ptx` (every particle effect as the game starts it, into the log; `ptx 0` off), `ptxlist` (the assets of effects that are loaded and how many effects each has), `ptxone <effect> [<asset>]` (one effect 8 m before the camera by the natives, as playback does), `ptxstop` (those playback holds let go of), `ptxeuler` (the engine is asked what it makes of the angles a start takes: for the turn of effects), `ptxturn 0|1` (effects turned as recorded, an experiment), `diag 0|1`.

What was found out about the game on the way is in `docs/notes.md`.

## Build
CMake and Visual Studio 2022: `cmake -B build -A x64`, `cmake --build build --config Release --target RockstarEditor selftest exportsim`. Tests: `ctest --test-dir build -C Release`
(`selftest` needs no game; `exportsim` encodes with the real FFmpeg and needs it found as the export does). GitHub Actions does both on every push.
`tools/` has three Python scripts: for what a clip holds, for what the title image does, and for the names of the game's hashes (`tools/names.py`, given the Vice Viewer VI name list); `docs/notes.md` says what was found out about the game, `docs/research/` holds three research reports (animation clips, replay natives, particle effects).

## Credits
GPL-3.0, see LICENSE. Built on what these projects worked out: [REPlus](https://github.com/crxhvrd/REPlus) and
[Extended Video Export](https://github.com/ali-alidoust/gta5-extended-video-export) (export design),
[menyoo-dx12](https://github.com/joeplenty/menyoo-dx12) (loading under vodka), Z-ROX in GTA6Lens (engine functions),
[ViceHook](third_party/vicehook) (MIT, (c) 2026 Ethan Aldrich; vehicle parts, natives), ScriptHook VI and Kerosene (creating entities through the scripts' natives), VISE (native names), vodka.
Uses [Dear ImGui](https://github.com/ocornut/imgui) and [MinHook](https://github.com/TsudaKageyu/minhook), and [FFmpeg](https://ffmpeg.org) (installed separately) to write the videos.

This fork also builds on [ViceHook](https://github.com/0x000NULL/vicehook)'s source and docs (MIT): how objects are made and items given, what a script may own, where a vehicle keeps its doors' natives, and how a person's look is kept in a collection and put on another; the ids of the natives it adds are Script Hook VI's native list as ViceHook carries it (CC BY 4.0). And on [Redemption Editor](https://github.com/rossignolli/redemption-editor) (GPL-3.0), a replay editor for Red Dead Redemption 2, for its research notes on how this engine animates people off camera. The outfit collection route was found by [VISE](https://github.com/letilav0/VISE) (MIT). It also carries the face recording and playback and the wheel/ground-effects code of [Vice Editor](https://github.com/ttolerantss/ViceEditor) (MIT, (c) 2026 ttolerantss): the facial float tracks of a frame's layout, their half-float packing and the FAC1 block its clips carry since version 14 here (task 2а; `src/facetrack.h`, `src/facedata.h`, `src/face.cpp`), plus direct wheel-component access, suspension and tyre dust (task 17; `src/wheels.*`, `src/ground.*`, `src/dust.*`).

Not affiliated with Rockstar Games or Take-Two. No game files are included.
