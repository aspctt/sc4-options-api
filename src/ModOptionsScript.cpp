/*
 * SC4 Options API - modern graphics, play and mod options for SimCity 4
 *
 * Copyright (C) 2026 aspctt
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation, under
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <https://www.gnu.org/licenses/>.
 */

//// Dependencies

#include "ModOptionsScript.h"
#include "Logger.h"
#include "ModOptionsLayout.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include <string>

namespace optionsapi
{
	//// Types

	namespace
	{
		/** A window's area within its parent: left, top, right and bottom. */
		struct Area
		{
			int32_t left;
			int32_t top;
			int32_t right;
			int32_t bottom;
		};

		/** A colour as the script language writes it. */
		struct Colour
		{
			uint32_t red;
			uint32_t green;
			uint32_t blue;
		};

		/** How a text control looks. */
		struct TextStyle
		{
			char const* font;
			Colour colour;
			char const* align;
			bool isWrapped;
		};
	}

	//// Constants

	namespace
	{
		// Room for one control's line. The longest, a text field's, is about 900 bytes.
		constexpr size_t LINE_CAPACITY = 2048;

		// The colours of the game's light panels, as the Play Options window uses them
		constexpr Colour TEXT_COLOUR = { 63, 73, 103 };
		constexpr Colour GREY_COLOUR = { 130, 130, 130 };
		constexpr Colour RED_COLOUR = { 170, 40, 40 };
		constexpr Colour LIST_FILL_COLOUR = { 237, 243, 240 };
		constexpr Colour SELECTION_COLOUR = { 200, 215, 235 };
		constexpr Colour RULE_COLOUR = { 0, 0, 0 };

		constexpr TextStyle BODY_TEXT = { "GenBodyMedium", TEXT_COLOUR, "lefttop", false };
		constexpr TextStyle GREY_TEXT = { "GenBodyMedium", GREY_COLOUR, "lefttop", false };
		constexpr TextStyle RED_TEXT = { "GenBodyMedium", RED_COLOUR, "lefttop", false };
		constexpr TextStyle WRAPPED_TEXT = { "GenBodyMedium", TEXT_COLOUR, "lefttop", true };
		constexpr TextStyle HEADING_TEXT = { "GenSubHeader", TEXT_COLOUR, "lefttop", false };
		constexpr TextStyle FACTS_TEXT = { "GenBodyLight", TEXT_COLOUR, "righttop", false };
		constexpr TextStyle TITLE_TEXT = { "GenHeader", TEXT_COLOUR, "lefttop", false };

		// The game's art: the checkbox drawn for a list's pale fill and for a box, the radio
		// button, the slider, the scrollbar and the number arrows (docs/mod-options.md 7.2)
		constexpr uint32_t LIST_CHECKBOX_IMAGE = 0x14416244;
		constexpr uint32_t BOX_CHECKBOX_IMAGE = 0x14416245;
		constexpr uint32_t RADIO_IMAGE = 0x14416246;

		// Where the window's parts sit within their parents (docs/mod-options.md 7.2)
		constexpr Area PANEL_AREA = { 0, 0, 760, 556 };
		constexpr Area TITLE_AREA = { 12, 7, 748, 33 };
		constexpr Area LIST_BOX_AREA = { 12, 38, 232, 510 };
		constexpr Area LIST_BACKGROUND_AREA = { 6, 6, 214, 466 };
		constexpr Area LIST_SCROLLBAR_AREA = { 196, 8, 212, 464 };
		constexpr Area PAGE_BOX_AREA = { 238, 38, 748, 510 };
		constexpr Area MOD_NAME_AREA = { 10, 6, 330, 26 };
		constexpr Area FACTS_AREA = { FACTS_LEFT, 8, FACTS_LEFT + FACTS_WIDTH, 24 };
		constexpr Area PAGE_NOTICE_AREA = { 10, 28, 500, 46 };
		constexpr Area PAGE_SCROLLBAR_AREA = { 484, 50, 500, 362 };
		constexpr Area RULE_AREA = { 10, 368, 500, 369 };
		constexpr Area DESCRIPTION_AREA = { 10, 374, 500, 466 };
		constexpr Area BUTTON_BAR_AREA = { 12, 516, 748, 546 };

		// The notice box over the middle of the panel, with its pale fill inset as the list's
		// is, and its two buttons side by side under the text (docs/mod-options.md 7.2)
		constexpr Area NOTICE_AREA = { 180, 188, 580, 368 };
		constexpr Area NOTICE_BACKGROUND_AREA = { 6, 6, 394, 174 };
		constexpr Area NOTICE_TEXT_AREA = { NOTICE_TEXT_LEFT, NOTICE_TEXT_TOP, NOTICE_TEXT_RIGHT, NOTICE_TEXT_BOTTOM };
		constexpr Area NOTICE_LEFT_BUTTON_AREA = { 20, 136, 190, 166 };
		constexpr Area NOTICE_RIGHT_BUTTON_AREA = { 210, 136, 380, 166 };
	}

	//// State

	namespace
	{
		// The script, kept for the process: the plugin's script hook holds it by address
		std::string script;
		bool isWritten = false;
	}

	//// Private Functions

	namespace
	{
		/** Appends one formatted line to the script. */
		void AppendLine(char const* format, ...)
		{
			char line[LINE_CAPACITY];

			va_list arguments;
			va_start(arguments, format);
			int const length = vsnprintf(line, sizeof(line), format, arguments);
			va_end(arguments);

			// A line cut short would end the script in the middle of a control, so one that did
			// not fit is left out whole and reported
			if (length < 0 || static_cast<size_t>(length) >= sizeof(line))
			{
				LogError("A line of the Mod Options window's script did not fit in %u bytes.", static_cast<unsigned>(sizeof(line)));
				return;
			}

			script.append(line);
			script.push_back('\n');
		}

		/** The ID attribute for a control, or nothing for 0, as unnamed stock controls have. */
		std::string IdAttribute(uint32_t id)
		{
			if (id == 0)
			{
				return std::string();
			}

			char text[24];
			snprintf(text, sizeof(text), "id=0x%08x ", id);
			return std::string(text);
		}

		char const* YesNo(bool value)
		{
			return value ? "yes" : "no";
		}

		/** A text control, starting empty. With an ID of 0 it gets none, as stock labels have. */
		void AppendText(uint32_t id, Area area, TextStyle const& style, bool isVisible, char const* caption)
		{
			AppendLine(
				"<LEGACY clsid=GZWinText iid=IGZWinText %sarea=(%d,%d,%d,%d) fillcolor=(0,0,0) caption=\"%s\" winflag_visible=%s winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=yes font=%s align=%s notify=no wrapped=%s opaque=no forecolor=(%u,%u,%u) bkgcolor=(0,0,0) gutters=(2,2) textoffsets=(0,0) >",
				IdAttribute(id).c_str(), area.left, area.top, area.right, area.bottom, caption, YesNo(isVisible), style.font, style.align, YesNo(style.isWrapped), style.colour.red, style.colour.green, style.colour.blue);
		}

		/**
		 * A box drawn with the game's panel art, opening its list of children. Its notify flag
		 * passes the mouse wheel on to the panel, where the window's filter catches it
		 * (controls-check.md 12).
		 */
		void OpenBox(uint32_t id, Area area, bool isVisible)
		{
			AppendLine(
				"<LEGACY clsid=GZWinBMP iid=IGZWinBMP id=0x%08x area=(%d,%d,%d,%d) fillcolor=(0,0,0) winflag_visible=%s winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={1abe787d,144161ee} imagerect=(22,35,180,180) notify=yes transparentbkg=no edgeimage=yes >",
				id, area.left, area.top, area.right, area.bottom, YesNo(isVisible));
			AppendLine("<CHILDREN>");
		}

		/** A rectangle filled with one colour and edged with another. */
		void AppendFlatRect(uint32_t id, Area area, Colour fill, Colour edge, bool isVisible)
		{
			AppendLine(
				"<LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect %sarea=(%d,%d,%d,%d) fillcolor=(%u,%u,%u) winflag_visible=%s winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=yes colorleft=(%u,%u,%u) colortop=(%u,%u,%u) colorright=(%u,%u,%u) colorbottom=(%u,%u,%u) style=left style=top style=right style=bottom >",
				IdAttribute(id).c_str(), area.left, area.top, area.right, area.bottom, fill.red, fill.green, fill.blue, YesNo(isVisible), edge.red, edge.green, edge.blue, edge.red, edge.green, edge.blue, edge.red, edge.green, edge.blue, edge.red, edge.green, edge.blue);
		}

		/**
		 * A checkbox or radio button. It cannot take the focus, since a focused button clicks
		 * itself on Enter and Space, and it does not toggle itself: the window shows the value.
		 */
		void AppendCheckbox(uint32_t id, Area area, uint32_t image)
		{
			AppendLine(
				"<LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x%08x area=(%d,%d,%d,%d) fillcolor=(204,204,204) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,%08x} toggle=off triggerondown=off showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=no tips=no tipsdelay=no tipstimeout=no style=radiocheck gutters=(0,0,0,0) tiptext=\"\" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca4d1943,2a5c322b} >",
				id, area.left, area.top, area.right, area.bottom, image);
		}

		/**
		 * An invisible button, as the game covers labels with (233 stock ones): its hover
		 * message fills the description and its click selects a mod.
		 */
		void AppendZone(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x%08x area=(%d,%d,%d,%d) fillcolor=(192,192,192) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no colorfontnormal=(0,0,0) colorfontdisabled=(0,0,0) colorfonthilited=(0,0,0) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=no fill=no autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=label gutters=(0,0,0,0) tiptext=\"\" tipoffsets=(0,0) tipflag=0x01000000 align=center >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/** A dropdown, as the Graphic Options window's screen size list. */
		void AppendDropdown(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinCombo iid=IGZWinCombo id=0x%08x area=(%d,%d,%d,%d) fillcolor=(222,232,227) winflag_visible=no winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no font=GenBodyMedium colorfontnormal=(63,73,103) colorfontdisabled=(150,150,150) colorfonthilited=(255,255,255) highlightcolor=(17,34,102) editable=no outlinecolor=(0,0,0) initselection=-1 combodownarrowrect=(0,0,64,15) combodowncolor=(204,204,204) buttongutter=1 gutters=(3,2) >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/** A slider, as the Graphic Options window's. Its range is set for each setting. */
		void AppendSlider(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinSlider iid=IGZWinSlider id=0x%08x area=(%d,%d,%d,%d) fillcolor=(0,0,0) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,10) direction=horizontal image={46a006b0,46a006a7} initvalue=0 >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/** A one-line text field, as the stock tax window's rate fields, in the panel's colours. */
		void AppendField(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinTextEdit iid=IGZWinTextEdit id=0x%08x area=(%d,%d,%d,%d) fillcolor=(255,255,255) caption=\"\" winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no editable=yes wrapped=no hscrollbar=no vscrollbar=no outline=no opaque=no caretvisible=yes allowinsert=yes allowundo=yes singleline=yes font=GenBodyMedium initvalue=\"\" colorfontnormal=(63,73,103) colorfontdisabled=(150,150,150) colorfonthilited=(63,73,103) colorfontnormalbkg=(255,255,255) colorfontdisabledbkg=(255,255,255) colorfonthilitedbkg=(200,215,235) caretcolor=(0,0,0) highlightcolor=(200,215,235) maxtext=260 gutters=(3,1) overwrite=no insertindex=0 insertpos=(0,0) caretperiod=1000 maxundo=1024 >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/**
		 * The up and down arrows beside a number field, as the stock tax window has them: a
		 * spinner that draws no number of its own. It keeps the focus flag, so a click on it
		 * commits text typed in the field first (controls-check.md, "Missed").
		 */
		void AppendArrows(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinSpinner iid=IGZWinSpinner id=0x%08x area=(%d,%d,%d,%d) fillcolor=(187,187,187) caption=\"\" winflag_visible=no winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,82b99d9d} outline=no fill=no autonumber=no autonumbercomma=no autonumbercurrency=no initvalue=0 minmax=(0,100) stepsize=1 coloroutlinel=(0,0,0) coloroutlinet=(0,0,0) coloroutliner=(0,0,0) coloroutlineb=(0,0,0) digits=no align=right colorfontnormal=(187,187,187) colorfontdisabled=(187,187,187) colorfonthilited=(187,187,187) gutters=(4,1) >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/**
		 * A vertical scrollbar, as the one stock script that has one. It keeps its own buffer,
		 * or the image's magenta shows. Hidden until there is something to scroll.
		 */
		void AppendScrollbar(uint32_t id, Area area)
		{
			AppendLine(
				"<LEGACY clsid=GZWinScrollbar iid=IGZWinScrollbar id=0x%08x area=(%d,%d,%d,%d) fillcolor=(0,0,0) winflag_visible=no winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no minmaxvalue=(0,0) direction=vertical pagesize=0 linesize=0 linepagecount=(32,32) image={46a006b0,46a006a6} initvalue=0 >",
				id, area.left, area.top, area.right, area.bottom);
		}

		/** One of the buttons along the bottom, which cannot take the focus. */
		void AppendButton(uint32_t id, Area area, char const* caption, bool isEnabled)
		{
			AppendLine(
				"<LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x%08x area=(%d,%d,%d,%d) fillcolor=(204,204,204) caption=\"%s\" winflag_visible=yes winflag_enabled=%s winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161eb} font=GenButton colorfontnormal=(63,73,103) colorfontdisabled=(102,102,102) colorfonthilited=(63,73,103) colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off showcaption=yes fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=no tipsdelay=no tipstimeout=no style=standard gutters=(0,0,0,0) tiptext=\"\" tipoffsets=(0,0) tipflag=0x01000000 align=center btnclicksnd={ca47efd9,4a5c31d7} >",
				id, area.left, area.top, area.right, area.bottom, caption, YesNo(isEnabled));
		}

		/** The mod list: its background, the selection bar, the pooled rows and the scrollbar. */
		void AppendList(void)
		{
			OpenBox(MOD_OPTIONS_LIST_BOX_ID, LIST_BOX_AREA, true);
			AppendFlatRect(0, LIST_BACKGROUND_AREA, LIST_FILL_COLOUR, TEXT_COLOUR, true);
			AppendFlatRect(MOD_OPTIONS_LIST_SELECTION_ID, { 8, ListRowTop(0), 194, ListRowTop(0) + LIST_ROW_HEIGHT }, SELECTION_COLOUR, SELECTION_COLOUR, false);

			// The line between mods with settings and those without, one pixel high across the
			// middle of a row, in the text's colour; hidden until the window moves it to its row
			AppendFlatRect(MOD_OPTIONS_LIST_SEPARATOR_ID, { 12, ListRowTop(0) + LIST_ROW_HEIGHT / 2, 190, ListRowTop(0) + LIST_ROW_HEIGHT / 2 + 1 }, TEXT_COLOUR, TEXT_COLOUR, false);

			for (uint32_t row = 0; row < LIST_ROW_COUNT; ++row)
			{
				int32_t const top = ListRowTop(row);
				Area const nameArea = { 30, top + 2, 192, top + 20 };

				AppendCheckbox(ListPartId(row, ListPart::Checkbox), { 10, top + 3, 26, top + 19 }, LIST_CHECKBOX_IMAGE);
				AppendText(ListPartId(row, ListPart::Name), nameArea, BODY_TEXT, false, "");
				AppendText(ListPartId(row, ListPart::GreyName), nameArea, GREY_TEXT, false, "");
				AppendText(ListPartId(row, ListPart::RedName), nameArea, RED_TEXT, false, "");
				AppendZone(ListPartId(row, ListPart::HitZone), { 28, top, 194, top + LIST_ROW_HEIGHT });
			}

			AppendScrollbar(MOD_OPTIONS_LIST_SCROLLBAR_ID, LIST_SCROLLBAR_AREA);
			AppendLine("</CHILDREN>");
		}

		/**
		 * The page: the mod's name and facts, the notice line, the pooled rows with every
		 * control a setting can need, the scrollbar, and the description under a rule.
		 */
		void AppendPage(void)
		{
			OpenBox(MOD_OPTIONS_PAGE_BOX_ID, PAGE_BOX_AREA, true);
			AppendText(MOD_OPTIONS_MOD_NAME_ID, MOD_NAME_AREA, HEADING_TEXT, true, "");
			AppendText(MOD_OPTIONS_FACTS_ID, FACTS_AREA, FACTS_TEXT, true, "");
			AppendText(MOD_OPTIONS_PAGE_NOTICE_ID, PAGE_NOTICE_AREA, BODY_TEXT, true, "");

			for (uint32_t row = 0; row < PAGE_ROW_COUNT; ++row)
			{
				int32_t const top = PageRowTop(row);

				AppendText(PagePartId(row, PagePart::Marker), { 2, top + 3, 10, top + 21 }, BODY_TEXT, false, "");
				AppendText(PagePartId(row, PagePart::Label), { PAGE_LABEL_LEFT, top + 3, PAGE_CONTROL_LEFT - 4, top + 21 }, BODY_TEXT, false, "");
				AppendText(PagePartId(row, PagePart::Heading), { PAGE_LABEL_LEFT, top + 4, PAGE_CONTROL_RIGHT, top + 22 }, HEADING_TEXT, false, "");
				AppendText(PagePartId(row, PagePart::SideText), { PAGE_CONTROL_LEFT + 20, top + 3, PAGE_CONTROL_RIGHT, top + 21 }, BODY_TEXT, false, "");
				AppendZone(PagePartId(row, PagePart::HoverZone), { 0, top, PAGE_CONTROL_LEFT - 4, top + PAGE_ROW_HEIGHT });
				AppendCheckbox(PagePartId(row, PagePart::Checkbox), { PAGE_CONTROL_LEFT, top + 4, PAGE_CONTROL_LEFT + 16, top + 20 }, BOX_CHECKBOX_IMAGE);
				AppendCheckbox(PagePartId(row, PagePart::Radio), { PAGE_CONTROL_LEFT, top + 4, PAGE_CONTROL_LEFT + 16, top + 20 }, RADIO_IMAGE);
				AppendDropdown(PagePartId(row, PagePart::Dropdown), { PAGE_CONTROL_LEFT, top + 2, PAGE_CONTROL_RIGHT, top + 22 });
				AppendSlider(PagePartId(row, PagePart::Slider), { PAGE_CONTROL_LEFT, top + 3, 382, top + 21 });
				AppendField(PagePartId(row, PagePart::Field), { 388, top + 2, 436, top + 21 });
				AppendArrows(PagePartId(row, PagePart::Arrows), { 439, top + 3, 454, top + 21 });
			}

			AppendScrollbar(MOD_OPTIONS_PAGE_SCROLLBAR_ID, PAGE_SCROLLBAR_AREA);
			AppendFlatRect(0, RULE_AREA, RULE_COLOUR, RULE_COLOUR, true);
			AppendText(MOD_OPTIONS_DESCRIPTION_ID, DESCRIPTION_AREA, WRAPPED_TEXT, true, "");
			AppendText(MOD_OPTIONS_RULER_ID, { DESCRIPTION_AREA.left, DESCRIPTION_AREA.top, DESCRIPTION_AREA.right, DESCRIPTION_AREA.top + 18 }, BODY_TEXT, false, "");
			AppendLine("</CHILDREN>");
		}

		/**
		 * The notice box, hidden until the window shows it: drawn as the list's box is, a pale
		 * fill edged in the text colour on the panel art, with wrapped text and two buttons
		 * that cannot take the focus. Its captions come from the window, as every other text.
		 *
		 * It is the panel's last child. A later child draws over the earlier ones, as the list's
		 * rows draw over its background, and the mouse goes to the first child under the pointer
		 * from the front: ChildAdd puts each new child at the head of the list (0x99E207, through
		 * 0x4B0BE0), and the mouse walks it from the head (0x99D40B). So the box takes the clicks
		 * on its own area, read from the code and not yet seen in game; the window ignores every
		 * other click while it shows, whatever the game does.
		 */
		void AppendNotice(void)
		{
			OpenBox(MOD_OPTIONS_NOTICE_ID, NOTICE_AREA, false);
			AppendFlatRect(0, NOTICE_BACKGROUND_AREA, LIST_FILL_COLOUR, TEXT_COLOUR, true);
			AppendText(MOD_OPTIONS_NOTICE_TEXT_ID, NOTICE_TEXT_AREA, WRAPPED_TEXT, true, "");
			AppendButton(MOD_OPTIONS_NOTICE_LEFT_BUTTON_ID, NOTICE_LEFT_BUTTON_AREA, "", true);
			AppendButton(MOD_OPTIONS_NOTICE_RIGHT_BUTTON_ID, NOTICE_RIGHT_BUTTON_AREA, "", true);
			AppendLine("</CHILDREN>");
		}

		/** Writes the whole script. */
		void WriteScript(void)
		{
			// The root is a backdrop that the window grows to the screen's size, so clicks
			// outside the panel stay in the dialog, and its default keys let Escape close it
			AppendLine("# SC4 Options API: Mod Options, written at start from ModOptionsLayout.h");
			AppendLine(
				"<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x%08x area=(0,0,800,600) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=no winflag_sizeable=yes winflag_sortable=no winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no winflag_ignoremouse=no blttype=tiled userdata=0 moveable=no sizeable=no defaultkeys=yes titlebar=no fill=no outline=no paint=yes sidebar=no gutters=(0,0) >",
				MOD_OPTIONS_ROOT_ID);
			AppendLine("<CHILDREN>");

			// The panel cannot take the focus, so a click on its background leaves it with the
			// root, which answers Enter, Space and Escape itself
			AppendLine(
				"<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x%08x area=(%d,%d,%d,%d) fillcolor=(204,204,204) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=yes winflag_pbuff=no winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no image={46a006b0,144161ee} blttype=edge userdata=0 moveable=yes sizeable=no defaultkeys=no titlebar=no fill=yes outline=no paint=yes sidebar=no gutters=(64,64) >",
				MOD_OPTIONS_PANEL_ID, PANEL_AREA.left, PANEL_AREA.top, PANEL_AREA.right, PANEL_AREA.bottom);
			AppendLine("<CHILDREN>");

			// The title bar
			AppendLine(
				"<LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(%d,%d,%d,%d) fillcolor=(0,0,0) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=no winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=yes image={1abe787d,144161e4} imagerect=(12,12,78,78) notify=no transparentbkg=no edgeimage=yes >",
				TITLE_AREA.left, TITLE_AREA.top, TITLE_AREA.right, TITLE_AREA.bottom);
			AppendLine("<CHILDREN>");
			AppendText(0, { 0, 0, TITLE_AREA.right - TITLE_AREA.left, 27 }, TITLE_TEXT, true, "Mod Options");
			AppendLine("</CHILDREN>");

			AppendList();
			AppendPage();

			// Accept, Cancel and Default Settings
			AppendLine(
				"<LEGACY clsid=GZWinFlatRect iid=IGZWinFlatRect area=(%d,%d,%d,%d) fillcolor=(156,178,194) winflag_visible=yes winflag_enabled=yes winflag_moveable=yes winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=no winflag_mousetrans=no winflag_ignoremouse=no colorleft=(0,0,0) colortop=(0,0,0) colorright=(0,0,0) colorbottom=(0,0,0) style=nofill >",
				BUTTON_BAR_AREA.left, BUTTON_BAR_AREA.top, BUTTON_BAR_AREA.right, BUTTON_BAR_AREA.bottom);
			AppendLine("<CHILDREN>");
			AppendButton(MOD_OPTIONS_ACCEPT_ID, { 0, 0, 240, 30 }, "Accept", true);
			AppendButton(MOD_OPTIONS_CANCEL_ID, { 248, 0, 488, 30 }, "Cancel", true);
			AppendButton(MOD_OPTIONS_DEFAULT_SETTINGS_ID, { 496, 0, 736, 30 }, "Default Settings", true);
			AppendLine("</CHILDREN>");

			// Last, so it lies over everything else in the panel
			AppendNotice();

			AppendLine("</CHILDREN>");
			AppendLine("</CHILDREN>");
		}
	}

	//// Public API

	char const* GetModOptionsScript(void)
	{
		if (!isWritten)
		{
			isWritten = true;
			script.reserve(300000);
			WriteScript();
		}

		return script.c_str();
	}
}
