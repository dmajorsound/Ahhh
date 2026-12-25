// Linked rooms in the window: hands the group to the script, which draws the chip, the menu and the other tracks' sources.
#include "RoomLink.h"
#include "gen.h"
#include <algorithm>

namespace ahh {

// rlkTot = tracks in the group, rlkN = sources to draw: 3 values each at rlkB (meters), their names in the strings 960 + k; the
// names in the groups A ... D in the strings 980 ... 983. rlkRev counts up: the window draws once more.
void showRoomLink(Gen& script, const RoomLink::View& view) {
    const int shown = std::min((int)view.others.size(), rt_i32(script.g_rlkmax));
    double* place = script.mem.p + rt_i32(script.g_rlkb);
    for (int k = 0; k < shown; k++, place += 3) {
        const auto& s = view.others[(size_t)k];
        place[0] = s.x;
        place[1] = s.y;
        place[2] = s.z;
        script.setString(960 + k, s.name.c_str());
    }
    for (int k = 0; k < RoomLink::kGroups; k++) script.setString(980 + k, view.members[(size_t)k].c_str());
    script.g_rlkn = shown;
    script.g_rlktot = view.tracks;
    script.g_rlkrev += 1;
}

}   // namespace ahh
