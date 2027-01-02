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

#ifndef KAI_SCHEDULE_H
#define KAI_SCHEDULE_H

#include "nel/misc/types_nl.h"
#include "kai_freepoint.h"

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

/*
 * KAI schedule table format (NPC-40)
 * ==================================
 *
 * One text file is one day table: 1..n slot rows, gaps between rows are
 * allowed (a gap is a time of day without a routine slot). Lines are read as
 * UTF-8/ASCII text, split on '\n'; a trailing '\r' is ignored.
 *
 *   - blank lines and text from '#' to the end of the line are comments
 *   - every other line is one row, fields separated by ';'
 *   - the five mandatory fields are:
 *
 *         from ; to ; activity ; waypoint ; zone
 *
 *     from, to   HH:MM, 00:00..24:00; 24:00 only as 'to'; from < to.
 *                Stored as minutes since midnight (uint16, 0..1440).
 *     activity   work | eat | chat | wander | look | sleep
 *     waypoint   alias name ([A-Za-z0-9_.:-], max 64 chars) or '-' for none
 *     zone       zone name (same name rule) or '-' for none
 *
 *   - optional fields follow as key=value pairs, separated by ';':
 *
 *         variant=<n>      slot variant index, 0..255, default 0
 *         weight=<n>       pick weight of the variant, 1..255, default 1
 *         day=<mask>       any | workday | festival | workday|festival
 *                          (any cannot be combined), default any
 *         p=<0..1>         one-shot probability, default 1
 *         if=<flag>        row kept only while the world state flag <flag>
 *                          is set (NPC-62)
 *         unless=<flag>    row kept only while the world state flag <flag>
 *                          is unset (NPC-62)
 *                          gates are evaluated once at load time against
 *                          the IKaiWorldFlagSource given to the loader; a
 *                          gated row without flag source is a load error,
 *                          a gated-off row is dropped from the compiled
 *                          table and takes part in no duplicate, overlap
 *                          or variant check
 *         off=<mode>       offscreen behaviour in a backstage district
 *                          (NPC-99): walk | stay | patrol | none, default
 *                          walk
 *
 *   - optional header lines before the rows declare the template traits of
 *     the NPC (NPC-100), one trait per line:
 *
 *         confidence ; 60
 *         energy ; 40
 *         sociability ; 80
 *
 *     the value is an integer 0..100. A trait the template does not declare
 *     is KAI_TRAIT_DEFAULT (50), which keeps today's behaviour. A trait
 *     written twice is a load error. The personality layer in kai_roles.h
 *     scales with them: confidence the flee distance and wait of the danger
 *     response (NPC-86), energy the wander pause and chatter interval
 *     (NPC-53/88), sociability the scene and gathering starts (NPC-68/85).
 *
 *   - an optional `template` header line before the rows (NPC-108) overrides
 *     script parameters of the same file, one `name=value` per ';' field:
 *
 *         template ; speed=3 ; greeting="hello"
 *
 *     a value is raw text up to the next ';' or comment, or a double-quoted
 *     string with the escapes `\"`, `\\`, `\n`, `\r`, `\t`. One template
 *     line per table, at most one option per name; a duplicate line,
 *     duplicate option, malformed option or a template line after the first
 *     row is a load error. The schedule layer stores the raw options; the
 *     script compiler checks the names and types against the `param` lines of
 *     the npc block (kai_script_compile.cpp).
 *
 *   - fields are trimmed of spaces and tabs around their value
 *
 * Example
 * -------
 *
 *     # trainer at the post, free afternoon with weighted variants
 *     06:00;12:00;work;wp_post;matis
 *     12:00;13:00;eat;wp_fire;matis
 *     13:00;18:00;wander;wp_well;matis;variant=0;weight=5;day=workday
 *     13:00;18:00;chat;wp_well;matis;variant=1;weight=3;day=workday
 *     13:00;18:00;look;wp_bridge;matis;variant=2;weight=1;day=festival
 *     13:00;18:00;look;wp_shrine;matis;variant=3;weight=1;p=0.25
 *     18:00;22:00;chat;wp_well;matis;day=any
 *     22:00;24:00;sleep;-;-
 *
 * Variants of one time slot share the same `from` and `to`; their variant
 * indices must be unique per day type in the slot. A variant with p < 1 is
 * optional and picked at most once on a day (the pick itself is done by
 * NPC-45).
 *
 * Validation (loader rejects the whole table, error names file and line):
 *   - at least one row
 *   - every time, activity, name, number and day mask is valid
 *   - weight in 1..255, p in 0..1, variant in 0..255
 *   - no duplicate (from, to, variant) on day masks that share a day type
 *   - rows whose day masks can apply to the same day type must not overlap
 *     in time unless they are variants of the same (from, to) slot; touching
 *     end/start times do not overlap
 *   - gate flag names follow the waypoint name rule without ':'; a table
 *     with gates needs a world state flag source (see IKaiWorldFlagSource)
 *   - trait header lines name confidence, energy or sociability, carry
 *     exactly one value in 0..100, and appear at most once per trait
 */

namespace KAI_ROLES
{
	enum EKaiRole : uint8;
}

namespace KAI_SCHEDULE
{

	/// Routine activity names of the schedule layer (`06 Routine Design.md`).
	enum EKaiActivity : uint8
	{
		KAI_ACT_WORK = 0,
		KAI_ACT_EAT,
		KAI_ACT_CHAT,
		KAI_ACT_WANDER,
		KAI_ACT_LOOK,
		KAI_ACT_SLEEP,
		KAI_ACT_COUNT
	};

	/// Day-type mask bits of a slot row.
	enum EKaiDayMask : uint8
	{
		KAI_DAY_ANY = 0x01,
		KAI_DAY_WORKDAY = 0x02,
		KAI_DAY_FESTIVAL = 0x04
	};

	const uint16 KAI_MINUTES_PER_DAY = 24 * 60;

	/// Template traits of a schedule template (NPC-100): integer 0..100.
	const uint8 KAI_TRAIT_MAX = 100;
	/// Trait value of a template that declares none: every scale in
	/// kai_roles.h is 100% at this value, so today's behaviour is unchanged.
	const uint8 KAI_TRAIT_DEFAULT = 50;

	/// Trait header line names of a table. `slot` is 0 = confidence,
	/// 1 = energy, 2 = sociability; false for any other field name.
	bool traitFieldFromName(const std::string &name, uint8 &slot);

	/// Offscreen behaviour of a slot row in a backstage district (NPC-99).
	enum EKaiOffMode : uint8
	{
		KAI_OFF_WALK = 0,   // walk to the waypoint at an estimated arrival tick
		KAI_OFF_STAY,       // place at the waypoint at the boundary, no walk
		KAI_OFF_PATROL,     // keep the NPC's patrol loop running
		KAI_OFF_NONE,       // leave the NPC unplaced
		KAI_OFF_COUNT
	};

	const char *offModeName(uint8 mode);
	bool offModeFromName(const std::string &name, uint8 &mode);

	/// Posture a routine slot asks for (NPC-135). The values mirror
	/// EKaiRoutinePosture in kai_script_runtime.h; the schedule layer stays
	/// independent of the runtime header.
	enum EKaiSlotPosture : uint8
	{
		KAI_SLOT_POSTURE_NORMAL = 0,
		KAI_SLOT_POSTURE_SIT,
		KAI_SLOT_POSTURE_REST,
		KAI_SLOT_POSTURE_COUNT
	};

	const char *slotPostureName(uint8 posture);
	bool slotPostureFromName(const std::string &name, uint8 &posture);

	/// One compiled slot row (4 x uint16 + 8 x uint8 + 2 x float).
	struct SKaiSlotRow
	{
		uint16 From;        // minutes since midnight, 0..1439
		uint16 To;          // minutes since midnight, 1..1440, To > From
		uint16 Waypoint;    // index into SKaiSchedule::Waypoints, 0 = none
		uint16 Zone;        // index into SKaiSchedule::Zones, 0 = none
		uint8 Activity;     // EKaiActivity
		uint8 Variant;      // variant index inside the (From, To) slot
		uint8 Weight;       // 1..255
		uint8 DayMask;      // EKaiDayMask bits
		uint8 OffMode;      // EKaiOffMode, default KAI_OFF_WALK
		uint8 Posture;      // EKaiSlotPosture, meaningful only when HasPosture
		uint8 HasPosture;   // 1 when the row carried a posture option (NPC-135)
		uint8 HasJog;       // 1 when the row carried a jog option (NPC-250)
		float Probability;  // 0..1, 1 = always
		float JogProbability; // 0..1 per-day jog chance of a free-time row (NPC-250)
	};

	/// One slot of the compiled flat view (NPC-47): the unique (From, To)
	/// pair and the span of its rows inside SKaiSchedule::SlotRows.
	struct SKaiCompiledSlot
	{
		uint16 From;       // minutes since midnight, 0..1439
		uint16 To;         // minutes since midnight, 1..1440
		uint32 RowStart;   // first entry in SKaiSchedule::SlotRows
		uint32 RowCount;   // entries, in table row order
	};

	/// One slot row of the compiled flat view: everything a runtime slot
	/// resolution or variant pick needs, as integers (NPC-47). RollStream is
	/// the roll stream of an optional row (1.. per slot, in row order; see
	/// NPC-45), 0 for a row that always takes part; ProbLimit is the
	/// precomputed threshold p * 2^32 its per-day roll must stay below.
	struct SKaiCompiledRow
	{
		uint32 RowIndex;   // index into SKaiSchedule::Rows
		uint32 ProbLimit;  // roll < ProbLimit to take part (RollStream != 0)
		uint16 RollStream; // 0 = no roll, else 1.. inside the slot
		uint8 DayMask;     // EKaiDayMask bits
		uint8 Weight;      // 1..255
	};

	/// One `name=value` option of the `template` header line (NPC-108).
	/// Value holds the parsed text (unescaped for a quoted string).
	struct SKaiTemplateOption
	{
		std::string Name;
		std::string Value;
		uint32 TableLine; // 1-based line of the template header in the table

		SKaiTemplateOption() : TableLine(0) {}
	};

	/// A loaded and validated day table. The Slots/SlotRows flat view is
	/// compiled once per table (NPC-47): unique (From, To) pairs in
	/// first-appearance order, the rows of each slot grouped in one integer
	/// array. Slot lookup, variant pick and the jittered boundary sets walk
	/// these arrays only - no string, map or float work and no temporary
	/// allocation at runtime.
	struct SKaiSchedule
	{
		std::vector<SKaiSlotRow> Rows;
		std::vector<std::string> Waypoints; // 0 = "", then names in intern order
		std::vector<std::string> Zones;     // 0 = "", then names in intern order
		std::vector<uint16> Boundaries;     // sorted unique slot boundaries, 0..1439
		std::vector<SKaiCompiledSlot> Slots;   // unique (From, To) slots, first-appearance order
		std::vector<SKaiCompiledRow> SlotRows; // rows grouped per slot, table row order

		// Template traits from the header lines (NPC-100). A table built by
		// hand (script routine rows, NPC-73) carries the default: 50.
		uint8 Confidence;
		uint8 Energy;
		uint8 Sociability;

		// Template parameter overrides from the optional header line
		// (NPC-108), in line order; TemplateLine is 0 when there is none.
		std::vector<SKaiTemplateOption> TemplateOptions;
		uint32 TemplateLine;

		SKaiSchedule()
			: Confidence(KAI_TRAIT_DEFAULT)
			, Energy(KAI_TRAIT_DEFAULT)
			, Sociability(KAI_TRAIT_DEFAULT)
			, TemplateLine(0)
		{
		}

		size_t rowCount() const { return Rows.size(); }
		size_t slotCount() const { return Slots.size(); }
		const std::string &waypointName(uint16 id) const;
		const std::string &zoneName(uint16 id) const;
	};

	/// Name of an activity as used in the table text ("work", ...).
	const char *activityName(uint8 activity);
	/// Parse an activity name; false if unknown.
	bool activityFromName(const std::string &name, uint8 &activity);
	/// Parse HH:MM to minutes; 24:00 gives 1440 only when allowEndOfDay is set.
	bool parseClock(const std::string &text, uint16 &minutes, bool allowEndOfDay);
	/// Effective day types a row mask applies to (workday/festival bits).
	uint8 effectiveDayMask(uint8 mask);
	/// True when a row with mask `mask` applies on a day of type `dayType`
	/// (KAI_DAY_WORKDAY or KAI_DAY_FESTIVAL).
	bool dayMaskMatches(uint8 mask, uint8 dayType);

	/// Upper bound for the rows of one slot (the variant rows sharing a
	/// (from, to) window). parseTable rejects a table that exceeds it, which
	/// is what keeps the candidate arrays of a pick stack-sized.
	const uint16 KAI_MAX_SLOT_ROWS = 64;

	/// Build the flat slot view of a table (see the SKaiSchedule note):
	/// slots, grouped rows, roll streams and roll thresholds. parseTable
	/// compiles every table it accepts; call it after filling Rows by hand.
	bool compileSlots(SKaiSchedule &schedule, std::string &error);

	/// Name rule for `if=` / `unless=` gate flags (NPC-62): the schedule name
	/// characters without ':' (':' separates the persistent variable layer,
	/// key `kai:<flag>`).
	bool validFlagName(const std::string &name);

	/// World state flag reader for `if=` / `unless=` row gates (NPC-62).
	/// The persistence-backed implementation is CKaiWorldState in
	/// kai_world_state.h; a stub is enough in tests. The pure schedule layer
	/// never includes the persistence code itself.
	class IKaiWorldFlagSource
	{
	public:
		virtual ~IKaiWorldFlagSource() {}
		/// True while the named world state flag is set.
		virtual bool isFlagSet(const std::string &flagName) const = 0;
	};

	/// Parse and validate one table from text. On failure `error` holds
	/// "<source>:<line>: <message>" (or "line <line>: <message>" without source).
	/// `flags` evaluates the `if=` / `unless=` gates of the table (NPC-62);
	/// rows without gates load with or without a flag source, a gated row
	/// without one is a load error.
	bool parseTable(const char *data, size_t size, const std::string &sourceName, SKaiSchedule &out, std::string &error, const IKaiWorldFlagSource *flags = NULL);
	bool parseTable(const std::string &text, const std::string &sourceName, SKaiSchedule &out, std::string &error, const IKaiWorldFlagSource *flags = NULL);

	/// Load and validate a table file.
	bool loadTableFile(const std::string &path, SKaiSchedule &out, std::string &error, const IKaiWorldFlagSource *flags = NULL);

	// ------------------------------------------------------------------
	// Guard post table (NPC-118)
	// ------------------------------------------------------------------
	//
	// Post table file (cfg key KaiPostFile, empty = off). Lines are read
	// like the schedule table: '#' starts a comment, fields are trimmed of
	// spaces and tabs, blank lines are skipped. One line per post:
	//
	//   post;<name>;<waypoint>;<cell>;<spot>;<reliefLeadTicks>;<maxWaitTicks>
	//
	//   name            post name as used by the template `post` field
	//   waypoint        schedule waypoint alias of the post
	//   cell, spot      freepoint location (cell id and spot id, non-zero)
	//   reliefLeadTicks incoming guard starts walking this many ticks early
	//   maxWaitTicks    outgoing guard keeps the post at most this long
	//
	// Whole file rejected on any error ("<source>:line <n>: <message>");
	// an empty table (no rows) is valid and means guard relief is off.
	// Posts are interned once into flat arrays (ids 1..postCount, 0 = unknown).

	/// One compiled post of the guard relief table.
	struct SKaiPost
	{
		uint16 Name;              // index into SKaiPostTable::Names (1..n)
		uint16 Waypoint;          // index into SKaiPostTable::Waypoints (1..n)
		uint32 Cell;              // freepoint cell id
		uint32 Spot;              // freepoint spot id
		uint32 ReliefLeadTicks;   // incoming guard lead time
		uint32 MaxWaitTicks;      // outgoing guard maximum wait

		SKaiPost()
			: Name(0)
			, Waypoint(0)
			, Cell(0)
			, Spot(0)
			, ReliefLeadTicks(0)
			, MaxWaitTicks(0)
		{
		}
	};

	/// A loaded and validated guard post table. Names and waypoints are
	/// interned once; Posts[1..postCount] are the flat compiled entries.
	struct SKaiPostTable
	{
		std::vector<SKaiPost> Posts;            // 0 = unused, 1.. = posts
		std::vector<std::string> Names;         // 0 = "", then names in intern order
		std::vector<std::string> Waypoints;     // 0 = "", then names in intern order

		size_t postCount() const { return Posts.empty() ? (size_t)0 : Posts.size() - 1; }
		bool empty() const { return postCount() == 0; }
		/// Post id of a post name (1..postCount), 0 when unknown.
		uint16 findPost(const std::string &name) const;
		/// Entry of a post id (1..postCount); zeroed entry for 0/unknown.
		const SKaiPost &post(uint16 postId) const;
		/// Post name of an id (1..postCount), empty for 0/unknown.
		const std::string &postName(uint16 postId) const;
		/// Waypoint name of an id (1..postCount), empty for 0/unknown.
		const std::string &postWaypoint(uint16 postId) const;
	};

	/// Parse and validate a post table from text. On failure `error` holds
	/// "<source>:line <line>: <message>" (or "line <line>: <message>" without
	/// source). An empty table is valid (guard relief off).
	bool parsePostTable(const char *data, size_t size, const std::string &sourceName, SKaiPostTable &out, std::string &error);
	bool parsePostTable(const std::string &text, const std::string &sourceName, SKaiPostTable &out, std::string &error);
	/// Load and validate a post table file.
	bool loadPostTableFile(const std::string &path, SKaiPostTable &out, std::string &error);

	/// Load the post table from cfg key KaiPostFile once (empty = off,
	/// parse errors log a warning and leave the table empty).
	const SKaiPostTable &sharedPostTable();

	// ------------------------------------------------------------------
	// Schedule runner (NPC-41)
	// ------------------------------------------------------------------
	//
	// The runner works on absolute Ryzom ticks: one Ryzom minute is
	// KAI_TICKS_PER_MINUTE ticks (RYZOM_HOURS_IN_TICKS = 1800 per hour, so
	// 30 per minute) and one Ryzom day is KAI_DAY_IN_TICKS = 43200 ticks.
	// The caller builds nowRyzomTick from the Ryzom clock:
	//   day * KAI_DAY_IN_TICKS + ticksSinceMidnight
	// so the heap compare is a plain integer test and does not depend on the
	// game cycle origin.

	const uint32 KAI_TICKS_PER_MINUTE = 30;
	const uint32 KAI_DAY_IN_TICKS = KAI_MINUTES_PER_DAY * KAI_TICKS_PER_MINUTE;
	/// User event id fired on a KAI-owned group when its slot boundary comes
	/// (CGroupNpc::setEvent, 0..9; 9 is kept free for KAI schedule slots).
	const uint8 KAI_USER_EVENT_SLOT = 9;

	/// Roll streams reserved for the day decisions (the per-slot optional
	/// row rolls count up from 1 and never reach these).
	const uint16 KAI_HASH_STREAM_ANTI_REPEAT = 0xFFFF;
	const uint16 KAI_HASH_STREAM_JITTER = 0xFFFE;
	/// Shared guard relief jitter stream (NPC-120): hash key is the post id
	/// instead of the NPC alias, so both guards of one post share a shift.
	const uint16 KAI_HASH_STREAM_RELIEF = 0xFFFB;
	/// Script randomness stream (NPC-94): the `kaiChance`, `kaiRandom` and
	/// `kaiRoll` natives of nf_kai.cpp roll on it with the script salt as slot
	/// index, so a script decision never collides with a table decision.
	const uint16 KAI_HASH_STREAM_SCRIPT = 0xFFF9;

	/// Day minute of a slot boundary with 1440 rolled to 0 (next midnight).
	inline uint16 normalizeDayMinute(uint16 minute)
	{
		return minute >= KAI_MINUTES_PER_DAY ? (uint16)(minute - KAI_MINUTES_PER_DAY) : minute;
	}

	/// Absolute Ryzom tick of the first slot boundary strictly after
	/// nowRyzomTick. False if the table has no boundary. boundaryMinute holds
	/// the minute of day (0..1439) of that boundary.
	bool nextBoundaryTick(const SKaiSchedule &schedule, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute);

	/// nextBoundaryTick with per-NPC jitter (NPC-46/NPC-224): the wake set of
	/// a day is the set of shifted shared boundaries of that day (24:00
	/// rolled to 0), computed from (alias, Ryzom day of nowRyzomTick,
	/// boundary minute).
	bool nextJitteredBoundaryTick(const SKaiSchedule &schedule, uint32 alias, uint16 jitterMinutes, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute);

	/// nextJitteredBoundaryTick with a caller-chosen jitter hash key and
	/// stream (NPC-120): guards of one post pass the post id and
	/// KAI_HASH_STREAM_RELIEF so both use the same shifted boundaries.
	bool nextSharedJitteredBoundaryTick(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint16 jitterMinutes, uint64 nowRyzomTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute);

	// ------------------------------------------------------------------
	// Batch staggering (NPC-52)
	// ------------------------------------------------------------------
	//
	// All NPCs of one table have the same boundaries, so their transitions
	// would all fall on one tick. Batch work is shifted by
	// `(alias + cycle) & staggerMask` ticks, the idiom the AIS already uses
	// to slice its per-cycle work over the aliases it owns. `cycle` is the
	// caller's cycle term: the Ryzom tick of the boundary in the runner
	// (stable per alias and boundary, so re-arming gives the same wake-up)
	// or the service game cycle in a batch loop.

	/// Upper bound for a stagger span in ticks. One KAI tick is 1/30 of a
	/// Ryzom minute, so 256 phases spread one boundary over 8.5 Ryzom minutes.
	const uint16 KAI_MAX_BATCH_STAGGER = 256;

	/// Largest stagger mask (2^k - 1) whose phase count does not exceed
	/// requestedTicks; 0 for requestedTicks 0 (staggering off).
	uint16 kaiBatchStaggerMask(uint16 requestedTicks);

	/// Stagger shift in ticks of one batch item: (alias + cycle) &
	/// staggerMask, 0 when staggerMask is 0.
	uint32 kaiBatchShift(uint32 alias, uint32 cycle, uint16 staggerMask);

	// ------------------------------------------------------------------
	// Scheduling districts and backstage (NPC-69)
	// ------------------------------------------------------------------
	//
	// A scheduling district groups the aliases of one area (the hotzone id a
	// future EGS wiring supplies). With no player in the district the NPCs
	// go backstage: the runner keeps advancing their wake heaps, but a due
	// boundary fires no callback and only moves the cheap per-slot occupancy
	// counts of the district; no behaviour object is touched. With a player
	// present the district is foreground again: every member gets one
	// wake-up at now, so the normal callback path derives its state from the
	// clock. District 0 means "no district" and is always foreground.
	//
	// NPC-99 offscreen row option `off=walk|stay|patrol|none` (default walk):
	// while a district is backstage the selected row of the slot decides
	// what happens to an NPC at its boundary.
	//   - stay   counts the NPC at the row waypoint at once, no walk.
	//   - none   leaves the NPC unplaced (no occupancy count).
	//   - patrol keeps the NPC's patrol loop running and leaves its place
	//            to that loop (no routine occupancy count).
	//   - walk   moves the NPC to the row waypoint at the tick returned by
	//            kaiOffscreenWalkArrivalTick (route estimate from
	//            IKaiOffscreenRoute, bounded to KAI_OFF_WALK_MAX_TICKS and
	//            the slot end) instead of simulating the walk; no estimate
	//            counts at the boundary.

	/// SKaiRegistration::CurrentSlot sentinel: the NPC is currently not
	/// counted in any slot of its backstage district.
	const sint32 KAI_NO_SLOT = -1;

	/// Bounds of an offscreen walk estimate (NPC-99): no route estimate (0)
	/// counts at the boundary, any estimate is capped to the maximum and to
	/// the remaining slot time.
	const uint32 KAI_OFF_WALK_DEFAULT_TICKS = 0;
	const uint32 KAI_OFF_WALK_MAX_TICKS = 1800; // 3 min at 0.1 s per tick

	/// Deterministic, bounded arrival tick of an offscreen walk (NPC-99):
	/// boundaryTick plus the route estimate, capped to KAI_OFF_WALK_MAX_TICKS
	/// and to the last tick inside the slot ending at slotToMinute. Returns
	/// boundaryTick when no walk is needed (estimate 0 or empty slot).
	uint64 kaiOffscreenWalkArrivalTick(uint64 boundaryTick, uint32 routeTicks, uint16 slotToMinute);

	/// Route estimate for offscreen `off=walk` rows (NPC-99): ticks to walk
	/// from one schedule waypoint to another, 0 = no estimate. The pure
	/// schedule layer has no world geometry; the integrator supplies route
	/// lengths (kais_roads / pathfinder).
	class IKaiOffscreenRoute
	{
	public:
		virtual ~IKaiOffscreenRoute() {}
		virtual uint32 travelTicks(const SKaiSchedule &schedule, uint16 fromWaypoint, uint16 toWaypoint) const = 0;
	};

	/// Per-district backstage bookkeeping of the runner.
	class CKaiBackstage
	{
	public:
		/// Districts are foreground (default) until marked backstage.
		bool isBackstage(uint32 districtId) const;
		void setBackstage(uint32 districtId, bool backstage);

		/// NPC counts per slot index inside one backstage district.
		void incOccupancy(uint32 districtId, size_t slotIndex);
		void decOccupancy(uint32 districtId, size_t slotIndex);
		size_t occupancy(uint32 districtId, size_t slotIndex) const;
		/// Members currently counted in some slot of the district.
		size_t totalOccupancy(uint32 districtId) const;
		void clearOccupancy(uint32 districtId);

	private:
		struct SDistrict
		{
			bool Backstage;
			std::map<uint32, uint32> Occupancy; // slot index -> NPC count
		};
		std::map<uint32, SDistrict> _Districts;
	};

	/// One instance's routine wake-up list: a min-heap of the next boundary per
	/// registered NPC. update() only compares the heap top with the clock, so
	/// there is no per-NPC clock test in the tick and nothing happens between
	/// boundaries. Each due boundary fires the callback once with the alias,
	/// the minute of day of its boundary and the boundary tick itself, then
	/// re-arms that alias. With a stagger (NPC-52) an entry fires up to
	/// staggerMask ticks after its boundary, which spreads the transitions of
	/// NPCs sharing a boundary over that window; the callback minute stays the
	/// boundary minute. NPC-112: the boundary tick is passed too, because a
	/// staggered wake can land on the next day - decisions derived from the
	/// day (day type, variant hash, break plan) must use the boundary tick,
	/// not the tick the callback runs on. A clock jump (NPC-52 re-seat) passes
	/// the current tick as the boundary tick.
	class CKaiScheduleRunner
	{
	public:
		typedef void (*TTransitionCallback)(void *context, uint32 alias, uint16 minuteOfDay, uint64 boundaryTick);

		CKaiScheduleRunner();
		~CKaiScheduleRunner();

		/// Register or replace an NPC with a compiled schedule. The first
		/// wake-up is the next boundary strictly after nowRyzomTick. The
		/// schedule must stay alive while the alias is registered.
		/// jitterMinutes > 0 arms at the NPC's jittered boundaries (NPC-46/NPC-224).
		/// staggerTicks > 0 spreads the transitions of many NPCs over up to
		/// staggerTicks ticks (NPC-52): an NPC fires that far after its
		/// boundary, the callback still reports the boundary minute.
		/// districtId (NPC-69) groups the alias into a scheduling district
		/// (hotzone id, 0 = none); registering into a backstage district
		/// seeds its slot occupancy instead of a live wake-up.
		/// jitterKey/jitterStream (NPC-120) select the hash inputs of the
		/// jitter; jitterKey 0 uses the alias, stream defaults to
		/// KAI_HASH_STREAM_JITTER. Guards of one post pass the post id and
		/// KAI_HASH_STREAM_RELIEF so both share the same shifted boundaries.
		void registerNpc(uint32 alias, const SKaiSchedule *schedule, uint64 nowRyzomTick, uint16 jitterMinutes = 0, uint16 staggerTicks = 0, uint32 districtId = 0, uint32 jitterKey = 0, uint16 jitterStream = KAI_HASH_STREAM_JITTER);
		/// Remove an NPC; its heap entries are invalidated lazily.
		void unregisterNpc(uint32 alias);
		bool isRegistered(uint32 alias) const;
		/// Next wake tick of an alias, 0 if not registered.
		uint64 nextWakeTick(uint32 alias) const;

		/// Recompute all wake-ups against nowRyzomTick (clock jump or sync).
		void resync(uint64 nowRyzomTick);

		/// Move a scheduling district between backstage and foreground
		/// (NPC-69). playersPresent false: its NPCs stop firing callbacks,
		/// boundaries only advance the district's slot occupancy counts.
		/// playersPresent true: the counts are dropped and every member gets
		/// one wake-up at nowRyzomTick, so the normal transition path
		/// re-derives its state from the clock. districtId 0 is a no-op.
		/// Returns true when the state changed.
		bool setDistrictPresence(uint32 districtId, bool playersPresent, uint64 nowRyzomTick);

		bool isDistrictBackstage(uint32 districtId) const { return _Backstage.isBackstage(districtId); }
		/// Backstage slot occupancy of a district (NPC-69 bench and the
		/// future hotzone wiring); 0 for a foreground district.
		size_t districtOccupancy(uint32 districtId, size_t slotIndex) const { return _Backstage.occupancy(districtId, slotIndex); }
		size_t districtTotalOccupancy(uint32 districtId) const { return _Backstage.totalOccupancy(districtId); }
		/// Scheduling district a registered NPC belongs to (NPC-93 read-only
		/// helper for the KAI natives); 0 when unregistered or district-less.
		uint32 districtOf(uint32 alias) const
		{
			std::unordered_map<uint32, SKaiRegistration>::const_iterator it = _Registrations.find(alias);
			return it == _Registrations.end() ? 0u : it->second.DistrictId;
		}

		/// Route estimate for offscreen `off=walk` rows (NPC-99); NULL
		/// means no estimate and counts walk rows at the boundary.
		void setOffscreenRoute(const IKaiOffscreenRoute *route) { _OffscreenRoute = route; }
		/// Offscreen mode of the current backstage slot row of an alias
		/// (KAI_OFF_WALK when not registered or foreground).
		uint8 offscreenMode(uint32 alias) const;
		/// Pending arrival tick of an offscreen walk, 0 when none.
		uint64 pendingOffscreenArrival(uint32 alias) const;

		/// Advance to nowRyzomTick. Fires the callback for every boundary due
		/// (wake tick <= nowRyzomTick, in tick order) and re-arms. Returns true
		/// if at least one transition fired.
		bool update(uint64 nowRyzomTick, TTransitionCallback callback, void *context);

		size_t registeredCount() const { return _Registrations.size(); }
		size_t pendingCount() const { return _Heap.size(); }

	private:
		struct SKaiWakeEntry
		{
			uint64 WakeTick;     // staggered tick the entry fires on
			uint64 BoundaryTick; // raw slot boundary it woke for (NPC-52)
			uint32 Alias;
			uint32 Generation;
			uint32 OffGeneration; // NPC-99 arrival entry generation, 0 = boundary
			bool OffArrival;      // true: offscreen walk arrival, not a boundary
		};
		struct SWakeLater
		{
			bool operator()(const SKaiWakeEntry &a, const SKaiWakeEntry &b) const;
		};
		struct SKaiRegistration
		{
			const SKaiSchedule *Schedule;
			uint64 WakeTick;
			uint32 Generation;
			uint16 Jitter;
			uint32 JitterKey;    // NPC-120 hash key (0 = alias)
			uint16 JitterStream; // NPC-120 hash stream
			uint16 StaggerMask; // NPC-52 stagger mask, 0 = off
			// Jittered wake set of BoundaryDay (NPC-47): cached per
			// registration, so arming and re-arming inside one Ryzom day do
			// not rebuild it. Rebuilt when the day changes or the NPC is
			// re-registered.
			std::vector<uint16> Boundaries;
			uint32 BoundaryDay;
			bool BoundariesValid;
			// NPC-69 scheduling district (0 = none, always foreground) and
			// the slot this NPC is counted in while the district is
			// backstage (KAI_NO_SLOT when unplaced).
			uint32 DistrictId;
			sint32 CurrentSlot;
			// NPC-99 offscreen row state: mode of the current row, last
			// placed waypoint, pending walk target and its generation.
			uint16 CurrentWaypoint;
			uint8 CurrentOffMode;
			sint32 OffTargetSlot;
			uint16 OffTargetWaypoint;
			uint64 OffArrivalTick;
			uint32 OffGeneration;
		};
		std::unordered_map<uint32, SKaiRegistration> _Registrations;
		std::vector<SKaiWakeEntry> _Heap;
		uint32 _NextGeneration;
		CKaiBackstage _Backstage;
		const IKaiOffscreenRoute *_OffscreenRoute;

		void arm(uint32 alias, SKaiRegistration &reg, uint64 fromTick);
		// Next wake of one registration, using its cached wake set.
		bool nextWakeFor(uint32 alias, SKaiRegistration &reg, uint64 fromTick, uint64 &wakeRyzomTick, uint16 &boundaryMinute);
		// Queue one boundary for firing, shifted by the NPC-52 stagger.
		void pushWake(uint32 alias, SKaiRegistration &reg, uint64 boundaryTick);
		// NPC-69: count one registration in the slot valid at a tick of its
		// backstage district (dropBackstage removes it from the old slot).
		// NPC-99: the slot row's off mode decides the placement.
		void seedBackstage(uint32 alias, SKaiRegistration &reg, uint64 atTick);
		void dropBackstage(SKaiRegistration &reg);
		void pushOffArrival(uint64 arrivalTick, uint32 alias, SKaiRegistration &reg);
	};

	// ------------------------------------------------------------------
	// Routine slot resolution and interruption (NPC-43, NPC-44)
	// ------------------------------------------------------------------
	//
	// The routine is the low-priority default of an NPC: combat or dialogue
	// takes over (interrupt), the routine stops, leaves its slot and releases
	// its freepoint spot. On resume the controller derives the slot valid at
	// the resume time from the clock (never the slot left behind), enters it
	// and claims its spot again.

	/// First schedule row valid at minuteOfDay for dayType (KAI_DAY_WORKDAY
	/// or KAI_DAY_FESTIVAL); false in a gap. Row order decides between
	/// variants until NPC-45 picks by day hash.
	bool findSlotRow(const SKaiSchedule &schedule, uint16 minuteOfDay, uint8 dayType, size_t &rowIndex);

	/// Clock decomposition of an absolute Ryzom tick (see KAI_DAY_IN_TICKS):
	/// the day number and the minute of day (0..1439). No routine state is
	/// stored: the slot is always derived from the clock, so a spawn or a
	/// restart at any time lands in the slot valid at that time.
	uint32 ryzomDayOfTick(uint64 ryzomTick);
	uint16 ryzomMinuteOfTick(uint64 ryzomTick);

	// ------------------------------------------------------------------
	// Day variation (NPC-45)
	// ------------------------------------------------------------------
	//
	// Every day decision is one 32-bit mix of (alias, Ryzom day, slot index,
	// stream); nothing is stored. The same day after a restart or respawn
	// gives the same decision, the next day gives another one.
	//
	// stream 0 picks the variant of a slot by weight, streams 1.. are the
	// per-variant rolls of the optional (`p < 1`) rows of that slot, in row
	// order. Roll streams do not depend on the day type, so a variant keeps
	// its roll on a workday and on a festival day.

	/// Jog decision stream (NPC-250): free-time slot rows roll for a jog day
	/// separately from variant picks and optional-row rolls.
	const uint16 KAI_HASH_STREAM_JOG = 0xFFF8;

	/// Waypoint arrival-ring stream (NPC-237): the direction from a waypoint
	/// with a min arrival radius to its ring spot. Keyed by (alias, ryzom
	/// day, waypoint position), so one group re-enters its ring spot and
	/// different groups at one waypoint pick different spots.
	const uint16 KAI_HASH_STREAM_WAYPOINT_RING = 0xFFF7;

	/// The 32-bit mix (splitmix finaliser) behind every day decision.
	uint32 kaiDayHash(uint32 alias, uint32 ryzomDay, uint16 slotIndex, uint16 stream);

	/// NPC-250: deterministic jog decision of one free-time slot row. The roll
	/// of (alias, ryzomDay, rowIndex, KAI_HASH_STREAM_JOG) must stay below
	/// probability; probability <= 0 never jogs and >= 1 always jogs. Nothing
	/// is stored, so the same NPC/day/slot gives the same answer after a
	/// restart or respawn and a new answer on the next day.
	inline bool kaiJogRoll(uint32 alias, uint32 ryzomDay, uint16 rowIndex, float probability)
	{
		if (!(probability > 0.0f))
			return false;
		if (probability >= 1.0f)
			return true;
		const uint32 bound = (uint32)(probability * 4294967296.0);
		return kaiDayHash(alias, ryzomDay, rowIndex, KAI_HASH_STREAM_JOG) < bound;
	}

	/// Index of the (from, to) slot inside the table, counted by first
	/// appearance of the pair (0-based). False if the table has no such slot.
	bool slotIndexOfPair(const SKaiSchedule &schedule, uint16 from, uint16 to, size_t &slotIndex);

	/// Index of the slot (compiled-slots array index, matching
	/// slotIndexOfPair) whose jittered window (NPC-46/NPC-224) contains this
	/// tick: the window of slot s is [shift(From), shift(To)) using the
	/// shared shifted boundaries of the day. False when no slot covers the
	/// tick (an intentional table gap). Used by the backstage occupancy
	/// bookkeeping (NPC-69), which needs the current slot at a tick without
	/// walking the wake heap.
	bool kaiSlotIndexAtTick(const SKaiSchedule &schedule, uint32 alias,
		uint16 jitterMinutes, uint64 ryzomTick, size_t &slotIndex);
	/// kaiSlotIndexAtTick with an explicit jitter hash key and stream
	/// (NPC-120), matching nextSharedJitteredBoundaryTick.
	bool kaiSlotIndexAtTickShared(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream,
		uint16 jitterMinutes, uint64 ryzomTick, size_t &slotIndex);

	/// Variant of the slot (from, to) this NPC takes on this Ryzom day:
	/// rows of the slot matching dayType, weighted by SKaiSlotRow::Weight; an
	/// optional row (`p < 1`) only takes part when its own per-day roll
	/// `roll < p` passes. Deterministic for (alias, ryzomDay, slot): same pick
	/// after a restart, another pick on another day. False when no row of the
	/// slot applies on this day type.
	bool pickSlotVariant(const SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to, uint8 dayType, size_t &rowIndex, uint32 *hashOut = NULL);

	/// Ryzom week length and the weekday that counts as the festival day for
	/// the schedule day types (WEEKDAY::Holeth, the last day of the week).
	const uint32 KAI_RYZOM_WEEK_IN_DAYS = 6;
	const uint32 KAI_DEFAULT_FESTIVAL_WEEKDAY = 5;

	/// Day type of a Ryzom day from the date itself: KAI_DAY_FESTIVAL on
	/// `festivalWeekday` of the Ryzom week (0..KAI_RYZOM_WEEK_IN_DAYS-1),
	/// KAI_DAY_WORKDAY on all other days.
	uint8 kaiDayTypeFromRyzomDay(uint32 ryzomDay, uint32 festivalWeekday = KAI_DEFAULT_FESTIVAL_WEEKDAY);

	// ------------------------------------------------------------------
	// Anti-repeat and jitter (NPC-46)
	// ------------------------------------------------------------------
	//
	// Anti-repeat: yesterday's plain pick is recomputed with the same hash
	// for ryzomDay - 1 (no stored state). When the anti roll on stream
	// KAI_HASH_STREAM_ANTI_REPEAT falls below the configured percentage, the
	// candidate equal to yesterday's pick is dropped from today's slot (only
	// when other candidates remain). This cuts same-variant repeats without
	// storing yesterday's pick.
	//
	// Jitter (NPC-224): the boundaries of one NPC's day are shifted as shared
	// edges, not each slot independently. Every unique table boundary minute
	// b (slot starts and ends) gets a deterministic offset in
	// [-jitterMinutes, +jitterMinutes] from (alias, Ryzom day, b); 00:00 and
	// 24:00 stay anchored when the table carries them. Shifted boundaries are
	// clamped to stay strictly increasing (at least one minute per slot), so
	// adjacent slots keep sharing their edge and a gapless table stays
	// gapless; intentional table gaps only shift. The window of a slot is
	// [shift(From), shift(To)). Overlapping windows (disjoint day types)
	// resolve in table order, first match wins. The runner arms wakes at the
	// jittered boundaries of the NPC so the switch fires at the NPC's own
	// boundary minute, not at the raw table boundary. Both features are off
	// by default (percent 0, jitter 0).

	/// Upper bound for the slot jitter (12 h); setSlotJitter clamps to it.
	const uint16 KAI_MAX_SLOT_JITTER = 720;

	/// Deterministic boundary jitter with an explicit hash key and stream
	/// (NPC-46/NPC-120/NPC-224): key is the NPC alias or the post id for
	/// shared relief jitter. 0 for jitterMinutes 0 and for the anchored
	/// midnight boundaries 00:00 / 24:00.
	sint16 kaiBoundaryJitterFor(uint32 hashKey, uint32 ryzomDay, uint16 boundaryMinute, uint16 jitterMinutes, uint16 stream);

	/// Deterministic boundary jitter in [-jitterMinutes, +jitterMinutes] from
	/// stream KAI_HASH_STREAM_JITTER; 0 when jitterMinutes is 0 or the
	/// boundary is anchored at midnight.
	sint16 kaiBoundaryJitter(uint32 alias, uint32 ryzomDay, uint16 boundaryMinute, uint16 jitterMinutes);

	/// Jittered window [winFrom, winTo) of the (from, to) slot for one NPC
	/// or shared relief post on this Ryzom day (see the jitter note). False
	/// only if the table has no such slot; the window is never empty.
	bool jitteredSlotWindow(const SKaiSchedule &schedule, uint32 jitterKey, uint16 jitterStream, uint32 ryzomDay, uint16 from, uint16 to, uint16 jitterMinutes, uint16 &winFrom, uint16 &winTo);

	/// pickSlotVariant with anti-repeat (see the anti-repeat note): when the
	/// anti roll passes and yesterday's plain pick (same inputs, ryzomDay - 1)
	/// is one of today's candidates, that candidate is dropped unless it is
	/// the only one. antiRepeatPercent is 0..100 (0 = off). Deterministic
	/// like pickSlotVariant; the weighted pick hash (stream 0) is unchanged.
	bool pickSlotVariantAntiRepeat(const SKaiSchedule &schedule, uint32 alias, uint32 ryzomDay, uint16 from, uint16 to, uint8 dayType, uint8 antiRepeatPercent, size_t &rowIndex, uint32 *hashOut = NULL);

	/// The routine slot an NPC is in right now. `Row` points into the
	/// SKaiSchedule it was resolved from and stays valid while the table lives.
	/// A fallback slot (NPC-103) is the `off=stay` fallback at the current
	/// position: Active is true, Fallback is true, Row is NULL and RowIndex is
	/// (size_t)-1; it holds no new spot and keeps a spot held before.
	struct SKaiRoutineSlot
	{
		bool Active;
		bool Fallback;
		size_t RowIndex;
		uint16 From;
		uint16 To;
		const SKaiSlotRow *Row;

		SKaiRoutineSlot();
	};

	/// Geometry check of the plausibility gate (NPC-103). The controller checks
	/// role, waypoint existence and freepoint spot availability itself; the
	/// integrator supplies route reachability (waypoint can be reached inside
	/// the slot window [fromMinute, toMinute)). Called only for rows with a
	/// waypoint after its id was validated.
	class IKaiSlotPlausibility
	{
	public:
		virtual ~IKaiSlotPlausibility() {}
		virtual bool waypointReachable(const SKaiSchedule &schedule, uint32 alias,
			const SKaiSlotRow &row, uint16 fromMinute, uint16 toMinute, uint64 nowTick) const = 0;
	};

	/// Per-NPC routine controller (low priority, interruption, resume).
	/// Spot id in the freepoint table is the row's waypoint intern id
	/// (SKaiSlotRow::Waypoint, non-zero); rows with waypoint `-` hold no spot.
	class CKaiRoutineController
	{
	public:
		enum EEvent
		{
			KAI_ROUTINE_NONE = 0,
			KAI_ROUTINE_ENTER_SLOT,   // entered the first slot
			KAI_ROUTINE_LEAVE_SLOT,   // left the slot into a gap
			KAI_ROUTINE_SWITCH_SLOT,  // moved from one slot directly to another
			KAI_ROUTINE_INTERRUPTED,  // combat/dialogue took over, slot left, spot released
			KAI_ROUTINE_RESUMED,      // routine resumed in the slot valid at resume time
			KAI_ROUTINE_STOPPED       // routine stopped (despawn)
		};

		CKaiRoutineController();

		/// Attach or replace the schedule (NULL detaches). Releases any held
		/// spot and clears the active slot and interrupt flag.
		void setSchedule(const SKaiSchedule *schedule, uint32 alias);
		/// The freepoint table and map cell this routine claims spots in
		/// (NULL = no spot tracking).
		void setFreepoints(KAI_FREEPOINT::CKaiFreepoints *freepoints, uint32 cellId);
		/// The Ryzom day used for the day variation picks (NPC-45). All
		/// entry points that take a tick (deriveAt, onBoundary, deriveFromTick,
		/// resume) set it from that tick; setRyzomDay overrides it (tests,
		/// deterministic manual drives).
		void setRyzomDay(uint32 ryzomDay) { _RyzomDay = ryzomDay; }
		uint32 ryzomDay() const { return _RyzomDay; }
		/// Day variation knobs (NPC-46/NPC-224). slotJitter shifts this NPC's
		/// day boundaries as shared edges by +/- deterministic per-day
		/// offsets (clamped to KAI_MAX_SLOT_JITTER); antiRepeatPercent
		/// (0..100) drops yesterday's pick from today's candidates. Defaults
		/// 0 keep the exact NPC-44/45 behavior.
		void setSlotJitter(uint16 jitterMinutes);
		/// Shared relief jitter (NPC-120/NPC-224): day boundaries shift by the
		/// post-keyed KAI_HASH_STREAM_RELIEF offsets, so both guards of one
		/// post derive the same jittered windows. setSlotJitter resets to the
		/// per-alias stream.
		void setSharedReliefJitter(uint32 postId, uint16 jitterMinutes);
		void setAntiRepeatPercent(uint8 antiRepeatPercent);
		uint16 slotJitter() const { return _SlotJitter; }
		uint8 antiRepeatPercent() const { return _AntiRepeatPercent; }
		/// Role rules of the plausibility gate (NPC-103): an anchored role
		/// (giver/trainer) without allowFree only accepts work rows; default
		/// npc accepts every activity. KAI_ROLES::EKaiRole stored as uint8.
		void setRole(KAI_ROLES::EKaiRole role, bool allowFree = false);
		KAI_ROLES::EKaiRole role() const { return (KAI_ROLES::EKaiRole)_Role; }
		bool allowFree() const { return _AllowFree; }
		/// Route reachability of the waypoint inside the slot time (NPC-103);
		/// NULL checks waypoint existence only.
		void setPlausibility(const IKaiSlotPlausibility *plausibility) { _Plausibility = plausibility; }
		const IKaiSlotPlausibility *plausibility() const { return _Plausibility; }

		/// Spawn, restart or clock resync: derive the slot valid at
		/// minuteOfDay for dayType from the clock (no stored routine state),
		/// enter it and claim its spot. Ignored while interrupted.
		EEvent deriveAt(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);
		/// Slot boundary from the runner: same as deriveAt for the new time.
		EEvent onBoundary(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);
		/// Spawn/restart from the absolute Ryzom clock tick (NPC-44): the
		/// minute of day is computed from nowRyzomTick and the routine jumps
		/// straight into the slot valid there. Only consequences of the
		/// routine (inventory, money, ...) are persisted with dataSetVar /
		/// dataSave; no slot index, activity or interrupt flag is stored.
		EEvent deriveFromTick(uint64 nowRyzomTick, uint8 dayType, uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

		/// Higher-priority activity (combat, dialogue) at nowTick: leave the
		/// slot and release the spot (its retention grace starts at nowTick).
		/// Routine stays interrupted until resume().
		EEvent interrupt(uint64 nowTick);
		/// Back to routine: jump to the slot valid at the resume time and
		/// claim its spot again.
		EEvent resume(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);
		/// Despawn / leave the routine at nowTick: release the spot (its
		/// retention grace starts at nowTick), clear slot and flag.
		EEvent stop(uint64 nowTick);

		/// Extend the lease of the held spot to nowTick + leaseTicks. False
		/// if no spot is held or the lease already ran out.
		bool renewLease(uint64 nowTick, uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS);

		bool isInterrupted() const { return _Interrupted; }
		bool hasSlot() const { return _Active.Active; }
		const SKaiRoutineSlot &slot() const { return _Active; }
		uint32 alias() const { return _Alias; }
		const SKaiSchedule *schedule() const { return _Schedule; }
		uint32 heldSpot() const { return _HeldSpot; }

	private:
		const SKaiSchedule *_Schedule;
		uint32 _Alias;
		KAI_FREEPOINT::CKaiFreepoints *_Freepoints;
		uint32 _CellId;
		uint32 _HeldSpot;
		uint64 _LastTick;
		uint32 _RyzomDay;
		uint16 _SlotJitter;
		uint32 _JitterKey;    // 0 = use _Alias
		uint16 _JitterStream;
		uint8 _AntiRepeatPercent;
		uint8 _Role;
		bool _AllowFree;
		bool _Interrupted;
		SKaiRoutineSlot _Active;
		const IKaiSlotPlausibility *_Plausibility;

		void releaseSpot();
		// Schedule row for the minute, with the day variation of NPC-45
		// applied (variant pick by (alias, Ryzom day, slot)). False when the
		// minute is a gap or the day's rolls left this NPC out of the slot.
		bool resolveSlotRow(uint16 minuteOfDay, uint8 dayType, size_t &rowIndex) const;
		// NPC-103 plausibility gate: role allows the activity, waypoint exists
		// and is reachable in the slot time, freepoint spot is free or claimable.
		bool roleAllows(const SKaiSlotRow &row) const;
		bool rowPlausible(size_t rowIndex, uint16 slotFrom, uint16 slotTo, uint64 nowTick) const;
		// Try the picked row, then the next applicable variant rows of its slot
		// in table order (wrapping). False when no row is plausible.
		bool selectPlausibleRow(size_t pickedRow, uint16 slotFrom, uint16 slotTo, uint8 dayType, uint64 nowTick, size_t &rowIndex) const;
		EEvent enterFallback(uint16 slotFrom, uint16 slotTo, uint64 nowTick, uint32 leaseTicks, bool resumed);
		EEvent enterSlotAt(uint16 minuteOfDay, uint8 dayType, uint64 nowTick, uint32 leaseTicks, bool resumed);
	};

} // namespace KAI_SCHEDULE

#endif // KAI_SCHEDULE_H
