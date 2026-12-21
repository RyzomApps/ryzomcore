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

#include <string>

namespace FISHING {
/// Phase of a fishing session. Stage 1 uses Waiting, Bite and Done; the stage-2 fight uses Drill.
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
	EventOutcome,
	/// Stage-2 drill: a fish pull opened its click window (Mapping.md, section 4).
	EventDrillPullStarted,
	/// Stage-2 drill: a missed pull window or an early click cracked the line, the fish is still on.
	EventDrillLineStrain
};

/// Timers of one fishing session, in game ticks (1 tick = 100 ms).
struct SConfig
{
	NLMISC::TGameCycle StrikeWindow;
	NLMISC::TGameCycle StrikeSlack;
	NLMISC::TGameCycle MaxDuration;

	/// Stage-2 drill (Mapping.md, section 4): after a landed strike the fish runs in bursts and the
	/// player must answer every pull with a click inside the pull window. FightPulls == 0 keeps the
	/// stage-1 behaviour: the landed strike lands the fish at once.
	sint32 FightPulls;
	sint32 FightMaxMissed;
	NLMISC::TGameCycle FightWindow;
	NLMISC::TGameCycle FightSlack;
	NLMISC::TGameCycle FightRestDelay;
	sint32 FightRecovery;
	/// Rod wear the phrase applies for one answered pull (0 keeps the rod untouched during a fight).
	float FightWear;

	SConfig()
	    : StrikeWindow(15)
	    , StrikeSlack(3)
	    , MaxDuration(300)
	    , FightPulls(0)
	    , FightMaxMissed(1)
	    , FightWindow(15)
	    , FightSlack(4)
	    , FightRestDelay(10)
	    , FightRecovery(0)
	    , FightWear(0.0f)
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

/// Look up one 'key:factor' entry in a stage-4 condition list (entries separated by ';',
/// FishingBite*Modifiers CVars). Keys match case-insensitively and tolerate surrounding spaces.
/// A missing key, an empty list or a malformed entry yields 1.0 (no modifier); factors are
/// clamped to 0.. and the caller clamps the resulting chance.
float lookupModifierFactor(const std::string &list, const std::string &key);

/**
 * Look up the entry of a stage-4 condition list that belongs to one item sheet (the bait list).
 * The server asks with CSheetId::toString(), which is the registry name **with** its extension
 * ("it_fishing_bait.sitem"), while a shard writes whichever form it has at hand. All three
 * spellings therefore address the same entry: the numeric sheet id ("8932654:1.2"), the registry
 * name with extension ("it_fishing_bait.sitem:1.2") and the bare name ("it_fishing_bait:1.2").
 * The numeric id wins, then the name with extension, then the bare name; a missing entry yields 1.0.
 */
float lookupSheetModifierFactor(const std::string &list, const std::string &sheetName, uint32 sheetId);

/**
 * Cap a computed catch quality at the rod quality (like a forage tool caps the material) and
 * clamp it to the 1..250 game quality range. A rod quality of 0 means the item carries no
 * quality cap, so existing data without a rod quality still yields the computed quality.
 */
uint16 capCatchQuality(sint32 quality, uint16 rodQuality);

/**
 * Relative bite chance factor of a bait quality: 1.0 for quality 0 or a non-positive bonus,
 * otherwise 1.0 + bonus * min(quality, 250) / 250. Bait quality never lowers the chance.
 */
float baitQualityFactor(uint16 baitQuality, float bonus);

/**
 * True when a raw material mp family id is on a bait allowlist (FishingBaitFamilies CVar, FI-48).
 * The list is ';' separated; an entry is one id ("248") or an inclusive range ("263-276"), blanks
 * and spaces are ignored and malformed entries are skipped. An empty list allows nothing, and the
 * unknown family 0 can never match, so unknown raw material fails closed.
 */
bool mpFamilyAllowed(const std::string &allowlist, uint32 familyId);

/**
 * One fishing spot definition: the validated fields of a `fishing_spot` primitive node (point
 * position plus the visual_sheet, loot_table, radius, stock and respawn_seconds string
 * properties; see leveldesign primitives/fishing_spots.primitive).
 */
struct SSpotDef
{
	std::string VisualSheet;
	float X;
	float Y;
	float Radius;
	uint16 Stock;
	uint32 RespawnSeconds;
	std::string LootTable;
};

/**
 * Parse and validate the data fields of one fishing spot. Pure: no file, no entities, no logging.
 * Numeric fields are strict decimal text, no trailing characters; a malformed field or an
 * out-of-range value yields false with a short reason in 'error'. Bounds (FI-52): |x|,|y| <=
 * 100000 m and non-finite numbers are refused; radius <= 0 means the 2 m default, above 100 m
 * is clamped to 100; stock is clamped to 0..65535, negative is refused; respawnSeconds is
 * clamped to 604800 (7 days), negative is refused.
 */
bool parseSpotDef(const std::string &visualSheet, const std::string &lootTable, double x, double y, const std::string &radius, const std::string &stock, const std::string &respawnSeconds, SSpotDef &spot, std::string &error);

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
	/// Strike inside the bite window (with slack) lands the fish or — when the config arms the
	/// stage-2 drill — starts the fight. In the drill, a strike inside the current pull window is a
	/// accepted pull; an early or late click cracks the line. Too early or too late at the bite
	/// spooks the fish.
	SEvent onAction(EAction action, NLMISC::TGameCycle now);

	/// Abort an active session (movement, death, logout, source lost).
	void abort();

	EPhase phase() const { return _Phase; }
	EOutcome outcome() const { return _Outcome; }
	bool isActive() const { return _Phase == PhaseWaiting || _Phase == PhaseBite || _Phase == PhaseDrill; }

	/// Absolute cycles of the current session.
	NLMISC::TGameCycle biteCycle() const { return _BiteCycle; }
	NLMISC::TGameCycle windowEndCycle() const { return _WindowEndCycle; }
	NLMISC::TGameCycle endCycle() const { return _EndCycle; }

	/// Strike is accepted from the bite until the window end plus the ping slack (inclusive).
	bool isStrikeAccepted(NLMISC::TGameCycle now) const;

	/// Stage-2 drill state (hidden from the client; surfaced only through chat flavor).
	/// Accepted pulls the fish still needs; 0 once it is tired enough to land.
	sint32 fishStamina() const { return _FishStamina; }
	/// Pulls answered so far.
	sint32 pullsDone() const { return _PullsDone; }
	/// Missed pull windows (or early clicks) the line can still take before the fish is lost.
	sint32 lineHealth() const { return _LineHealth; }
	/// End of the open pull window, 0 while the fish rests between pulls.
	NLMISC::TGameCycle pullWindowEndCycle() const { return _PullWindowEndCycle; }
	/// The fish is in its last stamina step: the flavor prompt tells the player to land it.
	bool weakFish() const { return _Phase == PhaseDrill && _FishStamina <= 1; }

	/// Rod wear the phrase applies for one answered pull (0 keeps the rod untouched during a fight).
	float fightWear() const { return _Config.FightWear; }

private:
	/// A landed strike when the config arms the drill: enter PhaseDrill and open the first pull window.
	SEvent enterDrill(NLMISC::TGameCycle now);

	/// A click while in PhaseDrill: accepted pull inside the window, line strain outside it.
	SEvent onDrillClick(NLMISC::TGameCycle now);

	/// The line took one missed pull or early click; lost the fish when no health is left.
	SEvent crackLine(NLMISC::TGameCycle now, EEvent eventType);

	EPhase _Phase;
	EOutcome _Outcome;
	SConfig _Config;
	NLMISC::TGameCycle _StartCycle;
	NLMISC::TGameCycle _BiteCycle;
	NLMISC::TGameCycle _WindowEndCycle;
	NLMISC::TGameCycle _EndCycle;
	bool _BiteWillCome;

	// Stage-2 drill state.
	sint32 _FishStamina;
	sint32 _InitialStamina;
	sint32 _LineHealth;
	sint32 _PullsDone;
	NLMISC::TGameCycle _PullWindowEndCycle;
	NLMISC::TGameCycle _FightRestCycle;
};
}

#endif // RY_FISHING_H

/* End of fishing.h */
