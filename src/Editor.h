#pragma once
#include "Core.h"

namespace pg {

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    Editor (BaseProcessor& p, bool synth) : AudioProcessorEditor (p), proc (p), isSynth (synth)
    {
        using namespace juce;
        const Colour white = paper, black = Colours::black;
        look.setColourScheme (LookAndFeel_V4::getLightColourScheme());
        for (auto [id, colour] : { std::pair<int, Colour>
                 { Slider::rotarySliderFillColourId, white }, { Slider::rotarySliderOutlineColourId, Colour (0x55000000) },
                 { Slider::thumbColourId, white }, { Slider::textBoxBackgroundColourId, white },
                 { Slider::textBoxTextColourId, black }, { Slider::textBoxOutlineColourId, Colour (0x22000000) },
                 { Label::textColourId, white },
                 { ComboBox::backgroundColourId, white }, { ComboBox::textColourId, black },
                 { ComboBox::outlineColourId, white }, { ComboBox::arrowColourId, orange },
                 { PopupMenu::backgroundColourId, white }, { PopupMenu::textColourId, black },
                 { PopupMenu::highlightedBackgroundColourId, orange }, { PopupMenu::highlightedTextColourId, white },
                 { ToggleButton::textColourId, white }, { ToggleButton::tickColourId, white },
                 { ToggleButton::tickDisabledColourId, white },
                 { TextEditor::backgroundColourId, white }, { TextEditor::textColourId, black },
                 { TextEditor::outlineColourId, orange }, { TextEditor::focusedOutlineColourId, black },
                 { TextEditor::highlightColourId, orange.withAlpha (0.4f) }, { CaretComponent::caretColourId, black } })
            look.setColour (id, colour);
        setLookAndFeel (&look);

        addChoice ("mode", "Root mode");
        addChoice ("key", "Fixed key");
        addChoice ("shape", "Glide shape");
        addAndMakeVisible (preset);
        for (int i = 0; i < (int) presets().size(); ++i) preset.addItem (presets()[(size_t) i].name, i + 1);
        preset.setTextWhenNothingSelected ("Load tuning...");
        preset.onChange = [this]
        {
            if (preset.getSelectedId() > 0) { proc.loadPreset (preset.getSelectedId() - 1); refreshRatios(); }
        };
        addLabel (preset, "Tuning preset");

        addKnob ("amount", "Amount %");
        addKnob ("glide", "Glide ms");
        if (synth)
        {
            addChoice ("wave", "Wave");
            addChoice ("unison", "Unison");
            addChoice ("target", "Bend which");
            addAndMakeVisible (autoButton);
            autoLink = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, "auto", autoButton);
            for (auto [id, name] : { std::pair { "spread", "Spread" }, { "cutoff", "Cutoff" }, { "res", "Reso" },
                                     { "attack", "Attack" }, { "decay", "Decay" }, { "sustain", "Sustain" },
                                     { "release", "Release" }, { "volume", "Volume" },
                                     { "bend", "Bend" }, { "bendrange", "Semitones" }, { "hold", "Hold ms" }, { "back", "Return ms" } })
                addKnob (id, name);
            // Springs back on release, like a pitch wheel.
            for (auto* k : knobs)
                if (k->getComponentID() == "bend")
                    k->onDragEnd = [k] { k->setValue (0.0, juce::sendNotificationSync); };
        }
        else
            addKnob ("range", "MPE range");

        for (int i = 0; i < 12; ++i)
        {
            auto& r = ratios[(size_t) i];
            r.setJustification (Justification::centred);
            r.onReturnKey = r.onFocusLost = [this, i]
            {
                auto& box = ratios[(size_t) i];
                if (box.getText() != proc.getRatio (i) && proc.setRatio (i, box.getText())) preset.setSelectedId (0, dontSendNotification);
                box.setText (proc.getRatio (i), false);
            };
            addAndMakeVisible (r);
            auto& d = detunes[(size_t) i];
            d.setSliderStyle (Slider::LinearVertical);
            d.setTextBoxStyle (Slider::TextBoxBelow, false, 56, 18);
            d.setColour (Slider::thumbColourId, orange);
            d.setColour (Slider::trackColourId, orange);
            d.setColour (Slider::backgroundColourId, Colour (0xffddd8cc));
            d.setColour (Slider::textBoxTextColourId, Colours::black);
            d.setColour (Slider::textBoxOutlineColourId, orange);
            addAndMakeVisible (d);
            detuneAttachments[(size_t) i] = std::make_unique<APVTS::SliderAttachment> (proc.apvts, "detune" + String (i), d);
        }
        refreshRatios();
        setSize (860, synth ? 610 : 500);
        startTimerHz (30);
    }

    ~Editor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        g.fillAll (orange);
        g.setColour (paper);
        g.fillRect (0, tableY - 48, getWidth(), getHeight() - tableY + 48);
        g.setFont (FontOptions (26.0f, Font::bold));
        g.drawText (isSynth ? "JustBend" : "JustBend MIDI", 16, 10, 300, 30, Justification::centredLeft);

        const int root = proc.displayRoot;
        String live;
        int shown = 0;
        for (int n = 0; n < 128 && shown < 8; ++n)
        {
            const float c = proc.displayOffset[(size_t) n];
            if (std::isnan (c)) continue;
            live << noteNames[n % 12] << (n / 12 - 1) << " " << (c >= 0 ? "+" : "") << String (c, 1) << "   ";
            ++shown;
        }
        g.setColour (paper);
        g.setFont (FontOptions (15.0f));
        g.drawText ("Root: " + noteNames[root] + "      " + live, 230, 10, getWidth() - 246, 30, Justification::centredRight);

        g.setColour (Colours::black);
        g.setFont (FontOptions (12.0f));
        g.drawText ("Interval above root: ratio (a/b or cents) and fine detune in cents", 16, tableY - 40, 600, 16, Justification::centredLeft);
        g.setFont (FontOptions (13.0f, Font::bold));
        for (int i = 0; i < 12; ++i)
            g.drawText (intervalNames[i], column (i), tableY - 20, 66, 18, Justification::centred);
    }

    void resized() override
    {
        int x = 16, y = 66;
        for (auto* c : choices) { c->setBounds (x, y, 154, 24); x += 168; if (x > 700) { x = 16; y += 46; } }
        preset.setBounds (x, y, 154, 24);
        autoButton.setBounds (x + 168, y, 154, 24);
        x = 8; y += 52;
        for (auto& k : knobs)
        {
            k->setBounds (x, y, 92, 82);
            x += 94;
            if (x + 92 > getWidth()) { x = 8; y += 102; }
        }
        tableY = y + 152;
        for (int i = 0; i < 12; ++i)
        {
            ratios[(size_t) i].setBounds (column (i), tableY, 66, 24);
            detunes[(size_t) i].setBounds (column (i), tableY + 30, 66, getHeight() - tableY - 38);
        }
    }

private:
    inline static const juce::Colour orange { 0xfffc6220 };
    inline static const juce::Colour paper { 0xfff3efe6 };    // broken white
    static int column (int i) { return 16 + i * 69; }

    void addLabel (juce::Component& c, const juce::String& text)
    {
        auto* l = labels.add (new juce::Label ({}, text));
        l->setJustificationType (juce::Justification::centredLeft);
        l->attachToComponent (&c, false);
        addAndMakeVisible (l);
    }
    void addChoice (const char* id, const char* name)
    {
        auto* box = choices.add (new juce::ComboBox());
        box->addItemList (static_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (id))->choices, 1);
        addAndMakeVisible (box);
        addLabel (*box, name);
        choiceAttachments.add (new APVTS::ComboBoxAttachment (proc.apvts, id, *box));
    }
    void addKnob (const char* id, const char* name)
    {
        auto* s = knobs.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow));
        s->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 18);
        s->setComponentID (id);
        addAndMakeVisible (s);
        addLabel (*s, name);
        labels.getLast()->setJustificationType (juce::Justification::centred);
        sliderAttachments.add (new APVTS::SliderAttachment (proc.apvts, id, *s));
    }
    void refreshRatios() { for (int i = 0; i < 12; ++i) ratios[(size_t) i].setText (proc.getRatio (i), false); }
    void timerCallback() override
    {
        for (int i = 0; i < 12; ++i)      // picks up state restored by the host
            if (! ratios[(size_t) i].hasKeyboardFocus (true) && ratios[(size_t) i].getText() != proc.getRatio (i))
                ratios[(size_t) i].setText (proc.getRatio (i), false);
        repaint (0, 0, getWidth(), 45);
    }

    BaseProcessor& proc;
    const bool isSynth;
    int tableY = 0;
    juce::LookAndFeel_V4 look;
    juce::ComboBox preset;
    juce::ToggleButton autoButton { "Auto return" };
    std::unique_ptr<APVTS::ButtonAttachment> autoLink;
    juce::OwnedArray<juce::ComboBox> choices;
    juce::OwnedArray<juce::Slider> knobs;
    juce::OwnedArray<juce::Label> labels;
    std::array<juce::TextEditor, 12> ratios;
    std::array<juce::Slider, 12> detunes;
    juce::OwnedArray<APVTS::SliderAttachment> sliderAttachments;
    juce::OwnedArray<APVTS::ComboBoxAttachment> choiceAttachments;
    std::array<std::unique_ptr<APVTS::SliderAttachment>, 12> detuneAttachments;
};

} // namespace pg
