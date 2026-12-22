#include "FrequencyView.h"
#include "EffectPresetView.h"

#include "../FrequencyAnalysis.h"

#include <ms/dsp/Spectrum.h>
#include <ms/model/Mastering.h>
#include <ms/model/Roles.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace eq = dsp::studioEq;
    namespace fq = model::frequency;

    namespace
    {
        constexpr double lowHz = 20.0, highHz = 20000.0;
        constexpr float gainRange = 18.0f;                 // the EQ scale: +-18 dB over the plot height
        constexpr float floorDb = -90.0f;                  // the spectrum scale: -90 .. 0 dBFS
        constexpr float handleRadius = 7.0f;
        constexpr int zoneRow = 18, freqRow = 14, bandRow = 20, gainGutter = 28;

        juce::String hzText (double f)
        {
            if (f >= 1000.0)
            {
                const auto k = f / 1000.0;
                return juce::String (k, k >= 10.0 || std::abs (k - std::round (k)) < 0.05 ? 0 : 1) + " kHz";
            }
            return juce::String (juce::roundToInt (f)) + " Hz";
        }

        juce::String dbText (float db) { return (db > 0.04f ? "+" : "") + juce::String (db, 1) + " dB"; }

        int bandOfHandle (int handle) noexcept { return handle - 2; }
        constexpr int dynamicHandle = 2 + eq::bandCount;   // the dynamic band (ADR-0092)
        constexpr int handleCount = dynamicHandle + 1;
    }

    // =================================================================================
    struct FrequencyView::Job
    {
        model::Project song;
        int channel = -1;
        double fromBeat = 0.0;
        std::vector<fq::Clash> found;
        juce::String error;
        std::atomic<float> progress { 0.0f };
        std::atomic<bool> cancel { false }, done { false };
    };

    FrequencyView::FrequencyView (Studio& s) : studio (s)
    {
        addButton.setTooltip ("Adds a Studio EQ in the channel's first effect slot: low and high cut, two shelves and five bells");
        addButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        addButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        addButton.onClick = [this]
        {
            studio.checkpoint();
            if (fq::ensureStudioEq (studio.project(), channel()) < 0)
                studio.setMessage ("This channel's effect slots are full: free one to add a Studio EQ");
            studio.changed();
        };
        bypassButton.setClickingTogglesState (false);
        bypassButton.setTooltip ("Turns the Studio EQ on or off, to compare (bypass)");
        bypassButton.onClick = [this]
        {
            const auto slot = fq::studioEqSlot (studio.project(), channel());
            if (slot < 0)
                return;
            studio.checkpoint();
            auto& e = studio.project().mixer[static_cast<size_t> (channel())].effects[static_cast<size_t> (slot)];
            e.bypassed = ! e.bypassed;
            studio.changed();
        };
        lowCutButton.setTooltip ("Sets the Studio EQ's low cut to the starting point for this channel's role (adds the EQ if needed)");
        lowCutButton.onClick = [this]
        {
            const auto c = channel();
            const auto& a = fq::advice (model::roles::channelRole (studio.project(), c).role);
            if (a.lowCutHz <= 0.0)
                return;
            studio.checkpoint();
            if (! fq::setLowCut (studio.project(), c, static_cast<float> (a.lowCutHz)))
                studio.setMessage ("This channel's effect slots are full: free one to add a Studio EQ");
            else
                studio.setMessage ("Low cut at " + hzText (a.lowCutHz) + ". Listen: raise it until the part thins, then back off a little");
            studio.changed();
        };
        clashButton.setTooltip ("Listens to 30 seconds from the playhead and finds the parts that are loud in the same octave as this one at the same time");
        clashButton.onClick = [this]
        {
            if (job != nullptr)
                job->cancel = true;
            else
                findClashes();
        };
        dipButton.setTooltip ("Puts the top clash's advice into the Studio EQ of the part that gives way: a 3 dB dip, about an octave wide");
        dipButton.onClick = [this] { applyClashDip(); };
        presetsButton.setTooltip ("Browse Studio EQ presets: rest on one to hear it, click to use it, or save your own");
        presetsButton.onClick = [this]
        {
            if (const auto* e = studioEq())
                EffectPresetView::open (studio, e->id, presetsButton);
        };
        scopeToggleButton.setClickingTogglesState (true);
        scopeToggleButton.setTooltip ("Show or hide the pitch-locked Single-Cycle Scope (read-only off-audio-thread analysis)");
        scopeToggleButton.onClick = [this] { setScopeVisible (scopeToggleButton.getToggleState()); };

        scopeAvgButton.setClickingTogglesState (true);
        scopeAvgButton.setTooltip ("Average up to 4 consecutive cycles to smooth noise while inspecting waveform shape");
        scopeAvgButton.onClick = [this] { setScopeAveraging (scopeAvgButton.getToggleState()); };

        scopeCompareButton.setClickingTogglesState (true);
        scopeCompareButton.setToggleState (scopeCompareBeforeAfter, juce::dontSendNotification);
        scopeCompareButton.setTooltip ("Overlay the pre-FX (Before) waveform behind the post-FX (After) waveform");
        scopeCompareButton.onClick = [this] { setScopeCompareBeforeAfter (scopeCompareButton.getToggleState()); };

        for (auto* b : { &addButton, &bypassButton, &lowCutButton, &clashButton, &dipButton, &presetsButton,
                         &scopeToggleButton, &scopeAvgButton, &scopeCompareButton })
            addAndMakeVisible (b);
        studio.addListener (this);
    }

    FrequencyView::~FrequencyView()
    {
        studio.removeListener (this);
        if (job != nullptr)
            job->cancel = true;   // the worker owns its own copy of the job
        if (studio.player().spectrumChannelInUse() == spectrumFor)
            studio.player().setSpectrumChannel (-1);
    }

    int FrequencyView::channel() const
    {
        const auto c = currentChannel ? currentChannel() : -1;
        return c >= 0 && c < static_cast<int> (studio.project().mixer.size()) ? c : -1;
    }

    const model::Effect* FrequencyView::studioEq() const
    {
        const auto c = channel();
        const auto slot = fq::studioEqSlot (studio.project(), c);
        return slot < 0 ? nullptr : &studio.project().mixer[static_cast<size_t> (c)].effects[static_cast<size_t> (slot)];
    }

    eq::Settings FrequencyView::settings() const
    {
        const auto& specs = eq::specs();
        std::vector<float> values;
        values.reserve (specs.size());
        const auto* e = studioEq();
        for (const auto& s : specs)
        {
            auto v = s.defaultValue;
            if (e != nullptr)
                if (const auto it = e->params.find (s.id); it != e->params.end())
                    v = it->second;
            values.push_back (v);
        }
        return eq::Settings::fromValues (values);
    }

    void FrequencyView::setParam (int index, float value)
    {
        const auto c = channel();
        const auto slot = fq::studioEqSlot (studio.project(), c);
        if (slot < 0 || index < 0)
            return;
        const auto& spec = eq::specs()[static_cast<size_t> (index)];
        studio.project().mixer[static_cast<size_t> (c)].effects[static_cast<size_t> (slot)].params[spec.id] = juce::jlimit (spec.min, spec.max, value);
    }

    // ---------------------------------------------------------------------------------
    juce::Rectangle<float> FrequencyView::scopeArea() const
    {
        if (! scopeVisible)
            return {};
        auto r = getLocalBounds().withTrimmedRight (sideWidth).reduced (space::lg, space::md).toFloat();
        const float h = std::clamp (r.getHeight() * 0.42f, 128.0f, 204.0f);
        return r.removeFromBottom (h);
    }

    juce::Rectangle<float> FrequencyView::plotArea() const
    {
        auto r = getLocalBounds().withTrimmedRight (sideWidth).reduced (space::lg, space::md).toFloat();
        if (scopeVisible)
            r.removeFromBottom (scopeArea().getHeight() + static_cast<float> (space::sm));
        r.removeFromTop (static_cast<float> (zoneRow));
        r.removeFromBottom (static_cast<float> (bandRow + freqRow));
        r.removeFromRight (static_cast<float> (gainGutter));   // the EQ's dB labels
        return r;
    }

    float FrequencyView::xForFrequency (double hz) const
    {
        const auto p = plotArea();
        const auto t = std::log (std::clamp (hz, lowHz, highHz) / lowHz) / std::log (highHz / lowHz);
        return p.getX() + static_cast<float> (t) * p.getWidth();
    }

    double FrequencyView::frequencyForX (float x) const
    {
        const auto p = plotArea();
        const auto t = juce::jlimit (0.0, 1.0, static_cast<double> ((x - p.getX()) / std::max (1.0f, p.getWidth())));
        return lowHz * std::pow (highHz / lowHz, t);
    }

    float FrequencyView::yForGain (float db) const
    {
        const auto p = plotArea();
        return p.getCentreY() - juce::jlimit (-gainRange, gainRange, db) / gainRange * p.getHeight() * 0.5f;
    }

    float FrequencyView::gainForY (float y) const
    {
        const auto p = plotArea();
        return juce::jlimit (-gainRange, gainRange, (p.getCentreY() - y) / std::max (1.0f, p.getHeight() * 0.5f) * gainRange);
    }

    juce::Point<float> FrequencyView::handlePoint (int handle, const eq::Settings& s) const
    {
        if (handle == 0 || handle == 1)
        {
            const auto f = handle == 0 ? s.lowCut : s.highCut;
            return { xForFrequency (f), yForGain (eq::responseDb (s, f)) };
        }
        if (handle == dynamicHandle)
            return { xForFrequency (s.dynFreq), yForGain (s.dynRange) };
        const auto b = static_cast<size_t> (bandOfHandle (handle));
        return { xForFrequency (s.freq[b]), yForGain (s.gain[b]) };
    }

    int FrequencyView::handleAt (juce::Point<float> pos) const
    {
        if (studioEq() == nullptr)
            return -1;
        const auto s = settings();
        int best = -1;
        float bestDist = handleRadius + 5.0f;
        for (int h = 0; h < handleCount; ++h)
        {
            const auto d = handlePoint (h, s).getDistanceFrom (pos);
            if (d < bestDist)
            {
                best = h;
                bestDist = d;
            }
        }
        return best;
    }

    juce::String FrequencyView::handleName (int handle) const
    {
        if (handle == 0) return "Low cut";
        if (handle == 1) return "High cut";
        if (handle == dynamicHandle) return "Dynamic band";
        const auto b = bandOfHandle (handle);
        if (b == 0) return "Low shelf";
        if (b == eq::bandCount - 1) return "High shelf";
        return "Band " + juce::String (b + 1);
    }

    // ---------------------------------------------------------------------------------
    void FrequencyView::resized()
    {
        auto side = getLocalBounds().removeFromRight (sideWidth).reduced (space::md);
        auto topRight = side.removeFromTop (24);
        scopeToggleButton.setBounds (topRight.removeFromRight (64));
        side.removeFromTop (22);
        auto rowA = side.removeFromTop (size::controlHeight);
        addButton.setBounds (rowA);
        bypassButton.setBounds (rowA.removeFromLeft (84));
        rowA.removeFromLeft (space::sm);
        presetsButton.setBounds (rowA.removeFromLeft (84));
        side.removeFromTop (6 + 18 + 10 + 16 + 44);
        lowCutButton.setBounds (side.removeFromTop (size::controlHeight));
        side.removeFromTop (10);
        clashButton.setBounds (side.removeFromTop (24).removeFromRight (104));
        dipButton.setBounds (side.removeFromBottom (size::controlHeight));

        if (scopeVisible)
        {
            auto hdr = scopeArea().toNearestInt().reduced (8, 5).removeFromTop (22);
            scopeCompareButton.setBounds (hdr.removeFromRight (104));
            hdr.removeFromRight (6);
            scopeAvgButton.setBounds (hdr.removeFromRight (66));
        }
        refreshButtons();
    }

    void FrequencyView::refreshButtons()
    {
        const auto c = channel();
        const auto* e = studioEq();
        const auto onChannel = c > 0;
        scopeToggleButton.setVisible (c >= 0);
        scopeToggleButton.setToggleState (scopeVisible, juce::dontSendNotification);
        scopeAvgButton.setVisible (scopeVisible && c >= 0);
        scopeAvgButton.setToggleState (scopeAveraging, juce::dontSendNotification);
        scopeCompareButton.setVisible (scopeVisible && c >= 0);
        scopeCompareButton.setToggleState (scopeCompareBeforeAfter, juce::dontSendNotification);
        addButton.setVisible (onChannel && e == nullptr);
        bypassButton.setVisible (onChannel && e != nullptr);
        presetsButton.setVisible (onChannel && e != nullptr);
        if (e != nullptr)
        {
            bypassButton.setButtonText (e->bypassed ? "EQ off" : "EQ on");
            bypassButton.setToggleState (! e->bypassed, juce::dontSendNotification);
        }
        const auto role = onChannel ? model::roles::channelRole (studio.project(), c).role : model::roles::Role::none;
        const auto& a = fq::advice (role);
        lowCutButton.setVisible (onChannel);
        lowCutButton.setEnabled (a.lowCutHz > 0.0);
        lowCutButton.setButtonText (a.lowCutHz > 0.0 ? "Use low cut (" + hzText (a.lowCutHz) + ")"
                                                     : juce::String (role == model::roles::Role::none ? "Set a role for advice" : "Keeps its lows"));
        clashButton.setVisible (onChannel);
        clashButton.setButtonText (job != nullptr ? "Stop" : "Find clashes");
        dipButton.setVisible (onChannel);
        dipButton.setEnabled (job == nullptr && clashesFor == c && ! clashes.empty());
    }

    void FrequencyView::projectChanged()
    {
        if (clashesFor >= 0 && ! clashes.empty())
            clashesStale = true;
        refreshButtons();
        repaint();
    }

    void FrequencyView::selectionChanged()
    {
        selected = -1;
        updateSpectrumSource();
        refreshButtons();
        repaint();
    }

    void FrequencyView::visibilityChanged()
    {
        updateSpectrumSource();
        if (isShowing())
            startTimerHz (30);
        else if (job == nullptr)
            stopTimer();
    }

    void FrequencyView::updateSpectrumSource()
    {
        auto& player = studio.player();
        const auto want = isShowing() ? channel() : -1;
        if (want != spectrumFor)
        {
            if (want >= 0 || player.spectrumChannelInUse() == spectrumFor)
                player.setSpectrumChannel (want);
            if (want >= 0)
            {
                spectrumDb.clear();   // the old channel's picture does not belong to the new one
                spectrumLive = false;
            }
            spectrumFor = want;
        }
        // Another view on the same channel (Mr Solid EQ) lets go of the shared tap when it closes.
        else if (want >= 0 && player.spectrumChannelInUse() < 0)
            player.setSpectrumChannel (want);
    }

    void FrequencyView::takeSpectrum (const std::vector<float>& mono, double rate)
    {
        const auto points = dsp::spectrum::logLevels (dsp::spectrum::binLevels (mono), rate, plotPoints, lowHz, highHz);
        spectrumRate = rate;
        if (spectrumDb.size() != points.size())
        {
            spectrumDb = points;
            return;
        }
        // Rises at once, falls about 36 dB a second, so the picture is steady enough to read.
        for (size_t i = 0; i < points.size(); ++i)
            spectrumDb[i] = std::max (points[i], spectrumDb[i] - 1.2f);
    }

    void FrequencyView::holdSpectrum (const std::vector<float>& mono, double rate)
    {
        spectrumDb.clear();
        takeSpectrum (mono, rate);
        spectrumFor = channel();
        spectrumLive = false;
        repaint();
    }

    void FrequencyView::setScopeVisible (bool visible)
    {
        if (scopeVisible == visible)
            return;
        scopeVisible = visible;
        scopeToggleButton.setToggleState (scopeVisible, juce::dontSendNotification);
        resized();
        repaint();
    }

    void FrequencyView::setScopeAveraging (bool on)
    {
        scopeAveraging = on;
        scopeAvgButton.setToggleState (scopeAveraging, juce::dontSendNotification);
        refreshScopeFromHeld();
        repaint();
    }

    void FrequencyView::setScopeCompareBeforeAfter (bool on)
    {
        scopeCompareBeforeAfter = on;
        scopeCompareButton.setToggleState (scopeCompareBeforeAfter, juce::dontSendNotification);
        repaint();
    }

    void FrequencyView::refreshScopeFromHeld()
    {
        if (heldPostMono.empty())
            return;
        dsp::scope::Options opt;
        opt.averageCycles = scopeAveraging;
        scopePair = dsp::scope::analyzePair (heldPreMono.empty() ? nullptr : heldPreMono.data(),
                                             static_cast<int> (heldPreMono.size()),
                                             heldPostMono.data(),
                                             static_cast<int> (heldPostMono.size()),
                                             heldScopeRate, opt);
    }

    void FrequencyView::holdScope (const std::vector<float>& preMono, const std::vector<float>& postMono, double sampleRate)
    {
        heldPreMono = preMono;
        heldPostMono = postMono;
        heldScopeRate = sampleRate > 0.0 ? sampleRate : 48000.0;
        spectrumFor = channel();
        spectrumLive = false;
        refreshScopeFromHeld();
        repaint();
    }

    void FrequencyView::timerCallback()
    {
        if (job != nullptr)
        {
            if (! job->done.load())
                clashStatus = "Listening... " + juce::String (juce::roundToInt (job->progress.load() * 100.0f)) + "%";
            else
            {
                auto finished = job;
                job.reset();
                if (finished->error.isNotEmpty())
                {
                    clashStatus = finished->error;
                    clashes.clear();
                }
                else
                {
                    clashes = finished->found;
                    clashStatus = clashes.empty() ? "No clashes worth fixing in these 30 seconds." : juce::String();
                }
                clashesFor = finished->channel;
                clashesStale = false;
                refreshButtons();
            }
            repaint();
        }
        if (! isShowing())
        {
            updateSpectrumSource();
            if (job == nullptr)
                stopTimer();
            return;
        }
        updateSpectrumSource();
        {
            float live = 0.0f;
            if (const auto* fx = studioEq(); fx != nullptr && studio.isPlaying())
                if (const auto* engineFx = studio.player().builtInEffect (fx->id))
                    live = engineFx->gainReductionDb();
            if (std::abs (live - liveDynamicDb) > 0.05f)
            {
                liveDynamicDb = live;
                repaint (plotArea().expanded (2.0f).toNearestInt());
            }
        }
        if (studio.isPlaying() && spectrumFor >= 0)
        {
            const double sr = studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0;
            std::vector<float> mono (static_cast<size_t> (dsp::spectrum::fftSize));
            const auto n = studio.player().readSpectrum (mono.data(), static_cast<int> (mono.size()));
            if (n >= 1024)
            {
                mono.resize (static_cast<size_t> (n));
                takeSpectrum (mono, sr);
                spectrumLive = true;
                repaint (plotArea().expanded (2.0f).toNearestInt());
            }
            if (scopeVisible)
            {
                std::vector<float> postScope (static_cast<size_t> (engine::ProjectPlayer::spectrumCapacity));
                const int nPost = studio.player().readSpectrum (postScope.data(), static_cast<int> (postScope.size()));
                std::vector<float> preScope (static_cast<size_t> (engine::ProjectPlayer::spectrumCapacity));
                const int nPre = scopeCompareBeforeAfter
                               ? studio.player().readPreSpectrum (preScope.data(), static_cast<int> (preScope.size()))
                               : 0;
                dsp::scope::Options opt;
                opt.averageCycles = scopeAveraging;
                scopePair = dsp::scope::analyzePair (nPre >= 64 ? preScope.data() : nullptr, nPre,
                                                     nPost >= 64 ? postScope.data() : nullptr, nPost,
                                                     sr, opt);
                repaint (scopeArea().expanded (2.0f).toNearestInt());
            }
        }
        else if (spectrumLive)
        {
            spectrumLive = false;   // keep the last picture, say it is held
            repaint();
        }
    }

    // ---------------------------------------------------------------------------------
    void FrequencyView::findClashes()
    {
        const auto c = channel();
        if (job != nullptr || c <= 0)
            return;
        studio.player().capturePluginStates (studio.project());
        job = std::make_shared<Job>();
        job->song = studio.project();
        job->channel = c;
        job->fromBeat = studio.playhead();
        clashStatus = "Listening...";
        auto work = job;
        juce::Thread::launch ([work]
        {
            const auto result = frequency::findClashes (work->song, work->channel, work->fromBeat, work->found, &work->cancel,
                                                        [work] (float p) { work->progress = p; });
            if (result.failed())
                work->error = juce::String::fromUTF8 (result.message().c_str()).substring (0, 1).toUpperCase()
                            + juce::String::fromUTF8 (result.message().c_str()).substring (1) + ".";
            work->done = true;
        });
        startTimerHz (30);
        refreshButtons();
        repaint();
    }

    void FrequencyView::waitForClashes()
    {
        while (job != nullptr)
        {
            if (job->done.load())
                timerCallback();
            else
                juce::Thread::sleep (20);
        }
    }

    void FrequencyView::showClashes (int forChannel, std::vector<fq::Clash> list)
    {
        clashes = std::move (list);
        clashesFor = forChannel;
        clashesStale = false;
        clashStatus.clear();
        refreshButtons();
        repaint();
    }

    void FrequencyView::applyClashDip()
    {
        const auto c = channel();
        if (clashesFor != c || clashes.empty())
            return;
        const auto& top = clashes.front();
        const auto& song = studio.project();
        const auto way = fq::givesWay (model::roles::channelRole (song, top.a).role, model::roles::channelRole (song, top.b).role);
        const auto target = way == 1 ? top.b : top.a;   // equal weight: the part being worked on gives way
        const auto centre = std::sqrt (top.band.lowHz * top.band.highHz);
        studio.checkpoint();
        const auto band = fq::applyDip (studio.project(), target, centre);
        studio.changed();
        if (band < 0)
            studio.setMessage ("Could not add a Studio EQ: that channel's effect slots are full");
        else
            studio.setMessage ("Dipped " + juce::String::fromUTF8 (song.mixer[static_cast<size_t> (target)].name.c_str()) + " by 3 dB at "
                               + hzText (centre) + " with band " + juce::String (band) + " (Ctrl+Z undoes it)");
    }

    // ---------------------------------------------------------------------------------
    void FrequencyView::mouseDown (const juce::MouseEvent& e)
    {
        dragging = handleAt (e.position);
        moved = false;
        selected = dragging;
        repaint();
    }

    void FrequencyView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging < 0 || e.getDistanceFromDragStart() < 2)
            return;
        if (! moved)
        {
            studio.checkpoint();   // the whole drag is one undo step
            moved = true;
        }
        const auto f = static_cast<float> (frequencyForX (e.position.x));
        if (dragging == 0)
            setParam (eq::lowCutIndex, f);
        else if (dragging == 1)
            setParam (eq::highCutIndex, f);
        else if (dragging == dynamicHandle)
        {
            setParam (eq::dynFreqIndex, f);
            setParam (eq::dynRangeIndex, e.mods.isShiftDown() ? 0.0f : gainForY (e.position.y));
        }
        else
        {
            const auto b = bandOfHandle (dragging);
            setParam (eq::freqIndex (b), juce::jlimit (eq::minFreq (b), eq::maxFreq (b), f));
            setParam (eq::gainIndex (b), e.mods.isShiftDown() ? 0.0f : gainForY (e.position.y));
        }
        studio.changed();
    }

    void FrequencyView::mouseUp (const juce::MouseEvent&)
    {
        dragging = -1;
    }

    void FrequencyView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto h = handleAt (e.position);
        if (h < 0)
            return;
        studio.checkpoint();
        if (h == 0)
            setParam (eq::lowCutIndex, eq::cutOffLowHz);
        else if (h == 1)
            setParam (eq::highCutIndex, eq::cutOffHighHz);
        else if (h == dynamicHandle)
            setParam (eq::dynRangeIndex, 0.0f);
        else
            setParam (eq::gainIndex (bandOfHandle (h)), 0.0f);
        studio.changed();
    }

    void FrequencyView::mouseMove (const juce::MouseEvent& e)
    {
        const auto h = handleAt (e.position);
        if (h != hover)
        {
            hover = h;
            setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void FrequencyView::mouseExit (const juce::MouseEvent&)
    {
        if (hover >= 0)
        {
            hover = -1;
            repaint();
        }
    }

    void FrequencyView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        auto h = handleAt (e.position);
        if (h < 0)
            h = selected;
        const bool dynamic = h == dynamicHandle;
        if (h < 2 || (! dynamic && eq::qIndex (bandOfHandle (h)) < 0) || wheel.deltaY == 0.0f)
        {
            Component::mouseWheelMove (e, wheel);
            return;
        }
        // One undo step per burst of wheel movement.
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastWheel > 600.0)
            studio.checkpoint();
        lastWheel = now;
        if (dynamic)
        {
            // Wheel: width. Ctrl (Cmd) + wheel: threshold, 1 dB a notch.
            const auto st = settings();
            if (e.mods.isCommandDown())
                setParam (eq::dynThresholdIndex, st.dynThreshold + (wheel.deltaY > 0.0f ? 1.0f : -1.0f));
            else
                setParam (eq::dynQIndex, st.dynQ * std::pow (1.15f, wheel.deltaY > 0.0f ? 1.0f : -1.0f));
            selected = h;
            studio.changed();
            return;
        }
        const auto b = bandOfHandle (h);
        const auto q = settings().q[static_cast<size_t> (b)];
        setParam (eq::qIndex (b), q * std::pow (1.15f, wheel.deltaY > 0.0f ? 1.0f : -1.0f));
        selected = h;
        studio.changed();
    }

    juce::String FrequencyView::getTooltip()
    {
        const auto pos = getMouseXYRelative().toFloat();
        if (const auto h = handleAt (pos); h >= 0)
        {
            const auto s = settings();
            if (h < 2)
            {
                const auto f = h == 0 ? s.lowCut : s.highCut;
                const auto on = h == 0 ? s.lowCutOn() : s.highCutOn();
                return handleName (h) + ": " + (on ? hzText (f) + (s.steep ? ", 24 dB per octave" : ", 12 dB per octave") : juce::String ("off"))
                     + ". Drag left or right; double-click turns it off.";
            }
            if (h == dynamicHandle)
                return "Dynamic band: " + hzText (s.dynFreq) + ", Q " + juce::String (s.dynQ, 1)
                     + (s.dynamicOn() ? ", moves up to " + dbText (s.dynRange) + " when this range passes " + juce::String (juce::roundToInt (s.dynThreshold)) + " dB"
                                      : juce::String (", off (drag up or down to give it a range)"))
                     + ". Drag to move, wheel for width, Ctrl+wheel for the threshold, double-click turns it off.";
            const auto b = static_cast<size_t> (bandOfHandle (h));
            return handleName (h) + ": " + hzText (s.freq[b]) + ", " + dbText (s.gain[b])
                 + (eq::isShelf (bandOfHandle (h)) ? juce::String() : ", Q " + juce::String (s.q[b], 1))
                 + ". Drag to move (Shift keeps 0 dB), wheel for width, double-click resets the gain.";
        }
        const auto plot = plotArea();
        if (plot.contains (pos))
        {
            const auto f = frequencyForX (pos.x);
            for (const auto& band : model::mastering::bands())
                if (f >= band.lowHz && f < band.highHz)
                    return hzText (f) + ": " + juce::String (band.name) + " (" + hzText (band.lowHz) + " to " + hzText (band.highHz) + ")";
            return hzText (f);
        }
        return {};
    }

    // ---------------------------------------------------------------------------------
    void FrequencyView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto area = getLocalBounds().withTrimmedRight (sideWidth).reduced (space::lg, space::md).toFloat();
        paintPlot (g, area);
        if (scopeVisible)
            paintScope (g, scopeArea());
        g.setColour (colour::hairline);
        g.fillRect (getWidth() - sideWidth, 0, 1, getHeight());
        paintSide (g, getLocalBounds().removeFromRight (sideWidth).reduced (space::md));
    }

    void FrequencyView::paintScope (juce::Graphics& g, juce::Rectangle<float> box)
    {
        if (box.getWidth() < 100.0f || box.getHeight() < 64.0f)
            return;

        const auto radius = currentLook().radiusSmall;
        drawCard (g, box, colour::line, radius);

        auto header = box.reduced (8.0f, 5.0f).removeFromTop (22.0f);
        auto waveRect = box.reduced (10.0f, 8.0f);
        waveRect.removeFromTop (24.0f);
        waveRect.removeFromBottom (14.0f);

        // Header title & pitch-lock status badge
        g.setFont (font (type::caption, Weight::semibold));
        g.setColour (colour::textFaint);
        g.drawText ("SINGLE-CYCLE SCOPE", header.removeFromLeft (134.0f).toNearestInt(), juce::Justification::centredLeft, false);

        const auto& after = scopePair.after;
        juce::String badgeText;
        juce::Colour badgeColour = colour::textDim;
        if (after.state == dsp::scope::LockState::locked)
        {
            badgeText = juce::String (dsp::scope::formatPitchLabel (after.frequencyHz)) + "  |  Locked";
            if (after.averagedCycles > 1)
                badgeText += "  (" + juce::String (after.averagedCycles) + "x avg)";
            badgeColour = colour::success;
        }
        else if (after.state == dsp::scope::LockState::unlocked)
        {
            badgeText = "Unlocked (noise / polyphonic)";
            badgeColour = colour::warning;
        }
        else
        {
            badgeText = "Silent";
            badgeColour = colour::textDim;
        }

        auto badgeArea = header.withTrimmedRight (184.0f);
        g.setFont (monoFont (type::caption));
        g.setColour (badgeColour);
        g.drawText (badgeText, badgeArea.toNearestInt(), juce::Justification::centredLeft, true);

        // Grid: center zero line, +-0.5 guidelines, quarter-cycle phase markers
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (waveRect, 3.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (waveRect, 3.0f, 1.0f);

        const float midY = waveRect.getCentreY();
        const float halfH = waveRect.getHeight() * 0.44f;
        g.setColour (colour::line);
        g.fillRect (juce::Rectangle<float> (waveRect.getX() + 1.0f, midY, waveRect.getWidth() - 2.0f, 1.0f));
        g.setColour (colour::hairline);
        g.fillRect (juce::Rectangle<float> (waveRect.getX() + 1.0f, midY - halfH * 0.5f, waveRect.getWidth() - 2.0f, 1.0f));
        g.fillRect (juce::Rectangle<float> (waveRect.getX() + 1.0f, midY + halfH * 0.5f, waveRect.getWidth() - 2.0f, 1.0f));

        static constexpr std::array<const char*, 5> phaseLabels { "0", "90", "180", "270", "360 deg" };
        g.setFont (monoFont (9.0f));
        for (int q = 0; q <= 4; ++q)
        {
            const float x = waveRect.getX() + (static_cast<float> (q) * 0.25f) * waveRect.getWidth();
            if (q > 0 && q < 4)
            {
                g.setColour (colour::hairline);
                g.fillRect (juce::Rectangle<float> (x, waveRect.getY() + 1.0f, 1.0f, waveRect.getHeight() - 2.0f));
            }
            g.setColour (colour::textFaint);
            const auto just = q == 0 ? juce::Justification::centredLeft
                            : q == 4 ? juce::Justification::centredRight
                                     : juce::Justification::centred;
            const float lx = q == 0 ? x : (q == 4 ? x - 48.0f : x - 20.0f);
            g.drawText (phaseLabels[static_cast<size_t> (q)],
                        juce::Rectangle<float> (lx, waveRect.getBottom() + 1.0f, q == 4 ? 48.0f : 40.0f, 12.0f).toNearestInt(),
                        just, false);
        }

        // Compute clean shared display scale (at least 0.25 so quiet signals stay readable without blowing up noise).
        float scalePeak = std::max (0.25f, after.peak);
        if (scopeCompareBeforeAfter && scopePair.hasBefore)
            scalePeak = std::max (scalePeak, scopePair.before.peak);
        scalePeak = std::min (scalePeak * 1.1f, 4.0f);

        auto drawWave = [&] (const std::vector<float>& pts, juce::Colour col, float strokeWidth, bool dashed)
        {
            if (pts.size() < 2)
                return;
            juce::Path path;
            for (size_t i = 0; i < pts.size(); ++i)
            {
                const float x = waveRect.getX() + (static_cast<float> (i) / static_cast<float> (pts.size() - 1)) * waveRect.getWidth();
                const float norm = juce::jlimit (-1.05f, 1.05f, pts[i] / scalePeak);
                const float y = midY - norm * halfH;
                if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            g.setColour (col);
            if (dashed)
            {
                juce::Path dashedPath;
                const float dashLengths[2] { 5.0f, 3.0f };
                juce::PathStrokeType (strokeWidth).createDashedStroke (dashedPath, path, dashLengths, 2);
                g.fillPath (dashedPath);
            }
            else
            {
                g.strokePath (path, juce::PathStrokeType (strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        };

        if (scopeCompareBeforeAfter && scopePair.hasBefore && scopePair.before.state != dsp::scope::LockState::silent)
            drawWave (scopePair.before.cycle, colour::textDim.withAlpha (0.85f), 1.4f, true);

        if (after.state != dsp::scope::LockState::silent)
        {
            const auto primaryCol = after.state == dsp::scope::LockState::locked ? colour::accent : colour::warning;
            drawWave (after.cycle, primaryCol, 2.0f, false);
        }

        // Top-left legend inside wave box
        auto leg = waveRect.reduced (6.0f, 3.0f).removeFromTop (14.0f);
        g.setFont (font (type::caption));
        if (scopeCompareBeforeAfter && scopePair.hasBefore)
        {
            g.setColour (colour::textDim);
            g.drawText ("-- Before (pre-FX)", leg.removeFromLeft (112.0f).toNearestInt(), juce::Justification::centredLeft, false);
        }
        g.setColour (after.state == dsp::scope::LockState::unlocked ? colour::warning : colour::accent);
        g.drawText (after.state == dsp::scope::LockState::unlocked ? "Raw window (unlocked)" : "After (post-FX)",
                    leg.removeFromLeft (140.0f).toNearestInt(), juce::Justification::centredLeft, false);
    }

    void FrequencyView::paintPlot (juce::Graphics& g, juce::Rectangle<float> area)
    {
        const auto& song = studio.project();
        const auto c = channel();
        const auto plot = plotArea();
        const auto radius = currentLook().radiusSmall;
        drawCard (g, plot, colour::line, radius);
        if (plot.getWidth() < 80.0f || plot.getHeight() < 40.0f)
            return;

        // Where the role lives, as shaded spans with their names in the row above.
        const auto role = c > 0 ? model::roles::channelRole (song, c).role : model::roles::Role::none;
        const auto& advice = fq::advice (role);
        auto zoneLabels = juce::Rectangle<float> (plot.getX(), area.getY(), plot.getWidth(), static_cast<float> (zoneRow));
        auto span = [&] (const fq::Range& r, juce::Colour fill, juce::Colour text, const juce::String& name)
        {
            if (r.empty())
                return;
            const auto x0 = xForFrequency (r.lowHz), x1 = xForFrequency (r.highHz);
            g.setColour (fill);
            g.fillRect (juce::Rectangle<float> (x0, plot.getY() + 1.0f, x1 - x0, plot.getHeight() - 2.0f));
            g.setColour (text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (name, juce::Rectangle<float> (x0, zoneLabels.getY(), x1 - x0, zoneLabels.getHeight()).toNearestInt(),
                        juce::Justification::centred, true);
        };
        if (role != model::roles::Role::none)
        {
            span (advice.home, colour::text.withAlpha (0.04f), colour::textFaint, "HOME");
            span (advice.character, colour::accentSoft, colour::accent, "CHARACTER");
            if (advice.lowCutHz > 0.0)
            {
                const auto x = xForFrequency (advice.lowCutHz);
                const float dashes[] { 3.0f, 3.0f };
                g.setColour (colour::textFaint);
                g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, 1.0f);
            }
        }

        // Grid: octaves-ish verticals, 6 dB horizontals, labels outside the plot.
        g.setFont (monoFont (type::caption));
        for (const double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const auto x = xForFrequency (f);
            g.setColour (colour::hairline);
            g.fillRect (juce::Rectangle<float> (x, plot.getY() + 1.0f, 1.0f, plot.getHeight() - 2.0f));
            g.setColour (colour::textFaint);
            g.drawText (f >= 1000.0 ? juce::String (juce::roundToInt (f / 1000.0)) + "k" : juce::String (juce::roundToInt (f)),
                        juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 1.0f, 40.0f, static_cast<float> (freqRow)).toNearestInt(),
                        juce::Justification::centred);
        }
        for (const float db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
        {
            const auto y = yForGain (db);
            g.setColour (db == 0.0f ? colour::line : colour::hairline);
            g.fillRect (juce::Rectangle<float> (plot.getX() + 1.0f, y, plot.getWidth() - 2.0f, 1.0f));
            g.setColour (colour::textFaint);
            g.drawText ((db > 0.0f ? "+" : "") + juce::String (juce::roundToInt (db)),
                        juce::Rectangle<float> (plot.getRight() + 2.0f, y - 6.0f, static_cast<float> (gainGutter) - 2.0f, 12.0f).toNearestInt(), juce::Justification::centredRight);
        }

        // The live (or held) spectrum, on its own -90 .. 0 dBFS scale.
        if (spectrumDb.size() == static_cast<size_t> (plotPoints) && spectrumFor == c)
        {
            juce::Path fill, stroke;
            fill.startNewSubPath (plot.getX(), plot.getBottom());
            for (int i = 0; i < plotPoints; ++i)
            {
                const auto x = xForFrequency (dsp::spectrum::pointFrequency (i, plotPoints, lowHz, highHz));
                const auto t = juce::jlimit (0.0f, 1.0f, (spectrumDb[static_cast<size_t> (i)] - floorDb) / -floorDb);
                const auto y = plot.getBottom() - t * plot.getHeight();
                fill.lineTo (x, y);
                if (i == 0) stroke.startNewSubPath (x, y); else stroke.lineTo (x, y);
            }
            fill.lineTo (plot.getRight(), plot.getBottom());
            fill.closeSubPath();
            g.setColour (colour::meterLow.withAlpha (0.16f));
            g.fillPath (fill);
            g.setColour (colour::meterLow.withAlpha (spectrumLive ? 0.9f : 0.55f));
            g.strokePath (stroke, juce::PathStrokeType (1.2f));
        }

        // Clashes found for this channel: a warning bar under each shared band.
        if (clashesFor == c)
            for (const auto& clash : clashes)
            {
                const auto x0 = xForFrequency (clash.band.lowHz), x1 = xForFrequency (clash.band.highHz);
                g.setColour (colour::warning.withAlpha (clashesStale ? 0.4f : 0.85f));
                g.fillRoundedRectangle (juce::Rectangle<float> (x0 + 1.0f, plot.getBottom() - 5.0f, x1 - x0 - 2.0f, 3.0f), 1.5f);
            }

        // The Studio EQ: the curve, a soft fill to 0 dB, and its handles.
        const auto* fx = studioEq();
        if (fx != nullptr)
        {
            const auto s = settings();
            juce::Path curve, area0;
            const auto zero = yForGain (0.0f);
            area0.startNewSubPath (plot.getX(), zero);
            for (float x = plot.getX(); x <= plot.getRight(); x += 2.0f)
            {
                const auto y = juce::jlimit (plot.getY() + 1.0f, plot.getBottom() - 1.0f, yForGain (eq::responseDb (s, frequencyForX (x), 48000.0, liveDynamicDb)));
                if (x == plot.getX()) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
                area0.lineTo (x, y);
            }
            area0.lineTo (plot.getRight(), zero);
            area0.closeSubPath();
            const auto curveColour = fx->bypassed ? colour::textFaint : colour::accent;
            g.setColour (curveColour.withAlpha (0.10f));
            g.fillPath (area0);
            g.setColour (curveColour);
            g.strokePath (curve, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            for (int h = 0; h < handleCount; ++h)
            {
                const auto at = handlePoint (h, s);
                const auto box = juce::Rectangle<float> (handleRadius * 2.0f, handleRadius * 2.0f).withCentre (at);
                if (h == dynamicHandle)
                {
                    // A diamond at the most it may move; a dashed stem from 0 dB, and a dot where it is now.
                    const auto on = s.dynamicOn();
                    const auto col = on ? colour::text : colour::textFaint;
                    if (on)
                    {
                        const float dashes[] { 3.0f, 3.0f };
                        g.setColour (col.withAlpha (0.6f));
                        g.drawDashedLine ({ at.x, zero, at.x, at.y }, dashes, 2, 1.0f);
                        if (std::abs (liveDynamicDb) > 0.05f)
                        {
                            g.setColour (colour::accent);
                            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ at.x, yForGain (liveDynamicDb) }));
                        }
                    }
                    juce::Path diamond;
                    diamond.addQuadrilateral (at.x, box.getY(), box.getRight(), at.y, at.x, box.getBottom(), box.getX(), at.y);
                    g.setColour (colour::panel);
                    g.fillPath (diamond);
                    g.setColour (col);
                    g.strokePath (diamond, juce::PathStrokeType (1.5f));
                }
                else if (h < 2)
                {
                    const auto on = h == 0 ? s.lowCutOn() : s.highCutOn();
                    g.setColour (colour::panel);
                    g.fillRoundedRectangle (box.reduced (1.5f), 3.0f);
                    g.setColour (on ? colour::text : colour::textFaint);
                    g.drawRoundedRectangle (box.reduced (1.5f), 3.0f, 1.5f);
                }
                else
                {
                    const auto b = bandOfHandle (h);
                    const auto active = std::abs (s.gain[static_cast<size_t> (b)]) > 0.01f;
                    g.setColour (active ? bandColour (b) : colour::panel);
                    g.fillEllipse (box.reduced (1.0f));
                    g.setColour (bandColour (b));
                    g.drawEllipse (box.reduced (1.0f), 2.0f);
                }
                if (h == selected || h == hover)
                {
                    g.setColour (h == selected ? colour::accent : colour::lineStrong);
                    g.drawEllipse (box.expanded (3.0f), 2.0f);
                }
            }
        }

        // Legend and the plot's state, top left inside the plot.
        auto legend = plot.reduced (space::sm, space::xs).removeFromTop (16.0f);
        g.setFont (font (type::caption));
        auto key = [&] (juce::Colour col, const juce::String& text)
        {
            g.setColour (col);
            g.fillRoundedRectangle (legend.removeFromLeft (10.0f).withSizeKeepingCentre (10.0f, 3.0f), 1.5f);
            legend.removeFromLeft (4.0f);
            g.setColour (colour::textDim);
            const auto w = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (font (type::caption), text)) + 12.0f;
            g.drawText (text, legend.removeFromLeft (w).toNearestInt(), juce::Justification::centredLeft);
        };
        key (colour::meterLow, spectrumLive ? "Live level (after the fader)" : spectrumDb.empty() ? "Live level: play the song" : "Level (held)");
        if (fx != nullptr)
            key (fx->bypassed ? colour::textFaint : colour::accent, fx->bypassed ? "Studio EQ (off)" : "Studio EQ");
        else if (c > 0)
        {
            g.setColour (colour::textFaint);
            g.drawText ("No Studio EQ on this channel yet", legend.toNearestInt(), juce::Justification::centredLeft, true);
        }

        // The seven bands, coloured, under the frequency labels.
        auto strip = juce::Rectangle<float> (plot.getX(), plot.getBottom() + static_cast<float> (freqRow) + 2.0f, plot.getWidth(), static_cast<float> (bandRow - 4));
        const auto& bands = model::mastering::bands();
        for (size_t i = 0; i < bands.size(); ++i)
        {
            const auto x0 = xForFrequency (bands[i].lowHz), x1 = xForFrequency (bands[i].highHz);
            const auto cell = juce::Rectangle<float> (x0, strip.getY(), x1 - x0, strip.getHeight()).reduced (1.0f, 0.0f);
            const auto col = bandColour (static_cast<int> (i));
            g.setColour (col.withAlpha (0.22f));
            g.fillRoundedRectangle (cell, 2.0f);
            g.setColour (col);
            g.fillRect (cell.withHeight (2.0f));
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::medium));
            const juce::String name (bands[i].name);
            if (juce::GlyphArrangement::getStringWidthInt (font (type::caption, Weight::medium), name) + 6 < static_cast<int> (cell.getWidth()))
                g.drawText (name, cell.toNearestInt(), juce::Justification::centred);
        }
    }

    void FrequencyView::paintSide (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto& song = studio.project();
        const auto c = channel();
        if (c < 0)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawFittedText ("Select a channel in the mixer to see its frequencies.", r.removeFromTop (40), juce::Justification::topLeft, 2);
            return;
        }
        const auto& m = song.mixer[static_cast<size_t> (c)];
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText (c == 0 ? juce::String ("Master") : juce::String::fromUTF8 (m.name.c_str()), r.removeFromTop (22).withTrimmedRight (70), juce::Justification::centredLeft, true);
        const auto role = c > 0 ? model::roles::channelRole (song, c) : model::roles::ChannelRole {};
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText (c == 0 ? juce::String ("Shape the master in the Master tab")
                           : role.role == model::roles::Role::none ? juce::String ("No role yet (mixer strip menu > Role)")
                                                                   : juce::String (model::roles::info (role.role).name) + (role.guessed ? " (guessed)" : ""),
                    r.removeFromTop (16), juce::Justification::centredLeft, true);
        r.removeFromTop (8);
        if (c == 0)
            return;

        // Row A holds the buttons; the selected handle's values sit beside and under them.
        auto rowA = r.removeFromTop (size::controlHeight);
        r.removeFromTop (6);
        auto values = r.removeFromTop (18);
        const auto* fx = studioEq();
        g.setFont (monoFont (type::caption));
        if (fx != nullptr)
        {
            const auto s = settings();
            rowA.removeFromLeft (84 + space::sm);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (selected >= 0 ? handleName (selected) : juce::String ("Studio EQ"), rowA, juce::Justification::centredLeft, true);
            g.setFont (monoFont (type::caption));
            g.setColour (colour::textDim);
            juce::String text;
            if (selected == 0 || selected == 1)
            {
                const auto on = selected == 0 ? s.lowCutOn() : s.highCutOn();
                text = on ? hzText (selected == 0 ? s.lowCut : s.highCut) + (s.steep ? "  24 dB/oct" : "  12 dB/oct") : juce::String ("off");
            }
            else if (selected == dynamicHandle)
                text = hzText (s.dynFreq) + "  Q " + juce::String (s.dynQ, 1) + "  "
                     + (s.dynamicOn() ? "up to " + dbText (s.dynRange) + " over " + juce::String (juce::roundToInt (s.dynThreshold)) + " dB"
                                      : juce::String ("off"));
            else if (selected >= 2)
            {
                const auto b = static_cast<size_t> (bandOfHandle (selected));
                text = hzText (s.freq[b]) + "  " + dbText (s.gain[b]) + (eq::isShelf (bandOfHandle (selected)) ? juce::String() : "  Q " + juce::String (s.q[b], 1));
            }
            else
            {
                g.setFont (font (type::caption));
                text = "Drag a handle; the wheel sets its width";
            }
            g.drawText (text, values, juce::Justification::centredLeft, true);
        }
        else
        {
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            g.drawText ("The curve and handles appear once it has one.", values, juce::Justification::centredLeft, true);
        }

        r.removeFromTop (10);
        const auto& advice = fq::advice (role.role);
        g.setFont (font (type::caption, Weight::semibold));
        g.setColour (colour::textFaint);
        g.drawText ("STARTING POINT", r.removeFromTop (16), juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        g.setColour (colour::textDim);
        g.drawFittedText (role.role == model::roles::Role::none ? juce::String ("Give the channel a role to see where it usually lives and where it starts to clash.")
                                                                : juce::String (advice.tip),
                          r.removeFromTop (44), juce::Justification::topLeft, 3, 1.0f);
        r.removeFromTop (size::controlHeight + 10);   // the low cut button

        auto header = r.removeFromTop (24);
        g.setFont (font (type::caption, Weight::semibold));
        g.setColour (colour::textFaint);
        g.drawText ("CLASHES", header, juce::Justification::centredLeft);
        r.removeFromTop (4);
        r.removeFromBottom (size::controlHeight + space::xs);   // the dip button

        g.setFont (font (type::caption));
        if (job != nullptr || clashesFor != c || clashes.empty())
        {
            g.setColour (colour::textDim);
            const auto text = job != nullptr ? clashStatus
                            : clashesFor == c && clashStatus.isNotEmpty() ? clashStatus
                            : juce::String ("Move the playhead to a busy part and press Find clashes.");
            g.drawFittedText (text, r.removeFromTop (44), juce::Justification::topLeft, 3, 1.0f);
            return;
        }
        for (const auto& clash : clashes)
        {
            if (r.getHeight() < 16)
                break;
            const auto other = clash.a == c ? clash.b : clash.a;
            auto row = r.removeFromTop (16);
            g.setColour (colour::warning);
            g.fillEllipse (row.removeFromLeft (10).toFloat().withSizeKeepingCentre (6.0f, 6.0f));
            row.removeFromLeft (4);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (juce::String (juce::roundToInt (clash.amount * 100.0f)) + "%", row.removeFromRight (34), juce::Justification::centredRight);
            g.setFont (font (type::caption));
            g.drawText (juce::String::fromUTF8 (song.mixer[static_cast<size_t> (other)].name.c_str()) + "  " + hzText (clash.band.lowHz) + " to " + hzText (clash.band.highHz),
                        row, juce::Justification::centredLeft, true);
        }
        if (r.getHeight() >= 28)
        {
            g.setColour (colour::textDim);
            const auto advice0 = juce::String::fromUTF8 (fq::adviceFor (song, clashes.front()).c_str()) + (clashesStale ? " (Found before your last change.)" : "");
            g.drawFittedText (advice0, r.removeFromTop (std::min (r.getHeight(), 44)), juce::Justification::topLeft, 3, 1.0f);
        }
    }
}
