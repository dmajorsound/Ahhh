// The plug-in as the host sees it (VST3 / AU / CLAP through JUCE): one host parameter per script slider, the audio
// callback, the state. All sound comes from ahh::Engine; this class only translates between the host and the engine:
//   host parameter  -> engine slider   (syncParamsToEngine, at the start of every block)
//   script edits    -> host parameter  (scriptAutomate / scriptChanged, delivered on the message thread by a timer)
//   project / preset state <-> the script's own @serialize data
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "engine.h"
#include "UpdateCheck.h"
#include "ErrorLog.h"
#include "RoomLink.h"

class AhhProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    AhhProcessor();
    ~AhhProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock(juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // reverb and echoes ring on: the host keeps processing after the clip ends
    double getTailLengthSeconds() const override { return 10.0; }

    // no host programs: presets and snapshots live in the script
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    ahh::Engine engine;   // the script instance (see engine.h)

    // diagnostics (ahh-debug.txt on the desktop): time spent in host notifications and state calls
    struct Diag {
        std::atomic<int> notifyCount { 0 }, stateCount { 0 };
        std::atomic<double> notifyMs { 0 }, notifyMaxMs { 0 }, stateMs { 0 };
    };
    Diag diag;
    juce::CriticalSection engineLock;   // @serialize vs audio (the @gfx thread runs unlocked, as in REAPER)
    // the instance has processed audio or shown its editor: a state arriving now is a preset (the view stays),
    // a state arriving before that is the project being loaded (everything is restored)
    void initForEditor();   // the editor opens before any audio ran: @init and a waiting state first
    bool hasHeldState() const { return heldAny.load(); }   // a state is waiting for the sample rate (see applyHeldState)
    std::atomic<bool> heldAny { false };
    std::atomic<bool> hasRun { false };
    const double createdMs = juce::Time::getMillisecondCounterHiRes();   // a project load sets the state right after creation

    ahh::RoomLink roomLink;   // linked rooms: the group this track shares its room with (see RoomLink.h)
    void updateTrackProperties(const TrackProperties& properties) override;

    // for the saved log (see ErrorLog::report): plug-in format, host, sample rate, block size, track and output format
    std::string audioInfo() const;

private:
    template <class Real> void process(juce::AudioBuffer<Real>& buffer);   // one block, float or double
    template <class Real> void processBypassed(juce::AudioBuffer<Real>& buffer);
    template <class Real> void keepForBypass(const juce::AudioBuffer<Real>& buffer);
    // the newest input samples per channel, room for the longest block + the latency (a power of 2), see processBypassed
    std::vector<std::vector<double>> bypassRing;
    int bypassMask = 0;   // ring length - 1
    int bypassPos = 0;
    void noteBlockTime(juce::int64 startTicks, int samples);
    void reportLatency();
    void syncParamsToEngine();   // host parameter values -> script sliders
    // the script moved a slider (mode: 0 touch begins, 1 touch ends, else a plain value)
    void scriptAutomate(int idx, int mode);
    void scriptChanged(int idx);              // the script changed a slider without automation (idx < 0: all of them)
    void notifyAutomate(int idx, int mode);   // message thread only
    void notifyChanged(int idx);              // message thread only
    void showInHost(int idx, float v);        // message thread only
    void timerCallback() override;            // delivers notifications the script raised on the audio thread

    std::vector<juce::RangedAudioParameter*> paramBySlider;   // index = JSFX slider number
    // per slider: the value last exchanged with the host (tells host edits from our own)
    std::unique_ptr<std::atomic<float>[]> lastPushed;
    std::vector<char> touching;                    // per slider: a change gesture is open (begin sent, end not yet)
    std::unique_ptr<std::atomic<int>[]> pending;   // per slider: 1 value, 2 touch begin, 4 touch end, 8 display only
    std::atomic<bool> pendingAny { false };
    juce::SharedResourcePointer<ahh::UpdateCheck> updateCheck;   // one check for all instances
    juce::SharedResourcePointer<ahh::ErrorLog> errorLog;         // the log's session (running mark, crash checks)

    // THE LOG, from the audio thread: it never writes files, it only counts here; logTick() (message thread, once a
    // second) turns the counts into log entries
    std::atomic<int> badBlocks { 0 };          // blocks with invalid output (not a number / infinite)
    std::atomic<int> overBlocks { 0 };         // blocks that took longer than their own length
    std::atomic<float> overWorst { 0.0f };     // the worst of them, in % of the block's length
    std::atomic<double> lastBlockMs { 0.0 };   // when the last block ran (the track format is only judged while audio runs)
    std::atomic<int> blockSamples { 0 };       // the last block's length
    double sampleRateNow = 0.0;                // (prepareToPlay)
    int logTicks = 0;                          // timer ticks since the last logTick
    double lastBadLogMs = -1.0e12, lastOverLogMs = -1.0e12;   // each kind at most once in a while
    double fmtWrongSinceMs = -1.0;                            // the track format has not matched the Output format since then
    int fmtLogged = -1;                                       // the mismatch already written down (track * 16 + output format)
    void logTick();
    void linkTick();              // linked rooms: hands on what was edited here, takes what the other tracks changed
    juce::String trackName;       // (from the host, message thread)
    int lastLatency = -1;         // the latency last reported to the host
    bool prepared = false;        // prepareToPlay has run: the sample rate is known (guarded by engineLock)
    std::vector<float> heldSer;   // a state that arrived before that (guarded by engineLock)
    void applyHeldState();        // reads it, once the sample rate is known
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AhhProcessor)
};
