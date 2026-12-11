// DustShotDesktop.cpp - dBerg Dust Shot as a VST3 / AU / standalone desktop plugin.
// SPDX-License-Identifier: MIT
//
// The DSP is the unchanged MPC source (DustShot.cpp). Only the plugin wrapper and the
// editor are desktop-specific.

#include "MpcBridge.h"
#include "DbergEditor.h"
#include "BinaryData.h"

// Use the MPC plugin class without its MPC (VST2) entry point.
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(PluginClass)
#include "DustShot.cpp"

using Processor = dberg::MpcBridgeProcessor<DustShot>;

namespace {
constexpr int SLOT_X[4] = { 23, 343, 663, 983 };
constexpr int SLOT_Y[4] = { 45, 196, 346, 497 };
juce::Rectangle<int> slot(int row, int col) { return { SLOT_X[col], SLOT_Y[row], 278, 107 }; }
}

template <>
juce::AudioProcessorEditor* Processor::createEditor()
{
    dberg::Theme theme;
    theme.font = juce::Typeface::createSystemTypefaceFor(BinaryData::TitilliumWebRegular_ttf, BinaryData::TitilliumWebRegular_ttfSize);
    auto bg = juce::ImageCache::getFromMemory(BinaryData::dust_bg_png, BinaryData::dust_bg_pngSize);
    auto knob = juce::ImageCache::getFromMemory(BinaryData::dust_knob_png, BinaryData::dust_knob_pngSize);

    auto* ed = new dberg::DbergEditor(*this, bg, theme);
    using K = dberg::ParamControl::Kind;
    auto add = [&](int paramIndex, K kind, int row, int col) {
        auto& p = *hostParam(paramIndex);
        ed->addControl(std::make_unique<dberg::ParamControl>(p, kind, ed->getTheme(), knob, 127, p.getName(32)), slot(row, col));
    };
    // Same layout as the MPC Live II page: Sampler / Tone + Space / Output.
    add(DustShot::kModel, K::Knob, 0, 0);  add(DustShot::kBits, K::Knob, 0, 1);
    add(DustShot::kRate,  K::Knob, 0, 2);  add(DustShot::kDrive, K::Knob, 0, 3);
    add(DustShot::kTone,  K::BipolarFader, 1, 0); add(DustShot::kSwirl, K::Knob, 1, 1);
    add(DustShot::kVerb,  K::Knob, 1, 2);  add(DustShot::kSize, K::Knob, 1, 3);
    add(DustShot::kMix,   K::Fader, 2, 0); add(DustShot::kVolume, K::Fader, 2, 1);
    ed->addProgramSelector({ SLOT_X[2], SLOT_Y[2], 280, 107 });   // stays clear of the logo
    return ed;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
