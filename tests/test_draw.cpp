// Checks the file converters and that playing a note really draws the shape on X and Y.
#include <juce_audio_processors/juce_audio_processors.h>
#include "../src/Shapes.h"
#include <cstdio>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    int failures = 0;
    auto check = [&failures] (const char* what, bool ok) { std::printf ("%s: %s\n", what, ok ? "ok" : "FAIL"); if (! ok) ++failures; };

    for (int i = 0; i < 5; ++i) check ("built-in shape", ! qla::builtIn (i).empty());
    check ("text", ! qla::fromText ("QLA").empty());
    check ("obj triangle", qla::fromObj ("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/1 2/2 3/3\n").size() == 3);
    check ("bad obj", qla::fromObj ("v 0 0 0\nf 1 9 -7\nnonsense").empty());

    juce::TemporaryFile svg (".svg");
    svg.getFile().replaceWithText ("<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'><rect x='10' y='10' width='80' height='80'/></svg>");
    check ("svg file", ! qla::fromFile (svg.getFile()).empty());

    juce::Image image (juce::Image::RGB, 300, 300, true);
    {
        juce::Graphics g (image);
        g.fillAll (juce::Colours::white);
        g.setColour (juce::Colours::black);
        g.fillEllipse (50, 50, 200, 200);
    }
    const auto traced = qla::fromImage (image);
    bool round = traced.size() > 50;
    for (const auto& s : traced) round = round && std::abs (std::hypot (s.ax, s.ay) - 0.99f) < 0.06f;
    check ("picture of a disc traces a circle", round);
    check ("blank picture", qla::fromImage (juce::Image (juce::Image::RGB, 50, 50, true)).empty());

    std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
    p->prepareToPlay (48000, 4800);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
    auto save = [&] (const char* name)
    {
        if (argc < 2) return;
        juce::File file (juce::File (argv[1]).getChildFile (name));
        file.deleteFile();
        juce::FileOutputStream stream (file);
        juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream);
    };

    juce::AudioBuffer<float> audio (2, 4800);
    juce::MidiBuffer midi;
    p->processBlock (audio, midi);
    check ("silent without a note", audio.getMagnitude (0, 4800) == 0.0f);
    midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 127), 0);
    p->processBlock (audio, midi);
    midi.clear();
    p->processBlock (audio, midi);
    check ("note makes X and Y sound", audio.getMagnitude (0, 0, 4800) > 0.1f && audio.getMagnitude (1, 0, 4800) > 0.1f);
    bool finite = true;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 4800; ++i) finite = finite && std::isfinite (audio.getSample (ch, i)) && std::abs (audio.getSample (ch, i)) <= 1.0f;
    check ("within range", finite);
    save ("cube.png");

    juce::MemoryBlock state;
    p->getStateInformation (state);
    std::unique_ptr<juce::AudioProcessor> q (createPluginFilter());
    q->setStateInformation (state.getData(), (int) state.getSize());
    juce::MemoryBlock again;
    q->getStateInformation (again);
    check ("shape is saved with the project", state == again && state.getSize() > 200);

    std::printf (failures ? "JustDraw: %d failure(s)\n" : "JustDraw OK\n", failures);
    return failures != 0;
}
