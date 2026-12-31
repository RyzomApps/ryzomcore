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
	default: return "unknown";
	}
}

ESpeechGate CKaiSpeechThrottle::allowUtterance(uint32 instanceNumber, uint32 groupAlias, EEpisodeKind kind,
	const std::string &lineKey, uint64 nowTick, const SThrottleConfig &config, bool episodeGate)
{
	if (lineKey.empty())
		return KAI_SPEECH_ALLOW; // no line key to identify: speak as before
	const uint64 key = entryKey(instanceNumber, groupAlias);
	// Sweep before the entry is created, so a dropped entry can never be the
	// one this call is about to write.
	if (_Entries.size() > KAI_SPEECH_ENTRY_MAX)
		dropStaleEntries(nowTick, config);
	SEntry &entry = _Entries[key];

	// The repeat window runs first, so an episode switch cannot smuggle the
	// same alarm line back in.
	if (duplicateLine(instanceNumber, groupAlias, lineKey, nowTick, config))
	{
		++_SuppressedCount;
		return KAI_SPEECH_SUPPRESS_DUPLICATE;
	}

	const bool episodeOpen = entry.HasEpisode && entry.EpisodeKind == kind
		&& nowTick >= entry.EpisodeStartTick
		&& nowTick - entry.EpisodeStartTick < secondsToTicks(config.EpisodeSeconds);
	if (!episodeOpen)
		openEpisode(entry, kind, nowTick);

	// Scripted lines (scene beats, death notice) keep their designed order:
	// only the repeat window bounds them.
	if (!episodeGate)
	{
		++_AllowedCount;
		entry.HasSpoken = true;
		entry.LastSpeakTick = nowTick;
		rememberLine(entry, lineKey, nowTick, config);
		return KAI_SPEECH_ALLOW;
	}

	// One episode speaks its first line at once; the follow-ups of the same
	// episode stay spaced, so a re-firing handler cannot stack bubbles.
	if (episodeOpen && entry.HasSpoken && nowTick >= entry.LastSpeakTick
		&& nowTick - entry.LastSpeakTick < secondsToTicks(config.FollowupSeconds))
	{
		++_SuppressedCount;
		return KAI_SPEECH_SUPPRESS_INTERVAL;
	}
	if (config.MaxLines > 0 && entry.LinesInEpisode >= config.MaxLines)
	{
		++_SuppressedCount;
		return KAI_SPEECH_SUPPRESS_BUDGET;
	}
	++_AllowedCount;
	++entry.LinesInEpisode;
	entry.HasSpoken = true;
	entry.LastSpeakTick = nowTick;
	rememberLine(entry, lineKey, nowTick, config);
	return KAI_SPEECH_ALLOW;
}

bool CKaiSpeechThrottle::duplicateLine(uint32 instanceNumber, uint32 groupAlias, const std::string &lineKey,
	uint64 nowTick, const SThrottleConfig &config) const
{
	if (config.DuplicateSeconds == 0 || lineKey.empty())
		return false;
	std::map<uint64, SEntry>::const_iterator it = _Entries.find(entryKey(instanceNumber, groupAlias));
	if (it == _Entries.end())
		return false;
	const uint64 window = secondsToTicks(config.DuplicateSeconds);
	for (size_t i = 0; i < it->second.RecentLines.size(); ++i)
	{
		const SRecentLine &recent = it->second.RecentLines[i];
		if (recent.Line == lineKey && nowTick >= recent.Tick && nowTick - recent.Tick < window)
			return true;
	}
	return false;
}

uint32 CKaiSpeechThrottle::speakerBotIndex(uint32 instanceNumber, uint32 groupAlias, uint32 botCount)
{
	if (botCount == 0)
		return 0;
	SEntry &entry = _Entries[entryKey(instanceNumber, groupAlias)];
	const uint32 index = entry.SpeakerSlot % botCount;
	++entry.SpeakerSlot;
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

void CKaiSpeechThrottle::openEpisode(SEntry &entry, EEpisodeKind kind, uint64 nowTick)
{
	entry.HasEpisode = true;
	entry.EpisodeKind = kind;
	entry.EpisodeStartTick = nowTick;
	entry.LinesInEpisode = 0;
}

void CKaiSpeechThrottle::dropStaleEntries(uint64 nowTick, const SThrottleConfig &config)
{
	const uint64 episodeTicks = secondsToTicks(config.EpisodeSeconds);
	const uint64 window = std::max(episodeTicks, secondsToTicks(config.DuplicateSeconds));
	for (std::map<uint64, SEntry>::iterator it = _Entries.begin(); it != _Entries.end(); )
	{
		SEntry &entry = it->second;
		const bool episodeOpen = entry.HasEpisode
			&& nowTick >= entry.EpisodeStartTick && nowTick - entry.EpisodeStartTick < episodeTicks;
		const bool linesStale = entry.RecentLines.empty()
			|| (nowTick >= entry.RecentLines.back().Tick && nowTick - entry.RecentLines.back().Tick >= window);
		if (!episodeOpen && linesStale)
			it = _Entries.erase(it);
		else
			++it;
	}
}

void CKaiSpeechThrottle::rememberLine(SEntry &entry, const std::string &lineKey, uint64 nowTick,
	const SThrottleConfig &config)
{
	SRecentLine line;
	line.Line = lineKey;
	line.Tick = nowTick;
	entry.RecentLines.push_back(line);
	if (config.DuplicateSeconds > 0)
	{
		const uint64 window = secondsToTicks(config.DuplicateSeconds);
		for (size_t i = 0; i < entry.RecentLines.size(); )
		{
			if (nowTick >= entry.RecentLines[i].Tick && nowTick - entry.RecentLines[i].Tick >= window)
				entry.RecentLines.erase(entry.RecentLines.begin() + i);
			else
				++i;
		}
	}
	while (entry.RecentLines.size() > KAI_SPEECH_RECENT_LINES)
		entry.RecentLines.erase(entry.RecentLines.begin());
}

}
