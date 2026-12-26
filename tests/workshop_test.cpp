// Tests what the Workshop panel controls: cloud memory, tempo lock, loom pattern, morph pad, tunings, wavetables,
// separate outputs and what is saved with a project.   kings_workshop_test [folder for screenshots]
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UI/TidesPanel.h"
#include "ABCompareTest.h"
#include "UndoTest.h"
#include "DSP/Wrappers/PlaitsWrapper.h"
#include <iostream>

namespace {
constexpr double kRate = 48000.0;
constexpr int kBlock = 256;
int failures = 0;

void check(bool ok, const juce::String& what, const juce::String& detail = {}) {
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << what << (detail.isEmpty() ? "" : "  (" + detail + ")") << std::endl;
    if (!ok) ++failures;
}

struct Transport : juce::AudioPlayHead {
    double ppq = 0.0, bpm = 120.0;
    bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo p;
        p.setBpm(bpm);
        p.setIsPlaying(playing);
        p.setPpqPosition(ppq);
        p.setTimeSignature(TimeSignature{ 4, 4 });
        return p;
    }
};

struct Rig {
    KingsIntoClownsProcessor p;
    Transport transport;
    std::vector<std::pair<juce::int64, juce::MidiMessage>> midiOut;
    juce::int64 position = 0;

    Rig() {
        p.setPlayConfigDetails(2, 2, kRate, kBlock);
        p.setPlayHead(&transport);
        p.getPresetManager().loadInit();
        p.prepareToPlay(kRate, kBlock);
    }
    void set(const char* id, float v) { auto* q = p.getAPVTS().getParameter(id); jassert(q); q->setValueNotifyingHost(q->convertTo0to1(v)); }
    float get(const char* id) { return p.getAPVTS().getRawParameterValue(id)->load(); }

    juce::AudioBuffer<float> run(double seconds, std::vector<int> notes = {}, const juce::AudioBuffer<float>* input = nullptr) {
        const int channels = p.getTotalNumOutputChannels(), n = static_cast<int>(seconds * kRate) / kBlock * kBlock;
        juce::AudioBuffer<float> out(channels, n), block(std::max(2, channels), kBlock);
        for (int at = 0; at < n; at += kBlock) {
            juce::MidiBuffer midi;
            if (at == 0) for (int note : notes) midi.addEvent(juce::MidiMessage::noteOn(1, note, 0.8f), 0);
            block.clear();
            if (input != nullptr) for (int c = 0; c < 2; ++c) block.copyFrom(c, 0, *input, c, at % (input->getNumSamples() - kBlock), kBlock);
            p.processBlock(block, midi);
            for (const auto m : midi) midiOut.push_back({ position + m.samplePosition, m.getMessage() });
            for (int c = 0; c < channels; ++c) out.copyFrom(c, at, block, c, 0, kBlock);
            position += kBlock;
            if (transport.playing) transport.ppq += kBlock / kRate * transport.bpm / 60.0;
        }
        return out;
    }

    // Only the clouds, fed by the track's audio, with no reverb and no voice of their own
    void cloudsOnly(int mode) {
        set("input_source", 1.0f); set("rings_bypass", 1.0f);
        set("clouds_mode", static_cast<float>(mode)); set("clouds_reverb", 0.0f); set("clouds_dry_wet", 1.0f);
        set("clouds_feedback", 0.0f); set("clouds_spread", 0.0f); set("clouds_texture", 0.5f);
        p.getSynthEngine().getModMatrix().clearAll();
    }
};

juce::AudioBuffer<float> sine(double hz, double seconds, double rate = kRate, float level = 0.5f) {
    juce::AudioBuffer<float> b(2, static_cast<int>(seconds * rate));
    for (int i = 0; i < b.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) b.setSample(c, i, level * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * hz * i / rate)));
    return b;
}

float tone(const juce::AudioBuffer<float>& b, double hz, double from = 0.0, int channel = 0) {
    double re = 0.0, im = 0.0;
    const int a = static_cast<int>(from * kRate), n = b.getNumSamples() - a;
    for (int i = 0; i < n; ++i) {
        const double w = 1.0 - std::cos(2.0 * juce::MathConstants<double>::pi * i / n), t = 2.0 * juce::MathConstants<double>::pi * hz * i / kRate;
        re += w * b.getSample(channel, a + i) * std::cos(t);
        im += w * b.getSample(channel, a + i) * std::sin(t);
    }
    return static_cast<float>(2.0 * std::sqrt(re * re + im * im) / n);
}

// Like tone(), but over short stretches: overlapping grains have phases of their own, which cancel over a long one
float around(const juce::AudioBuffer<float>& b, double hz) {
    const int length = 4800;
    double sum = 0.0;
    int count = 0;
    for (int at = 0; at + length <= b.getNumSamples(); at += length / 2, ++count) {
        juce::AudioBuffer<float> part(1, length);
        part.copyFrom(0, 0, b, 0, at, length);
        const double level = tone(part, hz);
        sum += level * level;
    }
    return static_cast<float>(std::sqrt(sum / std::max(1, count)));
}

juce::File writeWav(const juce::AudioBuffer<float>& b, double rate, const juce::String& name) {
    const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(name + ".wav");
    file.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w(juce::WavAudioFormat().createWriterFor(new juce::FileOutputStream(file), rate, static_cast<unsigned>(b.getNumChannels()), 24, {}, 0));
    w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
    return file;
}

float rms(const juce::AudioBuffer<float>& b, double from, double to, int channel = 0) {
    const int a = static_cast<int>(from * kRate), n = static_cast<int>((to - from) * kRate);
    return b.getRMSLevel(channel, a, std::min(n, b.getNumSamples() - a));
}

void cloudMemory() {
    // A file at another sample rate, held by every mode at its own pitch
    const auto file = writeWav(sine(440.0, 6.0, 44100.0), 44100.0, "kic_tone");
    for (int mode = 0; mode < 4; ++mode) {
        Rig r;
        r.cloudsOnly(mode);
        const auto error = r.p.loadCloudSound(file);
        r.run(0.2);
        const auto out = r.run(1.5);
        const float held = around(out, 440.0);
        check(error.isEmpty() && r.get("clouds_freeze") > 0.5f && held > 0.02f && held > around(out, 554.37) * 4.0f && r.p.getCloudSoundName() == "kic_tone",
              "a dropped sound plays in cloud mode " + juce::String(mode + 1), juce::String(held, 3));
        const auto later = r.run(1.0);
        check(around(later, 440.0) > held * 0.5f, "and stays while it is frozen");
    }
    {
        // Position reaches through the whole sound: first half low, second half high
        auto two = sine(300.0, 20.0);
        const auto high = sine(900.0, 10.0);
        for (int c = 0; c < 2; ++c) two.copyFrom(c, 480000, high, c, 0, 480000);
        Rig r;
        r.cloudsOnly(0);
        r.p.loadCloudSound(writeWav(two, kRate, "kic_two"));
        r.set("clouds_position", 0.2f);
        r.run(1.5);
        const auto recent = r.run(1.0);
        r.set("clouds_position", 0.8f);
        r.run(1.5);
        const auto old = r.run(1.0);
        check(tone(recent, 900.0) > tone(recent, 300.0) * 20.0f && tone(old, 300.0) > tone(old, 900.0) * 20.0f, "Position reaches all through a 20-second sound");
        r.set("clouds_freeze", 0.0f);
        const auto silence = juce::AudioBuffer<float>([] { juce::AudioBuffer<float> b(2, 48000); b.clear(); return b; }());
        r.run(4.5, {}, &silence);
        check(r.p.getCloudSoundName().isEmpty() && r.run(0.5).getMagnitude(0, 0, 20000) < 0.001f, "unfreezing lets it go");
    }
    {
        // A longer memory: a sound from ten seconds ago is still there
        const auto input = sine(500.0, 1.0);
        juce::AudioBuffer<float> silence(2, 48000); silence.clear();
        const auto echo = [&](float memory, float position) {
            Rig r;
            r.cloudsOnly(0);
            r.set("clouds_memory", memory); r.set("clouds_position", position); r.set("clouds_size", 0.4f);
            r.run(2.0, {}, &input);
            r.run(9.0, {}, &silence);
            return tone(r.run(1.0, {}, &silence), 500.0);
        };
        const float remembered = echo(2.0f, 10.5f / 16.0f), forgotten = echo(0.0f, 0.99f);
        check(remembered > 0.02f && forgotten < 0.001f, "a 16-second memory reaches back ten seconds", juce::String(remembered, 3) + " against " + juce::String(forgotten, 5));
    }
    check(Rig().p.loadCloudSound(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("missing.wav")).isNotEmpty(), "a file that can't be read says so");
}

void grains() {
    // Snap and scatter: every grain lands on the scale
    Rig r;
    r.cloudsOnly(0);
    r.p.loadCloudSound(writeWav(sine(440.0, 5.0), kRate, "kic_a"));
    r.set("clouds_size", 1.0f); r.set("clouds_scatter", 1.0f); r.set("clouds_snap", 2.0f);
    r.run(1.0);
    const auto octaves = r.run(6.0);
    float off = 0.0f;
    for (int n = 1; n < 12; ++n) off = std::max(off, tone(octaves, 440.0 * std::exp2(n / 12.0)));
    const float up = tone(octaves, 880.0), down = tone(octaves, 220.0), same = tone(octaves, 440.0);
    check(up > off * 2.0f && down > off * 2.0f && same > off * 2.0f, "scattered grains snap to octaves", juce::String(up, 3) + " " + juce::String(same, 3) + " " + juce::String(down, 3) + ", between them " + juce::String(off, 4));
    using C = ric::dsp::CloudsWrapper;
    check(C::snapPitch(6.2f, 1) == 6.0f && C::snapPitch(6.4f, 3) == 7.0f && C::snapPitch(3.4f, 4) == 4.0f && C::snapPitch(3.4f, 5) == 3.0f && C::snapPitch(-1.0f, 6) == 0.0f - 0.0f
              && C::snapPitch(5.3f, 0) == 5.3f, "pitch snapping picks the nearest allowed note");

    // Reverse: pings that die away come back swelling up
    juce::AudioBuffer<float> decay(2, 48000);
    for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) decay.setSample(c, i, 0.8f * std::sin(0.3f * static_cast<float>(i)) * std::exp(-static_cast<float>(i % 4800) / 1200.0f));
    const auto shape = [&](float reverse) {
        Rig q;
        q.cloudsOnly(2);
        q.p.loadCloudSound(writeWav(decay, kRate, "kic_ramp"));
        q.set("clouds_size", 0.535f); q.set("clouds_position", 0.0f); q.set("clouds_texture", 0.0f); q.set("clouds_reverse", reverse);
        q.run(2.0);
        const auto out = q.run(4.0);
        int rising = 0, falling = 0;
        for (double t = 0.05; t < 3.8; t += 0.005) (rms(out, t + 0.005, t + 0.01) > rms(out, t, t + 0.005) ? rising : falling)++;
        return static_cast<float>(rising) / static_cast<float>(rising + falling);
    };
    const float forwards = shape(0.0f), backwards = shape(1.0f);
    check(forwards < 0.35f && backwards > 0.65f, "Reverse turns the sound around", juce::String(forwards, 2) + " and " + juce::String(backwards, 2));
}

void tempoLock() {
    // Clicks on every beat come back exactly on the grid
    juce::AudioBuffer<float> clicks(2, 48000 + kBlock);
    clicks.clear();
    for (int beat = 0; beat < 2; ++beat) for (int i = 0; i < 200; ++i) for (int c = 0; c < 2; ++c) clicks.setSample(c, beat * 24000 + i, 0.8f * std::sin(0.3f * static_cast<float>(i)) * (1.0f - static_cast<float>(i) / 200.0f));
    Rig r;
    r.cloudsOnly(2);
    r.set("clouds_sync", 1.0f); r.set("clouds_division", 5.0f); r.set("clouds_size", 0.1f); r.set("clouds_position", 0.3f); r.set("clouds_texture", 0.0f);
    r.transport.playing = true;
    // Whole beats of input: the loop repeats a beat, so its clicks fall on beats (120 bpm: every 24000 samples)
    juce::AudioBuffer<float> out(2, 0);
    const int n = 48000 * 8 / kBlock * kBlock;
    out.setSize(2, n);
    juce::AudioBuffer<float> block(2, kBlock);
    for (int at = 0; at < n; at += kBlock) {
        juce::MidiBuffer midi;
        for (int i = 0; i < kBlock; ++i) for (int c = 0; c < 2; ++c) block.setSample(c, i, clicks.getSample(c, (at + i + 1000) % 48000)); // 1000 samples early, so the loop's soft edge misses them
        r.p.processBlock(block, midi);
        for (int c = 0; c < 2; ++c) out.copyFrom(c, at, block, c, 0, kBlock);
        r.transport.ppq += kBlock / 24000.0;
    }
    float onGrid = 0.0f, elsewhere = 0.0f;
    for (int i = 48000 * 4; i < n; ++i) {
        const int phase = i % 24000;
        auto& slot = phase >= 23000 && phase < 23260 ? onGrid : elsewhere;
        slot = std::max(slot, std::abs(out.getSample(0, i)));
    }
    check(onGrid > 0.02f && elsewhere < onGrid * 0.05f, "a tempo-locked loop keeps the beat", juce::String(onGrid, 3) + " on it, " + juce::String(elsewhere, 4) + " off it");

    // Grains begin on the grid too, whatever the block size: with short grains, each step begins with sound after silence
    Rig g;
    g.cloudsOnly(0);
    g.set("clouds_sync", 1.0f); g.set("clouds_division", 5.0f); g.set("clouds_size", 0.2f); g.set("clouds_density", 0.5f); g.set("clouds_texture", 0.0f);
    g.p.loadCloudSound(writeWav(sine(700.0, 5.0), kRate, "kic_700"));
    g.transport.playing = true;
    g.transport.ppq = 0.0;
    const auto steps = g.run(4.0);
    float during = 0.0f, between = 0.0f;
    for (int beat = 1; beat < 7; ++beat) {
        during += rms(steps, beat * 0.5 + 0.005, beat * 0.5 + 0.03);
        between += rms(steps, beat * 0.5 + 0.2, beat * 0.5 + 0.49);
    }
    check(during > 0.1f && between < during * 0.01f, "locked grains start on the beat", juce::String(during, 3) + " against " + juce::String(between, 5));
}

void loom() {
    using L = ric::dsp::LoomPattern;
    Rig r;
    r.set("marbles_enable", 1.0f); r.set("marbles_sync", 1.0f); r.set("marbles_division", 4.0f); r.set("marbles_jitter", 0.0f);
    r.set("marbles_length", 4.0f); r.set("marbles_deja_vu", 0.0f); r.set("marbles_spread", 0.75f); r.set("loom_scale", 8.0f); r.set("loom_midi_out", 1.0f);
    auto& pattern = r.p.getSynthEngine().getLoomPattern();
    pattern.set(0, { 0.0f, L::Strum, true });
    pattern.set(1, { 4.0f / 12.0f, L::Strum, true });
    pattern.set(2, { 0.0f, L::Rest, true });
    pattern.set(3, { -5.0f / 12.0f, L::Strum, true });
    r.run(4.0);
    juce::String played;
    int balance = 0;
    double lastOn = -1.0;
    bool even = true;
    for (const auto& [at, m] : r.midiOut) {
        balance += m.isNoteOn() ? 1 : -1;
        if (!m.isNoteOn()) continue;
        played << m.getNoteNumber() << " ";
        const double step = (static_cast<double>(at) - lastOn) / 12000.0;
        if (lastOn >= 0.0) even = even && std::abs(step - std::round(step)) < 0.02;
        lastOn = static_cast<double>(at);
    }
    check(played.contains("60 64 55 60 64 55") && even, "a drawn pattern is played as drawn, and sent as MIDI", played.trim());
    r.set("marbles_enable", 0.0f);
    const auto before = r.midiOut.size();
    r.run(0.1);
    for (size_t i = before; i < r.midiOut.size(); ++i) balance += r.midiOut[i].second.isNoteOn() ? 1 : -1;
    check(balance == 0, "stopping the loom ends its notes");
    const auto clip = r.p.getLoomClip(1);
    check(clip.numNotes >= 4, "its last bar can be dragged out", juce::String(clip.numNotes) + " notes");

    r.set("loom_midi_out", 0.0f);
    r.midiOut.clear();
    r.set("marbles_enable", 1.0f);
    r.run(1.0, { 50 });
    check(r.midiOut.empty(), "with MIDI out off, nothing is sent, not even the notes played");
    pattern.keepAll(false);
    r.run(4.0);
    bool changed = false;
    for (int i = 0; i < 4; ++i) changed = changed || std::abs(pattern.get(i).value - 4.0f / 12.0f) > 0.001f;
    check(changed && !pattern.hasKeptSteps(), "freed steps go back to chance");
    // Scales
    using M = ric::dsp::MarblesWrapper;
    check(M::quantizeToScaleSemitones(4.4f / 12.0f, 12.0f, 1) == 4.0f && M::quantizeToScaleSemitones(4.4f / 12.0f, 12.0f, 2) == 5.0f - 0.0f - 0.0f
              && M::quantizeToScaleSemitones(6.1f / 12.0f, 12.0f, 8) == 6.0f && M::quantizeToScaleSemitones(0.35f, 14.0f) == 5.0f, "the loom follows its scale");
}

void morph() {
    Rig r;
    auto& pad = r.p.getMorphPad();
    r.set("osc_tune", 0.0f); r.set("rings_tune", 0.0f); r.set("rings_bypass", 1.0f); r.set("clouds_bypass", 1.0f); r.set("osc_engine", 5.0f);
    r.set("osc_harmonics", 0.0f); r.set("osc_timbre", 0.0f); r.set("osc_morph", 0.5f); r.set("sub_blend", 0.0f); r.set("strike_level", 0.0f);
    r.p.getSynthEngine().getModMatrix().clearAll();
    pad.store(0);
    r.set("osc_tune", 12.0f);
    pad.store(1);
    r.set("osc_tune", -7.0f);
    const auto pitchAt = [&](float x) {
        r.set("morph_x", x); r.set("morph_y", 0.0f);
        r.run(0.3, { 60 });
        const auto out = r.run(0.5);
        double best = 0.0; float level = 0.0f;
        for (double s = -12.0; s <= 24.0; s += 0.1) if (const float t = tone(out, 261.626 * std::exp2(s / 12.0)); t > level) { level = t; best = s; }
        return best;
    };
    r.set("morph_on", 1.0f);
    const double left = pitchAt(0.0f), middle = pitchAt(0.5f), right = pitchAt(1.0f);
    r.set("morph_on", 0.0f);
    const double off = pitchAt(1.0f);
    check(std::abs(left) < 0.15 && std::abs(middle - 6.0) < 0.15 && std::abs(right - 12.0) < 0.15 && std::abs(off + 7.0) < 0.15, "the morph pad blends between its corners",
          juce::String(left, 1) + ", " + juce::String(middle, 1) + ", " + juce::String(right, 1) + "; off " + juce::String(off, 1));
    pad.recall(1);
    check(std::abs(r.get("osc_tune") - 12.0f) < 0.02f, "a corner comes back to the dials");
    pad.clearAll();
    r.set("morph_on", 1.0f);
    check(std::abs(pitchAt(0.5f) - 12.0) < 0.15, "an empty pad changes nothing");
}

void voices() {
    // Tuning: quarter tones, for voice and body alike
    Rig r;
    r.set("rings_bypass", 1.0f); r.set("clouds_bypass", 1.0f); r.set("osc_engine", 5.0f); r.set("osc_harmonics", 0.0f); r.set("osc_timbre", 0.0f); r.set("osc_morph", 0.5f); r.set("sub_blend", 0.0f);
    r.p.getSynthEngine().getModMatrix().clearAll();
    r.p.getTuning().setScale(NoteTuning::getEqualScale(24), "Quarter tones");
    auto out = r.run(0.8, { 70 });
    const double quarter = 440.0 * std::exp2(1.0 / 24.0);
    check(tone(out, quarter, 0.2) > tone(out, 440.0 * std::exp2(1.0 / 12.0), 0.2) * 8.0f, "the voice follows a quarter-tone scale");
    r.set("rings_bypass", 0.0f); r.set("exciter_bypass", 1.0f); r.set("rings_model", 0.0f); r.set("rings_structure", 0.24f); r.set("rings_damping", 0.9f);
    r.run(3.0);
    out = r.run(1.0, { 70 });
    check(tone(out, quarter, 0.2) > tone(out, 440.0 * std::exp2(1.0 / 12.0), 0.2) * 4.0f, "and so does the body");

    // Own strings
    Rig s;
    s.set("clouds_bypass", 1.0f); s.set("exciter_bypass", 1.0f); s.set("rings_model", 4.0f); s.set("rings_damping", 0.95f); s.set("rings_brightness", 0.8f);
    s.p.getSynthEngine().getModMatrix().clearAll();
    s.set("body_own_chord", 1.0f); s.set("body_string_2", 3.0f); s.set("body_string_3", 8.0f); s.set("body_string_4", 14.0f);
    out = s.run(1.5, { 57 });
    float weakest = 1.0f;
    for (double semis : { 3.0, 8.0, 14.0 }) weakest = std::min(weakest, std::max(tone(out, 220.0 * std::exp2(semis / 12.0), 0.2), tone(out, 220.0 * std::exp2(semis / 12.0), 0.2, 1)));
    const float absent = std::max(tone(out, 220.0 * std::exp2(7.0 / 12.0), 0.2), tone(out, 220.0 * std::exp2(7.0 / 12.0), 0.2, 1));
    check(weakest > absent * 3.0f, "the strings take their own tuning", juce::String(weakest, 4) + " against " + juce::String(absent, 5));

    // Bend ranges
    Rig b;
    b.set("rings_bypass", 1.0f); b.set("clouds_bypass", 1.0f); b.set("osc_engine", 5.0f); b.set("osc_harmonics", 0.0f); b.set("osc_timbre", 0.0f); b.set("osc_morph", 0.5f); b.set("sub_blend", 0.0f);
    b.p.getSynthEngine().getModMatrix().clearAll();
    b.set("mpe_bend_range", 48.0f);
    juce::AudioBuffer<float> block(2, kBlock);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::pitchWheel(3, 8192 + 8192 * 5 / 48), 0);
    midi.addEvent(juce::MidiMessage::noteOn(3, 69, 0.8f), 1);
    block.clear();
    b.p.processBlock(block, midi);
    out = b.run(0.8);
    check(tone(out, 440.0 * std::exp2(5.0 / 12.0), 0.1) > 0.02f, "an MPE bend of 48 semitones lands where it should");
}

void wavetables() {
    // Two frames: a sine and its third harmonic
    juce::AudioBuffer<float> table(1, 4096);
    for (int i = 0; i < 2048; ++i) {
        table.setSample(0, i, 0.8f * std::sin(juce::MathConstants<float>::twoPi * static_cast<float>(i) / 2048.0f));
        table.setSample(0, 2048 + i, 0.8f * std::sin(3.0f * juce::MathConstants<float>::twoPi * static_cast<float>(i) / 2048.0f));
    }
    Rig r;
    r.set("rings_bypass", 1.0f); r.set("clouds_bypass", 1.0f); r.set("sub_blend", 0.0f); r.set("osc_timbre", 0.5f); r.set("osc_morph", 0.0f); r.set("osc_harmonics", 0.0f);
    r.p.getSynthEngine().getModMatrix().clearAll();
    const auto error = r.p.loadWavetable(writeWav(table, kRate, "kic_table"));
    const auto first = r.run(0.6, { 57 });
    r.set("osc_harmonics", 1.0f);
    r.run(0.2);
    const auto last = r.run(0.6, { 57 });
    check(error.isEmpty() && r.p.getWavetableName() == "kic_table" && tone(first, 220.0, 0.1) > tone(first, 660.0, 0.1) * 20.0f && tone(last, 660.0, 0.1) > tone(last, 220.0, 0.1) * 20.0f,
          "a wavetable loads, and Harmonics scans it");
    // A saw, played high: nothing may fold back below the note
    std::vector<float> saw(2048);
    for (int i = 0; i < 2048; ++i) saw[static_cast<size_t>(i)] = static_cast<float>(i) / 1024.0f - 1.0f;
    const auto t = ric::dsp::UserWavetable::fromSamples(saw, "saw");
    juce::AudioBuffer<float> high(2, 48000);
    const double hz = 3001.0;
    double phase = 0.0;
    for (int i = 0; i < 48000; ++i) { phase += hz / kRate; high.setSample(0, i, t->read(0.0f, static_cast<float>(phase - std::floor(phase)), static_cast<float>(hz / kRate))); }
    float alias = 0.0f;
    for (double f = 100.0; f < 2900.0; f += 1.0) if (std::fmod(f, 1.0) == 0.0) alias = std::max(alias, tone(high, f));
    check(alias < tone(high, hz) * 0.003f, "high notes don't alias", juce::String(juce::Decibels::gainToDecibels(alias / tone(high, hz)), 1) + " dB");
}

void outputs() {
    Rig r;
    auto layout = r.p.getBusesLayout();
    layout.outputBuses.getReference(1) = juce::AudioChannelSet::stereo();
    layout.outputBuses.getReference(2) = juce::AudioChannelSet::stereo();
    const bool accepted = r.p.setBusesLayout(layout);
    r.p.prepareToPlay(kRate, kBlock);
    r.set("clouds_dry_wet", 0.5f);
    const auto out = r.run(1.5, { 48, 55 });
    check(accepted && out.getNumChannels() == 6 && out.getRMSLevel(0, 0, 60000) > 0.005f && out.getRMSLevel(2, 0, 60000) > 0.005f && out.getRMSLevel(4, 0, 60000) > 0.002f,
          "the body and the clouds have outputs of their own", juce::String(out.getNumChannels()) + " channels");
}

void saving() {
    Rig r;
    r.cloudsOnly(0);
    const auto input = sine(610.0, 2.0);
    r.set("clouds_memory", 1.0f);
    r.run(8.5, {}, &input);
    r.set("clouds_freeze", 1.0f);
    r.run(0.5);
    r.p.getTuning().setScale(NoteTuning::getEqualScale(19), "19 equal steps");
    r.p.getSynthEngine().getLoomPattern().set(5, { 0.25f, ric::dsp::LoomPattern::Rest, true });
    r.p.getMorphPad().store(2);
    r.set("bend_range", 7.0f);
    juce::MemoryBlock state;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    r.p.getStateInformation(state);
    const auto t1 = juce::Time::getMillisecondCounterHiRes();
    juce::MemoryBlock again;
    r.p.getStateInformation(again);
    const auto t2 = juce::Time::getMillisecondCounterHiRes();
    check(state == again && t2 - t1 < (t1 - t0) * 0.7, "saving twice gives the same, and doesn't pack the memory twice", juce::String(t1 - t0, 1) + " ms, then " + juce::String(t2 - t1, 1) + " ms, " + juce::String(static_cast<int>(state.getSize() / 1024)) + " KB");

    Rig q;
    q.p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    juce::AudioBuffer<float> silence(2, 48000); silence.clear();
    q.run(0.3, {}, &silence);
    const float back = around(q.run(1.0, {}, &silence), 610.0);
    const auto step = q.p.getSynthEngine().getLoomPattern().get(5);
    check(back > 0.02f, "a frozen memory comes back with the project", juce::String(back, 3));
    check(q.p.getTuning().getName() == "19 equal steps" && step.kept && step.kind == ric::dsp::LoomPattern::Rest && q.p.getMorphPad().isStored(2) && !q.p.getMorphPad().isStored(0) && q.get("bend_range") == 7.0f,
          "so do tuning, pattern, morph corners and bend range");
    juce::MemoryBlock third;
    q.p.getStateInformation(third);
    Rig w;
    w.p.setStateInformation(third.getData(), static_cast<int>(third.getSize()));
    w.p.releaseResources();
    w.p.setPlayConfigDetails(2, 2, 44100.0, kBlock);
    w.p.prepareToPlay(44100.0, kBlock);
    w.run(0.3, {}, &silence);
    check(around(w.run(1.0, {}, &silence), 610.0 * kRate / 44100.0) > 0.02f, "and it survives a second save and another sample rate");

    // Changing the patch lets go of what belonged to the old one, and leaves the keyboard's setup alone
    q.p.getPresetManager().loadPreset(1);
    check(q.get("clouds_freeze") < 0.5f && !q.p.getSynthEngine().getLoomPattern().hasKeptSteps() && !q.p.getMorphPad().isAnyStored() && q.get("bend_range") == 7.0f, "another patch starts clean");

    // A project from before these parameters existed
    auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    for (const char* id : { "clouds_memory", "clouds_sync", "morph_on", "bend_range", "loom_scale" })
        if (auto* e = xml->getChildByAttribute("id", id)) xml->removeChildElement(e, true);
    for (const char* tag : { "Loom", "Morph", "CloudSound", "Wavetable" })
        if (auto* e = xml->getChildByName(tag)) xml->removeChildElement(e, true);
    xml->removeAttribute("tuning");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    r.set("clouds_sync", 1.0f); r.set("morph_on", 1.0f); r.set("loom_scale", 3.0f);
    r.p.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    check(r.get("clouds_memory") == 0.0f && r.get("clouds_sync") == 0.0f && r.get("morph_on") == 0.0f && r.get("bend_range") == 2.0f && r.get("loom_scale") == 0.0f && !r.p.getTuning().isActive(),
          "an older project opens as it was");
}

void frozenPitchShifter() {
    // The pitch shifter used to fall silent when frozen
    Rig r;
    r.cloudsOnly(1);
    r.set("clouds_position", 0.3f);
    const auto input = sine(500.0, 1.0);
    r.run(3.0, {}, &input);
    r.set("clouds_freeze", 1.0f);
    juce::AudioBuffer<float> silence(2, 48000); silence.clear();
    r.run(0.5, {}, &silence);
    const float held = around(r.run(1.0, {}, &silence), 500.0);
    check(held > 0.02f, "a frozen pitch shifter keeps sounding, at the same pitch", juce::String(held, 3));
}

void screenshots(const juce::File& folder) {
    folder.createDirectory();
    Rig r;
    r.p.getPresetManager().loadPreset(0);
    std::unique_ptr<juce::AudioProcessorEditor> editor(r.p.createEditor());
    editor->setSize(1280, 820);
    std::function<juce::TextButton*(juce::Component&)> find = [&](juce::Component& c) -> juce::TextButton* {
        if (auto* b = dynamic_cast<juce::TextButton*>(&c); b != nullptr && b->getButtonText() == "Workshop") return b;
        for (auto* child : c.getChildren()) if (auto* found = find(*child)) return found;
        return nullptr;
    };
    const auto save = [&](const juce::String& name) {
        for (int i = 0; i < 30; ++i) { r.run(0.05); juce::MessageManager::getInstance()->runDispatchLoopUntil(10); }
        const auto file = folder.getChildFile(name);
        file.deleteFile();
        juce::FileOutputStream out(file);
        juce::PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()), out);
    };
    r.p.loadCloudSound(writeWav(sine(300.0, 12.0), kRate, "Rain on tin"));
    r.set("marbles_enable", 1.0f); r.set("morph_on", 1.0f); r.set("morph_x", 0.3f); r.set("morph_y", 0.6f);
    r.p.getMorphPad().store(0); r.p.getMorphPad().store(3);
    r.p.getSynthEngine().getLoomPattern().set(2, { 0.7f, ric::dsp::LoomPattern::Strum, true });
    r.p.getSynthEngine().getLoomPattern().set(5, { -0.4f, ric::dsp::LoomPattern::Rest, true });
    r.run(0.1, { 48, 55 });
    save("sky.png");
    find(*editor)->setToggleState(true, juce::sendNotificationSync);
    find(*editor)->onClick();
    save("workshop.png");
}
void library() {
    using PM = ric::core::PresetManager;
    Rig r;
    auto& pm = r.p.getPresetManager();
    const auto name = [&] { return pm.getCurrentPreset()->name; };
    check(pm.saveUserPreset("Test Patch", "Test Shelf", "a line") && pm.listed(PM::kOwn).size() == 1 && pm.listed("Test Shelf").size() == 1
              && pm.listed(PM::kLastUsed).front() == pm.getCurrentIndex(), "a patch of your own has its shelf and is among the last used");
    pm.toggleFavourite(pm.getCurrentIndex());
    check(pm.renameCurrentUserPreset("Test Patch Two", "Other Shelf") && name() == "Test Patch Two" && pm.isFavourite(pm.getCurrentIndex())
              && pm.listed(PM::kLastUsed).front() == pm.getCurrentIndex() && pm.listed("Test Shelf").empty() && pm.listed("Other Shelf").size() == 1,
          "renamed and moved, it keeps its star");
    pm.saveUserPreset("Test Patch", "Test Shelf", "a line");
    check(!pm.renameCurrentUserPreset("Test Patch Two", "Test Shelf") && name() == "Test Patch", "it can't take another patch's name");

    const auto shelf = pm.getAllPresets()[0].category;
    const auto inside = pm.listed(shelf);
    pm.loadInit();
    pm.setGroup(shelf);
    bool within = inside.size() > 1;
    for (size_t i = 0; i <= inside.size(); ++i) { pm.stepPreset(1); within = within && pm.getCurrentIndex() == inside[i % inside.size()]; }
    pm.loadInit();
    pm.stepPreset(-1);
    within = within && pm.getCurrentIndex() == inside.back();
    for (int i = 0; i < 20; ++i) { const int was = pm.getCurrentIndex(); pm.loadRandomPreset(); within = within && pm.getCurrentIndex() != was && pm.getCurrentPreset()->category == shelf; }
    check(within, "the arrows and Random stay on the shelf", shelf);
    pm.setGroup(PM::kLastUsed);
    const auto order = pm.listed(PM::kLastUsed);
    bool same = true;
    for (size_t i = 1; i < order.size(); ++i) { pm.stepPreset(1); same = same && pm.getCurrentIndex() == order[i]; }
    check(same && pm.listed(PM::kLastUsed) == order, "stepping through the last used patches keeps their order");
    pm.setGroup(PM::kEverything);
    for (int own = 2; --own >= 0;) { pm.loadPreset(pm.listed(PM::kOwn).front()); pm.deleteCurrentUserPreset(); }
    check(pm.listed(PM::kOwn).empty() && pm.listed(PM::kFavourites).empty(), "let go, they leave nothing behind");
}
// The second output of the FM voice: a sine an octave below, with no jump in it
void subOctave() {
    ric::dsp::PlaitsWrapper w;
    w.prepare(kRate);
    ric::dsp::PlaitsPatch patch;
    patch.engine = 2;
    patch.note = 57.0f; // 220 Hz
    patch.harmonics = 0.1f; patch.timbre = 0.0f; patch.morph = 0.5f;
    juce::AudioBuffer<float> out(2, 48000);
    w.triggerStrike();
    for (int at = 0; at < out.getNumSamples(); at += 24) w.renderSubBlock(patch, true, out.getWritePointer(0, at), out.getWritePointer(1, at), 24);
    const float octaveBelow = tone(out, 110.0, 0.5, 1);
    float jump = 0.0f;
    for (int i = 24001; i < out.getNumSamples(); ++i) jump = std::max(jump, std::abs(out.getSample(1, i) - out.getSample(1, i - 1)));
    check(octaveBelow > 0.05f && octaveBelow > 10.0f * tone(out, 220.0, 0.5, 1) && jump < octaveBelow * 0.03f, "the FM voice's second output is an octave below",
          juce::String(octaveBelow, 3) + ", largest step " + juce::String(jump, 4));
}
// What velocity, the wheel, aftertouch, slide, bend, key and random do
void playing() {
    using ric::mod::Source; using ric::mod::Dest;
    const auto rms = [](const juce::AudioBuffer<float>& b, int from, int n) { return b.getRMSLevel(0, from, n); };
    const auto send = [](Rig& r, std::vector<juce::MidiMessage> messages, double seconds) {
        juce::AudioBuffer<float> block(2, kBlock), out(2, static_cast<int>(seconds * kRate) / kBlock * kBlock);
        for (int at = 0; at < out.getNumSamples(); at += kBlock) {
            juce::MidiBuffer midi;
            if (at == 0) for (const auto& m : messages) midi.addEvent(m, 0);
            block.clear();
            r.p.processBlock(block, midi);
            for (int c = 0; c < 2; ++c) out.copyFrom(c, at, block, c, 0, kBlock);
        }
        return out;
    };
    const auto moved = [&](Source s, std::vector<juce::MidiMessage> before, std::vector<juce::MidiMessage> after, float amount) {
        Rig r;
        r.p.getSynthEngine().getModMatrix().clearAll();
        r.p.getSynthEngine().getModMatrix().assignOrUpdateConnection(s, Dest::OscMorph, amount);
        r.set("osc_morph", 0.5f);
        const auto value = [&r] {
            ric::core::VisualSnapshot snap;
            r.p.getVisualFifo().popLatest(snap);
            return snap.modulatedNormalized[static_cast<size_t>(Dest::OscMorph)];
        };
        send(r, before, 0.3);
        const float a = value();
        send(r, after, 0.3);
        return value() - a;
    };
    using M = juce::MidiMessage;
    const auto on = M::noteOn(1, 60, 0.4f);
    const auto near = [](float v, float want) { return std::abs(v - want) < 0.02f; };
    check(near(moved(Source::Velocity, { on }, { M::noteOff(1, 60), M::noteOn(1, 60, 1.0f) }, 0.4f), 0.24f), "velocity moves what it is sent to");
    check(near(moved(Source::Wheel, { on }, { M::controllerEvent(1, 1, 127) }, 0.4f), 0.4f), "so does the mod wheel");
    check(near(moved(Source::Pressure, { on }, { M::channelPressureChange(1, 127) }, 0.4f), 0.4f), "and aftertouch");
    check(near(moved(Source::Pressure, { on }, { M::aftertouchChange(1, 60, 127) }, 0.4f), 0.4f), "and the aftertouch of a single key");
    check(near(moved(Source::Slide, { on }, { M::controllerEvent(1, 74, 127) }, 0.4f), 0.4f), "and slide");
    check(near(moved(Source::Bend, { on }, { M::pitchWheel(1, 0) }, 0.4f), -0.4f), "and the pitch wheel, both ways");
    check(near(moved(Source::Key, { on }, { M::noteOff(1, 60), M::noteOn(1, 78, 0.4f) }, 0.4f), 0.2f), "and the key played");
    check(near(moved(Source::Wheel, { on }, { M::controllerEvent(1, 74, 127) }, 0.4f), 0.0f), "the wheel and slide are separate");

    // Loudness: soft notes softer, full ones untouched
    const auto loud = [&](float velocity, float depth) {
        Rig r;
        auto& m = r.p.getSynthEngine().getModMatrix();
        m.clearAll();
        r.set("velocity_to_strike", 0.0f); r.set("clouds_bypass", 1.0f);
        m.assignOrUpdateConnection(Source::Velocity, Dest::Level, depth);
        return rms(send(r, { M::noteOn(1, 60, velocity) }, 0.5), 4800, 19200);
    };
    const float full = loud(1.0f, 0.0f), soft = loud(0.25f, 0.0f), softer = loud(0.25f, 0.8f), same = loud(1.0f, 0.8f);
    check(std::abs(soft / full - 1.0f) < 0.02f && std::abs(same / full - 1.0f) < 0.02f && std::abs(softer / full - 0.4f) < 0.04f, "velocity can set the loudness",
          juce::String(softer / full, 2) + " at a quarter velocity");

    // A project from before, when the controllers were wired in and could not be seen
    {
        Rig r;
        auto& m = r.p.getSynthEngine().getModMatrix();
        m.assignOrUpdateConnection(Source::LFO1, Dest::OscMorph, 0.2f);
        juce::MemoryBlock data;
        r.p.getStateInformation(data);
        auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(), static_cast<int>(data.getSize()));
        auto* saved = xml->getChildByName("ModMatrix");
        saved->removeAttribute("playing");
        for (int i = saved->getNumChildElements(); --i >= 0;)
            if (auto* s = saved->getChildElement(i); s->getIntAttribute("src") >= 7) saved->removeChildElement(s, true);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        m.clearAll();
        r.p.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        check(m.getConnectionAmount(Source::Pressure, Dest::RingsBrightness) == 0.35f && m.getConnectionAmount(Source::Wheel, Dest::OscTimbre) == 0.35f
                  && m.getConnectionAmount(Source::Slide, Dest::OscTimbre) == 0.35f && m.getConnectionAmount(Source::LFO1, Dest::OscMorph) == 0.2f,
              "older projects keep what their controllers did");
        m.clearConnectionsForSource(Source::Pressure);
        r.p.getStateInformation(data);
        r.p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        check(m.getConnectionAmount(Source::Pressure, Dest::RingsBrightness) == 0.0f && m.getConnectionAmount(Source::Wheel, Dest::OscTimbre) == 0.35f, "a controller set to do nothing stays so");
    }
}

// Choosing a destination by clicking it: once, and never by accident
template <typename T> void collect(juce::Component& c, std::vector<T*>& out) {
    if (auto* t = dynamic_cast<T*>(&c)) out.push_back(t);
    for (auto* child : c.getChildren()) collect(*child, out);
}
void picking() {
    using ric::mod::Source; using ric::mod::Dest;
    Rig r;
    auto& m = r.p.getSynthEngine().getModMatrix();
    m.clearAll();
    std::unique_ptr<juce::AudioProcessorEditor> editor(r.p.createEditor());
    std::vector<ric::ui::PoeticKnob*> knobs; collect(*editor, knobs);
    std::vector<ric::ui::TidesPanel*> panels; collect(*editor, panels);
    const auto knob = [&](const char* id) { for (auto* k : knobs) if (k->getParamId() == id) return k; return static_cast<ric::ui::PoeticKnob*>(nullptr); };
    const auto drag = [](juce::Slider& s) {
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&](float y, bool moved) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), { 20.0f, y }, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    &s, &s, now, { 20.0f, 40.0f }, now, 1, moved);
        };
        s.mouseDown(event(40.0f, false)); s.mouseDrag(event(10.0f, true)); s.mouseUp(event(10.0f, true));
    };
    const auto routes = [&] { int n = 0; for (const auto& s : m.getSlots()) n += s.enabled ? 1 : 0; return n; };
    auto& panel = *panels.front();
    panel.select(static_cast<int>(Source::Velocity));
    const float before = r.get("osc_timbre");
    panel.onPick(Source::Velocity);
    drag(knob("osc_timbre")->getSlider());
    check(routes() == 1 && std::abs(m.getConnectionAmount(Source::Velocity, Dest::OscTimbre) - 0.3f) < 0.001f && r.get("osc_timbre") == before,
          "a picked dial is connected, not turned");
    drag(knob("osc_timbre")->getSlider());
    drag(knob("rings_damping")->getSlider());
    check(routes() == 1 && r.get("osc_timbre") != before, "from then on dials turn as usual and connect nothing");
    panel.onPick(Source::LFO1);
    panel.select(static_cast<int>(Source::LFO2));
    drag(knob("osc_morph")->getSlider());
    check(routes() == 1, "choosing another source stops the picking");
    panel.select(static_cast<int>(Source::LFO3));
    check(panel.makeAddMenu().getNumItems() == static_cast<int>(Dest::Count) + 3, "the menu lists every destination", juce::String(panel.makeAddMenu().getNumItems()));
}
void compare() { check(testABCompare<KingsIntoClownsProcessor>() == 0, "A and B are two separate versions of the sound"); }
void undo() { check(testUndoStraightAfterChange<KingsIntoClownsProcessor>() == 0, "undo takes back the change just made"); }
} // namespace

int main(int argc, char** argv) {
    const juce::ScopedJuceInitialiser_GUI init;
    const std::vector<std::pair<const char*, void (*)()>> all {
        { "memory", cloudMemory }, { "grains", grains }, { "tempo", tempoLock }, { "loom", loom }, { "morph", morph }, { "voices", voices },
        { "wavetables", wavetables }, { "outputs", outputs }, { "saving", saving }, { "frozen", frozenPitchShifter }, { "library", library }, { "octave", subOctave }, { "playing", playing }, { "picking", picking }, { "compare", compare }, { "undo", undo }
    };
    const juce::String only(argc > 1 ? argv[1] : "");
    if (only == "--screenshots" && argc > 2) { screenshots(juce::File(argv[2])); return 0; }
    for (const auto& [name, test] : all) if (only.isEmpty() || only == name) test();
    std::cout << (failures == 0 ? "ALL WORKSHOP TESTS PASSED" : "SOME WORKSHOP TESTS FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
