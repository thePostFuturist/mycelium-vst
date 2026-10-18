
#include "SC_CoreAudio.h"
#include "SC_TimeDLL.hpp"
#include <juce_audio_processors/juce_audio_processors.h>

class SC_PluginAudioDriver : public SC_AudioDriver {
    SC_TimeDLL mDLL;

  protected:
    // Driver interface methods
    virtual bool DriverSetup(int *outNumSamplesPerCallback,
                             double *outSampleRate);
    virtual bool DriverStart();
    virtual bool DriverStop();

  public:
    SC_PluginAudioDriver(struct World *inWorld);
    virtual ~SC_PluginAudioDriver();
    /** One scsynth control block: `in`/`out` hold exactly mBufLength frames
     * per channel. The caller performs a block's note events first, with
     * mSampleOffset set (SCProcess::rt_runBlock). */
    void runBlock(const float *const *in, int numIn, float *const *out, int numOut);
};
