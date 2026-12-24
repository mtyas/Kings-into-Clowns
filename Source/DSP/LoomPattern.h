#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>

namespace ric::dsp {

// The loom's sixteen remembered steps. The loom rewrites them as it plays; the window can draw over them, and a
// drawn step stays as it is. Lock-free: each step is one atomic number.
class LoomPattern {
public:
    static constexpr int kSteps = 16;
    enum Kind { Strum = 0, Cloud = 1, Rest = 2 };

    struct Step {
        float value = 0.0f;  // -1..1, turned into a scale note by Spread
        Kind kind = Strum;
        bool kept = false;   // drawn by hand
    };

    LoomPattern() { reset(true); }

    Step get(int i) const noexcept {
        const auto bits = steps_[index(i)].load(std::memory_order_relaxed);
        Step s;
        s.value = static_cast<float>(static_cast<juce::int16>(bits & 0xffffu)) / 8192.0f;
        s.kind = static_cast<Kind>(juce::jmin(2u, (bits >> 16) & 3u));
        s.kept = (bits >> 18 & 1u) != 0;
        return s;
    }

    void set(int i, const Step& s) noexcept {
        const auto value = static_cast<juce::uint16>(static_cast<juce::int16>(juce::jlimit(-32767, 32767, juce::roundToInt(s.value * 8192.0f))));
        steps_[index(i)].store(value | static_cast<juce::uint32>(s.kind) << 16 | (s.kept ? 1u << 18 : 0u), std::memory_order_relaxed);
    }

    // The starting pattern. Steps drawn by hand stay unless asked
    void reset(bool keptStepsToo) noexcept {
        for (int i = 0; i < kSteps; ++i) {
            if (!keptStepsToo && get(i).kept) continue;
            const float t = static_cast<float>(i) * 0.23f + 0.15f;
            set(i, { std::sin(static_cast<float>(i) * 0.85f) * 0.65f, t - std::floor(t) < 0.52f ? Strum : Cloud, false });
        }
    }

    void keepAll(bool shouldKeep) noexcept {
        for (int i = 0; i < kSteps; ++i) { auto s = get(i); s.kept = shouldKeep; set(i, s); }
    }

    bool hasKeptSteps() const noexcept {
        for (int i = 0; i < kSteps; ++i) if (get(i).kept) return true;
        return false;
    }

    juce::String toText() const {
        juce::StringArray items;
        for (int i = 0; i < kSteps; ++i) {
            const auto s = get(i);
            items.add(juce::String(s.value, 4) + " " + juce::String(static_cast<int>(s.kind)) + " " + (s.kept ? "1" : "0"));
        }
        return items.joinIntoString(";");
    }

    void fromText(const juce::String& text) {
        const auto items = juce::StringArray::fromTokens(text, ";", {});
        if (items.size() != kSteps) { reset(true); return; }
        for (int i = 0; i < kSteps; ++i) {
            const auto parts = juce::StringArray::fromTokens(items[i], " ", {});
            set(i, { juce::jlimit(-4.0f, 4.0f, parts[0].getFloatValue()), static_cast<Kind>(juce::jlimit(0, 2, parts[1].getIntValue())), parts[2] == "1" });
        }
    }

private:
    static size_t index(int i) noexcept { return static_cast<size_t>(juce::jlimit(0, kSteps - 1, i)); }
    std::array<std::atomic<juce::uint32>, kSteps> steps_{};
};

} // namespace ric::dsp
