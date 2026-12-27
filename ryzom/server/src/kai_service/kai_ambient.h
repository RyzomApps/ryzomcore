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

#ifndef KAI_AMBIENT_H
#define KAI_AMBIENT_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"
#include "timer.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI ambient chatter pool format (NPC-53)
 * =========================================
 *
 * One text file is the phrase pool. Lines are read as UTF-8/ASCII text,
 * split on '\n'; a trailing '\r' is ignored.
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - every other line is one pool entry, fields separated by ';':
 *
 *         activity ; phraseId ; mode
 *
 *     activity   work | eat | chat | wander | look (routine activities,
 *                see KAI_SCHEDULE). No sleep entries: a sleeping NPC stays
 *                silent.
 *     phraseId   phrase identifier in the phrase translation file
 *                ([A-Za-z0-9_.:-], max 64 chars)
 *     mode       say | shout | emot
 *                say/shout: bot chat line in the say or shout channel,
 *                emot: custom emote text in the audience of the bot.
 *
 * Example
 * -------
 *
 *     # smith at the forge
 *     work;NPC_AMB_WORK_FORGE;say
 *     work;NPC_AMB_WORK_FORGE_EMOTE;emot
 *     wander;NPC_AMB_WANDER_0;say
 *
 * Validation (loader rejects the whole file, error names file and line):
 *   - at least one row
 *   - activity, phrase identifier and mode are valid
 *
 * Rate: one chatter per instance every KAI_AMBIENT_MIN_INTERVAL_TICKS..
 * KAI_AMBIENT_MAX_INTERVAL_TICKS ticks (30..120 s at 10 ticks/s), NPC and
 * entry picked at random. One CAITimer in the manager, none per group, so
 * the timer budget of a group (4) stays unchanged.
 */

namespace KAI_AMBIENT {
/// Chatter interval bounds in ticks (10 ticks/s: 30..120 s).
const uint32 KAI_AMBIENT_MIN_INTERVAL_TICKS = 300;
const uint32 KAI_AMBIENT_MAX_INTERVAL_TICKS = 1200;

/// Delivery mode of a pool entry.
enum EKaiAmbientMode : uint8
{
	KAI_AMB_SAY = 0,
	KAI_AMB_SHOUT,
	KAI_AMB_EMOTE,
	KAI_AMB_MODE_COUNT
};

/// One pool entry.
struct SAmbientEntry
{
	uint8 Activity; // KAI_SCHEDULE::EKaiActivity
	std::string PhraseId;
	uint8 Mode; // EKaiAmbientMode
};

/// Phrase pool keyed by routine activity.
struct SKaiAmbientPool
{
	std::vector<SAmbientEntry> Entries[KAI_SCHEDULE::KAI_ACT_COUNT];

	size_t entryCount() const;
	const std::vector<SAmbientEntry> &entries(uint8 activity) const;
};

/// Parse and validate the pool text. On failure `error` holds
/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
bool parsePool(const std::string &text, const std::string &sourceName, SKaiAmbientPool &out, std::string &error);

/// Load and validate a pool file.
bool loadPoolFile(const std::string &path, SKaiAmbientPool &out, std::string &error);

/// Per-instance ambient chatter manager: one timer, one NPC per fire.
/// Active only when the cfg key KaiAmbientFile is set (empty default).
class CKaiAmbient
{
public:
	CKaiAmbient();

	/// True when the pool from KaiAmbientFile is loaded and non-empty.
	bool enabled() const;

	/// Register or replace an NPC with its compiled schedule (the
	/// schedule must stay alive while registered).
	void attachNpc(uint32 alias, const KAI_SCHEDULE::SKaiSchedule *schedule);
	/// Remove an NPC (despawn).
	void detachNpc(uint32 alias);
	size_t registeredCount() const { return _Npcs.size(); }

	/// Tick entry (CAIInstance::update). Fires at most one chatter when
	/// the timer expired: picks a registered NPC at random, derives its
	/// routine activity from the clock, skips gaps, sleep and activities
	/// without pool entries, then sends the entry through the bot's chat
	/// or emote channel. `nowRyzomTick` is the absolute Ryzom clock tick.
	void update(class CAIInstance &instance, uint64 nowRyzomTick);

private:
	struct SNpc
	{
		uint32 Alias;
		const KAI_SCHEDULE::SKaiSchedule *Schedule;
	};

	std::map<uint32, SNpc> _Npcs;
	CAITimer _Timer;

	/// The pool read once from KaiAmbientFile, shared by all instances.
	const SKaiAmbientPool &pool() const;

	// Fire one entry for a spawned NPC. Returns true when something was
	// sent.
	bool chatterFor(const SNpc &npc, class CAIInstance &instance, uint32 ryzomDay, uint16 minuteOfDay, uint8 dayType);
};
}

#endif // KAI_AMBIENT_H
