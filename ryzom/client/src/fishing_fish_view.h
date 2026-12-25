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

#ifndef NL_FISHING_FISH_VIEW_H
#define NL_FISHING_FISH_VIEW_H

#include "nel/misc/types_nl.h"
#include "nel/misc/rgba.h"
#include "nel/misc/triangle.h"
#include "nel/gui/view_base.h"

namespace NLGUI
{
	/**
	 * FI-74: the fish marker of the fishing fight window (fishing_drill.xml), the silhouette of
	 * the owner design projects/fishing/design/Fishing Fight Window.svg drawn as flat triangles.
	 * There is no fish art for it and the marker has to read on top of the green safe band, so it
	 * carries the design fill, the dark edge of the design and its eye. The view draws inside its
	 * own rect: the rect is the silhouette, the dark edge sits inside its outline.
	 * CFishingPresentation moves it along the tension bar (setXAndInvalidateCoords) and turns it
	 * with setMirror when the fish runs rod side. Registered as the view type "fishing_fish"
	 * (CInterfaceParser::parseView).
	 */
	class CFishingFishView : public CViewBase
	{
	public:
		DECLARE_UI_CLASS(CFishingFishView)

		CFishingFishView(const TCtorParam &param);

		/// from CInterfaceElement: reads color and outline in the house "r g b a" form
		virtual bool parse(xmlNodePtr cur, CInterfaceGroup *parentGroup) NL_OVERRIDE;

		/// from CInterfaceElement: coords changed, the silhouette has to be rebuilt
		virtual void updateCoords() NL_OVERRIDE;

		/// from CViewBase: draw the silhouette into the current clip window
		virtual void draw() NL_OVERRIDE;

		/// body fill of the design
		void setFillColor(NLMISC::CRGBA col) { _FillColor = col; }
		NLMISC::CRGBA getFillColor() const { return _FillColor; }

		/// dark edge and eye of the design
		void setOutlineColor(NLMISC::CRGBA col) { _OutlineColor = col; }
		NLMISC::CRGBA getOutlineColor() const { return _OutlineColor; }

		/// true draws the fish head left (running rod side), false head right (sea side)
		void setMirror(bool mirror)
		{
			if (mirror == _Mirror)
				return;
			_Mirror = mirror;
			_GeometryDirty = true;
		}
		bool getMirror() const { return _Mirror; }

		/// from CViewBase
		virtual sint32 getAlpha() const NL_OVERRIDE { return (sint32)_FillColor.A; }
		virtual void setAlpha(sint32 alpha) NL_OVERRIDE;

		virtual uint32 getMemory() NL_OVERRIDE { return (uint32)(sizeof(*this) + _Id.size()); }

	private:
		/// rebuild the triangles for the current rect and mirror state
		void buildGeometry();

		NLMISC::CRGBA _FillColor;
		NLMISC::CRGBA _OutlineColor;
		bool _Mirror;
		bool _GeometryDirty;

		std::vector<NLMISC::CTriangle> _OutlineTris; // full silhouette, drawn first
		std::vector<NLMISC::CTriangle> _FillTris;    // silhouette inset by the edge width
		std::vector<NLMISC::CTriangle> _EyeTris;     // the eye dot of the design
	};
}

#endif // NL_FISHING_FISH_VIEW_H
