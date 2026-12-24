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

#ifndef NL_FISHING_PHRASE_H
#define NL_FISHING_PHRASE_H

#include "nel/misc/sheet_id.h"

#include "forage_phrase.h"
#include "game_share/fishing.h"
#include "game_item_manager/game_item_ptr.h"

#include <utility>
#include <vector>

namespace FISHING {
/// True when the item counts as a fishing rod (CVar list or HARVEST_TOOL family).
bool isAcceptableRod(const CGameItemPtr &item);
/// True when the item counts as fishing bait (CVar sheet list, or RAW_MATERIAL whose mp family
/// is on the FishingBaitFamilies allowlist, stack > 0).
bool isAcceptableBait(const CGameItemPtr &item);
/// FI-57: True when the item counts as chum (RAW_MATERIAL whose mp family is on the
/// FishingChumFamilies allowlist, stack > 0).
bool isAcceptableChum(const CGameItemPtr &item);
}

class CFishingSpot;
class CStaticLootSet;
class CInventoryBase;

/**
 * Fishing phrase: cast/wait/bite/strike/catch and the drill after a landed strike.
 * Built like CFgExtractionPhrase/CForagePhrase: the server owns the timers and the rolls; there is
 * no fishing protocol node, so build() dispatches the clicked stanza root (Cast, Strike, Reel,
 * Give, Chum) to the session that is already running.
 *
 * FI-56 action stanzas: the root family picks the action, the mandatory effect brick carries the
 * graded FI_* values and the credit brick its FOCUS/STA cost. FI-73 tension drill: Reel raises
 * the line tension, Give releases it, the fish tires inside the green band and darts between
 * shore and sea; a tired fish lands at the land tension, the line snaps above the snap tension
 * and a long slack loses the fish. The old BFIX-less shapes (root-only BFIA legacy, and the
 * FI-56 Run/Rest drill with FishingDrillStanzas off) keep their alternating pull path.
 */
class CFishingPhrase : public CForagePhrase
{
public:
	/// Constructor
	CFishingPhrase();

	/// \name Override methods from CSPhrase
	//@{
	virtual bool build(const TDataSetRow &actorRowId, const std::vector<const CStaticBrick *> &bricks, bool buildToExecute = true) NL_OVERRIDE;
	virtual bool evaluate() NL_OVERRIDE;
	virtual bool validate() NL_OVERRIDE;
	virtual bool update() NL_OVERRIDE;
	virtual void execute() NL_OVERRIDE;
	virtual bool launch() NL_OVERRIDE;
	virtual void apply() NL_OVERRIDE;
	virtual void end() NL_OVERRIDE;
	virtual void stop() NL_OVERRIDE;
	virtual void setPrimaryTarget(const TDataSetRow &) NL_OVERRIDE { }
	//@}

	/// Handle a fishing action that arrived on the server tick 'now' (strike, give line, reel in,
	/// cancel cast). Returns the session event; the caller ignores it if Type is EventNone.
	FISHING::SEvent onPlayerAction(FISHING::EAction action, const FISHING::SActionParams &params, NLMISC::TGameCycle now);

	/// True while the session is waiting for the bite, for the strike or in the drill.
	bool isFishing() const { return _Session.isActive(); }

	/// Current state of the session (for messages and tests).
	const FISHING::CFishingSession &session() const { return _Session; }

	/// FI-58: cast method selected by the BFIA root index and its resolved profile.
	FISHING::EMethod method() const { return _Method; }
	const FISHING::SMethodProfile &methodProfile() const { return _MethodProfile; }

private:
	/// Reset the character action/behaviour and abort the session if it is still active.
	void cleanup();

	/// Shared precondition of a running session: the caster is alive, out of the water, not in
	/// melee, next to the spot and holding an acceptable rod. 'announce' sends the refusal.
	bool sessionPreconditionsHold(CCharacter *player, CFishingSpot *spot, bool announce) const;

	/// FI-56 focus drain while Waiting: removes the focus accumulated since cast start up to
	/// 'now' (capped at the cast budget). Returns true once the player's focus reaches 0.
	bool drainCastFocus(CCharacter *player, NLMISC::TGameCycle now);

	/// Wear the rod for one accepted drill action (only Reel in the action-stanza drill, any legacy
	/// pull for the root-only phrase). Announces the transition into Worned once.
	void wearFightRod(CCharacter *player);

	/// FI-57: effective chum power of the left-hand item for this phrase: item quality +
	/// 25 * (grade - 1), clamped 1..250 and capped at FishingChumMax.
	uint16 chumPowerForItem(const CGameItemPtr &item) const;

	/// FI-57: run a chum click: apply the spot buff, consume one chum unit and the FOCUS credit,
	/// play the brief forage search pose (FI-83) and send FISHING_CHUMMED (FISHING_CHUM_ACTIVE on a race).
	void executeChum(CCharacter *player);

	/// The fishing phrase the actor is running right now, NULL when there is none.
	/// Used by build() to turn a re-click into the strike of the running session.
	static CFishingPhrase *runningSession(const TDataSetRow &actorRowId);

	/// Reset the phrase fields to their build defaults before parsing the clicked stanza.
	void resetBuildState();
	/// Map the root brick family/method to _Action/_Method and detect the legacy root-only phrase.
	bool resolveRootAction(const CStaticBrick &root, bool singleBrick);
	/// Sum Sabrina/FOCUS/STA credits and collect the graded FI_* effect params; false on bad balance.
	bool collectBricks(const std::vector<const CStaticBrick *> &bricks);
	/// Dispatch a clicked stanza to the running fishing session; true when it claimed the build.
	bool dispatchRunningAction();
	/// Resolve the idle cast/chum target spot and regional skill branch.
	void resolveIdleTarget();

	/// Warn when the clicked stanza is not the expected answer for the current session phase.
	void announceWrongStanza(FISHING::EAction action, FISHING::EPhase phase, bool actionStanzas) const;
	/// Charge the clicked stanza's STA credit for an accepted action.
	void chargeStamina(CCharacter *player, sint32 staminaCost);
	/// Send the mid-fight reel stroke (EXTRACTING_END now, EXTRACTING level 0 on its own tick) for
	/// an accepted pull; see FI-76 and sendPendingReelStroke().
	void sendReelStroke();
	/// FI-76: write the EXTRACTING half of a pending reel stroke once its tick has arrived.
	void sendPendingReelStroke(NLMISC::TGameCycle now);

	/// FI-71: rearm the action bar on the first drill event: the fight gets its own bar from the
	/// expected fight duration (FISHING::fightBarEstimateTicks, or the tension estimate in the
	/// FI-73 tension drill) instead of the cast wait bar.
	void rearmFightBar(CCharacter *player);

	/// FI-113: rearm the action bar at the bite so its remaining length is exactly the strike
	/// window (CFishingSession::strikeDeadlineCycle): the fixed-length cast bar gives no cue that
	/// the window is closing.
	void rearmBiteBar(CCharacter *player);

	/// FI-73: STA cost of the clicked stanza: the BFCA STA credit plus the STA_WEIGHT_FACTOR term
	/// (factor * rod weight + const). A stanza carrying neither pays nothing.
	sint32 effectiveStaminaCost(const FISHING::SActionParams &params, const CGameItemPtr &rod) const;

	/// FI-73/FI-80: FX impulses (msg.xml FISHING:CAST / FISHING:STRIKE / FISHING:DRILL /
	/// FISHING:LANDED), owner-only and only sent while FishingFightFx is on. The STRIKE impulse
	/// carries the spot position in millimetres and the outcome (0 hooked, 1 spooked). The DRILL
	/// snapshot carries tension, tiredness, green band edges (x10), state flags and the fish
	/// title class about every FishingDrillImpulseTicks.
	void sendCastFx(CCharacter *player);
	void sendStrikeFx(CCharacter *player, const CFishingSpot *spot, uint8 outcome);
	void sendDrillImpulse(CCharacter *player, bool finalSnapshot, bool fightEndedWithoutCatch = false);
	void sendLandedFx(CCharacter *player, const NLMISC::CSheetId &fishSheet, sint32 quality);

	/// FI-73: fish title class 0..8 for the FX impulses: size class (from the fish sheet weight)
	/// times 3 plus behaviour class (from the species fight tier).
	uint8 titleClassForCatch(const NLMISC::CSheetId &fishSheet) const;

	/// FI-56: refund a share of the drained cast focus on a landed catch, capped at max focus.
	void refundCastFocus(CCharacter *player);
	/// FI-120: build the landed-quality roll inputs once from the cast state and rod.
	FISHING::SCatchQualityInputs catchQualityInputs(const CGameItemPtr &rod) const;
	/// Roll the loot entries of a landed catch into the player's bag; returns the granted fish
	/// (sheet, quality), sets bestQuality and bagFull; empty means nothing landed.
	std::vector<std::pair<NLMISC::CSheetId, sint32>> grantCatch(CCharacter *player, const CInventoryBase *bag, const CStaticLootSet &lootSet, const FISHING::SCatchQualityInputs &qualityInputs, sint32 &bestQuality, bool &bagFull);

	/// Chance that a fish takes the bait on this cast: CVar base plus skill and spot richness
	/// bonuses, multiplied by the stage-4 condition factors, clamped to 0..1.
	float biteChance(const CFishingSpot &spot, const CCharacter *player) const;

	/// Combined bite chance multiplier of the current world state (season, time of day, weather)
	/// and the bait in the left hand. All four CVar lists default to empty, so this is 1.0 and
	/// the stage-1 chance stays untouched until a shard tunes the lists.
	float biteConditionFactor(const CCharacter &player) const;

	/// A landed catch: claim the spot stock, roll the loot set, put the fish in the bag, report
	/// the XP and wear the rod. Refused without a catch when the stock is empty, the rod is gone
	/// or the bag has no room for the exact catch quality.
	void landCatch(CCharacter *player, CFishingSpot *spot);

	/// Map one session event to its chat message, loot grant or fight message (shared by update()
	/// and onPlayerAction()).
	void onSessionEvent(const FISHING::SEvent &event, CCharacter *player, CFishingSpot *spot);

	/// FI-104/FI-124: small skill report for a cast that did not land a fish (no-bite, spook,
	/// lost fight, timeout); target quality 0, no loot, stock, wear or focus refund.
	void reportMissedCast(CCharacter *player, float factor);

	/// Roll the spot loot table down to a usable loot set. Returns NULL when the table or the set
	/// is broken data; 'outSetId' is the rolled set id (CSheetId::Unknown for a ghost entry).
	static const CStaticLootSet *rollSpotLootSet(const CFishingSpot *spot, NLMISC::CSheetId &outSetId);

	/// Target fishing spot (resolved in build() from the player's target).
	TDataSetRow _SpotRowId;

	/// Pure server-side session state.
	FISHING::CFishingSession _Session;

	/// Loot set rolled at cast time for every cast (FI-56): the fish that fights is the fish that is
	/// granted, and the action-stanza band applies to it. CSheetId::Unknown when the table has no
	/// usable set (reported at landing like a missed bite).
	NLMISC::CSheetId _LootSetId;

	/// FI-56 action stanza parsed from the bricks: root action, effect params, legacy flag.
	FISHING::EAction _Action;
	FISHING::SActionParams _ActionParams;
	/// True for a root-only BFIA phrase (old abfia01): keeps the upfront focus cost and re-click path.
	bool _Legacy;
	/// FI-58: cast method from BFIA IndexInFamily (1 Float, 2 Bottom, 3 Lure) and its cached profile.
	FISHING::EMethod _Method;
	FISHING::SMethodProfile _MethodProfile;
	/// Cast quality band from BFIAQ FI_QUALITY (1..50, 51..100, ... 201..250).
	bool _HasBand;
	sint32 _BandMin;
	sint32 _BandMax;
	/// Upstream FOCUS drain while Waiting (budget = BFIAC FOCUS credit; legacy casts pay upfront).
	NLMISC::TGameCycle _FocusDrainStartCycle;
	sint32 _FocusDrained;
	sint32 _FocusDrainTarget;

	/// XP factor used for the grant: the species fight profile when the drill armed, else the CVar.
	float _XpFactorForCatch;

	/// FI-71: the session config cached at cast time; rearmFightBar() reads its fight timers.
	FISHING::SConfig _FightConfig;

	/// FI-73: species fish sheet rolled at cast time (CSheetId::Unknown when no drill armed); the
	/// title class of the DRILL and LANDED impulses derives from it.
	NLMISC::CSheetId _FightFishSheet;

	/// FI-123: title size source of that species in grams (the FishingFightProfiles weightGrams
	/// field); 0 when the species entry carries none, so the sheet weight is used instead.
	uint32 _FightWeightGrams;

	/// FI-73: BFCA STA_WEIGHT_FACTOR summed over the clicked stanza (factor * rod weight + const).
	float _StaWeightFactor;
	uint32 _StaWeightConst;

	/// FI-73: tick of the last FISHING:DRILL impulse; 0 when none was sent for this fight.
	NLMISC::TGameCycle _LastDrillImpulseCycle;

	/// FI-57: spot chum power captured at cast time; the bite and quality bonus of this cast stay
	/// fixed even if the spot buff expires mid-fight. 0 when the spot had no active chum.
	uint16 _ChumPowerAtCast;

	/// FI-63: quality of the bait item captured at cast time; the catch quality bias of this
	/// cast stays fixed even if the player swaps the bait mid-fight. 0 when the left hand is empty.
	uint16 _BaitQualityAtCast;

	/// FI-57: True once a chum click executed; keeps the session-less phrase alive for its brief action.
	bool _ChumExecuted;

	/// FI-64: True while this phrase's cast session is counted on _SpotRowId in the spot
	/// manager, so the active spot rotation never rotates that spot out mid-cast.
	bool _SpotSessionRegistered;

	/// True once the drill has started: a session that expires in the fight reads as a lost fish.
	bool _DrillStarted;

	/// FI-76: tick on which the EXTRACTING half of the last reel stroke goes out, 0 when none is
	/// pending. Non-zero means the EXTRACTING_END half has already been sent this tick.
	NLMISC::TGameCycle _PendingReelStrokeCycle;

	/// Skill used and its clamped value (0..250).
	SKILLS::ESkills _UsedSkill;
	uint8 _SkillValue;

	/// Delta level of the action (kept for later stages and progression reports).
	sint32 _DeltaLvlAction;
};

#endif // NL_FISHING_PHRASE_H

/* End of fishing_phrase.h */
