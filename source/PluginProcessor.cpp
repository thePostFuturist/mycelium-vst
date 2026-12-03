/*
    PluginCollider Copyright (c) 2025-2026 Pascal Gauthier.

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */


#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "ui/PluginEditor.h"
#include "ui/FacadeEditor.h"
#include "NodeContainer.h"
#include "UDPPort.h"

//==============================================================================
PluginColliderAudioProcessor::PluginColliderAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor(
          BusesProperties()
              .withInput("Input", juce::AudioChannelSet::stereo(), true)
              .withInput("Sidechain", juce::AudioChannelSet::stereo(), true)
              .withOutput("Output", juce::AudioChannelSet::stereo(), true)
              .withOutput("Out-3-4", juce::AudioChannelSet::stereo(), false)
              .withOutput("Out-5-6", juce::AudioChannelSet::stereo(), false)
              .withOutput("Out-7-8", juce::AudioChannelSet::stereo(), false)), superCollider(logger), synthDefWatcher(*this)
#endif
{
    // Unity by default, and stored in the state (root `gain`), so a set
    // opens at the level it was saved at.
    addParameter(gain = new juce::AudioParameterFloat("gain", // parameterID
                                                      "Gain", // parameter name
                                                      0.0f,   // minimum value
                                                      2.0f,   // maximum value
                                                      1.0f)); // default value
    juce::Logger::setCurrentLogger(&logger);

    for(int i=0;i<NUMBER_OF_CONTROL_BUSES;i++) {
        addParameter(controlBus[i] = new ControlBusParameter(i)); // default value
        controlBus[i]->addListener(this);
    }

    juce::PropertiesFile::Options options;
    options.applicationName = "Mycelium";
    options.osxLibrarySubFolder = "Application Support";
    options.folderName = "Mycelium";
    options.filenameSuffix = "settings";
    appProp.setStorageParameters(options);

    udpPort.handleMessage = [this] (char *msg, int size, OSC_Packet *packet) {
        return superCollider.unrollOSCPacket(size, msg, packet);
    };

    pluginState = juce::ValueTree(IDs::root);
    resetPluginState();
    // Nothing listens on the network unless asked (the editor's server panel):
    // a port per instance means a firewall prompt in the host on every load.
    setLatencySamples(SC_BLOCK);
    trace = juce::SystemStats::getEnvironmentVariable("MYCELIUM_VST_TRACE", "").isNotEmpty();
    gNoteTrace = trace;
}

PluginColliderAudioProcessor::~PluginColliderAudioProcessor() {
    synthDefWatcher.stop();
    logger.scprintf("Mycelium bye\n");
    superCollider.quit();
    juce::Logger::setCurrentLogger(nullptr);
}

bool PluginColliderAudioProcessor::bindUdpPort() {
    if ( pluginState.hasProperty(IDs::udpport)) {
        int targetPort = pluginState.getProperty(IDs::udpport);
        if ( udpPort.connectToPort(targetPort) ) {
            logger.scprintf("Server listening to port %d\n", targetPort);
            return true;
        }
        logger.scprintf("Unable to bind to registered port %d, seeking random available port\n", targetPort);
    }

    if ( ! udpPort.connectToNextFreePort(8898) ) {
        logger.scprintf("Unable to find free UDP port\n");
        return false;
    }

    int newPort = udpPort.getListenPort();
    logger.scprintf("Server listening to port %d\n", newPort);
    pluginState.setProperty(IDs::udpport, newPort, nullptr);
    return true;
}

bool PluginColliderAudioProcessor::setUdpPort(juce::String value) {
    int udpPortCheck = atoi(value.toRawUTF8());

    if ( udpPortCheck < 1024 || udpPortCheck > 65535 ) {
        logger.scprintf("Invalid udp port specified: %s\n", value.toRawUTF8());
        return false;
    }

    pluginState.setProperty(IDs::udpport, udpPortCheck, nullptr);
    return bindUdpPort();
}

//==============================================================================
void PluginColliderAudioProcessor::prepareToPlay(double sampleRate,
                                                 int samplesPerBlock) {
    // Use this method as the place to do any pre-playback
    // initialisation that you need..

    // juce::File synthdefs =
    // juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Application
    // Support/SuperCollider/synthdefs");

    command.reset();
    superCollider.setup(sampleRate, samplesPerBlock, SC_NUM_INPUTS, SC_NUM_OUTPUTS, pluginState.getChildWithName(IDs::srvRoot));

    if ( ! superCollider.isRunning() )
        return;

    {
        juce::ValueTree srvRoot = pluginState.getChildWithName(IDs::srvRoot);
        if (static_cast<bool>(srvRoot.getProperty(IDs::srvAutoReloadSynthDefs, false))) {
            juce::String synthDefPath = srvRoot.getProperty(IDs::srvSynthDefPath).toString();
            synthDefWatcher.start(synthDefPath);
        }
    }

    try {
        if ( container != nullptr ) {
            container->rt_free(superCollider);
            container.reset();
        }
        rt_loadSynthDef(pluginState.getChildWithName(IDs::rootnode));
        rt_loadBuffers(pluginState.getChildWithName(IDs::buffers));
        container = std::make_unique<NodeContainer>(pluginState.getChildWithName(IDs::rootnode));
        const juce::ScopedLock lock(superCollider.worldLock);
        rt_applyControlBuses();
        container->rt_allocate(superCollider);
    } catch (std::exception &e) {
        logger.scprintf("!!! Catching exception on dsp thread: %s\n", e.what());
    }
    fill = 0;
    pendingCount = 0;
    wasPlaying = false;
    for (auto &ch : inAccum) std::fill(std::begin(ch), std::end(ch), 0.0f);
    for (auto &ch : outAccum) std::fill(std::begin(ch), std::end(ch), 0.0f);
    overBudget = 0;
    watchdogTripped = false;
    setLatencySamples(SC_BLOCK);
    loadMeasurer.reset(sampleRate, samplesPerBlock);
    lastProcRun = juce::Time::getMillisecondCounterHiRes();
    lastProcThreshold = ((float)sampleRate) / samplesPerBlock;
}

void PluginColliderAudioProcessor::releaseResources() {
    synthDefWatcher.stop();
    if ( container != nullptr ) {
        container->rt_free(superCollider);
        container.reset();
    }
    loadMeasurer.reset();
}

void PluginColliderAudioProcessor::reloadNodeContainer() {
    scprintf("Rebuilding node tree\n");
    std::unique_ptr<NodeContainer> newContainer = std::make_unique<NodeContainer>(pluginState.getChildWithName(IDs::rootnode));
    execSyncWorld([this, &newContainer]() {
        jassert(container);
        if ( container != nullptr )
            container->rt_free(superCollider);
        std::swap(container, newContainer);
        rt_applyControlBuses();
        container->rt_allocate(superCollider);
    });
    // since we swap the container, the unique_ptr will automatically free the old one
}

bool PluginColliderAudioProcessor::isAudioProcSuspended() {
    return juce::Time::getMillisecondCounterHiRes() - lastProcRun > lastProcThreshold;
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool PluginColliderAudioProcessor::isBusesLayoutSupported(
    const BusesLayout &layouts) const {
    // FIX THIS, (see how it works with auval)
    return true;
}
#endif

void PluginColliderAudioProcessor::rt_applyControlBuses(bool changedOnly) {
    // get() is already in the bus's own range (AudioParameterFloat converts
    // the host's 0..1 through getNormalisableRange(), which is the bus's).
    // Passing it through the range again clamped it to the top: a bus resting
    // at 0 of 168..1010 read 1010, and Live sends no change for a value that
    // does not change, so nothing put it right.
    for (int i = 0; i < NUMBER_OF_CONTROL_BUSES; i++) {
        const float v = controlBus[i]->get();
        if (changedOnly && v == appliedBus[i])
            continue;
        appliedBus[i] = v;
        superCollider.rt_setControlBusValue(i, v);
    }
}

void PluginColliderAudioProcessor::rt_runPendingBlock() {
    // The block's events in order, note-offs before note-ons at one sample (a
    // key re-struck where it ended), each at its offset, as the render's
    // scheduler performs a timestamped bundle before the block runs.
    std::stable_sort(pending, pending + pendingCount, [](const PendingEvent &a, const PendingEvent &b) {
        if (a.offset != b.offset)
            return a.offset < b.offset;
        return a.isOff() && !b.isOff();
    });
    if (container != nullptr && !watchdogTripped) {
        for (int i = 0; i < pendingCount; i++) {
            if (trace)
                logger.scprintf("[%p] midi %02x %d %d at %d\n", (void *) this, pending[i].data[0],
                                pending[i].data[1], pending[i].data[2], pending[i].offset);
            superCollider.rt_setSampleOffset(pending[i].offset);
            container->rt_processMidiMessage(superCollider,
                juce::MidiMessage(pending[i].data, pending[i].size));
            if (i + 1 == pendingCount || pending[i + 1].offset != pending[i].offset)
                container->rt_endOfInstant(superCollider);
        }
        superCollider.rt_setSampleOffset(0);
    }
    pendingCount = 0;

    const float *in[MAX_CHANNELS];
    float *out[MAX_CHANNELS];
    for (int k = 0; k < MAX_CHANNELS; k++) {
        in[k] = inAccum[k];
        out[k] = outAccum[k];
    }
    superCollider.rt_runBlock(in, SC_NUM_INPUTS, out, SC_NUM_OUTPUTS);
}

void PluginColliderAudioProcessor::processBlock(
    juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const auto started = juce::Time::getHighResolutionTicks();

    // Which channel of the host's buffer feeds or takes each scsynth bus: the
    // main input on 8-9 and the sidechain on 10-11, the outputs' pairs on 0-7,
    // whichever of them the host has enabled (-1: none).
    int inChannel[SC_NUM_INPUTS], outChannel[SC_NUM_OUTPUTS];
    for (int k = 0; k < SC_NUM_INPUTS; k++) {
        auto *bus = getBus(true, k / 2);
        inChannel[k] = bus != nullptr && bus->isEnabled() && k % 2 < bus->getNumberOfChannels()
            ? bus->getChannelIndexInProcessBlockBuffer(k % 2) : -1;
    }
    for (int k = 0; k < SC_NUM_OUTPUTS; k++) {
        auto *bus = getBus(false, k / 2);
        outChannel[k] = bus != nullptr && bus->isEnabled() && k % 2 < bus->getNumberOfChannels()
            ? bus->getChannelIndexInProcessBlockBuffer(k % 2) : -1;
    }

    lastProcRun = juce::Time::getMillisecondCounterHiRes();
    juce::AudioProcessLoadMeasurer::ScopedTimer timer(loadMeasurer, numSamples);

    midiKeyboardState.processNextMidiBuffer(midiMessages, 0, numSamples, true);

    const juce::ScopedLock lock(superCollider.worldLock);

    if (auto* playHead = getPlayHead()) {
        auto pos = playHead->getPosition();
        if (pos.hasValue()) {
            if (auto bpm = pos->getBpm())
                superCollider.rt_setControlBusValue(HOST_TEMPO_BUS_BASE + 0, static_cast<float>(*bpm));
            if (auto ppq = pos->getPpqPosition())
                superCollider.rt_setControlBusValue(HOST_TEMPO_BUS_BASE + 1, static_cast<float>(*ppq));
            superCollider.rt_setControlBusValue(HOST_TEMPO_BUS_BASE + 2, pos->getIsPlaying() ? 1.0f : 0.0f);
            if (auto timeSig = pos->getTimeSignature())
                superCollider.rt_setControlBusValue(HOST_TEMPO_BUS_BASE + 3, static_cast<float>(timeSig->numerator));
            // When the transport starts, put the block grid where the
            // render's is: a block starts on every 64th sample of the song.
            bool playing = pos->getIsPlaying();
            if (playing && !wasPlaying) {
                if (auto t = pos->getTimeInSamples())
                    fill = (int) (((*t % SC_BLOCK) + SC_BLOCK) % SC_BLOCK);
            }
            wasPlaying = playing;
        }
    }

    try {
        command.call(*this);
        // Every bus whose parameter moved since the last block, however it
        // moved: the host's automation, a knob, or a change that arrived
        // while the host was not processing.
        if (container != nullptr)
            rt_applyControlBuses(true);

        auto event = midiMessages.cbegin();
        const auto events = midiMessages.cend();
        int pos = 0;
        while (pos < numSamples) {
            const int seg = juce::jmin(numSamples - pos, SC_BLOCK - fill);
            // Every input is read before any output is written: the host's
            // buffer is the same memory for both.
            for (int k = 0; k < SC_NUM_INPUTS; k++) {
                if (inChannel[k] >= 0 && inChannel[k] < buffer.getNumChannels())
                    memcpy(inAccum[k] + fill, buffer.getReadPointer(inChannel[k]) + pos, seg * sizeof(float));
                else
                    memset(inAccum[k] + fill, 0, seg * sizeof(float));
            }
            for (; event != events && (*event).samplePosition < pos + seg; ++event) {
                const auto meta = *event;
                if (pendingCount < MAX_PENDING && meta.numBytes <= 3) {
                    PendingEvent &e = pending[pendingCount++];
                    memcpy(e.data, meta.data, meta.numBytes);
                    e.size = meta.numBytes;
                    e.offset = fill + juce::jmax(0, meta.samplePosition - pos);
                }
            }
            for (int k = 0; k < buffer.getNumChannels(); k++)
                buffer.clear(k, pos, seg);
            for (int k = 0; k < SC_NUM_OUTPUTS; k++) {
                if (outChannel[k] >= 0 && outChannel[k] < buffer.getNumChannels())
                    memcpy(buffer.getWritePointer(outChannel[k]) + pos, outAccum[k] + fill, seg * sizeof(float));
            }
            fill += seg;
            pos += seg;
            if (fill == SC_BLOCK) {
                rt_runPendingBlock();
                fill = 0;
            }
        }
    } catch (std::exception &e) {
        logger.scprintf("!!! Catching exception on dsp thread: %s\n", e.what());
    }
    buffer.applyGain(*gain);
    rt_guardOutput(buffer);
    if (trace) {
        tracePeak = juce::jmax(tracePeak, buffer.getMagnitude(0, numSamples));
        traceSamples += numSamples;
        if (traceSamples >= getSampleRate()) {
            logger.scprintf("[%p] peak %.6f, %d nodes, gain %.3f, %s\n", (void *) this, tracePeak,
                            superCollider.world != nullptr ? (int) superCollider.world->mNumGraphs : -1,
                            gain->get(), container == nullptr ? "no container" : "running");
            tracePeak = 0.0f;
            traceSamples = 0;
        }
    }

    // The CPU watchdog: a model-written graph that cannot keep up for a
    // second or so is muted, not left to stall the host's audio thread.
    const double elapsed = juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - started);
    const double budget = numSamples / juce::jmax(1.0, getSampleRate());
    overBudget = elapsed > WATCHDOG_RATIO * budget ? overBudget + 1 : 0;
    if (!watchdogTripped && overBudget >= WATCHDOG_BLOCKS && container != nullptr) {
        watchdogTripped = true;
        container->rt_panic(superCollider);
        container->rt_free(superCollider);
        logger.scprintf("!!! Muted: the graph used %.1fx real time for %d buffers\n", elapsed / budget, overBudget);
    }
}

void PluginColliderAudioProcessor::rt_guardOutput(juce::AudioBuffer<float> &buffer) {
    // A NaN or an infinity becomes silence, and nothing leaves louder than
    // OUTPUT_CEILING (+12 dBFS): the last stop before someone's speakers.
    for (int k = 0; k < buffer.getNumChannels(); k++) {
        float *x = buffer.getWritePointer(k);
        for (int i = 0; i < buffer.getNumSamples(); i++) {
            float v = x[i];
            if (!std::isfinite(v)) {
                x[i] = 0.0f;
                nonFinite++;
            } else if (v > OUTPUT_CEILING) {
                x[i] = OUTPUT_CEILING;
            } else if (v < -OUTPUT_CEILING) {
                x[i] = -OUTPUT_CEILING;
            }
        }
    }
}

void PluginColliderAudioProcessor::processBlockBypassed(juce::AudioBuffer<float> &audio_buffer,
    juce::MidiBuffer &midi_message_metadatas) {
    AudioProcessor::processBlockBypassed(audio_buffer, midi_message_metadatas);
}

//==============================================================================
bool PluginColliderAudioProcessor::hasEditor() const {
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor *PluginColliderAudioProcessor::createEditor() {
    return new FacadeEditor(*this);  // PluginColliderAudioProcessorEditor: the old PluginCollider UI
}

void PluginColliderAudioProcessor::parameterValueChanged(int parameterIndex, float newValue) {
    // The bus itself is written on the audio thread, at the top of the next
    // block (processBlock), from the parameter's value.
    if (trace)
        logger.scprintf("[%p] param %d = %g\n", (void *) this, parameterIndex, (double) newValue);
}


bool PluginColliderAudioProcessor::execSyncWorld(std::function<void()> func) {
    const juce::ScopedLock lock(superCollider.worldLock);
    if ( ! superCollider.isRunning() )
        return false;

    try {
        func();
    } catch (std::exception &e) {
        logger.scprintf("!!! Catching exception on world thread: %s\n", e.what());
    }
    return true;
}

void PluginColliderAudioProcessor::rebootServer() {
    superCollider.reboot();
}

void PluginColliderAudioProcessor::setControlBusValue(int busIdx, float value) const {
    if ( busIdx < 0 || busIdx >= NUMBER_OF_CONTROL_BUSES )
        return;

    ControlBusParameter *bus = controlBus[busIdx];
    bus->beginChangeGesture();
    bus->setValueNotifyingHost(bus->getNormalisableRange().convertTo0to1(value));
    bus->endChangeGesture();
}

bool PluginColliderAudioProcessor::replaceSynthDef(juce::MemoryBlock &block, juce::ValueTree &target,
                                                   const SpecList &specs) {
    try {
        SynthDef synthDef(block);
        bool synthDefLoaded = true;

        execSyncWorld([this, &block, &synthDefLoaded]() {
            synthDefLoaded = superCollider.rt_loadSynthDef(&block);
        });

        if ( ! synthDefLoaded ) {
            return false;
        }
        target.setProperty(IDs::synthName, synthDef.getName(), nullptr);

        target.removeChild(target.getChildWithName(IDs::parameters), nullptr);
        juce::ValueTree parameters = juce::ValueTree(IDs::parameters);
        for(int i=0;i<synthDef.getParameters().size();i++) {
            juce::ValueTree parameter = juce::ValueTree(IDs::parameter);
            parameter.setProperty(IDs::pName, synthDef.getParameters()[i], nullptr);
            parameter.setProperty(IDs::pIdx, i, nullptr);
            parameter.setProperty(IDs::pDefaultValue, synthDef.getParametersValues()[i], nullptr);
            auto specRange = findSpec(specs, synthDef.getParameters()[i]);
            if (specRange.isNotEmpty())
                parameter.setProperty(IDs::pRange, specRange, nullptr);
            else
                parameter.setProperty(IDs::pRange, synthDef.guessParameterRange(i), nullptr);
            parameter.setProperty(IDs::pControlBus, -1, nullptr);
            parameters.addChild(parameter, i, nullptr);
        }
        target.addChild(parameters, -1, nullptr);

        target.setProperty(IDs::synthBlob, block, nullptr);
        synthDefBlobCache[synthDef.getName()] = block;
        if (!specs.empty())
            synthDefSpecCache[synthDef.getName()] = specs;
    } catch (InvalidSynthDef &except) {
        return false;
    }

    return true;
}

bool PluginColliderAudioProcessor::resolveKnownSynthDef(const juce::String &name,
                                                        juce::MemoryBlock &outBlock,
                                                        SpecList &outSpecs) {
    // Strategy 1: blob cache (covers deleted nodes)
    auto cacheIt = synthDefBlobCache.find(name);
    if (cacheIt != synthDefBlobCache.end()) {
        outBlock = cacheIt->second;
        // Check spec cache first, then disk sidecar
        auto specIt = synthDefSpecCache.find(name);
        if (specIt != synthDefSpecCache.end()) {
            outSpecs = specIt->second;
        } else {
            juce::String synthDefPath = pluginState.getChildWithName(IDs::srvRoot)
                                            .getProperty(IDs::srvSynthDefPath).toString();
            if (synthDefPath.isNotEmpty()) {
                juce::File candidate = juce::File(synthDefPath).getChildFile(name + ".scsyndef");
                if (candidate.existsAsFile())
                    outSpecs = loadSpecFile(candidate);
            }
        }
        return true;
    }

    // Strategy 2: project tree — find node with matching synthName
    std::function<bool(juce::ValueTree)> searchTree = [&](juce::ValueTree vt) -> bool {
        if (vt.hasType(IDs::fxnode) || vt.hasType(IDs::notenode)) {
            if (vt.getProperty(IDs::synthName).toString() == name
                    && vt.hasProperty(IDs::synthBlob)) {
                auto *bin = vt.getProperty(IDs::synthBlob).getBinaryData();
                if (bin != nullptr) {
                    outBlock = *bin;
                    // Extract specs from existing node's parameter ranges
                    auto srcParams = vt.getChildWithName(IDs::parameters);
                    for (int i = 0; i < srcParams.getNumChildren(); i++) {
                        auto p = srcParams.getChild(i);
                        outSpecs.emplace_back(
                            p.getProperty(IDs::pName).toString(),
                            p.getProperty(IDs::pRange).toString());
                    }
                    return true;
                }
            }
        }
        for (int i = 0; i < vt.getNumChildren(); i++)
            if (searchTree(vt.getChild(i)))
                return true;
        return false;
    };

    if (searchTree(pluginState.getChildWithName(IDs::rootnode)))
        return true;

    // Strategy 3: disk — srvSynthDefPath/<name>.scsyndef
    juce::String synthDefPath = pluginState.getChildWithName(IDs::srvRoot)
                                    .getProperty(IDs::srvSynthDefPath).toString();
    if (synthDefPath.isNotEmpty()) {
        juce::File candidate = juce::File(synthDefPath).getChildFile(name + ".scsyndef");
        if (candidate.existsAsFile() && candidate.loadFileAsData(outBlock)) {
            outSpecs = loadSpecFile(candidate);
            return true;
        }
    }

    return false;
}

void PluginColliderAudioProcessor::rt_loadSynthDef(juce::ValueTree vt) {
    if ( vt.hasType(IDs::groupnode) || vt.hasType(IDs::rootnode) ) {
        for(int i=0;i<vt.getNumChildren();i++) {
            rt_loadSynthDef(vt.getChild(i));
        }
        return;
    }
    if ( vt.hasType(IDs::notenode) || vt.hasType(IDs::fxnode) ) {
        if ( ! (vt.hasProperty(IDs::synthBlob) && vt.hasProperty(IDs::synthName)) )
            return;
        juce::MemoryBlock *block = vt.getProperty(IDs::synthBlob).getBinaryData();
        //scprintf("Trying synthdef: %s\n", synthDef->getName().toRawUTF8());
        if ( block != nullptr ) {
            if ( !superCollider.rt_loadSynthDef(block) ) {
                scprintf("Error loading synthdef\n");
            }
            //SynthDef *synthDef = SynthDef::fromMemory(*block);
            //scprintf("Loaded synthdef: %s\n", synthDef->getName().toRawUTF8());
        } else {
            juce::String ref = vt.getProperty(IDs::synthName).toString();
            scprintf("Warning: unable to get synthdef '%s' binary data, was the plugin state changed externally (like the internal plugin state viewer) ?\n", ref.toRawUTF8());
        }
    }
}

juce::File PluginColliderAudioProcessor::bankFolder() {
    auto env = juce::SystemStats::getEnvironmentVariable("MYCELIUM_BANK", "");
    if (env.isNotEmpty())
        return juce::File(env);
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Mycelium").getChildFile("bank");
}

void PluginColliderAudioProcessor::rt_loadBuffers(juce::ValueTree buffers) {
    if (!buffers.isValid())
        return;
    for (auto b : buffers) {
        int bufnum = b.getProperty(IDs::bufNum, -1);
        double rate = b.getProperty(IDs::bufRate, 0.0);
        if (auto *bin = b.getProperty(IDs::bufData).getBinaryData()) {
            int channels = juce::jlimit(1, 8, (int) b.getProperty(IDs::bufChannels, 1));
            juce::int64 frames64 = (juce::int64) (bin->getSize() / sizeof(float)) / channels;
            int frames = (int) juce::jmin(frames64, (juce::int64) 1 << 26);
            if (!superCollider.rt_loadBuffer(bufnum, channels, frames, rate, (const float *) bin->getData()))
                scprintf("Buffer %d: could not load %d frames\n", bufnum, frames);
            continue;
        }
        // A sha256 in lower-case hex and nothing else: the name becomes a path.
        juce::String sha = b.getProperty(IDs::bufSha).toString();
        if (sha.length() != 64 || !sha.containsOnly("0123456789abcdef")) {
            if (sha.isNotEmpty())
                scprintf("Buffer %d: '%s' is not a sha256\n", bufnum, sha.substring(0, 80).toRawUTF8());
            continue;
        }
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader;
        for (auto ext : { ".flac", ".wav" }) {
            auto f = bankFolder().getChildFile(sha + ext);
            if (f.existsAsFile() && !f.isSymbolicLink() && f.isAChildOf(bankFolder())) {
                reader.reset(formats.createReaderFor(f));
                if (reader != nullptr)
                    break;
            }
        }
        if (reader == nullptr) {
            scprintf("Buffer %d: bank sample %s is not in %s\n", bufnum, sha.toRawUTF8(),
                     bankFolder().getFullPathName().toRawUTF8());
            continue;
        }
        if (reader->numChannels < 1 || reader->numChannels > 8 || reader->lengthInSamples < 1
                || (juce::int64) reader->numChannels * reader->lengthInSamples > ((juce::int64) 1 << 26)) {
            scprintf("Buffer %d: bank sample %s is too large\n", bufnum, sha.toRawUTF8());
            continue;
        }
        int channels = (int) reader->numChannels, frames = (int) reader->lengthInSamples;
        juce::AudioBuffer<float> audio(channels, frames);
        reader->read(&audio, 0, frames, 0, true, true);
        std::vector<float> interleaved((size_t) channels * frames);
        for (int i = 0; i < frames; i++)
            for (int c = 0; c < channels; c++)
                interleaved[(size_t) i * channels + c] = audio.getSample(c, i);
        if (!superCollider.rt_loadBuffer(bufnum, channels, frames, reader->sampleRate, interleaved.data()))
            scprintf("Buffer %d: could not load %d frames\n", bufnum, frames);
    }
}

bool PluginColliderAudioProcessor::isNodeReloadBaseEvent(juce::ValueTree &parentTree) {
    if (!static_cast<bool>(pluginState.getChildWithName(IDs::srvRoot).getProperty(IDs::srvAlwaysSyncNodes, false)))
        return false;
    auto rootnode = pluginState.getChildWithName(IDs::rootnode);
    return parentTree == rootnode || parentTree.isAChildOf(rootnode);
}

void PluginColliderAudioProcessor::valueTreePropertyChanged(juce::ValueTree &treeWhosePropertyHasChanged, const juce::Identifier &property) {
     if ( property == IDs::pCurrentValue ) {
        int idx = treeWhosePropertyHasChanged.getProperty(IDs::pIdx);
        float value = treeWhosePropertyHasChanged.getProperty(IDs::pCurrentValue);
        juce::ValueTree node = treeWhosePropertyHasChanged.getParent().getParent();
        int nodeid = node.getProperty(IDs::nodeid, -1);
        if ( nodeid != -1 ) {
            execOnAudioThread([this, nodeid, idx, value](PluginColliderAudioProcessor &proc) {
                superCollider.rt_setNodeValue(nodeid, idx, value);
            });
        }
        return;
     }

    if ( property == IDs::pControlBus ) {
        reloadNodeContainer();
        return;
    }

    if ( property == IDs::cbName ) {
        int idx = treeWhosePropertyHasChanged.getProperty(IDs::cbIdx);
        juce::String name = treeWhosePropertyHasChanged.getProperty(IDs::cbName);
        controlBus[idx]->setName(name);
        const auto details = juce::AudioProcessorListener::ChangeDetails{}.withParameterInfoChanged(true);
        updateHostDisplay(details);
        return;
    }

    if ( property == IDs::cbRange ) {
        int idx = treeWhosePropertyHasChanged.getProperty(IDs::cbIdx);
        PluginColliderRange range(treeWhosePropertyHasChanged.getProperty(IDs::cbRange));
        controlBus[idx]->setRange(range);
        const auto details = juce::AudioProcessorListener::ChangeDetails{}.withParameterInfoChanged(true);
        updateHostDisplay(details);
        return;
    }

    if ( property == IDs::srvAutoReloadSynthDefs || property == IDs::srvSynthDefPath ) {
        juce::ValueTree srvRoot = pluginState.getChildWithName(IDs::srvRoot);
        if (static_cast<bool>(srvRoot.getProperty(IDs::srvAutoReloadSynthDefs, false))) {
            juce::String path = srvRoot.getProperty(IDs::srvSynthDefPath).toString();
            synthDefWatcher.start(path);
        } else {
            synthDefWatcher.stop();
        }
        return;
    }

    /* From here, we reload nodes only if requested */
    if ( ! static_cast<bool>(pluginState.getChildWithName(IDs::srvRoot).getProperty(IDs::srvAlwaysSyncNodes, false)) )
        return;

    if ( property == IDs::synthBlob ) {
        reloadNodeContainer();
        return;
    }
}

void PluginColliderAudioProcessor::valueTreeChildRemoved(juce::ValueTree& parentTree, juce::ValueTree& childWhichHasBeenRemoved, int indexFromWhichChildWasRemoved) {
    if ( ! isNodeReloadBaseEvent(parentTree) )
        return;
    reloadNodeContainer();
}

void PluginColliderAudioProcessor::valueTreeChildAdded(juce::ValueTree& parentTree, juce::ValueTree& childTree) {
    // We don't care about childTree node add, only if there is a synthBlob change (see valueTreePropertyChanged)
}

void PluginColliderAudioProcessor::valueTreeChildOrderChanged(juce::ValueTree& parentTree, int oldIdx, int newIdx) {
    if ( ! isNodeReloadBaseEvent(parentTree) )
        return;
    reloadNodeContainer();
}

bool PluginColliderAudioProcessor::getActivityMonitor() {
    bool activity = curActivity;
    curActivity = false;
    return activity;
}

//==============================================================================
const juce::String PluginColliderAudioProcessor::getName() const {
    return JucePlugin_Name;
}

bool PluginColliderAudioProcessor::acceptsMidi() const {
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool PluginColliderAudioProcessor::producesMidi() const {
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool PluginColliderAudioProcessor::isMidiEffect() const {
#if JucePlugin_IsMidiEffect
    return true;
#else
    return false;
#endif
}

double PluginColliderAudioProcessor::getTailLengthSeconds() const {
    return 0.0;
}

int PluginColliderAudioProcessor::getNumPrograms() {
    return 1; // NB: some hosts don't cope very well if you tell them there are
              // 0 programs, so this should be at least 1, even if you're not
              // really implementing programs.
}

int PluginColliderAudioProcessor::getCurrentProgram() { return 0; }

void PluginColliderAudioProcessor::setCurrentProgram(int index) {}

const juce::String PluginColliderAudioProcessor::getProgramName(int index) {
    return {};
}

void PluginColliderAudioProcessor::changeProgramName(
    int index, const juce::String &newName) {}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() {
    return new PluginColliderAudioProcessor();
}
