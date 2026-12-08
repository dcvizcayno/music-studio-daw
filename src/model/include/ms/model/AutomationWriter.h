#pragma once

#include "Project.h"

#include <vector>

namespace ms::model
{
    /** Records one lane's automation while the song plays (ADR-0040). The app calls tick()
        about 30 times a second with the playhead, the control's live value and whether the
        user is holding the control; when tick() returns true a pass is finished and
        commitTo() writes it into the lane (one undo step for the app).

        - Read: never writes.
        - Touch: writes while the control is held; on release the curve returns to what it
          was (a step back 1/64 beat after the release).
        - Latch: starts at the first touch and keeps writing the last value until the
          transport stops or the loop jumps back.
        - Write: writes the control's value for the whole time the song plays. */
    class AutomationWriter
    {
    public:
        /** Returns true when a pass has finished and waits for commitTo(). */
        bool tick (AutomationMode mode, bool playing, double beat, float liveValue, bool touched);

        /** True while points are being recorded: the engine should play the live value. */
        [[nodiscard]] bool isWriting() const noexcept { return writing; }
        [[nodiscard]] bool hasFinishedPass() const noexcept { return finished; }
        /** Writes the finished pass over its range (points thinned to `tolerance`). */
        void commitTo (AutomationLane&, float tolerance);
        /** Drops anything recorded (the lane was deleted or its mode changed). */
        void cancel() noexcept;

    private:
        void start (double beat, float value);
        void record (double beat, float value);
        void finish();

        bool writing = false, finished = false, latched = false;
        double fromBeat = 0.0, lastBeat = 0.0;
        std::vector<AutomationPoint> points, done;
        double doneFrom = 0.0, doneTo = 0.0;
    };
}
