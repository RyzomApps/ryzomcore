// Classic+ achievements: the manager that loads the definitions, follows the progress of the account and tells the client.
// The definitions are in data_shard/egs/achievements.txt (AchievementsFile); the progress is saved once per account (CAccountAchievements).

#ifndef RY_ACHIEVEMENT_MANAGER_H
#define RY_ACHIEVEMENT_MANAGER_H

#include "nel/misc/types_nl.h"
#include "nel/misc/time_nl.h"
#include "nel/misc/sheet_id.h"
#include "nel/misc/entity_id.h"
#include "game_share/persistent_data.h"
#include "player_manager/achievement_defs.h"
#include <map>
#include <set>
#include <string>
#include <vector>

class CCharacter;
class CCreature;
class CEntityBase;
class CGameItem;
namespace NLMISC { class CLog; }

/// what the character save keeps of one achievement (the ones that are not in the definitions are kept as they are)
struct CAchievementState
{
	uint32 Progress;
	uint32 DoneDate;	///< seconds since 1970 (UTC), 0 while not done

	CAchievementState() : Progress(0), DoneDate(0) {}
};

/// what the account saves of one achievement: who unlocked it and when (the ids the definitions do not have are kept)
struct CAccountAchievementState
{
	uint32				Progress;
	uint32				DoneDate;		///< seconds since 1970 (UTC), 0 while not done
	NLMISC::CEntityId	DoneByCharId;	///< the character that unlocked it (when DoneDate != 0)
	std::string			DoneByName;		///< its name (utf8) at that time

	CAccountAchievementState() : Progress(0), DoneDate(0) {}
};

/// The achievements of an account (Classic+): saved once per account in account_<uid>_achievements_pdr, whatever
/// the characters; owned by CPlayer. Gauges keep the best progress, counters are the account totals.
class CAccountAchievements
{
public:
	DECLARE_PERSISTENCE_METHODS

	typedef std::map<std::string, CAccountAchievementState> TStates;
	typedef std::map<std::string, uint32> TNamedValues;

	TStates			States;		///< achievement id -> state
	TNamedValues	Counters;	///< counter name -> account total
	TNamedValues	Regions;	///< region place name -> date it was entered first (by any character)

	bool			Loaded;		///< the account file was read (or the record was built from the characters)
	bool			Dirty;		///< changed since it was last saved

	CAccountAchievements() : Loaded(false), Dirty(false) {}
	void clear() { States.clear(); Counters.clear(); Regions.clear(); }
};

/// The achievement data of one character. Only the pending changes, the timers and Started are used now; States,
/// Counters and Regions are what old saves have: they are still read and written (not removed from the saves), but
/// only to build the account record the first time (CPlayer::migrateAchievements), then they are ignored.
class CCharacterAchievements
{
public:
	typedef std::map<std::string, CAchievementState> TStates;
	typedef std::map<std::string, uint32> TNamedValues;

	TStates			States;		///< achievement id -> progress
	TNamedValues	Counters;	///< counter name -> value
	TNamedValues	Regions;	///< region place name -> date it was entered first

	CCharacterAchievements() : NextGauge(0), NextFlush(0), Started(false), LastReviveMs(0), GooKillMs(0), NextSlow(0), LastSlow(0),
		LastSeason(-1), ScholarKnownBricks(0xffffffffu), NextPos(0), HasLastPos(false), LastX(0), LastY(0)
	{
		for (uint i = 0; i < 4; ++i)
			Scholar[i] = 0;
	}

	/// ids changed since the last UPDATE, split by whether the client tells the player about the completions
	std::set<std::string>	PendingAnnounce;
	std::set<std::string>	PendingQuiet;
	NLMISC::TTime			NextGauge;	///< when the gauges are evaluated next (ms)
	NLMISC::TTime			NextFlush;	///< when the pending changes are sent (ms)
	bool					Started;	///< the login evaluation was done

	// what the hooks need to remember between two events (not saved)
	NLMISC::TTime			LastReviveMs;	///< when the character last came back to life (resurrected or respawned), 0 if not since login
	NLMISC::CEntityId		ResurrectorId;	///< the homin whose heal last raised the hit points of this character while it was dead
	NLMISC::TTime			GooKillMs;		///< when the goo last took the last hit points of the character, 0 if never
	NLMISC::TTime			NextSlow;		///< when the slow checks (AFK time, season) are made next (ms)
	NLMISC::TTime			LastSlow;		///< up to when the AFK time was counted (ms)
	sint8					LastSeason;		///< the season that was last recorded, -1 if none
	uint32					ScholarKnownBricks;	///< the number of known bricks the scholar counts below were made for
	uint32					Scholar[4];		///< known bricks of the trainer set of SF, SM, SC, SH
	NLMISC::TTime			NextPos;		///< when the position checks (points, stays, rides, visits) are made next (ms)
	bool					HasLastPos;		///< LastX, LastY are the position at the previous position check
	sint32					LastX;			///< position (mm) at the previous position check, to see a teleport as a jump
	sint32					LastY;
	/// stay and ride achievements (index in the definitions): when the current uninterrupted run began (ms); absent if there is none
	std::map<uint32, NLMISC::TTime>	Runs;
};

class CAchievementManager
{
public:
	static CAchievementManager &getInstance();

	/// read AchievementsFile (at EGS start; also for the achievementReload command). Returns false if nothing was loaded.
	bool load();

	const CAchievementDefs &getDefs() const { return _Defs; }

	/// the character entered the game: send the list, then catch up quietly on what it already did
	void onLogin(CCharacter &character);
	/// a text emote of the character (the EmoteId of list.text_emotes): the points done by an emote
	void onEmote(CCharacter &character, const std::string &emoteId);

	/// send ACHIEVEMENTS:LIST (login, and the client asked for it)
	void sendList(CCharacter &character) const;

	/// called by the tick of each online character: evaluates its gauges every 30 s and sends the pending changes every 2 s
	void characterTick(CCharacter &character);

	/// @name hooks
	//@{
	/// the character entered a region (CPlace::getName() of the region place, e.g. region_imperialdunes)
	void onRegionEntered(CCharacter &character, const std::string &regionName);
	/// the character (or its team) got the credit of a creature kill
	void onKill(CCharacter &character, const CCreature &creature);
	/// the character took the result of a forage extraction (a dig); excellent is true if the material is of the excellent class or better
	/// (quality is the quality of the harvested material)
	void onHarvest(CCharacter &character, bool excellent, const std::string &supremeNode, const NLMISC::CSheetId &material, uint32 quality);
	/// the character crafted an item of this quality
	void onCraft(CCharacter &character, uint32 quality, uint32 nbItems);
	/// the character caught a fish of this species and quality (fishSheet is the sheet of the fish item)
	void onFishCaught(CCharacter &character, const NLMISC::CSheetId &fishSheet, uint32 quality);
	/// the character completed a mission
	void onMissionDone(CCharacter &character);
	/// the character died (killer is the entity that gave the last blow, NULL for none, like the goo)
	void onDeath(CCharacter &character, const CEntityBase *killer);
	/// the goo took the last hit points of the character (the death follows in the same tick)
	void onGooKill(CCharacter &character);
	/// the character came back to life: respawned at a respawn point (a heal that resurrects ends in onResurrected)
	void onRespawned(CCharacter &character);
	/// the character came back to life because its hit points went above 0 while it was in a coma
	void onResurrected(CCharacter &character);
	/// healer restored hp hit points to target (both can be of any kind; only a player healing another player counts)
	void onHealed(CEntityBase *healer, CEntityBase *target, sint32 hp);
	/// the death penalty of the character reached its maximum
	void onDeathPenaltyCap(CCharacter &character);
	/// a forage source (explosion, toxic cloud, life absorber) killed victim; victimIsForager if it was extracting from that source
	void onForageAnomalyKill(CEntityBase *victim, bool victimIsForager);
	/// the Kami of a deposit punished this entity for the harvest
	void onKamiAnger(CEntityBase *forager);
	/// a pack animal of the character was found dead after a forage source hit it
	void onPackerKilled(CCharacter &owner);
	/// a craft failed (no item)
	void onCraftFailed(CCharacter &character);
	/// the character takes a teleport (ticket, altar)
	void onTeleport(CCharacter &character);
	/// the character gets the credit of the defeat of a homin in faction PvP
	void onPvpKill(CCharacter &character);
	/// the character founded a guild
	void onGuildFounded(CCharacter &character);
	/// the character bought a mektoub (continent is a CONTINENT::TContinent)
	void onPetBought(CCharacter &character, bool mount, sint continent);
	/// the character learned a brick
	void onBrickLearned(CCharacter &character);
	/// the character put an item on (armour, jewels): the equipment sets are looked at again
	void onEquipmentChanged(CCharacter &character);
	/// the rite of a thema of the encyclopedia was completed (album from 0, thema from 1, as in the sheets)
	void onRiteDone(CCharacter &character, uint32 album, uint32 thema);
	//@}

	/// true if the character unlocked this title (CHARACTER_TITLE::ECharacterTitle) with a done achievement
	bool hasTitle(const CCharacter &character, uint16 title) const;
	/// true if the title is one that achievements unlock (Title00000..Title00078 and Title00080..Title00199), whoever has it
	static bool isAchievementTitle(uint16 title);
	/// the rule that classifies a creature, for the kills_family_<family> counters ("" if it has no family); public for the dumps
	static std::string getFamily(const CCreature &creature);
	/// a boss (fauna sheet level code 7); public for the dumps
	static bool isBoss(const CCreature &creature);
	/// a named creature (fauna sheet level code 5)
	static bool isNamed(const CCreature &creature);

	/// @name staff commands
	//@{
	void printState(const CCharacter &character, NLMISC::CLog &log) const;
	/// returns false if the id is unknown
	bool grant(CCharacter &character, const std::string &id);
	bool revoke(CCharacter &character, const std::string &id);
	/// the bricks of a tree (SF, SM, SC, SH) that a trainer teaches and the character does not know, for the scholars
	std::vector<NLMISC::CSheetId> scholarMissing(const CCharacter &character, const std::string &prefix) const;
	void setCounter(CCharacter &character, const std::string &counter, uint32 value);
	//@}

	/// what the gauges read from a character, each computed when first needed (public for the helpers of the .cpp)
	struct CGaugeValues;

private:
	CAchievementManager() {}

	/// evaluate the achievements that read the state of the character (only the gauges when gaugesOnly)
	void evaluate(CCharacter &character, bool announce, bool gaugesOnly);
	/// add to a counter of the account and bring the achievements that read it up to date
	void count(CCharacter &character, const std::string &name, uint32 add = 1);
	/// set a 0 or 1 counter to 1 (once only)
	void flag(CCharacter &character, const std::string &name);
	/// the slow checks: AFK time and season
	void slowCheck(CCharacter &character, NLMISC::TTime now);
	/// the position checks: points, stays, rides, visits at low skill level
	void positionTick(CCharacter &character, NLMISC::TTime now);
	/// bring one achievement's progress to value (the metas that count it follow); returns true if the state changed
	bool setProgress(CCharacter &character, uint32 index, uint32 value, bool announce);
	/// recompute the achievements that read a counter or a region, after it changed
	void updateDependents(CCharacter &character, const std::multimap<std::string, uint32> &index, const std::string &name);
	void sendUpdate(CCharacter &character, const std::set<std::string> &ids, bool announce) const;
	/// send the pending changes now
	void flush(CCharacter &character);
	/// tell the client which achievement titles are available
	void sendTitles(CCharacter &character) const;

	CAchievementDefs	_Defs;
	/// counter or region name -> achievements that read it
	std::multimap<std::string, uint32>	_ByCounter;
	std::multimap<std::string, uint32>	_ByRegion;
	/// achievement -> metas that count it
	std::multimap<uint32, uint32>		_MetasOf;
	/// the achievements that the position checks look at (point, stay, ride, low_visit) and the equipment sets
	std::vector<uint32>					_Positional;
	std::vector<uint32>					_EquipSets;
};

#endif // RY_ACHIEVEMENT_MANAGER_H
