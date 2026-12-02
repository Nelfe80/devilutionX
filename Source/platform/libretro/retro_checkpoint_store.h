#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace devilution::checkpoint {

using Bytes = std::vector<uint8_t>;
using Digest = std::array<uint8_t, 32>;
using Id = std::array<uint8_t, 16>;
constexpr uint32_t FormatVersion = 2;
constexpr size_t MaxFileSize = 32 * 1024 * 1024;
constexpr char BuildIdentity[] = "d24bfccda69f1245ca85b355f4e1037db1613e15:nelfeplay-town-checkpoint-2";

struct Writer {
	Bytes data;
	void U8(uint8_t value);
	void U32(uint32_t value);
	void Raw(const void *source, size_t size);
	template <size_t N>
	void Array(const std::array<uint8_t, N> &value) { Raw(value.data(), N); }
};

struct Reader {
	const Bytes &data;
	size_t offset = 0;
	uint8_t U8();
	uint32_t U32();
	void Raw(void *destination, size_t size);
	template <size_t N>
	std::array<uint8_t, N> Array()
	{
		std::array<uint8_t, N> result {};
		Raw(result.data(), N);
		return result;
	}
	void End() const;
};

struct Identity {
	std::array<uint8_t, 32> name {};
	uint8_t heroClass = 0;
	bool operator==(const Identity &other) const { return name == other.name && heroClass == other.heroClass; }
};

struct Manifest {
	Id id {};
	uint32_t tick = 0;
	uint8_t playerMask = 0;
	uint8_t mode = 0; // bit 0: shareware, bit 1: Hellfire
	Digest content {};
	Digest build {};
	std::array<Identity, 4> players {};
	std::array<Digest, 4> parts {};
};

Digest Hash(const Bytes &bytes);
Digest HashFile(const std::filesystem::path &path);
Digest CurrentBuild();
std::string Hex(const Id &id);
Id ParseId(const std::string &text);
Id NewId();
Bytes EncodeManifest(const Manifest &manifest);
Manifest DecodeManifest(const Bytes &bytes);
Bytes ReadFile(const std::filesystem::path &path, size_t limit = MaxFileSize);
void WriteFile(const std::filesystem::path &path, const Bytes &bytes);
void AtomicWrite(const std::filesystem::path &path, const Bytes &bytes);
void SyncFile(const std::filesystem::path &path);
void CommitDirectory(const std::filesystem::path &staging, const std::filesystem::path &destination);
Digest BundleDigest(const std::filesystem::path &directory);
std::filesystem::path SeatDirectory(const std::filesystem::path &root, const Id &id, uint8_t seat);
Id ReadLatest(const std::filesystem::path &root, uint8_t seat);
void WriteLatest(const std::filesystem::path &root, uint8_t seat, const Id &id);

} // namespace devilution::checkpoint
