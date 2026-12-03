#include "FacadeEditor.h"
#include "BinaryData.h"

FacadeEditor::FacadeEditor(PluginColliderAudioProcessor &p)
    : AudioProcessorEditor(&p),
      image(juce::ImageCache::getFromMemory(BinaryData::facade_jpg,
                                            BinaryData::facade_jpgSize)) {
    setResizable(true, true);
    setResizeLimits(480, 252, 1200, 630);
    getConstrainer()->setFixedAspectRatio(1200.0 / 630.0);
    setSize(720, 378);
}

void FacadeEditor::paint(juce::Graphics &g) {
    g.fillAll(juce::Colours::black);
    g.drawImage(image, getLocalBounds().toFloat(),
                juce::RectanglePlacement::centred);
}
