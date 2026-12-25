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

#include "stdpch.h"
#include "fishing_spot.h"
#include "egs_mirror.h"
#include "egs_globals.h"
#include "egs_variables.h"
#include "game_share/fishing.h"
#include "game_share/tick_event_handler.h"
#include "game_share/properties.h"
#include "game_share/mirror_prop_value.h"
#include "server_share/r2_vision.h"
#include "server_share/r2_variables.h"
#include "primitives_parser.h"

#include "nel/ligo/primitive.h"

using namespace NLMISC;
using namespace std;

CFishingSpotManager *CFishingSpotManager::_Instance = NULL;

namespace {
// Cap on the primitive tree walk in parsePrimitive: a deep or malformed leveldesign tree must
// not exhaust the EGS init stack.
const uint32 MaxPrimitiveDepth = 64;

}

CFishingSpot::CFishingSpot()
    : _RowId(TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW))
    , _Pos(0.0f, 0.0f)
    , _Radius(2.0f)
    , _Region(FISHING::SpotRegionDesert)
    , _WhoSeesMeVisible(0)
    , _VisibleInMirror(false)
{
}

bool CFishingSpot::spawn()
{
	if (!_RowId.isNull())
		return true;

	CEntityId entityId = CEntityId::getNewEntityId(RYZOMID::forageSource);
	if (!Mirror.createEntity(entityId))
		return false;
	_RowId = TheDataset.getDataSetRow(entityId);

	// Visible sheet (reuses the forage_source entity type and sheets in stage 1).
	CMirrorPropValue<TYPE_SHEET> sheet(TheDataset, _RowId, DSPropertySHEET);
	sheet = _VisualSheet.asInt();

	// Position in the mirror is in millimetres.
	CMirrorPropValue<TYPE_POSX> posX(TheDataset, _RowId, DSPropertyPOSX);
	CMirrorPropValue<TYPE_POSY> posY(TheDataset, _RowId, DSPropertyPOSY);
	posX = (TYPE_POSX)FISHING::spotPositionMm(_Pos.x);
	posY = (TYPE_POSY)FISHING::spotPositionMm(_Pos.y);

	// Same visibility rule as a harvest source: 80 m around the spot.
	uint32 nbBitsOn = 80 * 32 / 250;
	_WhoSeesMeVisible = IsRingShard ? R2_VISION::buildWhoSeesMe(R2_VISION::WHOSEESME_VISIBLE_MOB, false) : ((uint64)1 << (uint64)nbBitsOn) - 1;
	CMirrorPropValue<TYPE_WHO_SEES_ME> whoSeesMe(TheDataset, _RowId, DSPropertyWHO_SEES_ME);
	whoSeesMe = _WhoSeesMeVisible;

	// Selectable like a forage source.
	CMirrorPropValue<TYPE_CONTEXTUAL> contextualProperties(TheDataset, _RowId, DSPropertyCONTEXTUAL);
	CProperties prop(0);
	prop.selectable(true);
	contextualProperties = prop;

	// FI-138: an empty spot must not be clickable and must not show its fish; hide it until
	// the stock refills (update() restores the visibility).
	_VisibleInMirror = true;
	syncMirrorVisibility();

	TheDataset.declareEntity(_RowId);
	return true;
}

void CFishingSpot::update()
{
	// FI-57: drop a chum buff whose end cycle has passed (the tick runs every EGS tick).
	_Chum.expire(CTickEventHandler::getGameCycle());

	// FI-62: the pure SStockState carries the refill rule (unit-tested in ryzom_fishing_test).
	_StockState.update();

	// FI-138: show the spot again once the refill brought its first fish back.
	syncMirrorVisibility();
}

/*
 * FI-138: keep the mirror entity of the spot published only while it holds fish. The client
 * removes the entity on the visibility change, which drops the fish sheet instance (and with
 * it its animation) and the ripple ring (CForageSourceCL destructor, removeRing).
 */
void CFishingSpot::syncMirrorVisibility()
{
	if (_RowId.isNull())
		return;

	const bool visible = isClickable();
	if (visible == _VisibleInMirror)
		return;
	_VisibleInMirror = visible;

	CMirrorPropValue<TYPE_WHO_SEES_ME> whoSeesMe(TheDataset, _RowId, DSPropertyWHO_SEES_ME);
	whoSeesMe = visible ? _WhoSeesMeVisible : (uint64)0;
}

CFishingSpotManager *CFishingSpotManager::getInstance()
{
	if (!_Instance)
		_Instance = new CFishingSpotManager();
	return _Instance;
}

CFishingSpotManager::~CFishingSpotManager()
{
	// The spots are owned by _AllSpots; their mirror entities are dropped by the mirror shutdown.
	for (size_t i = 0; i < _AllSpots.size(); ++i)
		delete _AllSpots[i];
	_AllSpots.clear();
	_Spots.clear();
}

void CFishingSpotManager::release()
{
	delete _Instance;
	_Instance = NULL;
}

bool CFishingSpotManager::init()
{
	if (!FishingEnabled)
		return false;

	// Idempotent: a second call must not publish the spots a second time. Today mirror.cpp
	// latches the ready callback once per process; this guard keeps init() safe without it.
	if (_Initialized)
		return !_Spots.empty();
	_Initialized = true;

	const CPrimitivesParser::TPrimitivesList &primsList = CPrimitivesParser::getInstance().getPrimitives();
	for (CPrimitivesParser::TPrimitivesList::const_iterator it = primsList.begin(); it != primsList.end(); ++it)
		parsePrimitive(it->Primitive.RootNode, 0);

	// Publish every loaded spot.
	for (size_t i = 0; i < _AllSpots.size(); ++i)
	{
		CFishingSpot *spot = _AllSpots[i];
		if (!spot->spawn())
		{
			nlwarning("<CFishingSpotManager::init> cannot spawn fishing spot at (%.2f, %.2f)", spot->pos().x, spot->pos().y);
			continue;
		}
		_Spots[(uint32)spot->rowId().getIndex()] = spot;
	}

	if (_AllSpots.empty())
		nlwarning("<CFishingSpotManager::init> no fishing_spot primitive found, fishing has no spots");
	else
		nlinfo("<CFishingSpotManager::init> loaded %u fishing spot(s) from primitives, %u active", (uint32)_AllSpots.size(), (uint32)_Spots.size());
	return !_AllSpots.empty();
}

bool CFishingSpotManager::parsePrimitive(const NLLIGO::IPrimitive *node, uint32 depth)
{
	if (!node)
		return false;
	if (depth > MaxPrimitiveDepth)
	{
		nlwarning("<CFishingSpotManager::parsePrimitive> primitive tree deeper than %u levels, ignored", MaxPrimitiveDepth);
		return false;
	}

	string className;
	if (node->getPropertyByName("class", className) && className == "fishing_spot")
	{
		const NLLIGO::CPrimPoint *point = dynamic_cast<const NLLIGO::CPrimPoint *>(node);
		if (!point)
		{
			nlwarning("<CFishingSpotManager::parsePrimitive> fishing_spot node is not a point, ignored");
			return false;
		}

		string name, visualSheet, lootTable, radius, stock, respawnSeconds, region;
		node->getPropertyByName("name", name);
		node->getPropertyByName("visual_sheet", visualSheet);
		node->getPropertyByName("loot_table", lootTable);
		node->getPropertyByName("radius", radius);
		node->getPropertyByName("stock", stock);
		node->getPropertyByName("respawn_seconds", respawnSeconds);
		node->getPropertyByName("region", region);

		FISHING::SSpotDef def;
		string error;
		if (!FISHING::parseSpotDef(visualSheet, lootTable, point->Point.x, point->Point.y, radius, stock, respawnSeconds, region, def, error))
		{
			nlwarning("<CFishingSpotManager::parsePrimitive> %s: '%s' at (%.2f, %.2f)", error.c_str(), name.c_str(), point->Point.x, point->Point.y);
			return false;
		}
		return addSpot(def);
	}

	const uint childCount = node->getNumChildren();
	for (uint i = 0; i < childCount; ++i)
	{
		const NLLIGO::IPrimitive *child = NULL;
		if (node->getChild(child, i) && child)
			parsePrimitive(child, depth + 1);
	}
	return true;
}

bool CFishingSpotManager::addSpot(const FISHING::SSpotDef &def)
{
	CFishingSpot *spot = new CFishingSpot();
	spot->setVisualSheet(CSheetId(def.VisualSheet));
	spot->setPosition(CVector2f(def.X, def.Y));
	spot->setStock(def.Stock, def.Stock);
	spot->setRespawnTicks(FISHING::ticksFromSeconds((double)def.RespawnSeconds));
	spot->setLootTable(CSheetId(def.LootTable));
	spot->setRegion(def.Region);
	if (spot->visualSheet() == CSheetId::Unknown)
		nlwarning("<CFishingSpotManager::addSpot> spot at (%.2f, %.2f) has no visual sheet: it stays invisible", def.X, def.Y);
	if (spot->lootTable() == CSheetId::Unknown)
		nlwarning("<CFishingSpotManager::addSpot> spot at (%.2f, %.2f) has no loot table: casting there is refused", def.X, def.Y);

	spot->setRadius(def.Radius);
	_AllSpots.push_back(spot);
	return true;
}

void CFishingSpotManager::tickUpdate()
{
	for (size_t i = 0; i < _AllSpots.size(); ++i)
		_AllSpots[i]->update();
}

CFishingSpot *CFishingSpotManager::getSpot(const TDataSetRow &row)
{
	if (row.isNull())
		return NULL;

	map<uint32, CFishingSpot *>::iterator it = _Spots.find((uint32)row.getIndex());
	if (it == _Spots.end())
		return NULL;
	return it->second;
}

/* End of fishing_spot.cpp */
