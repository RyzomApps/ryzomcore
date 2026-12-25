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

	/// Tick update: expire chum buffs and refill the stock after the respawn delay.
	void update();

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
	/// FI-138: a spot is clickable and shows its fish only while its stock is above zero.
	bool isClickable() const { return _StockState.Stock > 0; }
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

	/// FI-138: publish the spot entity only while its stock is above zero: an empty spot is
	/// hidden from every client, so it is not selectable and its fish sheet and ripple ring
	/// are gone. syncMirrorVisibility() restores it once the stock refills.
	uint64 _WhoSeesMeVisible;
	bool _VisibleInMirror;

	/// FI-138: write the WHO_SEES_ME property according to isClickable(); no-op while the
	/// visibility state and the mirror entity are unchanged.
	void syncMirrorVisibility();

	/// FI-62: stock and respawn cooldown, kept as the pure FISHING::SStockState so the rules
	/// are unit-tested in ryzom_fishing_test.
	FISHING::SStockState _StockState;

	/// FI-57: spot-wide chum buff (power and absolute end cycle), expired in update().
	FISHING::SChumState _Chum;

	/// FI-59: region of the spot; an empty or unknown primitive region property is refused.
	FISHING::ESpotRegion _Region;
};

/**
 * Loads the fishing spots from the `fishing_spot` primitives of the loaded leveldesign maps
 * (primitives/fishing_spots.primitive via primitives.cfg), publishes them in the mirror and
 * ticks their stock. Singleton in the style of CHarvestSourceManager.
 * Every loaded spot is active.
 */
class CFishingSpotManager
{
public:
	static CFishingSpotManager *getInstance();
	static void release();

	/// Load the spot definitions and publish all spots when fishing is enabled. Idempotent:
	/// a later call never loads or publishes the spots again.
	bool init();

	/// Tick respawn of all spots. Called from the EGS update after the harvest sources.
	void tickUpdate();

	/// Look up a spot by its mirror row. Returns NULL for rows that are not fishing spots.
	CFishingSpot *getSpot(const TDataSetRow &row);

	uint32 nbSpots() const { return (uint32)_AllSpots.size(); }

private:
	CFishingSpotManager()
	    : _Initialized(false)
	{
	}
	~CFishingSpotManager();

	/// Recursive load of a primitive tree; capped at 64 levels so malformed data cannot exhaust the stack.
	bool parsePrimitive(const NLLIGO::IPrimitive *node, uint32 depth);
	bool addSpot(const FISHING::SSpotDef &spot);

	static CFishingSpotManager *_Instance;

	// init() guard: the spots are loaded and published at most once per process.
	bool _Initialized;

	/// All loaded spots in load order (owns the spots).
	std::vector<CFishingSpot *> _AllSpots;

	/// Published spots: Key: mirror row index (TDataSetRow::getIndex()).
	std::map<uint32, CFishingSpot *> _Spots;
};

#endif // RY_FISHING_SPOT_H

/* End of fishing_spot.h */
