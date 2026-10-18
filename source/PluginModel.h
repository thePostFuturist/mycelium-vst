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

#pragma once 
#include <juce_core/juce_core.h>

// mycelium: "M1" is this fork's state. It is PluginCollider's "B" tree plus a
// stored gain (root `gain`), 62 control buses whose `cbValue` is applied when
// the nodes start, `synthLegato`/`synthPitched` on a note node, and
// `buffers` (sample data the nodes read). A "B" state still loads.
#define IDS_VERSION "M1"
#define IDS_VERSION_PLUGINCOLLIDER "B"
// 62, because Live shows a VST3's parameters on its own only when there are
// at most 64: Gain, these, and JUCE's Bypass. With 64 buses Live 12.4 showed
// none at all ("Device On" alone). The ParamIDs cb0..cb61 never change.
const int NUMBER_OF_CONTROL_BUSES = 62;
const int HOST_TEMPO_BUS_BASE = 64; // buses 64-67, clear of the control buses
// scsynth's control block. The render runs at 64 and so does the plug-in,
// whatever the host's buffer: kr units then run at the render's rate, and a
// note lands in the 64-sample block the render would start it in.
const int SC_BLOCK = 64;
// scsynth's hardware buses, the same whatever the host enables: outputs 0-7
// (0-1 the main output, then the three optional pairs), the host's input on
// 8-9 and the sidechain on 10-11. A state's nodes name these numbers.
const int SC_NUM_OUTPUTS = 8;
const int SC_NUM_INPUTS = 4;
const int SC_INPUT_BUS = SC_NUM_OUTPUTS;          // 8-9
const int SC_SIDECHAIN_BUS = SC_NUM_OUTPUTS + 2;  // 10-11

namespace IDs {
#define DECLARE_ID(name) const juce::Identifier name (#name);
    DECLARE_ID(root)
    DECLARE_ID(version)
    DECLARE_ID(udpport)
    DECLARE_ID(gain)
    DECLARE_ID(buffers)
        DECLARE_ID(buffer)
            DECLARE_ID(bufNum)
            DECLARE_ID(bufChannels)
            DECLARE_ID(bufFrames)
            DECLARE_ID(bufRate)
            DECLARE_ID(bufData)
            DECLARE_ID(bufSha)
    DECLARE_ID(controlbuses)
        DECLARE_ID(controlbus)
            DECLARE_ID(cbName)
            DECLARE_ID(cbRange)
            DECLARE_ID(cbIdx)
            DECLARE_ID(cbValue)

    DECLARE_ID(rootnode)
        DECLARE_ID(fxnode)
        DECLARE_ID(groupnode)
        DECLARE_ID(notenode)
        DECLARE_ID(nodename)
            DECLARE_ID(nodeid)
            DECLARE_ID(nodeCount)

    DECLARE_ID(synthName)
    DECLARE_ID(synthBlob)
    DECLARE_ID(synthNoteRange)
    DECLARE_ID(synthMono)
    DECLARE_ID(synthLegato)
    DECLARE_ID(synthPitched)

    DECLARE_ID(parameters)
        DECLARE_ID(parameter)
            DECLARE_ID(pName)
            DECLARE_ID(pIdx)
            DECLARE_ID(pCurrentValue)
            DECLARE_ID(pDefaultValue)
            DECLARE_ID(pControlBus)
            DECLARE_ID(pRange)
            DECLARE_ID(pLatch)

    DECLARE_ID(scratchpad)
        DECLARE_ID(spCode)

    DECLARE_ID(srvRoot)
        DECLARE_ID(srvAlwaysSyncNodes)
        DECLARE_ID(srvSynthDefPath)
        DECLARE_ID(srvPluginPath)
        DECLARE_ID(srvVerboseLevel)
        DECLARE_ID(srvOSCDumpLevel)
        DECLARE_ID(srvMaxWireBufs)
        DECLARE_ID(srvRealTimeMemorySize)
        DECLARE_ID(srvNumBuffers)
        DECLARE_ID(srvMaxLogins)
        DECLARE_ID(srvAutoReloadSynthDefs)
};

