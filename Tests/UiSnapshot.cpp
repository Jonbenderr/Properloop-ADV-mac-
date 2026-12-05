// Renders the editor with some loops loaded and the sequencer running, saves a PNG.
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

static juce::AudioBuffer<float> loop (double sr, double bpm, int beats, int seed)
{
    const int n = (int) std::lround (beats * 60.0 / bpm * sr);
    juce::AudioBuffer<float> b (2, n); b.clear();
    juce::Random r (seed);
    const double spb = 60.0 / bpm * sr / 2;
    for (int k = 0; k < beats * 2; ++k)
        for (int i = 0; i < (int) (0.12 * sr) && (int) (k * spb) + i < n; ++i)
        {
            const float env = (float) std::exp (-i / sr * (k % 2 ? 40 : 12)) * (0.4f + 0.6f * r.nextFloat());
            const float v = (r.nextFloat() * 2 - 1) * env * 0.7f;
            b.addSample (0, (int) (k * spb) + i, v); b.addSample (1, (int) (k * spb) + i, v);
        }
    return b;
}

struct App : juce::JUCEApplication
{
    const juce::String getApplicationName() override { return "UiSnapshot"; }
    const juce::String getApplicationVersion() override { return "1"; }
    void initialise (const juce::String&) override
    {
        proc = std::make_unique<ProperLoopProcessor>();
        proc->setPlayConfigDetails (0, 2, 48000, 512);
        proc->prepareToPlay (48000, 512);
        proc->bank.setBpm (120.0);
        {
            auto setC = [this] (const char* id, int idx) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 ((float) idx)); };
            const int combos[5][2] { { 2, 0 }, { 0, 0 }, { 2, 1 }, { 2, 2 }, { 1, 3 } };   // style, type
            for (int i = 0; i < 5; ++i) { setC ("genStyle", combos[i][0]); setC ("genType", combos[i][1]); proc->generateIntoSlot (i); }
        }
        if (std::getenv ("PL_GENTEST"))
        {
            juce::MemoryBlock mb; proc->getStateInformation (mb);
            ProperLoopProcessor p2; p2.setPlayConfigDetails (0, 2, 48000, 512); p2.prepareToPlay (48000, 512);
            p2.setStateInformation (mb.getData(), (int) mb.getSize());
            bool same = true;
            for (int i = 0; i < 5; ++i)
            {
                auto* a = proc->bank.get (i); auto* b = p2.bank.get (i);
                if (a == nullptr || b == nullptr || a->src->buffer.getNumSamples() != b->src->buffer.getNumSamples()) { same = false; continue; }
                for (int k = 0; k < a->src->buffer.getNumSamples(); k += 13)
                    if (a->src->buffer.getSample (0, k) != b->src->buffer.getSample (0, k)) { same = false; break; }
                std::cout << "      slot " << i + 1 << ": " << a->src->name << "  beats " << a->src->detectedBeats << "\n";
            }
            std::cout << (same ? "ok" : "FAIL") << ": generated loops rebuild identically from the saved set\n";
            quit(); return;
        }
        juce::Random r (7);
        pl::rnd::everything (proc->pattern, 16, proc->bank.loadedMask(), r, true);
        proc->apvts.getParameter ("poly")->setValueNotifyingHost (1.0f);
        { auto* ps = proc->apvts.getParameter ("pitchScale"); ps->setValueNotifyingHost (ps->convertTo0to1 (2.0f)); }
        proc->storeScene (0); proc->storeScene (1); proc->storeScene (2);
        proc->apvts.getParameter ("run")->setValueNotifyingHost (1.0f);
        proc->apvts.getParameter ("chaos")->setValueNotifyingHost (0.2f);
        proc->apvts.getParameter (pl::id::fxOn (5))->setValueNotifyingHost (1.0f);
        // run some audio so the playhead / live highlights are populated
        juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer midi;
        for (int i = 0; i < 300; ++i) proc->processBlock (buf, midi);
        if (std::getenv ("PL_AUDITION")) { proc->auditionSlot = 1; for (int i = 0; i < 37; ++i) proc->processBlock (buf, midi); }

        if (std::getenv ("PL_SCENETEST"))
        {
            auto setP = [this] (const char* id, float plain) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (plain)); };
            auto getP = [this] (const char* id) { return proc->apvts.getRawParameterValue (id)->load(); };
            setP ("mutate", 3); setP ("mutateAmt", 0.8f); setP ("division", 3); setP ("length", 12); setP ("swing", 0.6f); proc->storeScene (4);
            setP ("mutate", 1); setP ("mutateAmt", 0.1f); setP ("division", 1); setP ("length", 24); setP ("swing", 0.0f); proc->storeScene (5);
            proc->recallScene (4);
            const bool a = (int) getP ("mutate") == 3 && std::abs (getP ("mutateAmt") - 0.8f) < 1e-3f;
            const bool g = (int) getP ("division") == 3 && (int) getP ("length") == 12 && std::abs (getP ("swing") - 0.6f) < 1e-3f;
            proc->recallScene (5);
            const bool b = (int) getP ("mutate") == 1 && std::abs (getP ("mutateAmt") - 0.1f) < 1e-3f;
            juce::MemoryBlock mb; proc->getStateInformation (mb);
            ProperLoopProcessor p2; p2.setStateInformation (mb.getData(), (int) mb.getSize());
            p2.recallScene (4);
            const bool c = (int) p2.apvts.getRawParameterValue ("mutate")->load() == 3
                        && (int) p2.apvts.getRawParameterValue ("length")->load() == 12
                        && (int) p2.apvts.getRawParameterValue ("division")->load() == 3
                        && std::abs (p2.apvts.getRawParameterValue ("mutateAmt")->load() - 0.8f) < 1e-3f;
            // MIDI recall (C1 + 5 = scene 6)
            setP ("mutate", 0);
            juce::AudioBuffer<float> b2 (2, 512); juce::MidiBuffer mid; mid.addEvent (juce::MidiMessage::noteOn (1, 36 + 5, 1.0f), 10);
            proc->processBlock (b2, mid);
            const bool d = (int) getP ("mutate") == 1 && (int) getP ("length") == 24 && (int) getP ("division") == 1 && getP ("swing") < 1e-3f;
            std::cout << (g ? "ok" : "FAIL") << ": recall scene 5 restores step 1/32, length 12, swing 0.6\n"
                      << (a ? "ok" : "FAIL") << ": recall scene 5 restores 4 bars / 0.8\n"
                      << (b ? "ok" : "FAIL") << ": recall scene 6 restores 1 bar / 0.1\n"
                      << (c ? "ok" : "FAIL") << ": scene mutate settings survive save/load\n"
                      << (d ? "ok" : "FAIL") << ": MIDI scene recall restores mutate settings\n";
            quit(); return;
        }
        editor.reset (proc->createEditor());
        editor->setSize (MainPanel::W, MainPanel::H);
        juce::Timer::callAfterDelay (1200, [this]
        {
            {
                ui::Look lk;
                ui::GeneratorPanel gp (*proc, 2);
                gp.setLookAndFeel (&lk);
                juce::Image im (juce::Image::ARGB, gp.getWidth(), gp.getHeight(), true);
                { juce::Graphics g (im); g.fillAll (ui::col::panel2); gp.paintEntireComponent (g, true); }
                juce::File pf (juce::File::getCurrentWorkingDirectory().getChildFile ("gen_panel.png"));
                pf.deleteFile(); juce::FileOutputStream ps (pf); juce::PNGImageFormat().writeImageToStream (im, ps);
                gp.setLookAndFeel (nullptr);
            }
            auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
            juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile ("properloop_ui.png"));
            out.deleteFile();
            juce::FileOutputStream os (out);
            juce::PNGImageFormat().writeImageToStream (img, os);
            os.flush();
            quit();
        });
    }
    void shutdown() override { editor.reset(); proc.reset(); }
    std::unique_ptr<ProperLoopProcessor> proc;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
};
START_JUCE_APPLICATION (App)
