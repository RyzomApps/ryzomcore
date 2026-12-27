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


#ifndef KAI_SECTION_H
#define KAI_SECTION_H

#include <string>
#include <vector>

// A map section: the collision map of one continent plus the AI instance number
// that covers it. Claiming a section makes the EGS route the instance messages
// for that number to KAI instead of to the AIS service (the EGS keeps one
// service id per instance number, taken from the CReportStaticAIInstanceMsg
// the service sends when the instance is created).
//
// Opt-in: KaiSection is empty by default, so KAI loads no collision map and
// reports no instance; without the CVar the service behaves exactly as the
// clone does today.
class CKaiSection
{
public:
	struct TClaim
	{
		std::string ContinentName;
		uint32 InstanceNumber;
	};

	// Read the section claim from the service config. Called once in service init.
	static void init();

	// Load the collision map and create the claimed instance. Called when the
	// EGS mirror is up, once per service run. Does nothing when no section is
	// configured.
	static void claim();

	static const std::vector<TClaim> &claims() { return _Claims; }

private:
	static std::vector<TClaim> _Claims;
	static bool _Claimed;
};

#endif // KAI_SECTION_H
