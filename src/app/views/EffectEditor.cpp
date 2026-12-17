#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"
#include <ms/dsp/BuiltInPresets.h>
#include "MrAmpView.h"
#include "MrAutoPitchView.h"
#include "MrBritieView.h"
#include "MrMachinistView.h"
#include "MrBossView.h"
#include "MrLovendorView.h"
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
            : owner (o), index (idx), spec (s), knob (s.min, s.max, s.defaultValue, colour::accent), toggle ("On", "Off", colour::accent)
        {
            if (dsp::choiceCount (spec) > 0)
            {
                for (int i = 0; i < dsp::choiceCount (spec); ++i)
                    choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                choice.setTitle (spec.name);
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
                toggle.setTitle (spec.name);
                toggle.setTooltip (juce::String (spec.name) + " (Space or Enter toggles)");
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
                knob.setTitle (spec.name);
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
                    owner.repaint();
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
            const float s = owner.currentScale();
            auto r = getLocalBounds();
            const int labelH = std::max (14, juce::roundToInt (20.0f * s));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * s, 9.5f, 16.0f), Weight::semibold));
            g.drawText (spec.name, r.removeFromTop (labelH), juce::Justification::centred, true);

            if (! spec.toggle && dsp::choiceCount (spec) == 0)
            {
                const int pillH = std::max (16, juce::roundToInt (24.0f * s));
                PluginChrome::paintKnobReadout (g, r.removeFromBottom (pillH), formatValue (spec, knob.getValue()), s);
            }
        }

        void resized() override
        {
            const float s = owner.currentScale();
            auto r = getLocalBounds();
            r.removeFromTop (std::max (14, juce::roundToInt (20.0f * s)));
            r.removeFromBottom (std::max (16, juce::roundToInt (24.0f * s)));
            if (dsp::choiceCount (spec) > 0)
                choice.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 8, juce::roundToInt (120.0f * s)),
                                                           std::clamp (juce::roundToInt (28.0f * s), 20, 34)));
            else if (spec.toggle)
                toggle.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 6, juce::roundToInt (86.0f * s)),
                                                           std::clamp (juce::roundToInt (26.0f * s), 18, 32)));
            else
            {
                const int d = std::max (36, std::min (std::min (r.getWidth(), r.getHeight()) - 2, juce::roundToInt (74.0f * s)));
                knob.setBounds (r.withSizeKeepingCentre (d, d));
            }
        }

        EffectEditor& owner;
        int index;
        dsp::ParamSpec spec;
        Knob knob;
        PillSwitch toggle;
        juce::ComboBox choice;
    };

    // ---------------------------------------------------------------------------------
    EffectEditor::EffectEditor (Studio& s, model::Id id) : studio (s), effectId (id), fxType (dsp::EffectType::eq)
    {
        if (auto* e = effect())
            if (const auto t = dsp::effectTypeFromString (e->type))
                fxType = *t;

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, fxType, standardWidth, standardHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->attachToHost();

        const auto& specs = dsp::paramSpecs (fxType);
        const auto primaryIdx = PluginChrome::primaryParamIndices (fxType);
        for (size_t idx : primaryIdx)
            if (idx < specs.size())
                addAndMakeVisible (cells.add (new Cell (*this, static_cast<int> (idx), specs[idx])));

        hasReduction = fxType == dsp::EffectType::compressor || fxType == dsp::EffectType::gate || fxType == dsp::EffectType::limiter
                    || fxType == dsp::EffectType::deEsser || fxType == dsp::EffectType::softClipper
                    || fxType == dsp::EffectType::fetCompressor || fxType == dsp::EffectType::optoLeveler
                    || fxType == dsp::EffectType::spaceReverb || fxType == dsp::EffectType::echoDelay;

        baseWidth = standardWidth;
        baseHeight = standardHeight;
        setSize (baseWidth, baseHeight);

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
        else if (*type == dsp::EffectType::mrLovendor)
            makeScalable (std::make_unique<MrLovendorView> (studio, effectId));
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
        {
            auto ed = std::make_unique<EffectEditor> (studio, effectId);
            auto* raw = ed.get();
            const int bw = raw->getWidth(), bh = raw->getHeight();
            const float initialScale = savedScale > 0.0f ? EffectEditor::clampScale (savedScale) : EffectEditor::defaultScale;
            raw->setSize (juce::roundToInt (static_cast<float> (bw) * initialScale),
                          juce::roundToInt (static_cast<float> (bh) * initialScale));
            content = std::move (ed);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = juce::roundToInt (static_cast<float> (bw) * EffectEditor::minScale);
            resizeSpec.minHeight = juce::roundToInt (static_cast<float> (bh) * EffectEditor::minScale);
            resizeSpec.maxWidth = juce::roundToInt (static_cast<float> (bw) * EffectEditor::maxScale);
            resizeSpec.maxHeight = juce::roundToInt (static_cast<float> (bh) * EffectEditor::maxScale);
            resizeSpec.fixedAspect = static_cast<double> (bw) / static_cast<double> (std::max (1, bh));
            resizeSpec.scaleBaseWidth = bw;
            resizeSpec.scaleBaseHeight = bh;
            bindScaleCallback = [raw] (EffectWindow* winPtr)
            {
                raw->onScaleRequested = [winPtr] (float sc) { winPtr->applyScale (sc); };
            };
        }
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

    float EffectEditor::readParam (const char* id, float fallback) const
    {
        if (const auto* e = studio.project().findEffect (effectId))
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
        return fallback;
    }

    void EffectEditor::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void EffectEditor::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void EffectEditor::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int EffectEditor::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void EffectEditor::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool EffectEditor::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int EffectEditor::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String EffectEditor::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void EffectEditor::lookAndFeelChanged()
    {
        repaint();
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
            juce::MessageManager::callAsync ([id = effectId] { closeLater (id); });
            return;
        }
        for (auto* c : cells)
        {
            const auto it = e->params.find (c->spec.id);
            c->setValue (it != e->params.end() ? it->second : c->spec.defaultValue);
        }
        if (chrome != nullptr)
            chrome->refreshFromModel();
        repaint();
    }

    void EffectEditor::projectChanged() { refresh(); }

    void EffectEditor::timerCallback()
    {
        if (const auto ch = channel(); ch >= 0)
            for (auto* c : cells)
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, c->spec.id))
                    c->setValue (*v);

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto now = fx->gainReductionDb();
            if (setup::reducedMotionEnabled())
                reductionDb = now;
            else
                reductionDb = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.2f;
        }
        else
            reductionDb = 0.0f;

        if (chrome != nullptr)
            repaint (chrome->upperDeckArea (getLocalBounds(), uiScale));
    }

    juce::String EffectEditor::formatValue (const dsp::ParamSpec& s, double v)
    {
        return PluginChrome::formatParamValue (s, v);
    }

    // ---------------------------------------------------------------------- Parameter-driven DSP visualizations
    void EffectEditor::paintEqVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float lowCut = readParam ("lowCut", 20.0f);
        const float lowGain = readParam ("lowGain", 0.0f);
        const float midFreq = readParam ("midFreq", 1000.0f);
        const float midGain = readParam ("midGain", 0.0f);
        const float midQ = readParam ("midQ", 1.0f);
        const float highGain = readParam ("highGain", 0.0f);
        const float highCut = readParam ("highCut", 20000.0f);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("FREQUENCY RESPONSE  (20 Hz - 20 kHz)", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText ("Mid Q: " + juce::String (midQ, 2), hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        auto plot = inner.withTrimmedLeft (34.0f * s).withTrimmedRight (10.0f * s).withTrimmedBottom (18.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        auto freqToX = [&] (double hz) -> float
        {
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return plot.getX() + static_cast<float> (norm) * plot.getWidth();
        };
        auto dbToY = [&] (double db) -> float
        {
            const double norm = 0.5 - std::clamp (db, -18.0, 18.0) / 36.0;
            return plot.getY() + static_cast<float> (norm) * plot.getHeight();
        };

        // dB grid lines
        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        for (double db : { 12.0, 6.0, 0.0, -6.0, -12.0 })
        {
            const float y = dbToY (db);
            g.setColour (std::abs (db) < 0.1 ? colour::lineStrong : colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 1.0f, plot.getRight() - 1.0f);
            g.setColour (colour::textFaint);
            const juce::String lbl = (db > 0 ? "+" : "") + juce::String (static_cast<int> (db));
            g.drawText (lbl, juce::Rectangle<float> (inner.getX(), y - 7.0f * s, 30.0f * s, 14.0f * s), juce::Justification::centredRight);
        }

        // Frequency vertical grid lines
        const std::pair<double, const char*> freqs[] = {
            { 20.0, "20" }, { 100.0, "100" }, { 500.0, "500" }, { 2000.0, "2k" }, { 10000.0, "10k" }, { 20000.0, "20k" }
        };
        for (const auto& [hz, lbl] : freqs)
        {
            const float x = freqToX (hz);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY() + 1.0f, plot.getBottom() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * s, plot.getBottom() + 2.0f * s, 36.0f * s, 14.0f * s), juce::Justification::centred);
        }

        // Real computed combined biquad magnitude curve
        juce::Path curve, fill;
        const float zeroY = dbToY (0.0);
        constexpr int samples = 160;
        for (int i = 0; i <= samples; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (samples);
            const double hz = 20.0 * std::pow (1000.0, t);
            const double db = PluginChrome::computeEqMagnitudeDb (hz, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut);
            const float px = plot.getX() + static_cast<float> (t) * plot.getWidth();
            const float py = dbToY (db);
            if (i == 0)
            {
                curve.startNewSubPath (px, py);
                fill.startNewSubPath (px, zeroY);
                fill.lineTo (px, py);
            }
            else
            {
                curve.lineTo (px, py);
                fill.lineTo (px, py);
            }
        }
        fill.lineTo (plot.getRight(), zeroY);
        fill.closeSubPath();

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plot.toNearestInt());
            g.setColour (colour::accentSoft);
            g.fillPath (fill);
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Marked band dots (Low, Mid, High) stroked in colour::accent with colour::canvas fill
        auto drawBandDot = [&] (double hz, double db)
        {
            const float cx = freqToX (hz);
            const float cy = dbToY (db);
            const float r = std::clamp (5.0f * s, 3.5f, 7.0f);
            g.setColour (colour::canvas);
            g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
            g.setColour (colour::accent);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, std::max (1.5f, 2.0f * s));
        };
        drawBandDot (120.0, PluginChrome::computeEqMagnitudeDb (120.0, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
        drawBandDot (midFreq, PluginChrome::computeEqMagnitudeDb (midFreq, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
        drawBandDot (8000.0, PluginChrome::computeEqMagnitudeDb (8000.0, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
    }

    void EffectEditor::paintFilterVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float cutoff = readParam ("cutoff", 20000.0f);
        const float reso = readParam ("resonance", 0.7071f);
        const bool steep = readParam ("steep", 0.0f) >= 0.5f;

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("LOW-PASS FILTER RESPONSE", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText (steep ? "24 dB/oct" : "12 dB/oct", hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        auto plot = inner.withTrimmedLeft (34.0f * s).withTrimmedRight (10.0f * s).withTrimmedBottom (18.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        auto freqToX = [&] (double hz) -> float
        {
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return plot.getX() + static_cast<float> (norm) * plot.getWidth();
        };
        auto dbToY = [&] (double db) -> float
        {
            const double norm = (18.0 - std::clamp (db, -36.0, 18.0)) / 54.0;
            return plot.getY() + static_cast<float> (norm) * plot.getHeight();
        };

        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        for (double db : { 12.0, 0.0, -12.0, -24.0 })
        {
            const float y = dbToY (db);
            g.setColour (std::abs (db) < 0.1 ? colour::lineStrong : colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 1.0f, plot.getRight() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (juce::String (static_cast<int> (db)), juce::Rectangle<float> (inner.getX(), y - 7.0f * s, 30.0f * s, 14.0f * s), juce::Justification::centredRight);
        }

        const std::pair<double, const char*> freqs[] = {
            { 20.0, "20" }, { 100.0, "100" }, { 500.0, "500" }, { 2000.0, "2k" }, { 10000.0, "10k" }, { 20000.0, "20k" }
        };
        for (const auto& [hz, lbl] : freqs)
        {
            const float x = freqToX (hz);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY() + 1.0f, plot.getBottom() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * s, plot.getBottom() + 2.0f * s, 36.0f * s, 14.0f * s), juce::Justification::centred);
        }

        juce::Path curve;
        constexpr int samples = 160;
        for (int i = 0; i <= samples; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (samples);
            const double hz = 20.0 * std::pow (1000.0, t);
            const double db = PluginChrome::computeFilterMagnitudeDb (hz, cutoff, reso, steep);
            const float px = plot.getX() + static_cast<float> (t) * plot.getWidth();
            const float py = dbToY (db);
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plot.toNearestInt());
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const float cx = freqToX (cutoff);
        const float cy = dbToY (PluginChrome::computeFilterMagnitudeDb (cutoff, cutoff, reso, steep));
        const float r = std::clamp (5.0f * s, 3.5f, 7.0f);
        g.setColour (colour::canvas);
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.setColour (colour::accent);
        g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, 2.0f);
    }

    void EffectEditor::paintDynamicsVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        const char* title = fxType == dsp::EffectType::gate            ? "GATE TRANSFER CURVE + GAIN REDUCTION"
                          : fxType == dsp::EffectType::limiter         ? "TRUE-PEAK LIMITER CEILING + GAIN REDUCTION"
                          : fxType == dsp::EffectType::deEsser         ? "SIBILANCE DETECTOR BAND + GAIN REDUCTION"
                          : fxType == dsp::EffectType::softClipper     ? "SOFT CLIPPER TRANSFER CURVE + REDUCTION"
                          : fxType == dsp::EffectType::transientShaper ? "TRANSIENT ATTACK / SUSTAIN ENVELOPE"
                                                                       : "DYNAMICS TRANSFER CURVE + GAIN REDUCTION";
        g.drawText (title, hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        auto meterCol = inner.removeFromRight (std::max (120.0f * s, inner.getWidth() * 0.28f));
        inner.removeFromRight (12.0f * s);

        // Left: parameter-driven curve plot
        auto plot = inner;
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        // 1:1 unity reference line
        g.setColour (colour::hairline);
        g.drawLine (plot.getX() + 6.0f, plot.getBottom() - 6.0f, plot.getRight() - 6.0f, plot.getY() + 6.0f, 1.0f);

        juce::Path curve;
        constexpr int pts = 120;
        for (int i = 0; i <= pts; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (pts);
            float xNorm = t;
            float yNorm = t;
            if (fxType == dsp::EffectType::transientShaper)
            {
                const float atk = readParam ("attack", 0.0f);
                const float sus = readParam ("sustain", 0.0f);
                const float baseEnv = std::exp (-t * 4.2f) * (1.0f - std::exp (-t * 45.0f));
                const float attackBoost = std::exp (-std::pow ((t - 0.08f) / 0.07f, 2.0f)) * atk * 0.42f;
                const float sustainBoost = std::exp (-std::pow ((t - 0.45f) / 0.28f, 2.0f)) * sus * 0.32f;
                yNorm = std::clamp (baseEnv * 0.95f + attackBoost + sustainBoost, 0.02f, 0.96f);
            }
            else if (fxType == dsp::EffectType::deEsser)
            {
                const float freq = readParam ("freq", 6500.0f);
                const float range = readParam ("range", -8.0f);
                const bool wide = readParam ("wide", 0.0f) >= 0.5f;
                const double hz = 20.0 * std::pow (1000.0, static_cast<double> (t));
                const double weight = wide ? 1.0 : (1.0 / (1.0 + std::pow (static_cast<double> (freq) / std::max (20.0, hz), 4.0)));
                const double cutDb = static_cast<double> (range) * weight;
                yNorm = static_cast<float> (std::clamp (0.78 + cutDb / 30.0, 0.08, 0.92));
            }
            else
            {
                const float inDb = -60.0f + t * 60.0f;
                float outDb = inDb;
                if (fxType == dsp::EffectType::compressor)
                {
                    const float thr = readParam ("threshold", -18.0f);
                    const float ratio = std::max (1.0f, readParam ("ratio", 4.0f));
                    const float knee = std::max (0.0f, readParam ("knee", 6.0f));
                    const float makeup = readParam ("makeup", 0.0f);
                    if (knee > 0.1f && std::abs (inDb - thr) < knee * 0.5f)
                    {
                        const float diff = inDb - thr + knee * 0.5f;
                        outDb = inDb + (1.0f / ratio - 1.0f) * diff * diff / (2.0f * knee);
                    }
                    else if (inDb > thr)
                    {
                        outDb = thr + (inDb - thr) / ratio;
                    }
                    outDb += makeup;
                }
                else if (fxType == dsp::EffectType::gate)
                {
                    const float thr = readParam ("threshold", -50.0f);
                    const float range = readParam ("range", -60.0f);
                    if (inDb < thr)
                        outDb = std::max (inDb + range, thr - (thr - inDb) * 4.0f);
                }
                else if (fxType == dsp::EffectType::limiter)
                {
                    const float ceil = readParam ("ceiling", -1.0f);
                    const float gain = readParam ("gain", 0.0f);
                    outDb = std::min (ceil, inDb + gain);
                }
                else if (fxType == dsp::EffectType::softClipper)
                {
                    const float drive = readParam ("drive", 0.0f);
                    const float ceil = readParam ("ceiling", -0.3f);
                    const float soft = readParam ("softness", 0.5f);
                    const float driven = inDb + drive;
                    const float kneeStart = ceil - soft * 10.0f;
                    if (driven <= kneeStart) outDb = driven;
                    else outDb = kneeStart + (ceil - kneeStart) * std::tanh ((driven - kneeStart) / std::max (0.5f, ceil - kneeStart));
                }
                yNorm = std::clamp ((outDb + 60.0f) / 60.0f, 0.0f, 1.0f);
            }
            const float px = plot.getX() + 6.0f + xNorm * (plot.getWidth() - 12.0f);
            const float py = plot.getBottom() - 6.0f - yNorm * (plot.getHeight() - 12.0f);
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Right: live Gain Reduction meter card
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCol, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (meterCol.reduced (0.5f), 6.0f * s, 1.0f);

        auto mr = meterCol.reduced (10.0f * s, 8.0f * s);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::transientShaper ? "OUTPUT / MIX" : "GAIN REDUCTION",
                    mr.removeFromTop (16.0f * s), juce::Justification::centredLeft);

        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (20.0f * s, 13.0f, 26.0f)));
        const juce::String grText = fxType == dsp::EffectType::transientShaper
            ? PluginChrome::formatParamValue (dsp::paramSpecs (fxType)[2], readParam ("output", 0.0f))
            : (juce::String (reductionDb, 1) + " dB");
        g.drawText (grText, mr.removeFromTop (32.0f * s), juce::Justification::centredLeft);

        mr.removeFromTop (8.0f * s);
        auto bar = mr.removeFromTop (14.0f * s);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (bar, 4.0f * s);
        const float amount = juce::jlimit (0.0f, 1.0f, -reductionDb / 24.0f);
        if (amount > 0.005f)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (bar.withLeft (bar.getRight() - bar.getWidth() * amount), 4.0f * s);
        }
        mr.removeFromTop (6.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        g.drawText ("-24 dB", mr.withWidth (mr.getWidth() * 0.5f), juce::Justification::topLeft);
        g.drawText ("0 dB", mr.withLeft (mr.getCentreX()), juce::Justification::topRight);
    }

    void EffectEditor::paintAnalogVuVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::fetCompressor ? "FET GAIN REDUCTION VU + LEVELING CURVE" : "OPTO GAIN REDUCTION VU + LEVELING CURVE",
                    hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        auto vuArea = inner.removeFromRight (inner.getWidth() * 0.56f);
        inner.removeFromRight (12.0f * s);

        // Left: leveling transfer curve
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);
        g.setColour (colour::hairline);
        g.drawLine (inner.getX() + 6.0f, inner.getBottom() - 6.0f, inner.getRight() - 6.0f, inner.getY() + 6.0f, 1.0f);

        const float driveAmt = fxType == dsp::EffectType::fetCompressor
            ? (readParam ("input", 0.0f) / 36.0f)
            : (readParam ("peakReduction", 0.3f));
        const float ratioScale = fxType == dsp::EffectType::fetCompressor ? (0.35f + 0.5f * std::clamp (driveAmt, 0.0f, 1.0f)) : (0.25f + 0.55f * driveAmt);
        juce::Path lvl;
        for (int i = 0; i <= 80; ++i)
        {
            const float t = static_cast<float> (i) / 80.0f;
            const float y = t < 0.35f ? t : (0.35f + (t - 0.35f) * (1.0f - ratioScale));
            const float px = inner.getX() + 6.0f + t * (inner.getWidth() - 12.0f);
            const float py = inner.getBottom() - 6.0f - std::clamp (y, 0.0f, 1.0f) * (inner.getHeight() - 12.0f);
            if (i == 0) lvl.startNewSubPath (px, py); else lvl.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (lvl, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));

        // Right: crisp high-contrast tokenized analog GR VU needle meter
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (vuArea, 8.0f * s);
        g.setColour (colour::line);
        g.drawRoundedRectangle (vuArea.reduced (0.5f), 8.0f * s, 1.0f);

        const auto pivot = juce::Point<float> (vuArea.getCentreX(), vuArea.getBottom() - 14.0f * s);
        const float arcR = std::min (vuArea.getWidth() * 0.44f, vuArea.getHeight() * 0.74f);
        const float startA = -0.82f;
        const float endA = 0.82f;

        juce::Path scaleArc;
        scaleArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, startA, endA, true);
        g.setColour (colour::lineStrong);
        g.strokePath (scaleArc, juce::PathStrokeType (1.5f * s));

        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        const std::pair<float, const char*> marks[] = {
            { 0.0f, "-20" }, { 0.25f, "-10" }, { 0.5f, "-5" }, { 0.75f, "-2" }, { 1.0f, "0" }
        };
        for (const auto& [frac, lbl] : marks)
        {
            const float a = startA + frac * (endA - startA);
            g.setColour (colour::textDim);
            g.drawLine ({ pivot.getPointOnCircumference (arcR - 6.0f * s, a),
                          pivot.getPointOnCircumference (arcR + 3.0f * s, a) }, 1.4f);
            const auto pt = pivot.getPointOnCircumference (arcR - 18.0f * s, a);
            g.drawText (lbl, juce::Rectangle<float> (pt.x - 16.0f * s, pt.y - 7.0f * s, 32.0f * s, 14.0f * s), juce::Justification::centred);
        }

        // Needle driven by real measured reductionDb (0 dB rests on right, deeper GR swings left)
        const float grNorm = juce::jlimit (0.0f, 1.0f, 1.0f + reductionDb / 20.0f);
        const float needleA = startA + grNorm * (endA - startA);
        g.setColour (colour::accent);
        g.drawLine ({ pivot, pivot.getPointOnCircumference (arcR + 2.0f * s, needleA) }, std::max (1.6f, 2.2f * s));
        g.setColour (colour::control);
        g.fillEllipse (pivot.x - 6.0f * s, pivot.y - 6.0f * s, 12.0f * s, 12.0f * s);
        g.setColour (colour::lineStrong);
        g.drawEllipse (pivot.x - 6.0f * s, pivot.y - 6.0f * s, 12.0f * s, 12.0f * s, 1.2f);

        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (12.0f * s, 9.0f, 14.5f)));
        g.drawText ("GR " + juce::String (reductionDb, 1) + " dB",
                    juce::Rectangle<float> (vuArea.getX() + 10.0f * s, vuArea.getBottom() - 24.0f * s, vuArea.getWidth() - 20.0f * s, 18.0f * s),
                    juce::Justification::centredRight);
    }

    void EffectEditor::paintReverbVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float sizeOrDecay = fxType == dsp::EffectType::spaceReverb ? readParam ("decay", 2.0f) / 10.0f : readParam ("size", 0.6f);
        const float predelay = readParam ("predelay", 10.0f);
        const float damping = readParam ("damping", 0.5f);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("REVERB DECAY ENVELOPE + EARLY REFLECTIONS", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (10.0f * s, 8.0f * s);
        const float preFrac = std::clamp (predelay / 200.0f, 0.0f, 0.25f);
        const float tailStart = plot.getX() + preFrac * plot.getWidth();

        // Deterministic early reflection impulses
        g.setColour (colour::lineStrong);
        for (int i = 0; i < 6; ++i)
        {
            const float ex = tailStart + (static_cast<float> (i) * 0.032f) * plot.getWidth();
            const float eh = plot.getHeight() * (0.78f - static_cast<float> (i) * 0.08f);
            g.drawLine (ex, plot.getBottom(), ex, plot.getBottom() - eh, 1.5f);
        }

        // Exponential decay curve shaped by size/decay & damping
        juce::Path env, fill;
        const float decayRate = 1.6f + (1.0f - std::clamp (sizeOrDecay, 0.05f, 1.0f)) * 4.5f + damping * 1.4f;
        fill.startNewSubPath (tailStart, plot.getBottom());
        for (int i = 0; i <= 100; ++i)
        {
            const float t = static_cast<float> (i) / 100.0f;
            const float px = tailStart + t * (plot.getRight() - tailStart);
            const float amp = std::exp (-t * decayRate);
            const float py = plot.getBottom() - amp * plot.getHeight() * 0.9f;
            if (i == 0) env.startNewSubPath (px, py); else env.lineTo (px, py);
            fill.lineTo (px, py);
        }
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.closeSubPath();
        g.setColour (colour::accentSoft);
        g.fillPath (fill);
        g.setColour (colour::accent);
        g.strokePath (env, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
    }

    void EffectEditor::paintDelayVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float fb = std::clamp (readParam ("feedback", 0.35f), 0.0f, 0.95f);
        const float timeVal = readParam ("time", 0.5f);
        const bool pingPong = readParam ("pingPong", 0.0f) >= 0.5f || (fxType == dsp::EffectType::echoDelay && juce::roundToInt (readParam ("mode", 0.0f)) == 2);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (pingPong ? "REPEAT TAP TIMELINE (PING-PONG L/R)" : "REPEAT TAP IMPULSE TIMELINE", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (14.0f * s, 12.0f * s);
        const float midY = plot.getCentreY();
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());

        const int taps = 10;
        const float spacing = std::clamp (0.055f + timeVal * 0.035f, 0.06f, 0.11f) * plot.getWidth();
        for (int i = 0; i < taps; ++i)
        {
            const float x = plot.getX() + static_cast<float> (i) * spacing;
            if (x > plot.getRight() - 4.0f)
                break;
            const float amp = (i == 0) ? 1.0f : std::pow (std::max (0.05f, fb), static_cast<float> (i));
            const float h = amp * plot.getHeight() * 0.44f;
            const bool up = ! pingPong || (i % 2 == 0);
            g.setColour (i == 0 ? colour::text : colour::accent);
            g.drawLine (x, midY, x, up ? (midY - h) : (midY + h), std::max (2.0f, 3.0f * s));
            g.fillEllipse (x - 3.0f * s, (up ? (midY - h) : (midY + h)) - 3.0f * s, 6.0f * s, 6.0f * s);
        }
    }

    void EffectEditor::paintModulationVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::phaser ? "PHASER SWEPT NOTCH RESPONSE" : "CHORUS DUAL-VOICE MODULATION",
                    hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (12.0f * s, 10.0f * s);
        juce::Path p1, p2;
        if (fxType == dsp::EffectType::phaser)
        {
            const float centre = readParam ("centre", 700.0f);
            const float depth = readParam ("depth", 0.7f);
            const float fb = readParam ("feedback", 0.5f);
            const double cLog = std::log10 (std::clamp (static_cast<double> (centre), 100.0, 4000.0) / 20.0) / 3.0;
            for (int i = 0; i <= 140; ++i)
            {
                const float t = static_cast<float> (i) / 140.0f;
                const double dist = (t - cLog) * 14.0;
                const double notches = std::cos (dist * juce::MathConstants<double>::pi * 0.85) * (0.45 + 0.5 * depth) * (0.5 + 0.5 * fb);
                const float px = plot.getX() + t * plot.getWidth();
                const float py = plot.getCentreY() - static_cast<float> (notches) * plot.getHeight() * 0.42f;
                if (i == 0) p1.startNewSubPath (px, py); else p1.lineTo (px, py);
            }
            g.setColour (colour::accent);
            g.strokePath (p1, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
        }
        else
        {
            const float rate = readParam ("rate", 0.8f);
            const float depth = readParam ("depth", 3.0f) / 10.0f;
            const float cycles = 1.2f + std::clamp (rate, 0.05f, 5.0f) * 0.65f;
            for (int i = 0; i <= 120; ++i)
            {
                const float t = static_cast<float> (i) / 120.0f;
                const float px = plot.getX() + t * plot.getWidth();
                const float y1 = plot.getCentreY() - std::sin (t * cycles * 2.0f * juce::MathConstants<float>::pi) * depth * plot.getHeight() * 0.38f;
                const float y2 = plot.getCentreY() - std::cos (t * cycles * 2.0f * juce::MathConstants<float>::pi) * depth * plot.getHeight() * 0.38f;
                if (i == 0) { p1.startNewSubPath (px, y1); p2.startNewSubPath (px, y2); }
                else { p1.lineTo (px, y1); p2.lineTo (px, y2); }
            }
            g.setColour (colour::lineStrong);
            g.strokePath (p2, juce::PathStrokeType (std::max (1.4f, 1.8f * s)));
            g.setColour (colour::accent);
            g.strokePath (p1, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
        }
    }

    void EffectEditor::paintSaturatorVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float driveDb = readParam ("drive", 6.0f);
        const float driveLin = std::pow (10.0f, driveDb / 20.0f);
        const bool os4x = readParam ("oversample", 1.0f) >= 0.5f;

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("WAVESHAPER TRANSFER CURVE", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText (os4x ? "4x OS Active" : "1x Direct", hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (16.0f * s, 10.0f * s);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (plot.getCentreY()), plot.getX(), plot.getRight());
        g.drawVerticalLine (juce::roundToInt (plot.getCentreX()), plot.getY(), plot.getBottom());

        juce::Path curve;
        for (int i = 0; i <= 120; ++i)
        {
            const float x = -1.0f + 2.0f * static_cast<float> (i) / 120.0f;
            const float y = std::tanh (x * driveLin) / std::max (0.2f, std::tanh (driveLin));
            const float px = plot.getCentreX() + x * plot.getWidth() * 0.46f;
            const float py = plot.getCentreY() - y * plot.getHeight() * 0.44f;
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
    }

    void EffectEditor::paintPitchVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float semi = readParam ("semitones", 0.0f);
        const float fine = readParam ("fine", 0.0f);
        const float totalSt = semi + fine * 0.01f;
        const double ratio = std::pow (2.0, static_cast<double> (totalSt) / 12.0);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("PITCH INTERVAL + RATIO", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (18.0f * s, 12.0f * s);
        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (26.0f * s, 16.0f, 34.0f)));
        const juce::String intervalStr = (totalSt >= 0.0f ? "+" : "") + juce::String (totalSt, 2) + " st   (" + juce::String (ratio, 3) + "x)";
        g.drawText (intervalStr, plot.removeFromTop (44.0f * s), juce::Justification::centred);

        auto track = plot.withSizeKeepingCentre (plot.getWidth() * 0.85f, 10.0f * s);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (track, 5.0f * s);
        const float midX = track.getCentreX();
        const float targetX = track.getX() + std::clamp ((totalSt + 24.0f) / 48.0f, 0.0f, 1.0f) * track.getWidth();
        g.setColour (colour::accent);
        g.fillRoundedRectangle (juce::Rectangle<float> (std::min (midX, targetX), track.getY(), std::max (4.0f, std::abs (targetX - midX)), track.getHeight()), 4.0f * s);
    }

    void EffectEditor::paintVisualizationDeck (juce::Graphics& g, juce::Rectangle<float> deck, float s) const
    {
        PluginChrome::paintDeckCard (g, deck, s);
        const auto inner = deck.reduced (14.0f * s, 10.0f * s);
        switch (fxType)
        {
            case dsp::EffectType::eq:
                paintEqVisualization (g, inner, s);
                break;
            case dsp::EffectType::filter:
                paintFilterVisualization (g, inner, s);
                break;
            case dsp::EffectType::fetCompressor:
            case dsp::EffectType::optoLeveler:
                paintAnalogVuVisualization (g, inner, s);
                break;
            case dsp::EffectType::compressor:
            case dsp::EffectType::gate:
            case dsp::EffectType::limiter:
            case dsp::EffectType::deEsser:
            case dsp::EffectType::softClipper:
            case dsp::EffectType::transientShaper:
                paintDynamicsVisualization (g, inner, s);
                break;
            case dsp::EffectType::reverb:
            case dsp::EffectType::spaceReverb:
                paintReverbVisualization (g, inner, s);
                break;
            case dsp::EffectType::delay:
            case dsp::EffectType::echoDelay:
                paintDelayVisualization (g, inner, s);
                break;
            case dsp::EffectType::chorus:
            case dsp::EffectType::phaser:
                paintModulationVisualization (g, inner, s);
                break;
            case dsp::EffectType::saturator:
                paintSaturatorVisualization (g, inner, s);
                break;
            case dsp::EffectType::pitchShift:
                paintPitchVisualization (g, inner, s);
                break;
            default:
                paintEqVisualization (g, inner, s);
                break;
        }
    }

    void EffectEditor::paint (juce::Graphics& g)
    {
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), uiScale, true);

        const auto upper = chrome->upperDeckArea (getLocalBounds(), uiScale).toFloat();
        paintVisualizationDeck (g, upper, uiScale);

        const auto lower = chrome->lowerDeckArea (getLocalBounds(), uiScale).toFloat();
        PluginChrome::paintDeckCard (g, lower, uiScale);
    }

    void EffectEditor::resized()
    {
        if (baseWidth > 0)
            uiScale = clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                            static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));

        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), uiScale);

        // Lower single-row control deck: up to 6 evenly spaced primary controls in ONE horizontal row
        const auto lower = chrome->lowerDeckArea (getLocalBounds(), uiScale).reduced (std::max (8, juce::roundToInt (14.0f * uiScale)),
                                                                                      std::max (4, juce::roundToInt (8.0f * uiScale)));
        const int count = cells.size();
        if (count > 0)
        {
            const int cellW = std::max (56, lower.getWidth() / count);
            for (int i = 0; i < count; ++i)
                cells[i]->setBounds (lower.getX() + i * cellW, lower.getY(), cellW, lower.getHeight());
        }
    }
}
