#pragma once

#include "ViewUtils.h"

#include <ms/model/Editing.h>

#include <optional>

namespace ms::app
{
    /** The song timeline: ruler with loop range, track headers, and lanes holding
        pattern clips and audio clips. Clips are moved, resized, duplicated and deleted
        here; patterns and audio files are dropped in from the browser or the desktop. */
    class ArrangementView final : public juce::Component,
                                  public juce::DragAndDropTarget,
                                  public juce::FileDragAndDropTarget,
                                  private Studio::Listener,
                                  private juce::ScrollBar::Listener,
                                  private juce::Timer
    {
    public:
        explicit ArrangementView (Studio&);
        ~ArrangementView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;

        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void fileDragMove (const juce::StringArray&, int x, int y) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray&, int x, int y) override;

        /** The arrangement's edit tools (keys 1 to 5 while the timeline has focus; with FL keys
            also P and B pen, C razor, E range, D eraser, T mute, Z zoom, ADR-0064). Mute clicks a
            clip silent or back; zoom zooms in on a click and out on a right-click. */
        enum class Tool { smart, range, razor, pen, eraser, mute, zoom };
        void setTool (Tool);
        [[nodiscard]] Tool currentTool() const noexcept { return tool; }
        /** Ripple editing: deleting clips or a range pulls later clips on those tracks earlier. */
        void setRipple (bool);
        [[nodiscard]] bool rippleEnabled() const noexcept { return ripple; }

        /** Removes the time range if there is one, else the selected clips (Delete key).
            rippleOverride decides ripple instead of the ripple setting (Shift+Delete: true). */
        bool deleteSelection (std::optional<bool> rippleOverride = {});
        bool copySelection();
        bool cutSelection();
        /** Pastes a copied range over the destination, or copied clips at the playhead. */
        bool pasteAtPlayhead();
        bool duplicateSelection();
        /** Moves the selected clips (or the range, when no clip is selected) by one grid step,
            or a quarter of one when fine. */
        bool nudge (int direction, bool fine);
        void selectAllClips();
        void selectClipsAfterPlayhead();
        void clearRange();
        /** Cuts every clip on the range's tracks at both range edges. */
        bool splitRangeEdges();
        [[nodiscard]] bool hasRange() const noexcept { return range.valid(); }
        /** The range tool's time selection in beats, if there is one (for export). */
        [[nodiscard]] std::optional<std::pair<double, double>> timeSelection() const
        {
            if (! range.valid())
                return std::nullopt;
            return std::make_pair (range.fromBeat, range.toBeat);
        }
        /** Sets the loop (and, with punch, turns punch on) to the range. */
        bool rangeToLoop (bool punch);
        [[nodiscard]] bool isClipSelected (model::Id) const noexcept;
        [[nodiscard]] const std::vector<model::Id>& selectedClips() const noexcept { return clipSelection; }
        /** Selects these clips (and the rest of their groups). */
        void setSelection (std::vector<model::Id>);
        /** Cuts the selected clip at the playhead, or every clip on the selected track there. */
        bool splitAtPlayhead();
        void zoomBy (double factor, double anchorBeat);
        /** Scrolls so the track is the top row and fits the beats from `fromBeat` to `toBeat` in view
            (the beat guide shows the song it just built this way). */
        void showRegion (model::Id trackId, double fromBeat, double toBeat);
        /** Opens the add-track menu at the Track button. */
        void addTrack();
        /** The add-track menu (Audio track, Instrument track with the instrument picker, empty
            MIDI track, bus, folder) at `target`, or at the mouse when null. An instrument track's
            clip starts at `atBeat`. */
        void showAddTrackMenu (juce::Component* target, double atBeat);
        void fillAddTrackMenu (juce::PopupMenu&, int firstId);
        /** Acts on a result of fillAddTrackMenu(). False when `menuResult` is not one of its ids. */
        bool handleAddTrackChoice (int menuResult, int firstId, double atBeat);
        /** Adds the instrument a picker spec names to the rack (or uses a rack instrument, "rack:<id>")
            and an instrument track for it after the selected track. One undo step. */
        model::Id addInstrumentTrack (const juce::String& spec, double atBeat = 0.0);
        /** Adds an audio, MIDI, bus (with a new bus channel) or folder track after the selected one. */
        void addRecordTrack();
        /** Track groups (ADR-0090). Ctrl-click headers to pick tracks; Ctrl+G groups the picked
            tracks (else the tracks of the selected clips, with the selected track). */
        void pickTrack (model::Id, bool add);
        [[nodiscard]] bool isTrackPicked (model::Id) const;
        [[nodiscard]] std::vector<model::Id> tracksToGroup() const;
        void groupTracks();
        /** Ctrl+Shift+G: ungroups the selected track's group, asking first when it has a bus. */
        void ungroupTracks();
        void addTrackOfKind (model::TrackKind);
        /** Moves a just-added track after the selected one, into its folder. No checkpoint. */
        void placeAfterSelection (model::Id trackId);
        /** Removes the selected track (a folder's tracks move up a level). One undo step. */
        void removeSelectedTrack();
        /** Moves a track to another row as one undo step. */
        void moveTrack (model::Id trackId, int newIndex);
        /** Adds (or reveals) the automation lane for a control. Lanes sit below the tracks. */
        void addAutomationLane (model::AutomationTarget, int channel, model::Id effectId, std::string param, std::string label = {}, int sendTarget = -1);
        void showAutomationMenu();

        // FL playlist workflows (ADR-0072)
        /** Groups the selected clips (Shift+G): selecting, moving or deleting one takes them all. */
        bool groupSelection();
        /** Takes the selected clips' groups apart (Alt+G). */
        bool ungroupSelection();
        /** Renders the selected clips to one audio clip and mutes them (Ctrl+Alt+C, with Shift
            from the song start). */
        void consolidateSelection (bool fromSongStart);
        /** Opens Merge MIDI Clips... for the current Arrangement clip selection (MG-01..MG-05). */
        void mergeMidiSelection();
        /** Shows or hides the picker panel (Alt+P): every pattern and audio file, to click and
            place, drag in, rename, colour or clean up. */
        void togglePicker();
        [[nodiscard]] bool pickerVisible() const noexcept { return pickerShown; }
        /** The arrangement menu: switch, new, clone, rename, delete. */
        void showArrangementMenu();
        /** FL's "Merge with": asks where and how, then merges `source` (an index in the list). */
        void showMergeDialog (int source);

        /** Double-clicking a pattern clip asks to show that pattern. */
        std::function<void (model::Id)> onOpenPattern;
        /** Double-clicking a comp piece (a clip built from takes) asks to show the take editor. */
        std::function<void()> onOpenTakes;
        /** Opens the audio editor on the selected audio clip. */
        std::function<void()> onOpenAudio;
        /** A MIDI file dropped at `beat` (on `track`, or invalidId below the tracks): MainComponent asks for its sounds. */
        std::function<void (const juce::File&, double beat, model::Id track)> onImportMidi;
        /** The video lane's "Replace video..." and "Show/Hide video player". */
        std::function<void()> onReplaceVideo, onToggleVideoPlayer;
        /** The chord lane asks to show the Chords tab (ADR-0070). */
        std::function<void()> onOpenChords;

    private:
        class SongMapStrip;
        class Ruler;
        class Lanes;
        class Headers;
        class TrackHeader;
        class LaneHeader;
        class TakeLaneHeader;
        class Picker;

        void projectChanged() override;
        void selectionChanged() override;
        void transportChanged() override;
        void scrollBarMoved (juce::ScrollBar*, double) override;
        void timerCallback() override;
        void updateScrollBars();
        void dropAt (const juce::String& kind, const juce::String& payload, juce::Point<int> posInThis);

        [[nodiscard]] double beatToX (double beat) const noexcept { return (beat - viewStart) * pxPerBeat; }
        [[nodiscard]] double xToBeat (double x) const noexcept { return viewStart + x / pxPerBeat; }
        /** Index into project().tracks of the track row at `y`, or -1 (tracks inside a
            collapsed folder have no row). */
        [[nodiscard]] int trackAtY (int yInLanes) const noexcept;
        /** Top of a track's row in lane coordinates; tracks hidden in a collapsed folder
            report the row of the folder that hides them. */
        [[nodiscard]] int trackRowY (int trackIndex) const noexcept;
        [[nodiscard]] bool isTrackRowShown (int trackIndex) const noexcept;
        /** A track row's height (ADR-0087): the track's own, or the normal height. */
        [[nodiscard]] int trackHeightAt (int trackIndex) const noexcept;
        /** Height of every shown track row together. */
        [[nodiscard]] int shownTracksHeight() const noexcept;
        /** Sets a track's row height (clamped; 0 = normal) as one undo step. */
        void setTrackHeight (int trackIndex, int height, bool checkpoint = true);
        [[nodiscard]] int shownTrackCount() const noexcept;
        /** The shown track rows, top to bottom (indices into project().tracks). */
        [[nodiscard]] const std::vector<int>& shownTracks() const noexcept;

        /** Index into project().automation for an automation row, or -1. */
        [[nodiscard]] int laneAtY (int yInLanes) const noexcept;
        [[nodiscard]] int rowCount() const noexcept;
        [[nodiscard]] int laneRowY (int laneIndex) const noexcept;
        /** A lane's row height (1 to 3 track rows, ADR-0040, or the height it was dragged to, ADR-0224). */
        [[nodiscard]] int laneHeight (int laneIndex) const noexcept;
        /** Sets a lane's height in pixels, kept in range. `checkpoint` false inside a drag, which took its own. */
        void setLaneHeight (model::Id laneId, int height, bool checkpoint = true);
        /** Per lane: the track index it sits under, -1 below the tracks, -2 folded away (ADR-0091). */
        [[nodiscard]] const std::vector<int>& laneOwnerRows() const;
        /** Take lanes right under their track, above its automation (ADR-0218): one row per take. A
            row holds the n-th take of every take group on the track, since groups never overlap. */
        static constexpr int takeLaneHeight = 40;
        [[nodiscard]] int takeLaneCount (int trackIndex) const noexcept;
        struct TakeRow { int track = -1, row = -1; };
        [[nodiscard]] TakeRow takeRowAtY (int yInLanes) const noexcept;
        /** Height of the take and automation lanes shown under a track. */
        [[nodiscard]] int underHeight (int trackIndex) const;
        /** Height of every shown track and lane row. */
        [[nodiscard]] int contentHeight() const noexcept;
        [[nodiscard]] double visibleBeats() const noexcept;
        [[nodiscard]] double songLengthForScrolling() const noexcept;

        /** Header drag-and-drop: moves a track (with what is inside it) to a gap between
            shown rows; it joins the folder it lands in. */
        void dropTrackAtRow (model::Id trackId, int gap);

        void toggleInSelection (model::Id);
        [[nodiscard]] double gridStep() const noexcept;

        Studio& studio;
        mutable std::vector<int> shownRows;   // cache for shownTracks(), checked against the song
        mutable std::vector<model::Id> shownRowsKey;
        mutable std::vector<int> laneOwnerCache;   // cache for laneOwnerRows()
        mutable bool laneOwnersDirty = true;
        Snap snap = Snap::bar;
        Tool tool = Tool::smart;
        bool ripple = false;
        std::vector<model::Id> pickedTracks;   ///< Ctrl-clicked headers, for Ctrl+G (ADR-0090)
        std::vector<model::Id> clipSelection;
        model::editing::Range range;
        model::editing::Clipboard board;   ///< last Copy or Cut from this view
        bool boardIsRange = false;
        double pxPerBeat = 22.0;
        double viewStart = 0.0;
        int scrollY = 0;
        int shownContentHeight = 0;
        int dropHighlightTrack = -1;
        double dropHighlightBeat = -1.0;

        ui::IconButton addTrackButton { "Add track", ui::icons::plus() };
        ui::IconButton arrangementButton { "Arrangements: switch, add, clone, rename or delete (each with its own clips and markers)", ui::icons::arrange() };
        juce::String arrangementLabel;
        ui::IconButton pickerButton { "Picker panel (Alt+P): every pattern and audio clip in the song", ui::icons::browser() };
        ui::IconButton smartButton { "Smart tool (1): move, trim, fade; Ctrl-click to select several", ui::icons::pointer() };
        ui::IconButton rangeButton { "Range tool (2): drag across tracks to select time; S splits, Delete removes", ui::icons::range() };
        ui::IconButton splitButton { "Razor tool (3): click a clip to cut it, Shift-click cuts every track", ui::icons::split() };
        ui::IconButton penButton { "Pen tool (4): drag on an empty lane to draw a new MIDI clip", ui::icons::pen() };
        ui::IconButton eraserButton { "Eraser tool (5): click or drag over clips to delete them", ui::icons::eraser() };
        ui::IconButton rippleButton { "Ripple editing: deleting pulls later clips on the same tracks earlier", ui::icons::ripple() };
        ui::IconButton automationButton { "Automate a mixer control: volume, pan or an effect parameter", ui::icons::plus() };
        ui::IconButton zoomInButton { "Zoom in (Ctrl + wheel)", ui::icons::plus() };
        ui::IconButton zoomOutButton { "Zoom out (Ctrl + wheel)", ui::icons::minus() };
        ui::IconButton followButton { "Follow playhead", ui::icons::follow() };
        juce::ComboBox snapBox;

        std::unique_ptr<SongMapStrip> songMap;
        bool songMapShown = false;
        std::unique_ptr<Ruler> ruler;
        std::unique_ptr<Headers> headers;
        std::unique_ptr<Lanes> lanes;
        std::unique_ptr<Picker> picker;
        bool pickerShown = false;
        static constexpr int pickerWidth = 176;
        std::unique_ptr<juce::Component> videoLane;   // VideoLane (ADR-0051), shown when the song has a video
        bool videoLaneShown = false;
        std::unique_ptr<juce::Component> chordLane;   // ChordLane (ADR-0070), shown with the song's chordLaneShown
        bool chordLaneShown = false;
        ui::IconButton chordsButton { "Chord lane: show or hide the chord lane (the song's chords above the tracks)", ui::icons::chords() };
        ui::IconButton lyricsButton { "Lyrics lane: show or hide the lyrics lane (lines of lyrics over their bars)", ui::icons::lyrics() };
        std::unique_ptr<juce::Component> lyricsLane;   // LyricsLane (ADR-0076), shown with the song's lyricsLaneShown
        bool lyricsLaneShown = false;
        juce::ScrollBar hScroll { false }, vScroll { true };

        double lastPlayheadX = -1.0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangementView)
    };
}
