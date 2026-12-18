// Classic+ achievements: the definitions file (data_shard/egs/achievements.txt), parsed and validated.
// Kept free of any character code so that the parser can be checked on its own.

#ifndef RY_ACHIEVEMENT_DEFS_H
#define RY_ACHIEVEMENT_DEFS_H

#include "nel/misc/types_nl.h"
#include <map>
#include <string>
#include <vector>

namespace NLMISC { class CLog; }

/// What an achievement measures (see the table in the Classic+ achievements spec)
enum TAchievementKind
{
	AchSkill,			///< best skill level among the skills whose code starts with a prefix (gauge)
	AchSkillMax,		///< final skills (no child) of a tree (or ALL the trees) at their max value; the target is their number (gauge)
	AchFame,			///< fame with a faction, display units (gauge)
	AchMoney,			///< money held (gauge)
	AchPlayedHours,		///< hours played (gauge)
	AchGuild,			///< member of a guild (gauge)
	AchApartments,		///< apartments owned (gauge)
	AchScholar,			///< bricks of a tree (SF fight, SM magic, SC craft, SH harvest) that a trainer teaches and the character knows; the target is their number (gauge)
	AchRegion,			///< entered a region (event)
	AchCounter,			///< a counter of the character reached a target (event)
	AchHarvestExcellent,///< harvested an excellent material (event)
	AchCraftQuality,	///< crafted an item of at least a quality (event)
	AchMeta,			///< a number of other achievements are done (derived)
	AchManual,			///< granted by staff only
	AchEquipSet,		///< wearing a full set of armour or jewels of a quality (event: evaluated when the equipment changes and at login)
	AchPoint,			///< standing within a radius of a point of the world (event: checked from the position of the character)
	AchStay,			///< staying alive in a region or a place for a number of seconds without a break (event)
	AchRide,			///< riding a mount from one place to another without dismounting (event)
	AchLowVisit			///< being in a place while no skill of the character is above a level (event)
};

/// the counters of the character that the hooks keep, besides the kills_family_<family> ones
extern const char *AchCounterKills;
extern const char *AchCounterKillsBoss;
/// prefix of the counters of one named creature or boss, by its sheet: kill_<sheet> (set to 1 by a kill)
extern const char *AchCounterKillPrefix;
extern const char *AchCounterDigs;
extern const char *AchCounterCrafts;
/// supreme_<type>: 1 once a supreme node of that type (sap, amber...) was harvested
extern const char *AchCounterSupremePrefix;
extern const char *AchCounterMissions;
/// internal counters of the two yes/no event kinds (1 once harvested, best quality crafted)
extern const char *AchCounterExcellentHarvest;
extern const char *AchCounterBestCraftQuality;
/// supreme250_<type>_<family>: 1 once a material of that family was harvested at a supreme node at quality 250
extern const char *AchCounterSupreme250Prefix;
/// rite_<album>_<thema>: 1 once the rite of that thema of the encyclopedia was completed (two digits each, e.g. rite_01_19)
extern const char *AchCounterRitePrefix;

/// the other counters that the hooks keep (the definitions file names them in `counter`)
extern const char *AchCounterDeathsGoo;			///< deaths by the goo
extern const char *AchCounterDeathsForage;		///< deaths by the forage source of the character
extern const char *AchCounterDeathsQuick;		///< deaths within 10 s of coming back to life
extern const char *AchCounterDeathPenaltyCap;	///< 1 once the death penalty reached its maximum
extern const char *AchCounterResurrected;		///< resurrected by another homin
extern const char *AchCounterResurrections;		///< homins resurrected
extern const char *AchCounterHealedOthers;		///< hit points restored to other homins
extern const char *AchCounterKitinUnarmed;		///< killed by a kitin with no weapon in hand
extern const char *AchCounterHumbled;			///< killed by a creature 200 levels or more below the best skill
extern const char *AchCounterBossUnarmoured;	///< bosses defeated with no armour worn
extern const char *AchCounterPvpKills;			///< homins defeated in faction PvP
extern const char *AchCounterKamiAnger;			///< punished by the Kami of a deposit
extern const char *AchCounterPackersLost;		///< packers killed by a forage source
extern const char *AchCounterCraftFails;		///< crafts that failed
extern const char *AchCounterTeleports;			///< teleports taken
extern const char *AchCounterAfkSeconds;		///< seconds spent AFK while online
extern const char *AchCounterGuildFounded;		///< guilds founded
extern const char *AchCounterMountBought;		///< riding mektoubs bought
/// stable_<continent>: 1 once a mektoub was bought on that continent (fyros, matis, tryker, zorai)
extern const char *AchCounterStablePrefix;
/// season_<season>: 1 once the character was online in that season (spring, summer, autumn, winter)
extern const char *AchCounterSeasonPrefix;
extern const char *AchCounterFishCatches; ///< fish caught
/// fish_<sheet>: 1 once a fish of that species was caught (the sheet name of the fish, without its extension)
extern const char *AchCounterFishPrefix;
extern const char *AchCounterBestFishQuality; ///< the best quality ever reached on a fish caught (max)

/// the families of kills_family_<family>, in the order of the spec
const std::vector<std::string> &getAchievementFamilies();

/// flags of CAchievementDef::Flags
enum
{
	AchFlagSupreme = 1,		///< equip_set: every piece is of the supreme class
	AchFlagPlanHigh = 2,	///< equip_set: every piece comes from the high quality craft plan
	AchFlagPlace = 1		///< stay: the name is the name of a place (a region if not set)
};

struct CAchievementCategoryDef
{
	std::string Id;
	std::string Icon;
};

struct CAchievementDef
{
	std::string	Id;
	uint32		Category;	///< index in CAchievementDefs::Categories
	std::string	Icon;
	TAchievementKind Kind;
	uint32		Target;		///< progress at which it is done
	std::string	Arg;		///< skill prefix, region place name or counter name (equip_set: the set; stay, ride, low_visit: the place or region)
	std::string	Arg2;		///< ride: the place to arrive in
	float		X;			///< point: position in metres
	float		Y;
	float		Z;
	float		Radius;		///< point: radius in metres
	uint32		Param;		///< equip_set: the quality; stay: seconds; low_visit: the highest skill level allowed
	uint32		Flags;		///< equip_set: AchFlagSupreme, AchFlagPlanHigh; stay: AchFlagPlace (the name is a place, else a region)
	sint32		FameFaction;///< faction index of a fame achievement
	uint16		Title;		///< CHARACTER_TITLE::ECharacterTitle, NB_CHARACTER_TITLE for none
	std::vector<uint32> Members;	///< meta: indexes in CAchievementDefs::Achievements of the ones it counts
	bool		Hidden;		///< tracked and saved, but not sent to the client: a step of a meta (a region of a continent)

	CAchievementDef();
};

class CAchievementDefs
{
public:
	/// resolves a fame faction name to an index, or returns false (the EGS gives the static fames; a check gives its own)
	typedef bool (*TFameResolver)(const std::string &faction, sint32 &index);

	std::vector<CAchievementCategoryDef>	Categories;
	std::vector<CAchievementDef>			Achievements;
	std::map<std::string, uint32>			IndexById;

	/// parse the text of a definitions file; a bad line is reported with nlwarning and skipped.
	/// Returns the number of lines skipped.
	uint parse(const std::string &text, TFameResolver fameResolver);

	/// print what was parsed (for achievementDefs and the self-check)
	void dump(NLMISC::CLog &log) const;

	void clear();
};

#endif // RY_ACHIEVEMENT_DEFS_H
