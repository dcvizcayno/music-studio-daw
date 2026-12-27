#include "SetupWindow.h"
#include "ThirdPartyPluginsPage.h"
#include "ShortcutsPage.h"
#include "LooksView.h"
#include "AssistantPanel.h"

#include <ms/dsp/Interpolation.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace st = setup;

    namespace
    {
        constexpr int railWidth = 220;
        constexpr int labelWidth = 168;
        constexpr int pagePadding = space::xl;
        constexpr int listRowHeight = 30;
        constexpr int maxPageWidth = 760;

        juce::String sentence (const juce::String& s)
        {
            return s.substring (0, 1).toUpperCase() + s.substring (1);
        }

        int textHeight (const juce::String& text, const juce::Font& f, int width)
        {
            if (text.isEmpty() || width <= 0)
                return 0;
            juce::AttributedString a;
            a.append (text, f, colour::text);
            a.setWordWrap (juce::AttributedString::byWord);
            juce::TextLayout layout;
            layout.createLayout (a, static_cast<float> (width));
            return static_cast<int> (std::ceil (layout.getHeight()));
        }

        /** Label text in a token colour, re-read at paint time so look changes apply. */
        class TokenLabel final : public juce::Component
        {
        public:
            TokenLabel (const juce::Colour& tokenRef, float height, Weight w = Weight::regular, bool mono = false)
                : token (&tokenRef), size (height), weight (w), monospace (mono)
            {
                setInterceptsMouseClicks (false, false);
            }
            TokenLabel (juce::Colour&&, float, Weight = Weight::regular, bool = false) = delete;

            void setText (const juce::String& t)
            {
                if (t == text)
                    return;
                text = t;
                setTitle (t);
                repaint();
                if (onTextChanged)
                    onTextChanged();
            }
            void setColourToken (const juce::Colour& tokenRef) { token = &tokenRef; warning = false; repaint(); }
            /** Text in the normal colour with a warning bar at its left: the words carry the
                meaning, so contrast never depends on the warning colour. */
            void setWarning (bool on) { token = &colour::text; warning = on; repaint(); }
            /** Multi-line text in a form row starts level with the row's label. */
            void setRowAligned (bool on) { rowAligned = on; }
            [[nodiscard]] const juce::String& getText() const noexcept { return text; }
            [[nodiscard]] juce::Font getFont() const { return monospace ? monoFont (size) : font (size, weight); }
            [[nodiscard]] int heightFor (int width) const
            {
                const int inset = warning ? 10 : 0;
                return textHeight (text, getFont(), width - inset) + (rowAligned ? 2 * topPad() : 0);
            }
            void setSingleLine (bool s) { singleLine = s; }

            void paint (juce::Graphics& g) override
            {
                auto area = getLocalBounds();
                if (warning && text.isNotEmpty())
                {
                    g.setColour (colour::warning);
                    g.fillRoundedRectangle (area.removeFromLeft (3).toFloat().reduced (0.0f, 2.0f), 1.5f);
                    area.removeFromLeft (7);
                }
                g.setColour (*token);
                g.setFont (getFont());
                if (singleLine)
                    g.drawText (text, area, juce::Justification::centredLeft, true);
                else
                    g.drawFittedText (text, rowAligned ? area.withTrimmedTop (topPad()) : area, juce::Justification::topLeft, 40, 1.0f);
            }

            std::function<void()> onTextChanged;

        private:
            const juce::Colour* token;
            float size;
            Weight weight;
            bool monospace;
            bool singleLine = false, warning = false, rowAligned = false;
            juce::String text;

            [[nodiscard]] int topPad() const { return std::max (0, (size::controlHeight - juce::roundToInt (getFont().getHeight())) / 2); }
        };

        /** A plain holder that lays its children out through a callback. */
        struct Holder final : juce::Component
        {
            std::function<void()> onResize;
            void resized() override { if (onResize) onResize(); }
        };

        /** A small round light: on for a moment after activity. */
        class ActivityLight final : public juce::Component
        {
        public:
            ActivityLight() { setInterceptsMouseClicks (false, false); }
            void setLit (bool on)
            {
                if (on != lit)
                {
                    lit = on;
                    repaint();
                }
            }
            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (8.0f, 8.0f);
                g.setColour (lit ? colour::success : colour::control);
                g.fillEllipse (r);
                g.setColour (lit ? colour::success : colour::lineStrong);
                g.drawEllipse (r, 1.0f);
            }
        private:
            bool lit = false;
        };

        // ------------------------------------------------------------------ form layout
        /** A page laid out as a form: page title, sections, label + control rows and hints. */
        class FormPage : public juce::Component
        {
        public:
            FormPage (const juce::String& titleText, const juce::String& introText)
                : title (titleText), intro (colour::textDim, type::body)
            {
                intro.setText (introText);
                addAndMakeVisible (intro);
            }

            /** Lays the page out at `width` and returns its height. */
            int layout (int width)
            {
                int y = pagePadding;
                const int inner = width - 2 * pagePadding;
                y += 34;   // the title
                const auto introHeight = intro.heightFor (inner);
                intro.setBounds (pagePadding, y, inner, introHeight);
                y += introHeight + space::lg;

                sectionTops.clear();
                auto previous = Item::Kind::section;
                for (auto& item : items)
                {
                    if (! item.visible())
                        continue;
                    const auto before = previous;
                    previous = item.kind;
                    switch (item.kind)
                    {
                        case Item::Kind::section:
                            y += space::md;
                            sectionTops.push_back ({ y, item.text });
                            y += 28 + space::xs;
                            break;
                        case Item::Kind::row:
                        {
                            const int h = item.heightFor ? item.heightFor (inner) : item.height;
                            if (item.label != nullptr)
                                item.label->setBounds (pagePadding, y, labelWidth - space::sm, size::controlHeight);
                            auto right = juce::Rectangle<int> (pagePadding + labelWidth, y, inner - labelWidth, h);
                            if (item.trailing != nullptr && item.trailing->isVisible())
                                item.trailing->setBounds (right.removeFromRight (item.trailingWidth).withHeight (size::controlHeight));
                            if (item.trailing != nullptr)
                                right.removeFromRight (space::sm);
                            item.control->setBounds (right);
                            y += h + space::sm;
                            break;
                        }
                        case Item::Kind::hint:
                        {
                            auto* hint = static_cast<TokenLabel*> (item.control);
                            const int left = item.indented ? pagePadding + labelWidth : pagePadding;
                            const int w = inner - (left - pagePadding);
                            const int h = hint->heightFor (w);
                            hint->setBounds (left, before == Item::Kind::row ? y - space::xs : y, w, h);
                            y += h + space::sm;
                            break;
                        }
                        case Item::Kind::full:
                        {
                            const int h = item.heightFor ? item.heightFor (inner) : item.height;
                            item.control->setBounds (pagePadding, y, inner, h);
                            y += h + space::sm;
                            break;
                        }
                    }
                }
                return y + pagePadding;
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                const int inner = getWidth() - 2 * pagePadding;
                const auto editorial = currentLook().editorialHeadings;
                g.setColour (colour::text);
                g.setFont (editorial ? displayFont (type::display + 8.0f) : font (type::display, Weight::semibold));
                g.drawText (title, pagePadding, pagePadding, inner, 32, juce::Justification::centredLeft);

                for (const auto& [top, text] : sectionTops)
                {
                    g.setColour (colour::hairline);
                    g.fillRect (pagePadding, top, inner, 1);
                    if (editorial)
                    {
                        g.setColour (colour::text);
                        g.setFont (displayFont (type::title + 5.0f));
                        g.drawText (sentence (text), pagePadding, top + space::sm, inner, 24, juce::Justification::centredLeft);
                    }
                    else
                    {
                        g.setColour (colour::textDim);
                        g.setFont (font (type::caption, Weight::semibold));
                        g.drawText (text.toUpperCase(), pagePadding, top + space::sm, inner, 20, juce::Justification::centredLeft);
                    }
                }
            }

            virtual void refresh() {}
            virtual void tick() {}

        protected:
            void section (const juce::String& text)
            {
                Item i;
                i.kind = Item::Kind::section;
                i.text = text;
                items.push_back (i);
            }

            /** A labelled row; `trailing` sits at the right (a button), `height` grows the control. */
            void row (const juce::String& labelText, juce::Component& control, juce::Component* trailing = nullptr,
                      int trailingWidth = 0, int height = size::controlHeight, std::function<int (int)> heightFor = {})
            {
                auto* label = labels.add (new TokenLabel (colour::textDim, type::body, Weight::medium));
                label->setText (labelText);
                label->setSingleLine (true);
                addAndMakeVisible (label);
                addAndMakeVisible (control);
                if (trailing != nullptr)
                    addAndMakeVisible (*trailing);
                if (auto* t = dynamic_cast<TokenLabel*> (&control))
                    t->setRowAligned (true);
                if (labelText.isNotEmpty())
                {
                    control.setTitle (labelText);
                    control.setHelpText (labelText);
                }
                Item i;
                i.kind = Item::Kind::row;
                i.label = label;
                i.control = &control;
                i.trailing = trailing;
                i.trailingWidth = trailingWidth;
                i.height = height;
                i.heightFor = std::move (heightFor);
                items.push_back (i);
            }

            /** Hint text under a row (indented to the control column) or across the page. */
            TokenLabel& hint (const juce::String& text, bool indented = true, const juce::Colour& token = colour::textFaint)
            {
                auto* h = labels.add (new TokenLabel (token, type::label));
                h->setText (text);
                addAndMakeVisible (h);
                Item i;
                i.kind = Item::Kind::hint;
                i.control = h;
                i.indented = indented;
                items.push_back (i);
                return *h;
            }

            void full (juce::Component& c, std::function<int (int width)> heightFor)
            {
                addAndMakeVisible (c);
                Item i;
                i.kind = Item::Kind::full;
                i.control = &c;
                i.heightFor = std::move (heightFor);
                items.push_back (i);
            }

            /** Shows or hides a row (its label goes with it). */
            void setRowVisible (juce::Component& control, bool visible)
            {
                for (auto& item : items)
                    if (item.control == &control)
                    {
                        control.setVisible (visible);
                        if (item.label != nullptr)
                            item.label->setVisible (visible);
                        if (item.trailing != nullptr && ! visible)
                            item.trailing->setVisible (false);
                    }
            }

            void relayout()
            {
                if (onNeedsLayout)
                    onNeedsLayout();
            }

        public:
            std::function<void()> onNeedsLayout;

        private:
            struct Item
            {
                enum class Kind { section, row, hint, full };
                Kind kind = Kind::row;
                juce::String text;
                TokenLabel* label = nullptr;
                juce::Component* control = nullptr;
                juce::Component* trailing = nullptr;
                int trailingWidth = 0;
                int height = size::controlHeight;
                bool indented = true;
                std::function<int (int)> heightFor;
                [[nodiscard]] bool visible() const { return kind == Kind::section || control == nullptr || control->isVisible(); }
            };

            juce::String title;
            TokenLabel intro;
            juce::OwnedArray<TokenLabel> labels;
            std::vector<Item> items;
            std::vector<std::pair<int, juce::String>> sectionTops;
        };

        IconButton& styleButton (IconButton& b, const juce::String& text, const juce::String& tip = {})
        {
            b.setLabel (text);
            b.setTooltip (tip.isNotEmpty() ? tip : text);
            b.setTitle (text);
            return b;
        }

        // ------------------------------------------------------------------ folder list
        /** A list of folders with a remove button on each, and a line when it is empty. */
        class FolderList final : public juce::Component
        {
        public:
            explicit FolderList (juce::String emptyText) : empty (std::move (emptyText)) {}

            void setFolders (const juce::StringArray& list)
            {
                folders = list;
                buttons.clear();
                for (int i = 0; i < folders.size(); ++i)
                {
                    auto* b = buttons.add (new IconButton ("Remove", icons::minus()));
                    b->setFlat (true);
                    b->setTooltip ("Remove " + folders[i] + " from the list (the folder and its files stay)");
                    b->setTitle ("Remove " + juce::File (folders[i]).getFileName());
                    b->onClick = [this, i] { if (onRemove) onRemove (i); };
                    addAndMakeVisible (b);
                }
                resized();
                repaint();
            }

            [[nodiscard]] int heightFor() const { return std::max (1, folders.size()) * listRowHeight + 2; }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (r, size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (r, size::radiusSmall, 1.0f);
                if (folders.isEmpty())
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::label));
                    g.drawText (empty, getLocalBounds().reduced (space::md, 0), juce::Justification::centredLeft, true);
                    return;
                }
                for (int i = 0; i < folders.size(); ++i)
                {
                    auto rowArea = juce::Rectangle<int> (0, 1 + i * listRowHeight, getWidth(), listRowHeight);
                    if (i > 0)
                    {
                        g.setColour (colour::hairline);
                        g.fillRect (rowArea.removeFromTop (1).reduced (space::sm, 0));
                    }
                    const juce::File f (folders[i]);
                    auto text = rowArea.reduced (space::md, 0).withTrimmedRight (listRowHeight);
                    drawIcon (g, icons::folder(), text.removeFromLeft (16).toFloat().withSizeKeepingCentre (14.0f, 14.0f), colour::textDim);
                    text.removeFromLeft (space::sm);
                    g.setColour (f.isDirectory() ? colour::text : colour::textDim);
                    g.setFont (font (type::label));
                    g.drawText (f.isDirectory() ? folders[i] : folders[i] + "  (not found: is the drive connected?)", text, juce::Justification::centredLeft, true);
                }
            }

            void resized() override
            {
                for (int i = 0; i < buttons.size(); ++i)
                    buttons[i]->setBounds (getWidth() - listRowHeight, 1 + i * listRowHeight + 3, listRowHeight - 6, listRowHeight - 6);
            }

            std::function<void (int)> onRemove;

        private:
            juce::String empty;
            juce::StringArray folders;
            juce::OwnedArray<IconButton> buttons;
        };

        // ------------------------------------------------------------------ callback histogram
        /** How long the audio callbacks took: one bar per 5 % of a buffer, then one for everything
            over 100 %. Heights are logarithmic, so a single slow buffer among thousands still shows. */
        class LoadHistogram final : public juce::Component
        {
        public:
            LoadHistogram() { setInterceptsMouseClicks (false, false); }

            void setReading (const core::CallbackStats::Reading& r)
            {
                std::array<std::uint64_t, bars> next {};
                for (size_t i = 0; i < r.histogram.size(); ++i)
                    next[std::min (bars - 1, i * core::CallbackStats::binPercent / 5)] += r.histogram[i];
                if (next == counts)
                    return;
                counts = next;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto area = getLocalBounds().toFloat();
                auto captions = area.removeFromBottom (16.0f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (area, size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (area.reduced (0.5f), size::radiusSmall, 1.0f);

                const auto plot = area.reduced (4.0f);
                const auto step = plot.getWidth() / static_cast<float> (bars);
                const auto top = std::log1p (static_cast<double> (*std::max_element (counts.begin(), counts.end())));
                for (size_t i = 0; i < bars; ++i)
                {
                    if (counts[i] == 0)
                        continue;
                    const auto h = std::max (2.0f, plot.getHeight() * static_cast<float> (std::log1p (static_cast<double> (counts[i])) / top));
                    g.setColour (i == bars - 1 ? colour::danger : colour::accent);
                    g.fillRect (plot.getX() + step * static_cast<float> (i) + 1.0f, plot.getBottom() - h, step - 2.0f, h);
                }

                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText ("0%", captions, juce::Justification::centredLeft);
                g.drawText ("Share of each buffer's time used", captions, juce::Justification::centred);
                g.drawText ("Over 100%", captions, juce::Justification::centredRight);
            }

        private:
            static constexpr size_t bars = 21;
            std::array<std::uint64_t, bars> counts {};
        };

        // ------------------------------------------------------------------ audio page
        class AudioPage final : public FormPage, private juce::ChangeListener
        {
        public:
            AudioPage (Studio& s, juce::PropertiesFile& p)
                : FormPage ("Audio", "Choose the audio device you hear Music Studio through and record with. "
                                     "Changes apply at once and are remembered."),
                  studio (s), props (p), devices (s.engine().deviceManager())
            {
                section ("Device");
                row ("Driver", typeBox);
                driverHint = &hint ({});
                row ("Output", outputBox);
                row ("Input", inputBox);
                row ("Status", status, nullptr, 0, 40, [this] (int w) { return std::max (size::controlHeight, status.heightFor (w - labelWidth)); });
                wireless = &hint ({}, true, colour::text);
                wireless->setWarning (true);

                section ("Timing");
                row ("Sample rate", rateBox);
                hint ("44.1 kHz or 48 kHz suits almost every song. Higher rates cost CPU and rarely help.");
                row ("Buffer length", bufferSlider, &bufferValue, 220);
                row ("", driverPanel, nullptr, 0, size::controlHeight);
                bufferHint = &hint ({});
                row ("Health", health);

                section ("Performance check");
                row ("Buffer time", histogram, nullptr, 0, 76);
                row ("Load", loadText, &restartCheck, 120);
                row ("Deadlines", missText);
                row ("Clipping", clipText);
                verdict = &hint ({}, true, colour::textDim);

                section ("Playback");
                row ("Resampling", resamplingBox);
                hint ("How audio clips are read between their samples: when a file's sample rate differs from the device's, "
                      "or a clip starts between two samples. Cubic is clean for most material; sinc is closest to the "
                      "original and uses the most CPU. Exports use the same setting.");

                section ("Processing");
                hint ("Music Studio mixes on one audio thread for now, so a very large song can reach the limit of one CPU core. "
                      "Freeze heavy tracks to save CPU. Multi-core mixing is planned. Music Studio's audio does not use the GPU.",
                      false);

                typeBox.onChange = [this] { chooseType(); };
                outputBox.onChange = [this] { chooseDevice(); };
                inputBox.onChange = [this] { chooseDevice(); };
                rateBox.onChange = [this] { chooseRate(); };
                bufferSlider.setSliderStyle (juce::Slider::LinearHorizontal);
                bufferSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                bufferSlider.onDragEnd = [this] { chooseBuffer(); };
                bufferSlider.onValueChange = [this] { showBufferValue(); if (! bufferSlider.isMouseButtonDown()) chooseBuffer(); };
                bufferSlider.setTooltip ("Shorter: quicker response to your playing, more CPU. Longer: usually safer playback, but not with every driver.");
                styleButton (driverPanel, "Open the driver's panel...",
                             "The driver's own settings window: buffer size, clock source, inputs and outputs");
                driverPanel.onClick = [this] { openDriverPanel(); };
                status.setSingleLine (false);
                health.setSingleLine (true);
                bufferValue.setSingleLine (true);
                loadText.setSingleLine (true);
                missText.setSingleLine (true);
                clipText.setSingleLine (true);
                styleButton (restartCheck, "Start again", "Clear these numbers and measure from now");
                restartCheck.onClick = [this] { studio.engine().resetCallbackReport(); };
                verdict->onTextChanged = [this] { relayout(); };

                resamplingBox.addItem (dsp::resamplingName (dsp::Resampling::linear), 1);
                resamplingBox.addItem (dsp::resamplingName (dsp::Resampling::cubic), 2);
                resamplingBox.addItem (dsp::resamplingName (dsp::Resampling::sinc), 3);
                resamplingBox.setSelectedId (static_cast<int> (studio.player().resampling()) + 1, juce::dontSendNotification);
                resamplingBox.onChange = [this]
                {
                    const auto r = dsp::resamplingFromIndex (resamplingBox.getSelectedId() - 1);
                    studio.player().setResampling (r);
                    props.setValue (st::key::resampling, static_cast<int> (r));
                    props.saveIfNeeded();
                };

                devices.addChangeListener (this);
                scanDevices();
                refresh();
            }

            ~AudioPage() override { devices.removeChangeListener (this); }

            void refresh() override
            {
                auto* type = devices.getCurrentDeviceTypeObject();
                auto* device = devices.getCurrentAudioDevice();

                typeBox.clear (juce::dontSendNotification);
                int id = 0;
                for (auto* t : devices.getAvailableDeviceTypes())
                {
                    typeBox.addItem (t->getTypeName(), ++id);
                    if (type == t)
                        typeBox.setSelectedId (id, juce::dontSendNotification);
                }
                const auto typeName = type != nullptr ? type->getTypeName() : juce::String();
                driverHint->setText (driverAdvice (typeName));

                outputBox.clear (juce::dontSendNotification);
                inputBox.clear (juce::dontSendNotification);
                const auto setup = devices.getAudioDeviceSetup();
                const bool separate = type == nullptr || type->hasSeparateInputsAndOutputs();
                if (type != nullptr)
                {
                    const auto outs = type->getDeviceNames (false);
                    for (int i = 0; i < outs.size(); ++i)
                        outputBox.addItem (outs[i], i + 1);
                    outputBox.setText (setup.outputDeviceName, juce::dontSendNotification);
                    if (separate)
                    {
                        inputBox.addItem ("None (playback only)", 1);
                        const auto ins = type->getDeviceNames (true);
                        for (int i = 0; i < ins.size(); ++i)
                            inputBox.addItem (ins[i], i + 2);
                        if (setup.inputDeviceName.isEmpty())
                            inputBox.setSelectedId (1, juce::dontSendNotification);
                        else
                            inputBox.setText (setup.inputDeviceName, juce::dontSendNotification);
                    }
                }
                setRowVisible (inputBox, separate);
                outputBox.setTitle (separate ? "Output device" : "Device");

                rateBox.clear (juce::dontSendNotification);
                rates.clear();
                buffers.clear();
                if (device != nullptr)
                {
                    for (const auto r : device->getAvailableSampleRates())
                    {
                        rates.add (r);
                        auto text = juce::String (r / 1000.0, std::fmod (r, 1000.0) == 0.0 ? 0 : 1) + " kHz";
                        if (juce::approximatelyEqual (r, 44100.0) || juce::approximatelyEqual (r, 48000.0))
                            text << "  (recommended)";
                        rateBox.addItem (text, rates.size());
                        if (juce::approximatelyEqual (r, device->getCurrentSampleRate()))
                            rateBox.setSelectedId (rates.size(), juce::dontSendNotification);
                    }
                    buffers = device->getAvailableBufferSizes();
                }
                rateBox.setEnabled (rates.size() > 1);

                const auto current = device != nullptr ? device->getCurrentBufferSizeSamples() : 0;
                bufferSlider.setEnabled (buffers.size() > 1);
                bufferSlider.setRange (0.0, std::max (1.0, static_cast<double> (buffers.size() - 1)), 1.0);
                int index = 0;
                for (int i = 0; i < buffers.size(); ++i)
                    if (buffers[i] <= current)
                        index = i;
                bufferSlider.setValue (index, juce::dontSendNotification);
                showBufferValue();

                const bool panel = device != nullptr && device->hasControlPanel();
                setRowVisible (driverPanel, panel);
                const auto deadline = driverDeadlineMs (device);
                const auto shortDeadline = deadline > 0.0
                    ? "This driver reports " + juce::String (deadline, 1) + " ms to deliver each "
                      + juce::String (st::samplesToMs (current, device->getCurrentSampleRate()), 1)
                      + " ms buffer, so a longer buffer may not be safer. If playback breaks up, try a shorter one. "
                    : juce::String();
                bufferHint->setText (shortDeadline + (panel
                    ? "This driver may only offer some buffer lengths here; its own panel has the full set. "
                      "Around 256 to 512 samples (5 to 11 ms at 48 kHz) suits mixing; lower it while you record or play live, "
                      "until you hear clicks."
                    : "Around 256 to 512 samples (5 to 11 ms at 48 kHz) suits mixing; lower it while you record or play live, "
                      "until you hear clicks. Below about 128 samples the CPU load climbs quickly for little gain."));

                const auto deviceName = device != nullptr ? device->getName() : juce::String();
                const auto inputName = setup.inputDeviceName;
                const bool radio = st::looksWireless (deviceName) || st::looksWireless (inputName);
                wireless->setVisible (radio);
                wireless->setText (radio ? "Wireless (Bluetooth) devices add a long, changing delay: notes and recordings will land late. "
                                           "Use a wired output or an audio interface to record and play live."
                                         : juce::String());
                tick();
                relayout();
            }

            void tick() override
            {
                auto* device = devices.getCurrentAudioDevice();
                if (device == nullptr || ! device->isOpen())
                {
                    status.setWarning (true);
                    status.setText ("No audio device is open. Choose a driver and an output above. If you switched the "
                                    "engine off, Transport > Audio engine on opens the last device again.");
                    health.setText ("-");
                    showPerformance ({});
                    return;
                }
                const auto rate = device->getCurrentSampleRate();
                const auto ins = device->getActiveInputChannels().countNumberOfSetBits();
                const auto outs = device->getActiveOutputChannels().countNumberOfSetBits();
                const auto inLatency = device->getInputLatencyInSamples();
                const auto outLatency = device->getOutputLatencyInSamples();
                status.setColourToken (colour::text);
                status.setText ("Open at " + juce::String (rate / 1000.0, 1) + " kHz, "
                                + juce::String (outs) + (outs == 1 ? " output, " : " outputs, ")
                                + juce::String (ins) + (ins == 1 ? " input" : " inputs") + "\n"
                                + "Delay reported by the driver: in " + juce::String (st::samplesToMs (inLatency, rate), 1)
                                + " ms, out " + juce::String (st::samplesToMs (outLatency, rate), 1) + " ms");
                const auto underruns = studio.engine().underrunCount();
                const auto load = juce::roundToInt (100.0 * studio.engine().cpuLoad());
                health.setWarning (underruns > 0);
                health.setText ((underruns < 0 ? juce::String ("This driver does not count underruns")
                                                : juce::String (underruns) + (underruns == 1 ? " underrun" : " underruns") + " since the device opened")
                                + "   |   audio thread " + juce::String (load) + "% busy");
                const auto deadline = driverDeadlineMs (device);
                showPerformance (studio.engine().callbackReport(),
                                 deadline > 0.0 ? deadline / st::samplesToMs (device->getCurrentBufferSizeSamples(), rate) : 1.0);
            }

        private:
            /** ms this driver allows per buffer when that is less than the buffer lasts, otherwise 0. */
            static double driverDeadlineMs (juce::AudioIODevice* device)
            {
                return device == nullptr ? 0.0
                                         : st::shortDriverDeadlineMs (device->getTypeName(), device->getOutputLatencyInSamples(),
                                                                      device->getCurrentBufferSizeSamples(), device->getCurrentSampleRate());
            }

            void showPerformance (const engine::JuceAudioEngine::CallbackReport& report, double deadlineShare = 1.0)
            {
                histogram.setReading (report.timing);
                loadText.setText (st::describeLoad (report.timing));
                missText.setWarning (report.timing.missed > 0 || report.timing.late > 0);
                missText.setText (st::describeMisses (report.timing));
                clipText.setWarning (report.clippedBuffers > 0);
                clipText.setText (juce::String (report.clippedBuffers) + (report.clippedBuffers == 1 ? " buffer" : " buffers") + " over 0 dBFS");
                verdict->setText (st::performanceVerdict (report.timing, report.clippedBuffers, deadlineShare));
            }

            static juce::String driverAdvice (const juce::String& type)
            {
                if (type == "ASIO")
                    return "ASIO talks straight to your interface for the shortest delay. Use the driver that came with your "
                           "interface. Only one ASIO device can be open at a time.";
                if (type.startsWith ("Windows Audio"))
                    return "Works with every device, including the computer's own speakers. The exclusive-mode and low-latency "
                           "options give a shorter delay. If your interface has an ASIO driver, ASIO is usually better.";
                if (type == "DirectSound")
                    return "The oldest Windows driver: long delay. Use it only when the others do not work.";
                if (type == "CoreAudio")
                    return "macOS's own driver, fine for every device. To use two interfaces at once, combine them into an "
                           "Aggregate Device in Audio MIDI Setup first.";
                if (type == "JACK")
                    return "Shares the device with other audio apps through the JACK server, which must be running.";
                if (type == "ALSA")
                    return "Linux's own driver. It takes the device for itself while Music Studio uses it.";
                return {};
            }

            void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

            /** Looks for devices of the current driver type again (on opening and on a type change,
                not on every device change: ASIO drivers are slow to enumerate). */
            void scanDevices()
            {
                if (auto* type = devices.getCurrentDeviceTypeObject())
                    type->scanForDevices();
            }

            void apply (juce::AudioDeviceManager::AudioDeviceSetup setup)
            {
                setup.useDefaultInputChannels = true;
                setup.useDefaultOutputChannels = true;
                if (const auto error = devices.setAudioDeviceSetup (setup, true); error.isNotEmpty())
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not open the device", error);
                    refresh();
                }
            }

            void chooseType()
            {
                const auto name = typeBox.getText();
                if (name.isNotEmpty() && name != devices.getCurrentAudioDeviceType())
                    devices.setCurrentAudioDeviceType (name, true);
                scanDevices();
                refresh();
            }

            void chooseDevice()
            {
                auto setup = devices.getAudioDeviceSetup();
                setup.outputDeviceName = outputBox.getText();
                auto* type = devices.getCurrentDeviceTypeObject();
                if (type != nullptr && type->hasSeparateInputsAndOutputs())
                    setup.inputDeviceName = inputBox.getSelectedId() == 1 ? juce::String() : inputBox.getText();
                else
                    setup.inputDeviceName = setup.outputDeviceName;
                apply (setup);
            }

            void chooseRate()
            {
                const auto i = rateBox.getSelectedId() - 1;
                if (! juce::isPositiveAndBelow (i, rates.size()))
                    return;
                auto setup = devices.getAudioDeviceSetup();
                setup.sampleRate = rates[i];
                apply (setup);
            }

            void showBufferValue()
            {
                auto* device = devices.getCurrentAudioDevice();
                const auto i = static_cast<int> (bufferSlider.getValue());
                if (device == nullptr || ! juce::isPositiveAndBelow (i, buffers.size()))
                {
                    bufferValue.setText (device != nullptr ? st::describeBuffer (device->getCurrentBufferSizeSamples(), device->getCurrentSampleRate()) : "-");
                    return;
                }
                bufferValue.setText (st::describeBuffer (buffers[i], device->getCurrentSampleRate()));
            }

            void chooseBuffer()
            {
                const auto i = static_cast<int> (bufferSlider.getValue());
                if (! juce::isPositiveAndBelow (i, buffers.size()))
                    return;
                auto setup = devices.getAudioDeviceSetup();
                if (setup.bufferSize == buffers[i])
                    return;
                setup.bufferSize = buffers[i];
                apply (setup);
            }

            void openDriverPanel()
            {
                if (auto* device = devices.getCurrentAudioDevice(); device != nullptr && device->hasControlPanel())
                    if (device->showControlPanel())
                    {
                        // The driver changed its settings: reopen so they take effect.
                        devices.closeAudioDevice();
                        devices.restartLastAudioDevice();
                    }
                refresh();
            }

            Studio& studio;
            juce::PropertiesFile& props;
            juce::AudioDeviceManager& devices;
            juce::ComboBox typeBox, outputBox, inputBox, rateBox, resamplingBox;
            juce::Slider bufferSlider;
            TokenLabel bufferValue { colour::text, type::label, Weight::regular, true };
            TokenLabel status { colour::text, type::label, Weight::regular, true };
            TokenLabel health { colour::text, type::label, Weight::regular, true };
            IconButton driverPanel { "Driver panel", icons::gear() };
            LoadHistogram histogram;
            TokenLabel loadText { colour::text, type::label, Weight::regular, true };
            TokenLabel missText { colour::text, type::label, Weight::regular, true };
            TokenLabel clipText { colour::text, type::label, Weight::regular, true };
            IconButton restartCheck { "Start again", icons::undo() };
            TokenLabel* verdict = nullptr;
            TokenLabel* driverHint = nullptr;
            TokenLabel* bufferHint = nullptr;
            TokenLabel* wireless = nullptr;
            juce::Array<double> rates;
            juce::Array<int> buffers;
        };

        // ------------------------------------------------------------------ MIDI page
        class MidiInputList final : public juce::Component
        {
        public:
            explicit MidiInputList (Studio& s) : studio (s) {}

            void refresh()
            {
                inputs = juce::MidiInput::getAvailableDevices();
                toggles.clear();
                lights.clear();
                for (const auto& info : inputs)
                {
                    const bool busy = studio.midiInputWatch().isBusy (info.identifier);
                    auto* t = toggles.add (new juce::ToggleButton (busy ? info.name + "  (in use by another program)" : info.name));
                    t->setToggleState (studio.midiInputWanted (info.identifier)
                                           && ! studio.engine().midi1PortsReplaced().contains (info.identifier), juce::dontSendNotification);
                    t->setTooltip ("Use " + info.name + " in Music Studio");
                    const auto id = info.identifier;
                    t->onClick = [this, t, id] { studio.setMidiInputWanted (id, t->getToggleState()); if (onChanged) onChanged(); };
                    addAndMakeVisible (t);
                    addAndMakeVisible (lights.add (new ActivityLight()));
                }
                resized();
                repaint();
            }

            void showActivity (const std::map<juce::String, double>& lastSeen, double now)
            {
                for (int i = 0; i < inputs.size(); ++i)
                {
                    const auto it = lastSeen.find (inputs[i].name);
                    lights[i]->setLit (it != lastSeen.end() && now - it->second < 180.0);
                }
            }

            [[nodiscard]] int heightFor() const { return std::max (1, inputs.size()) * listRowHeight + 2; }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (r, size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (r, size::radiusSmall, 1.0f);
                if (inputs.isEmpty())
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::label));
                    g.drawText ("None found. Connect one, then press Refresh.",
                                getLocalBounds().reduced (space::md, 0), juce::Justification::centredLeft, true);
                }
                for (int i = 1; i < inputs.size(); ++i)
                {
                    g.setColour (colour::hairline);
                    g.fillRect (space::sm, 1 + i * listRowHeight, getWidth() - 2 * space::sm, 1);
                }
            }

            void resized() override
            {
                for (int i = 0; i < toggles.size(); ++i)
                {
                    auto rowArea = juce::Rectangle<int> (space::sm, 1 + i * listRowHeight, getWidth() - 2 * space::sm, listRowHeight);
                    lights[i]->setBounds (rowArea.removeFromRight (24));
                    toggles[i]->setBounds (rowArea);
                }
            }

            std::function<void()> onChanged;

        private:
            Studio& studio;
            juce::Array<juce::MidiDeviceInfo> inputs;
            juce::OwnedArray<juce::ToggleButton> toggles;
            juce::OwnedArray<ActivityLight> lights;
        };

        /** The last messages that arrived, newest at the bottom. */
        class MidiLog final : public juce::Component, private juce::ListBoxModel
        {
        public:
            MidiLog()
            {
                list.setModel (this);
                list.setRowHeight (22);
                list.setTitle ("MIDI monitor");
                addAndMakeVisible (list);
                lookAndFeelChanged();
            }

            void add (const std::vector<engine::MidiMonitor::Event>& events)
            {
                if (events.empty() || paused)
                    return;
                for (const auto& e : events)
                {
                    juce::String line;
                    line << juce::Time::getCurrentTime().formatted ("%H:%M:%S") << "   " << e.device << "   " << e.message.getDescription();
                    if (! e.played)
                        line << "   (not played: inputs are off)";
                    lines.add (line);
                }
                while (lines.size() > 300)
                    lines.remove (0);
                list.updateContent();
                list.scrollToEnsureRowIsOnscreen (lines.size() - 1);
                list.repaint();
            }

            void clear() { lines.clear(); list.updateContent(); list.repaint(); }
            void setPaused (bool p) { paused = p; }

            void lookAndFeelChanged() override
            {
                list.setColour (juce::ListBox::backgroundColourId, colour::canvas);
                list.setColour (juce::ListBox::outlineColourId, colour::hairline);
                list.setOutlineThickness (1);
            }

            void resized() override { list.setBounds (getLocalBounds()); }

        private:
            int getNumRows() override { return std::max (1, lines.size()); }
            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
            {
                g.setFont (monoFont (type::caption));
                if (lines.isEmpty())
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (type::label));
                    g.drawText ("Play a note or move a control: messages show here.", space::md, 0, w - 2 * space::md, h,
                                juce::Justification::centredLeft, true);
                    return;
                }
                if (! juce::isPositiveAndBelow (row, lines.size()))
                    return;
                g.setColour (lines[row].contains ("(not played") ? colour::textDim : colour::text);
                g.drawText (lines[row], space::md, 0, w - 2 * space::md, h, juce::Justification::centredLeft, true);
            }
            juce::String getNameForRow (int row) override { return juce::isPositiveAndBelow (row, lines.size()) ? lines[row] : juce::String(); }

            juce::ListBox list;
            juce::StringArray lines;
            bool paused = false;
        };

        class MidiPage final : public FormPage
        {
        public:
            MidiPage (Studio& s, juce::PropertiesFile& p)
                : FormPage ("MIDI", "Keyboards, pads and controllers that play Music Studio's instruments. "
                                    "New devices are switched on the first time Music Studio sees them."),
                  studio (s), props (p), inputList (s)
            {
                section ("Inputs");
                row ("", playsToggle);
                hint ("Off: MIDI devices stay connected and show in the monitor below, but play nothing.");
                row ("Devices", inputList, &refreshButton, 120, listRowHeight + 2, [this] (int) { return inputList.heightFor(); });
                row ("", midi2Toggle);
                hint ("For MIDI 2.0 keyboards: records 16-bit velocity and each note's own pitch bend, pan, brightness and "
                      "timbre into the notes. Needs Windows MIDI Services, Core MIDI on macOS, or Linux 6.5 or later. The same "
                      "keyboard's MIDI 1.0 port is switched off while this is on, so notes do not arrive twice.");
                hint ("Every controller works as a general device: notes, velocity, pitch bend, sustain and other controller "
                      "messages go to the selected instrument. Named controller profiles are not available yet. If a device "
                      "is missing, reconnect it or reinstall its driver, then press Refresh.");

                section ("Outputs");
                row ("Found", outputs, nullptr, 0, size::controlHeight);
                hint ("Music Studio cannot send MIDI to outboard synthesizers or drum machines yet. They are listed here so you "
                      "can check that the computer sees them.");

                section ("Monitor");
                activityBox.addAndMakeVisible (light);
                activityBox.addAndMakeVisible (activity);
                activityBox.onResize = [this]
                {
                    auto r = activityBox.getLocalBounds();
                    light.setBounds (r.removeFromLeft (18));
                    r.removeFromLeft (space::xs);
                    activity.setBounds (r);
                };
                row ("Activity", activityBox, &clearButton, 96);
                row ("", pauseToggle);
                full (log, [] (int) { return 220; });

                playsToggle.setButtonText ("Play instruments from MIDI inputs");
                playsToggle.setToggleState (studio.engine().midiInputPlays(), juce::dontSendNotification);
                playsToggle.onClick = [this]
                {
                    studio.engine().setMidiInputPlays (playsToggle.getToggleState());
                    props.setValue (st::key::midiInputPlays, playsToggle.getToggleState());
                    props.saveIfNeeded();
                };
                midi2Toggle.setButtonText ("Use MIDI 2.0 where a device offers it");
                midi2Toggle.setToggleState (studio.engine().midi2InputOn(), juce::dontSendNotification);
                midi2Toggle.onClick = [this]
                {
                    const auto want = midi2Toggle.getToggleState();
                    const auto opened = studio.engine().setMidi2Input (want);
                    if (want && opened.isEmpty())
                        midi2Toggle.setToggleState (false, juce::dontSendNotification);   // nothing speaks MIDI 2.0 here
                    midi2Toggle.setTooltip (opened.isEmpty() ? juce::String ("No MIDI 2.0 device found")
                                                             : "MIDI 2.0: " + opened.joinIntoString (", "));
                    props.setValue (st::key::midi2Input, want);
                    props.saveIfNeeded();
                    inputList.refresh();
                };
                pauseToggle.setButtonText ("Pause the monitor");
                pauseToggle.onClick = [this] { log.setPaused (pauseToggle.getToggleState()); };
                styleButton (refreshButton, "Refresh", "Look for MIDI devices again");
                refreshButton.onClick = [this] { studio.checkMidiInputs(); refresh(); };
                styleButton (clearButton, "Clear", "Clear the monitor");
                clearButton.onClick = [this] { log.clear(); };
                outputs.setSingleLine (true);
                activity.setSingleLine (true);
                lastSerial = studio.engine().midiMonitor().count();
                refresh();
                tick();
            }

            void refresh() override
            {
                inputList.refresh();
                juce::StringArray names;
                for (const auto& o : juce::MidiOutput::getAvailableDevices())
                    names.add (o.name);
                outputs.setColourToken (names.isEmpty() ? colour::textFaint : colour::text);
                outputs.setText (names.isEmpty() ? juce::String ("None") : names.joinIntoString (", "));
                relayout();
            }

            void tick() override
            {
                const auto& monitor = studio.engine().midiMonitor();
                const auto now = juce::Time::getMillisecondCounterHiRes();
                if (monitor.count() != lastSerial)
                {
                    const auto events = monitor.since (lastSerial);
                    lastSerial = monitor.count();
                    for (const auto& e : events)
                        lastSeen[e.device] = e.time;
                    if (! events.empty())
                        lastAny = events.back().time;
                    log.add (events);
                }
                inputList.showActivity (lastSeen, now);
                light.setLit (now - lastAny < 180.0);
                activity.setText (juce::String (static_cast<juce::int64> (lastSerial)) + " messages since Music Studio started");
            }

        private:
            Studio& studio;
            juce::PropertiesFile& props;
            juce::ToggleButton playsToggle, pauseToggle, midi2Toggle;
            MidiInputList inputList;
            IconButton refreshButton { "Refresh", icons::search() };
            IconButton clearButton { "Clear", icons::minus() };
            TokenLabel outputs { colour::text, type::body };
            TokenLabel activity { colour::text, type::label, Weight::regular, true };
            ActivityLight light;
            Holder activityBox;
            MidiLog log;
            std::uint64_t lastSerial = 0;
            std::map<juce::String, double> lastSeen;
            double lastAny = -1.0e9;
        };

        // ------------------------------------------------------------------ files page
        class FilesPage final : public FormPage, private Studio::Listener
        {
        public:
            FilesPage (Studio& s, juce::PropertiesFile& p, std::function<void()> changed, std::function<void()> openPlugins)
                : FormPage ("Files", "Where your songs are saved, and where Mr Music Studio looks for samples and loops. "
                                     "Keep your own files outside the Mr Music Studio program folder."),
                  studio (s), props (p), onChanged (std::move (changed)), onOpenPlugins (std::move (openPlugins))
            {
                section ("Songs");
                songButtons.addAndMakeVisible (songsShow);
                songButtons.addAndMakeVisible (songsChange);
                songButtons.onResize = [this]
                {
                    auto r = songButtons.getLocalBounds();
                    songsChange.setBounds (r.removeFromRight (116));
                    r.removeFromRight (space::sm);
                    songsShow.setBounds (r);
                };
                row ("Songs folder", songsPath, &songButtons, 216);
                hint ("Save and Open start here. Songs saved elsewhere stay where they are.");

                section ("Samples and loops");
                row ("Always searched", libraryPath);
                row ("Your folders", sampleList, nullptr, 0, listRowHeight, [this] (int) { return sampleList.heightFor(); });
                row ("", sampleAdd);
                hint ("The Browser lists audio (WAV, AIFF, FLAC, OGG, MP3) and MIDI files from these folders and their sub-folders.");

                section ("Third-party plugins");
                row ("Plugin manager", pluginSummary, &managePlugins, 224);
                hint ("Scan paths, format support, collections, hiding, disabling and quarantine recovery live in Setup > Third-party plugins.");

                songsPath.setSingleLine (true);
                libraryPath.setSingleLine (true);
                pluginSummary.setSingleLine (true);
                styleButton (songsChange, "Change...", "Choose the folder new songs are saved to");
                songsChange.onClick = [this] { chooseSongsFolder(); };
                styleButton (songsShow, "Show", "Open the songs folder in your file manager");
                songsShow.onClick = [this]
                {
                    const auto folder = studio.folders().songs;
                    folder.createDirectory();
                    folder.revealToUser();
                };
                styleButton (sampleAdd, "Add a sample folder...");
                sampleAdd.onClick = [this] { addSampleFolder(); };
                styleButton (managePlugins, "Manage third-party plugins...", "Open Setup > Third-party plugins");
                managePlugins.onClick = [this] { if (onOpenPlugins) onOpenPlugins(); };
                sampleList.onRemove = [this] (int i) { auto f = studio.folders(); f.samples.remove (i); store (f); };
                studio.addListener (this);
                refresh();
            }

            ~FilesPage() override { studio.removeListener (this); }

            void refresh() override
            {
                const auto& f = studio.folders();
                songsPath.setText (f.songs.getFullPathName());
                libraryPath.setText (studio.userLibraryFolder().getFullPathName());
                sampleList.setFolders (f.samples);
                pluginsChanged();
                relayout();
            }

        private:
            void pluginsChanged() override
            {
                const auto& catalog = studio.pluginCatalog().entries();
                int ready = 0;
                for (const auto& e : catalog)
                    if (studio.isPluginVisibleInPickers (e))
                        ++ready;
                const auto q = studio.pluginPolicy().quarantinedCount();
                juce::String text = studio.isScanningPlugins() ? studio.pluginScanStatus()
                                                               : juce::String (ready) + " ready";
                if (! studio.isScanningPlugins() && q > 0)
                    text << ", " << q << " quarantined";
                if (! studio.isScanningPlugins() && ! studio.folders().plugins.isEmpty())
                    text << ", " << studio.folders().plugins.size() << " custom folder(s)";
                pluginSummary.setText (text);
            }

            void store (const st::Folders& f)
            {
                studio.setFolders (f);
                st::saveFolders (props, f);
                refresh();
                if (onChanged)
                    onChanged();
            }

            void chooseSongsFolder()
            {
                chooser = std::make_unique<juce::FileChooser> ("Choose the songs folder", studio.folders().songs, juce::String(), true);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [this] (const juce::FileChooser& fc)
                                      {
                                          const auto folder = fc.getResult();
                                          if (folder == juce::File())
                                              return;
                                          if (const auto program = programFolder(); folder == program || folder.isAChildOf (program))
                                          {
                                              juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Choose another folder",
                                                  "Keep your songs outside the Mr Music Studio program folder, so an update never touches them.");
                                              return;
                                          }
                                          auto f = studio.folders();
                                          f.songs = folder;
                                          store (f);
                                      });
            }

            void addSampleFolder()
            {
                chooser = std::make_unique<juce::FileChooser> ("Add a sample folder",
                                                               juce::File::getSpecialLocation (juce::File::userHomeDirectory), juce::String(), true);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [this] (const juce::FileChooser& fc)
                                      {
                                          const auto folder = fc.getResult();
                                          if (folder == juce::File())
                                              return;
                                          auto f = studio.folders();
                                          if (const auto problem = st::addFolder (f.samples, folder, programFolder()); problem.isNotEmpty())
                                          {
                                              juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Folder not added", problem);
                                              return;
                                          }
                                          store (f);
                                      });
            }

            static juce::File programFolder()
            {
                return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
            }

            Studio& studio;
            juce::PropertiesFile& props;
            std::function<void()> onChanged;
            std::function<void()> onOpenPlugins;
            TokenLabel songsPath { colour::text, type::label, Weight::regular, true };
            TokenLabel libraryPath { colour::textDim, type::label, Weight::regular, true };
            TokenLabel pluginSummary { colour::textDim, type::label, Weight::regular, true };
            Holder songButtons;
            IconButton songsChange { "Change", icons::folder() };
            IconButton songsShow { "Show", icons::folder() };
            IconButton sampleAdd { "Add", icons::plus() };
            IconButton managePlugins { "Manage", icons::plug() };
            FolderList sampleList { "No extra folders. Add the folders where you keep samples and loops." };
            std::unique_ptr<juce::FileChooser> chooser;
        };

        // ------------------------------------------------------------------ Co-Producer AI Connections & GPU page (ADR-0168)
        class LocalAiPage final : public FormPage,
                                  private juce::Timer,
                                  private AssistantConnectionsStore::Listener
        {
        public:
            LocalAiPage (std::function<void()> openSettings)
                : FormPage ("Co-Producer", "Manage AI connection profiles for Anthropic Claude, Google Gemini, Ollama, LM Studio, "
                                           "llama.cpp or any OpenAI-compatible server. Changes stay in sync with Co-Producer Settings."),
                  open (std::move (openSettings))
            {
                section ("Active connection");
                row ("Profile", profileBox);
                row ("Details", model, nullptr, 0, 56, [this] (int w) { return std::max (56, model.heightFor (w - labelWidth)); });
                row ("", openButton);

                section ("Local GPU (Ollama)");
                row ("GPU use", gpu, &check, 150, 44, [this] (int w) { return std::max (44, gpu.heightFor (w - labelWidth - 160)); });
                gpuHint = &hint ({});
                hint ("Ollama puts as many of the model's layers in GPU memory as fit and runs the rest on the CPU, which is "
                      "much slower. To get to 100% GPU, pick a smaller model (for example qwen3.5:9b on an 8 to 12 GB card) "
                      "or a shorter context. In LM Studio, set GPU offload when you load the model. For llama.cpp's server, "
                      "start it with --n-gpu-layers (for example -ngl 99 for all layers).", false);
                hint ("Music Studio's own audio never uses the GPU, so these settings change only how fast the co-producer "
                      "answers.", false);

                model.setSingleLine (false);
                gpu.setSingleLine (false);
                profileBox.setTitle ("Active Co-Producer profile");
                profileBox.onChange = [this]
                {
                    if (suppressProfileBox)
                        return;
                    const int idx = profileBox.getSelectedItemIndex();
                    if (idx >= 0 && static_cast<size_t> (idx) < state.profiles.size())
                        (void) connStore.setActiveProfile (state.profiles[static_cast<size_t> (idx)].id);
                };
                styleButton (openButton, "Manage AI connections...", "Create named profiles, browse or enter exact model IDs, and run connection tests");
                openButton.onClick = [this] { if (open) open(); };
                styleButton (check, "Check GPU use", "Ask Ollama which models it has loaded and where");
                check.onClick = [this] { runCheck(); };
                AssistantConnectionsStore::addGlobalListener (this);
                refresh();
            }

            ~LocalAiPage() override
            {
                AssistantConnectionsStore::removeGlobalListener (this);
                stopTimer();
                if (worker.joinable())
                    worker.join();
            }

            void aiConnectionsChanged() override { refresh(); }

            void refresh() override
            {
                state = connStore.load();
                suppressProfileBox = true;
                profileBox.clear (juce::dontSendNotification);
                int activeIdx = 0;
                for (size_t i = 0; i < state.profiles.size(); ++i)
                {
                    const auto& p = state.profiles[i];
                    profileBox.addItem (p.name + " (" + assistant::providerDisplayName (p.provider) + ")", static_cast<int> (i) + 1);
                    if (p.id == state.activeProfileId)
                        activeIdx = static_cast<int> (i);
                }
                if (! state.profiles.empty())
                    profileBox.setSelectedItemIndex (activeIdx, juce::dontSendNotification);
                suppressProfileBox = false;

                const auto* active = state.activeProfile();
                if (active == nullptr)
                {
                    model.setText ("No active connection profile. Click Manage AI connections... to set one up.");
                    ollamaSettings = {};
                    check.setEnabled (false);
                    gpu.setColourToken (colour::textDim);
                    gpu.setText ("No local Ollama server selected.");
                    gpuHint->setVisible (false);
                    relayout();
                    return;
                }

                const auto cred = connStore.resolveCredential (*active);
                const auto val = assistant::ConnectionService::validateDraft (*active, cred.secret);
                auto verStatus = val.valid ? assistant::VerificationStatus::configured : assistant::VerificationStatus::unconfigured;
                if (auto ver = connStore.verification (active->id))
                    verStatus = ver->status;

                juce::String details;
                details << assistant::providerDisplayName (active->provider)
                        << juce::String::fromUTF8 ("  \xc2\xb7  Model: ") << (active->modelId.isNotEmpty() ? active->modelId : juce::String ("(none)"))
                        << "\nDestination: " << val.sanitizedDestination
                        << "\nCredential: " << assistant::credentialSourceLabel (cred.source)
                        << juce::String::fromUTF8 ("  \xc2\xb7  Status: ") << assistant::verificationStatusLabel (verStatus);
                model.setText (details);

                const bool isOllamaProfile = active->provider == assistant::ProviderKind::ollama
                    || (! assistant::isNativeCloudProvider (active->provider) && active->baseUrl.contains (":11434"));
                ollamaSettings = {};
                if (isOllamaProfile)
                {
                    ollamaSettings.baseUrl = active->baseUrl;
                    ollamaSettings.model = active->modelId;
                    ollamaSettings.apiKey = cred.secret;
                    ollamaSettings.allowRemote = active->allowRemote;
                }

                check.setEnabled (isOllamaProfile && ! busy);
                if (assistant::isNativeCloudProvider (active->provider))
                {
                    gpu.setColourToken (colour::textDim);
                    gpu.setText ("Not used: " + assistant::providerDisplayName (active->provider) + " runs on cloud servers.");
                }
                else if (! isOllamaProfile)
                {
                    gpu.setColourToken (colour::textDim);
                    gpu.setText ("LM Studio, llama.cpp and custom servers report GPU use in their own window.");
                    check.setEnabled (false);
                }
                else if (gpu.getText().isEmpty() || gpu.getText().startsWith ("Not used") || gpu.getText().startsWith ("LM Studio") || gpu.getText().startsWith ("No local"))
                {
                    gpu.setColourToken (colour::textDim);
                    gpu.setText ("Press Check GPU use after the co-producer has answered once (Ollama loads the model then).");
                }
                gpuHint->setVisible (false);
                relayout();
            }

        private:
            void runCheck()
            {
                if (busy)
                    return;
                busy = true;
                check.setEnabled (false);
                gpu.setColourToken (colour::textDim);
                gpu.setText ("Asking Ollama...");
                if (worker.joinable())
                    worker.join();
                done = false;
                worker = std::thread ([this, s = ollamaSettings]
                {
                    std::vector<assistant::LocalModelClient::LoadedModel> models;
                    auto error = assistant::LocalModelClient::ollamaLoadedModels (s, models);
                    const juce::ScopedLock lock (resultLock);
                    resultError = error;
                    resultModels = std::move (models);
                    done = true;
                });
                startTimer (100);
            }

            void timerCallback() override
            {
                if (! done.load())
                    return;
                stopTimer();
                if (worker.joinable())
                    worker.join();
                busy = false;
                check.setEnabled (true);
                const juce::ScopedLock lock (resultLock);
                if (resultError.isNotEmpty())
                {
                    gpu.setWarning (true);
                    gpu.setText (resultError);
                    return;
                }
                if (resultModels.empty())
                {
                    gpu.setColourToken (colour::textDim);
                    gpu.setText ("Ollama has no model loaded right now. Ask the co-producer something, then check again.");
                    return;
                }
                juce::String text;
                bool partial = false;
                for (const auto& m : resultModels)
                {
                    const auto gb = [] (juce::int64 b) { return juce::String (static_cast<double> (b) / 1.0e9, 1) + " GB"; };
                    const auto pct = m.gpuPercent();
                    partial = partial || pct < 100;
                    text << m.name << ": " << (pct >= 100 ? juce::String ("all on the GPU")
                                              : pct <= 0 ? juce::String ("on the CPU only")
                                                         : juce::String (pct) + "% on the GPU, the rest on the CPU")
                         << " (" << gb (m.gpuBytes) << " of " << gb (m.bytes) << ")";
                    if (m.contextLength > 0)
                        text << ", context " << m.contextLength << " tokens";
                    text << "\n";
                }
                if (partial)
                    gpu.setWarning (true);
                else
                    gpu.setColourToken (colour::text);
                gpu.setText (text.trimEnd());
            }

            std::function<void()> open;
            AssistantConnectionsStore connStore;
            ConnectionsState state;
            assistant::LocalModelSettings ollamaSettings;
            juce::ComboBox profileBox;
            bool suppressProfileBox = false;
            TokenLabel model { colour::text, type::body };
            TokenLabel gpu { colour::text, type::label, Weight::regular, true };
            IconButton openButton { "Manage", icons::sparkle() };
            IconButton check { "Check", icons::search() };
            TokenLabel* gpuHint = nullptr;
            std::thread worker;
            std::atomic<bool> done { false };
            bool busy = false;
            juce::CriticalSection resultLock;
            juce::String resultError;
            std::vector<assistant::LocalModelClient::LoadedModel> resultModels;
        };

        // ------------------------------------------------------------------ navigation rail
        class Rail final : public juce::Component
        {
        public:
            struct Entry { juce::String name, caption; juce::Path icon; };

            explicit Rail (std::vector<Entry> e) : entries (std::move (e))
            {
                setWantsKeyboardFocus (true);
                setTitle ("Setup pages");
                setDescription ("Use the up and down arrow keys to change page");
            }

            void setSelected (int i)
            {
                selected = juce::jlimit (0, static_cast<int> (entries.size()) - 1, i);
                repaint();
            }

            void setBadge (int index, int count)
            {
                if (badgeIndex != index || badgeCount != count)
                {
                    badgeIndex = index;
                    badgeCount = count;
                    repaint();
                }
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::canvas);
                g.setColour (colour::hairline);
                g.fillRect (getWidth() - 1, 0, 1, getHeight());
                const auto editorial = currentLook().editorialHeadings;
                g.setColour (colour::text);
                g.setFont (editorial ? displayFont (type::display + 4.0f) : font (type::title, Weight::semibold));
                g.drawText ("Setup", space::lg, space::lg, getWidth() - 2 * space::lg, 32, juce::Justification::centredLeft);
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("This computer, every song", space::lg, space::lg + 30, getWidth() - 2 * space::lg, 16,
                            juce::Justification::centredLeft);

                for (int i = 0; i < static_cast<int> (entries.size()); ++i)
                {
                    const auto r = itemBounds (i);
                    const bool on = i == selected;
                    if (on || i == hover)
                    {
                        g.setColour (on ? colour::accentSoft : colour::controlHover);
                        g.fillRoundedRectangle (r.toFloat(), size::radius);
                    }
                    if (on && hasKeyboardFocus (false))
                    {
                        g.setColour (colour::accent);
                        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), size::radius, 1.5f);
                    }
                    auto content = r.reduced (space::md, space::sm);
                    drawIcon (g, entries[static_cast<size_t> (i)].icon, content.removeFromLeft (20).toFloat().withSizeKeepingCentre (18.0f, 18.0f),
                              on ? colour::accent : colour::textDim);
                    content.removeFromLeft (space::md);
                    if (i == badgeIndex && badgeCount > 0)
                    {
                        const auto pill = content.removeFromRight (24).withSizeKeepingCentre (22, 16).toFloat();
                        g.setColour (colour::danger.withAlpha (0.20f));
                        g.fillRoundedRectangle (pill, 8.0f);
                        g.setColour (colour::danger);
                        g.setFont (monoFont (type::caption - 1.5f));
                        g.drawText (juce::String (badgeCount), pill, juce::Justification::centred);
                    }
                    g.setColour (colour::text);
                    g.setFont (font (type::body, on ? Weight::semibold : Weight::medium));
                    g.drawText (entries[static_cast<size_t> (i)].name, content.removeFromTop (18), juce::Justification::centredLeft, true);
                    g.setColour (colour::textDim);
                    g.setFont (font (type::caption));
                    g.drawText (entries[static_cast<size_t> (i)].caption, content, juce::Justification::centredLeft, true);
                }
            }

            void mouseMove (const juce::MouseEvent& e) override { setHover (indexAt (e.getPosition())); }
            void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (const auto i = indexAt (e.getPosition()); i >= 0 && onSelect)
                    onSelect (i);
            }
            bool keyPressed (const juce::KeyPress& k) override
            {
                const int n = static_cast<int> (entries.size());
                if (k == juce::KeyPress::downKey && onSelect) { onSelect ((selected + 1) % n); return true; }
                if (k == juce::KeyPress::upKey && onSelect)   { onSelect ((selected + n - 1) % n); return true; }
                return false;
            }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            std::function<void (int)> onSelect;

        private:
            juce::Rectangle<int> itemBounds (int i) const
            {
                const int n = std::max (1, static_cast<int> (entries.size()));
                const int avail = std::max (240, getHeight() - 84);
                const int step = std::min (52, std::max (40, avail / n));
                return { space::sm, 72 + i * step, getWidth() - 2 * space::sm - 1, step - 4 };
            }
            int indexAt (juce::Point<int> p) const
            {
                for (int i = 0; i < static_cast<int> (entries.size()); ++i)
                    if (itemBounds (i).contains (p))
                        return i;
                return -1;
            }
            void setHover (int i)
            {
                if (i != hover)
                {
                    hover = i;
                    repaint();
                }
            }

            std::vector<Entry> entries;
            int selected = 0, hover = -1;
            int badgeIndex = -1, badgeCount = 0;
        };
    }

    // ---------------------------------------------------------------------- content
    class SetupWindow::Content final : public juce::Component, private juce::Timer, private Studio::Listener
    {
    public:
        Content (Studio& s, juce::PropertiesFile& p, Hooks h)
            : studio (s), props (p), hooks (std::move (h)),
              rail ({ { "Audio", "Driver, rate, buffer", icons::wave() },
                      { "MIDI", "Controllers and monitor", icons::keys() },
                      { "Files", "Songs and samples", icons::folder() },
                      { "Third-party plugins", "Scan, organize, recover", icons::plug() },
                      { "Co-Producer", "Connections, models, GPU", icons::sparkle() },
                      { "Shortcuts", "Keys and custom bindings", icons::details() },
                      { "Appearance", "Theme Manager, Looks, icons", icons::look() } })
        {
            addAndMakeVisible (rail);
            addAndMakeVisible (viewport);
            viewport.setScrollBarsShown (true, false);
            viewport.setScrollBarThickness (10);
            rail.onSelect = [this] (int i) { requestShow (static_cast<Page> (i)); };
            studio.addListener (this);
            updateRailBadge();
            setSize (980, 680);
            showImmediate (Page::audio);
            startTimerHz (20);
        }

        ~Content() override
        {
            if (appearancePage != nullptr)
                appearancePage->revertActivePreview();
            studio.removeListener (this);
            viewport.setViewedComponent (nullptr, false);
        }

        void guardAppearanceExit (std::function<void (bool allowed)> then)
        {
            if (current != Page::appearance || appearancePage == nullptr)
            {
                if (then) then (true);
                return;
            }
            // Always revert any unconfirmed full-app preview before leaving Appearance.
            appearancePage->revertActivePreview();
            if (! appearancePage->hasUnsavedDraft())
            {
                if (then) then (true);
                return;
            }
            juce::AlertWindow::showYesNoCancelBox (
                juce::MessageBoxIconType::QuestionIcon,
                "Unsaved Look Changes",
                "You have unsaved edits in Theme Manager. Save them before leaving?",
                "Save",
                "Discard",
                "Cancel",
                this,
                juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<Content> (this), cb = std::move (then)] (int choice)
                {
                    if (safe == nullptr)
                        return;
                    if (choice == 1) // Save
                    {
                        const bool saved = safe->appearancePage != nullptr && safe->appearancePage->saveCurrentDraft (false);
                        if (cb) cb (saved);
                    }
                    else if (choice == 2) // Discard
                    {
                        if (safe->appearancePage != nullptr)
                            safe->appearancePage->discardDraftAndRevertPreview();
                        if (cb) cb (true);
                    }
                    else // Cancel: stay on Appearance and keep draft + focus
                    {
                        safe->rail.setSelected (static_cast<int> (Page::appearance));
                        if (cb) cb (false);
                    }
                }));
        }

        void requestShow (Page p)
        {
            if (p == current && (p != Page::appearance || appearancePage != nullptr))
            {
                rail.setSelected (static_cast<int> (p));
                return;
            }
            guardAppearanceExit ([safe = juce::Component::SafePointer<Content> (this), p] (bool allowed)
            {
                if (allowed && safe != nullptr)
                    safe->showImmediate (p);
            });
        }

        void showImmediate (Page p)
        {
            if (current == Page::appearance && appearancePage != nullptr)
                savedAppearanceScrollY = viewport.getViewPositionY();

            current = p;
            rail.setSelected (static_cast<int> (p));
            viewport.setViewedComponent (nullptr, false);
            page.reset();
            pluginsPage.reset();
            shortcutsPage.reset();
            switch (p)
            {
                case Page::audio:   page = std::make_unique<AudioPage> (studio, props); break;
                case Page::midi:    page = std::make_unique<MidiPage> (studio, props); break;
                case Page::files:   page = std::make_unique<FilesPage> (studio, props, hooks.foldersChanged,
                                                                        [this] { requestShow (Page::thirdPartyPlugins); }); break;
                case Page::thirdPartyPlugins:
                    pluginsPage = std::make_unique<ThirdPartyPluginsPage> (studio, props, hooks.foldersChanged);
                    pluginsPage->onNeedsLayout = [this] { layoutPage(); };
                    viewport.setViewedComponent (pluginsPage.get(), false);
                    layoutPage();
                    viewport.setViewPosition (0, 0);
                    return;
                case Page::localAi: page = std::make_unique<LocalAiPage> (hooks.openCoProducerSettings); break;
                case Page::shortcuts:
                    shortcutsPage = std::make_unique<ShortcutsPage> (studio, st::shortcutsOverridesFile(), hooks.shortcutsChanged);
                    shortcutsPage->onNeedsLayout = [this] { layoutPage(); };
                    viewport.setViewedComponent (shortcutsPage.get(), false);
                    layoutPage();
                    viewport.setViewPosition (0, 0);
                    return;
                case Page::appearance:
                    if (appearancePage == nullptr)
                    {
                        appearancePage = std::make_unique<LooksView> (ThemeManager::globalInstance(), &props);
                        appearancePage->onNeedsLayout = [this] { layoutPage(); };
                    }
                    else
                    {
                        appearancePage->refresh();
                    }
                    viewport.setViewedComponent (appearancePage.get(), false);
                    layoutPage();
                    viewport.setViewPosition (0, savedAppearanceScrollY);
                    return;
            }
            page->onNeedsLayout = [this] { layoutPage(); };
            viewport.setViewedComponent (page.get(), false);
            layoutPage();
            viewport.setViewPosition (0, 0);
        }

        void show (Page p) { requestShow (p); }

        LooksView* appearanceView() noexcept { return appearancePage.get(); }

        void showThirdPartyTab (int subTabIndex)
        {
            guardAppearanceExit ([safe = juce::Component::SafePointer<Content> (this), subTabIndex] (bool allowed)
            {
                if (! allowed || safe == nullptr) return;
                safe->showImmediate (Page::thirdPartyPlugins);
                if (safe->pluginsPage != nullptr)
                    safe->pluginsPage->setSubTab (static_cast<ThirdPartyPluginsPage::SubTab> (juce::jlimit (0, 3, subTabIndex)));
            });
        }

        void refreshPage()
        {
            if (page != nullptr)
                page->refresh();
            if (pluginsPage != nullptr)
                pluginsPage->refresh();
            if (shortcutsPage != nullptr)
                shortcutsPage->refresh();
            if (appearancePage != nullptr)
                appearancePage->refresh();
            updateRailBadge();
        }

        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds();
            rail.setBounds (r.removeFromLeft (railWidth));
            viewport.setBounds (r);
            layoutPage();
        }

    private:
        void pluginsChanged() override { updateRailBadge(); }
        void updateRailBadge()
        {
            rail.setBadge (static_cast<int> (Page::thirdPartyPlugins), studio.pluginPolicy().quarantinedCount());
        }

        void layoutPage()
        {
            if (viewport.getWidth() <= 0)
                return;
            if (pluginsPage != nullptr)
            {
                const int width = std::max (420, viewport.getMaximumVisibleWidth());
                const int h = pluginsPage->layout (width);
                pluginsPage->setSize (width, std::max (h, viewport.getHeight()));
                pluginsPage->layout (width);
                return;
            }
            if (shortcutsPage != nullptr)
            {
                const int width = std::max (420, viewport.getMaximumVisibleWidth());
                const int h = shortcutsPage->layout (width);
                shortcutsPage->setSize (width, std::max (h, viewport.getHeight()));
                shortcutsPage->layout (width);
                return;
            }
            if (current == Page::appearance && appearancePage != nullptr)
            {
                const int width = std::max (480, viewport.getMaximumVisibleWidth());
                const int h = appearancePage->layout (width);
                appearancePage->setSize (width, std::max (h, viewport.getHeight()));
                appearancePage->layout (width);
                return;
            }
            if (page == nullptr)
                return;
            const int width = std::min (maxPageWidth, viewport.getMaximumVisibleWidth());
            page->setSize (width, 10);
            // The MIDI device list and folder lists change height with their contents.
            const int h = page->layout (width);
            page->setSize (std::max (width, viewport.getMaximumVisibleWidth()), std::max (h, viewport.getHeight()));
            page->layout (width);
        }

        void timerCallback() override
        {
            if (page != nullptr && isShowing())
                page->tick();
        }

        Studio& studio;
        juce::PropertiesFile& props;
        Hooks hooks;
        Rail rail;
        juce::Viewport viewport;
        std::unique_ptr<FormPage> page;
        std::unique_ptr<ThirdPartyPluginsPage> pluginsPage;
        std::unique_ptr<ShortcutsPage> shortcutsPage;
        std::unique_ptr<LooksView> appearancePage;
        int savedAppearanceScrollY = 0;
        Page current = Page::audio;
        juce::TooltipWindow tooltips { this, 600 };
    };

    // ---------------------------------------------------------------------- window
    SetupWindow::SetupWindow (Studio& studio, juce::PropertiesFile& settings, Hooks hooks)
        : juce::DocumentWindow ("Setup", colour::panel, juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (studio, settings, std::move (hooks)), true);
        setResizable (true, false);
        setResizeLimits (760, 520, 1400, 1200);
        centreWindowOnActiveMonitor (*this);
    }

    SetupWindow::~SetupWindow() = default;

    void SetupWindow::showPage (Page p)
    {
        if (auto* c = dynamic_cast<Content*> (getContentComponent()))
            c->show (p);
        if (! isVisible())
            centreWindowOnActiveMonitor (*this);
        setVisible (true);
        toFront (true);
    }

    void SetupWindow::showThirdPartyTab (int subTabIndex)
    {
        if (auto* c = dynamic_cast<Content*> (getContentComponent()))
            c->showThirdPartyTab (subTabIndex);
        if (! isVisible())
            centreWindowOnActiveMonitor (*this);
        setVisible (true);
        toFront (true);
    }

    void SetupWindow::closeButtonPressed()
    {
        requestCloseOrLeave ([safe = juce::Component::SafePointer<SetupWindow> (this)] (bool allowed)
        {
            if (allowed && safe != nullptr)
                safe->setVisible (false);
        });
    }

    void SetupWindow::requestCloseOrLeave (std::function<void (bool allowed)> then)
    {
        if (auto* c = dynamic_cast<Content*> (getContentComponent()))
            c->guardAppearanceExit (std::move (then));
        else if (then)
            then (true);
    }

    LooksView* SetupWindow::appearanceView()
    {
        if (auto* c = dynamic_cast<Content*> (getContentComponent()))
            return c->appearanceView();
        return nullptr;
    }

    juce::Component& SetupWindow::content()
    {
        return *getContentComponent();
    }
}
