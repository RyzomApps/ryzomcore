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

#include "stdpch.h"

#include "kai_guard_post.h"

namespace KAI_GUARD_POST
{

void CKaiGuardPosts::registerGuard(uint32 alias, KAI_SCHEDULE::CKaiRoutineController *controller)
{
	SGuard guard;
	guard.Controller = controller;
	guard.InFight = false;
	_Guards[alias] = guard;
}

void CKaiGuardPosts::unregisterGuard(uint32 alias)
{
	_Guards.erase(alias);
}

bool CKaiGuardPosts::isRegistered(uint32 alias) const
{
	return _Guards.find(alias) != _Guards.end();
}

bool CKaiGuardPosts::inFight(uint32 alias) const
{
	std::map<uint32, SGuard>::const_iterator it = _Guards.find(alias);
	return it != _Guards.end() && it->second.InFight;
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiGuardPosts::fightBegin(uint32 alias, uint64 nowTick)
{
	std::map<uint32, SGuard>::iterator it = _Guards.find(alias);
	if (it == _Guards.end() || it->second.InFight)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	const KAI_SCHEDULE::CKaiRoutineController::EEvent event = it->second.Controller->interrupt(nowTick);
	it->second.InFight = true; // engaged even when the guard was in a gap
	return event;
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiGuardPosts::fightEnd(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick)
{
	std::map<uint32, SGuard>::iterator it = _Guards.find(alias);
	if (it == _Guards.end() || !it->second.InFight)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	it->second.InFight = false;
	// Return to the nearest valid slot for the fight-end minute: while the
	// duty slot runs that is the post; otherwise the slot the clock holds.
	return it->second.Controller->resume(minuteOfDay, dayType, nowTick);
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiGuardPosts::onBoundary(uint32 alias, uint16 minuteOfDay, uint8 dayType, uint64 nowTick)
{
	std::map<uint32, SGuard>::const_iterator it = _Guards.find(alias);
	if (it == _Guards.end() || it->second.InFight)
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	return it->second.Controller->onBoundary(minuteOfDay, dayType, nowTick);
}

KAI_SCHEDULE::CKaiRoutineController::EEvent CKaiGuardPosts::despawn(uint32 alias, uint64 nowTick)
{
	std::map<uint32, SGuard>::iterator it = _Guards.find(alias);
	if (it == _Guards.end())
		return KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE;
	it->second.InFight = false;
	return it->second.Controller->stop(nowTick);
}

} // namespace KAI_GUARD_POST
