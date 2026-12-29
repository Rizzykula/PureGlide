// Drives the built MIDI effect and checks the MPE stream it emits.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>
#include <map>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

static int failures = 0;
#define CHECK(x) do { if (! (x)) { std::printf ("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
    p->prepareToPlay (48000, 512);

    std::map<int, int> wheel, sounding;   // by channel
    int noteOns = 0;
    auto run = [&] (juce::MidiBuffer in)
    {
        juce::AudioBuffer<float> a (2, 512);
        p->processBlock (a, in);
        for (const auto meta : in)
        {
            const auto m = meta.getMessage();
            const int ch = m.getChannel();
            if (m.isPitchWheel()) wheel[ch] = m.getPitchWheelValue();
            if (m.isNoteOn()) { CHECK (ch >= 2 && wheel.count (ch)); CHECK (! sounding.count (ch)); sounding[ch] = m.getNoteNumber(); ++noteOns; }
            if (m.isNoteOff()) { CHECK (sounding[ch] == m.getNoteNumber()); sounding.erase (ch); }
        }
    };
    auto cents = [&] (int note)
    {
        for (auto [ch, n] : sounding) if (n == note) return (wheel[ch] - 8192) / 8192.0 * 4800.0;
        return 9999.0;
    };
    auto on = [] (int n) { return juce::MidiMessage::noteOn (1, n, (juce::uint8) 100); };
    auto off = [] (int n) { return juce::MidiMessage::noteOff (1, n); };
    auto pedal = [] (int v) { return juce::MidiMessage::controllerEvent (1, 64, v); };

    juce::MidiBuffer b;
    b.addEvent (on (64), 0); b.addEvent (on (67), 0); b.addEvent (on (72), 0);   // C major, 1st inversion
    run (b);
    CHECK (sounding.size() == 3);
    CHECK (std::abs (cents (72)) < 0.7);
    CHECK (std::abs (cents (64) + 13.69) < 0.7);
    CHECK (std::abs (cents (67) - 1.96) < 0.7);

    b.clear(); b.addEvent (pedal (127), 0); b.addEvent (off (64), 10); b.addEvent (off (67), 10); b.addEvent (off (72), 10);
    run (b);
    CHECK (sounding.size() == 3);                       // pedal holds them
    b.clear(); b.addEvent (pedal (0), 0); run (b);
    CHECK (sounding.empty());

    b.clear(); b.addEvent (on (60), 100); b.addEvent (off (60), 100); run (b);    // zero-length note
    CHECK (sounding.empty());

    b.clear(); for (int n = 40; n < 60; ++n) b.addEvent (on (n), n);              // more notes than channels
    run (b);
    CHECK (sounding.size() == 15);
    b.clear(); b.addEvent (juce::MidiMessage::allNotesOff (1), 0); run (b);
    CHECK (sounding.empty());

    std::printf (failures ? "%d failure(s)\n" : "MIDI effect OK (%d note-ons)\n", failures ? failures : noteOns);
    return failures != 0;
}
