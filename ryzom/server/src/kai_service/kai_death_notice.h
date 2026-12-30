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

#ifndef KAI_DEATH_NOTICE_H
#define KAI_DEATH_NOTICE_H

#include "nel/misc/types_nl.h"

#include "kai_roles.h"

#include <map>
#include <set>
#include <string>
#include <vector>

/*
 * KAI death notice and mourning (NPC-189)
 * =======================================
 *
 * A freshly dead Dyron NPC is noticed by nearby free NPCs. A bounded subset
 * walks to a respectful ring around the corpse, mourns with catalog
 * animations and says a short line, one nearby civilian reports the death to
 * a guard, and one fitting on-duty guard responds to check or secure the
 * body. After a bounded time the participants disperse and the routine slot
 * valid at release is resumed by the runtime.
 *
 * The module is pure state: no EGS messages, no movement and no timers. The
 * runtime (kai_script_runtime.h/.cpp) polls the bound groups, snapshots the
 * corpse position before the body despawns, builds the candidate snapshot,
 * calls selectDeathPlan() and startReaction(), and drives the movement,
 * speech and animation emotes from the returned plan and actions.
 *
 * Selection rules:
 *   - mourners are free-time (wander, chat, look) non-anchored candidates
 *     within MournRadius of the corpse, nearest first, up to MaxMourners
 *   - the reporter is the nearest mourner with the NPC or merchant role
 *     (an off-duty guard is only the fallback when no civilian is free)
 *   - the guard responder is the nearest on-duty guard within GuardRadius;
 *     it is only picked when more than MinDutyGuardsRemaining on-duty guards
 *     are present in the candidate snapshot, so enough guards stay on duty
 *   - anchored roles (giver, trainer) never take part
 *
 * Lifecycle and cleanup:
 *   - one reaction per victim alias at a time; a victim that was handled is
 *     remembered in the handled set and blocked by a cooldown
 *   - a reaction ends at EndTick, every participant is returned in the
 *     release list, and the handled set keeps the still-present corpse from
 *     starting the reaction again
 *   - markAlive() clears the handled mark on respawn (the cooldown remains),
 *     cleanupCorpse() removes the reaction when the body despawns
 *   - removeParticipant() drops one NPC early (fight, scene, boundary,
 *     danger), and collectActions() schedules the repeated emotes/lines
 *
 * Ticks are absolute Ryzom ticks (10 ticks per second).
 */

namespace KAI_DEATH_NOTICE
{
	/// Upper bound of mourners selected for one corpse.
	const uint32 KAI_DEATH_NOTICE_MAX_MOURNERS = 6;
	/// Default mourners per corpse when the parameter is 0.
	const uint32 KAI_DEATH_NOTICE_DEFAULT_MOURNERS = 4;
	/// Upper bound of simultaneously active reactions per instance.
	const uint32 KAI_DEATH_NOTICE_MAX_ACTIVE = 4;
	/// Upper bound of actions (line/emote beats) of one participant.
	const uint32 KAI_DEATH_NOTICE_MAX_ACTIONS = 4;

	const double KAI_DEATH_NOTICE_DEFAULT_RADIUS = 25.0;
	const double KAI_DEATH_NOTICE_DEFAULT_GUARD_RADIUS = 40.0;
	const double KAI_DEATH_NOTICE_DEFAULT_STAND_RADIUS = 3.0;
	const uint64 KAI_DEATH_NOTICE_DEFAULT_DURATION_TICKS = 600;  // 60 s
	const uint64 KAI_DEATH_NOTICE_DEFAULT_COOLDOWN_TICKS = 1800; // 3 min
	const uint64 KAI_DEATH_NOTICE_DEFAULT_ACTION_INTERVAL_TICKS = 150; // 15 s

	/// Role of one participant in a death reaction.
	enum EDeathParticipantRole : uint8
	{
		KAI_DEATH_ROLE_MOURNER = 0,
		KAI_DEATH_ROLE_REPORTER,
		KAI_DEATH_ROLE_GUARD,
		KAI_DEATH_ROLE_COUNT
	};

	/// Name of a participant role ("mourner", "reporter", "guard").
	const char *participantRoleName(uint8 role);

	/// Parameters of one death notice reaction.
	struct SKaiDeathParams
	{
		double MournRadius;             // metres; free mourners farther away are ignored
		double GuardRadius;             // metres; guard responders farther away are ignored
		double StandRadius;             // metres; radius of the ring around the corpse
		uint32 MaxMourners;             // 0 = default, capped at MAX_MOURNERS
		uint32 MinDutyGuardsRemaining; // on-duty guards that must remain after one responds
		uint64 DurationTicks;           // lifetime of the gathering
		uint64 CooldownTicks;           // cooldown after the reaction for the same victim

		SKaiDeathParams();
	};

	/// Snapshot of one possible participant, built by the runtime.
	struct SKaiDeathCandidate
	{
		uint32 Alias;
		double X;
		double Y;
		uint8 Role;                 // KAI_ROLES::EKaiRole
		bool FreeForMourning;       // alive, free-time routine, not anchored, not busy
		bool CanRespondAsGuard;     // alive, on-duty guard, not anchored, not busy

		SKaiDeathCandidate()
			: Alias(0)
			, X(0.0)
			, Y(0.0)
			, Role(KAI_ROLES::KAI_ROLE_NPC)
			, FreeForMourning(false)
			, CanRespondAsGuard(false)
		{
		}
	};

	/// One selected participant and its standing target around the corpse.
	struct SKaiDeathParticipant
	{
		uint32 Alias;
		uint32 VictimAlias;
		uint8 Role;       // EDeathParticipantRole
		double TargetX;
		double TargetY;
		uint64 UntilTick;
		uint64 NextActionTick;
		uint32 ActionCount;

		SKaiDeathParticipant()
			: Alias(0)
			, VictimAlias(0)
			, Role(KAI_DEATH_ROLE_MOURNER)
			, TargetX(0.0)
			, TargetY(0.0)
			, UntilTick(0)
			, NextActionTick(0)
			, ActionCount(0)
		{
		}
	};

	/// Complete selection result for one corpse.
	struct SKaiDeathPlan
	{
		bool Valid;
		uint32 VictimAlias;
		double CorpseX;
		double CorpseY;
		uint32 ReporterAlias;
		uint32 GuardAlias;
		uint64 DurationTicks;
		uint64 CooldownTicks;
		std::vector<SKaiDeathParticipant> Participants;

		SKaiDeathPlan()
			: Valid(false)
			, VictimAlias(0)
			, CorpseX(0.0)
			, CorpseY(0.0)
			, ReporterAlias(0)
			, GuardAlias(0)
			, DurationTicks(0)
			, CooldownTicks(0)
		{
		}
	};

	/// Release of one participant; the runtime resumes its routine.
	struct SKaiDeathRelease
	{
		uint32 Alias;
		uint32 VictimAlias;

		SKaiDeathRelease() : Alias(0), VictimAlias(0) {}
		SKaiDeathRelease(uint32 alias, uint32 victimAlias)
			: Alias(alias), VictimAlias(victimAlias)
		{
		}
	};

	/// One due action (line/emote beat) of a participant.
	struct SKaiDeathAction
	{
		uint32 Alias;
		uint32 VictimAlias;
		uint8 Role;
		uint32 ActionIndex;

		SKaiDeathAction()
			: Alias(0)
			, VictimAlias(0)
			, Role(KAI_DEATH_ROLE_MOURNER)
			, ActionIndex(0)
		{
		}
	};

	/// Point on a ring around (x, y) at angle 2*pi*index/count.
	void ringPoint(double x, double y, double radius, uint32 index, uint32 count,
		double &outX, double &outY);

	/// Select mourners, reporter and guard responder from a candidate snapshot.
	/// Returns true and fills out when the plan has at least one participant.
	bool selectDeathPlan(uint32 victimAlias, double corpseX, double corpseY,
		const std::vector<SKaiDeathCandidate> &candidates,
		const SKaiDeathParams &params, SKaiDeathPlan &out);

	/// Per-instance death notice state.
	class CKaiDeathNotices
	{
	public:
		CKaiDeathNotices();

		/// Feature switch (the integrator sets it from the CVar; default off).
		void setEnabled(bool enabled) { _Enabled = enabled; }
		bool enabled() const { return _Enabled; }

		/// Drop all reactions, participants, cooldowns and handled marks.
		/// The enabled flag is configuration and stays unchanged.
		void clear();

		/// True when a reaction for victimAlias may start at nowTick: enabled,
		/// no active reaction, not handled for this death episode and not in
		/// cooldown.
		bool canStart(uint32 victimAlias, uint64 nowTick) const;

		/// Start a selected plan at nowTick. The victim gets its handled mark
		/// and cooldown; participants already in another reaction are skipped.
		/// False when the plan is invalid, the victim cannot start, the active
		/// cap is reached or no participant could be added.
		bool startReaction(const SKaiDeathPlan &plan, uint64 nowTick);

		bool hasActiveReaction(uint32 victimAlias) const;
		bool isParticipating(uint32 alias) const;
		const SKaiDeathParticipant *participantOf(uint32 alias) const;
		uint32 victimOf(uint32 alias) const;
		size_t participantCount() const { return _Participants.size(); }
		size_t activeReactionCount() const { return _Reactions.size(); }
		bool inCooldown(uint32 victimAlias, uint64 nowTick) const;
		/// Corpse position of an active reaction.
		bool reactionPosition(uint32 victimAlias, double &x, double &y) const;

		/// Advance to nowTick: end reactions at EndTick, append a release for
		/// every participant and prune expired cooldowns. Returns true when a
		/// reaction ended or a cooldown was pruned.
		bool update(uint64 nowTick, std::vector<SKaiDeathRelease> &released);

		/// Drop one participant early. If the reaction loses its last member,
		/// the reaction ends but the victim stays handled and cooled down.
		bool removeParticipant(uint32 alias, uint64 nowTick, std::vector<SKaiDeathRelease> &released);

		/// End one reaction and release its participants. The victim stays
		/// handled; used when the caller wants no restart for the same corpse.
		bool removeReaction(uint32 victimAlias, uint64 nowTick, std::vector<SKaiDeathRelease> &released);

		/// The victim respawned alive: clear its handled mark and end any
		/// active reaction for it. The cooldown stays.
		bool markAlive(uint32 victimAlias, uint64 nowTick, std::vector<SKaiDeathRelease> &released);

		/// The corpse despawned or was unbound: clear its handled mark and end
		/// any active reaction for it. The cooldown stays.
		bool cleanupCorpse(uint32 victimAlias, uint64 nowTick, std::vector<SKaiDeathRelease> &released);

		/// Collect due actions of active participants (at most maxActions),
		/// advance NextActionTick by intervalTicks and cap the actions per
		/// participant at KAI_DEATH_NOTICE_MAX_ACTIONS. intervalTicks 0 makes
		/// each participant act once.
		size_t collectActions(uint64 nowTick, uint64 intervalTicks, uint32 maxActions,
			std::vector<SKaiDeathAction> &out);

	private:
		struct SReaction
		{
			uint32 VictimAlias;
			double X;
			double Y;
			uint64 StartTick;
			uint64 EndTick;
			std::vector<uint32> Members;

			SReaction()
				: VictimAlias(0)
				, X(0.0)
				, Y(0.0)
				, StartTick(0)
				, EndTick(0)
			{
			}
		};

		std::map<uint32, SReaction> _Reactions;
		std::map<uint32, SKaiDeathParticipant> _Participants;
		std::map<uint32, uint64> _CooldownUntil;
		std::set<uint32> _Handled;
		bool _Enabled;

		bool releaseReactionMembers(uint32 victimAlias, std::vector<SKaiDeathRelease> &released);
		void eraseParticipant(uint32 alias);
	};
}

#endif // KAI_DEATH_NOTICE_H
