#include "platform/libretro/retro_content.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>

namespace devilution {
namespace {

uint16_t Read16(const uint8_t *bytes)
{
	return uint16_t(bytes[0]) | (uint16_t(bytes[1]) << 8);
}

uint32_t Read32(const uint8_t *bytes)
{
	return uint32_t(Read16(bytes)) | (uint32_t(Read16(bytes + 2)) << 16);
}

uint64_t Read64(const uint8_t *bytes)
{
	return uint64_t(Read32(bytes)) | (uint64_t(Read32(bytes + 4)) << 32);
}

bool Fits(uint64_t offset, uint64_t count, uint64_t entrySize, uint64_t headerSize, uint64_t fileSize)
{
	return offset >= headerSize && offset <= fileSize && count <= (fileSize - offset) / entrySize;
}

} // namespace

bool ValidateContentArchive(const std::filesystem::path &path, std::string &reason)
{
	reason.clear();
	auto reject = [&reason](const char *message) {
		reason = message;
		return false;
	};
	std::error_code error;
	const uint64_t size = std::filesystem::file_size(path, error);
	if (error || size < 32)
		return reject("The selected MPQ is missing or truncated.");
	std::ifstream input(path, std::ios::binary);
	if (!input)
		return reject("The selected MPQ cannot be read.");

	// Original game archives start at offset zero. Also support the aligned
	// leading data accepted by libmpq, with bounded work for an invalid file.
	constexpr uint64_t MaxHeaderSearch = 1024 * 1024;
	const uint64_t searchEnd = std::min(size - 32, MaxHeaderSearch);
	std::array<uint8_t, 44> header {};
	for (uint64_t start = 0; start <= searchEnd; start += 512) {
		input.seekg(static_cast<std::streamoff>(start));
		input.read(reinterpret_cast<char *>(header.data()), 32);
		if (!input)
			return reject("The selected MPQ header cannot be read.");
		if (Read32(header.data()) != 0x1A51504D)
			continue;

		const uint16_t version = Read16(header.data() + 12);
		const uint32_t expectedHeaderSize = version == 0 ? 32 : 44;
		if (version > 1 || Read32(header.data() + 4) != expectedHeaderSize)
			return reject("The selected MPQ has an unsupported or damaged header.");
		const uint64_t available = size - start;
		if (available < expectedHeaderSize)
			return reject("The selected MPQ header is truncated.");
		if (Read16(header.data() + 14) > 16)
			return reject("The selected MPQ has an invalid sector size.");
		const uint32_t archiveSize = Read32(header.data() + 8);
		if (version == 0 && (archiveSize < expectedHeaderSize || archiveSize > available))
			return reject("The selected MPQ archive is truncated.");

		uint64_t hashOffset = Read32(header.data() + 16);
		uint64_t blockOffset = Read32(header.data() + 20);
		const uint32_t hashCount = Read32(header.data() + 24);
		const uint32_t blockCount = Read32(header.data() + 28);
		if (hashCount == 0 || (hashCount & (hashCount - 1)) != 0 || blockCount == 0)
			return reject("The selected MPQ has invalid file tables.");
		if (version == 1) {
			input.read(reinterpret_cast<char *>(header.data() + 32), 12);
			if (!input)
				return reject("The selected MPQ extended header is truncated.");
			hashOffset |= uint64_t(Read16(header.data() + 40)) << 32;
			blockOffset |= uint64_t(Read16(header.data() + 42)) << 32;
			const uint64_t extendedOffset = Read64(header.data() + 32);
			if (extendedOffset != 0 && !Fits(extendedOffset, blockCount, 2, expectedHeaderSize, available))
				return reject("The selected MPQ extended file table is out of bounds.");
		}
		const uint64_t tableLimit = version == 0 ? archiveSize : available;
		if (!Fits(hashOffset, hashCount, 16, expectedHeaderSize, tableLimit)
		    || !Fits(blockOffset, blockCount, 16, expectedHeaderSize, tableLimit))
			return reject("The selected MPQ file tables are truncated or out of bounds.");
		const uint64_t hashEnd = hashOffset + uint64_t(hashCount) * 16;
		const uint64_t blockEnd = blockOffset + uint64_t(blockCount) * 16;
		if (hashOffset < blockEnd && blockOffset < hashEnd)
			return reject("The selected MPQ file tables overlap.");
		return true;
	}
	return reject("The selected file does not contain a supported Diablo MPQ header.");
}

} // namespace devilution
