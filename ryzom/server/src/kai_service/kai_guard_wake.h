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

#ifndef KAI_GUARD_WAKE_H
#define KAI_GUARD_WAKE_H

#include "nel/misc/types_nl.h"

#include "kai_roles.h"

#include <map>
#include <vector>

/*
 * KAI alarm wake of sleeping guards (NPC-226)
 * ==========================================
 *
 * Off-duty guards despawn into apartment sleep when they reach their sleep
 * waypoint (SLEEP-DESPAWN). A genuine alarm - a player attacks a guard or a
 * town NPC, a witness calls for help, a citizen reports an attack or a body
 * to a guard - may fetch a small number of those sleeping guards from the
 * quarters so the night watch is not alone.
 *
 * The module is pure: it decides eligibility, selects at most a few nearest
 * sleeping guards and remembers alarm episodes so repeated fight ticks do not
 * wake more guards. The runtime (kai_script_runtime.h/.cpp) builds the
 * candidate snapshot, spawns the selected guards through the existing sleep
 * respawn path, sends them to the alarm and returns them to their quarters
 * when the episode ends.
 *
 * Rules:
 *   - only guard-role groups that are off duty in their sleep slot are
 *     eligible: role guard, routine present, sleep-despawned, sleep position
 *     known, not busy and not in a fight; anchored roles and other sleepers
 *     stay asleep;
 *   - selection is nearest first (alias tie breaker), bounded by both the
 *     radius around the alarm and the count cap;
 *   - one active alarm episode per source group: repeated fight ticks of the
 *     same source are suppressed, and an ended episode stays on cooldown so
 *     the next nearby tick does not wake the quarters again;
 *   - a guard is woken by one active episode only;
 *   - an episode expires after its max duration and releases its woken
 *     guards for the return to the quarters.
 *
 * Ticks are absolute Ryzom ticks (10 ticks per second).
 */

namespace KAI_GUARD_WAKE
{
	/// Default guards woken by one alarm episode.
	const uint32 KAI_GUARD_WAKE_DEFAULT_MAX_GUARDS = 2;
	/// Upper bound of guards woken by one alarm episode.
	const uint32 KAI_GUARD_WAKE_MAX_GUARDS = 4;
	/// Default search radius around the alarm in metres.
	const double KAI_GUARD_WAKE_DEFAULT_RADIUS = 80.0;
	/// Default cooldown after an alarm episode for the same source.
	const uint64 KAI_GUARD_WAKE_DEFAULT_COOLDOWN_TICKS = 600; // 60 s
	/// Default maximum duration of one alarm episode.
	const uint64 KAI_GUARD_WAKE_DEFAULT_EPISODE_TICKS = 1800; // 180 s
	/// Default hold at a non-fight alarm location (reported body).
	const uint64 KAI_GUARD_WAKE_DEFAULT_HOLD_TICKS = 600; // 60 s

	/// Why the quarters were woken (NPC-226): a fight needs armed guards to
	/// join the attacker, a death report needs guards to hold the corpse.
	enum EKaiWakeKind : uint8
	{
		KAI_WAKE_COMBAT = 0,
		KAI_WAKE_HOLD = 1
	};

	/// Snapshot of one sleeping candidate, built by the runtime.
	struct SKaiWakeCandidate
	{
		uint32 Alias;
		double X;                 // sleep position X (metres)
		double Y;                 // sleep position Y (metres)
		uint8 Role;               // KAI_ROLES::EKaiRole
		bool HasRoutine;
		bool Busy;                // scene, watch, death, patrol, guard response, pending wake
		bool SleepDespawned;      // off duty in the sleep slot, bots at the quarters portal
		bool HasSleepPos;         // recorded sleep position valid
		bool InFight;

		SKaiWakeCandidate()
			: Alias(0)
			, X(0.0)
			, Y(0.0)
			, Role(KAI_ROLES::KAI_ROLE_NPC)
			, HasRoutine(false)
			, Busy(false)
			, SleepDespawned(false)
			, HasSleepPos(false)
			, InFight(false)
		{
		}
	};

	/// True when the candidate may be woken by an alarm: a sleeping off-duty
	/// guard on a routine, at a known sleep position and not busy.
	bool isWakeEligible(const SKaiWakeCandidate &candidate);

	/// Result of one wake selection.
	struct SKaiWakeSelection
	{
		std::vector<uint32> Guards; // selected aliases, nearest first
		uint32 EligibleCount;       // eligible candidates inside the radius

		SKaiWakeSelection() : EligibleCount(0) {}
	};

	/// Pick at most maxGuards eligible candidates inside radiusMetres of the
	/// alarm, nearest first (alias as tie breaker). maxGuards is clamped to
	/// [0, KAI_GUARD_WAKE_MAX_GUARDS]; 0 or a non-positive radius selects none.
	SKaiWakeSelection selectWakeGuards(double alarmX, double alarmY,
		const std::vector<SKaiWakeCandidate> &candidates,
		uint32 maxGuards, double radiusMetres);

	/// Per-instance alarm episode state.
	class CKaiGuardWakes
	{
	public:
		CKaiGuardWakes();

		/// Drop all episodes, woken assignments and cooldowns.
		void clear();

		/// Start an alarm episode for sourceAlias at nowTick with the alarm kind
		/// (fight or death report). False when the source already has an active
		/// episode or is still in cooldown.
		bool beginEpisode(uint32 sourceAlias, double alarmX, double alarmY,
			EKaiWakeKind kind, uint64 nowTick, uint64 cooldownTicks, uint64 maxEpisodeTicks);

		bool isEpisodeActive(uint32 sourceAlias, uint64 nowTick) const;
		bool episodePosition(uint32 sourceAlias, double &alarmX, double &alarmY) const;
		bool episodeKind(uint32 sourceAlias, EKaiWakeKind &kind) const;

		/// Assign guardAlias to the episode of sourceAlias. False when the
		/// episode is unknown or the guard is already woken by another active
		/// episode.
		bool addWoken(uint32 sourceAlias, uint32 guardAlias);

		/// True while guardAlias is assigned to an active episode.
		bool isWoken(uint32 guardAlias) const;
		bool guardEpisodeSource(uint32 guardAlias, uint32 &sourceAlias) const;
		size_t wokenCount() const;

		/// End one active episode, append its woken guards to releasedGuards
		/// (in assignment order) and start the source cooldown.
		bool endEpisode(uint32 sourceAlias, uint64 nowTick, uint64 cooldownTicks,
			std::vector<uint32> &releasedGuards);

		/// End every active episode whose max duration elapsed at nowTick.
		/// Returns true when at least one episode ended.
		bool expireEpisodes(uint64 nowTick, std::vector<uint32> &releasedGuards);

		/// Drop guardAlias from the episode that woked it, e.g. after a
		/// pending wake was cancelled or the guard died.
		void forgetGuard(uint32 guardAlias);

		/// Active episode source aliases in ascending order.
		std::vector<uint32> activeSources() const;
		size_t activeEpisodeCount() const;

	private:
		struct SEpisode
		{
			uint32 SourceAlias;
			double AlarmX;
			double AlarmY;
			EKaiWakeKind Kind;
			uint64 StartTick;
			uint64 EndTick;       // 0 = no automatic expiry
			uint64 CooldownTicks;
			std::vector<uint32> Woken;

			SEpisode()
				: SourceAlias(0)
				, AlarmX(0.0)
				, AlarmY(0.0)
				, Kind(KAI_WAKE_COMBAT)
				, StartTick(0)
				, EndTick(0)
				, CooldownTicks(0)
			{
			}
		};

		std::map<uint32, SEpisode> _Episodes;
		std::map<uint32, uint64> _CooldownUntil;

		bool endEpisodeAt(uint32 sourceAlias, uint64 nowTick,
			std::vector<uint32> &releasedGuards);
	};
}

#endif // KAI_GUARD_WAKE_H
