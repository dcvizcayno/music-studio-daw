#include "MrDrummerView.h"

#include "../DrummerFile.h"
#include "../ui/InstrumentIcons.h"
#include "InstrumentBrand.h"

#include <ms/model/Patterns.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace ms::app
{
    using namespace ui;
    namespace dr = model::drummer;

    namespace
    {
        constexpr int rowHeight = 36, headingHeight = 24, padGap = 8, wheelPauseMs = 700;
        // Columns of the layer list, shared by its heading and its rows.
        constexpr int nameWidth = 128, dialWidth = 38, miniWaveWidth = 84;

        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        juce::String noteText (int note) { return juce::MidiMessage::getMidiNoteName (note, true, true, 4) + "  " + juce::String (note); }
        const juce::Colour& padColour (const dr::Pad& p) { return bandColour (p.colour); }

        juce::String panText (double v)
        {
            const auto percent = juce::roundToInt (v * 100.0);
            return percent == 0 ? juce::String ("Centre") : juce::String (std::abs (percent)) + (percent < 0 ? " L" : " R");
        }
        juce::String semitoneText (double v) { return (v > 0.005 ? "+" : "") + juce::String (v, 1) + " st"; }

        void drawHeading (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label, Weight::semibold));
            g.drawText (text, area, juce::Justification::centredLeft, true);
        }

        /** The highest and lowest sample in each pixel column. */
        std::vector<std::pair<float, float>> columnsOf (const engine::AudioAsset& asset, int width, bool reverse)
        {
            std::vector<std::pair<float, float>> out;
            const auto total = asset.buffer.getNumSamples();
            if (width <= 0 || total <= 0)
                return out;
            out.reserve (static_cast<size_t> (width));
            const auto channels = asset.buffer.getNumChannels();
            for (int x = 0; x < width; ++x)
            {
                const auto from = static_cast<int> (static_cast<juce::int64> (total) * x / width);
                const auto to = std::max (from + 1, static_cast<int> (static_cast<juce::int64> (total) * (x + 1) / width));
                const auto step = std::max (1, (to - from) / 256);   // long files: a sample of each column is enough
                float lo = 0.0f, hi = 0.0f;
                for (int c = 0; c < channels; ++c)
                {
                    const auto* data = asset.buffer.getReadPointer (c);
                    for (int i = from; i < to; i += step)
                    {
                        lo = std::min (lo, data[i]);
                        hi = std::max (hi, data[i]);
                    }
                }
                out.emplace_back (lo, hi);
            }
            if (reverse)
                std::reverse (out.begin(), out.end());
            return out;
        }

        /** Waveform columns, worked out again only when the sound or the width changes. */
        struct WaveCache
        {
            std::shared_ptr<const engine::AudioAsset> asset;
            bool reverse = false;
            std::vector<std::pair<float, float>> columns;

            void set (std::shared_ptr<const engine::AudioAsset> a, bool r)
            {
                if (a == asset && r == reverse)
                    return;
                asset = std::move (a);
                reverse = r;
                columns.clear();
            }
            void draw (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour c)
            {
                if (asset == nullptr || area.isEmpty())
                    return;
                if (static_cast<int> (columns.size()) != area.getWidth())
                    columns = columnsOf (*asset, area.getWidth(), reverse);
                float peak = 0.05f;
                for (const auto& [lo, hi] : columns)
                    peak = std::max ({ peak, -lo, hi });
                const auto mid = static_cast<float> (area.getCentreY());
                const auto scale = static_cast<float> (area.getHeight()) * 0.48f / peak;
                g.setColour (c);
                for (size_t x = 0; x < columns.size(); ++x)
                {
                    const auto top = mid - columns[x].second * scale, bottom = mid - columns[x].first * scale;
                    g.fillRect (static_cast<float> (area.getX() + static_cast<int> (x)), top, 1.0f, std::max (1.0f, bottom - top));
                }
            }
        };
    }

    // The 4 x 4 pads -----------------------------------------------------------------
    class MrDrummerView::PadGrid final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit PadGrid (MrDrummerView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Pads");
            setDescription ("Arrow keys pick a pad, Space or Enter plays it");
            setTooltip ("Click a pad to pick and play it: softer near its top, harder near its bottom. Right-click only plays it. Drag a pad onto another to swap their drums. Drop samples on a pad to load them");
        }

        /** Pad 1 is at the bottom left, as on an MPC. */
        [[nodiscard]] juce::Rectangle<int> cell (int slot) const
        {
            const auto w = (getWidth() - 3 * padGap) / 4, h = (getHeight() - 3 * padGap) / 4;
            return { (slot % 4) * (w + padGap), (3 - slot / 4) * (h + padGap), w, h };
        }
        [[nodiscard]] int padAt (juce::Point<int> p) const
        {
            for (int s = 0; s < dr::padsPerBank; ++s)
                if (cell (s).contains (p))
                    return owner.bankIndex * dr::padsPerBank + s;
            return -1;
        }

        void paint (juce::Graphics& g) override
        {
            const auto* kit = owner.kit();
            if (kit == nullptr)
                return;
            const bool anySolo = std::any_of (kit->pads.begin(), kit->pads.end(), [] (const dr::Pad& p) { return p.solo; });
            for (int s = 0; s < dr::padsPerBank; ++s)
            {
                const auto index = owner.bankIndex * dr::padsPerBank + s;
                const auto& p = kit->pads[static_cast<size_t> (index)];
                const auto box = cell (s).toFloat();
                const auto& tint = padColour (p);
                const bool empty = p.layers.empty(), silent = p.muted || (anySolo && ! p.solo);
                const auto glow = levels[static_cast<size_t> (index)];

                g.setColour (index == hover ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (box, size::radius);
                if (! empty)
                {
                    g.setColour (tint.withAlpha (silent ? 0.05f : 0.14f + 0.5f * glow));
                    g.fillRoundedRectangle (box, size::radius);
                }

                const bool learning = owner.learnCount > 0 && index == owner.learnFirst + static_cast<int> (owner.learned.size());
                const bool chosen = index == owner.pad;
                g.setColour (index == owner.dropPad || learning ? colour::accent : chosen ? colour::text : colour::line);
                g.drawRoundedRectangle (box.reduced (chosen || learning ? 1.0f : 0.5f), size::radius, chosen || learning || index == owner.dropPad ? 2.0f : 1.0f);

                auto inner = box.reduced (10.0f, 8.0f);
                auto top = inner.removeFromTop (22.0f);
                if (const auto* part = dr::findPart (p.part); part != nullptr && ! empty)
                    drawInstrumentIcon (g, model::icons::find (part->icon), top.removeFromLeft (22.0f), silent ? colour::textFaint : tint);
                g.setColour (colour::textDim);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (index + 1), top, juce::Justification::centredRight);
                auto bottom = inner.removeFromBottom (14.0f);
                g.drawText (noteText (p.note), bottom, juce::Justification::centredLeft);
                if (silent && ! empty)
                    g.drawText (p.muted ? "Mute" : "Off", bottom, juce::Justification::centredRight);
                g.setColour (empty || silent ? colour::textDim : colour::text);
                g.setFont (font (type::body, Weight::semibold));
                g.drawFittedText (empty ? juce::String ("Empty") : utf8 (p.name), inner.toNearestInt(), juce::Justification::centredLeft, 2, 0.9f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (cell (owner.pad % dr::padsPerBank).toFloat().expanded (2.5f), size::radius + 2.0f, 1.5f);
            }
        }

        /** Softer near the top, harder near the bottom. */
        [[nodiscard]] int velocityAt (juce::Point<int> p, int index) const
        {
            const auto box = cell (index % dr::padsPerBank);
            const auto depth = static_cast<float> (p.y - box.getY()) / static_cast<float> (std::max (1, box.getHeight()));
            return juce::jlimit (1, 127, juce::roundToInt (20.0f + depth * 115.0f));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto index = padAt (e.getPosition());
            if (index < 0)
                return;
            const bool picks = ! e.mods.isPopupMenu();
            dragFrom = picks && ! owner.isLearning() ? index : -1;
            if (picks)
                owner.selectPad (index);
            owner.playPad (index, velocityAt (e.getPosition(), index), true);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragFrom < 0 || (! swapping && e.getDistanceFromDragStart() < 8))
                return;
            if (! std::exchange (swapping, true))
            {
                owner.releasePad();
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            }
            const auto over = padAt (e.getPosition());
            owner.setDropPad (over == dragFrom ? -1 : over);
        }
        void mouseUp (const juce::MouseEvent&) override
        {
            owner.releasePad();
            const auto from = std::exchange (dragFrom, -1);
            if (! std::exchange (swapping, false))
                return;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            const auto to = owner.dropPad;
            owner.setDropPad (-1);
            if (from >= 0 && to >= 0)
                owner.swapPads (from, to);
        }
        void mouseMove (const juce::MouseEvent& e) override { setHover (padAt (e.getPosition())); }
        void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { owner.releasePad(); repaint(); }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const auto slot = owner.pad % dr::padsPerBank;
            const auto go = [this] (int s) { owner.selectPad (owner.bankIndex * dr::padsPerBank + s); return true; };
            if (k == juce::KeyPress::leftKey)  return go (slot % 4 > 0 ? slot - 1 : slot);
            if (k == juce::KeyPress::rightKey) return go (slot % 4 < 3 ? slot + 1 : slot);
            if (k == juce::KeyPress::upKey)    return go (slot < 12 ? slot + 4 : slot);
            if (k == juce::KeyPress::downKey)  return go (slot >= 4 ? slot - 4 : slot);
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.playPad (owner.pad, 100, true);
                return true;
            }
            return false;
        }
        bool keyStateChanged (bool down) override
        {
            if (! down)
                owner.releasePad();
            return false;
        }

        /** Lights pads that were hit since the last call and lets the others fade. */
        void update (const engine::DrummerHits& hits)
        {
            bool dirty = false;
            for (size_t i = 0; i < levels.size(); ++i)
            {
                auto& level = levels[i];
                const auto before = level;
                if (seen && hits.counts[i] != counts[i])
                    level = 0.35f + 0.65f * static_cast<float> (hits.velocities[i]) / 127.0f;
                else
                    level = level < 0.03f ? 0.0f : level * 0.8f;
                dirty = dirty || ! juce::exactlyEqual (level, before);
            }
            counts = hits.counts;
            seen = true;
            if (dirty)
                repaint();
        }

    private:
        void setHover (int index)
        {
            if (hover != index)
            {
                hover = index;
                repaint();
            }
        }

        MrDrummerView& owner;
        std::array<float, static_cast<size_t> (dr::padCount)> levels {};
        decltype (engine::DrummerHits::counts) counts {};
        bool seen = false, swapping = false;
        int hover = -1, dragFrom = -1;
    };

    // A captioned dial with its value ------------------------------------------------
    class MrDrummerView::DialBox final : public juce::Component
    {
    public:
        DialBox (MrDrummerView& v, const juce::String& captionText, double min, double max, double standard,
                 std::function<juce::String (double)> toText, std::function<void (dr::Pad&, float)> apply)
            : knob (min, max, standard), caption (captionText), text (std::move (toText))
        {
            knob.setTitle ("Pad " + captionText.toLowerCase());
            knob.setTooltip (captionText + " of this pad. Double-click to reset");
            knob.onDragStart = [&v] { v.beginGesture(); };
            knob.onDragEnd = [&v] { v.endGesture(); };
            knob.onValueChange = [this, &v, apply = std::move (apply)]
            {
                repaint();
                const auto value = static_cast<float> (knob.getValue());
                v.editPadLive ("pad " + caption, [&] (dr::Pad& p) { apply (p, value); });
            };
            addAndMakeVisible (knob);
        }
        void setValue (double value)
        {
            knob.setValue (value, juce::dontSendNotification);
            repaint();
        }
        void resized() override { knob.setBounds (getLocalBounds().withTrimmedTop (14).withTrimmedBottom (14)); }
        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (caption, getLocalBounds().removeFromTop (14), juce::Justification::centred);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (text (knob.getValue()), getLocalBounds().removeFromBottom (14), juce::Justification::centred);
        }
        Knob knob;

    private:
        juce::String caption;
        std::function<juce::String (double)> text;
    };

    // One velocity layer -------------------------------------------------------------
    class MrDrummerView::LayerRow final : public juce::Component, public juce::SettableTooltipClient
    {
        /** The velocities a layer plays for; drag an end, or the middle to move it. */
        class RangeBar final : public juce::Component, public juce::SettableTooltipClient
        {
        public:
            RangeBar (MrDrummerView& v, int i) : owner (v), index (i)
            {
                setWantsKeyboardFocus (true);
                setTitle ("Velocity range of layer " + juce::String (i + 1));
                setTooltip ("How hard a hit must be for this layer, 1 to 127. Drag an end, or the middle. Arrow keys move the top end, with Shift the bottom end");
            }
            void set (int l, int h, juce::Colour c) { low = l; high = h; tint = c; repaint(); }
            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f, 6.0f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (r, size::radiusSmall);
                const auto bar = juce::Rectangle<float>::leftTopRightBottom (xOf (low - 1), r.getY(), xOf (high), r.getBottom());
                g.setColour (tint.withAlpha (0.3f));
                g.fillRoundedRectangle (bar, size::radiusSmall);
                g.setColour (tint);
                g.fillRect (bar.withWidth (3.0f));
                g.fillRect (bar.withLeft (bar.getRight() - 3.0f));
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r, size::radiusSmall, 1.5f);
                }
                g.setColour (colour::text);
                g.setFont (monoFont (type::caption));
                const auto label = juce::String (low) + "-" + juce::String (high);
                // Beside the bar when the bar is too narrow to hold it.
                auto where = bar;
                if (bar.getWidth() < 52.0f)
                    where = bar.getRight() + 54.0f < r.getRight() ? bar.withX (bar.getRight() + 4.0f).withWidth (50.0f)
                                                                 : bar.withX (bar.getX() - 54.0f).withWidth (50.0f);
                g.drawText (label, where, juce::Justification::centred, false);
            }
            void mouseDown (const juce::MouseEvent& e) override
            {
                owner.selectLayer (index);
                owner.beginGesture();
                startLow = low;
                startHigh = high;
                const auto x = e.position.x, l = xOf (low - 1), h = xOf (high);
                const auto grip = std::min (8.0f, (h - l) / 3.0f);
                part = x < l + grip ? -1 : x > h - grip ? 1 : 0;
            }
            void mouseDrag (const juce::MouseEvent& e) override
            {
                const auto by = juce::roundToInt (static_cast<float> (e.getDistanceFromDragStartX()) * 127.0f / static_cast<float> (std::max (1, getWidth())));
                if (part < 0)
                    apply (std::min (startLow + by, startHigh), startHigh);
                else if (part > 0)
                    apply (startLow, std::max (startHigh + by, startLow));
                else
                {
                    const auto d = juce::jlimit (1 - startLow, 127 - startHigh, by);
                    apply (startLow + d, startHigh + d);
                }
            }
            void mouseUp (const juce::MouseEvent&) override { owner.endGesture(); }
            void mouseMove (const juce::MouseEvent& e) override
            {
                const bool end = std::abs (e.position.x - xOf (low - 1)) < 8.0f || std::abs (e.position.x - xOf (high)) < 8.0f;
                setMouseCursor (end ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
            }
            bool keyPressed (const juce::KeyPress& k) override
            {
                const auto code = k.getKeyCode();
                const auto d = code == juce::KeyPress::rightKey ? 1 : code == juce::KeyPress::leftKey ? -1 : 0;
                if (d == 0)
                    return false;
                if (k.getModifiers().isShiftDown())
                    apply (std::min (low + d, high), high);
                else
                    apply (low, std::max (high + d, low));
                return true;
            }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

        private:
            [[nodiscard]] float xOf (int velocity) const { return static_cast<float> (getWidth()) * static_cast<float> (velocity) / 127.0f; }
            void apply (int l, int h)
            {
                const auto i = index;
                owner.editPadLive ("range " + juce::String (i), [=] (dr::Pad& p) { dr::setLayerRange (p, i, l, h); });
            }
            MrDrummerView& owner;
            int index, low = 1, high = 127, startLow = 1, startHigh = 127, part = 0;
            juce::Colour tint;
        };

    public:
        LayerRow (MrDrummerView& v, int i)
            : owner (v), index (i), volume (0.0, 1.25, 1.0), pan (-1.0, 1.0, 0.0), tune (-12.0, 12.0, 0.0), range (v, i)
        {
            setUp (volume, "volume", [] (dr::Layer& l, float x) { l.volume = x; });
            setUp (pan, "pan", [] (dr::Layer& l, float x) { l.pan = x; });
            setUp (tune, "tune", [] (dr::Layer& l, float x) { l.tune = x; });
            addAndMakeVisible (range);
        }

        void set (const dr::Layer& l, juce::Colour c, bool isChosen)
        {
            name = layerName (l);
            tint = c;
            chosen = isChosen;
            volume.setValue (l.volume, juce::dontSendNotification);
            pan.setValue (l.pan, juce::dontSendNotification);
            tune.setValue (l.tune, juce::dontSendNotification);
            volume.setTooltip ("Volume: " + gainToDbText (l.volume));
            pan.setTooltip ("Pan: " + panText (l.pan));
            tune.setTooltip ("Tune: " + semitoneText (l.tune));
            range.set (l.lowVelocity, l.highVelocity, c);
            const auto sound = owner.soundOf (l);
            missing = sound == nullptr;
            wave.set (sound, l.reverse);
            setTooltip (l.file.empty() ? "Built-in sound" : utf8 (l.file) + (missing ? " (missing)" : ""));
            repaint();
        }

        void resized() override
        {
            auto r = getLocalBounds().withTrimmedLeft (nameWidth);
            for (auto* k : { &volume, &pan, &tune })
                k->setBounds (r.removeFromLeft (dialWidth).withSizeKeepingCentre (30, 30));
            waveArea = r.removeFromLeft (miniWaveWidth).reduced (4, 6);
            range.setBounds (r.withTrimmedLeft (4).withTrimmedRight (4));
        }
        void paint (juce::Graphics& g) override
        {
            if (chosen)
            {
                g.setColour (colour::accentSoft);
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.0f, 1.0f), size::radiusSmall);
            }
            g.setColour (missing ? colour::danger : colour::text);
            g.setFont (font (type::label, chosen ? Weight::semibold : Weight::regular));
            g.drawText (missing ? "Missing: " + name : name, getLocalBounds().withWidth (nameWidth).withTrimmedLeft (8).withTrimmedRight (4),
                        juce::Justification::centredLeft, true);
            wave.draw (g, waveArea, tint);
        }
        void mouseDown (const juce::MouseEvent&) override { owner.selectLayer (index); }

    private:
        void setUp (Knob& k, const juce::String& what, void (*apply) (dr::Layer&, float))
        {
            k.setTitle ("Layer " + juce::String (index + 1) + " " + what);
            k.onDragStart = [this] { owner.selectLayer (index); owner.beginGesture(); };
            k.onDragEnd = [this] { owner.endGesture(); };
            k.onValueChange = [this, &k, what, apply]
            {
                const auto value = static_cast<float> (k.getValue());
                const auto i = static_cast<size_t> (index);
                owner.editPadLive ("layer " + juce::String (index) + what, [&] (dr::Pad& p) { if (i < p.layers.size()) apply (p.layers[i], value); });
            };
            addAndMakeVisible (k);
        }

        MrDrummerView& owner;
        int index;
        Knob volume, pan, tune;
        RangeBar range;
        juce::String name;
        juce::Colour tint;
        WaveCache wave;
        juce::Rectangle<int> waveArea;
        bool chosen = false, missing = false;
    };

    // Click to hear the pad at a velocity --------------------------------------------
    class MrDrummerView::VelocityStrip final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit VelocityStrip (MrDrummerView& v) : owner (v)
        {
            setTitle ("Try velocities");
            setTooltip ("Click to hear the pad: soft at the left, hard at the right");
        }
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f, 3.0f);
            juce::Path ramp;
            ramp.startNewSubPath (r.getX(), r.getBottom());
            ramp.lineTo (r.getRight(), r.getY());
            ramp.lineTo (r.getRight(), r.getBottom());
            ramp.closeSubPath();
            g.setColour (isMouseOver() ? colour::controlDown : colour::controlHover);
            g.fillPath (ramp);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("Soft", r, juce::Justification::topLeft);
            g.setColour (colour::text);
            g.drawText ("Hard", r.withTrimmedRight (4.0f), juce::Justification::centredRight);
        }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            owner.playPad (owner.pad, juce::jlimit (1, 127, 1 + e.x * 127 / std::max (1, getWidth())), true);
        }
        void mouseUp (const juce::MouseEvent&) override { owner.releasePad(); }

    private:
        MrDrummerView& owner;
    };

    // The picked layer's sample ------------------------------------------------------
    class MrDrummerView::WaveView final : public juce::Component
    {
    public:
        void set (const juce::String& n, std::shared_ptr<const engine::AudioAsset> a, bool reverse, juce::Colour c)
        {
            name = n;
            tint = c;
            cache.set (std::move (a), reverse);
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r.toFloat(), size::radiusSmall);
            r.reduce (8, 4);
            auto text = r.removeFromTop (16);
            g.setFont (font (type::caption));
            if (cache.asset == nullptr)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::label));
                g.drawText (name.isEmpty() ? "Drop samples here, or press Add samples" : name + " cannot be found", getLocalBounds(), juce::Justification::centred);
                return;
            }
            g.setColour (colour::lineStrong);
            g.drawHorizontalLine (r.getCentreY(), static_cast<float> (r.getX()), static_cast<float> (r.getRight()));
            cache.draw (g, r, tint);
            g.setColour (colour::text);
            g.drawText (name, text, juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::caption));
            g.drawText (juce::String (cache.asset->lengthSeconds(), 2) + " s", text, juce::Justification::centredRight);
        }

    private:
        juce::String name;
        juce::Colour tint;
        WaveCache cache;
    };

    // The envelope's shape -----------------------------------------------------------
    class MrDrummerView::EnvelopeView final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit EnvelopeView (MrDrummerView& v) : owner (v)
        {
            setTitle ("Envelope");
            setTooltip ("Drag the points for attack, decay, sustain and release. Drag the small dots to bend a line. The numbers below do the same");
        }
        void set (const dr::Envelope& e, bool isPan, juce::Colour c)
        {
            env = e;
            pan = isPan;
            tint = c;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radiusSmall);
            const auto line = env.on ? tint : colour::textFaint;
            juce::Path shape;
            const auto a = area();
            const auto p = points();
            shape.startNewSubPath (p[0]);
            const auto segment = [&] (juce::Point<float> from, juce::Point<float> to, float bend)
            {
                for (int i = 1; i <= 24; ++i)
                {
                    const auto x = static_cast<float> (i) / 24.0f;
                    shape.lineTo (from.x + (to.x - from.x) * x, from.y + (to.y - from.y) * dr::bendCurve (x, bend));
                }
            };
            segment (p[0], p[1], env.attackBend);
            segment (p[1], p[2], env.decayBend);
            shape.lineTo (p[3]);
            segment (p[3], p[4], env.releaseBend);
            auto fill = shape;
            fill.lineTo (p[4].x, a.getBottom());
            fill.lineTo (p[0].x, a.getBottom());
            fill.closeSubPath();
            g.setColour (line.withAlpha (0.16f));
            g.fillPath (fill);
            g.setColour (line);
            g.strokePath (shape, juce::PathStrokeType (2.0f));
            if (! env.on)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::label));
                g.drawText (pan ? "Off: the pan stays where it is" : "Off: samples play to their end", getLocalBounds(), juce::Justification::centred);
                return;
            }
            for (int h = 0; h < handleCount; ++h)
            {
                const auto at = handle (h);
                const auto radius = h < 3 ? 5.0f : 3.0f;
                g.setColour (h == held || h == hover ? colour::text : h < 3 ? tint : colour::textDim);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (at));
            }
        }

        void mouseMove (const juce::MouseEvent& e) override { setHover (handleAt (e.position)); }
        void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            held = handleAt (e.position);
            start = env;
            if (held >= 0)
                owner.beginGesture();
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (held < 0)
                return;
            auto next = start;
            const auto a = area();
            const auto third = a.getWidth() / 3.5f;
            const auto dx = static_cast<float> (e.getDistanceFromDragStartX()) / third;
            const auto dy = static_cast<float> (-e.getDistanceFromDragStartY()) / a.getHeight();
            const auto moved = [dx] (float seconds, float most)
            {
                const auto x = std::clamp (std::sqrt (seconds / most) + dx, 0.0f, 1.0f);
                return x * x * most;
            };
            switch (held)
            {
                case 0: next.attack = moved (start.attack, maxAttack); break;
                case 1:
                    next.decay = moved (start.decay, maxDecay);
                    next.sustain = std::clamp (start.sustain + dy, 0.0f, 1.0f);
                    break;
                case 2: next.release = moved (start.release, maxDecay); break;
                case 3: next.attackBend = std::clamp (start.attackBend + dy * 2.0f, -1.0f, 1.0f); break;
                case 4: next.decayBend = std::clamp (start.decayBend - dy * 2.0f, -1.0f, 1.0f); break;
                case 5: next.releaseBend = std::clamp (start.releaseBend - dy * 2.0f, -1.0f, 1.0f); break;
                default: break;
            }
            const bool isPan = pan;
            owner.editPadLive ("envelope", [&] (dr::Pad& p) { (isPan ? p.panEnv : p.volumeEnv) = next; });
        }
        void mouseUp (const juce::MouseEvent&) override
        {
            if (std::exchange (held, -1) >= 0)
                owner.endGesture();
            repaint();
        }

    private:
        static constexpr int handleCount = 6;   // attack, decay and sustain, release, then the three bends
        static constexpr float maxAttack = 5.0f, maxDecay = 10.0f;

        [[nodiscard]] juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (10.0f, 10.0f); }
        /** Start, peak, sustain start, sustain end, end. Times are drawn on a square root scale so
            short ones stay easy to grab. */
        [[nodiscard]] std::array<juce::Point<float>, 5> points() const
        {
            const auto a = area();
            const auto third = a.getWidth() / 3.5f;
            const auto x1 = a.getX() + third * std::sqrt (std::clamp (env.attack / maxAttack, 0.0f, 1.0f));
            const auto x2 = x1 + third * std::sqrt (std::clamp (env.decay / maxDecay, 0.0f, 1.0f));
            const auto x3 = x2 + third * 0.5f;
            const auto x4 = x3 + third * std::sqrt (std::clamp (env.release / maxDecay, 0.0f, 1.0f));
            const auto ys = a.getBottom() - a.getHeight() * env.sustain;
            return { juce::Point<float> { a.getX(), a.getBottom() }, { x1, a.getY() }, { x2, ys }, { x3, ys }, { x4, a.getBottom() } };
        }
        [[nodiscard]] juce::Point<float> handle (int h) const
        {
            const auto p = points();
            const auto between = [] (juce::Point<float> a, juce::Point<float> b, float bend)
            {
                return juce::Point<float> ((a.x + b.x) * 0.5f, a.y + (b.y - a.y) * dr::bendCurve (0.5f, bend));
            };
            switch (h)
            {
                case 0: return p[1];
                case 1: return p[2];
                case 2: return p[4];
                case 3: return between (p[0], p[1], env.attackBend);
                case 4: return between (p[1], p[2], env.decayBend);
                default: return between (p[3], p[4], env.releaseBend);
            }
        }
        [[nodiscard]] int handleAt (juce::Point<float> at) const
        {
            if (! env.on)
                return -1;
            int best = -1;
            float nearest = 12.0f;
            for (int h = 0; h < handleCount; ++h)
                if (const auto d = handle (h).getDistanceFrom (at) + (h < 3 ? 0.0f : 3.0f); d < nearest)   // the main points win
                {
                    nearest = d;
                    best = h;
                }
            return best;
        }
        void setHover (int h)
        {
            if (hover != h)
            {
                hover = h;
                setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        MrDrummerView& owner;
        dr::Envelope env, start;
        bool pan = false;
        juce::Colour tint;
        int held = -1, hover = -1;
    };

    // The window's content -----------------------------------------------------------
    MrDrummerView::MrDrummerView (Studio& s, model::Id id)
        : studio (s), instrumentId (id),
          play ("Play or stop", icons::play()),
          bankPick ({ { "Bank A", {}, "Pads 1 to 16" }, { "Bank B", {}, "Pads 17 to 32" } }),
          muteButton ("M", colour::mute), soloButton ("S", colour::solo), scaleSwitch ("Harder is louder"),
          cutNumber (0, dr::maxChokeGroup, 1, 0), cutByNumber (0, dr::maxChokeGroup, 1, 0),
          lockButton ("Lock", colour::accent),
          envelopePick ({ { "Volume", {}, "The volume envelope" }, { "Pan", {}, "The pan envelope" } }), envelopeSwitch ("On", "Off"),
          attackNumber (0, 5000, 1, 0), decayNumber (0, 10000, 1, 0), sustainNumber (0, 100, 1, 0), releaseNumber (0, 10000, 1, 0),
          amountNumber (-100, 100, 1, 0)
    {
        setTitle (instrumentBrand::drummer);
        setOpaque (true);

        play.setTooltip ("Play or stop the song or pattern");
        play.onClick = [this] { studio.togglePlay(); };
        const auto button = [this] (juce::TextButton& b, const juce::String& text, const juce::String& tip, std::function<void()> click)
        {
            b.setButtonText (text);
            b.setTooltip (tip);
            b.onClick = std::move (click);
            addAndMakeVisible (b);
        };
        addAndMakeVisible (play);
        button (prevKit, "<", "Previous starter kit", [this] { stepKit (-1); });
        button (nextKit, ">", "Next starter kit", [this] { stepKit (1); });
        prevKit.setTitle ("Previous starter kit");
        nextKit.setTitle ("Next starter kit");
        button (kitButton, {}, "Starter kits, and kits of your own", [this] { showKitMenu(); });
        button (beatButton, "Beats", "Write a starter beat or a MIDI file into the selected pattern", [this] { showBeatMenu(); });
        button (notesButton, "Pad notes", "Which MIDI note plays each pad: layouts for your controller", [this] { showNotesMenu(); });
        button (learnButton, "Learn pads", "Tap the pads of your controller once, in order, and Mr Drummer follows them", [this]
        {
            if (isLearning())
                finishLearn (true);
            else
                startLearn (bankIndex * dr::padsPerBank, dr::padsPerBank);
        });

        bankPick.onChange = [this] (int b) { setBank (b); };
        addAndMakeVisible (bankPick);
        grid = std::make_unique<PadGrid> (*this);
        addAndMakeVisible (*grid);

        padName.setEditable (false, true, false);
        padName.setFont (font (type::title, Weight::semibold));
        padName.setTooltip ("Double-click to rename the pad");
        padName.onTextChange = [this]
        {
            if (! refreshing)
                editPad ([name = padName.getText().trim().substring (0, 40).toStdString()] (dr::Pad& p) { if (! name.empty()) p.name = name; });
        };
        addAndMakeVisible (padName);

        volumeDial = std::make_unique<DialBox> (*this, "Volume", 0.0, 1.25, 0.8, [] (double v) { return gainToDbText (static_cast<float> (v)); },
                                                [] (dr::Pad& p, float v) { p.volume = v; });
        panDial = std::make_unique<DialBox> (*this, "Pan", -1.0, 1.0, 0.0, panText, [] (dr::Pad& p, float v) { p.pan = v; });
        pitchDial = std::make_unique<DialBox> (*this, "Pitch", -24.0, 24.0, 0.0, semitoneText, [] (dr::Pad& p, float v) { p.pitch = v; });
        for (auto* d : { volumeDial.get(), panDial.get(), pitchDial.get() })
            addAndMakeVisible (d);

        muteButton.setTooltip ("Mute this pad");
        muteButton.onClick = [this] { editPad ([] (dr::Pad& p) { p.muted = ! p.muted; }); };
        soloButton.setTooltip ("Hear only the pads with solo on");
        soloButton.onClick = [this] { editPad ([] (dr::Pad& p) { p.solo = ! p.solo; }); };
        scaleSwitch.setTooltip ("On: harder hits are louder. Off: how hard you hit only picks the layer");
        scaleSwitch.onClick = [this] { editPad ([on = scaleSwitch.getToggleState()] (dr::Pad& p) { p.scaleVolume = on; }); };
        for (auto* c : std::initializer_list<juce::Component*> { &muteButton, &soloButton, &scaleSwitch })
            addAndMakeVisible (c);
        button (noteButton, {}, "The MIDI note that plays this pad", [this] { showPadNoteMenu(); });
        button (outputButton, {}, "The mixer channel this pad goes to", [this] { showOutputMenu(); });
        button (soundButton, "Pad sound", "Pick a built-in drum for this pad", [this] { showSoundMenu(); });

        const auto number = [this] (DragNumber& n, const juce::String& caption, const juce::String& suffix, const juce::String& tip,
                                    std::function<void (dr::Pad&, float)> apply)
        {
            n.setCaption (caption);
            n.setSuffix (suffix);
            n.setTooltip (tip);
            n.setTitle (caption);
            n.onGestureStart = [this] { endGesture(); };
            n.onChange = [this, caption, apply = std::move (apply)] (double v)
            {
                editPadLive ("number " + caption, [&] (dr::Pad& p) { apply (p, static_cast<float> (v)); });
            };
            addAndMakeVisible (n);
        };
        number (cutNumber, "Cut", {}, "A hit on this pad silences the pads that are cut by this group. 0 = none", [] (dr::Pad& p, float v) { p.cut = juce::roundToInt (v); });
        number (cutByNumber, "Cut by", {}, "The group that silences this pad, as a closed hat silences an open one. 0 = none", [] (dr::Pad& p, float v) { p.cutBy = juce::roundToInt (v); });

        const auto env = [this] (void (*apply) (dr::Envelope&, float))
        {
            return [this, apply] (dr::Pad& p, float v) { apply (panEnvelope ? p.panEnv : p.volumeEnv, v); };
        };
        number (attackNumber, "Attack", " ms", "How long the sound takes to come up", env ([] (dr::Envelope& e, float v) { e.attack = v / 1000.0f; }));
        number (decayNumber, "Decay", " ms", "How long it takes to fall to the sustain level", env ([] (dr::Envelope& e, float v) { e.decay = v / 1000.0f; }));
        number (sustainNumber, "Sustain", " %", "The level while the note is held", env ([] (dr::Envelope& e, float v) { e.sustain = v / 100.0f; }));
        number (releaseNumber, "Release", " ms", "How long it takes to end after the note", env ([] (dr::Envelope& e, float v) { e.release = v / 1000.0f; }));
        number (amountNumber, "Amount", " %", "How far the pan envelope moves the sound: minus is left, plus is right", env ([] (dr::Envelope& e, float v) { e.amount = v / 100.0f; }));

        button (addButton, "Add samples", "Load samples as new layers of this pad", [this] { chooseSamples(); });
        button (removeButton, "Delete", "Delete the picked layer", [this]
        {
            editPad ([i = layer] (dr::Pad& p) { if (i < static_cast<int> (p.layers.size())) p.layers.erase (p.layers.begin() + i); });
        });
        const auto move = [this] (int by)
        {
            const auto* p = currentPad();
            const auto to = layer + by;
            if (p == nullptr || to < 0 || to >= static_cast<int> (p->layers.size()))
                return;
            // The sounds trade places; the velocity ranges stay in order.
            const auto from = layer;
            layer = to;
            editPad ([from, to] (dr::Pad& edited)
            {
                auto& a = edited.layers[static_cast<size_t> (from)];
                auto& b = edited.layers[static_cast<size_t> (to)];
                std::swap (a, b);
                std::swap (a.lowVelocity, b.lowVelocity);
                std::swap (a.highVelocity, b.highVelocity);
            });
        };
        button (upButton, "Up", "Swap this layer's sound with the one above", [move] { move (-1); });
        button (downButton, "Down", "Swap this layer's sound with the one below", [move] { move (1); });
        button (spreadButton, "Spread evenly", "Share the velocities evenly between the layers", [this] { editPad ([] (dr::Pad& p) { dr::spreadEven (p); }); });
        button (reverseButton, "Reverse", "Play the picked layer backwards", [this]
        {
            editPad ([i = static_cast<size_t> (layer)] (dr::Pad& p) { if (i < p.layers.size()) p.layers[i].reverse = ! p.layers[i].reverse; });
        });
        lockButton.setTooltip ("On: moving the end of a layer's range moves its neighbour too, so no gap opens");
        lockButton.onClick = [this] { editPad ([] (dr::Pad& p) { p.lockLayers = ! p.lockLayers; }); };
        addAndMakeVisible (lockButton);
        playMode.addItemList ({ "Together", "In turn", "Random", "No repeats" }, 1);
        playMode.setTitle ("Overlapping layers");
        playMode.setTooltip ("When several layers cover a hit: play them together, one after the other, at random, or at random but never the same twice");
        playMode.onChange = [this]
        {
            if (! refreshing)
                editPad ([mode = static_cast<dr::LayerPlay> (playMode.getSelectedId() - 1)] (dr::Pad& p) { p.layerPlay = mode; });
        };
        addAndMakeVisible (playMode);
        strip = std::make_unique<VelocityStrip> (*this);
        addAndMakeVisible (*strip);
        rowsView.setViewedComponent (&rowsHolder, false);
        rowsView.setScrollBarsShown (true, false);
        addAndMakeVisible (rowsView);

        wave = std::make_unique<WaveView>();
        addAndMakeVisible (*wave);
        envelopePick.onChange = [this] (int i) { endGesture(); panEnvelope = i == 1; refresh(); resized(); };
        addAndMakeVisible (envelopePick);
        envelopeSwitch.setTooltip ("Use this envelope");
        envelopeSwitch.onClick = [this]
        {
            editPad ([this, on = envelopeSwitch.getToggleState()] (dr::Pad& p) { (panEnvelope ? p.panEnv : p.volumeEnv).on = on; });
        };
        addAndMakeVisible (envelopeSwitch);
        envelope = std::make_unique<EnvelopeView> (*this);
        addAndMakeVisible (*envelope);

        midiSeen = studio.engine().midiMonitor().count();
        setStatus ("Play the pads with your controller, the mouse, or the piano roll. Drag a pad onto another to swap them. Drop samples on any pad.");
        studio.addListener (this);
        setSize (defaultWidth, defaultHeight);
        refresh();
    }

    MrDrummerView::~MrDrummerView()
    {
        releasePad();
        commitGesture();
        studio.removeListener (this);
    }

    const model::Instrument* MrDrummerView::target() const
    {
        const auto* inst = studio.project().findInstrument (instrumentId);
        return inst != nullptr && inst->drummer ? inst : nullptr;
    }
    const dr::Kit* MrDrummerView::kit() const
    {
        const auto* inst = target();
        return inst != nullptr && static_cast<int> (inst->drummer->pads.size()) == dr::padCount ? &*inst->drummer : nullptr;
    }
    const dr::Pad* MrDrummerView::currentPad() const
    {
        const auto* k = kit();
        return k != nullptr ? &k->pads[static_cast<size_t> (pad)] : nullptr;
    }

    std::shared_ptr<const engine::AudioAsset> MrDrummerView::soundOf (const dr::Layer& l) const
    {
        std::string error;
        return studio.player().drummerSound (l, error);
    }

    juce::String MrDrummerView::layerName (const dr::Layer& l)
    {
        if (! l.file.empty())
            return juce::File::createFileWithoutCheckingPath (utf8 (l.file)).getFileNameWithoutExtension();
        dr::FactorySound sound;
        if (! dr::parseFactorySound (l.sound, sound))
            return {};
        return sound.strike >= 122 ? "Built-in, hardest" : sound.strike >= 100 ? "Built-in, hard" : sound.strike >= 64 ? "Built-in, medium" : "Built-in, soft";
    }

    // Editing ------------------------------------------------------------------------
    void MrDrummerView::editKit (const KitEdit& e)
    {
        if (kit() == nullptr || refreshing)
            return;
        commitGesture();
        studio.checkpoint();
        e (*studio.project().findInstrument (instrumentId)->drummer);
        studio.changed();
    }

    void MrDrummerView::editPad (const PadEdit& e)
    {
        editKit ([&] (dr::Kit& k) { e (k.pads[static_cast<size_t> (pad)]); });
    }

    void MrDrummerView::editPadLive (const juce::String& key, const PadEdit& e)
    {
        if (kit() == nullptr || refreshing)
            return;
        const auto fullKey = juce::String (pad) + " " + key;
        if (gestureKey != fullKey)
        {
            commitGesture();
            studio.checkpoint();
            gestureKey = fullKey;
        }
        auto& k = *studio.project().findInstrument (instrumentId)->drummer;
        e (k.pads[static_cast<size_t> (pad)]);
        studio.player().updateDrummerLive (instrumentId, k);
        uncommitted = true;
        lastTurn = juce::Time::getMillisecondCounter();
        updateTimer();
        refresh();
    }

    void MrDrummerView::endGesture()
    {
        dragging = false;
        commitGesture();
    }

    void MrDrummerView::commitGesture()
    {
        gestureKey.clear();
        if (std::exchange (uncommitted, false))
        {
            const juce::ScopedValueSetter<bool> guard (committing, true);
            studio.changed();
        }
    }

    void MrDrummerView::projectChanged()
    {
        if (! committing)
        {
            // Undo, a new song or another view: this edit is over, and must not be pushed again.
            gestureKey.clear();
            uncommitted = false;
        }
        refresh();
    }

    void MrDrummerView::selectionChanged() { refresh(); }
    void MrDrummerView::transportChanged()
    {
        play.setIcon (studio.isPlaying() ? icons::stop() : icons::play());
    }

    void MrDrummerView::refresh()
    {
        const auto* k = kit();
        const auto* p = currentPad();
        if (k == nullptr || p == nullptr)
            return;
        const juce::ScopedValueSetter<bool> guard (refreshing, true);
        const auto tint = padColour (*p);
        layer = juce::jlimit (0, std::max (0, static_cast<int> (p->layers.size()) - 1), layer);

        kitButton.setButtonText (utf8 (k->name));
        const auto notes = dr::notesOf (*k);
        juce::String layoutName ("Your own");
        for (const auto& l : dr::noteLayouts())
            if (dr::layoutNotes (l.id) == notes)
                layoutName = l.name;
        notesButton.setButtonText ("Notes: " + layoutName);
        const auto* pattern = studio.project().findPattern (studio.selectedPattern());
        beatButton.setButtonText (pattern != nullptr ? "Beats: " + utf8 (pattern->name) : juce::String ("Beats"));
        learnButton.setButtonText (isLearning() ? "Done" : "Learn pads");
        bankPick.setSelected (bankIndex);

        if (! padName.isBeingEdited())
            padName.setText (p->layers.empty() ? "Pad " + juce::String (pad + 1) : utf8 (p->name), juce::dontSendNotification);
        volumeDial->setValue (p->volume);
        panDial->setValue (p->pan);
        pitchDial->setValue (p->pitch);
        muteButton.setToggleState (p->muted, juce::dontSendNotification);
        soloButton.setToggleState (p->solo, juce::dontSendNotification);
        scaleSwitch.setToggleState (p->scaleVolume, juce::dontSendNotification);
        noteButton.setButtonText ("Note " + noteText (p->note));
        const auto& mixer = studio.project().mixer;
        outputButton.setButtonText (p->output >= 0 && p->output < static_cast<int> (mixer.size())
                                        ? "To " + (p->output == 0 ? juce::String ("Master") : utf8 (mixer[static_cast<size_t> (p->output)].name))
                                        : juce::String ("To the kit's channel"));
        cutNumber.setValue (p->cut);
        cutByNumber.setValue (p->cutBy);

        const auto count = static_cast<int> (p->layers.size());
        removeButton.setEnabled (count > 0);
        reverseButton.setEnabled (count > 0);
        upButton.setEnabled (layer > 0);
        downButton.setEnabled (layer + 1 < count);
        spreadButton.setEnabled (count > 1);
        addButton.setEnabled (count < dr::maxLayers);
        reverseButton.setToggleState (count > 0 && p->layers[static_cast<size_t> (layer)].reverse, juce::dontSendNotification);
        lockButton.setToggleState (p->lockLayers, juce::dontSendNotification);
        playMode.setSelectedId (static_cast<int> (p->layerPlay) + 1, juce::dontSendNotification);
        if (static_cast<int> (rows.size()) != count)
            rebuildRows();
        for (int i = 0; i < count; ++i)
            rows[static_cast<size_t> (i)]->set (p->layers[static_cast<size_t> (i)], tint, i == layer);

        if (count > 0)
        {
            const auto& l = p->layers[static_cast<size_t> (layer)];
            wave->set (l.file.empty() ? utf8 (p->name) + ": " + layerName (l) : juce::File::createFileWithoutCheckingPath (utf8 (l.file)).getFileName(),
                       soundOf (l), l.reverse, tint);
        }
        else
            wave->set ({}, nullptr, false, tint);

        const auto& e = panEnvelope ? p->panEnv : p->volumeEnv;
        envelopePick.setSelected (panEnvelope ? 1 : 0);
        envelopeSwitch.setToggleState (e.on, juce::dontSendNotification);
        envelope->set (e, panEnvelope, tint);
        attackNumber.setValue (e.attack * 1000.0);
        decayNumber.setValue (e.decay * 1000.0);
        sustainNumber.setValue (e.sustain * 100.0);
        releaseNumber.setValue (e.release * 1000.0);
        amountNumber.setValue (e.amount * 100.0);
        amountNumber.setVisible (panEnvelope);
        for (auto* n : { &attackNumber, &decayNumber, &sustainNumber, &releaseNumber, &amountNumber })
        {
            n->setEnabled (e.on);
            n->setAlpha (e.on ? 1.0f : 0.55f);
        }
        repaint();
    }

    void MrDrummerView::rebuildRows()
    {
        rows.clear();
        const auto* p = currentPad();
        const auto count = p != nullptr ? static_cast<int> (p->layers.size()) : 0;
        for (int i = 0; i < count; ++i)
            rowsHolder.addAndMakeVisible (*rows.emplace_back (std::make_unique<LayerRow> (*this, i)));
        resized();
    }

    void MrDrummerView::selectPad (int index)
    {
        index = juce::jlimit (0, dr::padCount - 1, index);
        if (index != pad)
        {
            endGesture();
            pad = index;
            layer = 0;
        }
        bankIndex = pad / dr::padsPerBank;
        refresh();
    }

    void MrDrummerView::selectLayer (int index)
    {
        if (index != layer)
        {
            layer = index;
            refresh();
        }
    }

    void MrDrummerView::setBank (int b)
    {
        selectPad (juce::jlimit (0, dr::bankCount - 1, b) * dr::padsPerBank + pad % dr::padsPerBank);
    }

    void MrDrummerView::playPad (int index, int velocity, bool on)
    {
        releasePad();
        const auto* k = kit();
        if (k == nullptr || ! on || index < 0)
            return;
        soundingPad = index;
        soundingNote = k->pads[static_cast<size_t> (index)].note;
        studio.player().previewNote (instrumentId, soundingNote, static_cast<float> (velocity) / 127.0f, true);
    }

    void MrDrummerView::releasePad()
    {
        if (std::exchange (soundingPad, -1) >= 0)
            studio.player().previewNote (instrumentId, soundingNote, 0.0f, false);
    }

    void MrDrummerView::setStatus (const juce::String& s)
    {
        status = s;
        repaint (statusArea);
    }

    // Kits ---------------------------------------------------------------------------
    juce::File MrDrummerView::kitsFolder() const { return studio.presetsFolder().getChildFile (instrumentBrand::drummer); }

    void MrDrummerView::loadStarterKit (const juce::String& id)
    {
        editKit ([&] (dr::Kit& k) { dr::changeSounds (k, dr::makeKit (id.toStdString())); });
        if (const auto* k = kit())
            setStatus (utf8 (k->name) + " loaded. Your pad notes are unchanged.");
    }

    void MrDrummerView::stepKit (int delta)
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        const auto& all = dr::kitPresets();
        const auto n = static_cast<int> (all.size());
        const auto it = std::find_if (all.begin(), all.end(), [&] (const dr::KitPreset& p) { return k->preset == p.id; });
        const auto next = it == all.end() ? 0 : (static_cast<int> (it - all.begin()) + delta + n) % n;
        loadStarterKit (all[static_cast<size_t> (next)].id);
    }

    void MrDrummerView::loadKitFile (const juce::File& file)
    {
        juce::String error;
        const auto loaded = drummerFile::load (file, error);
        if (! loaded)
        {
            setStatus (error);
            return;
        }
        editKit ([&] (dr::Kit&) { (void) dr::loadKit (studio.project(), instrumentId, *loaded); });
        setStatus (file.getFileNameWithoutExtension() + " loaded. Your pad notes are unchanged.");
    }

    void MrDrummerView::saveKitFile (const juce::File& file)
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        const auto target = file.withFileExtension (drummerFile::extension);
        const auto r = drummerFile::save (*k, target);
        setStatus (r.failed() ? utf8 (r.message()) : "Kit saved as " + target.getFileName());
    }

    void MrDrummerView::loadPadSound (const juce::String& presetId, int source)
    {
        const auto from = dr::makeKit (presetId.toStdString());
        const auto* k = kit();
        if (k == nullptr || source < 0 || source >= static_cast<int> (from.pads.size()))
            return;
        const auto& s = from.pads[static_cast<size_t> (source)];
        const auto same = [&] (const dr::Pad& p) { return p.part == s.part && p.name == s.name && ! p.layers.empty(); };
        const auto there = std::find_if (k->pads.begin(), k->pads.end(), same);
        const auto other = there == k->pads.end() || same (k->pads[static_cast<size_t> (pad)]) ? -1 : static_cast<int> (there - k->pads.begin());
        layer = 0;
        editKit ([&] (dr::Kit& edited)
        {
            if (other >= 0)
                (void) dr::swapPads (studio.project(), instrumentId, pad, other);
            auto& p = edited.pads[static_cast<size_t> (pad)];
            p.name = s.name;
            p.part = s.part;
            p.colour = s.colour;
            p.layers = s.layers;
        });
        if (other >= 0)
            setStatus (utf8 (s.name) + " was on pad " + juce::String (other + 1) + ", so the two pads traded places. Your beats keep their drums.");
    }

    void MrDrummerView::swapPads (int from, int to)
    {
        const auto* k = kit();
        if (k == nullptr || from == to || ! juce::isPositiveAndBelow (from, dr::padCount) || ! juce::isPositiveAndBelow (to, dr::padCount))
            return;
        editKit ([&] (dr::Kit&) { (void) dr::swapPads (studio.project(), instrumentId, from, to); });
        selectPad (to);
        const auto& pads = kit()->pads;
        const auto placed = [&] (int i) { return utf8 (pads[static_cast<size_t> (i)].name) + " is on pad " + juce::String (i + 1); };
        setStatus (placed (to) + " and " + placed (from) + ". Your beats keep their drums.");
    }

    void MrDrummerView::copyPadSound (int from)
    {
        if (kit() == nullptr || from == pad || ! juce::isPositiveAndBelow (from, dr::padCount))
            return;
        layer = 0;
        editKit ([&] (dr::Kit& k)
        {
            auto& p = k.pads[static_cast<size_t> (pad)];
            const auto note = p.note;
            p = k.pads[static_cast<size_t> (from)];
            p.note = note;
        });
    }

    void MrDrummerView::addSamplesTo (int index, const juce::Array<juce::File>& files, bool replace)
    {
        std::vector<std::string> paths;
        for (const auto& f : files)
            if (isAudioFile (f))
                paths.push_back (f.getFullPathName().toStdString());
        if (paths.empty() || index < 0)
            return;
        selectPad (index);
        const auto* p = currentPad();
        if (p == nullptr)
            return;
        const auto before = p->layers.size();
        const bool rename = replace || std::all_of (p->layers.begin(), p->layers.end(), [] (const dr::Layer& l) { return l.file.empty(); });
        editPad ([&] (dr::Pad& edited)
        {
            dr::addSamples (edited, paths, replace);
            if (rename)
                edited.name = files.getFirst().getFileNameWithoutExtension().substring (0, 40).toStdString();
        });
        const auto after = currentPad()->layers.size();
        selectLayer (rename ? 0 : static_cast<int> (std::min (before, after - 1)));
        setStatus (juce::String (static_cast<int> (paths.size())) + (paths.size() == 1 ? " sample" : " samples") + " put on pad " + juce::String (index + 1)
                   + (after == static_cast<size_t> (dr::maxLayers) ? ". The pad is full at 16 layers" : ""));
    }

    void MrDrummerView::chooseSamples()
    {
        chooser = std::make_unique<juce::FileChooser> ("Add samples to this pad", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [safe = SafePointer<MrDrummerView> (this)] (const juce::FileChooser& c)
                              {
                                  if (safe != nullptr)
                                      safe->addSamplesTo (safe->pad, c.getResults(), false);
                              });
    }

    // Beats --------------------------------------------------------------------------
    std::optional<MrDrummerView::MidiBeat> MrDrummerView::readMidiBeat (const juce::File& file, juce::String& error)
    {
        juce::MidiFile midi;
        juce::FileInputStream in (file);
        if (! in.openedOk() || in.getTotalLength() > 4 * 1024 * 1024 || ! midi.readFrom (in) || midi.getTimeFormat() <= 0)
        {
            error = "Cannot read " + file.getFileName();
            return std::nullopt;
        }
        const auto ppq = static_cast<double> (midi.getTimeFormat());
        bool hasDrumChannel = false;
        for (int t = 0; t < midi.getNumTracks(); ++t)
            for (const auto* e : *midi.getTrack (t))
                hasDrumChannel = hasDrumChannel || (e->message.isNoteOn() && e->message.getChannel() == 10);

        MidiBeat beat;
        double last = 0.0;
        for (int t = 0; t < midi.getNumTracks(); ++t)
        {
            auto track = *midi.getTrack (t);
            track.updateMatchedPairs();
            for (const auto* e : track)
            {
                const auto& m = e->message;
                if (! m.isNoteOn() || (hasDrumChannel && m.getChannel() != 10))
                    continue;
                dr::Hit h;
                h.part = dr::partForGmNote (m.getNoteNumber());
                if (h.part.empty())
                    continue;
                h.beat = m.getTimeStamp() / ppq;
                h.length = e->noteOffObject != nullptr ? std::max (1.0 / 32.0, (e->noteOffObject->message.getTimeStamp() - m.getTimeStamp()) / ppq) : 0.25;
                h.velocity = m.getVelocity();
                last = std::max (last, h.beat);
                beat.hits.push_back (h);
            }
        }
        if (beat.hits.empty())
        {
            error = file.getFileName() + " has no General MIDI drum notes";
            return std::nullopt;
        }
        const auto bars = std::floor (last / 4.0 + 1.0e-6) + 1.0;
        beat.steps = static_cast<int> (std::min (static_cast<double> (model::maxPatternSteps), bars * 16.0));
        return beat;
    }

    void MrDrummerView::writeBeat (const juce::String& id)
    {
        const auto* beat = dr::findBeat (id.toStdString());
        if (beat == nullptr)
            return;
        int steps = 16;
        const auto hits = dr::hitsOf (*beat, steps);
        writeHitsNamed (hits, steps, beat->name);
    }

    void MrDrummerView::writeMidiBeat (const juce::File& file)
    {
        juce::String error;
        if (const auto beat = readMidiBeat (file, error))
            writeHitsNamed (beat->hits, beat->steps, file.getFileNameWithoutExtension());
        else
            setStatus (error);
    }

    void MrDrummerView::writeHitsNamed (const std::vector<dr::Hit>& hits, int steps, const juce::String& name)
    {
        if (kit() == nullptr)
            return;
        commitGesture();
        studio.checkpoint();
        auto& song = studio.project();
        auto pattern = studio.selectedPattern();
        if (song.findPattern (pattern) == nullptr)
            pattern = song.addPattern (name.toStdString());
        (void) model::patterns::addMember (song, pattern, instrumentId);
        const auto written = dr::writeHits (song, pattern, instrumentId, hits, steps);
        const auto patternName = utf8 (song.findPattern (pattern)->name);
        studio.changed();
        if (studio.selectedPattern() != pattern)
            studio.selectPattern (pattern);
        setStatus (name + ": " + juce::String (written) + " notes written to " + patternName + ". Undo brings back what was there.");
    }

    // Pad notes ----------------------------------------------------------------------
    void MrDrummerView::setLayout (const juce::String& id)
    {
        const auto notes = dr::layoutNotes (id.toStdString());
        if (notes.empty() || kit() == nullptr)
            return;
        editKit ([&] (dr::Kit&) { (void) dr::setPadNotes (studio.project(), instrumentId, notes); });
        setStatus ("Pad notes changed. Beats you already made keep their sounds.");
    }

    void MrDrummerView::startLearn (int first, int count)
    {
        endGesture();
        learned.clear();
        learnFirst = juce::jlimit (0, dr::padCount - 1, first);
        learnCount = juce::jlimit (1, dr::padCount - learnFirst, count);
        midiSeen = studio.engine().midiMonitor().count();
        selectPad (learnFirst);
        setStatus (count == 1 ? "Tap the pad on your controller that should play this pad."
                              : "Tap your controller's pads once each, from the bottom left to the top right. With 8 pads, switch its bank after pad 8. Press Done to stop early.");
        updateTimer();
    }

    void MrDrummerView::finishLearn (bool keep)
    {
        if (! isLearning())
            return;
        const auto notes = std::exchange (learned, {});
        learnCount = 0;
        if (keep && ! notes.empty() && kit() != nullptr)
        {
            editKit ([&] (dr::Kit& k) { (void) dr::setPadNotes (studio.project(), instrumentId, dr::learnNotes (k, learnFirst, notes)); });
            setStatus (juce::String (static_cast<int> (notes.size())) + (notes.size() == 1 ? " pad" : " pads") + " learned. Beats you already made keep their sounds.");
        }
        else
            setStatus ("Learn stopped. Nothing changed.");
        refresh();
    }

    void MrDrummerView::controllerNote (int note)
    {
        const auto* k = kit();
        if (k == nullptr || note < 0 || note > 127)
            return;
        if (! isLearning())
        {
            const auto index = dr::padForNote (*k, note);
            if (index < 0)
                setStatus ("Your controller sent note " + noteText (note) + ", which no pad uses. Press Learn pads, or pick your controller under Notes.");
            else
                setStatus ("Note " + noteText (note) + ": pad " + juce::String (index + 1) + ", " + utf8 (k->pads[static_cast<size_t> (index)].name));
            return;
        }
        if (std::find (learned.begin(), learned.end(), note) != learned.end())
        {
            setStatus ("That pad is already learned. Tap the next one.");
            return;
        }
        learned.push_back (note);
        if (static_cast<int> (learned.size()) >= learnCount)
        {
            finishLearn (true);
            return;
        }
        const auto next = learnFirst + static_cast<int> (learned.size());
        setStatus ("Learned " + noteText (note) + ". Now tap pad " + juce::String (next + 1) + " of " + juce::String (learnFirst + learnCount) + ".");
        selectPad (next);
    }

    // Menus --------------------------------------------------------------------------
    void MrDrummerView::showMenu (juce::PopupMenu& m, juce::Component& target, std::function<void (int)> pick)
    {
        endGesture();
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target).withDeletionCheck (*this),
                         [safe = SafePointer<MrDrummerView> (this), pick = std::move (pick)] (int r)
                         {
                             if (safe != nullptr && r > 0)
                                 pick (r);
                         });
    }

    void MrDrummerView::showKitMenu()
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        juce::PopupMenu m;
        m.addSectionHeader ("Starter kits");
        const auto& presets = dr::kitPresets();
        for (size_t i = 0; i < presets.size(); ++i)
            m.addItem (static_cast<int> (i) + 1, juce::String (presets[i].name) + ": " + presets[i].description, true, k->preset == presets[i].id);
        auto files = kitsFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + drummerFile::extension);
        files.sort();
        if (! files.isEmpty())
            m.addSectionHeader ("Your kits");
        for (int i = 0; i < files.size(); ++i)
            m.addItem (100 + i, files[i].getFileNameWithoutExtension());
        m.addSeparator();
        m.addItem (50, "Open a kit...");
        m.addItem (51, "Save this kit...");
        showMenu (m, kitButton, [this, files] (int r)
        {
            const auto& all = dr::kitPresets();
            if (r <= static_cast<int> (all.size()))
                loadStarterKit (all[static_cast<size_t> (r - 1)].id);
            else if (r >= 100)
                loadKitFile (files[r - 100]);
            else
            {
                const bool saving = r == 51;
                (void) kitsFolder().createDirectory();
                chooser = std::make_unique<juce::FileChooser> (saving ? "Save this kit" : "Open a kit", saving ? kitsFolder().getChildFile ("My kit" + juce::String (drummerFile::extension)) : kitsFolder(),
                                                               juce::String ("*") + drummerFile::extension);
                const auto flags = juce::FileBrowserComponent::canSelectFiles
                                   | (saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting : juce::FileBrowserComponent::openMode);
                chooser->launchAsync (flags, [safe = SafePointer<MrDrummerView> (this), saving] (const juce::FileChooser& c)
                {
                    if (safe == nullptr || c.getResult() == juce::File())
                        return;
                    if (saving)
                        safe->saveKitFile (c.getResult());
                    else
                        safe->loadKitFile (c.getResult());
                });
            }
        });
    }

    void MrDrummerView::showBeatMenu()
    {
        juce::PopupMenu m;
        const auto& beats = dr::beats();
        std::vector<std::pair<juce::String, juce::PopupMenu>> families;
        for (size_t i = 0; i < beats.size(); ++i)
        {
            const juce::String family (beats[i].family);
            auto it = std::find_if (families.begin(), families.end(), [&] (const auto& f) { return f.first == family; });
            if (it == families.end())
                it = families.insert (families.end(), { family, {} });
            it->second.addItem (static_cast<int> (i) + 1, juce::String (beats[i].name) + "  (around " + juce::String (beats[i].bpm) + " BPM)");
        }
        for (const auto& [name, menu] : families)
            m.addSubMenu (name, menu);
        m.addSeparator();
        m.addItem (1000, "From a MIDI file...");
        showMenu (m, beatButton, [this] (int r)
        {
            if (r < 1000)
                writeBeat (dr::beats()[static_cast<size_t> (r - 1)].id);
            else
            {
                chooser = std::make_unique<juce::FileChooser> ("Open a MIDI drum beat", juce::File(), "*.mid;*.midi");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                      [safe = SafePointer<MrDrummerView> (this)] (const juce::FileChooser& c)
                                      {
                                          if (safe != nullptr && c.getResult().existsAsFile())
                                              safe->writeMidiBeat (c.getResult());
                                      });
            }
        });
    }

    void MrDrummerView::showNotesMenu()
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        juce::PopupMenu m;
        m.addSectionHeader ("Which notes your pads send");
        const auto& layouts = dr::noteLayouts();
        const auto notes = dr::notesOf (*k);
        for (size_t i = 0; i < layouts.size(); ++i)
            m.addItem (static_cast<int> (i) + 1, layouts[i].name, true, dr::layoutNotes (layouts[i].id) == notes);
        m.addSeparator();
        m.addItem (100, "Learn 8 pads, from the picked pad on");
        m.addItem (101, juce::String ("Learn all 16 pads of bank ") + (bankIndex == 0 ? "A" : "B"));
        showMenu (m, notesButton, [this] (int r)
        {
            if (r == 100)
                startLearn (pad, 8);
            else if (r == 101)
                startLearn (bankIndex * dr::padsPerBank, dr::padsPerBank);
            else
                setLayout (dr::noteLayouts()[static_cast<size_t> (r - 1)].id);
        });
    }

    void MrDrummerView::showPadNoteMenu()
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        juce::PopupMenu m;
        m.addItem (1000, "Learn: tap a pad on your controller");
        m.addSeparator();
        for (int octave = 0; octave < 11; ++octave)
        {
            juce::PopupMenu sub;
            bool here = false;
            for (int note = octave * 12; note < std::min (128, octave * 12 + 12); ++note)
            {
                const auto user = dr::padForNote (*k, note);
                const bool mine = k->pads[static_cast<size_t> (pad)].note == note;
                here = here || mine;
                sub.addItem (note + 1, noteText (note) + (user >= 0 && ! mine ? "  (swaps with pad " + juce::String (user + 1) + ")" : juce::String()), true, mine);
            }
            m.addSubMenu ("Octave " + juce::String (octave), sub, true, nullptr, here);
        }
        showMenu (m, noteButton, [this] (int r)
        {
            if (r == 1000)
                startLearn (pad, 1);
            else
                editKit ([&] (dr::Kit& edited) { (void) dr::setPadNotes (studio.project(), instrumentId, dr::learnNotes (edited, pad, { r - 1 })); });
        });
    }

    void MrDrummerView::showOutputMenu()
    {
        const auto* p = currentPad();
        if (p == nullptr)
            return;
        juce::PopupMenu m;
        m.addItem (1, "The kit's own channel", true, p->output < 0);
        const auto& mixer = studio.project().mixer;
        for (size_t c = 0; c < mixer.size(); ++c)
            m.addItem (static_cast<int> (c) + 2, c == 0 ? juce::String ("Master") : juce::String (static_cast<int> (c)) + "  " + utf8 (mixer[c].name), true,
                       p->output == static_cast<int> (c));
        showMenu (m, outputButton, [this] (int r) { editPad ([r] (dr::Pad& edited) { edited.output = r - 2; }); });
    }

    void MrDrummerView::showSoundMenu()
    {
        const auto* k = kit();
        if (k == nullptr)
            return;
        juce::PopupMenu m, swap, copy;
        for (int i = 0; i < dr::padCount; ++i)
        {
            const auto& p = k->pads[static_cast<size_t> (i)];
            const auto text = "Pad " + juce::String (i + 1) + (p.layers.empty() ? juce::String (" (empty)") : ", " + utf8 (p.name));
            swap.addItem (6000 + i, text, i != pad);
            copy.addItem (7000 + i, text, i != pad && ! p.layers.empty());
        }
        m.addSubMenu ("Swap with", swap);
        m.addSubMenu ("Copy from", copy);
        m.addSeparator();
        const auto& presets = dr::kitPresets();
        for (size_t i = 0; i < presets.size(); ++i)
        {
            const auto source = dr::makeKit (presets[i].id);
            juce::PopupMenu sub;
            for (size_t s = 0; s < source.pads.size(); ++s)
                if (! source.pads[s].layers.empty())
                    sub.addItem (static_cast<int> (i * 100 + s) + 1, utf8 (source.pads[s].name));
            if (sub.getNumItems() > 0)
                m.addSubMenu (presets[i].name, sub);
        }
        m.addSeparator();
        m.addItem (5000, "Empty this pad", currentPad() != nullptr && ! currentPad()->layers.empty());
        showMenu (m, soundButton, [this] (int r)
        {
            if (r >= 7000)
                copyPadSound (r - 7000);
            else if (r >= 6000)
                swapPads (pad, r - 6000);
            else if (r == 5000)
                editPad ([i = pad] (dr::Pad& p) { p = dr::emptyPad (i, p.note); });
            else
                loadPadSound (dr::kitPresets()[static_cast<size_t> ((r - 1) / 100)].id, (r - 1) % 100);
        });
    }

    // Drops --------------------------------------------------------------------------
    void MrDrummerView::setDropPad (int index)
    {
        if (dropPad != index)
        {
            dropPad = index;
            grid->repaint();
        }
    }

    bool MrDrummerView::isInterestedInDragSource (const SourceDetails& d) { return drag::kindOf (d.description) == "audio"; }
    void MrDrummerView::itemDragMove (const SourceDetails& d)
    {
        const auto over = grid->padAt (grid->getLocalPoint (this, d.localPosition));
        setDropPad (over >= 0 ? over : pad);
    }
    void MrDrummerView::itemDropped (const SourceDetails& d)
    {
        const auto to = std::exchange (dropPad, -1);
        addSamplesTo (to >= 0 ? to : pad, { juce::File (drag::payloadOf (d.description)) }, false);
    }

    bool MrDrummerView::isInterestedInFileDrag (const juce::StringArray& files)
    {
        return std::any_of (files.begin(), files.end(), [] (const juce::String& f)
        {
            const juce::File file (f);
            return isAudioFile (file) || file.hasFileExtension ("mid;midi") || file.hasFileExtension (drummerFile::extension);
        });
    }
    void MrDrummerView::fileDragMove (const juce::StringArray& files, int x, int y)
    {
        if (! isAudioFile (juce::File (files[0])))
            return;
        const auto over = grid->padAt (grid->getLocalPoint (this, juce::Point<int> (x, y)));
        setDropPad (over >= 0 ? over : pad);
    }
    void MrDrummerView::filesDropped (const juce::StringArray& files, int x, int y)
    {
        setDropPad (-1);
        const juce::File first (files[0]);
        if (first.hasFileExtension ("mid;midi"))
        {
            writeMidiBeat (first);
            return;
        }
        if (first.hasFileExtension (drummerFile::extension))
        {
            loadKitFile (first);
            return;
        }
        juce::Array<juce::File> samples;
        for (const auto& f : files)
            samples.add (juce::File (f));
        const auto over = grid->padAt (grid->getLocalPoint (this, juce::Point<int> (x, y)));
        addSamplesTo (over >= 0 ? over : pad, samples, false);
    }

    // Time ---------------------------------------------------------------------------
    void MrDrummerView::updateTimer()
    {
        if (isShowing() || uncommitted)
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
            stopTimer();
    }
    void MrDrummerView::visibilityChanged()
    {
        if (! isShowing())
        {
            releasePad();
            endGesture();
            finishLearn (false);
        }
        updateTimer();
    }
    void MrDrummerView::parentHierarchyChanged() { visibilityChanged(); }

    void MrDrummerView::timerCallback()
    {
        // Wheel turns and arrow keys have no end of their own: a pause ends them.
        if (uncommitted && ! dragging && juce::Time::getMillisecondCounter() - lastTurn > static_cast<juce::uint32> (wheelPauseMs))
            commitGesture();
        const auto& monitor = studio.engine().midiMonitor();
        if (monitor.count() != midiSeen)
            for (const auto& e : monitor.since (std::exchange (midiSeen, monitor.count())))
                if (e.message.isNoteOn())
                    controllerNote (e.message.getNoteNumber());
        grid->update (studio.player().drummerHits (instrumentId));
        updateTimer();
    }

    // Layout and drawing -------------------------------------------------------------
    void MrDrummerView::resized()
    {
        constexpr int gap = 16, line = size::controlHeight;
        auto r = getLocalBounds();
        headerArea = r.removeFromTop (52);
        statusArea = r.removeFromBottom (32).reduced (gap, 0);
        auto head = headerArea.reduced (gap, 12);
        head.removeFromLeft (142);   // the title
        prevKit.setBounds (head.removeFromLeft (line));
        kitButton.setBounds (head.removeFromLeft (184).reduced (4, 0));
        nextKit.setBounds (head.removeFromLeft (line));
        head.removeFromLeft (gap);
        beatButton.setBounds (head.removeFromLeft (190));
        head.removeFromLeft (4);
        play.setBounds (head.removeFromLeft (line));
        learnButton.setBounds (head.removeFromRight (96));
        head.removeFromRight (8);
        notesButton.setBounds (head.removeFromRight (std::min (264, head.getWidth() - 8)));

        r.reduce (gap, gap);
        padsArea = r.removeFromLeft (juce::jlimit (400, 560, r.getWidth() * 42 / 100));
        auto pads = padsArea;
        bankPick.setBounds (pads.removeFromTop (line).removeFromLeft (180));
        pads.removeFromTop (8);
        grid->setBounds (pads);

        r.removeFromLeft (gap + 8);
        // The picked pad
        padArea = r.removeFromTop (108);
        auto a = padArea;
        auto dials = a.removeFromLeft (3 * 72);
        for (auto* d : { volumeDial.get(), panDial.get(), pitchDial.get() })
            d->setBounds (dials.removeFromLeft (72).withTrimmedTop (line + 8));
        padName.setBounds (padArea.withWidth (3 * 72).withHeight (line));
        a.removeFromLeft (12);
        auto top = a.removeFromTop (line);
        muteButton.setBounds (top.removeFromLeft (line));
        top.removeFromLeft (4);
        soloButton.setBounds (top.removeFromLeft (line));
        top.removeFromLeft (8);
        scaleSwitch.setBounds (top.removeFromLeft (168));
        top.removeFromLeft (8);
        soundButton.setBounds (top);
        a.removeFromTop (12);
        auto low = a.removeFromTop (40);
        cutNumber.setBounds (low.removeFromLeft (64));
        low.removeFromLeft (4);
        cutByNumber.setBounds (low.removeFromLeft (64));
        low.removeFromLeft (8);
        noteButton.setBounds (low.removeFromLeft (low.getWidth() * 42 / 100).withSizeKeepingCentre (low.getWidth() * 42 / 58, line));
        low.removeFromLeft (4);
        outputButton.setBounds (low.withSizeKeepingCentre (low.getWidth(), line));

        r.removeFromTop (12);
        // Sample and envelope, from the bottom up
        envelopeArea = r.removeFromBottom (174);
        auto e = envelopeArea.withTrimmedTop (8);
        auto pick = e.removeFromTop (line);
        envelopePick.setBounds (pick.removeFromRight (160));
        pick.removeFromRight (8);
        envelopeSwitch.setBounds (pick.removeFromRight (76));
        e.removeFromTop (8);
        auto numbers = e.removeFromBottom (40);
        e.removeFromBottom (8);
        envelope->setBounds (e);
        const auto shown = panEnvelope ? 5 : 4;
        const auto width = (numbers.getWidth() - (shown - 1) * 8) / shown;
        for (auto* n : { &attackNumber, &decayNumber, &sustainNumber, &releaseNumber, &amountNumber })
        {
            n->setBounds (numbers.removeFromLeft (width));
            numbers.removeFromLeft (8);
        }
        waveArea = r.removeFromBottom (88);
        wave->setBounds (waveArea.withTrimmedTop (8));

        // Layers
        layersArea = r;
        auto l = layersArea.withTrimmedTop (8);
        auto bar = l.removeFromTop (line);
        const auto place = [&bar] (juce::Component& c, int w) { c.setBounds (bar.removeFromLeft (w)); bar.removeFromLeft (4); };
        place (addButton, 92);
        place (removeButton, 58);
        place (upButton, 38);
        place (downButton, 50);
        place (reverseButton, 66);
        place (spreadButton, 98);
        place (lockButton, 42);
        playMode.setBounds (bar.withWidth (std::min (160, bar.getWidth())));
        l.removeFromTop (4);
        auto heading = l.removeFromTop (headingHeight);
        const auto bars = rowsView.getScrollBarThickness();
        strip->setBounds (heading.withTrimmedLeft (nameWidth + 3 * dialWidth + miniWaveWidth + 4).withTrimmedRight (bars + 4));
        rowsView.setBounds (l);
        rowsHolder.setSize (std::max (0, l.getWidth() - bars), static_cast<int> (rows.size()) * rowHeight);
        for (size_t i = 0; i < rows.size(); ++i)
            rows[i]->setBounds (0, static_cast<int> (i) * rowHeight, rowsHolder.getWidth(), rowHeight);
    }

    void MrDrummerView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        g.setColour (colour::raised);
        g.fillRect (headerArea);
        g.setColour (colour::hairline);
        g.fillRect (headerArea.withTop (headerArea.getBottom() - 1));
        auto title = headerArea.reduced (16, 0);
        drawInstrumentIcon (g, model::icons::find ("kick"), title.removeFromLeft (24).toFloat().withSizeKeepingCentre (24.0f, 24.0f), colour::accent);
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::semibold));
        g.drawText (instrumentBrand::drummer, title.withTrimmedLeft (10), juce::Justification::centredLeft);

        g.setColour (colour::hairline);
        for (const auto& area : { layersArea, waveArea, envelopeArea })
            g.fillRect (area.withHeight (1));
        g.fillRect (padsArea.getRight() + 12, padsArea.getY(), 1, padsArea.getHeight());

        const auto heading = strip->getBounds();
        const auto y = heading.getY(), h = heading.getHeight(), left = layersArea.getX();
        drawHeading (g, "Layer", { left + 8, y, nameWidth, h });
        g.setFont (font (type::caption));
        int x = left + nameWidth;
        for (const auto* name : { "Vol", "Pan", "Tune" })
        {
            g.drawText (name, x, y, dialWidth, h, juce::Justification::centred);
            x += dialWidth;
        }
        drawHeading (g, "Envelope", envelopeArea.withTrimmedTop (8).withHeight (size::controlHeight));

        g.setColour (isLearning() ? colour::text : colour::textDim);
        g.setFont (font (type::label));
        g.drawText (status, statusArea, juce::Justification::centredLeft, true);
        if (const auto* p = currentPad(); p != nullptr && p->layers.empty())
        {
            g.setFont (font (type::body));
            g.drawFittedText ("This pad is empty. Drop samples on it, press Add samples, or pick a Pad sound.", rowsView.getBounds().reduced (24, 0), juce::Justification::centred, 2);
        }
    }

    void MrDrummerView::paintOverChildren (juce::Graphics& g)
    {
        if (isLearning())
        {
            g.setColour (colour::accent);
            g.fillRect (statusArea.withX (0).withWidth (4));
        }
    }

    // The window ---------------------------------------------------------------------
    namespace drummerWindow
    {
        namespace
        {
            class Window final : public juce::DocumentWindow, private Studio::Listener, private juce::AsyncUpdater
            {
            public:
                Window (Studio& s, model::Id id) : DocumentWindow ({}, colour::panel, DocumentWindow::closeButton), studio (s), instrument (id)
                {
                    setUsingNativeTitleBar (true);
                    setContentOwned (new MrDrummerView (s, id), true);
                    setResizable (true, false);
                    setResizeLimits (MrDrummerView::minWidth, MrDrummerView::minHeight, 2400, 1600);
                    setAlwaysOnTop (true);
                    studio.addListener (this);
                    projectChanged();
                }
                ~Window() override
                {
                    studio.removeListener (this);
                    cancelPendingUpdate();
                }
                void closeButtonPressed() override { triggerAsyncUpdate(); }

            private:
                void projectChanged() override
                {
                    const auto* inst = studio.project().findInstrument (instrument);
                    if (inst == nullptr || ! inst->drummer)
                        triggerAsyncUpdate();   // deleted, or another song
                    else
                        setName (utf8 (inst->name));
                }
                void handleAsyncUpdate() override;

                Studio& studio;
                model::Id instrument;
            };

            std::map<model::Id, std::unique_ptr<Window>>& windows()
            {
                static std::map<model::Id, std::unique_ptr<Window>> open;
                return open;
            }

            void Window::handleAsyncUpdate() { windows().erase (instrument); }
        }

        void open (Studio& studio, model::Id id)
        {
            const auto* inst = studio.project().findInstrument (id);
            if (inst == nullptr || ! inst->drummer)
                return;
            studio.selectInstrument (id);   // MIDI input plays the selected instrument
            auto& window = windows()[id];
            if (window == nullptr)
            {
                window = std::make_unique<Window> (studio, id);
                centreWindowOnActiveMonitor (*window, nullptr, static_cast<int> (windows().size()) - 1);
            }
            window->setVisible (true);
            window->toFront (true);
        }

        void closeAll() { windows().clear(); }
    }
}
