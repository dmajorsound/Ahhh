// Linked rooms: see RoomLink.h.
#include "RoomLink.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace ahh {

// the places in RoomLink::Room (the order of kSliders)
enum { kWidth = 0, kDepth, kHeight, kSize, kListenerX = 15, kListenerY };

struct RoomLink::Group {
    int letter = 0, id = 0;
    bool hasRoom = false;   // false while all of its tracks are outdoors: there is no room to share yet
    Room room {};
    std::vector<RoomLink*> tracks;
};

// every group of the process; the lock guards the groups and what the tracks show of themselves (own)
struct RoomLink::Registry {
    std::mutex lock;
    std::vector<std::unique_ptr<Group>> groups;
    int serials = 0;

    Group* find(int letter, int id) const {
        for (const auto& g : groups)
            if (g->letter == letter && g->id == id) return g.get();
        return nullptr;
    }
    // The group a person means by this letter. With two projects open there can be two: the one that plays (a host sends audio
    // only to the active project), then the larger one.
    Group* choose(int letter) const {
        Group* best = nullptr;
        size_t bestRank = 0;
        for (const auto& g : groups) {
            if (g->letter != letter) continue;
            const bool plays = std::any_of(g->tracks.begin(), g->tracks.end(),
                                           [](const RoomLink* t) { return t->own.running; });
            const size_t rank = g->tracks.size() + (plays ? 100000 : 0);
            if (rank > bestRank) {
                best = g.get();
                bestRank = rank;
            }
        }
        return best;
    }
    Group* create(int letter, int id) {
        groups.push_back(std::make_unique<Group>());
        groups.back()->letter = letter;
        groups.back()->id = id;
        return groups.back().get();
    }
};

RoomLink::Registry& RoomLink::registry() {
    static Registry r;
    return r;
}

RoomLink::RoomLink() {
    const std::lock_guard<std::mutex> l(registry().lock);
    serial = ++registry().serials;
}

RoomLink::~RoomLink() {
    const std::lock_guard<std::mutex> l(registry().lock);
    leave();
}

void RoomLink::edited(int slider) {
    for (size_t i = 0; i < kShared; i++)
        if (kSliders[i] == slider) handMoved[i] = true;
}

void RoomLink::allEdited() { handMoved.fill(true); }

void RoomLink::loaded(int savedId) {
    id = savedId;
    fromProject = true;
}

static bool same(double a, double b) { return std::abs(a - b) < 1.0e-9; }

// Joining by hand takes the group's room; the first track of a group brings its own. A track of a loaded project keeps what was
// saved - it was linked before, and a difference (an automated wall, say) belongs to it.
void RoomLink::join(const Track& now) {
    Registry& r = registry();
    group = fromProject && id != 0 ? r.find(now.group, id) : r.choose(now.group);
    if (!group) {
        const int newId = fromProject && id != 0 ? id.load() : juce::Random::getSystemRandom().nextInt(0x7ffffffe) + 1;
        group = r.create(now.group, newId);
    }
    letter = now.group;
    id = group->id;
    group->tracks.push_back(this);
    known.fill(fromProject);
    seen = before = group->room;
    outdoors = now.freeField;
    handMoved.fill(false);
}

void RoomLink::leave() {
    if (group) {
        auto& t = group->tracks;
        t.erase(std::remove(t.begin(), t.end(), this), t.end());
        if (t.empty()) {
            auto& all = registry().groups;
            all.erase(std::remove_if(all.begin(), all.end(), [this](const auto& g) { return g.get() == group; }), all.end());
        }
    }
    group = nullptr;
    letter = 0;
    id = 0;
}

// Where this track's source goes when the room around it changes (sliders 10, 11, 12).
// Rationale (2026-12-24, linked rooms): it stays where it is, and comes inside when the room gets smaller - as with "keep
// positions" for a preset. A preset also moves the listener to its place in the new room: then the source goes with the
// listener, so the distance one hears stays. Rejected: the same place relative to the room - in a church every source would
// suddenly be 13 m away.
static void moveSource(const RoomLink::Room& from, const RoomLink::Room& to, const double* source, RoomLink::Changes& changes) {
    const auto changed = [&](int i) { return !same(from[(size_t)i], to[(size_t)i]); };
    const bool dimensions = changed(kWidth) || changed(kDepth) || changed(kHeight) || changed(kSize);
    if (!dimensions) return;
    const bool withListener = changed(kListenerX) || changed(kListenerY);
    const double sizeFrom = from[kSize], sizeTo = to[kSize], margin = 0.1;
    const auto inside = [&](double meters, double length) { return std::max(margin, std::min(meters, length - margin)); };
    for (int axis = 0; axis < 2; axis++) {
        const size_t lis = (size_t)(kListenerX + axis), len = (size_t)(kWidth + axis);
        // (positions are saved for size 1: the size scales them with the room)
        double meters = source[axis] * sizeTo;
        if (withListener) meters = to[lis] * sizeTo + (source[axis] - from[lis]) * sizeFrom;
        const double v = inside(meters, to[len] * sizeTo) / sizeTo;
        if (!same(v, source[axis])) changes.push_back({ 10 + axis, v });
    }
    const double z = inside(source[2], to[kHeight] * sizeTo);
    if (z < source[2]) changes.push_back({ 12, z });
}

RoomLink::Changes RoomLink::update(const Track& now) {
    const std::lock_guard<std::mutex> l(registry().lock);
    if (now.group != letter || fromProject) {
        const int savedId = id;
        leave();
        if (fromProject) id = savedId;
        own = now;
        if (now.group > 0) join(now);
        fromProject = false;
    }
    own = now;
    if (own.name.empty()) own.name = "Track " + std::to_string(serial);
    if (!group) {
        handMoved.fill(false);
        return {};
    }
    // Rationale (2026-12-24, linked rooms): the free field has no room - a track that goes outdoors rests in its group (its
    // free field has its own dimensions, they would shrink or blow up the room of the others) and takes the room again when it
    // comes back. A preset chosen outdoors is a new room for all: its values differ from those the track went out with.
    if (now.freeField) {
        outdoors = true;
        handMoved.fill(false);
        return {};
    }
    const bool back = outdoors;
    outdoors = false;
    if (!group->hasRoom) {
        group->room = now.room;
        group->hasRoom = true;
        known.fill(true);
        seen = now.room;
    }
    // back from the free field: with a room of its own (a preset), or with the one the track went out with
    bool newRoom = false;
    for (size_t i = 0; back && i < kShared; i++)
        newRoom = newRoom || (handMoved[i] && known[i] && !same(now.room[i], before[i]));
    Room next = now.room;
    for (size_t i = 0; i < kShared; i++) {
        const bool byHand = known[i] && (back ? newRoom : handMoved[i]);
        if (byHand) group->room[i] = now.room[i];
        else if (!known[i] || back || !same(group->room[i], seen[i])) next[i] = group->room[i];
        seen[i] = group->room[i];
    }
    known.fill(true);
    handMoved.fill(false);
    before = next;
    Changes changes;
    for (size_t i = 0; i < kShared; i++)
        if (!same(next[i], now.room[i])) changes.push_back({ kSliders[i], next[i] });
    moveSource(now.room, next, now.source, changes);
    return changes;
}

RoomLink::View RoomLink::view() const {
    const Registry& r = registry();
    const std::lock_guard<std::mutex> l(registry().lock);
    View v;
    for (int k = 0; k < kGroups; k++) {
        const Group* g = letter == k + 1 ? group : r.choose(k + 1);
        if (!g) continue;
        for (const RoomLink* t : g->tracks) v.members[(size_t)k] += (v.members[(size_t)k].empty() ? "" : ", ") + t->own.name;
    }
    if (!group) return v;
    v.tracks = (int)group->tracks.size();
    for (const RoomLink* t : group->tracks) {
        if (t == this || t->own.freeField) continue;
        const double size = t->own.room[kSize];
        v.others.push_back({ t->own.name, t->own.source[0] * size, t->own.source[1] * size, t->own.source[2] });
    }
    return v;
}

}   // namespace ahh
