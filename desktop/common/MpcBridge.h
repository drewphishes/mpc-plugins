// MpcBridge.h - runs an MPC Plugin SDK plugin (mpc::Plugin) inside a JUCE desktop plugin.
//
// SPDX-License-Identifier: MIT
//
// The DSP class is the exact same C++ that ships on the MPC; this file only translates:
//   - every mpc::Param becomes a host parameter (0..1, with the MPC's own value text),
//   - built-in programs become the host's program list,
//   - state is saved as the host parameter values (by the MPC parameter ids),
//   - when the DSP changes one of its own parameters (Dust Shot's Model moving Bits and
//     Rate), the change is sent back to the host and the editor.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <memory>
#include <vector>

#include "mpc_plugin.h"

namespace dberg {

template <class DSP>
class MpcBridgeProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    MpcBridgeProcessor()
        : juce::AudioProcessor(BusesProperties()
              .withInput("Input", juce::AudioChannelSet::stereo(), true)
              .withOutput("Output", juce::AudioChannelSet::stereo(), true))
    {
        dsp_ = std::make_unique<DSP>();
        const int n = dsp_->numParams();
        lastPushed_.reset(new std::atomic<float>[(size_t)n]);
        for (int i = 0; i < n; ++i)
        {
            const mpc::Param& p = dsp_->param(i);
            int steps = 0;
            if (p.kind == mpc::Param::Kind::Choice) steps = (int)p.choices.size();
            else if (p.kind == mpc::Param::Kind::Int) steps = (int)(p.max - p.min) + 1;
            else if (p.kind == mpc::Param::Kind::Bool) steps = 2;
            juce::NormalisableRange<float> range(0.0f, 1.0f);
            if (steps >= 2) range.interval = 1.0f / (float)(steps - 1);

            auto toText = [this, i](float norm, int) {
                const mpc::Param& q = dsp_->param(i);
                std::string s = q.display(q.toPlain(norm));
                if (!q.unit.empty() && q.kind != mpc::Param::Kind::Choice) s += " " + q.unit;
                return juce::String(s);
            };
            auto fromText = [this, i](const juce::String& t) {
                const mpc::Param& q = dsp_->param(i);
                if (q.kind == mpc::Param::Kind::Choice)
                    for (size_t c = 0; c < q.choices.size(); ++c)
                        if (t.trim().equalsIgnoreCase(juce::String(q.choices[c]))) return q.toNormalised((float)c);
                return q.toNormalised(t.getFloatValue());
            };
            auto* hp = new juce::AudioParameterFloat(
                juce::ParameterID { p.id, 1 }, p.name, range, p.toNormalised(p.def),
                juce::AudioParameterFloatAttributes().withLabel(p.unit)
                    .withStringFromValueFunction(toText).withValueFromStringFunction(fromText)
                    .withAutomatable(p.automatable));
            addParameter(hp);
            hostParams_.push_back(hp);
            lastPushed_[(size_t)i].store(-1.0f);
        }
        setCurrentProgram(0);
        startTimerHz(30);
    }

    ~MpcBridgeProcessor() override { stopTimer(); }

    // ---- access for the editor ----------------------------------------------------------
    DSP& dsp() { return *dsp_; }
    juce::AudioParameterFloat* hostParam(int i) { return hostParams_[(size_t)i]; }
    std::function<void()> onProgramChanged;

    // ---- AudioProcessor -----------------------------------------------------------------
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }

    int getNumPrograms() override { return dsp_->numPrograms(); }
    int getCurrentProgram() override { return dsp_->currentProgram(); }
    const juce::String getProgramName(int i) override { return dsp_->programName(i); }
    void changeProgramName(int, const juce::String&) override {}
    void setCurrentProgram(int index) override
    {
        if (index < 0 || index >= dsp_->numPrograms()) return;
        dsp_->setProgram(index);
        // copy the program's values to the host parameters
        for (int i = 0; i < dsp_->numParams(); ++i)
        {
            const float v = dsp_->getNormalised(i);
            lastPushed_[(size_t)i].store(v);
            hostParams_[(size_t)i]->setValueNotifyingHost(v);
        }
        if (onProgramChanged) juce::MessageManager::callAsync([this] { if (onProgramChanged) onProgramChanged(); });
    }

    bool isBusesLayoutSupported(const BusesLayout& l) const override
    {
        const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
        return out == juce::AudioChannelSet::stereo() && (in == out || in == juce::AudioChannelSet::mono());
    }

    void prepareToPlay(double sampleRate, int blockSize) override
    {
        dsp_->internalSetSampleRate(sampleRate);
        dsp_->internalSetBlockSize(blockSize);
        dsp_->internalResume();
        scratchIn_.setSize(2, blockSize);
    }
    void releaseResources() override {}

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        pushHostToDsp();
        const int n = buffer.getNumSamples();
        const int chans = getTotalNumInputChannels();
        if (scratchIn_.getNumSamples() < n) scratchIn_.setSize(2, n, false, false, true);
        scratchIn_.copyFrom(0, 0, buffer, 0, 0, n);
        scratchIn_.copyFrom(1, 0, buffer, chans > 1 ? 1 : 0, 0, n);
        float* ins[2] = { scratchIn_.getWritePointer(0), scratchIn_.getWritePointer(1) };
        float* outs[2] = { buffer.getWritePointer(0), buffer.getWritePointer(1) };
        dsp_->internalProcess(ins, outs, n);
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;   // defined per plugin

    void getStateInformation(juce::MemoryBlock& dest) override
    {
        juce::ValueTree t("DBERG");
        t.setProperty("program", dsp_->currentProgram(), nullptr);
        for (int i = 0; i < dsp_->numParams(); ++i)
            t.setProperty(juce::Identifier(dsp_->param(i).id), hostParams_[(size_t)i]->get(), nullptr);
        juce::MemoryOutputStream os(dest, false);
        t.writeToStream(os);
    }
    void setStateInformation(const void* data, int size) override
    {
        auto t = juce::ValueTree::readFromData(data, (size_t)size);
        if (!t.isValid()) return;
        // Apply in parameter order, so a Model change comes before the saved Bits/Rate.
        for (int i = 0; i < dsp_->numParams(); ++i)
        {
            const juce::Identifier id(dsp_->param(i).id);
            if (!t.hasProperty(id)) continue;
            const float v = (float)t.getProperty(id);
            dsp_->setNormalised(i, v);
        }
        for (int i = 0; i < dsp_->numParams(); ++i)
        {
            const float v = dsp_->getNormalised(i);
            lastPushed_[(size_t)i].store(v);
            hostParams_[(size_t)i]->setValueNotifyingHost(v);
        }
    }

private:
    // Host -> DSP, in parameter order (audio thread).
    void pushHostToDsp()
    {
        for (int i = 0; i < dsp_->numParams(); ++i)
        {
            const float v = hostParams_[(size_t)i]->get();
            if (v != lastPushed_[(size_t)i].load(std::memory_order_relaxed))
            {
                lastPushed_[(size_t)i].store(v, std::memory_order_relaxed);
                dsp_->setNormalised(i, v);
            }
        }
    }
    // DSP -> host: picks up values the DSP set on its own (message thread).
    void timerCallback() override
    {
        for (int i = 0; i < dsp_->numParams(); ++i)
        {
            const float d = dsp_->getNormalised(i);
            const float pushed = lastPushed_[(size_t)i].load(std::memory_order_relaxed);
            const float h = hostParams_[(size_t)i]->get();
            if (h == pushed && std::abs(d - pushed) > 1.0e-6f)
            {
                lastPushed_[(size_t)i].store(d, std::memory_order_relaxed);
                hostParams_[(size_t)i]->setValueNotifyingHost(d);
            }
        }
    }

    std::unique_ptr<DSP> dsp_;
    std::vector<juce::AudioParameterFloat*> hostParams_;
    std::unique_ptr<std::atomic<float>[]> lastPushed_;
    juce::AudioBuffer<float> scratchIn_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MpcBridgeProcessor)
};

} // namespace dberg
