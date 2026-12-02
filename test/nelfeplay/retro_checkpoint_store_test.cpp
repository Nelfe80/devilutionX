#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_content.h"

#include <atomic>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace devilution::checkpoint;
namespace fs = std::filesystem;

namespace {

unsigned Checks = 0;

void Check(bool condition, const char *description)
{
	++Checks;
	if (!condition)
		throw std::runtime_error(description);
}

template <typename F>
void Rejects(F operation, const char *description)
{
	bool rejected = false;
	try {
		operation();
	} catch (const std::exception &) {
		rejected = true;
	}
	Check(rejected, description);
}

std::string HexDigest(const Digest &digest)
{
	const char *digits = "0123456789abcdef";
	std::string result;
	for (uint8_t value : digest) {
		result += digits[value >> 4];
		result += digits[value & 15];
	}
	return result;
}

void TestManifest()
{
	Manifest original;
	original.id = ParseId("0123456789abcdef0123456789abcdef");
	original.tick = 0xFEDCBA98;
	original.playerMask = 15;
	original.mode = 1;
	original.content = Hash(Bytes { 1, 2, 3 });
	original.build = CurrentBuild();
	for (unsigned seat = 0; seat < 4; ++seat) {
		const std::string name = "NelfeTest" + std::to_string(seat + 1);
		std::memcpy(original.players[seat].name.data(), name.data(), name.size());
		original.players[seat].heroClass = static_cast<uint8_t>(seat);
		original.parts[seat] = Hash(Bytes { static_cast<uint8_t>(seat) });
	}
	const Bytes encoded = EncodeManifest(original);
	const Manifest decoded = DecodeManifest(encoded);
	Check(EncodeManifest(decoded) == encoded, "manifest round trip lost fields");
	Check(decoded.id == original.id && decoded.tick == original.tick && decoded.content == original.content,
	    "manifest identity or tick mismatch");
	for (size_t size = 0; size < encoded.size(); ++size) {
		const Bytes truncated(encoded.begin(), encoded.begin() + size);
		Rejects([&] { DecodeManifest(truncated); }, "truncated manifest accepted");
	}
	auto changed = encoded;
	changed.push_back(0);
	Rejects([&] { DecodeManifest(changed); }, "manifest trailing data accepted");
	for (size_t offset : { size_t(0), size_t(4), size_t(62) }) {
		changed = encoded;
		changed[offset] ^= 0x80;
		Rejects([&] { DecodeManifest(changed); }, "wrong magic/format/build accepted");
	}
	for (uint8_t mask : { 0, 2, 16, 255 }) {
		changed = encoded;
		changed[28] = mask;
		Rejects([&] { DecodeManifest(changed); }, "invalid roster mask accepted");
	}
	changed = encoded;
	changed[29] = 4;
	Rejects([&] { DecodeManifest(changed); }, "invalid game mode accepted");
	for (unsigned seat = 0; seat < 4; ++seat) {
		const size_t start = 94 + seat * 33;
		changed = encoded;
		changed[start] = 0;
		Rejects([&] { DecodeManifest(changed); }, "empty active hero name accepted");
		changed = encoded;
		changed[start + 31] = 'x';
		Rejects([&] { DecodeManifest(changed); }, "unterminated hero name accepted");
		changed = encoded;
		changed[start + 32] = 6;
		Rejects([&] { DecodeManifest(changed); }, "invalid hero class accepted");
	}
	for (const std::string text : { "", "..", "../0123456789abcdef0123456789abcde", "0123456789abcdef0123456789abcdef/", "0123456789abcdef0123456789abcdeg", "0123456789ABCDEF0123456789ABCDEF" })
		Rejects([&] { ParseId(text); }, "invalid/path-like checkpoint ID accepted");
	Check(Hex(ParseId("0123456789abcdef0123456789abcdef")) == "0123456789abcdef0123456789abcdef", "ID round trip failed");
	Reader reader { encoded };
	reader.offset = std::numeric_limits<size_t>::max();
	uint8_t destination = 0;
	Rejects([&] { reader.Raw(&destination, 1); }, "overflowing reader offset accepted");
}

void TestFiles(const fs::path &root)
{
	const Id first = ParseId("0123456789abcdef0123456789abcdef");
	const Id second = ParseId("fedcba9876543210fedcba9876543210");
	const auto seat = SeatDirectory(root, first, 3);
	Check(seat == root / Hex(first) / "seat-3", "seat path is not contained in checkpoint root");
	Rejects([&] { SeatDirectory(root, first, 4); }, "invalid checkpoint seat accepted");
	fs::create_directories(seat);
	WriteFile(seat / "native.sv", Bytes { 1, 2, 3 });
	WriteFile(seat / "delta.bin", Bytes { 4, 5, 6 });
	WriteFile(seat / "metadata.bin", Bytes { 7, 8, 9 });
	const Digest initial = BundleDigest(seat);
	Check(BundleDigest(seat) == initial, "unchanged bundle digest differs");
	WriteFile(seat / "delta.bin", Bytes { 4, 5, 7 });
	Check(BundleDigest(seat) != initial, "bundle tampering undetected");
	WriteFile(seat / "delta.bin", Bytes { 4, 5, 6 });
	Check(BundleDigest(seat) == initial, "restored bundle digest differs");
	fs::remove(seat / "metadata.bin");
	Rejects([&] { BundleDigest(seat); }, "missing bundle part accepted");
	WriteFile(seat / "metadata.bin", {});
	Rejects([&] { BundleDigest(seat); }, "empty bundle part accepted");
	WriteFile(seat / "metadata.bin", Bytes { 7, 8, 9 });
	Rejects([&] { ReadFile(seat / "native.sv", 2); }, "file size bound ignored");
	Check(ReadFile(seat / "native.sv", 3) == Bytes({ 1, 2, 3 }), "bounded file read failed");
	fs::resize_file(seat / "metadata.bin", MaxFileSize + 1);
	Rejects([&] { BundleDigest(seat); }, "oversized bundle part accepted");
	WriteFile(seat / "metadata.bin", Bytes { 7, 8, 9 });

	WriteLatest(root, 3, first);
	Check(ReadLatest(root, 3) == first, "initial marker missing");
	// An interrupted staging write cannot change the active checkpoint marker.
	WriteFile(root / "latest-seat-3.tmp-interrupted", Bytes { 'x', 'y' });
	Check(ReadLatest(root, 3) == first, "uncommitted staging file changed marker");

	std::atomic<bool> stop { false };
	std::atomic<bool> invalid { false };
	std::thread reader([&] {
		while (!stop) {
			try {
				const Id id = ReadLatest(root, 3);
				if (id != first && id != second)
					invalid = true;
			} catch (...) {
				invalid = true;
			}
		}
	});
	try {
		for (unsigned i = 0; i < 20; ++i)
			WriteLatest(root, 3, i % 2 == 0 ? second : first);
	} catch (...) {
		stop = true;
		reader.join();
		throw;
	}
	stop = true;
	reader.join();
	Check(!invalid, "concurrent reader saw partial/missing commit marker");
	Check(ReadLatest(root, 3) == first, "last atomic marker is not complete");

#ifndef _WIN32
	// The native test runs as an ordinary account; this induces an actual disk
	// staging failure without modifying or deleting the previous commit marker.
	const auto permissions = fs::status(root).permissions();
	fs::permissions(root, fs::perms::owner_read | fs::perms::owner_exec);
	bool failed = false;
	try {
		WriteLatest(root, 3, second);
	} catch (const std::exception &) {
		failed = true;
	}
	fs::permissions(root, permissions);
	Check(failed, "read-only staging directory failed to reject marker write");
	Check(ReadLatest(root, 3) == first, "failed marker write destroyed previous checkpoint");
#endif
	WriteFile(root / "latest-seat-3", Bytes(33, '0'));
	Rejects([&] { ReadLatest(root, 3); }, "oversized marker accepted");
	WriteFile(root / "latest-seat-3", Bytes(31, '0'));
	Rejects([&] { ReadLatest(root, 3); }, "truncated marker accepted");
	WriteFile(root / "latest-seat-3", Bytes(32, '/'));
	Rejects([&] { ReadLatest(root, 3); }, "path-like marker accepted");
}

void Set32(Bytes &bytes, size_t offset, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}

void TestContent(const fs::path &root)
{
	const auto archive = root / "fixture.mpq";
	std::string reason;
	auto validate = [&](const Bytes &bytes) {
		WriteFile(archive, bytes);
		return devilution::ValidateContentArchive(archive, reason);
	};
	Check(!validate(Bytes(12, 0)), "truncated MPQ header accepted");
	Bytes original(128, 0);
	Set32(original, 0, 0x1A51504D);
	Check(!validate(original), "zero-table MPQ causing native crash accepted");
	Set32(original, 4, 32);
	Set32(original, 8, 128);
	Set32(original, 16, 32);
	Set32(original, 20, 64);
	Set32(original, 24, 2);
	Set32(original, 28, 1);
	Check(validate(original), "valid version 0 header rejected");
	Check(reason.empty(), "successful content check retained old error");
	for (const auto &change : { std::pair<size_t, uint32_t> { 4, 0 }, { 8, 129 }, { 16, 16 }, { 20, 120 }, { 24, 3 }, { 24, 0 }, { 28, 0 }, { 24, 0x80000000U }, { 20, 48 } }) {
		auto bytes = original;
		Set32(bytes, change.first, change.second);
		Check(!validate(bytes), "malformed MPQ header accepted");
	}
	auto bytes = original;
	bytes[12] = 2;
	Check(!validate(bytes), "unsupported MPQ version accepted");
	bytes = original;
	bytes[14] = 32;
	Check(!validate(bytes), "undefined MPQ sector shift accepted");
	bytes = original;
	bytes.insert(bytes.begin(), 512, 0);
	Check(validate(bytes), "aligned leading MPQ data rejected");
	bytes = original;
	Set32(bytes, 4, 44);
	bytes[12] = 1;
	Set32(bytes, 16, 48);
	Set32(bytes, 20, 80);
	Check(validate(bytes), "valid version 1 header rejected");
	bytes[40] = 1;
	Check(!validate(bytes), "out-of-bounds MPQ high offset accepted");
	bytes[40] = 0;
	Set32(bytes, 32, 127);
	Check(!validate(bytes), "out-of-bounds MPQ extended block table accepted");
	Set32(bytes, 32, 112);
	Check(validate(bytes), "valid MPQ extended block table rejected");
}

} // namespace

int main(int argc, char **argv)
{
	try {
		if (argc == 3 && std::string(argv[1]) == "--hash") {
			std::cout << HexDigest(HashFile(argv[2])) << ' ' << HexDigest(Hash(ReadFile(argv[2]))) << '\n';
			return 0;
		}
		if (argc == 3 && std::string(argv[1]) == "--content") {
			std::string reason;
			if (!devilution::ValidateContentArchive(argv[2], reason))
				throw std::runtime_error(reason);
			std::cout << "PASS: content archive header and table bounds\n";
			return 0;
		}
		if (argc != 2)
			throw std::runtime_error("Usage: retro_checkpoint_store_test TEMP_DIRECTORY");
		const fs::path root = argv[1];
		fs::create_directories(root);
		Check(HexDigest(Hash({})) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty vector mismatch");
		Check(HexDigest(Hash(Bytes { 'a', 'b', 'c' })) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 abc vector mismatch");
		Check(HexDigest(Hash(Bytes(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "SHA-256 million-a vector mismatch");
		TestManifest();
		TestFiles(root);
		TestContent(root);
		std::cout << "PASS: " << Checks << " checkpoint-store/content checks\n";
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
