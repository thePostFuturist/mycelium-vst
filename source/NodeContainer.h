/**
 *
 * Plugincollider Copyright (c) 2025 Pascal Gauthier.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
 *
 */

#pragma once
#include <juce_core/juce_core.h>
#include "PluginModel.h"
#include "SCProcess.h"

class InvalidSynthDef : public std::invalid_argument {
public:
    InvalidSynthDef(const char *arg) : std::invalid_argument(arg) {}
};

class BaseNode {
public:
    int nodeid, parentid;

    enum class NodeType {
        Group, FX, Note
    };
    NodeType type;

    BaseNode(juce::ValueTree &vt, int parentid) : parentid(parentid) {
        nodeid = vt[IDs::nodeid];
        type = NodeType::Group;
    }
};

//! The most controls a node is started with (an /s_new's arguments).
const int MAX_CONTROLS = 400;
//! MYCELIUM_VST_TRACE: what each note starts with, to the log.
inline bool gNoteTrace = false;

class SynthNode : public BaseNode {
protected:
    std::unordered_map<int, float> precompiledMapValue;
    std::unordered_map<int, int> controlBusMap;
    char synthName[127] = { 0 };
public:
    SynthNode(juce::ValueTree &vt, int parentid) : BaseNode(vt, parentid) {
        if ( ! (vt.hasProperty(IDs::synthBlob) && vt.hasProperty(IDs::synthName)) )
            throw InvalidSynthDef("Missing synth blob or name");
        juce::String name = vt[IDs::synthName];
        strncpy(synthName, name.toRawUTF8(), 127);
    }
};

class FXNode : public SynthNode {
public:
    FXNode(juce::ValueTree &vt, int parentid) : SynthNode(vt, parentid) {
        juce::ValueTree parameters = vt.getChildWithName(IDs::parameters);
        for(int i=0;i< parameters.getNumChildren(); i++) {
            juce::ValueTree param = parameters.getChild(i);
            int cbIdx = param.getProperty(IDs::pControlBus);
            if ( cbIdx != -1 ) {
                controlBusMap.emplace(i, cbIdx);
                continue;
            }

            if ( param.hasProperty(IDs::pCurrentValue) && param.getProperty(IDs::pCurrentValue) != param.getProperty(IDs::pDefaultValue) ) {
                float value = param.getProperty(IDs::pCurrentValue);
                precompiledMapValue.emplace(i, value);
            }
        }
        type = NodeType::FX;
    }

    void rt_start(SCProcess &superCollider) {
        ControlSetting set[MAX_CONTROLS];
        int n = 0;
        for(const auto &p: controlBusMap)
            if ( n < MAX_CONTROLS ) set[n++] = { p.first, 0.0f, p.second };
        for(const auto &p: precompiledMapValue)
            if ( n < MAX_CONTROLS ) set[n++] = { p.first, p.second, -1 };
        superCollider.rt_newSynth((int *) synthName, nodeid, parentid, set, n);
    }
};

class MidiNode : public SynthNode {
    int lowNote = 0, highNote = 127, freqIdx = -1, velocityIdx = -1, gateIdx = -1;
    int prevFreqIdx = -1, bpmIdx = -1;
    // Controls a note reads from its bus ONCE, when it starts (and when a tie
    // lands on a legato node): a per-note value, as the render's /s_new gives
    // it, which a later note's value does not change. Index -> bus.
    std::unordered_map<int, int> latchMap;
    bool mono = false, legato = false, pitched = true;
    // The last sounding note's frequency: mycelium's `prevFreq`, what a glide
    // slides from (0 on the first note, and at a legato phrase's start).
    float lastFreq = 0.0f;
    int activeSynths[128] = { 0 };
    // legato (mycelium's `legato` voice): a run of tied notes is one node.
    int legatoNode = 0, held = 0;
    bool releasePending = false;

    void latch(SCProcess &superCollider, int node) {
        for(const auto &p: latchMap)
            superCollider.rt_setNodeValue(node, p.first, superCollider.rt_getControlBusValue(p.second));
    }

    void setNoteValues(SCProcess &superCollider, int node, int note, float velocity) {
        if ( freqIdx != -1 && pitched ) {
            superCollider.rt_setNodeValue(node, freqIdx, juce::MidiMessage::getMidiNoteInHertz(note));
        }
        if ( velocityIdx != -1 ) {
            superCollider.rt_setNodeValue(node, velocityIdx, velocity);
        }
    }

    void release(SCProcess &superCollider, int node) {
        if ( node != 0 && gateIdx != -1 && superCollider.rt_getNode(node).isValid() )
            superCollider.rt_setNodeValue(node, gateIdx, 0);
    }

public:
    MidiNode(juce::ValueTree &vt, int parentid) : SynthNode(vt, parentid) {
        juce::String range = vt[IDs::synthNoteRange];
        juce::StringArray token;
        token.addTokens(range, " ");
        lowNote = token[0].getIntValue();
        highNote = token[1].getIntValue();
        legato = static_cast<bool>(vt.getProperty(IDs::synthLegato, false));
        pitched = static_cast<bool>(vt.getProperty(IDs::synthPitched, true));

        juce::ValueTree parameters = vt.getChildWithName(IDs::parameters);
        for(int i=0;i< parameters.getNumChildren(); i++) {
            juce::ValueTree param = parameters.getChild(i);

            juce::String pName = param.getProperty(IDs::pName);
            if ( pName == "freq" && pitched ) {
                freqIdx = i;
                continue;
            }
            if ( pName == "amp" ) {
                velocityIdx = i;
                continue;
            }
            if ( pName == "gate" ) {
                gateIdx = i;
                continue;
            }
            // The render hands these to a def that declares them, per note
            // (lib/composition.scd notesToPattern); here prevFreq is set per
            // note and bpm reads the host's tempo bus.
            if ( pName == "prevFreq" ) {
                prevFreqIdx = i;
                continue;
            }
            if ( pName == "bpm" ) {
                bpmIdx = i;
                continue;
            }

            int cbIdx = param.getProperty(IDs::pControlBus);
            if ( cbIdx != -1 ) {
                if ( static_cast<bool>(param.getProperty(IDs::pLatch, false)) )
                    latchMap.emplace(i, cbIdx);
                else
                    controlBusMap.emplace(i, cbIdx);
                continue;
            }

            if ( param.hasProperty(IDs::pCurrentValue) && param.getProperty(IDs::pCurrentValue) != param.getProperty(IDs::pDefaultValue) ) {
                float value = param.getProperty(IDs::pCurrentValue);
                precompiledMapValue.emplace(i, value);
            }
        }

        type = NodeType::Note;
    }

    /**
     * A note starts a node, as the render's /s_new does. A note still sounding
     * on the same key is released, never cut: its tail plays on as the
     * render's would. On a legato node, a note that starts while another is
     * held, or on the sample the last one ended, ties into the running node.
     */
    void noteOn(SCProcess &superCollider, int note, float velocity) {
        if ( note < lowNote || note > highNote )
            return;

        if ( legato && legatoNode != 0 && (held > 0 || releasePending)
                && superCollider.rt_getNode(legatoNode).isValid() ) {
            releasePending = false;
            if ( activeSynths[note] != legatoNode )
                held++;
            activeSynths[note] = legatoNode;
            setNoteValues(superCollider, legatoNode, note, velocity);
            latch(superCollider, legatoNode);
            lastFreq = juce::MidiMessage::getMidiNoteInHertz(note);
            return;
        }
        if ( legato && releasePending ) {
            release(superCollider, legatoNode);
            releasePending = false;
            legatoNode = 0;
            held = 0;
        }

        int lastNode = activeSynths[note];
        if ( lastNode != 0 )
            release(superCollider, lastNode);

        // Every control the note starts with goes in at the start, as the
        // render's /s_new carries them.
        ControlSetting set[MAX_CONTROLS];
        int n = 0;
        auto put = [&](int index, float value, int bus) {
            if ( index >= 0 && n < MAX_CONTROLS ) set[n++] = { index, value, bus };
        };
        for(const auto &p: controlBusMap)
            put(p.first, 0.0f, p.second);
        for(const auto &p: precompiledMapValue)
            put(p.first, p.second, -1);
        for(const auto &p: latchMap)
            put(p.first, superCollider.rt_getControlBusValue(p.second), -1);
        if ( pitched )
            put(freqIdx, juce::MidiMessage::getMidiNoteInHertz(note), -1);
        put(velocityIdx, velocity, -1);
        put(prevFreqIdx, legato ? 0.0f : lastFreq, -1);
        put(bpmIdx, 0.0f, HOST_TEMPO_BUS_BASE);
        int node = superCollider.rt_newSynth((int *) synthName, -1, nodeid, set, n);
        if ( gNoteTrace ) {
            char line[1024];
            int at = snprintf(line, sizeof(line), "note %d -> node %d:", note, node);
            for (int k = 0; k < n && at < (int) sizeof(line) - 32; k++)
                at += set[k].bus >= 0
                    ? snprintf(line + at, sizeof(line) - at, " %d=c%d", set[k].index, set[k].bus)
                    : snprintf(line + at, sizeof(line) - at, " %d=%g", set[k].index, (double) set[k].value);
            scprintf("%s\n", line);
        }
        if ( node == 0 )
            return;

        activeSynths[note] = node;
        lastFreq = juce::MidiMessage::getMidiNoteInHertz(note);
        if ( legato ) {
            legatoNode = node;
            held = 1;
        }
    }

    /**
     * Trigger gate = 0 for midi note off. A legato run's last note-off waits
     * until every event at its sample is in (endOfInstant), in case the next
     * note starts there and ties.
     */
    void noteOff(SCProcess &superCollider, int note) {
        if ( note < lowNote || note > highNote )
            return;
        int node = activeSynths[note];
        if ( node == 0 )
            return;
        activeSynths[note] = 0;
        if ( legato && node == legatoNode ) {
            if ( --held <= 0 ) {
                held = 0;
                releasePending = true;
            }
            return;
        }
        release(superCollider, node);
    }

    /** Every event at one sample has been performed. */
    void endOfInstant(SCProcess &superCollider) {
        if ( releasePending ) {
            release(superCollider, legatoNode);
            releasePending = false;
            legatoNode = 0;
            held = 0;
        }
    }

    /** Release every sounding note, as a note-off would. */
    void allNotesOff(SCProcess &superCollider) {
        for(int i=0;i<128;i++) {
            if ( activeSynths[i] != 0 )
                noteOff(superCollider, i);
        }
        endOfInstant(superCollider);
    }

    void panic(SCProcess &superCollider) {
        for(int i=0;i<128;i++) {
            if ( activeSynths[i] != 0 ) {
                if ( superCollider.rt_getNode(activeSynths[i]).isValid() ) {
                    superCollider.rt_freeNode(activeSynths[i]);
                }
                activeSynths[i] = 0;
            }
        }
        legatoNode = 0;
        held = 0;
        releasePending = false;
    }
};

class NodeContainer {
    std::vector<std::unique_ptr<BaseNode>> globalnodes;
    std::vector<MidiNode*> midinodes;

    void insertNode(juce::ValueTree nodes, int parentId) {
        for (auto node : nodes) {
            try {
                if ( node.hasType(IDs::notenode) ) {
                    std::unique_ptr<MidiNode> midiNode = std::make_unique<MidiNode>(node, parentId);
                    midinodes.push_back(midiNode.get());
                    globalnodes.emplace_back(std::move(midiNode));
                    continue;
                }

                if ( node.hasType(IDs::fxnode) ) {
                    globalnodes.emplace_back(std::make_unique<FXNode>(node, parentId));
                    continue;
                }

                if (node.hasType(IDs::groupnode)) {
                    globalnodes.emplace_back(std::make_unique<BaseNode>(node, parentId));
                    insertNode(node, node[IDs::nodeid]);
                }
            } catch ( const InvalidSynthDef & e) {
                // The node has no SynthDef defined, we don't insert it into the runtime, pass on
            }
        }
    }

public:
    NodeContainer(juce::ValueTree rootNode) {
        insertNode(rootNode, 1);
    }

    void rt_allocate(SCProcess &superCollider) {
        for(auto &fx: globalnodes) {
            switch(fx->type) {
                case BaseNode::NodeType::Group:
                case BaseNode::NodeType::Note:
                    //scprintf("Add group %d parent %d\n", fx->nodeid, fx->parentid);
                    superCollider.rt_newGroup(fx->parentid, fx->nodeid);
                    break;
                case BaseNode::NodeType::FX: {
                    FXNode *fxNode = static_cast<FXNode *>(fx.get());
                    //scprintf("Add fx %d parent %d\n", fxNode->nodeid, fxNode->parentid);
                    fxNode->rt_start(superCollider);
                    break;
                }
            }
        }
    }

    void rt_free(SCProcess &superCollider) {
        for(auto it = globalnodes.rbegin(); it != globalnodes.rend(); it++ ) {
            int nodeId = it->get()->nodeid;
            if ( nodeId == 1 )
                continue;
            superCollider.rt_freeNode(nodeId);
        }
    }

    void rt_panic(SCProcess &superCollider) {
        for(auto midinote: midinodes) {
            midinote->panic(superCollider);
        }
    }

    /** One MIDI event, performed now (the caller has set the sample offset). */
    void rt_processMidiMessage(SCProcess &superCollider, const juce::MidiMessage &msg) {
        if ( msg.isNoteOn() ) {
            for(auto midinote: midinodes)
                midinote->noteOn(superCollider, msg.getNoteNumber(), msg.getFloatVelocity());
        } else if ( msg.isNoteOff() ) {
            for(auto midinote: midinodes)
                midinote->noteOff(superCollider, msg.getNoteNumber());
        } else if ( msg.isAllNotesOff() || msg.isAllSoundOff() ) {
            for(auto midinote: midinodes)
                midinote->allNotesOff(superCollider);
        }
    }

    /** Every event at one sample has been performed. */
    void rt_endOfInstant(SCProcess &superCollider) {
        for(auto midinote: midinodes)
            midinote->endOfInstant(superCollider);
    }
};
