// Headless test for the ProperLoop engine: builds synthetic loops, stretches them,
// runs the sequencer with heavy randomisation and checks the output is sane.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "Engine.h"
#include "Generator.h"

using namespace pl;

struct DummyProc : juce::AudioProcessor
{
    DummyProc() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
                  apvts (*this, nullptr, "PROPERLOOP", createLayout()) {}
    const juce::String getName() const override { return "Dummy"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
    juce::AudioProcessorValueTreeState apvts;
};

static juce::AudioBuffer<float> makeDrumLoop (double sr, double bpm, int beats, int seed)
{
    const int n = (int) std::lround (beats * 60.0 / bpm * sr);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    juce::Random r (seed);
    const double spb = 60.0 / bpm * sr;
    for (int beat = 0; beat < beats * 2; ++beat)   // 8th notes
    {
        const int start = (int) (beat * spb / 2);
        const bool kick = beat % 4 == 0, snare = beat % 4 == 2;
        for (int i = 0; i < (int) (0.15 * sr) && start + i < n; ++i)
        {
            const double t = i / sr;
            float s = 0;
            if (kick)  s += (float) (std::sin (2 * juce::MathConstants<double>::pi * (50 + 120 * std::exp (-t * 30)) * t) * std::exp (-t * 12));
            if (snare) s += (r.nextFloat() * 2 - 1) * (float) std::exp (-t * 25) * 0.6f;
            s += (r.nextFloat() * 2 - 1) * (float) std::exp (-t * 80) * 0.25f;   // hat
            b.addSample (0, start + i, s * 0.7f);
            b.addSample (1, start + i, s * 0.7f);
        }
    }
    // bass tone
    for (int i = 0; i < n; ++i)
    {
        const float s = 0.15f * (float) std::sin (2 * juce::MathConstants<double>::pi * (seed == 1 ? 55.0 : 82.4) * i / sr);
        b.addSample (0, i, s); b.addSample (1, i, s);
    }
    return b;
}

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::cout << "FAIL: " << msg << "\n"; ++failures; } else std::cout << "ok:   " << msg << "\n"; } while (0)

static void writeWav (const juce::AudioBuffer<float>& b, double sr, const juce::String& path)
{
    juce::File f (path); f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), sr, 2, 16, {}, 0));
    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    if (auto* demoDir = std::getenv ("PL_DEMO"))
    {
        // Render a listening pack: 2 drum loops per style + one bass and one chord loop per style.
        const double tempos[gen::numStyles] { 130.0, 120.0, 170.0, 135.0, 125.0 };
        for (int st = 0; st < gen::numStyles; ++st)
            for (int k = 0; k < 4; ++k)
            {
                gen::Settings g; g.style = st; g.type = k < 2 ? gen::drums : (k == 2 ? gen::bass : gen::chords);
                g.bars = 4; g.key = 9; g.seed = 777u + (juce::uint32) (k * 31 + st); g.bpm = tempos[st]; g.sampleRate = 44100.0;
                auto a = gen::generate (g);
                juce::String nm = gen::makeName (g).replace (" ", "_") + (k == 1 ? "_b" : "") + ".wav";
                juce::File f (juce::File (demoDir).getChildFile (nm)); f.deleteFile();
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), 44100.0, 2, 16, {}, 0));
                w->writeFromAudioSampleBuffer (a, 0, a.getNumSamples());
            }
        return 0;
    }
    DummyProc proc;
    EngineParams params; params.bind (proc.apvts);
    Pattern pattern;
    SlotBank bank (params);

    const double fileSr = 44100.0, hostSr = 48000.0;
    bank.loadBuffer (0, makeDrumLoop (fileSr, 100.0, 8, 1), fileSr, "beat_a_100bpm");
    bank.loadBuffer (1, makeDrumLoop (fileSr, 92.0, 4, 2), fileSr, "loop b");        // no tempo in name
    bank.loadBuffer (2, makeDrumLoop (fileSr, 140.0, 16, 3), fileSr, "fast 140 loop");

    CHECK (bank.get (0)->src->detectedBeats == 8, "slot 0 detects 8 beats from '100bpm' (got " << bank.get (0)->src->detectedBeats << ")");
    CHECK (bank.get (1)->src->detectedBeats == 4, "slot 1 heuristic detects 4 beats (got " << bank.get (1)->src->detectedBeats << ")");
    CHECK (bank.get (2)->src->detectedBeats == 16, "slot 2 detects 16 beats (got " << bank.get (2)->src->detectedBeats << ")");
    CHECK (bank.loadedMask() == 0b111, "loaded mask");

    const double bpm = 128.0;
    bank.setHostSampleRate (hostSr);
    bank.setBpm (bpm);
    auto t0 = juce::Time::getMillisecondCounterHiRes();
    bank.renderPending (false);
    auto t1 = juce::Time::getMillisecondCounterHiRes();
    std::cout << "stretch render of 3 slots took " << (t1 - t0) << " ms\n";
    const int expected = (int) std::lround (8 * 60.0 / bpm * hostSr);
    CHECK (bank.get (0)->hasStretch && bank.get (0)->stretched->getNumSamples() == expected,
           "slot 0 stretched to " << expected << " samples (got " << bank.get (0)->stretched->getNumSamples() << ")");
    CHECK (! bank.renderPending (false), "nothing left to render after render");

    // ---- 1. Straight playback: a 32-step pattern (8 beats) should reproduce the 8-beat stretched loop
    proc.apvts.getParameter ("length")->setValueNotifyingHost (proc.apvts.getParameter ("length")->convertTo0to1 (32));
    Engine engine (params, pattern, bank);
    engine.prepare (hostSr, 512);
    const int total = expected * 2;
    juce::AudioBuffer<float> out (2, total);
    for (int pos = 0; pos < total; pos += 512)
    {
        const int m = juce::jmin (512, total - pos);
        engine.process (out.getWritePointer (0, pos), out.getWritePointer (1, pos), m, pos * bpm / 60.0 / hostSr, bpm, true);
    }
    {
        // Compare second pass (after any fade-in) with stretched buffer
        const auto& st = *bank.get (0)->stretched;
        double err = 0, ref = 0;
        for (int i = 0; i < expected; ++i)
        {
            const float a = out.getSample (0, expected + i), b = st.getSample (0, i);
            err += (a - b) * (a - b); ref += b * b;
        }
        const double snr = 10 * std::log10 (ref / juce::jmax (1e-12, err));
        CHECK (snr > 40.0, "straight playback matches stretched loop (SNR " << snr << " dB)");
    }
    writeWav (out, hostSr, "/home/claude/test_straight.wav");
    proc.apvts.getParameter ("length")->setValueNotifyingHost (proc.apvts.getParameter ("length")->convertTo0to1 (16));

    // ---- 2. Chaos run: everything randomised
    juce::Random r (42);
    rnd::everything (pattern, 16, bank.loadedMask(), r);
    proc.apvts.getParameter ("chaos")->setValueNotifyingHost (0.35f);
    proc.apvts.getParameter ("swing")->setValueNotifyingHost (0.4f);
    proc.apvts.getParameter ("mutate")->setValueNotifyingHost (proc.apvts.getParameter ("mutate")->convertTo0to1 (1));
    proc.apvts.getParameter ("s2_mode")->setValueNotifyingHost (1.0f);   // slot 2 repitch
    engine.reset();
    const int total2 = (int) (16 * 4 * 60.0 / bpm * hostSr);   // 16 bars
    juce::AudioBuffer<float> out2 (2, total2);
    float peak = 0; double sum = 0; bool finite = true; float maxJump = 0;
    for (int pos = 0; pos < total2; pos += 333)    // odd block size on purpose
    {
        const int m = juce::jmin (333, total2 - pos);
        engine.process (out2.getWritePointer (0, pos), out2.getWritePointer (1, pos), m, pos * bpm / 60.0 / hostSr, bpm, true);
    }
    for (int i = 0; i < total2; ++i)
    {
        const float v = out2.getSample (0, i);
        if (! std::isfinite (v)) finite = false;
        peak = juce::jmax (peak, std::abs (v)); sum += v * v;
        if (i > 0) maxJump = juce::jmax (maxJump, std::abs (v - out2.getSample (0, i - 1)));
    }
    const double rms = std::sqrt (sum / total2);
    CHECK (finite, "chaos output is finite");
    CHECK (rms > 0.01, "chaos output not silent (rms " << rms << ")");
    CHECK (peak < 4.0f, "chaos output peak bounded (" << peak << ")");
    CHECK (engine.mutateCounter.load() >= 10, "auto-mutate fired every bar (" << engine.mutateCounter.load() << " times)");
    std::cout << "      max sample jump " << maxJump << "\n";
    writeWav (out2, hostSr, "/home/claude/test_chaos.wav");

    // ---- 3. Stop: tails ring out then silence, no NaN
    juce::AudioBuffer<float> out3 (2, (int) hostSr * 4);
    engine.process (out3.getWritePointer (0), out3.getWritePointer (1), out3.getNumSamples(), 0, bpm, false);
    float tailEnd = out3.getMagnitude (0, out3.getNumSamples() - 4800, 4800);
    CHECK (tailEnd < 0.05f, "silence after stop + tails (" << tailEnd << ")");

    // ---- 4. Tempo change re-render
    bank.setBpm (90.0);
    bank.renderPending (false);
    CHECK (bank.get (0)->stretched->getNumSamples() == (int) std::lround (8 * 60.0 / 90.0 * hostSr), "re-render at 90 bpm");

    // ---- 5. Randomizer sanity
    for (int k = 0; k < 200; ++k)
    {
        rnd::everything (pattern, 32, 0b101, r);
        rnd::mutate (pattern, 32, 0b101, r, 1.0f);
        rnd::shuffle (pattern, 32, r);
    }
    bool valid = true;
    for (int i = 0; i < kMaxSteps; ++i)
    {
        const auto& s = pattern[i];
        if (s.slot != -1 && s.slot != 0 && s.slot != 2) valid = false;
        if (s.ratchet < 1 || s.ratchet > 4 || s.offset < -kMaxOffset || s.offset > kMaxOffset) valid = false;
    }
    CHECK (valid, "randomizer only uses loaded slots and valid ranges");


    // ---- 6. Declick: pure sines, heavy slicing/ratchets/reverse/gates, no FX => no big jumps
    {
        for (int sl = 0; sl < 2; ++sl)
        {
            juce::AudioBuffer<float> sine (2, (int) (4 * 60.0 / 120.0 * fileSr));
            for (int i = 0; i < sine.getNumSamples(); ++i)
            {
                const float v = 0.5f * (float) std::sin (2 * juce::MathConstants<double>::pi * (sl ? 110.0 : 220.0) * i / fileSr);
                sine.setSample (0, i, v); sine.setSample (1, i, v);
            }
            bank.loadBuffer (sl, sine, fileSr, "sine_120bpm");
        }
        bank.clearSlot (2);
        bank.renderPending (false);
        rnd::everything (pattern, 16, 0b11, r);
        for (int i = 0; i < kMaxSteps; ++i) pattern[i].fxMask = 0;
        proc.apvts.getParameter ("chaos")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("mutate")->setValueNotifyingHost (0.0f);
        engine.reset();
        const int tot = (int) (8 * 4 * 60.0 / 90.0 * hostSr);
        juce::AudioBuffer<float> o (2, tot);
        for (int pos = 0; pos < tot; pos += 256)
        {
            const int m = juce::jmin (256, tot - pos);
            engine.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, pos * 90.0 / 60.0 / hostSr, 90.0, true);
        }
        float mj = 0;
        for (int i = 1; i < tot; ++i) mj = juce::jmax (mj, std::abs (o.getSample (0, i) - o.getSample (0, i - 1)));
        // a 220 Hz sine at 0.5 amplitude moves at most ~0.0144 per sample at 48k
        CHECK (mj < 0.06f, "no clicks at step boundaries (max jump " << mj << ")");
        writeWav (o, hostSr, "/home/claude/test_sines.wav");
    }


    // ---- 7. Audition: slot plays locked to the beat (matches stretched buffer), click adds on beats
    {
        bank.setBpm (bpm); bank.renderPending (false);
        Engine e2 (params, pattern, bank);
        e2.prepare (hostSr, 512);
        const auto& st = *bank.get (0)->stretched;
        const int L = st.getNumSamples();
        juce::AudioBuffer<float> o (2, L * 2); o.clear();
        for (int pos = 0; pos < L * 2; pos += 512)
        {
            const int m = juce::jmin (512, L * 2 - pos);
            const double b = pos * bpm / 60.0 / hostSr;
            e2.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, b, bpm, false);
            e2.addAudition (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, b, bpm, 0, false);
        }
        double err = 0, ref = 0;
        for (int i = 0; i < L; ++i) { const float a = o.getSample (0, L + i), b = st.getSample (0, i); err += (a - b) * (a - b); ref += b * b; }
        const double snr = 10 * std::log10 (ref / juce::jmax (1e-12, err));
        CHECK (snr > 40.0, "audition is beat-locked to the stretched loop (SNR " << snr << " dB)");
    }


    // ---- 8. Pitch sequence: +12 on every step => 220 Hz sine plays at 440 Hz, in both modes
    {
        bank.setPattern (&pattern);
        proc.apvts.getParameter ("length")->setValueNotifyingHost (proc.apvts.getParameter ("length")->convertTo0to1 (16));
        for (int i = 0; i < kMaxSteps; ++i) { pattern[i].setDefault (0); pattern[i].pitch = 12; }
        auto measure = [&] (int mode) -> double
        {
            proc.apvts.getParameter ("pitchMode")->setValueNotifyingHost ((float) mode);
            for (int guard = 0; guard < 64 && bank.renderPending (false); ++guard) {}
            Engine e3 (params, pattern, bank);
            e3.allowMutate = false;
            e3.prepare (hostSr, 512);
            const int tot = (int) hostSr * 2;
            juce::AudioBuffer<float> o (2, tot);
            for (int pos = 0; pos < tot; pos += 512)
            {
                const int m = juce::jmin (512, tot - pos);
                e3.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, pos * bpm / 60.0 / hostSr, bpm, true);
            }
            int crossings = 0;
            const int a0 = (int) hostSr / 2, a1 = (int) hostSr * 3 / 2;
            for (int i = a0 + 1; i < a1; ++i) if (o.getSample (0, i - 1) < 0 && o.getSample (0, i) >= 0) ++crossings;
            return crossings / ((a1 - a0) / hostSr);
        };
        const double fKeep = measure (0);
        CHECK (bank.get (0)->variants[(size_t) (12 + kMaxStepPitch)] != nullptr, "keep-time mode pre-rendered the +12 variant");
        CHECK (std::abs (fKeep - 440.0) < 12.0, "keep-time +12 => ~440 Hz (got " << fKeep << ")");
        const double fSpeed = measure (1);
        CHECK (std::abs (fSpeed - 440.0) < 12.0, "speed mode +12 => ~440 Hz (got " << fSpeed << ")");
    }


    // ---- 9. Shuffle-style randomisers only rearrange existing steps
    {
        juce::Random rr (99);
        for (int i = 0; i < kMaxSteps; ++i) { pattern[i].setDefault (i % 3); pattern[i].pitch = i % 5; }
        auto signature = [&] (int len)
        {
            std::vector<int> v;
            for (int i = 0; i < len; ++i) v.push_back (pattern[i].slot * 100 + pattern[i].pitch);
            std::sort (v.begin(), v.end());
            return v;
        };
        const auto before = signature (16);
        rnd::shuffle (pattern, 16, rr);
        rnd::rotate (pattern, 16, 3);
        rnd::reversePattern (pattern, 16);
        CHECK (signature (16) == before, "mutate/shuffle/rotate/reverse keep the same set of steps");
        bool slicesUntouched = true;
        std::vector<int> origins;
        for (int i = 0; i < 16; ++i)
        {
            if (pattern[i].offset.load() != 0) slicesUntouched = false;
            origins.push_back (pattern[i].origin.load() >= 0 ? pattern[i].origin.load() : i);
        }
        std::sort (origins.begin(), origins.end());
        bool perm = true;
        for (int i = 0; i < 16; ++i) if (origins[(size_t) i] != i) perm = false;
        CHECK (slicesUntouched, "Offset lane is left exactly as it was");
        CHECK (perm, "moved steps still play their original audio positions (hidden origin is a permutation)");
    }


    // ---- 10. Audio check: after a shuffle, each step plays the chunk it played before
    {
        proc.apvts.getParameter ("pitchMode")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("chaos")->setValueNotifyingHost (0.0f);
        // a loop where every 16th has its own amplitude, so chunks are identifiable
        const double lb = 120.0; const int beats4 = 4;
        juce::AudioBuffer<float> lp (2, (int) (beats4 * 60.0 / lb * fileSr));
        const int chunk = lp.getNumSamples() / 16;
        for (int i = 0; i < lp.getNumSamples(); ++i)
        {
            const float amp = 0.05f + 0.05f * (float) (i / chunk);
            const float v = amp * (float) std::sin (2 * juce::MathConstants<double>::pi * 300.0 * i / fileSr);
            lp.setSample (0, i, v); lp.setSample (1, i, v);
        }
        bank.loadBuffer (0, lp, fileSr, "chunks_120bpm");
        for (int guard = 0; guard < 64 && bank.renderPending (false); ++guard) {}
        for (int i = 0; i < kMaxSteps; ++i) pattern[i].setDefault (0);
        juce::Random rr (5);
        rnd::shuffle (pattern, 16, rr);
        Engine e4 (params, pattern, bank); e4.allowMutate = false; e4.prepare (hostSr, 512);
        const double b2 = 120.0;
        const int stepS = (int) std::lround (0.25 * 60.0 / b2 * hostSr);
        const int tot = stepS * 16;
        juce::AudioBuffer<float> o (2, tot);
        for (int pos = 0; pos < tot; pos += 512)
        {
            const int m = juce::jmin (512, tot - pos);
            e4.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, pos * b2 / 60.0 / hostSr, b2, true);
        }
        bool ok = true; int moved = 0;
        for (int j = 0; j < 16; ++j)
        {
            const int org = pattern[j].origin.load() >= 0 ? pattern[j].origin.load() : j;
            if (org != j) ++moved;
            const float rms = o.getRMSLevel (0, j * stepS + stepS / 4, stepS / 2);
            const float expect = (0.05f + 0.05f * (float) org) / std::sqrt (2.0f);
            if (std::abs (rms - expect) > 0.012f) ok = false;
        }
        CHECK (ok && moved > 8, "shuffled steps play their original chunks (" << moved << " moved)");
    }


    // ---- 11. Poly: a step with slot 0 + layer slot 1 plays both loops (only slot 0 when poly is off)
    {
        auto tone = [&] (double f)
        {
            juce::AudioBuffer<float> b (2, (int) (4 * 60.0 / 120.0 * fileSr));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const float v = 0.3f * (float) std::sin (2 * juce::MathConstants<double>::pi * f * i / fileSr);
                b.setSample (0, i, v); b.setSample (1, i, v);
            }
            return b;
        };
        bank.loadBuffer (0, tone (220.0), fileSr, "a_120bpm");
        bank.loadBuffer (1, tone (330.0), fileSr, "b_120bpm");
        bank.setBpm (120.0);
        for (int guard = 0; guard < 64 && bank.renderPending (false); ++guard) {}
        for (int i = 0; i < kMaxSteps; ++i) { pattern[i].setDefault (0); pattern[i].layers = 0b10; }

        auto level = [&] (const juce::AudioBuffer<float>& o, double f)
        {
            // Goertzel magnitude over 50 ms (wide bin, tolerant of small stretch detune)
            const int a0 = (int) (hostSr * 0.5), n = (int) (hostSr * 0.05);
            const double w = 2 * juce::MathConstants<double>::pi * f / hostSr, c = 2 * std::cos (w);
            double s1 = 0, s2 = 0;
            for (int i = 0; i < n; ++i) { const double s0 = o.getSample (0, a0 + i) + c * s1 - s2; s2 = s1; s1 = s0; }
            return std::sqrt (s1 * s1 + s2 * s2 - c * s1 * s2) / (n / 2.0);
        };
        auto run = [&] (bool poly)
        {
            proc.apvts.getParameter ("poly")->setValueNotifyingHost (poly ? 1.0f : 0.0f);
            Engine e5 (params, pattern, bank); e5.allowMutate = false; e5.prepare (hostSr, 512);
            const int tot = (int) (hostSr * 2);
            juce::AudioBuffer<float> o (2, tot);
            for (int pos = 0; pos < tot; pos += 512)
            {
                const int m = juce::jmin (512, tot - pos);
                e5.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, pos * 120.0 / 60.0 / hostSr, 120.0, true);
            }
            return std::make_pair (level (o, 220.0), level (o, 330.0));
        };
        const auto mono = run (false), poly = run (true);
        CHECK (mono.first > 0.2 && mono.second < 0.05, "poly off: only the main loop plays (" << mono.first << ", " << mono.second << ")");
        CHECK (poly.first > 0.2 && poly.second > 0.2, "poly on: both loops play together (" << poly.first << ", " << poly.second << ")");
        proc.apvts.getParameter ("poly")->setValueNotifyingHost (0.0f);
    }


    // ---- 12. Drag-out render: chosen length, auto-mutate evolves a private copy only
    {
        proc.apvts.getParameter ("mutate")->setValueNotifyingHost (proc.apvts.getParameter ("mutate")->convertTo0to1 (1)); // every bar
        proc.apvts.getParameter ("mutateAmt")->setValueNotifyingHost (0.5f);
        juce::Random rr (11);
        rnd::everything (pattern, 16, bank.loadedMask(), rr);
        Pattern before; before.copyFrom (pattern);
        int mutations = -1;
        auto out = Engine::renderOffline (params, pattern, bank, hostSr, 120.0, 16.0, true, &mutations);   // 4 bars
        CHECK (out.getNumSamples() == (int) std::lround (16.0 * 60.0 / 120.0 * hostSr), "render is exactly 4 bars long (" << out.getNumSamples() << ")");
        CHECK (mutations == 3, "auto-mutate fired at bars 2, 3 and 4 of the render (" << mutations << ")");
        bool same = true;
        for (int i = 0; i < kMaxSteps; ++i)
            if (pattern[i].slot.load() != before[i].slot.load() || pattern[i].offset.load() != before[i].offset.load()
                || pattern[i].origin.load() != before[i].origin.load()) same = false;
        CHECK (same, "live pattern untouched by rendering");
        CHECK (out.getMagnitude (0, out.getNumSamples()) > 0.01f && std::isfinite (out.getRMSLevel (0, 0, out.getNumSamples())), "render has audio");
        int m2 = -1;
        Engine::renderOffline (params, pattern, bank, hostSr, 120.0, 16.0, false, &m2);
        CHECK (m2 == 0, "no mutation when not requested");
        proc.apvts.getParameter ("mutate")->setValueNotifyingHost (0.0f);
    }


    // ---- 13-15. Step-locked slices, offsets, MIDI pads
    {
        proc.apvts.getParameter ("chaos")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("swing")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("mutate")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("pitchMode")->setValueNotifyingHost (0.0f);
        proc.apvts.getParameter ("length")->setValueNotifyingHost (proc.apvts.getParameter ("length")->convertTo0to1 (16));
        // 8-beat loop made of 32 sixteenth-note chunks, each a different loudness
        juce::AudioBuffer<float> lp (2, (int) (8 * 60.0 / 120.0 * fileSr));
        const int chunk = lp.getNumSamples() / 32;
        auto amp = [] (int c) { return 0.02f + 0.02f * (float) c; };
        for (int i = 0; i < lp.getNumSamples(); ++i)
        {
            const float v = amp (juce::jmin (31, i / chunk)) * (float) std::sin (2 * juce::MathConstants<double>::pi * 300.0 * i / fileSr);
            lp.setSample (0, i, v); lp.setSample (1, i, v);
        }
        bank.loadBuffer (0, lp, fileSr, "chunks32_120bpm");
        bank.setBpm (120.0);
        for (int guard = 0; guard < 64 && bank.renderPending (false); ++guard) {}
        const int stepS = (int) std::lround (0.25 * 60.0 / 120.0 * hostSr);
        auto stepLevel = [&] (const juce::AudioBuffer<float>& o, int j) { return o.getRMSLevel (0, j * stepS + stepS / 4, stepS / 2) * std::sqrt (2.0f); };

        // 13. 16-step pattern over an 8-beat loop: the 2nd pass restarts at slice 1
        for (int i = 0; i < kMaxSteps; ++i) pattern[i].setDefault (0);
        Engine e6 (params, pattern, bank); e6.allowMutate = false; e6.prepare (hostSr, 512);
        juce::AudioBuffer<float> o (2, stepS * 32);
        for (int pos = 0; pos < o.getNumSamples(); pos += 512)
        {
            const int m = juce::jmin (512, o.getNumSamples() - pos);
            e6.process (o.getWritePointer (0, pos), o.getWritePointer (1, pos), m, pos * 120.0 / 60.0 / hostSr, 120.0, true);
        }
        bool restart = true;
        for (int j = 0; j < 16; ++j)
            if (std::abs (stepLevel (o, 16 + j) - amp (j)) > 0.012f) restart = false;
        CHECK (restart, "pattern restart = loop restart: pass 2 step 1 plays slice 1 again");

        // 14. Offsets: step 5 with offset -2 plays slice 3; step 9 with +4 plays slice 13
        pattern[4].offset = -2; pattern[8].offset = 4;
        Engine e7 (params, pattern, bank); e7.allowMutate = false; e7.prepare (hostSr, 512);
        juce::AudioBuffer<float> o2 (2, stepS * 16);
        for (int pos = 0; pos < o2.getNumSamples(); pos += 512)
        {
            const int m = juce::jmin (512, o2.getNumSamples() - pos);
            e7.process (o2.getWritePointer (0, pos), o2.getWritePointer (1, pos), m, pos * 120.0 / 60.0 / hostSr, 120.0, true);
        }
        CHECK (std::abs (stepLevel (o2, 4) - amp (2)) < 0.012f && std::abs (stepLevel (o2, 8) - amp (12)) < 0.012f,
               "offset -2 / +4 play slices 3 / 13 (" << stepLevel (o2, 4) << ", " << stepLevel (o2, 8) << ")");

        // 15. MIDI pads with the sequencer stopped: hit step 6 (offset 0) at full and half velocity
        pattern[4].offset = 0; pattern[8].offset = 0;
        Engine e8 (params, pattern, bank); e8.prepare (hostSr, 512);
        juce::AudioBuffer<float> o3 (2, stepS * 4); o3.clear();
        e8.process (o3.getWritePointer (0), o3.getWritePointer (1), 256, 0.0, 120.0, false);   // fills the slot cache
        o3.clear();
        e8.triggerStep (5, 1.0f);
        e8.process (o3.getWritePointer (0), o3.getWritePointer (1), stepS * 2, 0.0, 120.0, false);
        e8.triggerStep (5, 0.5f);
        e8.process (o3.getWritePointer (0, stepS * 2), o3.getWritePointer (1, stepS * 2), stepS * 2, 0.0, 120.0, false);
        const float hit = stepLevel (o3, 0), after = o3.getRMSLevel (0, stepS + stepS / 4, stepS / 2), soft = stepLevel (o3, 2);
        CHECK (std::abs (hit - amp (5)) < 0.012f, "pad C2+5 plays step 6's slice (" << hit << " vs " << amp (5) << ")");
        CHECK (after < 0.002f, "pad is a one-shot of one step (" << after << ")");
        CHECK (std::abs (soft - amp (5) * 0.5f) < 0.01f, "velocity scales the hit (" << soft << ")");
        CHECK ((e8.uiPadHits.load() & (1u << 5)) != 0, "UI gets the pad flash");
    }


    // ---- 16. Loop generator: every style x type
    {
        bool lenOk = true, finite = true, notSilent = true, noClip = true, deterministic = true, varied = true;
        juce::String detail;
        auto t0g = juce::Time::getMillisecondCounterHiRes();
        for (int st = 0; st < gen::numStyles; ++st)
            for (int ty = 0; ty < gen::numTypes; ++ty)
                for (int bars : { 1, 4 })
                {
                    gen::Settings g; g.style = st; g.type = ty; g.bars = bars; g.key = 9; g.scale = 0;
                    g.seed = 1234u + (juce::uint32) (st * 10 + ty); g.bpm = st == gen::jungle ? 170.0 : 127.0; g.sampleRate = 48000.0;
                    auto a = gen::generate (g);
                    const int expect = (int) std::lround (bars * 4 * 60.0 / g.bpm * 48000.0);
                    if (a.getNumSamples() != expect) { lenOk = false; detail << "len " << st << "/" << ty << " "; }
                    const float pk = a.getMagnitude (0, a.getNumSamples());
                    const float rms = a.getRMSLevel (0, 0, a.getNumSamples());
                    if (! std::isfinite (pk) || ! std::isfinite (rms)) finite = false;
                    if (rms < 0.02f) { notSilent = false; detail << "quiet " << st << "/" << ty << " (" << rms << ") "; }
                    if (pk > 0.9f) noClip = false;
                    auto b = gen::generate (g);
                    for (int i = 0; i < a.getNumSamples(); i += 97) if (a.getSample (0, i) != b.getSample (0, i)) { deterministic = false; break; }
                    g.seed += 999;
                    auto c2 = gen::generate (g);
                    double diff = 0; for (int i = 0; i < juce::jmin (a.getNumSamples(), c2.getNumSamples()); i += 31) diff += std::abs (a.getSample (0, i) - c2.getSample (0, i));
                    if (diff < 1.0) { varied = false; detail << "same " << st << "/" << ty << " "; }
                    if (bars == 4 && g.seed == 1234u + 999u + (juce::uint32) (st * 10 + ty))
                        writeWav (a, 48000.0, "/home/claude/gen/" + gen::makeName (g).replace (" ", "_") + ".wav");
                }
        std::cout << "      generated 80 loops in " << (juce::Time::getMillisecondCounterHiRes() - t0g) << " ms " << detail << "\n";
        CHECK (lenOk, "generated loops are exactly N bars long");
        CHECK (finite && notSilent, "generated loops have audio, no NaN");
        CHECK (noClip, "generated loops peak below -1 dBFS");
        CHECK (deterministic, "same seed => identical loop (recipe can be saved)");
        CHECK (varied, "new seed => different loop");
        gen::Settings g; g.style = gen::jungle; g.type = gen::drums; g.bpm = 170.0;
        CHECK (gen::makeName (g) == "Jungle Drums 170bpm", "name carries the tempo tag");
    }


    // ---- 18. Mutate scrambles every lane independently
    {
        juce::Random rr (2024);
        for (int i = 0; i < kMaxSteps; ++i)
        {
            pattern[i].setDefault (i % 4);
            pattern[i].ratchet = (i % 4 == 0) ? 4 : 1;      // ratchets tied to slot 0 steps
            pattern[i].pitch = (i % 4 == 1) ? 7 : 0;        // pitches tied to slot 1 steps
            pattern[i].fxMask = (i % 4 == 2) ? 0b11 : 0;    // fx tied to slot 2 steps
        }
        auto lane = [&] (auto get) { std::vector<int> v; for (int i = 0; i < 16; ++i) v.push_back (get (pattern[i])); return v; };
        const auto r0 = lane ([] (const Step& s) { return s.ratchet.load(); });
        const auto p0 = lane ([] (const Step& s) { return s.pitch.load(); });
        const auto s0 = lane ([] (const Step& s) { return s.slot.load(); });
        const auto f0 = lane ([] (const Step& s) { return s.fxMask.load() & 1; });
        rnd::mutate (pattern, 16, 0b1111, rr, 1.0f);
        auto sorted = [] (std::vector<int> v) { std::sort (v.begin(), v.end()); return v; };
        const auto r1 = lane ([] (const Step& s) { return s.ratchet.load(); });
        const auto p1 = lane ([] (const Step& s) { return s.pitch.load(); });
        const auto s1 = lane ([] (const Step& s) { return s.slot.load(); });
        const auto f1 = lane ([] (const Step& s) { return s.fxMask.load() & 1; });
        CHECK (sorted (r0) == sorted (r1) && sorted (p0) == sorted (p1) && sorted (s0) == sorted (s1) && sorted (f0) == sorted (f1),
               "mutate keeps each lane's values (just moves them)");
        int ratchetOnSlot0 = 0, pitchOnSlot1 = 0;
        for (int i = 0; i < 16; ++i) { if (r1[(size_t) i] == 4 && s1[(size_t) i] == 0) ++ratchetOnSlot0; if (p1[(size_t) i] == 7 && s1[(size_t) i] == 1) ++pitchOnSlot1; }
        CHECK (ratchetOnSlot0 < 4 && pitchOnSlot1 < 4, "lanes scrambled independently (ratchets no longer follow their slot: "
               << ratchetOnSlot0 << "/4, pitches " << pitchOnSlot1 << "/4)");
        CHECK (r1 != r0 && p1 != p0, "every lane actually moved");
        // low amount = gentle
        for (int i = 0; i < kMaxSteps; ++i) pattern[i].ratchet = (i % 4 == 0) ? 4 : 1;
        const auto g0 = lane ([] (const Step& s) { return s.ratchet.load(); });
        rnd::mutate (pattern, 16, 0b1111, rr, 0.1f);
        int moved = 0; const auto g1 = lane ([] (const Step& s) { return s.ratchet.load(); });
        for (int i = 0; i < 16; ++i) moved += g0[(size_t) i] != g1[(size_t) i];
        CHECK (moved <= 6, "low Amount only nudges a few values (" << moved << " changed)");
    }


    // ---- 19. Pitch lane scale lock
    {
        CHECK (quantizePitch (1, 0) == 1, "chromatic leaves pitches alone");
        CHECK (quantizePitch (1, 1) == 0 && quantizePitch (6, 1) == 5 && quantizePitch (-1, 1) == -1 && quantizePitch (12, 1) == 12,
               "major: +1 -> 0, +6 -> +5, -1 stays (B below), +12 stays");
        CHECK (quantizePitch (4, 2) == 3 && quantizePitch (11, 2) == 10 && quantizePitch (-6, 2) == -5,
               "minor: +4 -> +3, +11 -> +10, -6 -> -5");
        CHECK (quantizePitch (2, 9) == 3 || quantizePitch (2, 9) == 0, "minor pentatonic snaps +2 to a scale note");
        bool allIn = true;
        for (int sc = 0; sc < 11; ++sc)
            for (int v = -12; v <= 12; ++v)
            {
                const int q = quantizePitch (v, sc);
                if (q < -12 || q > 12 || quantizePitch (q, sc) != q) allIn = false;
            }
        CHECK (allIn, "every scale: snapped values stay in range and are stable");
        // The stretch renderer prepares the SNAPPED pitch, not the raw one
        proc.apvts.getParameter ("pitchMode")->setValueNotifyingHost (0.0f);
        auto* sc = proc.apvts.getParameter ("pitchScale"); sc->setValueNotifyingHost (sc->convertTo0to1 (2.0f));   // minor
        bank.setPattern (&pattern);
        for (int i = 0; i < kMaxSteps; ++i) { pattern[i].setDefault (0); pattern[i].pitch = 4; }
        for (int guard = 0; guard < 64 && bank.renderPending (false); ++guard) {}
        CHECK (bank.get (0)->variants[(size_t) (3 + kMaxStepPitch)] != nullptr && bank.get (0)->variants[(size_t) (4 + kMaxStepPitch)] == nullptr,
               "renderer prepares +3 (snapped), not +4 (raw)");
        sc->setValueNotifyingHost (0.0f);
    }

    std::cout << (failures == 0 ? "ALL TESTS PASSED\n" : "SOME TESTS FAILED\n");
    return failures == 0 ? 0 : 1;
}
