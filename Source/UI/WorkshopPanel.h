#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "../PluginProcessor.h"
#include "../Tuning/TuningButton.h"
#include "PoeticLookAndFeel.h"
#include "PoeticKnob.h"

namespace ric::ui {

// Sixteen steps to draw on. Drag a step to choose its note, click it to change what it does, double-click to let go of it
class LoomEditor : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit LoomEditor(KingsIntoClownsProcessor& p) : processor_(p) {
        setTooltip("Drag a step up or down to choose its note. Click its foot to choose a strum, a cloud grain or a rest. "
                   "Drawn steps stay as they are; double-click to give one back to chance.");
    }

    void update(const ric::core::VisualSnapshot& s) {
        const auto text = pattern().toText();
        if (s.loomStep == step_ && s.loomEnabled == on_ && s.loomLength == length_ && text == shown_ && scaleNow() == scale_) return;
        step_ = s.loomStep; on_ = s.loomEnabled; length_ = s.loomLength; shown_ = text; scale_ = scaleNow();
        repaint();
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        g.setColour(Palette::kWell.withAlpha(0.8f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(Palette::kEdgeSoft);
        g.drawRoundedRectangle(r.reduced(0.5f), 10.0f, 1.0f);
        const float mid = noteArea().getCentreY();
        g.drawHorizontalLine(static_cast<int>(mid), r.getX() + 8.0f, r.getRight() - 8.0f);
        for (int i = 0; i < ric::dsp::LoomPattern::kSteps; ++i) {
            const auto s = pattern().get(i);
            const auto cell = stepArea(i);
            const bool inLoop = i < length_, current = on_ && i == step_;
            const float alpha = inLoop ? 1.0f : 0.3f;
            const auto col = s.kept ? Palette::kGold : Palette::kIris;
            if (current) {
                g.setColour(Palette::kMoon.withAlpha(0.08f));
                g.fillRoundedRectangle(cell.reduced(1.0f), 5.0f);
            }
            const float y = mid - std::clamp(s.value, -1.0f, 1.0f) * noteArea().getHeight() * 0.44f;
            if (s.kind != ric::dsp::LoomPattern::Rest) {
                g.setColour(col.withAlpha(0.35f * alpha));
                g.fillRect(juce::Rectangle<float>(cell.getCentreX() - 1.0f, std::min(y, mid), 2.0f, std::abs(y - mid)));
                g.setColour((current ? Palette::kMoon : col).withAlpha(alpha));
                g.fillEllipse(cell.getCentreX() - 4.0f, y - 4.0f, 8.0f, 8.0f);
            }
            // Its foot: a filled dot strums, a ring seeds the clouds, a dash rests
            const juce::Point<float> foot(cell.getCentreX(), r.getBottom() - 12.0f);
            g.setColour(col.withAlpha(0.9f * alpha));
            if (s.kind == ric::dsp::LoomPattern::Strum) g.fillEllipse(foot.x - 3.5f, foot.y - 3.5f, 7.0f, 7.0f);
            else if (s.kind == ric::dsp::LoomPattern::Cloud) g.drawEllipse(foot.x - 3.5f, foot.y - 3.5f, 7.0f, 7.0f, 1.3f);
            else g.drawLine(foot.x - 3.5f, foot.y, foot.x + 3.5f, foot.y, 1.3f);
        }
        if (dragStep_ >= 0) {
            g.setColour(Palette::kMoon);
            g.setFont(Fonts::caps(10.0f, true));
            const int semis = static_cast<int>(std::lround(semitones(pattern().get(dragStep_).value)));
            g.drawText((semis > 0 ? "+" : "") + juce::String(semis), stepArea(dragStep_).withHeight(14.0f).expanded(10.0f, 0.0f).translated(0.0f, 3.0f), juce::Justification::centred);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const int i = stepAt(e.position.x);
        if (e.position.y > noteArea().getBottom()) {
            auto s = pattern().get(i);
            s.kind = static_cast<ric::dsp::LoomPattern::Kind>((static_cast<int>(s.kind) + 1) % 3);
            s.kept = true;
            pattern().set(i, s);
        } else {
            dragStep_ = i;
            startValue_ = pattern().get(i).value;
            moved_ = false;
        }
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragStep_ < 0 || (!moved_ && e.getDistanceFromDragStart() < 3)) return;
        moved_ = true;
        dragStep_ = stepAt(e.position.x); // drawing across steps draws a line
        auto s = pattern().get(dragStep_);
        s.value = std::clamp((noteArea().getCentreY() - e.position.y) / (noteArea().getHeight() * 0.44f), -1.0f, 1.0f);
        s.kept = true;
        if (s.kind == ric::dsp::LoomPattern::Rest) s.kind = ric::dsp::LoomPattern::Strum;
        pattern().set(dragStep_, s);
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override {
        dragStep_ = -1;
        processor_.projectChanged();
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const int i = stepAt(e.position.x);
        auto s = pattern().get(i);
        s.kept = false;
        pattern().set(i, s);
        repaint();
    }

private:
    ric::dsp::LoomPattern& pattern() const { return processor_.getSynthEngine().getLoomPattern(); }
    juce::Rectangle<float> noteArea() const { return getLocalBounds().toFloat().reduced(8.0f, 6.0f).withTrimmedBottom(16.0f); }
    juce::Rectangle<float> stepArea(int i) const {
        const float w = noteArea().getWidth() / 16.0f;
        return { noteArea().getX() + w * static_cast<float>(i), 2.0f, w, static_cast<float>(getHeight()) - 4.0f };
    }
    int stepAt(float x) const { return juce::jlimit(0, 15, static_cast<int>((x - noteArea().getX()) / noteArea().getWidth() * 16.0f)); }
    float scaleNow() const {
        auto& a = processor_.getAPVTS();
        return a.getRawParameterValue(ric::params::ID::loomScale)->load() * 10.0f + a.getRawParameterValue(ric::params::ID::marblesSpread)->load();
    }
    float semitones(float value) const {
        auto& a = processor_.getAPVTS();
        return ric::dsp::MarblesWrapper::quantizeToScaleSemitones(value, a.getRawParameterValue(ric::params::ID::marblesSpread)->load() * 16.0f,
                                                                  static_cast<int>(a.getRawParameterValue(ric::params::ID::loomScale)->load()));
    }

    KingsIntoClownsProcessor& processor_;
    juce::String shown_;
    float scale_ = 0.0f, startValue_ = 0.0f;
    int step_ = 0, length_ = 8, dragStep_ = -1;
    bool on_ = false, moved_ = false;
};

//==============================================================================
// A pad with a patch in each corner
class MorphView : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit MorphView(KingsIntoClownsProcessor& p) : processor_(p) {
        setTooltip("Click a corner to keep the dials there, or to bring them back. Then turn Morph on and drag between the corners.");
        for (const char* id : { ric::params::ID::morphX, ric::params::ID::morphY, ric::params::ID::morphOn })
            raw_.push_back(p.getAPVTS().getRawParameterValue(id));
    }

    void update() {
        const juce::String now = juce::String(raw_[0]->load(), 3) + juce::String(raw_[1]->load(), 3) + juce::String(raw_[2]->load(), 0)
                               + juce::String(processor_.getMorphPad().getVersion());
        if (now != shown_) { shown_ = now; repaint(); }
    }

    void paint(juce::Graphics& g) override {
        const auto r = getLocalBounds().toFloat().reduced(1.0f);
        const bool on = raw_[2]->load() > 0.5f;
        g.setColour(Palette::kWell.withAlpha(0.8f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(on ? Palette::kGold.withAlpha(0.7f) : Palette::kEdgeSoft);
        g.drawRoundedRectangle(r, 10.0f, on ? 1.4f : 1.0f);
        const juce::Colour colours[4] = { Palette::kEmber, Palette::kJade, Palette::kPearl, Palette::kIris };
        for (int c = 0; c < 4; ++c) {
            const auto a = corner(c);
            const bool stored = processor_.getMorphPad().isStored(c);
            if (stored) Draw::glow(g, a.getCentre(), 22.0f, colours[c], on ? 0.5f : 0.25f);
            g.setColour(colours[c].withAlpha(stored ? 0.9f : 0.3f));
            g.drawEllipse(a.reduced(3.0f), stored ? 1.6f : 1.0f);
            g.setFont(Fonts::caps(10.5f, true));
            g.drawText(juce::String::charToString(static_cast<juce::juce_wchar>('A' + c)), a, juce::Justification::centred);
        }
        const auto p = point();
        if (on) Draw::glow(g, p, 16.0f, Palette::kGold, 0.9f);
        g.setColour(on ? Palette::kMoon : Palette::kFaint);
        g.fillEllipse(p.x - 4.0f, p.y - 4.0f, 8.0f, 8.0f);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        for (int c = 0; c < 4; ++c)
            if (corner(c).contains(e.position)) { showCornerMenu(c); return; }
        dragging_ = true;
        for (auto* p : { x(), y() }) p->beginChangeGesture();
        mouseDrag(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!dragging_) return;
        const auto a = getLocalBounds().toFloat().reduced(10.0f);
        x()->setValueNotifyingHost(std::clamp((e.position.x - a.getX()) / a.getWidth(), 0.0f, 1.0f));
        y()->setValueNotifyingHost(std::clamp((e.position.y - a.getY()) / a.getHeight(), 0.0f, 1.0f));
        update();
    }
    void mouseUp(const juce::MouseEvent&) override {
        if (!dragging_) return;
        dragging_ = false;
        for (auto* p : { x(), y() }) p->endChangeGesture();
    }

private:
    juce::RangedAudioParameter* x() const { return processor_.getAPVTS().getParameter(ric::params::ID::morphX); }
    juce::RangedAudioParameter* y() const { return processor_.getAPVTS().getParameter(ric::params::ID::morphY); }
    juce::Point<float> point() const {
        const auto a = getLocalBounds().toFloat().reduced(10.0f);
        return { a.getX() + raw_[0]->load() * a.getWidth(), a.getY() + raw_[1]->load() * a.getHeight() };
    }
    juce::Rectangle<float> corner(int c) const {
        const auto a = getLocalBounds().toFloat().reduced(5.0f);
        const float s = 28.0f;
        return { c % 2 == 0 ? a.getX() : a.getRight() - s, c < 2 ? a.getY() : a.getBottom() - s, s, s };
    }
    void showCornerMenu(int c) {
        auto& pad = processor_.getMorphPad();
        const juce::String letter = juce::String::charToString(static_cast<juce::juce_wchar>('A' + c));
        juce::PopupMenu menu;
        const auto safe = juce::Component::SafePointer<MorphView>(this);
        const auto add = [&](const juce::String& text, bool enabled, std::function<void(ric::core::MorphPad&)> action) {
            menu.addItem(text, enabled, false, [safe, action] {
                if (safe == nullptr) return;
                action(safe->processor_.getMorphPad());
                safe->processor_.projectChanged();
                safe->update();
            });
        };
        add("Keep the dials in corner " + letter, true, [c](ric::core::MorphPad& p) { p.store(c); });
        add("Bring corner " + letter + " back to the dials", pad.isStored(c), [c](ric::core::MorphPad& p) { p.recall(c); });
        add("Empty corner " + letter, pad.isStored(c), [c](ric::core::MorphPad& p) { p.clear(c); });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
    }

    KingsIntoClownsProcessor& processor_;
    std::vector<std::atomic<float>*> raw_;
    juce::String shown_;
    bool dragging_ = false;
};

//==============================================================================
// The tools behind the stages: the clouds' memory, the loom's pattern, the morph pad and the tuning
class WorkshopPanel : public juce::Component {
public:
    std::function<void(const juce::File&)> onLoadSound;

    explicit WorkshopPanel(KingsIntoClownsProcessor& p)
        : processor_(p), loom_(p), morph_(p), tuning_(p.getTuning(), "Tuning: Standard"),
          drag_("Loom", [&p](int bars) { return p.getLoomClip(bars); }) {
        using namespace ric::params;
        addAndMakeVisible(loom_);
        addAndMakeVisible(morph_);
        addButton(loadSound_, "Load a sound...", "Puts a sound file into the clouds' memory and freezes it. You can also drop one onto the sky.");
        loadSound_.onClick = [this] { choose("Choose a sound for the clouds", [this](const juce::File& f) { return processor_.loadCloudSound(f); }); };
        addCombo(memory_, ID::cloudsMemory, kCloudMemoryNames, Palette::kPearl, "How far back the clouds remember. A frozen memory is saved with your project.");
        addToggle(sync_, ID::cloudsSync, "Tempo lock", Palette::kPearl, "Grains and loops begin on the host's grid and listen whole steps back");
        addCombo(division_, ID::cloudsDivision, kLfoDivisionNames, Palette::kPearl, "The clouds' grid while the tempo lock is on");
        addCombo(snap_, ID::cloudsSnap, kCloudSnapNames, Palette::kPearl, "Which intervals the clouds' pitch may take");
        addKnob(ID::cloudsReverse, "Reverse", Palette::kPearl, "How many grains, or loop passes, play backwards");
        addKnob(ID::cloudsScatter, "Scatter", Palette::kPearl, "Gives each grain its own pitch, up to an octave away. Pitch snapping keeps it in tune.");

        addCombo(scale_, ID::loomScale, kLoomScaleNames, Palette::kIris, "The notes the loom may use");
        addToggle(midiOut_, ID::loomMidiOut, "MIDI out", Palette::kIris, "Sends the loom's notes to the host, to play or record another instrument");
        addButton(keep_, "Keep all", "Holds the whole pattern as it is now");
        addButton(free_, "Free all", "Gives every step back to chance");
        keep_.onClick = [this] { processor_.getSynthEngine().getLoomPattern().keepAll(true); processor_.projectChanged(); };
        free_.onClick = [this] { processor_.getSynthEngine().getLoomPattern().keepAll(false); processor_.projectChanged(); };
        drag_.setColours(Palette::kWell, Palette::kIris);
        addAndMakeVisible(drag_);

        addToggle(morphOn_, ID::morphOn, "Morph", Palette::kGold, "While on, the pad moves every dial between the corners you filled. Voice, body and cloud models stay as they are.");
        tuning_.onTuningChanged = [this] { processor_.projectChanged(); };
        addAndMakeVisible(tuning_);
        addButton(wavetable_, "Wavetable: built in", "Your own waves for the Wavetable Matrix voice, from an audio file of single cycles");
        wavetable_.onClick = [this] {
            juce::PopupMenu menu;
            menu.addItem("Load a wavetable...", [this] { choose("Choose a wavetable", [this](const juce::File& f) { return processor_.loadWavetable(f); }); });
            menu.addItem("Use the built-in waves", processor_.getWavetableName().isNotEmpty(), false, [this] { processor_.clearWavetable(); });
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&wavetable_));
        };
        addToggle(chordOn_, ID::ownChord, "Own strings", Palette::kJade, "Tunes the sympathetic strings to the three dials beside it, in semitones above the note");
        addKnob(ID::chord2, "2nd", Palette::kJade, "The second string, in semitones above the note");
        addKnob(ID::chord3, "3rd", Palette::kJade, "The third string, in semitones above the note");
        addKnob(ID::chord4, "4th", Palette::kJade, "The fourth string, in semitones above the note");
        addKnob(ID::bendRange, "Bend", Palette::kMoon, "Pitch bend range in semitones, for ordinary keyboards");
        addKnob(ID::mpeBendRange, "MPE bend", Palette::kMoon, "Pitch bend range of single notes, on MIDI channels 2 to 16. Many MPE keyboards use 48.");
    }

    void advance(const ric::core::VisualSnapshot& s) {
        if (!isVisible()) return;
        loom_.update(s);
        morph_.update();
        for (size_t k = 2; k < 5; ++k) knobs_[k]->setDimmed(!chordOn_.getToggleState());
        const auto sound = processor_.getCloudSoundName();
        loadSound_.setButtonText(sound.isNotEmpty() ? sound : juce::String("Load a sound..."));
        const auto table = processor_.getWavetableName();
        wavetable_.setButtonText("Wavetable: " + (table.isNotEmpty() ? table : juce::String("built in")));
        const auto& tuning = processor_.getTuning();
        tuning_.setButtonText(tuning.isMtsConnected() ? juce::String("Tuning: MTS-ESP") : "Tuning: " + tuning.getName());
    }

    void paint(juce::Graphics& g) override {
        Draw::card(g, getLocalBounds().toFloat());
        static const char* const titles[4] = { "the clouds' memory", "the loom's pattern", "between patches", "tuning & waves" };
        const juce::Colour colours[4] = { Palette::kPearl, Palette::kIris, Palette::kGold, Palette::kJade };
        for (int i = 0; i < 4; ++i) {
            const auto c = column(i);
            g.setFont(Fonts::serif(15.0f, true));
            g.setColour(colours[i]);
            g.drawText(titles[i], c.withHeight(20).translated(0, 10), juce::Justification::centredLeft);
            if (i > 0) {
                g.setColour(Palette::kEdgeSoft);
                g.drawVerticalLine(c.getX() - 11, 14.0f, static_cast<float>(getHeight() - 14));
            }
        }
    }

    void resized() override {
        const int top = 36, bottom = getHeight() - 12;
        auto a = column(0).withTop(top).withBottom(bottom);
        loadSound_.setBounds(a.removeFromTop(26));
        a.removeFromTop(6);
        auto row = a.removeFromTop(26);
        memory_.setBounds(row.removeFromLeft(row.getWidth() / 2 - 3));
        row.removeFromLeft(6);
        snap_.setBounds(row);
        a.removeFromTop(6);
        row = a.removeFromTop(26);
        sync_.setBounds(row.removeFromLeft(row.getWidth() / 2 - 3));
        row.removeFromLeft(6);
        division_.setBounds(row);
        a.removeFromTop(8);
        knobs_[0]->setBounds(a.removeFromLeft(a.getWidth() / 2).withSizeKeepingCentre(80, 76));
        knobs_[1]->setBounds(a.withSizeKeepingCentre(80, 76));

        auto b = column(1).withTop(top).withBottom(bottom);
        row = b.removeFromBottom(26);
        const int w = (row.getWidth() - 4 * 6) / 5;
        scale_.setBounds(row.removeFromLeft(w + 26));
        row.removeFromLeft(6);
        for (auto* c : std::initializer_list<juce::Component*>{ &midiOut_, &keep_, &free_ }) {
            c->setBounds(row.removeFromLeft(w - 16));
            row.removeFromLeft(6);
        }
        drag_.setBounds(row);
        b.removeFromBottom(8);
        loom_.setBounds(b);

        auto c = column(2).withTop(top).withBottom(bottom);
        morphOn_.setBounds(c.removeFromBottom(26));
        c.removeFromBottom(8);
        morph_.setBounds(c);

        auto d = column(3).withTop(top).withBottom(bottom);
        tuning_.setBounds(d.removeFromTop(26));
        d.removeFromTop(6);
        wavetable_.setBounds(d.removeFromTop(26));
        d.removeFromTop(6);
        chordOn_.setBounds(d.removeFromTop(26));
        d.removeFromTop(8);
        const int kw = d.getWidth() / 5;
        for (size_t k = 2; k < 7; ++k) knobs_[k]->setBounds(d.removeFromLeft(kw).withSizeKeepingCentre(kw, 76));
    }

    std::vector<PoeticKnob*> getKnobs() {
        std::vector<PoeticKnob*> all;
        for (auto& k : knobs_) all.push_back(k.get());
        return all;
    }

    void showError(const juce::String& text) {
        if (text.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "Kings into Clowns", text);
    }

private:
    using APVTS = juce::AudioProcessorValueTreeState;

    juce::Rectangle<int> column(int i) const {
        static constexpr int widths[4] = { 230, 476, 190, 268 };
        int x = 18;
        for (int k = 0; k < i; ++k) x += widths[k] + 16;
        return { x, 0, widths[i], getHeight() };
    }

    void choose(const juce::String& title, std::function<juce::String(const juce::File&)> load) {
        chooser_ = std::make_unique<juce::FileChooser>(title, juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe = juce::Component::SafePointer<WorkshopPanel>(this), load](const juce::FileChooser& c) {
                if (safe != nullptr && c.getResult() != juce::File()) safe->showError(load(c.getResult()));
            });
    }

    void addButton(juce::TextButton& b, const juce::String& text, const juce::String& tip) {
        b.setButtonText(text);
        b.setTooltip(tip);
        addAndMakeVisible(b);
    }
    void addToggle(juce::TextButton& b, const char* id, const juce::String& text, juce::Colour c, const juce::String& tip) {
        addButton(b, text, tip);
        b.setClickingTogglesState(true);
        b.setColour(juce::TextButton::buttonOnColourId, c);
        buttons_.push_back(std::make_unique<APVTS::ButtonAttachment>(processor_.getAPVTS(), id, b));
    }
    void addCombo(juce::ComboBox& b, const char* id, const juce::StringArray& items, juce::Colour c, const juce::String& tip) {
        b.addItemList(items, 1);
        b.setColour(juce::ComboBox::focusedOutlineColourId, c);
        b.setTooltip(tip);
        addAndMakeVisible(b);
        combos_.push_back(std::make_unique<APVTS::ComboBoxAttachment>(processor_.getAPVTS(), id, b));
    }
    void addKnob(const char* id, const char* label, juce::Colour c, const juce::String& tip) {
        auto k = std::make_unique<PoeticKnob>(processor_.getAPVTS(), id, label, c, KnobTier::Trim, std::nullopt, nullptr, &processor_.getMidiLearnManager());
        k->setTooltipText(tip);
        addAndMakeVisible(*k);
        knobs_.push_back(std::move(k));
    }

    KingsIntoClownsProcessor& processor_;
    LoomEditor loom_;
    MorphView morph_;
    TuningButton tuning_;
    MidiDragTile drag_;
    juce::TextButton loadSound_, sync_, midiOut_, keep_, free_, morphOn_, wavetable_, chordOn_;
    juce::ComboBox memory_, division_, snap_, scale_;
    std::vector<std::unique_ptr<PoeticKnob>> knobs_;
    std::vector<std::unique_ptr<APVTS::ButtonAttachment>> buttons_;
    std::vector<std::unique_ptr<APVTS::ComboBoxAttachment>> combos_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace ric::ui
