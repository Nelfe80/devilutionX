/**
 * @file pfile.h
 *
 * Interface of the save game encoding functionality.
 */
#pragma once

#include <cstdint>
#ifdef DEVILUTIONX_LIBRETRO
#include <map>
#include <span>
#include <vector>
#endif

#include "DiabloUI/diabloui.h"
#include "player.h"

#ifdef UNPACKED_SAVES
#include "utils/file_util.h"
#else
#include "mpq/mpq_reader.hpp"
#include "mpq/mpq_writer.hpp"
#endif

namespace devilution {

#define MAX_CHARACTERS 99

extern bool gbValidSaveFile;

#ifdef UNPACKED_SAVES
struct SaveReader {
	explicit SaveReader(std::string &&dir)
	    : dir_(std::move(dir))
	{
	}

	const std::string &dir() const
	{
		return dir_;
	}

	std::unique_ptr<std::byte[]> ReadFile(const char *filename, std::size_t &fileSize, int32_t &error);

	bool HasFile(const char *path)
	{
		return ::devilution::FileExists((dir_ + path).c_str());
	}

private:
	std::string dir_;
};

struct SaveWriter {
	explicit SaveWriter(std::string &&dir)
	    : dir_(std::move(dir))
	{
	}

	bool WriteFile(const char *filename, const std::byte *data, size_t size);

	bool HasFile(const char *path)
	{
		return ::devilution::FileExists((dir_ + path).c_str());
	}

	void RenameFile(const char *from, const char *to)
	{
		::devilution::RenameFile((dir_ + from).c_str(), (dir_ + to).c_str());
	}

	void RemoveHashEntry(const char *path)
	{
		RemoveFile((dir_ + path).c_str());
	}

	void RemoveHashEntries(bool (*fnGetName)(uint8_t, char *));

private:
	std::string dir_;
};

#else
#ifdef DEVILUTIONX_LIBRETRO
// Snapshot entries are decoded native data, kept in memory without MPQ/codec
// churn. The ordinary filesystem-backed save interfaces retain their behavior.
using MemorySaveArchive = std::map<std::string, std::vector<std::byte>>;
class SaveReader {
public:
	SaveReader(MpqArchive &&archive)
	    : disk_(std::move(archive))
	{
	}
	explicit SaveReader(const MemorySaveArchive &archive)
	    : memory_(&archive)
	{
	}
	SaveReader(SaveReader &&) noexcept = default;
	SaveReader &operator=(SaveReader &&) noexcept = default;
	bool IsMemory() const { return memory_ != nullptr; }
	bool IsDecoded(std::string_view filename) const;
	bool UsesModernItemIds(std::string_view filename) const;
	void SetLevelOverlay(const MemorySaveArchive *archive) { levels_ = archive; }
	std::unique_ptr<std::byte[]> ReadFile(std::string_view filename, std::size_t &size, int32_t &error);
	bool HasFile(std::string_view filename) const;
	bool GetFileNumber(MpqFileHash hash, uint32_t &number) { return disk_ && disk_->GetFileNumber(hash, number); }
	std::size_t GetUnpackedFileSize(uint32_t number, int32_t &error) { return disk_->GetUnpackedFileSize(number, error); }

private:
	std::optional<MpqArchive> disk_;
	const MemorySaveArchive *memory_ = nullptr;
	const MemorySaveArchive *levels_ = nullptr;
};
class SaveWriter {
public:
	explicit SaveWriter(const char *path)
	    : disk_(std::make_unique<MpqWriter>(path))
	{
	}
	explicit SaveWriter(const std::string &path)
	    : SaveWriter(path.c_str())
	{
	}
	explicit SaveWriter(MemorySaveArchive &archive)
	    : memory_(&archive)
	{
	}
	SaveWriter(SaveWriter &&) noexcept = default;
	SaveWriter &operator=(SaveWriter &&) noexcept = default;
	bool IsMemory() const { return memory_ != nullptr; }
	bool HasFile(std::string_view filename) const;
	bool WriteFile(std::string_view filename, const std::byte *data, size_t size);
	void RemoveHashEntry(std::string_view filename);
	void RemoveHashEntries(bool (*getName)(uint8_t, char *));
	void RenameFile(std::string_view from, std::string_view to);

private:
	std::unique_ptr<MpqWriter> disk_;
	MemorySaveArchive *memory_ = nullptr;
};
#else
using SaveReader = MpqArchive;
using SaveWriter = MpqWriter;
#endif
#endif

/**
 * @brief Comparsion result of pfile_compare_hero_demo
 */
struct HeroCompareResult {
	enum Status : uint8_t {
		ReferenceNotFound,
		Same,
		Difference,
	};
	Status status;
	std::string message;
};

std::optional<SaveReader> OpenSaveArchive(uint32_t saveNum);
std::optional<SaveReader> OpenStashArchive();
const char *pfile_get_password();
std::unique_ptr<std::byte[]> ReadArchive(SaveReader &archive, const char *pszName, size_t *pdwLen = nullptr);
void pfile_write_hero(bool writeGameData = false);
#ifdef DEVILUTIONX_LIBRETRO
/** Writes a fresh staging archive and reopens every required entry to validate it. */
void pfile_write_checkpoint(const std::string &path);
/** Validates the matching edition, required native entries and bounded sizes. */
void pfile_validate_checkpoint(const std::string &path);
/** Engine-thread-only read override; pass an empty path to restore native reads. */
void pfile_set_checkpoint_read_path(const std::string &path);
bool pfile_checkpoint_reading();
/** True only while writing a fresh checkpoint, for lossless modern item IDs. */
bool pfile_checkpoint_writing();
#ifndef UNPACKED_SAVES
/** Capture the current native level in decoded memory entries. No disk writes. */
MemorySaveArchive pfile_capture_snapshot();
/** Route all native loads to the validated decoded archive (nullptr clears). */
void pfile_set_snapshot_read_archive(const MemorySaveArchive *archive);
bool pfile_snapshot_reading();
/** Retain the restored solo level timeline without writing native save files. */
void pfile_install_snapshot_levels(const MemorySaveArchive &archive);
void pfile_clear_snapshot_levels();
/** Read-only identity resolution; chooses a matching hero or an unused slot. */
uint32_t pfile_resolve_snapshot_hero(uint32_t preferred, bool multiplayer, std::string_view name, HeroClass heroClass);
/** Validate every variable native length/index before invoking LoadGame. */
void pfile_validate_snapshot_archive(const MemorySaveArchive &archive, bool multiplayer);
/** NelfePlay party entry: native hero files of the active edition and mode. */
std::string pfile_libretro_hero_path(uint32_t slot);
std::string pfile_libretro_stash_path();
bool pfile_libretro_hero_identity(uint32_t slot, std::string &name, uint8_t &heroClass, uint8_t &level);
/** Write the local hero (and the local stash) to a standalone native archive. */
void pfile_libretro_write_local_hero(const std::string &path);
void pfile_libretro_write_local_stash(const std::string &path);
/** NelfePlay haven (11/12): copy a native stash archive between the single player and multiplayer forms (entry name and password), checked. */
bool pfile_libretro_convert_stash(const std::string &source, bool sourceMultiplayer, const std::string &target, bool targetMultiplayer, std::string &error);
/** Create a level-1 hero in the first unused slot; MAX_CHARACTERS when full. */
uint32_t pfile_libretro_create_hero(std::string_view name, HeroClass heroClass);
/** NelfePlay haven: install a native multiplayer hero archive as the single player hero of a slot, renamed when asked. */
bool pfile_libretro_import_multiplayer_hero(const std::string &source, uint32_t slot, const std::string &rename, std::string &error);
/** NelfePlay haven: write the local hero as a native multiplayer hero archive (the adventure format). */
void pfile_libretro_export_multiplayer_hero(const std::string &path);
/** NelfePlay heroes: identity of a native multiplayer hero archive, and its persistent content (the hero without its position, for comparisons). */
bool pfile_libretro_multiplayer_hero_info(const std::string &path, std::string &name, uint8_t &heroClass, uint8_t &level, std::vector<uint8_t> &persistent);
#endif
#endif

#ifndef DISABLE_DEMOMODE
/**
 * @brief Save a reference game-state (save game) for the demo recording
 * @param demo that is recorded
 */
void pfile_write_hero_demo(int demo);
/**
 * @brief Compares the actual game-state (savegame) with a reference game-state (save game from demo recording)
 * @param demo for the comparsion
 * @param logDetails in case of a difference log details
 * @return The comparsion result.
 */
HeroCompareResult pfile_compare_hero_demo(int demo, bool logDetails);
#endif

void sfile_write_stash();
bool pfile_ui_set_hero_infos(bool (*uiAddHeroInfo)(_uiheroinfo *));
void pfile_ui_set_class_stats(HeroClass playerClass, _uidefaultstats *classStats);
uint32_t pfile_ui_get_first_unused_save_num();
bool pfile_ui_save_create(_uiheroinfo *heroinfo);
bool pfile_delete_save(_uiheroinfo *heroInfo);
void pfile_read_player_from_save(uint32_t saveNum, Player &player);
void pfile_save_level();
void pfile_convert_levels();
void pfile_remove_temp_files();
std::unique_ptr<std::byte[]> pfile_read(const char *pszName, size_t *pdwLen);
void pfile_update(bool forceSave);

} // namespace devilution
