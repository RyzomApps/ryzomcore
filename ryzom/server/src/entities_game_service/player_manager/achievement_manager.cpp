// Classic+ achievements: the manager that loads the definitions, follows the progress of the account (CAccountAchievements) and tells the client.

#include "stdpch.h"
#include "player_manager/achievement_manager.h"
#include "player_manager/character.h"
#include "player_manager/player_manager.h"
#include "player_manager/player_room.h"
#include "player_manager/character_encyclopedia.h"
#include "zone_manager.h"
#include "creature_manager/creature.h"
#include "game_item_manager/game_item.h"
#include "egs_variables.h"
#include "egs_sheets/egs_sheets.h"
#include "egs_globals.h"
#include "game_share/msg_client_server.h"
#include "game_share/fame.h"
#include "game_share/people.h"
#include "game_share/rm_family.h"
#include "game_share/character_title.h"
#include "game_share/continent.h"
#include "game_share/item_family.h"
#include "game_share/item_type.h"
#include "game_share/slot_equipment.h"
#include "game_share/time_weather_season/time_date_season_manager.h"
#include "game_share/time_weather_season/time_and_season.h"
#include "nel/misc/path.h"
#include "nel/misc/command.h"
#include "nel/misc/log.h"
#include "nel/misc/file.h"

using namespace std;
using namespace NLMISC;
using namespace NLNET;

extern CGenericXmlMsgHeaderManager	GenericMsgManager;

// the gauges are looked at every 30 s, the changes are sent at most every 2 s
static const TTime GaugePeriodMs = 30000;
static const TTime FlushPeriodMs = 2000;
// the AFK time and the season are looked at every 10 s
static const TTime SlowPeriodMs = 10000;
// a death this soon after coming back to life is a "back too soon"
static const TTime QuickDeathMs = 10000;
// the goo takes the last hit points in the tick update of the zones, the death follows in the same tick
static const TTime GooDeathWindowMs = 2000;
// a creature this many levels or more below the best skill of the character, that killed it, humbled it
static const sint32 HumbledLevelGap = 200;
// the quality of a supreme material at its best
static const uint32 SupremeBestQuality = 250;
// money is shown up to this much (the biggest target is far below, and a uint32 holds it)
static const uint64 MaxMoneyProgress = 0xffffffffull;
// the position checks (points, stays, rides, visits) are made every 200 ms
static const TTime PositionPeriodMs = 200;
// a move of this distance (mm) between two position checks is a teleport (or a respawn): it ends the runs
static const double TeleportJumpMm = 100000.0;

//-----------------------------------------------------------------------------
CAchievementManager &CAchievementManager::getInstance()
{
	static CAchievementManager instance;
	return instance;
}

//-----------------------------------------------------------------------------
static bool resolveFameFaction(const string &faction, sint32 &index)
{
	const uint i = CStaticFames::getInstance().getFactionIndex(faction);
	if (i == CStaticFames::INVALID_FACTION_INDEX)
		return false;
	index = (sint32)i;
	return true;
}

//-----------------------------------------------------------------------------
// the skill trees by the first letters of their skill codes: SF fight, SM magic, SC craft, SH harvest
static sint skillTreeIndex(const string &prefix)
{
	if (prefix == "SF") return 0;
	if (prefix == "SM") return 1;
	if (prefix == "SC") return 2;
	if (prefix == "SH") return 3;
	return -1;
}

//-----------------------------------------------------------------------------
// the bricks that the trainers (rolemasters) teach in each tree, in the order SF, SM, SC, SH: the bricks of the rolemaster
// phrases that no mission alone gives. The phrase sheet names are a, b (brick), then the tree: f fight, m magic, c craft, h harvest.
static const set<CSheetId> *scholarBricks(sint tree)
{
	static vector<set<CSheetId> > sets;
	if (sets.empty())
	{
		const CAllRolemasterPhrasesLinear &phrases = CSheets::getSRolemasterPhrasesVector();
		if (phrases.empty())
			return NULL; // the sheets are not loaded yet
		sets.resize(4);
		static const char trees[] = "fmch";
		for (CAllRolemasterPhrasesLinear::const_iterator it = phrases.begin(); it != phrases.end(); ++it)
		{
			const string &name = it->second.second;
			if (name.size() < 3 || name[1] != 'b' || it->first == NULL || it->first->ShowInAPOnlyIfLearnt)
				continue;
			const char *t = strchr(trees, name[2]);
			if (t == NULL || *t == 0)
				continue;
			// Classic+: a phrase with a brick that has no sheet cannot be taught (forage stealth and private source
			// phrases, whose bhfeme / bhfpmm bricks do not exist): none of its bricks count, nobody can learn them
			const vector<CSheetId> &bricks = it->first->Bricks;
			bool complete = true;
			for (uint i = 0; i < bricks.size() && complete; ++i)
				complete = CSheets::getSBrickForm(bricks[i]) != NULL;
			if (!complete)
				continue;
			for (uint i = 0; i < bricks.size(); ++i)
				sets[t - trees].insert(bricks[i]);
		}
	}
	return (tree >= 0 && tree < 4) ? &sets[tree] : NULL;
}

//-----------------------------------------------------------------------------
bool CAchievementManager::load()
{
	_Defs.clear();
	_ByCounter.clear();
	_ByRegion.clear();
	_MetasOf.clear();
	_Positional.clear();
	_EquipSets.clear();

	const string file = AchievementsFile.get();
	const string path = file.empty() ? string() : CPath::lookup(file, false, false);
	if (path.empty())
	{
		nlwarning("<CAchievementManager::load> achievements file '%s' not found, achievements are off", file.c_str());
		return false;
	}

	string text;
	{
		CIFile in;
		if (!in.open(path))
		{
			nlwarning("<CAchievementManager::load> cannot open '%s', achievements are off", path.c_str());
			return false;
		}
		text.resize(in.getFileSize());
		if (!text.empty())
			in.serialBuffer((uint8 *)&text[0], (uint)text.size());
	}

	uint skipped = _Defs.parse(text, resolveFameFaction);

	// skill_max: the target is the number of final skills (no child) of the tree
	{
		uint32 finals[4] = { 0, 0, 0, 0 };
		const CStaticSkillsTree *tree = CSheets::getSkillsTreeForm(CSheetId("skills.skill_tree"));
		for (uint s = 0; tree != NULL && s < (uint)SKILLS::NUM_SKILLS && s < tree->SkillsTree.size(); ++s)
		{
			if (!tree->SkillsTree[s].ChildSkills.empty())
				continue;
			const sint p = skillTreeIndex(SKILLS::toString((SKILLS::ESkills)s).substr(0, 2));
			if (p >= 0)
				++finals[p];
		}
		for (uint i = 0; i < _Defs.Achievements.size(); ++i)
		{
			CAchievementDef &def = _Defs.Achievements[i];
			if (def.Kind != AchSkillMax)
				continue;
			const uint32 finalsOfTree = def.Arg == "ALL" ? finals[0] + finals[1] + finals[2] + finals[3] : finals[skillTreeIndex(def.Arg)];
			if (finalsOfTree != 0)
				def.Target = finalsOfTree;
			if (finalsOfTree == 0)
				nlwarning("<CAchievementManager::load> skill_max '%s': no final skill of %s in the skills tree", def.Id.c_str(), def.Arg.c_str());
			else
				nlinfo("Achievements: %s counts the %u final skills of %s", def.Id.c_str(), def.Target, def.Arg.c_str());
		}
	}

	// scholar: the target is the number of bricks of the tree that a trainer teaches
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		CAchievementDef &def = _Defs.Achievements[i];
		if (def.Kind != AchScholar)
			continue;
		const set<CSheetId> *bricks = scholarBricks(skillTreeIndex(def.Arg));
		if (bricks != NULL && !bricks->empty())
		{
			def.Target = (uint32)bricks->size();
			nlinfo("Achievements: %s counts the %u bricks that a trainer teaches in %s", def.Id.c_str(), def.Target, def.Arg.c_str());
		}
		else
			nlwarning("<CAchievementManager::load> scholar '%s': no brick that a trainer teaches in %s, it cannot be done", def.Id.c_str(), def.Arg.c_str());
	}

	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &def = _Defs.Achievements[i];
		if (def.Kind == AchCounter)
			_ByCounter.insert(make_pair(def.Arg, i));
		else if (def.Kind == AchHarvestExcellent)
			_ByCounter.insert(make_pair(string(AchCounterExcellentHarvest), i));
		else if (def.Kind == AchCraftQuality)
			_ByCounter.insert(make_pair(string(AchCounterBestCraftQuality), i));
		else if (def.Kind == AchRegion)
			_ByRegion.insert(make_pair(def.Arg, i));
		else if (def.Kind == AchPoint || def.Kind == AchStay || def.Kind == AchRide || def.Kind == AchLowVisit)
			_Positional.push_back(i);
		else if (def.Kind == AchEquipSet)
			_EquipSets.push_back(i);
		for (uint j = 0; j < def.Members.size(); ++j)
			_MetasOf.insert(make_pair(def.Members[j], i));
	}

	nlinfo("Achievements: %u categories, %u achievements loaded from '%s' (%u lines skipped)",
		(uint)_Defs.Categories.size(), (uint)_Defs.Achievements.size(), path.c_str(), skipped);
	return true;
}

//-----------------------------------------------------------------------------
// what the gauges read from a character, each computed when first needed
struct CAchievementManager::CGaugeValues
{
	CGaugeValues(CCharacter &c) : Character(c), SkillsDone(false), MaxedDone(false), MoneyDone(false), ApartmentsDone(false)
	{
		for (uint i = 0; i < 4; ++i)
			BestSkill[i] = Maxed[i] = 0;
	}

	CCharacter	&Character;
	bool		SkillsDone;
	sint32		BestSkill[4];	// SF, SM, SC, SH
	bool		MaxedDone;
	uint32		Maxed[4];		// final skills at their max value, SF, SM, SC, SH
	bool		MoneyDone;
	uint64		Money;
	bool		ApartmentsDone;
	uint32		Apartments;

	/// the known bricks that a trainer teaches in the tree (SF, SM, SC, SH); kept in the character until its bricks change
	uint32 scholar(const string &prefix)
	{
		const sint p = prefixIndex(prefix);
		if (p < 0)
			return 0;
		CCharacterAchievements &ach = Character.getAchievements();
		const set<CSheetId> &known = Character.getKnownBricks();
		if (ach.ScholarKnownBricks != (uint32)known.size())
		{
			ach.ScholarKnownBricks = (uint32)known.size();
			for (sint t = 0; t < 4; ++t)
			{
				uint32 n = 0;
				const set<CSheetId> *bricks = scholarBricks(t);
				if (bricks != NULL)
					for (set<CSheetId>::const_iterator it = bricks->begin(); it != bricks->end(); ++it)
						if (known.find(*it) != known.end())
							++n;
				ach.Scholar[t] = n;
			}
		}
		return ach.Scholar[p];
	}

	static sint prefixIndex(const string &prefix) { return skillTreeIndex(prefix); }

	uint32 skill(const string &prefix)
	{
		if (!SkillsDone)
		{
			SkillsDone = true;
			// the skill codes start with the tree (SF fight, SM magic, SC craft, SH harvest)
			for (uint s = 0; s < (uint)SKILLS::NUM_SKILLS; ++s)
			{
				const string &name = SKILLS::toString((SKILLS::ESkills)s);
				if (name.size() < 2)
					continue;
				const sint p = prefixIndex(name.substr(0, 2));
				if (p < 0)
					continue;
				const sint32 level = Character.getSkillBaseValue((SKILLS::ESkills)s);
				if (level > BestSkill[p])
					BestSkill[p] = level;
			}
		}
		const sint p = prefixIndex(prefix);
		return p < 0 ? 0 : (uint32)BestSkill[p];
	}

	uint32 skillsMaxed(const string &prefix)
	{
		if (!MaxedDone)
		{
			MaxedDone = true;
			const CStaticSkillsTree *tree = CSheets::getSkillsTreeForm(CSheetId("skills.skill_tree"));
			for (uint s = 0; tree != NULL && s < (uint)SKILLS::NUM_SKILLS && s < tree->SkillsTree.size(); ++s)
			{
				const CStaticSkillsTree::SSkillData &data = tree->SkillsTree[s];
				if (!data.ChildSkills.empty())
					continue;
				const sint p = prefixIndex(SKILLS::toString((SKILLS::ESkills)s).substr(0, 2));
				if (p >= 0 && Character.getSkillBaseValue((SKILLS::ESkills)s) >= (sint32)data.MaxSkillValue)
					++Maxed[p];
			}
		}
		if (prefix == "ALL") // every final skill of the four trees
			return Maxed[0] + Maxed[1] + Maxed[2] + Maxed[3];
		const sint p = prefixIndex(prefix);
		return p < 0 ? 0 : Maxed[p];
	}

	uint32 money()
	{
		if (!MoneyDone)
		{
			MoneyDone = true;
			Money = Character.getMoney();
		}
		return (uint32)min(Money, MaxMoneyProgress);
	}

	uint32 apartments()
	{
		if (!ApartmentsDone)
		{
			ApartmentsDone = true;
			vector<CBuildingPhysicalPlayer *> buildings;
			Character.getRoomInterface().getBuildings(buildings);
			Apartments = (uint32)buildings.size();
		}
		return Apartments;
	}
};

//-----------------------------------------------------------------------------
static bool isGauge(TAchievementKind kind)
{
	return kind == AchSkill || kind == AchSkillMax || kind == AchFame || kind == AchMoney || kind == AchPlayedHours || kind == AchGuild || kind == AchApartments || kind == AchScholar;
}

//-----------------------------------------------------------------------------
// the kinds whose progress is set by an event (a check of the equipment or of the position): kept at the best, like the gauges
static bool isEventKind(TAchievementKind kind)
{
	return kind == AchEquipSet || kind == AchPoint || kind == AchStay || kind == AchRide || kind == AchLowVisit;
}

//-----------------------------------------------------------------------------
static uint32 counterValue(const CAccountAchievements &ach, const string &name)
{
	map<string, uint32>::const_iterator it = ach.Counters.find(name);
	return it == ach.Counters.end() ? 0 : it->second;
}

//-----------------------------------------------------------------------------
// The achievements belong to the account, not to a character: they are kept in the CAccountAchievements of the
// character's CPlayer (saved in account_<uid>_achievements_pdr). The per-character CCharacterAchievements only has
// the timers and the pending client updates now. NULL if the character has no player (nothing is done then).
static CAccountAchievements *accountOf(const CCharacter &character)
{
	if (!AchievementsEnabled)
		return NULL; // switched off: nothing is counted, unlocked or saved
	CPlayer *player = PlayerManager.getPlayer(PlayerManager.getPlayerId(character.getId()));
	// (a record that was not loaded at login, because the switch was off then, is not touched: it would overwrite the file)
	return (player != NULL && player->getAchievements().Loaded) ? &player->getAchievements() : NULL;
}

//-----------------------------------------------------------------------------
static void addToCounter(uint32 &value, uint32 add)
{
	value = (value > 0xffffffffu - add) ? 0xffffffffu : value + add;
}

//-----------------------------------------------------------------------------
// true if an item worn counts for an equipment set: quality, supreme class (the stat energy of its craft, the class
// that the game shows for it) and the plan it was crafted from (the item sheet of the high quality variant has the
// "_3" plan, bcfaea17_3.sbrick; the medium one "_2", the low one no suffix)
// the name of a character without its shard ("Final(Mainland)" -> "Final"), as the window shows it
static string nameWithoutShard(const string &name)
{
	const string::size_type open = name.find('(');
	return (open != string::npos && open > 0 && !name.empty() && name[name.size() - 1] == ')') ? name.substr(0, open) : name;
}

//-----------------------------------------------------------------------------
static bool pieceQualifies(const CGameItemPtr &item, const CAchievementDef &def)
{
	if (item == NULL || item->getStaticForm() == NULL)
		return false;
	if (item->quality() < def.Param)
		return false;
	if ((def.Flags & AchFlagSupreme) != 0 && item->getItemClass() != RM_CLASS_TYPE::Supreme)
		return false;
	if ((def.Flags & AchFlagPlanHigh) != 0)
	{
		const CSheetId &planSheet = item->getStaticForm()->CraftPlan;
		if (planSheet == CSheetId::Unknown)
			return false;
		const string plan = planSheet.toString();
		static const string highSuffix = "_3.sbrick";
		// the Eroukan armour (the tribe boss heavy set) is high quality too, though its plans have no _3 variant
		const bool eroukan = item->getSheetId().toString().compare(0, 8, "eroukan_") == 0;
		if (!eroukan && (plan.size() < highSuffix.size() || plan.compare(plan.size() - highSuffix.size(), highSuffix.size(), highSuffix) != 0))
			return false;
	}
	return true;
}

//-----------------------------------------------------------------------------
// true if the character wears a full set that every piece of qualifies: the heavy, medium or light armour (every
// piece that the craft plans make: boots, gloves, pants, sleeves, vest, and the helmet of the heavy one), or the
// jewels (every jewel slot filled)
static bool wearsFullSet(CCharacter &character, const CAchievementDef &def)
{
	if (def.Arg == "jewel")
	{
		static const SLOT_EQUIPMENT::TSlotEquipment slots[] = { SLOT_EQUIPMENT::HEADDRESS, SLOT_EQUIPMENT::EARL, SLOT_EQUIPMENT::EARR,
			SLOT_EQUIPMENT::NECKLACE, SLOT_EQUIPMENT::WRISTL, SLOT_EQUIPMENT::WRISTR, SLOT_EQUIPMENT::FINGERL, SLOT_EQUIPMENT::FINGERR,
			SLOT_EQUIPMENT::ANKLEL, SLOT_EQUIPMENT::ANKLER };
		for (uint i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i)
		{
			const CGameItemPtr item = character.getItem(INVENTORIES::equipment, (uint)slots[i]);
			if (item == NULL || item->getStaticForm() == NULL || item->getStaticForm()->Family != ITEMFAMILY::JEWELRY || !pieceQualifies(item, def))
				return false;
		}
		return true;
	}

	static const ITEM_TYPE::TItemType light[] = { ITEM_TYPE::LIGHT_BOOTS, ITEM_TYPE::LIGHT_GLOVES, ITEM_TYPE::LIGHT_PANTS, ITEM_TYPE::LIGHT_SLEEVES, ITEM_TYPE::LIGHT_VEST };
	static const ITEM_TYPE::TItemType medium[] = { ITEM_TYPE::MEDIUM_BOOTS, ITEM_TYPE::MEDIUM_GLOVES, ITEM_TYPE::MEDIUM_PANTS, ITEM_TYPE::MEDIUM_SLEEVES, ITEM_TYPE::MEDIUM_VEST };
	static const ITEM_TYPE::TItemType heavy[] = { ITEM_TYPE::HEAVY_BOOTS, ITEM_TYPE::HEAVY_GLOVES, ITEM_TYPE::HEAVY_PANTS, ITEM_TYPE::HEAVY_SLEEVES, ITEM_TYPE::HEAVY_VEST, ITEM_TYPE::HEAVY_HELMET };
	const ITEM_TYPE::TItemType *types = NULL;
	uint count = 0;
	if (def.Arg == "light") { types = light; count = sizeof(light) / sizeof(light[0]); }
	else if (def.Arg == "medium") { types = medium; count = sizeof(medium) / sizeof(medium[0]); }
	else if (def.Arg == "heavy") { types = heavy; count = sizeof(heavy) / sizeof(heavy[0]); }
	else
		return false;

	// every type of the set is worn, and the piece of that type counts
	for (uint i = 0; i < count; ++i)
	{
		bool found = false;
		for (uint slot = 0; slot < (uint)SLOT_EQUIPMENT::NB_SLOT_EQUIPMENT && !found; ++slot)
		{
			const CGameItemPtr item = character.getItem(INVENTORIES::equipment, slot);
			if (item == NULL || item->getStaticForm() == NULL)
				continue;
			const CStaticItem *form = item->getStaticForm();
			found = form->Family == ITEMFAMILY::ARMOR && form->Type == types[i] && pieceQualifies(item, def);
		}
		if (!found)
			return false;
	}
	return true;
}

//-----------------------------------------------------------------------------
// the progress of an achievement that is not a meta or a manual one, from the character's current state
static uint32 currentValue(CAchievementManager::CGaugeValues &gauge, CCharacter &character, const CAccountAchievements &ach, const CAchievementDef &def)
{
	switch (def.Kind)
	{
	case AchSkill:
		return gauge.skill(def.Arg);
	case AchSkillMax:
		return gauge.skillsMaxed(def.Arg);
	case AchFame:
	{
		const sint32 fame = CFameInterface::getInstance().getFameIndexed(character.getId(), (uint32)def.FameFaction);
		if (fame == NO_FAME || fame <= 0)
			return 0;
		// the display units run from -100 to 100 for the +-6000 of the fame values
		return (uint32)(fame / 6000);
	}
	case AchMoney:
		return gauge.money();
	case AchPlayedHours:
		return character.getPlayedTime() / 3600;
	case AchGuild:
		return character.getGuildId() != 0 ? 1 : 0;
	case AchApartments:
		return gauge.apartments();
	case AchScholar:
		return gauge.scholar(def.Arg);
	case AchRegion:
		return ach.Regions.find(def.Arg) != ach.Regions.end() ? 1 : 0;
	case AchCounter:
		return counterValue(ach, def.Arg);
	case AchEquipSet:
		return wearsFullSet(character, def) ? 1 : 0;
	case AchHarvestExcellent:
		return counterValue(ach, AchCounterExcellentHarvest) > 0 ? 1 : 0;
	case AchCraftQuality:
	{
		uint32 quality = 0;
		NLMISC::fromString(def.Arg, quality);
		return counterValue(ach, AchCounterBestCraftQuality) >= quality ? 1 : 0;
	}
	default:
		return 0;
	}
}

//-----------------------------------------------------------------------------
// The state of an achievement for the account. Gauges and manual ones: the best progress saved; counters, regions and
// the yes/no events: from the account counters; metas: the members done by the account.
struct CAccountState
{
	uint32 Progress;	///< capped to the target
	uint32 DoneDate;	///< the date it was unlocked, 0 if not done
	const CAccountAchievementState *Saved;	///< the saved state (who unlocked it), NULL if none
	CAccountState() : Progress(0), DoneDate(0), Saved(NULL) {}
};

static CAccountState accountState(const CAchievementDefs &defs, const CAccountAchievements &acc, uint32 index)
{
	const CAchievementDef &def = defs.Achievements[index];
	CAccountState result;
	uint32 best = 0;
	CAccountAchievements::TStates::const_iterator it = acc.States.find(def.Id);
	if (it != acc.States.end())
	{
		result.Saved = &it->second;
		result.DoneDate = it->second.DoneDate;
		best = it->second.Progress;
	}

	if (result.DoneDate != 0)
	{
		result.Progress = def.Target;
		return result;
	}

	uint64 progress = best;
	switch (def.Kind)
	{
	case AchCounter:
		progress = counterValue(acc, def.Arg);
		break;
	case AchHarvestExcellent:
		progress = counterValue(acc, AchCounterExcellentHarvest) > 0 ? 1 : 0;
		break;
	case AchCraftQuality:
	{
		uint32 quality = 0;
		NLMISC::fromString(def.Arg, quality);
		progress = counterValue(acc, AchCounterBestCraftQuality) >= quality ? 1 : 0;
		break;
	}
	case AchRegion:
		progress = acc.Regions.find(def.Arg) != acc.Regions.end() ? 1 : 0;
		break;
	case AchMeta:
	{
		progress = 0;
		for (uint j = 0; j < def.Members.size(); ++j)
			if (accountState(defs, acc, def.Members[j]).DoneDate != 0)
				++progress;
		break;
	}
	default: // the gauges and the manual ones: the best progress saved
		break;
	}
	// a progress saved by hand (achievementGrant) counts too: without it a granted region, meta or counter
	// achievement was worked out again from the regions, steps or counters, and never done
	if (best > progress)
		progress = best;
	result.Progress = (uint32)min<uint64>(progress, def.Target);
	return result;
}

//-----------------------------------------------------------------------------
bool CAchievementManager::setProgress(CCharacter &character, uint32 index, uint32 value, bool announce)
{
	const CAchievementDef &def = _Defs.Achievements[index];
	CCharacterAchievements &ach = character.getAchievements();
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return false;

	if (accountState(_Defs, *acc, index).DoneDate != 0)
		return false; // an achievement that is done stays done (it is for the whole account)

	if (value > def.Target)
		value = def.Target;

	// the account's saved progress: a gauge only goes up (this character may be poorer than another one was)
	bool changed = false;
	CAccountAchievements::TStates::iterator it = acc->States.find(def.Id);
	if (it == acc->States.end())
	{
		if (value != 0)
		{
			it = acc->States.insert(make_pair(def.Id, CAccountAchievementState())).first;
			it->second.Progress = value;
			changed = true;
		}
	}
	else
	{
		const bool keepBest = isGauge(def.Kind) || def.Kind == AchManual || isEventKind(def.Kind);
		const uint32 progress = keepBest ? max(it->second.Progress, value) : value;
		if (it->second.Progress != progress)
		{
			it->second.Progress = progress;
			changed = true;
		}
	}

	// done when the account reaches the target
	const bool done = accountState(_Defs, *acc, index).Progress >= def.Target;
	if (!changed && !done)
		return false;
	if (done)
	{
		// the account crossed the target now: saved with the character that did it
		if (it == acc->States.end())
			it = acc->States.insert(make_pair(def.Id, CAccountAchievementState())).first;
		it->second.DoneDate = CTime::getSecondsSince1970();
		it->second.DoneByCharId = character.getId();
		it->second.DoneByName = nameWithoutShard(character.getName().toUtf8());
	}
	acc->Dirty = true;

	// what the client is told: the completions as they were (live or caught up), the other changes quietly
	if (done && announce)
	{
		ach.PendingQuiet.erase(def.Id);
		ach.PendingAnnounce.insert(def.Id);
	}
	else if (ach.PendingAnnounce.find(def.Id) == ach.PendingAnnounce.end())
		ach.PendingQuiet.insert(def.Id);
	if (ach.NextFlush == 0)
		ach.NextFlush = CTime::getLocalTime() + FlushPeriodMs;

	if (done)
	{
		if (def.Title != (uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE)
			character.sendReservedTitleStatus((CHARACTER_TITLE::ECharacterTitle)def.Title, true);

		// the metas that count it
		pair<multimap<uint32, uint32>::const_iterator, multimap<uint32, uint32>::const_iterator> range = _MetasOf.equal_range(index);
		for (multimap<uint32, uint32>::const_iterator m = range.first; m != range.second; ++m)
		{
			setProgress(character, m->second, accountState(_Defs, *acc, m->second).Progress, announce);
		}
	}
	return true;
}

//-----------------------------------------------------------------------------
// evaluates every achievement that reads the state of the character (or only the gauges)
void CAchievementManager::evaluate(CCharacter &character, bool announce, bool gaugesOnly)
{
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	CGaugeValues gauge(character);
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &def = _Defs.Achievements[i];
		if (def.Kind == AchMeta || def.Kind == AchManual)
			continue;
		if (gaugesOnly && !isGauge(def.Kind))
			continue;
		setProgress(character, i, currentValue(gauge, character, *acc, def), announce);
	}

	if (gaugesOnly)
		return;

	// the metas, in case the definitions changed since they were last looked at (the members' completions
	// already counted them above); members that are metas are in the file before the ones that count them
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &meta = _Defs.Achievements[i];
		if (meta.Kind == AchMeta)
			setProgress(character, i, accountState(_Defs, *acc, i).Progress, announce);
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::sendList(CCharacter &character) const
{
	if (!AchievementsEnabled)
		return;
	CAchievementListMsg msg;
	for (uint i = 0; i < _Defs.Categories.size(); ++i)
	{
		CAchievementMsg::SCategory cat;
		cat.Id = _Defs.Categories[i].Id;
		cat.Icon = _Defs.Categories[i].Icon;
		msg.Categories.push_back(cat);
	}

	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &def = _Defs.Achievements[i];
		if (def.Hidden)
			continue;
		CAchievementMsg::SEntry entry;
		entry.State.Id = def.Id;
		const CAccountState state = accountState(_Defs, *acc, i);
		entry.State.Progress = state.Progress;
		entry.State.DoneDate = state.DoneDate;
			if (state.DoneDate != 0 && state.Saved != NULL)
				entry.State.DoneByName = nameWithoutShard(state.Saved->DoneByName);
		entry.Category = _Defs.Categories[def.Category].Id;
		entry.Icon = def.Icon;
		entry.Target = def.Target;
		entry.Title = def.Title;
		msg.Entries.push_back(entry);
	}

	CMessage msgout("IMPULSION_ID");
	CEntityId id = character.getId();
	msgout.serial(id);
	CBitMemStream bms;
	if (!GenericMsgManager.pushNameToStream("ACHIEVEMENTS:LIST", bms))
	{
		nlwarning("<CAchievementManager::sendList> Msg name ACHIEVEMENTS:LIST not found");
		return;
	}
	bms.serial(msg);
	msgout.serialBufferWithSize((uint8 *)bms.buffer(), bms.length());
	sendMessageViaMirror(NLNET::TServiceId(id.getDynamicId()), msgout);
}

//-----------------------------------------------------------------------------
void CAchievementManager::sendUpdate(CCharacter &character, const set<string> &ids, bool announce) const
{
	if (!AchievementsEnabled)
		return;
	if (ids.empty())
		return;

	CAchievementUpdateMsg msg;
	msg.Announce = announce;
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	for (set<string>::const_iterator it = ids.begin(); it != ids.end(); ++it)
	{
		map<string, uint32>::const_iterator index = _Defs.IndexById.find(*it);
		if (index == _Defs.IndexById.end() || _Defs.Achievements[index->second].Hidden)
			continue;
		CAchievementMsg::SProgress progress;
		progress.Id = *it;
		const CAccountState state = accountState(_Defs, *acc, index->second);
		progress.Progress = state.Progress;
		progress.DoneDate = state.DoneDate;
			if (state.DoneDate != 0 && state.Saved != NULL)
				progress.DoneByName = nameWithoutShard(state.Saved->DoneByName);
		msg.Changed.push_back(progress);
	}
	if (msg.Changed.empty())
		return;

	CMessage msgout("IMPULSION_ID");
	CEntityId id = character.getId();
	msgout.serial(id);
	CBitMemStream bms;
	if (!GenericMsgManager.pushNameToStream("ACHIEVEMENTS:UPDATE", bms))
	{
		nlwarning("<CAchievementManager::sendUpdate> Msg name ACHIEVEMENTS:UPDATE not found");
		return;
	}
	bms.serial(msg);
	msgout.serialBufferWithSize((uint8 *)bms.buffer(), bms.length());
	sendMessageViaMirror(NLNET::TServiceId(id.getDynamicId()), msgout);
}

//-----------------------------------------------------------------------------
void CAchievementManager::flush(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	CCharacterAchievements &ach = character.getAchievements();
	ach.NextFlush = 0;
	// the live completions first: the client tells the player about them
	set<string> announce, quiet;
	announce.swap(ach.PendingAnnounce);
	quiet.swap(ach.PendingQuiet);
	sendUpdate(character, announce, true);
	sendUpdate(character, quiet, false);
}

//-----------------------------------------------------------------------------
// the achievement titles that the account has, to tell the client they are available
void CAchievementManager::sendTitles(CCharacter &character) const
{
	if (!AchievementsEnabled)
		return;
	vector<uint16> titles;
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &def = _Defs.Achievements[i];
		if (def.Title == (uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE)
			continue;
		if (accountState(_Defs, *acc, i).DoneDate != 0)
			titles.push_back(def.Title);
	}
	if (!titles.empty())
		character.sendReservedTitlesStatus(titles, true);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onLogin(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	CCharacterAchievements &ach = character.getAchievements();
	ach.Started = true;
	ach.PendingAnnounce.clear();
	ach.PendingQuiet.clear();
	ach.NextFlush = 0;
	// spread the first evaluations of the characters that log in together
	ach.NextGauge = CTime::getLocalTime() + GaugePeriodMs + (TTime)(character.getId().getShortId() % 10000);
	ach.NextSlow = CTime::getLocalTime() + SlowPeriodMs;
	ach.LastSlow = CTime::getLocalTime();
	ach.LastSeason = -1;
	ach.LastReviveMs = 0;
	ach.GooKillMs = 0;
	ach.ResurrectorId = CEntityId::Unknown;
	ach.ScholarKnownBricks = 0xffffffffu;
	ach.NextPos = 0;
	ach.HasLastPos = false;
	ach.Runs.clear();

	CAccountAchievements *acc = accountOf(character);
	if (_Defs.Achievements.empty() || acc == NULL)
		return;

	// the client gets the list as the save has it, then what the character did already is caught up quietly
	// (the client counts those completions in one line)
	sendList(character);

	// the missions done before the counter existed: the save remembers which ones were done, not how often
	uint32 successfulMissions = 0;
	const map<TAIAlias, TMissionHistory> &histories = character.getMissionHistories();
	for (map<TAIAlias, TMissionHistory>::const_iterator it = histories.begin(); it != histories.end(); ++it)
		if (it->second.Successfull)
			++successfulMissions;
	// (the account counter is raised to what this character did, never lowered)
	if (successfulMissions != 0 && counterValue(*acc, AchCounterMissions) < successfulMissions)
	{
		acc->Counters[AchCounterMissions] = successfulMissions;
		acc->Dirty = true;
	}

	// the rites completed before (the encyclopedia of this character): the counters of the rites that the definitions follow
	const string ritePrefix = AchCounterRitePrefix;
	for (multimap<string, uint32>::const_iterator it = _ByCounter.lower_bound(ritePrefix); it != _ByCounter.end() && it->first.compare(0, ritePrefix.size(), ritePrefix) == 0; ++it)
	{
		uint32 album = 0, thema = 0;
		if (sscanf(it->first.c_str(), "rite_%u_%u", &album, &thema) != 2)
			continue;
		if (counterValue(*acc, it->first) == 0 && character.getEncyclopedia().isRiteDone(album, thema))
		{
			acc->Counters[it->first] = 1;
			acc->Dirty = true;
		}
	}

	evaluate(character, false, false);
	// the titles of the achievements that were done already are available from the start
	sendTitles(character);
}

//-----------------------------------------------------------------------------
void CAchievementManager::characterTick(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	CCharacterAchievements &ach = character.getAchievements();
	if (!ach.Started || _Defs.Achievements.empty())
		return;

	const TTime now = CTime::getLocalTime();
	if (now >= ach.NextGauge)
	{
		ach.NextGauge = now + GaugePeriodMs;
		evaluate(character, true, true);
	}
	if (now >= ach.NextSlow)
	{
		ach.NextSlow = now + SlowPeriodMs;
		slowCheck(character, now);
	}
	if (now >= ach.NextPos)
	{
		ach.NextPos = now + PositionPeriodMs;
		positionTick(character, now);
	}
	if (ach.NextFlush != 0 && now >= ach.NextFlush)
		flush(character);
}

//-----------------------------------------------------------------------------
// the achievements that read a counter or a region, after it changed
void CAchievementManager::updateDependents(CCharacter &character, const multimap<string, uint32> &index, const string &name)
{
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	CGaugeValues gauge(character);
	pair<multimap<string, uint32>::const_iterator, multimap<string, uint32>::const_iterator> range = index.equal_range(name);
	for (multimap<string, uint32>::const_iterator it = range.first; it != range.second; ++it)
		setProgress(character, it->second, currentValue(gauge, character, *acc, _Defs.Achievements[it->second]), true);
}

//-----------------------------------------------------------------------------
static void addCounter(CCharacter &character, const string &name, uint32 add)
{
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	addToCounter(acc->Counters[name], add);
	acc->Dirty = true;
}

//-----------------------------------------------------------------------------
void CAchievementManager::onRegionEntered(CCharacter &character, const string &regionName)
{
	if (!AchievementsEnabled)
		return;
	if (regionName.empty())
		return;
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL || acc->Regions.find(regionName) != acc->Regions.end())
		return;
	acc->Regions[regionName] = CTime::getSecondsSince1970();
	acc->Dirty = true;
	if (character.getAchievements().Started)
		updateDependents(character, _ByRegion, regionName);
}

//-----------------------------------------------------------------------------
bool CAchievementManager::isBoss(const CCreature &creature)
{
	// the fauna sheet names end with a level code: 1 to 4 the usual levels, 5 the named creatures (Spinah,
	// Dabbin...), 6 a few special ones (counted as neither), 7 the bosses (Raspaketh, Plodekya, Kitin Queen...)
	const string name = creature.getType().toString();
	return name.size() == 15 && name[5] == '7';
}

//-----------------------------------------------------------------------------
bool CAchievementManager::isNamed(const CCreature &creature)
{
	const string name = creature.getType().toString();
	return name.size() == 15 && name[5] == '5';
}

//-----------------------------------------------------------------------------
string CAchievementManager::getFamily(const CCreature &creature)
{
	if (creature.getForm() == NULL)
		return string();

	// the classification that the game already gives to each race (the encyclopedia and skill mods use it)
	const EGSPD::CPeople::TPeople race = creature.getForm()->getRace();
	using EGSPD::CClassificationType;
	static const struct { CClassificationType::TClassificationType Type; const char *Family; } families[] =
	{
		// flying kitins are also kitins: they come first
		{ CClassificationType::TypeFlyingKitin, "flying_kitin" },
		{ CClassificationType::TypeKitin, "kitin" },
		{ CClassificationType::TypeLandKitin, "kitin" },
		{ CClassificationType::TypeBird, "bird" },
		{ CClassificationType::TypeDog, "canine" },
		{ CClassificationType::TypeShellfish, "crustacean" },
		{ CClassificationType::TypeHorse, "equine" },
		{ CClassificationType::TypeFish, "fish" },
		{ CClassificationType::TypeGreatRyzomian, "large_ryzomian" },
		{ CClassificationType::TypePachyderm, "pachyderm" },
		{ CClassificationType::TypeRunner, "runner" },
		{ CClassificationType::TypeRyzomian, "ryzomian" },
	};
	for (uint i = 0; i < sizeof(families) / sizeof(families[0]); ++i)
		if (EGSPD::testClassificationType(race, families[i].Type))
			return families[i].Family;
	return string();
}

//-----------------------------------------------------------------------------
// true if a weapon is held in the right or the left hand
static bool holdsWeapon(const CCharacter &character)
{
	const CGameItemPtr hands[2] = { character.getRightHandItem(), character.getLeftHandItem() };
	for (uint i = 0; i < 2; ++i)
	{
		if (hands[i] == NULL || hands[i]->getStaticForm() == NULL)
			continue;
		const ITEMFAMILY::EItemFamily family = hands[i]->getStaticForm()->Family;
		if (family == ITEMFAMILY::MELEE_WEAPON || family == ITEMFAMILY::RANGE_WEAPON)
			return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
// true if an armour piece is worn (jewels and clothes are not armour)
static bool wearsArmour(const CCharacter &character)
{
	for (uint slot = 0; slot < (uint)SLOT_EQUIPMENT::NB_SLOT_EQUIPMENT; ++slot)
	{
		const CGameItemPtr item = character.getItem(INVENTORIES::equipment, slot);
		if (item != NULL && item->getStaticForm() != NULL && item->getStaticForm()->Family == ITEMFAMILY::ARMOR)
			return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
void CAchievementManager::onKill(CCharacter &character, const CCreature &creature)
{
	if (!AchievementsEnabled)
		return;
	vector<string> names;
	names.push_back(AchCounterKills);
	if (isBoss(creature))
	{
		names.push_back(AchCounterKillsBoss);
		// a boss defeated with no armour piece worn (the equipment is looked at for bosses only)
		if (!wearsArmour(character))
			names.push_back(AchCounterBossUnarmoured);
	}
	// each named creature and boss once: kill_<sheet>, for the "defeat every one of a region" achievements
	if (isBoss(creature) || isNamed(creature))
	{
		string sheet = toLowerAscii(creature.getType().toString());
		sheet = sheet.substr(0, sheet.find('.'));
		names.push_back(string(AchCounterKillPrefix) + sheet);
	}
	const string family = getFamily(creature);
	if (!family.empty())
		names.push_back("kills_family_" + family);
	// the four mainland npc bosses, one per nation (not their helpers or copies: the sheet names are exact)
	static const struct { const char *Sheet; const char *Counter; } npcBosses[] =
	{
		{ "boss_mainland_fyros_aen.creature", "npcboss_aen" },
		{ "boss_mainland_matis_sirgio.creature", "npcboss_sirgio" },
		{ "boss_mainland_tryker_lixie.creature", "npcboss_lixie" },
		{ "boss_mainland_zorai_pei.creature", "npcboss_pei" },
	};
	const string sheet = toLowerAscii(creature.getType().toString());
	for (uint i = 0; i < sizeof(npcBosses) / sizeof(npcBosses[0]); ++i)
		if (sheet == npcBosses[i].Sheet)
			names.push_back(npcBosses[i].Counter);

	for (uint i = 0; i < names.size(); ++i)
	{
		addCounter(character, names[i], 1);
		if (character.getAchievements().Started)
			updateDependents(character, _ByCounter, names[i]);
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onHarvest(CCharacter &character, bool excellent, const string &supremeNode, const NLMISC::CSheetId &material, uint32 quality)
{
	if (!AchievementsEnabled)
		return;
	if (accountOf(character) == NULL)
		return;
	addCounter(character, AchCounterDigs, 1);
	if (character.getAchievements().Started)
		updateDependents(character, _ByCounter, AchCounterDigs);

	// the class of a raw material comes from its stat energy (RM_CLASS_TYPE, 51 and more is excellent or supreme)
	if (excellent)
	{
		CAccountAchievements *acc = accountOf(character);
		uint32 &flag = acc->Counters[AchCounterExcellentHarvest];
		if (flag == 0)
		{
			flag = 1;
			acc->Dirty = true;
			if (character.getAchievements().Started)
				updateDependents(character, _ByCounter, AchCounterExcellentHarvest);
		}
	}

	// a supreme node: the counter supreme_<type>_<family> is 1 once that material was harvested there
	// (the family is the 4 digits after the 'm' of the raw material sheet, e.g. m0565dxacb01.sitem -> m0565, Irin Oil)
	const string sheet = material.toString();
	if (!supremeNode.empty() && sheet.size() > 5 && sheet[0] == 'm')
	{
		const string name = string(AchCounterSupremePrefix) + supremeNode + "_" + sheet.substr(0, 5);
		CAccountAchievements *acc = accountOf(character);
		uint32 &flag = acc->Counters[name];
		if (flag == 0)
		{
			flag = 1;
			acc->Dirty = true;
			if (character.getAchievements().Started)
				updateDependents(character, _ByCounter, name);
		}

		// the same material at the best quality: supreme250_<type>_<family>
		if (quality >= SupremeBestQuality)
			this->flag(character, string(AchCounterSupreme250Prefix) + supremeNode + "_" + sheet.substr(0, 5));
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onCraft(CCharacter &character, uint32 quality, uint32 nbItems)
{
	if (!AchievementsEnabled)
		return;
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	addCounter(character, AchCounterCrafts, nbItems);
	uint32 &best = acc->Counters[AchCounterBestCraftQuality];
	const bool better = quality > best;
	if (better)
	{
		best = quality;
		acc->Dirty = true;
	}
	if (character.getAchievements().Started)
	{
		updateDependents(character, _ByCounter, AchCounterCrafts);
		if (better)
			updateDependents(character, _ByCounter, AchCounterBestCraftQuality);
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onFishCaught(CCharacter &character, const CSheetId &fishSheet, uint32 quality)
{
	if (!AchievementsEnabled)
		return;
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;

	// the fish caught, and the best quality ever reached with one (like the best craft quality)
	addCounter(character, AchCounterFishCatches, 1);
	uint32 &best = acc->Counters[AchCounterBestFishQuality];
	const bool better = quality > best;
	if (better)
	{
		best = quality;
		acc->Dirty = true;
	}
	if (character.getAchievements().Started)
	{
		updateDependents(character, _ByCounter, AchCounterFishCatches);
		if (better)
			updateDependents(character, _ByCounter, AchCounterBestFishQuality);
	}

	// the species: a flag fish_<sheet> (the sheet name of the fish item, without its extension, like kill_<sheet>)
	string sheet = toLowerAscii(fishSheet.toString());
	const size_t dot = sheet.find('.');
	if (dot != string::npos)
		sheet = sheet.substr(0, dot);
	if (!sheet.empty())
		flag(character, string(AchCounterFishPrefix) + sheet);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onMissionDone(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	addCounter(character, AchCounterMissions, 1);
	if (character.getAchievements().Started)
		updateDependents(character, _ByCounter, AchCounterMissions);
}

//-----------------------------------------------------------------------------
void CAchievementManager::count(CCharacter &character, const string &name, uint32 add)
{
	if (accountOf(character) == NULL)
		return;
	addCounter(character, name, add);
	if (character.getAchievements().Started)
		updateDependents(character, _ByCounter, name);
}

//-----------------------------------------------------------------------------
void CAchievementManager::flag(CCharacter &character, const string &name)
{
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	CAccountAchievements::TNamedValues::const_iterator it = acc->Counters.find(name);
	if (it != acc->Counters.end() && it->second != 0)
		return;
	acc->Counters[name] = 1;
	acc->Dirty = true;
	if (character.getAchievements().Started)
		updateDependents(character, _ByCounter, name);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onDeath(CCharacter &character, const CEntityBase *killer)
{
	if (!AchievementsEnabled)
		return;
	CCharacterAchievements &ach = character.getAchievements();
	// a new death: nobody has resurrected this one yet
	ach.ResurrectorId = CEntityId::Unknown;
	// dying ends the stays and rides
	ach.Runs.clear();

	const TTime now = CTime::getLocalTime();
	if (ach.LastReviveMs != 0 && now - ach.LastReviveMs < QuickDeathMs)
		count(character, AchCounterDeathsQuick);
	ach.LastReviveMs = 0;

	// the goo took the last hit points just before
	if (ach.GooKillMs != 0 && now - ach.GooKillMs <= GooDeathWindowMs)
		count(character, AchCounterDeathsGoo);
	ach.GooKillMs = 0;

	// killed by a creature
	if (killer != NULL && killer->getId().getType() == RYZOMID::creature)
	{
		const CCreature *creature = dynamic_cast<const CCreature *>(killer);
		if (creature != NULL && creature->getForm() != NULL)
		{
			const string family = getFamily(*creature);
			if ((family == "kitin" || family == "flying_kitin") && !holdsWeapon(character))
				count(character, AchCounterKitinUnarmed);
			const sint32 best = character.getSkillBaseValue(character.getBestSkill());
			if ((sint32)creature->getForm()->getXPLevel() + HumbledLevelGap <= best)
				count(character, AchCounterHumbled);
		}
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onGooKill(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	character.getAchievements().GooKillMs = CTime::getLocalTime();
}

//-----------------------------------------------------------------------------
void CAchievementManager::onRespawned(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	character.getAchievements().LastReviveMs = CTime::getLocalTime();
	character.getAchievements().Runs.clear();
}

//-----------------------------------------------------------------------------
void CAchievementManager::onResurrected(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	CCharacterAchievements &ach = character.getAchievements();
	ach.LastReviveMs = CTime::getLocalTime();
	if (ach.ResurrectorId.isUnknownId())
		return;
	count(character, AchCounterResurrected);
	CCharacter *healer = PlayerManager.getChar(ach.ResurrectorId);
	if (healer != NULL && healer != &character)
		count(*healer, AchCounterResurrections);
	ach.ResurrectorId = CEntityId::Unknown;
}

//-----------------------------------------------------------------------------
void CAchievementManager::onHealed(CEntityBase *healer, CEntityBase *target, sint32 hp)
{
	if (!AchievementsEnabled)
		return;
	if (healer == NULL || target == NULL || healer == target)
		return;
	if (healer->getId().getType() != RYZOMID::player || target->getId().getType() != RYZOMID::player)
		return;
	CCharacter *from = PlayerManager.getChar(healer->getEntityRowId());
	CCharacter *to = PlayerManager.getChar(target->getEntityRowId());
	if (from == NULL || to == NULL || from == to)
		return;
	if (hp > 0)
		count(*from, AchCounterHealedOthers, (uint32)hp);
	// a heal that takes a character in a coma above 0 resurrects it: remember who did it, the character comes back
	// to life (CCharacter::resurrected) in its next tick
	if (to->isDead() && to->currentHp() > 0)
		to->getAchievements().ResurrectorId = from->getId();
}

//-----------------------------------------------------------------------------
void CAchievementManager::onDeathPenaltyCap(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	flag(character, AchCounterDeathPenaltyCap);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onForageAnomalyKill(CEntityBase *victim, bool victimIsForager)
{
	if (!AchievementsEnabled || victim == NULL)
		return;
	const uint8 type = victim->getId().getType();
	if (type == RYZOMID::player)
	{
		if (!victimIsForager)
			return; // a bystander, not killed by its own harvest
		CCharacter *character = PlayerManager.getChar(victim->getEntityRowId());
		if (character != NULL)
			count(*character, AchCounterDeathsForage);
	}
	else if (type == RYZOMID::creature && victim->getRace() == EGSPD::CPeople::MektoubPacker)
	{
		// the owner finds its packer dead at its next pet update (CCharacter::updatePetCoordinateAndDatabase)
		CCreature *packer = dynamic_cast<CCreature *>(victim);
		if (packer != NULL && packer->getIsAPet())
			packer->setKilledByForage(true);
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onKamiAnger(CEntityBase *forager)
{
	if (!AchievementsEnabled || forager == NULL || forager->getId().getType() != RYZOMID::player)
		return;
	CCharacter *character = PlayerManager.getChar(forager->getEntityRowId());
	if (character != NULL)
		count(*character, AchCounterKamiAnger);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onPackerKilled(CCharacter &owner)
{
	if (!AchievementsEnabled)
		return;
	count(owner, AchCounterPackersLost);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onCraftFailed(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	count(character, AchCounterCraftFails);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onTeleport(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	count(character, AchCounterTeleports);
	// a teleport ends the stays and rides
	character.getAchievements().Runs.clear();
	character.getAchievements().HasLastPos = false;
}

//-----------------------------------------------------------------------------
void CAchievementManager::onPvpKill(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	count(character, AchCounterPvpKills);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onGuildFounded(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	count(character, AchCounterGuildFounded);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onPetBought(CCharacter &character, bool mount, sint continent)
{
	if (!AchievementsEnabled)
		return;
	if (mount)
		count(character, AchCounterMountBought);
	// one step per continent with a stable
	const char *name = NULL;
	switch (continent)
	{
	case CONTINENT::FYROS: name = "fyros"; break;
	case CONTINENT::MATIS: name = "matis"; break;
	case CONTINENT::TRYKER: name = "tryker"; break;
	case CONTINENT::ZORAI: name = "zorai"; break;
	default: break;
	}
	if (name != NULL)
		flag(character, string(AchCounterStablePrefix) + name);
}

//-----------------------------------------------------------------------------
void CAchievementManager::onBrickLearned(CCharacter &character)
{
	if (!AchievementsEnabled)
		return;
	// the scholar gauges are looked at again in a second (a brick learned at a time, or all of them)
	CCharacterAchievements &ach = character.getAchievements();
	if (!ach.Started)
		return;
	const TTime soon = CTime::getLocalTime() + 1000;
	if (ach.NextGauge > soon)
		ach.NextGauge = soon;
}

//-----------------------------------------------------------------------------
void CAchievementManager::onEquipmentChanged(CCharacter &character)
{
	if (!AchievementsEnabled || _EquipSets.empty())
		return;
	if (!character.getAchievements().Started)
		return;
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	for (uint i = 0; i < _EquipSets.size(); ++i)
	{
		const uint32 index = _EquipSets[i];
		const CAchievementDef &def = _Defs.Achievements[index];
		if (accountState(_Defs, *acc, index).DoneDate != 0)
			continue;
		if (wearsFullSet(character, def))
			setProgress(character, index, def.Target, true);
	}
}

//-----------------------------------------------------------------------------
void CAchievementManager::onRiteDone(CCharacter &character, uint32 album, uint32 thema)
{
	if (!AchievementsEnabled)
		return;
	// only the rites that the definitions follow are counted
	const string name = toString("%s%02u_%02u", AchCounterRitePrefix, album, thema);
	if (_ByCounter.find(name) == _ByCounter.end())
		return;
	flag(character, name);
}

//-----------------------------------------------------------------------------
// true if the character is in the place (CPlace of the primitives, like place_pyr) of that name
static bool inPlaceNamed(CCharacter &character, const string &name)
{
	const vector<uint16> &ids = character.getPlaces();
	for (uint i = 0; i < ids.size(); ++i)
	{
		const CPlace *place = CZoneManager::getInstance().getPlaceFromId(ids[i]);
		if (place != NULL && place->getName() == name)
			return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
// true if the character is in the region of that name (like kitiniere)
static bool inRegionNamed(CCharacter &character, const string &name)
{
	const CPlace *region = CZoneManager::getInstance().getPlaceFromId(character.getCurrentRegion());
	return region != NULL && region->getName() == name;
}

//-----------------------------------------------------------------------------
// true if no skill of the character is above the level (the base value of the skills, 1 for a new character)
static bool allSkillsAtMost(const CCharacter &character, sint32 level)
{
	for (uint s = 0; s < (uint)SKILLS::NUM_SKILLS; ++s)
		if (character.getSkillBaseValue((SKILLS::ESkills)s) > level)
			return false;
	return true;
}

//-----------------------------------------------------------------------------
// every 200 ms: the achievements of the position of the character (points, stays, rides, visits at low skill level)
void CAchievementManager::positionTick(CCharacter &character, TTime now)
{
	if (_Positional.empty())
		return;
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	CCharacterAchievements &ach = character.getAchievements();

	// the position (mm); a move of 100 m or more in one check is a teleport (or a respawn)
	const sint32 px = character.getState().X, py = character.getState().Y, pz = character.getState().Z;
	bool jumped = false;
	if (ach.HasLastPos)
	{
		const double dx = (double)px - (double)ach.LastX, dy = (double)py - (double)ach.LastY;
		jumped = dx * dx + dy * dy > TeleportJumpMm * TeleportJumpMm;
	}
	ach.HasLastPos = true;
	ach.LastX = px;
	ach.LastY = py;
	if (jumped || character.isDead())
		ach.Runs.clear();
	if (character.isDead())
		return;

	const double x = px / 1000.0, y = py / 1000.0, z = pz / 1000.0;
	for (uint i = 0; i < _Positional.size(); ++i)
	{
		const uint32 index = _Positional[i];
		const CAchievementDef &def = _Defs.Achievements[index];
		if (accountState(_Defs, *acc, index).DoneDate != 0)
		{
			ach.Runs.erase(index);
			continue;
		}

		bool done = false;
		switch (def.Kind)
		{
		case AchPoint:
		{
			if (!def.Arg.empty()) // done by an emote there (onEmote)
				break;
			const double dx = x - def.X, dy = y - def.Y, dz = z - def.Z;
			done = dx * dx + dy * dy + dz * dz <= (double)def.Radius * (double)def.Radius;
			break;
		}
		case AchStay:
		{
			const bool inside = (def.Flags & AchFlagPlace) != 0 ? inPlaceNamed(character, def.Arg) : inRegionNamed(character, def.Arg);
			map<uint32, TTime>::iterator run = ach.Runs.find(index);
			if (!inside)
				ach.Runs.erase(index);
			else if (run == ach.Runs.end())
				ach.Runs[index] = now;
			else
				done = now - run->second >= (TTime)def.Param * 1000;
			break;
		}
		case AchRide:
		{
			// started when mounted in the first place, finished when still mounted in the second one
			map<uint32, TTime>::iterator run = ach.Runs.find(index);
			if (character.getMountEntity() == NULL)
				ach.Runs.erase(index);
			else if (run == ach.Runs.end())
			{
				if (inPlaceNamed(character, def.Arg))
					ach.Runs[index] = now;
			}
			else
				done = inPlaceNamed(character, def.Arg2);
			break;
		}
		case AchLowVisit:
			done = inPlaceNamed(character, def.Arg) && allSkillsAtMost(character, (sint32)def.Param);
			break;
		default:
			break;
		}

		if (done)
		{
			ach.Runs.erase(index);
			setProgress(character, index, def.Target, true);
		}
	}
}

//-----------------------------------------------------------------------------
// a text emote of the character: the points that are done by doing this emote there
void CAchievementManager::onEmote(CCharacter &character, const std::string &emoteId)
{
	if (_Positional.empty() || character.isDead())
		return;
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return;
	const double x = character.getState().X / 1000.0, y = character.getState().Y / 1000.0, z = character.getState().Z / 1000.0;
	for (uint i = 0; i < _Positional.size(); ++i)
	{
		const uint32 index = _Positional[i];
		const CAchievementDef &def = _Defs.Achievements[index];
		if (def.Kind != AchPoint || def.Arg.empty() || NLMISC::nlstricmp(def.Arg, emoteId) != 0)
			continue;
		if (accountState(_Defs, *acc, index).DoneDate != 0)
			continue;
		const double dx = x - def.X, dy = y - def.Y, dz = z - def.Z;
		if (dx * dx + dy * dy + dz * dz <= (double)def.Radius * (double)def.Radius)
			setProgress(character, index, def.Target, true);
	}
}

//-----------------------------------------------------------------------------
// every 10 s: the seconds spent AFK, the season of the game calendar
void CAchievementManager::slowCheck(CCharacter &character, TTime now)
{
	CCharacterAchievements &ach = character.getAchievements();
	if (accountOf(character) == NULL)
		return;

	const TTime elapsed = now - ach.LastSlow;
	if (elapsed >= 1000)
	{
		const uint32 seconds = (uint32)(elapsed / 1000);
		ach.LastSlow += (TTime)seconds * 1000;
		if (character.getContextualProperty().directAccessForStructMembers().afk())
			count(character, AchCounterAfkSeconds, min<uint32>(seconds, 60)); // (a stalled tick is not counted in full)
	}

	static const char *seasons[] = { "spring", "summer", "autumn", "winter" };
	const sint season = (sint)CTimeDateSeasonManager::getRyzomTimeReference().getRyzomSeason();
	if (season != ach.LastSeason && season >= 0 && season < 4)
	{
		ach.LastSeason = (sint8)season;
		flag(character, string(AchCounterSeasonPrefix) + seasons[season]);
	}
}

//-----------------------------------------------------------------------------
bool CAchievementManager::isAchievementTitle(uint16 title)
{
	return title >= (uint16)CHARACTER_TITLE::Title00000 && title < (uint16)CHARACTER_TITLE::WIND;
}

//-----------------------------------------------------------------------------
bool CAchievementManager::hasTitle(const CCharacter &character, uint16 title) const
{
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
		return false;
	for (uint i = 0; i < _Defs.Achievements.size(); ++i)
	{
		const CAchievementDef &def = _Defs.Achievements[i];
		if (def.Title == title && accountState(_Defs, *acc, i).DoneDate != 0)
			return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
void CAchievementManager::printState(const CCharacter &character, CLog &log) const
{
	const CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
	{
		log.displayNL("%s has no player: its account achievements are not available", character.getId().toString().c_str());
		return;
	}
	log.displayNL("Achievements of the account of %s: %u definitions; the account saved %u states, %u counters, %u regions",
		character.getId().toString().c_str(), (uint)_Defs.Achievements.size(), (uint)acc->States.size(),
		(uint)acc->Counters.size(), (uint)acc->Regions.size());

	uint done = 0;
	for (uint c = 0; c < _Defs.Categories.size(); ++c)
	{
		log.displayNL("category %s", _Defs.Categories[c].Id.c_str());
		for (uint i = 0; i < _Defs.Achievements.size(); ++i)
		{
			const CAchievementDef &def = _Defs.Achievements[i];
			if (def.Category != c)
				continue;
			const CAccountState state = accountState(_Defs, *acc, i);
			string when;
			if (state.DoneDate != 0)
			{
				++done;
				when = " DONE " + timestampToHumanReadable(state.DoneDate);
				if (state.Saved != NULL && !state.Saved->DoneByName.empty())
					when += " by " + state.Saved->DoneByName;
			}
			string title;
			if (def.Title != (uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE)
				title = " title=" + CHARACTER_TITLE::toString((CHARACTER_TITLE::ECharacterTitle)def.Title);
			log.displayNL("  %s %u/%u%s%s", def.Id.c_str(), state.Progress, def.Target, when.c_str(), title.c_str());
		}
	}
	log.displayNL("done: %u of %u", done, (uint)_Defs.Achievements.size());

	// the ones that the save has and the definitions do not (kept for when they come back)
	for (CAccountAchievements::TStates::const_iterator it = acc->States.begin(); it != acc->States.end(); ++it)
		if (_Defs.IndexById.find(it->first) == _Defs.IndexById.end())
			log.displayNL("  unknown id kept: %s %u date %u", it->first.c_str(), it->second.Progress, it->second.DoneDate);

	for (CAccountAchievements::TNamedValues::const_iterator it = acc->Counters.begin(); it != acc->Counters.end(); ++it)
		log.displayNL("counter %s = %u", it->first.c_str(), it->second);
	for (CAccountAchievements::TNamedValues::const_iterator it = acc->Regions.begin(); it != acc->Regions.end(); ++it)
		log.displayNL("region %s entered %s", it->first.c_str(), timestampToHumanReadable(it->second).c_str());
}

//-----------------------------------------------------------------------------
bool CAchievementManager::grant(CCharacter &character, const string &id)
{
	map<string, uint32>::const_iterator it = _Defs.IndexById.find(id);
	if (it == _Defs.IndexById.end())
		return false;
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
	{
		nlwarning("<CAchievementManager::grant> %s has no player, nothing is done", character.getId().toString().c_str());
		return false;
	}
	if (accountState(_Defs, *acc, it->second).DoneDate != 0)
		return true;
	CAccountAchievements::TStates::iterator s = acc->States.find(id);
	// setProgress completes it from the target (the progress of a gauge comes back at its next evaluation)
	if (s != acc->States.end())
		s->second.Progress = 0;
	setProgress(character, it->second, _Defs.Achievements[it->second].Target, true);
	return true;
}

//-----------------------------------------------------------------------------
vector<CSheetId> CAchievementManager::scholarMissing(const CCharacter &character, const string &prefix) const
{
	vector<CSheetId> missing;
	const set<CSheetId> *bricks = scholarBricks(skillTreeIndex(prefix));
	if (bricks == NULL)
		return missing;
	const set<CSheetId> &known = character.getKnownBricks();
	for (set<CSheetId>::const_iterator it = bricks->begin(); it != bricks->end(); ++it)
		if (known.find(*it) == known.end())
			missing.push_back(*it);
	return missing;
}

//-----------------------------------------------------------------------------
// the achievement is the account's: one record, so it goes for every character
bool CAchievementManager::revoke(CCharacter &character, const string &id)
{
	map<string, uint32>::const_iterator it = _Defs.IndexById.find(id);
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
	{
		nlwarning("<CAchievementManager::revoke> %s has no player, nothing is done", character.getId().toString().c_str());
		return false;
	}
	const bool had = acc->States.erase(id) > 0;
	if (had)
		acc->Dirty = true;

	if (it == _Defs.IndexById.end())
		return had; // an id that the definitions do not have: dropped from the record
	if (!had)
		return true;

	// tell the client it is not done any more; the title goes if no other done achievement gives it
	CCharacterAchievements &ach = character.getAchievements();
	ach.PendingAnnounce.erase(id);
	ach.PendingQuiet.insert(id);
	ach.NextFlush = CTime::getLocalTime() + FlushPeriodMs;
	const uint16 title = _Defs.Achievements[it->second].Title;
	if (title != (uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE && !hasTitle(character, title))
		character.sendReservedTitleStatus((CHARACTER_TITLE::ECharacterTitle)title, false);
	return true;
}

//-----------------------------------------------------------------------------
void CAchievementManager::setCounter(CCharacter &character, const string &counter, uint32 value)
{
	CAccountAchievements *acc = accountOf(character);
	if (acc == NULL)
	{
		nlwarning("<CAchievementManager::setCounter> %s has no player, nothing is done", character.getId().toString().c_str());
		return;
	}
	acc->Counters[counter] = value;
	acc->Dirty = true;
	if (character.getAchievements().Started)
		updateDependents(character, _ByCounter, counter);
}
