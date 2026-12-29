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

#ifndef KAI_LOD_H
#define KAI_LOD_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

#include <map>

#include "kai_budget.h"
#include "kai_update_class.h"

// kai_lod CVars (cfg channel, read at service init).
extern NLMISC::CVariable<bool> KaiLodEnabled;
extern NLMISC::CVariable<uint32> KaiLodDropSeconds;
extern NLMISC::CVariable<uint32> KaiLodWakeSeconds;

namespace KAI_LOD
{
	// Seconds -> ticks conversion for the hysteresis CVars: the AI service
	// ticks at ~10 Hz (NPC-53/56), the same rate the script clock uses.
	const uint32 KAI_LOD_TICKS_PER_SECOND = 10;

	// Budget queue task id for a tier transition (TKaiBudgetTask). The
	// handler is the integrator; entry Instance = group alias, ParamA = old
	// tier (CKaiLod::ETier), ParamB = new tier.
	const uint16 KAI_LOD_TASK_CHANGE = 1;
}

/*
 * KAI LOD tiers (NPC-98), model: KCD2 far LOD
 *
 * Three tiers per NPC group, script-transparent:
 *
 * - Close : group in vision (or in a fight). Full group update, script VM,
 *   perception pass.
 * - Middle: a player is in the district but the group is not visible. Slot
 *   state derived from the clock, script VM only on events, no perception.
 * - Far   : no player in the district. No VM at all, schedule table math
 *   only; the per-group script bindings are released on the transition to
 *   Far and rebuilt when the group leaves Far.
 *
 * The candidate tier comes from the update class the group update already
 * computed (NPC-51/NPC-57: Fight / Visible / Far) plus district occupancy
 * (NPC-69 bookkeeping, supplied by the integrator): Fight and Visible give
 * Close, Far gives Middle when the district is occupied and Far otherwise.
 *
 * Hysteresis (KCD2: out of vision for N seconds before dropping, visible
 * for M seconds before waking, both in cfg): a group switches to its
 * candidate only after the candidate has held unchanged for the window -
 * Close needs KaiLodWakeSeconds, any lower tier needs KaiLodDropSeconds.
 * Flapping at the vision edge resets the window and never switches. The
 * first classification of a group takes its candidate immediately (no
 * window at spawn).
 *
 * Transitions go through the tick budget queue (NPC-58): CKaiLod enqueues
 * one KAI_LOD_TASK_CHANGE entry per tier change (old tier, new tier), the
 * integrator drains it and does the work - release bindings on Far entry,
 * rebuild bindings on re-entry and run the group's enter state once after
 * deriving the slot from the clock (CKaiRoutineController::deriveAt, NPC-44),
 * so a far group that comes back lands in the same slot and waypoint it
 * would have had without the LOD.
 *
 * Scripts never see the tier: nothing here reaches the script VM or the
 * natives; a far group runs zero native calls because the integrator does
 * not tick its VM while the tier is Far.
 *
 * Feature flag KaiLodEnabled, off by default: update() then returns Close
 * for every group, tracks nothing and enqueues nothing, exactly the legacy
 * behaviour (ADR 020).
 */
class CKaiLod
{
public:
	enum ETier
	{
		Close = 0,
		Middle,
		Far,
		Count,
	};

	CKaiLod();

	// True when the LOD system is enabled (KaiLodEnabled).
	static bool isEnabled();

	// Candidate tier of a group from its update class and district
	// occupancy, without hysteresis.
	static ETier candidateTier(CKaiUpdateClass::EClass cls, bool districtOccupied);

	// Queue the transitions are enqueued into. NULL: transitions are
	// counted but not queued (tests, standalone use).
	void attachQueue(CKaiBudgetQueue *queue);

	// Classify a group for this tick and return its current tier. Called
	// once per group per group-update visit (end of CSpawnGroupNpc::update,
	// like CKaiUpdateClass). Returns Close when the feature is off.
	ETier update(uint32 groupAlias, CKaiUpdateClass::EClass cls, bool districtOccupied, uint64 nowRyzomTick);

	// Current tier of a tracked group; Close for an untracked one.
	ETier tierOf(uint32 groupAlias) const;

	// Forget a group (despawn). Counter bookkeeping stays consistent.
	void detach(uint32 groupAlias);

	// Forget everything (service restart).
	void clearAll();

	// Counters for the tick stats and the bench (NPC-55/105).
	uint32 tierCount(ETier tier) const;
	uint32 trackedGroups() const { return (uint32)_States.size(); }
	uint64 tierChanges() const { return _TierChanges; }

private:
	struct SLodState
	{
		ETier Tier;
		ETier Candidate;
		uint64 CandidateSince;
	};

	std::map<uint32, SLodState> _States;
	CKaiBudgetQueue *_Queue;
	uint32 _TierCounts[Count];
	uint64 _TierChanges;
};

#endif // KAI_LOD_H
