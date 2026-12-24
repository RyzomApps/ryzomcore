// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010  Winch Gate Property Limited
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

#ifndef NL_SHORE_WATER_H
#define NL_SHORE_WATER_H

#include "nel/misc/types_nl.h"
#include "nel/pacs/u_global_retriever.h"

/**
 * One shared answer to "is this entity standing in real water" (FI-36/FI-37).
 *
 * A shore surface carries the water flag while its terrain sits above the water
 * surface. Treating that as water selects the swim animset, which has no
 * tool-use animation, so a stationary action (the fishing stanza) shows nothing.
 * CCharacterCL (player, NPC, mektoub) and CUserEntity::checkPos made this decision
 * from their own copies of the same PACS calls; both call this helper instead.
 *
 * \author dev
 * \date 2026
 */
class CShoreWater
{
public:
	/// True only when the position is water-flagged and its ground is at or below the water surface.
	static bool isWaterUnderEntity(const NLPACS::UGlobalRetriever &gr, const NLPACS::UGlobalPosition &gPos);
	/// Same test, also returning the water surface height of the water-flagged position.
	static bool isWaterUnderEntity(const NLPACS::UGlobalRetriever &gr, const NLPACS::UGlobalPosition &gPos, float &waterHeight);
};

#endif // NL_SHORE_WATER_H
