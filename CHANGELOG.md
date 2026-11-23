# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- A DLL plugin that loads into SimCity 4 and writes `SC4OptionsAPI.log` beside itself
- Graphics settings built into the plugin: `Graphics Rules.sgr` and `Video Cards.sgr` are no longer read, so stock, edited or missing files make no difference
- Every Low, Medium and High level keeps the stock file's values, and a first start picks High and on everywhere
- A new Graphic Options window, with sliders for Visual Effects, # of Cars/Sims, Shadows, Building Draw Speed, Texture Quality and City Detail and the stock checkboxes
- Sliders have steps between Low, Medium and High, saved in `SC4OptionsAPI Preferences.ini` beside `SimCity 4.cfg`, which keeps the nearest stock level
- The log lists the game's video preferences, and with `LogLevel=debug` every graphics setting and each level the game applies
