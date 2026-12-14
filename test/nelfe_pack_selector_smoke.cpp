#include "platform/libretro/nelfe_pack_selector.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>

int main(int argc, char **argv)
{
	namespace fs = std::filesystem;
	assert(argc == 2);
	const auto root = fs::absolute(argv[1]);
	assert(fs::create_directory(root));
	fs::create_directory(root / "pack");
	assert(devilution::SelectNelfePack(root) == root / "pack");
	const std::string id(32, 'a');
	const std::string other(32, 'b');
	const auto payload = root / "packs" / id / "payload";
	const auto otherPayload = root / "packs" / other / "payload";
	fs::create_directories(payload);
	fs::create_directories(otherPayload);
	auto write = [&](const std::string &value) {
		std::ofstream out(root / "active-pack.txt", std::ios::binary | std::ios::trunc);
		out << value;
		assert(out.good());
	};
	write(id + "\n");
	assert(devilution::SelectNelfePack(root) == payload);
	write(other + "\r\n");
	assert(devilution::SelectNelfePack(root) == otherPayload);
	write("../pack\n");
	assert(devilution::SelectNelfePack(root).empty());
	write(id + "\n\n");
	assert(devilution::SelectNelfePack(root).empty());
	write(std::string(32, 'c') + "\n");
	assert(devilution::SelectNelfePack(root).empty());
	fs::remove(root / "active-pack.txt");
	assert(devilution::SelectNelfePack(root) == root / "pack");
	fs::remove_all(root);
}
