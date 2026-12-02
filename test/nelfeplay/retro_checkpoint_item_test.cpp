// Use in-memory SaveReader/SaveWriter adapters, but the actual SaveItem,
// LoadItemData and save encryption codec. No game assets are required.
#define UNPACKED_SAVES
#include "../../Source/loadsave.cpp"

#include <iostream>

namespace devilution {

bool gbIsHellfire = false;
bool gbIsSpawn = false;

namespace {
bool CheckpointMode = false;
std::vector<std::byte> EncodedItem;
} // namespace

bool pfile_checkpoint_writing() { return CheckpointMode; }
bool pfile_checkpoint_reading() { return CheckpointMode; }
const char *pfile_get_password() { return "lshbkfg1"; }

// The engine's implementation returns immediately in multiplayer, before
// changing an item; preserve that behavior without pulling in unrelated UI.
void UpdateHellfireFlag(Item &, const char *) { }
[[noreturn]] void app_fatal(std::string_view message) { throw std::runtime_error(std::string(message)); }

bool SaveWriter::WriteFile(const char *, const std::byte *bytes, size_t size)
{
	EncodedItem.assign(bytes, bytes + size);
	return true;
}

std::unique_ptr<std::byte[]> ReadArchive(SaveReader &, const char *, size_t *size)
{
	auto bytes = std::make_unique<std::byte[]>(EncodedItem.size());
	std::copy(EncodedItem.begin(), EncodedItem.end(), bytes.get());
	*size = codec_decode(bytes.get(), EncodedItem.size(), pfile_get_password());
	if (*size == 0)
		throw std::runtime_error("Encoded fixture could not be decoded.");
	return bytes;
}

namespace {

void Require(bool condition, const char *description)
{
	if (!condition)
		throw std::runtime_error(description);
}

Item RoundTrip(const Item &item)
{
	const size_t size = gbIsHellfire ? HellfireItemSaveSize : DiabloItemSaveSize;
	SaveWriter archive(std::string("memory"));
	{
		SaveHelper writer(archive, "item", size);
		SaveItem(writer, item);
		Require(writer.Position() == size, "Native item record length changed.");
	}
	LoadHelper reader(std::optional<SaveReader>(SaveReader(std::string("memory"))), "item");
	Item restored;
	LoadItemData(reader, restored);
	Require(reader.Position() == size, "Item record was not consumed exactly.");
	return restored;
}

void RequireSameItem(const Item &before, const Item &after)
{
	Require(before.IDidx == after.IDidx && before._itype == after._itype,
	    "Checkpoint changed an item's identity or type.");
	Require(before._iSeed == after._iSeed && before._iCreateInfo == after._iCreateInfo
	        && before._iSpell == after._iSpell && before._iCharges == after._iCharges
	        && before._iMaxCharges == after._iMaxCharges && before._iDurability == after._iDurability
	        && before._iMaxDur == after._iMaxDur && before._ivalue == after._ivalue
	        && before._iIvalue == after._iIvalue && before._iIdentified == after._iIdentified
	        && before._iMagical == after._iMagical,
	    "Checkpoint changed item gameplay fields.");
	Require(std::strcmp(before._iName, after._iName) == 0 && std::strcmp(before._iIName, after._iIName) == 0,
	    "Checkpoint changed an item name.");
}

void RunTests()
{
	Item phasing;
	phasing.IDidx = static_cast<_item_indexes>(101);
	phasing._itype = ItemType::Misc;
	phasing._iMiscId = IMISC_SCROLL;
	phasing._iSpell = SpellID::Phasing;
	phasing._iSeed = 0x1234FACE;
	phasing._iCreateInfo = CF_WITCH | 6;
	phasing._ivalue = 200;
	phasing._iIvalue = 200;
	phasing._iIdentified = true;
	std::strcpy(phasing._iName, "Scroll of Phasing");
	std::strcpy(phasing._iIName, "Scroll of Phasing");

	// Reproduce the actual candidate9 defect, while keeping legacy native save
	// behavior unchanged: Diablo shareware's old ID remap produces Infravision.
	gbIsSpawn = true;
	gbIsHellfire = gbIsHellfireSaveGame = false;
	CheckpointMode = false;
	Require(RoundTrip(phasing).IDidx == 100, "Legacy shareware mapping unexpectedly changed.");
	gbIsSpawn = false;
	RequireSameItem(phasing, RoundTrip(phasing));

	size_t profiles = 0;
	for (bool spawn : { false, true }) {
		for (bool hellfire : { false, true }) {
			gbIsSpawn = spawn;
			gbIsHellfire = gbIsHellfireSaveGame = hellfire;
			CheckpointMode = true;
			RequireSameItem(phasing, RoundTrip(phasing));
			// Check every current engine ID through the real serialized layout.
			// Checkpoints must not depend on lossy legacy numbering in any mode.
			for (int id = 0; id <= IDI_LAST; ++id) {
				Item item = phasing;
				item.IDidx = static_cast<_item_indexes>(id);
				RequireSameItem(item, RoundTrip(item));
			}
			++profiles;
		}
	}
	std::cout << "PASS: actual native item codec preserves modern checkpoint identities in " << profiles
	          << " Diablo/Hellfire/full/shareware profiles; Phasing regression and all "
	          << (IDI_LAST + 1) << " engine IDs; ordinary native remapping unchanged\n";
}

} // namespace
} // namespace devilution

int main()
{
	try {
		devilution::RunTests();
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
