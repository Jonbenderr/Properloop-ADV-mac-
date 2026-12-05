#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include <deque>

namespace ui
{
namespace col
{
    // Greyscale theme
    const juce::Colour bg      { 0xff0d0d0d };
    const juce::Colour panel   { 0xff171717 };
    const juce::Colour panel2  { 0xff212121 };
    const juce::Colour cell    { 0xff2b2b2b };
    const juce::Colour text    { 0xffe8e8e8 };
    const juce::Colour dim     { 0xff7d7d7d };
    const juce::Colour accent  { 0xffefefef };
    const juce::Colour lane    { 0xffcfcfcf };

    inline juce::Colour slot (int i)
    {
        static const juce::uint32 c[] { 0xffeeeeee, 0xffdddddd, 0xffcccccc, 0xffbbbbbb,
                                        0xffaaaaaa, 0xff9e9e9e, 0xff949494, 0xff8a8a8a };
        return juce::Colour (c[(size_t) juce::jlimit (0, 7, i)]);
    }
    inline juce::Colour fx (int i)
    {
        static const juce::uint32 c[] { 0xffe6e6e6, 0xffd2d2d2, 0xffbebebe, 0xffaaaaaa, 0xff989898, 0xff878787 };
        return juce::Colour (c[(size_t) juce::jlimit (0, 5, i)]);
    }
}

inline juce::Font font (float h, bool bold = false)
{
   #if JUCE_MAJOR_VERSION >= 8
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
   #else
    return juce::Font (h, bold ? juce::Font::bold : juce::Font::plain);
   #endif
}

inline float textWidth (const juce::Font& f, const juce::String& s)
{
   #if JUCE_MAJOR_VERSION >= 8
    return juce::GlyphArrangement::getStringWidth (f, s);
   #else
    return f.getStringWidthFloat (s);
   #endif
}

class Look : public juce::LookAndFeel_V4
{
public:
    Look();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return font (12.0f); }
    juce::Font getPopupMenuFont() override { return font (13.0f); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
};

/** Rotary knob with a caption, attached to a parameter. */
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& caption,
          juce::Colour c = col::accent);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::Slider slider;
private:
    juce::String caption;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

/** Combo box with a caption, attached to a choice parameter. */
class Choice : public juce::Component
{
public:
    Choice (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& caption);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::ComboBox box;
private:
    juce::String caption;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> att;
};

/** Small die-shaped randomise button. */
class DiceButton : public juce::Button
{
public:
    explicit DiceButton (juce::Colour c = col::accent) : juce::Button ("rnd"), colour (c) { setTooltip ("Randomise"); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
    juce::Colour colour;
};

/** Play / stop toggle for auditioning a slot. */
class PlayButton : public juce::Button
{
public:
    explicit PlayButton (juce::Colour c) : juce::Button ("play"), colour (c) { setTooltip ("Audition this loop on its own, in time (toggle)"); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
    juce::Colour colour;
    bool playing = false;
};

/** Pop-up panel: pick style/type/bars/key/scale and generate a loop into a slot. */
class GeneratorPanel : public juce::Component
{
public:
    GeneratorPanel (ProperLoopProcessor&, int slot);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    ProperLoopProcessor& proc;
    int slot;
    Choice style, type, bars, key, scale;
    juce::TextButton generate { "GENERATE" };
};

//==============================================================================
class SlotComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      public juce::SettableTooltipClient
{
public:
    SlotComponent (ProperLoopProcessor&, int index, std::function<void (int, const juce::StringArray&)> onFiles);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragHover = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> waveArea() const;
    ProperLoopProcessor& proc;
    int index;
    std::function<void (int, const juce::StringArray&)> onFiles;
    Choice mode, beats;
    Knob vol, pitch, pan;
    juce::TextButton clearBtn { "x" }, genBtn { "GEN" };
    PlayButton playBtn;
    void openGenerator();
    bool dragHover = false;
    int lastVersion = -1;
    bool lastRendering = false, lastPlaying = false, lastAudition = false;
    float lastPos = -2.0f;
    std::unique_ptr<juce::FileChooser> chooser;
};

//==============================================================================
/** Multi-row toggle grid (used for the slot sequencer and the FX matrix). */
class StepGrid : public juce::Component
{
public:
    int numRows = 1;
    int labelW = 110;
    std::function<juce::String (int)> rowName;
    std::function<juce::Colour (int)> rowColour;
    std::function<bool (int, int)> isOn;
    std::function<void (int, int, bool)> set;
    std::function<bool (int, int)> isLive;          // highlight what actually plays now
    std::function<bool (int, int)> isGhost;         // faint outline (e.g. poly layers while poly is off)
    std::function<bool (int)> rowLatched;           // optional "ALL" latch per row
    std::function<void (int)> toggleLatch;
    std::function<int()> getLength, getPlayStep;
    std::function<bool (int)> isFlash;              // step just hit by a MIDI pad
    /** Optional custom drawing inside an "on" cell (e.g. the waveform of what that step plays). */
    std::function<void (juce::Graphics&, juce::Rectangle<float>, int row, int step, bool inside)> cellPainter;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    bool hit (juce::Point<int>, int& row, int& step) const;
    float cellW() const { return (float) (getWidth() - labelW) / (float) pl::kMaxSteps; }
    bool paintValue = true;
    int lastRow = -1, lastStep = -1;
};

/** One per-step value lane (slice, reverse, ratchet, probability, gate, gain). */
class StepLane : public juce::Component
{
public:
    juce::String name;
    juce::Colour colour = col::accent;
    int labelW = 110;
    int quantize = 0;          // 0 = continuous, otherwise number of levels
    bool toggle = false;
    bool bipolar = false;      // bars grow from the middle (e.g. pitch)
    std::function<float (int)> get;            // 0..1
    std::function<void (int, float)> setValue; // 0..1
    std::function<juce::String (int)> text;
    std::function<void (int)> resetStep;
    std::function<int()> getLength, getPlayStep;
    std::function<bool (int)> isFlash;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    int stepAt (int x) const;
    float valueAt (int y) const;
    float cellW() const { return (float) (getWidth() - labelW) / (float) pl::kMaxSteps; }
    float paintValue = 1.0f;
};

/** Drag this into your DAW to get the current sequence as audio. */
class DragPad : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit DragPad (ProperLoopProcessor& p);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    ProperLoopProcessor& proc;
    juce::ComboBox length;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> lengthAtt;
    bool dragging = false, busy = false;
    juce::String status;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace ui

//==============================================================================
class MainPanel : public juce::Component, private juce::Timer
{
public:
    explicit MainPanel (ProperLoopProcessor&);
    ~MainPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int W = 1240, H = 929;

private:
    void timerCallback() override;
    void pushUndo();
    void undo();
    void withUndo (std::function<void()> fn) { pushUndo(); fn(); repaintSequencer(); }
    void repaintSequencer();
    void loadFiles (int startSlot, const juce::StringArray& files);
    void randomiseFxParams();
    void randomisePitches();
    void setParam (const juce::String& id, float plainValue);

    ProperLoopProcessor& proc;
    juce::Random rng;
    std::deque<std::unique_ptr<pl::Pattern>> undoStack;

    // header
    juce::TextButton runBtn { "RUN" }, clickBtn { "CLICK" }, polyBtn { "POLY" }, seqBtn { "SEQ" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> runAtt, clickAtt, polyAtt, seqAtt;
    void drawStepWave (juce::Graphics&, juce::Rectangle<float>, int slot, int step, bool inside);
    juce::uint32 flashUntil[pl::kMaxSteps] {};
    bool flashing (int step) const { return juce::Time::getMillisecondCounter() < flashUntil[step]; }
    bool anyFlash = false;
    bool isPoly() const { return proc.params.poly->load() > 0.5f; }
    bool lastPoly = false;
    void initialise();
    ui::Knob intBpm, length, swing, chaos, mutateAmt, master;
    ui::Choice division, mutate, pitchMode, pitchScale;
    ui::DragPad dragPad;

    // slots
    juce::OwnedArray<ui::SlotComponent> slots;

    // sequencer
    ui::StepGrid slotGrid, fxGrid;
    ui::StepLane offsetLane, pitchLane, revLane, ratchetLane, probLane, gateLane, gainLane;
    juce::OwnedArray<ui::DiceButton> dice;
    juce::OwnedArray<ui::DiceButton> fxDice;

    // fx params
    juce::OwnedArray<ui::Knob> fxKnobs;
    juce::OwnedArray<ui::Choice> fxChoices;
    juce::Rectangle<int> fxGroupBounds[pl::kNumFx];

    // bottom bar
    juce::OwnedArray<juce::TextButton> actions;
    juce::OwnedArray<juce::TextButton> sceneBtns;

    juce::TooltipWindow tooltips { this, 600 };
    int lastMutateCounter = 0, lastStep = -2, lastScene = -2;
};

class ProperLoopEditor : public juce::AudioProcessorEditor
{
public:
    explicit ProperLoopEditor (ProperLoopProcessor&);
    ~ProperLoopEditor() override;
    void resized() override;
    void paint (juce::Graphics& g) override { g.fillAll (ui::col::bg); }

private:
    ui::Look look;
    MainPanel panel;
};
