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

#include "kai_attraction.h"

#include <algorithm>
#include <cmath>

using namespace std;
using namespace NLMISC;

namespace KAI_ATTRACTION
{

static const double KAI_ATTRACTION_PI = 3.14159265358979323846;

struct SAttractionRank
{
	size_t Index;
	double Dist2;
	uint32 Alias;
};

static bool attractionRankLess(const SAttractionRank &a, const SAttractionRank &b)
{
	if (a.Dist2 != b.Dist2)
		return a.Dist2 < b.Dist2;
	return a.Alias < b.Alias;
}

bool isFreeTimeActivity(uint8 activity)
{
	return activity == KAI_SCHEDULE::KAI_ACT_WANDER
		|| activity == KAI_SCHEDULE::KAI_ACT_CHAT
		|| activity == KAI_SCHEDULE::KAI_ACT_LOOK;
}

SKaiAttractionParams::SKaiAttractionParams()
: Radius(KAI_ATTRACTION_DEFAULT_RADIUS)
, StandRadius(KAI_ATTRACTION_DEFAULT_STAND_RADIUS)
, Capacity(KAI_ATTRACTION_DEFAULT_CAPACITY)
, DurationTicks(KAI_ATTRACTION_DEFAULT_DURATION_TICKS)
, WatchTicks(KAI_ATTRACTION_DEFAULT_WATCH_TICKS)
, CooldownTicks(KAI_ATTRACTION_DEFAULT_COOLDOWN_TICKS)
, AssignIntervalTicks(KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS)
{
}

CKaiAttractionManager::CKaiAttractionManager()
{
}

size_t CKaiAttractionManager::viewerIndex(uint32 alias) const
{
	for (size_t i = 0; i < _Viewers.size(); ++i)
	{
		if (_Viewers[i].Alias == alias)
			return i;
	}
	return _Viewers.size();
}

bool CKaiAttractionManager::isWatching(uint32 alias) const
{
	return viewerIndex(alias) < _Viewers.size();
}

bool CKaiAttractionManager::isOnCooldown(uint32 alias, uint64 nowTick) const
{
	std::map<uint32, uint64>::const_iterator it = _CooldownUntil.find(alias);
	if (it == _CooldownUntil.end())
		return false;
	return nowTick < it->second;
}

bool CKaiAttractionManager::startEvent(uint32 eventId, double x, double y, const SKaiAttractionParams &params, uint64 nowTick)
{
	if (eventId == 0)
		return false;
	if (params.Capacity == 0 || params.Capacity > KAI_ATTRACTION_MAX_CAPACITY)
		return false;
	if (params.Radius <= 0.0 || params.StandRadius < 0.0)
		return false;
	if (params.DurationTicks == 0 || params.WatchTicks == 0)
		return false;
	if (_Events.find(eventId) != _Events.end())
		return false;
	if (_Events.size() >= KAI_ATTRACTION_MAX_ACTIVE_EVENTS)
		return false;

	// The viewing spots of an event live in their own freepoint cell, keyed
	// by the event id, so the event is the only user of that cell.
	for (uint32 spot = 1; spot <= params.Capacity; ++spot)
		_Spots.addSpot(eventId, spot); // spots left from an earlier event of the same id stay valid

	SKaiAttractionEvent event;
	event.EventId = eventId;
	event.X = x;
	event.Y = y;
	event.Radius = params.Radius;
	event.StandRadius = params.StandRadius;
	event.Capacity = params.Capacity;
	event.ViewerCount = 0;
	event.StartTick = nowTick;
	event.EndTick = nowTick + params.DurationTicks;
	event.WatchTicks = params.WatchTicks;
	event.CooldownTicks = params.CooldownTicks;
	event.NextAssignTick = nowTick;
	event.AssignIntervalTicks = params.AssignIntervalTicks > 0 ? params.AssignIntervalTicks : 1;
	_Events[eventId] = event;
	return true;
}

bool CKaiAttractionManager::releaseViewerAt(size_t index, uint64 nowTick, std::vector<SKaiAttractionRelease> &released, bool applyCooldown)
{
	if (index >= _Viewers.size())
		return false;

	const SKaiAttractionViewer viewer = _Viewers[index];
	_Spots.release(viewer.EventId, viewer.SpotId, viewer.Alias, nowTick, 0);

	SKaiAttractionRelease release;
	release.Alias = viewer.Alias;
	release.EventId = viewer.EventId;
	release.SpotId = viewer.SpotId;
	released.push_back(release);

	if (applyCooldown && viewer.CooldownTicks > 0)
		_CooldownUntil[viewer.Alias] = nowTick + viewer.CooldownTicks;

	std::map<uint32, SKaiAttractionEvent>::iterator event = _Events.find(viewer.EventId);
	if (event != _Events.end() && event->second.ViewerCount > 0)
		--event->second.ViewerCount;

	_Viewers.erase(_Viewers.begin() + index);
	return true;
}

bool CKaiAttractionManager::endEvent(uint32 eventId, uint64 nowTick, std::vector<SKaiAttractionRelease> &released)
{
	std::map<uint32, SKaiAttractionEvent>::iterator event = _Events.find(eventId);
	if (event == _Events.end())
		return false;

	for (size_t i = 0; i < _Viewers.size(); )
	{
		if (_Viewers[i].EventId == eventId)
			releaseViewerAt(i, nowTick, released, true); // erases index i, next viewer shifts in
		else
			++i;
	}
	_Events.erase(eventId);
	return true;
}

bool CKaiAttractionManager::hasEvent(uint32 eventId) const
{
	return _Events.find(eventId) != _Events.end();
}

bool CKaiAttractionManager::update(uint64 nowTick, std::vector<SKaiAttractionRelease> &released)
{
	bool changed = false;

	// Release viewers whose own watch ended, or whose event ended (or was
	// removed externally). releaseViewerAt erases index i, so the next
	// viewer shifts into i and must be checked again without advancing.
	for (size_t i = 0; i < _Viewers.size(); )
	{
		const SKaiAttractionViewer &viewer = _Viewers[i];
		std::map<uint32, SKaiAttractionEvent>::const_iterator event = _Events.find(viewer.EventId);
		if (event == _Events.end() || nowTick >= viewer.WatchUntilTick || nowTick >= event->second.EndTick)
		{
			releaseViewerAt(i, nowTick, released, true);
			changed = true;
		}
		else
		{
			++i;
		}
	}

	for (std::map<uint32, SKaiAttractionEvent>::iterator it = _Events.begin(); it != _Events.end(); )
	{
		if (nowTick >= it->second.EndTick)
		{
			_Events.erase(it++);
			changed = true;
		}
		else
		{
			++it;
		}
	}

	for (std::map<uint32, uint64>::iterator it = _CooldownUntil.begin(); it != _CooldownUntil.end(); )
	{
		if (nowTick >= it->second)
			_CooldownUntil.erase(it++);
		else
			++it;
	}

	return changed;
}

bool CKaiAttractionManager::wantsViewers(uint64 nowTick) const
{
	for (std::map<uint32, SKaiAttractionEvent>::const_iterator it = _Events.begin(); it != _Events.end(); ++it)
	{
		const SKaiAttractionEvent &event = it->second;
		if (event.ViewerCount >= event.Capacity)
			continue;
		if (nowTick >= event.EndTick)
			continue;
		if (nowTick < event.NextAssignTick)
			continue;
		return true;
	}
	return false;
}

size_t CKaiAttractionManager::assignViewers(uint64 nowTick, const std::vector<SKaiAttractionCandidate> &candidates,
	std::vector<SKaiAttractionAssignment> &assigned)
{
	size_t total = 0;

	for (std::map<uint32, SKaiAttractionEvent>::iterator it = _Events.begin(); it != _Events.end(); ++it)
	{
		SKaiAttractionEvent &event = it->second;
		if (event.ViewerCount >= event.Capacity)
			continue;
		if (nowTick < event.NextAssignTick)
			continue;
		event.NextAssignTick = nowTick + (uint64)event.AssignIntervalTicks;

		// Rank the eligible candidates of this event: closest first, alias
		// as deterministic tie-break. No state is stored for the ranking.
		std::vector<SAttractionRank> ranked;
		const double radius2 = event.Radius * event.Radius;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			const SKaiAttractionCandidate &candidate = candidates[i];
			if (!candidate.Free || candidate.Alias == 0)
				continue;
			if (candidate.Alias == event.EventId)
				continue; // the source of the event never watches itself
			if (isWatching(candidate.Alias) || isOnCooldown(candidate.Alias, nowTick))
				continue;
			const double dx = candidate.X - event.X;
			const double dy = candidate.Y - event.Y;
			const double dist2 = dx * dx + dy * dy;
			if (dist2 > radius2)
				continue;
			SAttractionRank rank;
			rank.Index = i;
			rank.Dist2 = dist2;
			rank.Alias = candidate.Alias;
			ranked.push_back(rank);
		}
		std::sort(ranked.begin(), ranked.end(), attractionRankLess);

		for (size_t r = 0; r < ranked.size() && event.ViewerCount < event.Capacity; ++r)
		{
			const SKaiAttractionCandidate &candidate = candidates[ranked[r].Index];
			if (isWatching(candidate.Alias) || isOnCooldown(candidate.Alias, nowTick))
				continue;
			if (nowTick >= event.EndTick)
				continue;

			uint32 spotId = 0;
			if (!_Spots.findFreeSpot(event.EventId, candidate.Alias, nowTick, spotId))
				continue;
			// A cell can keep spots of an earlier event with the same id and
			// a higher capacity; only this event's own spots may be used.
			if (spotId > event.Capacity)
				continue;

			uint64 watch = event.WatchTicks;
			const uint64 remaining = event.EndTick - nowTick;
			if (watch > remaining)
				watch = remaining;
			if (watch == 0)
				continue;
			const uint64 watchUntil = nowTick + watch;
			const uint64 lease64 = watch + (uint64)KAI_ATTRACTION_LEASE_MARGIN_TICKS;
			const uint32 lease = lease64 > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32)lease64;
			const KAI_FREEPOINT::EKaiClaimResult claim = _Spots.claim(event.EventId, spotId, candidate.Alias, nowTick, lease, 0);
			if (claim != KAI_FREEPOINT::KAI_CLAIM_OK && claim != KAI_FREEPOINT::KAI_CLAIM_RENEWED)
				continue;

			const double angle = (2.0 * KAI_ATTRACTION_PI * (double)(spotId - 1)) / (double)event.Capacity;
			const double targetX = event.X + cos(angle) * event.StandRadius;
			const double targetY = event.Y + sin(angle) * event.StandRadius;

			SKaiAttractionViewer viewer;
			viewer.Alias = candidate.Alias;
			viewer.EventId = event.EventId;
			viewer.SpotId = spotId;
			viewer.WatchUntilTick = watchUntil;
			viewer.CooldownTicks = event.CooldownTicks;
			viewer.TargetX = targetX;
			viewer.TargetY = targetY;
			viewer.EventX = event.X;
			viewer.EventY = event.Y;
			_Viewers.push_back(viewer);
			++event.ViewerCount;
			++total;

			SKaiAttractionAssignment assignment;
			assignment.Alias = candidate.Alias;
			assignment.EventId = event.EventId;
			assignment.SpotId = spotId;
			assignment.TargetX = targetX;
			assignment.TargetY = targetY;
			assignment.EventX = event.X;
			assignment.EventY = event.Y;
			assignment.WatchUntilTick = watchUntil;
			assigned.push_back(assignment);
		}
	}

	return total;
}

bool CKaiAttractionManager::releaseViewer(uint32 alias, uint64 nowTick, std::vector<SKaiAttractionRelease> &released, bool applyCooldown)
{
	const size_t index = viewerIndex(alias);
	if (index >= _Viewers.size())
		return false;
	return releaseViewerAt(index, nowTick, released, applyCooldown);
}

bool CKaiAttractionManager::removeNpc(uint32 alias, uint64 nowTick, std::vector<SKaiAttractionRelease> &released)
{
	return releaseViewer(alias, nowTick, released, true);
}

const SKaiAttractionEvent *CKaiAttractionManager::findEvent(uint32 eventId) const
{
	std::map<uint32, SKaiAttractionEvent>::const_iterator it = _Events.find(eventId);
	if (it == _Events.end())
		return NULL;
	return &it->second;
}

bool CKaiAttractionManager::viewerOf(uint32 alias, SKaiAttractionViewer &out) const
{
	const size_t index = viewerIndex(alias);
	if (index >= _Viewers.size())
		return false;
	out = _Viewers[index];
	return true;
}

void CKaiAttractionManager::clear()
{
	_Events.clear();
	_Viewers.clear();
	_CooldownUntil.clear();
	_Spots = KAI_FREEPOINT::CKaiFreepoints();
}

} // namespace KAI_ATTRACTION
