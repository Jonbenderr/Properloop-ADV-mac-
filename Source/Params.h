#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Pattern.h"
#include "Generator.h"

namespace pl
{
namespace id
{
    inline juce::String slot (int i, const char* what) { return "s" + juce::String (i + 1) + "_" + what; }
    inline juce::String fxOn (int i)                   { return "fx" + juce::String (i + 1) + "_on"; }
}

inline const juce::StringArray& divisionNames()  { static juce::StringArray a { "1/4", "1/8", "1/16", "1/32" }; return a; }
inline double divisionBeats (int idx)            { static const double v[] { 1.0, 0.5, 0.25, 0.125 }; return v[juce::jlimit (0, 3, idx)]; }

inline const juce::StringArray& beatsNames()     { static juce::StringArray a { "Auto", "1", "2", "4", "8", "16", "32", "64" }; return a; }
inline int beatsFromIndex (int idx)              { static const int v[] { 0, 1, 2, 4, 8, 16, 32, 64 }; return v[juce::jlimit (0, 7, idx)]; }

inline const juce::StringArray& mutateNames()    { static juce::StringArray a { "Off", "1 bar", "2 bars", "4 bars", "8 bars" }; return a; }
inline int mutateBars (int idx)                  { static const int v[] { 0, 1, 2, 4, 8 }; return v[juce::jlimit (0, 4, idx)]; }

// ---- Scale lock for the per-step Pitch lane (0 = the loop's own key / tonic)
inline const juce::StringArray& pitchScaleNames()
{
    static juce::StringArray a { "Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian",
                                 "Harm Minor", "Maj Pent", "Min Pent", "Blues" };
    return a;
}

/** Snaps a semitone offset to the nearest note of the chosen scale (ties go towards 0). */
inline int quantizePitch (int semis, int scaleIdx)
{
    static const int masks[] {
        0xFFF,                                                              // chromatic
        (1<<0)|(1<<2)|(1<<4)|(1<<5)|(1<<7)|(1<<9)|(1<<11),                  // major
        (1<<0)|(1<<2)|(1<<3)|(1<<5)|(1<<7)|(1<<8)|(1<<10),                  // minor
        (1<<0)|(1<<2)|(1<<3)|(1<<5)|(1<<7)|(1<<9)|(1<<10),                  // dorian
        (1<<0)|(1<<1)|(1<<3)|(1<<5)|(1<<7)|(1<<8)|(1<<10),                  // phrygian
        (1<<0)|(1<<2)|(1<<4)|(1<<6)|(1<<7)|(1<<9)|(1<<11),                  // lydian
        (1<<0)|(1<<2)|(1<<4)|(1<<5)|(1<<7)|(1<<9)|(1<<10),                  // mixolydian
        (1<<0)|(1<<2)|(1<<3)|(1<<5)|(1<<7)|(1<<8)|(1<<11),                  // harmonic minor
        (1<<0)|(1<<2)|(1<<4)|(1<<7)|(1<<9),                                 // major pentatonic
        (1<<0)|(1<<3)|(1<<5)|(1<<7)|(1<<10),                                // minor pentatonic
        (1<<0)|(1<<3)|(1<<5)|(1<<6)|(1<<7)|(1<<10) };                       // blues
    const int mask = masks[juce::jlimit (0, 10, scaleIdx)];
    auto inScale = [mask] (int v) { return (mask >> (((v % 12) + 12) % 12)) & 1; };
    for (int d = 0; d <= 6; ++d)
    {
        const int towardZero = semis > 0 ? semis - d : semis + d;
        const int away = semis > 0 ? semis + d : semis - d;
        if (inScale (towardZero)) return towardZero;
        if (inScale (away)) return away;
    }
    return 0;
}

inline const juce::StringArray& renderLenNames() { static juce::StringArray a { "Pattern", "1 bar", "2 bars", "4 bars", "8 bars", "16 bars", "32 bars", "64 bars" }; return a; }
inline int renderLenBars (int idx)               { static const int v[] { 0, 1, 2, 4, 8, 16, 32, 64 }; return v[juce::jlimit (0, 7, idx)]; }

inline const juce::StringArray& delayNames()     { static juce::StringArray a { "1/16", "1/8", "3/16", "1/4", "3/8", "1/2" }; return a; }
inline double delayBeats (int idx)               { static const double v[] { 0.25, 0.5, 0.75, 1.0, 1.5, 2.0 }; return v[juce::jlimit (0, 5, idx)]; }

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout L;
    auto pid = [] (const String& s) { return ParameterID { s, 1 }; };

    auto skewed = [] (float lo, float hi, float centre)
    {
        NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (centre);
        return r;
    };

    // Global
    L.add (std::make_unique<AudioParameterFloat>  (pid ("master"), "Master", NormalisableRange<float> (-60.0f, 6.0f, 0.1f), 0.0f));
    L.add (std::make_unique<AudioParameterChoice> (pid ("division"), "Step Division", divisionNames(), 2));
    L.add (std::make_unique<AudioParameterInt>    (pid ("length"), "Pattern Length", 1, kMaxSteps, 16));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("swing"), "Swing", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("chaos"), "Chaos", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    L.add (std::make_unique<AudioParameterChoice> (pid ("mutate"), "Auto Mutate", mutateNames(), 0));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("mutateAmt"), "Mutate Amount", NormalisableRange<float> (0.0f, 1.0f), 0.25f));
    L.add (std::make_unique<AudioParameterBool>   (pid ("run"), "Internal Run", false));
    {
        const auto na = AudioParameterChoiceAttributes().withAutomatable (false);
        L.add (std::make_unique<AudioParameterChoice> (pid ("genStyle"), "Generator Style", gen::styleNames(), 0, na));
        L.add (std::make_unique<AudioParameterChoice> (pid ("genType"),  "Generator Type",  gen::typeNames(), 0, na));
        L.add (std::make_unique<AudioParameterChoice> (pid ("genBars"),  "Generator Bars",  gen::barsNames(), 1, na));
        L.add (std::make_unique<AudioParameterChoice> (pid ("genKey"),   "Generator Key",   gen::keyNames(), 9, na));
        L.add (std::make_unique<AudioParameterChoice> (pid ("genScale"), "Generator Scale", gen::scaleNames(), 0, na));
    }
    L.add (std::make_unique<AudioParameterChoice> (pid ("renderLen"), "Drag Loop Length", renderLenNames(), 3));
    L.add (std::make_unique<AudioParameterBool>   (pid ("seqOn"), "Sequencer On", true));
    L.add (std::make_unique<AudioParameterBool>   (pid ("poly"), "Poly Mode", false));
    L.add (std::make_unique<AudioParameterChoice> (pid ("pitchScale"), "Pitch Lane Scale", pitchScaleNames(), 0));
    L.add (std::make_unique<AudioParameterChoice> (pid ("pitchMode"), "Step Pitch Mode", StringArray { "Keep time", "Speed" }, 0));
    L.add (std::make_unique<AudioParameterBool>   (pid ("click"), "Audition Click", true));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("intBpm"), "Internal BPM", NormalisableRange<float> (40.0f, 240.0f, 0.1f), 120.0f));

    // Slots
    for (int i = 0; i < kNumSlots; ++i)
    {
        const auto n = "Slot " + String (i + 1) + " ";
        L.add (std::make_unique<AudioParameterFloat>  (pid (id::slot (i, "vol")), n + "Volume", NormalisableRange<float> (-60.0f, 6.0f, 0.1f), 0.0f));
        L.add (std::make_unique<AudioParameterFloat>  (pid (id::slot (i, "pan")), n + "Pan", NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
        L.add (std::make_unique<AudioParameterInt>    (pid (id::slot (i, "pitch")), n + "Pitch", -24, 24, 0));
        L.add (std::make_unique<AudioParameterChoice> (pid (id::slot (i, "mode")), n + "Mode", StringArray { "Stretch", "Repitch" }, 0));
        L.add (std::make_unique<AudioParameterChoice> (pid (id::slot (i, "beats")), n + "Beats", beatsNames(), 0));
    }

    // FX
    L.add (std::make_unique<AudioParameterChoice> (pid ("flt_type"), "Filter Type", StringArray { "LP", "BP", "HP" }, 0));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("flt_cut"), "Filter Cutoff", skewed (20.0f, 20000.0f, 1000.0f), 800.0f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("flt_res"), "Filter Resonance", NormalisableRange<float> (0.0f, 1.0f), 0.5f));

    L.add (std::make_unique<AudioParameterFloat>  (pid ("drv_amt"), "Drive Amount", NormalisableRange<float> (0.0f, 1.0f), 0.5f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("drv_mix"), "Drive Mix", NormalisableRange<float> (0.0f, 1.0f), 1.0f));

    L.add (std::make_unique<AudioParameterFloat>  (pid ("crs_bits"), "Crush Bits", NormalisableRange<float> (2.0f, 16.0f), 6.0f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("crs_rate"), "Crush Downsample", NormalisableRange<float> (1.0f, 32.0f), 6.0f));

    L.add (std::make_unique<AudioParameterFloat>  (pid ("ring_freq"), "Ring Frequency", skewed (20.0f, 5000.0f, 400.0f), 300.0f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("ring_mix"), "Ring Mix", NormalisableRange<float> (0.0f, 1.0f), 0.8f));

    L.add (std::make_unique<AudioParameterChoice> (pid ("dly_time"), "Delay Time", delayNames(), 2));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("dly_fb"), "Delay Feedback", NormalisableRange<float> (0.0f, 0.95f), 0.5f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("dly_mix"), "Delay Mix", NormalisableRange<float> (0.0f, 1.0f), 0.6f));

    L.add (std::make_unique<AudioParameterFloat>  (pid ("rev_size"), "Reverb Size", NormalisableRange<float> (0.0f, 1.0f), 0.75f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("rev_damp"), "Reverb Damping", NormalisableRange<float> (0.0f, 1.0f), 0.4f));
    L.add (std::make_unique<AudioParameterFloat>  (pid ("rev_mix"), "Reverb Mix", NormalisableRange<float> (0.0f, 1.0f), 0.6f));

    for (int f = 0; f < kNumFx; ++f)
        L.add (std::make_unique<AudioParameterBool> (pid (id::fxOn (f)), String (fxName (f)) + " Always On", false));

    return L;
}

/** Raw atomic pointers into the APVTS so the engine can read parameters lock-free. */
struct EngineParams
{
    std::atomic<float>* master {}, *division {}, *length {}, *swing {}, *chaos {}, *mutate {}, *mutateAmt {}, *pitchMode {}, *pitchScale {}, *poly {};
    std::atomic<float>* vol[kNumSlots] {}, *pan[kNumSlots] {}, *pitch[kNumSlots] {}, *mode[kNumSlots] {}, *beats[kNumSlots] {};
    std::atomic<float>* fltType {}, *fltCut {}, *fltRes {}, *drvAmt {}, *drvMix {}, *crsBits {}, *crsRate {},
                      * ringFreq {}, *ringMix {}, *dlyTime {}, *dlyFb {}, *dlyMix {}, *revSize {}, *revDamp {}, *revMix {};
    std::atomic<float>* fxOn[kNumFx] {};

    void bind (juce::AudioProcessorValueTreeState& s)
    {
        auto g = [&s] (const juce::String& n) { auto* p = s.getRawParameterValue (n); jassert (p != nullptr); return p; };
        master = g ("master"); division = g ("division"); length = g ("length"); swing = g ("swing");
        chaos = g ("chaos"); mutate = g ("mutate"); mutateAmt = g ("mutateAmt"); pitchMode = g ("pitchMode"); pitchScale = g ("pitchScale"); poly = g ("poly");
        for (int i = 0; i < kNumSlots; ++i)
        {
            vol[i] = g (id::slot (i, "vol")); pan[i] = g (id::slot (i, "pan")); pitch[i] = g (id::slot (i, "pitch"));
            mode[i] = g (id::slot (i, "mode")); beats[i] = g (id::slot (i, "beats"));
        }
        fltType = g ("flt_type"); fltCut = g ("flt_cut"); fltRes = g ("flt_res");
        drvAmt = g ("drv_amt"); drvMix = g ("drv_mix");
        crsBits = g ("crs_bits"); crsRate = g ("crs_rate");
        ringFreq = g ("ring_freq"); ringMix = g ("ring_mix");
        dlyTime = g ("dly_time"); dlyFb = g ("dly_fb"); dlyMix = g ("dly_mix");
        revSize = g ("rev_size"); revDamp = g ("rev_damp"); revMix = g ("rev_mix");
        for (int f = 0; f < kNumFx; ++f) fxOn[f] = g (id::fxOn (f));
    }
};
} // namespace pl
