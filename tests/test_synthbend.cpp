// Plays a C major chord into PureGlide Synth and checks which notes move when the wheel is pushed up.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 48000;
    const int size = 48000;
    int failures = 0;
    const int expected[4][3] = { { 60, 64, 69 }, { 60, 64, 69 }, { 62, 64, 67 }, { 62, 66, 69 } };

    for (int mode = 0; mode < 4; ++mode)
    {
        std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
        auto set = [&p] (const juce::String& name, float normalised)
        {
            for (auto* param : p->getParameters())
                if (param->getName (64) == name) param->setValueNotifyingHost (normalised);
        };
        set ("Bend which", (float) mode / 3.0f);
        set ("Wave", 1.0f);          // sine
        set ("Amount %", 0.0f);     // tuning off so the pitches are exact 12-TET
        set ("Glide ms", 0.0f);
        set ("Cutoff Hz", 1.0f);
        p->prepareToPlay (sr, size);

        juce::AudioBuffer<float> audio (2, size);
        juce::MidiBuffer midi;
        int i = 0;
        for (int n : { 60, 64, 67 }) midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), 100 * i++);
        p->processBlock (audio, midi);
        midi.clear();
        midi.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
        p->processBlock (audio, midi);

        // Single-frequency DFT over the second half of the bent block.
        auto power = [&] (int note)
        {
            const double w = juce::MathConstants<double>::twoPi * 440.0 * std::pow (2.0, (note - 69) / 12.0) / sr;
            double re = 0, im = 0;
            for (int s = size / 2; s < size; ++s)
            {
                const double x = audio.getSample (0, s);
                re += x * std::cos (w * s); im += x * std::sin (w * s);
            }
            return std::hypot (re, im) / (size / 2);
        };
        std::printf ("mode %d:", mode);
        for (int n : { 60, 62, 64, 66, 67, 69 })
        {
            const bool present = power (n) > 0.03;
            const bool wanted = n == expected[mode][0] || n == expected[mode][1] || n == expected[mode][2];
            if (present) std::printf (" %d", n);
            if (present != wanted) ++failures;
        }
        std::printf ("\n");
    }
    // Auto return: the wheel stays up, but the note comes back, and only a new push bends again.
    {
        std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
        for (auto* param : p->getParameters())
        {
            const auto name = param->getName (64);
            if (name == "Cutoff Hz" || name == "Wave" || name == "Auto return") param->setValueNotifyingHost (1.0f);
            if (name == "Amount %" || name == "Glide ms") param->setValueNotifyingHost (0.0f);
        }
        p->prepareToPlay (sr, size);
        juce::AudioBuffer<float> audio (2, size);
        auto run = [&] (std::initializer_list<juce::MidiMessage> messages)
        {
            juce::MidiBuffer midi;
            for (const auto& m : messages) midi.addEvent (m, 0);
            p->processBlock (audio, midi);
        };
        auto level = [&] (int note)     // over the last half second
        {
            const double w = juce::MathConstants<double>::twoPi * 440.0 * std::pow (2.0, (note - 69) / 12.0) / sr;
            double re = 0, im = 0;
            for (int s = size / 2; s < size; ++s)
            {
                const double x = audio.getSample (0, s);
                re += x * std::cos (w * s); im += x * std::sin (w * s);
            }
            return std::hypot (re, im) / (size / 2);
        };
        auto check = [&] (const char* what, bool bent)
        {
            const bool ok = bent ? level (69) > 0.03 : (level (67) > 0.03 && level (69) < 0.03);
            std::printf ("auto return, %s: %s\n", what, ok ? "ok" : "FAIL");
            if (! ok) ++failures;
        };
        using M = juce::MidiMessage;
        run ({ M::noteOn (1, 67, (juce::uint8) 100) });
        run ({ M::pitchWheel (1, 16383) });  check ("returns while wheel is held", false);
        run ({ M::pitchWheel (1, 12000) });  check ("easing the wheel down does not re-bend", false);
        run ({ M::pitchWheel (1, 8192) });
        for (auto* param : p->getParameters())      // long hold, so the next bend is audible
            if (param->getName (64) == "Hold ms") param->setValueNotifyingHost (1.0f);
        run ({ M::pitchWheel (1, 16383) });  check ("a new push bends again", true);
    }

    std::printf (failures ? "synth bend: %d failure(s)\n" : "synth bend OK\n", failures);
    return failures != 0;
}
