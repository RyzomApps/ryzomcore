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
#include "weather_everywhere.h"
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
#include "game_share/scores.h"
#include "game_share/time_weather_season/time_date_season_manager.h"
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
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>

DEFAULT_SPHRASE_FACTORY(CFishingPhrase, BRICK_TYPE::FISHING);

using namespace NLMISC;
using namespace std;

// the msg.xml name manager of the EGS (game_share/generic_xml_msg_mngr.cpp)
extern CGenericXmlMsgHeaderManager GenericMsgManager;

/*
 * Stage 1 tuning variables. Times are in seconds on the 100 ms game tick.
 */
CVariable<float> FishingBiteMinDelay("egs", "FishingBiteMinDelay", "Fishing: minimum delay before a bite (seconds)", 8.0f, 0, true);
CVariable<float> FishingBiteMaxDelay("egs", "FishingBiteMaxDelay", "Fishing: maximum delay before a bite (seconds)", 20.0f, 0, true);
CVariable<float> FishingStrikeWindow("egs", "FishingStrikeWindow", "Fishing: strike window after the bite (seconds)", 1.5f, 0, true);
CVariable<float> FishingStrikeSlack("egs", "FishingStrikeSlack", "Fishing: extra time accepted for network latency (seconds)", 0.3f, 0, true);
CVariable<float> FishingMaxDuration("egs", "FishingMaxDuration", "Fishing: hard upper limit of one fishing action (seconds)", 60.0f, 0, true);
CVariable<sint32> FishingFocusCost("egs", "FishingFocusCost", "Fishing: focus cost of one cast", 10, 0, true);
CVariable<float> FishingRange("egs", "FishingRange", "Fishing: extra interaction range around a spot (metres)", 3.0f, 0, true);
CVariable<string> FishingRodSheets("egs", "FishingRodSheets", "Fishing: optional comma separated extra rod item sheets (in addition to HARVEST_TOOL items with the fishing skill SFI)", string(), 0, true);
CVariable<string> FishingBaitSheets("egs", "FishingBaitSheets", "Fishing: optional comma separated extra bait item sheets (in addition to the FishingBaitFamilies raw material allowlist)", string(), 0, true);
CVariable<string> FishingBaitFamilies("egs", "FishingBaitFamilies",
    "Fishing: semicolon separated raw material mp family ids accepted as bait; an entry is one id or an inclusive 'from-to' range. Default: mushroom 246-247, insect larva 248, "
    "cereal 249, wild berry 259, fruit 261-262, meat 263-276. An empty list accepts no raw material at all.",
    "246;247;248;249;259;261;262;263-276", 0, true);
CVariable<float> FishingBiteChance("egs", "FishingBiteChance", "Fishing: base chance that a fish takes the bait (0..1)", 0.75f, 0, true);
CVariable<float> FishingBiteChanceSkillBonus("egs", "FishingBiteChanceSkillBonus", "Fishing: extra bite chance at full fishing skill (added to the base, 0..1)", 0.4f, 0, true);
CVariable<float> FishingBiteChanceStockBonus("egs", "FishingBiteChanceStockBonus", "Fishing: extra bite chance on a full spot (added to the base, 0..1)", 0.1f, 0, true);
CVariable<float> FishingBiteChanceBaitQualityBonus("egs", "FishingBiteChanceBaitQualityBonus", "Fishing: extra bite chance multiplier at full bait quality (0 = off, 0..1)", 0.0f, 0, true);
CVariable<float> FishingQualitySkillRatio("egs", "FishingQualitySkillRatio", "Fishing: fish quality bonus as a ratio of the fishing skill value", 0.2f, 0, true);
CVariable<float> FishingXPFactor("egs", "FishingXPFactor", "Fishing: XP factor of one landed catch", 5.0f, 0, true);
CVariable<float> FishingNoBiteXPFactor("egs", "FishingNoBiteXPFactor", "Fishing: XP factor of one completed cast without a bite (0 = off, 0..100)", 1.0f, 0, true);
CVariable<float> FishingLostXPFactor("egs", "FishingLostXPFactor", "Fishing: XP factor of a cast where a hooked fish was lost (spook, snap, slack, timeout or expired fight; 0 = off, 0..100)", 1.0f, 0, true);
CVariable<float> FishingRodWearFactor("egs", "FishingRodWearFactor", "Fishing: wear of the rod per landed catch (legacy root-only phrase)", 1.0f, 0, true);
CVariable<float> FishingFocusDrainSeconds("egs", "FishingFocusDrainSeconds", "Fishing: seconds a cast's FOCUS budget takes to drain while waiting", 40.0f, 0, true);
CVariable<float> FishingFocusRefundRatio("egs", "FishingFocusRefundRatio", "Fishing: share of the drained cast FOCUS refunded on a landed catch (0..1)", 0.25f, 0, true);
CVariable<string> FishingMethodProfiles("egs", "FishingMethodProfiles",
    "Fishing: cast method profiles as 'method:focusDrainFactor:biteDelayFactor:windowFactor:progressFactor:qualityBias' entries separated by ';' (method: float|bottom|lure or 1|2|3)",
    "float:1.0:1.0:1.0:1.0:0;bottom:1.25:1.3:0.85:1.25:15;lure:1.5:0.7:0.75:1.15:0", 0, true);

/*
 * FI-57 chum tuning. A chum click consumes one unit of a FishingChumFamilies raw material from
 * the left hand and applies a spot-wide timed buff: bite chance x (1 + FishingChumBiteBonus *
 * power / 250) and catch quality + FishingChumQualityBonus * power / 250 (capped at
 * FishingChumMax). The chum default allowlist is the bait families plus the blood families of
 * item_mp_family.typ: herbivore blood 287-294 (Mektoub..Cray), predator blood 433-452
 * (Timari..Yetin).
 */
CVariable<string> FishingChumFamilies("egs", "FishingChumFamilies",
    "Fishing: semicolon separated raw material mp family ids accepted as chum; an entry is one id or an inclusive 'from-to' range. Default: the bait families plus blood 287-294 and 433-452.",
    "246;247;248;249;259;261;262;263-276;287-294;433-452", 0, true);
CVariable<float> FishingChumBiteBonus("egs", "FishingChumBiteBonus", "Fishing: extra bite chance multiplier of full chum power (0 = off, 0..1)", 0.2f, 0, true);
CVariable<float> FishingChumQualityBonus("egs", "FishingChumQualityBonus", "Fishing: catch quality bonus of full chum power (0 = off, 0..250)", 25.0f, 0, true);
CVariable<float> FishingChumDurationSeconds("egs", "FishingChumDurationSeconds", "Fishing: duration of the spot chum buff (seconds)", 300.0f, 0, true);
CVariable<sint32> FishingChumMax("egs", "FishingChumMax", "Fishing: upper bound of chum power and of the chum quality bonus (1..250)", 250, 0, true);

// FI-63: catch quality bias of the bait item quality, on the method QualityBias route (0 = off).
CVariable<float> FishingBaitQualityBias("egs", "FishingBaitQualityBias", "Fishing: catch quality bias of full bait quality (0 = off, 0..250)", 0.0f, 0, true);

/*
 * Stage-4 bite conditions (Mapping.md, section 5). Each list is 'key:factor' entries separated
 * by ';'; a key the current world state does not carry, an empty list or a malformed entry
 * yields no modifier (1.0). All four lists default to empty, so stage 1 behaviour is untouched
 * until a shard tunes them. Keys: seasons spring/summer/autumn/winter, day cycles
 * dawn/day/evening/nightfall/night, weathers best/good/bad/worst, bait item sheet ids.
 */
CVariable<string> FishingBiteSeasonModifiers("egs", "FishingBiteSeasonModifiers", "Fishing: bite chance factors per season as 'season:factor' entries separated by ';'", string(), 0, true);
CVariable<string> FishingBiteTimeOfDayModifiers("egs", "FishingBiteTimeOfDayModifiers", "Fishing: bite chance factors per time of day as 'dawn|day|evening|nightfall|night:factor' entries separated by ';'", string(), 0, true);
CVariable<string> FishingBiteWeatherModifiers("egs", "FishingBiteWeatherModifiers", "Fishing: bite chance factors per weather as 'best|good|bad|worst:factor' entries separated by ';'", string(), 0, true);
CVariable<string> FishingBiteBaitModifiers("egs", "FishingBiteBaitModifiers", "Fishing: bite chance factors per bait item sheet as 'key:factor' entries separated by ';'; the key is the bait sheet as numeric sheet id, name with extension or bare name", string(), 0, true);

/*
 * FI-65: spot refill gate in the style of the forage deposit filters (deposit.h matchSeason/
 * matchWeather): an empty whitelist always allows the refill (shipped behaviour), a non-empty
 * one refills only when the shard season or the weather at the spot position is listed;
 * otherwise the respawn cooldown is frozen (deposit unavailable semantics).
 */
CVariable<string> FishingRespawnSeasons("egs", "FishingRespawnSeasons", "Fishing: seasons whose spots refill, ';'-separated spring|summer|autumn|winter (empty = all seasons)", string(), 0, true);
CVariable<string> FishingRespawnWeathers("egs", "FishingRespawnWeathers", "Fishing: weathers whose spots refill, ';'-separated best|good|bad|worst (empty = all weathers)", string(), 0, true);

/*
 * FI-64: rotating active fishing spots per region (CFishingSpotManager). FishingActiveSpotCount
 * 0 keeps every candidate spot active (shipped behaviour); above 0 the manager activates that
 * many candidates per region and re-picks them every FishingActiveSpotMinutes minutes (0 = no
 * rotation). The selection math is FISHING::selectActiveSpots (game_share/fishing.h, unit-tested);
 * a spot with a running fishing session never rotates out.
 */
CVariable<sint32> FishingActiveSpotCount("egs", "FishingActiveSpotCount", "Fishing: active fishing spot entities per region (0 = all candidate spots active)", 0, 0, true);
CVariable<sint32> FishingActiveSpotMinutes("egs", "FishingActiveSpotMinutes", "Fishing: minutes between active spot re-picks per region (0 = no rotation)", 0, 0, true);

/*
 * Stage-2 drill tuning (Mapping.md, section 4). The drill is part of the skill: with FishingEnabled
 * on, a landed strike enters it. The fish pulls in bursts and every burst must be answered with a
 * re-click of the stanza inside the pull window; FishingFightPulls 0 lands a species at once
 * (an easy fish).
 */
CVariable<sint32> FishingFightPulls("egs", "FishingFightPulls", "Fishing: default answered pulls needed to land a fighting fish", 2, 0, true);
CVariable<float> FishingFightWindow("egs", "FishingFightWindow", "Fishing: default window to answer one fish pull (seconds)", 1.5f, 0, true);
CVariable<sint32> FishingFightMaxMissed("egs", "FishingFightMaxMissed", "Fishing: missed pulls or early clicks the line survives before the fish is lost", 1, 0, true);
CVariable<float> FishingFightRestDelay("egs", "FishingFightRestDelay", "Fishing: pause between two fish pulls (seconds)", 1.0f, 0, true);
CVariable<sint32> FishingFightRecovery("egs", "FishingFightRecovery", "Fishing: stamina a missed pull gives the fish back (capped at its starting stamina)", 0, 0, true);
CVariable<float> FishingFightXPFactor("egs", "FishingFightXPFactor", "Fishing: XP factor of a catch landed through the drill", 7.0f, 0, true);
CVariable<string> FishingFightProfiles("egs", "FishingFightProfiles", "Fishing: per-species fight overrides as 'sheet:pulls:windowSeconds:maxMissed:xpFactor' entries separated by ';'", string(), 0, true);
CVariable<float> FishingFightRodWearPerPull("egs", "FishingFightRodWearPerPull", "Fishing: wear of the rod for every pull answered in a drill fight", 0.1f, 0, true);

/*
 * FI-73 tension drill tuning (Fishing Fight Window Sketch.md, "Server model"). The action-stanza
 * drill (BFIX roots) replaces the pull/answer window with line tension and fish tiredness, both
 * 0..100. Tension drifts with the fish dart (a run pushes toward the rod side, a sulk toward the
 * sea side) and tiredness rises only while tension stays inside the green band. Rates are per
 * second; FishingDrillDartSeconds and FishingDrillSlackGrace are seconds on the 100 ms tick.
 * The legacy root-only pull drill ignores all of these.
 */
CVariable<float> FishingDrillTensionStart("egs", "FishingDrillTensionStart", "Fishing: line tension when the tension drill opens (0..100)", 50.0f, 0, true);
CVariable<float> FishingDrillDartSeconds("egs", "FishingDrillDartSeconds", "Fishing: seconds a fish dart direction lasts before the next roll (seconds)", 2.0f, 0, true);
CVariable<float> FishingDrillRunRate("egs", "FishingDrillRunRate", "Fishing: line tension gained per second while the fish runs (points/s)", 8.0f, 0, true);
CVariable<float> FishingDrillSulkRate("egs", "FishingDrillSulkRate", "Fishing: line tension lost per second while the fish sulks (points/s)", 6.0f, 0, true);
CVariable<float> FishingDrillTiredPerSecond("egs", "FishingDrillTiredPerSecond", "Fishing: fish tiredness gained per second inside the green band (points/s)", 4.0f, 0, true);
CVariable<float> FishingDrillTiredEnough("egs", "FishingDrillTiredEnough", "Fishing: tiredness needed before the fish can be reeled in (0..100)", 100.0f, 0, true);
CVariable<float> FishingDrillGreenStart("egs", "FishingDrillGreenStart", "Fishing: green band half-width around the bar centre while the fish is not tired (0..100)", 15.0f, 0, true);
CVariable<sint32> FishingDrillSnapTension("egs", "FishingDrillSnapTension", "Fishing: line tension that snaps the line while the fish is not tired enough (1..100)", 100, 0, true);
CVariable<sint32> FishingDrillSlackTension("egs", "FishingDrillSlackTension", "Fishing: at or below this line tension the fish throws the hook (0..100)", 5, 0, true);
CVariable<float> FishingDrillSlackGrace("egs", "FishingDrillSlackGrace", "Fishing: seconds at or below the slack tension before the fish escapes (seconds)", 5.0f, 0, true);
CVariable<float> FishingDrillActionSeconds("egs", "FishingDrillActionSeconds", "Fishing: duration of one drill stroke action bar; the tension step lands at its end and further clicks are locked while it runs (seconds)", 1.5f, 0, true);
CVariable<float> FishingDrillTimeLimitSeconds("egs", "FishingDrillTimeLimitSeconds", "Fishing: hard drill fight limit before the fish runs out of time (seconds)", 120.0f, 0, true);

// FI-73: master switch of the tension drill; false falls back to the FI-56 Run/Rest pull drill
// (the legacy root-only phrase always uses the pull path regardless).
CVariable<bool> FishingDrillStanzas("egs", "FishingDrillStanzas", "Fishing: action-stanza casts fight with the FI-73 tension drill; false keeps the Run/Rest pull drill", true, 0, true);

// FI-73/FI-80 FX impulses (msg.xml FISHING:BITE/CAST/STRIKE/DRILL/LANDED) go to the casting
// client only. Off sends no fishing impulse at all. FishingDrillImpulseTicks is the snapshot
// period on the 100 ms game tick; the minimum is 1, a 0 or negative value is rejected with a
// warning and treated as 1 (the client watchdog closes a drill window that stops getting
// snapshots, so a period of 0 would close a live fight).
CVariable<bool> FishingFightFx("egs", "FishingFightFx", "Fishing: send the FX impulses (bite, cast, strike, drill snapshots, landed) to the casting client", true, 0, true);
CVariable<sint32> FishingDrillImpulseTicks("egs", "FishingDrillImpulseTicks", "Fishing: ticks between FISHING:DRILL FX snapshots (minimum 1; 0 or below is rejected and treated as 1)", 5, 0, true);

namespace {
// Upper bound on every CVar-derived timer: 100000 s = 1'000'000 ticks. A mistyped value like
// FishingFightWindow 1e9 can then no longer overflow the derived sums (drillBudget, end cycles).
// The inverted comparison also turns NaN into 0 instead of an undefined cast.
TGameCycle ticksFromSeconds(float seconds)
{
	if (!(seconds > 0.0f))
		return 0;
	if (seconds > 100000.0f)
		return 1000000;
	return (TGameCycle)(seconds * 10.0f + 0.5f);
}

// Clamp helpers for the fishing CVars (CVariable itself has no bounds concept).
sint32 clampedSint(sint32 value, sint32 lo, sint32 hi)
{
	return std::min(std::max(value, lo), hi);
}

// NaN takes the lower bound so a broken CVar never leaks into a cast (as clampProfileFactor does).
float clampedFloat(float value, float lo, float hi)
{
	if (!(value == value))
		return lo;
	return std::min(std::max(value, lo), hi);
}

// Warn and clamp one graded brick value to lo..hi (out-of-range sheet data). NaN takes lo.
sint32 clampedBrickValue(const CStaticBrick &brick, const char *paramName, sint32 value, sint32 lo, sint32 hi)
{
	if (value >= lo && value <= hi)
		return value;
	nlwarning("<CFishingPhrase::build> brick %s %s %d out of range (%d..%d), clamped",
	    brick.SheetId.toString().c_str(), paramName, value, lo, hi);
	return std::min(std::max(value, lo), hi);
}

float clampedBrickFactor(const CStaticBrick &brick, const char *paramName, float value, float lo, float hi)
{
	if (value >= lo && value <= hi)
		return value;
	nlwarning("<CFishingPhrase::build> brick %s %s %.3f out of range (%.2f..%.2f), clamped",
	    brick.SheetId.toString().c_str(), paramName, (double)value, (double)lo, (double)hi);
	return value >= lo ? hi : lo; // NaN and values below lo take lo
}

// Forage extraction level encoding reused by fishing (cast and drill reel cycle): skill
// 0..250 maps to level 1..15; the client scales the extraction trail with it.
uint8 extractionLevel(sint32 skillValue)
{
	return (uint8)(std::min((sint32)(skillValue * 15 / 250), (sint32)14) + 1);
}

// The bite impulse of msg.xml (FISHING:BITE): the spot position in millimetres, so that the client
// plays the ripple where the fish took the bait. A client whose msg.xml has no FISHING branch logs
// one "no valid sequence found" per bite and does nothing else.
void sendBiteFx(const CCharacter *player, const CFishingSpot *spot)
{
	if (player == NULL || spot == NULL || !FishingFightFx.get())
		return;

	CBitMemStream bms;
	if (!GenericMsgManager.pushNameToStream("FISHING:BITE", bms))
	{
		nlwarning("<CFishingPhrase::onSessionEvent> msg name FISHING:BITE not found");
		return;
	}
	sint32 x = (sint32)(spot->pos().x * 1000.0f);
	sint32 y = (sint32)(spot->pos().y * 1000.0f);
	bms.serial(x);
	bms.serial(y);

	CEntityId id = player->getId();
	NLNET::CMessage msgout("IMPULSION_ID");
	msgout.serial(id);
	msgout.serialBufferWithSize((uint8 *)bms.buffer(), bms.length());
	NLNET::CUnifiedNetwork::getInstance()->send(NLNET::TServiceId(id.getDynamicId()), msgout);
}

// FI-73: send a fully built fishing FX impulse stream (name already pushed, fields serialized
// with bit serial like msg.xml defines them). The IMPULSION_ID message routes by entity id, so
// only the casting client receives it (owner-only); nothing goes out while FishingFightFx is off.
void sendFishingFx(const CCharacter *player, const CBitMemStream &bms)
{
	if (player == NULL || !FishingFightFx.get())
		return;

	CEntityId id = player->getId();
	NLNET::CMessage msgout("IMPULSION_ID");
	msgout.serial(id);
	msgout.serialBufferWithSize((uint8 *)bms.buffer(), bms.length());
	NLNET::CUnifiedNetwork::getInstance()->send(NLNET::TServiceId(id.getDynamicId()), msgout);
}

// Stage-4 modifier list keys (FishingBite*Modifiers CVars), lower case as the lookup matches
// case-insensitively. A value outside the known enum range maps to a name no list entry uses.
const char *seasonName(EGSPD::CSeason::TSeason season)
{
	switch (season)
	{
	case EGSPD::CSeason::Spring:
		return "spring";
	case EGSPD::CSeason::Summer:
		return "summer";
	case EGSPD::CSeason::Autumn:
		return "autumn";
	case EGSPD::CSeason::Winter:
		return "winter";
	default:
		return "unknown";
	}
}

const char *dayCycleName(CRyzomTime::ETimeOfDay timeOfDay)
{
	switch (timeOfDay)
	{
	case CRyzomTime::dawn:
		return "dawn";
	case CRyzomTime::day:
		return "day";
	case CRyzomTime::evening:
		return "evening";
	case CRyzomTime::nightfall:
		return "nightfall";
	case CRyzomTime::night:
		return "night";
	default:
		return "unknown";
	}
}

const char *weatherName(CRyzomTime::EWeather weather)
{
	switch (weather)
	{
	case CRyzomTime::best:
		return "best";
	case CRyzomTime::good:
		return "good";
	case CRyzomTime::bad:
		return "bad";
	case CRyzomTime::worst:
		return "worst";
	default:
		return "unknown";
	}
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

FISHING::SConfig buildSessionConfig(const FISHING::SMethodProfile &profile)
{
	FISHING::SConfig config;
	// FI-58: the method window factor scales the bite strike window and the drill fight window.
	config.StrikeWindow = FISHING::scaleByMethodFactor(ticksFromSeconds(FishingStrikeWindow.get()), profile.WindowFactor);
	config.StrikeSlack = ticksFromSeconds(FishingStrikeSlack.get());
	config.MaxDuration = ticksFromSeconds(FishingMaxDuration.get());

	// Upper bounds (FI-52): the pulls and misses feed the 32-bit drillBudget and timer sums.
	config.FightPulls = clampedSint(FishingFightPulls.get(), 0, 100);
	config.FightWindow = FISHING::scaleByMethodFactor(ticksFromSeconds(FishingFightWindow.get()), profile.WindowFactor);
	config.FightSlack = ticksFromSeconds(FishingStrikeSlack.get()); // the slack is a network property
	config.FightRestDelay = ticksFromSeconds(FishingFightRestDelay.get());
	config.FightMaxMissed = clampedSint(FishingFightMaxMissed.get(), 0, 100);
	config.FightRecovery = clampedSint(FishingFightRecovery.get(), 0, 250);
	config.FightWear = clampedFloat(FishingFightRodWearPerPull.get(), 0.0f, 250.0f);

	// FI-73: tension drill values for the action-stanza drill (the legacy pull drill ignores them).
	config.DrillTensionStart = clampedFloat(FishingDrillTensionStart.get(), 0.0f, 100.0f);
	config.DrillDartTicks = ticksFromSeconds(FishingDrillDartSeconds.get());
	config.DrillRunRate = clampedFloat(FishingDrillRunRate.get(), 0.0f, 100.0f);
	config.DrillSulkRate = clampedFloat(FishingDrillSulkRate.get(), 0.0f, 100.0f);
	config.DrillTiredRate = clampedFloat(FishingDrillTiredPerSecond.get(), 0.0f, 100.0f);
	config.DrillTiredEnough = clampedFloat(FishingDrillTiredEnough.get(), 1.0f, 100.0f);
	config.DrillGreenHalfWidth = clampedFloat(FishingDrillGreenStart.get(), 0.0f, 100.0f);
	config.DrillSnapTension = clampedSint(FishingDrillSnapTension.get(), 1, 100);
	config.DrillSlackTension = clampedSint(FishingDrillSlackTension.get(), 0, 100);
	config.DrillSlackGrace = ticksFromSeconds(FishingDrillSlackGrace.get());
	// FI-90: one short stroke bar per accepted click, hard drill deadline; CVars clamp in seconds.
	config.DrillActionTicks = ticksFromSeconds(clampedFloat(FishingDrillActionSeconds.get(), 0.2f, 10.0f));
	config.DrillTimeLimitTicks = ticksFromSeconds(clampedFloat(FishingDrillTimeLimitSeconds.get(), 10.0f, 600.0f));
	return config;
}

// Fight shape of one fish species (Mapping.md, section 4: pull count, window, misses, XP bonus).
// FI-123 adds WeightGrams: the species title size source in grams, 0 when the entry carries none.
struct SFightProfile
{
	sint32 Pulls;
	NLMISC::TGameCycle Window;
	sint32 MaxMissed;
	float XpFactor;
	uint32 WeightGrams;
};

// Default fight profile from the CVars; a species entry in FishingFightProfiles overrides it.
SFightProfile defaultFightProfile()
{
	SFightProfile profile;
	profile.Pulls = clampedSint(FishingFightPulls.get(), 0, 100);
	profile.Window = ticksFromSeconds(FishingFightWindow.get());
	profile.MaxMissed = clampedSint(FishingFightMaxMissed.get(), 0, 100);
	profile.XpFactor = clampedFloat(FishingFightXPFactor.get(), 0.0f, 1000.0f);
	profile.WeightGrams = 0; // no CVar carries a species size: the title falls back to the sheet
	return profile;
}

// Per-species override lookup in 'sheet:pulls:windowSeconds:maxMissed:xpFactor[:weightGrams]'
// entries separated by ';' (FISHING::parseFightProfileEntry parses and clamps the fields).
// Malformed entries are skipped with a warning; an empty list means "all defaults".
bool fightProfileForSheet(const string &list, const CSheetId &sheet, SFightProfile &out)
{
	if (list.empty() || sheet == CSheetId::Unknown)
		return false;

	istringstream iss(list);
	string token;
	while (std::getline(iss, token, ';'))
	{
		if (token.find_first_not_of(" \t") == string::npos)
			continue; // a blank separator is not an entry

		FISHING::SFightProfileEntry parsed;
		if (!FISHING::parseFightProfileEntry(token, parsed))
		{
			nlwarning("<CFishingPhrase> FishingFightProfiles entry '%s' is malformed (want "
			          "sheet:pulls:window:maxMissed:xp[:weightGrams])",
			    token.c_str());
			continue;
		}
		if (CSheetId(parsed.Sheet) != sheet)
			continue;

		out.Pulls = parsed.Pulls;
		out.Window = parsed.Window;
		out.MaxMissed = parsed.MaxMissed;
		out.XpFactor = parsed.XpFactor;
		out.WeightGrams = parsed.WeightGrams; // FI-123: the title size source of this species
		return true;
	}
	return false;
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
}

namespace FISHING {
bool isAcceptableRod(const CGameItemPtr &item)
{
	if (item == 0)
		return false;
	const CSheetId sheet = item->getSheetId();
	if (sheetInList(FishingRodSheets.get(), sheet))
		return true;
	const CStaticItem *staticItem = CSheets::getForm(sheet);
	return staticItem && staticItem->Family == ITEMFAMILY::HARVEST_TOOL && staticItem->Skill == SKILLS::SFI;
}

bool isAcceptableBait(const CGameItemPtr &item)
{
	if (item == 0 || item->getStackSize() == 0)
		return false;
	const CSheetId sheet = item->getSheetId();
	if (sheetInList(FishingBaitSheets.get(), sheet))
		return true;
	// FI-48: a raw material is bait only when its mp family is on the FishingBaitFamilies allowlist.
	// Wood, bark, amber, blood, dried or dead variants and any unknown family are refused.
	const CStaticItem *staticItem = CSheets::getForm(sheet);
	if (staticItem == 0 || staticItem->Family != ITEMFAMILY::RAW_MATERIAL || staticItem->Mp == 0)
		return false;
	return FISHING::mpFamilyAllowed(FishingBaitFamilies.get(), (uint32)staticItem->Mp->Family);
}

bool isAcceptableChum(const CGameItemPtr &item)
{
	// FI-57: same shape as the bait rule but its own allowlist (bait families plus blood): a raw
	// material is chum only when its mp family is on the FishingChumFamilies allowlist.
	if (item == 0 || item->getStackSize() == 0)
		return false;
	const CStaticItem *staticItem = CSheets::getForm(item->getSheetId());
	if (staticItem == 0 || staticItem->Family != ITEMFAMILY::RAW_MATERIAL || staticItem->Mp == 0)
		return false;
	return FISHING::mpFamilyAllowed(FishingChumFamilies.get(), (uint32)staticItem->Mp->Family);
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
    , _Legacy(false)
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
    , _BaitQualityAtCast(0)
    , _ChumExecuted(false)
    , _SpotSessionRegistered(false)
    , _DrillStarted(false)
    , _PendingReelStrokeCycle(0)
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
	_FocusCost = FishingFocusCost.get();
	_SpotRowId = TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW);
	_UsedSkill = SKILLS::SFI;
	_SkillValue = 0;
	_DeltaLvlAction = 0;
	_LootSetId = CSheetId::Unknown;
	_XpFactorForCatch = FishingXPFactor.get();
	_DrillStarted = false;
	_PendingReelStrokeCycle = 0;
	_ChumPowerAtCast = 0;
	_BaitQualityAtCast = 0;
	_ChumExecuted = false;
	_Action = FISHING::ActionCast;
	_ActionParams = FISHING::SActionParams();
	_Legacy = false;
	_HasBand = false;
	_BandMin = 1;
	_BandMax = 250;
	_FocusDrainStartCycle = 0;
	_FocusDrained = 0;
	_FocusDrainTarget = 0;
	_Method = FISHING::MethodFloat;
	_MethodProfile = FISHING::SMethodProfile();
	// FI-73: drill impulse and STA weight-factor state belong to one clicked stanza / one fight.
	_FightFishSheet = NLMISC::CSheetId::Unknown;
	_FightWeightGrams = 0;
	_StaWeightFactor = 0.0f;
	_StaWeightConst = 0;
	_LastDrillImpulseCycle = 0;
}

/*
 * Map the root brick family to the fishing action and its cast method. Returns false for a
 * root the fishing phrase does not own. A root-only BFIA keeps the legacy re-click path.
 */
bool CFishingPhrase::resolveRootAction(const CStaticBrick &root, bool singleBrick)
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

	// Root-only BFIA (old abfia01 without mandatory/credit) keeps the legacy re-click path.
	_Legacy = (root.Family == BRICK_FAMILIES::BFIA && singleBrick
	    && root.MandatoryFamilies.empty() && root.CreditFamilies.empty());

	// FI-58: the BFIA root index selects Float/Bottom/Lure; a legacy root-only phrase stays
	// neutral (Float) and any invalid index falls back to Float inside methodFromRootIndex().
	if (root.Family == BRICK_FAMILIES::BFIA)
	{
		_Method = FISHING::methodFromRootIndex(root.IndexInFamily);
		if (_Legacy)
			_Method = FISHING::MethodFloat;
		else
			_MethodProfile = FISHING::lookupMethodProfile(FishingMethodProfiles.get(), _Method);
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
				focusFromBricks += ((CSBrickParamFocus *)param)->Focus;
				break;
			case TBrickParam::STA:
				_ActionParams.StaminaCost += (sint32)((CSBrickParamSta *)param)->Sta;
				break;
			case TBrickParam::STA_WEIGHT_FACTOR: {
				// FI-73: BFCA standard credit: cost = factor * rod weight (mm) + const, applied
				// per accepted drill action in effectiveStaminaCost().
				const CSBrickParamStaWeightFactor *p = (const CSBrickParamStaWeightFactor *)param;
				_StaWeightFactor += std::max(p->StaFactor, 0.0f);
				_StaWeightConst += p->StaConst;
				break;
			}
			case TBrickParam::FI_QUALITY: {
				// FI-73 quality ladder: cast Q 10..250 in 10-step bands (10..20 .. 240..250).
				const sint32 bandMax = clampedBrickValue(brick, "FI_QUALITY", ((CSBrickParamFishingQuality *)param)->Quality, 10, 250);
				_HasBand = true;
				_BandMax = bandMax;
				_BandMin = (sint32)FISHING::bandMinForQualityMax(bandMax);
				break;
			}
			case TBrickParam::FI_STRIKE_WINDOW:
				_ActionParams.StrikeWindowFactor = clampedBrickFactor(brick, "FI_STRIKE_WINDOW", ((CSBrickParamFishingStrikeWindow *)param)->Factor, 0.65f, 1.5f);
				break;
			case TBrickParam::FI_STRIKE_QUALITY:
				// FI-73: the strike bonus is 0..30 quality points on the ladder.
				_ActionParams.StrikeQuality = clampedBrickValue(brick, "FI_STRIKE_QUALITY", ((CSBrickParamFishingStrikeQuality *)param)->Quality, 0, 30);
				break;
			case TBrickParam::FI_REEL:
				// FI-73: reel stroke tension step 1..25 (10-step drill ladder).
				_ActionParams.ReelProgress = clampedBrickValue(brick, "FI_REEL", ((CSBrickParamFishingReel *)param)->Progress, 1, 25);
				break;
			case TBrickParam::FI_GIVE:
				_ActionParams.GiveProgress = clampedBrickValue(brick, "FI_GIVE", ((CSBrickParamFishingGive *)param)->Progress, 1, 25);
				break;
			case TBrickParam::FI_CHUM:
				// FI-73: chum grade 1..25 adds 10 quality points per step above 1.
				_ActionParams.ChumGrade = clampedBrickValue(brick, "FI_CHUM", ((CSBrickParamFishingChum *)param)->Grade, 1, 25);
				break;
			default:
				break;
			}
		}
	}

	// FI-110: FOCUS credits are paid only by Cast and Chum; Strike/Reel/Give dispatch through
	// the clicked phrase and discard _FocusCost. Warn once per brick sheet, not once per click.
	if (focusFromBricks > 0 && !_Legacy && _Action != FISHING::ActionCast && _Action != FISHING::ActionChum)
	{
		const CSheetId firstSheet = bricks.front()->SheetId;
		static std::set<CSheetId> warnedSheets;
		if (warnedSheets.insert(firstSheet).second)
			nlwarning("<CFishingPhrase::collectBricks> stanza %s carries FOCUS %d on a non-cast action; FOCUS is paid only by Cast and Chum and is ignored here",
			    firstSheet.toString().c_str(), focusFromBricks);
	}

	if (_ActionParams.StaminaCost < 0)
		_ActionParams.StaminaCost = 0;
	if (_Legacy)
		_FocusCost = FishingFocusCost.get() + std::max(focusFromBricks, (sint32)0);
	else
		_FocusCost = focusFromBricks > 0 ? focusFromBricks : FishingFocusCost.get();
	if (_FocusCost < 0)
		_FocusCost = 0;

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
	if (_Legacy && running->_Legacy)
	{
		running->onPlayerAction(FISHING::ActionStrike, _ActionParams, CTickEventHandler::getGameCycle());
		return true;
	}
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
 * regional skill branch (FI-59, AEM node like forage; an unresolved branch falls back to SFI).
 * A missing spot is reported in validate(); build must still succeed for the client to get the
 * system message instead of a silent rejection.
 */
void CFishingPhrase::resolveIdleTarget()
{
	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (player == NULL)
		return;
	_SpotRowId = player->getTargetDataSetRow();
	_UsedSkill = SKILLS::SFI;
	const CFishingSpot *targetSpot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (targetSpot)
	{
		_UsedSkill = FISHING::regionSkill(targetSpot->region());
		if (_UsedSkill == SKILLS::SFI)
			nlwarning("<CFishingPhrase::build> spot E%u has invalid region %d, using SFI", _SpotRowId.getIndex(), (sint32)targetSpot->region());
	}
	const sint32 skillValue = player->getSkillValue(_UsedSkill);
	_SkillValue = (uint8)std::min(std::max(skillValue, (sint32)0), (sint32)250);
	_DeltaLvlAction = 0;
}

/*
 * Build the phrase from the bricks and the player's current target.
 * FI-56: validate grammar, parse Sabrina balance with SabrinaRelativeValue, sum FOCUS/STA credits
 * and collect the graded FI_* effect params. The root family picks the fishing action. An active
 * session receives the clicked stanza's action (legacy root-only BFIA keeps the re-click strike
 * path); idle builds a Cast or a Chum (FI-57).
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

	if (!resolveRootAction(*bricks.front(), bricks.size() == 1))
		return false;
	if (!collectBricks(bricks))
		return false;

	if (buildToExecute)
	{
		if (dispatchRunningAction())
			return false;
		if (_Action != FISHING::ActionCast && _Action != FISHING::ActionChum)
			return false; // idle builds a Cast (session) or a Chum (spot buff, FI-57); the other roots need a running session
		resolveIdleTarget();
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

	// FI-107: a non-cyclic fishing phrase never renews. If the framework reaches its execution
	// deadline while the session is still active, resolve the normal expiry outcome here instead
	// of running the idle cast checks (the bait is already consumed). Returning false makes the
	// framework call stop()/cleanup(), which releases the spot registration, bar and behaviour.
	if (_ExecutionEndDate != 0 && _Session.isActive())
	{
		CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
		onSessionEvent(FISHING::SEvent(FISHING::EventOutcome, FISHING::OutcomeExpired), player, spot);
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

	const CEntityState &state = player->getState();
	const CVector2f playerPos((float)state.X / 1000.0f, (float)state.Y / 1000.0f);
	if (!spot->isInRange(playerPos, FishingRange.get()))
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
 * Execute the phrase: consume bait, start the session and the action timers. Legacy root-only
 * casts pay the upfront CVar focus; action-stanza casts drain the BFIAC FOCUS budget while
 * Waiting and refund a share on a landed catch (FI-56).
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

	// Consume one bait from the left hand. FI-63: capture its quality at cast time for the
	// catch quality bias before the item (or the last one of the stack) goes away.
	CGameItemPtr bait = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	_BaitQualityAtCast = (bait != 0) ? bait->quality() : (uint16)0;
	if (bait != 0)
	{
		if (bait->getStackSize() > 1)
			bait->setStackSize(bait->getStackSize() - 1);
		else
			bait.deleteItem();
	}

	if (_Legacy)
	{
		// Legacy root-only cast: spend focus upfront like stage 1.
		SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
		if (focus.Current != 0)
		{
			focus.Current = focus.Current - _FocusCost;
			if (focus.Current < 0)
				focus.Current = 0;
		}
	}
	else
	{
		// Action-stanza cast: nothing is paid upfront; update() drains the budget during Waiting.
		_FocusDrainStartCycle = time;
		_FocusDrained = 0;
		_FocusDrainTarget = 0;
	}

	// FI-58: the method profile scales the rolled bite delay and the session windows.
	const float delayFactor = _Legacy ? 1.0f : _MethodProfile.BiteDelayFactor;
	TGameCycle minBite = FISHING::scaleByMethodFactor(ticksFromSeconds(FishingBiteMinDelay.get()), delayFactor);
	TGameCycle maxBite = FISHING::scaleByMethodFactor(ticksFromSeconds(FishingBiteMaxDelay.get()), delayFactor);
	if (maxBite < minBite)
		std::swap(minBite, maxBite);
	const TGameCycle biteDelay = minBite + ((maxBite > minBite) ? (TGameCycle)RandomGenerator.rand((uint32)(maxBite - minBite)) : 0);
	const FISHING::SMethodProfile profile = _Legacy ? FISHING::defaultMethodProfile(FISHING::MethodFloat) : _MethodProfile;
	FISHING::SConfig config = buildSessionConfig(profile);
	config.DrillStanzas = !_Legacy && FishingDrillStanzas.get();
	config.FightDartSeed = RandomGenerator.rand(); // FI-73: dart rolls of this session start here

	// A cast is not a catch: roll whether a fish takes the bait. The cast still takes the full
	// wait either way, so the player cannot tell a poor roll from an empty spot by timing alone.
	const CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	// FI-57: capture the spot chum at cast time; the bite and quality bonus of this cast stay
	// fixed even if the spot buff expires mid-fight.
	_ChumPowerAtCast = (spot != NULL) ? spot->chumPower(time) : 0;
	float biteRollChance = 0.0f;
	bool biteWillCome = false;
	if (spot != NULL)
	{
		biteRollChance = biteChance(*spot, player);
		biteWillCome = RandomGenerator.frand(1.0) < biteRollChance;
	}

	// FI-56: roll the spot loot set at cast time for every cast; the fish that fights is the fish
	// that lands and the cast band applies to its quality.
	const CStaticLootSet *lootSet = (spot != NULL) ? rollSpotLootSet(spot, _LootSetId) : NULL;
	if (lootSet == NULL)
		_LootSetId = CSheetId::Unknown;

	// Drill armed: the rolled species profile decides the fight shape (FishingFightProfiles stays
	// valid; FightPulls is the step count in both the legacy and the action-stanza drill).
	if (biteWillCome)
	{
		if (lootSet != NULL)
		{
			const CSheetId fishSheet = firstFishSheet(*lootSet);
			// FI-73: the species of the fight drives the DRILL and LANDED title class.
			_FightFishSheet = fishSheet;
			SFightProfile profile = defaultFightProfile();
			fightProfileForSheet(FishingFightProfiles.get(), fishSheet, profile);
			config.FightPulls = profile.Pulls; // 0 lands this species at once (an easy fish)
			config.FightWindow = profile.Window;
			config.FightMaxMissed = profile.MaxMissed;
			_XpFactorForCatch = profile.XpFactor;
			_FightWeightGrams = profile.WeightGrams; // FI-123: title size source of this species
		}
		else
		{
			// Broken loot data: keep the stage-1 shape, the landing reports it like a missed bite.
			_LootSetId = CSheetId::Unknown;
			config.FightPulls = 0;
		}
	}

	_Session.begin(config, time, biteDelay, biteWillCome);
	nlinfo("FI-105: cast bite roll chance %.2f bite %u, bite delay %u ticks", (double)biteRollChance, biteWillCome ? 1u : 0u, (uint32)biteDelay);

	// FI-64: count this session on the target spot so the active spot rotation keeps the spot
	// published until cleanup() releases it (mid-cast a rotation must never rotate it out).
	CFishingSpotManager::getInstance()->registerFishingSession(_SpotRowId);
	_SpotSessionRegistered = true;

	// Keep the phrase alive until the session finishes; update() ends it earlier. The drill needs
	// its full answer budget on top of the wait, or the phrase would stop mid-fight. FI-107: include
	// the drill hard deadline too, so the phrase deadline stays strictly after the session expiry
	// and the validate() guard is only a last-resort safety net.
	const NLMISC::TGameCycle drillBudget = std::max(FISHING::fightBudgetTicks(config), config.DrillTimeLimitTicks);
	NLMISC::TGameCycle waitBudget = FISHING::saturatingTickAdd(biteDelay, config.StrikeWindow);
	waitBudget = FISHING::saturatingTickAdd(waitBudget, config.StrikeSlack);
	waitBudget = FISHING::saturatingTickAdd(waitBudget, 1);
	const NLMISC::TGameCycle sessionBudget = FISHING::saturatingTickAdd(waitBudget, drillBudget);
	_ExecutionEndDate = FISHING::saturatingTickAdd(FISHING::saturatingTickAdd(time, std::max(config.MaxDuration, sessionBudget)), 10);

	// FI-71: the action bar shows the expected end of the cast, not the phrase keep-alive: a
	// no-bite cast ends at the rolled bite cycle, a bite cast at the strike window end plus slack.
	// The drill rearms the bar on entry (onSessionEvent); the hard session cap stays unchanged.
	_FightConfig = config;
	// The bar must not reveal the rolled bite delay: fixed length from the maximum bite delay
	// plus strike window and slack, so every cast ends at the same time and the bite stays
	// random. The session budget still uses the rolled delay so the phrase keeps alive exactly
	// long enough.
	NLMISC::TGameCycle barEnd = FISHING::saturatingTickAdd(time, maxBite + config.StrikeWindow + config.StrikeSlack + 1);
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
 * FI_CHUM grade step, clamped 1..250 and capped at FishingChumMax.
 */
uint16 CFishingPhrase::chumPowerForItem(const CGameItemPtr &item) const
{
	const uint16 quality = (item != 0) ? item->quality() : (uint16)0;
	const uint16 power = FISHING::chumPowerFor(quality, _ActionParams.ChumGrade);
	const sint32 chumMax = std::min(std::max(FishingChumMax.get(), (sint32)1), (sint32)250);
	return (uint16)std::min((sint32)power, chumMax);
}

/*
 * FI-57: run a chum click. Apply the spot buff first (so a race with another player that lost
 * against the validate() check costs no item), then consume one chum unit and the FOCUS credit,
 * play the brief forage search animation and report FISHING_CHUMMED.
 */
void CFishingPhrase::executeChum(CCharacter *player)
{
	CFishingSpot *spot = CFishingSpotManager::getInstance()->getSpot(_SpotRowId);
	if (spot == NULL)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_SPOT");
		return;
	}

	const TGameCycle now = CTickEventHandler::getGameCycle();
	CGameItemPtr chum = player->getItem(INVENTORIES::handling, INVENTORIES::left);
	const uint16 power = chumPowerForItem(chum);
	const TGameCycle duration = ticksFromSeconds(FishingChumDurationSeconds.get());
	if (!spot->applyChum(power, duration, now))
	{
		// An equal or stronger chum became active since validate(): refuse without consuming.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CHUM_ACTIVE");
		return;
	}

	// Consume one chum unit from the left hand.
	if (chum != 0)
	{
		if (chum->getStackSize() > 1)
			chum->setStackSize(chum->getStackSize() - 1);
		else
			chum.deleteItem();
	}

	// Chum pays its FOCUS credit upfront: there is no waiting drain for a buff action.
	SCharacteristicsAndScores &focus = player->getScores()._PhysicalScores[SCORES::focus];
	if (focus.Current != 0)
	{
		focus.Current = focus.Current - _FocusCost;
		if (focus.Current < 0)
			focus.Current = 0;
	}

	// FI-83: brief forage search (prospecting) pose so the click is visible without the rod
	// EXTRACTING animation; update() ends the phrase after it. The prospection fields stay
	// zero (the CBehaviour constructor clears Data) so the client FX has no range or level.
	_ChumExecuted = true;
	_ExecutionEndDate = FISHING::saturatingTickAdd(now, ticksFromSeconds(2.0f));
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
	const CEntityState &state = player->getState();
	const CVector2f playerPos((float)state.X / 1000.0f, (float)state.Y / 1000.0f);
	if (!spot->isInRange(playerPos, FishingRange.get() + 1.0f))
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
		// FI-57: a chum click has no session; the phrase stays alive for its brief action.
		return _ChumExecuted && now < _ExecutionEndDate;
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
	if (!_Legacy && _Session.phase() == FISHING::PhaseWaiting && drainCastFocus(player, now))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_REELED_IN");
		_Session.abort();
		return false;
	}

	const FISHING::SEvent event = _Session.update(now);
	if (event.Type != FISHING::EventNone)
		onSessionEvent(event, player, spot);

	// FI-73: periodic DRILL FX snapshot while the tension drill runs (entry and outcome snapshots
	// come from onSessionEvent). The period has a minimum of 1 tick: 0 would leave the window to
	// the client's no-snapshot watchdog and close a live fight (rejected with a warning).
	if (_Session.phase() == FISHING::PhaseDrill && _Session.usesActionStanzas())
	{
		sint32 period = FishingDrillImpulseTicks.get();
		if (period < 1)
		{
			static bool warned = false;
			if (!warned)
			{
				nlwarning("<CFishingPhrase::update> FishingDrillImpulseTicks %d rejected: minimum is 1 tick, using 1", period);
				warned = true;
			}
			period = 1;
		}
		if (_LastDrillImpulseCycle != 0 && now >= _LastDrillImpulseCycle + (TGameCycle)period)
			sendDrillImpulse(player, false);
	}

	return _Session.isActive();
}

bool CFishingPhrase::drainCastFocus(CCharacter *player, NLMISC::TGameCycle now)
{
	if (player == NULL || _Legacy || _FocusCost <= 0 || !_Session.isActive() || _Session.phase() != FISHING::PhaseWaiting)
		return false;

	// Drain only up to the bite cycle: a late tick that notices the bite must not keep draining.
	const NLMISC::TGameCycle until = std::min(now, _Session.biteCycle());
	if (until <= _FocusDrainStartCycle)
		return false;
	const NLMISC::TGameCycle elapsed = until - _FocusDrainStartCycle;
	const float drainSeconds = clampedFloat(FishingFocusDrainSeconds.get(), 0.1f, 100000.0f);
	// FI-58: Float 1.0, Bottom 1.25, Lure 1.5 (profile values are clamped on read).
	const float methodFactor = _Legacy ? 1.0f : _MethodProfile.FocusDrainFactor;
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
 * session still applies the phase penalty (spook in Bite, strain in Drill).
 */
void CFishingPhrase::announceWrongStanza(FISHING::EAction action, FISHING::EPhase phase, bool actionStanzas) const
{
	if (!actionStanzas)
		return;
	if (phase == FISHING::PhaseBite)
	{
		if (action != FISHING::ActionStrike && action != FISHING::ActionCast && action != FISHING::ActionChum)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_WRONG_ACTION");
	}
	else if (phase == FISHING::PhaseDrill)
	{
		// FI-73 tension drill: Reel and Give answer, anything else is wrong. The legacy pull drill
		// expects the Strike click; Give and Reel there are wrong too.
		const bool wrong = actionStanzas
		    ? (action != FISHING::ActionReel && action != FISHING::ActionGive)
		    : (action != FISHING::ActionStrike);
		if (wrong)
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
	sta.Current = std::max(sta.Current - staminaCost, (sint32)0);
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
	sint32 cost = std::max(params.StaminaCost, (sint32)0);
	if (rod != 0 && _StaWeightFactor > 0.0f)
		cost += (sint32)(_StaWeightFactor * (float)rod->weight() / 1000.0f);
	cost += (sint32)_StaWeightConst;
	return std::max(cost, (sint32)0);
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
	if (!GenericMsgManager.pushNameToStream("FISHING:CAST", bms))
	{
		nlwarning("<CFishingPhrase::sendCastFx> msg name FISHING:CAST not found");
		return;
	}
	sint32 x = (sint32)(spot->pos().x * 1000.0f);
	sint32 y = (sint32)(spot->pos().y * 1000.0f);
	bms.serial(x);
	bms.serial(y);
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
	if (!GenericMsgManager.pushNameToStream("FISHING:STRIKE", bms))
	{
		nlwarning("<CFishingPhrase::sendStrikeFx> msg name FISHING:STRIKE not found");
		return;
	}
	sint32 x = (sint32)(spot->pos().x * 1000.0f);
	sint32 y = (sint32)(spot->pos().y * 1000.0f);
	bms.serial(x);
	bms.serial(y);
	bms.serial(outcome);
	sendFishingFx(player, bms);
}

/*
 * FI-73: msg.xml FISHING:DRILL snapshot - tension, tiredness and the green band edges as x10
 * (0..1000), state flags (bit0 tired enough, bit1 dart running shore side, bit2 dart sulking sea
 * side, bit3 snap warning, bit4 fight ended without a catch) and the fish title class.
 * 'finalSnapshot' sends the last state when the fight ends; 'fightEndedWithoutCatch' marks a
 * final snapshot of a lost fight (snap, slack, timeout), so the client closes its drill window
 * at once instead of waiting for the no-snapshot watchdog. Otherwise it stamps
 * _LastDrillImpulseCycle for the update() cadence.
 */
void CFishingPhrase::sendDrillImpulse(CCharacter *player, bool finalSnapshot, bool fightEndedWithoutCatch)
{
	if (player == NULL || !_Session.usesActionStanzas())
		return;

	CBitMemStream bms;
	if (!GenericMsgManager.pushNameToStream("FISHING:DRILL", bms))
	{
		nlwarning("<CFishingPhrase::sendDrillImpulse> msg name FISHING:DRILL not found");
		return;
	}

	float lo = 0.0f;
	float hi = 0.0f;
	_Session.greenBand(lo, hi);
	uint16 tension = (uint16)std::min(std::max(_Session.tension() * 10.0f, 0.0f), 1000.0f);
	uint16 tiredness = (uint16)std::min(std::max(_Session.tiredness() * 10.0f, 0.0f), 1000.0f);
	uint16 greenLo = (uint16)std::min(std::max(lo * 10.0f, 0.0f), 1000.0f);
	uint16 greenHi = (uint16)std::min(std::max(hi * 10.0f, 0.0f), 1000.0f);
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
	uint8 titleClass = titleClassForCatch(_FightFishSheet);
	// FI-90: tenths of a second left on the drill deadline; drillTimeLeftDs saturates at 6000,
	// which stands for a drill without a limit (msg.xml FISHING:DRILL, client agrees on 6000).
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
void CFishingPhrase::sendLandedFx(CCharacter *player, const NLMISC::CSheetId &fishSheet, sint32 quality)
{
	if (player == NULL)
		return;

	CBitMemStream bms;
	if (!GenericMsgManager.pushNameToStream("FISHING:LANDED", bms))
	{
		nlwarning("<CFishingPhrase::sendLandedFx> msg name FISHING:LANDED not found");
		return;
	}
	uint16 q = (uint16)std::min(std::max(quality, (sint32)1), (sint32)250);
	uint8 titleClass = titleClassForCatch(fishSheet);
	bms.serial(q);
	bms.serial(titleClass);
	sendFishingFx(player, bms);
}

/*
 * FI-73: fish title class 0..8 for the FX impulses (the client shows it as 'size x behaviour').
 * FI-123: the size class comes from the species profile weight in grams of the armed fight
 * (FishingFightProfiles weightGrams), falling back to the fish sheet weight when the species entry
 * carries none (< 200 g small, 200..399 g medium, >= 400 g big); the behaviour class comes from the
 * species fight window in ticks (a tight window is a quick fish). Both mappings are the pure
 * FISHING::titleSizeForWeightGrams / FISHING::titleBehaviourForWindowTicks helpers.
 */
uint8 CFishingPhrase::titleClassForCatch(const NLMISC::CSheetId &fishSheet) const
{
	uint32 weightGrams = _FightWeightGrams;
	if (weightGrams == 0)
	{
		const CStaticItem *form = (fishSheet != NLMISC::CSheetId::Unknown) ? CSheets::getForm(fishSheet) : NULL;
		if (form != NULL && form->Weight > 0)
			weightGrams = (uint32)form->Weight;
	}
	return FISHING::fishTitleClass(weightGrams, _FightConfig.FightWindow);
}

/*
 * FI-71: rearm the action bar on the first drill event, legacy pull drill only. The cast bar
 * ends at the wait-phase expected end; a fight would keep that bar full while the player answers
 * pulls. The bar restarts with the expected fight duration (fightBarEstimateTicks, clamped at the
 * worst-case budget). Later drill window events must not reset it: _DrillStarted is already set,
 * so the bar keeps running from its drill-entry start. The FI-90 tension drill instead arms a
 * short bar per stroke in onPlayerAction() and stays idle between strokes.
 */
void CFishingPhrase::rearmFightBar(CCharacter *player)
{
	if (player == NULL || _DrillStarted || _Session.phase() != FISHING::PhaseDrill || _Session.usesActionStanzas())
		return;
	const NLMISC::TGameCycle estimate = FISHING::fightBarEstimateTicks(_FightConfig, _Session.fishStamina());
	if (estimate == 0)
		return;
	const NLMISC::TGameCycle now = CTickEventHandler::getGameCycle();
	player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, FISHING::saturatingTickAdd(now, estimate));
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
 * A fishing action arrived on the server tick 'now'. The pure session validates timing, phase and
 * Run/Rest step; the phrase spends STA and rod wear for accepted actions, sends the wrong-action
 * and stamina messages and maps the session events to messages, loot and progression.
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
	const bool actionStanzas = _Session.usesActionStanzas();
	announceWrongStanza(action, phase, actionStanzas);

	// Nominal valid actions pay the clicked stanza's STA credit only when accepted; stamina
	// refusal gives no progress and does not toggle the drill window. Only the Waiting-cancel
	// Reel is free. FI-73: the STA_WEIGHT_FACTOR credit adds the rod-weight term.
	const bool nominal = FISHING::isNominalAction(action, phase, actionStanzas);
	const CGameItemPtr rod = (player != NULL) ? player->getItem(INVENTORIES::handling, INVENTORIES::right) : CGameItemPtr(0);
	const sint32 staminaCost = nominal ? effectiveStaminaCost(params, rod) : 0;
	bool staminaAvailable = true;
	if (staminaCost > 0)
	{
		if (player == NULL)
			staminaAvailable = false;
		else
			staminaAvailable = player->getScores()._PhysicalScores[SCORES::stamina].Current >= staminaCost;
	}
	FISHING::SActionParams effective = params;
	effective.StaminaAvailable = staminaAvailable;

	const sint32 pullsBefore = _Session.pullsDone();
	const FISHING::SEvent event = _Session.onAction(action, effective, now);
	const bool pullAccepted = _Session.pullsDone() > pullsBefore;
	const bool drillStarted = (event.Type == FISHING::EventDrillPullStarted || event.Type == FISHING::EventDrillDartChanged);
	const bool landedFromStrike = (action == FISHING::ActionStrike && phase == FISHING::PhaseBite
	    && event.Type == FISHING::EventStrikeResult && event.Outcome == FISHING::OutcomeLanded);
	// FI-80: the accepted strike sets the hook (drill opens or the fish lands at once); a spook
	// outcome is sent from onSessionEvent so that an expired bite window is covered as well.
	const bool strikeHooked = action == FISHING::ActionStrike && phase == FISHING::PhaseBite
	    && (event.Type == FISHING::EventDrillPullStarted || event.Type == FISHING::EventDrillDartChanged || landedFromStrike);
	// FI-90 tension drill: an accepted Reel or Give click starts a short stroke bar; the session
	// reports EventDrillStrokeStarted and applies the tension step at the bar end. A click while
	// a bar runs is refused with no event, no STA and no state change.
	const bool strokeAccepted = actionStanzas && phase == FISHING::PhaseDrill && nominal && staminaAvailable
	    && event.Type == FISHING::EventDrillStrokeStarted && _Session.isActive();
	const bool accepted = pullAccepted || strokeAccepted || drillStarted || landedFromStrike;

	if (!staminaAvailable && nominal && event.Type == FISHING::EventNone)
	{
		// Timing was valid but the player could not pay: the session kept the window open.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_STAMINA");
		return event;
	}

	if (accepted)
		chargeStamina(player, staminaCost);

	// Rod wear only on an accepted Reel in the action-stanza drill (Give adds none); the legacy
	// re-click keeps its wear per answered pull.
	const bool wear = actionStanzas ? (action == FISHING::ActionReel && accepted) : pullAccepted;
	if (wear && player != NULL)
		wearFightRod(player);

	if (event.Type != FISHING::EventNone || pullAccepted)
	{
		if ((pullAccepted || strokeAccepted) && _Session.isActive())
		{
			sendReelStroke();
			// FI-90: the tension drill arms a short forage-like bar per stroke; the session
			// applies the tension step at its end. Idle between strokes.
			if (strokeAccepted && player != NULL)
				player->setCurrentAction(CLIENT_ACTION_TYPE::Forage, FISHING::saturatingTickAdd(now, _FightConfig.DrillActionTicks));
		}
		if (event.Type != FISHING::EventNone)
		{
			if (strikeHooked)
				sendStrikeFx(player, spot, StrikeOutcomeHooked);
			onSessionEvent(event, player, spot);
		}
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
	report.factor = clampedFloat(factor, 0.0f, 100.0f);
	report.Skill = _UsedSkill;
	_DeltaLvlAction = report.DeltaLvl;
	PROGRESSIONPVE::CCharacterProgressionPVE::getInstance()->actionReport(report, true, false);
	PROGRESSIONPVP::CCharacterProgressionPVP::getInstance()->reportAction(report);
}

/*
 * Map one session event to its chat message, loot grant or fight message. The drill prompts are
 * the only "UI" the fight has: chat flavor names the next stanza needed (FI-56).
 */
void CFishingPhrase::onSessionEvent(const FISHING::SEvent &event, CCharacter *player, CFishingSpot *spot)
{
	switch (event.Type)
	{
	case FISHING::EventBiteStarted:
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BITE");
		// FI-113: the bar gets the strike window as its remaining length, the chat line and the
		// ripple (FI-112) say the same moment.
		rearmBiteBar(player);
		sendBiteFx(player, spot);
		break;

	case FISHING::EventDrillPullStarted:
		rearmFightBar(player); // FI-71: only this first drill event rearms (guarded on _DrillStarted)
		_DrillStarted = true;
		// Legacy root-only drill: last stamina step tells the player the next pull lands the fish.
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, _Session.weakFish() ? "FISHING_FIGHT_WEAK" : "FISHING_FIGHT_PULL");
		break;

	case FISHING::EventDrillLineStrain:
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_LINE");
		break;

	case FISHING::EventDrillDartChanged:
		// FI-113: the bite bar ends at the strike deadline. In the action-stanza drill the
		// window stays idle between strokes, so clear the leftover bite bar once on entry;
		// later dart rolls must not cancel a running stroke bar.
		if (!_DrillStarted && _Session.usesActionStanzas() && player != NULL)
			player->clearCurrentAction();
		rearmFightBar(player); // FI-71: the fight gets its own bar (guarded on _DrillStarted)
		_DrillStarted = true;
		// FI-73 chat flavor names the stanza the dart needs: a fish running toward the rod side
		// raises the tension (Give), sulking toward the sea lowers it (Reel keeps the band).
		if (_Session.dart() == FISHING::DartShore)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_RUN");
		else if (_Session.dart() == FISHING::DartSea)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_TIRE");
		else
		{
			// FI-95 (FI-89 R2): a neutral dart needs no click - the advice is to hold the line
			// in the green. FIGHT_PULL's "Strike again!" is wrong in the stanza drill, so this
			// uses the new FISHING_FIGHT_HOLD key; until FI-81 stage 26 lands it the send is a
			// no-op and the client window cue already says "hold". FIGHT_PULL stays for legacy.
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_HOLD");
		}
		sendDrillImpulse(player, false);
		break;

	case FISHING::EventDrillTiredReached:
		_DrillStarted = true;
		// FI-95 (FI-89 R1): a tired fish lands on one accepted Reel and Strike is refused in
		// the stanza drill, so FIGHT_WEAK's "Strike now!" is the wrong cue here. FIGHT_TIRE
		// names the right stanza; FIGHT_WEAK stays for the legacy pull drill (EventDrillPullStarted).
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_TIRE");
		sendDrillImpulse(player, false);
		break;

	case FISHING::EventDrillStrokeCompleted:
		// FI-90: the stroke bar ended and the tension step applied; send the fresh snapshot.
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
		if (_Session.usesActionStanzas() && _DrillStarted)
		{
			const bool fightLost = event.Outcome == FISHING::OutcomeLost
			    || event.Outcome == FISHING::OutcomeTimeout
			    || (event.Outcome == FISHING::OutcomeExpired && _DrillStarted);
			sendDrillImpulse(player, true, fightLost);
		}
		switch (event.Outcome)
		{
		case FISHING::OutcomeLanded:
			if (player && spot)
				landCatch(player, spot);
			else
				PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_CAUGHT");
			break;
		case FISHING::OutcomeSpooked:
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOOKED");
			// FI-124: a hooked fish escaped after a bad, early or late strike: small skill report.
			reportMissedCast(player, FishingLostXPFactor.get());
			break;
		case FISHING::OutcomeLost:
			// Only the drill produces a lost fish.
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_LOST");
			// FI-124: the fish was hooked and got away (snap, slack): still a few XP for the fight.
			reportMissedCast(player, FishingLostXPFactor.get());
			break;
		case FISHING::OutcomeExpired:
			// A fight that runs out of time loses the fish; an idle cast is just reeled in.
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, _DrillStarted ? "FISHING_FIGHT_LOST" : "FISHING_REELED_IN");
			// FI-124: only an expired fight with a hooked fish pays the lost-fish XP, not a reeled-in idle cast.
			if (_DrillStarted)
				reportMissedCast(player, FishingLostXPFactor.get());
			break;
		case FISHING::OutcomeTimeout: {
			// FI-90: the drill hit its hard limit with the fish still hooked. Pick one of the
			// three timeout flavors at random; while FI-81 has not added them the generic
			// fight-loss message is the fallback.
			static const char *flavors[3] = { "FISHING_FIGHT_TIMEOUT_HOOK", "FISHING_FIGHT_TIMEOUT_KNOT", "FISHING_FIGHT_TIMEOUT_FREE" };
			const uint32 flavorId = PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, flavors[RandomGenerator.rand(3)]);
			if (flavorId == 0)
				PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_FIGHT_LOST");
			// FI-124: the fish was hooked until the drill limit: a few XP for the fight.
			reportMissedCast(player, FishingLostXPFactor.get());
			break;
		}
		case FISHING::OutcomeNoBite:
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
			// FI-104: a completed phase-1 wait still gives a small skill report (target quality 0),
			// with its own factor instead of the catch factor. No loot, stock, wear or focus refund.
			reportMissedCast(player, FishingNoBiteXPFactor.get());
			break;
		case FISHING::OutcomeAborted:
			// Reel in while waiting cancels the cast.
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
 * Chance that a fish takes the bait on this cast: the CVar base plus the skill bonus and the
 * spot richness bonus, multiplied by the stage-4 condition factors, clamped to 0..1.
 */
float CFishingPhrase::biteChance(const CFishingSpot &spot, const CCharacter *player) const
{
	float chance = FishingBiteChance.get();
	chance += FishingBiteChanceSkillBonus.get() * ((float)_SkillValue / 250.0f);
	if (spot.maxStock() > 0)
		chance += FishingBiteChanceStockBonus.get() * ((float)spot.stock() / (float)spot.maxStock());
	if (player)
		chance *= biteConditionFactor(*player);
	// FI-57: the chum power captured at cast time raises the chance for this cast.
	chance *= FISHING::chumBiteChanceFactor(_ChumPowerAtCast, clampedFloat(FishingChumBiteBonus.get(), 0.0f, 1.0f));
	if (chance < 0.0f)
		return 0.0f;
	if (chance > 1.0f)
		return 1.0f;
	return chance;
}

/*
 * Combined bite chance multiplier of the world state at the cast tick and the bait in the left
 * hand. All four modifier lists default to empty, so this stays 1.0 until a shard tunes them.
 * Season and day cycle come from the shared time manager, weather from the region weather used
 * by the forage phrases (fg_prospection_phrase.cpp uses the same position scaling).
 */
float CFishingPhrase::biteConditionFactor(const CCharacter &player) const
{
	const CRyzomTime &ryzomTime = CTimeDateSeasonManager::getRyzomTimeReference();
	float factor = FISHING::lookupModifierFactor(FishingBiteSeasonModifiers.get(), seasonName(ryzomTime.getRyzomSeason()));
	factor *= FISHING::lookupModifierFactor(FishingBiteTimeOfDayModifiers.get(), dayCycleName(CTimeDateSeasonManager::getDayCycle()));

	const CEntityState &state = player.getState();
	const CVector pos((float)state.X / 1000.0f, (float)state.Y / 1000.0f, (float)state.Z / 1000.0f);
	factor *= FISHING::lookupModifierFactor(FishingBiteWeatherModifiers.get(), weatherName(WeatherEverywhere.getWeather(pos, ryzomTime)));

	// Bait filter: the sheet of the bait in the left hand may raise or lower the chance.
	// toString() is the registry name with extension, so the lookup also takes the numeric id
	// and the bare name — those are the spellings a shard writes into the CVar.
	const CGameItemPtr bait = player.getItem(INVENTORIES::handling, INVENTORIES::left);
	if (bait != 0)
	{
		const CSheetId baitSheet = bait->getSheetId();
		factor *= FISHING::lookupSheetModifierFactor(FishingBiteBaitModifiers.get(), baitSheet.toString(), baitSheet.asInt());
		factor *= FISHING::baitQualityFactor(bait->quality(), FishingBiteChanceBaitQualityBonus.get());
	}
	return factor;
}

/*
 * FI-111: stack-aware bag room. A full bag still takes a fish when a compatible stack (same
 * sheet, and same quality when quality >= 0) has room for the whole quantity. Fish sheets
 * inherit stackable=99 and CGameItem::areStackable requires matching sheet and quality.
 */
static bool bagHasItemRoom(const CInventoryBase *bag, const CSheetId &itemSheet, sint32 quality, uint32 quantity)
{
	if (bag->getFreeSlotCount() > 0)
		return true;
	uint32 room = 0;
	for (uint32 slot = 0; slot < bag->getSlotCount(); ++slot)
	{
		const CGameItemPtr existing = bag->getItem(slot);
		if (existing == NULL)
			continue;
		if (existing->getSheetId() != itemSheet)
			continue;
		room += FISHING::catchStackRoom(quality, (sint32)existing->quality(), existing->getStackSize(), existing->getMaxStackSize());
	}
	return room >= quantity;
}

/*
 * FI-120: inputs of the landed-quality roll, built once from the cast state and rod. The rod
 * caps the landed quality like a forage tool caps the harvested material; the strike grade,
 * method (FI-58), bait (FI-63) and chum (FI-57) bonuses apply before the cast band clamp and the
 * rod cap. The full-bag pre-check and grantCatch use the same inputs so stock cannot be
 * consumed for a fish that will not fit.
 */
FISHING::SCatchQualityInputs CFishingPhrase::catchQualityInputs(const CGameItemPtr &rod) const
{
	FISHING::SCatchQualityInputs inputs;
	inputs.RodQuality = (rod != 0) ? rod->quality() : (uint16)0;
	inputs.SkillValue = _SkillValue;
	inputs.MethodBias = _Legacy ? 0 : _MethodProfile.QualityBias;

	// FI-57: quality bonus of the chum captured at cast time, capped at FishingChumMax.
	const sint32 chumMax = std::min(std::max(FishingChumMax.get(), (sint32)1), (sint32)250);
	inputs.ChumBonus = std::min(FISHING::chumQualityBonus(_ChumPowerAtCast, clampedFloat(FishingChumQualityBonus.get(), 0.0f, 250.0f)), chumMax);

	// FI-63: quality bias of the bait captured at cast time, on the method QualityBias route.
	inputs.BaitBias = FISHING::baitQualityBias(_BaitQualityAtCast, clampedFloat(FishingBaitQualityBias.get(), 0.0f, 250.0f));

	// The skill quality ratio is clamped and checked before the cast, so a NaN or extreme CVar
	// can neither overflow the cast nor produce an undefined sint32 value.
	const float qualityRatio = clampedFloat(FishingQualitySkillRatio.get(), 0.0f, 250.0f);
	inputs.SkillQuality = std::isfinite(qualityRatio) ? (sint32)(qualityRatio * (float)_SkillValue) : 0;
	inputs.StrikeBonus = _Session.strikeQualityBonus();
	inputs.BandMin = _BandMin;
	inputs.BandMax = _BandMax;
	return inputs;
}

/*
 * Roll and grant the fish of the rolled loot set into the player's bag. Returns the fish that
 * really went into the bag (sheet, quality); 'bestQuality' is the highest granted quality and
 * 'bagFull' reports a full bag breaking the roll. Empty means nothing landed.
 */
vector<pair<CSheetId, sint32>> CFishingPhrase::grantCatch(CCharacter *player, const CInventoryBase *bag, const CStaticLootSet &lootSet, const FISHING::SCatchQualityInputs &qualityInputs, sint32 &bestQuality, bool &bagFull)
{
	bestQuality = 0;
	bagFull = false;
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

		// FI-120: one shared quality roll for the full-bag pre-check and the grant.
		const sint32 quality = (sint32)FISHING::catchQualityForEntry(qualityInputs, (sint32)entry.Level);

		if (!bagHasItemRoom(bag, itemSheet, quality, entry.Quantity))
		{
			bagFull = true;
			break;
		}
		// FI-111: autostack merges the fish into an existing stack; the item pointer may be
		// gone afterwards, so do not read it. The fish sheet and quality are already known.
		if (!player->createItemInInventory(INVENTORIES::bag, (uint16)quality, entry.Quantity, itemSheet))
		{
			nlwarning("<CFishingPhrase::landCatch> cannot create %s q%u in the bag of %s",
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
	if (_Legacy || _FocusDrained <= 0)
		return;
	const float ratio = clampedFloat(FishingFocusRefundRatio.get(), 0.0f, 1.0f);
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
 * The strike landed: roll the loot table of the spot, put the fish in the bag, take it out of the
 * stock, report the XP and wear the rod. Exact bag room is checked before stock is consumed, so
 * an encumbered player costs no stock and no loot.
 */
void CFishingPhrase::landCatch(CCharacter *player, CFishingSpot *spot)
{
	H_AUTO(CFishingPhrase_landCatch);

	if (player == NULL || spot == NULL)
		return;
	// The rod must still be in hand at landing: an emptied right hand cannot bypass the rod
	// quality cap and land a fish without a rod.
	const CGameItemPtr rod = player->getItem(INVENTORIES::handling, INVENTORIES::right);
	if (!FISHING::isAcceptableRod(rod))
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NEED_ROD");
		return;
	}

	const CInventoryPtr bag = player->getInventory(INVENTORIES::bag);
	if (bag == NULL)
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BAG_FULL");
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

	const FISHING::SCatchQualityInputs qualityInputs = catchQualityInputs(rod);

	// FI-111/FI-120: a full bag can still accept a fish that stacks into an existing stack, but
	// only at the exact quality the roll will grant. Use the same inputs as grantCatch before
	// consuming stock so a mismatching stack cannot cost the spot a fish. grantCatch stops at
	// the first usable entry, so that entry alone decides whether anything can land.
	if (bag->getFreeSlotCount() == 0)
	{
		bool anyRoom = false;
		for (uint32 i = 0; i < (uint32)lootSet->ItemLoot.size(); ++i)
		{
			const CStaticLootSet::SItemLoot &entry = lootSet->ItemLoot[i];
			if (entry.Item.find(".sitem") == string::npos)
				continue;
			const CSheetId entrySheet(entry.Item);
			if (entrySheet == CSheetId::Unknown)
				continue;
			const sint32 quality = (sint32)FISHING::catchQualityForEntry(qualityInputs, (sint32)entry.Level);
			anyRoom = bagHasItemRoom(bag, entrySheet, quality, entry.Quantity);
			break;
		}
		if (!anyRoom)
		{
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BAG_FULL");
			return;
		}
	}

	// Claim one fish from the spot before any item is granted: on the last stock the second of
	// two sessions on the same spot gets FISHING_SPOT_EMPTY and no catch.
	if (!spot->consumeStock())
	{
		PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_SPOT_EMPTY");
		return;
	}

	sint32 bestQuality = 0;
	bool bagFull = false;
	const vector<pair<CSheetId, sint32>> landedFish = grantCatch(player, bag, *lootSet, qualityInputs, bestQuality, bagFull);
	if (landedFish.empty())
	{
		// Nothing landed: the bag was full, or every entry of the set was unusable.
		if (bagFull)
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_BAG_FULL");
		else
			PHRASE_UTILITIES::sendDynamicSystemMessage(_ActorRowId, "FISHING_NO_BITE");
		return;
	}

	refundCastFocus(player);

	// FI-73: the LANDED impulse carries the quality of the first granted fish and its title class.
	sendLandedFx(player, landedFish[0].first, landedFish[0].second);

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

	// Legacy root-only cast wears on every landed catch; the action-stanza path already wore
	// the rod per accepted Reel (FishingFightRodWearPerPull), Give adds none.
	if (_Legacy && rod != 0)
		player->wearRightHandItem(FishingRodWearFactor.get());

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

	// FI-64: release the spot session registration taken in execute() (chum-only and failed
	// phrases never registered, the flag keeps the pair balanced).
	if (_SpotSessionRegistered)
	{
		CFishingSpotManager::getInstance()->unregisterFishingSession(_SpotRowId);
		_SpotSessionRegistered = false;
	}

	CCharacter *player = dynamic_cast<CCharacter *>(CEntityBaseManager::getEntityBasePtr(_ActorRowId));
	if (player)
	{
		player->clearCurrentAction();
		player->staticActionInProgress(false);

		// FI-83: a started chum click ends the forage search pose with PROSPECTING_END; casts and
		// drill strokes keep the rod use shutdown (EXTRACTING_END).
		const MBEHAV::EBehaviour behav = player->getBehaviour().Behaviour;
		if (_ChumExecuted)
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
