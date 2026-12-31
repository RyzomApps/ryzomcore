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

#include "kai_ambient.h"

#include "ai.h"
#include "ai_bot.h"
#include "ai_grp.h"
#include "ai_instance.h"
#include "kai_data_file.h"
#include "kai_emote.h"
#include "kai_emote_runtime.h"

#include "game_share/chat_group.h"
#include "game_share/send_chat.h"
#include "game_share/string_manager_sender.h"
#include "game_share/synchronised_message.h"

#include "nel/misc/ucstring.h"

using namespace std;
using namespace NLMISC;

// Pool file for ambient chatter. Empty (default): chatter stays off.
CVariable<string> KaiAmbientFile("kai", "KaiAmbientFile",
    "Phrase pool file for ambient chatter (routine activity;phraseId;say|shout|emot; txt= optional). Empty: no chatter.",
    "", 0, true);

// NPC-130: optional anim= catalog animation on an ambient entry, played after
// the line/shout/emot text. Off by default, parsing and validation stay on.
CVariable<bool> KaiAmbientAnimations("kai", "KaiAmbientAnimations",
    "KAI: play anim= catalog animations on ambient chatter (NPC-130). Off by default.",
    false, 0, true);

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

static bool validPhraseTxt(const string &text)
{
	if (text.empty() || text.size() > 200)
		return false;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		// printable ASCII; ';' would split the line, '[' ']' would break the SET_PHRASE content grammar
		if (c < ' ' || c > '~' || c == ';' || c == '[' || c == ']')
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

static bool validRoleName(const string &name)
{
	if (name.empty() || name.size() > 32)
		return false;
	for (size_t i = 0; i < name.size(); ++i)
	{
		const char c = name[i];
		const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
		if (!ok)
			return false;
	}
	return true;
}

static bool parseMinuteField(const string &field, uint16 &out, uint16 max)
{
	if (field.empty() || field.size() > 4)
		return false;
	uint16 value = 0;
	for (size_t i = 0; i < field.size(); ++i)
	{
		if (field[i] < '0' || field[i] > '9')
			return false;
		value = value * 10 + (uint16)(field[i] - '0');
	}
	if (value > max)
		return false;
	out = value;
	return true;
}

uint8 seasonOfRyzomDay(uint32 ryzomDay)
{
	// Four seasons of KAI_AMBIENT_SEASON_LENGTH_DAYS days, day 0 is spring.
	const uint32 cycleDays = KAI_AMBIENT_SEASON_LENGTH_DAYS * (KAI_AMB_SEASON_COUNT - 1);
	return (uint8)(KAI_AMB_SPRING + (ryzomDay % cycleDays) / KAI_AMBIENT_SEASON_LENGTH_DAYS);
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
		if (fields.size() < 3)
		{
			error = lineError(sourceName, lineNumber, "expected 'activity;phraseId;mode' and optional condition tokens");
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
		entry.WinStart = 0;
		entry.WinEnd = KAI_SCHEDULE::KAI_MINUTES_PER_DAY;
		entry.DayType = KAI_SCHEDULE::KAI_DAY_ANY;
		entry.Season = KAI_AMB_SEASON_ANY;
		entry.Priority = 0;

		// Optional condition tokens after the mode.
		bool seenRole = false;
		bool seenWin = false;
		bool seenDay = false;
		bool seenSeason = false;
		bool seenPrio = false;
		bool seenAnim = false;
		bool seenTxt = false;
		for (size_t f = 3; f < fields.size(); ++f)
		{
			const string &token = fields[f];
			const size_t eq = token.find('=');
			if (eq == string::npos)
			{
				error = lineError(sourceName, lineNumber, "condition token needs key=value ('" + token + "')");
				return false;
			}
			const string key = token.substr(0, eq);
			const string value = token.substr(eq + 1);
			if (key == "role")
			{
				if (seenRole || !validRoleName(value))
				{
					error = lineError(sourceName, lineNumber, "invalid or repeated role '" + value + "'");
					return false;
				}
				entry.Role = value;
				seenRole = true;
			}
			else if (key == "win")
			{
				const size_t dash = value.find('-');
				uint16 start;
				uint16 end;
				if (seenWin || dash == string::npos || !parseMinuteField(value.substr(0, dash), start, KAI_SCHEDULE::KAI_MINUTES_PER_DAY - 1) || !parseMinuteField(value.substr(dash + 1), end, KAI_SCHEDULE::KAI_MINUTES_PER_DAY) || start >= end)
				{
					error = lineError(sourceName, lineNumber, "invalid or repeated win '<start>-<end>' (0..1439, start < end)");
					return false;
				}
				entry.WinStart = start;
				entry.WinEnd = end;
				seenWin = true;
			}
			else if (key == "day")
			{
				if (seenDay)
				{
					error = lineError(sourceName, lineNumber, "repeated day token");
					return false;
				}
				if (value == "any")
					entry.DayType = KAI_SCHEDULE::KAI_DAY_ANY;
				else if (value == "workday")
					entry.DayType = KAI_SCHEDULE::KAI_DAY_WORKDAY;
				else if (value == "festival")
					entry.DayType = KAI_SCHEDULE::KAI_DAY_FESTIVAL;
				else
				{
					error = lineError(sourceName, lineNumber, "invalid day '" + value + "' (expected any|workday|festival)");
					return false;
				}
				seenDay = true;
			}
			else if (key == "season")
			{
				if (seenSeason)
				{
					error = lineError(sourceName, lineNumber, "repeated season token");
					return false;
				}
				if (value == "any")
					entry.Season = KAI_AMB_SEASON_ANY;
				else if (value == "spring")
					entry.Season = KAI_AMB_SPRING;
				else if (value == "summer")
					entry.Season = KAI_AMB_SUMMER;
				else if (value == "autumn")
					entry.Season = KAI_AMB_AUTUMN;
				else if (value == "winter")
					entry.Season = KAI_AMB_WINTER;
				else
				{
					error = lineError(sourceName, lineNumber, "invalid season '" + value + "' (expected any|spring|summer|autumn|winter)");
					return false;
				}
				seenSeason = true;
			}
			else if (key == "prio")
			{
				uint16 priority = 0;
				if (seenPrio || !parseMinuteField(value, priority, KAI_AMBIENT_MAX_PRIORITY))
				{
					error = lineError(sourceName, lineNumber, "invalid or repeated prio '0..100'");
					return false;
				}
				entry.Priority = (uint8)priority;
				seenPrio = true;
			}
			else if (key == "anim")
			{
				if (seenAnim)
				{
					error = lineError(sourceName, lineNumber, "repeated anim token");
					return false;
				}
				if (!KAI_EMOTE::isValidEmote(value))
				{
					error = lineError(sourceName, lineNumber, "unknown animation emote '" + value + "'");
					return false;
				}
				entry.Anim = value;
				seenAnim = true;
			}
			else if (key == "txt")
			{
				if (seenTxt || !validPhraseTxt(value))
				{
					error = lineError(sourceName, lineNumber, "invalid or repeated txt literal (printable ASCII, no ';' '[' ']', max 200)");
					return false;
				}
				entry.Txt = value;
				seenTxt = true;
			}
			else
			{
				error = lineError(sourceName, lineNumber, "unknown condition token '" + key + "'");
				return false;
			}
		}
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
	string text;
	if (!KAI_DATAFILE::readDataFile(path, "ambient pool", text, error))
		return false;

	return parsePool(text, path, out, error);
}

void registerPoolPhrases(const SKaiAmbientPool &pool)
{
	uint32 sent = 0;
	for (uint8 a = 0; a < KAI_SCHEDULE::KAI_ACT_COUNT; ++a)
	{
		const vector<SAmbientEntry> &entries = pool.entries(a);
		for (size_t i = 0; i < entries.size(); ++i)
		{
			const SAmbientEntry &entry = entries[i];
			// Only an emot= line needs a phrase row: the client looks the custom
			// emote text up by phrase id. A say/shout txt= line goes out as a raw
			// sentence (npcChatToChannelSentence, the `say "..."` path of NPC-167),
			// so it registers nothing and survives an IOS restart.
			if (!needsPhraseRow(entry))
				continue;
			// same content grammar as the AIS setPhrase natives
			string content = entry.PhraseId + "(){[" + entry.Txt + "]}";
			ucstring ucContent;
			ucContent.fromUtf8(content);
			NLNET::CMessage msgout("SET_PHRASE");
			string phraseId = entry.PhraseId;
			msgout.serial(phraseId);
			msgout.serial(ucContent);
			sendMessageViaMirror("IOS", msgout);
			++sent;
		}
	}
	if (sent > 0)
		nlinfo("KAI ambient: registered %u emote pool phrases with IOS (txt=)", sent);
}

const SAmbientEntry *pickEntry(const SKaiAmbientPool &pool, uint8 activity, const SKaiAmbientContext &context, const std::string *lastPhraseId, uint32 randValue)
{
	const vector<SAmbientEntry> &entries = pool.entries(activity);
	const SAmbientEntry *best = NULL;
	size_t bestCount = 0;
	uint8 bestPriority = 0;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		const SAmbientEntry &entry = entries[i];
		if (!entry.Role.empty() && entry.Role != context.Role)
			continue;
		if (context.MinuteOfDay < entry.WinStart || context.MinuteOfDay >= entry.WinEnd)
			continue;
		if (entry.DayType != KAI_SCHEDULE::KAI_DAY_ANY && (entry.DayType & context.DayType) == 0)
			continue;
		if (entry.Season != KAI_AMB_SEASON_ANY && entry.Season != context.Season)
			continue;
		if (lastPhraseId != NULL && entry.PhraseId == *lastPhraseId)
			continue;
		if (best == NULL || entry.Priority > bestPriority)
		{
			best = &entry;
			bestCount = 1;
			bestPriority = entry.Priority;
			continue;
		}
		if (entry.Priority == bestPriority)
		{
			// Pick uniformly inside the highest tier (reservoir sampling).
			++bestCount;
			if (randValue % bestCount == 0)
				best = &entry;
		}
	}
	return best;
}

// The pool is read once from KaiAmbientFile and shared by all instances.
static SKaiAmbientPool _GlobalPool;
static bool _PoolLoaded = false;

CKaiAmbient::CKaiAmbient()
: _SpeechBusyCheck(NULL)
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
			{
				nlinfo("KAI ambient: pool '%s' loaded, %u entries", file.c_str(), (uint32)_GlobalPool.entryCount());
				registerPoolPhrases(_GlobalPool);
			}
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

void CKaiAmbient::attachNpc(uint32 alias, const KAI_SCHEDULE::SKaiSchedule *schedule, const string &role)
{
	for (size_t i = 0; i < _Npcs.size(); ++i)
	{
		if (_Npcs[i].Alias != alias)
			continue;
		_Npcs[i].Schedule = schedule;
		_Npcs[i].Role = role;
		return;
	}
	SNpc npc;
	npc.Alias = alias;
	npc.Schedule = schedule;
	npc.Role = role;
	_Npcs.push_back(npc);
}

void CKaiAmbient::detachNpc(uint32 alias)
{
	for (size_t i = 0; i < _Npcs.size(); ++i)
	{
		if (_Npcs[i].Alias != alias)
			continue;
		_Npcs[i] = _Npcs.back();
		_Npcs.pop_back();
		break;
	}
	_LastChatterTick.erase(alias);
	_LastPhrase.erase(alias);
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
	const uint8 season = seasonOfRyzomDay(ryzomDay);

	// Pick an NPC at random, walk on when its slot has no pool entries.
	const size_t count = _Npcs.size();
	size_t index = CAIS::rand32((uint32)count);
	const size_t tries = count < 8 ? count : 8;
	for (size_t t = 0; t < tries; ++t)
	{
		const SNpc &npc = _Npcs[index];
		index = (index + 1) % count;
		if (chatterFor(npc, instance, ryzomDay, minuteOfDay, dayType, season, nowRyzomTick))
			return;
	}
}

bool CKaiAmbient::chatterFor(const SNpc &npc, CAIInstance &instance, uint32 ryzomDay, uint16 minuteOfDay, uint8 dayType, uint8 season, uint64 nowRyzomTick)
{
	std::map<uint32, uint64>::const_iterator last = _LastChatterTick.find(npc.Alias);
	if (last != _LastChatterTick.end() && nowRyzomTick - last->second < KAI_AMBIENT_NPC_COOLDOWN_TICKS)
		return false;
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
	CSpawnBot *spawn = KAI_RUNTIME::firstLivingBot(grp);
	if (spawn == NULL)
		return false;

	// NPC-196: a group busy in a fight or in a panic danger response stays quiet:
	// its alarm call must not be buried under camp talk. Without an installed
	// check (no script runtime) the chatter runs as before.
	if (_SpeechBusyCheck != NULL && _SpeechBusyCheck(instance, npc.Alias))
		return false;

	// Conditions, priority and last-line memory.
	SKaiAmbientContext context;
	context.MinuteOfDay = minuteOfDay;
	context.DayType = dayType;
	context.Season = season;
	context.Role = npc.Role;
	const std::map<uint32, std::string>::const_iterator lastPhrase = _LastPhrase.find(npc.Alias);
	const SAmbientEntry *picked = pickEntry(pool(), row.Activity, context, lastPhrase == _LastPhrase.end() ? NULL : &lastPhrase->second, CAIS::rand32((uint32)entries.size()));
	if (picked == NULL)
		return false;
	const SAmbientEntry &entry = *picked;
	_LastChatterTick[npc.Alias] = nowRyzomTick;
	_LastPhrase[npc.Alias] = entry.PhraseId;
	if (entry.Mode == KAI_AMB_EMOTE)
	{
		STRING_MANAGER::sendCustomEmoteTextToClientAudience(spawn->dataSetRow(),
		    std::vector<NLMISC::CEntityId>(), entry.PhraseId.c_str(), std::vector<STRING_MANAGER::TParam>());
		nlinfo("KAI ambient: emote '%s' on group alias %u (%s)", entry.PhraseId.c_str(), npc.Alias,
		    KAI_SCHEDULE::activityName(row.Activity));
	}
	else
	{
		const CChatGroup::TGroupType mode =
			CChatGroup::stringToGroupType(entry.Mode == KAI_AMB_SHOUT ? "shout" : "say");
		if (!entry.Txt.empty())
		{
			// txt= literal: the raw sentence path the `say "..."` script action
			// uses (NPC-167). No phrase row, so the line is spoken even when the
			// pool was loaded long after IOS restarted.
			ucstring sentence;
			sentence.fromUtf8(entry.Txt);
			npcChatToChannelSentence(spawn->dataSetRow(), mode, sentence);
		}
		else
			npcChatToChannel(spawn->dataSetRow(), mode, entry.PhraseId);
		nlinfo("KAI ambient: %s '%s' on group alias %u (%s)",
		    entry.Mode == KAI_AMB_SHOUT ? "shout" : "say", entry.PhraseId.c_str(), npc.Alias,
		    KAI_SCHEDULE::activityName(row.Activity));
	}
	if (shouldPlayAmbientAnimation(entry, KaiAmbientAnimations.get())
		&& ambientAnimationAllowedForRole(npc.Role, row.Activity))
	{
		if (KAI_RUNTIME::sendGroupAnimationEmote(grp, entry.Anim, "ambient"))
			nlinfo("KAI ambient: animation '%s' on group alias %u (%s)", entry.Anim.c_str(), npc.Alias,
			    KAI_SCHEDULE::activityName(row.Activity));
	}
	return true;
}

} // namespace KAI_AMBIENT
