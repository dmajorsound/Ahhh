// The plug-in as the host sees it: see PluginProcessor.h for the overview.
#include "PluginProcessor.h"
#include "PluginEditor.h"

// the text a host shows for a list parameter: the entry of the slider's list that belongs to the value
static juce::String enumLabel(const ahh::SliderInfo& s, double v) {
    juce::StringArray items;
    items.addTokens(juce::String::fromUTF8(s.enums), "|", "");
    const double step = s.step > 0 ? s.step : 1.0;
    const int i = (int)std::floor((v - s.lo) / step + 0.5);
    return juce::isPositiveAndBelow(i, items.size()) ? items[i] : juce::String(v);
}

// One float parameter per script slider, with the slider's range, step, default and label. The parameter ID is
// "s<slider number>": it stays the same when sliders are added, so automation in old projects keeps its target.
AhhProcessor::AhhProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::create5point1(), true)
                         .withOutput("Output", juce::AudioChannelSet::create5point1(), true)) {
    paramBySlider.assign(257, nullptr);   // (slider numbers run from 1 to 256)
    lastPushed.reset(new std::atomic<float>[257]);
    for (int i = 0; i < 257; i++) lastPushed[i] = 0.0f;
    touching.assign(257, 0);
    pending.reset(new std::atomic<int>[257]);
    for (int i = 0; i < 257; i++) pending[i] = 0;
    for (int i = 0; i < ahh::kNumSliders; i++) {
        const ahh::SliderInfo& s = ahh::kSliders[i];
        juce::NormalisableRange<float> range((float)s.lo, (float)s.hi, (float)juce::jmax(0.0, s.step));
        auto attr = juce::AudioParameterFloatAttributes();
        // Stereo | 5.1 (and the fixed ITU layout) are set up once, not automated: the host must not switch the format
        // during playback
        if (s.idx == 136 || s.idx == 137) attr = attr.withAutomatable(false);
        if (s.enums) {
            const ahh::SliderInfo* sp = &s;
            attr = attr.withStringFromValueFunction([sp](float v, int) { return enumLabel(*sp, v); });
        }
        auto* p = new juce::AudioParameterFloat(juce::ParameterID("s" + juce::String(s.idx), 1),
                                                juce::String::fromUTF8(s.label), range, (float)s.def, attr);
        addParameter(p);
        paramBySlider[(size_t)s.idx] = p;
        lastPushed[s.idx] = p->convertFrom0to1(p->convertTo0to1((float)s.def));
    }
    engine.onAutomate = [this](int idx, int mode) { scriptAutomate(idx, mode); };
    engine.onChanged = [this](int idx) { scriptChanged(idx); };
    startTimerHz(30);   // delivers the script's parameter edits to the host, see timerCallback
}

AhhProcessor::~AhhProcessor() { stopTimer(); }

// THE BUSES: stereo in / stereo out, or a surround track - 5.1 (or stereo, or mono) in, surround out. The script
// reads the source from channels 1 / 2 and writes six channels when its Output format says 5.1 and six are there (num_ch).
// THE TRACK FORMATS: stereo, 5.1, 7.1 and the Atmos beds 5.1.2 ... 9.1.6 - in the script's numbering (slider136 "Output
// format"), 0 = stereo. The script renders a format only on a track of exactly that format (see hostfmt in the script).
static int formatOf(const juce::AudioChannelSet& s) {
    using S = juce::AudioChannelSet;
    if (s == S::create5point1()) return 1;
    if (s == S::create7point1()) return 2;
    if (s == S::create5point1point2()) return 3;
    if (s == S::create5point1point4()) return 4;
    if (s == S::create7point1point2()) return 5;
    if (s == S::create7point1point4()) return 6;
    if (s == S::create9point1point4()) return 7;
    if (s == S::create9point1point6()) return 8;
    return s == S::stereo() ? 0 : -1;
}

// THE SCRIPT'S CHANNEL ORDER (its pins): L R C LFE, the surrounds (Ls / Rs or Lss / Rss), Lrs Rrs, Lw Rw, Ltf Rtf, Ltm Rtm,
// Ltr Rtr - only those the track has, in this order. JUCE numbers the channels of a set in its own order, so every pin is
// looked up by its channel type: map[pin] = the buffer channel.
static int channelMap(const juce::AudioChannelSet& s, int* map) {
    using C = juce::AudioChannelSet::ChannelType;
    if (s.size() <= 2) {
        for (int i = 0; i < s.size(); i++) map[i] = i;
        return s.size();
    }
    static const C order[16][2] = { { C::left, C::left },
                                    { C::right, C::right },
                                    { C::centre, C::centre },
                                    { C::LFE, C::LFE },
                                    { C::leftSurround, C::leftSurroundSide },
                                    { C::rightSurround, C::rightSurroundSide },
                                    { C::leftSurroundRear, C::leftSurroundRear },
                                    { C::rightSurroundRear, C::rightSurroundRear },
                                    { C::wideLeft, C::wideLeft },
                                    { C::wideRight, C::wideRight },
                                    { C::topFrontLeft, C::topFrontLeft },
                                    { C::topFrontRight, C::topFrontRight },
                                    { C::topSideLeft, C::topSideLeft },
                                    { C::topSideRight, C::topSideRight },
                                    { C::topRearLeft, C::topRearLeft },
                                    { C::topRearRight, C::topRearRight } };
    int n = 0;
    for (auto& t : order) {
        int i = s.getChannelIndexForType(t[0]);
        if (i < 0 && t[1] != t[0]) i = s.getChannelIndexForType(t[1]);
        if (i >= 0) map[n++] = i;
    }
    return n;
}

bool AhhProcessor::isBusesLayoutSupported(const BusesLayout& l) const {
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    const int f = formatOf(out);
    if (f < 0) return false;
    if (f == 0) return in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono();
    // a multichannel output: from mono, stereo, 5.1 or the same format
    return in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono() ||
           in == juce::AudioChannelSet::create5point1() || in == out;
}

// a state that arrived before the host told us the sample rate: read now, after @init at the real rate
// (@init first, then @serialize - the order REAPER uses)
void AhhProcessor::applyHeldState() {
    if (heldSer.empty()) return;
    engine.ensureInit();
    engine.loadState(heldSer, false);
    heldSer.clear();
    heldAny = false;
}

// The host opens the window before it has processed audio (or even before prepareToPlay): the script must have run
// @init and read a waiting state before @gfx draws it.
void AhhProcessor::initForEditor() {
    const juce::ScopedLock l(engineLock);
    engine.ensureInit();
    applyHeldState();
}

// the host announces sample rate and block size, before playback and whenever they change
void AhhProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    int lat = 0;
    {
        const juce::ScopedLock sl(engineLock);
        engine.setSampleRate(sampleRate);
        engine.setBlockSize(samplesPerBlock);
        // @init runs here, not inside the first audio block: the host gets the latency before it starts processing
        // (no restart request out of the first block), and the first block carries no start-up work
        engine.ensureInit();
        prepared = true;
        applyHeldState();
        lat = engine.latency();
    }
    if (lat != lastLatency) {
        lastLatency = lat;
        setLatencySamples(lat);
    }
}

// host / automation -> script: only real host changes are pushed (a value the script wrote itself is not sent back,
// so its double precision survives)
void AhhProcessor::syncParamsToEngine() {
    for (int i = 0; i < ahh::kNumSliders; i++) {
        const int n = ahh::kSliders[i].idx;
        auto* p = paramBySlider[(size_t)n];
        const float v = p->convertFrom0to1(p->getValue());
        const float last = lastPushed[n].load();
        if (v != last) {
            lastPushed[n] = v;
            // a value the script wrote itself comes back from the host as float (VST3 echoes edits): within float
            // precision of the script's own double it is the same value - keep the double
            const double cur = engine.getSlider(n);
            const double tol = 4.0e-7 * juce::jmax(1.0, std::fabs(cur), std::fabs(ahh::kSliders[i].hi - ahh::kSliders[i].lo));
            if (std::fabs((double)v - cur) > tol) {
                engine.setSlider(n, (double)v);
                // (for the automation note)
                engine.hostMoveMs[n].store(juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
            }
        }
    }
}

// script (slider_automate) -> host. Hosts expect parameter edits on the message thread (Steinberg hosts in particular),
// and the script also automates from the audio thread (Motion moves the source every block): those are noted here and
// delivered by the timer.
void AhhProcessor::scriptAutomate(int idx, int mode) {
    if (idx < 1 || idx > 256 || !paramBySlider[(size_t)idx]) return;
    if (juce::MessageManager::existsAndIsCurrentThread()) {
        notifyAutomate(idx, mode);
        return;
    }
    pending[idx].fetch_or(mode == 0 ? 3 : (mode == 1 ? 5 : 1));
    pendingAny = true;
}

// Message thread: hands one script edit to the host - with the gesture brackets hosts need to record automation
// (touch / latch): begin on the first move of a drag, end when the script reports the release.
void AhhProcessor::notifyAutomate(int idx, int mode) {
    auto* p = paramBySlider[(size_t)idx];
    const float v = (float)engine.getSlider(idx);
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    if (mode == 0 && !touching[(size_t)idx]) {
        p->beginChangeGesture();
        touching[(size_t)idx] = 1;
    }
    lastPushed[idx] = p->convertFrom0to1(p->convertTo0to1(v));
    p->setValueNotifyingHost(p->convertTo0to1(v));
    if (mode == 1 && touching[(size_t)idx]) {
        p->endChangeGesture();
        touching[(size_t)idx] = 0;
    }
    const double dt = juce::Time::getMillisecondCounterHiRes() - t0;
    diag.notifyCount++;
    diag.notifyMs = diag.notifyMs + dt;
    if (dt > diag.notifyMaxMs) diag.notifyMaxMs = dt;
}

// script (sliderchange) -> host display
void AhhProcessor::scriptChanged(int idx) {
    if (juce::MessageManager::existsAndIsCurrentThread()) {
        notifyChanged(idx);
        return;
    }
    if (idx < 0) {
        for (int i = 0; i < ahh::kNumSliders; i++) pending[ahh::kSliders[i].idx].fetch_or(8);
    } else if (idx <= 256) pending[idx].fetch_or(8);
    pendingAny = true;
}

// Message thread: the host's display follows a value the script set (a preset, a snapshot, undo) - no gesture
void AhhProcessor::notifyChanged(int idx) {
    for (int i = 0; i < ahh::kNumSliders; i++) {
        const int n = ahh::kSliders[i].idx;
        if (idx >= 0 && n != idx) continue;
        auto* p = paramBySlider[(size_t)n];
        const float v = (float)engine.getSlider(n);
        if (p->convertFrom0to1(p->getValue()) != v) {
            lastPushed[n] = p->convertFrom0to1(p->convertTo0to1(v));
            p->setValueNotifyingHost(p->convertTo0to1(v));
        }
    }
}

// 30 times a second on the message thread: what the script raised on the audio thread since the last call.
// Flags per slider (pending[]): 1 value, 2 touch begins, 4 touch ends, 8 display only.
void AhhProcessor::timerCallback() {
    if (!pendingAny.exchange(false)) return;
    for (int i = 0; i < ahh::kNumSliders; i++) {
        const int n = ahh::kSliders[i].idx;
        const int f = pending[n].exchange(0);
        if (f == 0 || !paramBySlider[(size_t)n]) continue;
        if (f & 7) {
            if ((f & 2) && !touching[(size_t)n]) notifyAutomate(n, 0);
            else notifyAutomate(n, -1);
            if ((f & 4) && touching[(size_t)n]) notifyAutomate(n, 1);
        } else notifyChanged(n);
    }
}

// One audio block: parameters in, transport in, audio through the engine, latency out.
template <class Real> void AhhProcessor::process(juce::AudioBuffer<Real>& buffer) {
    // no ScopedNoDenormals: the script handles denormals itself (assignments flush them, as in EEL2), and FTZ/DAZ
    // would change the arithmetic against the JSFX
    const juce::ScopedLock sl(engineLock);
    hasRun = true;
    syncParamsToEngine();
    ahh::TimeInfo ti;
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (auto bpm = pos->getBpm()) ti.tempo = *bpm;
            if (auto t = pos->getTimeInSeconds()) ti.position = *t;
            if (auto b = pos->getPpqPosition()) ti.beat = *b;
            if (auto sig = pos->getTimeSignature()) {
                ti.tsNum = sig->numerator;
                ti.tsDenom = sig->denominator;
            }
            ti.playState = pos->getIsRecording() ? 5 : (pos->getIsPlaying() ? 1 : 0);
        }
    }
    const int nIn = getTotalNumInputChannels(), nOut = getTotalNumOutputChannels(), n = buffer.getNumSamples();
    // the script's channels in its order (see channelMap). Mono input: the one channel to both script inputs; a narrower
    // input than the output: the script's extra inputs stay silent (the engine fills them with zeros)
    const Real* ins[16];
    Real* outs[16];
    int mi[16], mo[16];
    const auto inSet = getChannelLayoutOfBus(true, 0), outSet = getChannelLayoutOfBus(false, 0);
    const int nmi = channelMap(inSet, mi), nmo = channelMap(outSet, mo);
    const int ni = nIn <= 1 ? 2 : juce::jmin(16, nmi), no = juce::jmin(16, nmo);
    for (int c = 0; c < ni; c++) ins[c] = buffer.getReadPointer(nIn <= 1 ? 0 : mi[c]);
    for (int c = 0; c < no; c++) outs[c] = buffer.getWritePointer(mo[c]);
    engine.inputChannels = nIn;   // (for the input meters: 1 mono, 2 stereo, 6 5.1)
    engine.hostFormat = juce::jmax(0, formatOf(outSet));
    engine.processT<Real>(ins, outs, ni, no, n, ti);
    const int lat = engine.latency();
    if (lat != lastLatency) {
        lastLatency = lat;
        setLatencySamples(lat);
    }
}

void AhhProcessor::processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process(b); }
void AhhProcessor::processBlock(juce::AudioBuffer<double>& b, juce::MidiBuffer&) { process(b); }

static const int kStateMagic = 0x31565352;   // "RSV1", see getStateInformation

// state: magic, slider values (double, exact), the @serialize stream (float32, as REAPER stores it)
void AhhProcessor::getStateInformation(juce::MemoryBlock& dest) {
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const juce::ScopeGuard sg { [&] {
        diag.stateCount++;
        diag.stateMs = diag.stateMs + (juce::Time::getMillisecondCounterHiRes() - t0);
    } };
    juce::MemoryOutputStream os(dest, false);
    std::vector<float> ser;
    std::vector<double> sl((size_t)ahh::kNumSliders);
    {
        const juce::ScopedLock l(engineLock);
        for (int i = 0; i < ahh::kNumSliders; i++) sl[(size_t)i] = engine.getSlider(ahh::kSliders[i].idx);
        if (!heldSer.empty()) ser = heldSer;
        else ser = engine.saveState();
    }
    // the magic number spells "RSV1" (from the plug-in's first name, Roomservice). It is one of the hidden ids: every
    // saved project and preset starts with it, and setStateInformation refuses a state without it - never change it
    os.writeInt(kStateMagic);
    os.writeInt(ahh::kNumSliders);
    for (int i = 0; i < ahh::kNumSliders; i++) {
        os.writeInt(ahh::kSliders[i].idx);
        os.writeDouble(sl[(size_t)i]);
    }
    os.writeInt((int)ser.size());
    for (float f : ser) os.writeFloat(f);
}

// The host hands a state back: a project being loaded, or a preset / an undo step into a running instance. Layout as
// written above. Unknown slider numbers (a state from a newer version) are ignored, missing ones keep their value.
void AhhProcessor::setStateInformation(const void* data, int size) {
    juce::MemoryInputStream is(data, (size_t)size, false);
    if (is.readInt() != kStateMagic) return;
    const int ns = is.readInt();
    std::vector<std::pair<int, double>> sl;
    for (int i = 0; i < ns && !is.isExhausted(); i++) {
        const int n = is.readInt();
        sl.push_back({ n, is.readDouble() });
    }
    const int nf = is.readInt();
    std::vector<float> ser;
    for (int i = 0; i < nf && !is.isExhausted(); i++) ser.push_back(is.readFloat());
    {
        const juce::ScopedLock l(engineLock);
        // project load into an instance that has not run yet: start from a fresh script, so @init sees the stored
        // values (REAPER's order: values, @init, @serialize). A host that prepares the plug-in before it sends the
        // state would otherwise leave an @init with the default values behind.
        if (!hasRun.load()) engine.reset();
        for (auto& [n, v] : sl) engine.setSlider(n, v);
        // no @serialize data: nothing to read (running it would zero its variables)
        const bool preset = hasRun.load() && juce::Time::getMillisecondCounterHiRes() - createdMs > 1500.0;
        if (!ser.empty()) {
            if (prepared) engine.loadState(ser, preset);
            else {
                // sample rate not known yet: read in prepareToPlay
                heldSer = ser;
                heldAny = true;
            }
        }
    }
    // the host's own parameter values follow (it shows and automates them)
    for (auto& [n, v] : sl) {
        if (n < 1 || n > 256 || !paramBySlider[(size_t)n]) continue;
        auto* p = paramBySlider[(size_t)n];
        lastPushed[n] = p->convertFrom0to1(p->convertTo0to1((float)v));
        p->setValueNotifyingHost(p->convertTo0to1((float)v));
    }
}

// (opening the window counts as "has run": a state that arrives afterwards is a preset, the view stays)
juce::AudioProcessorEditor* AhhProcessor::createEditor() {
    hasRun = true;
    return new AhhEditor(*this);
}

// JUCE's entry point: every plug-in format creates its instances through this
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AhhProcessor(); }
