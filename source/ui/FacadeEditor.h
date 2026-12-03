#pragma once

#include "PluginProcessor.h"

// The editor a host shows: the Mycelium card, nothing to operate. The
// processor binds its own UDP port, so the old PluginCollider controls
// (PluginEditor) are not needed to reach it.
class FacadeEditor : public juce::AudioProcessorEditor {
  public:
    explicit FacadeEditor(PluginColliderAudioProcessor &);

    void paint(juce::Graphics &) override;

  private:
    juce::Image image;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FacadeEditor)
};
