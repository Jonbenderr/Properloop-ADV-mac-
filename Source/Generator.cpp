#include "Generator.h"
#include <cmath>
#include <vector>
#include <algorithm>
#include <array>

namespace pl::gen
{
//==============================================================================
const juce::StringArray& styleNames() { static juce::StringArray a { "Techno", "IDM", "Jungle", "Breakbeat", "Electro" }; return a; }
const juce::StringArray& typeNames()  { static juce::StringArray a { "Drums", "Bass", "Chords", "Percussion" }; return a; }
const juce::StringArray& barsNames()  { static juce::StringArray a { "1 bar", "2 bars", "4 bars" }; return a; }
int barsFromIndex (int idx)           { static const int v[] { 1, 2, 4 }; return v[juce::jlimit (0, 2, idx)]; }
const juce::StringArray& keyNames()   { static juce::StringArray a { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }; return a; }
const juce::StringArray& scaleNames() { static juce::StringArray a { "Minor", "Dorian", "Phrygian", "Major" }; return a; }

juce::String makeName (const Settings& s)
{
    const auto bpmText = std::abs (s.bpm - std::round (s.bpm)) < 0.05 ? juce::String ((int) std::round (s.bpm))
                                                                       : juce::String (s.bpm, 1);
    return styleNames()[s.style] + " " + typeNames()[s.type] + " " + bpmText + "bpm";
}

juce::ValueTree toTree (const Settings& s)
{
    juce::ValueTree t ("GEN");
    t.setProperty ("style", s.style, nullptr);
    t.setProperty ("type", s.type, nullptr);
    t.setProperty ("bars", s.bars, nullptr);
    t.setProperty ("key", s.key, nullptr);
    t.setProperty ("scale", s.scale, nullptr);
    t.setProperty ("seed", (juce::int64) s.seed, nullptr);
    t.setProperty ("bpm", s.bpm, nullptr);
    t.setProperty ("sr", s.sampleRate, nullptr);
    return t;
}

bool fromTree (const juce::ValueTree& t, Settings& s)
{
    if (! t.isValid() || ! t.hasType ("GEN")) return false;
    s.style = juce::jlimit (0, numStyles - 1, (int) t.getProperty ("style", 0));
    s.type = juce::jlimit (0, numTypes - 1, (int) t.getProperty ("type", 0));
    s.bars = juce::jlimit (1, 4, (int) t.getProperty ("bars", 2));
    s.key = juce::jlimit (0, 11, (int) t.getProperty ("key", 9));
    s.scale = juce::jlimit (0, 3, (int) t.getProperty ("scale", 0));
    s.seed = (juce::uint32) (juce::int64) t.getProperty ("seed", 1);
    s.bpm = juce::jlimit (20.0, 400.0, (double) t.getProperty ("bpm", 120.0));
    s.sampleRate = juce::jlimit (8000.0, 384000.0, (double) t.getProperty ("sr", 48000.0));
    return true;
}

//==============================================================================
namespace
{
constexpr double kTwoPi = juce::MathConstants<double>::twoPi;
constexpr double kPi = juce::MathConstants<double>::pi;

inline double mtof (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

/** Tiny deterministic noise source (each voice gets its own). */
struct Noise
{
    juce::uint32 s;
    explicit Noise (juce::uint32 seed) : s (seed * 2654435761u + 12345u) {}
    float next() { s = s * 1664525u + 1013904223u; return (float) ((s >> 8) & 0xFFFF) / 32768.0f - 1.0f; }
};

/** TPT state-variable filter. */
struct SVF
{
    double ic1 = 0, ic2 = 0;
    double lp = 0, bp = 0, hp = 0;
    void process (double x, double fc, double res, double sr)
    {
        const double g = std::tan (kPi * juce::jlimit (10.0, sr * 0.45, fc) / sr);
        const double k = 2.0 - 1.96 * juce::jlimit (0.0, 1.0, res);
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

inline double polyBlep (double t, double dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
    if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
    return 0.0;
}
inline double sawOsc (double ph, double dt) { return 2.0 * ph - 1.0 - polyBlep (ph, dt); }
inline double sqrOsc (double ph, double dt)
{
    double v = ph < 0.5 ? 1.0 : -1.0;
    v += polyBlep (ph, dt);
    double p2 = ph + 0.5; if (p2 >= 1.0) p2 -= 1.0;
    v -= polyBlep (p2, dt);
    return v;
}

//==============================================================================
/** Shared render context: a buffer with a tail that gets folded back into the start. */
struct Ctx
{
    juce::AudioBuffer<float> buf;
    double sr = 48000, s16 = 0;   // samples per 16th
    int loopLen = 0, total = 0, bars = 1;
    double swing = 0.0;           // fraction of a 16th that odd 16ths are delayed

    int at (double step) const
    {
        const double base = std::floor (step);
        double pos = step;
        if (((int) base) % 2 != 0) pos += swing * (1.0 - (step - base));
        return (int) std::lround (pos * s16);
    }

    inline void add (int i, float l, float r)
    {
        if (i < 0 || i >= total) return;
        buf.addSample (0, i, l);
        buf.addSample (1, i, r);
    }

    void foldAndTrim()
    {
        for (int c = 0; c < 2; ++c)
            for (int i = loopLen; i < total; ++i)
                buf.addSample (c, (i - loopLen) % loopLen, buf.getSample (c, i));
        buf.setSize (2, loopLen, true);
    }

    /** ~15 Hz DC blocker, run cyclically (one warm-up pass) so the loop seam stays clean. */
    void dcBlock()
    {
        const double R = 1.0 - (kTwoPi * 15.0 / sr);
        const int n = buf.getNumSamples();
        for (int ch = 0; ch < 2; ++ch)
        {
            float* d = buf.getWritePointer (ch);
            double x1 = 0, y1 = 0;
            for (int i = 0; i < n; ++i) { const double y = d[i] - x1 + R * y1; x1 = d[i]; y1 = y; }   // warm up
            for (int i = 0; i < n; ++i) { const double y = d[i] - x1 + R * y1; x1 = d[i]; y1 = y; d[i] = (float) y; }
        }
    }

    /** Drum bus: fast compressor for glue/punch, then a soft clipper for density.
        Run cyclically (warm-up pass) so the loop seam stays clean. */
    void drumBus (float thresholdDb, float ratio, float clipDrive)
    {
        const int n = buf.getNumSamples();
        float* L = buf.getWritePointer (0);
        float* R = buf.getWritePointer (1);
        const double att = 1.0 - std::exp (-1.0 / (0.008 * sr)), rel = 1.0 - std::exp (-1.0 / (0.12 * sr));
        const double thr = juce::Decibels::decibelsToGain ((double) thresholdDb);
        // normalise peak first so the threshold means the same for every loop
        const float pk = buf.getMagnitude (0, n);
        if (pk > 1.0e-6f) buf.applyGain (1.0f / pk);
        double env = 0.0;
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < n; ++i)
            {
                const double x = juce::jmax (std::abs (L[i]), std::abs (R[i]));
                env += (x - env) * (x > env ? att : rel);
                double g = 1.0;
                if (env > thr) g = std::pow (env / thr, 1.0 / ratio - 1.0);
                if (pass == 1) { L[i] = (float) (L[i] * g); R[i] = (float) (R[i] * g); }
            }
        const float pk2 = buf.getMagnitude (0, n);
        if (pk2 > 1.0e-6f) buf.applyGain (1.0f / pk2);
        const float dn = std::tanh (clipDrive);
        for (int i = 0; i < n; ++i)
        {
            L[i] = std::tanh (L[i] * clipDrive) / dn;
            R[i] = std::tanh (R[i] * clipDrive) / dn;
        }
    }

    /** Loudness-match to a target RMS, but never let the peak exceed maxPeak. */
    void normalise (float targetRms, float maxPeak = 0.89f)
    {
        const int n = buf.getNumSamples();
        const float rms = std::sqrt (0.5f * (buf.getRMSLevel (0, 0, n) * buf.getRMSLevel (0, 0, n)
                                             + buf.getRMSLevel (1, 0, n) * buf.getRMSLevel (1, 0, n)));
        const float pk = buf.getMagnitude (0, n);
        if (rms < 1.0e-7f || pk < 1.0e-7f) return;
        buf.applyGain (juce::jmin (targetRms / rms, maxPeak / pk));
    }
};

inline void panGains (float pan, float& gl, float& gr)
{
    const float a = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
    gl = std::cos (a) * juce::MathConstants<float>::sqrt2;
    gr = std::sin (a) * juce::MathConstants<float>::sqrt2;
}

//==============================================================================
// Drum & percussion voices
//==============================================================================
enum Inst { K, SN, CL, CH, OH, RD, RIM, TOM, CONGA, BELL, SHK, ZAP, BLIP, GLT };

struct Kit
{
    // kick: pitch sweep f0 -> f1, full-level hold, then decay; click transient; saturation
    double kF0 = 260, kF1 = 50, kPD = 0.018, kHold = 0.04, kAD = 0.16, kClick = 0.5, kDrive = 2.5;
    // snare: pitched body + noise + crack
    double sTone = 190, sToneD = 0.06, sNoiseD = 0.07, sHP = 1800, sNoiseAmt = 0.9, sCrack = 0.7;
    // clap
    double cBP = 1200, cDecay = 0.07;
    // hats
    double hTune = 1.0, hClosedD = 0.026, hOpenD = 0.15, hHP = 7500;
    // others
    double congaF = 280, tomF = 110, rimF = 1700;
};

/** Mix level per instrument, so kick and snare lead and the top end sits underneath. */
inline float instGain (int inst)
{
    static const float g[] { 1.0f /*K*/, 0.82f /*SN*/, 0.7f /*CL*/, 0.6f /*CH*/, 0.5f /*OH*/, 0.32f /*RD*/, 0.45f /*RIM*/,
                             0.6f /*TOM*/, 0.55f /*CONGA*/, 0.4f /*BELL*/, 0.38f /*SHK*/, 0.5f /*ZAP*/, 0.45f /*BLIP*/, 0.4f /*GLT*/ };
    return g[juce::jlimit (0, 13, inst)];
}

void renderInst (Ctx& c, Inst inst, int start, float vel, float pan, float pitch, const Kit& k, juce::uint32 seed)
{
    const double sr = c.sr;
    Noise nz (seed);
    float gl, gr; panGains (pan, gl, gr);
    const double pm = std::pow (2.0, pitch / 12.0);
    vel *= instGain (inst);
    auto out = [&] (int i, double v) { c.add (start + i, (float) v * vel * gl, (float) v * vel * gr); };
    auto attack = [] (double t) { return juce::jmin (1.0, t / 0.0003); };

    switch (inst)
    {
        case K:
        {
            const int n = (int) (sr * juce::jmin (0.9, k.kHold + k.kAD * 5.0));
            double ph = 0.0, phc = 0.0;
            const double dn = std::tanh (k.kDrive);
            SVF clickHp;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                const double f = (k.kF1 + (k.kF0 - k.kF1) * std::exp (-t / k.kPD)) * pm;
                ph += kTwoPi * f / sr;
                double amp = t < k.kHold ? 1.0 : std::exp (-(t - k.kHold) / k.kAD);
                const double endFade = juce::jlimit (0.0, 1.0, (n - i) / (0.15 * n));   // reach true silence
                amp *= endFade;
                // saturate the oscillator, THEN apply the envelope: rounder, louder body, clean tail
                double v = std::tanh (std::sin (ph) * k.kDrive) / dn * amp * attack (t);
                // click: short high-passed noise burst + a 3.2 kHz blip = the "beater" attack
                clickHp.process (nz.next(), 2500.0, 0.2, sr);
                phc += kTwoPi * 3200.0 / sr;
                v += k.kClick * (clickHp.hp * 1.4 * std::exp (-t / 0.0011) + 0.6 * std::sin (phc) * std::exp (-t / 0.0016));
                out (i, v);
            }
            break;
        }
        case SN:
        {
            const int n = (int) (sr * juce::jmax (k.sToneD, k.sNoiseD) * 6.0);
            SVF hp, bp, crack;
            double ph1 = 0, ph2 = 0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                const double drop = 1.0 + 0.45 * std::exp (-t / 0.008);       // body pitch drop = snap
                ph1 += kTwoPi * k.sTone * drop * pm / sr;
                ph2 += kTwoPi * k.sTone * 1.48 * drop * pm / sr;
                const double bodyEnv = t < 0.006 ? 1.0 : std::exp (-(t - 0.006) / k.sToneD);
                const double body = (std::sin (ph1) + 0.55 * std::sin (ph2)) * bodyEnv * 0.75;
                const double x = nz.next();
                hp.process (x, k.sHP, 0.15, sr);
                bp.process (x, 5200.0, 0.25, sr);
                const double noiseEnv = t < 0.004 ? 1.0 : std::exp (-(t - 0.004) / k.sNoiseD);
                const double noise = (hp.hp * 0.8 + bp.bp * 0.6) * noiseEnv * k.sNoiseAmt;
                crack.process (x, 6000.0, 0.1, sr);
                const double ck = crack.hp * std::exp (-t / 0.0015) * k.sCrack;
                out (i, std::tanh ((body + noise + ck) * 1.6 * attack (t)) / std::tanh (1.6));
            }
            break;
        }
        case CL:
        {
            const int n = (int) (sr * (0.03 + k.cDecay * 6.0));
            SVF bp, bp2;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                double env = 0.0;
                for (int b = 0; b < 3; ++b) if (t >= b * 0.009) env += std::exp (-(t - b * 0.009) / 0.0035);
                if (t >= 0.018) env += 0.9 * std::exp (-(t - 0.018) / k.cDecay);
                const double x = nz.next();
                bp.process (x, k.cBP * pm, 0.5, sr);
                bp2.process (x, k.cBP * 2.2 * pm, 0.3, sr);
                out (i, std::tanh ((bp.bp * 1.8 + bp2.bp * 0.9) * env * 1.4) / std::tanh (1.4));
            }
            break;
        }
        case CH: case OH: case RD:
        {
            static const double ratios[] { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
            const double decay = inst == CH ? k.hClosedD : inst == OH ? k.hOpenD : 0.3;
            const double tune = k.hTune * pm * (inst == RD ? 1.45 : 1.0);
            const int n = (int) (sr * decay * 6.0);
            double ph[6] {};
            SVF hp, hp2;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                double m = 0.0;
                for (int o = 0; o < 6; ++o)
                {
                    ph[o] += ratios[o] * tune / sr;
                    if (ph[o] >= 1.0) ph[o] -= 1.0;
                    m += ph[o] < 0.5 ? 1.0 : -1.0;
                }
                const double x = m / 6.0 * (inst == RD ? 0.3 : 0.8) + nz.next() * (inst == RD ? 0.55 : 0.45);
                hp.process (x, k.hHP * (inst == RD ? 0.75 : 1.0), 0.15, sr);
                hp2.process (hp.hp, k.hHP * (inst == RD ? 0.75 : 1.0), 0.15, sr);       // steeper: no low mush
                const double e = std::exp (-t / decay);
                double v = hp2.hp * 2.2 * e * (inst == CH ? e : 1.0) * attack (t);   // closed hats: extra-fast tail
                out (i, std::tanh (v * 1.5) / std::tanh (1.5));
            }
            break;
        }
        case RIM:
        {
            const int n = (int) (sr * 0.06);
            SVF bp; double ph = 0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                ph += kTwoPi * k.rimF * pm / sr;
                bp.process (nz.next(), 4200.0 * pm, 0.5, sr);
                out (i, (std::sin (ph) * std::exp (-t / 0.011) * 0.7 + bp.bp * std::exp (-t / 0.005)) * attack (t));
            }
            break;
        }
        case TOM: case CONGA:
        {
            const double f = (inst == TOM ? k.tomF : k.congaF) * pm;
            const double ad = inst == TOM ? 0.22 : 0.13;
            const int n = (int) (sr * ad * 6.0);
            double ph = 0;
            SVF bp;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                ph += kTwoPi * f * (1.0 + 0.6 * std::exp (-t / (inst == TOM ? 0.04 : 0.015))) / sr;
                double v = std::sin (ph) * std::exp (-t / ad);
                bp.process (nz.next(), f * 6.0, 0.3, sr);
                v += bp.bp * std::exp (-t / 0.004) * (inst == CONGA ? 0.9 : 0.4);
                out (i, v * attack (t));
            }
            break;
        }
        case BELL:
        {
            const int n = (int) (sr * 0.8);
            double p1 = 0, p2 = 0;
            SVF bp;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                p1 += 562.0 * pm / sr; if (p1 >= 1) p1 -= 1;
                p2 += 845.0 * pm / sr; if (p2 >= 1) p2 -= 1;
                const double x = (p1 < 0.5 ? 1.0 : -1.0) + (p2 < 0.5 ? 1.0 : -1.0);
                bp.process (x, 800.0 * pm, 0.55, sr);
                const double env = 0.7 * std::exp (-t / 0.015) + 0.35 * std::exp (-t / 0.14);
                out (i, bp.bp * env * 0.9 * attack (t));
            }
            break;
        }
        case SHK:
        {
            const int n = (int) (sr * 0.2);
            SVF hp;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                hp.process (nz.next(), 6500.0, 0.1, sr);
                const double env = juce::jmin (1.0, t / 0.007) * std::exp (-juce::jmax (0.0, t - 0.007) / 0.035);
                out (i, hp.hp * env * 0.7);
            }
            break;
        }
        case ZAP:
        {
            const int n = (int) (sr * 0.12);
            double ph = 0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                ph += kTwoPi * (90.0 + 2600.0 * pm * std::exp (-t / 0.011)) / sr;
                out (i, std::sin (ph) * std::exp (-t / 0.03) * attack (t) * 0.9);
            }
            break;
        }
        case BLIP:   // short dry "pop": fast pitch drop, no FM, no ring - nothing bell-like
        {
            const double f = 330.0 * pm;
            const double ad = 0.018 + (seed % 4) * 0.006;
            const int n = (int) (sr * ad * 6.0);
            double ph = 0;
            SVF bp;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                ph += kTwoPi * f * (1.0 + 1.2 * std::exp (-t / 0.006)) / sr;
                bp.process (nz.next(), f * 3.0, 0.2, sr);
                const double v = std::sin (ph) * std::exp (-t / ad) + bp.bp * std::exp (-t / 0.003) * 0.6;
                out (i, v * attack (t) * 0.8);
            }
            break;
        }
        case GLT:
        {
            const int n = (int) (sr * (0.008 + (seed % 7) * 0.005));
            const int hold = 3 + (int) (seed % 23);
            float held = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                if (i % hold == 0) held = std::round (nz.next() * 3.0f) / 3.0f;
                const double env = 1.0 - (double) i / n;
                out (i, held * env * 0.55);
            }
            break;
        }
    }
}

struct Hit { double step; Inst inst; float vel; float pan = 0.0f; float pitch = 0.0f; };

void renderHits (Ctx& c, const std::vector<Hit>& hits, const Kit& k, juce::Random& r)
{
    for (const auto& h : hits)
        renderInst (c, h.inst, c.at (h.step), h.vel, h.pan, h.pitch, k, (juce::uint32) r.nextInt());
}

std::vector<int> euclid (int pulses, int steps, int rotate)
{
    std::vector<int> out;
    for (int i = 0; i < steps; ++i)
        if (((i * pulses) % steps) < pulses) out.push_back (((i + rotate) % steps + steps) % steps);
    std::sort (out.begin(), out.end());
    return out;
}

Kit makeKit (int style, juce::Random& r)
{
    Kit k;
    auto v = [&r] (double x, double spread) { return x * (1.0 + (r.nextDouble() * 2.0 - 1.0) * spread); };
    switch (style)
    {
        case techno:    k.kF0 = v (260, .1); k.kF1 = v (49, .05); k.kPD = v (.018, .15); k.kHold = v (.04, .2); k.kAD = v (.12, .15); k.kClick = .6; k.kDrive = v (2.6, .15);
                        k.sTone = v (200, .1); k.sToneD = .05; k.sNoiseD = v (.06, .2); k.cBP = v (1150, .1); k.cDecay = v (.075, .15);
                        k.hClosedD = v (.024, .15); k.hOpenD = v (.14, .15); break;
        case idm:       k.kF0 = v (420, .2); k.kF1 = v (52, .1); k.kPD = v (.008, .25); k.kHold = .012; k.kAD = v (.09, .25); k.kClick = .8; k.kDrive = v (3.2, .2);
                        k.sTone = v (260, .25); k.sToneD = .04; k.sNoiseD = v (.045, .3); k.sHP = v (3000, .25); k.sCrack = 1.0;
                        k.hTune = v (1.3, .25); k.hClosedD = v (.018, .25); break;
        case jungle:    k.kF0 = v (250, .08); k.kF1 = v (58, .06); k.kPD = v (.014, .15); k.kHold = .02; k.kAD = v (.085, .15); k.kClick = .75; k.kDrive = v (3.2, .15);
                        k.sTone = v (235, .06); k.sToneD = .045; k.sNoiseD = v (.06, .12); k.sHP = v (2200, .15); k.sNoiseAmt = 1.0; k.sCrack = 1.0;
                        k.hTune = v (1.1, .12); k.hClosedD = v (.03, .15); break;
        case breakbeat: k.kF0 = v (230, .08); k.kF1 = v (55, .06); k.kPD = v (.02, .15); k.kHold = .03; k.kAD = v (.11, .15); k.kClick = .65; k.kDrive = v (3.0, .15);
                        k.sTone = v (210, .08); k.sToneD = .05; k.sNoiseD = v (.07, .12); k.sHP = v (1900, .15); k.sCrack = .85;
                        k.hClosedD = v (.028, .15); k.hOpenD = v (.15, .15); break;
        case electro:   k.kF0 = v (190, .08); k.kF1 = v (46, .05); k.kPD = v (.03, .15); k.kHold = .06; k.kAD = v (.22, .15); k.kClick = .4; k.kDrive = v (2.0, .15);
                        k.sTone = v (185, .08); k.sToneD = .06; k.sNoiseD = v (.07, .15); k.cBP = v (1000, .1); k.hTune = v (0.9, .08); k.hClosedD = .022; break;
        default: break;
    }
    k.congaF = v (k.congaF, .15); k.tomF = v (k.tomF, .2); k.rimF = v (k.rimF, .1);
    return k;
}

//==============================================================================
// Drum & percussion patterns
//==============================================================================
std::vector<Hit> drumPattern (int style, int bars, juce::Random& r, double& swing)
{
    // Tight by design: the groove is decided once and repeated exactly every bar;
    // variation only happens as a fill in the last bar. Velocities follow fixed accent shapes.
    std::vector<Hit> h;
    auto add = [&h] (double s, Inst i, float v, float pan = 0.0f, float pitch = 0.0f) { h.push_back ({ s, i, v, pan, pitch }); };
    static const float acc16[4] { 1.0f, 0.55f, 0.8f, 0.55f };     // 16th-note hat accents within a beat
    auto fillBar = [bars] (int b) { return bars > 1 && b == bars - 1; };

    switch (style)
    {
        case techno:
        {
            swing = 0.0;
            const bool minimal = r.nextFloat() < 0.2f;
            const Inst back = r.nextFloat() < 0.7f ? CL : SN;
            const bool hat16 = r.nextFloat() < 0.7f, openOff = r.nextFloat() < 0.5f;
            std::vector<int> rim;
            for (int st : { 3, 7, 11, 13, 15 }) if (r.nextFloat() < 0.25f) rim.push_back (st);
            const int fill = r.nextInt (3);
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int q = 0; q < 4; ++q) add (o + q * 4, K, 1.0f);
                if (! minimal) { add (o + 4, back, 0.9f); add (o + 12, back, 0.9f); }
                for (int st : { 2, 6, 10, 14 }) add (o + st, openOff ? OH : CH, 0.9f, 0.15f);
                if (hat16) for (int st = 0; st < 16; ++st) if (st % 4 != 2) add (o + st, CH, 0.55f * acc16[st % 4], -0.15f);
                for (int st : rim) add (o + st, RIM, 0.6f, 0.3f);
                if (fillBar (b))
                {
                    if (fill == 0) { add (o + 15, K, 0.8f); }
                    else if (fill == 1) { for (int st : { 13, 14, 15 }) add (o + st, back, 0.55f + 0.15f * (float) (st - 13)); }
                    else { for (int t = 0; t < 4; ++t) add (o + 14 + t * 0.5, CH, 0.5f + 0.12f * (float) t, 0.15f); }
                }
            }
            break;
        }
        case electro:
        {
            swing = 0.03;
            static const int kp[5][4] { { 0, 6, 10, -1 }, { 0, 3, 10, 11 }, { 0, 10, 13, -1 }, { 0, 6, 8, 11 }, { 0, 7, 10, -1 } };
            const int kv = r.nextInt (5);
            const bool layerClap = r.nextFloat() < 0.5f, openHat = r.nextFloat() < 0.5f;
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int st : kp[kv]) if (st >= 0) add (o + st, K, st == 0 ? 1.0f : 0.9f);
                add (o + 4, SN, 0.95f); add (o + 12, SN, 0.95f);
                if (layerClap) { add (o + 4, CL, 0.6f); add (o + 12, CL, 0.6f); }
                for (int st = 0; st < 16; ++st) add (o + st, CH, 0.75f * acc16[st % 4], 0.2f);
                if (openHat) add (o + 14, OH, 0.6f, 0.2f);
                if (fillBar (b)) for (int t = 0; t < 4; ++t) add (o + 14 + t * 0.5, SN, 0.45f + 0.15f * (float) t);
            }
            break;
        }
        case breakbeat:
        {
            swing = 0.05 + r.nextDouble() * 0.05;
            static const int kp[5][3] { { 0, 10, -1 }, { 0, 2, 10 }, { 0, 7, 10 }, { 0, 10, 11 }, { 0, 3, 10 } };
            const int kv = r.nextInt (5);
            std::vector<int> ghosts;
            for (int st : { 7, 9, 14, 15 }) if (r.nextFloat() < 0.4f) ghosts.push_back (st);
            if (ghosts.size() > 2) ghosts.resize (2);
            const bool hat16 = r.nextFloat() < 0.4f, useOpen = r.nextFloat() < 0.5f;
            const int openAt = r.nextBool() ? 6 : 14;
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int st : kp[kv]) if (st >= 0) add (o + st, K, st == 0 ? 1.0f : 0.9f);
                add (o + 4, SN, 1.0f); add (o + 12, SN, 1.0f);
                for (int g : ghosts) add (o + g, SN, 0.32f, -0.1f);
                for (int st = 0; st < 16; st += 2) if (! (useOpen && st == openAt)) add (o + st, CH, st % 4 == 0 ? 0.85f : 0.6f, 0.25f);
                if (hat16) for (int st = 1; st < 16; st += 2) add (o + st, CH, 0.35f, 0.25f);
                if (useOpen) add (o + openAt, OH, 0.7f, 0.25f);
                if (fillBar (b)) for (int t = 0; t < 3; ++t) add (o + 13 + t, SN, 0.55f + 0.15f * (float) t);
            }
            break;
        }
        case jungle:
        {
            swing = 0.02;
            // Amen-style: an A bar and a B bar, chopped ONCE (half-bars rearranged), then repeated.
            struct HalfHit { double s; Inst i; float v; };
            const std::vector<HalfHit> A1 { {0,K,1.f}, {2,K,.9f}, {4,SN,1.f}, {7,SN,.45f} };
            const std::vector<HalfHit> A2 { {1,SN,.6f}, {2,K,.9f}, {3,K,.75f}, {4,SN,1.f}, {7,SN,.45f} };
            const std::vector<HalfHit> B1 { {0,K,1.f}, {2,K,.9f}, {4,SN,1.f}, {7,SN,.45f} };
            const std::vector<HalfHit> B2 { {1,SN,.6f}, {2,K,.9f}, {4,SN,1.f}, {6,SN,.55f} };
            const std::vector<HalfHit>* halves[4] { &A1, &A2, &B1, &B2 };
            int arrangement[4] { 0, 1, 2, 3 };
            for (int k = 0; k < 4; ++k) if (r.nextFloat() < 0.3f) arrangement[k] = r.nextInt (4);
            const bool hats16 = r.nextFloat() < 0.5f;
            const int fill = r.nextInt (3);
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int half = 0; half < 2; ++half)
                    for (const auto& x : *halves[arrangement[(b % 2) * 2 + half]]) add (o + half * 8 + x.s, x.i, x.v);
                for (int st = 0; st < 16; st += 2) add (o + st, RD, st % 4 == 0 ? 0.8f : 0.6f, 0.3f);
                if (hats16) for (int st = 1; st < 16; st += 2) add (o + st, CH, 0.4f, -0.25f);
                if (fillBar (b))
                {
                    if (fill == 0) for (int t = 0; t < 8; ++t) add (o + 12 + t * 0.5, SN, 0.35f + 0.09f * (float) t);
                    else if (fill == 1) { add (o + 14, SN, 0.8f); add (o + 14.5, SN, 0.6f); add (o + 15, SN, 0.9f); add (o + 15.5, SN, 0.7f); }
                }
            }
            break;
        }
        case idm:
        {
            swing = 0.0;
            // Odd but locked: euclidean layers + rolls fixed once and repeated on the 32nd grid.
            const auto kE = euclid (3 + 2 * r.nextInt (3), 16, r.nextInt (16));
            const auto sE = euclid (2 + r.nextInt (2), 16, 4 + r.nextInt (8));
            const auto hE = euclid (9 + r.nextInt (5), 16, r.nextInt (16));
            struct Roll { double st, span; int n; Inst ins; bool up; float pitch; };
            std::vector<Roll> rolls;
            for (int k = 0; k < 2 + r.nextInt (2); ++k)
                rolls.push_back ({ (double) r.nextInt (15), 0.5 * (1 + r.nextInt (2)), 3 + r.nextInt (4),
                                   (Inst) std::array<int, 4> { SN, CH, GLT, BLIP }[(size_t) r.nextInt (4)], r.nextBool(), (float) (r.nextInt (13) - 6) });
            std::vector<double> glitches;
            for (int k = 0; k < 2 + r.nextInt (2); ++k) glitches.push_back (r.nextInt (32) * 0.5);
            std::vector<float> snPitch; for (size_t k = 0; k < sE.size(); ++k) snPitch.push_back ((float) (r.nextInt (5) - 2));
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int st : kE) add (o + st, K, st == kE.front() ? 1.0f : 0.85f);
                for (size_t k = 0; k < sE.size(); ++k) add (o + sE[k], SN, 0.9f, 0.0f, snPitch[k]);
                for (int st : hE) add (o + st, CH, 0.6f * acc16[st % 4], st % 2 == 0 ? 0.3f : -0.3f);
                for (const auto& rl : rolls)
                    for (int j = 0; j < rl.n; ++j)
                    {
                        const float f = (float) j / (float) (rl.n - 1);
                        add (o + rl.st + rl.span * j / rl.n, rl.ins, 0.35f + 0.5f * (rl.up ? f : 1.0f - f), 0.0f, rl.ins == BLIP ? rl.pitch : 0.0f);
                    }
                for (double g : glitches) add (o + g, GLT, 0.6f, 0.0f);
                if (fillBar (b)) for (int t = 0; t < 8; ++t) add (o + 14 + t * 0.25, CH, 0.3f + 0.08f * (float) t, -0.4f + 0.1f * (float) t);
            }
            break;
        }
        default: break;
    }
    return h;
}

std::vector<Hit> percPattern (int style, int bars, juce::Random& r, double& swing, const int* scale, int key)
{
    std::vector<Hit> h;
    auto add = [&h] (double s, Inst i, float v, float pan = 0.0f, float pitch = 0.0f) { h.push_back ({ s, i, v, pan, pitch }); };
    auto jit = [&r] (float v, float a) { return juce::jlimit (0.05f, 1.0f, v + (r.nextFloat() * 2.0f - 1.0f) * a); };
    auto motif = [&r] (std::initializer_list<int> pool, float p) { std::vector<int> m; for (int s : pool) if (r.nextFloat() < p) m.push_back (s); return m; };

    switch (style)
    {
        case techno:
        {
            swing = 0.0;
            auto congas = motif ({ 3, 6, 7, 10, 11, 13, 14 }, 0.4f);
            auto rims = motif ({ 3, 11, 15 }, 0.5f);
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int s = 0; s < 16; ++s) add (o + s, SHK, s % 4 == 2 ? 0.55f : jit (0.3f, 0.06f), 0.35f);
                for (size_t i = 0; i < congas.size(); ++i) add (o + congas[i], CONGA, jit (0.7f, 0.1f), -0.4f, i % 3 == 1 ? 5.0f : i % 3 == 2 ? 7.0f : 0.0f);
                for (int s : rims) add (o + s, RIM, 0.55f, 0.2f);
                if (b == bars - 1 && r.nextFloat() < 0.5f) { add (o + 13, TOM, 0.6f, -0.3f, 5); add (o + 14, TOM, 0.65f, 0, 2); add (o + 15, TOM, 0.7f, 0.3f); }
            }
            break;
        }
        case electro:
        {
            swing = 0.06;
            auto congas = motif ({ 0, 3, 6, 10, 13 }, 0.5f);
            auto zaps = motif ({ 2, 7, 11, 14 }, 0.45f);
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (size_t k = 0; k < congas.size(); ++k) add (o + congas[k], CONGA, 0.7f, 0.3f, k % 2 == 0 ? -5.0f : 2.0f);
                for (int s : zaps) add (o + s, ZAP, jit (0.65f, 0.1f), -0.3f, (float) (r.nextInt (5) - 2));
                for (int s : { 1, 5, 9, 13 }) if (r.nextFloat() < 0.6f) add (o + s, RIM, 0.45f, -0.1f);
                add (o + 12, CL, 0.6f);
            }
            break;
        }
        case breakbeat:
        {
            swing = 0.15;
            auto bongos = motif ({ 2, 3, 6, 9, 11, 14, 15 }, 0.45f);
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int s = 0; s < 16; ++s) add (o + s, SHK, s % 2 == 0 ? jit (0.45f, 0.05f) : jit (0.3f, 0.05f), 0.3f);
                for (int s : bongos) add (o + s, CONGA, jit (0.65f, 0.1f), -0.35f, r.nextBool() ? 7.0f : 0.0f);
                if (r.nextFloat() < 0.6f) add (o + 7, RIM, 0.5f, 0.15f);
                if (r.nextFloat() < 0.3f) add (o + 15, TOM, 0.55f, 0.2f, 3);
            }
            break;
        }
        case jungle:
        {
            swing = 0.04;
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int s = 0; s < 16; s += 2) add (o + s, RD, s % 4 == 0 ? 0.6f : 0.42f, 0.3f);
                for (int s = 0; s < 16; ++s) add (o + s, SHK, jit (0.3f, 0.08f), -0.3f);
                if (r.nextFloat() < 0.5f)
                {
                    const int st = r.nextInt (12);
                    for (int t = 0; t < 6; ++t) add (o + st + t * 0.5, CONGA, 0.4f + 0.06f * (float) t, -0.2f + 0.08f * (float) t, (float) (t % 3) * 3.0f);
                }
                for (int s : { 3, 11 }) if (r.nextFloat() < 0.5f) add (o + s, RIM, 0.4f);
            }
            break;
        }
        case idm:
        {
            swing = 0.0;
            auto bE = euclid (5 + r.nextInt (4), 16, r.nextInt (16));
            auto pE = euclid (3 + r.nextInt (3), 16, r.nextInt (16));
            for (int b = 0; b < bars; ++b)
            {
                const double o = b * 16.0;
                for (int s : bE)
                {
                    const int deg = r.nextInt (10);
                    const float semis = (float) (scale[deg % 7] + 12 * (deg / 7) + key - 9);
                    add (o + s + (r.nextDouble() - 0.5) * 0.2, BLIP, jit (0.55f, 0.2f), r.nextFloat() * 1.4f - 0.7f, semis);
                }
                for (int s : pE) add (o + s, RIM, jit (0.5f, 0.2f), r.nextFloat() - 0.5f, (float) (r.nextInt (12)));
                for (int k = 0; k < 3 + r.nextInt (4); ++k) add (o + r.nextInt (32) * 0.5, GLT, jit (0.5f, 0.25f), r.nextFloat() * 2 - 1);
                if (r.nextFloat() < 0.5f)
                {
                    const double st = o + r.nextInt (14);
                    const int n = 4 + r.nextInt (5);
                    for (int j = 0; j < n; ++j) add (st + 1.5 * j / n, TOM, 0.3f + 0.5f * (float) j / (float) n, 0.0f, (float) (12 - j * 2));
                }
            }
            break;
        }
        default: break;
    }
    return h;
}

//==============================================================================
// Bass
//==============================================================================
struct BassP
{
    int wave = 0;            // 0 saw, 1 square, 2 sub sine, 3 reese
    double cutoff = 400, res = 0.3, envAmt = 1200, envDecay = 0.08, drive = 1.5;
    double ampDecay = 0.0;   // 0 = sustain for the note length
    bool sub = false;
};

void bassNote (Ctx& c, double startStep, double lenSteps, double freq, double slideFrom, float vel, bool accent,
               const BassP& p, double lfoPhase)
{
    const double sr = c.sr;
    const int start = c.at (startStep);
    const int len = juce::jmax (32, (int) (lenSteps * c.s16));
    const int rel = (int) (0.012 * sr);
    double ph[3] { 0.0, 0.33, 0.66 }, phSub = 0;
    SVF f1, f2;
    const double acc = accent ? 1.6 : 1.0;
    const double dn = std::tanh (p.drive);
    for (int i = 0; i < len + rel; ++i)
    {
        const double t = i / sr;
        double f = freq;
        if (slideFrom > 0) f = freq + (slideFrom - freq) * std::exp (-t / 0.045);
        double x = 0;
        if (p.wave == 3)
        {
            for (int o = 0; o < 2; ++o)
            {
                const double fo = f * (o == 0 ? 0.993 : 1.007);
                ph[o] += fo / sr; if (ph[o] >= 1) ph[o] -= 1;
                x += sawOsc (ph[o], fo / sr) * 0.5;
            }
        }
        else
        {
            ph[0] += f / sr; if (ph[0] >= 1) ph[0] -= 1;
            x = p.wave == 0 ? sawOsc (ph[0], f / sr) : p.wave == 1 ? sqrOsc (ph[0], f / sr) : std::sin (kTwoPi * ph[0]);
        }
        double cut = p.cutoff + p.envAmt * acc * std::exp (-t / p.envDecay);
        if (p.wave == 3) cut *= 1.0 + 0.45 * std::sin (kTwoPi * 0.35 * (startStep * c.s16 / sr + t) + lfoPhase);
        f1.process (x, cut, p.res, sr);
        f2.process (f1.lp, cut * 1.5, 0.0, sr);
        double y = p.wave == 2 ? x : f2.lp;
        if (p.sub) { phSub += 0.5 * f / sr; if (phSub >= 1) phSub -= 1; y += 0.55 * std::sin (kTwoPi * phSub); }
        y = std::tanh (y * p.drive) / dn;
        double env = juce::jmin (1.0, t / 0.003);
        if (p.ampDecay > 0) env *= std::exp (-t / p.ampDecay);
        if (i >= len) env *= 1.0 - (double) (i - len) / rel;
        const float v = (float) (y * env * vel);
        c.add (start + i, v, v);
    }
}

//==============================================================================
// Chords
//==============================================================================
struct ChordP
{
    int kind = 0;            // 0 stab, 1 pad, 2 (unused), 3 pluck, 4 rave
    double cutoff = 1200, envAmt = 2500, envDecay = 0.06, attack = 0.003, release = 0.05, detune = 0.006, res = 0.25;
};

void chordNotes (Ctx& c, juce::AudioBuffer<float>& dst, double startStep, double lenSteps, const std::vector<double>& freqs,
                 float vel, const ChordP& p)
{
    const double sr = c.sr;
    const int start = c.at (startStep);
    const int len = juce::jmax (32, (int) (lenSteps * c.s16));
    const int rel = (int) (p.release * sr);
    const float norm = 1.0f / std::sqrt ((float) juce::jmax<size_t> (1, freqs.size()));
    int voiceIdx = 0;
    for (double fr : freqs)
    {
        double ph[4] { 0.1 * voiceIdx, 0.37, 0.71, 0.53 }, pm = 0, pc = 0;
        SVF fl, fr2;
        const float pan = freqs.size() > 1 ? -0.6f + 1.2f * (float) voiceIdx / (float) (freqs.size() - 1) : 0.0f;
        float gl, gr; panGains (pan * 0.7f, gl, gr);
        for (int i = 0; i < len + rel; ++i)
        {
            const int idx = start + i;
            if (idx >= dst.getNumSamples()) break;
            const double t = i / sr;
            double f = fr;
            if (p.kind == 4) f *= std::pow (2.0, -2.0 * std::exp (-t / 0.035) / 12.0);   // rave stab pitch swoop up
            double x = 0;
            if (p.kind == 2)
            {
                pm += kTwoPi * f * 3.5 / sr; pc += kTwoPi * f / sr;
                x = std::sin (pc + 2.2 * std::exp (-t / 0.15) * std::sin (pm));
            }
            else
            {
                const int nOsc = p.kind == 1 || p.kind == 4 ? 3 : 2;
                for (int o = 0; o < nOsc; ++o)
                {
                    const double det = 1.0 + p.detune * (o - (nOsc - 1) * 0.5);
                    const double fo = f * det;
                    ph[o] += fo / sr; if (ph[o] >= 1) ph[o] -= 1;
                    x += sawOsc (ph[o], fo / sr) / nOsc;
                }
            }
            double y = x;
            if (p.kind != 2)
            {
                const double cut = p.cutoff + p.envAmt * std::exp (-t / p.envDecay);
                fl.process (x, cut, p.res, sr);
                fr2.process (fl.lp, cut * 1.4, 0.0, sr);
                y = fr2.lp;
            }
            double env = juce::jmin (1.0, t / p.attack);
            if (p.kind == 2) env *= std::exp (-t / 0.6);
            if (p.kind == 3) env *= std::exp (-t / 0.18);
            if (i >= len) env *= 1.0 - (double) (i - len) / juce::jmax (1, rel);
            const float v = (float) (y * env) * vel * norm;
            dst.addSample (0, idx, v * gl);
            dst.addSample (1, idx, v * gr);
        }
        ++voiceIdx;
    }
}

void dubDelay (juce::AudioBuffer<float>& b, int delaySamples, float fb, float wet, double sr)
{
    const int n = b.getNumSamples();
    juce::AudioBuffer<float> d (2, n); d.clear();
    SVF lp[2], hp[2];
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < 2; ++c)
        {
            const int j = i - delaySamples;
            const float fbIn = j >= 0 ? d.getSample (1 - c, j) : 0.0f;    // ping-pong
            double x = b.getSample (c, i) + fbIn * fb;
            lp[c].process (x, 3200.0, 0.1, sr);
            hp[c].process (lp[c].lp, 180.0, 0.1, sr);
            d.setSample (c, i, (float) hp[c].hp);
        }
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < n; ++i)
        {
            const int j = i - delaySamples;
            if (j >= 0) b.addSample (c, i, d.getSample (c, j) * wet);
        }
}

//==============================================================================
static const int kScales[4][7] {
    { 0, 2, 3, 5, 7, 8, 10 },   // minor
    { 0, 2, 3, 5, 7, 9, 10 },   // dorian
    { 0, 1, 3, 5, 7, 8, 10 },   // phrygian
    { 0, 2, 4, 5, 7, 9, 11 } }; // major

int degreeToMidi (int root, const int* sc, int deg)
{
    const int oct = (int) std::floor (deg / 7.0);
    const int d = ((deg % 7) + 7) % 7;
    return root + 12 * oct + sc[d];
}

std::vector<double> chordFreqs (int root, const int* sc, int degree, int notes, int inversion = 0)
{
    std::vector<double> f;
    for (int n = 0; n < notes; ++n)
    {
        int m = degreeToMidi (root, sc, degree + 2 * n);
        if (n < inversion) m += 12;
        f.push_back (mtof (m));
    }
    return f;
}
} // namespace

//==============================================================================
juce::AudioBuffer<float> generate (const Settings& s)
{
    juce::Random r ((juce::int64) s.seed * 7919 + s.style * 131 + s.type * 17);
    Ctx c;
    c.sr = s.sampleRate;
    c.bars = juce::jlimit (1, 4, s.bars);
    c.s16 = 60.0 / s.bpm / 4.0 * s.sampleRate;
    c.loopLen = (int) std::lround (c.bars * 4 * 60.0 / s.bpm * s.sampleRate);
    c.total = c.loopLen + (int) (s.sampleRate * 3.0);
    c.buf.setSize (2, c.total);
    c.buf.clear();

    const int* sc = kScales[juce::jlimit (0, 3, s.scale)];
    const int bassRoot = [&] { int m = 36 + s.key; if (m > 42) m -= 12; return m; }();
    const int chordRoot = 57 + s.key > 64 ? 45 + s.key : 57 + s.key;
    const int bars = c.bars;

    if (s.type == drums || s.type == perc)
    {
        const Kit kit = makeKit (s.style, r);
        double swing = 0;
        auto hits = s.type == drums ? drumPattern (s.style, bars, r, swing) : percPattern (s.style, bars, r, swing, sc, s.key);
        c.swing = swing;
        renderHits (c, hits, kit, r);
        c.foldAndTrim();
        c.dcBlock();
        if (s.type == drums) c.drumBus (-12.0f, 3.0f, 1.5f);
        else                 c.drumBus (-12.0f, 2.5f, 1.3f);
        c.normalise (s.type == drums ? 0.24f : 0.17f);
        return std::move (c.buf);
    }

    if (s.type == bass)
    {
        BassP p;
        auto note = [&] (double st, double len, int deg, int octave, float vel, bool acc, int slideDeg = -999)
        {
            const double f = mtof (degreeToMidi (bassRoot + 12 * octave, sc, deg));
            const double from = slideDeg == -999 ? 0.0 : mtof (degreeToMidi (bassRoot + 12 * octave, sc, slideDeg));
            bassNote (c, st, len, f, from, vel, acc, p, r.nextDouble() * kTwoPi);
        };
        switch (s.style)
        {
            case techno:
            {
                p.wave = 0; p.cutoff = 180 + r.nextDouble() * 250; p.res = 0.35; p.envAmt = 700 + r.nextDouble() * 900; p.envDecay = 0.05; p.drive = 2.0;
                const bool rolling = r.nextFloat() < 0.6f;
                for (int b = 0; b < bars; ++b)
                    for (int q = 0; q < 4; ++q)
                    {
                        const double o = b * 16.0 + q * 4;
                        if (rolling)
                            for (int k = 1; k < 4; ++k)
                            {
                                const int deg = (k == 3 && r.nextFloat() < 0.15f) ? 7 : (r.nextFloat() < 0.08f ? 4 : 0);
                                note (o + k, 0.65, deg, 1, k == 1 ? 0.95f : 0.8f, k == 1);
                            }
                        else
                            note (o + 2, 1.4, r.nextFloat() < 0.12f ? 4 : 0, 1, 0.95f, true);
                    }
                break;
            }
            case electro:
            {
                p.wave = 1; p.cutoff = 350; p.res = 0.45; p.envAmt = 1600; p.envDecay = 0.07; p.drive = 1.8;
                std::vector<int> steps;
                for (int st : { 0, 3, 6, 8, 10, 11, 14 }) if (st == 0 || r.nextFloat() < 0.6f) steps.push_back (st);
                static const int pool[] { 0, 0, 7, 6, 4, 2 };
                std::vector<int> degs; for (size_t i = 0; i < steps.size(); ++i) degs.push_back (pool[r.nextInt (6)]);
                for (int b = 0; b < bars; ++b)
                    for (size_t i = 0; i < steps.size(); ++i)
                    {
                        const double len = (i + 1 < steps.size() ? steps[i + 1] - steps[i] : 16 - steps[i]) * 0.8;
                        const bool slide = i > 0 && r.nextFloat() < 0.2f;
                        note (b * 16.0 + steps[i], len, degs[i], 1, 0.9f, i == 0, slide ? degs[i - 1] : -999);
                    }
                break;
            }
            case breakbeat:
            {
                if (r.nextBool()) { p.wave = 2; p.drive = 2.4; }                                   // round sub
                else { p.wave = 0; p.cutoff = 260 + r.nextDouble() * 200; p.res = 0.2; p.envAmt = 500; p.envDecay = 0.12; p.drive = 1.8; }
                static const int progs[4][4] { { 0, 0, 3, 4 }, { 0, 5, 6, 4 }, { 0, 3, 5, 4 }, { 0, 6, 5, 3 } };
                const int* pr = progs[r.nextInt (4)];
                struct N { int st; double len; };
                static const std::vector<N> rhythms[5] {
                    { { 0, 6 }, { 7, 2 }, { 10, 4 } },
                    { { 0, 3 }, { 3, 3 }, { 10, 3 }, { 14, 2 } },
                    { { 0, 8 }, { 10, 5.5 } },
                    { { 0, 2 }, { 2, 4 }, { 8, 2 }, { 11, 4.5 } },
                    { { 0, 5 }, { 6, 1 }, { 7, 3 }, { 12, 3.5 } } };
                const auto& rh = rhythms[r.nextInt (5)];
                std::vector<int> moves;
                for (size_t i = 0; i < rh.size(); ++i) moves.push_back (i == 0 ? 0 : std::array<int, 5> { 0, 0, 4, 7, -1 }[(size_t) r.nextInt (5)]);
                for (int b = 0; b < bars; ++b)
                {
                    const int d = pr[b % 4];
                    for (size_t i = 0; i < rh.size(); ++i)
                        note (b * 16.0 + rh[i].st, rh[i].len, d + moves[i], 0, i == 0 ? 1.0f : 0.85f, i == 0);
                }
                break;
            }
            case jungle:
            {
                p.wave = 3; p.cutoff = 380 + r.nextDouble() * 250; p.res = 0.25; p.envAmt = 200; p.envDecay = 0.3; p.drive = 1.6; p.sub = true;
                static const int progs[3][4] { { 0, 5, 6, 4 }, { 0, 0, 5, 6 }, { 0, 3, 0, 6 } };
                const int* pr = progs[r.nextInt (3)];
                for (int b = 0; b < bars; ++b)
                {
                    const int d = pr[b % 4];
                    if (r.nextFloat() < 0.5f) note (b * 16.0, 15.5, d, 0, 0.95f, false);
                    else { note (b * 16.0, 9.5, d, 0, 0.95f, false); note (b * 16.0 + 10, 5.5, d + (r.nextBool() ? 4 : -2), 0, 0.9f, false, d); }
                }
                break;
            }
            case idm:
            {
                p.wave = r.nextBool() ? 0 : 1; p.res = 0.78; p.drive = 2.2; p.envDecay = 0.09;
                int prevDeg = 0;
                for (int b = 0; b < bars; ++b)
                    for (int st = 0; st < 16; ++st)
                    {
                        if (r.nextFloat() < 0.3f && st != 0) continue;
                        const double sweep = 0.5 + 0.5 * std::sin (kTwoPi * (b * 16 + st) / (bars * 16.0));
                        p.cutoff = 250 + 1200 * sweep; p.envAmt = 1800 + 1500 * sweep;
                        const int deg = r.nextInt (10) - 2;
                        const bool acc = r.nextFloat() < 0.3f, slide = r.nextFloat() < 0.2f;
                        note (b * 16.0 + st, slide ? 1.05 : 0.55, deg, 1, acc ? 1.0f : 0.75f, acc, slide ? prevDeg : -999);
                        prevDeg = deg;
                    }
                break;
            }
            default: break;
        }
        c.foldAndTrim();
        c.dcBlock();
        c.normalise (0.24f);
        return std::move (c.buf);
    }

    // ---- chords
    juce::AudioBuffer<float> layer (2, c.total);
    layer.clear();
    ChordP p;
    switch (s.style)
    {
        case techno:
        {
            p.kind = 0; p.cutoff = 700 + r.nextDouble() * 500; p.envAmt = 2200; p.envDecay = 0.05; p.release = 0.06; p.detune = 0.008;
            std::vector<int> pos;
            for (int st : { 2, 3, 6, 7, 10, 11, 14 }) if (r.nextFloat() < 0.3f) pos.push_back (st);
            if (pos.empty()) pos = { 3, 10 };
            const auto ch = chordFreqs (chordRoot, sc, 0, 4, r.nextInt (2));
            for (int b = 0; b < bars; ++b)
                for (int st : pos) chordNotes (c, layer, b * 16.0 + st, 0.5, ch, 0.9f, p);
            dubDelay (layer, (int) (3 * c.s16), 0.58f, 0.6f, c.sr);
            break;
        }
        case electro:
        {
            if (r.nextBool())
            {
                p.kind = 3; p.cutoff = 900; p.envAmt = 3000; p.envDecay = 0.05; p.release = 0.03;
                static const int arpDegs[] { 0, 2, 4, 7, 4, 2 };
                const int dir = r.nextInt (3);
                for (int b = 0; b < bars; ++b)
                    for (int st = 0; st < 16; ++st)
                    {
                        const int i = dir == 0 ? st % 6 : dir == 1 ? (5 - st % 6) : r.nextInt (6);
                        chordNotes (c, layer, b * 16.0 + st, 0.6, { mtof (degreeToMidi (chordRoot + 12, sc, arpDegs[i])) }, 0.75f, p);
                    }
                dubDelay (layer, (int) (3 * c.s16), 0.35f, 0.35f, c.sr);
            }
            else
            {
                p.kind = 3; p.cutoff = 1400; p.envAmt = 2500; p.envDecay = 0.08; p.release = 0.04;
                const int prog[] { 0, 0, 3, 4 };
                for (int b = 0; b < bars; ++b)
                    for (int st : { 0, 3, 6, 10 })
                        chordNotes (c, layer, b * 16.0 + st, 1.2, chordFreqs (chordRoot, sc, prog[b % 4], 3), 0.85f, p);
            }
            break;
        }
        case breakbeat:
        {
            p.kind = 4; p.cutoff = 2200; p.envAmt = 3000; p.envDecay = 0.12; p.release = 0.08; p.detune = 0.012;
            static const int progs[3][4] { { 0, 0, 5, 6 }, { 0, 3, 4, 3 }, { 0, 5, 3, 4 } };
            const int* pr = progs[r.nextInt (3)];
            const bool dotted = r.nextBool();
            for (int b = 0; b < bars; ++b)
            {
                const auto ch = chordFreqs (chordRoot, sc, pr[b % 4], 3);
                if (dotted) for (int st : { 0, 3, 6 }) chordNotes (c, layer, b * 16.0 + st, 1.5, ch, 0.85f, p);
                else { chordNotes (c, layer, b * 16.0, 2.5, ch, 0.9f, p); chordNotes (c, layer, b * 16.0 + 10, 2.0, ch, 0.8f, p); }
            }
            break;
        }
        case jungle:
        {
            p.kind = 1; p.cutoff = 1500 + r.nextDouble() * 900; p.envAmt = 0; p.envDecay = 1; p.attack = 0.25; p.release = 0.6; p.detune = 0.01; p.res = 0.1;
            static const int progs[3][4] { { 0, 5, 6, 4 }, { 0, 3, 5, 6 }, { 0, 6, 5, 6 } };
            const int* pr = progs[r.nextInt (3)];
            for (int b = 0; b < bars; ++b)
                chordNotes (c, layer, b * 16.0, 15.0, chordFreqs (chordRoot, sc, pr[b % 4], 4, r.nextInt (2)), 0.8f, p);
            if (r.nextFloat() < 0.35f)
            {
                ChordP st; st.kind = 4; st.cutoff = 2500; st.envAmt = 2500; st.envDecay = 0.08; st.release = 0.05;
                for (int b = 0; b < bars; ++b) chordNotes (c, layer, b * 16.0 + 6, 1.0, chordFreqs (chordRoot + 12, sc, pr[b % 4], 3), 0.45f, st);
            }
            break;
        }
        case idm:
        {
            // soft filtered saw plucks over a quiet, dark pad (no FM bells)
            p.kind = 3; p.cutoff = 500 + r.nextDouble() * 400; p.envAmt = 1500; p.envDecay = 0.09; p.release = 0.15; p.detune = 0.008; p.res = 0.3;
            ChordP pad; pad.kind = 1; pad.cutoff = 700; pad.envAmt = 0; pad.envDecay = 1; pad.attack = 0.3; pad.release = 0.5; pad.detune = 0.01; pad.res = 0.1;
            auto hits = euclid (5 + r.nextInt (3), 16, r.nextInt (16));
            for (int b = 0; b < bars; ++b)
            {
                const int deg = r.nextInt (7);
                std::vector<int> voicing;
                for (int n = 0; n < 4; ++n) voicing.push_back (degreeToMidi (chordRoot, sc, deg + 2 * n + (n >= 2 ? 7 : 0)));
                { std::vector<double> pf; for (int m : voicing) pf.push_back (mtof (m - 12)); chordNotes (c, layer, b * 16.0, 15.0, pf, 0.35f, pad); }
                for (int h : hits)
                {
                    const bool chord = r.nextFloat() < 0.25f;
                    std::vector<double> fs;
                    if (chord) for (int m : voicing) fs.push_back (mtof (m));
                    else fs.push_back (mtof (voicing[(size_t) r.nextInt ((int) voicing.size())] + (r.nextBool() ? 12 : 0)));
                    chordNotes (c, layer, b * 16.0 + h, 1 + r.nextInt (3), fs, chord ? 0.7f : 0.6f, p);
                }
            }
            dubDelay (layer, (int) (r.nextBool() ? 3 * c.s16 : 2 * c.s16), 0.4f, 0.4f, c.sr);
            break;
        }
        default: break;
    }
    for (int ch = 0; ch < 2; ++ch) c.buf.addFrom (ch, 0, layer, ch, 0, c.total);
    c.foldAndTrim();
    c.dcBlock();
    c.normalise (0.15f);
    return std::move (c.buf);
}
} // namespace pl::gen
