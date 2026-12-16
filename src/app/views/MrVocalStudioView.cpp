#include "MrVocalStudioView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/model/Scales.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace ms::app
{
    using namespace ui;
    namespace vs = dsp::mrVocalStudio;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr const char* kFavouritesKey = "mrVocalStudioFavourites";

        [[nodiscard]] juce::String arrowRight() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String triLeft()    { return juce::String::charToString (static_cast<juce::juce_wchar> (0x25c2)); }
        [[nodiscard]] juce::String triRight()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x25b8)); }
        [[nodiscard]] juce::String starGlyph (bool on) { return juce::String::charToString (static_cast<juce::juce_wchar> (on ? 0x2605 : 0x2606)); }
        [[nodiscard]] juce::String dotGlyph()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }

        [[nodiscard]] double relLum (juce::Colour c) noexcept
        {
            auto lin = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126 * lin (c.getFloatRed()) + 0.7152 * lin (c.getFloatGreen()) + 0.7152 * 0.0 + 0.0722 * lin (c.getFloatBlue());
        }

        [[nodiscard]] double contrastOf (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relLum (a) + 0.05;
            const double lb = relLum (b) + 0.05;
            return std::max (la, lb) / std::min (la, lb);
        }

        [[nodiscard]] juce::Colour safeAccentOn (juce::Colour bg) noexcept
        {
            return contrastOf (colour::accent, bg) >= 3.0 ? colour::accent : colour::text;
        }

        [[nodiscard]] juce::Colour safeDimOn (juce::Colour bg) noexcept
        {
            return contrastOf (colour::textDim, bg) >= 4.5 ? colour::textDim : colour::text;
        }

        [[nodiscard]] juce::Colour bandCol (int idx) noexcept
        {
            switch (std::abs (idx) % 7)
            {
                case 0: return colour::band1;
                case 1: return colour::band2;
                case 2: return colour::band3;
                case 3: return colour::band4;
                case 4: return colour::band5;
                case 5: return colour::band6;
                default: return colour::band7;
            }
        }

        constexpr std::array<const char*, 6> kWorkspaceNames {
            "Vocal Desk", "Quick Mix", "Signal Rack", "Reference Match", "Moments", "Preset Library"
        };

        constexpr std::array<const char*, 13> kRoleFilters {
            "All (111)", "Lead Vocals", "Rap & Hip-Hop", "R&B & Soul", "Rock & Alternative",
            "Backing Vocals", "Harmonies & Doubles", "Ad-libs", "Creative FX",
            "Live & Acoustic", "Vocal Restoration", "Instruments", "Favorites"
        };

        constexpr std::array<const char*, 5> kCollectionNames {
            "Small Room", "Midnight", "Modern Pop", "Vocal Restoration", "Instrument Studio"
        };

        [[nodiscard]] juce::String midiNoteLabel (float midi)
        {
            if (midi < 0.0f)
                return "--";
            static constexpr const char* names[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const int m = static_cast<int> (std::lround (midi));
            return juce::String (names[((m % 12) + 12) % 12]) + juce::String (m / 12 - 1);
        }

        [[nodiscard]] juce::String keyScaleLabel (int keyIdx, int scaleIdx)
        {
            static constexpr const char* keys[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            static constexpr const char* scales[11] {
                "Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Lydian",
                "Mixolydian", "Harm Minor", "Mel Minor", "Pent Maj", "Pent Min"
            };
            return juce::String (keys[std::clamp (keyIdx, 0, 11)]) + " " + scales[std::clamp (scaleIdx, 0, 10)];
        }

        // Clean Help content renderer (reuses GuideLibrary "mr-vocal-studio")
        class HelpContent final : public juce::Component
        {
        public:
            explicit HelpContent (const model::guides::Guide& g) : guide (g)
            {
                viewport.setViewedComponent (&inner, false);
                viewport.setScrollBarsShown (true, false);
                addAndMakeVisible (viewport);
            }

            void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

            void resized() override
            {
                viewport.setBounds (getLocalBounds());
                inner.setSize (std::max (240, viewport.getMaximumVisibleWidth()), computeHeight (std::max (240, viewport.getMaximumVisibleWidth())));
                inner.repaint();
            }

        private:
            struct Inner final : public juce::Component
            {
                const model::guides::Guide& guide;
                explicit Inner (const model::guides::Guide& g) : guide (g) {}

                void paint (juce::Graphics& g) override
                {
                    g.fillAll (colour::panel);
                    int y = 16;
                    const int w = getWidth() - 32;
                    g.setColour (colour::text);
                    g.setFont (font (18.0f, Weight::semibold));
                    g.drawText (juce::String::fromUTF8 (guide.title.c_str()), 16, y, w, 24, juce::Justification::centredLeft, true);
                    y += 28;
                    g.setColour (safeDimOn (colour::panel));
                    g.setFont (font (12.0f));
                    g.drawFittedText (juce::String::fromUTF8 (guide.summary.c_str()), 16, y, w, 34, juce::Justification::topLeft, 3);
                    y += 40;

                    for (size_t i = 0; i < guide.steps.size(); ++i)
                    {
                        const auto& st = guide.steps[i];
                        const auto card = juce::Rectangle<float> (16.0f, static_cast<float> (y), static_cast<float> (w), 94.0f);
                        g.setColour (colour::raised);
                        g.fillRoundedRectangle (card, size::radiusSmall);
                        g.setColour (colour::line);
                        g.drawRoundedRectangle (card, size::radiusSmall, 1.0f);

                        g.setColour (safeAccentOn (colour::raised));
                        g.setFont (font (12.5f, Weight::semibold));
                        g.drawText (juce::String (static_cast<int> (i + 1)) + ". " + juce::String::fromUTF8 (st.title.c_str()),
                                    26, y + 8, w - 20, 18, juce::Justification::centredLeft, true);
                        g.setColour (colour::text);
                        g.setFont (font (11.5f));
                        g.drawFittedText (juce::String::fromUTF8 (st.body.c_str()),
                                          26, y + 28, w - 20, 60, juce::Justification::topLeft, 4);
                        y += 104;
                    }
                }
            };

            [[nodiscard]] int computeHeight (int /*w*/) const
            {
                return 96 + static_cast<int> (guide.steps.size()) * 104 + 16;
            }

            model::guides::Guide guide;
            juce::Viewport viewport;
            Inner inner { guide };
        };

        class HelpWindow final : public juce::DocumentWindow
        {
        public:
            HelpWindow (std::unique_ptr<juce::Component> content)
                : juce::DocumentWindow ("Mr. Vocal Studio - Help", colour::panel, juce::DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (true, false);
                centreWithSize (740, 620);
            }
            void closeButtonPressed() override { setVisible (false); }
        };

        std::unique_ptr<HelpWindow>& helpWin()
        {
            static std::unique_ptr<HelpWindow> w;
            return w;
        }
    } // anonymous namespace

    // ==============================================================================================
    // Bottom-right aspect-locked resize grip (50%..200%, double-click -> 100%)
    // ==============================================================================================
    struct MrVocalStudioView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrVocalStudioView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (3.0f);
            g.setColour (hovering || dragging ? safeAccentOn (colour::panel) : safeDimOn (colour::panel));
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 3.5f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
        }
        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) { owner.showScaleMenu(); return; }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging) return;
            const auto d = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (d.x) / static_cast<float> (MrVocalStudioView::baseWidth);
            const float dy = static_cast<float> (d.y) / static_cast<float> (MrVocalStudioView::baseHeight);
            const float next = MrVocalStudioView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
        }
        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }
        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrVocalStudioView::defaultScale);
        }

        MrVocalStudioView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // ==============================================================================================
    // Scale persistence
    // ==============================================================================================
    float MrVocalStudioView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrVocalStudioDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrVocalStudioView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrVocalStudioDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrVocalStudioView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrVocalStudioDefaultScale);
        props.saveIfNeeded();
    }

    std::unique_ptr<juce::Component> MrVocalStudioView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-vocal-studio");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // ==============================================================================================
    // Lifecycle
    // ==============================================================================================
    MrVocalStudioView::MrVocalStudioView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "");
        reducedMotion = (env == "1" || env.equalsIgnoreCase ("true"));

        const auto& sps = vs::specs();
        for (size_t i = 0; i < sps.size(); ++i)
            values[i] = sps[i].defaultValue;
        rackState = vs::defaultRackState();

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        syncFromModel();
        rebuildHits();

        studio.addListener (this);
        startTimerHz (24);
    }

    MrVocalStudioView::~MrVocalStudioView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    void MrVocalStudioView::setWorkspace (int ws)
    {
        workspace = std::clamp (ws, 0, 5);
        rackState.activeWorkspace = workspace;
        rebuildHits();
        repaint();
    }

    void MrVocalStudioView::setMacroBank (int bank)
    {
        macroBank = std::clamp (bank, 0, 1);
        rackState.activeMacroBank = macroBank;
        rebuildHits();
        repaint();
    }

    void MrVocalStudioView::setReducedMotion (bool reduced)
    {
        reducedMotion = reduced;
        repaint();
    }

    void MrVocalStudioView::selectRackSlot (int index)
    {
        if (! rackState.children.empty())
            selectedSlot = std::clamp (index, 0, static_cast<int> (rackState.children.size()) - 1);
        rebuildHits();
        repaint();
    }

    void MrVocalStudioView::setPreviewTelemetry (bool on)
    {
        previewTelemetry = on;
        if (on)
        {
            for (int i = 0; i < vs::waveformPoints; ++i)
            {
                const float u = static_cast<float> (i) / static_cast<float> (vs::waveformPoints);
                const float env = 0.25f + 0.65f * std::abs (std::sin (u * kPi * 3.0f));
                tel.inputWave[static_cast<size_t> (i)]  = env * std::sin (u * kPi * 18.0f) * 0.72f;
                tel.outputWave[static_cast<size_t> (i)] = env * std::sin (u * kPi * 18.0f) * 0.62f;
            }
            tel.voiced = true;
            tel.detectedPitchHz = 293.66f;
            tel.detectedMidi = 62.08f;
            tel.targetMidi = 62;
            tel.pitchConfidence = 0.92f;
            tel.inputVuDbL = -16.4f;
            tel.inputVuDbR = -16.8f;
            tel.outputVuDbL = -14.2f;
            tel.outputVuDbR = -14.5f;
            tel.inputPeakDbL = -8.2f;
            tel.inputPeakDbR = -8.6f;
            tel.outputPeakDbL = -4.1f;
            tel.outputPeakDbR = -4.3f;
            tel.totalLatencySamples = values[vs::trackingModeIndex] > 0.5f ? vs::trackingTunerLatencySamples : 768;
            tel.totalLatencyMs = static_cast<float> (tel.totalLatencySamples) * 1000.0f / 48000.0f;
            tel.trackingActive = values[vs::trackingModeIndex] > 0.5f;
            tel.stabilizerTiltDb = 1.2f;
            tel.breathReductionDb = -3.4f;
            tel.sootherDeepestCutDb = 2.1f;
            tel.childCount = static_cast<int> (rackState.children.size());
            for (int i = 0; i < tel.childCount && i < vs::maxSlots; ++i)
            {
                tel.children[static_cast<size_t> (i)].active = ! rackState.children[static_cast<size_t> (i)].bypassed;
                tel.children[static_cast<size_t> (i)].bypassed = rackState.children[static_cast<size_t> (i)].bypassed;
                tel.children[static_cast<size_t> (i)].gainReductionDb = (i == 4) ? -3.2f : (i == 5) ? -2.4f : (i == 3) ? -2.1f : 0.0f;
            }
            runLocalAnalysisDemo();
            runReferenceMatchDemo();
        }
        rebuildHits();
        repaint();
    }

    // ==============================================================================================
    // Model / Engine sync
    // ==============================================================================================
    model::Effect* MrVocalStudioView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrVocalStudioView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrVocalStudioView::channel() const
    {
        const auto& mixer = studio.project().mixer;
        for (size_t c = 0; c < mixer.size(); ++c)
            for (const auto& e : mixer[c].effects)
                if (e.id == effectId)
                    return static_cast<int> (c);
        return 1;
    }

    dsp::Effect* MrVocalStudioView::liveEffect() const
    {
        return const_cast<dsp::Effect*> (studio.player().builtInEffect (effectId));
    }

    float MrVocalStudioView::paramVal (int index) const noexcept
    {
        return (index >= 0 && index < vs::paramCount) ? values[static_cast<size_t> (index)] : 0.0f;
    }

    void MrVocalStudioView::projectChanged()
    {
        syncFromModel();
        rebuildHits();
        repaint();
    }

    void MrVocalStudioView::timerCallback()
    {
        if (! isShowing() || previewTelemetry)
            return;
        if (auto* live = liveEffect())
        {
            tel = vs::readTelemetry (*live);
            soloId = vs::soloChildId (*live);
            if (! reducedMotion)
                repaint();
        }
    }

    void MrVocalStudioView::syncFromModel()
    {
        const auto* fx = effect();
        if (fx == nullptr)
            return;
        bypassed = fx->bypassed;
        const auto& sps = vs::specs();
        for (size_t i = 0; i < sps.size(); ++i)
        {
            const auto it = fx->params.find (sps[i].id);
            values[i] = (it != fx->params.end() && std::isfinite (it->second))
                            ? std::clamp (it->second, sps[i].min, sps[i].max)
                            : sps[i].defaultValue;
        }
        const std::string blob = fx->pluginState.str();
        if (! blob.empty())
        {
            vs::RackState decoded;
            if (vs::decodeState (blob, decoded))
            {
                rackState = std::move (decoded);
                activeAb = rackState.activeAbSlot;
            }
        }
        if (! rackState.activePresetId.empty())
        {
            if (const auto* bp = dsp::findBuiltInPreset (rackState.activePresetId))
                activePresetName = juce::String::fromUTF8 (bp->name.c_str());
        }
        if (selectedSlot >= static_cast<int> (rackState.children.size()))
            selectedSlot = std::max (0, static_cast<int> (rackState.children.size()) - 1);
    }

    void MrVocalStudioView::pushRackStateToModel (bool checkpoint)
    {
        auto* fx = effect();
        if (fx == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        fx->pluginState = model::SharedBlob (vs::encodeState (rackState));
        if (auto* live = liveEffect())
            (void) vs::applyRackState (*live, rackState);
        studio.changed();
    }

    void MrVocalStudioView::setOuterParam (int index, float value, bool checkpoint)
    {
        const auto& sps = vs::specs();
        if (index < 0 || index >= static_cast<int> (sps.size()))
            return;
        const auto& sp = sps[static_cast<size_t> (index)];
        const float clamped = std::clamp (std::isfinite (value) ? value : sp.defaultValue, sp.min, sp.max);
        values[static_cast<size_t> (index)] = clamped;
        if (auto* fx = effect())
        {
            if (checkpoint)
                studio.checkpoint();
            fx->params[sp.id] = clamped;
            if (auto* live = liveEffect())
                live->setParam (index, clamped);
            studio.changed();
        }
        repaint();
    }

    // ==============================================================================================
    // Presets, Analysis, Match & Actions
    // ==============================================================================================
    void MrVocalStudioView::applyPresetByIndex (int idx)
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
        if (idx < 0 || idx >= static_cast<int> (bank.size()))
            return;
        const auto& preset = bank[static_cast<size_t> (idx)];
        auto* fx = effect();
        if (fx == nullptr)
            return;
        studio.checkpoint();

        const auto& sps = vs::specs();
        for (size_t i = 0; i < sps.size(); ++i)
        {
            // Preserve song-key follow & manual key/scale on character preset recall (unless Init or Instrument)
            if (vs::isKeyOrFollowParamId (sps[i].id) && preset.group != "Instruments")
                continue;
            fx->params[sps[i].id] = sps[i].defaultValue;
            values[i] = sps[i].defaultValue;
        }
        for (const auto& [k, v] : preset.params)
        {
            const int pIdx = dsp::paramIndex (dsp::EffectType::mrVocalStudio, k);
            if (pIdx >= 0)
            {
                if (vs::isKeyOrFollowParamId (k) && preset.group != "Instruments")
                    continue;
                const auto& sp = sps[static_cast<size_t> (pIdx)];
                const float cl = std::clamp (v, sp.min, sp.max);
                fx->params[k] = cl;
                values[static_cast<size_t> (pIdx)] = cl;
            }
        }
        rackState.activePresetId = preset.id;
        activePresetName = juce::String::fromUTF8 (preset.name.c_str());
        fx->pluginState = model::SharedBlob (vs::encodeState (rackState));
        if (auto* live = liveEffect())
        {
            for (int i = 0; i < vs::paramCount; ++i)
                live->setParam (i, values[static_cast<size_t> (i)]);
            (void) vs::applyRackState (*live, rackState);
        }
        studio.changed();
        statusLine = "Loaded preset: " + activePresetName;
        rebuildHits();
        repaint();
    }

    void MrVocalStudioView::stepPreset (int delta)
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
        if (bank.empty()) return;
        int cur = 0;
        for (size_t i = 0; i < bank.size(); ++i)
            if (bank[i].id == rackState.activePresetId)
                cur = static_cast<int> (i);
        const int next = (cur + delta + static_cast<int> (bank.size())) % static_cast<int> (bank.size());
        applyPresetByIndex (next);
    }

    void MrVocalStudioView::showPresetPopup()
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
        juce::PopupMenu menu;
        std::map<std::string, juce::PopupMenu> groups;
        for (size_t i = 0; i < bank.size(); ++i)
            groups[bank[i].group].addItem (static_cast<int> (i) + 1,
                                           juce::String::fromUTF8 (bank[i].name.c_str()),
                                           true, bank[i].id == rackState.activePresetId);
        for (auto& [grp, sub] : groups)
            menu.addSubMenu (juce::String::fromUTF8 (grp.c_str()), sub);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe = juce::Component::SafePointer<MrVocalStudioView> (this)] (int res)
                            {
                                if (safe != nullptr && res > 0)
                                    safe->applyPresetByIndex (res - 1);
                            });
    }

    void MrVocalStudioView::showScaleMenu()
    {
        juce::PopupMenu menu;
        const int curPct = juce::roundToInt (currentScale() * 100.0f);
        for (int pct : { 50, 75, 100, 125, 150, 175, 200 })
            menu.addItem (pct, juce::String (pct) + "%", true, std::abs (curPct - pct) <= 2);
        menu.addSeparator();
        menu.addItem (1000, "Full Screen");
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size to 100%");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe = juce::Component::SafePointer<MrVocalStudioView> (this)] (int r)
                            {
                                if (safe == nullptr || r == 0) return;
                                if (r == 1000) safe->toggleFullScreen();
                                else if (r == 1001) MrVocalStudioView::saveDefaultScale (safe->currentScale());
                                else if (r == 1002) MrVocalStudioView::resetDefaultScale();
                                else if (r >= 50 && r <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (r) / 100.0f);
                            });
    }

    void MrVocalStudioView::toggleFullScreen()
    {
        if (auto* top = getTopLevelComponent())
            if (auto* peer = top->getPeer())
                peer->setFullScreen (! peer->isFullScreen());
    }

    void MrVocalStudioView::showHelp()
    {
        if (auto content = createHelpContent (740, 620))
        {
            helpWin() = std::make_unique<HelpWindow> (std::move (content));
            helpWin()->setVisible (true);
            helpWin()->toFront (true);
        }
    }

    void MrVocalStudioView::showAddStageMenu()
    {
        if (static_cast<int> (rackState.children.size()) >= vs::maxSlots)
        {
            statusLine = "Rack is full (maximum 16 stages). Remove a stage first.";
            repaint();
            return;
        }
        static constexpr const char* addChoices[] {
            "studioEq", "mrFabPi", "mrSoother", "fetCompressor", "optoLeveler", "mrOss", "mrBritie",
            "deEsser", "saturator", "mrTape", "mrBoss", "mrDoubler", "chorus", "echoDelay",
            "spaceReverb", "mrDenoise", "mrVocalRider", "limiter", "softClipper", "reverseSwell"
        };
        juce::PopupMenu menu;
        int id = 1;
        for (const char* t : addChoices)
        {
            juce::String lbl (t);
            if (const auto et = dsp::effectTypeFromString (t))
                lbl = dsp::displayName (*et);
            else if (std::string_view (t) == vs::reverseSwellTypeId)
                lbl = "Reverse Swell";
            menu.addItem (id++, lbl);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe = juce::Component::SafePointer<MrVocalStudioView> (this)] (int r)
                            {
                                if (safe == nullptr || r <= 0) return;
                                static constexpr const char* choices[] {
                                    "studioEq", "mrFabPi", "mrSoother", "fetCompressor", "optoLeveler", "mrOss", "mrBritie",
                                    "deEsser", "saturator", "mrTape", "mrBoss", "mrDoubler", "chorus", "echoDelay",
                                    "spaceReverb", "mrDenoise", "mrVocalRider", "limiter", "softClipper", "reverseSwell"
                                };
                                const char* typeStr = choices[std::clamp (r - 1, 0, 19)];
                                vs::ChildNodeSpec node;
                                node.childId = "s_add_" + std::to_string (safe->rackState.children.size() + 1);
                                node.effectType = typeStr;
                                node.label = std::string (typeStr);
                                if (const auto et = dsp::effectTypeFromString (typeStr))
                                {
                                    node.label = dsp::displayName (*et);
                                    for (const auto& sp : dsp::paramSpecs (*et))
                                        node.params[sp.id] = sp.defaultValue;
                                }
                                node.bypassed = (std::string_view (typeStr) == "mrSoother");
                                node.macroLinked = (std::string_view (typeStr) != "mrSoother");
                                safe->rackState.children.push_back (std::move (node));
                                safe->selectedSlot = static_cast<int> (safe->rackState.children.size()) - 1;
                                safe->pushRackStateToModel (true);
                                safe->rebuildHits();
                                safe->repaint();
                            });
    }

    void MrVocalStudioView::showStagePresetMenu (int slotIdx)
    {
        if (slotIdx < 0 || slotIdx >= static_cast<int> (rackState.children.size()))
            return;
        const auto& c = rackState.children[static_cast<size_t> (slotIdx)];
        const auto et = dsp::effectTypeFromString (c.effectType);
        if (! et)
            return;
        const auto& bank = dsp::builtInPresets (*et);
        if (bank.empty())
            return;
        juce::PopupMenu menu;
        for (size_t i = 0; i < bank.size(); ++i)
            menu.addItem (static_cast<int> (i) + 1, juce::String::fromUTF8 (bank[i].name.c_str()));
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe = juce::Component::SafePointer<MrVocalStudioView> (this), slotIdx, et = *et] (int r)
                            {
                                if (safe == nullptr || r <= 0) return;
                                const auto& b = dsp::builtInPresets (et);
                                if (r - 1 >= static_cast<int> (b.size())) return;
                                auto& ch = safe->rackState.children[static_cast<size_t> (slotIdx)];
                                if (ch.locked) return;
                                ch.params.clear();
                                for (const auto& sp : dsp::paramSpecs (et))
                                    ch.params[sp.id] = sp.defaultValue;
                                for (const auto& [k, v] : b[static_cast<size_t> (r - 1)].params)
                                    ch.params[k] = v;
                                safe->pushRackStateToModel (true);
                                safe->statusLine = "Loaded module preset: " + juce::String::fromUTF8 (b[static_cast<size_t> (r - 1)].name.c_str());
                                safe->rebuildHits();
                                safe->repaint();
                            });
    }

    void MrVocalStudioView::runLocalAnalysisDemo()
    {
        // Deterministic local vocal analysis on a representative synthetic take when no live audio buffer is captured
        constexpr double sr = 48000.0;
        constexpr int n = 24000;
        std::vector<float> buf (n);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double f0 = 293.66 * (1.0 + 0.008 * std::sin (2.0 * std::numbers::pi * 5.2 * t));
            buf[static_cast<size_t> (i)] = static_cast<float> (
                0.22 * std::sin (2.0 * std::numbers::pi * f0 * t)
                + 0.11 * std::sin (2.0 * std::numbers::pi * 2.0 * f0 * t)
                + 0.09 * std::sin (2.0 * std::numbers::pi * 320.0 * t)
                + 0.07 * std::sin (2.0 * std::numbers::pi * 3100.0 * t)
                + ((i % 6000 > 4800) ? 0.08 * std::sin (2.0 * std::numbers::pi * 6800.0 * t) : 0.0));
        }
        vs::AnalyzeOptions opt;
        opt.vocalsBusSootherBypassed = true;
        lastAnalysis = vs::analyzeVocalTake (buf.data(), buf.data(), n, sr, opt);
        lastKeyAnalysis = vs::detectAudioKey (buf.data(), buf.data(), n, sr);
        hasPendingProposal = lastAnalysis.valid;
        statusLine = lastAnalysis.valid
                         ? ("Analyzed local take: active " + juce::String (lastAnalysis.activeRmsDb, 1) + " dBFS, trim "
                            + juce::String (lastAnalysis.proposedInputTrimDb, 1) + " dB, "
                            + juce::String (static_cast<int> (lastAnalysis.correctiveCuts.size())) + " auto EQ cuts.")
                         : juce::String::fromUTF8 (lastAnalysis.rejectionReason.c_str());
    }

    void MrVocalStudioView::runReferenceMatchDemo()
    {
        constexpr double sr = 48000.0;
        constexpr int n = 24000;
        std::vector<float> userBuf (n), refBuf (n);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            userBuf[static_cast<size_t> (i)] = static_cast<float> (
                0.22 * std::sin (2.0 * std::numbers::pi * 261.63 * t)
                + 0.14 * std::sin (2.0 * std::numbers::pi * 340.0 * t)
                + 0.04 * std::sin (2.0 * std::numbers::pi * 3400.0 * t));
            refBuf[static_cast<size_t> (i)] = static_cast<float> (
                0.20 * std::sin (2.0 * std::numbers::pi * 261.63 * t)
                + 0.07 * std::sin (2.0 * std::numbers::pi * 340.0 * t)
                + 0.12 * std::sin (2.0 * std::numbers::pi * 3400.0 * t)
                + 0.06 * std::sin (2.0 * std::numbers::pi * 9200.0 * t));
        }
        vs::ReferenceMatchOptions opts;
        opts.matchStrength01 = values[vs::matchStrengthIndex] * 0.01f;
        lastMatchReport = vs::computeReferenceMatch (userBuf.data(), userBuf.data(), n,
                                                     refBuf.data(), refBuf.data(), n,
                                                     sr, rackState, values, opts);
    }

    void MrVocalStudioView::toggleFavourite (const juce::String& id)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        auto favs = juce::StringArray::fromTokens (props.getValue (kFavouritesKey), ",", "");
        favs.removeEmptyStrings();
        if (favs.contains (id)) favs.removeString (id);
        else                    favs.add (id);
        props.setValue (kFavouritesKey, favs.joinIntoString (","));
        props.saveIfNeeded();
    }

    bool MrVocalStudioView::isFavourite (const juce::String& id) const
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        auto favs = juce::StringArray::fromTokens (props.getValue (kFavouritesKey), ",", "");
        return favs.contains (id);
    }

    std::vector<int> MrVocalStudioView::filteredPresetIndices() const
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
        std::vector<int> out;
        for (size_t i = 0; i < bank.size(); ++i)
        {
            const auto& p = bank[i];
            if (libRoleFilter == 12)
            {
                if (! isFavourite (juce::String::fromUTF8 (p.id.c_str())))
                    continue;
            }
            else if (libRoleFilter > 0 && libRoleFilter < 12)
            {
                if (p.group != kRoleFilters[static_cast<size_t> (libRoleFilter)])
                    continue;
            }
            if (libCollectionFilter >= 0 && libCollectionFilter < 5)
            {
                const int idx = static_cast<int> (i);
                // Deterministic membership matching the 5 Signature Collections
                bool inCol = false;
                if (libCollectionFilter == 0) inCol = (p.group == "Live & Acoustic" || idx == 0 || idx == 1 || idx == 2 || idx == 5 || idx == 10 || idx == 26 || idx == 30 || idx == 31 || idx == 32 || idx == 34 || idx == 35 || idx == 37 || idx == 39 || idx == 46 || idx == 47 || idx == 54 || idx == 55 || idx == 58 || idx == 59 || idx == 75 || idx == 76);
                else if (libCollectionFilter == 1) inCol = (p.group == "R&B & Soul" || idx == 4 || idx == 8 || idx == 11 || idx == 12 || idx == 15 || idx == 17 || idx == 18 || idx == 21 || idx == 22 || idx == 36 || idx == 42 || idx == 44 || idx == 45 || idx == 50 || idx == 51 || idx == 60 || idx == 63 || idx == 65 || idx == 66 || idx == 68 || idx == 69 || idx == 73 || idx == 77 || idx == 78 || idx == 79 || idx == 81 || idx == 82 || idx == 90);
                else if (libCollectionFilter == 2) inCol = (p.group == "Rap & Hip-Hop" || idx == 3 || idx == 6 || idx == 7 || idx == 9 || idx == 33 || idx == 38 || idx == 40 || idx == 41 || idx == 43 || idx == 48 || idx == 49 || idx == 52 || idx == 53 || idx == 56 || idx == 57 || idx == 61 || idx == 62 || idx == 64 || idx == 67 || idx == 70 || idx == 71 || idx == 72 || idx == 74 || idx == 80);
                else if (libCollectionFilter == 3) inCol = (p.group == "Vocal Restoration");
                else if (libCollectionFilter == 4) inCol = (p.group == "Instruments");
                if (! inCol)
                    continue;
            }
            out.push_back (static_cast<int> (i));
        }
        return out;
    }

    juce::String MrVocalStudioView::formatParamValue (int paramIdx, float v) const
    {
        const auto& sps = vs::specs();
        if (paramIdx < 0 || paramIdx >= static_cast<int> (sps.size()))
            return {};
        const auto& sp = sps[static_cast<size_t> (paramIdx)];
        if (sp.choices != nullptr)
            return juce::String::fromUTF8 (dsp::choiceName (sp, v).c_str());
        if (sp.toggle)
            return v > 0.5f ? "On" : "Off";
        const juce::String u (sp.unit);
        if (u == "%")
            return juce::String (juce::roundToInt (v)) + "%";
        if (u == "dB")
            return (v > 0.05f ? "+" : "") + juce::String (v, 1) + " dB";
        if (u == "ms")
            return juce::String (juce::roundToInt (v)) + " ms";
        return juce::String (v, 1);
    }

    // ==============================================================================================
    // Layout Hit-Testing (design coordinate space: 980 x 560)
    // ==============================================================================================
    juce::Point<float> MrVocalStudioView::toDesign (juce::Point<float> p) const noexcept
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        return { (p.x - ox) / std::max (0.01f, s), (p.y - oy) / std::max (0.01f, s) };
    }

    void MrVocalStudioView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        const int sz = std::max (12, juce::roundToInt (16.0f * s));
        resizeHandle->setBounds (juce::roundToInt (ox + static_cast<float> (baseWidth) * s) - sz,
                                 juce::roundToInt (oy + static_cast<float> (baseHeight) * s) - sz,
                                 sz, sz);
        rebuildHits();
    }

    void MrVocalStudioView::rebuildHits()
    {
        hits.clear();
        auto addBtn = [&] (juce::Rectangle<float> r, Action a, const juce::String& txt, const juce::String& tip,
                           bool on = false, int arg = 0, bool accent = false)
        {
            Hit h;
            h.r = r; h.kind = HitKind::button; h.act = a; h.text = txt; h.tip = tip;
            h.on = on; h.arg = arg; h.accent = accent;
            hits.push_back (std::move (h));
        };

        // ---- Header controls (y: 8..34) ----
        addBtn ({ 214, 9, 22, 24 },  Action::prevPreset,    triLeft(),  "Previous preset");
        addBtn ({ 238, 9, 162, 24 }, Action::presetMenu,    activePresetName, "Browse 111 factory presets");
        addBtn ({ 402, 9, 22, 24 },  Action::nextPreset,    triRight(), "Next preset");
        addBtn ({ 428, 9, 52, 24 },  Action::restorePreset, "Reset",    "Restore current preset to defaults");

        addBtn ({ 488, 9, 24, 24 },  Action::slotA,   "A", "Select comparison bank A", activeAb == 0, 0, activeAb == 0);
        addBtn ({ 514, 9, 24, 24 },  Action::slotB,   "B", "Select comparison bank B", activeAb == 1, 1, activeAb == 1);
        addBtn ({ 540, 9, 36, 24 },  Action::copyAb,  activeAb == 0 ? ("A" + arrowRight() + "B") : ("B" + arrowRight() + "A"), "Copy active bank to the other bank");

        addBtn ({ 582, 9, 38, 24 },  Action::undo, "Undo", "Undo last edit");
        addBtn ({ 622, 9, 38, 24 },  Action::redo, "Redo", "Redo last edit");

        const bool tracking = paramVal (vs::trackingModeIndex) > 0.5f;
        addBtn ({ 666, 9, 86, 24 },  Action::toggleTracking, tracking ? "Tracking" : "Mixing",
                "Toggle low-latency Tracking mode (~2 ms) vs full Mixing mode", tracking, 0, tracking);

        const bool followKey = paramVal (vs::followSongKeyIndex) > 0.5f;
        addBtn ({ 756, 9, 84, 24 },  Action::toggleFollowKey, followKey ? "Song Key" : "Manual Key",
                "Follow Song Info key or use instance manual key", followKey);

        addBtn ({ 846, 9, 54, 24 },  Action::togglePower, bypassed ? "Bypass" : "Active",
                "Master Active / Delay-Aligned Bypass", ! bypassed, 0, ! bypassed);
        addBtn ({ 904, 9, 38, 24 },  Action::sizeMenu, juce::String (juce::roundToInt (currentScale() * 100.0f)) + "%", "Window scale (50% - 200%)");
        addBtn ({ 946, 9, 24, 24 },  Action::help, "?", "Open Mr. Vocal Studio Help Guide");

        // ---- 6 Workspace tabs (y: 44..70) ----
        const float tabW = 156.0f;
        for (int i = 0; i < 6; ++i)
        {
            Hit t;
            t.r = { 14.0f + static_cast<float> (i) * (tabW + 4.0f), 44.0f, tabW, 26.0f };
            t.kind = HitKind::tab;
            t.act = Action::selectWorkspace;
            t.arg = i;
            t.text = "0" + juce::String (i + 1) + " " + kWorkspaceNames[static_cast<size_t> (i)];
            t.on = (workspace == i);
            t.tip = "Switch to " + juce::String (kWorkspaceNames[static_cast<size_t> (i)]) + " (key " + juce::String (i + 1) + ")";
            hits.push_back (std::move (t));
        }

        // ---- Workspace-specific interactive controls (body y: 76..450) ----
        if (workspace == 0) // Vocal Desk
        {
            addBtn ({ 660, 90, 146, 28 },  Action::runAnalyze,       "Analyze Vocal",  "Local-first vocal analysis (gain, register, sibilance, Auto EQ)", false, 0, true);
            addBtn ({ 814, 90, 144, 28 },  Action::runKeyFinder,     "Smart Key Finder", "Detect ranked key & scale candidates from audio");
            addBtn ({ 660, 126, 146, 24 }, Action::toggleLevelMatch, "Level Match", "Audition dry/wet matched within +/-6 dB", paramVal (vs::levelMatchAuditionIndex) > 0.5f);
            addBtn ({ 814, 126, 144, 24 }, Action::toggleCeiling,    "Safety Ceiling", "Post-blend peak ceiling guard", paramVal (vs::ceilingEnabledIndex) > 0.5f);
            addBtn ({ 660, 412, 144, 26 }, Action::applyProposal,    "Apply Proposal", "Commit local proposal in one undo step", false, 0, true);
            addBtn ({ 814, 412, 144, 26 }, Action::cancelProposal,   "Discard",        "Discard pending proposal and restore baseline");
            // Interactive sliders for Analyzer Mix, Stabilizer, Breath Atten
            const int deskParams[3] { vs::analyzerMixIndex, vs::stabilizerStrengthIndex, vs::breathAttenDbIndex };
            for (int k = 0; k < 3; ++k)
            {
                Hit sl;
                sl.r = { 660.0f, 168.0f + static_cast<float> (k) * 44.0f, 298.0f, 34.0f };
                sl.kind = HitKind::slider;
                sl.act = Action::paramDial;
                sl.param = deskParams[k];
                sl.text = vs::specs()[static_cast<size_t> (deskParams[k])].name;
                hits.push_back (std::move (sl));
            }
        }
        else if (workspace == 1) // Quick Mix (4 cards: Dynamics, Tone incl. Mr. Soother, Space, SFX)
        {
            const float cw = 468.0f, ch = 176.0f;
            const char* titles[4] { "Dynamics", "Tone & Mr. Soother", "Space", "SFX & Motion" };
            const int stageRef[4] { 4, 3, 10, 6 }; // FET, Mr. Soother, Space, Drive
            for (int c = 0; c < 4; ++c)
            {
                const float x = 16.0f + static_cast<float> (c % 2) * (cw + 12.0f);
                const float y = 84.0f + static_cast<float> (c / 2) * (ch + 12.0f);
                const int sIdx = std::min (stageRef[c], std::max (0, static_cast<int> (rackState.children.size()) - 1));
                const bool active = ! rackState.children.empty() && ! rackState.children[static_cast<size_t> (sIdx)].bypassed;
                const bool soloed = ! rackState.children.empty() && soloId == rackState.children[static_cast<size_t> (sIdx)].childId;
                addBtn ({ x + cw - 190, y + 10, 52, 22 }, Action::qmToggle, active ? "On" : "Off", juce::String ("Toggle ") + titles[c], active, sIdx, active);
                addBtn ({ x + cw - 134, y + 10, 44, 22 }, Action::qmSolo, "Solo", "Solo this section", soloed, sIdx);
                addBtn ({ x + cw - 86,  y + 10, 76, 22 }, Action::qmOpenRack, "In Rack", "Open in Signal Rack", false, sIdx);
            }
        }
        else if (workspace == 2) // Signal Rack (16-slot vertical rack + meters + inspector)
        {
            addBtn ({ 16, 82, 112, 24 }, Action::stageAdd, "+ Add Stage", "Insert built-in stage (up to 16 slots)", false, 0, true);
            addBtn ({ 134, 82, 86, 24 }, Action::stageDuplicate, "Duplicate", "Duplicate selected stage");
            addBtn ({ 226, 82, 74, 24 }, Action::stageRemove, "Remove", "Remove selected stage");
            addBtn ({ 306, 82, 92, 24 }, Action::stagePresets, "Module Bank", "Load native module preset (incl. 44 Mr. Soother presets)");

            const int visibleRows = 11;
            const int total = static_cast<int> (rackState.children.size());
            const int maxOff = std::max (0, total - visibleRows);
            rackScrollOffset = std::clamp (rackScrollOffset, 0, maxOff);
            for (int row = 0; row < visibleRows && (row + rackScrollOffset) < total; ++row)
            {
                const int idx = row + rackScrollOffset;
                const auto& st = rackState.children[static_cast<size_t> (idx)];
                const float y = 114.0f + static_cast<float> (row) * 30.0f;
                Hit rHit;
                rHit.r = { 16.0f, y, 224.0f, 26.0f };
                rHit.kind = HitKind::stageRow;
                rHit.act = Action::stageSelect;
                rHit.arg = idx;
                rHit.text = juce::String::fromUTF8 (st.label.c_str());
                rHit.on = (idx == selectedSlot);
                hits.push_back (std::move (rHit));

                addBtn ({ 244, y + 1, 34, 24 }, Action::stageBypass, st.bypassed ? "Off" : "On", "Toggle stage bypass", ! st.bypassed, idx, ! st.bypassed);
                addBtn ({ 280, y + 1, 24, 24 }, Action::stageSolo, "S", "Advanced latency-aligned Solo", soloId == st.childId, idx);
                addBtn ({ 306, y + 1, 24, 24 }, Action::stageLink, "L", "Toggle jump-free Macro Link", st.macroLinked, idx);
                addBtn ({ 332, y + 1, 24, 24 }, Action::stageLock, "K", "Lock stage against auto/assistant edits", st.locked, idx);
                addBtn ({ 358, y + 1, 20, 24 }, Action::stageUp,   "^", "Move stage up in signal order", false, idx);
                addBtn ({ 380, y + 1, 20, 24 }, Action::stageDown, "v", "Move stage down in signal order", false, idx);
            }

            // Right side: Twin VU/GR meters + Reset Clip + Inspector sliders for selected stage
            addBtn ({ 892, 86, 68, 22 }, Action::clipReset, "Clr Clip", "Reset latched peak/clip indicators");
            if (selectedSlot >= 0 && selectedSlot < total)
            {
                const auto& sel = rackState.children[static_cast<size_t> (selectedSlot)];
                if (sel.effectType == "mrSoother")
                    addBtn ({ 768, 214, 190, 24 }, Action::stagePresets, "Mr. Soother Bank (44)", "Recall any of the 44 Mr. Soother presets", false, selectedSlot, true);
                if (const auto et = dsp::effectTypeFromString (sel.effectType))
                {
                    const auto& sps = dsp::paramSpecs (*et);
                    const int showCount = std::min (6, static_cast<int> (sps.size()));
                    for (int k = 0; k < showCount; ++k)
                    {
                        Hit sl;
                        sl.r = { 422.0f + static_cast<float> (k % 2) * 272.0f,
                                 254.0f + static_cast<float> (k / 2) * 60.0f, 260.0f, 44.0f };
                        sl.kind = HitKind::slider;
                        sl.act = Action::childParamSlider;
                        sl.arg = selectedSlot;
                        sl.param = k;
                        sl.text = sps[static_cast<size_t> (k)].name;
                        sl.keyStr = sps[static_cast<size_t> (k)].id;
                        hits.push_back (std::move (sl));
                    }
                }
            }
        }
        else if (workspace == 3) // Reference Match
        {
            addBtn ({ 16, 84, 134, 26 },  Action::refRun,     "Analyze & Match", "Render candidate through detached rack and verify distances", false, 0, true);
            addBtn ({ 640, 84, 98, 26 },  Action::refAccept,  "Accept Match",    "Apply verified changes in one undo step", false, 0, true);
            addBtn ({ 746, 84, 96, 26 },  Action::refCancel,  "Cancel",          "Cancel pending reference match");
            addBtn ({ 850, 84, 112, 26 }, Action::refRestore, "Restore Prev",    "Restore immutable pre-match snapshot");

            Hit ms;
            ms.r = { 164.0f, 82.0f, 250.0f, 30.0f };
            ms.kind = HitKind::slider;
            ms.act = Action::paramDial;
            ms.param = vs::matchStrengthIndex;
            ms.text = "Match Strength";
            hits.push_back (std::move (ms));

            for (size_t i = 0; i < lastMatchReport.whatChanges.size() && i < 8; ++i)
            {
                const float y = 152.0f + static_cast<float> (i) * 34.0f;
                addBtn ({ 24, y + 4, 22, 22 }, Action::refToggleItem,
                        lastMatchReport.whatChanges[i].included ? "x" : "",
                        "Include or exclude this proposed change",
                        lastMatchReport.whatChanges[i].included, static_cast<int> (i));
            }
        }
        else if (workspace == 4) // Moments (12 Moment action cards)
        {
            addBtn ({ 816, 86, 144, 28 }, Action::momentApply, "Apply Moment", "Apply selected Moment to phrase selection", false, selectedMoment, true);
            const auto& moms = vs::allMoments();
            const float cw = 228.0f, ch = 82.0f;
            for (int i = 0; i < vs::momentCount; ++i)
            {
                Hit mc;
                mc.r = { 16.0f + static_cast<float> (i % 4) * (cw + 12.0f),
                         172.0f + static_cast<float> (i / 4) * (ch + 10.0f), cw, ch };
                mc.kind = HitKind::momentCard;
                mc.act = Action::momentSelect;
                mc.arg = i;
                mc.text = moms[static_cast<size_t> (i)].name;
                mc.subtext = moms[static_cast<size_t> (i)].description;
                mc.on = (i == selectedMoment);
                hits.push_back (std::move (mc));
            }
        }
        else if (workspace == 5) // Preset Library
        {
            for (int i = 0; i < 13; ++i)
            {
                Hit f;
                f.r = { 16.0f, 84.0f + static_cast<float> (i) * 21.0f, 178.0f, 19.0f };
                f.kind = HitKind::filterItem;
                f.act = Action::libFilter;
                f.arg = i;
                f.text = kRoleFilters[static_cast<size_t> (i)];
                f.on = (libRoleFilter == i);
                hits.push_back (std::move (f));
            }
            for (int c = 0; c < 5; ++c)
            {
                Hit fc;
                fc.r = { 16.0f, 368.0f + static_cast<float> (c) * 16.0f, 178.0f, 15.0f };
                fc.kind = HitKind::filterItem;
                fc.act = Action::libCollection;
                fc.arg = c;
                fc.text = kCollectionNames[static_cast<size_t> (c)];
                fc.on = (libCollectionFilter == c);
                hits.push_back (std::move (fc));
            }
            addBtn ({ 208, 84, 96, 24 }, Action::libSaveCopy, "Save Copy", "Save personal copy of current rack");
            addBtn ({ 310, 84, 108, 24 }, Action::libExport,  "Export JSON", "Export validated portable preset JSON");
            addBtn ({ 424, 84, 108, 24 }, Action::libImport,  "Import JSON", "Import and validate portable preset JSON");

            const auto visible = filteredPresetIndices();
            const int rows = 10;
            const int maxOff = std::max (0, static_cast<int> (visible.size()) - rows);
            libScrollOffset = std::clamp (libScrollOffset, 0, maxOff);
            const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
            for (int r = 0; r < rows && (r + libScrollOffset) < static_cast<int> (visible.size()); ++r)
            {
                const int pIdx = visible[static_cast<size_t> (r + libScrollOffset)];
                const auto& p = bank[static_cast<size_t> (pIdx)];
                const float y = 116.0f + static_cast<float> (r) * 32.0f;
                Hit pr;
                pr.r = { 208.0f, y, 714.0f, 28.0f };
                pr.kind = HitKind::presetRow;
                pr.act = Action::libPresetLoad;
                pr.arg = pIdx;
                pr.text = juce::String::fromUTF8 (p.name.c_str());
                pr.subtext = juce::String::fromUTF8 (p.description.c_str());
                pr.on = (p.id == rackState.activePresetId);
                hits.push_back (std::move (pr));

                const bool fav = isFavourite (juce::String::fromUTF8 (p.id.c_str()));
                addBtn ({ 928, y + 2, 32, 24 }, Action::libPresetStar, starGlyph (fav), "Toggle favorite", fav, pIdx);
            }
        }

        // ---- Bottom Switchable 6-Knob Macro Bank (y: 458..552) ----
        addBtn ({ 16, 468, 92, 34 }, Action::selectMacroBank, "Primary",  "Primary macros: Warmth, Presence, Air, Comp, De-Esser, Drive", macroBank == 0, 0, macroBank == 0);
        addBtn ({ 16, 508, 92, 34 }, Action::selectMacroBank, "Creative", "Creative macros: Tune, Width, Space, Punch, Motion, Mix", macroBank == 1, 1, macroBank == 1);

        const int baseMacroIdx = (macroBank == 0) ? vs::macroWarmthIndex : vs::macroTuneIndex;
        const float dialW = 136.0f;
        for (int i = 0; i < 6; ++i)
        {
            const int pIdx = baseMacroIdx + i;
            Hit d;
            d.r = { 122.0f + static_cast<float> (i) * (dialW + 6.0f), 460.0f, dialW, 92.0f };
            d.kind = HitKind::dial;
            d.act = Action::paramDial;
            d.param = pIdx;
            d.text = vs::specs()[static_cast<size_t> (pIdx)].name;
            d.tip = "Drag vertically to adjust " + d.text + " (Shift for fine, double-click resets)";
            hits.push_back (std::move (d));
        }
    }

    // ==============================================================================================
    // Painting (100% Design Tokens via ui::colour)
    // ==============================================================================================
    void MrVocalStudioView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        juce::Graphics::ScopedSaveState ss (g);
        g.addTransform (juce::AffineTransform::scale (s).translated (ox, oy));

        // Chassis frame
        const juce::Rectangle<float> frame (0.0f, 0.0f, static_cast<float> (baseWidth), static_cast<float> (baseHeight));
        g.setColour (colour::panel);
        g.fillRect (frame);

        paintHeader (g);
        paintTabs (g);

        const juce::Rectangle<float> body (14.0f, 76.0f, static_cast<float> (baseWidth) - 28.0f, 376.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (body, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (body, size::radius, 1.0f);

        switch (workspace)
        {
            case 0: paintVocalDesk (g, body); break;
            case 1: paintQuickMix (g, body); break;
            case 2: paintSignalRack (g, body); break;
            case 3: paintReferenceMatch (g, body); break;
            case 4: paintMoments (g, body); break;
            case 5: paintPresetLibrary (g, body); break;
            default: break;
        }

        const juce::Rectangle<float> macroStrip (14.0f, 456.0f, static_cast<float> (baseWidth) - 28.0f, 98.0f);
        paintMacroStrip (g, macroStrip);

        // Paint interactive controls & dials
        for (size_t i = 0; i < hits.size(); ++i)
        {
            const bool hov = (static_cast<int> (i) == hoverHit);
            if (hits[i].kind == HitKind::dial)
                paintDial (g, hits[i], hov);
            else
                paintHitControl (g, hits[i], hov);
        }

        // Bypassed visual veil banner
        if (bypassed)
        {
            g.setColour (colour::panel.withAlpha (0.42f));
            g.fillRoundedRectangle (body, size::radius);
            const juce::Rectangle<float> pill (body.getCentreX() - 120.0f, body.getCentreY() - 18.0f, 240.0f, 36.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (pill, size::radius);
            g.setColour (colour::warning);
            g.drawRoundedRectangle (pill, size::radius, 1.5f);
            g.setColour (colour::text);
            g.setFont (font (12.5f, Weight::semibold));
            g.drawText ("BYPASSED (DELAY-ALIGNED DRY)", pill.toNearestInt(), juce::Justification::centred);
        }
    }

    void MrVocalStudioView::paintHeader (juce::Graphics& g)
    {
        g.setColour (colour::raised);
        g.fillRect (0.0f, 0.0f, static_cast<float> (baseWidth), 40.0f);
        g.setColour (colour::hairline);
        g.fillRect (0.0f, 40.0f, static_cast<float> (baseWidth), 1.0f);

        // Identity outline glyph (vocal microphone capsule + stand on 24-unit grid)
        const juce::Rectangle<float> iconBox (14.0f, 9.0f, 22.0f, 22.0f);
        g.setColour (safeAccentOn (colour::raised));
        g.drawRoundedRectangle (iconBox.getX() + 7.0f, iconBox.getY() + 2.0f, 8.0f, 11.0f, 4.0f, 1.6f);
        juce::Path arc;
        arc.addCentredArc (iconBox.getCentreX(), iconBox.getY() + 10.0f, 6.5f, 6.5f, 0.0f, kPi * 0.55f, kPi * 1.45f, true);
        g.strokePath (arc, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.drawLine (iconBox.getCentreX(), iconBox.getY() + 16.5f, iconBox.getCentreX(), iconBox.getBottom() - 1.5f, 1.5f);
        g.drawLine (iconBox.getCentreX() - 4.0f, iconBox.getBottom() - 1.5f, iconBox.getCentreX() + 4.0f, iconBox.getBottom() - 1.5f, 1.5f);

        g.setColour (colour::text);
        g.setFont (font (13.5f, Weight::semibold));
        g.drawText ("Mr. Vocal Studio", 42, 6, 166, 16, juce::Justification::centredLeft, true);

        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        juce::String chName = ch == 0 ? "Master" : ("Ch " + juce::String (ch));
        if (ch > 0 && ch < static_cast<int> (mixer.size()) && ! mixer[static_cast<size_t> (ch)].name.empty())
            chName += " " + dotGlyph() + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str());
        g.setColour (safeDimOn (colour::raised));
        g.setFont (monoFont (9.5f));
        g.drawText (chName, 42, 22, 166, 13, juce::Justification::centredLeft, true);
    }

    void MrVocalStudioView::paintTabs (juce::Graphics& g)
    {
        g.setColour (colour::panel);
        g.fillRect (0.0f, 41.0f, static_cast<float> (baseWidth), 33.0f);
    }

    void MrVocalStudioView::paintVocalDesk (juce::Graphics& g, juce::Rectangle<float> body)
    {
        // Left: Large Waveform & Pitch Trace Plot
        const juce::Rectangle<float> plot (body.getX() + 10.0f, body.getY() + 10.0f, 622.0f, 356.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (plot, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (plot, size::radiusSmall, 1.0f);

        // Plot header: Pitch readout, Key & Tempo, Latency
        const auto keyStr = keyScaleLabel (static_cast<int> (std::lround (paramVal (vs::manualKeyIndex))),
                                           static_cast<int> (std::lround (paramVal (vs::manualScaleIndex))));
        const juce::String topInfo = "Pitch: " + midiNoteLabel (tel.detectedMidi)
            + (tel.detectedPitchHz > 10.0f ? (" (" + juce::String (tel.detectedPitchHz, 1) + " Hz)") : " (Idle)")
            + "   |   " + (paramVal (vs::followSongKeyIndex) > 0.5f ? "Song Key: " : "Manual: ") + keyStr
            + "   |   " + juce::String (juce::roundToInt (studio.project().bpm)) + " BPM"
            + "   |   Latency: " + juce::String (tel.totalLatencyMs, 1) + " ms";
        g.setColour (colour::text);
        g.setFont (monoFont (10.5f));
        g.drawText (topInfo, plot.toNearestInt().reduced (10, 6).removeFromTop (18), juce::Justification::centredLeft, true);

        // Waveform grid
        const juce::Rectangle<float> waveRect = plot.reduced (12.0f, 34.0f).withTrimmedBottom (46.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (waveRect, 4.0f);
        g.setColour (colour::gridBeat);
        g.drawHorizontalLine (juce::roundToInt (waveRect.getCentreY()), waveRect.getX(), waveRect.getRight());
        for (int i = 1; i < 8; ++i)
            g.drawVerticalLine (juce::roundToInt (waveRect.getX() + waveRect.getWidth() * static_cast<float> (i) / 8.0f),
                                waveRect.getY(), waveRect.getBottom());

        // Input waveform (dim) & Output waveform (accent)
        juce::Path inPath, outPath, pitchPath;
        const float midY = waveRect.getCentreY();
        const float ampY = waveRect.getHeight() * 0.44f;
        for (int i = 0; i < vs::waveformPoints; ++i)
        {
            const float x = waveRect.getX() + waveRect.getWidth() * static_cast<float> (i) / static_cast<float> (vs::waveformPoints - 1);
            const float yIn  = midY - tel.inputWave[static_cast<size_t> (i)] * ampY;
            const float yOut = midY - tel.outputWave[static_cast<size_t> (i)] * ampY;
            if (i == 0) { inPath.startNewSubPath (x, yIn); outPath.startNewSubPath (x, yOut); }
            else        { inPath.lineTo (x, yIn); outPath.lineTo (x, yOut); }

            // Pitch contour overlay
            const float pOff = std::sin (static_cast<float> (i) * 0.14f) * 18.0f;
            const float yP = waveRect.getY() + waveRect.getHeight() * 0.30f + pOff;
            if (i == 0) pitchPath.startNewSubPath (x, yP);
            else        pitchPath.lineTo (x, yP);
        }
        g.setColour (safeDimOn (colour::canvas).withAlpha (0.55f));
        g.strokePath (inPath, juce::PathStrokeType (1.2f));
        g.setColour (safeAccentOn (colour::canvas));
        g.strokePath (outPath, juce::PathStrokeType (1.8f));
        g.setColour (colour::band4);
        g.strokePath (pitchPath, juce::PathStrokeType (1.5f));

        // Bottom telemetry strip inside Vocal Desk plot
        const auto strip = plot.reduced (12.0f, 10.0f).removeFromBottom (38.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (strip, 4.0f);
        g.setColour (colour::text);
        g.setFont (monoFont (10.0f));
        const juce::String regNames[4] { "Auto", "Low", "Mid", "High" };
        const juce::String regStr = regNames[std::clamp (lastAnalysis.valid ? lastAnalysis.suggestedRegister : static_cast<int> (std::lround (paramVal (vs::voiceRegisterIndex))), 0, 3)];
        const juce::String botLine = "In VU: " + juce::String (tel.inputVuDbL, 1) + " dBFS   Out VU: " + juce::String (tel.outputVuDbL, 1)
            + " dBFS   |   Register: " + regStr + "   |   Stabilizer: " + juce::String (tel.stabilizerTiltDb, 1)
            + " dB   |   Breath: " + juce::String (tel.breathReductionDb, 1) + " dB";
        g.drawText (botLine, strip.toNearestInt().reduced (8, 2).removeFromTop (16), juce::Justification::centredLeft, true);
        g.setColour (safeDimOn (colour::raised));
        g.drawText (statusLine.isNotEmpty() ? statusLine : "Local-first vocal desk: click Analyze Vocal or adjust Primary/Creative macros below.",
                    strip.toNearestInt().reduced (8, 2).removeFromBottom (16), juce::Justification::centredLeft, true);

        // Right panel: Local Assistant & Analysis Summary Card
        const juce::Rectangle<float> rightPanel (650.0f, body.getY() + 10.0f, 314.0f, 356.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (rightPanel, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (rightPanel, size::radiusSmall, 1.0f);

        // Proposal summary box (y: 304..404)
        const juce::Rectangle<float> propBox (660.0f, 304.0f, 294.0f, 100.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (propBox, 4.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (propBox, 4.0f, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (11.0f, Weight::semibold));
        g.drawText ("CO-PRODUCER & Local Proposal", propBox.toNearestInt().reduced (8, 4).removeFromTop (16), juce::Justification::centredLeft);
        g.setColour (safeDimOn (colour::raised));
        g.setFont (monoFont (9.8f));
        juce::String summary;
        if (lastAnalysis.valid)
        {
            summary = "Trim: " + juce::String (lastAnalysis.proposedInputTrimDb, 1) + " dB  |  Auto EQ: "
                    + juce::String (static_cast<int> (lastAnalysis.correctiveCuts.size())) + " cuts"
                    + "\nSibilance: " + (lastAnalysis.sibilanceDetected ? (juce::String (juce::roundToInt (lastAnalysis.sibilanceFreqHz)) + " Hz") : "Clean")
                    + "  |  Mr. Soother: Opt-in (Off)";
            if (! lastKeyAnalysis.candidates.empty())
                summary += "\nKey Finder: " + juce::String::fromUTF8 (lastKeyAnalysis.candidates[0].name.c_str())
                        + " (" + juce::String (juce::roundToInt (lastKeyAnalysis.candidates[0].confidence * 100.0f)) + "%)";
        }
        else
        {
            summary = "Run Analyze Vocal to inspect trim, voiced register,\nsibilance band, Auto EQ cuts and key candidates.\nAll edits preview safely before one-step undo apply.";
        }
        g.drawFittedText (summary, propBox.toNearestInt().reduced (8, 22), juce::Justification::topLeft, 4);
    }

    void MrVocalStudioView::paintQuickMix (juce::Graphics& g, juce::Rectangle<float> body)
    {
        const float cw = 468.0f, ch = 176.0f;
        const char* titles[4] { "Dynamics", "Tone & Mr. Soother", "Space", "SFX & Motion" };
        const char* subs[4] {
            "Gate  |  Mr FET  |  De-esser  |  Safety Limit",
            "Studio EQ  |  03b Mr. Soother (Bypassed Default)  |  Stabilizer",
            "Echo Delay (Tempo Sync)  |  Space Reverb  |  Ducking",
            "Double  |  Chorus  |  Drive  |  Reverse Swell  |  Stutter"
        };
        for (int c = 0; c < 4; ++c)
        {
            const juce::Rectangle<float> card (16.0f + static_cast<float> (c % 2) * (cw + 12.0f),
                                               body.getY() + 8.0f + static_cast<float> (c / 2) * (ch + 12.0f), cw, ch);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, size::radiusSmall);
            g.setColour (colour::line);
            g.drawRoundedRectangle (card, size::radiusSmall, 1.0f);

            g.setColour (bandCol (c));
            g.fillRoundedRectangle (card.getX() + 10.0f, card.getY() + 12.0f, 4.0f, 20.0f, 2.0f);

            g.setColour (colour::text);
            g.setFont (font (13.5f, Weight::semibold));
            g.drawText (titles[c], juce::roundToInt (card.getX() + 20.0f), juce::roundToInt (card.getY() + 10.0f), 250, 20, juce::Justification::centredLeft);
            g.setColour (safeDimOn (colour::panel));
            g.setFont (monoFont (10.0f));
            g.drawText (subs[c], juce::roundToInt (card.getX() + 20.0f), juce::roundToInt (card.getY() + 34.0f), 430, 16, juce::Justification::centredLeft, true);

            // Live section telemetry bars sharing canonical rack state
            const auto inner = card.reduced (16.0f, 56.0f).withTrimmedBottom (-40.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (inner, 4.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (10.5f));

            juce::String detail;
            if (c == 0)
                detail = "Comp Macro: " + formatParamValue (vs::macroCompIndex, paramVal (vs::macroCompIndex))
                       + "   |   De-Esser: " + formatParamValue (vs::macroDeEsserIndex, paramVal (vs::macroDeEsserIndex))
                       + "\nBreath Atten: " + formatParamValue (vs::breathAttenDbIndex, paramVal (vs::breathAttenDbIndex))
                       + "   |   FET GR: " + juce::String (tel.children[4].gainReductionDb, 1) + " dB";
            else if (c == 1)
                detail = "Warmth: " + formatParamValue (vs::macroWarmthIndex, paramVal (vs::macroWarmthIndex))
                       + "   Presence: " + formatParamValue (vs::macroPresenceIndex, paramVal (vs::macroPresenceIndex))
                       + "   Air: " + formatParamValue (vs::macroAirIndex, paramVal (vs::macroAirIndex))
                       + "\nMr. Soother Cut: " + juce::String (tel.sootherDeepestCutDb, 1) + " dB   |   Stabilizer: "
                       + formatParamValue (vs::stabilizerStrengthIndex, paramVal (vs::stabilizerStrengthIndex));
            else if (c == 2)
                detail = "Space Macro: " + formatParamValue (vs::macroSpaceIndex, paramVal (vs::macroSpaceIndex))
                       + "   |   Tempo: " + juce::String (juce::roundToInt (studio.project().bpm)) + " BPM"
                       + "\nEcho & Space Reverb share aligned wet/dry paths in Signal Rack.";
            else
                detail = "Drive: " + formatParamValue (vs::macroDriveIndex, paramVal (vs::macroDriveIndex))
                       + "   Width: " + formatParamValue (vs::macroWidthIndex, paramVal (vs::macroWidthIndex))
                       + "   Motion: " + formatParamValue (vs::macroMotionIndex, paramVal (vs::macroMotionIndex))
                       + "\nSwell: " + formatParamValue (vs::swellAmountIndex, paramVal (vs::swellAmountIndex))
                       + "   |   Stutter Rate: " + formatParamValue (vs::stutterRateIndex, paramVal (vs::stutterRateIndex));

            g.drawFittedText (detail, inner.toNearestInt().reduced (10, 8), juce::Justification::topLeft, 3);
        }
    }

    void MrVocalStudioView::paintSignalRack (juce::Graphics& g, juce::Rectangle<float> body)
    {
        // Right top: Twin Analog-Style VU & GR Meters Card
        const juce::Rectangle<float> meterCard (414.0f, body.getY() + 6.0f, 550.0f, 118.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (meterCard, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (meterCard, size::radiusSmall, 1.0f);

        g.setColour (colour::text);
        g.setFont (font (11.5f, Weight::semibold));
        g.drawText ("Signal Rack Metering  (" + juce::String (static_cast<int> (rackState.children.size())) + " / 16 Slots  "
                    + dotGlyph() + "  Latency: " + juce::String (tel.totalLatencySamples) + " smp / " + juce::String (tel.totalLatencyMs, 1) + " ms)",
                    424, 86, 460, 18, juce::Justification::centredLeft, true);

        auto drawMeterBar = [&] (float x, float y, float w, const juce::String& lbl, float dbVal, bool isGr)
        {
            g.setColour (safeDimOn (colour::panel));
            g.setFont (monoFont (9.5f));
            g.drawText (lbl, juce::roundToInt (x), juce::roundToInt (y), 52, 14, juce::Justification::centredLeft);
            const juce::Rectangle<float> tr (x + 54.0f, y + 2.0f, w - 114.0f, 10.0f);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (tr, 3.0f);
            const float norm = isGr
                                   ? std::clamp (-dbVal / 18.0f, 0.0f, 1.0f)
                                   : std::clamp ((dbVal + 60.0f) / 60.0f, 0.0f, 1.0f);
            g.setColour (isGr ? colour::warning : (dbVal > -3.0f ? colour::meterHigh : dbVal > -12.0f ? colour::meterMid : colour::meterLow));
            if (isGr)
                g.fillRoundedRectangle (tr.getRight() - tr.getWidth() * norm, tr.getY(), tr.getWidth() * norm, tr.getHeight(), 3.0f);
            else
                g.fillRoundedRectangle (tr.getX(), tr.getY(), tr.getWidth() * norm, tr.getHeight(), 3.0f);
            g.setColour (colour::text);
            g.drawText (juce::String (dbVal, 1) + " dB", juce::roundToInt (tr.getRight() + 4.0f), juce::roundToInt (y), 56, 14, juce::Justification::centredRight);
        };

        drawMeterBar (424.0f, 114.0f, 260.0f, "In VU",  tel.inputVuDbL, false);
        drawMeterBar (424.0f, 134.0f, 260.0f, "Out VU", tel.outputVuDbL, false);
        drawMeterBar (424.0f, 154.0f, 260.0f, "Peak",   std::max (tel.outputPeakDbL, tel.outputPeakDbR), false);

        const float selGr = (selectedSlot >= 0 && selectedSlot < vs::maxSlots) ? tel.children[static_cast<size_t> (selectedSlot)].gainReductionDb : 0.0f;
        drawMeterBar (696.0f, 114.0f, 260.0f, "Stage GR", selGr, true);
        drawMeterBar (696.0f, 134.0f, 260.0f, "Soother",  -tel.sootherDeepestCutDb, true);
        drawMeterBar (696.0f, 154.0f, 260.0f, "Breath",   tel.breathReductionDb, true);

        // Right bottom: Inline Module Inspector for selected stage
        const juce::Rectangle<float> insp (414.0f, 206.0f, 550.0f, 240.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (insp, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (insp, size::radiusSmall, 1.0f);

        if (selectedSlot >= 0 && selectedSlot < static_cast<int> (rackState.children.size()))
        {
            const auto& sel = rackState.children[static_cast<size_t> (selectedSlot)];
            g.setColour (colour::text);
            g.setFont (font (13.0f, Weight::semibold));
            g.drawText (juce::String::fromUTF8 (sel.label.c_str()) + "  (" + juce::String::fromUTF8 (sel.effectType.c_str()) + ")",
                        426, 214, 330, 22, juce::Justification::centredLeft, true);
            g.setColour (safeDimOn (colour::panel));
            g.setFont (monoFont (9.5f));
            const juce::String flags = juce::String ("ID: ") + juce::String::fromUTF8 (sel.childId.c_str())
                + "  |  " + (sel.bypassed ? "Bypassed" : "Active")
                + "  |  " + (sel.macroLinked ? "Macro Linked" : "Unlinked")
                + (sel.locked ? "  |  LOCKED" : "");
            g.drawText (flags, 426, 234, 520, 14, juce::Justification::centredLeft, true);
        }
    }

    void MrVocalStudioView::paintReferenceMatch (juce::Graphics& g, juce::Rectangle<float> body)
    {
        // Left: "What changes"
        const juce::Rectangle<float> leftBox (16.0f, 120.0f, 466.0f, 324.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (leftBox, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (leftBox, size::radiusSmall, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (12.5f, Weight::semibold));
        g.drawText ("What changes", 26, 126, 220, 20, juce::Justification::centredLeft);
        g.setColour (safeDimOn (colour::panel));
        g.setFont (monoFont (9.5f));
        g.drawText ("Mr. Soother held unchanged by default", 230, 128, 244, 16, juce::Justification::centredRight);

        for (size_t i = 0; i < lastMatchReport.whatChanges.size() && i < 8; ++i)
        {
            const auto& item = lastMatchReport.whatChanges[i];
            const float y = 152.0f + static_cast<float> (i) * 34.0f;
            g.setColour (colour::raised);
            g.fillRoundedRectangle (52.0f, y, 420.0f, 28.0f, 4.0f);
            g.setColour (colour::text);
            g.setFont (font (11.0f, Weight::medium));
            g.drawText (juce::String::fromUTF8 (item.label.c_str()), 60, juce::roundToInt (y + 4), 210, 20, juce::Justification::centredLeft, true);
            g.setColour (safeDimOn (colour::raised));
            g.setFont (monoFont (10.0f));
            const juce::String delta = juce::String (item.beforeValue, 1) + " " + arrowRight() + " "
                + juce::String (item.proposedValue, 1) + " " + juce::String::fromUTF8 (item.unit.c_str());
            g.drawText (delta, 272, juce::roundToInt (y + 4), 192, 20, juce::Justification::centredRight, true);
        }

        // Right: "How close"
        const juce::Rectangle<float> rightBox (496.0f, 120.0f, 468.0f, 324.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (rightBox, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (rightBox, size::radiusSmall, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (12.5f, Weight::semibold));
        g.drawText ("How close (Verified Render)", 506, 126, 260, 20, juce::Justification::centredLeft);
        g.setColour (safeDimOn (colour::panel));
        g.setFont (monoFont (9.8f));
        g.drawText ("Loudness delta: " + juce::String (lastMatchReport.loudnessDiffLu, 1) + " LU", 760, 128, 196, 16, juce::Justification::centredRight);

        for (size_t i = 0; i < lastMatchReport.howClose.size() && i < 6; ++i)
        {
            const auto& row = lastMatchReport.howClose[i];
            const float y = 154.0f + static_cast<float> (i) * 48.0f;
            const juce::Rectangle<float> card (506.0f, y, 448.0f, 42.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 4.0f);
            g.setColour (colour::text);
            g.setFont (font (11.5f, Weight::semibold));
            g.drawText (juce::String::fromUTF8 (row.dimension.c_str()), 516, juce::roundToInt (y + 4), 160, 16, juce::Justification::centredLeft);
            g.setColour (safeDimOn (colour::raised));
            g.setFont (monoFont (9.5f));
            g.drawText ("Dist: " + juce::String (row.beforeDistance, 2) + " " + arrowRight() + " " + juce::String (row.afterDistance, 2)
                        + "  |  Conf: " + juce::String (juce::roundToInt (row.confidence * 100.0f)) + "%  |  " + juce::String::fromUTF8 (row.detail.c_str()),
                        516, juce::roundToInt (y + 22), 340, 14, juce::Justification::centredLeft, true);

            const auto verdictCol = (row.verdict == vs::MatchVerdict::matched || row.verdict == vs::MatchVerdict::closer)
                                        ? colour::success
                                        : (row.verdict == vs::MatchVerdict::further ? colour::danger : colour::warning);
            const juce::Rectangle<float> pill (844.0f, y + 9.0f, 102.0f, 22.0f);
            g.setColour (verdictCol.withAlpha (0.20f));
            g.fillRoundedRectangle (pill, 4.0f);
            g.setColour (verdictCol);
            g.drawRoundedRectangle (pill, 4.0f, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (9.5f));
            g.drawText (vs::matchVerdictLabel (row.verdict), pill.toNearestInt(), juce::Justification::centred, true);
        }
        juce::ignoreUnused (body);
    }

    void MrVocalStudioView::paintMoments (juce::Graphics& g, juce::Rectangle<float> body)
    {
        // Phrase waveform selection strip
        const juce::Rectangle<float> waveCard (16.0f, body.getY() + 8.0f, 948.0f, 76.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (waveCard, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (waveCard, size::radiusSmall, 1.0f);

        const auto& info = vs::momentInfo (static_cast<vs::MomentKind> (std::clamp (selectedMoment, 0, vs::momentCount - 1)));
        g.setColour (colour::text);
        g.setFont (font (12.0f, Weight::semibold));
        g.drawText ("Selected Moment: " + juce::String (info.name), 26, 88, 340, 18, juce::Justification::centredLeft);
        g.setColour (safeDimOn (colour::panel));
        g.setFont (monoFont (9.8f));
        g.drawText ("Pre-roll: " + juce::String (info.defaultPreRollSec, 2) + " s   |   Tail: "
                    + juce::String (info.defaultTailSec, 2) + " s   |   Fade: "
                    + juce::String (juce::roundToInt (info.defaultFadeMs)) + " ms   |   Reversible timeline edit",
                    26, 108, 760, 16, juce::Justification::centredLeft);

        // Visual phrase bracket bar
        const juce::Rectangle<float> bar (26.0f, 130.0f, 926.0f, 20.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (bar, 3.0f);
        const juce::Rectangle<float> selSpan (bar.getX() + bar.getWidth() * 0.42f, bar.getY() + 2.0f, bar.getWidth() * 0.24f, 16.0f);
        g.setColour (safeAccentOn (colour::canvas).withAlpha (0.35f));
        g.fillRoundedRectangle (selSpan, 3.0f);
        g.setColour (safeAccentOn (colour::canvas));
        g.drawRoundedRectangle (selSpan, 3.0f, 1.2f);
        g.setColour (colour::text);
        g.setFont (monoFont (9.0f));
        g.drawText ("Selected Phrase", selSpan.toNearestInt(), juce::Justification::centred);
    }

    void MrVocalStudioView::paintPresetLibrary (juce::Graphics& g, juce::Rectangle<float> body)
    {
        g.setColour (safeDimOn (colour::canvas));
        g.setFont (font (10.0f, Weight::semibold));
        g.drawText ("SIGNATURE COLLECTIONS", 18, 353, 176, 14, juce::Justification::centredLeft);

        const auto vis = filteredPresetIndices();
        g.setColour (safeDimOn (colour::canvas));
        g.setFont (monoFont (10.0f));
        g.drawText ("Showing " + juce::String (static_cast<int> (vis.size())) + " of 111 factory presets (read-only)  |  Singer Profile: "
                    + (rackState.singerProfileName.empty() ? juce::String ("Default") : juce::String::fromUTF8 (rackState.singerProfileName.c_str())),
                    542, 88, 418, 18, juce::Justification::centredRight, true);
        juce::ignoreUnused (body);
    }

    void MrVocalStudioView::paintMacroStrip (juce::Graphics& g, juce::Rectangle<float> strip)
    {
        g.setColour (colour::raised);
        g.fillRoundedRectangle (strip, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, size::radius, 1.0f);
    }

    void MrVocalStudioView::paintDial (juce::Graphics& g, const Hit& h, bool hovered)
    {
        const auto& sps = vs::specs();
        if (h.param < 0 || h.param >= static_cast<int> (sps.size()))
            return;
        const auto& sp = sps[static_cast<size_t> (h.param)];
        const float v = paramVal (h.param);
        const float norm = std::clamp ((v - sp.min) / std::max (1.0e-5f, sp.max - sp.min), 0.0f, 1.0f);

        const float cx = h.r.getCentreX();
        const float cy = h.r.getY() + 36.0f;
        const float rad = 22.0f;
        const float startA = kPi * 0.75f;
        const float endA   = kPi * 2.25f;
        const float valA   = startA + norm * (endA - startA);

        // Tick marks
        g.setColour (colour::lineStrong);
        for (int t = 0; t <= 10; ++t)
        {
            const float a = startA + (endA - startA) * static_cast<float> (t) / 10.0f;
            const float r0 = rad + 3.0f;
            const float r1 = rad + ((t % 5 == 0) ? 7.0f : 5.0f);
            g.drawLine (cx + std::cos (a) * r0, cy + std::sin (a) * r0,
                        cx + std::cos (a) * r1, cy + std::sin (a) * r1, (t % 5 == 0) ? 1.4f : 1.0f);
        }

        // Track & active arc
        juce::Path trackArc, valArc;
        trackArc.addCentredArc (cx, cy, rad + 1.0f, rad + 1.0f, 0.0f, startA + kPi * 0.5f, endA + kPi * 0.5f, true);
        valArc.addCentredArc (cx, cy, rad + 1.0f, rad + 1.0f, 0.0f, startA + kPi * 0.5f, valA + kPi * 0.5f, true);
        g.setColour (colour::line);
        g.strokePath (trackArc, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (safeAccentOn (colour::raised));
        g.strokePath (valArc, juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Knob cap & pointer
        g.setColour (hovered ? colour::controlHover : colour::control);
        g.fillEllipse (cx - (rad - 3.0f), cy - (rad - 3.0f), (rad - 3.0f) * 2.0f, (rad - 3.0f) * 2.0f);
        g.setColour (hovered ? safeAccentOn (colour::raised) : colour::lineStrong);
        g.drawEllipse (cx - (rad - 3.0f), cy - (rad - 3.0f), (rad - 3.0f) * 2.0f, (rad - 3.0f) * 2.0f, 1.2f);
        g.setColour (colour::text);
        g.drawLine (cx, cy, cx + std::cos (valA) * (rad - 6.0f), cy + std::sin (valA) * (rad - 6.0f), 2.0f);

        // Label & inset value readout
        g.setColour (colour::text);
        g.setFont (font (10.5f, Weight::semibold));
        g.drawText (h.text, juce::roundToInt (h.r.getX()), juce::roundToInt (h.r.getBottom() - 28.0f),
                    juce::roundToInt (h.r.getWidth()), 13, juce::Justification::centred, true);

        const juce::Rectangle<float> valBox (cx - 28.0f, h.r.getBottom() - 14.0f, 56.0f, 13.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (valBox, 3.0f);
        g.setColour (safeDimOn (colour::canvas));
        g.setFont (monoFont (9.2f));
        g.drawText (formatParamValue (h.param, v), valBox.toNearestInt(), juce::Justification::centred, true);
    }

    void MrVocalStudioView::paintHitControl (juce::Graphics& g, const Hit& h, bool hovered)
    {
        if (h.kind == HitKind::slider)
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (h.r, 4.0f);
            g.setColour (hovered ? safeAccentOn (colour::raised) : colour::line);
            g.drawRoundedRectangle (h.r, 4.0f, 1.0f);

            float norm = 0.0f;
            juce::String valStr;
            if (h.act == Action::paramDial && h.param >= 0)
            {
                const auto& sp = vs::specs()[static_cast<size_t> (h.param)];
                const float v = paramVal (h.param);
                norm = std::clamp ((v - sp.min) / std::max (1.0e-5f, sp.max - sp.min), 0.0f, 1.0f);
                valStr = formatParamValue (h.param, v);
            }
            else if (h.act == Action::childParamSlider && h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
            {
                const auto& c = rackState.children[static_cast<size_t> (h.arg)];
                if (const auto et = dsp::effectTypeFromString (c.effectType))
                {
                    const auto& sp = dsp::paramSpecs (*et)[static_cast<size_t> (h.param)];
                    const float v = c.params.count (sp.id) ? c.params.at (sp.id) : sp.defaultValue;
                    norm = std::clamp ((v - sp.min) / std::max (1.0e-5f, sp.max - sp.min), 0.0f, 1.0f);
                    valStr = juce::String (v, 1) + (juce::String (sp.unit).isEmpty() ? "" : (" " + juce::String (sp.unit)));
                }
            }
            g.setColour (colour::text);
            g.setFont (font (10.5f, Weight::medium));
            g.drawText (h.text, juce::roundToInt (h.r.getX() + 8.0f), juce::roundToInt (h.r.getY() + 3.0f),
                        juce::roundToInt (h.r.getWidth() * 0.6f), 14, juce::Justification::centredLeft, true);
            g.setColour (safeDimOn (colour::raised));
            g.setFont (monoFont (10.0f));
            g.drawText (valStr, juce::roundToInt (h.r.getX() + h.r.getWidth() * 0.55f), juce::roundToInt (h.r.getY() + 3.0f),
                        juce::roundToInt (h.r.getWidth() * 0.42f), 14, juce::Justification::centredRight, true);

            const juce::Rectangle<float> tr (h.r.getX() + 8.0f, h.r.getBottom() - 10.0f, h.r.getWidth() - 16.0f, 5.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (tr, 2.5f);
            g.setColour (safeAccentOn (colour::raised));
            g.fillRoundedRectangle (tr.getX(), tr.getY(), tr.getWidth() * norm, tr.getHeight(), 2.5f);
            return;
        }

        if (h.kind == HitKind::momentCard)
        {
            g.setColour (h.on ? colour::controlHover : colour::panel);
            g.fillRoundedRectangle (h.r, size::radiusSmall);
            g.setColour (h.on ? safeAccentOn (colour::panel) : (hovered ? colour::lineStrong : colour::line));
            g.drawRoundedRectangle (h.r, size::radiusSmall, h.on ? 1.8f : 1.0f);
            g.setColour (bandCol (h.arg));
            g.fillRoundedRectangle (h.r.getX() + 8.0f, h.r.getY() + 10.0f, 4.0f, 16.0f, 2.0f);
            g.setColour (colour::text);
            g.setFont (font (11.5f, Weight::semibold));
            g.drawText (h.text, juce::roundToInt (h.r.getX() + 18.0f), juce::roundToInt (h.r.getY() + 8.0f),
                        juce::roundToInt (h.r.getWidth() - 26.0f), 18, juce::Justification::centredLeft, true);
            g.setColour (safeDimOn (colour::panel));
            g.setFont (font (9.8f));
            g.drawFittedText (h.subtext, h.r.toNearestInt().reduced (10, 28), juce::Justification::topLeft, 3);
            return;
        }

        if (h.kind == HitKind::presetRow)
        {
            g.setColour (h.on ? colour::controlHover : (hovered ? colour::control : colour::panel));
            g.fillRoundedRectangle (h.r, 4.0f);
            g.setColour (h.on ? safeAccentOn (colour::panel) : colour::hairline);
            g.drawRoundedRectangle (h.r, 4.0f, h.on ? 1.4f : 1.0f);
            g.setColour (colour::text);
            g.setFont (font (11.0f, h.on ? Weight::semibold : Weight::medium));
            g.drawText (h.text, juce::roundToInt (h.r.getX() + 8.0f), juce::roundToInt (h.r.getY() + 4.0f), 216, 20, juce::Justification::centredLeft, true);
            g.setColour (safeDimOn (colour::panel));
            g.setFont (font (10.0f));
            g.drawText (h.subtext, juce::roundToInt (h.r.getX() + 230.0f), juce::roundToInt (h.r.getY() + 4.0f),
                        juce::roundToInt (h.r.getWidth() - 240.0f), 20, juce::Justification::centredLeft, true);
            return;
        }

        if (h.kind == HitKind::stageRow)
        {
            g.setColour (h.on ? colour::controlHover : (hovered ? colour::control : colour::panel));
            g.fillRoundedRectangle (h.r, 4.0f);
            g.setColour (h.on ? safeAccentOn (colour::panel) : colour::line);
            g.drawRoundedRectangle (h.r, 4.0f, h.on ? 1.5f : 1.0f);
            g.setColour (bandCol (h.arg));
            g.fillRoundedRectangle (h.r.getX() + 5.0f, h.r.getY() + 5.0f, 3.0f, h.r.getHeight() - 10.0f, 1.5f);
            g.setColour (colour::text);
            g.setFont (font (10.8f, h.on ? Weight::semibold : Weight::medium));
            g.drawText (h.text, h.r.toNearestInt().withTrimmedLeft (14).withTrimmedRight (6), juce::Justification::centredLeft, true);
            return;
        }

        if (h.kind == HitKind::tab)
        {
            g.setColour (h.on ? colour::accent : (hovered ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (h.r, size::radiusSmall);
            g.setColour (h.on ? colour::accent : colour::line);
            g.drawRoundedRectangle (h.r, size::radiusSmall, 1.0f);
            g.setColour (h.on ? colour::onAccent : colour::text);
            g.setFont (font (11.0f, h.on ? Weight::semibold : Weight::medium));
            g.drawText (h.text, h.r.toNearestInt(), juce::Justification::centred, true);
            return;
        }

        if (h.kind == HitKind::filterItem)
        {
            g.setColour (h.on ? colour::accent : (hovered ? colour::controlHover : colour::panel));
            g.fillRoundedRectangle (h.r, 3.0f);
            g.setColour (h.on ? colour::onAccent : colour::text);
            g.setFont (font (10.0f, h.on ? Weight::semibold : Weight::regular));
            g.drawText (h.text, h.r.toNearestInt().reduced (6, 0), juce::Justification::centredLeft, true);
            return;
        }

        // Standard button / chip
        const bool filledAccent = h.accent && (h.on || h.act == Action::runAnalyze || h.act == Action::applyProposal
                                               || h.act == Action::stageAdd || h.act == Action::refRun
                                               || h.act == Action::refAccept || h.act == Action::momentApply
                                               || h.act == Action::stagePresets);
        const auto bg = filledAccent ? colour::accent : (h.on ? colour::controlHover : (hovered ? colour::controlHover : colour::control));
        g.setColour (bg);
        g.fillRoundedRectangle (h.r, size::radiusSmall);
        g.setColour (h.on ? safeAccentOn (colour::panel) : (hovered ? colour::lineStrong : colour::line));
        g.drawRoundedRectangle (h.r, size::radiusSmall, h.on ? 1.4f : 1.0f);
        g.setColour (filledAccent ? colour::onAccent : colour::text);
        g.setFont (font (10.3f, (h.on || filledAccent) ? Weight::semibold : Weight::medium));
        g.drawText (h.text, h.r.toNearestInt().reduced (3, 0), juce::Justification::centred, true);
    }

    // ==============================================================================================
    // Input Events
    // ==============================================================================================
    void MrVocalStudioView::executeHit (const Hit& h)
    {
        switch (h.act)
        {
            case Action::prevPreset:     stepPreset (-1); break;
            case Action::nextPreset:     stepPreset (1); break;
            case Action::presetMenu:     showPresetPopup(); break;
            case Action::restorePreset:  applyPresetByIndex (0); break;
            case Action::slotA:
            case Action::slotB:
            {
                activeAb = h.arg;
                rackState.activeAbSlot = activeAb;
                if (auto* live = liveEffect())
                    vs::switchAbSlot (*live, activeAb);
                pushRackStateToModel (false);
                rebuildHits();
                repaint();
                break;
            }
            case Action::copyAb:
            {
                if (auto* live = liveEffect())
                    vs::copyAbSlot (*live, activeAb, 1 - activeAb);
                statusLine = activeAb == 0 ? "Copied Bank A to Bank B." : "Copied Bank B to Bank A.";
                repaint();
                break;
            }
            case Action::undo: studio.undo(); break;
            case Action::redo: studio.redo(); break;
            case Action::toggleTracking:
                setOuterParam (vs::trackingModeIndex, paramVal (vs::trackingModeIndex) > 0.5f ? 0.0f : 1.0f, true);
                rebuildHits();
                break;
            case Action::toggleFollowKey:
                setOuterParam (vs::followSongKeyIndex, paramVal (vs::followSongKeyIndex) > 0.5f ? 0.0f : 1.0f, true);
                rebuildHits();
                break;
            case Action::togglePower:
            {
                bypassed = ! bypassed;
                if (auto* fx = effect())
                {
                    studio.checkpoint();
                    fx->bypassed = bypassed;
                    if (auto* live = liveEffect())
                        vs::setBypass (*live, bypassed);
                    studio.changed();
                }
                rebuildHits();
                repaint();
                break;
            }
            case Action::sizeMenu:        showScaleMenu(); break;
            case Action::help:            showHelp(); break;
            case Action::selectWorkspace: setWorkspace (h.arg); break;
            case Action::selectMacroBank: setMacroBank (h.arg); break;
            case Action::runAnalyze:
            case Action::runKeyFinder:
                runLocalAnalysisDemo();
                rebuildHits();
                repaint();
                break;
            case Action::toggleLevelMatch:
                setOuterParam (vs::levelMatchAuditionIndex, paramVal (vs::levelMatchAuditionIndex) > 0.5f ? 0.0f : 1.0f, false);
                rebuildHits();
                break;
            case Action::toggleCeiling:
                setOuterParam (vs::ceilingEnabledIndex, paramVal (vs::ceilingEnabledIndex) > 0.5f ? 0.0f : 1.0f, true);
                rebuildHits();
                break;
            case Action::applyProposal:
            {
                if (lastAnalysis.valid)
                {
                    vs::AnalysisApplySelection sel;
                    std::array<float, vs::paramCount> nextOuter {};
                    rackState = vs::buildAnalysisBlendedState (rackState, values, lastAnalysis,
                                                               paramVal (vs::analyzerMixIndex) * 0.01f, sel, nextOuter);
                    studio.checkpoint();
                    if (auto* fx = effect())
                    {
                        const auto& sps = vs::specs();
                        for (size_t i = 0; i < sps.size(); ++i)
                        {
                            values[i] = nextOuter[i];
                            fx->params[sps[i].id] = nextOuter[i];
                        }
                        fx->pluginState = model::SharedBlob (vs::encodeState (rackState));
                    }
                    studio.changed();
                    hasPendingProposal = false;
                    statusLine = "Applied local analysis proposal (one undo step).";
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::cancelProposal:
                hasPendingProposal = false;
                statusLine = "Proposal discarded; baseline preserved.";
                repaint();
                break;
            case Action::qmToggle:
            case Action::stageBypass:
            {
                if (h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    rackState.children[static_cast<size_t> (h.arg)].bypassed = ! rackState.children[static_cast<size_t> (h.arg)].bypassed;
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::qmSolo:
            case Action::stageSolo:
            {
                if (h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    const auto& cid = rackState.children[static_cast<size_t> (h.arg)].childId;
                    soloId = (soloId == cid) ? std::string() : cid;
                    if (auto* live = liveEffect())
                        vs::setSoloChild (*live, soloId);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::qmOpenRack:
                selectedSlot = h.arg;
                setWorkspace (2);
                break;
            case Action::stageSelect:
                selectedSlot = h.arg;
                rebuildHits();
                repaint();
                break;
            case Action::stageLink:
            {
                if (h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    auto& c = rackState.children[static_cast<size_t> (h.arg)];
                    c.macroLinked = ! c.macroLinked;
                    if (auto* live = liveEffect())
                        vs::setChildMacroLinked (*live, c.childId, c.macroLinked);
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::stageLock:
            {
                if (h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    rackState.children[static_cast<size_t> (h.arg)].locked = ! rackState.children[static_cast<size_t> (h.arg)].locked;
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::stageUp:
            {
                if (h.arg > 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    std::swap (rackState.children[static_cast<size_t> (h.arg)], rackState.children[static_cast<size_t> (h.arg - 1)]);
                    selectedSlot = h.arg - 1;
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::stageDown:
            {
                if (h.arg >= 0 && h.arg + 1 < static_cast<int> (rackState.children.size()))
                {
                    std::swap (rackState.children[static_cast<size_t> (h.arg)], rackState.children[static_cast<size_t> (h.arg + 1)]);
                    selectedSlot = h.arg + 1;
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::stageAdd:       showAddStageMenu(); break;
            case Action::stagePresets:   showStagePresetMenu (selectedSlot); break;
            case Action::stageDuplicate:
            {
                if (selectedSlot >= 0 && selectedSlot < static_cast<int> (rackState.children.size())
                    && static_cast<int> (rackState.children.size()) < vs::maxSlots)
                {
                    auto copy = rackState.children[static_cast<size_t> (selectedSlot)];
                    copy.childId += "_dup" + std::to_string (rackState.children.size() + 1);
                    rackState.children.insert (rackState.children.begin() + selectedSlot + 1, std::move (copy));
                    ++selectedSlot;
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::stageRemove:
            {
                if (selectedSlot >= 0 && selectedSlot < static_cast<int> (rackState.children.size()))
                {
                    rackState.children.erase (rackState.children.begin() + selectedSlot);
                    selectedSlot = std::clamp (selectedSlot, 0, std::max (0, static_cast<int> (rackState.children.size()) - 1));
                    pushRackStateToModel (true);
                    rebuildHits();
                    repaint();
                }
                break;
            }
            case Action::refRun:
                runReferenceMatchDemo();
                rebuildHits();
                repaint();
                break;
            case Action::refToggleItem:
                if (h.arg >= 0 && h.arg < static_cast<int> (lastMatchReport.whatChanges.size()))
                {
                    lastMatchReport.whatChanges[static_cast<size_t> (h.arg)].included = ! lastMatchReport.whatChanges[static_cast<size_t> (h.arg)].included;
                    rebuildHits();
                    repaint();
                }
                break;
            case Action::refAccept:
                if (lastMatchReport.valid)
                {
                    rackState = lastMatchReport.proposedState;
                    values = lastMatchReport.proposedOuter;
                    pushRackStateToModel (true);
                    statusLine = "Applied verified Reference Match (one undo step).";
                    repaint();
                }
                break;
            case Action::refRestore:
                if (lastMatchReport.valid)
                {
                    rackState = lastMatchReport.restoreState;
                    values = lastMatchReport.restoreOuter;
                    pushRackStateToModel (true);
                    statusLine = "Restored pre-match rack state.";
                    repaint();
                }
                break;
            case Action::refCancel:
                statusLine = "Reference Match cancelled.";
                repaint();
                break;
            case Action::momentSelect:
                selectedMoment = h.arg;
                rebuildHits();
                repaint();
                break;
            case Action::momentApply:
                statusLine = "Applied Moment: " + juce::String (vs::momentInfo (static_cast<vs::MomentKind> (std::clamp (selectedMoment, 0, vs::momentCount - 1))).name);
                repaint();
                break;
            case Action::libFilter:
                libRoleFilter = h.arg;
                libScrollOffset = 0;
                rebuildHits();
                repaint();
                break;
            case Action::libCollection:
                libCollectionFilter = (libCollectionFilter == h.arg) ? -1 : h.arg;
                libScrollOffset = 0;
                rebuildHits();
                repaint();
                break;
            case Action::libPresetLoad:
                applyPresetByIndex (h.arg);
                break;
            case Action::libPresetStar:
            {
                const auto& bank = dsp::builtInPresets (dsp::EffectType::mrVocalStudio);
                if (h.arg >= 0 && h.arg < static_cast<int> (bank.size()))
                    toggleFavourite (juce::String::fromUTF8 (bank[static_cast<size_t> (h.arg)].id.c_str()));
                rebuildHits();
                repaint();
                break;
            }
            case Action::libSaveCopy:
            case Action::libExport:
            {
                vs::PortablePresetPackage pkg;
                pkg.id = "user_" + (rackState.activePresetId.empty() ? std::string ("custom") : rackState.activePresetId);
                pkg.name = activePresetName.toStdString() + " (Copy)";
                pkg.role = "Lead Vocals";
                pkg.collection = "Personal";
                pkg.author = "Local User";
                pkg.outerParams = values;
                pkg.rackStateBlob = vs::encodeState (rackState);
                const auto json = vs::exportPortablePresetJson (pkg);
                juce::SystemClipboard::copyTextToClipboard (juce::String::fromUTF8 (json.c_str()));
                statusLine = "Copied validated portable preset JSON (" + juce::String (static_cast<int> (json.size())) + " bytes) to clipboard.";
                repaint();
                break;
            }
            case Action::libImport:
            {
                const auto clip = juce::SystemClipboard::getTextFromClipboard().toStdString();
                vs::PortablePresetPackage pkg;
                std::string err;
                if (vs::importPortablePresetJson (clip, pkg, &err))
                {
                    values = pkg.outerParams;
                    if (! pkg.rackStateBlob.empty())
                        (void) vs::decodeState (pkg.rackStateBlob, rackState);
                    activePresetName = juce::String::fromUTF8 (pkg.name.c_str());
                    pushRackStateToModel (true);
                    statusLine = "Imported portable preset: " + activePresetName;
                }
                else
                {
                    statusLine = "Import rejected: " + juce::String::fromUTF8 (err.c_str());
                }
                rebuildHits();
                repaint();
                break;
            }
            case Action::clipReset:
                tel.clipL = tel.clipR = false;
                if (auto* live = liveEffect())
                    vs::resetClip (*live);
                repaint();
                break;
            default:
                break;
        }
    }

    void MrVocalStudioView::mouseDown (const juce::MouseEvent& e)
    {
        const auto pt = toDesign (e.position);
        for (int i = static_cast<int> (hits.size()) - 1; i >= 0; --i)
        {
            const auto& h = hits[static_cast<size_t> (i)];
            if (! h.r.contains (pt))
                continue;
            if (h.kind == HitKind::dial || h.kind == HitKind::slider)
            {
                dragHit = i;
                dragStartY = pt.y;
                if (h.act == Action::paramDial && h.param >= 0)
                {
                    dragStartVal = paramVal (h.param);
                }
                else if (h.act == Action::childParamSlider && h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
                {
                    const auto& c = rackState.children[static_cast<size_t> (h.arg)];
                    if (const auto et = dsp::effectTypeFromString (c.effectType))
                    {
                        const auto& sp = dsp::paramSpecs (*et)[static_cast<size_t> (h.param)];
                        dragChildMin = sp.min;
                        dragChildMax = sp.max;
                        dragChildParamId = sp.id;
                        dragStartVal = c.params.count (sp.id) ? c.params.at (sp.id) : sp.defaultValue;
                    }
                }
                return;
            }
            executeHit (h);
            return;
        }
    }

    void MrVocalStudioView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragHit < 0 || dragHit >= static_cast<int> (hits.size()))
            return;
        const auto pt = toDesign (e.position);
        const auto& h = hits[static_cast<size_t> (dragHit)];
        const float sens = e.mods.isShiftDown() ? 0.0015f : 0.006f;

        if (h.act == Action::paramDial && h.param >= 0)
        {
            const auto& sp = vs::specs()[static_cast<size_t> (h.param)];
            const float delta = (h.kind == HitKind::slider)
                                    ? ((pt.x - h.r.getX()) / std::max (1.0f, h.r.getWidth()) * (sp.max - sp.min) + sp.min - dragStartVal)
                                    : ((dragStartY - pt.y) * sens * (sp.max - sp.min));
            setOuterParam (h.param, std::clamp (dragStartVal + delta, sp.min, sp.max), false);
        }
        else if (h.act == Action::childParamSlider && h.arg >= 0 && h.arg < static_cast<int> (rackState.children.size()))
        {
            const float norm = std::clamp ((pt.x - h.r.getX()) / std::max (1.0f, h.r.getWidth()), 0.0f, 1.0f);
            const float val = dragChildMin + norm * (dragChildMax - dragChildMin);
            auto& c = rackState.children[static_cast<size_t> (h.arg)];
            if (! c.locked)
            {
                c.params[dragChildParamId.toStdString()] = val;
                if (auto* live = liveEffect())
                    vs::setChildParam (*live, c.childId, dragChildParamId.toStdString(), val);
                repaint();
            }
        }
    }

    void MrVocalStudioView::mouseUp (const juce::MouseEvent&)
    {
        if (dragHit >= 0 && dragHit < static_cast<int> (hits.size()))
        {
            if (hits[static_cast<size_t> (dragHit)].act == Action::childParamSlider)
                pushRackStateToModel (true);
            else if (hits[static_cast<size_t> (dragHit)].act == Action::paramDial)
                studio.checkpoint();
        }
        dragHit = -1;
    }

    void MrVocalStudioView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto pt = toDesign (e.position);
        for (const auto& h : hits)
        {
            if (h.r.contains (pt) && h.act == Action::paramDial && h.param >= 0)
            {
                setOuterParam (h.param, vs::specs()[static_cast<size_t> (h.param)].defaultValue, true);
                return;
            }
        }
    }

    void MrVocalStudioView::mouseMove (const juce::MouseEvent& e)
    {
        const auto pt = toDesign (e.position);
        int found = -1;
        for (int i = static_cast<int> (hits.size()) - 1; i >= 0; --i)
            if (hits[static_cast<size_t> (i)].r.contains (pt)) { found = i; break; }
        if (found != hoverHit)
        {
            hoverHit = found;
            repaint();
        }
    }

    void MrVocalStudioView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverHit >= 0)
        {
            hoverHit = -1;
            repaint();
        }
    }

    void MrVocalStudioView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
    {
        const int dir = wheel.deltaY > 0.0f ? -1 : 1;
        if (workspace == 5)
        {
            libScrollOffset = std::max (0, libScrollOffset + dir);
            rebuildHits();
            repaint();
        }
        else if (workspace == 2)
        {
            rackScrollOffset = std::max (0, rackScrollOffset + dir);
            rebuildHits();
            repaint();
        }
    }

    bool MrVocalStudioView::keyPressed (const juce::KeyPress& key)
    {
        const auto ch = key.getTextCharacter();
        if (ch >= '1' && ch <= '6')
        {
            setWorkspace (static_cast<int> (ch - '1'));
            return true;
        }
        if (key == juce::KeyPress::F1Key)
        {
            showHelp();
            return true;
        }
        return false;
    }

    void MrVocalStudioView::lookAndFeelChanged()
    {
        repaint();
    }

    juce::String MrVocalStudioView::getTooltip()
    {
        if (hoverHit >= 0 && hoverHit < static_cast<int> (hits.size()))
            return hits[static_cast<size_t> (hoverHit)].tip;
        return {};
    }
}
