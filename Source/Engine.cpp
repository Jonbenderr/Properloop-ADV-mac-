#include "Engine.h"
#include <cmath>

namespace pl
{
static inline float hermite (const float* x, int len, double pos) noexcept
{
    const int i0 = (int) pos;
    const float t = (float) (pos - i0);
    const int im1 = i0 == 0 ? len - 1 : i0 - 1;
    const int i1 = i0 + 1 >= len ? i0 + 1 - len : i0 + 1;
    const int i2 = i0 + 2 >= len ? i0 + 2 - len : i0 + 2;
    const float xm1 = x[im1], x0 = x[i0], x1 = x[i1], x2 = x[i2];
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

static inline double wrapPos (double v, double m) noexcept
{
    v = std::fmod (v, m);
    return v < 0.0 ? v + m : v;
}

Engine::Engine (EngineParams& p, Pattern& pat, SlotBank& b)
    : params (p), pattern (pat), bank (b)
{
    for (auto& v : uiVoicePos) v.store (-1.0f);
}

void Engine::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate > 0 ? sampleRate : 44100.0;
    fadeSamples = juce::jmax (16, (int) (0.004 * sr));
    envCoef   = 1.0f - std::exp (-1.0f / (float) (0.006 * sr));
    gainCoef  = 1.0f - std::exp (-1.0f / (float) (0.002 * sr));
    paramCoef = 1.0f - std::exp (-1.0f / (float) (0.030 * sr));
    delayBuf.setSize (2, (int) (sr * 6.5) + 8);
    revSend.setSize (2, juce::jmax (512, maxBlock));
    reverb.setSampleRate (sr);
    reset();
}

void Engine::reset()
{
    for (int v = 0; v < kNumSlots; ++v) { voices[v] = {}; fades[v] = {}; uiVoicePos[v] = -1.0f; }
    cur = {};
    for (auto& pv : pads) pv = {};
    padFxMask = 0; uiPadSlotMask = 0; uiPadHits = 0;
    curStepIndex = std::numeric_limits<juce::int64>::min();
    curSub = -1;
    lastMutateBlock = -1;
    wasPlaying = false;
    for (int f = 0; f < kNumFx; ++f) fxEnv[f] = fxTarget[f] = 0.0f;
    ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f;
    crushHold[0] = crushHold[1] = 0.0f; crushCount = 0.0f;
    ringPhase = 0.0;
    delayBuf.clear(); delayWrite = 0; delaySm = 0.0f;
    reverb.reset();
    uiStep = -1; uiSlot = -1; uiFxMask = 0;
    auditionPlaying = -1; auditionGain = 0.0f; clickLeft = 0;
    lastClickBeat = std::numeric_limits<juce::int64>::min();
    uiAuditionPos = -1.0f; uiSlotMask = 0;
}

juce::AudioBuffer<float> Engine::renderOffline (EngineParams& params, const Pattern& live, SlotBank& bank, double sampleRate,
                                                double bpm, double beats, bool withAutoMutate, int* mutationsOut)
{
    auto pat = std::make_unique<Pattern>();
    pat->copyFrom (live);

    Engine e (params, *pat, bank);
    e.prepare (sampleRate, 1024);

    const int len = juce::jlimit (1, kMaxSteps, (int) params.length->load());
    const double patternBeats = len * divisionBeats ((int) params.division->load());
    const int preSamples = (int) std::lround (patternBeats * 60.0 / bpm * sampleRate);
    const int total = juce::jmax (1, (int) std::lround (beats * 60.0 / bpm * sampleRate));

    // Pre-roll one pattern pass (no mutation) so delay/reverb tails wrap into the start.
    juce::AudioBuffer<float> pre (2, juce::jmax (1, preSamples));
    e.allowMutate = false;
    e.process (pre.getWritePointer (0), pre.getWritePointer (1), preSamples, -patternBeats, bpm, true);

    juce::AudioBuffer<float> out (2, total);
    e.allowMutate = withAutoMutate;
    e.process (out.getWritePointer (0), out.getWritePointer (1), total, 0.0, bpm, true);
    if (mutationsOut != nullptr) *mutationsOut = e.mutateCounter.load();
    return out;
}

int Engine::alwaysFxMask() const
{
    int m = 0;
    for (int f = 0; f < kNumFx; ++f) if (params.fxOn[f]->load() > 0.5f) m |= (1 << f);
    return m;
}

void Engine::triggerStep (int stepIndex, float velocity)
{
    if (stepIndex < 0 || stepIndex >= kMaxSteps) return;
    const Step& s = pattern[stepIndex];
    int mask = (s.slot.load() >= 0 && s.slot.load() < kNumSlots) ? (1 << s.slot.load()) : 0;
    if (params.poly->load() > 0.5f) mask |= s.layers.load();
    for (int sl = 0; sl < kNumSlots; ++sl) if (cache[sl].len <= 0) mask &= ~(1 << sl);

    uiPadHits.fetch_or (1u << (juce::uint32) stepIndex);

    // Choke: re-hitting the same pad cuts its previous hit (with a short fade)
    for (auto& pv : pads)
        if (pv.active && pv.step == stepIndex && pv.fadeOutLeft == 0) pv.fadeOutLeft = fadeSamples;

    // The step's FX switch on (until the next pad hit or sequencer step)
    padFxMask = s.fxMask.load();
    const int fxm = padFxMask | alwaysFxMask();
    for (int f = 0; f < kNumFx; ++f) fxTarget[f] = (fxm & (1 << f)) ? 1.0f : 0.0f;
    uiFxMask = fxm;

    if (mask == 0) return;
    const double nominal = divisionBeats ((int) params.division->load());
    const bool keepTime = (int) params.pitchMode->load() == 0;
    const int pitch = juce::jlimit (-kMaxStepPitch, kMaxStepPitch, s.pitch.load());
    const int origin = s.origin.load();
    const int slicePos = (origin >= 0 ? origin : stepIndex) + juce::jlimit (-kMaxOffset, kMaxOffset, s.offset.load());

    for (int sl = 0; sl < kNumSlots; ++sl)
    {
        if (! (mask & (1 << sl))) continue;
        PadVoice* v = nullptr;
        for (auto& pv : pads) if (! pv.active) { v = &pv; break; }
        if (v == nullptr)   // steal the oldest
        {
            v = &pads[0];
            for (auto& pv : pads) if (pv.age < v->age) v = &pv;
        }
        const auto& c = cache[sl];
        *v = {};
        v->active = true;
        v->step = stepIndex;
        v->slot = sl;
        v->ratchet = juce::jlimit (1, kMaxRatchet, s.ratchet.load());
        v->pitch = pitch;
        v->dir = s.reverse.load() ? -1 : 1;
        v->useVar = keepTime && pitch != 0 && c.var[pitch + kMaxStepPitch].len > 0;
        v->rate = (pitch == 0 || v->useVar) ? 1.0 : std::pow (2.0, pitch / 12.0);
        v->stepLen = nominal;
        v->sliceStart = wrapPos (slicePos * nominal, c.loopBeats);
        v->gate = juce::jlimit (0.03f, 1.0f, s.gate.load());
        v->gain = juce::jlimit (0.0f, 1.0f, s.gain.load()) * juce::jlimit (0.0f, 1.0f, velocity);
        v->age = ++padAge;
    }
}

inline void Engine::renderPad (PadVoice& v, double bps, double fadeBeats, float& l, float& r)
{
    const auto& c = cache[v.slot];
    if (c.len <= 0) { v.active = false; return; }
    const double segLen = v.stepLen / v.ratchet;
    const int sub = (int) (v.t / segLen);
    if (sub >= v.ratchet) { v.active = false; return; }
    const double u = v.t - sub * segLen;
    const double gEnd = segLen * v.gate;
    v.t += bps;
    if (u >= gEnd) return;

    float env = (float) (juce::jmin (1.0, u / fadeBeats) * juce::jmin (1.0, (gEnd - u) / fadeBeats));
    if (v.fadeOutLeft > 0)
    {
        env *= (float) v.fadeOutLeft / (float) fadeSamples;
        if (--v.fadeOutLeft <= 0) { v.active = false; return; }
    }

    const float* bl = c.L; const float* br = c.R; int blen = c.len;
    if (v.useVar)
    {
        const auto& vb = c.var[v.pitch + kMaxStepPitch];
        if (vb.len > 0) { bl = vb.L; br = vb.R; blen = vb.len; }
    }
    const double src = v.dir > 0 ? v.sliceStart + v.rate * u : v.sliceStart + segLen * v.rate - v.rate * u;
    double frac = src / c.loopBeats;
    frac -= std::floor (frac);
    double pos = frac * blen;
    if (pos >= blen) pos -= blen;
    const float g = env * v.gain;
    l += hermite (bl, blen, pos) * g * c.gl;
    r += hermite (br, blen, pos) * g * c.gr;
}

void Engine::addAudition (float* outL, float* outR, int n, double startBeat, double bpm, int slot, bool click)
{
    if (n <= 0) return;
    if (bpm <= 0.0 || ! std::isfinite (bpm)) bpm = 120.0;
    if (slot >= 0 && (slot >= kNumSlots || cache[slot].len <= 0)) slot = -1;
    if (auditionPlaying < 0 && auditionGain < 1.0e-4f && slot < 0) { uiAuditionPos = -1.0f; lastClickBeat = std::numeric_limits<juce::int64>::min(); return; }

    const double bps = bpm / 60.0 / sr;
    const int clickLen = (int) (0.03 * sr);
    for (int i = 0; i < n; ++i)
    {
        const double b = startBeat + i * bps;

        // switch slots via a short fade
        float target = 0.0f;
        if (slot != auditionPlaying)
        {
            if (auditionGain < 1.0e-3f) auditionPlaying = slot;
        }
        else target = slot >= 0 ? 1.0f : 0.0f;
        if (slot == auditionPlaying && slot >= 0) target = 1.0f;
        auditionGain += (target - auditionGain) * gainCoef;

        if (auditionPlaying >= 0 && auditionGain > 1.0e-5f)
        {
            const auto& c = cache[auditionPlaying];
            if (c.len > 0)
            {
                double frac = b / c.loopBeats;
                frac -= std::floor (frac);
                double pos = frac * c.len;
                if (pos >= c.len) pos -= c.len;
                outL[i] += hermite (c.L, c.len, pos) * auditionGain * c.gl;
                outR[i] += hermite (c.R, c.len, pos) * auditionGain * c.gr;
                if (i == n - 1) uiAuditionPos = (float) frac;
            }
        }

        // metronome
        if (click && slot >= 0)
        {
            const auto beatIdx = (juce::int64) std::floor (b);
            if (beatIdx != lastClickBeat)
            {
                if (lastClickBeat != std::numeric_limits<juce::int64>::min() || b - (double) beatIdx < 2.0 * bps)
                {
                    clickLeft = clickLen; clickPhase = 0.0;
                    clickFreq = (((beatIdx % 4) + 4) % 4 == 0) ? 2400.0 : 1500.0;
                }
                lastClickBeat = beatIdx;
            }
        }
        if (clickLeft > 0)
        {
            const float env = (float) clickLeft / (float) clickLen;
            const float v = 0.35f * env * env * (float) std::sin (clickPhase);
            clickPhase += juce::MathConstants<double>::twoPi * clickFreq / sr;
            outL[i] += v; outR[i] += v;
            --clickLeft;
        }
    }
    if (auditionPlaying < 0) uiAuditionPos = -1.0f;
}

void Engine::updateSlotCache()
{
    for (int s = 0; s < kNumSlots; ++s)
    {
        auto& c = cache[s];
        const SlotAudio* a = bank.get (s);
        if (a == nullptr || a->src == nullptr) { c = {}; continue; }

        const bool stretchMode = (int) params.mode[s]->load() == 0;
        const juce::AudioBuffer<float>& buf = a->src->buffer;
        const juce::AudioBuffer<float>& use = (stretchMode && a->hasStretch && a->stretched) ? *a->stretched : buf;
        c.L = use.getReadPointer (0);
        c.R = use.getReadPointer (1);
        c.len = use.getNumSamples();
        for (int v = 0; v < kNumPitchVars; ++v)
        {
            const auto& vb = a->variants[(size_t) v];
            if (stretchMode && vb != nullptr) c.var[v] = { vb->getReadPointer (0), vb->getReadPointer (1), vb->getNumSamples() };
            else c.var[v] = {};
        }
        c.loopBeats = (double) bank.effectiveBeats (s, a);

        const float vol = params.vol[s]->load();
        const float g = vol <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (vol);
        const float pan = params.pan[s]->load();
        const float angle = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        c.gl = g * std::cos (angle) * juce::MathConstants<float>::sqrt2;
        c.gr = g * std::sin (angle) * juce::MathConstants<float>::sqrt2;
    }
}

void Engine::startFadeOut (int s)
{
    auto& v = voices[s];
    if (v.active)
    {
        fades[s] = v;
        fades[s].fadeOutLeft = fadeSamples;
        v.active = false;
    }
}

void Engine::startFadeOutAll()
{
    for (int s = 0; s < kNumSlots; ++s) startFadeOut (s);
}

void Engine::beginStep (juce::int64 k, double stepStart, double stepLen, double nominal)
{
    curStepIndex = k;
    curSub = -1;

    const int len = juce::jlimit (1, kMaxSteps, (int) params.length->load());
    const int loaded = bank.loadedMask();

    // Auto-mutate on bar boundaries
    const int bars = mutateBars ((int) params.mutate->load());
    if (bars > 0)
    {
        const auto block = (juce::int64) std::floor (stepStart / (4.0 * bars) + 1.0e-9);
        if (allowMutate && lastMutateBlock >= 0 && block != lastMutateBlock)
        {
            rnd::mutate (pattern, len, loaded, rng, params.mutateAmt->load());
            ++mutateCounter;
        }
        lastMutateBlock = block;
    }

    const int idx = (int) (((k % len) + len) % len);

    // Chaos = live shuffle: with this chance the step is swapped for another step of the pattern
    // (non-destructive - the pattern itself is untouched).
    int src = idx;
    const float chaos = params.chaos->load();
    if (chaos > 0.0f && len > 1 && rng.nextFloat() < chaos)
    {
        src = rng.nextInt (len - 1);
        if (src >= idx) ++src;
    }
    const Step& s = pattern[src];

    cur.stepStart = stepStart;
    cur.stepLen = stepLen;
    cur.nominalLen = nominal;
    // Slices are locked to pattern steps: step N plays slice N (+ its offset), so when the pattern
    // restarts, the loop restarts too. Moved (shuffled) or chaos-borrowed steps keep their own slice.
    const int origin = s.origin.load();
    cur.slicePos = (origin >= 0 ? origin : src) + juce::jlimit (-kMaxOffset, kMaxOffset, s.offset.load());
    cur.slot = s.slot.load();
    cur.ratchet = juce::jlimit (1, kMaxRatchet, s.ratchet.load());
    cur.reverse = s.reverse.load();
    cur.gate = juce::jlimit (0.03f, 1.0f, s.gate.load());
    cur.gain = juce::jlimit (0.0f, 1.0f, s.gain.load());
    cur.pitch = juce::jlimit (-kMaxStepPitch, kMaxStepPitch, s.pitch.load());
    int mask = s.fxMask.load();

    const float prob = s.prob.load();
    int slotMask = (cur.slot >= 0 && cur.slot < kNumSlots) ? (1 << cur.slot) : 0;
    if (params.poly->load() > 0.5f) slotMask |= s.layers.load();
    for (int sl = 0; sl < kNumSlots; ++sl)
        if (cache[sl].len <= 0) slotMask &= ~(1 << sl);
    cur.slotMask = slotMask;
    cur.active = slotMask != 0 && (prob >= 1.0f || rng.nextFloat() < prob);

    for (int f = 0; f < kNumFx; ++f)
        if (params.fxOn[f]->load() > 0.5f) mask |= (1 << f);
    cur.fxMask = mask;
    padFxMask = 0;
    for (int f = 0; f < kNumFx; ++f) fxTarget[f] = (mask & (1 << f)) ? 1.0f : 0.0f;

    uiStep = idx;
    uiSlot = cur.active ? cur.slot : -1;
    uiSlotMask = cur.active ? cur.slotMask : 0;
    uiFxMask = mask;

    if (! cur.active) startFadeOutAll();
}

void Engine::beginSegment (double segStart, double segLen)
{
    if (! cur.active) return;
    const int dir = cur.reverse ? -1 : 1;
    const int pitch = cur.pitch;
    const bool keepTime = (int) params.pitchMode->load() == 0;
    const double gateEnd = cur.gate >= 0.999f ? 1.0e18 : segStart + segLen * cur.gate;

    for (int sl = 0; sl < kNumSlots; ++sl)
    {
        const auto& c = cache[sl];
        if (! (cur.slotMask & (1 << sl)) || c.len <= 0) { startFadeOut (sl); continue; }
        const double loopBeats = c.loopBeats;

        const double sliceStart = wrapPos (cur.slicePos * cur.nominalLen, loopBeats);
        const bool useVar = keepTime && pitch != 0 && c.var[pitch + kMaxStepPitch].len > 0;
        const double rate = (pitch == 0 || useVar) ? 1.0 : std::pow (2.0, pitch / 12.0);
        const double srcStart = cur.reverse ? sliceStart + segLen * rate : sliceStart;

        auto& voice = voices[sl];
        if (voice.active && voice.dir == dir && voice.gateEnd > 1.0e17
            && voice.pitch == pitch && voice.useVar == useVar && std::abs (voice.rate - rate) < 1.0e-12)
        {
            const double vSrc = voice.srcStart + voice.dir * voice.rate * (segStart - voice.segStart);
            double d = wrapPos (vSrc - srcStart, loopBeats);
            d = juce::jmin (d, loopBeats - d);
            if (d < 1.0e-6)
            {
                voice.gateEnd = gateEnd;      // seamless continuation - no crossfade
                voice.gainTarget = cur.gain;
                continue;
            }
        }

        startFadeOut (sl);
        voice.active = true;
        voice.slot = sl;
        voice.segStart = segStart;
        voice.srcStart = srcStart;
        voice.gateEnd = gateEnd;
        voice.dir = dir;
        voice.fadeIn = true;
        voice.gain = voice.gainTarget = cur.gain;
        voice.fadeOutLeft = 0;
        voice.pitch = pitch;
        voice.useVar = useVar;
        voice.rate = rate;
    }
}

inline void Engine::renderVoice (Voice& v, double beat, double fadeBeats, float envScale, float& l, float& r)
{
    const auto& c = cache[v.slot];
    if (c.len <= 0) { v.active = false; return; }

    const double local = beat - v.segStart;
    float env = 1.0f;
    if (v.fadeIn) env = (float) juce::jlimit (0.0, 1.0, local / fadeBeats);
    if (v.gateEnd < 1.0e17)
    {
        const double g = (v.gateEnd - beat) / fadeBeats;
        if (g <= 0.0) { v.active = false; return; }
        env *= (float) juce::jmin (1.0, g);
    }

    const float* bl = c.L; const float* br = c.R; int blen = c.len;
    if (v.useVar)
    {
        const auto& vb = c.var[v.pitch + kMaxStepPitch];
        if (vb.len > 0) { bl = vb.L; br = vb.R; blen = vb.len; }
    }

    double frac = (v.srcStart + v.dir * v.rate * local) / c.loopBeats;
    frac -= std::floor (frac);
    double pos = frac * blen;
    if (pos >= blen) pos -= blen;

    v.gain += (v.gainTarget - v.gain) * gainCoef;
    const float g = env * envScale * v.gain;
    l += hermite (bl, blen, pos) * g * c.gl;
    r += hermite (br, blen, pos) * g * c.gr;
}

void Engine::process (float* outL, float* outR, int n, double startBeat, double bpm, bool playing)
{
    if (n <= 0) return;
    // Chunk to the size of our scratch buffers
    const int maxChunk = revSend.getNumSamples();
    if (n > maxChunk)
    {
        if (bpm <= 0.0) bpm = 120.0;
        int done = 0;
        while (done < n)
        {
            const int m = juce::jmin (maxChunk, n - done);
            process (outL + done, outR + done, m, startBeat + done * bpm / 60.0 / sr, bpm, playing);
            done += m;
        }
        return;
    }

    if (bpm <= 0.0 || ! std::isfinite (bpm)) bpm = 120.0;
    const double bps = bpm / 60.0 / sr;
    const double fadeBeats = fadeSamples * bps;
    const double nominal = divisionBeats ((int) params.division->load());
    const double swing = params.swing->load();
    const double pairLen = nominal * 2.0;
    const double split = nominal * (1.0 + swing * 0.5);

    updateSlotCache();

    // ---- FX params (per block)
    const int fltType = (int) params.fltType->load();
    const float cutTarget = juce::jlimit (20.0f, (float) (sr * 0.45), params.fltCut->load());
    const float kRes = 2.0f - 1.9f * params.fltRes->load();
    const float drvAmt = params.drvAmt->load(), drvMix = params.drvMix->load();
    const float drvD = 1.0f + drvAmt * 24.0f;
    const float drvMakeup = 0.5f + 0.5f / std::sqrt (drvD);
    const float crushQ = std::pow (2.0f, params.crsBits->load() - 1.0f);
    const float crushRate = juce::jmax (1.0f, params.crsRate->load());
    const double ringInc = juce::MathConstants<double>::twoPi * params.ringFreq->load() / sr;
    const float ringMix = params.ringMix->load();
    const float dlyTarget = juce::jlimit (1.0f, (float) (delayBuf.getNumSamples() - 4),
                                          (float) (delayBeats ((int) params.dlyTime->load()) * 60.0 / bpm * sr));
    if (delaySm <= 0.0f) delaySm = dlyTarget;
    const float dlyFb = params.dlyFb->load(), dlyMix = params.dlyMix->load();
    const float revMix = params.revMix->load();
    {
        juce::Reverb::Parameters rp;
        rp.roomSize = params.revSize->load();
        rp.damping = params.revDamp->load();
        rp.wetLevel = 0.6f; rp.dryLevel = 0.0f; rp.width = 1.0f; rp.freezeMode = 0.0f;
        reverb.setParameters (rp);
    }
    const float masterTarget = params.master->load() <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (params.master->load());

    if (! playing)
    {
        startFadeOutAll();
        cur.active = false;
        curStepIndex = std::numeric_limits<juce::int64>::min();
        const int mask = padFxMask | alwaysFxMask();
        for (int f = 0; f < kNumFx; ++f) fxTarget[f] = (mask & (1 << f)) ? 1.0f : 0.0f;
        uiStep = -1; uiSlot = -1; uiSlotMask = 0;
        uiFxMask = mask;
    }
    wasPlaying = playing;

    float* rsL = revSend.getWritePointer (0);
    float* rsR = revSend.getWritePointer (1);
    float* dL = delayBuf.getWritePointer (0);
    float* dR = delayBuf.getWritePointer (1);
    const int dLen = delayBuf.getNumSamples();

    for (int i = 0; i < n; ++i)
    {
        double b;
        if (playing)
        {
            b = startBeat + i * bps;
            const double p = std::floor (b / pairLen);
            const double t = b - p * pairLen;
            juce::int64 k; double stepStart, stepLen;
            if (t < split) { k = (juce::int64) p * 2;     stepStart = p * pairLen;         stepLen = split; }
            else           { k = (juce::int64) p * 2 + 1; stepStart = p * pairLen + split; stepLen = pairLen - split; }

            if (k != curStepIndex) beginStep (k, stepStart, stepLen, nominal);

            if (cur.active)
            {
                const double segLen = cur.stepLen / cur.ratchet;
                const int sub = juce::jlimit (0, cur.ratchet - 1, (int) ((b - cur.stepStart) / segLen));
                if (sub != curSub) { curSub = sub; beginSegment (cur.stepStart + sub * segLen, segLen); }
            }
            idleBeat = b;
        }
        else
        {
            idleBeat += bps;
            b = idleBeat;
        }

        float l = 0.0f, r = 0.0f;
        for (int sl = 0; sl < kNumSlots; ++sl)
        {
            auto& v = voices[sl];
            if (v.active) renderVoice (v, b, fadeBeats, 1.0f, l, r);
            auto& f = fades[sl];
            if (f.active)
            {
                renderVoice (f, b, fadeBeats, (float) f.fadeOutLeft / (float) fadeSamples, l, r);
                if (--f.fadeOutLeft <= 0) f.active = false;
            }
        }

        for (auto& pv : pads) if (pv.active) renderPad (pv, bps, fadeBeats, l, r);

        // ---- FX matrix chain
        for (int f = 0; f < kNumFx; ++f) fxEnv[f] += (fxTarget[f] - fxEnv[f]) * envCoef;

        // Filter (always computed so its state stays warm)
        {
            cutoffSm += (cutTarget - cutoffSm) * paramCoef;
            const float g = std::tan (juce::MathConstants<float>::pi * cutoffSm / (float) sr);
            const float a1 = 1.0f / (1.0f + g * (g + kRes)), a2 = g * a1, a3 = g * a2;
            float* io[2] = { &l, &r };
            for (int ch = 0; ch < 2; ++ch)
            {
                const float x = *io[ch];
                const float v3 = x - ic2[ch];
                const float v1 = a1 * ic1[ch] + a2 * v3;
                const float v2 = ic2[ch] + a2 * ic1[ch] + a3 * v3;
                ic1[ch] = 2.0f * v1 - ic1[ch];
                ic2[ch] = 2.0f * v2 - ic2[ch];
                const float y = fltType == 0 ? v2 : fltType == 1 ? v1 * kRes * 1.5f : x - kRes * v1 - v2;
                *io[ch] = x + (y - x) * fxEnv[fxFilter];
            }
        }
        // Drive
        if (fxEnv[fxDrive] > 1.0e-4f)
        {
            const float w = fxEnv[fxDrive] * drvMix;
            l += (std::tanh (l * drvD) * drvMakeup - l) * w;
            r += (std::tanh (r * drvD) * drvMakeup - r) * w;
        }
        // Crush
        crushCount += 1.0f;
        if (crushCount >= crushRate)
        {
            crushCount -= crushRate;
            crushHold[0] = std::round (l * crushQ) / crushQ;
            crushHold[1] = std::round (r * crushQ) / crushQ;
        }
        if (fxEnv[fxCrush] > 1.0e-4f)
        {
            l += (crushHold[0] - l) * fxEnv[fxCrush];
            r += (crushHold[1] - r) * fxEnv[fxCrush];
        }
        // Ring mod
        {
            const float car = (float) std::sin (ringPhase);
            ringPhase += ringInc;
            if (ringPhase > juce::MathConstants<double>::twoPi) ringPhase -= juce::MathConstants<double>::twoPi;
            const float w = fxEnv[fxRing] * ringMix;
            l += (l * car - l) * w;
            r += (r * car - r) * w;
        }
        // Delay (send, ping-pong feedback; tails keep ringing when the step turns it off)
        {
            delaySm += (dlyTarget - delaySm) * paramCoef;
            double rp = delayWrite - (double) delaySm;
            if (rp < 0) rp += dLen;
            const int i0 = (int) rp; const float t = (float) (rp - i0);
            const int i1 = i0 + 1 >= dLen ? 0 : i0 + 1;
            const float yl = dL[i0] + (dL[i1] - dL[i0]) * t;
            const float yr = dR[i0] + (dR[i1] - dR[i0]) * t;
            const float send = fxEnv[fxDelay] * dlyMix;
            dL[delayWrite] = l * send + yr * dlyFb;
            dR[delayWrite] = r * send + yl * dlyFb;
            if (++delayWrite >= dLen) delayWrite = 0;
            l += yl; r += yr;
        }
        // Reverb send (processed per block below)
        const float rsend = fxEnv[fxReverb] * revMix;
        rsL[i] = l * rsend;
        rsR[i] = r * rsend;

        outL[i] = l;
        outR[i] = r;
    }

    for (int sl = 0; sl < kNumSlots; ++sl)
    {
        const auto& voice = voices[sl];
        if (voice.active && cache[sl].len > 0)
        {
            const double b = playing ? startBeat + (n - 1) * bps : idleBeat;
            double frac = (voice.srcStart + voice.dir * voice.rate * (b - voice.segStart)) / cache[sl].loopBeats;
            uiVoicePos[sl] = (float) (frac - std::floor (frac));
        }
        else uiVoicePos[sl] = -1.0f;
    }
    {
        int padMask = 0;
        const PadVoice* newest[kNumSlots] {};
        for (const auto& pv : pads)
            if (pv.active)
            {
                padMask |= (1 << pv.slot);
                if (newest[pv.slot] == nullptr || pv.age > newest[pv.slot]->age) newest[pv.slot] = &pv;
            }
        uiPadSlotMask = padMask;
        for (int sl = 0; sl < kNumSlots; ++sl)
            if (newest[sl] != nullptr && uiVoicePos[sl].load() < 0.0f && cache[sl].len > 0)
            {
                const auto& pv = *newest[sl];
                const double segLen = pv.stepLen / pv.ratchet;
                const double u = std::fmod (pv.t, segLen);
                const double src = pv.dir > 0 ? pv.sliceStart + pv.rate * u : pv.sliceStart + segLen * pv.rate - pv.rate * u;
                const double frac = src / cache[sl].loopBeats;
                uiVoicePos[sl] = (float) (frac - std::floor (frac));
            }
    }

    reverb.processStereo (rsL, rsR, n);
    for (int i = 0; i < n; ++i)
    {
        masterGain += (masterTarget - masterGain) * gainCoef;
        outL[i] = juce::jlimit (-4.0f, 4.0f, (outL[i] + rsL[i]) * masterGain);
        outR[i] = juce::jlimit (-4.0f, 4.0f, (outR[i] + rsR[i]) * masterGain);
    }

    // Safety: recover from any numerical blow-up
    if (! std::isfinite (ic1[0] + ic1[1] + ic2[0] + ic2[1]) || ! std::isfinite (outL[n - 1] + outR[n - 1]))
    {
        ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f;
        delayBuf.clear(); reverb.reset();
        juce::FloatVectorOperations::clear (outL, n);
        juce::FloatVectorOperations::clear (outR, n);
    }
}
} // namespace pl
