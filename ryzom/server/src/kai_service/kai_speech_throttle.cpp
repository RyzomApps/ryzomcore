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

#include "stdpch.h"
#include "kai_speech_throttle.h"

#include <algorithm>

namespace KAI_SPEECH
{
	const char *episodeKindName(EEpisodeKind kind)
	{
		switch (kind)
		{
		case KAI_SPEECH_EPISODE_GENERAL: return "general";
		case KAI_SPEECH_EPISODE_ALARM: return "alarm";
		case KAI_SPEECH_EPISODE_FIGHT_START: return "fight_start";
		case KAI_SPEECH_EPISODE_FIGHT: return "fight";
		case KAI_SPEECH_EPISODE_FIGHT_END: return "fight_end";
		case KAI_SPEECH_EPISODE_DANGER: return "danger";
		case KAI_SPEECH_EPISODE_SCENE: return "scene";
		case KAI_SPEECH_EPISODE_DEATH: return "death";
		default: return "unknown";
		}
	}

	const char *speechGateName(ESpeechGate gate)
	{
		switch (gate)
		{
		case KAI_SPEECH_ALLOW: return "allow";
		case KAI_SPEECH_SUPPRESS_DUPLICATE: return "duplicate";
		case KAI_SPEECH_SUPPRESS_INTERVAL: return "interval";
		case KAI_SPEECH_SUPPRESS_BUDGET: return "budget";
		case KAI_SPEECH_SUPPRESS_ALARM: return "alarm";
		case KAI_SPEECH_SUPPRESS_FEAR: return "fear";
		default: return "unknown";
		}
	}

	void CKaiSpeechThrottle::openPhase(SPhase &phase, uint64 nowTick)
	{
		phase.HasEpisode = true;
		phase.StartTick = nowTick;
		phase.LinesInEpisode = 0;
		phase.HasSpoken = false;
		phase.LastSpeakTick = 0;
	}

	void CKaiSpeechThrottle::dropStaleEntries(uint64 nowTick, const SThrottleConfig &config)
	{
		const uint64 episodeTicks = secondsToTicks(config.EpisodeSeconds);
		const uint64 duplicateTicks = secondsToTicks(config.DuplicateSeconds);
		const uint64 alarmTicks = secondsToTicks(config.AlarmRetrySeconds);
		const uint64 fearTicks = secondsToTicks(config.FearSeconds);
		const uint64 window = std::max(std::max(episodeTicks, duplicateTicks),
			std::max(alarmTicks, fearTicks));

		for (std::map<uint64, SEntry>::iterator it = _Entries.begin(); it != _Entries.end();)
		{
			const SEntry &entry = it->second;
			const bool generalOpen = entry.General.HasEpisode && episodeTicks > 0
				&& nowTick >= entry.General.StartTick
				&& nowTick - entry.General.StartTick < episodeTicks;
			const bool conflictOpen = entry.Conflict.HasEpisode && episodeTicks > 0
				&& nowTick >= entry.Conflict.StartTick
				&& nowTick - entry.Conflict.StartTick < episodeTicks;
			bool recentAlive = false;
			for (size_t i = 0; i < entry.RecentLines.size(); ++i)
			{
				const SRecentLine &line = entry.RecentLines[i];
				if (window > 0 && nowTick >= line.Tick && nowTick - line.Tick < window)
					recentAlive = true;
			}
			bool alarmAlive = false;
			for (size_t i = 0; i < entry.AlarmLines.size(); ++i)
			{
				const SAlarmLine &alarm = entry.AlarmLines[i];
				if (window > 0 && nowTick >= alarm.Tick && nowTick - alarm.Tick < window)
					alarmAlive = true;
			}
			const bool fearAlive = entry.HasFear && window > 0 && nowTick >= entry.FearTick
				&& nowTick - entry.FearTick < window;

			if (!generalOpen && !conflictOpen && !recentAlive && !alarmAlive && !fearAlive)
				it = _Entries.erase(it);
			else
				++it;
		}
	}

	bool CKaiSpeechThrottle::duplicateLine(uint32 instanceNumber, uint32 groupAlias,
		const std::string &lineKey, uint64 nowTick, const SThrottleConfig &config) const
	{
		if (lineKey.empty() || config.DuplicateSeconds == 0)
			return false;
		std::map<uint64, SEntry>::const_iterator it = _Entries.find(entryKey(instanceNumber, groupAlias));
		if (it == _Entries.end())
			return false;
		const uint64 window = secondsToTicks(config.DuplicateSeconds);
		const std::vector<SRecentLine> &lines = it->second.RecentLines;
		for (size_t i = 0; i < lines.size(); ++i)
		{
			const SRecentLine &recent = lines[lines.size() - 1 - i];
			if (nowTick >= recent.Tick && nowTick - recent.Tick >= window)
				break;
			if (recent.Line == lineKey)
				return true;
		}
		return false;
	}

	bool CKaiSpeechThrottle::duplicateNonAlarmLine(const SEntry &entry, const std::string &lineKey,
		uint64 nowTick, const SThrottleConfig &config) const
	{
		if (lineKey.empty() || config.DuplicateSeconds == 0)
			return false;
		const uint64 window = secondsToTicks(config.DuplicateSeconds);
		for (size_t i = 0; i < entry.RecentLines.size(); ++i)
		{
			const SRecentLine &recent = entry.RecentLines[entry.RecentLines.size() - 1 - i];
			if (nowTick >= recent.Tick && nowTick - recent.Tick >= window)
				break;
			if (recent.Line == lineKey && recent.Kind != KAI_SPEECH_EPISODE_ALARM)
				return true;
		}
		return false;
	}

	bool CKaiSpeechThrottle::alarmOnCooldown(const SEntry &entry, const std::string &lineKey,
		uint32 attackerKey, uint64 nowTick, const SThrottleConfig &config) const
	{
		if (config.AlarmRetrySeconds == 0)
			return false;
		const uint64 window = secondsToTicks(config.AlarmRetrySeconds);
		for (size_t i = 0; i < entry.AlarmLines.size(); ++i)
		{
			const SAlarmLine &alarm = entry.AlarmLines[i];
			if (alarm.Line == lineKey && alarm.AttackerKey == attackerKey
				&& nowTick >= alarm.Tick && nowTick - alarm.Tick < window)
				return true;
		}
		return false;
	}

	void CKaiSpeechThrottle::rememberAlarm(SEntry &entry, const std::string &lineKey,
		uint32 attackerKey, uint64 nowTick, const SThrottleConfig &config)
	{
		SAlarmLine alarm;
		alarm.Line = lineKey;
		alarm.AttackerKey = attackerKey;
		alarm.Tick = nowTick;
		entry.AlarmLines.push_back(alarm);

		if (config.AlarmRetrySeconds > 0)
		{
			const uint64 window = secondsToTicks(config.AlarmRetrySeconds);
			for (size_t i = 0; i < entry.AlarmLines.size();)
			{
				if (nowTick >= entry.AlarmLines[i].Tick
					&& nowTick - entry.AlarmLines[i].Tick >= window)
					entry.AlarmLines.erase(entry.AlarmLines.begin() + i);
				else
					++i;
			}
		}
		while (entry.AlarmLines.size() > KAI_SPEECH_ALARM_MAX)
			entry.AlarmLines.erase(entry.AlarmLines.begin());
	}

	void CKaiSpeechThrottle::rememberLine(SEntry &entry, const std::string &lineKey, uint64 nowTick,
		const SThrottleConfig &config, EEpisodeKind kind, uint32 attackerKey)
	{
		if (config.DuplicateSeconds == 0)
			return;
		const uint64 window = secondsToTicks(config.DuplicateSeconds);
		// Drop expired lines so the memory of an episode does not grow and the
		// repeat check reads newest first.
		for (size_t i = 0; i < entry.RecentLines.size();)
		{
			if (nowTick >= entry.RecentLines[i].Tick
				&& nowTick - entry.RecentLines[i].Tick >= window)
				entry.RecentLines.erase(entry.RecentLines.begin() + i);
			else
				++i;
		}
		SRecentLine recent;
		recent.Line = lineKey;
		recent.Tick = nowTick;
		recent.Kind = kind;
		recent.AttackerKey = attackerKey;
		entry.RecentLines.push_back(recent);
		while (entry.RecentLines.size() > KAI_SPEECH_RECENT_LINES)
			entry.RecentLines.erase(entry.RecentLines.begin());
	}

	ESpeechGate CKaiSpeechThrottle::allowUtterance(uint32 instanceNumber, uint32 groupAlias,
		EEpisodeKind kind, const std::string &lineKey, uint64 nowTick,
		const SThrottleConfig &config, bool episodeGate, uint32 attackerKey)
	{
		if (lineKey.empty())
			return KAI_SPEECH_ALLOW;

		const uint64 key = entryKey(instanceNumber, groupAlias);
		if (_Entries.size() >= KAI_SPEECH_ENTRY_MAX)
			dropStaleEntries(nowTick, config);
		SEntry &entry = _Entries[key];

		// Scripted lines (scene beats, death notice) keep their designed order:
		// only the repeat window bounds them and they never open or reset an
		// episode (NPC-212: a scene beat during a fight must not refill the
		// shared conflict budget).
		if (!episodeGate)
		{
			if (duplicateLine(instanceNumber, groupAlias, lineKey, nowTick, config))
			{
				++_SuppressedCount;
				return KAI_SPEECH_SUPPRESS_DUPLICATE;
			}
			++_AllowedCount;
			rememberLine(entry, lineKey, nowTick, config, kind, 0);
			return KAI_SPEECH_ALLOW;
		}

		const bool conflict = isConflictKind(kind);
		SPhase &phase = conflict ? entry.Conflict : entry.General;

		if (kind == KAI_SPEECH_EPISODE_ALARM)
		{
			// Same alarm line for the same attacker waits for the retry spacer.
			if (alarmOnCooldown(entry, lineKey, attackerKey, nowTick, config))
			{
				++_SuppressedCount;
				return KAI_SPEECH_SUPPRESS_ALARM;
			}
			// Another system (or another attacker's earlier call with the same
			// wording) already spoke this exact line inside the repeat window:
			// different attackers do not talk over that memory.
			if (duplicateNonAlarmLine(entry, lineKey, nowTick, config))
			{
				++_SuppressedCount;
				return KAI_SPEECH_SUPPRESS_DUPLICATE;
			}
		}
		else if (duplicateLine(instanceNumber, groupAlias, lineKey, nowTick, config))
		{
			++_SuppressedCount;
			return KAI_SPEECH_SUPPRESS_DUPLICATE;
		}

		const uint64 episodeTicks = secondsToTicks(config.EpisodeSeconds);
		const bool phaseOpen = phase.HasEpisode && episodeTicks > 0 && nowTick >= phase.StartTick
			&& nowTick - phase.StartTick < episodeTicks;
		if (!phaseOpen)
			openPhase(phase, nowTick);

		const uint64 followupTicks = secondsToTicks(config.FollowupSeconds);
		if (phase.HasSpoken && followupTicks > 0 && nowTick >= phase.LastSpeakTick
			&& nowTick - phase.LastSpeakTick < followupTicks)
		{
			++_SuppressedCount;
			return KAI_SPEECH_SUPPRESS_INTERVAL;
		}

		if (kind == KAI_SPEECH_EPISODE_DANGER && entry.HasFear && config.FearSeconds > 0
			&& nowTick >= entry.FearTick
			&& nowTick - entry.FearTick < secondsToTicks(config.FearSeconds))
		{
			++_SuppressedCount;
			return KAI_SPEECH_SUPPRESS_FEAR;
		}

		// Alarm calls are bounded by the per-attacker retry above; a new
		// attacker still gets its one fresh call late in a fight when the
		// shared budget of ordinary lines is spent.
		if (kind != KAI_SPEECH_EPISODE_ALARM && config.MaxLines > 0
			&& phase.LinesInEpisode >= config.MaxLines)
		{
			++_SuppressedCount;
			return KAI_SPEECH_SUPPRESS_BUDGET;
		}

		++_AllowedCount;
		++phase.LinesInEpisode;
		phase.HasSpoken = true;
		phase.LastSpeakTick = nowTick;
		if (kind == KAI_SPEECH_EPISODE_DANGER)
		{
			entry.HasFear = true;
			entry.FearTick = nowTick;
		}
		if (kind == KAI_SPEECH_EPISODE_ALARM)
			rememberAlarm(entry, lineKey, attackerKey, nowTick, config);
		rememberLine(entry, lineKey, nowTick, config, kind, attackerKey);
		return KAI_SPEECH_ALLOW;
	}

	uint32 CKaiSpeechThrottle::speakerBotIndex(uint32 instanceNumber, uint32 groupAlias, uint32 botCount)
	{
		if (botCount == 0)
			return 0;
		SEntry &entry = _Entries[entryKey(instanceNumber, groupAlias)];
		const uint32 index = entry.SpeakerSlot % botCount;
		entry.SpeakerSlot = (entry.SpeakerSlot + 1) % botCount;
		return index;
	}

	void CKaiSpeechThrottle::forget(uint32 instanceNumber, uint32 groupAlias)
	{
		_Entries.erase(entryKey(instanceNumber, groupAlias));
	}

	void CKaiSpeechThrottle::clear()
	{
		_Entries.clear();
		_AllowedCount = 0;
		_SuppressedCount = 0;
	}
}
