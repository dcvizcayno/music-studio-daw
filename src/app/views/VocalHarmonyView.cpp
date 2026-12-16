#include "VocalHarmonyView.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        class HarmonyWindow final : public juce::DocumentWindow
        {
        public:
            HarmonyWindow (const juce::String& title, std::unique_ptr<VocalHarmonyView> content)
                : juce::DocumentWindow (title, colour::panel, juce::DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (true, false);
                setResizeLimits (VocalHarmonyView::minWidth, VocalHarmonyView::minHeight, 1600, 1100);
            }

            void closeButtonPressed() override { VocalHarmonyView::closeWindow(); }
        };

        std::unique_ptr<HarmonyWindow>& activeHarmonyWindow()
        {
            static std::unique_ptr<HarmonyWindow> w;
            return w;
        }
    }

    void VocalHarmonyView::open (Studio& studio, model::Id clipId, const juce::Component* anchor)
    {
        closeWindow();
        const auto* c = studio.project().findClip (clipId);
        if (c == nullptr || c->kind != model::ClipKind::audio)
            return;

        auto view = std::make_unique<VocalHarmonyView> (studio, clipId);
        view->setSize (defaultWidth, defaultHeight);
        auto win = std::make_unique<HarmonyWindow> ("Harmony Builder - Mr Music Studio", std::move (view));
        centreWindowOnActiveMonitor (*win, anchor);
        win->setVisible (true);
        win->toFront (true);
        activeHarmonyWindow() = std::move (win);
    }

    void VocalHarmonyView::closeWindow()
    {
        if (auto& w = activeHarmonyWindow(); w != nullptr)
        {
            auto owned = std::shared_ptr<HarmonyWindow> (w.release());
            owned->setVisible (false);
            juce::MessageManager::callAsync ([owned] {});
        }
    }

    // ---------------------------------------------------------------------------------
    VocalHarmonyView::VocalHarmonyView (Studio& s, model::Id cId) : studio (s), clipId (cId)
    {
        config.followSongKey = true;
        config.voices = model::vocalHarmony::defaultEightVoices();

        followKeyBtn.setClickingTogglesState (false);
        followKeyBtn.setToggleState (true, juce::dontSendNotification);
        followKeyBtn.setTooltip ("Automatically track Song Info -> Key across changes, undo and redo (never invents C major when unset).");
        followKeyBtn.onClick = [this]
        {
            config.followSongKey = ! config.followSongKey;
            followKeyBtn.setToggleState (config.followSongKey, juce::dontSendNotification);
            rebuildPlan();
        };
        addAndMakeVisible (followKeyBtn);

        rangeBox.addItem ("Range: Whole clip", 1);
        rangeBox.addItem ("Range: Loop / Chorus selection", 2);
        rangeBox.setSelectedId (1, juce::dontSendNotification);
        rangeBox.setTooltip ("Limit harmony generation to the whole vocal clip or the Arrangement loop/section range.");
        rangeBox.onChange = [this] { rebuildPlan(); };
        addAndMakeVisible (rangeBox);

        midiGuidesBtn.setTooltip ("Step 1: Create editable MIDI guide tracks so you can audition and tweak notes before rendering vocals.");
        midiGuidesBtn.onClick = [this] { buildMidiGuides(); };
        addAndMakeVisible (midiGuidesBtn);

        renderTracksBtn.setTooltip ("Step 2: Render separate backing vocal WAV tracks (original lead and accepted PitchTune edits stay intact).");
        renderTracksBtn.onClick = [this] { renderBackingTracks(); };
        addAndMakeVisible (renderTracksBtn);

        for (int i = 0; i < model::vocalHarmony::maxVoices; ++i)
        {
            auto& r = rows[static_cast<size_t> (i)];
            r.enableBtn.setButtonText ("V" + juce::String (i + 1));
            r.enableBtn.setClickingTogglesState (false);
            r.enableBtn.onClick = [this, i]
            {
                config.voices[static_cast<size_t> (i)].enabled = ! config.voices[static_cast<size_t> (i)].enabled;
                syncRowsFromConfig();
                rebuildPlan();
            };
            addAndMakeVisible (r.enableBtn);

            r.muteBtn.setClickingTogglesState (false);
            r.muteBtn.setTooltip ("Independently mute this harmony voice on generated tracks.");
            r.muteBtn.onClick = [this, i]
            {
                const bool next = ! config.voices[static_cast<size_t> (i)].isMuted();
                config.voices[static_cast<size_t> (i)].muted = next;
                config.voices[static_cast<size_t> (i)].mute = next;
                syncRowsFromConfig();
                rebuildPlan();
            };
            addAndMakeVisible (r.muteBtn);

            r.soloBtn.setClickingTogglesState (false);
            r.soloBtn.setTooltip ("Solo this harmony voice on generated tracks.");
            r.soloBtn.onClick = [this, i]
            {
                config.voices[static_cast<size_t> (i)].solo = ! config.voices[static_cast<size_t> (i)].solo;
                syncRowsFromConfig();
                rebuildPlan();
            };
            addAndMakeVisible (r.soloBtn);

            r.modeBox.addItem ("Chord", 1);
            r.modeBox.addItem ("Scale", 2);
            r.modeBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.modeBox);

            r.intervalBox.addItem ("+2nd Above (+2)", 12);
            r.intervalBox.addItem ("Next Above (+1)", 11);
            r.intervalBox.addItem ("Unison (0)",      10);
            r.intervalBox.addItem ("Next Below (-1)",  9);
            r.intervalBox.addItem ("-2nd Below (-2)",  8);
            r.intervalBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.intervalBox);

            r.octaveBox.addItem ("Oct -1", 1);
            r.octaveBox.addItem ("Oct 0",  2);
            r.octaveBox.addItem ("Oct +1", 3);
            r.octaveBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.octaveBox);

            r.gainBox.addItem ("-12 dB", 1);
            r.gainBox.addItem ("-9 dB",  2);
            r.gainBox.addItem ("-6 dB",  3);
            r.gainBox.addItem ("-3 dB",  4);
            r.gainBox.addItem ("0 dB",   5);
            r.gainBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.gainBox);

            r.panBox.addItem ("L 75%", 1);
            r.panBox.addItem ("L 45%", 2);
            r.panBox.addItem ("Center", 3);
            r.panBox.addItem ("R 45%", 4);
            r.panBox.addItem ("R 75%", 5);
            r.panBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.panBox);

            r.formantBox.addItem ("Form -1.5", 1);
            r.formantBox.addItem ("Form -0.8", 2);
            r.formantBox.addItem ("Form 0",    3);
            r.formantBox.addItem ("Form +0.8", 4);
            r.formantBox.addItem ("Form +1.5", 5);
            r.formantBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.formantBox);

            r.timingBox.addItem ("0 ms",  1);
            r.timingBox.addItem ("12 ms", 2);
            r.timingBox.addItem ("18 ms", 3);
            r.timingBox.addItem ("25 ms", 4);
            r.timingBox.onChange = [this] { readConfigFromRows(); rebuildPlan(); };
            addAndMakeVisible (r.timingBox);
        }

        syncRowsFromConfig();
        studio.addListener (this);
        startAnalysis();
        setSize (defaultWidth, defaultHeight);
    }

    VocalHarmonyView::~VocalHarmonyView()
    {
        cancelWorkers();
        studio.removeListener (this);
    }

    const model::Clip* VocalHarmonyView::findClip() const
    {
        const auto* c = studio.project().findClip (clipId);
        return (c != nullptr && c->kind == model::ClipKind::audio) ? c : nullptr;
    }

    void VocalHarmonyView::cancelWorkers()
    {
        cancelFlag.store (true, std::memory_order_relaxed);
        ++jobRev;
        if (worker.joinable())
            worker.join();
        analyzing = false;
        rendering = false;
    }

    void VocalHarmonyView::projectChanged()
    {
        // Refresh automatically on Song Info key changes, mode-only changes, chord lane edits, undo & redo
        rebuildPlan();
    }

    void VocalHarmonyView::syncRowsFromConfig()
    {
        for (int i = 0; i < model::vocalHarmony::maxVoices && i < static_cast<int> (config.voices.size()); ++i)
        {
            const auto& v = config.voices[static_cast<size_t> (i)];
            auto& r = rows[static_cast<size_t> (i)];
            r.enableBtn.setToggleState (v.enabled, juce::dontSendNotification);
            r.muteBtn.setToggleState (v.isMuted(), juce::dontSendNotification);
            r.soloBtn.setToggleState (v.solo, juce::dontSendNotification);
            r.modeBox.setSelectedId (v.mode == model::vocalHarmony::Mode::scaleFollow ? 2 : 1, juce::dontSendNotification);
            r.intervalBox.setSelectedId (std::clamp (10 + v.step, 8, 12), juce::dontSendNotification);
            r.octaveBox.setSelectedId (std::clamp (2 + v.octaveOffset, 1, 3), juce::dontSendNotification);
            r.gainBox.setSelectedId (v.gainDb <= -10.5f ? 1 : v.gainDb <= -7.5f ? 2 : v.gainDb <= -4.5f ? 3 : v.gainDb <= -1.5f ? 4 : 5, juce::dontSendNotification);
            r.panBox.setSelectedId (v.pan <= -0.6f ? 1 : v.pan <= -0.2f ? 2 : v.pan < 0.2f ? 3 : v.pan < 0.6f ? 4 : 5, juce::dontSendNotification);
            r.formantBox.setSelectedId (v.formantShiftSt <= -1.1f ? 1 : v.formantShiftSt <= -0.3f ? 2 : v.formantShiftSt < 0.3f ? 3 : v.formantShiftSt < 1.1f ? 4 : 5, juce::dontSendNotification);
            r.timingBox.setSelectedId (v.timingVariationMs < 6.0f ? 1 : v.timingVariationMs < 15.0f ? 2 : v.timingVariationMs < 22.0f ? 3 : 4, juce::dontSendNotification);
        }
    }

    void VocalHarmonyView::readConfigFromRows()
    {
        static constexpr float gains[5]    { -12.0f, -9.0f, -6.0f, -3.0f, 0.0f };
        static constexpr float pans[5]     { -0.75f, -0.45f, 0.0f, 0.45f, 0.75f };
        static constexpr float formants[5] { -1.5f, -0.8f, 0.0f, 0.8f, 1.5f };
        static constexpr float timings[4]  { 0.0f, 12.0f, 18.0f, 25.0f };

        for (int i = 0; i < model::vocalHarmony::maxVoices && i < static_cast<int> (config.voices.size()); ++i)
        {
            auto& v = config.voices[static_cast<size_t> (i)];
            const auto& r = rows[static_cast<size_t> (i)];
            v.mode = r.modeBox.getSelectedId() == 2 ? model::vocalHarmony::Mode::scaleFollow
                                                    : model::vocalHarmony::Mode::chordFollow;
            const int stepRaw = r.intervalBox.getSelectedId() - 10;
            v.step = (v.mode == model::vocalHarmony::Mode::scaleFollow && std::abs (stepRaw) == 1)
                         ? (stepRaw * 2) // +/-1 in dropdown maps to diatonic 3rd (+/-2 scale steps) in Scale mode
                         : stepRaw;
            v.octaveOffset = r.octaveBox.getSelectedId() - 2;
            v.gainDb = gains[std::clamp (r.gainBox.getSelectedId() - 1, 0, 4)];
            v.pan = pans[std::clamp (r.panBox.getSelectedId() - 1, 0, 4)];
            v.formantShiftSt = formants[std::clamp (r.formantBox.getSelectedId() - 1, 0, 4)];
            v.timingVariationMs = timings[std::clamp (r.timingBox.getSelectedId() - 1, 0, 3)];
        }
    }

    void VocalHarmonyView::startAnalysis()
    {
        cancelWorkers();
        const auto* c = findClip();
        if (c == nullptr)
        {
            statusMessage = "Lead vocal clip not found.";
            repaint();
            return;
        }
        model::Clip clipCopy = *c;
        const auto myRev = ++jobRev;
        cancelFlag.store (false, std::memory_order_relaxed);
        analyzing = true;
        statusMessage = "Analyzing lead vocal with shared PitchTune engine...";
        repaint();

        juce::Component::SafePointer<VocalHarmonyView> safe (this);
        worker = std::thread ([safe, clipCopy = std::move (clipCopy), myRev, cancelPtr = &cancelFlag] () mutable
        {
            dsp::VocalAnalysisResult res;
            const auto st = vocalHarmonyService::analyzeLeadClip (clipCopy, res, cancelPtr);
            juce::MessageManager::callAsync ([safe, res = std::move (res), st, myRev] () mutable
            {
                if (safe == nullptr || safe->jobRev.load (std::memory_order_relaxed) != myRev)
                    return;
                safe->analyzing = false;
                if (! st.ok())
                {
                    safe->statusMessage = juce::String::fromUTF8 (st.message().c_str());
                    safe->repaint();
                    return;
                }
                safe->analysis = std::move (res);
                safe->rebuildPlan();
                safe->statusMessage = "Ready - Audition MIDI guides first, then render backing vocal tracks.";
                safe->repaint();
            });
        });
    }

    void VocalHarmonyView::analyzeSynchronouslyForPreview()
    {
        cancelWorkers();
        const auto* c = findClip();
        if (c == nullptr)
            return;
        dsp::VocalAnalysisResult res;
        if (vocalHarmonyService::analyzeLeadClip (*c, res, nullptr).ok())
        {
            analysis = std::move (res);
            rebuildPlan();
            statusMessage = "Ready - Audition editable MIDI guides, then render backing vocal tracks.";
        }
        repaint();
    }

    void VocalHarmonyView::rebuildPlan()
    {
        const auto* c = findClip();
        if (c == nullptr)
            return;

        leadNotes = vocalHarmonyService::extractLeadNotes (*c, analysis);
        if (rangeBox.getSelectedId() == 2 && studio.project().loopEndBeat > studio.project().loopStartBeat + 0.05)
        {
            config.rangeStartBeat = studio.project().loopStartBeat;
            config.rangeEndBeat = studio.project().loopEndBeat;
        }
        else
        {
            config.rangeStartBeat = 0.0;
            config.rangeEndBeat = 0.0;
        }

        plan = model::vocalHarmony::buildHarmonyPlan (studio.project(), c->startBeat, c->audioOffsetSeconds, leadNotes, config);
        const bool hasAnyNotes = std::any_of (plan.voices.begin(), plan.voices.end(),
                                              [] (const auto& vp) { return vp.spec.enabled && ! vp.notes.empty(); });
        midiGuidesBtn.setEnabled (! analyzing && ! rendering && hasAnyNotes);
        renderTracksBtn.setEnabled (! analyzing && ! rendering && hasAnyNotes);
        repaint();
    }

    void VocalHarmonyView::buildMidiGuides()
    {
        if (analyzing || rendering || findClip() == nullptr)
            return;
        studio.checkpoint();
        const auto res = vocalHarmonyService::createHarmonyMidiGuides (studio.project(), clipId, plan);
        if (! res.status.ok())
        {
            statusMessage = juce::String::fromUTF8 (res.status.message().c_str());
            repaint();
            return;
        }
        studio.changed();
        statusMessage = "Created " + juce::String (static_cast<int> (res.createdTrackIds.size()))
                        + " editable MIDI guide tracks (" + juce::String (res.totalNotesWritten)
                        + " notes). Audition or edit in Piano Roll, Ctrl+Z undoes.";
        studio.setMessage (statusMessage);
        repaint();
    }

    void VocalHarmonyView::renderBackingTracks()
    {
        if (analyzing || rendering || findClip() == nullptr)
            return;
        studio.checkpoint();
        const auto res = vocalHarmonyService::renderHarmonyAudioTracks (
            studio.project(), clipId, plan, analysis, studio.audioEditsFolder(), nullptr);
        if (! res.status.ok())
        {
            statusMessage = juce::String::fromUTF8 (res.status.message().c_str());
            repaint();
            return;
        }
        studio.changed();
        statusMessage = "Rendered " + juce::String (static_cast<int> (res.createdTrackIds.size()))
                        + " separate backing vocal tracks (lead clip & PitchTune edits preserved - Ctrl+Z undoes).";
        studio.setMessage (statusMessage);
        repaint();
    }

    void VocalHarmonyView::resized()
    {
        auto area = getLocalBounds().reduced (14, 12);
        auto header = area.removeFromTop (36);
        renderTracksBtn.setBounds (header.removeFromRight (164).reduced (0, 2));
        header.removeFromRight (6);
        midiGuidesBtn.setBounds (header.removeFromRight (142).reduced (0, 2));
        header.removeFromRight (8);
        rangeBox.setBounds (header.removeFromRight (188).reduced (0, 2));
        header.removeFromRight (8);
        followKeyBtn.setBounds (header.removeFromRight (132).reduced (0, 2));

        area.removeFromTop (8);
        // Reserve space for fallback / info banner
        area.removeFromTop (24);
        area.removeFromTop (6);

        previewArea = area.removeFromTop (210).toFloat();
        area.removeFromTop (10);

        // 8 Voice rows
        const int rowH = 30;
        for (int i = 0; i < model::vocalHarmony::maxVoices; ++i)
        {
            auto rArea = area.removeFromTop (rowH).reduced (0, 2);
            auto& r = rows[static_cast<size_t> (i)];
            r.enableBtn.setBounds (rArea.removeFromLeft (42));
            rArea.removeFromLeft (4);
            r.muteBtn.setBounds (rArea.removeFromLeft (28));
            rArea.removeFromLeft (4);
            r.soloBtn.setBounds (rArea.removeFromLeft (28));
            rArea.removeFromLeft (6);
            r.modeBox.setBounds (rArea.removeFromLeft (82));
            rArea.removeFromLeft (5);
            r.intervalBox.setBounds (rArea.removeFromLeft (136));
            rArea.removeFromLeft (5);
            r.octaveBox.setBounds (rArea.removeFromLeft (78));
            rArea.removeFromLeft (5);
            r.gainBox.setBounds (rArea.removeFromLeft (80));
            rArea.removeFromLeft (5);
            r.panBox.setBounds (rArea.removeFromLeft (80));
            rArea.removeFromLeft (5);
            r.formantBox.setBounds (rArea.removeFromLeft (98));
            rArea.removeFromLeft (5);
            r.timingBox.setBounds (rArea.removeFromLeft (74));
            area.removeFromTop (3);
        }
    }

    void VocalHarmonyView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        auto topLeft = juce::Rectangle<int> (14, 10, 280, 38);
        g.setColour (colour::text);
        g.setFont (font (16.0f, Weight::semibold));
        g.drawText ("HARMONY BUILDER", topLeft.removeFromTop (20), juce::Justification::centredLeft, true);
        g.setColour (plan.resolvedKey ? colour::success : colour::warning);
        g.setFont (monoFont (11.0f));
        g.drawText ((config.followSongKey ? "Song Info: " : "Manual: ") + juce::String::fromUTF8 (plan.keyDisplay.c_str()),
                    topLeft, juce::Justification::centredLeft, true);

        // Explicit fallback / diagnostics strip
        auto banner = juce::Rectangle<int> (14, 54, getWidth() - 28, 22);
        const bool hasFallback = plan.summaryFallback != model::vocalHarmony::FallbackKind::none;
        g.setColour (hasFallback ? colour::warning.withAlpha (0.16f) : colour::panel);
        g.fillRoundedRectangle (banner.toFloat(), 4.0f);
        g.setColour (hasFallback ? colour::warning : colour::line);
        g.drawRoundedRectangle (banner.toFloat(), 4.0f, 1.0f);
        g.setColour (hasFallback ? colour::warning : colour::textDim);
        g.setFont (monoFont (10.5f));
        const juce::String infoText = hasFallback
                                          ? juce::String::fromUTF8 (plan.fallbackBanner.c_str())
                                          : ("Linked to Song Info & Chord Lane  |  Skipped ambiguous: "
                                             + juce::String (plan.skippedAmbiguousCount)
                                             + "  |  Unvoiced/Sibilant: " + juce::String (plan.skippedUnvoicedCount));
        g.drawText (infoText, banner.reduced (8, 0), juce::Justification::centredLeft, true);

        // Preview piano-roll canvas
        g.setColour (colour::panel);
        g.fillRoundedRectangle (previewArea, 6.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (previewArea, 6.0f, 1.0f);

        auto plot = previewArea.reduced (10.0f, 8.0f);
        auto chordStrip = plot.removeFromTop (22.0f);
        plot.removeFromTop (4.0f);

        const auto* c = findClip();
        if (c == nullptr)
            return;

        const double startBeat = c->startBeat;
        const double spanBeats = std::max (1.0, c->lengthBeats);
        auto beatToX = [&] (double b) -> float
        {
            return plot.getX() + static_cast<float> (std::clamp ((b - startBeat) / spanBeats, 0.0, 1.0)) * plot.getWidth();
        };

        // Draw chord lane symbols overlapping the clip
        if (plan.resolvedKey)
        {
            for (const auto& ch : studio.project().chords)
            {
                const double c0 = std::max (startBeat, ch.beat);
                const double c1 = std::min (startBeat + spanBeats, ch.lengthBeats > 0.0 ? ch.beat + ch.lengthBeats : startBeat + spanBeats);
                if (c1 <= c0)
                    continue;
                const auto rect = juce::Rectangle<float> (beatToX (c0), chordStrip.getY(), std::max (28.0f, beatToX (c1) - beatToX (c0) - 2.0f), chordStrip.getHeight());
                g.setColour (colour::accent.withAlpha (0.20f));
                g.fillRoundedRectangle (rect, 4.0f);
                g.setColour (colour::accent);
                g.drawRoundedRectangle (rect, 4.0f, 1.0f);
                g.setColour (colour::text);
                g.setFont (monoFont (10.5f));
                g.drawText (juce::String::fromUTF8 (model::harmony::chordName (ch, *plan.resolvedKey).c_str()),
                            rect.toNearestInt(), juce::Justification::centred, true);
            }
        }

        // Determine MIDI pitch vertical range
        int loMidi = 54, hiMidi = 78;
        for (const auto& ln : leadNotes)
            if (ln.isVoiced)
            {
                loMidi = std::min (loMidi, static_cast<int> (std::floor (ln.midi)) - 3);
                hiMidi = std::max (hiMidi, static_cast<int> (std::ceil (ln.midi)) + 3);
            }
        for (const auto& vp : plan.voices)
            for (const auto& hn : vp.notes)
            {
                loMidi = std::min (loMidi, hn.targetMidi - 2);
                hiMidi = std::max (hiMidi, hn.targetMidi + 2);
            }
        auto midiToY = [&] (float m) -> float
        {
            const float norm = (m - static_cast<float> (loMidi)) / static_cast<float> (std::max (12, hiMidi - loMidi));
            return plot.getBottom() - std::clamp (norm, 0.0f, 1.0f) * plot.getHeight();
        };

        // Draw Lead notes
        const double clipOriginSec = studio.project().secondsAt (c->startBeat);
        g.setColour (colour::text.withAlpha (0.75f));
        for (const auto& ln : leadNotes)
        {
            if (! ln.isVoiced)
                continue;
            const double b0 = studio.project().beatAt (clipOriginSec + (ln.startSec - c->audioOffsetSeconds));
            const double b1 = studio.project().beatAt (clipOriginSec + (ln.endSec - c->audioOffsetSeconds));
            const float x0 = beatToX (b0);
            const float x1 = std::max (x0 + 4.0f, beatToX (b1));
            const float y = midiToY (ln.midi);
            g.fillRoundedRectangle (x0, y - 4.0f, x1 - x0, 8.0f, 3.0f);
        }

        // Draw 1..8 Harmony Voices in distinct band colors
        const juce::Colour voiceCols[model::vocalHarmony::maxVoices] {
            colour::band1, colour::band2, colour::band3, colour::band4,
            colour::band5, colour::band6, colour::band7, colour::accent
        };
        const bool anySolo = std::any_of (plan.voices.begin(), plan.voices.end(),
                                          [] (const auto& vp) { return vp.spec.enabled && vp.spec.solo; });
        for (size_t v = 0; v < plan.voices.size(); ++v)
        {
            const auto& vp = plan.voices[v];
            if (! vp.spec.enabled)
                continue;
            const bool effMuted = vp.spec.isMuted() || (anySolo && ! vp.spec.solo);
            const auto col = voiceCols[v % model::vocalHarmony::maxVoices].withAlpha (effMuted ? 0.28f : 0.90f);
            g.setColour (col);
            for (const auto& hn : vp.notes)
            {
                const float x0 = beatToX (hn.startBeat);
                const float x1 = std::max (x0 + 4.0f, beatToX (hn.endBeat));
                const float y = midiToY (static_cast<float> (hn.targetMidi));
                g.fillRoundedRectangle (x0, y - 3.5f, x1 - x0, 7.0f, 3.0f);
            }
        }

        // Footer status line
        g.setColour (colour::textDim);
        g.setFont (font (11.0f));
        g.drawText (statusMessage, juce::Rectangle<int> (14, getHeight() - 28, getWidth() - 28, 20),
                    juce::Justification::centredLeft, true);
    }
}
