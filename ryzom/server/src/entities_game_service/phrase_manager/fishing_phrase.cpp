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
#include "player_manager/achievement_manager.h"
#include "entity_manager/entity_manager.h"
#include "entity_manager/entity_base.h"
#include "phrase_manager/phrase_manager.h"
#include "player_manager/player_manager.h"
#include "game_share/tick_event_handler.h"
#include "game_share/mode_and_behaviour.h"
#include "game_share/item_family.h"
#include "game_share/temp_inventory_mode.h"
#include "game_share/scores.h"
#include "game_share/generic_xml_msg_mngr.h"
#include "game_item_manager/item_worn_state.h"
#include "static_action_types.h"
#include "game_share/client_action_type.h"
#include "progression/progression_pve.h"
#include "progression/progression_pvp.h"

#include "nel/misc/variable.h"
#include "nel/misc/random.h"
#include "nel/net/unified_network.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <string>

DEFAULT_SPHRASE_FACTORY(CFishingPhrase, BRICK_TYPE::FISHING);

using namespace NLMISC;
using namespace std;

// the msg.xml name manager of the EGS (game_share/generic_xml_msg_mngr.cpp)
extern CGenericXmlMsgHeaderManager GenericMsgManager;

/*
 * Fishing tuning constants. Like the other skills the only server switch is the
 * system switch FishingEnabled (egs_variables.cpp); the gameplay values live here.
 */
// Owner 2026-12-25: the 8 s floor put every bite in the back half of the fixed cast bar, so bites
// looked clustered near the cast end. The floor now covers the whole bar wait.
const float BiteMinDelaySeconds = 2.0f;
const float BiteMaxDelaySeconds = 20.0f;
const float StrikeWindowSeconds = 2.5f; // FI-114 live tuning
const float StrikeSlackSeconds = 0.3f;
const float MaxDurationSeconds = 60.0f;
const float RangeMeters = 3.0f;
const float BiteChanceBase = 0.75f;
const float BiteChanceSkillBonus = 0.4f;
const float BiteChanceStockBonus = 0.1f;
const float QualitySkillRatio = 0.2f;
const float NoBiteXpFactor = 1.0f;
const float LostXpFactor = 1.0f;
const float FocusDrainSeconds = 40.0f;
const float FocusRefundRatio = 0.25f;
const string MethodProfiles = "float:1.0:1.0:1.0:0;bottom:1.25:1.3:0.85:15;lure:1.5:0.7:0.75:0";
const float ChumBiteBonus = 0.2f;
const float ChumQualityBonus = 25.0f;
const float ChumDurationSeconds = 300.0f;
const sint32 ChumMax = 250;
const float FightRestDelaySeconds = 1.0f;
const float FightRodWearPerPull = 0.1f;
// Per-species fight shape: sheet:pulls:windowSeconds:xpFactor:weightGrams entries separated by
// ';'. Every rolled species needs a valid entry; a missing or malformed list fails the cast
// without a bite.
CVariable<string> FishingFightProfiles("egs", "FishingFightProfiles",
    "Fishing: per-species fight profiles as 'sheet:pulls:windowSeconds:xpFactor:weightGrams' entries separated by ';'",
    string(), 0, true);
const float DrillTensionStart = 50.0f;
const float DrillDartSeconds = 2.0f;
// FI-139 (owner 2026-12-25): the fight is hard to win because the shore-side drift outpaces
// the Give-line recovery; the run rate matches the sulk rate (both 6/s).
const float DrillRunRate = 6.0f;
const float DrillSulkRate = 6.0f;
const float DrillTiredPerSecond = 4.0f;
const float DrillTiredEnough = 100.0f;
// FI-140 (owner 2026-12-25): wider start band; drillGreenHalfWidth grows it with tiredness.
const float DrillGreenStart = 22.0f;
const sint32 DrillSnapTension = 100;
const sint32 DrillSlackTension = 5;
const float DrillSlackGraceSeconds = 5.0f;
const float DrillActionSeconds = 1.5f;
const float DrillTimeLimitSeconds = 120.0f;
const sint32 DrillImpulseTicks = 5;

namespace {
// Refuse one graded brick value outside lo..hi instead of clamping bad sheet data.
bool brickValueInRange(const CStaticBrick &brick, const char *paramName, sint32 value, sint32 lo, sint32 hi)
{
	if (value >= lo && value <= hi)
		return true;
	nlwarning("<CFishingPhrase::build> brick %s %s %d out of range (%d..%d), refused",
	    brick.SheetId.toString().c_str(), paramName, value, lo, hi);
	return false;
}

bool brickFactorInRange(const CStaticBrick &brick, const char *paramName, float value, float lo, float hi)
{
	if (value >= lo && value <= hi)
		return true;
	nlwarning("<CFishingPhrase::build> brick %s %s %.3f out of range (%.2f..%.2f), refused",
	    brick.SheetId.toString().c_str(), paramName, (double)value, (double)lo, (double)hi);
	return false;
}

bool brickParamParsed(const CStaticBrick &brick, const TBrickParam::IId &param, const char *paramName)
{
	if (param.ParsedOk)
		return true;
	nlwarning("<CFishingPhrase::build> brick %s %s was not parsed",
	    brick.SheetId.toString().c_str(), paramName);
	return false;
}

// Forage extraction level encoding reused by fishing (cast and drill reel cycle): skill
// 0..250 maps to level 1..15; the client scales the extraction trail with it.
uint8 extractionLevel(sint32 skillValue)
{
	return (uint8)(std::min((sint32)(skillValue * 15 / 250), (sint32)14) + 1);
}

// Start a fishing FX impulse with its msg.xml name; logs and returns false when the name is missing.
bool pushFishingName(CBitMemStream &bms, const char *msgName, const char *context)
{
	if (GenericMsgManager.pushNameToStream(msgName, bms))
		return true;
	nlwarning("%s msg name %s not found", context, msgName);
	return false;
}

// Spot position of a fishing FX impulse (msg.xml CAST/BITE/STRIKE fields): millimetres.
void serialSpotMm(CBitMemStream &bms, const CFishingSpot *spot)
{
	sint32 x = FISHING::spotPositionMm(spot->pos().x);
	sint32 y = FISHING::spotPositionMm(spot->pos().y);
	bms.serial(x);
	bms.serial(y);
}

// FI-73: send a fully built fishing FX impulse stream (name already pushed, fields serialized
// with bit serial like msg.xml defines them). The IMPULSION_ID message routes by entity id, so
// only the casting client receives it (owner-only).
void sendFishingFx(const CCharacter *player, const CBitMemStream &bms)
{
	if (player == NULL)
		return;

	CEntityId id = player->getId();
	NLNET::CMessage msgout("IMPULSION_ID");
	msgout.serial(id);
	msgout.serialBufferWithSize((uint8 *)bms.buffer(), bms.length());
	NLNET::CUnifiedNetwork::getInstance()->send(NLNET::TServiceId(id.getDynamicId()), msgout);
}

// The bite impulse of msg.xml (FISHING:BITE): the spot position in millimetres, so that the client
// plays the ripple where the fish took the bait.
void sendBiteFx(const CCharacter *player, const CFishingSpot *spot)
{
	if (player == NULL || spot == NULL)
		return;

	CBitMemStream bms;
	if (!pushFishingName(bms, "FISHING:BITE", "<CFishingPhrase::onSessionEvent>"))
		return;
	serialSpotMm(bms, spot);
	sendFishingFx(player, bms);
}

// Player world position in metres from the mirror state (stored in millimetres).
CVector2f playerPosition(const CEntityState &state)
{
	return CVector2f((float)state.X / 1000.0f, (float)state.Y / 1000.0f);
}

FISHING::SConfig buildSessionConfig(const FISHING::SMethodProfile &profile)
{
	FISHING::SConfig config;
	// FI-58: the method window factor scales the bite strike window.
	config.StrikeWindow = FISHING::scaleByMethodFactor(FISHING::ticksFromSeconds(StrikeWindowSeconds), profile.WindowFactor);
	config.StrikeSlack = FISHING::ticksFromSeconds(StrikeSlackSeconds);
	config.MaxDuration = FISHING::ticksFromSeconds(MaxDurationSeconds);

	config.FightRestDelay = FISHING::ticksFromSeconds(FightRestDelaySeconds);
	config.FightWear = FightRodWearPerPull;

	// FI-73: tension drill values.
	config.DrillTensionStart = DrillTensionStart;
	config.DrillDartTicks = FISHING::ticksFromSeconds(DrillDartSeconds);
	config.DrillRunRate = DrillRunRate;
	config.DrillSulkRate = DrillSulkRate;
	config.DrillTiredRate = DrillTiredPerSecond;
	config.DrillTiredEnough = DrillTiredEnough;
	config.DrillGreenHalfWidth = DrillGreenStart;
	config.DrillSnapTension = DrillSnapTension;
	config.DrillSlackTension = DrillSlackTension;
	config.DrillSlackGrace = FISHING::ticksFromSeconds(DrillSlackGraceSeconds);
	// FI-90: one short stroke bar per accepted click and the hard drill deadline.
	config.DrillActionTicks = FISHING::ticksFromSeconds(DrillActionSeconds);
	config.DrillTimeLimitTicks = FISHING::ticksFromSeconds(DrillTimeLimitSeconds);
	return config;
}

// Species profile: fight window (title behaviour source), XP factor and, since FI-123, WeightGrams
// (the species title size source in grams, 0 when the entry carries none).
struct SFightProfile
{
	NLMISC::TGameCycle Window;
	float XpFactor;
	uint32 WeightGrams;
	sint32 Pulls;
};

// Per-species fight profile lookup in 'sheet:pulls:windowSeconds:xpFactor:weightGrams' entries
// separated by ';'. Every entry is parsed strictly (FISHING::parseFightProfileEntry); a malformed
// entry fails the whole list, and only a valid entry for 'sheet' fills 'out'. There is no
// default profile: an empty list or a missing species returns false.
bool fightProfileForSheet(const string &list, const CSheetId &sheet, SFightProfile &out)
{
	if (list.empty() || sheet == CSheetId::Unknown)
		return false;

	istringstream iss(list);
	string token;
	bool found = false;
	while (std::getline(iss, token, ';'))
	{
		if (token.find_first_not_of(" \t") == string::npos)
			continue; // a blank separator is not an entry

		FISHING::SFightProfileEntry parsed;
		if (!FISHING::parseFightProfileEntry(token, parsed))
		{
			nlwarning("<CFishingPhrase> FishingFightProfiles entry '%s' is malformed (want "
			          "sheet:pulls:window:xp:weightGrams)",
			    token.c_str());
			return false;
		}
		const CSheetId entrySheet(parsed.Sheet);
		if (entrySheet == CSheetId::Unknown)
		{
			nlwarning("<CFishingPhrase> FishingFightProfiles entry '%s' names an unknown item sheet",
			    token.c_str());
			return false;
		}
		if (entrySheet != sheet)
			continue;
		if (found)
		{
			nlwarning("<CFishingPhrase> FishingFightProfiles repeats sheet %s", parsed.Sheet.c_str());
			return false;
		}

		found = true;
		out.Window = parsed.Window;
		out.XpFactor = parsed.XpFactor;
		out.WeightGrams = parsed.WeightGrams; // FI-123: the title size source of this species
		out.Pulls = parsed.Pulls; // FI-128: pulls=0 lands directly on the accepted strike
	}
	return found;
}

// The first real item of a loot set names the species of the cast (by-catch entries come after it).
CSheetId firstFishSheet(const CStaticLootSet &lootSet)
{
	for (uint32 i = 0; i < (uint32)lootSet.ItemLoot.size(); ++i)
	{
		const string &item = lootSet.ItemLoot[i].Item;
		if (item.find(".sitem") != string::npos)
		{
			const CSheetId sheet(item);
			if (sheet != CSheetId::Unknown)
				return sheet;
		}
	}
	return CSheetId::Unknown;
}

// FI-80: outcome byte of msg.xml FISHING:STRIKE (client fishing_strike_fx.cpp).
const uint8 StrikeOutcomeHooked = 0;
const uint8 StrikeOutcomeSpooked = 1;

// FI-48: tag mask from the item sheet's brick params.
uint32 itemTagMask(const CStaticItem *staticItem)
{
	uint32 tags = 0;
	if (staticItem == 0)
		return tags;
	for (vector<TBrickParam::IIdPtr>::const_iterator ip = staticItem->Params.begin(); ip != staticItem->Params.end(); ++ip)
	{
		const TBrickParam::IId *param = *ip;
		if (param == 0)
			continue;
		if (param->id() == TBrickParam::FISHING_BAIT)
			tags |= FISHING::ItemTagBait;
		else if (param->id() == TBrickParam::FISHING_CHUM)
			tags |= FISHING::ItemTagChum;
	}
	return tags;
}

// Bait and chum share the raw-material rule: stack > 0, RAW_MATERIAL carrying the item tag on its sheet.
bool isAcceptableRawMaterial(const CGameItemPtr &item, FISHING::EItemTag requiredTag)
{
	if (item == 0 || item->getStackSize() == 0)
		return false;
	const CStaticItem *staticItem = CSheets::getForm(item->getSheetId());
	if (staticItem == 0 || staticItem->Family != ITEMFAMILY::RAW_MATERIAL || staticItem->Mp == 0)
		return false;
	return FISHING::hasItemTag(itemTagMask(staticItem), requiredTag);
}
}

namespace FISHING {
bool isAcceptableRod(const CGameItemPtr &item)
{
	if (item == 0)
		return false;
	const CSheetId sheet = item->getSheetId();
	const CStaticItem *staticItem = CSheets::getForm(sheet);
	return staticItem && staticItem->Family == ITEMFAMILY::HARVEST_TOOL && staticItem->Skill == SKILLS::SFI;
}

bool isAcceptableBait(const CGameItemPtr &item)
{
	// FI-48: a raw material is bait only when its item sheet carries the fishing_bait tag.
	return isAcceptableRawMaterial(item, ItemTagBait);
}

bool isAcceptableChum(const CGameItemPtr &item)
{
	// FI-57: chum is the raw-material rule with the fishing_chum tag; a bait-only tag is refused.
	return isAcceptableRawMaterial(item, ItemTagChum);
}
}

/*
 * Constructor
 */
CFishingPhrase::CFishingPhrase()
    : _SpotRowId(TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW))
    , _LootSetId(CSheetId::Unknown)
    , _Action(FISHING::ActionCast)
    , _ActionParams()
    , _Method(FISHING::MethodFloat)
    , _MethodProfile()
    , _HasBand(false)
    , _BandMin(1)
    , _BandMax(250)
    , _FocusDrainStartCycle(0)
    , _FocusDrained(0)
    , _FocusDrainTarget(0)
    , _XpFactorForCatch(0.0f)
    , _ChumPowerAtCast(0)
    , _DrillStarted(false)
    , _PendingReelStrokeCycle(0)
    , _UsedSkill(SKILLS::SFI)
    , _SkillValue(0)
    , _DeltaLvlAction(0)
{
	_PhraseType = BRICK_TYPE::FISHING;
	_IsStatic = true;
	_ForageTime = 0;
	_FocusCost = 0;
	_FightTitleWindow = 0;
}

/*
 * The fishing phrase the actor is running right now, NULL when there is none.
 * Only the current action of an entity is validated, executed and updated by the phrase manager,
 * so a live session can only be found there.
 */
CFishingPhrase *CFishingPhrase::runningSession(const TDataSetRow &actorRowId)
{
	const CEntityPhrases *entityPhrases = CPhraseManager::getInstance().getEntityPhrases(actorRowId);
	if (!entityPhrases)
		return NULL;

	const CSPhrasePtr &current = entityPhrases->getCurrentActionConst();
	if (current == NULL)
		return NULL;

	CFishingPhrase *phrase = dynamic_cast<CFishingPhrase *>(static_cast<CSPhrase *>(current));
	if (phrase == NULL || !phrase->isFishing())
		return NULL;
	return phrase;
}

/*
 * Reset the phrase fields to their build defaults before parsing the clicked stanza.
 */
void CFishingPhrase::resetBuildState()
{
	_PhraseType = BRICK_TYPE::FISHING;
	_IsStatic = true;
	_FocusCost = 0;
	_SpotRowId = TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW);
	_UsedSkill = SKILLS::SFI;
	_SkillValue = 0;
	_DeltaLvlAction = 0;
	_LootSetId = CSheetId::Unknown;
	_XpFactorForCatch = 0.0f;
	_DrillStarted = false;
	_PendingReelStrokeCycle = 0;
	_ChumPowerAtCast = 0;
	_Action = FISHING::ActionCast;
	_ActionParams = FISHING::SActionParams();
	_HasBand = false;
	_BandMin = 1;
	_BandMax = 250;
	_FocusDrainStartCycle = 0;
	_FocusDrained = 0;
	_FocusDrainTarget = 0;
	_Method = FISHING::MethodFloat;
	_MethodProfile = FISHING::SMethodProfile();
	// FI-73: drill impulse and STA weight-factor state belong to one clicked stanza / one fight.
	_FightWeightGrams = 0;
	_StaWeightFactor = 0.0f;
	_StaWeightConst = 0;
	_LastDrillImpulseCycle = 0;
	_FightTitleWindow = 0;
}

/*
 * Map the root brick family to the fishing action and its cast method. Returns false for a
 * root the fishing phrase does not own.
 */
bool CFishingPhrase::resolveRootAction(const CStaticBrick &root)
{
	if (root.Family == BRICK_FAMILIES::BFIA)
		_Action = FISHING::ActionCast;
	else if (root.Family == BRICK_FAMILIES::BFIS)
		_Action = FISHING::ActionStrike;
	else if (root.Family == BRICK_FAMILIES::BFIR)
		_Action = FISHING::ActionReel;
	else if (root.Family == BRICK_FAMILIES::BFIG)
		_Action = FISHING::ActionGive;
	else if (root.Family == BRICK_FAMILIES::BFIC)
		_Action = FISHING::ActionChum;
	else if (root.Family == BRICK_FAMILIES::BFIX)
	{
		// FI-73: one action root for the three drill actions: index 1 Strike, 2 Reel, 3 Give.
		if (root.IndexInFamily == 1)
			_Action = FISHING::ActionStrike;
		else if (root.IndexInFamily == 2)
			_Action = FISHING::ActionReel;
		else if (root.IndexInFamily == 3)
			_Action = FISHING::ActionGive;
		else
			return false;
	}
	else
		return false;

	// FI-58: the BFIA root index selects Float/Bottom/Lure; an invalid index or a method without
	// a valid profile refuses the build.
	if (root.Family == BRICK_FAMILIES::BFIA)
	{
		if (!FISHING::methodFromRootIndex(root.IndexInFamily, _Method))
			return false;
		if (!FISHING::lookupMethodProfile(MethodProfiles, _Method, _MethodProfile))
			return false;
	}
	return true;
}

/*
 * Sum the Sabrina balance and the FOCUS/STA credits of the clicked bricks and collect the graded
 * FI_* effect params into _ActionParams/_Band*. Returns false when the Sabrina balance is refused.
 */
bool CFishingPhrase::collectBricks(const std::vector<const CStaticBrick *> &bricks)
{
	sint32 sabrinaCredit = 0, sabrinaCost = 0;
	float sabrinaRelativeCredit = 1.0f, sabrinaRelativeCost = 1.0f;
	sint32 focusFromBricks = 0;
	for (vector<const CStaticBrick *>::const_iterator ib = bricks.begin(); ib != bricks.end(); ++ib)
	{
		const CStaticBrick &brick = *(*ib);
		if (brick.SabrinaValue > 0)
			sabrinaCost += brick.SabrinaValue;
		else
			sabrinaCredit -= brick.SabrinaValue;
		if (brick.SabrinaRelativeValue > 0.0f)
			sabrinaRelativeCost += brick.SabrinaRelativeValue;
		else
			sabrinaRelativeCredit -= brick.SabrinaRelativeValue;

		for (vector<TBrickParam::IIdPtr>::const_iterator ip = brick.Params.begin(); ip != brick.Params.end(); ++ip)
		{
			const TBrickParam::IId *param = *ip;
			switch (param->id())
			{
			case TBrickParam::FOCUS:
				if (!brickParamParsed(brick, *param, "FOCUS"))
					return false;
				focusFromBricks += (sint32)((CSBrickParamFocus *)param)->Focus;
				break;
			case TBrickParam::STA:
				if (!brickParamParsed(brick, *param, "STA"))
					return false;
				_ActionParams.StaminaCost += (sint32)((CSBrickParamSta *)param)->Sta;
				break;
			case TBrickParam::STA_WEIGHT_FACTOR: {
				// FI-73: BFCA standard credit: cost = factor * rod weight (mm) + const, applied
				// per accepted drill action in effectiveStaminaCost().
				const CSBrickParamStaWeightFactor *p = (const CSBrickParamStaWeightFactor *)param;
				if (!brickParamParsed(brick, *param, "STA_WEIGHT_FACTOR")
				    || !std::isfinite(p->StaFactor) || !(p->StaFactor >= 0.0f))
				{
					nlwarning("<CFishingPhrase::build> brick %s STA_WEIGHT_FACTOR %.3f is invalid, refused",
					    brick.SheetId.toString().c_str(), (double)p->StaFactor);
					return false;
				}
				_StaWeightFactor += p->StaFactor;
				_StaWeightConst += p->StaConst;
				break;
			}
			case TBrickParam::FI_QUALITY: {
				// FI-73 quality ladder: cast Q 10..250 in 10-step bands (10..20 .. 240..250).
				const CSBrickParamFishingQuality *p = (const CSBrickParamFishingQuality *)param;
				if (!brickParamParsed(brick, *param, "FI_QUALITY")
				    || !brickValueInRange(brick, "FI_QUALITY", p->Quality, 10, 250))
					return false;
				_HasBand = true;
				_BandMax = p->Quality;
				_BandMin = (sint32)FISHING::bandMinForQualityMax(_BandMax);
				break;
			}
			case TBrickParam::FI_STRIKE_WINDOW: {
				const CSBrickParamFishingStrikeWindow *p = (const CSBrickParamFishingStrikeWindow *)param;
				if (!brickParamParsed(brick, *param, "FI_STRIKE_WINDOW")
				    || !brickFactorInRange(brick, "FI_STRIKE_WINDOW", p->Factor, 0.65f, 1.5f))
					return false;
				_ActionParams.StrikeWindowFactor = p->Factor;
				break;
			}
			case TBrickParam::FI_STRIKE_QUALITY: {
				// FI-73: the strike bonus is 0..30 quality points on the ladder.
				const CSBrickParamFishingStrikeQuality *p = (const CSBrickParamFishingStrikeQuality *)param;
				if (!brickParamParsed(brick, *param, "FI_STRIKE_QUALITY")
				    || !brickValueInRange(brick, "FI_STRIKE_QUALITY", p->Quality, 0, 30))
					return false;
				_ActionParams.StrikeQuality = p->Quality;
				break;
			}
			case TBrickParam::FI_REEL: {
				// FI-73: reel stroke tension step 1..25 (10-step drill ladder).
				const CSBrickParamFishingReel *p = (const CSBrickParamFishingReel *)param;
				if (!brickParamParsed(brick, *param, "FI_REEL")
				    || !brickValueInRange(brick, "FI_REEL", p->Progress, 1, 25))
					return false;
				_ActionParams.ReelProgress = p->Progress;
				break;
			}
			case TBrickParam::FI_GIVE: {
				const CSBrickParamFishingGive *p = (const CSBrickParamFishingGive *)param;
				if (!brickParamParsed(brick, *param, "FI_GIVE")
				    || !brickValueInRange(brick, "FI_GIVE", p->Progress, 1, 25))
					return false;
				_ActionParams.GiveProgress = p->Progress;
				break;
			}
			case TBrickParam::FI_CHUM: {
				// FI-73: chum grade 1..25 adds 10 quality points per step above 1.
				const CSBrickParamFishingChum *p = (const CSBrickParamFishingChum *)param;
				if (!brickParamParsed(brick, *param, "FI_CHUM")
				    || !brickValueInRange(brick, "FI_CHUM", p->Grade, 1, 25))
					return false;
				_ActionParams.ChumGrade = p->Grade;
				break;
			}
			default:
				break;
			}
		}
	}

	// FI-110: FOCUS credits are paid only by Cast and Chum; Strike/Reel/Give dispatch through
	// the clicked phrase and discard _FocusCost. Warn once per brick sheet, not once per click.
	if (_Action == FISHING::ActionCast || _Action == FISHING::ActionChum)
	{
		if (focusFromBricks <= 0)
		{
			nlwarning("<CFishingPhrase::collectBricks> stanza %s carries no FOCUS credit", bricks.front()->SheetId.toString().c_str());
			return false;
		}
		_FocusCost = focusFromBricks;
	}
	else
	{
		if (focusFromBricks > 0)
		{
			const CSheetId firstSheet = bricks.front()->SheetId;
			static std::set<CSheetId> warnedSheets;
			if (warnedSheets.insert(firstSheet).second)
				nlwarning("<CFishingPhrase::collectBricks> stanza %s carries FOCUS %d on a non-cast action; FOCUS is paid only by Cast and Chum and is ignored here",
				    firstSheet.toString().c_str(), focusFromBricks);
		}
		_FocusCost = 0;
	}

	return testSabrinaBalance((sint32)(sabrinaCredit * sabrinaRelativeCredit), (sint32)(sabrinaCost * sabrinaRelativeCost));
}

/*
 * Dispatch a clicked stanza to the running fishing session. Returns true when the running
 * session claimed the build (including the refused Cast/Chum during a session), so build() stops.
 */
bool CFishingPhrase::dispatchRunningAction()
{
	CFishingPhrase *running = runningSession(_ActorRowId);
	if (running == NULL)
		return false;
	// Running session: dispatch the clicked stanza; a cast or chum during a session is refused.
	if (_Action == FISHING::ActionCast || _Action == FISHING::ActionChum)
	{
		// FI-113: the refusal used to be silent, so a re-click inside the bite window looked like
		// the strike doing nothing. Say it is the wrong stanza for this moment.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_WRONG_ACTION");
		return true;
	}
	running->onPlayerAction(_Action, _ActionParams, CTickEventHandler::getGameCycle());
	return true;
}

/*
 * Resolve the idle cast/chum target: the player's target spot picks the spot row and the
 * regional skill branch (FI-59, AEM node like forage). A missing spot is reported in validate()
 * (the SKILLS::SFI root is only the lookup skill until the spot is known); an invalid spot
 * region or a missing player refuses the build.
 */
bool CFishingPhrase::resolveIdleTarget()
{
	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (player == NULL)
		return false;
	_SpotRowId = player->getTargetDataSetRow();
	_UsedSkill = SKILLS::SFI;
	const CFishingSpot *targetSpot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (targetSpot)
	{
		if (!FISHING::regionSkill(targetSpot->region(), _UsedSkill))
		{
			nlwarning("<CFishingPhrase::build> spot E%u has invalid region %d", _SpotRowId.getIndex(), (sint32)targetSpot->region());
			return false;
		}
	}
	const sint32 skillValue = player->getSkillValue(_UsedSkill);
	_SkillValue = (uint8)std::min(std::max(skillValue, (sint32)0), (sint32)250);
	_DeltaLvlAction = 0;
	return true;
}

/*
 * Build the phrase from the bricks and the player's current target.
 * FI-56: validate grammar, parse Sabrina balance with SabrinaRelativeValue, sum FOCUS/STA credits
 * and collect the graded FI_* effect params. The root family picks the fishing action. An active
 * session receives the clicked stanza's action; idle builds a Cast or a Chum (FI-57).
 */
bool CFishingPhrase::build(const TDataSetRow &actorRowId, const std::vector<const CStaticBrick *> &bricks, bool buildToExecute)
{
	H_AUTO(CFishingPhrase_build);

	_ActorRowId = actorRowId;
	resetBuildState();

	if (bricks.empty() || bricks.front() == NULL)
		return false;

	// Grammar is the same one the action composer follows; the CSPhrase helper is a stub in base.
	vector<CSheetId> brickIds;
	brickIds.reserve(bricks.size());
	for (vector<const CStaticBrick *>::const_iterator ib = bricks.begin(); ib != bricks.end(); ++ib)
	{
		if (*ib == NULL)
			return false;
		brickIds.push_back((*ib)->SheetId);
	}
	string refusal;
	if (!CPhraseManager::getInstance().checkPhraseGrammar(brickIds, refusal))
	{
		nlwarning("<CFishingPhrase::build> grammar refused the phrase %s: %s", brickIds.front().toString().c_str(), refusal.c_str());
		return false;
	}

	if (!resolveRootAction(*bricks.front()))
		return false;
	if (!collectBricks(bricks))
		return false;

	if (buildToExecute)
	{
		if (dispatchRunningAction())
			return false;
		if (_Action != FISHING::ActionCast && _Action != FISHING::ActionChum)
			return false; // idle builds a Cast (session) or a Chum (spot buff, FI-57); the other roots need a running session
		if (!resolveIdleTarget())
			return false;
	}

	return true;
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

	// FI-57: a chum click has no session. Its item and FOCUS are already consumed, so the
	// framework's deadline re-validation (state ExecutionInProgress) must not run the click
	// preconditions again. Returning true ends the phrase through launch()/apply()/end();
	// cleanup() sends PROSPECTING_END once.
	if (state() == ExecutionInProgress && _Action == FISHING::ActionChum)
		return true;

	if (!player->canEntityUseAction())
		return false;

	// Landed fish go to the temporary inventory (same rule as forage): refuse the cast while
	// another temporary inventory mode is still open.
	if (_Action == FISHING::ActionCast && !player->canEnterTempInventoryMode(TEMP_INV_MODE::Fishing))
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
	if (!FISHING::isAcceptableRod(rod))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_ROD");
		return false;
	}
	if (rod->getItemWornState() == ITEM_WORN_STATE::Worned)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_ROD_WORNED");
		return false;
	}
	// FI-73: the cast band's Q is the quality goal of this cast; a rod below it cannot land that
	// fish and the cast is refused (the band cap in grantCatch keeps the rod ceiling too).
	if (_HasBand && rod->quality() > 0 && (sint32)rod->quality() < _BandMax)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_ROD_QUALITY_LOW");
		return false;
	}

	// Bait in the left hand; a chum stanza (FI-57) takes a chum item instead.
	CGameItemPtr bait = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	if (_Action == FISHING::ActionChum)
	{
		if (!FISHING::isAcceptableChum(bait))
		{
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_CHUM");
			return false;
		}
	}
	else if (!FISHING::isAcceptableBait(bait))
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
	if (spot->lootTable() == CSheetId::Unknown || CSheets::getLootTableForm(spot->lootTable()) == NULL)
	{
		// Broken leveldesign data: a spot without a loot table holds no fish (warned at load).
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return false;
	}

	const CVector2f playerPos = playerPosition(player->getState());
	if (!spot->isInRange(playerPos, RangeMeters))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_TOO_FAR");
		return false;
	}

	// FI-57: chum does not stack - the click is refused while an equal or stronger chum is active.
	if (_Action == FISHING::ActionChum)
	{
		const uint16 power = chumPowerForItem(bait);
		if (spot->chumPower(CTickEventHandler::getGameCycle()) >= power)
		{
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CHUM_ACTIVE");
			return false;
		}
	}

	return true;
}

/*
 * Execute the phrase: consume bait, start the session and the action timers. The cast drains the
 * BFIAC FOCUS budget while Waiting and refunds a share on a landed catch (FI-56).
 */
void CFishingPhrase::execute()
{
	H_AUTO(CFishingPhrase_execute);

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (!player)
		return;

	const TGameCycle time = CTickEventHandler::getGameCycle();

	// FI-57: a chum click is not a session - its own short execution path.
	if (_Action == FISHING::ActionChum)
	{
		executeChum(player);
		return;
	}

	const CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (spot == NULL)
	{
		nlwarning("<CFishingPhrase::execute> spot E%u vanished before execute", _SpotRowId.getIndex());
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return;
	}

	// Consume one bait from the left hand.
	CGameItemPtr bait = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	if (bait != 0)
	{
		if (bait->getStackSize() > 1)
			bait->setStackSize(bait->getStackSize() - 1);
		else
			bait.deleteItem();
	}

	// Nothing is paid upfront; update() drains the budget during Waiting.
	_FocusDrainStartCycle = time;
	_FocusDrained = 0;
	_FocusDrainTarget = 0;

	// FI-58: the method profile scales the rolled bite delay and the session windows.
	const float delayFactor = _MethodProfile.BiteDelayFactor;
	const TGameCycle minBite = FISHING::scaleByMethodFactor(FISHING::ticksFromSeconds(BiteMinDelaySeconds), delayFactor);
	const TGameCycle maxBite = FISHING::scaleByMethodFactor(FISHING::ticksFromSeconds(BiteMaxDelaySeconds), delayFactor);
	// FI-105: one roll per cast over the inclusive range minBite..maxBite; the shard-wide
	// generator advances per call, so consecutive casts at the same spot differ (FI-71 keeps the
	// delay hidden behind the fixed cast bar).
	const TGameCycle biteDelay = FISHING::rollBiteDelayTicks(RandomGenerator, minBite, (uint16)(maxBite - minBite));
	FISHING::SConfig config = buildSessionConfig(_MethodProfile);
	config.BiteMaxTicks = maxBite; // the fixed cast bar budget of this method (FI-121)
	// FI-134: the character success modifier widens the strike and drill windows of this cast.
	const float successFactor = FISHING::fishingSuccessFactor(player->fishingSuccessModifier());
	config.StrikeWindow = FISHING::scaleByMethodFactor(config.StrikeWindow, successFactor);
	config.DrillDartTicks = FISHING::scaleByMethodFactor(config.DrillDartTicks, successFactor);
	config.FightDartSeed = RandomGenerator.rand(); // FI-73: dart rolls of this session start here

	// validate() required a live spot for this cast; execute() runs in the same tick.
	const CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	// A cast is not a catch: roll whether a fish takes the bait. The cast still takes the full
	// wait either way, so the player cannot tell a poor roll from an empty spot by timing alone.
	// FI-57: capture the spot chum at cast time; the bite and quality bonus of this cast stay
	// fixed even if the spot buff expires mid-fight.
	_ChumPowerAtCast = spot->chumPower(time);
	const float biteRollChance = biteChance(*spot, successFactor);
	bool biteWillCome = RandomGenerator.frand(1.0) < biteRollChance;

	// FI-56: roll the spot loot set at cast time for every cast; the fish that fights is the fish
	// that lands and the cast band applies to its quality. A promised bite without a usable loot
	// set or fight profile is refused at cast time instead of falling back to a default fish.
	const CStaticLootSet *lootSet = rollSpotLootSet(spot, _LootSetId);
	if (lootSet == NULL)
	{
		if (biteWillCome)
		{
			nlwarning("<CFishingPhrase::execute> spot E%u has no usable loot set for the bite roll, cast has no fish",
			    spot->rowId().getIndex());
			biteWillCome = false;
		}
	}
	else if (biteWillCome)
	{
		const CSheetId fishSheet = firstFishSheet(*lootSet);
		SFightProfile profile;
		if (fishSheet == CSheetId::Unknown
		    || !fightProfileForSheet(FishingFightProfiles.get(), fishSheet, profile))
		{
			nlwarning("<CFishingPhrase::execute> no valid FishingFightProfiles entry for rolled species %s, cast has no fish",
			    fishSheet.toString().c_str());
			biteWillCome = false;
			_LootSetId = CSheetId::Unknown;
		}
		else
		{
			// FI-134: the success factor widens the fight window; the title keeps the species window.
			_FightTitleWindow = profile.Window;
			config.FightWindow = FISHING::scaleByMethodFactor(profile.Window, successFactor);
			config.FightPulls = profile.Pulls;
			_XpFactorForCatch = profile.XpFactor;
			_FightWeightGrams = profile.WeightGrams; // FI-123: title size source of this species
		}
	}

	if (!_Session.begin(config, time, biteDelay, biteWillCome))
	{
		nlwarning("<CFishingPhrase::execute> session refused config (drill time limit %u ticks)", (uint32)config.DrillTimeLimitTicks);
		return;
	}
	nlinfo("FI-105: cast bite roll chance %.2f bite %u, bite delay %u ticks", (double)biteRollChance, biteWillCome ? 1u : 0u, (uint32)biteDelay);

	// Keep the phrase alive until the session finishes; update() ends it earlier. The drill needs
	// its full answer budget on top of the wait, or the phrase would stop mid-fight. FI-107: include
	// the drill hard deadline too, so the phrase deadline stays strictly after the session expiry
	// and update() always emits the session outcome before the deadline re-validation runs.
	const NLMISC::TGameCycle drillBudget = std::max(FISHING::fightBudgetTicks(config), config.DrillTimeLimitTicks);
	const NLMISC::TGameCycle waitBudget = FISHING::castWaitBudgetTicks(config);
	const NLMISC::TGameCycle sessionBudget = FISHING::saturatingTickAdd(waitBudget, drillBudget);
	_ExecutionEndDate = FISHING::saturatingTickAdd(FISHING::saturatingTickAdd(time, std::max(config.MaxDuration, sessionBudget)), 10);

	// FI-71: the action bar shows the expected end of the cast, not the phrase keep-alive.
	// The drill rearms the bar on entry (onSessionEvent); the hard session cap stays unchanged.
	_FightConfig = config;
	// Owner 2026-12-25 (FI-121): the bar and the session close use the same fixed budget
	// (maximum bite delay plus strike window, slack and one closing tick). Closing the no-bite
	// cast at the rolled delay instead left the bar frozen at 90-95 percent of its length when
	// FISHING_NO_BITE arrived. The bar must not reveal the rolled bite delay: fixed length, so
	// every cast of a method ends at the same time and the bite stays random.
	NLMISC::TGameCycle barEnd = FISHING::saturatingTickAdd(time, FISHING::waitClosedTicks(config));
	player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, barEnd);
	player->staticActionInProgress(true, STATIC_ACT_TYPES::Forage);

	// Reuse the existing extracting behaviour and level encoding until an own fishing animation exists.
	MBEHAV::CBehaviour behav(MBEHAV::EXTRACTING);
	behav.ForageExtraction.Level = extractionLevel(_SkillValue);
	PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, behav);

	// FI-73: the cast FX impulse (method + spot position) so the client plays the cast ripple.
	sendCastFx(player);
}

/*
 * Effective chum power of the left-hand item for this phrase (FI-57): item quality plus the
 * FI_CHUM grade step, clamped 1..250. The caller validated the chum item.
 */
uint16 CFishingPhrase::chumPowerForItem(const CGameItemPtr &item) const
{
	return FISHING::chumPowerFor(item->quality(), _ActionParams.ChumGrade);
}

/*
 * FI-57: run a chum click. Apply the spot buff first (so a race with another player that lost
 * against the validate() check costs no item), then consume one chum unit and the FOCUS credit,
 * play the brief forage search animation and report FISHING_CHUMMED.
 */
void CFishingPhrase::executeChum(CCharacter *player)
{
	// validate() required a live spot for this click; execute() runs in the same tick.
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);

	const TGameCycle now = CTickEventHandler::getGameCycle();
	CGameItemPtr chum = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	if (!FISHING::isAcceptableChum(chum))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_CHUM");
		return;
	}
	const uint16 power = chumPowerForItem(chum);
	const TGameCycle duration = FISHING::ticksFromSeconds(ChumDurationSeconds);
	if (!spot->applyChum(power, duration, now))
	{
		// An equal or stronger chum became active since validate(): refuse without consuming.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CHUM_ACTIVE");
		return;
	}

	// Consume one chum unit from the left hand.
	if (chum->getStackSize() > 1)
		chum->setStackSize(chum->getStackSize() - 1);
	else
		chum.deleteItem();

	// Chum pays its FOCUS credit upfront: there is no waiting drain for a buff action.
	SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
	focus.Current = focus.Current - _FocusCost;

	// FI-83: brief forage search (prospecting) pose so the click is visible without the rod
	// EXTRACTING animation; update() ends the phrase after it. The prospection fields stay
	// zero (the CBehaviour constructor clears Data) so the client FX has no range or level.
	_ExecutionEndDate = FISHING::saturatingTickAdd(now, FISHING::ticksFromSeconds(2.0f));
	player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, _ExecutionEndDate);
	player->staticActionInProgress(true, STATIC_ACT_TYPES::Forage);
	MBEHAV::CBehaviour behav(MBEHAV::PROSPECTING);
	PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, behav);

	PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CHUMMED");
}

/*
 * Shared check for a running session: the caster must still be alive, out of the water, not
 * engaged in melee, next to the spot and holding an acceptable rod. update() aborts on a
 * failed check; onPlayerAction() refuses the action before it can reach the session.
 */
bool CFishingPhrase::sessionPreconditionsHold(CCharacter *player, CFishingSpot *spot, bool announce) const
{
	if (player == NULL)
		return false;
	if (spot == NULL)
	{
		if (announce)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return false;
	}
	if (player->getMode() == MBEHAV::DEATH || player->getScores()._PhysicalScores[SCORES::hit_points].Current <= 0)
		return false;
	if (player->isInWater())
	{
		if (announce)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_IN_WATER");
		return false;
	}
	if (!CPhraseManager::getInstance().getEntityEngagedMeleeBy(_ActorRowId).isNull())
	{
		if (announce)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "CANT_FORAGE_ENGAGED_IN_MELEE");
		return false;
	}
	const CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	if (!FISHING::isAcceptableRod(rod))
	{
		if (announce)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_ROD");
		return false;
	}
	const CVector2f playerPos = playerPosition(player->getState());
	if (!spot->isInRange(playerPos, RangeMeters + 1.0f))
	{
		if (announce)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_TOO_FAR");
		return false;
	}
	return true;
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

	const TGameCycle now = CTickEventHandler::getGameCycle();

	// FI-76: the queued EXTRACTING half of a reel stroke goes out on its own tick, before anything
	// else in this tick can change the behaviour.
	sendPendingReelStroke(now);

	if (!_Session.isActive())
	{
		// FI-57: a chum click has no session; the phrase stays alive for its brief action and the
		// framework ends it at the execution deadline (validate() returns true in ExecutionInProgress).
		return _Action == FISHING::ActionChum && now < _ExecutionEndDate;
	}

	// Abort on movement away from the spot, swimming, death, melee engage, a lost spot or a
	// missing rod: the same shared guard onPlayerAction() checks before dispatching.
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (!sessionPreconditionsHold(player, spot, false))
	{
		_Session.abort();
		return false;
	}

	// FI-56: drain the cast FOCUS budget while waiting; focus 0 ends the cast like reeling in.
	if (_Session.phase() == FISHING::PhaseWaiting && drainCastFocus(player, now))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_REELED_IN");
		_Session.abort();
		return false;
	}

	const FISHING::SEvent event = _Session.update(now);
	if (event.Type != FISHING::EventNone)
		onSessionEvent(event, player, spot);

	// FI-73: periodic DRILL FX snapshot while the tension drill runs (entry and outcome snapshots
	// come from onSessionEvent).
	if (_Session.phase() == FISHING::PhaseDrill)
	{
		if (_LastDrillImpulseCycle != 0 && now >= _LastDrillImpulseCycle + (TGameCycle)DrillImpulseTicks)
			sendDrillImpulse(player, false);
	}

	return _Session.isActive();
}

bool CFishingPhrase::drainCastFocus(CCharacter *player, NLMISC::TGameCycle now)
{
	if (player == NULL || !_Session.isActive() || _Session.phase() != FISHING::PhaseWaiting)
		return false;

	// Drain only up to the tick the waiting phase really ends at: the bite cycle while a bite is
	// coming (a late tick that notices the bite must not keep draining); for a no-bite cast the
	// fixed wait close (waitClosedCycle). Capping a no-bite cast at the hidden rolled bite tick
	// froze the drain mid-bar and made the focus cost depend on the roll.
	NLMISC::TGameCycle until = _Session.biteWillCome() ? _Session.biteCycle() : _Session.waitClosedCycle();
	until = std::min(now, until);
	if (until <= _FocusDrainStartCycle)
		return false;
	const NLMISC::TGameCycle elapsed = until - _FocusDrainStartCycle;
	const float drainSeconds = FocusDrainSeconds;
	// FI-58: Float 1.0, Bottom 1.25, Lure 1.5 (profile values are clamped on read).
	const float methodFactor = _MethodProfile.FocusDrainFactor;
	const sint32 target = FISHING::focusDrainForTicks(_FocusCost, methodFactor, drainSeconds, elapsed);
	if (target <= _FocusDrainTarget)
		return false;
	const sint32 delta = target - _FocusDrainTarget;
	_FocusDrainTarget = target;

	SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
	const sint32 current = focus.Current;
	if (current <= 0)
		return true;
	const sint32 actual = std::min(delta, current);
	focus.Current = current - actual;
	_FocusDrained += actual;
	return current <= actual;
}

void CFishingPhrase::wearFightRod(CCharacter *player)
{
	if (player == NULL || _Session.fightWear() <= 0.0f)
		return;
	const CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	if (rod == 0)
		return;
	const bool wasWorned = rod->getItemWornState() == ITEM_WORN_STATE::Worned;
	player->wearRightHandItem(_Session.fightWear());
	// Warn once on the transition into Worned; the next cast is refused at build().
	if (!wasWorned && rod->getItemWornState() == ITEM_WORN_STATE::Worned)
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_ROD_WORNED");
}

/*
 * Warn when the clicked stanza is not the expected answer for the current session phase. The
 * session still applies the phase penalty (spook in Bite, refused in Drill).
 */
void CFishingPhrase::announceWrongStanza(FISHING::EAction action, FISHING::EPhase phase) const
{
	if (phase == FISHING::PhaseBite)
	{
		if (action != FISHING::ActionStrike && action != FISHING::ActionCast && action != FISHING::ActionChum)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_WRONG_ACTION");
	}
	else if (phase == FISHING::PhaseDrill)
	{
		// FI-73 tension drill: Reel and Give answer, anything else is wrong.
		if (action != FISHING::ActionReel && action != FISHING::ActionGive)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_WRONG_ACTION");
	}
}

/*
 * Charge the clicked stanza's STA credit for an accepted action.
 */
void CFishingPhrase::chargeStamina(CCharacter *player, sint32 staminaCost)
{
	if (player == NULL || staminaCost <= 0)
		return;
	SCharacteristicsAndScores &sta = player->getScores()._PhysicalScores[SCORES::stamina];
	sta.Current = sta.Current - staminaCost;
}

/*
 * Reel stroke per accepted drill action (FI-22): the client only restarts the use animation when
 * the behaviour enum changes (CCharacter::applyBehaviour), so a fresh EXTRACTING alone does
 * nothing mid-fight. EXTRACTING_END + EXTRACTING plays one FY_HOM_Peche_End stroke and returns
 * the rod to the Peche ready loop on unmodified clients. An answer that already ended the fight
 * is skipped here - cleanup() sends the closing EXTRACTING_END.
 * Level 0 marks the stroke as mid-fight (a real cast is always level 1..15), so the client can
 * tell a reel stroke from a recast after a landed fish (FI-55 cast ripple).
 * FI-76: the two halves go out on separate ticks. _Behaviour is a mirror value the EGS packs once
 * per tick, so writing both here collapsed them: the client received one EXTRACTING with no enum
 * change and played no stroke (measured 2026-12-22, data/REEL-IN-ANIMATION.md 5). The follow-up
 * tick is held here and written by update().
 */
void CFishingPhrase::sendReelStroke()
{
	PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, MBEHAV::EXTRACTING_END);
	_PendingReelStrokeCycle = FISHING::reelStrokeFollowUpTick(CTickEventHandler::getGameCycle(), _Session.fightRestDelay());
}

/*
 * FI-76: write the EXTRACTING half of the stroke queued by sendReelStroke(), one tick after the
 * EXTRACTING_END half so the mirror packs both updates. 0 means nothing is pending.
 */
void CFishingPhrase::sendPendingReelStroke(NLMISC::TGameCycle now)
{
	if (_PendingReelStrokeCycle == 0 || now < _PendingReelStrokeCycle)
		return;
	_PendingReelStrokeCycle = 0;
	MBEHAV::CBehaviour behav(MBEHAV::EXTRACTING);
	behav.ForageExtraction.Level = 0;
	PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, behav);
}

/*
 * FI-73: STA cost of a nominal stanza action: the BFCA STA credit plus the STA_WEIGHT_FACTOR term
 * (factor * rod weight in grams / 1000, the same scaling as the combat phrase), plus the const.
 */
sint32 CFishingPhrase::effectiveStaminaCost(const FISHING::SActionParams &params, const CGameItemPtr &rod) const
{
	sint32 cost = params.StaminaCost;
	if (_StaWeightFactor > 0.0f)
		cost += (sint32)(_StaWeightFactor * (float)rod->weight() / 1000.0f);
	cost += (sint32)_StaWeightConst;
	return cost;
}

// FI-73: msg.xml FISHING:CAST - spot position in millimetres and the cast method (0 Float,
// 1 Bottom, 2 Lure), so the client plays the cast ripple with the method's shape.
void CFishingPhrase::sendCastFx(CCharacter *player)
{
	if (player == NULL)
		return;
	const CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (spot == NULL)
		return;

	CBitMemStream bms;
	if (!pushFishingName(bms, "FISHING:CAST", "<CFishingPhrase::sendCastFx>"))
		return;
	serialSpotMm(bms, spot);
	uint8 method = (uint8)_Method;
	bms.serial(method);
	sendFishingFx(player, bms);
}

/*
 * FI-80: msg.xml FISHING:STRIKE - spot position in millimetres and the strike outcome
 * (0 hooked, 1 spooked), so the client can play a hook confirmation or a spook cue at the spot.
 */
void CFishingPhrase::sendStrikeFx(CCharacter *player, const CFishingSpot *spot, uint8 outcome)
{
	if (player == NULL || spot == NULL || outcome > StrikeOutcomeSpooked)
		return;

	CBitMemStream bms;
	if (!pushFishingName(bms, "FISHING:STRIKE", "<CFishingPhrase::sendStrikeFx>"))
		return;
	serialSpotMm(bms, spot);
	bms.serial(outcome);
	sendFishingFx(player, bms);
}

/*
 * FI-73: msg.xml FISHING:DRILL snapshot - tension, tiredness and the green band edges as x10
 * (0..1000), state flags (bit0 tired enough, bit1 dart running shore side, bit2 dart sulking sea
 * side, bit3 snap warning, bit4 fight ended without a catch) and the fish title class.
 * 'finalSnapshot' sends the last state when the fight ends; 'fightEndedWithoutCatch' marks a
 * final snapshot of a lost fight (snap, slack, timeout), so the client closes its drill window
 * at once: the client has no timeout close of its own. Otherwise it stamps
 * _LastDrillImpulseCycle for the update() cadence.
 */
void CFishingPhrase::sendDrillImpulse(CCharacter *player, bool finalSnapshot, bool fightEndedWithoutCatch)
{
	if (player == NULL)
		return;

	CBitMemStream bms;
	if (!pushFishingName(bms, "FISHING:DRILL", "<CFishingPhrase::sendDrillImpulse>"))
		return;

	float lo = 0.0f;
	float hi = 0.0f;
	_Session.greenBand(lo, hi);
	uint16 tension = FISHING::drillGaugeX10(_Session.tension());
	uint16 tiredness = FISHING::drillGaugeX10(_Session.tiredness());
	uint16 greenLo = FISHING::drillGaugeX10(lo);
	uint16 greenHi = FISHING::drillGaugeX10(hi);
	uint8 flags = 0;
	if (_Session.tiredEnough())
		flags |= 1;
	if (_Session.dart() == FISHING::DartShore)
		flags |= 2;
	if (_Session.dart() == FISHING::DartSea)
		flags |= 4;
	if (_Session.snapWarning())
		flags |= 8;
	if (fightEndedWithoutCatch)
		flags |= 16;
	uint8 titleClass = titleClassForCatch();
	// FI-90: tenths of a second left on the drill deadline; drillTimeLeftDs saturates at
	// DrillTimeLeftDsMax, which stands for a drill without a limit.
	uint16 timeLeftDs = _Session.drillTimeLeftDs(CTickEventHandler::getGameCycle());

	bms.serial(tension);
	bms.serial(tiredness);
	bms.serial(greenLo);
	bms.serial(greenHi);
	bms.serial(flags);
	bms.serial(titleClass);
	bms.serial(timeLeftDs);
	sendFishingFx(player, bms);

	if (!finalSnapshot)
		_LastDrillImpulseCycle = CTickEventHandler::getGameCycle();
}

// FI-73: msg.xml FISHING:LANDED - catch quality (1..250) and the fish title class.
void CFishingPhrase::sendLandedFx(CCharacter *player, sint32 quality)
{
	if (player == NULL)
		return;

	CBitMemStream bms;
	if (!pushFishingName(bms, "FISHING:LANDED", "<CFishingPhrase::sendLandedFx>"))
		return;
	uint16 q = FISHING::capCatchQuality(quality, 0);
	uint8 titleClass = titleClassForCatch();
	bms.serial(q);
	bms.serial(titleClass);
	sendFishingFx(player, bms);
}

/*
 * FI-73: fish title class 0..8 for the FX impulses (the client shows it as 'size x behaviour').
 * FI-123: the size class comes from the species profile weight in grams of the armed fight
 * (FishingFightProfiles weightGrams) (< 200 g small, 200..399 g medium, >= 400 g big); the
 * behaviour class comes from the species fight window in ticks (a tight window is a quick fish).
 * Both mappings are the pure FISHING::titleSizeForWeightGrams /
 * FISHING::titleBehaviourForWindowTicks helpers.
 */
uint8 CFishingPhrase::titleClassForCatch() const
{
	return FISHING::fishTitleClass(_FightWeightGrams, _FightTitleWindow);
}

/*
 * FI-113: arm the action bar for the bite window. The cast bar is deliberately fixed length (the
 * rolled bite delay must stay hidden, FI-71), so at the bite it still shows the whole wait budget:
 * in the owner test of 2026-12-23 three of five casts were lost with reaction gaps of 2.0-3.0 s
 * against the 1.8 s effective window, and nothing said the window was closing. The bar now ends at
 * the deadline the session enforces for the nominal stanza grade (strikeDeadlineCycle), so its
 * remaining length is the strike window. A stanza with a wider FI_STRIKE_WINDOW silently keeps its
 * extra time: the bar never promises more than the base grade can still strike.
 */
void CFishingPhrase::rearmBiteBar(CCharacter *player)
{
	if (player == NULL || _Session.phase() != FISHING::PhaseBite)
		return;
	const NLMISC::TGameCycle barEnd = _Session.strikeDeadlineCycle();
	if (barEnd <= CTickEventHandler::getGameCycle())
		return; // the window already ran out on this tick: keep the cast bar instead of an empty one
	player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, barEnd);
}

/*
 * A fishing action arrived on the server tick 'now'. The pure session validates timing and phase;
 * the phrase spends STA and rod wear for accepted actions, sends the wrong-action and stamina
 * messages and maps the session events to messages, loot and progression.
 */
FISHING::SEvent CFishingPhrase::onPlayerAction(FISHING::EAction action, const FISHING::SActionParams &params, NLMISC::TGameCycle now)
{
	H_AUTO(CFishingPhrase_onPlayerAction);

	if (!_Session.isActive())
		return FISHING::SEvent();

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (!sessionPreconditionsHold(player, spot, true))
	{
		_Session.abort();
		return FISHING::SEvent();
	}

	const FISHING::EPhase phase = _Session.phase();
	announceWrongStanza(action, phase);

	// Nominal valid actions pay the clicked stanza's STA credit only when accepted; stamina
	// refusal gives no progress and does not toggle the drill window. Only the Waiting-cancel
	// Reel is free. FI-73: the STA_WEIGHT_FACTOR credit adds the rod-weight term.
	const bool nominal = FISHING::isNominalAction(action, phase);
	const CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	const sint32 staminaCost = nominal ? effectiveStaminaCost(params, rod) : 0;
	const bool staminaAvailable = (staminaCost <= 0)
	    || (player->getScores()._PhysicalScores[SCORES::stamina].Current >= staminaCost);
	FISHING::SActionParams effective = params;
	effective.StaminaAvailable = staminaAvailable;

	const FISHING::SEvent event = _Session.onAction(action, effective, now);
	const bool drillStarted = (event.Type == FISHING::EventDrillDartChanged);
	// FI-128: a zero-pull species lands directly on the accepted strike; it counts as an accepted
	// strike and sends the hooked cue exactly like a drill-opening strike.
	const bool landedFromStrike = action == FISHING::ActionStrike && phase == FISHING::PhaseBite
	    && event.Type == FISHING::EventStrikeResult && event.Outcome == FISHING::OutcomeLanded;
	// FI-80: the accepted strike sets the hook (the drill opens); a spook outcome is sent from
	// onSessionEvent so that an expired bite window is covered as well.
	const bool strikeHooked = action == FISHING::ActionStrike && phase == FISHING::PhaseBite
	    && (drillStarted || landedFromStrike);
	// FI-90 tension drill: an accepted Reel or Give click starts a short stroke bar; the session
	// reports EventDrillStrokeStarted and applies the tension step at the bar end. A click while
	// a bar runs is refused with no event, no STA and no state change.
	const bool strokeAccepted = phase == FISHING::PhaseDrill && nominal && staminaAvailable
	    && event.Type == FISHING::EventDrillStrokeStarted && _Session.isActive();
	const bool accepted = strokeAccepted || drillStarted || landedFromStrike;

	if (!staminaAvailable && nominal && event.Type == FISHING::EventNone)
	{
		// Timing was valid but the player could not pay: the session kept the window open.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_STAMINA");
		return event;
	}

	if (accepted)
		chargeStamina(player, staminaCost);

	// Rod wear only on an accepted Reel stroke (Give adds none).
	if (action == FISHING::ActionReel && accepted)
		wearFightRod(player);

	if (event.Type != FISHING::EventNone)
	{
		if (strokeAccepted && _Session.isActive())
		{
			sendReelStroke();
			// FI-90: the tension drill arms a short forage-like bar per stroke; the session
			// applies the tension step at its end. Idle between strokes.
			player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, FISHING::saturatingTickAdd(now, _FightConfig.DrillActionTicks));
		}
		if (strikeHooked)
			sendStrikeFx(player, spot, StrikeOutcomeHooked);
		onSessionEvent(event, player, spot);
	}
	return event;
}

/*
 * FI-104/FI-124: small skill report for a cast that did not land a fish (no-bite, spook, lost
 * fight, timeout). Target quality 0: DeltaLvl is the full base skill value. No loot, no stock,
 * no wear and no focus refund.
 */
void CFishingPhrase::reportMissedCast(CCharacter *player, float factor)
{
	if (player == NULL)
		return;
	TReportAction report;
	report.ActorRowId = _ActorRowId;
	report.ActionNature = ACTNATURE::HARVEST;
	report.DeltaLvl = player->getSkillBaseValue(_UsedSkill);
	report.factor = factor;
	report.Skill = _UsedSkill;
	_DeltaLvlAction = report.DeltaLvl;
	PROGRESSIONPVE::CCharacterProgressionPVE::getInstance()->actionReport(report, true, false);
	PROGRESSIONPVP::CCharacterProgressionPVP::getInstance()->reportAction(report);
}

/*
 * Map one session event to its chat message, loot grant or drill snapshot. The drill window is
 * the fight UI; outcomes and errors stay in chat.
 */
void CFishingPhrase::onSessionEvent(const FISHING::SEvent &event, CCharacter *player, CFishingSpot *spot)
{
	switch (event.Type)
	{
	case FISHING::EventBiteStarted:
		// FI-105 proof: rolled delay and the tick the bite actually opened on, so a fixed bite
		// time is visible in the log instead of guessed from the client.
		nlinfo("FI-105: bite opened %u ticks after cast start (rolled %u ticks)",
			(uint32)(CTickEventHandler::getGameCycle() - _Session.startCycle()),
			(uint32)(_Session.biteCycle() - _Session.startCycle()));
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BITE");
		// FI-113: the bar gets the strike window as its remaining length, the chat line and the
		// ripple (FI-112) say the same moment.
		rearmBiteBar(player);
		sendBiteFx(player, spot);
		break;

	case FISHING::EventDrillDartChanged:
		// FI-113: the bite bar ends at the strike deadline. The drill window stays idle between
		// strokes, so clear the leftover bite bar once on entry; later dart rolls must not
		// cancel a running stroke bar.
		if (!_DrillStarted && player != NULL)
			player->clearCurrentAction();
		_DrillStarted = true;
		sendDrillImpulse(player, false);
		break;

	case FISHING::EventDrillTiredReached:
	case FISHING::EventDrillStrokeCompleted:
		// FI-90: the fish tired or the stroke bar ended and its step applied; send the fresh snapshot.
		_DrillStarted = true;
		sendDrillImpulse(player, false);
		break;

	case FISHING::EventStrikeResult:
	case FISHING::EventOutcome:
		// FI-80: spook cue at the spot for a bad/early/late strike or a missed bite window.
		if (event.Outcome == FISHING::OutcomeSpooked)
			sendStrikeFx(player, spot, StrikeOutcomeSpooked);
		// FI-73: the fight's last snapshot goes out before the outcome is reported. Only a
		// started drill has window state to close; a spook or no-bite never opened the window.
		// A lost fight (line snapped, slack, hard limit, expired drill) marks the final snapshot
		// with flags bit4 so the client closes the window at once, no stale gauges, no catch FX.
		if (_DrillStarted)
		{
			const bool fightLost = event.Outcome == FISHING::OutcomeLost
			    || event.Outcome == FISHING::OutcomeTimeout
			    || event.Outcome == FISHING::OutcomeExpired;
			sendDrillImpulse(player, true, fightLost);
		}
		switch (event.Outcome)
		{
		case FISHING::OutcomeLanded:
			landCatch(player, spot);
			break;
		case FISHING::OutcomeSpooked:
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOOKED");
			// FI-124: a hooked fish escaped after a bad, early or late strike: small skill report.
			reportMissedCast(player, LostXpFactor);
			break;
		case FISHING::OutcomeLost:
			// Only the drill produces a lost fish.
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_LOST");
			// FI-124: the fish was hooked and got away (snap, slack): still a few XP for the fight.
			reportMissedCast(player, LostXpFactor);
			break;
		case FISHING::OutcomeExpired:
			// A fight that runs out of time loses the fish; an idle cast is just reeled in.
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, _DrillStarted ? "FISHING_FIGHT_LOST" : "FISHING_REELED_IN");
			// FI-124: only an expired fight with a hooked fish pays the lost-fish XP, not a reeled-in idle cast.
			if (_DrillStarted)
				reportMissedCast(player, LostXpFactor);
			break;
		case FISHING::OutcomeTimeout: {
			// FI-90: the drill hit its hard limit with the fish still hooked. Pick one of the
			// three timeout flavors at random (CRandom::rand is inclusive 0..2).
			static const char *flavors[3] = { "FISHING_FIGHT_TIMEOUT_HOOK", "FISHING_FIGHT_TIMEOUT_KNOT", "FISHING_FIGHT_TIMEOUT_FREE" };
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, flavors[RandomGenerator.rand(2)]);
			// FI-124: the fish was hooked until the drill limit: a few XP for the fight.
			reportMissedCast(player, LostXpFactor);
			break;
		}
		case FISHING::OutcomeNoBite:
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
			// FI-104: a completed phase-1 wait still gives a small skill report (target quality 0),
			// with its own factor instead of the catch factor. No loot, stock, wear or focus refund.
			reportMissedCast(player, NoBiteXpFactor);
			break;
		case FISHING::OutcomeAborted:
			// Reel in or Strike while waiting ends the cast (FI-113/FI-121: no XP, no wear).
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_REELED_IN");
			break;
		default:
			break;
		}
		break;

	default:
		break;
	}
}

/*
 * Chance that a fish takes the bait on this cast: the base plus the skill bonus and the
 * spot richness bonus, multiplied by the chum factor, clamped to 0..1.
 */
float CFishingPhrase::biteChance(const CFishingSpot &spot, float successFactor) const
{
	float chance = BiteChanceBase;
	chance += BiteChanceSkillBonus * ((float)_SkillValue / 250.0f);
	if (spot.maxStock() > 0)
		chance += BiteChanceStockBonus * ((float)spot.stock() / (float)spot.maxStock());
	// FI-57: the chum power captured at cast time raises the chance for this cast.
	chance *= FISHING::chumBiteChanceFactor(_ChumPowerAtCast, ChumBiteBonus);
	// FI-134: the character success modifier scales the final bite chance.
	return FISHING::successAdjustedBiteChance(chance, successFactor);
}

/*
 * FI-120: inputs of the landed-quality roll, built once from the cast state and rod. The rod
 * caps the landed quality like a forage tool caps the harvested material; the strike grade,
 * method (FI-58) and chum (FI-57) bonuses apply before the cast band clamp and the rod cap.
 */
FISHING::SCatchQualityInputs CFishingPhrase::catchQualityInputs(const CGameItemPtr &rod, float successFactor) const
{
	FISHING::SCatchQualityInputs inputs;
	inputs.RodQuality = (rod != 0) ? rod->quality() : (uint16)0;
	inputs.SkillValue = _SkillValue;
	inputs.MethodBias = _MethodProfile.QualityBias;
	inputs.SuccessFactor = successFactor;

	// FI-57: quality bonus of the chum captured at cast time, capped at ChumMax.
	inputs.ChumBonus = std::min(FISHING::chumQualityBonus(_ChumPowerAtCast, ChumQualityBonus), ChumMax);
	inputs.SkillQuality = (sint32)(QualitySkillRatio * (float)_SkillValue);
	inputs.StrikeBonus = _Session.strikeQualityBonus();
	inputs.BandMin = _BandMin;
	inputs.BandMax = _BandMax;
	return inputs;
}

/*
 * Roll and grant the fish of the rolled loot set into the player's temporary inventory. Returns
 * the fish that were created (sheet, quality); 'bestQuality' is the highest granted quality.
 * Empty means nothing landed.
 */
vector<pair<CSheetId, sint32>> CFishingPhrase::grantCatch(CCharacter *player, const CStaticLootSet &lootSet, const FISHING::SCatchQualityInputs &qualityInputs, sint32 &bestQuality)
{
	bestQuality = 0;
	vector<pair<CSheetId, sint32>> landedFish;

	for (uint32 i = 0; i < (uint32)lootSet.ItemLoot.size(); ++i)
	{
		const CStaticLootSet::SItemLoot &entry = lootSet.ItemLoot[i];
		if (entry.Item.find(".sitem") == string::npos)
		{
			nlwarning("<CFishingPhrase::landCatch> loot set %s names '%s': fishing loot must name a .sitem",
			    _LootSetId.toString().c_str(), entry.Item.c_str());
			continue;
		}
		const CSheetId itemSheet(entry.Item);
		if (itemSheet == CSheetId::Unknown)
		{
			nlwarning("<CFishingPhrase::landCatch> loot set %s names the unknown item %s",
			    _LootSetId.toString().c_str(), entry.Item.c_str());
			continue;
		}

		// FI-120: one shared quality roll for the grant.
		const sint32 quality = (sint32)FISHING::catchQualityForEntry(qualityInputs, (sint32)entry.Level);

		// FI-111: autostack merges the fish into an existing stack; the item pointer may be
		// gone afterwards, so do not read it. The fish sheet and quality are already known.
		if (!player->createItemInInventory(INVENTORIES::temporary, (uint16)quality, entry.Quantity, itemSheet))
		{
			nlwarning("<CFishingPhrase::landCatch> cannot create %s q%u in the temporary inventory of %s",
			    itemSheet.toString().c_str(), (uint16)quality, player->getId().toString().c_str());
			break;
		}

		landedFish.push_back(make_pair(itemSheet, quality));
		if (quality > bestQuality)
			bestQuality = quality;
	}
	return landedFish;
}

/*
 * FI-56: refund a share of the drained cast focus on a landed catch only, capped at max focus.
 */
void CFishingPhrase::refundCastFocus(CCharacter *player)
{
	if (_FocusDrained <= 0)
		return;
	const float ratio = FocusRefundRatio;
	const sint32 refund = FISHING::focusRefundAmount(_FocusDrained, ratio);
	if (refund <= 0)
		return;
	SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
	const sint32 maxFocus = focus.Max;
	sint32 updated = (sint32)focus.Current + refund;
	if (maxFocus > 0 && updated > maxFocus)
		updated = maxFocus;
	focus.Current = updated;
}

/*
 * The strike landed: roll the loot table of the spot, enter the fishing temporary inventory,
 * put the fish there, take it out of the stock, report the XP and wear the rod. A full bag does
 * not block the landing; it only blocks taking the fish out of the temporary inventory.
 */
void CFishingPhrase::landCatch(CCharacter *player, CFishingSpot *spot)
{
	H_AUTO(CFishingPhrase_landCatch);

	// The rod must still be in hand at landing: an emptied right hand cannot bypass the rod
	// quality cap and land a fish without a rod.
	const CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	if (!FISHING::isAcceptableRod(rod))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_ROD");
		return;
	}

	// Same loot machinery as the creature loot: the table picked a set at cast time (FI-56), so
	// the fish that fought is the fish that lands and the cast band applies to it.
	const CSheetId lootSetId = _LootSetId;
	const CStaticLootSet *lootSet = (lootSetId != CSheetId::Unknown) ? CSheets::getLootSetForm(lootSetId) : NULL;
	if (lootSet == NULL)
	{
		// A ghost entry in the table (or a loot set without items) means "no fish in this roll":
		// the cast ends like a missed bite, without stock consume and without XP.
		nlwarning("<CFishingPhrase::landCatch> spot E%u has loot table %s without a usable loot set",
		    spot->rowId().getIndex(), spot->lootTable().toString().c_str());
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
		return;
	}

	const float successFactor = FISHING::fishingSuccessFactor(player->fishingSuccessModifier());
	const FISHING::SCatchQualityInputs qualityInputs = catchQualityInputs(rod, successFactor);

	// Landed fish go to the temporary inventory (forage pattern). Enter its mode before
	// consuming stock so a busy temporary inventory cannot cost the spot a fish; the take-all
	// button moves the fish to the bag afterwards.
	if (!player->enterTempInventoryMode(TEMP_INV_MODE::Fishing))
	{
		nlwarning("<CFishingPhrase::landCatch> cannot enter the fishing temporary inventory mode for %s",
		    player->getId().toString().c_str());
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
		return;
	}

	// Claim one fish from the spot before any item is granted: on the last stock the second of
	// two sessions on the same spot gets FISHING_SPOT_EMPTY and no catch.
	if (!spot->consumeStock())
	{
		if (player->tempInventoryEmpty())
			player->leaveTempInventoryMode();
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOT_EMPTY");
		return;
	}

	sint32 bestQuality = 0;
	const vector<pair<CSheetId, sint32>> landedFish = grantCatch(player, *lootSet, qualityInputs, bestQuality);
	if (landedFish.empty())
	{
		// Nothing landed: every entry of the set was unusable or creation failed.
		if (player->tempInventoryEmpty())
			player->leaveTempInventoryMode();
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
		return;
	}

	refundCastFocus(player);

	// FI-73: the LANDED impulse carries the quality of the first granted fish and its title class.
	sendLandedFx(player, landedFish[0].second);

	// The achievements: one count per fish landed, a flag per species, the best quality ever landed.
	for (uint i = 0; i < landedFish.size(); ++i)
		CAchievementManager::getInstance().onFishCaught(*player, landedFish[i].first, (uint32)landedFish[i].second);

	// XP report in the shape of the forage extraction report; a drilled catch pays the fight bonus.
	TReportAction report;
	report.ActorRowId = _ActorRowId;
	report.ActionNature = ACTNATURE::HARVEST;
	report.DeltaLvl = player->getSkillBaseValue(_UsedSkill) - bestQuality;
	report.factor = _XpFactorForCatch;
	report.Skill = _UsedSkill;
	_DeltaLvlAction = report.DeltaLvl;

	// The rod already wore per accepted Reel (FightRodWearPerPull); Give adds none.
	PROGRESSIONPVE::CCharacterProgressionPVE::getInstance()->actionReport(report, true, false);
	PROGRESSIONPVP::CCharacterProgressionPVP::getInstance()->reportAction(report);

	if (rod != 0 && rod->getItemWornState() == ITEM_WORN_STATE::Worned)
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_ROD_WORNED");
	else
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CAUGHT");
}

/*
 * Roll the spot loot table down to a usable loot set. NULL when the table is missing, the entry is
 * a ghost or the set names no items; outSetId carries the rolled id for the caller.
 */
const CStaticLootSet *CFishingPhrase::rollSpotLootSet(const CFishingSpot *spot, CSheetId &outSetId)
{
	outSetId = CSheetId::Unknown;
	const CStaticLootTable *lootTable = CSheets::getLootTableForm(spot->lootTable());
	if (lootTable == NULL)
		return NULL;
	outSetId = lootTable->selectRandomLootSet();
	if (outSetId == CSheetId::Unknown) // a ghost loot set means no fish in this spot
		return NULL;
	const CStaticLootSet *lootSet = CSheets::getLootSetForm(outSetId);
	if (lootSet == NULL || lootSet->ItemLoot.empty())
		return NULL;
	return lootSet;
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
	// FI-76: a stroke whose follow-up tick never arrived is dropped - the closing EXTRACTING_END
	// below is what must reach the client when the phrase ends.
	_PendingReelStrokeCycle = 0;

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (player)
	{
		player->clearCurrentAction();
		player->staticActionInProgress(false);

		// FI-83: a started chum click ends the forage search pose with PROSPECTING_END; casts and
		// drill strokes keep the rod use shutdown (EXTRACTING_END).
		const MBEHAV::EBehaviour behav = player->getBehaviour().Behaviour;
		if (_Action == FISHING::ActionChum)
		{
			if (_ExecutionEndDate != 0 || behav == MBEHAV::PROSPECTING)
				PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, MBEHAV::PROSPECTING_END);
		}
		else if (_ExecutionEndDate != 0 || behav == MBEHAV::EXTRACTING)
			PHRASE_UTILITIES::sendUpdateBehaviour(_ActorRowId, MBEHAV::EXTRACTING_END);
	}

	if (_Session.isActive())
		_Session.abort();
}

/* End of fishing_phrase.cpp */
