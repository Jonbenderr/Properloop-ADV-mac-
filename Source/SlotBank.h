#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include "Params.h"
#include <memory>
#include <vector>

namespace pl
{
/** Immutable decoded audio for one loaded file. Always stereo. */
struct SourceAudio
{
    juce::AudioBuffer<float> buffer;
    double sampleRate = 44100.0;
    juce::String name;
    juce::File file;
    std::vector<float> peaks;      // 2048 bins of max |x|, for drawing
    float peakMax = 1.0f;
    int detectedBeats = 4;
    double detectedBpm = 120.0;
    bool bpmFromName = false;
    juce::ValueTree recipe;        // set for generated loops (no file): how to rebuild it

    double lengthSeconds() const { return buffer.getNumSamples() / sampleRate; }
};

/** What the audio thread actually plays: the source plus (optionally) a version
    time-stretched to the current host tempo. Never modified once published. */
struct SlotAudio
{
    std::shared_ptr<const SourceAudio> src;
    std::shared_ptr<const juce::AudioBuffer<float>> stretched;   // rendered at host sample rate
    /** Pitched versions for the per-step pitch sequence ("Keep time" mode), index = stepPitch + kMaxStepPitch. */
    std::array<std::shared_ptr<const juce::AudioBuffer<float>>, kNumPitchVars> variants {};
    bool   hasStretch = false;
    bool   rendered = false;      // a render was attempted for the r* settings
    double rBpm = 0, rSampleRate = 0;
    int    rBeats = 0, rPitch = 0;
};

class SlotBank
{
public:
    explicit SlotBank (EngineParams& p);
    ~SlotBank();

    // ---- Any thread (lock free)
    SlotAudio* get (int slot) const noexcept { return slots[(size_t) slot].load (std::memory_order_acquire); }
    int  effectiveBeats (int slot, const SlotAudio* a) const noexcept;
    void setBpm (double bpm) noexcept;
    void setHostSampleRate (double sr) noexcept { hostSampleRate.store (sr); }
    double getBpm() const noexcept { return bpm.load(); }
    bool isRendering (int slot) const noexcept { return rendering[(size_t) slot].load(); }
    int  getVersion (int slot) const noexcept   { return version[(size_t) slot].load(); }
    int  loadedMask() const noexcept;

    // ---- Message thread
    bool loadFile (int slot, const juce::File& f, juce::String& error);
    void loadBuffer (int slot, juce::AudioBuffer<float> buffer, double sampleRate,
                     const juce::String& name, const juce::File& file = {},
                     const juce::ValueTree& recipe = {});
    void clearSlot (int slot);
    void collectGarbage();

    // ---- Background rendering
    void startRenderer();
    void stopRenderer();
    /** Renders every slot whose stretched buffer is out of date. Returns true if anything was rendered. */
    bool renderPending (bool respectDebounce);

    static bool isSupportedFile (const juce::String& path);

    /** The pattern, so the renderer knows which per-step pitches to prepare. */
    void setPattern (const Pattern* p) { pattern = p; }

private:
    void publish (int slot, std::unique_ptr<SlotAudio> next, SlotAudio* expected, bool force);
    bool renderSlot (int slot, bool respectDebounce);
    static void analyse (SourceAudio& s);
    static std::shared_ptr<const juce::AudioBuffer<float>> stretchLoop (const SourceAudio& src, double bpm, int pitch, int beats, double sr);
    const Pattern* pattern = nullptr;

    EngineParams& params;
    std::array<std::atomic<SlotAudio*>, kNumSlots> slots {};
    std::array<std::atomic<bool>, kNumSlots> rendering {};
    std::array<std::atomic<int>, kNumSlots> version {};
    std::atomic<double> bpm { 120.0 }, hostSampleRate { 44100.0 };
    std::atomic<juce::uint32> lastBpmChangeMs { 0 };

    juce::CriticalSection publishLock;
    struct Dead { std::unique_ptr<SlotAudio> p; juce::uint32 when; };
    std::vector<Dead> graveyard;

    juce::AudioFormatManager formats;

    struct RenderThread;
    std::unique_ptr<RenderThread> renderThread;
};
} // namespace pl
