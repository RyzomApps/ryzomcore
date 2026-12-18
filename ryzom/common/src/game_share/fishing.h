// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

#ifndef RY_FISHING_H
#define RY_FISHING_H

#include "nel/misc/types_nl.h"
#include "nel/misc/time_nl.h"

namespace FISHING {
/// Phase of a fishing session. Stage 1 uses Waiting, Bite and Done; Drill comes in stage 2.
enum EPhase
{
	PhaseNone = 0,
	PhaseWaiting,
	PhaseBite,
	PhaseDrill,
	PhaseDone
};

/// Input action sent by the client during a fishing session.
enum EAction
{
	ActionStrike = 0,
	ActionHold,
	ActionGive,
	ActionReel
};

/// Result of a fishing session.
enum EOutcome
{
	OutcomeNone = 0,
	OutcomeLanded,
	OutcomeSpooked,
	OutcomeLost,
	OutcomeAborted,
	OutcomeExpired,
	/// The cast was valid but no fish took the bait. The session ends at the rolled bite cycle.
	OutcomeNoBite
};

/// Event returned by CFishingSession::update() and CFishingSession::onAction().
enum EEvent
{
	EventNone = 0,
	EventBiteStarted,
	EventStrikeResult,
	EventOutcome
};

/// Timers of one fishing session, in game ticks (1 tick = 100 ms).
struct SConfig
{
	NLMISC::TGameCycle StrikeWindow;
	NLMISC::TGameCycle StrikeSlack;
	NLMISC::TGameCycle MaxDuration;

	SConfig()
	    : StrikeWindow(15)
	    , StrikeSlack(3)
	    , MaxDuration(300)
	{
	}
};

/// Event with the outcome of the session when there is one.
struct SEvent
{
	EEvent Type;
	EOutcome Outcome;

	SEvent()
	    : Type(EventNone)
	    , Outcome(OutcomeNone)
	{
	}

	SEvent(EEvent type, EOutcome outcome = OutcomeNone)
	    : Type(type)
	    , Outcome(outcome)
	{
	}
};

/**
 * Server-side state machine of one fishing session.
 * Pure logic: no entities, no inventory, no random generator. The caller passes absolute
 * game cycles and the rolled bite delay. The server owns all timers; the client only sends actions.
 */
class CFishingSession
{
public:
	CFishingSession();

	/// Clear the session to PhaseNone / OutcomeNone.
	void reset();

	/// Start a new session at 'now' with the already rolled bite delay (ticks).
	/// When 'biteWillCome' is false the cast still takes the full wait but no bite ever opens:
	/// update() reports OutcomeNoBite at the rolled bite cycle.
	/// Returns false if the session is already active or the delay is negative.
	bool begin(const SConfig &config, NLMISC::TGameCycle now, sint32 biteDelay, bool biteWillCome = true);

	/// Advance the absolute timers to 'now'. Returns EventBiteStarted when the bite opens,
	/// or an outcome event when the window or the session times out.
	SEvent update(NLMISC::TGameCycle now);

	/// Handle a client action that arrived at 'now' (server tick).
	/// Strike inside the bite window (with slack) lands the fish; too early or too late spooks it.
	/// Actions for later stages are ignored in stage 1.
	SEvent onAction(EAction action, NLMISC::TGameCycle now);

	/// Abort an active session (movement, death, logout, source lost).
	void abort();

	EPhase phase() const { return _Phase; }
	EOutcome outcome() const { return _Outcome; }
	bool isActive() const { return _Phase == PhaseWaiting || _Phase == PhaseBite; }

	/// Absolute cycles of the current session.
	NLMISC::TGameCycle biteCycle() const { return _BiteCycle; }
	NLMISC::TGameCycle windowEndCycle() const { return _WindowEndCycle; }
	NLMISC::TGameCycle endCycle() const { return _EndCycle; }

	/// Strike is accepted from the bite until the window end plus the ping slack (inclusive).
	bool isStrikeAccepted(NLMISC::TGameCycle now) const;

private:
	EPhase _Phase;
	EOutcome _Outcome;
	SConfig _Config;
	NLMISC::TGameCycle _StartCycle;
	NLMISC::TGameCycle _BiteCycle;
	NLMISC::TGameCycle _WindowEndCycle;
	NLMISC::TGameCycle _EndCycle;
	bool _BiteWillCome;
};
}

#endif // RY_FISHING_H

/* End of fishing.h */
