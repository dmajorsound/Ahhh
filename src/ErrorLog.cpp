// The log of problems Ahh noticed: see ErrorLog.h for what goes in and where it lives.
#include "ErrorLog.h"
#include <mutex>

#if JUCE_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace ahh {

namespace {

// everything below is guarded by mu: the log is shared by every instance (and its threads) in this program
std::mutex mu;
std::vector<ErrorLog::Entry> cache;   // the file as last read (oldest first)
juce::Time cacheStamp;                // the file's modification time when it was read
double cacheCheckedMs = -1.0e9;       // the last look at that time (at most once a second)
int changes = 0;                      // changeCount()
juce::int64 seenMs = -1;              // the time the log was last opened (-1: not read yet)

juce::File seenFile() { return ErrorLog::folder().getChildFile("seen.txt"); }
juce::File crashListFile() { return ErrorLog::folder().getChildFile("crashreports.txt"); }
juce::File crashScanFile() { return ErrorLog::folder().getChildFile("crashscan.txt"); }
juce::File runningFolder() { return ErrorLog::folder().getChildFile("running"); }

// one entry as one line: milliseconds since 1970, the time for people, S (severe), P (problem) or N (note), the text
juce::String toLine(const ErrorLog::Entry& e) {
    return juce::String(e.time.toMilliseconds()) + "\t" + e.time.formatted("%Y-%m-%d %H:%M:%S") + "\t" +
           (e.level >= ErrorLog::kSevere ? "S" : (e.level == ErrorLog::kProblem ? "P" : "N")) + "\t" +
           juce::String::fromUTF8(e.text.c_str());
}

bool fromLine(const juce::String& line, ErrorLog::Entry& e) {
    juce::StringArray f;
    f.addTokens(line, "\t", "");
    if (f.size() < 4) return false;
    e.time = juce::Time(f[0].getLargeIntValue());
    e.level = f[2] == "S" ? ErrorLog::kSevere : (f[2] == "P" ? ErrorLog::kProblem : ErrorLog::kNote);
    // (the text itself never holds a tab, see add)
    e.text = f[3].toStdString();
    return e.time.toMilliseconds() > 0;
}

// reads the file again when another instance or host changed it (caller holds mu)
void refresh(bool force) {
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (!force && now - cacheCheckedMs < 1000.0) return;
    cacheCheckedMs = now;
    const juce::File f = ErrorLog::logFile();
    const juce::Time stamp = f.existsAsFile() ? f.getLastModificationTime() : juce::Time();
    if (seenMs < 0 || force || stamp != cacheStamp) {
        const juce::int64 s = seenFile().loadFileAsString().trim().getLargeIntValue();
        if (s != seenMs) changes++;
        seenMs = s;
    }
    if (!force && stamp == cacheStamp) return;
    cacheStamp = stamp;
    cache.clear();
    juce::StringArray lines;
    f.readLines(lines);
    for (auto& l : lines) {
        ErrorLog::Entry e;
        if (fromLine(l, e)) cache.push_back(e);
    }
    changes++;
}

// "/Users/name/Library/..." -> "~/Library/...": the report carries no one's name
juce::String withoutHome(const juce::String& s) {
    const juce::String home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
    return home.length() > 1 ? s.replace(home, "~") : s;
}

// Is the program with this id still running? (A mark of a running program belongs to another host that is open now.)
bool alive(int pid) {
#if JUCE_WINDOWS
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (h == nullptr) return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    const bool running = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return running;
#else
    return ::kill((pid_t)pid, 0) == 0 || errno == EPERM;
#endif
}

int ownPid() {
#if JUCE_WINDOWS
    return (int)GetCurrentProcessId();
#else
    return (int)::getpid();
#endif
}

// THE CRASH REPORTS OF macOS: after a crash macOS writes a report to ~/Library/Logs/DiagnosticReports (.ips, older
// systems .crash) with every library the program had loaded. A new report that names Ahh goes into the log, and the
// report itself into the saved file - it tells where it crashed. Only reports since the last look (the first time:
// the last 14 days) are read. Other systems: nothing to do (Windows keeps no such report by default).
void scanCrashReports() {
#if JUCE_MAC
    const juce::File dir =
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Library/Logs/DiagnosticReports");
    const juce::int64 now = juce::Time::currentTimeMillis();
    juce::int64 since = crashScanFile().loadFileAsString().trim().getLargeIntValue();
    if (since <= 0) since = now - (juce::int64)14 * 24 * 3600 * 1000;
    crashScanFile().replaceWithText(juce::String(now));
    if (!dir.isDirectory()) return;
    for (const auto& f : dir.findChildFiles(juce::File::findFiles, false, "*.ips;*.crash")) {
        if (f.getLastModificationTime().toMilliseconds() <= since || f.getSize() > 8 * 1024 * 1024) continue;
        const juce::String text = f.loadFileAsString();
        // the plug-in's file names and its bundle id (the bundle id still carries the first name, see CMakeLists.txt)
        if (!(text.contains("Ahh.vst3") || text.contains("Ahh.component") || text.contains("Ahh.clap") ||
              text.contains("com.dmajorsound.Roomservice")))
            continue;
        // "Nuendo-2026-12-14-094102.ips" -> "Nuendo"
        const juce::String prog = f.getFileNameWithoutExtension().upToFirstOccurrenceOf("-", false, false);
        // (the dash as UTF-8 bytes in a std::string: a juce::String made from a char literal takes ASCII only)
        ErrorLog::add((prog + " crashed " + f.getLastModificationTime().formatted("%Y-%m-%d %H:%M")).toStdString() +
                          " \xe2\x80\x93 the macOS crash report names Ahh",
                      ErrorLog::kSevere);
        crashListFile().appendText(f.getFullPathName() + "\n");
    }
#endif
}

// THE RUNNING MARKS: running/<program id>.txt while Ahh is loaded in that program. A mark of a program that is gone
// means it ended without closing Ahh - the host crashed (whatever caused it) or was forced to quit.
void scanRunningMarks() {
    for (const auto& f : runningFolder().findChildFiles(juce::File::findFiles, false, "*.txt")) {
        const int pid = f.getFileNameWithoutExtension().getIntValue();
        if (pid <= 0 || alive(pid)) continue;
        juce::StringArray l;
        f.readLines(l);
        const juce::String host = l[0].isNotEmpty() ? l[0] : juce::String("the host");
        // (when that session began is in the mark's second line; the report does not need it)
        ErrorLog::add((host + " ended without closing Ahh last time (crash or forced quit)").toStdString(), ErrorLog::kSevere);
        f.deleteFile();
    }
}

std::string hostName = "the host";

}   // namespace

juce::File ErrorLog::folder() {
    if (const char* d = std::getenv("AHH_LOG_DIR")) return juce::File(juce::String::fromUTF8(d));
#if JUCE_MAC
    return juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Library/Logs/dmajorsound/Ahh");
#else
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("dmajorsound/Ahh/Logs");
#endif
}

juce::File ErrorLog::logFile() { return folder().getChildFile("Ahh.log"); }

ErrorLog::ErrorLog() {
    folder().createDirectory();
    runningFolder().createDirectory();
    scanRunningMarks();
    scanCrashReports();
    mark = runningFolder().getChildFile(juce::String(ownPid()) + ".txt");
    mark.replaceWithText(juce::String::fromUTF8(hostName.c_str()) + "\n" + juce::String(juce::Time::currentTimeMillis()) +
                         "\n");
}

ErrorLog::~ErrorLog() { mark.deleteFile(); }

void ErrorLog::setHost(const std::string& host) {
    std::lock_guard<std::mutex> l(mu);
    hostName = host;
    const juce::File m = runningFolder().getChildFile(juce::String(ownPid()) + ".txt");
    if (m.existsAsFile()) {
        juce::StringArray lines;
        m.readLines(lines);
        m.replaceWithText(juce::String::fromUTF8(host.c_str()) + "\n" + lines[1] + "\n");
    }
}

void ErrorLog::add(const std::string& text, int level) {
    std::lock_guard<std::mutex> l(mu);
    refresh(true);
    Entry e;
    e.time = juce::Time::getCurrentTime();
    e.level = level;
    // one line per entry: no tabs or line breaks in the text
    e.text = juce::String::fromUTF8(text.c_str()).replaceCharacters("\t\r\n", "   ").toStdString();
    cache.push_back(e);
    const juce::File f = logFile();
    f.getParentDirectory().createDirectory();
    if (cache.size() > (size_t)kMaxLines) {
        // too long: only the newest kMaxLines stay
        cache.erase(cache.begin(), cache.end() - kMaxLines);
        juce::String all;
        for (auto& c : cache) all << toLine(c) << "\n";
        f.replaceWithText(all);
    } else f.appendText(toLine(e) + "\n");
    cacheStamp = f.getLastModificationTime();
    changes++;
}

std::vector<ErrorLog::Entry> ErrorLog::recent(int max) {
    std::lock_guard<std::mutex> l(mu);
    refresh(false);
    std::vector<Entry> r;
    for (auto it = cache.rbegin(); it != cache.rend() && (int)r.size() < max; ++it) r.push_back(*it);
    return r;
}

int ErrorLog::count() {
    std::lock_guard<std::mutex> l(mu);
    refresh(false);
    return (int)cache.size();
}

int ErrorLog::problems() {
    std::lock_guard<std::mutex> l(mu);
    refresh(false);
    int n = 0;
    for (auto& e : cache) n += e.level >= kProblem ? 1 : 0;
    return n;
}

bool ErrorLog::unseen() {
    std::lock_guard<std::mutex> l(mu);
    refresh(false);
    for (auto& e : cache)
        if (e.level >= kSevere && e.time.toMilliseconds() > seenMs) return true;
    return false;
}

void ErrorLog::markSeen() {
    std::lock_guard<std::mutex> l(mu);
    seenMs = juce::Time::currentTimeMillis();
    seenFile().replaceWithText(juce::String(seenMs));
    changes++;
}

void ErrorLog::clear() {
    std::lock_guard<std::mutex> l(mu);
    cache.clear();
    logFile().replaceWithText({});
    cacheStamp = logFile().getLastModificationTime();
    crashListFile().deleteFile();
    seenMs = juce::Time::currentTimeMillis();
    seenFile().replaceWithText(juce::String(seenMs));
    changes++;
}

int ErrorLog::changeCount() {
    std::lock_guard<std::mutex> l(mu);
    refresh(false);
    return changes;
}

std::string ErrorLog::report(const std::string& audioInfo) {
    juce::String r;
    r << "Ahh! log - please send this file to support@dmajorsound.com\n";
    r << "Saved " << juce::Time::getCurrentTime().formatted("%Y-%m-%d %H:%M:%S") << "\n\n";
    r << "Ahh " << JucePlugin_VersionString << "\n";
    r << juce::String::fromUTF8(audioInfo.c_str()) << "\n";
    r << "System: " << juce::SystemStats::getOperatingSystemName()
      << (juce::SystemStats::isOperatingSystem64Bit() ? ", 64 bit" : "") << "\n";
    r << "Processor: " << juce::SystemStats::getCpuVendor() << " " << juce::SystemStats::getCpuModel() << ", "
      << juce::SystemStats::getNumCpus() << " cores, " << juce::SystemStats::getMemorySizeInMegabytes() << " MB memory\n\n";
    std::vector<Entry> all;
    juce::StringArray reports;
    {
        std::lock_guard<std::mutex> l(mu);
        refresh(true);
        all = cache;
        crashListFile().readLines(reports);
    }
    r << "Entries (" << (int)all.size() << ", oldest first; S = severe, P = problem, N = note):\n";
    for (auto& e : all)
        r << e.time.formatted("%Y-%m-%d %H:%M:%S") << "  " << (e.level >= kSevere ? "S" : (e.level == kProblem ? "P" : "N"))
          << "  " << juce::String::fromUTF8(e.text.c_str()) << "\n";
    // the crash reports the log listed (macOS), each at most 400 KB
    for (auto& p : reports) {
        const juce::File f(p.trim());
        if (p.trim().isEmpty() || !f.existsAsFile()) continue;
        juce::String t = f.loadFileAsString();
        if (t.length() > 400000) t = t.substring(0, 400000) + "\n[... cut]";
        r << "\n\n==== macOS crash report " << f.getFileName() << " ====\n" << t << "\n";
    }
    return withoutHome(r).toStdString();
}

bool ErrorLog::saveReport(const juce::File& f, const std::string& audioInfo) {
    return f.replaceWithText(juce::String::fromUTF8(report(audioInfo).c_str()));
}

}   // namespace ahh
