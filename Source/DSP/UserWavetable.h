#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace ric::dsp {

// A wavetable from an audio file: up to 64 single cycles, each kept at eleven bandwidths so high notes don't alias
class UserWavetable {
public:
    static constexpr int kSize = 2048, kLevels = 11, kMaxFrames = 64;

    int getNumFrames() const noexcept { return frames_; }
    const juce::String& getName() const noexcept { return name_; }

    // position 0..1 goes through the frames; phase 0..1. f0 is in cycles per sample
    float read(float position, float phase, float f0) const noexcept {
        phase -= std::floor(phase);
        const float at = phase * static_cast<float>(kSize);
        const auto i = std::min(static_cast<int>(at), kSize - 1);
        const float f = at - static_cast<float>(i);
        // Level n keeps 1024 >> n harmonics
        const float needed = std::max(0.0f, std::log2(std::max(1.0e-6f, f0 * 2048.0f)));
        const int level = std::min(kLevels - 1, static_cast<int>(std::ceil(needed)));
        const float p = std::clamp(position, 0.0f, 1.0f) * static_cast<float>(frames_ - 1);
        const int a = std::min(static_cast<int>(p), frames_ - 1), b = std::min(a + 1, frames_ - 1);
        const float x = p - static_cast<float>(a);
        const auto sample = [&](int frame) {
            const float* t = data_.data() + static_cast<size_t>((frame * kLevels + level) * (kSize + 1));
            return t[i] + (t[i + 1] - t[i]) * f;
        };
        const float first = sample(a);
        return first + (sample(b) - first) * x;
    }

    // Any file: 2048-sample cycles if its length fits (the usual wavetable layout), 256 for short ones, or else the
    // whole file as one cycle
    static std::unique_ptr<UserWavetable> fromSamples(const std::vector<float>& in, const juce::String& name, int cycle = 0) {
        const int length = static_cast<int>(in.size());
        if (length < 16) return {};
        if (cycle <= 0) cycle = length % 2048 == 0 ? 2048 : length % 1024 == 0 ? 1024 : length % 256 == 0 ? 256 : length <= 8192 ? length : 2048;
        const int available = std::max(1, length / cycle);
        const int frames = std::min(available, kMaxFrames);
        auto table = std::make_unique<UserWavetable>();
        table->frames_ = frames;
        table->name_ = name;
        table->data_.resize(static_cast<size_t>(frames * kLevels * (kSize + 1)));
        table->source_.resize(static_cast<size_t>(frames * kSize));

        juce::dsp::FFT fft(11);
        std::vector<float> spectrum(kSize * 2), work(kSize * 2);
        float peak = 0.0f;
        for (int frame = 0; frame < frames; ++frame) {
            // Longer files are thinned out evenly
            const int from = frames > 1 ? juce::roundToInt(static_cast<double>(frame) * (available - 1) / (frames - 1)) * cycle : 0;
            for (int i = 0; i < kSize; ++i) {
                const double at = static_cast<double>(i) * cycle / kSize;
                const int k = static_cast<int>(at);
                const float a = in[static_cast<size_t>(std::min(length - 1, from + k))], b = in[static_cast<size_t>(std::min(length - 1, from + (k + 1) % cycle))];
                const float v = a + (b - a) * static_cast<float>(at - k);
                table->source_[static_cast<size_t>(frame * kSize + i)] = std::isfinite(v) ? std::clamp(v, -4.0f, 4.0f) : 0.0f;
            }
            std::fill(spectrum.begin(), spectrum.end(), 0.0f);
            std::copy_n(table->source_.begin() + frame * kSize, kSize, spectrum.begin());
            fft.performRealOnlyForwardTransform(spectrum.data());
            spectrum[0] = spectrum[1] = 0.0f; // no DC
            for (int level = 0; level < kLevels; ++level) {
                work = spectrum;
                const int keep = 1024 >> level;
                for (int h = keep + 1; h < kSize; ++h) {
                    if (h < kSize - keep) work[static_cast<size_t>(h * 2)] = work[static_cast<size_t>(h * 2 + 1)] = 0.0f;
                }
                fft.performRealOnlyInverseTransform(work.data());
                float* out = table->data_.data() + static_cast<size_t>((frame * kLevels + level) * (kSize + 1));
                std::copy_n(work.begin(), kSize, out);
                out[kSize] = out[0];
                if (level == 0) for (int i = 0; i < kSize; ++i) peak = std::max(peak, std::abs(out[i]));
            }
        }
        if (peak < 1.0e-5f) return {};
        for (auto& v : table->data_) v *= 0.95f / peak;
        return table;
    }

    static std::unique_ptr<UserWavetable> fromFile(const juce::File& file) {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (reader == nullptr) return {};
        const int length = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples, 2048 * 1024));
        if (length < 16) return {};
        juce::AudioBuffer<float> buffer(1, length);
        buffer.clear();
        if (!reader->read(&buffer, 0, length, 0, true, false)) return {};
        return fromSamples({ buffer.getReadPointer(0), buffer.getReadPointer(0) + length }, file.getFileNameWithoutExtension());
    }

    // For projects and patches: the name, then 16-bit frames
    juce::String toText() const {
        juce::MemoryOutputStream out;
        out.writeString(name_);
        out.writeInt(frames_);
        for (const float v : source_) out.writeShort(static_cast<short>(juce::jlimit(-32767, 32767, juce::roundToInt(v * 8191.0f))));
        juce::MemoryOutputStream packed;
        {
            juce::GZIPCompressorOutputStream zip(packed, 6);
            zip.write(out.getData(), out.getDataSize());
        }
        return juce::Base64::toBase64(packed.getData(), packed.getDataSize());
    }

    static std::unique_ptr<UserWavetable> fromText(const juce::String& text) {
        juce::MemoryOutputStream packed;
        if (text.isEmpty() || !juce::Base64::convertFromBase64(packed, text)) return {};
        juce::GZIPDecompressorInputStream in(new juce::MemoryInputStream(packed.getMemoryBlock(), true), true);
        const auto name = in.readString();
        const int frames = in.readInt();
        if (frames < 1 || frames > kMaxFrames) return {};
        std::vector<float> samples(static_cast<size_t>(frames * kSize));
        for (auto& v : samples) v = static_cast<float>(in.readShort()) / 8191.0f;
        return fromSamples(samples, name, kSize);
    }

private:
    int frames_ = 0;
    juce::String name_;
    std::vector<float> data_, source_;
};

} // namespace ric::dsp
