// The notes in the footer of the plug-in window: a newer release (with its download), what the host automates, and the
// log. The script draws them; here the editor collects what they say and does what a click asks for.
#include "PluginEditor.h"
#include <cstdlib>

// ---- the update note (as in OLAAF) ----
// its tooltip in every phase (see sendUpdateNote); direct: there is an installer for this system
static std::string updateTip(int phase, bool direct, const std::string& version, const std::string& error) {
    const std::string name = "Ahh " + version;
    switch (phase) {
        case 1:
            return direct ? name + " is out. Click to download and install it - quit your DAW before you click Install. "
                                   "Right-click: download only, the download folder, what's new."
                          : name + " is out. Click to open the download page.";
        case 2:
            return "Downloading " + name + " to " + ahh::UpdateCheck::folder().getFullPathName().toStdString() +
                   ". The installer opens when it is there.";
        case 3:
            return name +
                   " is downloaded. Click to install - quit your DAW before you click Install. Right-click: show the file.";
        case 4:
            return name + " could not be downloaded (" + error + "). Click to try again, right-click to open the page instead.";
        default: return {};
    }
}

// a newer release on GitHub: the script shows a small button in the footer (string 1000 = its version, 1001 = the tooltip)
// - updav: 0 nothing, 1 "x is out", 2 downloading (updprog 0..1, -1 = size unknown), 3 downloaded, 4 failed
void AhhEditor::sendUpdateNote() {
    auto& g = *proc.engine.gen;
    if (updState != 1) {
        updState = ahh::UpdateCheck::state(&updTag, &updUrl);
        if (updState == 1) g.setString(1000, updTag.c_str());
    }
    double prog = 0.0;
    std::string path, err;
    int dl = ahh::UpdateCheck::downloadState(&prog, &path, &err);
    int phase = updState != 1 ? 0 : (dl == 1 ? 2 : (dl == 2 ? 3 : (dl == 3 ? 4 : 1)));
#if JUCE_LINUX
    if (const char* t = std::getenv("AHH_TEST_UPDPHASE")) {
        if (updState == 1) {
            phase = juce::jlimit(1, 4, std::atoi(t));
            prog = 0.42;
            err = "the connection broke off";
        }
    }
#endif
    if (phase != updPhase) {
        updPhase = phase;
        const bool direct = !ahh::UpdateCheck::assetUrl().empty();
        const std::string v = updTag.size() > 1 && (updTag[0] == 'v' || updTag[0] == 'V') ? updTag.substr(1) : updTag;
        const std::string tip = updateTip(phase, direct, v, err);
        g.setString(1001, tip.c_str());
        g.setString(1000, v.c_str());
    }
    g.g_updav = (double)phase;
    g.g_updprog = prog;
}

// a click: download and install; when the file is there: install; without an installer for this system: the release page
void AhhEditor::updateClick() {
    if (updState != 1) return;
    std::string path;
    const int dl = ahh::UpdateCheck::downloadState(nullptr, &path, nullptr);
    if (ahh::UpdateCheck::assetUrl().empty()) ahh::UpdateCheck::openPage(updUrl);
    else if (dl == 2) ahh::UpdateCheck::installStart(path);
    else if (dl != 1) ahh::UpdateCheck::downloadStart(true);
}

// a right-click: download and install, download only, where to, what's new
void AhhEditor::updateMenu() {
    if (updState != 1) return;
    std::string path;
    const int dl = ahh::UpdateCheck::downloadState(nullptr, &path, nullptr);
    const bool direct = !ahh::UpdateCheck::assetUrl().empty();
    const juce::File dir = ahh::UpdateCheck::folder();
    juce::PopupMenu m;
    if (dl == 2) {
        m.addItem(3, "Install now");
#if JUCE_MAC
        m.addItem(4, "Show in Finder");
#else
        m.addItem(4, "Show in Explorer");
#endif
        m.addSeparator();
    } else {
        m.addItem(1, "Download and install", direct && dl != 1);
        m.addItem(2, "Download only (install later)", direct && dl != 1);
        m.addSeparator();
    }
    m.addItem(5, "Download to: " + dir.getFileName() + juce::String::fromUTF8(" \xe2\x80\xa6"), dl != 1);
    m.addItem(6, "What's new (release page)");
    juce::Component::SafePointer<AhhEditor> self(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition(), [self, path, dir](int cmd) {
        if (self == nullptr) return;
        if (cmd == 1 || cmd == 2) ahh::UpdateCheck::downloadStart(cmd == 1);
        else if (cmd == 3) ahh::UpdateCheck::installStart(path);
        else if (cmd == 4) ahh::UpdateCheck::reveal(path);
        else if (cmd == 6) ahh::UpdateCheck::openPage(self->updUrl);
        else if (cmd == 5) {
            self->folderChooser = std::make_unique<juce::FileChooser>("Ahh: choose where updates are downloaded to", dir);
            self->folderChooser->launchAsync(juce::FileBrowserComponent::openMode |
                                                 juce::FileBrowserComponent::canSelectDirectories,
                                             [](const juce::FileChooser& fc) {
                                                 const juce::File f = fc.getResult();
                                                 if (f.isDirectory()) ahh::UpdateCheck::setFolder(f, true);
                                             });
        }
    });
}

// ---- the automation note ----
// the parameters the host moved in the last 1.5 s (automation lanes, the host's own parameter
// window) - the script shows them in the footer: autn = how many, string 1002 = "Automation: Room size, Morph +2"
void AhhEditor::sendAutomationNote() {
    auto& g = *proc.engine.gen;
    const double now = juce::Time::getMillisecondCounterHiRes();
    std::string names;
    int n = 0;
    for (int i = 0; i < ahh::kNumSliders; i++) {
        const double t = proc.engine.hostMoveMs[ahh::kSliders[i].idx].load(std::memory_order_relaxed);
        if (t <= 0.0 || now - t > 1500.0) continue;
        if (++n <= 3) {
            std::string lb = ahh::kSliders[i].label ? ahh::kSliders[i].label : "";
            // "Level Lrs (dB)" -> "Level Lrs"
            const auto cut = lb.find(" (");
            if (cut != std::string::npos) lb.resize(cut);
            names += (n > 1 ? ", " : "") + lb;
        }
    }
    if (n > 3) names += " +" + std::to_string(n - 3);
    if (n != autoN || names != autoNames) {
        autoN = n;
        autoNames = names;
        g.setString(1002, ("Automation: " + names).c_str());
        g.g_autn = (double)n;
        g.g_fbw = 0.0;   // the footer is part of the full frame: draw one
    }
}

// ---- linked rooms (see RoomLink.h): the group for the chip, its list and the Stage View ----
// (rlkRev is 0 in a fresh script: it has nothing yet)
void AhhEditor::sendRoomLink() {
    auto& g = *proc.engine.gen;
    const auto view = proc.roomLink.view();
    if (g.g_rlkrev != 0.0 && view == shownLink) return;
    shownLink = view;
    ahh::showRoomLink(g, view);
}

// ---- the log note (see ErrorLog.h) ----
// "Today 09:41", "Yesterday 18:03", "Dec 12 18:03" (an older year: "2025 Dec 12")
static std::string logWhen(const juce::Time& t) {
    const juce::Time now = juce::Time::getCurrentTime();
    const auto day = [](const juce::Time& x) { return x.getYear() * 400 + x.getDayOfYear(); };
    const juce::Time yesterday = now - juce::RelativeTime::days(1);
    if (day(t) == day(now)) return ("Today " + t.formatted("%H:%M")).toStdString();
    if (day(t) == day(yesterday)) return ("Yesterday " + t.formatted("%H:%M")).toStdString();
    if (t.getYear() == now.getYear())
        return (t.getMonthName(true) + " " + juce::String(t.getDayOfMonth()) + " " + t.formatted("%H:%M")).toStdString();
    return (juce::String(t.getYear()) + " " + t.getMonthName(true) + " " + juce::String(t.getDayOfMonth())).toStdString();
}

// the log as the script shows it: lgn entries, lgp problems among them, lgnew = something new (the dot blinks),
// lgsh rows in the panel (strings 1010 + k time, 1020 + k text, newest first; bit k of lgpm = row k is a problem),
// string 1003 = the label, 1004 = its tooltip
void AhhEditor::logToScript() {
    auto* g = proc.engine.gen.get();
    const int n = ahh::ErrorLog::count(), p = ahh::ErrorLog::problems();
    const auto rec = ahh::ErrorLog::recent(5);
    int mask = 0;
    for (int k = 0; k < (int)rec.size(); k++) {
        g->setString(1010 + k, logWhen(rec[(size_t)k].time).c_str());
        g->setString(1020 + k, rec[(size_t)k].text.c_str());
        if (rec[(size_t)k].level >= ahh::ErrorLog::kProblem) mask |= 1 << k;
    }
    const std::string label = p > 0 ? std::to_string(p) + (p == 1 ? " problem logged" : " problems logged")
                                    : std::to_string(n) + (n == 1 ? " note in the log" : " notes in the log");
    g->setString(1003, label.c_str());
    g->setString(1004, p > 0 ? "Ahh noticed a problem – click to see the log and save it for support@dmajorsound.com"
                             : "Ahh wrote something down – click to see the log");
    g->g_lgn = (double)n;
    g->g_lgp = (double)p;
    // a severe problem that was not seen yet: the dot blinks for kBlinkMs from now (the window opened, or it just
    // happened) - then it stands still, so it never distracts for long
    const bool un = ahh::ErrorLog::unseen();
    if (un && !logUnseen) logBlinkFromMs = juce::Time::getMillisecondCounterHiRes();
    logUnseen = un;
    g->g_lgsh = (double)rec.size();
    g->g_lgpm = (double)mask;
    g->g_fbw = 0.0;   // the footer is part of the full frame: draw one
}

// Whenever the log changed - here or in another instance or
// host - the label, its tooltip and the newest entries go to the script
void AhhEditor::sendLogNote() {
    if (const int cc = ahh::ErrorLog::changeCount(); cc != logChange) {
        logChange = cc;
        logToScript();
    }
    proc.engine.gen->g_lgnew = logUnseen && juce::Time::getMillisecondCounterHiRes() - logBlinkFromMs < kBlinkMs ? 1.0 : 0.0;
}

// the file name for a saved log: Ahh_log_2026-12-14_0941.txt
static juce::String logFileName() { return "Ahh_log_" + juce::Time::getCurrentTime().formatted("%Y-%m-%d_%H%M") + ".txt"; }

// what the log panel asked for (lggo): 1 opened, 2 save, 3 email, 4 clear
void AhhEditor::logAction(int go) {
    if (go == 1) ahh::ErrorLog::markSeen();
    else if (go == 4) ahh::ErrorLog::clear();
    else if (go == 2) logSaveAs();
    else if (go == 3) {
        // EMAIL SUPPORT: the file goes to the desktop (else the home folder) and is shown there, then a new email to
        // support opens in the mail program. An email link cannot carry a file: the person attaches it.
        juce::File dir = juce::File::getSpecialLocation(juce::File::userDesktopDirectory);
        if (!dir.isDirectory()) dir = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
        const juce::File f = dir.getChildFile(logFileName());
        if (!ahh::ErrorLog::saveReport(f, proc.audioInfo())) {
            logSaveAs();   // (no right to write there, e.g. a sandboxed host: the person chooses where)
            return;
        }
        if (std::getenv("AHH_TEST_NOBROWSER") != nullptr) return;
        f.revealToUser();
        const juce::String subject = "Ahh " JucePlugin_VersionString " log";
        const juce::String body = "Hello,\n\nwhat I did when it happened:\n\n\nThe log is attached (" + f.getFileName() +
                                  ", saved on the " + (dir.getFileName().isNotEmpty() ? dir.getFileName() : "computer") +
                                  ").\n";
        juce::Process::openDocument("mailto:support@dmajorsound.com?subject=" + juce::URL::addEscapeChars(subject, false) +
                                        "&body=" + juce::URL::addEscapeChars(body, false),
                                    {});
    }
}

// SAVE LOG FILE: the system's save dialog (desktop and a dated name to start with); the saved file is shown
void AhhEditor::logSaveAs() {
    const juce::File start = juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile(logFileName());
    logChooser = std::make_unique<juce::FileChooser>("Ahh: save the log for support@dmajorsound.com", start, "*.txt");
    juce::Component::SafePointer<AhhEditor> self(this);
    logChooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                                juce::FileBrowserComponent::warnAboutOverwriting,
                            [self](const juce::FileChooser& fc) {
                                const juce::File f = fc.getResult();
                                if (self == nullptr || f == juce::File()) return;
                                if (ahh::ErrorLog::saveReport(f, self->proc.audioInfo())) f.revealToUser();
                            });
}
