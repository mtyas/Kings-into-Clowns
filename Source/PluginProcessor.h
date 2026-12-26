#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <clap-juce-extensions/clap-juce-extensions.h>
#include "Core/ParameterDefinitions.h"
#include "Core/ClapPolyParameter.h"
#include "Core/LockFreeVisualFifo.h"
#include "Core/FactoryPresets.h"
#include "Core/MidiLearnManager.h"
#include "Core/PresetManager.h"
#include "Core/MorphPad.h"
#include "Core/MidiCapture.h"
#include "Core/Handoff.h"
#include "Tuning/NoteTuning.h"
#include "UI/ABCompare.h"
#include "DSP/SynthEngine.h"
#include <array>
#include <vector>

// Every parameter the audio thread reads; resolved to raw atomics once so processBlock does no string lookups
#define RIC_RAW_PARAMS(X) \
    X(exciterBypass) X(ringsBypass) X(cloudsBypass) \
    X(inputSource) X(oscEngine) X(oscTune) X(oscHarmonics) X(oscTimbre) X(oscMorph) \
    X(subBlend) X(strikeLevel) X(directMix) \
    X(ringsModel) X(ringsPoly) X(ringsStructure) X(ringsBrightness) X(ringsDamping) X(ringsPosition) X(ringsTune) \
    X(cloudsMode) X(cloudsFreeze) X(cloudsPosition) X(cloudsSize) X(cloudsDensity) X(cloudsTexture) \
    X(cloudsPitch) X(cloudsFeedback) X(cloudsReverb) X(cloudsDryWet) X(cloudsSpread) \
    X(lfo1Rate) X(lfo1Shape) X(lfo2Rate) X(lfo2Shape) X(lfo3Rate) X(lfo3Shape) \
    X(lfo1Sync) X(lfo1Division) X(lfo2Sync) X(lfo2Division) X(lfo3Sync) X(lfo3Division) \
    X(env1Attack) X(env1Decay) X(env1Sustain) X(env1Release) \
    X(env2Attack) X(env2Decay) X(env2Sustain) X(env2Release) \
    X(env3Attack) X(env3Decay) X(env3Sustain) X(env3Release) \
    X(marblesEnable) X(marblesTempoSync) X(marblesDivision) X(marblesRate) X(marblesDejaVu) \
    X(marblesSpread) X(marblesSteps) X(marblesLength) X(marblesJitter) X(marblesPitchTarget) \
    X(polyphonyMode) X(masterGain) \
    X(cloudsMemory) X(cloudsSync) X(cloudsDivision) X(cloudsReverse) X(cloudsScatter) X(cloudsSnap) \
    X(loomScale) X(loomMidiOut) X(ownChord) X(chord2) X(chord3) X(chord4) \
    X(morphOn) X(morphX) X(morphY) X(bendRange) X(mpeBendRange) X(velocityToStrike)

class KingsIntoClownsProcessor : public juce::AudioProcessor,
                                 public clap_juce_extensions::clap_properties,
                                 public clap_juce_extensions::clap_juce_audio_processor_capabilities {
public:
    KingsIntoClownsProcessor();
    ~KingsIntoClownsProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; } // the loom's notes
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // CLAP capabilities overrides
    bool isInputMain(int /*input*/) override { return true; }
    bool supportsVoiceInfo() override { return true; }
    bool voiceInfoGet(clap_voice_info* info) override;
    bool supportsNoteExpressions() override { return true; }
    bool supportsDirectEvent(uint16_t space_id, uint16_t type) override;
    void handleDirectEvent(const clap_event_header_t* event, int sampleOffset) override;
    bool supportsOutboundEvents() override { return true; }
    void addOutboundEventsToQueue(const clap_output_events* out_events,
                                  const juce::MidiBuffer& midiBuffer,
                                  int sampleOffset) override;

    // Accessors for Editor UI
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts_; }
    juce::UndoManager& getUndoManager() noexcept { return undoManager_; }
    /** Takes back the last change. Changes made with the controls are only recorded a moment later, so record them first */
    bool undoLastChange() { apvts_.copyState(); return undoManager_.undo(); }
    ABCompare& getABCompare() noexcept { return abCompare_; }
    ric::core::MidiLearnManager& getMidiLearnManager() noexcept { return midiLearn_; }
    ric::core::PresetManager& getPresetManager() noexcept { return *presetManager_; }
    ric::core::LockFreeVisualFifo& getVisualFifo() noexcept { return visualFifo_; }
    ric::dsp::SynthEngine& getSynthEngine() noexcept { return synthEngine_; }
    ric::core::MorphPad& getMorphPad() noexcept { return morph_; }
    NoteTuning& getTuning() noexcept { return tuning_; }
    MidiCapture::Clip getLoomClip(int bars) const { return loomCapture_.getLastBars(bars); }

    // Puts a sound file into the clouds' memory and freezes it there. Returns what went wrong, or nothing
    juce::String loadCloudSound(const juce::File& file);
    juce::String getCloudSoundName() const;

    // Replaces the waves of the Wavetable Matrix voice; an empty file name brings the built-in ones back
    juce::String loadWavetable(const juce::File& file);
    void clearWavetable();
    juce::String getWavetableName() const { return wavetableName_; }

    // Tells the host that something changed which isn't a parameter
    void projectChanged() { updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true)); }
    juce::String getCurrentPoemSubtitle() const;

    // Remembered editor width (the editor keeps a fixed aspect ratio)
    int getSavedEditorWidth() const;
    void setSavedEditorWidth(int width);

    // Audition / Strum trigger from UI
    void triggerManualStrum(int midiNote = 60, float velocity = 0.85f) noexcept;

private:
    enum class Raw : size_t {
#define RIC_RAW_ENUM(name) name,
        RIC_RAW_PARAMS(RIC_RAW_ENUM)
#undef RIC_RAW_ENUM
        Count
    };

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void bindClapPolyCallbacks();
    void cacheRawParameters();
    float raw(Raw r) const noexcept {
        const auto i = static_cast<size_t>(r);
        return morphing_ && morph_.blends(i) ? morph_.get(i) : rawParams_[i]->load(std::memory_order_relaxed);
    }
    void setWavetable(std::unique_ptr<ric::dsp::UserWavetable> table);
    void savePatchExtras(juce::XmlElement& xml) const;
    void loadPatchExtras(const juce::XmlElement* xml);
    void setCloudSound(std::shared_ptr<ric::dsp::CloudSound> sound);
    std::shared_ptr<ric::dsp::CloudSound> getHeldSound() const;
    void captureTransport(const juce::MidiBuffer& notes, int numSamples, double bpm, double beatsPerBar, bool playing, double ppq) noexcept {
        loomCapture_.record(notes, numSamples, getSampleRate(), bpm, beatsPerBar, playing, ppq);
    }
    ric::dsp::EngineParameters gatherEngineParameters() const noexcept;

    // Filled in by createParameterLayout() while apvts_ is being constructed, so it must be
    // declared (and therefore constructed) before apvts_.
    std::vector<ric::core::ClapPolyParameter*> polyParams_;

    juce::UndoManager undoManager_;
    juce::AudioProcessorValueTreeState apvts_;
    ric::dsp::SynthEngine synthEngine_;
    ric::core::LockFreeVisualFifo visualFifo_;
    ric::core::MidiLearnManager midiLearn_;
    ABCompare abCompare_{ *this, { "MidiLearnMappings" } };
    std::unique_ptr<ric::core::PresetManager> presetManager_;

    std::array<std::atomic<float>*, static_cast<size_t>(Raw::Count)> rawParams_{};

    ric::core::MorphPad morph_;
    bool morphing_ = false; // audio thread
    NoteTuning tuning_;
    juce::MidiBuffer loomNotes_;
    MidiCapture loomCapture_;

    ric::core::Handoff<ric::dsp::UserWavetable> wavetable_;
    juce::String wavetableName_, wavetableText_;

    // The frozen memory, kept over a change of sample rate and saved with the project
    mutable juce::CriticalSection soundLock_;
    std::shared_ptr<ric::dsp::CloudSound> heldSound_;       // waiting for, or already in, the clouds
    juce::String soundName_;
    std::atomic<bool> soundReleased_{ false };
    double preparedRate_ = 48000.0;
    mutable juce::uint32 savedVersion_ = 0xffffffffu;
    mutable juce::String savedSound_, savedName_;
    mutable std::weak_ptr<ric::dsp::CloudSound> savedSource_;
    bool prepared_ = false;

    std::atomic<int> pendingAuditionNote_{ -1 };
    std::atomic<float> pendingAuditionVel_{ 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KingsIntoClownsProcessor)
};
