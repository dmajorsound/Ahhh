#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace ahh {

// MY ROOMS on this computer: the rooms a person saved, in one text file that every track, project and host shares.
//
// Rationale (2026-12-23, Bernd's decision): before, My rooms lived in each instance's saved state only - a room saved on one
// track was missing on the next one, although the help said "kept on this computer".
// The projects still carry a copy of the rooms: on another computer they join that computer's library (import).
//
// The file has one line per entry, fields separated by tabs:
//   R  category  name  values ...   a room, in the order of the menu
//   S  hash                         a room content this library has had (see Library::seen)
// Where it is: macOS ~/Library/Application Support/dmajorsound/Ahh, Windows %APPDATA%\dmajorsound\Ahh, Linux
// ~/.config/dmajorsound/Ahh (the test tools set AHH_ROOMS_DIR instead).
//
// Rationale (2026-12-23, together with the library): a project can bring back what was deleted or changed since it was saved.
// So the library remembers the hash of every content it ever had, and a project's room comes in only when its content is new.
// A new room under a name that is taken becomes "Name 2". Rejected: the same name replaces the older one - two projects may
// hold two different rooms called "Kitchen", and one of them would be lost.
class RoomLibrary {
public:
    static constexpr int kNameBytes = 24;   // UTF-8, 0 = end (at most 23 bytes)
    static constexpr int kValues = 40;      // the room values (urparam in the script)

    struct Room {
        int category = 0;
        std::string name;
        double values[kValues] = {};
        // name, category and values as a number; the values as 32 bit floats, as a project stores them
        juce::int64 hash() const;
    };
    using Rooms = std::vector<Room>;

    // All functions: message thread only (they may read or write the file), never the audio thread.
    static const Rooms& rooms();   // the library, read again when another host changed the file
    static int version();          // changes with the content of rooms()
    // brings in the rooms of a loaded project; false: the file could not be written, the library is unchanged
    static bool import(const Rooms& fromProject);
    // a person changed the menu from "before" to "after": the same change is made in the library
    static bool apply(const Rooms& before, const Rooms& after);

    static juce::File file();
};

}   // namespace ahh
