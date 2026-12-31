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

// AUDIT-146: the shared bounded reader for the KAI data files. Covers a
// missing file, a short file, a file with NUL bytes, the exact-limit case, a
// file over the limit and the limit landing inside a read block. Every failure
// must leave out empty so no caller can parse half a file.

#include "stdpch.h"
#include "kai_data_file.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <string>

using namespace KAI_DATAFILE;
using namespace std;

namespace
{
	string testPath(const char *name)
	{
		return string("kai_data_file_test_") + name + ".tmp";
	}

	// Write size bytes of filler content (plus a NUL in the middle when size
	// allows) so the reader is tested on bytes a text loader would truncate.
	bool writeFile(const string &path, size_t size)
	{
		std::ofstream out(path.c_str(), std::ios::out | std::ios::binary);
		if (!out)
			return false;
		const string block = "0123456789abcdef\n";
		size_t written = 0;
		while (written < size)
		{
			const size_t count = size - written < block.size() ? size - written : block.size();
			out.write(block.data(), (std::streamsize)count);
			written += count;
		}
		if (size > 4)
			out.seekp(2) << '\0';
		out.flush();
		return out.good();
	}
}

TEST(KaiDataFile, MissingFileReportsError)
{
	string content = "stale";
	string error;
	ASSERT_FALSE(readDataFile(testPath("missing"), "band file", content, error));
	ASSERT_TRUE(content.empty());
	ASSERT_NE(error.find("cannot open band file"), std::string::npos) << error;
	ASSERT_NE(error.find(testPath("missing")), std::string::npos) << error;
}

TEST(KaiDataFile, ReadsWholeShortFile)
{
	const string path = testPath("short");
	ASSERT_TRUE(writeFile(path, 400));

	string content;
	string error;
	ASSERT_TRUE(readDataFile(path, "band file", content, error, 1024)) << error;
	ASSERT_EQ(content.size(), (size_t)400);
	ASSERT_EQ(content[2], '\0'); // NUL byte survives: the read is binary
	ASSERT_TRUE(error.empty());

	std::remove(path.c_str());
}

TEST(KaiDataFile, ExactLimitIsAccepted)
{
	const string path = testPath("exact");
	ASSERT_TRUE(writeFile(path, 1024));

	string content;
	string error;
	ASSERT_TRUE(readDataFile(path, "schedule table", content, error, 1024)) << error;
	ASSERT_EQ(content.size(), (size_t)1024);

	std::remove(path.c_str());
}

TEST(KaiDataFile, OversizedFileIsRejectedWithoutPartialContent)
{
	const string path = testPath("oversized");
	ASSERT_TRUE(writeFile(path, 4000));

	string content;
	string error;
	ASSERT_FALSE(readDataFile(path, "schedule table", content, error, 1024));
	ASSERT_TRUE(content.empty());
	ASSERT_NE(error.find("larger than 1024 bytes"), std::string::npos) << error;

	std::remove(path.c_str());
}

TEST(KaiDataFile, LimitInsideReadBlockIsEnforced)
{
	// 5000 bytes are read in 4096-byte blocks; the limit of 4500 must stop the
	// second block, so the string never grows past the limit.
	const string path = testPath("block");
	ASSERT_TRUE(writeFile(path, 5000));

	string content;
	string error;
	ASSERT_FALSE(readDataFile(path, "post table", content, error, 4500));
	ASSERT_TRUE(content.empty());
	ASSERT_NE(error.find("larger than 4500 bytes"), std::string::npos) << error;

	std::remove(path.c_str());
}

TEST(KaiDataFile, DefaultLimitAcceptsADataSizedFile)
{
	const string path = testPath("default");
	ASSERT_TRUE(writeFile(path, 64 * 1024));

	string content;
	string error;
	ASSERT_TRUE(readDataFile(path, "gathering timetable", content, error)) << error;
	ASSERT_EQ(content.size(), (size_t)64 * 1024);

	std::remove(path.c_str());
}
