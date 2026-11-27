#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>

/** Loop generator: synthesizes tempo-locked loops (drums, bass, chords, percussion)
    in five styles. Fully deterministic from its settings + seed, so a generated
    loop can be saved as a tiny recipe and rebuilt identically. */
namespace pl::gen
{
enum Style { techno = 0, idm, jungle, breakbeat, electro, numStyles };
enum Type  { drums = 0, bass, chords, perc, numTypes };

struct Settings
{
    int style = techno, type = drums;
    int bars = 2;            // 1, 2 or 4
    int key = 9;             // 0 = C ... 11 = B
    int scale = 0;           // 0 minor, 1 dorian, 2 phrygian, 3 major
    juce::uint32 seed = 1;
    double bpm = 120.0;
    double sampleRate = 48000.0;
};

const juce::StringArray& styleNames();
const juce::StringArray& typeNames();
const juce::StringArray& barsNames();
int barsFromIndex (int idx);
const juce::StringArray& keyNames();
const juce::StringArray& scaleNames();

/** Renders the loop: exactly bars*4 beats long at s.bpm, stereo, seamless when looped. */
juce::AudioBuffer<float> generate (const Settings& s);

/** e.g. "Jungle Drums 170bpm" (the bpm tag lets the slot detect the length exactly). */
juce::String makeName (const Settings& s);

juce::ValueTree toTree (const Settings& s);
bool fromTree (const juce::ValueTree& t, Settings& out);
} // namespace pl::gen
