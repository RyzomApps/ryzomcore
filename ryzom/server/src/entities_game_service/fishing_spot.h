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

	/// Tick update: refill one point of stock after the respawn delay. Always returns true.
	bool update();

	/// Remove one fish from the stock. Returns false when the spot is empty.
	bool consumeStock();

	/// Check the distance from a position (metres) against the spot radius plus the given range.
	bool isInRange(const NLMISC::CVector2f &pos, float extraRange) const;

	TDataSetRow rowId() const { return _RowId; }
	const NLMISC::CVector2f &pos() const { return _Pos; }
	float radius() const { return _Radius; }
	const NLMISC::CSheetId &visualSheet() const { return _VisualSheet; }
	const NLMISC::CSheetId &lootTable() const { return _LootTable; }
	uint16 stock() const { return _Stock; }
	uint16 maxStock() const { return _MaxStock; }

	/// Fields set by CFishingSpotManager before spawn().
	void setVisualSheet(const NLMISC::CSheetId &sheet) { _VisualSheet = sheet; }
	void setPosition(const NLMISC::CVector2f &pos) { _Pos = pos; }
	void setRadius(float radius) { _Radius = radius; }
	void setStock(uint16 stock, uint16 maxStock)
	{
		_Stock = stock;
		_MaxStock = maxStock;
	}
	void setRespawnTicks(NLMISC::TGameCycle ticks) { _RespawnTicks = ticks; }
	void setLootTable(const NLMISC::CSheetId &table) { _LootTable = table; }

private:
	TDataSetRow _RowId;
	NLMISC::CVector2f _Pos;
	float _Radius;
	NLMISC::CSheetId _VisualSheet;
	NLMISC::CSheetId _LootTable;
	uint16 _Stock;
	uint16 _MaxStock;
	NLMISC::TGameCycle _RespawnTicks;
	NLMISC::TGameCycle _RespawnCounter;
};

/**
 * Loads the fishing spots from the `fishing_spot` primitives of the loaded leveldesign maps
 * (primitives/fishing_spots.primitive via primitives.cfg), publishes them in the mirror and
 * ticks their stock. Singleton in the style of CHarvestSourceManager.
 */
class CFishingSpotManager
{
public:
	static CFishingSpotManager *getInstance();
	static void release();

	/// Load the spot definitions and publish the spots when fishing is enabled. Idempotent:
	/// a later call never loads or publishes the spots again.
	bool init();

	/// Tick respawn of all spots. Called from the EGS update after the harvest sources.
	void tickUpdate();

	/// Look up a spot by its mirror row. Returns NULL for rows that are not fishing spots.
	CFishingSpot *getSpot(const TDataSetRow &row);

	uint32 nbSpots() const { return (uint32)_Spots.size(); }

private:
	CFishingSpotManager()
	    : _Initialized(false)
	{
	}
	~CFishingSpotManager();

	bool parsePrimitive(const NLLIGO::IPrimitive *node);
	bool addSpot(const FISHING::SSpotDef &spot);

	static CFishingSpotManager *_Instance;

	// init() guard: the spots are loaded and published at most once per process.
	bool _Initialized;

	/// Key: mirror row index (TDataSetRow::getIndex()).
	std::map<uint32, CFishingSpot *> _Spots;
};

#endif // RY_FISHING_SPOT_H

/* End of fishing_spot.h */
