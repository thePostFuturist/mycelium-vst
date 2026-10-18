/*
    PluginCollider Copyright (c) 2021 Pascal Gauthier.
    Copyright (c) 2002 James McCartney. All rights reserved.
    http://www.audiosynth.com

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
#include "SC_CoreAudio.h"
#include "SC_HiddenWorld.h"
#include "SC_Prototypes.h"
#include "SC_Time.hpp"
#include "SC_WorldOptions.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>

#include "SCPluginDriver.h"

int32 server_timeseed() { return timeSeed(); }

int64 oscTimeNow() { return OSCTime(getTime()); }

static double pluginOscTimeSeconds() { return OSCTime(getTime()) * kOSCtoSecs; }

void initializeScheduler() {}

SC_AudioDriver *SC_NewAudioDriver(struct World *inWorld) {
    return new SC_PluginAudioDriver(inWorld);
}

SC_PluginAudioDriver::SC_PluginAudioDriver(struct World *inWorld)
    : SC_AudioDriver(inWorld) {}

SC_PluginAudioDriver::~SC_PluginAudioDriver() {}

void sc_SetDenormalFlags();
void SC_PluginAudioDriver::runBlock(const float *const *in, int numIn,
                                   float *const *out, int numOut) {
    sc_SetDenormalFlags();
    World *world = mWorld;
    int bufFrames = world->mBufLength;

    mDLL.Update(pluginOscTimeSeconds());

    mFromEngine.Free();
    mToEngine.Perform();
    mOscPacketsToEngine.Perform();

    float *inBuses = world->mAudioBus + world->mNumOutputs * bufFrames;
    float *outBuses = world->mAudioBus;
    int32 *inTouched = world->mAudioBusTouched + world->mNumOutputs;
    int32 *outTouched = world->mAudioBusTouched;
    int32 bufCounter = world->mBufCounter;

    for (int k = 0; k < world->mNumInputs; ++k) {
        float *dst = inBuses + k * bufFrames;
        if (k < numIn)
            memcpy(dst, in[k], bufFrames * sizeof(float));
        else
            memset(dst, 0, bufFrames * sizeof(float));
        inTouched[k] = bufCounter;
    }

    // Bundles that came in over OSC, at their sample within the block.
    int64 oscTime = mOSCbuftime = mDLL.PeriodTime() * kSecondsToOSCunits + .5;
    int64 nextTime = oscTime + (int64)(mDLL.Period() * kSecondsToOSCunits + .5);
    mOSCincrement = nextTime - oscTime;
    mSmoothSampleRate = mDLL.SampleRate();
    double oscToSamples = mOSCtoSamples = mSmoothSampleRate * kOSCtoSecs;
    int64 schedTime;
    while ((schedTime = mScheduler.NextTime()) <= nextTime) {
        float diffTime = (float)(schedTime - oscTime) * oscToSamples + 0.5;
        float diffTimeFloor = floor(diffTime);
        world->mSampleOffset = (int)diffTimeFloor;
        world->mSubsampleOffset = diffTime - diffTimeFloor;
        if (world->mSampleOffset < 0)
            world->mSampleOffset = 0;
        else if (world->mSampleOffset >= bufFrames)
            world->mSampleOffset = bufFrames - 1;
        SC_ScheduledEvent event = mScheduler.Remove();
        event.Perform();
    }
    world->mSampleOffset = 0;
    world->mSubsampleOffset = 0.0f;

    World_Run(world);

    for (int k = 0; k < numOut; ++k) {
        if (k < world->mNumOutputs && outTouched[k] == bufCounter)
            memcpy(out[k], outBuses + k * bufFrames, bufFrames * sizeof(float));
        else
            memset(out[k], 0, bufFrames * sizeof(float));
    }
    world->mBufCounter++;
    mAudioSync.Signal();
}

// ====================================================================
//
//
bool SC_PluginAudioDriver::DriverSetup(int *outNumSamples,
                                       double *outSampleRate) {
    *outSampleRate = mPreferredSampleRate;
    *outNumSamples = mPreferredHardwareBufferFrameSize;

    mDLL.Reset(mPreferredSampleRate, mPreferredHardwareBufferFrameSize,
               SC_TIME_DLL_BW, pluginOscTimeSeconds());
    return true;
}

bool SC_PluginAudioDriver::DriverStart() { return true; }

bool SC_PluginAudioDriver::DriverStop() { return true; }
