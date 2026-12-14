#include "VocalPitchEditorView.h"

#include "../AudioEdit.h"
#include "../SetupSettings.h"

#include <ms/dsp/MrAutoPitch.h>
#include <ms/model/Scales.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int kHeaderH = 48;
        constexpr int kToolbarH = 36;
        constexpr int kBottomH = 42;
        constexpr int kInspectorW = 240;
        constexpr int kPianoW = 64;
        constexpr int kRulerH = 22;

        juce::String middot()
        {
            return juce::String (" ") + juce::String::charToString (0x00b7) + " ";
        }

        std::uint64_t fnv1a64 (const std::string& s) noexcept
        {
            std::uint64_t h = 1469598103934665603ull;
            for (const unsigned char c : s)
                h = (h ^ c) * 1099511628211ull;
            return h;
        }

        juce::File cacheFileFor (const juce::File& sourceFile, int algoVersion)
        {
            const auto key = sourceFile.getFullPathName().toStdString()
                             + "|" + std::to_string (sourceFile.getSize())
                             + "|" + std::to_string (sourceFile.getLastModificationTime().toMilliseconds())
                             + "|v" + std::to_string (algoVersion);
            std::ostringstream hex;
            hex << std::hex << std::setw (16) << std::setfill ('0') << fnv1a64 (key);
            return Studio::pitchAnalysisCacheFolder().getChildFile (juce::String (hex.str()) + ".json");
        }

        bool saveAnalysisCache (const juce::File& file, const dsp::VocalAnalysisResult& r)
        {
            if (r.cancelled || r.frames.empty())
                return false;
            (void) file.getParentDirectory().createDirectory();
            auto root = std::make_unique<juce::DynamicObject>();
            root->setProperty ("version", 1);
            root->setProperty ("sampleRate", r.sampleRate);
            root->setProperty ("durationSec", r.durationSec);
            root->setProperty ("regionStartSec", r.regionStartSec);
            root->setProperty ("regionEndSec", r.regionEndSec);
            root->setProperty ("hopSec", r.hopSec);

            juce::Array<juce::var> frames;
            for (const auto& f : r.frames)
            {
                frames.add (juce::Array<juce::var> {
                    f.timeSec, static_cast<double> (f.midi), static_cast<double> (f.confidence),
                    static_cast<double> (f.rmsDb), f.voiced ? 1 : 0, f.unvoicedConsonant ? 1 : 0
                });
            }
            root->setProperty ("frames", frames);

            juce::Array<juce::var> notes;
            for (const auto& n : r.notes)
            {
                auto* no = new juce::DynamicObject();
                no->setProperty ("id", static_cast<juce::int64> (n.id));
                no->setProperty ("startSec", n.startSec);
                no->setProperty ("endSec", n.endSec);
                no->setProperty ("medianMidi", static_cast<double> (n.medianMidi));
                no->setProperty ("startDriftCents", static_cast<double> (n.startDriftCents));
                no->setProperty ("endDriftCents", static_cast<double> (n.endDriftCents));
                no->setProperty ("vibratoDepthCents", static_cast<double> (n.vibratoDepthCents));
                no->setProperty ("vibratoRateHz", static_cast<double> (n.vibratoRateHz));
                no->setProperty ("meanConfidence", static_cast<double> (n.meanConfidence));
                notes.add (juce::var (no));
            }
            root->setProperty ("notes", notes);

            juce::Array<juce::var> spans;
            for (const auto& sp : r.protectedSpans)
                spans.add (juce::Array<juce::var> { sp.first, sp.second });
            root->setProperty ("protectedSpans", spans);

            const auto json = juce::JSON::toString (juce::var (root.release()), true);
            const auto tmp = file.getSiblingFile (file.getFileName() + ".tmp");
            if (! tmp.replaceWithText (json))
                return false;
            return tmp.moveFileTo (file);
        }

        bool loadAnalysisCache (const juce::File& file, dsp::VocalAnalysisResult& out)
        {
            if (! file.existsAsFile())
                return false;
            const auto parsed = juce::JSON::parse (file);
            if (! parsed.isObject() || static_cast<int> (parsed["version"]) != 1)
                return false;

            dsp::VocalAnalysisResult r;
            r.sampleRate = static_cast<double> (parsed["sampleRate"]);
            r.durationSec = static_cast<double> (parsed["durationSec"]);
            r.regionStartSec = static_cast<double> (parsed["regionStartSec"]);
            r.regionEndSec = static_cast<double> (parsed["regionEndSec"]);
            r.hopSec = static_cast<double> (parsed["hopSec"]);
            if (r.sampleRate < 8000.0 || r.hopSec <= 0.0)
                return false;

            if (const auto* farr = parsed["frames"].getArray())
            {
                r.frames.reserve (static_cast<size_t> (farr->size()));
                for (const auto& fv : *farr)
                {
                    if (const auto* row = fv.getArray(); row != nullptr && row->size() == 6)
                    {
                        dsp::VocalPitchFrame f;
                        f.timeSec = static_cast<double> ((*row)[0]);
                        f.midi = static_cast<float> (static_cast<double> ((*row)[1]));
                        f.confidence = static_cast<float> (static_cast<double> ((*row)[2]));
                        f.rmsDb = static_cast<float> (static_cast<double> ((*row)[3]));
                        f.voiced = static_cast<int> ((*row)[4]) != 0;
                        f.unvoicedConsonant = static_cast<int> ((*row)[5]) != 0;
                        r.frames.push_back (f);
                    }
                }
            }
            if (const auto* narr = parsed["notes"].getArray())
            {
                for (const auto& nv : *narr)
                {
                    if (! nv.isObject()) continue;
                    dsp::VocalAnalyzedNote n;
                    n.id = static_cast<std::uint64_t> (static_cast<juce::int64> (nv["id"]));
                    n.startSec = static_cast<double> (nv["startSec"]);
                    n.endSec = static_cast<double> (nv["endSec"]);
                    n.medianMidi = static_cast<float> (static_cast<double> (nv["medianMidi"]));
                    n.startDriftCents = static_cast<float> (static_cast<double> (nv["startDriftCents"]));
                    n.endDriftCents = static_cast<float> (static_cast<double> (nv["endDriftCents"]));
                    n.vibratoDepthCents = static_cast<float> (static_cast<double> (nv["vibratoDepthCents"]));
                    n.vibratoRateHz = static_cast<float> (static_cast<double> (nv["vibratoRateHz"]));
                    n.meanConfidence = static_cast<float> (static_cast<double> (nv["meanConfidence"]));
                    if (n.endSec > n.startSec)
                        r.notes.push_back (n);
                }
            }
            if (const auto* sarr = parsed["protectedSpans"].getArray())
            {
                for (const auto& sv : *sarr)
                    if (const auto* pair = sv.getArray(); pair != nullptr && pair->size() == 2)
                        r.protectedSpans.emplace_back (static_cast<double> ((*pair)[0]), static_cast<double> ((*pair)[1]));
            }
            if (r.frames.empty())
                return false;
            out = std::move (r);
            return true;
        }

        class PitchTuneWindow final : public juce::DocumentWindow
        {
        public:
            PitchTuneWindow (const juce::String& title, std::unique_ptr<VocalPitchEditorView> content)
                : DocumentWindow (title, colour::panel, DocumentWindow::allButtons)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (true, true);
                setResizeLimits (VocalPitchEditorView::minWidth, VocalPitchEditorView::minHeight, 2600, 1600);
                centreWindowOnActiveMonitor (*this);
                setVisible (true);
                toFront (true);
            }

            void closeButtonPressed() override
            {
                VocalPitchEditorView::closeWindow();
            }
        };

        std::unique_ptr<PitchTuneWindow> activeWindow;

        bool isBlackKey (int pc) noexcept
        {
            const int m = ((pc % 12) + 12) % 12;
            return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
        }

        std::vector<float> mixBufferToMono (const juce::AudioBuffer<float>& buf)
        {
            const int n = buf.getNumSamples();
            std::vector<float> mono (static_cast<size_t> (std::max (0, n)), 0.0f);
            if (n <= 0 || buf.getNumChannels() <= 0)
                return mono;
            const float* ch0 = buf.getReadPointer (0);
            const float* ch1 = buf.getNumChannels() > 1 ? buf.getReadPointer (1) : nullptr;
            if (ch1 != nullptr)
                for (int i = 0; i < n; ++i)
                    mono[static_cast<size_t> (i)] = 0.5f * (ch0[i] + ch1[i]);
            else
                std::copy (ch0, ch0 + n, mono.begin());
            return mono;
        }
    }

    // -----------------------------------------------------------------------------------------
    void VocalPitchEditorView::open (Studio& studio, model::Id clipId, model::Id preferredLiveEffectId,
                                     const juce::Component* anchor,
                                     std::function<void (model::Id effectId)> onOpenLive)
    {
        auto targetClipId = clipId;
        const auto* clip = studio.project().findClip (targetClipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
        {
            // Fall back to selected audio clip or first audio clip in song.
            if (const auto* sel = studio.project().findClip (studio.selectedClip());
                sel != nullptr && sel->kind == model::ClipKind::audio)
                targetClipId = sel->id;
            else
            {
                for (const auto& t : studio.project().tracks)
                    for (const auto& c : t.clips)
                        if (c.kind == model::ClipKind::audio && targetClipId == model::invalidId)
                            targetClipId = c.id;
            }
            clip = studio.project().findClip (targetClipId);
        }

        if (clip == nullptr || clip->kind != model::ClipKind::audio)
        {
            studio.setMessage ("Select a vocal audio clip to open Mr Vocal PitchTune Note Editor.");
            return;
        }

        if (clip->takeGroup != model::invalidId)
        {
            const auto opts = juce::MessageBoxOptions()
                                  .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                  .withTitle ("Comped Vocal Clip")
                                  .withMessage ("This clip belongs to a take comp. Create an independent reversible copy on a new track so Mr Vocal PitchTune can edit it safely without altering your takes?")
                                  .withButton ("Create Independent Copy")
                                  .withButton ("Cancel");
            juce::AlertWindow::showAsync (opts, [&studio, targetClipId, preferredLiveEffectId, anchor, onOpenLive] (int choice)
            {
                if (choice != 1)
                    return;
                const auto detachedId = studio.detachCompClipForPitchTune (targetClipId);
                if (detachedId != model::invalidId)
                    VocalPitchEditorView::open (studio, detachedId, preferredLiveEffectId, anchor, onOpenLive);
            });
            return;
        }

        closeWindow();
        auto view = std::make_unique<VocalPitchEditorView> (studio, targetClipId, preferredLiveEffectId);
        view->onOpenLiveEffect = std::move (onOpenLive);
        activeWindow = std::make_unique<PitchTuneWindow> ("Mr Vocal PitchTune - Note Editor", std::move (view));
        if (anchor != nullptr)
            centreWindowOnActiveMonitor (*activeWindow, anchor);
    }

    void VocalPitchEditorView::closeWindow()
    {
        activeWindow.reset();
    }

    // -----------------------------------------------------------------------------------------
    VocalPitchEditorView::VocalPitchEditorView (Studio& s, model::Id cId, model::Id liveFxId)
        : studio (s), clipId (cId), preferredLiveId (liveFxId), songGenAtOpen (s.songGeneration())
    {
        setSize (defaultWidth, defaultHeight);
        setWantsKeyboardFocus (true);

        auto configureBtn = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()> fn)
        {
            b.setTooltip (tip);
            b.setWantsKeyboardFocus (false);
            b.onClick = std::move (fn);
            addAndMakeVisible (b);
        };

        configureBtn (liveTabBtn, "Switch to real-time Live Mode on the linked channel insert", [this]
        {
            const auto fxId = resolveLinkedLiveEffect();
            if (fxId != model::invalidId && onOpenLiveEffect)
                onOpenLiveEffect (fxId);
            else if (fxId == model::invalidId)
                studio.setMessage ("No Mr Vocal PitchTune Live insert on this channel yet — click '+ Add Live' to insert one.");
        });
        configureBtn (editorTabBtn, "Note Editor Mode (active)", [] {});
        editorTabBtn.setToggleState (true, juce::dontSendNotification);

        configureBtn (analyzeBtn, "Analyze (or re-analyze) the raw vocal recording", [this]
        {
            if (analyzing.load())
                cancelWorkers();
            else
                startAnalysis (true);
        });
        configureBtn (addLiveBtn, "Explicitly insert Mr Vocal PitchTune Live on this track's mixer channel", [this]
        {
            addLiveInsertToTrackChannel();
        });

        auto setTool = [this] (Tool t)
        {
            activeTool = t;
            selectToolBtn.setToggleState (t == Tool::select, juce::dontSendNotification);
            splitToolBtn.setToggleState (t == Tool::split, juce::dontSendNotification);
            curveToolBtn.setToggleState (t == Tool::curve, juce::dontSendNotification);
            lockToolBtn.setToggleState (t == Tool::protect, juce::dontSendNotification);
            repaint();
        };
        configureBtn (selectToolBtn, "Select and move note pitch centers (drag; Shift for fine cents)", [setTool] { setTool (Tool::select); });
        configureBtn (splitToolBtn, "Click inside a note blob to split it into two independent notes", [setTool] { setTool (Tool::split); });
        configureBtn (curveToolBtn, "Click inside a note blob to draw custom pitch curve anchors", [setTool] { setTool (Tool::curve); });
        configureBtn (lockToolBtn, "Click a note blob to protect/lock it from snapping or bulk edits", [setTool] { setTool (Tool::protect); });
        setTool (Tool::select);

        configureBtn (snapBtn, "Snap unlocked notes to the active Song Info / Manual scale", [this]
        {
            snapNotesToCurrentScale (selectedNoteIdx >= 0);
        });
        configureBtn (joinBtn, "Join the selected note with the next note", [this] { joinSelectedWithNext(); });
        configureBtn (resetNoteBtn, "Reset selected note edits back to original analyzed pitch", [this] { resetSelectedNote(); });
        configureBtn (revertBtn, "Revert entire clip back to the untouched original vocal recording", [this] { revertToOriginal(); });

        // Inspector sliders
        auto setupSlider = [this] (juce::Slider& sl, double lo, double hi, double step, double def, std::function<void()> onCommit)
        {
            sl.setSliderStyle (juce::Slider::LinearHorizontal);
            sl.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            sl.setRange (lo, hi, step);
            sl.setDoubleClickReturnValue (true, def);
            sl.setWantsKeyboardFocus (false);
            sl.onValueChange = [this]
            {
                if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
                    return;
                auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
                if (n.locked)
                    return;
                n.centerOffsetCents = static_cast<float> (centerSlider.getValue());
                n.driftCorrection = static_cast<float> (driftSlider.getValue() / 100.0);
                n.vibratoScale = static_cast<float> (vibratoSlider.getValue() / 100.0);
                refreshHeaderAndInspector();
                repaint();
            };
            sl.onDragEnd = std::move (onCommit);
            addAndMakeVisible (sl);
        };
        setupSlider (centerSlider, -1200.0, 1200.0, 1.0, 0.0, [this] { scheduleRenderFromDraft(); });
        setupSlider (driftSlider, 0.0, 100.0, 1.0, 0.0, [this] { scheduleRenderFromDraft(); });
        setupSlider (vibratoSlider, 0.0, 200.0, 1.0, 100.0, [this] { scheduleRenderFromDraft(); });

        for (auto* lbl : { &centerValLabel, &driftValLabel, &vibratoValLabel })
        {
            lbl->setFont (monoFont (type::caption));
            lbl->setColour (juce::Label::textColourId, colour::text);
            lbl->setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (*lbl);
        }

        configureBtn (snapOneBtn, "Snap this note to the nearest scale pitch", [this] { snapNotesToCurrentScale (true); });
        configureBtn (lockNoteBtn, "Protect this note from edits and scale snaps", [this]
        {
            if (selectedNoteIdx >= 0 && selectedNoteIdx < static_cast<int> (draftNotes.size()))
            {
                auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
                n.locked = ! n.locked;
                refreshHeaderAndInspector();
                scheduleRenderFromDraft();
                repaint();
            }
        });
        configureBtn (clearCurveBtn, "Remove manual pitch curve anchors and return to parametric controls", [this]
        {
            if (selectedNoteIdx >= 0 && selectedNoteIdx < static_cast<int> (draftNotes.size()))
            {
                draftNotes[static_cast<size_t> (selectedNoteIdx)].curveAnchors.clear();
                refreshHeaderAndInspector();
                scheduleRenderFromDraft();
                repaint();
            }
        });

        // Bottom hybrid audition controls
        configureBtn (playBtn, "Play or stop transport (Space)", [this] { studio.togglePlay(); });
        configureBtn (audOrigBtn, "Audition untouched raw vocal recording (Live insert bypassed)", [this] { applyAuditionMode (AuditionMode::original); });
        configureBtn (audEditedBtn, "Audition Note Editor changes alone (Live insert bypassed)", [this] { applyAuditionMode (AuditionMode::edited); });
        configureBtn (audHybridBtn, "Audition Note Editor changes feeding into the Live PitchTune insert", [this] { applyAuditionMode (AuditionMode::editedPlusLive); });

        studio.addListener (this);
        syncFromClip();
        startAnalysis (false);
        startTimerHz (24);
    }

    VocalPitchEditorView::~VocalPitchEditorView()
    {
        aliveFlag->store (false, std::memory_order_release);
        cancelWorkers();
        stopTimer();
        studio.clearPitchTuneAudition();
        studio.removeListener (this);
    }

    // -----------------------------------------------------------------------------------------
    const model::Clip* VocalPitchEditorView::findClip (const model::Track** ownerTrackOut) const
    {
        for (const auto& t : studio.project().tracks)
            for (const auto& c : t.clips)
                if (c.id == clipId)
                {
                    if (ownerTrackOut != nullptr)
                        *ownerTrackOut = &t;
                    return &c;
                }
        return nullptr;
    }

    model::Id VocalPitchEditorView::resolveLinkedLiveEffect (int* channelOut) const
    {
        const model::Track* owner = nullptr;
        const auto* clip = findClip (&owner);
        if (clip == nullptr || owner == nullptr)
            return model::invalidId;
        const int ch = owner->mixerChannel;
        if (channelOut != nullptr)
            *channelOut = ch;
        if (ch < 0 || ch >= static_cast<int> (studio.project().mixer.size()))
            return model::invalidId;

        const auto& mc = studio.project().mixer[static_cast<size_t> (ch)];
        if (preferredLiveId != model::invalidId)
        {
            for (const auto& fx : mc.effects)
                if (fx.id == preferredLiveId && fx.type == "mrAutoPitch")
                    return fx.id;
        }
        for (const auto& fx : mc.effects)
            if (fx.type == "mrAutoPitch")
                return fx.id;
        return model::invalidId;
    }

    VocalPitchEditorView::KeyContext VocalPitchEditorView::resolveKeyContext() const
    {
        KeyContext ctx;
        const auto songKey = studio.songKey();
        const auto liveId = resolveLinkedLiveEffect();
        const model::Effect* liveFx = nullptr;
        if (liveId != model::invalidId)
        {
            for (const auto& ch : studio.project().mixer)
                for (const auto& fx : ch.effects)
                    if (fx.id == liveId)
                        liveFx = &fx;
        }

        const bool follow = liveFx == nullptr
                                ? true
                                : (liveFx->params.count ("followSongKey") == 0 || liveFx->params.at ("followSongKey") >= 0.5f);
        ctx.followingSongKey = follow;

        if (follow)
        {
            ctx.songKeyAssigned = songKey.has_value();
            ctx.mask = model::scale::pitchClassMask (songKey);
            if (songKey)
            {
                ctx.tonic = songKey->tonic;
                ctx.spellingKey = *songKey;
                ctx.badgeText = "Song Info" + middot() + juce::String::fromUTF8 (model::scale::songKeyText (*songKey).c_str());
            }
            else
            {
                ctx.tonic = 0;
                ctx.spellingKey = { 0, model::scale::Mode::major };
                ctx.badgeText = "No song key" + middot() + "Chromatic";
            }
            return ctx;
        }

        // Manual override from the linked Live PitchTune instance
        auto paramVal = [liveFx] (const char* id, float def) -> float
        {
            if (liveFx == nullptr) return def;
            const auto it = liveFx->params.find (id);
            return it != liveFx->params.end() ? it->second : def;
        };
        const int keyRoot = std::clamp (juce::roundToInt (paramVal ("key", 0.0f)), 0, 11);
        const int scaleChoice = std::clamp (juce::roundToInt (paramVal ("scale", 1.0f)), 0, 6);
        ctx.tonic = keyRoot;
        const auto spellMode = (scaleChoice == 2 || scaleChoice == 4 || scaleChoice == 6)
                                   ? model::scale::Mode::minor
                                   : model::scale::Mode::major;
        ctx.spellingKey = { keyRoot, spellMode };
        if (scaleChoice == 5)
        {
            std::uint16_t m = 0;
            for (int pc = 0; pc < 12; ++pc)
            {
                const std::string id = "note" + std::to_string (pc);
                if (paramVal (id.c_str(), 1.0f) >= 0.5f)
                    m |= static_cast<std::uint16_t> (1u << pc);
            }
            ctx.mask = m != 0u ? m : 0x0FFFu;
        }
        else
        {
            ctx.mask = dsp::mrAutoPitch::scaleMask (keyRoot, scaleChoice);
        }

        static constexpr const char* scaleLabels[] { "Chromatic", "Major", "Minor", "Pent Major", "Pent Minor", "Custom", "Harmonic Minor" };
        const auto rootName = juce::String::fromUTF8 (model::scale::pitchClassName (keyRoot, ctx.spellingKey).c_str());
        ctx.badgeText = "Manual" + middot() + rootName + " " + scaleLabels[scaleChoice];
        return ctx;
    }

    juce::String VocalPitchEditorView::formatMidiPitch (float midi, model::scale::SongKey spellingKey) const
    {
        if (midi < 0.0f)
            return "--";
        const int nearest = juce::roundToInt (midi);
        const int pc = ((nearest % 12) + 12) % 12;
        const int octave = (nearest / 12) - 1;
        const int cents = juce::roundToInt ((midi - static_cast<float> (nearest)) * 100.0f);
        auto name = juce::String::fromUTF8 (model::scale::pitchClassName (pc, spellingKey).c_str()) + juce::String (octave);
        if (cents != 0)
            name << " (" << (cents > 0 ? "+" : "") << juce::String (cents) << " ct)";
        return name;
    }

    juce::File VocalPitchEditorView::rawSourceFile() const
    {
        const auto* clip = findClip();
        if (clip == nullptr)
            return {};
        const auto& path = (clip->pitchEdit && ! clip->pitchEdit->sourceFile.empty())
                               ? clip->pitchEdit->sourceFile
                               : clip->audioFile;
        return juce::File (juce::String::fromUTF8 (path.c_str()));
    }

    void VocalPitchEditorView::syncFromClip()
    {
        const auto* clip = findClip();
        if (clip == nullptr)
            return;
        if (clip->pitchEdit)
        {
            draftNotes = clip->pitchEdit->notes;
            draftProtectedSpans = clip->pitchEdit->protectedSpans;
            nextRevision = std::max (nextRevision, clip->pitchEdit->editRevision + 1);
        }
        if (selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            selectedNoteIdx = draftNotes.empty() ? -1 : 0;
        refreshHeaderAndInspector();
    }

    void VocalPitchEditorView::projectChanged()
    {
        if (studio.songGeneration() != songGenAtOpen)
        {
            closeWindow();
            return;
        }
        if (findClip() == nullptr)
        {
            closeWindow();
            return;
        }
        // Song Info key changes update guides and badge immediately without mutating existing manual notes!
        refreshHeaderAndInspector();
        repaint();
    }

    void VocalPitchEditorView::timerCallback()
    {
        playBtn.setButtonText (studio.isPlaying() ? "Stop" : "Play");
        analyzeBtn.setButtonText (analyzing.load() ? "Cancel" : "Analyze");
        if (studio.isPlaying() || analyzing.load() || rendering.load())
            repaint();
    }

    void VocalPitchEditorView::cancelWorkers()
    {
        cancelFlag->store (true, std::memory_order_release);
        if (workerThread != nullptr)
        {
            workerThread->stopThread (4000);
            workerThread.reset();
        }
        analyzing.store (false);
        rendering.store (false);
    }

    void VocalPitchEditorView::analyzeSynchronouslyForPreview()
    {
        const auto src = rawSourceFile();
        juce::AudioBuffer<float> buf;
        double sr = 48000.0;
        if (! readAudioFile (src, buf, sr).ok())
            return;
        const auto mono = mixBufferToMono (buf);
        analysis = dsp::analyzeVocalMono (mono.data(), static_cast<int> (mono.size()), sr, 440.0);
        if (draftNotes.empty())
        {
            for (const auto& an : analysis.notes)
            {
                model::PitchTuneNote n;
                n.id = an.id;
                n.startSec = an.startSec;
                n.endSec = an.endSec;
                n.origMidiCenter = an.medianMidi;
                draftNotes.push_back (n);
            }
            draftProtectedSpans = analysis.protectedSpans;
        }
        viewStartSec = 0.0;
        viewSpanSec = std::max (1.0, analysis.durationSec);
        if (! draftNotes.empty())
        {
            float sum = 0.0f;
            for (const auto& n : draftNotes) sum += n.origMidiCenter;
            const float avg = sum / static_cast<float> (draftNotes.size());
            viewTopMidi = std::clamp (avg + 0.5f * viewSpanSemis, 48.0f, 100.0f);
            selectedNoteIdx = 0;
        }
        statusLabelText = "Ready" + middot() + juce::String (static_cast<int> (draftNotes.size())) + " notes";
        refreshHeaderAndInspector();
        repaint();
    }

    void VocalPitchEditorView::startAnalysis (bool forceRecompute)
    {
        const auto src = rawSourceFile();
        if (! src.existsAsFile())
        {
            statusLabelText = "Source audio file missing";
            repaint();
            return;
        }

        cancelWorkers();
        cancelFlag = std::make_shared<std::atomic<bool>> (false);
        analyzing.store (true);
        statusLabelText = "Analyzing vocal pitch...";
        repaint();

        auto alive = aliveFlag;
        auto cancel = cancelFlag;
        const auto cacheFile = cacheFileFor (src, 1);

        struct AnalyzeThread final : public juce::Thread
        {
            AnalyzeThread (std::function<void()> fn) : Thread ("PitchTuneAnalyze"), work (std::move (fn)) {}
            void run() override { work(); }
            std::function<void()> work;
        };

        workerThread = std::make_unique<AnalyzeThread> ([this, alive, cancel, src, cacheFile, forceRecompute]
        {
            dsp::VocalAnalysisResult res;
            bool loadedFromCache = false;
            if (! forceRecompute && loadAnalysisCache (cacheFile, res))
                loadedFromCache = true;

            if (! loadedFromCache)
            {
                juce::AudioBuffer<float> buf;
                double sr = 48000.0;
                const auto readRes = readAudioFile (src, buf, sr);
                if (readRes.ok() && ! cancel->load (std::memory_order_relaxed))
                {
                    const auto mono = mixBufferToMono (buf);
                    res = dsp::analyzeVocalMono (mono.data(), static_cast<int> (mono.size()), sr, 440.0, 0.0, 0.0, cancel.get());
                    if (! res.cancelled && ! res.frames.empty())
                        (void) saveAnalysisCache (cacheFile, res);
                }
            }

            juce::MessageManager::callAsync ([this, alive, cancel, res = std::move (res), loadedFromCache]() mutable
            {
                if (! alive->load (std::memory_order_acquire))
                    return;
                analyzing.store (false);
                if (res.cancelled || cancel->load (std::memory_order_relaxed))
                {
                    statusLabelText = "Analysis cancelled";
                    repaint();
                    return;
                }
                analysis = std::move (res);
                if (draftNotes.empty())
                {
                    for (const auto& an : analysis.notes)
                    {
                        model::PitchTuneNote n;
                        n.id = an.id;
                        n.startSec = an.startSec;
                        n.endSec = an.endSec;
                        n.origMidiCenter = an.medianMidi;
                        draftNotes.push_back (n);
                    }
                    draftProtectedSpans = analysis.protectedSpans;
                }
                viewStartSec = 0.0;
                viewSpanSec = std::max (1.0, analysis.durationSec);
                if (! draftNotes.empty())
                {
                    float sum = 0.0f;
                    for (const auto& n : draftNotes) sum += n.origMidiCenter;
                    viewTopMidi = std::clamp (sum / static_cast<float> (draftNotes.size()) + 0.5f * viewSpanSemis, 48.0f, 100.0f);
                    if (selectedNoteIdx < 0)
                        selectedNoteIdx = 0;
                }
                statusLabelText = (loadedFromCache ? "Cached" : "Analyzed")
                                  + middot() + juce::String (static_cast<int> (draftNotes.size())) + " notes";
                refreshHeaderAndInspector();
                applyAuditionMode (auditionMode);
                repaint();
            });
        });
        workerThread->startThread (juce::Thread::Priority::normal);
    }

    void VocalPitchEditorView::scheduleRenderFromDraft()
    {
        const auto src = rawSourceFile();
        if (! src.existsAsFile() || analysis.frames.empty())
            return;

        cancelWorkers();
        cancelFlag = std::make_shared<std::atomic<bool>> (false);
        rendering.store (true);
        statusLabelText = "Rendering vocal edits...";
        repaint();

        const auto rev = nextRevision++;
        const auto targetFolder = studio.pitchTuneEditsFolder();
        const auto notesSnapshot = draftNotes;
        const auto protectedSnapshot = draftProtectedSpans;
        const auto analysisSnapshot = analysis;
        const auto alive = aliveFlag;
        const auto cancel = cancelFlag;
        const auto targetClip = clipId;

        model::PitchTuneEdit editModel;
        editModel.version = 1;
        editModel.algorithmVersion = 1;
        editModel.sourceFile = src.getFullPathName().toStdString();
        editModel.sourceSize = static_cast<std::int64_t> (src.getSize());
        editModel.sourceMtimeMs = static_cast<std::int64_t> (src.getLastModificationTime().toMilliseconds());
        editModel.sourceSampleRate = analysisSnapshot.sampleRate;
        editModel.regionStartSec = analysisSnapshot.regionStartSec;
        editModel.regionEndSec = analysisSnapshot.regionEndSec;
        editModel.editRevision = rev;
        editModel.notes = notesSnapshot;
        editModel.protectedSpans = protectedSnapshot;

        auto renderJob = std::make_shared<Studio::ScopedRenderJob> (studio.beginPitchTuneRenderJob());

        struct RenderThread final : public juce::Thread
        {
            RenderThread (std::function<void()> fn) : Thread ("PitchTuneRender"), work (std::move (fn)) {}
            void run() override { work(); }
            std::function<void()> work;
        };

        workerThread = std::make_unique<RenderThread> ([this, alive, cancel, src, targetFolder, analysisSnapshot,
                                                        notesSnapshot, protectedSnapshot, editModel = std::move (editModel),
                                                        rev, targetClip, renderJob]() mutable
        {
            juce::AudioBuffer<float> srcBuf;
            double sr = 48000.0;
            const auto readRes = readAudioFile (src, srcBuf, sr);
            juce::File outFile;
            bool ok = false;

            if (readRes.ok() && srcBuf.getNumSamples() > 0 && ! cancel->load (std::memory_order_relaxed))
            {
                std::vector<dsp::VocalNoteEdit> dspEdits;
                dspEdits.reserve (notesSnapshot.size());
                for (const auto& n : notesSnapshot)
                {
                    dsp::VocalNoteEdit e;
                    e.startSec = n.startSec;
                    e.endSec = n.endSec;
                    e.origMedianMidi = n.origMidiCenter;
                    e.centerOffsetCents = n.centerOffsetCents;
                    e.driftCorrection = n.driftCorrection;
                    e.vibratoScale = n.vibratoScale;
                    e.locked = n.locked;
                    e.curveAnchors = n.curveAnchors;
                    dspEdits.push_back (std::move (e));
                }

                juce::AudioBuffer<float> dstBuf (srcBuf.getNumChannels(), srcBuf.getNumSamples());
                const float* sL = srcBuf.getReadPointer (0);
                const float* sR = srcBuf.getNumChannels() > 1 ? srcBuf.getReadPointer (1) : nullptr;
                float* dL = dstBuf.getWritePointer (0);
                float* dR = dstBuf.getNumChannels() > 1 ? dstBuf.getWritePointer (1) : nullptr;

                if (dsp::renderVocalPitchEdits (sL, sR, srcBuf.getNumSamples(), sr, analysisSnapshot,
                                                dspEdits, protectedSnapshot, dL, dR, cancel.get()))
                {
                    (void) targetFolder.createDirectory();
                    const auto stem = src.getFileNameWithoutExtension();
                    outFile = targetFolder.getChildFile (stem + "_pt_r" + juce::String (static_cast<juce::int64> (rev)) + ".wav");
                    ok = writeFloatWav (outFile, dstBuf, sr).ok();
                }
            }

            renderJob->release();

            juce::MessageManager::callAsync ([this, alive, cancel, ok, outFile, editModel = std::move (editModel), rev, targetClip]() mutable
            {
                if (! alive->load (std::memory_order_acquire))
                    return;
                rendering.store (false);
                if (! ok || cancel->load (std::memory_order_relaxed))
                {
                    statusLabelText = cancel->load() ? "Render cancelled" : "Render failed";
                    repaint();
                    return;
                }
                const auto res = studio.applyPitchTuneEdit (targetClip, std::move (editModel), outFile, rev);
                statusLabelText = res.ok() ? ("Applied rev " + juce::String (static_cast<juce::int64> (rev)))
                                           : juce::String::fromUTF8 (res.message().c_str());
                applyAuditionMode (auditionMode);
                repaint();
            });
        });
        workerThread->startThread (juce::Thread::Priority::normal);
    }

    void VocalPitchEditorView::applyAuditionMode (AuditionMode mode)
    {
        auditionMode = mode;
        audOrigBtn.setToggleState (mode == AuditionMode::original, juce::dontSendNotification);
        audEditedBtn.setToggleState (mode == AuditionMode::edited, juce::dontSendNotification);
        audHybridBtn.setToggleState (mode == AuditionMode::editedPlusLive, juce::dontSendNotification);

        const auto* clip = findClip();
        if (clip == nullptr)
            return;
        const auto liveId = resolveLinkedLiveEffect();
        const auto srcPath = rawSourceFile().getFullPathName().toStdString();

        engine::ProjectPlayer::PitchTuneAudition aud;
        if (mode == AuditionMode::original)
        {
            aud.clipId = clipId;
            aud.fileOverride = srcPath;
            aud.bypassEffectId = liveId;
        }
        else if (mode == AuditionMode::edited)
        {
            aud.clipId = clipId;
            aud.bypassEffectId = liveId;
        }
        else // editedPlusLive
        {
            aud.clipId = clipId;
            aud.enableEffectId = liveId;
        }
        studio.setPitchTuneAudition (std::move (aud));
        repaint();
    }

    void VocalPitchEditorView::snapNotesToCurrentScale (bool selectedOnly)
    {
        const auto ctx = resolveKeyContext();
        bool changedAny = false;
        for (size_t i = 0; i < draftNotes.size(); ++i)
        {
            if (selectedOnly && static_cast<int> (i) != selectedNoteIdx)
                continue;
            auto& n = draftNotes[i];
            if (n.locked)
                continue;
            const float currentMidi = n.origMidiCenter + n.centerOffsetCents / 100.0f;
            const float delta = dsp::nearestScaleOffsetCents (currentMidi, ctx.mask);
            n.centerOffsetCents = std::clamp (n.centerOffsetCents + delta, -1200.0f, 1200.0f);
            changedAny = true;
        }
        if (changedAny)
        {
            refreshHeaderAndInspector();
            scheduleRenderFromDraft();
            repaint();
        }
    }

    void VocalPitchEditorView::joinSelectedWithNext()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx + 1 >= static_cast<int> (draftNotes.size()))
            return;
        auto& a = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        const auto& b = draftNotes[static_cast<size_t> (selectedNoteIdx + 1)];
        if (a.locked || b.locked)
            return;
        a.endSec = b.endSec;
        a.curveAnchors.insert (a.curveAnchors.end(), b.curveAnchors.begin(), b.curveAnchors.end());
        draftNotes.erase (draftNotes.begin() + (selectedNoteIdx + 1));
        refreshHeaderAndInspector();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::resetSelectedNote()
    {
        if (selectedNoteIdx < 0 || selectedNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
        n.centerOffsetCents = 0.0f;
        n.driftCorrection = 0.0f;
        n.vibratoScale = 1.0f;
        n.locked = false;
        n.curveAnchors.clear();
        refreshHeaderAndInspector();
        scheduleRenderFromDraft();
        repaint();
    }

    void VocalPitchEditorView::revertToOriginal()
    {
        cancelWorkers();
        for (auto& n : draftNotes)
        {
            n.centerOffsetCents = 0.0f;
            n.driftCorrection = 0.0f;
            n.vibratoScale = 1.0f;
            n.locked = false;
            n.curveAnchors.clear();
        }
        (void) studio.revertClipPitchTune (clipId);
        statusLabelText = "Reverted to original vocal take";
        refreshHeaderAndInspector();
        repaint();
    }

    void VocalPitchEditorView::addLiveInsertToTrackChannel()
    {
        int ch = -1;
        if (resolveLinkedLiveEffect (&ch) != model::invalidId || ch < 0)
            return;
        studio.checkpoint();
        const auto fxId = studio.project().addEffect (ch, "mrAutoPitch");
        studio.changed();
        preferredLiveId = fxId;
        refreshHeaderAndInspector();
        applyAuditionMode (auditionMode);
        repaint();
    }

    void VocalPitchEditorView::refreshHeaderAndInspector()
    {
        int ch = -1;
        const auto liveId = resolveLinkedLiveEffect (&ch);
        addLiveBtn.setVisible (liveId == model::invalidId && ch >= 0);

        const bool hasSel = selectedNoteIdx >= 0 && selectedNoteIdx < static_cast<int> (draftNotes.size());
        const bool unlocked = hasSel && ! draftNotes[static_cast<size_t> (selectedNoteIdx)].locked;

        centerSlider.setEnabled (unlocked);
        driftSlider.setEnabled (unlocked);
        vibratoSlider.setEnabled (unlocked);
        snapOneBtn.setEnabled (unlocked);
        lockNoteBtn.setEnabled (hasSel);
        resetNoteBtn.setEnabled (hasSel);
        joinBtn.setEnabled (hasSel && selectedNoteIdx + 1 < static_cast<int> (draftNotes.size()));

        if (hasSel)
        {
            const auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
            centerSlider.setValue (n.centerOffsetCents, juce::dontSendNotification);
            driftSlider.setValue (n.driftCorrection * 100.0f, juce::dontSendNotification);
            vibratoSlider.setValue (n.vibratoScale * 100.0f, juce::dontSendNotification);
            centerValLabel.setText ((n.centerOffsetCents >= 0.0f ? "+" : "") + juce::String (juce::roundToInt (n.centerOffsetCents)) + " ct", juce::dontSendNotification);
            driftValLabel.setText (juce::String (juce::roundToInt (n.driftCorrection * 100.0f)) + "%", juce::dontSendNotification);
            vibratoValLabel.setText (juce::String (juce::roundToInt (n.vibratoScale * 100.0f)) + "%", juce::dontSendNotification);
            lockNoteBtn.setButtonText (n.locked ? "Unlock Note" : "Protect Note");
            clearCurveBtn.setEnabled (unlocked && ! n.curveAnchors.empty());
        }
        else
        {
            centerValLabel.setText ("--", juce::dontSendNotification);
            driftValLabel.setText ("--", juce::dontSendNotification);
            vibratoValLabel.setText ("--", juce::dontSendNotification);
            clearCurveBtn.setEnabled (false);
        }
    }

    // -----------------------------------------------------------------------------------------
    juce::Rectangle<int> VocalPitchEditorView::headerArea() const { return getLocalBounds().removeFromTop (kHeaderH); }
    juce::Rectangle<int> VocalPitchEditorView::toolbarArea() const { return getLocalBounds().withTrimmedTop (kHeaderH).removeFromTop (kToolbarH); }
    juce::Rectangle<int> VocalPitchEditorView::bottomBarArea() const { return getLocalBounds().removeFromBottom (kBottomH); }
    juce::Rectangle<int> VocalPitchEditorView::inspectorArea() const
    {
        return getLocalBounds().withTrimmedTop (kHeaderH + kToolbarH).withTrimmedBottom (kBottomH).removeFromRight (kInspectorW);
    }
    juce::Rectangle<int> VocalPitchEditorView::pianoRulerArea() const
    {
        return getLocalBounds().withTrimmedTop (kHeaderH + kToolbarH + kRulerH).withTrimmedBottom (kBottomH).removeFromLeft (kPianoW);
    }
    juce::Rectangle<int> VocalPitchEditorView::timeRulerArea() const
    {
        return getLocalBounds().withTrimmedTop (kHeaderH + kToolbarH).withTrimmedBottom (kBottomH)
                               .withTrimmedLeft (kPianoW).withTrimmedRight (kInspectorW).removeFromTop (kRulerH);
    }
    juce::Rectangle<int> VocalPitchEditorView::gridArea() const
    {
        return getLocalBounds().withTrimmedTop (kHeaderH + kToolbarH + kRulerH).withTrimmedBottom (kBottomH)
                               .withTrimmedLeft (kPianoW).withTrimmedRight (kInspectorW);
    }

    float VocalPitchEditorView::secToX (double sec) const noexcept
    {
        const auto g = gridArea();
        return static_cast<float> (g.getX()) + static_cast<float> ((sec - viewStartSec) / std::max (0.05, viewSpanSec)) * static_cast<float> (g.getWidth());
    }

    double VocalPitchEditorView::xToSec (float x) const noexcept
    {
        const auto g = gridArea();
        const double u = static_cast<double> (x - static_cast<float> (g.getX())) / static_cast<double> (std::max (1, g.getWidth()));
        return std::max (0.0, viewStartSec + u * viewSpanSec);
    }

    float VocalPitchEditorView::midiToY (float midi) const noexcept
    {
        const auto g = gridArea();
        return static_cast<float> (g.getY()) + ((viewTopMidi - midi) / std::max (4.0f, viewSpanSemis)) * static_cast<float> (g.getHeight());
    }

    float VocalPitchEditorView::yToMidi (float y) const noexcept
    {
        const auto g = gridArea();
        return viewTopMidi - ((y - static_cast<float> (g.getY())) / static_cast<float> (std::max (1, g.getHeight()))) * viewSpanSemis;
    }

    int VocalPitchEditorView::hitTestNote (juce::Point<float> pos) const noexcept
    {
        const float rowH = std::max (12.0f, static_cast<float> (gridArea().getHeight()) / std::max (4.0f, viewSpanSemis));
        for (int i = 0; i < static_cast<int> (draftNotes.size()); ++i)
        {
            const auto& n = draftNotes[static_cast<size_t> (i)];
            const float x0 = secToX (n.startSec);
            const float x1 = std::max (x0 + 8.0f, secToX (n.endSec));
            const float yc = midiToY (n.origMidiCenter + n.centerOffsetCents / 100.0f);
            if (pos.x >= x0 && pos.x <= x1 && std::abs (pos.y - yc) <= rowH * 0.65f)
                return i;
        }
        return -1;
    }

    // -----------------------------------------------------------------------------------------
    void VocalPitchEditorView::resized()
    {
        auto h = headerArea().reduced (space::md, 9);
        h.removeFromLeft (185); // title badge painted on left
        liveTabBtn.setBounds (h.removeFromLeft (60));
        h.removeFromLeft (4);
        editorTabBtn.setBounds (h.removeFromLeft (92));
        analyzeBtn.setBounds (h.removeFromRight (84));
        h.removeFromRight (6);
        addLiveBtn.setBounds (h.removeFromRight (84));

        auto tb = toolbarArea().reduced (space::md, 5);
        selectToolBtn.setBounds (tb.removeFromLeft (64)); tb.removeFromLeft (4);
        splitToolBtn.setBounds (tb.removeFromLeft (56));  tb.removeFromLeft (4);
        curveToolBtn.setBounds (tb.removeFromLeft (60));  tb.removeFromLeft (4);
        lockToolBtn.setBounds (tb.removeFromLeft (68));   tb.removeFromLeft (16);
        snapBtn.setBounds (tb.removeFromLeft (104));      tb.removeFromLeft (4);
        joinBtn.setBounds (tb.removeFromLeft (54));       tb.removeFromLeft (4);
        resetNoteBtn.setBounds (tb.removeFromLeft (86));
        revertBtn.setBounds (tb.removeFromRight (114));

        auto insp = inspectorArea().reduced (space::md, space::md);
        insp.removeFromTop (84); // note summary header
        auto placeRow = [&] (juce::Slider& sl, juce::Label& val)
        {
            auto r = insp.removeFromTop (18);
            val.setBounds (r.removeFromRight (64));
            insp.removeFromTop (2);
            sl.setBounds (insp.removeFromTop (24));
            insp.removeFromTop (12);
        };
        placeRow (centerSlider, centerValLabel);
        placeRow (driftSlider, driftValLabel);
        placeRow (vibratoSlider, vibratoValLabel);

        auto btnRow1 = insp.removeFromTop (26);
        snapOneBtn.setBounds (btnRow1.removeFromLeft (btnRow1.getWidth() / 2 - 3));
        btnRow1.removeFromLeft (6);
        lockNoteBtn.setBounds (btnRow1);
        insp.removeFromTop (8);
        clearCurveBtn.setBounds (insp.removeFromTop (26));

        auto bot = bottomBarArea().reduced (space::md, 7);
        playBtn.setBounds (bot.removeFromLeft (68));
        bot.removeFromLeft (16);
        audOrigBtn.setBounds (bot.removeFromLeft (78)); bot.removeFromLeft (4);
        audEditedBtn.setBounds (bot.removeFromLeft (74)); bot.removeFromLeft (4);
        audHybridBtn.setBounds (bot.removeFromLeft (104));
    }

    void VocalPitchEditorView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const auto ctx = resolveKeyContext();
        const model::Track* owner = nullptr;
        const auto* clip = findClip (&owner);
        int linkedCh = -1;
        const auto liveId = resolveLinkedLiveEffect (&linkedCh);

        // Header bar
        const auto hdr = headerArea();
        g.setColour (colour::panel);
        g.fillRect (hdr);
        g.setColour (colour::hairline);
        g.fillRect (hdr.getX(), hdr.getBottom() - 1, hdr.getWidth(), 1);

        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        g.drawText ("Mr Vocal PitchTune", hdr.withWidth (185).reduced (space::md, 0), juce::Justification::centredLeft, true);

        // Key badge + linked Live status in header center
        auto badgeArea = hdr.withTrimmedLeft (360).withTrimmedRight (190).reduced (4, 10);
        auto keyPill = badgeArea.removeFromLeft (std::min (220, badgeArea.getWidth()));
        g.setColour (ctx.followingSongKey ? colour::accentSoft : colour::raised);
        g.fillRoundedRectangle (keyPill.toFloat(), 5.0f);
        g.setColour (ctx.followingSongKey ? colour::accent : colour::line);
        g.drawRoundedRectangle (keyPill.toFloat(), 5.0f, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (ctx.badgeText, keyPill.reduced (8, 0), juce::Justification::centredLeft, true);

        badgeArea.removeFromLeft (10);
        const juce::String linkText = liveId != model::invalidId
                                          ? ("Linked: Ch " + juce::String (linkedCh) + " Live")
                                          : ("No Live insert" + (owner != nullptr ? middot() + juce::String::fromUTF8 (owner->name.c_str()) : juce::String()));
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText (linkText, badgeArea, juce::Justification::centredLeft, true);

        // Toolbar separator
        const auto tb = toolbarArea();
        g.setColour (colour::panel);
        g.fillRect (tb);
        g.setColour (colour::hairline);
        g.fillRect (tb.getX(), tb.getBottom() - 1, tb.getWidth(), 1);

        // Piano ruler + Pitch Grid
        const auto piano = pianoRulerArea();
        const auto ruler = timeRulerArea();
        const auto grid = gridArea();

        g.setColour (colour::panel);
        g.fillRect (ruler);
        g.fillRect (piano);
        g.setColour (colour::hairline);
        g.fillRect (ruler.getX(), ruler.getBottom() - 1, ruler.getWidth(), 1);

        const int midiHi = static_cast<int> (std::ceil (viewTopMidi));
        const int midiLo = static_cast<int> (std::floor (viewTopMidi - viewSpanSemis));
        const float rowH = static_cast<float> (grid.getHeight()) / std::max (4.0f, viewSpanSemis);

        g.saveState();
        g.reduceClipRegion (grid);
        g.setColour (colour::raised);
        g.fillRect (grid);

        for (int m = midiLo; m <= midiHi; ++m)
        {
            const int pc = ((m % 12) + 12) % 12;
            const bool allowed = (ctx.mask & static_cast<std::uint16_t> (1u << pc)) != 0u;
            const bool isTonic = ctx.songKeyAssigned && pc == ctx.tonic;
            const float yCenter = midiToY (static_cast<float> (m));
            const juce::Rectangle<float> row (static_cast<float> (grid.getX()), yCenter - 0.5f * rowH,
                                              static_cast<float> (grid.getWidth()), rowH);
            if (isTonic)
            {
                g.setColour (colour::accentSoft.withAlpha (0.55f));
                g.fillRect (row);
            }
            else if (! allowed)
            {
                g.setColour (colour::canvas.withAlpha (0.45f));
                g.fillRect (row);
            }
            else if (isBlackKey (pc))
            {
                g.setColour (colour::panel.withAlpha (0.35f));
                g.fillRect (row);
            }
            g.setColour (colour::hairline.withAlpha (0.45f));
            g.fillRect (row.getX(), row.getBottom(), row.getWidth(), 1.0f);
        }

        // Protected unvoiced consonant / breath spans (hatched overlay)
        for (const auto& sp : draftProtectedSpans)
        {
            const float x0 = secToX (sp.first);
            const float x1 = secToX (sp.second);
            if (x1 < static_cast<float> (grid.getX()) || x0 > static_cast<float> (grid.getRight()))
                continue;
            const juce::Rectangle<float> pr (x0, static_cast<float> (grid.getY()),
                                             std::max (2.0f, x1 - x0), static_cast<float> (grid.getHeight()));
            g.setColour (colour::textDim.withAlpha (0.09f));
            g.fillRect (pr);
            g.setColour (colour::textDim.withAlpha (0.28f));
            g.drawRect (pr, 1.0f);
        }

        // Original analyzed pitch contour (dashed muted trace)
        if (analysis.frames.size() >= 2)
        {
            juce::Path origPath;
            bool penDown = false;
            for (const auto& f : analysis.frames)
            {
                if (! f.voiced || f.midi < 0.0f) { penDown = false; continue; }
                const float x = secToX (f.timeSec);
                const float y = midiToY (f.midi);
                if (! penDown) { origPath.startNewSubPath (x, y); penDown = true; }
                else           { origPath.lineTo (x, y); }
            }
            juce::Path dashed;
            const float dashLen[2] { 4.0f, 3.0f };
            juce::PathStrokeType (1.25f).createDashedStroke (dashed, origPath, dashLen, 2);
            g.setColour (colour::textDim.withAlpha (0.55f));
            g.fillPath (dashed);
        }

        // Editable note blobs + edited contour + curve anchors
        for (int i = 0; i < static_cast<int> (draftNotes.size()); ++i)
        {
            const auto& n = draftNotes[static_cast<size_t> (i)];
            const float x0 = secToX (n.startSec);
            const float x1 = std::max (x0 + 8.0f, secToX (n.endSec));
            const float editedMidi = n.origMidiCenter + n.centerOffsetCents / 100.0f;
            const float yc = midiToY (editedMidi);
            const float h = std::clamp (rowH * 0.88f, 12.0f, 28.0f);
            const juce::Rectangle<float> blob (x0, yc - 0.5f * h, x1 - x0, h);

            const bool selected = (i == selectedNoteIdx);
            const auto baseCol = n.locked ? colour::textDim : (selected ? colour::accent : colour::success);
            g.setColour (baseCol.withAlpha (selected ? 0.34f : 0.22f));
            g.fillRoundedRectangle (blob, 5.0f);
            g.setColour (baseCol.withAlpha (selected ? 0.95f : 0.75f));
            g.drawRoundedRectangle (blob, 5.0f, selected ? 1.8f : 1.1f);

            // Center pitch guide line inside blob
            g.setColour (colour::text.withAlpha (0.85f));
            g.drawLine (blob.getX() + 3.0f, yc, blob.getRight() - 3.0f, yc, 1.4f);

            // Curve anchors if present
            if (! n.curveAnchors.empty())
            {
                juce::Path cp;
                for (size_t k = 0; k < n.curveAnchors.size(); ++k)
                {
                    const float ax = secToX (n.curveAnchors[k].first);
                    const float ay = midiToY (n.curveAnchors[k].second);
                    if (k == 0) cp.startNewSubPath (ax, ay);
                    else        cp.lineTo (ax, ay);
                }
                g.setColour (colour::warning);
                g.strokePath (cp, juce::PathStrokeType (1.8f));
                for (const auto& a : n.curveAnchors)
                {
                    const float ax = secToX (a.first);
                    const float ay = midiToY (a.second);
                    g.setColour (colour::warning);
                    g.fillEllipse (ax - 3.5f, ay - 3.5f, 7.0f, 7.0f);
                }
            }

            if (blob.getWidth() >= 38.0f)
            {
                g.setColour (colour::text);
                g.setFont (monoFont (type::caption));
                const int nearest = juce::roundToInt (editedMidi);
                const auto lbl = juce::String::fromUTF8 (model::scale::pitchClassName (((nearest % 12) + 12) % 12, ctx.spellingKey).c_str())
                                 + juce::String ((nearest / 12) - 1)
                                 + (n.locked ? " [L]" : "");
                g.drawText (lbl, blob.reduced (5.0f, 0.0f), juce::Justification::centredLeft, true);
            }
        }

        // Playhead line
        if (clip != nullptr)
        {
            const double songSec = studio.project().secondsAt (studio.playhead());
            const double clipStartSec = studio.project().secondsAt (clip->startBeat);
            const double fileSec = clip->audioOffsetSeconds + (songSec - clipStartSec);
            const float px = secToX (fileSec);
            if (px >= static_cast<float> (grid.getX()) && px <= static_cast<float> (grid.getRight()))
            {
                g.setColour (colour::accent);
                g.fillRect (px, static_cast<float> (grid.getY()), 1.5f, static_cast<float> (grid.getHeight()));
            }
        }
        g.restoreState();

        // Time ruler ticks
        g.setFont (monoFont (type::caption));
        const double stepSec = viewSpanSec > 8.0 ? 1.0 : (viewSpanSec > 3.0 ? 0.5 : 0.25);
        for (double t = std::ceil (viewStartSec / stepSec) * stepSec; t <= viewStartSec + viewSpanSec; t += stepSec)
        {
            const float x = secToX (t);
            if (x < static_cast<float> (ruler.getX()) || x > static_cast<float> (ruler.getRight()))
                continue;
            g.setColour (colour::gridBar);
            g.fillRect (x, static_cast<float> (ruler.getBottom() - 6), 1.0f, 6.0f);
            g.setColour (colour::textFaint);
            g.drawText (juce::String (t, 2) + "s", juce::Rectangle<float> (x + 3.0f, static_cast<float> (ruler.getY()), 52.0f, static_cast<float> (ruler.getHeight())),
                        juce::Justification::centredLeft);
        }

        // Piano ruler keys
        g.saveState();
        g.reduceClipRegion (piano);
        for (int m = midiLo; m <= midiHi; ++m)
        {
            const int pc = ((m % 12) + 12) % 12;
            const bool allowed = (ctx.mask & static_cast<std::uint16_t> (1u << pc)) != 0u;
            const bool isTonic = ctx.songKeyAssigned && pc == ctx.tonic;
            const float yCenter = midiToY (static_cast<float> (m));
            const juce::Rectangle<float> keyR (static_cast<float> (piano.getX()), yCenter - 0.5f * rowH,
                                               static_cast<float> (piano.getWidth() - 1), rowH);
            g.setColour (isBlackKey (pc) ? colour::canvas : colour::raised);
            g.fillRect (keyR);
            if (isTonic)
            {
                g.setColour (colour::accent);
                g.fillRect (keyR.withWidth (4.0f));
            }
            else if (allowed)
            {
                g.setColour (colour::success.withAlpha (0.65f));
                g.fillRect (keyR.withWidth (2.5f));
            }
            g.setColour (colour::hairline);
            g.fillRect (keyR.getX(), keyR.getBottom(), keyR.getWidth(), 1.0f);
            if (rowH >= 11.0f)
            {
                g.setColour (allowed ? colour::text : colour::textFaint);
                g.setFont (monoFont (type::caption));
                const auto name = juce::String::fromUTF8 (model::scale::pitchClassName (pc, ctx.spellingKey).c_str()) + juce::String ((m / 12) - 1);
                g.drawText (name, keyR.reduced (8.0f, 0.0f), juce::Justification::centredLeft, true);
            }
        }
        g.restoreState();

        // Right inspector panel
        const auto insp = inspectorArea();
        g.setColour (colour::panel);
        g.fillRect (insp);
        g.setColour (colour::hairline);
        g.fillRect (insp.getX(), insp.getY(), 1, insp.getHeight());

        auto ir = insp.reduced (space::md, space::md);
        g.setColour (colour::text);
        g.setFont (font (type::label, Weight::semibold));
        if (selectedNoteIdx >= 0 && selectedNoteIdx < static_cast<int> (draftNotes.size()))
        {
            const auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
            const float edited = n.origMidiCenter + n.centerOffsetCents / 100.0f;
            g.drawText ("Selected Note", ir.removeFromTop (18), juce::Justification::centredLeft);
            g.setFont (monoFont (type::body));
            g.setColour (colour::accent);
            g.drawText (formatMidiPitch (edited, ctx.spellingKey), ir.removeFromTop (22), juce::Justification::centredLeft);
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            g.drawText ("Orig: " + formatMidiPitch (n.origMidiCenter, ctx.spellingKey), ir.removeFromTop (16), juce::Justification::centredLeft);
            g.drawText (juce::String (n.startSec, 2) + "s - " + juce::String (n.endSec, 2) + "s"
                        + (n.locked ? "  (Protected)" : ""), ir.removeFromTop (16), juce::Justification::centredLeft);
        }
        else
        {
            g.drawText ("No Note Selected", ir.removeFromTop (20), juce::Justification::centredLeft);
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            g.drawFittedText ("Click any analyzed vocal note blob to inspect or tune pitch center, slow drift, and vibrato.",
                              ir.removeFromTop (52), juce::Justification::topLeft, 3);
        }

        // Slider labels in inspector
        auto lblArea = insp.reduced (space::md, space::md);
        lblArea.removeFromTop (84);
        g.setFont (font (type::caption, Weight::medium));
        g.setColour (colour::textDim);
        for (const char* name : { "Pitch Center", "Drift Straighten", "Vibrato Scale" })
        {
            g.drawText (name, lblArea.removeFromTop (18), juce::Justification::centredLeft);
            lblArea.removeFromTop (38);
        }

        // Provenance footer inside inspector
        const auto srcName = rawSourceFile().getFileName();
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawFittedText ("Source: " + (srcName.isNotEmpty() ? srcName : juce::String ("(none)"))
                          + "\nOriginal recording preserved",
                          insp.reduced (space::md).removeFromBottom (34), juce::Justification::bottomLeft, 2);

        // Bottom hybrid audition bar
        const auto bot = bottomBarArea();
        g.setColour (colour::panel);
        g.fillRect (bot);
        g.setColour (colour::hairline);
        g.fillRect (bot.getX(), bot.getY(), bot.getWidth(), 1);
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::caption));
        g.drawText (statusLabelText, bot.reduced (space::md, 0).removeFromRight (320), juce::Justification::centredRight, true);
    }

    // -----------------------------------------------------------------------------------------
    void VocalPitchEditorView::mouseDown (const juce::MouseEvent& e)
    {
        if (! gridArea().contains (e.getPosition()))
            return;

        const int hit = hitTestNote (e.position);
        selectedNoteIdx = hit;
        refreshHeaderAndInspector();

        if (hit < 0)
        {
            repaint();
            return;
        }

        auto& n = draftNotes[static_cast<size_t> (hit)];
        if (activeTool == Tool::protect)
        {
            n.locked = ! n.locked;
            refreshHeaderAndInspector();
            scheduleRenderFromDraft();
            repaint();
            return;
        }
        if (activeTool == Tool::split && ! n.locked)
        {
            const double splitT = xToSec (e.position.x);
            if (splitT > n.startSec + 0.03 && splitT < n.endSec - 0.03)
            {
                model::PitchTuneNote right = n;
                right.id = static_cast<model::Id> (draftNotes.size() + 100);
                right.startSec = splitT;
                n.endSec = splitT;
                draftNotes.insert (draftNotes.begin() + (hit + 1), std::move (right));
                refreshHeaderAndInspector();
                scheduleRenderFromDraft();
                repaint();
            }
            return;
        }
        if (activeTool == Tool::curve && ! n.locked)
        {
            const double t = std::clamp (xToSec (e.position.x), n.startSec, n.endSec);
            const float targetMidi = std::clamp (yToMidi (e.position.y), 24.0f, 108.0f);
            n.curveAnchors.emplace_back (t, targetMidi);
            std::sort (n.curveAnchors.begin(), n.curveAnchors.end(),
                       [] (const auto& a, const auto& b) { return a.first < b.first; });
            refreshHeaderAndInspector();
            scheduleRenderFromDraft();
            repaint();
            return;
        }
        if (activeTool == Tool::select && ! n.locked)
        {
            draggingNote = true;
            dragNoteIdx = hit;
            dragStartY = e.position.y;
            dragOrigCenterCents = n.centerOffsetCents;
        }
        repaint();
    }

    void VocalPitchEditorView::mouseDrag (const juce::MouseEvent& e)
    {
        if (! draggingNote || dragNoteIdx < 0 || dragNoteIdx >= static_cast<int> (draftNotes.size()))
            return;
        auto& n = draftNotes[static_cast<size_t> (dragNoteIdx)];
        if (n.locked)
            return;
        const float rowH = std::max (4.0f, static_cast<float> (gridArea().getHeight()) / std::max (4.0f, viewSpanSemis));
        const float deltaSemis = (dragStartY - e.position.y) / rowH;
        float cents = dragOrigCenterCents + deltaSemis * 100.0f;
        if (! e.mods.isShiftDown())
        {
            // Snap to nearest semitone relative to equal temperament
            const float target = std::round (n.origMidiCenter + cents / 100.0f);
            cents = (target - n.origMidiCenter) * 100.0f;
        }
        n.centerOffsetCents = std::clamp (cents, -1200.0f, 1200.0f);
        refreshHeaderAndInspector();
        repaint();
    }

    void VocalPitchEditorView::mouseUp (const juce::MouseEvent&)
    {
        if (draggingNote)
        {
            draggingNote = false;
            dragNoteIdx = -1;
            scheduleRenderFromDraft();
        }
    }

    void VocalPitchEditorView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        if (e.mods.isCtrlDown() || e.mods.isCommandDown())
        {
            const double factor = wheel.deltaY > 0.0f ? 0.85 : 1.18;
            viewSpanSec = std::clamp (viewSpanSec * factor, 0.25, std::max (1.0, analysis.durationSec * 1.5));
        }
        else
        {
            viewTopMidi = std::clamp (viewTopMidi + wheel.deltaY * 6.0f, 36.0f, 108.0f);
        }
        repaint();
    }

    bool VocalPitchEditorView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::spaceKey)
        {
            studio.togglePlay();
            return true;
        }
        if (selectedNoteIdx >= 0 && selectedNoteIdx < static_cast<int> (draftNotes.size()))
        {
            auto& n = draftNotes[static_cast<size_t> (selectedNoteIdx)];
            if (! n.locked && (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey))
            {
                const float step = k.getModifiers().isShiftDown() ? 10.0f : 100.0f;
                const float dir = k == juce::KeyPress::upKey ? 1.0f : -1.0f;
                n.centerOffsetCents = std::clamp (n.centerOffsetCents + dir * step, -1200.0f, 1200.0f);
                refreshHeaderAndInspector();
                scheduleRenderFromDraft();
                repaint();
                return true;
            }
        }
        return false;
    }
}
