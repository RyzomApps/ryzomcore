// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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
 *   scene;<name>;<cooldownTicks>   starts a scene, 0..10000 ticks
 *   point;<waypointId>             one per participant (2..3 points)
 *   npc;<alias>                    participants (2..3)
 *   say;<text>                     lines (1..8), spoken in order
 *
 * Lines starting with `#` are comments. Points and participants pair up by
 * order: participant i stands on point i.
 */

namespace KAI_SCENE
{

	// One beat every 10 s.
	const uint32 KAI_SCENE_BEAT_TICKS = 100;

	// Extra lease time held beyond the scene end before the grace starts.
	const uint32 KAI_SCENE_LEASE_MARGIN_TICKS = 30;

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
		uint16 Waypoint; // travel point (SAY: the speaker's point)
		uint8 BeatIndex; // beat number for SAY, 0 otherwise
		std::string Line; // say text (empty for TRAVEL and END)
	};

	/// Callback invoked per event, in scene id order, TRAVEL before beats.
	typedef void (*SceneCallback)(const SKaiSceneBeat &event);

	struct SKaiSceneDef
	{
		std::string Name;
		std::vector<uint16> Points;
		std::vector<uint32> Participants;
		std::vector<std::string> Lines;
		uint32 CooldownTicks;
	};

	/// Parse a scene definition file. Whole-file reject with `file:line:`
	/// errors. Returns the definitions in file order.
	bool parseScenes(const std::string &text, const std::string &file, std::vector<SKaiSceneDef> &scenes, std::string &error);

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
