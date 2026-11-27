#pragma once
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <atomic>
#include <array>

namespace pl
{
constexpr int kNumSlots  = 8;
constexpr int kMaxSteps  = 32;
constexpr int kNumFx     = 6;
constexpr int kNumScenes = 8;
constexpr int kMaxOffset = 16;   // per-step slice offset range +/-
constexpr int kMaxRatchet = 4;
constexpr int kMaxStepPitch = 12;   // per-step pitch range +/- semitones
constexpr int kNumPitchVars = 2 * kMaxStepPitch + 1;

enum FxIndex { fxFilter = 0, fxDrive, fxCrush, fxRing, fxDelay, fxReverb };

inline const char* fxName (int i)
{
    static const char* names[] = { "Filter", "Drive", "Crush", "Ring", "Delay", "Reverb" };
    return names[juce::jlimit (0, kNumFx - 1, i)];
}

/** One sequencer step. Every field is atomic so the audio thread, the UI and the
    randomizers can all touch the pattern without locks. */
struct Step
{
    std::atomic<int>   slot    { 0 };     // -1 = rest
    std::atomic<int>   offset  { 0 };     // slice offset: step N plays slice N + offset (0 = its own slice)
    std::atomic<int>   ratchet { 1 };     // 1..4 retriggers per step
    std::atomic<bool>  reverse { false };
    std::atomic<float> prob    { 1.0f };  // 0..1 chance the step plays
    std::atomic<float> gate    { 1.0f };  // 0.05..1 fraction of the step that sounds
    std::atomic<float> gain    { 1.0f };  // 0..1 step velocity
    std::atomic<int>   fxMask  { 0 };     // bit per effect
    std::atomic<int>   pitch   { 0 };     // -12..+12 semitones
    std::atomic<int>   layers  { 0 };     // poly mode: extra slots (bit mask) playing with `slot`
    std::atomic<int>   origin  { -1 };    // hidden: where a moved Follow step takes its audio from (-1 = here)

    void copyFrom (const Step& o) noexcept
    {
        slot.store (o.slot.load());       offset.store (o.offset.load());
        ratchet.store (o.ratchet.load()); reverse.store (o.reverse.load());
        prob.store (o.prob.load());       gate.store (o.gate.load());
        gain.store (o.gain.load());       fxMask.store (o.fxMask.load());
        pitch.store (o.pitch.load());     origin.store (o.origin.load());
        layers.store (o.layers.load());
    }

    void setDefault (int slotIndex = 0) noexcept
    {
        slot = slotIndex; offset = 0; ratchet = 1; reverse = false;
        prob = 1.0f; gate = 1.0f; gain = 1.0f; fxMask = 0; pitch = 0; origin = -1; layers = 0;
    }
};

struct Pattern
{
    std::array<Step, kMaxSteps> steps;

    Pattern() { clear(); }

    void clear() noexcept { for (auto& s : steps) s.setDefault (0); }

    void copyFrom (const Pattern& o) noexcept
    {
        for (int i = 0; i < kMaxSteps; ++i) steps[(size_t) i].copyFrom (o.steps[(size_t) i]);
    }

    Step& operator[] (int i) noexcept             { return steps[(size_t) juce::jlimit (0, kMaxSteps - 1, i)]; }
    const Step& operator[] (int i) const noexcept { return steps[(size_t) juce::jlimit (0, kMaxSteps - 1, i)]; }

    juce::ValueTree toValueTree (const juce::Identifier& type) const
    {
        juce::ValueTree t (type);
        for (int i = 0; i < kMaxSteps; ++i)
        {
            const auto& s = steps[(size_t) i];
            juce::ValueTree st ("STEP");
            st.setProperty ("i", i, nullptr);
            st.setProperty ("slot", s.slot.load(), nullptr);
            st.setProperty ("offset", s.offset.load(), nullptr);
            st.setProperty ("ratchet", s.ratchet.load(), nullptr);
            st.setProperty ("reverse", s.reverse.load(), nullptr);
            st.setProperty ("prob", s.prob.load(), nullptr);
            st.setProperty ("gate", s.gate.load(), nullptr);
            st.setProperty ("gain", s.gain.load(), nullptr);
            st.setProperty ("fx", s.fxMask.load(), nullptr);
            st.setProperty ("pitch", s.pitch.load(), nullptr);
            st.setProperty ("origin", s.origin.load(), nullptr);
            st.setProperty ("layers", s.layers.load(), nullptr);
            t.appendChild (st, nullptr);
        }
        return t;
    }

    void fromValueTree (const juce::ValueTree& t)
    {
        if (! t.isValid()) return;
        for (auto st : t)
        {
            const int i = st.getProperty ("i", -1);
            if (i < 0 || i >= kMaxSteps) continue;
            auto& s = steps[(size_t) i];
            s.slot    = (int)   st.getProperty ("slot", 0);
            if (st.hasProperty ("offset"))
                s.offset = juce::jlimit (-kMaxOffset, kMaxOffset, (int) st.getProperty ("offset", 0));
            else   // older sessions: absolute slice (-1 = follow) -> relative offset
            {
                const int oldSlice = (int) st.getProperty ("slice", -1);
                s.offset = oldSlice < 0 ? 0 : juce::jlimit (-kMaxOffset, kMaxOffset, oldSlice - i);
            }
            s.ratchet = juce::jlimit (1, kMaxRatchet, (int) st.getProperty ("ratchet", 1));
            s.reverse = (bool)  st.getProperty ("reverse", false);
            s.prob    = (float) st.getProperty ("prob", 1.0f);
            s.gate    = (float) st.getProperty ("gate", 1.0f);
            s.gain    = (float) st.getProperty ("gain", 1.0f);
            s.fxMask  = (int)   st.getProperty ("fx", 0);
            s.pitch   = juce::jlimit (-kMaxStepPitch, kMaxStepPitch, (int) st.getProperty ("pitch", 0));
            s.origin  = juce::jlimit (-1, kMaxSteps - 1, (int) st.getProperty ("origin", -1));
            s.layers  = (int) st.getProperty ("layers", 0) & ((1 << kNumSlots) - 1);
        }
    }
};
} // namespace pl
