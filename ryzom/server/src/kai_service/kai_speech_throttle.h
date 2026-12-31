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

#ifndef KAI_SPEECH_THROTTLE_H
#define KAI_SPEECH_THROTTLE_H

#include "nel/misc/types_nl.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI script speech throttle (NPC-196)
 * =====================================
 *
 * Script `say` lines hang on state events, and one combat episode fires those
 * events again and again: a fight re-fires group_under_attack and
 * bot_begin_fight on every new hit, a call-for-help chain re-fires its user
 * event on every neighbour. Without a gate the same alarm line lands on the
 * chat channel once per firing, and - because the `say` native speaks through
 * every spawned bot of the group - once per bot on top of that. The gate
 * turns one episode into one clear call plus occasional follow-ups.
 *
 * The class is pure: it holds only the per-group speech memory and decides
 * utterances from a config the integrator (kai_script_runtime.cpp) reads from
 * the CVars. The integrator supplies the line key (phrase id or raw sentence)
 * and the episode kind, and it keeps the NPC-137 click-dialogue gate for
 * player interactions: click dialogue, greetings and shop speech never run
 * through this throttle.
 *
 * Rules, per group and episode kind:
 *  - an episode of one kind stays open for `EpisodeSeconds`; a new kind or an
 *    expired episode opens a new episode with a fresh line budget, so the
 *    closing line of a short fight is not silenced by the attack call;
 *  - the first line of an episode is spoken, follow-ups of the same episode
 *    only after `FollowupSeconds`;
 *  - an episode speaks at most `MaxLines` lines (0 = unlimited);
 *  - a line already spoken inside `DuplicateSeconds` never plays again, which
 *    catches the alternating repeat of two alarm lines and outlives the
 *    episode it was spoken in.
 *
 * The memory is bounded: entries older than the configured windows are swept
 * when the map grows past KAI_SPEECH_ENTRY_MAX, and the integrator drops the
 * entry of a group when its binding goes away.
 */
namespace KAI_SPEECH
{
	// Which kind of episode a spoken line belongs to. The kinds only name the
	// episode; the windows and the budget are the shared config.
	enum EEpisodeKind
	{
		KAI_SPEECH_EPISODE_GENERAL = 0,   // routine or user-event speech outside a fight
		KAI_SPEECH_EPISODE_FIGHT_START,   // group_under_attack / bot_begin_fight handlers
		KAI_SPEECH_EPISODE_FIGHT,         // other script speech while the group fights
		KAI_SPEECH_EPISODE_FIGHT_END,     // group_attack_end handlers
		KAI_SPEECH_EPISODE_DANGER,        // speech while a panic response owns the group
		KAI_SPEECH_EPISODE_SCENE,         // scripted scene lines
		KAI_SPEECH_EPISODE_DEATH,         // death notice lines
		KAI_SPEECH_EPISODE_COUNT
	};

	const char *episodeKindName(EEpisodeKind kind);

	// Outcome of one gate decision.
	enum ESpeechGate
	{
		KAI_SPEECH_ALLOW = 0,
		KAI_SPEECH_SUPPRESS_DUPLICATE, // this line was already spoken in the window
		KAI_SPEECH_SUPPRESS_INTERVAL,  // too close to the previous spoken line
		KAI_SPEECH_SUPPRESS_BUDGET     // the episode has spoken its share of lines
	};

	const char *speechGateName(ESpeechGate gate);

	// KAI ticks are 10 per Ryzom second (kai_schedule.h).
	static const uint32 KAI_SPEECH_TICKS_PER_SECOND = 10;
	// Recent lines remembered per group for the duplicate window.
	static const uint32 KAI_SPEECH_RECENT_LINES = 4;
	// Hard cap of the per-group speech memory before a sweep runs.
	static const uint32 KAI_SPEECH_ENTRY_MAX = 4096;

	struct SThrottleConfig
	{
		uint32 EpisodeSeconds;   // how long one episode of a kind stays open
		uint32 FollowupSeconds;  // minimum gap between two spoken lines
		uint32 MaxLines;         // lines per episode, 0 = unlimited
		uint32 DuplicateSeconds; // window in which a line does not repeat, 0 = off

		SThrottleConfig()
			: EpisodeSeconds(90), FollowupSeconds(20), MaxLines(3), DuplicateSeconds(120)
		{
		}
	};

	// Decision gate for one utterance of one group.
	class CKaiSpeechThrottle
	{
	public:
		CKaiSpeechThrottle() : _AllowedCount(0), _SuppressedCount(0) {}

		// Decide one utterance. `lineKey` is the spoken line (phrase id or raw
		// sentence), `nowTick` the absolute Ryzom tick. KAI_SPEECH_ALLOW means
		// the line may go to the chat channel; the other values say why it is
		// dropped. `episodeGate` false checks only the duplicate window, used
		// for scripted lines (scene beats, death notice) that must keep their
		// designed sequence.
		ESpeechGate allowUtterance(uint32 instanceNumber, uint32 groupAlias, EEpisodeKind kind,
			const std::string &lineKey, uint64 nowTick, const SThrottleConfig &config,
			bool episodeGate = true);

		// True when the group already spoke `lineKey` inside the duplicate
		// window, without recording a new utterance.
		bool duplicateLine(uint32 instanceNumber, uint32 groupAlias, const std::string &lineKey,
			uint64 nowTick, const SThrottleConfig &config) const;

		// Rotating index of the group bot that starts the speakers of one
		// utterance, so a group does not always let the same bot shout.
		// `botCount` 0 yields 0. The integrator calls it right after an allowed
		// decision, so the entry of the group already exists; the rotation
		// memory lives in that entry and is dropped with it.
		uint32 speakerBotIndex(uint32 instanceNumber, uint32 groupAlias, uint32 botCount);

		// Drop the memory of one group (binding teardown, AUDIT-153) or of all
		// groups (service release / tests).
		void forget(uint32 instanceNumber, uint32 groupAlias);
		void clear();

		// Counters for the tests and the cost log.
		uint32 allowedCount() const { return _AllowedCount; }
		uint32 suppressedCount() const { return _SuppressedCount; }
		size_t entryCount() const { return _Entries.size(); }

	private:
		struct SRecentLine
		{
			std::string Line;
			uint64 Tick;

			SRecentLine() : Tick(0) {}
		};

		struct SEntry
		{
			bool HasEpisode;
			EEpisodeKind EpisodeKind;
			uint64 EpisodeStartTick;
			uint32 LinesInEpisode;
			bool HasSpoken;
			uint64 LastSpeakTick;
			uint32 SpeakerSlot;                // rotation over the bots of the group
			std::vector<SRecentLine> RecentLines; // newest last

			SEntry()
				: HasEpisode(false), EpisodeKind(KAI_SPEECH_EPISODE_GENERAL), EpisodeStartTick(0),
				  LinesInEpisode(0), HasSpoken(false), LastSpeakTick(0), SpeakerSlot(0)
			{
			}
		};

		// Aliases are unique per instance only, so the memory keys both.
		static uint64 entryKey(uint32 instanceNumber, uint32 groupAlias)
		{
			return ((uint64)instanceNumber << 32) | (uint64)groupAlias;
		}

		static uint64 secondsToTicks(uint32 seconds)
		{
			return (uint64)seconds * KAI_SPEECH_TICKS_PER_SECOND;
		}

		void openEpisode(SEntry &entry, EEpisodeKind kind, uint64 nowTick);
		void dropStaleEntries(uint64 nowTick, const SThrottleConfig &config);
		void rememberLine(SEntry &entry, const std::string &lineKey, uint64 nowTick,
			const SThrottleConfig &config);

		std::map<uint64, SEntry> _Entries;
		uint32 _AllowedCount;
		uint32 _SuppressedCount;
	};
}

#endif
