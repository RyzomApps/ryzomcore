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

#include "nel/misc/file.h"
#include "nel/misc/path.h"

#include <sstream>

using namespace NLMISC;
using namespace std;

CFishingSpotManager *CFishingSpotManager::_Instance = NULL;

CFishingSpot::CFishingSpot()
    : _RowId(TDataSetRow::createFromRawIndex(INVALID_DATASET_ROW))
    , _Pos(0.0f, 0.0f)
    , _Radius(2.0f)
    , _Stock(0)
    , _MaxStock(0)
    , _RespawnTicks(0)
    , _RespawnCounter(0)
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

bool CFishingSpot::update()
{
	// FI-57: drop a chum buff whose end cycle has passed (the tick runs every EGS tick).
	_Chum.expire(CTickEventHandler::getGameCycle());

	if (_Stock < _MaxStock && _RespawnTicks > 0)
	{
		if (_RespawnCounter > 0)
		{
			--_RespawnCounter;
			if (_RespawnCounter == 0)
				++_Stock;
		}
		if (_Stock < _MaxStock && _RespawnCounter == 0)
			_RespawnCounter = _RespawnTicks;
	}
	return true;
}

bool CFishingSpot::consumeStock()
{
	if (_Stock == 0)
		return false;

	--_Stock;
	if (_Stock < _MaxStock && _RespawnCounter == 0)
		_RespawnCounter = _RespawnTicks;
	return true;
}

bool CFishingSpot::isInRange(const CVector2f &pos, float extraRange) const
{
	const CVector2f delta = pos - _Pos;
	const float maxDist = _Radius + extraRange;
	return delta.sqrnorm() <= maxDist * maxDist;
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

	const string file = FishingSpotsFile.get();
	const string path = file.empty() ? string() : CPath::lookup(file, false, false);
	if (path.empty())
	{
		nlwarning("<CFishingSpotManager::init> fishing spots file '%s' not found, fishing has no spots", file.c_str());
		return false;
	}

	string text;
	{
		CIFile in;
		if (!in.open(path))
		{
			nlwarning("<CFishingSpotManager::init> cannot open '%s', fishing has no spots", path.c_str());
			return false;
		}
		text.resize(in.getFileSize());
		if (!text.empty())
			in.serialBuffer((uint8 *)&text[0], (uint)text.size());
	}

	istringstream lines(text);
	string line;
	while (std::getline(lines, line))
		parseLine(line);

	nlinfo("<CFishingSpotManager::init> loaded %u fishing spot(s) from '%s'", (uint32)_Spots.size(), path.c_str());
	return true;
}

bool CFishingSpotManager::parseLine(const string &line)
{
	FISHING::SSpotLine spot;
	string error;
	if (!FISHING::parseSpotLine(line, spot, error))
	{
		// The pure parser warns only on real errors; comment and foreign lines pass silently.
		if (!error.empty())
			nlwarning("<CFishingSpotManager::parseLine> %s: '%s'", error.c_str(), line.c_str());
		return false;
	}
	return addSpot(spot.VisualSheet, spot.X, spot.Y, spot.Radius, spot.Stock, spot.RespawnSeconds, spot.LootTable, spot.Region);
}

bool CFishingSpotManager::addSpot(const string &visualSheet, float x, float y, float radius, uint16 stock, uint32 respawnSeconds, const string &lootTable, FISHING::ESpotRegion region)
{
	CFishingSpot *spot = new CFishingSpot();
	spot->setVisualSheet(CSheetId(visualSheet));
	spot->setPosition(CVector2f(x, y));
	spot->setRadius(radius > 0.0f ? radius : 2.0f);
	spot->setStock(stock, stock);
	spot->setRespawnTicks((TGameCycle)(respawnSeconds * 10));
	spot->setLootTable(CSheetId(lootTable));
	spot->setRegion(region);
	if (spot->lootTable() == CSheetId::Unknown)
		nlwarning("<CFishingSpotManager::addSpot> spot at (%.2f, %.2f) has no loot table: casting there is refused", x, y);

	if (!spot->spawn())
	{
		nlwarning("<CFishingSpotManager::addSpot> cannot spawn fishing spot at (%.2f, %.2f)", x, y);
		delete spot;
		return false;
	}

	_Spots[spot->rowId().getIndex()] = spot;
	return true;
}

void CFishingSpotManager::tickUpdate()
{
	for (map<uint32, CFishingSpot *>::iterator it = _Spots.begin(); it != _Spots.end(); ++it)
		it->second->update();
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
