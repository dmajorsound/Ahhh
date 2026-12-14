// Run by the GitHub build on macOS and Windows (and on the Linux test machine): the log behind the note in the footer
// (src/ErrorLog.cpp), in a folder of its own.
//   ahh_log_test <empty folder>
// Checks: entries are written and read back (newest first, problems and notes apart), the note blinks until the log
// was opened, a running mark of a program that is gone becomes a "ended without closing Ahh" problem, the own mark goes
// when the session ends, the log keeps at most kMaxLines entries, the saved report has its header and no home folder
// path, and Clear empties it.
#include "../src/ErrorLog.h"
#include <cstdio>
#include <cstdlib>
#include <memory>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: ahh_log_test <empty folder>\n");
        return 2;
    }
    const juce::File dir(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[1])));
    dir.deleteRecursively();
    dir.createDirectory();
#if JUCE_WINDOWS
    _putenv_s("AHH_LOG_DIR", dir.getFullPathName().toRawUTF8());
#else
    setenv("AHH_LOG_DIR", dir.getFullPathName().toRawUTF8(), 1);
#endif
    using L = ahh::ErrorLog;

    // a mark left by a program that ended without closing Ahh (no program has the id 999999999)
    dir.getChildFile("running").createDirectory();
    dir.getChildFile("running/999999999.txt").replaceWithText("Testhost 1.0 (VST3)\n1765700000000\n");
    {
        auto session = std::make_unique<L>();
        check(L::count() == 1 && L::problems() == 1, "a session that ended without closing Ahh is a problem");
        check(L::recent(1)[0].level == L::kSevere, "... a severe one");
        const auto r = L::recent(5);
        check(r.size() == 1 && juce::String(r[0].text).contains("Testhost 1.0 (VST3)"), "... naming its host");
        check(!dir.getChildFile("running/999999999.txt").exists(), "... and its mark is gone");
        L::setHost("Selftest (VST3)");
        juce::StringArray own;
        for (auto& f : dir.getChildFile("running").findChildFiles(juce::File::findFiles, false, "*.txt")) f.readLines(own);
        check(own.size() >= 1 && own[0] == "Selftest (VST3)", "this session is marked as running, with its host");
        check(L::unseen(), "a new severe problem: the note blinks");
        L::markSeen();
        check(!L::unseen(), "the log was opened: it stops blinking");

        juce::Thread::sleep(5);
        L::add("A note\twith a tab", L::kNote);
        check(L::count() == 2 && L::problems() == 1 && !L::unseen(), "a note does not blink");
        L::add("The output had invalid samples", L::kProblem);
        check(!L::unseen(), "a problem that is not severe does not blink");
        juce::Thread::sleep(5);
        L::add("Host crashed", L::kSevere);
        const auto r2 = L::recent(2);
        check(r2.size() == 2 && r2[0].text == "Host crashed" && r2[1].text == "The output had invalid samples", "newest first");
        check(L::recent(3)[2].text == "A note with a tab", "no tabs in the text");
        check(L::unseen(), "a new severe problem blinks again");

        const juce::File rep = dir.getChildFile("report.txt");
        check(L::saveReport(rep, "Plug-in: Selftest (VST3)"), "the report is saved");
        const juce::String t = rep.loadFileAsString();
        const juce::String home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
        check(t.contains("support@dmajorsound.com") && t.contains("Plug-in: Selftest (VST3)") && t.contains("System: ") &&
                  t.contains("The output had invalid samples"),
              "... with its header and the entries");
        check(home.length() < 2 || !t.contains(home + "/"), "... and without the home folder path");

        for (int i = 0; i < L::kMaxLines + 20; i++) L::add("entry " + std::to_string(i), L::kNote);
        juce::StringArray lines;
        L::logFile().readLines(lines);
        lines.removeEmptyStrings();
        check(L::count() == L::kMaxLines && lines.size() == L::kMaxLines, "the log keeps the newest kMaxLines entries");
        check(L::recent(1)[0].text == "entry " + std::to_string(L::kMaxLines + 19), "... the newest one last");

        L::clear();
        check(L::count() == 0 && !L::unseen(), "Clear empties the log");
    }
    check(dir.getChildFile("running").findChildFiles(juce::File::findFiles, false, "*.txt").isEmpty(),
          "the session ended: its mark is gone");
    {
        // a new session after a clean end: nothing to report
        auto session = std::make_unique<L>();
        check(L::count() == 0, "a clean end leaves no problem");
    }
    dir.deleteRecursively();
    std::printf(failures == 0 ? "all passed\n" : "%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
