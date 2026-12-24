#include "../Source/DSP/SynthEngine.h"
#include "../Source/Core/LockFreeVisualFifo.h"
#include "../Source/Core/MidiLearnManager.h"
#include <iostream>
#include <cmath>
#include <cassert>
#include <cstring>
#include <memory>
#include <new>

namespace {

bool verifyBufferFiniteAndActive(const juce::AudioBuffer<float>& buf, float& outRms) {
    double sumSq = 0.0;
    const int chs = buf.getNumChannels();
    const int n = buf.getNumSamples();
    for (int c = 0; c < chs; ++c) {
        const float* p = buf.getReadPointer(c);
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(p[i])) return false;
            sumSq += static_cast<double>(p[i]) * static_cast<double>(p[i]);
        }
    }
    outRms = static_cast<float>(std::sqrt(sumSq / std::max(1, chs * n)));
    return true;
}

ric::dsp::EngineParameters makeDefaultTestParams() {
    using namespace ric::mod;
    ric::dsp::EngineParameters ep{};
    ep.maxPolyphony = 8;
    ep.masterGainLinear = 1.0f;
    ep.voiceCtx.exciterBypass = false;
    ep.voiceCtx.inputSource = 0;
    ep.voiceCtx.ringsBypass = false;
    ep.voiceCtx.cloudsBypass = false;
    ep.voiceCtx.oscEngine = 0;
    ep.voiceCtx.ringsModel = 0;
    ep.voiceCtx.ringsPoly = 1;

    for (size_t i = 0; i < 3; ++i) {
        ep.voiceCtx.lfoRates[i] = 1.5f + static_cast<float>(i);
        ep.voiceCtx.lfoShapes[i] = static_cast<int>(i);
        ep.voiceCtx.envs[i].attack = 0.005f;
        ep.voiceCtx.envs[i].decay = 1.2f;
        ep.voiceCtx.envs[i].sustain = 0.6f;
        ep.voiceCtx.envs[i].release = 1.5f;
    }

    auto& b = ep.voiceCtx.baseDestParams;
    b[static_cast<size_t>(Dest::OscTune)]         = 0.0f;
    b[static_cast<size_t>(Dest::OscHarmonics)]    = 0.5f;
    b[static_cast<size_t>(Dest::OscTimbre)]       = 0.5f;
    b[static_cast<size_t>(Dest::OscMorph)]        = 0.5f;
    b[static_cast<size_t>(Dest::SubBlend)]        = 0.35f;
    b[static_cast<size_t>(Dest::StrikeLevel)]     = 0.65f;
    b[static_cast<size_t>(Dest::DirectMix)]       = 0.2f;
    b[static_cast<size_t>(Dest::RingsStructure)]  = 0.4f;
    b[static_cast<size_t>(Dest::RingsBrightness)] = 0.7f;
    b[static_cast<size_t>(Dest::RingsDamping)]    = 0.8f;
    b[static_cast<size_t>(Dest::RingsPosition)]   = 0.35f;
    b[static_cast<size_t>(Dest::RingsTune)]       = 0.0f;
    b[static_cast<size_t>(Dest::CloudsPosition)]  = 0.35f;
    b[static_cast<size_t>(Dest::CloudsSize)]      = 0.6f;
    b[static_cast<size_t>(Dest::CloudsDensity)]   = 0.72f;
    b[static_cast<size_t>(Dest::CloudsTexture)]   = 0.65f;
    b[static_cast<size_t>(Dest::CloudsPitch)]     = 0.0f;
    b[static_cast<size_t>(Dest::CloudsFeedback)]  = 0.35f;
    b[static_cast<size_t>(Dest::CloudsReverb)]    = 0.6f;
    b[static_cast<size_t>(Dest::CloudsDryWet)]    = 0.45f;

    ep.clouds.mode = 0;
    ep.clouds.freeze = false;
    ep.clouds.position = 0.35f;
    ep.clouds.size = 0.6f;
    ep.clouds.pitch = 0.0f;
    ep.clouds.density = 0.72f;
    ep.clouds.texture = 0.65f;
    ep.clouds.feedback = 0.35f;
    ep.clouds.reverb = 0.6f;
    ep.clouds.stereoSpread = 0.8f;
    ep.clouds.dryWet = 0.45f;

    return ep;
}

} // namespace

int main() {
    std::cout << "=== Kings into Clowns (mtyas) Unified Instrument Verification Suite ===" << std::endl;

    ric::dsp::SynthEngine engine;
    ric::core::LockFreeVisualFifo fifo;
    engine.prepare(48000.0, 512);

    juce::AudioBuffer<float> audioBuf(2, 512);
    juce::MidiBuffer midiBuf;

    // 1. Verify all 12 Plaits/Sub Macro Oscillator Engines
    for (int oscIdx = 0; oscIdx < 12; ++oscIdx) {
        engine.reset();
        auto params = makeDefaultTestParams();
        params.voiceCtx.oscEngine = oscIdx;
        params.voiceCtx.ringsBypass = true;
        params.voiceCtx.cloudsBypass = true;

        midiBuf.clear();
        midiBuf.addEvent(juce::MidiMessage::noteOn(1, 60, 0.9f), 0);

        float rms = 0.0f;
        engine.renderBlock(audioBuf, midiBuf, params, fifo);
        if (!verifyBufferFiniteAndActive(audioBuf, rms) || rms < 0.0001f) {
            std::cerr << "[FAIL] Oscillator Engine " << oscIdx << " failed RMS/finite check (RMS=" << rms << ")" << std::endl;
            return 1;
        }
        std::cout << "[PASS] Macro Oscillator Engine #" << oscIdx << " RMS = " << rms << std::endl;
    }

    // 2. Verify all 6 Rings Physical Modeling Modes (including Exciter Bypass + Direct MIDI Pitch/Mallet)
    for (int ringsIdx = 0; ringsIdx < 6; ++ringsIdx) {
        engine.reset();
        auto params = makeDefaultTestParams();
        params.voiceCtx.ringsModel = ringsIdx;
        params.voiceCtx.exciterBypass = true;
        params.voiceCtx.cloudsBypass = true;

        midiBuf.clear();
        midiBuf.addEvent(juce::MidiMessage::noteOn(1, 64, 0.85f), 0);

        float rms = 0.0f;
        engine.renderBlock(audioBuf, midiBuf, params, fifo);
        if (!verifyBufferFiniteAndActive(audioBuf, rms) || rms < 0.0001f) {
            std::cerr << "[FAIL] Rings Model " << ringsIdx << " failed RMS/finite check (RMS=" << rms << ")" << std::endl;
            return 1;
        }
        // Sustained level over the next ~200 ms, so models can be balanced against each other
        midiBuf.clear();
        double sustainedSq = 0.0;
        float peak = audioBuf.getMagnitude(0, audioBuf.getNumSamples());
        for (int blk = 0; blk < 20; ++blk) {
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
            float blkRms = 0.0f;
            verifyBufferFiniteAndActive(audioBuf, blkRms);
            sustainedSq += static_cast<double>(blkRms) * blkRms;
            peak = std::max(peak, audioBuf.getMagnitude(0, audioBuf.getNumSamples()));
        }
        std::cout << "[PASS] Rings Physical Model #" << ringsIdx << " (Direct MIDI Pitch/Mallet) RMS = " << rms
                  << "  sustained RMS = " << std::sqrt(sustainedSq / 20.0) << "  peak = " << peak << std::endl;
    }

    // 3. Verify External Audio Input FX Mode (Audio In -> Rings -> Clouds without MIDI notes)
    {
        engine.reset();
        auto params = makeDefaultTestParams();
        params.voiceCtx.inputSource = 1;
        params.voiceCtx.exciterBypass = true;
        midiBuf.clear();

        for (int i = 0; i < 512; ++i) {
            const float s = std::sin(static_cast<float>(i) * 0.1f) * 0.5f;
            audioBuf.setSample(0, i, s);
            audioBuf.setSample(1, i, s);
        }

        float rms = 0.0f;
        engine.renderBlock(audioBuf, midiBuf, params, fifo);
        if (!verifyBufferFiniteAndActive(audioBuf, rms) || rms < 0.0001f) {
            std::cerr << "[FAIL] External Audio Input FX Mode failed (RMS=" << rms << ")" << std::endl;
            return 1;
        }
        std::cout << "[PASS] External Audio Input FX Mode (Audio In -> Rings -> Clouds) RMS = " << rms << std::endl;

        // The drone voice must keep listening steadily (it used to switch itself off every few blocks)
        float minRms = 1.0f;
        for (int blk = 0; blk < 60; ++blk) {
            for (int i = 0; i < 512; ++i) {
                const float s = std::sin(static_cast<float>(blk * 512 + i) * 0.1f) * 0.5f;
                audioBuf.setSample(0, i, s);
                audioBuf.setSample(1, i, s);
            }
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
            float blkRms = 0.0f;
            verifyBufferFiniteAndActive(audioBuf, blkRms);
            if (blk >= 4) minRms = std::min(minRms, blkRms);
        }
        if (minRms < 0.005f) {
            std::cerr << "[FAIL] External Audio drone dropped out (min block RMS=" << minRms << ")" << std::endl;
            return 1;
        }
        std::cout << "[PASS] External Audio drone stays steady (min block RMS = " << minRms << ")" << std::endl;
    }

    // 4. Verify 3 LFOs + 3 ADSRs + Loom + Real-Time Modulated Ring Telemetry
    {
        engine.reset();
        auto params = makeDefaultTestParams();
        params.marbles.enabled = true;
        params.marbles.tempoSync = true;
        params.marbles.divisionIndex = 7;
        params.marbles.hostBpm = 140.0;
        midiBuf.clear();

        engine.getModMatrix().assignOrUpdateConnection(ric::mod::Source::LFO1, ric::mod::Dest::RingsStructure, 0.50f);
        engine.getModMatrix().assignOrUpdateConnection(ric::mod::Source::ENV2, ric::mod::Dest::OscTimbre, 0.45f);
        engine.getModMatrix().assignOrUpdateConnection(ric::mod::Source::LOOM, ric::mod::Dest::CloudsPosition, 0.40f);
        engine.handleNoteOn(60, 0.85f, 0, 1001);

        float rms = 0.0f;
        for (int b = 0; b < 6; ++b) {
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
        }
        ric::core::VisualSnapshot snap{};
        const bool gotSnap = fifo.popLatest(snap);
        if (!verifyBufferFiniteAndActive(audioBuf, rms) || rms < 0.0001f || !gotSnap) {
            std::cerr << "[FAIL] 3 LFO + 3 ADSR + Loom + Visual Ring Telemetry test failed" << std::endl;
            return 1;
        }
        std::cout << "[PASS] 3 LFOs + 3 ADSRs + Loom + Live Ring Telemetry (RingsStructure modNorm="
                  << snap.modulatedNormalized[static_cast<size_t>(ric::mod::Dest::RingsStructure)]
                  << ") RMS = " << rms << std::endl;
    }

    // 5. Loom melody target: "Rhythm only" keeps the pitch, "Voice & Body" moves it
    for (int target : { 0, 1 }) {
        engine.reset();
        auto params = makeDefaultTestParams();
        params.marbles.enabled = true;
        params.marbles.tempoSync = false;
        params.marbles.rateHz = 12.0f;
        params.marbles.spread = 0.9f;
        params.marbles.dejaVu = 0.0f;
        params.voiceCtx.loomPitchTarget = target;
        midiBuf.clear();
        float minNote = 999.0f, maxNote = -999.0f;
        for (int blk = 0; blk < 200; ++blk) {
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
            ric::core::VisualSnapshot snap{};
            if (fifo.popLatest(snap))
                for (const auto& v : snap.voices)
                    if (v.active) { minNote = std::min(minNote, v.note); maxNote = std::max(maxNote, v.note); }
        }
        const bool moved = maxNote - minNote > 0.5f;
        if (maxNote < 0.0f || moved != (target == 1)) {
            std::cerr << "[FAIL] Loom melody target " << target << " (notes " << minNote << ".." << maxNote << ")" << std::endl;
            return 1;
        }
        std::cout << "[PASS] Loom melody target " << target << " (voice notes " << minNote << " .. " << maxNote << ")" << std::endl;
    }

    // 7. Strings must always die away after release, whatever the Structure (no self-oscillation)
    for (int model : { 1, 2, 4, 5 }) {
        for (float structure : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f }) {
            engine.reset();
            auto params = makeDefaultTestParams();
            params.voiceCtx.ringsModel = model;
            params.voiceCtx.ringsPoly = 0;
            params.voiceCtx.cloudsBypass = true;
            params.voiceCtx.oscEngine = 11;
            params.voiceCtx.baseDestParams[static_cast<size_t>(ric::mod::Dest::RingsStructure)] = structure;
            params.voiceCtx.baseDestParams[static_cast<size_t>(ric::mod::Dest::RingsDamping)] = 0.6f;
            for (size_t i = 0; i < 3; ++i) params.voiceCtx.envs[i] = { 0.005f, 0.3f, 0.5f, 0.3f };
            midiBuf.clear();
            midiBuf.addEvent(juce::MidiMessage::noteOn(1, 48, 0.9f), 0);
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
            midiBuf.clear();
            for (int blk = 0; blk < 40; ++blk) engine.renderBlock(audioBuf, midiBuf, params, fifo);
            midiBuf.addEvent(juce::MidiMessage::noteOff(1, 48, 0.0f), 0);
            engine.renderBlock(audioBuf, midiBuf, params, fifo);
            midiBuf.clear();
            float tailRms = 0.0f;
            for (int blk = 0; blk < 375; ++blk) { // 4 s after release
                engine.renderBlock(audioBuf, midiBuf, params, fifo);
                verifyBufferFiniteAndActive(audioBuf, tailRms);
            }
            const bool ok = tailRms < 0.001f;
            std::cout << (ok ? "[PASS] " : "[FAIL] ") << "String model " << model << " structure " << structure
                      << " dies away (tail RMS " << tailRms << ")" << std::endl;
            if (!ok) return 1;
        }
    }

    // 6. Cloud pitch must follow the Pitch knob only - not Size - in every mode that transposes
    {
        auto measureHz = [](int mode, float size, float semis) {
            ric::dsp::CloudsWrapper clouds;
            clouds.prepare(48000.0);
            ric::dsp::CloudsPatch patch{};
            patch.mode = mode;
            patch.position = 0.1f;
            patch.size = size;
            patch.pitch = semis;
            patch.density = 0.5f;
            patch.texture = 0.5f;
            patch.feedback = 0.0f;
            patch.reverb = 0.0f;
            patch.stereoSpread = 0.0f;
            patch.dryWet = 1.0f;
            constexpr size_t kBlock = 24;
            constexpr int kBlocks = 48000 * 3 / 24;
            float inL[kBlock], inR[kBlock], outL[kBlock], outR[kBlock];
            double phase = 0.0;
            int crossings = 0;
            float prev = 0.0f;
            for (int b = 0; b < kBlocks; ++b) {
                for (size_t i = 0; i < kBlock; ++i) {
                    inL[i] = inR[i] = 0.5f * static_cast<float>(std::sin(phase));
                    phase += 2.0 * 3.14159265358979 * 440.0 / 48000.0;
                }
                clouds.processSubBlock(patch, inL, inR, outL, outR, kBlock);
                if (b >= kBlocks / 2) // measure over the last 1.5 s
                    for (size_t i = 0; i < kBlock; ++i) {
                        if (prev <= 0.0f && outL[i] > 0.0f) ++crossings;
                        prev = outL[i];
                    }
            }
            return static_cast<float>(crossings) / 1.5f;
        };

        struct Case { int mode; const char* name; float size; float semis; };
        const Case cases[] = {
            { 1, "pitch shifter", 0.1f, 0.0f }, { 1, "pitch shifter", 1.0f, 0.0f },
            { 1, "pitch shifter", 1.0f, 12.0f }, { 1, "pitch shifter", 0.2f, -12.0f },
            { 2, "looping delay", 0.3f, 0.0f }, { 2, "looping delay", 0.9f, 0.0f },
            { 2, "looping delay", 0.5f, 12.0f },
        };
        for (const auto& c : cases) {
            const float expected = 440.0f * std::pow(2.0f, c.semis / 12.0f);
            const float hz = measureHz(c.mode, c.size, c.semis);
            const bool ok = std::abs(hz / expected - 1.0f) < 0.04f;
            std::cout << (ok ? "[PASS] " : "[FAIL] ") << "Cloud " << c.name << " size " << c.size << " pitch " << c.semis
                      << " st: " << hz << " Hz (expected " << expected << ")" << std::endl;
            if (!ok) return 1;
        }
    }

    // Sustain pedal: a released key keeps sounding while the pedal is down and stops when it lifts
    {
        auto params = makeDefaultTestParams();
        params.voiceCtx.ringsBypass = true;
        params.voiceCtx.cloudsBypass = true;
        for (auto& e : params.voiceCtx.envs) { e.sustain = 1.0f; e.release = 0.02f; }

        auto levelAfterRelease = [&](bool pedal, bool liftPedal) {
            engine.reset();
            auto send = [&](const juce::MidiMessage& m) {
                midiBuf.clear();
                midiBuf.addEvent(m, 0);
                engine.renderBlock(audioBuf, midiBuf, params, fifo);
                midiBuf.clear();
            };
            if (pedal) send(juce::MidiMessage::controllerEvent(1, 64, 127));
            send(juce::MidiMessage::noteOn(1, 60, 0.9f));
            for (int b = 0; b < 10; ++b) engine.renderBlock(audioBuf, midiBuf, params, fifo);
            send(juce::MidiMessage::noteOff(1, 60));
            if (liftPedal) send(juce::MidiMessage::controllerEvent(1, 64, 0));
            float rms = 0.0f;
            for (int b = 0; b < 60; ++b) engine.renderBlock(audioBuf, midiBuf, params, fifo);
            verifyBufferFiniteAndActive(audioBuf, rms);
            return rms;
        };
        const float without = levelAfterRelease(false, false);
        const float held = levelAfterRelease(true, false);
        const float lifted = levelAfterRelease(true, true);
        const bool ok = held > 0.005f && without < held * 0.05f && lifted < held * 0.05f;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << "Sustain pedal: no pedal " << without << ", held " << held
                  << ", lifted " << lifted << std::endl;
        if (!ok) return 1;
    }

    // A note started while the pitch wheel is already bent begins at the bent pitch
    {
        auto params = makeDefaultTestParams();
        params.voiceCtx.ringsBypass = true;
        params.voiceCtx.cloudsBypass = true;
        auto render = [&](bool bendFirst) {
            // Fresh engine each time, so both renders start from the same random state
            auto fresh = std::make_unique<ric::dsp::SynthEngine>();
            fresh->prepare(48000.0, 512);
            midiBuf.clear();
            const auto bend = juce::MidiMessage::pitchWheel(1, 16383);
            const auto note = juce::MidiMessage::noteOn(1, 60, 0.9f);
            midiBuf.addEvent(bendFirst ? bend : note, 0);
            midiBuf.addEvent(bendFirst ? note : bend, 0);
            fresh->renderBlock(audioBuf, midiBuf, params, fifo);
            juce::AudioBuffer<float> copy;
            copy.makeCopyOf(audioBuf);
            return copy;
        };
        const auto a = render(true), b = render(false);
        float diff = 0.0f;
        for (int i = 0; i < a.getNumSamples(); ++i) diff = std::max(diff, std::abs(a.getSample(0, i) - b.getSample(0, i)));
        const bool ok = diff < 1.0e-5f;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << "Pitch bend held before note-on applies to the new note (diff " << diff << ")" << std::endl;
        if (!ok) return 1;
    }

    // Two freshly prepared instances render exactly the same audio: bounces are repeatable, and
    // nothing in the signal path reads uninitialised memory
    for (int cloudMode = 0; cloudMode < 4; ++cloudMode) {
        auto params = makeDefaultTestParams();
        params.clouds.mode = cloudMode;
        auto render = [&](int fill) {
            const auto size = sizeof(ric::dsp::SynthEngine);
            auto* memory = ::operator new(size);
            std::memset(memory, fill, size);
            auto* fresh = new (memory) ric::dsp::SynthEngine();
            fresh->prepare(48000.0, 512);
            juce::AudioBuffer<float> out(2, 512 * 40);
            for (int b = 0; b < 40; ++b) {
                midiBuf.clear();
                if (b % 10 == 0) midiBuf.addEvent(juce::MidiMessage::noteOn(1, 48 + b, 0.9f), 17);
                fresh->renderBlock(audioBuf, midiBuf, params, fifo);
                for (int c = 0; c < 2; ++c) out.copyFrom(c, b * 512, audioBuf, c, 0, 512);
            }
            fresh->~SynthEngine();
            ::operator delete(memory);
            return out;
        };
        const auto a = render(0), b = render(0xBC);
        float diff = 0.0f;
        for (int i = 0; i < a.getNumSamples(); ++i) diff = std::max(diff, std::abs(a.getSample(0, i) - b.getSample(0, i)));
        const bool ok = diff == 0.0f;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << "Repeatable render, cloud mode " << cloudMode << " (diff " << diff << ")" << std::endl;
        if (!ok) return 1;
    }

    std::cout << "=== ALL DSP VERIFICATION TESTS PASSED ===" << std::endl;
    return 0;
}
