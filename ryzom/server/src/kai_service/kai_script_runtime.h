// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  bierdosenhalter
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

#ifndef KAI_SCRIPT_RUNTIME_H
#define KAI_SCRIPT_RUNTIME_H

#include "nel/misc/types_nl.h"
#include "nel/misc/string_mapper.h"
#include "nel/misc/string_conversion.h"

#include "kai_script_compile.h"
#include "kai_schedule.h"
#include "kai_roles.h"
#include "kai_attraction.h"
#include "kai_budget.h"
#include "kai_patrol.h"
#include "kai_reaction.h"
#include "kai_event_chain.h"
#include "kai_guard_post.h"
#include "kai_guard_wake.h"
#include "kai_relief.h"
#include "kai_gossip.h"
#include "kai_witness.h"
#include "kai_hot_reload.h"
#include "kai_scene.h"
#include "kai_gathering.h"
#include "kai_danger.h"
#include "kai_death_notice.h"
#include "kai_relations.h"
#include "kai_emote.h"
#include "kai_run.h"
#include "kai_speech_throttle.h"

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class CAIInstance;
class CGroup;
class CGroupNpc;
class CSpawnGroupNpc;
class CStateInstance;

/*
 * KAI script runtime: binds compiled v1 scripts to NPC groups and drives the
 * routine schedule at run time.
 *
 * A group script is loaded with the command
 *
 *   kaiLoadScript <aiInstanceNumber> <groupName> <file.kai>
 *
 * after the primitive holding the group has been spawned. The runtime keeps
 * one binding per (instance number, group alias): the compiled SKaiCompiledGroup,
 * its routine controller and the current waypoint/activity state.
 *
 * Routine waypoints come from a small table file (KaiWaypointsFile):
 *
 *   name;x;y
 *   name;x;y;zone
 *   name;x;y;zone;swim
 *   name;x;y;zone;min;max
 *   name;x;y;zone;swim;min;max
 *
 * The optional radii fields are the min and max arrival radius in metres
 * (NPC-237): an arrival lands on a spot of the ring between min and max
 * around the waypoint, never closer than min; min 0 puts no inner ring on the
 * waypoint and max 0 keeps the default arrival radius of the activity. The
 * radii follow the zone directly, the `swim` flag column only appears when a
 * row uses it.
 *
 * `#` starts a comment, blank lines are ignored, coordinates use the same
 * world units as the primitive CPrimPoint points (metres). The optional
 * zone is a zone name from the AI instance; an empty zone is resolved from
 * x;y through the instance continents at load time and cached in the entry
 * (ZoneId 0 when the point falls in no zone).
 *
 * Budget wiring (NPC-58b): with the cvar KaiBudgetWiring > 0 the ambient
 * chatter updates and the attraction candidate scan / claim search run
 * through the global CKaiBudgetQueue (kai_budget.h) with a per-tick
 * microsecond budget (KaiBudgetMicroseconds). The queue drains inside
 * CAIInstance::update() right after the schedule runner call (no reserved
 * user event or user timer slot is used). With KaiBudgetWiring 0 (default)
 * all calls stay direct, exactly as before the wiring. Task ids are
 * documented at KAI_BUDGET_TASK_ below.
 *
 * At a slot boundary the instance's CKaiScheduleRunner fires the user event
 * user_event_9 on the group (ai_instance.cpp). The runtime moves the group to
 * the row's waypoint with the existing moving profiles (wander for `wander`,
 * a small radius for the other activities), sits down on arrival for `eat` and
 * `sleep`, and then CStateInstance::processStateEvent dispatches the handler
 * bytecode of the compiled script for the event.
 *
 * CVars (group "kai"):
 *   KaiWaypointsFile          waypoint table path (default empty = no file)
 *   kaiRoadsReport            console command, no CVar: report zones, roads
 *                             and waypoint zones of the AI instances (NPC-124)
 *   KaiMealLadleSheet         item sheet held while eating (default louche.sitem;
 *                             empty = off)
 *   KaiRoutineJitterMinutes   slot jitter in minutes (default 15; 0 = off)
 *   KaiRoutineAntiRepeatPercent  anti-repeat percentage (default 0 = off)
 *   KaiSleepPose              sleep slot posture: `rest` (default) or `sit` (NPC-128)
 *   KaiAttractionRadius / Capacity / DurationSeconds / WatchSeconds /
 *   CooldownSeconds / StandRadius   viewer attraction tuning (NPC-77)
 *   KaiAttractionEmoteIntervalSeconds  seconds between viewer reactions
 *                           (default 15; 0 = arrival only, NPC-133)
 *   KaiBudgetWiring         route chatter and attraction work through the
 *                           budget queue (default 0 = off, NPC-58b)
 *   KaiPatrolFile           patrol assignment table path (empty = off,
 *                           NPC-60b); each row names group;plan;route.
 *                           NPC-187 gates patrol to work slots on the route
 *   KaiPostFile             guard shared post table path (empty = off,
 *                           NPC-206); keyed by post id 1..postCount.
 *   KaiDangerRadius         civilian danger response radius in metres
 *                           (default 25, NPC-86b)
 *   KaiDangerRefugeFile     refuge table path (empty = cower in place,
 *                           NPC-86b)
 *   KaiDangerFleeMaxMetres  metres a fleeing civilian walks toward its
 *                           refuge (default 60; 0 = walk all the way to the
 *                           refuge waypoint, NPC-145 S1)
 *   KaiDangerEmoteIntervalSeconds  seconds between cower fear animations
 *                           (default 15; 0 = one emotion per danger episode,
 *                           NPC-132)
 *   KaiJogChancePercent      default percent chance that a free-time
 *                           wander/look row jogs when it has no jog option
 *                           (default 15, NPC-250)
 *   KaiJogSpeedPercent       jogging speed between walk (0) and run (100)
 *                           in percent (default 50, NPC-250)
 *   KaiDangerReevaluateMetres  metres at which a threat near a fleeing or
 *                           cowering NPC makes it flee further (default 15;
 *                           0 = KaiDangerRadius, NPC-247)
 *   KaiDangerMaxHops        further refuge hops per danger episode
 *                           (default 2; 0 = no further hops, NPC-247)
 *   KaiDangerHopCooldownSeconds  seconds between further refuge hops of one
 *                           NPC (default 10, NPC-247)
 *   KaiDangerHopRefuges     comma-separated extra refuge waypoint names for
 *                           further hops (table refuges are always
 *                           candidates, NPC-247)
 *   KaiGuardAssistRadius    guard assist search radius in metres around a
 *                           fight (default 30, NPC-185)
 *   KaiGuardAssistMaxResponders  max guards one fight recruits from that
 *                           radius (default 2, NPC-193)
 *   KaiGuardAssistMinOnPost guards that must stay on post after a dispatch
 *                           (default 1, NPC-193)
 *   KaiGuardAssistAggro     attacker aggro an assisting guard is armed with,
 *                           in [0;1] (default 1, NPC-193)
 *   KaiGuardAssistRefreshSeconds  seconds between attacker aggro refreshes of
 *                           an assisting guard (default 5, NPC-193)
 *   KaiSpeechEpisodeSeconds   seconds one speech episode stays open
 *                           (default 90, NPC-196)
 *   KaiSpeechFollowupSeconds  seconds between two follow-up lines of one
 *                           episode (default 20; 0 = no gap, NPC-196)
 *   KaiSpeechEpisodeMaxLines  lines one episode may speak (default 3;
 *                           0 = unlimited, NPC-196)
 *   KaiSpeechDuplicateSeconds seconds in which the same line never plays
 *                           twice (default 120; 0 = off, NPC-196)
 *   KaiSpeechAlarmRetrySeconds seconds before the same alarm line calls again
 *                           for the same attacker (default 45, NPC-212)
 *   KaiSpeechFearSeconds    seconds between two danger/fear lines of a group
 *                           (default 45, NPC-212)
 *   KaiSpeechGroupSpeakers  group bots that speak one `say` line at once
 *                           (default 1, NPC-196; the native spoke every
 *                           spawned bot before)
 *   KaiDeathNoticePollIntervalSeconds / Radius / GuardRadius / StandRadius /
 *   MaxMourners / MinDutyGuards / DurationSeconds / CooldownSeconds /
 *   EmoteIntervalSeconds    death notice tuning (NPC-189)
 *   KaiSocialRadius         social greeting radius in metres (default 8;
 *                           0 = off, NPC-132)
 *   KaiSocialCooldownSeconds  seconds between greetings of one NPC for one
 *                           player (default 120, NPC-132)
 *   KaiSocialThinkIntervalTicks  ticks between social scans (default 10 = 1 s,
 *                           NPC-132)
 *   KaiMaxSavedVars         saved script variables one script may declare
 *                           (default 8; 0 rejects any `saved` declaration,
 *                           NPC-109)
 *   KaiWitnessRadius        witness FightInSight radius in metres
 *                           (default 20, NPC-131)
 *   KaiWitnessTargetMemorySeconds  seconds a player click stays the recent
 *                           targeter for fight events (default 10; 0 = only
 *                           an active TempPlayer, NPC-131)
 *   KaiFightAwarenessScanSeconds  seconds between scans that let calm NPCs
 *                           entering an ongoing fight react to it (0 =
 *                           every tick, NPC-246)
 *   KaiHostileEmoteCooldownSeconds  seconds between hostile gestures of one
 *                           NPC for one player (default 30; 0 = no cooldown,
 *                           NPC-131)
 *   KaiHoldPositionWaitSeconds  seconds an NPC stays at its routine position
 *                           before it takes a new step (default 300; 0 = hold
 *                           until the next routine slot, NPC-136)
 *   KaiFaunaScripts         allow binding KAI scripts to fauna groups with
 *                           the fauna verb subset (default off, NPC-236)
 *
 * World state wiring (NPC-62b): the existing persistent variable set `kai`
 * (`kai:<flag>`) is read through CKaiWorldState at startup before the first
 * schedule table loads; CKaiWorldState is passed to the routine table loader
 * as IKaiWorldFlagSource, so `if=`/`unless=` rows gate slots. Flag changes
 * are logged by CKaiWorldState.
 *
 * Patrol wiring (NPC-60b/NPC-187): with KaiPatrolFile set, a group matched by
 * name or alias gets its NPC-60 plan and waypoint route. The patrol is
 * routine-gated: it runs only on a work slot whose waypoint is one of the
 * route waypoints, stops when the routine leaves that duty (eat, sleep, free
 * time) and pauses on a fight with the registration kept for resume. Phase
 * callbacks move the group (TRAVEL) or park it (PAUSE/WAIT_SPOT/INTERRUPTED)
 * and fire user event slot 8 (KAI_PATROL::KAI_USER_EVENT_PATROL).
 * destination_reached* calls arrive(); group_despawned unregisters the
 * patroller and releases its spot. Guards assigned to the same plan walk in
 * a lateral formation. The per-instance patrol runners are ticked from
 * updateInstance() (the existing CAIInstance::update() call), so no new timer
 * or extra instance call is needed.
 *
 * Guard post wiring (NPC-64b): guards with a routine register in the
 * per-instance guard table, schedule boundaries go
 * through the guard table (suppressed while engaged), bot_begin_fight and
 * group_under_attack interrupt the post routine, group_attack_end resumes the
 * slot valid at the fight-end minute and re-claims the post spot, and
 * group_despawned stops the routine and releases the post.
 *
 * Gossip wiring (NPC-67b): every binding owns one
 * CKaiGossip digest loaded from the existing persistent variable set
 * `kai_gossip` (CAIScriptDataManager) and saved after every score change.
 * The reaction events player_target_npc and player_follow_npc add score when
 * their reaction gate accepts, the NPC-61 greet line band is derived from the
 * stored score, and two NPCs in a chat slot within KaiGossipExchangeRadius
 * swap rumors (collectRumors/applyRumors) every
 * KaiGossipExchangeIntervalSeconds. Guards use the NPC-87 guard decay.
 *
 * Viewer attractions (NPC-77) are driven by the pure manager in
 * kai_attraction.h; the command kaiAttract starts an event by hand.
 *
 * Hot reload wiring (NPC-75b): every bound script is watched by the
 * service-wide CKaiHotReload. With KaiHotReload set (default off), the
 * watcher scans at its poll interval inside updateInstance(); a changed
 * script is compiled and held pending until the group's next schedule
 * boundary, where the compiled group is swapped, the routine schedule and
 * controller are re-registered and the slot is applied from the new table.
 * A rejected edit keeps the loaded group.
 *
 * Scene wiring (NPC-68b): with KaiSceneFile set (default empty = off) the
 * scene definition file is loaded once and shared by all instances. At a
 * free-time slot boundary the runtime tries each scene whose participants
 * are all free, spawned, bound and not already in a scene or watching an
 * attraction. Scene points are resolved through the waypoint table by
 * shared name or numeric id; the scene owns one freepoint table per
 * instance. TRAVEL moves the participant, SAY faces the next participant
 * and sends the line as say chat, END resumes the routine slot valid at
 * that minute; a fight or a slot change aborts the scene (points released
 * into grace). User event slot 7 fires on participants (KAI_SCENE::KAI_USER_EVENT_SCENE).
 *
 * Gathering wiring (NPC-85b): the KaiGatheringFile timetable (owned by
 * kai_gathering.*, empty = off) is shared by all instances and updated at
 * each schedule boundary with the waypoint resolver; ended events release
 * their viewers through processAttractionReleases. A gathering row's
 * waypoint is either a numeric id or a shared waypoint name.
 *
 * Danger wiring (NPC-86b): every civilian binding (role npc or merchant)
 * registers one CKaiDangerResponses
 * per instance; KaiDangerRefugeFile supplies the from;refuge;zone table. A
 * fight start on a bound NPC makes calm civilians within KaiDangerRadius
 * metres interrupt their routine and walk toward refugeOf, bounded by
 * KaiDangerFleeMaxMetres (default 60 m; 0 = unbounded) so a refugee never
 * crosses zones it cannot route through (cowering in place without a refuge
 * row); destination_reached calls arrival and
 * group_attack_end releases every civilian tied to that fight source and
 * resumes the slot valid at release. Attraction viewers stay put via
 * setAttractionViewer. Guards, givers and trainers are not registered.
 * A threat that comes near a fleeing or cowering civilian (NPC-247) makes it
 * pick a further refuge from the table refuges plus KaiDangerHopRefuges,
 * bounded by KaiDangerMaxHops, KaiDangerHopCooldownSeconds and the flee max
 * distance; shore/swim waypoints are skipped. Guards, givers and trainers
 * stay untouched.
 *
 * Death notice wiring (NPC-189): updateInstance polls bound groups at the
 * configured interval for a living
 * to dead transition. Nearby free NPCs (non-anchored, not busy in a scene,
 * fight, danger, patrol, sleep or another notification) are selected by
 * kai_death_notice.h, moved to a ring around the corpse, interrupted from
 * their routine, and play GRIEF/ALERT catalog animations plus short lines;
 * one civilian reports and one guard responds while enough guards stay on
 * duty. The reaction ends after the configured duration or on respawn,
 * despawn, fight or unbind; participants then resume the routine slot valid
 * at release. The dead victim itself stays silent through the NPC-182 gates.
 *
 * Speech throttle wiring (NPC-196/NPC-212): every script `say` line outside a
 * player interaction runs through the pure KAI_SPEECH::CKaiSpeechThrottle gate,
 * and ambient chatter of a bound group asks the same gate, so all emitters
 * share one speech budget and duplicate memory per group and episode.
 * dispatchStateEvent picks the episode kind of the handler run from the event
 * and the state of the group (alarm on group_under_attack / bot_begin_fight,
 * fight end on group_attack_end, fight while the group is in a fight, danger
 * while a panic response owns it, general otherwise); all conflict kinds share
 * one fight/alarm episode. Alarm lines carry the attacker identity (aggro list,
 * interaction player or target memory), so the same alarm calls once per group
 * and attacker while a new attacker still gets its fresh call. Danger/fear
 * lines are spaced wider (KaiSpeechFearSeconds). Scene beats and death notice
 * lines keep their designed order, are only bounded by the repeat window and
 * never refill the conflict budget. Ambient chatter stays quiet while its
 * group fights or panics, so an alarm call is not buried under camp talk.
 * Groups without a KAI script binding, click dialogue, greetings and shop
 * speech are untouched.
 *
 * Saved variable wiring (NPC-109): a file-level `saved name = <constant>`
 * declaration is an ordinary group variable the handlers read and write like
 * any other variable. At bind time (and at a hot reload swap) the runtime
 * seeds it from the constant of the declaration, or reloads the value stored
 * in the persistent variable set `kai_saved` of the CAIScriptDataManager
 * (variable name "<instance>:<alias>:<name>", typed "n<num>" / "s<text>"),
 * and drops store entries the script no longer declares. After every handler
 * run of dispatchStateEvent the runtime writes back the values that changed,
 * so the group keeps its values across a shard restart. No extra timer and no
 * per-NPC state instance field: the store write reuses the existing
 * persistent variable file.
 */

namespace KAI_RUNTIME
{
	/// One waypoint position in world metres with its resolved zone
	/// (ZoneId 0 = no zone).
	struct SWaypoint
	{
		double X;
		double Y;
		std::string ZoneName;
		NLMISC::TStringId ZoneId;
		// NPC-243: shore or swim site flagged by the trailing `swim` field of
		// a waypoint table row (`name;x;y;zone;swim`). Citizens with a `swim`
		// property take their swim look on arrival here even on dry land.
		bool SwimSite;
		// NPC-237: arrival ring of the waypoint in metres (6th/7th table
		// columns). A group reaches a spot of the ring [MinRadius..MaxRadius]
		// around the waypoint, never inside MinRadius. MinRadius 0 = no inner
		// ring; MaxRadius 0 = the default arrival radius of the activity.
		double MinRadius;
		double MaxRadius;

		SWaypoint() : X(0.0), Y(0.0), ZoneId(NULL), SwimSite(false), MinRadius(0.0), MaxRadius(0.0) {}
		SWaypoint(double x, double y) : X(x), Y(y), ZoneId(NULL), SwimSite(false), MinRadius(0.0), MaxRadius(0.0) {}
		SWaypoint(double x, double y, const std::string &zoneName, NLMISC::TStringId zoneId)
			: X(x), Y(y), ZoneName(zoneName), ZoneId(zoneId), SwimSite(false), MinRadius(0.0), MaxRadius(0.0) {}
	};

	/// NPC-214: seat ring of one fire waypoint. Seats are the waypoints
	/// named `<fire>_seat_<N>` in the waypoint table; SeatWaypointId holds
	/// the waypoint id (1-based table order) by seat number, 0 = absent.
	struct SSeatRing
	{
		uint32 FireWaypointId;
		double FireX;
		double FireY;
		std::vector<uint32> SeatNums;        // ascending seat numbers (spot ids)
		std::vector<uint32> SeatWaypointId;  // seat number -> waypoint id

		SSeatRing() : FireWaypointId(0), FireX(0.0), FireY(0.0) {}
	};

	/// Zone lookup used by the waypoint parser. Implementations map a zone
	/// name to its string id or resolve x;y to the containing NPC zone.
	struct IKaiWaypointZoneResolver
	{
		virtual ~IKaiWaypointZoneResolver() {}
		virtual NLMISC::TStringId zoneIdForName(const std::string &zoneName) const = 0;
		virtual bool zoneForPosition(double x, double y, std::string &zoneName,
			NLMISC::TStringId &zoneId) const = 0;
	};

	/// Result of parsing one waypoint table.
	struct SWaypointParseResult
	{
		bool Ok;
		std::string Error;
		std::vector<std::string> OutsideZoneNames;

		SWaypointParseResult() : Ok(false) {}
	};

	/// NPC-237: one arrival-radius column of the waypoint table. An empty
	/// column means 0; the column must otherwise be a plain number. The
	/// return value is false when the field is no number at all (the caller
	/// reports it as an unknown flag), outNegative marks a number below 0.
	inline bool kaiRadiusColumn(const std::string &field, bool &outNegative, double &outRadius)
	{
		if (field.empty())
		{
			outNegative = false;
			outRadius = 0.0;
			return true;
		}
		char *end = NULL;
		const double value = strtod(field.c_str(), &end);
		if (end == field.c_str() || *end != '\0')
		{
			outNegative = false;
			outRadius = 0.0;
			return false;
		}
		outNegative = value < 0.0;
		outRadius = value;
		return true;
	}

	/// Parse a KaiWaypointsFile table (`name;x;y[;zone[;swim[;min[;max]]]]`).
	/// Explicit zone names must resolve through the resolver or the whole file
	/// is rejected with path:line; an empty zone is resolved from x;y and a
	/// point that falls in no zone loads with ZoneId 0 (listed in
	/// OutsideZoneNames). The arrival radii (NPC-237) sit behind the zone: the
	/// 5th field is the `swim` flag, or the min radius when it holds a number,
	/// so a plain row writes its radii without an empty flag column. The max
	/// follows the min. An empty radius means 0; a negative or unparsable
	/// radius and a min above the max reject the row with path:line.
	inline SWaypointParseResult parseWaypointTable(const std::string &path,
		const std::string &text, const IKaiWaypointZoneResolver &resolver,
		std::map<std::string, SWaypoint> &waypoints, std::vector<std::string> &order)
	{
		SWaypointParseResult result;
		waypoints.clear();
		order.clear();
		size_t lineNumber = 0;
		size_t pos = 0;
		while (pos < text.size())
		{
			++lineNumber;
			const size_t lineEnd = text.find('\n', pos);
			std::string line = text.substr(pos, lineEnd == std::string::npos ? std::string::npos : lineEnd - pos);
			pos = lineEnd == std::string::npos ? text.size() : lineEnd + 1;
			const size_t comment = line.find('#');
			if (comment != std::string::npos)
				line.erase(comment);
			size_t begin = line.find_first_not_of(" \t\r");
			size_t end = line.find_last_not_of(" \t\r");
			line = (begin == std::string::npos) ? std::string() : line.substr(begin, end - begin + 1);
			if (line.empty())
				continue;

			std::vector<std::string> fields;
			size_t fieldPos = 0;
			while (true)
			{
				const size_t sep = line.find(';', fieldPos);
				std::string field = line.substr(fieldPos, sep == std::string::npos ? std::string::npos : sep - fieldPos);
				size_t fb = field.find_first_not_of(" \t\r");
				size_t fe = field.find_last_not_of(" \t\r");
				fields.push_back(fb == std::string::npos ? std::string() : field.substr(fb, fe - fb + 1));
				if (sep == std::string::npos)
					break;
				fieldPos = sep + 1;
			}
			if (fields.size() < 3 || fields.size() > 7)
			{
				result.Error = path + ":" + NLMISC::toString((uint32)lineNumber) + ": expected 'name;x;y[;zone[;swim[;min[;max]]]]'";
				waypoints.clear();
				order.clear();
				return result;
			}
			// NPC-237: which column starts the arrival radii. The 5th field is
			// the `swim` flag, or the min radius when it holds a number, so a
			// plain row needs no empty column for the flag; an empty 5th field
			// with more fields behind it puts the radii in the 6th/7th.
			bool swimFlag = false;
			size_t radiusField = fields.size();
			if (fields.size() >= 5)
			{
				if (fields[4] == "swim")
				{
					swimFlag = true;
					radiusField = 5;
				}
				else if (!fields[4].empty())
					radiusField = 4;
				else if (fields.size() >= 6)
					radiusField = 5;
			}
			if (fields.size() > radiusField + 2)
			{
				result.Error = path + ":" + NLMISC::toString((uint32)lineNumber) + ": expected 'name;x;y[;zone[;swim[;min[;max]]]]'";
				waypoints.clear();
				order.clear();
				return result;
			}
			const std::string &name = fields[0];
			if (name.empty() || name.size() > 64)
			{
				result.Error = path + ":" + NLMISC::toString((uint32)lineNumber) + ": invalid waypoint name";
				waypoints.clear();
				order.clear();
				return result;
			}
			char *endX = NULL;
			char *endY = NULL;
			const double x = strtod(fields[1].c_str(), &endX);
			const double y = strtod(fields[2].c_str(), &endY);
			if (endX == fields[1].c_str() || *endX != '\0' || endY == fields[2].c_str() || *endY != '\0')
			{
				result.Error = path + ":" + NLMISC::toString((uint32)lineNumber) + ": invalid coordinates for '" + name + "'";
				waypoints.clear();
				order.clear();
				return result;
			}
			// NPC-237: the min and max arrival radius. An empty column means 0
			// (no inner ring, the default arrival radius of the activity); a
			// 5th field that is neither `swim` nor a number is an unknown flag,
			// a negative radius and a min above the max reject the row with
			// path:line like the coordinates.
			double minRadius = 0.0;
			double maxRadius = 0.0;
			if (radiusField < fields.size())
			{
				bool negative = false;
				if (!kaiRadiusColumn(fields[radiusField], negative, minRadius))
				{
					// in the 5th field the column could still be a flag, behind
					// the flag column it is a radius column for sure
					result.Error = path + ":" + NLMISC::toString((uint32)lineNumber);
					if (radiusField == 4)
						result.Error += ": unknown waypoint flag '" + fields[radiusField] + "' (only 'swim' is known)";
					else
						result.Error += ": invalid min arrival radius for '" + name + "'";
					waypoints.clear();
					order.clear();
					return result;
				}
				if (negative)
				{
					result.Error = path + ":" + NLMISC::toString((uint32)lineNumber)
						+ ": invalid min arrival radius for '" + name + "'";
					waypoints.clear();
					order.clear();
					return result;
				}
			}
			if (radiusField + 1 < fields.size())
			{
				bool negative = false;
				if (!kaiRadiusColumn(fields[radiusField + 1], negative, maxRadius) || negative)
				{
					result.Error = path + ":" + NLMISC::toString((uint32)lineNumber)
						+ ": invalid max arrival radius for '" + name + "'";
					waypoints.clear();
					order.clear();
					return result;
				}
			}
			if (maxRadius > 0.0 && minRadius > maxRadius)
			{
				result.Error = path + ":" + NLMISC::toString((uint32)lineNumber)
					+ ": min arrival radius " + fields[radiusField] + " is above max "
					+ fields[radiusField + 1] + " for '" + name + "'";
				waypoints.clear();
				order.clear();
				return result;
			}
			SWaypoint spot(x, y);
			spot.SwimSite = swimFlag;
			spot.MinRadius = minRadius;
			spot.MaxRadius = maxRadius;
			const std::string zone = fields.size() >= 4 ? fields[3] : std::string();
			if (!zone.empty())
			{
				const NLMISC::TStringId zoneId = resolver.zoneIdForName(zone);
				if (zoneId == NULL)
				{
					result.Error = path + ":" + NLMISC::toString((uint32)lineNumber) + ": unknown zone '" + zone + "' for '" + name + "'";
					waypoints.clear();
					order.clear();
					return result;
				}
				spot.ZoneName = zone;
				spot.ZoneId = zoneId;
			}
			else
			{
				std::string resolvedName;
				NLMISC::TStringId resolvedId = NULL;
				if (resolver.zoneForPosition(x, y, resolvedName, resolvedId) && resolvedId != NULL)
				{
					spot.ZoneName = resolvedName;
					spot.ZoneId = resolvedId;
				}
				else
					result.OutsideZoneNames.push_back(name);
			}
			if (waypoints.find(name) == waypoints.end())
				order.push_back(name);
			waypoints[name] = spot;
		}
		result.Ok = true;
		return result;
	}

	/// NPC-237: arrival spot of a waypoint with an arrival ring. Returns the
	/// CNpcZonePlaceNoPrim destination (outSpot) and wander radius (outRadius)
	/// that make every arrival fall inside [MinRadius..MaxRadius] metres of
	/// the waypoint. MinRadius 0 and MaxRadius 0 keep the move unchanged (the
	/// circle of callerRadius centred on the waypoint). MaxRadius alone shrinks
	/// or widens that circle. With MinRadius above 0 the destination circle is
	/// centred on a hashed direction of the waypoint at the ring middle, its
	/// radius spans the ring, so no arrival lands inside MinRadius. The
	/// direction is deterministic per (alias, Ryzom day, position): the same
	/// group re-enters the same ring spot on a re-applied slot, another group
	/// at the same waypoint stands at another spot of the ring.
	inline void kaiWaypointArrivalSpot(const SWaypoint &spot, double callerRadius,
		uint32 alias, uint32 ryzomDay, SWaypoint &outSpot, double &outRadius)
	{
		outSpot = spot;
		outRadius = callerRadius;
		const double minR = spot.MinRadius > 0.0 ? spot.MinRadius : 0.0;
		double maxR = spot.MaxRadius > 0.0 ? spot.MaxRadius : 0.0;
		if (minR <= 0.0)
		{
			if (maxR > 0.0)
				outRadius = maxR;
			return;
		}
		if (maxR <= minR)
			maxR = minR + (callerRadius > 0.0 ? callerRadius : 1.0);
		// position-mixed stream key: two groups at one waypoint share the key,
		// different waypoints of one group get different ring directions
		const uint32 ix = (uint32)(sint32)(spot.X * 8.0);
		const uint32 iy = (uint32)(sint32)(spot.Y * 8.0);
		uint32 key = ix * 0x9E3779B9u + iy;
		key ^= key >> 15;
		key *= 0x85EBCA6Bu;
		key ^= key >> 13;
		const uint16 streamKey = (uint16)(key >> 16) ^ (uint16)(key & 0xFFFFu);
		const uint32 roll = KAI_SCHEDULE::kaiDayHash(alias, ryzomDay, streamKey,
			KAI_SCHEDULE::KAI_HASH_STREAM_WAYPOINT_RING);
		const double angle = (double)roll * (6.283185307179586 / 4294967296.0);
		outSpot.X = spot.X + std::cos(angle) * (minR + maxR) * 0.5;
		outSpot.Y = spot.Y + std::sin(angle) * (minR + maxR) * 0.5;
		outRadius = (maxR - minR) * 0.5;
	}

	/// Routine posture of a KAI NPC (NPC-128). REST is the AFK sleep pose.
	enum EKaiRoutinePosture
	{
		KAI_POSTURE_NORMAL,
		KAI_POSTURE_SIT,
		KAI_POSTURE_REST
	};

	/// Parse the KaiSleepPose CVar value: only `rest` selects REST, everything
	/// else stays on the default SIT.
	inline EKaiRoutinePosture kaiSleepPostureFromSetting(const std::string &value)
	{
		return value == "rest" ? KAI_POSTURE_REST : KAI_POSTURE_SIT;
	}

	/// Posture a routine slot asks for: sleep uses the configured sleep pose,
	/// eat always sits, every other activity stands.
	inline EKaiRoutinePosture kaiRoutinePosture(uint8 activity, EKaiRoutinePosture sleepPosture)
	{
		if (activity == KAI_SCHEDULE::KAI_ACT_SLEEP)
			return sleepPosture == KAI_POSTURE_REST ? KAI_POSTURE_REST : KAI_POSTURE_SIT;
		if (activity == KAI_SCHEDULE::KAI_ACT_EAT)
			return KAI_POSTURE_SIT;
		return KAI_POSTURE_NORMAL;
	}

	/// Map a compiled slot posture option (NPC-135) onto a runtime posture.
	inline EKaiRoutinePosture kaiRoutinePostureFromSlot(uint8 slotPosture)
	{
		switch (slotPosture)
		{
		case KAI_SCHEDULE::KAI_SLOT_POSTURE_SIT: return KAI_POSTURE_SIT;
		case KAI_SCHEDULE::KAI_SLOT_POSTURE_REST: return KAI_POSTURE_REST;
		default: return KAI_POSTURE_NORMAL;
		}
	}

	/// A boundary wake-up returns to NORMAL from SIT and REST alike.
	inline EKaiRoutinePosture kaiPostureAfterWakeup(EKaiRoutinePosture posture)
	{
		(void)posture;
		return KAI_POSTURE_NORMAL;
	}

	/// NPC-182: a bot may speak or play an emote only while spawned, not in
	/// DEATH mode and with positive current HP.
	inline bool kaiBotAliveForSpeech(bool spawned, bool aliveMode, sint32 currentHitPoints)
	{
		return spawned && aliveMode && currentHitPoints > 0;
	}

	/// NPC-182: a group may speak only while at least one bot is alive.
	inline bool kaiGroupAliveForSpeech(uint32 livingBots)
	{
		return livingBots > 0;
	}

	/// NPC-182: sleep routine slot (click interactions stay silent).
	inline bool kaiRoutineSleeping(bool hasSlot, uint8 activity)
	{
		return hasSlot && activity == KAI_SCHEDULE::KAI_ACT_SLEEP;
	}

	/// SLEEP-DESPAWN: a routine NPC may leave the world at its sleep waypoint only
	/// in a sleep slot, and while no higher layer owns it.
	inline bool kaiSleepDespawnAllowed(bool hasSlot, uint8 activity,
		bool interrupted, bool busy, bool inFight)
	{
		return hasSlot && activity == KAI_SCHEDULE::KAI_ACT_SLEEP
			&& !interrupted && !busy && !inFight;
	}

	/// NPC-211: how close to the sleep waypoint a sleeping group must be before
	/// it despawns. The sleep move holds the group at 0.5 m; the wander profile
	/// can drop a bot a metre off the point, so 2 m is the arrival tolerance.
	const double KAI_SLEEP_DESPAWN_ARRIVAL_RADIUS = 2.0;

	/// NPC-211: an arrival event despawns a sleeping group only at the point its
	/// sleep slot names. Arrival events are generic: a relief handover or a fight
	/// return reports destination_reached at a guard post while a sleep slot is
	/// active, and despawning there drops the guard beside the chief instead of
	/// at the apartment portal.
	inline bool kaiSleepArrivedAtPoint(bool hasWaypoint, double centerX, double centerY,
		double waypointX, double waypointY)
	{
		if (!hasWaypoint)
			return false;
		const double dx = centerX - waypointX;
		const double dy = centerY - waypointY;
		return dx * dx + dy * dy <= KAI_SLEEP_DESPAWN_ARRIVAL_RADIUS * KAI_SLEEP_DESPAWN_ARRIVAL_RADIUS;
	}


	/// SLEEP-DESPAWN: a sleeping despawned group returns once the routine holds a
	/// slot again that is not sleep (or no slot at all).
	inline bool kaiSleepRespawnDue(bool sleepDespawned, bool hasSlot, bool hasRow, uint8 activity)
	{
		if (!sleepDespawned)
			return false;
		if (!hasSlot || !hasRow)
			return true;
		return activity != KAI_SCHEDULE::KAI_ACT_SLEEP;
	}

	/// NPC-223: async apartment sleep wake state machine. The group service
	/// spawns bots asynchronously, so a spawn request can return with zero
	/// living bots. The state stays pending, retries on a tick interval and
	/// finishes exactly once when bots exist.
	const uint64 KAI_SLEEP_WAKE_RETRY_TICKS = 10; // 1 s
	const uint32 KAI_SLEEP_WAKE_WARN_ATTEMPTS = 30;

	enum EKaiSleepWakeAction
	{
		KAI_SLEEP_WAKE_NONE,
		KAI_SLEEP_WAKE_REQUEST,
		KAI_SLEEP_WAKE_WAIT,
		KAI_SLEEP_WAKE_RETRY,
		KAI_SLEEP_WAKE_FINISH,
		KAI_SLEEP_WAKE_DROP
	};

	struct SKaiSleepWakeState
	{
		bool Despawned;
		bool Pending;
		uint64 NextRetryTick;
		uint32 Attempts;
		bool Warned;

		SKaiSleepWakeState()
			: Despawned(false)
			, Pending(false)
			, NextRetryTick(0)
			, Attempts(0)
			, Warned(false)
		{
		}
	};

	inline EKaiSleepWakeAction kaiSleepWakeStep(SKaiSleepWakeState &state, uint64 nowTick,
		bool canSpawn, uint32 livingBots, uint64 retryTicks)
	{
		if (!state.Despawned)
			return KAI_SLEEP_WAKE_NONE;
		if (!canSpawn)
		{
			state = SKaiSleepWakeState();
			return KAI_SLEEP_WAKE_DROP;
		}
		if (livingBots > 0)
		{
			state = SKaiSleepWakeState();
			return KAI_SLEEP_WAKE_FINISH;
		}
		if (state.Pending && nowTick < state.NextRetryTick)
			return KAI_SLEEP_WAKE_WAIT;
		const bool retry = state.Pending;
		state.Pending = true;
		state.NextRetryTick = nowTick + retryTicks;
		++state.Attempts;
		return retry ? KAI_SLEEP_WAKE_RETRY : KAI_SLEEP_WAKE_REQUEST;
	}

	/// True once when a pending wake used up its attempts without a living bot;
	/// the caller logs one warning and then stays quiet.
	inline bool kaiSleepWakeWarnDue(SKaiSleepWakeState &state, uint32 warnAfterAttempts)
	{
		if (!state.Despawned || !state.Pending || state.Warned)
			return false;
		if (state.Attempts < warnAfterAttempts)
			return false;
		state.Warned = true;
		return true;
	}

	/// NPC-183: a bot whose world position lies on the water map flag must
	/// not play KAI animation emotes. An invalid position counts as land so
	/// missing map data keeps the previous behavior.
	inline bool kaiBotInWater(bool worldPositionValid, bool waterFlag)
	{
		return worldPositionValid && waterFlag;
	}

	/// NPC-183: animation emotes are allowed only for living bots on land.
	inline bool kaiBotEmoteAllowed(bool living, bool inWater)
	{
		return living && !inWater;
	}

	inline const char *kaiPostureName(EKaiRoutinePosture posture)
	{
		switch (posture)
		{
			case KAI_POSTURE_SIT: return "sit";
			case KAI_POSTURE_REST: return "rest";
			default: return "normal";
		}
	}

	/// Road routing counters (NPC-126/NPC-127).
	struct SKaiRoadCounters
	{
		uint32 Routed;
		uint32 NoPath;
		uint32 NoZone;

		SKaiRoadCounters() : Routed(0), NoPath(0), NoZone(0) {}
	};

	/// Result of one script load.
	struct SLoadResult
	{
		bool Ok;
		std::string Error;
		std::vector<KAI_SCRIPT::SDiagnostic> Diagnostics;

		SLoadResult() : Ok(false) {}
	};

	/// Budget task ids used by the wiring (NPC-58b); kai_budget.h leaves
	/// the id space to the enqueuing code.
	static const TKaiBudgetTask KAI_BUDGET_TASK_AMBIENT = 1;    // chatter update of the instance
	static const TKaiBudgetTask KAI_BUDGET_TASK_ATTRACTION = 2; // attraction candidate scan and claim search

	/// The service-wide KAI script runtime (one instance per process).
	/// Implements the budget queue drain handler (NPC-58b).
	class CKaiScriptRuntime : public IKaiBudgetHandler
	{
	public:
		static CKaiScriptRuntime &instance();

		/// Read the waypoint table from a file. Returns false and sets error
		/// when the file cannot be read or has a bad line.
		bool loadWaypoints(const std::string &path, std::string &error);

		/// Load and compile a .kai script, bind it to a group of the given
		/// instance and register its routine with the instance schedule runner.
		SLoadResult bindScript(CAIInstance &instance, CGroup &group, const std::string &path);

		/// Remove all bindings (service release / tests).
		void clear();

		/// AUDIT-153: group teardown hook, called from ~CGroupNpc. A group can
		/// be destroyed without ever firing a despawn event: the leveldesign
		/// file reload path (CAISActions::closeFile deletes the alias), the
		/// bad-instance removal (CAIS::warnBadInstanceMsgImp) and the service
		/// release all destroy the group object. Drops the script binding of
		/// the group and everything the runtime keys by (instance, alias), so a
		/// later alias or instance number cannot inherit the state of the dead
		/// group. Groups without a KAI script are ignored.
		void forgetGroup(CAIInstance &instance, uint32 groupAlias);

		/// AUDIT-153: instance teardown hook, called from ~CAIInstance.
		/// createAIInstance accepts a freed instance number again, so a new
		/// instance would take over the module state of the dead one; nothing
		/// keyed by the instance number alone may outlive its instance.
		void forgetInstance(CAIInstance &instance);

		/// True when at least one group is bound to this script runtime.
		size_t bindingCount() const { return _BindingIndex.size(); }

		/// Loaded waypoint table (loads from KaiWaypointsFile on first use).
		const std::map<std::string, SWaypoint> &waypoints()
		{
			ensureWaypoints();
			return _Waypoints;
		}

		/// Current absolute Ryzom tick (see kai_schedule.h).
		static uint64 currentRyzomTick();

		/// Combat attacker memory (NPC-208): the combat report hook records
		/// which player attacked which AI bot, keyed by the hit bot's data set
		/// row index. findCombatAttacker returns the attacker's player row
		/// index, or 0 when no report is held within the memory window. The
		/// memory is a bounded cache of recent reports, not a combat log.
		void recordCombatAttack(uint32 victimRowIndex, uint32 attackerPlayerRowIndex, uint64 tick);
		uint32 findCombatAttacker(uint32 victimRowIndex, uint64 nowTick) const;

		/// Event hook called from CStateInstance::processStateEvent for every
		/// state event of a group. Runs the compiled handler bytecode of the
		/// bound group, if any, and handles routine arrival.
		void dispatchStateEvent(CStateInstance *stateInstance, const std::string &eventName);

		/// Slot boundary hook from CAIInstance::onKaiScheduleTransition before
		/// the group's user_event_9 is fired. minuteOfDay and boundaryTick are
		/// the boundary's minute and tick (NPC-112): with a stagger the wake
		/// runs later, possibly on the next day, so the day for slot and hash
		/// decisions comes from boundaryTick, not from the current tick.
		void onScheduleBoundary(CAIInstance &instance, uint32 groupAlias, uint16 minuteOfDay, uint64 boundaryTick);

		/// Per-tick instance hook for anchored role break windows.
		void updateInstance(CAIInstance &instance, uint64 nowRyzomTick);

		/// Per-tick ambient chatter hook from CAIInstance::update() (NPC-58b).
		/// KaiBudgetWiring 0 (default): direct CKaiAmbient::update call, the
		/// behavior from before the wiring. >0: enqueue the instance chatter
		/// task and drain the budget queue with KaiBudgetMicroseconds.
		void tickAmbient(CAIInstance &instance, uint64 nowRyzomTick);

		/// Budget queue counters for the bench and the cost log (NPC-58b).
		const CKaiBudgetQueue &budgetQueue() const { return _Budget; }

		/// Drain handler (NPC-58b): runs the task of one drained entry,
		/// false when the entry was dropped (unknown task, gone instance).
		virtual bool processEntry(const TKaiBudgetEntry &entry);

		/// True while the group is away from its routine watching an
		/// attraction event (NPC-77): ambient gaze leaves it alone.
		bool isGroupWatching(uint32 instanceNumber, uint32 groupAlias) const;

		/// NPC-134: true while the group has an active KAI patrol.
		bool isGroupOnPatrol(uint32 instanceNumber, uint32 groupAlias) const;

		/// NPC-132: true when the bound group may play a passive social
		/// greeting: routine slot is free-time or gap, not interrupted, and the
		/// group is not watching, in a scene or in danger.
		bool isGroupFreeForSocial(uint32 instanceNumber, uint32 groupAlias) const;
		/// NPC-132: true when witness memory (NPC-131) holds a hostile
		/// score for the player.
		bool isPlayerHostileToGroup(uint32 instanceNumber, uint32 groupAlias,
			uint32 playerIndex, uint64 nowTick);
		/// NPC-172: the gossip and witness score this group holds of a player,
		/// decayed to nowTick (the raw impression, thresholds in kai_witness.h).
		/// 0 for a group without binding; the
		/// script layer reads it as kaiPlayerTone (nf_kai.cpp).
		sint32 playerWitnessScore(uint32 instanceNumber, uint32 groupAlias,
			uint32 playerIndex, uint64 nowTick);

		/// NPC-194: witness attribution of a player taunt (CAITauntMsg from EGS).
		/// A taunt is a hostile act by the player, so the taunted NPC stores a
		/// Taunt impression of the player and every bound NPC in sight stores
		/// one too - guards and citizens agree on who provoked the fight. The
		/// impression decays with the digest; repeated taunts accumulate up to
		/// the witness cap, bounded by KaiWitnessTauntCooldownSeconds per NPC
		/// and player. Returns the new score of the taunted NPC, 0 when the
		/// group has no binding or the taunt is in cooldown.
		sint32 witnessTaunt(CAIInstance &instance, uint32 groupAlias,
			uint32 playerId, uint64 nowTick);

		/// Called by the script speech natives while a player interaction
		/// event (player_target_npc / player_follow_npc) is running. Returns
		/// false when the NPC is still in the click speech cooldown for the
		/// player of the current interaction. The cooldown is decided once
		/// when the interaction starts, so all lines of one dialogue play
		/// together and repeated clicks stay quiet.
		bool consumeInteractionSpeech(CStateInstance *stateInstance);

		/// NPC-196/NPC-212: gate for script speech outside a player interaction,
		/// called by the `say` natives with the line they are about to speak.
		/// Returns false when the shared per-group episode throttle drops the
		/// line. Click dialogue keeps the NPC-137 interaction gate and groups
		/// without a KAI script binding (legacy BRAF sheets) are not gated at
		/// all.
		bool consumeScriptSpeech(CStateInstance *stateInstance, const std::string &lineKey);

		/// NPC-196: how many bots of the group speak one `say` line, decided in
		/// the same step as the line itself so one utterance runs one gate
		/// decision. Returns 0 when the line is dropped, `botCount` when the
		/// gate is off or the group is not bound (the behavior before the gate),
		/// else 1..KaiSpeechGroupSpeakers. `outStartBot` is the rotating index
		/// of the first speaking bot inside the living bots of the group.
		uint32 scriptSpeechSpeakers(CStateInstance *stateInstance, const std::string &lineKey,
			uint32 botCount, uint32 &outStartBot);

		/// Road move counters for the routine log and bench (NPC-126).
		const SKaiRoadCounters &roadCounters() const { return _RoadCounters; }

		/// Routine controller of a bound group, for the read-only KAI
		/// natives (nf_kai.cpp, NPC-93); NULL when the group has no binding.
		const KAI_SCHEDULE::CKaiRoutineController *routineController(uint32 instanceNumber, uint32 groupAlias) const
		{
			const SBinding *binding = findBinding(instanceNumber, groupAlias);
			return binding != NULL ? &binding->Controller : NULL;
		}

	private:
		struct SKey
		{
			uint32 InstanceNumber;
			uint32 GroupAlias;

			SKey() : InstanceNumber(0), GroupAlias(0) {}
			SKey(uint32 instanceNumber, uint32 groupAlias)
				: InstanceNumber(instanceNumber), GroupAlias(groupAlias)
			{
			}

			bool operator==(const SKey &other) const
			{
				return InstanceNumber == other.InstanceNumber && GroupAlias == other.GroupAlias;
			}
		};

		struct SKeyHash
		{
			size_t operator()(const SKey &key) const
			{
				return (size_t)key.InstanceNumber * 2654435761u ^ ((size_t)key.GroupAlias * 2246822519u);
			}
		};

		struct SInteractionKey
		{
			uint32 InstanceNumber;
			uint32 GroupAlias;
			uint32 PlayerIndex;

			SInteractionKey() : InstanceNumber(0), GroupAlias(0), PlayerIndex(0) {}
			SInteractionKey(uint32 instanceNumber, uint32 groupAlias, uint32 playerIndex)
				: InstanceNumber(instanceNumber), GroupAlias(groupAlias), PlayerIndex(playerIndex)
			{
			}

			bool operator<(const SInteractionKey &other) const
			{
				if (InstanceNumber != other.InstanceNumber)
					return InstanceNumber < other.InstanceNumber;
				if (GroupAlias != other.GroupAlias)
					return GroupAlias < other.GroupAlias;
				return PlayerIndex < other.PlayerIndex;
			}
		};

		// NPC-248: the no-kill regret of a witness episode that broke off (the
		// attacker stepped into water, the chase lost him) waits instead of being
		// written the moment the fight ends: the attacker must stay hostile for
		// KaiWitnessNoKillSofteningSeconds, the way the aggro side keeps him with
		// AggroAttackerMemorySeconds.
		struct SPendingWitnessSoftening
		{
			KAI_WITNESS::EWitnessKind Kind;
			uint64 EpisodeTick; // witness store tick of the episode the regret belongs to
			uint64 ApplyTick;   // earliest tick the regret may be written
			SPendingWitnessSoftening() : Kind(KAI_WITNESS::Attack), EpisodeTick(0), ApplyTick(0) {}
		};

		// NPC-114: the parts that the schedule runner, guard posts, danger
		// responses and the patrol runner keep pointers to live in stable
		// blocks, so a vector growth never invalidates those pointers. The
		// binding itself keeps references to its stable block.
		struct SStableBinding
		{
			KAI_SCRIPT::SKaiCompiledGroup Group;
			KAI_SCHEDULE::CKaiRoutineController Controller;
			KAI_PATROL::SKaiPatrolPlan PatrolPlan;
		};

		struct SBinding
		{
			KAI_SCRIPT::SKaiCompiledGroup &Group;
			KAI_SCHEDULE::CKaiRoutineController &Controller;
			KAI_PATROL::SKaiPatrolPlan &PatrolPlan;
			// AUDIT-154: the stable slot these references bind to, so
			// eraseBindingAt can hand it back to the free list.
			SStableBinding *Stable;
			uint32 InstanceNumber;
			uint32 GroupAlias;
			std::string GroupName;
			std::string FilePath;
			bool HasApplied;
			size_t LastRow;
			bool PendingSit;
			EKaiRoutinePosture PendingPosture;
			// NPC-214: seat of a fire ring held for the current sit slot.
			bool HasSeat;
			uint32 SeatCellId;
			uint32 SeatNum;
			// NPC-214: fire position of the ring the group sits at, for the
			// facing towards the fire on arrival; set on overflow spots too.
			bool HasSeatFire;
			double SeatFireX;
			double SeatFireY;
			// NPC-237: sit and look moves face the waypoint centre on
			// arrival. applyActivity sets the fields when it issues the
			// move, the arrival event applies and clears them. moveGroupTo
			// clears the flag on every other move, so scene, guard post,
			// watch and patrol moves keep their forced facings; seat-ring
			// sitters keep the NPC-214 facing towards the fire.
			bool HasArrivalFace;
			double ArrivalFaceX;
			double ArrivalFaceY;
			bool BreakAway;
			uint32 BreakDay;
			// NPC-116: last day/minute the break window check ran for this
			// binding; repeated ticks inside one minute do no work.
			uint32 BreakCheckDay;
			uint16 BreakCheckMinute;
			KAI_ROLES::SKaiBreakPlan BreakPlan;
			bool HasBreakPlan;
			bool Watching;
			uint32 WatchingEventId;
			bool WatchingArrived; // NPC-133: viewer reached the watching spot
			uint64 NextViewerEmoteTick; // NPC-133: next viewer reaction tick, 0 = none
			uint32 ViewerEmoteCount; // NPC-133: viewer reaction step
			bool HasPatrol;
			bool PatrolRegistered;
			bool PatrolPaused; // NPC-187: fight pause owns the routine, registration kept
			uint32 SceneId; // NPC-68b: active scene id, 0 when not in a scene
			uint32 DangerThreatAlias; // NPC-86b: fight source alias that made this NPC flee, 0 = none
			uint64 NextDangerEmoteTick; // NPC-132: next cower fear animation tick, 0 = none
			KAI_RUN::CKaiRunState RunBoost; // NPC-185: owned `running` parameter reasons
			bool Jogging; // NPC-250: free-time jog parameter is active
			bool GuardResponding; // NPC-185: guard is running to a nearby fight
			uint32 GuardResponseSourceAlias; // NPC-185: fight source alias the guard responds to
			bool GuardResponseDispatched; // NPC-185: source binding already sent its responders
			bool GuardResponseResumePending; // NPC-185: resume routine after responder fight end
			uint64 NextGuardResponseAggroTick; // NPC-193: next attacker aggro refresh of the response, 0 = arm now
			bool FightKilled; // NPC-133: the group killed a target in this fight
			uint32 FightKills; // NPC-133: kills counted in this fight
			uint32 FightStartAlive; // NPC-133: living bots at fight start, 0 = no snapshot
			NLMISC::TStringId LastWaypointZone; // NPC-126: zone of the waypoint last sent to
			bool HasRoadContinuation; // NPC-126: road path reached end zone, exact spot wander pending
			bool RoadContinuationActive; // NPC-126: exact spot wander in progress
			uint32 RoadContinuationCycle; // NPC-126: game cycle the follow path reached its end zone
			SWaypoint RoadTarget; // NPC-126: exact waypoint spot after the road path
			double RoadRadius; // NPC-126: routine radius for the exact spot wander
			bool RoadHold; // NPC-136: exact spot wander holds the position instead
			uint32 RoadHoldTicks; // NPC-136: hold duration in ticks (0 = hold forever)
			std::vector<SWaypoint> PatrolRoute;
			std::vector<std::string> PatrolRouteNames; // NPC-187: gate route waypoint names
			std::string PatrolPlanFile; // NPC-187: plan path, crew key for formation
			KAI_GOSSIP::CKaiGossip Gossip; // NPC-67b: per-NPC digest persisted in the kai_gossip set
			uint32 LastTargetPlayerId; // NPC-131: last player that clicked/followed this NPC
			uint64 LastTargetTick; // NPC-131: tick of that click/follow
			bool WitnessEpisodeActive; // NPC-131: witness pass already ran for this fight episode
			uint32 WitnessEpisodePlayerId; // AUDIT-145 S4: player of the current fight episode
			uint64 WitnessEpisodeTick; // AUDIT-145 S4: witness store tick of the episode
			uint32 WitnessWatchedPlayerId; // AUDIT-145 S4: player seen fighting nearby
			uint64 WitnessWatchedTick; // AUDIT-145 S4: witness store tick for that fight
			bool DeathParticipant; // NPC-189: binding is part of a death notice ring or guard response
			uint32 LastLivingCount; // NPC-189: living bots seen at the last death scan
			bool DeathNoticed; // NPC-189: death reaction already started for the current death
			bool SleepDespawned; // SLEEP-DESPAWN: bots despawned at the sleep waypoint, waiting to wake
			bool SleepWakePending; // NPC-223: async sleep wake requested, waiting for the bots
			uint64 SleepWakeNextRetryTick; // NPC-223: next spawn retry tick while a wake is pending
			uint32 SleepWakeAttempts; // NPC-223: spawn requests sent for the current wake
			bool SleepWakeWarned; // NPC-223: slow-wake warning already logged
			bool GuardWakePending; // NPC-226: alarm wake requested, waiting for the quarter spawn
			uint32 GuardWakeSourceAlias; // NPC-226: alarm episode source that woke this guard
			uint64 GuardWakeNextRetryTick; // NPC-226: next spawn retry tick while pending
			bool Fauna; // NPC-236: binding belongs to a fauna group; the NPC per-tick and event machinery must not run on it

			// NPC-109: one cache entry per saved variable of the compiled group,
			// in group.SavedVars order. Id is the mapped variable name the handler
			// bytecode uses, Key the store key, Stored the encoded value last
			// written, so a sync writes only the changed values.
			struct SSavedVarState
			{
				NLMISC::TStringId Id;
				std::string Key;
				std::string Stored;

				SSavedVarState() : Id(NULL) {}
			};
			std::vector<SSavedVarState> SavedVarStates;

			explicit SBinding(SStableBinding &stable)
				: Group(stable.Group)
				, Controller(stable.Controller)
				, PatrolPlan(stable.PatrolPlan)
				, Stable(&stable)
				, InstanceNumber(0)
				, GroupAlias(0)
				, HasApplied(false)
				, LastRow(0)
				, PendingSit(false)
				, PendingPosture(KAI_POSTURE_NORMAL)
				, HasSeat(false)
				, SeatCellId(0)
				, SeatNum(0)
				, HasSeatFire(false)
				, SeatFireX(0.0)
				, SeatFireY(0.0)
				, HasArrivalFace(false)
				, ArrivalFaceX(0.0)
				, ArrivalFaceY(0.0)
				, BreakAway(false)
				, BreakDay(0xFFFFFFFFu)
				, BreakCheckDay(0xFFFFFFFFu)
				, BreakCheckMinute(0xFFFFu)
				, HasBreakPlan(false)
				, Watching(false)
				, WatchingEventId(0)
				, WatchingArrived(false)
				, NextViewerEmoteTick(0)
				, ViewerEmoteCount(0)
				, HasPatrol(false)
				, PatrolRegistered(false)
				, PatrolPaused(false)
				, SceneId(0)
				, DangerThreatAlias(0)
				, NextDangerEmoteTick(0)
				, Jogging(false)
				, GuardResponding(false)
				, GuardResponseSourceAlias(0)
				, GuardResponseDispatched(false)
				, GuardResponseResumePending(false)
				, NextGuardResponseAggroTick(0)
				, FightKilled(false)
				, FightKills(0)
				, FightStartAlive(0)
				, LastWaypointZone(NULL)
				, HasRoadContinuation(false)
				, RoadContinuationActive(false)
				, RoadContinuationCycle(0)
				, RoadRadius(1.0)
				, RoadHold(false)
				, RoadHoldTicks(0)
				, LastTargetPlayerId(0)
				, LastTargetTick(0)
				, WitnessEpisodeActive(false)
				, WitnessEpisodePlayerId(0)
				, WitnessEpisodeTick(0)
				, WitnessWatchedPlayerId(0)
				, WitnessWatchedTick(0)
				, DeathParticipant(false)
				, LastLivingCount(0)
				, DeathNoticed(false)
				, SleepDespawned(false)
				, SleepWakePending(false)
				, SleepWakeNextRetryTick(0)
				, SleepWakeAttempts(0)
				, SleepWakeWarned(false)
				, GuardWakePending(false)
				, GuardWakeSourceAlias(0)
				, GuardWakeNextRetryTick(0)
				, Fauna(false)
			{
			}
		};

		// NPC-114: flat binding storage; lookup goes through the key index and
		// per-instance lists hold binding indices, not pointers. The stable
		// blocks are freed in clear(); entries are never moved.
		static const size_t KAI_STABLE_BINDING_BLOCK_SIZE = 64;
		std::vector<std::unique_ptr<SStableBinding[]> > _StableBindingBlocks;
		size_t _StableBindingCount;
		SStableBinding *allocateStableBinding();
		void clearStableBindings();
		// AUDIT-154: eraseBindingAt hands the stable slot and the binding index
		// to these free lists, allocateStableBinding and constructBinding take
		// them back. Bind/despawn churn reuses both instead of growing forever.
		std::vector<SStableBinding *> _FreeStableSlots;
		std::vector<uint32> _FreeBindingIndices;
		std::vector<SBinding> _Bindings;
		std::unordered_map<SKey, uint32, SKeyHash> _BindingIndex;
		// NPC-113: per-instance binding index in alias order (the old map
		// walk order).
		std::map<uint32, std::vector<uint32> > _InstanceBindings;
		std::map<std::string, SWaypoint> _Waypoints;
		std::vector<std::string> _WaypointOrder; // file order, 1-based numeric id
		// NPC-214: seat rings for fire waypoints and their seat leases. The
		// cell id combines the instance number and the fire waypoint id, so
		// rings of different instances never share a cell.
		std::map<std::string, SSeatRing> _SeatRings;
		KAI_FREEPOINT::CKaiFreepoints _SeatSpots;
		SKaiRoadCounters _RoadCounters; // NPC-126
		std::map<SInteractionKey, uint32> _InteractionSpeechTicks;
		SInteractionKey _CurrentInteraction;
		bool _InteractionSpeechActive;
		bool _InteractionSpeechAllowed;
		// NPC-196/NPC-212: the shared speech gate of the bound groups, the
		// episode kind dispatchStateEvent picked for the handler run speaking
		// now, and the attacker key of an alarm line.
		KAI_SPEECH::CKaiSpeechThrottle _SpeechThrottle;
		KAI_SPEECH::EEpisodeKind _SpeechEpisodeKind;
		uint32 _SpeechAttackerKey;
		KAI_SPEECH::SThrottleConfig speechThrottleConfig() const;
		// The binding whose script speech the gate judges, NULL when the gate is
		// off, the group is not bound, or a player interaction owns the speech.
		const SBinding *speechGateBinding(CStateInstance *stateInstance);
		// One gate decision for one line of one bound group. episodeGate false
		// bounds the line only by the repeat window, so scripted lines (scene
		// beats, death notice) keep their designed order.
		bool gateScriptLine(const SBinding &binding, const std::string &lineKey,
			KAI_SPEECH::EEpisodeKind kind, bool episodeGate);
		// NPC-196: busy check the ambient chatter asks (KAI_AMBIENT's
		// GroupSpeechBusy), installed with the ambient registration.
		static bool ambientGroupBusyForSpeech(CAIInstance &aiInstance, uint32 groupAlias);
		// NPC-212: ambient chatter gate (KAI_AMBIENT's GroupSpeechGate), routes
		// camp talk through the shared per-group speech budget and duplicate
		// memory of the script speech throttle.
		static bool ambientSpeechGate(CAIInstance &aiInstance, uint32 groupAlias, const std::string &lineKey);
		bool _WaypointsLoaded;
		std::map<SInteractionKey, uint64> _HostileEmoteTicks; // NPC-131: per NPC/player hostile gesture cooldown
		std::map<SInteractionKey, uint64> _TauntWitnessTicks; // NPC-194: per NPC/player taunt witness cooldown
		std::map<SInteractionKey, SPendingWitnessSoftening> _PendingWitnessSoftenings; // NPC-248: delayed no-kill regrets

		// Budget wiring (NPC-58b): one global queue, pool allocated once on
		// the first enqueue, drained per tick inside CAIInstance::update().
		CKaiBudgetQueue _Budget;
		bool _BudgetReady;
		bool _BudgetFirstTask;
		void enqueueBudgetTask(uint32 instanceNumber, TKaiBudgetTask task);
		void drainBudget();

		// Patrol wiring (NPC-60b): assignment table and one runner per instance.
		struct SInstancePatrol
		{
			CKaiScriptRuntime *Runtime;
			uint32 InstanceNumber;
			KAI_PATROL::CKaiPatrolRunner Runner;
			KAI_FREEPOINT::CKaiFreepoints Spots;
			SInstancePatrol() : Runtime(NULL), InstanceNumber(0) {}
		};
		std::vector<KAI_PATROL::SKaiPatrolAssignment> _PatrolAssignments;
		std::map<uint32, SInstancePatrol> _PatrolInstances;
		bool _PatrolAssignmentsLoaded;
		bool _WorldStateLogged;
		void logWorldStateFlags();

		// Reaction wiring (NPC-61b): one reaction gate per instance.
		std::map<uint32, KAI_REACTION::CKaiReactions> _Reactions;
		KAI_REACTION::CKaiReactions &reactionsFor(uint32 instanceNumber);

		// Guard post wiring (NPC-64b): one guard table per instance.
		std::map<uint32, KAI_GUARD_POST::CKaiGuardPosts> _GuardPosts;
		KAI_GUARD_POST::CKaiGuardPosts &guardsFor(uint32 instanceNumber);

		// Guard relief wiring (NPC-206): per-instance handover state over the
		// shared post table (KaiPostFile), keyed by post id (1..postCount).
		struct SReliefPostRuntime
		{
			uint32 Coverer;            // alias covering the post and holding its spot claim
			bool IncomingDispatched;   // incoming was sent to the post in the lead window
			bool HasDeferredBoundary;  // outgoing boundary deferred while the handover is pending
			uint32 DeferredAlias;
			uint16 DeferredMinute;
			uint8 DeferredDayType;
			SReliefPostRuntime()
				: Coverer(0), IncomingDispatched(false), HasDeferredBoundary(false)
				, DeferredAlias(0), DeferredMinute(0), DeferredDayType(0)
			{
			}
		};
		struct SInstanceRelief
		{
			KAI_RELIEF::CKaiReliefPosts Posts;
			KAI_FREEPOINT::CKaiFreepoints Spots;
			std::map<uint32, uint32> AliasPost;          // bound alias -> post id
			std::map<uint32, SReliefPostRuntime> PostRuntime;
			bool Configured;
			SInstanceRelief() : Configured(false) {}
		};
		std::map<uint32, SInstanceRelief> _ReliefStates;
		SInstanceRelief *findRelief(uint32 instanceNumber);
		SInstanceRelief &reliefFor(uint32 instanceNumber);
		uint16 reliefPostForGroup(CAIInstance &instance, SBinding &binding);
		void reliefUnbind(uint32 instanceNumber, uint32 alias);
		void updateRelief(CAIInstance &instance, uint64 nowTick);
		bool reliefDeferOutgoingBoundary(CAIInstance &instance, const SBinding &binding, uint16 minuteOfDay, uint8 dayType);
		void reliefApplyDeferredBoundary(CAIInstance &instance, uint32 postId, uint64 nowTick);
		void reliefOnArrival(CAIInstance &instance, const SBinding &binding, uint64 nowTick);
		bool reliefNextDutyStart(const SBinding &binding, uint32 postId, uint16 jitterMinutes, uint64 nowTick, uint64 &boundaryTick) const;

		// Scene wiring (NPC-68b).
		struct SInstanceScenes
		{
			CKaiScriptRuntime *Runtime;
			uint32 InstanceNumber;
			KAI_SCENE::CKaiScenes Scenes;
			KAI_FREEPOINT::CKaiFreepoints Spots;
			std::vector<uint32> SceneDefOrder; // NPC-102b: def indices in start order
			bool SceneDefOrderRanked;         // NPC-102b: order sorted by relations once
			SInstanceScenes() : Runtime(NULL), InstanceNumber(0), SceneDefOrderRanked(false) {}
		};
		std::vector<KAI_SCENE::SKaiSceneDef> _SceneDefs;
		bool _ScenesLoaded;
		std::map<uint32, SInstanceScenes> _SceneInstances;
		void ensureScenesLoaded();
		void buildSceneDefOrder(SInstanceScenes &state);
		SInstanceScenes &scenesFor(CAIInstance &instance);
		void updateScenes(CAIInstance &instance, uint64 nowTick);
		void tryStartScenes(CAIInstance &instance, uint64 nowTick);
		bool isSceneParticipantAt(uint32 alias, uint64 nowTick) const;
		void abortScene(CAIInstance &instance, uint32 sceneId, uint64 nowTick, bool resumeRoutine, const char *reason);
		void applySceneBeat(CAIInstance &instance, const KAI_SCENE::SKaiSceneBeat &event, uint64 nowTick);
		static void sceneCallback(const KAI_SCENE::SKaiSceneBeat &event);
		// NPC-178: scene crowd attraction at the first point.
		void startSceneCrowd(CAIInstance &instance, uint32 sceneId, const KAI_SCENE::SKaiSceneDef &def, uint64 nowTick);
		void endSceneCrowd(CAIInstance &instance, uint32 sceneId, uint64 nowTick);

		// Relations wiring (NPC-102b): relation table behind scene pairing and
		// gossip. An empty table leaves both at their old behaviour.
		KAI_RELATIONS::CKaiRelations _Relations;
		bool _RelationsLoaded;
		void ensureRelationsLoaded();
		// Alias -> group name over the bindings of the instance the relation
		// helper is currently resolving for (GRelationsInstanceContext).
		static const char *relationGroupName(uint32 alias);

		// Gathering wiring (NPC-85b).
		KAI_GATHERING::CKaiGatherings _Gatherings;
		bool _GatheringsLogged;
		void updateGatherings(CAIInstance &instance, uint64 nowTick);
		static bool gatheringWaypointCoords(uint16 waypoint, double &x, double &y);
		static bool gatheringWaypointNameCoords(const std::string &waypoint, double &x, double &y);
		bool resolveWaypoint(uint16 id, const std::string &name, SWaypoint &out);

		// Death notice wiring (NPC-189): per-instance mourning rings and guard reports.
		std::map<uint32, KAI_DEATH_NOTICE::CKaiDeathNotices> _DeathNotices;
		std::map<uint32, uint64> _DeathNextPollTick;
		KAI_DEATH_NOTICE::CKaiDeathNotices &deathNoticesFor(uint32 instanceNumber);
		KAI_DEATH_NOTICE::CKaiDeathNotices *findDeathNotices(uint32 instanceNumber);
		void updateDeathNotices(CAIInstance &instance, uint64 nowTick);
		void triggerDeathNotice(CAIInstance &instance, uint32 victimAlias, double corpseX, double corpseY, uint64 nowTick);
		void processDeathReleases(CAIInstance &instance, uint64 nowTick, const std::vector<KAI_DEATH_NOTICE::SKaiDeathRelease> &released, uint32 skippedAlias);
		void resumeAfterDeathNotice(CAIInstance &instance, uint32 alias, uint64 nowTick);
		void sendDeathNoticeAction(CAIInstance &instance, const KAI_DEATH_NOTICE::SKaiDeathAction &action, double corpseX, double corpseY, uint64 nowTick);

		// Guard wake wiring (NPC-226): sleeping guards fetched from their quarters.
		std::map<uint32, KAI_GUARD_WAKE::CKaiGuardWakes> _GuardWakes;
		KAI_GUARD_WAKE::CKaiGuardWakes &guardWakesFor(uint32 instanceNumber);
		KAI_GUARD_WAKE::CKaiGuardWakes *findGuardWakes(uint32 instanceNumber);
		void requestGuardWake(CAIInstance &instance, uint32 sourceAlias, double alarmX, double alarmY,
			KAI_GUARD_WAKE::EKaiWakeKind kind, uint64 nowTick, const char *why);
		void updateGuardWakes(CAIInstance &instance, uint64 nowTick);
		void finalizeGuardWake(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void cancelGuardWakePending(CAIInstance &instance, SBinding &binding, uint64 nowTick, const char *reason);
		void releaseWokenGuard(CAIInstance &instance, SBinding &binding, uint64 nowTick, const char *reason);
		void endGuardWakeEpisode(CAIInstance &instance, uint32 sourceAlias, uint64 nowTick, const char *reason);

		// Danger wiring (NPC-86b): per-instance civilian danger responses.
		std::map<uint32, KAI_DANGER::CKaiDangerResponses> _Dangers;
		std::map<uint32, uint64> _FightAwarenessNextScanTick; // NPC-246: per-instance scan throttle
		KAI_DANGER::CKaiRefugeTable _DangerRefugeTable;
		bool _DangerLoaded;
		bool _DangerLogged;
		void ensureDangerLoaded();
		KAI_DANGER::CKaiDangerResponses &dangerFor(uint32 instanceNumber);
		KAI_DANGER::CKaiDangerResponses *findDanger(uint32 instanceNumber);
		void triggerDanger(CAIInstance &instance, CGroup &source, uint64 nowTick);
		void arriveDanger(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void releaseDangerForThreat(CAIInstance &instance, uint32 threatAlias, uint64 nowTick);
		void sendDangerEmote(SBinding &binding, CGroup *group, bool fear, uint64 nowTick);

		// Run boost and guard assist wiring (NPC-185/NPC-193).
		void beginRunBoost(CAIInstance &instance, SBinding &binding,
			KAI_RUN::EKaiRunReason reason, const char *why, uint64 nowTick);
		void endRunBoost(CAIInstance &instance, SBinding &binding,
			KAI_RUN::EKaiRunReason reason, bool inFight, const char *why, uint64 nowTick);
		void flushRunBoost(CAIInstance &instance, SBinding &binding, const char *why, uint64 nowTick);
		void resetRunBoost(CAIInstance &instance, SBinding &binding, const char *why, uint64 nowTick);
		void applyJogging(SBinding &binding, CGroupNpc *npc, CSpawnGroupNpc *spawn,
			bool jog, const char *why, uint64 nowTick);
		void triggerGuardResponse(CAIInstance &instance, CGroup &source, uint64 nowTick, bool rescan = false);
		void updateFightAwareness(CAIInstance &instance, uint64 nowTick);
		void tryDangerReroute(CAIInstance &instance, CGroup &source, double sx, double sy, uint64 nowTick);
		void dispatchGuardResponse(CAIInstance &instance, SBinding &binding, CGroupNpc &npc,
			CGroup &source, float distanceMetres, uint64 nowTick);
		void refreshGuardResponseAggro(CAIInstance &instance, SBinding &binding, CGroupNpc &source,
			uint64 nowTick, uint32 refreshSeconds);
		void releaseGuardResponses(CAIInstance &instance, uint32 sourceAlias, uint64 nowTick);
		void releaseGuardResponseForBinding(CAIInstance &instance, SBinding &binding, uint64 nowTick,
			bool inFight, const char *reason);
		void updateGuardResponses(CAIInstance &instance, uint64 nowTick);
		void resumeRoutineAfterGuardResponse(CAIInstance &instance, SBinding &binding, uint64 nowTick,
			const char *reason);

		// Combat attacker memory (NPC-208): hit bot row index -> (attacker
		// player row index, tick of the last report). Bounded cache; when the
		// cap is reached the oldest entry is dropped.
		static const uint32 MaxCombatAttackers = 512;
		std::map<uint32, std::pair<uint32, uint64> > _CombatAttackers;

		// Hot reload wiring (NPC-75b).
		KAI_HOT_RELOAD::CKaiHotReload _HotReload;
		void applyReloadedGroup(CAIInstance &instance, SBinding &binding, const KAI_SCRIPT::SKaiCompiledGroup &group, uint64 nowTick);

		// Gossip wiring (NPC-67b): persistence, score updates, pair-chat rumors.
		std::map<uint32, uint64> _LastGossipExchangeTick;
		void loadGossip(SBinding &binding);
		void saveGossip(const SBinding &binding) const;
		void updateGossip(CAIInstance &instance, uint64 nowRyzomTick);
		void exchangeGossip(SBinding &a, SBinding &b, CGroup *aGroup, CGroup *bGroup, uint64 nowTick);
		// NPC-241: one audible rumor line per pair exchange, shared throttle
		void speakGossipExchange(SBinding &a, SBinding &b, CGroup *aGroup, CGroup *bGroup, uint64 nowRyzomTick);

		// Saved variable wiring (NPC-109): seed or load at bind time and at a
		// hot reload swap, write back what the handlers changed.
		void initSavedVars(SBinding &binding, CStateInstance *stateInstance);
		void syncSavedVars(SBinding &binding, CStateInstance *stateInstance);
		void dropSavedVars(const SBinding &binding);

		// Event chain wiring (NPC-63b): one chain runner per instance.
		struct SChainRuntime
		{
			KAI_EVENT_CHAIN::SKaiRegionChain Def;
			uint32 Id;
			std::map<std::string, std::string> LastVars;
			SChainRuntime() : Id(0) {}
		};
		struct SInstanceChains
		{
			CKaiScriptRuntime *Runtime;
			uint32 InstanceNumber;
			KAI_EVENT_CHAIN::CKaiEventChains Runner;
			std::map<uint32, SChainRuntime> Chains;
			// Next tick the external chain variables are polled on
			// (KaiChainVarPollIntervalSeconds, 0 = every tick).
			uint64 NextVarPollTick;
			SInstanceChains() : Runtime(NULL), InstanceNumber(0), NextVarPollTick(0) {}
		};
		std::vector<KAI_EVENT_CHAIN::SKaiRegionChain> _ChainDefs;
		bool _ChainsLoaded;
		std::map<uint32, SInstanceChains> _EventChains;
		void ensureChainsLoaded();
		SInstanceChains &chainsFor(uint32 instanceNumber);
		void ensureInstanceChains(CAIInstance &instance, uint64 nowTick);
		void updateChains(CAIInstance &instance, uint64 nowTick);
		void handleChainEvent(CAIInstance &instance, const std::string &eventName, uint64 nowTick);
		void handleChainTransition(SInstanceChains &state, uint32 chainId, uint8 oldState, uint8 newState, uint64 nowTick);
		static void chainCallback(void *context, uint32 chainId, uint8 oldState, uint8 newState);
		bool loadPatrolAssignments(std::string &error);
		void ensurePatrolAssignments();
		bool configurePatrol(SBinding &binding);
		bool startPatrol(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void stopPatrol(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		SInstancePatrol &patrolState(CAIInstance &instance);
		void updatePatrol(CAIInstance &instance, uint64 nowTick);
		void patrolArrive(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		static		void patrolCallback(void *context, uint32 alias, uint32 pointIndex, uint8 phase);
		void handlePatrolPhase(SInstancePatrol &state, uint32 alias, uint32 pointIndex, uint8 phase);
		bool patrolDutyAllowed(const SBinding &binding) const;
		void syncPatrolGate(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void pausePatrolForFight(CAIInstance &instance, SBinding &binding, uint64 nowTick, const std::string &eventName);
		void finishPatrolPause(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void patrolFormation(const SBinding &binding, uint32 &slot, uint32 &count) const;
		void handleReactionEvent(CAIInstance &instance, CGroup &group, const std::string &eventName, uint64 nowTick, bool &suppressHandlers);
		void handleWitnessEvent(CAIInstance &instance, CGroup &group, SBinding &binding, const std::string &eventName, uint64 nowTick);
		void handleWitnessFightEnd(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		// NPC-248: apply the pending no-kill regrets that have matured
		void updateWitnessNoKillSoftening(CAIInstance &instance, uint64 nowTick);
		void handleHostileEmote(CAIInstance &instance, CGroup &group, SBinding &binding, const KAI_GUARD_POST::CKaiGuardPosts *guards, uint64 nowTick);
		void handleFightEmote(SBinding &binding, CGroup &group, uint64 nowTick);
		void sendAttractionViewerEmote(CAIInstance &instance, SBinding &binding, bool arrival, uint64 nowTick);

		CKaiScriptRuntime();

		void ensureWaypoints();
		const SWaypoint *findWaypoint(const std::string &name) const;

		/// NPC-214: rebuild the seat rings from the waypoint table (runs with
		/// every successful loadWaypoints), and look one up by fire name.
		void buildSeatRings();
		const SSeatRing *findSeatRing(const std::string &fireName) const;
		/// NPC-214: leave the seat this binding holds, if any (grace 0).
		void releaseSeat(SBinding &binding, uint64 nowTick);

		void applyRoutineSlot(SBinding &binding, CAIInstance &instance, uint64 nowTick);
		void applyGuardOutfit(SBinding &binding, CGroupNpc *npc, bool hasSlot,
			uint8 activity, bool forcedDuty);
		bool sleepDespawnAllowed(const SBinding &binding, CGroup *group, KAI_DANGER::CKaiDangerResponses *danger) const;
		void despawnSleepGroup(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		void respawnSleepGroup(CAIInstance &instance, SBinding &binding, uint64 nowTick);
		bool applyActivity(SBinding &binding, CAIInstance &instance, uint64 nowTick, bool breakAway);
		void moveGroupTo(CGroupNpc *group, const SWaypoint &spot, double radiusMetres,
			bool hold = false, uint32 holdTicks = 0);
		void refreshBreakPlan(SBinding &binding, uint32 ryzomDay);
		void applyBreakWindow(SBinding &binding, CAIInstance &instance, uint64 nowTick);

		void indexBinding(const SKey &key, uint32 bindingIndex);
		void unindexBinding(uint32 instanceNumber, uint32 alias);
		void eraseBindingAt(uint32 bindingIndex);
		// AUDIT-154: new binding appended at the end, or rebuilt in a freed slot.
		uint32 constructBinding(SStableBinding &stable);
		// AUDIT-153: the unregister sequence of one binding, shared by the
		// rebind path of bindScript and the teardown hooks.
		void releaseBinding(CAIInstance &instance, uint32 bindingIndex, bool resumeRoutine, const char *reason);
		const std::vector<uint32> *instanceBindingIndices(uint32 instanceNumber) const;

		// NPC-77 viewer attraction points.
		SBinding *findBinding(uint32 instanceNumber, uint32 alias);
		const SBinding *findBinding(uint32 instanceNumber, uint32 alias) const;
		// NPC-137: a group that is watching, in a scene, fleeing or interrupted
		// by a schedule gap must not speak in a click interaction.
		bool groupInterrupted(const SBinding &binding) const;
		// NPC-182: true while the binding is in the sleep slot or REST posture.
		bool groupSleeping(const SBinding &binding) const;
		void updateAttractions(CAIInstance &instance, uint64 nowRyzomTick);
		void runAttractions(CAIInstance &instance, uint64 nowRyzomTick); // body, direct or from a drained entry
		void handleAttractionEvent(CAIInstance &instance, CGroup &group, const std::string &eventName, uint64 nowTick);
		void collectAttractionCandidates(CAIInstance &instance, std::vector<KAI_ATTRACTION::SKaiAttractionCandidate> &out);
		void processAttractionAssignments(CAIInstance &instance, uint64 nowTick, const std::vector<KAI_ATTRACTION::SKaiAttractionAssignment> &assignments);
		void processAttractionReleases(CAIInstance &instance, uint64 nowTick, const std::vector<KAI_ATTRACTION::SKaiAttractionRelease> &releases);
		// NPC-116: scratch buffers reused on every attraction tick; clear()
		// keeps the capacity so the active path does no vector allocation.
		std::vector<KAI_ATTRACTION::SKaiAttractionRelease> _AttractionReleased;
		std::vector<KAI_ATTRACTION::SKaiAttractionCandidate> _AttractionCandidates;
		std::vector<KAI_ATTRACTION::SKaiAttractionAssignment> _AttractionAssignments;
	};
}

#endif // KAI_SCRIPT_RUNTIME_H
