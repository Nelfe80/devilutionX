/**
 * @file pfile.cpp
 *
 * Implementation of the save game encoding functionality.
 */
#include "pfile.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#ifdef DEVILUTIONX_LIBRETRO
#include <stdexcept>
#endif

#include <fmt/core.h>

#include "codec.h"
#include "engine.h"
#include "engine/load_file.hpp"
#include "init.h"
#include "loadsave.h"
#ifdef DEVILUTIONX_LIBRETRO
#include "lighting.h"
#include "missiles.h"
#include "monster.h"
#endif
#include "menu.h"
#include "mpq/mpq_common.hpp"
#include "pack.h"
#include "playerdat.hpp"
#include "qol/stash.h"
#include "stores.h"
#include "utils/endian.hpp"
#include "utils/file_util.h"
#include "utils/language.h"
#include "utils/parse_int.hpp"
#include "utils/paths.h"
#include "utils/stdcompat/filesystem.hpp"
#include "utils/str_cat.hpp"
#include "utils/str_split.hpp"
#include "utils/utf8.hpp"

#ifdef DEVILUTIONX_LIBRETRO
#include "platform/libretro/retro_checkpoint.h"
#endif

#ifdef UNPACKED_SAVES
#include "utils/file_util.h"
#else
#include "mpq/mpq_reader.hpp"
#endif

namespace devilution {

#define PASSWORD_SPAWN_SINGLE "adslhfb1"
#define PASSWORD_SPAWN_MULTI "lshbkfg1"
#define PASSWORD_SINGLE "xrgyrkj1"
#define PASSWORD_MULTI "szqnlsk1"

bool gbValidSaveFile;

namespace {

/** List of character names for the character selection screen. */
char hero_names[MAX_CHARACTERS][PlayerNameLength];
#ifdef DEVILUTIONX_LIBRETRO
/** NelfePlay haven: encode a single player session's hero with the multiplayer codec. */
const char *PasswordOverride = nullptr;
std::string CheckpointReadPath;
bool CheckpointWriting = false;
#ifndef UNPACKED_SAVES
const MemorySaveArchive *SnapshotReadArchive = nullptr;
MemorySaveArchive SnapshotLevelTimeline;
bool SnapshotLevelTimelineActive = false;
MemorySaveArchive SnapshotLevelReadCache;
bool SnapshotLevelReadCacheValid = false;
uint32_t SnapshotLevelReadCacheSlot = 0;
void CommitSnapshotLevels(SaveWriter &writer);

bool SnapshotLevelName(std::string_view name)
{
	return name.size() == 7 && (name.substr(0, 4) == "perm" || name.substr(0, 4) == "temp")
	    && (name[4] == 'l' || name[4] == 's') && name[5] >= '0' && name[5] <= '9' && name[6] >= '0' && name[6] <= '9';
}
#endif
#endif

std::string GetSavePath(uint32_t saveNum, std::string_view savePrefix = {})
{
	return StrCat(paths::PrefPath(), savePrefix,
	    gbIsSpawn
	        ? (gbIsMultiplayer ? "share_" : "spawn_")
	        : (gbIsMultiplayer ? "multi_" : "single_"),
	    saveNum,
#ifdef UNPACKED_SAVES
	    gbIsHellfire ? "_hsv" DIRECTORY_SEPARATOR_STR : "_sv" DIRECTORY_SEPARATOR_STR
#else
	    gbIsHellfire ? ".hsv" : ".sv"
#endif
	);
}

std::string GetStashSavePath()
{
	return StrCat(paths::PrefPath(),
	    gbIsSpawn ? "stash_spawn" : "stash",
#ifdef UNPACKED_SAVES
	    gbIsHellfire ? "_hsv" DIRECTORY_SEPARATOR_STR : "_sv" DIRECTORY_SEPARATOR_STR
#else
	    gbIsHellfire ? ".hsv" : ".sv"
#endif
	);
}

bool GetSaveNames(uint8_t index, std::string_view prefix, char *out)
{
	char suf;
	if (index < giNumberOfLevels)
		suf = 'l';
	else if (index < giNumberOfLevels * 2) {
		index -= giNumberOfLevels;
		suf = 's';
	} else {
		return false;
	}

	*fmt::format_to(out, "{}{}{:02d}", prefix, suf, index) = '\0';
	return true;
}

bool GetPermSaveNames(uint8_t dwIndex, char *szPerm)
{
	return GetSaveNames(dwIndex, "perm", szPerm);
}

bool GetTempSaveNames(uint8_t dwIndex, char *szTemp)
{
	return GetSaveNames(dwIndex, "temp", szTemp);
}

void RenameTempToPerm(SaveWriter &saveWriter)
{
	char szTemp[MaxMpqPathSize];
	char szPerm[MaxMpqPathSize];

	uint32_t dwIndex = 0;
	while (GetTempSaveNames(dwIndex, szTemp)) {
		[[maybe_unused]] bool result = GetPermSaveNames(dwIndex, szPerm); // DO NOT PUT DIRECTLY INTO ASSERT!
		assert(result);
		dwIndex++;
		if (saveWriter.HasFile(szTemp)) {
			if (saveWriter.HasFile(szPerm))
				saveWriter.RemoveHashEntry(szPerm);
			saveWriter.RenameFile(szTemp, szPerm);
		}
	}
	assert(!GetPermSaveNames(dwIndex, szPerm));
}

bool ReadHero(SaveReader &archive, PlayerPack *pPack)
{
	size_t read;

	auto buf = ReadArchive(archive, "hero", &read);
	if (buf == nullptr)
		return false;

	bool ret = false;
	if (read == sizeof(*pPack)) {
		memcpy(pPack, buf.get(), sizeof(*pPack));
		ret = true;
	}

	return ret;
}

void EncodeHero(SaveWriter &saveWriter, const PlayerPack *pack)
{
	size_t packedLen = codec_get_encoded_len(sizeof(*pack));
	std::unique_ptr<std::byte[]> packed { new std::byte[packedLen] };

	memcpy(packed.get(), pack, sizeof(*pack));
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	if (saveWriter.IsMemory()) {
		saveWriter.WriteFile("hero", packed.get(), sizeof(*pack));
		return;
	}
#endif
	codec_encode(packed.get(), sizeof(*pack), packedLen, pfile_get_password());
	saveWriter.WriteFile("hero", packed.get(), packedLen);
}

SaveWriter GetSaveWriter(uint32_t saveNum)
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading())
		throw std::runtime_error("Native save writes are forbidden while applying a checkpoint.");
#endif
	return SaveWriter(GetSavePath(saveNum));
}

SaveWriter GetStashWriter()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading())
		throw std::runtime_error("Native save writes are forbidden while applying a checkpoint.");
#endif
	return SaveWriter(GetStashSavePath());
}

#ifndef DISABLE_DEMOMODE
void CopySaveFile(uint32_t saveNum, std::string targetPath)
{
	const std::string savePath = GetSavePath(saveNum);
#if defined(UNPACKED_SAVES)
#ifdef DVL_NO_FILESYSTEM
#error "UNPACKED_SAVES requires either DISABLE_DEMOMODE or C++17 <filesystem>"
#endif
	CreateDir(targetPath.c_str());
	for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(savePath)) {
		CopyFileOverwrite(entry.path().string().c_str(), (targetPath + entry.path().filename().string()).c_str());
	}
#else
	CopyFileOverwrite(savePath.c_str(), targetPath.c_str());
#endif
}
#endif

void Game2UiPlayer(const Player &player, _uiheroinfo *heroinfo, bool bHasSaveFile)
{
	CopyUtf8(heroinfo->name, player._pName, sizeof(heroinfo->name));
	heroinfo->level = player.getCharacterLevel();
	heroinfo->heroclass = player._pClass;
	heroinfo->strength = player._pStrength;
	heroinfo->magic = player._pMagic;
	heroinfo->dexterity = player._pDexterity;
	heroinfo->vitality = player._pVitality;
	heroinfo->hassaved = bHasSaveFile;
	heroinfo->herorank = player.pDiabloKillLevel;
	heroinfo->spawned = gbIsSpawn;
}

bool GetFileName(uint8_t lvl, char *dst)
{
	if (gbIsMultiplayer) {
		if (lvl != 0)
			return false;
		memcpy(dst, "hero", 5);
		return true;
	}
	if (GetPermSaveNames(lvl, dst)) {
		return true;
	}
	if (lvl == giNumberOfLevels * 2) {
		memcpy(dst, "game", 5);
		return true;
	}
	if (lvl == giNumberOfLevels * 2 + 1) {
		memcpy(dst, "hero", 5);
		return true;
	}
	return false;
}

bool ArchiveContainsGame(SaveReader &hsArchive)
{
	if (gbIsMultiplayer)
		return false;

	auto gameData = ReadArchive(hsArchive, "game");
	if (gameData == nullptr)
		return false;

	uint32_t hdr = LoadLE32(gameData.get());

	return IsHeaderValid(hdr);
}

std::optional<SaveReader> CreateSaveReader(std::string &&path)
{
#ifdef UNPACKED_SAVES
	if (!FileExists(path))
		return std::nullopt;
	return SaveReader(std::move(path));
#else
	std::int32_t error;
	return MpqArchive::Open(path.c_str(), error);
#endif
}

#ifndef DISABLE_DEMOMODE
struct CompareInfo {
	std::unique_ptr<std::byte[]> &data;
	size_t currentPosition;
	size_t size;
	bool isTownLevel;
	bool dataExists;
};

struct CompareCounter {
	int reference;
	int actual;
	int max()
	{
		return std::max(reference, actual);
	}
	void checkIfDataExists(int count, CompareInfo &compareInfoReference, CompareInfo &compareInfoActual)
	{
		if (reference == count)
			compareInfoReference.dataExists = false;
		if (actual == count)
			compareInfoActual.dataExists = false;
	}
};

inline bool string_ends_with(std::string_view value, std::string_view suffix)
{
	if (suffix.size() > value.size())
		return false;
	return std::equal(suffix.rbegin(), suffix.rend(), value.rbegin());
}

void CreateDetailDiffs(std::string_view prefix, std::string_view memoryMapFile, CompareInfo &compareInfoReference, CompareInfo &compareInfoActual, std::unordered_map<std::string, size_t> &foundDiffs)
{
	// Note: Detail diffs are currently only supported in unit tests
	std::string memoryMapFileAssetName = StrCat(paths::BasePath(), "/test/fixtures/memory_map/", memoryMapFile, ".txt");

	SDL_RWops *handle = SDL_RWFromFile(memoryMapFileAssetName.c_str(), "r");
	if (handle == nullptr) {
		app_fatal(StrCat("MemoryMapFile ", memoryMapFile, " is missing"));
		return;
	}

	size_t readBytes = static_cast<size_t>(SDL_RWsize(handle));
	std::unique_ptr<std::byte[]> memoryMapFileData { new std::byte[readBytes] };
#if SDL_VERSION_ATLEAST(2, 0, 0)
	SDL_RWread(handle, memoryMapFileData.get(), readBytes, 1);
#else
	SDL_RWread(handle, memoryMapFileData.get(), static_cast<int>(readBytes), 1);
#endif
	SDL_RWclose(handle);

	const std::string_view buffer(reinterpret_cast<const char *>(memoryMapFileData.get()), readBytes);

	std::unordered_map<std::string, CompareCounter> counter;

	auto getCounter = [&](const std::string &counterAsString) {
		auto it = counter.find(counterAsString);
		if (it != counter.end())
			return it->second;
		const ParseIntResult<int> countFromMapFile = ParseInt<int>(counterAsString);
		if (!countFromMapFile.has_value())
			app_fatal(StrCat("Failed to parse ", counterAsString, " as int"));
		return CompareCounter { countFromMapFile.value(), countFromMapFile.value() };
	};
	auto addDiff = [&](const std::string &diffKey) {
		auto it = foundDiffs.find(diffKey);
		if (it == foundDiffs.end()) {
			foundDiffs.insert_or_assign(diffKey, 1);
		} else {
			foundDiffs.insert_or_assign(diffKey, it->second + 1);
		}
	};

	auto compareBytes = [&](size_t countBytes) {
		if (compareInfoReference.dataExists && compareInfoReference.currentPosition + countBytes > compareInfoReference.size)
			app_fatal(StrCat("Comparison failed. Not enough bytes in reference to compare. Location: ", prefix));
		if (compareInfoActual.dataExists && compareInfoActual.currentPosition + countBytes > compareInfoActual.size)
			app_fatal(StrCat("Comparison failed. Not enough bytes in actual to compare. Location: ", prefix));
		bool result = true;
		if (compareInfoReference.dataExists && compareInfoActual.dataExists)
			result = memcmp(compareInfoReference.data.get() + compareInfoReference.currentPosition, compareInfoActual.data.get() + compareInfoActual.currentPosition, countBytes) == 0;
		if (compareInfoReference.dataExists)
			compareInfoReference.currentPosition += countBytes;
		if (compareInfoActual.dataExists)
			compareInfoActual.currentPosition += countBytes;
		return result;
	};

	auto read32BitInt = [&](CompareInfo &compareInfo, bool useLE) {
		int32_t value = 0;
		if (!compareInfo.dataExists)
			return value;
		if (compareInfo.currentPosition + sizeof(value) > compareInfo.size)
			app_fatal("read32BitInt failed. Too less bytes to read.");
		memcpy(&value, compareInfo.data.get() + compareInfo.currentPosition, sizeof(value));
		if (useLE)
			value = SDL_SwapLE32(value);
		else
			value = SDL_SwapBE32(value);
		return value;
	};

	for (std::string_view line : SplitByChar(buffer, '\n')) {
		if (!line.empty() && line.back() == '\r')
			line.remove_suffix(1);
		if (line.empty())
			continue;
		const auto tokens = SplitByChar(line, ' ');
		auto it = tokens.begin();
		const auto end = tokens.end();
		if (it == end)
			continue;

		std::string_view command = *it;

		bool dataExistsReference = compareInfoReference.dataExists;
		bool dataExistsActual = compareInfoActual.dataExists;

		if (string_ends_with(command, "_HF")) {
			if (!gbIsHellfire)
				continue;
			command.remove_suffix(3);
		}
		if (string_ends_with(command, "_DA")) {
			if (gbIsHellfire)
				continue;
			command.remove_suffix(3);
		}
		if (string_ends_with(command, "_DL")) {
			if (compareInfoReference.isTownLevel && compareInfoActual.isTownLevel)
				continue;
			if (compareInfoReference.isTownLevel)
				compareInfoReference.dataExists = false;
			if (compareInfoActual.isTownLevel)
				compareInfoActual.dataExists = false;
			command.remove_suffix(3);
		}
		if (command == "R" || command == "LT" || command == "LC" || command == "LC_LE") {
			const auto bitsAsString = std::string(*++it);
			const auto comment = std::string(*++it);
			const ParseIntResult<size_t> parsedBytes = ParseInt<size_t>(bitsAsString);
			if (!parsedBytes.has_value())
				app_fatal(StrCat("Failed to parse ", bitsAsString, " as size_t"));
			const size_t bytes = static_cast<size_t>(parsedBytes.value() / 8);

			if (command == "LT") {
				int32_t valueReference = read32BitInt(compareInfoReference, false);
				int32_t valueActual = read32BitInt(compareInfoActual, false);
				assert(sizeof(valueReference) == bytes);
				compareInfoReference.isTownLevel = valueReference == 0;
				compareInfoActual.isTownLevel = valueActual == 0;
			}
			if (command == "LC" || command == "LC_LE") {
				int32_t valueReference = read32BitInt(compareInfoReference, command == "LC_LE");
				int32_t valueActual = read32BitInt(compareInfoActual, command == "LC_LE");
				assert(sizeof(valueReference) == bytes);
				counter.insert_or_assign(std::string(comment), CompareCounter { valueReference, valueActual });
			}

			if (!compareBytes(bytes)) {
				std::string diffKey = StrCat(prefix, ".", comment);
				addDiff(diffKey);
			}
		} else if (command == "M") {
			const auto countAsString = std::string(*++it);
			const auto bitsAsString = std::string(*++it);
			std::string_view comment = *++it;

			CompareCounter count = getCounter(countAsString);
			const ParseIntResult<size_t> parsedBytes = ParseInt<size_t>(bitsAsString);
			if (!parsedBytes.has_value())
				app_fatal(StrCat("Failed to parse ", bitsAsString, " as size_t"));
			const size_t bytes = static_cast<size_t>(parsedBytes.value() / 8);
			for (int i = 0; i < count.max(); i++) {
				count.checkIfDataExists(i, compareInfoReference, compareInfoActual);
				if (!compareBytes(bytes)) {
					std::string diffKey = StrCat(prefix, ".", comment);
					addDiff(diffKey);
				}
			}
		} else if (command == "C") {
			const auto countAsString = std::string(*++it);
			auto subMemoryMapFile = std::string(*++it);
			const auto comment = std::string(*++it);

			CompareCounter count = getCounter(countAsString);
			subMemoryMapFile.erase(std::remove(subMemoryMapFile.begin(), subMemoryMapFile.end(), '\r'), subMemoryMapFile.end());
			for (int i = 0; i < count.max(); i++) {
				count.checkIfDataExists(i, compareInfoReference, compareInfoActual);
				std::string subPrefix = StrCat(prefix, ".", comment);
				CreateDetailDiffs(subPrefix, subMemoryMapFile, compareInfoReference, compareInfoActual, foundDiffs);
			}
		}

		compareInfoReference.dataExists = dataExistsReference;
		compareInfoActual.dataExists = dataExistsActual;
	}
}

struct CompareTargets {
	std::string fileName;
	std::string memoryMapFileName;
	bool isTownLevel;
};

HeroCompareResult CompareSaves(const std::string &actualSavePath, const std::string &referenceSavePath, bool logDetails)
{
	std::vector<CompareTargets> possibleFileToCheck;
	possibleFileToCheck.push_back({ "hero", "hero", false });
	possibleFileToCheck.push_back({ "game", "game", false });
	possibleFileToCheck.push_back({ "additionalMissiles", "additionalMissiles", false });
	char szPerm[MaxMpqPathSize];
	for (int i = 0; GetPermSaveNames(i, szPerm); i++) {
		possibleFileToCheck.push_back({ std::string(szPerm), "level", i == 0 });
	}

	SaveReader actualArchive = *CreateSaveReader(std::string(actualSavePath));
	SaveReader referenceArchive = *CreateSaveReader(std::string(referenceSavePath));

	bool compareResult = true;
	std::string message;
	for (const auto &compareTarget : possibleFileToCheck) {
		size_t fileSizeActual = 0;
		auto fileDataActual = ReadArchive(actualArchive, compareTarget.fileName.c_str(), &fileSizeActual);
		size_t fileSizeReference = 0;
		auto fileDataReference = ReadArchive(referenceArchive, compareTarget.fileName.c_str(), &fileSizeReference);
		if (fileDataActual.get() == nullptr && fileDataReference.get() == nullptr) {
			continue;
		}
		if (fileSizeActual == fileSizeReference && memcmp(fileDataReference.get(), fileDataActual.get(), fileSizeActual) == 0)
			continue;
		compareResult = false;
		if (!message.empty())
			message.append("\n");
		if (fileSizeActual != fileSizeReference)
			StrAppend(message, "file \"", compareTarget.fileName, "\" is different size. Expected: ", fileSizeReference, " Actual: ", fileSizeActual);
		else
			StrAppend(message, "file \"", compareTarget.fileName, "\" has different content.");
		if (!logDetails)
			continue;
		std::unordered_map<std::string, size_t> foundDiffs;
		CompareInfo compareInfoReference = { fileDataReference, 0, fileSizeReference, compareTarget.isTownLevel, fileSizeReference != 0 };
		CompareInfo compareInfoActual = { fileDataActual, 0, fileSizeActual, compareTarget.isTownLevel, fileSizeActual != 0 };
		CreateDetailDiffs(compareTarget.fileName, compareTarget.memoryMapFileName, compareInfoReference, compareInfoActual, foundDiffs);
		if (compareInfoReference.currentPosition != fileSizeReference)
			app_fatal(StrCat("Comparsion failed. Uncompared bytes in reference. File: ", compareTarget.fileName));
		if (compareInfoActual.currentPosition != fileSizeActual)
			app_fatal(StrCat("Comparsion failed. Uncompared bytes in actual. File: ", compareTarget.fileName));
		for (const auto &[location, count] : foundDiffs) {
			StrAppend(message, "\nDiff found in ", location, " count: ", count);
		}
	}
	return { compareResult ? HeroCompareResult::Same : HeroCompareResult::Difference, message };
}
#endif // !DISABLE_DEMOMODE

void pfile_write_hero(SaveWriter &saveWriter, bool writeGameData)
{
	if (writeGameData) {
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
		if (!saveWriter.IsMemory() && !CheckpointWriting) CommitSnapshotLevels(saveWriter);
#endif
		SaveGameData(saveWriter);
		RenameTempToPerm(saveWriter);
	}
	PlayerPack pkplr;
	Player &myPlayer = *MyPlayer;

	PackPlayer(pkplr, myPlayer);
	EncodeHero(saveWriter, &pkplr);
	if (!gbVanilla) {
		SaveHotkeys(saveWriter, myPlayer);
		SaveHeroItems(saveWriter, myPlayer);
	}
}

void RemoveAllInvalidItems(Player &player)
{
	for (int i = 0; i < NUM_INVLOC; i++)
		RemoveInvalidItem(player.InvBody[i]);
	for (int i = 0; i < player._pNumInv; i++)
		RemoveInvalidItem(player.InvList[i]);
	for (int i = 0; i < MaxBeltItems; i++)
		RemoveInvalidItem(player.SpdList[i]);
	RemoveEmptyInventory(player);
}

} // namespace

#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
bool SaveReader::IsDecoded(std::string_view filename) const
{
	return memory_ != nullptr || (levels_ != nullptr && SnapshotLevelName(filename));
}
bool SaveReader::UsesModernItemIds(std::string_view filename) const
{
	const auto *source = memory_ != nullptr ? memory_ : (levels_ != nullptr && SnapshotLevelName(filename) ? levels_ : nullptr);
	return source != nullptr && source->count("legacy" + std::string(filename)) == 0;
}
std::unique_ptr<std::byte[]> SaveReader::ReadFile(std::string_view filename, std::size_t &size, int32_t &error)
{
	const auto *source = memory_ != nullptr ? memory_ : (levels_ != nullptr && SnapshotLevelName(filename) ? levels_ : nullptr);
	if (source == nullptr) return disk_->ReadFile(filename, size, error);
	const auto found = source->find(std::string(filename));
	if (found == source->end()) {
		size = 0;
		error = 1;
		return nullptr;
	}
	size = found->second.size();
	error = 0;
	auto result = std::make_unique<std::byte[]>(size);
	std::copy(found->second.begin(), found->second.end(), result.get());
	return result;
}
bool SaveReader::HasFile(std::string_view filename) const
{
	const auto *source = memory_ != nullptr ? memory_ : (levels_ != nullptr && SnapshotLevelName(filename) ? levels_ : nullptr);
	return source == nullptr ? disk_->HasFile(filename) : source->count(std::string(filename)) != 0;
}
bool SaveWriter::HasFile(std::string_view filename) const
{
	return disk_ ? disk_->HasFile(filename) : memory_->count(std::string(filename)) != 0;
}
bool SaveWriter::WriteFile(std::string_view filename, const std::byte *data, size_t size)
{
	if (disk_) return disk_->WriteFile(filename, data, size);
	if (size > 16 * 1024 * 1024) throw std::runtime_error("Snapshot native entry exceeds the size limit.");
	(*memory_)[std::string(filename)] = std::vector<std::byte>(data, data + size);
	return true;
}
void SaveWriter::RemoveHashEntry(std::string_view filename)
{
	if (disk_)
		disk_->RemoveHashEntry(filename);
	else
		memory_->erase(std::string(filename));
}
void SaveWriter::RemoveHashEntries(bool (*getName)(uint8_t, char *))
{
	if (disk_) {
		disk_->RemoveHashEntries(getName);
		return;
	}
	char name[MaxMpqPathSize];
	for (unsigned i = 0; i < 256 && getName(static_cast<uint8_t>(i), name); ++i)
		memory_->erase(name);
}
void SaveWriter::RenameFile(std::string_view from, std::string_view to)
{
	if (disk_) {
		disk_->RenameFile(from, to);
		return;
	}
	const auto found = memory_->find(std::string(from));
	if (found == memory_->end()) return;
	(*memory_)[std::string(to)] = std::move(found->second);
	memory_->erase(found);
}
MemorySaveArchive pfile_capture_snapshot()
{
	if (CheckpointWriting || pfile_checkpoint_reading()) throw std::runtime_error("Nested snapshot archive operation.");
	struct WriteScope {
		WriteScope() { CheckpointWriting = true; }
		~WriteScope() { CheckpointWriting = false; }
	} writing;
	MemorySaveArchive result;
	SaveWriter writer(result);
	SaveGameData(writer);
	SaveHotkeys(writer, *MyPlayer);
	SaveHeroItems(writer, *MyPlayer);
	SaveStash(writer);
	// Only the first capture after a level write reads the disk. Rewind and
	// recording at frame rate reuse the decoded offscreen-level cache.
	if (!gbIsMultiplayer) {
		if (SnapshotLevelTimelineActive) {
			char temporary[MaxMpqPathSize], permanent[MaxMpqPathSize];
			for (unsigned i = 0; i < giNumberOfLevels * 2; ++i) {
				GetTempSaveNames(static_cast<uint8_t>(i), temporary);
				GetPermSaveNames(static_cast<uint8_t>(i), permanent);
				auto found = SnapshotLevelTimeline.find(temporary);
				if (found == SnapshotLevelTimeline.end()) found = SnapshotLevelTimeline.find(permanent);
				if (found == SnapshotLevelTimeline.end()) continue;
				result.emplace(permanent, found->second);
				if (SnapshotLevelTimeline.count("legacy" + found->first)) result.emplace("legacy" + std::string(permanent), std::vector<std::byte> {});
			}
		} else {
			if (!SnapshotLevelReadCacheValid || SnapshotLevelReadCacheSlot != gSaveNumber) {
				SnapshotLevelReadCache.clear();
				auto native = OpenSaveArchive(gSaveNumber);
				if (native) {
					char name[MaxMpqPathSize];
					for (unsigned i = 0; i < giNumberOfLevels * 2; ++i) {
						GetTempSaveNames(static_cast<uint8_t>(i), name);
						size_t length = 0;
						auto data = ReadArchive(*native, name, &length);
						if (!data) {
							GetPermSaveNames(static_cast<uint8_t>(i), name);
							data = ReadArchive(*native, name, &length);
						}
						if (!data) continue;
						GetPermSaveNames(static_cast<uint8_t>(i), name);
						SnapshotLevelReadCache.emplace(name, std::vector<std::byte>(data.get(), data.get() + length));
						SnapshotLevelReadCache.emplace("legacy" + std::string(name), std::vector<std::byte> {});
					}
				}
				SnapshotLevelReadCacheSlot = gSaveNumber;
				SnapshotLevelReadCacheValid = true;
			}
			result.insert(SnapshotLevelReadCache.begin(), SnapshotLevelReadCache.end());
		}
	}
	return result;
}
void pfile_set_snapshot_read_archive(const MemorySaveArchive *archive) { SnapshotReadArchive = archive; }
bool pfile_snapshot_reading() { return SnapshotReadArchive != nullptr; }
namespace {
struct SnapshotNativeReader {
	const std::vector<std::byte> &bytes;
	size_t position = 0;
	const std::byte *Take(size_t count)
	{
		if (position > bytes.size() || count > bytes.size() - position) throw std::runtime_error("Truncated native snapshot archive.");
		const auto *result = bytes.data() + position;
		position += count;
		return result;
	}
	uint32_t BE() { return LoadBE32(Take(4)); }
	uint32_t LE() { return LoadLE32(Take(4)); }
	void End() const
	{
		if (position != bytes.size()) throw std::runtime_error("Native snapshot entry has an invalid length.");
	}
};
void SnapshotNativeRequire(bool value)
{
	if (!value) throw std::runtime_error("Invalid native snapshot index or count.");
}
void ValidateNativeItems(SnapshotNativeReader &in, uint32_t count, bool ground)
{
	SnapshotNativeRequire(count <= 10000);
	const size_t itemSize = gbIsHellfire ? 372 : 368;
	for (uint32_t i = 0; i < count; ++i) {
		const auto *item = in.Take(itemSize);
		if (static_cast<int32_t>(LoadLE32(item + 8)) == static_cast<int32_t>(ItemType::None)) continue;
		SnapshotNativeRequire(SnapshotItemCursorValid(LoadLE32(item + 192)));
		if (ground) SnapshotNativeRequire(LoadLE32(item + 12) < MAXDUNX && LoadLE32(item + 16) < MAXDUNY);
		SnapshotNativeRequire(std::memchr(item + 61, 0, 64) != nullptr && std::memchr(item + 125, 0, 64) != nullptr);
	}
}
void ValidateNativeMonsters(SnapshotNativeReader &in, uint32_t count)
{
	SnapshotNativeRequire(count <= MaxMonsters);
	for (unsigned i = 0; i < MaxMonsters; ++i)
		SnapshotNativeRequire(in.BE() < MaxMonsters);
	for (uint32_t i = 0; i < count; ++i) {
		const auto *monster = in.Take(216);
		SnapshotNativeRequire(LoadLE32(monster) < MaxLvlMTypes && LoadLE32(monster + 4) <= static_cast<unsigned>(MonsterMode::Talk));
		SnapshotNativeRequire(LoadLE32(monster + 32) < MAXDUNX && LoadLE32(monster + 36) < MAXDUNY);
	}
}
void ValidateNativeObjects(SnapshotNativeReader &in, uint32_t count)
{
	SnapshotNativeRequire(count <= MAXOBJECTS);
	const auto *indices = in.Take(MAXOBJECTS * 2);
	for (uint32_t i = 0; i < count; ++i)
		SnapshotNativeRequire(static_cast<uint8_t>(indices[i]) < MAXOBJECTS);
	for (uint32_t i = 0; i < count; ++i) {
		const auto *object = in.Take(120);
		SnapshotNativeRequire(LoadLE32(object) < static_cast<unsigned>(OBJ_L5SARC) + 1 && LoadLE32(object + 4) < MAXDUNX && LoadLE32(object + 8) < MAXDUNY);
	}
}
void ValidateNativeMissiles(SnapshotNativeReader &in, uint32_t count)
{
	SnapshotNativeRequire(count <= 8192);
	for (uint32_t i = 0; i < count; ++i) {
		const auto *missile = in.Take(180);
		SnapshotNativeRequire(LoadLE32(missile) <= static_cast<unsigned>(MissileID::OrangeExplosion)
		    && static_cast<uint8_t>(missile[56]) <= static_cast<unsigned>(MissileGraphicID::None));
	}
}
// Returns item record offset/count for conversion to ordinary legacy saves.
std::pair<size_t, uint32_t> ValidateNativeLevel(const std::vector<std::byte> &bytes, bool town)
{
	SnapshotNativeReader in { bytes };
	if (!town) in.Take(MAXDUNX * MAXDUNY);
	const uint32_t monsters = in.BE(), items = in.BE(), objects = in.BE();
	SnapshotNativeRequire(monsters <= MaxMonsters && items <= MAXITEMS && objects <= MAXOBJECTS);
	if (!town) {
		ValidateNativeMonsters(in, monsters);
		ValidateNativeObjects(in, objects);
	}
	in.Take(MAXITEMS * 2);
	const size_t itemOffset = in.position;
	ValidateNativeItems(in, items, true);
	in.Take(MAXDUNX * MAXDUNY * 2);
	if (!town) in.Take(MAXDUNX * MAXDUNY * 7 + DMAXX * DMAXY);
	in.End();
	return { itemOffset, items };
}
void CommitSnapshotLevels(SaveWriter &writer)
{
	if (!SnapshotLevelTimelineActive || gbIsMultiplayer) return;
	writer.RemoveHashEntries(GetTempSaveNames);
	writer.RemoveHashEntries(GetPermSaveNames);
	for (const auto &[name, value] : SnapshotLevelTimeline) {
		if (!SnapshotLevelName(name)) continue;
		auto data = value;
		const bool town = name.substr(4) == "l00";
		const auto [offset, count] = ValidateNativeLevel(data, town);
		if (SnapshotLevelTimeline.count("legacy" + name) == 0) {
			for (uint32_t i = 0; i < count; ++i) {
				auto *id = data.data() + offset + i * (gbIsHellfire ? 372 : 368) + 360;
				auto index = static_cast<_item_indexes>(LoadLE32(id));
				if (!gbIsHellfire) index = RemapItemIdxToDiablo(index);
				if (gbIsSpawn) index = RemapItemIdxToSpawn(index);
				const uint32_t encoded = SDL_SwapLE32(static_cast<uint32_t>(static_cast<int32_t>(index)));
				std::memcpy(id, &encoded, sizeof(encoded));
			}
		}
		const size_t decoded = data.size();
		data.resize(codec_get_encoded_len(decoded));
		codec_encode(data.data(), decoded, data.size(), pfile_get_password());
		if (!writer.WriteFile(name, data.data(), data.size())) throw std::runtime_error("Cannot persist the restored level timeline.");
	}
}
} // namespace

void pfile_validate_snapshot_archive(const MemorySaveArchive &archive, bool multiplayer)
{
	const auto get = [&](const char *name) -> const std::vector<std::byte> & {
		const auto found = archive.find(name);
		if (found == archive.end()) throw std::runtime_error("Missing native snapshot entry.");
		return found->second;
	};
	SnapshotNativeReader in { get("game") };
	const uint32_t magic = in.LE();
	SnapshotNativeRequire(magic == LoadLE32(gbIsHellfire ? (gbIsSpawn ? "SHLF" : "HELF") : (gbIsSpawn ? "SHAR" : "RETL")));
	SnapshotNativeRequire(static_cast<uint8_t>(*in.Take(1)) <= 1);
	SnapshotNativeRequire(in.BE() < SL_LAST && in.BE() < NUMLEVELS);
	const uint32_t type = in.BE();
	SnapshotNativeRequire(type <= DTYPE_LAST);
	const bool town = type == DTYPE_TOWN;
	in.Take(10); // view, panel flags
	const uint32_t monsters = in.BE(), items = in.BE(), missiles = in.BE(), objects = in.BE();
	SnapshotNativeRequire(monsters <= MaxMonsters && items <= MAXITEMS && missiles <= 125 && objects <= MAXOBJECTS);
	in.Take((gbIsHellfire ? 25 : 17) * 8);
	const auto *player = in.Take(gbIsHellfire ? 21920 : 21680);
	SnapshotNativeRequire(LoadLE32(player) <= PM_QUIT && LoadLE32(player + 112) < 8 && static_cast<uint8_t>(player[352]) <= static_cast<uint8_t>(HeroClass::LAST)
	    && (LoadLE32(player + 120) >> 4) < ArmourChar.size() && (LoadLE32(player + 120) & 0xF) < WepChar.size()
	    && LoadLE32(player + (gbIsHellfire ? 18392 : 18188)) <= InventoryGridCells);
	SnapshotNativeRequire(std::memchr(player + 320, 0, PlayerNameLength) != nullptr);
	in.Take(gbIsHellfire ? 24 * 48 : 16 * 44);
	in.Take(MAXPORTAL * 24 + MaxMonsters * 4);
	if (!town) {
		ValidateNativeMonsters(in, monsters);
		in.Take(250);
		ValidateNativeMissiles(in, missiles);
		ValidateNativeObjects(in, objects);
		const uint32_t lights = in.BE();
		SnapshotNativeRequire(lights <= MAXLIGHTS);
		const auto *indices = in.Take(MAXLIGHTS);
		for (uint32_t i = 0; i < lights; ++i)
			SnapshotNativeRequire(static_cast<uint8_t>(indices[i]) < MAXLIGHTS);
		in.Take(lights * 52);
		in.Take(4);
		const uint32_t visions = in.BE();
		SnapshotNativeRequire(visions <= MAXVISION);
		in.Take(visions * 52);
	}
	in.Take(MAXITEMS * 2);
	ValidateNativeItems(in, items, true);
	in.Take(128 + MAXDUNX * MAXDUNY * 4);
	if (!town) in.Take(MAXDUNX * MAXDUNY * 9 + DMAXX * DMAXY);
	SnapshotNativeRequire(in.BE() <= SMITH_PREMIUM_ITEMS && in.BE() <= 255);
	ValidateNativeItems(in, gbIsHellfire ? 15 : 6, false);
	in.Take(5);
	in.End();
	SnapshotNativeReader additional { get("additionalMissiles") };
	SnapshotNativeRequire(additional.LE() == 0);
	ValidateNativeMissiles(additional, additional.LE());
	additional.End();
	SnapshotNativeReader stash { get(multiplayer ? "mpstashitems" : "spstashitems") };
	SnapshotNativeRequire(static_cast<uint8_t>(*stash.Take(1)) == 0);
	stash.Take(4);
	const uint32_t pages = stash.LE();
	SnapshotNativeRequire(pages <= 100);
	for (uint32_t i = 0; i < pages; ++i) {
		SnapshotNativeRequire(stash.LE() < 100);
		stash.Take(200);
	}
	const uint32_t stashItems = stash.LE();
	ValidateNativeItems(stash, stashItems, false);
	SnapshotNativeRequire(stash.LE() < 100);
	stash.End();
	SnapshotNativeRequire(get("hotkeys").size() == 1 + NumHotkeys * 5 + 5);
	SnapshotNativeRequire(get("heroitems").size() == 1 + (NUM_INVLOC + InventoryGridCells + MaxBeltItems) * size_t(gbIsHellfire ? 372 : 368));
	for (const auto &[name, bytes] : archive)
		if (SnapshotLevelName(name)) ValidateNativeLevel(bytes, name.substr(4) == "l00");
}

uint32_t pfile_resolve_snapshot_hero(uint32_t preferred, bool multiplayer, std::string_view name, HeroClass heroClass)
{
	// Repeated same-session restores/rewind keep the already-associated hero;
	// no filesystem access is needed on this frequent path.
	if (gbRunGame && gbIsMultiplayer == multiplayer && MyPlayer != nullptr && gSaveNumber < MAX_CHARACTERS
	    && MyPlayer->_pClass == heroClass && std::string_view(MyPlayer->_pName) == name)
		return gSaveNumber;
	const auto path = [&](uint32_t slot) {
		return StrCat(paths::PrefPath(), gbIsSpawn ? (multiplayer ? "share_" : "spawn_") : (multiplayer ? "multi_" : "single_"),
		    slot, gbIsHellfire ? ".hsv" : ".sv");
	};
	const char *password = gbIsSpawn ? (multiplayer ? PASSWORD_SPAWN_MULTI : PASSWORD_SPAWN_SINGLE) : (multiplayer ? PASSWORD_MULTI : PASSWORD_SINGLE);
	const auto matches = [&](uint32_t slot) {
		auto archive = CreateSaveReader(path(slot));
		if (!archive) return false;
		std::size_t length = 0;
		int32_t error = 0;
		auto data = archive->ReadFile("hero", length, error);
		if (error != 0 || !data || length > 65536 || codec_decode(data.get(), length, password) != sizeof(PlayerPack)) return false;
		PlayerPack hero;
		std::memcpy(&hero, data.get(), sizeof(hero));
		const auto *end = static_cast<const char *>(std::memchr(hero.pName, 0, sizeof(hero.pName)));
		return end != nullptr && std::string_view(hero.pName, end - hero.pName) == name
		    && hero.pClass == static_cast<uint8_t>(heroClass) && hero.bIsHellfire == (gbIsHellfire ? 1 : 0);
	};
	if (preferred < MAX_CHARACTERS && matches(preferred)) return preferred;
	for (uint32_t slot = 0; slot < MAX_CHARACTERS; ++slot)
		if (slot != preferred && matches(slot)) return slot;
	for (uint32_t slot = 0; slot < MAX_CHARACTERS; ++slot) {
		const auto candidate = path(slot);
		if (!FileExists(candidate) && !DirectoryExists(candidate.c_str())) return slot;
	}
	throw std::runtime_error("No matching hero or unused native character slot is available for this state.");
}

void pfile_install_snapshot_levels(const MemorySaveArchive &archive)
{
	SnapshotLevelTimeline.clear();
	for (const auto &[name, value] : archive)
		if (SnapshotLevelName(name) || (name.size() > 6 && name.substr(0, 6) == "legacy" && SnapshotLevelName(name.substr(6))))
			SnapshotLevelTimeline.emplace(name, value);
	SnapshotLevelTimelineActive = true;
}
void pfile_clear_snapshot_levels()
{
	SnapshotLevelReadCache.clear();
	SnapshotLevelReadCacheValid = false;
	SnapshotLevelTimeline.clear();
	SnapshotLevelTimelineActive = false;
}

std::string pfile_libretro_hero_path(uint32_t slot) { return GetSavePath(slot); }
std::string pfile_libretro_stash_path() { return GetStashSavePath(); }

bool pfile_libretro_hero_identity(uint32_t slot, std::string &name, uint8_t &heroClass, uint8_t &level)
{
	auto archive = CreateSaveReader(GetSavePath(slot));
	if (!archive) return false;
	std::size_t length = 0;
	int32_t error = 0;
	auto data = archive->ReadFile("hero", length, error);
	if (error != 0 || !data || length > 65536 || codec_decode(data.get(), length, pfile_get_password()) != sizeof(PlayerPack)) return false;
	PlayerPack hero;
	std::memcpy(&hero, data.get(), sizeof(hero));
	const auto *end = static_cast<const char *>(std::memchr(hero.pName, 0, sizeof(hero.pName)));
	if (end == nullptr) return false;
	name.assign(hero.pName, end - hero.pName);
	heroClass = hero.pClass;
	level = hero.pLevel;
	return true;
}

void pfile_libretro_write_local_hero(const std::string &path)
{
	if (MyPlayer == nullptr) throw std::runtime_error("No local hero to export.");
	SaveWriter writer(path);
	pfile_write_hero(writer, false);
}

void pfile_libretro_write_local_stash(const std::string &path)
{
	SaveWriter writer(path);
	SaveStash(writer);
}

uint32_t pfile_libretro_create_hero(std::string_view name, HeroClass heroClass)
{
	for (uint32_t slot = 0; slot < MAX_CHARACTERS; ++slot) {
		const auto candidate = GetSavePath(slot);
		if (FileExists(candidate) || DirectoryExists(candidate.c_str())) continue;
		giNumberOfLevels = gbIsHellfire ? 25 : 17;
		SaveWriter saveWriter(candidate);
		Player &player = Players[0];
		CreatePlayer(player, heroClass);
		CopyUtf8(player._pName, name, PlayerNameLength);
		PlayerPack pack;
		PackPlayer(pack, player);
		EncodeHero(saveWriter, &pack);
		if (!gbVanilla) {
			SaveHotkeys(saveWriter, player);
			SaveHeroItems(saveWriter, player);
		}
		return slot;
	}
	return MAX_CHARACTERS;
}

bool pfile_libretro_import_multiplayer_hero(const std::string &source, uint32_t slot, const std::string &rename, std::string &error)
{
	if (slot >= MAX_CHARACTERS || gbIsMultiplayer) {
		error = "Haven: no single player hero slot.";
		return false;
	}
	const char *from = gbIsSpawn ? PASSWORD_SPAWN_MULTI : PASSWORD_MULTI;
	const char *to = gbIsSpawn ? PASSWORD_SPAWN_SINGLE : PASSWORD_SINGLE;
	auto archive = CreateSaveReader(std::string(source));
	if (!archive) {
		error = "Haven: hero.in is not a native hero archive.";
		return false;
	}
	struct Entry {
		const char *name;
		std::unique_ptr<std::byte[]> data;
		size_t size;
	};
	std::vector<Entry> entries;
	for (const char *name : { "hero", "hotkeys", "heroitems" }) {
		std::size_t length = 0;
		int32_t readError = 0;
		auto data = archive->ReadFile(name, length, readError);
		if (readError != 0 || !data || length == 0 || length > 1024 * 1024) {
			if (std::string_view(name) == "hero") {
				error = "Haven: hero.in has no hero.";
				return false;
			}
			continue;
		}
		const std::size_t decoded = codec_decode(data.get(), length, from);
		if (decoded == 0) {
			error = "Haven: hero.in is not a multiplayer hero.";
			return false;
		}
		entries.push_back({ name, std::move(data), decoded });
	}
	Entry &hero = entries.front();
	if (hero.size != sizeof(PlayerPack)) {
		error = "Haven: hero.in has an unknown hero size.";
		return false;
	}
	PlayerPack pack;
	std::memcpy(&pack, hero.data.get(), sizeof(pack));
	if (pack.bIsHellfire != (gbIsHellfire ? 1 : 0) || pack.pClass > static_cast<uint8_t>(gbIsHellfire ? HeroClass::Barbarian : HeroClass::Sorcerer)) {
		error = "Haven: hero.in is not a Diablo hero of a known class.";
		return false;
	}
	if (std::memchr(pack.pName, 0, sizeof(pack.pName)) == nullptr || pack.pName[0] == '\0') {
		error = "Haven: hero.in has no hero name.";
		return false;
	}
	if (!rename.empty()) {
		std::memset(pack.pName, 0, sizeof(pack.pName));
		CopyUtf8(pack.pName, rename, sizeof(pack.pName));
		std::memcpy(hero.data.get(), &pack, sizeof(pack));
	}
	const std::string target = GetSavePath(slot);
	RemoveFile(target.c_str());
	{
		SaveWriter writer(target);
		for (Entry &entry : entries) {
			const std::size_t encodedLength = codec_get_encoded_len(entry.size);
			std::unique_ptr<std::byte[]> encoded { new std::byte[encodedLength] };
			std::memcpy(encoded.get(), entry.data.get(), entry.size);
			codec_encode(encoded.get(), entry.size, encodedLength, to);
			if (!writer.WriteFile(entry.name, encoded.get(), encodedLength)) {
				error = "Haven: cannot write the native hero.";
				return false;
			}
		}
	}
	std::string name;
	uint8_t heroClass = 0, level = 0;
	if (!pfile_libretro_hero_identity(slot, name, heroClass, level) || heroClass != pack.pClass) {
		error = "Haven: the installed hero could not be verified.";
		return false;
	}
	return true;
}

bool pfile_libretro_multiplayer_hero_info(const std::string &path, std::string &name, uint8_t &heroClass, uint8_t &level, std::vector<uint8_t> &persistent)
{
	const char *password = gbIsSpawn ? PASSWORD_SPAWN_MULTI : PASSWORD_MULTI;
	auto archive = CreateSaveReader(std::string(path));
	if (!archive) return false;
	persistent.clear();
	for (const char *entry : { "hero", "heroitems" }) {
		std::size_t length = 0;
		int32_t error = 0;
		auto data = archive->ReadFile(entry, length, error);
		const bool isHero = std::string_view(entry) == "hero";
		if (error != 0 || !data || length == 0 || length > 1024 * 1024) {
			if (isHero) return false;
			continue;
		}
		const std::size_t decoded = codec_decode(data.get(), length, password);
		if (decoded == 0 || (isHero && decoded != sizeof(PlayerPack))) return false;
		if (isHero) {
			PlayerPack pack;
			std::memcpy(&pack, data.get(), sizeof(pack));
			const auto *end = static_cast<const char *>(std::memchr(pack.pName, 0, sizeof(pack.pName)));
			if (end == nullptr || pack.pName[0] == '\0') return false;
			name.assign(pack.pName, end - pack.pName);
			heroClass = pack.pClass;
			level = pack.pLevel;
			// Where the hero stands and when it was written are not the hero
			// (same rule as the haven's change detection).
			pack.dwLowDateTime = pack.dwHighDateTime = 0;
			pack.destAction = pack.destParam1 = pack.destParam2 = 0;
			pack.plrlevel = pack.px = pack.py = pack.targx = pack.targy = 0;
			const auto *bytes = reinterpret_cast<const uint8_t *>(&pack);
			persistent.insert(persistent.end(), bytes, bytes + sizeof(pack));
		} else {
			const auto *bytes = reinterpret_cast<const uint8_t *>(data.get());
			persistent.insert(persistent.end(), bytes, bytes + decoded);
		}
	}
	return true;
}

void pfile_libretro_export_multiplayer_hero(const std::string &path)
{
	if (MyPlayer == nullptr) throw std::runtime_error("No local hero to export.");
	struct PasswordScope {
		PasswordScope() { PasswordOverride = gbIsSpawn ? PASSWORD_SPAWN_MULTI : PASSWORD_MULTI; }
		~PasswordScope() { PasswordOverride = nullptr; }
	} scope;
	RemoveFile(path.c_str());
	SaveWriter writer(path);
	pfile_write_hero(writer, false);
}
#endif

#ifdef UNPACKED_SAVES
std::unique_ptr<std::byte[]> SaveReader::ReadFile(const char *filename, std::size_t &fileSize, int32_t &error)
{
	std::unique_ptr<std::byte[]> result;
	error = 0;
	const std::string path = dir_ + filename;
	uintmax_t size;
	if (!GetFileSize(path.c_str(), &size)) {
		error = 1;
		return nullptr;
	}
	fileSize = size;
	FILE *file = OpenFile(path.c_str(), "rb");
	if (file == nullptr) {
		error = 1;
		return nullptr;
	}
	result.reset(new std::byte[size]);
	if (std::fread(result.get(), size, 1, file) != 1) {
		std::fclose(file);
		error = 1;
		return nullptr;
	}
	std::fclose(file);
	return result;
}

bool SaveWriter::WriteFile(const char *filename, const std::byte *data, size_t size)
{
	const std::string path = dir_ + filename;
	FILE *file = OpenFile(path.c_str(), "wb");
	if (file == nullptr) {
		return false;
	}
	if (std::fwrite(data, size, 1, file) != 1) {
		std::fclose(file);
		return false;
	}
	std::fclose(file);
	return true;
}

void SaveWriter::RemoveHashEntries(bool (*fnGetName)(uint8_t, char *))
{
	char pszFileName[MaxMpqPathSize];

	for (uint8_t i = 0; fnGetName(i, pszFileName); i++) {
		RemoveHashEntry(pszFileName);
	}
}
#endif

std::optional<SaveReader> OpenSaveArchive(uint32_t saveNum)
{
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	if (SnapshotReadArchive != nullptr)
		return SaveReader(*SnapshotReadArchive);
#endif
#ifdef DEVILUTIONX_LIBRETRO
	if (!CheckpointReadPath.empty())
		return CreateSaveReader(std::string(CheckpointReadPath));
#endif
	auto result = CreateSaveReader(GetSavePath(saveNum));
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	if (!gbIsMultiplayer && SnapshotLevelTimelineActive && gbRunGame) {
		if (result)
			result->SetLevelOverlay(&SnapshotLevelTimeline);
		else
			result.emplace(SnapshotLevelTimeline);
	}
#endif
	return result;
}

std::optional<SaveReader> OpenStashArchive()
{
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	if (SnapshotReadArchive != nullptr)
		return SaveReader(*SnapshotReadArchive);
#endif
#ifdef DEVILUTIONX_LIBRETRO
	if (!CheckpointReadPath.empty())
		return CreateSaveReader(std::string(CheckpointReadPath));
#endif
	return CreateSaveReader(GetStashSavePath());
}

std::unique_ptr<std::byte[]> ReadArchive(SaveReader &archive, const char *pszName, size_t *pdwLen)
{
	int32_t error;
	std::size_t length;

	std::unique_ptr<std::byte[]> result = archive.ReadFile(pszName, length, error);
	if (error != 0)
		return nullptr;
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	if (archive.IsDecoded(pszName)) {
		if (pdwLen != nullptr) *pdwLen = length;
		return result;
	}
#endif

	std::size_t decodedLength = codec_decode(result.get(), length, pfile_get_password());
	if (decodedLength == 0)
		return nullptr;

	if (pdwLen != nullptr)
		*pdwLen = decodedLength;

	return result;
}

const char *pfile_get_password()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (PasswordOverride != nullptr)
		return PasswordOverride;
#endif
	if (gbIsSpawn)
		return gbIsMultiplayer ? PASSWORD_SPAWN_MULTI : PASSWORD_SPAWN_SINGLE;
	return gbIsMultiplayer ? PASSWORD_MULTI : PASSWORD_SINGLE;
}

#ifdef DEVILUTIONX_LIBRETRO
namespace {

constexpr size_t CheckpointEntryLimit = 8 * 1024 * 1024;
constexpr size_t CheckpointArchiveLimit = 16 * 1024 * 1024;

struct CheckpointEntry {
	std::unique_ptr<std::byte[]> data;
	size_t size;
};

void RequireCheckpointArchive(bool condition, const char *message)
{
	if (!condition)
		throw std::runtime_error(message);
}

CheckpointEntry ReadCheckpointEntry(SaveReader &archive, const char *name)
{
#ifndef UNPACKED_SAVES
	uint32_t number;
	RequireCheckpointArchive(archive.GetFileNumber(CalculateMpqFileHash(name), number), "A required checkpoint archive entry is missing.");
	int32_t error;
	const size_t unpacked = archive.GetUnpackedFileSize(number, error);
	RequireCheckpointArchive(error == 0 && unpacked > 0 && unpacked <= CheckpointEntryLimit, "Checkpoint archive entry has an invalid size.");
#endif
	size_t size = 0;
	auto data = ReadArchive(archive, name, &size);
	RequireCheckpointArchive(data != nullptr && size > 0 && size <= CheckpointEntryLimit, "Checkpoint archive entry cannot be decoded.");
	return { std::move(data), size };
}

void ValidateCheckpointPlayerEntry(const CheckpointEntry &entry)
{
	RequireCheckpointArchive(entry.size >= 16 && entry.size <= MAX_PLRS * 32768 + 4096
	        && LoadLE32(entry.data.get()) == 0x4C50504E && LoadLE16(entry.data.get() + 4) == 1,
	    "Invalid checkpoint player entry header.");
	const uint8_t slot = static_cast<uint8_t>(entry.data[6]);
	const uint8_t hellfire = static_cast<uint8_t>(entry.data[7]);
	const uint32_t mask = LoadLE32(entry.data.get() + 8);
	RequireCheckpointArchive(slot < MAX_PLRS && hellfire == (gbIsHellfire ? 1 : 0)
	        && (mask & (1U << slot)) != 0 && (mask & ~((1U << MAX_PLRS) - 1)) == 0
	        && LoadLE16(entry.data.get() + 12) == MAX_PLRS && LoadLE16(entry.data.get() + 14) == NumHotkeys,
	    "Invalid checkpoint player entry roster.");
	size_t offset = 16;
	for (unsigned player = 0; player < MAX_PLRS; ++player) {
		if ((mask & (1U << player)) == 0)
			continue;
		RequireCheckpointArchive(offset <= entry.size && entry.size - offset >= 5
		        && static_cast<uint8_t>(entry.data[offset]) == player,
		    "Invalid checkpoint player record header.");
		const uint32_t size = LoadLE32(entry.data.get() + offset + 1);
		offset += 5;
		RequireCheckpointArchive(size >= 1024 && size <= 32768 && size <= entry.size - offset,
		    "Invalid checkpoint player record length.");
		offset += size;
	}
	RequireCheckpointArchive(offset == entry.size, "Trailing data in checkpoint player entry.");
}

void ValidateCheckpointStashEntry(const CheckpointEntry &entry)
{
	RequireCheckpointArchive(entry.size >= 17 && entry.data[0] == std::byte { 0 }, "Invalid checkpoint stash entry.");
	const uint32_t pages = LoadLE32(entry.data.get() + 5);
	constexpr size_t PageSize = 4 + 10 * 10 * 2;
	RequireCheckpointArchive(pages <= 100 && size_t(pages) * PageSize <= entry.size - 17, "Invalid checkpoint stash page count.");
	size_t offset = 9;
	int previousPage = -1;
	uint16_t largestCell = 0;
	for (unsigned page = 0; page < pages; ++page) {
		const uint32_t index = LoadLE32(entry.data.get() + offset);
		RequireCheckpointArchive(index < 100 && static_cast<int>(index) > previousPage, "Invalid checkpoint stash page index.");
		previousPage = static_cast<int>(index);
		offset += 4;
		for (unsigned cell = 0; cell < 100; ++cell) {
			largestCell = std::max(largestCell, LoadLE16(entry.data.get() + offset));
			offset += 2;
		}
	}
	const uint32_t items = LoadLE32(entry.data.get() + offset);
	offset += 4;
	const size_t itemSize = gbIsHellfire ? 372 : 368;
	RequireCheckpointArchive(items <= 10000 && largestCell <= items && size_t(items) * itemSize == entry.size - offset - 4,
	    "Invalid checkpoint stash item count.");
	offset += size_t(items) * itemSize;
	RequireCheckpointArchive(LoadLE32(entry.data.get() + offset) < 100, "Invalid checkpoint current stash page.");
}

} // namespace

bool pfile_libretro_convert_stash(const std::string &source, bool sourceMultiplayer, const std::string &target, bool targetMultiplayer, std::string &error)
{
	// NelfePlay haven (11/12): the hero's stash travels as a native stash archive of the MULTIPLAYER form (entry
	// mpstashitems, multiplayer password), like hero.out; the haven plays it in the single player form. The entry is
	// decoded, checked like a checkpoint stash (pages, cells, item count of the edition), then encoded again.
	auto password = [](bool multiplayer) {
		return gbIsSpawn ? (multiplayer ? PASSWORD_SPAWN_MULTI : PASSWORD_SPAWN_SINGLE) : (multiplayer ? PASSWORD_MULTI : PASSWORD_SINGLE);
	};
	try {
		std::unique_ptr<std::byte[]> encoded;
		std::size_t encodedLength = 0;
		{
			auto archive = CreateSaveReader(std::string(source));
			RequireCheckpointArchive(archive.has_value(), "The stash is not a native archive.");
			std::size_t length = 0;
			int32_t readError = 0;
			auto data = archive->ReadFile(sourceMultiplayer ? "mpstashitems" : "spstashitems", length, readError);
			RequireCheckpointArchive(readError == 0 && data != nullptr && length > 0 && length <= CheckpointEntryLimit, "The stash archive has no stash.");
			const std::size_t decoded = codec_decode(data.get(), length, password(sourceMultiplayer));
			RequireCheckpointArchive(decoded > 0, "The stash cannot be decoded.");
			const CheckpointEntry entry { std::move(data), decoded };
			ValidateCheckpointStashEntry(entry);
			encodedLength = codec_get_encoded_len(decoded);
			encoded.reset(new std::byte[encodedLength]);
			std::memcpy(encoded.get(), entry.data.get(), decoded);
			codec_encode(encoded.get(), decoded, encodedLength, password(targetMultiplayer));
		}
		RemoveFile(target.c_str());
		SaveWriter writer(target);
		RequireCheckpointArchive(writer.WriteFile(targetMultiplayer ? "mpstashitems" : "spstashitems", encoded.get(), encodedLength), "The stash cannot be written.");
	} catch (const std::exception &e) {
		error = e.what();
		return false;
	}
	return true;
}

void pfile_set_checkpoint_read_path(const std::string &path)
{
	// Engine-thread-only routing. The coordinator restores this with an RAII
	// guard; normal hero and stash writers always retain their native paths.
	CheckpointReadPath = path;
}

bool pfile_checkpoint_reading()
{
#ifndef UNPACKED_SAVES
	if (SnapshotReadArchive != nullptr) return true;
#endif
	return !CheckpointReadPath.empty();
}

bool pfile_checkpoint_writing()
{
	return CheckpointWriting;
}

void pfile_validate_checkpoint(const std::string &path)
{
#ifdef UNPACKED_SAVES
	throw std::runtime_error("Campaign checkpoint archives require packed native saves.");
#else
	RequireCheckpointArchive(gbIsMultiplayer && !gbVanilla, "Campaign checkpoints require multiplayer DevilutionX saves.");
	std::uintmax_t archiveSize = 0;
	RequireCheckpointArchive(GetFileSize(path.c_str(), &archiveSize) && archiveSize > 0 && archiveSize <= CheckpointArchiveLimit,
	    "Checkpoint archive is missing or has an invalid size.");
	auto archive = CreateSaveReader(std::string(path));
	RequireCheckpointArchive(archive.has_value(), "Checkpoint archive cannot be reopened.");
	const auto format = ReadCheckpointEntry(*archive, "nelfeformat");
	RequireCheckpointArchive(format.size == 8 && LoadLE32(format.data.get()) == 0x4643504E
	        && LoadLE16(format.data.get() + 4) == 2
	        && static_cast<uint8_t>(format.data[6]) == ((gbIsHellfire ? 1 : 0) | (gbIsSpawn ? 2 : 0))
	        && format.data[7] == std::byte { 1 },
	    "Checkpoint native format does not preserve matching modern item identities.");
	const auto hero = ReadCheckpointEntry(*archive, "hero");
	RequireCheckpointArchive(hero.size == sizeof(PlayerPack), "Checkpoint hero size does not match this build.");
	const auto game = ReadCheckpointEntry(*archive, "game");
	const uint32_t expectedMagic = LoadLE32(gbIsHellfire ? (gbIsSpawn ? "SHLF" : "HELF") : (gbIsSpawn ? "SHAR" : "RETL"));
	RequireCheckpointArchive(game.size >= 4096 && LoadLE32(game.data.get()) == expectedMagic
	        && game.data[4] == std::byte { 0 } && LoadBE32(game.data.get() + 9) == 0
	        && LoadBE32(game.data.get() + 13) == DTYPE_TOWN,
	    "Checkpoint world is not a matching town snapshot.");
	const auto hotkeys = ReadCheckpointEntry(*archive, "hotkeys");
	RequireCheckpointArchive(hotkeys.size == 1 + NumHotkeys * 5 + 5 && static_cast<uint8_t>(hotkeys.data[0]) == NumHotkeys,
	    "Invalid checkpoint hotkeys entry.");
	const auto items = ReadCheckpointEntry(*archive, "heroitems");
	RequireCheckpointArchive(items.size == 1 + (NUM_INVLOC + InventoryGridCells + MaxBeltItems) * size_t(gbIsHellfire ? 372 : 368)
	        && static_cast<uint8_t>(items.data[0]) == (gbIsHellfire ? 1 : 0),
	    "Invalid checkpoint hero item entry.");
	ValidateCheckpointPlayerEntry(ReadCheckpointEntry(*archive, "nelfeplayers"));
	ValidateCheckpointStashEntry(ReadCheckpointEntry(*archive, "mpstashitems"));
	const auto stores = ReadCheckpointEntry(*archive, "nelfestores");
	const uint16_t storeItemSize = gbIsHellfire ? 372 : 368;
	RequireCheckpointArchive(stores.size == 32 + size_t(SMITH_ITEMS + 20 + WITCH_ITEMS + SMITH_PREMIUM_ITEMS + 1) * storeItemSize
	        && LoadLE32(stores.data.get()) == 0x5453504E && LoadLE16(stores.data.get() + 4) == 1
	        && static_cast<uint8_t>(stores.data[6]) == (gbIsHellfire ? 1 : 0) && stores.data[7] == std::byte { 0 },
	    "Invalid checkpoint store entry header.");
	size_t storeOffset = 8;
	for (uint16_t dimension : { uint16_t(SMITH_ITEMS), uint16_t(20), uint16_t(WITCH_ITEMS), uint16_t(SMITH_PREMIUM_ITEMS), uint16_t(1), storeItemSize }) {
		RequireCheckpointArchive(LoadLE16(stores.data.get() + storeOffset) == dimension, "Invalid checkpoint store entry dimensions.");
		storeOffset += 2;
	}
	RequireCheckpointArchive(LoadLE32(stores.data.get() + 20) <= SMITH_PREMIUM_ITEMS
	        && LoadLE32(stores.data.get() + 24) <= 255 && LoadLE32(stores.data.get() + 28) <= 255,
	    "Invalid checkpoint store entry levels.");
	const auto missiles = ReadCheckpointEntry(*archive, "additionalMissiles");
	RequireCheckpointArchive(missiles.size >= 8 && LoadLE32(missiles.data.get()) == 0
	        && LoadLE32(missiles.data.get() + 4) <= 100000
	        && size_t(LoadLE32(missiles.data.get() + 4)) * 180 == missiles.size - 8,
	    "Invalid checkpoint additional missile entry.");
#endif
}

void pfile_write_checkpoint(const std::string &path)
{
#ifdef UNPACKED_SAVES
	throw std::runtime_error("Campaign checkpoint archives require packed native saves.");
#else
	RequireCheckpointArchive(!path.empty() && !FileExists(path) && !DirectoryExists(path.c_str()), "Checkpoint archive must use a fresh staging path.");
	RequireCheckpointArchive(gbIsMultiplayer && !gbVanilla && MyPlayer != nullptr && gbRunGame
	        && currlevel == 0 && !setlevel && MyPlayer->HoldItem.isEmpty(),
	    "Campaign checkpoint requires an active multiplayer town game.");
	RequireCheckpointArchive(!CheckpointWriting && !pfile_checkpoint_reading(), "Nested checkpoint archive operation.");
	{
		struct WriteScope {
			WriteScope() { CheckpointWriting = true; }
			~WriteScope() { CheckpointWriting = false; }
		} writing;
		SaveWriter writer(path);
		// Checkpoints are pinned to this engine build. Keep engine item IDs,
		// bypassing lossy legacy/shareware conversions in every native entry.
		// The marker is mandatory before any checkpoint may be loaded.
		const size_t encodedSize = codec_get_encoded_len(8);
		auto format = std::make_unique<std::byte[]>(encodedSize);
		format[0] = std::byte { 'N' };
		format[1] = std::byte { 'P' };
		format[2] = std::byte { 'C' };
		format[3] = std::byte { 'F' };
		format[4] = std::byte { 2 };
		format[5] = std::byte { 0 };
		format[6] = static_cast<std::byte>((gbIsHellfire ? 1 : 0) | (gbIsSpawn ? 2 : 0));
		format[7] = std::byte { 1 }; // modern item IDs
		codec_encode(format.get(), 8, encodedSize, pfile_get_password());
		RequireCheckpointArchive(writer.WriteFile("nelfeformat", format.get(), encodedSize), "Cannot write checkpoint format marker.");
		pfile_write_hero(writer, /*writeGameData=*/true);
		SaveCheckpointPlayers(writer);
		SaveCheckpointStores(writer);
		// Write the current stash into the same staged archive even when its
		// native dirty flag is clear. Never clear or write the live stash file.
		SaveStash(writer);
	}
	// Native writers can report some failures only through their return value
	// or log. A fresh archive must decode every required entry before ACK.
	pfile_validate_checkpoint(path);
#endif
}
#endif

void pfile_write_hero(bool writeGameData)
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters())
		return;
#endif
	SaveWriter saveWriter = GetSaveWriter(gSaveNumber);
	pfile_write_hero(saveWriter, writeGameData);
}

#ifndef DISABLE_DEMOMODE
void pfile_write_hero_demo(int demo)
{
	std::string savePath = GetSavePath(gSaveNumber, StrCat("demo_", demo, "_reference_"));
	CopySaveFile(gSaveNumber, savePath);
	auto saveWriter = SaveWriter(savePath.c_str());
	pfile_write_hero(saveWriter, true);
}

HeroCompareResult pfile_compare_hero_demo(int demo, bool logDetails)
{
	std::string referenceSavePath = GetSavePath(gSaveNumber, StrCat("demo_", demo, "_reference_"));

	if (!FileExists(referenceSavePath.c_str()))
		return { HeroCompareResult::ReferenceNotFound, {} };

	std::string actualSavePath = GetSavePath(gSaveNumber, StrCat("demo_", demo, "_actual_"));
	{
		CopySaveFile(gSaveNumber, actualSavePath);
		SaveWriter saveWriter(actualSavePath.c_str());
		pfile_write_hero(saveWriter, true);
	}

	return CompareSaves(actualSavePath, referenceSavePath, logDetails);
}
#endif

void sfile_write_stash()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters())
		return;
#endif
	if (!Stash.dirty)
		return;

	SaveWriter stashWriter = GetStashWriter();

	SaveStash(stashWriter);

	Stash.dirty = false;
}

bool pfile_ui_set_hero_infos(bool (*uiAddHeroInfo)(_uiheroinfo *))
{
	memset(hero_names, 0, sizeof(hero_names));

	for (uint32_t i = 0; i < MAX_CHARACTERS; i++) {
		std::optional<SaveReader> archive = OpenSaveArchive(i);
		if (archive) {
			PlayerPack pkplr;
			if (ReadHero(*archive, &pkplr)) {
				_uiheroinfo uihero;
				uihero.saveNumber = i;
				strcpy(hero_names[i], pkplr.pName);
				bool hasSaveGame = ArchiveContainsGame(*archive);
				if (hasSaveGame)
					pkplr.bIsHellfire = gbIsHellfireSaveGame ? 1 : 0;

				Player &player = Players[0];

				UnPackPlayer(pkplr, player);
				LoadHeroItems(player);
				RemoveAllInvalidItems(player);
				CalcPlrInv(player, false);

				Game2UiPlayer(player, &uihero, hasSaveGame);
				uiAddHeroInfo(&uihero);
			}
		}
	}

	return true;
}

void pfile_ui_set_class_stats(HeroClass playerClass, _uidefaultstats *classStats)
{
	const ClassAttributes &classAttributes = GetClassAttributes(playerClass);
	classStats->strength = classAttributes.baseStr;
	classStats->magic = classAttributes.baseMag;
	classStats->dexterity = classAttributes.baseDex;
	classStats->vitality = classAttributes.baseVit;
}

uint32_t pfile_ui_get_first_unused_save_num()
{
	uint32_t saveNum;
	for (saveNum = 0; saveNum < MAX_CHARACTERS; saveNum++) {
		if (hero_names[saveNum][0] == '\0')
			break;
	}
	return saveNum;
}

bool pfile_ui_save_create(_uiheroinfo *heroinfo)
{
	PlayerPack pkplr;

	uint32_t saveNum = heroinfo->saveNumber;
	if (saveNum >= MAX_CHARACTERS)
		return false;
	heroinfo->saveNumber = saveNum;

	giNumberOfLevels = gbIsHellfire ? 25 : 17;

	SaveWriter saveWriter = GetSaveWriter(saveNum);
	saveWriter.RemoveHashEntries(GetFileName);
	CopyUtf8(hero_names[saveNum], heroinfo->name, sizeof(hero_names[saveNum]));

	Player &player = Players[0];
	CreatePlayer(player, heroinfo->heroclass);
	CopyUtf8(player._pName, heroinfo->name, PlayerNameLength);
	PackPlayer(pkplr, player);
	EncodeHero(saveWriter, &pkplr);
	Game2UiPlayer(player, heroinfo, false);
	if (!gbVanilla) {
		SaveHotkeys(saveWriter, player);
		SaveHeroItems(saveWriter, player);
	}

	return true;
}

bool pfile_delete_save(_uiheroinfo *heroInfo)
{
	uint32_t saveNum = heroInfo->saveNumber;
	if (saveNum < MAX_CHARACTERS) {
		hero_names[saveNum][0] = '\0';
		RemoveFile(GetSavePath(saveNum).c_str());
	}
	return true;
}

void pfile_read_player_from_save(uint32_t saveNum, Player &player)
{
	PlayerPack pkplr;
	{
		std::optional<SaveReader> archive = OpenSaveArchive(saveNum);
		if (!archive)
			app_fatal(_("Unable to open archive"));
		if (!ReadHero(*archive, &pkplr))
			app_fatal(_("Unable to load character"));

		gbValidSaveFile = ArchiveContainsGame(*archive);
		if (gbValidSaveFile)
			pkplr.bIsHellfire = gbIsHellfireSaveGame ? 1 : 0;
	}

	UnPackPlayer(pkplr, player);
	LoadHeroItems(player);
	RemoveAllInvalidItems(player);
	CalcPlrInv(player, false);
}

void pfile_save_level()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters()) return;
#endif
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	SnapshotLevelReadCacheValid = false;
	if (!gbIsMultiplayer && SnapshotLevelTimelineActive) {
		struct WriteScope {
			bool previous = CheckpointWriting;
			WriteScope() { CheckpointWriting = true; }
			~WriteScope() { CheckpointWriting = previous; }
		} writing;
		SaveWriter memory(SnapshotLevelTimeline);
		SaveLevel(memory);
		return;
	}
#endif
	SaveWriter saveWriter = GetSaveWriter(gSaveNumber);
	SaveLevel(saveWriter);
}

void pfile_convert_levels()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters()) return;
#endif
	SaveWriter saveWriter = GetSaveWriter(gSaveNumber);
	ConvertLevels(saveWriter);
}

void pfile_remove_temp_files()
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters())
		return;
#endif
	if (gbIsMultiplayer)
		return;
#if defined(DEVILUTIONX_LIBRETRO) && !defined(UNPACKED_SAVES)
	pfile_clear_snapshot_levels();
#endif
	SaveWriter saveWriter = GetSaveWriter(gSaveNumber);
	saveWriter.RemoveHashEntries(GetTempSaveNames);
}

void pfile_update(bool forceSave)
{
#ifdef DEVILUTIONX_LIBRETRO
	if (pfile_checkpoint_reading() || !RetroCheckpointMayPersistCharacters())
		return;
#endif
	static Uint32 prevTick;

	if (!gbIsMultiplayer)
		return;

	Uint32 tick = SDL_GetTicks();
	if (!forceSave && tick - prevTick <= 60000)
		return;

	prevTick = tick;
	pfile_write_hero();
	sfile_write_stash();
}

} // namespace devilution
