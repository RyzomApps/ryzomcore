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

#include "kai_death_notice.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace std;
using namespace NLMISC;

namespace KAI_DEATH_NOTICE
{
	namespace
	{
		const double KAI_PI = 3.14159265358979323846;

		uint64 saturatingAdd(uint64 a, uint64 b)
		{
			const uint64 limit = numeric_limits<uint64>::max();
			if (a > limit - b)
				return limit;
			return a + b;
		}

		uint32 clampedMourners(uint32 value)
		{
			if (value == 0)
				value = KAI_DEATH_NOTICE_DEFAULT_MOURNERS;
			if (value > KAI_DEATH_NOTICE_MAX_MOURNERS)
				value = KAI_DEATH_NOTICE_MAX_MOURNERS;
			return value;
		}

		struct SRankedCandidate
		{
			const SKaiDeathCandidate *Candidate;
			double DistSq;

			SRankedCandidate() : Candidate(NULL), DistSq(0.0) {}
			SRankedCandidate(const SKaiDeathCandidate *candidate, double distSq)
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

		bool isAnchoredRoleValue(uint8 role)
		{
			return role == KAI_ROLES::KAI_ROLE_GIVER || role == KAI_ROLES::KAI_ROLE_TRAINER;
		}
	}

	const char *participantRoleName(uint8 role)
	{
		switch (role)
		{
		case KAI_DEATH_ROLE_MOURNER: return "mourner";
		case KAI_DEATH_ROLE_REPORTER: return "reporter";
		case KAI_DEATH_ROLE_GUARD: return "guard";
		default: return "unknown";
		}
	}

	SKaiDeathParams::SKaiDeathParams()
		: MournRadius(KAI_DEATH_NOTICE_DEFAULT_RADIUS)
		, GuardRadius(KAI_DEATH_NOTICE_DEFAULT_GUARD_RADIUS)
		, StandRadius(KAI_DEATH_NOTICE_DEFAULT_STAND_RADIUS)
		, MaxMourners(KAI_DEATH_NOTICE_DEFAULT_MOURNERS)
		, MinDutyGuardsRemaining(2)
		, DurationTicks(KAI_DEATH_NOTICE_DEFAULT_DURATION_TICKS)
		, CooldownTicks(KAI_DEATH_NOTICE_DEFAULT_COOLDOWN_TICKS)
	{
	}

	void ringPoint(double x, double y, double radius, uint32 index, uint32 count,
		double &outX, double &outY)
	{
		if (count == 0)
		{
			outX = x;
			outY = y;
			return;
		}
		const double angle = 2.0 * KAI_PI * (double)(index % count) / (double)count;
		outX = x + radius * cos(angle);
		outY = y + radius * sin(angle);
	}

	bool selectDeathPlan(uint32 victimAlias, double corpseX, double corpseY,
		const vector<SKaiDeathCandidate> &candidates, const SKaiDeathParams &params,
		SKaiDeathPlan &out)
	{
		out = SKaiDeathPlan();
		if (victimAlias == 0 || !(params.MournRadius > 0.0) || !(params.StandRadius > 0.0))
			return false;

		const uint32 maxMourners = clampedMourners(params.MaxMourners);
		const double mournRadiusSq = params.MournRadius * params.MournRadius;
		const double guardRadius = params.GuardRadius > 0.0
			? params.GuardRadius : KAI_DEATH_NOTICE_DEFAULT_GUARD_RADIUS;
		const double guardRadiusSq = guardRadius * guardRadius;

		vector<SRankedCandidate> mournerRanks;
		vector<SRankedCandidate> guardRanks;
		uint32 onDutyGuards = 0;

		for (size_t i = 0; i < candidates.size(); ++i)
		{
			const SKaiDeathCandidate &candidate = candidates[i];
			if (candidate.Alias == 0 || candidate.Alias == victimAlias)
				continue;
			if (isAnchoredRoleValue(candidate.Role))
				continue;
			const double dx = candidate.X - corpseX;
			const double dy = candidate.Y - corpseY;
			const double distSq = dx * dx + dy * dy;
			if (candidate.FreeForMourning && distSq <= mournRadiusSq)
				mournerRanks.push_back(SRankedCandidate(&candidate, distSq));
			if (candidate.CanRespondAsGuard && candidate.Role == KAI_ROLES::KAI_ROLE_GUARD)
			{
				++onDutyGuards;
				if (distSq <= guardRadiusSq)
					guardRanks.push_back(SRankedCandidate(&candidate, distSq));
			}
		}

		sort(mournerRanks.begin(), mournerRanks.end(), rankedLess);

		uint32 guardAlias = 0;
		if (onDutyGuards > params.MinDutyGuardsRemaining && !guardRanks.empty())
		{
			sort(guardRanks.begin(), guardRanks.end(), rankedLess);
			guardAlias = guardRanks[0].Candidate->Alias;
		}
		if (guardAlias != 0)
		{
			for (vector<SRankedCandidate>::iterator it = mournerRanks.begin(); it != mournerRanks.end();)
			{
				if (it->Candidate->Alias == guardAlias)
					it = mournerRanks.erase(it);
				else
					++it;
			}
		}
		if (mournerRanks.size() > maxMourners)
			mournerRanks.resize(maxMourners);

		uint32 reporterAlias = 0;
		for (size_t i = 0; i < mournerRanks.size(); ++i)
		{
			const uint8 role = mournerRanks[i].Candidate->Role;
			if (role == KAI_ROLES::KAI_ROLE_NPC || role == KAI_ROLES::KAI_ROLE_MERCHANT)
			{
				reporterAlias = mournerRanks[i].Candidate->Alias;
				break;
			}
		}
		if (reporterAlias == 0 && !mournerRanks.empty())
			reporterAlias = mournerRanks[0].Candidate->Alias;

		const uint32 ringCount = (uint32)mournerRanks.size() + (guardAlias != 0 ? 1u : 0u);
		uint32 ringIndex = 0;
		for (size_t i = 0; i < mournerRanks.size(); ++i)
		{
			const SKaiDeathCandidate &candidate = *mournerRanks[i].Candidate;
			SKaiDeathParticipant participant;
			participant.Alias = candidate.Alias;
			participant.VictimAlias = victimAlias;
			participant.Role = (candidate.Alias == reporterAlias)
				? (uint8)KAI_DEATH_ROLE_REPORTER : (uint8)KAI_DEATH_ROLE_MOURNER;
			ringPoint(corpseX, corpseY, params.StandRadius, ringIndex, ringCount,
				participant.TargetX, participant.TargetY);
			participant.UntilTick = 0;
			participant.NextActionTick = 0;
			participant.ActionCount = 0;
			out.Participants.push_back(participant);
			++ringIndex;
		}
		if (guardAlias != 0)
		{
			SKaiDeathParticipant participant;
			participant.Alias = guardAlias;
			participant.VictimAlias = victimAlias;
			participant.Role = KAI_DEATH_ROLE_GUARD;
			ringPoint(corpseX, corpseY, params.StandRadius, ringIndex, ringCount,
				participant.TargetX, participant.TargetY);
			participant.UntilTick = 0;
			participant.NextActionTick = 0;
			participant.ActionCount = 0;
			out.Participants.push_back(participant);
		}

		if (out.Participants.empty())
			return false;
		out.Valid = true;
		out.VictimAlias = victimAlias;
		out.CorpseX = corpseX;
		out.CorpseY = corpseY;
		out.ReporterAlias = reporterAlias;
		out.GuardAlias = guardAlias;
		out.DurationTicks = params.DurationTicks > 0
			? params.DurationTicks : KAI_DEATH_NOTICE_DEFAULT_DURATION_TICKS;
		out.CooldownTicks = params.CooldownTicks;
		return true;
	}

	CKaiDeathNotices::CKaiDeathNotices()
		: _Enabled(false)
	{
	}

	void CKaiDeathNotices::clear()
	{
		_Reactions.clear();
		_Participants.clear();
		_CooldownUntil.clear();
		_Handled.clear();
	}

	bool CKaiDeathNotices::canStart(uint32 victimAlias, uint64 nowTick) const
	{
		if (!_Enabled || victimAlias == 0)
			return false;
		if (_Reactions.find(victimAlias) != _Reactions.end())
			return false;
		if (_Handled.find(victimAlias) != _Handled.end())
			return false;
		map<uint32, uint64>::const_iterator cool = _CooldownUntil.find(victimAlias);
		if (cool != _CooldownUntil.end() && nowTick < cool->second)
			return false;
		return true;
	}

	bool CKaiDeathNotices::startReaction(const SKaiDeathPlan &plan, uint64 nowTick)
	{
		if (!_Enabled || !plan.Valid || plan.VictimAlias == 0 || plan.Participants.empty())
			return false;
		if (!canStart(plan.VictimAlias, nowTick))
			return false;
		if (_Reactions.size() >= (size_t)KAI_DEATH_NOTICE_MAX_ACTIVE)
			return false;

		const uint64 duration = plan.DurationTicks > 0
			? plan.DurationTicks : KAI_DEATH_NOTICE_DEFAULT_DURATION_TICKS;
		const uint64 endTick = saturatingAdd(nowTick, duration);

		SReaction reaction;
		reaction.VictimAlias = plan.VictimAlias;
		reaction.X = plan.CorpseX;
		reaction.Y = plan.CorpseY;
		reaction.StartTick = nowTick;
		reaction.EndTick = endTick;

		for (size_t i = 0; i < plan.Participants.size(); ++i)
		{
			SKaiDeathParticipant participant = plan.Participants[i];
			if (participant.Alias == 0 || participant.Alias == plan.VictimAlias)
				continue;
			if (_Participants.find(participant.Alias) != _Participants.end())
				continue;
			participant.VictimAlias = plan.VictimAlias;
			participant.UntilTick = endTick;
			participant.NextActionTick = nowTick;
			participant.ActionCount = 0;
			_Participants[participant.Alias] = participant;
			reaction.Members.push_back(participant.Alias);
		}
		if (reaction.Members.empty())
			return false;

		_Reactions[plan.VictimAlias] = reaction;
		_Handled.insert(plan.VictimAlias);
		if (plan.CooldownTicks > 0)
			_CooldownUntil[plan.VictimAlias] = saturatingAdd(endTick, plan.CooldownTicks);
		return true;
	}

	bool CKaiDeathNotices::hasActiveReaction(uint32 victimAlias) const
	{
		return _Reactions.find(victimAlias) != _Reactions.end();
	}

	bool CKaiDeathNotices::isParticipating(uint32 alias) const
	{
		return _Participants.find(alias) != _Participants.end();
	}

	const SKaiDeathParticipant *CKaiDeathNotices::participantOf(uint32 alias) const
	{
		map<uint32, SKaiDeathParticipant>::const_iterator it = _Participants.find(alias);
		if (it == _Participants.end())
			return NULL;
		return &it->second;
	}

	uint32 CKaiDeathNotices::victimOf(uint32 alias) const
	{
		map<uint32, SKaiDeathParticipant>::const_iterator it = _Participants.find(alias);
		return it != _Participants.end() ? it->second.VictimAlias : 0;
	}

	bool CKaiDeathNotices::inCooldown(uint32 victimAlias, uint64 nowTick) const
	{
		map<uint32, uint64>::const_iterator it = _CooldownUntil.find(victimAlias);
		return it != _CooldownUntil.end() && nowTick < it->second;
	}

	bool CKaiDeathNotices::reactionPosition(uint32 victimAlias, double &x, double &y) const
	{
		map<uint32, SReaction>::const_iterator it = _Reactions.find(victimAlias);
		if (it == _Reactions.end())
			return false;
		x = it->second.X;
		y = it->second.Y;
		return true;
	}

	bool CKaiDeathNotices::releaseReactionMembers(uint32 victimAlias, vector<SKaiDeathRelease> &released)
	{
		map<uint32, SReaction>::iterator it = _Reactions.find(victimAlias);
		if (it == _Reactions.end())
			return false;
		for (size_t i = 0; i < it->second.Members.size(); ++i)
		{
			const uint32 alias = it->second.Members[i];
			released.push_back(SKaiDeathRelease(alias, victimAlias));
			_Participants.erase(alias);
		}
		_Reactions.erase(it);
		return true;
	}

	void CKaiDeathNotices::eraseParticipant(uint32 alias)
	{
		_Participants.erase(alias);
	}

	bool CKaiDeathNotices::update(uint64 nowTick, vector<SKaiDeathRelease> &released)
	{
		bool changed = false;
		for (map<uint32, SReaction>::iterator it = _Reactions.begin(); it != _Reactions.end();)
		{
			if (nowTick < it->second.EndTick)
			{
				++it;
				continue;
			}
			const uint32 victimAlias = it->first;
			for (size_t i = 0; i < it->second.Members.size(); ++i)
			{
				const uint32 alias = it->second.Members[i];
				released.push_back(SKaiDeathRelease(alias, victimAlias));
				_Participants.erase(alias);
			}
			it = _Reactions.erase(it);
			changed = true;
		}
		for (map<uint32, uint64>::iterator cool = _CooldownUntil.begin(); cool != _CooldownUntil.end();)
		{
			if (nowTick >= cool->second)
			{
				cool = _CooldownUntil.erase(cool);
				changed = true;
			}
			else
				++cool;
		}
		return changed;
	}

	bool CKaiDeathNotices::removeParticipant(uint32 alias, uint64 nowTick, vector<SKaiDeathRelease> &released)
	{
		(void)nowTick;
		map<uint32, SKaiDeathParticipant>::iterator it = _Participants.find(alias);
		if (it == _Participants.end())
			return false;
		const uint32 victimAlias = it->second.VictimAlias;
		released.push_back(SKaiDeathRelease(alias, victimAlias));
		_Participants.erase(it);
		map<uint32, SReaction>::iterator reaction = _Reactions.find(victimAlias);
		if (reaction != _Reactions.end())
		{
			vector<uint32> &members = reaction->second.Members;
			members.erase(remove(members.begin(), members.end(), alias), members.end());
			if (members.empty())
				_Reactions.erase(reaction);
		}
		return true;
	}

	bool CKaiDeathNotices::removeReaction(uint32 victimAlias, uint64 nowTick, vector<SKaiDeathRelease> &released)
	{
		(void)nowTick;
		return releaseReactionMembers(victimAlias, released);
	}

	bool CKaiDeathNotices::markAlive(uint32 victimAlias, uint64 nowTick, vector<SKaiDeathRelease> &released)
	{
		(void)nowTick;
		bool changed = false;
		if (_Handled.erase(victimAlias) != 0)
			changed = true;
		if (releaseReactionMembers(victimAlias, released))
			changed = true;
		return changed;
	}

	bool CKaiDeathNotices::cleanupCorpse(uint32 victimAlias, uint64 nowTick, vector<SKaiDeathRelease> &released)
	{
		return markAlive(victimAlias, nowTick, released);
	}

	size_t CKaiDeathNotices::collectActions(uint64 nowTick, uint64 intervalTicks, uint32 maxActions,
		vector<SKaiDeathAction> &out)
	{
		if (!_Enabled || maxActions == 0)
			return 0;
		size_t count = 0;
		for (map<uint32, SKaiDeathParticipant>::iterator it = _Participants.begin();
			it != _Participants.end() && count < (size_t)maxActions; ++it)
		{
			SKaiDeathParticipant &participant = it->second;
			if (participant.ActionCount >= KAI_DEATH_NOTICE_MAX_ACTIONS)
				continue;
			if (participant.NextActionTick > nowTick)
				continue;
			if (nowTick >= participant.UntilTick)
				continue;
			SKaiDeathAction action;
			action.Alias = participant.Alias;
			action.VictimAlias = participant.VictimAlias;
			action.Role = participant.Role;
			action.ActionIndex = participant.ActionCount;
			out.push_back(action);
			++count;
			++participant.ActionCount;
			if (intervalTicks == 0)
				participant.ActionCount = KAI_DEATH_NOTICE_MAX_ACTIONS;
			else
				participant.NextActionTick = saturatingAdd(nowTick, intervalTicks);
		}
		return count;
	}
}
