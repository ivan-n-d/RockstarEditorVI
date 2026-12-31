// The Objects feature of the Photo Studio add-on, ported into our fork (see docs/research/objects-port-notes.md).
// Game objects put into a clip: spawn/place/attach up to kMaxProps, ghost preview while choosing, "same as in view"
// ray-pick, ground snap, bone attachment, export gating, script-records pool headroom, fade-list opacity trick.
// Game layer on our game:: API (spawn.cpp owns model load + script-thread ownership); UI rows over a Menu bridge.
// Pure data/serializer live in catalogue.h/setup.h. Nothing here edits the host editor; integration points are listed
// in the notes file.
#pragma once
#include "common.h"
#include "clip.h"
#include "game.h"
#include "setup.h"

// Natives the add-on uses that our N:: does not carry yet. Kept here, not in game.h (port rule).
// Same game build 1.0.2.1 (stamp 0x6AF783D4), so the add-on's hashes are portable as-is.
namespace objN {
constexpr uint64_t ATTACH = 0x54F86920946442C7,        // (h, who, bone, pos, euler-rad, false,false,false,false, 2)
                   DETACH = 0x4071352C9B321629,        // (h, false, false)
                   IS_OBJECT = 0xF3059961D8B11E46,     // (model hash as a cell): the game knows this model as an object
                   PROBE = 0x5CE1AA79C886F927,         // (from, to, -1, Ent{}, 4): a shape test, handle back
                   PROBE_RESULT = 0xAEF704E212175383,  // (h, &hit, at[4], normal[4], &Ent, false): ==2 && hit
                   ALPHA_RESET = 0xB88626548BB4610B;   // (h): back to fully visible, out of the fade list
// FREEZE/COLLISION/VISIBLE/ALPHA/LOD_DIST/BONE_BY_NAME/ENTITY_EXISTS are already in N:: and used from there.
}  // namespace objN

namespace objects {
// ---- cross-thread snapshots (written by the game thread, read by the picture thread, under g_lock)
struct Seen { bool there = false; V3 lo, hi; V3 frameAt; Quat frame; const char* state = ""; };  // its box, and what its place is told from
struct Look { uint64_t model = 0; std::string name; V3 at; Quat q; V3 lo, hi; };                // the game's own object in the middle of the picture

// ---- game thread
void makeRoom();  // at the start, before the game builds its pools: hook the pool-maker to grow the script-records pool 400 -> 2000
bool install();   // verify the game-side sites this module reads (records pool, fade list); no host hook any more
void apply(const Entry& e, const Clip& c, float t, const CamPose& cam, bool choosing);  // each shown frame, after scene::show
void clear();     // the scene stopped being shown: take every object out
bool settling();  // the export gate: true while objects are still coming in (25 s cap). scene::complete() is to AND !settling()

// lamp exemption: the placed objects' entity pointers, for the light-group dimming port (photostudio.cpp groups::keep).
// Written each apply, read from the engine threads: atomics only.
int lampOwners(const uint8_t** out, int most);

// ---- picture thread, under g_lock
Seen seen(int id);
Seen chosen();                  // the ghost being chosen
Look inView();                  // "Same as in View"
void choose(uint64_t model);    // shown in the middle of the picture, for as long as this is called
Prop add(uint64_t model, const std::string& name, const CamPose& cam);  // where the chosen one stands
void toGround(int id);
void setRide(int id, Ride r, int target, int part);  // stays where it is; a part of a person takes it in hand

// ---- sidecar glue (ported from the add-on's main.cpp; g_setups lives in setup.cpp). All under g_lock.
Setup* setupOf(const Entry& e);  // null: not in the open project. By index for ed::s entries, by clip+ends for the exporter's copy
void changed();                  // the project has something new to save (ed::s.dirty)
void syncSetups();               // load the .studio sidecar once per project, re-match setups after cut/split/trim/delete/move
void saveSetups();               // write the sidecar (tmp + rename); call from saveNow/saveProject after the project is saved
void dropSetups();               // forget the loaded setups (project closed)

// ---- frames (shared with the future lights port)
bool frameOf(Ride ride, int target, const Clip& c, float t, const CamPose& cam, V3& at, Quat& q);  // yaw-only track frames (trackTarget)
bool propFrame(const Prop& p, const CamPose& cam, Quat& q, V3& at);  // what its place is told from, as last shown

// ---- the Objects tab rows (objectpage.cpp), over our Menu.
// Menu is defined inside ui.cpp and not visible to other translation units, so the rows are written against this
// bridge with exactly Menu's signatures; the integrator wraps their Menu in a ~20-line adapter (sample in the notes).
enum RowHit { kRowNone = 0, kRowEnter = 1, kRowLeft = 2, kRowRight = 3 };  // Menu::Hit { None, Enter, Left, Right }
struct Rows {
    virtual ~Rows() = default;
    virtual int row(const std::string& label, const std::string& value = "", bool adjust = false, const char* tip = "", uint32_t icon = 0, bool enabled = true) = 0;
    virtual bool number(const char* label, float& v, float step, float lo, float hi, const char* fmt, const char* tip = "") = 0;
    virtual bool choice(const char* label, int& v, int n, const char* const* names, const char* tip = "") = 0;
    virtual bool toggle(const char* label, bool& v, const char* tip = "") = 0;
    virtual bool selected() const = 0;  // the row just drawn is the one the user is on (Menu::selected)
    virtual bool onScreen() const = 0;  // the next row will be on the screen (m.i in [m.top, m.top + shown)). Not "near": windows.h #defines near away
    virtual void skip() = 0;            // count a row that is not drawn (m.i++)
    virtual void askText(const std::string& title, const std::string& now, std::function<void(const std::string&)> done) = 0;  // ui.cpp askText
};
void bindRows(Rows* r);  // picture thread: the bridge the 4-argument drawPage uses (or call the 5-argument one directly)
void drawPage(const Clip& c, const Entry& e, float t, const CamPose& cam);                    // uses the bound Rows; no-op if none
void drawPage(Rows& r, const Clip& c, const Entry& e, float t, const CamPose& cam);           // draws Place/Edit/Sets; caller finishes with Menu::end()
std::string menuId();          // the id its row and scroll are kept by ("objects"+group+search / "objectsedit" / "objectsets")
bool choosingNow();            // the Place page was drawn within the last .5 s: pass as apply()'s `choosing`
bool takeMoveRequest();        // "Move Object" was pressed: the fly-the-object mechanism (guides port, pending) consumes this
}  // namespace objects