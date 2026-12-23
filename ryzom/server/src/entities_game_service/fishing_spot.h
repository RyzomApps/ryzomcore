// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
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

#ifndef RY_FISHING_SPOT_H
#define RY_FISHING_SPOT_H

#include "nel/misc/types_nl.h"
#include "nel/misc/vector_2f.h"
#include "nel/misc/sheet_id.h"
#include "game_share/base_types.h"
#include "game_share/fishing.h"

#include <map>
#include <string>
#include <vector>

namespace NLLIGO {
class IPrimitive;
}

/**
 * A fishing spot: a finite stock node inside the water, near the coast, modelled after
 * CHarvestSource. The player stays on land and casts into the water; the server rejects
 * fishing while the player is in water. Spot positions are static data: EGS has no terrain
 * water map, so the data must place each spot inside the water (checked via client/PACS
 * isWaterPosition at authoring time). The spot is published in the mirror as a forageSource
 * entity with its own visual sheet, so the client can target it like a forage source. Stock,
 * respawn and loot stay on the server.
 */
class CFishingSpot
{
public:
	CFishingSpot();

	/// Create the mirror entity for this spot. Returns false if the entity cannot be created.
	bool spawn();

	/// FI-64: remove the mirror entity of this spot (deactivation by the active spot rotation).
	/// The spot keeps its definition and stock state; spawn() can publish it again later.
	void despawn();

	/// FI-64: True while the spot is active, i.e. its mirror entity exists.
	bool active() const { return !_RowId.isNull(); }

	/// Tick update: expire chum buffs; refill stock after the respawn delay only when
	/// 'refillAllowed' (FI-65 season/weather gate - a closed gate freezes the cooldown).
	void update(bool refillAllowed);

	/// Remove one fish from the stock. Returns false when the spot is empty.
	bool consumeStock() { return _StockState.consume(); }

	/// Check the distance from a position (metres) against the spot radius plus the given range.
	bool isInRange(const NLMISC::CVector2f &pos, float extraRange) const
	{
		return FISHING::SStockState::inRange(pos, _Pos, _Radius, extraRange);
	}

	/// FI-57: apply a chum buff to this spot (shared by all players). Delegates the
	/// apply/refresh/replace rules to the pure FISHING::SChumState. Returns false when the
	/// active chum is not weaker than 'power'.
	bool applyChum(uint16 power, NLMISC::TGameCycle durationTicks, NLMISC::TGameCycle now)
	{
		return _Chum.apply(power, durationTicks, now);
	}

	/// FI-57: active chum power on this spot at 'now' (0 when there is none).
	uint16 chumPower(NLMISC::TGameCycle now) const { return _Chum.power(now); }

	TDataSetRow rowId() const { return _RowId; }
	const NLMISC::CVector2f &pos() const { return _Pos; }
	float radius() const { return _Radius; }
	const NLMISC::CSheetId &visualSheet() const { return _VisualSheet; }
	const NLMISC::CSheetId &lootTable() const { return _LootTable; }
	/// FI-59: region of the spot, selects the regional fishing skill branch.
	FISHING::ESpotRegion region() const { return _Region; }
	uint16 stock() const { return _StockState.Stock; }
	uint16 maxStock() const { return _StockState.MaxStock; }
	/// FI-108: true only when the stock can still change (delegates to SStockState::canRefill()).
	bool canRefill() const { return _StockState.canRefill(); }

	/// Fields set by CFishingSpotManager before spawn().
	void setVisualSheet(const NLMISC::CSheetId &sheet) { _VisualSheet = sheet; }
	void setPosition(const NLMISC::CVector2f &pos) { _Pos = pos; }
	void setRadius(float radius) { _Radius = radius; }
	void setStock(uint16 stock, uint16 maxStock)
	{
		_StockState.Stock = stock;
		_StockState.MaxStock = maxStock;
	}
	void setRespawnTicks(NLMISC::TGameCycle ticks) { _StockState.RespawnTicks = ticks; }
	void setLootTable(const NLMISC::CSheetId &table) { _LootTable = table; }
	void setRegion(FISHING::ESpotRegion region) { _Region = region; }

private:
	TDataSetRow _RowId;
	NLMISC::CVector2f _Pos;
	float _Radius;
	NLMISC::CSheetId _VisualSheet;
	NLMISC::CSheetId _LootTable;

	/// FI-62: stock and respawn cooldown, kept as the pure FISHING::SStockState so the rules
	/// are unit-tested in ryzom_fishing_test.
	FISHING::SStockState _StockState;

	/// FI-57: spot-wide chum buff (power and absolute end cycle), expired in update().
	FISHING::SChumState _Chum;

	/// FI-59: region of the spot; an empty primitive region property defaults to desert.
	FISHING::ESpotRegion _Region;
};

/**
 * Loads the fishing spots from the `fishing_spot` primitives of the loaded leveldesign maps
 * (primitives/fishing_spots.primitive via primitives.cfg), publishes them in the mirror and
 * ticks their stock. Singleton in the style of CHarvestSourceManager.
 * FI-64: every loaded spot is a candidate of its region's pool; FishingActiveSpotCount picks
 * the active candidates per region and FishingActiveSpotMinutes re-picks them in tickUpdate.
 */
class CFishingSpotManager
{
public:
	static CFishingSpotManager *getInstance();
	static void release();

	/// Load the spot definitions and publish the spots when fishing is enabled. Idempotent:
	/// a later call never loads or publishes the spots again. With the FI-64 CVars only the
	/// initially active spots get their mirror entity; inactive candidates keep definition and
	/// stock state without one.
	bool init();

	/// Tick respawn of all spots. Called from the EGS update after the harvest sources.
	/// FI-64: also re-picks the active spots of every region when the rotation period passes.
	void tickUpdate();

	/// Look up a spot by its mirror row. Returns NULL for rows that are not fishing spots.
	CFishingSpot *getSpot(const TDataSetRow &row);

	/// FI-64: count a live fishing session on the spot so the active spot rotation never
	/// rotates that spot out while the cast runs (CFishingPhrase register/unregister).
	void registerFishingSession(const TDataSetRow &spotRow);
	void unregisterFishingSession(const TDataSetRow &spotRow);

	uint32 nbSpots() const { return (uint32)_AllSpots.size(); }

private:
	CFishingSpotManager()
	    : _Initialized(false)
	    , _AppliedActiveCount(0xFFFFFFFF)
	    , _AppliedRotationIndex(0)
	{
	}
	~CFishingSpotManager();

	/// Recursive load of a primitive tree; capped at 64 levels so malformed data cannot exhaust the stack.
	bool parsePrimitive(const NLLIGO::IPrimitive *node, uint32 depth);
	bool addSpot(const FISHING::SSpotDef &spot);

	// FI-64: read the rotation CVars (range-checked) and re-apply the per-region selection
	// when activeCount or rotationIndex changed. Arithmetic over the candidate rows only, so
	// calling it every tick never blocks the tick; unchanged selection re-applies nothing.
	void updateActiveSpots();
	void applyActiveRotation(uint32 activeCount, uint64 rotationIndex);

	// FI-64: is a live fishing session counting this spot's current mirror row?
	bool hasActiveSession(const CFishingSpot *spot) const;

	static CFishingSpotManager *_Instance;

	// init() guard: the spots are loaded and published at most once per process.
	bool _Initialized;

	/// All loaded spot candidates in load order (owns the spots).
	std::vector<CFishingSpot *> _AllSpots;

	/// FI-64: candidate pool per region, load order; FISHING::selectActiveSpots picks over the
	/// candidate positions of each pool.
	std::vector<CFishingSpot *> _RegionCandidates[FISHING::SpotRegionCount];

	/// Active spots only: Key: mirror row index (TDataSetRow::getIndex()). Inactive spots have
	/// no mirror row and are not lookupable, like any despawned entity.
	std::map<uint32, CFishingSpot *> _Spots;

	/// FI-64: Key: spot mirror row index, Value: live fishing sessions on that spot.
	std::map<uint32, uint32> _ActiveSessionCounts;

	/// FI-64: last applied selection parameters (0xFFFFFFFF sentinel: never applied yet).
	uint32 _AppliedActiveCount;
	uint64 _AppliedRotationIndex;
};

#endif // RY_FISHING_SPOT_H

/* End of fishing_spot.h */
