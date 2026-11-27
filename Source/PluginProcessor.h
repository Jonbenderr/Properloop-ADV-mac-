#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine.h"

class ProperLoopProcessor : public juce::AudioProcessor,
                            private juce::Timer
{
public:
    ProperLoopProcessor();
    ~ProperLoopProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "ProperLoop ADV"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- API for the editor
    juce::AudioProcessorValueTreeState apvts;
    pl::EngineParams params;
    pl::Pattern pattern;
    pl::Pattern scenes[pl::kNumScenes];
    std::atomic<bool> sceneUsed[pl::kNumScenes] {};
    std::atomic<int> activeScene { -1 };
    // Global settings stored with each scene (NaN = not stored, e.g. older sessions: leave as is)
    static constexpr int kSceneParams = 5;
    static const char* const sceneParamIds[kSceneParams];
    std::atomic<float> sceneParams[pl::kNumScenes][kSceneParams];
    pl::SlotBank bank;
    pl::Engine engine;

    bool loadSlot (int slot, const juce::File& f, juce::String& error);

    /** Synthesizes a new loop into `slot` with the generator settings (new random seed each call). */
    void generateIntoSlot (int slot);
    void loadGenerated (int slot, const pl::gen::Settings& g);
    void storeScene (int i);
    void recallScene (int i);
    int  patternLength() const { return juce::jlimit (1, pl::kMaxSteps, (int) params.length->load()); }

    /** Renders the sequence (length from the "renderLen" menu, Auto-Mutate included) to a WAV in the temp folder. */
    juce::File renderLoopToFile (juce::String& error);
    double renderLengthBeats() const;

    double getCurrentBpm() const { return bank.getBpm(); }
    static constexpr int kPadBaseNote = 48;   // C2 (Ableton naming) = step 1

    /** Slot being auditioned (-1 = none). Set from the UI. */
    std::atomic<int> auditionSlot { -1 };

    /** Back to a clean initial state. Message thread. */
    void resetToInitialState (bool alsoUnloadLoops);
    std::atomic<bool> hostPlaying { false };

private:
    void timerCallback() override { bank.collectGarbage(); }
    void setParamPlain (const char* paramId, float plainValue);
    void handleMidiMessage (const juce::MidiMessage& m);

    double internalBeat = 0.0, auditionBeat = 0.0;
    int lastAudition = -1;
    std::atomic<bool> engineResetPending { false };
    bool wasRunning = false;
    juce::Random midiRng;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProperLoopProcessor)
};
