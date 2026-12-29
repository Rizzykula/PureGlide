// Checks that JustScope leaves audio untouched and draws every view. Pass a folder to save pictures.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
    p->prepareToPlay (48000, 800);
    int failures = 0, t = 0;
    const char* views[] { "shape", "xy", "goniometer", "waveform", "spectrum" };

    for (int view = 0; view < 5; ++view)
    {
        for (auto* param : p->getParameters())
            if (param->getName (64) == "View") param->setValueNotifyingHost ((float) view / 4.0f);
        std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
        juce::Image picture;
        for (int frame = 0; frame < 12; ++frame)
        {
            juce::AudioBuffer<float> audio (2, 800);
            for (int i = 0; i < 800; ++i, ++t)      // a just major chord, slightly different per side
            {
                const double a = juce::MathConstants<double>::twoPi * 220.0 * t / 48000.0;
                audio.setSample (0, i, (float) (0.2 * (std::sin (a) + std::sin (1.25 * a) + std::sin (1.5 * a))));
                audio.setSample (1, i, (float) (0.2 * (std::cos (a) + std::sin (1.25 * a) + std::cos (1.5 * a))));
            }
            juce::AudioBuffer<float> before (audio);
            juce::MidiBuffer midi;
            p->processBlock (audio, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 800; ++i)
                    if (audio.getSample (ch, i) != before.getSample (ch, i)) ++failures;
            picture = editor->createComponentSnapshot (editor->getLocalBounds());
        }
        int lit = 0;      // orange pixels inside the dark screen
        for (int y = 60; y < 560; ++y)
            for (int x = 20; x < 600; ++x)
                if (picture.getPixelAt (x, y).getRed() > 150) ++lit;
        std::printf ("%s: %d lit pixels\n", views[view], lit);
        if (lit < 500) ++failures;
        if (argc > 1)
        {
            juce::File file (juce::File (argv[1]).getChildFile (juce::String (views[view]) + ".png"));
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (picture, stream);
        }
    }
    {   // Full screen covers the display, keeps drawing, and Esc brings it back.
        std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
        editor->addToDesktop (0);
        editor->setVisible (true);
        auto& desktop = juce::Desktop::getInstance();
        const int before = desktop.getNumComponents();
        for (auto* child : editor->getChildren())
            if (auto* button = dynamic_cast<juce::TextButton*> (child))
                if (button->getButtonText() == "Full screen") button->onClick();
        const bool opened = desktop.getNumComponents() == before + 1;
        std::printf ("full screen opens: %s\n", opened ? "ok" : "FAIL");
        if (! opened) ++failures;
        else
        {
            auto* view = desktop.getComponent (before);
            const auto area = desktop.getDisplays().getPrimaryDisplay()->totalArea;
            const bool fills = view->getWidth() == area.getWidth() && view->getHeight() == area.getHeight();
            view->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            const bool closed = desktop.getNumComponents() == before && view->getParentComponent() == editor.get();
            std::printf ("fills the display: %s, Esc returns: %s\n", fills ? "ok" : "FAIL", closed ? "ok" : "FAIL");
            if (! fills || ! closed) ++failures;
        }
    }

    std::printf (failures ? "JustScope: %d failure(s)\n" : "JustScope OK\n", failures);
    return failures != 0;
}
