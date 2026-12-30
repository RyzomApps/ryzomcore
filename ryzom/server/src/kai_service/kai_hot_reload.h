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

#ifndef KAI_HOT_RELOAD_H
#define KAI_HOT_RELOAD_H

#include "nel/misc/types_nl.h"

#include "kai_script.h"
#include "kai_script_compile.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI script hot reload (NPC-75)
 * =============================
 *
 * Development helper for KAI-owned `.kai` scripts. Off by default through
 * the cfg key KaiHotReload (CVar group "kai").
 *
 * When enabled, update() checks the watched script files at a bounded poll
 * interval (KAI_HOT_RELOAD_POLL_TICKS, 5 seconds at 10 ticks/s). A changed
 * file is read once and compiled through KAI_SCRIPT::compileScript:
 *
 *   - a rejected edit logs its file:line:col diagnostics and the group keeps
 *     the script it already runs;
 *   - an accepted edit that compiles to a different group is held as the
 *     pending version of every watched group that uses the file;
 *   - at the next state boundary the runtime calls onStateBoundary for that
 *     group. The pending version becomes the current one and the method
 *     returns its pointer so the caller can re-register the routine
 *     schedule and the handler bytecode of the group.
 *
 * The module does no runtime work itself beyond reading files and
 * compiling; the caller owns the runtime structures built from the returned
 * SKaiCompiledGroup. The state boundary is the KAI slot boundary (user
 * event KAI_USER_EVENT_SLOT, NPC-41) or any state change the runtime treats
 * as the next boundary for that group.
 *
 * AUDIT-149: watching is a dev cost, so the runtime only calls watchScript
 * while KaiHotReload is set. With the CVar off no script file is read,
 * compiled or held a second time by this module. Enable the CVar before the
 * scripts are bound, or bind a script again (kaiLoadScript) after enabling it.
 *
 * Watched files are compiled with the world flag source the runtime passed
 * through setWorldFlagSource, the same one the scripts were loaded with:
 * `if=` / `unless=` routine rows (NPC-62) stay valid through a reload.
 *
 * Log lines (shown at the log level of nlinfo/nlwarning):
 *   KAI hot reload: group '<name>' (<instance>:<alias>) script '<file>' changed, reload pending until next state boundary
 *   KAI hot reload: <file>:<line>:<col>: <message>
 *   KAI hot reload: group '<name>' (<instance>:<alias>) script '<file>' rejected, loaded script kept
 *   KAI hot reload: group '<name>' (<instance>:<alias>) reloaded from '<file>' at tick <tick>
 */

namespace KAI_HOT_RELOAD
{
	/// Minimum ticks between two file scans while KaiHotReload is enabled.
	const uint32 KAI_HOT_RELOAD_POLL_TICKS = 50;

	/// A watched group: the AI instance number and the group alias.
	struct SGroupKey
	{
		uint32 InstanceNumber;
		uint32 GroupAlias;

		SGroupKey() : InstanceNumber(0), GroupAlias(0) {}
		SGroupKey(uint32 instanceNumber, uint32 groupAlias)
			: InstanceNumber(instanceNumber), GroupAlias(groupAlias)
		{
		}

		bool operator<(const SGroupKey &other) const
		{
			if (InstanceNumber != other.InstanceNumber)
				return InstanceNumber < other.InstanceNumber;
			return GroupAlias < other.GroupAlias;
		}
	};

	/// Watches KAI script files for changed groups. One instance per service
	/// (or per AI instance); watched groups are keyed by instance and alias.
	class CKaiHotReload
	{
	public:
		CKaiHotReload();

		/// Read and compile the script file and watch it for changes. The
		/// compiled group becomes the current version of the group. Returns
		/// false with diagnostics when the file cannot be read or does not
		/// compile; nothing is watched in that case.
		bool watchScript(uint32 instanceNumber, uint32 groupAlias, const std::string &groupName,
			const std::string &filePath, std::vector<KAI_SCRIPT::SDiagnostic> &diagnostics);

		/// Stop watching one group. Returns true when the group was watched.
		bool unwatchGroup(uint32 instanceNumber, uint32 groupAlias);

		/// Stop watching every group of one AI instance. Returns the number
		/// of groups removed.
		size_t unwatchInstance(uint32 instanceNumber);

		/// Stop watching everything (service release).
		void clear();

		/// Number of watched groups.
		size_t watchedCount() const { return _Groups.size(); }

		/// True while the dev cfg key KaiHotReload is set.
		bool enabled() const;

		/// Sets the world flag source used to compile watched files (the
		/// runtime passes the CKaiWorldState it loaded the scripts with).
		/// NULL, the default, keeps the loader default: a script with
		/// `if=` / `unless=` routine rows is rejected (NPC-62).
		void setWorldFlagSource(const KAI_SCHEDULE::IKaiWorldFlagSource *worldFlags);

		/// The currently applied compiled group, or NULL when the group is not
		/// watched. The pointer stays valid until the next onStateBoundary
		/// applies a reload or the group is unwatched.
		const KAI_SCRIPT::SKaiCompiledGroup *currentGroup(uint32 instanceNumber, uint32 groupAlias) const;

		/// True when a changed version of the group's script waits for the
		/// next state boundary.
		bool hasPending(uint32 instanceNumber, uint32 groupAlias) const;

		/// Number of groups with a pending reload.
		size_t pendingCount() const;

		/// Tick entry: no-op unless KaiHotReload is set; scans at most once
		/// every KAI_HOT_RELOAD_POLL_TICKS ticks.
		void update(uint64 nowTick);

		/// Scan all watched files now, regardless of the CVar and the poll
		/// interval (tests and a manual dev command). Returns the number of
		/// groups that got a new pending version.
		size_t scan();

		/// State boundary of one group. Applies the pending version when
		/// there is one and returns the new current compiled group; returns
		/// NULL when nothing was pending.
		const KAI_SCRIPT::SKaiCompiledGroup *onStateBoundary(uint32 instanceNumber, uint32 groupAlias, uint64 nowTick);

	private:
		struct SGroup
		{
			std::string GroupName;
			std::string FilePath;
			uint64 ObservedHash; // last source content seen (accepted or rejected)
			uint64 AppliedHash;  // source content of Current
			uint64 PendingHash;  // source content of Pending
			std::string CurrentDump;
			std::string PendingDump;
			std::string LastFileError;
			KAI_SCRIPT::SKaiCompiledGroup Current;
			KAI_SCRIPT::SKaiCompiledGroup Pending;
			bool HasPending;

			SGroup() : ObservedHash(0), AppliedHash(0), PendingHash(0), HasPending(false) {}
		};

		struct SFileRead
		{
			bool Ok;
			std::string Content;
			uint64 Hash;
			std::string Error;

			SFileRead() : Ok(false), Hash(0) {}
		};

		std::map<SGroupKey, SGroup> _Groups;
		uint64 _NextPollTick;
		bool _PollScheduled;
		const KAI_SCHEDULE::IKaiWorldFlagSource *_WorldFlags;

		static bool readFile(const std::string &path, SFileRead &out);
		static uint64 hashSource(const std::string &content);
	};
}

#endif // KAI_HOT_RELOAD_H
