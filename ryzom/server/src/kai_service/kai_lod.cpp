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

#include "stdpch.h"
#include "kai_lod.h"

using namespace std;
using namespace NLMISC;

// kai_lod CVars (cfg channel: read at service init). Drop and Wake are
// seconds; the module converts them with KAI_LOD_TICKS_PER_SECOND.
CVariable<bool> KaiLodEnabled("kai_lod", "KaiLodEnabled",
	"Enable KAI LOD tiers for NPC groups (NPC-98). Off: every group stays Close, as before.",
	false, 0, true);
CVariable<uint32> KaiLodDropSeconds("kai_lod", "KaiLodDropSeconds",
	"Seconds a group must stay out of vision (and out of a fight) before it drops to Middle or Far.",
	8, 0, true);
CVariable<uint32> KaiLodWakeSeconds("kai_lod", "KaiLodWakeSeconds",
	"Seconds a group must be in vision (or in a fight) before it wakes back to Close.",
	3, 0, true);

CKaiLod::CKaiLod()
	: _Queue(NULL)
	, _TierChanges(0)
{
	for (uint32 i = 0; i < Count; ++i)
		_TierCounts[i] = 0;
}

bool CKaiLod::isEnabled()
{
	return KaiLodEnabled.getValue();
}

CKaiLod::ETier CKaiLod::candidateTier(CKaiUpdateClass::EClass cls, bool districtOccupied)
{
	if (cls == CKaiUpdateClass::Fight || cls == CKaiUpdateClass::Visible)
		return Close;
	return districtOccupied ? Middle : Far;
}

void CKaiLod::attachQueue(CKaiBudgetQueue *queue)
{
	_Queue = queue;
}

CKaiLod::ETier CKaiLod::update(uint32 groupAlias, CKaiUpdateClass::EClass cls, bool districtOccupied, uint64 nowRyzomTick)
{
	if (!isEnabled())
		return Close;

	const ETier candidate = candidateTier(cls, districtOccupied);

	std::map<uint32, SLodState>::iterator it = _States.find(groupAlias);
	if (it == _States.end())
	{
		// First classification: take the candidate immediately, no window
		// at spawn, no transition event (the bindings exist from the spawn).
		SLodState state;
		state.Tier = candidate;
		state.Candidate = candidate;
		state.CandidateSince = nowRyzomTick;
		it = _States.insert(std::make_pair(groupAlias, state)).first;
		++_TierCounts[candidate];
		return candidate;
	}

	SLodState &state = it->second;
	if (candidate != state.Candidate)
	{
		// A flapping candidate restarts the window; the tier holds.
		state.Candidate = candidate;
		state.CandidateSince = nowRyzomTick;
	}

	ETier newTier = state.Tier;
	const uint64 dropTicks = (uint64)KaiLodDropSeconds.getValue() * KAI_LOD_TICKS_PER_SECOND;
	const uint64 wakeTicks = (uint64)KaiLodWakeSeconds.getValue() * KAI_LOD_TICKS_PER_SECOND;
	if (state.Candidate == Close)
	{
		if (nowRyzomTick - state.CandidateSince >= wakeTicks)
			newTier = Close;
	}
	else if (nowRyzomTick - state.CandidateSince >= dropTicks)
	{
		newTier = state.Candidate;
	}

	if (newTier != state.Tier)
	{
		--_TierCounts[state.Tier];
		++_TierCounts[newTier];
		++_TierChanges;
		if (_Queue != NULL)
			_Queue->enqueue(groupAlias, KAI_LOD::KAI_LOD_TASK_CHANGE, (uint32)state.Tier, (uint32)newTier);
		state.Tier = newTier;
	}
	return state.Tier;
}

CKaiLod::ETier CKaiLod::tierOf(uint32 groupAlias) const
{
	std::map<uint32, SLodState>::const_iterator it = _States.find(groupAlias);
	if (it == _States.end())
		return Close;
	return it->second.Tier;
}

void CKaiLod::detach(uint32 groupAlias)
{
	std::map<uint32, SLodState>::iterator it = _States.find(groupAlias);
	if (it == _States.end())
		return;
	--_TierCounts[it->second.Tier];
	_States.erase(it);
}

void CKaiLod::clearAll()
{
	for (uint32 i = 0; i < Count; ++i)
		_TierCounts[i] = 0;
	_States.clear();
	_TierChanges = 0;
}

uint32 CKaiLod::tierCount(ETier tier) const
{
	if (tier >= Count)
		return 0;
	return _TierCounts[tier];
}
