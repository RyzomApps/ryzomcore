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

#include "kai_script_compile.h"
#include "kai_roles.h"

#include "nel/misc/string_mapper.h"

#include <cstring>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>

using namespace std;
using namespace NLMISC;
using namespace KAI_SCRIPT;
using namespace AIVM;

namespace
{
	size_t stringWord(const string &text)
	{
		TStringId id = CStringMapper::map(text);
		size_t word = 0;
		memcpy(&word, &id, sizeof(id));
		return word;
	}

	const string &unmapWord(size_t word)
	{
		TStringId id = NULL;
		memcpy(&id, &word, sizeof(id) < sizeof(word) ? sizeof(id) : sizeof(word));
		return CStringMapper::unmap(id);
	}

	string formatFloat(float value)
	{
		ostringstream stream;
		stream.imbue(locale::classic());
		stream << setprecision(9) << value;
		return stream.str();
	}

	string formatProbability(double value)
	{
		// The schedule loader parses p by hand without exponents; a fixed
		// decimal with float precision always parses back to the same float.
		ostringstream stream;
		stream.imbue(locale::classic());
		stream << fixed << setprecision(9) << value;
		return stream.str();
	}

	string formatInteger(double value)
	{
		long long rounded = (long long)(value + (value >= 0.0 ? 0.5 : -0.5));
		ostringstream stream;
		stream.imbue(locale::classic());
		stream << rounded;
		return stream.str();
	}

	string escapeText(const string &text)
	{
		string out;
		for (size_t i = 0; i < text.size(); ++i)
		{
			const char c = text[i];
			switch (c)
			{
			case '\\': out += "\\\\"; break;
			case '"': out += "\\\""; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default: out += c; break;
			}
		}
		return out;
	}

	string clockText(uint16 minute)
	{
		const uint32 hours = (uint32)minute / 60;
		const uint32 mins = (uint32)minute % 60;
		char buf[6];
		buf[0] = (char)('0' + (hours / 10) % 10);
		buf[1] = (char)('0' + hours % 10);
		buf[2] = ':';
		buf[3] = (char)('0' + (mins / 10) % 10);
		buf[4] = (char)('0' + mins % 10);
		buf[5] = 0;
		return string(buf);
	}

	class CKaiScriptCompiler
	{
	public:
		CKaiScriptCompiler(const SScriptFile &file, vector<SDiagnostic> &diagnostics)
			: _File(file), _Diagnostics(diagnostics), _Group(NULL), _Function(NULL),
			  _Failed(false)
		{
		}

		bool compile(SKaiCompiledGroup &group)
		{
			_Group = &group;
			group = SKaiCompiledGroup();
			compileNpc();
			if (_Failed)
				return false;
			compileRoutine();
			if (_Failed)
				return false;
			validateNpcRole();
			if (_Failed)
				return false;
			compileFunctionFragments();
			if (_Failed)
				return false;
			compileHandlers();
			if (_Failed)
				return false;
			return _Diagnostics.empty();
		}

	private:
		const SScriptFile &_File;
		vector<SDiagnostic> &_Diagnostics;
		SKaiCompiledGroup *_Group;
		const SFunction *_Function;
		bool _Failed;
		vector<size_t> _Code;
		vector<vector<size_t> > _BreakJumps;
		vector<size_t> _ReturnJumps;
		vector<map<string, vector<SExpr> > > _ListScopes;
		vector<vector<size_t> > _FunctionFragments;

		void error(const SPosition &pos, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File.SourceName, pos.Line, pos.Column, message));
			_Failed = true;
		}

		// --------------------------------------------------------------
		// NPC properties and routine
		// --------------------------------------------------------------

		void compileNpc()
		{
			_Group->Role = "npc";
			if (!_File.HasNpc)
				return;
			_Group->Alias = _File.Npc.Alias;
			for (size_t i = 0; i < _File.Npc.Properties.size(); ++i)
			{
				const SNpcProperty &prop = _File.Npc.Properties[i];
				if (prop.Name == "role")
					_Group->Role = prop.Value;
				else if (prop.Name == "post")
				{
					_Group->HasPost = true;
					_Group->Post = prop.Value;
				}
				else if (prop.Name == "sheet")
				{
					_Group->HasSheet = true;
					_Group->Sheet = prop.Value;
				}
			}
		}

		void compileRoutine()
		{
			if (!_File.HasRoutine)
				return;
			string table;
			map<pair<uint16, uint16>, uint32> slotCounts;
			for (size_t i = 0; i < _File.Routine.Rows.size(); ++i)
			{
				const SRoutineRow &row = _File.Routine.Rows[i];
				const pair<uint16, uint16> slot(row.FromMinute, row.ToMinute);
				const uint32 autoVariant = slotCounts[slot]++;
				uint32 variant = autoVariant;
				if (row.HasVariant)
					variant = (uint32)row.Variant;
				string line = clockText(row.FromMinute) + ";" + clockText(row.ToMinute)
					+ ";" + row.Activity + ";" + row.Waypoint + ";" + row.Zone;
				line += ";variant=" + formatInteger((double)variant);
				if (row.HasWeight)
					line += ";weight=" + formatInteger(row.Weight);
				if (!row.Day.empty())
					line += ";day=" + row.Day;
				if (row.HasP)
					line += ";p=" + formatProbability(row.P);
				if (!row.Off.empty())
					line += ";off=" + row.Off;
				table += line + "\n";
			}

			KAI_SCHEDULE::SKaiSchedule schedule;
			string errorText;
			if (!KAI_SCHEDULE::parseTable(table, "", schedule, errorText))
			{
				// The schedule loader formats errors as "line <n>: <message>"
				// for a nameless source. Map the table line back to the script
				// routine row that produced it.
				uint32 tableLine = 0;
				string message = errorText;
				if (errorText.compare(0, 5, "line ") == 0)
				{
					size_t pos = 5;
					while (pos < errorText.size() && errorText[pos] >= '0' && errorText[pos] <= '9')
					{
						tableLine = tableLine * 10 + (uint32)(errorText[pos] - '0');
						++pos;
					}
					const size_t colon = errorText.find(':', pos);
					if (colon != string::npos)
						message = errorText.substr(colon + 2);
				}
				SPosition pos = _File.Routine.Pos;
				if (tableLine >= 1 && tableLine <= _File.Routine.Rows.size())
					pos = _File.Routine.Rows[tableLine - 1].Pos;
				error(pos, message);
				return;
			}
			_Group->HasRoutine = true;
			_Group->Schedule = schedule;
		}

		void validateNpcRole()
		{
			KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
			if (!KAI_ROLES::roleFromName(_Group->Role, role))
			{
				SPosition pos = _File.HasNpc ? _File.Npc.Pos : SPosition();
				for (size_t i = 0; i < _File.Npc.Properties.size(); ++i)
				{
					if (_File.Npc.Properties[i].Name == "role")
					{
						pos = _File.Npc.Properties[i].ValuePos;
						break;
					}
				}
				error(pos, "unknown role '" + _Group->Role + "'");
				return;
			}
			if (!KAI_ROLES::isAnchoredRole(role))
				return;

			const string post = _Group->HasPost ? _Group->Post : string();
			const KAI_SCHEDULE::SKaiSchedule empty;
			const KAI_SCHEDULE::SKaiSchedule &schedule = _Group->HasRoutine ? _Group->Schedule : empty;
			KAI_ROLES::SRoleRules rules;
			string errorText;
			size_t badRow = (size_t)-1;
			if (KAI_ROLES::validateSchedule(role, post, schedule, rules, errorText, &badRow))
				return;

			SPosition pos = _File.HasNpc ? _File.Npc.Pos : SPosition();
			if (badRow < _File.Routine.Rows.size())
				pos = _File.Routine.Rows[badRow].Pos;
			else
			{
				for (size_t i = 0; i < _File.Npc.Properties.size(); ++i)
				{
					if (_File.Npc.Properties[i].Name == "post")
					{
						pos = _File.Npc.Properties[i].ValuePos;
						break;
					}
				}
			}
			error(pos, errorText);
		}

		// --------------------------------------------------------------
		// Code emission helpers
		// --------------------------------------------------------------

		void emitWord(size_t word)
		{
			_Code.push_back(word);
		}

		size_t emitJump(CScriptVM::EOpcode op)
		{
			const size_t index = _Code.size();
			_Code.push_back((size_t)op);
			_Code.push_back(0);
			return index;
		}

		void patchJump(size_t jumpIndex, size_t target)
		{
			_Code[jumpIndex + 1] = target - (jumpIndex + 1);
		}

		void emitOp(CScriptVM::EOpcode op)
		{
			_Code.push_back((size_t)op);
		}

		void emitFloat(float value)
		{
			emitOp(CScriptVM::PUSH_ON_STACK);
			_Code.push_back(floatToOpcode(value));
		}

		void emitString(const string &text)
		{
			emitOp(CScriptVM::PUSH_STRING);
			emitWord(stringWord(text));
		}

		void emitVarRead(const string &name, EValueType type)
		{
			switch (type)
			{
			case EValueType::Str:
				emitOp(CScriptVM::PUSH_STR_VAR_VAL);
				break;
			case EValueType::Ctx:
				emitOp(CScriptVM::PUSH_CTX_VAR_VAL);
				break;
			default:
				emitOp(CScriptVM::PUSH_VAR_VAL);
				break;
			}
			emitWord(stringWord(name));
		}

		void emitVarWrite(const string &name, EValueType type)
		{
			switch (type)
			{
			case EValueType::Str:
				emitOp(CScriptVM::SET_STR_VAR_VAL);
				break;
			case EValueType::Ctx:
				emitOp(CScriptVM::SET_CTX_VAR_VAL);
				break;
			default:
				emitOp(CScriptVM::SET_VAR_VAL);
				break;
			}
			emitWord(stringWord(name));
		}

		void emitNativeCall(const string &name, const string &inParams, const string &outParams)
		{
			emitOp(CScriptVM::NATIVE_CALL);
			emitWord(stringWord(name));
			emitWord(0); // concrete signatures only, no vararg mode
			emitWord(stringWord(inParams));
			emitWord(stringWord(outParams));
		}

		void emitCallContext(const string &context)
		{
			if (context.empty() || context == "this")
			{
				emitOp(CScriptVM::PUSH_THIS);
				return;
			}
			if (context == "parent" || context == "caller")
			{
				emitOp(CScriptVM::PUSH_GROUP);
				emitWord(stringWord(context));
				return;
			}
			emitOp(CScriptVM::PUSH_CTX_VAR_VAL);
			emitWord(stringWord(targetStorage(context)));
		}

		// --------------------------------------------------------------
		// Names, parameters and list bindings
		// --------------------------------------------------------------

		int findParam(const string &name) const
		{
			if (!_Function)
				return -1;
			for (size_t i = 0; i < _Function->Params.size(); ++i)
			{
				if (_Function->Params[i].Name == name)
					return (int)i;
			}
			return -1;
		}

		string paramStorage(const SFunction &fn, size_t paramIndex) const
		{
			return "__kai_fn_" + fn.Name + "_" + fn.Params[paramIndex].Name;
		}

		string returnStorage(const SFunction &fn) const
		{
			return "__kai_fn_" + fn.Name + "_ret";
		}

		string targetStorage(const string &name) const
		{
			const int param = findParam(name);
			if (param >= 0 && _Function)
				return paramStorage(*_Function, (size_t)param);
			return name;
		}

		void pushListScope()
		{
			_ListScopes.push_back(map<string, vector<SExpr> >());
		}

		void popListScope()
		{
			if (!_ListScopes.empty())
				_ListScopes.pop_back();
		}

		const vector<SExpr> *findList(const string &name) const
		{
			for (size_t i = _ListScopes.size(); i > 0; --i)
			{
				map<string, vector<SExpr> >::const_iterator found = _ListScopes[i - 1].find(name);
				if (found != _ListScopes[i - 1].end())
					return &found->second;
			}
			return NULL;
		}

		bool splitSignature(const SExpr &call, string &inParams, string &outParams)
		{
			const string &full = call.Signature;
			const size_t pos2 = full.rfind('_');
			if (pos2 == string::npos || pos2 == 0)
				return false;
			const size_t pos1 = full.rfind('_', pos2 - 1);
			if (pos1 == string::npos || pos1 == 0)
				return false;
			inParams = full.substr(pos1 + 1, pos2 - pos1 - 1);
			outParams = full.substr(pos2 + 1);
			return true;
		}

		const SFunction *findFunction(const string &name) const
		{
			for (size_t i = 0; i < _File.Functions.size(); ++i)
			{
				if (_File.Functions[i].Name == name)
					return &_File.Functions[i];
			}
			return NULL;
		}

		// --------------------------------------------------------------
		// Expressions and statements
		// --------------------------------------------------------------

		void compileExpr(const SExpr &expr)
		{
			if (_Failed)
				return;
			switch (expr.Kind)
			{
			case EExprKind::Number:
			case EExprKind::Duration:
			case EExprKind::Boolean:
				emitFloat((float)expr.Number);
				return;
			case EExprKind::String:
				emitString(expr.Text);
				return;
			case EExprKind::Identifier:
			{
				if (expr.Text == "this")
				{
					emitOp(CScriptVM::PUSH_THIS);
					return;
				}
				if (expr.Text == "parent" || expr.Text == "caller")
				{
					emitOp(CScriptVM::PUSH_GROUP);
					emitWord(stringWord(expr.Text));
					return;
				}
				emitVarRead(targetStorage(expr.Text), expr.Type);
				return;
			}
			case EExprKind::Unary:
			{
				if (expr.Operands.size() != 1)
				{
					error(expr.Pos, "invalid unary expression");
					return;
				}
				compileExpr(expr.Operands[0]);
				if (expr.Text == "not")
				{
					emitOp(CScriptVM::NOT);
				}
				else if (expr.Text == "-")
				{
					emitFloat(-1.0f);
					emitOp(CScriptVM::MUL);
				}
				else
				{
					error(expr.Pos, "unsupported unary operator '" + expr.Text + "'");
				}
				return;
			}
			case EExprKind::Binary:
			{
				if (expr.Operands.size() != 2)
				{
					error(expr.Pos, "invalid binary expression");
					return;
				}
				compileExpr(expr.Operands[0]);
				compileExpr(expr.Operands[1]);
				if (_Failed)
					return;
				if (expr.Text == "==")
					emitOp(CScriptVM::EQ);
				else if (expr.Text == "!=")
					emitOp(CScriptVM::NEQ);
				else if (expr.Text == "<")
					emitOp(CScriptVM::INF);
				else if (expr.Text == "<=")
					emitOp(CScriptVM::INFEQ);
				else if (expr.Text == ">")
					emitOp(CScriptVM::SUP);
				else if (expr.Text == ">=")
					emitOp(CScriptVM::SUPEQ);
				else if (expr.Text == "and")
					emitOp(CScriptVM::AND);
				else if (expr.Text == "or")
					emitOp(CScriptVM::OR);
				else if (expr.Text == "+")
					emitOp(expr.Type == EValueType::Str ? CScriptVM::CONCAT : CScriptVM::ADD);
				else if (expr.Text == "-")
					emitOp(CScriptVM::SUB);
				else if (expr.Text == "*")
					emitOp(CScriptVM::MUL);
				else if (expr.Text == "/")
					emitOp(CScriptVM::DIV);
				else
					error(expr.Pos, "unsupported binary operator '" + expr.Text + "'");
				return;
			}
			case EExprKind::Index:
			{
				if (expr.Operands.size() != 1 || expr.Operands[0].Kind != EExprKind::Identifier)
				{
					error(expr.Pos, "only a list name can be indexed");
					return;
				}
				const string &name = expr.Operands[0].Text;
				const vector<SExpr> *list = findList(name);
				if (!list)
				{
					error(expr.Pos, "unknown list '" + name + "'");
					return;
				}
				const int index = (int)expr.Number;
				if (index < 0 || (size_t)index >= list->size())
				{
					error(expr.Pos, "list index out of range for '" + name + "'");
					return;
				}
				compileExpr((*list)[(size_t)index]);
				return;
			}
			case EExprKind::Call:
				compileCall(expr, true);
				return;
			case EExprKind::List:
				error(expr.Pos, "list literal is only allowed in a list binding, a 'for' loop or an index");
				return;
			}
			error(expr.Pos, "unsupported expression");
		}

		void compileCall(const SExpr &call, bool wantResult)
		{
			if (_Failed)
				return;
			if (call.IsUserFunction)
			{
				const SFunction *fn = findFunction(call.Text);
				if (!fn)
				{
					error(call.Pos, "unknown function '" + call.Text + "'");
					return;
				}
				if (call.Operands.size() != fn->Params.size())
				{
					error(call.Pos, "wrong argument count for '" + call.Text + "'");
					return;
				}
				for (size_t i = 0; i < call.Operands.size(); ++i)
				{
					compileExpr(call.Operands[i]);
					if (_Failed)
						return;
					const EValueType paramType = i < fn->ParamTypes.size() ? fn->ParamTypes[i] : call.Operands[i].Type;
					emitVarWrite(paramStorage(*fn, i), paramType);
				}
				emitCallContext(call.Context);
				emitOp(CScriptVM::CALL);
				emitWord(stringWord(call.Text));
				if (wantResult && fn->ReturnsValue)
					emitVarRead(returnStorage(*fn), fn->ReturnType);
				return;
			}

			for (size_t i = 0; i < call.Operands.size(); ++i)
			{
				compileExpr(call.Operands[i]);
				if (_Failed)
					return;
			}
			emitCallContext(call.Context);
			string inParams;
			string outParams;
			if (!splitSignature(call, inParams, outParams))
			{
				error(call.Pos, "invalid native signature for '" + call.Text + "'");
				return;
			}
			emitNativeCall(call.Text, inParams, outParams);
		}

		void compileVerb(const char *name, const string &inParams, const string &outParams)
		{
			emitOp(CScriptVM::PUSH_THIS);
			emitNativeCall(name, inParams, outParams);
		}

		void compileStmt(const SStmt &stmt)
		{
			if (_Failed)
				return;
			switch (stmt.Kind)
			{
			case EStmtKind::Assign:
				compileAssign(stmt);
				return;
			case EStmtKind::Call:
				compileCall(stmt.Value, false);
				return;
			case EStmtKind::Say:
				compileExpr(stmt.Value);
				if (_Failed)
					return;
				emitString("say");
				compileVerb("npcSay", "ss", "");
				return;
			case EStmtKind::Emote:
				compileExpr(stmt.Value);
				if (_Failed)
					return;
				compileVerb("emote", "s", "");
				return;
			case EStmtKind::SitDown:
				compileVerb("sitDown", "", "");
				return;
			case EStmtKind::StandUp:
				compileVerb("standUp", "", "");
				return;
			case EStmtKind::Spawn:
				compileVerb("spawn", "", "");
				return;
			case EStmtKind::Despawn:
				emitFloat(stmt.Immediate ? 1.0f : 0.0f);
				compileVerb("despawn", "f", "");
				return;
			case EStmtKind::TriggerEvent:
				emitFloat((float)stmt.Index);
				compileVerb("setEvent", "f", "");
				return;
			case EStmtKind::SetTimer:
				compileExpr(stmt.Value);
				if (_Failed)
					return;
				emitFloat((float)stmt.Index);
				compileVerb("setTimer", "ff", "");
				return;
			case EStmtKind::Break:
			{
				if (_BreakJumps.empty())
				{
					error(stmt.Pos, "'break' outside a loop");
					return;
				}
				const size_t jump = emitJump(CScriptVM::JUMP);
				_BreakJumps.back().push_back(jump);
				return;
			}
			case EStmtKind::Return:
			{
				if (!_Function)
				{
					error(stmt.Pos, "'return' outside a function");
					return;
				}
				if (stmt.HasValue)
				{
					compileExpr(stmt.Value);
					if (_Failed)
						return;
					emitVarWrite(returnStorage(*_Function), _Function->ReturnType);
				}
				_ReturnJumps.push_back(emitJump(CScriptVM::JUMP));
				return;
			}
			case EStmtKind::If:
				compileIf(stmt);
				return;
			case EStmtKind::While:
				compileWhile(stmt);
				return;
			case EStmtKind::For:
				compileFor(stmt);
				return;
			}
			error(stmt.Pos, "unsupported statement");
		}

		void compileAssign(const SStmt &stmt)
		{
			if (stmt.Value.Kind == EExprKind::List)
			{
				if (stmt.Targets.size() != 1 || _ListScopes.empty())
				{
					error(stmt.Pos, "invalid list binding");
					return;
				}
				_ListScopes.back()[stmt.Targets[0]] = stmt.Value.Operands;
				return;
			}
			if (stmt.Targets.size() > 1)
			{
				compileCall(stmt.Value, true);
				if (_Failed)
					return;
				for (size_t i = 0; i < stmt.Targets.size(); ++i)
				{
					EValueType type = i < stmt.Value.OutTypes.size() ? stmt.Value.OutTypes[i] : EValueType::Num;
					emitVarWrite(targetStorage(stmt.Targets[i]), type);
				}
				return;
			}
			if (stmt.Targets.empty())
				return;
			const string storage = targetStorage(stmt.Targets[0]);
			if (stmt.Op == "=")
			{
				compileExpr(stmt.Value);
				if (_Failed)
					return;
				emitVarWrite(storage, stmt.Value.Type);
				return;
			}
			CScriptVM::EOpcode op = CScriptVM::ADD;
			if (stmt.Op == "-=")
				op = CScriptVM::SUB;
			else if (stmt.Op == "*=")
				op = CScriptVM::MUL;
			else if (stmt.Op == "/=")
				op = CScriptVM::DIV;
			else if (stmt.Op != "+=")
			{
				error(stmt.Pos, "unsupported assignment operator '" + stmt.Op + "'");
				return;
			}
			emitVarRead(storage, EValueType::Num);
			compileExpr(stmt.Value);
			if (_Failed)
				return;
			emitOp(op);
			emitVarWrite(storage, EValueType::Num);
		}

		void compileBlock(const vector<SStmt> &body)
		{
			pushListScope();
			for (size_t i = 0; i < body.size(); ++i)
			{
				compileStmt(body[i]);
				if (_Failed)
					break;
			}
			popListScope();
		}

		void compileIf(const SStmt &stmt)
		{
			compileExpr(stmt.Value);
			if (_Failed)
				return;
			const size_t falseJump = emitJump(CScriptVM::JE);
			compileBlock(stmt.Body);
			if (_Failed)
				return;
			if (stmt.Else.empty())
			{
				patchJump(falseJump, _Code.size());
				return;
			}
			const size_t endJump = emitJump(CScriptVM::JUMP);
			patchJump(falseJump, _Code.size());
			compileBlock(stmt.Else);
			if (_Failed)
				return;
			patchJump(endJump, _Code.size());
		}

		void compileWhile(const SStmt &stmt)
		{
			const size_t loopStart = _Code.size();
			compileExpr(stmt.Value);
			if (_Failed)
				return;
			const size_t falseJump = emitJump(CScriptVM::JE);
			_BreakJumps.push_back(vector<size_t>());
			compileBlock(stmt.Body);
			if (_Failed)
			{
				_BreakJumps.pop_back();
				return;
			}
			const size_t backJump = emitJump(CScriptVM::JUMP);
			patchJump(backJump, loopStart);
			const size_t end = _Code.size();
			patchJump(falseJump, end);
			for (size_t i = 0; i < _BreakJumps.back().size(); ++i)
				patchJump(_BreakJumps.back()[i], end);
			_BreakJumps.pop_back();
		}

		void compileFor(const SStmt &stmt)
		{
			if (stmt.Targets.empty())
			{
				error(stmt.Pos, "for loop without a target");
				return;
			}
			const vector<SExpr> *elements = NULL;
			if (stmt.Value.Kind == EExprKind::List)
				elements = &stmt.Value.Operands;
			else if (stmt.Value.Kind == EExprKind::Identifier)
			{
				elements = findList(stmt.Value.Text);
				if (!elements)
				{
					error(stmt.Value.Pos, "unknown list '" + stmt.Value.Text + "'");
					return;
				}
			}
			else
			{
				error(stmt.Value.Pos, "expected a list literal or list name after 'in'");
				return;
			}

			const string loopStorage = targetStorage(stmt.Targets[0]);
			_BreakJumps.push_back(vector<size_t>());
			for (size_t i = 0; i < elements->size(); ++i)
			{
				const SExpr &element = (*elements)[i];
				compileExpr(element);
				if (_Failed)
					break;
				emitVarWrite(loopStorage, element.Type);
				compileBlock(stmt.Body);
				if (_Failed)
					break;
			}
			if (_Failed)
			{
				_BreakJumps.pop_back();
				return;
			}
			const size_t end = _Code.size();
			for (size_t i = 0; i < _BreakJumps.back().size(); ++i)
				patchJump(_BreakJumps.back()[i], end);
			_BreakJumps.pop_back();
		}

		// --------------------------------------------------------------
		// Functions and handlers
		// --------------------------------------------------------------

		void compileFunctionFragments()
		{
			_FunctionFragments.clear();
			_FunctionFragments.reserve(_File.Functions.size());
			for (size_t i = 0; i < _File.Functions.size(); ++i)
			{
				const SFunction &fn = _File.Functions[i];
				_Function = &fn;
				_Code.clear();
				_ReturnJumps.clear();
				_BreakJumps.clear();
				_ListScopes.clear();
				compileBlock(fn.Body);
				if (_Failed)
				{
					_Function = NULL;
					return;
				}
				const size_t end = _Code.size();
				for (size_t j = 0; j < _ReturnJumps.size(); ++j)
					patchJump(_ReturnJumps[j], end);
				_FunctionFragments.push_back(_Code);
			}
			_Function = NULL;
		}

		void compileHandlers()
		{
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				const SHandler &handler = _File.Handlers[i];
				_Function = NULL;
				_Code.clear();
				_BreakJumps.clear();
				_ReturnJumps.clear();
				_ListScopes.clear();

				// A handler block registers every fn of the file before its
				// body runs: CALL resolves through the context callback map.
				for (size_t f = 0; f < _File.Functions.size(); ++f)
				{
					const SFunction &fn = _File.Functions[f];
					const vector<size_t> &fragment = _FunctionFragments[f];
					_Code.push_back((size_t)CScriptVM::PUSH_THIS);
					_Code.push_back((size_t)CScriptVM::FUNCTION);
					_Code.push_back(stringWord(fn.Name));
					_Code.push_back((size_t)CScriptVM::JUMP);
					_Code.push_back(fragment.size() + 2);
					_Code.insert(_Code.end(), fragment.begin(), fragment.end());
					_Code.push_back((size_t)CScriptVM::EOP);
				}

				compileBlock(handler.Body);
				if (_Failed)
					return;
				emitOp(CScriptVM::EOP);

				CSmartPtr<CByteCode> byteCode = new CByteCode(_File.SourceName + ":" + handler.Event);
				byteCode->_opcodes = _Code;
				SKaiCompiledHandler compiled;
				compiled.Event = handler.Event;
				compiled.Code = &(*byteCode);
				_Group->Handlers.push_back(compiled);
			}
		}
	};

	// --------------------------------------------------------------
	// Deterministic dump for equality tests
	// --------------------------------------------------------------

	string dumpByteCode(const CByteCode &code)
	{
		string out;
		const vector<size_t> &opcodes = code._opcodes;
		size_t i = 0;
		while (i < opcodes.size())
		{
			const CScriptVM::EOpcode op = (CScriptVM::EOpcode)opcodes[i];
			switch (op)
			{
			case CScriptVM::EOP:
				out += "EOP\n"; ++i; break;
			case CScriptVM::EQ:
				out += "EQ\n"; ++i; break;
			case CScriptVM::NEQ:
				out += "NEQ\n"; ++i; break;
			case CScriptVM::INF:
				out += "INF\n"; ++i; break;
			case CScriptVM::INFEQ:
				out += "INFEQ\n"; ++i; break;
			case CScriptVM::SUP:
				out += "SUP\n"; ++i; break;
			case CScriptVM::SUPEQ:
				out += "SUPEQ\n"; ++i; break;
			case CScriptVM::ADD:
				out += "ADD\n"; ++i; break;
			case CScriptVM::SUB:
				out += "SUB\n"; ++i; break;
			case CScriptVM::MUL:
				out += "MUL\n"; ++i; break;
			case CScriptVM::DIV:
				out += "DIV\n"; ++i; break;
			case CScriptVM::AND:
				out += "AND\n"; ++i; break;
			case CScriptVM::OR:
				out += "OR\n"; ++i; break;
			case CScriptVM::NOT:
				out += "NOT\n"; ++i; break;
			case CScriptVM::CONCAT:
				out += "CONCAT\n"; ++i; break;
			case CScriptVM::PUSH_ON_STACK:
			{
				if (i + 1 >= opcodes.size())
				{
					out += "PUSH_ON_STACK <truncated>\n";
					i = opcodes.size();
					break;
				}
				uint32 bits = (uint32)opcodes[i + 1];
				float value = 0.0f;
				memcpy(&value, &bits, sizeof(value));
				out += "PUSH_ON_STACK " + formatFloat(value) + "\n";
				i += 2;
				break;
			}
			case CScriptVM::PUSH_STRING:
			case CScriptVM::PUSH_VAR_VAL:
			case CScriptVM::PUSH_STR_VAR_VAL:
			case CScriptVM::PUSH_CTX_VAR_VAL:
			case CScriptVM::SET_VAR_VAL:
			case CScriptVM::SET_STR_VAR_VAL:
			case CScriptVM::SET_CTX_VAR_VAL:
			case CScriptVM::PUSH_GROUP:
			case CScriptVM::FUNCTION:
			case CScriptVM::CALL:
			{
				if (i + 1 >= opcodes.size())
				{
					out += "TRUNCATED\n";
					i = opcodes.size();
					break;
				}
				const char *name = "OP";
				bool quoted = false;
				switch (op)
				{
				case CScriptVM::PUSH_STRING: name = "PUSH_STRING"; quoted = true; break;
				case CScriptVM::PUSH_VAR_VAL: name = "PUSH_VAR_VAL"; break;
				case CScriptVM::PUSH_STR_VAR_VAL: name = "PUSH_STR_VAR_VAL"; break;
				case CScriptVM::PUSH_CTX_VAR_VAL: name = "PUSH_CTX_VAR_VAL"; break;
				case CScriptVM::SET_VAR_VAL: name = "SET_VAR_VAL"; break;
				case CScriptVM::SET_STR_VAR_VAL: name = "SET_STR_VAR_VAL"; break;
				case CScriptVM::SET_CTX_VAR_VAL: name = "SET_CTX_VAR_VAL"; break;
				case CScriptVM::PUSH_GROUP: name = "PUSH_GROUP"; break;
				case CScriptVM::FUNCTION: name = "FUNCTION"; break;
				case CScriptVM::CALL: name = "CALL"; break;
				default: break;
				}
				out += name;
				out += " ";
				if (quoted)
					out += "\"" + escapeText(unmapWord(opcodes[i + 1])) + "\"";
				else
					out += unmapWord(opcodes[i + 1]);
				out += "\n";
				i += 2;
				break;
			}
			case CScriptVM::JUMP:
			case CScriptVM::JE:
			case CScriptVM::JNE:
			{
				if (i + 1 >= opcodes.size())
				{
					out += "TRUNCATED\n";
					i = opcodes.size();
					break;
				}
				const char *name = op == CScriptVM::JUMP ? "JUMP" : (op == CScriptVM::JE ? "JE" : "JNE");
				const sint64 offset = (sint64)opcodes[i + 1];
				out += name;
				out += " ";
				out += to_string((long long)offset);
				out += "\n";
				i += 2;
				break;
			}
			case CScriptVM::PUSH_THIS:
				out += "PUSH_THIS\n"; ++i; break;
			case CScriptVM::NATIVE_CALL:
			{
				if (i + 4 >= opcodes.size())
				{
					out += "NATIVE_CALL <truncated>\n";
					i = opcodes.size();
					break;
				}
				out += "NATIVE_CALL ";
				out += unmapWord(opcodes[i + 1]);
				out += " mode=" + to_string((unsigned long long)opcodes[i + 2]);
				out += " in=" + unmapWord(opcodes[i + 3]);
				out += " out=" + unmapWord(opcodes[i + 4]);
				out += "\n";
				i += 5;
				break;
			}
			default:
				out += "UNKNOWN_OP_" + to_string((unsigned long long)opcodes[i]) + "\n";
				++i;
				break;
			}
		}
		return out;
	}
}

namespace KAI_SCRIPT
{
	SKaiCompileResult compileScript(const string &source, const string &fileName)
	{
		SKaiCompileResult result;
		const SParseResult parsed = parseScript(source, fileName);
		if (!parsed.ok())
		{
			result.Diagnostics = parsed.Diagnostics;
			return result;
		}
		SScriptFile file = parsed.File;
		if (file.SourceName.empty())
			file.SourceName = fileName;
		if (!analyzeScript(file, result.Diagnostics))
			return result;
		CKaiScriptCompiler compiler(file, result.Diagnostics);
		compiler.compile(result.Group);
		return result;
	}

	string dumpCompiledGroup(const SKaiCompiledGroup &group)
	{
		string out;
		out += "npc " + group.Alias + "\n";
		out += "role " + (group.Role.empty() ? string("-") : group.Role) + "\n";
		out += "post " + (group.HasPost ? group.Post : string("-")) + "\n";
		out += "sheet " + (group.HasSheet ? group.Sheet : string("-")) + "\n";
		out += string("routine ") + (group.HasRoutine ? "yes" : "no") + "\n";
		if (group.HasRoutine)
		{
			const KAI_SCHEDULE::SKaiSchedule &schedule = group.Schedule;
			out += "waypoints";
			for (size_t i = 0; i < schedule.Waypoints.size(); ++i)
				out += " " + (schedule.Waypoints[i].empty() ? string("-") : schedule.Waypoints[i]);
			out += "\n";
			out += "zones";
			for (size_t i = 0; i < schedule.Zones.size(); ++i)
				out += " " + (schedule.Zones[i].empty() ? string("-") : schedule.Zones[i]);
			out += "\n";
			out += "boundaries";
			for (size_t i = 0; i < schedule.Boundaries.size(); ++i)
				out += " " + to_string((unsigned long long)schedule.Boundaries[i]);
			out += "\n";
			for (size_t i = 0; i < schedule.Rows.size(); ++i)
			{
				const KAI_SCHEDULE::SKaiSlotRow &row = schedule.Rows[i];
				out += "row from=" + clockText(row.From) + " to=" + clockText(row.To);
				out += " activity=" + string(KAI_SCHEDULE::activityName(row.Activity));
				out += " waypoint=" + (schedule.waypointName(row.Waypoint).empty() ? string("-") : schedule.waypointName(row.Waypoint));
				out += " zone=" + (schedule.zoneName(row.Zone).empty() ? string("-") : schedule.zoneName(row.Zone));
				out += " variant=" + to_string((unsigned long long)row.Variant);
				out += " weight=" + to_string((unsigned long long)row.Weight);
				out += " day=" + to_string((unsigned long long)row.DayMask);
				out += " off=" + string(KAI_SCHEDULE::offModeName(row.OffMode));
				out += " p=" + formatFloat(row.Probability);
				out += "\n";
			}
			for (size_t i = 0; i < schedule.Slots.size(); ++i)
			{
				const KAI_SCHEDULE::SKaiCompiledSlot &slot = schedule.Slots[i];
				out += "slot from=" + clockText(slot.From) + " to=" + clockText(slot.To);
				out += " rowStart=" + to_string((unsigned long long)slot.RowStart);
				out += " rowCount=" + to_string((unsigned long long)slot.RowCount);
				out += "\n";
			}
			for (size_t i = 0; i < schedule.SlotRows.size(); ++i)
			{
				const KAI_SCHEDULE::SKaiCompiledRow &row = schedule.SlotRows[i];
				out += "slotRow rowIndex=" + to_string((unsigned long long)row.RowIndex);
				out += " probLimit=" + to_string((unsigned long long)row.ProbLimit);
				out += " rollStream=" + to_string((unsigned long long)row.RollStream);
				out += " day=" + to_string((unsigned long long)row.DayMask);
				out += " weight=" + to_string((unsigned long long)row.Weight);
				out += "\n";
			}
		}
		for (size_t i = 0; i < group.Handlers.size(); ++i)
		{
			const SKaiCompiledHandler &handler = group.Handlers[i];
			out += "handler " + handler.Event + "\n";
			if (handler.Code.isNull())
			{
				out += "null\n";
				continue;
			}
			out += "source " + handler.Code->_sourceName + "\n";
			out += dumpByteCode(*handler.Code);
		}
		return out;
	}
}
