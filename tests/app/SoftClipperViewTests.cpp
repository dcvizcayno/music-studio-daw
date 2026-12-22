#include "LiveSoundRig.h"

#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>

#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <numbers>

using namespace ms;
using namespace ms::app;
using ms::app::test::LiveSoundRig;
using Catch::Matchers::WithinAbs;

// ADR-0210: Mr Soft clipper's own v5.1 window.

namespace
{
    float hits (double t, int)
    {
        const auto beat = std::fmod (t, 0.25);
        return static_cast<float> (0.7 * std::exp (-beat * 14.0) * std::sin (2.0 * std::numbers::pi * 220.0 * t));
    }

    juce::Component* titled (juce::Component& root, const juce::String& start)
    {
        for (auto* c : root.getChildren())
        {
            if (c->isVisible() && c->getTitle().startsWith (start))
                return c;
            if (auto* found = titled (*c, start))
                return found;
        }
        return nullptr;
    }

    int pixelsChanged (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                n += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
        return n;
    }

    juce::MouseEvent mouse (juce::Component& c, juce::Point<float> at, juce::Point<float> down, bool dragged)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier,
                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                 juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY, &c, &c, now, down, now, 1, dragged };
    }

    const juce::Rectangle<int> plotArea { 90, 125, 770, 125 };
}

TEST_CASE ("Mr Soft clipper: the drawn curve is the curve the engine applies", "[ui][softclipper]")
{
    for (const auto& s : std::initializer_list<EffectEditor::SoftClipperSettings> {
             {}, { 12.0f, -3.0f, 0.0f, 0.0f, 1.0f }, { 18.0f, -6.0f, 1.0f, -4.0f, 1.0f }, { 9.0f, -1.0f, 0.4f, 2.0f, 0.5f } })
        for (const float inDb : { -30.0f, -12.0f, -6.0f, -1.0f, 3.0f })
        {
            auto fx = dsp::createEffect (dsp::EffectType::softClipper);
            const float values[] { s.driveDb, s.ceilingDb, s.softness, s.outputDb, s.mix, 0.0f };
            for (int i = 0; i < 6; ++i)
                fx->setParam (i, values[i]);
            fx->prepare (48000.0, 512);
            std::array<float, 512> l {}, r {};
            for (int block = 0; block < 40; ++block)   // long enough for the gains to settle
            {
                l.fill (juce::Decibels::decibelsToGain (inDb));
                r = l;
                fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            }
            INFO ("in " << inDb << " drive " << s.driveDb << " ceiling " << s.ceilingDb << " softness " << s.softness);
            CHECK_THAT (juce::Decibels::gainToDecibels (l.back()), WithinAbs (EffectEditor::softClipperOutputDb (inDb, s), 0.02));
        }
}

TEST_CASE ("Mr Soft clipper: every control has its place at every size and in every look", "[ui][softclipper]")
{
    LiveSoundRig rig (hits);
    EffectEditor v (rig.studio, rig.add ("softClipper"));
    for (const auto* look : { "studio-night", "porcelain", "ember", "moss-signal", "high-contrast" })
    {
        ui::applyLook (look);
        rig.laf.applyTokens();
        v.sendLookAndFeelChange();
        for (const float scale : { 0.5f, 1.0f, 2.0f })
        {
            v.setSize (juce::roundToInt (960.0f * scale), juce::roundToInt (508.0f * scale));
            std::vector<juce::Rectangle<int>> taken;
            for (const auto* name : { "Drive:", "Ceiling:", "Softness:", "Output:", "Mix:", "Edit Drive", "Edit Ceiling", "Edit Softness", "Edit Output",
                                      "Edit Mix", "Curve view", "Peaks view", "Clipping plot", "No oversampling", "4x oversampling", "Help" })
            {
                INFO (look << " " << scale << " " << name);
                auto* c = titled (v, name);
                REQUIRE (c != nullptr);
                const auto area = v.getLocalArea (c, c->getLocalBounds());
                CHECK (v.getLocalBounds().contains (area));
                CHECK (area.getWidth() >= 20);
                for (const auto& other : taken)
                    CHECK ((! area.intersects (other) || area.getIntersection (other).getHeight() <= juce::roundToInt (8.0f * scale)));   // dial corners are empty
                taken.push_back (area);
            }
            CHECK (v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f).isValid());
        }
    }
    ui::applyLook ("studio-night");
}

TEST_CASE ("Mr Soft clipper: typing, keys, dragging and the switch edit the song and undo in one step", "[ui][softclipper]")
{
    LiveSoundRig rig (hits);
    const auto id = rig.add ("softClipper");
    EffectEditor v (rig.studio, id);
    v.setSize (960, 508);
    const auto value = [&] (const char* name, float unset)
    {
        const auto& p = rig.studio.project().findEffect (id)->params;
        const auto it = p.find (name);
        return it == p.end() ? unset : it->second;
    };

    CHECK (v.commitSoftClipperValueText (0, "9 dB"));
    CHECK_THAT (value ("drive", 0.0f), WithinAbs (9.0, 1e-4));
    CHECK (v.commitSoftClipperValueText (0, "99"));
    CHECK_THAT (value ("drive", 0.0f), WithinAbs (24.0, 1e-4));
    CHECK (v.commitSoftClipperValueText (2, "80%"));
    CHECK_THAT (value ("softness", 0.5f), WithinAbs (0.8, 1e-4));
    CHECK (v.commitSoftClipperValueText (1, juce::String::fromUTF8 ("\xE2\x88\x92") + "4.5"));
    CHECK_THAT (value ("ceiling", -0.3f), WithinAbs (-4.5, 1e-4));
    CHECK_FALSE (v.commitSoftClipperValueText (4, "loud"));
    CHECK_THAT (value ("mix", 1.0f), WithinAbs (1.0, 1e-4));

    auto* plot = titled (v, "Clipping plot");
    REQUIRE (plot != nullptr);
    CHECK (plot->keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
    CHECK_THAT (value ("ceiling", -0.3f), WithinAbs (0.0, 1e-4));

    // One drag is one undo step, however many moves it had.
    const juce::Point<float> down (400.0f, 40.0f);
    plot->mouseDown (mouse (*plot, down, down, false));
    for (int i = 1; i <= 10; ++i)
        plot->mouseDrag (mouse (*plot, down.translated (0.0f, 2.0f * i), down, true));
    plot->mouseUp (mouse (*plot, down.translated (0.0f, 20.0f), down, true));
    CHECK (value ("ceiling", 0.0f) < -4.0f);
    CHECK (value ("ceiling", 0.0f) > -12.0f);
    rig.studio.undo();
    CHECK_THAT (value ("ceiling", -0.3f), WithinAbs (0.0, 1e-4));

    auto* direct = titled (v, "No oversampling");
    REQUIRE (direct != nullptr);
    CHECK (direct->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (value ("oversample", 1.0f) < 0.5f);
    rig.studio.undo();
    CHECK (value ("oversample", 1.0f) >= 0.5f);

    auto* peaks = titled (v, "Peaks view");
    REQUIRE (peaks != nullptr);
    CHECK (peaks->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
    CHECK (v.softClipperViewMode() == 1);
}

TEST_CASE ("Mr Soft clipper: Help and the Controls drawer never cover each other", "[ui][softclipper]")
{
    LiveSoundRig rig (hits);
    EffectEditor v (rig.studio, rig.add ("softClipper"));
    v.setSize (960, 508);
    v.setSoftClipperHelpOpen (true);
    CHECK (v.isSoftClipperHelpOpen());
    v.setControlsDrawerOpen (true);
    CHECK_FALSE (v.isSoftClipperHelpOpen());
    CHECK (v.controlsDrawerParamCount() == 6);
    v.setSoftClipperHelpOpen (true);
    CHECK_FALSE (v.isControlsDrawerOpen());
    auto* help = titled (v, "Mr Soft clipper Help");
    REQUIRE (help != nullptr);
    CHECK (help->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (v.isSoftClipperHelpOpen());
}

TEST_CASE ("Mr Soft clipper: both views follow the song and the readout shows the measured cut", "[ui][live][softclipper]")
{
    LiveSoundRig rig (hits);
    EffectEditor v (rig.studio, rig.add ("softClipper", { { "drive", 12.0f }, { "ceiling", -6.0f } }));
    v.setSize (960, 508);
    CHECK (v.softClipperClippedDb() == 0.0f);
    rig.play();
    REQUIRE (rig.runUntil ([&] { return v.liveLevelsShown()->hasBeenLive() && v.softClipperClippedDb() < -6.0f; }, 6.0));
    for (const int mode : { 0, 1 })
    {
        v.setSoftClipperViewMode (mode);
        const auto before = v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f);
        CHECK (rig.runUntil ([&] { return pixelsChanged (before, v.createComponentSnapshot (v.getLocalBounds(), true, 1.0f), plotArea) > 60; }, 3.0));
    }
    rig.stop();
    CHECK (rig.runUntil ([&] { return v.liveLevelsShown()->inputPeak (0) == 0.0f; }, 6.0));
}
