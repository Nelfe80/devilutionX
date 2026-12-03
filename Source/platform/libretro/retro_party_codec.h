#pragma once

// Pure formats of the NelfePlay party protocol and adventure group bundle.
// No engine dependency: unit-tested on its own (test/nelfeplay).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "platform/libretro/retro_checkpoint_store.h"

namespace devilution::party {

using checkpoint::Bytes;
using checkpoint::Digest;
using checkpoint::Id;

constexpr uint32_t BundleFormat = 1;
constexpr size_t MaxRaw = 96 * 1024 * 1024;
constexpr size_t MaxBlob = 64 * 1024 * 1024;
constexpr size_t MaxOwner = 64;

struct RosterEntry {
	std::string owner;    // stable player identity given by the launcher (may be empty)
	std::string heritage; // previous owner when a replacement took this hero over (branch fork)
	uint8_t seat = 0;     // adventure place, 1-based
	std::string name;
	uint8_t heroClass = 0;
	uint8_t level = 0;
	Bytes hero;  // native multiplayer hero archive
	Bytes stash; // native stash archive of that seat (may be empty)
};

struct WorldPart {
	std::string owner;    // player who held this native seat when the group was saved
	std::string heritage; // previous owner of that seat's hero, if taken over
	uint8_t slot = 0;
	uint8_t seat = 0;
	Bytes metadata;
	Bytes engine;
};

struct GameSettings {
	uint8_t difficulty = 0, tickRate = 20, runInTown = 0, theoQuest = 0, cowQuest = 0, friendlyFire = 1, fullQuests = 1;
};

struct Bundle {
	std::string branch; // adventure branch that wrote this file (32 hex, may be empty)
	uint32_t generation = 0;
	Digest build {};
	Digest content {};
	uint8_t mode = 0;
	GameSettings game;
	bool hasWorld = false;
	Id checkpoint {};
	Bytes manifest;
	std::vector<WorldPart> world; // sorted by native slot
	std::vector<RosterEntry> roster;
};

struct SeatPackage {
	bool resume = false;
	std::optional<RosterEntry> hero;
	Id checkpoint {};
	Bytes manifest, metadata, engine;
};

struct SeatPart {
	Id checkpoint {};
	uint8_t slot = 0;
	RosterEntry hero;
	Bytes manifest, metadata, engine;
};

// zlib container: magic, format, raw size, SHA-256 of the raw bytes, deflate data.
Bytes Pack(const char magic[4], const Bytes &raw);
Bytes Unpack(const char magic[4], const Bytes &file);
std::string HexDigest(const Digest &digest);
std::string JsonText(const std::string &text);
const char *ClassName(uint8_t heroClass);
Bytes EncodeBundle(const Bundle &bundle);
Bundle DecodeBundle(const Bytes &file);
Bytes EncodePackage(const SeatPackage &package);
SeatPackage DecodePackage(const Bytes &file);
Bytes EncodePart(const SeatPart &part);
SeatPart DecodePart(const Bytes &file);
// Basic-latin native hero name, at most 15 characters (may be empty).
std::string SanitizeName(const std::string &name);

} // namespace devilution::party
