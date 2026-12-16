#pragma once
#include <juce_core/juce_core.h>
#include <string>
#include <vector>

namespace ahh {

// THE LOG: problems Ahh noticed, kept in a text file on this computer so that a person can send it to
// support@dmajorsound.com. Nothing is ever sent by itself.
//
// What goes in (see the callers):
//   severe   - the last session ended without closing Ahh (a crash of the host or a forced quit), a macOS crash report
//              that names Ahh
//   problems - invalid samples (not a number / infinite) at the output (the block is muted), a project Ahh could
//              not read
//   notes    - more work than the audio buffer allows, a failed update download, a track format that does not match
// Rationale (2026-12-14, PR #3, Bernd's decisions after the mockups): a log a person can send to support; the note sits
// left after the version; only a crash blinks (aab6af8) - the log must not distract during work.
// The note in the footer shows problems with a red dot that stands still - it must not distract during work. Only a
// severe problem makes it blink, and only for a few seconds after the window opens, until the log was opened once.
// Notes alone show a gray dot.
//
// The file is shared by every instance and every host on the computer (one line per entry, oldest first, at most
// kMaxLines lines). Where it is: macOS ~/Library/Logs/dmajorsound/Ahh, Windows %APPDATA%\dmajorsound\Ahh\Logs,
// Linux ~/.config/dmajorsound/Ahh/Logs (the test tools set AHH_LOG_DIR instead).
//
// Rationale (2026-12-14, PR #3, 168a12b): a crash or forced quit is found at the next start by the running mark.
// One object lives while any instance of the plug-in exists (juce::SharedResourcePointer, held by every processor):
// it marks the session as running and removes the mark when the last instance goes. A mark that is still there at the
// next start - from a program that is no longer running - means that session ended without closing Ahh.
class ErrorLog {
public:
    ErrorLog();    // session start: the crash checks, then the running mark
    ~ErrorLog();   // session end: the running mark goes

    struct Entry {
        juce::Time time;
        int level = 0;   // kNote, kProblem or kSevere
        std::string text;
    };

    // the host's name for the running mark ("Nuendo 13.0"; set by the first processor)
    static void setHost(const std::string& host);
    // writes one entry (any thread but the audio thread: it takes a lock and writes the file)
    enum Level { kNote = 0, kProblem = 1, kSevere = 2 };
    static void add(const std::string& text, int level);
    // the newest entries first (at most max)
    static std::vector<Entry> recent(int max);
    static int count();       // entries in the log
    static int problems();    // problems among them (severe ones included)
    static bool unseen();     // a severe problem newer than the last time the log was opened
    static void markSeen();   // the log was opened: the note stops blinking (kept in the folder, for every host)
    static void clear();      // empties the log (and forgets the crash reports it listed)
    // changes with every add / clear / markSeen - the window redraws its note when it does
    static int changeCount();

    // the text that is saved for support: a header (version, plug-in format, host, system, audio settings, track
    // format), every entry, and the macOS crash reports that name Ahh. Home folder paths are shortened to "~".
    static std::string report(const std::string& audioInfo);
    // writes report() to a file; false if it could not be written
    static bool saveReport(const juce::File& f, const std::string& audioInfo);

    static juce::File folder();   // where the log lives
    static juce::File logFile();

    static constexpr int kMaxLines = 400;

private:
    juce::File mark;   // this session's running mark
    JUCE_DECLARE_NON_COPYABLE(ErrorLog)
};

}   // namespace ahh
