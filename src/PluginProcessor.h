// The plug-in as the host sees it (VST3 / AU / CLAP through JUCE): one host parameter per script slider, the audio
// callback, the state. All sound comes from rs::Engine; this class only translates between the host and the engine:
//   host parameter  -> engine slider   (syncParamsToEngine, at the start of every block)
//   script edits    -> host parameter  (scriptAutomate / scriptChanged, delivered on the message thread by a timer)
//   project / preset state <-> the script's own @serialize data
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "engine.h"
#include "UpdateCheck.h"

class RoomServiceProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    RoomServiceProcessor();
    ~RoomServiceProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock(juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }   // reverb and echoes ring on: the host keeps processing after the clip ends

    // no host programs: presets and snapshots live in the script
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    rs::Engine engine;                           // the script instance (see engine.h)

    // diagnostics (ahh-debug.txt on the desktop): time spent in host notifications and state calls
    struct Diag { std::atomic<int> notifyCount { 0 }, stateCount { 0 }; std::atomic<double> notifyMs { 0 }, notifyMaxMs { 0 }, stateMs { 0 }; };
    Diag diag;
    juce::CriticalSection engineLock;            // @serialize vs audio (the @gfx thread runs unlocked, as in REAPER)
    // the instance has processed audio or shown its editor: a state arriving now is a preset (the view stays),
    // a state arriving before that is the project being loaded (everything is restored)
    void initForEditor();                        // the editor opens before any audio ran: @init and a waiting state first
    bool hasHeldState() const { return heldAny.load(); }   // a state is waiting for the sample rate (see applyHeldState)
    std::atomic<bool> heldAny { false };
    std::atomic<bool> hasRun { false };
    const double createdMs = juce::Time::getMillisecondCounterHiRes();   // a project load sets the state right after creation

private:
    template <class Real> void process(juce::AudioBuffer<Real>& buffer);   // one block, float or double
    void syncParamsToEngine();                   // host parameter values -> script sliders
    void scriptAutomate(int idx, int mode);      // the script moved a slider (mode: 0 touch begins, 1 touch ends, else a plain value)
    void scriptChanged(int idx);                 // the script changed a slider without automation (idx < 0: all of them)
    void notifyAutomate(int idx, int mode);      // message thread only
    void notifyChanged(int idx);                 // message thread only
    void timerCallback() override;               // delivers notifications the script raised on the audio thread

    std::vector<juce::RangedAudioParameter*> paramBySlider;   // index = JSFX slider number
    std::unique_ptr<std::atomic<float>[]> lastPushed;         // per slider: the value last exchanged with the host (tells host edits from our own)
    std::vector<char> touching;                               // per slider: a change gesture is open (begin sent, end not yet)
    std::unique_ptr<std::atomic<int>[]> pending;   // per slider: 1 value, 2 touch begin, 4 touch end, 8 display only
    std::atomic<bool> pendingAny { false };
    juce::SharedResourcePointer<rs::UpdateCheck> updateCheck;   // one check for all instances
    int lastLatency = -1;             // the latency last reported to the host
    bool prepared = false;            // prepareToPlay has run: the sample rate is known (guarded by engineLock)
    std::vector<float> heldSer;       // a state that arrived before that (guarded by engineLock)
    void applyHeldState();            // reads it, once the sample rate is known
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(RoomServiceProcessor)
};
