#pragma once

#include <ms/model/Project.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Guided workflows (ADR-0077): step-by-step guides shown beside any view. A guide is data
    (JSON files in resources/guides, read by the app); this file holds its shape and the checks that
    let a step tick itself from the song. Guides never change the song on their own: a step's
    actions run only when the person presses them. */
namespace ms::model::guides
{
    struct Action
    {
        std::string id;      ///< a command the app knows, such as "addMasterEffect:limiter"
        std::string label;   ///< the button text
    };

    struct Step
    {
        std::string id;      ///< unique in its guide; stored in Project::guideTicks
        std::string title;
        std::string body;
        std::string showMe;  ///< a view to open ("mixer", "rack" ...), or empty
        std::string check;   ///< see evaluate(); empty or "manual" = ticked by hand
        std::string hint;    ///< how the step ticks itself, shown under it
        std::vector<Action> actions;
    };

    struct Guide
    {
        std::string id;
        std::string title;
        std::string summary;
        std::string topic;   ///< "mixing", "mastering", "synth", "beats" ...
        std::vector<Step> steps;
    };

    /** Whether a check can tick a step from the song: true or false, or nullopt for a step
        ticked by hand ("manual", empty) and for a check this version does not know.
        Checks (arguments after a colon):
        - masterHasEffect:<type>   a built-in effect of that type is on the master
        - masterLastEffect:<type>  ...and it is the master's last effect slot
        - hasRole:<roleId>         a mixer channel has (or is guessed to have) that role
        - rolesSet                 every channel that plays has a role (set or guessed)
        - songKeySet               the song info has a key
        - stagePlaced              every channel that plays has been placed on the Stage (ADR-0079)
        - roomBus                  the song has the Stage's Room bus
        - lowCutsSet               every part whose role wants a low cut has one (ADR-0080)
        - synthEdited              a built-in synth's sound was changed in the Studio Synth editor (ADR-0081)
        - synthUnison              ...with more than one unison voice, detuned
        - synthLfo                 ...with the LFO sent to a target and turned up
        - beatKickSnare            a pattern has a kick (2+ steps) and a snare or clap (ADR-0082)
        - beatHats                 a hat row has 6 or more steps
        - beatFeel                 the song swings, or hat velocities vary
        - beatBass                 a bass plays notes in a pattern with kick steps
        - beatMelody               a melodic part has notes, or the song has an audio clip
        - beatSong                 the song's clips reach 32 bars
        - tempoNot:<bpm>           the song tempo differs from that value
        - instrumentKind:<kind>    an instrument of that kind is in the rack (kick, synth ...) */
    [[nodiscard]] std::optional<bool> evaluate (const Project&, std::string_view check);
    /** True for checks evaluate() understands (and for manual steps). Guides are tested
        against it so a typo in a guide file cannot leave a step that never ticks. */
    [[nodiscard]] bool isKnownCheck (std::string_view check) noexcept;

    /** A step is done when its check passes, or when it was ticked by hand. */
    [[nodiscard]] bool isDone (const Project&, const Guide&, const Step&);
    /** How many of the guide's steps are done. */
    [[nodiscard]] int doneCount (const Project&, const Guide&);
    /** The first step that is not done, or the guide's step count when all are. */
    [[nodiscard]] int currentStep (const Project&, const Guide&);
    /** Ticks or unticks a step by hand. Returns true when the song changed. */
    bool setTicked (Project&, const std::string& guide, const std::string& step, bool ticked);
    [[nodiscard]] bool isTicked (const Project&, const std::string& guide, const std::string& step);
}
