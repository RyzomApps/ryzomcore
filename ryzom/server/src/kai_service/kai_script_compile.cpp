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

#include "kai_script_compile.h"
#include "kai_roles.h"

#include "nel/misc/string_mapper.h"

#include <cstring>
#include <iomanip>
#include <limits>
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

	// Value of one script template option as the text the schedule table
	// template line carries (NPC-108). Strings are quoted with the escapes
	// the table parser understands.
	string formatTemplateValue(const SExpr &value)
	{
		if (value.Kind == EExprKind::String)
			return "\"" + escapeText(value.Text) + "\"";
		if (value.Kind == EExprKind::Boolean)
			return value.Number != 0.0 ? "true" : "false";
		return formatFloat((float)value.Number);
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

	const char *const KaiBehaviourCurrentVar = "__kai_behaviour_current";

	class CKaiScriptCompiler
	{
	public:
		CKaiScriptCompiler(const SScriptFile &file, vector<SDiagnostic> &diagnostics,
			const KAI_SCHEDULE::IKaiWorldFlagSource *worldFlags)
			: _File(file), _Diagnostics(diagnostics), _Group(NULL), _Function(NULL),
			  _Failed(false), _CurrentHandler(0), _CollectWaitSites(false), _BehaviourTimerSlot(-1),
			  _WorldFlags(worldFlags)
		{
		}

		bool compile(SKaiCompiledGroup &group)
		{
			_Group = &group;
			group = SKaiCompiledGroup();
			_ParamValues.clear();
			if (_File.HasNpc)
			{
				for (size_t i = 0; i < _File.Npc.Params.size(); ++i)
					_ParamValues[_File.Npc.Params[i].Name] = _File.Npc.Params[i].Value;
			}
			// NPC-109: record the file-level saved variables (name, type and the
			// constant seed the semantic pass resolved) for the runtime.
			for (size_t i = 0; i < _File.Saveds.size(); ++i)
			{
				const SSavedDecl &decl = _File.Saveds[i];
				SKaiSavedVar var;
				var.Name = decl.Name;
				var.Type = decl.Type;
				var.Num = decl.Number;
				var.Str = decl.Text;
				group.SavedVars.push_back(var);
			}
			compileNpc();
			if (_Failed)
				return false;
			compileRoutine();
			if (_Failed)
				return false;
			validateNpcRole();
			if (_Failed)
				return false;
			allocateWaitSlots();
			if (_Failed)
				return false;
			compileFunctionFragments();
			if (_Failed)
				return false;
			compileBehaviourFragments();
			if (_Failed)
				return false;
			compileHandlers();
			if (_Failed)
				return false;
			compileBehaviourTimerHandler();
			if (_Failed)
				return false;
			return _Diagnostics.empty();
		}

	private:
		const SScriptFile &_File;
		vector<SDiagnostic> &_Diagnostics;
		const KAI_SCHEDULE::IKaiWorldFlagSource *_WorldFlags;
		SKaiCompiledGroup *_Group;
		const SFunction *_Function;
		bool _Failed;
		vector<size_t> _Code;
		// Script parameters (NPC-108): effective literal value per param name,
		// defaults from the npc block then template overrides of the routine.
		map<string, SExpr> _ParamValues;
		vector<vector<size_t> > _BreakJumps;
		vector<size_t> _ReturnJumps;
		// NPC-110: exit jumps of `guard` statements outside functions - one
		// compiled body (handler, behaviour fragment, every pass) clears the
		// list before its body and patches every entry to its end.
		vector<size_t> _ExitJumps;
		vector<map<string, vector<SExpr> > > _ListScopes;
		vector<vector<size_t> > _FunctionFragments;
		// behaviour lowering (NPC-92): one enter and one leave callback
		// fragment per behaviour, plus the shared timer for `every`.
		struct SBehaviourFragments
		{
			vector<size_t> Enter;
			vector<size_t> Leave;
		};
		vector<SBehaviourFragments> _BehaviourFragments;
		int _BehaviourTimerSlot;
		// wait lowering (NPC-91), see the wait lowering section: one user
		// timer slot per handler with waits, one site per wait statement.
		struct SWaitSite
		{
			string FlagVar; // __kai_wait_<slot>_<ordinal>, holds the resume flag
			uint32 Slot;
			size_t Resume;  // body-relative index of the resume point
			size_t EndJump; // body-relative index of the jump that suspends
		};

		static size_t noJump() { return std::numeric_limits<size_t>::max(); }

		map<size_t, uint32> _HandlerWaitSlot;
		map<size_t, vector<SWaitSite> > _HandlerSites;
		map<size_t, size_t> _WaitCursor;
		size_t _CurrentHandler;
		bool _CollectWaitSites;

		void error(const SPosition &pos, const string &message)
		{
			_Diagnostics.push_back(SDiagnostic(_File.SourceName, pos.Line, pos.Column, message));
			_Failed = true;
		}

		// NPC-225: check one compiled region for stack balance and report every
		// imbalance as an error at the region's source position, so a script
		// that would underflow the VM in live fails at load.
		void checkRegionBalance(const vector<size_t> &code, const SPosition &pos, const string &regionName)
		{
			vector<string> errors;
			if (!checkKaiRegionStackBalance(code, regionName, errors))
			{
				for (size_t k = 0; k < errors.size(); ++k)
					error(pos, errors[k]);
			}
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
				else if (prop.Name == "offduty")
				{
					_Group->HasOffDuty = true;
					_Group->OffDutySheet = prop.Value;
				}
				else if (prop.Name == "swim")
				{
					_Group->HasSwim = true;
					_Group->SwimSheet = prop.Value;
				}
				else if (prop.Name == "allow_free")
					_Group->AllowFree = prop.Value == "true";
			}
		}

		void compileRoutine()
		{
			if (!_File.HasRoutine)
				return;
			string table;
			// Script position of every emitted table line (1-based line n is
			// tablePositions[n - 1]): the template line first, then the rows.
			vector<SPosition> tablePositions;
			if (_File.Routine.HasTemplate)
			{
				string line = "template";
				for (size_t i = 0; i < _File.Routine.TemplateOptions.size(); ++i)
				{
					const STemplateOption &option = _File.Routine.TemplateOptions[i];
					line += " ; " + option.Name + "=" + formatTemplateValue(option.Value);
				}
				table += line + "\n";
				tablePositions.push_back(_File.Routine.TemplatePos);
			}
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
				if (row.HasPosture)
					line += ";posture=" + row.Posture;
				if (row.HasJog)
					line += ";jog=" + formatProbability(row.Jog);
				if (!row.IfFlag.empty())
					line += ";if=" + row.IfFlag;
				if (!row.UnlessFlag.empty())
					line += ";unless=" + row.UnlessFlag;
				table += line + "\n";
				tablePositions.push_back(row.Pos);
			}

			KAI_SCHEDULE::SKaiSchedule schedule;
			string errorText;
			if (!KAI_SCHEDULE::parseTable(table, "", schedule, errorText, _WorldFlags))
			{
				// The schedule loader formats errors as "line <n>: <message>"
				// for a nameless source. Map the table line back to the script
				// line that produced it (template line or routine row).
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
				if (tableLine >= 1 && tableLine <= tablePositions.size())
					pos = tablePositions[tableLine - 1];
				error(pos, message);
				return;
			}
			applyTemplateOptions(schedule);
			if (_Failed)
				return;
			_Group->HasRoutine = true;
			_Group->Schedule = schedule;
		}

		// Script parameters (NPC-108): check the template options of the
		// routine against the `param` lines of the npc block and replace the
		// effective literal of every overridden parameter. Diagnostics name
		// the table line and point at the script template line.
		void applyTemplateOptions(const KAI_SCHEDULE::SKaiSchedule &schedule)
		{
			for (size_t i = 0; i < schedule.TemplateOptions.size(); ++i)
			{
				const KAI_SCHEDULE::SKaiTemplateOption &option = schedule.TemplateOptions[i];
				const SNpcParam *param = NULL;
				if (_File.HasNpc)
				{
					for (size_t p = 0; p < _File.Npc.Params.size(); ++p)
					{
						if (_File.Npc.Params[p].Name == option.Name)
						{
							param = &_File.Npc.Params[p];
							break;
						}
					}
				}
				SPosition pos = _File.Routine.HasTemplate ? _File.Routine.TemplatePos : _File.Routine.Pos;
				const STemplateOption *scriptOption = NULL;
				for (size_t o = 0; o < _File.Routine.TemplateOptions.size(); ++o)
				{
					if (_File.Routine.TemplateOptions[o].Name == option.Name)
					{
						scriptOption = &_File.Routine.TemplateOptions[o];
						pos = scriptOption->NamePos;
						break;
					}
				}
				const string lineText = "table line " + to_string(option.TableLine) + ": ";
				if (param == NULL)
				{
					error(pos, lineText + "unknown script parameter '" + option.Name + "'");
					continue;
				}
				if (scriptOption == NULL)
				{
					error(pos, lineText + "unknown template option '" + option.Name + "'");
					continue;
				}
				if (param->Value.Type != scriptOption->Value.Type)
				{
					error(pos, lineText + "template value for script parameter '" + option.Name
						+ "' has the wrong type (expected "
						+ (param->Value.Type == EValueType::Str ? "string" : "number") + ", got "
						+ (scriptOption->Value.Type == EValueType::Str ? "string" : "number") + ")");
					continue;
				}
				_ParamValues[option.Name] = scriptOption->Value;
			}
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
			rules.AllowFree = _Group->AllowFree;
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

		static void patchJumpIn(vector<size_t> &code, size_t jumpIndex, size_t target)
		{
			code[jumpIndex + 1] = target - (jumpIndex + 1);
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

		void emitCallContext(const string &context, const string &localStorage)
		{
			if (!localStorage.empty())
			{
				emitOp(CScriptVM::PUSH_CTX_VAR_VAL);
				emitWord(stringWord(localStorage));
				return;
			}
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

		// NPC-110: parameters with a default value are trailing, so the
		// parameters without one are the required prefix of the list.
		static size_t requiredParamCount(const SFunction &fn)
		{
			size_t required = 0;
			while (required < fn.Params.size() && !fn.Params[required].HasDefault)
				++required;
			return required;
		}

		string targetStorage(const string &name) const
		{
			const int param = findParam(name);
			if (param >= 0 && _Function)
				return paramStorage(*_Function, (size_t)param);
			return name;
		}

		string stmtTargetStorage(const SStmt &stmt, size_t index) const
		{
			if (index < stmt.TargetLocalStorages.size() && !stmt.TargetLocalStorages[index].empty())
				return stmt.TargetLocalStorages[index];
			return targetStorage(stmt.Targets[index]);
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

		// File-level constants (NPC-107): reads lower to the literal.
		const SConstDecl *findConst(const string &name) const
		{
			for (size_t i = 0; i < _File.Consts.size(); ++i)
			{
				if (_File.Consts[i].Name == name)
					return &_File.Consts[i];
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
				if (const SConstDecl *constant = findConst(expr.Text))
				{
					compileExpr(constant->Value);
					return;
				}
				map<string, SExpr>::const_iterator parameter = _ParamValues.find(expr.Text);
				if (parameter != _ParamValues.end())
				{
					compileExpr(parameter->second);
					return;
				}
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
				if (!expr.LocalStorage.empty())
				{
					emitVarRead(expr.LocalStorage, expr.Type);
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
				if (call.Operands.size() < requiredParamCount(*fn) || call.Operands.size() > fn->Params.size())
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
				// NPC-110: an omitted trailing parameter writes its default.
				for (size_t i = call.Operands.size(); i < fn->Params.size(); ++i)
				{
					if (!fn->Params[i].HasDefault)
					{
						error(call.Pos, "missing argument for parameter '" + fn->Params[i].Name +
						                "' of '" + call.Text + "'");
						return;
					}
					compileExpr(fn->Params[i].DefaultValue);
					if (_Failed)
						return;
					const EValueType paramType = i < fn->ParamTypes.size() ? fn->ParamTypes[i] : fn->Params[i].DefaultValue.Type;
					emitVarWrite(paramStorage(*fn, i), paramType);
				}
				emitCallContext(call.Context, call.ContextLocalStorage);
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
			emitCallContext(call.Context, call.ContextLocalStorage);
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
			case EStmtKind::Local:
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
			case EStmtKind::Wait:
				compileWait(stmt, _CurrentHandler);
				return;
			case EStmtKind::CancelWait:
				compileCancelWait(stmt);
				return;
			case EStmtKind::Go:
				compileGo(stmt);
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
			case EStmtKind::Guard:
				compileGuard(stmt);
				return;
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
			if (stmt.Kind == EStmtKind::Local)
			{
				if (stmt.Targets.size() != 1 || stmt.TargetLocalStorages.size() != 1
					|| stmt.TargetLocalStorages[0].empty())
				{
					error(stmt.Pos, "invalid local declaration");
					return;
				}
				compileExpr(stmt.Value);
				if (_Failed)
					return;
				emitVarWrite(stmt.TargetLocalStorages[0], stmt.Value.Type);
				return;
			}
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
					emitVarWrite(stmtTargetStorage(stmt, i), type);
				}
				return;
			}
			if (stmt.Targets.empty())
				return;
			const string storage = stmtTargetStorage(stmt, 0);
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

		// NPC-110: `guard <expr>` lowers to `if not <expr>: return`. In a
		// function the exit shares the return jumps of the body; outside a
		// function (handler, behaviour fragment, every pass) the exit jumps
		// to the end of the compiled body through _ExitJumps.
		void compileGuard(const SStmt &stmt)
		{
			compileExpr(stmt.Value);
			if (_Failed)
				return;
			emitOp(CScriptVM::NOT);
			const size_t continueJump = emitJump(CScriptVM::JE);
			const size_t exitJump = emitJump(CScriptVM::JUMP);
			if (_Function)
				_ReturnJumps.push_back(exitJump);
			else
				_ExitJumps.push_back(exitJump);
			patchJump(continueJump, _Code.size());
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
			// Copy the elements: compiling the loop body pushes a list scope,
			// which can reallocate _ListScopes and invalidate a pointer into it.
			vector<SExpr> elements;
			if (stmt.Value.Kind == EExprKind::List)
				elements = stmt.Value.Operands;
			else if (stmt.Value.Kind == EExprKind::Identifier)
			{
				const vector<SExpr> *list = findList(stmt.Value.Text);
				if (!list)
				{
					error(stmt.Value.Pos, "unknown list '" + stmt.Value.Text + "'");
					return;
				}
				elements = *list;
			}
			else
			{
				error(stmt.Value.Pos, "expected a list literal or list name after 'in'");
				return;
			}

			const string loopStorage = stmtTargetStorage(stmt, 0);
			_BreakJumps.push_back(vector<size_t>());
			for (size_t i = 0; i < elements.size(); ++i)
			{
				const SExpr &element = elements[i];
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
		// wait lowering (NPC-91)
		// --------------------------------------------------------------

		// A handler with `wait` suspends at the wait and continues with the
		// statement after it when its user timer fires. Each wait statement is
		// one site: `__kai_wait_<slot>_<ordinal>` holds its resume flag, just
		// as the `__kai_fn_*` variables hold function internals. The handler
		// block is registered for `timer_t<slot>_triggered` too; on entry it
		// checks the resume flags after the function preamble and jumps to the
		// resume point of the armed site, otherwise the body runs from its
		// first statement.
		//
		// `allocateWaitSlots` reserves the four user timers of the state
		// instance: the slots used by a `set_timer_tN` statement or an
		// `on timer_tN_triggered` handler first, then one free slot per handler
		// with waits, in file order. A handler whose waits find no free slot is
		// a load error.

		void allocateWaitSlots()
		{
			_HandlerWaitSlot.clear();
			_HandlerSites.clear();
			_BehaviourTimerSlot = -1;
			bool inUse[4] = { false, false, false, false };
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				const SHandler &handler = _File.Handlers[i];
				uint32 slot;
				if (timerEventSlot(handler.Event, slot))
					inUse[slot] = true; // on timer_tN_triggered handler
				collectTimerUses(handler.Body, inUse);
			}
			for (size_t i = 0; i < _File.Functions.size(); ++i)
			{
				// fn bodies inline into every handler block.
				collectTimerUses(_File.Functions[i].Body, inUse);
			}
			bool hasEvery = false;
			SPosition everyPos;
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				const SBehaviour &behaviour = _File.Behaviours[i];
				collectTimerUses(behaviour.EnterBody, inUse);
				collectTimerUses(behaviour.LeaveBody, inUse);
				collectTimerUses(behaviour.EveryBody, inUse);
				if (behaviour.HasEvery && !hasEvery)
				{
					hasEvery = true;
					everyPos = behaviour.EveryPos;
				}
			}
			if (hasEvery)
			{
				uint32 slot = 4;
				for (uint32 k = 0; k < 4; ++k)
				{
					if (!inUse[k])
					{
						slot = k;
						break;
					}
				}
				if (slot == 4)
				{
					error(everyPos, "no timer left for behaviour every");
					return;
				}
				inUse[slot] = true;
				_BehaviourTimerSlot = (int)slot;
			}
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				const SHandler &handler = _File.Handlers[i];
				if (!blockHasWait(handler.Body))
					continue;
				uint32 slot = 4;
				for (uint32 k = 0; k < 4; ++k)
				{
					if (!inUse[k])
					{
						slot = k;
						break;
					}
				}
				if (slot == 4)
				{
					error(handler.Pos, "no timer left for wait");
					return;
				}
				inUse[slot] = true;
				_HandlerWaitSlot[i] = slot;
			}
			collectWaitSites();
		}

		void collectTimerUses(const vector<SStmt> &body, bool inUse[4])
		{
			for (size_t i = 0; i < body.size(); ++i)
			{
				const SStmt &stmt = body[i];
				if (stmt.Kind == EStmtKind::SetTimer && stmt.Index <= 3)
					inUse[stmt.Index] = true;
				collectTimerUses(stmt.Body, inUse);
				collectTimerUses(stmt.Else, inUse);
			}
		}

		static bool timerEventSlot(const string &event, uint32 &slot)
		{
			// timer_t0_triggered .. timer_t3_triggered
			if (event.size() != 18 || event.compare(0, 7, "timer_t") != 0)
				return false;
			slot = (uint32)(event[7] - '0');
			return slot <= 3;
		}

		static string timerEventName(uint32 slot)
		{
			return string("timer_t") + char('0' + (char)slot) + "_triggered";
		}

		bool blockHasWait(const vector<SStmt> &body) const
		{
			for (size_t i = 0; i < body.size(); ++i)
			{
				const SStmt &stmt = body[i];
				if (stmt.Kind == EStmtKind::Wait)
					return true;
				if (blockHasWait(stmt.Body) || blockHasWait(stmt.Else))
					return true;
			}
			return false;
		}

		// The sites of a handler are named in a collect pass over every handler
		// body first: a cancel also clears the waits of the other handlers, so
		// their variables have to be known before any handler is compiled. The
		// collect pass walks the bodies exactly as compileBlock does (a `for`
		// body is compiled once per element, so it has one site per copy).
		void collectWaitSites()
		{
			const size_t diagMark = _Diagnostics.size();
			const bool failed = _Failed;
			_CollectWaitSites = true;
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				if (_HandlerWaitSlot.find(i) == _HandlerWaitSlot.end())
					continue;
				_CurrentHandler = i;
				_Function = NULL;
				_Code.clear();
				_BreakJumps.clear();
				_ReturnJumps.clear();
				_ExitJumps.clear();
				_ListScopes.clear();
				_HandlerSites[i] = vector<SWaitSite>();
				compileBlock(_File.Handlers[i].Body);
			}
			_CollectWaitSites = false;
			_Code.clear();
			_Diagnostics.resize(diagMark);
			_Failed = failed;
		}

		static string waitVar(uint32 slot, size_t ordinal)
		{
			return "__kai_wait_" + formatInteger((double)slot) + "_"
				+ formatInteger((double)ordinal);
		}

		static SWaitSite waitSite(uint32 slot, size_t ordinal)
		{
			SWaitSite site;
			site.FlagVar = waitVar(slot, ordinal);
			site.Slot = slot;
			site.Resume = noJump();
			site.EndJump = noJump();
			return site;
		}

		// Clearing the resume flag and disabling the timer is idempotent, so a
		// cancel is safe even when no wait is outstanding.
		void emitWaitCancel(const SWaitSite &site)
		{
			emitFloat(0.0f);
			emitVarWrite(site.FlagVar, EValueType::Num);
			emitFloat((float)site.Slot);
			compileVerb("timerDisable", "f", "");
		}

		// cancel_wait and the cancel causes of section 5.10 clear every wait of
		// the file, in any handler.
		void emitWaitCancelAll()
		{
			for (map<size_t, vector<SWaitSite> >::const_iterator it = _HandlerSites.begin();
				it != _HandlerSites.end(); ++it)
			{
				for (size_t k = 0; k < it->second.size(); ++k)
					emitWaitCancel(it->second[k]);
			}
		}

		// The group holds one outstanding wait (section 5.10): arming a wait
		// closes the waits of the other handlers first, whatever handler the
		// new wait lives in.
		void emitWaitCancelOthers(const SWaitSite &armed)
		{
			for (map<size_t, vector<SWaitSite> >::const_iterator it = _HandlerSites.begin();
				it != _HandlerSites.end(); ++it)
			{
				for (size_t k = 0; k < it->second.size(); ++k)
				{
					if (it->second[k].FlagVar != armed.FlagVar)
						emitWaitCancel(it->second[k]);
				}
			}
		}

		void compileWait(const SStmt &stmt, size_t handlerIndex)
		{
			map<size_t, vector<SWaitSite> >::iterator sites = _HandlerSites.find(handlerIndex);
			if (sites == _HandlerSites.end())
			{
				error(stmt.Pos, "internal: no timer allocated for wait");
				return;
			}
			const uint32 slot = _HandlerWaitSlot[handlerIndex];
			if (_CollectWaitSites)
			{
				sites->second.push_back(waitSite(slot, sites->second.size()));
				return;
			}
			size_t &cursor = _WaitCursor[handlerIndex];
			if (cursor >= sites->second.size())
			{
				error(stmt.Pos, "internal: wait site not collected");
				return;
			}
			SWaitSite &site = sites->second[cursor++];
			emitWaitCancelOthers(site);
			compileExpr(stmt.Value);
			if (_Failed)
				return;
			emitFloat((float)site.Slot);
			compileVerb("setTimer", "ff", "");
			emitFloat(1.0f);
			emitVarWrite(site.FlagVar, EValueType::Num);
			// Suspend the handler: the entry dispatch continues at the resume
			// point when the timer fires.
			site.EndJump = emitJump(CScriptVM::JUMP);
			// Resume point: close the wait out, then run the rest of the body.
			site.Resume = _Code.size();
			emitWaitCancel(site);
		}

		void compileCancelWait(const SStmt &stmt)
		{
			if (_HandlerSites.empty())
			{
				error(stmt.Pos, "'cancel_wait' without a 'wait' in the file");
				return;
			}
			emitWaitCancelAll();
		}

		// --------------------------------------------------------------
		// behaviour lowering (NPC-92)
		// --------------------------------------------------------------

		// A behaviour is one state of the group. The current behaviour id lives
		// in the compiler group variable `__kai_behaviour_current` (0 = none),
		// the enter and leave bodies are registered callbacks called through
		// CALL, and one shared user timer runs the `every` body of the current
		// behaviour. This is the bytecode equivalent of the state action
		// lowering described in the spec (section 5.12): `go` leaves the
		// current state, switches the state variable and enters the target.

		static string behaviourFuncName(const string &name, const char *part)
		{
			return "__kai_behaviour_" + name + "_" + part;
		}

		bool behaviourHasAnyLeave() const
		{
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				if (_File.Behaviours[i].HasLeave)
					return true;
			}
			return false;
		}

		const SBehaviour *findBehaviour(const string &name) const
		{
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				if (_File.Behaviours[i].Name == name)
					return &_File.Behaviours[i];
			}
			return NULL;
		}

		void emitBehaviourLeaveDispatch()
		{
			vector<size_t> doneJumps;
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				const SBehaviour &behaviour = _File.Behaviours[i];
				if (!behaviour.HasLeave)
					continue;
				emitVarRead(KaiBehaviourCurrentVar, EValueType::Num);
				emitFloat((float)(i + 1));
				emitOp(CScriptVM::EQ);
				const size_t next = emitJump(CScriptVM::JE);
				emitOp(CScriptVM::PUSH_THIS);
				emitOp(CScriptVM::CALL);
				emitWord(stringWord(behaviourFuncName(behaviour.Name, "leave")));
				doneJumps.push_back(emitJump(CScriptVM::JUMP));
				patchJump(next, _Code.size());
			}
			const size_t end = _Code.size();
			for (size_t i = 0; i < doneJumps.size(); ++i)
				patchJump(doneJumps[i], end);
		}

		void compileGo(const SStmt &stmt)
		{
			if (stmt.Targets.empty())
			{
				error(stmt.Pos, "go without a behaviour name");
				return;
			}
			const SBehaviour *target = findBehaviour(stmt.Targets[0]);
			if (!target)
			{
				const SPosition pos = stmt.TargetPositions.empty() ? stmt.Pos : stmt.TargetPositions[0];
				error(pos, "unknown behaviour '" + stmt.Targets[0] + "'");
				return;
			}
			if (_BehaviourTimerSlot >= 0)
			{
				emitFloat((float)_BehaviourTimerSlot);
				compileVerb("timerDisable", "f", "");
			}
			if (behaviourHasAnyLeave())
				emitBehaviourLeaveDispatch();
			const uint32 targetId = (uint32)(target - &_File.Behaviours[0]) + 1;
			emitFloat((float)targetId);
			emitVarWrite(KaiBehaviourCurrentVar, EValueType::Num);
			if (target->HasEnter)
			{
				emitOp(CScriptVM::PUSH_THIS);
				emitOp(CScriptVM::CALL);
				emitWord(stringWord(behaviourFuncName(target->Name, "enter")));
			}
			if (target->HasEvery && _BehaviourTimerSlot >= 0)
			{
				emitVarRead(KaiBehaviourCurrentVar, EValueType::Num);
				emitFloat((float)targetId);
				emitOp(CScriptVM::EQ);
				const size_t skip = emitJump(CScriptVM::JE);
				compileExpr(target->EveryInterval);
				if (_Failed)
					return;
				emitFloat((float)_BehaviourTimerSlot);
				compileVerb("setTimer", "ff", "");
				patchJump(skip, _Code.size());
			}
		}

		void compileBehaviourFragments()
		{
			_BehaviourFragments.clear();
			_BehaviourFragments.resize(_File.Behaviours.size());
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				const SBehaviour &behaviour = _File.Behaviours[i];
				if (behaviour.HasEnter)
				{
					_Function = NULL;
					_Code.clear();
					_BreakJumps.clear();
					_ReturnJumps.clear();
					_ExitJumps.clear();
					_ListScopes.clear();
					compileBlock(behaviour.EnterBody);
					if (_Failed)
						return;
					// A `guard` in the fragment leaves it: its exit jump goes
					// to the EOP appendPreambleFragment adds after the
					// fragment (NPC-110).
					const size_t end = _Code.size();
					for (size_t j = 0; j < _ExitJumps.size(); ++j)
						patchJump(_ExitJumps[j], end);
					_BehaviourFragments[i].Enter.swap(_Code);
					checkRegionBalance(_BehaviourFragments[i].Enter, behaviour.Pos,
					                   "behaviour '" + behaviour.Name + "' enter");
					if (_Failed)
						return;
				}
				if (behaviour.HasLeave)
				{
					_Function = NULL;
					_Code.clear();
					_BreakJumps.clear();
					_ReturnJumps.clear();
					_ExitJumps.clear();
					_ListScopes.clear();
					compileBlock(behaviour.LeaveBody);
					if (_Failed)
						return;
					const size_t end = _Code.size();
					for (size_t j = 0; j < _ExitJumps.size(); ++j)
						patchJump(_ExitJumps[j], end);
					_BehaviourFragments[i].Leave.swap(_Code);
					checkRegionBalance(_BehaviourFragments[i].Leave, behaviour.Pos,
					                   "behaviour '" + behaviour.Name + "' leave");
					if (_Failed)
						return;
				}
			}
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
				_ExitJumps.clear();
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
				checkRegionBalance(_FunctionFragments[i], fn.Pos, "function '" + fn.Name + "'");
				if (_Failed)
				{
					_Function = NULL;
					return;
				}
			}
			_Function = NULL;
		}

		// A handler with waits is also registered as a compiled handler for
		// `timer_t<slot>_triggered`: when the timer fires, the entry dispatch
		// on the resume flags continues the body at the armed wait
		// (kai_script_runtime.cpp dispatchStateEvent runs every handler entry
		// of the event). The cancel causes of section 5.10 never resume: they
		// clear the outstanding waits of the whole file and run their body from
		// the first statement; a file without a handler for one of them gets a
		// synthesized cancel-only handler.
		static const char *const CancelCauses[3];

		// Assemble one compiled handler block: function preamble, entry prefix
		// and body. Jumps inside the body are relative to the body, so
		// splicing the two regions in front of it keeps them valid; only the
		// entry dispatch jumps need absolute patching to the resume points.
		void assembleHandlerBlock(const string &event, const vector<size_t> &head,
		                          const vector<size_t> *prefix, const vector<size_t> *jumps,
		                          const vector<size_t> &body, const vector<SWaitSite> *sites)
		{
			_Code.clear();
			_Code.insert(_Code.end(), head.begin(), head.end());
			if (prefix)
				_Code.insert(_Code.end(), prefix->begin(), prefix->end());
			const size_t bodyStart = _Code.size();
			_Code.insert(_Code.end(), body.begin(), body.end());
			if (jumps)
			{
				for (size_t k = 0; k < jumps->size(); ++k)
					patchJump(head.size() + (*jumps)[k], bodyStart + (*sites)[k].Resume);
			}
			// NPC-225: the assembled block is what the VM runs, so its balance
			// is checked too: the entry dispatch must leave every wait resume
			// point at a stack depth the body can start from.
			const SPosition &pos = _CurrentHandler < _File.Handlers.size()
				? _File.Handlers[_CurrentHandler].Pos
				: SPosition();
			checkRegionBalance(_Code, pos, "handler block '" + event + "'");
			if (_Failed)
				return;
			CSmartPtr<CByteCode> byteCode = new CByteCode(_File.SourceName + ":" + event);
			byteCode->_opcodes = _Code;
			SKaiCompiledHandler compiled;
			compiled.Event = event;
			compiled.Code = &(*byteCode);
			_Group->Handlers.push_back(compiled);
		}

		void appendPreambleFragment(vector<size_t> &head, const string &name,
		                          const vector<size_t> &fragment)
		{
			head.push_back((size_t)CScriptVM::PUSH_THIS);
			head.push_back((size_t)CScriptVM::FUNCTION);
			head.push_back(stringWord(name));
			head.push_back((size_t)CScriptVM::JUMP);
			head.push_back(fragment.size() + 2);
			head.insert(head.end(), fragment.begin(), fragment.end());
			head.push_back((size_t)CScriptVM::EOP);
		}

		// Every compiled handler registers the file functions and the called
		// behaviour callbacks before its body runs: CALL resolves through the
		// context callback map.
		vector<size_t> buildHandlerHead()
		{
			vector<size_t> head;
			for (size_t f = 0; f < _File.Functions.size(); ++f)
				appendPreambleFragment(head, _File.Functions[f].Name, _FunctionFragments[f]);
			for (size_t b = 0; b < _File.Behaviours.size(); ++b)
			{
				const SBehaviour &behaviour = _File.Behaviours[b];
				if (behaviour.HasEnter)
					appendPreambleFragment(head, behaviourFuncName(behaviour.Name, "enter"),
						_BehaviourFragments[b].Enter);
				if (behaviour.HasLeave)
					appendPreambleFragment(head, behaviourFuncName(behaviour.Name, "leave"),
						_BehaviourFragments[b].Leave);
			}
			return head;
		}

		void compileHandlers()
		{
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				const SHandler &handler = _File.Handlers[i];
				_CurrentHandler = i;
				_Function = NULL;
				_WaitCursor[i] = 0;
				_Code.clear();
				_BreakJumps.clear();
				_ReturnJumps.clear();
				_ExitJumps.clear();
				_ListScopes.clear();

				map<size_t, vector<SWaitSite> >::iterator sites = _HandlerSites.find(i);
				const bool hasWaits = sites != _HandlerSites.end();
				const bool isCancelCause = isCancelCauseEvent(handler.Event);

				// The body is compiled first: the entry dispatch needs the
				// resume points of the wait sites, and it runs after the function
				// preamble so that CALL resolves on a resume too. Jumps inside
				// the body are relative, so splicing the preamble and the entry
				// dispatch in front of it keeps them valid.
				compileBlock(handler.Body);
				if (_Failed)
					return;
				vector<size_t> body;
				body.swap(_Code);
				// A `guard` in the body leaves the handler: its exit jump
				// goes to the end of the body (NPC-110).
				const size_t bodyEop = body.size();
				for (size_t j = 0; j < _ExitJumps.size(); ++j)
					patchJumpIn(body, _ExitJumps[j], bodyEop);
				body.push_back((size_t)CScriptVM::EOP);
				if (hasWaits)
				{
					for (size_t k = 0; k < sites->second.size(); ++k)
					{
						if (sites->second[k].EndJump != noJump())
							patchJumpIn(body, sites->second[k].EndJump, bodyEop);
					}
				}
				// NPC-225: the body is complete (exit and wait-end jumps patched,
				// final EOP); its stack balance is checked before assembly so an
				// imbalance fails the load instead of stopping the handler live.
				checkRegionBalance(body, handler.Pos, "on " + handler.Event);
				if (_Failed)
					return;

				// A handler block registers every fn and behaviour callback of the
				// file before its body runs: CALL resolves through the context
				// callback map. The JUMP of a preamble skips the fragment and its
				// EOP, the last one lands on the entry dispatch.
				const vector<size_t> head = buildHandlerHead();

				// Entry prefix: the dispatch chain jumps to the resume point
				// of the armed wait, otherwise the body runs from its first
				// statement. A cancel cause (section 5.10) clears all waits of
				// the file on its authored event instead; if it has waits of
				// its own, its wait timer runs the dispatch chain so that its
				// waits still resume.
				vector<size_t> dispatchPrefix;
				vector<size_t> dispatchJumps;
				if (hasWaits)
				{
					_Code.swap(dispatchPrefix);
					for (size_t k = 0; k < sites->second.size(); ++k)
					{
						emitVarRead(sites->second[k].FlagVar, EValueType::Num);
						dispatchJumps.push_back(emitJump(CScriptVM::JNE));
					}
					_Code.swap(dispatchPrefix);
				}
				vector<size_t> cancelPrefix;
				if (isCancelCause)
				{
					_Code.swap(cancelPrefix);
					emitWaitCancelAll();
					_Code.swap(cancelPrefix);
				}

				const vector<size_t> *authPrefix = NULL;
				const vector<size_t> *authJumps = NULL;
				if (isCancelCause)
					authPrefix = &cancelPrefix;
				else if (hasWaits)
				{
					authPrefix = &dispatchPrefix;
					authJumps = &dispatchJumps;
				}
				assembleHandlerBlock(handler.Event, head, authPrefix, authJumps, body,
				                   hasWaits ? &sites->second : NULL);
				if (hasWaits)
				{
					// Dispatch entry for the wait timer of this handler; the
					// slot was kept free of authored timer handlers, so the
					// event of this entry is never a duplicate.
					assembleHandlerBlock(timerEventName(sites->second[0].Slot), head,
					                   &dispatchPrefix, &dispatchJumps, body,
					                   &sites->second);
				}
			}

			// Synthesized cancel-only handlers for the cancel causes without a
			// handler in the file.
			if (!_HandlerSites.empty())
			{
				for (size_t c = 0; c < 3; ++c)
				{
					if (hasHandlerFor(CancelCauses[c]))
						continue;
					_Code.clear();
					emitWaitCancelAll();
					emitOp(CScriptVM::EOP);
					checkRegionBalance(_Code, SPosition(), "cancel handler '" + string(CancelCauses[c]) + "'");
					if (_Failed)
						return;
					CSmartPtr<CByteCode> byteCode = new CByteCode(_File.SourceName + ":" + CancelCauses[c]);
					byteCode->_opcodes = _Code;
					SKaiCompiledHandler compiled;
					compiled.Event = CancelCauses[c];
					compiled.Code = &(*byteCode);
					_Group->Handlers.push_back(compiled);
				}
			}
		}

		// NPC-92: one synthesized timer handler runs the `every` body of the
		// current behaviour and re-arms its interval. The timer slot was
		// allocated free of authored set_timer_tN uses, timer handlers and
		// wait slots (allocateWaitSlots).
		void compileBehaviourTimerHandler()
		{
			if (_BehaviourTimerSlot < 0)
				return;
			_Function = NULL;
			_Code.clear();
			_BreakJumps.clear();
			_ReturnJumps.clear();
			_ExitJumps.clear();
			_ListScopes.clear();
			vector<size_t> endJumps;
			for (size_t i = 0; i < _File.Behaviours.size(); ++i)
			{
				const SBehaviour &behaviour = _File.Behaviours[i];
				if (!behaviour.HasEvery)
					continue;
				const uint32 id = (uint32)i + 1;
				emitVarRead(KaiBehaviourCurrentVar, EValueType::Num);
				emitFloat((float)id);
				emitOp(CScriptVM::EQ);
				const size_t next = emitJump(CScriptVM::JE);
				compileBlock(behaviour.EveryBody);
				if (_Failed)
					return;
				// A `guard` in an `every` body stops the rest of the body; the
				// interval re-arm below still runs (NPC-110).
				const size_t afterBody = _Code.size();
				for (size_t j = 0; j < _ExitJumps.size(); ++j)
					patchJump(_ExitJumps[j], afterBody);
				_ExitJumps.clear();
				// Re-arm only when the body did not switch to another behaviour.
				emitVarRead(KaiBehaviourCurrentVar, EValueType::Num);
				emitFloat((float)id);
				emitOp(CScriptVM::EQ);
				endJumps.push_back(emitJump(CScriptVM::JE));
				compileExpr(behaviour.EveryInterval);
				if (_Failed)
					return;
				emitFloat((float)_BehaviourTimerSlot);
				compileVerb("setTimer", "ff", "");
				endJumps.push_back(emitJump(CScriptVM::JUMP));
				patchJump(next, _Code.size());
			}
			// No behaviour matched (none active): leave the timer disabled.
			emitFloat((float)_BehaviourTimerSlot);
			compileVerb("timerDisable", "f", "");
			const size_t end = _Code.size();
			for (size_t i = 0; i < endJumps.size(); ++i)
				patchJump(endJumps[i], end);
			emitOp(CScriptVM::EOP);
			checkRegionBalance(_Code, SPosition(), "behaviour timer handler");
			if (_Failed)
				return;
			vector<size_t> body;
			body.swap(_Code);
			const string event = timerEventName((uint32)_BehaviourTimerSlot);
			const vector<size_t> head = buildHandlerHead();
			_Code.clear();
			_Code.insert(_Code.end(), head.begin(), head.end());
			_Code.insert(_Code.end(), body.begin(), body.end());
			checkRegionBalance(_Code, SPosition(), "behaviour timer handler block");
			if (_Failed)
				return;
			CSmartPtr<CByteCode> byteCode = new CByteCode(_File.SourceName + ":" + event);
			byteCode->_opcodes = _Code;
			SKaiCompiledHandler compiled;
			compiled.Event = event;
			compiled.Code = &(*byteCode);
			_Group->Handlers.push_back(compiled);
		}

		static bool isCancelCauseEvent(const string &event)
		{
			for (size_t c = 0; c < 3; ++c)
			{
				if (event == CancelCauses[c])
					return true;
			}
			return false;
		}

		bool hasHandlerFor(const string &event) const
		{
			for (size_t i = 0; i < _File.Handlers.size(); ++i)
			{
				if (_File.Handlers[i].Event == event)
					return true;
			}
			return false;
		}
	};

	const char *const CKaiScriptCompiler::CancelCauses[3] = {
		"user_event_9", "bot_begin_fight", "group_under_attack"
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
	namespace
	{
		// NPC-225: code width and stack effect of one opcode, mirroring the
		// cases of CScriptVM::interpretCode (script_vm.cpp). Width counts the
		// opcode word plus the operand words the case skips; MinStack is the
		// number of values the case takes from the value stack and Delta its
		// net stack change.
		struct SStackOp
		{
			const char *Name;
			sint32 Width;
			sint32 MinStack;
			sint32 Delta;
			bool Jump;
		};

		bool stackOpInfo(uint32 opcode, SStackOp &info)
		{
			switch (opcode)
			{
			case CScriptVM::EOP:
				info = { "EOP", 1, 0, 0, false };
				return true;
			case CScriptVM::EQ:
			case CScriptVM::NEQ:
			case CScriptVM::INF:
			case CScriptVM::INFEQ:
			case CScriptVM::SUP:
			case CScriptVM::SUPEQ:
				info = { "a comparison", 1, 2, -1, false };
				return true;
			case CScriptVM::ADD:
			case CScriptVM::SUB:
			case CScriptVM::MUL:
			case CScriptVM::DIV:
			case CScriptVM::AND:
			case CScriptVM::OR:
				info = { "an arithmetic or logic operator", 1, 2, -1, false };
				return true;
			case CScriptVM::NOT:
			case CScriptVM::FTOS:
				info = { "NOT or FTOS", 1, 1, 0, false };
				return true;
			case CScriptVM::INCR:
			case CScriptVM::DECR:
				info = { "INCR or DECR", 1, 1, 0, false };
				return true;
			case CScriptVM::CONCAT:
				info = { "CONCAT", 1, 2, -1, false };
				return true;
			case CScriptVM::POP:
				info = { "POP", 1, 1, -1, false };
				return true;
			case CScriptVM::PUSH_ON_STACK:
				info = { "PUSH_ON_STACK", 2, 0, 1, false };
				return true;
			case CScriptVM::SET_VAR_VAL:
			case CScriptVM::SET_STR_VAR_VAL:
			case CScriptVM::SET_CTX_VAR_VAL:
				info = { "a variable write", 2, 1, -1, false };
				return true;
			case CScriptVM::PUSH_VAR_VAL:
			case CScriptVM::PUSH_STR_VAR_VAL:
			case CScriptVM::PUSH_CTX_VAR_VAL:
				info = { "a variable read", 2, 0, 1, false };
				return true;
			case CScriptVM::SET_CONTEXT_VAR_VAL:
			case CScriptVM::SET_CONTEXT_STR_VAR_VAL:
			case CScriptVM::SET_CONTEXT_CTX_VAR_VAL:
				info = { "a group variable write", 2, 2, -2, false };
				return true;
			case CScriptVM::PUSH_CONTEXT_VAR_VAL:
			case CScriptVM::PUSH_CONTEXT_STR_VAR_VAL:
			case CScriptVM::PUSH_CONTEXT_CTX_VAR_VAL:
				info = { "a group variable read", 2, 1, 0, false };
				return true;
			case CScriptVM::PUSH_PRINT_STRING:
			case CScriptVM::PUSH_PRINT_VAR:
			case CScriptVM::PUSH_PRINT_STR_VAR:
				info = { "a print text part", 2, 0, 0, false };
				return true;
			case CScriptVM::PRINT_STRING:
			case CScriptVM::LOG_STRING:
				info = { "a print or log", 1, 0, 0, false };
				return true;
			case CScriptVM::FUNCTION:
			case CScriptVM::CALL:
				// both take the call context the code pushed before them
				info = { "FUNCTION or CALL", 2, 1, -1, false };
				return true;
			case CScriptVM::PUSH_THIS:
				info = { "PUSH_THIS", 1, 0, 1, false };
				return true;
			case CScriptVM::PUSH_GROUP:
			case CScriptVM::PUSH_STRING:
				info = { "PUSH_GROUP or PUSH_STRING", 2, 0, 1, false };
				return true;
			case CScriptVM::ASSIGN_FUNC_FROM:
				info = { "ASSIGN_FUNC_FROM", 1, 4, -4, false };
				return true;
			case CScriptVM::NATIVE_CALL:
				// stack effect comes from the parameter signatures: the call
				// takes the call context and the in-parameters and leaves the
				// out-parameters on the stack
				info = { "NATIVE_CALL", 5, 0, 0, false };
				return true;
			case CScriptVM::JUMP:
				info = { "JUMP", 2, 0, 0, true };
				return true;
			case CScriptVM::JE:
			case CScriptVM::JNE:
				info = { "JE or JNE", 2, 1, -1, true };
				return true;
			default:
				// INVALID_OPCODE, RAND, RANDEND, RET, ONCHILDREN and SWITCH
				// move the instruction pointer in ways a balance walk cannot
				// follow; the kai compiler never emits them.
				return false;
			}
		}

		string regionAt(const string &regionName, size_t offset)
		{
			return "region '" + regionName + "' at word " + to_string((unsigned long long)offset);
		}
	}

	bool checkKaiRegionStackBalance(const vector<size_t> &code, const string &regionName,
	                                vector<string> &errors)
	{
		errors.clear();
		const size_t n = code.size();
		if (n == 0)
			return true;

		// Every run of a region (interpretCode, also through a FUNCTION
		// callback registered by the preamble) starts with an empty value
		// stack, so the walk starts at depth 0 and every path must end the
		// region (EOP or region end) back at depth 0. Offsets reached from
		// two branches remember their depth: a second arrival at a different
		// depth would make the live interpreter pop values that the branch
		// which arrives later did not push.
		vector<sint32> depths(n, -1);
		vector<pair<size_t, sint32> > pending;
		pending.push_back(make_pair((size_t)0, (sint32)0));
		while (!pending.empty())
		{
			const size_t offset = pending.back().first;
			const sint32 depth = pending.back().second;
			pending.pop_back();
			if (offset >= n)
			{
				if (depth != 0)
					errors.push_back(regionAt(regionName, offset) + ": the region ends with " +
						to_string((long long)depth) + " value(s) left on the stack");
				continue;
			}
			if (depths[offset] >= 0)
			{
				if (depths[offset] != depth)
					errors.push_back(regionAt(regionName, offset) + ": reached at stack depth " +
						to_string((long long)depth) + " and at stack depth " +
						to_string((long long)depths[offset]));
				continue;
			}
			depths[offset] = depth;

			const uint32 opcode = (uint32)code[offset];
			SStackOp op;
			if (!stackOpInfo(opcode, op))
			{
				errors.push_back(regionAt(regionName, offset) + ": operation code " +
					to_string((unsigned long long)opcode) + " is not an operation the kai compiler emits");
				continue;
			}
			if (offset + (size_t)op.Width > n)
			{
				errors.push_back(regionAt(regionName, offset) + ": " + op.Name + " is missing its operand words");
				continue;
			}

			if (opcode == (uint32)CScriptVM::EOP)
			{
				if (depth != 0)
					errors.push_back(regionAt(regionName, offset) + ": EOP ends the region with " +
						to_string((long long)depth) + " value(s) left on the stack");
				continue;
			}
			if (opcode == (uint32)CScriptVM::NATIVE_CALL)
			{
				const string inSig = unmapWord(code[offset + 3]);
				const string outSig = unmapWord(code[offset + 4]);
				const sint32 needed = 1 + (sint32)inSig.size();
				if (depth < needed)
					errors.push_back(regionAt(regionName, offset) + ": NATIVE_CALL of in-parameters '" + inSig +
						"' needs " + to_string((long long)needed) + " value(s) on the stack, only " +
						to_string((long long)depth) + " is there");
				else
					pending.push_back(make_pair(offset + 5, depth - needed + (sint32)outSig.size()));
				continue;
			}
			if (depth < op.MinStack)
			{
				errors.push_back(regionAt(regionName, offset) + ": " + op.Name + " takes " +
					to_string((long long)op.MinStack) + " value(s) from the stack, only " +
					to_string((long long)depth) + " is there");
				continue;
			}
			if (op.Jump)
			{
				// The compiler stores a backward delta wrapped into the
				// size_t word; read it back as the 32-bit signed distance
				// the live interpreter effectively uses.
				const sint64 jumpOffset = (sint32)(uint32)code[offset + 1];
				const sint64 target = (sint64)offset + 1 + jumpOffset;
				if (target < 0 || target > (sint64)n)
				{
					errors.push_back(regionAt(regionName, offset) + ": " + op.Name + " jumps outside the region");
					continue;
				}
				pending.push_back(make_pair((size_t)target, depth + op.Delta));
				if (opcode != (uint32)CScriptVM::JUMP)
					pending.push_back(make_pair(offset + 2, depth + op.Delta));
				continue;
			}
			pending.push_back(make_pair(offset + (size_t)op.Width, depth + op.Delta));
		}
		return errors.empty();
	}

	SKaiCompileResult compileScript(const string &source, const string &fileName,
		const KAI_SCHEDULE::IKaiWorldFlagSource *worldFlags)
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
		CKaiScriptCompiler compiler(file, result.Diagnostics, worldFlags);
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
		if (group.AllowFree)
			out += "allow_free true\n";
		if (group.HasOffDuty)
			out += "offduty " + group.OffDutySheet + "\n";
		if (group.HasSwim)
			out += "swim " + group.SwimSheet + "\n";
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
				if (row.HasPosture)
					out += " posture=" + string(KAI_SCHEDULE::slotPostureName(row.Posture));
				if (row.HasJog)
					out += " jog=" + formatFloat(row.JogProbability);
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
		for (size_t i = 0; i < group.SavedVars.size(); ++i)
		{
			// NPC-109: the seed of every saved variable, in declaration order.
			// A hot reload compares these lines, so an edited seed shows up as
			// a dump difference and re-seeds the bound group.
			const SKaiSavedVar &var = group.SavedVars[i];
			out += "saved " + var.Name;
			if (var.Type == EValueType::Str)
				out += " str=\"" + var.Str + "\"";
			else
				out += " num=" + formatFloat(var.Num);
			out += "\n";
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
