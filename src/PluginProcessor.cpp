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

static std::string hostDescription();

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
        // Rationale (2026-11-26, af6946e): Stereo | 5.1 beside the logo, not automatable; the same for every format since
        // 1.5.0.
        // Stereo | 5.1 (and the fixed ITU layout) are set up once, not automated: the host must not switch the format
        // during playback
        // Rationale (2026-12-24, linked rooms): the group (167) as well - a track that joins takes over a whole room
        if (s.idx == 136 || s.idx == 137 || s.idx == 167) attr = attr.withAutomatable(false);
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
    // the host's name for the log's running mark ("Nuendo 13.0.40 (VST3)")
    ahh::ErrorLog::setHost(hostDescription());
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

// Rationale (2026-11-29, Atmos phase 1): channel names and order after Dolby (ahh_atmos.md); JUCE's order differs, so every
// channel is mapped by its type, never by its position.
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

// the host and the plug-in format, for the log: "Nuendo (VST3)"
static std::string hostDescription() {
    juce::PluginHostType h;
    const juce::String name = h.type == juce::PluginHostType::UnknownHost ? "An unknown host" : h.getHostDescription();
    return (name + " (" + juce::AudioProcessor::getWrapperTypeDescription(juce::PluginHostType::getPluginLoadedAs()) + ")")
        .toStdString();
}

// the names of the track formats in the script's numbering (formatOf)
static const char* formatName(int f) {
    static const char* n[] = { "Stereo", "5.1", "7.1", "5.1.2", "5.1.4", "7.1.2", "7.1.4", "9.1.4", "9.1.6" };
    return f >= 0 && f <= 8 ? n[f] : "an unknown format";
}

std::string AhhProcessor::audioInfo() const {
    const auto in = getChannelLayoutOfBus(true, 0), out = getChannelLayoutOfBus(false, 0);
    const int of = (int)std::floor(engine.getSlider(136) + 0.5);
    return "Plug-in: " + hostDescription() + "\nAudio: " + juce::String(sampleRateNow, 0).toStdString() + " Hz, blocks of " +
           std::to_string(blockSamples.load()) + " samples\nTrack: " + in.getDescription().toStdString() + " in, " +
           out.getDescription().toStdString() + " out; Output format " + formatName(of);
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
    {
        const juce::ScopedLock sl(engineLock);
        engine.setSampleRate(sampleRate);
        sampleRateNow = sampleRate;
        engine.setBlockSize(samplesPerBlock);
        // @init runs here, not inside the first audio block: the host gets the latency before it starts processing
        // (no restart request out of the first block), and the first block carries no start-up work
        engine.ensureInit();
        prepared = true;
        const int ringLength = juce::nextPowerOfTwo(samplesPerBlock + engine.latency() + 1);
        bypassRing.assign((size_t)juce::jmin(16, getTotalNumInputChannels()), std::vector<double>((size_t)ringLength, 0.0));
        bypassMask = ringLength - 1;
        bypassPos = 0;
        applyHeldState();
    }
    reportLatency();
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
        roomLink.edited(idx);   // (a person in the window; Motion comes from the audio thread and stays on this track)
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
    showInHost(idx, v);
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
            roomLink.edited(n);
            showInHost(n, v);
        }
    }
}

// sets the host's value of a slider - and remembers it, so it does not come back as an edit of the host
void AhhProcessor::showInHost(int idx, float v) {
    auto* p = paramBySlider[(size_t)idx];
    const float normalized = p->convertTo0to1(v);
    lastPushed[idx] = p->convertFrom0to1(normalized);
    p->setValueNotifyingHost(normalized);
}

// 30 times a second on the message thread: what the script raised on the audio thread since the last call.
// Flags per slider (pending[]): 1 value, 2 touch begins, 4 touch ends, 8 display only.
void AhhProcessor::timerCallback() {
    if (++logTicks >= 30) {
        logTicks = 0;
        logTick();
    }
    linkTick();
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

void AhhProcessor::updateTrackProperties(const TrackProperties& properties) {
    if (properties.name.has_value()) trackName = *properties.name;
}

// LINKED ROOMS (see RoomLink.h). What the group changed is written like an edit in this window: the host shows it and saves it
// with the project.
void AhhProcessor::linkTick() {
    ahh::RoomLink::Track now;
    now.group = (int)std::floor(engine.getSlider(167) + 0.5);
    for (size_t i = 0; i < now.room.size(); i++) now.room[i] = engine.getSlider(ahh::RoomLink::kSliders[i]);
    for (int i = 0; i < 3; i++) now.source[i] = engine.getSlider(10 + i);
    now.freeField = engine.getSlider(1) >= 0.5;
    now.running = juce::Time::getMillisecondCounterHiRes() - lastBlockMs.load() < 2000.0;
    now.name = trackName.toStdString();
    const auto changes = roomLink.update(now);
    if (changes.empty()) return;
    {
        const juce::ScopedLock l(engineLock);
        // (all of it in one block: never the new room with the old positions)
        double moved[3] = {};
        bool listener = false;
        for (const auto& [n, v] : changes) {
            if (n >= 10 && n <= 12) moved[n - 10] = v - now.source[n - 10];
            listener = listener || (n >= 13 && n <= 15);
            engine.setSlider(n, v);
        }
        auto& g = *engine.gen;
        g.g_rlkdx = moved[0];
        g.g_rlkdy = moved[1];
        g.g_rlkdz = moved[2];
        g.g_rlklis = listener;
        g.g_rlkmo = g.g_rlkun = 1.0;
    }
    for (const auto& change : changes) showInHost(change.first, (float)change.second);
}

// Once a second on the message thread: what the audio thread counted goes into the log (see ErrorLog.h). Each kind is
// written at most once in ten minutes per instance, so a lasting problem does not fill the log.
void AhhProcessor::logTick() {
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (const int bad = badBlocks.exchange(0); bad > 0 && now - lastBadLogMs > 600000.0) {
        lastBadLogMs = now;
        ahh::ErrorLog::add("Invalid samples at the output (NaN or infinite) – Ahh muted " + std::to_string(bad) +
                               (bad == 1 ? " block" : " blocks"),
                           ahh::ErrorLog::kProblem);
    }
    // more than one block in a second too slow: a note (a single slow block can be the computer, not Ahh)
    const int over = overBlocks.exchange(0);
    const float worst = overWorst.exchange(0.0f);
    if (over >= 3 && now - lastOverLogMs > 600000.0) {
        lastOverLogMs = now;
        ahh::ErrorLog::add("Too slow for the audio buffer: " + std::to_string(over) + " blocks in one second, up to " +
                               std::to_string((int)std::lround(worst)) + " % of the buffer time",
                           ahh::ErrorLog::kNote);
    }
    // the track format does not match the Output format for 5 s while audio runs: a note (the window shows a hint)
    const int tf = engine.hostFormat, of = (int)std::floor(engine.getSlider(136) + 0.5);
    const bool running = now - lastBlockMs.load() < 2000.0;
    if (!running || tf == of) fmtWrongSinceMs = -1.0;
    else if (fmtWrongSinceMs < 0.0) fmtWrongSinceMs = now;
    else if (now - fmtWrongSinceMs > 5000.0 && fmtLogged != tf * 16 + of) {
        fmtLogged = tf * 16 + of;
        ahh::ErrorLog::add(std::string("Track format ") + formatName(tf) + ", Output format " + formatName(of) +
                               " – Ahh plays only on a matching track",
                           ahh::ErrorLog::kNote);
    }
}

// what the host tells about its transport (the defaults of TimeInfo where it says nothing)
static ahh::TimeInfo readTransport(juce::AudioPlayHead* playHead) {
    ahh::TimeInfo ti;
    if (!playHead) return ti;
    const auto pos = playHead->getPosition();
    if (!pos) return ti;
    if (auto bpm = pos->getBpm()) ti.tempo = *bpm;
    if (auto t = pos->getTimeInSeconds()) ti.position = *t;
    if (auto b = pos->getPpqPosition()) ti.beat = *b;
    if (auto sig = pos->getTimeSignature()) {
        ti.tsNum = sig->numerator;
        ti.tsDenom = sig->denominator;
    }
    ti.playState = pos->getIsRecording() ? 5 : (pos->getIsPlaying() ? 1 : 0);
    return ti;
}

// Mutes a block with invalid samples; true when it did. x * 0 is 0 for every number and NaN for NaN and infinity, so one sum
// finds them all.
// Rationale (2026-12-14, PR #3, Bernd's decision): mute the block instead of passing the invalid samples on. A NaN is no
// sound but a calculation error - passed on, it can break every reverb or limiter after Ahh until the project is loaded
// again. In normal work nothing changes.
template <class Real> static bool muteIfInvalid(Real* const* outs, int channels, int samples) {
    Real z = 0;
    for (int c = 0; c < channels; c++)
        for (int i = 0; i < samples; i++) z += outs[c][i] * (Real)0;
    if (z == z) return false;
    for (int c = 0; c < channels; c++) std::fill(outs[c], outs[c] + samples, (Real)0);
    return true;
}

// One audio block: parameters in, transport in, audio through the engine, latency out.
template <class Real> void AhhProcessor::process(juce::AudioBuffer<Real>& buffer) {
    // no ScopedNoDenormals: the script handles denormals itself (assignments flush them, as in EEL2), and FTZ/DAZ
    // would change the arithmetic against the JSFX
    const juce::ScopedLock sl(engineLock);
    const juce::int64 startTicks = juce::Time::getHighResolutionTicks();
    hasRun = true;
    syncParamsToEngine();
    keepForBypass(buffer);
    const int nIn = getTotalNumInputChannels(), n = buffer.getNumSamples();
    // the script's channels in its order (see channelMap). Mono input: the one channel to both script inputs; a narrower
    // input than the output: the script's extra inputs stay silent (the engine fills them with zeros)
    const Real* ins[16];
    Real* outs[16];
    int inMap[16], outMap[16];
    const auto outSet = getChannelLayoutOfBus(false, 0);
    const int nInMap = channelMap(getChannelLayoutOfBus(true, 0), inMap), nOutMap = channelMap(outSet, outMap);
    const int ni = nIn <= 1 ? 2 : juce::jmin(16, nInMap), no = juce::jmin(16, nOutMap);
    for (int c = 0; c < ni; c++) ins[c] = buffer.getReadPointer(nIn <= 1 ? 0 : inMap[c]);
    for (int c = 0; c < no; c++) outs[c] = buffer.getWritePointer(outMap[c]);
    engine.inputChannels = nIn;   // (for the input meters: 1 mono, 2 stereo, 6 5.1)
    engine.hostFormat = juce::jmax(0, formatOf(outSet));
    engine.offline = isNonRealtime();
    engine.processT<Real>(ins, outs, ni, no, n, readTransport(getPlayHead()));
    if (muteIfInvalid(outs, no, n)) badBlocks.fetch_add(1, std::memory_order_relaxed);
    noteBlockTime(startTicks, n);
    reportLatency();
}

// FOR THE LOG (only counted here, see logTick): the time the block took against its own length - not while the host renders
// offline
void AhhProcessor::noteBlockTime(juce::int64 startTicks, int samples) {
    if (!isNonRealtime() && sampleRateNow > 0.0 && samples > 0) {
        const double used = juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - startTicks);
        const float pct = (float)(used * sampleRateNow / samples * 100.0);
        if (pct > 100.0f) {
            overBlocks.fetch_add(1, std::memory_order_relaxed);
            if (pct > overWorst.load(std::memory_order_relaxed)) overWorst.store(pct, std::memory_order_relaxed);
        }
    }
    blockSamples.store(samples, std::memory_order_relaxed);
    lastBlockMs.store(juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
}

// tells the host when the script's latency has changed
void AhhProcessor::reportLatency() {
    const int lat = engine.latency();
    if (lat == lastLatency) return;
    lastLatency = lat;
    setLatencySamples(lat);
}

// BYPASS of the host: the input, as late as the processed sound. A mono input goes to L and R, as in the script.
// Rationale (2026-12-23, bug found in the review, Bernd: fix at once): JUCE's own bypass passes the input on without delay. The
// host still compensates the latency of the limiter, so a bypassed Ahh came 1.5 ms early against the other tracks. The delay
// lines also run while Ahh plays (keepForBypass), so switching leaves no gap.
template <class Real> void AhhProcessor::processBypassed(juce::AudioBuffer<Real>& buffer) {
    const juce::ScopedLock sl(engineLock);
    keepForBypass(buffer);
    const int n = buffer.getNumSamples(), delay = juce::jlimit(0, juce::jmax(0, bypassMask + 1 - n), engine.latency());
    const int nIn = getTotalNumInputChannels();
    int inMap[16], outMap[16];
    const int nInMap = nIn <= 1 ? 2 : channelMap(getChannelLayoutOfBus(true, 0), inMap);
    const int nOutMap = channelMap(getChannelLayoutOfBus(false, 0), outMap);
    if (nIn <= 1) inMap[0] = inMap[1] = 0;
    buffer.clear();
    for (int c = 0; c < juce::jmin(nInMap, nOutMap); c++) {
        if (inMap[c] >= (int)bypassRing.size()) continue;
        const auto& ring = bypassRing[(size_t)inMap[c]];
        Real* out = buffer.getWritePointer(outMap[c]);
        for (int i = 0; i < n; i++) out[i] = (Real)ring[(size_t)((bypassPos - n - delay + i) & bypassMask)];
    }
}

// writes the input block into the bypass delay lines
template <class Real> void AhhProcessor::keepForBypass(const juce::AudioBuffer<Real>& buffer) {
    const int n = buffer.getNumSamples(), nIn = juce::jmin((int)bypassRing.size(), getTotalNumInputChannels());
    for (int c = 0; c < nIn; c++) {
        const Real* in = buffer.getReadPointer(c);
        for (int i = 0; i < n; i++) bypassRing[(size_t)c][(size_t)((bypassPos + i) & bypassMask)] = in[i];
    }
    bypassPos = (bypassPos + n) & bypassMask;
}

void AhhProcessor::processBlockBypassed(juce::AudioBuffer<float>& b, juce::MidiBuffer&) { processBypassed(b); }
void AhhProcessor::processBlockBypassed(juce::AudioBuffer<double>& b, juce::MidiBuffer&) { processBypassed(b); }

void AhhProcessor::processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process(b); }
void AhhProcessor::processBlock(juce::AudioBuffer<double>& b, juce::MidiBuffer&) { process(b); }

static const int kStateMagic = 0x31565352;   // "RSV1", see getStateInformation
static const int kLinkMagic = 0x314b4e4c;    // "LNK1", the group of a linked track

// state: magic, slider values (double, exact), the @serialize stream (float32, as REAPER stores it), the group's number
// Rationale (2026-12-24, linked rooms): the number stands behind everything else - older versions stop reading before it.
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
    os.writeInt(kLinkMagic);
    os.writeInt(roomLink.groupId());
}

// The host hands a state back: a project being loaded, or a preset / an undo step into a running instance. Layout as
// written above. Unknown slider numbers (a state from a newer version) are ignored, missing ones keep their value.
void AhhProcessor::setStateInformation(const void* data, int size) {
    if (size <= 0) return;   // (nothing to read: no state, not a broken one)
    juce::MemoryInputStream is(data, (size_t)size, false);
    if (size < 8 || is.readInt() != kStateMagic) {
        ahh::ErrorLog::add("A project or preset could not be read (not an Ahh state, " + std::to_string(size) + " bytes)",
                           ahh::ErrorLog::kProblem);
        return;
    }
    const int ns = is.readInt();
    std::vector<std::pair<int, double>> sl;
    // a state that ends too early: what is there is used, and the log says so (12 bytes per slider, 4 per float)
    bool cut = false;
    for (int i = 0; i < ns; i++) {
        if (is.getNumBytesRemaining() < 12) {
            cut = true;
            break;
        }
        const int n = is.readInt();
        sl.push_back({ n, is.readDouble() });
    }
    // Rationale (2026-12-24, request: channels of a surround input): new instances on a surround track start with Channels and
    // echoes from the input's channel. A state from before these switches existed sounds as it did: One source, old echoes.
    if (!cut && std::none_of(sl.begin(), sl.end(), [](const auto& s) { return s.first == 168; })) {
        sl.push_back({ 168, 0.0 });
        sl.push_back({ 170, 0.0 });
    }
    int nf = 0;
    if (is.getNumBytesRemaining() >= 4) nf = is.readInt();
    else cut = true;
    std::vector<float> ser;
    for (int i = 0; i < nf; i++) {
        if (is.getNumBytesRemaining() < 4) {
            cut = true;
            break;
        }
        ser.push_back(is.readFloat());
    }
    const int linkId = is.getNumBytesRemaining() >= 8 && is.readInt() == kLinkMagic ? is.readInt() : 0;
    if (cut)
        ahh::ErrorLog::add("A project or preset was read only in part (" + std::to_string(size) + " bytes, cut short)",
                           ahh::ErrorLog::kProblem);
    {
        const juce::ScopedLock l(engineLock);
        // project load into an instance that has not run yet: start from a fresh script, so @init sees the stored
        // values (REAPER's order: values, @init, @serialize). A host that prepares the plug-in before it sends the
        // state would otherwise leave an @init with the default values behind.
        if (!hasRun.load()) engine.reset();
        const bool preset = hasRun.load() && juce::Time::getMillisecondCounterHiRes() - createdMs > 1500.0;
        // Rationale (2026-12-24, linked rooms): a preset changes the room, not which tracks belong together (its room goes to the
        // group like one chosen in the window). A project brings the track back into its group.
        if (preset) {
            for (auto& [n, v] : sl)
                if (n == 167) v = engine.getSlider(167);
            roomLink.allEdited();
        } else roomLink.loaded(linkId);
        for (auto& [n, v] : sl) engine.setSlider(n, v);
        // no @serialize data: nothing to read (running it would zero its variables)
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
        if (n >= 1 && n <= 256 && paramBySlider[(size_t)n]) showInHost(n, (float)v);
    }
}

// (opening the window counts as "has run": a state that arrives afterwards is a preset, the view stays)
juce::AudioProcessorEditor* AhhProcessor::createEditor() {
    hasRun = true;
    return new AhhEditor(*this);
}

// JUCE's entry point: every plug-in format creates its instances through this
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AhhProcessor(); }
