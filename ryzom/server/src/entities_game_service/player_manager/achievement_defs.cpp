// Classic+ achievements: the definitions file, parsed and validated.

#include "stdpch.h"
#include "player_manager/achievement_defs.h"
#include "game_share/character_title.h"
#include "nel/misc/command.h"
#include "nel/misc/string_common.h"

using namespace std;
using namespace NLMISC;

const char *AchCounterKills = "kills";
const char *AchCounterKillsBoss = "kills_boss";
const char *AchCounterKillPrefix = "kill_";
const char *AchCounterDigs = "digs";
const char *AchCounterCrafts = "crafts";
const char *AchCounterSupremePrefix = "supreme_";
const char *AchCounterMissions = "missions";
const char *AchCounterExcellentHarvest = "harvest_excellent";
const char *AchCounterBestCraftQuality = "craft_best_quality";
const char *AchCounterSupreme250Prefix = "supreme250_";
const char *AchCounterRitePrefix = "rite_";
const char *AchCounterDeathsGoo = "deaths_goo";
const char *AchCounterDeathsForage = "deaths_forage";
const char *AchCounterDeathsQuick = "deaths_quick";
const char *AchCounterDeathPenaltyCap = "death_penalty_cap";
const char *AchCounterResurrected = "resurrected";
const char *AchCounterResurrections = "resurrections";
const char *AchCounterHealedOthers = "healed_others_hp";
const char *AchCounterKitinUnarmed = "deaths_kitin_unarmed";
const char *AchCounterHumbled = "deaths_humbled";
const char *AchCounterBossUnarmoured = "boss_unarmoured";
const char *AchCounterPvpKills = "pvp_kills";
const char *AchCounterKamiAnger = "kami_anger";
const char *AchCounterPackersLost = "packers_lost";
const char *AchCounterCraftFails = "craft_fails";
const char *AchCounterTeleports = "teleports";
const char *AchCounterAfkSeconds = "afk_seconds";
const char *AchCounterGuildFounded = "guild_founded";
const char *AchCounterMountBought = "mount_bought";
const char *AchCounterStablePrefix = "stable_";
const char *AchCounterSeasonPrefix = "season_";
const char *AchCounterFishCatches = "fish_catches";
const char *AchCounterFishPrefix = "fish_";
const char *AchCounterBestFishQuality = "best_fish_quality";

//-----------------------------------------------------------------------------
const vector<string> &getAchievementFamilies()
{
	static vector<string> families;
	if (families.empty())
	{
		const char *names[] = { "bird", "canine", "crustacean", "equine", "fish", "flying_kitin", "kitin",
			"large_ryzomian", "pachyderm", "runner", "ryzomian" };
		for (uint i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
			families.push_back(names[i]);
	}
	return families;
}

//-----------------------------------------------------------------------------
CAchievementDef::CAchievementDef()
	: Category(0), Kind(AchManual), Target(1), X(0.f), Y(0.f), Z(0.f), Radius(0.f), Param(0), Flags(0), FameFaction(0), Title((uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE), Hidden(false)
{
}

//-----------------------------------------------------------------------------
void CAchievementDefs::clear()
{
	Categories.clear();
	Achievements.clear();
	IndexById.clear();
}

//-----------------------------------------------------------------------------
// an id is lower case letters, digits and underscores
static bool validId(const string &id)
{
	if (id.empty())
		return false;
	for (uint i = 0; i < id.size(); ++i)
	{
		const char c = id[i];
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
			return false;
	}
	return true;
}

//-----------------------------------------------------------------------------
static bool validCounter(const string &name)
{
	if (name == AchCounterKills || name == AchCounterKillsBoss || name == AchCounterDigs
	    || name == AchCounterCrafts || name == AchCounterMissions || name == AchCounterFishCatches
	    || name == AchCounterBestFishQuality)
		return true;
	if (name == AchCounterDeathsGoo || name == AchCounterDeathsForage || name == AchCounterDeathsQuick
		|| name == AchCounterDeathPenaltyCap || name == AchCounterResurrected || name == AchCounterResurrections
		|| name == AchCounterHealedOthers || name == AchCounterKitinUnarmed || name == AchCounterHumbled
		|| name == AchCounterBossUnarmoured || name == AchCounterPvpKills || name == AchCounterKamiAnger
		|| name == AchCounterPackersLost || name == AchCounterCraftFails || name == AchCounterTeleports
		|| name == AchCounterAfkSeconds || name == AchCounterGuildFounded || name == AchCounterMountBought)
		return true;
	{
		// the continents with a stable, the seasons
		static const char *stables[] = { "fyros", "matis", "tryker", "zorai" };
		static const char *seasons[] = { "spring", "summer", "autumn", "winter" };
		for (uint i = 0; i < 4; ++i)
			if (name == string(AchCounterStablePrefix) + stables[i] || name == string(AchCounterSeasonPrefix) + seasons[i])
				return true;
	}
	if (name == "npcboss_aen" || name == "npcboss_sirgio" || name == "npcboss_lixie" || name == "npcboss_pei")
		return true;
	const string kill = AchCounterKillPrefix;
	if (name.size() > kill.size() && name.compare(0, kill.size(), kill) == 0)
		return true;
	const string fish = AchCounterFishPrefix;
	if (name.size() > fish.size() && name.compare(0, fish.size(), fish) == 0)
		return true;
	const string rite = AchCounterRitePrefix;
	if (name.size() > rite.size() && name.compare(0, rite.size(), rite) == 0)
		return true;
	const string supreme250 = AchCounterSupreme250Prefix;
	if (name.size() > supreme250.size() && name.compare(0, supreme250.size(), supreme250) == 0)
		return true;
	const string supreme = AchCounterSupremePrefix;
	if (name.size() > supreme.size() && name.compare(0, supreme.size(), supreme) == 0)
		return true;
	const string prefix = "kills_family_";
	if (name.compare(0, prefix.size(), prefix) == 0)
	{
		const vector<string> &families = getAchievementFamilies();
		return find(families.begin(), families.end(), name.substr(prefix.size())) != families.end();
	}
	return false;
}

//-----------------------------------------------------------------------------
static bool toTarget(const string &text, uint32 &value)
{
	if (text.empty() || text.size() > 10)
		return false;
	for (uint i = 0; i < text.size(); ++i)
		if (text[i] < '0' || text[i] > '9')
			return false;
	uint64 v = 0;
	for (uint i = 0; i < text.size(); ++i)
		v = v * 10 + uint64(text[i] - '0');
	if (v > 0xffffffffull)
		return false;
	value = (uint32)v;
	return true;
}

//-----------------------------------------------------------------------------
static bool toFloat(const string &text, float &value)
{
	if (text.empty() || text.size() > 16)
		return false;
	return NLMISC::fromString(text, value);
}

//-----------------------------------------------------------------------------
// a meta that counts an achievement that was dropped is dropped as well, until nothing changes.
// Returns the number of metas dropped.
static uint dropMetasOfDropped(const CAchievementDefs &defs, vector<bool> &dropped)
{
	uint count = 0;
	bool changed = true;
	while (changed)
	{
		changed = false;
		for (uint i = 0; i < defs.Achievements.size(); ++i)
		{
			if (dropped[i] || defs.Achievements[i].Kind != AchMeta)
				continue;
			for (uint j = 0; j < defs.Achievements[i].Members.size(); ++j)
			{
				if (dropped[defs.Achievements[i].Members[j]])
				{
					nlwarning("<CAchievementDefs::parse> meta '%s' counts the dropped achievement '%s', skipped", defs.Achievements[i].Id.c_str(), defs.Achievements[defs.Achievements[i].Members[j]].Id.c_str());
					dropped[i] = true;
					changed = true;
					++count;
					break;
				}
			}
		}
	}
	return count;
}

//-----------------------------------------------------------------------------
uint CAchievementDefs::parse(const string &text, TFameResolver fameResolver)
{
	uint skipped = 0;

	// metas are resolved once every achievement is known (a meta can come before its members)
	vector<pair<uint32, string> > pendingMetas;

	vector<string> lines;
	explode(text, string("\n"), lines, false);
	for (uint lineNb = 0; lineNb < lines.size(); ++lineNb)
	{
		string line = lines[lineNb];
		const string::size_type hash = line.find('#');
		if (hash != string::npos)
			line.erase(hash);
		for (uint i = 0; i < line.size(); ++i)
			if (line[i] == '\t' || line[i] == '\r')
				line[i] = ' ';

		vector<string> words;
		explode(line, string(" "), words, true);
		if (words.empty())
			continue;

		const string where = toString("line %u", lineNb + 1);
		if (words[0] == "category")
		{
			if (words.size() != 3 || !validId(words[1]))
			{
				nlwarning("<CAchievementDefs::parse> %s: expected 'category <id> <icon>', skipped", where.c_str());
				++skipped;
				continue;
			}
			bool duplicate = false;
			for (uint i = 0; i < Categories.size(); ++i)
				duplicate = duplicate || Categories[i].Id == words[1];
			if (duplicate)
			{
				nlwarning("<CAchievementDefs::parse> %s: duplicate category '%s', skipped", where.c_str(), words[1].c_str());
				++skipped;
				continue;
			}
			CAchievementCategoryDef cat;
			cat.Id = words[1];
			cat.Icon = words[2];
			Categories.push_back(cat);
		}
		else if (words[0] == "achievement")
		{
			if (words.size() < 5 || !validId(words[1]))
			{
				nlwarning("<CAchievementDefs::parse> %s: expected 'achievement <id> <category> <icon> <kind> [args]', skipped", where.c_str());
				++skipped;
				continue;
			}

			CAchievementDef def;
			def.Id = words[1];
			if (IndexById.find(def.Id) != IndexById.end())
			{
				nlwarning("<CAchievementDefs::parse> %s: duplicate achievement '%s', skipped", where.c_str(), def.Id.c_str());
				++skipped;
				continue;
			}

			bool found = false;
			for (uint i = 0; i < Categories.size(); ++i)
			{
				if (Categories[i].Id == words[2])
				{
					def.Category = i;
					found = true;
				}
			}
			if (!found)
			{
				nlwarning("<CAchievementDefs::parse> %s: achievement '%s' has unknown category '%s', skipped", where.c_str(), def.Id.c_str(), words[2].c_str());
				++skipped;
				continue;
			}
			def.Icon = words[3];

			// a trailing "hidden" (a step the window does not show), then a trailing title=<Title000xx>
			vector<string> args(words.begin() + 5, words.end());
			bool bad = false;
			if (!args.empty() && args.back() == "hidden")
			{
				def.Hidden = true;
				args.pop_back();
			}
			if (!args.empty() && args.back().compare(0, 6, "title=") == 0)
			{
				const string title = args.back().substr(6);
				args.pop_back();
				const CHARACTER_TITLE::ECharacterTitle t = CHARACTER_TITLE::toCharacterTitle(title);
				// only the placeholders below WIND are server-unlocked achievement titles
				if (t < CHARACTER_TITLE::Title00000 || t >= CHARACTER_TITLE::WIND)
				{
					nlwarning("<CAchievementDefs::parse> %s: achievement '%s' has title '%s', which is not one of Title00000..Title00078 and Title00080..Title00199, skipped", where.c_str(), def.Id.c_str(), title.c_str());
					bad = true;
				}
				else
					def.Title = (uint16)t;
			}

			const string &kind = words[4];
			if (bad)
			{
			}
			else if (kind == "skill")
			{
				def.Kind = AchSkill;
				if (args.size() != 2 || !toTarget(args[1], def.Target) || def.Target == 0
					|| (args[0] != "SF" && args[0] != "SM" && args[0] != "SC" && args[0] != "SH"))
					bad = true;
				else
					def.Arg = args[0];
			}
			else if (kind == "skill_max")
			{
				// the target is the number of final skills of the tree (ALL: of the four trees): the manager sets it from the skills tree
				def.Kind = AchSkillMax;
				if (args.size() != 1 || (args[0] != "SF" && args[0] != "SM" && args[0] != "SC" && args[0] != "SH" && args[0] != "ALL"))
					bad = true;
				else
					def.Arg = args[0];
			}
			else if (kind == "fame")
			{
				def.Kind = AchFame;
				if (args.size() != 2 || !toTarget(args[1], def.Target) || def.Target == 0 || def.Target > 100)
					bad = true;
				else if (fameResolver == NULL || !fameResolver(args[0], def.FameFaction))
				{
					nlwarning("<CAchievementDefs::parse> %s: achievement '%s' has unknown fame faction '%s'", where.c_str(), def.Id.c_str(), args[0].c_str());
					bad = true;
				}
				else
					def.Arg = args[0];
			}
			else if (kind == "money")
			{
				def.Kind = AchMoney;
				bad = args.size() != 1 || !toTarget(args[0], def.Target) || def.Target == 0;
			}
			else if (kind == "played_hours")
			{
				def.Kind = AchPlayedHours;
				bad = args.size() != 1 || !toTarget(args[0], def.Target) || def.Target == 0;
			}
			else if (kind == "guild")
			{
				def.Kind = AchGuild;
				bad = !args.empty();
			}
			else if (kind == "apartments")
			{
				def.Kind = AchApartments;
				bad = args.size() != 1 || !toTarget(args[0], def.Target) || def.Target == 0;
			}
			else if (kind == "scholar")
			{
				// the target is the number of bricks of the tree that a trainer teaches: the manager sets it from the sheets
				def.Kind = AchScholar;
				if (args.size() != 1 || (args[0] != "SF" && args[0] != "SM" && args[0] != "SC" && args[0] != "SH"))
					bad = true;
				else
					def.Arg = args[0];
			}
			else if (kind == "region")
			{
				def.Kind = AchRegion;
				bad = args.size() != 1;
				if (!bad)
					def.Arg = args[0];
			}
			else if (kind == "counter")
			{
				def.Kind = AchCounter;
				if (args.size() != 2 || !toTarget(args[1], def.Target) || def.Target == 0)
					bad = true;
				else if (!validCounter(args[0]))
				{
					nlwarning("<CAchievementDefs::parse> %s: achievement '%s' has unknown counter '%s'", where.c_str(), def.Id.c_str(), args[0].c_str());
					bad = true;
				}
				else
					def.Arg = args[0];
			}
			else if (kind == "harvest_excellent")
			{
				def.Kind = AchHarvestExcellent;
				bad = !args.empty();
			}
			else if (kind == "craft_quality")
			{
				def.Kind = AchCraftQuality;
				// the quality to reach is kept in Arg, the target of the achievement itself is 1
				uint32 quality;
				bad = args.size() != 1 || !toTarget(args[0], quality) || quality == 0;
				if (!bad)
					def.Arg = args[0];
			}
			else if (kind == "equip_set")
			{
				// equip_set <heavy|medium|light|jewel> <quality> <supreme|any> <plan_high|plan_any>
				def.Kind = AchEquipSet;
				bad = args.size() != 4 || !toTarget(args[1], def.Param) || def.Param == 0
					|| (args[0] != "heavy" && args[0] != "medium" && args[0] != "light" && args[0] != "jewel")
					|| (args[2] != "supreme" && args[2] != "any") || (args[3] != "plan_high" && args[3] != "plan_any");
				if (!bad)
				{
					def.Arg = args[0];
					def.Flags = (args[2] == "supreme" ? AchFlagSupreme : 0) | (args[3] == "plan_high" ? AchFlagPlanHigh : 0);
				}
			}
			else if (kind == "point")
			{
				// point <x> <y> <z> <radius> [emote <EmoteId>]: metres, the radius is a distance in 3D; with an emote, done
				// when the character does that text emote there (the EmoteId of list.text_emotes, e.g. Cheer)
				def.Kind = AchPoint;
				bad = (args.size() != 4 && !(args.size() == 6 && args[4] == "emote")) || !toFloat(args[0], def.X) || !toFloat(args[1], def.Y) || !toFloat(args[2], def.Z)
					|| !toFloat(args[3], def.Radius) || def.Radius <= 0.f || def.Radius > 1000.f;
				if (!bad && args.size() == 6)
					def.Arg = args[5];
			}
			else if (kind == "stay")
			{
				// stay <region|place> <name> <seconds>
				def.Kind = AchStay;
				bad = args.size() != 3 || (args[0] != "region" && args[0] != "place") || !toTarget(args[2], def.Param) || def.Param == 0;
				if (!bad)
				{
					def.Arg = args[1];
					def.Flags = args[0] == "place" ? AchFlagPlace : 0;
				}
			}
			else if (kind == "ride")
			{
				// ride <place to start in> <place to arrive in>
				def.Kind = AchRide;
				bad = args.size() != 2;
				if (!bad)
				{
					def.Arg = args[0];
					def.Arg2 = args[1];
				}
			}
			else if (kind == "low_visit")
			{
				// low_visit <place> <highest skill level allowed>
				def.Kind = AchLowVisit;
				bad = args.size() != 2 || !toTarget(args[1], def.Param) || def.Param == 0;
				if (!bad)
					def.Arg = args[0];
			}
			else if (kind == "meta")
			{
				def.Kind = AchMeta;
				bad = args.size() != 1;
				if (!bad)
					pendingMetas.push_back(make_pair((uint32)Achievements.size(), args[0]));
			}
			else if (kind == "manual")
			{
				def.Kind = AchManual;
				bad = !args.empty();
			}
			else
			{
				nlwarning("<CAchievementDefs::parse> %s: achievement '%s' has unknown kind '%s', skipped", where.c_str(), def.Id.c_str(), kind.c_str());
				bad = true;
			}

			if (bad)
			{
				nlwarning("<CAchievementDefs::parse> %s: achievement '%s' (%s) has wrong arguments, skipped", where.c_str(), def.Id.c_str(), kind.c_str());
				++skipped;
				continue;
			}

			IndexById[def.Id] = (uint32)Achievements.size();
			Achievements.push_back(def);
		}
		else
		{
			nlwarning("<CAchievementDefs::parse> %s: unknown record '%s', skipped", where.c_str(), words[0].c_str());
			++skipped;
		}
	}

	// resolve the metas: every member must be known, a meta cannot count itself
	vector<bool> dropped(Achievements.size(), false);
	for (uint i = 0; i < pendingMetas.size(); ++i)
	{
		CAchievementDef &meta = Achievements[pendingMetas[i].first];
		vector<string> ids;
		explode(pendingMetas[i].second, string(","), ids, true);
		bool bad = ids.empty();
		for (uint j = 0; j < ids.size() && !bad; ++j)
		{
			map<string, uint32>::const_iterator it = IndexById.find(ids[j]);
			if (it == IndexById.end() || it->second == pendingMetas[i].first)
			{
				nlwarning("<CAchievementDefs::parse> meta '%s' refers to unknown achievement '%s', skipped", meta.Id.c_str(), ids[j].c_str());
				bad = true;
			}
			else
				meta.Members.push_back(it->second);
		}
		if (bad)
		{
			dropped[pendingMetas[i].first] = true;
			++skipped;
		}
		else
			meta.Target = (uint32)meta.Members.size();
	}

	skipped += dropMetasOfDropped(*this, dropped);
	// cycles: a meta whose members never reach a non meta
	{
		vector<sint8> state(Achievements.size(), 0); // 0 unknown, 1 visiting, 2 fine, 3 cyclic
		for (uint start = 0; start < Achievements.size(); ++start)
		{
			if (dropped[start] || state[start] != 0)
				continue;
			// iterative depth first search
			vector<pair<uint32, uint32> > stack;
			stack.push_back(make_pair(start, 0u));
			state[start] = 1;
			while (!stack.empty())
			{
				const uint32 node = stack.back().first;
				uint32 &next = stack.back().second;
				const CAchievementDef &def = Achievements[node];
				if (def.Kind != AchMeta || next >= def.Members.size())
				{
					if (state[node] == 1)
						state[node] = 2;
					stack.pop_back();
					continue;
				}
				const uint32 member = def.Members[next++];
				if (state[member] == 1)
				{
					nlwarning("<CAchievementDefs::parse> meta '%s' is part of a cycle of metas, skipped", Achievements[member].Id.c_str());
					dropped[member] = true;
					state[member] = 3;
					++skipped;
				}
				else if (state[member] == 0)
				{
					state[member] = 1;
					stack.push_back(make_pair(member, 0u));
				}
			}
		}
	}

	skipped += dropMetasOfDropped(*this, dropped);

	// remove the dropped ones and renumber the member indexes
	bool anyDropped = false;
	for (uint i = 0; i < dropped.size(); ++i)
		anyDropped = anyDropped || dropped[i];
	if (anyDropped)
	{
		vector<uint32> remap(Achievements.size(), 0);
		vector<CAchievementDef> kept;
		for (uint i = 0; i < Achievements.size(); ++i)
		{
			if (!dropped[i])
			{
				remap[i] = (uint32)kept.size();
				kept.push_back(Achievements[i]);
			}
		}
		for (uint i = 0; i < kept.size(); ++i)
			for (uint j = 0; j < kept[i].Members.size(); ++j)
				kept[i].Members[j] = remap[kept[i].Members[j]];
		Achievements.swap(kept);
		IndexById.clear();
		for (uint i = 0; i < Achievements.size(); ++i)
			IndexById[Achievements[i].Id] = i;
	}

	return skipped;
}

//-----------------------------------------------------------------------------
static const char *kindName(TAchievementKind kind)
{
	switch (kind)
	{
	case AchSkill: return "skill";
	case AchSkillMax: return "skill_max";
	case AchFame: return "fame";
	case AchMoney: return "money";
	case AchPlayedHours: return "played_hours";
	case AchGuild: return "guild";
	case AchApartments: return "apartments";
	case AchScholar: return "scholar";
	case AchRegion: return "region";
	case AchCounter: return "counter";
	case AchHarvestExcellent: return "harvest_excellent";
	case AchCraftQuality: return "craft_quality";
	case AchMeta: return "meta";
	case AchManual: return "manual";
	case AchEquipSet: return "equip_set";
	case AchPoint: return "point";
	case AchStay: return "stay";
	case AchRide: return "ride";
	case AchLowVisit: return "low_visit";
	}
	return "?";
}

//-----------------------------------------------------------------------------
void CAchievementDefs::dump(CLog &log) const
{
	log.displayNL("%u categories, %u achievements", (uint)Categories.size(), (uint)Achievements.size());
	for (uint c = 0; c < Categories.size(); ++c)
	{
		uint count = 0;
		for (uint i = 0; i < Achievements.size(); ++i)
			if (Achievements[i].Category == c)
				++count;
		log.displayNL("category %s (%s): %u achievements", Categories[c].Id.c_str(), Categories[c].Icon.c_str(), count);
		for (uint i = 0; i < Achievements.size(); ++i)
		{
			const CAchievementDef &def = Achievements[i];
			if (def.Category != c)
				continue;
			string detail = def.Arg.empty() ? string() : (" arg=" + def.Arg);
			if (def.Kind == AchMeta)
				detail += toString(" members=%u", (uint)def.Members.size());
			else if (def.Kind == AchPoint)
				detail += toString(" at=%.0f,%.0f,%.0f radius=%.0f", def.X, def.Y, def.Z, def.Radius);
			else if (def.Kind == AchEquipSet || def.Kind == AchStay || def.Kind == AchLowVisit)
				detail += toString(" param=%u flags=%u", def.Param, def.Flags);
			if (!def.Arg2.empty())
				detail += " arg2=" + def.Arg2;
			if (def.Title != (uint16)CHARACTER_TITLE::NB_CHARACTER_TITLE)
				detail += " title=" + CHARACTER_TITLE::toString((CHARACTER_TITLE::ECharacterTitle)def.Title);
			log.displayNL("  %s kind=%s target=%u%s", def.Id.c_str(), kindName(def.Kind), def.Target, detail.c_str());
		}
	}
}
