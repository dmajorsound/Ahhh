#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ahh {

struct Gen;

// LINKED ROOMS: several tracks stand in one room. Every track chooses a group (Off, A, B, C, D - slider167); the tracks of a
// group share the room and the listener, everything else (source, barrier, delay, levels) stays with each track.
//
// Rationale (2026-12-24, Bernd's decision "room and listener"): the tracks of one scene stand at different places in the same
// room, heard from one place. Rejected: the room without the listener (every track would hear from somewhere else) and
// sharing everything (then one Ahh on an effect track does the same, see send mode).
//
// Rationale (2026-12-24, linked rooms): only what a person changes in the window goes to the other tracks. Automation and
// Motion stay on their own track: otherwise the other tracks would follow them 30 times a second, a little late and never twice
// the same, and an export would not sound like the playback.
//
// Rationale (2026-12-24, linked rooms): the instances find each other in the memory of the host's process. No sound and no
// files are exchanged. A host that runs plug-ins in processes of their own keeps such instances apart; they stay unlinked.
//
// One RoomLink per instance. Its processor calls update() 30 times a second on the message thread; the others' changes are
// taken there by each track itself, so no instance ever reaches into another one.
class RoomLink {
public:
    // the shared sliders: width, depth, height, size | wall, floor and ceiling alphas, floor / ceiling reflections, decay,
    // tone, predelay, density, reflectivity | the listener's place, height and direction
    static constexpr int kShared = 20;
    static constexpr int kSliders[kShared] = { 2, 3, 4, 31, 5, 6, 7, 8, 9, 19, 32, 33, 34, 38, 62, 13, 14, 15, 16, 17 };
    static constexpr int kGroups = 4;   // A ... D
    using Room = std::array<double, kShared>;
    using Changes = std::vector<std::pair<int, double>>;   // slider number, new value

    // what the instance is like right now
    struct Track {
        int group = 0;            // 0 = off, 1 ... 4 = A ... D
        Room room {};             // in the order of kSliders
        double source[3] = {};    // sliders 10, 11, 12
        bool freeField = false;   // outdoors: the track has no room for the moment
        bool running = false;     // the host sends audio (the active project)
        std::string name;
    };

    // what the window shows
    struct View {
        struct Source {
            std::string name;
            double x = 0, y = 0, z = 0;   // meters
            bool operator==(const Source& o) const { return name == o.name && x == o.x && y == o.y && z == o.z; }
        };
        int tracks = 0;                             // tracks in this one's group, itself included
        std::vector<Source> others;                 // the other tracks of the group
        std::array<std::string, kGroups> members;   // the names in each group, for the menu
        bool operator==(const View& o) const { return tracks == o.tracks && others == o.others && members == o.members; }
    };

    RoomLink();
    ~RoomLink();

    // A person changed this slider in the window (other sliders are ignored).
    void edited(int slider);
    void allEdited();
    // Joins, leaves, hands on what was edited and returns what the others changed (with this track's source, if it has to move).
    Changes update(const Track& now);
    View view() const;

    // The group's own number, saved with the project: two open projects that both use "A" stay apart.
    int groupId() const { return id.load(); }
    // A project was loaded: the track goes back to its group and keeps its saved values.
    void loaded(int savedId);

private:
    struct Group;
    struct Registry;
    static Registry& registry();
    void join(const Track& now);
    void leave();

    int letter = 0;
    std::atomic<int> id { 0 };
    bool fromProject = false;   // the next join comes from a loaded project
    Group* group = nullptr;     // (owned by the registry)
    Track own;                  // as of the last update
    int serial = 0;             // for a track without a name: "Track 3"
    std::array<bool, kShared> handMoved {};
    std::array<bool, kShared> known {};   // false: this track has not taken the group's value yet
    Room seen {};                         // the group's values as this track last got them
    Room before {};                       // the track's own room when it went outdoors
    bool outdoors = false;
    JUCE_DECLARE_NON_COPYABLE(RoomLink)
};

// the group as the script draws it: chip, menu, the other sources in the Stage View (src/RoomLinkView.cpp)
void showRoomLink(Gen& script, const RoomLink::View& view);

}   // namespace ahh
