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

#include "stdpch.h"
#include "fishing_phrase.h"
#include "s_phrase_factory.h"
#include "fishing_spot.h"
#include "egs_globals.h"
#include "egs_sheets/egs_sheets.h"
#include "egs_variables.h"
#include "phrase_manager/phrase_utilities_functions.h"
#include "player_manager/character.h"
#include "entity_manager/entity_manager.h"
#include "entity_manager/entity_base.h"
#include "phrase_manager/phrase_manager.h"
#include "player_manager/player_manager.h"
#include "game_share/tick_event_handler.h"
#include "game_share/mode_and_behaviour.h"
#include "game_share/item_family.h"
#include "game_share/scores.h"
#include "static_action_types.h"
#include "game_share/client_action_type.h"

#include "nel/misc/variable.h"
#include "nel/misc/random.h"

#include <algorithm>
#include <sstream>
#include <string>

DEFAULT_SPHRASE_FACTORY(CFishingPhrase, BRICK_TYPE::FISHING);

using namespace NLMISC;
using namespace std;

/*
 * Stage 1 tuning variables. Times are in seconds on the 100 ms game tick.
 */
CVariable<float> FishingBiteMinDelay("egs", "FishingBiteMinDelay", "Fishing: minimum delay before a bite (seconds)", 3.0f, 0, true);
CVariable<float> FishingBiteMaxDelay("egs", "FishingBiteMaxDelay", "Fishing: maximum delay before a bite (seconds)", 8.0f, 0, true);
CVariable<float> FishingStrikeWindow("egs", "FishingStrikeWindow", "Fishing: strike window after the bite (seconds)", 1.5f, 0, true);
CVariable<float> FishingStrikeSlack("egs", "FishingStrikeSlack", "Fishing: extra time accepted for network latency (seconds)", 0.3f, 0, true);
CVariable<float> FishingMaxDuration("egs", "FishingMaxDuration", "Fishing: hard upper limit of one fishing action (seconds)", 30.0f, 0, true);
CVariable<sint32> FishingFocusCost("egs", "FishingFocusCost", "Fishing: focus cost of one cast", 10, 0, true);
CVariable<float> FishingRange("egs", "FishingRange", "Fishing: extra interaction range around a spot (metres)", 3.0f, 0, true);
CVariable<string> FishingRodSheets("egs", "FishingRodSheets", "Fishing: optional comma separated extra rod item sheets (in addition to HARVEST_TOOL)", string(), 0, true);
CVariable<string> FishingBaitSheets("egs", "FishingBaitSheets", "Fishing: optional comma separated extra bait item sheets (in addition to RAW_MATERIAL)", string(), 0, true);

namespace {
TGameCycle ticksFromSeconds(float seconds)
{
	if (seconds <= 0.0f)
		return 0;
	return (TGameCycle)(seconds * 10.0f + 0.5f);
}

bool sheetInList(const string &list, const CSheetId &sheet)
{
	if (list.empty())
		return false;
	istringstream iss(list);
	string token;
	while (std::getline(iss, token, ','))
	{
		const string::size_type first = token.find_first_not_of(" \t");
		const string::size_type last = token.find_last_not_of(" \t");
		if (first == string::npos)
			continue;
		const string name = token.substr(first, last - first + 1);
		if (CSheetId(name) == sheet)
			return true;
	}
	return false;
}

bool isAcceptableRod(const CGameItemPtr &item)
{
	if (item == 0)
		return false;
	const CSheetId sheet = item->getSheetId();
	if (sheetInList(FishingRodSheets.get(), sheet))
		return true;
	const CStaticItem *staticItem = CSheets::getForm(sheet);
	return staticItem && staticItem->Family == ITEMFAMILY::HARVEST_TOOL;
}

bool isAcceptableBait(const CGameItemPtr &item)
{
	if (item == 0 || item->getStackSize() == 0)
		return false;
	const CSheetId sheet = item->getSheetId();
	if (sheetInList(FishingBaitSheets.get(), sheet))
		return true;
	const CStaticItem *staticItem = CSheets::getForm(sheet);
	return staticItem && staticItem->Family == ITEMFAMILY::RAW_MATERIAL;
}

FISHING::SConfig buildSessionConfig()
{
	FISHING::SConfig config;
	config.StrikeWindow = ticksFromSeconds(FishingStrikeWindow.get());
	config.StrikeSlack = ticksFromSeconds(FishingStrikeSlack.get());
	config.MaxDuration = ticksFromSeconds(FishingMaxDuration.get());
	return config;
}
}

/*
 * Constructor
 */
CFishingPhrase::CFishingPhrase()
    : _SpotRowId(TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW))
    , _UsedSkill(SKILLS::SFI)
    , _SkillValue(0)
    , _DeltaLvlAction(0)
{
	_PhraseType = BRICK_TYPE::FISHING;
	_IsStatic = true;
	_ForageTime = 0;
	_FocusCost = FishingFocusCost.get();
}

/*
 * Build the phrase from the bricks and the player's current target.
 * V1 adds no new brick parameters; the focus parameter is accepted like in forage bricks.
 */
bool CFishingPhrase::build(const TDataSetRow &actorRowId, const std::vector<const CStaticBrick *> &bricks, bool buildToExecute)
{
	H_AUTO(CFishingPhrase_build);

	_ActorRowId = actorRowId;
	_PhraseType = BRICK_TYPE::FISHING;
	_IsStatic = true;
	_FocusCost = FishingFocusCost.get();
	_SpotRowId = TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW);
	_UsedSkill = SKILLS::SFI;
	_SkillValue = 0;
	_DeltaLvlAction = 0;

	if (!validateSabrinaGrammar(bricks, _ActorRowId))
		return false;

	sint32 sabrinaCredit = 0, sabrinaCost = 0;
	for (vector<const CStaticBrick *>::const_iterator ib = bricks.begin(); ib != bricks.end(); ++ib)
	{
		const CStaticBrick &brick = *(*ib);
		if (brick.SabrinaValue > 0)
			sabrinaCost += brick.SabrinaValue;
		else
			sabrinaCredit -= brick.SabrinaValue;

		for (vector<TBrickParam::IIdPtr>::const_iterator ip = brick.Params.begin(); ip != brick.Params.end(); ++ip)
		{
			const TBrickParam::IId *param = *ip;
			if (param->id() == TBrickParam::FOCUS)
				_FocusCost += ((CSBrickParamFocus *)param)->Focus;
		}
	}

	if (buildToExecute)
	{
		CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
		if (player)
		{
			const sint32 skillValue = player->getSkillValue(_UsedSkill);
			_SkillValue = (uint8)std::min(std::max(skillValue, (sint32)0), (sint32)250);
			_DeltaLvlAction = 0;
			_SpotRowId = player->getTargetDataSetRow();
			// A missing spot is reported in validate(); build must still succeed for the
			// client to get the system message instead of a silent rejection.
		}
	}

	if (_FocusCost < 0)
		_FocusCost = 0;
	return testSabrinaBalance(sabrinaCredit, sabrinaCost);
}

/*
 * Evaluate phrase
 */
bool CFishingPhrase::evaluate()
{
	return true;
}

/*
 * Validate the fishing action (same order as CFgExtractionPhrase::validate()).
 */
bool CFishingPhrase::validate()
{
	H_AUTO(CFishingPhrase_validate);

	if (!FishingEnabled)
		return false;

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (!player)
	{
		egs_feinfo("Fishing: player E%u left game during fishing action", _ActorRowId.getIndex());
		return false;
	}

	if (!player->canEntityUseAction())
		return false;

	// Cannot fish while engaged in melee.
	if (!CPhraseManager::getInstance().getEntityEngagedMeleeBy(_ActorRowId).isNull())
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "CANT_FORAGE_ENGAGED_IN_MELEE");
		return false;
	}

	// Must stand at the water, not swim in it.
	if (player->isInWater())
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_IN_WATER");
		return false;
	}

	if (player->getMode() == MBEHAV::DEATH)
		return false;
	const sint32 hp = player->getScores()._PhysicalScores[SCORES::hit_points].Current;
	if (hp <= 0)
		return false;

	// Rod in the right hand, not worn out.
	CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	if (!isAcceptableRod(rod))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_ROD");
		return false;
	}
	if (rod->getItemWornState() == ITEM_WORN_STATE::Worned)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_ROD_WORNED");
		return false;
	}

	// Bait in the left hand.
	CGameItemPtr bait = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	if (!isAcceptableBait(bait))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_BAIT");
		return false;
	}

	// Focus.
	const sint32 focus = player->getScores()._PhysicalScores[SCORES::focus].Current;
	if (focus < _FocusCost)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "PHRASE_NOT_ENOUGH_FOCUS");
		return false;
	}

	// Fishing spot target.
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (!spot)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return false;
	}
	if (player->getTargetDataSetRow() != _SpotRowId)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return false;
	}
	if (spot->stock() == 0)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOT_EMPTY");
		return false;
	}

	const CEntityState &state = player->getState();
	const CVector2f playerPos((float)state.X / 1000.0f, (float)state.Y / 1000.0f);
	if (!spot->isInRange(playerPos, FishingRange.get()))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_TOO_FAR");
		return false;
	}

	return true;
}

/*
 * Execute the phrase: consume bait and focus, start the session and the action timers.
 */
void CFishingPhrase::execute()
{
	H_AUTO(CFishingPhrase_execute);

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (!player)
		return;

	const TGameCycle time = CTickEventHandler::getGameCycle();

	// Consume one bait from the left hand.
	CGameItemPtr bait = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	if (bait != 0)
	{
		if (bait->getStackSize() > 1)
			bait->setStackSize(bait->getStackSize() - 1);
		else
			bait.deleteItem();
	}

	// Spend focus like a forage action.
	SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
	if (focus.Current != 0)
	{
		focus.Current = focus.Current - _FocusCost;
		if (focus.Current < 0)
			focus.Current = 0;
	}

	// Roll the bite delay on the server and start the pure session.
	TGameCycle minBite = ticksFromSeconds(FishingBiteMinDelay.get());
	TGameCycle maxBite = ticksFromSeconds(FishingBiteMaxDelay.get());
	if (maxBite < minBite)
		std::swap(minBite, maxBite);
	const TGameCycle biteDelay = minBite + ((maxBite > minBite) ? (TGameCycle)RandomGenerator.rand((uint32)(maxBite - minBite)) : 0);
	const FISHING::SConfig config = buildSessionConfig();
	_Session.begin(config, time, biteDelay);

	// Keep the phrase alive until the session finishes; update() ends it earlier.
	_ExecutionEndDate = time + std::max(config.MaxDuration, biteDelay + config.StrikeWindow + config.StrikeSlack + 1) + 10;

	player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, _ExecutionEndDate);
	player->staticActionInProgress(true, STATIC_ACT_TYPES::Forage);

	// Reuse the existing extracting behaviour and level encoding until an own fishing animation exists.
	MBEHAV::CBehaviour behav(MBEHAV::EXTRACTING);
	behav.ForageExtraction.Level = (uint8)(std::min((sint32)(_SkillValue * 15 / 250), (sint32)14) + 1);
	PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, behav);
}

/*
 * Tick update from the phrase manager. Checks abort conditions and advances the session timers.
 */
bool CFishingPhrase::update()
{
	H_AUTO(CFishingPhrase_update);

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (!player)
	{
		_Session.abort();
		return false;
	}

	if (!_Session.isActive())
		return false;

	const TGameCycle now = CTickEventHandler::getGameCycle();

	// Abort on movement away from the spot, swimming, death, melee engage or a lost spot.
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (!spot)
	{
		_Session.abort();
		return false;
	}
	const CEntityState &state = player->getState();
	const CVector2f playerPos((float)state.X / 1000.0f, (float)state.Y / 1000.0f);
	if (player->getMode() == MBEHAV::DEATH || player->isInWater() || !CPhraseManager::getInstance().getEntityEngagedMeleeBy(_ActorRowId).isNull() || !spot->isInRange(playerPos, FishingRange.get() + 1.0f))
	{
		_Session.abort();
		return false;
	}

	const FISHING::SEvent event = _Session.update(now);
	if (event.Type == FISHING::EventBiteStarted)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BITE");
	}
	else if (event.Type == FISHING::EventOutcome)
	{
		if (event.Outcome == FISHING::OutcomeSpooked)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOOKED");
		else if (event.Outcome == FISHING::OutcomeExpired)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_REELED_IN");
		return false;
	}

	return _Session.isActive();
}

/*
 * A client action (strike) arrived on the server tick 'now'. The timer check is done by the
 * pure session; stage 1 only handles ActionStrike, later stages add Hold/Give/Reel.
 */
FISHING::SEvent CFishingPhrase::onPlayerAction(FISHING::EAction action, NLMISC::TGameCycle now)
{
	H_AUTO(CFishingPhrase_onPlayerAction);

	if (action != FISHING::ActionStrike || !_Session.isActive())
		return FISHING::SEvent();

	const FISHING::SEvent event = _Session.onAction(action, now);
	if (event.Outcome == FISHING::OutcomeLanded)
	{
		// Stage 2 of the slices wires the loot roll, inventory, XP and wear here.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CAUGHT");
	}
	else if (event.Outcome == FISHING::OutcomeSpooked)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOOKED");
	}
	return event;
}

/*
 * Launch/apply are not used while the session is active (execute starts the action).
 */
bool CFishingPhrase::launch()
{
	_ApplyDate = 0;
	return true;
}

void CFishingPhrase::apply()
{
}

/*
 * Called at the end of the latency time (guard) or when the phrase is stopped.
 */
void CFishingPhrase::end()
{
	H_AUTO(CFishingPhrase_end);
	cleanup();
}

void CFishingPhrase::stop()
{
	H_AUTO(CFishingPhrase_stop);
	cleanup();
}

void CFishingPhrase::cleanup()
{
	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (player)
	{
		player->clearCurrentAction();
		player->staticActionInProgress(false);

		// Same behaviour shutdown as forage extraction.
		const MBEHAV::EBehaviour behav = player->getBehaviour().Behaviour;
		if (_ExecutionEndDate != 0 || behav == MBEHAV::EXTRACTING)
			PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, MBEHAV::EXTRACTING_END);
	}

	if (_Session.isActive())
		_Session.abort();
}

/* End of fishing_phrase.cpp */
