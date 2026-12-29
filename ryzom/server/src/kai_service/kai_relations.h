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

#ifndef KAI_RELATIONS_H
#define KAI_RELATIONS_H

#include "nel/misc/types_nl.h"
#include "nel/misc/variable.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kai_gossip.h"
#include "kai_scene.h"

/*
 * KAI relations between NPCs (NPC-102)
 * =====================================
 *
 * A relation table says which NPCs are friends, rivals, family or colleagues.
 * Three systems that already exist use it: scene pairing (NPC-68) prefers a
 * relation partner when both are free, gossip (NPC-87) passes a friend the
 * strongest impression first, and barks (NPC-88) can pick a relation pool.
 * A pair that is not listed is neutral and behaves exactly as before; an
 * empty table switches the module off.
 *
 * Table file (whole file rejected on any error, `file:line:`):
 *
 *   name_a ; name_b ; friend|rival|family|colleague
 *
 * Names are alias names ([A-Za-z0-9_.:-], max 64 chars). A name ending in `*`
 * is a template row and matches every alias whose name starts with the prefix
 * (`grp_a*` matches `grp_a_merchant`), so one row covers a whole group of
 * templates. Relations are symmetric: the order of the two names does not
 * matter. A pair whose resolved key already exists is rejected, so a table
 * cannot hold contradictory rows for one pair.
 *
 * The module is pure state and pure helpers: no positions, no messages, no
 * timers. Alias names come from the integrator through AliasNameLookup, and
 * the helpers only call the public API of the scene and gossip modules - with
 * an empty table every helper returns the answer the caller would have gotten
 * without relations.
 */

namespace KAI_RELATIONS
{

	const size_t KAI_RELATIONS_MAX_ROWS = 4096;   // table size guard
	const size_t KAI_RELATIONS_MAX_NAME = 64;     // name or template prefix

	enum ERelation
	{
		Neutral = 0, // pair not listed
		Friend,
		Family,
		Colleague,
		Rival,
	};

	/// alias -> alias name, NULL when the alias has no name.
	typedef const char *(*AliasNameLookup)(uint32 alias);

	/// One parsed row. PrefixA/PrefixB are true for a `*` template name.
	struct SKaiRelationRow
	{
		std::string NameA;
		std::string NameB;
		ERelation Relation;
		bool PrefixA;
		bool PrefixB;

		SKaiRelationRow() : Relation(Neutral), PrefixA(false), PrefixB(false) {}
	};

	/// Parse a relation table file. Whole-file reject with `file:line:`
	/// errors. Returns the rows in file order.
	bool parseRelations(const std::string &text, const std::string &file, std::vector<SKaiRelationRow> &rows, std::string &error);

	/// cfg key: name of the relation table file to load, empty = relations off.
	extern NLMISC::CVariable<std::string> KaiRelationsFile;

	/// True when a relation table is configured.
	bool enabled();

	/// The loaded relation table.
	class CKaiRelations
	{
	public:
		/// Parse and store a table. On a parse error the table stays as it was
		/// and the call returns false.
		bool load(const std::string &text, const std::string &file, std::string &error);

		void addRow(const SKaiRelationRow &row);
		void clear();

		bool empty() const { return _Exact.empty() && _Templates.empty(); }
		size_t rowCount() const { return _Exact.size() + _Templates.size(); }

		/// Relation of a name pair, symmetric; Neutral when not listed.
		ERelation relation(const std::string &nameA, const std::string &nameB) const;

		/// Relation of an alias pair through the name lookup; Neutral when a
		/// name is unknown or the two aliases are the same.
		ERelation relationAlias(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const;

		bool isFriend(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const;
		bool isRival(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const;

		/// Preferred partner of `alias` among the candidates: the strongest
		/// relation of Friend, Family or Colleague. Returns 0 when no candidate
		/// has one (rivals and neutral pairs are not preferred), so the caller
		/// keeps its own order.
		uint32 preferredPartner(uint32 alias, const std::vector<uint32> &candidates, AliasNameLookup lookup) const;

		/// Relation name for a bark pool key ("friend", "rival", ...), NULL
		/// when the pair is neutral. The caller uses the pool only if it has one.
		const char *barkPoolKey(uint32 aliasA, uint32 aliasB, AliasNameLookup lookup) const;

		/// Rumors to pass to `partner` (NPC-87 collectRumors copy). A friend
		/// gets the strongest impression first; every other partner keeps the
		/// gossip module's own order.
		std::vector<KAI_GOSSIP::SGossipEntry> rumorsForPartner(const KAI_GOSSIP::CKaiGossip &gossip, uint32 alias, uint32 partner, uint64 nowTick, AliasNameLookup lookup) const;

		/// Scene pairing (NPC-68): start the scene that contains `alias` whose
		/// other participants have the best relation; ties keep scene id order.
		/// With an empty table every scene scores the same, so the first scene
		/// that can start is started - today's behaviour. Returns the started
		/// scene id, 0 when none can start.
		uint32 startSceneForAlias(KAI_SCENE::CKaiScenes &scenes, uint32 alias, uint32 cellId, KAI_FREEPOINT::CKaiFreepoints *spots, uint64 nowTick, KAI_SCENE::SceneCallback callback, AliasNameLookup lookup) const;

	private:
		// preference rank: Friend 4, Family 3, Colleague 2, Neutral 1, Rival 0
		static int rank(ERelation relation);
		// one name field against one row field
		static bool matches(const std::string &field, bool prefix, const std::string &name);

		std::map<std::pair<std::string, std::string>, ERelation> _Exact; // sorted name pair
		std::vector<SKaiRelationRow> _Templates;                         // prefix rows, file order
	};

} // namespace KAI_RELATIONS

#endif // KAI_RELATIONS_H
