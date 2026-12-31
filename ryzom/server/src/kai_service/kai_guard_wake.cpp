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

#include "kai_guard_wake.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace std;
using namespace NLMISC;

namespace KAI_GUARD_WAKE
{
	namespace
	{
		uint64 saturatingAdd(uint64 a, uint64 b)
		{
			const uint64 limit = numeric_limits<uint64>::max();
			if (a > limit - b)
				return limit;
			return a + b;
		}

		struct SRankedCandidate
		{
			const SKaiWakeCandidate *Candidate;
			double DistSq;

			SRankedCandidate() : Candidate(NULL), DistSq(0.0) {}
			SRankedCandidate(const SKaiWakeCandidate *candidate, double distSq)
				: Candidate(candidate), DistSq(distSq)
			{
			}
		};

		bool rankedLess(const SRankedCandidate &a, const SRankedCandidate &b)
		{
			if (a.DistSq != b.DistSq)
				return a.DistSq < b.DistSq;
			return a.Candidate->Alias < b.Candidate->Alias;
		}
	}

	bool isWakeEligible(const SKaiWakeCandidate &candidate)
	{
		if (candidate.Alias == 0)
			return false;
		if (candidate.Role != (uint8)KAI_ROLES::KAI_ROLE_GUARD)
			return false;
		if (!candidate.HasRoutine || !candidate.SleepDespawned || !candidate.HasSleepPos)
			return false;
		if (candidate.Busy || candidate.InFight)
			return false;
		return true;
	}

	SKaiWakeSelection selectWakeGuards(double alarmX, double alarmY,
		const vector<SKaiWakeCandidate> &candidates,
		uint32 maxGuards, double radiusMetres)
	{
		SKaiWakeSelection selection;
		if (maxGuards > KAI_GUARD_WAKE_MAX_GUARDS)
			maxGuards = KAI_GUARD_WAKE_MAX_GUARDS;
		if (maxGuards == 0 || !(radiusMetres > 0.0))
			return selection;
		const double radiusSq = radiusMetres * radiusMetres;
		vector<SRankedCandidate> ranked;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			const SKaiWakeCandidate &candidate = candidates[i];
			if (!isWakeEligible(candidate))
				continue;
			const double dx = candidate.X - alarmX;
			const double dy = candidate.Y - alarmY;
			const double distSq = dx * dx + dy * dy;
			if (distSq > radiusSq)
				continue;
			ranked.push_back(SRankedCandidate(&candidate, distSq));
		}
		selection.EligibleCount = (uint32)ranked.size();
		sort(ranked.begin(), ranked.end(), rankedLess);
		if (ranked.size() > (size_t)maxGuards)
			ranked.resize(maxGuards);
		for (size_t i = 0; i < ranked.size(); ++i)
			selection.Guards.push_back(ranked[i].Candidate->Alias);
		return selection;
	}

	CKaiGuardWakes::CKaiGuardWakes()
	{
	}

	void CKaiGuardWakes::clear()
	{
		_Episodes.clear();
		_CooldownUntil.clear();
	}

	bool CKaiGuardWakes::beginEpisode(uint32 sourceAlias, double alarmX, double alarmY,
		EKaiWakeKind kind, uint64 nowTick, uint64 cooldownTicks, uint64 maxEpisodeTicks)
	{
		if (sourceAlias == 0)
			return false;
		if (_Episodes.find(sourceAlias) != _Episodes.end())
			return false;
		map<uint32, uint64>::const_iterator cool = _CooldownUntil.find(sourceAlias);
		if (cool != _CooldownUntil.end())
		{
			if (nowTick < cool->second)
				return false;
			_CooldownUntil.erase(cool);
		}
		SEpisode episode;
		episode.SourceAlias = sourceAlias;
		episode.AlarmX = alarmX;
		episode.AlarmY = alarmY;
		episode.Kind = kind;
		episode.StartTick = nowTick;
		episode.CooldownTicks = cooldownTicks;
		episode.EndTick = maxEpisodeTicks > 0 ? saturatingAdd(nowTick, maxEpisodeTicks) : 0;
		_Episodes[sourceAlias] = episode;
		return true;
	}

	bool CKaiGuardWakes::isEpisodeActive(uint32 sourceAlias, uint64 nowTick) const
	{
		map<uint32, SEpisode>::const_iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		if (it->second.EndTick != 0 && nowTick >= it->second.EndTick)
			return false;
		return true;
	}

	bool CKaiGuardWakes::episodePosition(uint32 sourceAlias, double &alarmX, double &alarmY) const
	{
		map<uint32, SEpisode>::const_iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		alarmX = it->second.AlarmX;
		alarmY = it->second.AlarmY;
		return true;
	}

	bool CKaiGuardWakes::episodeKind(uint32 sourceAlias, EKaiWakeKind &kind) const
	{
		map<uint32, SEpisode>::const_iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		kind = it->second.Kind;
		return true;
	}

	bool CKaiGuardWakes::addWoken(uint32 sourceAlias, uint32 guardAlias)
	{
		if (guardAlias == 0 || isWoken(guardAlias))
			return false;
		map<uint32, SEpisode>::iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		it->second.Woken.push_back(guardAlias);
		return true;
	}

	bool CKaiGuardWakes::isWoken(uint32 guardAlias) const
	{
		uint32 sourceAlias = 0;
		return guardEpisodeSource(guardAlias, sourceAlias);
	}

	bool CKaiGuardWakes::guardEpisodeSource(uint32 guardAlias, uint32 &sourceAlias) const
	{
		if (guardAlias == 0)
			return false;
		for (map<uint32, SEpisode>::const_iterator it = _Episodes.begin(); it != _Episodes.end(); ++it)
		{
			for (size_t i = 0; i < it->second.Woken.size(); ++i)
			{
				if (it->second.Woken[i] == guardAlias)
				{
					sourceAlias = it->first;
					return true;
				}
			}
		}
		return false;
	}

	size_t CKaiGuardWakes::wokenCount() const
	{
		size_t count = 0;
		for (map<uint32, SEpisode>::const_iterator it = _Episodes.begin(); it != _Episodes.end(); ++it)
			count += it->second.Woken.size();
		return count;
	}

	bool CKaiGuardWakes::endEpisodeAt(uint32 sourceAlias, uint64 nowTick,
		vector<uint32> &releasedGuards)
	{
		map<uint32, SEpisode>::iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		for (size_t i = 0; i < it->second.Woken.size(); ++i)
			releasedGuards.push_back(it->second.Woken[i]);
		if (it->second.CooldownTicks > 0)
			_CooldownUntil[sourceAlias] = saturatingAdd(nowTick, it->second.CooldownTicks);
		else
			_CooldownUntil.erase(sourceAlias);
		_Episodes.erase(it);
		return true;
	}

	bool CKaiGuardWakes::endEpisode(uint32 sourceAlias, uint64 nowTick, uint64 cooldownTicks,
		vector<uint32> &releasedGuards)
	{
		map<uint32, SEpisode>::iterator it = _Episodes.find(sourceAlias);
		if (it == _Episodes.end())
			return false;
		it->second.CooldownTicks = cooldownTicks;
		return endEpisodeAt(sourceAlias, nowTick, releasedGuards);
	}

	bool CKaiGuardWakes::expireEpisodes(uint64 nowTick, vector<uint32> &releasedGuards)
	{
		bool changed = false;
		vector<uint32> expired;
		for (map<uint32, SEpisode>::const_iterator it = _Episodes.begin(); it != _Episodes.end(); ++it)
		{
			if (it->second.EndTick != 0 && nowTick >= it->second.EndTick)
				expired.push_back(it->first);
		}
		for (size_t i = 0; i < expired.size(); ++i)
		{
			if (endEpisodeAt(expired[i], nowTick, releasedGuards))
				changed = true;
		}
		return changed;
	}

	void CKaiGuardWakes::forgetGuard(uint32 guardAlias)
	{
		if (guardAlias == 0)
			return;
		for (map<uint32, SEpisode>::iterator it = _Episodes.begin(); it != _Episodes.end(); ++it)
		{
			vector<uint32> &woken = it->second.Woken;
			woken.erase(remove(woken.begin(), woken.end(), guardAlias), woken.end());
		}
	}

	vector<uint32> CKaiGuardWakes::activeSources() const
	{
		vector<uint32> sources;
		for (map<uint32, SEpisode>::const_iterator it = _Episodes.begin(); it != _Episodes.end(); ++it)
			sources.push_back(it->first);
		return sources;
	}

	size_t CKaiGuardWakes::activeEpisodeCount() const
	{
		return _Episodes.size();
	}
}
