#include <juce_audio_utils/juce_audio_utils.h>
#include "Looper.h"

static constexpr int NUM_TRACKS = 4, MAX_SECONDS = 60;
static const char* const names[NUM_FN] = { "LOOP", "Multiply", "Insert", "Replace", "Reverse",
                                           "Half speed", "Mute", "Undo / Redo", "Clear", "Next track" };

struct Processor : juce::AudioProcessor
{
    std::array<Track, NUM_TRACKS> tracks;
    std::atomic<int> selected { 0 }, guiDown { 0 }, guiUp { 0 }, learn { -2 }; // -2 off, -1 waiting for a button
    std::array<std::atomic<int>, NUM_FN> binding;   // 0-127 = CC, 128-255 = note
    std::array<std::atomic<int>, NUM_TRACKS> shownMode {}, shownFlags {};
    std::array<std::atomic<float>, NUM_TRACKS> shownPos {}, shownSecs {};
    std::array<juce::int64, NUM_FN> downAt {};
    std::array<int, NUM_FN> downTrack {};
    juce::int64 clock = 0;
    juce::AudioParameterFloat* feedback;
    juce::AudioParameterFloat* level;

    Processor() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                   .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        addParameter (feedback = new juce::AudioParameterFloat ({ "fb", 1 }, "Feedback", 0.f, 1.f, 1.f));
        addParameter (level = new juce::AudioParameterFloat ({ "lvl", 1 }, "Loop level", 0.f, 1.f, 0.8f));
        for (auto& b : binding) b = -1;
        binding[LOOP] = 67; binding[REVERSE] = 65;
    }
    void prepareToPlay (double sr, int) override
    {
        const int size = (int) (sr * MAX_SECONDS);
        if ((int) tracks[0].cur.size() != size) for (auto& t : tracks) t.prepare (size);
    }
    void releaseResources() override {}

    // One rule for every button: a tap latches, a hold longer than 0.4 s is momentary.
    void press (int f)
    {
        if (f == NEXT) { selected = (selected + 1) % NUM_TRACKS; return; }
        downAt[f] = clock; downTrack[f] = selected;
        tracks[selected].trigger ((Fn) f);
    }
    void release (int f)
    {
        if (f == NEXT) return;
        auto& t = tracks[downTrack[f]];
        const bool held = clock - downAt[f] > (juce::int64) (0.4 * getSampleRate());
        const bool firstRecord = f == LOOP && t.mode == Mode::Record;
        if (held && (t.isOn ((Fn) f) || firstRecord)) t.trigger ((Fn) f);
    }
    void handle (const juce::MidiMessage& m)
    {
        int code = -1; bool down = false;
        if (m.isController())     { code = m.getControllerNumber(); down = m.getControllerValue() >= 64; }
        else if (m.isNoteOnOrOff()) { code = 128 + m.getNoteNumber(); down = m.isNoteOn(); }
        if (code < 0) return;
        const int l = learn;
        if (l >= 0 && down)
        {
            for (auto& b : binding) if (b == code) b = -1;
            binding[l] = code; learn = -2; return;
        }
        for (int f = 0; f < NUM_FN; ++f)
            if (binding[f] == code)
            {
                // ignore the repeated values a continuous pedal sends
                if (down != pedal[f]) { pedal[f] = down; down ? press (f) : release (f); }
            }
    }
    std::array<bool, NUM_FN> pedal {};

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        const int d = guiDown.exchange (0), u = guiUp.exchange (0);
        for (int f = 0; f < NUM_FN; ++f) { if (d >> f & 1) press (f); if (u >> f & 1) release (f); }

        auto* l = audio.getWritePointer (0);
        auto* r = audio.getWritePointer (audio.getNumChannels() > 1 ? 1 : 0);
        const float fb = *feedback, lvl = *level;
        auto ev = midi.begin();
        for (int s = 0; s < audio.getNumSamples(); ++s, ++clock)
        {
            while (ev != midi.end() && (*ev).samplePosition <= s) { handle ((*ev).getMessage()); ++ev; }
            const Frame in { l[s], r[s] };
            Frame sum = in;
            for (auto& t : tracks)
            {
                const Frame o = t.process (in, fb);
                sum[0] += o[0] * lvl; sum[1] += o[1] * lvl;
            }
            l[s] = sum[0]; r[s] = sum[1];
        }
        for (int i = 0; i < NUM_TRACKS; ++i)
        {
            auto& t = tracks[i];
            shownMode[i] = (int) t.mode;
            shownFlags[i] = (t.reverse ? 1 : 0) | (t.half ? 2 : 0) | (t.mute ? 4 : 0) | (t.ending ? 8 : 0);
            shownPos[i] = t.len > 0 ? (float) (t.pos / t.len) : 0.f;
            shownSecs[i] = (float) ((t.mode == Mode::Record ? t.n : t.len) / getSampleRate());
        }
    }
    void getStateInformation (juce::MemoryBlock& out) override
    {
        juce::MemoryOutputStream s (out, false);
        for (auto& b : binding) s.writeInt (b);
        s.writeFloat (*feedback); s.writeFloat (*level);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (size < (NUM_FN + 2) * 4) return;
        juce::MemoryInputStream s (data, (size_t) size, false);
        for (auto& b : binding) b = s.readInt();
        *feedback = s.readFloat(); *level = s.readFloat();
    }
    const juce::String getName() const override { return "Loopdeck"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
};

struct Editor : juce::AudioProcessorEditor, juce::Timer
{
    Processor& p;
    std::array<juce::TextButton, NUM_FN> buttons;
    std::array<bool, NUM_FN> wasDown {};
    juce::TextButton learnButton { "Assign pedal" };
    juce::Slider fb, lvl;
    juce::Label fbName { {}, "Feedback" }, lvlName { {}, "Loop level" };
    juce::SliderParameterAttachment fbLink, lvlLink;
    const juce::Colour cream { 0xfff1e7cf }, ink { 0xff2b2a27 }, teal { 0xff4f9a94 }, red { 0xffc8503c };

    Editor (Processor& pr) : AudioProcessorEditor (pr), p (pr),
        fbLink (*pr.feedback, fb), lvlLink (*pr.level, lvl)
    {
        for (int f = 0; f < NUM_FN; ++f)
        {
            auto& b = buttons[f];
            b.setButtonText (names[f]);
            addAndMakeVisible (b);
            b.onStateChange = [this, f]
            {
                const bool down = buttons[f].isDown();
                if (down == wasDown[f]) return;
                wasDown[f] = down;
                if (p.learn == -1) { if (down) p.learn = f; return; }
                if (p.learn >= 0) return;
                (down ? p.guiDown : p.guiUp).fetch_or (1 << f);
            };
        }
        learnButton.onClick = [this] { p.learn = p.learn == -2 ? -1 : -2; };
        addAndMakeVisible (learnButton);
        for (auto* c : std::initializer_list<juce::Component*> { &fb, &lvl, &fbName, &lvlName }) addAndMakeVisible (c);
        for (auto* lab : { &fbName, &lvlName }) lab->setColour (juce::Label::textColourId, ink);
        for (auto* s : { &fb, &lvl }) s->setColour (juce::Slider::textBoxTextColourId, ink);
        setSize (760, 500);
        startTimerHz (30);
    }
    juce::Rectangle<int> row (int i) const { return { 20, 20 + i * 56, 720, 48 }; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < NUM_TRACKS; ++i) if (row (i).contains (e.getPosition())) p.selected = i;
    }
    void paint (juce::Graphics& g) override
    {
        static const char* modes[] = { "Empty", "RECORDING", "Playing", "OVERDUB", "MULTIPLY", "INSERT", "REPLACE" };
        g.fillAll (cream);
        for (int i = 0; i < NUM_TRACKS; ++i)
        {
            auto r = row (i);
            const int m = p.shownMode[i], flags = p.shownFlags[i];
            g.setColour (i == p.selected ? ink : ink.withAlpha (0.3f));
            g.drawRoundedRectangle (r.toFloat(), 8, i == p.selected ? 3.f : 1.f);
            g.setColour ((m == 2 ? teal : red).withAlpha (0.35f));
            if (m >= 2) g.fillRect (r.reduced (4).withWidth ((int) (712 * p.shownPos[i].load())));
            juce::String text = "Track " + juce::String (i + 1) + "   " + modes[m];
            if (flags & 8) text << " (finishing cycle)";
            if (flags & 1) text << "  | reversed";
            if (flags & 2) text << "  | half speed";
            if (flags & 4) text << "  | muted";
            g.setColour (ink);
            g.drawText (text, r.reduced (14, 0), juce::Justification::centredLeft);
            g.drawText (juce::String (p.shownSecs[i].load(), 1) + " s", r.reduced (14, 0), juce::Justification::centredRight);
        }
        const int m = p.shownMode[p.selected];
        juce::String hint = m == 0 ? "LOOP: start recording" : m == 1 ? "LOOP: close the loop and play"
                          : m == 2 ? "LOOP: overdub" : m == 3 ? "LOOP: stop overdubbing"
                          : "LOOP: finish and return to play";
        if (p.learn == -1) hint = "Click the button you want to assign";
        if (p.learn >= 0)  hint = "Now press a pedal or key for " + juce::String (names[p.learn]);
        g.setColour (ink);
        g.setFont (20.f);
        g.drawText (hint + "", 20, 246, 720, 30, juce::Justification::centred);
    }
    void resized() override
    {
        buttons[LOOP].setBounds (20, 284, 180, 104);
        for (int f = 1; f < NUM_FN; ++f)
            buttons[f].setBounds (208 + ((f - 1) % 3) * 179, 284 + ((f - 1) / 3) * 52, 174, 48);
        learnButton.setBounds (20, 396, 180, 48);
        fbName.setBounds (20, 456, 80, 28);  fb.setBounds (100, 456, 270, 28);
        lvlName.setBounds (390, 456, 80, 28); lvl.setBounds (470, 456, 270, 28);
    }
    void timerCallback() override
    {
        const int m = p.shownMode[p.selected], flags = p.shownFlags[p.selected];
        const bool on[NUM_FN] = { m == 1 || m == 3, m == 4, m == 5, m == 6, (flags & 1) != 0,
                                  (flags & 2) != 0, (flags & 4) != 0, false, false, false };
        for (int f = 0; f < NUM_FN; ++f)
            buttons[f].setColour (juce::TextButton::buttonColourId, on[f] ? red : teal);
        learnButton.setColour (juce::TextButton::buttonColourId, p.learn == -2 ? ink : red);
        repaint();
    }
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
