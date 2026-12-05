#include "PluginEditor.h"

using namespace ui;
using pl::kMaxSteps;
using pl::kNumFx;
using pl::kNumSlots;

//==============================================================================
// Look and feel
//==============================================================================
Look::Look()
{
    setColour (juce::ResizableWindow::backgroundColourId, col::bg);
    setColour (juce::Slider::rotarySliderFillColourId, col::accent);
    setColour (juce::Slider::rotarySliderOutlineColourId, col::cell);
    setColour (juce::ComboBox::backgroundColourId, col::cell);
    setColour (juce::ComboBox::textColourId, col::text);
    setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::arrowColourId, col::dim);
    setColour (juce::PopupMenu::backgroundColourId, col::panel2);
    setColour (juce::PopupMenu::textColourId, col::text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accent);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
    setColour (juce::TextButton::buttonColourId, col::panel2);
    setColour (juce::TextButton::buttonOnColourId, col::accent);
    setColour (juce::TextButton::textColourOffId, col::text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setColour (juce::TooltipWindow::backgroundColourId, col::panel2);
    setColour (juce::TooltipWindow::textColourId, col::text);
    setColour (juce::TooltipWindow::outlineColourId, col::cell);
    setColour (juce::BubbleComponent::backgroundColourId, col::panel2);
    setColour (juce::BubbleComponent::outlineColourId, col::cell);
    setColour (juce::Label::textColourId, col::text);
}

void Look::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                             float start, float end, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (3.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float lw = juce::jmax (2.5f, radius * 0.16f);
    const float arcR = radius - lw * 0.5f;

    juce::Path bgArc;
    bgArc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, end, true);
    g.setColour (col::cell);
    g.strokePath (bgArc, juce::PathStrokeType (lw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const bool bipolar = (bool) s.getProperties().getWithDefault ("bipolar", false);
    const float from = bipolar ? (start + end) * 0.5f : start;
    juce::Path valArc;
    valArc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId));
    g.strokePath (valArc, juce::PathStrokeType (lw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (col::panel2.brighter (0.15f));
    g.fillEllipse (juce::Rectangle<float> (radius * 1.1f, radius * 1.1f).withCentre (c));
    juce::Path tick;
    tick.addRoundedRectangle (-lw * 0.35f, -radius * 0.52f, lw * 0.7f, radius * 0.32f, lw * 0.3f);
    g.setColour (col::text);
    g.fillPath (tick, juce::AffineTransform::rotation (angle).translated (c.x, c.y));
}

void Look::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId)
                                : b.findColour (juce::TextButton::buttonColourId);
    if (down) c = c.brighter (0.2f);
    else if (over) c = c.brighter (0.08f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 4.0f);
}

void Look::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (font (11.5f, true));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (3, 0), juce::Justification::centred, 1);
}

void Look::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (0.0f, 0.0f, (float) w, (float) h, 4.0f);
    juce::Path p;
    const float ax = (float) w - 11.0f, ay = (float) h * 0.5f;
    p.addTriangle (ax - 3.5f, ay - 2.0f, ax + 3.5f, ay - 2.0f, ax, ay + 2.5f);
    g.setColour (col::dim);
    g.fillPath (p);
}

void Look::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (4, 0, box.getWidth() - 18, box.getHeight());
    label.setFont (getComboBoxFont (box));
    label.setJustificationType (juce::Justification::centredLeft);
}

//==============================================================================
// Knob / Choice / Dice
//==============================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& cap, juce::Colour c)
    : caption (cap)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setColour (juce::Slider::rotarySliderFillColourId, c);
    slider.setPopupDisplayEnabled (true, false, nullptr);
    addAndMakeVisible (slider);
    att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, paramId, slider);
    if (auto* p = s.getParameter (paramId))
    {
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
        slider.setTooltip (p->getName (64));
    }
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromBottom (13);
    const int s = juce::jmin (r.getWidth(), r.getHeight());
    slider.setBounds (r.withSizeKeepingCentre (s, s));
}

void Knob::paint (juce::Graphics& g)
{
    g.setColour (col::dim);
    g.setFont (font (10.5f));
    g.drawFittedText (caption, getLocalBounds().removeFromBottom (13), juce::Justification::centred, 1);
}

Choice::Choice (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& cap)
    : caption (cap)
{
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (s.getParameter (paramId)))
    {
        box.addItemList (p->choices, 1);
        box.setTooltip (p->getName (64));
    }
    addAndMakeVisible (box);
    att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (s, paramId, box);
}

void Choice::resized()
{
    auto r = getLocalBounds();
    if (caption.isNotEmpty()) r.removeFromBottom (13);
    box.setBounds (r.withSizeKeepingCentre (r.getWidth(), juce::jmin (22, r.getHeight())));
}

void Choice::paint (juce::Graphics& g)
{
    if (caption.isEmpty()) return;
    g.setColour (col::dim);
    g.setFont (font (10.5f));
    g.drawFittedText (caption, getLocalBounds().removeFromBottom (13), juce::Justification::centred, 1);
}

void DiceButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    const float s = juce::jmin (r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre (s, s);
    auto c = colour;
    if (down) c = c.brighter (0.3f); else if (! over) c = c.withMultipliedAlpha (0.75f);
    g.setColour (c);
    g.fillRoundedRectangle (r, s * 0.22f);
    g.setColour (col::bg);
    const float d = s * 0.16f;
    auto dot = [&] (float fx, float fy) { g.fillEllipse (r.getX() + r.getWidth() * fx - d * 0.5f, r.getY() + r.getHeight() * fy - d * 0.5f, d, d); };
    dot (0.27f, 0.27f); dot (0.73f, 0.27f); dot (0.5f, 0.5f); dot (0.27f, 0.73f); dot (0.73f, 0.73f);
}

void PlayButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (playing ? colour : (over ? col::cell.brighter (0.15f) : col::cell));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (playing ? juce::Colours::black : (down ? colour : col::text));
    auto c = r.getCentre();
    if (playing)
        g.fillRect (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
    else
    {
        juce::Path p;
        p.addTriangle (c.x - 3.0f, c.y - 4.5f, c.x - 3.0f, c.y + 4.5f, c.x + 4.5f, c.y);
        g.fillPath (p);
    }
}

//==============================================================================
// Generator panel
//==============================================================================
GeneratorPanel::GeneratorPanel (ProperLoopProcessor& p, int s)
    : proc (p), slot (s),
      style (p.apvts, "genStyle", "STYLE"), type (p.apvts, "genType", "TYPE"), bars (p.apvts, "genBars", "LENGTH"),
      key (p.apvts, "genKey", "KEY"), scale (p.apvts, "genScale", "SCALE")
{
    for (auto* c : std::initializer_list<juce::Component*> { &style, &type, &bars, &key, &scale, &generate })
        addAndMakeVisible (c);
    generate.setToggleState (true, juce::dontSendNotification);   // accent colour
    generate.setTooltip ("Make a new loop (each press is different). Shift+click GEN on a slot does this directly.");
    generate.onClick = [this] { proc.generateIntoSlot (slot); };
    setSize (330, 176);
}

void GeneratorPanel::paint (juce::Graphics& g)
{
    g.setColour (col::text);
    g.setFont (font (13.0f, true));
    g.drawText ("Generate loop into slot " + juce::String (slot + 1), 12, 6, getWidth() - 24, 20, juce::Justification::centredLeft);
    g.setColour (col::dim);
    g.setFont (font (10.5f));
    g.drawText ("Synced to the current tempo. Each press = a new loop.", 12, getHeight() - 22, getWidth() - 24, 16, juce::Justification::centredLeft);
}

void GeneratorPanel::resized()
{
    auto r = getLocalBounds().reduced (12, 0);
    r.removeFromTop (30);
    auto row1 = r.removeFromTop (40);
    style.setBounds (row1.removeFromLeft (110)); row1.removeFromLeft (6);
    type.setBounds (row1.removeFromLeft (110)); row1.removeFromLeft (6);
    bars.setBounds (row1);
    r.removeFromTop (8);
    auto row2 = r.removeFromTop (40);
    key.setBounds (row2.removeFromLeft (70)); row2.removeFromLeft (6);
    scale.setBounds (row2.removeFromLeft (100)); row2.removeFromLeft (10);
    generate.setBounds (row2.withSizeKeepingCentre (row2.getWidth(), 28).translated (0, -6));
}

//==============================================================================
// Slot
//==============================================================================
SlotComponent::SlotComponent (ProperLoopProcessor& p, int i, std::function<void (int, const juce::StringArray&)> f)
    : proc (p), index (i), onFiles (std::move (f)),
      mode (p.apvts, pl::id::slot (i, "mode"), {}),
      beats (p.apvts, pl::id::slot (i, "beats"), {}),
      vol (p.apvts, pl::id::slot (i, "vol"), "VOL", col::slot (i)),
      pitch (p.apvts, pl::id::slot (i, "pitch"), "PITCH", col::slot (i)),
      pan (p.apvts, pl::id::slot (i, "pan"), "PAN", col::slot (i)),
      playBtn (col::slot (i))
{
    pitch.slider.getProperties().set ("bipolar", true);
    pan.slider.getProperties().set ("bipolar", true);
    mode.box.setTooltip ("Stretch: keeps pitch, follows tempo.  Repitch: varispeed like a turntable.");
    beats.box.setTooltip ("Loop length in beats (Auto reads 'NNNbpm' from the file name or guesses)");
    for (auto* c : std::initializer_list<juce::Component*> { &mode, &beats, &vol, &pitch, &pan, &clearBtn, &playBtn, &genBtn })
        addAndMakeVisible (c);
    genBtn.setTooltip ("Generate a loop into this slot (Shift+click: instantly, with the last settings)");
    genBtn.onClick = [this]
    {
        if (juce::ModifierKeys::currentModifiers.isShiftDown()) { proc.generateIntoSlot (index); refresh(); }
        else openGenerator();
    };
    playBtn.onClick = [this]
    {
        if (proc.bank.get (index) == nullptr) return;
        proc.auditionSlot = (proc.auditionSlot.load() == index) ? -1 : index;
    };
    clearBtn.setTooltip ("Clear slot");
    clearBtn.onClick = [this] { proc.bank.clearSlot (index); refresh(); };
}

juce::Rectangle<int> SlotComponent::waveArea() const { return { 6, 22, getWidth() - 12, 44 }; }

void SlotComponent::resized()
{
    clearBtn.setBounds (getWidth() - 21, 3, 17, 16);
    playBtn.setBounds (getWidth() - 41, 3, 17, 16);
    genBtn.setBounds (getWidth() - 75, 3, 31, 16);
    auto r = getLocalBounds().reduced (6, 0);
    r.removeFromTop (70);
    auto row = r.removeFromTop (22);
    mode.setBounds (row.removeFromLeft (row.getWidth() / 2 - 2));
    row.removeFromLeft (4);
    beats.setBounds (row);
    r.removeFromTop (4);
    auto kr = r.removeFromTop (58);
    const int w = kr.getWidth() / 3;
    vol.setBounds (kr.removeFromLeft (w));
    pitch.setBounds (kr.removeFromLeft (w));
    pan.setBounds (kr);
}

void SlotComponent::refresh()
{
    const int v = proc.bank.getVersion (index);
    const bool rend = proc.bank.isRendering (index);
    const bool auditioning = proc.auditionSlot.load() == index;
    const bool playing = ! auditioning && ((proc.engine.uiSlotMask.load() | proc.engine.uiPadSlotMask.load()) & (1 << index)) != 0;
    const float pos = auditioning ? proc.engine.uiAuditionPos.load() : proc.engine.uiVoicePos[index].load();
    if (v != lastVersion || rend != lastRendering || playing != lastPlaying || auditioning != lastAudition)
    {
        lastVersion = v; lastRendering = rend; lastPlaying = playing; lastAudition = auditioning;
        const auto* a = proc.bank.get (index);
        const bool loaded = a != nullptr;
        setTooltip (loaded ? a->src->name : juce::String());
        clearBtn.setVisible (loaded);
        playBtn.setVisible (loaded);
        playBtn.playing = auditioning;
        playBtn.repaint();
        repaint();
    }
    if (std::abs (pos - lastPos) > 1.0e-4f)
    {
        lastPos = pos;
        repaint (waveArea());
    }
}

void SlotComponent::paint (juce::Graphics& g)
{
    const auto c = col::slot (index);
    auto r = getLocalBounds().toFloat();
    g.setColour (col::panel);
    g.fillRoundedRectangle (r, 6.0f);
    if (lastPlaying || lastAudition)
    {
        g.setColour (c);
        g.drawRoundedRectangle (r.reduced (1.0f), 6.0f, 2.0f);
    }
    if (dragHover)
    {
        g.setColour (c.withAlpha (0.25f));
        g.fillRoundedRectangle (r, 6.0f);
    }

    const auto* a = proc.bank.get (index);

    // header
    g.setColour (c);
    g.fillEllipse (8.0f, 6.0f, 9.0f, 9.0f);
    g.setColour (col::text);
    g.setFont (font (12.0f, true));
    g.drawText (juce::String (index + 1), 22, 2, 14, 16, juce::Justification::centredLeft);
    g.setFont (font (11.5f));
    g.setColour (a ? col::text : col::dim);
    g.drawText (a ? a->src->name : juce::String ("empty"), 36, 2, getWidth() - 113, 16, juce::Justification::centredLeft, true);

    // waveform
    const auto w = waveArea().toFloat();
    g.setColour (col::bg);
    g.fillRoundedRectangle (w, 4.0f);
    if (a != nullptr)
    {
        const auto& peaks = a->src->peaks;
        const int nb = (int) peaks.size();
        g.setColour (c.withAlpha (0.85f));
        const float mid = w.getCentreY();
        for (int x = 0; x < (int) w.getWidth(); ++x)
        {
            const int b = juce::jlimit (0, nb - 1, (int) ((float) x / w.getWidth() * (float) nb));
            const float hgt = juce::jmax (0.5f, peaks[(size_t) b] * w.getHeight() * 0.48f);
            g.fillRect (w.getX() + (float) x, mid - hgt, 1.0f, hgt * 2.0f);
        }
        const int beatsN = proc.bank.effectiveBeats (index, a);
        g.setColour (col::bg.withAlpha (0.5f));
        for (int bt = 1; bt < beatsN && beatsN <= 32; ++bt)
            g.fillRect (w.getX() + w.getWidth() * (float) bt / (float) beatsN, w.getY(), 1.0f, w.getHeight());

        if (lastPos >= 0.0f)
        {
            const float px = w.getX() + w.getWidth() * lastPos;
            g.setColour (col::bg);
            g.fillRect (px - 2.0f, w.getY(), 4.0f, w.getHeight());
            g.setColour (juce::Colours::white);
            g.fillRect (px - 0.75f, w.getY(), 1.5f, w.getHeight());
        }
        const double origBpm = beatsN * 60.0 / a->src->lengthSeconds();
        g.setFont (font (10.0f));
        g.setColour (col::text.withAlpha (0.9f));
        g.drawText (juce::String (beatsN) + " beats  " + juce::String (origBpm, 1) + " bpm",
                    w.reduced (4, 2).toNearestInt(), juce::Justification::bottomLeft);
        if (lastRendering)
        {
            g.setColour (col::accent);
            g.drawText ("stretching...", w.reduced (4, 2).toNearestInt(), juce::Justification::topRight);
        }
    }
    else
    {
        g.setColour (col::dim);
        g.setFont (font (11.0f));
        g.drawText ("drop a loop, click, or GEN", w.toNearestInt(), juce::Justification::centred);
    }
}

void SlotComponent::openGenerator()
{
    auto* top = findParentComponentOfClass<ProperLoopEditor>();
    if (top == nullptr) return;
    auto panel = std::make_unique<GeneratorPanel> (proc, index);
    const auto area = top->getLocalArea (nullptr, genBtn.getScreenBounds());
    juce::CallOutBox::launchAsynchronously (std::move (panel), area, top);
}

bool SlotComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files) if (pl::SlotBank::isSupportedFile (f)) return true;
    return false;
}

void SlotComponent::filesDropped (const juce::StringArray& files, int, int)
{
    dragHover = false;
    onFiles (index, files);
    repaint();
}

void SlotComponent::mouseUp (const juce::MouseEvent& e)
{
    if (! waveArea().contains (e.getPosition())) return;
    chooser = std::make_unique<juce::FileChooser> ("Load loop into slot " + juce::String (index + 1), juce::File(),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& fc)
                          {
                              juce::StringArray paths;
                              for (auto& f : fc.getResults()) paths.add (f.getFullPathName());
                              if (! paths.isEmpty()) onFiles (index, paths);
                          });
}

//==============================================================================
// Step grid
//==============================================================================
static void paintStepBackdrop (juce::Graphics& g, juce::Rectangle<float> r, int step, int len, int play, bool on, juce::Colour onCol, bool flash = false)
{
    const bool inside = step < len;
    juce::Colour base = inside ? col::cell : col::cell.darker (0.45f);
    if ((step / 4) % 2 == 1 && inside) base = base.brighter (0.05f);
    g.setColour (on ? (inside ? onCol : onCol.withAlpha (0.3f)) : base);
    g.fillRoundedRectangle (r, 2.5f);
    if (step == play || flash)
    {
        // lit cells darken, unlit cells lighten - readable in greyscale
        g.setColour (on ? juce::Colours::black.withAlpha (flash ? 0.5f : 0.38f)
                        : juce::Colours::white.withAlpha (flash ? 0.22f : 0.10f));
        g.fillRoundedRectangle (r, 2.5f);
    }
}

void StepGrid::paint (juce::Graphics& g)
{
    const int len = getLength ? getLength() : kMaxSteps;
    const int play = getPlayStep ? getPlayStep() : -1;
    const float rh = (float) getHeight() / (float) numRows;
    const float cw = cellW();

    for (int row = 0; row < numRows; ++row)
    {
        const float y = rh * (float) row;
        const auto c = rowColour ? rowColour (row) : col::accent;
        // label
        g.setColour (c);
        g.fillRoundedRectangle (4.0f, y + rh * 0.5f - 3.5f, 7.0f, 7.0f, 2.0f);
        g.setColour (col::text.withAlpha (0.85f));
        g.setFont (font (11.0f));
        const int pillW = rowLatched ? 34 : 0;
        g.drawText (rowName ? rowName (row) : juce::String(), 16, (int) y, labelW - 20 - pillW, (int) rh, juce::Justification::centredLeft, true);
        if (rowLatched)
        {
            const bool lat = rowLatched (row);
            juce::Rectangle<float> pill ((float) (labelW - 38), y + 2.0f, 32.0f, rh - 4.0f);
            g.setColour (lat ? c : col::cell);
            g.fillRoundedRectangle (pill, 3.0f);
            g.setColour (lat ? juce::Colours::black : col::dim);
            g.setFont (font (9.5f, true));
            g.drawText ("ALL", pill, juce::Justification::centred);
        }
        // cells
        for (int s = 0; s < kMaxSteps; ++s)
        {
            juce::Rectangle<float> cr ((float) labelW + cw * (float) s, y, cw, rh);
            cr = cr.reduced (1.0f, 1.0f);
            const bool on = isOn (row, s);
            paintStepBackdrop (g, cr, s, len, play, on, c, isFlash && isFlash (s));
            if (on && cellPainter) cellPainter (g, cr, row, s, s < len);
            if (! on && isGhost && isGhost (row, s))
            {
                g.setColour (c.withAlpha (s < len ? 0.6f : 0.25f));
                g.drawRoundedRectangle (cr.reduced (1.0f), 2.5f, 1.2f);
            }
            if (isLive && isLive (row, s))
            {
                g.setColour (on ? col::bg : juce::Colours::white);
                g.drawRoundedRectangle (cr.reduced (0.5f), 2.5f, 1.5f);
            }
        }
    }
}

bool StepGrid::hit (juce::Point<int> p, int& row, int& step) const
{
    if (p.x < labelW) return false;
    row = juce::jlimit (0, numRows - 1, (int) ((float) p.y / ((float) getHeight() / (float) numRows)));
    step = juce::jlimit (0, kMaxSteps - 1, (int) ((float) (p.x - labelW) / cellW()));
    return true;
}

void StepGrid::mouseDown (const juce::MouseEvent& e)
{
    int row, step;
    if (e.x < labelW)
    {
        if (toggleLatch && e.x >= labelW - 38)
        {
            row = juce::jlimit (0, numRows - 1, (int) ((float) e.y / ((float) getHeight() / (float) numRows)));
            toggleLatch (row);
            repaint();
        }
        return;
    }
    if (! hit (e.getPosition(), row, step)) return;
    paintValue = e.mods.isPopupMenu() ? false : ! isOn (row, step);
    set (row, step, paintValue);
    lastRow = row; lastStep = step;
    repaint();
}

void StepGrid::mouseDrag (const juce::MouseEvent& e)
{
    int row, step;
    if (! hit (e.getPosition(), row, step)) return;
    if (row == lastRow && step == lastStep) return;
    set (row, step, paintValue);
    lastRow = row; lastStep = step;
    repaint();
}

//==============================================================================
// Step lane
//==============================================================================
int StepLane::stepAt (int x) const { return juce::jlimit (0, kMaxSteps - 1, (int) ((float) (x - labelW) / cellW())); }

float StepLane::valueAt (int y) const
{
    float v = juce::jlimit (0.0f, 1.0f, 1.0f - (float) (y - 2) / (float) juce::jmax (1, getHeight() - 4));
    if (quantize > 1) v = std::round (v * (float) (quantize - 1)) / (float) (quantize - 1);
    return v;
}

void StepLane::paint (juce::Graphics& g)
{
    const int len = getLength ? getLength() : kMaxSteps;
    const int play = getPlayStep ? getPlayStep() : -1;
    const float cw = cellW();
    const float h = (float) getHeight();

    g.setColour (col::dim);
    g.setFont (font (11.0f));
    g.drawText (name, 16, 0, labelW - 20, getHeight(), juce::Justification::centredLeft);

    for (int s = 0; s < kMaxSteps; ++s)
    {
        auto cr = juce::Rectangle<float> ((float) labelW + cw * (float) s, 0.0f, cw, h).reduced (1.0f, 1.0f);
        const float v = get (s);
        const bool inside = s < len;
        if (toggle)
        {
            paintStepBackdrop (g, cr, s, len, play, v > 0.5f, colour, isFlash && isFlash (s));
        }
        else
        {
            paintStepBackdrop (g, cr, s, len, play, false, colour, isFlash && isFlash (s));
            g.setColour (inside ? colour.withAlpha (0.85f) : colour.withAlpha (0.25f));
            if (bipolar)
            {
                const float mid = cr.getCentreY();
                const float d = (v - 0.5f) * cr.getHeight();
                if (std::abs (d) < 0.5f) g.fillRect (cr.getX() + 2.0f, mid - 0.5f, cr.getWidth() - 4.0f, 1.0f);
                else g.fillRoundedRectangle (cr.getX(), juce::jmin (mid, mid - d), cr.getWidth(), std::abs (d), 2.0f);
            }
            else
            {
                const float bh = juce::jmax (v > 0.0f ? 2.0f : 0.0f, cr.getHeight() * v);
                g.fillRoundedRectangle (cr.withTop (cr.getBottom() - bh), 2.0f);
            }
        }
        if (text)
        {
            auto t = text (s);
            if (t.isNotEmpty())
            {
                g.setColour (inside ? col::text : col::dim);
                g.setFont (font (10.0f, true));
                g.drawText (t, cr, juce::Justification::centred);
            }
        }
    }
}

void StepLane::mouseDown (const juce::MouseEvent& e)
{
    if (e.x < labelW) return;
    const int s = stepAt (e.x);
    if (toggle) paintValue = get (s) > 0.5f ? 0.0f : 1.0f;
    setValue (s, toggle ? paintValue : valueAt (e.y));
    repaint();
}

void StepLane::mouseDrag (const juce::MouseEvent& e)
{
    if (e.x < labelW) return;
    const int s = stepAt (e.x);
    setValue (s, toggle ? paintValue : valueAt (e.y));
    repaint();
}

void StepLane::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.x < labelW || ! resetStep) return;
    resetStep (stepAt (e.x));
    repaint();
}

//==============================================================================
// Drag pad
//==============================================================================
DragPad::DragPad (ProperLoopProcessor& p) : proc (p)
{
    length.addItemList (pl::renderLenNames(), 1);
    length.setTooltip ("Length of the dragged loop. Auto-Mutate (if on) evolves the pattern through it, like playing live.");
    addAndMakeVisible (length);
    lengthAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "renderLen", length);
    setTooltip ("Drag into your DAW to drop the current sequence as audio (click to save to a file)");
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void DragPad::resized() { length.setBounds (getWidth() - 80, getHeight() - 26, 74, 20); }

void DragPad::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (dragging ? col::accent.withAlpha (0.25f) : col::panel2);
    g.fillRoundedRectangle (r, 6.0f);
    juce::Path border; border.addRoundedRectangle (r, 6.0f);
    juce::Path dashed;
    const float dashes[] { 5.0f, 4.0f };
    juce::PathStrokeType (1.3f).createDashedStroke (dashed, border, dashes, 2);
    g.setColour (col::accent);
    g.fillPath (dashed);

    // arrow icon
    juce::Path arrow;
    const float ax = 22.0f, ay = r.getCentreY();
    arrow.addArrow ({ ax - 10.0f, ay, ax + 10.0f, ay }, 4.0f, 11.0f, 9.0f);
    g.fillPath (arrow);

    g.setColour (col::text);
    g.setFont (font (13.0f, true));
    g.drawText ("DRAG LOOP", 40, 6, getWidth() - 46, 18, juce::Justification::centredLeft);
    g.setColour (col::dim);
    g.setFont (font (10.5f));
    juce::String info = status;
    if (info.isEmpty())
    {
        const bool mut = pl::mutateBars ((int) proc.params.mutate->load()) > 0;
        info = mut ? "with auto-mutate" : "into your DAW";
    }
    g.drawText (info, 40, 24, getWidth() - 126, 16, juce::Justification::centredLeft, true);
}

void DragPad::mouseDown (const juce::MouseEvent&) { dragging = false; }

void DragPad::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || busy || e.getDistanceFromDragStart() < 6) return;
    dragging = true; busy = true;
    repaint();
    juce::String err;
    auto f = proc.renderLoopToFile (err);
    busy = false;
    if (! f.existsAsFile()) { status = err; dragging = false; repaint(); return; }
    status = f.getFileName();
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this,
                                                                [this] { dragging = false; repaint(); });
}

void DragPad::mouseUp (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() >= 6) { dragging = false; repaint(); return; }
    juce::String err;
    auto f = proc.renderLoopToFile (err);
    if (! f.existsAsFile()) { status = err; repaint(); return; }
    chooser = std::make_unique<juce::FileChooser> ("Save loop", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                                     .getChildFile (f.getFileName()), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, f] (const juce::FileChooser& fc)
                          {
                              auto dest = fc.getResult();
                              if (dest != juce::File() && f.copyFileTo (dest.withFileExtension ("wav")))
                                  status = "saved " + dest.getFileName();
                              repaint();
                          });
}

//==============================================================================
// Main panel
//==============================================================================
MainPanel::MainPanel (ProperLoopProcessor& p)
    : proc (p),
      intBpm (p.apvts, "intBpm", "BPM"),
      length (p.apvts, "length", "LENGTH"),
      swing (p.apvts, "swing", "SWING"),
      chaos (p.apvts, "chaos", "CHAOS"),
      mutateAmt (p.apvts, "mutateAmt", "AMOUNT"),
      master (p.apvts, "master", "MASTER"),
      division (p.apvts, "division", "STEP"),
      mutate (p.apvts, "mutate", "AUTO-MUTATE"),
      pitchMode (p.apvts, "pitchMode", "STEP PITCH"),
      pitchScale (p.apvts, "pitchScale", {}),
      dragPad (p)
{
    runBtn.setClickingTogglesState (true);
    runBtn.setTooltip ("Run the internal clock (when the host transport is stopped / standalone)");
    runAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "run", runBtn);
    clickBtn.setClickingTogglesState (true);
    clickBtn.setTooltip ("Metronome click while auditioning a loop");
    clickAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "click", clickBtn);
    addAndMakeVisible (clickBtn);
    polyBtn.setClickingTogglesState (true);
    polyBtn.setTooltip ("Poly: several loops can play on the same step - click more cells in a column to stack them");
    polyAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "poly", polyBtn);
    polyBtn.onClick = [this] { repaintSequencer(); };
    addAndMakeVisible (polyBtn);
    seqBtn.setClickingTogglesState (true);
    seqBtn.setTooltip ("Sequencer on/off. Off = the pattern doesn't run; play steps by hand with MIDI notes C2 and up (step 1 = C2).");
    seqAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "seqOn", seqBtn);
    addAndMakeVisible (seqBtn);
    pitchScale.box.setTooltip ("Pitch lane scale: steps snap to this scale (0 = the loop's own key). Chromatic = no lock.");
    pitchScale.box.onChange = [this] { repaintSequencer(); };
    pitchMode.box.setTooltip ("Keep time: pitched steps keep their length (pre-rendered, pitch-preserving). Speed: classic sampler - higher plays faster.");
    chaos.slider.setTooltip ("Live shuffle: chance each step is swapped for another step of your pattern as it plays (pattern is not changed)");
    mutateAmt.slider.setTooltip ("How scrambled MUTATE / Auto-Mutate make each lane (100% = fully shuffled)");
    mutate.box.setTooltip ("Every N bars, scramble each lane on its own (ratchets, pitches, gates, FX... land on other steps). Amount = how much.");
    for (auto* c : std::initializer_list<juce::Component*> { &runBtn, &intBpm, &length, &swing, &chaos, &mutateAmt,
                                                             &master, &division, &mutate, &pitchMode, &pitchScale, &dragPad })
        addAndMakeVisible (c);

    // ---- slots
    for (int i = 0; i < kNumSlots; ++i)
        addAndMakeVisible (slots.add (new SlotComponent (p, i, [this] (int s, const juce::StringArray& f) { loadFiles (s, f); })));

    auto lenFn = [this] { return proc.patternLength(); };
    auto playFn = [this] { return proc.engine.uiStep.load(); };
    auto& pat = proc.pattern;

    // ---- slot grid
    slotGrid.numRows = kNumSlots;
    slotGrid.rowName = [this] (int r)
    {
        if (auto* a = proc.bank.get (r)) return juce::String (r + 1) + " " + a->src->name;
        return juce::String (r + 1);
    };
    slotGrid.rowColour = [] (int r) { return col::slot (r); };
    slotGrid.isOn = [this, &pat] (int r, int s)
    {
        return pat[s].slot.load() == r || (isPoly() && (pat[s].layers.load() & (1 << r)) != 0);
    };
    slotGrid.isGhost = [this, &pat] (int r, int s)
    {
        return ! isPoly() && pat[s].slot.load() != r && (pat[s].layers.load() & (1 << r)) != 0;
    };
    slotGrid.set = [this, &pat] (int r, int s, bool on)
    {
        auto& st = pat[s];
        const int bit = 1 << r;
        if (! isPoly())
        {
            if (on) { st.slot = r; st.layers = st.layers.load() & ~bit; }
            else if (st.slot.load() == r) st.slot = -1;
            return;
        }
        // Poly: a step can hold several loops. `slot` is the first one, `layers` the rest.
        if (on)
        {
            if (st.slot.load() < 0) st.slot = r;
            else if (st.slot.load() != r) st.layers = st.layers.load() | bit;
        }
        else if (st.slot.load() == r)
        {
            const int rest = st.layers.load();
            if (rest == 0) st.slot = -1;
            else
            {
                int first = 0;
                while (! (rest & (1 << first))) ++first;
                st.slot = first;
                st.layers = rest & ~(1 << first);
            }
        }
        else st.layers = st.layers.load() & ~bit;
    };
    slotGrid.isLive = [this] (int r, int s) { return s == proc.engine.uiStep.load() && (proc.engine.uiSlotMask.load() & (1 << r)) != 0; };
    slotGrid.getLength = lenFn; slotGrid.getPlayStep = playFn;
    slotGrid.isFlash = [this] (int st) { return flashing (st); };
    slotGrid.cellPainter = [this] (juce::Graphics& g, juce::Rectangle<float> r, int row, int st, bool inside) { drawStepWave (g, r, row, st, inside); };
    addAndMakeVisible (slotGrid);

    // ---- lanes
    auto flashFn = [this] (int st) { return flashing (st); };
    auto setupLane = [&] (StepLane& l, const juce::String& n, juce::Colour c)
    {
        l.name = n; l.colour = c; l.getLength = lenFn; l.getPlayStep = playFn; l.isFlash = flashFn;
        addAndMakeVisible (l);
    };
    setupLane (offsetLane, "Slice offset", col::lane);
    offsetLane.bipolar = true;
    offsetLane.quantize = 2 * pl::kMaxOffset + 1;
    offsetLane.get = [&pat] (int s) { return (float) (pat[s].offset.load() + pl::kMaxOffset) / (float) (2 * pl::kMaxOffset); };
    offsetLane.setValue = [&pat] (int s, float v) { pat[s].offset = (int) std::round (v * 2 * pl::kMaxOffset) - pl::kMaxOffset; };
    offsetLane.text = [&pat] (int s) { const int v = pat[s].offset.load(); return v == 0 ? juce::String() : (v > 0 ? "+" : "") + juce::String (v); };
    offsetLane.resetStep = [&pat] (int s) { pat[s].offset = 0; };

    setupLane (pitchLane, "Pitch", col::lane);
    pitchLane.bipolar = true;
    pitchLane.quantize = pl::kNumPitchVars;
    auto snapped = [this, &pat] (int s) { return pl::quantizePitch (pat[s].pitch.load(), (int) proc.params.pitchScale->load()); };
    pitchLane.get = [snapped] (int s) { return (float) (snapped (s) + pl::kMaxStepPitch) / (float) (2 * pl::kMaxStepPitch); };
    pitchLane.setValue = [this, &pat] (int s, float v)
    {
        const int raw = (int) std::round (v * 2 * pl::kMaxStepPitch) - pl::kMaxStepPitch;
        pat[s].pitch = pl::quantizePitch (raw, (int) proc.params.pitchScale->load());   // draw = snap to scale
    };
    pitchLane.text = [snapped] (int s) { const int v = snapped (s); return v == 0 ? juce::String() : (v > 0 ? "+" : "") + juce::String (v); };
    pitchLane.resetStep = [&pat] (int s) { pat[s].pitch = 0; };

    setupLane (revLane, "Reverse", col::lane);
    revLane.toggle = true;
    revLane.get = [&pat] (int s) { return pat[s].reverse.load() ? 1.0f : 0.0f; };
    revLane.setValue = [&pat] (int s, float v) { pat[s].reverse = v > 0.5f; };
    revLane.text = [&pat] (int s) { return pat[s].reverse.load() ? juce::String ("R") : juce::String(); };

    setupLane (ratchetLane, "Ratchet", col::lane);
    ratchetLane.quantize = pl::kMaxRatchet;
    ratchetLane.get = [&pat] (int s) { return (float) (pat[s].ratchet.load() - 1) / (float) (pl::kMaxRatchet - 1); };
    ratchetLane.setValue = [&pat] (int s, float v) { pat[s].ratchet = 1 + (int) std::round (v * (pl::kMaxRatchet - 1)); };
    ratchetLane.text = [&pat] (int s) { const int r = pat[s].ratchet.load(); return r > 1 ? "x" + juce::String (r) : juce::String(); };
    ratchetLane.resetStep = [&pat] (int s) { pat[s].ratchet = 1; };

    setupLane (probLane, "Probability", col::lane);
    probLane.get = [&pat] (int s) { return pat[s].prob.load(); };
    probLane.setValue = [&pat] (int s, float v) { pat[s].prob = v; };
    probLane.text = [&pat] (int s) { const float v = pat[s].prob.load(); return v < 0.995f ? juce::String (juce::roundToInt (v * 100)) : juce::String(); };
    probLane.resetStep = [&pat] (int s) { pat[s].prob = 1.0f; };

    setupLane (gateLane, "Gate", col::lane);
    gateLane.get = [&pat] (int s) { return pat[s].gate.load(); };
    gateLane.setValue = [&pat] (int s, float v) { pat[s].gate = juce::jmax (0.03f, v); };
    gateLane.resetStep = [&pat] (int s) { pat[s].gate = 1.0f; };

    setupLane (gainLane, "Velocity", col::lane);
    gainLane.get = [&pat] (int s) { return pat[s].gain.load(); };
    gainLane.setValue = [&pat] (int s, float v) { pat[s].gain = v; };
    gainLane.resetStep = [&pat] (int s) { pat[s].gain = 1.0f; };

    // ---- FX matrix
    fxGrid.numRows = kNumFx;
    fxGrid.rowName = [] (int r) { return juce::String (pl::fxName (r)); };
    fxGrid.rowColour = [] (int r) { return col::fx (r); };
    fxGrid.isOn = [&pat] (int r, int s) { return (pat[s].fxMask.load() & (1 << r)) != 0; };
    fxGrid.set = [&pat] (int r, int s, bool on)
    {
        const int m = pat[s].fxMask.load();
        pat[s].fxMask = on ? (m | (1 << r)) : (m & ~(1 << r));
    };
    fxGrid.isLive = [this] (int r, int s) { return s == proc.engine.uiStep.load() && (proc.engine.uiFxMask.load() & (1 << r)); };
    fxGrid.rowLatched = [this] (int r) { return proc.params.fxOn[r]->load() > 0.5f; };
    fxGrid.toggleLatch = [this] (int r)
    {
        if (auto* prm = proc.apvts.getParameter (pl::id::fxOn (r)))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->getValue() > 0.5f ? 0.0f : 1.0f);
            prm->endChangeGesture();
        }
    };
    fxGrid.getLength = lenFn; fxGrid.getPlayStep = playFn;
    fxGrid.isFlash = [this] (int st) { return flashing (st); };
    addAndMakeVisible (fxGrid);

    // ---- dice
    auto addDice = [this] (juce::Colour c, std::function<void()> fn, const juce::String& tip)
    {
        auto* d = dice.add (new DiceButton (c));
        d->setTooltip (tip);
        d->onClick = [this, fn] { withUndo (fn); };
        addAndMakeVisible (d);
    };
    auto L = [this] { return proc.patternLength(); };
    auto M = [this] { return proc.bank.loadedMask(); };
    addDice (col::accent, [this, &pat, L, M] { pl::rnd::slots (pat, L(), M(), rng, 0.12f, isPoly()); }, "Randomise which loop(s) play on each step");
    addDice (offsetLane.colour, [this, &pat, L] { pl::rnd::offsets (pat, L(), rng); }, "Randomise slice offsets");
    addDice (pitchLane.colour, [this, &pat, L] { pl::rnd::pitches (pat, L(), rng); }, "Randomise pitch sequence");
    addDice (revLane.colour, [this, &pat, L] { pl::rnd::reverse (pat, L(), rng); }, "Randomise reverse");
    addDice (ratchetLane.colour, [this, &pat, L] { pl::rnd::ratchets (pat, L(), rng); }, "Randomise ratchets");
    addDice (probLane.colour, [this, &pat, L] { pl::rnd::probability (pat, L(), rng); }, "Randomise probability");
    addDice (gateLane.colour, [this, &pat, L] { pl::rnd::gates (pat, L(), rng); }, "Randomise gates");
    addDice (gainLane.colour, [this, &pat, L] { pl::rnd::gains (pat, L(), rng); }, "Randomise velocity");
    for (int f = 0; f < kNumFx; ++f)
    {
        auto* d = fxDice.add (new DiceButton (col::fx (f)));
        d->setTooltip ("Randomise " + juce::String (pl::fxName (f)) + " steps");
        d->onClick = [this, f, &pat, L] { withUndo ([this, f, &pat, L] { pl::rnd::fxRow (pat, L(), f, rng, 0.25f); }); };
        addAndMakeVisible (d);
    }

    // ---- FX params
    auto knob = [this] (const char* pid, const char* cap, int fx) { auto* k = fxKnobs.add (new Knob (proc.apvts, pid, cap, col::fx (fx))); addAndMakeVisible (k); };
    auto choice = [this] (const char* pid, const char* cap) { auto* c = fxChoices.add (new Choice (proc.apvts, pid, cap)); addAndMakeVisible (c); };
    choice ("flt_type", "TYPE"); knob ("flt_cut", "CUTOFF", 0); knob ("flt_res", "RESO", 0);
    knob ("drv_amt", "DRIVE", 1); knob ("drv_mix", "MIX", 1);
    knob ("crs_bits", "BITS", 2); knob ("crs_rate", "RATE", 2);
    knob ("ring_freq", "FREQ", 3); knob ("ring_mix", "MIX", 3);
    choice ("dly_time", "TIME"); knob ("dly_fb", "FEEDBACK", 4); knob ("dly_mix", "SEND", 4);
    knob ("rev_size", "SIZE", 5); knob ("rev_damp", "DAMP", 5); knob ("rev_mix", "SEND", 5);

    // ---- action bar
    auto action = [this] (const juce::String& name, const juce::String& tip, std::function<void()> fn)
    {
        auto* b = actions.add (new juce::TextButton (name));
        b->setTooltip (tip);
        b->onClick = fn;
        addAndMakeVisible (b);
    };
    action ("INIT", "Reset everything to the initial state (Shift+click also unloads all loops)", [this] { initialise(); });
    action ("UNDO", "Undo the last pattern change", [this] { undo(); });
    action ("RND ALL", "Randomise the whole pattern (MIDI C#0)", [this, &pat, L, M] { withUndo ([this, &pat, L, M] { pl::rnd::everything (pat, L(), M(), rng, isPoly()); }); });
    action ("MUTATE", "Scramble every lane independently, by the Amount knob (MIDI C0)", [this, &pat, L, M] { withUndo ([this, &pat, L, M] { pl::rnd::mutate (pat, L(), M(), rng, proc.params.mutateAmt->load()); }); });
    action ("SHUFFLE", "Shuffle step order (MIDI D0)", [this, &pat, L] { withUndo ([this, &pat, L] { pl::rnd::shuffle (pat, L(), rng); }); });
    action ("< ROT", "Rotate pattern left", [this, &pat, L] { withUndo ([&pat, L] { pl::rnd::rotate (pat, L(), -1); }); });
    action ("ROT >", "Rotate pattern right (MIDI E0)", [this, &pat, L] { withUndo ([&pat, L] { pl::rnd::rotate (pat, L(), 1); }); });
    action ("REVERSE", "Play the pattern backwards", [this, &pat, L] { withUndo ([&pat, L] { pl::rnd::reversePattern (pat, L()); }); });
    action ("CLEAR", "Reset to straight playback of the first loaded loop", [this, &pat] { withUndo ([this, &pat]
    {
        int first = 0;
        for (int i = 0; i < kNumSlots; ++i) if (proc.bank.get (i)) { first = i; break; }
        pl::rnd::resetToSlot (pat, first);
    }); });
    action ("RND FX", "Randomise effect settings", [this] { randomiseFxParams(); });
    action ("RND PITCH", "Randomise slot pitches", [this] { randomisePitches(); });

    for (int i = 0; i < pl::kNumScenes; ++i)
    {
        auto* b = sceneBtns.add (new juce::TextButton (juce::String (i + 1)));
        b->setTooltip ("Scene " + juce::String (i + 1) + " (pattern + step, length, swing and Auto-Mutate settings): click to recall, Shift+click to store. MIDI note " + juce::String (36 + i) + " recalls.");
        b->onClick = [this, i]
        {
            if (juce::ModifierKeys::currentModifiers.isShiftDown() || ! proc.sceneUsed[i].load())
                proc.storeScene (i);
            else
                withUndo ([this, i] { proc.recallScene (i); });
            lastScene = -2;
        };
        addAndMakeVisible (b);
    }

    startTimerHz (30);
}

MainPanel::~MainPanel() { stopTimer(); }

void MainPanel::loadFiles (int startSlot, const juce::StringArray& files)
{
    int slot = startSlot;
    juce::StringArray errors;
    for (auto& path : files)
    {
        if (slot >= kNumSlots) break;
        if (! pl::SlotBank::isSupportedFile (path)) continue;
        juce::String err;
        if (proc.loadSlot (slot, juce::File (path), err)) ++slot;
        else errors.add (err);
    }
    if (! errors.isEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "ProperLoop", errors.joinIntoString ("\n"));
    repaintSequencer();
}

void MainPanel::setParam (const juce::String& pid, float plain)
{
    if (auto* prm = proc.apvts.getParameter (pid))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
        prm->endChangeGesture();
    }
}

void MainPanel::randomiseFxParams()
{
    auto norm = [this] (const char* pid, float lo, float hi)
    {
        if (auto* prm = proc.apvts.getParameter (pid))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (lo + rng.nextFloat() * (hi - lo));
            prm->endChangeGesture();
        }
    };
    norm ("flt_type", 0.0f, 1.0f); norm ("flt_cut", 0.15f, 0.9f); norm ("flt_res", 0.1f, 0.85f);
    norm ("drv_amt", 0.2f, 1.0f);
    norm ("crs_bits", 0.05f, 0.6f); norm ("crs_rate", 0.0f, 0.5f);
    norm ("ring_freq", 0.05f, 0.9f);
    norm ("dly_time", 0.0f, 1.0f); norm ("dly_fb", 0.2f, 0.85f);
    norm ("rev_size", 0.4f, 1.0f); norm ("rev_damp", 0.0f, 0.8f);
}

void MainPanel::randomisePitches()
{
    static const int choices[] { 0, 0, 0, 0, -12, -7, -5, -2, 2, 3, 5, 7, 12 };
    for (int i = 0; i < kNumSlots; ++i)
        if (proc.bank.get (i) != nullptr)
            setParam (pl::id::slot (i, "pitch"), (float) choices[rng.nextInt (13)]);
}

void MainPanel::pushUndo()
{
    auto snap = std::make_unique<pl::Pattern>();
    snap->copyFrom (proc.pattern);
    undoStack.push_back (std::move (snap));
    while (undoStack.size() > 50) undoStack.pop_front();
}

void MainPanel::undo()
{
    if (undoStack.empty()) return;
    proc.pattern.copyFrom (*undoStack.back());
    undoStack.pop_back();
    repaintSequencer();
}

void MainPanel::repaintSequencer()
{
    slotGrid.repaint(); fxGrid.repaint();
    for (auto* l : { &offsetLane, &pitchLane, &revLane, &ratchetLane, &probLane, &gateLane, &gainLane }) l->repaint();
}

void MainPanel::timerCallback()
{
    for (auto* s : slots) s->refresh();

    if (const auto hits = proc.engine.uiPadHits.exchange (0))
    {
        const auto until = juce::Time::getMillisecondCounter() + 140;
        for (int st = 0; st < pl::kMaxSteps; ++st) if (hits & (1u << (juce::uint32) st)) flashUntil[st] = until;
        anyFlash = true;
        repaintSequencer();
    }
    else if (anyFlash)
    {
        bool still = false;
        for (int st = 0; st < pl::kMaxSteps; ++st) still |= flashing (st);
        if (! still) { anyFlash = false; repaintSequencer(); }
    }
    const int step = proc.engine.uiStep.load();
    const int mc = proc.engine.mutateCounter.load();
    if (step != lastStep || mc != lastMutateCounter)
    {
        lastStep = step; lastMutateCounter = mc;
        repaintSequencer();
        repaint (0, 751, W, 124);    // FX group titles light up
    }
    if (isPoly() != lastPoly) { lastPoly = isPoly(); repaintSequencer(); }
    const int scene = proc.activeScene.load();
    if (scene != lastScene)
    {
        lastScene = scene;
        for (int i = 0; i < sceneBtns.size(); ++i)
        {
            auto* b = sceneBtns[i];
            b->setToggleState (i == scene, juce::dontSendNotification);
            b->setColour (juce::TextButton::buttonColourId, proc.sceneUsed[i].load() ? col::cell.brighter (0.25f) : col::panel2);
        }
        repaintSequencer();
    }
    repaint (204, 8, 120, 60);   // tempo readout
    dragPad.repaint();
}

void MainPanel::paint (juce::Graphics& g)
{
    g.fillAll (col::bg);

    // title
    const auto titleFont = font (22.0f, true);
    const int titleW = (int) std::ceil (textWidth (titleFont, "PROPERLOOP"));
    g.setColour (col::text);
    g.setFont (titleFont);
    g.drawText ("PROPERLOOP", 14, 14, titleW + 2, 30, juce::Justification::centredLeft);
    {
        // inverted badge
        const auto badgeFont = font (15.0f, true);
        const float bw = textWidth (badgeFont, "ADV") + 10.0f;
        const juce::Rectangle<float> badge ((float) (14 + titleW + 7), 18.0f, bw, 22.0f);
        g.setColour (col::accent);
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (col::bg);
        g.setFont (badgeFont);
        g.drawText ("ADV", badge, juce::Justification::centred);
    }
    g.setColour (col::dim);
    g.setFont (font (10.5f));
    g.drawText ("by Jon Bender", 15, 44, 170, 14, juce::Justification::centredLeft);

    // tempo readout
    const bool host = proc.hostPlaying.load();
    g.setColour (col::panel);
    g.fillRoundedRectangle (206.0f, 14.0f, 112.0f, 44.0f, 6.0f);
    g.setColour (col::text);
    g.setFont (font (18.0f, true));
    g.drawText (juce::String (proc.getCurrentBpm(), 1), 212, 16, 100, 24, juce::Justification::centred);
    g.setColour (host ? col::text : col::dim);
    g.setFont (font (10.0f, true));
    g.drawText (host ? "HOST SYNC" : "INTERNAL", 212, 38, 100, 16, juce::Justification::centred);

    // section panels
    auto panelRect = [&] (juce::Rectangle<int> r) { g.setColour (col::panel); g.fillRoundedRectangle (r.toFloat(), 8.0f); };
    panelRect ({ 8, 252, W - 16, 393 });     // sequencer
    panelRect ({ 8, 649, W - 16, 98 });     // fx matrix

    g.setColour (col::dim);
    g.setFont (font (10.0f, true));
    g.drawText ("SEQUENCER", 20, 254, 100, 12, juce::Justification::centredLeft);

    // fx groups
    const int liveMask = proc.engine.uiFxMask.load();
    for (int f = 0; f < kNumFx; ++f)
    {
        auto r = fxGroupBounds[f];
        g.setColour (col::panel);
        g.fillRoundedRectangle (r.toFloat(), 8.0f);
        const bool live = (liveMask & (1 << f)) != 0;
        g.setColour (live ? col::fx (f) : col::fx (f).withAlpha (0.5f));
        g.fillRoundedRectangle ((float) r.getX() + 10.0f, (float) r.getY() + 9.0f, 8.0f, 8.0f, 2.0f);
        g.setColour (live ? col::text : col::dim);
        g.setFont (font (11.0f, true));
        g.drawText (juce::String (pl::fxName (f)).toUpperCase(), r.getX() + 24, r.getY() + 4, 120, 18, juce::Justification::centredLeft);
    }

    g.setColour (col::dim);
    g.setFont (font (10.0f, true));
    g.drawText ("SCENES", W - 12 - 8 * 38 - 58, H - 42, 54, 30, juce::Justification::centredRight);
}

void MainPanel::resized()
{
    // ---- header
    runBtn.setBounds (328, 12, 52, 24);
    clickBtn.setBounds (328, 42, 52, 22);
    int x = 388;
    auto place = [&x] (juce::Component& c, int w) { c.setBounds (x, 8, w, 62); x += w + 4; };
    place (intBpm, 56);
    place (division, 70);
    place (length, 56);
    place (swing, 56);
    place (chaos, 56);
    place (mutate, 86);
    place (mutateAmt, 56);
    place (master, 56);
    place (pitchMode, 96);
    dragPad.setBounds (W - 12 - 214, 12, 214, 56);

    // ---- slots
    const int slotY = 82, slotH = 162, gap = 6;
    const float sw = (float) (W - 16 - gap * (kNumSlots - 1)) / (float) kNumSlots;
    for (int i = 0; i < kNumSlots; ++i)
        slots[i]->setBounds ((int) (8 + (sw + gap) * (float) i), slotY, (int) sw, slotH);

    // ---- sequencer
    const int gx = 14, gw = W - 28 - 30, diceX = gx + gw + 6;
    seqBtn.setBounds (96, 253, 44, 15);
    polyBtn.setBounds (144, 253, 50, 15);
    int y = 268;
    slotGrid.setBounds (gx, y, gw, kNumSlots * 20);
    dice[0]->setBounds (diceX, y + (kNumSlots * 20) / 2 - 11, 22, 22);
    y += kNumSlots * 20 + 6;

    struct LaneDef { StepLane* lane; int h; };
    LaneDef defs[] { { &offsetLane, 36 }, { &pitchLane, 28 }, { &revLane, 16 }, { &ratchetLane, 20 },
                     { &probLane, 28 }, { &gateLane, 28 }, { &gainLane, 28 } };
    int di = 1;
    for (auto& d : defs)
    {
        if (d.lane == &pitchLane) { pitchScale.setBounds (gx + 46, y + (d.h - 20) / 2, 60, 20); pitchScale.toFront (false); }
        d.lane->setBounds (gx, y, gw, d.h);
        const int ds = juce::jmin (20, d.h);
        dice[di++]->setBounds (diceX + 1, y + (d.h - ds) / 2, ds, ds);
        y += d.h + 3;
    }

    // ---- FX matrix
    y = 655;
    fxGrid.setBounds (gx, y, gw, kNumFx * 15);
    for (int f = 0; f < kNumFx; ++f) fxDice[f]->setBounds (diceX + 3, y + f * 15, 15, 15);

    // ---- FX params
    const int fy = 753, fh = 118;
    const float fw = (float) (W - 16 - 8 * (kNumFx - 1)) / (float) kNumFx;
    for (int f = 0; f < kNumFx; ++f)
        fxGroupBounds[f] = { (int) (8 + (fw + 8) * (float) f), fy, (int) fw, fh };

    int k = 0, c = 0;
    auto layoutGroup = [&] (int f, std::initializer_list<int> items)   // 0 = knob, 1 = choice
    {
        auto r = fxGroupBounds[f].reduced (8, 0).withTrimmedTop (26).withTrimmedBottom (8);
        const int n = (int) items.size();
        const int w = r.getWidth() / n;
        for (int it : items)
        {
            auto cell = r.removeFromLeft (w);
            if (it == 0) fxKnobs[k++]->setBounds (cell.withSizeKeepingCentre (juce::jmin (w, 64), 70));
            else         fxChoices[c++]->setBounds (cell.withSizeKeepingCentre (w - 6, 42));
        }
    };
    layoutGroup (0, { 1, 0, 0 });
    layoutGroup (1, { 0, 0 });
    layoutGroup (2, { 0, 0 });
    layoutGroup (3, { 0, 0 });
    layoutGroup (4, { 1, 0, 0 });
    layoutGroup (5, { 0, 0, 0 });

    // ---- bottom bar
    const int by = H - 40, bh = 28;
    int bx = 8;
    for (auto* b : actions)
    {
        const int w = b->getButtonText().length() > 6 ? 78 : 64;
        b->setBounds (bx, by, w, bh);
        bx += w + 5;
    }
    int sx = W - 12 - pl::kNumScenes * 38;
    for (auto* b : sceneBtns) { b->setBounds (sx, by, 34, bh); sx += 38; }
}

void MainPanel::drawStepWave (juce::Graphics& g, juce::Rectangle<float> r, int slot, int step, bool inside)
{
    // Draws exactly what this step plays for this loop: its slice (step + offset), reversed,
    // repeated for ratchets, cut by gate, scaled by velocity, and stretched by pitch in Speed mode.
    const auto* a = proc.bank.get (slot);
    if (a == nullptr || a->src == nullptr || a->src->peaks.empty()) return;

    const auto& pk = a->src->peaks;
    const int nb = (int) pk.size();
    const float norm = 1.0f / a->src->peakMax;
    const double beats = (double) proc.bank.effectiveBeats (slot, a);
    const double sb = pl::divisionBeats ((int) proc.params.division->load());
    const auto& st = proc.pattern[step];
    const int rat = juce::jlimit (1, pl::kMaxRatchet, st.ratchet.load());
    const bool rev = st.reverse.load();
    const float gate = juce::jlimit (0.03f, 1.0f, st.gate.load());
    const float vel = juce::jlimit (0.15f, 1.0f, st.gain.load());
    const int pitch = pl::quantizePitch (st.pitch.load(), (int) proc.params.pitchScale->load());
    const double rate = (pitch != 0 && (int) proc.params.pitchMode->load() == 1) ? std::pow (2.0, pitch / 12.0) : 1.0;
    const int origin = st.origin.load();
    const int slicePos = (origin >= 0 ? origin : step) + st.offset.load();

    auto wrap = [] (double v, double m) { v = std::fmod (v, m); return v < 0 ? v + m : v; };
    const double start = wrap (slicePos * sb, beats);
    const double segLen = sb / rat;

    const float mid = r.getCentreY(), half = r.getHeight() * 0.5f - 1.0f;
    g.setColour (juce::Colours::black.withAlpha (inside ? 0.7f : 0.35f));
    const int w = (int) r.getWidth();
    for (int x = 0; x < w; ++x)
    {
        const double t = ((double) x + 0.5) / (double) w * rat;
        const int sub = juce::jmin (rat - 1, (int) t);
        const double local = t - sub;
        if (local > gate) continue;
        const double src = rev ? start + segLen * rate * (1.0 - local) : start + segLen * rate * local;
        double frac = src / beats; frac -= std::floor (frac);
        const float p = pk[(size_t) juce::jlimit (0, nb - 1, (int) (frac * nb))];
        const float h = juce::jmax (0.6f, juce::jmin (1.0f, p * norm) * half * vel);
        g.fillRect (r.getX() + (float) x, mid - h, 1.0f, h * 2.0f);
    }
    if (rat > 1)
    {
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        for (int k = 1; k < rat; ++k) g.fillRect (r.getX() + r.getWidth() * (float) k / (float) rat - 0.5f, r.getY(), 1.0f, r.getHeight());
    }
}

void MainPanel::initialise()
{
    const bool unload = juce::ModifierKeys::currentModifiers.isShiftDown();
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Initialise ProperLoop",
        unload ? "Reset ALL settings, the pattern and scenes, and unload all loops?"
               : "Reset all settings, the pattern and scenes to their initial state?\n(Loops stay loaded. Shift+click INIT to unload them too.)",
        "Reset", "Cancel", this,
        juce::ModalCallbackFunction::create ([this, unload] (int result)
        {
            if (result == 0) return;
            pushUndo();
            proc.resetToInitialState (unload);
            lastScene = -2;
            repaintSequencer();
            repaint();
        }));
}

//==============================================================================
ProperLoopEditor::ProperLoopEditor (ProperLoopProcessor& p)
    : AudioProcessorEditor (p), panel (p)
{
    setLookAndFeel (&look);
    addAndMakeVisible (panel);
    panel.setBounds (0, 0, MainPanel::W, MainPanel::H);
    setResizable (true, true);
    setResizeLimits ((int) (MainPanel::W * 0.55), (int) (MainPanel::H * 0.55),
                     (int) (MainPanel::W * 1.6), (int) (MainPanel::H * 1.6));
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) MainPanel::W / (double) MainPanel::H);
    setSize ((int) (MainPanel::W * 0.9), (int) (MainPanel::H * 0.9));
}

ProperLoopEditor::~ProperLoopEditor() { setLookAndFeel (nullptr); }

void ProperLoopEditor::resized()
{
    const float s = (float) getWidth() / (float) MainPanel::W;
    panel.setTransform (juce::AffineTransform::scale (s));
}
