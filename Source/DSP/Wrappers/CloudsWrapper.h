#pragma once
#include "../../Core/StmDspCore.h"
#include "../../Core/LockFreeVisualFifo.h"
#include "../../Core/Handoff.h"
#include "../CloudMemory.h"
#include <atomic>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>

namespace ric::dsp {

struct CloudsPatch {
    int mode = 0;            // 0=Granular, 1=Pitch/Stretch, 2=Looping Delay, 3=Spectral Warp
    bool freeze = false;     // Freeze circular buffer
    float position = 0.35f;  // [0..1] Scrub position / Delay time
    float size = 0.6f;       // [0..1] Grain size / Window size
    float pitch = 0.0f;      // [-24..+24] semitones
    float density = 0.7f;    // [0..1] 0.5 = quiet, <0.5 deterministic, >0.5 random granular
    float texture = 0.65f;   // [0..1] Window morph (boxcar->triangle->hann->smooth) + diffuser
    float feedback = 0.35f;  // [0..1]
    float reverb = 0.6f;     // [0..1] Oliverb tail amount
    float stereoSpread = 0.8f; // [0..1]
    float dryWet = 0.45f;    // [0..1]

    float memorySeconds = 3.2f; // how far back Position reaches
    float reverse = 0.0f;       // [0..1] share of grains (or loop passes) that play backwards
    float scatter = 0.0f;       // [0..1] random pitch per grain, up to an octave either way
    int snap = 0;               // pitch snapping: 0=off, 1=semitones, 2=octaves, 3=fifths, 4=major, 5=minor, 6=pentatonic

    // Tempo lock: the song position in grid steps at the start of the sub-block, and its speed
    bool sync = false;
    double gridPosition = 0.0;
    double gridPerSample = 0.0;
};

// Mutable Instruments Clouds / Beads Granular Texture Synthesizer & Oliverb Diffusion Engine
class CloudsWrapper {
public:
    static constexpr double kMaxSeconds = 32.0;
    static constexpr float kClassicSeconds = 3.2f;
    static constexpr size_t kMaxGrains = 40;

    struct Grain {
        bool active = false;
        double readPos = 0.0;     // absolute position in the circular buffer, kept in [0, bufferSamples_)
        float phase = 0.0f;
        float phaseInc = 0.001f;
        float pitchRatio = 1.0f;
        float panL = 0.707f;
        float panR = 0.707f;
        float windowShape = 0.5f;
        float gain = 1.0f;
    };

    void prepare(double sampleRate) noexcept {
        sampleRate_ = static_cast<float>(sampleRate);
        invSampleRate_ = 1.0f / sampleRate_;
        historySamples_ = sampleRate_ * kClassicSeconds;
        binLength_ = std::max(1, static_cast<int>(std::lround(sampleRate_ / kBinsPerSecond)));
        {
            const juce::SpinLock::ScopedLockType lock(bufferLock_);
            bufferSamples_ = getBufferSize(sampleRate);
            bufferMask_ = static_cast<int32_t>(bufferSamples_ - 1);
            bufferL_.assign(bufferSamples_, 0.0f);
            bufferR_.assign(bufferSamples_, 0.0f);
        }
        rng_.Init(0xC10AD501u);
        reverb_.Init();
        fbFilterL_.Init();
        fbFilterR_.Init();
        dcL_.Init(0.9993f);
        dcR_.Init(0.9993f);
        for (auto& b : spectralBandsL_) b.Init();
        for (auto& b : spectralBandsR_) b.Init();
        reset();
    }

    void reset() noexcept {
        std::fill(bufferL_.begin(), bufferL_.end(), 0.0f);
        std::fill(bufferR_.begin(), bufferR_.end(), 0.0f);
        for (auto& g : grains_) g.active = false;
        writePtr_ = 0;
        grainSpawnCounter_ = 0.0f;
        wsolaPhaseA_ = 0.0f;
        wsolaPhaseB_ = 0.5f;
        loopAnchor_ = 0.0;
        loadedSamples_ = 0.0f;
        reversedPass_ = false;
        bins_.fill(0.0f);
        binWrite_ = 0;
        binCounter_ = 0;
        binPeak_ = 0.0f;
        tapCount_ = 0;
        reverb_.Clear();
        fbFilterL_.Reset();
        fbFilterR_.Reset();
        dcL_.Reset();
        dcR_.Reset();
    }

    // A sound laid out in the clouds' memory, ready to be swapped in
    struct Image {
        std::vector<float> left, right;
        std::array<float, 1024> bins{};
        float length = 0.0f;
        double sampleRate = 0.0;
    };

    static size_t getBufferSize(double sampleRate) noexcept {
        size_t size = 262144;
        while (static_cast<double>(size) < sampleRate * (kMaxSeconds + 2.0)) size *= 2;
        return size;
    }

    // Any thread but the audio thread. The sound then fills the memory until it is unfrozen
    static std::unique_ptr<Image> makeImage(const CloudSound& sound, double sampleRate) {
        auto image = std::make_unique<Image>();
        std::vector<float> l, r;
        CloudSound::resample(sound.left, l, sound.sampleRate / sampleRate);
        CloudSound::resample(sound.right, r, sound.sampleRate / sampleRate);
        const size_t size = getBufferSize(sampleRate);
        const size_t length = std::min({ l.size(), r.size(), static_cast<size_t>(sampleRate * kMaxSeconds) });
        if (length < 8) return {};
        if (sound.name.isNotEmpty()) {
            const size_t fade = std::min(length / 4, static_cast<size_t>(sampleRate * 0.003));
            for (size_t i = 0; i < fade; ++i) {
                const float gain = static_cast<float>(i) / static_cast<float>(fade);
                for (auto* v : { &l, &r }) { (*v)[i] *= gain; (*v)[length - 1 - i] *= gain; }
            }
        }
        image->left.resize(size);
        image->right.resize(size);
        // The newest sample sits just before index 0, where writing goes on. Short sounds repeat into the past
        for (size_t age = 1; age <= size; ++age) {
            const size_t from = length - 1 - (age - 1) % length;
            image->left[size - age] = l[from];
            image->right[size - age] = r[from];
        }
        const int binLength = std::max(1, static_cast<int>(std::lround(sampleRate / kBinsPerSecond)));
        for (size_t b = 0; b < image->bins.size(); ++b) {
            float peak = 0.0f;
            for (size_t i = 0; i < static_cast<size_t>(binLength); ++i) {
                const size_t age = b * static_cast<size_t>(binLength) + i + 1;
                if (age > size) break;
                peak = std::max({ peak, std::abs(image->left[size - age]), std::abs(image->right[size - age]) });
            }
            image->bins[image->bins.size() - 1 - b] = peak;
        }
        image->length = static_cast<float>(length);
        image->sampleRate = sampleRate;
        return image;
    }

    void load(std::unique_ptr<Image> image) { incoming_.publish(std::move(image)); }

    // Any thread but the audio thread: the memory as Position reaches it. Meant for a frozen memory
    std::shared_ptr<CloudSound> copyMemory() const {
        auto sound = std::make_shared<CloudSound>();
        const juce::SpinLock::ScopedLockType lock(bufferLock_);
        const auto length = static_cast<size_t>(std::max(0.0f, historyNow_.load()));
        if (length == 0 || length > bufferL_.size()) return {};
        const size_t start = writePtr_.load() + bufferSamples_ - length;
        sound->left.resize(length);
        sound->right.resize(length);
        for (size_t i = 0; i < length; ++i) {
            const size_t at = (start + i) & static_cast<size_t>(bufferMask_);
            sound->left[i] = bufferL_[at];
            sound->right[i] = bufferR_[at];
        }
        sound->sampleRate = sampleRate_;
        return sound;
    }

    // Goes up whenever the memory changes, so an unchanged one needn't be saved again
    juce::uint32 getMemoryVersion() const noexcept { return version_.load(); }

    void triggerGrainSeed() noexcept {
        grainSpawnCounter_ = 1.0f;
    }

    void processSubBlock(const CloudsPatch& patch,
                         const float* inL, const float* inR,
                         float* outL, float* outR,
                         size_t size, float* wetOnlyL = nullptr, float* wetOnlyR = nullptr) noexcept {
        const float pos   = std::clamp(patch.position, 0.0f, 0.995f);
        const float sz    = std::clamp(patch.size, 0.0f, 1.0f);
        const float dens  = std::clamp(patch.density, 0.0f, 1.0f);
        const float tex   = std::clamp(patch.texture, 0.0f, 1.0f);
        const float fb    = std::clamp(patch.feedback, 0.0f, 0.95f);
        const float rev   = std::clamp(patch.reverb, 0.0f, 1.0f);
        const float sprd  = std::clamp(patch.stereoSpread, 0.0f, 1.0f);
        const float mix   = std::clamp(patch.dryWet, 0.0f, 1.0f);
        const float pitch = std::clamp(patch.pitch, -24.0f, 24.0f);
        const float pitchRatio = stmlib::SemitonesToRatio(snapPitch(pitch, patch.snap));
        grainPitch_ = pitch;
        grainSnap_ = patch.snap;
        scatter_ = std::clamp(patch.scatter, 0.0f, 1.0f);
        reverse_ = std::clamp(patch.reverse, 0.0f, 1.0f);

        takeIncoming();
        if (!patch.freeze) loadedSamples_ = 0.0f;
        historySamples_ = loadedSamples_ > 0.0f ? loadedSamples_
                                                : std::min(patch.memorySeconds * sampleRate_, static_cast<float>(sampleRate_ * kMaxSeconds));
        historyNow_.store(historySamples_, std::memory_order_relaxed);
        if (!patch.freeze) version_.fetch_add(1, std::memory_order_relaxed);

        // Tempo lock works in whole steps of the grid
        sync_ = patch.sync && patch.gridPerSample > 0.0;
        gridPosition_ = patch.gridPosition;
        gridPerSample_ = patch.gridPerSample;
        stepSamples_ = sync_ ? 1.0 / gridPerSample_ : 0.0;

        fbFilterL_.set_f_q(0.18f + 0.25f * (1.0f - tex), 0.7f);
        fbFilterR_.set_f_q(0.18f + 0.25f * (1.0f - tex), 0.7f);

        float wetL[32]{};
        float wetR[32]{};

        tapCount_ = 0;
        switch (patch.mode) {
            case 0: // I. Classic Granular Texture Engine
                processGranular(patch.freeze, pos, sz, pitchRatio, dens, tex, fb, sprd, inL, inR, wetL, wetR, size);
                break;
            case 1: // II. WSOLA Pitch Shifter / Time Stretcher
                processPitchShifter(patch.freeze, pos, sz, pitchRatio, dens, tex, fb, sprd, inL, inR, wetL, wetR, size);
                break;
            case 2: // III. Looping Tap Delay / Beat-Repeat
                processLoopingDelay(patch.freeze, pos, sz, pitchRatio, dens, tex, fb, sprd, inL, inR, wetL, wetR, size);
                break;
            case 3: // IV. Spectral Phase Warp / Resonant Filter Bank
            default:
                processSpectralWarp(patch.freeze, pos, sz, pitchRatio, dens, tex, fb, sprd, inL, inR, wetL, wetR, size);
                break;
        }

        // Oliverb Ambient Diffusion Network
        if (rev > 0.001f) {
            const float revTime = 0.55f + rev * 0.42f;
            const float revDiff = 0.62f + tex * 0.16f;
            const float revLp   = 0.35f + (1.0f - tex * 0.4f) * 0.5f;
            reverb_.Process(wetL, wetR, size, rev * 0.75f, revTime, revDiff, revLp, 0.32f);
        }

        // Equal-power Dry/Wet crossfade
        const float dryGain = std::cos(mix * stmlib::kPi * 0.5f);
        const float wetGain = std::sin(mix * stmlib::kPi * 0.5f);

        for (size_t i = 0; i < size; ++i) {
            outL[i] = inL[i] * dryGain + wetL[i] * wetGain;
            outR[i] = inR[i] * dryGain + wetR[i] * wetGain;
        }
        if (wetOnlyL != nullptr && wetOnlyR != nullptr) {
            std::copy_n(wetL, size, wetOnlyL);
            std::copy_n(wetR, size, wetOnlyR);
        }
    }

    // Populate UI telemetry snapshot without locks
    void fillVisualTelemetry(ric::core::VisualSnapshot& snap, const CloudsPatch& patch) const noexcept {
        using Snap = ric::core::VisualSnapshot;
        snap.cloudsFrozen = patch.freeze;
        snap.cloudsMode = patch.mode;
        // Every mode maps "position" onto the same memory axis the UI draws
        snap.cloudsPlayhead = std::clamp(patch.position, 0.0f, 1.0f);

        uint8_t count = 0;
        auto addPoint = [&](float delaySamples, float pitch, float amp, float pan) {
            if (count >= Snap::kMaxVisualGrains) return;
            auto& vp = snap.grains[count++];
            vp.delay = std::clamp(delaySamples / historySamples_, 0.0f, 1.0f);
            vp.pitchRatio = pitch;
            vp.amplitude = std::clamp(amp, 0.0f, 1.0f);
            vp.pan = pan;
        };

        if (patch.mode == 0 || patch.mode == 3) {
            for (const auto& g : grains_) {
                if (!g.active) continue;
                const double age = std::fmod(static_cast<double>(writePtr_) - g.readPos + 2.0 * static_cast<double>(bufferSamples_),
                                             static_cast<double>(bufferSamples_));
                addPoint(static_cast<float>(age), g.pitchRatio,
                         evaluateGrainWindow(g.phase, g.windowShape) * g.gain * 1.6f,
                         g.panR / std::max(0.01f, g.panL + g.panR));
            }
        } else {
            for (int t = 0; t < tapCount_; ++t)
                addPoint(tapDelay_[static_cast<size_t>(t)], tapPitch_, tapAmp_[static_cast<size_t>(t)], t == 0 ? 0.35f : 0.65f);
        }
        snap.activeGrains = count;

        snap.cloudsSeconds = historySamples_ * invSampleRate_;
        const float perBin = historySamples_ / static_cast<float>(binLength_) / static_cast<float>(Snap::kMemoryBins);
        for (size_t k = 0; k < Snap::kMemoryBins; ++k) {
            const auto from = static_cast<size_t>(static_cast<float>(k) * perBin + 0.01f);
            const auto to = std::max(from + 1, static_cast<size_t>(static_cast<float>(k + 1) * perBin + 0.01f));
            float peak = 0.0f;
            for (size_t b = from; b < std::min(to, bins_.size()); ++b) peak = std::max(peak, bins_[(binWrite_ + bins_.size() - 1 - b) % bins_.size()]);
            snap.cloudsMemory[k] = peak;
        }
    }

    static float snapPitch(float semitones, int snap) noexcept {
        static constexpr int kSets[7] = { 0xfff, 0xfff, 0x001, 0x081, 0xab5, 0x5ad, 0x295 }; // bit n: n semitones above the octave
        if (snap <= 0) return semitones;
        const int set = kSets[std::clamp(snap, 0, 6)];
        float best = 0.0f, distance = 1000.0f;
        for (int n = -36; n <= 36; ++n) {
            if ((set >> (((n % 12) + 12) % 12) & 1) == 0) continue;
            const float d = std::abs(static_cast<float>(n) - semitones);
            if (d < distance) { distance = d; best = static_cast<float>(n); }
        }
        return best;
    }

private:
    static inline float evaluateGrainWindow(float phase, float shape) noexcept {
        phase = std::clamp(phase, 0.0f, 1.0f);
        if (shape < 0.33f) {
            // Trapezoid / Boxcar to Triangle
            const float edge = std::max(0.02f, shape * 1.5f);
            if (phase < edge) return phase / edge;
            if (phase > 1.0f - edge) return (1.0f - phase) / edge;
            return 1.0f;
        } else if (shape < 0.66f) {
            // Triangle to Hann
            const float tri = 1.0f - std::abs(2.0f * phase - 1.0f);
            const float hann = 0.5f - 0.5f * std::cos(phase * stmlib::kTwoPi);
            return stmlib::Crossfade(tri, hann, (shape - 0.33f) * 3.03f);
        } else {
            // Smooth raised cosine bell
            const float hann = 0.5f - 0.5f * std::cos(phase * stmlib::kTwoPi);
            return hann * hann * 1.25f;
        }
    }

    void takeIncoming() noexcept {
        if (incoming_.update()) imageWaiting_ = true;
        if (!imageWaiting_) return;
        auto* image = incoming_.get();
        if (image == nullptr || std::abs(image->sampleRate - static_cast<double>(sampleRate_)) > 0.5 || image->left.size() != bufferSamples_) { imageWaiting_ = false; return; }
        const juce::SpinLock::ScopedTryLockType lock(bufferLock_);
        if (!lock.isLocked()) return; // the old memory is just being saved: try again in the next sub-block
        imageWaiting_ = false;
        std::swap(bufferL_, image->left);
        std::swap(bufferR_, image->right);
        bins_ = image->bins;
        binWrite_ = 0;
        binCounter_ = 0;
        binPeak_ = 0.0f;
        writePtr_ = 0;
        loadedSamples_ = image->length;
        loopAnchor_ = -static_cast<double>(image->length);
        for (auto& g : grains_) g.active = false;
        version_.fetch_add(1, std::memory_order_relaxed);
    }

    // The nearest whole number of grid steps, at least one
    double snapToGrid(double samples, double longest) const noexcept {
        const double steps = std::clamp(std::round(samples / stepSamples_), 1.0, std::max(1.0, std::floor(longest / stepSamples_)));
        return std::min(steps * stepSamples_, static_cast<double>(bufferSamples_ - 2048));
    }

    void spawnGrain(float pos, float sizeParam, float pitchRatio, float texture, float spread, bool freeze, int gridOffset = -1) noexcept {
        // Find free or quietest grain slot
        size_t targetIdx = 0;
        float minAmp = 100.0f;
        for (size_t i = 0; i < kMaxGrains; ++i) {
            if (!grains_[i].active) {
                targetIdx = i;
                break;
            }
            const float edgeDist = std::min(grains_[i].phase, 1.0f - grains_[i].phase);
            if (edgeDist < minAmp) {
                minAmp = edgeDist;
                targetIdx = i;
            }
        }

        auto& g = grains_[targetIdx];
        g.active = true;
        g.phase = 0.0f;

        // Grain duration: 15ms to 650ms
        const float durationSamples = (0.015f + sizeParam * sizeParam * 0.635f) * sampleRate_;
        g.phaseInc = 1.0f / std::max(64.0f, durationSamples);
        if (scatter_ > 0.0f)
            pitchRatio = stmlib::SemitonesToRatio(snapPitch(grainPitch_ + rng_.GetBipolar() * 12.0f * scatter_, grainSnap_));
        const bool backwards = reverse_ > 0.0f && rng_.GetFloat() < reverse_;
        g.pitchRatio = backwards ? -pitchRatio : pitchRatio;
        g.windowShape = texture;

        // Position in the memory. A frozen memory stands still, so a grain must start far enough back to end inside it
        double delaySamples = 0.0;
        if (gridOffset >= 0) {
            const double wanted = static_cast<double>(pos) * historySamples_ + gridOffset * stepSamples_;
            delaySamples = snapToGrid(wanted, historySamples_);
        } else {
            const float jitter = rng_.GetBipolar() * sampleRate_ * 0.045f * (0.2f + sizeParam);
            delaySamples = pos * historySamples_ + jitter + (backwards ? 0.0f : durationSamples * std::max(0.0f, pitchRatio - 1.0f)) + 64.0f;
        }
        const double needed = backwards ? 64.0 : static_cast<double>(durationSamples * std::max(0.0f, freeze ? pitchRatio : pitchRatio - 1.0f)) + 64.0;
        delaySamples = std::clamp(freeze || gridOffset >= 0 ? std::max(delaySamples, needed) : delaySamples, 64.0, static_cast<double>(bufferSamples_ - 2048));
        g.readPos = std::fmod(static_cast<double>(writePtr_.load(std::memory_order_relaxed)) - delaySamples + static_cast<double>(bufferSamples_),
                              static_cast<double>(bufferSamples_));

        const float panAngle = std::clamp(0.5f + rng_.GetBipolar() * 0.5f * spread, 0.0f, 1.0f) * (stmlib::kPi * 0.5f);
        g.panL = std::cos(panAngle);
        g.panR = std::sin(panAngle);
        g.gain = 0.55f;
    }

    void processGranular(bool freeze, float pos, float sz, float pitchRatio, float dens, float tex,
                         float fb, float sprd, const float* inL, const float* inR, float* wetL, float* wetR, size_t size) noexcept {
        // Compute grain trigger rate from bipolar density around 0.5
        const float densDev = std::abs(dens - 0.5f) * 2.0f;
        const bool stochastic = (dens >= 0.5f);
        const float grainDuration = (0.015f + sz * sz * 0.635f) * sampleRate_;
        const float overlap = 0.5f + densDev * 10.5f;
        const float spawnProbPerSample = overlap / std::max(64.0f, grainDuration);

        for (size_t i = 0; i < size; ++i) {
            if (sync_) {
                // Every step starts one grain, or up to six that listen to neighbouring steps
                const double at = gridPosition_ + static_cast<double>(i) * gridPerSample_;
                if (std::floor(at + 1.0e-6) != std::floor(at - gridPerSample_ + 1.0e-6)) {
                    const int count = 1 + static_cast<int>(std::lround(densDev * 5.0f));
                    for (int c = 0; c < count; ++c)
                        spawnGrain(pos, sz, pitchRatio, tex, sprd, freeze, stochastic && c > 0 ? static_cast<int>(rng_.GetFloat() * 7.99f) : c);
                }
            } else if (stochastic) {
                if (rng_.GetFloat() < spawnProbPerSample) {
                    spawnGrain(pos, sz, pitchRatio, tex, sprd, freeze);
                }
            } else {
                grainSpawnCounter_ += spawnProbPerSample;
                if (grainSpawnCounter_ >= 1.0f) {
                    grainSpawnCounter_ -= 1.0f;
                    spawnGrain(pos, sz, pitchRatio, tex, sprd, freeze);
                }
            }

            float sumL = 0.0f;
            float sumR = 0.0f;
            int activeCount = 0;

            for (auto& g : grains_) {
                if (!g.active) continue;
                ++activeCount;

                const float win = evaluateGrainWindow(g.phase, g.windowShape) * g.gain;
                const float sL = stmlib::InterpolateHermite(bufferL_.data(), g.readPos, bufferMask_);
                const float sR = stmlib::InterpolateHermite(bufferR_.data(), g.readPos, bufferMask_);
                g.readPos += g.pitchRatio;
                if (g.readPos >= static_cast<double>(bufferSamples_)) g.readPos -= static_cast<double>(bufferSamples_);
                else if (g.readPos < 0.0) g.readPos += static_cast<double>(bufferSamples_);

                sumL += sL * win * g.panL;
                sumR += sR * win * g.panR;

                g.phase += g.phaseInc;
                if (g.phase >= 1.0f) {
                    g.active = false;
                }
            }

            const float norm = 1.0f / std::sqrt(static_cast<float>(std::max(1, activeCount)) * 0.45f + 1.0f);
            float outSampleL = stmlib::SoftLimit(sumL * norm);
            float outSampleR = stmlib::SoftLimit(sumR * norm);

            // Write input + filtered feedback to circular buffer unless frozen
            if (!freeze) {
                const float fbL = dcL_.Process(fbFilterL_.Process<stmlib::FILTER_MODE_LOW_PASS>(outSampleL * fb));
                const float fbR = dcR_.Process(fbFilterR_.Process<stmlib::FILTER_MODE_LOW_PASS>(outSampleR * fb));
                writeToBuffer(inL[i] + fbL, inR[i] + fbR);
            }

            wetL[i] = outSampleL;
            wetR[i] = outSampleR;
        }
    }

    void processPitchShifter(bool freeze, float pos, float sz, float pitchRatio, float /*dens*/, float tex,
                             float fb, float sprd, const float* inL, const float* inR, float* wetL, float* wetR, size_t size) noexcept {
        // Two Hann-windowed taps sweep their delay across the window. A delay that changes by
        // (1 - ratio) samples per sample plays back at exactly `ratio`, whatever the window size,
        // so the sweep speed is signed and nothing else may nudge it.
        const float winSamples = (0.025f + sz * 0.18f) * sampleRate_;
        double baseDelay = (0.01f + pos * 1.2f * getReach()) * sampleRate_;
        if (loadedSamples_ > 0.0f) baseDelay = pos * std::max(0.0f, historySamples_ - winSamples) + 64.0f;
        if (sync_) baseDelay = snapToGrid(pos * historySamples_, historySamples_);
        // A frozen memory doesn't move under the taps, so they do all the moving themselves
        const float phaseStep = ((freeze ? 0.0f : 1.0f) - pitchRatio) / winSamples;

        for (size_t i = 0; i < size; ++i) {
            wsolaPhaseA_ += phaseStep;
            wsolaPhaseA_ -= std::floor(wsolaPhaseA_);
            wsolaPhaseB_ = std::fmod(wsolaPhaseA_ + 0.5f, 1.0f);

            const float winA = 0.5f - 0.5f * std::cos(wsolaPhaseA_ * stmlib::kTwoPi);
            const float winB = 0.5f - 0.5f * std::cos(wsolaPhaseB_ * stmlib::kTwoPi);

            const double dA = baseDelay + wsolaPhaseA_ * winSamples;
            const double dB = baseDelay + wsolaPhaseB_ * winSamples;

            const double idxA = static_cast<double>(writePtr_ + bufferSamples_) - dA;
            const double idxB = static_cast<double>(writePtr_ + bufferSamples_) - dB;
            const double spreadOffset = sprd * 48.0;
            const int32_t mask = bufferMask_;

            const float sL = stmlib::InterpolateHermite(bufferL_.data(), idxA, mask) * winA
                           + stmlib::InterpolateHermite(bufferL_.data(), idxB, mask) * winB;
            const float sR = stmlib::InterpolateHermite(bufferR_.data(), idxA - spreadOffset, mask) * winA
                           + stmlib::InterpolateHermite(bufferR_.data(), idxB + spreadOffset, mask) * winB;

            if (i + 1 == size) {
                tapCount_ = 2;
                tapPitch_ = pitchRatio;
                tapDelay_[0] = static_cast<float>(dA); tapAmp_[0] = winA;
                tapDelay_[1] = static_cast<float>(dB); tapAmp_[1] = winB;
            }

            if (!freeze) {
                writeToBuffer(inL[i] + sL * fb * (0.5f + 0.4f * tex), inR[i] + sR * fb * (0.5f + 0.4f * tex));
            }

            wetL[i] = stmlib::SoftLimit(sL);
            wetR[i] = stmlib::SoftLimit(sR);
        }
    }

    void processLoopingDelay(bool freeze, float pos, float sz, float pitchRatio, float /*dens*/, float tex,
                             float fb, float sprd, const float* inL, const float* inR, float* wetL, float* wetR, size_t size) noexcept {
        // Each pass replays the latest `loopLen` of sound, ending `startOffset` ago, at `ratio` speed
        // (1 = original pitch). The segment is re-anchored at the start of every pass, so the loop
        // follows the music - or holds still when the memory is frozen.
        double loopLen = (0.04 + sz * 1.8) * sampleRate_;
        double startOffset = (0.01 + pos * 1.5 * getReach()) * sampleRate_;
        double loopSteps = 1.0;
        if (loadedSamples_ > 0.0f) {
            loopLen = std::min(loopLen, static_cast<double>(historySamples_));
            startOffset = pos * (historySamples_ - loopLen);
        }
        if (sync_) {
            // Size picks a loop of 1, 2, 4 or 8 steps
            loopSteps = std::exp2(std::floor(std::min(sz, 0.99f) * 4.0f));
            while (loopSteps > 1.0 && loopSteps * stepSamples_ > sampleRate_ * 16.0) loopSteps *= 0.5;
            loopLen = std::min(loopSteps * stepSamples_, static_cast<double>(sampleRate_) * 16.0);
            startOffset = std::round(pos * historySamples_ / stepSamples_) * stepSamples_;
            startOffset = std::min(startOffset, static_cast<double>(bufferSamples_) - loopLen * 2.0 - 4096.0);
        }

        for (size_t i = 0; i < size; ++i) {
            wsolaPhaseA_ += static_cast<float>(pitchRatio / loopLen);
            bool restart = wsolaPhaseA_ >= 1.0f;
            if (restart) wsolaPhaseA_ -= std::floor(wsolaPhaseA_);
            if (sync_) {
                // Passes begin on the grid. At other speeds they still restart there
                const double at = (gridPosition_ + static_cast<double>(i) * gridPerSample_) / loopSteps, step = gridPerSample_ / loopSteps;
                if (std::floor(at + 1.0e-7) != std::floor(at - step + 1.0e-7)) { restart = true; wsolaPhaseA_ = 0.0f; }
            }
            if (restart) {
                loopAnchor_ = static_cast<double>(writePtr_) - startOffset - loopLen;
                reversedPass_ = reverse_ > 0.0f && rng_.GetFloat() < reverse_;
            }

            const double readPos = loopAnchor_ + (reversedPass_ ? 1.0 - wsolaPhaseA_ : static_cast<double>(wsolaPhaseA_)) * loopLen;
            const float readDelay = static_cast<float>(std::fmod(static_cast<double>(writePtr_) - readPos + 4.0 * static_cast<double>(bufferSamples_),
                                                                 static_cast<double>(bufferSamples_)));
            const double idxL = readPos + 2.0 * static_cast<double>(bufferSamples_);
            const double idxR = idxL - sprd * 320.0;
            const int32_t mask = bufferMask_;

            const float env = evaluateGrainWindow(wsolaPhaseA_, 0.25f + tex * 0.5f);
            const float sL = stmlib::InterpolateHermite(bufferL_.data(), idxL, mask) * env;
            const float sR = stmlib::InterpolateHermite(bufferR_.data(), idxR, mask) * env;

            if (i + 1 == size) {
                tapCount_ = 1;
                tapPitch_ = pitchRatio;
                tapDelay_[0] = readDelay; tapAmp_[0] = env;
            }

            if (!freeze) {
                writeToBuffer(inL[i] + sR * fb, inR[i] + sL * fb);
            }

            wetL[i] = sL;
            wetR[i] = sR;
        }
    }

    void processSpectralWarp(bool freeze, float pos, float sz, float pitchRatio, float dens, float tex,
                             float fb, float sprd, const float* inL, const float* inR, float* wetL, float* wetR, size_t size) noexcept {
        // First run granular engine, then pass through a resonant 8-band spectral phase/formant bank
        processGranular(freeze, pos, sz, pitchRatio, dens, tex, fb, sprd, inL, inR, wetL, wetR, size);

        static constexpr std::array<float, 8> kBandFreqs = {
            160.0f, 320.0f, 640.0f, 1100.0f, 1900.0f, 3200.0f, 5400.0f, 8800.0f
        };
        const float q = 1.5f + tex * 6.5f;
        const float shift = stmlib::SemitonesToRatio((pos - 0.5f) * 18.0f);

        for (size_t b = 0; b < 8; ++b) {
            const float f = std::clamp(kBandFreqs[b] * shift * invSampleRate_, 0.002f, 0.45f);
            spectralBandsL_[b].set_f_q(f, q);
            spectralBandsR_[b].set_f_q(std::clamp(f * (1.0f + sprd * 0.06f), 0.002f, 0.45f), q);
        }

        for (size_t i = 0; i < size; ++i) {
            float accL = 0.0f;
            float accR = 0.0f;
            for (size_t b = 0; b < 8; ++b) {
                const float weight = (b & 1) ? (0.4f + sz * 0.6f) : (1.0f - sz * 0.4f);
                accL += spectralBandsL_[b].Process<stmlib::FILTER_MODE_BAND_PASS_NORMALIZED>(wetL[i]) * weight;
                accR += spectralBandsR_[b].Process<stmlib::FILTER_MODE_BAND_PASS_NORMALIZED>(wetR[i]) * weight;
            }
            wetL[i] = stmlib::Crossfade(wetL[i], stmlib::SoftLimit(accL * 0.65f), 0.65f);
            wetR[i] = stmlib::Crossfade(wetR[i], stmlib::SoftLimit(accR * 0.65f), 0.65f);
        }
    }

    // Writes one stereo frame into the circular memory and keeps the coarse envelope the UI draws
    inline void writeToBuffer(float l, float r) noexcept {
        l = stmlib::SoftLimit(l);
        r = stmlib::SoftLimit(r);
        bufferL_[writePtr_] = l;
        bufferR_[writePtr_] = r;
        writePtr_ = (writePtr_ + 1) & static_cast<size_t>(bufferMask_);

        binPeak_ = std::max(binPeak_, std::max(std::abs(l), std::abs(r)));
        if (++binCounter_ >= binLength_) {
            bins_[binWrite_] = binPeak_;
            binWrite_ = (binWrite_ + 1) % bins_.size();
            binCounter_ = 0;
            binPeak_ = 0.0f;
        }
    }

    // How much further back the pitch shifter and the looper reach with a longer memory
    float getReach() const noexcept { return historySamples_ / (kClassicSeconds * sampleRate_); }

    static constexpr double kBinsPerSecond = 30.0;

    float sampleRate_ = 48000.0f;
    float invSampleRate_ = 1.0f / 48000.0f;
    float historySamples_ = 48000.0f * kClassicSeconds;
    float loadedSamples_ = 0.0f; // length of the loaded sound while it stays frozen, otherwise 0
    std::atomic<float> historyNow_{ 0.0f };
    std::atomic<juce::uint32> version_{ 0 };
    ric::core::Handoff<Image> incoming_;
    bool imageWaiting_ = false;
    mutable juce::SpinLock bufferLock_; // held while the buffers are swapped, resized or copied

    float grainPitch_ = 0.0f, scatter_ = 0.0f, reverse_ = 0.0f;
    int grainSnap_ = 0;
    bool sync_ = false, reversedPass_ = false;
    double gridPosition_ = 0.0, gridPerSample_ = 0.0, stepSamples_ = 0.0;

    // Loudness of the memory over time, for the picture
    std::array<float, 1024> bins_{};
    size_t binWrite_ = 0;
    int binCounter_ = 0;
    int binLength_ = 1600;
    float binPeak_ = 0.0f;

    int tapCount_ = 0;
    float tapPitch_ = 1.0f;
    std::array<float, 2> tapDelay_{};
    std::array<float, 2> tapAmp_{};

    std::vector<float> bufferL_;
    std::vector<float> bufferR_;
    size_t bufferSamples_ = 262144;
    int32_t bufferMask_ = 262143;
    std::atomic<size_t> writePtr_{ 0 };

    std::array<Grain, kMaxGrains> grains_{};
    float grainSpawnCounter_ = 0.0f;
    float wsolaPhaseA_ = 0.0f;
    float wsolaPhaseB_ = 0.5f;
    double loopAnchor_ = 0.0;

    stmlib::Random rng_;
    stmlib::DiffusionReverb reverb_;
    stmlib::Svf fbFilterL_;
    stmlib::Svf fbFilterR_;
    stmlib::DcBlocker dcL_;
    stmlib::DcBlocker dcR_;
    std::array<stmlib::Svf, 8> spectralBandsL_{};
    std::array<stmlib::Svf, 8> spectralBandsR_{};
};

} // namespace ric::dsp
