// JustDraw: plays a shape as sound. Left channel is X, right channel is Y.
#include <juce_audio_utils/juce_audio_utils.h>
#include "Shapes.h"

namespace {

const juce::Colour orange { 0xfffc6220 }, paper { 0xfff3efe6 }, ink { 0xff121212 };

juce::AudioProcessorValueTreeState::ParameterLayout layout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto f = [&l] (const char* id, const char* name, NormalisableRange<float> r, float def)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def)); };
    f ("size", "Size", { 0.1f, 1, 0.01f }, 0.8f);
    f ("turn", "Turn speed", { -2, 2, 0.01f }, 0);
    f ("flip", "Flip speed", { -2, 2, 0.01f }, 0);
    f ("spin", "Spin speed", { -2, 2, 0.01f }, 0);
    f ("attack", "Attack s", { 0.001f, 3, 0.001f, 0.35f }, 0.005f);
    f ("release", "Release s", { 0.005f, 5, 0.001f, 0.35f }, 0.1f);
    f ("volume", "Volume dB", { -48, 0, 0.1f }, -9);
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "always", 1 }, "Draw without notes", false));
    f ("hz", "Draw Hz", { 30, 400, 0.1f, 0.5f }, 80);
    return l;
}

class Draw : public juce::AudioProcessor
{
public:
    Draw() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
             apvts (*this, nullptr, "state", layout())
    {
        current = std::make_shared<qla::Shape>();
        setShape (qla::builtIn (4));
    }

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void prepareToPlay (double sr, int) override
    {
        sampleRate = sr;
        for (auto& v : voices) { v = {}; v.env.setSampleRate (sr); }
        drone = 0; angle = {};
    }
    void releaseResources() override {}
    void reset() override { panic = true; }

    // Message thread. The shape is stored in the project, so the file is not needed later.
    void setShape (qla::Shape s)
    {
        if (s.empty()) return;
        apvts.state.setProperty ("shape", juce::MemoryBlock (s.data(), s.size() * sizeof (qla::Segment)).toBase64Encoding(), nullptr);
        publish (std::move (s));
    }
    std::shared_ptr<const qla::Shape> getShape() const { return shown; }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        audio.clear();
        if (panic.exchange (false)) for (auto& v : voices) { v.env.reset(); v.note = -1; }
        {
            const juce::SpinLock::ScopedTryLockType tried (lock);
            if (tried.isLocked() && fresh) { current.swap (pending); fresh = false; }
        }
        const int total = audio.getNumSamples();
        auto it = midi.begin();
        int pos = 0;
        while (pos < total)
        {
            while (it != midi.end() && (*it).samplePosition <= pos) { handle ((*it).getMessage()); ++it; }
            int next = std::min (total, pos + 256);
            if (it != midi.end()) next = std::min (next, std::max (pos + 1, (*it).samplePosition));
            render (audio, pos, next - pos);
            pos = next;
        }
        while (it != midi.end()) { handle ((*it).getMessage()); ++it; }
        midi.clear();
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "JustDraw"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& d) override
    { if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, d); }
    void setStateInformation (const void* d, int n) override
    {
        auto xml = getXmlFromBinary (d, n);
        if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
        juce::MemoryBlock data;
        if (! data.fromBase64Encoding (apvts.state.getProperty ("shape").toString())) return;
        const auto count = data.getSize() / sizeof (qla::Segment);
        if (count == 0 || count > qla::maxSegments) return;
        const auto* first = static_cast<const qla::Segment*> (data.getData());
        publish (qla::Shape (first, first + count));
    }

    juce::AudioProcessorValueTreeState apvts;
    std::array<std::atomic<float>, 3> displayAngle {};

private:
    struct Voice
    {
        int note = -1;
        bool down = false;
        juce::uint32 age = 0;
        float velocity = 0;
        double phase = 0;
        juce::ADSR env;
    };

    void publish (qla::Shape s)
    {
        auto made = std::make_shared<qla::Shape> (std::move (s));
        shown = made;
        const juce::SpinLock::ScopedLockType held (lock);
        pending = made;
        fresh = true;
    }

    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    void handle (const juce::MidiMessage& m)
    {
        if (m.isNoteOn())
        {
            Voice* pick = &voices[0];
            for (auto& v : voices)
                if (v.note < 0) { pick = &v; break; }
                else if (v.age < pick->age) pick = &v;
            pick->note = m.getNoteNumber(); pick->down = true; pick->age = ++clock;
            pick->velocity = m.getFloatVelocity(); pick->phase = 0;
            pick->env.setParameters ({ param ("attack"), 0.1f, 1.0f, param ("release") });
            pick->env.noteOn();
        }
        else if (m.isNoteOff())
        {
            for (auto& v : voices)
                if (v.note == m.getNoteNumber() && v.down) { v.down = false; v.env.noteOff(); }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
            for (auto& v : voices) { v.down = false; v.env.noteOff(); }
    }

    // Rotates the shape, flattens it to 2D and measures it so the beam moves at an even speed.
    void project (int numSamples)
    {
        const char* ids[] { "turn", "flip", "spin" };
        for (int i = 0; i < 3; ++i)
        {
            angle[(size_t) i] = std::fmod (angle[(size_t) i] + juce::MathConstants<double>::twoPi * param (ids[i]) * numSamples / sampleRate,
                                           juce::MathConstants<double>::twoPi);
            if (std::abs (param (ids[i])) < 0.005f) angle[(size_t) i] = 0;
            displayAngle[(size_t) i] = (float) angle[(size_t) i];
        }
        const float cy = (float) std::cos (angle[0]), sy = (float) std::sin (angle[0]),
                    cx = (float) std::cos (angle[1]), sx = (float) std::sin (angle[1]),
                    cz = (float) std::cos (angle[2]), sz = (float) std::sin (angle[2]);
        auto turn = [&] (float x, float y, float z)
        {
            const float x1 = x * cy + z * sy, z1 = z * cy - x * sy, y1 = y * cx - z1 * sx;
            return juce::Point<float> (x1 * cz - y1 * sz, x1 * sz + y1 * cz);
        };
        used = std::min (current->size(), (size_t) qla::maxSegments);
        float length = 0;
        for (size_t i = 0; i < used; ++i)
        {
            const auto& s = (*current)[i];
            from[i] = turn (s.ax, s.ay, s.az);
            to[i] = turn (s.bx, s.by, s.bz);
            length += from[i].getDistanceFrom (to[i]) + 1.0e-6f;
            upTo[i] = length;
        }
    }

    juce::Point<float> at (double phase) const
    {
        const float target = (float) phase * upTo[used - 1];
        const auto i = (size_t) (std::lower_bound (upTo.begin(), upTo.begin() + (std::ptrdiff_t) used - 1, target) - upTo.begin());
        const float start = i == 0 ? 0.0f : upTo[i - 1];
        const float t = juce::jlimit (0.0f, 1.0f, (target - start) / (upTo[i] - start));
        return from[i] + (to[i] - from[i]) * t;
    }

    void render (juce::AudioBuffer<float>& audio, int start, int num)
    {
        project (num);
        if (used == 0) return;
        const float gain = juce::Decibels::decibelsToGain (param ("volume")) * param ("size") * 1.4f;
        auto* x = audio.getWritePointer (0);
        auto* y = audio.getWritePointer (1);
        bool playing = false;

        for (auto& v : voices)
        {
            if (v.note < 0) continue;
            playing = true;
            const double step = 440.0 * std::pow (2.0, (v.note - 69) / 12.0) / sampleRate;
            for (int s = start; s < start + num; ++s)
            {
                const float e = v.env.getNextSample() * v.velocity * gain;
                const auto p = at (v.phase);
                x[s] += p.x * e; y[s] += p.y * e;
                v.phase += step; v.phase -= std::floor (v.phase);
                if (! v.env.isActive()) { v.note = -1; break; }
            }
        }
        if (! playing && param ("always") > 0.5f)
            for (int s = start; s < start + num; ++s)
            {
                const auto p = at (drone);
                x[s] = p.x * gain; y[s] = p.y * gain;
                drone += param ("hz") / sampleRate; drone -= std::floor (drone);
            }
    }

    std::array<Voice, 8> voices;
    std::shared_ptr<qla::Shape> current, pending;
    std::shared_ptr<const qla::Shape> shown;
    juce::SpinLock lock;
    bool fresh = false;
    std::array<juce::Point<float>, qla::maxSegments> from, to;
    std::array<float, qla::maxSegments> upTo {};
    size_t used = 0;
    std::array<double, 3> angle {};
    double sampleRate = 44100, drone = 0;
    std::atomic<bool> panic { false };
    juce::uint32 clock = 0;
};

class Editor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    explicit Editor (Draw& p) : AudioProcessorEditor (p), draw (p)
    {
        using namespace juce;
        look.setColourScheme (LookAndFeel_V4::getLightColourScheme());
        for (auto [id, colour] : { std::pair<int, Colour>
                 { Slider::rotarySliderFillColourId, paper }, { Slider::rotarySliderOutlineColourId, Colour (0x55000000) },
                 { Slider::thumbColourId, paper }, { Slider::textBoxTextColourId, paper }, { Slider::textBoxOutlineColourId, Colour (0) },
                 { Label::textColourId, paper }, { ComboBox::backgroundColourId, paper }, { ComboBox::textColourId, ink },
                 { ComboBox::arrowColourId, orange }, { PopupMenu::backgroundColourId, paper }, { PopupMenu::textColourId, ink },
                 { PopupMenu::highlightedBackgroundColourId, orange }, { PopupMenu::highlightedTextColourId, paper },
                 { TextEditor::backgroundColourId, paper }, { TextEditor::textColourId, ink }, { CaretComponent::caretColourId, ink },
                 { TextButton::buttonColourId, paper }, { TextButton::textColourOffId, ink },
                 { ToggleButton::textColourId, paper }, { ToggleButton::tickColourId, paper }, { ToggleButton::tickDisabledColourId, paper } })
            look.setColour (id, colour);
        setLookAndFeel (&look);

        shapes.addItemList ({ "Circle", "Square", "Star", "Heart", "Cube" }, 1);
        shapes.setTextWhenNothingSelected ("Shapes");
        shapes.onChange = [this] { if (shapes.getSelectedId() > 0) draw.setShape (qla::builtIn (shapes.getSelectedId() - 1)); };
        addAndMakeVisible (shapes);
        load.onClick = [this] { chooseFile(); };
        addAndMakeVisible (load);
        text.setTextToShowWhenEmpty ("Type words, press Enter", Colours::grey);
        text.onReturnKey = [this] { draw.setShape (qla::fromText (text.getText())); };
        addAndMakeVisible (text);

        const char* ids[] { "size", "turn", "flip", "spin", "attack", "release", "volume", "hz" };
        const char* names[] { "Size", "Turn", "Flip", "Spin", "Attack", "Release", "Volume", "Draw Hz" };
        for (int i = 0; i < 8; ++i)
        {
            knobs[i].setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
            knobs[i].setTextBoxStyle (Slider::TextBoxBelow, false, 62, 18);
            addAndMakeVisible (knobs[i]);
            links[i] = std::make_unique<APVTS::SliderAttachment> (p.apvts, ids[i], knobs[i]);
            labels[i].setText (names[i], dontSendNotification);
            labels[i].setJustificationType (Justification::centred);
            addAndMakeVisible (labels[i]);
        }
        addAndMakeVisible (always);
        alwaysLink = std::make_unique<APVTS::ButtonAttachment> (p.apvts, "always", always);
        setSize (620, 700);
        startTimerHz (30);
    }
    ~Editor() override { setLookAndFeel (nullptr); }

    bool isInterestedInFileDrag (const juce::StringArray& files) override { return files.size() == 1; }
    void filesDropped (const juce::StringArray& files, int, int) override { open (juce::File (files[0])); }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        g.fillAll (orange);
        g.setColour (paper);
        g.setFont (FontOptions (24.0f, Font::bold));
        g.drawText ("JustDraw", 14, 8, 200, 30, Justification::centredLeft);
        g.setFont (FontOptions (13.0f));
        g.drawText (message, 180, 8, getWidth() - 194, 30, Justification::centredRight);
        g.setColour (ink);
        g.fillRect (screen);

        const auto shape = draw.getShape();
        const float a = draw.displayAngle[0], b = draw.displayAngle[1], c = draw.displayAngle[2];
        const float half = 0.45f * (float) std::min (screen.getWidth(), screen.getHeight());
        const auto centre = screen.getCentre().toFloat();
        auto place = [&] (float x, float y, float z)
        {
            const float x1 = x * std::cos (a) + z * std::sin (a), z1 = z * std::cos (a) - x * std::sin (a),
                        y1 = y * std::cos (b) - z1 * std::sin (b);
            return Point<float> (centre.x + half * (x1 * std::cos (c) - y1 * std::sin (c)),
                                 centre.y - half * (x1 * std::sin (c) + y1 * std::cos (c)));
        };
        Path path;
        for (const auto& s : *shape)
        {
            path.startNewSubPath (place (s.ax, s.ay, s.az));
            path.lineTo (place (s.bx, s.by, s.bz));
        }
        g.setColour (orange);
        g.strokePath (path, PathStrokeType (1.6f));
    }

    void resized() override
    {
        shapes.setBounds (14, 46, 130, 28);
        load.setBounds (152, 46, 130, 28);
        text.setBounds (290, 46, getWidth() - 304, 28);
        screen = { 14, 82, getWidth() - 28, getHeight() - 82 - 150 };
        const int y = getHeight() - 142;
        for (int i = 0; i < 8; ++i)
        {
            labels[i].setBounds (8 + i * 76, y, 74, 18);
            knobs[i].setBounds (8 + i * 76, y + 18, 74, 86);
        }
        always.setBounds (14, getHeight() - 34, 220, 26);
    }

private:
    void chooseFile()
    {
        using namespace juce;
        chooser = std::make_unique<FileChooser> ("Pick a picture or 3D object", File(), "*.png;*.jpg;*.jpeg;*.gif;*.svg;*.obj");
        // A named local: the Windows compiler rejects building this inside a nested lambda's capture.
        const SafePointer<Editor> safe (this);
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [safe] (const FileChooser& c)
                              { if (safe != nullptr && c.getResult().existsAsFile()) safe.getComponent()->open (c.getResult()); });
    }

    void open (const juce::File& file)
    {
        auto shape = qla::fromFile (file);
        message = shape.empty() ? "Nothing to draw in that file" : file.getFileName();
        draw.setShape (std::move (shape));
        shapes.setSelectedId (0, juce::dontSendNotification);
        repaint();
    }
    void timerCallback() override { repaint (screen); }

    Draw& draw;
    juce::LookAndFeel_V4 look;
    juce::ComboBox shapes;
    juce::TextButton load { "Load picture / 3D" };
    juce::TextEditor text;
    juce::Slider knobs[8];
    juce::Label labels[8];
    juce::ToggleButton always { "Draw without notes" };
    std::unique_ptr<APVTS::SliderAttachment> links[8];
    std::unique_ptr<APVTS::ButtonAttachment> alwaysLink;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> screen;
    juce::String message { "Drop a file here, or play a note" };
};

juce::AudioProcessorEditor* Draw::createEditor() { return new Editor (*this); }

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Draw(); }
