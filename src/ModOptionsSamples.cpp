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

#include "ModOptionsSamples.h"

#include <stdio.h>

#include <initializer_list>
#include <string>

namespace optionsapi
{
	//// Constants

	namespace
	{
		// Enough made-up mods for the list's 20 rows to scroll
		constexpr int FILLER_MOD_COUNT = 24;
	}

	//// Private Functions

	namespace
	{
		/** A setting with its value at its default. */
		PageSetting MakeSetting(SettingKind kind, char const* id, char const* label, char const* defaultValue)
		{
			PageSetting setting;
			setting.kind = kind;
			setting.id = id;
			setting.label = label;
			setting.defaultValue = defaultValue;
			setting.openedValue = defaultValue;
			setting.value = defaultValue;
			return setting;
		}

		PageSetting MakeHeading(char const* label)
		{
			return MakeSetting(SettingKind::Heading, "", label, "");
		}

		PageSetting MakeNote(char const* text)
		{
			return MakeSetting(SettingKind::Note, "", text, "");
		}

		PageSetting MakeChoice(char const* id, char const* label, char const* defaultValue, ChoiceStyle style, std::initializer_list<ChoiceItem> items)
		{
			PageSetting setting = MakeSetting(SettingKind::Choice, id, label, defaultValue);
			setting.choiceStyle = style;
			setting.items = items;
			return setting;
		}

		/** A number, its range and step given as the ini writes them, scaled by its places. */
		PageSetting MakeNumber(char const* id, char const* label, char const* defaultValue, int64_t minimum, int64_t maximum, int64_t step, uint32_t decimals, NumberStyle style)
		{
			PageSetting setting = MakeSetting(SettingKind::Number, id, label, defaultValue);
			setting.minimum = minimum;
			setting.maximum = maximum;
			setting.step = step;
			setting.decimals = decimals;
			setting.numberStyle = style;
			return setting;
		}

		/** The page with every kind of setting, long enough to scroll. */
		ModPage MakeEveryKindPage(void)
		{
			ModPage page;
			page.name = "Every Kind of Setting";
			page.facts = "1.0.0.0, a sample";
			page.description = "A made-up mod with one of every control a mod can add. Nothing on this page is saved.";

			page.settings.push_back(MakeHeading("Switches"));
			page.settings.push_back(MakeNote("These settings are made up. They show every control a mod can add to this window, and nothing here is saved anywhere."));

			PageSetting sounds = MakeSetting(SettingKind::Checkbox, "QuerySounds", "Play query sounds", "true");
			sounds.description = "Plays the building's sound when you query it.";
			sounds.isNextStart = false;
			page.settings.push_back(sounds);

			PageSetting fastSave = MakeSetting(SettingKind::Checkbox, "FastSave", "Fast save", "false");
			fastSave.description = "Saves without updating the region view's picture of the city, which is quicker. This description is long on purpose, so it shows how the box below the settings wraps a text over several lines and cuts it short, with an ellipsis, when it would run past the box's last line, while the lines saying when the change takes effect and where it is saved always stay in view.";
			fastSave.indent = 1;
			page.settings.push_back(fastSave);

			page.settings.push_back(MakeHeading("Choices"));
			page.settings.push_back(MakeChoice("Theme", "Theme", "dark", ChoiceStyle::Automatic, { { "dark", "Dark" }, { "light", "Light" }, { "classic", "Classic" } }));
			page.settings.push_back(MakeChoice("Font", "Font", "arta", ChoiceStyle::Automatic, { { "arta", "Arta" }, { "stoclet", "Stoclet" }, { "proggy", "Proggy Vector" }, { "segoe", "Segoe UI" }, { "consolas", "Consolas" }, { "verdana", "Verdana" } }));

			page.settings.push_back(MakeHeading("Numbers"));

			PageSetting interval = MakeNumber("IntervalInMinutes", "Save every", "15", 1, 120, 1, 0, NumberStyle::Slider);
			interval.unit = "minutes";
			page.settings.push_back(interval);

			page.settings.push_back(MakeNumber("UIScale", "Panel scale", "1.00", 50, 300, 5, 2, NumberStyle::Slider));

			PageSetting budget = MakeNumber("MonthlyBudget", "Monthly budget", "1000", 0, 2000000000, 1000, 0, NumberStyle::Field);
			budget.unit = "a month";
			page.settings.push_back(budget);

			PageSetting frameRate = MakeNumber("MaxFPS", "Frame rate limit", "screen", 10, 1000, 1, 0, NumberStyle::Field);
			frameRate.items = { { "screen", "Twice the refresh rate" }, { "off", "No limit" } };
			page.settings.push_back(frameRate);

			page.settings.push_back(MakeHeading("Text and lists"));
			page.settings.push_back(MakeSetting(SettingKind::Text, "RegionName", "Region name", "New Region"));
			page.settings.push_back(MakeSetting(SettingKind::Checkbox, "LongLabel", "A setting whose label is far too long to fit beside its control", "false"));

			PageSetting zones = MakeSetting(SettingKind::Flags, "AbandonedZones", "Demolish abandoned", "Residential,Commercial,Industrial");
			zones.items = { { "Residential", "Residential" }, { "Commercial", "Commercial" }, { "Industrial", "Industrial" }, { "Agriculture", "Farm fields" }, { "KickOut", "" } };
			page.settings.push_back(zones);

			return page;
		}

		/** SC4 Options API's own page, with its one setting. */
		ModPage MakeOptionsApiPage(void)
		{
			ModPage page;
			page.name = "Options API";
			page.facts = "SC4 Options API";
			page.description = "SC4 Options API's own settings, from SC4OptionsAPI.ini.";
			page.settings.push_back(MakeHeading("Logging"));
			page.settings.push_back(MakeChoice("LogLevel", "Log detail", "info", ChoiceStyle::Dropdown, { { "debug", "Everything (for bug reports)" }, { "info", "Normal" }, { "warn", "Warnings" }, { "error", "Errors" }, { "off", "Off" } }));
			return page;
		}

		/** One of the made-up mods that fill the list, with a small page of its own. */
		ModEntry MakeFillerMod(int number)
		{
			char name[32];
			snprintf(name, sizeof(name), "Sample Mod %02d", number);

			ModEntry entry;
			entry.name = name;
			entry.page.name = name;
			entry.page.facts = "1.0.0.0, a sample";
			entry.page.description = "A made-up mod that fills the list.";
			entry.page.settings.push_back(MakeHeading("Settings"));
			entry.page.settings.push_back(MakeSetting(SettingKind::Checkbox, "Enabled", "Do its thing", "true"));

			// Some are off, to show the grey names, and one has a problem, to show the red
			entry.isOn = number % 5 != 0;
			entry.wasOnWhenOpened = entry.isOn;
			entry.mark = (number == 7) ? ModMark::Red : (entry.isOn ? ModMark::Normal : ModMark::Grey);
			return entry;
		}
	}

	//// Public API

	std::vector<ModEntry> MakeSampleMods(void)
	{
		std::vector<ModEntry> mods;

		ModEntry optionsApi;
		optionsApi.name = "Options API";
		optionsApi.hasSwitch = false;
		optionsApi.page = MakeOptionsApiPage();
		mods.push_back(optionsApi);

		ModEntry everyKind;
		everyKind.name = "Every Kind of Setting";
		everyKind.page = MakeEveryKindPage();
		mods.push_back(everyKind);

		// A name too long for the list, which it shortens
		ModEntry longName = MakeFillerMod(0);
		longName.name = "A Sample Mod With a Name Far Too Long for the List";
		longName.page.name = longName.name;
		mods.push_back(longName);

		for (int number = 1; number <= FILLER_MOD_COUNT; ++number)
		{
			mods.push_back(MakeFillerMod(number));
		}

		return mods;
	}
}
