#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "SlotBank.h"
#include "Randomizer.h"

namespace pl
{
/** The sequencer + sampler + FX matrix. Sample-accurate and locked to the song
    position: every sample's playback position is derived from the beat position,
    so it never drifts from the host. */
class Engine
{
public:
    Engine (EngineParams& p, Pattern& pat, SlotBank& b);

    void prepare (double sampleRate, int maxBlock);
    void reset();

    /** Renders `n` samples starting at song position `startBeat` (quarter notes).
        If `playing` is false, voices fade out and FX tails ring on. */
    void process (float* outL, float* outR, int n, double startBeat, double bpm, bool playing);

    /** Audition: plays one slot looped and locked to `startBeat`, optionally with a metronome click.
        Call after process() in the same block; adds into the output. slot = -1 fades out. */
    void addAudition (float* outL, float* outR, int n, double startBeat, double bpm, int slot, bool click);

    /** Plays pattern step `stepIndex` by hand (MIDI pads), drum-machine style: one-shot of the
        step's slice with its pitch, reverse, ratchet, gate and FX; gain scaled by `velocity` 0..1.
        Audio thread only - call between process() calls. */
    void triggerStep (int stepIndex, float velocity);

    // For the UI
    std::atomic<juce::uint32> uiPadHits { 0 };     // bit per step hit by MIDI since the UI last looked
    std::atomic<int> uiPadSlotMask { 0 };          // slots currently sounding from pads
    std::atomic<float> uiVoicePos[kNumSlots];     // 0..1 read position per slot (-1 = silent)
    std::atomic<int> uiSlotMask { 0 };            // slots sounding on the current step
    std::atomic<float> uiAuditionPos { -1.0f };   // 0..1 read position of the audition voice
    std::atomic<int> uiStep { -1 };
    std::atomic<int> uiSlot { -1 };
    std::atomic<int> uiFxMask { 0 };

    /** Set by the engine when auto-mutate fires (UI just repaints). */
    std::atomic<int> mutateCounter { 0 };

    /** Offline renders must not mutate the live pattern. */
    bool allowMutate = true;

    /** Renders `beats` of the sequence to audio, starting at pattern step 1, as if playing live:
        FX tails are pre-rolled (one pattern pass) and, if `withAutoMutate`, Auto-Mutate evolves a
        private copy of the pattern - the live pattern is never touched. */
    static juce::AudioBuffer<float> renderOffline (EngineParams&, const Pattern&, SlotBank&, double sampleRate,
                                                   double bpm, double beats, bool withAutoMutate, int* mutationsOut = nullptr);

private:
    struct Voice
    {
        bool active = false;
        int slot = -1;
        double segStart = 0.0, srcStart = 0.0, gateEnd = 1.0e18;
        int dir = 1;
        bool fadeIn = true;
        float gain = 1.0f, gainTarget = 1.0f;
        int fadeOutLeft = 0;     // only used by the fading voice
        int pitch = 0;           // per-step pitch
        bool useVar = false;     // read the pre-rendered pitched variant
        double rate = 1.0;       // read speed (Speed mode / fallback)
    };

    struct StepState
    {
        bool active = false;
        int slot = -1, ratchet = 1, pitch = 0;
        int slicePos = 0;          // which slice of the loop this step plays (pattern step + offset)
        int slotMask = 0;          // all slots that sound on this step (poly = slot + layers)
        bool reverse = false;
        float gate = 1.0f, gain = 1.0f;
        double stepStart = 0.0, stepLen = 0.25, nominalLen = 0.25;
        int fxMask = 0;
    };

    struct SlotCache
    {
        const float* L = nullptr; const float* R = nullptr;
        int len = 0;
        struct Var { const float* L = nullptr; const float* R = nullptr; int len = 0; } var[kNumPitchVars];
        double loopBeats = 4.0;
        float gl = 1.0f, gr = 1.0f;
    };

    void beginStep (juce::int64 k, double stepStart, double stepLen, double nominal);
    void beginSegment (double segStart, double segLen);
    void startFadeOut (int slot);
    void startFadeOutAll();
    inline void renderVoice (Voice& v, double beat, double fadeBeats, float envScale, float& l, float& r);
    void updateSlotCache();

    struct PadVoice
    {
        bool active = false;
        int step = -1, slot = 0, ratchet = 1, pitch = 0, dir = 1;
        bool useVar = false;
        double t = 0.0, stepLen = 0.25, sliceStart = 0.0, rate = 1.0;
        float gate = 1.0f, gain = 1.0f;
        int fadeOutLeft = 0;
        juce::uint32 age = 0;
    };
    static constexpr int kPadVoices = 24;
    PadVoice pads[kPadVoices];
    juce::uint32 padAge = 0;
    int padFxMask = 0;
    inline void renderPad (PadVoice&, double bps, double fadeBeats, float& l, float& r);
    int alwaysFxMask() const;
    int stepPitch (const Step& s) const   // per-step pitch, locked to the Pitch lane's scale
    {
        return juce::jlimit (-kMaxStepPitch, kMaxStepPitch,
                             quantizePitch (juce::jlimit (-kMaxStepPitch, kMaxStepPitch, s.pitch.load()), (int) params.pitchScale->load()));
    }

    EngineParams& params;
    Pattern& pattern;
    SlotBank& bank;
    juce::Random rng;

    double sr = 44100.0;
    Voice voices[kNumSlots], fades[kNumSlots];   // one voice (+ its crossfade tail) per slot
    StepState cur;
    juce::int64 curStepIndex = std::numeric_limits<juce::int64>::min();
    int curSub = -1;
    juce::int64 lastMutateBlock = -1;
    bool wasPlaying = false;
    double idleBeat = 0.0;   // keeps fading voices moving while stopped
    SlotCache cache[kNumSlots];
    int fadeSamples = 128;

    // ---- audition state
    int auditionPlaying = -1;
    float auditionGain = 0.0f;
    juce::int64 lastClickBeat = std::numeric_limits<juce::int64>::min();
    int clickLeft = 0; double clickPhase = 0.0, clickFreq = 1500.0;

    // ---- FX state
    float fxEnv[kNumFx] {}, fxTarget[kNumFx] {};
    float envCoef = 0.0f, gainCoef = 0.0f, paramCoef = 0.0f;
    float masterGain = 1.0f;
    // filter (TPT SVF)
    float ic1[2] {}, ic2[2] {}, cutoffSm = 800.0f;
    // crusher
    float crushHold[2] {}; float crushCount = 0.0f;
    // ring
    double ringPhase = 0.0;
    // delay
    juce::AudioBuffer<float> delayBuf; int delayWrite = 0; float delaySm = 0.0f;
    // reverb
    juce::Reverb reverb;
    juce::AudioBuffer<float> revSend;
};
} // namespace pl
