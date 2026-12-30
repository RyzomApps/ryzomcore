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

#ifndef KAI_SCENE_H
#define KAI_SCENE_H

#include "nel/misc/types_nl.h"

#include <map>
#include <utility>
#include <vector>

#include "kai_freepoint.h"
#include "kai_schedule.h"

/*
 * KAI NPC-to-NPC scenes (NPC-68)
 * ==============================
 *
 * A small staged conversation between 2-3 NPCs: they travel to standing
 * points (freepoint markers, NPC-42), then alternate `say` beats, each
 * speaker facing the next participant. The whole run lasts
 * KAI_SCENE_BEAT_TICKS ticks per line. After a run every pair of
 * participants enters a cooldown (per scene definition), so the same
 * scene - and any scene sharing a pair - does not repeat until the
 * cooldown ran out (Skyrim scenes, Immersive Citizens).
 *
 * The runner holds no positions: the integrator (script runtime, NPC-74)
 * receives TRAVEL events at scene start (participant -> waypoint) and
 * drives the movement layer; SAY events carry the speaker, the facing
 * target and the line text; END closes the scene and releases the points
 * into their retention grace (NPC-66). The integrator maps SAY to the
 * group chat verbs and, if the scene script listens, to a
 * trigger_event slot (0..8) - no new engine feature.
 *
 * Scene definition file (whole file rejected on any error, `file:line:`):
 *
 *   scene;<name>[;<cooldownTicks>] starts a scene, 0..10000 ticks (default 3000)
 *   day;<any|workday|festival>     optional start day type (default any)
 *   window;<HH:MM>;<HH:MM>         optional start window (default whole day),
 *                                  start inclusive, end exclusive, start < end
 *   point;<waypointId>|<name>      one per participant (2..3 points)
 *   npc;<alias>                    participants (2..3)
 *   emote;<name>                   optional (NPC-130), attaches to the next say
 *   say;<text>                     lines (1..8), spoken in order
 *   crowd;<radius>;<capacity>      optional (NPC-178): open an attraction at
 *                                  the first point when the scene starts, so
 *                                  free-time NPCs come closer and watch; radius
 *                                  1..100 m, capacity 1..16
 *
 * `day;` and `window;` restrict when a scene may start. They keep shared
 * participants from competing for several scenes over the same free-time
 * hours (and keep festival-only scenes off workdays).
 *
 * `crowd;` ties an audience to the visible scene itself: the runtime starts
 * an attraction event at the first point for the scene duration and ends it
 * when the scene ends or aborts, so viewers return to the routine slot valid
 * at that moment. Scenes are skipped as viewer candidates while in a scene.
 *
 * An `emote;` directive must be immediately followed by a `say;` line in the
 * same scene; the name must be a catalog animation (doc/kai_emote_catalog.md).
 * The beat carries it in SKaiSceneBeat::Emote and the runtime plays it after
 * the line when KaiSceneEmotes is on. Max lines counts say lines only.
 *
 * Lines starting with `#` are comments. Points and participants pair up by
 * order: participant i stands on point i. A point is either a numeric
 * waypoint id (0..65535) or a shared waypoint name from the runtime table
 * (`[A-Za-z0-9_.:-]`, max 64 chars), so every NPC can meet at the shared
 * POIs. Named points carry the name in KAI_SCENE_SAY / KAI_SCENE_TRAVEL
 * events; the integrator resolves it through the waypoint table.
 *
 * User event slot 7 belongs to scenes (KAI_USER_EVENT_SCENE).
 */

namespace KAI_SCENE
{

	// Day mask and daily start window defaults (all day, any day type).
	const uint8 KAI_SCENE_DEFAULT_DAY_MASK = KAI_SCHEDULE::KAI_DAY_ANY;
	const uint16 KAI_SCENE_DEFAULT_WINDOW_START = 0;
	const uint16 KAI_SCENE_DEFAULT_WINDOW_END = KAI_SCHEDULE::KAI_MINUTES_PER_DAY;

	// One beat every 10 s.
	const uint32 KAI_SCENE_BEAT_TICKS = 100;

	// User event fired on scene participants (start, SAY beat, END).
	const uint8 KAI_USER_EVENT_SCENE = 7;

	// Extra lease time held beyond the scene end before the grace starts.
	const uint32 KAI_SCENE_LEASE_MARGIN_TICKS = 30;

	// NPC-178: scene crowd attraction. The event id namespace sits above the
	// group alias and gathering id ranges. Capacity shares the attraction cap.
	const uint32 KAI_SCENE_CROWD_EVENT_BASE = 0x60000000u;
	const uint32 KAI_SCENE_MAX_CROWD_RADIUS = 100;
	const uint32 KAI_SCENE_MAX_CROWD_CAPACITY = 16;

	const uint32 KAI_SCENE_DEFAULT_COOLDOWN_TICKS = 3000; // 5 min
	const uint32 KAI_SCENE_MAX_COOLDOWN_TICKS = 10000;
	const size_t KAI_SCENE_MIN_PARTICIPANTS = 2;
	const size_t KAI_SCENE_MAX_PARTICIPANTS = 3;
	const size_t KAI_SCENE_MIN_LINES = 1;
	const size_t KAI_SCENE_MAX_LINES = 8;

	enum ESceneEventKind
	{
		KAI_SCENE_TRAVEL = 0, // at start, once per participant
		KAI_SCENE_SAY,        // one beat
		KAI_SCENE_END         // scene finished, points released into grace
	};

	struct SKaiSceneBeat
	{
		ESceneEventKind Kind;
		uint32 SceneId;
		uint32 Speaker; // participant for TRAVEL and SAY
		uint32 Facing;  // participant to face (SAY: next one; TRAVEL: 0)
		uint16 Waypoint; // numeric travel point (0 for a named point)
		std::string PointName; // named travel point (empty for a numeric point)
		uint8 BeatIndex; // beat number for SAY, 0 otherwise
		std::string Line; // say text (empty for TRAVEL and END)
		std::string Emote; // NPC-130: optional animation emote of a SAY beat
	};

	/// Callback invoked per event, in scene id order, TRAVEL before beats.
	typedef void (*SceneCallback)(const SKaiSceneBeat &event);

	struct SKaiSceneDef
	{
		std::string Name;
		std::vector<uint16> Points;
		std::vector<std::string> PointNames; // parallel to Points; empty = numeric
		std::vector<uint32> Participants;
		std::vector<std::string> Lines;
		std::vector<std::string> Emotes; // NPC-130: parallel to Lines, empty = none
		uint32 CooldownTicks;
		uint8 DayMask;       // KAI_SCHEDULE day mask; default any day type
		uint16 WindowStart;  // minute of day, inclusive
		uint16 WindowEnd;    // minute of day, exclusive (1440 = midnight)
		uint32 CrowdRadius;   // NPC-178: 0 = no crowd attraction
		uint32 CrowdCapacity; // NPC-178: viewing spots, 0 = no crowd attraction

		SKaiSceneDef()
			: CooldownTicks(0)
			, DayMask(KAI_SCENE_DEFAULT_DAY_MASK)
			, WindowStart(KAI_SCENE_DEFAULT_WINDOW_START)
			, WindowEnd(KAI_SCENE_DEFAULT_WINDOW_END)
			, CrowdRadius(0)
			, CrowdCapacity(0)
		{
		}
	};

	/// Freepoint spot id of point `index`: the numeric id, or a stable hash
	/// of the shared waypoint name for a named point (0 when out of range).
	inline uint32 pointSpotId(const SKaiSceneDef &def, size_t index)
	{
		if (index >= def.Points.size())
			return 0;
		if (index >= def.PointNames.size() || def.PointNames[index].empty())
			return def.Points[index];
		const std::string &name = def.PointNames[index];
		uint32 hash = 2166136261u; // FNV-1a 32 bit
		for (size_t i = 0; i < name.size(); ++i)
		{
			hash ^= (uint32)(unsigned char)name[i];
			hash *= 16777619u;
		}
		return hash == 0 ? 1u : hash;
	}

	/// Attraction event id of a scene crowd (NPC-178).
	inline uint32 crowdEventId(uint32 sceneId)
	{
		return KAI_SCENE_CROWD_EVENT_BASE + sceneId;
	}

	/// Parse a scene definition file. Whole-file reject with `file:line:`
	/// errors. Returns the definitions in file order.
	bool parseScenes(const std::string &text, const std::string &file, std::vector<SKaiSceneDef> &scenes, std::string &error);

	/// True when the scene definition's day type and daily window allow a
	/// start at nowTick (the runtime checks this before claiming points).
	bool sceneAllowedAt(const SKaiSceneDef &def, uint64 nowTick);

	class CKaiScenes
	{
	public:
		/// Add a definition; scene id is 1-based insertion order.
		uint32 addScene(const SKaiSceneDef &def);
		size_t sceneCount() const { return _Defs.size(); }
		const SKaiSceneDef &sceneDef(uint32 sceneId) const { return _Defs[sceneId - 1]; }

		/// Start a scene at nowTick: claim each participant's point (lease
		/// covers the whole run plus margin, default grace) and stamp the
		/// pair cooldowns. False when the scene is unknown or active, a
		/// point is held or reserved by someone else, or any participant
		/// pair is cooling down; claims made before a failed claim are
		/// rolled back without grace. TRAVEL events are emitted through the
		/// callback on success.
		bool startScene(uint32 sceneId, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick, SceneCallback callback);

		bool isActive(uint32 sceneId) const;
		bool pairCoolingDown(uint32 aliasA, uint32 aliasB, uint64 nowTick) const;

		/// Advance beats: fires due SAY events and END at the scene end
		/// (points released into grace). Callback per event, scene id order.
		void update(uint64 nowTick, SceneCallback callback);

		/// Stop an active scene early (fight took a participant over):
		/// release the points into grace, no END event. The pair cooldowns
		/// stay stamped.
		void abort(uint32 sceneId, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick);

		void clear();

	private:
		struct SActive
		{
			uint32 SceneId;
			uint64 StartTick;
			uint8 BeatIndex;
			uint64 NextBeatTick;
		};

		std::vector<SKaiSceneDef> _Defs;
		std::map<uint32, SActive> _Active;
		std::map<std::pair<uint32, uint32>, uint64> _PairCooldowns;

		uint64 sceneEndTick(const SActive &active) const;
		void stampPairs(const SKaiSceneDef &def, uint64 nowTick);
		bool pairsCoolingDown(const SKaiSceneDef &def, uint64 nowTick) const;
	};

} // namespace KAI_SCENE

#endif // KAI_SCENE_H
