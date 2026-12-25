// OFFSCREEN SCREENSHOT of Ahh! (engine + window code, no host, no display needed):
//   ahhtools shot out.png W H dark "commands"
// commands, separated by ";":  click x y · move x y · wheel x y notches · idle n (frames) · set slider value
//   · print slider (its value to the console) · save file / load file (what a project stores besides the sliders)
// x / y are in the 760-wide design space, so one command list works at every window size (W = 760 x scale).
// Environment: AHH_TEST_SLIDERS="n:v,..." sets sliders first · AHH_TEST_HOSTFMT=8 pretends a 9.1.6 track ·
// AHH_TEST_NOBROWSER=1 no web lookups · AHH_TEST_TEXTLOG=file.txt logs texts and areas for tools/check_layout.py
// AHH_TEST_LINK="<this track>;<other track> <x> <y>;..." = linked rooms (with AHH_TEST_SLIDERS="167:1")
// The input is quiet noise, so meters and spectrum show something.
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine.h"
#include "JuceGfx.h"
#include "RoomLink.h"
using namespace juce;
int shot_main(int argc, char** argv) {
    // My rooms: an empty library of its own (never the one of the person at this computer), unless the caller names a folder
    const File roomsFolder = File::getSpecialLocation(File::tempDirectory).getNonexistentChildFile("ahhtools_rooms", "");
    setenv("AHH_ROOMS_DIR", roomsFolder.getFullPathName().toRawUTF8(), 0);
    if (argc < 6) return 1;
    ScopedJuceInitialiser_GUI gui;
    const int W = atoi(argv[2]), H = atoi(argv[3]);
    const bool dark = atoi(argv[4]) != 0;
    const double k = W / 760.0;
    const int BS = 320;
    ahh::Engine e;
    e.setSampleRate(48000);
    e.setBlockSize(BS);
    auto* g = e.gen.get();
    g->fakeTime = 1000.0;
    std::vector<double> zl((size_t)BS), zr((size_t)BS);
    std::vector<std::vector<double>> ob(16, std::vector<double>((size_t)BS));
    const double* in[2] = { zl.data(), zr.data() };
    double* out[16];
    for (int i = 0; i < 16; i++) out[i] = ob[(size_t)i].data();
    ahh::TimeInfo ti;
    double pos = 0;
    uint32 seed = 1;
    auto audio = [&](int blocks) {
        for (int b = 0; b < blocks; b++) {
            for (int i = 0; i < BS; i++) {
                seed = seed * 1664525u + 1013904223u;
                zl[(size_t)i] = zr[(size_t)i] = ((seed >> 8) / 8388608.0 - 1.0) * 0.2;
            }
            ti.position = pos / 48000.0;
            e.process(in, out, 2, 16, BS, ti);
            pos += BS;
        }
    };
    if (const char* sv = std::getenv("AHH_TEST_SLIDERS")) {
        StringArray t;
        t.addTokens(sv, ",", "");
        for (auto& x : t)
            e.setSlider(x.upToFirstOccurrenceOf(":", false, false).getIntValue(),
                        x.fromFirstOccurrenceOf(":", false, false).getDoubleValue());
    }
    audio(4);
    // the footer notes the plug-in sets: AHH_TEST_UPD="1.6.0" = an update note, AHH_TEST_LOG="<entries>,<problems>,<new 0/1>"
    // = the log note with made-up entries (the first <problems> of them are problems)
    if (const char* u = std::getenv("AHH_TEST_UPD")) {
        g->setString(1000, u);
        g->setString(1001, "update");
        g->g_updav = 1.0;
    }
    if (const char* t = std::getenv("AHH_TEST_LOG")) {
        int n = 0, p = 0, isNew = 1;
        std::sscanf(t, "%d,%d,%d", &n, &p, &isNew);
        static const char* times[] = { "Today 09:41", "Today 09:12", "Dec 12 18:03", "Dec 12 17:55", "Dec 11 10:20" };
        static const char* texts[] = {
            "Invalid samples at the output (NaN or infinite) – Ahh muted 3 blocks",
            "Nuendo 13.0.40 (VST3) ended without closing Ahh last time (crash or forced quit)",
            "A project or preset was read only in part (2048 bytes, cut short)",
            "Too slow for the audio buffer: 4 blocks in one second, up to 132 % of the buffer time",
            "Update download failed: the connection broke off",
        };
        const int sh = jmin(n, 5);
        for (int i = 0; i < sh; i++) {
            g->setString(1010 + i, times[i]);
            g->setString(1020 + i, texts[i]);
        }
        int mask = 0;
        for (int i = 0; i < jmin(p, sh); i++) mask |= 1 << i;
        const std::string lab = p > 0 ? std::to_string(p) + (p == 1 ? " problem logged" : " problems logged")
                                      : std::to_string(n) + (n == 1 ? " note in the log" : " notes in the log");
        g->setString(1003, lab.c_str());
        g->setString(1004, "Ahh noticed a problem – click to see the log and save it for support@dmajorsound.com");
        g->g_lgn = n;
        g->g_lgnew = isNew;
        g->g_lgsh = sh;
        g->g_lgp = p;
        g->g_lgpm = mask;
    }
    // linked rooms: AHH_TEST_LINK="Dialogue 1;Foley 1.2 3.1;Atmo 4.4 3.9" = this track, then the others with their source
    // (x and y in meters, 1.5 m high); the group is slider 167, the group after it has one more track
    if (const char* t = std::getenv("AHH_TEST_LINK")) {
        StringArray tracks;
        tracks.addTokens(String::fromUTF8(t), ";", "");
        ahh::RoomLink::View view;
        view.tracks = tracks.size();
        const int group = jlimit(1, 3, (int)e.getSlider(167));
        for (int i = 0; i < tracks.size(); i++) {
            StringArray w;
            w.addTokens(tracks[i], " ", "");
            const String name = i == 0 ? tracks[i] : w.joinIntoString(" ", 0, w.size() - 2);
            if (i > 0)
                view.others.push_back(
                    { name.toStdString(), w[w.size() - 2].getDoubleValue(), w[w.size() - 1].getDoubleValue(), 1.5 });
            view.members[(size_t)group - 1] += (i > 0 ? ", " : "") + name.toStdString();
        }
        view.members[(size_t)group] = "Dialogue 2 (phone)";
        ahh::showRoomLink(*g, view);
    }
    ahh::JuceGfx gfx(*g);
    auto frame = [&](double mx, double my, int cap) {
        g->fakeTime += 1.0 / 30.0;
        audio(5);
        g->g_sysdark = dark ? 1.0 : 0.0;
        g->v_mouse_x = mx * k;
        g->v_mouse_y = my * k;
        g->v_mouse_cap = cap;
        gfx.beginFrame(W, H);
        e.runGfx(&gfx, W, H);
        gfx.endFrame();
    };
    double lx = 300, ly = 560;
    auto idle = [&](int n) {
        for (int i = 0; i < n; i++) frame(lx, ly, 0);
    };
    idle(8);
    StringArray cmds;
    cmds.addTokens(argv[5], ";", "");
    for (auto& c : cmds) {
        StringArray a;
        a.addTokens(c.trim(), " ", "");
        if (a.size() < 2) continue;
        if (a[0] == "click") {
            lx = a[1].getDoubleValue();
            ly = a[2].getDoubleValue();
            idle(2);
            frame(lx, ly, 1);
            idle(3);
        } else if (a[0] == "drag" && a.size() >= 5) {
            // "drag x y x2 y2 keys hold": pressed at x / y, moved to x2 / y2 in 10 steps, released (hold = 1: still pressed in
            // the picture); keys: 4 = Ctrl/Cmd, 8 = Shift, 16 = Alt
            const double x0 = a[1].getDoubleValue(), y0 = a[2].getDoubleValue();
            const int cap = 1 + a[5].getIntValue();
            lx = x0;
            ly = y0;
            idle(2);
            for (int i = 0; i <= 10; i++) {
                lx = x0 + (a[3].getDoubleValue() - x0) * i / 10.0;
                ly = y0 + (a[4].getDoubleValue() - y0) * i / 10.0;
                frame(lx, ly, cap);
            }
            if (a[6].getIntValue() == 0) idle(3);
        } else if (a[0] == "move") {
            lx = a[1].getDoubleValue();
            ly = a[2].getDoubleValue();
            idle(2);
        } else if (a[0] == "wheel" && a.size() >= 4) {
            // "wheel x y notches": the mouse wheel over x / y (one notch = 120, as in the plugin; + = up)
            lx = a[1].getDoubleValue();
            ly = a[2].getDoubleValue();
            idle(2);
            g->v_mouse_wheel += a[3].getDoubleValue() * 120.0;
            idle(3);
        } else if (a[0] == "idle") idle(a[1].getIntValue());
        else if (a[0] == "set") e.setSlider(a[1].getIntValue(), a[2].getDoubleValue());
        else if (a[0] == "print") printf("%d = %g\n", a[1].getIntValue(), e.getSlider(a[1].getIntValue()));
        else if (a[0] == "save") {
            const auto state = e.saveState();
            File(a[1]).replaceWithData(state.data(), state.size() * sizeof(float));
        } else if (a[0] == "load") {
            MemoryBlock data;
            File(a[1]).loadFileAsData(data);
            const auto* v = static_cast<const float*>(data.getData());
            e.loadState({ v, v + data.getSize() / sizeof(float) });
        }
    }
    idle(4);
    File f(argv[1]);
    f.deleteFile();
    FileOutputStream fos(f);
    PNGImageFormat().writeImageToStream(gfx.screen(), fos);
    return 0;
}
