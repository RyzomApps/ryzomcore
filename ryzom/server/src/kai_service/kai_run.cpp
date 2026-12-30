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

#include "kai_run.h"

namespace KAI_RUN
{

CKaiRunState::CKaiRunState()
: _Reasons(KAI_RUN_REASON_NONE)
, _Owned(false)
, _RemovePending(false)
{
}

EKaiRunAction CKaiRunState::begin(EKaiRunReason reason, bool alreadyRunning)
{
	const uint8 bit = (uint8)reason;
	if (bit == KAI_RUN_REASON_NONE)
		return KAI_RUN_ACTION_NONE;
	if ((_Reasons & bit) != 0)
		return KAI_RUN_ACTION_NONE;
	// A new reason cancels a deferred stop and keeps using the run parameter.
	_RemovePending = false;
	_Reasons |= bit;
	if (_Owned)
		return KAI_RUN_ACTION_NONE;
	if (alreadyRunning)
		return KAI_RUN_ACTION_NONE;
	_Owned = true;
	return KAI_RUN_ACTION_ADD;
}

EKaiRunAction CKaiRunState::end(EKaiRunReason reason, bool inFight)
{
	const uint8 bit = (uint8)reason;
	if (bit == KAI_RUN_REASON_NONE || (_Reasons & bit) == 0)
		return KAI_RUN_ACTION_NONE;
	_Reasons &= (uint8)~bit;
	if (_Reasons != 0)
		return KAI_RUN_ACTION_NONE;
	if (!_Owned)
	{
		_RemovePending = false;
		return KAI_RUN_ACTION_NONE;
	}
	if (inFight)
	{
		_RemovePending = true;
		return KAI_RUN_ACTION_DEFER;
	}
	_Owned = false;
	_RemovePending = false;
	return KAI_RUN_ACTION_REMOVE;
}

EKaiRunAction CKaiRunState::flush()
{
	if (_Reasons != 0)
		return KAI_RUN_ACTION_NONE;
	if (!_RemovePending)
		return KAI_RUN_ACTION_NONE;
	_RemovePending = false;
	if (!_Owned)
		return KAI_RUN_ACTION_NONE;
	_Owned = false;
	return KAI_RUN_ACTION_REMOVE;
}

EKaiRunAction CKaiRunState::reset()
{
	const bool owned = _Owned;
	_Reasons = KAI_RUN_REASON_NONE;
	_Owned = false;
	_RemovePending = false;
	return owned ? KAI_RUN_ACTION_REMOVE : KAI_RUN_ACTION_NONE;
}

} // namespace KAI_RUN
