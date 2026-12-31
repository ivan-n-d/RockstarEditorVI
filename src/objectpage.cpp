// The rows of the Objects tab: choosing one from the game's own, setting it up, and keeping sets of them.
// Ported from the Photo Studio add-on's objectpage.cpp onto our Menu API. Menu lives inside ui.cpp, so the rows are
// written against objects::Rows (same signatures); the integrator wraps their Menu in a small adapter and calls
// objects::drawPage from editScreen (sample adapter in docs/research/objects-port-notes.md). Picture thread, under g_lock.
#include "objects.h"
#include "catalogue.h"
#include <fstream>

namespace {
// the add-on's fork::kAccent / delete-red, as ImU32 (IM_COL32 packing)
constexpr uint32_t kAccent = 0xFFB48AFF, kRed = 0xFF6A6AFF;

std::string g_search;
std::vector<int> g_found;
int g_group = 1;  // 0: what was searched for
int g_page = 0;   // place, edit, sets (the add-on's g_ui.objPage)
int g_prop = 0;   // the object being edited (g_ui.prop)
std::atomic<double> g_placeSeen{0};  // when the Place page was last drawn: apply()'s `choosing`
std::atomic<bool> g_moveAsk{false};  // "Move Object" pressed; the fly mechanism (guides port) consumes it
objects::Rows* g_rows = nullptr;

// ui.cpp's trackName is static there; the same naming for the "Attached To" choice
std::string trackNameOf(const Clip& c, int i) {
    if (i < 0 || i >= (int)c.tracks.size()) return "None";
    if (c.tracks[i].player) return "Player";
    int n = 0;
    for (int k = 0; k <= i; k++) n += c.tracks[k].type == c.tracks[i].type && !c.tracks[k].player;
    return (c.tracks[i].type == 1 ? "Vehicle " : c.tracks[i].type == 2 ? "Thing " : "Person ") + std::to_string(n);
}
bool room(const Setup& s) { return (int)s.props.size() < kMaxProps; }
void put(Setup& s, uint64_t model, const std::string& name, const CamPose& cam) {
    s.props.push_back(objects::add(model, name, cam));
    g_prop = (int)s.props.size() - 1;
    g_page = 1;
    objects::changed();
}
void search(const std::string& text) {
    Lock l(g_lock);
    g_search = text;
    g_found = findProps(text);
    if (!text.empty()) g_group = 0;
    else if (!g_group) g_group = 1;
}
void placeRows(objects::Rows& r, Setup& s, const CamPose& cam) {
    static const char* const tip = "Shown in the middle of the picture. Enter puts it there.";
    const bool can = room(s);
    const char* names[kPropGroupCount + 1] = {"Search Results"};
    for (int i = 0; i < kPropGroupCount; i++) names[i + 1] = kPropGroups[i].name;
    r.choice("Category", g_group, kPropGroupCount + 1, names, "The kinds of object the game has.");
    if (r.row("Search", g_search.empty() ? "..." : g_search, false, "Part of a name, such as barrel or neon sign. A model's full name or its 0x number works too.") == objects::kRowEnter)
        r.askText("Search objects", g_search, &search);
    objects::Look v = objects::inView();
    if (r.row("Same as in View", v.model ? propTitle(v.name) : "Nothing", false, "Another one of the game's object in the middle of the picture.", 0, v.model && can) == objects::kRowEnter)
        return put(s, v.model, v.name, cam);
    if (!can) r.row("The clip is full", std::to_string(kMaxProps), false, "", 0, false);
    auto row = [&](const std::string& name, const std::string& title) {
        if (!r.onScreen()) { r.skip(); return false; }  // not on the screen
        const uint64_t model = typedModel(name);
        const bool pressed = r.row(title, "", false, tip, 0, can) == objects::kRowEnter;
        if (r.selected() && can) objects::choose(model);  // the ghost preview, only for the highlighted row
        if (pressed) put(s, model, name, cam);
        return pressed;
    };
    if (!g_group) {
        const bool known = std::any_of(g_found.begin(), g_found.end(), [&](int i) { return g_search == kProps[i]; });
        if (!known && typedModel(g_search) && row(g_search, "\"" + g_search + "\"")) return;  // a name the list doesn't have
        for (int i : g_found) if (row(kProps[i], propTitle(kProps[i]))) return;
        if (g_found.empty()) r.row(g_search.empty() ? "Nothing searched for yet" : "Nothing found in the list", "", false, "", 0, false);
        return;
    }
    const PropGroup& g = kPropGroups[g_group - 1];
    for (int i = 0; i < g.count; i++) if (row(kProps[g.first + i], propTitle(kProps[g.first + i]))) return;
}

bool nudge(objects::Rows& r, const char* label, float& v, float step, const char* tip) {
    char b[32];
    snprintf(b, sizeof b, "%.2f m", v);
    const char* n[3] = {b, b, b};
    int i = 1;
    if (!r.choice(label, i, 3, n, tip)) return false;
    v += (i - 1) * step;
    return true;
}
void editRows(objects::Rows& r, Setup& s, const Clip& c, const Entry& e, float t, const CamPose& cam) {
    const int n = (int)s.props.size();
    if (!n) { r.row("No objects yet", "", false, "Choose one on the Place page.", 0, false); return; }
    g_prop = std::clamp(g_prop, 0, n - 1);
    std::vector<std::string> name;
    std::vector<const char*> p;
    for (int i = 0; i < n; i++) name.push_back(std::to_string(i + 1) + "  " + propTitle(s.props[i].name));
    for (auto& x : name) p.push_back(x.c_str());
    r.choice("Object", g_prop, n, p.data(), "The one the rows below are about.");
    Prop& o = s.props[g_prop];
    const objects::Seen now = objects::seen(o.id);
    const bool person = o.ride == Ride::Attached && o.target >= 0 && o.target < (int)c.tracks.size() && c.tracks[o.target].type == 0;
    const bool held = person && o.part;
    bool did = false;
    if (*now.state) r.row("Status", now.state, false, "The object as the game has it.", 0, false);
    // The add-on flew the object with the editor's camera flight (guides.cpp flyObject). That port is pending; the
    // press is kept as a request the integrator's fly mechanism can consume (objects::takeMoveRequest).
    if (!held && r.row("Move Object", "", false, "Fly it like the camera: W A S D, Q E up and down, mouse to turn it, wheel for its size. Enter when done.", kAccent) == objects::kRowEnter)
        g_moveAsk = true;
    if (!held && r.row("Put on the Ground", "", false, "Down onto whatever is below it.") == objects::kRowEnter) objects::toGround(o.id);
    if (!held && r.row("Bring to Camera", "", false, "In front of the camera.") == objects::kRowEnter) {
        V3 a, at_; Quat f, q;
        if (objects::propFrame(o, cam, f, a)) {
            poseOf(o, a, f, at_, q);
            setPose(o, cam.pos + rotate(cam.rot, {0, 2 + length(now.hi - now.lo) * o.scale / 2, 0}), q, a, f);
            did = true;
        }
    }
    did |= r.toggle("Visible", o.on, "Shows or hides this object.");
    static const float steps[] = {.01f, .05f, .1f, .25f, .5f, 1, 5};
    static const char* const stepNames[] = {"1 cm", "5 cm", "10 cm", "25 cm", "50 cm", "1 m", "5 m"};
    static int step = 2;
    r.choice("Step", step, 7, stepNames, "How far each press of the three rows below moves it.");
    did |= nudge(r, "X", o.pos.x, steps[step], o.ride == Ride::World ? "East and west." : "To the sides.");
    did |= nudge(r, "Y", o.pos.y, steps[step], o.ride == Ride::World ? "North and south." : "Forward and back.");
    did |= nudge(r, "Z", o.pos.z, steps[step], "Up and down.");
    // our Menu::number is linear (Shift x5); the add-on slider's power curve is not carried over
    did |= r.number("Turn", o.yaw, 1, -180, 180, "%.0f\xC2\xB0", "Around the upright axis.");
    did |= r.number("Tilt", o.pitch, 1, -90, 90, "%.0f\xC2\xB0", "Forward and back.");
    did |= r.number("Roll", o.roll, 1, -180, 180, "%.0f\xC2\xB0", "To the sides.");
    if (!held) did |= r.number("Size", o.scale, .05f, .05f, 20, "%.2fx", "How large it is. 1 is as the game made it.");
    did |= r.number("Opacity", o.opacity, .05f, 0, 1, "%.2f", "Lower lets the background through.");
    static const char* const rides[] = {"World", "Attached", "Camera"};
    if (int v = (int)o.ride; r.choice("Follows", v, 3, rides, "World: stays put. Attached: moves with a recorded person or vehicle. Camera: moves with the camera."))
        objects::setRide(o.id, Ride(v), std::clamp(o.target, 0, std::max(0, (int)c.tracks.size() - 1)), 0);
    if (o.ride == Ride::Attached) {
        std::vector<std::string> tn;
        std::vector<const char*> tp;
        for (int i = 0; i < (int)c.tracks.size(); i++) tn.push_back(trackNameOf(c, i));
        for (auto& x : tn) tp.push_back(x.c_str());
        if (int v = std::clamp(o.target, 0, std::max(0, (int)tp.size() - 1)); !tp.empty() && r.choice("Attached To", v, (int)tp.size(), tp.data(), "Who or what the object moves with."))
            objects::setRide(o.id, Ride::Attached, v, 0);
        const char* parts[9];
        for (int i = 0; i < 9; i++) parts[i] = kParts[i].name;
        if (int v = o.part; person && r.choice("Held By", v, 9, parts, "The part of the person it stays with. Moves it there; use the rows above to fit it."))
            objects::setRide(o.id, Ride::Attached, o.target, v);
    }
    if (r.toggle("Only Part of the Clip", o.timed, "Lets it appear and disappear at a time.")) { did = true; if (o.timed) o.from = std::clamp(t, e.in, e.out), o.until = e.out; }
    if (o.timed) {
        float a = o.from - e.in, b = o.until - e.in;
        if (r.number("Appears At", a, .05f, 0, e.out - e.in, "%.2f s", "Seconds from the start of the clip.")) o.from = e.in + a, o.until = std::max(o.until, o.from), did = true;
        if (r.number("Disappears At", b, .05f, 0, e.out - e.in, "%.2f s", "Seconds from the start of the clip.")) o.until = e.in + b, o.from = std::min(o.until, o.from), did = true;
    }
    did |= r.number("Seen From", o.sight, 10, 10, 3000, "%.0f m", "How far away it is still drawn.");
    if (did) objects::changed();
    static double sure;
    if (r.row("Duplicate Object", "", false, "A second one just like it, beside it.", 0, room(s)) == objects::kRowEnter) {
        Prop d = o;
        d.id = newPropId();
        d.pos.x += std::max(.1f, (now.hi.x - now.lo.x) * o.scale);
        s.props.push_back(d);
        g_prop = n;
        objects::changed();
    } else if (r.row("Delete Object", "", false, "Takes this object away.", kRed) == objects::kRowEnter) {
        s.props.erase(s.props.begin() + g_prop);
        objects::changed();
    } else if (g_setups.size() > 1 && r.row("Use in All Clips", "", false, "Gives every clip of the project this clip's objects.") == objects::kRowEnter) {
        for (auto& x : g_setups) if (&x != &s) x.props = s.props;
        objects::changed();
    } else if (n > 1 && r.row(nowSec() < sure ? "Press Again to Delete All" : "Delete All", std::to_string(n), false, "Takes every object out of this clip.", kRed) == objects::kRowEnter) {
        if (nowSec() < sure) { s.props.clear(); objects::changed(); sure = 0; }
        else sure = nowSec() + 4;
    }
}

std::filesystem::path setsDir() {
    auto d = dataDir() / L"Object Sets";
    std::error_code ec;
    std::filesystem::create_directories(d, ec);
    return d;
}
void setRows(objects::Rows& r, Setup& s) {
    static std::vector<std::filesystem::path> files;
    static double next;
    static std::string note;
    if (nowSec() > next) {
        next = nowSec() + 2;
        files.clear();
        std::error_code ec;
        for (std::filesystem::directory_iterator i(setsDir(), ec), end; !ec && i != end; i.increment(ec)) if (i->path().extension() == L".objects") files.push_back(i->path());
        std::sort(files.begin(), files.end());
    }
    if (r.row("Save as a Set", std::to_string(s.props.size()), false, "Keeps this clip's objects under a name, to use them in other clips and projects.", kAccent, !s.props.empty()) == objects::kRowEnter) {
        Setup only;
        only.clip = "set"; only.out = 1; only.props = s.props;
        r.askText("Name of the set", "", [text = writeSetups({only})](const std::string& name) {
            std::string f;
            for (char c : name) f += strchr("\\/:*?\"<>|", c) || (unsigned char)c < 32 ? '_' : c;
            while (!f.empty() && (f.back() == ' ' || f.back() == '.')) f.pop_back();
            if (f.empty()) return;
            std::error_code ec;
            const std::wstring base = wide(f);
            auto path = setsDir() / (base + L".objects");
            for (int n = 2; std::filesystem::exists(path, ec) && n < 1000; n++) path = setsDir() / (base + L" " + std::to_wstring(n) + L".objects");  // never over another
            std::ofstream o(path, std::ios::binary);
            o << text;
            o.close();
            Lock l(g_lock);
            note = o ? "Saved" : "Could not be saved";
            next = 0;
        });
    }
    if (!note.empty()) r.row(note.c_str(), "", false, "", 0, false);
    if (files.empty()) { r.row("No sets yet", "", false, "", 0, false); return; }
    for (auto& f : files)
        if (r.row(utf8(f.stem().wstring()).c_str(), "Add", false, "Adds these objects to the clip, where they were.") == objects::kRowEnter) {
            std::ifstream in(f, std::ios::binary);
            auto set = readSetups(std::string((std::istreambuf_iterator<char>(in)), {}));
            int n = 0;
            for (auto& x : set) for (auto& p : x.props) if (room(s)) s.props.push_back(p), n++;
            note = std::to_string(n) + (n == 1 ? " object added" : " objects added");
            if (n) objects::changed();
        }
}
}  // namespace

namespace objects {
void bindRows(Rows* r) { g_rows = r; }
bool choosingNow() { return nowSec() - g_placeSeen.load() < .5; }
bool takeMoveRequest() { return g_moveAsk.exchange(false); }
std::string menuId() { return g_page == 1 ? "objectsedit" : g_page == 2 ? "objectsets" : "objects" + std::to_string(g_group) + (g_group ? "" : g_search); }
void drawPage(Rows& r, const Clip& c, const Entry& e, float t, const CamPose& cam) {
    Lock l(g_lock);  // ed::draw holds it already; recursive
    syncSetups();
    Setup* sp = setupOf(e);
    if (!sp) { r.row("Objects", "No project", false, "Open a project to put objects into its clips.", 0, false); return; }
    Setup& s = *sp;
    static const char* const pages[] = {"Place", "Edit", "Sets"};
    r.choice("Page", g_page, 3, pages, "Choose and place objects, set them up, or keep them for other clips.");
    if (g_page == 0) { g_placeSeen = nowSec(); placeRows(r, s, cam); }
    else if (g_page == 1) editRows(r, s, c, e, t, cam);
    else setRows(r, s);
    // the caller finishes the menu (Menu::end) and draws the help line, as editScreen does for its own menus
}
void drawPage(const Clip& c, const Entry& e, float t, const CamPose& cam) {
    if (g_rows) drawPage(*g_rows, c, e, t, cam);
}
}  // namespace objects