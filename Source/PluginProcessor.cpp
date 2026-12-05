#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace pl;

// Step division, pattern length, swing and the Auto-Mutate settings travel with each scene.
const char* const ProperLoopProcessor::sceneParamIds[ProperLoopProcessor::kSceneParams]
    = { "division", "length", "swing", "mutate", "mutateAmt", "pitchScale" };

static EngineParams& bindParams (EngineParams& p, juce::AudioProcessorValueTreeState& s) { p.bind (s); return p; }

ProperLoopProcessor::ProperLoopProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PROPERLOOP", createLayout()),
      bank (bindParams (params, apvts)),
      engine (params, pattern, bank)
{
    for (auto& s : sceneUsed) s = false;
    for (auto& sc : sceneParams) for (auto& v : sc) v = std::numeric_limits<float>::quiet_NaN();
    bank.setPattern (&pattern);
    bank.startRenderer();
    startTimer (1000);
}

ProperLoopProcessor::~ProperLoopProcessor()
{
    stopTimer();
    bank.stopRenderer();
}

void ProperLoopProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    bank.setHostSampleRate (sampleRate);
    engine.prepare (sampleRate, samplesPerBlock);
}

bool ProperLoopProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void ProperLoopProcessor::handleMidiMessage (const juce::MidiMessage& m)
{
    if (! m.isNoteOn()) return;
    const int note = m.getNoteNumber();
    const int len = patternLength();
    if (note >= kPadBaseNote && note < kPadBaseNote + kMaxSteps)            // C2 and up: play steps 1..32 by hand
        engine.triggerStep (note - kPadBaseNote, m.getFloatVelocity());
    else if (note >= 36 && note < 36 + kNumScenes) recallScene (note - 36); // C1..G1: scenes
    else if (note == 24) rnd::mutate (pattern, len, bank.loadedMask(), midiRng, params.mutateAmt->load());   // C0
    else if (note == 25) rnd::everything (pattern, len, bank.loadedMask(), midiRng, params.poly->load() > 0.5f); // C#0
    else if (note == 26) rnd::shuffle (pattern, len, midiRng);              // D0
    else if (note == 27) rnd::fxMatrix (pattern, len, midiRng);             // D#0
    else if (note == 28) rnd::rotate (pattern, len, 1);                     // E0
    else if (note == 29) rnd::pitches (pattern, len, midiRng);              // F0
}

void ProperLoopProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();

    const double sr = getSampleRate() > 0 ? getSampleRate() : 44100.0;
    double bpm = (double) apvts.getRawParameterValue ("intBpm")->load();

    bool playing = false;
    double beat = 0.0;
    bool hostIsPlaying = false;

    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            if (auto hb = pos->getBpm()) bpm = *hb;
            if (pos->getIsPlaying())
            {
                if (auto ppq = pos->getPpqPosition())
                {
                    hostIsPlaying = true;
                    playing = true;
                    beat = *ppq;
                }
            }
        }
    }

    const bool run = apvts.getRawParameterValue ("run")->load() > 0.5f;
    if (! hostIsPlaying)
    {
        if (run)
        {
            if (! wasRunning) internalBeat = 0.0;
            playing = true;
            beat = internalBeat;
            internalBeat += n * bpm / 60.0 / sr;
        }
        else internalBeat = 0.0;
    }
    wasRunning = run && ! hostIsPlaying;
    hostPlaying = hostIsPlaying;

    bank.setBpm (bpm);
    if (engineResetPending.exchange (false)) engine.reset();

    const int aud = auditionSlot.load();
    const bool seqOn = apvts.getRawParameterValue ("seqOn")->load() > 0.5f;
    // Audition silences the sequencer (FX tails ring out); SEQ off stops it but MIDI pads still play.
    const bool seqPlaying = playing && seqOn && aud < 0;

    // Sample-accurate MIDI: render up to each event, then apply it.
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);
    const double bps = bpm / 60.0 / sr;
    int pos = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, n, meta.samplePosition);
        if (at > pos)
        {
            engine.process (L + pos, R + pos, at - pos, beat + pos * bps, bpm, seqPlaying);
            pos = at;
        }
        handleMidiMessage (meta.getMessage());
    }
    if (pos < n) engine.process (L + pos, R + pos, n - pos, beat + pos * bps, bpm, seqPlaying);
    midi.clear();

    if (aud >= 0)
    {
        // Audition: the slot plays locked to the host/internal clock so you can check timing and pitch.
        if (aud != lastAudition && ! playing) auditionBeat = 0.0;
        const double aBeat = playing ? beat : auditionBeat;
        if (! playing) auditionBeat += n * bps;
        engine.addAudition (L, R, n, aBeat, bpm, aud, apvts.getRawParameterValue ("click")->load() > 0.5f);
    }
    else
        engine.addAudition (L, R, n, beat, bpm, -1, false);   // lets a stopped audition fade out
    lastAudition = aud;
}

//==============================================================================
bool ProperLoopProcessor::loadSlot (int slot, const juce::File& f, juce::String& error)
{
    return bank.loadFile (slot, f, error);
}

void ProperLoopProcessor::loadGenerated (int slot, const pl::gen::Settings& g)
{
    auto audio = pl::gen::generate (g);
    bank.loadBuffer (slot, std::move (audio), g.sampleRate, pl::gen::makeName (g), {}, pl::gen::toTree (g));
}

void ProperLoopProcessor::generateIntoSlot (int slot)
{
    if (slot < 0 || slot >= kNumSlots) return;
    pl::gen::Settings g;
    auto choice = [this] (const char* id) { return (int) apvts.getRawParameterValue (id)->load(); };
    g.style = choice ("genStyle");
    g.type  = choice ("genType");
    g.bars  = pl::gen::barsFromIndex (choice ("genBars"));
    g.key   = choice ("genKey");
    g.scale = choice ("genScale");
    g.seed  = (juce::uint32) juce::Random::getSystemRandom().nextInt();
    g.bpm   = bank.getBpm();
    g.sampleRate = getSampleRate() > 0 ? getSampleRate() : 48000.0;
    loadGenerated (slot, g);
    // length comes from the bpm tag in the name; make sure the slot uses it
    setParamPlain (pl::id::slot (slot, "beats").toRawUTF8(), 0.0f);
}

void ProperLoopProcessor::resetToInitialState (bool alsoUnloadLoops)
{
    auditionSlot = -1;
    for (auto* p : getParameters())
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
    pattern.clear();
    for (int i = 0; i < kNumScenes; ++i) { scenes[i].clear(); sceneUsed[i] = false;
                                            for (auto& v : sceneParams[i]) v = std::numeric_limits<float>::quiet_NaN(); }
    activeScene = -1;
    if (alsoUnloadLoops)
        for (int i = 0; i < kNumSlots; ++i) bank.clearSlot (i);
    engineResetPending = true;
}

void ProperLoopProcessor::storeScene (int i)
{
    if (i < 0 || i >= kNumScenes) return;
    scenes[i].copyFrom (pattern);
    for (int k = 0; k < kSceneParams; ++k)
        sceneParams[i][k] = apvts.getRawParameterValue (sceneParamIds[k])->load();
    sceneUsed[i] = true;
    activeScene = i;
}

void ProperLoopProcessor::recallScene (int i)
{
    if (i < 0 || i >= kNumScenes || ! sceneUsed[i].load()) return;
    pattern.copyFrom (scenes[i]);
    for (int k = 0; k < kSceneParams; ++k)
    {
        const float v = sceneParams[i][k].load();
        if (! std::isnan (v)) setParamPlain (sceneParamIds[k], v);
    }
    activeScene = i;
}

void ProperLoopProcessor::setParamPlain (const char* paramId, float plainValue)
{
    if (auto* p = apvts.getParameter (paramId))
    {
        const float v = p->convertTo0to1 (plainValue);
        if (std::abs (p->getValue() - v) > 1.0e-6f) p->setValueNotifyingHost (v);
    }
}

double ProperLoopProcessor::renderLengthBeats() const
{
    const int bars = renderLenBars ((int) apvts.getRawParameterValue ("renderLen")->load());
    return bars > 0 ? bars * 4.0 : patternLength() * divisionBeats ((int) params.division->load());
}

juce::File ProperLoopProcessor::renderLoopToFile (juce::String& error)
{
    const double sr = getSampleRate() > 0 ? getSampleRate() : 44100.0;
    const double bpm = bank.getBpm();
    if (bank.loadedMask() == 0) { error = "Load some loops first"; return {}; }

    // Make sure stretched versions exist for this tempo
    for (int guard = 0; guard < 256 && bank.renderPending (false); ++guard) {}

    const double beats = renderLengthBeats();
    auto out = pl::Engine::renderOffline (params, pattern, bank, sr, bpm, beats, true);

    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ProperLoop ADV");
    dir.createDirectory();
    const int bars = renderLenBars ((int) apvts.getRawParameterValue ("renderLen")->load());
    auto file = dir.getChildFile ("ProperLoopADV_" + juce::String (bpm, 1).replace (".", "-") + "bpm_"
                                  + (bars > 0 ? juce::String (bars) + "bars_" : juce::String ("pattern_"))
                                  + juce::Time::getCurrentTime().formatted ("%H%M%S") + ".wav");

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
    if (stream == nullptr) { error = "Can't write temp file"; return {}; }
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0));
    if (writer == nullptr) { error = "Can't create WAV writer"; return {}; }
    stream.release();
    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    writer.reset();
    return file;
}

//==============================================================================
void ProperLoopProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    for (auto t : { "PATTERN", "SCENES", "SLOTS" })
        state.removeChild (state.getChildWithName (t), nullptr);

    state.appendChild (pattern.toValueTree ("PATTERN"), nullptr);

    juce::ValueTree sc ("SCENES");
    for (int i = 0; i < kNumScenes; ++i)
    {
        auto t = scenes[i].toValueTree ("SCENE");
        t.setProperty ("index", i, nullptr);
        t.setProperty ("used", sceneUsed[i].load(), nullptr);
        for (int k = 0; k < kSceneParams; ++k)
        {
            const float v = sceneParams[i][k].load();
            if (! std::isnan (v)) t.setProperty (sceneParamIds[k], v, nullptr);
        }
        sc.appendChild (t, nullptr);
    }
    state.appendChild (sc, nullptr);

    juce::ValueTree slots ("SLOTS");
    for (int i = 0; i < kNumSlots; ++i)
    {
        if (auto* a = bank.get (i))
        {
            juce::ValueTree s ("SLOT");
            s.setProperty ("index", i, nullptr);
            s.setProperty ("path", a->src->file.getFullPathName(), nullptr);
            if (a->src->recipe.isValid()) s.appendChild (a->src->recipe.createCopy(), nullptr);   // generated loop
            slots.appendChild (s, nullptr);
        }
    }
    state.appendChild (slots, nullptr);

    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void ProperLoopProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr) return;
    auto state = juce::ValueTree::fromXml (*xml);
    if (! state.hasType (apvts.state.getType())) return;

    auto pat = state.getChildWithName ("PATTERN");
    auto sc = state.getChildWithName ("SCENES");
    auto slots = state.getChildWithName ("SLOTS");

    pattern.fromValueTree (pat);
    for (auto t : sc)
    {
        const int i = t.getProperty ("index", -1);
        if (i < 0 || i >= kNumScenes) continue;
        scenes[i].fromValueTree (t);
        sceneUsed[i] = (bool) t.getProperty ("used", false);
        for (int k = 0; k < kSceneParams; ++k)
        {
            const auto* prm = apvts.getParameter (sceneParamIds[k]);
            sceneParams[i][k] = (t.hasProperty (sceneParamIds[k]) && prm != nullptr)
                                  ? prm->convertFrom0to1 (prm->convertTo0to1 ((float) t.getProperty (sceneParamIds[k])))   // clamp to range
                                  : std::numeric_limits<float>::quiet_NaN();
        }
    }

    auto paramState = state.createCopy();
    for (auto t : { "PATTERN", "SCENES", "SLOTS" })
        paramState.removeChild (paramState.getChildWithName (t), nullptr);
    apvts.replaceState (paramState);

    for (int i = 0; i < kNumSlots; ++i) bank.clearSlot (i);
    for (auto s : slots)
    {
        const int i = s.getProperty ("index", -1);
        if (i < 0 || i >= kNumSlots) continue;
        pl::gen::Settings g;
        if (pl::gen::fromTree (s.getChildWithName ("GEN"), g)) { loadGenerated (i, g); continue; }   // rebuild identically
        const juce::File f (s.getProperty ("path").toString());
        juce::String err;
        if (f.existsAsFile()) bank.loadFile (i, f, err);
    }
}

juce::AudioProcessorEditor* ProperLoopProcessor::createEditor()
{
    return new ProperLoopEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ProperLoopProcessor();
}
