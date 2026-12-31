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
 *                ([A-Za-z0-9_.:-], max 64 chars). With txt= below the id is
 *                registered instead of looked up (NPC-168).
 *     mode       say | shout | emot
 *                say/shout: bot chat line in the say or shout channel,
 *                emot: custom emote text in the audience of the bot.
 *
 *   Optional NPC-88 condition tokens after the mode (any order, at most
 *   one of each; a row without them is unconditional, priority 0):
 *
 *         role=<name>   only NPCs whose role matches ([a-z0-9_], max 32)
 *         win=<a>-<b>   only minutes a..b-1 of the Ryzom day (0..1439,
 *                       a < b; no wrap over midnight)
 *         day=<d>       any | workday | festival (see KAI_SCHEDULE)
 *         season=<s>    spring | summer | autumn | winter
 *         prio=<0..100> priority; higher wins. When several entries match,
 *                       the highest priority tier is chosen; inside a tier
 *                       the caller's random value picks the entry.
 *         anim=<name>   NPC-130 animation emote played with the line; an
 *                       exact name of the KAI_EMOTE catalog (NPC-129).
 *                       Validated in every file.
 *         txt=<text>    NPC-168 literal phrase content. A shard without
 *                       deployed translation files has no phrase
 *                       dictionary, so such ids would resolve to
 *                       "<missing:...>". With txt= the loader registers the
 *                       id with IOS through SET_PHRASE (the message the AIS
 *                       uses) and the text renders without leveldesign.
 *                       Printable ASCII, no ';' '[' ']', max 200 chars.
 *
 *   An unknown or repeated anim= or txt= token rejects the whole file.
 *
 * Season convention: KAI has no weather source (weather lives in EGS), so
 * the season comes from the Ryzom day number: KAI_AMBIENT_SEASON_LENGTH_DAYS
 * days per season, day 0 is spring. The integrator only passes the day.
 *
 * Example
 * -------
 *
 *     # smith at the forge
 *     work;NPC_AMB_WORK_FORGE;say
 *     work;NPC_AMB_WORK_FORGE_EMOTE;emot
 *     wander;NPC_AMB_WANDER_0;say
 *     # merchant bark in the market window, louder on festival days
 *     chat;NPC_AMB_MARKET_OPEN;say;role=merchant;win=480-720;season=summer;prio=10
 *     chat;NPC_AMB_MARKET_FESTIVAL;shout;role=merchant;day=festival;prio=20
 *     chat;NPC_AMB_TAVERN_LAUGH;say;role=merchant;anim=laugh;prio=15
 *     # NPC-168: literal bark on shards without a phrase dictionary
 *     chat;dybark_market;say;txt=Fyros goods on the stall.;role=merchant;prio=10
 *
 * Validation (loader rejects the whole file, error names file and line):
 *   - at least one row
 *   - activity, phrase identifier and mode are valid
 *   - condition tokens are well formed and in range
 *
 * Rate: one chatter per instance every KAI_AMBIENT_MIN_INTERVAL_TICKS..
 * KAI_AMBIENT_MAX_INTERVAL_TICKS ticks (30..120 s at 10 ticks/s), NPC picked
 * at random. Per NPC: no second chatter before
 * KAI_AMBIENT_NPC_COOLDOWN_TICKS, and the entry just said is not repeated
 * (last-line memory; if it is the only match the NPC stays silent this
 * fire). One CAITimer in the manager, none per group, so the timer budget
 * of a group (4) stays unchanged.
 */

class CAIInstance;

namespace KAI_AMBIENT {
/// Chatter interval bounds in ticks (10 ticks/s: 30..120 s).
const uint32 KAI_AMBIENT_MIN_INTERVAL_TICKS = 300;
const uint32 KAI_AMBIENT_MAX_INTERVAL_TICKS = 1200;

/// Per-NPC gap between two chatter fires (10 ticks/s: 60 s).
const uint32 KAI_AMBIENT_NPC_COOLDOWN_TICKS = 600;

/// Highest row priority value.
const uint8 KAI_AMBIENT_MAX_PRIORITY = 100;

/// Season of a Ryzom day (no weather source in KAI): season length in days,
/// day 0 is spring.
const uint32 KAI_AMBIENT_SEASON_LENGTH_DAYS = 90;

/// Delivery mode of a pool entry.
enum EKaiAmbientMode : uint8
{
	KAI_AMB_SAY = 0,
	KAI_AMB_SHOUT,
	KAI_AMB_EMOTE,
	KAI_AMB_MODE_COUNT
};

/// Season filter values; KAI_AMB_SEASON_ANY matches every day.
enum EKaiAmbientSeason : uint8
{
	KAI_AMB_SEASON_ANY = 0,
	KAI_AMB_SPRING,
	KAI_AMB_SUMMER,
	KAI_AMB_AUTUMN,
	KAI_AMB_WINTER,
	KAI_AMB_SEASON_COUNT
};

/// Season of a Ryzom day (KAI_AMB_SPRING..KAI_AMB_WINTER).
uint8 seasonOfRyzomDay(uint32 ryzomDay);

/// One pool entry. Conditions without a token always match.
struct SAmbientEntry
{
	uint8 Activity; // KAI_SCHEDULE::EKaiActivity
	std::string PhraseId;
	uint8 Mode; // EKaiAmbientMode
	std::string Role;       // empty = any role
	uint16 WinStart;        // minute of day, inclusive
	uint16 WinEnd;          // minute of day, exclusive (1440 = open)
	uint8 DayType;          // KAI_SCHEDULE day mask, KAI_DAY_ANY = always
	uint8 Season;           // EKaiAmbientSeason
	uint8 Priority;         // 0..KAI_AMBIENT_MAX_PRIORITY
	std::string Anim;       // NPC-130: optional catalog animation, empty = none
	std::string Txt;        // NPC-168: literal text; say/shout speak it as a raw sentence, emot= registers it with SET_PHRASE; empty = phrase id lookup
};

/// NPC-184: an on-duty guard plays no ambient animation. A guard in a work slot
/// (watch, post, patrol duty) speaks its ambient lines restrained; free-time
/// slots and all other roles keep their `anim=` animations.
inline bool ambientAnimationAllowedForRole(const std::string &role, uint8 activity)
{
	return !(role == "guard" && activity == KAI_SCHEDULE::KAI_ACT_WORK);
}

/// True when the entry's txt= literal has to be registered as a phrase with IOS:
/// only an emot= line is looked up by phrase id on the client, a say/shout line
/// speaks the same literal as a raw sentence and needs no registration.
inline bool needsPhraseRow(const SAmbientEntry &entry)
{
	return !entry.Txt.empty() && entry.Mode == KAI_AMB_EMOTE;
}

/// Phrase pool keyed by routine activity.
struct SKaiAmbientPool
{
	std::vector<SAmbientEntry> Entries[KAI_SCHEDULE::KAI_ACT_COUNT];

	size_t entryCount() const;
	const std::vector<SAmbientEntry> &entries(uint8 activity) const;
};

/// Context one chatter fire is evaluated against.
struct SKaiAmbientContext
{
	uint16 MinuteOfDay;
	uint8 DayType;   // KAI_SCHEDULE::KAI_DAY_WORKDAY or KAI_DAY_FESTIVAL
	uint8 Season;    // seasonOfRyzomDay result
	std::string Role; // role of the NPC, empty = no role
};

/// Pick the entry to say for one NPC: matching conditions only, highest
/// priority tier, `randValue` picks inside the tier. `lastPhraseId` (the
/// line this NPC said last) is never repeated; NULL when nothing else
/// matches.
const SAmbientEntry *pickEntry(const SKaiAmbientPool &pool, uint8 activity, const SKaiAmbientContext &context, const std::string *lastPhraseId, uint32 randValue);

/// Parse and validate the pool text. On failure `error` holds
/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
bool parsePool(const std::string &text, const std::string &sourceName, SKaiAmbientPool &out, std::string &error);

/// Load and validate a pool file.
bool loadPoolFile(const std::string &path, SKaiAmbientPool &out, std::string &error);

/// NPC-168: send SET_PHRASE to IOS for the emot= entries with txt= content, so
/// a custom emote text resolves on a shard without deployed translation files.
/// A say/shout txt= entry needs no registration: it goes out as a raw sentence
/// (npcChatToChannelSentence, the `say "..."` path of NPC-167). Called once
/// after the pool loads (mirror already connected at tick time).
void registerPoolPhrases(const SKaiAmbientPool &pool);

/// NPC-196: answers whether one group of this instance is busy in a fight or in
/// a panic danger response. The script runtime installs its own check (it owns
/// the fight and danger state); chatter stays quiet for a busy group, so an
/// alarm call is not buried under camp talk.
typedef bool (*GroupSpeechBusy)(CAIInstance &instance, uint32 groupAlias);

/// NPC-212: the shared speech gate of the script runtime. Ambient chatter asks
/// it with the line key before it speaks, so camp talk shares the per-group
/// episode budget and duplicate memory with script `say` lines. NULL (no
/// runtime) lets the chatter run as before.
typedef bool (*GroupSpeechGate)(CAIInstance &instance, uint32 groupAlias, const std::string &lineKey);

/// NPC-212: the line key the ambient gossip speaks: the raw txt= literal when
/// one is set (the same key the `say` native passes), else the phrase id.
/// Two emitters of the same sentence thus share the duplicate window.
inline std::string speechLineKey(const SAmbientEntry &entry)
{
	return entry.Txt.empty() ? entry.PhraseId : entry.Txt;
}

/// Per-instance ambient chatter manager: one timer, one NPC per fire.
/// Active only when the cfg key KaiAmbientFile is set (empty default).
class CKaiAmbient
{
public:
	CKaiAmbient();

	/// True when the pool from KaiAmbientFile is loaded and non-empty.
	bool enabled() const;

	/// Register or replace an NPC with its compiled schedule (the
	/// schedule must stay alive while registered) and its role name
	/// (empty = no role, only unconditional rows match). AUDIT-150: the
	/// script binding is the registration point - the runtime attaches on
	/// bind and on hot reload, because only the bound group has a routine
	/// whose activity row can select pool entries.
	void attachNpc(uint32 alias, const KAI_SCHEDULE::SKaiSchedule *schedule, const std::string &role = "");
	/// Remove an NPC and its chatter memory (script unbind or rebind). A
	/// despawn keeps the binding, so chatter is suppressed there by the
	/// spawn and alive checks in chatterFor().
	void detachNpc(uint32 alias);
	size_t registeredCount() const { return _Npcs.size(); }

	/// Tick entry (CAIInstance::update). Fires at most one chatter when
	/// the timer expired: picks a registered NPC at random, derives its
	/// routine activity from the clock, skips gaps, sleep and activities
	/// without pool entries, then sends the entry through the bot's chat
	/// or emote channel. `nowRyzomTick` is the absolute Ryzom clock tick.
	void update(CAIInstance &instance, uint64 nowRyzomTick);

	/// NPC-196: install the busy check of the integrator (NULL = no check, the
	/// behavior before the speech throttle).
	void setSpeechBusyCheck(GroupSpeechBusy check) { _SpeechBusyCheck = check; }

	/// NPC-212: install the shared speech gate of the integrator (NULL = no
	/// gate; chatter then keeps its own last-line memory only).
	void setSpeechGate(GroupSpeechGate gate) { _SpeechGate = gate; }

private:
	struct SNpc
	{
		uint32 Alias;
		const KAI_SCHEDULE::SKaiSchedule *Schedule;
		std::string Role;
	};

	// NPC-116: contiguous storage, one index pick per fire instead of walking
	// a map from begin() up to the random index.
	std::vector<SNpc> _Npcs;
	CAITimer _Timer;
	GroupSpeechBusy _SpeechBusyCheck; // NPC-196: busy groups do not do camp talk
	GroupSpeechGate _SpeechGate;      // NPC-212: shared per-group speech budget

	// Last chatter tick and last phrase per NPC (cooldown, last-line memory).
	std::map<uint32, uint64> _LastChatterTick;
	std::map<uint32, std::string> _LastPhrase;

	/// The pool read once from KaiAmbientFile, shared by all instances.
	const SKaiAmbientPool &pool() const;

	// Fire one entry for a spawned NPC. Returns true when something was
	// sent.
	bool chatterFor(const SNpc &npc, CAIInstance &instance, uint32 ryzomDay, uint16 minuteOfDay, uint8 dayType, uint8 season, uint64 nowRyzomTick);
};
}

#endif // KAI_AMBIENT_H
