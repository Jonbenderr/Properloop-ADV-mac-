#pragma once
#include "Pattern.h"

namespace pl
{
/** Pattern randomisation. All functions are allocation-free and only write
    atomics, so they are safe to call from the audio thread (auto-mutate, MIDI)
    as well as from the UI. `loadedMask` = bit per slot that has audio. */
namespace rnd
{
    void slots      (Pattern&, int length, int loadedMask, juce::Random&, float restChance = 0.12f, bool poly = false);
    void offsets    (Pattern&, int length, juce::Random&);
    int  randomOffset (juce::Random&);
    void reverse    (Pattern&, int length, juce::Random&, float density = 0.2f);
    void ratchets   (Pattern&, int length, juce::Random&);
    void probability(Pattern&, int length, juce::Random&);
    void gates      (Pattern&, int length, juce::Random&);
    void gains      (Pattern&, int length, juce::Random&);
    void pitches    (Pattern&, int length, juce::Random&, float density = 0.35f);
    int  randomPitch (juce::Random&);
    void fxRow      (Pattern&, int length, int fx, juce::Random&, float density = 0.25f);
    void fxMatrix   (Pattern&, int length, juce::Random&);
    void shuffle    (Pattern&, int length, juce::Random&);
    void rotate     (Pattern&, int length, int by);
    void reversePattern (Pattern&, int length);
    void mutate     (Pattern&, int length, int loadedMask, juce::Random&, float amount);
    void everything (Pattern&, int length, int loadedMask, juce::Random&, bool poly = false);
    void resetToSlot(Pattern&, int slot);

    int randomLoadedSlot (int loadedMask, juce::Random&);
}
} // namespace pl
