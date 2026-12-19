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

// The record a msg.xml or database.xml names itself with for its signature (see
// CGenericXmlMsgHeaderManager::findDeployedSignature): prints what a file should name, whether it names that already,
// or writes that line into the file (ryzom_xml_signature --help).

#include "nel/misc/types_nl.h"
#include "nel/misc/md5.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "game_share/generic_xml_msg_mngr.h"

namespace /* anonymous */ {

void usage()
{
	printf("ryzom_xml_signature <file> [options]\n"
	       "Prints the record line a msg.xml or database.xml should name itself with for its signature, whether it\n"
	       "names that already, and what a frontend and a client compare for it. Exits 2 when the file names a record\n"
	       "for other content than what it says now, which is what makes the frontend's and the client's copies of it\n"
	       "disagree.\n"
	       "  --msg         the file is a msg.xml: its signature leaves out what declares the stream classes\n"
	       "  --database    the file is a database.xml: nothing of it is left out\n"
	       "  --write       write the line into the file instead of only printing it\n"
	       "Without --msg or --database a file named msg.xml is taken for a msg.xml, any other for a database.xml.\n"
	       "\n"
	       "The record names the hash of what the file says, which its layout does not change, and the MD5 of the text\n"
	       "its signature is made of: the file without the record line, for a msg.xml without its stream classes. A\n"
	       "file that names that record has that MD5 as its signature whatever layout its copies are given, with what\n"
	       "line ends they were written with; a file whose record is for other content falls back to the MD5 of its\n"
	       "bytes, so its copies in another layout then disagree. Write the record again whenever what the file says\n"
	       "changes, and deploy the file the record was written for.\n");
}

static bool readFile(const std::string &path, std::string &text)
{
	std::ifstream in(path.c_str(), std::ios::binary);
	if (!in)
		return false;
	text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	return true;
}

static bool writeFile(const std::string &path, const std::string &text)
{
	std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
	if (!out)
		return false;
	out.write(text.data(), (std::streamsize)text.size());
	return out.good();
}

static NLMISC::CHashKeyMD5 md5Of(const std::string &text)
{
	if (text.empty())
	{
		static const uint8 nothing = 0;
		return NLMISC::getMD5(&nothing, 1);
	}
	return NLMISC::getMD5((const uint8 *)text.data(), (uint32)text.size());
}

// the text without the lines of the record, and where the first of them was (npos when the file names none)
static std::string withoutRecord(const std::string &text, size_t &start, size_t &end)
{
	std::string out;
	start = std::string::npos;
	end = 0;
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		nl = nl == std::string::npos ? text.size() : nl + 1;
		const std::string line = text.substr(pos, nl - pos);
		if (line.find("<!-- deployed_signature ") == std::string::npos)
			out += line;
		else if (start == std::string::npos)
			start = pos, end = nl;
		pos = nl;
	}
	return out;
}

// the text the signature of a file is made of: the file without its record line, for a msg.xml without its stream
// classes
static std::string canonicalText(const std::string &text, bool streamClasses)
{
	size_t start = 0, end = 0;
	std::string out = withoutRecord(text, start, end);
	if (!streamClasses)
		return out;
	std::vector<uint8> buffer(out.begin(), out.end());
	CGenericXmlMsgHeaderManager::removeStreamClasses(buffer);
	return std::string(buffer.begin(), buffer.end());
}

// the text the MD5 of the bytes of a file is taken of: its record line kept in it, its stream classes out of it
static std::string deployedText(const std::string &text, bool streamClasses)
{
	if (!streamClasses)
		return text;
	std::vector<uint8> buffer(text.begin(), text.end());
	CGenericXmlMsgHeaderManager::removeStreamClasses(buffer);
	return std::string(buffer.begin(), buffer.end());
}

// the record line for a file, keeping the indentation the file already uses for it
static std::string recordLine(const std::string &text, const NLMISC::CHashKeyMD5 &content, const NLMISC::CHashKeyMD5 &md5)
{
	static const char s_Record[] = "<!-- deployed_signature ";
	std::string indent;
	const size_t at = text.find(s_Record);
	if (at != std::string::npos)
	{
		const size_t nl = text.rfind('\n', at);
		for (size_t i = nl == std::string::npos ? 0 : nl + 1; i < at; ++i)
			if (text[i] == ' ' || text[i] == '\t')
				indent += text[i];
	}
	else
		indent = "  ";
	return indent + "<!-- deployed_signature content=\"" + content.toString() + "\" md5=\"" + md5.toString() + "\" (what this file says, and the MD5 of the file as it is deployed: "
	                                                                                                           "CGenericXmlMsgHeaderManager::findDeployedSignature) -->";
}

} // namespace

int main(int argc, char **argv)
{
	std::string filename;
	int kind = -1; // -1: from the name, 0: a database.xml, 1: a msg.xml
	bool write = false;
	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		if (arg == "--help" || arg == "-h")
		{
			usage();
			return 0;
		}
		if (arg == "--msg")
			kind = 1;
		else if (arg == "--database")
			kind = 0;
		else if (arg == "--write")
			write = true;
		else if (!arg.empty() && arg[0] == '-')
		{
			printf("unknown option %s\n\n", arg.c_str());
			usage();
			return 1;
		}
		else if (filename.empty())
			filename = arg;
		else
		{
			printf("more than one file: %s\n\n", arg.c_str());
			usage();
			return 1;
		}
	}
	if (filename.empty())
	{
		usage();
		return 1;
	}
	if (kind < 0)
	{
		const size_t slash = filename.find_last_of("/\\");
		const std::string name = slash == std::string::npos ? filename : filename.substr(slash + 1);
		kind = name == "msg.xml" ? 1 : 0;
	}
	const bool streamClasses = kind == 1;

	std::string text;
	if (!readFile(filename, text))
	{
		printf("cannot read %s\n", filename.c_str());
		return 1;
	}

	// what the file says, which its layout does not change
	std::vector<uint8> buffer(text.begin(), text.end());
	const NLMISC::CHashKeyMD5 content = CGenericXmlMsgHeaderManager::getContentHash(buffer, streamClasses);
	NLMISC::CHashKeyMD5 none;
	none.clear();
	if (content == none)
	{
		printf("%s is not well-formed XML: it has no content to name\n", filename.c_str());
		return 1;
	}

	// what its signature is when the record names it, and when it does not
	const std::string canonical = canonicalText(text, streamClasses);
	const NLMISC::CHashKeyMD5 md5 = md5Of(canonical);
	const NLMISC::CHashKeyMD5 bytes = md5Of(deployedText(text, streamClasses));

	size_t start = 0, end = 0;
	withoutRecord(text, start, end);
	const std::string oldRecord = start == std::string::npos ? std::string() : text.substr(start, end - start);
	NLMISC::CHashKeyMD5 named;
	const bool names = CGenericXmlMsgHeaderManager::findDeployedSignature(buffer, content, named);

	const std::string line = recordLine(text, content, md5);
	printf("%s: %s\n", filename.c_str(),
	    streamClasses ? "msg.xml (its signature leaves the stream classes out)" : "database.xml");
	printf("  says        %s\n", content.toString().c_str());
	printf("  signature   %s (the MD5 of %u bytes: the file without its record%s)\n", md5.toString().c_str(),
	    (uint32)canonical.size(), streamClasses ? ", without its stream classes" : "");
	printf("  of its bytes %s (what its copies in another layout give without a record that names them)\n",
	    bytes.toString().c_str());
	if (oldRecord.empty())
		printf("  record      the file names none\n");
	else if (names)
		printf("  record      names its signature (%s)\n", named.toString().c_str());
	else
		printf("  record      names a signature for what it said, not for what it says now\n");
	printf("  line        %s\n", line.c_str());

	if (!write)
		return names ? 0 : 2;

	if (oldRecord == line + "\n" || oldRecord == line + "\r\n")
	{
		printf("  written     the file already names it\n");
		return 0;
	}

	const std::string lineEnding = !oldRecord.empty() && oldRecord.size() >= 2 && oldRecord[oldRecord.size() - 2] == '\r'
	    ? "\r\n"
	    : "\n";
	std::string updated;
	if (start != std::string::npos)
		updated = text.substr(0, start) + line + lineEnding + text.substr(end);
	else
	{
		const size_t nl = text.find('\n');
		if (nl == std::string::npos)
			updated = text + lineEnding + line;
		else
			updated = text.substr(0, nl + 1) + line + lineEnding + text.substr(nl + 1);
	}
	if (!writeFile(filename, updated))
	{
		printf("cannot write %s\n", filename.c_str());
		return 1;
	}
	printf("  written     %s\n", line.c_str());
	return 0;
}
