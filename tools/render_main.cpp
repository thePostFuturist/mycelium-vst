/*
    mycelium_render: the plug-in's processor, driven offline.

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 3 of the License, or
    (at your option) any later version.

    Usage:
      mycelium_render <job.json>    render a job, print a JSON summary
      mycelium_render --units       print every unit the plug-in registers

    A job: {"state": <path to a VST3 component state: JUCE's VC2! XML>,
            "out": <wav path>, "rate": 48000, "block": 512, "frames": N,
            "transport_from": 0, "bpm": 120, "order": "state-first",
            "notes": [{"at": sample, "key": 60, "vel": 100, "off": sample}],
            "params": [{"at": sample, "index": n, "value": 0..1}],
            "input": <wav path, optional>, "sidechain": <wav path, optional>}
    Samples are on the song's timeline. The plug-in's latency is taken off,
    so sample n of the wav is sample n of the song.
*/

#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace {

class OfflinePlayHead : public juce::AudioPlayHead {
  public:
    juce::int64 time = 0;
    double bpm = 120.0, rate = 48000.0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo info;
        info.setTimeInSamples(time);
        info.setTimeInSeconds(time / rate);
        info.setBpm(bpm);
        info.setPpqPosition(time / rate * bpm / 60.0);
        info.setIsPlaying(playing);
        info.setTimeSignature(TimeSignature{4, 4});
        return info;
    }
};

struct Ev {
    juce::int64 at;
    int kind; // 0 note-off, 1 note-on, 2 param
    int a;
    float b;
};

int units() {
    PluginColliderAudioProcessor proc;
    proc.enableAllBuses();
    proc.setRateAndBufferSizeDetails(48000, 512);
    proc.prepareToPlay(48000, 512);
    auto names = proc.superCollider.getRegistredUnits();
    names.sort(false);
    for (auto &n : names)
        std::printf("%s\n", n.toRawUTF8());
    proc.releaseResources();
    return 0;
}

int render(const juce::File &jobFile) {
    juce::var job = juce::JSON::parse(jobFile);
    if (!job.isObject()) {
        std::fprintf(stderr, "not a JSON job: %s\n", jobFile.getFullPathName().toRawUTF8());
        return 2;
    }
    const double rate = job.getProperty("rate", 48000.0);
    const int block = job.getProperty("block", 512);
    const juce::int64 frames = (juce::int64) (double) job.getProperty("frames", rate * 4);
    const juce::int64 from = (juce::int64) (double) job.getProperty("transport_from", 0.0);
    const bool stateFirst = job.getProperty("order", "state-first").toString() == "state-first";

    juce::MemoryBlock state;
    juce::File(job.getProperty("state", "").toString()).loadFileAsData(state);
    if (state.getSize() == 0) {
        std::fprintf(stderr, "no state\n");
        return 2;
    }

    std::vector<Ev> evs;
    if (auto *notes = job.getProperty("notes", juce::var()).getArray())
        for (auto &n : *notes) {
            evs.push_back({(juce::int64) (double) n["at"], 1, (int) n["key"], (float) (double) n["vel"]});
            evs.push_back({(juce::int64) (double) n["off"], 0, (int) n["key"], 0.0f});
        }
    if (auto *params = job.getProperty("params", juce::var()).getArray())
        for (auto &p : *params)
            evs.push_back({(juce::int64) (double) p["at"], 2, (int) p["index"], (float) (double) p["value"]});
    std::stable_sort(evs.begin(), evs.end(), [](const Ev &x, const Ev &y) {
        return x.at != y.at ? x.at < y.at : x.kind < y.kind;
    });

    std::unique_ptr<juce::AudioFormatReader> input, side;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    if (job.hasProperty("input"))
        input.reset(formats.createReaderFor(juce::File(job["input"].toString())));
    if (job.hasProperty("sidechain"))
        side.reset(formats.createReaderFor(juce::File(job["sidechain"].toString())));

    PluginColliderAudioProcessor proc;
    OfflinePlayHead head;
    head.rate = rate;
    head.bpm = job.getProperty("bpm", 120.0);
    proc.setPlayHead(&head);
    proc.enableAllBuses();
    proc.setRateAndBufferSizeDetails(rate, block);
    if (stateFirst)
        proc.setStateInformation(state.getData(), (int) state.getSize());
    proc.prepareToPlay(rate, block);
    if (!stateFirst)
        proc.setStateInformation(state.getData(), (int) state.getSize());

    const int latency = proc.getLatencySamples();
    const juce::int64 total = frames + latency;
    juce::AudioBuffer<float> out(2, (int) frames);
    out.clear();
    const int channels = std::max(proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels());
    juce::AudioBuffer<float> buf(channels, block);
    juce::AudioBuffer<float> tmp(2, block);
    auto &params = proc.getParameters();
    size_t next = 0;
    for (juce::int64 t = 0; t < total; t += block) {
        const int n = (int) std::min<juce::int64>(block, total - t);
        buf.setSize(buf.getNumChannels(), n, false, false, true);
        buf.clear();
        for (auto [reader, busIndex] : { std::pair{input.get(), 0}, std::pair{side.get(), 1} }) {
            if (reader == nullptr || t >= reader->lengthInSamples)
                continue;
            tmp.setSize(2, n, false, false, true);
            reader->read(&tmp, 0, n, t, true, true);
            auto busBuf = proc.getBusBuffer(buf, true, busIndex);
            for (int c = 0; c < std::min(2, busBuf.getNumChannels()); c++)
                busBuf.copyFrom(c, 0, tmp, c, 0, n);
        }
        juce::MidiBuffer midi;
        for (; next < evs.size() && evs[next].at < t + n; ++next) {
            const Ev &e = evs[next];
            const int pos = (int) std::max<juce::int64>(0, e.at - t);
            if (e.kind == 2) {
                if (e.a >= 0 && e.a < params.size())
                    params[e.a]->setValueNotifyingHost(e.b);
            } else if (e.kind == 1) {
                midi.addEvent(juce::MidiMessage::noteOn(1, e.a, (juce::uint8) e.b), pos);
            } else {
                midi.addEvent(juce::MidiMessage::noteOff(1, e.a), pos);
            }
        }
        head.time = from + t;
        proc.processBlock(buf, midi);
        auto main = proc.getBusBuffer(buf, false, 0);
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) {
                const juce::int64 at = t + i - latency;
                if (at >= 0 && at < frames)
                    out.setSample(c, (int) at, main.getSample(c, i));
            }
    }
    proc.releaseResources();

    juce::File outFile(job.getProperty("out", "out.wav").toString());
    outFile.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(
        new juce::FileOutputStream(outFile), rate, 2, 32, {}, 0));
    if (writer == nullptr) {
        std::fprintf(stderr, "cannot write %s\n", outFile.getFullPathName().toRawUTF8());
        return 2;
    }
    writer->writeFromAudioSampleBuffer(out, 0, out.getNumSamples());
    writer.reset();

    float peak = 0.0f;
    for (int c = 0; c < 2; c++)
        peak = std::max(peak, out.getMagnitude(c, 0, out.getNumSamples()));
    std::printf("{\"frames\": %lld, \"latency\": %d, \"peak\": %.9g, \"non_finite\": %d, \"muted\": %s}\n",
                (long long) frames, latency, peak, proc.nonFinite.load(),
                proc.watchdogTripped.load() ? "true" : "false");
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    juce::ScopedJuceInitialiser_GUI init;
    if (argc == 2 && juce::String(argv[1]) == "--units")
        return units();
    if (argc != 2) {
        std::fprintf(stderr, "usage: mycelium_render <job.json> | --units\n");
        return 2;
    }
    return render(juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]));
}
