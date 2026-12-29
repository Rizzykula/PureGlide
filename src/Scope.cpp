// JustScope: a pass-through effect that draws the audio like an oscilloscope.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

namespace {

constexpr int ringSize = 1 << 15, mask = ringSize - 1, fftOrder = 11, fftSize = 1 << fftOrder;
const juce::Colour orange { 0xfffc6220 }, paper { 0xfff3efe6 }, ink { 0xff121212 };

juce::AudioProcessorValueTreeState::ParameterLayout layout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto c = [&l] (const char* id, const char* name, StringArray items)
    { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, 0)); };
    auto f = [&l] (const char* id, const char* name, NormalisableRange<float> r, float def)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def)); };
    c ("mode", "View", { "Shape", "XY stereo", "Goniometer", "Waveform", "Spectrum" });
    c ("colour", "Colors", { "Orange on black", "White on orange", "Orange on white", "Green phosphor" });
    f ("zoom", "Zoom", { 0.2f, 8, 0.01f, 0.4f }, 1.5f);
    f ("trail", "Trail", { 0, 0.97f, 0.01f }, 0.7f);
    f ("line", "Line", { 0.5f, 5, 0.1f }, 1.6f);
    f ("delay", "Shape delay ms", { 0.1f, 20, 0.01f, 0.4f }, 1.0f);
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "freeze", 1 }, "Freeze", false));
    return l;
}

class Scope : public juce::AudioProcessor
{
public:
    Scope() : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                               .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              apvts (*this, nullptr, "state", layout()) {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto out = l.getMainOutputChannelSet();
        return out == l.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }
    void prepareToPlay (double sr, int) override { sampleRate = sr; }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override
    {
        if (audio.getNumChannels() == 0) return;
        const auto* l = audio.getReadPointer (0);
        const auto* r = audio.getReadPointer (audio.getNumChannels() > 1 ? 1 : 0);
        auto w = written.load (std::memory_order_relaxed);
        for (int i = 0; i < audio.getNumSamples(); ++i, ++w)     // audio is only read, never changed
        {
            left[(size_t) (w & mask)].store (l[i], std::memory_order_relaxed);
            right[(size_t) (w & mask)].store (r[i], std::memory_order_relaxed);
        }
        written.store (w, std::memory_order_release);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "JustScope"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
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
    std::array<std::atomic<float>, ringSize> left {}, right {};
    std::atomic<juce::int64> written { 0 };
    std::atomic<double> sampleRate { 44100 };
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
    using APVTS = juce::AudioProcessorValueTreeState;
public:
    explicit Editor (Scope& p) : AudioProcessorEditor (p), scope (p)
    {
        using namespace juce;
        look.setColourScheme (LookAndFeel_V4::getLightColourScheme());
        for (auto [id, colour] : { std::pair<int, Colour>
                 { Slider::trackColourId, paper }, { Slider::thumbColourId, paper }, { Slider::backgroundColourId, Colour (0x55000000) },
                 { Slider::textBoxTextColourId, paper }, { Slider::textBoxOutlineColourId, Colour (0) },
                 { Label::textColourId, paper }, { ComboBox::backgroundColourId, paper }, { ComboBox::textColourId, ink },
                 { ComboBox::arrowColourId, orange }, { PopupMenu::backgroundColourId, paper }, { PopupMenu::textColourId, ink },
                 { TextButton::buttonColourId, paper }, { TextButton::textColourOffId, ink },
                 { PopupMenu::highlightedBackgroundColourId, orange }, { PopupMenu::highlightedTextColourId, paper },
                 { ToggleButton::textColourId, paper }, { ToggleButton::tickColourId, paper }, { ToggleButton::tickDisabledColourId, paper } })
            look.setColour (id, colour);
        setLookAndFeel (&look);

        const char* boxIds[] { "mode", "colour" };
        for (int i = 0; i < 2; ++i)
        {
            boxes[i].addItemList (static_cast<AudioParameterChoice*> (p.apvts.getParameter (boxIds[i]))->choices, 1);
            addAndMakeVisible (boxes[i]);
            boxLinks[i] = std::make_unique<APVTS::ComboBoxAttachment> (p.apvts, boxIds[i], boxes[i]);
        }
        const char* ids[] { "zoom", "trail", "line", "delay" };
        const char* names[] { "Zoom", "Trail", "Line", "Delay ms" };
        for (int i = 0; i < 4; ++i)
        {
            sliders[i].setSliderStyle (Slider::LinearHorizontal);
            sliders[i].setTextBoxStyle (Slider::TextBoxRight, false, 46, 20);
            addAndMakeVisible (sliders[i]);
            links[i] = std::make_unique<APVTS::SliderAttachment> (p.apvts, ids[i], sliders[i]);
            labels[i].setText (names[i], dontSendNotification);
            addAndMakeVisible (labels[i]);
        }
        addAndMakeVisible (view);
        view.onPaint = [this] (juce::Graphics& g) { paintScreen (g, view.getLocalBounds()); };
        view.onResize = [this] { fitTrace(); };
        view.onToggle = [this] { setFullScreen (! view.isOnDesktop()); };
        view.onExit = [this] { setFullScreen (false); };
        fullScreen.onClick = [this] { setFullScreen (true); };
        addAndMakeVisible (fullScreen);
        addAndMakeVisible (freeze);
        freezeLink = std::make_unique<APVTS::ButtonAttachment> (p.apvts, "freeze", freeze);

        setResizable (true, true);
        setResizeLimits (480, 420, 1600, 1200);
        setSize (620, 660);
        readPos = scope.written.load();
        startTimerHz (60);
    }
    ~Editor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        g.fillAll (orange);
        g.setColour (paper);
        g.setFont (FontOptions (24.0f, Font::bold));
        g.drawText ("JustScope", 14, 8, 200, 30, Justification::centredLeft);
        if (view.isOnDesktop())
        {
            g.setFont (FontOptions (15.0f));
            g.drawText ("Showing full screen. Press Esc or double-click it to return.", screen, Justification::centred);
        }
    }

    void paintScreen (juce::Graphics& g, juce::Rectangle<int> area)
    {
        using namespace juce;
        const int theme = (int) param ("colour");
        const Colour back = theme == 1 ? orange : theme == 2 ? paper : theme == 3 ? Colour (0xff04130a) : ink;
        const Colour beam = theme == 1 ? paper : theme == 3 ? Colour (0xff6dff9a) : orange;
        g.setColour (back);
        g.fillRect (area);
        g.setColour (beam.withAlpha (0.18f));
        g.drawHorizontalLine (area.getCentreY(), (float) area.getX(), (float) area.getRight());
        g.drawVerticalLine (area.getCentreX(), (float) area.getY(), (float) area.getBottom());

        if (param ("freeze") < 0.5f) draw (beam);
        g.setOpacity (1.0f);       // images inherit the current alpha
        g.drawImageAt (trace, area.getX(), area.getY());
    }

    void resized() override
    {
        boxes[0].setBounds (getWidth() - 344, 11, 150, 26);
        boxes[1].setBounds (getWidth() - 184, 11, 170, 26);
        screen = { 14, 46, getWidth() - 28, getHeight() - 46 - 78 };
        if (! view.isOnDesktop()) view.setBounds (screen);
        const int y = getHeight() - 70, half = (getWidth() - 100) / 2;
        for (int i = 0; i < 4; ++i)
        {
            const int x = 14 + (i % 2) * half, row = y + (i / 2) * 30;
            labels[i].setBounds (x, row, 70, 24);
            sliders[i].setBounds (x + 70, row, half - 80, 24);
        }
        freeze.setBounds (getWidth() - 86, y, 80, 26);
        fullScreen.setBounds (getWidth() - 92, y + 30, 80, 26);
    }

private:
    // The drawing surface. It lives in the plugin window, or on the desktop when full screen.
    struct View : juce::Component
    {
        std::function<void (juce::Graphics&)> onPaint;
        std::function<void()> onResize, onToggle, onExit;
        View() { setOpaque (true); setWantsKeyboardFocus (true); }
        void paint (juce::Graphics& g) override { onPaint (g); }
        void resized() override { onResize(); }
        void mouseDoubleClick (const juce::MouseEvent&) override { onToggle(); }
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key != juce::KeyPress::escapeKey || ! isOnDesktop()) return false;
            onExit();
            return true;
        }
        void userTriedToCloseWindow() override { onExit(); }
    };

    void setFullScreen (bool on)
    {
        if (on == view.isOnDesktop()) return;
        if (on)
        {
            const auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto* display = displays.getDisplayForRect (getScreenBounds());
            if (display == nullptr) display = displays.getPrimaryDisplay();
            if (display == nullptr) return;
            removeChildComponent (&view);
            view.addToDesktop (juce::ComponentPeer::windowAppearsOnTaskbar);
            view.setBounds (display->totalArea);
            view.setAlwaysOnTop (true);
            view.setVisible (true);
            view.toFront (true);
            view.grabKeyboardFocus();
        }
        else
        {
            view.removeFromDesktop();
            view.setAlwaysOnTop (false);
            addAndMakeVisible (view);
            view.setBounds (screen);
        }
        repaint();
    }

    void fitTrace()
    {
        const int w = std::max (1, view.getWidth()), h = std::max (1, view.getHeight());
        if (trace.isValid() && trace.getWidth() == w && trace.getHeight() == h) return;
        // Keeps a frozen picture when the size changes.
        trace = trace.isValid() ? trace.rescaled (w, h) : juce::Image (juce::Image::ARGB, w, h, true);
    }

    float param (const char* id) const { return scope.apvts.getRawParameterValue (id)->load(); }
    float sample (const std::array<std::atomic<float>, ringSize>& ring, juce::int64 at) const
    { return ring[(size_t) (at & mask)].load (std::memory_order_relaxed); }
    float mono (juce::int64 at) const { return 0.5f * (sample (scope.left, at) + sample (scope.right, at)); }

    void draw (juce::Colour beam)
    {
        using namespace juce;
        const auto now = scope.written.load (std::memory_order_acquire);
        const int mode = (int) param ("mode");
        if (mode != lastMode) { trace.clear (trace.getBounds()); levels.fill (0); lastMode = mode; }

        const float w = (float) trace.getWidth(), h = (float) trace.getHeight(), zoom = param ("zoom");
        const float half = 0.5f * std::min (w, h);
        Path path;

        if (mode <= 2)                      // beam views: only the new samples, old ones fade
        {
            if (now == readPos) return;
            trace.multiplyAllAlphas (param ("trail"));
            const auto from = std::max (readPos, now - 4096);
            const auto lag = (juce::int64) (param ("delay") * 0.001f * (float) scope.sampleRate.load());
            for (auto i = from; i <= now; ++i)
            {
                const auto at = std::max<juce::int64> (0, i - 1);
                float x = sample (scope.left, at), y = sample (scope.right, at);
                if (mode == 0) { x = mono (at); y = mono (std::max<juce::int64> (0, at - lag)); }
                if (mode == 2) { const float side = (y - x) * 0.707f; y = (x + y) * 0.707f; x = side; }
                const Point<float> pt (w * 0.5f + jlimit (-4.0f, 4.0f, x * zoom) * half,
                                       h * 0.5f - jlimit (-4.0f, 4.0f, y * zoom) * half);
                if (i == from) path.startNewSubPath (pt); else path.lineTo (pt);
            }
        }
        else if (mode == 3)                 // waveform, started on a rising zero crossing so it holds still
        {
            trace.clear (trace.getBounds());
            const int shown = 1600;
            auto start = std::max<juce::int64> (0, now - shown);
            for (auto i = start; i > std::max<juce::int64> (1, now - shown - 2400); --i)
                if (mono (i - 1) <= 0 && mono (i) > 0) { start = i; break; }
            for (int i = 0; i < shown && start + i < now; ++i)
            {
                const Point<float> pt (w * (float) i / (float) (shown - 1),
                                       h * 0.5f - jlimit (-1.0f, 1.0f, mono (start + i) * zoom) * h * 0.48f);
                if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
            }
        }
        else                                // spectrum, 30 Hz to 18 kHz on a log scale
        {
            trace.clear (trace.getBounds());
            std::fill (bins.begin(), bins.end(), 0.0f);
            for (int i = 0; i < fftSize; ++i)
                bins[(size_t) i] = now - fftSize + i >= 0 ? mono (now - fftSize + i) : 0.0f;
            window.multiplyWithWindowingTable (bins.data(), fftSize);
            fft.performFrequencyOnlyForwardTransform (bins.data());
            const double sr = scope.sampleRate.load();
            for (int i = 0; i < (int) levels.size(); ++i)
            {
                const double hz = 30.0 * std::pow (600.0, (double) i / (double) (levels.size() - 1));
                const double at = jlimit (1.0, (double) fftSize / 2 - 2, hz * fftSize / sr);
                const int k = (int) at;
                const float value = bins[(size_t) k] + (float) (at - k) * (bins[(size_t) k + 1] - bins[(size_t) k]);
                const float db = Decibels::gainToDecibels (value / (fftSize * 0.25f), -80.0f);
                levels[(size_t) i] = std::max (jlimit (0.0f, 1.0f, (db + 80.0f) / 80.0f), levels[(size_t) i] * param ("trail"));
                const Point<float> pt (w * (float) i / (float) (levels.size() - 1), h - 2.0f - levels[(size_t) i] * (h - 8.0f));
                if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
            }
        }
        readPos = now;

        Graphics tg (trace);
        const float line = param ("line");
        tg.setColour (beam.withAlpha (0.25f));      // soft glow under a bright core
        tg.strokePath (path, PathStrokeType (line * 3.0f));
        tg.setColour (beam);
        tg.strokePath (path, PathStrokeType (line));
    }

    void timerCallback() override { view.repaint(); }

    Scope& scope;
    juce::LookAndFeel_V4 look;
    juce::ComboBox boxes[2];
    juce::Slider sliders[4];
    juce::Label labels[4];
    juce::ToggleButton freeze { "Freeze" };
    std::unique_ptr<APVTS::ComboBoxAttachment> boxLinks[2];
    std::unique_ptr<APVTS::SliderAttachment> links[4];
    std::unique_ptr<APVTS::ButtonAttachment> freezeLink;
    juce::Rectangle<int> screen;
    juce::Image trace;
    juce::TextButton fullScreen { "Full screen" };
    View view;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { fftSize, juce::dsp::WindowingFunction<float>::hann, false };
    std::array<float, fftSize * 2> bins {};
    std::array<float, 300> levels {};
    juce::int64 readPos = 0;
    int lastMode = -1;
};

juce::AudioProcessorEditor* Scope::createEditor() { return new Editor (*this); }

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Scope(); }
