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

#ifndef KAI_BAND_H
#define KAI_BAND_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

#include <map>
#include <string>
#include <vector>

#include "kai_patrol.h"
#include "kai_schedule.h"

/*
 * KAI travelling bands (NPC-104)
 * ==============================
 *
 * A band is a group that walks a route between two towns: it travels from stop
 * to stop, says one line in the region channel at each stop, eats at a fire at
 * noon and sleeps at night, and its state is derived from the clock so a
 * restart lands in the slot the clock holds instead of starting the route from
 * scratch. Model: Erenshor's busy world, Kenshi patrol, KCD2 far travel.
 *
 * Nothing here is a new behaviour engine. The route is the NPC-60 patrol runner
 * (walk, dwell, freepoint marker, retention grace, claim retry, min-heap wake
 * list), the meal and sleep slots are ordinary rows of the NPC-40 routine table,
 * and the line at a stop is a phrase id the integrator sends through the
 * existing chat channel (NPC-53 ambient path). The module holds no positions,
 * sends no messages and runs no timers; callbacks tell the integrator what to do.
 *
 * Band file format (one file per band; blank lines and '#' comments ignored;
 * the whole file is rejected on any error, `file:line:`):
 *
 *   band ; name
 *   stop ; cell ; spot ; dwellTicks ; phraseId
 *   slot ; from ; to ; activity ; waypoint ; zone
 *
 *   name         band name ([A-Za-z0-9_.:-], max 32 chars)
 *   cell spot   freepoint marker of the stop (NPC-42), 0 = pause without lease
 *   dwellTicks pause at the stop in ticks, default and bounds of NPC-60
 *   phraseId   phrase for the stop line ([A-Za-z0-9_.:-], max 64 chars),
 *              `-` or empty = no line at this stop
 *   from to activity waypoint zone
 *              exactly the routine-table fields of NPC-40; `-` = none. Only
 *              `eat` and `sleep` rows park the band; other activities leave
 *              it on the road.
 *
 * Stop lines are handed to `KAI_PATROL::parsePlan` and slot lines to
 * `KAI_SCHEDULE::parseTable` in a composed text with the same line count as the
 * band file, so a parser error reports the line of the band file.
 *
 * Example (a caravan between two towns):
 *
 *   # band_caravan.txt
 *   band ; caravan
 *   stop ; 100 ; 1 ; 300 ; NPC_BAND_CARAVAN_DEPART
 *   stop ; 101 ; 1 ; 600 ; NPC_BAND_CARAVAN_HALT
 *   stop ; 102 ; 1 ; 300 ; NPC_BAND_CARAVAN_ARRIVE
 *   slot ; 12:00 ; 13:00 ; eat ; campfire ; -
 *   slot ; 21:00 ; 24:00 ; sleep ; camp ; -
 *   slot ; 00:00 ; 06:00 ; sleep ; camp ; -
 *
 * A routine window never crosses midnight (NPC-40 rule), so night sleep is two
 * rows. A band stays parked across rows that share activity and waypoint.
 *
 * Runtime:
 *   - `registerNpc` derives the state from the clock: an eat or sleep slot
 *     valid at `nowTick` parks the NPC at its waypoint (callback SLOT),
 *     otherwise the NPC joins the route at a stop derived from the day hash,
 *     so a restart does not put every member back at the first stop.
 *   - `update` resolves the slot of the current minute once per band per tick
 *     (cheap compiled lookup, NPC-47): an eat/sleep slot that starts interrupts
 *     the patrol (marker released into retention grace, NPC-66) and parks, a
 *     slot that ends resumes the leg the NPC was on (NPC-60, no rewalk).
 *   - an arrival at a marked or unmarked stop fires LINE with the stop phrase,
 *     once per arrival; the phrase of the previous stop is never repeated, so a
 *     member does not say the same line twice in a row (NPC-53 last-line memory).
 *   - `interrupt` / fight events pass through to the patrol runner; a parked
 *     NPC stays parked until its slot ends.
 *
 * cfg key `KaiBandFiles`: list of band file paths separated by ';' or ','
 * (default empty = bands off). A bad file rejects the whole list.
 */

namespace KAI_BAND
{

	const size_t KAI_BAND_MAX_NAME = 32;
	const size_t KAI_BAND_MAX_PHRASE = 64;
	const size_t KAI_BAND_MAX_FILES = 32;

	/// `SNpc::SlotRow` when the NPC is not parked in a slot.
	const uint32 KAI_BAND_NO_SLOT = 0xFFFFFFFF;

	/// Hash stream of the start stop of a band member (NPC-45 day hash,
	/// slot index 0): a restart does not put every member back at stop 0.
	const uint16 KAI_BAND_STREAM_START_STOP = 1;

	/// Phase reported to the integrator.
	enum EKaiBandPhase : uint8
	{
		KAI_BAND_TRAVEL = 0,  // walking to stop `index` (movement layer: travel)
		KAI_BAND_PAUSE,       // paused at stop `index`
		KAI_BAND_WAIT_SPOT,   // stop marker held by another NPC, retrying
		KAI_BAND_INTERRUPTED, // fight or dialogue: stopped, marker released
		KAI_BAND_SLOT,        // parked at the waypoint of slot row `index` (eat, sleep)
		KAI_BAND_LINE,        // say `phraseId` once at stop `index`
		KAI_BAND_PHASE_COUNT
	};

	/// One loaded band. The patrol plan and the schedule are parsed by the
	/// existing parsers, so their validation and limits apply unchanged.
	struct SKaiBand
	{
		std::string Name;
		KAI_PATROL::SKaiPatrolPlan Plan;      // route stops, plan order
		std::vector<std::string> StopPhrases; // one per stop, empty = no line
		KAI_SCHEDULE::SKaiSchedule Schedule;  // eat and sleep slots

		size_t stopCount() const { return Plan.Points.size(); }
	};

	/// Parse and validate a band text. On failure `error` holds
	/// "<file>:<line>: <message>"; a stop or slot error carries the line of the
	/// band file.
	bool parseBand(const std::string &text, const std::string &file, SKaiBand &out, std::string &error);

	/// Load and validate one band file.
	bool loadBandFile(const std::string &path, SKaiBand &out, std::string &error);

	/// cfg key: band file list, empty = bands off.
	extern NLMISC::CVariable<std::string> KaiBandFiles;

	/// True when bands are configured.
	bool enabled();

	/// Load every file of the cfg list (';' or ',' separated). Any file that
	/// fails rejects the whole list.
	bool loadBandFiles(std::vector<SKaiBand> &out, std::string &error);

	/// Per-instance band manager. Callbacks fire synchronously from
	/// register/arrive/interrupt/update; the callback must not call back in.
	class CKaiBands
	{
	public:
		/// `index` is the band stop index (LINE, TRAVEL, PAUSE, WAIT_SPOT,
		/// INTERRUPTED) or the schedule row index (SLOT); `phraseId` is NULL
		/// except for LINE.
		typedef void (*BandCallback)(void *context, uint32 alias, uint8 phase, uint32 index, const char *phraseId);

		CKaiBands();

		void setCallback(BandCallback callback, void *context) { _Callback = callback; _Context = context; }

		/// Add a band, id 1..; the band must stay alive while members use it.
		uint32 addBand(const SKaiBand *band);
		void clearBands();
		size_t bandCount() const { return _Bands.size(); }
		const SKaiBand &band(uint32 bandId) const;

		/// Attach or replace an NPC to a band. The state is derived from the
		/// clock: an eat or sleep slot valid at `nowTick` parks the NPC
		/// (callback SLOT), otherwise it joins the route at a stop derived from
		/// the day hash (callback TRAVEL). Re-registering drops the previous
		/// route registration first (its marker goes into the retention grace).
		void registerNpc(uint32 alias, uint32 bandId, uint64 nowTick);

		/// Remove an NPC (despawn); a held marker is released into grace.
		void unregisterNpc(uint32 alias, uint64 nowTick = 0, KAI_FREEPOINT::CKaiFreepoints *spots = NULL, uint32 graceTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		bool isRegistered(uint32 alias) const;
		size_t registeredCount() const { return _Npcs.size(); }

		/// Band id of a registered NPC, 0 when it is not registered.
		uint32 bandOf(uint32 alias) const;

		/// Phase and band stop index of an NPC; phase KAI_BAND_PHASE_COUNT
		/// when it is not registered.
		uint8 phaseOf(uint32 alias) const;
		uint32 pointOf(uint32 alias) const;
		/// True while the NPC is parked in an eat or sleep slot.
		bool parked(uint32 alias) const;

		/// Movement layer reports the NPC reached its stop: the patrol runner
		/// claims the marker and pauses, and the stop line fires once.
		void arrive(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots);

		/// Fight or dialogue: the patrol runner releases its marker into grace;
		/// a parked NPC keeps its slot.
		void interrupt(uint32 alias, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots, uint32 graceTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_GRACE_TICKS);

		/// Resume after a fight (patrol runner resumes the leg it was on).
		void resume(uint32 alias, uint64 nowTick);

		/// Tick entry. Resolves the slot minute once per band, parks and
		/// resumes members, then ticks the patrol runner. Returns true when
		/// anything fired.
		bool update(uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots);

		// Counters for the tick stats and the bench.
		uint32 lineCount() const { return _Lines; }
		uint32 slotTakeovers() const { return _Takeovers; }
		uint32 walkResumes() const { return _Resumes; }

	private:
		struct SNpc
		{
			uint32 BandId;
			KAI_PATROL::SKaiPatrolPlan Plan; // band plan rotated to the start stop
			uint32 Offset;                   // band stop of rotated point 0
			uint8 Phase;
			bool Parked;
			uint32 SlotRow;      // schedule row index while parked, KAI_BAND_NO_SLOT otherwise
			uint8 ParkedActivity;   // activity of the parked row
			uint16 ParkedWaypoint;  // waypoint of the parked row
			std::string LastPhrase; // stop line said last (never repeated)
		};

		struct SBandSlot
		{
			bool HasRow;
			size_t RowIndex;
			uint8 Activity;
			uint16 Waypoint;
		};

		std::vector<const SKaiBand *> _Bands; // 1-based ids
		std::map<uint32, SNpc> _Npcs;         // nodes stay alive: the runner points into them
		KAI_PATROL::CKaiPatrolRunner _Patrol;
		BandCallback _Callback;
		void *_Context;
		uint32 _Lines;
		uint32 _Takeovers;
		uint32 _Resumes;
		// Slot of every band for the minute currently resolved; recomputed
		// when the Ryzom minute or day type changes (once per 30 ticks).
		uint16 _CachedMinute;
		uint32 _CachedDay;
		uint8 _CachedDayType;
		std::vector<SBandSlot> _SlotCache; // 1-based band ids

		static void patrolEvent(void *context, uint32 alias, uint32 pointIndex, uint8 phase);
		void fire(uint32 alias, uint8 phase, uint32 index, const char *phraseId);

		SNpc *findNpc(uint32 alias);
		const SNpc *findNpc(uint32 alias) const;
		const SKaiBand *bandOf(uint32 bandId) const;
		// stop index of a rotated patrol point
		uint32 bandStop(const SNpc &npc, uint32 pointIndex) const;
		// start stop of an NPC on a band for one Ryzom day
		static uint32 startStop(uint32 alias, const SKaiBand &band, uint32 ryzomDay);
		// slot of the current minute of a band (eat or sleep parks)
		static SBandSlot slotNow(const SKaiBand &band, uint16 minuteOfDay, uint8 dayType);
		void park(uint32 alias, SNpc &npc, const SBandSlot &slot, uint64 nowTick, KAI_FREEPOINT::CKaiFreepoints *spots);
		void unpark(uint32 alias, SNpc &npc, uint64 nowTick);
		void sayStopLine(uint32 alias, SNpc &npc, uint32 bandStopIndex);
	};

} // namespace KAI_BAND

#endif // KAI_BAND_H
