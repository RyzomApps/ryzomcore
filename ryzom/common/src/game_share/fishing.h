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
#include "nel/misc/vector_2f.h"
#include "game_share/skills.h"

#include <string>
#include <vector>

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
	ActionReel,
	/// FI-56: cast/wait stanza root (BFIA); starts a session when idle.
	ActionCast,
	/// FI-56: chum stanza root (BFIC); out-of-session chum, applied by FI-57.
	ActionChum
};

/// FI-58: cast method selected by the BFIA root brick IndexInFamily (1 Float, 2 Bottom, 3 Lure).
enum EMethod
{
	MethodFloat = 0,
	MethodBottom,
	MethodLure
};

/// FI-59: region of a fishing spot; selects the regional fishing skill branch.
enum ESpotRegion
{
	SpotRegionForest = 0,
	SpotRegionDesert,
	SpotRegionJungle,
	SpotRegionLake,
	SpotRegionRoots
};

/// FI-64: number of fishing regions; sizes the candidate pools of the EGS spot manager.
static const uint32 SpotRegionCount = SpotRegionRoots + 1;

/// FI-73: dart direction of the tension drill. Shore drifts the line tension toward the rod
/// (100), Sea lets the fish sulk toward the slack end (0), Neutral holds it.
enum EDartDirection
{
	DartNeutral = 0,
	DartSea = -1,
	DartShore = 1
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
	OutcomeNoBite,
	/// FI-90: the drill reached its hard time limit with the fish still hooked: a distinct
	/// timeout loss, appended after OutcomeNoBite (protocol values never renumber).
	OutcomeTimeout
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
	EventDrillLineStrain,
	/// FI-73 tension drill: the fish changed its dart direction (shore, neutral or sea).
	EventDrillDartChanged,
	/// FI-73 tension drill: the fish is tired enough to land with one reel stroke (FI-90 autocatch).
	EventDrillTiredReached,
	/// FI-90: a drill stroke was accepted and its action bar started; further drill clicks are
	/// refused while the bar runs.
	EventDrillStrokeStarted,
	/// FI-90: a drill stroke bar ended and its tension step was applied; the phrase sends the
	/// DRILL snapshot for it. A stroke that lands or loses the fish reports the outcome event
	/// instead.
	EventDrillStrokeCompleted
};

/// FI-56: effect values collected from the graded action stanzas. Defaults keep the legacy
/// root-only phrase unchanged (base strike window, no bonus, no progress).
struct SActionParams
{
	/// Multiplier of the bite strike window (0.65..1.5).
	float StrikeWindowFactor;
	/// Hook quality bonus of the strike grade (clamped to 0..30, FI-73 quality ladder).
	sint32 StrikeQuality;
	/// FI-73: line tension gained by an accepted Reel stroke (1..25, tension points of 0..100).
	sint32 ReelProgress;
	/// FI-73: line tension lost by an accepted Give stroke (1..25).
	sint32 GiveProgress;
	/// Chum quality grade (1..25), used by the FI-57 chum action.
	sint32 ChumGrade;
	/// STA credit of the clicked action stanza (clamped >= 0 by the phrase build).
	sint32 StaminaCost;
	/// False refuses an otherwise accepted action without progress, toggle or strain.
	bool StaminaAvailable;

	SActionParams()
	    : StrikeWindowFactor(1.0f)
	    , StrikeQuality(0)
	    , ReelProgress(1)
	    , GiveProgress(1)
	    , ChumGrade(1)
	    , StaminaCost(0)
	    , StaminaAvailable(true)
	{
	}
};

/**
 * True when 'action' is the expected answer in 'phase': Strike in Bite, Reel or Give in the
 * FI-73 tension drill, Strike in the legacy pull drill, or Reel in Waiting (cancel the cast).
 */
bool isNominalAction(EAction action, EPhase phase, bool drillStanzas);

/**
 * STA credit charged for the clicked action: the clicked SActionParams::StaminaCost for a
 * nominal action, 0 for the free Waiting-cancel Reel and for every non-nominal action.
 */
sint32 actionStaminaCost(const SActionParams &params, EAction action, EPhase phase, bool drillStanzas);

/**
 * Saturating game-cycle addition: 'now + ticks' clamped to the TGameCycle maximum, so an
 * absolute deadline never wraps back into the past near the end of the 32-bit cycle.
 */
NLMISC::TGameCycle saturatingTickAdd(NLMISC::TGameCycle now, NLMISC::TGameCycle ticks);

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
	/// FI-56: true runs the FI-73 tension drill; false keeps the legacy re-click pull drill for a
	/// root-only BFIA phrase. Existing profiles and tests stay valid either way.
	bool DrillStanzas;
	/// FI-73: seed of the deterministic dart LCG (0 = default roll), set per rolled fish so tests
	/// and shard logs reproduce the dart sequence.
	uint32 FightDartSeed;

	/// FI-73 tension drill (Fishing Fight Window Sketch.md): line tension 0..100 (100 rod side,
	/// 0 sea side) and tiredness 0..100. Tension drifts with the fish dart; tiredness rises only
	/// while the tension stays inside the green band. Rates are per second (1 tick = 100 ms).
	float DrillTensionStart; // tension when the fight opens (50)
	NLMISC::TGameCycle DrillDartTicks; // ticks between dart re-rolls (20 = 2.0 s)
	float DrillRunRate; // tension per second toward the rod side (8)
	float DrillSulkRate; // tension per second toward the sea side (6)
	float DrillTiredRate; // tiredness per second inside the green band (4)
	float DrillTiredEnough; // tiredness needed before the fish can land (100)
	float DrillGreenHalfWidth; // FI-90/FI-109: static green band half-width around 50 while not tired (15)
	sint32 DrillSnapTension; // the line snaps at this tension while not tired enough (100)
	sint32 DrillSlackTension; // the fish escapes at or below this tension (5)
	NLMISC::TGameCycle DrillSlackGrace; // ticks at or below the slack tension before escape (5)
	/// FI-90: ticks of one short drill action bar; a stroke applies its tension step at the bar
	/// end and locks further drill clicks while it runs (15 = 1.5 s).
	NLMISC::TGameCycle DrillActionTicks;
	/// FI-90: ticks of the hard drill deadline measured from fight entry, 0 keeps the drill
	/// unlimited (1200 = 120 s). At expiry the fight ends with OutcomeTimeout.
	NLMISC::TGameCycle DrillTimeLimitTicks;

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
	    , DrillStanzas(false)
	    , FightDartSeed(0)
	    , DrillTensionStart(50.0f)
	    , DrillDartTicks(20)
	    , DrillRunRate(8.0f)
	    , DrillSulkRate(6.0f)
	    , DrillTiredRate(4.0f)
	    , DrillTiredEnough(100.0f)
	    , DrillGreenHalfWidth(15.0f)
	    , DrillSnapTension(100)
	    , DrillSlackTension(5)
	    , DrillSlackGrace(5)
	    , DrillActionTicks(15)
	    , DrillTimeLimitTicks(0)
	{
	}
};

/// FI-58: tuning profile of one cast method. The default constructor is neutral (Float behavior).
struct SMethodProfile
{
	float FocusDrainFactor;
	float BiteDelayFactor;
	float WindowFactor;
	float ProgressFactor;
	sint32 QualityBias;

	SMethodProfile()
	    : FocusDrainFactor(1.0f)
	    , BiteDelayFactor(1.0f)
	    , WindowFactor(1.0f)
	    , ProgressFactor(1.0f)
	    , QualityBias(0)
	{
	}
};

/// FI-57: chum state of one spot, shared by all players. Power 0 means no active chum.
struct SChumState
{
	uint16 Power;
	NLMISC::TGameCycle EndCycle;

	SChumState()
	    : Power(0)
	    , EndCycle(0)
	{
	}

	/// True when chum is active at 'now'.
	bool active(NLMISC::TGameCycle now) const { return Power > 0 && now < EndCycle; }

	/// Active power at 'now', 0 when inactive (captured by a cast for its effects).
	uint16 power(NLMISC::TGameCycle now) const { return active(now) ? Power : 0; }

	/**
	 * Apply a new chum: refused (false, state untouched) when chum is active and 'power' is not
	 * stronger than the active one. Otherwise the state takes the new power (replace if stronger,
	 * an expired or empty state takes any power) and ends at 'now + durationTicks', so a stronger
	 * chum also refreshes the duration. A zero power never applies.
	 */
	bool apply(uint16 power, NLMISC::TGameCycle durationTicks, NLMISC::TGameCycle now)
	{
		if (power == 0)
			return false;
		if (active(now) && power <= Power)
			return false;
		Power = power;
		EndCycle = saturatingTickAdd(now, durationTicks);
		return true;
	}

	/// Clear an expired chum so a finished buff leaves no stale state behind.
	void expire(NLMISC::TGameCycle now)
	{
		if (Power > 0 && now >= EndCycle)
		{
			Power = 0;
			EndCycle = 0;
		}
	}
};

/// FI-62: stock state of one spot (consume/cooldown/refill), kept free of EGS so the spot
/// exhaustion and respawn rules are unit-testable in ryzom_fishing_test.
struct SStockState
{
	uint16 Stock;
	uint16 MaxStock;
	NLMISC::TGameCycle RespawnTicks;
	NLMISC::TGameCycle RespawnCounter;

	SStockState()
	    : Stock(0)
	    , MaxStock(0)
	    , RespawnTicks(0)
	    , RespawnCounter(0)
	{
	}

	/// Remove one fish from the stock. Returns false when the spot is empty. A consumed
	/// point below max stock arms the respawn cooldown if none is already running.
	bool consume()
	{
		if (Stock == 0)
			return false;

		--Stock;
		if (Stock < MaxStock && RespawnCounter == 0)
			RespawnCounter = RespawnTicks;
		return true;
	}

	/// FI-108: true only when update() can change the stock: below max stock and a positive
	/// respawn delay. Spots that return false skip the per-tick weather lookup in tickUpdate().
	bool canRefill() const
	{
		return Stock < MaxStock && RespawnTicks > 0;
	}

	/// One EGS tick: count the cooldown down and refill one point when it ends. A spot at
	/// max stock or with RespawnTicks 0 never refills.
	void update()
	{
		if (canRefill())
		{
			if (RespawnCounter > 0)
			{
				--RespawnCounter;
				if (RespawnCounter == 0)
					++Stock;
			}
			if (Stock < MaxStock && RespawnCounter == 0)
				RespawnCounter = RespawnTicks;
		}
	}

	/// Check the distance from a position (metres) against the spot radius plus the given
	/// range; the boundary itself counts as in range.
	static bool inRange(const NLMISC::CVector2f &pos, const NLMISC::CVector2f &center, float radius, float extraRange)
	{
		const NLMISC::CVector2f delta = pos - center;
		const float maxDist = radius + extraRange;
		return delta.sqrnorm() <= maxDist * maxDist;
	}
};

/// FI-58: map the BFIA root IndexInFamily to a cast method. Only 1 (Float), 2 (Bottom) and
/// 3 (Lure) are valid; any other index warns and falls back to Float.
EMethod methodFromRootIndex(uint8 rootIndex);

/// FI-58: built-in defaults per method (Float neutral; Bottom/Lure as the CVar default list).
SMethodProfile defaultMethodProfile(EMethod method);

/// FI-58: look up the profile of 'method' in a ';' separated list of
/// 'method:focusDrainFactor:biteDelayFactor:windowFactor:progressFactor:qualityBias' entries.
/// Method names are case-insensitive (float|bottom|lure or 1|2|3) and malformed entries are
/// skipped with a warning. Factors are clamped to safe bounds; a missing entry keeps the
/// built-in default, so an empty or broken list leaves Float neutral.
SMethodProfile lookupMethodProfile(const std::string &list, EMethod method);

/// FI-58: scale ticks by a method factor (rounded, clamped to 1..1000000 when ticks > 0).
/// A non-positive or non-finite factor keeps the base ticks unchanged.
NLMISC::TGameCycle scaleByMethodFactor(NLMISC::TGameCycle ticks, float factor);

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

/// FI-65: deposit-style whitelist check (the forage deposits gate availability with
/// CDeposit::matchSeason/matchWeather/matchTimeOfDay): an empty list allows every key (shipped
/// behaviour), a non-empty ';' separated list allows only the listed keys. Keys match
/// case-insensitively and tolerate surrounding spaces; blank entries are ignored.
bool nameListAllows(const std::string &list, const std::string &key);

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
 * FI-56 quality band helpers: the cast band max is the FI_QUALITY value (50..250), the band
 * min is the previous band max + 1 (first band starts at 1): 50 -> 1, 100 -> 51, 150 -> 101,
 * 200 -> 151, 250 -> 201. The result is clamped to 1..250.
 */
uint16 bandMinForQualityMax(sint32 qualityMax);

/**
 * Apply the cast band and the rod cap: clamp(natural + strikeBonus, bandMin, bandMax) in 1..250,
 * then cap at rodQuality (0 means the rod carries no cap, like capCatchQuality).
 */
uint16 applyBandQuality(sint32 natural, sint32 strikeBonus, sint32 bandMin, sint32 bandMax, uint16 rodQuality);

/**
 * FI-120: inputs of the landed-fish quality roll, shared by the full-bag pre-check and
 * grantCatch so both decide on the exact quality that will be granted.
 */
struct SCatchQualityInputs
{
	sint32 SkillValue;
	sint32 SkillQuality;
	sint32 ChumBonus;
	sint32 StrikeBonus;
	sint32 MethodBias;
	sint32 BaitBias;
	sint32 BandMin;
	sint32 BandMax;
	uint16 RodQuality;
};

/**
 * FI-120: quality of one landed loot entry: entryLevel (or SkillValue when 0) + SkillQuality +
 * ChumBonus, plus StrikeBonus + MethodBias + BaitBias, clamped to the cast band and capped at
 * the rod quality.
 */
uint16 catchQualityForEntry(const SCatchQualityInputs &inputs, sint32 entryLevel);

/**
 * FI-120: room one existing bag stack contributes to a landed fish of 'requestedQuality'.
 * Stacks take only the same quality and only while not full.
 */
uint32 catchStackRoom(sint32 requestedQuality, sint32 existingQuality, uint32 existingStackSize, uint32 maxStackSize);

/**
 * Focus drained for 'elapsedTicks' in Waiting: budget * methodFactor * elapsed / drainSeconds,
 * floored and capped at budget. Non-positive budget, factor, drainSeconds or elapsed yield 0.
 */
sint32 focusDrainForTicks(sint32 budget, float methodFactor, float drainSeconds, NLMISC::TGameCycle elapsedTicks);

/// Focus refunded on a landed catch: floor(drained * ratio), ratio clamped to 0..1.
sint32 focusRefundAmount(sint32 drained, float ratio);

/**
 * FI-57: effective chum power of one chum item: item quality + 10 * (grade - 1), clamped to
 * 1..250 (FI-73 quality ladder). Grades are clamped to 1..25 before the step, so a broken grade
 * never overflows it.
 */
uint16 chumPowerFor(uint16 itemQuality, sint32 grade);

/**
 * FI-57: relative bite chance factor of active chum power: 1.0 for a non-positive bonus,
 * otherwise 1.0 + bonus * power / 250. Chum never lowers the chance.
 */
float chumBiteChanceFactor(uint16 power, float bonus);

/**
 * FI-57: catch quality bonus of active chum power: round(bonus * power / 250), 0 for a
 * non-positive bonus. The caller adds it to the natural quality before the band clamp and
 * caps the result at FishingChumMax and the rod quality.
 */
sint32 chumQualityBonus(uint16 power, float bonus);

/**
 * FI-63: catch quality bias of the bait item quality, on the same route as the method QualityBias:
 * round(bonus * min(quality, 250) / 250), 0 for a non-positive bonus. The caller adds it to the
 * strike grade bonus and the method bias before the band clamp and the rod cap.
 */
sint32 baitQualityBias(uint16 baitQuality, float bonus);

/**
 * FI-123: fish title classes of the FISHING:DRILL and FISHING:LANDED impulses. The wire value is
 * size class * 3 + behaviour class (0..8, unchanged); the client shows it as 'size x behaviour'.
 */
enum ETitleSize
{
	TitleSizeSmall = 0,
	TitleSizeMedium = 1,
	TitleSizeBig = 2
};

/// FI-123: behaviour class of the species, from the window of one of its fight steps in ticks.
enum ETitleBehaviour
{
	TitleBehaviourSluggish = 0,
	TitleBehaviourNormal = 1,
	TitleBehaviourAgile = 2
};

/// FI-123: size class thresholds in grams (the CStaticItem weight unit): < 200 small, 200..399
/// medium, >= 400 big.
static const uint32 TitleSizeMediumMinGrams = 200;
static const uint32 TitleSizeBigMinGrams = 400;

/// FI-123: behaviour class thresholds: <= 8 ticks (0.8 s) agile, 9..14 normal, >= 15 sluggish.
static const NLMISC::TGameCycle TitleBehaviourAgileMaxTicks = 8;
static const NLMISC::TGameCycle TitleBehaviourNormalMaxTicks = 14;

/// FI-123: size class of a fish from its weight in grams.
ETitleSize titleSizeForWeightGrams(uint32 weightGrams);

/// FI-123: behaviour class of a fish from its species fight window in ticks (0 counts as agile).
ETitleBehaviour titleBehaviourForWindowTicks(NLMISC::TGameCycle windowTicks);

/**
 * FI-123: the 0..8 DRILL/LANDED title class of a fish: its size class (weight in grams) times 3
 * plus its behaviour class (species fight window in ticks). A weight of 0 reads as small.
 */
uint8 fishTitleClass(uint32 weightGrams, NLMISC::TGameCycle windowTicks);

/**
 * FI-123: one parsed entry of the FishingFightProfiles CVar. The shipped format is
 * 'sheet:pulls:windowSeconds:maxMissed:xpFactor'; the optional 6th field 'weightGrams' is the
 * species title size source (grams, the CStaticItem weight unit). Window is stored in ticks
 * (10 per second, as the phrase ticksFromSeconds does), WeightGrams is 0 when the entry does not
 * carry it (no size source: the title falls back to the sheet weight).
 */
struct SFightProfileEntry
{
	std::string Sheet;
	sint32 Pulls;
	NLMISC::TGameCycle Window;
	sint32 MaxMissed;
	float XpFactor;
	uint32 WeightGrams;

	SFightProfileEntry()
	    : Pulls(0)
	    , Window(0)
	    , MaxMissed(0)
	    , XpFactor(0.0f)
	    , WeightGrams(0)
	{
	}
};

/**
 * FI-123: parse one FishingFightProfiles entry (the ';' split is done by the caller). Values are
 * clamped to the safe bounds of the phrase CVars: pulls and maxMissed 0..100, window 0..100000 s,
 * xpFactor 0..1000, weightGrams 0..100000; a non-numeric or out-of-range number takes the lower
 * bound, like the phrase clamp helpers. False when the entry has too few fields or a blank sheet
 * (the caller warns and skips it). An entry without the 6th field is valid and keeps WeightGrams 0.
 */
bool parseFightProfileEntry(const std::string &entry, SFightProfileEntry &out);

/**
 * Worst-case tick budget of a drill fight: the legacy drill counts FightPulls pull steps, each
 * with window + slack + rest delay; the FI-73 tension drill counts the ticks to tire the fish
 * plus two dart turns and the slack grace tail. Saturating arithmetic so extreme CVar values
 * cannot wrap.
 */
NLMISC::TGameCycle fightBudgetTicks(const SConfig &config);

/**
 * FI-71: expected legacy drill fight duration in ticks for the action bar. Assumes the player
 * answers each window near its midpoint with one pull per remaining stamina. The estimate never
 * exceeds fightBudgetTicks (the worst case) and is 0 when no stamina remains. The FI-90 tension
 * drill arms a short action bar per stroke instead of estimating a fight bar, so it does not use
 * this.
 */
NLMISC::TGameCycle fightBarEstimateTicks(const SConfig &config, sint32 remainingStamina);

/// FI-90/FI-109: green band half-width at 'tiredness': static DrillGreenHalfWidth while the fish is not
/// tired enough, 100 (whole bar) once it is; clamped to 0..100.
float drillGreenHalfWidth(const SConfig &config, float tiredness);

/// FI-90: green band edges at 'tiredness': centre 50 +/- the half width, clamped to 0..100;
/// once tired enough the band is the whole bar 0..100.
void drillGreenBand(const SConfig &config, float tiredness, float &lo, float &hi);

/**
 * FI-76: ticks between the two halves of a mid-fight reel stroke. _Behaviour is a mirror value the
 * EGS packs once per tick, so EXTRACTING_END and EXTRACTING written in the same tick collapse into
 * the last one and the client never sees the enum change (no stroke per pull). The end clip needs a
 * few ticks to read as a pull, the drill window is far longer (>= 1.3 s measured).
 */
const NLMISC::TGameCycle ReelStrokeGapTicks = 2;

/**
 * FI-76: tick on which the EXTRACTING half of a reel stroke goes out, after the EXTRACTING_END
 * write on 'endTick'. The gap shrinks to the drill pause 'restDelay' when that leaves room, so the
 * follow-up never waits past the tick the next pull can be accepted from; 1 tick is the floor.
 */
NLMISC::TGameCycle reelStrokeFollowUpTick(NLMISC::TGameCycle endTick, NLMISC::TGameCycle restDelay);

/**
 * True when a raw material mp family id is on a bait allowlist (FishingBaitFamilies CVar, FI-48).
 * The list is ';' separated; an entry is one id ("248") or an inclusive range ("263-276"), blanks
 * and spaces are ignored and malformed entries are skipped. An empty list allows nothing, and the
 * unknown family 0 can never match, so unknown raw material fails closed.
 */
bool mpFamilyAllowed(const std::string &allowlist, uint32 familyId);

/**
 * Parse a fishing spot region name (forest|desert|jungle|lake|roots, exact lowercase).
 * Returns false for any other text and leaves 'region' unchanged.
 */
bool parseSpotRegion(const std::string &text, ESpotRegion &region);

/**
 * FI-59: master skill branch of a region (the AEM node, like CForagePhrase::getForageSkillByEcotype).
 * Any value outside ESpotRegion falls back to SKILLS::SFI, the fishing root.
 */
SKILLS::ESkills regionSkill(ESpotRegion region);

/**
 * One fishing spot definition: the validated fields of a `fishing_spot` primitive node (point
 * position plus the visual_sheet, loot_table, radius, stock, respawn_seconds and region string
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
	/// FI-59: region of the spot; an empty region text defaults to desert.
	ESpotRegion Region;
};

/**
 * Parse and validate the data fields of one fishing spot. Pure: no file, no entities, no logging.
 * Numeric fields are strict decimal text, no trailing characters; a malformed field or an
 * out-of-range value yields false with a short reason in 'error'. Bounds (FI-52): |x|,|y| <=
 * 100000 m and non-finite numbers are refused; radius <= 0 means the 2 m default, above 100 m
 * is clamped to 100; stock is clamped to 0..65535, negative is refused; respawnSeconds is
 * clamped to 604800 (7 days), negative is refused. The region (FI-59) must be
 * forest|desert|jungle|lake|roots; an empty region defaults to desert, an unknown name is refused.
 */
bool parseSpotDef(const std::string &visualSheet, const std::string &lootTable, double x, double y, const std::string &radius, const std::string &stock, const std::string &respawnSeconds, const std::string &region, SSpotDef &spot, std::string &error);

/**
 * FI-64: active set of one region's fishing spot candidate pool (rotating active spots).
 * Pure math over a stable candidate order (the EGS spot manager keeps the primitive load
 * order); returns the selected candidate positions, sorted ascending, deterministic for
 * equal inputs.
 *
 * activeCount 0 or >= candidateCount selects every candidate (the shipped behaviour: all
 * spots active). candidateCount 0 yields an empty selection. Otherwise exactly activeCount
 * positions are selected: a window of activeCount positions rotating by one per rotationIndex
 * over the candidate ring, (rotationIndex + i) % candidateCount for i = 0..activeCount-1.
 * Every candidate is therefore active for the same number of consecutive rotation periods,
 * rotationIndex values that differ by a multiple of candidateCount select the same set, and
 * rotationIndex 0 is the initial window.
 */
std::vector<uint32> selectActiveSpots(uint32 candidateCount, uint32 activeCount, uint64 rotationIndex);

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
	/// stage-2 drill - starts the fight. In the legacy drill, a strike inside the current pull
	/// window is an accepted pull; an early or late click cracks the line. Too early or too late at
	/// the bite spooks the fish.
	SEvent onAction(EAction action, NLMISC::TGameCycle now);

	/// FI-56 action overload: carries the stanza effect values (strike window/quality, tension
	/// steps, chum grade) and the stamina gate. With DrillStanzas the bite strike opens the FI-73
	/// tension drill: Reel raises tension, Give lowers it, and a tired fish lands on one accepted
	/// Reel at its stroke end (FI-90 autocatch, no land tension).
	SEvent onAction(EAction action, const SActionParams &params, NLMISC::TGameCycle now);

	/// Abort an active session (movement, death, logout, source lost).
	void abort();

	EPhase phase() const { return _Phase; }
	EOutcome outcome() const { return _Outcome; }
	bool isActive() const { return _Phase == PhaseWaiting || _Phase == PhaseBite || _Phase == PhaseDrill; }

	/// Absolute cycles of the current session.
	NLMISC::TGameCycle biteCycle() const { return _BiteCycle; }
	NLMISC::TGameCycle windowEndCycle() const { return _WindowEndCycle; }
	NLMISC::TGameCycle endCycle() const { return _EndCycle; }

	/// FI-113: cycle a nominal-grade (FI_STRIKE_WINDOW factor 1.0) strike stops being accepted:
	/// window end plus the ping slack. A stanza with a wider factor silently keeps more time.
	NLMISC::TGameCycle strikeDeadlineCycle() const;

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
	/// The fish is in its last stamina step (legacy drill) or tired enough to land (tension drill):
	/// the flavor prompt tells the player to land it.
	bool weakFish() const { return _Phase == PhaseDrill && (usesActionStanzas() ? tiredEnough() : _FishStamina <= 1); }

	/// FI-73 tension drill: line tension 0..100 (100 rod side, 0 sea side), tiredness 0..100 and
	/// the current dart direction. Neutral values outside a tension drill.
	float tension() const { return _Tension; }
	float tiredness() const { return _Tiredness; }
	EDartDirection dart() const { return _Dart; }
	/// FI-90: true once the fish is tired enough to land with one accepted Reel stroke.
	bool tiredEnough() const { return _Config.DrillStanzas && _Tiredness >= _Config.DrillTiredEnough; }
	/// FI-90: green band edges at the current tiredness, for the DRILL impulse snapshot.
	void greenBand(float &lo, float &hi) const { drillGreenBand(_Config, _Tiredness, lo, hi); }
	/// FI-90: true while a drill stroke bar runs; further drill clicks are refused while it does.
	bool drillStrokeRunning(NLMISC::TGameCycle now) const { return _StrokePending && now < _StrokeEndCycle; }
	/// FI-90: ticks (tenths of a second) left on the drill deadline for the DRILL snapshot;
	/// saturated to 6000 (the client rejects more), 0 outside the drill or once expired,
	/// 6000 when the drill has no limit.
	uint16 drillTimeLeftDs(NLMISC::TGameCycle now) const;
	/// FI-73: tension near the snap limit while the fish is not tired enough yet (impulse warning).
	bool snapWarning() const { return _Config.DrillStanzas && !tiredEnough() && _Tension >= (float)(_Config.DrillSnapTension - 10); }
	/// FI-73: true when the session runs the FI-73 tension drill (false = legacy pull drill).
	bool usesActionStanzas() const { return _Config.DrillStanzas; }
	/// FI-56: hook quality bonus of the strike grade that started this fight (0 for none).
	sint32 strikeQualityBonus() const { return _StrikeQualityBonus; }

	/// Rod wear the phrase applies for one answered pull (0 keeps the rod untouched during a fight).
	float fightWear() const { return _Config.FightWear; }

	/// FI-76: pause the drill forces between two accepted pulls, in ticks (the reel-stroke follow-up
	/// has to land inside it).
	NLMISC::TGameCycle fightRestDelay() const { return _Config.FightRestDelay; }

private:
	/// A landed strike when the config arms the drill: enter PhaseDrill and open the first window.
	SEvent enterDrill(NLMISC::TGameCycle now);

	/// Legacy drill click: accepted pull inside the window, line strain outside it.
	SEvent onDrillClick(NLMISC::TGameCycle now);

	/// FI-73 tension drill click: Reel or Give starts a FI-90 stroke bar (locked until its end);
	/// the tension step applies at bar end in resolveStroke().
	SEvent onDrillAction(EAction action, const SActionParams &params, NLMISC::TGameCycle now);

	/// FI-90: a stroke bar ended at 'now': apply its tension step and check snap and slack; a
	/// tired Reel lands the fish (autocatch). Returns the stroke's outcome or completion event.
	SEvent resolveStroke(NLMISC::TGameCycle now);

	/// FI-73 tension drill tick: drift with the dart, tire inside the green band, then the snap
	/// and slack checks. Returns an event when the fight changes state. FI-90: once the fish is
	/// tired enough the drift and snap/slack checks stop; the deadline check in update() decides
	/// the fight's end.
	SEvent advanceDrill(NLMISC::TGameCycle ticks, NLMISC::TGameCycle now);

	/// FI-73: re-roll the dart direction (deterministic LCG) and set the next dart end cycle.
	void rollDart(NLMISC::TGameCycle now);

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
	sint32 _StrikeQualityBonus;

	// FI-73 tension drill state.
	float _Tension;
	float _Tiredness;
	EDartDirection _Dart;
	NLMISC::TGameCycle _DartEndCycle;
	uint32 _DartRoll;
	NLMISC::TGameCycle _DrillTickCycle;
	NLMISC::TGameCycle _SlackCycle;

	// FI-90 drill stroke and deadline state.
	bool _StrokePending;
	EAction _StrokeAction;
	sint32 _StrokeStep;
	NLMISC::TGameCycle _StrokeEndCycle;
	NLMISC::TGameCycle _DrillEndCycle;
};
}

#endif // RY_FISHING_H

/* End of fishing.h */
