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

#ifndef KAI_SCRIPT_H
#define KAI_SCRIPT_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

#include <map>
#include <string>
#include <vector>

/*
 * KAI script format v1: lexer and line parser (NPC-71)
 * ===================================================
 *
 * Front end of the `.kai` format specified in `doc/kai_script_format.md`
 * (NPC-70). This file holds the token stream, the de-indented syntax tree and
 * the diagnostics of the front end. It does no name or type resolution:
 * events, natives, overloads, variables and roles are checked by the semantic
 * pass (NPC-72).
 *
 *   - no flex/bison: a hand-written lexer and a recursive descent parser;
 *   - one statement per line, blocks by indentation, inline bodies after ':';
 *   - every error is a diagnostic with 1-based line and column, formatted as
 *     "<file>:<line>:<col>: <message>";
 *   - a lexical error keeps the rest of the line usable where possible; the
 *     parser recovers at the end of the failing line and skips a block that
 *     belonged to a failed header.
 *
 * The parser only checks what the grammar and the routine row syntax define.
 * Numeric ranges of routine options (weight, variant, p), duplicate NPC
 * properties, duplicate handlers and all name lookups belong to NPC-72/73.
 */

namespace KAI_SCRIPT
{
	/// Game ticks of a duration literal (10 ticks = 1 s, tick = 0.1 s).
	const uint32 KAI_SCRIPT_TICKS_PER_SECOND = 10;
	const uint32 KAI_SCRIPT_TICKS_PER_MINUTE = 600;
	const uint32 KAI_SCRIPT_TICKS_PER_HOUR = 36000;

	/// NPC-109: how many `saved` variables one script may declare for its NPC.
	/// The semantic pass rejects the declaration above it (kai_script.cpp).
	extern NLMISC::CVariable<uint32> KaiMaxSavedVars;

	/// 1-based source position (column counted in characters).
	struct SPosition
	{
		uint32 Line;
		uint32 Column;

		SPosition() : Line(0), Column(0) {}
		SPosition(uint32 line, uint32 column) : Line(line), Column(column) {}
	};

	/// One load diagnostic, formatted as "<File>:<Line>:<Column>: <Message>".
	/// NPC-111: a warning diagnostic carries `Warning` and formats with a
	/// "warning: " prefix; it never rejects the script (see `hasErrors`).
	struct SDiagnostic
	{
		std::string File;
		uint32 Line;
		uint32 Column;
		std::string Message;
		bool Warning;

		SDiagnostic() : Line(0), Column(0), Warning(false) {}
		SDiagnostic(const std::string &file, uint32 line, uint32 column, const std::string &message,
			bool warning = false)
			: File(file), Line(line), Column(column), Message(message), Warning(warning) {}

		/// "file:line:col: message", "file:line:col: warning: message" for warnings
		std::string format() const;
	};

	/// True if the list holds at least one error diagnostic. Warnings alone
	/// keep a script loadable (NPC-111).
	bool hasErrors(const std::vector<SDiagnostic> &diagnostics);

	/// Token kinds of the lexer.
	enum class ETokenKind : uint8
	{
		EndOfFile,
		Newline,
		Identifier,
		Number,
		Duration,
		Clock,
		String,

		LParen, RParen, LBracket, RBracket, Comma, Colon, Dot,
		Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign,
		Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual,
		Plus, Minus, Star, Slash,

		// Reserved words (section 6.1 of the spec).
		KwNpc, KwRole, KwPost, KwSheet, KwRoutine, KwBehaviour, KwOn, KwFn,
		KwReturn, KwIf, KwElse, KwWhile, KwFor, KwLocal, KwIn, KwBreak,
		KwAnd, KwOr, KwNot, KwTrue, KwFalse,
		KwSay, KwEmote, KwSitDown, KwStandUp, KwSpawn, KwDespawn,
		KwWait, KwCancelWait, KwGo, KwConst, KwSaved, KwParam, KwGuard,
		// Reserved word patterns: trigger_event_0..8, set_timer_t0..3.
		TriggerEvent, SetTimer
	};

	/// One token. Text holds the identifier/keyword name, the decoded string
	/// value, the numeric or clock lexeme and the punctuation spelling.
	/// Number holds the number value, the duration in game ticks, the minute
	/// of day of a clock (0..1440) and the event/timer index of the two
	/// reserved pattern tokens.
	struct SToken
	{
		ETokenKind Kind;
		uint32 Line;
		uint32 Column;
		std::string Text;
		double Number;

		SToken() : Kind(ETokenKind::EndOfFile), Line(1), Column(1), Number(0) {}
	};

	/// Tokenize `source`. The token list always ends with an EndOfFile token.
	/// Lexical errors are appended to `diagnostics` with the given file name.
	void lexScript(const std::string &source, const std::string &fileName,
		std::vector<SToken> &tokens, std::vector<SDiagnostic> &diagnostics);

	/// Static value types of the script language (section 5.7 of the spec).
	/// Unknown marks a value whose type could not be resolved because of an
	/// earlier error; Void is the type of a call statement or a procedure.
	enum class EValueType : uint8
	{
		Unknown,
		Num,
		Str,
		Ctx,
		Void
	};

	/// Syntax tree of one expression. Operands: unary 1, binary 2, call the
	/// arguments in order, list the constant elements, index the indexed
	/// expression (the constant index is in Number).
	enum class EExprKind : uint8
	{
		Number,
		Duration,
		String,
		Boolean,
		Identifier,
		List,
		Unary,
		Binary,
		Call,
		Index
	};

	struct SExpr
	{
		EExprKind Kind;
		SPosition Pos;
		double Number;          // Number value, duration ticks, boolean 0/1, index
		std::string Text;       // Identifier name, string value, operator, call name
		std::string Context;    // Call context of `ctx.call(...)`, empty otherwise
		std::string ContextLocalStorage; // Compiler slot when the call context is a local (NPC-106)
		std::vector<SExpr> Operands;

		// Filled by analyzeScript (NPC-72):
		EValueType Type;        // resolved type; List holds the element type
		std::string Signature;  // resolved native signature of a Call, e.g. getAggroListSize_f_f
		std::string LocalStorage; // Compiler slot of a local variable read (NPC-106)
		bool IsUserFunction;    // Call resolved to a fn of the file
		bool IsListReference;   // Identifier naming a list binding
		std::vector<EValueType> OutTypes; // Call results: 1 for a value, k for a tuple, 0 for none

		SExpr() : Kind(EExprKind::Number), Pos(), Number(0), Type(EValueType::Unknown),
			IsUserFunction(false), IsListReference(false) {}
	};

	/// Statement kinds. Value is set (HasValue) for Assign, Call, Say, Emote,
	/// SetTimer, Wait, Return with an expression, If, While and For.
	enum class EStmtKind : uint8
	{
		Assign,         // Targets[0] Op= Value; Value is a List for a list binding
		Local,          // Targets[0] = Value; local block-scoped variable (NPC-106)
		Call,           // Value is the Call expression
		Say,
		Emote,
		SitDown,
		StandUp,
		Spawn,
		Despawn,
		TriggerEvent,   // Index 0..8
		SetTimer,       // Index 0..3, Value is the timer expression
		Wait,           // Value is the duration expression (NPC-91)
		CancelWait,     // ends the outstanding wait of the group (NPC-91)
		Go,             // Targets[0] is the target behaviour name (NPC-92)
		Break,
		Return,
		Guard,          // Value condition; leaves the body early (NPC-110)
		If,             // Value condition, Body, Else
		While,          // Value condition, Body
		For             // Targets[0] loop variable, Value iterable (Identifier or List), Body
	};

	struct SStmt
	{
		EStmtKind Kind;
		SPosition Pos;
		std::vector<std::string> Targets;
		std::vector<SPosition> TargetPositions;
		std::vector<std::string> TargetLocalStorages; // Per target: compiler slot of a local, empty otherwise (NPC-106)
		std::string Op;             // Assignment operator: =, +=, -=, *=, /=
		SExpr Value;
		bool HasValue;
		std::vector<SStmt> Body;
		std::vector<SStmt> Else;
		bool Immediate;             // despawn immediately
		uint32 Index;               // TriggerEvent / SetTimer index

		SStmt() : Kind(EStmtKind::Say), Pos(), HasValue(false), Immediate(false), Index(0) {}
	};

	/// One line of the npc block. Name is "role", "post", "sheet", "offduty", "swim" or "allow_free".
	struct SNpcProperty
	{
		std::string Name;
		std::string Value;
		SPosition Pos;
		SPosition ValuePos;

		SNpcProperty() : Pos(), ValuePos() {}
	};

	/// One script parameter of the npc block (NPC-108): `param name = <literal>`.
	/// The value is the literal itself (number, duration, string or boolean)
	/// and may be overridden by the `template` line of the routine table.
	struct SNpcParam
	{
		std::string Name;
		SExpr Value;
		SPosition Pos;
		SPosition NamePos;
		SPosition ValuePos;

		SNpcParam() : Pos(), NamePos(), ValuePos() {}
	};

	struct SNpcSection
	{
		std::string Alias;
		SPosition Pos;
		SPosition AliasPos;
		std::vector<SNpcProperty> Properties;
		std::vector<SNpcParam> Params;

		SNpcSection() : Pos(), AliasPos() {}
	};

	/// One routine row. Waypoint and Zone are "-" when the row has none.
	/// Weight, Variant and Probability are set when the option was written;
	/// their ranges are validated by the schedule loader (NPC-73).
	struct SRoutineRow
	{
		SPosition Pos;
		uint16 FromMinute;      // 0..1440
		uint16 ToMinute;        // 0..1440
		std::string Activity;
		std::string Waypoint;
		std::string Zone;
		bool HasWeight;
		double Weight;
		SPosition WeightPos;
		bool HasVariant;
		double Variant;
		SPosition VariantPos;
		std::string Day;        // empty when the option was not written
		std::string Off;        // offscreen mode (walk, stay, patrol, none), empty when not written
		bool HasPosture;        // posture option written (NPC-135)
		std::string Posture;    // normal, sit, rest; empty when the option was not written
		bool HasJog;            // jog option written (NPC-250)
		double Jog;             // deterministic jog chance 0..1
		SPosition JogPos;
		std::string IfFlag;     // world state gate (NPC-62), empty when not written
		SPosition IfPos;
		std::string UnlessFlag; // negated world state gate (NPC-62), empty when not written
		SPosition UnlessPos;
		bool HasP;
		double P;
		SPosition PPos;

		SRoutineRow() : Pos(), FromMinute(0), ToMinute(0), HasWeight(false), Weight(1),
			HasVariant(false), Variant(0), HasPosture(false), HasJog(false), Jog(0), HasP(false), P(1) {}
	};

	/// One `name=value` option of the `template` line of the routine block
	/// (NPC-108). The value is a literal; `template` is contextual, so the
	/// line stays script syntax and is lowered to a table template line.
	struct STemplateOption
	{
		std::string Name;
		SExpr Value;
		SPosition Pos;
		SPosition NamePos;
		SPosition ValuePos;

		STemplateOption() : Pos(), NamePos(), ValuePos() {}
	};

	struct SRoutineSection
	{
		SPosition Pos;
		bool HasTemplate;
		SPosition TemplatePos;
		std::vector<STemplateOption> TemplateOptions;
		std::vector<SRoutineRow> Rows;

		SRoutineSection() : Pos(), HasTemplate(false), TemplatePos() {}
	};

	struct SHandler
	{
		SPosition Pos;
		SPosition EventPos;
		std::string Event;
		std::vector<SStmt> Body;

		SHandler() : Pos(), EventPos() {}
	};

	struct SParam
	{
		std::string Name;
		SPosition Pos;
		// Default parameter value (NPC-110): `name = <literal>` in the fn
		// header. Defaults are trailing; a call that omits them uses them.
		bool HasDefault;
		SExpr DefaultValue;

		SParam() : Pos(), HasDefault(false) {}
	};

	struct SFunction
	{
		SPosition Pos;
		SPosition NamePos;
		std::string Name;
		std::vector<SParam> Params;
		std::vector<SStmt> Body;

		// Filled by analyzeScript (NPC-72):
		EValueType ReturnType; // Void for a procedure
		bool ReturnsValue;     // true for a value function
		std::vector<EValueType> ParamTypes;

		SFunction() : Pos(), NamePos(), ReturnType(EValueType::Unknown), ReturnsValue(false) {}
	};

	/// One named behaviour (NPC-92): the Gothic state shape with optional
	/// entry, exit and repeating loop bodies. Every body has a source
	/// position so diagnostics point at the part header.
	struct SBehaviour
	{
		SPosition Pos;
		SPosition NamePos;
		std::string Name;
		bool HasEnter;
		SPosition EnterPos;
		std::vector<SStmt> EnterBody;
		bool HasLeave;
		SPosition LeavePos;
		std::vector<SStmt> LeaveBody;
		bool HasEvery;
		SPosition EveryPos;
		SExpr EveryInterval;
		std::vector<SStmt> EveryBody;

		SBehaviour() : Pos(), NamePos(), HasEnter(false), EnterPos(), HasLeave(false),
			LeavePos(), HasEvery(false), EveryPos() {}
	};

	/// One file-level constant (NPC-107): `const NAME = <number, duration,
	/// string or boolean literal>`. The value expression is the literal
	/// itself, Type already set by the parser.
	struct SConstDecl
	{
		SPosition Pos;
		std::string Name;
		SExpr Value;

		SConstDecl() : Pos() {}
	};

	/// One file-level saved variable (NPC-109): `saved name = <expr>`. The name
	/// is an ordinary group variable (the handlers read and write it like any
	/// other variable); the runtime additionally keeps its value in the
	/// persistent stream of the group (savedVarKey below) and reloads it when
	/// the group is bound again. The initializer only runs when the stream
	/// holds no value of the right type yet.
	struct SSavedDecl
	{
		SPosition Pos;
		std::string Name;
		SExpr Value;

		// Filled by analyzeScript (NPC-109): the constant seed value the
		// runtime writes when the stream holds no value of this type yet.
		// Only a literal (number, duration, string, boolean, signed literal)
		// or the name of a const is accepted as initializer, so an analyzed
		// declaration always holds a seed.
		EValueType Type;
		double Number;
		std::string Text;

		SSavedDecl() : Pos(), Type(EValueType::Unknown), Number(0) {}
	};

	/// One saved variable as the compiler records it for the runtime
	/// (NPC-109): the declared name, its type (Num or Str) and the constant
	/// seed of the declaration.
	struct SKaiSavedVar
	{
		std::string Name;
		EValueType Type;
		double Num;
		std::string Str;

		SKaiSavedVar() : Type(EValueType::Unknown), Num(0) {}
	};

	/// NPC-109: saved variables live in the persistent variable store of
	/// CAIScriptDataManager, in their own named set, next to the gossip digest
	/// of NPC-67b and the world state flags of NPC-62. The store splits the
	/// key at the first colon: "<set>:<variable>".
	const char *const KAI_SAVED_VAR_SET = "kai_saved";

	/// Key of one saved variable of one NPC in that store: the variable name is
	/// "<instance number>:<group alias>:<script name>", so every value stays
	/// bound to the group that declared it.
	std::string savedVarKey(uint32 instanceNumber, uint32 groupAlias, const std::string &name);

	/// Variable name of savedVarKey without the set name, for scanning the set.
	std::string savedVarScopePrefix(uint32 instanceNumber, uint32 groupAlias);

	/// Typed stream value: "n<num>" for a num variable, "s<text>" for a str
	/// variable. Decoding fails when the stored tag does not match the declared
	/// type, so a redeclared variable re-runs its initializer.
	std::string encodeSavedVarValue(EValueType type, double number, const std::string &text);
	bool decodeSavedVarValue(const std::string &stored, EValueType type, double &number, std::string &text);

	/// Parsed file. Handlers, functions and behaviours keep source order.
	/// analyzeScript fills the annotations, File.VariableTypes and
	/// File.SourceName.
	struct SScriptFile
	{
		bool HasNpc;
		SNpcSection Npc;
		bool HasRoutine;
		SRoutineSection Routine;
		std::vector<SHandler> Handlers;
		std::vector<SFunction> Functions;
		std::vector<SBehaviour> Behaviours;
		std::vector<SConstDecl> Consts;
		std::vector<SSavedDecl> Saveds;
		std::string SourceName;
		std::map<std::string, EValueType> VariableTypes;

		SScriptFile() : HasNpc(false), HasRoutine(false) {}
	};

	struct SParseResult
	{
		SScriptFile File;
		std::vector<SDiagnostic> Diagnostics;

		bool ok() const { return !hasErrors(Diagnostics); }
	};

	/// Lex and parse one script. Never throws on bad input: errors are in
	/// Diagnostics with 1-based line and column.
	SParseResult parseScript(const std::string &source, const std::string &fileName);

	/// Semantic pass (NPC-72) on a parsed file: resolves events, functions and
	/// native calls against the existing tables, checks arity, overloads, types,
	/// variables, lists, returns, loops and the npc properties. The annotations
	/// on the syntax tree (SExpr::Type, Signature, SFunction::ReturnType, ...)
	/// and File.VariableTypes are filled in place. Errors are appended to
	/// Diagnostics as "<file>:<line>:<col>: <message>" and the whole file is
	/// rejected. Returns true when the pass added no error.
	bool analyzeScript(SScriptFile &file, std::vector<SDiagnostic> &diagnostics);
}

#endif // KAI_SCRIPT_H
