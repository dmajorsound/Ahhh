// My rooms between the script and the library on this computer (RoomLibrary). The script keeps the rooms in its memory:
// URM slots of URL values at urb: [used, category, name (24 bytes), 40 values].
#include "RoomLibrary.h"
#include "gen.h"
#include <algorithm>

namespace ahh {

namespace {

using Room = RoomLibrary::Room;
using Rooms = RoomLibrary::Rooms;

Rooms readSlots(const double* slot, int count, int size) {
    Rooms rooms;
    for (int u = 0; u < count; u++, slot += size) {
        if (slot[0] <= 0) continue;
        Room r;
        r.category = (int)slot[1];
        for (int i = 0; i < RoomLibrary::kNameBytes - 1 && slot[2 + i] > 0; i++) r.name += (char)(int)slot[2 + i];
        std::copy_n(slot + 2 + RoomLibrary::kNameBytes, RoomLibrary::kValues, r.values);
        if (!r.name.empty()) rooms.push_back(r);
    }
    return rooms;
}

void writeSlots(const Rooms& rooms, double* slot, int count, int size) {
    std::fill_n(slot, count * size, 0.0);
    for (int u = 0; u < std::min(count, (int)rooms.size()); u++, slot += size) {
        const Room& r = rooms[(size_t)u];
        slot[0] = 1;
        slot[1] = r.category;
        for (size_t i = 0; i < std::min(r.name.size(), (size_t)RoomLibrary::kNameBytes - 1); i++)
            slot[2 + i] = (unsigned char)r.name[i];
        std::copy_n(r.values, RoomLibrary::kValues, slot + 2 + RoomLibrary::kNameBytes);
    }
}

}   // namespace

// ahh_rooms(edited): keeps the script's rooms (urb) and the library the same; called by @gfx in every frame and, with
// edited = 1, right after a person saved, changed or deleted a room. urO = the rooms as this instance last got them, urVer = the
// library version they came from, urNew = the project's own rooms wait in urb to be brought in. 1 = the rooms changed.
// When the file cannot be written, the rooms stay as they are in this project - as before the library.
double Gen::ahh_rooms(double edited) {
    double *slots = mem.p + rt_i32(g_urb), *last = mem.p + rt_i32(g_uro);
    const int count = rt_i32(g_urm), size = rt_i32(g_url);
    bool ok = true;
    if (B(g_urnew)) {
        g_urnew = 0;
        g_urver = -1;
        ok = RoomLibrary::import(readSlots(slots, count, size));
    } else if (B(edited)) ok = RoomLibrary::apply(readSlots(last, count, size), readSlots(slots, count, size));
    const int version = RoomLibrary::version();
    if (!ok) {
        std::copy_n(slots, count * size, last);
        g_urver = version;
        return 1;
    }
    if (g_urver == version) return 0;
    g_urver = version;
    writeSlots(RoomLibrary::rooms(), slots, count, size);
    std::copy_n(slots, count * size, last);
    return 1;
}

}   // namespace ahh
