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

// NPC-68: NPC-to-NPC scene - point claims, alternating say/facing beats,
// per-pair cooldown so scenes do not repeat.

#include "stdpch.h"
#include "kai_scene.h"

#include <gtest/gtest.h>

using namespace KAI_SCENE;
using namespace KAI_FREEPOINT;

namespace
{
	std::vector<SKaiSceneBeat> Events;

	void collect(const SKaiSceneBeat &event)
	{
		Events.push_back(event);
	}

	uint64 tickAt(uint32 day, uint16 minute)
	{
		return (uint64)day * KAI_SCHEDULE::KAI_DAY_IN_TICKS
			+ (uint64)minute * KAI_SCHEDULE::KAI_TICKS_PER_MINUTE;
	}

	const char *ScenesTwo =
		"# comment\n"
		"scene;market;1200\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;hello there\n"
		"say;nice weather\n"
		"scene;forge\n"
		"point;5\n"
		"point;6\n"
		"npc;20\n"
		"npc;21\n"
		"say;the bell is hot\n";
}

TEST(KaiScene, ParseAcceptReject)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	ASSERT_TRUE(parseScenes(ScenesTwo, "scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)2);
	EXPECT_EQ(scenes[0].Name, "market");
	EXPECT_EQ(scenes[0].CooldownTicks, (uint32)1200);
	ASSERT_EQ(scenes[0].Points.size(), (size_t)2);
	EXPECT_EQ(scenes[0].Points[0], (uint16)1);
	ASSERT_EQ(scenes[0].Participants.size(), (size_t)2);
	EXPECT_EQ(scenes[0].Participants[1], (uint32)11);
	ASSERT_EQ(scenes[0].Lines.size(), (size_t)2);
	EXPECT_EQ(scenes[0].Lines[1], "nice weather");
	EXPECT_EQ(scenes[1].CooldownTicks, (uint32)KAI_SCENE_DEFAULT_COOLDOWN_TICKS);
	EXPECT_EQ(scenes[1].Lines[0], "the bell is hot");

	// Directive before the first scene.
	EXPECT_FALSE(parseScenes("point;1\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scenes.txt:1:"), std::string::npos);
	EXPECT_EQ(scenes.size(), (size_t)0);

	// Unknown directive.
	EXPECT_FALSE(parseScenes("scene;a\nnpc;1\nnpc;2\npoint;1\npoint;2\ntalk;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scenes.txt:6:"), std::string::npos);

	// One point per participant required.
	EXPECT_FALSE(parseScenes("scene;a\nnpc;1\nnpc;2\npoint;1\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("needs one point per npc"), std::string::npos);

	// Too many participants.
	EXPECT_FALSE(parseScenes("scene;a\nnpc;1\nnpc;2\nnpc;3\nnpc;4\npoint;1\npoint;2\npoint;3\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("more than 3 participants"), std::string::npos);

	// Too many lines.
	std::string many = "scene;a\nnpc;1\nnpc;2\npoint;1\npoint;2\n";
	for (int i = 0; i < 9; ++i)
		many += "say;line\n";
	EXPECT_FALSE(parseScenes(many, "scenes.txt", scenes, error));
	EXPECT_NE(error.find("more than 8 lines"), std::string::npos);

	// Bad cooldown.
	EXPECT_FALSE(parseScenes("scene;a;10001\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("cooldownTicks"), std::string::npos);
}

TEST(KaiScene, ParseEmoteDirectives)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	const char *text =
		"scene;emotes;100\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"emote;smile\n"
		"say;hello there\n"
		"say;plain line\n"
		"emote;laugh\n"
		"say;good bye\n";
	ASSERT_TRUE(parseScenes(text, "scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)1);
	ASSERT_EQ(scenes[0].Lines.size(), (size_t)3);
	ASSERT_EQ(scenes[0].Emotes.size(), (size_t)3);
	EXPECT_EQ(scenes[0].Emotes[0], "smile");
	EXPECT_EQ(scenes[0].Emotes[1], "");
	EXPECT_EQ(scenes[0].Emotes[2], "laugh");

	// The beat carries the emote of its own say line only.
	CKaiScenes manager;
	uint32 sceneId = manager.addScene(scenes[0]);
	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	Events.clear();
	ASSERT_TRUE(manager.startScene(sceneId, 100, &spots, 1000, collect));
	manager.update(1000, collect);
	ASSERT_EQ(Events.size(), (size_t)3); // 2 TRAVEL + beat 0
	EXPECT_EQ(Events[2].Kind, KAI_SCENE_SAY);
	EXPECT_EQ(Events[2].Emote, "smile");
	manager.update(1100, collect);
	ASSERT_EQ(Events.size(), (size_t)4);
	EXPECT_EQ(Events[3].Kind, KAI_SCENE_SAY);
	EXPECT_EQ(Events[3].Emote, "");
	manager.update(1200, collect);
	ASSERT_EQ(Events.size(), (size_t)5);
	EXPECT_EQ(Events[4].Kind, KAI_SCENE_SAY);
	EXPECT_EQ(Events[4].Emote, "laugh");

	// Two emote directives in a row are rejected.
	EXPECT_FALSE(parseScenes("scene;a\npoint;1\npoint;2\nnpc;1\nnpc;2\nemote;smile\nemote;laugh\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("without following say"), std::string::npos);
	// An emote at the end without a say is rejected.
	EXPECT_FALSE(parseScenes("scene;a\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\nemote;smile\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("without following say"), std::string::npos);
	// Unknown emote names are rejected with file:line.
	EXPECT_FALSE(parseScenes("scene;a\npoint;1\npoint;2\nnpc;1\nnpc;2\nemote;appreciate\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scenes.txt:6:"), std::string::npos);
	EXPECT_NE(error.find("unknown animation emote 'appreciate'"), std::string::npos);

	// Max lines still counts say lines only: 8 say lines with emotes load.
	std::string many = "scene;a\nnpc;1\nnpc;2\npoint;1\npoint;2\n";
	for (int i = 0; i < 8; ++i)
		many += "emote;smile\nsay;line\n";
	EXPECT_TRUE(parseScenes(many, "scenes.txt", scenes, error)) << error;
}

TEST(KaiScene, RunClaimsPointsAndAlternatesBeats)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	ASSERT_TRUE(parseScenes(ScenesTwo, "scenes.txt", scenes, error)) << error;

	CKaiScenes manager;
	EXPECT_EQ(manager.addScene(scenes[0]), (uint32)1);
	EXPECT_EQ(manager.addScene(scenes[1]), (uint32)2);

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));

	Events.clear();
	ASSERT_TRUE(manager.startScene(1, 100, &spots, 1000, collect));
	ASSERT_TRUE(manager.isActive(1));
	ASSERT_EQ(Events.size(), (size_t)2); // TRAVEL per participant
	EXPECT_EQ(Events[0].Kind, KAI_SCENE_TRAVEL);
	EXPECT_EQ(Events[0].Speaker, (uint32)10);
	EXPECT_EQ(Events[0].Waypoint, (uint16)1);
	EXPECT_EQ(Events[1].Speaker, (uint32)11);
	EXPECT_EQ(Events[1].Waypoint, (uint16)2);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 10, 1000));
	EXPECT_TRUE(spots.isHeldBy(100, 2, 11, 1000));

	// Beats: speaker cycles, facing is the next participant.
	Events.clear();
	manager.update(1000, collect);
	ASSERT_EQ(Events.size(), (size_t)1);
	EXPECT_EQ(Events[0].Kind, KAI_SCENE_SAY);
	EXPECT_EQ(Events[0].Speaker, (uint32)10);
	EXPECT_EQ(Events[0].Facing, (uint32)11);
	EXPECT_EQ(Events[0].BeatIndex, (uint8)0);
	EXPECT_EQ(Events[0].Line, "hello there");
	manager.update(1099, collect);
	EXPECT_EQ(Events.size(), (size_t)1); // no beat before 1100
	manager.update(1100, collect);
	ASSERT_EQ(Events.size(), (size_t)2);
	EXPECT_EQ(Events[1].Speaker, (uint32)11);
	EXPECT_EQ(Events[1].Facing, (uint32)10);
	EXPECT_EQ(Events[1].BeatIndex, (uint8)1);
	EXPECT_EQ(Events[1].Line, "nice weather");

	// Scene ends at 1200: one END, points go into retention grace.
	Events.clear();
	manager.update(1199, collect);
	EXPECT_EQ(Events.size(), (size_t)0);
	manager.update(1200, collect);
	ASSERT_EQ(Events.size(), (size_t)1);
	EXPECT_EQ(Events[0].Kind, KAI_SCENE_END);
	EXPECT_FALSE(manager.isActive(1));		EXPECT_TRUE(spots.isReservedBy(100, 1, 10, 1200));
		const uint64 reservedUntil = 1000 + (uint64)2 * KAI_SCENE_BEAT_TICKS
			+ KAI_SCENE_LEASE_MARGIN_TICKS + KAI_FREEPOINT_DEFAULT_GRACE_TICKS;
		EXPECT_TRUE(spots.isReservedBy(100, 1, 10, reservedUntil - 1));
		EXPECT_EQ(spots.ownerOf(100, 1, reservedUntil), KAI_FREEPOINT_FREE);

	// Starting an unknown or twice-started scene does nothing.
	EXPECT_FALSE(manager.startScene(3, 100, &spots, 1700, collect));
	EXPECT_FALSE(manager.startScene(0, 100, &spots, 1700, collect));
}

TEST(KaiScene, BlockedPointRollsBackFreshClaims)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	ASSERT_TRUE(parseScenes(ScenesTwo, "scenes.txt", scenes, error)) << error;

	CKaiScenes manager;
	uint32 sceneId = manager.addScene(scenes[0]);

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	// NPC 5 holds point 2.
	ASSERT_EQ(spots.claim(100, 2, 5, 1000), KAI_CLAIM_OK);

	Events.clear();
	EXPECT_FALSE(manager.startScene(sceneId, 100, &spots, 1000, collect));
	EXPECT_FALSE(manager.isActive(sceneId));
	EXPECT_EQ(Events.size(), (size_t)0);
	// The fresh claim on point 1 rolled back without grace.
	EXPECT_EQ(spots.ownerOf(100, 1, 1001), KAI_FREEPOINT_FREE);		// NPC 5 keeps its lease, then frees the point for the retry.
		EXPECT_TRUE(spots.isHeldBy(100, 2, 5, 1001));
		ASSERT_TRUE(spots.release(100, 2, 5, 1050, 0));

		// A participant already holding its point renews instead of failing.
		ASSERT_EQ(spots.claim(100, 1, 10, 1100, 50), KAI_CLAIM_OK); // npc 10 routine lease, ends 1150
	ASSERT_TRUE(manager.startScene(sceneId, 100, &spots, 1100, collect));
	EXPECT_EQ(Events.size(), (size_t)2);
	EXPECT_TRUE(spots.isHeldBy(100, 1, 10, 1200)); // lease extended to the scene end
}

TEST(KaiScene, PairCooldownBlocksRepeatScenes)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	ASSERT_TRUE(parseScenes(ScenesTwo, "scenes.txt", scenes, error)) << error;

	CKaiScenes manager;
	uint32 market = manager.addScene(scenes[0]); // npc 10, 11, cooldown 1200
	uint32 forge = manager.addScene(scenes[1]); // npc 20, 21, default cooldown

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));
	ASSERT_TRUE(spots.addSpot(100, 2));
	ASSERT_TRUE(spots.addSpot(100, 5));
	ASSERT_TRUE(spots.addSpot(100, 6));

	Events.clear();
	ASSERT_TRUE(manager.startScene(market, 100, &spots, 1000, collect));
	// A scene sharing the pair (10,11) is blocked while cooling down.
	EXPECT_FALSE(manager.startScene(market, 100, &spots, 2199, collect));
	EXPECT_TRUE(manager.pairCoolingDown(10, 11, 2199));
	// A disjoint pair runs.
	ASSERT_TRUE(manager.startScene(forge, 100, &spots, 2199, collect));
	EXPECT_FALSE(manager.pairCoolingDown(10, 11, 2200));
	Events.clear();
	manager.update(2500, collect); // market already ended, forge ends at 2300

	// After the market cooldown the pair scene runs again.
	ASSERT_TRUE(manager.startScene(market, 100, &spots, 2200, collect));
	EXPECT_TRUE(manager.pairCoolingDown(11, 10, 3399)); // pair key is unordered

	// Abort releases points into grace, keeps the cooldown, no END.
	Events.clear();
	manager.abort(market, 100, &spots, 2300);
	EXPECT_FALSE(manager.isActive(market));
	EXPECT_EQ(Events.size(), (size_t)0);
	EXPECT_TRUE(spots.isReservedBy(100, 1, 10, 2300));
	EXPECT_FALSE(manager.startScene(market, 100, &spots, 3399, collect));
	manager.clear();
	EXPECT_EQ(manager.sceneCount(), (size_t)0);
}

TEST(KaiScene, ParseDayAndWindowDirectives)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	const char *text =
		"scene;festival;600\n"
		"day; festival\n"
		"window; 18:00 ; 22:00 \n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;x\n"
		"scene;plain\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;y\n";
	ASSERT_TRUE(parseScenes(text, "scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)2);
	EXPECT_EQ(scenes[0].DayMask, (uint8)KAI_SCHEDULE::KAI_DAY_FESTIVAL);
	EXPECT_EQ(scenes[0].WindowStart, (uint16)(18 * 60));
	EXPECT_EQ(scenes[0].WindowEnd, (uint16)(22 * 60));
	EXPECT_EQ(scenes[1].DayMask, (uint8)KAI_SCENE_DEFAULT_DAY_MASK);
	EXPECT_EQ(scenes[1].DayMask, (uint8)KAI_SCHEDULE::KAI_DAY_ANY);
	EXPECT_EQ(scenes[1].WindowStart, (uint16)KAI_SCENE_DEFAULT_WINDOW_START);
	EXPECT_EQ(scenes[1].WindowEnd, (uint16)KAI_SCENE_DEFAULT_WINDOW_END);
	EXPECT_EQ(scenes[1].WindowEnd, (uint16)KAI_SCHEDULE::KAI_MINUTES_PER_DAY);

	// Explicit workday and any masks parse.
	ASSERT_TRUE(parseScenes("scene;a\nday;workday\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error)) << error;
	EXPECT_EQ(scenes[0].DayMask, (uint8)KAI_SCHEDULE::KAI_DAY_WORKDAY);
	ASSERT_TRUE(parseScenes("scene;a\nday;any\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error)) << error;
	EXPECT_EQ(scenes[0].DayMask, (uint8)KAI_SCHEDULE::KAI_DAY_ANY);

	// Latest accepted end minute is 23:59.
	ASSERT_TRUE(parseScenes("scene;a\nwindow;23:00;23:59\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error)) << error;
	EXPECT_EQ(scenes[0].WindowStart, (uint16)(23 * 60));
	EXPECT_EQ(scenes[0].WindowEnd, (uint16)(23 * 60 + 59));

	// Unknown or empty day.
	EXPECT_FALSE(parseScenes("scene;a\nday;holiday\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scenes.txt:2:"), std::string::npos);
	EXPECT_NE(error.find("invalid scene day 'holiday'"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\nday;\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("invalid scene day ''"), std::string::npos);

	// Bad clock format (hour 24, minute 60, one-digit hour).
	EXPECT_FALSE(parseScenes("scene;a\nwindow;24:00;01:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("expected window;HH:MM;HH:MM (00:00..23:59)"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\nwindow;12:60;13:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("expected window;HH:MM;HH:MM (00:00..23:59)"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\nwindow;7:00;18:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("expected window;HH:MM;HH:MM (00:00..23:59)"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\nwindow;18:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("expected window;HH:MM;HH:MM"), std::string::npos);

	// Empty or reversed windows are rejected; no overnight windows.
	EXPECT_FALSE(parseScenes("scene;a\nwindow;18:00;18:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scene window start must be before its end"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\nwindow;22:00;06:00\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("scene window start must be before its end"), std::string::npos);
}

TEST(KaiScene, SceneAllowedAtDayAndWindow)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	const char *text =
		"scene;festival_fire;3000\n"
		"day;festival\n"
		"window;18:00;22:00\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;x\n"
		"scene;workday_sweep;3000\n"
		"day;workday\n"
		"window;06:00;18:00\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;y\n"
		"scene;always;3000\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;z\n"
		"scene;late;3000\n"
		"window;23:00;23:59\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;w\n";
	ASSERT_TRUE(parseScenes(text, "scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)4);

	const uint32 workday = 0;
	const uint32 festival = KAI_SCHEDULE::KAI_DEFAULT_FESTIVAL_WEEKDAY;
	ASSERT_EQ(KAI_SCHEDULE::kaiDayTypeFromRyzomDay(workday), (uint8)KAI_SCHEDULE::KAI_DAY_WORKDAY);
	ASSERT_EQ(KAI_SCHEDULE::kaiDayTypeFromRyzomDay(festival), (uint8)KAI_SCHEDULE::KAI_DAY_FESTIVAL);
	const uint64 lastTick = (uint64)KAI_SCHEDULE::KAI_TICKS_PER_MINUTE - 1;

	// Festival-only scene, 18:00 inclusive to 22:00 exclusive.
	EXPECT_TRUE(sceneAllowedAt(scenes[0], tickAt(festival, 18 * 60)));
	EXPECT_TRUE(sceneAllowedAt(scenes[0], tickAt(festival, 21 * 60 + 59) + lastTick));
	EXPECT_FALSE(sceneAllowedAt(scenes[0], tickAt(festival, 17 * 60 + 59) + lastTick));
	EXPECT_FALSE(sceneAllowedAt(scenes[0], tickAt(festival, 22 * 60)));
	EXPECT_FALSE(sceneAllowedAt(scenes[0], tickAt(workday, 19 * 60)));

	// Workday-only scene, 06:00 inclusive to 18:00 exclusive.
	EXPECT_TRUE(sceneAllowedAt(scenes[1], tickAt(workday, 6 * 60)));
	EXPECT_TRUE(sceneAllowedAt(scenes[1], tickAt(workday, 17 * 60 + 59) + lastTick));
	EXPECT_FALSE(sceneAllowedAt(scenes[1], tickAt(workday, 5 * 60 + 59) + lastTick));
	EXPECT_FALSE(sceneAllowedAt(scenes[1], tickAt(workday, 18 * 60)));
	EXPECT_FALSE(sceneAllowedAt(scenes[1], tickAt(festival, 12 * 60)));

	// Defaults: any day type, all day.
	EXPECT_TRUE(sceneAllowedAt(scenes[2], tickAt(workday, 0)));
	EXPECT_TRUE(sceneAllowedAt(scenes[2], tickAt(festival, 23 * 60 + 59) + lastTick));
	EXPECT_TRUE(sceneAllowedAt(scenes[2], tickAt(festival + 1, 0)));

	// Window end 23:59 still ends before the last minute of the day.
	EXPECT_TRUE(sceneAllowedAt(scenes[3], tickAt(workday, 23 * 60)));
	EXPECT_TRUE(sceneAllowedAt(scenes[3], tickAt(workday, 23 * 60 + 58) + lastTick));
	EXPECT_FALSE(sceneAllowedAt(scenes[3], tickAt(workday, 23 * 60 + 59)));
}

TEST(KaiScene, ParseCrowdDirective)
{
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	const char *text =
		"scene;crowded;3000\n"
		"crowd;12;5\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;hello\n"
		"scene;plain;3000\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;plain\n";
	ASSERT_TRUE(parseScenes(text, "scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)2);
	EXPECT_EQ(scenes[0].CrowdRadius, (uint32)12);
	EXPECT_EQ(scenes[0].CrowdCapacity, (uint32)5);
	EXPECT_EQ(scenes[1].CrowdRadius, (uint32)0);
	EXPECT_EQ(scenes[1].CrowdCapacity, (uint32)0);

	// Radius and capacity are bounded; the full directive is required.
	EXPECT_FALSE(parseScenes("scene;a\ncrowd;0;5\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("crowd radius must be 1..100"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\ncrowd;101;5\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("crowd radius must be 1..100"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\ncrowd;10;0\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("crowd capacity must be 1..16"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\ncrowd;10;17\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("crowd capacity must be 1..16"), std::string::npos);
	EXPECT_FALSE(parseScenes("scene;a\ncrowd;10\npoint;1\npoint;2\nnpc;1\nnpc;2\nsay;x\n", "scenes.txt", scenes, error));
	EXPECT_NE(error.find("expected crowd;<radius>;<capacity>"), std::string::npos);

	// Crowd event ids do not collide with gathering ids or group aliases.
	EXPECT_NE(crowdEventId(1), crowdEventId(2));
	EXPECT_GT(crowdEventId(1), (uint32)1000000000u);
}

TEST(KaiScene, TwoParticipantsNeverShareOnePoint)
{
	// NPC-214: a scene that names the same point twice cannot seat both
	// participants; the start rolls back and nobody lands on the point.
	std::vector<SKaiSceneDef> scenes;
	std::string error;
	ASSERT_TRUE(parseScenes("scene;fire\nnpc;10\nnpc;11\npoint;1\npoint;1\nsay;x\n",
		"scenes.txt", scenes, error)) << error;
	ASSERT_EQ(scenes.size(), (size_t)1);

	CKaiScenes manager;
	const uint32 sceneId = manager.addScene(scenes[0]);

	CKaiFreepoints spots;
	ASSERT_TRUE(spots.addSpot(100, 1));

	Events.clear();
	EXPECT_FALSE(manager.startScene(sceneId, 100, &spots, 1000, collect));
	EXPECT_FALSE(manager.isActive(sceneId));
	EXPECT_EQ(Events.size(), (size_t)0);
	// The fresh claim rolled back without grace; the point stays free.
	EXPECT_EQ(spots.ownerOf(100, 1, 1001), KAI_FREEPOINT_FREE);
}
