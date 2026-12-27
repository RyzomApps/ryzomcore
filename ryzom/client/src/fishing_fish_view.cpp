// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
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

#include "stdpch.h"
#include "fishing_fish_view.h"

#include "nel/gui/interface_group.h"
#include "nel/gui/view_renderer.h"
#include "nel/gui/widget_manager.h"
#include "nel/misc/geom_ext.h"
#include "nel/misc/xml_auto_ptr.h"

using namespace NLMISC;
using namespace NLGUI;

NLMISC_REGISTER_OBJECT(CViewBase, CFishingFishView, std::string, "fishing_fish");

namespace {

// The silhouette of the design fish, projects/fishing/design/Fishing Fight Window.svg, measured
// in the pixel space the design draws it in (its paths at the design scale 1.5): the body path
//   M -6 0 C -3 -4, 3 -4, 6 0 C 3 4, -3 4, -6 0 Z   sampled at t = 0, 1/4, 1/2, 3/4, 1,
// the tail path
//   M -6 0 L -9 -3 L -9 3 Z,
// and the eye circle cx 3 cy -1 r 0.9. Bounding box 22.5 x 9 px, origin bottom left, y up (the UI
// draws with y up). The snout is on the right, the sea side of the tension bar, the tail on the
// left; the tail shares its inner vertex with the rear of the body, exactly like the two design
// paths, so the dark edge shows between them.
const float DesignBody[][2] = {
	{ 22.5f, 4.5f },     // snout
	{ 18.421875f, 7.875f },
	{ 13.5f, 9.0f },     // mid top
	{ 8.578125f, 7.875f },
	{ 4.5f, 4.5f },      // rear of the body, shared with the tail
	{ 8.578125f, 1.125f },
	{ 13.5f, 0.0f },     // mid bottom
	{ 18.421875f, 1.125f }
};
const float DesignTail[][2] = {
	{ 4.5f, 4.5f },      // inner vertex
	{ 0.0f, 9.0f },      // upper tail corner
	{ 0.0f, 0.0f }       // lower tail corner
};
const float DesignEyeX = 18.0f;
const float DesignEyeY = 6.0f;
const float DesignEyeRadius = 1.35f;
const float DesignWidth = 22.5f;
const float DesignHeight = 9.0f;

// Width of the dark edge of the design (its 0.6 px stroke reads as 1 px at this size).
const float EdgeWidth = 1.0f;

// One design point in the rect of the view. The rect is the silhouette: the design shape is
// stretched over it, x mirrored on request. CVector because the renderer triangles carry one
// (the quad draw path projects x and y from UI screen space into the world-space pass).
CVector rectPoint(float x, float y, bool mirror, sint32 rx, sint32 ry, sint32 rw, sint32 rh)
{
	float nx = x / DesignWidth;
	if (mirror)
		nx = 1.f - nx;
	return CVector((float)rx + nx * (float)rw, (float)ry + (y / DesignHeight) * (float)rh, 0.f);
}

// Convex fan of a polygon, the fill of one design path.
void addFan(std::vector<CTriangle> &tris, const CVector *pts, uint numPts)
{
	for (uint i = 1; i + 1 < numPts; ++i)
		tris.push_back(CTriangle(pts[0], pts[i], pts[i + 1]));
}

// Convex fan inset towards the centroid of the polygon: the fill inside the dark edge. Every
// design shape is convex, so a small step from a vertex towards the centroid stays inside it.
void addInsetFan(std::vector<CTriangle> &tris, const CVector *pts, uint numPts, float inset)
{
	CVector center(0.f, 0.f, 0.f);
	for (uint i = 0; i < numPts; ++i)
	{
		center.x += pts[i].x;
		center.y += pts[i].y;
	}
	center.x /= (float)numPts;
	center.y /= (float)numPts;

	std::vector<CVector> inner(numPts);
	for (uint i = 0; i < numPts; ++i)
	{
		CVector dir(pts[i].x - center.x, pts[i].y - center.y, 0.f);
		const float len = dir.norm();
		if (len > 0.f)
		{
			dir.x /= len;
			dir.y /= len;
		}
		inner[i] = CVector(pts[i].x + dir.x * inset, pts[i].y + dir.y * inset, 0.f);
	}
	addFan(tris, &inner[0], numPts);
}

const uint NumBodyPts = sizeof(DesignBody) / sizeof(DesignBody[0]);
const uint NumTailPts = sizeof(DesignTail) / sizeof(DesignTail[0]);

// The renderer's unclipped triangle path stays in screen space, while bitmaps and quads go
// through the world-space pass of in-scene groups. Send every silhouette triangle as a
// degenerate quad (V3 repeats V2) with the blank texture centre, so the marker is transformed
// by the same drawQuad path as the rest of the in-scene panel.
void drawTriangles(CViewRenderer &rVR, sint32 layer, const std::vector<CTriangle> &tris, const CRGBA &col)
{
	const sint32 blankTexture = rVR.getBlankTextureId();
	const CUV blankUV(0.5f, 0.5f);
	for (std::vector<CTriangle>::size_type i = 0; i < tris.size(); ++i)
	{
		CQuadUV quad;
		quad.V0 = tris[i].V0;
		quad.V1 = tris[i].V1;
		quad.V2 = tris[i].V2;
		quad.V3 = tris[i].V2;
		quad.Uv0 = blankUV;
		quad.Uv1 = blankUV;
		quad.Uv2 = blankUV;
		quad.Uv3 = blankUV;
		rVR.drawQuad(layer, quad, blankTexture, col, false);
	}
}

} // namespace

CFishingFishView::CFishingFishView(const TCtorParam &param)
	: CViewBase(param)
{
	// colors of the design: fill #65ff70, edge and eye #0d3a12, both overridable in the template
	_FillColor = CRGBA(101, 255, 112, 255);
	_OutlineColor = CRGBA(13, 58, 18, 255);
	_Mirror = false;
	_GeometryDirty = true;
}

bool CFishingFishView::parse(xmlNodePtr cur, CInterfaceGroup *parentGroup)
{
	if (!CViewBase::parse(cur, parentGroup))
		return false;

	// house color form "r g b a", the same the bitmap and text views take
	CXMLAutoPtr prop((char *)xmlGetProp(cur, (xmlChar *)"color"));
	if (prop)
		_FillColor = convertColor(prop);

	prop = (char *)xmlGetProp(cur, (xmlChar *)"outline");
	if (prop)
		_OutlineColor = convertColor(prop);

	_GeometryDirty = true;
	return true;
}

void CFishingFishView::updateCoords()
{
	CViewBase::updateCoords();
	_GeometryDirty = true;
}

void CFishingFishView::setAlpha(sint32 alpha)
{
	sint32 a = alpha;
	if (a < 0)
		a = 0;
	if (a > 255)
		a = 255;
	_FillColor.A = (uint8)a;
	_OutlineColor.A = (uint8)a;
}

void CFishingFishView::buildGeometry()
{
	_OutlineTris.clear();
	_FillTris.clear();
	_EyeTris.clear();

	// the rect is the silhouette; an empty rect draws nothing
	if (_WReal <= 0 || _HReal <= 0)
		return;

	CVector body[NumBodyPts];
	for (uint i = 0; i < NumBodyPts; ++i)
		body[i] = rectPoint(DesignBody[i][0], DesignBody[i][1], _Mirror, _XReal, _YReal, _WReal, _HReal);
	CVector tail[NumTailPts];
	for (uint i = 0; i < NumTailPts; ++i)
		tail[i] = rectPoint(DesignTail[i][0], DesignTail[i][1], _Mirror, _XReal, _YReal, _WReal, _HReal);

	// the edge is the full shape, the fill is the same shape inset by the edge width
	addFan(_OutlineTris, body, NumBodyPts);
	addFan(_OutlineTris, tail, NumTailPts);
	addInsetFan(_FillTris, body, NumBodyPts, EdgeWidth);
	addInsetFan(_FillTris, tail, NumTailPts, EdgeWidth);

	// the eye of the design, a dot of the edge color inside the body
	const CVector center = rectPoint(DesignEyeX, DesignEyeY, _Mirror, _XReal, _YReal, _WReal, _HReal);
	const float radiusX = DesignEyeRadius / DesignWidth * (float)_WReal;
	const float radiusY = DesignEyeRadius / DesignHeight * (float)_HReal;
	const CVector corners[4] = {
		CVector(center.x, center.y + radiusY, 0.f),
		CVector(center.x + radiusX, center.y, 0.f),
		CVector(center.x, center.y - radiusY, 0.f),
		CVector(center.x - radiusX, center.y, 0.f)
	};
	for (uint i = 0; i < 4; ++i)
		_EyeTris.push_back(CTriangle(center, corners[i], corners[(i + 1) % 4]));

	_GeometryDirty = false;
}

void CFishingFishView::draw()
{
	if (_GeometryDirty)
		buildGeometry();
	if (_OutlineTris.empty())
		return;

	CViewRenderer &rVR = *CViewRenderer::getInstance();

	// the parent group already clipped the window away completely, or the marker left the clip
	// window: nothing to draw. The marker always stays inside its group rect, so no triangle
	// needs clipping; drawQuad still applies the in-scene world-space transformation.
	sint32 cx, cy, cw, ch;
	rVR.getClipWindow(cx, cy, cw, ch);
	if (rVR.isClipWindowEmpty())
		return;
	if (_XReal + _WReal <= cx || _XReal >= cx + cw || _YReal + _HReal <= cy || _YReal >= cy + ch)
		return;

	// global color rule of CViewBitmap and CViewPolygon
	CRGBA fillCol, outlineCol;
	if (getModulateGlobalColor())
	{
		const CRGBA globalCol = CWidgetManager::getInstance()->getGlobalColorForContent();
		fillCol.modulateFromColor(_FillColor, globalCol);
		outlineCol.modulateFromColor(_OutlineColor, globalCol);
	}
	else
	{
		const sint32 globalAlpha = ((sint32)CWidgetManager::getInstance()->getGlobalColorForContent().A + 1);
		fillCol = _FillColor;
		fillCol.A = (uint8)(((sint32)fillCol.A * globalAlpha) >> 8);
		outlineCol = _OutlineColor;
		outlineCol.A = (uint8)(((sint32)outlineCol.A * globalAlpha) >> 8);
	}

	drawTriangles(rVR, _RenderLayer, _OutlineTris, outlineCol);
	drawTriangles(rVR, _RenderLayer, _FillTris, fillCol);
	drawTriangles(rVR, _RenderLayer, _EyeTris, outlineCol);
}
