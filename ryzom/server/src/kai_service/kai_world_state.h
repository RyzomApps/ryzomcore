// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Jan BOON (Kaetemi) <jan.boon@kaetemi.be>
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

#ifndef KAI_WORLD_STATE_H
#define KAI_WORLD_STATE_H

#include "nel/misc/types_nl.h"

#include "kai_schedule.h"

#include <string>
#include <utility>
#include <vector>

class CAIScriptDataManager;

/*
 * KAI world state flags (NPC-62): named consequences of world events (shop
 * closed, workshop idle, area to avoid), stored in the existing AI script data
 * persistence and read by the schedule table loader when it evaluates the
 * `if=` / `unless=` row gates (KAI_SCHEDULE::IKaiWorldFlagSource).
 *
 * Storage is the existing persistence, not a new one: CAIScriptDataManager
 * variable set `kai`, key `kai:<flag>`. CAIS::updatePersistentVariables sends
 * that set to the backup service when it turns dirty and the service reads it
 * back at startup, so a flag survives a shard restart and gates the next table
 * load the same way. Scripts reach the same variables through the dataGetVar /
 * dataSetVar natives with the key "kai:<flag>".
 *
 * Flag names follow the schedule name rule without ':' (see
 * KAI_SCHEDULE::validFlagName). A flag is set when its stored value parses as
 * a number greater than 0; anything else reads as unset.
 */
class CKaiWorldState : public KAI_SCHEDULE::IKaiWorldFlagSource
{
public:
	/// Name of the persistent variable set holding the flags: key `kai:<flag>`.
	static const char *const FLAG_SET;

	/// Service-wide instance: the flags live in the CAIScriptDataManager singleton.
	static CKaiWorldState &instance();

	/// Bind the flags to an explicit data manager (never owned). Used by the
	/// tests, which construct CAIScriptDataManager directly: its constructor
	/// does not request the persistent variable file from the backup service,
	/// getInstance() does.
	explicit CKaiWorldState(CAIScriptDataManager *dataManager);

	/// True while the flag exists with a numeric value greater than 0.
	virtual bool isFlagSet(const std::string &flagName) const NL_OVERRIDE;

	/// Write the flag (default value 1). False on an invalid flag name.
	bool setFlag(const std::string &flagName, float value = 1.0f);

	/// Remove the flag. False on an invalid flag name.
	bool clearFlag(const std::string &flagName);

	/// Current numeric value; 0 when the flag is unset or not a number.
	float flagValue(const std::string &flagName) const;

	/// All flags of the set as (flag name, stored value) pairs, for diagnostics.
	void listFlags(std::vector<std::pair<std::string, std::string> > &flags) const;

private:
	/// instance() backing: no bound manager, so manager() takes the singleton.
	CKaiWorldState();

	CAIScriptDataManager *manager() const;

	CAIScriptDataManager *_DataManager;
};

#endif
