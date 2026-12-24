// The plug-in window: see PluginEditor.h for the overview.
#include "PluginEditor.h"
#include <cstdlib>

// Sets the window up as the script expects it (size from its @gfx line) and connects the two things
// the script asks the system for: whether a key is held, and the mouse cursor.
AhhEditor::AhhEditor(AhhProcessor& p) : AudioProcessorEditor(&p), proc(p), gfx(*p.engine.gen) {
    setOpaque(true);
    setWantsKeyboardFocus(false);   // the keyboard belongs to the DAW (see syncKeyboard)
    setResizable(true, true);
    setResizeLimits(480, 360, 4000, 3000);
    setSize(760, 574);   // @gfx 760 574
    // the script names special keys by REAPER's codes (four characters packed into a number: 'left', 'rght', ...)
    gfx.isKeyDown = [](int c) {
        using K = juce::KeyPress;
        switch (c) {
            case 1818584692: return K::isKeyCurrentlyDown(K::leftKey);    // 'left'
            case 1919379572: return K::isKeyCurrentlyDown(K::rightKey);   // 'rght'
            case 30064:      return K::isKeyCurrentlyDown(K::upKey);      // 'up'
            case 1685026670: return K::isKeyCurrentlyDown(K::downKey);    // 'down'
            default:         break;
        }
        if (c > 0 && c < 256) {
            return K::isKeyCurrentlyDown(c) ||
                   K::isKeyCurrentlyDown(juce::CharacterFunctions::toUpperCase((juce::juce_wchar)c));
        }
        return false;
    };
    gfx.onCursor = [this](int id) {
        if (id == lastCursor) return;   // the script sets the cursor every frame; only real changes go to the OS
        lastCursor = id;
        using C = juce::MouseCursor;
        C::StandardCursorType t = C::NormalCursor;   // (the numbers are the Windows cursor IDs REAPER uses)
        switch (id) {
            case 32513: t = C::IBeamCursor; break;
            case 32642: t = C::BottomRightCornerResizeCursor; break;
            case 32643: t = C::BottomLeftCornerResizeCursor; break;
            case 32644: t = C::LeftRightResizeCursor; break;
            case 32645: t = C::UpDownResizeCursor; break;
            case 32646: t = C::UpDownLeftRightResizeCursor; break;
            case 32649: t = C::PointingHandCursor; break;
            default:    break;
        }
        setMouseCursor(t);
    };
    diag.open();
    startTimerHz(30);
}

void FrameDiag::open() {
    file = juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("ahh-debug.txt");
    if (!file.existsAsFile()) file = juce::File();
    else file.appendText("\n--- Ahh editor opened " + juce::Time::getCurrentTime().toString(true, true) + "\n");
}

// Once a second one line: the frame count, the time spent in the script's drawing, in painting, in host notifications and in
// state calls
void AhhEditor::writeDiag(double now) {
    if (diag.since == 0) diag.since = now;
    if (now - diag.since < 1000.0) return;
    auto& d = proc.diag;
    const int nc = d.notifyCount.exchange(0), sc = d.stateCount.exchange(0);
    const double nm = d.notifyMs.exchange(0), nmax = d.notifyMaxMs.exchange(0), sm = d.stateMs.exchange(0);
    const auto ms = [](double x) { return juce::String(x, 1); };
    juce::String line;
    line << juce::Time::getCurrentTime().toString(false, true, true) << "  frames " << diag.draw.count << "  gfx avg "
         << ms(diag.draw.average()) << " max " << ms(diag.draw.longest) << " ms  frame gap avg " << ms(diag.gap.average())
         << " max " << ms(diag.gap.longest) << " ms  paints " << diag.paint.count << " avg " << ms(diag.paint.average())
         << " max " << ms(diag.paint.longest) << " ms  mouse events " << diag.events << "  host notify " << nc << " x, "
         << ms(nm) << " ms (max " << ms(nmax) << ")  state " << sc << " x, " << ms(sm) << " ms  scale "
         << juce::String(scale(), 2) << "  size " << gfx.screen().getWidth() << "x" << gfx.screen().getHeight() << "\n";
    diag.file.appendText(line);
    diag.draw = diag.gap = diag.paint = {};
    diag.events = 0;
    diag.since = now;
}

AhhEditor::~AhhEditor() { stopTimer(); }

// The script can ask to draw at the screen's real pixel size (gfx_ext_retina > 0, sharp text on HiDPI screens);
// then all its coordinates are in device pixels and the mouse position is scaled accordingly.
double AhhEditor::scale() const {
    const auto* g = proc.engine.gen.get();
    return g->v_gfx_ext_retina > 0 ? (double)lastPaintScale : 1.0;
}

void AhhEditor::resized() { repaint(); }

// ONE FRAME, 30 times a second:
//   1. skip it if the window is hidden, the last frame was expensive, or the window is being resized (frameIsDue)
//   2. tell the script what it cannot know itself (pixel scale, mouse buttons, the system's dark mode, the footer notes)
//   3. run @gfx - the script draws into the image (drawFrame)
//   4. act on what the script asked for (update click, log panel, manual) and repaint the areas that changed
void AhhEditor::timerCallback() {
    if (!frameIsDue()) return;
    // the script expects @init before @gfx (REAPER guarantees it); a host may show the editor before the first block
    if (proc.engine.needsInit() || proc.hasHeldState()) proc.initForEditor();
    auto& g = *proc.engine.gen;
    const double s = scale();
    if (g.v_gfx_ext_retina > 0) g.v_gfx_ext_retina = s;
    g.v_mouse_cap = liveCap | latchedButtons;   // a press seen since the last frame counts for this frame
    sendSystemLook();
    sendUpdateNote();
    sendAutomationNote();
    sendLogNote();
    sendRoomLink();
    drawFrame(juce::roundToInt(getWidth() * s), juce::roundToInt(getHeight() * s));
    latchedButtons = 0;
    runScriptRequests();
    syncKeyboard();
    g.v_mouse_cap = liveCap;   // the next frame sees the release
    repaintChanges(s);
}

// Is it time for a new frame, and is there anything to see?
bool AhhEditor::frameIsDue() {
    if (!isShowing() || getWidth() <= 0 || getHeight() <= 0) return false;   // closed or hidden window: no frames
    // a frame that took long is followed by a pause at least as long: the host's own window, mouse and keyboard
    // handling always get half of the time, however large the window is (the picture slows down, nothing freezes)
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now < nextFrameMs) return false;
    // Rationale (2026-11-29, 7b5ea33, faster drawing): 10 frames a second while nothing moves; the icon is cached as well (see
    // JuceGfx::ahhicon).
    // A STILL PICTURE: after 2 s without a change on screen and without mouse or keyboard, only every third frame is
    // drawn (10 a second) - nothing moves, so nothing looks slower, and the host gets the time. Any input, any meter or
    // value that moves brings back 30 frames a second at once.
    if (quietFrames > 60 && !inputSeen && (++quietTick % 3) != 0) return false;
    // Rationale (2026-11-26, af6946e): the last frame is stretched until the size stands still.
    // WHILE THE WINDOW IS BEING RESIZED: no new frames - the last one is stretched to the window (paint), which costs nothing.
    // Every new size means new fonts and every text drawn anew; doing that 30 times a second made the resize stutter.
    // 150 ms after the last size change the frame is drawn once at the final size.
    // (the first size: no wait)
    if (getWidth() != lastW || getHeight() != lastH) {
        if (lastW > 0) sizeChangeMs = now;
        lastW = getWidth();
        lastH = getHeight();
    }
    if (now - sizeChangeMs < 150.0) {
        repaint();
        return false;
    }
    return true;
}

// Interface "System": the computer's light / dark setting, asked about once a second (cheap, and the OS rarely changes it)
void AhhEditor::sendSystemLook() {
    if (sysDarkAge-- <= 0) {
        sysDarkAge = 30;
        if (auto* e = std::getenv("AHH_TEST_SYSDARK")) sysDark = e[0] == '1';
        else sysDark = juce::Desktop::getInstance().isDarkModeActive();
    }
    proc.engine.gen->g_sysdark = sysDark ? 1.0 : 0.0;
}

// @gfx: the script draws one frame of w x h pixels into the image. The time it took sets the earliest time of the next one.
void AhhEditor::drawFrame(int w, int h) {
    auto& g = *proc.engine.gen;
    // Rationale (2026-11-26, 1.2.1, bug: a blank window after a quick close and open in the host).
    // a newly opened editor has empty images: the script must draw a whole frame, whatever it believes is still on screen
    // (it only knew a reopened window by a pause of 0.25 s - a quick close and open in the host left the window blank)
    if (freshEditor) {
        g.g_fbw = 0.0;
        freshEditor = false;
    }
    // layout test: every frame drawn in full
    {
        static const bool layoutTest = std::getenv("AHH_TEST_TEXTLOG") != nullptr;
        if (layoutTest) g.g_fbw = 0.0;
    }
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    gfx.beginFrame(w, h);
    proc.engine.runGfx(&gfx, w, h);
    gfx.endFrame();
    const double t1 = juce::Time::getMillisecondCounterHiRes(), busy = (t1 - t0) + lastPaintMs;
    // (the script draws a full frame after a gap of 0.25 s: up to 200 ms the pause keeps the frames closer than that)
    const double pause = busy < 200.0 ? juce::jmax(busy * 0.33, juce::jmin(busy, 200.0 - busy)) : juce::jmin(busy, 250.0);
    nextFrameMs = busy > 16.0 ? t1 + pause : 0.0;
    if (diag.on()) {
        diag.frame(t0, t1);
        writeDiag(t1);
    }
}

// What the script asked for in the frame just drawn (it raises a flag, the editor clears it)
void AhhEditor::runScriptRequests() {
    auto* g = proc.engine.gen.get();
    if (g->g_updgo != 0.0) {   // the footer note: 1 = click, 2 = right-click (the menu)
        const bool menu = g->g_updgo >= 2.0;
        g->g_updgo = 0.0;
        if (menu) updateMenu();
        else updateClick();
    }
    if (g->g_lggo != 0.0) {   // the log panel: 1 opened, 2 save, 3 email, 4 clear
        const int go = (int)g->g_lggo;
        g->g_lggo = 0.0;
        logAction(go);
    }
    if (g->g_mango != 0.0) {   // Help: "Read manual"
        g->g_mango = 0.0;
        if (std::getenv("AHH_TEST_NOBROWSER") == nullptr)
            juce::URL("https://dmajorsound.com/software/ahh/manual.html").launchInDefaultBrowser();
    }
}

// Only what changed goes to the screen: nothing when the picture stands still, a meter's own area when it moves
void AhhEditor::repaintChanges(double s) {
    gfx.takeDirty(dirty);
    quietFrames = dirty.isEmpty() ? quietFrames + 1 : 0;   // (see A STILL PICTURE in frameIsDue)
    inputSeen = false;
    for (const auto& r : dirty) {
        const int x0 = (int)std::floor(r.getX() / s) - 1, y0 = (int)std::floor(r.getY() / s) - 1;
        const int x1 = (int)std::ceil(r.getRight() / s) + 1, y1 = (int)std::ceil(r.getBottom() / s) + 1;
        repaint(x0, y0, x1 - x0, y1 - y0);
    }
}

// Puts the script's image on screen. Three cases: the image has the window's size in points (1:1 copy), it has the
// window's size in device pixels (HiDPI: copied 1:1 in device pixels), or it still has the previous size (stretched
// for the one frame until the script has drawn at the new size).
void AhhEditor::paint(juce::Graphics& g) {
    const double pt0 = juce::Time::getMillisecondCounterHiRes();
    const juce::ScopeGuard sg { [&] {
        lastPaintMs = juce::Time::getMillisecondCounterHiRes() - pt0;
        diag.paint.add(lastPaintMs);
    } };
    const float ps = juce::jlimit(1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (std::abs(ps - lastPaintScale) > 0.01f) {
        if (std::abs(ps - candidateScale) <= 0.01f) lastPaintScale = ps;
        else candidateScale = ps;
    } else candidateScale = lastPaintScale;
    const juce::Image& img = gfx.screen();
    if (!img.isValid()) {
        g.fillAll(juce::Colours::black);
        return;
    }
    const int W = img.getWidth(), H = img.getHeight();
    if (W == getWidth() && H == getHeight()) {
        // one image pixel per point: copy the invalid part only
        const auto r = g.getClipBounds().getIntersection(img.getBounds());
        if (!r.isEmpty()) g.drawImageAt(img.getClippedImage(r), r.getX(), r.getY());
        return;
    }
    if (W == juce::roundToInt(getWidth() * ps) && H == juce::roundToInt(getHeight() * ps)) {
        // HiDPI: the frame was drawn at the screen's pixel size - it goes out 1:1 in device pixels, no resampling
        juce::Graphics::ScopedSaveState ss(g);
        g.addTransform(juce::AffineTransform::scale(1.0f / ps));
        const auto r = g.getClipBounds().expanded(1).getIntersection(img.getBounds());
        if (!r.isEmpty()) g.drawImageAt(img.getClippedImage(r), r.getX(), r.getY());
        return;
    }
    // the frame size is still the one of the previous scale or window size (one frame): stretched for now
    g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
    g.drawImage(img, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
}

// mouse_cap as REAPER defines it: 1 left, 2 right, 64 middle button; 4 Ctrl (Cmd on a Mac), 8 Shift, 16 Alt,
// 32 Ctrl on a Mac. A button press is also latched until the next frame has seen it.
void AhhEditor::mouse(const juce::MouseEvent& e, bool up) {
    diag.events++;
    inputSeen = true;
    auto* g = proc.engine.gen.get();
    const double s = scale();
    g->v_mouse_x = std::floor(e.position.x * s);
    g->v_mouse_y = std::floor(e.position.y * s);
    const auto m = e.mods;
    int cap = 0;
    if (!up) {
        if (m.isLeftButtonDown()) cap |= 1;
        if (m.isRightButtonDown()) cap |= 2;
        if (m.isMiddleButtonDown()) cap |= 64;
    }
#if JUCE_MAC
    if (m.isCommandDown()) cap |= 4;
    if (m.isCtrlDown()) cap |= 32;
#else
    if (m.isCtrlDown()) cap |= 4;
#endif
    if (m.isShiftDown()) cap |= 8;
    if (m.isAltDown()) cap |= 16;
    liveCap = cap;
    latchedButtons |= cap & (1 | 2 | 64);
    g->v_mouse_cap = cap | latchedButtons;
}

// the wheel adds up in mouse_wheel until the script reads and clears it
void AhhEditor::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    mouse(e);
    auto* g = proc.engine.gen.get();
    // Rationale (2026-11-28, 1.3.4, bug: on macOS Shift + wheel arrived as a sideways scroll).
    // Shift + wheel: macOS (and some Windows mice) hand it over as a sideways scroll - for the script it stays the wheel
    // with Shift held (the stereo width in the Stage View, the fine step of the knobs)
    const bool shiftSideways = e.mods.isShiftDown() && w.deltaY == 0.0f && w.deltaX != 0.0f;
    const double dy = shiftSideways ? w.deltaX : w.deltaY;
    g->v_mouse_wheel += dy * (w.isReversed ? -1.0 : 1.0) * 857.0;   // one notch (~0.14) = 120 as in REAPER
    if (!shiftSideways) g->v_mouse_hwheel += w.deltaX * 857.0;
}

// WHO GETS THE KEYBOARD. The window takes the focus only while the script needs it and gives it back right after.
// Rationale (2026-12-24, Bernd's request: "prevent Ahh window from grabbing focus. Having to click back in the DAW to start
// or stop playback isn't convenient"): the window took the focus with every click and kept every key. JUCE itself grabs the
// focus on a click for a component that wants it, so the wish is switched on and off here instead of grabbing in mouseDown.
void AhhEditor::syncKeyboard() {
    const auto now = (Keys)juce::roundToInt(proc.engine.gen->g_keywant);
    if (now == keys) return;
    keys = now;
    setWantsKeyboardFocus(keys != Keys::none);
    if (keys == Keys::none) giveAwayKeyboardFocus();
    // (shortcuts: a window that just opened does not take the keyboard, only a click in it does)
    else if (!hasKeyboardFocus(false) && (keys != Keys::shortcuts || gfx.mouseInside)) grabKeyboardFocus();
}

// Is this key for Ahh? Everything else goes on to the host: typing takes all keys, the empty search leaves space to the DAW
// (play / stop while browsing rooms), the shortcuts take only their own keys - never the number pad, the transport in Nuendo.
bool AhhEditor::usesKey(const juce::KeyPress& k) const {
    using K = juce::KeyPress;
    const int kc = k.getKeyCode();
    switch (keys) {
        case Keys::none:        return false;
        case Keys::typing:      return true;
        case Keys::emptySearch: return kc != K::spaceKey;
        case Keys::shortcuts:   break;
    }
    if (kc >= K::numberPad0 && kc <= K::numberPad9) return false;
    if (kc == K::escapeKey || kc == K::leftKey || kc == K::rightKey || kc == K::upKey || kc == K::downKey) return true;
    const auto mods = k.getModifiers();
    const auto letter = juce::CharacterFunctions::toLowerCase((juce::juce_wchar)kc);
    if (mods.isCtrlDown() || mods.isCommandDown()) return letter == 'z' || letter == 'y';
    // ([ ] and ? by character: they sit on other keys, some with Alt, on other keyboard layouts)
    const auto character = k.getTextCharacter();
    if (character == '[' || character == ']' || character == '?') return true;
    return !mods.isAltDown() && ((kc >= '0' && kc <= '9') || juce::String("vhbeltafz").containsChar(letter));
}

// Keys go into a queue the script empties with gfx_getchar, as REAPER's codes: plain characters as themselves,
// Ctrl/Cmd + letter as 1 ... 26, special keys as their packed names.
bool AhhEditor::keyPressed(const juce::KeyPress& k) {
    if (!usesKey(k)) return false;   // not for Ahh: the host gets it
    using K = juce::KeyPress;
    inputSeen = true;
    const int kc = k.getKeyCode();
    int c = 0;
    if (kc == K::returnKey) c = 13;
    else if (kc == K::escapeKey) c = 27;
    else if (kc == K::backspaceKey) c = 8;
    else if (kc == K::tabKey) c = 9;
    else if (kc == K::deleteKey) c = 6579564;   // 'del'
    else if (kc == K::leftKey) c = 1818584692;
    else if (kc == K::rightKey) c = 1919379572;
    else if (kc == K::upKey) c = 30064;
    else if (kc == K::downKey) c = 1685026670;
    else if (kc == K::homeKey) c = 1752132965;       // 'home'
    else if (kc == K::endKey) c = 6647396;           // 'end'
    else if (kc == K::pageUpKey) c = 1885828464;     // 'pgup'
    else if (kc == K::pageDownKey) c = 1885824110;   // 'pgdn'
    else if (kc == K::insertKey) c = 6909555;        // 'ins'
    else {
        const juce::juce_wchar t = k.getTextCharacter();
        const bool ctrl = k.getModifiers().isCtrlDown() || k.getModifiers().isCommandDown();
        if (ctrl && ((t >= 'a' && t <= 'z') || (t >= 'A' && t <= 'Z')))
            c = (int)(juce::CharacterFunctions::toLowerCase(t) - 'a' + 1);
        else if (t >= 32) c = (int)t;
    }
    if (c) {
        gfx.keyQueue.push_back(c);
        if (gfx.keyQueue.size() > 64) gfx.keyQueue.pop_front();
    }
    return true;
}
