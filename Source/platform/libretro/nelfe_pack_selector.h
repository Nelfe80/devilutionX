#pragma once

// A local, operator-owned selector. Never read arbitrary paths from the pointer.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

namespace devilution {
inline std::filesystem::path SelectNelfePack(const std::filesystem::path &root)
{
	namespace fs = std::filesystem;
	const auto pointer = root / "active-pack.txt";
	const auto status = fs::symlink_status(pointer);
	if (status.type() == fs::file_type::not_found) {
		const auto legacy = root / "pack";
		return fs::is_directory(legacy) ? legacy : fs::path {};
	}
	// A malformed or broken pointer never silently selects another package.
	if (!fs::is_regular_file(status))
		return {};
	const auto size = fs::file_size(pointer);
	if (size < 32 || size > 34)
		return {};
	std::ifstream in(pointer, std::ios::binary);
	std::string id;
	if (!std::getline(in, id))
		return {};
	if (!id.empty() && id.back() == '\r')
		id.pop_back();
	if (id.size() != 32 || !std::all_of(id.begin(), id.end(), [](char c) {
		    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
	    }))
		return {};
	if (in.peek() != std::char_traits<char>::eof() || in.bad())
		return {};
	const auto packs = root / "packs";
	const auto version = packs / id;
	const auto payload = version / "payload";
	for (const auto &p : { packs, version, payload }) {
		if (!fs::is_directory(fs::symlink_status(p)))
			return {};
	}
	return payload;
}
} // namespace devilution
