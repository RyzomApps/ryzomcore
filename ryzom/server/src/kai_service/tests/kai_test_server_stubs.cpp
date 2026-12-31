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

// Test-only link stubs for the server runtime symbols that the compiled
// production translation units reference but the pure unit tests never call.
// Keeping these definitions in one file lets the parsing and schedule tests
// link without pulling the whole AI service runtime (instances, bots and EGS
// mirror state) into every test executable.

#include "stdpch.h"

#include "ai.h"
#include "ai_bot.h"
#include "ai_instance.h"

bool EGSHasMirrorReady = false;

NLMISC::CRandom CAIS::_random;

CGroup *CAIInstance::findGroup(uint32 alias)
{
	(void)alias;
	return NULL;
}

CSpawnBot *CBot::getSpawnObj() const
{
	return NULL;
}
