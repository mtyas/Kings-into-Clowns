#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <functional>

// How values are written, in the window and in the host, and how typed ones are read
namespace ric::core::ValueText {

/** The number in a text such as "1.20 kHz", "L35" or "-inf". `ms`: seconds are turned into milliseconds. */
inline double numberIn(const juce::String& text, bool ms) {
    const auto t = text.trim().toLowerCase();
    if (t.contains("inf") || t == "off") return -1.0e9;
    double v = t.retainCharacters("0123456789.-+").upToFirstOccurrenceOf("..", false, false).getDoubleValue();
    if (t.contains("k")) v *= 1000.0;
    if (ms && t.contains("s") && !t.contains("ms")) v *= 1000.0;
    if (t.startsWith("l") || t.startsWith("dark")) v = -v;
    return v;
}

/** Reads back what `toText` writes, so that typing "50%", "1.2 kHz" or "L20" does what it says. */
inline std::function<float(const juce::String&)> readBack(std::function<juce::String(float, int)> toText, juce::NormalisableRange<float> range) {
    return [toText = std::move(toText), range](const juce::String& text) {
        const bool ms = toText(range.start, 32).contains("ms");
        const double wanted = numberIn(text, ms);
        const auto shown = [&](double at) { return numberIn(toText(range.convertFrom0to1(static_cast<float>(at)), 32), ms); };
        // Rounding makes the text a staircase: find where the step that says this begins and ends
        const auto edge = [&](bool upper) {
            double lo = 0.0, hi = 1.0;
            for (int i = 0; i < 26; ++i) {
                const double mid = 0.5 * (lo + hi), v = shown(mid);
                if (upper ? v <= wanted + 1.0e-6 : v < wanted - 1.0e-6) lo = mid; else hi = mid;
            }
            return 0.5 * (lo + hi);
        };
        if (wanted <= shown(0.0)) return range.start;
        if (wanted >= shown(1.0)) return range.end;
        return range.snapToLegalValue(range.convertFrom0to1(static_cast<float>(0.5 * (edge(false) + edge(true)))));
    };
}

enum class Unit { Percent, Semitones, Hertz, Seconds, Decibels };

inline juce::String write(Unit unit, float v) {
    // Rounded to `places`, never "-0.0"
    const auto number = [](float x, int places) {
        const auto text = places == 0 ? juce::String(juce::roundToInt(x)) : juce::String(x, places);
        return text.containsAnyOf("123456789") ? text : text.trimCharactersAtStart("-");
    };
    const auto sign = [&](float x, int places) { return (number(x, places).getFloatValue() > 0.0f ? "+" : "") + number(x, places); };
    switch (unit) {
        case Unit::Percent: {
            const auto text = number(v * 100.0f, 1);
            return (text.endsWith(".0") ? text.dropLastCharacters(2) : text) + "%";
        }
        case Unit::Semitones: return sign(v, 2) + " st";
        case Unit::Hertz:     return number(v, v < 9.995f ? 2 : 1) + " Hz";
        case Unit::Seconds:   return v < 0.9995f ? number(v * 1000.0f, 0) + " ms" : number(v, 2) + " s";
        case Unit::Decibels:  return sign(v, 1) + " dB";
    }
    return {};
}

inline Unit unitFor(const juce::NormalisableRange<float>& r) {
    if (r.end <= 1.0f) return Unit::Percent;
    return r.start == -r.end ? Unit::Semitones : (r.start < 0.0f ? Unit::Decibels : Unit::Hertz);
}

inline juce::AudioParameterFloatAttributes attributes(Unit unit, const juce::NormalisableRange<float>& range) {
    std::function<juce::String(float, int)> text = [unit](float v, int) { return write(unit, v); };
    return juce::AudioParameterFloatAttributes().withStringFromValueFunction(text).withValueFromStringFunction(readBack(text, range));
}

} // namespace ric::core::ValueText
