#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace ric::dsp {

// A stretch of sound for the clouds to hold: a dropped file, or a frozen memory saved with the project
struct CloudSound {
    std::vector<float> left, right; // oldest first
    double sampleRate = 48000.0;
    juce::String name;              // empty for sound the instrument heard itself

    double getSeconds() const noexcept { return static_cast<double>(left.size()) / std::max(1.0, sampleRate); }

    // Reads up to maxSeconds of an audio file. Returns nothing if it can't be read
    static std::shared_ptr<CloudSound> fromReader(juce::AudioFormatReader& reader, const juce::String& name, double maxSeconds) {
        const auto length = static_cast<int>(std::min<juce::int64>(reader.lengthInSamples, static_cast<juce::int64>(maxSeconds * reader.sampleRate)));
        if (length < 32 || reader.sampleRate < 1000.0 || reader.sampleRate > 1.0e6 || reader.numChannels < 1) return {};
        juce::AudioBuffer<float> buffer(2, length);
        buffer.clear();
        if (!reader.read(&buffer, 0, length, 0, true, true)) return {};
        if (reader.numChannels == 1) buffer.copyFrom(1, 0, buffer, 0, 0, length);
        auto sound = std::make_shared<CloudSound>();
        sound->sampleRate = reader.sampleRate;
        sound->name = name;
        const auto copy = [length](const float* from, std::vector<float>& to) {
            to.resize(static_cast<size_t>(length));
            for (int i = 0; i < length; ++i) to[static_cast<size_t>(i)] = std::isfinite(from[i]) ? std::clamp(from[i], -1.0f, 1.0f) : 0.0f;
        };
        copy(buffer.getReadPointer(0), sound->left);
        copy(buffer.getReadPointer(1), sound->right);
        return sound;
    }

    static std::shared_ptr<CloudSound> fromFile(const juce::File& file, double maxSeconds) {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        return reader != nullptr ? fromReader(*reader, file.getFileNameWithoutExtension(), maxSeconds) : nullptr;
    }

    // 16-bit FLAC, so half a minute stays small in the project file
    juce::MemoryBlock toFlac() const {
        juce::MemoryBlock data;
        if (left.empty()) return data;
        juce::FlacAudioFormat flac;
        auto stream = std::make_unique<juce::MemoryOutputStream>(data, false);
        const auto rate = static_cast<double>(juce::roundToInt(sampleRate));
        std::unique_ptr<juce::AudioFormatWriter> writer(flac.createWriterFor(stream.get(), rate, 2, 16, {}, 5));
        if (writer == nullptr) return data;
        stream.release();
        const float* channels[2] = { left.data(), right.data() };
        writer->writeFromFloatArrays(channels, 2, static_cast<int>(left.size()));
        writer.reset();
        return data;
    }

    static std::shared_ptr<CloudSound> fromFlac(const juce::MemoryBlock& data, const juce::String& name, double maxSeconds) {
        juce::FlacAudioFormat flac;
        const std::unique_ptr<juce::AudioFormatReader> reader(flac.createReaderFor(new juce::MemoryInputStream(data, false), true));
        return reader != nullptr ? fromReader(*reader, name, maxSeconds) : nullptr;
    }

    // The same sound at another sample rate
    static void resample(const std::vector<float>& in, std::vector<float>& out, double ratio) {
        const auto length = static_cast<size_t>(std::max(1.0, std::floor(static_cast<double>(in.size()) / ratio)));
        if (std::abs(ratio - 1.0) < 1.0e-6) { out = in; return; }
        // Windowed sinc, lowered when going to a lower rate so nothing folds back
        const double cutoff = std::min(1.0, 1.0 / ratio) * 0.97;
        const int reach = static_cast<int>(std::ceil(16.0 / cutoff));
        constexpr int kTable = 512;
        std::vector<float> table(static_cast<size_t>(reach * kTable + 2), 0.0f);
        for (size_t i = 0; i < table.size(); ++i) {
            const double x = static_cast<double>(i) / kTable;
            const double sinc = x < 1.0e-9 ? 1.0 : std::sin(juce::MathConstants<double>::pi * x * cutoff) / (juce::MathConstants<double>::pi * x * cutoff);
            const double w = std::min(1.0, x / reach);
            table[i] = static_cast<float>(cutoff * sinc * (0.42 + 0.5 * std::cos(juce::MathConstants<double>::pi * w) + 0.08 * std::cos(2.0 * juce::MathConstants<double>::pi * w)));
        }
        out.resize(length);
        const auto size = static_cast<juce::int64>(in.size());
        for (size_t i = 0; i < length; ++i) {
            const double pos = static_cast<double>(i) * ratio;
            const auto centre = static_cast<juce::int64>(std::floor(pos));
            double sum = 0.0;
            for (auto k = std::max<juce::int64>(0, centre - reach + 1); k <= std::min(size - 1, centre + reach); ++k) {
                const double at = std::abs(pos - static_cast<double>(k)) * kTable;
                const auto t = static_cast<size_t>(at);
                if (t + 1 >= table.size()) continue;
                const float f = static_cast<float>(at - static_cast<double>(t));
                sum += static_cast<double>(in[static_cast<size_t>(k)]) * (table[t] + (table[t + 1] - table[t]) * f);
            }
            out[i] = static_cast<float>(sum);
        }
    }
};

} // namespace ric::dsp
