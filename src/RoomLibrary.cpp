// The rooms a person saved, shared by every project on the computer: see RoomLibrary.h.
#include "RoomLibrary.h"
#include "ErrorLog.h"
#include <algorithm>
#include <functional>
#include <set>

namespace ahh {

namespace {

using Room = RoomLibrary::Room;
using Rooms = RoomLibrary::Rooms;

struct Library {
    Rooms rooms;
    std::set<juce::int64> seen;   // every content the library has or had (kept: a few bytes per saved room)
};

// The file as last read. Every instance in this program uses it, on the message thread only.
Library cache;
juce::Time cacheStamp;
double cacheCheckedMs = -1.0e9;   // the last look at the file (at most once a second)
int cacheVersion = 0;

juce::String toLine(const Room& r) {
    juce::String s;
    s << "R\t" << r.category << "\t" << juce::String::fromUTF8(r.name.c_str());
    for (double v : r.values) s << "\t" << juce::String(v);
    return s;
}

bool fromLine(const juce::StringArray& fields, Room& r) {
    if (fields.size() < 3 + RoomLibrary::kValues || fields[2].isEmpty()) return false;
    r.category = fields[1].getIntValue();
    r.name = fields[2].toStdString();
    for (int i = 0; i < RoomLibrary::kValues; i++) r.values[i] = fields[3 + i].getDoubleValue();
    return true;
}

// false: the file is there but cannot be read (another program holds it) - then nobody may take the library for empty
bool readFile(Library& lib) {
    if (!RoomLibrary::file().exists()) return true;
    if (!RoomLibrary::file().existsAsFile()) return false;
    juce::FileInputStream in(RoomLibrary::file());
    if (!in.openedOk()) return false;
    while (!in.isExhausted()) {
        juce::StringArray fields;
        fields.addTokens(in.readNextLine(), "\t", "");
        Room r;
        if (fields[0] == "S") lib.seen.insert(fields[1].getLargeIntValue());
        else if (fields[0] == "R" && fromLine(fields, r)) lib.rooms.push_back(r);
    }
    for (const auto& r : lib.rooms) lib.seen.insert(r.hash());
    return true;
}

bool writeFile(const Library& lib) {
    juce::String s;
    for (const auto& r : lib.rooms) s << toLine(r) << "\n";
    for (juce::int64 h : lib.seen) s << "S\t" << h << "\n";
    // (through a temporary file: a crash in between leaves the old library whole)
    return RoomLibrary::file().replaceWithText(s, false, false, "\n");
}

void keep(Library lib) {
    cache = std::move(lib);
    cacheStamp = RoomLibrary::file().getLastModificationTime();
    cacheVersion++;
}

void refresh() {
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - cacheCheckedMs < 1000.0) return;
    cacheCheckedMs = now;
    if (cacheVersion > 0 && RoomLibrary::file().getLastModificationTime() == cacheStamp) return;
    Library lib;
    if (readFile(lib)) keep(std::move(lib));
}

// Reads the library, changes it and writes it back; false: that was not possible, nothing has changed.
bool edit(const std::function<void(Library&)>& change) {
    // one program at a time (at most a second of waiting: a host that hangs must not stop this one)
    juce::InterProcessLock lock("dmajorsound_Ahh_rooms");
    const bool locked = lock.enter(1000);
    RoomLibrary::file().getParentDirectory().createDirectory();
    Library lib;
    bool ok = readFile(lib);
    if (ok) {
        change(lib);
        ok = writeFile(lib);
    }
    if (ok) keep(std::move(lib));
    else ErrorLog::add("My rooms could not be saved for all projects (they stay in this project)", ErrorLog::kNote);
    if (locked) lock.exit();
    return ok;
}

Rooms::iterator findName(Rooms& rooms, const std::string& name) {
    return std::find_if(rooms.begin(), rooms.end(), [&](const Room& r) { return r.name == name; });
}

bool contains(const Rooms& rooms, juce::int64 hash) {
    return std::any_of(rooms.begin(), rooms.end(), [&](const Room& r) { return r.hash() == hash; });
}

// "Kitchen" -> "Kitchen 2" when the library has another room of that name
std::string freeName(Rooms& rooms, const std::string& name) {
    std::string result = name;
    for (int n = 2; findName(rooms, result) != rooms.end(); n++) {
        const std::string number = " " + std::to_string(n);
        juce::String base = juce::String::fromUTF8(name.c_str());
        while (base.getNumBytesAsUTF8() + number.size() > (size_t)RoomLibrary::kNameBytes - 1)
            base = base.dropLastCharacters(1);
        result = base.toStdString() + number;
    }
    return result;
}

}   // namespace

juce::int64 RoomLibrary::Room::hash() const {
    Room stored = *this;
    for (double& v : stored.values) v = (double)(float)v;
    return toLine(stored).hashCode64();
}

juce::File RoomLibrary::file() {
    juce::File folder;
    if (const char* d = std::getenv("AHH_ROOMS_DIR")) folder = juce::File(juce::String::fromUTF8(d));
    else {
        folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
#if JUCE_MAC
        folder = folder.getChildFile("Application Support");   // (JUCE gives ~/Library here)
#endif
        folder = folder.getChildFile("dmajorsound/Ahh");
    }
    return folder.getChildFile("My rooms.txt");
}

const Rooms& RoomLibrary::rooms() {
    refresh();
    return cache.rooms;
}

int RoomLibrary::version() {
    refresh();
    return cacheVersion;
}

bool RoomLibrary::import(const Rooms& fromProject) {
    refresh();
    // nothing new (nearly always): no lock, no writing
    if (std::all_of(fromProject.begin(), fromProject.end(), [](const Room& r) { return cache.seen.count(r.hash()) > 0; }))
        return true;
    return edit([&](Library& lib) {
        for (Room r : fromProject) {
            if (!lib.seen.insert(r.hash()).second) continue;
            r.name = freeName(lib.rooms, r.name);
            lib.seen.insert(r.hash());
            lib.rooms.push_back(r);
        }
    });
}

bool RoomLibrary::apply(const Rooms& before, const Rooms& after) {
    return edit([&](Library& lib) {
        // what is gone or changed: a room that changed in its place keeps the place
        for (size_t i = 0; i < before.size(); i++) {
            const juce::int64 old = before[i].hash();
            if (contains(after, old)) continue;
            const auto it = findName(lib.rooms, before[i].name);
            if (it == lib.rooms.end()) continue;
            if (i < after.size() && !contains(before, after[i].hash())) *it = after[i];
            else lib.rooms.erase(it);
        }
        // what is new
        for (const auto& r : after) {
            lib.seen.insert(r.hash());
            if (contains(before, r.hash())) continue;
            const auto it = findName(lib.rooms, r.name);
            if (it == lib.rooms.end()) lib.rooms.push_back(r);
            else *it = r;
        }
    });
}

}   // namespace ahh
