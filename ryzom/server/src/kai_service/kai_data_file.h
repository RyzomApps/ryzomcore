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

#ifndef KAI_DATA_FILE_H
#define KAI_DATA_FILE_H

#include "nel/misc/types_nl.h"

#include <string>

/**
 * AUDIT-146: one bounded reader for the KAI data files.
 *
 * Every KAI data file (schedule table, guard post table, ambient phrase pool,
 * band file, gathering timetable, hot-reloaded script) was read by its own
 * fopen loop that appended the whole file to a string with no size limit. A
 * broken or oversized file made the service allocate and parse without bound at
 * startup. This reader is the shared limit: the whole file in memory, never
 * more than maxBytes, and a plain error string instead of a crash when the
 * file is missing, unreadable or too large.
 *
 * It is the file-side counterpart of the parse guards the parsers already
 * have (KAI_RELATIONS_MAX_ROWS, KAI_SCENE_MAX_LINES,
 * KAI_GOSSIP_MAX_READ_BYTES): bound the input, then let the parser reject bad
 * content with a line number.
 *
 * The file is read verbatim, no path lookup and no encoding conversion: the
 * configured path is used as it is, exactly like the loaders it replaces.
 * Text files are expected UTF-8 or plain ASCII; the parsers treat the bytes.
 */

namespace KAI_DATAFILE
{

	// Largest data file KAI reads into memory. Same guard class as
	// KAI_GOSSIP_MAX_READ_BYTES; the shipped KAI data files are a few KB.
	const uint64 KAI_DATA_FILE_MAX_BYTES = 1u << 20; // 1 MiB

	/**
	 * Read one data file whole.
	 *
	 * path:    file to read, used as configured (no CPath lookup).
	 * label:   what the file is, for the error text ("band file" ->
	 *          "cannot open band file '<path>'").
	 * out:     file content on success, empty on failure.
	 * error:   reason on failure, cleared on success.
	 * maxBytes: size limit; 0 takes KAI_DATA_FILE_MAX_BYTES.
	 *
	 * Returns false when the file cannot be opened, cannot be read completely
	 * or is larger than the limit. A failure never leaves partial content in
	 * out, so a caller cannot parse half a file.
	 */
	bool readDataFile(const std::string &path, const std::string &label,
	                  std::string &out, std::string &error,
	                  uint64 maxBytes = KAI_DATA_FILE_MAX_BYTES);

} // namespace KAI_DATAFILE

#endif // KAI_DATA_FILE_H
