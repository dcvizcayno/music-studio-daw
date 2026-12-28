#pragma once

#include <Studio.h>
#include <ui/LookAndFeel.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <vector>

namespace ms::app::test
{
    /** A song that really plays: one channel with four seconds of sound on loop, run through the
        engine's own process() while the message thread's timers fire. Editors under test get their
        sound the way they do in the app, with nothing injected (ADR-0208). */
    class LiveSoundRig
    {
    public:
        static constexpr double rate = 48000.0;
        static constexpr int block = 512;

        /** `sound` gives the sample at a time in seconds for the left (0) and right (1) side. */
        explicit LiveSoundRig (const std::function<float (double, int)>& sound)
        {
            laf.applyTokens();
            juce::LookAndFeel::setDefaultLookAndFeel (&laf);

            juce::AudioBuffer<float> b (2, static_cast<int> (rate * 4.0));
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (c, i, sound (i / rate, c));
            wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-live-" + juce::Uuid().toString() + ".wav");
            {
                std::unique_ptr<juce::OutputStream> stream = wav.createOutputStream();
                juce::WavAudioFormat format;
                auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
                REQUIRE (writer != nullptr);
                writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }

            auto& song = studio.project();
            song.tracks.clear();   // the demo song: its drums are random noise
            song.bpm = 120.0;
            if (song.mixer.empty())
                song.mixer.resize (1);
            model::MixerChannel m;
            m.name = "Live";
            m.volume = 1.0f;
            song.mixer.push_back (m);
            channel = static_cast<int> (song.mixer.size()) - 1;
            const auto t = song.addTrack ("Live", model::TrackKind::audio);
            song.findTrack (t)->mixerChannel = channel;
            for (int bar = 0; bar < 8; ++bar)
                song.addAudioClip (t, wav.getFullPathName().toStdString(), bar * 8.0, 8.0);
            studio.engine().closeDevice();   // this rig is the only one that runs the engine
            studio.player().prepare (rate, block);
            studio.changed();
        }

        ~LiveSoundRig()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            wav.deleteFile();
        }

        model::Id add (const char* type, const std::vector<std::pair<const char*, float>>& params = {})
        {
            const auto id = studio.project().addEffect (channel, type);
            REQUIRE (id != model::invalidId);
            for (const auto& [name, value] : params)
                studio.project().findEffect (id)->params[name] = value;
            studio.changed();
            return id;
        }

        void play() { if (! studio.isPlaying()) studio.togglePlay(); }
        void stop() { if (studio.isPlaying()) studio.togglePlay(); }

        /** Runs the engine and the timers side by side, in step with the clock. A longer pause between
            rounds stands in for a busy computer, where editors get fewer timer ticks. */
        void run (double seconds, int pauseMs = 4)
        {
            juce::AudioBuffer<float> out (2, block);
            const juce::MidiBuffer midi;
            const auto start = juce::Time::getMillisecondCounterHiRes();
            double played = 0.0;
            for (;;)
            {
                const auto now = (juce::Time::getMillisecondCounterHiRes() - start) * 0.001;
                if (now >= seconds)
                    break;
                while (played <= now)
                {
                    out.clear();
                    studio.player().process (out.getArrayOfWritePointers(), 2, block, midi);
                    played += block / rate;
                }
                juce::Timer::callPendingTimersSynchronously();
                juce::Thread::sleep (pauseMs);
            }
        }

        /** Runs until `done` or the time is up, and returns whether it got there. For things that need a
            number of timer ticks: the macOS CI machine gives about 10 a second where the app gets 30. */
        [[nodiscard]] bool runUntil (const std::function<bool()>& done, double maxSeconds)
        {
            for (double waited = 0.0; ! done() && waited < maxSeconds; waited += 0.1)
                run (0.1);
            return done();
        }

        juce::ScopedJuceInitialiser_GUI gui;
        ui::StudioLookAndFeel laf;
        Studio studio;
        int channel = -1;

    private:
        juce::File wav;
    };

    /** Stands in for a native window, so what depends on being on screen is tested without a display. */
    class HeadlessPeer final : public juce::ComponentPeer
    {
    public:
        HeadlessPeer (juce::Component& c, int style, bool focused) : juce::ComponentPeer (c, style), hasFocus (focused) {}

        void* getNativeHandle() const override { return nullptr; }
        void setVisible (bool) override {}
        void setTitle (const juce::String&) override {}
        void setBounds (const juce::Rectangle<int>& b, bool) override { area = b; }
        juce::Rectangle<int> getBounds() const override { return area; }
        juce::Point<float> localToGlobal (juce::Point<float> p) override { return p; }
        juce::Point<float> globalToLocal (juce::Point<float> p) override { return p; }
        using juce::ComponentPeer::localToGlobal;
        using juce::ComponentPeer::globalToLocal;
        void setMinimised (bool) override {}
        bool isMinimised() const override { return false; }
        bool isShowing() const override { return true; }
        void setFullScreen (bool) override {}
        bool isFullScreen() const override { return false; }
        void setIcon (const juce::Image&) override {}
        bool contains (juce::Point<int> p, bool) const override { return area.withZeroOrigin().contains (p); }
        OptionalBorderSize getFrameSizeIfPresent() const override { return {}; }
        juce::BorderSize<int> getFrameSize() const override { return {}; }
        bool setAlwaysOnTop (bool) override { return true; }
        void toFront (bool) override {}
        void toBehind (juce::ComponentPeer*) override {}
        bool isFocused() const override { return hasFocus; }
        void grabFocus() override {}
        void textInputRequired (juce::Point<int>, juce::TextInputTarget&) override {}
        void repaint (const juce::Rectangle<int>&) override {}
        void performAnyPendingRepaintsNow() override {}
        void setAlpha (float) override {}
        juce::StringArray getAvailableRenderingEngines() override { return { "None" }; }

    private:
        juce::Rectangle<int> area;
        const bool hasFocus;
    };

    /** A window around an editor. show() opens it. */
    struct Window final : public juce::Component
    {
        explicit Window (juce::Component& view)
        {
            setSize (view.getWidth(), view.getHeight());
            holder.setBounds (getLocalBounds());
            addAndMakeVisible (holder);
            holder.addAndMakeVisible (view);
        }

        [[nodiscard]] bool show()
        {
            setVisible (true);
            addToDesktop (0);
            return isShowing();
        }

        juce::ComponentPeer* createNewPeer (int style, void*) override { return new HeadlessPeer (*this, style, focused); }

        bool focused = false;     ///< set before show(): the window has the keyboard
        juce::Component holder;   ///< stands in for a tab or panel that hides and shows its content
    };
}
