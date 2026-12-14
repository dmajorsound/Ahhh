// The plug-in window. The whole user interface is drawn by the script's @gfx section (as in REAPER): 30 times a second
// the editor hands it the mouse and keyboard state, lets it draw one frame into an image (JuceGfx), and puts the parts
// of the image that changed on screen. The editor itself has no controls - only the update menu is a native menu.
#pragma once
#include "PluginProcessor.h"
#include "JuceGfx.h"

class AhhEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit AhhEditor(AhhProcessor&);
    ~AhhEditor() override;

    void paint(juce::Graphics&) override;   // puts the script's frame on screen (see the .cpp for the three cases)
    void resized() override;

    // every mouse event only updates what the script reads (mouse_x, mouse_y, mouse_cap); it reacts in its next frame
    void mouseMove(const juce::MouseEvent& e) override { mouse(e); }
    void mouseDrag(const juce::MouseEvent& e) override { mouse(e); }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        mouse(e);
    }
    void mouseUp(const juce::MouseEvent& e) override { mouse(e, true); }
    void mouseEnter(const juce::MouseEvent& e) override {
        gfx.mouseInside = true;
        mouse(e);
    }
    void mouseExit(const juce::MouseEvent& e) override {
        gfx.mouseInside = false;
        mouse(e);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override;
    bool keyPressed(const juce::KeyPress& k) override;
    void focusGained(FocusChangeType) override { gfx.focused = true; }
    void focusLost(FocusChangeType) override { gfx.focused = false; }

private:
    void timerCallback() override;   // one frame: see the .cpp
    void mouse(const juce::MouseEvent& e, bool up = false);
    double scale() const;   // device pixels per point the script draws at (1 unless it asked for HiDPI)

    AhhProcessor& proc;
    ahh::JuceGfx gfx;   // the script's drawing surface and its gfx_* functions
    // the update note in the footer: state of the check (1 = a newer release exists), its page and tag, and the phase
    // last told to the script (-1 = none yet; see timerCallback)
    int updState = 0;
    std::string updUrl, updTag;
    int updPhase = -1;
    void updateClick();
    void updateMenu();
    std::unique_ptr<juce::FileChooser> folderChooser;   // "Download to ..." (kept alive while its dialog is open)

    // live resize: frames wait until the size stands still (see timerCallback)
    int lastW = 0, lastH = 0;
    double sizeChangeMs = -1.0e9;
    bool freshEditor = true;   // the first frame of this window: the script must draw everything

    // the computer's dark mode (Interface: System), asked about once a second
    int sysDarkAge = 0;
    bool sysDark = false;

    // frame pacing: no frame before nextFrameMs; how long the last paint took
    double nextFrameMs = 0, lastPaintMs = 0;
    int quietFrames = 0, quietTick = 0;   // frames in a row without a change on screen (idle: 10 frames a second)
    bool inputSeen = false;               // a mouse or key event since the last frame

    // the log note in the footer: the log's change count last handed to the script, and the save dialog
    int logChange = -1;
    bool logUnseen = false;                       // a severe problem not seen yet (see logToScript)
    double logBlinkFromMs = -1.0e12;              // its dot blinks from then on ...
    static constexpr double kBlinkMs = 10000.0;   // ... for 10 s
    void logToScript();
    void logAction(int go);   // what the log panel asked for (lggo)
    void logSaveAs();
    std::unique_ptr<juce::FileChooser> logChooser;

    // the automation note last handed to the script (see timerCallback)
    int autoN = -1;
    std::string autoNames;

    // pixel scale of the screen the window is on (1, 1.25, 1.5, 2 ...), taken from the paint context. A new value
    // counts only when two paints in a row report it, so the frame size cannot flip between two values.
    float lastPaintScale = 1.0f, candidateScale = 1.0f;
    juce::RectangleList<int> dirty;   // the areas the last frame changed
    int liveCap = 0;                  // modifier + button state right now
    int latchedButtons = 0;           // presses since the last @gfx frame (a quick click between two frames is not lost)
    int lastCursor = -1;              // the cursor shape last set (the script asks for one every frame)
    // diagnostics: per-second timing lines appended to ~/Desktop/ahh-debug.txt if that file exists
    juce::File diagFile;
    double diagT0 = 0, lastTick = 0;
    int dFrames = 0, dPaints = 0, dEvents = 0;
    double dGfx = 0, dGfxMax = 0, dGap = 0, dGapMax = 0, dPaint = 0, dPaintMax = 0;
    void diagTick();   // writes one line per second
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AhhEditor)
};
