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

#include "forage_phrase.h"
#include "game_share/fishing.h"

/**
 * Fishing phrase (stage 1: cast, wait, bite, strike).
 * Built like CFgExtractionPhrase/CForagePhrase: the server owns the timers and the rolls, the
 * client only sends the strike action. The phrase runs in the phrase manager tick.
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

	/// Handle a client action (strike in stage 1) that arrived on the server tick 'now'.
	/// Returns the session event; the caller (client_messages) ignores it if Type is EventNone.
	FISHING::SEvent onPlayerAction(FISHING::EAction action, NLMISC::TGameCycle now);

	/// True while the session is waiting for the bite or for the strike.
	bool isFishing() const { return _Session.isActive(); }

	/// Current state of the session (for messages and tests).
	const FISHING::CFishingSession &session() const { return _Session; }

private:
	/// Reset the character action/behaviour and abort the session if it is still active.
	void cleanup();

	/// Target fishing spot (resolved in build() from the player's target).
	TDataSetRow _SpotRowId;

	/// Pure server-side session state.
	FISHING::CFishingSession _Session;

	/// Skill used and its clamped value (0..250).
	SKILLS::ESkills _UsedSkill;
	uint8 _SkillValue;

	/// Delta level of the action (kept for later stages and progression reports).
	sint32 _DeltaLvlAction;
};

#endif // NL_FISHING_PHRASE_H

/* End of fishing_phrase.h */
