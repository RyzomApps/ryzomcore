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

#include "kai_hot_reload.h"

#include "nel/misc/variable.h"

#include <cstdio>

using namespace std;
using namespace NLMISC;

// Dev-only hot reload of KAI script files. Off by default.
CVariable<bool> KaiHotReload("kai", "KaiHotReload",
	"Dev: watch KAI script files and reload changed groups at the next state boundary. Off by default.",
	false, 0, true);

namespace KAI_HOT_RELOAD
{

CKaiHotReload::CKaiHotReload()
	: _NextPollTick(0), _PollScheduled(false)
{
}

bool CKaiHotReload::enabled() const
{
	return KaiHotReload.get();
}

bool CKaiHotReload::readFile(const string &path, SFileRead &out)
{
	out = SFileRead();
	FILE *fp = fopen(path.c_str(), "rb");
	if (fp == NULL)
	{
		out.Error = "cannot open '" + path + "'";
		return false;
	}

	string content;
	char buffer[4096];
	size_t read;
	while ((read = fread(buffer, 1, sizeof(buffer), fp)) > 0)
		content.append(buffer, read);
	const bool readError = ferror(fp) != 0;
	fclose(fp);
	if (readError)
	{
		out.Error = "cannot read '" + path + "'";
		return false;
	}

	out.Ok = true;
	out.Content = content;
	out.Hash = hashSource(content);
	return true;
}

uint64 CKaiHotReload::hashSource(const string &content)
{
	// FNV-1a, 64 bit: a content identity for change detection (no crypto use).
	uint64 hash = 1469598103934665603ULL;
	for (size_t i = 0; i < content.size(); ++i)
	{
		hash ^= (uint64)(unsigned char)content[i];
		hash *= 1099511628211ULL;
	}
	return hash;
}

bool CKaiHotReload::watchScript(uint32 instanceNumber, uint32 groupAlias, const string &groupName,
	const string &filePath, vector<KAI_SCRIPT::SDiagnostic> &diagnostics)
{
	diagnostics.clear();
	SFileRead file;
	if (!readFile(filePath, file))
	{
		diagnostics.push_back(KAI_SCRIPT::SDiagnostic(filePath, 1, 1, file.Error));
		return false;
	}

	const KAI_SCRIPT::SKaiCompileResult compiled = KAI_SCRIPT::compileScript(file.Content, filePath);
	diagnostics = compiled.Diagnostics; // NPC-111: warnings of an accepted file too
	if (!compiled.ok())
		return false;

	const SGroupKey key(instanceNumber, groupAlias);
	SGroup group;
	group.GroupName = groupName;
	group.FilePath = filePath;
	group.ObservedHash = file.Hash;
	group.AppliedHash = file.Hash;
	group.PendingHash = 0;
	group.Current = compiled.Group;
	group.CurrentDump = KAI_SCRIPT::dumpCompiledGroup(group.Current);
	group.LastFileError.clear();
	group.HasPending = false;
	_Groups[key] = group;
	return true;
}

bool CKaiHotReload::unwatchGroup(uint32 instanceNumber, uint32 groupAlias)
{
	const SGroupKey key(instanceNumber, groupAlias);
	return _Groups.erase(key) != 0;
}

size_t CKaiHotReload::unwatchInstance(uint32 instanceNumber)
{
	size_t removed = 0;
	for (map<SGroupKey, SGroup>::iterator it = _Groups.begin(); it != _Groups.end();)
	{
		if (it->first.InstanceNumber == instanceNumber)
		{
			_Groups.erase(it++);
			++removed;
		}
		else
		{
			++it;
		}
	}
	return removed;
}

void CKaiHotReload::clear()
{
	_Groups.clear();
	_PollScheduled = false;
	_NextPollTick = 0;
}

const KAI_SCRIPT::SKaiCompiledGroup *CKaiHotReload::currentGroup(uint32 instanceNumber, uint32 groupAlias) const
{
	map<SGroupKey, SGroup>::const_iterator it = _Groups.find(SGroupKey(instanceNumber, groupAlias));
	if (it == _Groups.end())
		return NULL;
	return &it->second.Current;
}

bool CKaiHotReload::hasPending(uint32 instanceNumber, uint32 groupAlias) const
{
	map<SGroupKey, SGroup>::const_iterator it = _Groups.find(SGroupKey(instanceNumber, groupAlias));
	return it != _Groups.end() && it->second.HasPending;
}

size_t CKaiHotReload::pendingCount() const
{
	size_t count = 0;
	for (map<SGroupKey, SGroup>::const_iterator it = _Groups.begin(); it != _Groups.end(); ++it)
	{
		if (it->second.HasPending)
			++count;
	}
	return count;
}

void CKaiHotReload::update(uint64 nowTick)
{
	if (!enabled())
		return;
	if (_PollScheduled && nowTick < _NextPollTick)
		return;
	_PollScheduled = true;
	_NextPollTick = nowTick + KAI_HOT_RELOAD_POLL_TICKS;
	scan();
}

size_t CKaiHotReload::scan()
{
	if (_Groups.empty())
		return 0;

	// Read every watched path once per scan, even when several groups share
	// the same script file.
	map<string, SFileRead> files;
	for (map<SGroupKey, SGroup>::const_iterator it = _Groups.begin(); it != _Groups.end(); ++it)
	{
		const string &path = it->second.FilePath;
		if (files.find(path) == files.end())
		{
			SFileRead file;
			readFile(path, file);
			files[path] = file;
		}
	}

	// Any group needs a new source hash?
	map<string, bool> changedPaths;
	for (map<SGroupKey, SGroup>::const_iterator it = _Groups.begin(); it != _Groups.end(); ++it)
	{
		const SFileRead &file = files[it->second.FilePath];
		if (file.Ok && it->second.ObservedHash != file.Hash)
			changedPaths[it->second.FilePath] = true;
	}
	if (changedPaths.empty())
		return 0;

	// Compile every changed file once, shared by all groups that use it.
	map<string, KAI_SCRIPT::SKaiCompileResult> compiledByPath;
	for (map<string, bool>::const_iterator pathIt = changedPaths.begin(); pathIt != changedPaths.end(); ++pathIt)
	{
		const string &path = pathIt->first;
		const SFileRead &file = files[path];
		if (!file.Ok)
			continue;
		const KAI_SCRIPT::SKaiCompileResult compiled = KAI_SCRIPT::compileScript(file.Content, path);
		// NPC-111: warnings of a file that still compiles are logged too.
		for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
			nlwarning("KAI hot reload: %s", compiled.Diagnostics[i].format().c_str());
		compiledByPath[path] = compiled;
	}

	size_t accepted = 0;

	for (map<SGroupKey, SGroup>::iterator it = _Groups.begin(); it != _Groups.end(); ++it)
	{
		SGroup &group = it->second;
		const SFileRead &file = files[group.FilePath];

		if (!file.Ok)
		{
			if (group.LastFileError != file.Error)
			{
				group.LastFileError = file.Error;
				nlwarning("KAI hot reload: group '%s' (%u:%u) script '%s' not readable: %s, loaded script kept",
					group.GroupName.c_str(), it->first.InstanceNumber, it->first.GroupAlias,
					group.FilePath.c_str(), file.Error.c_str());
			}
			continue;
		}
		group.LastFileError.clear();

		if (group.ObservedHash == file.Hash)
			continue;

		group.ObservedHash = file.Hash;

		const KAI_SCRIPT::SKaiCompileResult &compiled = compiledByPath[group.FilePath];
		if (!compiled.ok())
		{
			nlwarning("KAI hot reload: group '%s' (%u:%u) script '%s' rejected, loaded script kept",
				group.GroupName.c_str(), it->first.InstanceNumber, it->first.GroupAlias,
				group.FilePath.c_str());
			continue;
		}

		const string dump = KAI_SCRIPT::dumpCompiledGroup(compiled.Group);

		// The file went back to the content the group already runs.
		if (file.Hash == group.AppliedHash)
		{
			if (group.HasPending)
			{
				group.HasPending = false;
				group.Pending = KAI_SCRIPT::SKaiCompiledGroup();
				group.PendingHash = 0;
				group.PendingDump.clear();
				nlinfo("KAI hot reload: group '%s' (%u:%u) script '%s' reverted to the loaded version, pending reload cancelled",
					group.GroupName.c_str(), it->first.InstanceNumber, it->first.GroupAlias,
					group.FilePath.c_str());
			}
			continue;
		}

		// A comment or formatting edit: the compiled group is the same.
		if (dump == group.CurrentDump)
		{
			if (group.HasPending)
			{
				group.HasPending = false;
				group.Pending = KAI_SCRIPT::SKaiCompiledGroup();
				group.PendingHash = 0;
				group.PendingDump.clear();
				nlinfo("KAI hot reload: group '%s' (%u:%u) script '%s' matches the loaded group, pending reload cancelled",
					group.GroupName.c_str(), it->first.InstanceNumber, it->first.GroupAlias,
					group.FilePath.c_str());
			}
			continue;
		}

		// Another save before the boundary with the same compiled result.
		if (group.HasPending && dump == group.PendingDump)
			continue;

		group.Pending = compiled.Group;
		group.PendingDump = dump;
		group.PendingHash = file.Hash;
		group.HasPending = true;
		++accepted;
		nlinfo("KAI hot reload: group '%s' (%u:%u) script '%s' changed, reload pending until next state boundary",
			group.GroupName.c_str(), it->first.InstanceNumber, it->first.GroupAlias,
			group.FilePath.c_str());
	}

	return accepted;
}

const KAI_SCRIPT::SKaiCompiledGroup *CKaiHotReload::onStateBoundary(uint32 instanceNumber, uint32 groupAlias, uint64 nowTick)
{
	map<SGroupKey, SGroup>::iterator it = _Groups.find(SGroupKey(instanceNumber, groupAlias));
	if (it == _Groups.end())
		return NULL;
	SGroup &group = it->second;
	if (!group.HasPending)
		return NULL;

	group.Current = group.Pending;
	group.CurrentDump = group.PendingDump;
	group.AppliedHash = group.PendingHash;
	group.Pending = KAI_SCRIPT::SKaiCompiledGroup();
	group.PendingDump.clear();
	group.PendingHash = 0;
	group.HasPending = false;

	nlinfo("KAI hot reload: group '%s' (%u:%u) reloaded from '%s' at tick %s",
		group.GroupName.c_str(), instanceNumber, groupAlias, group.FilePath.c_str(),
		NLMISC::toString(nowTick).c_str());
	return &group.Current;
}

} // namespace KAI_HOT_RELOAD
