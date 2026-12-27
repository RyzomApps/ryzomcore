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
// Strike grade window bounds (FI-56): Easy 1.5, Medium 1.0, Hard 0.65.
const float MinStrikeWindowFactor = 0.65f;
const float MaxStrikeWindowFactor = 1.5f;

float clampedStrikeFactor(float factor)
{
	if (!(factor > 0.0f))
		return MinStrikeWindowFactor;
	return std::min(std::max(factor, MinStrikeWindowFactor), MaxStrikeWindowFactor);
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

void splitFields(const std::string &text, char delimiter, std::vector<std::string> &fields)
{
	fields.clear();
	std::string::size_type start = 0;
	while (start < text.size())
	{
		const std::string::size_type pos = text.find(delimiter, start);
		if (pos == std::string::npos)
		{
			fields.push_back(text.substr(start));
			break;
		}
		fields.push_back(text.substr(start, pos - start));
		start = pos + 1;
	}
}

bool parseStrictDouble(const std::string &text, double &value)
{
	const std::string field = trimmedText(text);
	if (field.empty())
		return false;
	char *end = nullptr;
	value = std::strtod(field.c_str(), &end);
	return end != field.c_str() && *end == '\0' && std::isfinite(value);
}

bool parseMethodName(const std::string &name, EMethod &method)
{
	const std::string text = lowerText(name);
	if (text == "float" || text == "1")
	{
		method = MethodFloat;
		return true;
	}
	if (text == "bottom" || text == "2")
	{
		method = MethodBottom;
		return true;
	}
	if (text == "lure" || text == "3")
	{
		method = MethodLure;
		return true;
	}
	return false;
}

bool parseStrictInt(const std::string &text, sint64 &value)
{
	std::istringstream in(text);
	in >> value;
	if (in.fail())
		return false;
	std::string trailing;
	return !(in >> trailing);
}

// FI-73: SplitMix32-style dart roller (incrementing counter through the MurmurHash3 finalizer).
// Pure, deterministic and well mixed for every seed including 0; unlike the old LCG its bits do
// not correlate into long runs of the same bucket.
uint32 nextDartValue(uint32 &state)
{
	state += 0x9e3779b9u;
	uint32 z = state;
	z ^= z >> 16;
	z *= 0x85ebca6bu;
	z ^= z >> 13;
	z *= 0xc2b2ae35u;
	z ^= z >> 16;
	return z;
}
}

sint32 spotPositionMm(float metres)
{
	return (sint32)(metres * 1000.0f);
}

bool decodeSpotPositionMm(sint32 xMm, sint32 yMm, float &xMetres, float &yMetres)
{
	if (xMm < -MaxSpotPositionMm || xMm > MaxSpotPositionMm || yMm < -MaxSpotPositionMm || yMm > MaxSpotPositionMm)
		return false;
	xMetres = (float)xMm / 1000.0f;
	yMetres = (float)yMm / 1000.0f;
	return true;
}

NLMISC::TGameCycle ticksFromSeconds(double seconds)
{
	if (!(seconds > 0.0))
		return 0;
	const double ticks = seconds * 10.0 + 0.5;
	if (ticks >= (double)std::numeric_limits<NLMISC::TGameCycle>::max())
		return std::numeric_limits<NLMISC::TGameCycle>::max();
	return (NLMISC::TGameCycle)ticks;
}

uint16 drillGaugeX10(float value)
{
	return (uint16)std::min(std::max(value * 10.0f, 0.0f), (float)DrillGaugeX10Max);
}

float drillGaugeFromX10(uint16 value)
{
	return (float)value / 10.0f;
}

bool methodFromRootIndex(uint8 rootIndex, EMethod &method)
{
	switch (rootIndex)
	{
	case 1:
		method = MethodFloat;
		return true;
	case 2:
		method = MethodBottom;
		return true;
	case 3:
		method = MethodLure;
		return true;
	default:
		nlwarning("<FISHING::methodFromRootIndex> invalid BFIA root index %u (want 1..3)", (unsigned)rootIndex);
		return false;
	}
}

bool lookupMethodProfile(const std::string &list, EMethod method, SMethodProfile &profile)
{
	if (list.empty())
		return false;

	std::istringstream entries(list);
	std::string entry;
	while (std::getline(entries, entry, ';'))
	{
		const std::string text = trimmedText(entry);
		if (text.empty())
			continue;

		std::vector<std::string> fields;
		splitFields(text, ':', fields);
		if (fields.size() != 5)
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' is malformed (want method:focusDrain:delay:window:qualityBias)", text.c_str());
			return false;
		}

		EMethod entryMethod = MethodFloat;
		if (!parseMethodName(trimmedText(fields[0]), entryMethod))
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' has unknown method '%s'", text.c_str(), fields[0].c_str());
			return false;
		}
		if (entryMethod != method)
			continue;

		double drain = 0.0, delay = 0.0, window = 0.0, bias = 0.0;
		if (!parseStrictDouble(fields[1], drain) || !parseStrictDouble(fields[2], delay)
		    || !parseStrictDouble(fields[3], window) || !parseStrictDouble(fields[4], bias))
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' has a non-numeric field", text.c_str());
			return false;
		}
		if (drain < 0.1 || drain > 10.0 || delay < 0.1 || delay > 10.0
		    || window < 0.25 || window > 4.0 || bias < -250.0 || bias > 250.0)
		{
			nlwarning("<FISHING::lookupMethodProfile> entry '%s' is out of range", text.c_str());
			return false;
		}

		profile.FocusDrainFactor = (float)drain;
		profile.BiteDelayFactor = (float)delay;
		profile.WindowFactor = (float)window;
		profile.QualityBias = (sint32)std::lround(bias);
		return true;
	}
	return false;
}

NLMISC::TGameCycle scaleByMethodFactor(NLMISC::TGameCycle ticks, float factor)
{
	if (ticks == 0)
		return 0;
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
	// FI-140: the band starts at DrillGreenHalfWidth and grows continuously with tiredness to
	// DrillGreenMaxHalfWidth. It never reaches the bar ends, so the red edge plates (the
	// tiredness display) stay visible until the landed catch display hides the bar.
	const float base = std::min(std::max(config.DrillGreenHalfWidth, 0.0f), DrillGreenMaxHalfWidth);
	if (config.DrillTiredEnough <= 0.0f || tiredness >= config.DrillTiredEnough)
		return DrillGreenMaxHalfWidth;
	const float frac = std::max(tiredness, 0.0f) / config.DrillTiredEnough;
	return base + frac * (DrillGreenMaxHalfWidth - base);
}

void drillGreenBand(const SConfig &config, float tiredness, float &lo, float &hi)
{
	const float half = drillGreenHalfWidth(config, tiredness);
	lo = std::min(std::max(50.0f - half, 0.0f), 100.0f);
	hi = std::min(std::max(50.0f + half, 0.0f), 100.0f);
}

bool isNominalAction(EAction action, EPhase phase)
{
	if (action == ActionStrike && phase == PhaseBite)
		return true;
	if (phase == PhaseDrill)
		return action == ActionReel || action == ActionGive;
	return action == ActionReel && phase == PhaseWaiting;
}

sint32 actionStaminaCost(const SActionParams &params, EAction action, EPhase phase)
{
	if (action == ActionReel && phase == PhaseWaiting)
		return 0; // cancelling a cast is free
	if (!isNominalAction(action, phase))
		return 0;
	return params.StaminaCost;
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
	_StrikeQualityBonus = 0;
	_Tension = 0.0f;
	_Tiredness = 0.0f;
	_Dart = DartNeutral;
	_LastDartDirection = DartNeutral;
	_DartRunLength = 0;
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
	if (config.DrillTimeLimitTicks <= 0)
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
	_LastDartDirection = DartNeutral;
	_DartRunLength = 0;
	_DartEndCycle = 0;
	_DrillTickCycle = 0;
	_SlackCycle = 0;
	_DartRoll = config.FightDartSeed;
	_StrokePending = false;
	_StrokeEndCycle = 0;
	_DrillEndCycle = 0;

	// The session must at least outlive the fixed cast bar: maximum bite delay, strike window
	// and slack (FI-121).
	const NLMISC::TGameCycle needed = castWaitBudgetTicks(_Config);
	_EndCycle = saturatingTickAdd(now, std::max(_Config.MaxDuration, needed));
	return true;
}

NLMISC::TGameCycle CFishingSession::strikeDeadlineCycle() const
{
	return saturatingTickAdd(_WindowEndCycle, _Config.StrikeSlack);
}

NLMISC::TGameCycle CFishingSession::waitClosedCycle() const
{
	// Same tick update() closes a no-bite cast at (FI-121), exposed so the phrase can end the
	// cast FOCUS drain there instead of at the hidden rolled bite cycle.
	return saturatingTickAdd(_StartCycle, waitClosedTicks(_Config));
}

SEvent CFishingSession::finish(EEvent type, EOutcome outcome)
{
	_Phase = PhaseDone;
	_Outcome = outcome;
	return SEvent(type, outcome);
}

bool CFishingSession::updateSlack(NLMISC::TGameCycle now, bool enforceGrace)
{
	if (_Tension > (float)_Config.DrillSlackTension)
	{
		_SlackCycle = 0;
		return false;
	}
	if (_SlackCycle == 0)
	{
		_SlackCycle = now;
		return false;
	}
	return enforceGrace && now >= saturatingTickAdd(_SlackCycle, _Config.DrillSlackGrace);
}

SEvent CFishingSession::update(NLMISC::TGameCycle now)
{
	if (_Phase == PhaseWaiting)
	{
		if (!_BiteWillCome)
		{
			// FI-121: the roll said no fish takes the bait. The cast does not end at the rolled
			// bite delay: the client is watching a fixed-length cast bar (FI-71 keeps the delay
			// hidden) that runs past it, and the no-bite message arriving mid-bar reads as a bug.
			// The session closes when the bar's whole wait budget has run out, whatever the roll was.
			if (now >= saturatingTickAdd(_StartCycle, waitClosedTicks(_Config)))
				return finish(EventOutcome, OutcomeNoBite);
			return SEvent();
		}
		if (now >= _BiteCycle)
		{
			_Phase = PhaseBite;
			// The window opens at the absolute bite cycle, not at the tick that noticed it.
			_WindowEndCycle = saturatingTickAdd(_BiteCycle, _Config.StrikeWindow);
			return SEvent(EventBiteStarted);
		}
	}
	else if (_Phase == PhaseBite)
	{
		// The strike grade decides the window (easy x1.5 is the widest), so the session only
		// spooks once even the easy grade can no longer strike.
		const NLMISC::TGameCycle windowEnd = saturatingTickAdd(_BiteCycle, scaleByMethodFactor(_Config.StrikeWindow, clampedStrikeFactor(MaxStrikeWindowFactor)));
		if (now > saturatingTickAdd(windowEnd, _Config.StrikeSlack))
			return finish(EventOutcome, OutcomeSpooked);
	}
	else if (_Phase == PhaseDrill)
	{
		// FI-90: a stroke whose bar just ended resolves first (it can land or lose the fish),
		// then the FI-90 drill deadline, then the fish drift and tiring for this tick.
		if (_StrokePending && now >= _StrokeEndCycle)
		{
			const SEvent ev = resolveStroke(now);
			if (ev.Type != EventNone)
				return ev;
		}
		if (now >= _DrillEndCycle)
		{
			// FI-90: the fight ran out of time with the fish still hooked. A stroke that has not
			// ended yet is cancelled; nothing applies after the fight is over.
			_StrokePending = false;
			_StrokeEndCycle = 0;
			_StrokeStep = 0;
			return finish(EventOutcome, OutcomeTimeout);
		}
		// FI-73 tension drill: advance drift, tiring, snap and slack checks once per tick.
		const NLMISC::TGameCycle ticks = (now > _DrillTickCycle) ? (now - _DrillTickCycle) : 0;
		if (ticks != 0)
		{
			const SEvent ev = advanceDrill(ticks, now);
			if (ev.Type != EventNone)
				return ev;
		}
		if (!tiredEnough() && updateSlack(now, true))
			return finish(EventOutcome, OutcomeLost);
	}

	if (isActive() && now > _EndCycle)
		return finish(EventOutcome, OutcomeExpired);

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

	if (_Phase == PhaseDrill)
		return onDrillAction(action, params, now);

	if (_Phase == PhaseWaiting)
	{
		if (action == ActionReel)
		{
			// Reel in while waiting cancels the cast; bait stays spent and no stamina is paid.
			return finish(EventOutcome, OutcomeAborted);
		}
		if (action != ActionStrike)
			return SEvent();
		// FI-113/FI-121: striking before the bite ends the cast on the tick it arrives, for both
		// biteWillCome values. A rolled bite can no longer be answered correctly after a strike,
		// and waiting out a bite no fish can answer would leave the player sitting in the cast.
		// The fish was never hooked, so this is an abort, not a spook: no XP, no rod wear, no loot.
		return finish(EventOutcome, OutcomeAborted);
	}

	if (_Phase == PhaseBite)
	{
		if (action != ActionStrike)
		{
			// Wrong stanza in the bite window: it spooks like a bad strike.
			return finish(EventStrikeResult, OutcomeSpooked);
		}

		const NLMISC::TGameCycle window = scaleByMethodFactor(_Config.StrikeWindow, clampedStrikeFactor(params.StrikeWindowFactor));
		const NLMISC::TGameCycle windowEnd = saturatingTickAdd(_BiteCycle, window);
		const bool accepted = (now >= _BiteCycle && now <= saturatingTickAdd(windowEnd, _Config.StrikeSlack));

		if (accepted && params.StaminaAvailable)
		{
			_StrikeQualityBonus = params.StrikeQuality;
			if (_Config.FightPulls <= 0)
			{
				// FI-128: zero-pull species (common/bait) land directly on the accepted strike.
				return finish(EventStrikeResult, OutcomeLanded);
			}
			return enterDrill(now);
		}
		if (accepted)
			return SEvent(); // no stamina: the window stays open, no progress and no spook

		return finish(EventStrikeResult, OutcomeSpooked);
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

	const sint32 progress = (action == ActionReel) ? params.ReelProgress : params.GiveProgress;
	if (progress < 1 || progress > 25)
		return SEvent();

	_StrokePending = true;
	_StrokeAction = action;
	_StrokeStep = (action == ActionReel) ? progress : -progress;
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
		return finish(EventStrikeResult, OutcomeLanded);

	_Tension = std::min(std::max(_Tension + (float)step, 0.0f), 100.0f);
	if (tiredEnough())
		return SEvent(EventDrillStrokeCompleted);

	if (_Tension >= (float)_Config.DrillSnapTension)
		return finish(EventOutcome, OutcomeLost); // Reeling a not-yet-tired fish to the snap edge loses the line at once.

	// A stroke can bring the line to (or out of) the slack limit; the grace timer follows.
	updateSlack(now, false);
	return SEvent(EventDrillStrokeCompleted);
}

/*
 * FI-90: ticks left on the drill deadline for the DRILL snapshot's trailing timeLeftDs.
 * The client rejects values above DrillTimeLeftDsMax, so the field saturates at the wire cap;
 * 0 outside a drill or once expired.
 */
uint16 CFishingSession::drillTimeLeftDs(NLMISC::TGameCycle now) const
{
	if (_Phase != PhaseDrill)
		return 0;
	if (now >= _DrillEndCycle)
		return 0;
	const NLMISC::TGameCycle left = _DrillEndCycle - now;
	return (left > DrillTimeLeftDsMax) ? DrillTimeLeftDsMax : (uint16)left;
}

SEvent CFishingSession::enterDrill(NLMISC::TGameCycle now)
{
	_Phase = PhaseDrill;
	_Outcome = OutcomeNone;

	// The fight must fit into the session: reserve a full answer budget on top of the hard limit.
	const NLMISC::TGameCycle needed = saturatingTickAdd(fightBudgetTicks(_Config), 1);
	_EndCycle = std::max(_EndCycle, saturatingTickAdd(now, needed));

	// FI-73 tension drill: the fight opens mid-bar with a fresh dart; the first impulse follows.
	_Tension = _Config.DrillTensionStart;
	_Tiredness = 0.0f;
	_DrillTickCycle = now;
	_SlackCycle = 0;
	_StrokePending = false;
	_StrokeEndCycle = 0;
	_StrokeStep = 0;
	// FI-90: hard drill deadline; the session timer must not expire the fight earlier.
	_DrillEndCycle = saturatingTickAdd(now, _Config.DrillTimeLimitTicks);
	_EndCycle = std::max(_EndCycle, saturatingTickAdd(_DrillEndCycle, 1));
	rollDart(now);
	return SEvent(EventDrillDartChanged);
}

void CFishingSession::rollDart(NLMISC::TGameCycle now)
{
	// FI-73: deterministic SplitMix32 roller (pure, testable): shore 40%, neutral 20%, sea 40%.
	// The bucket comes from the top bits (multiply-shift), not the correlated low bits of the
	// old LCG, so consecutive buckets do not cluster.
	const uint32 value = nextDartValue(_DartRoll);
	const uint32 bucket = (uint32)(((uint64)value * 10u) >> 32);
	EDartDirection next = DartSea;
	if (bucket < 4u)
		next = DartShore;
	else if (bucket < 6u)
		next = DartNeutral;

	// FI-73: no direction streaks. Once the fish pulled the same side MaxDartRunLength darts in
	// a row, another draw of that side flips to the other side. Neutral holds leave the run
	// memory untouched, so a hold cannot reset a shore or sea run. The flip keeps the 40/20/40
	// long-run split.
	if (next != DartNeutral)
	{
		if (next == _LastDartDirection && _DartRunLength >= MaxDartRunLength)
			next = (next == DartShore) ? DartSea : DartShore;
		if (next == _LastDartDirection)
			++_DartRunLength;
		else
		{
			_LastDartDirection = next;
			_DartRunLength = 1;
		}
	}
	_Dart = next;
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
		return finish(EventOutcome, OutcomeLost);

	return SEvent();
}

void CFishingSession::abort()
{
	if (!isActive())
		return;

	finish(EventOutcome, OutcomeAborted);
}

uint16 capCatchQuality(sint32 quality, uint16 rodQuality)
{
	sint32 capped = std::min(std::max(quality, (sint32)MinCatchQuality), (sint32)MaxCatchQuality);
	if (rodQuality > 0)
		capped = std::min(capped, (sint32)std::min(rodQuality, MaxCatchQuality));
	return (uint16)capped;
}

bool hasItemTag(uint32 itemTags, EItemTag requiredTag)
{
	const uint32 bit = (uint32)requiredTag;
	return bit != 0 && (itemTags & bit) != 0;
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

float fishingSuccessFactor(float modifier)
{
	// The modifier is in percentage points; a negative modifier may drive the raw factor below
	// zero, which clamps to MinFishingSuccessFactor.
	const float factor = 1.0f + modifier / 100.0f;
	if (factor != factor)
		return MinFishingSuccessFactor;
	return std::min(std::max(factor, MinFishingSuccessFactor), MaxFishingSuccessFactor);
}

float successAdjustedBiteChance(float chance, float factor)
{
	if (!std::isfinite(chance))
		return 0.0f;
	const float scaled = chance * factor;
	if (!(scaled > 0.0f))
		return 0.0f;
	return std::min(scaled, 1.0f);
}

uint16 catchQualityForEntry(const SCatchQualityInputs &inputs, sint32 entryLevel)
{
	sint32 natural = entryLevel;
	if (natural == 0)
		natural = inputs.SkillValue;
	natural += inputs.SkillQuality;
	// FI-134: the success modifier scales the natural quality roll before additive bonuses.
	const float factor = inputs.SuccessFactor;
	if (factor != 1.0f)
		natural = (sint32)std::lround((double)natural * (double)factor);
	return applyBandQuality(natural + inputs.ChumBonus, inputs.StrikeBonus + inputs.MethodBias, inputs.BandMin, inputs.BandMax, inputs.RodQuality);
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

bool parseFightProfileEntry(const std::string &entry, SFightProfileEntry &out)
{
	const std::string trimmed = trimmedText(entry);
	if (trimmed.empty())
		return false;

	std::vector<std::string> fields;
	splitFields(trimmed, ':', fields);
	if (fields.size() != 5)
		return false;

	const std::string sheet = trimmedText(fields[0]);
	if (sheet.empty())
		return false;

	sint64 pulls = 0, weightGrams = 0;
	double seconds = 0.0, xp = 0.0;
	if (!parseStrictInt(trimmedText(fields[1]), pulls) || !parseStrictDouble(fields[2], seconds)
	    || !parseStrictDouble(fields[3], xp) || !parseStrictInt(trimmedText(fields[4]), weightGrams))
		return false;
	if (pulls < 0 || pulls > 100 || seconds <= 0.0 || seconds > 100000.0
	    || xp < 0.0 || xp > 1000.0 || weightGrams < 0 || weightGrams > 100000)
		return false;

	out.Sheet = sheet;
	out.Pulls = (sint32)pulls;
	out.Window = ticksFromSeconds(seconds);
	out.XpFactor = (float)xp;
	out.WeightGrams = (uint32)weightGrams;
	return true;
}

NLMISC::TGameCycle castWaitBudgetTicks(const SConfig &config)
{
	NLMISC::TGameCycle ticks = saturatingTickAdd(config.BiteMaxTicks, config.StrikeWindow);
	ticks = saturatingTickAdd(ticks, config.StrikeSlack);
	return saturatingTickAdd(ticks, 1);
}

NLMISC::TGameCycle waitClosedTicks(const SConfig &config)
{
	// FI-121: same budget the phrase arms the fixed cast bar with, so a cast with no bite closes
	// exactly when the bar finishes: the player sees the bar run out, then the no-bite message.
	// The rolled bite delay never enters (owner 2026-12-25: a close on the rolled delay left the
	// bar frozen at 90-95 percent of its length before FISHING_NO_BITE).
	return castWaitBudgetTicks(config);
}

NLMISC::TGameCycle rollBiteDelayTicks(NLMISC::CRandom &rng, NLMISC::TGameCycle minBite, uint16 range)
{
	// FI-105: CRandom::rand(mod) is inclusive 0..mod, so the rolled delay covers minBite..maxBite.
	return minBite + (NLMISC::TGameCycle)rng.rand(range);
}

NLMISC::TGameCycle fightBudgetTicks(const SConfig &config)
{
	// FI-73 tension drill worst case: ticks to tire the fish, two dart turns and the slack grace tail.
	const unsigned long long maxBudget = 2000000000ULL;
	if (!(config.DrillTiredRate > 0.0f))
		return (NLMISC::TGameCycle)maxBudget; // a fish that never tires is bounded by the drill deadline
	const double tiredTicks = (double)std::max(config.DrillTiredEnough, 0.0f) * 10.0 / (double)config.DrillTiredRate;
	const unsigned long long steps = (unsigned long long)(tiredTicks + 2.0 * (double)config.DrillDartTicks + (double)config.DrillSlackGrace + 1.0);
	if (steps == 0 || steps > maxBudget)
		return (NLMISC::TGameCycle)maxBudget;
	return (NLMISC::TGameCycle)steps;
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

bool regionSkill(ESpotRegion region, SKILLS::ESkills &skill)
{
	switch (region)
	{
	case SpotRegionForest: skill = SKILLS::SFIFFAEM; return true;
	case SpotRegionDesert: skill = SKILLS::SFIFDAEM; return true;
	case SpotRegionJungle: skill = SKILLS::SFIFJAEM; return true;
	case SpotRegionLake: skill = SKILLS::SFIFLAEM; return true;
	case SpotRegionRoots: skill = SKILLS::SFIFPAEM; return true;
	}
	return false;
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
	if (!parseStrictDouble(radiusText, radius) || !parseStrictInt(stockText, stock) || !parseStrictInt(respawnText, respawnSeconds))
	{
		error = "malformed spot field (radius, stock and respawn_seconds must be numbers)";
		return false;
	}

	ESpotRegion region = SpotRegionDesert;
	if (!parseSpotRegion(regionText, region))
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
	const double maxMetres = (double)MaxSpotPositionMm / 1000.0;
	if (std::fabs(x) > maxMetres || std::fabs(y) > maxMetres)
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
	if (radius <= 0.0 || radius > 100.0)
	{
		error = "spot radius out of range (0 < radius <= 100 m)";
		return false;
	}
	if (stock > 0xffff)
	{
		error = "spot stock out of range (max 65535)";
		return false;
	}
	if (respawnSeconds > 604800)
	{
		error = "spot respawn_seconds out of range (max 604800 s)";
		return false;
	}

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

}

/* End of fishing.cpp */
