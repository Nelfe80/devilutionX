#include "platform/libretro/retro_checkpoint_store.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace devilution::checkpoint {
namespace {

// Small, streaming SHA-256 implementation. Checkpoints use digests for complete
// file verification and cross-peer agreement; this is not peer authentication.
class Sha256 {
	std::array<uint32_t, 8> state_ { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	std::array<uint8_t, 64> block_ {};
	uint64_t size_ = 0;
	size_t used_ = 0;
	static uint32_t Rotate(uint32_t value, unsigned amount) { return (value >> amount) | (value << (32 - amount)); }
	void Compress()
	{
		constexpr uint32_t K[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
		};
		uint32_t w[64];
		for (size_t i = 0; i < 16; ++i)
			w[i] = uint32_t(block_[4 * i]) << 24 | uint32_t(block_[4 * i + 1]) << 16 | uint32_t(block_[4 * i + 2]) << 8 | block_[4 * i + 3];
		for (size_t i = 16; i < 64; ++i) {
			const uint32_t x = w[i - 15], y = w[i - 2];
			w[i] = w[i - 16] + (Rotate(x, 7) ^ Rotate(x, 18) ^ (x >> 3)) + w[i - 7] + (Rotate(y, 17) ^ Rotate(y, 19) ^ (y >> 10));
		}
		auto s = state_;
		for (size_t i = 0; i < 64; ++i) {
			const uint32_t t1 = s[7] + (Rotate(s[4], 6) ^ Rotate(s[4], 11) ^ Rotate(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
			const uint32_t t2 = (Rotate(s[0], 2) ^ Rotate(s[0], 13) ^ Rotate(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
			for (unsigned j = 7; j != 0; --j)
				s[j] = s[j - 1];
			s[4] += t1;
			s[0] = t1 + t2;
		}
		for (size_t i = 0; i < 8; ++i)
			state_[i] += s[i];
	}

public:
	void Update(const uint8_t *bytes, size_t size)
	{
		size_ += size;
		while (size != 0) {
			const auto count = std::min(size, block_.size() - used_);
			std::memcpy(block_.data() + used_, bytes, count);
			used_ += count;
			bytes += count;
			size -= count;
			if (used_ == block_.size()) {
				Compress();
				used_ = 0;
			}
		}
	}
	Digest Finish()
	{
		const uint64_t bits = size_ * 8;
		uint8_t pad = 0x80;
		Update(&pad, 1);
		pad = 0;
		while (used_ != 56)
			Update(&pad, 1);
		uint8_t length[8];
		for (size_t i = 0; i < 8; ++i)
			length[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
		Update(length, 8);
		Digest result {};
		for (size_t i = 0; i < 32; ++i)
			result[i] = static_cast<uint8_t>(state_[i / 4] >> (24 - 8 * (i % 4)));
		return result;
	}
};

void SyncDirectory(const std::filesystem::path &path)
{
#ifndef _WIN32
	const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY);
	if (fd < 0) throw std::runtime_error("Cannot open checkpoint directory for sync");
	const int result = fsync(fd);
	close(fd);
	if (result != 0) throw std::runtime_error("Cannot sync checkpoint directory");
#else
	(void)path; // MoveFileExW below requests write-through for the commit marker.
#endif
}
} // namespace

void Writer::U8(uint8_t value) { data.push_back(value); }
void Writer::U32(uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		U8(static_cast<uint8_t>(value >> (8 * i)));
}
void Writer::Raw(const void *source, size_t size)
{
	if (size == 0) return;
	const auto *bytes = static_cast<const uint8_t *>(source);
	data.insert(data.end(), bytes, bytes + size);
}
uint8_t Reader::U8()
{
	if (offset >= data.size()) throw std::runtime_error("Truncated checkpoint record");
	return data[offset++];
}
uint32_t Reader::U32()
{
	uint32_t value = 0;
	for (unsigned i = 0; i < 4; ++i)
		value |= uint32_t(U8()) << (8 * i);
	return value;
}
void Reader::Raw(void *destination, size_t size)
{
	if (offset > data.size() || size > data.size() - offset) throw std::runtime_error("Truncated checkpoint record");
	std::memcpy(destination, data.data() + offset, size);
	offset += size;
}
void Reader::End() const
{
	if (offset != data.size()) throw std::runtime_error("Unexpected checkpoint trailing data");
}
Digest Hash(const Bytes &bytes)
{
	Sha256 sha;
	sha.Update(bytes.data(), bytes.size());
	return sha.Finish();
}
Digest HashFile(const std::filesystem::path &path)
{
	std::ifstream input(path, std::ios::binary);
	if (!input) throw std::runtime_error("Cannot read checkpoint/content file: " + path.filename().string());
	Sha256 sha;
	std::array<uint8_t, 65536> block;
	while (input) {
		input.read(reinterpret_cast<char *>(block.data()), block.size());
		sha.Update(block.data(), static_cast<size_t>(input.gcount()));
	}
	if (!input.eof()) throw std::runtime_error("Checkpoint/content file read failed");
	return sha.Finish();
}
Digest CurrentBuild() { return Hash(Bytes(BuildIdentity, BuildIdentity + std::strlen(BuildIdentity))); }
std::string Hex(const Id &id)
{
	constexpr char Digits[] = "0123456789abcdef";
	std::string text;
	for (uint8_t value : id) {
		text += Digits[value >> 4];
		text += Digits[value & 15];
	}
	return text;
}
Id ParseId(const std::string &text)
{
	if (text.size() != 32) throw std::runtime_error("Invalid checkpoint identifier");
	Id result {};
	for (size_t i = 0; i < 32; ++i) {
		const char c = text[i];
		const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
		                                                                        : -1;
		if (digit < 0) throw std::runtime_error("Invalid checkpoint identifier");
		result[i / 2] = static_cast<uint8_t>((result[i / 2] << 4) | digit);
	}
	return result;
}
Id NewId()
{
	std::random_device random;
	Id id {};
	for (auto &value : id)
		value = static_cast<uint8_t>(random());
	// Mix a time value even on implementations with deterministic random_device.
	const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
	for (size_t i = 0; i < 8; ++i)
		id[i] ^= static_cast<uint8_t>(ticks >> (8 * i));
	return id;
}
Bytes EncodeManifest(const Manifest &manifest)
{
	Writer w;
	w.Raw("NPCM", 4);
	w.U32(FormatVersion);
	w.Array(manifest.id);
	w.U32(manifest.tick);
	w.U8(manifest.playerMask);
	w.U8(manifest.mode);
	w.Array(manifest.content);
	w.Array(manifest.build);
	for (const auto &player : manifest.players) {
		w.Array(player.name);
		w.U8(player.heroClass);
	}
	for (const auto &part : manifest.parts)
		w.Array(part);
	return w.data;
}
Manifest DecodeManifest(const Bytes &bytes)
{
	Reader r { bytes };
	char magic[4];
	r.Raw(magic, 4);
	if (std::memcmp(magic, "NPCM", 4) != 0 || r.U32() != FormatVersion) throw std::runtime_error("Unsupported checkpoint format");
	Manifest m;
	m.id = r.Array<16>();
	m.tick = r.U32();
	m.playerMask = r.U8();
	m.mode = r.U8();
	m.content = r.Array<32>();
	m.build = r.Array<32>();
	if ((m.playerMask & 1) == 0 || m.playerMask > 15 || m.mode > 3 || m.build != CurrentBuild()) throw std::runtime_error("Checkpoint roster, mode or core release is incompatible");
	for (unsigned slot = 0; slot < 4; ++slot) {
		auto &p = m.players[slot];
		p.name = r.Array<32>();
		p.heroClass = r.U8();
		if ((m.playerMask & (1U << slot)) != 0 && (p.name[0] == 0 || p.name[31] != 0 || p.heroClass > 5)) throw std::runtime_error("Invalid checkpoint character identity");
	}
	for (auto &part : m.parts)
		part = r.Array<32>();
	r.End();
	return m;
}
Bytes ReadFile(const std::filesystem::path &path, size_t limit)
{
	const auto size = std::filesystem::file_size(path);
	if (size > limit) throw std::runtime_error("Checkpoint file exceeds its limit");
	Bytes bytes(static_cast<size_t>(size));
	std::ifstream file(path, std::ios::binary);
	if (!file || (size != 0 && !file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size)))) throw std::runtime_error("Cannot read checkpoint file");
	return bytes;
}
void SyncFile(const std::filesystem::path &path)
{
#ifdef _WIN32
	const int fd = _wopen(path.c_str(), _O_RDWR | _O_BINARY);
	if (fd < 0) throw std::runtime_error("Cannot open checkpoint file for sync");
	const int result = _commit(fd);
	_close(fd);
#else
	const int fd = open(path.c_str(), O_RDONLY);
	if (fd < 0) throw std::runtime_error("Cannot open checkpoint file for sync");
	const int result = fsync(fd);
	close(fd);
#endif
	if (result != 0) throw std::runtime_error("Cannot sync checkpoint file");
}
void WriteFile(const std::filesystem::path &path, const Bytes &bytes)
{
	std::ofstream file(path, std::ios::binary | std::ios::trunc);
	file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	file.flush();
	if (!file) throw std::runtime_error("Cannot write checkpoint file");
	file.close();
	if (!file) throw std::runtime_error("Cannot close checkpoint file");
	SyncFile(path);
}
void AtomicWrite(const std::filesystem::path &path, const Bytes &bytes)
{
	std::filesystem::create_directories(path.parent_path());
	const std::filesystem::path temporary = path.string() + ".tmp-" + Hex(NewId());
	WriteFile(temporary, bytes);
#ifdef _WIN32
	if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("Cannot commit checkpoint marker");
#else
	std::filesystem::rename(temporary, path);
#endif
	SyncDirectory(path.parent_path());
}
void CommitDirectory(const std::filesystem::path &staging, const std::filesystem::path &destination)
{
	std::filesystem::create_directories(destination.parent_path());
#ifdef _WIN32
	if (!MoveFileExW(staging.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH))
		throw std::runtime_error("Cannot commit checkpoint directory");
#else
	std::filesystem::rename(staging, destination);
#endif
	SyncDirectory(destination);
	SyncDirectory(destination.parent_path());
	SyncDirectory(destination.parent_path().parent_path());
	SyncDirectory(destination.parent_path().parent_path().parent_path());
}
Digest BundleDigest(const std::filesystem::path &directory)
{
	Writer w;
	for (const char *name : { "native.sv", "delta.bin", "metadata.bin" }) {
		const auto path = directory / name;
		const auto size = std::filesystem::file_size(path);
		if (size == 0 || size > MaxFileSize) throw std::runtime_error("Checkpoint part has invalid size");
		w.Raw(name, std::strlen(name) + 1);
		w.U32(static_cast<uint32_t>(size));
		w.Array(HashFile(path));
	}
	return Hash(w.data);
}
std::filesystem::path SeatDirectory(const std::filesystem::path &root, const Id &id, uint8_t seat)
{
	if (seat > 3) throw std::runtime_error("Invalid checkpoint seat");
	return root / Hex(id) / ("seat-" + std::to_string(seat));
}
Id ReadLatest(const std::filesystem::path &root, uint8_t seat)
{
	const auto bytes = ReadFile(root / ("latest-seat-" + std::to_string(seat)), 32);
	return ParseId(std::string(bytes.begin(), bytes.end()));
}
void WriteLatest(const std::filesystem::path &root, uint8_t seat, const Id &id)
{
	const auto text = Hex(id);
	AtomicWrite(root / ("latest-seat-" + std::to_string(seat)), Bytes(text.begin(), text.end()));
}
} // namespace devilution::checkpoint
