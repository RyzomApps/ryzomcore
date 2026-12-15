// Ryzom - MMORPG Framework <http://dev.ryzom.com/projects/ryzom/>
// Copyright (C) 2010  Winch Gate Property Limited
//
// This source file has been modified by the following contributors:
// Copyright (C) 2013  Laszlo KIS-ADAM (dfighter) <dfighter1985@gmail.com>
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



#ifndef RZ_CTRL_BUTTON_H
#define RZ_CTRL_BUTTON_H

#include "nel/gui/ctrl_base_button.h"
#include "nel/gui/view_renderer.h"

namespace NLGUI
{
	class CEventDescriptor;

	/**
	 * <Class description>
	 * \author Nicolas Brigand
	 * \author Nevrax France
	 * \date 2002
	 */
	class CCtrlButton : public CCtrlBaseButton
	{
	public:
        DECLARE_UI_CLASS( CCtrlButton )

		/// Constructor
		CCtrlButton(const TCtorParam &param) : CCtrlBaseButton(param), _ColorFocus(0, 0, 0, 0)
		{
			_Scale = false;
			_Align = 0;
		}

		void setAlignFromString( const std::string &s );

		std::string getProperty( const std::string &name ) const NL_OVERRIDE;
		void setProperty( const std::string &name, const std::string &value ) NL_OVERRIDE;
		xmlNodePtr serialize( xmlNodePtr parentNode, const char *type ) const NL_OVERRIDE;

		// Init part
		virtual bool parse (xmlNodePtr cur, CInterfaceGroup * parentGroup) NL_OVERRIDE;

		virtual void updateCoords() NL_OVERRIDE;

		virtual uint32 getMemory() NL_OVERRIDE { return (uint32)(sizeof(*this)+_Id.size()); }

		virtual bool getMouseOverShape(std::string &/* texName */, uint8 &/* rot */, NLMISC::CRGBA &/* col */) NL_OVERRIDE;

		// Display part
		virtual void draw() NL_OVERRIDE;

		void setColorFocus(NLMISC::CRGBA col) { _ColorFocus = col; }
		NLMISC::CRGBA getColorFocus() const { return _ColorFocus; }
		std::string getColorFocusAsString() const
		{
			return NLMISC::toString(_ColorFocus.R) + " " + NLMISC::toString(_ColorFocus.G) + " " +
				NLMISC::toString(_ColorFocus.B) + " " + NLMISC::toString(_ColorFocus.A);
		}
		void setColorFocusAsString(const std::string &col) { _ColorFocus = convertColor(col.c_str()); }

		void setTexture (const std::string&name);
		void setTexturePushed (const std::string&name);
		void setTextureOver (const std::string&name);

		void fitTexture();

		std::string getTexture () const;
		std::string getTexturePushed () const;
		std::string getTextureOver() const;

		bool isTextureValid() const { return _TextureIdNormal != -1; }

		// test if the texture must scale
		bool  getScale() const { return _Scale; }
		void  setScale(bool scale) { _Scale = scale; }


		/// \from CInterfaceElement
		sint32	getMaxUsedW() const NL_OVERRIDE;
		sint32	getMinUsedW() const NL_OVERRIDE;

		REFLECT_EXPORT_START(CCtrlButton, CCtrlBaseButton)
			REFLECT_STRING("texture", getTexture, setTexture);
			REFLECT_STRING("texture_pushed", getTexturePushed, setTexturePushed);
			REFLECT_STRING("texture_over", getTextureOver, setTextureOver);
			REFLECT_STRING("col_focus", getColorFocusAsString, setColorFocusAsString);
			REFLECT_RGBA("col_focus_rgba", getColorFocus, setColorFocus);
			REFLECT_BOOL("scale", getScale, setScale);
		REFLECT_EXPORT_END

	protected:

		CViewRenderer::CTextureId	_TextureIdNormal;
		CViewRenderer::CTextureId	_TextureIdPushed;
		CViewRenderer::CTextureId	_TextureIdOver;

	private:

		NLMISC::CRGBA	_ColorFocus;
		bool	_Scale;
		sint32	_Align;		/// 1st bit - Left/Right (0/1) 2nd bit - Bottom/Top (0/1)
	};

}

#endif // RZ_CTRL_BUTTON_H

/* End of ctrl_button.h */
