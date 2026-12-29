// PureGlide Synth: instrument with built-in dynamic just intonation.
#include "Core.h"
#include "Editor.h"
#include <juce_dsp/juce_dsp.h>

namespace pg {

class SynthProcessor : public BaseProcessor
{
public:
    SynthProcessor() : BaseProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true), true)
    {
        auto p = [this] (const char* id) { return apvts.getRawParameterValue (id); };
        wave = p ("wave"); unison = p ("unison"); spread = p ("spread"); cutoff = p ("cutoff"); res = p ("res");
        attack = p ("attack"); decay = p ("decay"); sustain = p ("sustain"); release = p ("release"); volume = p ("volume");
        targetMode = p ("target"); bendKnob = p ("bend"); bendRange = p ("bendrange");
        autoOn = p ("auto"); hold = p ("hold"); back = p ("back");
        clearDisplay();
    }

    bool isMidiEffect() const override { return false; }
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    double getTailLengthSeconds() const override { return 8.0; }

    void prepareToPlay (double sr, int) override
    {
        sampleRate = sr;
        for (auto& v : voices)
        {
            v = {};
            v.env.setSampleRate (sr);
            v.filter.prepare ({ sr, 32, 2 });
        }
        gain.reset (sr, 0.02);
        gain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (volume->load()));
        pedal = false; wheel = 0; resetBend(); finder.reset(); clearDisplay();
    }
    void reset() override { panic = true; }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        audio.clear();
        if (panic.exchange (false)) kill();
        gain.setTargetValue (juce::Decibels::decibelsToGain (volume->load()));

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
        gain.applyGain (audio, total);
        midi.clear();
    }

private:
    struct Voice
    {
        int note = -1;
        bool keyDown = false, held = false, fresh = false;   // held = key or pedal
        float velocity = 0;
        juce::uint32 age = 0;
        Glide bend;
        float bentSemis = 0;       // pitch bend, separate from the tuning slide
        juce::ADSR env;
        std::array<double, 7> phase {};
        juce::dsp::StateVariableTPTFilter<float> filter;
    };
    std::array<Voice, 16> voices;

    void kill()
    {
        for (auto& v : voices) { v.env.reset(); v.filter.reset(); v.note = -1; v.held = v.keyDown = false; }
        pedal = false; wheel = 0; resetBend(); finder.reset(); clearDisplay();
    }

    void letGo (Voice& v) { v.held = false; v.env.noteOff(); }

    void handle (const juce::MidiMessage& m)
    {
        if (m.isNoteOn())
        {
            const int n = m.getNoteNumber();
            for (auto& v : voices) if (v.note == n && v.held) letGo (v);

            // Prefer a silent voice, then the oldest releasing one, then the oldest.
            Voice* pick = nullptr;
            auto rank = [] (const Voice& v) { return v.note < 0 ? 0 : (! v.held ? 1 : 2); };
            for (auto& v : voices)
                if (pick == nullptr || rank (v) < rank (*pick) || (rank (v) == rank (*pick) && v.age < pick->age)) pick = &v;

            if (pick->note < 0)
            {
                pick->filter.reset();
                for (auto& ph : pick->phase) ph = random.nextDouble();
            }
            if (target == pick) target = nullptr;
            pick->bentSemis = 0;
            pick->note = n; pick->velocity = m.getFloatVelocity(); pick->age = ++clock;
            pick->keyDown = pick->held = pick->fresh = true;
            pick->env.setParameters ({ *attack, *decay, *sustain, *release });
            pick->env.noteOn();
            finder.noteOn (n);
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
            for (auto& v : voices) if (v.note >= 0 && v.held && ! v.keyDown) letGo (v);
        }
        else if (m.isPitchWheel()) wheel = juce::jlimit (-1.0f, 1.0f, (float) (m.getPitchWheelValue() - 8192) / 8191.0f);
        else if (m.isAllSoundOff()) kill();
        else if (m.isAllNotesOff()) { pedal = false; for (auto& v : voices) if (v.held) { v.keyDown = false; letGo (v); } }
    }

    void resetBend() { target = nullptr; lastInput = anchor = idle = 0; scale = 1; returning = false; }

    // With Auto return on, a bend that stops moving for "hold" slides back to zero over "back".
    // It bends again only if the control is pushed further, crosses over, or has been back at zero.
    float autoReturn (float input, float seconds)
    {
        const bool moved = std::abs (input - lastInput) > 1.0e-4f;
        lastInput = input;
        if (*autoOn < 0.5f || std::abs (input) < 0.001f
            || (returning && (input * anchor < 0 || std::abs (input) > std::abs (anchor) + 0.02f)))
        {
            returning = false; scale = 1; idle = 0;
            return input;
        }
        if (! returning)
        {
            idle = moved ? 0.0f : idle + seconds;
            if (idle < *hold * 0.001f) return input;
            returning = true; anchor = input;
        }
        const float time = *back * 0.001f;
        scale = time <= 0 ? 0.0f : std::max (0.0f, scale - seconds / time);
        return input * scale;
    }

    // The bent note is chosen when a bend starts and kept until the bend returns to zero.
    void chooseTarget (int choice, float amountNow)
    {
        if (std::abs (amountNow) < 0.001f || choice == 3) { target = nullptr; return; }
        if (target != nullptr && choice == targetChoice) return;
        targetChoice = choice;
        target = nullptr;
        for (auto& v : voices)
        {
            if (v.note < 0 || ! v.held) continue;
            if (target == nullptr
                || (choice == 0 && v.age > target->age)
                || (choice == 1 && v.note > target->note)
                || (choice == 2 && v.note < target->note))
                target = &v;
        }
    }

    static float blep (double t, double dt)
    {
        if (t < dt)       { const double x = t / dt;         return (float) (x + x - x * x - 1.0); }
        if (t > 1.0 - dt) { const double x = (t - 1.0) / dt; return (float) (x * x + x + x + 1.0); }
        return 0.0f;
    }
    static float osc (int type, double t, double dt)
    {
        switch (type)
        {
            case 0:  return (float) (2.0 * t - 1.0) - blep (t, dt);
            case 1:  return (t < 0.5 ? 1.0f : -1.0f) + blep (t, dt) - blep (std::fmod (t + 0.5, 1.0), dt);
            case 2:  return (float) (4.0 * std::abs (t - 0.5) - 1.0);
            default: return (float) std::sin (juce::MathConstants<double>::twoPi * t);
        }
    }

    void render (juce::AudioBuffer<float>& audio, int start, int num)
    {
        std::array<bool, 128> held {};
        for (auto& v : voices) if (v.note >= 0 && v.held) held[(size_t) v.note] = true;
        const int root = findRoot (held);

        const int type = (int) wave->load(), count = 1 + 2 * (int) unison->load();
        const float seconds = (float) (num / sampleRate);
        const float fc = std::min (cutoff->load(), (float) (sampleRate * 0.45));
        const float q = 0.707f + res->load() * 7.0f;

        const int choice = (int) targetMode->load();
        const float bendNow = autoReturn (juce::jlimit (-1.0f, 1.0f, wheel + bendKnob->load()), seconds);
        chooseTarget (choice, bendNow);
        const float follow = 1.0f - std::exp (-seconds / 0.005f);     // removes zipper noise

        clearDisplay();
        for (auto& v : voices)
        {
            if (v.note < 0) continue;
            if (v.held)      // releasing notes keep the pitch they had
            {
                const float tuned = offsetFor (v.note, root);
                if (v.fresh) v.bend.jump (tuned); else v.bend.setTarget (tuned);
            }
            const float cents = v.bend.advance (v.fresh ? 0.0f : seconds, *glide * 0.001f, *shape > 0.5f);
            v.fresh = false;
            if (v.held) displayOffset[(size_t) v.note] = cents;

            if (v.held)
            {
                const float goal = (choice == 3 || &v == target) ? bendNow * bendRange->load() : 0.0f;
                v.bentSemis += (goal - v.bentSemis) * follow;
            }
            const double semis = v.note - 69 + v.bentSemis + cents / 100.0;
            const double base = 440.0 * std::pow (2.0, semis / 12.0) / sampleRate;

            std::array<double, 7> inc {};
            std::array<float, 7> left {}, right {};
            for (int u = 0; u < count; ++u)
            {
                const float x = count == 1 ? 0.0f : (float) u / (float) (count - 1) * 2.0f - 1.0f;
                inc[(size_t) u] = std::min (0.49, base * std::pow (2.0, x * spread->load() / 1200.0));
                const float g = v.velocity * 0.5f / std::sqrt ((float) count);
                left[(size_t) u]  = g * std::sqrt (1.0f - 0.6f * x);
                right[(size_t) u] = g * std::sqrt (1.0f + 0.6f * x);
            }
            v.filter.setCutoffFrequency (fc);
            v.filter.setResonance (q);

            for (int s = start; s < start + num; ++s)
            {
                float l = 0, r = 0;
                for (int u = 0; u < count; ++u)
                {
                    auto& ph = v.phase[(size_t) u];
                    const float y = osc (type, ph, inc[(size_t) u]);
                    l += y * left[(size_t) u]; r += y * right[(size_t) u];
                    ph += inc[(size_t) u];
                    if (ph >= 1.0) ph -= 1.0;
                }
                const float e = v.env.getNextSample();
                audio.addSample (0, s, v.filter.processSample (0, l) * e);
                audio.addSample (1, s, v.filter.processSample (1, r) * e);
                if (! v.env.isActive()) { v.note = -1; v.held = v.keyDown = false; if (target == &v) target = nullptr; break; }
            }
        }
    }

    std::atomic<float>* wave {}; std::atomic<float>* unison {}; std::atomic<float>* spread {};
    std::atomic<float>* cutoff {}; std::atomic<float>* res {}; std::atomic<float>* attack {};
    std::atomic<float>* decay {}; std::atomic<float>* sustain {}; std::atomic<float>* release {}; std::atomic<float>* volume {};
    std::atomic<bool> panic { false };
    juce::SmoothedValue<float> gain;
    juce::Random random;
    double sampleRate = 44100;
    std::atomic<float>* targetMode {}; std::atomic<float>* bendKnob {}; std::atomic<float>* bendRange {};
    std::atomic<float>* autoOn {}; std::atomic<float>* hold {}; std::atomic<float>* back {};
    Voice* target = nullptr;
    float wheel = 0, lastInput = 0, anchor = 0, idle = 0, scale = 1;
    int targetChoice = 0;
    bool returning = false;
    bool pedal = false;
    juce::uint32 clock = 0;
};

juce::AudioProcessorEditor* BaseProcessor::createEditor() { return new Editor (*this, true); }

} // namespace pg

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new pg::SynthProcessor(); }
