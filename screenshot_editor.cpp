// screenshot_editor.cpp — renders the real SproutEditor to a PNG.
// Dev tooling, NOT a test: builds the live screenshot for the README.
//   xvfb-run -a ./screenshot_editor <output.png>
// Constructs the real processor + editor (like test_editor), pumps the
// message loop so the 30 Hz timer fires and the UI settles, snapshots
// the editor at 980x720, and composites it centred on a 1280x800 dark
// canvas (the Standalone window framing used since v2).

#include "SproutAudioProcessor.h"
#include "SproutEditor.h"

#include <cstdio>
#include <memory>

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: screenshot_editor <output.png>\n");
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI gui;
    juce::ignoreUnused(gui);

    SproutAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    auto* sproutEditor = dynamic_cast<SproutEditor*>(editor.get());
    if (sproutEditor == nullptr) {
        std::fprintf(stderr, "not a SproutEditor\n");
        return 1;
    }
    // Let the 30 Hz timer fire a few times so the cards, pad dot, and
    // status text settle.
    juce::MessageManager::getInstance()->runDispatchLoopUntil(500);
    sproutEditor->repaint();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);

    juce::Image shot = sproutEditor->createComponentSnapshot(
        sproutEditor->getLocalBounds(), true, 1.0f);
    juce::Image canvas(juce::Image::RGB, 1280, 800, true);
    juce::Graphics g(canvas);
    g.fillAll(juce::Colour(0xff0b0b10));
    g.drawImageAt(shot, (1280 - 980) / 2, (800 - 720) / 2);

    juce::File out(argv[1]);
    // juce::FileOutputStream APPENDS to an existing file on POSIX
    // (O_RDWR, no O_TRUNC — the v2 MIDI export bug, same trap): a
    // re-run would leave the old PNG first in the file and readers
    // show that instead of the new shot. Delete first.
    if (out.existsAsFile())
        out.deleteFile();
    juce::FileOutputStream stream(out);
    if (!stream.openedOk()) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    juce::PNGImageFormat png;
    if (!png.writeImageToStream(canvas, stream)) {
        std::fprintf(stderr, "png write failed\n");
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
