// PureGlide MIDI: 12-TET MIDI in, retuned MPE out (member channels 2-16).
#include "Core.h"
#include "Editor.h"

namespace pg {

class MidiFxProcessor : public BaseProcessor
{
public:
    MidiFxProcessor() : BaseProcessor (BusesProperties(), false)
    {
        range = apvts.getRawParameterValue ("range");
        clearState();
    }

    bool isMidiEffect() const override { return true; }
    bool isBusesLayoutSupported (const BusesLayout&) const override { return true; }

    void prepareToPlay (double sr, int) override
    {
        sampleRate = sr;
        out.ensureSize (65536);
        clearState();
        needsSetup = true;
    }
    void reset() override { panic = true; }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        const int numSamples = audio.getNumSamples();
        audio.clear();
        out.clear();

        if (panic.exchange (false)) allOff (0);
        if (needsSetup || lastRange != (int) range->load()) sendSetup();

        auto it = midi.begin();
        int pos = 0;
        while (pos < numSamples)
        {
            // Apply every event due now before choosing a root, so a chord lands in one step.

            while (it != midi.end() && (*it).samplePosition <= pos)
            {
                handle ((*it).getMessage(), pos);
                ++it;
            }
            int next = std::min (numSamples, pos + 32);
            if (it != midi.end()) next = std::min (next, std::max (pos + 1, (*it).samplePosition));
            update (pos, (float) ((next - pos) / sampleRate));
            pos = next;
        }
        while (it != midi.end()) { handle ((*it).getMessage(), std::max (0, numSamples - 1)); ++it; }

        midi.swapWith (out);
    }

private:
    struct Voice
    {
        int note = -1, inChannel = 1, lastWheel = -1;
        bool keyDown = false, pending = false;
        float velocity = 0;
        juce::uint32 age = 0;
        Glide bend;
    };
    std::array<Voice, 15> voices;    // index 0 = MIDI channel 2

    void clearState()
    {
        voices = {};
        pedal.fill (false);
        finder.reset();
        clearDisplay();
    }

    void sendSetup()
    {
        // MPE Configuration Message: lower zone, 15 member channels, then per-note bend range.
        lastRange = (int) range->load();
        auto rpn = [this] (int ch, int number, int value)
        {
            out.addEvent (juce::MidiMessage::controllerEvent (ch, 101, 0), 0);
            out.addEvent (juce::MidiMessage::controllerEvent (ch, 100, number), 0);
            out.addEvent (juce::MidiMessage::controllerEvent (ch, 6, value), 0);
            out.addEvent (juce::MidiMessage::controllerEvent (ch, 38, 0), 0);
        };
        rpn (1, 6, 15);
        for (int ch = 2; ch <= 16; ++ch) rpn (ch, 0, lastRange);
        for (auto& v : voices) v.lastWheel = -1;
        needsSetup = false;
    }

    void release (size_t i, int pos)
    {
        auto& v = voices[i];
        if (v.note < 0) return;
        if (! v.pending) out.addEvent (juce::MidiMessage::noteOff ((int) i + 2, v.note), pos);
        displayOffset[(size_t) v.note] = std::numeric_limits<float>::quiet_NaN();
        v.note = -1;
        v.keyDown = v.pending = false;
        v.age = ++clock;
    }

    void allOff (int pos)
    {
        for (size_t i = 0; i < voices.size(); ++i) release (i, pos);
        pedal.fill (false);
        finder.reset();
    }

    void handle (const juce::MidiMessage& m, int pos)
    {
        const int ch = m.getChannel();

        if (m.isNoteOn())
        {
            for (size_t i = 0; i < voices.size(); ++i)          // retrigger
                if (voices[i].note == m.getNoteNumber()) release (i, pos);

            // Longest-free channel first; otherwise steal the oldest note.
            int pick = -1;
            for (int i = 0; i < 15; ++i)
                if (voices[(size_t) i].note < 0 && (pick < 0 || voices[(size_t) i].age < voices[(size_t) pick].age)) pick = i;
            if (pick < 0)
            {
                pick = 0;
                for (int i = 1; i < 15; ++i) if (voices[(size_t) i].age < voices[(size_t) pick].age) pick = i;
                release ((size_t) pick, pos);
            }
            auto& v = voices[(size_t) pick];
            v.note = m.getNoteNumber(); v.inChannel = ch; v.velocity = m.getFloatVelocity();
            v.keyDown = v.pending = true; v.age = ++clock; v.lastWheel = -1;
            finder.noteOn (v.note);
            return;
        }
        if (m.isNoteOff())
        {
            for (size_t i = 0; i < voices.size(); ++i)
                if (voices[i].note == m.getNoteNumber() && voices[i].inChannel == ch && voices[i].keyDown)
                {
                    voices[i].keyDown = false;
                    if (voices[i].pending) update (pos, 0);   // same-sample on/off
                    if (! pedal[(size_t) ch]) release (i, pos);
                    return;
                }
            return;
        }
        if (m.isSustainPedalOn()) { pedal[(size_t) ch] = true; return; }
        if (m.isSustainPedalOff())
        {
            pedal[(size_t) ch] = false;
            for (size_t i = 0; i < voices.size(); ++i)
                if (voices[i].note >= 0 && ! voices[i].keyDown && voices[i].inChannel == ch) release (i, pos);
            return;
        }
        if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            allOff (pos);
            out.addEvent (juce::MidiMessage::controllerEvent (1, m.getControllerNumber(), 0), pos);
            return;
        }
        if (ch > 0)    // wheel, CCs, pressure etc. apply to the whole zone via the master channel
        {
            auto copy = m;
            copy.setChannel (1);
            out.addEvent (copy, pos);
        }
        return;
    }

    void update (int pos, float seconds)
    {
        std::array<bool, 128> held {};
        for (auto& v : voices) if (v.note >= 0) held[(size_t) v.note] = true;
        const int root = findRoot (held);
        const float glideSeconds = *glide * 0.001f;

        for (size_t i = 0; i < voices.size(); ++i)
        {
            auto& v = voices[i];
            if (v.note < 0) continue;
            const float target = offsetFor (v.note, root);
            if (v.pending) v.bend.jump (target); else v.bend.setTarget (target);
            const float cents = v.bend.advance (v.pending ? 0.0f : seconds, glideSeconds, *shape > 0.5f);
            displayOffset[(size_t) v.note] = cents;

            const int wheel = juce::jlimit (0, 16383, 8192 + juce::roundToInt (cents / ((float) lastRange * 100.0f) * 8192.0f));
            if (wheel != v.lastWheel) { out.addEvent (juce::MidiMessage::pitchWheel ((int) i + 2, wheel), pos); v.lastWheel = wheel; }
            if (v.pending)
            {
                out.addEvent (juce::MidiMessage::noteOn ((int) i + 2, v.note, v.velocity), pos);
                v.pending = false;
            }
        }
    }

    std::atomic<float>* range {};
    std::atomic<bool> panic { false };
    std::array<bool, 17> pedal {};
    juce::MidiBuffer out;
    double sampleRate = 44100;
    juce::uint32 clock = 0;
    int lastRange = 48;
    bool needsSetup = true;
};

juce::AudioProcessorEditor* BaseProcessor::createEditor() { return new Editor (*this, false); }

} // namespace pg

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new pg::MidiFxProcessor(); }
