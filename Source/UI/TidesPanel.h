#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PoeticLookAndFeel.h"
#include "PoeticKnob.h"
#include "../Core/LockFreeVisualFifo.h"
#include "../Core/ParameterDefinitions.h"
#include "../DSP/Modulation/ModMatrix.h"
#include <array>
#include <functional>
#include <optional>

namespace ric::ui {

namespace Tides {
    inline constexpr int kCount = static_cast<int>(ric::mod::Source::Count);
    inline constexpr int kHistory = 72;

    inline bool isLfo(int i) { return i >= 0 && i < 3; }
    inline bool isEnv(int i) { return i >= 3 && i < 6; }
    inline bool isLoom(int i) { return i == 6; }
    inline bool isPlaying(int i) { return i > 6; }
    inline bool isUnipolar(int i) { return !ric::mod::isBipolar(static_cast<ric::mod::Source>(i)); }

    inline juce::Colour colour(int i) {
        if (isLfo(i)) return Palette::kGold;
        if (isEnv(i)) return Palette::kRose;
        return isLoom(i) ? Palette::kIris : Palette::kPearl;
    }

    inline juce::String title(int i) {
        const auto name = ric::mod::getSourceName(static_cast<ric::mod::Source>(std::clamp(i, 0, kCount - 1)));
        return name == "LOOM" ? juce::String("Loom") : name;
    }

    // What it is, in a line or two
    inline juce::String about(int i) {
        static const char* const kAbout[kCount] = {
            "A slow swell", "A second current", "The undertow",
            "The loudness of each note", "Follows each note", "Follows each note",
            "A pattern that plays by itself",
            "How hard the key is struck. It already drives the strike of the body: the dial sets how much.",
            "The modulation wheel of your keyboard (MIDI controller 1).",
            "How hard you press a key once it is down. Each note has its own if your keyboard sends it.",
            "Sliding along a key on an MPE keyboard (MIDI controller 74).",
            "The pitch wheel, down and up. The dials set how many semitones it bends; what you add here comes on top.",
            "Where the key lies: nothing at middle C, more above it, less below.",
            "A different value for every note, up or down.",
        };
        return kAbout[std::clamp(i, 0, kCount - 1)];
    }

    inline void drawShapeIcon(juce::Graphics& g, int shape, juce::Rectangle<float> r, float thickness) {
        juce::Path p;
        constexpr int kPts = 40;
        for (int i = 0; i <= kPts; ++i) {
            const float t = static_cast<float>(i) / kPts;
            float v = 0.0f;
            switch (shape) {
                case 0: v = std::sin(t * juce::MathConstants<float>::twoPi); break;
                case 1: v = 1.0f - 4.0f * std::abs(std::round(t - 0.25f) - (t - 0.25f)); break;
                case 2: v = 2.0f * t - 1.0f; break;
                default: {
                    static constexpr float kSteps[5] = { 0.3f, -0.7f, 0.9f, -0.2f, 0.5f };
                    v = kSteps[std::min(4, static_cast<int>(t * 5.0f))];
                    break;
                }
            }
            const juce::Point<float> pt(r.getX() + t * r.getWidth(), r.getCentreY() - v * r.getHeight() * 0.45f);
            if (i == 0) p.startNewSubPath(pt); else p.lineTo(pt);
        }
        g.strokePath(p, juce::PathStrokeType(thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

//==============================================================================
// A modulation source you can select, and drag onto any glowing dial
class TideChip : public juce::Component, public juce::SettableTooltipClient {
public:
    std::function<void(int)> onSelect;

    explicit TideChip(int index) : index_(index) {
        setTooltip("Drag " + Tides::title(index) + " onto a dial to connect it, or click it to see and edit what it moves");
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    }

    void setSelected(bool s) { if (selected_ != s) { selected_ = s; repaint(); } }
    void setSubtitle(const juce::String& s) { if (subtitle_ != s) { subtitle_ = s; repaint(); } }
    void setRouteCount(int n) { if (routes_ != n) { routes_ = n; repaint(); } }

    void push(float value) {
        history_[write_] = value;
        write_ = (write_ + 1) % Tides::kHistory;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto r = getLocalBounds().toFloat().reduced(1.0f);
        const auto col = Tides::colour(index_);
        const bool hot = selected_ || isMouseOver();

        g.setColour(selected_ ? col.withAlpha(0.12f) : juce::Colours::white.withAlpha(hot ? 0.05f : 0.025f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(selected_ ? col.withAlpha(0.8f) : (hot ? col.withAlpha(0.4f) : Palette::kEdgeSoft));
        g.drawRoundedRectangle(r, 10.0f, selected_ ? 1.3f : 1.0f);

        // Live trace of the tide's recent past
        if (Tides::isPlaying(index_)) { paintPlaying(g, r, col); return; }
        auto trace = r.reduced(8.0f, 7.0f).withTrimmedTop(6.0f).removeFromRight(r.getWidth() * 0.27f);
        juce::Path p;
        const bool unipolar = Tides::isEnv(index_);
        for (int i = 0; i < Tides::kHistory; ++i) {
            const float v = history_[static_cast<size_t>((write_ + i) % Tides::kHistory)];
            const float yNorm = unipolar ? (1.0f - std::clamp(v, 0.0f, 1.0f)) : (0.5f - 0.5f * std::clamp(v, -1.0f, 1.0f));
            const juce::Point<float> pt(trace.getX() + trace.getWidth() * static_cast<float>(i) / (Tides::kHistory - 1),
                                        trace.getY() + yNorm * trace.getHeight());
            if (i == 0) p.startNewSubPath(pt); else p.lineTo(pt);
        }
        g.setColour(col.withAlpha(selected_ ? 0.95f : 0.6f));
        g.strokePath(p, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved));
        const auto last = p.getCurrentPosition();
        Draw::glow(g, last, 6.0f, col, 0.8f);

        auto text = r.reduced(9.0f, 3.0f);
        g.setColour(Palette::kMoon);
        g.setFont(Fonts::sans(12.0f, true));
        g.drawText(Tides::title(index_), text.removeFromTop(text.getHeight() * 0.5f), juce::Justification::centredLeft);
        g.setColour(Palette::kMist);
        g.setFont(Fonts::sans(12.5f));
        g.drawText(subtitle_, text.withWidth(r.getWidth() * 0.68f), juce::Justification::centredLeft);
        paintRoutes(g, r, col);
    }

    // The player's own controllers: a name and a bar with their present value
    void paintPlaying(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col) {
        g.setColour(Palette::kMoon);
        g.setFont(Fonts::sans(13.0f, true));
        g.drawText(Tides::title(index_), r.reduced(9.0f, 0.0f).withTrimmedBottom(6.0f), juce::Justification::centredLeft);
        const auto bar = r.reduced(9.0f, 0.0f).withTop(r.getBottom() - 8.0f).withHeight(3.0f);
        g.setColour(Palette::kEdge);
        g.fillRoundedRectangle(bar, 1.5f);
        const float v = std::clamp(history_[static_cast<size_t>((write_ + Tides::kHistory - 1) % Tides::kHistory)], -1.0f, 1.0f);
        const float from = Tides::isUnipolar(index_) ? 0.0f : 0.5f, to = Tides::isUnipolar(index_) ? v : 0.5f + 0.5f * v;
        g.setColour(col);
        g.fillRoundedRectangle(bar.getX() + std::min(from, to) * bar.getWidth(), bar.getY(), std::max(3.0f, std::abs(to - from) * bar.getWidth()), 3.0f, 1.5f);
        paintRoutes(g, r, col);
    }

    // How many dials it moves
    void paintRoutes(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col) {
        if (routes_ <= 0) return;
        const auto badge = juce::Rectangle<float>(r.getRight() - 17.0f, r.getY() - 1.0f, 17.0f, 15.0f);
        g.setColour(Palette::kDusk);
        g.fillRoundedRectangle(badge, 7.0f);
        g.setColour(col);
        g.setFont(Fonts::sans(12.0f, true));
        g.drawText(juce::String(routes_), badge, juce::Justification::centred);
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void mouseDown(const juce::MouseEvent&) override { if (onSelect) onSelect(index_); }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (e.getDistanceFromDragStart() < 6) return;
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this)) {
            if (!container->isDragAndDropActive()) {
                juce::Image img(juce::Image::ARGB, 28, 28, true);
                {
                    juce::Graphics ig(img);
                    Draw::glow(ig, { 14.0f, 14.0f }, 14.0f, Tides::colour(index_), 1.0f);
                    ig.setColour(Palette::kMoon);
                    ig.fillEllipse(10.0f, 10.0f, 8.0f, 8.0f);
                }
                container->startDragging(juce::String(kTideDragPrefix) + juce::String(index_), this,
                                         juce::ScaledImage(img), true);
            }
        }
    }

private:
    int index_ = 0;
    bool selected_ = false;
    int routes_ = 0;
    juce::String subtitle_;
    std::array<float, Tides::kHistory> history_{};
    int write_ = 0;
};

//==============================================================================
// Drawn LFO shape picker bound to a choice parameter
class ShapePicker : public juce::Component {
public:
    ShapePicker(juce::RangedAudioParameter& param, juce::Colour colour)
        : colour_(colour),
          attachment_(param, [this](float v) { shape_ = static_cast<int>(std::round(v)); repaint(); }, nullptr) {
        attachment_.sendInitialUpdate();
    }

    void paint(juce::Graphics& g) override {
        const float w = static_cast<float>(getWidth()) / 4.0f;
        for (int i = 0; i < 4; ++i) {
            auto cell = juce::Rectangle<float>(static_cast<float>(i) * w, 0.0f, w, static_cast<float>(getHeight())).reduced(2.0f);
            const bool on = i == shape_;
            g.setColour(on ? colour_.withAlpha(0.16f) : juce::Colours::white.withAlpha(0.03f));
            g.fillRoundedRectangle(cell, 7.0f);
            g.setColour(on ? colour_.withAlpha(0.8f) : Palette::kEdgeSoft);
            g.drawRoundedRectangle(cell, 7.0f, 1.0f);
            g.setColour(on ? colour_ : Palette::kMist);
            Tides::drawShapeIcon(g, i, cell.reduced(cell.getWidth() * 0.2f, cell.getHeight() * 0.28f), on ? 1.6f : 1.2f);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const int idx = std::clamp(static_cast<int>(static_cast<float>(e.x) / (static_cast<float>(getWidth()) / 4.0f)), 0, 3);
        attachment_.setValueAsCompleteGesture(static_cast<float>(idx));
    }

private:
    juce::Colour colour_;
    int shape_ = 0;
    juce::ParameterAttachment attachment_;
};

//==============================================================================
// Scrolling picture of an LFO's real output
// Drag it sideways to make the tide quicker or slower
class TideTrace : public juce::Component, public juce::SettableTooltipClient {
public:
    TideTrace() {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        setTooltip("Drag sideways to make the tide quicker or slower. Hold Shift for small steps, double-click to reset");
    }
    std::function<juce::RangedAudioParameter*()> speed; // the rate, or the division while synced

    void mouseDown(const juce::MouseEvent& e) override {
        dragged_ = speed != nullptr ? speed() : nullptr;
        if (dragged_ == nullptr) return;
        lastX_ = e.position.x;
        at_ = dragged_->getValue();
        dragged_->beginChangeGesture();
        repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragged_ == nullptr) return;
        at_ = std::clamp(at_ + (e.position.x - lastX_) / static_cast<float>(getWidth()) * (e.mods.isShiftDown() ? 0.2f : 1.0f), 0.0f, 1.0f);
        lastX_ = e.position.x;
        dragged_->setValueNotifyingHost(at_);
    }
    void mouseUp(const juce::MouseEvent&) override {
        if (dragged_ != nullptr) dragged_->endChangeGesture();
        dragged_ = nullptr;
        repaint();
    }
    void mouseDoubleClick(const juce::MouseEvent&) override {
        if (auto* p = speed != nullptr ? speed() : nullptr) p->setValueNotifyingHost(p->getDefaultValue());
    }

    void setColour(juce::Colour c) { colour_ = c; }
    // LFOs can be dragged; what the player does is only shown
    void setKind(bool draggable, bool unipolar) {
        unipolar_ = unipolar;
        setMouseCursor(draggable ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        setTooltip(draggable ? "Drag sideways to make it quicker or slower. Hold Shift for small steps, double-click to reset" : "");
    }
    void setHistory(const std::array<float, Tides::kHistory>& h, int write) { history_ = h; write_ = write; repaint(); }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        g.setColour(Palette::kWell.withAlpha(0.8f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(Palette::kEdgeSoft);
        g.drawRoundedRectangle(r.reduced(0.5f), 10.0f, 1.0f);
        r = r.reduced(10.0f, 10.0f);

        g.setColour(Palette::kEdgeSoft);
        const float zero = unipolar_ ? r.getBottom() : r.getCentreY(), reach = unipolar_ ? r.getHeight() : r.getHeight() * 0.5f;
        g.drawHorizontalLine(static_cast<int>(zero), r.getX(), r.getRight());

        juce::Path p;
        for (int i = 0; i < Tides::kHistory; ++i) {
            const float v = std::clamp(history_[static_cast<size_t>((write_ + i) % Tides::kHistory)], -1.0f, 1.0f);
            const juce::Point<float> pt(r.getX() + r.getWidth() * static_cast<float>(i) / (Tides::kHistory - 1),
                                        zero - v * reach);
            if (i == 0) p.startNewSubPath(pt); else p.lineTo(pt);
        }
        juce::Path fill(p);
        fill.lineTo(r.getRight(), zero);
        fill.lineTo(r.getX(), zero);
        fill.closeSubPath();
        g.setColour(colour_.withAlpha(0.10f));
        g.fillPath(fill);
        g.setColour(colour_);
        g.strokePath(p, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved));
        const auto last = p.getCurrentPosition();
        Draw::glow(g, last, 10.0f, colour_, 0.9f);
        g.setColour(Palette::kMoon);
        g.fillEllipse(last.x - 2.0f, last.y - 2.0f, 4.0f, 4.0f);
        if (dragged_ != nullptr) {
            g.setFont(Fonts::sans(13.5f));
            g.drawText(dragged_->getCurrentValueAsText(), getLocalBounds().reduced(10, 5), juce::Justification::topLeft);
        }
    }

private:
    juce::RangedAudioParameter* dragged_ = nullptr;
    float lastX_ = 0.0f, at_ = 0.0f;
    juce::Colour colour_ = Palette::kGold;
    bool unipolar_ = false;
    std::array<float, Tides::kHistory> history_{};
    int write_ = 0;
};

//==============================================================================
// ADSR you can shape by hand: drag the peak (attack), the shoulder (decay & sustain), the tail (release)
class EnvelopeView : public juce::Component, public juce::SettableTooltipClient {
public:
    EnvelopeView(juce::AudioProcessorValueTreeState& apvts, const char* a, const char* d, const char* s, const char* r)
        : params_{ apvts.getParameter(a), apvts.getParameter(d), apvts.getParameter(s), apvts.getParameter(r) } {
        for (size_t i = 0; i < 4; ++i) {
            attachments_[i] = std::make_unique<juce::ParameterAttachment>(*params_[i], [this](float) { repaint(); }, nullptr);
        }
    }

    void setLiveLevel(float v) {
        if (std::abs(v - live_) > 0.002f) { live_ = v; repaint(); }
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        g.setColour(Palette::kWell.withAlpha(0.8f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(Palette::kEdgeSoft);
        g.drawRoundedRectangle(r.reduced(0.5f), 10.0f, 1.0f);

        const auto pts = points();
        juce::Path p;
        p.startNewSubPath(pts[0]);
        // curved decay & release, like the engine's exponential segments
        p.lineTo(pts[1]);
        p.quadraticTo({ pts[1].x + (pts[2].x - pts[1].x) * 0.15f, pts[2].y }, pts[2]);
        p.lineTo(pts[3]);
        p.quadraticTo({ pts[3].x + (pts[4].x - pts[3].x) * 0.15f, pts[4].y }, pts[4]);

        juce::Path fill(p);
        fill.lineTo(pts[0]);
        fill.closeSubPath();
        juce::ColourGradient grad(Palette::kRose.withAlpha(0.22f), 0.0f, pts[1].y, Palette::kRose.withAlpha(0.02f), 0.0f, pts[0].y, false);
        g.setGradientFill(grad);
        g.fillPath(fill);
        g.setColour(Palette::kRose);
        g.strokePath(p, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Live level of the newest voice's envelope
        if (live_ > 0.002f) {
            const float y = pts[0].y - live_ * (pts[0].y - pts[1].y);
            g.setColour(Palette::kGold.withAlpha(0.35f));
            Draw::dashedLine(g, { pts[0].x, y, pts[4].x, y }, 3.0f, 4.0f, 1.0f);
        }

        for (int i = 1; i <= 4; ++i) {
            if (i == 2) continue; // the sustain tail end is not a handle
            const int handle = i == 1 ? 0 : (i == 3 ? 1 : 2);
            const auto c = pts[static_cast<size_t>(i)];
            const bool hot = hoverHandle_ == handle || dragHandle_ == handle;
            Draw::glow(g, c, hot ? 12.0f : 8.0f, Palette::kRose, hot ? 0.9f : 0.5f);
            g.setColour(Palette::kMoon);
            g.fillEllipse(c.x - 3.0f, c.y - 3.0f, 6.0f, 6.0f);
        }

        g.setFont(Fonts::sans(12.0f));
        g.setColour(Palette::kFaint);
        static const char* const names[] = { "A", "D", "S", "R" };
        for (size_t i = 0; i < 4; ++i)
            g.drawText(names[i], juce::Rectangle<float>(pts[i].x - 6.0f, r.getBottom() - 15.0f, pts[i + 1].x - pts[i].x + 12.0f, 13.0f), juce::Justification::centred);

        // The point under the mouse says what it is set to
        if (const int shown = dragHandle_ >= 0 ? dragHandle_ : hoverHandle_; shown >= 0) {
            const auto text = [this](size_t i) { return params_[i]->getCurrentValueAsText(); };
            g.setFont(Fonts::sans(13.5f));
            g.setColour(Palette::kMoon);
            g.drawText(shown == 0 ? "Attack " + text(0) : (shown == 1 ? "Decay " + text(1) + ", sustain " + text(2) : "Release " + text(3)),
                       r.reduced(12.0f, 5.0f), juce::Justification::topRight);
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (const int h = handleAt(e.position); h >= 0)
            for (auto i : involved(h)) attachments_[i]->setValueAsCompleteGesture(params_[i]->convertFrom0to1(params_[i]->getDefaultValue()));
    }

    void mouseMove(const juce::MouseEvent& e) override {
        const int h = handleAt(e.position);
        if (h != hoverHandle_) { hoverHandle_ = h; repaint(); }
        setMouseCursor(h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit(const juce::MouseEvent&) override { hoverHandle_ = -1; repaint(); }

    void mouseDown(const juce::MouseEvent& e) override {
        dragHandle_ = handleAt(e.position);
        if (dragHandle_ < 0) return;
        for (auto i : involved(dragHandle_)) attachments_[i]->beginGesture();
        startNorm_ = { norm(0), norm(1), norm(2), norm(3) };
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragHandle_ < 0) return;
        const auto inner = plotArea();
        const float dx = static_cast<float>(e.getDistanceFromDragStartX()) / (inner.getWidth() * kSegment);
        const float dy = static_cast<float>(e.getDistanceFromDragStartY()) / inner.getHeight();
        switch (dragHandle_) {
            case 0: setNorm(0, startNorm_[0] + dx); break;
            case 1: setNorm(1, startNorm_[1] + dx); setNorm(2, startNorm_[2] - dy); break;
            case 2: setNorm(3, startNorm_[3] + dx); break;
            default: break;
        }
    }

    void mouseUp(const juce::MouseEvent&) override {
        if (dragHandle_ >= 0)
            for (auto i : involved(dragHandle_)) attachments_[i]->endGesture();
        dragHandle_ = -1;
    }

private:
    static constexpr float kSegment = 0.27f; // share of the width each timed stage may take

    juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat().reduced(12.0f, 12.0f).withTrimmedBottom(6.0f); }
    float norm(size_t i) const { return params_[i]->getValue(); }

    void setNorm(size_t i, float v) {
        const auto& range = params_[i]->getNormalisableRange();
        attachments_[i]->setValueAsPartOfGesture(range.convertFrom0to1(std::clamp(v, 0.0f, 1.0f)));
    }

    static std::vector<size_t> involved(int handle) {
        if (handle == 0) return { 0 };
        if (handle == 1) return { 1, 2 };
        return { 3 };
    }

    std::array<juce::Point<float>, 5> points() const {
        const auto r = plotArea();
        const float w = r.getWidth();
        const float a = 0.02f + norm(0) * kSegment;
        const float d = 0.02f + norm(1) * kSegment;
        const float s = norm(2);
        const float rel = 0.02f + norm(3) * kSegment;
        const float hold = std::max(0.06f, 1.0f - (a + d + rel));
        const float x0 = r.getX();
        const float bottom = r.getBottom();
        const float top = r.getY();
        const float susY = bottom - s * (bottom - top);
        const float xA = x0 + a * w;
        const float xD = xA + d * w;
        const float xS = std::min(r.getRight() - rel * w, xD + hold * w);
        return { juce::Point<float>{ x0, bottom }, { xA, top }, { xD, susY }, { xS, susY }, { std::min(r.getRight(), xS + rel * w), bottom } };
    }

    int handleAt(juce::Point<float> p) const {
        const auto pts = points();
        const std::array<juce::Point<float>, 3> handles = { pts[1], pts[2], pts[4] };
        int best = -1;
        float bestD = 14.0f;
        for (int i = 0; i < 3; ++i) {
            const float dd = handles[static_cast<size_t>(i)].getDistanceFrom(p);
            if (dd < bestD) { bestD = dd; best = i; }
        }
        return best;
    }

    std::array<juce::RangedAudioParameter*, 4> params_;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 4> attachments_;
    std::array<float, 4> startNorm_{};
    int dragHandle_ = -1;
    int hoverHandle_ = -1;
    float live_ = 0.0f;
};

//==============================================================================
// The generative loom: sixteen remembered steps, the loop that is woven, the step now sounding
class LoomView : public juce::Component {
public:
    void update(const ric::core::VisualSnapshot& s) {
        snap_ = s;
        if (s.loomTrigT1) flashT1_ = 1.0f;
        if (s.loomTrigT3) flashT3_ = 1.0f;
        flashT1_ *= 0.88f;
        flashT3_ *= 0.88f;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        g.setColour(Palette::kWell.withAlpha(0.8f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(Palette::kEdgeSoft);
        g.drawRoundedRectangle(r.reduced(0.5f), 10.0f, 1.0f);
        r = r.reduced(12.0f, 12.0f);

        const bool on = snap_.loomEnabled;
        const int len = std::clamp(static_cast<int>(snap_.loomLength), 1, 16);
        const float stepW = r.getWidth() / 16.0f;
        auto pos = [&](int i) {
            const float v = std::clamp(snap_.loomStepsX1[static_cast<size_t>(i)], -1.0f, 1.0f);
            return juce::Point<float>(r.getX() + stepW * (static_cast<float>(i) + 0.5f), r.getCentreY() - v * r.getHeight() * 0.42f);
        };

        juce::Path woven;
        for (int i = 0; i < len; ++i) {
            if (i == 0) woven.startNewSubPath(pos(i)); else woven.lineTo(pos(i));
        }
        if (len > 2) woven.closeSubPath();
        g.setColour(Palette::kIris.withAlpha(on ? 0.35f : 0.12f));
        g.strokePath(woven, juce::PathStrokeType(1.0f));

        for (int i = 0; i < 16; ++i) {
            const auto p = pos(i);
            const bool inLoop = i < len;
            const bool current = on && i == static_cast<int>(snap_.loomStep);
            if (current) {
                Draw::glow(g, p, 12.0f + flashT1_ * 10.0f, Palette::kGold, 0.9f);
                if (flashT3_ > 0.05f) {
                    g.setColour(Palette::kIris.withAlpha(flashT3_));
                    const float rr = 6.0f + (1.0f - flashT3_) * 14.0f;
                    g.drawEllipse(p.x - rr, p.y - rr, rr * 2.0f, rr * 2.0f, 1.0f);
                }
            }
            const float sz = current ? 6.0f : (inLoop ? 4.0f : 2.4f);
            g.setColour(current ? Palette::kMoon : (inLoop ? Palette::kIris.withAlpha(on ? 0.9f : 0.4f) : Palette::kFaint.withAlpha(0.5f)));
            g.fillEllipse(p.x - sz * 0.5f, p.y - sz * 0.5f, sz, sz);
        }

        if (!on) {
            g.setFont(Fonts::sans(13.5f));
            g.setColour(Palette::kMist);
            g.drawText("The loom is off", r, juce::Justification::centredBottom);
        }
    }

private:
    ric::core::VisualSnapshot snap_{};
    float flashT1_ = 0.0f;
    float flashT3_ = 0.0f;
};

//==============================================================================
// One line per connection: drag it sideways for the depth, click the cross to disconnect
class RoutingList : public juce::Component {
public:
    static constexpr int kRow = 28;
    explicit RoutingList(ric::mod::ModMatrix& m) : matrix_(m) {}
    std::function<juce::String(ric::mod::Dest)> nameOf;

    // Two ways to read the matrix: a source and the dials it moves, or a dial and the sources moving it
    void setSource(int src) { source_ = src; destMode_ = false; rebuild(); }
    void setDest(ric::mod::Dest d) { dest_ = d; destMode_ = true; rebuild(); }
    bool isDestMode() const noexcept { return destMode_; }
    ric::mod::Dest getDest() const noexcept { return dest_; }
    juce::String destName(ric::mod::Dest d) const { return nameOf ? nameOf(d) : ric::mod::getDestName(d); }

    void refreshIfChanged() {
        if (matrix_.getVersion() != seenVersion_) rebuild();
    }
    void fit() {
        if (auto* v = findParentComponentOfClass<juce::Viewport>())
            setSize(v->getWidth() - (getRouteCount() * kRow > v->getHeight() ? v->getScrollBarThickness() : 0), std::max(v->getHeight(), getRouteCount() * kRow));
    }

    int getRouteCount() const noexcept { return static_cast<int>(rows_.size()); }

    void paint(juce::Graphics& g) override {
        if (rows_.empty()) {
            g.setFont(Fonts::sans(14.0f));
            g.setColour(Palette::kMist);
            g.drawFittedText(destMode_ ? "Nothing moves this dial.\nAdd a source below."
                                       : Tides::title(source_) + " moves nothing.\nAdd a destination below, or drag\nits name onto a dial.",
                             getLocalBounds().reduced(8), juce::Justification::centred, 3);
            return;
        }
        for (size_t i = 0; i < rows_.size(); ++i) {
            const auto row = rowBounds(static_cast<int>(i));
            const auto& route = rows_[i];
            const auto col = Tides::colour(static_cast<int>(route.source));
            const bool hot = static_cast<int>(i) == hoverRow_ || static_cast<int>(i) == dragRow_;

            g.setColour(juce::Colours::white.withAlpha(hot ? 0.08f : 0.035f));
            g.fillRoundedRectangle(row, 6.0f);

            // depth bar from the centre
            const auto bar = juce::Rectangle<float>(row.getX() + kName, row.getCentreY() - 3.0f, row.getWidth() - kName - 86.0f, 6.0f);
            g.setColour(Palette::kEdge);
            g.fillRoundedRectangle(bar, 3.0f);
            const float cx = bar.getCentreX();
            const float span = std::clamp(route.amount * (ric::mod::isPitchDestination(route.dest) ? 2.0f : 1.0f), -1.0f, 1.0f) * bar.getWidth() * 0.5f;
            g.setColour(col);
            g.fillRoundedRectangle(std::min(cx, cx + span), bar.getY(), std::max(3.0f, std::abs(span)), bar.getHeight(), 3.0f);

            g.setFont(Fonts::sans(14.0f));
            g.setColour(Palette::kMoon);
            g.drawFittedText(destMode_ ? Tides::title(static_cast<int>(route.source)) : destName(route.dest),
                             row.reduced(9.0f, 0.0f).withWidth(kName - 16.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            g.setColour(col);
            g.drawText(ric::mod::depthText(route.dest, route.amount),
                       juce::Rectangle<float>(row.getRight() - 84.0f, row.getY(), 58.0f, row.getHeight()), juce::Justification::centredRight);

            const auto x = closeBounds(row);
            g.setColour(hot ? Palette::kMoon : Palette::kFaint);
            g.drawLine(x.getX(), x.getY(), x.getRight(), x.getBottom(), 1.5f);
            g.drawLine(x.getRight(), x.getY(), x.getX(), x.getBottom(), 1.5f);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override {
        const int r = rowAt(e.position);
        setMouseCursor(r < 0 ? juce::MouseCursor::NormalCursor : closeBounds(rowBounds(r)).expanded(6.0f).contains(e.position) ? juce::MouseCursor::PointingHandCursor
                                                                                                                               : juce::MouseCursor::LeftRightResizeCursor);
        if (r != hoverRow_) { hoverRow_ = r; repaint(); }
    }
    void mouseExit(const juce::MouseEvent&) override { hoverRow_ = -1; repaint(); }

    void mouseDown(const juce::MouseEvent& e) override {
        const int r = rowAt(e.position);
        if (r < 0) return;
        const auto route = rows_[static_cast<size_t>(r)];
        if (closeBounds(rowBounds(r)).expanded(6.0f).contains(e.position)) {
            matrix_.assignOrUpdateConnection(route.source, route.dest, 0.0f);
            rebuild();
            return;
        }
        dragRow_ = r;
        lastX_ = e.position.x;
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(rows_.size())) return;
        auto& route = rows_[static_cast<size_t>(dragRow_)];
        const float speed = (ric::mod::isPitchDestination(route.dest) ? 0.25f : 1.0f) * (e.mods.isShiftDown() ? 0.2f : 1.0f);
        dragged_ = std::clamp((dragging_ ? dragged_ : route.amount) + (e.position.x - lastX_) / 130.0f * speed, -1.0f, 1.0f);
        dragging_ = true;
        lastX_ = e.position.x;
        // keep the row alive while dragging through zero
        route.amount = std::abs(dragged_) < 0.006f ? (dragged_ < 0.0f ? -0.006f : 0.006f) : dragged_;
        matrix_.assignOrUpdateConnection(route.source, route.dest, route.amount);
        seenVersion_ = matrix_.getVersion();
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override { dragRow_ = -1; dragging_ = false; }

private:
    static constexpr float kName = 138.0f;
    juce::Rectangle<float> rowBounds(int i) const {
        return { 0.0f, static_cast<float>(i * kRow), static_cast<float>(getWidth()), static_cast<float>(kRow - 3) };
    }
    static juce::Rectangle<float> closeBounds(juce::Rectangle<float> row) {
        return { row.getRight() - 18.0f, row.getCentreY() - 4.0f, 8.0f, 8.0f };
    }
    int rowAt(juce::Point<float> p) const {
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rowBounds(static_cast<int>(i)).contains(p)) return static_cast<int>(i);
        return -1;
    }

    void rebuild() {
        seenVersion_ = matrix_.getVersion();
        rows_.clear();
        for (const auto& s : matrix_.getSlots()) {
            const bool match = destMode_ ? s.dest == dest_ : static_cast<int>(s.source) == source_;
            if (s.enabled && match) rows_.push_back(s);
        }
        std::sort(rows_.begin(), rows_.end(), [this](const auto& a, const auto& b) {
            return destMode_ ? a.source < b.source : a.dest < b.dest;
        });
        dragRow_ = -1;
        dragging_ = false;
        fit();
        repaint();
    }

    ric::mod::ModMatrix& matrix_;
    int source_ = 0;
    ric::mod::Dest dest_ = ric::mod::Dest::OscTimbre;
    bool destMode_ = false;
    uint32_t seenVersion_ = 0xFFFFFFFFu;
    std::vector<ric::mod::ModSlot> rows_;
    int hoverRow_ = -1;
    int dragRow_ = -1;
    bool dragging_ = false;
    float lastX_ = 0.0f, dragged_ = 0.0f;
};

//==============================================================================
class TidesPanel : public juce::Component {
public:
    std::function<void(int)> onSelected;                             // another source was chosen
    std::function<void(std::optional<ric::mod::Source>)> onPick;     // wait for one click on a dial, or stop waiting
    std::function<juce::String(ric::mod::Dest)> nameOf;              // what the window calls a destination now
    std::function<void()> onRoutingChanged;

    TidesPanel(juce::AudioProcessorValueTreeState& apvts,
               ric::mod::ModMatrix& matrix,
               ric::core::MidiLearnManager& midiLearn)
        : apvts_(apvts), matrix_(matrix), routing_(matrix) {
        using namespace ric::params;

        for (int i = 0; i < Tides::kCount; ++i) {
            chips_[static_cast<size_t>(i)] = std::make_unique<TideChip>(i);
            chips_[static_cast<size_t>(i)]->onSelect = [this](int idx) { select(idx); };
            addAndMakeVisible(*chips_[static_cast<size_t>(i)]);
        }

        // LFO pages
        const char* rateIds[3]  = { ID::lfo1Rate, ID::lfo2Rate, ID::lfo3Rate };
        const char* shapeIds[3] = { ID::lfo1Shape, ID::lfo2Shape, ID::lfo3Shape };
        const char* syncIds[3]  = { ID::lfo1Sync, ID::lfo2Sync, ID::lfo3Sync };
        const char* divIds[3]   = { ID::lfo1Division, ID::lfo2Division, ID::lfo3Division };
        for (size_t i = 0; i < 3; ++i) {
            auto& page = lfoPages_[i];
            page.rate = std::make_unique<PoeticKnob>(apvts, rateIds[i], "Rate", Palette::kGold, KnobTier::Medium, std::nullopt, nullptr, &midiLearn);
            page.rate->setTooltipText("How quickly this tide rises and falls");
            page.shape = std::make_unique<ShapePicker>(*apvts.getParameter(shapeIds[i]), Palette::kGold);
            addChildComponent(*page.rate);
            addChildComponent(*page.shape);

            page.sync = std::make_unique<juce::TextButton>("Sync");
            page.sync->setClickingTogglesState(true);
            page.sync->setColour(juce::TextButton::buttonOnColourId, Palette::kGold);
            page.sync->setTooltip("Follow the host tempo, locked to the bar while it plays");
            page.syncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, syncIds[i], *page.sync);
            page.division = std::make_unique<juce::ComboBox>();
            page.division->addItemList(kLfoDivisionNames, 1);
            page.division->setColour(juce::ComboBox::focusedOutlineColourId, Palette::kGold);
            page.division->setTooltip("One full rise and fall per ...");
            page.divisionAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(apvts, divIds[i], *page.division);
            addChildComponent(*page.sync);
            addChildComponent(*page.division);
        }
        addChildComponent(trace_);
        trace_.speed = [this]() -> juce::RangedAudioParameter* {
            if (!Tides::isLfo(selected_)) return nullptr;
            const char* rates[3] = { ID::lfo1Rate, ID::lfo2Rate, ID::lfo3Rate };
            const char* syncs[3] = { ID::lfo1Sync, ID::lfo2Sync, ID::lfo3Sync };
            const char* divisions[3] = { ID::lfo1Division, ID::lfo2Division, ID::lfo3Division };
            const bool synced = apvts_.getRawParameterValue(syncs[selected_])->load() > 0.5f;
            return apvts_.getParameter(synced ? divisions[selected_] : rates[selected_]);
        };

        // ENV pages
        const char* aIds[3] = { ID::env1Attack, ID::env2Attack, ID::env3Attack };
        const char* dIds[3] = { ID::env1Decay, ID::env2Decay, ID::env3Decay };
        const char* sIds[3] = { ID::env1Sustain, ID::env2Sustain, ID::env3Sustain };
        const char* rIds[3] = { ID::env1Release, ID::env2Release, ID::env3Release };
        for (size_t i = 0; i < 3; ++i) {
            auto& page = envPages_[i];
            page.view = std::make_unique<EnvelopeView>(apvts, aIds[i], dIds[i], sIds[i], rIds[i]);
            page.knobs[0] = std::make_unique<PoeticKnob>(apvts, aIds[i], "Attack", Palette::kRose, KnobTier::Trim, std::nullopt, nullptr, &midiLearn);
            page.knobs[1] = std::make_unique<PoeticKnob>(apvts, dIds[i], "Decay", Palette::kRose, KnobTier::Trim, std::nullopt, nullptr, &midiLearn);
            page.knobs[2] = std::make_unique<PoeticKnob>(apvts, sIds[i], "Sustain", Palette::kRose, KnobTier::Trim, std::nullopt, nullptr, &midiLearn);
            page.knobs[3] = std::make_unique<PoeticKnob>(apvts, rIds[i], "Release", Palette::kRose, KnobTier::Trim, std::nullopt, nullptr, &midiLearn);
            page.view->setTooltip("Drag the points to shape the envelope. Double-click one to reset it");
            addChildComponent(*page.view);
            for (auto& k : page.knobs) addChildComponent(*k);
        }

        // Loom page
        auto setupToggle = [&](juce::TextButton& b, const char* id, juce::Colour c, std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>& att) {
            b.setClickingTogglesState(true);
            b.setColour(juce::TextButton::buttonOnColourId, c);
            addChildComponent(b);
            att = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, id, b);
        };
        setupToggle(loomOn_, ID::marblesEnable, Palette::kIris, loomOnAttach_);
        setupToggle(loomSync_, ID::marblesTempoSync, Palette::kGold, loomSyncAttach_);
        loomOn_.setTooltip("Let the loom play: it weaves notes and strums on its own");
        loomSync_.setTooltip("Follow the host tempo instead of the free rate");
        loomDivision_.addItemList(kMarblesDivisionNames, 1);
        loomDivision_.setColour(juce::ComboBox::focusedOutlineColourId, Palette::kIris);
        addChildComponent(loomDivision_);
        loomDivisionAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(apvts, ID::marblesDivision, loomDivision_);
        loomDivision_.setTooltip("The loom's step length when following the host");
        loomTarget_.addItemList(kLoomPitchTargetNames, 1);
        loomTarget_.setColour(juce::ComboBox::focusedOutlineColourId, Palette::kIris);
        loomTarget_.setTooltip("Where the loom's melody goes: the voice, the body, both - or nowhere, keeping only its rhythm");
        addChildComponent(loomTarget_);
        loomTargetAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(apvts, ID::marblesPitchTarget, loomTarget_);
        addChildComponent(loomView_);

        struct LoomKnobDef { const char* id; const char* label; const char* tip; };
        const LoomKnobDef loomDefs[6] = {
            { ID::marblesRate,   "Rate",    "Free-running pace of the loom" },
            { ID::marblesDejaVu, "Deja Vu", "Left: always new. Centre: the loop repeats. Right: the loop is shuffled" },
            { ID::marblesSpread, "Spread",  "How far the woven notes wander from the centre" },
            { ID::marblesSteps,  "Steps",   "Smooth glides below the middle, scale steps above it" },
            { ID::marblesLength, "Length",  "How many steps the loop remembers" },
            { ID::marblesJitter, "Drift",   "How loosely the loom keeps time" },
        };
        for (size_t i = 0; i < loomKnobs_.size(); ++i) {
            loomKnobs_[i] = std::make_unique<PoeticKnob>(apvts, loomDefs[i].id, loomDefs[i].label, Palette::kIris, KnobTier::Trim, std::nullopt, nullptr, &midiLearn);
            loomKnobs_[i]->setTooltipText(loomDefs[i].tip);
            addChildComponent(*loomKnobs_[i]);
        }

        // Routing
        strikeKnob_ = std::make_unique<PoeticKnob>(apvts, ID::velocityToStrike, "To strike", Palette::kPearl, KnobTier::Medium, std::nullopt, nullptr, &midiLearn);
        strikeKnob_->setTooltipText("How much a harder key strikes the body harder. At nothing every note strikes alike");
        bendKnob_ = std::make_unique<PoeticKnob>(apvts, ID::bendRange, "Range", Palette::kPearl, KnobTier::Medium, std::nullopt, nullptr, &midiLearn);
        bendKnob_->setTooltipText("Pitch bend range in semitones, for ordinary keyboards");
        mpeBendKnob_ = std::make_unique<PoeticKnob>(apvts, ID::mpeBendRange, "MPE range", Palette::kPearl, KnobTier::Medium, std::nullopt, nullptr, &midiLearn);
        mpeBendKnob_->setTooltipText("Pitch bend range of single notes, on MIDI channels 2 to 16");
        for (auto* k : { strikeKnob_.get(), bendKnob_.get(), mpeBendKnob_.get() }) addChildComponent(*k);

        // Routing
        routing_.nameOf = [this](ric::mod::Dest d) { return nameOf ? nameOf(d) : ric::mod::getDestName(d); };
        routingView_.setViewedComponent(&routing_, false);
        routingView_.setScrollBarsShown(true, false);
        routingView_.setScrollBarThickness(9);
        addAndMakeVisible(routingView_);
        addBtn_.onClick = [this]() { showAddMenu(); };
        addAndMakeVisible(addBtn_);
        pickBtn_.setTooltip("Then click the dial this should move. One click, and dials turn as usual again. Esc cancels");
        pickBtn_.setColour(juce::TextButton::buttonOnColourId, Palette::kRose);
        pickBtn_.onClick = [this]() {
            if (onPick) onPick(picking_ ? std::nullopt : std::optional<ric::mod::Source>(static_cast<ric::mod::Source>(selected_)));
        };
        addAndMakeVisible(pickBtn_);
        clearBtn_.onClick = [this]() {
            if (routing_.isDestMode()) matrix_.clearConnectionsForDest(routing_.getDest());
            else matrix_.clearConnectionsForSource(static_cast<ric::mod::Source>(selected_));
            if (onRoutingChanged) onRoutingChanged();
        };
        addAndMakeVisible(clearBtn_);

        select(0);
    }

    int getSelected() const noexcept { return selected_; }

    std::vector<PoeticKnob*> getKnobs() {
        std::vector<PoeticKnob*> out;
        for (auto& p : lfoPages_) out.push_back(p.rate.get());
        for (auto& p : envPages_) for (auto& k : p.knobs) out.push_back(k.get());
        for (auto& k : loomKnobs_) out.push_back(k.get());
        for (auto* k : { strikeKnob_.get(), bendKnob_.get(), mpeBendKnob_.get() }) out.push_back(k);
        return out;
    }

    void setPicking(bool on) {
        picking_ = on;
        pickBtn_.setToggleState(on, juce::dontSendNotification);
        pickBtn_.setButtonText(on ? "Click a dial..." : "Pick a dial");
        repaint();
    }

    // Everything the shown source can move, or everything that can move the shown dial. Ticked ones are connected
    juce::PopupMenu makeAddMenu() {
        using namespace ric::mod;
        juce::PopupMenu menu;
        const auto add = [&](Source s, Dest d, const juce::String& text) {
            const bool on = std::abs(matrix_.getConnectionAmount(s, d)) >= 0.005f;
            menu.addItem(text, true, on, [safe = juce::Component::SafePointer<TidesPanel>(this), s, d, on] {
                if (safe == nullptr) return;
                safe->matrix_.assignOrUpdateConnection(s, d, on ? 0.0f : defaultDepth(d));
                safe->refreshRouting();
                if (safe->onRoutingChanged) safe->onRoutingChanged();
            });
        };
        if (routing_.isDestMode()) {
            for (int i = 0; i < Tides::kCount; ++i) {
                if (i == static_cast<int>(Source::Velocity)) menu.addSeparator();
                add(static_cast<Source>(i), routing_.getDest(), Tides::title(i));
            }
            return menu;
        }
        const auto s = static_cast<Source>(selected_);
        const auto stage = [&](const char* name, Dest from, Dest to) {
            menu.addSectionHeader(name);
            for (int d = static_cast<int>(from); d <= static_cast<int>(to); ++d)
                add(s, static_cast<Dest>(d), routing_.destName(static_cast<Dest>(d)).fromFirstOccurrenceOf(": ", false, false));
        };
        stage("Voice & exciter", Dest::OscTune, Dest::DirectMix);
        add(s, Dest::Level, "Loudness of the note");
        menu.addColumnBreak();
        stage("Resonator", Dest::RingsStructure, Dest::RingsTune);
        menu.addColumnBreak();
        stage("Clouds & space", Dest::CloudsPosition, Dest::CloudsDryWet);
        return menu;
    }

    void select(int idx) {
        selected_ = std::clamp(idx, 0, Tides::kCount - 1);
        for (int i = 0; i < Tides::kCount; ++i) chips_[static_cast<size_t>(i)]->setSelected(i == selected_);

        for (size_t i = 0; i < 3; ++i) {
            const bool vis = static_cast<int>(i) == selected_;
            lfoPages_[i].rate->setVisible(vis);
            lfoPages_[i].shape->setVisible(vis);
            lfoPages_[i].sync->setVisible(vis);
            lfoPages_[i].division->setVisible(vis);
        }
        trace_.setVisible(Tides::isLfo(selected_) || Tides::isPlaying(selected_));
        trace_.setColour(Tides::colour(selected_));
        trace_.setKind(Tides::isLfo(selected_), Tides::isUnipolar(selected_));
        strikeKnob_->setVisible(selected_ == static_cast<int>(ric::mod::Source::Velocity));
        for (auto* k : { bendKnob_.get(), mpeBendKnob_.get() }) k->setVisible(selected_ == static_cast<int>(ric::mod::Source::Bend));

        for (size_t i = 0; i < 3; ++i) {
            const bool vis = static_cast<int>(i) + 3 == selected_;
            envPages_[i].view->setVisible(vis);
            for (auto& k : envPages_[i].knobs) k->setVisible(vis);
        }

        const bool loom = Tides::isLoom(selected_);
        loomOn_.setVisible(loom);
        loomSync_.setVisible(loom);
        loomDivision_.setVisible(loom);
        loomTarget_.setVisible(loom);
        loomView_.setVisible(loom);
        for (auto& k : loomKnobs_) k->setVisible(loom);

        routing_.setSource(selected_);
        if (onSelected) onSelected(selected_);
        resized();
        repaint();
    }

    void advance(const ric::core::VisualSnapshot& snap) {
        for (int i = 0; i < Tides::kCount; ++i) {
            const float v = snap.modSourceValues[static_cast<size_t>(i)];
            history_[static_cast<size_t>(i)][static_cast<size_t>(historyWrite_)] = v;
            chips_[static_cast<size_t>(i)]->push(v);
        }
        historyWrite_ = (historyWrite_ + 1) % Tides::kHistory;

        if (Tides::isLfo(selected_) || Tides::isPlaying(selected_))
            trace_.setHistory(history_[static_cast<size_t>(selected_)], historyWrite_);
        if (Tides::isEnv(selected_))
            envPages_[static_cast<size_t>(selected_ - 3)].view->setLiveLevel(snap.modSourceValues[static_cast<size_t>(selected_)]);
        if (Tides::isLoom(selected_))
            loomView_.update(snap);

        routing_.refreshIfChanged();
        updateChipSubtitles();
    }

    void refreshRouting() {
        if (routing_.isDestMode()) routing_.setDest(routing_.getDest());
        else routing_.setSource(selected_);
        resized();
    }

    // A dial was touched: list what moves it
    void focusDestination(ric::mod::Dest d) {
        if (routing_.isDestMode() && routing_.getDest() == d) return;
        routing_.setDest(d);
        resized();
        repaint();
    }

    void paint(juce::Graphics& g) override {
        Draw::card(g, getLocalBounds().toFloat());
        auto head = getLocalBounds().reduced(18, 0).removeFromTop(kHead).withTrimmedRight(routingWidth() + 30);
        g.setFont(Fonts::sans(16.0f, true));
        g.setColour(Palette::kMoon);
        g.drawText("Modulation", head.removeFromLeft(104), juce::Justification::centredLeft);
        g.setFont(Fonts::sans(14.0f));
        g.setColour(picking_ ? Palette::kRose : Palette::kFaint);
        g.drawText(picking_ ? "Click the dial " + Tides::title(selected_) + " should move. Esc cancels"
                            : juce::String("Click a source to edit it, or drag it onto a dial. The lower row is your playing"),
                   head, juce::Justification::centredLeft);

        auto ed = editorArea();
        g.setFont(Fonts::sans(14.0f, true));
        g.setColour(Tides::colour(selected_));
        auto line = ed.withHeight(18).translated(0, -20);
        g.drawText(Tides::title(selected_), line.removeFromLeft(96), juce::Justification::centredLeft);
        g.setFont(Fonts::sans(14.0f));
        g.setColour(Palette::kMist);
        if (!Tides::isPlaying(selected_)) g.drawText(Tides::about(selected_), line, juce::Justification::centredLeft);
        else g.drawFittedText(Tides::about(selected_), ed.withTrimmedLeft(338).withWidth(selected_ == static_cast<int>(ric::mod::Source::Bend) ? 290 : 380), juce::Justification::centredLeft, 4, 1.0f);

        // Routing column header
        const auto rc = routingArea();
        g.setColour(Palette::kEdgeSoft);
        g.drawVerticalLine(rc.getX() - 12, 14.0f, static_cast<float>(getHeight() - 14));
        g.setFont(Fonts::sans(15.0f, true));
        g.setColour(Palette::kMoon);
        g.drawFittedText(routing_.isDestMode() ? "What moves " + routing_.destName(routing_.getDest()) : "What " + Tides::title(selected_) + " moves",
                         juce::Rectangle<int>(rc.getX(), 0, rc.getWidth() - 100, kHead), juce::Justification::centredLeft, 1, 0.8f);
    }

    void resized() override {
        const int chipArea = getWidth() - 32 - routingWidth() - 24, gap = 8;
        const int chipW = (chipArea - 6 * gap) / 7;
        for (int i = 0; i < Tides::kCount; ++i)
            chips_[static_cast<size_t>(i)]->setBounds(16 + (i % 7) * (chipW + gap), i < 7 ? kHead : kHead + 44, chipW, i < 7 ? 40 : 30);

        const auto rc = routingArea();
        const bool dial = routing_.isDestMode();
        clearBtn_.setBounds(rc.getRight() - 88, 5, 88, 24);
        clearBtn_.setTooltip(dial ? "Disconnect everything that moves this dial" : "Disconnect this source from every dial");
        auto below = rc.withTop(rc.getBottom() - 28);
        addBtn_.setButtonText(dial ? "Add a source..." : "Add a destination...");
        addBtn_.setBounds(dial ? below : below.removeFromLeft(below.getWidth() - 124));
        pickBtn_.setVisible(!dial);
        pickBtn_.setBounds(below.withTrimmedLeft(6));
        routingView_.setBounds(rc.withTrimmedBottom(34));
        routing_.fit();

        auto ed = editorArea();
        if (Tides::isLfo(selected_)) {
            auto& page = lfoPages_[static_cast<size_t>(selected_)];
            trace_.setBounds(ed.removeFromLeft(320));
            ed.removeFromLeft(18);
            page.shape->setBounds(ed.removeFromLeft(190).withSizeKeepingCentre(190, 36));
            ed.removeFromLeft(14);
            auto syncCol = ed.removeFromLeft(118).withSizeKeepingCentre(118, 56);
            page.sync->setBounds(syncCol.removeFromTop(25).withWidth(70));
            syncCol.removeFromTop(5);
            page.division->setBounds(syncCol);
            ed.removeFromLeft(6);
            page.rate->setBounds(ed.removeFromLeft(90));
        } else if (Tides::isEnv(selected_)) {
            auto& page = envPages_[static_cast<size_t>(selected_ - 3)];
            page.view->setBounds(ed.removeFromLeft(320));
            ed.removeFromLeft(14);
            for (auto& k : page.knobs) k->setBounds(ed.removeFromLeft(72));
        } else if (Tides::isPlaying(selected_)) {
            trace_.setBounds(ed.removeFromLeft(320));
            strikeKnob_->setBounds(ed.removeFromRight(100));
            mpeBendKnob_->setBounds(strikeKnob_->getBounds());
            bendKnob_->setBounds(ed.removeFromRight(90));
        } else {
            loomView_.setBounds(ed.removeFromLeft(270));
            ed.removeFromLeft(12);
            auto toggles = ed.removeFromLeft(92).withSizeKeepingCentre(92, 54);
            loomOn_.setBounds(toggles.removeFromTop(25));
            toggles.removeFromTop(4);
            loomSync_.setBounds(toggles.removeFromTop(25));
            ed.removeFromLeft(8);
            auto comboCol = ed.removeFromLeft(118).withSizeKeepingCentre(118, 56);
            loomDivision_.setBounds(comboCol.removeFromTop(26));
            comboCol.removeFromTop(4);
            loomTarget_.setBounds(comboCol);
            ed.removeFromLeft(4);
            const int kw = std::min(66, ed.getWidth() / static_cast<int>(loomKnobs_.size()));
            for (auto& k : loomKnobs_) k->setBounds(ed.removeFromLeft(kw));
        }
    }

private:
    struct LfoPage {
        std::unique_ptr<PoeticKnob> rate;
        std::unique_ptr<ShapePicker> shape;
        std::unique_ptr<juce::TextButton> sync;
        std::unique_ptr<juce::ComboBox> division;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> divisionAttach;
    };
    struct EnvPage { std::unique_ptr<EnvelopeView> view; std::array<std::unique_ptr<PoeticKnob>, 4> knobs; };

    static constexpr int kHead = 34;
    static int routingWidth() { return 350; }

    juce::Rectangle<int> routingArea() const {
        return { getWidth() - 16 - routingWidth(), kHead, routingWidth(), getHeight() - kHead - 10 };
    }

    juce::Rectangle<int> editorArea() const {
        return { 16, 134, getWidth() - 32 - routingWidth() - 24, getHeight() - 134 - 8 };
    }

    void showAddMenu() {
        auto menu = makeAddMenu();
        menu.setLookAndFeel(&getLookAndFeel());
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addBtn_));
    }

    void updateChipSubtitles() {
        using namespace ric::params;
        const char* rateIds[3]  = { ID::lfo1Rate, ID::lfo2Rate, ID::lfo3Rate };
        const char* shapeIds[3] = { ID::lfo1Shape, ID::lfo2Shape, ID::lfo3Shape };
        const char* syncIds[3]  = { ID::lfo1Sync, ID::lfo2Sync, ID::lfo3Sync };
        const char* divIds[3]   = { ID::lfo1Division, ID::lfo2Division, ID::lfo3Division };
        static const char* kShapeWords[4] = { "sine", "tri", "saw", "s&h" };
        for (int i = 0; i < 3; ++i) {
            const float rate = apvts_.getRawParameterValue(rateIds[i])->load();
            const int shape = std::clamp(static_cast<int>(apvts_.getRawParameterValue(shapeIds[i])->load()), 0, 3);
            const bool synced = apvts_.getRawParameterValue(syncIds[i])->load() > 0.5f;
            const int div = std::clamp(static_cast<int>(apvts_.getRawParameterValue(divIds[i])->load()), 0, kLfoDivisionNames.size() - 1);
            chips_[static_cast<size_t>(i)]->setSubtitle(juce::String(kShapeWords[shape]) + " "
                + (synced ? kLfoDivisionNames[div] : juce::String(rate, rate < 1.0f ? 2 : 1) + " Hz"));
            lfoPages_[static_cast<size_t>(i)].rate->setDimmed(synced);
        }
        chips_[3]->setSubtitle("loudness");
        chips_[4]->setSubtitle("per note");
        chips_[5]->setSubtitle("per note");
        const bool loomOn = apvts_.getRawParameterValue(ID::marblesEnable)->load() > 0.5f;
        chips_[6]->setSubtitle(loomOn ? "playing" : "off");

        std::array<int, Tides::kCount> counts{};
        for (const auto& s : matrix_.getSlots())
            if (s.enabled) ++counts[static_cast<size_t>(s.source)];
        for (int i = 0; i < Tides::kCount; ++i) chips_[static_cast<size_t>(i)]->setRouteCount(counts[static_cast<size_t>(i)]);
    }

    juce::AudioProcessorValueTreeState& apvts_;
    ric::mod::ModMatrix& matrix_;
    int selected_ = 0;

    std::array<std::unique_ptr<TideChip>, Tides::kCount> chips_;
    std::array<std::array<float, Tides::kHistory>, Tides::kCount> history_{};
    int historyWrite_ = 0;

    std::array<LfoPage, 3> lfoPages_;
    TideTrace trace_;
    std::array<EnvPage, 3> envPages_;

    juce::TextButton loomOn_{ "Weave" };
    juce::TextButton loomSync_{ "Host Sync" };
    juce::ComboBox loomDivision_;
    juce::ComboBox loomTarget_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> loomTargetAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> loomOnAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> loomSyncAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> loomDivisionAttach_;
    LoomView loomView_;
    std::array<std::unique_ptr<PoeticKnob>, 6> loomKnobs_;

    std::unique_ptr<PoeticKnob> strikeKnob_, bendKnob_, mpeBendKnob_;

    RoutingList routing_;
    juce::Viewport routingView_;
    juce::TextButton addBtn_, pickBtn_{ "Pick a dial" }, clearBtn_{ "Clear all" };
    bool picking_ = false;
};

} // namespace ric::ui
