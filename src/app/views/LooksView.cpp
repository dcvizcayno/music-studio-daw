#include "LooksView.h"

#include "../SetupSettings.h"
#include "../ui/InstrumentIcons.h"
#include "../ui/TablerIcons.h"

#include <ms/model/InstrumentIcons.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace pal = model::palette;
    namespace th = model::theme;

    namespace
    {
        juce::Colour tokenOf (const th::ThemeDocument& doc, const char* name)
        {
            const auto it = doc.colours.find (name);
            if (it != doc.colours.end())
                return juce::Colour (it->second);
            return looks().front().colours.at (juce::String (name));
        }

        juce::String fiveCodesOf (const th::ThemeDocument& doc)
        {
            juce::StringArray codes;
            for (const char* t : { "canvas", "panel", "control", "text", "accent" })
            {
                const auto it = doc.colours.find (t);
                codes.add (th::formatFileHex (it != doc.colours.end() ? it->second : 0xFF000000u, false));
            }
            return codes.joinIntoString (" ");
        }

        juce::String originLabel (ThemeManager::Origin o)
        {
            switch (o)
            {
                case ThemeManager::Origin::builtIn:  return "built-in";
                case ThemeManager::Origin::user:     return "mine";
                case ThemeManager::Origin::imported: return "imported";
            }
            return {};
        }

        bool matchesSearch (const ThemeManager::CatalogEntry& e, const juce::String& query)
        {
            const auto q = query.trim().toLowerCase();
            if (q.isEmpty())
                return true;
            if (juce::String::fromUTF8 (e.theme.name.c_str()).toLowerCase().contains (q)) return true;
            if (juce::String::fromUTF8 (e.theme.creator.c_str()).toLowerCase().contains (q)) return true;
            if (juce::String::fromUTF8 (e.theme.description.c_str()).toLowerCase().contains (q)) return true;
            if (juce::String::fromUTF8 (e.id.c_str()).toLowerCase().contains (q)) return true;
            for (const auto& tag : e.theme.tags)
                if (juce::String::fromUTF8 (tag.c_str()).toLowerCase().contains (q)) return true;
            return false;
        }
    }

    // ---------------------------------------------------------------------- TokenRow
    struct LooksView::TokenRow final : public juce::Component
    {
        TokenRow (std::string tokenName, bool allowAlphaFlag)
            : name (std::move (tokenName)), allowAlpha (allowAlphaFlag)
        {
            hexEditor.setFont (monoFont (type::caption));
            hexEditor.setIndents (6, 4);
            hexEditor.setTitle (juce::String::fromUTF8 (name.c_str()));
            hexEditor.setTooltip (allowAlpha ? "Hex colour #RRGGBB or #RRGGBBAA (alpha last)" : "Opaque 6-digit hex colour #RRGGBB");
            hexEditor.onReturnKey = [this] { commitText(); };
            hexEditor.onFocusLost = [this] { commitText(); };
            addAndMakeVisible (hexEditor);

            resetBtn.setTooltip ("Reset " + juce::String::fromUTF8 (name.c_str()) + " to original value");
            resetBtn.onClick = [this] { if (onReset) onReset (name); };
            addAndMakeVisible (resetBtn);
        }

        void setValues (pal::Argb currentVal, pal::Argb originalVal)
        {
            current = currentVal;
            original = originalVal;
            const bool changed = (current != original);
            const bool showAlpha = allowAlpha && (((current >> 24) & 0xFFu) != 0xFFu);
            const auto text = juce::String::fromUTF8 (th::formatFileHex (current, showAlpha).c_str());
            if (! hexEditor.hasKeyboardFocus (true))
                hexEditor.setText (text, false);
            resetBtn.setEnabled (changed);
            invalid = false;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            auto sw = r.removeFromLeft (24).reduced (2).toFloat();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (sw, 4.0f);
            g.setColour (juce::Colour (current));
            g.fillRoundedRectangle (sw, 4.0f);
            g.setColour (invalid ? colour::danger : (current != original ? colour::accent : colour::line));
            g.drawRoundedRectangle (sw.reduced (0.5f), 4.0f, current != original ? 1.5f : 1.0f);

            r.removeFromLeft (6);
            auto labelArea = r.removeFromLeft (112);
            g.setColour (current != original ? colour::accent : colour::text);
            g.setFont (font (type::caption, current != original ? Weight::semibold : Weight::medium));
            g.drawText (juce::String::fromUTF8 (name.c_str()) + (current != original ? " *" : ""),
                        labelArea, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromLeft (24 + 6 + 112);
            resetBtn.setBounds (r.removeFromRight (52).reduced (0, 2));
            r.removeFromRight (4);
            hexEditor.setBounds (r.reduced (0, 2));
        }

        void lookAndFeelChanged() override
        {
            hexEditor.applyColourToAllText (colour::text);
            repaint();
        }

        std::string name;
        bool allowAlpha = false;
        bool invalid = false;
        pal::Argb current = 0xFF000000u, original = 0xFF000000u;
        juce::TextEditor hexEditor;
        juce::TextButton resetBtn { "Reset" };
        std::function<void (const std::string&, pal::Argb)> onCommit;
        std::function<void (const std::string&)> onReset;

    private:
        void commitText()
        {
            const auto parsed = th::parseFileHex (hexEditor.getText().trim().toStdString(), allowAlpha);
            if (! parsed)
            {
                invalid = true;
                repaint();
                return;
            }
            invalid = false;
            if (*parsed != current && onCommit)
                onCommit (name, *parsed);
            repaint();
        }
    };

    // ---------------------------------------------------------------------- LooksView
    LooksView::LooksView (ThemeManager* mgr, juce::PropertiesFile* settings)
        : manager (mgr != nullptr ? mgr : ThemeManager::globalInstance()),
          appSettings (settings)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Theme Manager");

        // Top controls
        reducedMotionSwitch.setToggleState (setup::reducedMotionEnabled(), juce::dontSendNotification);
        reducedMotionSwitch.setTooltip ("Reduce reel spin, needle ballistics and decorative motion across editors");
        reducedMotionSwitch.onClick = [this]
        {
            const bool on = reducedMotionSwitch.getToggleState();
            setup::setReducedMotionEnabled (on);
            if (appSettings != nullptr)
            {
                appSettings->setValue (setup::key::reducedMotion, on);
                appSettings->saveIfNeeded();
            }
        };
        addAndMakeVisible (reducedMotionSwitch);

        undoApplyButton.setTooltip ("Return to the previous confirmed Look");
        undoApplyButton.onClick = [this]
        {
            if (manager != nullptr)
            {
                const auto r = manager->undoApply();
                statusBanner = r.message;
                refresh();
            }
        };
        addAndMakeVisible (undoApplyButton);

        resetAppearanceButton.setTooltip ("Reset active Look back to Studio Night");
        resetAppearanceButton.onClick = [this]
        {
            if (manager != nullptr)
            {
                const auto r = manager->resetAppearance();
                statusBanner = r.message;
                refresh();
            }
        };
        addAndMakeVisible (resetAppearanceButton);

        rescanButton.setTooltip ("Rescan external JSON themes from Themes/User");
        rescanButton.onClick = [this] { if (manager != nullptr) { manager->rescan(); statusBanner = "Rescanned Themes/User folder."; refresh(); } };
        addAndMakeVisible (rescanButton);

        openFolderButton.setTooltip ("Open the Themes folder in your file manager");
        openFolderButton.onClick = [this]
        {
            const auto dir = manager != nullptr ? manager->themesRoot() : setup::themesRootFolder();
            dir.createDirectory();
            dir.revealToUser();
        };
        addAndMakeVisible (openFolderButton);

        importButton.setTooltip ("Import a single .mrtheme.json, a .mrthemes.json pack, or a legacy reference file");
        importButton.onClick = [this] { openImportDialog(); };
        addAndMakeVisible (importButton);

        exportPackButton.setTooltip ("Export all visible valid Looks into one portable .mrthemes.json pack");
        exportPackButton.onClick = [this] { exportPackDialog(); };
        addAndMakeVisible (exportPackButton);

        newLookButton.setTooltip ("Start a fresh Look from two or five hex codes or the current Look");
        newLookButton.onClick = [this]
        {
            if (const auto* sel = selectedEntry())
                beginEditingLook (sel->id);
            else if (! snap.entries.empty())
                beginEditingLook (snap.entries.front().id);
            draftDoc.id = th::generateUserThemeId();
            draftDoc.name = "New Custom Look";
            draftDoc.revision = 1;
            draftOriginal = draftDoc;
            draftExpectedFileHash.clear();
            draftIsNew = true;
            draftDirty = false;
            undoStack.clear();
            redoStack.clear();
            syncDraftControlsFromModel();
            nameField.grabKeyboardFocus();
            repaint();
        };
        addAndMakeVisible (newLookButton);

        // Preview recovery bar
        keepPreviewButton.setTooltip ("Keep and apply the previewed Look");
        keepPreviewButton.onClick = [this]
        {
            if (manager == nullptr)
                return;
            if (draftDirty && snap.previewTheme && th::canonicalContentEqual (*snap.previewTheme, draftDoc))
            {
                (void) saveCurrentDraft (true);
            }
            else if (snap.previewTheme)
            {
                if (manager->findEntry (snap.previewTheme->id).has_value())
                    statusBanner = manager->applyConfirmedLook (snap.previewTheme->id, true).message;
                else
                    statusBanner = manager->saveUserTheme (*snap.previewTheme, {}, true, ThemeManager::Origin::user).message;
            }
            refresh();
        };
        revertPreviewButton.setTooltip ("Cancel Live Preview and restore the previous confirmed Look (Escape)");
        revertPreviewButton.onClick = [this] { revertActivePreview(); };
        addChildComponent (keepPreviewButton);
        addChildComponent (revertPreviewButton);

        // Legacy repair banner
        repairLegacyButton.setTooltip ("Load your legacy customLook values into the editor for repair");
        repairLegacyButton.onClick = [this]
        {
            const auto lines = juce::StringArray::fromLines (snap.legacyCustomRaw);
            setDraft (lines.size() > 0 ? lines[0] : "Repaired Look",
                      lines.size() > 1 ? lines[1] : "#0C0E12 #8B7CFF");
            statusBanner = "Loaded legacy customLook into Make Your Own. Adjust hex codes and Save to complete repair.";
            repaint();
        };
        addChildComponent (repairLegacyButton);

        // Filter & search
        filterBar.setTitle ("Filter Looks");
        filterBar.onChange = [this] (int idx)
        {
            currentFilter = static_cast<Filter> (juce::jlimit (0, 5, idx));
            rebuildFilteredList();
            if (onNeedsLayout) onNeedsLayout();
            repaint();
        };
        addAndMakeVisible (filterBar);

        searchField.setFont (font (type::body));
        searchField.setIndents (8, 5);
        searchField.setTitle ("Search Looks");
        searchField.setTextToShowWhenEmpty ("Search by name, creator, tag...", colour::textFaint);
        searchField.onTextChange = [this]
        {
            rebuildFilteredList();
            if (onNeedsLayout) onNeedsLayout();
            repaint();
        };
        addAndMakeVisible (searchField);

        // Selected Look management bar
        applyBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry())
            {
                if (manager != nullptr)
                    statusBanner = manager->applyConfirmedLook (e->id, true).message;
                else if (onUseLook)
                    onUseLook (juce::String::fromUTF8 (e->id.c_str()));
                refresh();
            }
        };
        previewBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry(); e != nullptr && manager != nullptr)
            {
                statusBanner = manager->startPreview (e->theme, 15).message;
                refresh();
            }
        };
        editBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry())
                beginEditingLook (e->id);
        };
        duplicateBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry(); e != nullptr && manager != nullptr)
            {
                const auto r = manager->duplicateLook (e->id);
                statusBanner = r.message;
                if (r.ok)
                    selectedId = r.id;
                refresh();
            }
        };
        renameBtn.onClick = [this] { renameSelectedLook(); };
        favoriteBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry(); e != nullptr && manager != nullptr)
            {
                manager->setFavorite (e->id, ! e->favorite);
                refresh();
            }
        };
        exportBtn.onClick = [this] { exportSelectedLook(); };
        shareBtn.onClick = [this] { showSharePreviewDialog(); };
        revealBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry(); e != nullptr && e->file.existsAsFile())
                e->file.revealToUser();
        };
        restorePrevBtn.onClick = [this]
        {
            if (const auto* e = selectedEntry(); e != nullptr && manager != nullptr)
            {
                statusBanner = manager->restorePreviousVersion (e->id).message;
                refresh();
            }
        };
        trashBtn.onClick = [this] { trashSelectedLook(); };
        undoTrashBtn.onClick = [this]
        {
            if (manager != nullptr)
            {
                statusBanner = manager->undoTrash().message;
                refresh();
            }
        };
        for (auto* b : { &applyBtn, &previewBtn, &editBtn, &duplicateBtn, &renameBtn, &favoriteBtn,
                         &exportBtn, &shareBtn, &revealBtn, &restorePrevBtn, &trashBtn, &undoTrashBtn })
            addAndMakeVisible (*b);

        // Draft editor fields
        nameField.setTextToShowWhenEmpty ("Name, e.g. Midnight Mint", colour::textFaint);
        nameField.setTitle ("Look name");
        coloursField.setTextToShowWhenEmpty ("Make Your Own: 2 codes (#canvas #accent) or 5 codes (#canvas #panel #control #text #accent)", colour::textFaint);
        coloursField.setTitle ("Make Your Own hex codes");
        descriptionField.setTextToShowWhenEmpty ("Short description (optional, <= 500 chars)", colour::textFaint);
        descriptionField.setTitle ("Description");
        creatorField.setTextToShowWhenEmpty ("Creator (optional, plain text)", colour::textFaint);
        creatorField.setTitle ("Creator");
        tagsField.setTextToShowWhenEmpty ("Tags, comma-separated (optional, <= 20)", colour::textFaint);
        tagsField.setTitle ("Tags");

        for (auto* f : { &nameField, &coloursField, &descriptionField, &creatorField, &tagsField })
        {
            f->setFont (font (type::body));
            f->setIndents (8, 5);
            addAndMakeVisible (*f);
        }

        nameField.onTextChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.name = nameField.getText().trim().toStdString();
            draftDirty = true;
            updateDraftValidation();
        };
        descriptionField.onTextChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.description = descriptionField.getText().trim().toStdString();
            draftDirty = true;
            updateDraftValidation();
        };
        creatorField.onTextChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.creator = creatorField.getText().trim().toStdString();
            draftDirty = true;
            updateDraftValidation();
        };
        tagsField.onTextChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.tags.clear();
            juce::StringArray parts;
            parts.addTokens (tagsField.getText(), ",", {});
            for (auto p : parts)
            {
                p = p.trim();
                if (p.isNotEmpty())
                    draftDoc.tags.push_back (p.toStdString());
            }
            draftDirty = true;
            updateDraftValidation();
        };
        coloursField.onTextChange = [this]
        {
            if (suppressDraftCallbacks) return;
            updateDraftFromMakeYourOwn();
        };

        darkSwitch.onClick = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.dark = darkSwitch.getToggleState();
            draftDirty = true;
            updateDraftValidation();
        };
        editorialSwitch.onClick = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.editorialHeadings = editorialSwitch.getToggleState();
            draftDirty = true;
            updateDraftValidation();
        };
        glowSwitch.onClick = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.glow = glowSwitch.getToggleState();
            draftDirty = true;
            updateDraftValidation();
        };
        for (auto* sw : { &darkSwitch, &editorialSwitch, &glowSwitch })
            addAndMakeVisible (*sw);

        for (auto* sl : { &radiusSlider, &radiusSmallSlider })
        {
            sl->setSliderStyle (juce::Slider::LinearHorizontal);
            sl->setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 22);
            sl->setRange (0.0, 24.0, 1.0);
            addAndMakeVisible (*sl);
        }
        radiusSlider.setTitle ("Corner radius");
        radiusSmallSlider.setTitle ("Small corner radius");
        radiusSlider.onValueChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.radius = radiusSlider.getValue();
            if (draftDoc.radiusSmall > draftDoc.radius)
            {
                draftDoc.radiusSmall = draftDoc.radius;
                radiusSmallSlider.setValue (draftDoc.radiusSmall, juce::dontSendNotification);
            }
            draftDirty = true;
            updateDraftValidation();
        };
        radiusSmallSlider.onValueChange = [this]
        {
            if (suppressDraftCallbacks) return;
            pushDraftUndoState();
            draftDoc.radiusSmall = std::min (draftDoc.radius, radiusSmallSlider.getValue());
            draftDirty = true;
            updateDraftValidation();
        };

        tokenGroupBar.setTitle ("Token colour group");
        tokenGroupBar.onChange = [this] (int idx)
        {
            currentTokenGroup = static_cast<TokenGroup> (juce::jlimit (0, 7, idx));
            syncTokenRows();
            if (onNeedsLayout) onNeedsLayout();
            resized();
            repaint();
        };
        addAndMakeVisible (tokenGroupBar);

        draftUndoBtn.onClick = [this] { draftUndo(); };
        draftRedoBtn.onClick = [this] { draftRedo(); };
        draftResetAllBtn.onClick = [this]
        {
            pushDraftUndoState();
            draftDoc = draftOriginal;
            draftDirty = false;
            syncDraftControlsFromModel();
            repaint();
        };
        draftRepairBtn.onClick = [this] { triggerRepairPreview(); };
        draftPreviewBtn.onClick = [this] { applyDraftToLivePreview(); };
        saveButton.onClick = [this] { (void) saveCurrentDraft (false); };
        saveAndApplyButton.onClick = [this] { (void) saveCurrentDraft (true); };
        saveAsButton.onClick = [this]
        {
            auto copy = draftDoc;
            copy.id = th::generateUserThemeId();
            copy.revision = 1;
            if (manager != nullptr)
            {
                const auto r = manager->saveUserTheme (copy, {}, false, ThemeManager::Origin::user);
                statusBanner = r.message;
                if (r.ok)
                {
                    selectedId = r.id;
                    beginEditingLook (r.id);
                    refresh();
                }
            }
        };
        discardDraftButton.onClick = [this] { discardDraftAndRevertPreview(); };
        for (auto* b : { &draftUndoBtn, &draftRedoBtn, &draftResetAllBtn, &draftRepairBtn,
                         &draftPreviewBtn, &saveButton, &saveAndApplyButton, &saveAsButton, &discardDraftButton })
            addAndMakeVisible (*b);

        // Publish confirmed Look controls
        publishSwitch.setTooltip ("Optional: atomically publish current-look.json on confirmed Look changes (off by default)");
        publishSwitch.onClick = [this]
        {
            if (manager == nullptr) return;
            if (publishSwitch.getToggleState())
            {
                if (snap.publishFolder != juce::File() && snap.publishFolder.isDirectory())
                {
                    statusBanner = manager->setPublishConfig (true, snap.publishFolder).message;
                    refresh();
                }
                else
                {
                    choosePublishFolder();
                }
            }
            else
            {
                manager->stopPublishing();
                statusBanner = "Stopped publishing current-look.json.";
                refresh();
            }
        };
        publishFolderBtn.onClick = [this] { choosePublishFolder(); };
        stopPublishBtn.onClick = [this]
        {
            if (manager != nullptr)
            {
                manager->stopPublishing();
                statusBanner = "Stopped publishing current-look.json.";
                refresh();
            }
        };
        addAndMakeVisible (publishSwitch);
        addAndMakeVisible (publishFolderBtn);
        addAndMakeVisible (stopPublishBtn);

        if (manager != nullptr)
            manager->addListener (this);

        refresh();
        if (! snap.entries.empty())
            beginEditingLook (snap.activeId);
        setSize (width, height);
    }

    LooksView::~LooksView()
    {
        if (manager != nullptr)
            manager->removeListener (this);
    }

    void LooksView::themeChanged (const ThemeManager::CatalogSnapshot& s)
    {
        snap = s;
        rebuildFilteredList();
        syncSelectedActionButtons();
        const bool showPreview = snap.previewActive;
        keepPreviewButton.setVisible (showPreview);
        revertPreviewButton.setVisible (showPreview);
        repairLegacyButton.setVisible (snap.legacyCustomRepairAvailable);
        publishSwitch.setToggleState (snap.publishEnabled, juce::dontSendNotification);
        stopPublishBtn.setEnabled (snap.publishEnabled);
        undoApplyButton.setEnabled (! snap.previousActiveId.empty());
        undoTrashBtn.setVisible (snap.canUndoTrash);
        if (onNeedsLayout)
            onNeedsLayout();
        repaint();
    }

    void LooksView::externalActiveThemeModified (const std::string& id,
                                                 const th::ThemeDocument& updated,
                                                 const std::string&)
    {
        if (draftDirty && draftDoc.id == id)
        {
            statusBanner = "Active Look was edited externally while you have local changes. Use Reload (Rescan) or Save As New to keep both.";
        }
        else
        {
            statusBanner = "Detected external edit to '" + juce::String::fromUTF8 (updated.name.c_str())
                           + "'. Previewing for 15s — Keep & Apply or Revert.";
        }
        repaint();
    }

    void LooksView::refresh()
    {
        if (manager != nullptr)
        {
            snap = manager->snapshot();
        }
        else
        {
            // Fallback snapshot directly from compiled looks() when used without a ThemeManager
            snap = {};
            snap.activeId = currentLook().id.toStdString();
            for (const auto& l : looks())
            {
                ThemeManager::CatalogEntry e;
                e.id = l.id.toStdString();
                e.origin = th::isReservedFactoryId (e.id) ? ThemeManager::Origin::builtIn : ThemeManager::Origin::user;
                e.readOnly = (e.origin == ThemeManager::Origin::builtIn);
                e.theme = lookToThemeDocument (l);
                e.contrast = th::validateContrast (e.theme.colours);
                e.status = e.contrast.passes() ? ThemeManager::EntryStatus::ok : ThemeManager::EntryStatus::contrastFailed;
                snap.entries.push_back (std::move (e));
            }
        }
        if (selectedId.empty())
            selectedId = snap.activeId;
        rebuildFilteredList();
        syncSelectedActionButtons();
        keepPreviewButton.setVisible (snap.previewActive);
        revertPreviewButton.setVisible (snap.previewActive);
        repairLegacyButton.setVisible (snap.legacyCustomRepairAvailable);
        publishSwitch.setToggleState (snap.publishEnabled, juce::dontSendNotification);
        stopPublishBtn.setEnabled (snap.publishEnabled);
        undoApplyButton.setEnabled (! snap.previousActiveId.empty());
        undoTrashBtn.setVisible (snap.canUndoTrash);
        reducedMotionSwitch.setToggleState (setup::reducedMotionEnabled(), juce::dontSendNotification);
        repaint();
    }

    void LooksView::rebuildFilteredList()
    {
        filtered.clear();
        const auto query = searchField.getText();
        for (const auto& e : snap.entries)
        {
            bool ok = true;
            switch (currentFilter)
            {
                case Filter::all:       ok = true; break;
                case Filter::builtIn:   ok = (e.origin == ThemeManager::Origin::builtIn); break;
                case Filter::myLooks:   ok = (e.origin == ThemeManager::Origin::user); break;
                case Filter::imported:  ok = (e.origin == ThemeManager::Origin::imported); break;
                case Filter::favorites: ok = e.favorite; break;
                case Filter::issues:    ok = (e.status != ThemeManager::EntryStatus::ok); break;
            }
            if (ok && matchesSearch (e, query))
                filtered.push_back (e);
        }
        if (selectedEntry() == nullptr && ! filtered.empty())
            selectedId = filtered.front().id;
    }

    const ThemeManager::CatalogEntry* LooksView::selectedEntry() const
    {
        for (const auto& e : filtered)
            if (e.id == selectedId)
                return &e;
        for (const auto& e : snap.entries)
            if (e.id == selectedId)
                return &e;
        return nullptr;
    }

    void LooksView::syncSelectedActionButtons()
    {
        const auto* e = selectedEntry();
        const bool has = (e != nullptr);
        const bool valid = has && (e->status == ThemeManager::EntryStatus::ok);
        const bool editable = has && ! e->readOnly;
        applyBtn.setEnabled (valid);
        previewBtn.setEnabled (valid && manager != nullptr);
        editBtn.setEnabled (has);
        duplicateBtn.setEnabled (has && manager != nullptr);
        renameBtn.setEnabled (editable && manager != nullptr);
        favoriteBtn.setEnabled (has && manager != nullptr);
        favoriteBtn.setButtonText (has && e->favorite ? "Unfavorite" : "Favorite");
        exportBtn.setEnabled (valid && manager != nullptr);
        shareBtn.setEnabled (valid && manager != nullptr);
        revealBtn.setEnabled (has && e->file.existsAsFile());
        restorePrevBtn.setEnabled (editable && manager != nullptr && manager->hasPreviousVersion (e->id));
        trashBtn.setEnabled (editable && manager != nullptr);
    }

    // ---------------------------------------------------------------------- Draft editing
    void LooksView::beginEditingLook (const std::string& id)
    {
        const ThemeManager::CatalogEntry* src = nullptr;
        for (const auto& e : snap.entries)
            if (e.id == id) { src = &e; break; }
        if (src == nullptr)
            return;

        draftDoc = src->theme;
        if (src->readOnly || th::isReservedFactoryId (draftDoc.id))
        {
            // Editing a built-in creates a new editable user draft (never touches built-in)
            draftDoc.id = th::generateUserThemeId();
            draftDoc.name = src->theme.name + " Custom";
            draftDoc.revision = 1;
            draftExpectedFileHash.clear();
            draftIsNew = true;
        }
        else
        {
            draftExpectedFileHash = src->fileHash;
            draftIsNew = false;
        }
        draftOriginal = draftDoc;
        draftDirty = false;
        undoStack.clear();
        redoStack.clear();
        syncDraftControlsFromModel();
        repaint();
    }

    void LooksView::setDraft (const juce::String& name, const juce::String& codes)
    {
        suppressDraftCallbacks = true;
        nameField.setText (name, false);
        coloursField.setText (codes, false);
        suppressDraftCallbacks = false;
        draftDoc.name = name.trim().toStdString();
        updateDraftFromMakeYourOwn();
    }

    juce::String LooksView::draftCodes() const
    {
        return fiveCodesOf (draftDoc);
    }

    void LooksView::pushDraftUndoState()
    {
        undoStack.push_back (draftDoc);
        if (undoStack.size() > 64u)
            undoStack.erase (undoStack.begin());
        redoStack.clear();
        draftUndoBtn.setEnabled (! undoStack.empty());
        draftRedoBtn.setEnabled (false);
    }

    void LooksView::draftUndo()
    {
        if (undoStack.empty()) return;
        redoStack.push_back (draftDoc);
        draftDoc = undoStack.back();
        undoStack.pop_back();
        draftDirty = ! th::canonicalContentEqual (draftDoc, draftOriginal);
        syncDraftControlsFromModel();
    }

    void LooksView::draftRedo()
    {
        if (redoStack.empty()) return;
        undoStack.push_back (draftDoc);
        draftDoc = redoStack.back();
        redoStack.pop_back();
        draftDirty = ! th::canonicalContentEqual (draftDoc, draftOriginal);
        syncDraftControlsFromModel();
    }

    void LooksView::syncDraftControlsFromModel()
    {
        suppressDraftCallbacks = true;
        nameField.setText (juce::String::fromUTF8 (draftDoc.name.c_str()), false);
        descriptionField.setText (juce::String::fromUTF8 (draftDoc.description.c_str()), false);
        creatorField.setText (juce::String::fromUTF8 (draftDoc.creator.c_str()), false);
        juce::StringArray tags;
        for (const auto& t : draftDoc.tags)
            tags.add (juce::String::fromUTF8 (t.c_str()));
        tagsField.setText (tags.joinIntoString (", "), false);
        coloursField.setText (fiveCodesOf (draftDoc), false);
        darkSwitch.setToggleState (draftDoc.dark, juce::dontSendNotification);
        editorialSwitch.setToggleState (draftDoc.editorialHeadings, juce::dontSendNotification);
        glowSwitch.setToggleState (draftDoc.glow, juce::dontSendNotification);
        radiusSlider.setValue (draftDoc.radius, juce::dontSendNotification);
        radiusSmallSlider.setValue (draftDoc.radiusSmall, juce::dontSendNotification);
        suppressDraftCallbacks = false;

        syncTokenRows();
        updateDraftValidation();
    }

    std::vector<const char*> LooksView::tokensForGroup (TokenGroup g) const
    {
        switch (g)
        {
            case TokenGroup::surfaces:      return { "canvas", "panel", "raised" };
            case TokenGroup::controlStates: return { "control", "controlHover", "controlDown" };
            case TokenGroup::lines:         return { "hairline", "line", "lineStrong" };
            case TokenGroup::text:          return { "text", "textDim", "textFaint" };
            case TokenGroup::signal:        return { "accent", "accentSoft", "onAccent", "playhead", "record", "success", "warning", "danger", "mute", "solo" };
            case TokenGroup::grid:          return { "gridBar", "gridBeat", "gridStep", "blackKeyRow", "whiteKeyRow" };
            case TokenGroup::meters:        return { "meterLow", "meterMid", "meterHigh", "meterTrack" };
            case TokenGroup::bands:         return { "onContent", "band1", "band2", "band3", "band4", "band5", "band6", "band7" };
        }
        return {};
    }

    void LooksView::syncTokenRows()
    {
        tokenRows.clear();
        const auto toks = tokensForGroup (currentTokenGroup);
        for (const char* t : toks)
        {
            const bool allowAlpha = (std::string_view (t) == "accentSoft");
            auto* row = tokenRows.add (new TokenRow (t, allowAlpha));
            const auto curIt = draftDoc.colours.find (t);
            const auto orgIt = draftOriginal.colours.find (t);
            row->setValues (curIt != draftDoc.colours.end() ? curIt->second : 0xFF000000u,
                            orgIt != draftOriginal.colours.end() ? orgIt->second : 0xFF000000u);
            row->onCommit = [this] (const std::string& tok, pal::Argb val)
            {
                pushDraftUndoState();
                draftDoc.colours[tok] = val;
                draftDirty = true;
                syncTokenRows();
                updateDraftValidation();
            };
            row->onReset = [this] (const std::string& tok)
            {
                if (const auto it = draftOriginal.colours.find (tok); it != draftOriginal.colours.end())
                {
                    pushDraftUndoState();
                    draftDoc.colours[tok] = it->second;
                    draftDirty = ! th::canonicalContentEqual (draftDoc, draftOriginal);
                    syncTokenRows();
                    updateDraftValidation();
                }
            };
            addAndMakeVisible (row);
        }
    }

    void LooksView::updateDraftFromMakeYourOwn()
    {
        makeYourOwnResult.reset();
        const auto input = pal::parsePalette (coloursField.getText().toStdString());
        if (! input)
        {
            updateDraftValidation();
            return;
        }
        makeYourOwnResult = pal::derive (*input);
        pushDraftUndoState();
        draftDoc.dark = makeYourOwnResult->dark;
        draftDoc.colours = makeYourOwnResult->colours;
        draftDirty = true;
        suppressDraftCallbacks = true;
        darkSwitch.setToggleState (draftDoc.dark, juce::dontSendNotification);
        suppressDraftCallbacks = false;
        syncTokenRows();
        updateDraftValidation();
    }

    void LooksView::updateDraftValidation()
    {
        draftErrors = th::validateDocument (draftDoc);
        draftContrast = th::validateContrast (draftDoc.colours);
        const bool valid = draftErrors.empty() && draftContrast.passes();
        saveButton.setEnabled (valid);
        saveAndApplyButton.setEnabled (valid);
        saveAsButton.setEnabled (valid && manager != nullptr);
        draftPreviewBtn.setEnabled (valid && manager != nullptr);
        draftRepairBtn.setEnabled (! draftContrast.passes());
        draftUndoBtn.setEnabled (! undoStack.empty());
        draftRedoBtn.setEnabled (! redoStack.empty());
        draftResetAllBtn.setEnabled (draftDirty);
        discardDraftButton.setEnabled (draftDirty || isPreviewActive());
        repaint();
    }

    bool LooksView::isPreviewActive() const noexcept
    {
        return manager != nullptr && manager->isPreviewActive();
    }

    void LooksView::applyDraftToLivePreview()
    {
        if (manager == nullptr)
            return;
        const auto r = manager->startPreview (draftDoc, 15);
        statusBanner = r.message;
        refresh();
    }

    void LooksView::revertActivePreview()
    {
        if (manager != nullptr && manager->isPreviewActive())
        {
            manager->revertPreview (true);
            statusBanner = "Reverted Live Preview to your previous confirmed Look.";
            refresh();
        }
    }

    bool LooksView::saveCurrentDraft (bool alsoApply)
    {
        updateDraftValidation();
        if (! draftErrors.empty() || ! draftContrast.passes())
        {
            statusBanner = "Draft cannot be saved until validation and contrast checks pass.";
            repaint();
            return false;
        }

        if (manager == nullptr)
        {
            if (onSaveLook)
                onSaveLook (juce::String::fromUTF8 (draftDoc.name.c_str()), draftCodes());
            draftDirty = false;
            return true;
        }

        if (! draftIsNew)
            draftDoc.revision = std::max (1, draftDoc.revision + 1);

        const auto res = manager->saveUserTheme (draftDoc, draftIsNew ? std::string() : draftExpectedFileHash, alsoApply, ThemeManager::Origin::user);
        statusBanner = res.message;
        if (! res.ok)
        {
            repaint();
            return false;
        }
        selectedId = res.id;
        draftIsNew = false;
        draftDirty = false;
        if (const auto saved = manager->findEntry (res.id))
        {
            draftDoc = saved->theme;
            draftOriginal = saved->theme;
            draftExpectedFileHash = saved->fileHash;
        }
        undoStack.clear();
        redoStack.clear();
        refresh();
        syncDraftControlsFromModel();
        return true;
    }

    void LooksView::discardDraftAndRevertPreview()
    {
        revertActivePreview();
        draftDoc = draftOriginal;
        draftDirty = false;
        undoStack.clear();
        redoStack.clear();
        syncDraftControlsFromModel();
        statusBanner = "Discarded unsaved draft changes.";
        repaint();
    }

    void LooksView::triggerRepairPreview()
    {
        const auto preview = th::buildRepairPreview (draftDoc);
        if (preview.changes.empty())
        {
            statusBanner = "No automatic colour repairs were needed.";
            repaint();
            return;
        }
        juce::String msg = "Repair Preview proposes these explicit changes on a copy:\n\n";
        for (const auto& ch : preview.changes)
            msg << "- " << juce::String::fromUTF8 (ch.c_str()) << "\n";
        msg << "\nApply these repairs to your draft? (Your saved file is not touched until you click Save.)";

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::InfoIcon,
            "Repair Preview",
            msg,
            "Apply to Draft",
            "Cancel",
            this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<LooksView> (this), repaired = preview.repaired] (int ok)
            {
                if (ok != 0 && safe != nullptr)
                {
                    safe->pushDraftUndoState();
                    safe->draftDoc = repaired;
                    safe->draftDirty = true;
                    safe->syncDraftControlsFromModel();
                    safe->statusBanner = "Applied Repair Preview to draft. Review and Save when ready.";
                    safe->repaint();
                }
            }));
    }

    // ---------------------------------------------------------------------- Import / Export / Share / Manage
    void LooksView::openImportDialog()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Import Look or Theme Pack", juce::File(), "*.mrtheme.json;*.mrthemes.json;*.json");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<LooksView> (this)] (const juce::FileChooser& fc)
                                  {
                                      if (safe == nullptr) return;
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile())
                                          safe->handleImportFile (f);
                                  });
    }

    void LooksView::handleImportFile (const juce::File& file)
    {
        if (manager == nullptr)
            return;
        auto plan = manager->analyzeImportFile (file);
        showImportReviewDialog (std::move (plan));
    }

    void LooksView::showImportReviewDialog (ThemeManager::ImportPlan plan)
    {
        juce::String summary;
        summary << "Source: " << plan.sourceFile.getFileName() << "\n";
        if (plan.isLegacyReference)
            summary << "Format: Legacy built-in Looks reference (glow restored for Afterglow)\n";
        else if (plan.isPack)
            summary << "Format: Theme Pack (.mrthemes.json)\n";
        else
            summary << "Format: Single Look (.mrtheme.json)\n";
        summary << "\n";

        int willImport = 0, skipped = 0, invalid = 0;
        for (const auto& item : plan.items)
        {
            const auto name = juce::String::fromUTF8 (item.sourceLabel.c_str());
            const auto diff = juce::String::fromUTF8 (item.diffSummary.c_str());
            juce::String actionText;
            switch (item.action)
            {
                case ThemeManager::ImportPlanItem::Action::importNew:       actionText = "Import"; ++willImport; break;
                case ThemeManager::ImportPlanItem::Action::keepBothNewId:   actionText = "Keep Both (new ID)"; ++willImport; break;
                case ThemeManager::ImportPlanItem::Action::replaceExisting: actionText = "Replace"; ++willImport; break;
                case ThemeManager::ImportPlanItem::Action::skip:            actionText = "Skip"; ++skipped; break;
            }
            if (item.conflict == ThemeManager::ImportPlanItem::ConflictKind::invalid)
                ++invalid;
            summary << "- " << name << " [" << actionText << "] — " << diff << "\n";
        }
        if (! plan.topLevelErrors.empty() && plan.items.empty())
            for (const auto& e : plan.topLevelErrors)
                summary << "- Error (" << juce::String::fromUTF8 (e.field.c_str()) << "): " << juce::String::fromUTF8 (e.message.c_str()) << "\n";

        if (willImport == 0)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Import Review",
                                                    summary + "\nNothing new to import (existing identical or invalid entries skipped).");
            return;
        }

        summary << "\nImport " << willImport << " valid Look(s)? (Active Look stays unchanged until you Apply.)";
        if (invalid > 0)
            summary << "\nNote: " << invalid << " invalid entry/entries will be skipped.";

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Import Review",
            summary,
            "Import Valid Entries",
            "Cancel",
            this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<LooksView> (this), p = std::move (plan)] (int ok)
            {
                if (ok != 0 && safe != nullptr && safe->manager != nullptr)
                {
                    const auto res = safe->manager->commitImportPlan (p);
                    safe->statusBanner = res.message;
                    safe->refresh();
                }
            }));
    }

    void LooksView::exportSelectedLook()
    {
        const auto* e = selectedEntry();
        if (e == nullptr || manager == nullptr)
            return;
        const auto suggested = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                   .getChildFile (juce::File::createLegalFileName (juce::String::fromUTF8 (e->theme.name.c_str())) + ".mrtheme.json");
        fileChooser = std::make_unique<juce::FileChooser> ("Export Look (.mrtheme.json)", suggested, "*.mrtheme.json");
        const auto id = e->id;
        fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safe = juce::Component::SafePointer<LooksView> (this), id] (const juce::FileChooser& fc)
                                  {
                                      if (safe == nullptr || safe->manager == nullptr) return;
                                      const auto dest = fc.getResult();
                                      if (dest != juce::File())
                                      {
                                          const auto r = safe->manager->exportSingleTheme (id, dest);
                                          safe->statusBanner = r.message;
                                          safe->repaint();
                                      }
                                  });
    }

    void LooksView::exportPackDialog()
    {
        if (manager == nullptr)
            return;
        std::vector<std::string> ids;
        for (const auto& e : filtered)
            if (e.status == ThemeManager::EntryStatus::ok)
                ids.push_back (e.id);
        if (ids.empty())
            return;
        const auto suggested = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                   .getChildFile ("Music-Studio-Looks.mrthemes.json");
        fileChooser = std::make_unique<juce::FileChooser> ("Export Collection (.mrthemes.json)", suggested, "*.mrthemes.json");
        fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safe = juce::Component::SafePointer<LooksView> (this), ids] (const juce::FileChooser& fc)
                                  {
                                      if (safe == nullptr || safe->manager == nullptr) return;
                                      const auto dest = fc.getResult();
                                      if (dest != juce::File())
                                      {
                                          const auto r = safe->manager->exportThemePack (ids, "Music Studio Looks", dest);
                                          safe->statusBanner = r.message;
                                          safe->repaint();
                                      }
                                  });
    }

    void LooksView::showSharePreviewDialog()
    {
        const auto* e = selectedEntry();
        if (e == nullptr || manager == nullptr)
            return;
        const auto json = manager->buildExportPreviewJson (e->id);
        const auto previewSnippet = juce::String::fromUTF8 (json.c_str()).substring (0, 900)
                                    + (json.size() > 900 ? "\n... (" + juce::String (static_cast<int> (json.size())) + " bytes total)" : "");
        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::InfoIcon,
            "Share Preview — Exact Portable JSON",
            "Only visual tokens, style flags, and plain-text metadata leave your machine (no paths, project data, or credentials):\n\n" + previewSnippet,
            "Save Portable File...",
            "Close",
            this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<LooksView> (this)] (int ok)
            {
                if (ok != 0 && safe != nullptr)
                    safe->exportSelectedLook();
            }));
    }

    void LooksView::renameSelectedLook()
    {
        const auto* e = selectedEntry();
        if (e == nullptr || e->readOnly || manager == nullptr)
            return;
        auto* box = new juce::AlertWindow ("Rename Look", "Rename '" + juce::String::fromUTF8 (e->theme.name.c_str())
                                           + "' (keeps its stable ID and file):", juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("name", juce::String::fromUTF8 (e->theme.name.c_str()), "New display name");
        box->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        const auto id = e->id;
        box->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<LooksView> (this), box, id] (int ok)
            {
                if (ok == 1 && safe != nullptr && safe->manager != nullptr)
                {
                    const auto nextName = box->getTextEditorContents ("name").trim().toStdString();
                    if (! nextName.empty())
                    {
                        safe->statusBanner = safe->manager->renameLook (id, nextName).message;
                        safe->refresh();
                    }
                }
            }), true);
    }

    void LooksView::trashSelectedLook()
    {
        const auto* e = selectedEntry();
        if (e == nullptr || e->readOnly || manager == nullptr)
            return;
        const auto id = e->id;
        const auto name = juce::String::fromUTF8 (e->theme.name.c_str());
        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::WarningIcon,
            "Move Look to Trash?",
            "Move '" + name + "' to managed Trash?\n\nYou can restore it with Undo Trash. Built-in Looks and external source files are never affected.",
            "Move to Trash",
            "Cancel",
            this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<LooksView> (this), id] (int ok)
            {
                if (ok != 0 && safe != nullptr && safe->manager != nullptr)
                {
                    safe->statusBanner = safe->manager->moveToTrash (id).message;
                    safe->refresh();
                }
            }));
    }

    void LooksView::choosePublishFolder()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Choose Exchange Folder for current-look.json (outside Themes)");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [safe = juce::Component::SafePointer<LooksView> (this)] (const juce::FileChooser& fc)
                                  {
                                      if (safe == nullptr || safe->manager == nullptr) return;
                                      const auto dir = fc.getResult();
                                      if (dir.isDirectory())
                                      {
                                          safe->statusBanner = safe->manager->setPublishConfig (true, dir).message;
                                          safe->refresh();
                                      }
                                      else
                                      {
                                          safe->publishSwitch.setToggleState (safe->snap.publishEnabled, juce::dontSendNotification);
                                      }
                                  });
    }

    void LooksView::showCardContextMenu (const ThemeManager::CatalogEntry& entry)
    {
        selectedId = entry.id;
        syncSelectedActionButtons();
        juce::PopupMenu m;
        m.addItem ("Apply", entry.status == ThemeManager::EntryStatus::ok, false, [this] { applyBtn.triggerClick(); });
        m.addItem ("Live Preview (15s)", entry.status == ThemeManager::EntryStatus::ok && manager != nullptr, false, [this] { previewBtn.triggerClick(); });
        m.addItem ("Edit / Customize", true, false, [this] { editBtn.triggerClick(); });
        m.addItem ("Duplicate", manager != nullptr, false, [this] { duplicateBtn.triggerClick(); });
        m.addItem ("Rename...", ! entry.readOnly && manager != nullptr, false, [this] { renameBtn.triggerClick(); });
        m.addItem (entry.favorite ? "Remove Favorite" : "Add Favorite", manager != nullptr, false, [this] { favoriteBtn.triggerClick(); });
        m.addSeparator();
        m.addItem ("Export Selected (.mrtheme.json)...", entry.status == ThemeManager::EntryStatus::ok, false, [this] { exportBtn.triggerClick(); });
        m.addItem ("Share Preview...", entry.status == ThemeManager::EntryStatus::ok, false, [this] { shareBtn.triggerClick(); });
        m.addItem ("Reveal File", entry.file.existsAsFile(), false, [this] { revealBtn.triggerClick(); });
        m.addItem ("Restore Previous Version", ! entry.readOnly && manager != nullptr && manager->hasPreviousVersion (entry.id), false, [this] { restorePrevBtn.triggerClick(); });
        m.addSeparator();
        m.addItem ("Move to Trash...", ! entry.readOnly && manager != nullptr, false, [this] { trashBtn.triggerClick(); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    // ---------------------------------------------------------------------- layout & geometry
    juce::Rectangle<int> LooksView::cardArea (size_t index) const
    {
        const int cols = std::max (1, gridColumns);
        const int gap = space::sm;
        const int w = (cardsArea.getWidth() - gap * (cols - 1)) / cols;
        const int col = static_cast<int> (index) % cols;
        const int row = static_cast<int> (index) / cols;
        return { cardsArea.getX() + col * (w + gap), cardsArea.getY() + row * (cardHeight + gap), w, cardHeight };
    }

    juce::Rectangle<int> LooksView::iconCell (size_t index) const
    {
        const int cols = std::max (1, iconColumns);
        const int gap = space::xs + 2;
        const int w = (iconsArea.getWidth() - gap * (cols - 1)) / cols;
        const int col = static_cast<int> (index) % cols;
        const int row = static_cast<int> (index) / cols;
        return { iconsArea.getX() + col * (w + gap), iconsArea.getY() + row * (iconSize + gap), w, iconSize };
    }

    int LooksView::layout (int availableWidth)
    {
        const int pad = space::lg;
        const int inner = std::max (360, availableWidth - 2 * pad);
        int y = pad;

        // 1. Header + top action row
        headerRect = { pad, y, inner, 66 };
        auto topRight = juce::Rectangle<int> (pad, y + 36, inner, 26);
        reducedMotionSwitch.setBounds (topRight.removeFromLeft (180));
        topRight.removeFromLeft (space::sm);
        auto placeBtn = [&] (juce::TextButton& b, int w) {
            if (topRight.getWidth() >= w)
            {
                b.setBounds (topRight.removeFromLeft (w));
                topRight.removeFromLeft (space::xs);
            }
            else
                b.setBounds (0, 0, 0, 0);
        };
        placeBtn (newLookButton, 82);
        placeBtn (importButton, 76);
        placeBtn (exportPackButton, 98);
        placeBtn (rescanButton, 68);
        placeBtn (openFolderButton, 134);
        placeBtn (undoApplyButton, 86);
        placeBtn (resetAppearanceButton, 118);
        y = headerRect.getBottom() + space::sm;

        // 2. Preview recovery bar (when active)
        if (snap.previewActive)
        {
            previewBarRect = { pad, y, inner, 38 };
            auto pb = previewBarRect.reduced (space::sm, 6);
            revertPreviewButton.setBounds (pb.removeFromRight (104));
            pb.removeFromRight (space::xs);
            keepPreviewButton.setBounds (pb.removeFromRight (112));
            keepPreviewButton.setVisible (true);
            revertPreviewButton.setVisible (true);
            y = previewBarRect.getBottom() + space::sm;
        }
        else
        {
            previewBarRect = {};
            keepPreviewButton.setVisible (false);
            revertPreviewButton.setVisible (false);
        }

        // 3. Legacy customLook repair banner (when needed)
        if (snap.legacyCustomRepairAvailable)
        {
            legacyBannerRect = { pad, y, inner, 38 };
            repairLegacyButton.setBounds (legacyBannerRect.reduced (space::sm, 6).removeFromRight (146));
            repairLegacyButton.setVisible (true);
            y = legacyBannerRect.getBottom() + space::sm;
        }
        else
        {
            legacyBannerRect = {};
            repairLegacyButton.setVisible (false);
        }

        // 4. Filter bar & search
        filterRect = { pad, y, inner, 30 };
        auto fr = filterRect;
        const int searchW = std::min (240, std::max (140, inner / 3));
        searchField.setBounds (fr.removeFromRight (searchW));
        fr.removeFromRight (space::sm);
        filterBar.setBounds (fr);
        y = filterRect.getBottom() + space::sm;

        // 5. Responsive Looks card grid (supports 14 + 250+ items cleanly — NO fixed row cap!)
        gridColumns = std::clamp ((inner + space::sm) / (178 + space::sm), 2, 6);
        const int cardRows = std::max (1, static_cast<int> ((filtered.size() + static_cast<size_t> (gridColumns) - 1u) / static_cast<size_t> (gridColumns)));
        const int cardsH = cardRows * cardHeight + std::max (0, cardRows - 1) * space::sm;
        y += 22; // section label
        cardsArea = { pad, y, inner, cardsH };
        y = cardsArea.getBottom() + space::sm;

        // 6. Selected Look action strip (wrapping onto 2 rows at compact widths)
        {
            int ax = pad, ay = y;
            const int bh = 26;
            auto layoutAction = [&] (juce::TextButton& b, int bw) {
                if (! b.isVisible()) return;
                if (ax + bw > pad + inner && ax > pad)
                {
                    ax = pad;
                    ay += bh + space::xs;
                }
                b.setBounds (ax, ay, bw, bh);
                ax += bw + space::xs;
            };
            layoutAction (applyBtn, 68);
            layoutAction (previewBtn, 102);
            layoutAction (editBtn, 56);
            layoutAction (duplicateBtn, 82);
            layoutAction (renameBtn, 72);
            layoutAction (favoriteBtn, 84);
            layoutAction (exportBtn, 74);
            layoutAction (shareBtn, 114);
            layoutAction (revealBtn, 88);
            layoutAction (restorePrevBtn, 122);
            layoutAction (trashBtn, 106);
            layoutAction (undoTrashBtn, 94);
            actionBarRect = { pad, y, inner, (ay - y) + bh };
            y = actionBarRect.getBottom() + space::lg;
        }

        // 7. Draft Editor (Make Your Own + Style + Advanced 39 Tokens + Local Sample Strip)
        {
            const int edTop = y;
            int ey = edTop + space::md + 24;
            const int ex = pad + space::md;
            const int ew = inner - 2 * space::md;

            // Row 1: Name + Make Your Own codes
            const int nameW = std::min (220, ew / 3);
            nameField.setBounds (ex, ey, nameW, size::controlHeight);
            coloursField.setBounds (ex + nameW + space::sm, ey, ew - nameW - space::sm, size::controlHeight);
            ey += size::controlHeight + space::xs;

            // Row 2: Description + Creator + Tags
            const int third = (ew - 2 * space::sm) / 3;
            descriptionField.setBounds (ex, ey, third, 26);
            creatorField.setBounds (ex + third + space::sm, ey, third, 26);
            tagsField.setBounds (ex + 2 * (third + space::sm), ey, ew - 2 * (third + space::sm), 26);
            ey += 26 + space::sm;

            // Row 3: Style switches + radii
            int sx = ex;
            darkSwitch.setBounds (sx, ey, 96, 26); sx += 102;
            editorialSwitch.setBounds (sx, ey, 160, 26); sx += 166;
            glowSwitch.setBounds (sx, ey, 110, 26); sx += 116;
            const int remW = std::max (140, (ex + ew) - sx);
            radiusSlider.setBounds (sx, ey, remW / 2 - 4, 26);
            radiusSmallSlider.setBounds (sx + remW / 2 + 4, ey, remW / 2 - 4, 26);
            ey += 26 + space::sm;

            // Row 4: Local Sample Strip + Contrast Validation summary
            sampleStripRect = { ex, ey, ew, 114 };
            ey = sampleStripRect.getBottom() + space::sm;

            // Row 5: Advanced 39-token group tabs + token rows (2 columns)
            tokenGroupBar.setBounds (ex, ey, ew, 28);
            ey += 28 + space::xs;

            const int tokCols = ew >= 580 ? 2 : 1;
            const int tokW = (ew - (tokCols - 1) * space::md) / tokCols;
            const int tokH = 28;
            const int tokRows = (tokenRows.size() + tokCols - 1) / tokCols;
            tokenEditorRect = { ex, ey, ew, std::max (1, tokRows) * (tokH + 4) };
            for (int i = 0; i < tokenRows.size(); ++i)
            {
                const int col = i % tokCols;
                const int row = i / tokCols;
                tokenRows[i]->setBounds (ex + col * (tokW + space::md), ey + row * (tokH + 4), tokW, tokH);
            }
            ey = tokenEditorRect.getBottom() + space::sm;

            // Row 6: Draft action buttons
            int bx = ex, by = ey;
            auto placeDraftBtn = [&] (juce::TextButton& b, int bw) {
                if (bx + bw > ex + ew && bx > ex)
                {
                    bx = ex;
                    by += 30;
                }
                b.setBounds (bx, by, bw, 26);
                bx += bw + space::xs;
            };
            placeDraftBtn (draftUndoBtn, 60);
            placeDraftBtn (draftRedoBtn, 60);
            placeDraftBtn (draftResetAllBtn, 78);
            placeDraftBtn (draftRepairBtn, 108);
            placeDraftBtn (draftPreviewBtn, 124);
            placeDraftBtn (saveButton, 66);
            placeDraftBtn (saveAndApplyButton, 106);
            placeDraftBtn (saveAsButton, 106);
            placeDraftBtn (discardDraftButton, 74);

            ey = by + 26 + space::md;
            editorCardRect = { pad, edTop, inner, ey - edTop };
            y = editorCardRect.getBottom() + space::lg;
        }

        // 8. Optional Publish Confirmed Look (`current-look.json`)
        {
            publishCardRect = { pad, y, inner, 78 };
            auto pr = publishCardRect.reduced (space::md, space::sm);
            pr.removeFromTop (20);
            publishSwitch.setBounds (pr.removeFromLeft (230).withHeight (26));
            pr.removeFromLeft (space::sm);
            publishFolderBtn.setBounds (pr.removeFromLeft (180).withHeight (26));
            pr.removeFromLeft (space::sm);
            stopPublishBtn.setBounds (pr.removeFromLeft (120).withHeight (26));
            y = publishCardRect.getBottom() + space::lg;
        }

        // 9. Preserved 48 Instrument Icons + 9 Family Legend
        {
            y += 24; // section title
            const auto totalIcons = model::icons::all().size();
            iconColumns = std::clamp ((inner + space::xs + 2) / (iconSize + space::xs + 2), 8, 24);
            const int iconRows = std::max (1, static_cast<int> ((totalIcons + static_cast<size_t> (iconColumns) - 1u) / static_cast<size_t> (iconColumns)));
            const int iconsH = iconRows * iconSize + std::max (0, iconRows - 1) * (space::xs + 2);
            iconsArea = { pad, y, inner, iconsH };
            y = iconsArea.getBottom() + space::md + 28 + pad;
        }

        return y;
    }

    void LooksView::resized()
    {
        if (getWidth() > 0)
            (void) layout (getWidth());
    }

    void LooksView::lookAndFeelChanged()
    {
        for (auto* f : { &searchField, &nameField, &coloursField, &descriptionField, &creatorField, &tagsField })
            f->applyColourToAllText (colour::text);
        repaint();
    }

    // ---------------------------------------------------------------------- painting
    void LooksView::paintCard (juce::Graphics& g, const ThemeManager::CatalogEntry& entry,
                               juce::Rectangle<int> area, bool isSelected, bool isActive) const
    {
        const auto card = area.toFloat();
        const auto& doc = entry.theme;
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, size::radius);

        // Mini preview in the Look's own colours
        auto picture = card.reduced (1.0f).withHeight (card.getHeight() - 30.0f);
        {
            juce::Graphics::ScopedSaveState s (g);
            juce::Path clip;
            clip.addRoundedRectangle (picture.getX(), picture.getY(), picture.getWidth(), picture.getHeight(),
                                      size::radius, size::radius, true, true, false, false);
            g.reduceClipRegion (clip);
            g.setColour (tokenOf (doc, "canvas"));
            g.fillRect (picture);
            auto inner = picture.reduced (8.0f, 6.0f);
            g.setColour (tokenOf (doc, "panel"));
            g.fillRoundedRectangle (inner.removeFromTop (6.0f).withWidth (inner.getWidth() * 0.7f), 2.0f);
            inner.removeFromTop (4.0f);
            auto blocks = inner.removeFromTop (16.0f);
            const auto third = (blocks.getWidth() - 8.0f) / 3.0f;
            g.fillRoundedRectangle (blocks.removeFromLeft (third), 3.0f);
            blocks.removeFromLeft (4.0f);
            g.setColour (tokenOf (doc, "accent"));
            g.fillRoundedRectangle (blocks.removeFromLeft (third), 3.0f);
            blocks.removeFromLeft (4.0f);
            g.setColour (tokenOf (doc, "panel"));
            g.fillRoundedRectangle (blocks, 3.0f);
            inner.removeFromTop (5.0f);
            g.setColour (tokenOf (doc, "text"));
            g.fillRoundedRectangle (inner.removeFromTop (4.0f).withWidth (inner.getWidth() * 0.45f), 2.0f);
            inner.removeFromTop (3.0f);
            g.setColour (tokenOf (doc, "textDim"));
            g.fillRoundedRectangle (inner.removeFromTop (4.0f).withWidth (inner.getWidth() * 0.65f), 2.0f);
        }

        // Favorite indicator in top-right of mini preview
        if (entry.favorite)
        {
            auto starBox = picture.withLeft (picture.getRight() - 20.0f).withHeight (18.0f).reduced (2.0f);
            tabler::draw (g, tabler::Icon::star, starBox, tokenOf (doc, "accent"), 2.0f);
        }

        auto footer = area.withTrimmedTop (area.getHeight() - 30).reduced (space::sm, 0);
        g.setColour (colour::hairline);
        g.fillRect (area.getX(), footer.getY(), area.getWidth(), 1);
        g.setColour (entry.status == ThemeManager::EntryStatus::ok ? tokenOf (doc, "accent") : colour::danger);
        g.fillEllipse (footer.removeFromLeft (9).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
        footer.removeFromLeft (space::xs + 2);

        const juce::String tag = isActive ? "in use"
                               : entry.status != ThemeManager::EntryStatus::ok ? "issue"
                               : originLabel (entry.origin);
        g.setColour (isActive ? colour::accent : entry.status != ThemeManager::EntryStatus::ok ? colour::danger : colour::textFaint);
        g.setFont (font (type::caption, isActive ? Weight::semibold : Weight::regular));
        g.drawText (tag, footer.removeFromRight (52), juce::Justification::centredRight, true);

        g.setColour (colour::text);
        g.setFont (font (type::label, isSelected || isActive ? Weight::semibold : Weight::medium));
        g.drawText (juce::String::fromUTF8 (doc.name.c_str()), footer, juce::Justification::centredLeft, true);

        g.setColour (isActive ? colour::accent : isSelected ? colour::text : colour::line);
        g.drawRoundedRectangle (card.reduced (isActive || isSelected ? 1.0f : 0.5f), size::radius,
                                isActive ? 2.0f : isSelected ? 1.6f : 1.0f);
    }

    void LooksView::paintDraftSampleStrip (juce::Graphics& g, juce::Rectangle<int> area, const th::ThemeDocument& doc) const
    {
        // Local sample strip drawn strictly in the DRAFT's colours (invalid drafts stay safely here!)
        auto r = area.toFloat();
        const float rad = static_cast<float> (std::clamp (doc.radius, 0.0, 24.0));
        const float radSm = static_cast<float> (std::clamp (doc.radiusSmall, 0.0, doc.radius));
        g.setColour (tokenOf (doc, "canvas"));
        g.fillRoundedRectangle (r, rad);
        g.setColour (tokenOf (doc, "line"));
        g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

        auto left = area.reduced (space::sm);
        auto validationCol = left.removeFromRight (std::max (240, left.getWidth() / 2));
        left.removeFromRight (space::md);

        // Mini plug-in panel card in draft colours
        auto panelBox = left.toFloat();
        if (doc.glow)
        {
            juce::Path gp;
            gp.addRoundedRectangle (panelBox, rad);
            juce::DropShadow (tokenOf (doc, "accent").withMultipliedAlpha (0.35f), 10, {}).drawForPath (g, gp);
        }
        g.setColour (tokenOf (doc, "panel"));
        g.fillRoundedRectangle (panelBox, rad);
        g.setColour (tokenOf (doc, "lineStrong"));
        g.drawRoundedRectangle (panelBox.reduced (0.5f), rad, 1.0f);

        auto inner = left.reduced (8, 6);
        auto topRow = inner.removeFromTop (24);
        g.setColour (tokenOf (doc, "text"));
        g.setFont (doc.editorialHeadings ? displayFont (17.0f) : font (type::label, Weight::semibold));
        g.drawText ("Sample Panel", topRow.removeFromLeft (104), juce::Justification::centredLeft, true);

        // Sample accent button
        auto btn = topRow.removeFromLeft (56).reduced (0, 2).toFloat();
        g.setColour (tokenOf (doc, "accent"));
        g.fillRoundedRectangle (btn, radSm);
        g.setColour (tokenOf (doc, "onAccent"));
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText ("Play", btn, juce::Justification::centred);
        topRow.removeFromLeft (8);

        // Sample PillSwitch (on)
        auto sw = topRow.removeFromLeft (34).withSizeKeepingCentre (32, 16).toFloat();
        g.setColour (tokenOf (doc, "accent"));
        g.fillRoundedRectangle (sw, 8.0f);
        g.setColour (tokenOf (doc, "onAccent"));
        g.fillEllipse (sw.getRight() - 14.0f, sw.getY() + 2.0f, 12.0f, 12.0f);

        inner.removeFromTop (4);
        // Bottom row: knob + VU meter + waveform + 3 instrument icons
        auto dial = inner.removeFromLeft (44).withSizeKeepingCentre (36, 36).toFloat();
        g.setColour (tokenOf (doc, "control"));
        g.fillEllipse (dial);
        g.setColour (tokenOf (doc, "accent"));
        juce::Path arc;
        arc.addCentredArc (dial.getCentreX(), dial.getCentreY(), 15.0f, 15.0f, 0.0f, 3.9f, 7.2f, true);
        g.strokePath (arc, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (tokenOf (doc, "text"));
        g.drawLine ({ dial.getCentre(), dial.getCentre().getPointOnCircumference (11.0f, 7.2f) }, 1.6f);

        inner.removeFromLeft (8);
        // VU bar
        auto meter = inner.removeFromLeft (18).reduced (2, 4).toFloat();
        g.setColour (tokenOf (doc, "meterTrack"));
        g.fillRoundedRectangle (meter, 2.0f);
        g.setColour (tokenOf (doc, "meterLow"));
        g.fillRoundedRectangle (meter.withTop (meter.getY() + meter.getHeight() * 0.35f), 2.0f);
        g.setColour (tokenOf (doc, "meterMid"));
        g.fillRoundedRectangle (meter.withTop (meter.getY() + meter.getHeight() * 0.2f).withHeight (meter.getHeight() * 0.16f), 2.0f);

        inner.removeFromLeft (8);
        // Waveform trace
        auto wave = inner.removeFromLeft (std::min (96, inner.getWidth())).reduced (0, 6).toFloat();
        g.setColour (tokenOf (doc, "gridBeat"));
        g.fillRoundedRectangle (wave, 3.0f);
        juce::Path wp;
        for (int i = 0; i <= 16; ++i)
        {
            const float t = static_cast<float> (i) / 16.0f;
            const float px = wave.getX() + 4.0f + t * (wave.getWidth() - 8.0f);
            const float py = wave.getCentreY() - std::sin (t * 9.42f) * (wave.getHeight() * 0.34f);
            if (i == 0) wp.startNewSubPath (px, py); else wp.lineTo (px, py);
        }
        g.setColour (tokenOf (doc, "playhead"));
        g.strokePath (wp, juce::PathStrokeType (1.6f));

        // Validation & Diff readout on the right side
        auto vr = validationCol.reduced (4, 2);
        const bool ok = draftErrors.empty() && draftContrast.passes();
        auto titleRow = vr.removeFromTop (20);
        g.setColour (ok ? colour::success : colour::danger);
        g.fillEllipse (titleRow.removeFromLeft (10).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
        titleRow.removeFromLeft (6);
        g.setColour (tokenOf (doc, "text"));
        g.setFont (font (type::label, Weight::semibold));
        const int totalChecks = static_cast<int> (draftContrast.requiredChecks.size());
        g.drawText (ok ? ("Passes all " + juce::String (totalChecks) + " contrast checks (WCAG 2.2 AA)")
                       : (juce::String (draftContrast.failureCount()) + " contrast + " + juce::String (static_cast<int> (draftErrors.size())) + " field issue(s)"),
                    titleRow, juce::Justification::centredLeft, true);

        g.setColour (tokenOf (doc, "textDim"));
        g.setFont (font (type::caption));
        if (! draftErrors.empty())
        {
            g.drawText (juce::String::fromUTF8 ((draftErrors.front().field + ": " + draftErrors.front().message).c_str()),
                        vr.removeFromTop (18), juce::Justification::centredLeft, true);
        }
        else if (! draftContrast.passes())
        {
            juce::String fails;
            int shown = 0;
            for (const auto& c : draftContrast.requiredChecks)
            {
                if (! c.passes() && shown < 2)
                {
                    if (shown++ > 0) fails << "  |  ";
                    fails << c.fg << "/" << c.bg << " " << juce::String (c.ratio, 2) << ":1 (min " << juce::String (c.minimum, 1) << ")";
                }
            }
            g.drawText (fails, vr.removeFromTop (18), juce::Justification::centredLeft, true);
        }
        else
        {
            const auto adv = ! draftContrast.advisoryChecks.empty() ? draftContrast.advisoryChecks.front().ratio : 0.0;
            g.drawText ("Outline advisory (lineStrong/panel): " + juce::String (adv, 2) + ":1  |  "
                        + (draftDirty ? "Unsaved changes" : "Matches saved"),
                        vr.removeFromTop (18), juce::Justification::centredLeft, true);
        }

        // Diff count & Make Your Own notes
        int diffTokens = 0;
        for (const char* tok : th::canonicalTokenNames())
            if (draftDoc.colours.count (tok) && draftOriginal.colours.count (tok)
                && draftDoc.colours.at (tok) != draftOriginal.colours.at (tok))
                ++diffTokens;
        juce::String note = diffTokens > 0 ? (juce::String (diffTokens) + " token(s) modified from original.")
                                           : "No token changes from original.";
        if (makeYourOwnResult && ! makeYourOwnResult->adjusted.empty())
            note = juce::String::fromUTF8 (makeYourOwnResult->adjusted.front().c_str());
        g.setColour (tokenOf (doc, "textFaint"));
        g.drawFittedText (note, vr, juce::Justification::topLeft, 2);
    }

    void LooksView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // 1. Header
        {
            auto h = headerRect;
            auto titleRow = h.removeFromTop (30);
            const bool ed = currentLook().editorialHeadings;
            g.setColour (colour::text);
            g.setFont (ed ? displayFont (type::display + 6.0f) : font (type::display, Weight::semibold));
            g.drawText ("Theme Manager", titleRow.removeFromLeft (240), juce::Justification::centredLeft);

            // Active Look badge + count
            const auto activeName = currentLook().name;
            const juce::String summary = "Active: " + activeName + "  |  "
                                         + juce::String (static_cast<int> (filtered.size())) + " of "
                                         + juce::String (static_cast<int> (snap.entries.size())) + " Looks";
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText (summary, titleRow, juce::Justification::centredRight, true);
        }

        // 2. Neutral high-contrast Preview Recovery Bar
        if (! previewBarRect.isEmpty())
        {
            // Intentionally neutral high-contrast recovery chrome so user can ALWAYS read & revert a bad preview!
            g.setColour (juce::Colour (0xFF1A1D24));
            g.fillRoundedRectangle (previewBarRect.toFloat(), size::radiusSmall);
            g.setColour (juce::Colour (0xFFFFD400));
            g.drawRoundedRectangle (previewBarRect.toFloat().reduced (0.5f), size::radiusSmall, 1.5f);
            g.setColour (juce::Colour (0xFFFFFFFF));
            g.setFont (font (type::label, Weight::semibold));
            const auto pname = snap.previewTheme ? juce::String::fromUTF8 (snap.previewTheme->name.c_str()) : juce::String ("Preview");
            g.drawText ("Live Preview: " + pname + "  —  reverting in " + juce::String (snap.previewSecondsRemaining) + "s (Press Esc to cancel)",
                        previewBarRect.reduced (space::md, 0).withTrimmedRight (230), juce::Justification::centredLeft, true);
        }

        // 3. Legacy customLook repair banner
        if (! legacyBannerRect.isEmpty())
        {
            g.setColour (colour::warning.withAlpha (0.16f));
            g.fillRoundedRectangle (legacyBannerRect.toFloat(), size::radiusSmall);
            g.setColour (colour::warning);
            g.drawRoundedRectangle (legacyBannerRect.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            g.setColour (colour::text);
            g.setFont (font (type::label));
            g.drawText ("Your older customLook setting could not be auto-migrated and was left intact. Click Repair to migrate it safely.",
                        legacyBannerRect.reduced (space::md, 0).withTrimmedRight (160), juce::Justification::centredLeft, true);
        }

        // 4. Looks section title & status message
        {
            auto title = juce::Rectangle<int> (cardsArea.getX(), cardsArea.getY() - 20, cardsArea.getWidth(), 18);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("LOOKS LIBRARY", title.removeFromLeft (120), juce::Justification::centredLeft);
            const auto msg = statusBanner.isNotEmpty() ? statusBanner : snap.lastError;
            if (msg.isNotEmpty())
            {
                g.setColour (colour::accent);
                g.setFont (font (type::caption));
                g.drawText (msg, title, juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText ("Click to select, double-click to apply, right-click for actions. Drag .mrtheme.json files here to import.",
                            title, juce::Justification::centredLeft, true);
            }
        }

        // 5. Cards (render ALL filtered cards — 14 built-ins + 250+ user looks cleanly!)
        // Compare strictly against immutable live active ID (never leaving a prior built-in marked "in use").
        const std::string liveActiveId = snap.previewActive ? snap.activeId : currentLook().id.toStdString();
        for (size_t i = 0; i < filtered.size(); ++i)
        {
            const auto& e = filtered[i];
            paintCard (g, e, cardArea (i), e.id == selectedId, e.id == liveActiveId);
        }

        // 6. Editor Card
        drawCard (g, editorCardRect.toFloat(), draftDirty ? colour::accent : colour::line, size::radius);
        {
            auto et = editorCardRect.reduced (space::md, space::sm).removeFromTop (22);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (draftDirty ? "EDIT & MAKE YOUR OWN  (UNSAVED CHANGES)" : "EDIT & MAKE YOUR OWN",
                        et.removeFromLeft (310), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("2 or 5 hex codes, or customize all 39 colour tokens and style flags below. Built-ins stay read-only.",
                        et, juce::Justification::centredLeft, true);
        }
        paintDraftSampleStrip (g, sampleStripRect, draftDoc);

        // 7. Publish Confirmed Look Card
        drawCard (g, publishCardRect.toFloat(), colour::line, size::radius);
        {
            auto pt = publishCardRect.reduced (space::md, space::sm).removeFromTop (18);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("OPTIONAL SNAPSHOT EXCHANGE (CURRENT-LOOK.JSON)", pt.removeFromLeft (360), juce::Justification::centredLeft);
            g.setColour (snap.lastPublishError.isNotEmpty() ? colour::danger : colour::textDim);
            g.setFont (font (type::caption));
            const juce::String pInfo = snap.lastPublishError.isNotEmpty()
                ? snap.lastPublishError
                : (snap.publishEnabled ? ("Publishing gen " + juce::String (static_cast<juce::int64> (snap.lastPublishedGeneration)) + " to " + snap.publishFolder.getFullPathName())
                                       : "Off by default. Excludes previews, drafts, paths and credentials.");
            g.drawText (pInfo, pt, juce::Justification::centredLeft, true);
        }

        // 8. Preserved 48 Instrument Icons + 9 Family Legend
        {
            auto title = juce::Rectangle<int> (iconsArea.getX(), iconsArea.getY() - 20, iconsArea.getWidth(), 18);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("INSTRUMENT ICONS (48)", title.removeFromLeft (160), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("Preserved in each family's colour across tracks, mixer, rack, routing, chains and sample library.",
                        title, juce::Justification::centredLeft, true);
        }
        const auto allIcons = model::icons::all();
        for (size_t i = 0; i < allIcons.size(); ++i)
        {
            const auto cell = iconCell (i).toFloat();
            g.setColour (colour::control);
            g.fillRoundedRectangle (cell, size::radiusSmall);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (cell.reduced (0.5f), size::radiusSmall, 1.0f);
            drawInstrumentIcon (g, allIcons[i], cell.withSizeKeepingCentre (22.0f, 22.0f));
        }
        if (! allIcons.empty())
        {
            auto key = juce::Rectangle<int> (iconsArea.getX(), iconCell (allIcons.size() - 1).getBottom() + space::md, iconsArea.getWidth(), 18);
            g.setFont (font (type::caption));
            for (const auto f : { model::icons::Family::vocals, model::icons::Family::drums, model::icons::Family::guitars,
                                  model::icons::Family::keys, model::icons::Family::synths, model::icons::Family::bass,
                                  model::icons::Family::strings, model::icons::Family::brass, model::icons::Family::winds })
            {
                const juce::String name (model::icons::familyName (f));
                const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), name) + space::md + 14;
                if (key.getWidth() < w)
                    break;
                g.setColour (familyColour (f));
                g.fillEllipse (key.removeFromLeft (8).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
                key.removeFromLeft (space::xs + 2);
                g.setColour (colour::textDim);
                g.drawText (name, key.removeFromLeft (w - 10), juce::Justification::centredLeft);
            }
        }
    }

    // ---------------------------------------------------------------------- input & drag/drop
    void LooksView::mouseDown (const juce::MouseEvent& e)
    {
        for (size_t i = 0; i < filtered.size(); ++i)
        {
            if (cardArea (i).contains (e.getPosition()))
            {
                selectedId = filtered[i].id;
                syncSelectedActionButtons();
                grabKeyboardFocus();
                repaint();
                if (e.mods.isPopupMenu())
                    showCardContextMenu (filtered[i]);
                return;
            }
        }
    }

    void LooksView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        for (size_t i = 0; i < filtered.size(); ++i)
        {
            if (cardArea (i).contains (e.getPosition()))
            {
                selectedId = filtered[i].id;
                applyBtn.triggerClick();
                return;
            }
        }
    }

    void LooksView::mouseMove (const juce::MouseEvent& e)
    {
        juce::String tip;
        int over = -1;
        for (size_t i = 0; i < filtered.size(); ++i)
        {
            if (cardArea (i).contains (e.getPosition()))
            {
                over = static_cast<int> (i);
                const auto& entry = filtered[i];
                tip = juce::String::fromUTF8 (entry.theme.name.c_str());
                if (! entry.theme.description.empty())
                    tip << ": " << juce::String::fromUTF8 (entry.theme.description.c_str());
                if (! entry.theme.creator.empty())
                    tip << "  (by " << juce::String::fromUTF8 (entry.theme.creator.c_str()) << ")";
                break;
            }
        }
        hoveredCard = over;
        if (tip.isEmpty())
        {
            const auto all = model::icons::all();
            for (size_t i = 0; i < all.size(); ++i)
                if (iconCell (i).contains (e.getPosition()))
                {
                    tip = juce::String (std::string (all[i].name)) + " (" + model::icons::familyName (all[i].family) + ")";
                    break;
                }
        }
        setTooltip (tip);
        setMouseCursor (over >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    bool LooksView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && isPreviewActive())
        {
            revertActivePreview();
            return true;
        }
        if (filtered.empty())
            return false;

        int curIdx = 0;
        for (size_t i = 0; i < filtered.size(); ++i)
            if (filtered[i].id == selectedId) { curIdx = static_cast<int> (i); break; }

        int nextIdx = curIdx;
        if (k == juce::KeyPress::rightKey) nextIdx = std::min (static_cast<int> (filtered.size()) - 1, curIdx + 1);
        else if (k == juce::KeyPress::leftKey) nextIdx = std::max (0, curIdx - 1);
        else if (k == juce::KeyPress::downKey) nextIdx = std::min (static_cast<int> (filtered.size()) - 1, curIdx + gridColumns);
        else if (k == juce::KeyPress::upKey) nextIdx = std::max (0, curIdx - gridColumns);
        else if (k == juce::KeyPress::homeKey) nextIdx = 0;
        else if (k == juce::KeyPress::endKey) nextIdx = static_cast<int> (filtered.size()) - 1;
        else if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
        {
            applyBtn.triggerClick();
            return true;
        }
        else
            return false;

        if (nextIdx != curIdx)
        {
            selectedId = filtered[static_cast<size_t> (nextIdx)].id;
            syncSelectedActionButtons();
            if (auto* vp = findParentComponentOfClass<juce::Viewport>())
            {
                const auto ca = cardArea (static_cast<size_t> (nextIdx));
                vp->setViewPosition (0, std::max (0, ca.getY() - 60));
            }
            repaint();
        }
        return true;
    }

    bool LooksView::isInterestedInFileDrag (const juce::StringArray& files)
    {
        for (const auto& f : files)
            if (f.endsWithIgnoreCase (".mrtheme.json") || f.endsWithIgnoreCase (".mrthemes.json") || f.endsWithIgnoreCase (".json"))
                return true;
        return false;
    }

    void LooksView::filesDropped (const juce::StringArray& files, int, int)
    {
        for (const auto& f : files)
        {
            const juce::File file (f);
            if (file.existsAsFile())
            {
                handleImportFile (file);
                break;
            }
        }
    }
}
