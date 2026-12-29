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
#include "kai_relations.h"

#include <algorithm>
#include <cstdlib>
#include <set>

using namespace std;
using namespace NLMISC;

namespace KAI_RELATIONS
{

// cfg channel: read at service init; empty keeps the module off.
CVariable<std::string> KaiRelationsFile("kai_relations", "KaiRelationsFile",
	"Relation table file for NPC-to-NPC relations (NPC-102). Empty: relations off, every pair neutral.",
	"", 0, true);

bool enabled()
{
	return !KaiRelationsFile.getValue().empty();
}

namespace
{

std::string trim(const std::string &line)
{
	size_t begin = 0;
	size_t end = line.size();
	while (begin < end && (line[begin] == ' ' || line[begin] == '\t' || line[begin] == '\r'))
		++begin;
	while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
		--end;
	return line.substr(begin, end - begin);
}

// Split on ';' into exactly maxFields parts.
bool splitFields(const std::string &line, size_t maxFields, std::vector<std::string> &fields)
{
	fields.clear();
	size_t pos = 0;
	for (size_t i = 0; i < maxFields - 1; ++i)
	{
		size_t next = line.find(';', pos);
		if (next == std::string::npos)
			return false;
		fields.push_back(line.substr(pos, next - pos));
		pos = next + 1;
	}
	fields.push_back(line.substr(pos));
	return fields.size() == maxFields;
}

// Alias name or `*` template prefix: [A-Za-z0-9_.:-], max 64 chars. The `*`
// is allowed only as the last character and only once.
bool parseNameField(const std::string &field, std::string &name, bool &prefix)
{
	prefix = false;
	if (field.empty())
		return false;
	if (field[field.size() - 1] == '*')
	{
		prefix = true;
		name = field.substr(0, field.size() - 1);
	}
	else
	{
		name = field;
	}
	if (name.empty() || name.size() > KAI_RELATIONS_MAX_NAME)
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
			|| c == '_' || c == '.' || c == ':' || c == '-';
		if (!ok)
			return false;
	}
	return true;
}

bool parseRelationField(const std::string &field, ERelation &relation)
{
	if (field == "friend")
		relation = Friend;
	else if (field == "rival")
		relation = Rival;
	else if (field == "family")
		relation = Family;
	else if (field == "colleague")
		relation = Colleague;
	else
		return false;
	return true;
}

// Absent alias pair key: sorted so the row order does not matter.
std::pair<std::string, std::string> canonicalKey(const std::string &a, const std::string &b)
{
	return a <= b ? std::make_pair(a, b) : std::make_pair(b, a);
}

} // anonymous namespace

bool parseRelations(const std::string &text, const std::string &file, std::vector<SKaiRelationRow> &rows, std::string &error)
{
	rows.clear();
	std::set<std::pair<std::string, std::string> > keys;
	size_t lineNumber = 0;
	bool ok = true;
	size_t pos = 0;
	while (pos <= text.size() && ok)
	{
		size_t nl = text.find('\n', pos);
		std::string line = nl == std::string::npos ? text.substr(pos) : text.substr(pos, nl - pos);
		pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
		++lineNumber;
		line = trim(line);
		if (line.empty() || line[0] == '#')
			continue;
		if (rows.size() >= KAI_RELATIONS_MAX_ROWS)
		{
			error = file + ":" + toString(lineNumber) + ": more than " + toString((uint32)KAI_RELATIONS_MAX_ROWS) + " rows";
			ok = false;
			break;
		}
		std::vector<std::string> fields;
		if (!splitFields(line, 3, fields))
		{
			error = file + ":" + toString(lineNumber) + ": expected name_a ; name_b ; friend|rival|family|colleague";
			ok = false;
			break;
		}
		SKaiRelationRow row;
		if (!parseNameField(trim(fields[0]), row.NameA, row.PrefixA))
		{
			error = file + ":" + toString(lineNumber) + ": bad alias name in first field";
			ok = false;
			break;
		}
		if (!parseNameField(trim(fields[1]), row.NameB, row.PrefixB))
		{
			error = file + ":" + toString(lineNumber) + ": bad alias name in second field";
			ok = false;
			break;
		}
		if (!parseRelationField(trim(fields[2]), row.Relation))
		{
			error = file + ":" + toString(lineNumber) + ": relation must be friend, rival, family or colleague";
			ok = false;
			break;
		}
		// Two exact rows for the same pair would contradict each other. A
		// template row can overlap an exact row: the exact row wins on lookup.
		if (!row.PrefixA && !row.PrefixB)
		{
			if (!keys.insert(canonicalKey(row.NameA, row.NameB)).second)
			{
				error = file + ":" + toString(lineNumber) + ": duplicate pair";
				ok = false;
				break;
			}
		}
		rows.push_back(row);
	}
	if (!ok)
		rows.clear();
	return ok;
}

bool CKaiRelations::load(const std::string &text, const std::string &file, std::string &error)
{
	std::vector<SKaiRelationRow> rows;
	if (!parseRelations(text, file, rows, error))
		return false;
	for (size_t i = 0; i < rows.size(); ++i)
		addRow(rows[i]);
	return true;
}

void CKaiRelations::addRow(const SKaiRelationRow &row)
{
	if (row.PrefixA || row.PrefixB)
	{
		_Templates.push_back(row);
		return;
	}
	_Exact[canonicalKey(row.NameA, row.NameB)] = row.Relation;
}

void CKaiRelations::clear()
{
	_Exact.clear();
	_Templates.clear();
}

int CKaiRelations::rank(ERelation relation)
{
	switch (relation)
	{
		case Friend:
			return 4;
		case Family:
			return 3;
		case Colleague:
			return 2;
		case Rival:
			return 0;
		default:
			return 1;
		}
}

bool CKaiRelations::matches(const std::string &field, bool prefix, const std::string &name)
{
	if (prefix)
		return name.size() >= field.size() && name.compare(0, field.size(), field) == 0;
	return name == field;
}

ERelation CKaiRelations::relation(const std::string &nameA, const std::string &nameB) const
{
	if (nameA.empty() || nameB.empty())
		return Neutral;
	std::map<std::pair<std::string, std::string>, ERelation>::const_iterator it = _Exact.find(canonicalKey(nameA, nameB));
	if (it != _Exact.end())
		return it->second;
	for (size_t i = 0; i < _Templates.size(); ++i)
	{
		const SKaiRelationRow &row = _Templates[i];
		if ((matches(row.NameA, row.PrefixA, nameA) && matches(row.NameB, row.PrefixB, nameB))
			|| (matches(row.NameA, row.PrefixA, nameB) && matches(row.NameB, row.PrefixB, nameA)))
			return row.Relation;
	}
	return Neutral;
}

ERelation CKaiRelations::relationAlias(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const
{
	if (aliasA == aliasB || lookup == NULL)
		return Neutral;
	const char *nameA = lookup(aliasA);
	const char *nameB = lookup(aliasB);
	if (nameA == NULL || nameB == NULL)
		return Neutral;
	return relation(std::string(nameA), std::string(nameB));
}

bool CKaiRelations::isFriend(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const
{
	return relationAlias(aliasA, aliasB, lookup) == Friend;
}

bool CKaiRelations::isRival(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const
{
	return relationAlias(aliasA, aliasB, lookup) == Rival;
}

uint32 CKaiRelations::preferredPartner(uint32 alias, const std::vector<uint32> &candidates, AliasNameLookup lookup) const
{
	uint32 best = 0;
	int bestRank = 1; // Neutral: not preferred
	for (size_t i = 0; i < candidates.size(); ++i)
	{
		const uint32 candidate = candidates[i];
		if (candidate == alias)
			continue;
		const int r = rank(relationAlias(alias, candidate, lookup));
		if (r > bestRank)
		{
			bestRank = r;
			best = candidate;
			if (bestRank == 4)
				break;
		}
	}
	return best;
}

const char *CKaiRelations::barkPoolKey(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const
{
	switch (relationAlias(aliasA, aliasB, lookup))
	{
		case Friend:
			return "friend";
		case Family:
			return "family";
		case Colleague:
			return "colleague";
		case Rival:
			return "rival";
		default:
			return NULL;
		}
}

std::vector<KAI_GOSSIP::SGossipEntry> CKaiRelations::rumorsForPartner(const KAI_GOSSIP::CKaiGossip &gossip, uint32 alias, uint32 partner, uint64 nowTick, AliasNameLookup lookup) const
{
	std::vector<KAI_GOSSIP::SGossipEntry> rumors = gossip.collectRumors(nowTick);
	if (relationAlias(alias, partner, lookup) == Friend)
	{
		// A friend is told what matters most first; ties keep the gossip order.
		std::stable_sort(rumors.begin(), rumors.end(), [](const KAI_GOSSIP::SGossipEntry &a, const KAI_GOSSIP::SGossipEntry &b)
		{
			return std::abs(a.Score) > std::abs(b.Score);
		});
	}
	return rumors;
}

uint32 CKaiRelations::startSceneForAlias(KAI_SCENE::CKaiScenes &scenes, uint32 alias, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick, KAI_SCENE::SceneCallback callback, AliasNameLookup lookup) const
{
	struct SCandidate
	{
		uint32 SceneId;
		int Rank;
	};
	std::vector<SCandidate> candidates;
	for (uint32 sceneId = 1; sceneId <= (uint32)scenes.sceneCount(); ++sceneId)
	{
		const KAI_SCENE::SKaiSceneDef &def = scenes.sceneDef(sceneId);
		bool contains = false;
		int rank = 0; // no partner listed: below Neutral, tried last
		for (size_t i = 0; i < def.Participants.size(); ++i)
		{
			const uint32 participant = def.Participants[i];
			if (participant == alias)
			{
				contains = true;
				continue;
			}
			const int r = this->rank(relationAlias(alias, participant, lookup));
			if (r > rank)
				rank = r;
		}
		if (!contains)
			continue;
		SCandidate candidate;
		candidate.SceneId = sceneId;
		candidate.Rank = rank;
		candidates.push_back(candidate);
	}
	std::stable_sort(candidates.begin(), candidates.end(), [](const SCandidate &a, const SCandidate &b)
	{
		return a.Rank > b.Rank;
	});
	for (size_t i = 0; i < candidates.size(); ++i)
	{
		const uint32 sceneId = candidates[i].SceneId;
		if (scenes.isActive(sceneId))
			continue;
		if (scenes.startScene(sceneId, cellId, spots, nowTick, callback))
			return sceneId;
	}
	return 0;
}

} // namespace KAI_RELATIONS
