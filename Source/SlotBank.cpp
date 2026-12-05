#include "SlotBank.h"

#if defined(_MSC_VER)
 #pragma warning(push, 0)
#elif defined(__GNUC__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wall"
 #pragma GCC diagnostic ignored "-Wextra"
 #pragma GCC diagnostic ignored "-Wshadow"
 #pragma GCC diagnostic ignored "-Wconversion"
 #pragma GCC diagnostic ignored "-Wsign-conversion"
 #pragma GCC diagnostic ignored "-Wfloat-conversion"
 #pragma GCC diagnostic ignored "-Wfloat-equal"
 #pragma GCC diagnostic ignored "-Wunused-parameter"
 #pragma GCC diagnostic ignored "-Wpedantic"
 #if defined(__clang__)
  #pragma GCC diagnostic ignored "-Wimplicit-int-conversion"
  #pragma GCC diagnostic ignored "-Wshorten-64-to-32"
 #endif
#endif
#include <signalsmith-stretch/signalsmith-stretch.h>
#if defined(_MSC_VER)
 #pragma warning(pop)
#elif defined(__GNUC__)
 #pragma GCC diagnostic pop
#endif

namespace pl
{
struct SlotBank::RenderThread : juce::Thread
{
    explicit RenderThread (SlotBank& b) : juce::Thread ("ProperLoop Stretch"), bank (b) {}
    void run() override
    {
        while (! threadShouldExit())
        {
            bank.renderPending (true);
            wait (60);
        }
    }
    SlotBank& bank;
};

SlotBank::SlotBank (EngineParams& p) : params (p)
{
    formats.registerBasicFormats();
    for (auto& s : slots) s.store (nullptr);
    for (auto& r : rendering) r.store (false);
    for (auto& v : version) v.store (0);
}

SlotBank::~SlotBank()
{
    stopRenderer();
    for (auto& s : slots) delete s.exchange (nullptr);
    graveyard.clear();
}

bool SlotBank::isSupportedFile (const juce::String& path)
{
    auto ext = juce::File (path).getFileExtension().toLowerCase();
    return ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"
        || ext == ".ogg" || ext == ".mp3";
}

int SlotBank::loadedMask() const noexcept
{
    int m = 0;
    for (int i = 0; i < kNumSlots; ++i)
        if (get (i) != nullptr) m |= (1 << i);
    return m;
}

int SlotBank::effectiveBeats (int slot, const SlotAudio* a) const noexcept
{
    const int chosen = beatsFromIndex ((int) params.beats[slot]->load());
    if (chosen > 0) return chosen;
    return (a != nullptr && a->src != nullptr) ? juce::jmax (1, a->src->detectedBeats) : 4;
}

void SlotBank::setBpm (double newBpm) noexcept
{
    if (newBpm < 20.0 || newBpm > 999.0) return;
    if (std::abs (newBpm - bpm.load()) > 1.0e-3)
    {
        bpm.store (newBpm);
        lastBpmChangeMs.store (juce::Time::getMillisecondCounter());
    }
}

//==============================================================================
static double bpmFromName (const juce::String& rawName, bool& strong)
{
    strong = false;
    const auto name = rawName.toLowerCase();
    double weak = 0.0;
    const int n = name.length();
    for (int i = 0; i < n; ++i)
    {
        if (! juce::CharacterFunctions::isDigit (name[i])) continue;
        if (i > 0 && juce::CharacterFunctions::isLetterOrDigit (name[i - 1]) && ! juce::CharacterFunctions::isDigit (name[i - 1]))
        {
            // digits glued to a word on the left (e.g. "kick2") – skip the run
        }
        int j = i;
        while (j < n && (juce::CharacterFunctions::isDigit (name[j]) || name[j] == '.')) ++j;
        const double v = name.substring (i, j).getDoubleValue();
        auto rest = name.substring (j).trimStart();
        if (rest.startsWith ("_")) rest = rest.substring (1);
        if (v >= 40.0 && v <= 250.0 && rest.startsWith ("bpm")) { strong = true; return v; }
        const bool leftOk  = (i == 0) || ! juce::CharacterFunctions::isLetterOrDigit (name[i - 1]);
        const bool rightOk = (j >= n) || ! juce::CharacterFunctions::isLetterOrDigit (name[j]);
        if (leftOk && rightOk && v >= 70.0 && v <= 200.0 && weak <= 0.0) weak = v;
        i = j;
    }
    return weak;
}

void SlotBank::analyse (SourceAudio& s)
{
    // Peaks for the waveform display
    const int bins = 2048;
    const int n = s.buffer.getNumSamples();
    s.peaks.assign ((size_t) bins, 0.0f);
    for (int b = 0; b < bins; ++b)
    {
        const int a = (int) ((int64_t) b * n / bins), e = (int) ((int64_t) (b + 1) * n / bins);
        float m = 0.0f;
        for (int c = 0; c < s.buffer.getNumChannels(); ++c)
            for (int i = a; i < e; ++i) m = juce::jmax (m, std::abs (s.buffer.getSample (c, i)));
        s.peaks[(size_t) b] = m;
    }
    s.peakMax = juce::jmax (1.0e-4f, *std::max_element (s.peaks.begin(), s.peaks.end()));

    // Tempo / length detection
    const double len = s.lengthSeconds();
    bool strong = false;
    const double nameBpm = bpmFromName (s.name, strong);
    if (nameBpm > 0.0)
    {
        const double beats = len * nameBpm / 60.0;
        const double rounded = std::round (beats);
        if (rounded >= 1.0 && (strong || std::abs (beats - rounded) < 0.06))
        {
            s.detectedBeats = (int) rounded;
            s.detectedBpm = s.detectedBeats * 60.0 / len;
            s.bpmFromName = true;
            return;
        }
    }

    // Heuristic: assume a power-of-two number of beats giving a sensible tempo
    int best = 4; double bestScore = 1.0e9;
    for (int b : { 1, 2, 4, 8, 16, 32, 64 })
    {
        const double t = b * 60.0 / len;
        const double score = (t >= 80.0 && t < 160.0) ? std::abs (std::log2 (t / 120.0)) * 0.1
                                                      : std::abs (std::log2 (t / 120.0)) + 1.0;
        if (score < bestScore) { bestScore = score; best = b; }
    }
    s.detectedBeats = best;
    s.detectedBpm = best * 60.0 / len;
    s.bpmFromName = false;
}

bool SlotBank::loadFile (int slot, const juce::File& f, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr) { error = "Can't read " + f.getFileName(); return false; }

    const double maxSeconds = 120.0;
    const auto total = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) (maxSeconds * reader->sampleRate));
    if (total < 64) { error = "File too short"; return false; }

    juce::AudioBuffer<float> buf (2, total);
    reader->read (&buf, 0, total, 0, true, true);
    if (reader->numChannels == 1) buf.copyFrom (1, 0, buf, 0, 0, total);

    loadBuffer (slot, std::move (buf), reader->sampleRate, f.getFileNameWithoutExtension(), f);
    return true;
}

void SlotBank::loadBuffer (int slot, juce::AudioBuffer<float> buffer, double sampleRate,
                           const juce::String& name, const juce::File& file, const juce::ValueTree& recipe)
{
    auto src = std::make_shared<SourceAudio>();
    src->buffer.makeCopyOf (buffer);
    if (src->buffer.getNumChannels() == 1)
    {
        juce::AudioBuffer<float> st (2, src->buffer.getNumSamples());
        st.copyFrom (0, 0, src->buffer, 0, 0, st.getNumSamples());
        st.copyFrom (1, 0, src->buffer, 0, 0, st.getNumSamples());
        src->buffer = std::move (st);
    }
    src->sampleRate = sampleRate;
    src->name = name;
    src->file = file;
    src->recipe = recipe.createCopy();
    analyse (*src);

    auto next = std::make_unique<SlotAudio>();
    next->src = std::move (src);
    publish (slot, std::move (next), nullptr, true);
}

void SlotBank::clearSlot (int slot)
{
    publish (slot, nullptr, nullptr, true);
}

void SlotBank::publish (int slot, std::unique_ptr<SlotAudio> next, SlotAudio* expected, bool force)
{
    const juce::ScopedLock sl (publishLock);
    auto& s = slots[(size_t) slot];
    if (! force && s.load() != expected) return;   // slot changed while we were rendering
    SlotAudio* old = s.exchange (next.release(), std::memory_order_acq_rel);
    if (old != nullptr) graveyard.push_back ({ std::unique_ptr<SlotAudio> (old), juce::Time::getMillisecondCounter() });
    ++version[(size_t) slot];
}

void SlotBank::collectGarbage()
{
    const juce::ScopedLock sl (publishLock);
    const auto now = juce::Time::getMillisecondCounter();
    graveyard.erase (std::remove_if (graveyard.begin(), graveyard.end(),
                                     [now] (const Dead& d) { return now - d.when > 3000; }),
                     graveyard.end());
}

//==============================================================================
void SlotBank::startRenderer()
{
    if (renderThread == nullptr) renderThread = std::make_unique<RenderThread> (*this);
    if (! renderThread->isThreadRunning()) renderThread->startThread (juce::Thread::Priority::low);
}

void SlotBank::stopRenderer()
{
    if (renderThread != nullptr) renderThread->stopThread (4000);
}

bool SlotBank::renderPending (bool respectDebounce)
{
    bool any = false;
    for (int i = 0; i < kNumSlots; ++i)
    {
        if (renderThread != nullptr && renderThread->threadShouldExit()) break;
        any |= renderSlot (i, respectDebounce);
    }
    return any;
}

std::shared_ptr<const juce::AudioBuffer<float>> SlotBank::stretchLoop (const SourceAudio& src, double tBpm, int pitch, int beats, double sr)
{
    const int inLen = src.buffer.getNumSamples();
    const int outLen = (int) std::lround (beats * 60.0 / tBpm * sr);
    if (outLen < 32 || inLen < 32) return {};

    // Pad the loop circularly so the stretched result loops seamlessly.
    const int pad = juce::jmin (inLen, (int) (0.5 * src.sampleRate));
    const int inTotal = inLen + 2 * pad;
    const double ratio = (double) outLen / (double) inLen;
    const int padOut = (int) std::lround (pad * ratio);
    const int outTotal = outLen + 2 * padOut;

    juce::AudioBuffer<float> in (2, inTotal);
    for (int c = 0; c < 2; ++c)
    {
        in.copyFrom (c, 0, src.buffer, c, inLen - pad, pad);
        in.copyFrom (c, pad, src.buffer, c, 0, inLen);
        in.copyFrom (c, pad + inLen, src.buffer, c, 0, pad);
    }
    juce::AudioBuffer<float> out (2, outTotal);
    out.clear();

    signalsmith::stretch::SignalsmithStretch<float> stretch (12345);
    stretch.presetDefault (2, (float) src.sampleRate);
    const double transpose = std::pow (2.0, pitch / 12.0) * src.sampleRate / sr;
    stretch.setTransposeFactor ((float) transpose);

    float* inPtrs[2]  = { in.getWritePointer (0), in.getWritePointer (1) };
    float* outPtrs[2] = { out.getWritePointer (0), out.getWritePointer (1) };
    if (! stretch.exact (inPtrs, inTotal, outPtrs, outTotal)) return {};

    auto result = std::make_shared<juce::AudioBuffer<float>> (2, outLen);
    for (int c = 0; c < 2; ++c) result->copyFrom (c, 0, out, c, padOut, outLen);
    return result;
}

bool SlotBank::renderSlot (int slot, bool respectDebounce)
{
    SlotAudio* cur = get (slot);
    if (cur == nullptr || cur->src == nullptr) return false;
    if ((int) params.mode[slot]->load() != 0) return false;   // Repitch mode needs no rendering

    const double tBpm = bpm.load();
    const double sr = hostSampleRate.load();
    const int beats = effectiveBeats (slot, cur);
    const int pitch = (int) std::lround (params.pitch[slot]->load());

    const bool baseOk = cur->rendered && std::abs (cur->rBpm - tBpm) < 1.0e-3 && std::abs (cur->rSampleRate - sr) < 0.5
                        && cur->rBeats == beats && cur->rPitch == pitch;

    if (respectDebounce && juce::Time::getMillisecondCounter() - lastBpmChangeMs.load() < 250)
        return false;

    if (! baseOk)
    {
        rendering[(size_t) slot] = true;
        auto next = std::make_unique<SlotAudio>();
        next->src = cur->src;
        next->rBpm = tBpm; next->rSampleRate = sr; next->rBeats = beats; next->rPitch = pitch;
        next->rendered = true;
        next->stretched = stretchLoop (*cur->src, tBpm, pitch, beats, sr);
        next->hasStretch = next->stretched != nullptr;   // too short to stretch: engine falls back to repitch
        publish (slot, std::move (next), cur, false);
        rendering[(size_t) slot] = false;
        return true;
    }

    // Per-step pitch variants ("Keep time" mode): render one missing variant per call.
    if (! cur->hasStretch || pattern == nullptr || (int) params.pitchMode->load() != 0) return false;
    const int len = juce::jlimit (1, kMaxSteps, (int) params.length->load());
    for (int i = 0; i < len; ++i)
    {
        const auto& st = (*pattern)[i];
        const int p = juce::jlimit (-kMaxStepPitch, kMaxStepPitch, quantizePitch (st.pitch.load(), (int) params.pitchScale->load()));
        if (st.slot.load() != slot || p == 0 || p < -kMaxStepPitch || p > kMaxStepPitch) continue;
        if (cur->variants[(size_t) (p + kMaxStepPitch)] != nullptr) continue;

        rendering[(size_t) slot] = true;
        auto buf = stretchLoop (*cur->src, tBpm, pitch + p, beats, sr);
        auto next = std::make_unique<SlotAudio>();
        next->src = cur->src;
        next->stretched = cur->stretched;
        next->variants = cur->variants;
        next->hasStretch = true; next->rendered = true;
        next->rBpm = cur->rBpm; next->rSampleRate = cur->rSampleRate; next->rBeats = cur->rBeats; next->rPitch = cur->rPitch;
        next->variants[(size_t) (p + kMaxStepPitch)] = buf;
        publish (slot, std::move (next), cur, false);
        rendering[(size_t) slot] = false;
        return true;
    }
    return false;
}
} // namespace pl
