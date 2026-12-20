// NeL - MMORPG Framework <http://dev.ryzom.com/projects/nel/>
// Copyright (C) 2010  Winch Gate Property Limited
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

/**
 * \file main.cpp
 * \brief saddle_merge: measurement and merge of the Mektoub saddle rig onto the Bodoc mesh (BO-03).
 * \author Claude Fable 5
 *
 * Usage:
 *   saddle_merge measure <bul.skel> <bul.shape> <mek.skel> <mek.shape>
 *   saddle_merge binddiag <bul.skel> <mek.skel>
 *   saddle_merge merge <bul.skel> <bul.shape> <mek.skel> <mek.shape> <out.skel> <out.shape>
 *
 * Prints (text only, no vision): bone lists with depth, shared-bone overlap, anchor candidate,
 * rest-pose transform T between the two skeletons at the anchor, per-bone vertex counts of both
 * meshes, mesh bboxes and the saddle-subset bbox (vertices weighted to bones absent from bul).
 * merge builds the merged pair (see the merge-mode section comment).
 */

#include <nel/misc/types_nl.h>
#include <nel/misc/common.h>
#include <nel/misc/file.h>
#include <nel/misc/app_context.h>

#include <nel/3d/shape.h>
#include <nel/3d/skeleton_shape.h>
#include <nel/3d/bone.h>
#include <nel/3d/mesh_mrm_skinned.h>
#include <nel/3d/mesh.h>
#include <nel/3d/vertex_buffer.h>
#include <nel/3d/index_buffer.h>
#include <nel/3d/texture_file.h>
#include <nel/3d/register_3d.h>
#include <nel/3d/scene.h>

#include "../nel_gltf/shape_export_bytes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace NLMISC;
using namespace NL3D;

// ***************************************************************************
// Shape loading (SHAP header + CShapeStream, same path the game uses).
// ***************************************************************************

static IShape *loadShapeFile(const std::string &path, std::string *err)
{
	CIFile file;
	if (!file.open(path))
	{
		if (err) *err = toString("cannot open '%s'", path.c_str());
		return nullptr;
	}
	try
	{
		CShapeStream shapeStream;
		shapeStream.serial(file);
		file.close();
		return shapeStream.getShapePointer();
	}
	catch (const NLMISC::Exception &e)
	{
		file.close();
		if (err) *err = toString("'%s': %s", path.c_str(), e.what());
		return nullptr;
	}
}

// ***************************************************************************
// Skeleton helpers.
// ***************************************************************************

/// Depth of a bone (number of fathers up to the root). Cyclic FatherId chains stop at the guard.
static sint32 boneDepth(const std::vector<CBoneBase> &bones, sint32 id)
{
	sint32 d = 0;
	sint32 f = (id >= 0 && (uint)id < bones.size()) ? bones[id].FatherId : -1;
	std::set<sint32> guard;
	while (f >= 0 && (uint)f < bones.size() && guard.insert(f).second)
	{
		++d;
		f = bones[f].FatherId;
	}
	return d;
}

/// Rest-pose (default tracks, no animation) world matrices, via NeL's own CBone::compute.
/// Bones are computed father-first (depth order), root matrix = identity.
static void computeRestWorldMatrices(std::vector<CBoneBase> &bones, std::vector<CMatrix> &world)
{
	world.clear();
	world.resize(bones.size());
	// deque: stable element addresses while appending (CBone stores CRefPtr<CBoneBase> on the base).
	std::deque<CBone> boneObjs;
	std::deque<sint32> order;
	for (uint i = 0; i < bones.size(); ++i)
	{
		boneObjs.emplace_back(&bones[i]);
		order.push_back((sint32)i);
	}
	// sort by depth ascending (stable enough; equal depths keep file order = depth-first order)
	std::stable_sort(order.begin(), order.end(), [&bones](sint32 a, sint32 b)
	{
		return boneDepth(bones, a) < boneDepth(bones, b);
	});
	for (uint k = 0; k < order.size(); ++k)
	{
		sint32 i = order[k];
		CBone *father = nullptr;
		sint32 f = bones[i].FatherId;
		if (f >= 0 && (uint)f < bones.size())
		{
			// find the CBone object of the father (deque index == file index, same order as push)
			father = &boneObjs[f];
		}
		boneObjs[i].compute(father, CMatrix::Identity, nullptr);
		world[i] = boneObjs[i].getWorldMatrix();
	}
}

// ***************************************************************************
// Mesh measurement.
// ***************************************************************************

struct MeshInfo
{
	uint NumVertices;
	uint NumLods;
	uint NumTrianglesFinest;
	std::vector<std::string> BoneNames;
	std::vector<uint> VertsPerBone; ///< vertices with weight > 0, indexed into BoneNames
	CAABBox BBox;
};

static void readMeshInfo(CMeshMRMSkinned *mesh, MeshInfo &info)
{
	info.BoneNames = mesh->getMeshGeom().getBonesName();
	info.NumLods = mesh->getNbLod();
	info.NumVertices = 0;
	info.NumTrianglesFinest = 0;
	info.VertsPerBone.clear();

	CVertexBuffer vb;
	mesh->getVertexBuffer(vb);
	info.NumVertices = vb.getNumVertices();

	std::vector<CMesh::CSkinWeight> skinWeights;
	mesh->getMeshGeom().getSkinWeights(skinWeights);
	info.VertsPerBone.assign(info.BoneNames.size(), 0);
	for (uint v = 0; v < skinWeights.size(); ++v)
	{
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (skinWeights[v].Weights[j] > 0.f && skinWeights[v].MatrixId[j] < info.BoneNames.size())
				++info.VertsPerBone[skinWeights[v].MatrixId[j]];
		}
	}

	mesh->getAABBox(info.BBox);

	if (info.NumLods > 0)
	{
		uint lod = info.NumLods - 1; // finest
		uint tris = 0;
		for (uint p = 0; p < mesh->getNbRdrPass(lod); ++p)
		{
			CIndexBuffer block;
			mesh->getRdrPassPrimitiveBlock(lod, p, block);
			tris += block.getNumIndexes() / 3;
		}
		info.NumTrianglesFinest = tris;
	}
}

/// Bbox of the vertices whose primary bone is NOT in the bul skeleton (saddle-only geometry).
/// Returns false when no such vertex exists (bbox untouched).
static bool subsetBBox(CMeshMRMSkinned *mesh, const std::set<std::string> &bulBones, CAABBox &bbox)
{
	const std::vector<std::string> &boneNames = mesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> skinWeights;
	mesh->getMeshGeom().getSkinWeights(skinWeights);

	CVertexBuffer vb;
	mesh->getVertexBuffer(vb);
	uint numVertices = vb.getNumVertices();
	CVertexBufferReadWrite vba;
	vb.lock(vba);

	CVector bmin(1e30f, 1e30f, 1e30f);
	CVector bmax(-1e30f, -1e30f, -1e30f);
	bool found = false;
	for (uint v = 0; v < numVertices && v < skinWeights.size(); ++v)
	{
		// primary bone = first matrix with the largest weight
		sint32 primary = -1;
		float best = 0.f;
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (skinWeights[v].Weights[j] > best && skinWeights[v].MatrixId[j] < boneNames.size())
			{
				best = skinWeights[v].Weights[j];
				primary = (sint32)skinWeights[v].MatrixId[j];
			}
		}
		if (primary < 0)
			continue;
		if (bulBones.count(boneNames[primary]) != 0)
			continue;
		const CVector *pos = vba.getVertexCoordPointer(v);
		if (pos == nullptr)
			continue;
		bmin.x = std::min(bmin.x, pos->x); bmin.y = std::min(bmin.y, pos->y); bmin.z = std::min(bmin.z, pos->z);
		bmax.x = std::max(bmax.x, pos->x); bmax.y = std::max(bmax.y, pos->y); bmax.z = std::max(bmax.z, pos->z);
		found = true;
	}
	if (found)
		bbox.setMinMax(bmin, bmax);
	return found;
}

// ***************************************************************************
// Material analysis (locates the saddle faces by material, blind/no vision).
// ***************************************************************************

/// Per material at the finest LOD: texture filename, triangle count, unique vertices used.
static void dumpMaterialUsage(CMeshMRMSkinned *mesh, const std::string &label)
{
	uint nbMat = mesh->getNbMaterial();
	uint finest = mesh->getNbLod() - 1;
	printf("\n--- %s: %u materials (finest lod %u) ---\n", label.c_str(), nbMat, finest);
	for (uint m = 0; m < nbMat; ++m)
	{
		std::string texName;
		ITexture *tex = mesh->getMaterial(m).getTexture(0);
		if (tex)
		{
			const CTextureFile *tf = dynamic_cast<const CTextureFile *>(tex);
			if (tf)
				texName = tf->getFileName();
		}
		CMaterialBase *am = mesh->getAnimatedMaterial(m);
		std::string matName = am ? am->Name : std::string();
		uint tris = 0;
		std::set<uint> usedVerts;
		for (uint p = 0; p < mesh->getNbRdrPass(finest); ++p)
		{
			if (mesh->getRdrPassMaterial(finest, p) != m)
				continue;
			CIndexBuffer block;
			mesh->getRdrPassPrimitiveBlock(finest, p, block);
			uint n = block.getNumIndexes();
			tris += n / 3;
			CIndexBufferRead ro;
			block.lock(ro);
			bool i16 = block.getFormat() == CIndexBuffer::Indices16;
			for (uint i = 0; i < n; ++i)
			{
				const void *ptr = ro.getPtr(i);
				uint idx = i16 ? *(const uint16 *)ptr : *(const uint32 *)ptr;
				usedVerts.insert(idx);
			}
			ro.unlock();
		}
		// bbox + weight histogram over the used vertices
		CVector bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
		std::map<std::string, std::pair<float, uint> > hist; // bone -> (total weight, hits)
		const std::vector<std::string> &boneNames = mesh->getMeshGeom().getBonesName();
		std::vector<CMesh::CSkinWeight> skin;
		mesh->getMeshGeom().getSkinWeights(skin);
		CVertexBuffer vb;
		mesh->getVertexBuffer(vb);
		CVertexBufferReadWrite vba;
		vb.lock(vba);
		for (std::set<uint>::const_iterator vit = usedVerts.begin(); vit != usedVerts.end(); ++vit)
		{
			uint v = *vit;
			const CVector *pos = vba.getVertexCoordPointer(v);
			if (pos)
			{
				bmin.x = std::min(bmin.x, pos->x); bmin.y = std::min(bmin.y, pos->y); bmin.z = std::min(bmin.z, pos->z);
				bmax.x = std::max(bmax.x, pos->x); bmax.y = std::max(bmax.y, pos->y); bmax.z = std::max(bmax.z, pos->z);
			}
			if (v < skin.size())
				for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
				{
					if (skin[v].Weights[j] <= 0.f || skin[v].MatrixId[j] >= boneNames.size())
						continue;
					hist[boneNames[skin[v].MatrixId[j]]].first += skin[v].Weights[j];
					++hist[boneNames[skin[v].MatrixId[j]]].second;
				}
		}
		vba.unlock();
		printf("  mat %u: name='%s' tex='%s' tris=%u uniqueVerts=%zu\n",
               m, matName.c_str(), texName.c_str(), tris, usedVerts.size());
		if (!usedVerts.empty())
			printf("         bbox min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
                   bmin.x, bmin.y, bmin.z, bmax.x, bmax.y, bmax.z);
		// top weight bones (sorted desc by total)
		std::vector<std::pair<float, std::string> > sorted;
		for (std::map<std::string, std::pair<float, uint> >::const_iterator it = hist.begin(); it != hist.end(); ++it)
			sorted.push_back(std::make_pair(it->second.first, it->first));
		std::sort(sorted.begin(), sorted.end(), [](const std::pair<float, std::string> &a, const std::pair<float, std::string> &b) { return a.first > b.first; });
		printf("         weights:");
		uint shown = 0;
		for (uint k = 0; k < sorted.size() && shown < 8; ++k, ++shown)
			printf(" %s=%.1f(%u)", sorted[k].second.c_str(), sorted[k].first, hist[sorted[k].second].second);
		printf("\n");
	}
}

// ***************************************************************************
// Saddle-region diagnostics (blind: spatial structure inside each material).
// ***************************************************************************

struct BoneGroup
{
	uint Count;
	CVector Bmin, Bmax;
	BoneGroup() : Count(0), Bmin(1e30f, 1e30f, 1e30f), Bmax(-1e30f, -1e30f, -1e30f) {}
	void addPoint(const CVector &p)
	{
		Bmin.x = std::min(Bmin.x, p.x); Bmin.y = std::min(Bmin.y, p.y); Bmin.z = std::min(Bmin.z, p.z);
		Bmax.x = std::max(Bmax.x, p.x); Bmax.y = std::max(Bmax.y, p.y); Bmax.z = std::max(Bmax.z, p.z);
	}
};

/// Per material at the finest LOD: group the used vertices by primary (largest-weight) bone,
/// print count + bbox per group. Shows the spatial layout inside one material (e.g. whether a
/// material mixes a rigid back cluster with a head cluster).
static void dumpMaterialBoneGroups(CMeshMRMSkinned *mesh, const std::string &label, uint topN = 12)
{
	const uint finest = mesh->getNbLod() - 1;
	const std::vector<std::string> &boneNames = mesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> skin;
	mesh->getMeshGeom().getSkinWeights(skin);
	CVertexBuffer vb;
	mesh->getVertexBuffer(vb);
	CVertexBufferReadWrite vba;
	vb.lock(vba);

	printf("\n--- %s: primary-bone groups per material (finest lod %u) ---\n", label.c_str(), finest);
	for (uint m = 0; m < mesh->getNbMaterial(); ++m)
	{
		std::set<uint> usedVerts;
		for (uint p = 0; p < mesh->getNbRdrPass(finest); ++p)
		{
			if (mesh->getRdrPassMaterial(finest, p) != m)
				continue;
			CIndexBuffer block;
			mesh->getRdrPassPrimitiveBlock(finest, p, block);
			uint n = block.getNumIndexes();
			CIndexBufferRead ro;
			block.lock(ro);
			bool i16 = block.getFormat() == CIndexBuffer::Indices16;
			for (uint i = 0; i < n; ++i)
			{
				const void *ptr = ro.getPtr(i);
				uint idx = i16 ? *(const uint16 *)ptr : *(const uint32 *)ptr;
				usedVerts.insert(idx);
			}
			ro.unlock();
		}
		std::map<std::string, BoneGroup> groups;
		uint unweighted = 0;
		for (std::set<uint>::const_iterator vit = usedVerts.begin(); vit != usedVerts.end(); ++vit)
		{
			uint v = *vit;
			sint32 primary = -1;
			float best = 0.f;
			if (v < skin.size())
				for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
				{
					if (skin[v].Weights[j] > best && skin[v].MatrixId[j] < boneNames.size())
					{
						best = skin[v].Weights[j];
						primary = (sint32)skin[v].MatrixId[j];
					}
				}
			if (primary < 0)
			{
				++unweighted;
				continue;
			}
			BoneGroup &g = groups[boneNames[primary]];
			++g.Count;
			const CVector *pos = vba.getVertexCoordPointer(v);
			if (pos)
				g.addPoint(*pos);
		}
		printf("  mat %u: %zu groups, %u unweighted verts\n", m, groups.size(), unweighted);
		std::vector<std::pair<std::string, BoneGroup> > sorted(groups.begin(), groups.end());
		std::sort(sorted.begin(), sorted.end(),
				  [](const std::pair<std::string, BoneGroup> &a, const std::pair<std::string, BoneGroup> &b)
				  { return a.second.Count > b.second.Count; });
		for (uint k = 0; k < sorted.size() && k < topN; ++k)
		{
			const BoneGroup &g = sorted[k].second;
			printf("    %-24s n=%-5u bbox %.3f %.3f %.3f .. %.3f %.3f %.3f\n",
				   sorted[k].first.c_str(), g.Count,
				   g.Bmin.x, g.Bmin.y, g.Bmin.z, g.Bmax.x, g.Bmax.y, g.Bmax.z);
		}
	}
	vba.unlock();
}

/// Collect, for one material at one LOD, the list of triangles (vertex-index triples).
static void collectMaterialTris(CMeshMRMSkinned *mesh, uint lod, uint mat, std::vector<std::array<uint, 3> > &outTris)
{
	for (uint p = 0; p < mesh->getNbRdrPass(lod); ++p)
	{
		if (mesh->getRdrPassMaterial(lod, p) != mat)
			continue;
		CIndexBuffer block;
		mesh->getRdrPassPrimitiveBlock(lod, p, block);
		uint n = block.getNumIndexes();
		CIndexBufferRead ro;
		block.lock(ro);
		bool i16 = block.getFormat() == CIndexBuffer::Indices16;
		for (uint i = 0; i + 2 < n; i += 3)
		{
			std::array<uint, 3> tri;
			for (uint k = 0; k < 3; ++k)
			{
				const void *ptr = ro.getPtr(i + k);
				tri[k] = i16 ? *(const uint16 *)ptr : *(const uint32 *)ptr;
			}
			outTris.push_back(tri);
		}
		ro.unlock();
	}
}

/// Tiny union-find for connected components.
struct DSU
{
	std::vector<uint> P;
	DSU(uint n) : P(n) { for (uint i = 0; i < n; ++i) P[i] = i; }
	uint find(uint x) { while (P[x] != x) { P[x] = P[P[x]]; x = P[x]; } return x; }
	void unite(uint a, uint b) { a = find(a); b = find(b); if (a != b) P[a] = b; }
};

/// Per material at the finest LOD: split the triangles into connected components (sharing a vertex)
/// and describe each: bbox, top primary bones, and whether it touches saddle-chain (selle/stick_1)
/// weights, head/ponytail weights, or sits entirely at the origin. This separates a single saddle
/// from a bridle/strap set and from degenerate origin geometry.
static void dumpMaterialComponents(CMeshMRMSkinned *mesh, const std::string &label, uint topN = 10)
{
	const uint finest = mesh->getNbLod() - 1;
	const std::vector<std::string> &boneNames = mesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> skin;
	mesh->getMeshGeom().getSkinWeights(skin);
	CVertexBuffer vb;
	mesh->getVertexBuffer(vb);
	CVertexBufferReadWrite vba;
	vb.lock(vba);

	std::set<uint> saddleChain, headBones;
	for (uint i = 0; i < boneNames.size(); ++i)
	{
		if (boneNames[i] == "selle" || boneNames[i] == "stick_1")
			saddleChain.insert(i);
		if (boneNames[i].find("Head") != std::string::npos || boneNames[i].find("Ponytail") != std::string::npos)
			headBones.insert(i);
	}

	printf("\n--- %s: connected components per material (finest lod %u) ---\n", label.c_str(), finest);
	for (uint m = 0; m < mesh->getNbMaterial(); ++m)
	{
		std::vector<std::array<uint, 3> > tris;
		collectMaterialTris(mesh, finest, m, tris);
		if (tris.empty())
		{
			printf("  mat %u: no tris\n", m);
			continue;
		}
		DSU dsu((uint)tris.size());
		std::map<uint, std::vector<uint> > vertToTris;
		for (uint t = 0; t < tris.size(); ++t)
			for (uint k = 0; k < 3; ++k)
				vertToTris[tris[t][k]].push_back(t);
		for (std::map<uint, std::vector<uint> >::const_iterator it = vertToTris.begin(); it != vertToTris.end(); ++it)
			for (uint a = 0; a + 1 < it->second.size(); ++a)
				dsu.unite(it->second[a], it->second[a + 1]);
		std::map<uint, std::vector<uint> > compTris;
		for (uint t = 0; t < tris.size(); ++t)
			compTris[dsu.find(t)].push_back(t);
		std::vector<std::pair<uint, std::vector<uint> > > comps(compTris.begin(), compTris.end());
		std::sort(comps.begin(), comps.end(),
				  [](const std::pair<uint, std::vector<uint> > &a, const std::pair<uint, std::vector<uint> > &b)
				  { return a.second.size() > b.second.size(); });
		printf("  mat %u: %zu tris, %zu components\n", m, tris.size(), comps.size());
		for (uint c = 0; c < comps.size() && c < topN; ++c)
		{
			const std::vector<uint> &ct = comps[c].second;
			std::set<uint> verts;
			CVector bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
			std::map<std::string, uint> primHist;
			uint saddleVerts = 0, headVerts = 0, originVerts = 0;
			for (uint ti = 0; ti < ct.size(); ++ti)
				for (uint k = 0; k < 3; ++k)
				{
					uint v = tris[ct[ti]][k];
					if (verts.insert(v).second)
					{
						const CVector *pos = vba.getVertexCoordPointer(v);
						if (pos)
						{
							bmin.x = std::min(bmin.x, pos->x); bmin.y = std::min(bmin.y, pos->y); bmin.z = std::min(bmin.z, pos->z);
							bmax.x = std::max(bmax.x, pos->x); bmax.y = std::max(bmax.y, pos->y); bmax.z = std::max(bmax.z, pos->z);
							if (pos->x == 0.f && pos->y == 0.f && pos->z == 0.f)
								++originVerts;
						}
						sint32 primary = -1;
						float best = 0.f;
						bool hasSaddle = false, hasHead = false;
						if (v < skin.size())
							for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
							{
								if (skin[v].Weights[j] <= 0.f || skin[v].MatrixId[j] >= boneNames.size())
									continue;
								uint id = skin[v].MatrixId[j];
								if (saddleChain.count(id) != 0)
									hasSaddle = true;
								if (headBones.count(id) != 0)
									hasHead = true;
								if (skin[v].Weights[j] > best)
								{
									best = skin[v].Weights[j];
									primary = (sint32)id;
								}
							}
						if (hasSaddle)
							++saddleVerts;
						if (hasHead)
							++headVerts;
						if (primary >= 0)
							primHist[boneNames[primary]]++;
					}
				}
			std::vector<std::pair<uint, std::string> > ph;
			for (std::map<std::string, uint>::const_iterator it = primHist.begin(); it != primHist.end(); ++it)
				ph.push_back(std::make_pair(it->second, it->first));
			std::sort(ph.begin(), ph.end(),
					  [](const std::pair<uint, std::string> &a, const std::pair<uint, std::string> &b) { return a.first > b.first; });
			printf("    comp%u: tris=%zu verts=%zu bbox %.2f %.2f %.2f..%.2f %.2f %.2f saddleW=%u headW=%u origin=%u prim:",
				   c, ct.size(), verts.size(),
				   bmin.x, bmin.y, bmin.z, bmax.x, bmax.y, bmax.z, saddleVerts, headVerts, originVerts);
			for (uint k = 0; k < ph.size() && k < 4; ++k)
				printf(" %s(%u)", ph[k].second.c_str(), ph[k].first);
			printf("\n");
		}
	}
	vba.unlock();
}

/// Vertices carrying the same bone twice in their skin slots (malformed but harmless duplicates);
/// matters because name->id remapping must stay consistent.
static void checkDuplicateMatrixIds(CMeshMRMSkinned *mesh, const std::string &label)
{
	std::vector<CMesh::CSkinWeight> skin;
	mesh->getMeshGeom().getSkinWeights(skin);
	uint dupVerts = 0, examples = 0;
	for (uint v = 0; v < skin.size(); ++v)
	{
		std::set<uint> seen;
		bool dup = false;
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (skin[v].Weights[j] <= 0.f)
				continue;
			if (!seen.insert(skin[v].MatrixId[j]).second)
				dup = true;
		}
		if (dup)
		{
			++dupVerts;
			if (examples < 3)
			{
				printf("%s: vert %u has a repeated bone slot:", label.c_str(), v);
				for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
					printf(" [id%u w%.3f]", skin[v].MatrixId[j], skin[v].Weights[j]);
				printf("\n");
				++examples;
			}
		}
	}
	printf("%s: %u verts with a repeated bone slot\n", label.c_str(), dupVerts);
}

/// Bind-pose check: the merge algebra assumes bind pose == rest pose, i.e.
/// W_rest(bone) * InvBindPos(bone) == I for every bone. Prints every bone whose
/// deviation (position norm + rotation angle in radians + scale error) exceeds a
/// threshold, so saddle-relevant bones can be told apart from posed finger bones.
static void checkBindPose(const std::vector<CBoneBase> &bones, const std::vector<CMatrix> &world, const std::string &label, float threshold = 0.02f)
{
	float worst = 0.f;
	std::string worstName;
	std::vector<std::pair<float, std::string> > bad;
	for (uint i = 0; i < bones.size(); ++i)
	{
		CMatrix prod;
		prod.setMulMatrixNoProj(world[i], bones[i].InvBindPos);
		CVector pos = prod.getPos();
		CVector a, b, c;
		prod.getRot(a, b, c);
		CQuat q = prod.getRot();
		// deviation of q from +-identity: dot(q, (0,0,0,1)) == q.w
		float rotAngle = 2.f * std::acos(std::min(1.f, std::fabs(q.w)));
		float dev = pos.norm() + rotAngle
				   + std::fabs(a.norm() - 1.f) + std::fabs(b.norm() - 1.f) + std::fabs(c.norm() - 1.f);
		if (dev > worst)
		{
			worst = dev;
			worstName = bones[i].Name;
		}
		if (dev > threshold)
			bad.push_back(std::make_pair(dev, bones[i].Name));
	}
	printf("%s bind-pose check: worst deviation %.6f (%s) - %s; %zu bones > %.3f\n", label.c_str(), worst, worstName.c_str(),
		   worst < 0.01f ? "bind pose == rest pose (merge algebra OK)" : "WARNING: bind pose != rest pose",
		   bad.size(), threshold);
	std::sort(bad.begin(), bad.end(), [](const std::pair<float, std::string> &x, const std::pair<float, std::string> &y) { return x.first > y.first; });
	for (uint i = 0; i < bad.size() && i < 40; ++i)
		printf("    dev %.4f  %s\n", bad[i].first, bad[i].second.c_str());
}

/// Duplicate bone names would make name->id remapping ambiguous; report them with indices.
static void checkDuplicateNames(const std::vector<std::string> &names, const std::string &label)
{
	std::map<std::string, std::vector<uint> > byName;
	for (uint i = 0; i < names.size(); ++i)
		byName[names[i]].push_back(i);
	uint dups = 0;
	for (std::map<std::string, std::vector<uint> >::const_iterator it = byName.begin(); it != byName.end(); ++it)
	{
		if (it->second.size() < 2)
			continue;
		printf("%s: duplicate bone name '%s' at ids", label.c_str(), it->first.c_str());
		for (uint k = 0; k < it->second.size(); ++k)
			printf(" %u", it->second[k]);
		printf("\n");
		++dups;
	}
	if (dups == 0)
		printf("%s: %zu names, no duplicates\n", label.c_str(), names.size());
}

// ***************************************************************************
// Bind diagnostics (BO-03).
// The merge algebra needs the BIND-pose transform T_bind = W_bind_bul(anchor) *
// inv(W_bind_mek(anchor)), skeleton-local, with W_bind(bone) = inv(SkinScale *
// InvBindPos) (at bind, BoneSkinMatrix = W_local * SkinScale * InvBindPos = I).
// The rest-track world matrices are NOT the bind pose (checkBindPose shows a
// constant rest-vs-bind offset per skeleton), so a T from rest tracks corrupts
// both the saddle placement and the bind identity. This mode dumps, per bone:
// default track, InvBindPos, W_bind, W_rest, W_rest*InvBindPos; then compares
// the two rigs' bind poses bone by bone. Shared ride anims play cleanly on the
// merged skeleton only if the shared bones' bind-local matrices agree.
// ***************************************************************************

static void dumpMatrix(const char *tag, const CMatrix &m)
{
	CVector pos = m.getPos();
	CVector a, b, c;
	m.getRot(a, b, c);
	CQuat q = m.getRot().normed();
	float angle = 2.f * std::acos(std::min(1.f, std::fabs(q.w)));
	printf("%-14s pos(%9.4f %9.4f %9.4f) scale(%6.4f %6.4f %6.4f) rotQ(%7.4f %7.4f %7.4f %7.4f) angle=%.4f\n",
		   tag, pos.x, pos.y, pos.z, a.norm(), b.norm(), c.norm(), q.x, q.y, q.z, q.w, angle);
}

/// Rotation angle (radians) between two quaternions, sign-insensitive.
static float quatAngle(const CQuat &a, const CQuat &b)
{
	float d = std::fabs(CQuat::dotProduct(a.normed(), b.normed()));
	return 2.f * std::acos(std::min(1.f, d));
}

/// Bind-pose skeleton-local world matrix: inv(SkinScale * InvBindPos).
static CMatrix boneBindMatrix(const CBoneBase &b)
{
	CMatrix s;
	s.setScale(b.SkinScale);
	CMatrix m;
	m.setMulMatrixNoProj(s, b.InvBindPos);
	m.invert();
	return m;
}

/// Sign of the determinant of a matrix's 3x3 rotation part (the getRot columns):
/// +1 proper rotation, -1 mirror image, ~0 degenerate. CMatrix has no det API.
static float rotDet(const CMatrix &m)
{
	CVector i, j, k;
	m.getRot(i, j, k);
	return i * (j ^ k);
}

static void dumpSkeletonBind(const std::vector<CBoneBase> &bones, const std::vector<CMatrix> &world, const std::string &label)
{
	printf("\n=== %s: per-bone bind diagnostics (%zu bones) ===\n", label.c_str(), bones.size());
	for (uint i = 0; i < bones.size(); ++i)
	{
		const CBoneBase &b = bones[i];
		CVector dp = b.DefaultPos.getDefaultValue();
		CQuat dq = b.DefaultRotQuat.getDefaultValue();
		CVector ds = b.DefaultScale.getDefaultValue();
		CVector dpv = b.DefaultPivot.getDefaultValue();
		printf("%3u %-24s fa=%3d unherit=%d skinScale(%.3f %.3f %.3f)\n",
			   i, b.Name.c_str(), b.FatherId, (int)b.UnheritScale,
			   b.SkinScale.x, b.SkinScale.y, b.SkinScale.z);
		printf("     default  pos(%9.4f %9.4f %9.4f) rotQ(%7.4f %7.4f %7.4f %7.4f) scale(%6.4f %6.4f %6.4f) pivot(%8.4f %8.4f %8.4f)\n",
			   dp.x, dp.y, dp.z, dq.x, dq.y, dq.z, dq.w, ds.x, ds.y, ds.z, dpv.x, dpv.y, dpv.z);
		dumpMatrix("invBind", b.InvBindPos);
		dumpMatrix("wBind", boneBindMatrix(b));
		dumpMatrix("wRest", world[i]);
		CMatrix prod;
		prod.setMulMatrixNoProj(world[i], b.InvBindPos);
		dumpMatrix("wRest*invBind", prod);
	}
}

static int doBindDiag(const std::string &bulSkelPath, const std::string &mekSkelPath)
{
	std::string err;
	IShape *bulSkelShape = loadShapeFile(bulSkelPath, &err);
	if (!bulSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *bulSkel = dynamic_cast<CSkeletonShape *>(bulSkelShape);
	if (!bulSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", bulSkelPath.c_str()); return 1; }

	IShape *mekSkelShape = loadShapeFile(mekSkelPath, &err);
	if (!mekSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *mekSkel = dynamic_cast<CSkeletonShape *>(mekSkelShape);
	if (!mekSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", mekSkelPath.c_str()); return 1; }

	std::vector<CBoneBase> bulBones, mekBones;
	bulSkel->retrieve(bulBones);
	mekSkel->retrieve(mekBones);

	std::vector<CMatrix> bulWorld, mekWorld;
	computeRestWorldMatrices(bulBones, bulWorld);
	computeRestWorldMatrices(mekBones, mekWorld);

	dumpSkeletonBind(bulBones, bulWorld, "bul");
	dumpSkeletonBind(mekBones, mekWorld, "mektoub");

	std::map<std::string, sint32> bulBoneId, mekBoneId;
	for (uint i = 0; i < bulBones.size(); ++i) bulBoneId[bulBones[i].Name] = (sint32)i;
	for (uint i = 0; i < mekBones.size(); ++i) mekBoneId[mekBones[i].Name] = (sint32)i;

	// shared bones, deepest first
	std::vector<std::pair<sint32, std::string> > shared;
	for (std::map<std::string, sint32>::const_iterator it = bulBoneId.begin(); it != bulBoneId.end(); ++it)
		if (mekBoneId.count(it->first) != 0)
			shared.push_back(std::make_pair(boneDepth(bulBones, it->second), it->first));
	std::stable_sort(shared.begin(), shared.end(),
					 [](const std::pair<sint32, std::string> &a, const std::pair<sint32, std::string> &b)
					 { return a.first > b.first; });

	printf("\n--- shared bones: bind-pose agreement, W_bind = inv(SkinScale*InvBindPos) (skeleton-local) ---\n");
	float worstDpos = 0.f, worstDrot = 0.f;
	std::string worstPosName, worstRotName;
	for (uint k = 0; k < shared.size(); ++k)
	{
		const std::string &name = shared[k].second;
		sint32 bi = bulBoneId[name], mi = mekBoneId[name];
		CMatrix wb = boneBindMatrix(bulBones[bi]);
		CMatrix wm = boneBindMatrix(mekBones[mi]);
		CVector dpos = wb.getPos() - wm.getPos();
		float dp = dpos.norm();
		float dr = quatAngle(wb.getRot(), wm.getRot());
		printf("%-24s dpos=%.4f (%8.4f %8.4f %8.4f) drot=%.4f rad (%6.1f deg)\n",
			   name.c_str(), dp, dpos.x, dpos.y, dpos.z, dr, dr * 180.0 / 3.14159265358979);
		if (dp > worstDpos) { worstDpos = dp; worstPosName = name; }
		if (dr > worstDrot) { worstDrot = dr; worstRotName = name; }
	}
	printf("worst dpos %.4f (%s); worst drot %.4f rad (%.1f deg, %s)\n",
		   worstDpos, worstPosName.c_str(), worstDrot, worstDrot * 180.0 / 3.14159265358979, worstRotName.c_str());
	printf("verdict: %s\n",
		   (worstDpos < 0.01f && worstDrot < 0.02f)
			   ? "shared bones share the bind pose -> mektoub anims play cleanly on a bul-based skeleton"
			   : "shared bones DIFFER in bind pose -> mektoub anims would distort the bul body (needs correction)");

	// T_bind vs T_rest at the saddle anchor (Spine1) for direct comparison
	std::map<std::string, sint32>::const_iterator s1b = bulBoneId.find("Bip01 Spine1");
	std::map<std::string, sint32>::const_iterator s1m = mekBoneId.find("Bip01 Spine1");
	if (s1b != bulBoneId.end() && s1m != mekBoneId.end())
	{
		CMatrix wbS1 = boneBindMatrix(bulBones[s1b->second]);
		CMatrix wmS1 = boneBindMatrix(mekBones[s1m->second]);
		CMatrix Tbind = wbS1;
		CMatrix invWm = wmS1;
		invWm.invert();
		Tbind *= invWm;
		printf("\n--- T_bind = W_bind_bul(Spine1) * inv(W_bind_mek(Spine1)) ---\n");
		dumpMatrix("T_bind", Tbind);
		CMatrix Trest = bulWorld[s1b->second];
		CMatrix invMekR = mekWorld[s1m->second];
		invMekR.invert();
		Trest *= invMekR;
		dumpMatrix("T_rest", Trest);
	}
	return 0;
}

// ***************************************************************************
// Merge mode (BO-03): build tr_mo_bul_selle = bul mesh + mektoub saddle geometry
// on the merged skeleton (bul's 37 bones + 'Bip01 Spine2', 'selle', 'stick_1').
//
// Geometry placement is the identity transform: both meshes share one world
// convention (ground z=0, head at -y, x centered, no mirror - bbox-verified in
// measure mode). Saddle set = connected components (shared-vertex DSU) of the
// mektoub finest-LOD material 1 with originVerts==0 && saddleVerts>0, where
// saddleVerts counts verts weighted to 'selle'/'stick_1' and originVerts verts
// exactly at (0,0,0). That selects the saddle pair and excludes bridle, straps
// and the origin-heavy rump/strap pieces (audit printed for every component).
//
// Skeleton: rest != bind for BOTH rigs, so every merged default track is
// rewritten from the bind matrices: LocalSkel_new(B) = W_bind(B) =
// inv(SkinScale*InvBindPos), local track = inv(LocalSkel_new(parent)) *
// W_bind(B) (unit scales asserted, pivot 0). Result: BoneSkinMatrix = I for
// every bone at rest. Skin slots are remapped by bone name; every slot of the
// selected saddle tris must resolve in the merged bone set or the tool fails.
// ***************************************************************************

/// Replay a skeleton through NeL's CBone::compute (depth order, root matrix =
/// identity) and return the worst deviation of BoneSkinMatrix from identity.
/// Bones flagged in *skip (mirrored InvBindPos) are computed but not scored.
static float verifyBoneSkinIdentity(std::vector<CBoneBase> &bones, std::string *worstName,
									const std::vector<char> *skip = nullptr)
{
	std::deque<CBone> boneObjs;
	std::vector<sint32> order(bones.size());
	for (uint i = 0; i < bones.size(); ++i)
	{
		boneObjs.emplace_back(&bones[i]);
		order[i] = (sint32)i;
	}
	std::stable_sort(order.begin(), order.end(), [&bones](sint32 a, sint32 b)
					 { return boneDepth(bones, a) < boneDepth(bones, b); });
	float worst = 0.f;
	for (uint k = 0; k < order.size(); ++k)
	{
		sint32 i = order[k];
		CBone *father = nullptr;
		sint32 f = bones[i].FatherId;
		if (f >= 0 && (uint)f < bones.size())
			father = &boneObjs[f];
		boneObjs[i].compute(father, CMatrix::Identity, nullptr);
		if (skip && (*skip)[i])
		{
			if (getenv("SADDLE_MERGE_DEBUG"))
				printf("  [dbg] %-24s fa=%3d SKIPPED (mirrored InvBindPos)\n", bones[i].Name.c_str(), bones[i].FatherId);
			continue;
		}
		const CMatrix &bsm = boneObjs[i].getBoneSkinMatrix();
		CVector pos = bsm.getPos();
		CQuat q = bsm.getRot().normed();
		float rotAngle = 2.f * std::acos(std::min(1.f, std::fabs(q.w)));
		CVector a, b, c;
		bsm.getRot(a, b, c);
		float dev = pos.norm() + rotAngle
					+ std::fabs(a.norm() - 1.f) + std::fabs(b.norm() - 1.f) + std::fabs(c.norm() - 1.f);
		if (getenv("SADDLE_MERGE_DEBUG"))
			printf("  [dbg] %-24s fa=%3d depth=%2d dev=%.6f bsmPos(%.4f %.4f %.4f) rotAng=%.4f\n",
				   bones[i].Name.c_str(), bones[i].FatherId, boneDepth(bones, i), dev,
				   pos.x, pos.y, pos.z, rotAngle);
		if (dev > worst)
		{
			worst = dev;
			if (worstName)
				*worstName = bones[i].Name;
			if (getenv("SADDLE_MERGE_DEBUG"))
			{
				printf("  [dbg] worst bone '%s':\n", bones[i].Name.c_str());
				CVector bp = bsm.getPos();
				CVector ba, bb, bc;
				bsm.getRot(ba, bb, bc);
				CQuat bq = bsm.getRot().normed();
				printf("        BoneSkinMatrix pos(%.5f %.5f %.5f) axes(%.5f %.5f %.5f|%.5f %.5f %.5f|%.5f %.5f %.5f) quat(%.5f %.5f %.5f %.5f)\n",
					   bp.x, bp.y, bp.z,
					   ba.x, ba.y, ba.z, bb.x, bb.y, bb.z, bc.x, bc.y, bc.z,
					   bq.x, bq.y, bq.z, bq.w);
				const CMatrix &lsk = boneObjs[i].getLocalSkeletonMatrix();
				CVector lp = lsk.getPos();
				CVector la, lb, lc;
				lsk.getRot(la, lb, lc);
				printf("        LocalSkelMatrix pos(%.5f %.5f %.5f) axes(%.5f %.5f %.5f|%.5f %.5f %.5f|%.5f %.5f %.5f)\n",
					   lp.x, lp.y, lp.z,
					   la.x, la.y, la.z, lb.x, lb.y, lb.z, lc.x, lc.y, lc.z);
			}
		}
	}
	return worst;
}

/// Copy one runtime-VB vertex (dequantized pos/normal/uv + skin weights) into a
/// CMeshBuild, remapping skin bone ids by name. False with *err when a slot
/// references an out-of-range id or a bone absent from nameToId.
static bool copySkinnedVertex(const CVertexBufferRead &rb, uint srcVert,
							  const std::vector<std::string> &boneNames,
							  const std::vector<CMesh::CSkinWeight> &skin,
							  const std::map<std::string, sint32> &nameToId,
							  CMesh::CMeshBuild &mb, std::string *err)
{
	const CVector *pos = rb.getVertexCoordPointer(srcVert);
	const CVector *nrm = rb.getNormalCoordPointer(srcVert);
	const CUV *uv = rb.getTexCoordPointer(srcVert, 0);
	if (pos == nullptr || nrm == nullptr || uv == nullptr)
	{
		*err = toString("vertex %u lacks pos/normal/uv in the source VB", srcVert);
		return false;
	}
	if (srcVert >= skin.size())
	{
		*err = toString("vertex %u has no skin weight entry", srcVert);
		return false;
	}
	mb.Vertices.push_back(*pos);
	CMesh::CSkinWeight sw; // ctor: all MatrixId 0, all Weights 0
	bool any = false;
	for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
	{
		if (skin[srcVert].Weights[j] <= 0.f)
			continue;
		uint src = skin[srcVert].MatrixId[j];
		if (src >= boneNames.size())
		{
			*err = toString("vertex %u: skin slot %u has out-of-range bone id %u", srcVert, j, src);
			return false;
		}
		std::map<std::string, sint32>::const_iterator it = nameToId.find(boneNames[src]);
		if (it == nameToId.end())
		{
			*err = toString("vertex %u: bone '%s' is absent from the merged skeleton", srcVert, boneNames[src].c_str());
			return false;
		}
		sw.MatrixId[j] = (uint32)it->second;
		sw.Weights[j] = skin[srcVert].Weights[j];
		any = true;
	}
	if (!any)
	{
		// Unskinned fallback: bind to bone 0 (the root) so the vertex cannot render unbound.
		sw.MatrixId[0] = 0;
		sw.Weights[0] = 1.f;
		printf("note: vertex %u has no skin weights - bound to bone 0\n", srcVert);
	}
	mb.SkinWeights.push_back(sw);
	return true;
}

/// Bbox of the vertices carrying any weight on one of boneNames (false if none).
static bool bonesSubsetBBox(CMeshMRMSkinned *mesh, const std::set<std::string> &boneNames, CAABBox &bbox)
{
	const std::vector<std::string> &names = mesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> skin;
	mesh->getMeshGeom().getSkinWeights(skin);
	CVertexBuffer vb;
	mesh->getVertexBuffer(vb);
	CVertexBufferRead rb;
	vb.lock(rb);
	CVector bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
	bool found = false;
	for (uint v = 0; v < vb.getNumVertices() && v < skin.size(); ++v)
	{
		bool hit = false;
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (skin[v].Weights[j] <= 0.f || skin[v].MatrixId[j] >= names.size())
				continue;
			if (boneNames.count(names[skin[v].MatrixId[j]]) != 0)
			{
				hit = true;
				break;
			}
		}
		if (!hit)
			continue;
		const CVector *p = rb.getVertexCoordPointer(v);
		if (p == nullptr)
			continue;
		bmin.x = std::min(bmin.x, p->x); bmin.y = std::min(bmin.y, p->y); bmin.z = std::min(bmin.z, p->z);
		bmax.x = std::max(bmax.x, p->x); bmax.y = std::max(bmax.y, p->y); bmax.z = std::max(bmax.z, p->z);
		found = true;
	}
	rb.unlock();
	if (found)
		bbox.setMinMax(bmin, bmax);
	return found;
}

static int doMerge(const std::string &bulSkelPath, const std::string &bulShapePath,
				   const std::string &mekSkelPath, const std::string &mekShapePath,
				   const std::string &outSkelPath, const std::string &outShapePath)
{
	std::string err;

	// ---- load the four inputs ----
	IShape *bulSkelShape = loadShapeFile(bulSkelPath, &err);
	if (!bulSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *bulSkel = dynamic_cast<CSkeletonShape *>(bulSkelShape);
	if (!bulSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", bulSkelPath.c_str()); return 1; }

	IShape *mekSkelShape = loadShapeFile(mekSkelPath, &err);
	if (!mekSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *mekSkel = dynamic_cast<CSkeletonShape *>(mekSkelShape);
	if (!mekSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", mekSkelPath.c_str()); return 1; }

	IShape *bulShape = loadShapeFile(bulShapePath, &err);
	if (!bulShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CMeshMRMSkinned *bulMesh = dynamic_cast<CMeshMRMSkinned *>(bulShape);
	if (!bulMesh) { fprintf(stderr, "%s is not a CMeshMRMSkinned\n", bulShapePath.c_str()); return 1; }

	IShape *mekShape = loadShapeFile(mekShapePath, &err);
	if (!mekShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CMeshMRMSkinned *mekMesh = dynamic_cast<CMeshMRMSkinned *>(mekShape);
	if (!mekMesh) { fprintf(stderr, "%s is not a CMeshMRMSkinned\n", mekShapePath.c_str()); return 1; }

	std::vector<CBoneBase> bulBones, mekBones;
	bulSkel->retrieve(bulBones);
	mekSkel->retrieve(mekBones);

	std::map<std::string, sint32> bulBoneId, mekBoneId;
	for (uint i = 0; i < bulBones.size(); ++i) bulBoneId[bulBones[i].Name] = (sint32)i;
	for (uint i = 0; i < mekBones.size(); ++i) mekBoneId[mekBones[i].Name] = (sint32)i;

	// ---- preconditions ----
	static const char *const addedNames[] = {"Bip01 Spine2", "selle", "stick_1"};
	for (uint k = 0; k < 3; ++k)
	{
		if (bulBoneId.count(addedNames[k]) != 0)
		{
			fprintf(stderr, "bone '%s' already exists in the bul skeleton - merge roster invalid\n", addedNames[k]);
			return 1;
		}
		if (mekBoneId.count(addedNames[k]) == 0)
		{
			fprintf(stderr, "bone '%s' missing from the mektoub skeleton\n", addedNames[k]);
			return 1;
		}
	}
	std::map<std::string, sint32>::const_iterator sp1 = bulBoneId.find("Bip01 Spine1");
	if (sp1 == bulBoneId.end())
	{
		fprintf(stderr, "bul skeleton has no 'Bip01 Spine1' - cannot re-parent 'Bip01 Spine2'\n");
		return 1;
	}
	sint32 mSpine2 = mekBoneId["Bip01 Spine2"];
	sint32 mSelle = mekBoneId["selle"];
	sint32 mStick = mekBoneId["stick_1"];
	// mektoub chain audit: Spine2 and selle hang off mek 'Bip01 Spine1', stick_1 off selle
	sint32 mSpine2Fa = mekBones[mSpine2].FatherId;
	sint32 mSelleFa = mekBones[mSelle].FatherId;
	sint32 mStickFa = mekBones[mStick].FatherId;
	if (mSpine2Fa < 0 || (uint)mSpine2Fa >= mekBones.size() || mekBones[mSpine2Fa].Name != "Bip01 Spine1" ||
		mStickFa != mSelle)
	{
		fprintf(stderr, "unexpected mektoub father chain (Spine2 fa=%d, selle fa=%d, stick_1 fa=%d) - abort\n",
				(int)mSpine2Fa, (int)mSelleFa, (int)mStickFa);
		return 1;
	}

	// ---- merged skeleton: bul bones + the three mektoub bones ----
	std::vector<CBoneBase> merged = bulBones;
	printf("--- merged skeleton chain ---\n");
	printf("'Bip01 Spine2' (mek fa='%s') -> re-parented under bul 'Bip01 Spine1'\n", mekBones[mSpine2Fa].Name.c_str());
	printf("'selle'        (mek fa='%s') -> re-parented under merged 'Bip01 Spine2'\n", mekBones[mSelleFa].Name.c_str());
	printf("'stick_1'      (mek fa='%s') -> kept under 'selle'\n", mekBones[mStickFa].Name.c_str());
	CBoneBase nb = mekBones[mSpine2];
	nb.FatherId = sp1->second;
	sint32 idSpine2 = (sint32)merged.size();
	merged.push_back(nb);
	nb = mekBones[mSelle];
	nb.FatherId = idSpine2;
	sint32 idSelle = (sint32)merged.size();
	merged.push_back(nb);
	nb = mekBones[mStick];
	nb.FatherId = idSelle;
	sint32 idStick = (sint32)merged.size();
	merged.push_back(nb);
	printf("merged skeleton: %zu bones (bul %zu + Spine2#%d, selle#%d, stick_1#%d)\n",
		   merged.size(), bulBones.size(), idSpine2, idSelle, idStick);

	// unit scales everywhere: SkinScale folds into BoneSkinMatrix, UnheritScale's
	// invScaleComp is I only for unit father scales; the track algebra assumes both.
	for (uint i = 0; i < merged.size(); ++i)
	{
		const CVector &ss = merged[i].SkinScale;
		const CVector &ds = merged[i].DefaultScale.getDefaultValue();
		if (std::fabs(ss.x - 1.f) > 1e-3f || std::fabs(ss.y - 1.f) > 1e-3f || std::fabs(ss.z - 1.f) > 1e-3f ||
			std::fabs(ds.x - 1.f) > 1e-3f || std::fabs(ds.y - 1.f) > 1e-3f || std::fabs(ds.z - 1.f) > 1e-3f)
		{
			fprintf(stderr, "merged bone '%s': non-unit scale (skinScale %.4f %.4f %.4f, defaultScale %.4f %.4f %.4f) - abort\n",
					merged[i].Name.c_str(), ss.x, ss.y, ss.z, ds.x, ds.y, ds.z);
			return 1;
		}
	}

	// ---- mirrored InvBindPos detection ----
	// 2004 assets built by mirroring can carry a mirror-image (det < 0) InvBindPos
	// on unused tip bones. A mirror cannot be reproduced by rotation-only tracks
	// (BoneSkin would have to be a det<0 matrix), so such bones keep their source
	// track + InvBindPos. They must be terminal (a child would inherit the broken
	// chain) and no copied skin slot may reference them; they are exempt from the
	// BoneSkin == I replay check.
	std::vector<char> isMirror(merged.size(), 0);
	std::vector<sint32> mirrorIds;
	for (uint i = 0; i < merged.size(); ++i)
	{
		float det = rotDet(merged[i].InvBindPos);
		if (getenv("SADDLE_MERGE_DEBUG"))
			printf("  [dbg] %-24s det(InvBindPos)=%+.6f\n", merged[i].Name.c_str(), det);
		if (det < 0.f)
		{
			isMirror[i] = 1;
			mirrorIds.push_back((sint32)i);
		}
	}
	std::map<std::string, char> mirrorByName;
	if (!mirrorIds.empty())
	{
		printf("mirrored InvBindPos (det<0), source track kept as-is:");
		for (uint k = 0; k < mirrorIds.size(); ++k)
		{
			sint32 mi = mirrorIds[k];
			printf(" '%s'", merged[mi].Name.c_str());
			mirrorByName[merged[mi].Name] = 1;
			for (uint j = 0; j < merged.size(); ++j)
			{
				if (merged[j].FatherId == mi)
				{
					fprintf(stderr, "ABORT: mirrored bone '%s' has child '%s' - the child chain would inherit an unreproducible BoneSkin\n",
							merged[mi].Name.c_str(), merged[j].Name.c_str());
					return 1;
				}
			}
		}
		printf("\n");
	}

	// ---- default tracks rewritten from the bind matrices ----
	// W_bind(B) = inv(SkinScale*InvBindPos) = inv(InvBindPos) at unit SkinScale.
	// Depth order: LocalSkel_new(B) must equal W_bind(B); the local track of B is
	// inv(LocalSkel_new(parent)) * W_bind(B) (unit scales => invScaleComp = I).
	std::vector<CMatrix> wbind(merged.size());
	for (uint i = 0; i < merged.size(); ++i)
		wbind[i] = boneBindMatrix(merged[i]);

	std::vector<sint32> order(merged.size());
	for (uint i = 0; i < merged.size(); ++i)
		order[i] = (sint32)i;
	std::stable_sort(order.begin(), order.end(), [&merged](sint32 a, sint32 b)
					 { return boneDepth(merged, a) < boneDepth(merged, b); });

	std::vector<CMatrix> localSkel(merged.size());
	for (uint k = 0; k < order.size(); ++k)
	{
		sint32 i = order[k];
		if (isMirror[i])
		{
			// Source track kept; terminal (checked above) and unscored in the
			// replay, so no child consumes localSkel[i].
			localSkel[i] = CMatrix::Identity;
			continue;
		}
		CMatrix local;
		sint32 f = merged[i].FatherId;
		if (f < 0)
			local = wbind[i];
		else
		{
			CMatrix invParent = localSkel[f];
			invParent.invert();
			local.setMulMatrixNoProj(invParent, wbind[i]);
		}
		CVector a, b, c;
		local.getRot(a, b, c);
		float scaleErr = std::fabs(a.norm() - 1.f) + std::fabs(b.norm() - 1.f) + std::fabs(c.norm() - 1.f);
		if (scaleErr > 1e-2f)
		{
			fprintf(stderr, "merged bone '%s': bind-derived local matrix is not rigid (scale error %.4f) - abort\n",
					merged[i].Name.c_str(), scaleErr);
			return 1;
		}
		merged[i].DefaultPos.setDefaultValue(local.getPos());
		merged[i].DefaultRotQuat.setDefaultValue(local.getRot().normed());
		merged[i].DefaultScale.setDefaultValue(CVector(1.f, 1.f, 1.f));
		merged[i].DefaultPivot.setDefaultValue(CVector(0.f, 0.f, 0.f));
		// DefaultRotEuler keeps its source value: CBone always runs in RotQuat mode, Euler is dead data.
		localSkel[i] = wbind[i];
	}

	// replay check: every merged bone must have BoneSkinMatrix == I at rest
	// (mirrored bones are exempt - they cannot reproduce I with rotation-only tracks)
	{
		std::string worstName;
		float worstDev = verifyBoneSkinIdentity(merged, &worstName, &isMirror);
		printf("merged skeleton replay: worst BoneSkinMatrix deviation %.6f (%s)%s\n",
			   worstDev, worstName.c_str(),
			   mirrorIds.empty() ? "" : " - mirrored bones exempt");
		if (worstDev > 0.01f)
		{
			fprintf(stderr, "ABORT: merged skeleton does not reproduce the bind pose (deviation %.6f at '%s')\n",
					worstDev, worstName.c_str());
			return 1;
		}
	}

	// ---- depth-first order for CSkeletonShape::build (parent-before-child, not checked) ----
	std::vector<std::vector<sint32> > children(merged.size());
	std::vector<sint32> roots;
	for (uint i = 0; i < merged.size(); ++i)
	{
		sint32 f = merged[i].FatherId;
		if (f >= 0 && (uint)f < merged.size())
			children[f].push_back((sint32)i);
		else
			roots.push_back((sint32)i);
	}
	std::vector<sint32> dfOrder;
	dfOrder.reserve(merged.size());
	for (uint r = 0; r < roots.size(); ++r)
	{
		std::vector<sint32> stack;
		stack.push_back(roots[r]);
		while (!stack.empty())
		{
			sint32 i = stack.back();
			stack.pop_back();
			dfOrder.push_back(i);
			for (sint32 ci = (sint32)children[i].size() - 1; ci >= 0; --ci)
				stack.push_back(children[i][ci]);
		}
	}
	if (dfOrder.size() != merged.size())
	{
		fprintf(stderr, "ABORT: father chain has a cycle or orphan (%zu of %zu bones reachable)\n",
				dfOrder.size(), merged.size());
		return 1;
	}
	// FatherId indexes into the written bone array: re-index from merged
	// positions to depth-first positions (build() copies bones as-is and does
	// not re-index; dfOrder covers every bone).
	std::vector<sint32> dfPos(merged.size(), -1);
	for (uint k = 0; k < dfOrder.size(); ++k)
		dfPos[dfOrder[k]] = (sint32)k;
	std::vector<CBoneBase> dfBones;
	dfBones.reserve(merged.size());
	for (uint k = 0; k < dfOrder.size(); ++k)
	{
		CBoneBase b = merged[dfOrder[k]];
		if (b.FatherId >= 0)
			b.FatherId = dfPos[b.FatherId];
		dfBones.push_back(b);
	}

	CSkeletonShape *outSkel = new CSkeletonShape();
	outSkel->build(dfBones);
	if (!NLGLTF::writeShapeExportFile(outSkel, outSkelPath, &err))
	{
		fprintf(stderr, "cannot write skeleton '%s': %s\n", outSkelPath.c_str(), err.c_str());
		return 1;
	}
	printf("wrote skeleton '%s' (%zu bones, depth-first)\n", outSkelPath.c_str(), dfBones.size());

	// ---- saddle selection: mektoub finest-LOD mat 1 components ----
	const uint mekFinest = mekMesh->getNbLod() - 1;
	std::vector<std::array<uint, 3> > mekTris;
	collectMaterialTris(mekMesh, mekFinest, 1, mekTris);
	if (mekTris.empty())
	{
		fprintf(stderr, "mektoub material 1 has no triangles at the finest LOD\n");
		return 1;
	}
	const std::vector<std::string> &mekBoneNames = mekMesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> mekSkin;
	mekMesh->getMeshGeom().getSkinWeights(mekSkin);
	CVertexBuffer vbMek;
	mekMesh->getVertexBuffer(vbMek);
	CVertexBufferRead rbMek;
	vbMek.lock(rbMek);

	std::set<std::string> saddleChainSet;
	saddleChainSet.insert("selle");
	saddleChainSet.insert("stick_1");

	DSU dsu((uint)mekTris.size());
	{
		std::map<uint, std::vector<uint> > vertToTris;
		for (uint t = 0; t < mekTris.size(); ++t)
			for (uint k = 0; k < 3; ++k)
				vertToTris[mekTris[t][k]].push_back(t);
		for (std::map<uint, std::vector<uint> >::const_iterator it = vertToTris.begin(); it != vertToTris.end(); ++it)
			for (uint a = 0; a + 1 < it->second.size(); ++a)
				dsu.unite(it->second[a], it->second[a + 1]);
	}
	std::map<uint, std::vector<uint> > compTris;
	for (uint t = 0; t < mekTris.size(); ++t)
		compTris[dsu.find(t)].push_back(t);
	std::vector<std::pair<uint, std::vector<uint> > > comps(compTris.begin(), compTris.end());
	std::sort(comps.begin(), comps.end(),
			  [](const std::pair<uint, std::vector<uint> > &a, const std::pair<uint, std::vector<uint> > &b)
			  { return a.second.size() > b.second.size(); });

	printf("\n--- mektoub mat 1 component audit (criterion: originVerts==0 && saddleVerts>0) ---\n");
	std::vector<uint> selectedTris;
	for (uint c = 0; c < comps.size(); ++c)
	{
		const std::vector<uint> &ct = comps[c].second;
		std::set<uint> verts;
		CVector bmin(1e30f, 1e30f, 1e30f), bmax(-1e30f, -1e30f, -1e30f);
		uint originVerts = 0, saddleVerts = 0;
		for (uint ti = 0; ti < ct.size(); ++ti)
			for (uint k = 0; k < 3; ++k)
			{
				uint v = mekTris[ct[ti]][k];
				if (!verts.insert(v).second)
					continue;
				const CVector *pos = rbMek.getVertexCoordPointer(v);
				if (pos)
				{
					bmin.x = std::min(bmin.x, pos->x); bmin.y = std::min(bmin.y, pos->y); bmin.z = std::min(bmin.z, pos->z);
					bmax.x = std::max(bmax.x, pos->x); bmax.y = std::max(bmax.y, pos->y); bmax.z = std::max(bmax.z, pos->z);
					if (pos->x == 0.f && pos->y == 0.f && pos->z == 0.f)
						++originVerts;
				}
				if (v < mekSkin.size())
					for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
					{
						if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
							continue;
						if (saddleChainSet.count(mekBoneNames[mekSkin[v].MatrixId[j]]) != 0)
						{
							++saddleVerts;
							break;
						}
					}
			}
		bool selected = originVerts == 0 && saddleVerts > 0;
		printf("  comp%02u: tris=%2zu verts=%2zu bbox %.2f %.2f %.2f..%.2f %.2f %.2f origin=%u saddleW=%u %s\n",
			   c, ct.size(), verts.size(),
			   bmin.x, bmin.y, bmin.z, bmax.x, bmax.y, bmax.z,
			   originVerts, saddleVerts, selected ? "<== SELECTED" : "");
		if (selected)
			for (uint ti = 0; ti < ct.size(); ++ti)
				selectedTris.push_back(ct[ti]);
	}
	if (selectedTris.empty())
	{
		fprintf(stderr, "ABORT: no mat-1 component satisfies the saddle criterion\n");
		return 1;
	}
	printf("selected: %zu tris\n", selectedTris.size());

	// ---- pre-verify: every skin slot of the selected tris resolves in the merged bones ----
	std::map<std::string, sint32> mergedBoneId;
	for (uint i = 0; i < merged.size(); ++i)
		mergedBoneId[merged[i].Name] = (sint32)i;
	{
		std::set<uint> selVerts;
		for (uint t = 0; t < selectedTris.size(); ++t)
			for (uint k = 0; k < 3; ++k)
				selVerts.insert(mekTris[selectedTris[t]][k]);
		std::vector<std::string> unresolved;
		std::vector<std::string> mirrorRefs;
		for (std::set<uint>::const_iterator vit = selVerts.begin(); vit != selVerts.end(); ++vit)
		{
			uint v = *vit;
			if (v >= mekSkin.size())
				continue;
			for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
			{
				if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
					continue;
				const std::string &bn = mekBoneNames[mekSkin[v].MatrixId[j]];
				if (mergedBoneId.count(bn) == 0)
				{
					if (std::find(unresolved.begin(), unresolved.end(), bn) == unresolved.end())
						unresolved.push_back(bn);
				}
				else if (mirrorByName.count(bn) != 0 &&
						 std::find(mirrorRefs.begin(), mirrorRefs.end(), bn) == mirrorRefs.end())
					mirrorRefs.push_back(bn);
			}
		}
		if (!unresolved.empty())
		{
			fprintf(stderr, "ABORT: saddle skin slots reference bones absent from the merged skeleton:");
			for (uint k = 0; k < unresolved.size(); ++k)
				fprintf(stderr, " '%s'", unresolved[k].c_str());
			fprintf(stderr, "\n");
			return 1;
		}
		if (!mirrorRefs.empty())
		{
			fprintf(stderr, "ABORT: saddle skin slots reference mirrored bones - unfixable without re-authoring:");
			for (uint k = 0; k < mirrorRefs.size(); ++k)
				fprintf(stderr, " '%s'", mirrorRefs[k].c_str());
			fprintf(stderr, "\n");
			return 1;
		}
	}
	rbMek.unlock();

	// ---- mesh build: bul finest faces (identity) + selected saddle tris on bul mat 1 ----
	if (bulMesh->getNbMaterial() < 2)
	{
		fprintf(stderr, "bul mesh has %u materials - expected the back material at id 1\n", bulMesh->getNbMaterial());
		return 1;
	}
	CMesh::CMeshBuild mb;
	mb.VertexFlags = NL3D_MESH_MRM_SKINNED_VERTEX_FORMAT;
	mb.BonesNames.resize(merged.size());
	for (uint i = 0; i < merged.size(); ++i)
		mb.BonesNames[i] = merged[i].Name;

	CVertexBuffer vbBul;
	bulMesh->getVertexBuffer(vbBul);
	CVertexBufferRead rbBul;
	vbBul.lock(rbBul);
	std::vector<CMesh::CSkinWeight> bulSkin;
	bulMesh->getMeshGeom().getSkinWeights(bulSkin);
	const std::vector<std::string> &bulBoneNames = bulMesh->getMeshGeom().getBonesName();

	// mirrored bones must not be skinned by any copied vertex: their BoneSkin is
	// not reproducible, a skinned vert would render wrong
	if (!mirrorByName.empty())
	{
		std::vector<std::string> mirrorRefs;
		for (uint v = 0; v < bulSkin.size(); ++v)
		{
			for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
			{
				if (bulSkin[v].Weights[j] <= 0.f || bulSkin[v].MatrixId[j] >= bulBoneNames.size())
					continue;
				const std::string &bn = bulBoneNames[bulSkin[v].MatrixId[j]];
				if (mirrorByName.count(bn) != 0 &&
					std::find(mirrorRefs.begin(), mirrorRefs.end(), bn) == mirrorRefs.end())
					mirrorRefs.push_back(bn);
			}
		}
		if (!mirrorRefs.empty())
		{
			fprintf(stderr, "ABORT: bul mesh skin slots reference mirrored bones - unfixable without re-authoring:");
			for (uint k = 0; k < mirrorRefs.size(); ++k)
				fprintf(stderr, " '%s'", mirrorRefs[k].c_str());
			fprintf(stderr, "\n");
			return 1;
		}
	}

	std::map<uint, uint> bulVertMap, mekVertMap;
	const uint bulFinest = bulMesh->getNbLod() - 1;
	uint bulTriCount = 0;
	for (uint p = 0; p < bulMesh->getNbRdrPass(bulFinest); ++p)
	{
		uint mat = bulMesh->getRdrPassMaterial(bulFinest, p);
		CIndexBuffer block;
		bulMesh->getRdrPassPrimitiveBlock(bulFinest, p, block);
		uint n = block.getNumIndexes();
		CIndexBufferRead ro;
		block.lock(ro);
		bool i16 = block.getFormat() == CIndexBuffer::Indices16;
		for (uint i = 0; i + 2 < n; i += 3)
		{
			uint idx[3];
			for (uint k = 0; k < 3; ++k)
			{
				const void *ptr = ro.getPtr(i + k);
				idx[k] = i16 ? *(const uint16 *)ptr : *(const uint32 *)ptr;
			}
			CMesh::CFace face;
			face.MaterialId = (sint32)mat;
			face.SmoothGroup = 0;
			for (uint k = 0; k < 3; ++k)
			{
				uint old = idx[k];
				uint neu;
				std::map<uint, uint>::iterator it = bulVertMap.find(old);
				if (it == bulVertMap.end())
				{
					neu = (uint)mb.Vertices.size();
					if (!copySkinnedVertex(rbBul, old, bulBoneNames, bulSkin, mergedBoneId, mb, &err))
					{
						fprintf(stderr, "%s\n", err.c_str());
						return 1;
					}
					bulVertMap[old] = neu;
				}
				else
					neu = it->second;
				face.Corner[k].Vertex = (sint32)neu;
				face.Corner[k].Normal = *rbBul.getNormalCoordPointer(old);
				const CUV *uv = rbBul.getTexCoordPointer(old, 0);
				face.Corner[k].Uvws[0].U = uv->U;
				face.Corner[k].Uvws[0].V = uv->V;
			}
			mb.Faces.push_back(face);
			++bulTriCount;
		}
		ro.unlock();
	}
	printf("bul finest LOD: %u tris, %zu unique verts copied\n", bulTriCount, bulVertMap.size());

	// saddle tris: copy the verts as-is (identity placement), keep bul mat 1
	vbMek.lock(rbMek);
	uint saddleTriCount = 0;
	for (uint t = 0; t < selectedTris.size(); ++t)
	{
		const std::array<uint, 3> &tri = mekTris[selectedTris[t]];
		CMesh::CFace face;
		face.MaterialId = 1; // bul back material; owner retextures in Blender later
		face.SmoothGroup = 0;
		for (uint k = 0; k < 3; ++k)
		{
			uint old = tri[k];
			uint neu;
			std::map<uint, uint>::iterator it = mekVertMap.find(old);
			if (it == mekVertMap.end())
			{
				neu = (uint)mb.Vertices.size();
				if (!copySkinnedVertex(rbMek, old, mekBoneNames, mekSkin, mergedBoneId, mb, &err))
				{
					fprintf(stderr, "%s\n", err.c_str());
					return 1;
				}
				mekVertMap[old] = neu;
			}
			else
				neu = it->second;
			face.Corner[k].Vertex = (sint32)neu;
			face.Corner[k].Normal = *rbMek.getNormalCoordPointer(old);
			const CUV *uv = rbMek.getTexCoordPointer(old, 0);
			face.Corner[k].Uvws[0].U = uv->U;
			face.Corner[k].Uvws[0].V = uv->V;
		}
		mb.Faces.push_back(face);
		++saddleTriCount;
	}
	rbMek.unlock();
	rbBul.unlock();
	printf("saddle: %u tris, %zu unique verts copied\n", saddleTriCount, mekVertMap.size());
	printf("mesh build input: %zu verts, %zu faces\n", mb.Vertices.size(), mb.Faces.size());
	if (mb.Vertices.size() > NL3D_MESH_SKIN_MANAGER_MAXVERTICES)
	{
		fprintf(stderr, "ABORT: input vertex count %zu exceeds NL3D_MESH_SKIN_MANAGER_MAXVERTICES=%u\n",
				mb.Vertices.size(), (uint)NL3D_MESH_SKIN_MANAGER_MAXVERTICES);
		return 1;
	}

	// ---- MRM build ----
	if (!CMeshMRMSkinned::isCompatible(mb))
	{
		fprintf(stderr, "ABORT: CMeshBuild is not compatible with CMeshMRMSkinned\n");
		return 1;
	}
	CMeshBase::CMeshBaseBuild bbm;
	for (uint m = 0; m < bulMesh->getNbMaterial(); ++m)
		bbm.Materials.push_back(bulMesh->getMaterial(m));
	// shadow flags / light info: build-time only in NeL (never serialized on the built
	// mesh), the 2004 reference export carries neither - defaults are faithful.

	CMRMParameters params;
	const CMRMLevelDetail &srcLod = bulMesh->getMeshGeom().getLevelDetail();
	params.NLods = bulMesh->getNbLod();
	params.DistanceFinest = srcLod.DistanceFinest;
	params.DistanceMiddle = srcLod.DistanceMiddle;
	params.DistanceCoarsest = srcLod.DistanceCoarsest;

	CMeshMRMSkinned *outMesh = new CMeshMRMSkinned();
	outMesh->build(bbm, mb, params);
	{
		CVertexBuffer vb;
		outMesh->getVertexBuffer(vb);
		uint postVerts = vb.getNumVertices();
		printf("post-MRM: %u verts, %u lods\n", postVerts, outMesh->getNbLod());
		if (postVerts >= NL3D_MESH_SKIN_MANAGER_MAXVERTICES)
		{
			fprintf(stderr, "ABORT: post-MRM vertex count %u exceeds NL3D_MESH_SKIN_MANAGER_MAXVERTICES=%u - "
							"the mesh cannot ship as CMeshMRMSkinned\n",
					postVerts, (uint)NL3D_MESH_SKIN_MANAGER_MAXVERTICES);
			return 1;
		}
	}
	if (!NLGLTF::writeShapeExportFile(outMesh, outShapePath, &err))
	{
		fprintf(stderr, "cannot write mesh '%s': %s\n", outShapePath.c_str(), err.c_str());
		return 1;
	}
	printf("wrote mesh '%s'\n", outShapePath.c_str());

	// ---- reload validation ----
	IShape *rs = loadShapeFile(outSkelPath, &err);
	if (!rs) { fprintf(stderr, "reload failed for '%s': %s\n", outSkelPath.c_str(), err.c_str()); return 1; }
	CSkeletonShape *rsSkel = dynamic_cast<CSkeletonShape *>(rs);
	if (!rsSkel) { fprintf(stderr, "reload: '%s' is not a CSkeletonShape\n", outSkelPath.c_str()); return 1; }
	{
		std::vector<CBoneBase> reloaded;
		rsSkel->retrieve(reloaded);
		printf("reload skel: %zu bones\n", reloaded.size());
		if (reloaded.size() != merged.size())
		{
			fprintf(stderr, "ABORT: reloaded skeleton has %zu bones, expected %zu\n", reloaded.size(), merged.size());
			return 1;
		}
		std::vector<char> reloadSkip(reloaded.size(), 0);
		for (uint i = 0; i < reloaded.size(); ++i)
		{
			std::map<std::string, char>::const_iterator it = mirrorByName.find(reloaded[i].Name);
			if (it != mirrorByName.end())
				reloadSkip[i] = it->second;
		}
		std::string worstName;
		float worstDev = verifyBoneSkinIdentity(reloaded, &worstName, &reloadSkip);
		printf("reload skel replay: worst BoneSkinMatrix deviation %.6f (%s)%s\n",
			   worstDev, worstName.c_str(),
			   mirrorByName.empty() ? "" : " - mirrored bones exempt");
		if (worstDev > 0.01f)
		{
			fprintf(stderr, "ABORT: reloaded skeleton does not reproduce the bind pose\n");
			return 1;
		}
	}

	IShape *rm = loadShapeFile(outShapePath, &err);
	if (!rm) { fprintf(stderr, "reload failed for '%s': %s\n", outShapePath.c_str(), err.c_str()); return 1; }
	CMeshMRMSkinned *rmMesh = dynamic_cast<CMeshMRMSkinned *>(rm);
	if (!rmMesh) { fprintf(stderr, "reload: '%s' is not a CMeshMRMSkinned\n", outShapePath.c_str()); return 1; }
	{
		uint finest = rmMesh->getNbLod() - 1;
		uint tris = 0;
		for (uint p = 0; p < rmMesh->getNbRdrPass(finest); ++p)
		{
			CIndexBuffer block;
			rmMesh->getRdrPassPrimitiveBlock(finest, p, block);
			tris += block.getNumIndexes() / 3;
		}
		CAABBox bbox;
		rmMesh->getAABBox(bbox);
		printf("reload mesh: %u materials, %u lods, %u tris (finest)\n", rmMesh->getNbMaterial(), rmMesh->getNbLod(), tris);
		printf("reload mesh bbox: min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
			   bbox.getMin().x, bbox.getMin().y, bbox.getMin().z,
			   bbox.getMax().x, bbox.getMax().y, bbox.getMax().z);
		std::set<std::string> saddleSet2;
		saddleSet2.insert("selle");
		saddleSet2.insert("stick_1");
		CAABBox saddleBox;
		if (bonesSubsetBBox(rmMesh, saddleSet2, saddleBox))
		{
			printf("reload mesh saddle-subset bbox: min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
				   saddleBox.getMin().x, saddleBox.getMin().y, saddleBox.getMin().z,
				   saddleBox.getMax().x, saddleBox.getMax().y, saddleBox.getMax().z);
			// blind placement check: bul body top z under the saddle footprint
			CVertexBuffer vb;
			rmMesh->getVertexBuffer(vb);
			CVertexBufferRead rb;
			vb.lock(rb);
			float topZ = -1e30f;
			uint inFootprint = 0;
			for (uint v = 0; v < vb.getNumVertices(); ++v)
			{
				const CVector *p = rb.getVertexCoordPointer(v);
				if (p == nullptr)
					continue;
				if (p->x < saddleBox.getMin().x || p->x > saddleBox.getMax().x ||
					p->y < saddleBox.getMin().y || p->y > saddleBox.getMax().y)
					continue;
				// only body verts (exclude the saddle itself by weight)
				++inFootprint;
				if (p->z > topZ)
					topZ = p->z;
			}
			rb.unlock();
			printf("body verts under saddle footprint: %u, top z %.3f; saddle z range [%.3f, %.3f]\n",
				   inFootprint, topZ, saddleBox.getMin().z, saddleBox.getMax().z);
		}
		else
			printf("WARNING: no reload-mesh vertex weighted to selle/stick_1\n");
	}

	printf("\nmerge OK: '%s' + '%s'\n", outSkelPath.c_str(), outShapePath.c_str());
	return 0;
}

// ***************************************************************************
// measure mode.
// ***************************************************************************

static int doMeasure(const std::string &bulSkelPath, const std::string &bulShapePath,
                     const std::string &mekSkelPath, const std::string &mekShapePath)
{
	std::string err;

	IShape *bulSkelShape = loadShapeFile(bulSkelPath, &err);
	if (!bulSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *bulSkel = dynamic_cast<CSkeletonShape *>(bulSkelShape);
	if (!bulSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", bulSkelPath.c_str()); return 1; }

	IShape *mekSkelShape = loadShapeFile(mekSkelPath, &err);
	if (!mekSkelShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CSkeletonShape *mekSkel = dynamic_cast<CSkeletonShape *>(mekSkelShape);
	if (!mekSkel) { fprintf(stderr, "%s is not a CSkeletonShape\n", mekSkelPath.c_str()); return 1; }

	IShape *bulShape = loadShapeFile(bulShapePath, &err);
	if (!bulShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CMeshMRMSkinned *bulMesh = dynamic_cast<CMeshMRMSkinned *>(bulShape);
	if (!bulMesh) { fprintf(stderr, "%s is not a CMeshMRMSkinned\n", bulShapePath.c_str()); return 1; }

	IShape *mekShape = loadShapeFile(mekShapePath, &err);
	if (!mekShape) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
	CMeshMRMSkinned *mekMesh = dynamic_cast<CMeshMRMSkinned *>(mekShape);
	if (!mekMesh) { fprintf(stderr, "%s is not a CMeshMRMSkinned\n", mekShapePath.c_str()); return 1; }

	std::vector<CBoneBase> bulBones, mekBones;
	bulSkel->retrieve(bulBones);
	mekSkel->retrieve(mekBones);

	printf("=== skeletons ===\n");
	printf("bul:    %s  (%zu bones)\n", bulSkelPath.c_str(), bulBones.size());
	printf("mektoub:%s  (%zu bones)\n", mekSkelPath.c_str(), mekBones.size());

	std::map<std::string, sint32> bulBoneId, mekBoneId;
	for (uint i = 0; i < bulBones.size(); ++i) bulBoneId[bulBones[i].Name] = (sint32)i;
	for (uint i = 0; i < mekBones.size(); ++i) mekBoneId[mekBones[i].Name] = (sint32)i;

	printf("\n--- bul bones (id, father, depth, name, lodDisable) ---\n");
	for (uint i = 0; i < bulBones.size(); ++i)
		printf("%3u  fa=%3d  d=%2d  %-24s lod=%.1f\n", i, bulBones[i].FatherId,
               boneDepth(bulBones, (sint32)i), bulBones[i].Name.c_str(), bulBones[i].LodDisableDistance);

	printf("\n--- mektoub bones (id, father, depth, name, lodDisable) ---\n");
	for (uint i = 0; i < mekBones.size(); ++i)
		printf("%3u  fa=%3d  d=%2d  %-24s lod=%.1f\n", i, mekBones[i].FatherId,
               boneDepth(mekBones, (sint32)i), mekBones[i].Name.c_str(), mekBones[i].LodDisableDistance);

	// shared bones + anchor candidate (deepest shared bone)
	std::vector<std::pair<sint32, std::string> > shared; // (depth in bul, name)
	for (std::map<std::string, sint32>::const_iterator it = bulBoneId.begin(); it != bulBoneId.end(); ++it)
	{
		if (mekBoneId.count(it->first) != 0)
			shared.push_back(std::make_pair(boneDepth(bulBones, it->second), it->first));
	}
	std::stable_sort(shared.begin(), shared.end(),
	                 [](const std::pair<sint32, std::string> &a, const std::pair<sint32, std::string> &b)
	                 { return a.first > b.first; });

	printf("\n--- shared bones (%zu), deepest first ---\n", shared.size());
	for (uint i = 0; i < shared.size(); ++i)
		printf("depth=%2d  %-24s bul=%3d mek=%3d\n", shared[i].first, shared[i].second.c_str(),
               bulBoneId[shared[i].second], mekBoneId[shared[i].second]);

	if (shared.empty())
	{
		fprintf(stderr, "no shared bone name between the two skeletons - cannot pick an anchor\n");
		return 1;
	}
	const std::string anchor = shared[0].second;
	sint32 bulAnchor = bulBoneId[anchor];
	sint32 mekAnchor = mekBoneId[anchor];
	printf("\nanchor candidate: '%s' (bul#%d mek#%d, depth %d)\n",
           anchor.c_str(), bulAnchor, mekAnchor, shared[0].first);

	// rest-pose world matrices and T = W_bul(anchor) * inv(W_mek(anchor))
	std::vector<CMatrix> bulWorld, mekWorld;
	computeRestWorldMatrices(bulBones, bulWorld);
	computeRestWorldMatrices(mekBones, mekWorld);
	checkBindPose(bulBones, bulWorld, "bul");
	checkBindPose(mekBones, mekWorld, "mektoub");

	CMatrix T = bulWorld[bulAnchor];
	CMatrix invMek = mekWorld[mekAnchor];
	invMek.invert();
	T *= invMek;

	printf("\n--- T = W_bul(anchor) * inv(W_mek(anchor)) ---\n");
	printf("pos:    %.4f %.4f %.4f\n", T.getPos().x, T.getPos().y, T.getPos().z);
	CVector ti, tj, tk;
	T.getRot(ti, tj, tk);
	printf("scale:  %.4f %.4f %.4f\n", ti.norm(), tj.norm(), tk.norm());
	CQuat tq = T.getRot();
	printf("rotQ:   %.4f %.4f %.4f %.4f\n", tq.x, tq.y, tq.z, tq.w);

	// meshes
	MeshInfo bulInfo, mekInfo;
	readMeshInfo(bulMesh, bulInfo);
	readMeshInfo(mekMesh, mekInfo);

	printf("\n=== meshes ===\n");
	printf("bul:     %u vertices, %u lods, %u tris (finest), %zu skin bones\n",
           bulInfo.NumVertices, bulInfo.NumLods, bulInfo.NumTrianglesFinest, bulInfo.BoneNames.size());
	printf("mektoub: %u vertices, %u lods, %u tris (finest), %zu skin bones\n",
           mekInfo.NumVertices, mekInfo.NumLods, mekInfo.NumTrianglesFinest, mekInfo.BoneNames.size());

	printf("\n--- bul mesh bbox ---\n");
	printf("min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
           bulInfo.BBox.getMin().x, bulInfo.BBox.getMin().y, bulInfo.BBox.getMin().z,
           bulInfo.BBox.getMax().x, bulInfo.BBox.getMax().y, bulInfo.BBox.getMax().z);
	printf("--- mektoub mesh bbox ---\n");
	printf("min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
           mekInfo.BBox.getMin().x, mekInfo.BBox.getMin().y, mekInfo.BBox.getMin().z,
           mekInfo.BBox.getMax().x, mekInfo.BBox.getMax().y, mekInfo.BBox.getMax().z);

	dumpMaterialUsage(bulMesh, "bul mesh");
	dumpMaterialUsage(mekMesh, "mektoub mesh");
	dumpMaterialBoneGroups(bulMesh, "bul mesh");
	dumpMaterialBoneGroups(mekMesh, "mektoub mesh");
	dumpMaterialComponents(mekMesh, "mektoub mesh");
	dumpMaterialComponents(bulMesh, "bul mesh");
	checkDuplicateNames(bulInfo.BoneNames, "bul mesh bone names");
	checkDuplicateNames(mekInfo.BoneNames, "mektoub mesh bone names");
	checkDuplicateMatrixIds(bulMesh, "bul mesh");
	checkDuplicateMatrixIds(mekMesh, "mektoub mesh");

	printf("\n--- bul mesh: vertices per bone ---\n");
	for (uint i = 0; i < bulInfo.BoneNames.size(); ++i)
		printf("%3u  %-24s %u\n", i, bulInfo.BoneNames[i].c_str(), bulInfo.VertsPerBone[i]);

	printf("\n--- mektoub mesh: vertices per bone ---\n");
	for (uint i = 0; i < mekInfo.BoneNames.size(); ++i)
		printf("%3u  %-24s %u\n", i, mekInfo.BoneNames[i].c_str(), mekInfo.VertsPerBone[i]);

	// saddle subset: vertices primary-weighted to bones absent from the bul skeleton
	std::set<std::string> bulBoneNameSet;
	for (uint i = 0; i < bulBones.size(); ++i) bulBoneNameSet.insert(bulBones[i].Name);
	CAABBox subsetBox;
	bool hasSubset = subsetBBox(mekMesh, bulBoneNameSet, subsetBox);
	printf("\n--- mektoub mesh: bbox of vertices primary-weighted to non-bul bones (saddle subset) ---\n");
	if (!hasSubset)
		printf("(empty)\n");
	else
		printf("min %.3f %.3f %.3f  max %.3f %.3f %.3f  size %.3f x %.3f x %.3f\n",
               subsetBox.getMin().x, subsetBox.getMin().y, subsetBox.getMin().z,
               subsetBox.getMax().x, subsetBox.getMax().y, subsetBox.getMax().z,
               subsetBox.getHalfSize().x * 2.f, subsetBox.getHalfSize().y * 2.f, subsetBox.getHalfSize().z * 2.f);

	// ---- merge-critical analysis: saddle chain, T at the attach bone, saddle vertices ----
	// mektoub-only bones; the ride kit = the ones without a "Bip01" prefix (selle, stick_1)
	std::vector<std::string> mekOnlyBones;
	std::set<std::string> saddleBones;
	for (uint i = 0; i < mekBones.size(); ++i)
	{
		if (bulBoneId.count(mekBones[i].Name) != 0)
			continue;
		mekOnlyBones.push_back(mekBones[i].Name);
		if (mekBones[i].Name.compare(0, 6, "Bip01") != 0)
			saddleBones.insert(mekBones[i].Name);
	}
	printf("\n=== merge-critical analysis ===\n");
	printf("mektoub-only bones (%zu):", mekOnlyBones.size());
	for (uint i = 0; i < mekOnlyBones.size(); ++i)
		printf(" %s", mekOnlyBones[i].c_str());
	printf("\nsaddle bones (mek-only, non-Bip01):");
	for (std::set<std::string>::const_iterator it = saddleBones.begin(); it != saddleBones.end(); ++it)
		printf(" %s", it->c_str());
	printf("\n");

	if (saddleBones.empty())
	{
		fprintf(stderr, "no saddle bones found in the mektoub skeleton\n");
		return 1;
	}

	// topmost saddle bone (smallest depth) and its father = the merge anchor pair
	sint32 topSaddle = -1;
	sint32 topDepth = 1 << 30;
	for (uint i = 0; i < mekBones.size(); ++i)
	{
		if (saddleBones.count(mekBones[i].Name) == 0)
			continue;
		sint32 d = boneDepth(mekBones, (sint32)i);
		if (d < topDepth)
		{
			topDepth = d;
			topSaddle = (sint32)i;
		}
	}
	sint32 attachMek = mekBones[topSaddle].FatherId;
	std::string attachName = (attachMek >= 0 && (uint)attachMek < mekBones.size()) ? mekBones[attachMek].Name : std::string();
	printf("topmost saddle bone: '%s' (mek#%d, depth %d), father '%s'\n",
           mekBones[topSaddle].Name.c_str(), topSaddle, topDepth, attachName.c_str());
	std::map<std::string, sint32>::const_iterator attachIt = bulBoneId.find(attachName);
	if (attachIt == bulBoneId.end())
	{
		fprintf(stderr, "attach bone '%s' not in the bul skeleton - cannot anchor the merge\n", attachName.c_str());
		return 1;
	}
	sint32 attachBul = attachIt->second;

	CMatrix T2 = bulWorld[attachBul];
	CMatrix invAttachMek = mekWorld[attachMek];
	invAttachMek.invert();
	T2 *= invAttachMek;
	printf("T_attach = W_bul('%s') * inv(W_mek('%s')):\n", attachName.c_str(), attachName.c_str());
	printf("pos:    %.4f %.4f %.4f\n", T2.getPos().x, T2.getPos().y, T2.getPos().z);
	CVector ti2, tj2, tk2;
	T2.getRot(ti2, tj2, tk2);
	printf("scale:  %.4f %.4f %.4f\n", ti2.norm(), tj2.norm(), tk2.norm());
	CQuat tq2 = T2.getRot();
	printf("rotQ:   %.4f %.4f %.4f %.4f\n", tq2.x, tq2.y, tq2.z, tq2.w);

	// saddle vertices = any weight > 0 on a saddle bone; positions transformed by T_attach
	const std::vector<std::string> &mekBoneNames = mekMesh->getMeshGeom().getBonesName();
	std::vector<CMesh::CSkinWeight> mekSkin;
	mekMesh->getMeshGeom().getSkinWeights(mekSkin);
	CVertexBuffer vbMek;
	mekMesh->getVertexBuffer(vbMek);
	CVertexBufferReadWrite vbaMek;
	vbMek.lock(vbaMek);
	uint numVMek = vbMek.getNumVertices();

	std::vector<sint32> saddleVerts;
	std::map<std::string, std::pair<float, uint> > saddleHist;   // saddle bone -> (total weight, hits)
	std::map<std::string, std::pair<float, uint> > secondaryHist; // other bone -> (total weight, hits)
	CVector smin(1e30f, 1e30f, 1e30f), smax(-1e30f, -1e30f, -1e30f);
	CVector tmin(1e30f, 1e30f, 1e30f), tmax(-1e30f, -1e30f, -1e30f);
	bool anySaddle = false;
	for (uint v = 0; v < numVMek && v < mekSkin.size(); ++v)
	{
		bool onSaddle = false;
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
				continue;
			const std::string &bn = mekBoneNames[mekSkin[v].MatrixId[j]];
			std::map<std::string, std::pair<float, uint> > &hist = saddleBones.count(bn) != 0 ? saddleHist : secondaryHist;
			hist[bn].first += mekSkin[v].Weights[j];
			++hist[bn].second;
			if (saddleBones.count(bn) != 0)
				onSaddle = true;
		}
		if (!onSaddle)
			continue;
		saddleVerts.push_back((sint32)v);
		const CVector *pos = vbaMek.getVertexCoordPointer(v);
		if (pos == nullptr)
			continue;
		smin.x = std::min(smin.x, pos->x); smin.y = std::min(smin.y, pos->y); smin.z = std::min(smin.z, pos->z);
		smax.x = std::max(smax.x, pos->x); smax.y = std::max(smax.y, pos->y); smax.z = std::max(smax.z, pos->z);
		CVector tp = T2.mulPoint(*pos);
		tmin.x = std::min(tmin.x, tp.x); tmin.y = std::min(tmin.y, tp.y); tmin.z = std::min(tmin.z, tp.z);
		tmax.x = std::max(tmax.x, tp.x); tmax.y = std::max(tmax.y, tp.y); tmax.z = std::max(tmax.z, tp.z);
		anySaddle = true;
	}

	printf("\nsaddle vertices (any weight on a saddle bone): %zu\n", saddleVerts.size());
	if (anySaddle)
	{
		printf("bbox mek space: min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
               smin.x, smin.y, smin.z, smax.x, smax.y, smax.z);
		printf("bbox after T:   min %.3f %.3f %.3f  max %.3f %.3f %.3f\n",
               tmin.x, tmin.y, tmin.z, tmax.x, tmax.y, tmax.z);
	}
	printf("weights on saddle bones:\n");
	for (std::map<std::string, std::pair<float, uint> >::const_iterator it = saddleHist.begin(); it != saddleHist.end(); ++it)
		printf("  %-24s total=%.3f hits=%u\n", it->first.c_str(), it->second.first, it->second.second);
	printf("secondary weights of saddle vertices on other bones:\n");
	for (std::map<std::string, std::pair<float, uint> >::const_iterator it = secondaryHist.begin(); it != secondaryHist.end(); ++it)
		printf("  %-24s total=%.3f hits=%u\n", it->first.c_str(), it->second.first, it->second.second);

	// blind placement check: bul body top z under the (transformed) saddle footprint
	if (anySaddle)
	{
		CVertexBuffer vbBul;
		bulMesh->getVertexBuffer(vbBul);
		CVertexBufferReadWrite vbaBul;
		vbBul.lock(vbaBul);
		float topZ = -1e30f;
		uint inFootprint = 0;
		for (uint v = 0; v < vbBul.getNumVertices(); ++v)
		{
			const CVector *p = vbaBul.getVertexCoordPointer(v);
			if (p == nullptr)
				continue;
			if (p->x < tmin.x || p->x > tmax.x || p->y < tmin.y || p->y > tmax.y)
				continue;
			++inFootprint;
			if (p->z > topZ)
				topZ = p->z;
		}
		printf("bul body top z under saddle footprint: %.3f (%u verts); saddle(after T) z: [%.3f, %.3f]\n",
               topZ, inFootprint, tmin.z, tmax.z);
		if (inFootprint == 0)
			printf("WARNING: no bul body vertices under the saddle footprint - placement is blind/unverified\n");
		else if (tmin.z > topZ + 0.05f)
			printf("WARNING: saddle floats %.3f above the bul back\n", tmin.z - topZ);
		else if (tmax.z < topZ - 0.05f)
			printf("WARNING: saddle fully below the bul back top (sunk in?)\n");
		else
			printf("placement plausible: saddle straddles the bul back top (blind check only)\n");
	}

	// ---- strict saddle geometry: vertices weighted to 'selle'/'stick_1' only ----
	// (the broad mek-only-bone filter above proved too wide: it catches body bones like Spine2/toes)
	const std::set<std::string> strictSaddle = {"selle", "stick_1"};
	printf("\n--- strict saddle vertices (any weight on selle/stick_1) ---\n");
	uint strictCount = 0;
	for (uint v = 0; v < numVMek && v < mekSkin.size(); ++v)
	{
		float saddleW = 0.f;
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
				continue;
			if (strictSaddle.count(mekBoneNames[mekSkin[v].MatrixId[j]]) != 0)
				saddleW += mekSkin[v].Weights[j];
		}
		if (saddleW <= 0.f)
			continue;
		++strictCount;
		if (strictCount > 60) // cap the dump
			continue;
		const CVector *pos = vbaMek.getVertexCoordPointer(v);
		printf("v%u pos(%.3f %.3f %.3f) saddleW=%.3f slots:", v,
               pos ? pos->x : 0.f, pos ? pos->y : 0.f, pos ? pos->z : 0.f, saddleW);
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
				continue;
			printf(" %s=%.3f", mekBoneNames[mekSkin[v].MatrixId[j]].c_str(), mekSkin[v].Weights[j]);
		}
		printf("\n");
	}
	printf("strict saddle vertex count: %u\n", strictCount);

	// ---- face census: which finest-LOD triangles live (fully/partly) in the saddle set ----
	std::set<uint> saddleSet;
	for (uint v = 0; v < numVMek && v < mekSkin.size(); ++v)
		for (uint j = 0; j < NL3D_MESH_SKINNING_MAX_MATRIX; ++j)
		{
			if (mekSkin[v].Weights[j] <= 0.f || mekSkin[v].MatrixId[j] >= mekBoneNames.size())
				continue;
			if (strictSaddle.count(mekBoneNames[mekSkin[v].MatrixId[j]]) != 0)
				saddleSet.insert(v);
		}
	printf("\n--- mektoub finest-LOD face census (saddle set = %zu verts) ---\n", saddleSet.size());
	{
		const uint finestLod = mekMesh->getNbLod() - 1;
		std::map<uint, std::pair<uint, uint> > perMat; // material -> (allIn, someIn)
		for (uint p = 0; p < mekMesh->getNbRdrPass(finestLod); ++p)
		{
			uint mat = mekMesh->getRdrPassMaterial(finestLod, p);
			CIndexBuffer block;
			mekMesh->getRdrPassPrimitiveBlock(finestLod, p, block);
			uint n = block.getNumIndexes();
			CIndexBufferRead ro;
			block.lock(ro);
			bool i16 = block.getFormat() == CIndexBuffer::Indices16;
			for (uint i = 0; i + 2 < n; i += 3)
			{
				uint a = i16 ? *(const uint16 *)ro.getPtr(i) : *(const uint32 *)ro.getPtr(i);
				uint b = i16 ? *(const uint16 *)ro.getPtr(i + 1) : *(const uint32 *)ro.getPtr(i + 1);
				uint c = i16 ? *(const uint16 *)ro.getPtr(i + 2) : *(const uint32 *)ro.getPtr(i + 2);
				uint inSet = (saddleSet.count(a) != 0) + (saddleSet.count(b) != 0) + (saddleSet.count(c) != 0);
				if (inSet == 0)
					continue;
				perMat[mat].second += 1; // some
				if (inSet == 3)
					perMat[mat].first += 1; // all
			}
			ro.unlock();
		}
		for (std::map<uint, std::pair<uint, uint> >::const_iterator it = perMat.begin(); it != perMat.end(); ++it)
			printf("  mat %u: tris all-in=%u some-in=%u\n", it->first, it->second.first, it->second.second);
	}

	printf("\nmerge: not implemented yet (measurement mode)\n");
	return 0;
}

// ***************************************************************************

int main(int argc, const char **argv)
{
	// same init path as shape2obj: context + 3d class registry (CShapeStream deserialization needs it)
	if (!NLMISC::INelContext::isContextInitialised())
		new NLMISC::CApplicationContext();
	registerSerial3d();
	CScene::registerBasics();
	if (argc < 2)
	{
		printf("usage: saddle_merge <measure|binddiag|merge> ...\n"
			   "  saddle_merge measure   <bul.skel> <bul.shape> <mek.skel> <mek.shape>\n"
			   "  saddle_merge binddiag <bul.skel> <mek.skel>\n"
			   "  saddle_merge merge    <bul.skel> <bul.shape> <mek.skel> <mek.shape> <out.skel> <out.shape>\n");
		return 2;
	}
	std::string mode = argv[1];
	if (mode == "measure")
	{
		if (argc != 6)
		{
			printf("usage: saddle_merge measure <bul.skel> <bul.shape> <mek.skel> <mek.shape>\n");
			return 2;
		}
		return doMeasure(argv[2], argv[3], argv[4], argv[5]);
	}
	if (mode == "binddiag")
	{
		if (argc != 4)
		{
			printf("usage: saddle_merge binddiag <bul.skel> <mek.skel>\n");
			return 2;
		}
		return doBindDiag(argv[2], argv[3]);
	}
	if (mode == "merge")
	{
		if (argc != 8)
		{
			printf("usage: saddle_merge merge <bul.skel> <bul.shape> <mek.skel> <mek.shape> <out.skel> <out.shape>\n");
			return 2;
		}
		return doMerge(argv[2], argv[3], argv[4], argv[5], argv[6], argv[7]);
	}
	printf("unknown mode '%s'\n", mode.c_str());
	return 2;
}

/* end of file */