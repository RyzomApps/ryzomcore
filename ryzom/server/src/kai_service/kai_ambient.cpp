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

#include "kai_ambient.h"

#include "ai.h"
#include "ai_bot.h"
#include "ai_group.h"
#include "ai_instance.h"

#include "game_share/chat_group.h"
#include "game_share/send_chat.h"
#include "game_share/string_manager_sender.h"

using namespace std;
using namespace NLMISC;

// Pool file for ambient chatter. Empty (default): chatter stays off.
CVariable<string> KaiAmbientFile("kai", "KaiAmbientFile",
    "Phrase pool file for ambient chatter (routine activity;phraseId;say|shout|emot). Empty: no chatter.",
    "", 0, true);

namespace KAI_AMBIENT {

size_t SKaiAmbientPool::entryCount() const
{
	size_t total = 0;
	for (uint8 a = 0; a < KAI_SCHEDULE::KAI_ACT_COUNT; ++a)
		total += Entries[a].size();
	return total;
}

const vector<SAmbientEntry> &SKaiAmbientPool::entries(uint8 activity) const
{
	static vector<SAmbientEntry> empty;
	if (activity >= KAI_SCHEDULE::KAI_ACT_COUNT)
		return empty;
	return Entries[activity];
}

static bool validPhraseId(const string &name)
{
	if (name.empty() || name.size() > 64)
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == ':';
		if (!ok)
			return false;
	}
	return true;
}

static string trimField(string field)
{
	size_t begin = field.find_first_not_of(" \t");
	if (begin == string::npos)
		return "";
	size_t end = field.find_last_not_of(" \t");
	return field.substr(begin, end - begin + 1);
}

static string lineError(const string &sourceName, size_t lineNumber, const string &message)
{
	if (sourceName.empty())
		return "line " + toString(lineNumber) + ": " + message;
	return sourceName + ":" + toString(lineNumber) + ": " + message;
}

bool parsePool(const string &text, const string &sourceName, SKaiAmbientPool &out, string &error)
{
	out = SKaiAmbientPool();

	size_t lineNumber = 0;
	size_t pos = 0;
	while (pos < text.size())
	{
		++lineNumber;
		size_t lineEnd = text.find('\n', pos);
		string line = text.substr(pos, lineEnd == string::npos ? string::npos : lineEnd - pos);
		pos = lineEnd == string::npos ? text.size() : lineEnd + 1;
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);

		const size_t comment = line.find('#');
		if (comment != string::npos)
			line.erase(comment);
		if (trimField(line).empty())
			continue;

		vector<string> fields;
		size_t fieldPos = 0;
		while (true)
		{
			size_t sep = line.find(';', fieldPos);
			fields.push_back(trimField(line.substr(fieldPos, sep == string::npos ? string::npos : sep - fieldPos)));
			if (sep == string::npos)
				break;
			fieldPos = sep + 1;
		}
		if (fields.size() != 3)
		{
			error = lineError(sourceName, lineNumber, "expected 3 fields 'activity;phraseId;mode'");
			return false;
		}

		uint8 activity;
		if (!KAI_SCHEDULE::activityFromName(fields[0], activity))
		{
			error = lineError(sourceName, lineNumber, "invalid activity '" + fields[0] + "'");
			return false;
		}
		if (activity == KAI_SCHEDULE::KAI_ACT_SLEEP)
		{
			error = lineError(sourceName, lineNumber, "no chatter entries for 'sleep'");
			return false;
		}
		if (!validPhraseId(fields[1]))
		{
			error = lineError(sourceName, lineNumber, "invalid phrase identifier '" + fields[1] + "'");
			return false;
		}
		uint8 mode;
		if (fields[2] == "say")
			mode = KAI_AMB_SAY;
		else if (fields[2] == "shout")
			mode = KAI_AMB_SHOUT;
		else if (fields[2] == "emot")
			mode = KAI_AMB_EMOTE;
		else
		{
			error = lineError(sourceName, lineNumber, "invalid mode '" + fields[2] + "' (expected say|shout|emot)");
			return false;
		}

		SAmbientEntry entry;
		entry.Activity = activity;
		entry.PhraseId = fields[1];
		entry.Mode = mode;
		out.Entries[activity].push_back(entry);
	}

	if (out.entryCount() == 0)
	{
		error = lineError(sourceName, lineNumber, "pool is empty");
		return false;
	}
	return true;
}

bool loadPoolFile(const string &path, SKaiAmbientPool &out, string &error)
{
	FILE *fp = fopen(path.c_str(), "rb");
	if (fp == NULL)
	{
		error = "cannot open ambient pool '" + path + "'";
		return false;
	}
	string text;
	char buf[4096];
	size_t read;
	while ((read = fread(buf, 1, sizeof(buf), fp)) > 0)
		text.append(buf, read);
	fclose(fp);

	return parsePool(text, path, out, error);
}

// The pool is read once from KaiAmbientFile and shared by all instances.
static SKaiAmbientPool _GlobalPool;
static bool _PoolLoaded = false;

CKaiAmbient::CKaiAmbient()
{
	_Timer.set(0);
}

const SKaiAmbientPool &CKaiAmbient::pool() const
{
	if (!_PoolLoaded)
	{
		_PoolLoaded = true;
		const string file = KaiAmbientFile.get();
		if (!file.empty())
		{
			string error;
			if (loadPoolFile(file, _GlobalPool, error))
				nlinfo("KAI ambient: pool '%s' loaded, %u entries", file.c_str(), (uint32)_GlobalPool.entryCount());
			else
				nlwarning("KAI ambient: pool not loaded - %s", error.c_str());
		}
	}
	return _GlobalPool;
}

bool CKaiAmbient::enabled() const
{
	return pool().entryCount() > 0;
}

void CKaiAmbient::attachNpc(uint32 alias, const KAI_SCHEDULE::SKaiSchedule *schedule)
{
	SNpc npc;
	npc.Alias = alias;
	npc.Schedule = schedule;
	_Npcs[alias] = npc;
}

void CKaiAmbient::detachNpc(uint32 alias)
{
	_Npcs.erase(alias);
}

void CKaiAmbient::update(CAIInstance &instance, uint64 nowRyzomTick)
{
	if (!EGSHasMirrorReady || !enabled())
		return;
	if (!_Npcs.empty() && !_Timer.test())
		return;
	_Timer.set(KAI_AMBIENT_MIN_INTERVAL_TICKS + CAIS::rand32(KAI_AMBIENT_MAX_INTERVAL_TICKS - KAI_AMBIENT_MIN_INTERVAL_TICKS));
	if (_Npcs.empty())
		return;

	const uint32 ryzomDay = KAI_SCHEDULE::ryzomDayOfTick(nowRyzomTick);
	const uint16 minuteOfDay = KAI_SCHEDULE::ryzomMinuteOfTick(nowRyzomTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(ryzomDay);

	// Pick an NPC at random, walk on when its slot has no pool entries.
	const size_t count = _Npcs.size();
	size_t index = CAIS::rand32((uint32)count);
	const size_t tries = count < 8 ? count : 8;
	for (size_t t = 0; t < tries; ++t)
	{
		std::map<uint32, SNpc>::const_iterator it = _Npcs.begin();
		for (size_t i = 0; i < index; ++i)
			++it;
		index = (index + 1) % count;
		if (chatterFor(it->second, instance, ryzomDay, minuteOfDay, dayType))
			return;
	}
}

bool CKaiAmbient::chatterFor(const SNpc &npc, CAIInstance &instance, uint32 ryzomDay, uint16 minuteOfDay, uint8 dayType)
{
	size_t rowIndex;
	if (!KAI_SCHEDULE::findSlotRow(*npc.Schedule, minuteOfDay, dayType, rowIndex))
		return false; // gap
	const KAI_SCHEDULE::SKaiSlotRow &firstRow = npc.Schedule->Rows[rowIndex];
	size_t pickedRow;
	if (!KAI_SCHEDULE::pickSlotVariant(*npc.Schedule, npc.Alias, ryzomDay, firstRow.From, firstRow.To, dayType, pickedRow))
		return false;
	const KAI_SCHEDULE::SKaiSlotRow &row = npc.Schedule->Rows[pickedRow];
	if (row.Activity == KAI_SCHEDULE::KAI_ACT_SLEEP)
		return false;

	const vector<SAmbientEntry> &entries = pool().entries(row.Activity);
	if (entries.empty())
		return false;

	CGroup *grp = instance.findGroup(npc.Alias);
	if (grp == NULL || !grp->isSpawned() || grp->bots().isEmpty())
		return false;
	const CBot *bot = grp->getBot(0);
	if (bot == NULL || !bot->isSpawned())
		return false;
	CSpawnBot *spawn = bot->getSpawnObj();
	if (spawn == NULL || !spawn->isAlive())
		return false;

	const SAmbientEntry &entry = entries[CAIS::rand32((uint32)entries.size())];
	if (entry.Mode == KAI_AMB_EMOTE)
	{
		STRING_MANAGER::sendCustomEmoteTextToClientAudience(spawn->dataSetRow(),
		    std::vector<NLMISC::CEntityId>(), entry.PhraseId.c_str(), std::vector<STRING_MANAGER::TParam>());
		nlinfo("KAI ambient: emote '%s' on group alias %u (%s)", entry.PhraseId.c_str(), npc.Alias,
		    KAI_SCHEDULE::activityName(row.Activity));
	}
	else
	{
		npcChatToChannel(spawn->dataSetRow(),
		    CChatGroup::stringToGroupType(entry.Mode == KAI_AMB_SHOUT ? "shout" : "say"),
		    entry.PhraseId);
		nlinfo("KAI ambient: %s '%s' on group alias %u (%s)",
		    entry.Mode == KAI_AMB_SHOUT ? "shout" : "say", entry.PhraseId.c_str(), npc.Alias,
		    KAI_SCHEDULE::activityName(row.Activity));
	}
	return true;
}

} // namespace KAI_AMBIENT
