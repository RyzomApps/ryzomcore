// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  bierdosenhalter
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it is useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

#include "stdpch.h"
#include "kai_data_file.h"

#include "nel/misc/common.h"

#include <fstream>

using namespace std;

namespace KAI_DATAFILE
{

bool readDataFile(const string &path, const string &label, string &out, string &error, uint64 maxBytes)
{
	out.clear();
	const uint64 limit = maxBytes != 0 ? maxBytes : KAI_DATA_FILE_MAX_BYTES;

	ifstream in(path.c_str(), ios::in | ios::binary);
	if (!in)
	{
		error = "cannot open " + label + " '" + path + "'";
		return false;
	}

	// Read in fixed blocks and stop at the limit, so an oversized file never
	// grows the string past maxBytes. A read error is bad(), while failbit or
	// eofbit only say the file ended or a short block arrived.
	const streamsize blockSize = 4096;
	char buffer[4096];
	for (;;)
	{
		in.read(buffer, blockSize);
		const streamsize count = in.gcount();
		if (count > 0)
		{
			if (out.size() + (uint64)count > limit)
			{
				error = label + " '" + path + "' is larger than " + NLMISC::toString(limit) + " bytes";
				out.clear();
				return false;
			}
			out.append(buffer, (size_t)count);
		}
		if (count < blockSize)
			break;
	}

	if (in.bad())
	{
		error = "read error on " + label + " '" + path + "'";
		out.clear();
		return false;
	}

	error.clear();
	return true;
}

} // namespace KAI_DATAFILE
