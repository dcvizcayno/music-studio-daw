#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "MrAmpView.h"
#include "MrAutoPitchView.h"
#include "MrBritieView.h"
#include "MrMachinistView.h"
#include "MrBossView.h"
#include "MrFabPiView.h"
#include "MrSootherView.h"
#include "MrVocalStudioView.h"
#include "MrComperoView.h"
#include "MrDenoiseView.h"
#include "MrDiodeCrushView.h"
#include "MrDoublerView.h"
#include "MrFlangerView.h"
#include "MrGlueView.h"
#include "MrGranularView.h"
#include "MrMuCompView.h"
#include "MrMultiCompView.h"
#include "MrOssView.h"
#include "MrPoorManTecView.h"
#include "MrSolidEqView.h"
#include "MrSpectralDelayView.h"
#include "MrTapeView.h"
#include "MrToneEqView.h"
#include "MrToneShaperView.h"
#include "MrTremoloView.h"
#include "MrTunerView.h"
#include "MrUtilityView.h"
#include "MrVocalRiderView.h"
#include "StudioEqView.h"

#include <map>

namespace ms::app
{
    using namespace ui;

    struct EffectEditor::Cell final : public juce::Component
    {
        Cell (EffectEditor& o, int idx, const dsp::ParamSpec& s)
            : owner (o), index (idx), spec (s), knob (s.min, s.max, s.defaultValue), toggle (s.name, colour::accent)
        {
            if (dsp::choiceCount (spec) > 0)
            {
                for (int i = 0; i < dsp::choiceCount (spec); ++i)
                    choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                choice.setTooltip (spec.name);
                choice.onChange = [this]
                {
                    const auto next = static_cast<float> (choice.getSelectedId() - 1);
                    if (next >= 0.0f)
                        owner.edit ([this, next] (model::Effect& e) { e.params[spec.id] = next; }, true);
                };
                addAndMakeVisible (choice);
            }
            else if (spec.toggle)
            {
                toggle.setClickingTogglesState (false);
                toggle.onClick = [this]
                {
                    const auto next = toggle.getToggleState() ? 0.0f : 1.0f;
                    owner.edit ([this, next] (model::Effect& e) { e.params[spec.id] = next; }, true);
                };
                addAndMakeVisible (toggle);
            }
            else
            {
                if (spec.logarithmic && spec.min > 0.0f)
                    knob.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                knob.setTooltip (juce::String (spec.name) + " (double-click resets)");
                knob.onDragStart = [this]
                {
                    owner.studio.checkpoint();
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, true);
                };
                knob.onDragEnd = [this]
                {
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, false);
                };
                knob.onValueChange = [this]
                {
                    const auto v = static_cast<float> (knob.getValue());
                    owner.edit ([this, v] (model::Effect& e) { e.params[spec.id] = v; }, false);
                    repaint();
                };
                addAndMakeVisible (knob);
            }
        }

        void setValue (float v)
        {
            if (dsp::choiceCount (spec) > 0)
                choice.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
            else if (spec.toggle)
                toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
            else if (! knob.isMouseButtonDown())
                knob.setValue (v, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (spec.name, r.removeFromTop (16), juce::Justification::centred, true);
            if (! spec.toggle && dsp::choiceCount (spec) == 0)
            {
                g.setColour (colour::text);
                g.setFont (monoFont (type::caption));
                g.drawText (formatValue (spec, knob.getValue()), r.removeFromBottom (16), juce::Justification::centred, true);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromTop (18);
            r.removeFromBottom (18);
            if (dsp::choiceCount (spec) > 0)
                choice.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 8, 104), 26));
            else if (spec.toggle)
                toggle.setBounds (r.withSizeKeepingCentre (56, 24));
            else
                knob.setBounds (r.withSizeKeepingCentre (52, 52));
        }

        EffectEditor& owner;
        int index;
        dsp::ParamSpec spec;
        Knob knob;
        PillToggle toggle;
        juce::ComboBox choice;
    };

    // ---------------------------------------------------------------------------------
    EffectEditor::EffectEditor (Studio& s, model::Id id) : studio (s), effectId (id), fxType (dsp::EffectType::eq)
    {
        if (auto* e = effect())
            if (const auto t = dsp::effectTypeFromString (e->type))
                fxType = *t;

        const auto& specs = dsp::paramSpecs (fxType);
        for (size_t i = 0; i < specs.size(); ++i)
            addAndMakeVisible (cells.add (new Cell (*this, static_cast<int> (i), specs[i])));

        onButton.setTooltip ("Turn the effect on or off (bypass)");
        onButton.setClickingTogglesState (false);
        onButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (onButton);
        presetsButton.setTooltip (EffectPresetView::hasBuiltInPresets (fxType) ? "Browse presets, hear them, and save your own"
                                                                               : "Your saved presets for this effect, and Save as preset");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        hasReduction = fxType == dsp::EffectType::compressor || fxType == dsp::EffectType::gate || fxType == dsp::EffectType::limiter
                    || fxType == dsp::EffectType::deEsser || fxType == dsp::EffectType::softClipper
                    || fxType == dsp::EffectType::fetCompressor || fxType == dsp::EffectType::optoLeveler
                    || fxType == dsp::EffectType::mrMuComp
                    || fxType == dsp::EffectType::mrDiodeCrush
                    || fxType == dsp::EffectType::mrCompero
                    || fxType == dsp::EffectType::mrOss
                    || fxType == dsp::EffectType::mrBritie
                    || fxType == dsp::EffectType::spaceReverb || fxType == dsp::EffectType::echoDelay;   // duck depth
        if (dsp::supportsSidechain (fxType))
        {
            keyBox.setTooltip ("Sidechain: the channel whose level drives this effect");
            keyBox.onChange = [this]
            {
                const auto key = keyBox.getSelectedId() - 1;
                edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
            };
            addAndMakeVisible (keyBox);
        }

        const auto rows = (static_cast<int> (specs.size()) + columns - 1) / columns;
        const auto footer = (dsp::supportsSidechain (fxType) || hasReduction) ? 44 : 8;
        setSize (pad * 2 + columns * cellWidth, headerHeight + rows * cellHeight + footer + pad);

        studio.addListener (this);
        refresh();
        if (hasReduction)
            startTimerHz (30);
    }

    EffectEditor::~EffectEditor()
    {
        studio.removeListener (this);
    }

    namespace
    {
        struct WindowResizeSpec
        {
            bool resizable = false;
            int minWidth = 0, minHeight = 0, maxWidth = 4096, maxHeight = 4096;
            double fixedAspect = 0.0;
            int scaleBaseWidth = 0, scaleBaseHeight = 0;
        };

        /** Constrains the *content* area of a DocumentWindow (excluding native OS title bar and
            window frame) to a fixed aspect ratio and min/max size (ADR-0124). Using JUCE's default
            setFixedAspectRatio on a native-title-bar DocumentWindow counts the OS title bar as part
            of the aspect height and slices the bottom off compact horizontal editors like MrTone EQ. */
        class ContentAspectConstrainer final : public juce::ComponentBoundsConstrainer
        {
        public:
            explicit ContentAspectConstrainer (juce::DocumentWindow& w) : window (w) {}

            void checkBounds (juce::Rectangle<int>& bounds, const juce::Rectangle<int>& prev,
                              const juce::Rectangle<int>& limits,
                              bool isTop, bool isLeft, bool isBottom, bool isRight) override
            {
                const auto peerFrame = window.getPeer() != nullptr ? window.getPeer()->getFrameSize() : juce::BorderSize<int>();
                const auto contentBorder = window.getContentComponentBorder();
                const juce::BorderSize<int> frame (peerFrame.getTop() + contentBorder.getTop(),
                                                   peerFrame.getLeft() + contentBorder.getLeft(),
                                                   peerFrame.getBottom() + contentBorder.getBottom(),
                                                   peerFrame.getRight() + contentBorder.getRight());
                auto inner = frame.subtractedFrom (bounds);
                const auto innerPrev = frame.subtractedFrom (prev);
                const auto innerLimits = frame.subtractedFrom (limits);
                juce::ComponentBoundsConstrainer::checkBounds (inner, innerPrev, innerLimits, isTop, isLeft, isBottom, isRight);
                bounds = frame.addedTo (inner);
            }

        private:
            juce::DocumentWindow& window;
        };

        /** A built-in effect's editor window (ADR-0088). It remembers where it was in the effect,
            and for scalable editors (ADR-0123) remembers its GUI scale too, so the song reopens it
            at the same place and size and duplicating the effect carries the scale over. */
        class EffectWindow final : public juce::DocumentWindow
        {
        public:
            EffectWindow (Studio& s, model::Id id, const juce::String& title, std::unique_ptr<juce::Component> content, WindowResizeSpec spec)
                : juce::DocumentWindow (title, colour::panel, juce::DocumentWindow::closeButton),
                  studio (s), effectId (id), resizeSpec (spec), aspectConstrainer (*this)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (resizeSpec.resizable, false);
                if (resizeSpec.resizable)
                {
                    if (resizeSpec.fixedAspect > 0.0)
                    {
                        aspectConstrainer.setSizeLimits (resizeSpec.minWidth, resizeSpec.minHeight, resizeSpec.maxWidth, resizeSpec.maxHeight);
                        aspectConstrainer.setFixedAspectRatio (resizeSpec.fixedAspect);
                        setConstrainer (&aspectConstrainer);
                    }
                    else
                        setResizeLimits (resizeSpec.minWidth, resizeSpec.minHeight, resizeSpec.maxWidth, resizeSpec.maxHeight);
                }
                setAlwaysOnTop (true);
            }

            void applyScale (float scale)
            {
                if (resizeSpec.scaleBaseWidth <= 0 || resizeSpec.scaleBaseHeight <= 0)
                    return;
                const float clamped = MrToneEqView::clampScale (scale);
                const int w = juce::roundToInt (static_cast<float> (resizeSpec.scaleBaseWidth) * clamped);
                const int h = juce::roundToInt (static_cast<float> (resizeSpec.scaleBaseHeight) * clamped);
                applyingScale = true;
                const auto border = getContentComponentBorder();
                setSize (w + border.getLeftAndRight(), h + border.getTopAndBottom());
                applyingScale = false;
                if (auto* e = studio.project().findEffect (effectId))
                    e->windowScale = clamped;   // a view size: no undo step
            }

            void closeButtonPressed() override;
            void moved() override
            {
                juce::DocumentWindow::moved();
                if (auto* e = studio.project().findEffect (effectId); e != nullptr && isVisible())
                {
                    e->windowX = getX();   // a view position: no undo step
                    e->windowY = getY();
                }
            }

            void resized() override
            {
                juce::DocumentWindow::resized();
                if (applyingScale || resizeSpec.scaleBaseWidth <= 0 || ! isVisible())
                    return;
                if (auto* content = getContentComponent())
                    if (auto* e = studio.project().findEffect (effectId))
                        e->windowScale = MrToneEqView::clampScale (static_cast<float> (content->getWidth()) / static_cast<float> (resizeSpec.scaleBaseWidth));
            }

            Studio& studio;
            const model::Id effectId;
            const WindowResizeSpec resizeSpec;
            ContentAspectConstrainer aspectConstrainer;
            bool applyingScale = false;
        };

        std::map<model::Id, std::unique_ptr<EffectWindow>>& effectWindows()
        {
            static std::map<model::Id, std::unique_ptr<EffectWindow>> w;
            return w;
        }

        /** Takes a window out of the list and deletes it after the current callback. */
        void closeLater (model::Id id)
        {
            EffectPresetView::close (id);
            auto& all = effectWindows();
            const auto it = all.find (id);
            if (it == all.end())
                return;
            auto owned = std::shared_ptr<EffectWindow> (it->second.release());
            all.erase (it);
            owned->setVisible (false);
            juce::MessageManager::callAsync ([owned] {});
        }

        void EffectWindow::closeButtonPressed() { closeLater (effectId); }
    }

    void EffectEditor::open (Studio& studio, model::Id effectId, juce::Component& anchor)
    {
        int ch = -1;
        const auto* e = studio.project().findEffect (effectId, &ch);
        if (e == nullptr)
            return;
        if (e->isPlugin())
        {
            const juce::File pluginFile (juce::String::fromUTF8 (e->pluginPath.c_str()));
            showPluginEditor (studio.player().effectPlugin (effectId), pluginFile.getFileNameWithoutExtension(), &studio, pluginFile.getFullPathName());
            return;
        }
        const auto type = dsp::effectTypeFromString (e->type);
        if (! type)
            return;
        auto& all = effectWindows();
        if (const auto it = all.find (effectId); it != all.end())
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return;
        }
        const auto& mixer = studio.project().mixer;
        const auto where = ch == 0 ? juce::String ("Master")
                                   : "Ch " + juce::String (ch) + (ch > 0 && ch < static_cast<int> (mixer.size())
                                                                      ? "  " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()) : juce::String());
        const auto wx = e->windowX, wy = e->windowY;
        const auto savedScale = e->windowScale;
        // Studio EQ opens its curve window (ADR-0107), MrTone EQ its scalable Baxandall editor
        // (ADR-0123), and every other built-in effect its parameter card.
        std::unique_ptr<juce::Component> content;
        WindowResizeSpec resizeSpec;
        std::function<void (EffectWindow*)> bindScaleCallback;
        auto makeScalable = [&] (auto viewPtr)
        {
            using ViewT = typename decltype (viewPtr)::element_type;
            auto* raw = viewPtr.get();
            const float initialScale = savedScale > 0.0f ? ViewT::clampScale (savedScale) : ViewT::loadDefaultScale();
            raw->setSize (juce::roundToInt (static_cast<float> (ViewT::baseWidth) * initialScale),
                          juce::roundToInt (static_cast<float> (ViewT::baseHeight) * initialScale));
            content = std::move (viewPtr);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = juce::roundToInt (static_cast<float> (ViewT::baseWidth) * ViewT::minScale);
            resizeSpec.minHeight = juce::roundToInt (static_cast<float> (ViewT::baseHeight) * ViewT::minScale);
            resizeSpec.maxWidth = juce::roundToInt (static_cast<float> (ViewT::baseWidth) * ViewT::maxScale);
            resizeSpec.maxHeight = juce::roundToInt (static_cast<float> (ViewT::baseHeight) * ViewT::maxScale);
            resizeSpec.fixedAspect = static_cast<double> (ViewT::baseWidth) / static_cast<double> (ViewT::baseHeight);
            resizeSpec.scaleBaseWidth = ViewT::baseWidth;
            resizeSpec.scaleBaseHeight = ViewT::baseHeight;
            bindScaleCallback = [raw] (EffectWindow* winPtr)
            {
                raw->onScaleRequested = [winPtr] (float sc) { winPtr->applyScale (sc); };
            };
        };
        if (*type == dsp::EffectType::studioEq)
        {
            content = std::make_unique<StudioEqView> (studio, effectId);
            content->setSize (StudioEqView::defaultWidth, StudioEqView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = StudioEqView::minWidth;
            resizeSpec.minHeight = StudioEqView::minHeight;
        }
        else if (*type == dsp::EffectType::mrToneEq)
            makeScalable (std::make_unique<MrToneEqView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTuner)
            makeScalable (std::make_unique<MrTunerView> (studio, effectId));
        else if (*type == dsp::EffectType::mrUtility)
            makeScalable (std::make_unique<MrUtilityView> (studio, effectId));
        else if (*type == dsp::EffectType::mrGlue)
            makeScalable (std::make_unique<MrGlueView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMuComp)
            makeScalable (std::make_unique<MrMuCompView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMachinist)
            makeScalable (std::make_unique<MrMachinistView> (studio, effectId));
        else if (*type == dsp::EffectType::mrBoss)
            makeScalable (std::make_unique<MrBossView> (studio, effectId));
        else if (*type == dsp::EffectType::mrFabPi)
            makeScalable (std::make_unique<MrFabPiView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSoother)
            makeScalable (std::make_unique<MrSootherView> (studio, effectId));
        else if (*type == dsp::EffectType::mrVocalStudio)
            makeScalable (std::make_unique<MrVocalStudioView> (studio, effectId));
        else if (*type == dsp::EffectType::mrBritie)
            makeScalable (std::make_unique<MrBritieView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDiodeCrush)
            makeScalable (std::make_unique<MrDiodeCrushView> (studio, effectId));
        else if (*type == dsp::EffectType::mrCompero)
            makeScalable (std::make_unique<MrComperoView> (studio, effectId));
        else if (*type == dsp::EffectType::mrOss)
            makeScalable (std::make_unique<MrOssView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMultiComp)
            makeScalable (std::make_unique<MrMultiCompView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDoubler)
            makeScalable (std::make_unique<MrDoublerView> (studio, effectId));
        else if (*type == dsp::EffectType::mrAutoPitch)
            makeScalable (std::make_unique<MrAutoPitchView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDenoise)
            makeScalable (std::make_unique<MrDenoiseView> (studio, effectId));
        else if (*type == dsp::EffectType::mrFlanger)
            makeScalable (std::make_unique<MrFlangerView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTremolo)
            makeScalable (std::make_unique<MrTremoloView> (studio, effectId));
        else if (*type == dsp::EffectType::mrAmp)
            makeScalable (std::make_unique<MrAmpView> (studio, effectId));
        else if (*type == dsp::EffectType::mrToneShaper)
            makeScalable (std::make_unique<MrToneShaperView> (studio, effectId));
        else if (*type == dsp::EffectType::mrPoorManTec)
            makeScalable (std::make_unique<MrPoorManTecView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSolidEq)
            makeScalable (std::make_unique<MrSolidEqView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTape)
            makeScalable (std::make_unique<MrTapeView> (studio, effectId));
        else if (*type == dsp::EffectType::mrVocalRider)
            makeScalable (std::make_unique<MrVocalRiderView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSpectralDelay)
        {
            content = std::make_unique<MrSpectralDelayView> (studio, effectId);
            content->setSize (MrSpectralDelayView::defaultWidth, MrSpectralDelayView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = MrSpectralDelayView::minWidth;
            resizeSpec.minHeight = MrSpectralDelayView::minHeight;
        }
        else if (*type == dsp::EffectType::mrGranular)
        {
            content = std::make_unique<MrGranularView> (studio, effectId);
            content->setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = MrGranularView::minWidth;
            resizeSpec.minHeight = MrGranularView::minHeight;
        }
        else
            content = std::make_unique<EffectEditor> (studio, effectId);
        auto window = std::make_unique<EffectWindow> (studio, effectId, juce::String (dsp::displayName (*type)) + "  " + juce::String::charToString (0x00b7) + "  " + where,
                                                      std::move (content), resizeSpec);
        if (bindScaleCallback)
            bindScaleCallback (window.get());
        const auto area = activeMonitorArea (&anchor);
        if (wx >= 0 && wy >= 0 && area.contains (wx + 40, wy + 20))
        {
            juce::Point<int> at { wx, wy };
            // When opening a duplicated effect whose window position matches an already-open editor,
            // nudge it diagonally so both windows stay visible.
            for (const auto& [otherId, otherWin] : all)
                if (otherWin != nullptr && std::abs (otherWin->getX() - at.x) < 12 && std::abs (otherWin->getY() - at.y) < 12)
                    at += { 28, 28 };
            window->setTopLeftPosition (juce::jlimit (area.getX(), std::max (area.getX(), area.getRight() - window->getWidth()), at.x),
                                        juce::jlimit (area.getY(), std::max (area.getY(), area.getBottom() - window->getHeight()), at.y));
        }
        else
            centreWindowOnActiveMonitor (*window, &anchor, static_cast<int> (all.size()));
        window->setVisible (true);
        window->toFront (true);
        all[effectId] = std::move (window);
    }

    void EffectEditor::close (model::Id effectId)
    {
        closeLater (effectId);
    }

    void EffectEditor::closeAll()
    {
        EffectPresetView::closeAll();
        effectWindows().clear();
    }

    std::vector<model::Id> EffectEditor::openEffects()
    {
        std::vector<model::Id> out;
        for (const auto& [id, w] : effectWindows())
            out.push_back (id);
        return out;
    }

    model::Effect* EffectEditor::effect() { return studio.project().findEffect (effectId); }

    int EffectEditor::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void EffectEditor::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())   // the checkpoint may have copied the song; look the effect up again
            fn (*e);
        studio.changed();
    }

    void EffectEditor::refresh()
    {
        auto* e = effect();
        if (e == nullptr)
        {
            // The effect is gone (removed, or undone): its window goes too.
            juce::MessageManager::callAsync ([id = effectId] { closeLater (id); });
            return;
        }
        for (auto* c : cells)
        {
            const auto it = e->params.find (c->spec.id);
            c->setValue (it != e->params.end() ? it->second : c->spec.defaultValue);
        }
        onButton.setToggleState (! e->bypassed, juce::dontSendNotification);

        if (dsp::supportsSidechain (fxType))
        {
            keyBox.clear (juce::dontSendNotification);
            keyBox.addItem ("Key: itself", 1);
            const auto& mixer = studio.project().mixer;
            const auto ch = channel();
            for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
            {
                if (c == ch)
                    continue;
                auto test = studio.project();
                if (auto* t = test.findEffect (effectId)) t->sidechain = -1;
                keyBox.addItem ("Key: " + juce::String (c) + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str()), c + 1);
                keyBox.setItemEnabled (c + 1, ch > 0 && test.canRoute (c, ch));
            }
            keyBox.setSelectedId (e->sidechain > 0 ? e->sidechain + 1 : 1, juce::dontSendNotification);
        }
        repaint();
    }

    void EffectEditor::projectChanged() { refresh(); }

    void EffectEditor::timerCallback()
    {
        // Knobs follow their automation while it plays.
        if (const auto ch = channel(); ch >= 0)
            for (auto* c : cells)
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, c->spec.id))
                    c->setValue (*v);

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto now = fx->gainReductionDb();
            reductionDb = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.2f;
        }
        else
            reductionDb = 0.0f;
        repaint (0, getHeight() - 40, getWidth(), 40);
    }

    juce::String EffectEditor::formatValue (const dsp::ParamSpec& s, double v)
    {
        if (dsp::choiceCount (s) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (s, static_cast<float> (v)).c_str());
        const juce::String unit (s.unit);
        if (unit == "s")
            return juce::String (v, v < 10.0 ? 2 : 1) + " s";
        if (unit == "%")
            return juce::String (juce::roundToInt (v * 100.0)) + "%";
        if (unit == "Hz")
            return v >= 1000.0 ? juce::String (v / 1000.0, v >= 10000.0 ? 1 : 2) + " kHz"
                 : v < 10.0 ? juce::String (v, 2) + " Hz" : juce::String (juce::roundToInt (v)) + " Hz";
        if (unit == "ms")
            return juce::String (v, v < 10.0 ? 1 : 0) + " ms";
        if (unit == "dB")
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        if (unit == "st")
            return (std::round (v) > 0.0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " st";
        if (unit == "ct")
            return (v > 0.5 ? "+" : "") + juce::String (juce::roundToInt (v)) + " ct";
        if (unit == ":1")
            return juce::String (v, 1) + ":1";
        if (unit == "beats")
        {
            static const std::pair<double, const char*> names[] = { { 0.0625, "1/64" }, { 0.125, "1/32" }, { 0.25, "1/16" }, { 0.375, "1/16 dot" },
                                                                    { 0.5, "1/8" }, { 0.75, "1/8 dot" }, { 1.0, "1/4" }, { 1.5, "1/4 dot" }, { 2.0, "1/2" } };
            for (const auto& [beats, name] : names)
                if (std::abs (v - beats) < 0.01)
                    return name;
            return juce::String (v, 2) + " beats";
        }
        return juce::String (v, 2);
    }

    void EffectEditor::paint (juce::Graphics& g)
    {
        if (findParentComponentOfClass<juce::CallOutBox>() == nullptr)
        {
            // Docked or captured outside a call-out: draw our own card.
            g.setColour (colour::raised);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radius);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), size::radius, 1.0f);
        }
        auto r = getLocalBounds().reduced (pad, 12);
        auto header = r.removeFromTop (headerHeight - 12);
        g.setColour (colour::text);
        g.setFont (displayFont (22.0f));
        g.drawFittedText (dsp::displayName (fxType), header.removeFromTop (26).withTrimmedRight (150), juce::Justification::centredLeft, 1, 0.7f);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText (dsp::describe (fxType), header, juce::Justification::centredLeft, true);

        if (hasReduction)
        {
            auto bar = getLocalBounds().reduced (pad, 0).removeFromBottom (pad + 16).removeFromTop (16);
            if (dsp::supportsSidechain (fxType))
                bar = bar.withTrimmedLeft (bar.getWidth() / 2 + 8);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText ("GR " + juce::String (reductionDb, 1) + " dB", bar.removeFromLeft (80), juce::Justification::centredLeft);
            const auto track = bar.toFloat().reduced (0.0f, 5.0f);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (track, 3.0f);
            const auto amount = juce::jlimit (0.0f, 1.0f, -reductionDb / 24.0f);
            g.setColour (colour::warning);
            g.fillRoundedRectangle (track.withLeft (track.getRight() - track.getWidth() * amount), 3.0f);
        }
    }

    void EffectEditor::resized()
    {
        onButton.setBounds (getWidth() - pad - 56, 14, 56, 24);
        presetsButton.setBounds (onButton.getX() - 76, 14, 70, 24);
        auto grid = getLocalBounds().reduced (pad, 0).withTrimmedTop (headerHeight);
        for (int i = 0; i < cells.size(); ++i)
            cells[i]->setBounds (grid.getX() + (i % columns) * cellWidth, grid.getY() + (i / columns) * cellHeight, cellWidth, cellHeight);
        if (dsp::supportsSidechain (fxType))
        {
            auto footer = getLocalBounds().reduced (pad, 0).removeFromBottom (pad + 24).removeFromTop (24);
            keyBox.setBounds (footer.removeFromLeft (footer.getWidth() / 2));
        }
    }
}
