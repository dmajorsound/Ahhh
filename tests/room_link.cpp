// Run by the GitHub build on macOS and Windows (and on the Linux test machine): linked rooms (src/RoomLink.cpp), several tracks
// in one process.
//   ahh_link_test
// Checks: joining takes the room of the group; only edits by hand go to the others; the source of each track stays its own and
// inside the room; the free field rests; a loaded project keeps its values and its group; two projects stay apart.
#include "../src/RoomLink.h"
#include <cmath>
#include <cstdio>
#include <memory>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}
static bool near(double a, double b) { return std::abs(a - b) < 1.0e-6; }

using Link = ahh::RoomLink;

// a track as its processor sees it: slider values, and the window that changes them
struct Track {
    double slider[256] = {};
    std::string name;
    bool running = true;
    std::unique_ptr<Link> link = std::make_unique<Link>();

    explicit Track(const char* n, double width = 5.5, double depth = 4.5) : name(n) {
        slider[2] = width;
        slider[3] = depth;
        slider[4] = 2.6;
        slider[31] = 1;
        slider[32] = 1;
        slider[62] = 100;
        for (int i = 5; i <= 9; i++) slider[i] = 0.1;
        slider[10] = slider[13] = width / 2;
        slider[11] = depth / 2 - 2;
        slider[14] = depth / 2;
        slider[12] = slider[15] = 1.5;
    }
    // 1/30 s: returns how many sliders the group changed
    int tick() {
        Link::Track now;
        now.group = (int)slider[167];
        for (size_t i = 0; i < now.room.size(); i++) now.room[i] = slider[Link::kSliders[i]];
        for (int i = 0; i < 3; i++) now.source[i] = slider[10 + i];
        now.freeField = slider[1] >= 0.5;
        now.running = running;
        now.name = name;
        const auto changes = link->update(now);
        for (const auto& [n, v] : changes) slider[n] = v;
        return (int)changes.size();
    }
    void hand(int n, double v) {
        slider[n] = v;
        link->edited(n);
    }
    void join(int group) {
        slider[167] = group;
        tick();
    }
    void preset(double width, double depth, double height) {
        hand(2, width);
        hand(3, depth);
        hand(4, height);
        hand(13, width / 2);
        hand(14, depth / 2);
        hand(10, width / 2);
        hand(11, depth / 2 - 2);
    }
    // the project is saved and loaded again: a new instance, its state, then its first tick
    void reload() {
        const int id = link->groupId();
        link = std::make_unique<Link>();
        link->loaded(id);
    }
};

static void settle(std::initializer_list<Track*> tracks) {
    for (int k = 0; k < 2; k++)
        for (Track* t : tracks) t->tick();
}

int main() {
    Track dialogue("Dialogue", 5.5, 4.5), foley("Foley", 8, 7), atmo("Atmo", 3, 3);
    settle({ &dialogue, &foley, &atmo });
    dialogue.hand(2, 6);
    settle({ &dialogue, &foley, &atmo });
    check(foley.slider[2] == 8 && atmo.slider[2] == 3, "Off: every track has a room of its own");

    dialogue.join(1);
    check(dialogue.slider[2] == 6 && dialogue.link->view().tracks == 1, "the first track brings its room");
    foley.join(1);
    check(foley.slider[2] == 6 && foley.slider[3] == 4.5 && foley.slider[13] == dialogue.slider[13],
          "the second one takes it over");
    check(near(foley.slider[14] - foley.slider[11], 2), "... its source at the same distance from the listener");
    atmo.join(1);
    const auto v = dialogue.link->view();
    check(v.tracks == 3 && v.others.size() == 2 && v.members[0] == "Dialogue, Foley, Atmo" && v.members[1].empty(),
          "the window shows three tracks and the other two sources");

    foley.hand(10, 1);
    foley.hand(11, 4);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[10] != 1 && atmo.slider[10] != 1, "the source is not shared");
    check(near(dialogue.link->view().others[0].x, 1) && near(dialogue.link->view().others[0].y, 4), "... but shown");
    atmo.hand(7, 0.6);
    atmo.hand(14, 3.5);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[7] == 0.6 && foley.slider[14] == 3.5 && foley.slider[10] == 1 && foley.slider[11] == 4,
          "a wall and the listener reach the others, their sources stay");
    check(dialogue.tick() + foley.tick() + atmo.tick() == 0, "then nothing moves any more");

    foley.slider[32] = 2.5;   // (automation: no hand in the window)
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[32] == 1 && foley.slider[32] == 2.5, "automation stays on its track and is left alone");
    dialogue.hand(9, 0.4);
    settle({ &dialogue, &foley, &atmo });
    check(foley.slider[9] == 0.4 && foley.slider[32] == 2.5, "... also when something else changes");

    dialogue.hand(3, 3);
    settle({ &dialogue, &foley, &atmo });
    check(near(foley.slider[11], 2.9) && foley.slider[10] == 1, "a smaller room: the source comes inside");
    dialogue.hand(31, 2);
    settle({ &dialogue, &foley, &atmo });
    check(near(foley.slider[10], 1) && near(foley.link->view().others[0].x, dialogue.slider[10] * 2),
          "Size scales the places with the room");

    // presets
    dialogue.hand(31, 1);
    settle({ &dialogue, &foley, &atmo });
    foley.hand(10, 3);
    foley.hand(11, 1);
    foley.hand(13, 3);
    foley.hand(14, 2.5);
    settle({ &dialogue, &foley, &atmo });
    dialogue.preset(20, 30, 12);
    settle({ &dialogue, &foley, &atmo });
    check(near(foley.slider[13], 10) && near(foley.slider[14] - foley.slider[11], 1.5) && near(foley.slider[10], 10),
          "a church: every source keeps its distance to the listener");
    dialogue.preset(1.2, 1.5, 2);
    settle({ &dialogue, &foley, &atmo });
    bool inside = true;
    for (const Track* t : { &foley, &atmo })
        inside = inside && t->slider[10] >= 0.1 && t->slider[10] <= 1.1 + 1e-9 && t->slider[11] >= 0.1 &&
                 t->slider[11] <= 1.4 + 1e-9;
    check(inside, "a closet: every source stands inside");

    // free field
    dialogue.preset(6, 5, 3);
    settle({ &dialogue, &foley, &atmo });
    atmo.hand(1, 1);
    atmo.hand(2, 40);
    atmo.hand(3, 40);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[2] == 6 && atmo.slider[2] == 40, "free field: the others keep their room");
    foley.hand(2, 7);
    settle({ &dialogue, &foley, &atmo });
    check(atmo.slider[2] == 40 && dialogue.slider[2] == 7, "... and go on without it");
    atmo.hand(1, 0);
    atmo.hand(2, 6);
    atmo.hand(3, 5);
    settle({ &dialogue, &foley, &atmo });
    check(atmo.slider[2] == 7 && dialogue.slider[2] == 7, "back in the room: it takes the room of the others");
    atmo.hand(1, 1);
    atmo.hand(2, 40);
    settle({ &dialogue, &foley, &atmo });
    atmo.hand(1, 0);
    atmo.preset(9, 8, 3);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[2] == 9 && foley.slider[3] == 8 && atmo.slider[2] == 9,
          "back with a preset: it is the new room of all");

    // a project is closed and opened again
    foley.slider[6] = 0.77;
    const int id = dialogue.link->groupId();
    dialogue.reload();
    foley.reload();
    atmo.reload();
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.link->view().tracks == 3 && dialogue.link->groupId() == id && foley.slider[6] == 0.77,
          "a loaded project: the same group, every track with its saved values");
    foley.hand(6, 0.5);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[6] == 0.5, "... and linked");

    // a second project that also uses A, then a new track in the one that plays
    Track other("Other project", 12, 11);
    other.slider[167] = 1;
    other.link->loaded(id == 77 ? 78 : 77);
    other.running = false;
    settle({ &dialogue, &foley, &atmo, &other });
    other.hand(2, 13);
    settle({ &dialogue, &foley, &atmo, &other });
    check(dialogue.slider[2] == 9 && other.slider[2] == 13 && other.link->view().tracks == 1,
          "two projects with an A each stay apart");
    dialogue.join(0);
    dialogue.join(1);
    check(dialogue.link->view().tracks == 3 && dialogue.slider[2] == 9, "a track joins the A of the project that plays");

    dialogue.join(2);
    foley.hand(2, 4);
    settle({ &dialogue, &foley, &atmo });
    check(dialogue.slider[2] == 9 && atmo.slider[2] == 4 && foley.link->view().members[1] == "Dialogue",
          "a track in B is left alone");
    atmo.link.reset();
    check(foley.link->view().tracks == 1, "a removed track leaves the group");

    std::printf(failures ? "%d failed\n" : "all fine\n", failures);
    return failures ? 1 : 0;
}
