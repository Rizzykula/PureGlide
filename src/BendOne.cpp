// BendOne: a small synth whose pitch bend can move a single note of a chord.
#include <juce_audio_utils/juce_audio_utils.h>

namespace {

juce::AudioProcessorValueTreeState::ParameterLayout layout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto f = [&l] (const char* id, const char* name, NormalisableRange<float> r, float def)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def)); };
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "target", 1 }, "Bend which",
                                                   StringArray { "Last note", "Highest note", "Lowest note", "All notes" }, 0));
    f ("bend", "Bend", { -1, 1, 0.001f }, 0);
    f ("range", "Range semitones", { 1, 24, 1 }, 2);
    f ("smooth", "Smooth ms", { 0, 1000, 1, 0.4f }, 20);
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "wave", 1 }, "Wave",
                                                   StringArray { "Saw", "Square", "Sine" }, 0));
    f ("attack", "Attack s", { 0.001f, 3, 0.001f, 0.35f }, 0.01f);
    f ("release", "Release s", { 0.005f, 5, 0.001f, 0.35f }, 0.3f);
    f ("volume", "Volume dB", { -48, 6, 0.1f }, -12);
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "auto", 1 }, "Auto return", false));
    f ("hold", "Hold ms", { 0, 2000, 1, 0.4f }, 150);
    f ("back", "Return ms", { 0, 3000, 1, 0.4f }, 250);
    return l;
}

class BendOne : public juce::AudioProcessor
{
public:
    BendOne() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
                apvts (*this, nullptr, "state", layout()) {}

    void prepareToPlay (double sr, int) override
    {
        sampleRate = sr;
        for (auto& v : voices) { v = {}; v.env.setSampleRate (sr); }
        target = nullptr; wheel = 0; pedal = false;
        resetReturn();
    }
    void releaseResources() override {}
    void reset() override { panic = true; }
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        audio.clear();
        if (panic.exchange (false)) kill();

        const int total = audio.getNumSamples();
        auto it = midi.begin();
        int pos = 0;
        while (pos < total)
        {
            while (it != midi.end() && (*it).samplePosition <= pos) { handle ((*it).getMessage()); ++it; }
            int next = std::min (total, pos + 32);
            if (it != midi.end()) next = std::min (next, std::max (pos + 1, (*it).samplePosition));
            render (audio, pos, next - pos);
            pos = next;
        }
        while (it != midi.end()) { handle ((*it).getMessage()); ++it; }
        audio.copyFrom (1, 0, audio, 0, 0, total);
        midi.clear();
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "BendOne"; }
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
        if (xml != nullptr && xml->hasTagName (apvts.state.getType())) apvts.replaceState (juce::ValueTree::fromXml (*xml));
    }

    juce::AudioProcessorValueTreeState apvts;

private:
    struct Voice
    {
        int note = -1;
        bool keyDown = false, held = false;    // held = key or sustain pedal
        juce::uint32 age = 0;
        float velocity = 0, semis = 0;
        double phase = 0;
        juce::ADSR env;
    };

    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    void kill()
    {
        for (auto& v : voices) { v.env.reset(); v.note = -1; v.held = v.keyDown = false; }
        target = nullptr; wheel = 0; pedal = false;
        resetReturn();
    }

    void letGo (Voice& v) { v.held = false; v.env.noteOff(); }

    void handle (const juce::MidiMessage& m)
    {
        if (m.isNoteOn())
        {
            for (auto& v : voices) if (v.note == m.getNoteNumber() && v.held) letGo (v);
            Voice* pick = nullptr;
            auto rank = [] (const Voice& v) { return v.note < 0 ? 0 : (! v.held ? 1 : 2); };
            for (auto& v : voices)
                if (pick == nullptr || rank (v) < rank (*pick) || (rank (v) == rank (*pick) && v.age < pick->age)) pick = &v;
            if (target == pick) target = nullptr;
            pick->note = m.getNoteNumber(); pick->velocity = m.getFloatVelocity(); pick->age = ++clock;
            pick->keyDown = pick->held = true; pick->semis = 0;
            pick->env.setParameters ({ param ("attack"), 0.1f, 1.0f, param ("release") });
            pick->env.noteOn();
        }
        else if (m.isNoteOff())
        {
            for (auto& v : voices)
                if (v.note == m.getNoteNumber() && v.keyDown) { v.keyDown = false; if (! pedal) letGo (v); }
        }
        else if (m.isSustainPedalOn()) pedal = true;
        else if (m.isSustainPedalOff())
        {
            pedal = false;
            for (auto& v : voices) if (v.held && ! v.keyDown) letGo (v);
        }
        else if (m.isPitchWheel()) wheel = juce::jlimit (-1.0f, 1.0f, (float) (m.getPitchWheelValue() - 8192) / 8191.0f);
        else if (m.isAllSoundOff()) kill();
        else if (m.isAllNotesOff()) { pedal = false; for (auto& v : voices) if (v.held) { v.keyDown = false; letGo (v); } }
    }

    void resetReturn() { lastInput = anchor = idle = 0; amount = 1; returning = false; }

    // With Auto return on, a bend that stops moving for "hold" slides back to zero over "back".
    // It bends again only if the control is pushed further, crosses over, or has been back at zero.
    float autoReturn (float input, float seconds)
    {
        const bool moved = std::abs (input - lastInput) > 1.0e-4f;
        lastInput = input;
        if (param ("auto") < 0.5f || std::abs (input) < 0.001f
            || (returning && (input * anchor < 0 || std::abs (input) > std::abs (anchor) + 0.02f)))
        {
            returning = false; amount = 1; idle = 0;
            return input;
        }
        if (! returning)
        {
            idle = moved ? 0.0f : idle + seconds;
            if (idle < param ("hold") * 0.001f) return input;
            returning = true; anchor = input;
        }
        const float time = param ("back") * 0.001f;
        amount = time <= 0 ? 0.0f : std::max (0.0f, amount - seconds / time);
        return input * amount;
    }

    // The bent note is chosen when a bend starts and kept until the bend returns to zero.
    void chooseTarget (int mode, float bend)
    {
        if (std::abs (bend) < 0.001f || mode == 3) { target = nullptr; return; }
        if (target != nullptr && mode == targetMode) return;
        targetMode = mode;
        target = nullptr;
        for (auto& v : voices)
        {
            if (v.note < 0 || ! v.held) continue;
            if (target == nullptr
                || (mode == 0 && v.age > target->age)
                || (mode == 1 && v.note > target->note)
                || (mode == 2 && v.note < target->note))
                target = &v;
        }
    }

    static float blep (double t, double dt)
    {
        if (t < dt)       { const double x = t / dt;         return (float) (x + x - x * x - 1.0); }
        if (t > 1.0 - dt) { const double x = (t - 1.0) / dt; return (float) (x * x + x + x + 1.0); }
        return 0.0f;
    }

    void render (juce::AudioBuffer<float>& audio, int start, int num)
    {
        const int mode = (int) param ("target"), wave = (int) param ("wave");
        const float bend = autoReturn (juce::jlimit (-1.0f, 1.0f, wheel + param ("bend")), (float) (num / sampleRate));
        chooseTarget (mode, bend);

        const float smooth = param ("smooth") * 0.001f;
        const float k = smooth <= 0 ? 1.0f : 1.0f - std::exp (-(float) (num / sampleRate) / (smooth * 0.25f));
        const float level = juce::Decibels::decibelsToGain (param ("volume"));
        auto* out = audio.getWritePointer (0);

        for (auto& v : voices)
        {
            if (v.note < 0) continue;
            if (v.held)    // released notes keep their pitch while they fade
            {
                const float goal = (mode == 3 || &v == target) ? bend * param ("range") : 0.0f;
                v.semis += (goal - v.semis) * k;
            }
            const double dt = std::min (0.49, 440.0 * std::pow (2.0, (v.note - 69 + v.semis) / 12.0) / sampleRate);
            for (int s = start; s < start + num; ++s)
            {
                const double t = v.phase;
                float y;
                if (wave == 0)      y = (float) (2.0 * t - 1.0) - blep (t, dt);
                else if (wave == 1) y = (t < 0.5 ? 1.0f : -1.0f) + blep (t, dt) - blep (std::fmod (t + 0.5, 1.0), dt);
                else                y = (float) std::sin (juce::MathConstants<double>::twoPi * t);
                out[s] += y * v.env.getNextSample() * v.velocity * level;
                v.phase += dt;
                if (v.phase >= 1.0) v.phase -= 1.0;
                if (! v.env.isActive())
                {
                    v.note = -1; v.held = v.keyDown = false;
                    if (target == &v) target = nullptr;
                    break;
                }
            }
        }
    }

    std::array<Voice, 16> voices;
    Voice* target = nullptr;
    std::atomic<bool> panic { false };
    double sampleRate = 44100;
    float wheel = 0;
    float lastInput = 0, anchor = 0, idle = 0, amount = 1;
    int targetMode = 0;
    bool returning = false;
    bool pedal = false;
    juce::uint32 clock = 0;
};

class Editor : public juce::AudioProcessorEditor
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    explicit Editor (BendOne& p) : AudioProcessorEditor (p)
    {
        const char* ids[] { "target", "wave", "bend", "range", "smooth", "attack", "release", "volume", "hold", "back" };
        const char* names[] { "Bend which", "Wave", "Bend", "Range", "Smooth ms", "Attack", "Release", "Volume", "Hold ms", "Return ms" };
        for (int i = 0; i < 10; ++i)
        {
            auto* label = labels.add (new juce::Label ({}, names[i]));
            label->setJustificationType (juce::Justification::centred);
            addAndMakeVisible (label);
            if (i < 2)
            {
                boxes[i].addItemList (static_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (ids[i]))->choices, 1);
                addAndMakeVisible (boxes[i]);
                boxLinks.add (new APVTS::ComboBoxAttachment (p.apvts, ids[i], boxes[i]));
            }
            else
            {
                auto* s = knobs.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow));
                addAndMakeVisible (s);
                knobLinks.add (new APVTS::SliderAttachment (p.apvts, ids[i], *s));
            }
        }
        // Like a pitch wheel, the on-screen knob springs back when you let go.
        knobs[0]->onDragEnd = [this] { knobs[0]->setValue (0.0, juce::sendNotificationSync); };
        addAndMakeVisible (autoButton);
        autoLink = std::make_unique<APVTS::ButtonAttachment> (p.apvts, "auto", autoButton);
        setSize (796, 220);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff181a22));
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText ("BendOne", 16, 8, 200, 30, juce::Justification::centredLeft);
    }
    void resized() override
    {
        for (int i = 0; i < 2; ++i)
        {
            labels[i]->setBounds (240 + i * 175, 6, 165, 18);
            boxes[i].setBounds (240 + i * 175, 26, 165, 24);
        }
        for (int i = 0; i < 8; ++i)
        {
            labels[i + 2]->setBounds (6 + i * 98, 76, 96, 18);
            knobs[i]->setBounds (6 + i * 98, 96, 96, 108);
        }
        autoButton.setBounds (600, 26, 150, 24);
    }
private:
    juce::OwnedArray<juce::Label> labels;
    juce::ComboBox boxes[2];
    juce::ToggleButton autoButton { "Auto return" };
    std::unique_ptr<APVTS::ButtonAttachment> autoLink;
    juce::OwnedArray<juce::Slider> knobs;
    juce::OwnedArray<APVTS::ComboBoxAttachment> boxLinks;
    juce::OwnedArray<APVTS::SliderAttachment> knobLinks;
};

juce::AudioProcessorEditor* BendOne::createEditor() { return new Editor (*this); }

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BendOne(); }
