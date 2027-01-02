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
#include "kai_script.h"
#include "script_vm.h"

#include <cstdlib>

using namespace std;
using namespace NLMISC;

namespace KAI_SCRIPT
{
	string SDiagnostic::format() const
	{
		string result;
		if (!File.empty())
			result += File + ":";
		result += to_string((unsigned long long)Line) + ":" + to_string((unsigned long long)Column) + ": ";
		if (Warning)
			result += "warning: ";
		result += Message;
		return result;
	}

	bool hasErrors(const vector<SDiagnostic> &diagnostics)
	{
		for (size_t i = 0; i < diagnostics.size(); ++i)
		{
			if (!diagnostics[i].Warning)
				return true;
		}
		return false;
	}
}

namespace
{
	using namespace KAI_SCRIPT;

	bool isDigitChar(char c)
	{
		return c >= '0' && c <= '9';
	}

	bool isIdentifierStart(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
	}

	bool isIdentifierChar(char c)
	{
		return isIdentifierStart(c) || isDigitChar(c);
	}

	/// The 34 reserved words of spec section 6.1.
	ETokenKind keywordKind(const string &text)
	{
		if (text == "npc") return ETokenKind::KwNpc;
		if (text == "role") return ETokenKind::KwRole;
		if (text == "post") return ETokenKind::KwPost;
		if (text == "sheet") return ETokenKind::KwSheet;
		if (text == "routine") return ETokenKind::KwRoutine;
		if (text == "behaviour") return ETokenKind::KwBehaviour;
		if (text == "on") return ETokenKind::KwOn;
		if (text == "fn") return ETokenKind::KwFn;
		if (text == "return") return ETokenKind::KwReturn;
		if (text == "if") return ETokenKind::KwIf;
		if (text == "else") return ETokenKind::KwElse;
		if (text == "while") return ETokenKind::KwWhile;
		if (text == "for") return ETokenKind::KwFor;
		if (text == "local") return ETokenKind::KwLocal;
		if (text == "in") return ETokenKind::KwIn;
		if (text == "break") return ETokenKind::KwBreak;
		if (text == "and") return ETokenKind::KwAnd;
		if (text == "or") return ETokenKind::KwOr;
		if (text == "not") return ETokenKind::KwNot;
		if (text == "true") return ETokenKind::KwTrue;
		if (text == "false") return ETokenKind::KwFalse;
		if (text == "say") return ETokenKind::KwSay;
		if (text == "emote") return ETokenKind::KwEmote;
		if (text == "sit_down") return ETokenKind::KwSitDown;
		if (text == "stand_up") return ETokenKind::KwStandUp;
		if (text == "spawn") return ETokenKind::KwSpawn;
		if (text == "despawn") return ETokenKind::KwDespawn;
		if (text == "wait") return ETokenKind::KwWait;
		if (text == "cancel_wait") return ETokenKind::KwCancelWait;
		if (text == "go") return ETokenKind::KwGo;
		if (text == "const") return ETokenKind::KwConst;
		if (text == "saved") return ETokenKind::KwSaved;
		if (text == "param") return ETokenKind::KwParam;
		if (text == "guard") return ETokenKind::KwGuard;
		return ETokenKind::Identifier;
	}

	bool isActivityName(const string &text)
	{
		return text == "work" || text == "eat" || text == "chat" || text == "wander" || text == "look" || text == "sleep";
	}

	bool isOffModeName(const string &text)
	{
		return text == "walk" || text == "stay" || text == "patrol" || text == "none";
	}

	bool isSlotPostureName(const string &text)
	{
		return text == "normal" || text == "sit" || text == "rest";
	}

	string charText(char c)
	{
		const unsigned char value = (unsigned char)c;
		if (value >= 32 && value < 127)
			return string(1, c);
		const char *hex = "0123456789abcdef";
		string result = "\\x";
		result += hex[value >> 4];
		result += hex[value & 15];
		return result;
	}

	/*
	 * Lexer
	 * -----
	 * Lazy scanner without a token buffer between lines: comments, whitespace
	 * and line starts are consumed in place. Token columns count characters
	 * (UTF-8 continuation bytes do not advance the column). Indentation is not
	 * turned into INDENT/DEDENT tokens; the parser compares the column of the
	 * first token on a line.
	 */
	class CLexer
	{
	public:
		CLexer(const string &source, const string &file, vector<SToken> &tokens, vector<SDiagnostic> &diagnostics)
			: _Source(source), _File(file), _Tokens(tokens), _Diagnostics(diagnostics),
			  _Index(0), _Line(1), _Column(1), _AtLineStart(true), _IndentChar(0)
		{
		}

		void run()
		{
			while (_Index < _Source.size())
			{
				if (_AtLineStart)
				{
					checkIndentation();
					_AtLineStart = false;
				}
				const char c = _Source[_Index];
				if (c == '\r')
				{
					advance();
					continue;
				}
				if (c == '\n')
				{
					pushToken(ETokenKind::Newline, _Line, _Column, "", 0);
					advanceLine();
					_AtLineStart = true;
					continue;
				}
				if (c == ' ' || c == '\t')
				{
					advance();
					continue;
				}
				if (c == '#')
				{
					skipComment();
					continue;
				}
				if (isIdentifierStart(c))
				{
					scanIdentifier();
					continue;
				}
				if (isDigitChar(c))
				{
					scanNumber();
					continue;
				}
				if (c == '"')
				{
					scanString();
					continue;
				}
				scanPunctuation();
			}
			pushToken(ETokenKind::EndOfFile, _Line, _Column, "", 0);
		}

	private:
		const string &_Source;
		const string &_File;
		vector<SToken> &_Tokens;
		vector<SDiagnostic> &_Diagnostics;
		size_t _Index;
		uint32 _Line;
		uint32 _Column;
		bool _AtLineStart;
		char _IndentChar;

		void advance()
		{
			const unsigned char c = (unsigned char)_Source[_Index++];
			if ((c & 0xC0) != 0x80)
				++_Column;
		}

		void advanceLine()
		{
			++_Index;
			++_Line;
			_Column = 1;
		}

		char peekChar() const
		{
			return _Index + 1 < _Source.size() ? _Source[_Index + 1] : 0;
		}

		void pushToken(ETokenKind kind, uint32 line, uint32 column, const string &text, double number)
		{
			SToken token;
			token.Kind = kind;
			token.Line = line;
			token.Column = column;
			token.Text = text;
			token.Number = number;
			_Tokens.push_back(token);
		}

		void diagnostic(uint32 line, uint32 column, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File, line, column, message));
		}

		/// Spaces and tabs are the only indentation; the file uses one of them.
		/// A comment-only or blank line has no indentation level.
		void checkIndentation()
		{
			size_t i = _Index;
			bool hasSpace = false;
			bool hasTab = false;
			while (i < _Source.size() && (_Source[i] == ' ' || _Source[i] == '\t'))
			{
				if (_Source[i] == ' ')
					hasSpace = true;
				else
					hasTab = true;
				++i;
			}
			if (i >= _Source.size())
				return;
			const char next = _Source[i];
			if (next == '\n' || next == '\r' || next == '#')
				return;
			if (hasSpace && hasTab)
			{
				diagnostic(_Line, 1, "mixed spaces and tabs in indentation");
				return;
			}
			const char indentChar = hasTab ? '\t' : (hasSpace ? ' ' : 0);
			if (indentChar == 0)
				return;
			if (_IndentChar == 0)
				_IndentChar = indentChar;
			else if (_IndentChar != indentChar)
				diagnostic(_Line, 1, string("mixed spaces and tabs in indentation (file uses ") + (_IndentChar == '\t' ? "tabs" : "spaces") + ")");
		}

		void skipComment()
		{
			while (_Index < _Source.size() && _Source[_Index] != '\n')
				advance();
		}

		void scanIdentifier()
		{
			const uint32 line = _Line;
			const uint32 column = _Column;
			const size_t start = _Index;
			while (_Index < _Source.size() && isIdentifierChar(_Source[_Index]))
				advance();
			const string text = _Source.substr(start, _Index - start);
			ETokenKind kind = keywordKind(text);
			double number = 0;
			if (kind == ETokenKind::Identifier)
			{
				if (text.size() >= 6 && text.compare(0, 6, "__kai_") == 0)
				{
					diagnostic(line, column, "reserved identifier '" + text + "'");
				}
				else if (text.size() == 15 && text.compare(0, 14, "trigger_event_") == 0 && isDigitChar(text[14]))
				{
					kind = ETokenKind::TriggerEvent;
					number = text[14] - '0';
					if (text[14] == '9')
						diagnostic(line, column, "trigger_event_9 is reserved for the schedule runner");
				}
				else if (text.size() == 12 && text.compare(0, 11, "set_timer_t") == 0 && text[11] >= '0' && text[11] <= '3')
				{
					kind = ETokenKind::SetTimer;
					number = text[11] - '0';
				}
			}
			pushToken(kind, line, column, text, number);
		}

		void scanNumber()
		{
			const uint32 line = _Line;
			const uint32 column = _Column;
			const size_t start = _Index;
			while (_Index < _Source.size() && isDigitChar(_Source[_Index]))
				advance();
			bool hasFraction = false;
			if (_Index + 1 < _Source.size() && _Source[_Index] == '.' && isDigitChar(_Source[_Index + 1]))
			{
				hasFraction = true;
				advance();
				while (_Index < _Source.size() && isDigitChar(_Source[_Index]))
					advance();
			}
			const string integerPart = _Source.substr(start, _Index - start);
			// HH:MM only when the hour is exactly two digits and the minutes are
			// exactly two digits not followed by another digit.
			if (!hasFraction && integerPart.size() == 2 && _Index + 2 < _Source.size()
				&& _Source[_Index] == ':' && isDigitChar(_Source[_Index + 1]) && isDigitChar(_Source[_Index + 2])
				&& (_Index + 3 >= _Source.size() || !isDigitChar(_Source[_Index + 3])))
			{
				advance(); // ':'
				const char tens = _Source[_Index];
				const char ones = _Source[_Index + 1];
				advance();
				advance();
				const int hour = (integerPart[0] - '0') * 10 + (integerPart[1] - '0');
				const int minute = (tens - '0') * 10 + (ones - '0');
				const string clock = _Source.substr(start, _Index - start);
				if (hour > 24 || minute > 59 || (hour == 24 && minute != 0))
					diagnostic(line, column, "invalid time '" + clock + "', expected HH:MM in 00:00..24:00");
				pushToken(ETokenKind::Clock, line, column, clock, hour * 60 + minute);
				return;
			}
			double value = 0;
			size_t digits = 0;
			while (digits < integerPart.size() && isDigitChar(integerPart[digits]))
			{
				value = value * 10.0 + (integerPart[digits] - '0');
				++digits;
			}
			if (digits < integerPart.size() && integerPart[digits] == '.')
			{
				++digits;
				double scale = 0.1;
				while (digits < integerPart.size())
				{
					value += (integerPart[digits] - '0') * scale;
					scale *= 0.1;
					++digits;
				}
			}
			if (_Index < _Source.size() && (_Source[_Index] == 's' || _Source[_Index] == 'm' || _Source[_Index] == 'h'))
			{
				const char unit = _Source[_Index];
				advance();
				const double multiplier = unit == 's' ? KAI_SCRIPT_TICKS_PER_SECOND
					: unit == 'm' ? KAI_SCRIPT_TICKS_PER_MINUTE : KAI_SCRIPT_TICKS_PER_HOUR;
				pushToken(ETokenKind::Duration, line, column, _Source.substr(start, _Index - start), value * multiplier);
				return;
			}
			pushToken(ETokenKind::Number, line, column, _Source.substr(start, _Index - start), value);
		}

		void scanString()
		{
			const uint32 line = _Line;
			const uint32 column = _Column;
			advance(); // opening quote
			string value;
			bool terminated = false;
			while (_Index < _Source.size())
			{
				const char c = _Source[_Index];
				if (c == '\n' || c == '\r')
					break;
				if (c == '"')
				{
					advance();
					terminated = true;
					break;
				}
				if (c == '\\')
				{
					const uint32 escLine = _Line;
					const uint32 escColumn = _Column;
					advance();
					if (_Index >= _Source.size() || _Source[_Index] == '\n' || _Source[_Index] == '\r')
						break;
					const char esc = _Source[_Index];
					if (esc == '"')
						value += '"';
					else if (esc == '\\')
						value += '\\';
					else if (esc == 'n')
						value += '\n';
					else if (esc == 't')
						value += '\t';
					else
					{
						diagnostic(escLine, escColumn, string("unknown escape sequence '\\") + esc + "' in string literal");
						value += esc;
					}
					advance();
					continue;
				}
				value += c;
				advance();
			}
			if (!terminated)
				diagnostic(line, column, "unterminated string literal");
			if (value.size() > AIVM::MaxScriptTextSize)
				diagnostic(line, column, "string literal exceeds " + to_string((unsigned long long)AIVM::MaxScriptTextSize) + " bytes");
			pushToken(ETokenKind::String, line, column, value, 0);
		}

		void scanPunctuation()
		{
			const uint32 line = _Line;
			const uint32 column = _Column;
			const char c = _Source[_Index];
			const char next = peekChar();
			switch (c)
			{
			case '(': advance(); pushToken(ETokenKind::LParen, line, column, "(", 0); return;
			case ')': advance(); pushToken(ETokenKind::RParen, line, column, ")", 0); return;
			case '[': advance(); pushToken(ETokenKind::LBracket, line, column, "[", 0); return;
			case ']': advance(); pushToken(ETokenKind::RBracket, line, column, "]", 0); return;
			case ',': advance(); pushToken(ETokenKind::Comma, line, column, ",", 0); return;
			case ':': advance(); pushToken(ETokenKind::Colon, line, column, ":", 0); return;
			case '.': advance(); pushToken(ETokenKind::Dot, line, column, ".", 0); return;
			case '=':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::Equal, line, column, "==", 0); }
				else { advance(); pushToken(ETokenKind::Assign, line, column, "=", 0); }
				return;
			case '!':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::NotEqual, line, column, "!=", 0); }
				else { diagnostic(line, column, "unexpected character '!'"); advance(); }
				return;
			case '<':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::LessEqual, line, column, "<=", 0); }
				else { advance(); pushToken(ETokenKind::Less, line, column, "<", 0); }
				return;
			case '>':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::GreaterEqual, line, column, ">=", 0); }
				else { advance(); pushToken(ETokenKind::Greater, line, column, ">", 0); }
				return;
			case '+':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::PlusAssign, line, column, "+=", 0); }
				else { advance(); pushToken(ETokenKind::Plus, line, column, "+", 0); }
				return;
			case '-':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::MinusAssign, line, column, "-=", 0); }
				else { advance(); pushToken(ETokenKind::Minus, line, column, "-", 0); }
				return;
			case '*':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::StarAssign, line, column, "*=", 0); }
				else { advance(); pushToken(ETokenKind::Star, line, column, "*", 0); }
				return;
			case '/':
				if (next == '=') { advance(); advance(); pushToken(ETokenKind::SlashAssign, line, column, "/=", 0); }
				else { advance(); pushToken(ETokenKind::Slash, line, column, "/", 0); }
				return;
			default:
				diagnostic(line, column, "unexpected character '" + charText(c) + "'");
				advance();
				return;
			}
		}
	};

	struct SParseError
	{
	};

	/*
	 * Parser
	 * ------
	 * Recursive descent on the token stream of `doc/kai_script_format.md`.
	 * Errors throw SParseError after a diagnostic was recorded; the enclosing
	 * block or section catches it and recovers at the next line (and skips a
	 * block indented deeper than the failed header).
	 */
	class CParser
	{
	public:
		CParser(const vector<SToken> &tokens, const string &file, vector<SDiagnostic> &diagnostics)
			: _Tokens(tokens), _File(file), _Diagnostics(diagnostics), _Index(0)
		{
		}

		SScriptFile parseFile()
		{
			SScriptFile file;
			bool firstSection = true;
			bool seenNpc = false;
			bool seenRoutine = false;
			skipNewlines();
			if (atEnd())
			{
				addDiagnostic(SPosition(1, 1), "expected npc section header");
				return file;
			}
			while (!atEnd())
			{
				skipNewlines();
				if (atEnd())
					break;
				const SToken &start = peek();
				if (start.Column != 1)
				{
					addDiagnostic(start, "unexpected indentation; a section header starts at column 0");
					recover(indentOf(start));
					continue;
				}
				const ETokenKind kind = start.Kind;
				const bool knownSection = kind == ETokenKind::KwNpc || kind == ETokenKind::KwRoutine
					|| kind == ETokenKind::KwBehaviour || kind == ETokenKind::KwOn || kind == ETokenKind::KwFn;
				if (firstSection && knownSection && kind != ETokenKind::KwNpc)
					addDiagnostic(start, "the first section must be npc <alias>");
				// A const or saved line is not a section: it does not clear firstSection.
				if (kind != ETokenKind::KwConst && kind != ETokenKind::KwSaved)
					firstSection = false;
				if (kind == ETokenKind::KwNpc)
				{
					if (seenNpc)
					{
						addDiagnostic(start, "duplicate npc section");
						recover(0);
						continue;
					}
					try
					{
						parseNpc(file);
						seenNpc = true;
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwRoutine)
				{
					if (seenRoutine)
					{
						addDiagnostic(start, "duplicate routine section");
						recover(0);
						continue;
					}
					try
					{
						parseRoutine(file);
						seenRoutine = true;
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwBehaviour)
				{
					try
					{
						parseBehaviour(file);
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwOn)
				{
					try
					{
						parseHandler(file);
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwFn)
				{
					try
					{
						parseFunction(file);
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwConst)
				{
					// A const line is not a section: the "first section must be
					// npc" rule stays untouched (NPC-107).
					try
					{
						parseConst(file);
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else if (kind == ETokenKind::KwSaved)
				{
					// A saved line is not a section either (NPC-109).
					try
					{
						parseSaved(file);
					}
					catch (const SParseError &)
					{
						recover(0);
					}
				}
				else
				{
					addDiagnostic(start, "expected section header (npc, routine, behaviour, on, fn)");
					recover(0);
				}
			}
			// firstSection is still true only when the file had const lines
			// but no section at all: a file without npc is a load error.
			if (firstSection)
				addDiagnostic(SPosition(1, 1), "expected npc section header");
			return file;
		}

	private:
		const vector<SToken> &_Tokens;
		string _File;
		vector<SDiagnostic> &_Diagnostics;
		size_t _Index;

		const SToken &peek(size_t offset = 0) const
		{
			const size_t index = _Index + offset;
			return index < _Tokens.size() ? _Tokens[index] : _Tokens.back();
		}

		bool atEnd() const
		{
			return peek().Kind == ETokenKind::EndOfFile;
		}

		void advance()
		{
			if (_Index + 1 < _Tokens.size())
				++_Index;
		}

		static SPosition posOf(const SToken &token)
		{
			return SPosition(token.Line, token.Column);
		}

		static uint32 indentOf(const SToken &token)
		{
			return token.Column > 0 ? token.Column - 1 : 0;
		}

		void addDiagnostic(const SPosition &pos, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File, pos.Line, pos.Column, message));
		}

		void addDiagnostic(const SToken &token, const string &message)
		{
			addDiagnostic(posOf(token), message);
		}

		void fail(const SToken &token, const string &message)
		{
			addDiagnostic(token, message);
			throw SParseError();
		}

		void fail(const SPosition &pos, const string &message)
		{
			addDiagnostic(pos, message);
			throw SParseError();
		}

		string describeToken(const SToken &token) const
		{
			if (token.Kind == ETokenKind::Newline)
				return "end of line";
			if (token.Kind == ETokenKind::EndOfFile)
				return "end of file";
			if (token.Kind == ETokenKind::String)
				return "a string literal";
			if (!token.Text.empty())
				return "'" + token.Text + "'";
			return "token";
		}

		void skipNewlines()
		{
			while (peek().Kind == ETokenKind::Newline)
				advance();
		}

		bool atLineEnd() const
		{
			return peek().Kind == ETokenKind::Newline || peek().Kind == ETokenKind::EndOfFile;
		}

		void expectEndOfLine()
		{
			if (!atLineEnd())
				fail(peek(), "unexpected " + describeToken(peek()) + " at end of line");
			if (peek().Kind == ETokenKind::Newline)
				advance();
		}

		void skipRestOfLine()
		{
			while (!atEnd() && peek().Kind != ETokenKind::Newline)
				advance();
			if (peek().Kind == ETokenKind::Newline)
				advance();
		}

		void recover(uint32 indent)
		{
			skipRestOfLine();
			for (;;)
			{
				skipNewlines();
				if (atEnd())
					break;
				if (indentOf(peek()) <= indent)
					break;
				skipRestOfLine();
			}
		}

		static bool isAssignOp(ETokenKind kind)
		{
			return kind == ETokenKind::Assign || kind == ETokenKind::PlusAssign || kind == ETokenKind::MinusAssign
				|| kind == ETokenKind::StarAssign || kind == ETokenKind::SlashAssign;
		}

		static bool isComparisonOp(ETokenKind kind)
		{
			return kind == ETokenKind::Equal || kind == ETokenKind::NotEqual || kind == ETokenKind::Less
				|| kind == ETokenKind::LessEqual || kind == ETokenKind::Greater || kind == ETokenKind::GreaterEqual;
		}

		static string operatorText(ETokenKind kind)
		{
			switch (kind)
			{
			case ETokenKind::Assign: return "=";
			case ETokenKind::PlusAssign: return "+=";
			case ETokenKind::MinusAssign: return "-=";
			case ETokenKind::StarAssign: return "*=";
			case ETokenKind::SlashAssign: return "/=";
			case ETokenKind::Equal: return "==";
			case ETokenKind::NotEqual: return "!=";
			case ETokenKind::Less: return "<";
			case ETokenKind::LessEqual: return "<=";
			case ETokenKind::Greater: return ">";
			case ETokenKind::GreaterEqual: return ">=";
			case ETokenKind::Plus: return "+";
			case ETokenKind::Minus: return "-";
			case ETokenKind::Star: return "*";
			case ETokenKind::Slash: return "/";
			default: return "";
			}
		}

		static bool isIntegerToken(const SToken &token)
		{
			return token.Kind == ETokenKind::Number && token.Text.find('.') == string::npos;
		}

		// ------------------------------------------------------------------
		// Sections
		// ------------------------------------------------------------------

		// One `const NAME = <literal>` line (NPC-107). Values are literals only:
		// number, duration, string or boolean; a bool is a num value 1 or 0.
		void parseConst(SScriptFile &file)
		{
			SConstDecl decl;
			decl.Pos = posOf(peek());
			advance(); // const
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected const name after 'const'");
			decl.Name = name.Text;
			advance();
			if (peek().Kind != ETokenKind::Assign)
				fail(peek(), "expected '=' after const name '" + decl.Name + "'");
			advance();
			const SToken &value = peek();
			SExpr expr;
			if (value.Kind == ETokenKind::Number)
			{
				expr.Kind = EExprKind::Number;
				expr.Number = value.Number;
				expr.Type = EValueType::Num;
			}
			else if (value.Kind == ETokenKind::Duration)
			{
				expr.Kind = EExprKind::Duration;
				expr.Number = value.Number;
				expr.Type = EValueType::Num;
			}
			else if (value.Kind == ETokenKind::String)
			{
				expr.Kind = EExprKind::String;
				expr.Text = value.Text;
				expr.Type = EValueType::Str;
			}
			else if (value.Kind == ETokenKind::KwTrue || value.Kind == ETokenKind::KwFalse)
			{
				expr.Kind = EExprKind::Boolean;
				expr.Number = value.Kind == ETokenKind::KwTrue ? 1 : 0;
				expr.Type = EValueType::Num;
			}
			else
			{
				fail(value, "const value must be a number, duration, string or boolean literal");
			}
			expr.Pos = posOf(value);
			advance();
			expectEndOfLine();
			for (size_t i = 0; i < file.Consts.size(); ++i)
			{
				if (file.Consts[i].Name == decl.Name)
					fail(name, "duplicate const name '" + decl.Name + "'");
			}
			decl.Value = std::move(expr);
			file.Consts.push_back(std::move(decl));
		}

		// One `saved name = <expr>` line (NPC-109): the name is an ordinary group
		// variable and the runtime keeps its value in the persistent stream of
		// the group (KAI_SCRIPT::savedVarKey). The initializer is a normal
		// expression; it only runs when the stream holds no value of the
		// declared type yet.
		void parseSaved(SScriptFile &file)
		{
			SSavedDecl decl;
			decl.Pos = posOf(peek());
			advance(); // saved
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected saved name after 'saved'");
			decl.Name = name.Text;
			advance();
			if (peek().Kind != ETokenKind::Assign)
				fail(peek(), "expected '=' after saved name '" + decl.Name + "'");
			advance();
			SExpr expr = parseExpression();
			expectEndOfLine();
			for (size_t i = 0; i < file.Saveds.size(); ++i)
			{
				if (file.Saveds[i].Name == decl.Name)
					fail(name, "duplicate saved name '" + decl.Name + "'");
			}
			decl.Value = std::move(expr);
			file.Saveds.push_back(std::move(decl));
		}

		void parseNpc(SScriptFile &file)
		{
			const SPosition headerPos = posOf(peek());
			advance(); // npc
			if (peek().Kind != ETokenKind::Identifier)
				fail(peek(), "expected npc alias name");
			file.Npc.Pos = headerPos;
			file.Npc.Alias = peek().Text;
			file.Npc.AliasPos = posOf(peek());
			file.HasNpc = true;
			advance();
			expectEndOfLine();
			parseNpcBlock(headerPos, file.Npc);
		}

		void parseNpcBlock(const SPosition &headerPos, SNpcSection &npc)
		{
			skipNewlines();
			if (atEnd() || indentOf(peek()) <= 0)
			{
				addDiagnostic(headerPos, "expected an indented block of npc properties");
				return;
			}
			const uint32 blockIndent = indentOf(peek());
			for (;;)
			{
				skipNewlines();
				if (atEnd())
					break;
				const uint32 indent = indentOf(peek());
				if (indent < blockIndent)
					break;
				if (indent > blockIndent)
				{
					addDiagnostic(peek(), "unexpected indentation");
					recover(indent);
					continue;
				}
				try
				{
					if (peek().Kind == ETokenKind::KwParam)
						parseNpcParam(npc);
					else
						parseNpcProperty(npc);
				}
				catch (const SParseError &)
				{
					recover(blockIndent);
				}
			}
		}

		void parseNpcProperty(SNpcSection &npc)
		{
			const SToken &name = peek();
			SNpcProperty prop;
			prop.Pos = posOf(name);
			if (name.Kind == ETokenKind::KwRole)
			{
				prop.Name = "role";
				advance();
				const SToken &value = peek();
				string role;
				if (value.Kind == ETokenKind::KwNpc)
					role = "npc";
				else if (value.Kind == ETokenKind::KwGuard)
					role = "guard";
				else if (value.Kind == ETokenKind::Identifier
					&& (value.Text == "giver" || value.Text == "trainer" || value.Text == "merchant"))
					role = value.Text;
				else
					fail(value, "unknown role " + describeToken(value) + ", expected giver, trainer, merchant, guard or npc");
				prop.Value = role;
				prop.ValuePos = posOf(value);
				advance();
			}
			else if (name.Kind == ETokenKind::KwPost || name.Kind == ETokenKind::KwSheet)
			{
				prop.Name = name.Text;
				advance();
				const SToken &value = peek();
				if (value.Kind != ETokenKind::Identifier)
					fail(value, "expected " + prop.Name + " name");
				prop.Value = value.Text;
				prop.ValuePos = posOf(value);
				advance();
			}
			else if (name.Kind == ETokenKind::Identifier && name.Text == "allow_free")
			{
				prop.Name = "allow_free";
				advance();
				const SToken &value = peek();
				if (value.Kind == ETokenKind::KwTrue)
					prop.Value = "true";
				else if (value.Kind == ETokenKind::KwFalse)
					prop.Value = "false";
				else
					fail(value, "expected true or false after 'allow_free'");
				prop.ValuePos = posOf(value);
				advance();
			}
			else if (name.Kind == ETokenKind::Identifier && name.Text == "offduty")
			{
				// NPC-186: `offduty <look sheet>`: the civilian look sheet a
				// guard swaps to in its free-time routine slots.
				prop.Name = "offduty";
				advance();
				const SToken &value = peek();
				if (value.Kind != ETokenKind::Identifier)
					fail(value, "expected offduty look sheet name");
				prop.Value = value.Text;
				prop.ValuePos = posOf(value);
				advance();
			}
			else if (name.Kind == ETokenKind::Identifier && name.Text == "swim")
			{
				// NPC-213: `swim <look sheet>`: the swim look sheet a citizen
				// group wears while a free-time slot holds it on water.
				prop.Name = "swim";
				advance();
				const SToken &value = peek();
				if (value.Kind != ETokenKind::Identifier)
					fail(value, "expected swim look sheet name");
				prop.Value = value.Text;
				prop.ValuePos = posOf(value);
				advance();
			}
			else
			{
				fail(name, "expected npc property 'role', 'post', 'sheet', 'offduty', 'swim' or "
					"'allow_free', or a 'param' line");
			}
			expectEndOfLine();
			npc.Properties.push_back(prop);
		}

		// One `param name = <literal>` line of the npc block (NPC-108).
		void parseNpcParam(SNpcSection &npc)
		{
			SNpcParam param;
			param.Pos = posOf(peek());
			advance(); // param
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected param name after 'param'");
			param.Name = name.Text;
			param.NamePos = posOf(name);
			advance();
			if (peek().Kind != ETokenKind::Assign)
				fail(peek(), "expected '=' after param name '" + param.Name + "'");
			advance();
			const SToken &value = peek();
			SExpr expr;
			if (value.Kind == ETokenKind::Number)
			{
				expr.Kind = EExprKind::Number;
				expr.Number = value.Number;
				expr.Type = EValueType::Num;
			}
			else if (value.Kind == ETokenKind::Duration)
			{
				expr.Kind = EExprKind::Duration;
				expr.Number = value.Number;
				expr.Type = EValueType::Num;
			}
			else if (value.Kind == ETokenKind::String)
			{
				expr.Kind = EExprKind::String;
				expr.Text = value.Text;
				expr.Type = EValueType::Str;
			}
			else if (value.Kind == ETokenKind::KwTrue || value.Kind == ETokenKind::KwFalse)
			{
				expr.Kind = EExprKind::Boolean;
				expr.Number = value.Kind == ETokenKind::KwTrue ? 1 : 0;
				expr.Type = EValueType::Num;
			}
			else
			{
				fail(value, "param value must be a number, duration, string or boolean literal");
			}
			expr.Pos = posOf(value);
			param.ValuePos = posOf(value);
			advance();
			expectEndOfLine();
			for (size_t i = 0; i < npc.Params.size(); ++i)
			{
				if (npc.Params[i].Name == param.Name)
					fail(name, "duplicate param name '" + param.Name + "'");
			}
			param.Value = std::move(expr);
			npc.Params.push_back(std::move(param));
		}

		void parseRoutine(SScriptFile &file)
		{
			const SPosition headerPos = posOf(peek());
			advance(); // routine
			expectEndOfLine();
			file.Routine.Pos = headerPos;
			file.HasRoutine = true;
			skipNewlines();
			if (atEnd() || indentOf(peek()) <= 0)
			{
				addDiagnostic(headerPos, "expected an indented block of routine rows");
				return;
			}
			const uint32 blockIndent = indentOf(peek());
			for (;;)
			{
				skipNewlines();
				if (atEnd())
					break;
				const uint32 indent = indentOf(peek());
				if (indent < blockIndent)
					break;
				if (indent > blockIndent)
				{
					addDiagnostic(peek(), "unexpected indentation");
					recover(indent);
					continue;
				}
				try
				{
					if (peek().Kind == ETokenKind::Identifier && peek().Text == "template")
					{
						parseRoutineTemplate(file.Routine);
					}
					else
					{
						SRoutineRow row;
						parseRoutineRow(row);
						file.Routine.Rows.push_back(row);
					}
				}
				catch (const SParseError &)
				{
					recover(blockIndent);
				}
			}
		}

		// `template name=value ...` line of the routine block (NPC-108). The
		// script compiler passes it to the table loader and checks the names
		// and types against the `param` lines of the npc block.
		void parseRoutineTemplate(SRoutineSection &routine)
		{
			const SPosition templatePos = posOf(peek());
			if (!routine.Rows.empty())
				fail(peek(), "template line must come before the first routine row");
			if (routine.HasTemplate)
				fail(peek(), "duplicate template line");
			advance(); // template
			routine.HasTemplate = true;
			routine.TemplatePos = templatePos;
			if (atLineEnd())
				fail(peek(), "expected template option 'name=value' after 'template'");
			while (!atLineEnd())
			{
				const SToken &name = peek();
				if (name.Kind != ETokenKind::Identifier)
					fail(name, "expected template option name");
				STemplateOption option;
				option.Name = name.Text;
				option.Pos = posOf(name);
				option.NamePos = posOf(name);
				advance();
				if (peek().Kind != ETokenKind::Assign)
					fail(peek(), "expected '=' after template option '" + option.Name + "'");
				advance();
				const SToken &value = peek();
				SExpr expr;
				if (value.Kind == ETokenKind::Number)
				{
					expr.Kind = EExprKind::Number;
					expr.Number = value.Number;
					expr.Type = EValueType::Num;
				}
				else if (value.Kind == ETokenKind::Duration)
				{
					expr.Kind = EExprKind::Duration;
					expr.Number = value.Number;
					expr.Type = EValueType::Num;
				}
				else if (value.Kind == ETokenKind::String)
				{
					expr.Kind = EExprKind::String;
					expr.Text = value.Text;
					expr.Type = EValueType::Str;
				}
				else if (value.Kind == ETokenKind::KwTrue || value.Kind == ETokenKind::KwFalse)
				{
					expr.Kind = EExprKind::Boolean;
					expr.Number = value.Kind == ETokenKind::KwTrue ? 1 : 0;
					expr.Type = EValueType::Num;
				}
				else
				{
					fail(value, "template option '" + option.Name
						+ "' must be a number, duration, string or boolean literal");
				}
				expr.Pos = posOf(value);
				option.ValuePos = posOf(value);
				option.Value = std::move(expr);
				advance();
				for (size_t i = 0; i < routine.TemplateOptions.size(); ++i)
				{
					if (routine.TemplateOptions[i].Name == option.Name)
						fail(name, "duplicate template option '" + option.Name + "'");
				}
				routine.TemplateOptions.push_back(std::move(option));
			}
			expectEndOfLine();
		}

		string parseGateFlagName()
		{
			const SToken &first = peek();
			const bool firstOk = first.Kind == ETokenKind::Identifier || first.Kind == ETokenKind::Number;
			if (!firstOk)
				fail(first, "expected a world state flag name");
			string name = first.Text;
			uint32 endColumn = first.Column + (uint32)first.Text.size();
			advance();
			while (!atLineEnd() && peek().Line == first.Line && peek().Column == endColumn
				&& (peek().Kind == ETokenKind::Identifier || peek().Kind == ETokenKind::Number
					|| peek().Kind == ETokenKind::Minus || peek().Kind == ETokenKind::Dot))
			{
				name += peek().Text;
				endColumn += (uint32)peek().Text.size();
				advance();
			}
			bool valid = !name.empty() && name.size() <= 64;
			for (size_t i = 0; valid && i < name.size(); ++i)
			{
				const char c = name[i];
				valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
					|| c == '_' || c == '.' || c == '-';
			}
			if (!valid)
				fail(first, "invalid flag name '" + name + "' ([A-Za-z0-9_.-], max 64 chars, no ':')");
			return name;
		}

		void parseRoutineRow(SRoutineRow &row)
		{
			row.Pos = posOf(peek());
			if (peek().Kind != ETokenKind::Clock)
				fail(peek(), "expected slot start time HH:MM");
			const SPosition startPos = posOf(peek());
			row.FromMinute = (uint16)peek().Number;
			advance();
			if (peek().Kind != ETokenKind::Minus)
				fail(peek(), "expected '-' between slot start and end");
			advance();
			if (peek().Kind != ETokenKind::Clock)
				fail(peek(), "expected slot end time HH:MM");
			const SPosition endPos = posOf(peek());
			row.ToMinute = (uint16)peek().Number;
			advance();
			if (row.FromMinute >= 1440)
				fail(startPos, "24:00 is only valid as the end of a slot");
			if (row.ToMinute <= row.FromMinute)
				fail(endPos, "slot end must be after its start");

			if (peek().Kind != ETokenKind::Identifier)
				fail(peek(), "expected activity name (work, eat, chat, wander, look, sleep)");
			if (!isActivityName(peek().Text))
				fail(peek(), "unknown activity '" + peek().Text + "'");
			row.Activity = peek().Text;
			advance();

			if (peek().Kind == ETokenKind::Minus)
			{
				row.Waypoint = "-";
				advance();
			}
			else if (peek().Kind == ETokenKind::Identifier)
			{
				row.Waypoint = peek().Text;
				advance();
			}
			else
			{
				fail(peek(), "expected waypoint name or '-'");
			}

			row.Zone = "-";
			if (peek().Kind == ETokenKind::Minus)
			{
				advance();
			}
			else if (peek().Kind == ETokenKind::Identifier && peek(1).Kind != ETokenKind::Assign)
			{
				row.Zone = peek().Text;
				advance();
			}

			while (!atLineEnd())
			{
				const SToken &keyToken = peek();
				if (keyToken.Kind != ETokenKind::Identifier && keyToken.Kind != ETokenKind::KwIf)
					fail(keyToken, "expected a slot option or end of line");
				const string key = keyToken.Text;
				advance();
				if (peek().Kind != ETokenKind::Assign)
					fail(peek(), "expected '=' after slot option '" + key + "'");
				advance();
				if (key == "weight" || key == "variant")
				{
					// NPC-232: one option per name per row, as in the schedule table
					// parser (kai_schedule.cpp). posture, if and unless already did.
					if (key == "weight" && row.HasWeight)
						fail(keyToken, "duplicate option 'weight'");
					if (key == "variant" && row.HasVariant)
						fail(keyToken, "duplicate option 'variant'");
					if (!isIntegerToken(peek()))
						fail(peek(), "expected an integer value for '" + key + "'");
					const SPosition valuePos = posOf(peek());
					const double value = peek().Number;
					advance();
					if (key == "weight")
					{
						row.HasWeight = true;
						row.Weight = value;
						row.WeightPos = valuePos;
					}
					else
					{
						row.HasVariant = true;
						row.Variant = value;
						row.VariantPos = valuePos;
					}
				}
				else if (key == "day")
				{
					if (!row.Day.empty())
						fail(keyToken, "duplicate option 'day'");
					const SToken &value = peek();
					if (value.Kind != ETokenKind::Identifier
						|| (value.Text != "any" && value.Text != "workday" && value.Text != "festival"))
						fail(value, "expected day type 'any', 'workday' or 'festival'");
					row.Day = value.Text;
					advance();
				}
				else if (key == "p")
				{
					if (row.HasP)
						fail(keyToken, "duplicate option 'p'");
					if (peek().Kind != ETokenKind::Number)
						fail(peek(), "expected a number value for 'p'");
					row.HasP = true;
					row.P = peek().Number;
					row.PPos = posOf(peek());
					advance();
				}
				else if (key == "off")
				{
					if (!row.Off.empty())
						fail(keyToken, "duplicate option 'off'");
					const SToken &value = peek();
					if (value.Kind != ETokenKind::Identifier || !isOffModeName(value.Text))
						fail(value, "expected off mode 'walk', 'stay', 'patrol' or 'none'");
					row.Off = value.Text;
					advance();
				}
				else if (key == "posture")
				{
					if (row.HasPosture)
						fail(keyToken, "duplicate option 'posture'");
					const SToken &value = peek();
					if (value.Kind != ETokenKind::Identifier || !isSlotPostureName(value.Text))
						fail(value, "expected posture 'normal', 'sit' or 'rest'");
					row.HasPosture = true;
					row.Posture = value.Text;
					advance();
				}
				else if (key == "jog")
				{
					if (row.HasJog)
						fail(keyToken, "duplicate option 'jog'");
					if (peek().Kind != ETokenKind::Number)
						fail(peek(), "expected a number value for 'jog'");
					row.HasJog = true;
					row.Jog = peek().Number;
					row.JogPos = posOf(peek());
					advance();
				}
				else if (key == "if" || key == "unless")
				{
					const SPosition pos = posOf(peek());
					const string flag = parseGateFlagName();
					if (key == "if")
					{
						if (!row.IfFlag.empty())
							fail(keyToken, "duplicate option 'if'");
						row.IfFlag = flag;
						row.IfPos = pos;
					}
					else
					{
						if (!row.UnlessFlag.empty())
							fail(keyToken, "duplicate option 'unless'");
						row.UnlessFlag = flag;
						row.UnlessPos = pos;
					}
				}
				else
				{
					fail(keyToken, "unknown slot option '" + key + "'");
				}
			}
			expectEndOfLine();
		}

		void parseBehaviour(SScriptFile &file)
		{
			SBehaviour behaviour;
			behaviour.Pos = posOf(peek());
			advance(); // behaviour
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected behaviour name after 'behaviour'");
			behaviour.Name = name.Text;
			behaviour.NamePos = posOf(name);
			advance();
			expectEndOfLine();
			skipNewlines();
			if (atEnd() || indentOf(peek()) <= 0)
			{
				addDiagnostic(behaviour.Pos, "expected an indented block of behaviour parts");
				return;
			}
			const uint32 blockIndent = indentOf(peek());
			const size_t diagStart = _Diagnostics.size();
			uint32 partCount = 0;
			for (;;)
			{
				skipNewlines();
				if (atEnd())
					break;
				const uint32 indent = indentOf(peek());
				if (indent < blockIndent)
					break;
				if (indent > blockIndent)
				{
					addDiagnostic(peek(), "unexpected indentation");
					recover(indent);
					continue;
				}
				try
				{
					parseBehaviourPart(behaviour, blockIndent);
					++partCount;
				}
				catch (const SParseError &)
				{
					recover(blockIndent);
				}
			}
			if (partCount == 0 && _Diagnostics.size() == diagStart)
				addDiagnostic(behaviour.Pos, "expected at least one behaviour part ('on enter', 'on leave', 'every')");
			file.Behaviours.push_back(behaviour);
		}

		void parseBehaviourPart(SBehaviour &behaviour, uint32 partIndent)
		{
			const SToken &first = peek();
			if (first.Kind == ETokenKind::KwOn)
			{
				const SPosition partPos = posOf(first);
				advance();
				const SToken &which = peek();
				if (which.Kind != ETokenKind::Identifier
					|| (which.Text != "enter" && which.Text != "leave"))
					fail(which, "expected 'enter' or 'leave' after 'on' in behaviour '" + behaviour.Name + "'");
				const bool enter = which.Text == "enter";
				if (enter && behaviour.HasEnter)
					fail(partPos, "duplicate 'on enter' in behaviour '" + behaviour.Name + "'");
				if (!enter && behaviour.HasLeave)
					fail(partPos, "duplicate 'on leave' in behaviour '" + behaviour.Name + "'");
				advance();
				vector<SStmt> body;
				parseBody(partIndent, partPos, body);
				if (enter)
				{
					behaviour.HasEnter = true;
					behaviour.EnterPos = partPos;
					behaviour.EnterBody = body;
				}
				else
				{
					behaviour.HasLeave = true;
					behaviour.LeavePos = partPos;
					behaviour.LeaveBody = body;
				}
				return;
			}
			if (first.Kind == ETokenKind::Identifier && first.Text == "every")
			{
				const SPosition partPos = posOf(first);
				if (behaviour.HasEvery)
					fail(first, "duplicate 'every' in behaviour '" + behaviour.Name + "'");
				advance();
				if (atLineEnd())
					fail(peek(), "expected a duration after 'every'");
				SExpr interval = parseExpression();
				vector<SStmt> body;
				parseBody(partIndent, partPos, body);
				behaviour.HasEvery = true;
				behaviour.EveryPos = partPos;
				behaviour.EveryInterval = interval;
				behaviour.EveryBody = body;
				return;
			}
			fail(first, "expected 'on enter', 'on leave' or 'every' in behaviour '" + behaviour.Name + "'");
		}

		void parseHandler(SScriptFile &file)
		{
			SHandler handler;
			handler.Pos = posOf(peek());
			advance(); // on
			const SToken &event = peek();
			if (event.Kind != ETokenKind::Identifier)
				fail(event, "expected event name after 'on'");
			handler.Event = event.Text;
			handler.EventPos = posOf(event);
			advance();
			parseBody(0, handler.Pos, handler.Body);
			file.Handlers.push_back(handler);
		}

		void parseFunction(SScriptFile &file)
		{
			SFunction function;
			function.Pos = posOf(peek());
			advance(); // fn
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected function name after 'fn'");
			function.Name = name.Text;
			function.NamePos = posOf(name);
			advance();
			if (peek().Kind != ETokenKind::LParen)
				fail(peek(), "expected '(' after function name");
			advance();
			if (peek().Kind != ETokenKind::RParen)
			{
				bool seenDefault = false;
				for (;;)
				{
					const SToken &param = peek();
					if (param.Kind != ETokenKind::Identifier)
						fail(param, "expected parameter name");
					SParam entry;
					entry.Name = param.Text;
					entry.Pos = posOf(param);
					advance();
					if (peek().Kind == ETokenKind::Assign)
					{
						// NPC-110: default parameter value; a literal like a
						// const. Defaults are trailing: once one parameter
						// has a value, the rest need one too.
						advance();
						const SToken &value = peek();
						SExpr expr;
						if (value.Kind == ETokenKind::Number)
						{
							expr.Kind = EExprKind::Number;
							expr.Number = value.Number;
							expr.Type = EValueType::Num;
						}
						else if (value.Kind == ETokenKind::Duration)
						{
							expr.Kind = EExprKind::Duration;
							expr.Number = value.Number;
							expr.Type = EValueType::Num;
						}
						else if (value.Kind == ETokenKind::String)
						{
							expr.Kind = EExprKind::String;
							expr.Text = value.Text;
							expr.Type = EValueType::Str;
						}
						else if (value.Kind == ETokenKind::KwTrue || value.Kind == ETokenKind::KwFalse)
						{
							expr.Kind = EExprKind::Boolean;
							expr.Number = value.Kind == ETokenKind::KwTrue ? 1 : 0;
							expr.Type = EValueType::Num;
						}
						else
						{
							fail(value, "default value for parameter '" + entry.Name
								+ "' must be a number, duration, string or boolean literal");
						}
						expr.Pos = posOf(value);
						entry.HasDefault = true;
						entry.DefaultValue = std::move(expr);
						seenDefault = true;
						advance();
					}
					else if (seenDefault)
					{
						fail(param, "parameter '" + entry.Name
							+ "' needs a default value: it follows a parameter with one");
					}
					function.Params.push_back(entry);
					if (peek().Kind == ETokenKind::Comma)
					{
						advance();
						continue;
					}
					break;
				}
			}
			if (peek().Kind != ETokenKind::RParen)
				fail(peek(), "expected ')' after parameter list");
			advance();
			parseBody(0, function.Pos, function.Body);
			file.Functions.push_back(function);
		}

		// ------------------------------------------------------------------
		// Bodies and statements
		// ------------------------------------------------------------------

		void parseBody(uint32 parentIndent, const SPosition &headerPos, vector<SStmt> &out)
		{
			if (peek().Kind == ETokenKind::Colon)
			{
				advance();
				if (atLineEnd())
				{
					// `header:` followed by an indented block, as in the spec examples.
					parseBlock(parentIndent, headerPos, out);
					return;
				}
				const ETokenKind kind = peek().Kind;
				if (kind == ETokenKind::KwIf || kind == ETokenKind::KwWhile || kind == ETokenKind::KwFor)
					fail(peek(), "a compound statement cannot follow ':' on the same line");
				SStmt stmt;
				parseSimpleStatement(stmt);
				expectEndOfLine();
				out.push_back(stmt);
				return;
			}
			if (!atLineEnd())
				fail(peek(), "expected ':' or end of line after header");
			parseBlock(parentIndent, headerPos, out);
		}

		void parseBlock(uint32 parentIndent, const SPosition &headerPos, vector<SStmt> &out)
		{
			skipNewlines();
			if (atEnd() || indentOf(peek()) <= parentIndent)
			{
				addDiagnostic(headerPos, "expected an indented block");
				return;
			}
			const uint32 blockIndent = indentOf(peek());
			for (;;)
			{
				skipNewlines();
				if (atEnd())
					break;
				const uint32 indent = indentOf(peek());
				if (indent < blockIndent)
					break;
				if (indent > blockIndent)
				{
					addDiagnostic(peek(), "unexpected indentation");
					recover(indent);
					continue;
				}
				if (peek().Kind == ETokenKind::KwElse)
				{
					addDiagnostic(peek(), "'else' has no matching 'if' at this indentation");
					recover(indent);
					continue;
				}
				try
				{
					parseStatement(blockIndent, out);
				}
				catch (const SParseError &)
				{
					recover(blockIndent);
				}
			}
		}

		void parseStatement(uint32 indent, vector<SStmt> &out)
		{
			const ETokenKind kind = peek().Kind;
			if (kind == ETokenKind::KwIf)
			{
				parseIf(indent, out);
				return;
			}
			if (kind == ETokenKind::KwWhile)
			{
				parseWhile(indent, out);
				return;
			}
			if (kind == ETokenKind::KwFor)
			{
				parseFor(indent, out);
				return;
			}
			SStmt stmt;
			parseSimpleStatement(stmt);
			expectEndOfLine();
			out.push_back(stmt);
		}

		void parseIf(uint32 indent, vector<SStmt> &out)
		{
			SStmt stmt;
			stmt.Kind = EStmtKind::If;
			stmt.Pos = posOf(peek());
			advance(); // if
			stmt.Value = parseExpression();
			stmt.HasValue = true;
			parseBody(indent, stmt.Pos, stmt.Body);
			skipNewlines();
			if (!atEnd() && indentOf(peek()) == indent && peek().Kind == ETokenKind::KwElse)
			{
				const SPosition elsePos = posOf(peek());
				advance(); // else
				parseBody(indent, elsePos, stmt.Else);
			}
			out.push_back(stmt);
		}

		void parseWhile(uint32 indent, vector<SStmt> &out)
		{
			SStmt stmt;
			stmt.Kind = EStmtKind::While;
			stmt.Pos = posOf(peek());
			advance(); // while
			stmt.Value = parseExpression();
			stmt.HasValue = true;
			parseBody(indent, stmt.Pos, stmt.Body);
			out.push_back(stmt);
		}

		void parseFor(uint32 indent, vector<SStmt> &out)
		{
			SStmt stmt;
			stmt.Kind = EStmtKind::For;
			stmt.Pos = posOf(peek());
			advance(); // for
			const SToken &variable = peek();
			if (variable.Kind != ETokenKind::Identifier)
				fail(variable, "expected loop variable name after 'for'");
			stmt.Targets.push_back(variable.Text);
			stmt.TargetPositions.push_back(posOf(variable));
			advance();
			if (peek().Kind != ETokenKind::KwIn)
				fail(peek(), "expected 'in' after loop variable");
			advance();
			if (peek().Kind == ETokenKind::LBracket)
			{
				stmt.Value = parseListLiteral();
			}
			else if (peek().Kind == ETokenKind::Identifier)
			{
				SExpr list;
				list.Kind = EExprKind::Identifier;
				list.Pos = posOf(peek());
				list.Text = peek().Text;
				stmt.Value = list;
				advance();
			}
			else
			{
				fail(peek(), "expected a list literal or list name after 'in'");
			}
			stmt.HasValue = true;
			parseBody(indent, stmt.Pos, stmt.Body);
			out.push_back(stmt);
		}

		void parseSimpleStatement(SStmt &stmt)
		{
			const SToken &first = peek();
			switch (first.Kind)
			{
			case ETokenKind::KwSay:
				stmt.Kind = EStmtKind::Say;
				stmt.Pos = posOf(first);
				advance();
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			case ETokenKind::KwEmote:
				stmt.Kind = EStmtKind::Emote;
				stmt.Pos = posOf(first);
				advance();
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			case ETokenKind::KwSitDown:
				stmt.Kind = EStmtKind::SitDown;
				stmt.Pos = posOf(first);
				advance();
				return;
			case ETokenKind::KwStandUp:
				stmt.Kind = EStmtKind::StandUp;
				stmt.Pos = posOf(first);
				advance();
				return;
			case ETokenKind::KwSpawn:
				stmt.Kind = EStmtKind::Spawn;
				stmt.Pos = posOf(first);
				advance();
				return;
			case ETokenKind::KwDespawn:
				stmt.Kind = EStmtKind::Despawn;
				stmt.Pos = posOf(first);
				advance();
				if (peek().Kind == ETokenKind::Identifier && peek().Text == "immediately")
				{
					stmt.Immediate = true;
					advance();
				}
				return;
			case ETokenKind::TriggerEvent:
				stmt.Kind = EStmtKind::TriggerEvent;
				stmt.Pos = posOf(first);
				stmt.Index = (uint32)first.Number;
				advance();
				return;
			case ETokenKind::SetTimer:
				stmt.Kind = EStmtKind::SetTimer;
				stmt.Pos = posOf(first);
				stmt.Index = (uint32)first.Number;
				advance();
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			case ETokenKind::KwWait:
				stmt.Kind = EStmtKind::Wait;
				stmt.Pos = posOf(first);
				advance();
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			case ETokenKind::KwCancelWait:
				stmt.Kind = EStmtKind::CancelWait;
				stmt.Pos = posOf(first);
				advance();
				return;
			case ETokenKind::KwLocal:
			{
				stmt.Kind = EStmtKind::Local;
				stmt.Pos = posOf(first);
				advance();
				const SToken &name = peek();
				if (name.Kind != ETokenKind::Identifier)
					fail(name, "expected local variable name after 'local'");
				stmt.Targets.push_back(name.Text);
				stmt.TargetPositions.push_back(posOf(name));
				advance();
				if (peek().Kind != ETokenKind::Assign)
					fail(peek(), "expected '=' after local variable name");
				stmt.Op = "=";
				advance();
				if (atLineEnd())
					fail(peek(), "expected expression after '='");
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			}
			case ETokenKind::KwGo:
			{
				stmt.Kind = EStmtKind::Go;
				stmt.Pos = posOf(first);
				advance();
				const SToken &target = peek();
				if (target.Kind != ETokenKind::Identifier)
					fail(target, "expected behaviour name after 'go'");
				stmt.Targets.push_back(target.Text);
				stmt.TargetPositions.push_back(posOf(target));
				advance();
				return;
			}
			case ETokenKind::KwBreak:
				stmt.Kind = EStmtKind::Break;
				stmt.Pos = posOf(first);
				advance();
				return;
			case ETokenKind::KwReturn:
				stmt.Kind = EStmtKind::Return;
				stmt.Pos = posOf(first);
				advance();
				if (!atLineEnd())
				{
					stmt.Value = parseExpression();
					stmt.HasValue = true;
				}
				return;
			case ETokenKind::KwGuard:
				// NPC-110: `guard <expr>` leaves the body early when the
				// condition is false; it lowers to `if not <expr>: return`.
				stmt.Kind = EStmtKind::Guard;
				stmt.Pos = posOf(first);
				advance();
				if (atLineEnd())
					fail(peek(), "expected guard condition after 'guard'");
				stmt.Value = parseExpression();
				stmt.HasValue = true;
				return;
			case ETokenKind::Identifier:
				parseIdentifierStatement(stmt);
				return;
			default:
				fail(first, "expected statement");
			}
		}

		void parseIdentifierStatement(SStmt &stmt)
		{
			const SToken &first = peek();
			const ETokenKind next = peek(1).Kind;
			if (isAssignOp(next))
			{
				stmt.Kind = EStmtKind::Assign;
				stmt.Pos = posOf(first);
				stmt.Targets.push_back(first.Text);
				stmt.TargetPositions.push_back(posOf(first));
				advance();
				stmt.Op = operatorText(peek().Kind);
				advance();
				parseAssignmentValue(stmt);
				return;
			}
			if (next == ETokenKind::Comma)
			{
				stmt.Kind = EStmtKind::Assign;
				stmt.Pos = posOf(first);
				for (;;)
				{
					const SToken &target = peek();
					if (target.Kind != ETokenKind::Identifier)
						fail(target, "expected assignment target name");
					stmt.Targets.push_back(target.Text);
					stmt.TargetPositions.push_back(posOf(target));
					advance();
					if (peek().Kind == ETokenKind::Comma)
					{
						advance();
						continue;
					}
					break;
				}
				if (!isAssignOp(peek().Kind))
					fail(peek(), "expected assignment operator");
				stmt.Op = operatorText(peek().Kind);
				advance();
				parseAssignmentValue(stmt);
				return;
			}
			if (next == ETokenKind::LParen || next == ETokenKind::Dot)
			{
				stmt.Kind = EStmtKind::Call;
				stmt.Pos = posOf(first);
				stmt.Value = parseCallExpression();
				stmt.HasValue = true;
				return;
			}
			fail(first, "expected assignment, call, or statement keyword");
		}

		void parseAssignmentValue(SStmt &stmt)
		{
			if (peek().Kind == ETokenKind::LBracket)
				stmt.Value = parseListLiteral();
			else
				stmt.Value = parseExpression();
			stmt.HasValue = true;
		}

		// ------------------------------------------------------------------
		// Expressions
		// ------------------------------------------------------------------

		SExpr parseExpression()
		{
			return parseOr();
		}

		SExpr parseOr()
		{
			SExpr left = parseAnd();
			while (peek().Kind == ETokenKind::KwOr)
			{
				SExpr expr;
				expr.Kind = EExprKind::Binary;
				expr.Pos = posOf(peek());
				expr.Text = "or";
				advance();
				expr.Operands.push_back(std::move(left));
				expr.Operands.push_back(parseAnd());
				left = std::move(expr);
			}
			return left;
		}

		SExpr parseAnd()
		{
			SExpr left = parseNot();
			while (peek().Kind == ETokenKind::KwAnd)
			{
				SExpr expr;
				expr.Kind = EExprKind::Binary;
				expr.Pos = posOf(peek());
				expr.Text = "and";
				advance();
				expr.Operands.push_back(std::move(left));
				expr.Operands.push_back(parseNot());
				left = std::move(expr);
			}
			return left;
		}

		SExpr parseNot()
		{
			if (peek().Kind == ETokenKind::KwNot)
			{
				SExpr expr;
				expr.Kind = EExprKind::Unary;
				expr.Pos = posOf(peek());
				expr.Text = "not";
				advance();
				expr.Operands.push_back(parseNot());
				return expr;
			}
			return parseComparison();
		}

		SExpr parseComparison()
		{
			SExpr left = parseSum();
			if (isComparisonOp(peek().Kind))
			{
				SExpr expr;
				expr.Kind = EExprKind::Binary;
				expr.Pos = posOf(peek());
				expr.Text = operatorText(peek().Kind);
				advance();
				expr.Operands.push_back(std::move(left));
				expr.Operands.push_back(parseSum());
				if (isComparisonOp(peek().Kind))
					fail(peek(), "comparison does not chain; parenthesize");
				return expr;
			}
			return left;
		}

		SExpr parseSum()
		{
			SExpr left = parseProduct();
			while (peek().Kind == ETokenKind::Plus || peek().Kind == ETokenKind::Minus)
			{
				SExpr expr;
				expr.Kind = EExprKind::Binary;
				expr.Pos = posOf(peek());
				expr.Text = operatorText(peek().Kind);
				advance();
				expr.Operands.push_back(std::move(left));
				expr.Operands.push_back(parseProduct());
				left = std::move(expr);
			}
			return left;
		}

		SExpr parseProduct()
		{
			SExpr left = parseUnary();
			while (peek().Kind == ETokenKind::Star || peek().Kind == ETokenKind::Slash)
			{
				SExpr expr;
				expr.Kind = EExprKind::Binary;
				expr.Pos = posOf(peek());
				expr.Text = operatorText(peek().Kind);
				advance();
				expr.Operands.push_back(std::move(left));
				expr.Operands.push_back(parseUnary());
				left = std::move(expr);
			}
			return left;
		}

		SExpr parseUnary()
		{
			if (peek().Kind == ETokenKind::Minus)
			{
				SExpr expr;
				expr.Kind = EExprKind::Unary;
				expr.Pos = posOf(peek());
				expr.Text = "-";
				advance();
				expr.Operands.push_back(parseUnary());
				return expr;
			}
			return parsePostfix();
		}

		SExpr parsePostfix()
		{
			SExpr expr = parsePrimary();
			while (peek().Kind == ETokenKind::LBracket)
			{
				const SPosition bracketPos = posOf(peek());
				advance();
				if (!isIntegerToken(peek()))
					fail(peek(), "expected an integer list index");
				const double index = peek().Number;
				advance();
				if (peek().Kind != ETokenKind::RBracket)
					fail(peek(), "expected ']' after list index");
				advance();
				SExpr indexed;
				indexed.Kind = EExprKind::Index;
				indexed.Pos = bracketPos;
				indexed.Number = index;
				indexed.Operands.push_back(std::move(expr));
				expr = std::move(indexed);
			}
			return expr;
		}

		SExpr parsePrimary()
		{
			const SToken &token = peek();
			SExpr expr;
			switch (token.Kind)
			{
			case ETokenKind::Number:
				expr.Kind = EExprKind::Number;
				expr.Pos = posOf(token);
				expr.Number = token.Number;
				advance();
				return expr;
			case ETokenKind::Duration:
				expr.Kind = EExprKind::Duration;
				expr.Pos = posOf(token);
				expr.Number = token.Number;
				advance();
				return expr;
			case ETokenKind::String:
				expr.Kind = EExprKind::String;
				expr.Pos = posOf(token);
				expr.Text = token.Text;
				advance();
				return expr;
			case ETokenKind::KwTrue:
			case ETokenKind::KwFalse:
				expr.Kind = EExprKind::Boolean;
				expr.Pos = posOf(token);
				expr.Number = token.Kind == ETokenKind::KwTrue ? 1 : 0;
				advance();
				return expr;
			case ETokenKind::LParen:
				advance();
				expr = parseExpression();
				if (peek().Kind != ETokenKind::RParen)
					fail(peek(), "expected ')'");
				advance();
				return expr;
			case ETokenKind::Identifier:
				advance();
				if (peek().Kind == ETokenKind::LParen)
				{
					SExpr call;
					call.Kind = EExprKind::Call;
					call.Pos = posOf(token);
					call.Text = token.Text;
					parseCallArguments(call);
					return call;
				}
				if (peek().Kind == ETokenKind::Dot)
				{
					advance();
					const SToken &member = peek();
					if (member.Kind != ETokenKind::Identifier && member.Kind < ETokenKind::KwNpc)
						fail(member, "expected a function or native name after '.'");
					SExpr call;
					call.Kind = EExprKind::Call;
					call.Pos = posOf(token);
					call.Context = token.Text;
					call.Text = member.Text;
					advance();
					if (peek().Kind != ETokenKind::LParen)
						fail(peek(), "expected '(' after '" + call.Context + "." + call.Text + "'");
					parseCallArguments(call);
					return call;
				}
				expr.Kind = EExprKind::Identifier;
				expr.Pos = posOf(token);
				expr.Text = token.Text;
				return expr;
			default:
				fail(token, "expected expression, got " + describeToken(token));
				return expr;
			}
		}

		SExpr parseListLiteral()
		{
			SExpr list;
			list.Kind = EExprKind::List;
			list.Pos = posOf(peek());
			advance(); // '['
			if (peek().Kind != ETokenKind::RBracket)
			{
				for (;;)
				{
					SExpr item;
					item.Pos = posOf(peek());
					if (peek().Kind == ETokenKind::Minus)
					{
						advance();
						if (peek().Kind == ETokenKind::Number)
						{
							item.Kind = EExprKind::Number;
							item.Number = -peek().Number;
							advance();
						}
						else if (peek().Kind == ETokenKind::Duration)
						{
							item.Kind = EExprKind::Duration;
							item.Number = -peek().Number;
							advance();
						}
						else
						{
							fail(peek(), "expected a number or duration after '-' in list literal");
						}
					}
					else if (peek().Kind == ETokenKind::Number)
					{
						item.Kind = EExprKind::Number;
						item.Number = peek().Number;
						advance();
					}
					else if (peek().Kind == ETokenKind::Duration)
					{
						item.Kind = EExprKind::Duration;
						item.Number = peek().Number;
						advance();
					}
					else if (peek().Kind == ETokenKind::String)
					{
						item.Kind = EExprKind::String;
						item.Text = peek().Text;
						advance();
					}
					else if (peek().Kind == ETokenKind::KwTrue || peek().Kind == ETokenKind::KwFalse)
					{
						item.Kind = EExprKind::Boolean;
						item.Number = peek().Kind == ETokenKind::KwTrue ? 1 : 0;
						advance();
					}
					else
					{
						fail(peek(), "expected a constant list element");
					}
					list.Operands.push_back(std::move(item));
					if (peek().Kind == ETokenKind::Comma)
					{
						advance();
						continue;
					}
					break;
				}
			}
			if (peek().Kind != ETokenKind::RBracket)
				fail(peek(), "expected ',' or ']' in list literal");
			advance();
			return list;
		}

		SExpr parseCallExpression()
		{
			const SToken &name = peek();
			if (name.Kind != ETokenKind::Identifier)
				fail(name, "expected a call");
			advance();
			SExpr call;
			call.Kind = EExprKind::Call;
			call.Pos = posOf(name);
			if (peek().Kind == ETokenKind::LParen)
			{
				call.Text = name.Text;
				parseCallArguments(call);
				return call;
			}
			if (peek().Kind == ETokenKind::Dot)
			{
				advance();
				const SToken &member = peek();
				if (member.Kind != ETokenKind::Identifier && member.Kind < ETokenKind::KwNpc)
					fail(member, "expected a function or native name after '.'");
				call.Context = name.Text;
				call.Text = member.Text;
				advance();
				if (peek().Kind != ETokenKind::LParen)
					fail(peek(), "expected '(' after '" + call.Context + "." + call.Text + "'");
				parseCallArguments(call);
				return call;
			}
			fail(peek(), "expected '(' after '" + name.Text + "'");
			return call;
		}

		void parseCallArguments(SExpr &call)
		{
			// The current token is '('.
			advance();
			if (peek().Kind != ETokenKind::RParen)
			{
				for (;;)
				{
					call.Operands.push_back(parseExpression());
					if (peek().Kind == ETokenKind::Comma)
					{
						advance();
						continue;
					}
					break;
				}
			}
			if (peek().Kind != ETokenKind::RParen)
				fail(peek(), "expected ')' after call arguments");
			advance();
		}
	};
}

namespace KAI_SCRIPT
{
	void lexScript(const string &source, const string &fileName, vector<SToken> &tokens, vector<SDiagnostic> &diagnostics)
	{
		CLexer lexer(source, fileName, tokens, diagnostics);
		lexer.run();
	}

	SParseResult parseScript(const string &source, const string &fileName)
	{
		SParseResult result;
		vector<SToken> tokens;
		lexScript(source, fileName, tokens, result.Diagnostics);
		CParser parser(tokens, fileName, result.Diagnostics);
		result.File = parser.parseFile();
		result.File.SourceName = fileName;
		return result;
	}

	// saved variables per NPC (NPC-109): the semantic pass reports a further
	// declaration as a load error, so the cap is checked at script load.
	CVariable<uint32> KaiMaxSavedVars("kai", "KaiMaxSavedVars",
		"KAI: how many saved variables one script may declare for its NPC (NPC-109).",
		8, 0, true);

	string savedVarKey(uint32 instanceNumber, uint32 groupAlias, const string &name)
	{
		return string(KAI_SAVED_VAR_SET) + ":" + savedVarScopePrefix(instanceNumber, groupAlias) + name;
	}

	string savedVarScopePrefix(uint32 instanceNumber, uint32 groupAlias)
	{
		return toString(instanceNumber) + ":" + toString(groupAlias) + ":";
	}

	string encodeSavedVarValue(EValueType type, double number, const string &text)
	{
		if (type == EValueType::Str)
			return string("s") + text;
		return string("n") + toString("%.9g", number);
	}

	bool decodeSavedVarValue(const string &stored, EValueType type, double &number, string &text)
	{
		if (stored.empty())
			return false;
		if (type == EValueType::Str)
		{
			if (stored[0] != 's')
				return false;
			text = stored.substr(1);
			return true;
		}
		if (stored[0] != 'n')
			return false;
		// strict number: the same rule as the world state flag values
		const char *begin = stored.c_str() + 1;
		char *end = NULL;
		const double parsed = strtod(begin, &end);
		if (end == begin || *end != '\0')
			return false;
		number = parsed;
		return true;
	}
}
