// Parameter layout and the held-note / retuning state shared by both plugins.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Tuning.h"

namespace pg {

static const juce::StringArray noteNames { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
static const juce::StringArray intervalNames { "Root","min 2","Maj 2","min 3","Maj 3","P4","Tritone","P5","min 6","Maj 6","min 7","Maj 7" };

inline juce::AudioProcessorValueTreeState::ParameterLayout makeLayout (bool synth)
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto f = [&l] (const String& id, const String& name, NormalisableRange<float> r, float def)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def)); };
    auto c = [&l] (const String& id, const String& name, StringArray items, int def)
    { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };

    c ("mode", "Root mode", { "Chord", "Lowest note", "Most played", "Fixed key" }, 0);
    c ("key", "Fixed key", noteNames, 0);
    f ("amount", "Amount %", { 0, 100, 0.1f }, 100);
    f ("glide", "Glide ms", { 0, 2000, 1, 0.4f }, 60);
    c ("shape", "Glide shape", { "Linear", "Smooth" }, 1);
    for (int i = 0; i < 12; ++i)
        f ("detune" + String (i), intervalNames[i] + " cents", { -100, 100, 0.01f }, 0);

    if (synth)
    {
        c ("wave", "Wave", { "Saw", "Square", "Triangle", "Sine" }, 0);
        c ("unison", "Unison", { "1", "3", "5", "7" }, 0);
        f ("spread", "Spread cents", { 0, 40, 0.1f }, 8);
        f ("cutoff", "Cutoff Hz", { 40, 18000, 1, 0.3f }, 6000);
        f ("res", "Resonance", { 0, 1, 0.01f }, 0.15f);
        f ("attack", "Attack s", { 0.001f, 5, 0.001f, 0.35f }, 0.01f);
        f ("decay", "Decay s", { 0.001f, 5, 0.001f, 0.35f }, 0.3f);
        f ("sustain", "Sustain", { 0, 1, 0.01f }, 0.8f);
        f ("release", "Release s", { 0.005f, 8, 0.001f, 0.35f }, 0.3f);
        f ("volume", "Volume dB", { -48, 6, 0.1f }, -10);
        c ("target", "Bend which", { "Last note", "Highest note", "Lowest note", "All notes" }, 0);
        f ("bend", "Bend", { -1, 1, 0.001f }, 0);
        f ("bendrange", "Bend semitones", { 1, 24, 1 }, 2);
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "auto", 1 }, "Auto return", false));
        f ("hold", "Hold ms", { 0, 2000, 1, 0.4f }, 150);
        f ("back", "Return ms", { 0, 3000, 1, 0.4f }, 250);
    }
    else
        f ("range", "MPE bend range", { 2, 96, 1 }, 48);

    return l;
}

class BaseProcessor : public juce::AudioProcessor
{
public:
    BaseProcessor (const BusesProperties& buses, bool synth)
        : AudioProcessor (buses), apvts (*this, nullptr, "state", makeLayout (synth))
    {
        mode = apvts.getRawParameterValue ("mode");     key = apvts.getRawParameterValue ("key");
        amount = apvts.getRawParameterValue ("amount"); glide = apvts.getRawParameterValue ("glide");
        shape = apvts.getRawParameterValue ("shape");
        for (int i = 0; i < 12; ++i) detune[(size_t) i] = apvts.getRawParameterValue ("detune" + juce::String (i));
        loadPreset (0);
    }

    // Message thread only.
    bool setRatio (int i, const juce::String& text)
    {
        float cents = 0;
        if (! parseRatio (text.toStdString(), cents)) return false;
        ratioCents[(size_t) i] = cents;
        apvts.state.setProperty ("ratio" + juce::String (i), text, nullptr);
        return true;
    }
    juce::String getRatio (int i) const { return apvts.state.getProperty ("ratio" + juce::String (i)).toString(); }
    void loadPreset (int p)
    {
        for (int i = 0; i < 12; ++i) setRatio (i, presets()[(size_t) p].ratios[(size_t) i]);
    }

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
    }
    void setStateInformation (const void* data, int size) override
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
        for (int i = 0; i < 12; ++i)
            if (! setRatio (i, getRatio (i))) setRatio (i, presets()[0].ratios[(size_t) i]);
    }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return JucePlugin_ProducesMidiOutput; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void releaseResources() override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<int> displayRoot { 0 };
    std::array<std::atomic<float>, 128> displayOffset {};   // NaN = not sounding

protected:
    float offsetFor (int note, int root) const
    {
        Table r, d;
        for (size_t i = 0; i < 12; ++i) { r[i] = ratioCents[i]; d[i] = *detune[i]; }
        return offsetCents (note, root, r, d, *amount * 0.01f);
    }
    int findRoot (const std::array<bool, 128>& held)
    {
        const int r = finder.find (held, (RootMode) (int) mode->load(), (int) key->load());
        displayRoot = r;
        return r;
    }
    void clearDisplay() { for (auto& v : displayOffset) v = std::numeric_limits<float>::quiet_NaN(); }

    RootFinder finder;
    std::atomic<float>* mode {}; std::atomic<float>* key {}; std::atomic<float>* amount {};
    std::atomic<float>* glide {}; std::atomic<float>* shape {};
    std::array<std::atomic<float>*, 12> detune {};
    std::array<std::atomic<float>, 12> ratioCents {};
};

} // namespace pg
