#include "TempoImportDialog.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <utility>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int dialogWidth = 540;
        constexpr int introHeight = 128;
        constexpr int choiceHeight = 40;
        constexpr int footerHeight = size::controlHeight + 2 * space::lg;

        juce::PropertiesFile* settings = nullptr;
        /** Alive while the main window is: background detections check it before touching the song. */
        std::shared_ptr<int> session;

        struct Pending { model::Id clip; dsp::tempo::Estimate estimate; };
        std::deque<Pending> queue;
        bool dialogOpen = false;

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        juce::String bpmText (double bpm) { return juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.05 ? 0 : 1); }

        /** The first `maxSeconds` of the asset as mono, for detection. */
        std::vector<float> monoMix (const engine::AudioAsset& asset, double maxSeconds)
        {
            const auto frames = std::min (asset.buffer.getNumSamples(), static_cast<int> (maxSeconds * asset.sampleRate));
            const auto channels = asset.buffer.getNumChannels();
            std::vector<float> mono (static_cast<size_t> (std::max (0, frames)), 0.0f);
            if (channels <= 0)
                return mono;
            for (int c = 0; c < channels; ++c)
            {
                const auto* in = asset.buffer.getReadPointer (c);
                for (int i = 0; i < frames; ++i)
                    mono[static_cast<size_t> (i)] += in[i] / static_cast<float> (channels);
            }
            return mono;
        }
    }

    // Settings and the import flow ---------------------------------------------------------------
    void TempoImportDialog::setSettings (juce::PropertiesFile* file)
    {
        settings = file;
        session = file != nullptr ? std::make_shared<int> (0) : nullptr;
        if (file == nullptr)
            queue.clear();
    }

    TempoImportDialog::OnImport TempoImportDialog::onImport()
    {
        const auto value = settings != nullptr ? settings->getValue ("importTempo", "ask") : juce::String ("ask");
        return value == "fit" ? OnImport::fit : value == "nothing" ? OnImport::nothing : OnImport::ask;
    }

    void TempoImportDialog::detectAndOffer (Studio& studio, model::Id clip, std::shared_ptr<const engine::AudioAsset> asset, bool force)
    {
        if (asset == nullptr || (! force && onImport() == OnImport::nothing))
            return;
        if (force)
            studio.setMessage ("Listening for the clip's tempo...");
        std::weak_ptr<int> alive = session;
        juce::Thread::launch ([&studio, clip, asset, force, alive]
        {
            const auto mono = monoMix (*asset, 60.0);
            auto estimate = dsp::tempo::detect (mono.data(), mono.size(), asset->sampleRate);
            juce::MessageManager::callAsync ([&studio, clip, force, alive, estimate = std::move (estimate)]
            {
                if (alive.expired())
                    return;   // the window closed while listening
                const auto* c = studio.project().findClip (clip);
                if (c == nullptr)
                    return;
                if (estimate.bpm <= 0.0)
                {
                    if (force)
                        studio.setMessage ("No steady beat found in this clip (it needs about 4 seconds of rhythm).");
                    return;
                }
                const auto songBpm = studio.project().tempoAt (c->startBeat);
                if (! force && (c->sourceBpm > 0.0 || ! dsp::tempo::differsFromSong (estimate, songBpm)))
                {
                    studio.setMessage ("The clip's tempo (" + bpmText (estimate.bpm) + " BPM) already suits the song.");
                    return;
                }
                if (! force && onImport() == OnImport::fit)
                {
                    (void) studio.applyImportTempo (clip, estimate.bpm, Studio::ImportTempo::fit);
                    return;
                }
                show (studio, clip, estimate);
            });
        });
    }

    void TempoImportDialog::show (Studio& studio, model::Id clip, dsp::tempo::Estimate estimate)
    {
        if (dialogOpen)
        {
            queue.push_back ({ clip, std::move (estimate) });
            return;
        }
        dialogOpen = true;
        juce::DialogWindow::LaunchOptions options;
        auto* dialog = new TempoImportDialog (studio, clip, std::move (estimate));
        dialog->shownInWindow = true;
        options.content.setOwned (dialog);
        options.dialogTitle = "Clip tempo";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    // Dialog -------------------------------------------------------------------------------------------
    TempoImportDialog::TempoImportDialog (Studio& s, model::Id clip, dsp::tempo::Estimate e)
        : studio (s), clipId (clip), estimate (std::move (e)), bpm (estimate.bpm)
    {
        halfButton.setLabel (juce::CharPointer_UTF8 ("\xc3\xb7" "2"));
        halfButton.setTooltip ("Half the tempo: the beat was counted twice as fast");
        halfButton.onClick = [this] { setClipTempo (bpm / 2.0); };
        doubleButton.setLabel (juce::CharPointer_UTF8 ("\xc3\x97" "2"));
        doubleButton.setTooltip ("Double the tempo: the beat was counted half as fast");
        doubleButton.onClick = [this] { setClipTempo (bpm * 2.0); };
        tapButton.setLabel ("Tap");
        tapButton.setTooltip ("Click on each beat of the clip, or press T, to set the tempo yourself");
        tapButton.onClick = [this] { tap(); };
        tapButton.setWantsKeyboardFocus (false);

        fitButton.setTooltip ("Stretches the clip to the song tempo (pitch kept) and keeps it in time when the tempo changes");
        fitButton.onClick = [this] { (void) choose (Studio::ImportTempo::fit); };
        adoptButton.setTooltip ("Sets the song tempo to the clip's; clips already in the song keep their length in seconds");
        adoptButton.onClick = [this] { (void) choose (Studio::ImportTempo::adopt); };
        leaveButton.setTooltip ("The clip plays at its own speed and the song keeps its tempo");
        leaveButton.onClick = [this] { (void) choose (Studio::ImportTempo::leave); };
        fitButton.setFilledStyle (true);

        for (auto* b : { &halfButton, &doubleButton, &tapButton, &fitButton, &adoptButton, &leaveButton })
            addAndMakeVisible (*b);

        everyImport.addItem ("Every audio import: ask", 1);
        everyImport.addItem ("Every audio import: fit to the song", 2);
        everyImport.addItem ("Every audio import: do nothing", 3);
        everyImport.setSelectedId (onImport() == OnImport::fit ? 2 : onImport() == OnImport::nothing ? 3 : 1, juce::dontSendNotification);
        everyImport.setTitle ("What every audio import does");
        everyImport.setTooltip ("Saved for every song. The audio editor's clip menu has Detect tempo for any clip.");
        everyImport.onChange = [this]
        {
            if (settings != nullptr)
            {
                const auto id = everyImport.getSelectedId();
                settings->setValue ("importTempo", id == 2 ? "fit" : id == 3 ? "nothing" : "ask");
                settings->saveIfNeeded();
            }
        };
        addAndMakeVisible (everyImport);

        refreshLabels();
        setSize (dialogWidth, introHeight + 3 * (choiceHeight + space::sm) + space::md + footerHeight);
        setWantsKeyboardFocus (true);
    }

    TempoImportDialog::~TempoImportDialog()
    {
        // However the window closed (a choice, Escape, the close button): the next queued clip.
        if (! shownInWindow)
            return;   // made directly (screenshots)
        dialogOpen = false;
        if (queue.empty())
            return;
        auto next = std::move (queue.front());
        queue.pop_front();
        auto& s = studio;
        juce::MessageManager::callAsync ([&s, next = std::move (next), alive = std::weak_ptr<int> (session)]
        {
            if (! alive.expired() && s.project().findClip (next.clip) != nullptr)
                show (s, next.clip, next.estimate);
        });
    }

    void TempoImportDialog::setClipTempo (double newBpm)
    {
        if (! std::isfinite (newBpm) || newBpm < 20.0 || newBpm > 999.0)
            return;
        bpm = dsp::tempo::tidy (newBpm);
        refreshLabels();
        repaint();
    }

    void TempoImportDialog::tap()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
        if (now - lastTap > model::groove::TapTempo::resetAfterSeconds)
            tapper.reset();
        lastTap = now;
        if (const auto t = tapper.tap (now))
        {
            tapped = true;
            setClipTempo (*t);
        }
        repaint();
    }

    void TempoImportDialog::refreshLabels()
    {
        const auto* c = studio.project().findClip (clipId);
        const auto songBpm = c != nullptr ? studio.project().tempoAt (c->startBeat) : studio.project().bpm;
        fitButton.setLabel ("Fit the clip to the song (" + bpmText (songBpm) + " BPM)");
        adoptButton.setLabel ("Change the song to " + bpmText (bpm) + " BPM");
        leaveButton.setLabel ("Leave it as it is");
        halfButton.setEnabled (bpm / 2.0 >= 20.0);
        doubleButton.setEnabled (bpm * 2.0 <= 999.0);
    }

    core::Result TempoImportDialog::choose (Studio::ImportTempo choice)
    {
        const auto result = studio.applyImportTempo (clipId, bpm, choice);
        if (result.failed())
            studio.setMessage (u (result.message()));
        close();
        return result;
    }

    bool TempoImportDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey)
        {
            (void) choose (Studio::ImportTempo::fit);
            return true;
        }
        if (key.getTextCharacter() == 't' || key.getTextCharacter() == 'T')
        {
            tap();
            return true;
        }
        return false;
    }

    void TempoImportDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);   // the window deletes itself and this dialog
    }

    // Layout and drawing --------------------------------------------------------------------------------
    void TempoImportDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::xl, 0);
        auto intro = area.removeFromTop (introHeight).withTrimmedTop (space::lg + 24 + 18 + space::md);
        auto tools = intro.removeFromTop (size::controlHeight + space::sm).removeFromRight (3 * 72 + 2 * space::sm);
        tapButton.setBounds (tools.removeFromRight (72).withSizeKeepingCentre (72, size::controlHeight));
        tools.removeFromRight (space::sm);
        doubleButton.setBounds (tools.removeFromRight (72).withSizeKeepingCentre (72, size::controlHeight));
        tools.removeFromRight (space::sm);
        halfButton.setBounds (tools.removeFromRight (72).withSizeKeepingCentre (72, size::controlHeight));

        for (auto* b : { &fitButton, &adoptButton, &leaveButton })
        {
            b->setBounds (area.removeFromTop (choiceHeight));
            area.removeFromTop (space::sm);
        }
        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::xl, space::lg);
        everyImport.setBounds (footer.removeFromLeft (300));
    }

    void TempoImportDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto intro = getLocalBounds().reduced (space::xl, 0).removeFromTop (introHeight).withTrimmedTop (space::lg);
        const auto* c = studio.project().findClip (clipId);
        const auto name = c != nullptr ? juce::File (u (c->sourceBpm > 0.0 ? c->tempoSourceFile : c->audioFile)).getFileName() : juce::String();

        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText ("Clip tempo", intro.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        const auto songBpm = c != nullptr ? studio.project().tempoAt (c->startBeat) : studio.project().bpm;
        g.drawText (name + " is not at the song tempo (" + bpmText (songBpm) + " BPM). What should it do?",
                    intro.removeFromTop (18), juce::Justification::centredLeft, true);
        intro.removeFromTop (space::md);

        auto value = intro.removeFromTop (size::controlHeight + space::sm);
        g.setColour (colour::text);
        g.setFont (monoFont (type::display));
        g.drawText (bpmText (bpm) + " BPM", value.removeFromLeft (150), juce::Justification::centredLeft);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        juce::String how;
        if (tapped)
            how = "Tapped (" + juce::String (static_cast<int> (tapper.count())) + " taps)";
        else if (std::abs (bpm - estimate.bpm) > 0.01)
            how = "Detected " + bpmText (estimate.bpm) + ", changed";
        else
            how = estimate.confidence >= 0.3 ? "Detected, clear beat" : "Detected, unsure: check by tapping";
        g.drawText (how, value, juce::Justification::centredLeft, true);

        auto footer = getLocalBounds().removeFromBottom (footerHeight);
        g.setColour (colour::hairline);
        g.fillRect (0, footer.getY(), getWidth(), 1);
    }
}
