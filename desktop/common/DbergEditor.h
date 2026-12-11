// DbergEditor.h - image-based editor shared by the dBerg desktop plugins.
//
// SPDX-License-Identifier: MIT
//
// Everything is laid out in the MPC's own 1280 x 628 design coordinates, so the desktop
// window matches the MPC screen, then scaled to the window size.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>

namespace dberg {

struct Theme
{
    juce::Colour text { 0xfff6f1e8 }, muted { 0xff9fb6cc }, accent { 0xff7bafd4 };
    juce::Colour track { 0xff3a1622 }, panel { 0xff2e101b };
    juce::Typeface::Ptr font;
};

// ---------------------------------------------------------------------------------------
// One control: knob (film strip) or horizontal fader, bound to a host parameter.
class ParamControl : public juce::Component
{
public:
    enum class Kind { Knob, Fader, BipolarFader, BigKnob };

    ParamControl(juce::RangedAudioParameter& p, Kind k, const Theme& t, juce::Image strip, int frames, juce::String label)
        : param(p), kind(k), theme(t), strip(std::move(strip)), frames(frames), label(std::move(label)),
          attachment(p, [this](float) { repaint(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setRepaintsOnMouseActivity(false);
    }

    std::function<float()> designScale = [] { return 1.0f; };   // set by the editor

    void paint(juce::Graphics& g) override
    {
        const float s = designScale();
        const float v = param.getValue();
        g.addTransform(juce::AffineTransform::scale(s));
        const juce::String valueText = param.getCurrentValueAsText();
        auto font = [this](float h) { return juce::Font(juce::FontOptions(theme.font).withHeight(h)); };

        if (kind == Kind::Knob || kind == Kind::BigKnob)
        {
            const int fs = strip.getWidth();
            const int f = juce::jlimit(0, frames - 1, juce::roundToInt(v * (float)(frames - 1)));
            if (kind == Kind::Knob)
            {
                g.drawImage(strip, 15, 15, 77, 77, 0, f * fs, fs, fs);
                g.setColour(theme.muted); g.setFont(font(26.0f));
                g.drawText(label, 104, 12, 170, 36, juce::Justification::centredLeft);
                g.setColour(theme.text); g.setFont(font(30.0f));
                g.drawText(valueText, 104, 52, 170, 42, juce::Justification::centredLeft);
            }
            else
            {
                g.drawImage(strip, 20, 10, 240, 240, 0, f * fs, fs, fs);
                g.setColour(theme.text); g.setFont(font(40.0f));
                g.drawText(valueText, 0, 252, 280, 52, juce::Justification::centred);
            }
        }
        else
        {
            g.setColour(theme.muted); g.setFont(font(24.0f));
            g.drawText(label, 15, 8, 160, 34, juce::Justification::centredLeft);
            g.setColour(theme.text); g.setFont(font(26.0f));
            g.drawText(valueText, 100, 8, 163, 34, juce::Justification::centredRight);
            juce::Rectangle<float> tr(15.0f, 60.0f, 248.0f, 24.0f);
            g.setColour(theme.track); g.fillRoundedRectangle(tr, 6.0f);
            g.setColour(theme.accent);
            if (kind == Kind::BipolarFader)
            {
                const float cx = tr.getCentreX(), x = tr.getX() + v * tr.getWidth();
                g.fillRoundedRectangle(juce::Rectangle<float>(juce::jmin(cx, x), tr.getY(), std::abs(x - cx) + 2.0f, tr.getHeight()), 6.0f);
                g.setColour(theme.muted.withAlpha(0.6f)); g.fillRect(cx - 1.0f, tr.getY() - 4.0f, 2.0f, tr.getHeight() + 8.0f);
            }
            else
                g.fillRoundedRectangle(tr.withWidth(juce::jmax(12.0f, v * tr.getWidth())), 6.0f);
        }
    }

    // ---- mouse: knobs drag vertically, faders horizontally; choices also open a menu ------
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (isChoice() && (kind == Kind::Knob) && !e.mods.isPopupMenu())
        {
            choiceDragged = false;
        }
        startValue = param.getValue();
        attachment.beginGesture();
        if (kind == Kind::Fader || kind == Kind::BipolarFader) setFromFaderX(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const float s = designScale();
        if (kind == Kind::Fader || kind == Kind::BipolarFader) { setFromFaderX(e); return; }
        const float range = (kind == Kind::BigKnob ? 300.0f : 220.0f) * s * (e.mods.isShiftDown() ? 5.0f : 1.0f);
        const float dy = (float)(e.getDistanceFromDragStartY() - e.getDistanceFromDragStartX() * 0) / range;
        if (std::abs(e.getDistanceFromDragStartY()) > 3) choiceDragged = true;
        setNorm(startValue - dy);
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        attachment.endGesture();
        if (isChoice() && !choiceDragged) showChoiceMenu();
    }
    void mouseDoubleClick(const juce::MouseEvent&) override
    {
        if (!isChoice()) attachment.setValueAsCompleteGesture(param.convertFrom0to1(param.getDefaultValue()));
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        const float step = isChoice() ? (w.deltaY > 0 ? 1.0f : -1.0f) * stepSize() : w.deltaY * 0.05f;
        attachment.setValueAsCompleteGesture(param.convertFrom0to1(juce::jlimit(0.0f, 1.0f, param.getValue() + step)));
    }

private:
    bool isChoice() const { return param.getNormalisableRange().interval > 0.0f; }
    float stepSize() const { return param.getNormalisableRange().interval; }
    void setNorm(float n) { attachment.setValueAsPartOfGesture(param.convertFrom0to1(juce::jlimit(0.0f, 1.0f, n))); }
    void setFromFaderX(const juce::MouseEvent& e)
    {
        const float s = designScale();
        const float x = (float)e.x / s;
        float n = (x - 15.0f) / 248.0f;
        if (kind == Kind::BipolarFader && std::abs(n - 0.5f) < 0.02f) n = 0.5f;   // snap to centre
        setNorm(n);
    }
    void showChoiceMenu()
    {
        juce::PopupMenu m;
        const int n = juce::roundToInt(1.0f / stepSize()) + 1;
        for (int i = 0; i < n; ++i)
        {
            const float norm = (float)i / (float)(n - 1);
            m.addItem(i + 1, param.getText(norm, 64), true, std::abs(norm - param.getValue()) < 1.0e-3f);
        }
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this), [this, n](int r) {
            if (r > 0) attachment.setValueAsCompleteGesture(param.convertFrom0to1((float)(r - 1) / (float)(n - 1)));
        });
    }

    juce::RangedAudioParameter& param;
    Kind kind;
    const Theme& theme;
    juce::Image strip;
    int frames;
    juce::String label;
    juce::ParameterAttachment attachment;
    float startValue = 0.0f;
    bool choiceDragged = false;
};

// ---------------------------------------------------------------------------------------
// Preset selector: name with arrows; click the name for the full list.
class ProgramSelector : public juce::Component
{
public:
    ProgramSelector(juce::AudioProcessor& p, const Theme& t) : proc(p), theme(t) {}
    std::function<float()> designScale = [] { return 1.0f; };

    void paint(juce::Graphics& g) override
    {
        g.addTransform(juce::AffineTransform::scale(designScale()));
        auto font = [this](float h) { return juce::Font(juce::FontOptions(theme.font).withHeight(h)); };
        g.setColour(theme.muted); g.setFont(font(24.0f));
        g.drawText("PRESET", 15, 8, 100, 34, juce::Justification::centredLeft);
        g.setColour(theme.accent); g.setFont(font(34.0f));
        g.drawText("<", 120, 4, 40, 40, juce::Justification::centred);
        g.drawText(">", 170, 4, 40, 40, juce::Justification::centred);
        g.setColour(theme.text); g.setFont(font(32.0f));
        g.drawFittedText(proc.getProgramName(proc.getCurrentProgram()), 15, 50, w - 20, 44, juce::Justification::centredLeft, 1, 0.8f);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        const float x = (float)e.x / designScale();
        const int n = proc.getNumPrograms(), cur = proc.getCurrentProgram();
        const float y = (float)e.y / designScale();
        if (y < 46 && x >= 120 && x < 165) { proc.setCurrentProgram((cur + n - 1) % n); repaint(); return; }
        if (y < 46 && x >= 165 && x < 215) { proc.setCurrentProgram((cur + 1) % n); repaint(); return; }
        juce::PopupMenu m;
        for (int i = 0; i < n; ++i) m.addItem(i + 1, proc.getProgramName(i), true, i == cur);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this), [this](int r) {
            if (r > 0) { proc.setCurrentProgram(r - 1); repaint(); }
        });
    }
    int w = 598;   // design width

private:
    juce::AudioProcessor& proc;
    const Theme& theme;
};

// ---------------------------------------------------------------------------------------
class DbergEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    static constexpr int kW = 1280, kH = 628;

    DbergEditor(juce::AudioProcessor& p, juce::Image background, Theme t)
        : juce::AudioProcessorEditor(p), bg(std::move(background)), theme(std::move(t))
    {
        setResizable(true, true);
        setResizeLimits(640, 314, 1920, 942);
        if (auto* c = getConstrainer()) c->setFixedAspectRatio((double)kW / (double)kH);
        setSize(960, 471);
        startTimerHz(15);
    }

    const Theme& getTheme() const { return theme; }

    void addControl(std::unique_ptr<ParamControl> c, juce::Rectangle<int> designBounds)
    {
        c->designScale = [this] { return scale(); };
        addAndMakeVisible(*c);
        items.push_back({ c.get(), designBounds });
        owned.push_back(std::move(c));
        resized();
    }
    void addProgramSelector(juce::Rectangle<int> designBounds)
    {
        selector = std::make_unique<ProgramSelector>(processor, theme);
        selector->w = designBounds.getWidth();
        selector->designScale = [this] { return scale(); };
        addAndMakeVisible(*selector);
        items.push_back({ selector.get(), designBounds });
        resized();
    }

    void paint(juce::Graphics& g) override
    {
        g.drawImage(bg, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
    }
    void resized() override
    {
        const float s = scale();
        for (auto& it : items)
            it.comp->setBounds(juce::Rectangle<float>((float)it.design.getX() * s, (float)it.design.getY() * s,
                                                      (float)it.design.getWidth() * s, (float)it.design.getHeight() * s).toNearestInt());
    }

private:
    float scale() const { return (float)getWidth() / (float)kW; }
    void timerCallback() override { if (selector) selector->repaint(); }   // program changes from the host

    struct Item { juce::Component* comp; juce::Rectangle<int> design; };
    juce::Image bg;
    Theme theme;
    std::vector<Item> items;
    std::vector<std::unique_ptr<ParamControl>> owned;
    std::unique_ptr<ProgramSelector> selector;
};

} // namespace dberg
