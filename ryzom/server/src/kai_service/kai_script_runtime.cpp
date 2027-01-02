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

#include "kai_script_runtime.h"

#include "ai.h"
#include "ai_instance.h"
#include "ai_instance_inline.h"
#include "ai_bot.h"
#include "ai_bot_npc.h"
#include "ai_grp_fauna.h"
#include "ai_grp_npc.h"
#include "ai_logic_action.h"
#include "ai_player.h"
#include "ai_profile_npc.h"
#include "ai_script_data_manager.h"
#include "continent.h"
#include "continent_inline.h"
#include "group_profile.h"
#include "kai_ambient.h"
#include "kai_data_file.h"
#include "kai_attacker_memory.h"
#include "kai_emote.h"
#include "kai_emote_events.h"
#include "kai_emote_runtime.h"
#include "kai_fauna_scripts.h"
#include "kai_guard_assist.h"
#include "kai_outfit.h"
#include "kai_roads.h"
#include "kai_seat.h"
#include "kai_stat.h"
#include "kai_witness.h"
#include "kai_world_state.h"
#include "mirrors.h"
#include "game_share/tick_event_handler.h"
#include "script_compiler.h"
#include "state_instance.h"
#include "time_interface.h"
#include "game_share/visual_slot_manager.h"
#include "game_share/chat_group.h"
#include "game_share/send_chat.h"

#include "nel/misc/command.h"
#include "nel/misc/mem_stream.h"
#include "nel/misc/path.h"
#include "nel/misc/variable.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <sstream>

using namespace std;
using namespace NLMISC;

extern NLMISC::CRefPtr<CBotPlayer> TempPlayer;
extern NLMISC::CRefPtr<CAIEntityPhysical> TempSpeaker;

// Waypoint table for routine rows. Empty (default): scripts load, but no
// routine destination can be resolved.
CVariable<string> KaiWaypointsFile("kai", "KaiWaypointsFile",
	"Waypoint table for KAI routines (name;x;y[;zone]). Empty: no waypoints.",
	"", 0, true);

// Patrol assignment table (NPC-60b/NPC-187): group;planFile;waypoint1,waypoint2,...
// Empty (default): no patrol wired, behavior as before. Patrols run only on
// work slots whose waypoint belongs to the assigned route.
CVariable<string> KaiPatrolFile("kai", "KaiPatrolFile",
	"KAI: patrol assignment table (group;planFile;route), empty = patrol off (NPC-60b/NPC-187).",
	"", 0, true);

// Gossip wiring (NPC-67b): per-NPC gossip memory from reactions and pair chat.
// AUDIT-144 R4: the pairing scan is quadratic in the chat-slot NPCs of one
// instance, so it runs once per interval, not once per tick. One Ryzom minute is
// three real seconds, so 60 real seconds are twenty Ryzom minutes: a rumor still
// reaches a hub's neighbours inside the slot they share. 0 keeps exchanges off.
CVariable<uint32> KaiGossipExchangeIntervalSeconds("kai", "KaiGossipExchangeIntervalSeconds",
	"KAI: seconds between pair-chat gossip exchanges (0 = off, NPC-67b).",
	60, 0, true);
CVariable<uint32> KaiGossipExchangeRadius("kai", "KaiGossipExchangeRadius",
	"KAI: pair-chat gossip exchange radius in metres (NPC-67b).",
	8, 0, true);
// NPC-241: a pair exchange may speak one short line in a chat channel. The
// line rides the shared KaiSpeech* throttle; chance 0 keeps the exchange
// silent as before. The pool file holds the rumor lines; empty file off.
CVariable<uint32> KaiGossipSpeechChance("kai", "KaiGossipSpeechChance",
	"KAI: chance in percent that a pair-chat gossip exchange speaks one line (NPC-241).",
	40, 0, true);
CVariable<string> KaiGossipSpeechFile("kai", "KaiGossipSpeechFile",
	"KAI: gossip speech pool file, empty = spoken gossip off (NPC-241).",
	"", 0, true);

// Witness wiring (NPC-131): a fight with a known player id writes Attack on
// the fighting group and FightInSight on neighbours.
CVariable<uint32> KaiWitnessRadius("kai", "KaiWitnessRadius",
	"KAI: witness FightInSight radius in metres (0 = default 20, NPC-131).",
	20, 0, true);
CVariable<uint32> KaiWitnessTargetMemorySeconds("kai", "KaiWitnessTargetMemorySeconds",
	"KAI: seconds a player click stays the recent targeter for fight events (0 = only active TempPlayer, NPC-131).",
	10, 0, true);

// NPC-194: a player taunt (CAITauntMsg) is a hostile act by the player. The
// taunted NPC and every bound NPC in sight store a Taunt impression of the
// player (kai_witness.h). Cooldown per NPC and player bounds repeated taunts;
// 0 = every taunt writes.
CVariable<uint32> KaiWitnessTauntCooldownSeconds("kai", "KaiWitnessTauntCooldownSeconds",
	"KAI: seconds between taunt witness writes for one NPC and player (0 = no cooldown, NPC-194).",
	10, 0, true);
// NPC-248: a fight that broke off without a kill (the attacker stepped into the
// water, the chase lost him) used to soften the witness memory in the very tick
// it ended, so the attacker read as neutral at once. The regret waits this many
// seconds instead; 0 restores the instant softening.
CVariable<uint32> KaiWitnessNoKillSofteningSeconds("kai", "KaiWitnessNoKillSofteningSeconds",
	"KAI: seconds a no-kill fight end waits before softening the witness memory (0 = instant, NPC-248).",
	60, 0, true);

// Hostile gesture (NPC-131): a hostile player (witness memory) targeting the
// NPC plays a HOSTILE catalog animation, with a per-NPC/player cooldown.
CVariable<uint32> KaiHostileEmoteCooldownSeconds("kai", "KaiHostileEmoteCooldownSeconds",
	"KAI: seconds between hostile gestures of one NPC for one player (0 = no cooldown, NPC-131).",
	30, 0, true);

// NPC-236: bind KAI scripts to fauna groups (CGrpFauna). A fauna binding runs
// the handler/timer/event machinery the fauna driver already drives; the
// script must stay inside the fauna verb subset (no routine, no behaviour/go,
// only group-generic natives), enforced by validateFaunaGroup at load.
CVariable<bool> KaiFaunaScripts("kai", "KaiFaunaScripts",
	"KAI: allow binding KAI scripts to fauna groups with the fauna verb subset (NPC-236).",
	false, 0, true);

// Item sheet held while a KAI NPC sits at a routine eat slot; weapons and hat
// are hidden for the meal. Empty: meal outfit off.
CVariable<string> KaiMealLadleSheet("kai", "KaiMealLadleSheet",
	"KAI: item sheet held while eating a routine meal (empty = off).",
	"louche.sitem", 0, true);

// Slot jitter in minutes applied to KAI routine controllers.
CVariable<uint32> KaiRoutineJitterMinutes("kai", "KaiRoutineJitterMinutes",
	"Routine slot jitter in minutes (0 = off).",
	15, 0, true);

// Anti-repeat percentage for KAI routine variant picks.
CVariable<uint32> KaiRoutineAntiRepeatPercent("kai", "KaiRoutineAntiRepeatPercent",
	"Routine anti-repeat percentage, 0..100 (0 = off).",
	0, 0, true);

// Sleep slot posture: `rest` (default, MBEHAV::REST, the AFK sleep pose;
// NPC-128) or `sit` (MBEHAV::SIT).
CVariable<string> KaiSleepPose("kai", "KaiSleepPose",
	"KAI: sleep slot posture, 'rest' (default) or 'sit' (NPC-128).",
	"rest", 0, true);

// Seconds before the same NPC speaks to the same player again after a click
// interaction (player_target_npc / player_follow_npc). 0 = off. NPC-137,
// restored by NPC-238: the quiet 300 s default; small values are test config.
CVariable<uint32> KaiInteractionSpeechCooldownSeconds("kai", "KaiInteractionSpeechCooldownSeconds",
	"KAI: seconds between click speech lines of one NPC for one player (0 = off).",
	300, 0, true);

// Percent chance a click interaction speaks at all (NPC-137, restored by
// NPC-238). 100 = always, 0 = never; the roll is skipped at 100.
CVariable<uint32> KaiInteractionSpeechChance("kai", "KaiInteractionSpeechChance",
	"KAI: percent chance a click interaction speaks, 0..100 (100 = always).",
	40, 0, true);

// Viewer attraction points (NPC-77): a fight at an NPC group starts one, and
// the kaiAttract command can start one too.
CVariable<uint32> KaiAttractionRadius("kai", "KaiAttractionRadius",
	"KAI: viewer attraction radius in metres (0 = default 25).",
	25, 0, true);
CVariable<uint32> KaiAttractionCapacity("kai", "KaiAttractionCapacity",
	"KAI: viewer attraction capacity, capped at 16 (0 = default 6).",
	6, 0, true);
CVariable<uint32> KaiAttractionDurationSeconds("kai", "KaiAttractionDurationSeconds",
	"KAI: viewer attraction event lifetime in seconds (0 = default 60).",
	60, 0, true);
CVariable<uint32> KaiAttractionWatchSeconds("kai", "KaiAttractionWatchSeconds",
	"KAI: how long one viewer stays in seconds (0 = default 30).",
	30, 0, true);
CVariable<uint32> KaiAttractionCooldownSeconds("kai", "KaiAttractionCooldownSeconds",
	"KAI: per-NPC cooldown after watching in seconds.",
	60, 0, true);
CVariable<uint32> KaiAttractionStandRadius("kai", "KaiAttractionStandRadius",
	"KAI: radius of the ring of viewing spots in metres (0 = default 3).",
	3, 0, true);

// Event emotions (NPC-133): attraction watchers react with catalog animations
// and fight groups play victory/grief animations at group_attack_end.
CVariable<uint32> KaiAttractionEmoteIntervalSeconds("kai", "KaiAttractionEmoteIntervalSeconds",
	"KAI: seconds between viewer reactions while watching (default 15; 0 = arrival only, NPC-133).",
	15, 0, true);

// Budget wiring (NPC-58b): route the ambient chatter update and the
// attraction candidate scan / claim search through the global KAI budget
// queue (kai_budget.h), drained per tick with KaiBudgetMicroseconds.
// 0 (default): all calls stay direct, behavior as before the wiring.
CVariable<uint32> KaiBudgetWiring("kai", "KaiBudgetWiring",
	"KAI: route chatter and attraction work through the budget queue (0 = off).",
	0, 0, true);

// Event chain wiring (NPC-63b): one or more chain files (one chain per file,
// separated by ';' or ','), empty = off. KaiEventChainGroup names the target
// group (name or alias); empty fires the chain user event on every bound group
// of the instance.
CVariable<string> KaiEventChainFile("kai", "KaiEventChainFile",
	"KAI: event chain file list (one chain per file), empty = off (NPC-63b).",
	"", 0, true);
CVariable<string> KaiEventChainGroup("kai", "KaiEventChainGroup",
	"KAI: target group name or alias for event chain user events (empty = all bound groups).",
	"", 0, true);
// AUDIT-144 OPT-B / R2: detecting an external chain variable write (script
// dataSetVar, kaiSetVar, the persistent-var restore) needs one persistent-var
// read per VAR trigger rule per instance. 0 (default) keeps the poll on every
// tick; a nonzero value polls on that interval instead, which delays such a
// write by at most that many seconds. Chain timers stay per tick either way.
CVariable<uint32> KaiChainVarPollIntervalSeconds("kai", "KaiChainVarPollIntervalSeconds",
	"KAI: seconds between event chain variable polls (0 = poll every tick, NPC-63b).",
	0, 0, true);

// Scene wiring (NPC-68b): scene definition file, empty = off.
CVariable<string> KaiSceneFile("kai", "KaiSceneFile",
	"KAI: NPC-to-NPC scene definition file (empty = scenes off, NPC-68b).",
	"", 0, true);

// Scene emotes (NPC-130): play the catalog animation of a scene beat's
// `emote;<name>` directive after its say line.

// Danger wiring (NPC-86b): civilians flee to a refuge while a fight is nearby.
CVariable<uint32> KaiDangerRadius("kai", "KaiDangerRadius",
	"KAI: radius in metres for the civilian danger response (0 = default 25, NPC-86b).",
	25, 0, true);
CVariable<string> KaiDangerRefugeFile("kai", "KaiDangerRefugeFile",
	"KAI: refuge table file from;refuge;zone for the civilian danger response (empty = cower in place, NPC-86b).",
	"", 0, true);
// Bounded flee (NPC-145 S1): a refugee only walks this far toward its refuge
// instead of crossing the continent.
CVariable<uint32> KaiDangerFleeMaxMetres("kai", "KaiDangerFleeMaxMetres",
	"KAI: metres a fleeing civilian walks toward its refuge (0 = walk all the way to the refuge waypoint, NPC-145 S1).",
	60, 0, true);

// Danger emotions (NPC-132): cowering civilians play FEAR catalog animations,
// released civilians play RELIEF once.
CVariable<uint32> KaiDangerEmoteIntervalSeconds("kai", "KaiDangerEmoteIntervalSeconds",
	"KAI: seconds between cower fear animations (default 15; 0 = one emotion per danger episode, NPC-132).",
	15, 0, true);

// Danger re-evaluation (NPC-247): a fleeing or cowering NPC whose threat gets
// close again picks a further refuge (bounded hops/cooldown).
CVariable<uint32> KaiDangerReevaluateMetres("kai", "KaiDangerReevaluateMetres",
	"KAI: metres between a threat and a fleeing/cowering NPC at which it flees further (0 = use KaiDangerRadius, NPC-247).",
	15, 0, true);
CVariable<uint32> KaiDangerMaxHops("kai", "KaiDangerMaxHops",
	"KAI: maximum further refuge hops per danger episode (0 = no further hops, NPC-247).",
	2, 0, true);
CVariable<uint32> KaiDangerHopCooldownSeconds("kai", "KaiDangerHopCooldownSeconds",
	"KAI: seconds before the same NPC may hop to another refuge again (NPC-247).",
	10, 0, true);
CVariable<string> KaiDangerHopRefuges("kai", "KaiDangerHopRefuges",
	"KAI: comma-separated extra refuge waypoint names for further flee hops (table refuges are always candidates, NPC-247).",
	"", 0, true);

// Ongoing fight awareness (NPC-246): a fight only fired its start events
// once, so an NPC that walks into it later never saw the event. The periodic
// scan lets calm civilians flee through the danger response and free guards
// respond through guard assist; free observers store witness memory once per
// episode.
CVariable<uint32> KaiFightAwarenessScanSeconds("kai", "KaiFightAwarenessScanSeconds",
	"KAI: seconds between scans for NPCs entering an ongoing fight (0 = every tick, NPC-246).",
	1, 0, true);

// Free-time jogging (NPC-250): free-time wander/look rows move between walk
// and run speed for one day, rolled deterministically per alias/day/row.
CVariable<uint32> KaiJogChancePercent("kai", "KaiJogChancePercent",
	"KAI: default percent chance (0..100) that a free-time wander/look row jogs when the row has no jog option (NPC-250).",
	15, 0, true);
CVariable<uint32> KaiJogSpeedPercent("kai", "KaiJogSpeedPercent",
	"KAI: jogging speed between walk (0) and run (100) in percent (NPC-250).",
	50, 0, true);

// Guard assist (NPC-185): nearest free guard runs to a nearby fight and returns
// to its routine after group_attack_end.
CVariable<uint32> KaiGuardAssistRadius("kai", "KaiGuardAssistRadius",
	"KAI: guard assist search radius in metres around a fight (0 = default 30, NPC-185).",
	30, 0, true);
// Multi-guard assist (NPC-193): an attacked guard recruits its nearest colleagues
// up to a cap, keeps a minimum on post and arms every responder on the attacker
// so the engine fight profile takes it to the fight and back to its own post.
CVariable<uint32> KaiGuardAssistMaxResponders("kai", "KaiGuardAssistMaxResponders",
	"KAI: max guards one fight recruits from the assist radius (0 = default 2, NPC-193).",
	2, 0, true);
CVariable<uint32> KaiGuardAssistMinOnPost("kai", "KaiGuardAssistMinOnPost",
	"KAI: guards that must stay on post after an assist dispatch (NPC-193).",
	1, 0, true);
CVariable<float> KaiGuardAssistAggro("kai", "KaiGuardAssistAggro",
	"KAI: attacker aggro an assisting guard is armed with, in [0;1] (0 = default 1, NPC-193).",
	1.0f, 0, true);
CVariable<uint32> KaiGuardAssistRefreshSeconds("kai", "KaiGuardAssistRefreshSeconds",
	"KAI: seconds between attacker aggro refreshes of an assisting guard (0 = default 5, NPC-193).",
	5, 0, true);

// Guard wake (NPC-226): an alarm fetches a bounded number of sleeping guards
// from their quarters. Only numeric tuning; no separate enable switch.
CVariable<uint32> KaiGuardWakeMaxGuards("kai", "KaiGuardWakeMaxGuards",
	"KAI: sleeping guards one alarm may fetch from their quarters (0 = default 2, NPC-226).",
	KAI_GUARD_WAKE::KAI_GUARD_WAKE_DEFAULT_MAX_GUARDS, 0, true);
CVariable<uint32> KaiGuardWakeRadius("kai", "KaiGuardWakeRadius",
	"KAI: search radius in metres around an alarm for sleeping guard quarters (0 = default 80, NPC-226).",
	(uint32)KAI_GUARD_WAKE::KAI_GUARD_WAKE_DEFAULT_RADIUS, 0, true);
CVariable<uint32> KaiGuardWakeCooldownSeconds("kai", "KaiGuardWakeCooldownSeconds",
	"KAI: seconds the same alarm source stays on cooldown after waking the quarters (0 = default 60, NPC-226).",
	60, 0, true);
CVariable<uint32> KaiGuardWakeEpisodeSeconds("kai", "KaiGuardWakeEpisodeSeconds",
	"KAI: maximum seconds a guard wake episode keeps its guards away from the quarters (0 = default 180, NPC-226).",
	180, 0, true);
CVariable<uint32> KaiGuardWakeHoldSeconds("kai", "KaiGuardWakeHoldSeconds",
	"KAI: seconds woken guards hold a death report spot before returning (0 = default 60, NPC-226).",
	60, 0, true);

// Speech throttle (NPC-196): one combat episode fires its say handlers again on
// every re-firing event, so the same alarm line landed on the chat channel once
// per firing and once per spawned bot. The gate turns one episode into one clear
// call plus spaced follow-ups; click dialogue keeps the NPC-137 interaction
// gate.
CVariable<uint32> KaiSpeechEpisodeSeconds("kai", "KaiSpeechEpisodeSeconds",
	"KAI: seconds one speech episode stays open (0 = default 90, NPC-196).",
	90, 0, true);
CVariable<uint32> KaiSpeechFollowupSeconds("kai", "KaiSpeechFollowupSeconds",
	"KAI: seconds between two follow-up lines of one episode (0 = no gap, NPC-196).",
	20, 0, true);
CVariable<uint32> KaiSpeechEpisodeMaxLines("kai", "KaiSpeechEpisodeMaxLines",
	"KAI: lines one speech episode may speak (0 = unlimited, default 3, NPC-196).",
	3, 0, true);
CVariable<uint32> KaiSpeechDuplicateSeconds("kai", "KaiSpeechDuplicateSeconds",
	"KAI: seconds in which the same line never plays twice (0 = off, default 120, NPC-196).",
	120, 0, true);
CVariable<uint32> KaiSpeechAlarmRetrySeconds("kai", "KaiSpeechAlarmRetrySeconds",
	"KAI: seconds before the same alarm line calls again for the same attacker (0 = default 45, NPC-212).",
	45, 0, true);
CVariable<uint32> KaiSpeechFearSeconds("kai", "KaiSpeechFearSeconds",
	"KAI: seconds between two danger/fear lines of a group (0 = default 45, NPC-212).",
	45, 0, true);
CVariable<uint32> KaiSpeechGroupSpeakers("kai", "KaiSpeechGroupSpeakers",
	"KAI: group bots that speak one say line at once (0 = default 1, NPC-196; the native spoke every spawned bot before).",
	1, 0, true);

// Death notice and mourning (NPC-189): nearby free NPCs gather around a
// freshly dead body; one civilian reports it and one guard responds.
CVariable<uint32> KaiDeathNoticePollIntervalSeconds("kai", "KaiDeathNoticePollIntervalSeconds",
	"KAI: seconds between death scans (0 = every tick, default 1, NPC-189).",
	1, 0, true);
CVariable<uint32> KaiDeathNoticeRadius("kai", "KaiDeathNoticeRadius",
	"KAI: mourner search radius in metres around a corpse (0 = default 25, NPC-189).",
	25, 0, true);
CVariable<uint32> KaiDeathNoticeGuardRadius("kai", "KaiDeathNoticeGuardRadius",
	"KAI: guard responder search radius in metres around a corpse (0 = default 40, NPC-189).",
	40, 0, true);
CVariable<uint32> KaiDeathNoticeStandRadius("kai", "KaiDeathNoticeStandRadius",
	"KAI: radius in metres of the mourning ring around the corpse (0 = default 3, NPC-189).",
	3, 0, true);
CVariable<uint32> KaiDeathNoticeMaxMourners("kai", "KaiDeathNoticeMaxMourners",
	"KAI: max mourners per corpse, capped at 6 (0 = default 4, NPC-189).",
	4, 0, true);
CVariable<uint32> KaiDeathNoticeMinDutyGuards("kai", "KaiDeathNoticeMinDutyGuards",
	"KAI: on-duty guards that must remain after one responds to a death (NPC-189).",
	2, 0, true);
CVariable<uint32> KaiDeathNoticeDurationSeconds("kai", "KaiDeathNoticeDurationSeconds",
	"KAI: seconds the mourning and guard response last (0 = default 60, NPC-189).",
	60, 0, true);
CVariable<uint32> KaiDeathNoticeCooldownSeconds("kai", "KaiDeathNoticeCooldownSeconds",
	"KAI: seconds before the same dead NPC can trigger a new reaction (NPC-189).",
	300, 0, true);
CVariable<uint32> KaiDeathNoticeEmoteIntervalSeconds("kai", "KaiDeathNoticeEmoteIntervalSeconds",
	"KAI: seconds between mourning/guard response beats (0 = one beat per participant, NPC-189).",
	15, 0, true);

// Hold position at routine slots (NPC-136): non-wander routine activities keep
// the NPC on its waypoint spot instead of pacing the local wander zone.
CVariable<uint32> KaiHoldPositionWaitSeconds("kai", "KaiHoldPositionWaitSeconds",
	"KAI: seconds an NPC stays at its routine position before it takes a new step (NPC-136; 0 = hold until the next routine slot).",
	300, 0, true);

namespace KAI_RUNTIME
{

// Scene callback has no context pointer in the pure scene module (NPC-68);
// the runtime sets these around startScene/update on the service thread.
static CKaiScriptRuntime *GSceneRuntimeContext = NULL;
static uint32 GSceneInstanceContext = 0;
static uint64 GSceneTickContext = 0;

// Relations name lookup has no context pointer in the pure relations module
// (NPC-102b); the runtime sets this around the helper calls on the service
// thread so relationGroupName can resolve the alias in the right instance.
static uint32 GRelationsInstanceContext = 0;

static string trimField(const string &text)
{
	const size_t begin = text.find_first_not_of(" \t\r\n");
	if (begin == string::npos)
		return "";
	const size_t end = text.find_last_not_of(" \t\r\n");
	return text.substr(begin, end - begin + 1);
}

// Gossip wiring (NPC-67b).
static const char *const KAI_GOSSIP_VAR_SET = "kai_gossip";
static const sint32 KAI_GOSSIP_TARGET_DELTA = 10; // a greeting interaction
static const sint32 KAI_GOSSIP_FOLLOW_DELTA = -10; // following an NPC is unwelcome
static const size_t KAI_GOSSIP_MAX_HEX_LENGTH = 2u * 64u * 1024u;

static string gossipKey(uint32 instanceNumber, uint32 alias)
{
	return string(KAI_GOSSIP_VAR_SET) + ":" + toString(instanceNumber) + ":" + toString(alias);
}

static KAI_GOSSIP::CKaiGossip gossipForRole(KAI_ROLES::EKaiRole role)
{
	const sint32 decay = (role == KAI_ROLES::KAI_ROLE_GUARD)
		? KAI_GOSSIP::KAI_GOSSIP_GUARD_DECAY
		: KAI_GOSSIP::KAI_GOSSIP_DECAY;
	return KAI_GOSSIP::CKaiGossip(KAI_SCHEDULE::KAI_DAY_IN_TICKS,
		KAI_GOSSIP::KAI_GOSSIP_DEFAULT_MAX_ENTRIES, decay);
}

static string encodeGossip(const KAI_GOSSIP::CKaiGossip &gossip)
{
	CMemStream stream;
	gossip.serialize(stream);
	static const char hex[] = "0123456789abcdef";
	const uint32 length = stream.length();
	const uint8 *data = stream.buffer();
	string out;
	if (data == NULL)
		return out;
	out.resize((size_t)length * 2);
	for (uint32 i = 0; i < length; ++i)
	{
		out[(size_t)i * 2] = hex[(data[i] >> 4) & 15];
		out[(size_t)i * 2 + 1] = hex[data[i] & 15];
	}
	return out;
}

static int hexNibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static bool decodeGossip(KAI_GOSSIP::CKaiGossip &gossip, const string &hex)
{
	if (hex.empty() || (hex.size() & 1) != 0 || hex.size() > KAI_GOSSIP_MAX_HEX_LENGTH)
		return false;
	vector<uint8> bytes;
	bytes.resize(hex.size() / 2);
	for (size_t i = 0; i < bytes.size(); ++i)
	{
		const int high = hexNibble(hex[i * 2]);
		const int low = hexNibble(hex[i * 2 + 1]);
		if (high < 0 || low < 0)
			return false;
		bytes[i] = (uint8)((high << 4) | low);
	}
	try
	{
		CMemStream stream(true);
		stream.fill(&bytes[0], (uint32)bytes.size());
		return gossip.unserialize(stream);
	}
	catch (const NLMISC::Exception &)
	{
		return false;
	}
}

// The gossip score picks the NPC-61 greet band; the witness module defines
// the hostile and friendly impression thresholds used by the other layers.
static sint32 gossipGreetFame(sint32 fame, sint32 score)
{
	const sint32 combined = KAI_WITNESS::combineFame(fame, score);
	if (KAI_WITNESS::hostile(score))
		return std::min(combined, (sint32)(KAI_REACTION::KAI_FAME_HOSTILE - 1));
	if (KAI_WITNESS::friendly(score))
		return std::max(combined, (sint32)KAI_REACTION::KAI_FAME_FRIENDLY);
	return combined;
}

static const char *gossipToneName(sint32 score)
{
	if (KAI_WITNESS::hostile(score))
		return "hostile";
	if (KAI_WITNESS::friendly(score))
		return "friendly";
	return "neutral";
}

static uint32 countLivingBots(CGroup *group)
{
	if (group == NULL)
		return 0;
	uint32 alive = 0;
	for (CCont<CBot>::iterator it = group->bots().begin(), itEnd = group->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (!KAI_RUNTIME::isLivingBot(spawnBot))
			continue;
		++alive;
	}
	return alive;
}

// NPC-226: centroid of the saved sleep respawn positions of a despawned guard
// group (the apartment portal it went to sleep at). False when no bot kept
// a valid sleep position.
static bool groupSleepRespawnPosition(CGroupNpc *npc, double &x, double &y)
{
	if (npc == NULL)
		return false;
	double sumX = 0.0;
	double sumY = 0.0;
	uint32 count = 0;
	for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
	{
		CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
		if (botNpc == NULL)
			continue;
		double bx = 0.0;
		double by = 0.0;
		if (!botNpc->getSleepRespawnPos(bx, by))
			continue;
		sumX += bx;
		sumY += by;
		++count;
	}
	if (count == 0)
		return false;
	x = sumX / (double)count;
	y = sumY / (double)count;
	return true;
}

static bool groupInFight(CGroup *group)
{
	if (group == NULL)
		return false;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(group);
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	if (spawn != NULL && spawn->activityProfile().getAIProfileType() == AITYPES::FIGHT_NORMAL)
		return true;
	for (CCont<CBot>::iterator it = group->bots().begin(), itEnd = group->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (!KAI_RUNTIME::isLivingBot(spawnBot))
			continue;
		if (!spawnBot->getTarget().isNULL())
			return true;
	}
	return false;
}

// NPC-196/NPC-212: the episode kind the speech throttle groups one handler run
// into. A fight re-fires its events on every new hit, so the kind of the event
// and the state of the group is what turns those firings into one episode. All
// conflict kinds share one episode; the attack and fight-start events are the
// alarm/call_for_help lines, which additionally carry the attacker key.
static KAI_SPEECH::EEpisodeKind speechEpisodeKind(const string &eventName, CGroup *group,
	KAI_DANGER::CKaiDangerResponses *danger, uint32 groupAlias)
{
	if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
		return KAI_SPEECH::KAI_SPEECH_EPISODE_ALARM;
	if (eventName == "group_attack_end")
		return KAI_SPEECH::KAI_SPEECH_EPISODE_FIGHT_END;
	if (groupInFight(group))
		return KAI_SPEECH::KAI_SPEECH_EPISODE_FIGHT;
	if (danger != NULL && danger->inDanger(groupAlias))
		return KAI_SPEECH::KAI_SPEECH_EPISODE_DANGER;
	return KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL;
}

static string resolveFile(const string &path)
{
	try
	{
		const string resolved = CPath::lookup(path, false);
		if (!resolved.empty())
			return resolved;
	}
	catch (...)
	{
	}
	return path;
}

static bool readTextFile(const string &path, string &out, string &error)
{
	// AUDIT-146: the shared bounded reader. The resolved path is read whole,
	// never more than KAI_DATA_FILE_MAX_BYTES, and a failure never leaves a
	// partial file in out for a parser to work on.
	const string resolved = resolveFile(path);
	return KAI_DATAFILE::readDataFile(resolved, "data file", out, error);
}

static bool resolveMealLadleSheet(NLMISC::CSheetId &sheet)
{
	static string cachedName;
	static NLMISC::CSheetId cachedSheet = NLMISC::CSheetId::Unknown;
	const string configured = trimField(KaiMealLadleSheet.get());
	if (configured.empty())
		return false;
	if (configured != cachedName)
	{
		cachedName = configured;
		cachedSheet = NLMISC::CSheetId(configured);
		if (cachedSheet == NLMISC::CSheetId::Unknown)
		{
			nlwarning("KAI routine: KaiMealLadleSheet '%s' is not a known item sheet; meal outfit disabled", configured.c_str());
			return false;
		}
		CVisualSlotManager *slotManager = CVisualSlotManager::getInstance();
		const uint32 visualIndex = slotManager != NULL ? slotManager->rightItem2Index(cachedSheet) : 0;
		if (visualIndex == 0)
		{
			nlwarning("KAI routine: KaiMealLadleSheet '%s' has no right-hand visual slot; meal outfit disabled", configured.c_str());
			cachedSheet = NLMISC::CSheetId::Unknown;
			return false;
		}
		nlinfo("KAI routine: meal outfit prop '%s' right-hand visual index %u", configured.c_str(), visualIndex);
	}
	sheet = cachedSheet;
	return sheet != NLMISC::CSheetId::Unknown;
}

static void applyMealOutfit(CGroup *group, bool active)
{
	if (!group)
		return;
	NLMISC::CSheetId propSheet = NLMISC::CSheetId::Unknown;
	if (active && !resolveMealLadleSheet(propSheet))
		active = false;
	for (uint32 i = 0; i < group->bots().size(); ++i)
	{
		CBotNpc *const npc = dynamic_cast<CBotNpc*>(group->bots()[i]);
		if (npc != NULL)
			npc->setMealOutfit(active, propSheet);
	}
}

static void applyGuardGroupOutfit(CGroupNpc *group, const string &offDutySheet,
	KAI_OUTFIT::EKaiOutfit outfit)
{
	if (group == NULL || !group->isSpawned())
		return;
	NLMISC::CSheetId leisureSheet = NLMISC::CSheetId::Unknown;
	if (outfit == KAI_OUTFIT::KAI_OUTFIT_LEISURE && !KAI_OUTFIT::resolveOffDutySheet(offDutySheet, leisureSheet))
		return;
	for (CCont<CBot>::iterator it = group->bots().begin(), itEnd = group->bots().end(); it != itEnd; ++it)
	{
		CBotNpc *const botNpc = dynamic_cast<CBotNpc*>(*it);
		if (botNpc == NULL || !botNpc->isSpawned())
			continue;
		// A sleep-despawned bot has no mirror row; its look is set by the
		// respawn spawn (armor) and the next slot applies the outfit again.
		// A dead or dying bot keeps the look it died in (NPC-182 rule).
		CSpawnBot *const spawnBot = botNpc->getSpawnObj();
		if (spawnBot == NULL || !spawnBot->dataSetRow().isValid() || !KAI_RUNTIME::isLivingBot(spawnBot))
			continue;
		// NPC-255: the weapon is carried by the VPA hand slots, not by the
		// look sheet, so the swap must clear it for leisure and restore it
		// for armor. Combat stats and the sheet's item_right stay untouched.
		botNpc->setWeaponsSuppressed(KAI_OUTFIT::weaponsSuppressedForOutfit(outfit));
		// The armor look is the bot's spawn look: the primitive client sheet,
		// the botsheet default when the primitive sets none (CBot::finalizeSpawn).
		NLMISC::CSheetId target = leisureSheet;
		if (outfit == KAI_OUTFIT::KAI_OUTFIT_ARMOR)
		{
			target = botNpc->getClientSheet();
			if (target == NLMISC::CSheetId::Unknown || target.asInt() == 0)
				target = botNpc->getSheet()->SheetId();
		}
		if (target == NLMISC::CSheetId::Unknown || target.asInt() == 0)
			continue;
		// In-place client look update through the mirror sheet property; the
		// server combat sheet lives in its own property and never changes.
		if (CMirrors::sheet(spawnBot->dataSetRow()) == target)
			continue;
		CMirrors::initSheet(spawnBot->dataSetRow(), target);
	}
}

// NPC-213: citizens with a `swim <look sheet>` property strip their town
// clothes for the swim look while a free-time slot holds them on water; the
// spawn look (town clothes) is restored on any other arrival and on every
// interruption. Visual only, like the guard outfit swap.
static void applySwimOutfit(CGroupNpc *group, bool active, const NLMISC::CSheetId &swimSheet)
{
	if (group == NULL || !group->isSpawned())
		return;
	for (CCont<CBot>::iterator it = group->bots().begin(), itEnd = group->bots().end(); it != itEnd; ++it)
	{
		CBotNpc *const botNpc = dynamic_cast<CBotNpc*>(*it);
		if (botNpc == NULL || !botNpc->isSpawned())
			continue;
		// Sleep-despawned and dead bots have no mirror row to rewrite.
		CSpawnBot *const spawnBot = botNpc->getSpawnObj();
		if (spawnBot == NULL || !spawnBot->dataSetRow().isValid() || !KAI_RUNTIME::isLivingBot(spawnBot))
			continue;
		NLMISC::CSheetId target = swimSheet;
		if (!active)
		{
			// Restore: the bot's spawn look, the primitive client sheet or
			// the botsheet default (CBot::finalizeSpawn).
			target = botNpc->getClientSheet();
			if (target == NLMISC::CSheetId::Unknown || target.asInt() == 0)
				target = botNpc->getSheet()->SheetId();
		}
		if (target == NLMISC::CSheetId::Unknown || target.asInt() == 0)
			continue;
		if (CMirrors::sheet(spawnBot->dataSetRow()) == target)
			continue;
		CMirrors::initSheet(spawnBot->dataSetRow(), target);
	}
}

static void applyRoutinePosture(CGroup *group, KAI_RUNTIME::EKaiRoutinePosture posture)
{
	if (!group)
		return;
	if (posture == KAI_RUNTIME::KAI_POSTURE_SIT)
	{
		CAILogicActionSitDownHelper::sitDown(group);
		return;
	}
	if (posture != KAI_RUNTIME::KAI_POSTURE_REST)
		return;
	for (CCont<CBot>::iterator it = group->bots().begin(), itEnd = group->bots().end(); it != itEnd; ++it)
	{
		CSpawnBot *const sb = it->getSpawnObj();
		if (!sb || sb->getMode() == MBEHAV::REST)
			continue;
		sb->setMode(MBEHAV::REST);
	}
}

static uint32 clampAttractionCapacity(uint32 capacity)
{
	if (capacity == 0)
		capacity = (uint32)KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_CAPACITY;
	if (capacity > (uint32)KAI_ATTRACTION::KAI_ATTRACTION_MAX_CAPACITY)
		capacity = (uint32)KAI_ATTRACTION::KAI_ATTRACTION_MAX_CAPACITY;
	return capacity;
}

static KAI_ATTRACTION::SKaiAttractionParams makeAttractionParams(uint32 radius, uint32 standRadius,
	uint32 capacity, uint32 durationSeconds, uint32 watchSeconds, uint32 cooldownSeconds)
{
	KAI_ATTRACTION::SKaiAttractionParams params;
	params.Radius = radius > 0 ? (double)radius : KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_RADIUS;
	params.StandRadius = standRadius > 0 ? (double)standRadius : KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_STAND_RADIUS;
	params.Capacity = clampAttractionCapacity(capacity);
	if (durationSeconds == 0)
		durationSeconds = (uint32)(KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_DURATION_TICKS / KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND);
	if (watchSeconds == 0)
		watchSeconds = (uint32)(KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_WATCH_TICKS / KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND);
	params.DurationTicks = (uint64)durationSeconds * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND;
	params.WatchTicks = (uint64)watchSeconds * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND;
	params.CooldownTicks = (uint64)cooldownSeconds * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND;
	params.AssignIntervalTicks = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS;
	return params;
}

CKaiScriptRuntime::CKaiScriptRuntime()
: _StableBindingCount(0)
, _InteractionSpeechActive(false)
, _InteractionSpeechAllowed(false)
, _SpeechEpisodeKind(KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL)
, _SpeechAttackerKey(0)
, _WaypointsLoaded(false)
, _BudgetReady(false)
, _BudgetFirstTask(false)
, _PatrolAssignmentsLoaded(false)
, _WorldStateLogged(false)
, _ChainsLoaded(false)
, _ScenesLoaded(false)
, _RelationsLoaded(false)
, _GatheringsLogged(false)
, _DangerLoaded(false)
, _DangerLogged(false)
{
	_Gatherings.setResolver(&CKaiScriptRuntime::gatheringWaypointCoords);
	_Gatherings.setNameResolver(&CKaiScriptRuntime::gatheringWaypointNameCoords);
	// AUDIT-149: a watched file must compile with the same world flag source
	// the script was loaded with, or every `if=` / `unless=` routine row
	// (NPC-62) would be a load error in a reload.
	_HotReload.setWorldFlagSource(&CKaiWorldState::instance());
}

CKaiScriptRuntime &CKaiScriptRuntime::instance()
{
	static CKaiScriptRuntime runtime;
	return runtime;
}

uint64 CKaiScriptRuntime::currentRyzomTick()
{
	const CRyzomTime &rt = CTimeInterface::getRyzomTime();
	uint32 dayTick = (uint32)(rt.getRyzomTime() * (float)(KAI_SCHEDULE::KAI_TICKS_PER_MINUTE * 60) + 0.5f);
	if (dayTick >= KAI_SCHEDULE::KAI_DAY_IN_TICKS)
		dayTick = 0;
	return (uint64)rt.getRyzomDay() * KAI_SCHEDULE::KAI_DAY_IN_TICKS + dayTick;
}

namespace
{
	CAIInstance *firstWaypointInstance()
	{
		CCont<CAIInstance> &instances = CAIS::instance().aiinstances();
		for (CCont<CAIInstance>::iterator it = instances.begin(); it != instances.end(); ++it)
		{
			if (*it)
				return *it;
		}
		return NULL;
	}

	class CKaiInstanceWaypointZoneResolver : public IKaiWaypointZoneResolver
	{
	public:
		CKaiInstanceWaypointZoneResolver(CAIInstance *instance) : _Instance(instance) {}

		virtual TStringId zoneIdForName(const string &zoneName) const
		{
			if (_Instance == NULL)
				return NULL;
			const TStringId zoneId = CStringMapper::map(zoneName);
			CAIInstance::TZoneList::const_iterator it = _Instance->zoneList.find(zoneId);
			if (it == _Instance->zoneList.end() || !it->second)
				return NULL;
			return zoneId;
		}

		virtual bool zoneForPosition(double x, double y, string &zoneName, TStringId &zoneId) const
		{
			if (_Instance == NULL)
				return false;
			const CAIVector pos(x, y);
			CContinent *continent = _Instance->locateContinentForPos(pos);
			if (continent == NULL)
				return false;
			CNpcZone *zone = continent->findNpcZone(pos);
			if (zone == NULL)
				return false;
			zoneName = zone->getAliasTreeOwner().getName();
			zoneId = CStringMapper::map(zoneName);
			return true;
		}

	private:
		CAIInstance *_Instance;
	};
}

bool CKaiScriptRuntime::loadWaypoints(const string &path, string &error)
{
	_Waypoints.clear();
	_WaypointOrder.clear();
	_WaypointsLoaded = true;
	if (path.empty())
		return true;

	string text;
	if (!readTextFile(path, text, error))
		return false;

	CAIInstance *zoneInstance = firstWaypointInstance();
	const CKaiInstanceWaypointZoneResolver resolver(zoneInstance);
	const SWaypointParseResult parsed = parseWaypointTable(path, text, resolver, _Waypoints, _WaypointOrder);
	if (!parsed.Ok)
	{
		error = parsed.Error;
		_Waypoints.clear();
		_WaypointOrder.clear();
		return false;
	}
	if (!parsed.OutsideZoneNames.empty())
	{
		if (zoneInstance != NULL && !zoneInstance->zoneList.empty())
		{
			nlwarning("KAI runtime: %u waypoint(s) outside every zone load with ZoneId 0, first '%s'",
				(uint32)parsed.OutsideZoneNames.size(), parsed.OutsideZoneNames[0].c_str());
		}
		else
		{
			nlinfo("KAI runtime: %u waypoint(s) load without a zone (no NPC zones loaded), first '%s'",
				(uint32)parsed.OutsideZoneNames.size(), parsed.OutsideZoneNames[0].c_str());
		}
	}

	nlinfo("KAI runtime: loaded %u waypoints from '%s'", (uint32)_Waypoints.size(), path.c_str());
	// NPC-214: seat rings follow the waypoint table
	buildSeatRings();
	return true;
}

bool CKaiScriptRuntime::resolveWaypoint(uint16 id, const string &name, SWaypoint &out)
{
	ensureWaypoints();
	if (!name.empty())
	{
		const SWaypoint *named = findWaypoint(name);
		if (named == NULL)
			return false;
		out = *named;
		return true;
	}
	// Numeric ids first resolve a decimal waypoint name (table aliases), then
	// fall back to the 1-based file order of the shared waypoint table.
	const SWaypoint *decimal = findWaypoint(toString((uint32)id));
	if (decimal != NULL)
	{
		out = *decimal;
		return true;
	}
	if (id == 0 || (size_t)id > _WaypointOrder.size())
		return false;
	const SWaypoint *indexed = findWaypoint(_WaypointOrder[(size_t)id - 1]);
	if (indexed == NULL)
		return false;
	out = *indexed;
	return true;
}

bool CKaiScriptRuntime::gatheringWaypointCoords(uint16 waypoint, double &x, double &y)
{
	SWaypoint spot;
	if (!instance().resolveWaypoint(waypoint, "", spot))
		return false;
	x = spot.X;
	y = spot.Y;
	return true;
}

bool CKaiScriptRuntime::gatheringWaypointNameCoords(const string &waypoint, double &x, double &y)
{
	SWaypoint spot;
	if (!instance().resolveWaypoint(0, waypoint, spot))
		return false;
	x = spot.X;
	y = spot.Y;
	return true;
}

void CKaiScriptRuntime::ensureScenesLoaded()
{
	if (_ScenesLoaded)
		return;
	_ScenesLoaded = true;
	const string path = trimField(KaiSceneFile.get());
	if (path.empty())
	{
		nlinfo("KAI scene: KaiSceneFile empty, scenes off (NPC-68b)");
		return;
	}
	string text;
	string error;
	if (!readTextFile(path, text, error))
	{
		nlwarning("KAI scene: scene file rejected: %s", error.c_str());
		return;
	}
	vector<KAI_SCENE::SKaiSceneDef> defs;
	if (!KAI_SCENE::parseScenes(text, path, defs, error))
	{
		nlwarning("KAI scene: scene file rejected: %s", error.c_str());
		return;
	}
	_SceneDefs.swap(defs);
	nlinfo("KAI scene: loaded %u scenes from '%s' (NPC-68b)", (uint32)_SceneDefs.size(), path.c_str());
}

void CKaiScriptRuntime::ensureRelationsLoaded()
{
	if (_RelationsLoaded)
		return;
	_RelationsLoaded = true;
	const string path = trimField(KAI_RELATIONS::KaiRelationsFile.get());
	if (path.empty())
	{
		nlinfo("KAI relations: KaiRelationsFile empty, relations off (NPC-102b)");
		return;
	}
	string text;
	string error;
	if (!readTextFile(path, text, error))
	{
		nlwarning("KAI relations: relation file rejected: %s", error.c_str());
		return;
	}
	if (!_Relations.load(text, path, error))
	{
		nlwarning("KAI relations: relation file rejected: %s", error.c_str());
		_Relations.clear();
		return;
	}
	nlinfo("KAI relations: loaded %u rows from '%s' (NPC-102b)", (uint32)_Relations.rowCount(), path.c_str());
}

const char *CKaiScriptRuntime::relationGroupName(uint32 alias)
{
	if (GRelationsInstanceContext == 0)
		return NULL;
	const SBinding *binding = instance().findBinding(GRelationsInstanceContext, alias);
	if (binding == NULL)
		return NULL;
	return binding->GroupName.c_str();
}

// Scene start preference rank of a def's best participant pair, same scale
// as the relations module (NPC-102): Friend 4, Family 3, Colleague 2,
// Neutral 1, Rival 0.
static int relationSceneRank(KAI_RELATIONS::ERelation relation)
{
	switch (relation)
	{
	case KAI_RELATIONS::Friend:
		return 4;
	case KAI_RELATIONS::Family:
		return 3;
	case KAI_RELATIONS::Colleague:
		return 2;
	case KAI_RELATIONS::Rival:
		return 0;
	default:
		return 1;
	}
}

void CKaiScriptRuntime::buildSceneDefOrder(SInstanceScenes &state)
{
	state.SceneDefOrder.clear();
	for (size_t i = 0; i < _SceneDefs.size(); ++i)
		state.SceneDefOrder.push_back((uint32)i);
	if (_Relations.empty())
		return;
	GRelationsInstanceContext = state.InstanceNumber;
	vector<int> ranks(_SceneDefs.size(), 1);
	for (size_t i = 0; i < _SceneDefs.size(); ++i)
	{
		const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[i];
		int best = 1;
		for (size_t a = 0; a < def.Participants.size(); ++a)
		{
			for (size_t b = a + 1; b < def.Participants.size(); ++b)
			{
				const int rank = relationSceneRank(_Relations.relationAlias(def.Participants[a], def.Participants[b], &CKaiScriptRuntime::relationGroupName));
				if (rank > best)
					best = rank;
			}
		}
		ranks[i] = best;
	}
	stable_sort(state.SceneDefOrder.begin(), state.SceneDefOrder.end(), [&ranks](uint32 lhs, uint32 rhs)
	{
		return ranks[lhs] > ranks[rhs];
	});
	GRelationsInstanceContext = 0;
}

CKaiScriptRuntime::SInstanceScenes &CKaiScriptRuntime::scenesFor(CAIInstance &instance)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	map<uint32, SInstanceScenes>::iterator it = _SceneInstances.find(instanceNumber);
	if (it != _SceneInstances.end())
		return it->second;
	SInstanceScenes &state = _SceneInstances[instanceNumber];
	state.Runtime = this;
	state.InstanceNumber = instanceNumber;
	for (size_t i = 0; i < _SceneDefs.size(); ++i)
	{
		const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[i];
		state.Scenes.addScene(def);
		state.SceneDefOrder.push_back((uint32)i);
		for (size_t p = 0; p < def.Points.size(); ++p)
			state.Spots.addSpot(0, KAI_SCENE::pointSpotId(def, p));
	}
	return state;
}

void CKaiScriptRuntime::sceneCallback(const KAI_SCENE::SKaiSceneBeat &event)
{
	if (GSceneRuntimeContext == NULL)
		return;
	CAIInstance *instance = CAIS::instance().getAIInstance(GSceneInstanceContext);
	if (instance == NULL)
		return;
	GSceneRuntimeContext->applySceneBeat(*instance, event, GSceneTickContext);
}

void CKaiScriptRuntime::startSceneCrowd(CAIInstance &instance, uint32 sceneId,
	const KAI_SCENE::SKaiSceneDef &def, uint64 nowTick)
{
	if (def.CrowdRadius == 0 || def.CrowdCapacity == 0)
		return;
	if (def.Points.empty() || def.PointNames.size() != def.Points.size())
		return;
	SWaypoint point;
	const string pointName = def.PointNames[0];
	if (!resolveWaypoint(def.Points[0], pointName, point))
	{
		nlwarning("KAI scene: scene '%s' (%u) crowd anchor point has no waypoint coordinates",
			def.Name.c_str(), sceneId);
		return;
	}
	KAI_ATTRACTION::SKaiAttractionParams params;
	params.Radius = (double)def.CrowdRadius;
	const uint32 standRadius = KaiAttractionStandRadius.get();
	params.StandRadius = standRadius > 0 ? (double)standRadius
		: KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_STAND_RADIUS;
	if (params.StandRadius > params.Radius)
		params.StandRadius = params.Radius;
	params.Capacity = def.CrowdCapacity;
	params.DurationTicks = (uint64)def.Lines.size() * KAI_SCENE::KAI_SCENE_BEAT_TICKS
		+ KAI_SCENE::KAI_SCENE_LEASE_MARGIN_TICKS;
	uint32 watchSeconds = KaiAttractionWatchSeconds.get();
	if (watchSeconds == 0)
		watchSeconds = (uint32)(KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_WATCH_TICKS
			/ KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND);
	params.WatchTicks = (uint64)watchSeconds * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND;
	params.CooldownTicks = (uint64)KaiAttractionCooldownSeconds.get()
		* KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND;
	params.AssignIntervalTicks = KAI_ATTRACTION::KAI_ATTRACTION_DEFAULT_ASSIGN_INTERVAL_TICKS;
	const uint32 eventId = KAI_SCENE::crowdEventId(sceneId);
	if (instance.kaiAttractions().startEvent(eventId, point.X, point.Y, params, nowTick))
	{
		nlinfo("KAI scene: scene '%s' (%u) opens crowd event %u at point '%s' (%f,%f), radius %f m, %u spots",
			def.Name.c_str(), sceneId, eventId,
			pointName.empty() ? toString((uint32)def.Points[0]).c_str() : pointName.c_str(),
			point.X, point.Y, params.Radius, params.Capacity);
	}
}

void CKaiScriptRuntime::endSceneCrowd(CAIInstance &instance, uint32 sceneId, uint64 nowTick)
{
	if (sceneId == 0 || sceneId > (uint32)_SceneDefs.size())
		return;
	const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[sceneId - 1];
	if (def.CrowdRadius == 0 || def.CrowdCapacity == 0)
		return;
	const uint32 eventId = KAI_SCENE::crowdEventId(sceneId);
	vector<KAI_ATTRACTION::SKaiAttractionRelease> released;
	if (!instance.kaiAttractions().endEvent(eventId, nowTick, released))
		return;
	processAttractionReleases(instance, nowTick, released);
	nlinfo("KAI scene: scene '%s' (%u) closes crowd event %u", def.Name.c_str(), sceneId, eventId);
}

bool CKaiScriptRuntime::isSceneParticipantAt(uint32 alias, uint64 nowTick) const
{
	for (size_t i = 0; i < _SceneDefs.size(); ++i)
	{
		const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[i];
		if (!KAI_SCENE::sceneAllowedAt(def, nowTick))
			continue;
		for (size_t p = 0; p < def.Participants.size(); ++p)
		{
			if (def.Participants[p] == alias)
				return true;
		}
	}
	return false;
}

void CKaiScriptRuntime::updateScenes(CAIInstance &instance, uint64 nowTick)
{
	ensureScenesLoaded();
	if (_SceneDefs.empty())
		return;
	SInstanceScenes &state = scenesFor(instance);
	GSceneRuntimeContext = this;
	GSceneInstanceContext = instance.getInstanceNumber();
	GSceneTickContext = nowTick;
	state.Scenes.update(nowTick, &CKaiScriptRuntime::sceneCallback);
	GSceneRuntimeContext = NULL;
	GSceneInstanceContext = 0;
	GSceneTickContext = 0;
}

void CKaiScriptRuntime::tryStartScenes(CAIInstance &instance, uint64 nowTick)
{
	ensureScenesLoaded();
	if (_SceneDefs.empty())
		return;
	ensureRelationsLoaded();
	const uint32 instanceNumber = instance.getInstanceNumber();
	SInstanceScenes &state = scenesFor(instance);
	if (!_Relations.empty() && !state.SceneDefOrderRanked)
	{
		buildSceneDefOrder(state);
		state.SceneDefOrderRanked = true;
	}
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instanceNumber);
	for (size_t o = 0; o < state.SceneDefOrder.size(); ++o)
	{
		const uint32 defIndex = state.SceneDefOrder[o];
		const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[defIndex];
		const uint32 sceneId = defIndex + 1;
		if (state.Scenes.isActive(sceneId))
			continue;
		if (def.Points.size() != def.Participants.size())
			continue;
		if (!KAI_SCENE::sceneAllowedAt(def, nowTick))
			continue;

		bool free = true;
		for (size_t p = 0; p < def.Participants.size(); ++p)
		{
			SBinding *binding = findBinding(instanceNumber, def.Participants[p]);
			if (binding == NULL || binding->SceneId != 0 || binding->Watching)
			{
				free = false;
				break;
			}
			// The per-tick scene retry bypasses the schedule-boundary gates, so
			// every higher-priority state must block a scene here as well.
			if (binding->SleepDespawned || binding->DeathParticipant || binding->DeathNoticed
				|| binding->GuardResponding || binding->GuardResponseResumePending
				|| binding->PatrolPaused
				|| (danger != NULL && danger->inDanger(binding->GroupAlias)))
			{
				free = false;
				break;
			}
			if (!binding->Controller.hasSlot() || binding->Controller.isInterrupted())
			{
				free = false;
				break;
			}
			const KAI_SCHEDULE::SKaiSlotRow *row = binding->Controller.slot().Row;
			if (row == NULL || !KAI_ATTRACTION::isFreeTimeActivity(row->Activity))
			{
				free = false;
				break;
			}
			if (binding->HasPatrol && binding->PatrolRegistered)
			{
				free = false;
				break;
			}
			CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(def.Participants[p]));
			if (group == NULL || !group->isSpawned() || group->getSpawnObj() == NULL || groupInFight(group))
			{
				free = false;
				break;
			}
			SWaypoint point;
			const string pointName = p < def.PointNames.size() ? def.PointNames[p] : string();
			if (!resolveWaypoint(def.Points[p], pointName, point))
			{
				free = false;
				break;
			}
		}
		if (!free)
			continue;

		GSceneRuntimeContext = this;
		GSceneInstanceContext = instanceNumber;
		GSceneTickContext = nowTick;
		const bool started = state.Scenes.startScene(sceneId, 0, &state.Spots, nowTick, &CKaiScriptRuntime::sceneCallback);
		GSceneRuntimeContext = NULL;
		GSceneInstanceContext = 0;
		GSceneTickContext = 0;
		if (!started)
		{
			bool cooling = false;
			for (size_t a = 0; a < def.Participants.size() && !cooling; ++a)
			{
				for (size_t b = a + 1; b < def.Participants.size(); ++b)
				{
					if (state.Scenes.pairCoolingDown(def.Participants[a], def.Participants[b], nowTick))
					{
						cooling = true;
						break;
					}
				}
			}
			if (cooling)
				nlinfo("KAI scene: instance %u scene '%s' (%u) blocked by pair cooldown at %02u:%02u tick %llu",
					instanceNumber, def.Name.c_str(), sceneId,
					KAI_SCHEDULE::ryzomMinuteOfTick(nowTick) / 60, KAI_SCHEDULE::ryzomMinuteOfTick(nowTick) % 60,
					(unsigned long long)nowTick);
			continue;
		}

		for (size_t p = 0; p < def.Participants.size(); ++p)
		{
			SBinding *binding = findBinding(instanceNumber, def.Participants[p]);
			if (binding == NULL)
				continue;
			binding->SceneId = sceneId;
			binding->HasApplied = false;
			binding->LastRow = 0;
			binding->PendingSit = false;
			CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(def.Participants[p]));
			if (group != NULL)
			{
				applyMealOutfit(group, false);
				// NPC-213: a scene interrupts a swim slot too.
				applySwimOutfit(group, false, NLMISC::CSheetId::Unknown);
				applyJogging(*binding, group, group->getSpawnObj(), false, "scene", nowTick);
				CAILogicActionSitDownHelper::standUp(group);
				group->setEvent(KAI_SCENE::KAI_USER_EVENT_SCENE);
			}
		}
		startSceneCrowd(instance, sceneId, def, nowTick);
		nlinfo("KAI scene: instance %u scene '%s' (%u) started with %u participants at %02u:%02u tick %llu",
			instanceNumber, def.Name.c_str(), sceneId, (uint32)def.Participants.size(),
			KAI_SCHEDULE::ryzomMinuteOfTick(nowTick) / 60, KAI_SCHEDULE::ryzomMinuteOfTick(nowTick) % 60,
			(unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::abortScene(CAIInstance &instance, uint32 sceneId, uint64 nowTick, bool resumeRoutine, const char *reason)
{
	if (sceneId == 0 || sceneId > (uint32)_SceneDefs.size())
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	map<uint32, SInstanceScenes>::iterator it = _SceneInstances.find(instanceNumber);
	if (it != _SceneInstances.end())
		it->second.Scenes.abort(sceneId, 0, &it->second.Spots, nowTick);
	endSceneCrowd(instance, sceneId, nowTick);
	const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[sceneId - 1];
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	for (size_t p = 0; p < def.Participants.size(); ++p)
	{
		SBinding *binding = findBinding(instanceNumber, def.Participants[p]);
		if (binding == NULL || binding->SceneId != sceneId)
			continue;
		binding->SceneId = 0;
		binding->HasApplied = false;
		binding->LastRow = 0;
		binding->PendingSit = false;
		if (resumeRoutine)
		{
			binding->Controller.setRyzomDay(day);
			binding->Controller.deriveFromTick(nowTick, dayType);
			applyRoutineSlot(*binding, instance, nowTick);
		}
		else
		{
			binding->Controller.stop(nowTick);
		}
	}
	nlinfo("KAI scene: instance %u scene '%s' (%u) aborted (%s) at %02u:%02u tick %llu",
		instanceNumber, def.Name.c_str(), sceneId, reason != NULL ? reason : "-",
		minute / 60, minute % 60, (unsigned long long)nowTick);
}

void CKaiScriptRuntime::applySceneBeat(CAIInstance &instance, const KAI_SCENE::SKaiSceneBeat &event, uint64 nowTick)
{
	if (event.SceneId == 0 || event.SceneId > (uint32)_SceneDefs.size())
		return;
	const KAI_SCENE::SKaiSceneDef &def = _SceneDefs[event.SceneId - 1];
	const uint32 instanceNumber = instance.getInstanceNumber();

	if (event.Kind == KAI_SCENE::KAI_SCENE_TRAVEL)
	{
		SWaypoint point;
		if (!resolveWaypoint(event.Waypoint, event.PointName, point))
		{
			nlwarning("KAI scene: scene '%s' point '%s' has no waypoint coordinates",
				def.Name.c_str(), event.PointName.empty() ? toString((uint32)event.Waypoint).c_str() : event.PointName.c_str());
			return;
		}
		CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(event.Speaker));
		if (group == NULL || group->getSpawnObj() == NULL)
			return;
		moveGroupTo(group, point, 1.0);
		nlinfo("KAI scene: scene '%s' (%u) participant %u travels to point %s (%f,%f)",
			def.Name.c_str(), event.SceneId, event.Speaker,
			event.PointName.empty() ? toString((uint32)event.Waypoint).c_str() : event.PointName.c_str(), point.X, point.Y);
		return;
	}

	if (event.Kind == KAI_SCENE::KAI_SCENE_SAY)
	{
		CGroupNpc *speakerGroup = dynamic_cast<CGroupNpc*>(instance.findGroup(event.Speaker));
		CGroupNpc *facingGroup = dynamic_cast<CGroupNpc*>(instance.findGroup(event.Facing));
		CSpawnBotNpc *speakerBot = dynamic_cast<CSpawnBotNpc*>(
			speakerGroup != NULL ? KAI_RUNTIME::firstLivingBot(speakerGroup) : NULL);
		CSpawnBot *facingSpawn = facingGroup != NULL ? KAI_RUNTIME::firstLivingBot(facingGroup) : NULL;
		if (speakerBot != NULL && facingSpawn != NULL)
			speakerBot->setFacing(speakerBot->pos().angleTo(facingSpawn->pos()));
		// Everyone in the conversation looks at the current speaker, so the
		// listeners turn toward the person talking instead of staring away.
		if (speakerBot != NULL)
		{
			for (size_t p = 0; p < def.Participants.size(); ++p)
			{
				if (def.Participants[p] == event.Speaker)
					continue;
				CGroupNpc *listenerGroup = dynamic_cast<CGroupNpc*>(instance.findGroup(def.Participants[p]));
				CSpawnBotNpc *listenerBot = dynamic_cast<CSpawnBotNpc*>(
					listenerGroup != NULL ? KAI_RUNTIME::firstLivingBot(listenerGroup) : NULL);
				if (listenerBot != NULL)
					listenerBot->setFacing(listenerBot->pos().angleTo(speakerBot->pos()));
			}
		}
		if (speakerBot != NULL)
		{
			// NPC-196: a scene beat chain keeps its designed order: only the
			// repeat window bounds it, and the emote of the beat always plays.
			const SBinding *speakerBinding = findBinding(instanceNumber, event.Speaker);
			if (speakerBinding == NULL
				|| gateScriptLine(*speakerBinding, event.Line, KAI_SPEECH::KAI_SPEECH_EPISODE_SCENE, false))
			{
				ucstring line = event.Line;
				npcChatToChannelSentence(speakerBot->dataSetRow(), CChatGroup::say, line);
			}
			if (!event.Emote.empty() && speakerGroup != NULL)
				KAI_RUNTIME::sendGroupAnimationEmote(speakerGroup, event.Emote, "scene");
		}
		if (speakerGroup != NULL)
			speakerGroup->setEvent(KAI_SCENE::KAI_USER_EVENT_SCENE);
		if (event.Emote.empty())
			nlinfo("KAI scene: scene '%s' (%u) beat %u speaker %u faces %u line '%s'",
				def.Name.c_str(), event.SceneId, (uint32)event.BeatIndex, event.Speaker, event.Facing, event.Line.c_str());
		else
			nlinfo("KAI scene: scene '%s' (%u) beat %u speaker %u faces %u line '%s' emote '%s'",
				def.Name.c_str(), event.SceneId, (uint32)event.BeatIndex, event.Speaker, event.Facing, event.Line.c_str(), event.Emote.c_str());
		return;
	}

	if (event.Kind == KAI_SCENE::KAI_SCENE_END)
	{
		endSceneCrowd(instance, event.SceneId, nowTick);
		const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
		const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
		for (size_t p = 0; p < def.Participants.size(); ++p)
		{
			SBinding *binding = findBinding(instanceNumber, def.Participants[p]);
			if (binding == NULL)
				continue;
			if (binding->SceneId == event.SceneId)
			{
				binding->SceneId = 0;
				binding->HasApplied = false;
				binding->LastRow = 0;
				binding->PendingSit = false;
			}
			CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(def.Participants[p]));
			if (group != NULL)
				group->setEvent(KAI_SCENE::KAI_USER_EVENT_SCENE);
			binding->Controller.setRyzomDay(day);
			binding->Controller.deriveFromTick(nowTick, dayType);
			applyRoutineSlot(*binding, instance, nowTick);
		}
		nlinfo("KAI scene: instance %u scene '%s' (%u) ended at tick %llu",
			instanceNumber, def.Name.c_str(), event.SceneId, (unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::updateGatherings(CAIInstance &instance, uint64 nowTick)
{
	const vector<KAI_GATHERING::SKaiGatheringRow> &table = KAI_GATHERING::sharedTable();
	if (!_GatheringsLogged)
	{
		_GatheringsLogged = true;
		nlinfo("KAI gathering: timetable %u events (NPC-85b)", (uint32)table.size());
	}
	if (table.empty())
		return;
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	vector<KAI_ATTRACTION::SKaiAttractionRelease> released;
	_Gatherings.update(nowTick, minute, dayType, table, instance.kaiAttractions(), released);
	processAttractionReleases(instance, nowTick, released);
}

void CKaiScriptRuntime::ensureDangerLoaded()
{
	if (_DangerLoaded)
		return;
	_DangerLoaded = true;
	const string path = trimField(KaiDangerRefugeFile.get());
	if (path.empty())
	{
		nlinfo("KAI danger: KaiDangerRefugeFile empty, no refuge targets (NPC-86b)");
		return;
	}
	string text;
	string error;
	if (!readTextFile(path, text, error))
	{
		nlwarning("KAI danger: refuge table rejected: %s", error.c_str());
		return;
	}
	if (!KAI_DANGER::parseRefugeTable(text, path, _DangerRefugeTable, error))
	{
		nlwarning("KAI danger: refuge table rejected: %s", error.c_str());
		return;
	}
	nlinfo("KAI danger: loaded %u refuge rows from '%s' (NPC-86b)",
		(uint32)_DangerRefugeTable.rowCount(), path.c_str());
}

KAI_DANGER::CKaiDangerResponses &CKaiScriptRuntime::dangerFor(uint32 instanceNumber)
{
	ensureDangerLoaded();
	map<uint32, KAI_DANGER::CKaiDangerResponses>::iterator it = _Dangers.find(instanceNumber);
	if (it != _Dangers.end())
		return it->second;
	KAI_DANGER::CKaiDangerResponses &danger = _Dangers[instanceNumber];
	danger.setRefugeTable(_DangerRefugeTable.empty() ? NULL : &_DangerRefugeTable);
	if (!_DangerLogged)
	{
		_DangerLogged = true;
		const uint32 radius = KaiDangerRadius.get() == 0 ? 25u : KaiDangerRadius.get();
		nlinfo("KAI danger: wired, radius %u m, %u refuge rows (NPC-86b)",
			radius, (uint32)_DangerRefugeTable.rowCount());
	}
	return danger;
}

KAI_DANGER::CKaiDangerResponses *CKaiScriptRuntime::findDanger(uint32 instanceNumber)
{
	map<uint32, KAI_DANGER::CKaiDangerResponses>::iterator it = _Dangers.find(instanceNumber);
	if (it == _Dangers.end())
		return NULL;
	return &it->second;
}

static bool kaiHasRunParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	if (spawn != NULL && spawn->checkProfileParameter("running"))
		return true;
	return npc != NULL && npc->checkProfileParameter("running");
}

static void kaiAddRunParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	// Add to both: the spawn profile checks its own parameters and
	// CSpawnGroupNpc::stateChange resets the spawn copy from the persistent one.
	if (spawn != NULL)
		spawn->addProfileParameter("running", "", 0.f);
	if (npc != NULL)
		npc->addProfileParameter("running", "", 0.f);
}

static void kaiRemoveRunParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	if (spawn != NULL)
		spawn->removeProfileParameter("running");
	if (npc != NULL)
		npc->removeProfileParameter("running");
}

static bool kaiHasJogParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	if (spawn != NULL && spawn->checkProfileParameter("jogging"))
		return true;
	return npc != NULL && npc->checkProfileParameter("jogging");
}

static void kaiAddJogParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	if (spawn != NULL)
		spawn->addProfileParameter("jogging", "", 0.f);
	if (npc != NULL)
		npc->addProfileParameter("jogging", "", 0.f);
}

static void kaiRemoveJogParameter(CGroupNpc *npc, CSpawnGroupNpc *spawn)
{
	if (spawn != NULL)
		spawn->removeProfileParameter("jogging");
	if (npc != NULL)
		npc->removeProfileParameter("jogging");
}

void CKaiScriptRuntime::applyJogging(SBinding &binding, CGroupNpc *npc, CSpawnGroupNpc *spawn,
	bool jog, const char *why, uint64 nowTick)
{
	if (jog)
	{
		if (!kaiHasJogParameter(npc, spawn))
			kaiAddJogParameter(npc, spawn);
		if (!binding.Jogging)
		{
			binding.Jogging = true;
			nlinfo("KAI jog: group '%s' (%u:%u) jogs its free-time round (%s) tick %llu",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
				(unsigned long long)nowTick);
		}
		return;
	}
	const bool hadParameter = kaiHasJogParameter(npc, spawn);
	if (hadParameter)
		kaiRemoveJogParameter(npc, spawn);
	if (binding.Jogging)
	{
		binding.Jogging = false;
		nlinfo("KAI jog: group '%s' (%u:%u) stops jogging (%s) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
			(unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::beginRunBoost(CAIInstance &instance, SBinding &binding,
	KAI_RUN::EKaiRunReason reason, const char *why, uint64 nowTick)
{
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	if (npc == NULL || spawn == NULL)
		return;
	const bool alreadyRunning = kaiHasRunParameter(npc, spawn);
	const KAI_RUN::EKaiRunAction action = binding.RunBoost.begin(reason, alreadyRunning);
	if (action == KAI_RUN::KAI_RUN_ACTION_ADD)
	{
		kaiAddRunParameter(npc, spawn);
		nlinfo("KAI run: group '%s' (%u:%u) starts running (%s) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
			(unsigned long long)nowTick);
		return;
	}
	// A source persistent run parameter may be missing on a freshly spawned
	// group copy; sync it without taking ownership.
	if (alreadyRunning && !spawn->checkProfileParameter("running") && npc->checkProfileParameter("running"))
		spawn->addProfileParameter("running", "", 0.f);
}

void CKaiScriptRuntime::endRunBoost(CAIInstance &instance, SBinding &binding,
	KAI_RUN::EKaiRunReason reason, bool inFight, const char *why, uint64 nowTick)
{
	const KAI_RUN::EKaiRunAction action = binding.RunBoost.end(reason, inFight);
	if (action == KAI_RUN::KAI_RUN_ACTION_REMOVE)
	{
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
		kaiRemoveRunParameter(npc, spawn);
		nlinfo("KAI run: group '%s' (%u:%u) stops running (%s) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
			(unsigned long long)nowTick);
	}
	else if (action == KAI_RUN::KAI_RUN_ACTION_DEFER)
	{
		nlinfo("KAI run: group '%s' (%u:%u) run stop deferred until fight end (%s) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
			(unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::flushRunBoost(CAIInstance &instance, SBinding &binding,
	const char *why, uint64 nowTick)
{
	const KAI_RUN::EKaiRunAction action = binding.RunBoost.flush();
	if (action != KAI_RUN::KAI_RUN_ACTION_REMOVE)
		return;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	kaiRemoveRunParameter(npc, spawn);
	nlinfo("KAI run: group '%s' (%u:%u) stops running after fight (%s) tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
		(unsigned long long)nowTick);
}

void CKaiScriptRuntime::resetRunBoost(CAIInstance &instance, SBinding &binding,
	const char *why, uint64 nowTick)
{
	const KAI_RUN::EKaiRunAction action = binding.RunBoost.reset();
	if (action != KAI_RUN::KAI_RUN_ACTION_REMOVE)
		return;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	kaiRemoveRunParameter(npc, spawn);
	nlinfo("KAI run: group '%s' (%u:%u) run boost cleared (%s) tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, why,
		(unsigned long long)nowTick);
}

// NPC-193: who is attacking a group under attack - the strongest live entry of
// the group's own bot aggro lists, plus the place that attacker last hit from.
static bool fightAttackerRow(CGroupNpc *npc, TDataSetRow &attacker, CSmartPtr<CAIPlace const> &place)
{
	if (npc == NULL)
		return false;
	// NPC-208: a group never reads its own bot rows as its attacker.
	vector<TDataSetRow> ownRows;
	for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (spawnBot != NULL)
			ownRows.push_back(spawnBot->dataSetRow());
	}
	float bestAggro = 0.0f;
	bool found = false;
	for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (spawnBot == NULL)
			continue;
		const CBotAggroOwner::TBotAggroList &aggroList = spawnBot->getBotAggroList();
		for (CBotAggroOwner::TBotAggroList::const_iterator itAggro = aggroList.begin();
			itAggro != aggroList.end(); ++itAggro)
		{
			const CBotAggroEntry &entry = *itAggro->second;
			const TDataSetRow &row = entry.getBot();
			if (!CBotAggroOwner::isAggroable(row) || CAIS::instance().getEntityPhysical(row) == NULL)
				continue;
			if (std::find(ownRows.begin(), ownRows.end(), row) != ownRows.end())
				continue;
			const float aggro = entry.finalAggro();
			if (aggro <= bestAggro)
				continue;
			bestAggro = aggro;
			attacker = row;
			place = entry.getLastHitPlace();
			found = true;
		}
	}
	return found;
}

// NPC-193: arm an assisting guard on the attacker. The aggro makes the group
// flip into the engine fight profile (CGrpProfileNormal::updateProfile sees
// haveAggroOrReturnPlace) and the first-hit place anchors the chase on the
// guard's own post: _ReturnPos is the guard position at the first call and the
// D1 leash bounds the chase, so the guard walks back to its post once the
// attacker is gone. Forced return aggro: a group in the fight bot profile
// ignores non-forced return aggro.
static void armGuardResponseAggro(CSpawnGroupNpc *spawn, const TDataSetRow &attacker,
	const CSmartPtr<CAIPlace const> &place)
{
	if (spawn == NULL || attacker.isNull())
		return;
	float aggro = KaiGuardAssistAggro.get();
	if (aggro <= 0.0f)
		aggro = 1.0f;
	else if (aggro > 1.0f)
		aggro = 1.0f;
	spawn->setAggroMinimumFor(attacker, aggro, true, place);
}

// NPC-209: the facts of a resolved attacker row for the arming decision. The
// row must point at a live entity; an NPC attacker also reports its group's
// activity.
static bool attackerFactsForRow(const TDataSetRow &row, KAI_GUARD_ASSIST::SAttackerFacts &facts)
{
	if (row.isNull())
		return false;
	CAIEntityPhysical *entity = CAIS::instance().getEntityPhysical(row);
	if (entity == NULL)
		return false;
	const uint32 ryzomType = (uint32)entity->getRyzomType();
	facts.IsPlayer = ryzomType == (uint32)RYZOMID::player;
	facts.IsCreature = ryzomType == (uint32)RYZOMID::creature;
	facts.IsNpc = ryzomType == (uint32)RYZOMID::npc;
	if (facts.IsNpc)
	{
		const CSpawnBotNpc *botNpc = dynamic_cast<const CSpawnBotNpc*>(entity);
		if (botNpc == NULL)
			return false;
		facts.TownNpc = KAI_GUARD_ASSIST::isFriendlyTownActivity(
			(uint32)botNpc->spawnGrp().activityProfile().getAIProfileType());
	}
	return true;
}

// NPC-209: arm an assistant on the resolved attacker only when the row is an
// acceptable guard target. A friendly town NPC is never armed: a citizen
// fighting back is never read as the attacker, and no guard assists the
// player against a townsperson.
static bool armGuardResponseOnAttacker(CSpawnGroupNpc *spawn, const TDataSetRow &attacker,
	const CSmartPtr<CAIPlace const> &place)
{
	KAI_GUARD_ASSIST::SAttackerFacts facts;
	if (!attackerFactsForRow(attacker, facts))
		return false;
	if (!KAI_GUARD_ASSIST::guardMayArmOnAttacker(facts))
	{
		nlinfo("KAI guard assist: attacker row %u is a friendly town npc, guards hold (NPC-209)",
			attacker.getIndex());
		return false;
	}
	armGuardResponseAggro(spawn, attacker, place);
	return true;
}

// NPC-208: the place an attacker last hit the victim group from, when the
// group's aggro memory still holds the entry. May be NULL: the callers tolerate
// a place-less attacker.
static CSmartPtr<CAIPlace const> lastHitPlaceOf(CGroupNpc *npc, const TDataSetRow &attacker)
{
	CSmartPtr<CAIPlace const> none(NULL);
	if (npc == NULL || attacker.isNull())
		return none;
	for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (spawnBot == NULL)
			continue;
		const CBotAggroOwner::TBotAggroList &aggroList = spawnBot->getBotAggroList();
		for (CBotAggroOwner::TBotAggroList::const_iterator itAggro = aggroList.begin();
			itAggro != aggroList.end(); ++itAggro)
		{
			const CBotAggroEntry &entry = *itAggro->second;
			if (entry.getBot() == attacker)
				return entry.getLastHitPlace();
		}
	}
	return none;
}

// NPC-208: who attacked a group, from authoritative evidence first. The combat
// report hook (combat_interface.cpp) records every player hit on an AI bot in
// the runtime's attacker memory, keyed by the hit bot's row. The memory of the
// group's own spawned bots is checked first, then the group's aggro list
// (NPC-193) as fallback. The group's own bot rows are never its attacker.
static bool resolveVictimAttacker(CGroupNpc *victim, TDataSetRow &attacker,
	CSmartPtr<CAIPlace const> &place, const char *&source, uint64 nowTick)
{
	if (victim == NULL)
		return false;
	CKaiScriptRuntime &runtime = CKaiScriptRuntime::instance();
	for (CCont<CBot>::iterator it = victim->bots().begin(), itEnd = victim->bots().end(); it != itEnd; ++it)
	{
		CBot *bot = *it;
		if (bot == NULL || !bot->isSpawned())
			continue;
		CSpawnBot *spawnBot = bot->getSpawnObj();
		if (spawnBot == NULL)
			continue;
		const uint32 attackerIndex = runtime.findCombatAttacker((uint32)spawnBot->dataSetRow().getIndex(), nowTick);
		if (attackerIndex == 0)
			continue;
		CAIEntityPhysical *entity = CAIS::instance().getEntityPhysical(TDataSetRow::createFromRawIndex(attackerIndex));
		if (entity == NULL || entity->getRyzomType() != RYZOMID::player)
			continue;
		attacker = entity->dataSetRow();
		place = lastHitPlaceOf(victim, attacker);
		source = "combat_report";
		return true;
	}
	if (!fightAttackerRow(victim, attacker, place))
		return false;
	source = "aggro_attacker";
	return true;
}

static bool resolveVictimAttacker(CGroupNpc *victim, TDataSetRow &attacker,
	CSmartPtr<CAIPlace const> &place, uint64 nowTick)
{
	const char *source = NULL;
	return resolveVictimAttacker(victim, attacker, place, source, nowTick);
}

void CKaiScriptRuntime::recordCombatAttack(uint32 victimRowIndex, uint32 attackerPlayerRowIndex, uint64 tick)
{
	if (victimRowIndex == 0 || attackerPlayerRowIndex == 0)
		return;
	std::map<uint32, std::pair<uint32, uint64> >::iterator it = _CombatAttackers.find(victimRowIndex);
	if (it != _CombatAttackers.end())
	{
		it->second.first = attackerPlayerRowIndex;
		it->second.second = tick;
		return;
	}
	if (_CombatAttackers.size() >= MaxCombatAttackers)
	{
		std::map<uint32, std::pair<uint32, uint64> >::iterator oldest = _CombatAttackers.begin();
		for (std::map<uint32, std::pair<uint32, uint64> >::iterator scan = _CombatAttackers.begin();
			scan != _CombatAttackers.end(); ++scan)
		{
			if (scan->second.second < oldest->second.second)
				oldest = scan;
		}
		_CombatAttackers.erase(oldest);
	}
	_CombatAttackers[victimRowIndex] = std::make_pair(attackerPlayerRowIndex, tick);
}

uint32 CKaiScriptRuntime::findCombatAttacker(uint32 victimRowIndex, uint64 nowTick) const
{
	std::map<uint32, std::pair<uint32, uint64> >::const_iterator it = _CombatAttackers.find(victimRowIndex);
	if (it == _CombatAttackers.end())
		return 0;
	if (nowTick < it->second.second)
		return 0;
	const uint32 memorySeconds = KaiWitnessTargetMemorySeconds.get();
	if (memorySeconds == 0)
		return nowTick == it->second.second ? it->second.first : 0;
	if (nowTick - it->second.second > (uint64)memorySeconds * 10)
		return 0;
	return it->second.first;
}

void CKaiScriptRuntime::resumeRoutineAfterGuardResponse(CAIInstance &instance, SBinding &binding,
	uint64 nowTick, const char *reason)
{
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(binding.InstanceNumber);
	if (guardIt != _GuardPosts.end() && guardIt->second.inFight(binding.GroupAlias))
		guardIt->second.fightEnd(binding.GroupAlias, minute, dayType, nowTick);
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	if (npc == NULL || !npc->isSpawned() || countLivingBots(npc) == 0)
	{
		nlinfo("KAI guard assist: group '%s' (%u:%u) routine resume skipped (%s), group not available",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, reason);
		return;
	}
	if (binding.Controller.isInterrupted())
	{
		binding.Controller.setRyzomDay(day);
		binding.Controller.resume(minute, dayType, nowTick);
	}
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.BreakAway = false;
	// NPC-193: an assistant that left its duty patrol goes back onto the route.
	if (binding.PatrolPaused)
	{
		finishPatrolPause(instance, binding, nowTick);
		return;
	}
	syncPatrolGate(instance, binding, nowTick);
	applyRoutineSlot(binding, instance, nowTick);
	nlinfo("KAI guard assist: group '%s' (%u:%u) resumes routine (%s) tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, reason,
		(unsigned long long)nowTick);
}

void CKaiScriptRuntime::releaseGuardResponseForBinding(CAIInstance &instance, SBinding &binding,
	uint64 nowTick, bool inFight, const char *reason)
{
	if (!binding.GuardResponding)
		return;
	const uint32 sourceAlias = binding.GuardResponseSourceAlias;
	binding.GuardResponding = false;
	binding.GuardResponseSourceAlias = 0;
	binding.NextGuardResponseAggroTick = 0;
	binding.GuardWakePending = false;
	binding.GuardWakeSourceAlias = 0;
	binding.GuardWakeNextRetryTick = 0;
	endRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_GUARD_RESPONSE, inFight, "guard_response", nowTick);
	nlinfo("KAI guard assist: group '%s' (%u:%u) leaves fight response at group %u (%s) tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, sourceAlias, reason,
		(unsigned long long)nowTick);
	if (inFight)
	{
		binding.GuardResponseResumePending = true;
		return;
	}
	binding.GuardResponseResumePending = false;
	resumeRoutineAfterGuardResponse(instance, binding, nowTick, reason);
}

void CKaiScriptRuntime::releaseGuardResponses(CAIInstance &instance, uint32 sourceAlias, uint64 nowTick)
{
	if (sourceAlias == 0)
		return;
	// NPC-226: an alarm wake episode anchored on this source ends with it;
	// woken guards return to the quarters before the normal responders resume.
	endGuardWakeEpisode(instance, sourceAlias, nowTick, "source_attack_end");
	const vector<uint32> *bindings = instanceBindingIndices(instance.getInstanceNumber());
	if (bindings == NULL)
		return;
	vector<uint32> responders;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		const SBinding &other = _Bindings[(*bindings)[i]];
		if (other.GuardResponding && other.GuardResponseSourceAlias == sourceAlias)
			responders.push_back(other.GroupAlias);
	}
	for (size_t i = 0; i < responders.size(); ++i)
	{
		SBinding *other = findBinding(instance.getInstanceNumber(), responders[i]);
		if (other == NULL)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(responders[i]));
		releaseGuardResponseForBinding(instance, *other, nowTick, groupInFight(npc), "source_attack_end");
	}
}

void CKaiScriptRuntime::refreshGuardResponseAggro(CAIInstance &instance, SBinding &binding,
	CGroupNpc &source, uint64 nowTick, uint32 refreshSeconds)
{
	const uint32 seconds = refreshSeconds == 0 ? 5u : refreshSeconds;
	if (binding.NextGuardResponseAggroTick != 0 && nowTick < binding.NextGuardResponseAggroTick)
		return;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	if (spawn == NULL || !spawn->haveAggro())
		return; // NPC-193: the assistant has no attacker to hold; the chase is over
	TDataSetRow attacker;
	CSmartPtr<CAIPlace const> place(NULL);
	if (!resolveVictimAttacker(&source, attacker, place, nowTick))
		return;
	binding.NextGuardResponseAggroTick = nowTick + (uint64)seconds * 10;
	// NPC-209: a friendly town NPC row is never armed on an assistant.
	armGuardResponseOnAttacker(spawn, attacker, place);
}

void CKaiScriptRuntime::updateGuardResponses(CAIInstance &instance, uint64 nowTick)
{
	const vector<uint32> *bindings = instanceBindingIndices(instance.getInstanceNumber());
	if (bindings == NULL)
		return;
	const uint32 refreshSeconds = KaiGuardAssistRefreshSeconds.get();
	vector<uint32> stale;
	vector<uint32> pendingReady;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindings)[i]];
		// NPC-226: a guard woken from the quarters is owned by its alarm wake
		// episode: updateGuardWakes releases it at episode end or on death.
		if (binding.GuardWakePending || binding.GuardWakeSourceAlias != 0)
			continue;
		if (binding.GuardResponding)
		{
			CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
			const bool responderAlive = npc != NULL && npc->isSpawned() && countLivingBots(npc) > 0;
			if (responderAlive && groupInFight(npc))
				continue; // own fight owns the response and resumes it at group_attack_end
			CGroupNpc *source = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GuardResponseSourceAlias));
			if (responderAlive && source != NULL && source->isSpawned() && countLivingBots(source) > 0
				&& groupInFight(source))
			{
				// NPC-193: keep the assistant on the attacker while the fight it
				// ran to is still on; the aggro holds it, not the walk command.
				refreshGuardResponseAggro(instance, binding, *source, nowTick, refreshSeconds);
				continue;
			}
			stale.push_back(binding.GroupAlias);
			continue;
		}
		if (binding.GuardResponseResumePending)
		{
			CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
			if (npc != NULL && npc->isSpawned() && countLivingBots(npc) > 0 && groupInFight(npc))
				continue;
			pendingReady.push_back(binding.GroupAlias);
		}
	}
	for (size_t i = 0; i < stale.size(); ++i)
	{
		SBinding *binding = findBinding(instance.getInstanceNumber(), stale[i]);
		if (binding != NULL && binding->GuardResponding)
			releaseGuardResponseForBinding(instance, *binding, nowTick, false, "source_not_fighting");
	}
	for (size_t i = 0; i < pendingReady.size(); ++i)
	{
		SBinding *binding = findBinding(instance.getInstanceNumber(), pendingReady[i]);
		if (binding == NULL || !binding->GuardResponseResumePending || binding->GuardResponding)
			continue;
		binding->GuardResponseResumePending = false;
		flushRunBoost(instance, *binding, "fight_end_poll", nowTick);
		resumeRoutineAfterGuardResponse(instance, *binding, nowTick, "fight_end_poll");
	}
}

KAI_GUARD_WAKE::CKaiGuardWakes &CKaiScriptRuntime::guardWakesFor(uint32 instanceNumber)
{
	map<uint32, KAI_GUARD_WAKE::CKaiGuardWakes>::iterator it = _GuardWakes.find(instanceNumber);
	if (it != _GuardWakes.end())
		return it->second;
	return _GuardWakes[instanceNumber];
}

KAI_GUARD_WAKE::CKaiGuardWakes *CKaiScriptRuntime::findGuardWakes(uint32 instanceNumber)
{
	map<uint32, KAI_GUARD_WAKE::CKaiGuardWakes>::iterator it = _GuardWakes.find(instanceNumber);
	if (it == _GuardWakes.end())
		return NULL;
	return &it->second;
}

void CKaiScriptRuntime::cancelGuardWakePending(CAIInstance &instance, SBinding &binding,
	uint64 nowTick, const char *reason)
{
	if (!binding.GuardWakePending)
		return;
	binding.GuardWakePending = false;
	binding.GuardWakeSourceAlias = 0;
	binding.GuardWakeNextRetryTick = 0;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	if (npc != NULL && binding.SleepDespawned && countLivingBots(npc) > 0)
	{
		despawnSleepGroup(instance, binding, nowTick);
		nlinfo("KAI guard wake: group '%s' (%u:%u) pending wake cancelled (%s), spawned bots return to sleep tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, reason,
			(unsigned long long)nowTick);
		return;
	}
	nlinfo("KAI guard wake: group '%s' (%u:%u) pending wake cancelled (%s) tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, reason,
		(unsigned long long)nowTick);
}

void CKaiScriptRuntime::releaseWokenGuard(CAIInstance &instance, SBinding &binding,
	uint64 nowTick, const char *reason)
{
	if (binding.GuardWakePending)
	{
		cancelGuardWakePending(instance, binding, nowTick, reason);
		return;
	}
	const uint32 sourceAlias = binding.GuardWakeSourceAlias;
	if (sourceAlias == 0 && !binding.GuardResponding)
		return;
	binding.GuardWakeSourceAlias = 0;
	binding.GuardWakeNextRetryTick = 0;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	const bool inFight = groupInFight(npc);
	if (binding.GuardResponding)
	{
		binding.GuardResponding = false;
		binding.GuardResponseSourceAlias = 0;
		binding.NextGuardResponseAggroTick = 0;
		endRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_GUARD_RESPONSE, inFight, "guard_wake", nowTick);
		nlinfo("KAI guard wake: group '%s' (%u:%u) returns from alarm at group %u to quarters/current routine (%s) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, sourceAlias, reason,
			(unsigned long long)nowTick);
		if (inFight)
		{
			binding.GuardResponseResumePending = true;
			return;
		}
		binding.GuardResponseResumePending = false;
		resumeRoutineAfterGuardResponse(instance, binding, nowTick, reason);
		return;
	}
	if (npc != NULL && !binding.SleepDespawned && !binding.GuardResponseResumePending)
		resumeRoutineAfterGuardResponse(instance, binding, nowTick, reason);
}

void CKaiScriptRuntime::endGuardWakeEpisode(CAIInstance &instance, uint32 sourceAlias,
	uint64 nowTick, const char *reason)
{
	if (sourceAlias == 0)
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	KAI_GUARD_WAKE::CKaiGuardWakes *wakes = findGuardWakes(instanceNumber);
	if (wakes == NULL)
		return;
	const uint64 cooldownTicks = (uint64)KaiGuardWakeCooldownSeconds.get() * 10u;
	vector<uint32> released;
	if (!wakes->endEpisode(sourceAlias, nowTick, cooldownTicks, released))
		return;
	for (size_t i = 0; i < released.size(); ++i)
	{
		SBinding *guard = findBinding(instanceNumber, released[i]);
		if (guard == NULL)
			continue;
		if (guard->GuardWakePending && guard->GuardWakeSourceAlias == sourceAlias)
			cancelGuardWakePending(instance, *guard, nowTick, reason);
		else if (guard->GuardWakeSourceAlias == sourceAlias
			|| (guard->GuardResponding && guard->GuardResponseSourceAlias == sourceAlias))
			releaseWokenGuard(instance, *guard, nowTick, reason);
	}
}

void CKaiScriptRuntime::finalizeGuardWake(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint32 sourceAlias = binding.GuardWakeSourceAlias;
	KAI_GUARD_WAKE::CKaiGuardWakes *wakes = findGuardWakes(instanceNumber);
	KAI_GUARD_WAKE::EKaiWakeKind kind = KAI_GUARD_WAKE::KAI_WAKE_COMBAT;
	double alarmX = 0.0;
	double alarmY = 0.0;
	if (wakes == NULL || sourceAlias == 0 || !wakes->episodeKind(sourceAlias, kind)
		|| !wakes->episodePosition(sourceAlias, alarmX, alarmY)
		|| !wakes->isEpisodeActive(sourceAlias, nowTick))
	{
		cancelGuardWakePending(instance, binding, nowTick, "episode_gone");
		return;
	}
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
	const uint32 living = countLivingBots(npc);
	if (npc == NULL || spawnGroup == NULL || living == 0)
		return; // the spawn service has not delivered the bots yet
	binding.SleepDespawned = false;
	binding.SleepWakePending = false;
	binding.SleepWakeNextRetryTick = 0;
	binding.SleepWakeAttempts = 0;
	binding.SleepWakeWarned = false;
	binding.GuardWakePending = false;
	binding.GuardWakeNextRetryTick = 0;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.BreakAway = false;
	if (!binding.Controller.isInterrupted())
		binding.Controller.interrupt(nowTick);
	applyMealOutfit(npc, false);
	applyGuardOutfit(binding, npc, true, 0, true);
	applyJogging(binding, npc, spawnGroup, false, "guard_wake", nowTick);
	CAILogicActionSitDownHelper::standUp(npc);
	binding.GuardResponding = true;
	binding.GuardResponseSourceAlias = sourceAlias;
	binding.GuardWakeSourceAlias = sourceAlias;
	binding.NextGuardResponseAggroTick = 0;
	if (kind == KAI_GUARD_WAKE::KAI_WAKE_COMBAT)
	{
		map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instanceNumber);
		if (guardIt != _GuardPosts.end() && guardIt->second.isRegistered(binding.GroupAlias))
			guardIt->second.fightBegin(binding.GroupAlias, nowTick);
	}
	beginRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_GUARD_RESPONSE, "guard_wake", nowTick);
	bool armed = false;
	if (kind == KAI_GUARD_WAKE::KAI_WAKE_COMBAT)
	{
		CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(sourceAlias));
		TDataSetRow attacker;
		CSmartPtr<CAIPlace const> attackerPlace(NULL);
		if (sourceNpc != NULL && resolveVictimAttacker(sourceNpc, attacker, attackerPlace, nowTick))
		{
			// NPC-209: a friendly town NPC row is never armed on an assistant.
			armed = armGuardResponseOnAttacker(spawnGroup, attacker, attackerPlace);
		}
	}
	SWaypoint target(alarmX, alarmY);
	if (kind == KAI_GUARD_WAKE::KAI_WAKE_HOLD)
	{
		const uint32 holdSeconds = KaiGuardWakeHoldSeconds.get();
		const uint32 holdTicks = (uint32)std::min<uint64>((uint64)holdSeconds * 10u, 0xFFFFFFFFu);
		moveGroupTo(npc, target, 2.0, true, holdTicks);
	}
	else
	{
		moveGroupTo(npc, target, 3.0);
	}
	nlinfo("KAI guard wake: group '%s' (%u:%u) wakes from quarters with %u bots, %s alarm at group %u, %s tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, living,
		kind == KAI_GUARD_WAKE::KAI_WAKE_HOLD ? "holds death report for" : "responds to", sourceAlias,
		kind == KAI_GUARD_WAKE::KAI_WAKE_HOLD ? "holding" : (armed ? "armed on attacker" : "no attacker row"),
		(unsigned long long)nowTick);
}

void CKaiScriptRuntime::requestGuardWake(CAIInstance &instance, uint32 sourceAlias,
	double alarmX, double alarmY, KAI_GUARD_WAKE::EKaiWakeKind kind, uint64 nowTick, const char *why)
{
	if (sourceAlias == 0)
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	KAI_GUARD_WAKE::CKaiGuardWakes &wakes = guardWakesFor(instanceNumber);
	if (wakes.isEpisodeActive(sourceAlias, nowTick))
		return;
	uint32 maxGuards = KaiGuardWakeMaxGuards.get();
	if (maxGuards == 0)
		maxGuards = KAI_GUARD_WAKE::KAI_GUARD_WAKE_DEFAULT_MAX_GUARDS;
	uint32 radiusMetres = KaiGuardWakeRadius.get();
	if (radiusMetres == 0)
		radiusMetres = (uint32)KAI_GUARD_WAKE::KAI_GUARD_WAKE_DEFAULT_RADIUS;
	const vector<uint32> *bindings = instanceBindingIndices(instanceNumber);
	if (bindings == NULL || bindings->empty())
		return;
	vector<KAI_GUARD_WAKE::SKaiWakeCandidate> candidates;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		SBinding &other = _Bindings[(*bindings)[i]];
		if (other.GroupAlias == 0 || other.GroupAlias == sourceAlias)
			continue;
		if (!other.Group.HasRoutine || !other.SleepDespawned || other.SleepWakePending)
			continue;
		if (other.GuardWakePending || other.GuardWakeSourceAlias != 0 || wakes.isWoken(other.GroupAlias))
			continue;
		KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
		if (!KAI_ROLES::roleFromName(other.Group.Role, role) || role != KAI_ROLES::KAI_ROLE_GUARD)
			continue;
		if (other.Watching || other.SceneId != 0 || other.DeathParticipant || other.DeathNoticed
			|| other.GuardResponding || other.GuardResponseResumePending || other.PatrolPaused)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
		if (npc == NULL)
			continue;
		double sleepX = 0.0;
		double sleepY = 0.0;
		if (!groupSleepRespawnPosition(npc, sleepX, sleepY))
			continue;
		KAI_GUARD_WAKE::SKaiWakeCandidate candidate;
		candidate.Alias = other.GroupAlias;
		candidate.X = sleepX;
		candidate.Y = sleepY;
		candidate.Role = (uint8)role;
		candidate.HasRoutine = true;
		candidate.Busy = false;
		candidate.SleepDespawned = true;
		candidate.HasSleepPos = true;
		candidate.InFight = groupInFight(npc);
		candidates.push_back(candidate);
	}
	const KAI_GUARD_WAKE::SKaiWakeSelection selection =
		KAI_GUARD_WAKE::selectWakeGuards(alarmX, alarmY, candidates, maxGuards, (double)radiusMetres);
	if (selection.Guards.empty())
		return;
	const uint64 cooldownTicks = (uint64)KaiGuardWakeCooldownSeconds.get() * 10u;
	const uint64 episodeTicks = (uint64)KaiGuardWakeEpisodeSeconds.get() * 10u;
	if (!wakes.beginEpisode(sourceAlias, alarmX, alarmY, kind, nowTick, cooldownTicks, episodeTicks))
		return;
	bool added = false;
	for (size_t i = 0; i < selection.Guards.size(); ++i)
	{
		const uint32 guardAlias = selection.Guards[i];
		SBinding *guard = findBinding(instanceNumber, guardAlias);
		if (guard == NULL || !guard->SleepDespawned || guard->GuardWakePending || guard->SleepWakePending)
			continue;
		if (!wakes.addWoken(sourceAlias, guardAlias))
			continue;
		guard->GuardWakePending = true;
		guard->GuardWakeSourceAlias = sourceAlias;
		guard->GuardWakeNextRetryTick = nowTick;
		added = true;
		nlinfo("KAI guard wake: alarm (%s) at %.1f,%.1f wakes guard '%s' (%u:%u) from quarters, %u eligible in %.0f m, tick %llu",
			why, alarmX, alarmY, guard->GroupName.c_str(), guard->InstanceNumber, guardAlias,
			selection.EligibleCount, (double)radiusMetres, (unsigned long long)nowTick);
	}
	if (!added)
	{
		vector<uint32> released;
		wakes.endEpisode(sourceAlias, nowTick, cooldownTicks, released);
	}
}

void CKaiScriptRuntime::updateGuardWakes(CAIInstance &instance, uint64 nowTick)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	KAI_GUARD_WAKE::CKaiGuardWakes *wakes = findGuardWakes(instanceNumber);
	if (wakes == NULL)
		return;
	vector<uint32> released;
	if (wakes->expireEpisodes(nowTick, released))
	{
		for (size_t i = 0; i < released.size(); ++i)
		{
			SBinding *guard = findBinding(instanceNumber, released[i]);
			if (guard == NULL)
				continue;
			if (guard->GuardWakePending)
				cancelGuardWakePending(instance, *guard, nowTick, "episode_expired");
			else
				releaseWokenGuard(instance, *guard, nowTick, "episode_expired");
		}
	}
	vector<uint32> sources = wakes->activeSources();
	for (size_t i = 0; i < sources.size(); ++i)
	{
		const uint32 sourceAlias = sources[i];
		KAI_GUARD_WAKE::EKaiWakeKind kind = KAI_GUARD_WAKE::KAI_WAKE_COMBAT;
		if (!wakes->episodeKind(sourceAlias, kind))
			continue;
		bool sourceActive = true;
		const char *reason = "source_gone";
		if (kind == KAI_GUARD_WAKE::KAI_WAKE_HOLD)
		{
			KAI_DEATH_NOTICE::CKaiDeathNotices *notices = findDeathNotices(instanceNumber);
			sourceActive = notices != NULL && notices->hasActiveReaction(sourceAlias);
			reason = "death_notice_end";
		}
		else
		{
			SBinding *sourceBinding = findBinding(instanceNumber, sourceAlias);
			if (sourceBinding == NULL)
				sourceActive = false;
			else
			{
				CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(sourceAlias));
				sourceActive = sourceNpc != NULL && sourceNpc->isSpawned() && sourceNpc->getSpawnObj() != NULL;
			}
		}
		if (!sourceActive)
			endGuardWakeEpisode(instance, sourceAlias, nowTick, reason);
	}
	const vector<uint32> *bindings = instanceBindingIndices(instanceNumber);
	if (bindings == NULL)
		return;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindings)[i]];
		if (!binding.GuardWakePending || binding.GroupAlias == 0)
			continue;
		if (binding.GuardWakeSourceAlias == 0 || !wakes->isWoken(binding.GroupAlias)
			|| !wakes->isEpisodeActive(binding.GuardWakeSourceAlias, nowTick))
		{
			cancelGuardWakePending(instance, binding, nowTick, "episode_gone");
			continue;
		}
		if (nowTick < binding.GuardWakeNextRetryTick)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
		if (npc == NULL || spawnGroup == NULL)
		{
			cancelGuardWakePending(instance, binding, nowTick, "group_unavailable");
			continue;
		}
		uint32 living = countLivingBots(npc);
		if (living == 0)
		{
			spawnGroup->spawnBots();
			binding.GuardWakeNextRetryTick = nowTick + 10u;
			living = countLivingBots(npc);
		}
		if (living > 0)
			finalizeGuardWake(instance, binding, nowTick);
	}
}

void CKaiScriptRuntime::triggerGuardResponse(CAIInstance &instance, CGroup &source, uint64 nowTick, bool rescan)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	SBinding *sourceBinding = findBinding(instanceNumber, source.getAlias());
	if (sourceBinding == NULL)
		return;
	const bool firstPass = !sourceBinding->GuardResponseDispatched;
	if (!rescan && !firstPass)
		return;
	// NPC-193: an assisting guard is a terminal responder. Its own fight must
	// not recruit the next post, or one attack walks the whole guard row away.
	if (sourceBinding->GuardResponding)
		return;
	CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(&source);
	CSpawnGroupNpc *sourceSpawn = sourceNpc != NULL ? sourceNpc->getSpawnObj() : NULL;
	if (sourceSpawn == NULL || countLivingBots(sourceNpc) == 0)
		return;
	CAIVector sourcePos;
	if (!sourceSpawn->calcCenterPos(sourcePos))
		return;
	const uint32 configured = KaiGuardAssistRadius.get();
	const double radius = configured == 0 ? 30.0 : (double)configured;
	const double radiusSq = radius * radius;
	const double sx = sourcePos.x().asDouble();
	const double sy = sourcePos.y().asDouble();
	if (firstPass)
	{
		sourceBinding->GuardResponseDispatched = true;
		// NPC-226: a genuine alarm also fetches sleeping guards from the quarters.
		if (sourceBinding->Group.HasRoutine)
			requestGuardWake(instance, source.getAlias(), sx, sy,
				KAI_GUARD_WAKE::KAI_WAKE_COMBAT, nowTick, "guard_assist");
	}
	const vector<uint32> *bindings = instanceBindingIndices(instanceNumber);
	if (bindings == NULL)
		return;
	// NPC-246: an ongoing fight keeps recruiting guards that only enter the
	// assist radius later. Count the responders already tied to this source so
	// the per-fight cap still holds across rescan.
	uint32 maxResponders = KaiGuardAssistMaxResponders.get();
	if (maxResponders == 0)
		maxResponders = 2;
	uint32 activeResponders = 0;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		const SBinding &other = _Bindings[(*bindings)[i]];
		if (other.GuardResponding && other.GuardResponseSourceAlias == source.getAlias())
			++activeResponders;
	}
	if (activeResponders >= maxResponders)
		return;
	const uint32 remainingResponders = maxResponders - activeResponders;
	// NPC-193: collect every guard that can reach the fight, then let the
	// selection helper pick the responders and keep the posts manned.
	std::map<uint32, KAI_GUARD_ASSIST::SCandidate> candidates;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		SBinding &other = _Bindings[(*bindings)[i]];
		if (other.GroupAlias == source.getAlias() || other.GroupAlias == 0)
			continue;
		// NPC-193: a guard on its duty patrol is eligible now (it is paused onto
		// the fight and put back on the route afterwards, NPC-187). A guard whose
		// patrol is already paused by another reaction stays busy.
		if (other.GuardResponding || other.Watching || other.SceneId != 0 || other.DeathParticipant
			|| other.PatrolPaused || other.GuardResponseResumePending)
			continue;
		if (!other.Group.HasRoutine)
			continue; // free agents and bandits use role guard too
		KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
		if (!KAI_ROLES::roleFromName(other.Group.Role, role) || role != KAI_ROLES::KAI_ROLE_GUARD)
			continue;
		if (groupSleeping(other))
			continue;
		CGroupNpc *candidate = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
		if (candidate == NULL || !candidate->isSpawned() || countLivingBots(candidate) == 0)
			continue;
		CSpawnGroupNpc *spawn = candidate->getSpawnObj();
		if (spawn == NULL || groupInFight(candidate))
			continue;
		map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::const_iterator guardIt = _GuardPosts.find(instanceNumber);
		if (guardIt != _GuardPosts.end() && guardIt->second.inFight(other.GroupAlias))
			continue;
		CAIVector pos;
		if (!spawn->calcCenterPos(pos))
			continue;
		const double dx = pos.x().asDouble() - sx;
		const double dy = pos.y().asDouble() - sy;
		const double distSq = dx * dx + dy * dy;
		if (distSq > radiusSq)
			continue;
		KAI_GUARD_ASSIST::SCandidate entry;
		entry.Alias = other.GroupAlias;
		entry.InstanceNumber = other.InstanceNumber;
		entry.Distance = (float)std::sqrt(distSq);
		// NPC-193: a guard on its duty patrol is not excluded any more, it is
		// paused onto the fight and put back on the route afterwards (NPC-187).
		entry.PatrolEligible = other.PatrolRegistered;
		candidates[other.GroupAlias] = entry;
	}
	const KAI_GUARD_ASSIST::SSelection selection =
		KAI_GUARD_ASSIST::selectAssistants(candidates, remainingResponders, KaiGuardAssistMinOnPost.get());
	if (selection.Responders.empty())
	{
		if (firstPass && !candidates.empty())
			nlinfo("KAI guard assist: fight at group '%s' (%u:%u) recruits nobody, %u guards on post "
				"(max %u, min on post %u) tick %llu",
				source.getName().c_str(), instanceNumber, source.getAlias(), selection.OnPost, maxResponders,
				KaiGuardAssistMinOnPost.get(), (unsigned long long)nowTick);
		return;
	}
	for (size_t i = 0; i < selection.Responders.size(); ++i)
	{
		const KAI_GUARD_ASSIST::SCandidate &candidate = selection.Responders[i];
		SBinding *responder = findBinding(instanceNumber, candidate.Alias);
		if (responder == NULL || responder->GuardResponding)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(candidate.Alias));
		if (npc == NULL || !npc->isSpawned() || npc->getSpawnObj() == NULL)
			continue;
		dispatchGuardResponse(instance, *responder, *npc, source, candidate.Distance, nowTick);
	}
}

void CKaiScriptRuntime::updateFightAwareness(CAIInstance &instance, uint64 nowTick)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	// NPC-246: a fight start fires its events only once. Scan active fights
	// periodically so calm NPCs that walk or spawn into the area later still
	// flee through the danger response, guards respond through guard assist
	// and free observers store witness memory once per episode.
	const vector<uint32> *bindingIndices = instanceBindingIndices(instanceNumber);
	if (bindingIndices == NULL || bindingIndices->empty())
		return;
	const uint32 intervalSeconds = KaiFightAwarenessScanSeconds.get();
	if (intervalSeconds > 0)
	{
		uint64 &nextScan = _FightAwarenessNextScanTick[instanceNumber];
		if (nowTick < nextScan)
			return;
		nextScan = nowTick + (uint64)intervalSeconds * 10u;
	}
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instanceNumber);
	KAI_GUARD_POST::CKaiGuardPosts *guards = NULL;
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instanceNumber);
	if (guardIt != _GuardPosts.end())
		guards = &guardIt->second;

	for (size_t i = 0; i < bindingIndices->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindingIndices)[i]];
		if (binding.Fauna || binding.SleepDespawned || binding.DeathParticipant)
			continue;
		// An assisting guard is not a new fight source: otherwise its fight
		// would recruit the next post and walk the whole guard row away.
		if (binding.GuardResponding || binding.GuardResponseResumePending)
			continue;
		CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		if (sourceNpc == NULL || !sourceNpc->isSpawned() || countLivingBots(sourceNpc) == 0)
			continue;
		CSpawnGroupNpc *sourceSpawn = sourceNpc->getSpawnObj();
		if (sourceSpawn == NULL)
			continue;
		bool activeFight = groupInFight(sourceNpc)
			|| (guards != NULL && guards->inFight(binding.GroupAlias));
		if (!activeFight)
		{
			// A civilian under attack may never get a target of its own:
			// the combat report memory of its bots is the fight evidence.
			for (CCont<CBot>::iterator it = sourceNpc->bots().begin(), itEnd = sourceNpc->bots().end();
				it != itEnd; ++it)
			{
				CBot *bot = *it;
				if (bot == NULL || !bot->isSpawned())
					continue;
				CSpawnBot *spawnBot = bot->getSpawnObj();
				if (spawnBot == NULL || !KAI_RUNTIME::isLivingBot(spawnBot))
					continue;
				if (findCombatAttacker((uint32)spawnBot->dataSetRow().getIndex(), nowTick) != 0)
				{
					activeFight = true;
					break;
				}
			}
		}
		if (!activeFight)
			continue;
		CAIVector sourcePos;
		if (!sourceSpawn->calcCenterPos(sourcePos))
			continue;
		const double sx = sourcePos.x().asDouble();
		const double sy = sourcePos.y().asDouble();

		if (binding.WitnessEpisodeActive && binding.WitnessEpisodePlayerId != 0
			&& binding.WitnessEpisodeTick != 0)
		{
			// NPC-246: free observers entering the area after the fight start
			// event store FightInSight once per episode, stamped with the
			// source episode tick so the no-kill fight-end softening matches.
			const uint32 playerId = binding.WitnessEpisodePlayerId;
			const uint64 episodeTick = binding.WitnessEpisodeTick;
			const uint32 radiusMetres = KaiWitnessRadius.get() == 0 ? 20u : KaiWitnessRadius.get();
			const double radius = (double)radiusMetres;
			for (size_t wi = 0; wi < bindingIndices->size(); ++wi)
			{
				SBinding &other = _Bindings[(*bindingIndices)[wi]];
				if (other.GroupAlias == binding.GroupAlias)
					continue;
				const bool observerFree = !other.Fauna && !other.Watching && other.SceneId == 0
					&& !other.DeathParticipant && !other.DeathNoticed && !other.SleepDespawned
					&& !other.SleepWakePending && !other.GuardResponding
					&& !other.GuardResponseResumePending && !other.PatrolPaused
					&& (danger == NULL || !danger->inDanger(other.GroupAlias));
				if (!observerFree)
					continue;
				CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
				if (npc == NULL || !npc->isSpawned() || countLivingBots(npc) == 0 || groupInFight(npc))
					continue;
				CSpawnGroupNpc *spawn = npc->getSpawnObj();
				if (spawn == NULL)
					continue;
				CAIVector pos;
				if (!spawn->calcCenterPos(pos))
					continue;
				const double dx = pos.x().asDouble() - sx;
				const double dy = pos.y().asDouble() - sy;
				const bool alreadyWitnessed = other.WitnessWatchedPlayerId == playerId
					&& other.WitnessWatchedTick == episodeTick;
				if (!KAI_WITNESS::shouldObserveOngoingFight(true, observerFree, alreadyWitnessed,
					dx, dy, radius))
					continue;
				const sint32 score = KAI_WITNESS::storeWitness(other.Gossip, KAI_WITNESS::FightInSight,
					playerId, nowTick);
				saveGossip(other);
				other.WitnessWatchedPlayerId = playerId;
				other.WitnessWatchedTick = episodeTick;
				nlinfo("KAI witness: group '%s' (%u:%u) stored FightInSight for player=%u score=%d (source=ongoing_fight)",
					other.GroupName.c_str(), other.InstanceNumber, other.GroupAlias, playerId, score);
			}
		}
		else
		{
			// Open the witness episode from combat evidence if no start event
			// stored it yet, so the fight end can soften its observers too.
			TDataSetRow attacker;
			CSmartPtr<CAIPlace const> attackerPlace(NULL);
			const char *attackerSource = NULL;
			if (resolveVictimAttacker(sourceNpc, attacker, attackerPlace, attackerSource, nowTick)
				&& !attacker.isNull() && CMirrors::getEntityId(attacker).getType() == RYZOMID::player)
			{
				const uint32 playerId = (uint32)attacker.getIndex();
				// NPC-248: a new episode of the same player cancels his pending regret
				// for this group: the fresh impression stands, the old break-off does
				// not half it.
				if (KaiWitnessNoKillSofteningSeconds.get() > 0)
					_PendingWitnessSoftenings.erase(
						SInteractionKey(instance.getInstanceNumber(), binding.GroupAlias, playerId));
				const sint32 ownScore = KAI_WITNESS::storeWitness(binding.Gossip, KAI_WITNESS::Attack,
					playerId, nowTick);
				saveGossip(binding);
				binding.WitnessEpisodeActive = true;
				binding.WitnessEpisodePlayerId = playerId;
				binding.WitnessEpisodeTick = nowTick;
				nlinfo("KAI witness: group '%s' (%u:%u) stored Attack for player=%u score=%d (source=ongoing_fight)",
					binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, playerId, ownScore);
			}
		}

		triggerDanger(instance, *sourceNpc, nowTick);
		triggerGuardResponse(instance, *sourceNpc, nowTick, true);
		tryDangerReroute(instance, *sourceNpc, sx, sy, nowTick);
	}
}

void CKaiScriptRuntime::tryDangerReroute(CAIInstance &instance, CGroup &source, double sx, double sy, uint64 nowTick)
{
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger == NULL)
		return;
	const uint32 maxHops = KaiDangerMaxHops.get();
	if (maxHops == 0)
		return;
	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return;
	const uint32 configuredRadius = KaiDangerReevaluateMetres.get();
	const double threshold = configuredRadius > 0 ? (double)configuredRadius
		: (double)(KaiDangerRadius.get() == 0 ? 25u : KaiDangerRadius.get());
	const double thresholdSq = threshold * threshold;
	const uint64 cooldownTicks = (uint64)KaiDangerHopCooldownSeconds.get() * 10u;
	const double maxMetres = (double)KaiDangerFleeMaxMetres.get();
	const double minGainMetres = 2.0;
	ensureWaypoints();
	for (size_t i = 0; i < bindingIndices->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindingIndices)[i]];
		if (!danger->canReroute(binding.GroupAlias, maxHops, nowTick))
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		if (npc == NULL || !npc->isSpawned() || countLivingBots(npc) == 0)
			continue;
		CSpawnGroupNpc *spawn = npc->getSpawnObj();
		if (spawn == NULL)
			continue;
		CAIVector pos;
		if (!spawn->calcCenterPos(pos))
			continue;
		const double npcX = pos.x().asDouble();
		const double npcY = pos.y().asDouble();
		const double dx = npcX - sx;
		const double dy = npcY - sy;
		const string currentRefuge = danger->refugeOf(binding.GroupAlias);
		const SWaypoint *currentSpot = findWaypoint(currentRefuge);
		const double refugeDx = (currentSpot != NULL ? currentSpot->X : npcX) - sx;
		const double refugeDy = (currentSpot != NULL ? currentSpot->Y : npcY) - sy;
		if (dx * dx + dy * dy > thresholdSq && refugeDx * refugeDx + refugeDy * refugeDy > thresholdSq)
			continue;

		// Candidates are the table refuges plus the configured fallback list;
		// missing waypoints and shore/swim sites are never fled into.
		vector<string> names;
		_DangerRefugeTable.collectRefugeNames(names);
		const string configured = KaiDangerHopRefuges.get();
		size_t tokenStart = 0;
		while (tokenStart <= configured.size())
		{
			size_t comma = configured.find(',', tokenStart);
			const string token = trimField(configured.substr(tokenStart,
				comma == string::npos ? string::npos : comma - tokenStart));
			if (!token.empty())
			{
				bool known = false;
				for (size_t n = 0; n < names.size(); ++n)
				{
					if (names[n] == token)
					{
						known = true;
						break;
					}
				}
				if (!known)
					names.push_back(token);
			}
			if (comma == string::npos)
				break;
			tokenStart = comma + 1;
		}
		vector<KAI_DANGER::SRefugeCandidate> candidates;
		for (size_t n = 0; n < names.size(); ++n)
		{
			const SWaypoint *wp = findWaypoint(names[n]);
			if (wp == NULL || wp->SwimSite)
				continue;
			candidates.push_back(KAI_DANGER::SRefugeCandidate(names[n], wp->X, wp->Y));
		}
		string nextRefuge;
		double tx = 0.0, ty = 0.0;
		if (!KAI_DANGER::chooseNextRefuge(npcX, npcY, sx, sy, maxMetres, minGainMetres,
			currentRefuge, candidates, nextRefuge, tx, ty))
		{
			danger->deferReroute(binding.GroupAlias, nowTick, cooldownTicks);
			nlinfo("KAI danger: group '%s' (%u:%u) threat %u is near refuge '%s' but no further refuge qualifies, holding tick %llu",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, source.getAlias(),
				currentRefuge.c_str(), (unsigned long long)nowTick);
			continue;
		}
		if (!danger->reroute(binding.GroupAlias, nextRefuge, maxHops, nowTick, cooldownTicks))
			continue;
		const SWaypoint *chosen = findWaypoint(nextRefuge);
		SWaypoint target(tx, ty);
		if (chosen != NULL)
		{
			target.ZoneName = chosen->ZoneName;
			target.ZoneId = chosen->ZoneId;
		}
		if (chosen == NULL || tx != chosen->X || ty != chosen->Y)
		{
			target.ZoneName = "";
			target.ZoneId = NULL;
			CKaiInstanceWaypointZoneResolver resolver(&instance);
			resolver.zoneForPosition(target.X, target.Y, target.ZoneName, target.ZoneId);
		}
		binding.DangerThreatAlias = source.getAlias();
		binding.HasApplied = false;
		binding.LastRow = 0;
		binding.PendingSit = false;
		binding.PendingPosture = KAI_POSTURE_NORMAL;
		binding.BreakAway = false;
		binding.NextDangerEmoteTick = 0;
		beginRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_DANGER_FLEE, "danger_reflee", nowTick);
		moveGroupTo(npc, target, 1.0);
		nlinfo("KAI danger: group '%s' (%u:%u) flees further from fight source %u toward refuge '%s' "
			"(hop %u/%u at %f,%f) tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, source.getAlias(),
			nextRefuge.c_str(), danger->hopCount(binding.GroupAlias), maxHops, target.X, target.Y,
			(unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::dispatchGuardResponse(CAIInstance &instance, SBinding &binding, CGroupNpc &npc,
	CGroup &source, float distanceMetres, uint64 nowTick)
{
	binding.GuardResponding = true;
	binding.GuardResponseSourceAlias = source.getAlias();
	binding.NextGuardResponseAggroTick = 0;
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(binding.InstanceNumber);
	if (guardIt != _GuardPosts.end() && guardIt->second.isRegistered(binding.GroupAlias))
		guardIt->second.fightBegin(binding.GroupAlias, nowTick);
	// NPC-193: a guard that is on its duty patrol leaves the route through the
	// NPC-187 fight pause, which puts it back on the route when the fight ends.
	pausePatrolForFight(instance, binding, nowTick, "guard assist");
	if (!binding.Controller.isInterrupted())
		binding.Controller.interrupt(nowTick);
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.BreakAway = false;
	applyMealOutfit(&npc, false);
	// NPC-186: a guard running to a fight is in its armor look.
	applyGuardOutfit(binding, &npc, true, 0, true);
	applyJogging(binding, &npc, npc.getSpawnObj(), false, "guard_response", nowTick);
	CAILogicActionSitDownHelper::standUp(&npc);
	beginRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_GUARD_RESPONSE, "guard_response", nowTick);
	// NPC-193: arming the guard on the attacker is what makes it fight. The
	// engine fight profile takes it to the attacker and, through the first-hit
	// place anchored on the guard's own post, back to that post again. The walk
	// command only closes the distance while the guard has nothing to hit.
	CSpawnGroupNpc *spawn = npc.getSpawnObj();
	CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(&source);
	TDataSetRow attacker;
	CSmartPtr<CAIPlace const> attackerPlace(NULL);
	bool armed = false;
	if (resolveVictimAttacker(sourceNpc, attacker, attackerPlace, nowTick))
	{
		// NPC-209: a friendly town NPC row is never armed on an assistant.
		armed = armGuardResponseOnAttacker(spawn, attacker, attackerPlace);
	}
	CSpawnGroupNpc *sourceSpawn = sourceNpc != NULL ? sourceNpc->getSpawnObj() : NULL;
	CAIVector sourcePos;
	if (sourceSpawn != NULL && sourceSpawn->calcCenterPos(sourcePos))
	{
		SWaypoint target(sourcePos.x().asDouble(), sourcePos.y().asDouble());
		moveGroupTo(&npc, target, 3.0);
	}
	nlinfo("KAI guard assist: group '%s' (%u:%u) responds to fight at group '%s' (%u:%u) distance %.1f m, "
		"%s, running tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		source.getName().c_str(), instance.getInstanceNumber(), source.getAlias(), distanceMetres,
		armed ? "armed on attacker" : "no attacker row", (unsigned long long)nowTick);
}

void CKaiScriptRuntime::triggerDanger(CAIInstance &instance, CGroup &source, uint64 nowTick)
{
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger == NULL)
		return;
	CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(&source);
	CSpawnGroupNpc *sourceSpawn = sourceNpc != NULL ? sourceNpc->getSpawnObj() : NULL;
	if (sourceSpawn == NULL)
		return;
	CAIVector sourcePos;
	if (!sourceSpawn->calcCenterPos(sourcePos))
		return;
	const double sx = sourcePos.x().asDouble();
	const double sy = sourcePos.y().asDouble();
	const double radius = KaiDangerRadius.get() == 0 ? 25.0 : (double)KaiDangerRadius.get();
	ensureWaypoints();

	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		SBinding &binding = _Bindings[(*bindingIndices)[bi]];
		if (!danger->isRegistered(binding.GroupAlias))
			continue;
		const bool busy = binding.Watching || binding.SceneId != 0 || binding.DeathParticipant
			|| binding.SleepDespawned || binding.GuardResponding || binding.GuardResponseResumePending;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
		if (spawn == NULL)
			continue;
		CAIVector pos;
		if (!spawn->calcCenterPos(pos))
			continue;
		const double dx = pos.x().asDouble() - sx;
		const double dy = pos.y().asDouble() - sy;
		if (!KAI_DANGER::shouldReactToOngoingFight(true, danger->inDanger(binding.GroupAlias),
			danger->isAttractionViewer(binding.GroupAlias), busy, dx, dy, radius))
			continue;
		const KAI_SCHEDULE::CKaiRoutineController::EEvent event = danger->fightBegin(binding.GroupAlias, nowTick);
		if (event == KAI_SCHEDULE::CKaiRoutineController::KAI_ROUTINE_NONE || !danger->inDanger(binding.GroupAlias))
			continue;
		// NPC-247: the first flee gets a cooldown before a further refuge hop,
		// so a threat that was close at fight start does not skip the first refuge.
		danger->deferReroute(binding.GroupAlias, nowTick, (uint64)KaiDangerHopCooldownSeconds.get() * 10u);
		binding.DangerThreatAlias = source.getAlias();
		binding.NextDangerEmoteTick = 0;
		binding.HasApplied = false;
		binding.LastRow = 0;
		binding.PendingSit = false;
		binding.PendingPosture = KAI_POSTURE_NORMAL;
		binding.BreakAway = false;
		applyMealOutfit(npc, false);
		// NPC-213: danger interrupts a swim slot.
		applySwimOutfit(npc, false, NLMISC::CSheetId::Unknown);
		// NPC-250: a danger flee runs; the free-time jog does not carry over.
		applyJogging(binding, npc, spawn, false, "danger", nowTick);
		CAILogicActionSitDownHelper::standUp(npc);
		if (binding.PatrolRegistered)
			stopPatrol(instance, binding, nowTick);
		const string &refuge = danger->refugeOf(binding.GroupAlias);
		if (!refuge.empty())
		{
			const SWaypoint *spot = findWaypoint(refuge);
			if (spot != NULL)
			{
				// Bounded flee (NPC-145 S1): walk at most KaiDangerFleeMaxMetres
				// toward the refuge instead of crossing the continent.
				const double maxMetres = (double)KaiDangerFleeMaxMetres.get();
				SWaypoint target = *spot;
				const double npcX = pos.x().asDouble();
				const double npcY = pos.y().asDouble();
				KAI_DANGER::clampFleeTarget(npcX, npcY, spot->X, spot->Y, maxMetres, target.X, target.Y);
				if (target.X != spot->X || target.Y != spot->Y)
				{
					// The clamped spot needs its own zone for road routing; no zone
					// is fine: moveGroupTo then walks straight to the spot.
					target.ZoneName = "";
					target.ZoneId = NULL;
					// NPC-237: the clamp bounded the flee by distance, the
					// refuge's arrival ring must not shift it further out
					target.MinRadius = 0.0;
					target.MaxRadius = 0.0;
					CKaiInstanceWaypointZoneResolver resolver(&instance);
					resolver.zoneForPosition(target.X, target.Y, target.ZoneName, target.ZoneId);
				}
				beginRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_DANGER_FLEE, "danger_flee", nowTick);
				moveGroupTo(npc, target, 1.0);
				nlinfo("KAI danger: group '%s' (%u:%u) flees fight source %u toward refuge '%s' (%f,%f)%s tick %llu",
					binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, source.getAlias(),
					refuge.c_str(), target.X, target.Y,
					(target.X != spot->X || target.Y != spot->Y) ? " (flee target clamped)" : "",
					(unsigned long long)nowTick);
				continue;
			}
			nlwarning("KAI danger: group '%s' (%u:%u) refuge waypoint '%s' not found, cowering in place",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, refuge.c_str());
		}
		danger->arrival(binding.GroupAlias, nowTick);
		spawn->movingProfile().setAIProfile(new CGrpProfileIdle(spawn));
		nlinfo("KAI danger: group '%s' (%u:%u) has no refuge target, cowers in place at fight source %u tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, source.getAlias(),
			(unsigned long long)nowTick);
		sendDangerEmote(binding, npc, true, nowTick);
		const uint32 interval = KaiDangerEmoteIntervalSeconds.get();
		if (interval > 0)
			binding.NextDangerEmoteTick = nowTick + (uint64)interval * 10;
	}
}

void CKaiScriptRuntime::arriveDanger(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger == NULL || danger->dangerState(binding.GroupAlias) != KAI_DANGER::KAI_DANGER_FLEEING)
		return;
	danger->arrival(binding.GroupAlias, nowTick);
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawn = npc != NULL ? npc->getSpawnObj() : NULL;
	if (spawn != NULL)
		spawn->movingProfile().setAIProfile(new CGrpProfileIdle(spawn));
	endRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_DANGER_FLEE,
		npc != NULL && groupInFight(npc), "danger_arrived", nowTick);
	nlinfo("KAI danger: group '%s' (%u:%u) reached refuge '%s' and cowers at tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		danger->refugeOf(binding.GroupAlias).c_str(), (unsigned long long)nowTick);
	sendDangerEmote(binding, npc, true, nowTick);
	const uint32 interval = KaiDangerEmoteIntervalSeconds.get();
	if (interval > 0)
		binding.NextDangerEmoteTick = nowTick + (uint64)interval * 10;
}

void CKaiScriptRuntime::releaseDangerForThreat(CAIInstance &instance, uint32 threatAlias, uint64 nowTick)
{
	if (threatAlias == 0)
		return;
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger == NULL)
		return;
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		SBinding &binding = _Bindings[(*bindingIndices)[bi]];
		if (binding.DangerThreatAlias != threatAlias)
			continue;
		if (!danger->inDanger(binding.GroupAlias))
		{
			binding.DangerThreatAlias = 0;
			endRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_DANGER_FLEE, false, "danger_clear", nowTick);
			continue;
		}
		danger->fightEnd(binding.GroupAlias, minute, dayType, nowTick);
		binding.DangerThreatAlias = 0;
		binding.NextDangerEmoteTick = 0;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		endRunBoost(instance, binding, KAI_RUN::KAI_RUN_REASON_DANGER_FLEE,
			npc != NULL && groupInFight(npc), "danger_release", nowTick);
		sendDangerEmote(binding, npc, false, nowTick);
		binding.HasApplied = true;
		binding.LastRow = (size_t)-1;
		binding.PendingSit = false;
		binding.PendingPosture = KAI_POSTURE_NORMAL;
		binding.BreakAway = false;
		syncPatrolGate(instance, binding, nowTick);
		applyRoutineSlot(binding, instance, nowTick);
		nlinfo("KAI danger: group '%s' (%u:%u) resumes routine after fight source %u ended at %02u:%02u tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, threatAlias,
			minute / 60, minute % 60, (unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::sendDangerEmote(SBinding &binding, CGroup *group, bool fear, uint64 nowTick)
{
	if (group == NULL)
		return;
	const uint32 hash = (uint32)binding.GroupAlias * 2654435761u ^ (uint32)(nowTick & 0xFFFFFFFFu);
	const string *emote = KAI_EMOTE::pickEmote(fear ? KAI_EMOTE::FEAR : KAI_EMOTE::RELIEF, hash, NULL);
	if (emote == NULL)
		return;
	if (!KAI_RUNTIME::sendGroupAnimationEmote(group, *emote, "danger"))
		return;
	if (fear)
		nlinfo("KAI emote: group '%s' (%u:%u) danger fear '%s' state=cower tick=%llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(),
			(unsigned long long)nowTick);
	else
		nlinfo("KAI emote: group '%s' (%u:%u) danger relief '%s' tick=%llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(),
			(unsigned long long)nowTick);
}

KAI_DEATH_NOTICE::CKaiDeathNotices &CKaiScriptRuntime::deathNoticesFor(uint32 instanceNumber)
{
	map<uint32, KAI_DEATH_NOTICE::CKaiDeathNotices>::iterator it = _DeathNotices.find(instanceNumber);
	if (it != _DeathNotices.end())
		return it->second;
	KAI_DEATH_NOTICE::CKaiDeathNotices &notices = _DeathNotices[instanceNumber];
	nlinfo("KAI death notice: wired for instance %u (NPC-189)",
		instanceNumber);
	return notices;
}

KAI_DEATH_NOTICE::CKaiDeathNotices *CKaiScriptRuntime::findDeathNotices(uint32 instanceNumber)
{
	map<uint32, KAI_DEATH_NOTICE::CKaiDeathNotices>::iterator it = _DeathNotices.find(instanceNumber);
	if (it == _DeathNotices.end())
		return NULL;
	return &it->second;
}

static bool deathNameContains(const string &name, const char *needle)
{
	if (needle == NULL || needle[0] == '\0')
		return false;
	const size_t needleLength = strlen(needle);
	if (needleLength == 0 || name.size() < needleLength)
		return false;
	for (size_t i = 0; i + needleLength <= name.size(); ++i)
	{
		bool match = true;
		for (size_t j = 0; j < needleLength; ++j)
		{
			char a = name[i + j];
			char b = needle[j];
			if (a >= 'A' && a <= 'Z')
				a = (char)(a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z')
				b = (char)(b - 'A' + 'a');
			if (a != b)
			{
				match = false;
				break;
			}
		}
		if (match)
			return true;
	}
	return false;
}

void CKaiScriptRuntime::sendDeathNoticeAction(CAIInstance &instance,
	const KAI_DEATH_NOTICE::SKaiDeathAction &action, double corpseX, double corpseY, uint64 nowTick)
{
	SBinding *binding = findBinding(instance.getInstanceNumber(), action.Alias);
	if (binding == NULL)
		return;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(action.Alias));
	if (npc == NULL || !npc->isSpawned() || countLivingBots(npc) == 0)
		return;
	CSpawnBot *living = KAI_RUNTIME::firstLivingBot(npc);
	if (living == NULL)
		return;
	CSpawnBotNpc *facingBot = dynamic_cast<CSpawnBotNpc*>(living);
	if (facingBot != NULL)
		facingBot->setFacing(facingBot->pos().angleTo(CAIVector(corpseX, corpseY)));

	KAI_EMOTE::EKaiEmoteSituation situation = KAI_EMOTE::GRIEF;
	const char *kind = "mourn";
	if (action.Role == KAI_DEATH_NOTICE::KAI_DEATH_ROLE_GUARD)
	{
		situation = KAI_EMOTE::ALERT;
		kind = "guard";
	}
	else if (action.Role == KAI_DEATH_NOTICE::KAI_DEATH_ROLE_REPORTER)
	{
		situation = KAI_EMOTE::ALERT;
		kind = "report";
	}
	const uint32 hash = (uint32)action.Alias * 2654435761u
		^ (uint32)action.VictimAlias * 2246822519u
		^ (uint32)action.ActionIndex * 3266489917u;
	const string *emote = KAI_EMOTE::pickEmote(situation, hash, NULL);
	if (emote != NULL && KAI_RUNTIME::sendGroupAnimationEmote(npc, *emote, "death_notice"))
		nlinfo("KAI emote: group '%s' (%u:%u) death %s '%s' victim=%u step=%u",
			binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
			kind, emote->c_str(), action.VictimAlias, action.ActionIndex);

	const char *line = NULL;
	if (action.Role == KAI_DEATH_NOTICE::KAI_DEATH_ROLE_REPORTER && action.ActionIndex == 0)
	{
		static const char *const reporterLines[] = {
			"By the gods, there is a body here! Guards, come quickly!",
			"Help! Someone has fallen! Fetch a guard!",
		};
		line = reporterLines[hash % 2u];
	}
	else if (action.Role == KAI_DEATH_NOTICE::KAI_DEATH_ROLE_GUARD)
	{
		static const char *const guardLines[] = {
			"Stand back. I will see what happened here.",
			"Keep away from the body, I will secure this place.",
		};
		if (action.ActionIndex == 0)
			line = guardLines[hash % 2u];
		else if (action.ActionIndex == 2)
			line = "No one touches the body until the chief is told.";
	}
	else if (action.ActionIndex == 1)
	{
		static const char *const mournLines[] = {
			"May the spirits guide you.",
			"Who could have done this?",
			"Rest now, friend.",
			"This is a dark day for Dyron.",
		};
		line = mournLines[hash % 4u];
	}
	if (line != NULL)
	{
		// NPC-196: the mourning beats keep their designed order: only the
		// repeat window bounds the lines of one participant.
		if (gateScriptLine(*binding, line, KAI_SPEECH::KAI_SPEECH_EPISODE_DEATH, false))
		{
			ucstring text = string(line);
			npcChatToChannelSentence(living->dataSetRow(), CChatGroup::say, text);
			nlinfo("KAI death notice: group '%s' (%u:%u) %s says '%s' victim=%u",
				binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
				KAI_DEATH_NOTICE::participantRoleName(action.Role), line, action.VictimAlias);
		}
	}
}

void CKaiScriptRuntime::triggerDeathNotice(CAIInstance &instance, uint32 victimAlias,
	double corpseX, double corpseY, uint64 nowTick)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	KAI_DEATH_NOTICE::CKaiDeathNotices &notices = deathNoticesFor(instanceNumber);
	if (!notices.canStart(victimAlias, nowTick))
		return;

	KAI_DEATH_NOTICE::SKaiDeathParams params;
	params.MournRadius = KaiDeathNoticeRadius.get() == 0
		? KAI_DEATH_NOTICE::KAI_DEATH_NOTICE_DEFAULT_RADIUS : (double)KaiDeathNoticeRadius.get();
	params.GuardRadius = KaiDeathNoticeGuardRadius.get() == 0
		? KAI_DEATH_NOTICE::KAI_DEATH_NOTICE_DEFAULT_GUARD_RADIUS : (double)KaiDeathNoticeGuardRadius.get();
	params.StandRadius = KaiDeathNoticeStandRadius.get() == 0
		? KAI_DEATH_NOTICE::KAI_DEATH_NOTICE_DEFAULT_STAND_RADIUS : (double)KaiDeathNoticeStandRadius.get();
	params.MaxMourners = KaiDeathNoticeMaxMourners.get();
	params.MinDutyGuardsRemaining = KaiDeathNoticeMinDutyGuards.get();
	params.DurationTicks = (uint64)(KaiDeathNoticeDurationSeconds.get() == 0
		? KAI_DEATH_NOTICE::KAI_DEATH_NOTICE_DEFAULT_DURATION_TICKS / 10u : KaiDeathNoticeDurationSeconds.get()) * 10;
	params.CooldownTicks = (uint64)KaiDeathNoticeCooldownSeconds.get() * 10;

	const vector<uint32> *bindingIndices = instanceBindingIndices(instanceNumber);
	if (bindingIndices == NULL)
		return;
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instanceNumber);
	KAI_GUARD_POST::CKaiGuardPosts *guards = NULL;
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instanceNumber);
	if (guardIt != _GuardPosts.end())
		guards = &guardIt->second;

	vector<KAI_DEATH_NOTICE::SKaiDeathCandidate> candidates;
	for (size_t i = 0; i < bindingIndices->size(); ++i)
	{
		SBinding &other = _Bindings[(*bindingIndices)[i]];
		if (other.GroupAlias == victimAlias)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
		if (npc == NULL || !npc->isSpawned() || npc->getSpawnObj() == NULL || countLivingBots(npc) == 0)
			continue;
		CAIVector pos;
		if (!npc->getSpawnObj()->calcCenterPos(pos))
			continue;
		KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
		if (!KAI_ROLES::roleFromName(other.Group.Role, role))
			role = KAI_ROLES::KAI_ROLE_NPC;
		const bool anchored = KAI_ROLES::isAnchoredRole(role);
		const bool chiefOrBodyguard = deathNameContains(other.GroupName, "chief")
			|| deathNameContains(other.GroupName, "bodyguard");
		const bool inFight = groupInFight(npc);
		const bool inDanger = danger != NULL && danger->inDanger(other.GroupAlias);
		const bool patrol = other.HasPatrol && other.PatrolRegistered;
		const bool deathBusy = other.DeathParticipant || notices.isParticipating(other.GroupAlias);
		const bool sceneBusy = other.Watching || other.SceneId != 0;
		const bool sleeping = groupSleeping(other);
		bool freeSlot = false;
		if (!other.Controller.hasSlot())
			freeSlot = true;
		else if (other.Controller.slot().Row != NULL)
			freeSlot = KAI_ATTRACTION::isFreeTimeActivity(other.Controller.slot().Row->Activity);
		const bool interrupted = other.Controller.isInterrupted();
		const bool guardRegistered = guards != NULL && guards->isRegistered(other.GroupAlias);
		const bool guardFighting = guards != NULL && guards->inFight(other.GroupAlias);

		KAI_DEATH_NOTICE::SKaiDeathCandidate candidate;
		candidate.Alias = other.GroupAlias;
		candidate.X = pos.x().asDouble();
		candidate.Y = pos.y().asDouble();
		candidate.Role = (uint8)role;
		candidate.FreeForMourning = !anchored && !chiefOrBodyguard && !inFight && !inDanger
			&& !patrol && !deathBusy && !sceneBusy && !sleeping && !interrupted && freeSlot;
		candidate.CanRespondAsGuard = role == KAI_ROLES::KAI_ROLE_GUARD && guardRegistered
			&& !guardFighting && !anchored && !chiefOrBodyguard && !inFight && !inDanger
			&& !patrol && !deathBusy && !sceneBusy && !sleeping && !interrupted;
		candidates.push_back(candidate);
	}

	KAI_DEATH_NOTICE::SKaiDeathPlan plan;
	if (!KAI_DEATH_NOTICE::selectDeathPlan(victimAlias, corpseX, corpseY, candidates, params, plan))
	{
		nlinfo("KAI death notice: victim %u has no eligible participant (%u candidates) tick %llu",
			victimAlias, (uint32)candidates.size(), (unsigned long long)nowTick);
		return;
	}
	if (!notices.startReaction(plan, nowTick))
	{
		nlinfo("KAI death notice: victim %u reaction not started at tick %llu",
			victimAlias, (unsigned long long)nowTick);
		return;
	}
	nlinfo("KAI death notice: victim %u corpse %.1f,%.1f reaction started at tick %llu reporter=%u guard=%u participants=%u",
		victimAlias, corpseX, corpseY, (unsigned long long)nowTick,
		plan.ReporterAlias, plan.GuardAlias, (uint32)plan.Participants.size());
	// NPC-226: a reported body is an alarm: sleeping guards leave the quarters
	// to secure the corpse while the awake participants gather.
	requestGuardWake(instance, victimAlias, corpseX, corpseY,
		KAI_GUARD_WAKE::KAI_WAKE_HOLD, nowTick, "death_notice");

	for (size_t i = 0; i < plan.Participants.size(); ++i)
	{
		const KAI_DEATH_NOTICE::SKaiDeathParticipant &participant = plan.Participants[i];
		if (!notices.isParticipating(participant.Alias))
			continue;
		SBinding *binding = findBinding(instanceNumber, participant.Alias);
		CGroupNpc *npc = binding != NULL
			? dynamic_cast<CGroupNpc*>(instance.findGroup(participant.Alias)) : NULL;
		if (binding == NULL || npc == NULL)
			continue;
		binding->DeathParticipant = true;
		if (!binding->Controller.isInterrupted())
			binding->Controller.interrupt(nowTick);
		binding->HasApplied = false;
		binding->LastRow = 0;
		binding->PendingSit = false;
		binding->PendingPosture = KAI_POSTURE_NORMAL;
		binding->BreakAway = false;
		applyMealOutfit(npc, false);
		// NPC-213: the death scene interrupts a swim slot.
		applySwimOutfit(npc, false, NLMISC::CSheetId::Unknown);
		applyJogging(*binding, npc, npc->getSpawnObj(), false, "death_notice", nowTick);
		CAILogicActionSitDownHelper::standUp(npc);
		if (binding->HasPatrol && binding->PatrolRegistered)
			stopPatrol(instance, *binding, nowTick);
		SWaypoint target(participant.TargetX, participant.TargetY);
		moveGroupTo(npc, target, 0.4);
		nlinfo("KAI death notice: group '%s' (%u:%u) %s moves to corpse ring %.1f,%.1f victim=%u",
			binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
			KAI_DEATH_NOTICE::participantRoleName(participant.Role),
			participant.TargetX, participant.TargetY, victimAlias);
	}

	const uint32 intervalSeconds = KaiDeathNoticeEmoteIntervalSeconds.get();
	const uint64 intervalTicks = intervalSeconds > 0 ? (uint64)intervalSeconds * 10u : 0;
	vector<KAI_DEATH_NOTICE::SKaiDeathAction> actions;
	notices.collectActions(nowTick, intervalTicks, 8, actions);
	for (size_t i = 0; i < actions.size(); ++i)
		sendDeathNoticeAction(instance, actions[i], corpseX, corpseY, nowTick);
}

void CKaiScriptRuntime::resumeAfterDeathNotice(CAIInstance &instance, uint32 alias, uint64 nowTick)
{
	SBinding *binding = findBinding(instance.getInstanceNumber(), alias);
	if (binding == NULL || !binding->DeathParticipant)
		return;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(alias));
	if (npc == NULL || !npc->isSpawned() || countLivingBots(npc) == 0)
	{
		binding->DeathParticipant = false;
		return;
	}
	if (groupInFight(npc))
		return; // a fight keeps the NPC; group_attack_end resumes the routine
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger != NULL && danger->inDanger(alias))
	{
		binding->DeathParticipant = false;
		return; // the danger response owns the routine resume
	}
	binding->DeathParticipant = false;
	if (binding->Controller.isInterrupted())
	{
		const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
		const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
		const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
		binding->Controller.setRyzomDay(day);
		binding->Controller.resume(minute, dayType, nowTick);
	}
	binding->HasApplied = false;
	binding->LastRow = 0;
	binding->PendingSit = false;
	binding->PendingPosture = KAI_POSTURE_NORMAL;
	binding->BreakAway = false;
	syncPatrolGate(instance, *binding, nowTick);
	applyRoutineSlot(*binding, instance, nowTick);
	nlinfo("KAI death notice: group '%s' (%u:%u) resumes routine after the death notice at tick %llu",
		binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias, (unsigned long long)nowTick);
}

void CKaiScriptRuntime::processDeathReleases(CAIInstance &instance, uint64 nowTick,
	const vector<KAI_DEATH_NOTICE::SKaiDeathRelease> &released, uint32 skippedAlias)
{
	for (size_t i = 0; i < released.size(); ++i)
	{
		const uint32 alias = released[i].Alias;
		if (alias == 0 || alias == skippedAlias || alias == released[i].VictimAlias)
			continue;
		resumeAfterDeathNotice(instance, alias, nowTick);
	}
}

void CKaiScriptRuntime::updateDeathNotices(CAIInstance &instance, uint64 nowTick)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	// NPC-218: the state must exist before the first poll. NPC-189 created it
	// lazily here when the feature was enabled and NPC-219 dropped that
	// creation together with the switch, so findDeathNotices() always returned
	// NULL, updateDeathNotices() always returned before the scan and the only
	// path that could ever create the state (triggerDeathNotice) was never
	// reached: mourning never ran on the shard. Always take the state.
	KAI_DEATH_NOTICE::CKaiDeathNotices &notices = deathNoticesFor(instanceNumber);

	const uint32 pollSeconds = KaiDeathNoticePollIntervalSeconds.get();
	const uint64 pollTicks = pollSeconds > 0 ? (uint64)pollSeconds * 10u : 1u;
	map<uint32, uint64>::iterator next = _DeathNextPollTick.find(instanceNumber);
	if (next != _DeathNextPollTick.end() && nowTick < next->second)
		return;
	_DeathNextPollTick[instanceNumber] = nowTick + pollTicks;

	vector<KAI_DEATH_NOTICE::SKaiDeathRelease> released;
	notices.update(nowTick, released);
	if (!released.empty())
		processDeathReleases(instance, nowTick, released, 0);

	const uint32 intervalSeconds = KaiDeathNoticeEmoteIntervalSeconds.get();
	const uint64 intervalTicks = intervalSeconds > 0 ? (uint64)intervalSeconds * 10u : 0;
	vector<KAI_DEATH_NOTICE::SKaiDeathAction> actions;
	notices.collectActions(nowTick, intervalTicks, 8, actions);
	for (size_t i = 0; i < actions.size(); ++i)
	{
		double corpseX = 0.0, corpseY = 0.0;
		if (notices.reactionPosition(actions[i].VictimAlias, corpseX, corpseY))
			sendDeathNoticeAction(instance, actions[i], corpseX, corpseY, nowTick);
	}

	const vector<uint32> *bindingIndices = instanceBindingIndices(instanceNumber);
	if (bindingIndices == NULL)
		return;
	for (size_t i = 0; i < bindingIndices->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindingIndices)[i]];
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		const bool spawned = npc != NULL && npc->isSpawned() && npc->getSpawnObj() != NULL;
		if (!spawned)
			continue;
		if (binding.SleepDespawned)
		{
			binding.LastLivingCount = 0;
			continue;
		}
		const uint32 alive = countLivingBots(npc);
		if (alive > 0)
		{
			if (binding.DeathNoticed)
			{
				vector<KAI_DEATH_NOTICE::SKaiDeathRelease> aliveReleased;
				notices.markAlive(binding.GroupAlias, nowTick, aliveReleased);
				processDeathReleases(instance, nowTick, aliveReleased, 0);
				binding.DeathNoticed = false;
			}
			if (binding.DeathParticipant && !notices.isParticipating(binding.GroupAlias))
				resumeAfterDeathNotice(instance, binding.GroupAlias, nowTick);
			binding.LastLivingCount = alive;
			continue;
		}
		if (binding.DeathNoticed)
		{
			binding.LastLivingCount = 0;
			continue;
		}
		if (binding.LastLivingCount == 0)
			continue;
		binding.LastLivingCount = 0;
		binding.DeathNoticed = true;
		CSpawnGroupNpc *spawn = npc->getSpawnObj();
		CAIVector pos;
		if (spawn == NULL || !spawn->calcCenterPos(pos))
		{
			nlinfo("KAI death notice: victim %u has no corpse position, skipped", binding.GroupAlias);
			continue;
		}
		triggerDeathNotice(instance, binding.GroupAlias, pos.x().asDouble(), pos.y().asDouble(), nowTick);
	}
}

void CKaiScriptRuntime::sendAttractionViewerEmote(CAIInstance &instance, SBinding &binding, bool arrival, uint64 nowTick)
{
	const uint32 interval = KaiAttractionEmoteIntervalSeconds.get();
	if (arrival)
	{
		binding.WatchingArrived = true;
		binding.ViewerEmoteCount = 0;
		binding.NextViewerEmoteTick = interval > 0 ? nowTick + (uint64)interval * 10 : 0;
	}
	else
	{
		binding.NextViewerEmoteTick = interval > 0 ? nowTick + (uint64)interval * 10 : 0;
	}
	CGroup *group = instance.findGroup(binding.GroupAlias);
	if (group == NULL || countLivingBots(group) == 0 || groupInFight(group))
		return;
	KAI_EMOTE::EKaiEmoteSituation situation = KAI_EMOTE::POINT;
	const char *kind = "point";
	if (!arrival)
	{
		const KAI_EMOTE_EVENTS::EKaiViewerReaction reaction =
			KAI_EMOTE_EVENTS::viewerReaction(binding.GroupAlias, binding.WatchingEventId, binding.ViewerEmoteCount);
		if (reaction == KAI_EMOTE_EVENTS::VIEWER_FEAR)
		{
			situation = KAI_EMOTE::FEAR;
			kind = "fear";
		}
	}
	const uint32 hash = KAI_EMOTE_EVENTS::viewerHash(binding.GroupAlias, binding.WatchingEventId, binding.ViewerEmoteCount);
	const string *emote = KAI_EMOTE::pickEmote(situation, hash, NULL);
	if (emote == NULL)
		return;
	if (!KAI_RUNTIME::sendGroupAnimationEmote(group, *emote, "attraction"))
		return;
	if (arrival)
		nlinfo("KAI emote: group '%s' (%u:%u) attraction point '%s' event=%u",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(), binding.WatchingEventId);
	else
		nlinfo("KAI emote: group '%s' (%u:%u) attraction %s '%s' event=%u",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, kind, emote->c_str(), binding.WatchingEventId);
	++binding.ViewerEmoteCount;
}

void CKaiScriptRuntime::handleFightEmote(SBinding &binding, CGroup &group, uint64 nowTick)
{
	const uint32 alive = countLivingBots(&group);
	const KAI_EMOTE_EVENTS::SFightEmoteDecision decision =
		KAI_EMOTE_EVENTS::decideFightEmotes(binding.FightKilled, binding.FightStartAlive, alive);
	const uint32 lost = binding.FightStartAlive > alive ? binding.FightStartAlive - alive : 0;
	const uint32 kills = binding.FightKills;
	if (decision.Victory)
	{
		const uint32 hash = ((uint32)binding.GroupAlias * 2654435761u ^ 0x9E3779B9u) ^ (uint32)(nowTick & 0xFFFFFFFFu);
		const string *emote = KAI_EMOTE::pickEmote(KAI_EMOTE::WIN, hash, NULL);
		if (emote != NULL && KAI_RUNTIME::sendGroupAnimationEmote(&group, *emote, "victory"))
			nlinfo("KAI emote: group '%s' (%u:%u) victory '%s' kills=%u",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(), kills);
	}
	if (decision.Grief)
	{
		const uint32 hash = (uint32)binding.GroupAlias * 2654435761u ^ (uint32)(nowTick & 0xFFFFFFFFu);
		const string *emote = KAI_EMOTE::pickEmote(KAI_EMOTE::GRIEF, hash, NULL);
		if (emote != NULL && KAI_RUNTIME::sendGroupAnimationEmote(&group, *emote, "grief"))
			nlinfo("KAI emote: group '%s' (%u:%u) grief '%s' lost=%u alive=%u",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(), lost, alive);
	}
	binding.FightKilled = false;
	binding.FightKills = 0;
	binding.FightStartAlive = 0;
}

void CKaiScriptRuntime::ensureWaypoints()
{
	if (_WaypointsLoaded)
		return;
	const string path = KaiWaypointsFile.get();
	if (path.empty())
	{
		_WaypointsLoaded = true;
		return;
	}
	string error;
	if (!loadWaypoints(path, error))
		nlwarning("KAI runtime: waypoint file rejected: %s", error.c_str());
}

const SWaypoint *CKaiScriptRuntime::findWaypoint(const string &name) const
{
	if (name.empty() || name == "-")
		return NULL;
	map<string, SWaypoint>::const_iterator it = _Waypoints.find(name);
	if (it == _Waypoints.end())
		return NULL;
	return &it->second;
}

void CKaiScriptRuntime::buildSeatRings()
{
	_SeatRings.clear();
	const std::map<std::string, std::vector<uint32> > rings = KAI_SEAT::buildSeatRings(_WaypointOrder);
	for (std::map<std::string, std::vector<uint32> >::const_iterator it = rings.begin(); it != rings.end(); ++it)
	{
		map<string, SWaypoint>::const_iterator fire = _Waypoints.find(it->first);
		if (fire == _Waypoints.end())
			continue;
		SSeatRing ring;
		ring.FireX = fire->second.X;
		ring.FireY = fire->second.Y;
		// waypoint ids are 1-based positions in the file order
		for (size_t i = 0; i < _WaypointOrder.size(); ++i)
		{
			if (_WaypointOrder[i] == it->first)
			{
				ring.FireWaypointId = (uint32)(i + 1);
				break;
			}
		}
		uint32 maxNum = 0;
		for (size_t i = 0; i < it->second.size(); ++i)
			if (it->second[i] > maxNum)
				maxNum = it->second[i];
		ring.SeatWaypointId.resize((size_t)maxNum + 1, 0);
		for (size_t i = 0; i < it->second.size(); ++i)
		{
			const uint32 num = it->second[i];
			const string seatName = it->first + "_seat_" + toString(num);
			if (_Waypoints.find(seatName) == _Waypoints.end())
				continue;
			for (size_t j = 0; j < _WaypointOrder.size(); ++j)
			{
				if (_WaypointOrder[j] == seatName)
				{
					ring.SeatWaypointId[(size_t)num] = (uint32)(j + 1);
					break;
				}
			}
			ring.SeatNums.push_back(num);
		}
		if (ring.SeatNums.empty() || ring.FireWaypointId == 0)
			continue;
		_SeatRings[it->first] = ring;
		nlinfo("KAI seats: fire '%s' has %u seat waypoints", it->first.c_str(), (uint32)ring.SeatNums.size());
	}
}

const SSeatRing *CKaiScriptRuntime::findSeatRing(const string &fireName) const
{
	map<string, SSeatRing>::const_iterator it = _SeatRings.find(fireName);
	if (it == _SeatRings.end())
		return NULL;
	return &it->second;
}

void CKaiScriptRuntime::releaseSeat(SBinding &binding, uint64 nowTick)
{
	if (binding.HasSeat)
	{
		_SeatSpots.release(binding.SeatCellId, binding.SeatNum, binding.GroupAlias, nowTick, 0);
		binding.HasSeat = false;
		binding.SeatCellId = 0;
		binding.SeatNum = 0;
	}
	binding.HasSeatFire = false;
}

void CKaiScriptRuntime::clear()
{
	_HotReload.clear();
	_SceneInstances.clear();
	_SceneDefs.clear();
	_ScenesLoaded = false;
	_InstanceBindings.clear();
	_BindingIndex.clear();
	_Bindings.clear();
	_FreeBindingIndices.clear(); // AUDIT-154: the freed indices belong to them
	clearStableBindings();
	_Waypoints.clear();
	_WaypointOrder.clear();
	_WaypointsLoaded = false;
	_SeatRings.clear(); // NPC-214: seat rings follow the waypoint table
	_SeatSpots = KAI_FREEPOINT::CKaiFreepoints(); // NPC-214: drop seat leases
	_RoadCounters = SKaiRoadCounters();
	_Budget.clearAll(); // drop any pending budget entries (NPC-58b)
	_PatrolInstances.clear();
	_PatrolAssignments.clear();
	_PatrolAssignmentsLoaded = false;
	_WorldStateLogged = false;
	_Reactions.clear();
	_GuardPosts.clear();
	_ReliefStates.clear();
	_EventChains.clear();
	_ChainDefs.clear();
	_ChainsLoaded = false;
	_GatheringsLogged = false;
	_DeathNotices.clear();
	_DeathNextPollTick.clear();
	_GuardWakes.clear();
	_Dangers.clear();
	_FightAwarenessNextScanTick.clear();
	_DangerRefugeTable = KAI_DANGER::CKaiRefugeTable();
	_DangerLoaded = false;
	_DangerLogged = false;
	_Relations.clear();
	_RelationsLoaded = false;
	_LastGossipExchangeTick.clear();
	_HostileEmoteTicks.clear();
	_TauntWitnessTicks.clear();
	_CombatAttackers.clear(); // NPC-208: drop the combat report memory
	_SpeechThrottle.clear(); // NPC-196: drop the script speech memory of all groups
}

void CKaiScriptRuntime::loadGossip(SBinding &binding)
{
	CAIScriptDataManager *data = CAIScriptDataManager::getInstance();
	const string key = gossipKey(binding.InstanceNumber, binding.GroupAlias);
	const string saved = data != NULL ? data->getVar_s(key) : string();
	if (saved.empty())
	{
		nlinfo("KAI gossip: group '%s' (%u:%u) no saved digest, entries=0 (NPC-67b)",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias);
		return;
	}
	if (decodeGossip(binding.Gossip, saved))
	{
		nlinfo("KAI gossip: group '%s' (%u:%u) loaded digest entries=%u (NPC-67b)",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
			binding.Gossip.entryCount());
		return;
	}
	binding.Gossip.clear();
	nlwarning("KAI gossip: group '%s' (%u:%u) saved digest rejected, starting empty",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias);
}

void CKaiScriptRuntime::saveGossip(const SBinding &binding) const
{
	CAIScriptDataManager *data = CAIScriptDataManager::getInstance();
	if (data == NULL)
		return;
	data->setVar(gossipKey(binding.InstanceNumber, binding.GroupAlias), encodeGossip(binding.Gossip));
}

// NPC-241: spoken gossip lines. The pool is read once from KaiGossipSpeechFile
// and shared by all instances; an empty file leaves the lines off. Only say
// and shout rows are used, so no phrase rows are registered: the lines go out
// as plain chat sentences and survive an IOS restart.
static KAI_AMBIENT::SKaiAmbientPool _GossipSpeechPool;
static bool _GossipSpeechPoolLoaded = false;

static const KAI_AMBIENT::SKaiAmbientPool &gossipSpeechPool()
{
	if (!_GossipSpeechPoolLoaded)
	{
		_GossipSpeechPoolLoaded = true;
		const string file = KaiGossipSpeechFile.get();
		if (!file.empty())
		{
			string error;
			if (KAI_AMBIENT::loadPoolFile(file, _GossipSpeechPool, error))
				nlinfo("KAI gossip: speech pool '%s' loaded, %u entries", file.c_str(), (uint32)_GossipSpeechPool.entryCount());
			else
				nlwarning("KAI gossip: speech pool not loaded - %s", error.c_str());
		}
	}
	return _GossipSpeechPool;
}

// NPC-241: last spoken phrase per group, so a group does not repeat its own
// line on the next exchange. GroupAlias is globally unique.
static map<uint32, string> _GossipSpeechLastPhrase;

void CKaiScriptRuntime::exchangeGossip(SBinding &a, SBinding &b, CGroup *aGroup, CGroup *bGroup, uint64 nowTick)
{
	// Relations wiring (NPC-102b): a friend pair re-sorts the rumors by
	// strength; every other pair keeps the digest order (empty table too).
	ensureRelationsLoaded();
	GRelationsInstanceContext = a.InstanceNumber;
	const vector<KAI_GOSSIP::SGossipEntry> rumorsFromA = _Relations.rumorsForPartner(a.Gossip, a.GroupAlias, b.GroupAlias, nowTick, &CKaiScriptRuntime::relationGroupName);
	const vector<KAI_GOSSIP::SGossipEntry> rumorsFromB = _Relations.rumorsForPartner(b.Gossip, b.GroupAlias, a.GroupAlias, nowTick, &CKaiScriptRuntime::relationGroupName);
	GRelationsInstanceContext = 0;
	const uint32 appliedToB = b.Gossip.applyRumors(rumorsFromA, nowTick);
	const uint32 appliedToA = a.Gossip.applyRumors(rumorsFromB, nowTick);
	if (appliedToB != 0)
		saveGossip(b);
	if (appliedToA != 0)
		saveGossip(a);
	if (rumorsFromA.empty() && rumorsFromB.empty() && appliedToA == 0 && appliedToB == 0)
		return;
	// AUDIT-144 OPT-E / R4: two gossiping NPCs carry rumors on every exchange
	// interval, so this line is per pair per interval; the interesting case
	// (something new was heard) is already visible through the reaction logs.
	nldebug("KAI gossip: pair chat group '%s' (%u:%u) <-> group '%s' (%u:%u) A->B rumors=%u heard=%u B->A rumors=%u heard=%u",
		a.GroupName.c_str(), a.InstanceNumber, a.GroupAlias,
		b.GroupName.c_str(), b.InstanceNumber, b.GroupAlias,
		(uint32)rumorsFromA.size(), appliedToB, (uint32)rumorsFromB.size(), appliedToA);
	speakGossipExchange(a, b, aGroup, bGroup, nowTick);
}

// NPC-241: one short rumor line per pair exchange, audible in game chat. One
// speaker picked by chance and a coin flip; silence while a side fights or
// sleeps (updateGossip already keeps interrupted, scene-playing and danger-
// owned groups out of the pair, the fight profile check covers the rest);
// the line rides the shared KaiSpeech* throttle gate, so it cannot spam a
// channel or duplicate a scene or ambient line of the same group.
void CKaiScriptRuntime::speakGossipExchange(SBinding &a, SBinding &b, CGroup *aGroup, CGroup *bGroup, uint64 nowRyzomTick)
{
	const uint32 chance = KaiGossipSpeechChance.get();
	if (chance == 0)
		return;
	const KAI_AMBIENT::SKaiAmbientPool &pool = gossipSpeechPool();
	if (pool.entryCount() == 0)
		return;
	const bool aMuted = groupSleeping(a) || (aGroup && groupInFight(aGroup));
	const bool bMuted = groupSleeping(b) || (bGroup && groupInFight(bGroup));
	const sint32 speaker = KAI_GOSSIP::pickGossipSpeechSpeaker(chance, CAIS::rand32(100),
		CAIS::rand32(2), aMuted, bMuted);
	if (speaker < 0)
		return;
	SBinding &talker = (speaker == 0) ? a : b;
	CSpawnBot *bot = KAI_RUNTIME::firstLivingBot(speaker == 0 ? aGroup : bGroup);
	if (bot == NULL)
		return;
	const uint32 ryzomDay = KAI_SCHEDULE::ryzomDayOfTick(nowRyzomTick);
	KAI_AMBIENT::SKaiAmbientContext context;
	context.MinuteOfDay = KAI_SCHEDULE::ryzomMinuteOfTick(nowRyzomTick);
	context.DayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(ryzomDay);
	context.Season = KAI_AMBIENT::seasonOfRyzomDay(ryzomDay);
	context.Role = talker.Group.Role;
	map<uint32, string>::iterator lastIt = _GossipSpeechLastPhrase.find(talker.GroupAlias);
	const string *lastPhrase = (lastIt != _GossipSpeechLastPhrase.end() && !lastIt->second.empty())
		? &lastIt->second : NULL;
	const KAI_AMBIENT::SAmbientEntry *entry = KAI_AMBIENT::pickEntry(pool, KAI_SCHEDULE::KAI_ACT_CHAT,
		context, lastPhrase, CAIS::rand32((uint32)pool.entryCount()));
	if (entry == NULL)
		return;
	// A gated line records nothing: no phrase memory, no channel output.
	if (!gateScriptLine(talker, KAI_AMBIENT::speechLineKey(*entry),
		KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL, true))
		return;
	const CChatGroup::TGroupType groupType = (entry->Mode == KAI_AMBIENT::KAI_AMB_SHOUT)
		? CChatGroup::shout : CChatGroup::say;
	ucstring sentence;
	sentence.fromUtf8(entry->Txt);
	npcChatToChannelSentence(bot->dataSetRow(), groupType, sentence);
	_GossipSpeechLastPhrase[talker.GroupAlias] = entry->PhraseId;
	nlinfo("KAI gossip: instance %u group '%s' (%u) said '%s'", talker.InstanceNumber,
		talker.GroupName.c_str(), talker.GroupAlias, entry->PhraseId.c_str());
}

void CKaiScriptRuntime::updateGossip(CAIInstance &instance, uint64 nowRyzomTick)
{
	const uint32 intervalSeconds = KaiGossipExchangeIntervalSeconds.get();
	const uint32 radiusMetres = KaiGossipExchangeRadius.get();
	if (intervalSeconds == 0 || radiusMetres == 0)
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint64 intervalTicks = (uint64)intervalSeconds * 10;
	map<uint32, uint64>::iterator last = _LastGossipExchangeTick.find(instanceNumber);
	if (last != _LastGossipExchangeTick.end() && nowRyzomTick < last->second + intervalTicks)
		return;
	_LastGossipExchangeTick[instanceNumber] = nowRyzomTick;

	struct SChatNpc
	{
		uint32 BindingIndex;
		double X;
		double Y;
		CGroupNpc *Group;
		SChatNpc() : BindingIndex(0), X(0.0), Y(0.0), Group(NULL) {}
	};
	vector<SChatNpc> chatNpcs;
	const vector<uint32> *bindingIndices = instanceBindingIndices(instanceNumber);
	if (bindingIndices == NULL)
		return;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		const uint32 bindingIndex = (*bindingIndices)[bi];
		SBinding &binding = _Bindings[bindingIndex];
		if (binding.Watching || binding.SceneId != 0 || !binding.Controller.hasSlot() || binding.Controller.isInterrupted())
			continue;
		const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
		if (row == NULL || row->Activity != KAI_SCHEDULE::KAI_ACT_CHAT)
			continue;
		CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		if (group == NULL)
			continue;
		CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
		if (spawnGroup == NULL)
			continue;
		CAIVector pos;
		if (!spawnGroup->calcCenterPos(pos))
			continue;
		SChatNpc npc;
		npc.BindingIndex = bindingIndex;
		npc.X = pos.x().asDouble();
		npc.Y = pos.y().asDouble();
		npc.Group = group;
		chatNpcs.push_back(npc);
	}

	const double radius = (double)radiusMetres;
	const double radiusSq = radius * radius;
	for (size_t i = 0; i + 1 < chatNpcs.size(); ++i)
	{
		for (size_t j = i + 1; j < chatNpcs.size(); ++j)
		{
			const double dx = chatNpcs[i].X - chatNpcs[j].X;
			const double dy = chatNpcs[i].Y - chatNpcs[j].Y;
			if (dx * dx + dy * dy > radiusSq)
				continue;
			exchangeGossip(_Bindings[chatNpcs[i].BindingIndex], _Bindings[chatNpcs[j].BindingIndex],
				chatNpcs[i].Group, chatNpcs[j].Group, nowRyzomTick);
		}
	}
}

namespace
{
	void wanderGroupTo(CSpawnGroupNpc *spawnGroup, const SWaypoint &spot, double radiusMetres,
		bool hold = false, uint32 holdTicks = 0)
	{
		if (!spawnGroup)
			return;
		CSmartPtr<CNpcZonePlaceNoPrim> destination = new CNpcZonePlaceNoPrim();
		destination->setPosAndRadius(AITYPES::vp_auto, CAIPos(CAIVector(spot.X, spot.Y), 0, 0),
			(uint32)(radiusMetres * 1000.0));
		CGrpProfileWanderNoPrim *profile = new CGrpProfileWanderNoPrim(spawnGroup, destination);
		profile->setHold(hold, holdTicks);
		spawnGroup->movingProfile().setAIProfile(profile);
	}

	CNpcZone *zoneForWaypointId(CAIInstance *instance, NLMISC::TStringId zoneId)
	{
		if (instance == NULL || zoneId == NULL)
			return NULL;
		CAIInstance::TZoneList::const_iterator it = instance->zoneList.find(zoneId);
		if (it == instance->zoneList.end() || !it->second)
			return NULL;
		return it->second;
	}

	CNpcZone *zoneAtGroupPosition(CAIInstance *instance, CSpawnGroupNpc *spawnGroup)
	{
		if (instance == NULL || spawnGroup == NULL)
			return NULL;
		CAIVector pos;
		if (!spawnGroup->calcCenterPos(pos))
			return NULL;
		CContinent *continent = instance->locateContinentForPos(pos);
		if (continent == NULL)
			return NULL;
		return continent->findNpcZone(pos);
	}

	bool pathExistsBetween(CNpcZone const *startZone, CNpcZone const *endZone)
	{
		std::vector<NLMISC::CSmartPtr<CRoad> > path;
		if (!::pathFind(startZone, endZone, AITYPES::CPropertySet(), path, false))
			::pathFind(startZone, endZone, AITYPES::CPropertySet(), path);
		return !path.empty();
	}
}

// Saved script variables (NPC-109). The live copy is the group logic variable
// the handler bytecode reads and writes on the state instance; the persistent
// copy lives in the variable set KAI_SCRIPT::KAI_SAVED_VAR_SET of the
// CAIScriptDataManager, under the key KAI_SCRIPT::savedVarKey.

void CKaiScriptRuntime::initSavedVars(SBinding &binding, CStateInstance *stateInstance)
{
	binding.SavedVarStates.clear();
	if (binding.Group.SavedVars.empty())
	{
		// A script edit can drop every declaration; the store must not keep the
		// values of the old script version.
		dropSavedVars(binding);
		return;
	}
	CAIScriptDataManager *data = CAIScriptDataManager::getInstance();
	if (data == NULL || stateInstance == NULL)
		return;
	uint32 reloaded = 0;
	for (size_t i = 0; i < binding.Group.SavedVars.size(); ++i)
	{
		const KAI_SCRIPT::SKaiSavedVar &decl = binding.Group.SavedVars[i];
		const bool isText = (decl.Type == KAI_SCRIPT::EValueType::Str);
		const string key = KAI_SCRIPT::savedVarKey(binding.InstanceNumber, binding.GroupAlias, decl.Name);
		double number = 0;
		string text;
		const string stored = data->getVar_s(key);
		if (KAI_SCRIPT::decodeSavedVarValue(stored, decl.Type, number, text))
			++reloaded; // the group ran this script before: keep the stored value
		else
		{
			number = decl.Num;
			text = decl.Str;
		}
		SBinding::SSavedVarState state;
		state.Id = CStringMapper::map(decl.Name);
		state.Key = key;
		state.Stored = KAI_SCRIPT::encodeSavedVarValue(decl.Type, number, text);
		if (isText)
			stateInstance->setStrLogicVar(state.Id, text);
		else
			stateInstance->setLogicVar(state.Id, (float)number);
		if (state.Stored != stored)
			data->setVar(key, state.Stored);
		binding.SavedVarStates.push_back(state);
	}
	dropSavedVars(binding);
	nlinfo("KAI saved vars: group '%s' (%u:%u) seeded %u saved variables, %u from the store (NPC-109)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		(uint32)binding.SavedVarStates.size(), reloaded);
}

void CKaiScriptRuntime::syncSavedVars(SBinding &binding, CStateInstance *stateInstance)
{
	if (binding.SavedVarStates.empty() || stateInstance == NULL)
		return;
	CAIScriptDataManager *data = CAIScriptDataManager::getInstance();
	if (data == NULL)
		return;
	for (size_t i = 0; i < binding.SavedVarStates.size(); ++i)
	{
		SBinding::SSavedVarState &state = binding.SavedVarStates[i];
		const KAI_SCRIPT::SKaiSavedVar &decl = binding.Group.SavedVars[i];
		string encoded;
		if (decl.Type == KAI_SCRIPT::EValueType::Str)
			encoded = KAI_SCRIPT::encodeSavedVarValue(decl.Type, 0, stateInstance->getStrLogicVar(state.Id));
		else
			encoded = KAI_SCRIPT::encodeSavedVarValue(decl.Type, (double)stateInstance->getLogicVar(state.Id), string());
		if (encoded == state.Stored)
			continue; // no handler wrote this variable since the last sync
		state.Stored = encoded;
		data->setVar(state.Key, encoded);
	}
}

void CKaiScriptRuntime::dropSavedVars(const SBinding &binding)
{
	CAIScriptDataManager *data = CAIScriptDataManager::getInstance();
	if (data == NULL)
		return;
	const TVariableSets &sets = data->getPersistentVariables().getVariableSet();
	TVariableSets::const_iterator itSet = sets.find(string(KAI_SCRIPT::KAI_SAVED_VAR_SET));
	if (itSet == sets.end())
		return;
	const string prefix = KAI_SCRIPT::savedVarScopePrefix(binding.InstanceNumber, binding.GroupAlias);
	vector<string> stale;
	for (TVariables::const_iterator it = itSet->second.Variables.begin(); it != itSet->second.Variables.end(); ++it)
	{
		if (it->first.size() <= prefix.size() || it->first.compare(0, prefix.size(), prefix) != 0)
			continue;
		bool declared = false;
		for (size_t i = 0; i < binding.Group.SavedVars.size(); ++i)
		{
			if (it->first == prefix + binding.Group.SavedVars[i].Name)
			{
				declared = true;
				break;
			}
		}
		if (!declared)
			stale.push_back(it->first);
	}
	// collected first: deleteVar changes the set being scanned
	for (size_t i = 0; i < stale.size(); ++i)
	{
		data->deleteVar(string(KAI_SCRIPT::KAI_SAVED_VAR_SET) + ":" + stale[i]);
		nlinfo("KAI saved vars: group '%s' (%u:%u) dropped '%s' the script no longer declares (NPC-109)",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, stale[i].c_str());
	}
}

void CKaiScriptRuntime::moveGroupTo(CGroupNpc *group, const SWaypoint &spot, double radiusMetres,
	bool hold, uint32 holdTicks)
{
	if (!group)
		return;
	CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
	if (!spawnGroup)
		return;

	CAIInstance *instance = group->getAIInstance();
	SBinding *binding = instance != NULL ? findBinding(instance->getInstanceNumber(), group->getAlias()) : NULL;
	if (binding != NULL)
	{
		binding->HasRoadContinuation = false;
		binding->RoadContinuationActive = false;
		// NPC-237: any new move drops a pending arrival facing; only
		// applyActivity sets it, so other moves keep their facings.
		binding->HasArrivalFace = false;
	}

	// NPC-237: a waypoint with a min/max arrival radius (the optional radii
	// columns of the table) sends the group to a hashed ring spot around it: no arrival
	// lands nearer to the waypoint than MinRadius nor farther than
	// MaxRadius. The spot is stable per (alias, Ryzom day, waypoint), so a
	// re-applied slot returns the group to the same spot and different
	// groups at one waypoint stand at different spots. Without ring
	// columns the move is exactly as before.
	SWaypoint arrival = spot;
	double arrivalRadius = radiusMetres;
	kaiWaypointArrivalSpot(spot, radiusMetres, group->getAlias(),
		KAI_SCHEDULE::ryzomDayOfTick(currentRyzomTick()), arrival, arrivalRadius);

	CNpcZone *startZone = zoneAtGroupPosition(instance, spawnGroup);
	if (startZone == NULL && binding != NULL && instance != NULL)
		startZone = zoneForWaypointId(instance, binding->LastWaypointZone);
	CNpcZone *endZone = zoneForWaypointId(instance, spot.ZoneId);
	if (binding != NULL && spot.ZoneId != NULL)
		binding->LastWaypointZone = spot.ZoneId;

	bool pathNonEmpty = false;
	if (startZone != NULL && endZone != NULL && startZone != endZone)
		pathNonEmpty = pathExistsBetween(startZone, endZone);
	const KAI_ROADS::EKaiRoadMoveDecision decision = KAI_ROADS::chooseRoadMove(
		startZone != NULL, endZone != NULL,
		startZone != NULL && startZone == endZone, pathNonEmpty);
	if (decision == KAI_ROADS::KAI_ROAD_MOVE_FOLLOW_PATH && binding != NULL)
	{
		spawnGroup->movingProfile().setAIProfile(
			new CGrpProfileDynFollowPath(spawnGroup, startZone, endZone, AITYPES::CPropertySet()));
		binding->HasRoadContinuation = true;
		binding->RoadContinuationActive = false;
		binding->RoadTarget = arrival;
		binding->RoadRadius = arrivalRadius;
		binding->RoadHold = hold;
		binding->RoadHoldTicks = holdTicks;
		++_RoadCounters.Routed;
		KAI_STAT::CKaiStat::roadRouted();
		return;
	}
	if (decision == KAI_ROADS::KAI_ROAD_MOVE_WANDER_NO_PATH)
	{
		++_RoadCounters.NoPath;
		KAI_STAT::CKaiStat::roadNoPath();
	}
	else if (decision == KAI_ROADS::KAI_ROAD_MOVE_WANDER_NO_ZONE)
	{
		++_RoadCounters.NoZone;
		KAI_STAT::CKaiStat::roadNoZone();
	}

	wanderGroupTo(spawnGroup, arrival, arrivalRadius, hold, holdTicks);
}

void CKaiScriptRuntime::applyGuardOutfit(SBinding &binding, CGroupNpc *npc, bool hasSlot,
	uint8 activity, bool forcedDuty)
{
	// NPC-186: duty outfit swap for a guard with an `offduty` look sheet.
	// NPC-244: the guard chief is a rite giver (role giver) with a guard look,
	// so givers may carry the property too.
	// Only the mirror look is written, so a respawn or reload needs no reset:
	// the spawn already writes the armor look (CBot::finalizeSpawn), and a
	// slotless gap resolves to armor too.
	if (npc == NULL)
		return;
	if ((binding.Group.Role != "guard" && binding.Group.Role != "giver") || !binding.Group.HasOffDuty)
		return;
	const KAI_OUTFIT::EKaiOutfit outfit = KAI_OUTFIT::outfitForSlot(activity, hasSlot, forcedDuty);
	applyGuardGroupOutfit(npc, binding.Group.OffDutySheet, outfit);
}

bool CKaiScriptRuntime::applyActivity(SBinding &binding, CAIInstance &instance, uint64 nowTick, bool breakAway)
{
	if (!binding.Controller.hasSlot())
		return false;
	const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
	if (!row)
		return false;

	CGroup *groupBase = instance.findGroup(binding.GroupAlias);
	CGroupNpc *group = dynamic_cast<CGroupNpc*>(groupBase);
	if (!group)
	{
		nlwarning("KAI runtime: group %u not found in instance %u", binding.GroupAlias, binding.InstanceNumber);
		return false;
	}
	CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
	if (!spawnGroup)
	{
		nlinfo("KAI runtime: group '%s' (%u:%u) is not spawned yet; routine slot deferred to group_spawned",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias);
		return false;
	}

	// A new routine decision always starts from the normal outfit; the meal
	// outfit is applied again when the NPC sits down for an eat slot.
	applyMealOutfit(group, false);
	// NPC-213: a new slot ends a swim; the swim look is applied on arrival.
	applySwimOutfit(group, false, NLMISC::CSheetId::Unknown);
	// NPC-186: the duty outfit swap follows the slot this move serves.
	applyGuardOutfit(binding, group, true, row->Activity, false);

	const string &waypointName = binding.Group.Schedule.waypointName(row->Waypoint);
	const SWaypoint *waypoint = findWaypoint(waypointName);
	if (!waypointName.empty() && waypointName != "-" && waypoint == NULL)
	{
		nlwarning("KAI runtime: group '%s' routine waypoint '%s' not found in the waypoint table",
			binding.GroupName.c_str(), waypointName.c_str());
		applyJogging(binding, group, spawnGroup, false, "no_waypoint", nowTick);
		return false;
	}

	const bool eat = (row->Activity == KAI_SCHEDULE::KAI_ACT_EAT);
	const EKaiRoutinePosture sleepPosture = kaiSleepPostureFromSetting(KaiSleepPose.get());
	EKaiRoutinePosture posture = kaiRoutinePosture(row->Activity, sleepPosture);
	if (row->HasPosture)
		posture = kaiRoutinePostureFromSlot(row->Posture);
	const bool sit = (posture != KAI_POSTURE_NORMAL);
	binding.PendingSit = sit;
	binding.PendingPosture = posture;

	// NPC-250: a free-time wander/look row rolls for a jog day; a row option
	// overrides the default chance. Seated rows walk normally.
	bool jog = false;
	const bool jogActivity = (row->Activity == KAI_SCHEDULE::KAI_ACT_WANDER
		|| row->Activity == KAI_SCHEDULE::KAI_ACT_LOOK);
	if (!sit && waypoint != NULL && jogActivity)
	{
		const uint32 defaultPercent = std::min<uint32>(100u, KaiJogChancePercent.get());
		const float chance = row->HasJog ? row->JogProbability : (float)defaultPercent / 100.0f;
		const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
		const uint16 rowIndex = (uint16)(binding.Controller.slot().RowIndex & 0xFFFFu);
		jog = KAI_SCHEDULE::kaiJogRoll(binding.GroupAlias, day, rowIndex, chance);
	}
	applyJogging(binding, group, spawnGroup, jog, "free_time", nowTick);

	// stand up before walking or changing activity
	CAILogicActionSitDownHelper::standUp(group);

	// NPC-214: the sit slot that is being replaced leaves its seat
	releaseSeat(binding, nowTick);

	if (waypoint != NULL)
	{
		SWaypoint target = *waypoint;
		if (breakAway)
		{
			// a short step away from the post, KAI_ROLES break plan; the
			// offset spot is computed from the post itself, the post's
			// arrival ring must not shift the group further (NPC-237)
			target.X += 3.0;
			target.Y += 3.0;
			target.MinRadius = 0.0;
			target.MaxRadius = 0.0;
		}
		// NPC-214: a sit slot that names a fire waypoint seats the group on
		// that fire's seat ring instead of on the fire itself. One seat is
		// claimed per group (freepoint lease, renewed on every slot change);
		// a full ring uses the deterministic overflow circle. Facing towards
		// the fire is applied when the group arrives.
		if (sit && !breakAway)
		{
			const SSeatRing *ring = findSeatRing(waypointName);
			if (ring != NULL)
			{
				const uint32 cellId = binding.InstanceNumber * 65536u + ring->FireWaypointId;
				const uint32 leaseTicks = KAI_SEAT::seatLeaseTicks(row->To, 0, 0, KAI_SCHEDULE::KAI_TICKS_PER_MINUTE);
				uint32 seatNum = 0;
				binding.HasSeatFire = true;
				binding.SeatFireX = ring->FireX;
				binding.SeatFireY = ring->FireY;
				if (KAI_SEAT::pickSeat(ring->SeatNums, cellId, binding.GroupAlias, nowTick, leaseTicks, _SeatSpots, seatNum))
				{
					const SWaypoint *seat = findWaypoint(waypointName + "_seat_" + toString(seatNum));
					if (seat != NULL)
					{
						// the seat row only carries the spot and its own arrival
						// radii (0 in the shipped table: the seat geometry
						// already places it around the fire, NPC-237); the target
						// keeps the zone of the fire it belongs to
						target.X = seat->X;
						target.Y = seat->Y;
						target.MinRadius = seat->MinRadius;
						target.MaxRadius = seat->MaxRadius;
						binding.HasSeat = true;
						binding.SeatCellId = cellId;
						binding.SeatNum = seatNum;
						nlinfo("KAI seats: group '%s' (%u:%u) sits at seat %u of fire '%s'",
							group->getName().c_str(), binding.InstanceNumber, binding.GroupAlias,
							seatNum, waypointName.c_str());
					}
				}
				else
				{
					double fx = 0.0;
					double fy = 0.0;
					KAI_SEAT::fallbackSeatPoint(ring->FireX, ring->FireY, KAI_SEAT::KAI_SEAT_FALLBACK_RADIUS,
						binding.GroupAlias, fx, fy);
					target.X = fx;
					target.Y = fy;
					// NPC-237: the overflow spot is the deterministic
					// placement around the fire, no further ring shift
					target.MinRadius = 0.0;
					target.MaxRadius = 0.0;
					nlinfo("KAI seats: seat ring of fire '%s' is full, group '%s' (%u:%u) sits on the overflow spot",
						waypointName.c_str(), group->getName().c_str(), binding.InstanceNumber, binding.GroupAlias);
				}
			}
		}
		const bool hold = (row->Activity != KAI_SCHEDULE::KAI_ACT_WANDER);
		// The wait is configured in seconds and the profile takes ticks: multiply
		// in 64 bit so a large configured value cannot wrap the uint32 tick count.
		const uint32 holdTicks = (uint32)std::min<uint64>((uint64)KaiHoldPositionWaitSeconds.get() * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND, 0xFFFFFFFFu);
		const double radius = (row->Activity == KAI_SCHEDULE::KAI_ACT_WANDER) ? 8.0 : (hold ? 0.5 : 1.0);
		moveGroupTo(group, target, radius, hold, holdTicks);
		// NPC-237: sit and look rows turn to face the waypoint centre on
		// arrival (table, bench, fire, POI). Seat-ring sitters keep the
		// NPC-214 facing towards the fire; sleeping groups and break-away
		// steps keep their existing behaviour.
		const bool faceArrival = (row->Activity == KAI_SCHEDULE::KAI_ACT_LOOK)
			|| (sit && row->Activity != KAI_SCHEDULE::KAI_ACT_SLEEP);
		if (faceArrival && !breakAway && !binding.HasSeatFire)
		{
			binding.HasArrivalFace = true;
			binding.ArrivalFaceX = waypoint->X;
			binding.ArrivalFaceY = waypoint->Y;
		}
		if (waypointName == binding.Group.Post && !breakAway)
			binding.BreakAway = false;
	}
	else
	{
		spawnGroup->movingProfile().setAIProfile(new CGrpProfileIdle(spawnGroup));
		if (sit)
		{
			applyRoutinePosture(group, posture);
			binding.PendingSit = false;
			if (eat)
				applyMealOutfit(group, true);
		}
	}

	return true;
}

bool CKaiScriptRuntime::sleepDespawnAllowed(const SBinding &binding, CGroup *group,
	KAI_DANGER::CKaiDangerResponses *danger) const
{
	if (binding.SleepDespawned || group == NULL)
		return false;
	if (!binding.Controller.hasSlot() || binding.Controller.slot().Row == NULL)
		return false;
	const bool busy = binding.Watching || binding.SceneId != 0
		|| binding.DeathParticipant || binding.DeathNoticed
		|| binding.GuardResponding || binding.GuardResponseResumePending
		|| binding.GuardWakePending || binding.GuardWakeSourceAlias != 0
		|| binding.PatrolRegistered || binding.PatrolPaused;
	const bool interrupted = binding.Controller.isInterrupted()
		|| (danger != NULL && danger->inDanger(binding.GroupAlias));
	return kaiSleepDespawnAllowed(binding.Controller.hasSlot(),
		binding.Controller.slot().Row->Activity, interrupted, busy, groupInFight(group));
}

void CKaiScriptRuntime::despawnSleepGroup(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
	if (npc == NULL || spawnGroup == NULL || countLivingBots(npc) == 0)
		return;
	uint32 saved = 0;
	bool invalid = false;
	bool fresh = false;
	for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
	{
		CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
		if (botNpc == NULL || !botNpc->isSpawned())
			continue;
		CSpawnBot *spawnBot = botNpc->getSpawnObj();
		if (spawnBot == NULL || !spawnBot->wpos().isValid() || !KAI_RUNTIME::isLivingBot(spawnBot))
		{
			invalid = true;
			break;
		}
		if (TheDataset.getOnlineTimestamp(spawnBot->dataSetRow()) >= CTickEventHandler::getGameCycle())
		{
			fresh = true;
			break;
		}
		botNpc->setSleepRespawnPos(spawnBot->wpos(), spawnBot->theta());
		++saved;
	}
	if (fresh)
	{
		for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
		{
			CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
			if (botNpc != NULL)
				botNpc->clearSleepRespawnPos();
		}
		nlinfo("KAI routine: group '%s' (%u:%u) sleep despawn deferred, bots spawned this tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick);
		return;
	}
	if (invalid || saved == 0)
	{
		for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
		{
			CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
			if (botNpc != NULL)
				botNpc->clearSleepRespawnPos();
		}
		nlwarning("KAI routine: group '%s' (%u:%u) sleep despawn skipped, no valid position for all bots tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick);
		return;
	}
	CAIVector center;
	if (!spawnGroup->calcCenterPos(center))
	{
		for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
		{
			CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
			if (botNpc != NULL)
				botNpc->clearSleepRespawnPos();
		}
		return;
	}
	binding.SleepDespawned = true;
	binding.SleepWakePending = false;
	binding.SleepWakeNextRetryTick = 0;
	binding.SleepWakeAttempts = 0;
	binding.SleepWakeWarned = false;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.HasApplied = false;
	binding.LastRow = 0;
	nlinfo("KAI routine: group '%s' (%u:%u) enters apartment sleep at %.1f,%.1f and despawns %u bots tick %llu",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		center.x().asDouble(), center.y().asDouble(), saved, (unsigned long long)nowTick);
	spawnGroup->despawnBots(true);
	if (countLivingBots(npc) != 0)
	{
		for (CCont<CBot>::iterator it = npc->bots().begin(), itEnd = npc->bots().end(); it != itEnd; ++it)
		{
			CBotNpc *botNpc = dynamic_cast<CBotNpc*>(*it);
			if (botNpc != NULL)
				botNpc->clearSleepRespawnPos();
		}
		binding.SleepDespawned = false;
		binding.SleepWakePending = false;
		binding.SleepWakeNextRetryTick = 0;
		binding.SleepWakeAttempts = 0;
		binding.SleepWakeWarned = false;
		nlwarning("KAI routine: group '%s' (%u:%u) sleep despawn refused by the group service, bots stay awake tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick);
	}
}

void CKaiScriptRuntime::respawnSleepGroup(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	if (!binding.SleepDespawned || binding.GuardWakePending)
		return;
	KAI_RUNTIME::SKaiSleepWakeState state;
	state.Despawned = binding.SleepDespawned;
	state.Pending = binding.SleepWakePending;
	state.NextRetryTick = binding.SleepWakeNextRetryTick;
	state.Attempts = binding.SleepWakeAttempts;
	state.Warned = binding.SleepWakeWarned;
	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
	const bool canSpawn = npc != NULL && spawnGroup != NULL;
	uint32 living = countLivingBots(npc);
	KAI_RUNTIME::EKaiSleepWakeAction action = KAI_RUNTIME::kaiSleepWakeStep(state, nowTick,
		canSpawn, living, KAI_RUNTIME::KAI_SLEEP_WAKE_RETRY_TICKS);
	bool requested = false;
	if (action == KAI_RUNTIME::KAI_SLEEP_WAKE_REQUEST || action == KAI_RUNTIME::KAI_SLEEP_WAKE_RETRY)
	{
		spawnGroup->spawnBots();
		requested = action == KAI_RUNTIME::KAI_SLEEP_WAKE_REQUEST;
		living = countLivingBots(npc);
		action = KAI_RUNTIME::kaiSleepWakeStep(state, nowTick, canSpawn, living,
			KAI_RUNTIME::KAI_SLEEP_WAKE_RETRY_TICKS);
	}
	const bool warn = KAI_RUNTIME::kaiSleepWakeWarnDue(state, KAI_RUNTIME::KAI_SLEEP_WAKE_WARN_ATTEMPTS);
	binding.SleepDespawned = state.Despawned;
	binding.SleepWakePending = state.Pending;
	binding.SleepWakeNextRetryTick = state.NextRetryTick;
	binding.SleepWakeAttempts = state.Attempts;
	binding.SleepWakeWarned = state.Warned;
	if (warn)
	{
		nlwarning("KAI routine: group '%s' (%u:%u) apartment sleep respawn still pending after %u attempts tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
			binding.SleepWakeAttempts, (unsigned long long)nowTick);
	}
	if (action == KAI_RUNTIME::KAI_SLEEP_WAKE_FINISH || (!binding.SleepDespawned && living > 0))
	{
		binding.PendingSit = false;
		binding.PendingPosture = KAI_POSTURE_NORMAL;
		binding.HasApplied = false;
		binding.LastRow = 0;
		nlinfo("KAI routine: group '%s' (%u:%u) wakes from apartment sleep with %u bots at the portal tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, living, (unsigned long long)nowTick);
		return;
	}
	if (requested && binding.SleepDespawned)
		nlinfo("KAI routine: group '%s' (%u:%u) apartment sleep respawn requested, waiting for the spawn service tick %llu",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick);
}

void CKaiScriptRuntime::applyRoutineSlot(SBinding &binding, CAIInstance &instance, uint64 nowTick)
{
	if (binding.SleepDespawned)
	{
		const bool hasSlot = binding.Controller.hasSlot();
		const KAI_SCHEDULE::SKaiSlotRow *sleepRow = (hasSlot && binding.Controller.slot().Row != NULL)
			? binding.Controller.slot().Row : NULL;
		if (!kaiSleepRespawnDue(true, hasSlot, sleepRow != NULL, sleepRow != NULL ? sleepRow->Activity : 0))
			return;
		respawnSleepGroup(instance, binding, nowTick);
		if (binding.SleepDespawned)
			return;
	}
	if (!binding.Controller.hasSlot())
	{
		if (binding.HasApplied)
		{
			CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
			if (group)
			{
				CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
				if (spawnGroup)
					spawnGroup->movingProfile().setAIProfile(new CGrpProfileIdle(spawnGroup));
				applyMealOutfit(group, false);
				// NPC-213: a slotless gap ends a swim slot too.
				applySwimOutfit(group, false, NLMISC::CSheetId::Unknown);
				// NPC-186: a guard in a slotless gap stands armed at the post.
				applyGuardOutfit(binding, group, false, 0, false);
				applyJogging(binding, group, spawnGroup, false, "no_slot", nowTick);
				CAILogicActionSitDownHelper::standUp(group);
				binding.PendingPosture = kaiPostureAfterWakeup(binding.PendingPosture);
			}
			nlinfo("KAI routine: group '%s' (%u:%u) tick %llu gap (no slot) posture=%s",
				binding.GroupName.c_str(),
				binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick,
				kaiPostureName(binding.PendingPosture));
		}
		binding.HasApplied = false;
		binding.LastRow = 0;
		return;
	}

	const size_t rowIndex = binding.Controller.slot().RowIndex;
	if (binding.HasApplied && binding.LastRow == rowIndex)
		return;
	const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
	if (!row)
		return;

	// NPC-187: a duty patrol owns the movement while the routine stays on a
	// route work slot; still reset outfit/posture so entering watch from a
	// meal or sleep slot stands the guard up before the patrol walk resumes.
	const string &slotWaypoint = binding.Group.Schedule.waypointName(row->Waypoint);
	if (binding.PatrolRegistered
		&& KAI_PATROL::isPatrolDutySlot(row->Activity, slotWaypoint, binding.PatrolRouteNames))
	{
		CGroupNpc *patrolNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		if (patrolNpc != NULL)
		{
			applyMealOutfit(patrolNpc, false);
			// NPC-186: a duty patrol slot is a work slot: the guard is armed.
			applyGuardOutfit(binding, patrolNpc, true, row->Activity, false);
			applyJogging(binding, patrolNpc, patrolNpc != NULL ? patrolNpc->getSpawnObj() : NULL,
				false, "patrol", nowTick);
			CAILogicActionSitDownHelper::standUp(patrolNpc);
		}
		binding.PendingSit = false;
		binding.PendingPosture = KAI_POSTURE_NORMAL;
		binding.BreakAway = false;
		const uint32 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
		nlinfo("KAI routine: group '%s' (%u:%u) tick %llu minute %02u:%02u slot %02u:%02u-%02u:%02u activity=%s keeps duty patrol waypoint=%s",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick,
			minute / 60, minute % 60, row->From / 60, row->From % 60, row->To / 60, row->To % 60,
			KAI_SCHEDULE::activityName(row->Activity), slotWaypoint.c_str());
		binding.HasApplied = true;
		binding.LastRow = rowIndex;
		return;
	}

	if (!applyActivity(binding, instance, nowTick, binding.BreakAway))
	{
		binding.HasApplied = false;
		binding.LastRow = 0;
		return;
	}

	const string &waypointName = binding.Group.Schedule.waypointName(row->Waypoint);
	const uint32 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	// the effective posture applyActivity just derived, row option included
	const EKaiRoutinePosture posture = binding.PendingPosture;
	nlinfo("KAI routine: group '%s' (%u:%u) tick %llu minute %02u:%02u slot %02u:%02u-%02u:%02u activity=%s posture=%s waypoint=%s%s road routed=%u noPath=%u noZone=%u",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick,
		minute / 60, minute % 60, row->From / 60, row->From % 60, row->To / 60, row->To % 60,
		KAI_SCHEDULE::activityName(row->Activity), kaiPostureName(posture),
		waypointName.empty() ? "-" : waypointName.c_str(),
		binding.BreakAway ? " (break)" : "",
		_RoadCounters.Routed, _RoadCounters.NoPath, _RoadCounters.NoZone);
	binding.HasApplied = true;
	binding.LastRow = rowIndex;
}

void CKaiScriptRuntime::refreshBreakPlan(SBinding &binding, uint32 ryzomDay)
{
	if (ryzomDay == binding.BreakDay)
		return;
	binding.BreakAway = false;
	binding.BreakPlan = KAI_ROLES::SKaiBreakPlan();
	binding.HasBreakPlan = false;
	binding.BreakCheckDay = 0xFFFFFFFFu;
	binding.BreakCheckMinute = 0xFFFFu;
	binding.BreakDay = ryzomDay;

	KAI_ROLES::EKaiRole role;
	if (!KAI_ROLES::roleFromName(binding.Group.Role, role) || !KAI_ROLES::isAnchoredRole(role))
		return;
	if (!binding.Group.HasRoutine)
		return;

	KAI_ROLES::SRoleRules rules;
	binding.BreakPlan = KAI_ROLES::planBreak(role, binding.Group.Post, binding.Group.Schedule,
		binding.GroupAlias, ryzomDay, rules);
	binding.HasBreakPlan = binding.BreakPlan.Active;
	if (binding.BreakPlan.Active)
		nlinfo("KAI routine: group '%s' (%u:%u) day %u rare break %02u:%02u-%02u:%02u",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, ryzomDay,
			binding.BreakPlan.FromMinute / 60, binding.BreakPlan.FromMinute % 60,
			binding.BreakPlan.ToMinute / 60, binding.BreakPlan.ToMinute % 60);
}

void CKaiScriptRuntime::applyBreakWindow(SBinding &binding, CAIInstance &instance, uint64 nowTick)
{
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	if (day == binding.BreakCheckDay && minute == binding.BreakCheckMinute)
		return;
	if (day != binding.BreakDay)
		refreshBreakPlan(binding, day);
	binding.BreakCheckDay = day;
	binding.BreakCheckMinute = minute;
	if (!binding.HasBreakPlan)
		return;
	const bool inBreak = minute >= binding.BreakPlan.FromMinute && minute < binding.BreakPlan.ToMinute;
	if (inBreak == binding.BreakAway)
		return;
	binding.BreakAway = inBreak;
	nlinfo("KAI routine: group '%s' (%u:%u) rare break %s at %02u:%02u",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		inBreak ? "started" : "ended", minute / 60, minute % 60);
	applyActivity(binding, instance, nowTick, binding.BreakAway);
}

void CKaiScriptRuntime::updateInstance(CAIInstance &instance, uint64 nowRyzomTick)
{
	_HotReload.update(nowRyzomTick);
	ensureScenesLoaded();
	updateScenes(instance, nowRyzomTick);
	updateAttractions(instance, nowRyzomTick);
	// Scenes must not wait for the next routine boundary: attraction viewer
	// releases and free slots happen between boundaries. A scene whose window
	// is open starts as soon as every participant is free.
	tryStartScenes(instance, nowRyzomTick);
	updatePatrol(instance, nowRyzomTick);
	updateChains(instance, nowRyzomTick);
	updateGossip(instance, nowRyzomTick);
	updateDeathNotices(instance, nowRyzomTick);
	updateGuardWakes(instance, nowRyzomTick);
	updateGuardResponses(instance, nowRyzomTick);
	updateFightAwareness(instance, nowRyzomTick);
	updateWitnessNoKillSoftening(instance, nowRyzomTick);
	updateRelief(instance, nowRyzomTick);
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	const vector<uint32> *bindings = instanceBindingIndices(instance.getInstanceNumber());
	if (bindings == NULL)
		return;
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		SBinding &binding = _Bindings[(*bindings)[i]];
		if (binding.Fauna)
			continue; // NPC-236: fauna bindings have no routine controller and no NPC per-tick machinery
		if (binding.DeathParticipant || binding.DeathNoticed)
			continue; // NPC-189: mourning ring, guard response or dead body
		if (binding.Watching)
		{
			// NPC-133: viewer reaction repeats while the NPC stays at the spot.
				if (KAI_EMOTE_EVENTS::viewerRepeatDue(binding.Watching, binding.WatchingArrived,
					binding.NextViewerEmoteTick, nowRyzomTick, KaiAttractionEmoteIntervalSeconds.get()))
				sendAttractionViewerEmote(instance, binding, false, nowRyzomTick);
			continue; // the routine is suspended while the NPC watches
		}
		if (binding.SceneId != 0)
			continue; // the routine is suspended while the NPC is in a scene
		if (binding.SleepDespawned)
		{
			if (!binding.SleepWakePending)
				continue; // SLEEP-DESPAWN: the NPC is asleep inside, woken by the next routine slot
			// NPC-223: retry the async wake; once the bots exist apply the routine now.
			respawnSleepGroup(instance, binding, nowRyzomTick);
			if (binding.SleepDespawned)
				continue;
			applyRoutineSlot(binding, instance, nowRyzomTick);
			continue;
		}
		if (binding.PatrolPaused)
			continue; // NPC-187: fight pause owns the routine until group_attack_end
		if (binding.GuardResponding || binding.GuardResponseResumePending)
			continue; // NPC-185: running to a nearby fight, routine resumes after
		if (danger != NULL && danger->inDanger(binding.GroupAlias))
		{
			// NPC-132: repeat the cower fear animation at the configured interval
			// while the civilian stays cowering; 0 = one emotion per episode.
				if (danger->dangerState(binding.GroupAlias) == KAI_DANGER::KAI_DANGER_COWERING
				&& binding.NextDangerEmoteTick != 0
				&& nowRyzomTick >= binding.NextDangerEmoteTick)
			{
				CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
				sendDangerEmote(binding, npc, true, nowRyzomTick);
				const uint32 interval = KaiDangerEmoteIntervalSeconds.get();
				binding.NextDangerEmoteTick = interval > 0 ? nowRyzomTick + (uint64)interval * 10 : 0;
			}
			continue; // the routine is suspended while the civilian flees or cowers
		}
		applyBreakWindow(binding, instance, nowRyzomTick);
	}
}

void CKaiScriptRuntime::applyReloadedGroup(CAIInstance &instance, SBinding &binding,
	const KAI_SCRIPT::SKaiCompiledGroup &group, uint64 nowTick)
{
	binding.Group = group;
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.PendingSit = false;
	binding.HasRoadContinuation = false;
	binding.RoadContinuationActive = false;
	binding.HasBreakPlan = false;
	binding.BreakDay = 0xFFFFFFFFu;
	// NPC-109: the saved variables of the new script version (keep the stored
	// values, seed the new declarations, drop the removed ones).
	CGroupNpc *reloadedNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	initSavedVars(binding, reloadedNpc != NULL ? reloadedNpc->getPersistentStateInstance() : NULL);
	const uint16 jitterMinutes = (uint16)std::min<uint32>((uint32)KAI_SCHEDULE::KAI_MAX_SLOT_JITTER, KaiRoutineJitterMinutes.get());
	const uint8 antiRepeat = (uint8)std::min<uint32>(100u, KaiRoutineAntiRepeatPercent.get());
	KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
	const bool hasRole = KAI_ROLES::roleFromName(binding.Group.Role, role);
	binding.Controller.setRole(role, binding.Group.AllowFree);

	if (!binding.Group.HasRoutine)
	{
		reliefUnbind(instance.getInstanceNumber(), binding.GroupAlias);
		instance.kaiScheduleRunner().unregisterNpc(binding.GroupAlias);
		binding.Controller.setSchedule(NULL, binding.GroupAlias);
		instance.kaiAmbient().detachNpc(binding.GroupAlias);
		if (binding.SleepDespawned)
			respawnSleepGroup(instance, binding, nowTick);
		syncPatrolGate(instance, binding, nowTick);
		return;
	}

	const uint16 reliefPost = reliefPostForGroup(instance, binding);
	if (reliefPost != 0)
	{
		// NPC-206: both guards of a post share the post-keyed relief jitter
		instance.kaiScheduleRunner().registerNpc(binding.GroupAlias, &binding.Group.Schedule, nowTick, jitterMinutes, 0, 0, reliefPost, KAI_SCHEDULE::KAI_HASH_STREAM_RELIEF);
		binding.Controller.setSchedule(&binding.Group.Schedule, binding.GroupAlias);
		binding.Controller.setSharedReliefJitter(reliefPost, jitterMinutes);
	}
	else
	{
		instance.kaiScheduleRunner().registerNpc(binding.GroupAlias, &binding.Group.Schedule, nowTick, jitterMinutes, 0);
		binding.Controller.setSchedule(&binding.Group.Schedule, binding.GroupAlias);
		binding.Controller.setSlotJitter(jitterMinutes);
	}
	binding.Controller.setAntiRepeatPercent(antiRepeat);
	// AUDIT-150: refresh the ambient registration with the reloaded role and
	// schedule (the stable binding keeps its address, the copy of the role
	// and the schedule content do not).
	instance.kaiAmbient().attachNpc(binding.GroupAlias, &binding.Group.Schedule, binding.Group.Role);
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	binding.Controller.deriveFromTick(nowTick, dayType);
	refreshBreakPlan(binding, day);

	const bool guard = hasRole && role == KAI_ROLES::KAI_ROLE_GUARD;
	if (guard)
	{
		guardsFor(instance.getInstanceNumber()).registerGuard(binding.GroupAlias, &binding.Controller);
	}
	else
	{
		map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instance.getInstanceNumber());
		if (guardIt != _GuardPosts.end())
			guardIt->second.unregisterGuard(binding.GroupAlias);
	}
}

void CKaiScriptRuntime::onScheduleBoundary(CAIInstance &instance, uint32 groupAlias, uint16 minuteOfDay, uint64 boundaryTick)
{
	SBinding *binding = findBinding(instance.getInstanceNumber(), groupAlias);
	if (!binding)
		return;
	const uint64 nowTick = currentRyzomTick();
	KAI_DEATH_NOTICE::CKaiDeathNotices *deathNotices = findDeathNotices(instance.getInstanceNumber());
	if (binding->DeathParticipant || binding->DeathNoticed
		|| (deathNotices != NULL && (deathNotices->isParticipating(groupAlias)
			|| deathNotices->hasActiveReaction(groupAlias))))
		return; // NPC-189: death notice owns the routine until release
	updateGatherings(instance, nowTick);
	if (binding->SceneId != 0)
		abortScene(instance, binding->SceneId, nowTick, true, "slot change");
	if (binding->Watching)
		return; // the routine clock is derived again at resume (NPC-77)
	if (binding->PatrolPaused)
		return; // NPC-187: fight pause owns the routine until group_attack_end
	if (binding->GuardResponding || binding->GuardResponseResumePending)
		return; // NPC-185: fight response owns the routine until released

	const KAI_SCRIPT::SKaiCompiledGroup *reloaded = _HotReload.onStateBoundary(instance.getInstanceNumber(), groupAlias, nowTick);
	if (reloaded != NULL)
	{
		applyReloadedGroup(instance, *binding, *reloaded, nowTick);
		binding->HasApplied = false;
	}
	if (!binding->Controller.schedule())
	{
		syncPatrolGate(instance, *binding, nowTick);
		return;
	}

	// NPC-112: the day for the slot and its hash decisions is the boundary's
	// day. A staggered wake runs up to 8.5 Ryzom minutes after the boundary,
	// so a 23:5x boundary lands on the next day; deriving the day from the
	// current tick would pick the variant, anti-repeat and break plan of the
	// wrong day. Cooldowns and scene timing stay on the current tick.
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(boundaryTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	KAI_STAT::CKaiStat::routineSlotChecked();
	binding->Controller.setRyzomDay(day);
	const uint16 minute = KAI_SCHEDULE::normalizeDayMinute(minuteOfDay);
	if (reliefDeferOutgoingBoundary(instance, *binding, minute, dayType))
		return; // NPC-206: outgoing guard waits at the post until the handover resolves
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instance.getInstanceNumber());
	if (guardIt != _GuardPosts.end() && guardIt->second.isRegistered(groupAlias))
	{
		guardIt->second.onBoundary(groupAlias, minute, dayType, nowTick);
		if (guardIt->second.inFight(groupAlias))
			return;
		syncPatrolGate(instance, *binding, nowTick);
		applyRoutineSlot(*binding, instance, nowTick);
		tryStartScenes(instance, nowTick);
		return;
	}
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance.getInstanceNumber());
	if (danger != NULL && danger->isRegistered(groupAlias))
	{
		if (danger->inDanger(groupAlias))
			return;
		danger->onBoundary(groupAlias, minute, dayType, nowTick);
		syncPatrolGate(instance, *binding, nowTick);
		applyRoutineSlot(*binding, instance, nowTick);
		tryStartScenes(instance, nowTick);
		return;
	}
	binding->Controller.onBoundary(minute, dayType, nowTick);
	syncPatrolGate(instance, *binding, nowTick);
	applyRoutineSlot(*binding, instance, nowTick);
	tryStartScenes(instance, nowTick);
}

void CKaiScriptRuntime::dispatchStateEvent(CStateInstance *stateInstance, const string &eventName)
{
	if (!stateInstance || _BindingIndex.empty())
		return;
	CGroup *group = stateInstance->getGroup();
	if (!group)
		return;
	CAIInstance *instance = group->getAIInstance();
	if (!instance)
		return;
	SBinding *bindingPtr = findBinding(instance->getInstanceNumber(), group->getAlias());
	if (bindingPtr == NULL)
		return;

	SBinding &binding = *bindingPtr;

	// NPC-236: a fauna binding runs the handler loop and the saved variable
	// capture only. Everything below is NPC event machinery (death notices,
	// interaction gates, viewer reactions, scenes, guard responses) built on
	// the NPC group and its routine controller.
	if (binding.Fauna)
	{
		for (size_t i = 0; i < binding.Group.Handlers.size(); ++i)
		{
			const KAI_SCRIPT::SKaiCompiledHandler &handler = binding.Group.Handlers[i];
			if (handler.Event != eventName || handler.Code.isNull())
				continue;
			stateInstance->interpretCode(NULL, handler.Code);
		}
		syncSavedVars(binding, stateInstance);
		return;
	}

	const uint64 nowTick = currentRyzomTick();
	KAI_DEATH_NOTICE::CKaiDeathNotices *deathNotices = findDeathNotices(instance->getInstanceNumber());
	if (deathNotices != NULL)
	{
		const uint32 deathAlias = group->getAlias();
		if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
		{
			if (deathNotices->isParticipating(deathAlias))
			{
				vector<KAI_DEATH_NOTICE::SKaiDeathRelease> removed;
				deathNotices->removeParticipant(deathAlias, nowTick, removed);
				nlinfo("KAI death notice: group '%s' (%u:%u) leaves the mourning ring for %s",
					group->getName().c_str(), instance->getInstanceNumber(), deathAlias, eventName.c_str());
			}
		}
		else if (eventName == "group_despawned")
		{
			if (deathNotices->isParticipating(deathAlias))
			{
				vector<KAI_DEATH_NOTICE::SKaiDeathRelease> removed;
				deathNotices->removeParticipant(deathAlias, nowTick, removed);
			}
			binding.DeathParticipant = false;
			vector<KAI_DEATH_NOTICE::SKaiDeathRelease> released;
			deathNotices->cleanupCorpse(deathAlias, nowTick, released);
			if (!released.empty())
				processDeathReleases(*instance, nowTick, released, 0);
			binding.DeathNoticed = false;
			binding.LastLivingCount = 0;
		}
		else if (eventName == "group_spawned")
		{
			vector<KAI_DEATH_NOTICE::SKaiDeathRelease> released;
			deathNotices->markAlive(deathAlias, nowTick, released);
			if (!released.empty())
				processDeathReleases(*instance, nowTick, released, 0);
			binding.DeathNoticed = false;
			binding.LastLivingCount = countLivingBots(group);
		}
	}
	const bool interactionEvent = (eventName == "player_target_npc" || eventName == "player_follow_npc");
	if (interactionEvent)
	{
		// NPC-182: a dead group or a sleeping NPC stays silent on click and
		// runs no dialogue side effects (say, emote, saved vars, met flags).
		if (!KAI_RUNTIME::kaiGroupAliveForSpeech(countLivingBots(group)) || groupSleeping(binding))
			return;
		// A dead clicked bot in a mixed group is silent too.
		CSpawnBot *const speakerBot = dynamic_cast<CSpawnBot*>((CAIEntityPhysical*)TempSpeaker);
		if (speakerBot != NULL && !KAI_RUNTIME::isLivingBot(speakerBot))
			return;
	}
	if (interactionEvent && TempPlayer != NULL)
	{
		binding.LastTargetPlayerId = (uint32)TempPlayer->dataSetRow().getIndex();
		binding.LastTargetTick = nowTick;
	}
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instance->getInstanceNumber());
	if (binding.SceneId != 0)
	{
		if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
			abortScene(*instance, binding.SceneId, nowTick, true, "fight");
		else if (eventName == "group_despawned")
			abortScene(*instance, binding.SceneId, nowTick, false, "despawn");
	}
	if (eventName == "group_despawned")
	{
		const bool patrolPaused = binding.PatrolPaused;
		if (binding.PatrolRegistered)
			stopPatrol(*instance, binding, nowTick);
		binding.PatrolPaused = false;
		if (patrolPaused)
			binding.Controller.stop(nowTick);
		resetRunBoost(*instance, binding, "group_despawned", nowTick);
		binding.GuardResponding = false;
		binding.GuardResponseSourceAlias = 0;
		binding.GuardResponseResumePending = false;
		binding.GuardResponseDispatched = false;
		binding.NextGuardResponseAggroTick = 0;
		// NPC-226: a woken guard that despawns leaves its wake assignment.
		KAI_GUARD_WAKE::CKaiGuardWakes *wakes = findGuardWakes(instance->getInstanceNumber());
		if (wakes != NULL)
			wakes->forgetGuard(group->getAlias());
		binding.GuardWakePending = false;
		binding.GuardWakeSourceAlias = 0;
		binding.GuardWakeNextRetryTick = 0;
		releaseGuardResponses(*instance, group->getAlias(), nowTick);
	}
	KAI_GUARD_POST::CKaiGuardPosts *guards = NULL;
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instance->getInstanceNumber());
	if (guardIt != _GuardPosts.end() && guardIt->second.isRegistered(group->getAlias()))
		guards = &guardIt->second;
	if (guards != NULL)
	{
		if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
		{
			const bool wasInFight = guards->inFight(group->getAlias());
			const KAI_SCHEDULE::CKaiRoutineController::EEvent guardEvent = guards->fightBegin(group->getAlias(), nowTick);
			if (!wasInFight && guards->inFight(group->getAlias()))
			{
				binding.HasApplied = false;
				binding.LastRow = 0;
				// NPC-186: a guard entering combat is always in its armor look.
				applyGuardOutfit(binding, dynamic_cast<CGroupNpc*>(group), true, 0, true);
				nlinfo("KAI guard post: group '%s' (%u:%u) leaves post on %s (event=%d tick=%llu)",
					group->getName().c_str(), instance->getInstanceNumber(), group->getAlias(), eventName.c_str(),
					(int)guardEvent, (unsigned long long)nowTick);
			}
		}
		else if (eventName == "group_attack_end" && guards->inFight(group->getAlias())
			&& !binding.GuardResponding && !binding.GuardResponseResumePending)
		{
			const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
			const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
			const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
			const KAI_SCHEDULE::CKaiRoutineController::EEvent guardEvent = guards->fightEnd(group->getAlias(), minute, dayType, nowTick);
			binding.HasApplied = true;
			binding.LastRow = (size_t)-1;
			applyRoutineSlot(binding, *instance, nowTick);
			nlinfo("KAI guard post: group '%s' (%u:%u) returns to post after group_attack_end (event=%d minute=%02u:%02u)",
				group->getName().c_str(), instance->getInstanceNumber(), group->getAlias(), (int)guardEvent,
				minute / 60, minute % 60);
		}
		else if (eventName == "group_despawned")
		{
			guards->despawn(group->getAlias(), nowTick);
			nlinfo("KAI guard post: group '%s' (%u:%u) despawned, post released",
				group->getName().c_str(), instance->getInstanceNumber(), group->getAlias());
		}
	}
	if ((eventName == "bot_begin_fight" || eventName == "group_under_attack")
		&& binding.PatrolRegistered && !binding.PatrolPaused)
		pausePatrolForFight(*instance, binding, nowTick, eventName);
	if (eventName == "player_target_npc")
		handleHostileEmote(*instance, *group, binding, guards, nowTick);
	if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
	{
		binding.FightKilled = false;
		binding.FightKills = 0;
		if (binding.FightStartAlive == 0)
			binding.FightStartAlive = countLivingBots(group);
	}
	if (eventName == "bot_target_killed")
	{
		binding.FightKilled = true;
		++binding.FightKills;
	}
	if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
		handleWitnessEvent(*instance, *group, binding, eventName, nowTick);
	if (eventName == "group_attack_end")
	{
		handleWitnessFightEnd(*instance, binding, nowTick);
		binding.WitnessEpisodeActive = false;
		// NPC-226: a guard woken from the quarters stays owned by its wake
		// episode until the alarm ends, not by its own short fight end.
		if (binding.GuardResponding && binding.GuardWakeSourceAlias == 0)
			releaseGuardResponseForBinding(*instance, binding, nowTick, false, "own_attack_end");
		else if (binding.GuardResponseResumePending && binding.GuardWakeSourceAlias == 0)
		{
			binding.GuardResponseResumePending = false;
			flushRunBoost(*instance, binding, "own_attack_end", nowTick);
			resumeRoutineAfterGuardResponse(*instance, binding, nowTick, "own_attack_end");
		}
		binding.GuardResponseDispatched = false;
		releaseGuardResponses(*instance, group->getAlias(), nowTick);
		flushRunBoost(*instance, binding, "group_attack_end", nowTick);
		releaseDangerForThreat(*instance, group->getAlias(), nowTick);
		handleFightEmote(binding, *group, nowTick);
		if (binding.DeathParticipant && (deathNotices == NULL || !deathNotices->isParticipating(group->getAlias())))
			resumeAfterDeathNotice(*instance, group->getAlias(), nowTick);
	}
	if (eventName == "group_attack_end" && binding.PatrolPaused)
		finishPatrolPause(*instance, binding, nowTick);
	if (eventName == "group_despawned")
	{
		CGroupNpc *despawnNpc = dynamic_cast<CGroupNpc*>(group);
		applyJogging(binding, despawnNpc, despawnNpc != NULL ? despawnNpc->getSpawnObj() : NULL,
			false, "group_despawned", nowTick);
		if (danger != NULL && danger->inDanger(group->getAlias()))
			danger->despawn(group->getAlias(), nowTick);
		binding.DangerThreatAlias = 0;
		binding.NextDangerEmoteTick = 0;
		binding.FightKilled = false;
		binding.FightKills = 0;
		binding.FightStartAlive = 0;
		binding.WitnessEpisodeActive = false;
		binding.WitnessEpisodePlayerId = 0;
		binding.WitnessEpisodeTick = 0;
		binding.WitnessWatchedPlayerId = 0;
		binding.WitnessWatchedTick = 0;
		releaseDangerForThreat(*instance, group->getAlias(), nowTick);
	}
	if (eventName == "bot_begin_fight" || eventName == "group_under_attack")
	{
		// Fighting interrupts a meal: restore hat and weapons.
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(group);
		if (npc != NULL)
		{
			applyMealOutfit(npc, false);
			// NPC-213: fighting interrupts a swim slot: town clothes back on.
			applySwimOutfit(npc, false, NLMISC::CSheetId::Unknown);
			// NPC-250: a fight runs; the free-time jog does not carry over.
			applyJogging(binding, npc, npc->getSpawnObj(), false, "fight", nowTick);
		}
		triggerDanger(*instance, *group, nowTick);
		triggerGuardResponse(*instance, *group, nowTick);
	}
	handleAttractionEvent(*instance, *group, eventName, nowTick);
	if (eventName == "group_spawned")
	{
		resetRunBoost(*instance, binding, "group_spawned", nowTick);
		applyJogging(binding, dynamic_cast<CGroupNpc*>(group), dynamic_cast<CGroupNpc*>(group) != NULL
			? dynamic_cast<CGroupNpc*>(group)->getSpawnObj() : NULL, false, "group_spawned", nowTick);
		binding.GuardResponding = false;
		binding.GuardResponseSourceAlias = 0;
		binding.GuardResponseResumePending = false;
		binding.GuardResponseDispatched = false;
		binding.NextGuardResponseAggroTick = 0;
		binding.WitnessEpisodeActive = false;
		binding.WitnessEpisodePlayerId = 0;
		binding.WitnessEpisodeTick = 0;
		binding.WitnessWatchedPlayerId = 0;
		binding.WitnessWatchedTick = 0;
	}
	if (eventName == "group_spawned" && !binding.Watching && binding.SceneId == 0)
	{
		// Scripts may load before spawnInstances; apply the slot that could
		// not be applied while the group had no spawn object.
		const bool patrolPaused = binding.PatrolPaused;
		binding.HasApplied = false;
		binding.LastRow = 0;
		if (binding.PatrolRegistered)
			stopPatrol(*instance, binding, nowTick);
		if (patrolPaused)
		{
			binding.PatrolPaused = false;
			if (binding.Controller.isInterrupted() && binding.Controller.schedule() != NULL)
			{
				const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
				const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
				const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
				binding.Controller.setRyzomDay(day);
				binding.Controller.resume(minute, dayType, nowTick);
			}
		}
		syncPatrolGate(*instance, binding, nowTick);
		applyRoutineSlot(binding, *instance, nowTick);
	}
	const bool arrival = (eventName == "destination_reached" || eventName == "destination_reached_first"
		|| eventName == "destination_reached_all");
	if (arrival)
		reliefOnArrival(*instance, binding, nowTick);
	if (arrival && KAI_EMOTE_EVENTS::viewerArrivalDue(binding.Watching, binding.WatchingArrived))
		sendAttractionViewerEmote(*instance, binding, true, nowTick);
	if (arrival && binding.HasRoadContinuation)
	{
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(group);
		CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
		if (spawnGroup != NULL)
		{
			wanderGroupTo(spawnGroup, binding.RoadTarget, binding.RoadRadius,
				binding.RoadHold, binding.RoadHoldTicks);
			binding.HasRoadContinuation = false;
			binding.RoadContinuationActive = true;
			binding.RoadContinuationCycle = CTimeInterface::gameCycle();
			nlinfo("KAI roads: group '%s' (%u:%u) reached road end zone, continuing to exact spot %.1f,%.1f radius %.1f",
				group->getName().c_str(), instance->getInstanceNumber(), group->getAlias(),
				binding.RoadTarget.X, binding.RoadTarget.Y, binding.RoadRadius);
			return;
		}
		binding.HasRoadContinuation = false;
	}
	if (arrival && binding.RoadContinuationActive)
	{
		// CGrpProfileDynFollowPath fires destination_reached_first and
		// destination_reached_all in the same update; both belong to the
		// intermediate road end, not to the exact spot wander.
		if (CTimeInterface::gameCycle() == binding.RoadContinuationCycle)
			return;
		binding.RoadContinuationActive = false;
	}
	if (arrival && danger != NULL)
		arriveDanger(*instance, binding, nowTick);
	if (arrival && binding.PendingSit)
	{
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(group);
		if (npc)
			applyRoutinePosture(npc, binding.PendingPosture);
		binding.PendingSit = false;
		// NPC-214: a sitter of a fire ring looks towards the fire
		if (npc != NULL && binding.HasSeatFire)
		{
			CSpawnBotNpc *bot = dynamic_cast<CSpawnBotNpc*>(KAI_RUNTIME::firstLivingBot(npc));
			if (bot != NULL)
				bot->setFacing(bot->pos().angleTo(CAIVector(binding.SeatFireX, binding.SeatFireY)));
		}
		const KAI_SCHEDULE::SKaiSlotRow *slotRow = binding.Controller.hasSlot() ? binding.Controller.slot().Row : NULL;
		if (npc != NULL && slotRow != NULL && slotRow->Activity == KAI_SCHEDULE::KAI_ACT_EAT)
			applyMealOutfit(npc, true);
	}
	// NPC-237: sit and look arrivals turn to the waypoint centre they were
	// sent to; seat-ring sitters faced the fire in the block above. Only
	// applyActivity sets this, so scene, guard post, watch, patrol and
	// combat arrivals keep their forced facings.
	if (arrival && binding.HasArrivalFace)
	{
		binding.HasArrivalFace = false;
		CGroupNpc *faceNpc = dynamic_cast<CGroupNpc*>(group);
		CSpawnBotNpc *faceBot = faceNpc != NULL
			? dynamic_cast<CSpawnBotNpc*>(KAI_RUNTIME::firstLivingBot(faceNpc)) : NULL;
		if (faceBot != NULL)
			faceBot->setFacing(faceBot->pos().angleTo(CAIVector(binding.ArrivalFaceX, binding.ArrivalFaceY)));
	}
	if (arrival && binding.SceneId == 0 && binding.Group.HasSwim)
	{
		// NPC-213: a citizen whose free-time slot brought it onto the lake
		// swims in its swim look; any other arrival restores the spawn look.
		// NPC-243: the swim look also applies on arrival at a shore/swim
		// waypoint (`;swim` flag), not only when the bot stands in a water
		// cell - beach and fishing spots stay on dry land. Bots in water get
		// no emotes (NPC-183 rule).
		CGroupNpc *swimNpc = dynamic_cast<CGroupNpc*>(group);
		if (swimNpc != NULL)
		{
			const KAI_SCHEDULE::SKaiSlotRow *swimRow = binding.Controller.hasSlot() ? binding.Controller.slot().Row : NULL;
			const bool swimSlot = KAI_OUTFIT::swimOutfitSlot(binding.Group.Role, binding.Group.HasSwim,
				swimRow != NULL ? swimRow->Activity : KAI_SCHEDULE::KAI_ACT_WORK, swimRow != NULL, false);
			const string swimWaypointName = swimRow != NULL ? binding.Group.Schedule.waypointName(swimRow->Waypoint) : string();
			const SWaypoint *swimWaypoint = swimWaypointName.empty() ? NULL : findWaypoint(swimWaypointName);
			const bool swimWaypointSite = swimWaypoint != NULL && swimWaypoint->SwimSite;
			NLMISC::CSheetId swimSheet = NLMISC::CSheetId::Unknown;
			bool swimInWater = false;
			if (swimSlot && KAI_OUTFIT::resolveSwimSheet(binding.Group.SwimSheet, swimSheet))
			{
				for (CCont<CBot>::iterator it = swimNpc->bots().begin(), itEnd = swimNpc->bots().end(); it != itEnd; ++it)
				{
					CBotNpc *const botNpc = dynamic_cast<CBotNpc*>(*it);
					if (botNpc == NULL || !botNpc->isSpawned())
						continue;
					CSpawnBot *const spawnBot = botNpc->getSpawnObj();
					if (spawnBot != NULL && KAI_RUNTIME::isBotInWater(spawnBot))
					{
						swimInWater = true;
						break;
					}
				}
			}
			applySwimOutfit(swimNpc, swimSlot && KAI_OUTFIT::swimOutfitApplies(swimInWater, swimWaypointSite), swimSheet);
		}
	}
	if ((eventName == "destination_reached" || eventName == "destination_reached_all")
		&& sleepDespawnAllowed(binding, group, danger))
	{
		// NPC-211: an off-duty guard despawns at the apartment sleep point its
		// slot names, not wherever an unrelated arrival landed (relief handover to
		// a post, fight return). The walk to the sleep point is what despawns.
		const KAI_SCHEDULE::SKaiSlotRow *sleepRow = binding.Controller.slot().Row;
		const string sleepWaypoint = binding.Group.Schedule.waypointName(sleepRow->Waypoint);
		const SWaypoint *sleepPoint = findWaypoint(sleepWaypoint);
		CGroupNpc *sleepNpc = dynamic_cast<CGroupNpc*>(group);
		CSpawnGroupNpc *sleepSpawn = sleepNpc != NULL ? sleepNpc->getSpawnObj() : NULL;
		CAIVector center;
		const bool haveCenter = sleepSpawn != NULL && sleepSpawn->calcCenterPos(center);
		const bool atSleepPoint = haveCenter
			&& KAI_RUNTIME::kaiSleepArrivedAtPoint(sleepPoint != NULL, center.x().asDouble(), center.y().asDouble(),
				sleepPoint != NULL ? sleepPoint->X : 0.0, sleepPoint != NULL ? sleepPoint->Y : 0.0);
		if (!atSleepPoint)
		{
			if (haveCenter)
				nlinfo("KAI routine: group '%s' (%u:%u) arrival at %.1f,%.1f is not the sleep point '%s', despawn deferred tick %llu",
					binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, center.x().asDouble(), center.y().asDouble(),
					sleepWaypoint.c_str(), (unsigned long long)nowTick);
			else
				nlinfo("KAI routine: group '%s' (%u:%u) arrival without a group position, sleep point '%s', despawn deferred tick %llu",
					binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
					sleepWaypoint.c_str(), (unsigned long long)nowTick);
		}
		else
		{
			despawnSleepGroup(*instance, binding, nowTick);
			if (binding.SleepDespawned)
				return;
		}
	}
	if (arrival && binding.PatrolRegistered)
		patrolArrive(*instance, binding, nowTick);

	bool suppressHandlers = false;
	handleReactionEvent(*instance, *group, eventName, nowTick, suppressHandlers);
	if (eventName.compare(0, 11, "user_event_") == 0)
		handleChainEvent(*instance, eventName, nowTick);
	const bool previousInteractionActive = _InteractionSpeechActive;
	const bool previousInteractionAllowed = _InteractionSpeechAllowed;
	const SInteractionKey previousInteraction = _CurrentInteraction;
	if (interactionEvent)
	{
		_InteractionSpeechActive = false;
		_InteractionSpeechAllowed = true;
		if (TempPlayer != NULL)
		{
			_InteractionSpeechActive = true;
			_CurrentInteraction = SInteractionKey(instance->getInstanceNumber(), group->getAlias(),
				(uint32)TempPlayer->dataSetRow().getIndex());
			// Seconds x 10 in 32 bit can wrap the tick counter; compute in 64 bit
			// and clamp, so a large configured cooldown cannot silently vanish.
			const uint32 cooldownTicks = (uint32)std::min<uint64>((uint64)KaiInteractionSpeechCooldownSeconds.get() * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND, 0xFFFFFFFFu);
			const uint32 chance = KaiInteractionSpeechChance.get();
			const uint32 now = CTimeInterface::gameCycle();
			// NPC-137 gate order: cooldown first, then the chance roll (skipped
			// at 100), then the interruption check. A refused interaction does
			// not record the tick, so a later free click still speaks.
			bool refused = false;
			if (cooldownTicks > 0)
			{
				std::map<SInteractionKey, uint32>::iterator it = _InteractionSpeechTicks.find(_CurrentInteraction);
				if (it != _InteractionSpeechTicks.end() && (uint32)(now - it->second) < cooldownTicks)
					refused = true;
			}
			if (!refused && chance < 100 && CAIS::rand32(100) >= chance)
				refused = true;
			if (!refused && groupInterrupted(binding))
				refused = true;
			_InteractionSpeechAllowed = !refused;
			if (!refused)
			{
				_InteractionSpeechTicks[_CurrentInteraction] = now;
				if (_InteractionSpeechTicks.size() > 4096)
				{
					for (std::map<SInteractionKey, uint32>::iterator old = _InteractionSpeechTicks.begin();
						old != _InteractionSpeechTicks.end(); )
					{
						if ((uint32)(now - old->second) >= cooldownTicks)
							old = _InteractionSpeechTicks.erase(old);
						else
							++old;
					}
				}
			}
		}
	}

	// NPC-196/NPC-212: pick the episode this handler run speaks in and hand it
	// to the `say` natives, so the re-fired events of one fight speak one clear
	// call plus spaced follow-ups instead of one bubble per firing. Alarm lines
	// carry the attacker identity, so a fresh attacker gets its own call while
	// the same attacker does not trigger the same alarm line again.
	const KAI_SPEECH::EEpisodeKind previousEpisodeKind = _SpeechEpisodeKind;
	const uint32 previousSpeechAttackerKey = _SpeechAttackerKey;
	_SpeechEpisodeKind = speechEpisodeKind(eventName, group, danger, group->getAlias());
	_SpeechAttackerKey = 0;
	if (_SpeechEpisodeKind == KAI_SPEECH::KAI_SPEECH_EPISODE_ALARM)
	{
		// Attribution order as the witness: the combat report memory of the
		// group's bots first (NPC-208), then the group's aggro list, then the
		// player of the interaction, then the recent target memory.
		TDataSetRow attackerRow;
		CSmartPtr<CAIPlace const> attackerPlace(NULL);
		if (resolveVictimAttacker(dynamic_cast<CGroupNpc*>(group), attackerRow, attackerPlace, nowTick)
			&& !attackerRow.isNull())
			_SpeechAttackerKey = (uint32)attackerRow.getIndex();
		if (_SpeechAttackerKey == 0 && TempPlayer != NULL)
			_SpeechAttackerKey = (uint32)TempPlayer->dataSetRow().getIndex();
		if (_SpeechAttackerKey == 0)
		{
			const uint32 memorySeconds = KaiWitnessTargetMemorySeconds.get();
			if (memorySeconds > 0 && binding.LastTargetPlayerId != 0 && nowTick >= binding.LastTargetTick
				&& nowTick - binding.LastTargetTick <= (uint64)memorySeconds * 10)
				_SpeechAttackerKey = binding.LastTargetPlayerId;
		}
	}

	if (!suppressHandlers)
	{
		for (size_t i = 0; i < binding.Group.Handlers.size(); ++i)
		{
			const KAI_SCRIPT::SKaiCompiledHandler &handler = binding.Group.Handlers[i];
			if (handler.Event != eventName || handler.Code.isNull())
				continue;
			stateInstance->interpretCode(NULL, handler.Code);
		}
	}
	_SpeechEpisodeKind = previousEpisodeKind;
	_SpeechAttackerKey = previousSpeechAttackerKey;
	// NPC-109: capture what the handler bytecode wrote. Outside the handler
	// gate, so the group_despawned handlers are captured too.
	syncSavedVars(binding, stateInstance);

	if (interactionEvent)
	{
		_InteractionSpeechActive = previousInteractionActive;
		_InteractionSpeechAllowed = previousInteractionAllowed;
		_CurrentInteraction = previousInteraction;
	}
}

bool CKaiScriptRuntime::isGroupWatching(uint32 instanceNumber, uint32 groupAlias) const
{
	const SBinding *binding = findBinding(instanceNumber, groupAlias);
	return binding != NULL && binding->Watching;
}

bool CKaiScriptRuntime::isGroupOnPatrol(uint32 instanceNumber, uint32 groupAlias) const
{
	const SBinding *binding = findBinding(instanceNumber, groupAlias);
	return binding != NULL && binding->PatrolRegistered;
}

bool CKaiScriptRuntime::groupSleeping(const SBinding &binding) const
{
	if (binding.SleepDespawned)
		return true;
	if (binding.PendingPosture == KAI_POSTURE_REST)
		return true;
	if (!binding.Controller.hasSlot())
		return false;
	const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
	return row != NULL && kaiRoutineSleeping(true, row->Activity);
}

bool CKaiScriptRuntime::groupInterrupted(const SBinding &binding) const
{
	if (binding.Watching || binding.SceneId != 0 || binding.DangerThreatAlias != 0 || groupSleeping(binding))
		return true;
	map<uint32, KAI_DANGER::CKaiDangerResponses>::const_iterator dangerIt = _Dangers.find(binding.InstanceNumber);
	if (dangerIt != _Dangers.end() && dangerIt->second.inDanger(binding.GroupAlias))
		return true;
	return binding.Controller.hasSlot() && binding.Controller.isInterrupted();
}

bool CKaiScriptRuntime::isGroupFreeForSocial(uint32 instanceNumber, uint32 groupAlias) const
{
	const SBinding *binding = findBinding(instanceNumber, groupAlias);
	if (binding == NULL || groupInterrupted(*binding))
		return false;
	if (!binding->Controller.hasSlot())
		return true;
	const KAI_SCHEDULE::SKaiSlotRow *row = binding->Controller.slot().Row;
	if (row == NULL)
		return true;
	return KAI_ATTRACTION::isFreeTimeActivity(row->Activity);
}

sint32 CKaiScriptRuntime::playerWitnessScore(uint32 instanceNumber, uint32 groupAlias,
	uint32 playerIndex, uint64 nowTick)
{
	SBinding *binding = findBinding(instanceNumber, groupAlias);
	if (binding == NULL)
		return 0;
	return KAI_WITNESS::witnessScoreOf(binding->Gossip, playerIndex, nowTick);
}

bool CKaiScriptRuntime::isPlayerHostileToGroup(uint32 instanceNumber, uint32 groupAlias,
	uint32 playerIndex, uint64 nowTick)
{
	return KAI_WITNESS::hostile(playerWitnessScore(instanceNumber, groupAlias, playerIndex, nowTick));
}

bool CKaiScriptRuntime::consumeInteractionSpeech(CStateInstance *stateInstance)
{
	if (!_InteractionSpeechActive || stateInstance == NULL)
		return true;
	CGroup *group = stateInstance->getGroup();
	if (group == NULL)
		return true;
	CAIInstance *instance = group->getAIInstance();
	if (instance == NULL)
		return true;
	if (instance->getInstanceNumber() != _CurrentInteraction.InstanceNumber
		|| group->getAlias() != _CurrentInteraction.GroupAlias)
		return true;
	if (!KAI_RUNTIME::isLivingGroup(group))
		return false;
	const SBinding *binding = findBinding(instance->getInstanceNumber(), group->getAlias());
	if (binding != NULL && groupSleeping(*binding))
		return false;
	return _InteractionSpeechAllowed;
}

KAI_SPEECH::SThrottleConfig CKaiScriptRuntime::speechThrottleConfig() const
{
	KAI_SPEECH::SThrottleConfig config;
	const uint32 episodeSeconds = KaiSpeechEpisodeSeconds.get();
	config.EpisodeSeconds = episodeSeconds == 0 ? KAI_SPEECH::SThrottleConfig().EpisodeSeconds : episodeSeconds;
	config.FollowupSeconds = KaiSpeechFollowupSeconds.get();     // 0 = no gap
	config.MaxLines = KaiSpeechEpisodeMaxLines.get();            // 0 = unlimited
	config.DuplicateSeconds = KaiSpeechDuplicateSeconds.get();   // 0 = window off
	const uint32 alarmRetry = KaiSpeechAlarmRetrySeconds.get();
	config.AlarmRetrySeconds = alarmRetry == 0 ? KAI_SPEECH::SThrottleConfig().AlarmRetrySeconds : alarmRetry;
	const uint32 fearSeconds = KaiSpeechFearSeconds.get();
	config.FearSeconds = fearSeconds == 0 ? KAI_SPEECH::SThrottleConfig().FearSeconds : fearSeconds;
	return config;
}

bool CKaiScriptRuntime::gateScriptLine(const SBinding &binding, const string &lineKey,
	KAI_SPEECH::EEpisodeKind kind, bool episodeGate)
{
	if (lineKey.empty())
		return true; // nothing to identify the line with: speak as before
	const uint32 attackerKey = kind == KAI_SPEECH::KAI_SPEECH_EPISODE_ALARM ? _SpeechAttackerKey : 0;
	const KAI_SPEECH::ESpeechGate gate = _SpeechThrottle.allowUtterance(binding.InstanceNumber,
		binding.GroupAlias, kind, lineKey, currentRyzomTick(), speechThrottleConfig(), episodeGate, attackerKey);
	if (gate != KAI_SPEECH::KAI_SPEECH_ALLOW)
	{
		nldebug("KAI speech: group '%s' (%u:%u) drops a line in the %s episode (%s, NPC-212)",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
			KAI_SPEECH::episodeKindName(kind), KAI_SPEECH::speechGateName(gate));
		return false;
	}
	return true;
}

const CKaiScriptRuntime::SBinding *CKaiScriptRuntime::speechGateBinding(CStateInstance *stateInstance)
{
	if (stateInstance == NULL)
		return NULL;
	CGroup *group = stateInstance->getGroup();
	if (group == NULL)
		return NULL;
	CAIInstance *instance = group->getAIInstance();
	if (instance == NULL)
		return NULL;
	// A player interaction runs the NPC-137 click gate instead of this one.
	if (_InteractionSpeechActive
		&& _CurrentInteraction.InstanceNumber == instance->getInstanceNumber()
		&& _CurrentInteraction.GroupAlias == group->getAlias())
		return NULL;
	// Groups without a KAI script binding (legacy BRAF sheets) stay untouched.
	return findBinding(instance->getInstanceNumber(), group->getAlias());
}

bool CKaiScriptRuntime::consumeScriptSpeech(CStateInstance *stateInstance, const string &lineKey)
{
	uint32 ignoredStartBot = 0;
	return scriptSpeechSpeakers(stateInstance, lineKey, 1, ignoredStartBot) > 0;
}

uint32 CKaiScriptRuntime::scriptSpeechSpeakers(CStateInstance *stateInstance, const string &lineKey,
	uint32 botCount, uint32 &outStartBot)
{
	outStartBot = 0;
	if (botCount == 0)
		return 0;
	const SBinding *binding = speechGateBinding(stateInstance);
	if (binding == NULL)
		return botCount; // gate off or unbound group: every bot speaks, as before
	if (!gateScriptLine(*binding, lineKey, _SpeechEpisodeKind, true))
		return 0;
	uint32 speakers = KaiSpeechGroupSpeakers.get();
	if (speakers == 0)
		speakers = 1;
	if (speakers > botCount)
		speakers = botCount;
	outStartBot = _SpeechThrottle.speakerBotIndex(binding->InstanceNumber, binding->GroupAlias, botCount);
	return speakers;
}

bool CKaiScriptRuntime::ambientGroupBusyForSpeech(CAIInstance &aiInstance, uint32 groupAlias)
{
	const uint32 instanceNumber = aiInstance.getInstanceNumber();
	CKaiScriptRuntime &self = instance();
	const SBinding *binding = self.findBinding(instanceNumber, groupAlias);
	if (binding == NULL)
		return false;
	if (groupInFight(aiInstance.findGroup(groupAlias)))
		return true;
	KAI_DANGER::CKaiDangerResponses *danger = self.findDanger(instanceNumber);
	return danger != NULL && danger->inDanger(groupAlias);
}

bool CKaiScriptRuntime::ambientSpeechGate(CAIInstance &aiInstance, uint32 groupAlias,
	const string &lineKey)
{
	if (lineKey.empty())
		return true;
	CKaiScriptRuntime &self = instance();
	const uint32 instanceNumber = aiInstance.getInstanceNumber();
	// Click dialogue keeps the NPC-137 interaction gate, as for script say.
	if (self._InteractionSpeechActive && self._CurrentInteraction.InstanceNumber == instanceNumber
		&& self._CurrentInteraction.GroupAlias == groupAlias)
		return true;
	CGroup *group = aiInstance.findGroup(groupAlias);
	if (group == NULL)
		return true;
	KAI_SPEECH::EEpisodeKind kind = KAI_SPEECH::KAI_SPEECH_EPISODE_GENERAL;
	if (groupInFight(group))
		kind = KAI_SPEECH::KAI_SPEECH_EPISODE_FIGHT;
	else
	{
		KAI_DANGER::CKaiDangerResponses *danger = self.findDanger(instanceNumber);
		if (danger != NULL && danger->inDanger(groupAlias))
			kind = KAI_SPEECH::KAI_SPEECH_EPISODE_DANGER;
	}
	const KAI_SPEECH::ESpeechGate gate = self._SpeechThrottle.allowUtterance(instanceNumber,
		groupAlias, kind, lineKey, self.currentRyzomTick(), self.speechThrottleConfig(), true);
	if (gate != KAI_SPEECH::KAI_SPEECH_ALLOW)
	{
		nldebug("KAI speech: group alias %u (%u) drops an ambient line (%s, NPC-212)",
			groupAlias, instanceNumber, KAI_SPEECH::speechGateName(gate));
		return false;
	}
	return true;
}

CKaiScriptRuntime::SBinding *CKaiScriptRuntime::findBinding(uint32 instanceNumber, uint32 alias)
{
	unordered_map<SKey, uint32, SKeyHash>::iterator it = _BindingIndex.find(SKey(instanceNumber, alias));
	if (it == _BindingIndex.end())
		return NULL;
	return &_Bindings[it->second];
}

const CKaiScriptRuntime::SBinding *CKaiScriptRuntime::findBinding(uint32 instanceNumber, uint32 alias) const
{
	unordered_map<SKey, uint32, SKeyHash>::const_iterator it = _BindingIndex.find(SKey(instanceNumber, alias));
	if (it == _BindingIndex.end())
		return NULL;
	return &_Bindings[it->second];
}

const vector<uint32> *CKaiScriptRuntime::instanceBindingIndices(uint32 instanceNumber) const
{
	map<uint32, vector<uint32> >::const_iterator it = _InstanceBindings.find(instanceNumber);
	if (it == _InstanceBindings.end())
		return NULL;
	return &it->second;
}

void CKaiScriptRuntime::indexBinding(const SKey &key, uint32 bindingIndex)
{
	vector<uint32> &bindings = _InstanceBindings[key.InstanceNumber];
	size_t pos = 0;
	while (pos < bindings.size() && _Bindings[bindings[pos]].GroupAlias < key.GroupAlias)
		++pos;
	if (pos < bindings.size() && _Bindings[bindings[pos]].GroupAlias == key.GroupAlias)
		bindings[pos] = bindingIndex;
	else
		bindings.insert(bindings.begin() + pos, bindingIndex);
}

void CKaiScriptRuntime::unindexBinding(uint32 instanceNumber, uint32 alias)
{
	map<uint32, vector<uint32> >::iterator it = _InstanceBindings.find(instanceNumber);
	if (it == _InstanceBindings.end())
		return;
	vector<uint32> &bindings = it->second;
	for (size_t i = 0; i < bindings.size(); ++i)
	{
		if (_Bindings[bindings[i]].GroupAlias != alias)
			continue;
		bindings.erase(bindings.begin() + i);
		break;
	}
	if (bindings.empty())
		_InstanceBindings.erase(it);
}

CKaiScriptRuntime::SStableBinding *CKaiScriptRuntime::allocateStableBinding()
{
	// AUDIT-154: a released slot comes back from the free list.
	if (!_FreeStableSlots.empty())
	{
		SStableBinding *slot = _FreeStableSlots.back();
		_FreeStableSlots.pop_back();
		return slot;
	}
	if (_StableBindingCount % KAI_STABLE_BINDING_BLOCK_SIZE == 0)
		_StableBindingBlocks.push_back(std::unique_ptr<SStableBinding[]>(new SStableBinding[KAI_STABLE_BINDING_BLOCK_SIZE]));
	const size_t block = _StableBindingCount / KAI_STABLE_BINDING_BLOCK_SIZE;
	const size_t slot = _StableBindingCount % KAI_STABLE_BINDING_BLOCK_SIZE;
	++_StableBindingCount;
	return &_StableBindingBlocks[block][slot];
}

void CKaiScriptRuntime::clearStableBindings()
{
	_StableBindingBlocks.clear();
	_StableBindingCount = 0;
	_FreeStableSlots.clear(); // AUDIT-154: the freed slots belong to these blocks
}

// AUDIT-154: append a new binding, or rebuild a freed slot in place. The
// rebuild destroys the released entry and reconstructs it in its own storage,
// so indices never shift and every index below _Bindings.size() stays a live
// object (the key index, the per-instance lists and clear() rely on that).
uint32 CKaiScriptRuntime::constructBinding(SStableBinding &stable)
{
	if (!_FreeBindingIndices.empty())
	{
		const uint32 index = _FreeBindingIndices.back();
		_FreeBindingIndices.pop_back();
		_Bindings[index].~SBinding();
		new (&_Bindings[index]) SBinding(stable);
		// AUDIT-154: the new tenant must not inherit the routine state of the
		// slot. setSchedule(NULL) clears schedule, slot, interrupt flag and
		// alias; bindScript re-attaches the schedule when the script has one.
		stable.Controller.setSchedule(NULL, 0);
		stable.PatrolPlan = KAI_PATROL::SKaiPatrolPlan();
		return index;
	}
	_Bindings.emplace_back(stable);
	return (uint32)_Bindings.size() - 1;
}

void CKaiScriptRuntime::eraseBindingAt(uint32 bindingIndex)
{
	if (bindingIndex >= _Bindings.size())
		return;
	const SBinding &binding = _Bindings[bindingIndex];
	const SKey key(binding.InstanceNumber, binding.GroupAlias);
	unindexBinding(key.InstanceNumber, key.GroupAlias);
	_BindingIndex.erase(key);
	// AUDIT-154: entries keep their index (external registrations hold
	// pointers into the stable blocks, and the per-instance lists and the key
	// index hold binding indices). The entry stays constructed and the stable
	// slot keeps its payload until constructBinding reuses them, so code that
	// still holds references to a just-released binding reads valid memory.
	_FreeStableSlots.push_back(binding.Stable);
	_FreeBindingIndices.push_back(bindingIndex);
}

// AUDIT-153: unregister one binding completely. bindScript runs it before it
// replaces a binding, forgetGroup runs it when the group object is destroyed.
// Persisted state (saved variables of NPC-109, gossip digest of NPC-67b) is
// keyed by (instance, alias) and stays: it belongs to the AI script data
// manager store, and a rebind must find it.
void CKaiScriptRuntime::releaseBinding(CAIInstance &instance, uint32 bindingIndex, bool resumeRoutine, const char *reason)
{
	if (bindingIndex >= _Bindings.size())
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint32 alias = _Bindings[bindingIndex].GroupAlias;
	if (_Bindings[bindingIndex].SceneId != 0)
		abortScene(instance, _Bindings[bindingIndex].SceneId, currentRyzomTick(), resumeRoutine, reason);
	KAI_DEATH_NOTICE::CKaiDeathNotices *deathNotices = findDeathNotices(instanceNumber);
	if (deathNotices != NULL)
	{
		const uint64 deathTick = currentRyzomTick();
		vector<KAI_DEATH_NOTICE::SKaiDeathRelease> released;
		if (deathNotices->isParticipating(alias))
			deathNotices->removeParticipant(alias, deathTick, released);
		if (!released.empty())
			processDeathReleases(instance, deathTick, released, alias);
		released.clear();
		deathNotices->cleanupCorpse(alias, deathTick, released);
		if (!released.empty())
			processDeathReleases(instance, deathTick, released, alias);
	}
	// find, not reactionsFor: teardown must not create a gate that was never used.
	map<uint32, KAI_REACTION::CKaiReactions>::iterator reactionIt = _Reactions.find(instanceNumber);
	if (reactionIt != _Reactions.end())
		reactionIt->second.unregisterNpc(alias);
	KAI_DANGER::CKaiDangerResponses *oldDanger = findDanger(instanceNumber);
	if (oldDanger != NULL)
		oldDanger->unregisterNpc(alias);
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instanceNumber);
	if (guardIt != _GuardPosts.end())
		guardIt->second.unregisterGuard(alias);
	reliefUnbind(instanceNumber, alias);
	const uint64 releaseTick = currentRyzomTick();
	resetRunBoost(instance, _Bindings[bindingIndex], reason, releaseTick);
	KAI_GUARD_WAKE::CKaiGuardWakes *wakes = findGuardWakes(instanceNumber);
	if (wakes != NULL)
		wakes->forgetGuard(alias);
	releaseGuardResponses(instance, alias, releaseTick);
	stopPatrol(instance, _Bindings[bindingIndex], currentRyzomTick());
	// NPC-214: a bound group leaving takes its seat with it
	releaseSeat(_Bindings[bindingIndex], currentRyzomTick());
	instance.kaiScheduleRunner().unregisterNpc(alias);
	vector<KAI_ATTRACTION::SKaiAttractionRelease> dropped;
	instance.kaiAttractions().removeNpc(alias, currentRyzomTick(), dropped);
	// AUDIT-150: the chatter registration came in with the binding, so it
	// leaves with it.
	instance.kaiAmbient().detachNpc(alias);
	_HotReload.unwatchGroup(instanceNumber, alias);
	_SpeechThrottle.forget(instanceNumber, alias); // NPC-196: a rebind starts clean
	eraseBindingAt(bindingIndex);
}

void CKaiScriptRuntime::forgetGroup(CAIInstance &instance, uint32 groupAlias)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	const SKey key(instanceNumber, groupAlias);
	unordered_map<SKey, uint32, SKeyHash>::iterator it = _BindingIndex.find(key);
	if (it == _BindingIndex.end())
		return; // the group never had a KAI script
	const uint32 bindingIndex = it->second;
	const string groupName = _Bindings[bindingIndex].GroupName;
	// The group is dying: no routine resume, the scene and patrol state of the
	// instance simply loses its participant.
	releaseBinding(instance, bindingIndex, false, "group destroyed");
	nlinfo("KAI script: group '%s' (%u:%u) unbound, the group was destroyed (AUDIT-153)",
		groupName.c_str(), instanceNumber, groupAlias);
}

void CKaiScriptRuntime::forgetInstance(CAIInstance &instance)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	_HotReload.unwatchInstance(instanceNumber);
	// The bindings of the instance are already gone here: ~CAIInstance clears
	// _Managers, the smart pointer container deletes the managers, ~CManager
	// deletes its groups and their destructors drop their bindings. What nothing
	// ever drops is the state keyed by the instance number alone.
	_InstanceBindings.erase(instanceNumber);
	_PatrolInstances.erase(instanceNumber);
	_Reactions.erase(instanceNumber);
	_GuardPosts.erase(instanceNumber);
	_ReliefStates.erase(instanceNumber);
	_SceneInstances.erase(instanceNumber);
	_EventChains.erase(instanceNumber);
	_Dangers.erase(instanceNumber);
	_DeathNotices.erase(instanceNumber);
	_DeathNextPollTick.erase(instanceNumber);
	_GuardWakes.erase(instanceNumber);
	_FightAwarenessNextScanTick.erase(instanceNumber);
	_LastGossipExchangeTick.erase(instanceNumber);
}

void CKaiScriptRuntime::updateAttractions(CAIInstance &instance, uint64 nowRyzomTick)
{
	if (KaiBudgetWiring > 0)
	{
		// Wiring on (NPC-58b): the claim search work goes through the budget
		// queue. Only instances with an active attraction enqueue, so an
		// idle service does not pump entries.
		KAI_ATTRACTION::CKaiAttractionManager &attractions = instance.kaiAttractions();
		if (attractions.activeEventCount() == 0 && attractions.viewerCount() == 0)
			return;
		enqueueBudgetTask(instance.getInstanceNumber(), KAI_BUDGET_TASK_ATTRACTION);
		return;
	}
	runAttractions(instance, nowRyzomTick);
}

void CKaiScriptRuntime::runAttractions(CAIInstance &instance, uint64 nowRyzomTick)
{
	KAI_ATTRACTION::CKaiAttractionManager &attractions = instance.kaiAttractions();
	if (attractions.activeEventCount() == 0 && attractions.viewerCount() == 0)
		return;

	_AttractionReleased.clear();
	attractions.update(nowRyzomTick, _AttractionReleased);
	processAttractionReleases(instance, nowRyzomTick, _AttractionReleased);

	if (!attractions.wantsViewers(nowRyzomTick))
		return;

	_AttractionCandidates.clear();
	collectAttractionCandidates(instance, _AttractionCandidates);
	_AttractionAssignments.clear();
	attractions.assignViewers(nowRyzomTick, _AttractionCandidates, _AttractionAssignments);
	processAttractionAssignments(instance, nowRyzomTick, _AttractionAssignments);
}

// Budget wiring (NPC-58b). With KaiBudgetWiring 0 the ambient and attraction
// hooks below call directly, byte-identical to the behavior before the
// wiring; the queue stays empty and untouched.
void CKaiScriptRuntime::tickAmbient(CAIInstance &instance, uint64 nowRyzomTick)
{
	if (KaiBudgetWiring == 0)
	{
		instance.kaiAmbient().update(instance, nowRyzomTick);
		return;
	}
	enqueueBudgetTask(instance.getInstanceNumber(), KAI_BUDGET_TASK_AMBIENT);
	drainBudget();
}

void CKaiScriptRuntime::enqueueBudgetTask(uint32 instanceNumber, TKaiBudgetTask task)
{
	if (!_BudgetReady)
	{
		_Budget.init(0); // pool allocated once, size KaiBudgetQueueSize
		_BudgetReady = true;
		nlinfo("KAI budget wiring on: chatter and attraction work queue with %u us budget per tick",
			(uint32)KaiBudgetMicroseconds);
	}
	_Budget.enqueue(instanceNumber, task);
}

void CKaiScriptRuntime::drainBudget()
{
	if (!_BudgetReady || _Budget.empty())
		return;
	const uint32 drained = _Budget.runBudget(0, *this);
	if (drained != 0 && _BudgetFirstTask)
	{
		_BudgetFirstTask = false;
		nlinfo("KAI budget wiring first drain: drained %" NL_I64 "u dropped %" NL_I64 "u pending %u",
			_Budget.drained(), _Budget.dropped(), _Budget.pending());
	}
}

bool CKaiScriptRuntime::processEntry(const TKaiBudgetEntry &entry)
{
	CAIInstance *instance = CAIS::instance().getAIInstance(entry.Instance);
	if (!instance)
		return false; // instance gone: drop the entry
	if (entry.Task == KAI_BUDGET_TASK_AMBIENT)
	{
		instance->kaiAmbient().update(*instance, currentRyzomTick());
		return true;
	}
	if (entry.Task == KAI_BUDGET_TASK_ATTRACTION)
	{
		runAttractions(*instance, currentRyzomTick());
		return true;
	}
	return false; // unknown task id
}

void CKaiScriptRuntime::collectAttractionCandidates(CAIInstance &instance, vector<KAI_ATTRACTION::SKaiAttractionCandidate> &out)
{
	ensureScenesLoaded();
	const uint32 instanceNumber = instance.getInstanceNumber();
	KAI_ATTRACTION::CKaiAttractionManager &attractions = instance.kaiAttractions();
	const vector<uint32> *bindings = instanceBindingIndices(instanceNumber);
	if (bindings == NULL)
		return;
	const uint64 nowTick = currentRyzomTick();
	for (size_t i = 0; i < bindings->size(); ++i)
	{
		const SBinding &binding = _Bindings[(*bindings)[i]];
		if (binding.Watching || binding.SceneId != 0)
			continue;
		// A free-time NPC reserved for an open scene window must not be
		// pulled away as an attraction viewer; otherwise the scene never sees
		// all participants free at once.
		if (isSceneParticipantAt(binding.GroupAlias, nowTick))
			continue;
		if (!binding.Controller.hasSlot() || binding.Controller.isInterrupted())
			continue;
		const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
		if (row == NULL || !KAI_ATTRACTION::isFreeTimeActivity(row->Activity))
			continue;

		KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
		if (KAI_ROLES::roleFromName(binding.Group.Role, role) && KAI_ROLES::isAnchoredRole(role))
			continue;
		if (attractions.isWatching(binding.GroupAlias))
			continue;

		CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
		if (group == NULL)
			continue;
		CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
		if (spawnGroup == NULL)
			continue;
		CAIVector pos;
		if (!spawnGroup->calcCenterPos(pos))
			continue;

		KAI_ATTRACTION::SKaiAttractionCandidate candidate;
		candidate.Alias = binding.GroupAlias;
		candidate.X = pos.x().asDouble();
		candidate.Y = pos.y().asDouble();
		candidate.Free = true;
		out.push_back(candidate);
	}
}

void CKaiScriptRuntime::processAttractionAssignments(CAIInstance &instance, uint64 nowTick,
	const vector<KAI_ATTRACTION::SKaiAttractionAssignment> &assignments)
{
	if (assignments.empty())
		return;
	KAI_ATTRACTION::CKaiAttractionManager &attractions = instance.kaiAttractions();
	for (size_t i = 0; i < assignments.size(); ++i)
	{
		const KAI_ATTRACTION::SKaiAttractionAssignment &assignment = assignments[i];
		SBinding *binding = findBinding(instance.getInstanceNumber(), assignment.Alias);
		CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance.findGroup(assignment.Alias));
		CSpawnGroupNpc *spawnGroup = group != NULL ? group->getSpawnObj() : NULL;
		if (binding == NULL || group == NULL || spawnGroup == NULL)
		{
			vector<KAI_ATTRACTION::SKaiAttractionRelease> dropped;
			attractions.releaseViewer(assignment.Alias, nowTick, dropped, true);
			continue;
		}

		binding->Controller.interrupt(nowTick);
		binding->Watching = true;
		binding->WatchingEventId = assignment.EventId;
		binding->WatchingArrived = false;
		binding->NextViewerEmoteTick = 0;
		binding->ViewerEmoteCount = 0;
		KAI_DANGER::CKaiDangerResponses *danger = findDanger(binding->InstanceNumber);
		if (danger != NULL)
			danger->setAttractionViewer(binding->GroupAlias, true);
		binding->HasApplied = false;
		binding->LastRow = 0;
		binding->PendingSit = false;
		applyMealOutfit(group, false);
		// NPC-213: leaving the routine to watch ends a swim slot.
		applySwimOutfit(group, false, NLMISC::CSheetId::Unknown);
		applyJogging(*binding, group, spawnGroup, false, "attraction", nowTick);
		CAILogicActionSitDownHelper::standUp(group);
		moveGroupTo(group, SWaypoint(assignment.TargetX, assignment.TargetY), 1.0);
		nlinfo("KAI attraction: group '%s' (%u:%u) leaves routine to watch event %u at spot %u (%f,%f)",
			binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
			assignment.EventId, assignment.SpotId, assignment.TargetX, assignment.TargetY);
	}
}

void CKaiScriptRuntime::processAttractionReleases(CAIInstance &instance, uint64 nowTick,
	const vector<KAI_ATTRACTION::SKaiAttractionRelease> &releases)
{
	for (size_t i = 0; i < releases.size(); ++i)
	{
		const KAI_ATTRACTION::SKaiAttractionRelease &release = releases[i];
		SBinding *binding = findBinding(instance.getInstanceNumber(), release.Alias);
		if (binding == NULL || !binding->Watching)
			continue;

		binding->Watching = false;
		binding->WatchingEventId = 0;
		binding->WatchingArrived = false;
		binding->NextViewerEmoteTick = 0;
		binding->ViewerEmoteCount = 0;
		KAI_DANGER::CKaiDangerResponses *danger = findDanger(binding->InstanceNumber);
		if (danger != NULL)
			danger->setAttractionViewer(binding->GroupAlias, false);

		const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
		const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
		const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
		binding->Controller.setRyzomDay(day);
		binding->Controller.resume(minute, dayType, nowTick);
		// Force the routine slot valid now to be applied again: the spot
		// and waypoint are chosen from the clock at release time.
		binding->HasApplied = true;
		binding->LastRow = (size_t)-1;
		applyRoutineSlot(*binding, instance, nowTick);
		nlinfo("KAI attraction: group '%s' (%u:%u) returns to routine from event %u at %02u:%02u",
			binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
			release.EventId, minute / 60, minute % 60);
	}
}

void CKaiScriptRuntime::handleAttractionEvent(CAIInstance &instance, CGroup &group, const string &eventName, uint64 nowTick)
{
	KAI_ATTRACTION::CKaiAttractionManager &attractions = instance.kaiAttractions();
	if (eventName == "group_attack_end")
	{
		vector<KAI_ATTRACTION::SKaiAttractionRelease> released;
		if (attractions.endEvent(group.getAlias(), nowTick, released))
			processAttractionReleases(instance, nowTick, released);
		return;
	}
	if (eventName == "group_despawned")
	{
		vector<KAI_ATTRACTION::SKaiAttractionRelease> released;
		if (attractions.endEvent(group.getAlias(), nowTick, released))
			processAttractionReleases(instance, nowTick, released);
		SBinding *binding = findBinding(instance.getInstanceNumber(), group.getAlias());
		if (binding != NULL && binding->Watching)
		{
			vector<KAI_ATTRACTION::SKaiAttractionRelease> dropped;
			attractions.removeNpc(group.getAlias(), nowTick, dropped);
			binding->Watching = false;
			binding->WatchingEventId = 0;
			binding->WatchingArrived = false;
			binding->NextViewerEmoteTick = 0;
			binding->ViewerEmoteCount = 0;
			KAI_DANGER::CKaiDangerResponses *danger = findDanger(binding->InstanceNumber);
			if (danger != NULL)
				danger->setAttractionViewer(binding->GroupAlias, false);
			binding->Controller.stop(nowTick);
			binding->HasApplied = false;
			binding->LastRow = 0;
		}
		return;
	}
	if (eventName != "bot_begin_fight" && eventName != "group_under_attack")
		return;

	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(&group);
	if (npc == NULL)
		return;
	CSpawnGroupNpc *spawnGroup = npc->getSpawnObj();
	if (spawnGroup == NULL)
		return;
	CAIVector pos;
	if (!spawnGroup->calcCenterPos(pos))
		return;

	const KAI_ATTRACTION::SKaiAttractionParams params = makeAttractionParams(KaiAttractionRadius.get(),
		KaiAttractionStandRadius.get(), KaiAttractionCapacity.get(), KaiAttractionDurationSeconds.get(),
		KaiAttractionWatchSeconds.get(), KaiAttractionCooldownSeconds.get());

	const uint32 eventId = group.getAlias();
	if (attractions.startEvent(eventId, pos.x().asDouble(), pos.y().asDouble(), params, nowTick))
	{
		nlinfo("KAI attraction: fight at group '%s' (%u) starts event %u, radius %f m, %u spots, %llu ticks",
			group.getName().c_str(), eventId, eventId, params.Radius, params.Capacity,
			(unsigned long long)params.DurationTicks);
	}
}

void CKaiScriptRuntime::logWorldStateFlags()
{
	if (_WorldStateLogged)
		return;
	_WorldStateLogged = true;
	vector<pair<string, string> > flags;
	CKaiWorldState::instance().listFlags(flags);
	nlinfo("KAI world state: read %u flags from set '%s' before schedule tables load",
		(uint32)flags.size(), CKaiWorldState::FLAG_SET);
	for (size_t i = 0; i < flags.size(); ++i)
	{
		nlinfo("KAI world state: flag '%s' value='%s'",
			flags[i].first.c_str(), flags[i].second.c_str());
	}
}

void CKaiScriptRuntime::ensureChainsLoaded()
{
	if (_ChainsLoaded)
		return;
	_ChainsLoaded = true;
	const string list = trimField(KaiEventChainFile.get());
	if (list.empty())
	{
		nlinfo("KAI chain: KaiEventChainFile empty, event chains off (NPC-63b)");
		return;
	}
	size_t pos = 0;
	while (pos <= list.size())
	{
		size_t end = list.find_first_of(";,", pos);
		if (end == string::npos)
			end = list.size();
		const string path = trimField(list.substr(pos, end - pos));
		pos = end + 1;
		if (path.empty())
			continue;
		string text;
		string error;
		if (!readTextFile(path, text, error))
		{
			nlwarning("KAI chain: chain file '%s' rejected: %s", path.c_str(), error.c_str());
			continue;
		}
		KAI_EVENT_CHAIN::SKaiRegionChain chain;
		if (!KAI_EVENT_CHAIN::parseChain(text, path, chain, error))
		{
			nlwarning("KAI chain: chain file '%s' rejected: %s", path.c_str(), error.c_str());
			continue;
		}
		_ChainDefs.push_back(chain);
		nlinfo("KAI chain: loaded chain '%s' rules=%u from '%s' (NPC-63b)",
			chain.Name.c_str(), (uint32)chain.Rules.size(), path.c_str());
	}
	nlinfo("KAI chain: loaded %u chains from '%s'", (uint32)_ChainDefs.size(), list.c_str());
}

CKaiScriptRuntime::SInstanceChains &CKaiScriptRuntime::chainsFor(uint32 instanceNumber)
{
	map<uint32, SInstanceChains>::iterator it = _EventChains.find(instanceNumber);
	if (it != _EventChains.end())
		return it->second;
	SInstanceChains &state = _EventChains[instanceNumber];
	state.Runtime = this;
	state.InstanceNumber = instanceNumber;
	state.Runner.setVars(CAIScriptDataManager::getInstance());
	state.Runner.setCallback(&CKaiScriptRuntime::chainCallback, &state);
	return state;
}

void CKaiScriptRuntime::chainCallback(void *context, uint32 chainId, uint8 oldState, uint8 newState)
{
	SInstanceChains *state = static_cast<SInstanceChains*>(context);
	if (state != NULL && state->Runtime != NULL)
		state->Runtime->handleChainTransition(*state, chainId, oldState, newState, currentRyzomTick());
}

void CKaiScriptRuntime::ensureInstanceChains(CAIInstance &instance, uint64 nowTick)
{
	ensureChainsLoaded();
	if (_ChainDefs.empty())
		return;
	SInstanceChains &state = chainsFor(instance.getInstanceNumber());
	if (!state.Chains.empty())
		return;
	for (size_t i = 0; i < _ChainDefs.size(); ++i)
	{
		SChainRuntime &runtimeChain = state.Chains[(uint32)i];
		runtimeChain.Def = _ChainDefs[i];
		const uint32 id = state.Runner.registerChain(&runtimeChain.Def, nowTick, &CKaiWorldState::instance());
		if (id == 0)
		{
			nlwarning("KAI chain: instance %u could not register chain '%s'",
				instance.getInstanceNumber(), runtimeChain.Def.Name.c_str());
			continue;
		}
		runtimeChain.Id = id;
		for (size_t r = 0; r < runtimeChain.Def.Rules.size(); ++r)
		{
			const KAI_EVENT_CHAIN::SKaiChainRule &rule = runtimeChain.Def.Rules[r];
			if (rule.Trigger == KAI_EVENT_CHAIN::KAI_CHAIN_TRIGGER_VAR)
				runtimeChain.LastVars[rule.TriggerVar] = state.Runner.variableValue(id, rule.TriggerVar);
		}
		nlinfo("KAI chain: instance %u registered chain '%s' id %u rules %u",
			instance.getInstanceNumber(), runtimeChain.Def.Name.c_str(), id, (uint32)runtimeChain.Def.Rules.size());
	}
}

void CKaiScriptRuntime::handleChainEvent(CAIInstance &instance, const string &eventName, uint64 nowTick)
{
	if (eventName.size() <= 11)
		return;
	uint32 eventIndex = 0;
	for (size_t i = 11; i < eventName.size(); ++i)
	{
		if (eventName[i] < '0' || eventName[i] > '9')
			return;
		eventIndex = eventIndex * 10 + (uint32)(eventName[i] - '0');
	}
	if (eventIndex > KAI_EVENT_CHAIN::KAI_CHAIN_MAX_EVENT_INDEX)
		return;
	ensureInstanceChains(instance, nowTick);
	map<uint32, SInstanceChains>::iterator it = _EventChains.find(instance.getInstanceNumber());
	if (it == _EventChains.end())
		return;
	SInstanceChains &state = it->second;
	for (map<uint32, SChainRuntime>::iterator c = state.Chains.begin(); c != state.Chains.end(); ++c)
	{
		if (c->second.Id != 0)
			state.Runner.fireEvent(c->second.Id, (uint8)eventIndex, nowTick);
	}
}

void CKaiScriptRuntime::updateChains(CAIInstance &instance, uint64 nowTick)
{
	if (_ChainsLoaded && _ChainDefs.empty())
		return;
	ensureInstanceChains(instance, nowTick);
	if (_ChainDefs.empty())
		return;
	map<uint32, SInstanceChains>::iterator it = _EventChains.find(instance.getInstanceNumber());
	if (it == _EventChains.end())
		return;
	SInstanceChains &state = it->second;
	// Script dataSetVar writes go straight into the persistence; detect the
	// changed chain variables and forward them as variableChanged rules. The
	// detection reads one persistent variable per VAR trigger rule, so with
	// KaiChainVarPollIntervalSeconds set it runs on that interval instead of on
	// every tick (AUDIT-144 OPT-B / R2). A variable a chain itself writes with
	// setVariable is forwarded immediately and does not wait for the poll.
	const uint32 pollSeconds = KaiChainVarPollIntervalSeconds.get();
	const bool pollVars = (pollSeconds == 0) || (nowTick >= state.NextVarPollTick);
	if (pollVars)
		state.NextVarPollTick = nowTick + (uint64)pollSeconds * 10;
	for (map<uint32, SChainRuntime>::iterator c = state.Chains.begin(); c != state.Chains.end(); ++c)
	{
		SChainRuntime &runtimeChain = c->second;
		if (runtimeChain.Id == 0)
			continue;
		if (pollVars)
		{
			for (size_t r = 0; r < runtimeChain.Def.Rules.size(); ++r)
			{
				const KAI_EVENT_CHAIN::SKaiChainRule &rule = runtimeChain.Def.Rules[r];
				if (rule.Trigger != KAI_EVENT_CHAIN::KAI_CHAIN_TRIGGER_VAR)
					continue;
				const string current = state.Runner.variableValue(runtimeChain.Id, rule.TriggerVar);
				map<string, string>::iterator seen = runtimeChain.LastVars.find(rule.TriggerVar);
				if (seen == runtimeChain.LastVars.end())
					runtimeChain.LastVars[rule.TriggerVar] = current;
				else if (seen->second != current)
				{
					seen->second = current;
					state.Runner.variableChanged(runtimeChain.Id, rule.TriggerVar, nowTick);
				}
			}
		}
		state.Runner.update(nowTick);
	}
}

void CKaiScriptRuntime::handleChainTransition(SInstanceChains &state, uint32 chainId, uint8 oldState, uint8 newState, uint64 nowTick)
{
	const char *chainName = "?";
	for (map<uint32, SChainRuntime>::iterator c = state.Chains.begin(); c != state.Chains.end(); ++c)
	{
		if (c->second.Id == chainId)
		{
			chainName = c->second.Def.Name.c_str();
			break;
		}
	}
	nlinfo("KAI chain: instance %u chain '%s' (%u) state %s -> %s tick %llu",
		state.InstanceNumber, chainName, chainId,
		KAI_EVENT_CHAIN::stateName(oldState), KAI_EVENT_CHAIN::stateName(newState),
		(unsigned long long)nowTick);
	CAIInstance *instance = CAIS::instance().getAIInstance(state.InstanceNumber);
	if (instance == NULL)
		return;
	vector<CGroupNpc*> targets;
	const string configured = trimField(KaiEventChainGroup.get());
	if (!configured.empty())
	{
		vector<CGroup*> groups;
		instance->findGroup(groups, configured);
		if (groups.empty())
		{
			const uint32 alias = (uint32)atoi(configured.c_str());
			if (alias != 0)
			{
				CGroup *group = instance->findGroup(alias);
				if (group != NULL)
					groups.push_back(group);
			}
		}
		for (size_t i = 0; i < groups.size(); ++i)
		{
			CGroupNpc *npc = dynamic_cast<CGroupNpc*>(groups[i]);
			if (npc != NULL)
				targets.push_back(npc);
		}
	}
	else
	{
		const vector<uint32> *bindings = instanceBindingIndices(state.InstanceNumber);
		if (bindings != NULL)
		{
			for (size_t i = 0; i < bindings->size(); ++i)
			{
				CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance->findGroup(_Bindings[(*bindings)[i]].GroupAlias));
				if (npc != NULL)
					targets.push_back(npc);
			}
		}
	}
	for (size_t i = 0; i < targets.size(); ++i)
		targets[i]->setEvent(KAI_EVENT_CHAIN::KAI_USER_EVENT_CHAIN);
	nlinfo("KAI chain: instance %u chain '%s' fired user_event_%u on %u group(s)",
		state.InstanceNumber, chainName, (uint32)KAI_EVENT_CHAIN::KAI_USER_EVENT_CHAIN, (uint32)targets.size());
}

void CKaiScriptRuntime::ensurePatrolAssignments()
{
	if (_PatrolAssignmentsLoaded)
		return;
	string error;
	loadPatrolAssignments(error);
}

bool CKaiScriptRuntime::loadPatrolAssignments(string &error)
{
	_PatrolAssignments.clear();
	_PatrolAssignmentsLoaded = true;
	const string path = trimField(KaiPatrolFile.get());
	if (path.empty())
	{
		nlinfo("KAI patrol: KaiPatrolFile empty, patrol off (NPC-60b)");
		return true;
	}
	string text;
	if (!readTextFile(path, text, error))
	{
		nlwarning("KAI patrol: assignment table rejected: %s", error.c_str());
		return false;
	}
	if (!KAI_PATROL::parseAssignments(text, path, _PatrolAssignments, error))
	{
		nlwarning("KAI patrol: assignment table rejected: %s", error.c_str());
		_PatrolAssignments.clear();
		return false;
	}
	nlinfo("KAI patrol: loaded %u assignments from '%s' (NPC-60b)",
		(uint32)_PatrolAssignments.size(), path.c_str());
	return true;
}

bool CKaiScriptRuntime::configurePatrol(SBinding &binding)
{
	ensurePatrolAssignments();
	binding.HasPatrol = false;
	binding.PatrolRoute.clear();
	binding.PatrolRouteNames.clear();
	binding.PatrolPlanFile.clear();
	binding.PatrolPaused = false;
	const string aliasText = toString(binding.GroupAlias);
	for (size_t i = 0; i < _PatrolAssignments.size(); ++i)
	{
		const KAI_PATROL::SKaiPatrolAssignment &assignment = _PatrolAssignments[i];
		if (assignment.Target != binding.GroupName && assignment.Target != aliasText)
			continue;
		string text;
		string error;
		if (!readTextFile(assignment.PlanFile, text, error))
		{
			nlwarning("KAI patrol: group '%s' plan '%s' rejected: %s",
				binding.GroupName.c_str(), assignment.PlanFile.c_str(), error.c_str());
			return false;
		}
		KAI_PATROL::SKaiPatrolPlan plan;
		if (!KAI_PATROL::parsePlan(text, assignment.PlanFile, plan, error))
		{
			nlwarning("KAI patrol: group '%s' plan rejected: %s",
				binding.GroupName.c_str(), error.c_str());
			return false;
		}
		if (plan.Points.size() != assignment.Route.size())
		{
			nlwarning("KAI patrol: group '%s' route has %u waypoints for %u plan points",
				binding.GroupName.c_str(), (uint32)assignment.Route.size(), (uint32)plan.Points.size());
			return false;
		}
		binding.PatrolRoute.clear();
		for (size_t p = 0; p < assignment.Route.size(); ++p)
		{
			const SWaypoint *waypoint = findWaypoint(assignment.Route[p]);
			if (waypoint == NULL)
			{
				nlwarning("KAI patrol: group '%s' route waypoint '%s' not found in the waypoint table",
					binding.GroupName.c_str(), assignment.Route[p].c_str());
				binding.PatrolRoute.clear();
				return false;
			}
			binding.PatrolRoute.push_back(*waypoint);
		}
		binding.PatrolRouteNames = assignment.Route;
		binding.PatrolPlanFile = assignment.PlanFile;
		binding.PatrolPlan = plan;
		binding.HasPatrol = true;
		nlinfo("KAI patrol: group '%s' (%u) assigned plan '%s' points=%u gate=work-route (NPC-60b/NPC-187)",
			binding.GroupName.c_str(), binding.GroupAlias, assignment.PlanFile.c_str(),
			(uint32)plan.Points.size());
		return true;
	}
	return false;
}

CKaiScriptRuntime::SInstancePatrol &CKaiScriptRuntime::patrolState(CAIInstance &instance)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instanceNumber);
	if (it != _PatrolInstances.end())
		return it->second;
	SInstancePatrol &state = _PatrolInstances[instanceNumber];
	state.Runtime = this;
	state.InstanceNumber = instanceNumber;
	state.Runner.setCallback(&CKaiScriptRuntime::patrolCallback, &state);
	return state;
}

bool CKaiScriptRuntime::startPatrol(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	if (!binding.HasPatrol)
		return false;
	if (binding.PatrolRegistered)
		return true;
	SInstancePatrol &state = patrolState(instance);
	for (size_t i = 0; i < binding.PatrolPlan.Points.size(); ++i)
	{
		const KAI_PATROL::SKaiPatrolPoint &point = binding.PatrolPlan.Points[i];
		if (point.CellId != 0 && point.SpotId != KAI_FREEPOINT::KAI_FREEPOINT_FREE)
			state.Spots.addSpot(point.CellId, point.SpotId);
	}
	CGroupNpc *patrolNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias));
	applyJogging(binding, patrolNpc, patrolNpc != NULL ? patrolNpc->getSpawnObj() : NULL,
		false, "patrol", nowTick);
	binding.PatrolRegistered = true;
	// NPC-210: groups assigned to the same patrol file share one watch
	// (leader point, phase and dwell); the planFile is the watch key.
	state.Runner.registerNpc(binding.GroupAlias, &binding.PatrolPlan, nowTick, binding.PatrolPlanFile);
	nlinfo("KAI patrol: group '%s' (%u:%u) starts duty patrol on '%s' points=%u tick=%llu (NPC-187)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		binding.PatrolPlanFile.c_str(), (uint32)binding.PatrolRoute.size(), (unsigned long long)nowTick);
	return true;
}

void CKaiScriptRuntime::stopPatrol(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	if (!binding.PatrolRegistered)
		return;
	map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instance.getInstanceNumber());
	if (it != _PatrolInstances.end())
		it->second.Runner.unregisterNpc(binding.GroupAlias, nowTick, &it->second.Spots);
	binding.PatrolRegistered = false;
	binding.PatrolPaused = false;
	nlinfo("KAI patrol: group '%s' (%u:%u) stops patrol, routine owns movement tick=%llu (NPC-187)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, (unsigned long long)nowTick);
}

bool CKaiScriptRuntime::patrolDutyAllowed(const SBinding &binding) const
{
	if (!binding.HasPatrol || binding.PatrolRouteNames.empty())
		return false;
	if (binding.Watching || binding.SceneId != 0)
		return false;
	if (!binding.Controller.hasSlot() || binding.Controller.isInterrupted())
		return false;
	const KAI_SCHEDULE::SKaiSlotRow *row = binding.Controller.slot().Row;
	if (row == NULL)
		return false;
	const string &slotWaypoint = binding.Group.Schedule.waypointName(row->Waypoint);
	if (!KAI_PATROL::isPatrolDutySlot(row->Activity, slotWaypoint, binding.PatrolRouteNames))
		return false;
	map<uint32, KAI_DANGER::CKaiDangerResponses>::const_iterator dangerIt = _Dangers.find(binding.InstanceNumber);
	if (dangerIt != _Dangers.end() && dangerIt->second.inDanger(binding.GroupAlias))
		return false;
	return true;
}

void CKaiScriptRuntime::syncPatrolGate(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	if (!binding.HasPatrol)
	{
		if (binding.PatrolRegistered)
			stopPatrol(instance, binding, nowTick);
		return;
	}
	if (binding.PatrolPaused)
		return;
	if (patrolDutyAllowed(binding))
	{
		if (!binding.PatrolRegistered)
			startPatrol(instance, binding, nowTick);
		return;
	}
	if (binding.PatrolRegistered)
		stopPatrol(instance, binding, nowTick);
}

void CKaiScriptRuntime::pausePatrolForFight(CAIInstance &instance, SBinding &binding, uint64 nowTick, const string &eventName)
{
	if (!binding.PatrolRegistered || binding.PatrolPaused)
		return;
	binding.PatrolPaused = true;
	map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instance.getInstanceNumber());
	if (it != _PatrolInstances.end())
		it->second.Runner.interrupt(binding.GroupAlias, nowTick, &it->second.Spots);
	if (!binding.Controller.isInterrupted())
		binding.Controller.interrupt(nowTick);
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.BreakAway = false;
	// NPC-186: a guard whose patrol is interrupted by a fight arms for combat.
	applyGuardOutfit(binding, dynamic_cast<CGroupNpc*>(instance.findGroup(binding.GroupAlias)), true, 0, true);
	nlinfo("KAI patrol: group '%s' (%u:%u) pauses duty patrol on %s tick=%llu (NPC-187)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, eventName.c_str(),
		(unsigned long long)nowTick);
}

void CKaiScriptRuntime::finishPatrolPause(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	if (!binding.PatrolPaused)
		return;
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint16 minute = KAI_SCHEDULE::ryzomMinuteOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	if (binding.Controller.isInterrupted() && binding.Controller.schedule() != NULL)
	{
		binding.Controller.setRyzomDay(day);
		binding.Controller.resume(minute, dayType, nowTick);
	}
	binding.PatrolPaused = false;
	binding.HasApplied = false;
	binding.LastRow = 0;
	binding.PendingSit = false;
	binding.PendingPosture = KAI_POSTURE_NORMAL;
	binding.BreakAway = false;
	if (patrolDutyAllowed(binding))
	{
		const bool wasRegistered = binding.PatrolRegistered;
		if (!wasRegistered)
			startPatrol(instance, binding, nowTick);
		else
		{
			map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instance.getInstanceNumber());
			if (it != _PatrolInstances.end()
				&& it->second.Runner.phaseOf(binding.GroupAlias) == KAI_PATROL::KAI_PATROL_INTERRUPTED)
				it->second.Runner.resume(binding.GroupAlias);
		}
		applyRoutineSlot(binding, instance, nowTick);
		nlinfo("KAI patrol: group '%s' (%u:%u) resumes duty patrol after fight at %02u:%02u tick=%llu (NPC-187)",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
			minute / 60, minute % 60, (unsigned long long)nowTick);
		return;
	}
	if (binding.PatrolRegistered)
		stopPatrol(instance, binding, nowTick);
	applyRoutineSlot(binding, instance, nowTick);
	nlinfo("KAI patrol: group '%s' (%u:%u) returns to routine after fight at %02u:%02u tick=%llu (NPC-187)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias,
		minute / 60, minute % 60, (unsigned long long)nowTick);
}

void CKaiScriptRuntime::patrolFormation(const SBinding &binding, uint32 &slot, uint32 &count) const
{
	slot = 0;
	count = 0;
	if (!binding.PatrolRegistered || binding.PatrolPlanFile.empty())
	{
		count = 1;
		return;
	}
	const vector<uint32> *indices = instanceBindingIndices(binding.InstanceNumber);
	if (indices == NULL)
	{
		count = 1;
		return;
	}
	uint32 rank = 0;
	for (size_t i = 0; i < indices->size(); ++i)
	{
		const SBinding &other = _Bindings[(*indices)[i]];
		if (!other.PatrolRegistered || other.PatrolPaused)
			continue;
		if (other.PatrolPlanFile != binding.PatrolPlanFile)
			continue;
		if (other.GroupAlias < binding.GroupAlias)
			++rank;
		++count;
	}
	if (count == 0)
	{
		count = 1;
		slot = 0;
		return;
	}
	slot = rank;
}

void CKaiScriptRuntime::updatePatrol(CAIInstance &instance, uint64 nowTick)
{
	map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instance.getInstanceNumber());
	if (it == _PatrolInstances.end())
		return;
	it->second.Runner.update(nowTick, &it->second.Spots);
}

void CKaiScriptRuntime::patrolArrive(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	map<uint32, SInstancePatrol>::iterator it = _PatrolInstances.find(instance.getInstanceNumber());
	if (it == _PatrolInstances.end())
		return;
	it->second.Runner.arrive(binding.GroupAlias, nowTick, &it->second.Spots);
}

void CKaiScriptRuntime::patrolCallback(void *context, uint32 alias, uint32 pointIndex, uint8 phase)
{
	SInstancePatrol *state = static_cast<SInstancePatrol*>(context);
	if (state != NULL && state->Runtime != NULL)
		state->Runtime->handlePatrolPhase(*state, alias, pointIndex, phase);
}

KAI_REACTION::CKaiReactions &CKaiScriptRuntime::reactionsFor(uint32 instanceNumber)
{
	return _Reactions[instanceNumber];
}

KAI_GUARD_POST::CKaiGuardPosts &CKaiScriptRuntime::guardsFor(uint32 instanceNumber)
{
	return _GuardPosts[instanceNumber];
}

// ---------------------------------------------------------------------------
// Guard relief wiring (NPC-206)
// ---------------------------------------------------------------------------

CKaiScriptRuntime::SInstanceRelief *CKaiScriptRuntime::findRelief(uint32 instanceNumber)
{
	map<uint32, SInstanceRelief>::iterator it = _ReliefStates.find(instanceNumber);
	if (it == _ReliefStates.end())
		return NULL;
	return &it->second;
}

CKaiScriptRuntime::SInstanceRelief &CKaiScriptRuntime::reliefFor(uint32 instanceNumber)
{
	return _ReliefStates[instanceNumber];
}

uint16 CKaiScriptRuntime::reliefPostForGroup(CAIInstance &instance, SBinding &binding)
{
	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint32 alias = binding.GroupAlias;
	reliefUnbind(instanceNumber, alias); // rebind: drop the old post mapping of the alias
	if (binding.Group.Post.empty())
		return 0;
	const KAI_SCHEDULE::SKaiPostTable &table = KAI_SCHEDULE::sharedPostTable();
	if (table.empty())
		return 0;
	const uint16 postId = table.findPost(binding.Group.Post);
	if (postId == 0)
		return 0;

	SInstanceRelief &state = reliefFor(instanceNumber);
	if (!state.Configured)
	{
		state.Posts.configure(table);
		for (size_t id = 1; id < table.Posts.size(); ++id)
		{
			const KAI_SCHEDULE::SKaiPost &post = table.Posts[id];
			state.Spots.addSpot(post.Cell, post.Spot);
		}
		state.Configured = true;
		nlinfo("KAI relief: %u posts configured for instance %u (KaiPostFile)",
			(uint32)table.postCount(), instanceNumber);
	}
	state.AliasPost[alias] = postId;
	state.PostRuntime[postId]; // creates the transient runtime entry of the post
	return postId;
}

void CKaiScriptRuntime::reliefUnbind(uint32 instanceNumber, uint32 alias)
{
	SInstanceRelief *state = findRelief(instanceNumber);
	if (state == NULL)
		return;
	map<uint32, uint32>::iterator aliasIt = state->AliasPost.find(alias);
	if (aliasIt == state->AliasPost.end())
		return;
	const uint32 postId = aliasIt->second;
	state->AliasPost.erase(aliasIt);
	map<uint32, SReliefPostRuntime>::iterator rtIt = state->PostRuntime.find(postId);
	if (rtIt == state->PostRuntime.end())
		return;
	if (rtIt->second.Coverer == alias)
		rtIt->second.Coverer = 0;
	if (rtIt->second.DeferredAlias == alias)
	{
		rtIt->second.HasDeferredBoundary = false;
		rtIt->second.DeferredAlias = 0;
	}
}

// True while the binding's active routine slot is a work row at the post
// waypoint (the same rule as KAI_ROLES addPostCoverage).
static bool kaiReliefOnPostDuty(const KAI_SCHEDULE::CKaiRoutineController &controller, const std::string &postWaypoint)
{
	if (!controller.hasSlot())
		return false;
	const KAI_SCHEDULE::SKaiSlotRow *row = controller.slot().Row;
	if (row == NULL || row->Activity != KAI_SCHEDULE::KAI_ACT_WORK)
		return false;
	const KAI_SCHEDULE::SKaiSchedule *schedule = controller.schedule();
	if (schedule == NULL)
		return false;
	return schedule->waypointName(row->Waypoint) == postWaypoint;
}

bool CKaiScriptRuntime::reliefNextDutyStart(const SBinding &binding, uint32 postId, uint16 jitterMinutes,
	uint64 nowTick, uint64 &boundaryTick) const
{
	const KAI_SCHEDULE::SKaiSchedule *schedule = binding.Controller.schedule();
	if (schedule == NULL)
		return false;
	const std::string &postWaypoint = KAI_SCHEDULE::sharedPostTable().postWaypoint((uint16)postId);
	if (postWaypoint.empty())
		return false;
	const uint32 nowDay = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	uint64 best = 0;
	for (size_t s = 0; s < schedule->Slots.size(); ++s)
	{
		const KAI_SCHEDULE::SKaiCompiledSlot &slot = schedule->Slots[s];
		for (uint32 d = 0; d < 2; ++d)
		{
			const uint32 day = nowDay + d;
			const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
			bool duty = false;
			for (uint32 k = slot.RowStart; k < slot.RowStart + slot.RowCount && !duty; ++k)
			{
				const uint32 rowIndex = schedule->SlotRows[k].RowIndex;
				if (rowIndex >= schedule->Rows.size())
					continue;
				const KAI_SCHEDULE::SKaiSlotRow &row = schedule->Rows[rowIndex];
				duty = (row.Activity == KAI_SCHEDULE::KAI_ACT_WORK
					&& schedule->waypointName(row.Waypoint) == postWaypoint
					&& KAI_SCHEDULE::dayMaskMatches(row.DayMask, dayType));
			}
			if (!duty)
				continue;
			// the start boundary of the post work slot, shared shifted edge
			// per (post, day) like the runner's wake tick (NPC-120/NPC-224)
			uint16 winFrom = 0, winTo = 0;
			if (!KAI_SCHEDULE::jitteredSlotWindow(*schedule, postId, KAI_SCHEDULE::KAI_HASH_STREAM_RELIEF, day,
				slot.From, slot.To, jitterMinutes, winFrom, winTo))
				continue;
			const uint64 tick = (uint64)day * KAI_SCHEDULE::KAI_DAY_IN_TICKS + (uint64)winFrom * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
			if (tick >= nowTick && (best == 0 || tick < best))
				best = tick;
		}
	}
	if (best == 0)
		return false;
	boundaryTick = best;
	return true;
}

bool CKaiScriptRuntime::reliefDeferOutgoingBoundary(CAIInstance &instance, const SBinding &binding,
	uint16 minuteOfDay, uint8 dayType)
{
	SInstanceRelief *state = findRelief(instance.getInstanceNumber());
	if (state == NULL || !state->Configured)
		return false;
	map<uint32, uint32>::const_iterator aliasIt = state->AliasPost.find(binding.GroupAlias);
	if (aliasIt == state->AliasPost.end())
		return false;
	const uint32 postId = aliasIt->second;
	const KAI_RELIEF::SPostRelief *post = state->Posts.post(postId);
	if (post == NULL || post->Incoming == 0 || post->Holder != binding.GroupAlias)
		return false;
	// The outgoing guard waits at the post while the handover is pending;
	// updateRelief applies the deferred slot change when the handover resolves.
	SReliefPostRuntime &rt = state->PostRuntime[postId];
	rt.HasDeferredBoundary = true;
	rt.DeferredAlias = binding.GroupAlias;
	rt.DeferredMinute = minuteOfDay;
	rt.DeferredDayType = dayType;
	return true;
}

void CKaiScriptRuntime::reliefApplyDeferredBoundary(CAIInstance &instance, uint32 postId, uint64 nowTick)
{
	SInstanceRelief *state = findRelief(instance.getInstanceNumber());
	if (state == NULL)
		return;
	map<uint32, SReliefPostRuntime>::iterator rtIt = state->PostRuntime.find(postId);
	if (rtIt == state->PostRuntime.end() || !rtIt->second.HasDeferredBoundary)
		return;
	const uint32 alias = rtIt->second.DeferredAlias;
	const uint16 minute = rtIt->second.DeferredMinute;
	const uint8 dayType = rtIt->second.DeferredDayType;
	rtIt->second.HasDeferredBoundary = false;
	rtIt->second.DeferredAlias = 0;
	SBinding *binding = findBinding(instance.getInstanceNumber(), alias);
	if (binding == NULL || binding->Controller.schedule() == NULL)
		return;
	if (binding->Watching || binding->PatrolPaused || binding->GuardResponding || binding->GuardResponseResumePending
		|| binding->SceneId != 0 || binding->DeathParticipant || binding->DeathNoticed)
		return; // a higher-priority state owns the routine; its resume derives the slot again
	const uint32 instanceNumber = instance.getInstanceNumber();
	binding->Controller.setRyzomDay(KAI_SCHEDULE::ryzomDayOfTick(nowTick));
	// the same dispatch as onScheduleBoundary after the deferral point
	map<uint32, KAI_GUARD_POST::CKaiGuardPosts>::iterator guardIt = _GuardPosts.find(instanceNumber);
	if (guardIt != _GuardPosts.end() && guardIt->second.isRegistered(alias))
	{
		guardIt->second.onBoundary(alias, minute, dayType, nowTick);
		if (guardIt->second.inFight(alias))
			return;
		syncPatrolGate(instance, *binding, nowTick);
		applyRoutineSlot(*binding, instance, nowTick);
		tryStartScenes(instance, nowTick);
		return;
	}
	KAI_DANGER::CKaiDangerResponses *danger = findDanger(instanceNumber);
	if (danger != NULL && danger->isRegistered(alias))
	{
		if (danger->inDanger(alias))
			return;
		danger->onBoundary(alias, minute, dayType, nowTick);
		syncPatrolGate(instance, *binding, nowTick);
		applyRoutineSlot(*binding, instance, nowTick);
		tryStartScenes(instance, nowTick);
		return;
	}
	binding->Controller.onBoundary(minute, dayType, nowTick);
	syncPatrolGate(instance, *binding, nowTick);
	applyRoutineSlot(*binding, instance, nowTick);
	tryStartScenes(instance, nowTick);
}

void CKaiScriptRuntime::reliefOnArrival(CAIInstance &instance, const SBinding &binding, uint64 nowTick)
{
	SInstanceRelief *state = findRelief(instance.getInstanceNumber());
	if (state == NULL || !state->Configured)
		return;
	map<uint32, uint32>::const_iterator aliasIt = state->AliasPost.find(binding.GroupAlias);
	if (aliasIt == state->AliasPost.end())
		return;
	const uint32 postId = aliasIt->second;
	const KAI_RELIEF::EReliefEvent event = state->Posts.arrive(binding.GroupAlias, nowTick);
	if (event != KAI_RELIEF::KAI_RELIEF_MAX_WAIT)
		return; // early, on-time and late arrival swaps are logged with the update() events
	map<uint32, SReliefPostRuntime>::iterator rtIt = state->PostRuntime.find(postId);
	if (rtIt != state->PostRuntime.end())
	{
		// outgoing keeps the post and its deferred slot is dropped
		rtIt->second.HasDeferredBoundary = false;
		rtIt->second.DeferredAlias = 0;
	}
	const KAI_SCHEDULE::SKaiPostTable &table = KAI_SCHEDULE::sharedPostTable();
	nlwarning("KAI relief: post '%s' (%u) arrival of %u after max wait, outgoing keeps the post (late incoming=%u max wait=%u)",
		table.postName((uint16)postId).c_str(), postId, binding.GroupAlias,
		state->Posts.lateIncomingTotal(), state->Posts.maxWaitExpiredTotal());
}

void CKaiScriptRuntime::updateRelief(CAIInstance &instance, uint64 nowTick)
{
	SInstanceRelief *statePtr = findRelief(instance.getInstanceNumber());
	if (statePtr == NULL || !statePtr->Configured)
		return;
	SInstanceRelief &state = *statePtr;
	const KAI_SCHEDULE::SKaiPostTable &table = KAI_SCHEDULE::sharedPostTable();
	if (table.empty())
		return;
	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint16 jitterMinutes = (uint16)std::min<uint32>((uint32)KAI_SCHEDULE::KAI_MAX_SLOT_JITTER, KaiRoutineJitterMinutes.get());
	const uint32 leaseTicks = KAI_FREEPOINT::KAI_FREEPOINT_DEFAULT_LEASE_TICKS;
	bool pendingAny = false;

	for (map<uint32, SReliefPostRuntime>::iterator rtIt = state.PostRuntime.begin(); rtIt != state.PostRuntime.end(); ++rtIt)
	{
		const uint32 postId = rtIt->first;
		SReliefPostRuntime &rt = rtIt->second;
		const KAI_SCHEDULE::SKaiPost &post = table.post((uint16)postId);
		const KAI_RELIEF::SPostRelief *rp = state.Posts.post(postId);
		if (rp == NULL || post.Cell == 0 || post.Spot == 0)
			continue;
		if (rp->Incoming != 0)
			pendingAny = true; // resolve pending handovers even if no guard is bound now
		uint32 bound[2] = { 0, 0 };
		uint32 boundCount = 0;
		for (map<uint32, uint32>::const_iterator a = state.AliasPost.begin(); a != state.AliasPost.end() && boundCount < 2; ++a)
		{
			if (a->second == postId)
				bound[boundCount++] = a->first;
		}
		if (boundCount == 0)
			continue;
		const std::string &postWaypoint = table.postWaypoint((uint16)postId);

		if (rp->Incoming != 0)
		{
			// handover pending: the outgoing keeps the spot claim until the swap resolves
			if (rp->Holder != 0)
			{
				state.Spots.renew(post.Cell, post.Spot, rp->Holder, nowTick, leaseTicks);
				rt.Coverer = rp->Holder;
			}
			if (!rt.IncomingDispatched && rp->ArrivalTick == 0 && !postWaypoint.empty())
			{
				// send the incoming guard to the post early; retried while a
				// higher-priority state (sleep, scene, ...) owns it
				SBinding *incomingBinding = findBinding(instanceNumber, rp->Incoming);
				// NPC-211: a guard in a sleep slot is owned by that slot, so the early
				// dispatch waits for its duty slot; the guard keeps its apartment
				// sleep until the post duty starts.
				const KAI_SCHEDULE::SKaiSlotRow *incomingRow = incomingBinding != NULL && incomingBinding->Controller.hasSlot()
					? incomingBinding->Controller.slot().Row : NULL;
				if (incomingBinding != NULL && KAI_RELIEF::kaiReliefIncomingDispatchAllowed(
					KAI_RUNTIME::kaiRoutineSleeping(incomingBinding->Controller.hasSlot(),
						incomingRow != NULL ? incomingRow->Activity : KAI_SCHEDULE::KAI_ACT_WORK),
					incomingBinding->SleepDespawned, incomingBinding->Watching,
					incomingBinding->SceneId != 0, incomingBinding->DeathParticipant, incomingBinding->DeathNoticed))
				{
					CGroupNpc *incomingNpc = dynamic_cast<CGroupNpc*>(instance.findGroup(rp->Incoming));
					const SWaypoint *postSpot = findWaypoint(postWaypoint);
					if (incomingNpc != NULL && incomingNpc->getSpawnObj() != NULL && postSpot != NULL)
					{
						const uint32 holdTicks = (uint32)std::min<uint64>((uint64)KaiHoldPositionWaitSeconds.get() * KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND, 0xFFFFFFFFu);
						moveGroupTo(incomingNpc, *postSpot, 0.5, true, holdTicks);
						rt.IncomingDispatched = true;
					}
				}
			}
			continue;
		}

		// coverer: the bound guard on post duty that holds the post spot claim
		uint32 coverer = rt.Coverer;
		if (coverer != 0 && !state.Spots.isHeldBy(post.Cell, post.Spot, coverer, nowTick))
			coverer = 0;
		if (coverer == 0)
		{
			// startup, after a refused transfer or after an unbind: adopt the on-duty guard
			for (uint32 i = 0; i < boundCount; ++i)
			{
				SBinding *candidate = findBinding(instanceNumber, bound[i]);
				if (candidate == NULL || !kaiReliefOnPostDuty(candidate->Controller, postWaypoint))
					continue;
				const KAI_FREEPOINT::EKaiClaimResult claimed = state.Spots.claim(post.Cell, post.Spot, bound[i], nowTick, leaseTicks, 0);
				if (claimed == KAI_FREEPOINT::KAI_CLAIM_OK || claimed == KAI_FREEPOINT::KAI_CLAIM_RENEWED)
				{
					coverer = bound[i];
					break;
				}
			}
		}
		else
		{
			state.Spots.renew(post.Cell, post.Spot, coverer, nowTick, leaseTicks);
		}
		rt.Coverer = coverer;
		if (coverer == 0 || boundCount < 2)
			continue;

		// lead window: arm the handover to the other bound guard at the shared
		// boundary of its next post work slot and send it to the post early
		const uint32 incoming = (bound[0] == coverer) ? bound[1] : bound[0];
		SBinding *incomingBinding = findBinding(instanceNumber, incoming);
		uint64 boundaryTick = 0;
		if (incomingBinding == NULL
			|| !reliefNextDutyStart(*incomingBinding, postId, jitterMinutes, nowTick, boundaryTick))
			continue;
		const uint64 leadTicks = (uint64)post.ReliefLeadTicks;
		if (boundaryTick < nowTick || boundaryTick - nowTick > leadTicks)
			continue;
		if (!state.Posts.beginRelief(postId, coverer, incoming, boundaryTick, nowTick, state.Spots))
			continue;
		pendingAny = true;
		rt.IncomingDispatched = false;
		const uint32 boundaryDay = KAI_SCHEDULE::ryzomDayOfTick(boundaryTick);
		const uint32 boundaryMinute = KAI_SCHEDULE::ryzomMinuteOfTick(boundaryTick);
		nlinfo("KAI relief: post '%s' (%u) handover %u -> %u armed at tick %llu, swap boundary day %u %02u:%02u (tick %llu)",
			table.postName((uint16)postId).c_str(), postId, coverer, incoming,
			(unsigned long long)nowTick, boundaryDay, boundaryMinute / 60, boundaryMinute % 60,
			(unsigned long long)boundaryTick);
	}

	if (pendingAny)
	{
		vector<KAI_RELIEF::SReliefEvent> events;
		state.Posts.update(nowTick, state.Spots, &events, leaseTicks);
		for (size_t i = 0; i < events.size(); ++i)
		{
			const KAI_RELIEF::SReliefEvent &event = events[i];
			map<uint32, SReliefPostRuntime>::iterator rtIt = state.PostRuntime.find(event.PostId);
			if (rtIt == state.PostRuntime.end())
				continue;
			SReliefPostRuntime &rt = rtIt->second;
			const std::string &postName = table.postName((uint16)event.PostId);
			const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(event.Tick);
			const uint32 minute = KAI_SCHEDULE::ryzomMinuteOfTick(event.Tick);
			if (event.Event == KAI_RELIEF::KAI_RELIEF_SWAPPED || event.Event == KAI_RELIEF::KAI_RELIEF_LATE_SWAPPED)
			{
				rt.Coverer = event.Incoming;
				rt.IncomingDispatched = false;
				nlinfo("KAI relief: post '%s' (%u) %s %u -> %u at day %u %02u:%02u (reliefs done=%u late incoming=%u max wait=%u)",
					postName.c_str(), event.PostId,
					event.Event == KAI_RELIEF::KAI_RELIEF_LATE_SWAPPED ? "late swap" : "swap",
					event.Outgoing, event.Incoming, day, minute / 60, minute % 60,
					state.Posts.swapsTotal(), state.Posts.lateIncomingTotal(), state.Posts.maxWaitExpiredTotal());
				reliefApplyDeferredBoundary(instance, event.PostId, nowTick);
			}
			else if (event.Event == KAI_RELIEF::KAI_RELIEF_MAX_WAIT)
			{
				// the outgoing guard keeps the post and stays on its post slot
				rt.IncomingDispatched = false;
				rt.HasDeferredBoundary = false;
				rt.DeferredAlias = 0;
				nlwarning("KAI relief: post '%s' (%u) max wait expired, incoming %u did not arrive, outgoing %u keeps the post (late incoming=%u max wait=%u)",
					postName.c_str(), event.PostId, event.Incoming, event.Outgoing,
					state.Posts.lateIncomingTotal(), state.Posts.maxWaitExpiredTotal());
			}
			else if (event.Event == KAI_RELIEF::KAI_RELIEF_TRANSFER_FAILED)
			{
				rt.Coverer = 0;
				rt.IncomingDispatched = false;
				nlwarning("KAI relief: post '%s' (%u) transfer %u -> %u refused, post uncovered",
					postName.c_str(), event.PostId, event.Outgoing, event.Incoming);
				reliefApplyDeferredBoundary(instance, event.PostId, nowTick);
			}
		}
	}
}

void CKaiScriptRuntime::handleWitnessEvent(CAIInstance &instance, CGroup &group, SBinding &binding, const string &eventName, uint64 nowTick)
{
	if (eventName != "bot_begin_fight" && eventName != "group_under_attack")
		return;
	// bot_begin_fight fires per bot and group_under_attack once per group
	// transition: one witness pass per fight episode per group.
	if (binding.WitnessEpisodeActive)
		return;
	uint32 playerId = 0;
	const char *source = eventName.c_str();
	// NPC-194/NPC-208: attribute the fight to the side that actually hit the
	// group, from authoritative evidence first: the combat report memory of
	// the group's bots, then the group's own aggro list. A stale TempPlayer
	// (whoever clicked last anywhere in the instance) must not write the
	// grudge on an innocent player, and the victim of a player attack must
	// never read itself as the aggressor. Only the recent target memory stays
	// as a last fallback.
	TDataSetRow attackerRow;
	CSmartPtr<CAIPlace const> attackerPlace(NULL);
	const char *attackerSource = NULL;
	if (resolveVictimAttacker(dynamic_cast<CGroupNpc*>(&group), attackerRow, attackerPlace, attackerSource, nowTick)
		&& !attackerRow.isNull() && CMirrors::getEntityId(attackerRow).getType() == RYZOMID::player)
	{
		playerId = (uint32)attackerRow.getIndex();
		source = attackerSource;
	}
	if (playerId == 0)
	{
		const uint32 memorySeconds = KaiWitnessTargetMemorySeconds.get();
		if (memorySeconds > 0 && binding.LastTargetPlayerId != 0 && nowTick >= binding.LastTargetTick
			&& nowTick - binding.LastTargetTick <= (uint64)memorySeconds * 10)
		{
			playerId = binding.LastTargetPlayerId;
			source = "target_memory";
		}
	}
	if (playerId == 0)
	{
		// No evidence yet: leave the episode open, the per-bot bot_begin_fight
		// retries pick the attribution up once a report is in.
		nlinfo("KAI witness: group '%s' (%u:%u) %s without player id, retry left open",
			binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, eventName.c_str());
		return;
	}

	CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(&group);
	if (sourceNpc == NULL || !sourceNpc->isSpawned() || countLivingBots(sourceNpc) == 0)
		return;
	CSpawnGroupNpc *sourceSpawn = sourceNpc->getSpawnObj();
	if (sourceSpawn == NULL)
		return;

	// NPC-248: a new episode of the same player cancels his pending regret for
	// this group: the fresh impression stands, the old break-off does not half it.
	if (KaiWitnessNoKillSofteningSeconds.get() > 0)
		_PendingWitnessSoftenings.erase(SInteractionKey(instance.getInstanceNumber(), binding.GroupAlias, playerId));
	const sint32 ownScore = KAI_WITNESS::storeWitness(binding.Gossip, KAI_WITNESS::Attack, playerId, nowTick);
	saveGossip(binding);
	binding.WitnessEpisodeActive = true;
	binding.WitnessEpisodePlayerId = playerId;
	binding.WitnessEpisodeTick = nowTick;
	nlinfo("KAI witness: group '%s' (%u:%u) stored Attack for player=%u score=%d (source=%s)",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, playerId, ownScore, source);

	CAIVector sourcePos;
	if (!sourceSpawn->calcCenterPos(sourcePos))
		return;
	const double sx = sourcePos.x().asDouble();
	const double sy = sourcePos.y().asDouble();
	const uint32 radiusMetres = KaiWitnessRadius.get() == 0 ? 20u : KaiWitnessRadius.get();
	const double radius = (double)radiusMetres;
	const double radiusSq = radius * radius;
	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		SBinding &other = _Bindings[(*bindingIndices)[bi]];
		if (other.GroupAlias == binding.GroupAlias)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
		if (npc == NULL || !npc->isSpawned())
			continue;
		CSpawnGroupNpc *spawn = npc->getSpawnObj();
		if (spawn == NULL || countLivingBots(npc) == 0)
			continue;
		CAIVector pos;
		if (!spawn->calcCenterPos(pos))
			continue;
		const double dx = pos.x().asDouble() - sx;
		const double dy = pos.y().asDouble() - sy;
		if (dx * dx + dy * dy > radiusSq)
			continue;
		const sint32 score = KAI_WITNESS::storeWitness(other.Gossip, KAI_WITNESS::FightInSight, playerId, nowTick);
		saveGossip(other);
		other.WitnessWatchedPlayerId = playerId;
		other.WitnessWatchedTick = nowTick;
		nlinfo("KAI witness: group '%s' (%u:%u) stored FightInSight for player=%u score=%d (source=%s)",
			other.GroupName.c_str(), other.InstanceNumber, other.GroupAlias, playerId, score, source);
	}
}

void CKaiScriptRuntime::handleWitnessFightEnd(CAIInstance &instance, SBinding &binding, uint64 nowTick)
{
	const bool episode = binding.WitnessEpisodeActive;
	const uint32 playerId = binding.WitnessEpisodePlayerId;
	const uint64 episodeTick = binding.WitnessEpisodeTick;
	const bool killed = binding.FightKilled || binding.FightKills > 0;
	binding.WitnessEpisodeActive = false;
	binding.WitnessEpisodePlayerId = 0;
	binding.WitnessEpisodeTick = 0;
	if (!episode || playerId == 0)
		return;
	// NPC-248: a fight the attacker broke off by entering the water is no kill
	// either, and the instant regret erased the attacker mark in the same tick.
	// With a delay the regret waits KaiWitnessNoKillSofteningSeconds; while it is
	// pending the player stays hostile, and a new episode of the same player
	// against the same group cancels it (the episode re-writes the impression).
	const uint32 softeningDelaySeconds = KaiWitnessNoKillSofteningSeconds.get();
	const uint64 softeningDelayTicks =
		KAI_ATTACKER_MEMORY::attackerMemoryTicks(softeningDelaySeconds);
	if (!killed)
	{
		if (softeningDelayTicks > 0)
		{
			SPendingWitnessSoftening pending;
			pending.Kind = KAI_WITNESS::Attack;
			pending.EpisodeTick = episodeTick;
			pending.ApplyTick = nowTick + softeningDelayTicks;
			_PendingWitnessSoftenings[SInteractionKey(
				instance.getInstanceNumber(), binding.GroupAlias, playerId)] = pending;
			nlinfo("KAI witness: group '%s' (%u:%u) no-kill fight pending Attack player=%u softening in %us",
				binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, playerId, (int)softeningDelaySeconds);
		}
		else
		{
			const sint32 before = KAI_WITNESS::witnessScoreOf(binding.Gossip, playerId, nowTick);
			const sint32 after = KAI_WITNESS::softenNoKill(binding.Gossip, playerId, KAI_WITNESS::Attack,
				episodeTick, nowTick);
			if (after != before)
			{
				saveGossip(binding);
				nlinfo("KAI witness: group '%s' (%u:%u) no-kill fight softened Attack player=%u score=%d (was %d)",
					binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, playerId, after, before);
			}
		}
	}
	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		SBinding &other = _Bindings[(*bindingIndices)[bi]];
		if (other.GroupAlias == binding.GroupAlias)
			continue;
		if (other.WitnessWatchedPlayerId != playerId || other.WitnessWatchedTick != episodeTick)
			continue;
		other.WitnessWatchedPlayerId = 0;
		other.WitnessWatchedTick = 0;
		if (killed)
			continue;
		if (softeningDelayTicks > 0)
		{
			SPendingWitnessSoftening pending;
			pending.Kind = KAI_WITNESS::FightInSight;
			pending.EpisodeTick = episodeTick;
			pending.ApplyTick = nowTick + softeningDelayTicks;
			_PendingWitnessSoftenings[SInteractionKey(
				instance.getInstanceNumber(), other.GroupAlias, playerId)] = pending;
		}
		else
		{
			const sint32 before = KAI_WITNESS::witnessScoreOf(other.Gossip, playerId, nowTick);
			const sint32 after = KAI_WITNESS::softenNoKill(other.Gossip, playerId, KAI_WITNESS::FightInSight,
				episodeTick, nowTick);
			if (after != before)
			{
				saveGossip(other);
				nlinfo("KAI witness: group '%s' (%u:%u) no-kill fight softened FightInSight player=%u score=%d (was %d)",
					other.GroupName.c_str(), other.InstanceNumber, other.GroupAlias, playerId, after, before);
			}
		}
	}
}

// NPC-248: the delayed no-kill regrets. An attacker who broke off a fight by
// stepping into the water stays hostile while his regret waits; it applies once
// KaiWitnessNoKillSofteningSeconds have passed and he is not fighting that group
// again. A regret whose episode is older than the delay can no longer mean
// anything (episode still active across a hot reload) and is dropped.
void CKaiScriptRuntime::updateWitnessNoKillSoftening(CAIInstance &instance, uint64 nowTick)
{
	if (_PendingWitnessSoftenings.empty())
		return;
	const uint32 delaySeconds = KaiWitnessNoKillSofteningSeconds.get();
	const uint64 delayTicks = KAI_ATTACKER_MEMORY::attackerMemoryTicks(delaySeconds);
	const uint64 staleTicks = delayTicks * 2;
	vector<SInteractionKey> erase;
	for (map<SInteractionKey, SPendingWitnessSoftening>::iterator it = _PendingWitnessSoftenings.begin();
		it != _PendingWitnessSoftenings.end(); ++it)
	{
		const SInteractionKey &key = it->first;
		if (key.InstanceNumber != instance.getInstanceNumber())
			continue;
		if (KAI_ATTACKER_MEMORY::noKillSofteningStale(it->second.EpisodeTick, nowTick, staleTicks)
			|| delayTicks == 0)
		{
			erase.push_back(key);
			continue;
		}
		SBinding *binding = findBinding(instance.getInstanceNumber(), key.GroupAlias);
		if (binding == NULL)
		{
			erase.push_back(key); // the NPC is gone: nothing to remember on
			continue;
		}
		const bool episodeActive = binding->WitnessEpisodeActive && binding->WitnessEpisodePlayerId == key.PlayerIndex;
		if (!KAI_ATTACKER_MEMORY::noKillSofteningDue(episodeActive, it->second.ApplyTick, nowTick))
			continue;
		const uint32 playerId = key.PlayerIndex;
		const sint32 before = KAI_WITNESS::witnessScoreOf(binding->Gossip, playerId, nowTick);
		const sint32 after = KAI_WITNESS::softenNoKill(binding->Gossip, playerId, it->second.Kind,
			it->second.EpisodeTick, nowTick);
		erase.push_back(key);
		if (after != before)
		{
			saveGossip(*binding);
			nlinfo("KAI witness: group '%s' (%u:%u) no-kill fight softened %s player=%u score=%d (was %d, NPC-248 delay)",
				binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias,
				it->second.Kind == KAI_WITNESS::Attack ? "Attack" : "FightInSight", playerId, after, before);
		}
	}
	for (size_t i = 0; i < erase.size(); ++i)
		_PendingWitnessSoftenings.erase(erase[i]);
	if (_PendingWitnessSoftenings.size() > 4096)
	{
		// Prune exactly like _TauntWitnessTicks: only entries that can no longer apply.
		for (map<SInteractionKey, SPendingWitnessSoftening>::iterator old = _PendingWitnessSoftenings.begin();
			old != _PendingWitnessSoftenings.end(); )
		{
			if (KAI_ATTACKER_MEMORY::noKillSofteningStale(old->second.EpisodeTick, nowTick, staleTicks))
				old = _PendingWitnessSoftenings.erase(old);
			else
				++old;
		}
	}
}

sint32 CKaiScriptRuntime::witnessTaunt(CAIInstance &instance, uint32 groupAlias, uint32 playerId, uint64 nowTick)
{
	if (playerId == 0)
		return 0;
	SBinding *binding = findBinding(instance.getInstanceNumber(), groupAlias);
	if (binding == NULL)
		return 0;
	const uint32 cooldownSeconds = KaiWitnessTauntCooldownSeconds.get();
	const SInteractionKey key(instance.getInstanceNumber(), groupAlias, playerId);
	if (cooldownSeconds > 0)
	{
		const uint64 cooldownTicks = (uint64)cooldownSeconds * 10;
		map<SInteractionKey, uint64>::iterator it = _TauntWitnessTicks.find(key);
		if (it != _TauntWitnessTicks.end() && nowTick < it->second + cooldownTicks)
			return 0;
	}
	CGroup *group = instance.findGroup(groupAlias);
	CGroupNpc *sourceNpc = dynamic_cast<CGroupNpc*>(group);
	if (sourceNpc == NULL || !sourceNpc->isSpawned() || countLivingBots(sourceNpc) == 0)
		return 0;
	CSpawnGroupNpc *sourceSpawn = sourceNpc->getSpawnObj();
	if (sourceSpawn == NULL)
		return 0;
	// NPC-194: a taunt is not a fight episode - handleWitnessFightEnd never
	// softens it, so the provocation itself keeps the mark and only the day
	// decay of the digest pulls it back.
	const sint32 ownScore = KAI_WITNESS::storeWitness(binding->Gossip, KAI_WITNESS::Taunt, playerId, nowTick);
	saveGossip(*binding);
	nlinfo("KAI witness: group '%s' (%u:%u) stored Taunt for player=%u score=%d (NPC-194)",
		binding->GroupName.c_str(), binding->InstanceNumber, binding->GroupAlias, playerId, ownScore);
	if (cooldownSeconds > 0)
	{
		_TauntWitnessTicks[key] = nowTick;
		if (_TauntWitnessTicks.size() > 4096)
		{
			const uint64 cooldownTicks = (uint64)cooldownSeconds * 10;
			for (map<SInteractionKey, uint64>::iterator old = _TauntWitnessTicks.begin(); old != _TauntWitnessTicks.end(); )
			{
				if (old->second + cooldownTicks <= nowTick)
					old = _TauntWitnessTicks.erase(old);
				else
					++old;
			}
		}
	}
	// Every bound NPC in sight saw the provocation and stores the same kind,
	// so guards and citizens read the player as the aggressor.
	CAIVector sourcePos;
	if (!sourceSpawn->calcCenterPos(sourcePos))
		return ownScore;
	const double sx = sourcePos.x().asDouble();
	const double sy = sourcePos.y().asDouble();
	const uint32 radiusMetres = KaiWitnessRadius.get() == 0 ? 20u : KaiWitnessRadius.get();
	const double radiusSq = (double)radiusMetres * (double)radiusMetres;
	const vector<uint32> *bindingIndices = instanceBindingIndices(instance.getInstanceNumber());
	if (bindingIndices == NULL)
		return ownScore;
	for (size_t bi = 0; bi < bindingIndices->size(); ++bi)
	{
		SBinding &other = _Bindings[(*bindingIndices)[bi]];
		if (other.GroupAlias == groupAlias)
			continue;
		CGroupNpc *npc = dynamic_cast<CGroupNpc*>(instance.findGroup(other.GroupAlias));
		if (npc == NULL || !npc->isSpawned())
			continue;
		CSpawnGroupNpc *spawn = npc->getSpawnObj();
		if (spawn == NULL || countLivingBots(npc) == 0)
			continue;
		CAIVector pos;
		if (!spawn->calcCenterPos(pos))
			continue;
		const double dx = pos.x().asDouble() - sx;
		const double dy = pos.y().asDouble() - sy;
		if (dx * dx + dy * dy > radiusSq)
			continue;
		const sint32 score = KAI_WITNESS::storeWitness(other.Gossip, KAI_WITNESS::Taunt, playerId, nowTick);
		saveGossip(other);
		nlinfo("KAI witness: group '%s' (%u:%u) stored Taunt for player=%u score=%d (saw the taunt, NPC-194)",
			other.GroupName.c_str(), other.InstanceNumber, other.GroupAlias, playerId, score);
	}
	return ownScore;
}

void CKaiScriptRuntime::handleHostileEmote(CAIInstance &instance, CGroup &group, SBinding &binding, const KAI_GUARD_POST::CKaiGuardPosts *guards, uint64 nowTick)
{
	if (TempPlayer == NULL)
		return;
	const uint32 playerId = (uint32)TempPlayer->dataSetRow().getIndex();
	if (playerId == 0)
		return;
	if (binding.Watching || binding.SceneId != 0)
		return;
	if (guards != NULL && guards->inFight(binding.GroupAlias))
		return;
	if (!group.isSpawned() || countLivingBots(&group) == 0 || groupInFight(&group))
		return;
	const sint32 score = KAI_WITNESS::witnessScoreOf(binding.Gossip, playerId, nowTick);
	if (!KAI_WITNESS::hostile(score))
		return;
	const uint64 cooldownTicks = (uint64)KaiHostileEmoteCooldownSeconds.get() * 10;
	const SInteractionKey key(instance.getInstanceNumber(), binding.GroupAlias, playerId);
	if (cooldownTicks > 0)
	{
		map<SInteractionKey, uint64>::iterator it = _HostileEmoteTicks.find(key);
		if (it != _HostileEmoteTicks.end() && nowTick < it->second + cooldownTicks)
			return;
	}
	const uint32 hash = (uint32)binding.GroupAlias * 2654435761u ^ playerId * 2246822519u ^ (uint32)(nowTick & 0xFFFFFFFFu);
	const string *emote = KAI_EMOTE::pickEmote(KAI_EMOTE::HOSTILE, hash, NULL);
	if (emote == NULL)
		return;
	if (!KAI_RUNTIME::sendGroupAnimationEmote(&group, *emote, "hostile"))
		return;
	if (cooldownTicks > 0)
	{
		_HostileEmoteTicks[key] = nowTick;
		if (_HostileEmoteTicks.size() > 4096)
		{
			for (map<SInteractionKey, uint64>::iterator old = _HostileEmoteTicks.begin(); old != _HostileEmoteTicks.end(); )
			{
				if (old->second + cooldownTicks <= nowTick)
					old = _HostileEmoteTicks.erase(old);
				else
					++old;
			}
		}
	}
	nlinfo("KAI emote: group '%s' (%u:%u) hostile gesture '%s' player=%u score=%d",
		binding.GroupName.c_str(), binding.InstanceNumber, binding.GroupAlias, emote->c_str(), playerId, score);
}

void CKaiScriptRuntime::handleReactionEvent(CAIInstance &instance, CGroup &group, const string &eventName, uint64 nowTick, bool &suppressHandlers)
{
	const uint32 alias = group.getAlias();
	KAI_REACTION::CKaiReactions &reactions = reactionsFor(instance.getInstanceNumber());
	if (!reactions.isRegistered(alias))
		return;
	const uint64 playerId = TempPlayer != NULL ? (uint64)TempPlayer->dataSetRow().getIndex() : 0;
	SBinding *gossipBinding = findBinding(instance.getInstanceNumber(), alias);
	const bool gossipOn = gossipBinding != NULL;
	if (eventName == "player_target_npc" && playerId != 0)
	{
		// queryEgs results are asynchronous; where no result is available the
		// neutral fame band (0) is used for the greet line choice.
		const sint32 fame = 0;
		const bool factionMatched = false;
		sint32 gossipScore = 0;
		if (gossipOn)
			gossipScore = gossipBinding->Gossip.scoreOf((uint32)playerId, nowTick);
		const sint32 greetFame = gossipOn ? gossipGreetFame(fame, gossipScore) : fame;
		KAI_REACTION::SKaiReaction greet = reactions.greet(alias, playerId, greetFame, factionMatched, nowTick);
		if (greet.Kind != KAI_REACTION::KAI_REACT_NONE)
		{
			if (gossipOn)
			{
				gossipScore = gossipBinding->Gossip.addScore((uint32)playerId, KAI_GOSSIP_TARGET_DELTA, nowTick);
				saveGossip(*gossipBinding);
				greet.LineIndex = KAI_REACTION::CKaiReactions::fameBand(gossipGreetFame(fame, gossipScore), factionMatched);
				nlinfo("KAI reaction: group '%s' (%u:%u) kind=greet player=%" NL_I64 "u line=%u score=%d tone=%s",
					group.getName().c_str(), instance.getInstanceNumber(), alias, playerId,
					(uint32)greet.LineIndex, gossipScore, gossipToneName(gossipScore));
			}
			else
			{
				nlinfo("KAI reaction: group '%s' (%u:%u) kind=greet player=%" NL_I64 "u line=%u",
					group.getName().c_str(), instance.getInstanceNumber(), alias, playerId, (uint32)greet.LineIndex);
			}
		}
		const KAI_REACTION::SKaiReaction target = reactions.playerTarget(alias, playerId, nowTick);
		if (target.Kind == KAI_REACTION::KAI_REACT_NONE)
			suppressHandlers = true;
		else
		{
			nlinfo("KAI reaction: group '%s' (%u:%u) kind=target player=%" NL_I64 "u",
				group.getName().c_str(), instance.getInstanceNumber(), alias, playerId);
		}
		return;
	}
	if (eventName == "player_follow_npc" && playerId != 0)
	{
		const KAI_REACTION::SKaiReaction follow = reactions.playerFollow(alias, playerId, nowTick);
		if (follow.Kind == KAI_REACTION::KAI_REACT_NONE)
			suppressHandlers = true;
		else if (gossipOn)
		{
			const sint32 gossipScore = gossipBinding->Gossip.addScore((uint32)playerId, KAI_GOSSIP_FOLLOW_DELTA, nowTick);
			saveGossip(*gossipBinding);
			nlinfo("KAI reaction: group '%s' (%u:%u) kind=follow player=%" NL_I64 "u score=%d tone=%s",
				group.getName().c_str(), instance.getInstanceNumber(), alias, playerId,
				gossipScore, gossipToneName(gossipScore));
		}
		else
		{
			nlinfo("KAI reaction: group '%s' (%u:%u) kind=follow player=%" NL_I64 "u",
				group.getName().c_str(), instance.getInstanceNumber(), alias, playerId);
		}
		return;
	}
	if (eventName == "player_arrived_trigger_zone")
	{
		const KAI_REACTION::SKaiReaction zone = reactions.zoneEnter(alias, playerId, nowTick);
		if (zone.Kind != KAI_REACTION::KAI_REACT_NONE)
		{
			nlinfo("KAI reaction: group '%s' (%u:%u) kind=zone_enter player=%" NL_I64 "u",
				group.getName().c_str(), instance.getInstanceNumber(), alias, playerId);
		}
		return;
	}
	if (eventName == "bot_begin_fight")
	{
		vector<uint32> neighbours;
		const vector<uint32> *bindings = instanceBindingIndices(instance.getInstanceNumber());
		if (bindings != NULL)
		{
			for (size_t i = 0; i < bindings->size(); ++i)
			{
				const uint32 neighbourAlias = _Bindings[(*bindings)[i]].GroupAlias;
				if (neighbourAlias == alias)
					continue;
				neighbours.push_back(neighbourAlias);
			}
		}
		vector<uint32> out;
		if (reactions.callForHelp(alias, neighbours, out, nowTick))
		{
			nlinfo("KAI reaction: group '%s' (%u:%u) kind=call_for_help neighbours=%u",
				group.getName().c_str(), instance.getInstanceNumber(), alias, (uint32)out.size());
			for (size_t i = 0; i < out.size(); ++i)
			{
				CGroupNpc *neighbour = dynamic_cast<CGroupNpc*>(instance.findGroup(out[i]));
				if (neighbour != NULL)
					neighbour->setEvent(KAI_REACTION::KAI_USER_EVENT_REACTION);
			}
		}
	}
}

void CKaiScriptRuntime::handlePatrolPhase(SInstancePatrol &state, uint32 alias, uint32 pointIndex, uint8 phase)
{
	SBinding *binding = findBinding(state.InstanceNumber, alias);
	if (binding == NULL)
		return;
	const char *phaseName = "unknown";
	switch (phase)
	{
		case KAI_PATROL::KAI_PATROL_TRAVEL: phaseName = "travel"; break;
		case KAI_PATROL::KAI_PATROL_WAIT_SPOT: phaseName = "wait_spot"; break;
		case KAI_PATROL::KAI_PATROL_PAUSE: phaseName = "pause"; break;
		case KAI_PATROL::KAI_PATROL_INTERRUPTED: phaseName = "interrupted"; break;
		default: break;
	}
	uint32 cell = 0;
	uint32 spot = 0;
	if (pointIndex < binding->PatrolPlan.Points.size())
	{
		cell = binding->PatrolPlan.Points[pointIndex].CellId;
		spot = binding->PatrolPlan.Points[pointIndex].SpotId;
	}
	nlinfo("KAI patrol: group '%s' (%u:%u) phase=%s point=%u cell=%u spot=%u",
		binding->GroupName.c_str(), state.InstanceNumber, alias, phaseName, pointIndex, cell, spot);
	CAIInstance *instance = CAIS::instance().getAIInstance(state.InstanceNumber);
	if (instance == NULL)
		return;
	CGroupNpc *group = dynamic_cast<CGroupNpc*>(instance->findGroup(alias));
	if (group == NULL)
		return;
	CSpawnGroupNpc *spawnGroup = group->getSpawnObj();
	if (spawnGroup != NULL)
	{
		if (phase == KAI_PATROL::KAI_PATROL_TRAVEL && pointIndex < binding->PatrolRoute.size())
		{
			SWaypoint target = binding->PatrolRoute[pointIndex];
			// NPC-237: the route point is the formation anchor, the group
			// places itself at its formation offset; no ring shift
			target.MinRadius = 0.0;
			target.MaxRadius = 0.0;
			uint32 slot = 0;
			uint32 count = 0;
			patrolFormation(*binding, slot, count);
			double radius = 1.0;
			if (count > 1 && binding->PatrolRoute.size() >= 2)
			{
				const size_t prevIndex = pointIndex == 0 ? binding->PatrolRoute.size() - 1 : pointIndex - 1;
				const SWaypoint &prev = binding->PatrolRoute[prevIndex];
				const double dx = target.X - prev.X;
				const double dy = target.Y - prev.Y;
				const double length = std::sqrt(dx * dx + dy * dy);
				if (length > 0.001)
				{
					const double lateral = KAI_PATROL::formationLateralOffset(slot, count, 1.8);
					if (lateral != 0.0)
					{
						target.X += (-dy / length) * lateral;
						target.Y += (dx / length) * lateral;
					}
					radius = 0.5;
				}
			}
			moveGroupTo(group, target, radius);
		}
		else
			spawnGroup->movingProfile().setAIProfile(new CGrpProfileIdle(spawnGroup));
	}
	group->setEvent(KAI_PATROL::KAI_USER_EVENT_PATROL);
}

SLoadResult CKaiScriptRuntime::bindScript(CAIInstance &instance, CGroup &group, const string &path)
{
	SLoadResult result;
	// The v1 bytecode calls natives through the compiler's native function
	// table; populate it before any handler can run.
	AICOMP::CCompiler::getInstance();
	ensureWaypoints();
	logWorldStateFlags();
	ensureChainsLoaded();

	// NPC-236: fauna groups bind only while KaiFaunaScripts is on; the
	// compiled group is then validated against the fauna verb subset below.
	CGroupNpc *npcGroup = dynamic_cast<CGroupNpc*>(&group);
	const bool fauna = npcGroup == NULL && KaiFaunaScripts.get() && dynamic_cast<CGrpFauna*>(&group) != NULL;
	if (!npcGroup && !fauna)
	{
		result.Error = "group '" + group.getName() + "' is not an NPC group";
		return result;
	}
	CStateInstance *stateInstance = group.getPersistentStateInstance();
	if (!stateInstance)
	{
		result.Error = "group '" + group.getName() + "' has no state instance";
		return result;
	}

	string source;
	string readError;
	if (!readTextFile(path, source, readError))
	{
		result.Error = readError;
		nlwarning("KAI script: %s", readError.c_str());
		return result;
	}

	const KAI_SCRIPT::SKaiCompileResult compiled = KAI_SCRIPT::compileScript(source, path, &CKaiWorldState::instance());
	result.Diagnostics = compiled.Diagnostics;
	// NPC-111: warnings are logged on every load, errors reject the script.
	for (size_t i = 0; i < compiled.Diagnostics.size(); ++i)
		nlwarning("KAI script: %s", compiled.Diagnostics[i].format().c_str());
	if (!compiled.ok())
	{
		result.Error = compiled.Diagnostics.empty() ? "compile failed" : compiled.Diagnostics[0].format();
		return result;
	}

	// NPC-236: role and routine validation is NPC binding machinery; a fauna
	// binding has no role registration and no routine (validateFaunaGroup
	// rejects a routine section outright).
	KAI_ROLES::EKaiRole role = KAI_ROLES::KAI_ROLE_NPC;
	if (!fauna)
	{
		if (!KAI_ROLES::roleFromName(compiled.Group.Role, role))
		{
			result.Error = path + ": unknown role '" + compiled.Group.Role + "'";
			nlwarning("KAI script: %s", result.Error.c_str());
			return result;
		}
		if (compiled.Group.HasRoutine)
		{
			KAI_ROLES::SRoleRules rules;
			rules.AllowFree = compiled.Group.AllowFree;
			string roleError;
			if (!KAI_ROLES::validateSchedule(role, compiled.Group.Post, compiled.Group.Schedule, rules, roleError))
			{
				result.Error = path + ": " + roleError;
				nlwarning("KAI script: %s", result.Error.c_str());
				return result;
			}
		}
	}
	else
	{
		// The fauna group keeps its primitive fauna profile; NPC template
		// properties in the script are ignored, not applied (NPC-236).
		if (compiled.Group.Role != "npc")
			nlwarning("KAI script: %s: role '%s' is ignored on a fauna group", path.c_str(), compiled.Group.Role.c_str());
		if (compiled.Group.HasPost)
			nlwarning("KAI script: %s: post '%s' is ignored on a fauna group", path.c_str(), compiled.Group.Post.c_str());
		if (compiled.Group.HasSheet)
			nlwarning("KAI script: %s: sheet '%s' is ignored on a fauna group", path.c_str(), compiled.Group.Sheet.c_str());
		if (compiled.Group.HasOffDuty)
			nlwarning("KAI script: %s: offduty '%s' is ignored on a fauna group", path.c_str(), compiled.Group.OffDutySheet.c_str());
		if (compiled.Group.HasSwim)
			nlwarning("KAI script: %s: swim '%s' is ignored on a fauna group", path.c_str(), compiled.Group.SwimSheet.c_str());
		vector<string> faunaErrors;
		if (!KAI_FAUNA::validateFaunaGroup(compiled.Group, faunaErrors))
		{
			for (size_t i = 0; i < faunaErrors.size(); ++i)
				nlwarning("KAI script: %s: %s", path.c_str(), faunaErrors[i].c_str());
			result.Error = path + ": " + faunaErrors[0];
			return result;
		}
	}

	const uint32 instanceNumber = instance.getInstanceNumber();
	const uint32 alias = group.getAlias();
	const SKey key(instanceNumber, alias);
	unordered_map<SKey, uint32, SKeyHash>::iterator existing = _BindingIndex.find(key);
	if (existing != _BindingIndex.end())
		releaseBinding(instance, existing->second, true, "rebind");

	SStableBinding *stable = allocateStableBinding();
	const uint32 bindingIndex = constructBinding(*stable);
	SBinding &binding = _Bindings[bindingIndex];
	binding.InstanceNumber = instanceNumber;
	binding.GroupAlias = alias;
	_BindingIndex[key] = bindingIndex;
	indexBinding(key, bindingIndex);
	binding.GroupName = group.getName();
	binding.FilePath = path;
	binding.Group = compiled.Group;
	binding.Fauna = fauna;
	if (!fauna)
	{
		binding.Controller.setRole(role, compiled.Group.AllowFree);
		binding.Gossip = gossipForRole(role);
		loadGossip(binding);
	}
	// NPC-109: seed the saved variables of the script or reload their values
	// from the persistent store.
	initSavedVars(binding, stateInstance);
	if (!fauna)
	{
		reactionsFor(instanceNumber).registerNpc(alias);
		if (role == KAI_ROLES::KAI_ROLE_NPC || role == KAI_ROLES::KAI_ROLE_MERCHANT)
			dangerFor(instanceNumber).registerNpc(alias, &binding.Controller, role);
	}

	if (compiled.Group.Alias != group.getName() && compiled.Group.Alias != toString(alias))
	{
		nlwarning("KAI script: group '%s' (%u) script '%s' names group '%s'",
			group.getName().c_str(), alias, path.c_str(), compiled.Group.Alias.c_str());
	}

	// AUDIT-149: watching reads and compiles the script file a second time and
	// keeps a copy of the compiled group per watched group. The bind above has
	// already read, compiled and logged the file, so watch only while the dev
	// CVar is on: with KaiHotReload off the work had no effect at all.
	// NPC-236: fauna bindings are not watched; kaiLoadScript rebinds them.
	if (!fauna && _HotReload.enabled())
	{
		vector<KAI_SCRIPT::SDiagnostic> watchDiagnostics;
		_HotReload.watchScript(instanceNumber, alias, binding.GroupName, path, watchDiagnostics);
		for (size_t i = 0; i < watchDiagnostics.size(); ++i)
			nlwarning("KAI hot reload: %s", watchDiagnostics[i].format().c_str());
	}

	const uint64 nowTick = currentRyzomTick();
	const uint32 day = KAI_SCHEDULE::ryzomDayOfTick(nowTick);
	const uint8 dayType = KAI_SCHEDULE::kaiDayTypeFromRyzomDay(day);
	const uint16 jitterMinutes = (uint16)std::min<uint32>((uint32)KAI_SCHEDULE::KAI_MAX_SLOT_JITTER, KaiRoutineJitterMinutes.get());
	const uint8 antiRepeat = (uint8)std::min<uint32>(100u, KaiRoutineAntiRepeatPercent.get());

	if (compiled.Group.HasRoutine)
	{
		const uint16 reliefPost = reliefPostForGroup(instance, binding);
		if (reliefPost != 0)
		{
			// NPC-206: both guards of a post share the post-keyed relief jitter
			instance.kaiScheduleRunner().registerNpc(alias, &binding.Group.Schedule, nowTick, jitterMinutes, 0, 0, reliefPost, KAI_SCHEDULE::KAI_HASH_STREAM_RELIEF);
			binding.Controller.setSchedule(&binding.Group.Schedule, alias);
			binding.Controller.setSharedReliefJitter(reliefPost, jitterMinutes);
		}
		else
		{
			instance.kaiScheduleRunner().registerNpc(alias, &binding.Group.Schedule, nowTick, jitterMinutes, 0);
			binding.Controller.setSchedule(&binding.Group.Schedule, alias);
			binding.Controller.setSlotJitter(jitterMinutes);
		}
		binding.Controller.setAntiRepeatPercent(antiRepeat);
		binding.Controller.deriveFromTick(nowTick, dayType);
		// AUDIT-150: ambient chatter reads the pool rows of the bound routine,
		// so the binding is what registers the NPC. Attach it even when the
		// pool file is empty: KaiAmbientFile can be set on a running service,
		// and only the bind path gets a chance to register the NPC list.
		instance.kaiAmbient().attachNpc(alias, &binding.Group.Schedule, compiled.Group.Role);
		// NPC-196/NPC-212: chatter stays quiet while the group fights or a panic
		// danger response owns it, and its lines share the group's speech budget
		// and duplicate memory with the script say lines and the scene lines.
		instance.kaiAmbient().setSpeechBusyCheck(&CKaiScriptRuntime::ambientGroupBusyForSpeech);
		instance.kaiAmbient().setSpeechGate(&CKaiScriptRuntime::ambientSpeechGate);
		if (role == KAI_ROLES::KAI_ROLE_GUARD)
			guardsFor(instanceNumber).registerGuard(alias, &binding.Controller);
	}
	else if (!fauna)
	{
		reliefUnbind(instanceNumber, alias);
	}

	nlinfo("KAI script: %s'%s' (%u:%u) loaded from '%s' role=%s routineRows=%u handlers=%u jitter=%u antiRepeat=%u",
		fauna ? "fauna group " : "group ", binding.GroupName.c_str(), instanceNumber, alias, path.c_str(), compiled.Group.Role.c_str(),
		(uint32)compiled.Group.Schedule.Rows.size(), (uint32)compiled.Group.Handlers.size(),
		(uint32)jitterMinutes, (uint32)antiRepeat);

	if (!fauna && configurePatrol(binding))
		syncPatrolGate(instance, binding, nowTick);
	if (compiled.Group.HasRoutine)
	{
		applyRoutineSlot(binding, instance, nowTick);
		refreshBreakPlan(binding, day);
	}

	// the group may have spawned before the script was loaded: run the
	// spawn handler now.
	dispatchStateEvent(stateInstance, "start_of_state");

	result.Ok = true;
	return result;
}

} // namespace KAI_RUNTIME

namespace KAI_RUNTIME
{
// Namespace-level entry used by CStateInstance::processStateEvent (declared
// in state_instance.h) to keep the AI state machine independent of the
// script runtime header.
void dispatchStateEvent(CStateInstance *stateInstance, const string &eventName)
{
	CKaiScriptRuntime::instance().dispatchStateEvent(stateInstance, eventName);
}
}

// ---------------------------------------------------------------------------
// Commands used by the KAI service config.
// ---------------------------------------------------------------------------

NLMISC_COMMAND(kaiWaypointsFile, "load the KAI routine waypoint table", "<file>")
{
	if (args.size() != 1)
		return false;
	string error;
	if (!KAI_RUNTIME::CKaiScriptRuntime::instance().loadWaypoints(args[0], error))
	{
		log.displayNL("kaiWaypointsFile failed: %s", error.c_str());
		return false;
	}
	return true;
}

NLMISC_COMMAND(kaiLoadScript, "bind a KAI .kai script to a group", "<aiInstanceNumber> <groupName> <file>")
{
	if (args.size() != 3)
		return false;
	const uint32 instanceNumber = (uint32)atoi(args[0].c_str());
	CAIInstance *instance = CAIS::instance().getAIInstance(instanceNumber);
	if (!instance)
	{
		log.displayNL("kaiLoadScript: no AI instance %u", instanceNumber);
		return false;
	}

	CGroup *group = NULL;
	vector<CGroup*> groups;
	instance->findGroup(groups, args[1]);
	if (groups.size() == 1)
		group = groups.front();
	else if (groups.empty())
	{
		const uint32 alias = (uint32)atoi(args[1].c_str());
		if (alias != 0)
			group = instance->findGroup(alias);
	}
	if (!group)
	{
		log.displayNL("kaiLoadScript: group '%s' not found in instance %u (%u matches)",
			args[1].c_str(), instanceNumber, (uint32)groups.size());
		return false;
	}

	const KAI_RUNTIME::SLoadResult result = KAI_RUNTIME::CKaiScriptRuntime::instance().bindScript(*instance, *group, args[2]);
	if (!result.Ok)
	{
		log.displayNL("kaiLoadScript: '%s' rejected: %s", args[2].c_str(), result.Error.c_str());
		return false;
	}
	log.displayNL("kaiLoadScript: '%s' bound to group '%s'", args[2].c_str(), group->getName().c_str());
	return true;
}

static void collectContinentRoadGraph(CContinent &continent, KAI_ROADS::SGraph &graph,
	std::map<CNpcZone*, uint32> &zoneIds)
{
	graph.Zones.clear();
	graph.Roads.clear();
	zoneIds.clear();
	uint32 nextZoneId = 1;
	for (CCont<CRegion>::iterator regionIt = continent.regions().begin();
		regionIt != continent.regions().end(); ++regionIt)
	{
		CRegion *region = *regionIt;
		if (!region)
			continue;
		for (CCont<CCellZone>::iterator cellZoneIt = region->cellZones().begin();
			cellZoneIt != region->cellZones().end(); ++cellZoneIt)
		{
			CCellZone *cellZone = *cellZoneIt;
			if (!cellZone)
				continue;
			for (CCont<CCell>::iterator cellIt = cellZone->cells().begin();
				cellIt != cellZone->cells().end(); ++cellIt)
			{
				CCell *cell = *cellIt;
				if (!cell)
					continue;
				for (uint32 i = 0; i < (uint32)cell->npcZoneCount(); ++i)
				{
					CNpcZone *zone = cell->npcZone(i);
					if (!zone || zoneIds.find(zone) != zoneIds.end())
						continue;
					const uint32 id = nextZoneId++;
					zoneIds[zone] = id;
					graph.Zones.push_back(KAI_ROADS::SZone(id, zone->getAliasTreeOwner().getName(),
						!zone->roads().empty()));
				}
			}
		}
	}
	uint32 nextRoadId = 1;
	for (CCont<CRegion>::iterator regionIt = continent.regions().begin();
		regionIt != continent.regions().end(); ++regionIt)
	{
		CRegion *region = *regionIt;
		if (!region)
			continue;
		for (CCont<CCellZone>::iterator cellZoneIt = region->cellZones().begin();
			cellZoneIt != region->cellZones().end(); ++cellZoneIt)
		{
			CCellZone *cellZone = *cellZoneIt;
			if (!cellZone)
				continue;
			for (CCont<CCell>::iterator cellIt = cellZone->cells().begin();
				cellIt != cellZone->cells().end(); ++cellIt)
			{
				CCell *cell = *cellIt;
				if (!cell)
					continue;
				CAliasCont<CRoad> &roads = cell->roads();
				for (uint32 i = 0; i < roads.size(); ++i)
				{
					CRoad *road = roads[i];
					if (!road)
						continue;
					CNpcZone *startZone = road->startZone();
					CNpcZone *endZone = road->endZone();
					bool startValid = startZone != NULL;
					bool endValid = endZone != NULL;
					uint32 startId = 0;
					uint32 endId = 0;
					if (startValid)
					{
						std::map<CNpcZone*, uint32>::const_iterator it = zoneIds.find(startZone);
						if (it != zoneIds.end())
							startId = it->second;
						else
							startValid = false;
					}
					if (endValid)
					{
						std::map<CNpcZone*, uint32>::const_iterator it = zoneIds.find(endZone);
						if (it != zoneIds.end())
							endId = it->second;
						else
							endValid = false;
					}
					graph.Roads.push_back(KAI_ROADS::SRoad(nextRoadId++, startId, endId, startValid, endValid));
				}
			}
		}
	}
}

NLMISC_COMMAND(kaiRoadsReport, "report road network and waypoint zones (NPC-124)", "[aiInstanceNumber]")
{
	if (args.size() > 1)
		return false;
	std::vector<CAIInstance*> instances;
	if (args.size() == 1)
	{
		const uint32 instanceNumber = (uint32)atoi(args[0].c_str());
		CAIInstance *instance = CAIS::instance().getAIInstance(instanceNumber);
		if (!instance)
		{
			log.displayNL("kaiRoadsReport: no AI instance %u", instanceNumber);
			return false;
		}
		instances.push_back(instance);
	}
	else
	{
		for (CCont<CAIInstance>::iterator it = CAIS::instance().aiinstances().begin();
			it != CAIS::instance().aiinstances().end(); ++it)
		{
			if (*it)
				instances.push_back(*it);
		}
	}
	if (instances.empty())
	{
		log.displayNL("kaiRoadsReport: no AI instance loaded");
		return false;
	}

	const std::map<std::string, KAI_RUNTIME::SWaypoint> &waypoints = KAI_RUNTIME::CKaiScriptRuntime::instance().waypoints();
	for (size_t instanceIndex = 0; instanceIndex < instances.size(); ++instanceIndex)
	{
		CAIInstance *instance = instances[instanceIndex];
		bool reportedContinent = false;
		for (CCont<CContinent>::iterator continentIt = instance->continents().begin();
			continentIt != instance->continents().end(); ++continentIt)
		{
			CContinent *continent = *continentIt;
			if (!continent)
				continue;
			reportedContinent = true;
			KAI_ROADS::SGraph graph;
			std::map<CNpcZone*, uint32> zoneIds;
			collectContinentRoadGraph(*continent, graph, zoneIds);
			std::vector<KAI_ROADS::SWaypoint> waypointInputs;
			waypointInputs.reserve(waypoints.size());
			for (std::map<std::string, KAI_RUNTIME::SWaypoint>::const_iterator it = waypoints.begin();
				it != waypoints.end(); ++it)
			{
				const CAIVector pos(it->second.X, it->second.Y);
				CNpcZone *zone = NULL;
				CContinent *waypointContinent = instance->locateContinentForPos(pos);
				if (waypointContinent)
					zone = waypointContinent->findNpcZone(pos);
				uint32 zoneId = KAI_ROADS::KAI_ROADS_NO_ZONE;
				if (zone)
				{
					std::map<CNpcZone*, uint32>::const_iterator zoneIt = zoneIds.find(zone);
					if (zoneIt != zoneIds.end())
						zoneId = zoneIt->second;
				}
				waypointInputs.push_back(KAI_ROADS::SWaypoint(it->first, zoneId));
			}
			const KAI_ROADS::SReport report = KAI_ROADS::analyze(graph, waypointInputs);
			const bool gate = report.ZoneCount > 0 && report.RoadCount > 0 && report.ZonesWithoutRoad == 0
				&& report.LargestComponentZones == report.ZoneCount && report.WaypointCount > 0
				&& report.WaypointsOutsideZone == 0 && report.WaypointsUnreachable == 0;
			log.displayNL("kaiRoadsReport: instance %u continent '%s' zones=%u roads=%u roadsMissingStart=%u roadsMissingEnd=%u zonesWithoutRoad=%u largestComponent=%u/%u (%.1f%%) components=%u",
				instance->getInstanceNumber(), continent->getName().c_str(), report.ZoneCount,
				report.RoadCount, report.RoadsMissingStart, report.RoadsMissingEnd,
				report.ZonesWithoutRoad, report.LargestComponentZones, report.ZoneCount,
				report.LargestComponentShare * 100.0, report.ComponentCount);
			log.displayNL("kaiRoadsReport: instance %u continent '%s' waypoints=%u inZone=%u outsideZone=%u first='%s' firstInZone=%u reachableZonesFromFirst=%u unreachableFromFirst=%u",
				instance->getInstanceNumber(), continent->getName().c_str(), report.WaypointCount,
				report.WaypointsInZone, report.WaypointsOutsideZone, report.FirstWaypointName.c_str(),
				report.FirstWaypointInZone ? 1u : 0u, report.ReachableZonesFromFirst,
				report.WaypointsUnreachable);
			log.displayNL("kaiRoadsReport: instance %u continent '%s' gate=%s (require zones>0, roads>0, connected graph, all waypoints in a zone and reachable)",
				instance->getInstanceNumber(), continent->getName().c_str(), gate ? "continue" : "stop");
		}
		if (!reportedContinent)
			log.displayNL("kaiRoadsReport: instance %u has no continent loaded", instance->getInstanceNumber());
	}
	return true;
}

NLMISC_COMMAND(kaiAttract, "start a viewer attraction event at a group (NPC-77)", "<aiInstanceNumber> <groupName> [durationSeconds] [radiusMetres] [capacity]")
{
	if (args.size() < 2 || args.size() > 5)
		return false;
	const uint32 instanceNumber = (uint32)atoi(args[0].c_str());
	CAIInstance *instance = CAIS::instance().getAIInstance(instanceNumber);
	if (!instance)
	{
		log.displayNL("kaiAttract: no AI instance %u", instanceNumber);
		return false;
	}

	CGroup *group = NULL;
	vector<CGroup*> groups;
	instance->findGroup(groups, args[1]);
	if (groups.size() == 1)
		group = groups.front();
	else if (groups.empty())
	{
		const uint32 alias = (uint32)atoi(args[1].c_str());
		if (alias != 0)
			group = instance->findGroup(alias);
	}
	if (!group)
	{
		log.displayNL("kaiAttract: group '%s' not found in instance %u (%u matches)",
			args[1].c_str(), instanceNumber, (uint32)groups.size());
		return false;
	}

	CGroupNpc *npc = dynamic_cast<CGroupNpc*>(group);
	CSpawnGroupNpc *spawnGroup = npc != NULL ? npc->getSpawnObj() : NULL;
	if (spawnGroup == NULL)
	{
		log.displayNL("kaiAttract: group '%s' has no spawned NPC group", group->getName().c_str());
		return false;
	}
	CAIVector pos;
	if (!spawnGroup->calcCenterPos(pos))
	{
		log.displayNL("kaiAttract: group '%s' has no live bot position", group->getName().c_str());
		return false;
	}

	uint32 durationSeconds = KaiAttractionDurationSeconds.get();
	if (args.size() >= 3)
		durationSeconds = (uint32)atoi(args[2].c_str());
	uint32 radius = KaiAttractionRadius.get();
	if (args.size() >= 4)
		radius = (uint32)atoi(args[3].c_str());
	uint32 capacity = KaiAttractionCapacity.get();
	if (args.size() >= 5)
		capacity = (uint32)atoi(args[4].c_str());

	const KAI_ATTRACTION::SKaiAttractionParams params = KAI_RUNTIME::makeAttractionParams(radius,
		KaiAttractionStandRadius.get(), capacity, durationSeconds, KaiAttractionWatchSeconds.get(),
		KaiAttractionCooldownSeconds.get());
	const uint32 effectiveDurationSeconds = (uint32)(params.DurationTicks / KAI_ATTRACTION::KAI_ATTRACTION_TICKS_PER_SECOND);

	const uint64 nowTick = KAI_RUNTIME::CKaiScriptRuntime::currentRyzomTick();
	if (!instance->kaiAttractions().startEvent(group->getAlias(), pos.x().asDouble(), pos.y().asDouble(), params, nowTick))
	{
		log.displayNL("kaiAttract: event for group '%s' (alias %u) not started (already active or invalid parameters)",
			group->getName().c_str(), group->getAlias());
		return false;
	}
	log.displayNL("kaiAttract: event %u started at group '%s' (%f,%f), %u s, radius %f m, %u spots",
		group->getAlias(), group->getName().c_str(), pos.x().asDouble(), pos.y().asDouble(),
		effectiveDurationSeconds, params.Radius, params.Capacity);
	return true;
}
