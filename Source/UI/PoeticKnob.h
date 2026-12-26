#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PoeticLookAndFeel.h"
#include "../Core/MidiLearnManager.h"
#include "../DSP/Modulation/ModMatrix.h"
#include <array>
#include <functional>
#include <optional>
#include <cmath>

namespace ric::ui {

enum class KnobTier : int {
    Trim = 0,     // compact utility dial
    Medium = 1,   // secondary shaping dial
    Hero = 2      // primary dial of a stage
};

// Drag descriptions starting with this prefix carry a modulation source index ("tide:3")
inline constexpr const char* kTideDragPrefix = "tide:";

class PoeticKnob : public juce::Component,
                   public juce::DragAndDropTarget {
public:
    PoeticKnob(juce::AudioProcessorValueTreeState& apvts,
               const juce::String& paramId,
               const juce::String& labelText,
               const juce::Colour& accentColour,
               KnobTier tier = KnobTier::Medium,
               std::optional<ric::mod::Dest> modDest = std::nullopt,
               ric::mod::ModMatrix* modMatrix = nullptr,
               ric::core::MidiLearnManager* midiLearn = nullptr)
        : apvts_(apvts),
          paramId_(paramId),
          labelText_(labelText),
          accentColour_(accentColour),
          tier_(tier),
          modDest_(modDest),
          modMatrix_(modMatrix),
          midiLearn_(midiLearn) {
        slider_.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        slider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        slider_.setColour(juce::Slider::rotarySliderFillColourId, accentColour_);
        slider_.setRotaryParameters(juce::MathConstants<float>::pi * 1.22f, juce::MathConstants<float>::pi * 2.78f, true);
        slider_.setMouseDragSensitivity(tier_ == KnobTier::Hero ? 260 : 210);
        slider_.setVelocityModeParameters(0.9, 1, 0.05, true, juce::ModifierKeys::shiftModifier);
        slider_.getProperties().set("knobTier", static_cast<int>(tier_));
        slider_.onValueChange = [this]() { repaint(); };
        slider_.interceptor = [this](const juce::MouseEvent& e, int phase) { return interceptMouse(e, phase); };
        slider_.onHoverChanged = [this](bool over) {
            hovered_ = over;
            repaint();
        };
        addAndMakeVisible(slider_);

        attachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, paramId, slider_);

        if (auto* p = apvts_.getParameter(paramId_)) {
            const auto range = p->getNormalisableRange();
            bipolar_ = range.start < 0.0f && range.end > 0.0f;
            slider_.getProperties().set("bipolar", bipolar_);
            slider_.setDoubleClickReturnValue(true, static_cast<double>(range.convertFrom0to1(p->getDefaultValue())));
        }
        refreshVisualBadges();
    }

    juce::Slider& getSlider() noexcept { return slider_; }
    const juce::String& getParamId() const noexcept { return paramId_; }
    std::optional<ric::mod::Dest> getModDest() const noexcept { return modDest_; }

    void setTooltipText(const juce::String& text) { slider_.setTooltip(text); }

    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        updateDimming();
    }

    // What this dial means right now (it changes with the voice model, resonator model or cloud mode)
    void setRole(const juce::String& label, const juce::String& tooltip, bool used = true) {
        if (labelText_ == label && unused_ == !used && slider_.getTooltip() == tooltip) return;
        labelText_ = label;
        unused_ = !used;
        slider_.setTooltip(tooltip);
        updateDimming();
    }

    // While one dial is being picked as a destination, all that can be glow
    void setAssignPulse(float pulse) {
        slider_.getProperties().set("assignPulse", pulse);
        slider_.repaint();
    }

    // The dial whose tides are listed in the routing column
    void setInspected(bool inspected) {
        slider_.getProperties().set("isInspected", inspected);
        slider_.repaint();
    }

    void setModulatedNormalizedValue(float normVal) {
        if (!modDest_.has_value()) return;
        const float base = static_cast<float>(slider_.valueToProportionOfLength(slider_.getValue()));
        const bool visible = hasRouting_ || std::abs(normVal - base) > 0.003f;
        auto& props = slider_.getProperties();
        if (!visible) {
            if (props.contains("modValue")) {
                props.remove("modValue");
                slider_.repaint();
            }
            return;
        }
        const float prev = props.getWithDefault("modValue", -1.0f);
        if (std::abs(prev - normVal) > 0.0015f) {
            props.set("modValue", normVal);
            slider_.repaint();
        }
    }

    // The next click on this dial picks it, once, instead of turning it
    void setPicking(bool on) {
        picking_ = on && modDest_.has_value();
        slider_.getProperties().set("isAssignTarget", picking_);
        slider_.setMouseCursor(picking_ ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        slider_.repaint();
    }
    std::function<void(ric::mod::Dest)> onPicked;
    const juce::String& getLabel() const noexcept { return labelText_; }

    void refreshVisualBadges() {
        auto& props = slider_.getProperties();
        if (modMatrix_ && modDest_.has_value()) {
            hasRouting_ = modMatrix_->getTotalDepthForDest(*modDest_) > 0.004f;
        }

        if (midiLearn_) {
            const bool isLearningThis = midiLearn_->isLearnActive() && (midiLearn_->getLearningParamId() == paramId_);
            props.set("isMidiLearning", isLearningThis);
            mappedCC_ = midiLearn_->getMappedCCForParam(paramId_);
        }
        repaint();
        slider_.repaint();
    }

    //==========================================================================
    // Drag a tide (modulation source) onto the knob to connect it
    bool isInterestedInDragSource(const SourceDetails& details) override {
        return modDest_.has_value() && modMatrix_ != nullptr
            && details.description.toString().startsWith(kTideDragPrefix);
    }

    void itemDragEnter(const SourceDetails&) override { setDropHover(true); }
    void itemDragExit(const SourceDetails&) override { setDropHover(false); }

    void itemDropped(const SourceDetails& details) override {
        setDropHover(false);
        const int srcIdx = details.description.toString().fromFirstOccurrenceOf(kTideDragPrefix, false, false).getIntValue();
        if (srcIdx < 0 || srcIdx >= static_cast<int>(ric::mod::Source::Count)) return;
        const auto src = static_cast<ric::mod::Source>(srcIdx);
        const float existing = modMatrix_->getConnectionAmount(src, *modDest_);
        modMatrix_->assignOrUpdateConnection(src, *modDest_, std::abs(existing) > 0.004f ? existing : ric::mod::defaultDepth(*modDest_));
        refreshVisualBadges();
        if (onTideDropped) onTideDropped(src);
    }

    // The name below the dial: click it to type a value
    void mouseUp(const juce::MouseEvent& e) override {
        if (!e.mods.isPopupMenu() && e.getDistanceFromDragStart() < 4 && !picking_
            && !(midiLearn_ && midiLearn_->isLearnActive()) && e.y >= getHeight() - labelHeight())
            startTyping();
    }
    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hovered_ = false; repaint(); }

    void startTyping() {
        auto* p = apvts_.getParameter(paramId_);
        if (p == nullptr) return;
        typing_ = std::make_unique<juce::TextEditor>();
        typing_->setFont(Fonts::sans(13.5f));
        typing_->setJustification(juce::Justification::centred);
        typing_->setIndents(2, 0);
        typing_->setBounds(getLocalBounds().removeFromBottom(labelHeight() + 1).withSizeKeepingCentre(std::min(getWidth(), 74), labelHeight() + 1));
        typing_->setText(p->getCurrentValueAsText(), false);
        typing_->onReturnKey = [this] { finishTyping(true); };
        typing_->onFocusLost = [this] { finishTyping(true); };
        typing_->onEscapeKey = [this] { finishTyping(false); };
        addAndMakeVisible(*typing_);
        repaint();
        typing_->grabKeyboardFocus();
        typing_->selectAll();
    }

    void finishTyping(bool keep) {
        if (typing_ == nullptr) return;
        const auto text = typing_->getText().trim();
        std::shared_ptr<juce::TextEditor> old(std::move(typing_)); // it is still calling us
        old->setVisible(false);
        juce::MessageManager::callAsync([old] {});
        if (auto* p = apvts_.getParameter(paramId_); keep && p != nullptr && text.containsAnyOf("0123456789") && text != p->getCurrentValueAsText()) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getValueForText(text.replaceCharacter(',', '.')));
            p->endChangeGesture();
        }
        repaint();
    }

    std::function<void(ric::mod::Source)> onTideDropped;
    // Clicked: lets the tides panel show which sources move this dial
    std::function<void(ric::mod::Dest)> onFocused;

    //==========================================================================
    void resized() override {
        auto b = getLocalBounds();
        const int labelH = labelHeight();
        auto dialArea = b.withTrimmedBottom(labelH);
        const int maxDia = (tier_ == KnobTier::Hero) ? 76 : (tier_ == KnobTier::Medium ? 54 : 42);
        const int side = std::min({ dialArea.getWidth(), dialArea.getHeight(), maxDia });
        slider_.setBounds(dialArea.withSizeKeepingCentre(side, side));
    }

    void paint(juce::Graphics& g) override {
        if (typing_ != nullptr) return;
        auto labelArea = getLocalBounds().removeFromBottom(labelHeight());
        const bool hovered = hovered_ || slider_.isMouseButtonDown();

        // Hover / drag: the value
        if (hovered && !dimmed_ && !unused_) {
            g.setColour(Palette::kMoon);
            g.setFont(Fonts::sans(tier_ == KnobTier::Hero ? 14.5f : 14.0f));
            juce::String valStr = (apvts_.getParameter(paramId_) != nullptr)
                ? apvts_.getParameter(paramId_)->getCurrentValueAsText()
                : juce::String(slider_.getValue(), 2);
            g.drawFittedText(valStr, labelArea, juce::Justification::centredTop, 1);
            return;
        }

        g.setColour((dimmed_ || unused_) ? Palette::kAsh : (tier_ == KnobTier::Hero ? Palette::kMoon : Palette::kMist));
        g.setFont(Fonts::sans(tier_ == KnobTier::Hero ? 14.5f : 13.5f, tier_ == KnobTier::Hero));
        juce::String text = labelText_;
        if (mappedCC_ >= 0) text += "  CC" + juce::String(mappedCC_);
        g.drawFittedText(text, labelArea, juce::Justification::centredTop, 1);
    }

private:
    // Slider that lets the knob claim mouse gestures (assign mode, MIDI learn, context menu)
    class KnobSlider : public juce::Slider {
    public:
        std::function<bool(const juce::MouseEvent&, int)> interceptor; // phase: 0 down, 1 drag, 2 up, 3 double
        std::function<void(bool)> onHoverChanged;

        void mouseDown(const juce::MouseEvent& e) override { if (!(interceptor && interceptor(e, 0))) Slider::mouseDown(e); }
        void mouseDrag(const juce::MouseEvent& e) override { if (!(interceptor && interceptor(e, 1))) Slider::mouseDrag(e); }
        void mouseUp(const juce::MouseEvent& e) override { if (!(interceptor && interceptor(e, 2))) Slider::mouseUp(e); }
        void mouseDoubleClick(const juce::MouseEvent& e) override { if (!(interceptor && interceptor(e, 3))) Slider::mouseDoubleClick(e); }
        void mouseEnter(const juce::MouseEvent& e) override { Slider::mouseEnter(e); if (onHoverChanged) onHoverChanged(true); }
        void mouseExit(const juce::MouseEvent& e) override { Slider::mouseExit(e); if (onHoverChanged) onHoverChanged(false); }
    };

    void updateDimming() {
        slider_.getProperties().set("dimmed", dimmed_ || unused_);
        slider_.repaint();
        repaint();
    }

    int labelHeight() const noexcept { return tier_ == KnobTier::Hero ? 22 : 20; }

    void setDropHover(bool h) {
        slider_.getProperties().set("dropHover", h);
        slider_.repaint();
    }

    bool interceptMouse(const juce::MouseEvent& e, int phase) {
        if (picking_) {
            if (phase == 0 && !e.mods.isPopupMenu()) { swallow_ = true; if (onPicked) onPicked(*modDest_); }
            return true;
        }
        if (swallow_) { // the rest of the click that picked it
            if (phase != 0) { swallow_ = phase != 2; return true; }
            swallow_ = false;
        }
        if (phase == 0 && modDest_.has_value() && onFocused) onFocused(*modDest_);
        if (phase == 0 && e.mods.isPopupMenu()) {
            showContextMenu();
            return true;
        }
        if (e.mods.isPopupMenu()) return true;

        if (midiLearn_ && midiLearn_->isLearnActive()) {
            if (phase == 0) {
                midiLearn_->setTargetParameterForLearn(paramId_);
                refreshVisualBadges();
            }
            return true;
        }

        return false;
    }

    void showContextMenu() {
        static constexpr std::array<float, 6> kDepths = { 0.5f, 0.25f, 0.1f, -0.1f, -0.25f, -0.5f };

        juce::PopupMenu menu;
        // Menus live on the desktop, outside the editor, so hand them our look explicitly
        menu.setLookAndFeel(&getLookAndFeel());
        menu.addSectionHeader(labelText_);
        menu.addItem(4, "Type a value...");
        menu.addItem(1, "Return to default");

        if (midiLearn_) {
            menu.addSeparator();
            menu.addItem(2, "Learn MIDI CC");
            if (mappedCC_ >= 0) menu.addItem(3, "Forget CC " + juce::String(mappedCC_));
        }

        if (modMatrix_ && modDest_.has_value()) {
            menu.addSeparator();
            menu.addSectionHeader("Moved by");
            juce::PopupMenu connect;
            connect.setLookAndFeel(&getLookAndFeel());
            const float unit = ric::mod::isPitchDestination(*modDest_) ? 0.5f : 1.0f; // an octave, a fifth or so, a step
            for (int i = 0; i < static_cast<int>(ric::mod::Source::Count); ++i) {
                const auto source = static_cast<ric::mod::Source>(i);
                const float curAmt = modMatrix_->getConnectionAmount(source, *modDest_);
                if (i == static_cast<int>(ric::mod::Source::Velocity)) connect.addSeparator();
                const bool on = std::abs(curAmt) >= 0.005f;
                const int baseId = 100 + i * 10;
                connect.addItem(baseId, ric::mod::getSourceName(source), !on, on);
                if (!on) continue;
                juce::PopupMenu sub;
                for (size_t d = 0; d < kDepths.size(); ++d)
                    sub.addItem(baseId + static_cast<int>(d) + 1, ric::mod::depthText(*modDest_, kDepths[d] * unit), true, std::abs(curAmt - kDepths[d] * unit) < 0.005f);
                sub.addSeparator();
                sub.addItem(baseId + 9, "Disconnect");
                menu.addSubMenu(ric::mod::getSourceName(source) + "   " + ric::mod::depthText(*modDest_, curAmt), sub);
            }
            menu.addSubMenu("Connect a source", connect);
            menu.addItem(99, "Disconnect all", hasRouting_);
        }

        juce::Component::SafePointer<PoeticKnob> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&slider_),
                           [safe](int result) {
                               if (safe == nullptr || result == 0) return;
                               auto& self = *safe;
                               if (result == 1) {
                                   if (auto* p = self.apvts_.getParameter(self.paramId_)) {
                                       p->beginChangeGesture();
                                       p->setValueNotifyingHost(p->getDefaultValue());
                                       p->endChangeGesture();
                                   }
                               } else if (result == 4) {
                                   self.startTyping();
                               } else if (result == 2 && self.midiLearn_) {
                                   self.midiLearn_->setTargetParameterForLearn(self.paramId_);
                               } else if (result == 3 && self.midiLearn_) {
                                   self.midiLearn_->clearMappingForParam(self.paramId_);
                               } else if (result == 99 && self.modMatrix_ && self.modDest_.has_value()) {
                                   self.modMatrix_->clearConnectionsForDest(*self.modDest_);
                               } else if (result >= 100 && self.modMatrix_ && self.modDest_.has_value()) {
                                   const int srcIdx = (result - 100) / 10;
                                   const int act = (result - 100) % 10;
                                   const auto dest = *self.modDest_;
                                   const float unit = ric::mod::isPitchDestination(dest) ? 0.5f : 1.0f;
                                   const float depth = act == 0 ? ric::mod::defaultDepth(dest)
                                                     : act <= static_cast<int>(kDepths.size()) ? kDepths[static_cast<size_t>(act - 1)] * unit : 0.0f;
                                   if (srcIdx < static_cast<int>(ric::mod::Source::Count))
                                       self.modMatrix_->assignOrUpdateConnection(static_cast<ric::mod::Source>(srcIdx), dest, depth);
                               }
                               self.refreshVisualBadges();
                           });
    }

    juce::AudioProcessorValueTreeState& apvts_;
    juce::String paramId_;
    juce::String labelText_;
    juce::Colour accentColour_;
    KnobTier tier_ = KnobTier::Medium;
    std::optional<ric::mod::Dest> modDest_;
    ric::mod::ModMatrix* modMatrix_ = nullptr;
    ric::core::MidiLearnManager* midiLearn_ = nullptr;

    bool picking_ = false, swallow_ = false;
    bool hasRouting_ = false;
    bool bipolar_ = false;
    bool dimmed_ = false;
    bool unused_ = false;
    bool hovered_ = false;
    int mappedCC_ = -1;

    std::unique_ptr<juce::TextEditor> typing_;
    KnobSlider slider_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment_;
};

} // namespace ric::ui
