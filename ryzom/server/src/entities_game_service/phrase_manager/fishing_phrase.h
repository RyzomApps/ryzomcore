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

namespace FISHING
{
	/// True when the item counts as a fishing rod (CVar list or HARVEST_TOOL family).
	bool isAcceptableRod(const CGameItemPtr &item);
    /// True when the item counts as fishing bait (CVar sheet list, or RAW_MATERIAL whose mp family
    /// is on the FishingBaitFamilies allowlist, stack > 0).
    bool isAcceptableBait(const CGameItemPtr &item);
}

class CFishingSpot;
class CStaticLootSet;

/**
 * Fishing phrase (stage 1: cast, wait, bite, strike, catch; stage 2: the drill after a landed
 * strike, Mapping.md section 4).
 * Built like CFgExtractionPhrase/CForagePhrase: the server owns the timers and the rolls, the
 * client only sends the strike action. The phrase runs in the phrase manager tick.
 *
 * The strike arrives as a re-click of the same stanza on the same spot: there is no fishing
 * protocol node, so build() intercepts the second cast and turns it into the strike action of the
 * session that is already running (see Mapping.md, section 3). The drill uses the same re-click:
 * every pull answer is one more cast of the stanza consumed by build().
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

	/// Handle a client action (strike in stage 1, strike re-clicks as drill pulls in stage 2) that
	/// arrived on the server tick 'now'.
	/// Returns the session event; the caller (client_messages) ignores it if Type is EventNone.
	FISHING::SEvent onPlayerAction(FISHING::EAction action, NLMISC::TGameCycle now);

	/// True while the session is waiting for the bite, for the strike or in the drill.
	bool isFishing() const { return _Session.isActive(); }

	/// Current state of the session (for messages and tests).
	const FISHING::CFishingSession &session() const { return _Session; }

private:
	/// Reset the character action/behaviour and abort the session if it is still active.
	void cleanup();

	/// The fishing phrase the actor is running right now, NULL when there is none.
	/// Used by build() to turn a re-click into the strike of the running session.
	static CFishingPhrase *runningSession(const TDataSetRow &actorRowId);

	/// Chance that a fish takes the bait on this cast: CVar base plus skill and spot richness
	/// bonuses, multiplied by the stage-4 condition factors, clamped to 0..1.
	float biteChance(const CFishingSpot &spot, const CCharacter *player) const;

	/// Combined bite chance multiplier of the current world state (season, time of day, weather)
	/// and the bait in the left hand. All four CVar lists default to empty, so this is 1.0 and
	/// the stage-1 chance stays untouched until a shard tunes the lists.
	float biteConditionFactor(const CCharacter &player) const;

	/// A landed catch: roll the spot loot table, put the fish in the bag, take the stock,
	/// report the XP and wear the rod. Does nothing when the bag has no free slot.
	void landCatch(CCharacter *player, CFishingSpot *spot);

	/// Map one session event to its chat message, loot grant or fight message (shared by update()
	/// and onPlayerAction()).
	void onSessionEvent(const FISHING::SEvent &event, CCharacter *player, CFishingSpot *spot);

	/// Roll the spot loot table down to a usable loot set. Returns NULL when the table or the set
	/// is broken data; 'outSetId' is the rolled set id (CSheetId::Unknown for a ghost entry).
	static const CStaticLootSet *rollSpotLootSet(const CFishingSpot *spot, NLMISC::CSheetId &outSetId);

	/// Target fishing spot (resolved in build() from the player's target).
	TDataSetRow _SpotRowId;

	/// Pure server-side session state.
	FISHING::CFishingSession _Session;

	/// Loot set rolled at cast time when the drill is armed: the fish that fights is the fish that
	/// is granted, so the loot roll rides the cast and not the landing (Mapping.md, section 4).
	/// CSheetId::Unknown when no drill fight was rolled (stage-1 path rolls at landing).
	NLMISC::CSheetId _FightLootSetId;

	/// XP factor used for the grant: the species fight profile when the drill armed, else the CVar.
	float _XpFactorForCatch;

	/// True once the drill has started: a session that expires in the fight reads as a lost fish.
	bool _DrillStarted;

	/// Skill used and its clamped value (0..250).
	SKILLS::ESkills _UsedSkill;
	uint8 _SkillValue;

	/// Delta level of the action (kept for later stages and progression reports).
	sint32 _DeltaLvlAction;
};

#endif // NL_FISHING_PHRASE_H

/* End of fishing_phrase.h */
