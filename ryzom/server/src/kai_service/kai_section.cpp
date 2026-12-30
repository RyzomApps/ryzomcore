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


#include "stdpch.h"

#include "kai_section.h"
#include "ai.h"
#include "ai_instance.h"
#include "world_container.h"

using namespace std;
using namespace NLMISC;

// Map section KAI claims from the AIS service. Empty (default): KAI claims
// nothing and stays idle.
CVariable<std::string> KaiSection("kai", "KaiSection",
	"Physical continent name whose collision map KAI loads and whose AI instance KAI claims. Empty: no claim.",
	"", 0, true);

// AI instance number KAI claims for KaiSection. Must not be a number another
// AI service reports, otherwise the EGS asks KAI to despawn the instance.
CVariable<uint32> KaiInstanceNumber("kai", "KaiInstanceNumber",
	"AI instance number KAI claims for KaiSection. 0: no claim.",
	0, 0, true);

std::vector<CKaiSection::TClaim> CKaiSection::_Claims;

bool CKaiSection::_Claimed = false;

void CKaiSection::init()
{
	_Claims.clear();
	_Claimed = false;

	const std::string continentName = KaiSection.get();
	if (continentName.empty())
		return;

	const uint32 instanceNumber = KaiInstanceNumber.get();
	if (instanceNumber == 0)
	{
		nlwarning("CKaiSection: KaiSection '%s' is set but KaiInstanceNumber is 0, no section claimed",
			continentName.c_str());
		return;
	}

	TClaim claim;
	claim.ContinentName = continentName;
	claim.InstanceNumber = instanceNumber;
	_Claims.push_back(claim);

	nlinfo("CKaiSection: configured to claim continent '%s' as AI instance %u",
		continentName.c_str(), instanceNumber);
}

void CKaiSection::claim()
{
	if (_Claimed || _Claims.empty())
		return;

	// one claim pass per service run; a re-connected EGS gets the reports from
	// CAIS::serviceEvent and CAIInstance::sendInstanceInfoToEGS.
	_Claimed = true;

	for (std::vector<TClaim>::const_iterator it = _Claims.begin(); it != _Claims.end(); ++it)
	{
		const std::string &continentName = it->ContinentName;
		const uint32 instanceNumber = it->InstanceNumber;

		if (CAIS::instance().getAIInstance(instanceNumber))
		{
			nlwarning("CKaiSection: AI instance %u already running for continent '%s', claim skipped",
				instanceNumber, continentName.c_str());
			continue;
		}

		CWorldContainer::loadContinent(continentName);

		const std::vector<std::string> &loaded = CWorldContainer::getContinentList();
		if (find(loaded.begin(), loaded.end(), continentName) == loaded.end())
		{
			// no collision map: the instance would move bots onto an unknown world
			nlwarning("CKaiSection: collision map for continent '%s' not loaded, instance %u not claimed",
				continentName.c_str(), instanceNumber);
			continue;
		}

		// initInstance sends CReportStaticAIInstanceMsg to the EGS when the
		// mirror is up, which is what binds the instance number to KAI.
		CAIS::instance().createAIInstance(continentName, instanceNumber);

		nlinfo("CKaiSection: continent '%s' loaded, AI instance %u claimed from the AIS service",
			continentName.c_str(), instanceNumber);
	}
}
