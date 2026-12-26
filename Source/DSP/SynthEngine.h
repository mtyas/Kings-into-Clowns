#pragma once
#include <algorithm>
#include "SynthVoice.h"
#include "Wrappers/CloudsWrapper.h"
#include "Wrappers/MarblesWrapper.h"
#include "../Core/LockFreeVisualFifo.h"
#include "../Core/MidiLearnManager.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace ric::dsp {

struct TerminatedNoteEvent {
    int32_t noteId = -1;
    int16_t portIndex = 0;
    int16_t channel = 0;
    int16_t key = 60;
    uint32_t sampleOffset = 0;
};

struct EngineParameters {
    VoiceContextParams voiceCtx{};
    CloudsPatch clouds{};
    MarblesPatch marbles{};
    int maxPolyphony = 8; // 1, 4, 8, or 16
    double hostBpm = 120.0;
    double hostPpqAtBlockStart = 0.0; // quarter notes since song start
    bool hostPlaying = false;
    float masterGainLinear = 1.0f;
    float bendRange = 2.0f, mpeBendRange = 12.0f;
    bool cloudSync = false;
    double cloudBeats = 0.5;          // grid step in quarter notes
    juce::MidiBuffer* loomNotes = nullptr; // receives what the loom plays
    // Separate outputs, or null: the voices and bodies before the clouds, and the clouds alone
    std::array<float*, 2> bodyOut{}, cloudOut{};
};

class SynthEngine {
public:
    static constexpr size_t kMaxVoices = 16;
    static constexpr size_t kSubBlockSize = 24;

    void prepare(double sampleRate, int maxBlockSize) noexcept;
    void reset() noexcept;

    SynthVoice* handleNoteOn(int midiNote, float velocity, int16_t channel, int32_t clapNoteId = -1) noexcept;
    void handleNoteOff(int midiNote, float velocity, int16_t channel, int32_t clapNoteId = -1) noexcept;
    void handleAllNotesOff() noexcept;

    // MPE & CLAP per-note modulation hooks
    void handleChannelPressure(int16_t channel, float pressure) noexcept;
    void handleController(int16_t channel, int ccNumber, float normalizedVal) noexcept;
    void handlePitchWheel(int16_t channel, float normalizedBend, float rangeSemis) noexcept;
    void handleClapPolyModulation(ric::mod::Dest dest, int32_t noteId, int16_t channel, int16_t key, float amount) noexcept;
    void handleClapNoteExpression(int32_t noteId, int16_t channel, int16_t key, int expressionId, double value) noexcept;

    void renderBlock(juce::AudioBuffer<float>& buffer,
                     const juce::MidiBuffer& midiMessages,
                     const EngineParameters& params,
                     ric::core::LockFreeVisualFifo& visualFifo,
                     ric::core::MidiLearnManager* midiLearn = nullptr) noexcept;

    const std::vector<TerminatedNoteEvent>& getTerminatedNotes() const noexcept { return terminatedNotes_; }
    void clearTerminatedNotes() noexcept { terminatedNotes_.clear(); }

    ric::mod::ModMatrix& getModMatrix() noexcept { return modMatrix_; }
    const ric::mod::ModMatrix& getModMatrix() const noexcept { return modMatrix_; }
    CloudsWrapper& getClouds() noexcept { return clouds_; }
    const CloudsWrapper& getClouds() const noexcept { return clouds_; }
    LoomPattern& getLoomPattern() noexcept { return marbles_.getPattern(); }
    const LoomPattern& getLoomPattern() const noexcept { return marbles_.getPattern(); }
    void setTuning(const NoteTuning* tuning) noexcept { tuning_ = tuning; }

private:
    SynthVoice* findVoiceToAllocate(int midiNote, int16_t channel, int maxAllowedVoices, bool& outIsLegato) noexcept;
    void renderSubBlockInternal(int startSample, int numSamples,
                                const float* extInMono,
                                float* outL, float* outR,
                                const EngineParameters& params,
                                ric::core::LockFreeVisualFifo& visualFifo) noexcept;
    void captureScopes(const float* exciter, const float* outL, const float* outR, size_t n) noexcept;

    // Last controller values per MIDI channel, so a note started while the wheel is held (or a
    // reused voice) begins with its own channel's expression instead of the previous note's.
    struct ChannelState {
        float bendSemis = 0.0f;
        float pressure = 0.0f;
        float slide = 0.0f;
        float wheel = 0.0f;
        float bend = 0.0f; // -1..1
        bool sustainPedal = false;
    };
    std::array<ChannelState, 16> channels_{};
    ChannelState& channelState(int16_t ch) noexcept { return channels_[static_cast<size_t>(std::clamp<int>(ch, 0, 15))]; }
    bool isSustained(int16_t ch) const noexcept {
        // Channel 1 doubles as the MPE master channel, so its pedal holds every note
        return channels_[0].sustainPedal || channels_[static_cast<size_t>(std::clamp<int>(ch, 0, 15))].sustainPedal;
    }
    void handleSustainPedal(int16_t channel, bool down) noexcept;

    double sampleRate_ = 48000.0;
    int currentMaxPolyphony_ = 8;
    float velocityToStrike_ = 1.0f;
    // What the last note was played like, for the clouds once it has died away
    float lastVelocity_ = 0.0f, lastKey_ = 0.0f, lastRandom_ = 0.0f;
    void toVoices(int16_t channel, ric::mod::Source s, float value) noexcept;
    uint64_t noteCounter_ = 0;

    // Visual telemetry (~60 frames / second, decimated scopes ~10 ms wide)
    static constexpr size_t kScopeLen = ric::core::VisualSnapshot::kScopeSamples;
    std::array<float, kScopeLen> scopeExciterRing_{};
    std::array<float, kScopeLen> scopeLeftRing_{};
    std::array<float, kScopeLen> scopeRightRing_{};
    size_t scopeWrite_ = 0;
    int scopeDecimation_ = 4;
    int scopeDecimationCounter_ = 0;
    int samplesPerFrame_ = 800;
    int samplesSinceFrame_ = 0;
    float framePeakL_ = 0.0f;
    float framePeakR_ = 0.0f;
    bool frameTrigT1_ = false;
    bool frameTrigT3_ = false;

    std::vector<float> extInputMonoBuffer_;
    std::array<SynthVoice, kMaxVoices> voices_{};
    std::array<ric::mod::PolyLFO, 3> globalLfos_{};
    CloudsWrapper clouds_;
    MarblesWrapper marbles_;
    ric::mod::ModMatrix modMatrix_;

    std::vector<TerminatedNoteEvent> terminatedNotes_;

    void playLoomNote(int note, float velocity, int position, const EngineParameters& params) noexcept;
    void endLoomNotes(int position, int numSamples, const EngineParameters& params, bool all) noexcept;
    struct LoomNote { int note = -1; int samplesLeft = 0; };
    std::array<LoomNote, 16> loomNotes_{};
    double freeGrid_ = 0.0; // the clouds' grid while the host is stopped
    const NoteTuning* tuning_ = nullptr;
};

} // namespace ric::dsp
