#pragma once
#include "Wrappers/PlaitsWrapper.h"
#include "Wrappers/BraidsWrapper.h"
#include "Wrappers/RingsWrapper.h"
#include "Wrappers/MarblesWrapper.h"
#include "Modulation/EnvGenerator.h"
#include "Modulation/PolyLFO.h"
#include "Modulation/ModMatrix.h"
#include "../Tuning/NoteTuning.h"
#include <array>
#include <cstdint>

namespace ric::dsp {

struct ADSRParams {
    float attack = 0.015f;
    float decay = 1.5f;
    float sustain = 0.5f;
    float release = 2.5f;
};

struct VoiceContextParams {
    bool exciterBypass = false;
    bool ringsBypass = false;
    bool cloudsBypass = false;

    int inputSource = 0;      // 0=Internal Synth, 1=External Audio FX, 2=Synth + External Audio
    int oscEngine = 0;
    int ringsModel = 0;
    int ringsPoly = 1;

    std::array<float, 3> lfoRates{ 0.35f, 0.22f, 0.14f };
    std::array<int, 3> lfoShapes{ 0, 1, 0 };
    std::array<bool, 3> lfoSync{ false, false, false };
    std::array<float, 3> lfoBeats{ 1.0f, 1.0f, 1.0f };   // cycle length in quarter notes when synced
    int loomPitchTarget = 1;                             // 0 rhythm only, 1 voice & body, 2 voice, 3 body
    std::array<ADSRParams, 3> envs{};
    bool ownChord = false;                               // the body's strings follow `chord` (semitones)
    std::array<float, 3> chord{ 7.0f, 12.0f, 19.0f };
    float velocityToStrike = 1.0f;                       // 0: every note strikes alike
    const UserWavetable* wavetable = nullptr;
    const NoteTuning* tuning = nullptr;

    std::array<float, ric::mod::ModMatrix::kNumDests> baseDestParams{};
};

class SynthVoice {
public:
    static constexpr size_t kSubBlockSize = 24;

    void prepare(double sampleRate, int voiceIndex) noexcept;
    void reset() noexcept;

    void noteOn(int midiNote, float velocity, int16_t channel, int32_t clapNoteId, bool legato = false, float velocityToStrike = 1.0f) noexcept;
    void noteOff(float velocity) noexcept;
    void triggerGenerativeStrum(float pitchOffsetSemis, float velocity = 0.75f) noexcept;
    void setGenerativePitch(float semis) noexcept { generativePitchSemis_ = semis; }
    void setDroneFXActive(bool active) noexcept;

    // CLAP per-note modulation & MPE expression hooks
    void applyClapPolyMod(ric::mod::Dest dest, float offset) noexcept;
    void clearClapPolyMod() noexcept;
    // What the player's hands do, smoothed over a few milliseconds on their way to the matrix
    void setPlaying(ric::mod::Source s, float value) noexcept { playing_[index(s)] = value; }
    void snapPlaying() noexcept { smoothedPlaying_ = playing_; }
    void setMpePitchBend(float semitones) noexcept { mpePitchBendSemis_ = semitones; }
    void setNoteExpressionTuning(float semitones) noexcept { noteExprTuningSemis_ = semitones; }

    // Renders up to 24 samples into dryBus and cloudsSendBus, returning true if voice just finished
    bool renderSubBlock(const VoiceContextParams& ctx,
                        const ric::mod::ModMatrix& modMatrix,
                        const MarblesState& marblesState,
                        const std::array<float, 3>& globalLfoValues,
                        const float* extAudioIn,
                        float* dryBusL, float* dryBusR,
                        float* cloudsSendL, float* cloudsSendR,
                        float* outScopeExciter,
                        float* outScopeOdd,
                        float* outScopeEven,
                        size_t numSamples) noexcept;

    bool isActive() const noexcept { return isActive_; }
    bool isDroneFx() const noexcept { return droneFxActive_; }
    bool isGateOpen() const noexcept { return gateOpen_; }
    // The key is up but the sustain pedal is keeping the note going
    bool isPedalHeld() const noexcept { return pedalHeld_; }
    void setPedalHeld(bool held) noexcept { pedalHeld_ = held; }
    int getMidiNote() const noexcept { return midiNote_; }
    int16_t getChannel() const noexcept { return channel_; }
    int32_t getClapNoteId() const noexcept { return clapNoteId_; }
    uint64_t getNoteOnCounter() const noexcept { return noteOnTimestamp_; }
    void setNoteOnCounter(uint64_t t) noexcept { noteOnTimestamp_ = t; }
    float getVoiceEnergy() const noexcept { return currentEnergy_; }
    float getEffectivePitchNote() const noexcept { return effectiveNote_; }
    float getModulatedDest(ric::mod::Dest d) const noexcept {
        return finalDestParams_[static_cast<size_t>(d)];
    }
    const std::array<float, ric::mod::ModMatrix::kNumSources>& getModSources() const noexcept {
        return currentSources_;
    }

private:
    int voiceIndex_ = 0;
    bool isActive_ = false;
    bool gateOpen_ = false;
    bool pedalHeld_ = false;
    bool droneFxActive_ = false;
    int midiNote_ = 60;
    int16_t channel_ = 0;
    int32_t clapNoteId_ = -1;
    uint64_t noteOnTimestamp_ = 0;
    float velocity_ = 0.8f;
    float generativePitchSemis_ = 0.0f;
    float effectiveNote_ = 60.0f;
    float currentEnergy_ = 0.0f;

    static constexpr size_t kPlaying = static_cast<size_t>(ric::mod::Source::Count) - static_cast<size_t>(ric::mod::Source::Velocity);
    static constexpr size_t index(ric::mod::Source s) noexcept { return static_cast<size_t>(s) - static_cast<size_t>(ric::mod::Source::Velocity); }
    std::array<float, kPlaying> playing_{}, smoothedPlaying_{};
    float smoothing_ = 0.0f; // per sample
    float level_ = 1.0f;     // the loudness the matrix asks for, followed without steps
    juce::Random random_;
    float mpePitchBendSemis_ = 0.0f;
    float noteExprTuningSemis_ = 0.0f;

    PlaitsWrapper plaits_;
    BraidsWrapper braids_;
    RingsWrapper rings_;

    std::array<ric::mod::EnvGenerator, 3> envs_{};

    std::array<float, ric::mod::ModMatrix::kNumSources> currentSources_{};
    std::array<float, ric::mod::ModMatrix::kNumDests> clapPolyOffsets_{};
    std::array<float, ric::mod::ModMatrix::kNumDests> finalDestParams_{};
};

} // namespace ric::dsp
