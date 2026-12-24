#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace ric::core {

// Four patches in the corners of a pad. Moving between them blends every dial; choices such as the voice model stay
// as they are. The window stores corners, the audio thread reads them, both without locks.
class MorphPad {
public:
    static constexpr int kCorners = 4; // A top left, B top right, C bottom left, D bottom right

    // The parameters to blend, in the order the audio thread asks for them. Null entries are left alone
    void attach(std::vector<juce::RangedAudioParameter*> params) {
        params_ = std::move(params);
        values_ = std::vector<std::array<std::atomic<float>, kCorners>>(params_.size());
    }

    bool blends(size_t i) const noexcept { return i < params_.size() && params_[i] != nullptr; }
    bool isStored(int corner) const noexcept { return stored_[index(corner)].load(std::memory_order_acquire); }
    bool isAnyStored() const noexcept { return isStored(0) || isStored(1) || isStored(2) || isStored(3); }

    // Keeps the dials as they are now
    void store(int corner) {
        for (size_t i = 0; i < params_.size(); ++i)
            if (params_[i] != nullptr) values_[i][index(corner)].store(params_[i]->getValue(), std::memory_order_relaxed);
        stored_[index(corner)].store(true, std::memory_order_release);
        ++version_;
    }

    void clear(int corner) { stored_[index(corner)].store(false, std::memory_order_release); ++version_; }
    void clearAll() { for (int c = 0; c < kCorners; ++c) clear(c); }

    // Puts a corner's settings back on the dials
    void recall(int corner) const {
        if (!isStored(corner)) return;
        for (size_t i = 0; i < params_.size(); ++i) {
            if (params_[i] == nullptr) continue;
            params_[i]->beginChangeGesture();
            params_[i]->setValueNotifyingHost(values_[i][index(corner)].load(std::memory_order_relaxed));
            params_[i]->endChangeGesture();
        }
    }

    // Audio thread, once per block. Returns false if there is nothing to blend
    bool update(bool on, float x, float y, float smoothing) noexcept {
        if (!on) { settled_ = false; return false; }
        if (!settled_) { x_ = x; y_ = y; settled_ = true; }
        x_ += (x - x_) * smoothing;
        y_ += (y - y_) * smoothing;
        const std::array<float, kCorners> wanted { (1 - x_) * (1 - y_), x_ * (1 - y_), (1 - x_) * y_, x_ * y_ };
        float total = 0.0f;
        for (int c = 0; c < kCorners; ++c) {
            weights_[index(c)] = isStored(c) ? wanted[index(c)] + 1.0e-6f : 0.0f; // empty corners give their share to the others
            total += weights_[index(c)];
        }
        if (total <= 0.0f) return false;
        for (auto& w : weights_) w /= total;
        return true;
    }

    // The blended value in the parameter's own units
    float get(size_t i) const noexcept {
        float v = 0.0f;
        for (size_t c = 0; c < kCorners; ++c) v += weights_[c] * values_[i][c].load(std::memory_order_relaxed);
        return params_[i]->convertFrom0to1(juce::jlimit(0.0f, 1.0f, v));
    }

    int getVersion() const noexcept { return version_; }

    void saveTo(juce::XmlElement& parent) const {
        if (!isAnyStored()) return;
        auto* xml = parent.createNewChildElement("Morph");
        for (int c = 0; c < kCorners; ++c) {
            if (!isStored(c)) continue;
            auto* corner = xml->createNewChildElement("Corner");
            corner->setAttribute("index", c);
            for (size_t i = 0; i < params_.size(); ++i)
                if (params_[i] != nullptr) corner->setAttribute(params_[i]->paramID, params_[i]->convertFrom0to1(values_[i][index(c)].load()));
        }
    }

    void loadFrom(const juce::XmlElement* parent) {
        clearAll();
        const auto* xml = parent != nullptr ? parent->getChildByName("Morph") : nullptr;
        if (xml == nullptr) return;
        for (const auto* corner : xml->getChildWithTagNameIterator("Corner")) {
            const int c = corner->getIntAttribute("index", -1);
            if (c < 0 || c >= kCorners) continue;
            for (size_t i = 0; i < params_.size(); ++i) {
                if (auto* p = params_[i]) {
                    const auto value = static_cast<float>(corner->getDoubleAttribute(p->paramID, static_cast<double>(p->convertFrom0to1(p->getDefaultValue()))));
                    values_[i][index(c)].store(p->convertTo0to1(value), std::memory_order_relaxed);
                }
            }
            stored_[index(c)].store(true, std::memory_order_release);
        }
        ++version_;
    }

private:
    static size_t index(int corner) noexcept { return static_cast<size_t>(juce::jlimit(0, kCorners - 1, corner)); }

    std::vector<juce::RangedAudioParameter*> params_;
    std::vector<std::array<std::atomic<float>, kCorners>> values_;
    std::array<std::atomic<bool>, kCorners> stored_{};
    std::array<float, kCorners> weights_{};
    float x_ = 0.5f, y_ = 0.5f;
    bool settled_ = false;
    int version_ = 0;
};

} // namespace ric::core
