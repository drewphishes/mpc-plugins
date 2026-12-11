// Headless checks for the desktop wrapper: audio, presets, Model -> Bits/Rate, state, editor image.
#include "../plugins/DustShot/DustShotDesktop.cpp"
#include <cstdio>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    Processor p;
    p.setPlayConfigDetails(2, 2, 44100.0, 512);
    p.prepareToPlay(44100.0, 512);
    int fails = 0;
    auto check = [&](bool ok, const char* what) { std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++fails; };

    check(p.getNumPrograms() == 21, "21 presets");
    check(p.getProgramName(0) == "Midnight Jazz", "first preset is Midnight Jazz");

    // audio: a burst through every preset stays finite and makes sound
    juce::AudioBuffer<float> buf(2, 512); juce::MidiBuffer midi; juce::Random rnd(1);
    bool finite = true; float peak = 0;
    for (int prog = 0; prog < p.getNumPrograms(); ++prog)
    {
        p.setCurrentProgram(prog);
        for (int b = 0; b < 200; ++b)
        {
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) buf.setSample(c, i, b < 20 ? (rnd.nextFloat() * 2 - 1) * 0.5f : 0.0f);
            p.processBlock(buf, midi);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) { float v = buf.getSample(c, i); if (!std::isfinite(v)) finite = false; peak = std::max(peak, std::abs(v)); }
        }
    }
    check(finite, "all presets finite"); check(peak > 0.01f && peak < 4.0f, "sane output level");

    // Model -> Bits/Rate follow through the host parameters
    p.setCurrentProgram(0);
    auto* model = p.hostParam(DustShot::kModel); auto* bits = p.hostParam(DustShot::kBits); auto* rate = p.hostParam(DustShot::kRate);
    model->setValueNotifyingHost(model->convertTo0to1(2.0f / 7.0f));   // SP-1200
    p.processBlock(buf, midi);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    std::printf("      after SP-1200: bits %s, rate %s\n", bits->getCurrentValueAsText().toRawUTF8(), rate->getCurrentValueAsText().toRawUTF8());
    check(bits->getCurrentValueAsText().startsWith("12") && rate->getCurrentValueAsText().startsWith("26"), "Model SP-1200 moves Bits/Rate to 12 / 26");
    bits->setValueNotifyingHost(p.dsp().param(DustShot::kBits).toNormalised(8.0f));
    p.processBlock(buf, midi);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    check(bits->getCurrentValueAsText().startsWith("8") && p.dsp().get(DustShot::kBits) == 8.0f, "custom Bits 8 sticks");

    // state round trip keeps custom bits even though Model resets them on load
    juce::MemoryBlock st; p.getStateInformation(st);
    Processor q; q.setPlayConfigDetails(2, 2, 44100.0, 512); q.prepareToPlay(44100.0, 512);
    q.setStateInformation(st.getData(), (int)st.getSize());
    check(q.dsp().getInt(DustShot::kModel) == 2 && q.dsp().get(DustShot::kBits) == 8.0f, "state restore: SP-1200 with Bits 8");

    // editor renders
    std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
    ed->setSize(1280, 628);
    auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
    juce::File out(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("dust-shot-desktop.png")); out.deleteFile();
    juce::FileOutputStream os(out); juce::PNGImageFormat().writeImageToStream(img, os);
    check(img.getWidth() == 1280, "editor snapshot written");
    std::printf("      snapshot: %s\n", out.getFullPathName().toRawUTF8());
    ed.reset();
    std::printf("%d failures\n", fails);
    return fails;
}
