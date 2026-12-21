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
#include "weather_everywhere.h"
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
// FI-65: whitelist keys of CRyzomTime::EWeather, same names as FishingBiteWeatherModifiers.
const char *weatherKeyName(CRyzomTime::EWeather weather)
{
	switch (weather)
	{
	case CRyzomTime::best:
		return "best";
	case CRyzomTime::good:
		return "good";
	case CRyzomTime::bad:
		return "bad";
	case CRyzomTime::worst:
		return "worst";
	default:
		return "unknown"; // matches no listed key: a closed whitelist stays closed
	}
}
}

CFishingSpot::CFishingSpot()
    : _RowId(TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW))
    , _Pos(0.0f, 0.0f)
    , _Radius(2.0f)
    , _Region(FISHING::SpotRegionDesert)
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
	posX = (TYPE_POSX)(_Pos.x * 1000.0f);
	posY = (TYPE_POSY)(_Pos.y * 1000.0f);

	// Same visibility rule as a harvest source: 80 m around the spot.
	uint32 nbBitsOn = 80 * 32 / 250;
	const uint64 distanceBitfield = IsRingShard ? R2_VISION::buildWhoSeesMe(R2_VISION::WHOSEESME_VISIBLE_MOB, false) : ((uint64)1 << (uint64)nbBitsOn) - 1;
	CMirrorPropValue<TYPE_WHO_SEES_ME> whoSeesMe(TheDataset, _RowId, DSPropertyWHO_SEES_ME);
	whoSeesMe = distanceBitfield;

	// Selectable like a forage source.
	CMirrorPropValue<TYPE_CONTEXTUAL> contextualProperties(TheDataset, _RowId, DSPropertyCONTEXTUAL);
	CProperties prop(0);
	prop.selectable(true);
	contextualProperties = prop;

	TheDataset.declareEntity(_RowId);
	return true;
}

void CFishingSpot::update(bool refillAllowed)
{
	// FI-57: drop a chum buff whose end cycle has passed (the tick runs every EGS tick).
	_Chum.expire(CTickEventHandler::getGameCycle());

	// FI-62: the pure SStockState carries the refill rule (unit-tested in ryzom_fishing_test).
	// FI-65: a closed season/weather gate freezes the cooldown instead of refilling.
	if (refillAllowed)
		_StockState.update();
}

CFishingSpotManager *CFishingSpotManager::getInstance()
{
	if (!_Instance)
		_Instance = new CFishingSpotManager();
	return _Instance;
}

CFishingSpotManager::~CFishingSpotManager()
{
	for (map<uint32, CFishingSpot *>::iterator it = _Spots.begin(); it != _Spots.end(); ++it)
		delete it->second;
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
		parsePrimitive(it->Primitive.RootNode);

	if (_Spots.empty())
		nlwarning("<CFishingSpotManager::init> no fishing_spot primitive found, fishing has no spots");
	else
		nlinfo("<CFishingSpotManager::init> loaded %u fishing spot(s) from primitives", (uint32)_Spots.size());
	return !_Spots.empty();
}

bool CFishingSpotManager::parsePrimitive(const NLLIGO::IPrimitive *node)
{
	if (!node)
		return false;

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
			parsePrimitive(child);
	}
	return true;
}

bool CFishingSpotManager::addSpot(const FISHING::SSpotDef &def)
{
	CFishingSpot *spot = new CFishingSpot();
	spot->setVisualSheet(CSheetId(def.VisualSheet));
	spot->setPosition(CVector2f(def.X, def.Y));
	spot->setRadius(def.Radius);
	spot->setStock(def.Stock, def.Stock);
	spot->setRespawnTicks((TGameCycle)(def.RespawnSeconds * 10));
	spot->setLootTable(CSheetId(def.LootTable));
	spot->setRegion(def.Region);
	if (spot->visualSheet() == CSheetId::Unknown)
		nlwarning("<CFishingSpotManager::addSpot> spot at (%.2f, %.2f) has no visual sheet: it stays invisible", def.X, def.Y);
	if (spot->lootTable() == CSheetId::Unknown)
		nlwarning("<CFishingSpotManager::addSpot> spot at (%.2f, %.2f) has no loot table: casting there is refused", def.X, def.Y);

	if (!spot->spawn())
	{
		nlwarning("<CFishingSpotManager::addSpot> cannot spawn fishing spot at (%.2f, %.2f)", def.X, def.Y);
		delete spot;
		return false;
	}

	_Spots[spot->rowId().getIndex()] = spot;
	return true;
}

void CFishingSpotManager::tickUpdate()
{
	// FI-65: refill gate in the style of the forage deposit filters (CDeposit::matchSeason/
	// matchWeather): empty whitelist = always refill (shipped behaviour). The CVar strings are
	// read once per tick, the weather once per spot position; both lists empty skip both.
	string seasonList = FishingRespawnSeasons.get();
	string weatherList = FishingRespawnWeathers.get();
	if (seasonList.empty() && weatherList.empty())
	{
		for (map<uint32, CFishingSpot *>::iterator it = _Spots.begin(); it != _Spots.end(); ++it)
			it->second->update(true);
		return;
	}

	const CRyzomTime &ryzomTime = CTimeDateSeasonManager::getRyzomTimeReference();
	const bool seasonOk = FISHING::nameListAllows(seasonList, EGSPD::CSeason::toString(ryzomTime.getRyzomSeason()));
	for (map<uint32, CFishingSpot *>::iterator it = _Spots.begin(); it != _Spots.end(); ++it)
	{
		bool refill = seasonOk;
		if (refill && !weatherList.empty())
		{
			const NLMISC::CVector2f &pos = it->second->pos();
			refill = FISHING::nameListAllows(weatherList, weatherKeyName(WeatherEverywhere.getWeather(CVector(pos.x, pos.y, 0.0f), ryzomTime)));
		}
		it->second->update(refill);
	}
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
