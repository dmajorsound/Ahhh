// The script's drawing functions (gfx_rect, gfx_line, gfx_drawstr, gfx_blit, ...), as REAPER's JSFX has them, built on
// JUCE: one image for the screen, off-screen images 0 ... 1023 (gfx_setimgdim, gfx_dest), font slots 0 ... 16.
// The script draws a frame into the screen image; the editor shows it. Position, color and target are the script's
// own variables (gfx_x, gfx_y, gfx_r/g/b/a, gfx_dest), read from the Runtime.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "rt.h"
#include <map>
#include <deque>
#include <unordered_map>

namespace rs {

class JuceGfx : public GfxBackend {
public:
    explicit JuceGfx(Runtime& r) : rt(r) {}

    // called by the editor around each @gfx run
    void beginFrame(int w, int h);
    void endFrame();
    const juce::Image& screen() const { return screenImg; }
    // which parts of the screen changed since the last call (image pixels). The editor repaints only those:
    // a frame in which nothing moved costs no screen output at all, a moving meter only its own area.
    void takeDirty(juce::RectangleList<int>& out);

    // keyboard / window state (filled by the editor)
    std::deque<int> keyQueue;
    bool focused = false, mouseInside = false;
    std::function<bool(int)> isKeyDown;
    std::function<void(int)> onCursor;

    // GfxBackend: one function per gfx_* call of the script (coordinates in pixels of the current target)
    void rect(double x, double y, double w, double h, bool filled) override;
    void line(double x1, double y1, double x2, double y2, bool aa) override;
    void circle(double x, double y, double r, bool fill, bool aa) override;
    void arc(double x, double y, double r, double a1, double a2, bool aa) override;
    void triangle(const double* xy, int npts) override;
    void roundrect(double x, double y, double w, double h, double radius, bool aa) override;
    void ahhicon(double x, double y, double s) override;
    juce::Image iconImg; double iconS = -1; float iconFx = 0, iconFy = 0;   // the icon, drawn once per size (see ahhicon)
    void gradrect(const double* p, int n) override;
    void drawstr(const std::string& s, int flags, double right, double bottom) override;
    void measurestr(const std::string& s, double& w, double& h) override;
    void setfont(int idx, const std::string* face, double sz, int flags) override;
    void setimgdim(int img, int w, int h) override;
    void blit(const double* p, int n) override;
    void setcursor(int id) override { if (onCursor) onCursor(id); }
    double getchar(double c, bool hasArg) override;

private:
    juce::Graphics& G();          // graphics for the current gfx_dest
    juce::Image* destImage();
    juce::Colour colour() const;
    // Text never uses a system font: the plug-in carries its own (Mulish, SIL OFL), so
    // every machine draws the same glyphs with the same widths - whatever fonts are installed or missing there.
    // The one character the font lacks (U+2713, the check mark) is drawn as a path.
    static juce::Typeface::Ptr typeface(bool bold);
    struct FontSlot { juce::Font font { juce::FontOptions() }; std::string key; bool bold = false; bool set = false; };
    // text is the expensive part in JUCE: fonts, string widths and laid-out glyphs are cached
    std::unordered_map<std::string, juce::Font> fontCache;
    std::unordered_map<std::string, float> widthCache;
    std::unordered_map<std::string, juce::Image> textCache;   // rendered strings (font + colour + text): a blit per frame
                                                              // instead of rasterizing glyphs (CoreText on the Mac) every time
    float textWidth(const std::string& s);
    float plainWidth(const juce::Font& f, const std::string& s) const;
    void drawRuns(juce::Graphics& tg, const juce::Font& f, bool bold, const std::string& s, float th);
    FontSlot fonts[17];           // the script's font slots (gfx_setfont)
    int curFont = 0;
    bool inClip = false;   // a clip region is active (direct pixel writes would ignore it)
    const juce::Font& font();     // the current slot's font (a slot never set: the regular face, 13 px)

    Runtime& rt;                  // the script's variables
    juce::Image screenImg;        // the frame the script draws (gfx_dest -1)
    juce::Image shownImg;         // what the editor has been told about (takeDirty)
    std::map<int, juce::Image> images;   // the script's off-screen images
    int gDest = -2;               // which image the cached Graphics draws into
    std::unique_ptr<juce::Graphics> g;
    std::unique_ptr<juce::Image::BitmapData> raw;   // the pixels of the image g draws into
    bool* rawOpaque = nullptr;
    std::map<int, bool> opaque;                     // images known to hold no transparent pixel
    bool screenOpaque = false;
    void dropG();                 // lets go of the cached Graphics (the target changes or its image is replaced)
    bool rawFill(int x, int y, int w, int h, juce::Colour c);
};

} // namespace rs
