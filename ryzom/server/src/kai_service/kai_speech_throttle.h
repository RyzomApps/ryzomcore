// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  bierdosenhalter
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful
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
 * KAI script speech throttle (NPC-196, NPC-212)
 * ============================================
 *
 * Script `say` lines hang on state events, and one combat episode fires those
 * events again and again: a fight re-fires group_under_attack and
 * bot_begin_fight on every new hit, a call-for-help chain re-fires its user
 * event on every neighbour. Without a gate the same alarm line lands on the
 * chat channel once per firing, and - because the `say` native speaks through
 * every spawned bot of the group - once per bot on top of that. The gate
 * turns one episode into one clear call plus occasional follow-ups.
 *
 * NPC-212: the gate is shared by every text emitter of a group (script say,
 * ambient chatter, danger/panic speech, scenes and death notices only use its
 * duplicate memory) and the fight/alarm kinds share ONE conflict episode:
 *
 *  - the conflict kinds (alarm, fight start, fight, fight end, danger) all
 *    open, spend and expire the same per-group episode, so switching the
 *    event or the emitting system never resets the speech window or refills
 *    the line budget;
 *  - routine speech (general) keeps its own episode, so camp talk and a
 *    fight do not steal each other's budget;
 *  - an episode of one phase stays open for EpisodeSeconds and speaks at most
 *    MaxLines lines (0 = unlimited), the first at once, follow-ups after
 *    FollowupSeconds;
 *  - an alarm/call_for_help line fires once per group and attacker inside
 *    AlarmRetrySeconds; a different attacker is a fresh call even when the
 *    shared line budget is already spent, and an identical line spoken by a
 *    non-alarm system inside DuplicateSeconds still suppresses it;
 *  - a danger/fear line is spaced by FearSeconds on top of the follow-up gap
 *    (tens of seconds, not the normal follow-up spacing);
 *  - a line already spoken inside DuplicateSeconds never plays again across
 *    systems (scene beats and death notice lines included), which catches the
 *    alternating repeat of two alarm lines;
 *  - scripted lines (episodeGate false: scene beats, death notice beats) keep
 *    their designed order: only the repeat window bounds them and they never
 *    open or reset an episode.
 *
 * The class is pure: it holds only the per-group speech memory and decides
 * utterances from a config the integrator (kai_script_runtime.cpp) reads from
 * the CVars. The integrator supplies the line key (phrase id or raw sentence),
 * the episode kind and, for alarm lines, the attacker key. It keeps the
 * NPC-137 click-dialogue gate for player interactions: click dialogue,
 * greetings and shop speech never run through this throttle.
 *
 * The memory is bounded: entries older than the configured windows are swept
 * when the map grows past KAI_SPEECH_ENTRY_MAX, and the integrator drops the
 * entry of a group when its binding goes away.
 */
namespace KAI_SPEECH
{
	// Which kind of episode a spoken line belongs to. The kinds only name the
	// episode; the windows and the budget are the shared config, and all
	// conflict kinds share one episode per group.
	enum EEpisodeKind
	{
		KAI_SPEECH_EPISODE_GENERAL = 0,   // routine, ambient or user-event speech outside a fight
		KAI_SPEECH_EPISODE_ALARM,         // group_under_attack / call_for_help handlers
		KAI_SPEECH_EPISODE_FIGHT_START,   // bot_begin_fight handlers
		KAI_SPEECH_EPISODE_FIGHT,         // other script speech while the group fights
		KAI_SPEECH_EPISODE_FIGHT_END,     // group_attack_end handlers
		KAI_SPEECH_EPISODE_DANGER,        // speech while a panic response owns the group
		KAI_SPEECH_EPISODE_SCENE,         // scripted scene lines
		KAI_SPEECH_EPISODE_DEATH,         // death notice lines
		KAI_SPEECH_EPISODE_COUNT
	};

	const char *episodeKindName(EEpisodeKind kind);

	// True for the kinds that share one fight/alarm episode of a group.
	inline bool isConflictKind(EEpisodeKind kind)
	{
		return kind == KAI_SPEECH_EPISODE_ALARM
			|| kind == KAI_SPEECH_EPISODE_FIGHT_START
			|| kind == KAI_SPEECH_EPISODE_FIGHT
			|| kind == KAI_SPEECH_EPISODE_FIGHT_END
			|| kind == KAI_SPEECH_EPISODE_DANGER;
	}

	// Outcome of one gate decision.
	enum ESpeechGate
	{
		KAI_SPEECH_ALLOW = 0,
		KAI_SPEECH_SUPPRESS_DUPLICATE, // this line was already spoken in the window
		KAI_SPEECH_SUPPRESS_INTERVAL,  // too close to the previous spoken line
		KAI_SPEECH_SUPPRESS_BUDGET,    // the episode has spoken its share of lines
		KAI_SPEECH_SUPPRESS_ALARM,     // this alarm already called for this attacker
		KAI_SPEECH_SUPPRESS_FEAR       // fear/cower lines are spaced wider
	};

	const char *speechGateName(ESpeechGate gate);

	// KAI ticks are 10 per Ryzom second (kai_schedule.h).
	static const uint32 KAI_SPEECH_TICKS_PER_SECOND = 10;
	// Recent lines remembered per group for the duplicate window.
	static const uint32 KAI_SPEECH_RECENT_LINES = 4;
	// Recent alarm calls remembered per group for the per-attacker retry.
	static const uint32 KAI_SPEECH_ALARM_MAX = 8;
	// Hard cap of the per-group speech memory before a sweep runs.
	static const uint32 KAI_SPEECH_ENTRY_MAX = 4096;

	struct SThrottleConfig
	{
		uint32 EpisodeSeconds;    // how long one episode of a phase stays open
		uint32 FollowupSeconds;   // minimum gap between two spoken lines
		uint32 MaxLines;          // lines per episode, 0 = unlimited
		uint32 DuplicateSeconds;  // window in which a line does not repeat, 0 = off
		uint32 AlarmRetrySeconds; // same alarm line for the same attacker, 0 = off
		uint32 FearSeconds;       // gap between two danger/fear lines, 0 = off

		SThrottleConfig()
			: EpisodeSeconds(90), FollowupSeconds(20), MaxLines(3), DuplicateSeconds(120),
			  AlarmRetrySeconds(45), FearSeconds(45)
		{
		}
	};

	// Decision gate for one utterance of one group.
	class CKaiSpeechThrottle
	{
	public:
		CKaiSpeechThrottle() : _AllowedCount(0), _SuppressedCount(0) {}

		// Decide one utterance. `lineKey` is the spoken line (phrase id or raw
		// sentence), `nowTick` the absolute Ryzom tick, `attackerKey` the alarm
		// target (dataset row index, 0 = unknown) used for the per-attacker
		// alarm retry. KAI_SPEECH_ALLOW means the line may go to the chat
		// channel; the other values say why it is dropped. `episodeGate` false
		// checks only the duplicate window, used for scripted lines (scene
		// beats, death notice) that must keep their designed sequence.
		ESpeechGate allowUtterance(uint32 instanceNumber, uint32 groupAlias, EEpisodeKind kind,
			const std::string &lineKey, uint64 nowTick, const SThrottleConfig &config,
			bool episodeGate = true, uint32 attackerKey = 0);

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
		struct SPhase
		{
			bool HasEpisode;
			uint64 StartTick;
			uint32 LinesInEpisode;
			bool HasSpoken;
			uint64 LastSpeakTick;

			SPhase() : HasEpisode(false), StartTick(0), LinesInEpisode(0), HasSpoken(false), LastSpeakTick(0) {}
		};

		struct SRecentLine
		{
			std::string Line;
			uint64 Tick;
			EEpisodeKind Kind;
			uint32 AttackerKey;

			SRecentLine() : Tick(0), Kind(KAI_SPEECH_EPISODE_GENERAL), AttackerKey(0) {}
		};

		struct SAlarmLine
		{
			std::string Line;
			uint32 AttackerKey;
			uint64 Tick;

			SAlarmLine() : AttackerKey(0), Tick(0) {}
		};

		struct SEntry
		{
			SPhase General;                    // routine/ambient speech episode
			SPhase Conflict;                   // shared alarm/fight/danger episode
			bool HasFear;
			uint64 FearTick;
			uint32 SpeakerSlot;                // rotation over the bots of the group
			std::vector<SRecentLine> RecentLines; // newest last
			std::vector<SAlarmLine> AlarmLines;   // newest last

			SEntry() : HasFear(false), FearTick(0), SpeakerSlot(0) {}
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

		void openPhase(SPhase &phase, uint64 nowTick);
		void dropStaleEntries(uint64 nowTick, const SThrottleConfig &config);
		void rememberLine(SEntry &entry, const std::string &lineKey, uint64 nowTick,
			const SThrottleConfig &config, EEpisodeKind kind, uint32 attackerKey);
		bool alarmOnCooldown(const SEntry &entry, const std::string &lineKey, uint32 attackerKey,
			uint64 nowTick, const SThrottleConfig &config) const;
		bool duplicateNonAlarmLine(const SEntry &entry, const std::string &lineKey,
			uint64 nowTick, const SThrottleConfig &config) const;
		void rememberAlarm(SEntry &entry, const std::string &lineKey, uint32 attackerKey,
			uint64 nowTick, const SThrottleConfig &config);

		std::map<uint64, SEntry> _Entries;
		uint32 _AllowedCount;
		uint32 _SuppressedCount;
	};
}

#endif
