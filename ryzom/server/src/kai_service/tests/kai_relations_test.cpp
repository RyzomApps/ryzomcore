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

// NPC-102: relation table, template rows, scene pairing that prefers a
// partner, gossip that tells a friend the strongest impression first.

#include "stdpch.h"
#include "kai_relations.h"

#include <gtest/gtest.h>

using namespace KAI_RELATIONS;
using namespace KAI_SCENE;
using namespace KAI_GOSSIP;
using namespace KAI_FREEPOINT;

namespace
{
	std::vector<SKaiSceneBeat> Events;

	void collect(const SKaiSceneBeat &event)
	{
		Events.push_back(event);
	}

	// Alias names for the lookup callback below.
	std::map<uint32, std::string> Names;

	const char *lookupName(uint32 alias)
	{
		std::map<uint32, std::string>::const_iterator it = Names.find(alias);
		return it == Names.end() ? NULL : it->second.c_str();
	}

	void initNames()
	{
		Names.clear();
		Names[10] = "npc_merchant_tessa";
		Names[11] = "npc_guard_ald";
		Names[12] = "npc_merchant_joro";
		Names[20] = "grp_bandit_one";
		Names[21] = "grp_bandit_two";
		Names[30] = "npc_unknown";
	}

	const char *Relations =
		"# comment\n"
		"npc_merchant_tessa ; npc_guard_ald ; rival\n"
		"npc_merchant_tessa ; npc_merchant_joro ; friend\n"
		"npc_guard_ald ; grp_bandit* ; rival\n"
		"grp_bandit* ; grp_bandit* ; family\n";

	const char *Scenes =
		"scene;market;1200\n"
		"point;1\n"
		"point;2\n"
		"npc;10\n"
		"npc;11\n"
		"say;hello\n"
		"scene;caravan\n"
		"point;3\n"
		"point;4\n"
		"npc;10\n"
		"npc;12\n"
		"say;the load is ready\n";
}

TEST(KaiRelations, ParseAcceptReject)
{
	std::vector<SKaiRelationRow> rows;
	std::string error;
	ASSERT_TRUE(parseRelations(Relations, "kai_relations.txt", rows, error)) << error;
	ASSERT_EQ(rows.size(), (size_t)4);
	EXPECT_EQ(rows[0].NameA, "npc_merchant_tessa");
	EXPECT_EQ(rows[0].Relation, Rival);
	EXPECT_FALSE(rows[0].PrefixA);
	EXPECT_EQ(rows[2].Relation, Rival);
	EXPECT_TRUE(rows[2].PrefixB);
	EXPECT_TRUE(rows[3].PrefixA);
	EXPECT_TRUE(rows[3].PrefixB);

	// Unknown relation keyword.
	EXPECT_FALSE(parseRelations("a ; b ; frenemy\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("kai_relations.txt:1:"), std::string::npos);
	EXPECT_EQ(rows.size(), (size_t)0);

	// Missing field.
	EXPECT_FALSE(parseRelations("a ; b\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("expected name_a"), std::string::npos);

	// Bad name characters ('*' inside the name is not a template).
	EXPECT_FALSE(parseRelations("a*b ; c ; friend\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("bad alias name in first field"), std::string::npos);

	// Bare '*' is not a prefix.
	EXPECT_FALSE(parseRelations("* ; c ; friend\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("bad alias name in first field"), std::string::npos);

	// Duplicate pair: a second row for one exact pair is rejected.
	EXPECT_FALSE(parseRelations("a ; b ; friend\nb ; a ; rival\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("duplicate pair"), std::string::npos);

	// Name longer than the limit.
	std::string longName(KAI_RELATIONS_MAX_NAME + 1, 'x');
	EXPECT_FALSE(parseRelations(longName + " ; b ; friend\n", "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("bad alias name in first field"), std::string::npos);

	// Row cap.
	std::string many;
	for (uint32 i = 0; i < KAI_RELATIONS_MAX_ROWS; ++i)
		many += "npc_" + std::to_string(i) + " ; mate_" + std::to_string(i) + " ; friend\n";
	many += "npc_x ; mate_x ; friend\n";
	EXPECT_FALSE(parseRelations(many, "kai_relations.txt", rows, error));
	EXPECT_NE(error.find("more than "), std::string::npos);
}

TEST(KaiRelations, LookupExactTemplateAndNeutral)
{
	initNames();
	CKaiRelations relations;
	std::string error;
	ASSERT_TRUE(relations.load(Relations, "kai_relations.txt", error)) << error;
	EXPECT_FALSE(relations.empty());
	EXPECT_EQ(relations.rowCount(), (size_t)4);

	// Exact rows are symmetric.
	EXPECT_EQ(relations.relationAlias(10, 11, lookupName), Rival);
	EXPECT_EQ(relations.relationAlias(11, 10, lookupName), Rival);
	EXPECT_EQ(relations.relationAlias(10, 12, lookupName), Friend);
	EXPECT_TRUE(relations.isFriend(10, 12, lookupName));
	EXPECT_TRUE(relations.isRival(10, 11, lookupName));

	// Template rows match by prefix, in both directions.
	EXPECT_EQ(relations.relationAlias(11, 20, lookupName), Rival);
	EXPECT_EQ(relations.relationAlias(20, 11, lookupName), Rival);
	EXPECT_EQ(relations.relationAlias(20, 21, lookupName), Family);

	// An unlisted pair and an unknown name are neutral.
	EXPECT_EQ(relations.relationAlias(10, 20, lookupName), Neutral);
	EXPECT_EQ(relations.relationAlias(10, 30, lookupName), Neutral);
	EXPECT_EQ(relations.relationAlias(10, 10, lookupName), Neutral);
	EXPECT_EQ(relations.relationAlias(10, 11, NULL), Neutral);

	// Bark pool key follows the relation.
	EXPECT_EQ(std::string(relations.barkPoolKey(10, 11, lookupName)), "rival");
	EXPECT_EQ(std::string(relations.barkPoolKey(10, 12, lookupName)), "friend");
	EXPECT_EQ(relations.barkPoolKey(10, 20, lookupName), (const char *)NULL);
}

TEST(KaiRelations, PreferredPartnerPrefersFriendOnly)
{
	initNames();
	CKaiRelations relations;
	std::string error;
	ASSERT_TRUE(relations.load(Relations, "kai_relations.txt", error)) << error;

	std::vector<uint32> candidates;
	candidates.push_back(11); // rival
	candidates.push_back(20); // family of the bandit template, not of the merchant
	candidates.push_back(12); // friend
	EXPECT_EQ(relations.preferredPartner(10, candidates, lookupName), (uint32)12);

	// No friend, family or colleague: no preference, the caller keeps its order.
	std::vector<uint32> rivals;
	rivals.push_back(11);
	rivals.push_back(20);
	EXPECT_EQ(relations.preferredPartner(10, rivals, lookupName), (uint32)0);

	// A template family row is a preference for its own members.
	std::vector<uint32> bandits;
	bandits.push_back(21);
	bandits.push_back(11);
	EXPECT_EQ(relations.preferredPartner(20, bandits, lookupName), (uint32)21);
}

TEST(KaiRelations, ScenePairingPrefersFriend)
{
	initNames();
	CKaiRelations relations;
	std::string error;
	ASSERT_TRUE(relations.load(Relations, "kai_relations.txt", error)) << error;

	std::vector<SKaiSceneDef> defs;
	ASSERT_TRUE(parseScenes(Scenes, "scenes.txt", defs, error)) << error;
	CKaiScenes scenes;
	EXPECT_EQ(scenes.addScene(defs[0]), (uint32)1); // 10 ; 11 (rival)
	EXPECT_EQ(scenes.addScene(defs[1]), (uint32)2); // 10 ; 12 (friend)

	CKaiFreepoints spots;
	for (uint16 point = 1; point <= 4; ++point)
		ASSERT_TRUE(spots.addSpot(100, point));

	// The friend scene starts even though the rival scene has the lower id.
	Events.clear();
	EXPECT_EQ(relations.startSceneForAlias(scenes, 10, 100, &spots, 1000, collect, lookupName), (uint32)2);
	ASSERT_EQ(Events.size(), (size_t)2);
	EXPECT_EQ(Events[0].Speaker, (uint32)10);
	EXPECT_EQ(Events[1].Speaker, (uint32)12);

	// The friend pair is active: the next request falls back to the rival scene.
	EXPECT_EQ(relations.startSceneForAlias(scenes, 10, 100, &spots, 1100, collect, lookupName), (uint32)1);
	EXPECT_TRUE(scenes.isActive(1));
	EXPECT_TRUE(scenes.isActive(2));

	// Nothing else can start while both scenes are active.
	EXPECT_EQ(relations.startSceneForAlias(scenes, 12, 100, &spots, 1200, collect, lookupName), (uint32)0);
}

TEST(KaiRelations, GossipFriendGetsStrongestEntryFirst)
{
	initNames();
	CKaiRelations relations;
	std::string error;
	ASSERT_TRUE(relations.load(Relations, "kai_relations.txt", error)) << error;

	CKaiGossip gossip;
	gossip.addScore(20, -80, 1000); // strong grudge, higher id
	gossip.addScore(5, +30, 1000);  // mild favour, lower id

	// The module order is by player id.
	const std::vector<SGossipEntry> neutral = relations.rumorsForPartner(gossip, 10, 11, 1000, lookupName);
	ASSERT_EQ(neutral.size(), (size_t)2);
	EXPECT_EQ(neutral[0].PlayerId, (uint32)5);

	// A friend hears the strongest impression first.
	const std::vector<SGossipEntry> friendOrder = relations.rumorsForPartner(gossip, 10, 12, 1000, lookupName);
	ASSERT_EQ(friendOrder.size(), (size_t)2);
	EXPECT_EQ(friendOrder[0].PlayerId, (uint32)20);
	EXPECT_EQ(friendOrder[1].PlayerId, (uint32)5);

	// The NPC's own memory is not reordered or consumed.
	EXPECT_EQ(gossip.entryCount(), (uint32)2);
}

TEST(KaiRelations, EmptyTableChangesNothing)
{
	initNames();
	CKaiRelations relations;
	EXPECT_TRUE(relations.empty());

	CKaiGossip gossip;
	gossip.addScore(20, -80, 1000);
	gossip.addScore(5, +30, 1000);
	const std::vector<SGossipEntry> rumors = relations.rumorsForPartner(gossip, 10, 12, 1000, lookupName);
	ASSERT_EQ(rumors.size(), (size_t)2);
	EXPECT_EQ(rumors[0].PlayerId, (uint32)5); // the gossip module's own order

	std::vector<uint32> candidates;
	candidates.push_back(11);
	candidates.push_back(12);
	EXPECT_EQ(relations.preferredPartner(10, candidates, lookupName), (uint32)0);
	EXPECT_EQ(relations.barkPoolKey(10, 12, lookupName), (const char *)NULL);

	std::vector<SKaiSceneDef> defs;
	std::string error;
	ASSERT_TRUE(parseScenes(Scenes, "scenes.txt", defs, error)) << error;
	CKaiScenes scenes;
	scenes.addScene(defs[0]);
	scenes.addScene(defs[1]);
	CKaiFreepoints spots;
	for (uint16 point = 1; point <= 4; ++point)
		ASSERT_TRUE(spots.addSpot(100, point));

	// Without relations the first scene that can start is started.
	Events.clear();
	EXPECT_EQ(relations.startSceneForAlias(scenes, 10, 100, &spots, 1000, collect, lookupName), (uint32)1);
	EXPECT_EQ(scenes.sceneDef(1).Participants[1], (uint32)11);
}
