#include "SongInfoDialog.h"
#include "../ProjectFile.h"
#include "../ProjectPackages.h"

#include <ms/model/Fretboard.h>
#include <ms/model/LyricAlign.h>
#include <ms/model/Scales.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    using model::SongField;
    using model::SongFieldGroup;
    using model::SongFieldKind;

    namespace
    {
        constexpr int dialogWidth = 820;
        constexpr int columns = 3;
        constexpr int labelHeight = 18;
        constexpr int fieldHeight = labelHeight + space::xs + size::controlHeight;
        constexpr int headerHeight = 28;
        constexpr int introHeight = 72;
        constexpr int previewHeight = 56;
        constexpr int footerHeight = size::controlHeight + 2 * space::lg;
        constexpr const char* defaultsKey = "songInfoDefaults";
        constexpr int firstYear = 1950;

        const char* const monthNames[] { "January", "February", "March", "April", "May", "June", "July",
                                         "August", "September", "October", "November", "December" };

        int rowsFor (SongFieldGroup g, bool newSong)
        {
            int n = 0;
            for (const auto& spec : model::songFields())
                n += spec.group == g ? 1 : 0;
            if (g == SongFieldGroup::song)
                ++n;   // Starting BPM
            if (g == SongFieldGroup::song && newSong)
                ++n;   // "Start from"
            return (n + columns - 1) / columns;
        }

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        std::string s8 (const juce::String& s) { return s.toStdString(); }
    }

    // Remembered defaults ------------------------------------------------------------------------
    model::SongInfo SongInfoDialog::rememberedDefaults (juce::PropertiesFile* props)
    {
        model::SongInfo info;
        if (props == nullptr)
            return info;
        const auto saved = juce::JSON::parse (props->getValue (defaultsKey));
        if (! saved.isObject())
            return info;
        for (const auto& spec : model::songFields())
            if ((spec.kind == SongFieldKind::person || spec.kind == SongFieldKind::optional
                 || spec.field == SongField::author || spec.field == SongField::released)
                && spec.field != SongField::trackNumber)
                if (const auto& v = saved[spec.jsonKey]; v.isString())
                    info[spec.field] = s8 (v.toString());
        return model::sanitised (info);
    }

    void SongInfoDialog::remember (juce::PropertiesFile* props, const model::SongInfo& info)
    {
        if (props == nullptr)
            return;
        const auto previous = juce::JSON::parse (props->getValue (defaultsKey));
        auto* o = new juce::DynamicObject();
        for (const auto& spec : model::songFields())
            if (spec.kind == SongFieldKind::person || spec.field == SongField::author || spec.field == SongField::released)
                if (! info[spec.field].empty())
                    o->setProperty (spec.jsonKey, u (info[spec.field]));
        // A deliberate blank stage name is remembered too (ADR-0202).
        o->setProperty (model::songFieldSpec (SongField::stageName).jsonKey, u (info[SongField::stageName]));
        // Remember genre, URL and disc number when filled; never remember trackNumber (changes per track).
        for (const auto f : { SongField::genre, SongField::url, SongField::discNumber })
            if (! info[f].empty())
                o->setProperty (model::songFieldSpec (f).jsonKey, u (info[f]));
        // Remember the exact album title whenever filled so every track stays consistent.
        const auto albumKey = model::songFieldSpec (SongField::albumTitle).jsonKey;
        if (! info[SongField::albumTitle].empty())
            o->setProperty (albumKey, u (info[SongField::albumTitle]));
        else if (previous.isObject() && previous[albumKey].isString())
            o->setProperty (albumKey, previous[albumKey]);
        props->setValue (defaultsKey, juce::JSON::toString (juce::var (o), true));
        props->saveIfNeeded();
    }

    // Window -----------------------------------------------------------------------------------------
    void SongInfoDialog::show (Studio& studio, juce::PropertiesFile* settings, Mode mode, std::function<void()> beforeNewSong)
    {
        auto* dialog = new SongInfoDialog (studio, settings, mode);
        dialog->beforeNewSong = std::move (beforeNewSong);
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (dialog);
        options.dialogTitle = mode == Mode::newSong ? "New song" : "Song info";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);   // modal: the song cannot change under the form
    }

    SongInfoDialog::SongInfoDialog (Studio& s, juce::PropertiesFile* props, Mode m)
        : studio (s), settings (props), mode (m)
    {
        for (const auto& spec : model::songFields())
        {
            switch (spec.kind)
            {
                case SongFieldKind::text:
                case SongFieldKind::person:
                case SongFieldKind::optional:
                {
                    auto& e = editors[static_cast<size_t> (spec.field)];
                    e.setFont (font (type::body));
                    e.setIndents (8, 6);
                    e.setInputRestrictions (static_cast<int> (model::maxSongFieldBytes));
                    e.setTitle (spec.label);
                    e.setDescription (spec.field == SongField::stageName || spec.field == SongField::genre
                                      || spec.field == SongField::url || spec.field == SongField::trackNumber
                                      || spec.field == SongField::discNumber ? "Optional"
                                      : spec.field == SongField::albumTitle ? "Required for an Album or EP; optional for Single" : "Required");
                    if (spec.field == SongField::stageName)
                        e.setTextToShowWhenEmpty ("Optional; shown as Artist & Album artist", colour::textFaint);
                    else if (spec.field == SongField::genre)
                        e.setTextToShowWhenEmpty ("Optional, e.g. Pop", colour::textFaint);
                    else if (spec.field == SongField::url)
                        e.setTextToShowWhenEmpty ("https://", colour::textFaint);
                    else if (spec.field == SongField::albumTitle)
                        e.setTextToShowWhenEmpty ("Exact album or EP title", colour::textFaint);
                    else if (spec.field == SongField::trackNumber)
                        e.setTextToShowWhenEmpty ("e.g. 1/12", colour::textFaint);
                    else if (spec.field == SongField::discNumber)
                        e.setTextToShowWhenEmpty ("e.g. 1/1", colour::textFaint);
                    else if (spec.kind == SongFieldKind::person)
                        e.setTextToShowWhenEmpty ("Name, or None", colour::textFaint);
                    else if (spec.field == SongField::author)
                        e.setTextToShowWhenEmpty ("Artist name as it should appear", colour::textFaint);
                    e.onTextChange = [this] { refreshStatus(); };
                    e.onReturnKey = [this] { (void) confirm(); };
                    addField (spec.field, e);
                    break;
                }
                case SongFieldKind::release:
                {
                    int id = 0;
                    for (const auto& r : model::releaseTypes())
                        releaseBox.addItem (u (r), ++id);
                    releaseBox.setTextWhenNothingSelected ("Choose...");
                    releaseBox.setTitle (spec.label);
                    releaseBox.onChange = [this] { updateConditionalFields(); refreshStatus(); };
                    addField (spec.field, releaseBox);
                    break;
                }
                case SongFieldKind::key:
                {
                    keyBox.addSectionHeading ("Major");
                    int id = 0;
                    for (const auto& k : model::songKeys())
                    {
                        if (id == 12)
                            keyBox.addSectionHeading ("Minor");
                        if (id >= 24 && (id - 24) % 12 == 0)
                            keyBox.addSectionHeading (juce::String (model::scale::modeName (static_cast<model::scale::Mode> (2 + (id - 24) / 12))));
                        keyBox.addItem (u (k), ++id);
                    }
                    keyBox.setTextWhenNothingSelected ("Choose...");
                    keyBox.setTitle (spec.label);
                    keyBox.onChange = [this] { refreshStatus(); };
                    addField (spec.field, keyBox);
                    break;
                }
                case SongFieldKind::date:
                {
                    for (int i = 0; i < 12; ++i)
                        monthBox.addItem (monthNames[i], i + 1);
                    for (int d = 1; d <= 31; ++d)
                        dayBox.addItem (juce::String (d), d);
                    const auto thisYear = juce::Time::getCurrentTime().getYear();
                    for (int y = thisYear + 1; y >= firstYear; --y)
                        yearBox.addItem (juce::String (y), y);
                    monthBox.setTextWhenNothingSelected ("Month");
                    dayBox.setTextWhenNothingSelected ("Day");
                    yearBox.setTextWhenNothingSelected ("Year");
                    monthBox.setTitle ("Month recorded");
                    dayBox.setTitle ("Day recorded");
                    yearBox.setTitle ("Year recorded");
                    for (auto* b : { &monthBox, &dayBox, &yearBox })
                    {
                        b->onChange = [this] { refreshStatus(); };
                        dateRow.addAndMakeVisible (*b);
                    }
                    addField (spec.field, dateRow);
                    break;
                }
            }
        }

        if (mode == Mode::newSong)
        {
            startBox.addItem ("Empty song", 1);
            startBox.addItem ("Demo song", 2);
            startBox.addItem ("Basic template (drums, bass, keys)", 3);   // FL's templates (ADR-0075)
            templates = listTemplates (studio.templatesFolder());
            if (! templates.isEmpty())
            {
                startBox.addSectionHeading ("Your templates");
                for (int i = 0; i < templates.size(); ++i)
                    startBox.addItem (templates[i].getFileNameWithoutExtension(), firstTemplateId + i);
            }
            startBox.setSelectedId (1, juce::dontSendNotification);
            startBox.setTitle ("Start from");
            addAndMakeVisible (startBox);
        }

        // Starting BPM: a draft until Save / Create; the same command as the transport tempo.
        bpmBox.setCaption ({});
        bpmBox.setSuffix ("");
        bpmBox.setTitle ("Starting BPM");
        bpmBox.setTooltip ("Tempo at the start of the song: click to type, drag, or use - and +. Later tempo changes stay in place.");
        bpmBox.onChange = [this] (double) { refreshStatus(); };
        bpmDown.setLabel ({});
        bpmDown.setTitle ("Slower");
        bpmDown.setTooltip ("1 BPM slower");
        bpmDown.onClick = [this] { setDraftBpm (std::round (bpmBox.getValue()) - 1.0); };
        bpmUp.setLabel ({});
        bpmUp.setTitle ("Faster");
        bpmUp.setTooltip ("1 BPM faster");
        bpmUp.onClick = [this] { setDraftBpm (std::round (bpmBox.getValue()) + 1.0); };
        for (auto* c : std::initializer_list<juce::Component*> { &bpmDown, &bpmBox, &bpmUp })
            bpmRow.addAndMakeVisible (*c);
        addAndMakeVisible (bpmRow);
        // New Song edits only its pending song: it starts from the default tempo, never the old song's.
        setDraftBpm (mode == Mode::edit ? studio.project().bpm : model::Project {}.bpm);

        fillButton.setLabel ("Fill empty credits");
        fillButton.setFlat (true);
        fillButton.setTooltip ("Put the songwriter's name in every empty credit");
        fillButton.onClick = [this] { fillEmptyCredits(); };
        todayButton.setLabel ("Today");
        todayButton.setFlat (true);
        todayButton.setTooltip ("Set the date recorded to today");
        todayButton.onClick = [this] { setDate (s8 (juce::Time::getCurrentTime().formatted ("%Y-%m-%d"))); };
        confirmButton.setLabel (mode == Mode::newSong ? "Create song" : "Save");
        confirmButton.setToggleState (true, juce::dontSendNotification);   // the primary action carries the accent
        confirmButton.setTooltip (mode == Mode::newSong ? "Clear the project and start the new song with this info"
                                                        : "Keep these changes (undo with Ctrl+Z)");
        confirmButton.onClick = [this] { (void) confirm(); };
        cancelButton.setLabel ("Cancel");
        cancelButton.setFlat (true);
        cancelButton.onClick = [this] { close(); };
        for (auto* b : { &fillButton, &todayButton, &confirmButton, &cancelButton })
            addAndMakeVisible (*b);

        // Lyrics tab (ADR-0203): one draft with the info; every text change passes the lock gate.
        tabs.setTitle ("Song info sections");
        tabs.onChange = [this] (int i) { showTab (i == 1 ? Tab::lyrics : Tab::info); };
        addAndMakeVisible (tabs);
        sheetEditor.setMultiLine (true, true);
        sheetEditor.setReturnKeyStartsNewLine (true);
        sheetEditor.setScrollbarsShown (true);
        sheetEditor.setTabKeyUsedAsCharacter (false);
        sheetEditor.setFont (font (type::body));
        sheetEditor.setIndents (10, 8);
        sheetEditor.setInputRestrictions (static_cast<int> (model::lyrics::maxSheetBytes));
        sheetEditor.setTitle ("Lyrics sheet");
        sheetEditor.setDescription ("The whole lyric. Use [Verse], [Chorus] headings to match the song's markers.");
        sheetEditor.setTextToShowWhenEmpty ("Type or paste the lyrics. [Verse] / [Chorus] headings line up with markers when placed.",
                                            colour::textFaint);
        sheetEditor.onTextChange = [this]
        {
            // The shared gate: a locked sheet takes no edit, whatever path (typing, paste, cut, drop) it came from.
            if (sheetLocked() && sheetEditor.getText() != lastSheetText)
            {
                sheetEditor.setText (lastSheetText, false);
                status = "The lyrics are locked. Unlock them to edit.";
                repaint();
                return;
            }
            lastSheetText = sheetEditor.getText();
            plan.reset();
            refreshLyricsControls();
        };
        lockButton.onClick = [this] { setSheetLocked (! sheetLocked()); };
        lockButton.setTooltip ("Lock the sheet against edits (copy still works). Unlock to edit again.");
        copyButton.setLabel ("Copy");
        placeButton.setLabel ("Place on lyrics lane...");
        alignButton.setLabel ("Align to melody...");
        useTimedButton.setLabel ("Use timed lyrics as sheet");
        copyButton.setFlat (true);
        copyButton.setTooltip ("Copy the lyrics sheet to the clipboard");
        copyButton.onClick = [this] { copySheet(); };
        placeButton.setTooltip ("Preview where each line goes on the lyrics lane before placing anything");
        placeButton.onClick = [this] { previewPlacement(); };
        applyPlaceButton.setToggleState (true, juce::dontSendNotification);
        applyPlaceButton.onClick = [this] { (void) applyPlacement(); };
        alignButton.setFlat (true);
        alignButton.setTooltip ("Preview syllables under a melody's notes, then apply. The sheet itself never changes.");
        alignButton.onClick = [this] { showAlignDialog(); };
        useTimedButton.setFlat (true);
        useTimedButton.setTooltip ("Copy the timed lyrics lane into this sheet (only stored when you Save)");
        useTimedButton.onClick = [this] { (void) setDraftSheet (u (model::lyrics::legacySheetPreview (studio.project()))); };
        barsBox.addItem ("1 bar per line", 1);
        barsBox.addItem ("2 bars per line", 2);
        barsBox.addItem ("4 bars per line", 4);
        barsBox.setSelectedId (1, juce::dontSendNotification);
        barsBox.setTitle ("Bars per line");
        barsBox.onChange = [this] { if (plan) previewPlacement(); };
        startBarBox.setCaption ({});
        startBarBox.setTitle ("Start at bar");
        startBarBox.setValue (1.0, false);
        startBarBox.onChange = [this] (double) { if (plan) previewPlacement(); };
        for (auto* c : std::initializer_list<juce::Component*> { &sheetEditor, &lockButton, &copyButton, &placeButton, &applyPlaceButton,
                                                                  &alignButton, &useTimedButton, &barsBox, &startBarBox })
            addChildComponent (*c);
        if (mode == Mode::edit)
        {
            const auto& sheet = studio.project().lyricsSheet;
            sheetEditor.setText (u (sheet.text), false);
        }
        lastSheetText = sheetEditor.getText();

        // Starting values: the song's own info, then the remembered names for anything empty.
        auto info = mode == Mode::edit ? studio.project().info : model::SongInfo {};
        const auto defaults = rememberedDefaults (settings);
        for (const auto& spec : model::songFields())
            if (info[spec.field].empty() && (spec.kind != SongFieldKind::optional || mode == Mode::newSong))
                info[spec.field] = defaults[spec.field];   // an old song never gains a stage or album name by opening this
        if (mode == Mode::newSong)
            info[SongField::dateRecorded] = s8 (juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));
        else if (info[SongField::title].empty() && studio.file() != juce::File())
            info[SongField::title] = s8 (studio.file().getFileNameWithoutExtension());
        setInfo (info);

        const auto height = introHeight
                          + 3 * (headerHeight + space::sm) + 2 * space::sm   // headers, and the gaps between groups
                          + (rowsFor (SongFieldGroup::song, mode == Mode::newSong) + rowsFor (SongFieldGroup::credits, false)
                             + rowsFor (SongFieldGroup::performers, false)) * (fieldHeight + space::md)
                          + previewHeight + space::md
                          + space::sm + footerHeight;
        setSize (dialogWidth, height);
        setWantsKeyboardFocus (false);
    }

    SongInfoDialog::~SongInfoDialog() = default;

    void SongInfoDialog::addField (SongField id, juce::Component& c)
    {
        fields.push_back ({ id, {}, &c });
        addAndMakeVisible (c);
    }

    // Values -------------------------------------------------------------------------------------------
    juce::String SongInfoDialog::dateText() const
    {
        const int y = yearBox.getSelectedId(), m = monthBox.getSelectedId(), d = dayBox.getSelectedId();
        if (y == 0 || m == 0 || d == 0)
            return {};
        return juce::String (y) + "-" + juce::String (m).paddedLeft ('0', 2) + "-" + juce::String (d).paddedLeft ('0', 2);
    }

    void SongInfoDialog::setDate (const std::string& iso)
    {
        if (! model::isIsoDate (iso))
        {
            for (auto* b : { &yearBox, &monthBox, &dayBox })
                b->setSelectedId (0, juce::dontSendNotification);
        }
        else
        {
            const auto text = u (iso);
            yearBox.setSelectedId (text.substring (0, 4).getIntValue(), juce::dontSendNotification);
            monthBox.setSelectedId (text.substring (5, 7).getIntValue(), juce::dontSendNotification);
            dayBox.setSelectedId (text.substring (8, 10).getIntValue(), juce::dontSendNotification);
        }
        refreshStatus();
    }

    model::SongInfo SongInfoDialog::currentInfo() const
    {
        model::SongInfo info;
        for (const auto& spec : model::songFields())
        {
            switch (spec.kind)
            {
                case SongFieldKind::text:
                case SongFieldKind::person:
                case SongFieldKind::optional: info[spec.field] = s8 (editors[static_cast<size_t> (spec.field)].getText()); break;
                case SongFieldKind::release: info[spec.field] = s8 (releaseBox.getText()); break;
                case SongFieldKind::key:     info[spec.field] = s8 (keyBox.getText()); break;
                case SongFieldKind::date:    info[spec.field] = s8 (dateText()); break;
            }
        }
        return info;
    }

    void SongInfoDialog::setInfo (const model::SongInfo& raw)
    {
        const auto info = model::sanitised (raw);
        auto select = [] (juce::ComboBox& box, const std::vector<std::string>& list, const std::string& v)
        {
            const auto it = std::find (list.begin(), list.end(), v);
            box.setSelectedId (it == list.end() ? 0 : static_cast<int> (it - list.begin()) + 1, juce::dontSendNotification);
        };
        for (const auto& spec : model::songFields())
        {
            switch (spec.kind)
            {
                case SongFieldKind::text:
                case SongFieldKind::person:
                case SongFieldKind::optional: editors[static_cast<size_t> (spec.field)].setText (u (info[spec.field]), false); break;
                case SongFieldKind::release: select (releaseBox, model::releaseTypes(), info[spec.field]); break;
                case SongFieldKind::key:     select (keyBox, model::songKeys(), info[spec.field]); break;
                case SongFieldKind::date:    setDate (info[spec.field]); break;
            }
        }
        updateConditionalFields();
        refreshStatus();
    }

    void SongInfoDialog::setDraftBpm (double bpm)
    {
        if (! std::isfinite (bpm))
            return;
        bpmBox.setValue (std::clamp (bpm, 20.0, 999.0), false);
        refreshStatus();
    }

    juce::String SongInfoDialog::albumPreviewText() const
    {
        const auto info = currentInfo();
        if (const auto tag = model::albumTag (info); ! tag.empty())
            return u (tag);
        return "Missing: " + u (model::albumTagMissing (info));
    }

    void SongInfoDialog::updateConditionalFields()
    {
        // Album title is always visible on the Info tab so Album, EP and Single tracks can keep
        // one consistent album title (required for Album/EP, optional for Single).
        auto& album = editors[static_cast<size_t> (SongField::albumTitle)];
        const bool show = tab == Tab::info;
        if (album.isVisible() != show)
            album.setVisible (show);
        repaint();
    }

    void SongInfoDialog::fillEmptyCredits()
    {
        auto info = currentInfo();
        const auto name = info[SongField::songwriter];
        if (model::cleanSongText (name).empty())
        {
            status = "Type the songwriter's name first, then fill the other credits with it.";
            editors[static_cast<size_t> (SongField::songwriter)].grabKeyboardFocus();
            repaint();
            return;
        }
        const auto filled = model::fillEmptyPeople (info, name);
        setInfo (info);
        if (filled == 0)
            status = "Every credit already has a name.";
        repaint();
    }

    void SongInfoDialog::refreshStatus()
    {
        const auto problems = model::songInfoProblems (currentInfo());
        if (problems.empty())
            status = mode == Mode::newSong ? "Ready. The current project will be cleared." : "Complete.";
        else if (problems.size() == 1)
            status = "1 field to fill: " + juce::String (model::songFieldSpec (problems.front()).label);
        else
            status = juce::String (static_cast<int> (problems.size())) + " fields to fill";
        if (! problems.empty() && mode == Mode::edit)
            status << ". Save keeps what is filled in.";
        if (mode == Mode::edit && std::abs (bpmBox.getValue() - studio.project().bpm) > 1.0e-9)
            status << "  Tempo " << juce::String (studio.project().bpm, 1) << " -> " << juce::String (bpmBox.getValue(), 1) << " BPM on Save.";
        if (dayBox.getSelectedId() > 0 && monthBox.getSelectedId() > 0 && yearBox.getSelectedId() > 0 && dateText().isNotEmpty()
            && ! model::isIsoDate (s8 (dateText())))
            status = monthNames[monthBox.getSelectedId() - 1] + juce::String (" ") + juce::String (yearBox.getSelectedId())
                   + " has no day " + juce::String (dayBox.getSelectedId()) + ".";
        repaint();
    }

    bool SongInfoDialog::confirm()
    {
        const auto info = model::sanitised (currentInfo());
        const auto problems = model::songInfoProblems (currentInfo());
        // Committing an Album or EP needs its title, in Edit too (ADR-0202). Other gaps in an
        // old song may stay; only this rule is checked here so nothing else is forced.
        const bool albumMissing = std::find (problems.begin(), problems.end(), SongField::albumTitle) != problems.end();
        if (albumMissing && mode == Mode::edit)
        {
            showProblems = true;
            refreshStatus();
            status = "Album title is required for an Album or EP.";
            editors[static_cast<size_t> (SongField::albumTitle)].grabKeyboardFocus();
            repaint();
            return false;
        }
        for (const auto badField : { SongField::trackNumber, SongField::discNumber })
        {
            if (std::find (problems.begin(), problems.end(), badField) != problems.end())
            {
                showProblems = true;
                refreshStatus();
                status = u (model::songFieldProblem (badField, currentInfo()[badField]));
                editors[static_cast<size_t> (badField)].grabKeyboardFocus();
                repaint();
                return false;
            }
        }
        // A new song needs every field. Editing later saves what is there, so the info can be
        // finished over time (songs from before song info existed open with it empty).
        if (! problems.empty() && mode == Mode::newSong)
        {
            showProblems = true;
            refreshStatus();
            for (const auto& f : fields)
                if (f.id == problems.front())
                {
                    auto* target = f.control == &dateRow ? static_cast<juce::Component*> (&monthBox) : f.control;
                    target->grabKeyboardFocus();
                    break;
                }
            return false;
        }

        remember (settings, info);
        if (mode == Mode::newSong)
        {
            const auto start = startBox.getSelectedId();
            if (start >= firstTemplateId && start - firstTemplateId < templates.size())
            {
                model::Project fromTemplate;
                if (const auto r = loadProject (templates[start - firstTemplateId], fromTemplate); r.failed())
                {
                    status = "Could not read the template: " + u (r.message());
                    repaint();
                    return false;
                }
                if (beforeNewSong)
                    beforeNewSong();
                studio.newSongFrom (std::move (fromTemplate), info);
            }
            else
            {
                if (beforeNewSong)
                    beforeNewSong();
                if (start == 3)
                {
                    auto basic = basicTemplate();
                    basic.roleRules = studio.newSongRules();
                    studio.newSongFrom (std::move (basic), info);
                }
                else
                    studio.newSong (start == 2, info);
            }
            // The new song's starting tempo: the pending song only, never the closed one.
            if (std::abs (studio.project().bpm - bpmBox.getValue()) > 1.0e-9)
            {
                studio.project().setTempo (bpmBox.getValue());
                studio.changed();
            }
            // The draft sheet and its lock belong to the new song (part of creating it, not an undo step).
            if (sheetEditor.getText().isNotEmpty() || draftLocked)
            {
                (void) model::lyrics::setSheetText (studio.project(), s8 (sheetEditor.getText()));
                (void) model::lyrics::setSheetLocked (studio.project(), draftLocked);
                studio.changed();
            }
            studio.setMessage ("New song: " + u (info[SongField::title]));
        }
        else
        {
            // Info, tempo and sheet in one undo step; a locked sheet keeps its stored text.
            (void) studio.setSongInfoTempoAndSheet (info, bpmBox.getValue(), s8 (draftSheet()));
            const auto left = static_cast<int> (model::songInfoProblems (info).size());
            studio.setMessage (left == 0 ? juce::String ("Song info saved")
                                         : "Song info saved, " + juce::String (left) + (left == 1 ? " field" : " fields")
                                               + " still to fill (File > Song info, or click the song title)");
        }
        close();
        return true;
    }

    // Lyrics tab ------------------------------------------------------------------------------------------
    void SongInfoDialog::setInfoControlsVisible (bool v)
    {
        for (const auto& f : fields)
            if (f.id != SongField::albumTitle)
                f.control->setVisible (v);
        for (auto* c : std::initializer_list<juce::Component*> { &bpmRow, &fillButton, &todayButton })
            c->setVisible (v);
        startBox.setVisible (v && mode == Mode::newSong);
        updateConditionalFields();
    }

    void SongInfoDialog::showTab (Tab t)
    {
        tab = t;
        tabs.setSelected (t == Tab::lyrics ? 1 : 0, false);
        setInfoControlsVisible (t == Tab::info);
        for (auto* c : std::initializer_list<juce::Component*> { &sheetEditor, &lockButton, &copyButton, &placeButton,
                                                                  &alignButton, &barsBox, &startBarBox })
            c->setVisible (t == Tab::lyrics);
        refreshLyricsControls();
        if (t == Tab::lyrics && sheetEditor.isShowing())
            sheetEditor.grabKeyboardFocus();
        repaint();
    }

    bool SongInfoDialog::sheetLocked() const noexcept
    {
        return mode == Mode::edit ? studio.project().lyricsSheet.locked : draftLocked;
    }

    bool SongInfoDialog::setDraftSheet (const juce::String& text)
    {
        if (sheetLocked())
        {
            status = "The lyrics are locked. Unlock them to edit.";
            repaint();
            return false;
        }
        const auto clean = u (model::lyrics::cleanSheet (s8 (text)));
        sheetEditor.setText (clean, true);   // onTextChange records it
        return true;
    }

    void SongInfoDialog::setSheetLocked (bool locked)
    {
        if (mode == Mode::edit)
        {
            const auto draft = s8 (sheetEditor.getText());
            (void) studio.setLyricsSheetLocked (locked, &draft);   // locking keeps what is on screen
            sheetEditor.setText (u (studio.project().lyricsSheet.text), false);
        }
        else
        {
            draftLocked = locked;
        }
        lastSheetText = sheetEditor.getText();
        status = locked ? "Lyrics locked. Copy and placement still work." : "Lyrics unlocked.";
        refreshLyricsControls();
        repaint();
    }

    void SongInfoDialog::copySheet()
    {
        juce::SystemClipboard::copyTextToClipboard (draftSheet());
        status = "Lyrics copied.";
        repaint();
    }

    void SongInfoDialog::previewPlacement()
    {
        const auto& song = studio.project();
        const double beat = (std::round (startBarBox.getValue()) - 1.0) * song.beatsPerBar();
        plan = model::lyrics::planPlacement (song, s8 (draftSheet()), beat, std::max (1, barsBox.getSelectedId()));
        refreshLyricsControls();
        repaint();
    }

    bool SongInfoDialog::applyPlacement()
    {
        if (! plan || plan->lines.empty() || mode != Mode::edit)
            return false;
        // Re-plan from the current song so a stale preview never writes over changed lanes.
        const auto fresh = model::lyrics::planPlacement (studio.project(), s8 (draftSheet()), plan->startBeat, plan->barsPerLine);
        if (fresh.displacedLines != plan->displacedLines || fresh.lines.size() != plan->lines.size())
        {
            plan = fresh;
            status = "The lyrics lane changed. Check the new preview, then apply.";
            refreshLyricsControls();
            repaint();
            return false;
        }
        const auto placed = studio.placeLyricsSheet (fresh);
        status = juce::String (placed) + (placed == 1 ? " line" : " lines") + " placed on the lyrics lane (undo with Ctrl+Z).";
        plan.reset();
        refreshLyricsControls();
        repaint();
        return placed > 0;
    }

    juce::String SongInfoDialog::placementSummary() const
    {
        if (! plan)
            return "Place on lyrics lane shows where every line goes before anything changes.";
        const auto bpb = std::max (1.0, static_cast<double> (studio.project().beatsPerBar()));
        juce::String s;
        s << static_cast<int> (plan->lines.size()) << (plan->lines.size() == 1 ? " line" : " lines")
          << ", bars " << juce::String (static_cast<int> (plan->startBeat / bpb) + 1) << " to "
          << juce::String (static_cast<int> (std::ceil (plan->endBeat / bpb))) << ", " << plan->barsPerLine
          << (plan->barsPerLine == 1 ? " bar" : " bars") << " per line, a free bar for each blank line.";
        if (! plan->matchedHeadings.empty())
        {
            juce::StringArray names;
            for (const auto& h : plan->matchedHeadings)
                names.add ("[" + u (h) + "]");
            s << "\nMatched to markers: " << names.joinIntoString (", ") << ".";
        }
        if (! plan->unmatchedHeadings.empty())
        {
            juce::StringArray names;
            for (const auto& h : plan->unmatchedHeadings)
                names.add ("[" + u (h) + "]");
            s << "\nNo marker for " << names.joinIntoString (", ") << ": placed in order, the heading is never sung.";
        }
        if (! plan->overlongLines.empty())
            s << "\n" << static_cast<int> (plan->overlongLines.size()) << " overlong line(s) will be cut at "
              << static_cast<int> (model::lyrics::maxLineBytes) << " bytes.";
        if (plan->displacedLines > 0)
            s << "\nReplaces " << plan->displacedLines << " existing lane line(s) where these land.";
        if (plan->unchangedLines > 0)
            s << "\n" << plan->unchangedLines << " line(s) are already placed exactly; they are not duplicated.";
        if (mode != Mode::edit)
            s << "\nPlacement is available after the song is created.";
        return s;
    }

    void SongInfoDialog::refreshLyricsControls()
    {
        const bool onLyrics = tab == Tab::lyrics;
        const bool locked = sheetLocked();
        sheetEditor.setReadOnly (locked);
        sheetEditor.setCaretVisible (! locked);
        lockButton.setLabel (locked ? "Unlock" : "Lock");
        lockButton.setTitle (locked ? "Unlock lyrics" : "Lock lyrics");
        lockButton.setToggleState (locked, juce::dontSendNotification);
        const bool hasText = sheetEditor.getText().trim().isNotEmpty();
        copyButton.setEnabled (hasText);
        placeButton.setEnabled (hasText && mode == Mode::edit);
        alignButton.setEnabled (hasText && mode == Mode::edit && ! alignCandidates().empty());
        const bool legacy = mode == Mode::edit && ! hasText && ! locked && ! studio.project().lyrics.empty();
        useTimedButton.setVisible (onLyrics && legacy);
        const bool canApply = plan && ! plan->lines.empty() && ! plan->laneFull && mode == Mode::edit;
        applyPlaceButton.setVisible (onLyrics && canApply);
        if (canApply)
            applyPlaceButton.setLabel (plan->displacedLines > 0 ? "Replace " + juce::String (plan->displacedLines) + " and place"
                                                                : juce::String ("Apply placement"));
    }

    std::vector<model::Id> SongInfoDialog::alignCandidates() const
    {
        std::vector<model::Id> out;
        const auto& song = studio.project();
        if (const auto* pat = song.findPattern (studio.selectedPattern()))
            for (const auto& inst : song.instruments)
                if (const auto it = pat->notes.find (inst.id); it != pat->notes.end() && ! it->second.empty())
                    out.push_back (inst.id);
        return out;
    }

    juce::String SongInfoDialog::alignmentPreviewText (model::Id instrument, int fromLine) const
    {
        const auto& song = studio.project();
        if (draftSheet() != u (song.lyricsSheet.text))
            return "Save the lyrics sheet first: alignment uses the saved sheet.";
        const auto plan = model::lyricalign::plan (song, instrument, studio.selectedPattern(), model::invalidId, fromLine);
        juce::String t;
        t << plan.tokens.size() << " syllables, " << plan.onsets.size() << " melody notes";
        if (plan.chordOnsets > 0) t << ", " << plan.chordOnsets << " chords (the top note takes the syllable)";
        t << ".\n";
        if (plan.unassignedSyllables > 0) t << plan.unassignedSyllables << " syllables have no note here; they wait for another passage.\n";
        if (plan.surplusNotes > 0) t << plan.surplusNotes << " notes get no syllable.\n";
        if (plan.replacesExisting) t << "This replaces the earlier alignment for this melody in this pattern.\n";
        t << "Correct a split by typing hyphens in the sheet (hap-py); type _ to hold a syllable over a note.\n\n";
        int shown = 0;
        for (size_t i = 0; i < plan.alignment.syllables.size() && shown < 48; ++i, ++shown)
        {
            const auto& syl = plan.alignment.syllables[i];
            const auto& o = plan.onsets[i];
            t << "Beat " << juce::String (o.beat + 1.0, 2) << "  " << u (model::fretboard::noteName (o.key)) << "  "
              << (syl.extend ? juce::String ("(held)") : u (syl.text) + (syl.hyphen ? " -" : "")) << "\n";
        }
        return t;
    }

    bool SongInfoDialog::applyAlignment (model::Id instrument, int fromLine)
    {
        auto& song = studio.project();
        if (mode != Mode::edit || draftSheet() != u (song.lyricsSheet.text))
            return false;
        const auto plan = model::lyricalign::plan (song, instrument, studio.selectedPattern(), model::invalidId, fromLine);
        if (plan.alignment.syllables.empty())
            return false;
        studio.checkpoint();
        model::lyricalign::apply (song, plan);
        studio.changed();
        studio.setMessage ("Aligned " + juce::String (static_cast<int> (plan.alignment.syllables.size())) + " syllables to the melody");
        return true;
    }

    void SongInfoDialog::showAlignDialog()
    {
        const auto candidates = alignCandidates();
        if (candidates.empty())
            return;
        auto* w = new juce::AlertWindow ("Align to melody", "Choose the melody and where in the sheet it starts. Nothing changes until you apply.",
                                         juce::MessageBoxIconType::NoIcon, this);
        juce::StringArray names;
        for (const auto id : candidates)
            if (const auto* inst = studio.project().findInstrument (id))
                names.add (u (inst->name));
        w->addComboBox ("melody", names, "Melody");
        juce::StringArray lines;
        std::vector<int> lineIndex;
        {
            const auto all = juce::StringArray::fromLines (u (studio.project().lyricsSheet.text));
            for (int i = 0; i < all.size(); ++i)
                if (all[i].trim().isNotEmpty())
                {
                    lines.add ("Line " + juce::String (i + 1) + ": " + all[i].substring (0, 40));
                    lineIndex.push_back (i);
                }
        }
        if (lines.isEmpty()) { lines.add ("Line 1"); lineIndex.push_back (0); }
        w->addComboBox ("from", lines, "Start at");
        auto* preview = new juce::TextEditor ("preview");
        preview->setMultiLine (true);
        preview->setReadOnly (true);
        preview->setSize (460, 220);
        w->addCustomComponent (preview);
        auto refresh = [this, w, preview, candidates, lineIndex]
        {
            const auto mi = w->getComboBoxComponent ("melody")->getSelectedItemIndex();
            const auto li = w->getComboBoxComponent ("from")->getSelectedItemIndex();
            preview->setText (alignmentPreviewText (candidates[static_cast<size_t> (std::max (0, mi))], lineIndex[static_cast<size_t> (std::max (0, li))]), false);
        };
        w->getComboBoxComponent ("melody")->onChange = refresh;
        w->getComboBoxComponent ("from")->onChange = refresh;
        refresh();
        w->addButton ("Apply", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<SongInfoDialog> (this), w, preview, candidates, lineIndex] (int result)
            {
                std::unique_ptr<juce::AlertWindow> owned (w);
                std::unique_ptr<juce::TextEditor> ownedPreview (preview);
                if (safe == nullptr || result != 1)
                    return;
                const auto mi = std::max (0, w->getComboBoxComponent ("melody")->getSelectedItemIndex());
                const auto li = std::max (0, w->getComboBoxComponent ("from")->getSelectedItemIndex());
                (void) safe->applyAlignment (candidates[static_cast<size_t> (mi)], lineIndex[static_cast<size_t> (li)]);
            }), false);
    }

    void SongInfoDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);   // the window deletes itself and this form
    }

    // Layout and drawing --------------------------------------------------------------------------------
    void SongInfoDialog::layoutGroup (juce::Rectangle<int>& area, SongFieldGroup group, juce::Rectangle<int>& header)
    {
        header = area.removeFromTop (headerHeight);
        area.removeFromTop (space::sm);
        const auto columnWidth = (area.getWidth() - (columns - 1) * space::lg) / columns;
        int column = 0;
        juce::Rectangle<int> row;
        auto next = [&]
        {
            if (column == 0)
            {
                row = area.removeFromTop (fieldHeight);
                area.removeFromTop (space::md);
            }
            auto cell = row.removeFromLeft (columnWidth);
            row.removeFromLeft (space::lg);
            column = (column + 1) % columns;
            return cell;
        };
        for (auto& f : fields)
        {
            if (model::songFieldSpec (f.id).group != group)
                continue;
            f.area = next();
            f.control->setBounds (f.area.withTrimmedTop (labelHeight + space::xs));
        }
        if (group == SongFieldGroup::song)
        {
            bpmArea = next();
            bpmRow.setBounds (bpmArea.withTrimmedTop (labelHeight + space::xs));
            auto r = bpmRow.getLocalBounds();
            const auto h = r.getHeight();
            bpmDown.setBounds (r.removeFromLeft (h));
            bpmUp.setBounds (r.removeFromRight (h));
            r.reduce (space::xs, 0);
            bpmBox.setBounds (r);
        }
        if (group == SongFieldGroup::song && mode == Mode::newSong)
        {
            startArea = next();
            startBox.setBounds (startArea.withTrimmedTop (labelHeight + space::xs));
        }
        if (group == SongFieldGroup::song)
        {
            area.removeFromTop (space::xs);
            previewArea = area.removeFromTop (previewHeight);
            area.removeFromTop (space::md);
        }
    }

    void SongInfoDialog::resized()
    {
        // Tabs sit at the right of the title row; both pages share the footer and its one draft.
        tabs.setBounds (getLocalBounds().reduced (space::xl, 0).removeFromTop (introHeight).withTrimmedTop (space::lg)
                            .removeFromTop (size::controlHeight).removeFromRight (240));
        {
            auto page = getLocalBounds().reduced (space::xl, 0);
            page.removeFromTop (introHeight);
            page.removeFromBottom (footerHeight + space::sm);
            auto top = page.removeFromTop (size::controlHeight);
            lockButton.setBounds (top.removeFromLeft (110));
            top.removeFromLeft (space::sm);
            copyButton.setBounds (top.removeFromLeft (90));
            top.removeFromLeft (space::sm);
            alignButton.setBounds (top.removeFromRight (190));
            useTimedButton.setBounds (top.removeFromLeft (230));
            page.removeFromTop (space::xs);
            lyricsInfoArea = page.removeFromTop (labelHeight + space::xs);
            previewTextArea = page.removeFromBottom (84);
            page.removeFromBottom (space::sm);
            auto row = page.removeFromBottom (size::controlHeight);
            page.removeFromBottom (space::sm);
            sheetArea = page;
            sheetEditor.setBounds (sheetArea);
            startBarLabel = row.removeFromLeft (84);
            startBarBox.setBounds (row.removeFromLeft (80));
            row.removeFromLeft (space::sm);
            barsBox.setBounds (row.removeFromLeft (150));
            row.removeFromLeft (space::sm);
            applyPlaceButton.setBounds (row.removeFromRight (230));
            row.removeFromRight (space::sm);
            placeButton.setBounds (row.removeFromRight (210));
        }

        auto area = getLocalBounds().reduced (space::xl, 0);
        area.removeFromTop (introHeight);
        layoutGroup (area, SongFieldGroup::song, songHeader);
        area.removeFromTop (space::sm);
        layoutGroup (area, SongFieldGroup::credits, creditsHeader);
        area.removeFromTop (space::sm);
        layoutGroup (area, SongFieldGroup::performers, performersHeader);

        const auto fillWidth = 170;
        fillButton.setBounds (creditsHeader.withTrimmedLeft (creditsHeader.getWidth() - fillWidth).withTrimmedBottom (space::xs).withSizeKeepingCentre (fillWidth, size::smallControl + 2));

        // Month, day and year share the date cell; Today sits in its label row.
        auto date = dateRow.getLocalBounds();
        const auto third = (date.getWidth() - 2 * space::xs) / 3;
        monthBox.setBounds (date.removeFromLeft (third + 20));
        date.removeFromLeft (space::xs);
        dayBox.setBounds (date.removeFromLeft (third - 30));
        date.removeFromLeft (space::xs);
        yearBox.setBounds (date);
        for (const auto& f : fields)
            if (f.control == &dateRow)
                todayButton.setBounds (f.area.withHeight (labelHeight + 2).removeFromRight (72).translated (0, -2));

        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::xl, space::lg);
        confirmButton.setBounds (footer.removeFromRight (140));
        footer.removeFromRight (space::sm);
        cancelButton.setBounds (footer.removeFromRight (100));
    }

    void SongInfoDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto intro = getLocalBounds().reduced (space::xl, 0).removeFromTop (introHeight).withTrimmedTop (space::lg);
        const auto editorial = currentLook().editorialHeadings;
        g.setColour (colour::text);
        g.setFont (editorial ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText (mode == Mode::newSong ? "New song" : "Song info", intro.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (mode == Mode::newSong
                        ? "Every field is required. Names you enter are offered again next time. Type None for a role nobody played."
                        : "Change anything, any time. Empty fields can be filled in later. Type None for a role nobody played.",
                    intro.removeFromTop (18), juce::Justification::centredLeft, true);

        if (tab == Tab::lyrics)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label, Weight::medium));
            juce::String note;
            if (sheetLocked())
                note = "Locked: copy and placement still work. Unlock to edit.";
            else if (sheetEditor.getText().isEmpty() && ! studio.project().lyrics.empty() && mode == Mode::edit)
                note = "This song has timed lyrics on the lane but no sheet yet. Nothing changes until you Save.";
            else
                note = "Separate from the timed lyrics lane. Headings like [Chorus] line up with markers when placed.";
            g.drawText (note, lyricsInfoArea, juce::Justification::centredLeft, true);
            g.drawText ("Start at bar", startBarLabel, juce::Justification::centredLeft, true);
            if (! previewTextArea.isEmpty())
            {
                const auto card = previewTextArea.toFloat();
                g.setColour (colour::raised);
                g.fillRoundedRectangle (card, size::radius);
                g.setColour (plan && plan->displacedLines > 0 ? colour::warning : colour::accent);
                g.fillRoundedRectangle (card.withWidth (3.0f), 1.5f);
                g.setColour (colour::text);
                g.setFont (font (type::label));
                g.drawFittedText (placementSummary(), previewTextArea.reduced (space::md, space::xs), juce::Justification::topLeft, 4);
            }
        }
        else
        {
        for (const auto& [header, title] : { std::pair { songHeader, "Song" }, std::pair { creditsHeader, "Credits" },
                                             std::pair { performersHeader, "Performers" } })
        {
            g.setColour (colour::text);
            g.setFont (editorial ? displayFont (type::title + 3.0f) : font (type::label, Weight::semibold));
            g.drawText (editorial ? juce::String (title) : juce::String (title).toUpperCase(), header, juce::Justification::centredLeft);
            g.setColour (colour::hairline);
            g.fillRect (header.getX(), header.getBottom() - 1, header.getWidth(), 1);
        }

        const auto info = currentInfo();
        const auto problems = model::songInfoProblems (info);
        for (const auto& f : fields)
        {
            const auto& spec = model::songFieldSpec (f.id);
            if (! f.control->isVisible())
                continue;   // the album title cell is empty for a Single
            auto label = f.area.withHeight (labelHeight);
            g.setColour (colour::textDim);
            g.setFont (font (type::label, Weight::medium));
            const auto labelText = f.id == SongField::stageName ? juce::String ("Stage name (optional)")
                                 : f.id == SongField::albumTitle ? (model::releaseNeedsAlbumTitle (info)
                                                                       ? juce::String ("Album title (required)")
                                                                       : juce::String ("Album title (optional)"))
                                 : f.id == SongField::trackNumber ? juce::String ("Track # (e.g. 1/12)")
                                 : f.id == SongField::discNumber  ? juce::String ("Disc # (e.g. 1/1)")
                                 : juce::String (spec.label);
            g.drawText (labelText, label, juce::Justification::centredLeft, true);
            if (showProblems && f.id == SongField::albumTitle
                && std::find (problems.begin(), problems.end(), SongField::albumTitle) != problems.end())
            {
                g.setColour (colour::danger);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText ("Required", label, juce::Justification::centredRight, true);
            }
            if (showProblems && f.control != &dateRow)   // the date row has Today there; its outline shows the problem
                if (const auto problem = model::songFieldProblem (f.id, info[f.id]); ! problem.empty())
                {
                    g.setColour (colour::danger);
                    g.setFont (font (type::caption, Weight::medium));
                    g.drawText (problem == "Required." || spec.kind == SongFieldKind::person ? juce::String ("Required") : u (problem),
                                label, juce::Justification::centredRight, true);
                }
        }
        if (mode == Mode::newSong)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label, Weight::medium));
            g.drawText ("Start from", startArea.withHeight (labelHeight), juce::Justification::centredLeft);
        }

        // Starting BPM label: "Starting BPM" when the song has later tempo changes.
        {
            const bool hasMap = ! studio.project().tempoPoints.empty();
            g.setColour (colour::textDim);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (hasMap ? "Starting BPM (later changes stay)" : "Starting BPM", bpmArea.withHeight (labelHeight),
                        juce::Justification::centredLeft, true);
        }

        // Album tag preview: the exact value every export writes (model::albumTag).
        if (! previewArea.isEmpty())
        {
            const auto card = previewArea.toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, size::radius);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (card.withWidth (3.0f), 1.5f);
            auto text = previewArea.reduced (space::md, space::xs);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText ("Album tag preview", text.removeFromTop (18), juce::Justification::centredLeft);
            const auto tag = model::albumTag (info);
            g.setColour (tag.empty() ? colour::textDim : colour::text);
            g.setFont (font (type::body, Weight::semibold));
            g.drawText (albumPreviewText(), text, juce::Justification::centredLeft, true);
        }

        }   // info tab

        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::xl, space::lg);
        g.setColour (colour::hairline);
        g.fillRect (0, footer.getY() - space::lg, getWidth(), 1);
        const bool ready = model::isSongInfoComplete (currentInfo());
        g.setColour (showProblems && ! ready ? colour::danger : colour::textDim);
        g.setFont (font (type::label, Weight::medium));
        g.drawText (status, footer.withTrimmedRight (260), juce::Justification::centredLeft, true);
    }

    void SongInfoDialog::paintOverChildren (juce::Graphics& g)
    {
        if (! showProblems || tab != Tab::info)
            return;
        const auto info = currentInfo();
        g.setColour (colour::danger);
        const auto problems = model::songInfoProblems (info);
        for (const auto& f : fields)
            if (f.control->isVisible() && std::find (problems.begin(), problems.end(), f.id) != problems.end())
                g.drawRoundedRectangle (f.control->getBounds().toFloat().expanded (1.0f), size::radiusSmall + 1.0f, 1.5f);
    }
}
