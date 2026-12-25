// Run by the GitHub build on macOS and Windows (and on the Linux test machine): My rooms, the library every project on the
// computer shares (src/RoomLibrary.cpp), in a folder of its own.
//   ahh_rooms_test <empty folder>
// Checks: a saved room is in the file; the rooms of a project come in once, under a free name when theirs is taken; what was
// deleted, renamed or overwritten does not come back with an old project; a change by another program is seen; a file that
// cannot be written leaves everything as it is.
#include "../src/RoomLibrary.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

using L = ahh::RoomLibrary;

static L::Room room(const char* name, double width) {
    L::Room r;
    r.name = name;
    r.category = 6;
    for (int i = 0; i < L::kValues; i++) r.values[i] = width + i * 0.1;
    return r;
}

static std::string names() {
    std::string s;
    for (const auto& r : L::rooms()) s += (s.empty() ? "" : ",") + r.name;
    return s;
}

// the copy a project keeps: 32 bit floats
static L::Rooms projectCopy(L::Rooms rooms) {
    for (auto& r : rooms)
        for (double& v : r.values) v = (double)(float)v;
    return rooms;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: ahh_rooms_test <empty folder>\n");
        return 2;
    }
    const juce::File dir(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[1])));
    dir.deleteRecursively();
    dir.createDirectory();
#if JUCE_WINDOWS
    _putenv_s("AHH_ROOMS_DIR", dir.getFullPathName().toRawUTF8());
    _putenv_s("AHH_LOG_DIR", dir.getFullPathName().toRawUTF8());
#else
    setenv("AHH_ROOMS_DIR", dir.getFullPathName().toRawUTF8(), 1);
    setenv("AHH_LOG_DIR", dir.getFullPathName().toRawUTF8(), 1);
#endif

    check(L::rooms().empty(), "no file: an empty library");
    const L::Room kitchen = room("Kitchen", 2.7), hall = room("Hall", 12.345),
                  umlaut = room("K\xc3\xbc"
                                "che",
                                3.3);
    check(L::apply({}, { kitchen }) && L::apply({ kitchen }, { kitchen, hall }) && names() == "Kitchen,Hall", "save two rooms");
    check(L::rooms()[1].values[0] == 12.345 && L::rooms()[1].category == 6, "... with their values");

    const L::Rooms oldProject = projectCopy(L::rooms());
    check(L::import(oldProject) && names() == "Kitchen,Hall", "a project with the same rooms brings nothing new");
    check(L::import({ room("Kitchen", 4), umlaut }) && names() == "Kitchen,Hall,Kitchen 2,K\xc3\xbc"
                                                                  "che",
          "another room of the same name comes in as Kitchen 2");
    check(L::import({ room("Kitchen", 4) }) && L::rooms().size() == 4, "... once");

    // the window's copy of the rooms (what the menu shows), then a change in the menu
    L::Rooms before = L::rooms(), after = before;
    after.erase(after.begin());
    check(L::apply(before, after) && names() == "Hall,Kitchen 2,K\xc3\xbc"
                                                "che",
          "delete a room");
    before = after;
    after[0].name = "Church";
    check(L::apply(before, after) && names() == "Church,Kitchen 2,K\xc3\xbc"
                                                "che",
          "rename a room: it keeps its place");
    before = after;
    after[1].values[3] = 99;
    check(L::apply(before, after) && L::rooms()[1].values[3] == 99 && L::rooms().size() == 3, "overwrite a room");
    check(L::import(oldProject) && L::import(projectCopy(before)) &&
              names() == "Church,Kitchen 2,K\xc3\xbc"
                         "che",
          "old projects bring back nothing that was deleted, renamed or overwritten");
    check(L::apply(after, L::Rooms { after[0], after[1], after[2], kitchen }) && L::rooms().size() == 4,
          "a deleted room can be saved again");

    // another program saves a room (its line has the same form)
    const int version = L::version();
    juce::String text = L::file().loadFileAsString();
    L::file().replaceWithText(text.replace("Church", "Chapel"), false, false, "\n");
    L::file().setLastModificationTime(juce::Time::getCurrentTime() + juce::RelativeTime::seconds(5));
    juce::Thread::sleep(1100);
    check(L::version() != version && L::rooms()[0].name == "Chapel", "a change by another program is seen");

    L::Rooms many;
    for (int i = 0; i < 12; i++) many.push_back(room("A long name of 23 bytes", 20 + i));
    check(L::import(many) && L::rooms().back().name == "A long name of 23 by 12", "a long name is cut for its number");

    // a folder in the place of the file: it can neither be read nor written
    L::file().deleteFile();
    L::file().createDirectory();
    const auto count = L::rooms().size();
    check(!L::apply({}, { room("Lost", 1) }) && L::rooms().size() == count, "a file that cannot be written changes nothing");

    dir.deleteRecursively();
    std::printf(failures ? "%d FAILED\n" : "all fine\n", failures);
    return failures ? 1 : 0;
}
