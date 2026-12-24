// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2026  Ryzom Core contributors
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
#include "fishing.h"

#include "nel/misc/log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <vector>

namespace FISHING {
namespace {
// Strike grade window bounds (FI-56): Easy 1.5, Medium 1.0, Hard 0.65; bad values fall back to 1.0.
const float MinStrikeWindowFactor = 0.65f;
const float MaxStrikeWindowFactor = 1.5f;

float clampedStrikeFactor(float factor)
{
	if (!(factor > 0.0f))
		return 1.0f;
	if (factor < MinStrikeWindowFactor)
		return MinStrikeWindowFactor;
	if (factor > MaxStrikeWindowFactor)
		return MaxStrikeWindowFactor;
	return factor;
}

sint32 clampedDrillStep(sint32 step)
{
	if (step < 1)
		return 1;
	if (step > 25)
		return 25;
	return step;
}

NLMISC::TGameCycle scaledStrikeWindow(NLMISC::TGameCycle base, float factor)
{
	if (base == 0)
		return 0;
	const double ticks = (double)base * (double)factor;
	if (ticks >= 1000000.0)
		return 1000000;
	const NLMISC::TGameCycle result = (NLMISC::TGameCycle)(ticks + 0.5);
	return result == 0 ? 1 : result;
}

std::string trimmedText(const std::string &text)
{
	const std::string::size_type first = text.find_first_not_of(" \t\r\n");
	if (first == std::string::npos)
		return std::string();
	const std::string::size_type last = text.find_last_not_of(" \t\r\n");
	return text.substr(first, last - first + 1);
}

std::string lowerText(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return text;
}

bool parseProfileNumber(const std::string &text, double &value)
{
	const std::string field = trimmedText(text);
	if (field.empty())
		return false;
	char *end = nullptr;
	value = std::strtod(field.c_str(), &end);
	return end != field.c_str() && *end == '\0' && std::isfinite(value);
}

float clampProfileFactor(float value, float lo, float hi)
{
	if (!(value == value)) // NaN keeps the neutral factor
		return 1.0f;
	return std::min(std::max(value, lo), hi);
}

sint32 clampProfileBias(double value)
{
	if (!(value == value)) // NaN keeps the neutral bias
		return 0;
	const double clamped = std::min(std::max(value, -250.0), 250.0);
	return (sint32)(clamped >= 0.0 ? clamped + 0.5 : clamped - 0.5);
}

bool methodNameMatches(const std::string &name, EMethod method)
{
	switch (method)
	{
	case MethodBottom:
		return name == "bottom" || name == "2";
	case MethodLure:
		return name == "lure" || name == "3";
	default:
		return name == "float" || name == "1";
	}
}
}

EMethod methodFromRootIndex(uint8 rootIndex)
{
	switch (rootIndex)
	{
	case 1:
		return MethodFloat;
	case 2:
		return MethodBottom;
	case 3:
		return MethodLure;
	default:
		nlwarning("<FISHING::methodFromRootIndex> invalid BFIA root index %u (want 1..3), falling back to Float", (unsigned)rootIndex);
		return MethodFloat;
	}
}

SMethodProfile defaultMethodProfile(EMethod method)
{
	SMethodProfile profile;
	switch (method)
	{
	case MethodBottom:
		profile.FocusDrainFactor = 1.25f;
		profile.BiteDelayFactor = 1.3f;
		profile.WindowFactor = 0.85f;
		profile.ProgressFactor = 1.25f;
		profile.QualityBias = 15;
		break;
	case MethodLure:
		profile.FocusDrainFactor = 1.5f;
		profile.BiteDelayFactor = 0.7f;
		profile.WindowFactor = 0.75f;
		profile.ProgressFactor = 1.15f;
		profile.QualityBias = 0;
		break;
	default:
		break;
	}
	return profile;
}

SMethodProfile lookupMethodProfile(const std::string &list, EMethod method)
{
	SMethodProfile profile = defaultMethodProfile(method);
	if (list.empty())
		return profile;

	std::istringstream entries(list);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string text = trimmedText(entry);
		if (text.empty())
			continue;

		std::vector<std::string> fields;
		std::string::size_type start = 0;
		for (;;)
		{
			const std::string::size_type pos = text.find(':', start);
			if (pos == std::string::npos)
			{
				fields.push_back(text.substr(start));
				break;
			}
			fields.push_back(text.substr(start, pos - start));
			start = pos + 1;
		}
		if (fields.size() != 6)
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' is malformed (want method:focusDrain:delay:window:progress:qualityBias)", text.c_str());
			continue;
		}

		const std::string name = lowerText(trimmedText(fields[0]));
		if (name != "float" && name != "1" && name != "bottom" && name != "2" && name != "lure" && name != "3")
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' has unknown method '%s'", text.c_str(), fields[0].c_str());
			continue;
		}
		if (!methodNameMatches(name, method))
			continue;

		double drain = 0.0, delay = 0.0, window = 0.0, progress = 0.0, bias = 0.0;
		if (!parseProfileNumber(fields[1], drain) || !parseProfileNumber(fields[2], delay)
		    || !parseProfileNumber(fields[3], window) || !parseProfileNumber(fields[4], progress)
		    || !parseProfileNumber(fields[5], bias))
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' has a non-numeric field", text.c_str());
			continue;
		}
		profile.FocusDrainFactor = clampProfileFactor((float)drain, 0.1f, 10.0f);
		profile.BiteDelayFactor = clampProfileFactor((float)delay, 0.1f, 10.0f);
		profile.WindowFactor = clampProfileFactor((float)window, 0.25f, 4.0f);
		profile.ProgressFactor = clampProfileFactor((float)progress, 0.25f, 4.0f);
		profile.QualityBias = clampProfileBias(bias);
		return profile;
	}
	return profile;
}

NLMISC::TGameCycle scaleByMethodFactor(NLMISC::TGameCycle ticks, float factor)
{
	if (ticks == 0)
		return 0;
	if (!(factor > 0.0f) || !(factor == factor))
		return ticks;
	const double scaled = (double)ticks * (double)factor;
	if (scaled >= 1000000.0)
		return (NLMISC::TGameCycle)1000000;
	if (!(scaled > 0.0))
		return (NLMISC::TGameCycle)1;
	const NLMISC::TGameCycle result = (NLMISC::TGameCycle)(scaled + 0.5);
	return result == 0 ? (NLMISC::TGameCycle)1 : result;
}

float drillGreenHalfWidth(const SConfig &config, float tiredness)
{
	// FI-90: the band is static until the fish tires; a tired fish has the whole bar.
	if (tiredness >= config.DrillTiredEnough)
		return 100.0f;
	return std::min(std::max(config.DrillGreenHalfWidth, 0.0f), 100.0f);
}

void drillGreenBand(const SConfig &config, float tiredness, float &lo, float &hi)
{
	const float half = drillGreenHalfWidth(config, tiredness);
	lo = std::min(std::max(50.0f - half, 0.0f), 100.0f);
	hi = std::min(std::max(50.0f + half, 0.0f), 100.0f);
}

bool isNominalAction(EAction action, EPhase phase, bool drillStanzas)
{
	if (action == ActionStrike && phase == PhaseBite)
		return true;
	if (phase == PhaseDrill)
	{
		if (!drillStanzas)
			return action == ActionStrike;
		return action == ActionReel || action == ActionGive;
	}
	return action == ActionReel && phase == PhaseWaiting;
}

sint32 actionStaminaCost(const SActionParams &params, EAction action, EPhase phase, bool drillStanzas)
{
	if (action == ActionReel && phase == PhaseWaiting)
		return 0; // cancelling a cast is free
	if (!isNominalAction(action, phase, drillStanzas))
		return 0;
	return std::max(params.StaminaCost, (sint32)0);
}

NLMISC::TGameCycle saturatingTickAdd(NLMISC::TGameCycle now, NLMISC::TGameCycle ticks)
{
	const NLMISC::TGameCycle maxCycle = std::numeric_limits<NLMISC::TGameCycle>::max();
	if (ticks > maxCycle - now)
		return maxCycle;
	return now + ticks;
}

CFishingSession::CFishingSession()
{
	reset();
}

void CFishingSession::reset()
{
	_Phase = PhaseNone;
	_Outcome = OutcomeNone;
	_StartCycle = 0;
	_BiteCycle = 0;
	_WindowEndCycle = 0;
	_EndCycle = 0;
	_BiteWillCome = true;
	_FishStamina = 0;
	_InitialStamina = 0;
	_LineHealth = 0;
	_PullsDone = 0;
	_PullWindowEndCycle = 0;
	_FightRestCycle = 0;
	_StrikeQualityBonus = 0;
	_Tension = 0.0f;
	_Tiredness = 0.0f;
	_Dart = DartNeutral;
	_DartEndCycle = 0;
	_DrillTickCycle = 0;
	_SlackCycle = 0;
	_DartRoll = 0;
	_StrokePending = false;
	_StrokeAction = ActionReel;
	_StrokeStep = 0;
	_StrokeEndCycle = 0;
	_DrillEndCycle = 0;
}

bool CFishingSession::begin(const SConfig &config, NLMISC::TGameCycle now, sint32 biteDelay, bool biteWillCome)
{
	if (isActive())
		return false;
	if (biteDelay < 0)
		return false;

	_Config = config;
	_Phase = PhaseWaiting;
	_Outcome = OutcomeNone;
	_StartCycle = now;
	_BiteCycle = saturatingTickAdd(now, (NLMISC::TGameCycle)biteDelay);
	_WindowEndCycle = 0;
	_BiteWillCome = biteWillCome;
	_StrikeQualityBonus = 0;
	_Tension = config.DrillTensionStart;
	_Tiredness = 0.0f;
	_Dart = DartNeutral;
	_DartEndCycle = 0;
	_DrillTickCycle = 0;
	_SlackCycle = 0;
	_DartRoll = config.FightDartSeed;
	_StrokePending = false;
	_StrokeEndCycle = 0;
	_DrillEndCycle = 0;

	// The session must at least outlive the bite window and its slack.
	NLMISC::TGameCycle needed = saturatingTickAdd((NLMISC::TGameCycle)biteDelay, _Config.StrikeWindow);
	needed = saturatingTickAdd(needed, _Config.StrikeSlack);
	needed = saturatingTickAdd(needed, 1);
	_EndCycle = saturatingTickAdd(now, std::max(_Config.MaxDuration, needed));
	return true;
}

NLMISC::TGameCycle CFishingSession::strikeDeadlineCycle() const
{
	return saturatingTickAdd(_WindowEndCycle, _Config.StrikeSlack);
}

bool CFishingSession::isStrikeAccepted(NLMISC::TGameCycle now) const
{
	return _Phase == PhaseBite && now >= _BiteCycle && now <= strikeDeadlineCycle();
}

SEvent CFishingSession::update(NLMISC::TGameCycle now)
{
	if (_Phase == PhaseWaiting)
	{
		if (now >= _BiteCycle)
		{
			if (!_BiteWillCome)
			{
				// The roll said no fish takes the bait: the cast ends at the rolled bite cycle.
				_Phase = PhaseDone;
				_Outcome = OutcomeNoBite;
				return SEvent(EventOutcome, OutcomeNoBite);
			}
			_Phase = PhaseBite;
			// The window opens at the absolute bite cycle, not at the tick that noticed it.
			_WindowEndCycle = saturatingTickAdd(_BiteCycle, _Config.StrikeWindow);
			return SEvent(EventBiteStarted);
		}
	}
	else if (_Phase == PhaseBite)
	{
		// With action stanzas the strike grade decides the window (easy x1.5 is the widest), so
		// the session only spooks once even the easy grade can no longer strike.
		NLMISC::TGameCycle windowEnd = _WindowEndCycle;
		if (_Config.DrillStanzas)
			windowEnd = saturatingTickAdd(_BiteCycle, scaledStrikeWindow(_Config.StrikeWindow, MaxStrikeWindowFactor));
		if (now > saturatingTickAdd(windowEnd, _Config.StrikeSlack))
		{
			_Phase = PhaseDone;
			_Outcome = OutcomeSpooked;
			return SEvent(EventOutcome, OutcomeSpooked);
		}
	}
	else if (_Phase == PhaseDrill)
	{
		if (_Config.DrillStanzas)
		{
			// FI-90: a stroke whose bar just ended resolves first (it can land or lose the fish),
			// then the FI-90 drill deadline, then the fish drift and tiring for this tick.
			if (_StrokePending && now >= _StrokeEndCycle)
			{
				const SEvent ev = resolveStroke(now);
				if (ev.Type != EventNone)
					return ev;
			}
			if (_DrillEndCycle != 0 && now >= _DrillEndCycle)
			{
				// FI-90: the fight ran out of time with the fish still hooked. A stroke that
				// has not ended yet is cancelled; nothing applies after the fight is over.
				_StrokePending = false;
				_StrokeEndCycle = 0;
				_StrokeStep = 0;
				_Phase = PhaseDone;
				_Outcome = OutcomeTimeout;
				return SEvent(EventOutcome, OutcomeTimeout);
			}
			// FI-73 tension drill: advance drift, tiring, snap and slack checks once per tick.
			const NLMISC::TGameCycle ticks = (now > _DrillTickCycle) ? (now - _DrillTickCycle) : 0;
			if (ticks != 0)
			{
				const SEvent ev = advanceDrill(ticks, now);
				if (ev.Type != EventNone)
					return ev;
			}
		}
		else if (_PullWindowEndCycle != 0)
		{
			// The fish is pulling and the player did not answer in time.
			if (now > saturatingTickAdd(_PullWindowEndCycle, _Config.FightSlack))
				return crackLine(now, EventOutcome);
		}
		else if (now >= _FightRestCycle)
		{
			// The fish starts the next pull window (legacy root-only drill).
			_PullWindowEndCycle = saturatingTickAdd(now, _Config.FightWindow);
			return SEvent(EventDrillPullStarted);
		}
	}

	if (isActive() && now > _EndCycle)
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeExpired;
		return SEvent(EventOutcome, OutcomeExpired);
	}

	return SEvent();
}

SEvent CFishingSession::onAction(EAction action, NLMISC::TGameCycle now)
{
	return onAction(action, SActionParams(), now);
}

SEvent CFishingSession::onAction(EAction action, const SActionParams &params, NLMISC::TGameCycle now)
{
	if (!isActive())
		return SEvent();

	if (!_Config.DrillStanzas)
	{
		// Legacy root-only phrase: only the re-click strike exists, later actions stay ignored.
		if (action != ActionStrike)
			return SEvent();
		if (_Phase == PhaseDrill)
			return onDrillClick(now);
	}
	else if (_Phase == PhaseDrill)
	{
		return onDrillAction(action, params, now);
	}

	if (_Phase == PhaseWaiting)
	{
		if (_Config.DrillStanzas && action == ActionReel)
		{
			// Reel in while waiting cancels the cast; bait stays spent and no stamina is paid.
			_Phase = PhaseDone;
			_Outcome = OutcomeAborted;
			return SEvent(EventOutcome, OutcomeAborted);
		}
		if (action != ActionStrike)
			return SEvent();
		if (!_BiteWillCome)
		{
			// No fish took the bait: striking early cannot spook anything, and it does not
			// end the cast either. The session closes at the rolled bite cycle.
			return SEvent();
		}
		// Too early, before the bite: the fish is spooked.
		_Phase = PhaseDone;
		_Outcome = OutcomeSpooked;
		return SEvent(EventStrikeResult, OutcomeSpooked);
	}

	if (_Phase == PhaseBite)
	{
		if (action != ActionStrike)
		{
			// Wrong stanza in the bite window: with action stanzas it spooks like a bad strike.
			if (!_Config.DrillStanzas)
				return SEvent();
			_Phase = PhaseDone;
			_Outcome = OutcomeSpooked;
			return SEvent(EventStrikeResult, OutcomeSpooked);
		}

		bool accepted = false;
		if (_Config.DrillStanzas)
		{
			const NLMISC::TGameCycle window = scaledStrikeWindow(_Config.StrikeWindow, clampedStrikeFactor(params.StrikeWindowFactor));
			const NLMISC::TGameCycle windowEnd = saturatingTickAdd(_BiteCycle, window);
			accepted = (now >= _BiteCycle && now <= saturatingTickAdd(windowEnd, _Config.StrikeSlack));
		}
		else
			accepted = isStrikeAccepted(now);

		if (accepted && params.StaminaAvailable)
		{
			_StrikeQualityBonus = std::min(std::max(params.StrikeQuality, (sint32)0), (sint32)30);
			// FI-73 tension drill: the fight is tension driven, FightPulls is not the gate. The
			// legacy pull drill still lands a species with 0 pulls at once (an easy fish).
			if (_Config.FightPulls > 0 || _Config.DrillStanzas)
				return enterDrill(now);

			_Phase = PhaseDone;
			_Outcome = OutcomeLanded;
			return SEvent(EventStrikeResult, OutcomeLanded);
		}
		if (accepted)
			return SEvent(); // no stamina: the window stays open, no progress and no spook

		_Phase = PhaseDone;
		_Outcome = OutcomeSpooked;
		return SEvent(EventStrikeResult, OutcomeSpooked);
	}

	return SEvent();
}

SEvent CFishingSession::onDrillAction(EAction action, const SActionParams &params, NLMISC::TGameCycle now)
{
	// FI-73 tension drill: only Reel and Give answer here; a wrong sub-stanza is refused
	// without any state change (the phrase announces it). Insufficient STA refuses too.
	if (action != ActionReel && action != ActionGive)
		return SEvent();
	if (!params.StaminaAvailable)
		return SEvent();

	// FI-90: one stroke runs at a time. While its action bar runs, a further click is refused
	// without STA or state change; the tension step lands at the bar end (resolveStroke).
	if (drillStrokeRunning(now))
		return SEvent();

	// FI-122: a click at exactly the bar-end tick can arrive before update() has run resolveStroke().
	// Resolve the due stroke first (its step, autocatch or snap/slack result applies and its event
	// is reported); the new click is not started on that tick. A pending stroke is never overwritten.
	if (_StrokePending)
		return resolveStroke(now);

	_StrokePending = true;
	_StrokeAction = action;
	_StrokeStep = (action == ActionReel) ? clampedDrillStep(params.ReelProgress) : -clampedDrillStep(params.GiveProgress);
	_StrokeEndCycle = saturatingTickAdd(now, _Config.DrillActionTicks);
	return SEvent(EventDrillStrokeStarted);
}

/*
 * FI-90: a stroke bar ended at 'now'. A tired Reel lands the fish at once (autocatch, no land
 * tension); otherwise the signed tension step applies and the snap and slack checks run on the
 * new tension. While the fish is tired enough, snap and slack cannot lose it: only the drill
 * deadline can end a tired fight.
 */
SEvent CFishingSession::resolveStroke(NLMISC::TGameCycle now)
{
	const EAction action = _StrokeAction;
	const sint32 step = _StrokeStep;
	_StrokePending = false;
	_StrokeEndCycle = 0;
	_StrokeStep = 0;

	if (action == ActionReel && tiredEnough())
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeLanded;
		return SEvent(EventStrikeResult, OutcomeLanded);
	}

	_Tension = std::min(std::max(_Tension + (float)step, 0.0f), 100.0f);
	if (tiredEnough())
		return SEvent(EventDrillStrokeCompleted);

	if (_Tension >= (float)_Config.DrillSnapTension)
	{
		// Reeling a not-yet-tired fish to the snap edge loses the line at once.
		_Phase = PhaseDone;
		_Outcome = OutcomeLost;
		return SEvent(EventOutcome, OutcomeLost);
	}

	// A stroke can bring the line to (or out of) the slack limit; the grace timer follows.
	if (_Tension <= (float)_Config.DrillSlackTension)
	{
		if (_SlackCycle == 0)
			_SlackCycle = now;
	}
	else
		_SlackCycle = 0;
	return SEvent(EventDrillStrokeCompleted);
}

/*
 * FI-90: ticks left on the drill deadline for the DRILL snapshot's trailing timeLeftDs.
 * The client rejects values above 6000, so the field saturates there: 6000 stands for a
 * drill without a limit (the EGS CVar always sets one), 0 outside a drill or once expired.
 */
uint16 CFishingSession::drillTimeLeftDs(NLMISC::TGameCycle now) const
{
	if (_Phase != PhaseDrill)
		return 0;
	if (_DrillEndCycle == 0)
		return 6000;
	if (now >= _DrillEndCycle)
		return 0;
	const NLMISC::TGameCycle left = _DrillEndCycle - now;
	return (left > 6000u) ? (uint16)6000 : (uint16)left;
}

SEvent CFishingSession::enterDrill(NLMISC::TGameCycle now)
{
	_Phase = PhaseDrill;
	_Outcome = OutcomeNone;
	_LineHealth = _Config.FightMaxMissed;
	_PullsDone = 0;
	_FightRestCycle = 0;

	// The fight must fit into the session: reserve a full answer budget on top of the hard limit.
	const NLMISC::TGameCycle needed = saturatingTickAdd(fightBudgetTicks(_Config), 1);
	_EndCycle = std::max(_EndCycle, saturatingTickAdd(now, needed));

	if (_Config.DrillStanzas)
	{
		// FI-73 tension drill: the fight opens mid-bar with a fresh dart; the first impulse follows.
		_Tension = std::min(std::max(_Config.DrillTensionStart, 0.0f), 100.0f);
		_Tiredness = 0.0f;
		_DrillTickCycle = now;
		_SlackCycle = 0;
		_StrokePending = false;
		_StrokeEndCycle = 0;
		_StrokeStep = 0;
		// FI-90: hard drill deadline; the session timer must not expire the fight earlier.
		_DrillEndCycle = (_Config.DrillTimeLimitTicks != 0) ? saturatingTickAdd(now, _Config.DrillTimeLimitTicks) : 0;
		if (_DrillEndCycle != 0)
			_EndCycle = std::max(_EndCycle, saturatingTickAdd(_DrillEndCycle, 1));
		rollDart(now);
		return SEvent(EventDrillDartChanged);
	}

	_FishStamina = _Config.FightPulls;
	_InitialStamina = _Config.FightPulls;
	// The fish is hooked and starts pulling at once.
	_PullWindowEndCycle = saturatingTickAdd(now, _Config.FightWindow);
	return SEvent(EventDrillPullStarted);
}

void CFishingSession::rollDart(NLMISC::TGameCycle now)
{
	// Deterministic LCG (pure, testable): shore 40%, neutral 20%, sea 40%.
	_DartRoll = _DartRoll * 1664525u + 1013904223u;
	const uint32 bucket = (_DartRoll >> 8) % 10u;
	if (bucket < 4u)
		_Dart = DartShore;
	else if (bucket < 6u)
		_Dart = DartNeutral;
	else
		_Dart = DartSea;
	_DartEndCycle = saturatingTickAdd(now, std::max(_Config.DrillDartTicks, (NLMISC::TGameCycle)1));
}

SEvent CFishingSession::advanceDrill(NLMISC::TGameCycle ticks, NLMISC::TGameCycle now)
{
	_DrillTickCycle = now;

	// FI-90: a tired fish keeps the full band: drift, tiring and the snap/slack checks stop, one
	// Reel stroke lands it; only the stroke resolution or the deadline can end the fight now.
	if (tiredEnough())
		return SEvent();

	if (now >= _DartEndCycle)
	{
		rollDart(now);
		return SEvent(EventDrillDartChanged);
	}

	const float perTick = (float)ticks / 10.0f;
	if (_Dart == DartShore)
		_Tension = std::min(_Tension + _Config.DrillRunRate * perTick, 100.0f);
	else if (_Dart == DartSea)
		_Tension = std::max(_Tension - _Config.DrillSulkRate * perTick, 0.0f);

	// The fish only tires while the tension stays inside the green band.
	float lo = 0.0f;
	float hi = 0.0f;
	drillGreenBand(_Config, _Tiredness, lo, hi);
	const bool wasTiredEnough = tiredEnough();
	if (_Tension >= lo && _Tension <= hi)
		_Tiredness = std::min(_Tiredness + _Config.DrillTiredRate * perTick, 100.0f);
	if (!wasTiredEnough && tiredEnough())
		return SEvent(EventDrillTiredReached);

	if (!tiredEnough() && _Tension >= (float)_Config.DrillSnapTension)
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeLost;
		return SEvent(EventOutcome, OutcomeLost);
	}

	// Slack: the fish escapes when the line stays at or below the slack limit for the grace time.
	if (_Tension <= (float)_Config.DrillSlackTension)
	{
		if (_SlackCycle == 0)
			_SlackCycle = now;
		else if (now >= saturatingTickAdd(_SlackCycle, _Config.DrillSlackGrace))
		{
			_Phase = PhaseDone;
			_Outcome = OutcomeLost;
			return SEvent(EventOutcome, OutcomeLost);
		}
	}
	else
		_SlackCycle = 0;
	return SEvent();
}

SEvent CFishingSession::onDrillClick(NLMISC::TGameCycle now)
{
	if (_PullWindowEndCycle != 0 && now <= saturatingTickAdd(_PullWindowEndCycle, _Config.FightSlack))
	{
		// The pull was answered: the fish tires by one stamina step.
		++_PullsDone;
		--_FishStamina;
		_PullWindowEndCycle = 0;
		if (_FishStamina <= 0)
		{
			_Phase = PhaseDone;
			_Outcome = OutcomeLanded;
			return SEvent(EventStrikeResult, OutcomeLanded);
		}
		_FightRestCycle = saturatingTickAdd(now, _Config.FightRestDelay);
		return SEvent();
	}

	// Clicked while the fish was not pulling: that cracks the line.
	return crackLine(now, EventStrikeResult);
}

SEvent CFishingSession::crackLine(NLMISC::TGameCycle now, EEvent eventType)
{
	--_LineHealth;
	_PullWindowEndCycle = 0;
	if (_LineHealth < 0)
	{
		_Phase = PhaseDone;
		_Outcome = OutcomeLost;
		return SEvent(eventType, OutcomeLost);
	}
	// The fish had a moment of quiet and takes back some strength, never past its starting stamina.
	_FishStamina = std::min(_FishStamina + _Config.FightRecovery, _InitialStamina);
	_FightRestCycle = saturatingTickAdd(now, _Config.FightRestDelay);
	return SEvent(EventDrillLineStrain);
}

void CFishingSession::abort()
{
	if (!isActive())
		return;

	_Phase = PhaseDone;
	_Outcome = OutcomeAborted;
}

/*
 * Extract the factor of one 'key:factor' entry. Returns false when the list holds no such entry
 * (a bare 'key' without a ':' is not an entry, a 'key:' without a factor is one and means 1.0).
 */
static bool findModifierFactor(const std::string &list, const std::string &key, float &factor)
{
	// The config keys are matched case-insensitively: "Winter" and "winter" behave the same.
	std::string want = key;
	std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return (char)std::tolower(c); });

	std::istringstream entries(list);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string::size_type sep = entry.find(':');
		if (sep == std::string::npos)
			continue; // not a 'key:factor' entry

		std::string name = entry.substr(0, sep);
		const std::string::size_type first = name.find_first_not_of(" \t");
		const std::string::size_type last = name.find_last_not_of(" \t");
		if (first == std::string::npos)
			continue;
		name = name.substr(first, last - first + 1);
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		if (name != want)
			continue;

		const std::string value = entry.substr(sep + 1);
		if (value.find_first_not_of(" \t") == std::string::npos)
		{
			factor = 1.0f; // 'key:' without a factor: no modifier
			return true;
		}
		factor = std::max((float)std::atof(value.c_str()), 0.0f);
		return true;
	}
	return false;
}

float lookupModifierFactor(const std::string &list, const std::string &key)
{
	float factor = 1.0f;
	findModifierFactor(list, key, factor);
	return factor;
}

bool nameListAllows(const std::string &list, const std::string &key)
{
	if (list.empty())
		return true; // empty whitelist: allow all (deposit match* semantics, shipped behaviour)

	std::string want = key;
	std::transform(want.begin(), want.end(), want.begin(), [](unsigned char c) { return (char)std::tolower(c); });

	std::istringstream entries(list);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string::size_type first = entry.find_first_not_of(" \t");
		if (first == std::string::npos)
			continue; // blank entry
		const std::string::size_type last = entry.find_last_not_of(" \t");
		std::string name = entry.substr(first, last - first + 1);
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		if (name == want)
			return true;
	}
	return false;
}

float lookupSheetModifierFactor(const std::string &list, const std::string &sheetName, uint32 sheetId)
{
	if (list.empty())
		return 1.0f;

	float factor = 1.0f;
	// The numeric id is the unambiguous spelling, so it wins over the two name spellings.
	if (findModifierFactor(list, std::to_string(sheetId), factor))
		return factor;
	if (findModifierFactor(list, sheetName, factor))
		return factor;
	const std::string::size_type dot = sheetName.rfind('.');
	if (dot != std::string::npos && findModifierFactor(list, sheetName.substr(0, dot), factor))
		return factor;
	return 1.0f;
}

uint16 capCatchQuality(sint32 quality, uint16 rodQuality)
{
	sint32 capped = std::min(std::max(quality, (sint32)1), (sint32)250);
	if (rodQuality > 0)
		capped = std::min(capped, (sint32)std::min(rodQuality, (uint16)250));
	return (uint16)capped;
}

float baitQualityFactor(uint16 baitQuality, float bonus)
{
	if (bonus <= 0.0f || baitQuality == 0)
		return 1.0f;
	const float clampedQuality = (float)std::min(baitQuality, (uint16)250);
	return 1.0f + bonus * (clampedQuality / 250.0f);
}

bool mpFamilyAllowed(const std::string &allowlist, uint32 familyId)
{
	// RM_FAMILY::Unknown is 0 and no allowlist entry can name it: fail closed.
	if (familyId == 0)
		return false;

	std::istringstream entries(allowlist);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string::size_type first = entry.find_first_not_of(" \t");
		if (first == std::string::npos)
			continue;
		const std::string::size_type last = entry.find_last_not_of(" \t");
		const std::string item = entry.substr(first, last - first + 1);

		// 'from' or 'from-to'; anything else (a name, a sign, a one-sided range) is skipped.
		const std::string::size_type dash = item.find('-');
		std::string fromText = item;
		std::string toText = item;
		if (dash != std::string::npos)
		{
			fromText = item.substr(0, dash);
			toText = item.substr(dash + 1);
			if (toText.empty() || toText.find_first_not_of("0123456789") != std::string::npos)
				continue; // a range needs both ends
		}
		if (fromText.empty() || fromText.find_first_not_of("0123456789") != std::string::npos)
			continue;

		const uint32 from = (uint32)std::strtoul(fromText.c_str(), nullptr, 10);
		const uint32 to = (uint32)std::strtoul(toText.c_str(), nullptr, 10);
		if (familyId >= from && familyId <= to)
			return true;
	}
	return false;
}

uint16 bandMinForQualityMax(sint32 qualityMax)
{
	const sint32 clamped = std::min(std::max(qualityMax, (sint32)50), (sint32)250);
	return (uint16)(((clamped - 1) / 50) * 50 + 1);
}

uint16 applyBandQuality(sint32 natural, sint32 strikeBonus, sint32 bandMin, sint32 bandMax, uint16 rodQuality)
{
	sint32 low = std::min(std::max(bandMin, (sint32)1), (sint32)250);
	sint32 high = std::min(std::max(bandMax, (sint32)1), (sint32)250);
	if (low > high)
		std::swap(low, high);
	sint32 quality = natural + strikeBonus;
	quality = std::min(std::max(quality, low), high);
	return capCatchQuality(quality, rodQuality);
}

uint16 catchQualityForEntry(const SCatchQualityInputs &inputs, sint32 entryLevel)
{
	sint32 natural = entryLevel;
	if (natural == 0)
		natural = inputs.SkillValue;
	natural += inputs.SkillQuality;
	return applyBandQuality(natural + inputs.ChumBonus, inputs.StrikeBonus + inputs.MethodBias + inputs.BaitBias, inputs.BandMin, inputs.BandMax, inputs.RodQuality);
}

uint32 catchStackRoom(sint32 requestedQuality, sint32 existingQuality, uint32 existingStackSize, uint32 maxStackSize)
{
	if (requestedQuality < 0 || requestedQuality != existingQuality)
		return 0;
	if (existingStackSize >= maxStackSize)
		return 0;
	return maxStackSize - existingStackSize;
}

sint32 focusDrainForTicks(sint32 budget, float methodFactor, float drainSeconds, NLMISC::TGameCycle elapsedTicks)
{
	if (budget <= 0 || elapsedTicks == 0 || !(methodFactor > 0.0f) || !(drainSeconds > 0.0f))
		return 0;
	const double drained = (double)budget * (double)methodFactor * (double)elapsedTicks / ((double)drainSeconds * 10.0);
	if (!(drained > 0.0))
		return 0;
	if (drained >= (double)budget)
		return budget;
	return (sint32)drained;
}

sint32 focusRefundAmount(sint32 drained, float ratio)
{
	if (drained <= 0 || !(ratio > 0.0f))
		return 0;
	if (ratio > 1.0f)
		ratio = 1.0f;
	return (sint32)((double)drained * (double)ratio);
}

uint16 chumPowerFor(uint16 itemQuality, sint32 grade)
{
	const sint32 g = std::min(std::max(grade, (sint32)1), (sint32)25);
	const sint32 power = (sint32)itemQuality + 10 * (g - 1);
	const sint32 clamped = std::min(std::max(power, (sint32)1), (sint32)250);
	return (uint16)clamped;
}

float chumBiteChanceFactor(uint16 power, float bonus)
{
	if (!(bonus > 0.0f))
		return 1.0f;
	return 1.0f + bonus * (float)power / 250.0f;
}

sint32 chumQualityBonus(uint16 power, float bonus)
{
	if (!(bonus > 0.0f))
		return 0;
	return (sint32)std::round(bonus * (float)power / 250.0f);
}

sint32 baitQualityBias(uint16 baitQuality, float bonus)
{
	// FI-63: same shape as chumQualityBonus, on the bait item quality (capped at the range 250).
	if (!(bonus > 0.0f))
		return 0;
	return (sint32)std::round(bonus * (float)std::min((uint16)250, baitQuality) / 250.0f);
}

// FI-123: title class helpers (fishing.h). The thresholds are the ones the client title table was
// written for; only the sources are new (species profile weight, species window).
ETitleSize titleSizeForWeightGrams(uint32 weightGrams)
{
	if (weightGrams >= TitleSizeBigMinGrams)
		return TitleSizeBig;
	if (weightGrams >= TitleSizeMediumMinGrams)
		return TitleSizeMedium;
	return TitleSizeSmall;
}

ETitleBehaviour titleBehaviourForWindowTicks(NLMISC::TGameCycle windowTicks)
{
	if (windowTicks <= TitleBehaviourAgileMaxTicks)
		return TitleBehaviourAgile;
	if (windowTicks <= TitleBehaviourNormalMaxTicks)
		return TitleBehaviourNormal;
	return TitleBehaviourSluggish;
}

uint8 fishTitleClass(uint32 weightGrams, NLMISC::TGameCycle windowTicks)
{
	const uint32 sizeClass = (uint32)titleSizeForWeightGrams(weightGrams);
	const uint32 behaviourClass = (uint32)titleBehaviourForWindowTicks(windowTicks);
	return (uint8)(sizeClass * 3u + behaviourClass);
}

// FI-123: field clamps of one FishingFightProfiles entry, with the bounds of the phrase CVars.
namespace {
sint32 clampedProfileInt(const std::string &text, sint32 lo, sint32 hi)
{
	double value = 0.0;
	if (!parseProfileNumber(text, value))
		return lo; // a non-numeric field reads as the lower bound, like the phrase clampedAtoi
	const double clamped = std::min(std::max(value, (double)lo), (double)hi);
	return (sint32)(clamped >= 0.0 ? clamped + 0.5 : clamped - 0.5);
}

uint32 clampedProfileWeightGrams(const std::string &text)
{
	double value = 0.0;
	if (!parseProfileNumber(text, value) || value <= 0.0)
		return 0; // no usable size source: the title falls back to the sheet weight
	return (uint32)std::min(value + 0.5, 100000.0);
}

// The same conversion as the phrase ticksFromSeconds: 0 for a non-positive time, capped at 1e6 ticks.
NLMISC::TGameCycle profileTicksFromSeconds(const std::string &text)
{
	double seconds = 0.0;
	if (!parseProfileNumber(text, seconds) || !(seconds > 0.0))
		return 0;
	if (seconds > 100000.0)
		return 1000000;
	return (NLMISC::TGameCycle)(seconds * 10.0 + 0.5);
}
}

bool parseFightProfileEntry(const std::string &entry, SFightProfileEntry &out)
{
	const std::string trimmed = trimmedText(entry);
	if (trimmed.empty())
		return false;

	std::vector<std::string> fields;
	std::istringstream stream(trimmed);
	std::string field;
	while (std::getline(stream, field, ':'))
		fields.push_back(field);
	if (fields.size() < 5 || fields.size() > 6)
		return false;

	const std::string sheet = trimmedText(fields[0]);
	if (sheet.empty())
		return false;

	double xp = 0.0;
	if (!parseProfileNumber(fields[4], xp))
		xp = 0.0;

	out.Sheet = sheet;
	out.Pulls = clampedProfileInt(fields[1], 0, 100);
	out.Window = profileTicksFromSeconds(fields[2]);
	out.MaxMissed = clampedProfileInt(fields[3], 0, 100);
	out.XpFactor = (float)std::min(std::max(xp, 0.0), 1000.0);
	out.WeightGrams = fields.size() >= 6 ? clampedProfileWeightGrams(fields[5]) : 0;
	return true;
}

NLMISC::TGameCycle fightBudgetTicks(const SConfig &config)
{
	const unsigned long long maxBudget = 2000000000ULL;
	if (config.DrillStanzas)
	{
		// FI-73 tension drill worst case: ticks to tire the fish, two dart turns and the slack grace tail.
		const float rate = (config.DrillTiredRate > 0.0f) ? config.DrillTiredRate : 4.0f;
		const double tiredTicks = (double)std::max(config.DrillTiredEnough, 0.0f) * 10.0 / (double)rate;
		const unsigned long long steps = (unsigned long long)(tiredTicks + 2.0 * (double)config.DrillDartTicks + (double)config.DrillSlackGrace + 1.0);
		if (steps == 0 || steps > maxBudget)
			return (NLMISC::TGameCycle)maxBudget;
		return (NLMISC::TGameCycle)steps;
	}
	const sint32 pulls = config.FightPulls < 0 ? 0 : config.FightPulls;
	const unsigned long long steps = (unsigned long long)pulls;
	if (steps == 0)
		return 0;
	const unsigned long long stepBudget = (unsigned long long)config.FightWindow + (unsigned long long)config.FightSlack + (unsigned long long)config.FightRestDelay;
	if (stepBudget == 0)
		return 0;
	// Saturate before the multiply too: steps * stepBudget can wrap 64 bit with extreme CVars.
	if (steps > maxBudget / stepBudget)
		return (NLMISC::TGameCycle)maxBudget;
	return (NLMISC::TGameCycle)(steps * stepBudget);
}

NLMISC::TGameCycle fightBarEstimateTicks(const SConfig &config, sint32 remainingStamina)
{
	if (remainingStamina <= 0)
		return 0;
	// Legacy drill: one stamina step per accepted pull, answered near the window midpoint.
	const unsigned long long steps = (unsigned long long)remainingStamina;
	const unsigned long long stepTicks = (unsigned long long)(config.FightWindow / 2) + (unsigned long long)config.FightRestDelay;
	const NLMISC::TGameCycle budget = fightBudgetTicks(config);
	const unsigned long long maxBudget = (unsigned long long)budget;
	if (stepTicks == 0 || steps > maxBudget / stepTicks)
		return budget; // saturating and clamped: the bar never promises more than the worst case
	const unsigned long long estimate = steps * stepTicks;
	return (estimate > maxBudget) ? budget : (NLMISC::TGameCycle)estimate;
}

/*
 * FI-76: the tick the EXTRACTING half of a reel stroke goes out on. The EGS packs the behaviour
 * property once per tick, so the two halves need two ticks or the client only sees the last one.
 * The gap shrinks when the drill pause is shorter than it, but never below one tick: with a 0 or
 * 1 tick rest delay the shard accepts an answer almost immediately and no gap is collision free.
 */
NLMISC::TGameCycle reelStrokeFollowUpTick(NLMISC::TGameCycle endTick, NLMISC::TGameCycle restDelay)
{
	NLMISC::TGameCycle gap = ReelStrokeGapTicks;
	if (gap >= restDelay)
		gap = (restDelay > 1) ? (restDelay - 1) : 1;
	return saturatingTickAdd(endTick, gap);
}

bool parseSpotRegion(const std::string &text, ESpotRegion &region)
{
	if (text == "forest")
		region = SpotRegionForest;
	else if (text == "desert")
		region = SpotRegionDesert;
	else if (text == "jungle")
		region = SpotRegionJungle;
	else if (text == "lake")
		region = SpotRegionLake;
	else if (text == "roots")
		region = SpotRegionRoots;
	else
		return false;
	return true;
}

SKILLS::ESkills regionSkill(ESpotRegion region)
{
	switch (region)
	{
	case SpotRegionForest: return SKILLS::SFIFFAEM;
	case SpotRegionDesert: return SKILLS::SFIFDAEM;
	case SpotRegionJungle: return SKILLS::SFIFJAEM;
	case SpotRegionLake: return SKILLS::SFIFLAEM;
	case SpotRegionRoots: return SKILLS::SFIFPAEM;
	default: return SKILLS::SFI;
	}
}

namespace {
// Strict decimal field readers: a field must hold one number and nothing else.
bool parseSpotDouble(const std::string &text, double &value)
{
	std::istringstream in(text);
	in >> value;
	if (in.fail())
		return false;
	std::string trailing;
	return !(in >> trailing);
}

bool parseSpotSInt64(const std::string &text, sint64 &value)
{
	std::istringstream in(text);
	in >> value;
	if (in.fail())
		return false;
	std::string trailing;
	return !(in >> trailing);
}
}

bool parseSpotDef(const std::string &visualSheet, const std::string &lootTable, double x, double y, const std::string &radiusText, const std::string &stockText, const std::string &respawnText, const std::string &regionText, SSpotDef &spot, std::string &error)
{
	if (visualSheet.empty())
	{
		error = "spot has no visual sheet";
		return false;
	}
	if (lootTable.empty())
	{
		error = "spot has no loot table";
		return false;
	}

	double radius = 0.0;
	sint64 stock = 0, respawnSeconds = 0;
	if (!parseSpotDouble(radiusText, radius) || !parseSpotSInt64(stockText, stock) || !parseSpotSInt64(respawnText, respawnSeconds))
	{
		error = "malformed spot field (radius, stock and respawn_seconds must be numbers)";
		return false;
	}

	// FI-59: an empty region defaults to desert.
	ESpotRegion region = SpotRegionDesert;
	if (!regionText.empty() && !parseSpotRegion(regionText, region))
	{
		error = "unknown fishing spot region (want: forest|desert|jungle|lake|roots)";
		return false;
	}

	// 'nan' and 'inf' parse as numbers; neither can ever be a position or a radius.
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(radius))
	{
		error = "spot has a non-finite number";
		return false;
	}
	// The mirror stores positions in millimetres; a coordinate near the map border is a data error.
	if (std::fabs(x) > 100000.0 || std::fabs(y) > 100000.0)
	{
		error = "spot coordinates out of range (max 100000 m)";
		return false;
	}
	if (stock < 0)
	{
		error = "spot stock is negative";
		return false;
	}
	if (respawnSeconds < 0)
	{
		error = "spot respawn_seconds is negative";
		return false;
	}

	// Soft bounds clamp instead of refusing: 604800 s * 10 still fits in a TGameCycle.
	if (radius <= 0.0)
		radius = 2.0;
	else if (radius > 100.0)
		radius = 100.0;
	if (stock > 0xffff)
		stock = 0xffff;
	if (respawnSeconds > 604800)
		respawnSeconds = 604800;

	spot.VisualSheet = visualSheet;
	spot.X = (float)x;
	spot.Y = (float)y;
	spot.Radius = (float)radius;
	spot.Stock = (uint16)stock;
	spot.RespawnSeconds = (uint32)respawnSeconds;
	spot.LootTable = lootTable;
	spot.Region = region;
	return true;
}

std::vector<uint32> selectActiveSpots(uint32 candidateCount, uint32 activeCount, uint64 rotationIndex)
{
	// FI-64: the candidate ring rotates by one position per rotationIndex, so every candidate is
	// active for the same number of consecutive rotation periods (equal share) and the selection
	// is periodic with candidateCount.
	std::vector<uint32> selected;
	if (candidateCount == 0)
		return selected;
	if (activeCount == 0 || activeCount >= candidateCount)
	{
		for (uint32 i = 0; i < candidateCount; ++i)
			selected.push_back(i);
		return selected;
	}

	const uint32 start = (uint32)(rotationIndex % candidateCount);
	for (uint32 i = 0; i < activeCount; ++i)
		selected.push_back((start + i) % candidateCount);
	std::sort(selected.begin(), selected.end());
	return selected;
}
}

/* End of fishing.cpp */
