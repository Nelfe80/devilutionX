// Pure tests of the NelfePlay party formats (group bundle, seat package,
// seat part, names). No game data and no engine are needed.
#include "platform/libretro/retro_party_codec.h"

#include <array>
#include <cstring>
#include <string>
#include <iostream>
#include <stdexcept>

using namespace devilution::party;
using devilution::checkpoint::CurrentBuild;
using devilution::checkpoint::Hash;

namespace {

unsigned Checks = 0;

void Check(bool condition, const char *description)
{
	++Checks;
	if (!condition) throw std::runtime_error(description);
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

Bytes Pattern(size_t size, uint8_t seed)
{
	Bytes bytes(size);
	for (size_t i = 0; i < size; ++i)
		bytes[i] = static_cast<uint8_t>((i * 31 + seed) & 255);
	return bytes;
}

RosterEntry Hero(uint8_t seat, const char *name, uint8_t cls, uint8_t level)
{
	RosterEntry entry;
	entry.owner = std::string("account-") + name;
	entry.seat = seat;
	entry.name = name;
	entry.heroClass = cls;
	entry.level = level;
	entry.hero = Pattern(2000 + seat, seat);
	entry.stash = seat == 2 ? Bytes {} : Pattern(500, static_cast<uint8_t>(seat + 7));
	return entry;
}

Bundle SampleBundle()
{
	Bundle b;
	b.branch = "0123456789abcdef0123456789abcdef";
	b.generation = 7;
	b.build = CurrentBuild();
	b.content = Hash(Pattern(64, 3));
	b.mode = 0;
	b.game.difficulty = 1;
	b.game.tickRate = 20;
	b.hasWorld = true;
	for (size_t i = 0; i < b.checkpoint.size(); ++i)
		b.checkpoint[i] = static_cast<uint8_t>(i * 9);
	b.manifest = Pattern(300, 1);
	for (uint8_t slot = 0; slot < 3; ++slot)
		b.world.push_back({ "account-" + std::to_string(slot), slot == 2 ? "account-absent" : "", slot, static_cast<uint8_t>(slot + 1), Pattern(120, slot), Pattern(400000 + slot, static_cast<uint8_t>(slot * 5)) });
	b.roster = { Hero(1, "player", 0, 12), Hero(2, "rogue_b", 1, 9), Hero(3, "sorc.c", 2, 10), Hero(4, "absent", 0, 3) };
	return b;
}

void BundleRoundTrip()
{
	const auto original = SampleBundle();
	const auto file = EncodeBundle(original);
	Check(file.size() < 400000, "the bundle is compressed");
	const auto back = DecodeBundle(file);
	Check(back.generation == 7 && back.build == original.build && back.content == original.content, "header survives");
	Check(back.game.difficulty == 1 && back.game.tickRate == 20 && back.game.fullQuests == 1, "game settings survive");
	Check(back.hasWorld && back.checkpoint == original.checkpoint && back.manifest == original.manifest, "world identity survives");
	Check(back.world.size() == 3, "three world parts");
	for (size_t i = 0; i < 3; ++i)
		Check(static_cast<size_t>(back.world[i].slot) == i && static_cast<size_t>(back.world[i].seat) == i + 1 && back.world[i].engine == original.world[i].engine
		        && back.world[i].metadata == original.world[i].metadata,
		    "world part bytes survive");
	Check(back.roster.size() == 4 && back.roster[3].name == "absent" && back.roster[1].stash.empty(), "roster with an absent seat survives");
	Check(back.world[2].owner == "account-2" && back.roster[0].owner == "account-player", "player identities survive");
	Check(back.branch == original.branch && back.world[2].heritage == "account-absent" && back.world[0].heritage.empty(), "branch and heritage survive");
	for (size_t i = 0; i < 4; ++i)
		Check(back.roster[i].hero == original.roster[i].hero && back.roster[i].heroClass == original.roster[i].heroClass, "hero archives survive");
	Check(EncodeBundle(back) == file, "encoding is deterministic");

	Bundle heroesOnly;
	heroesOnly.generation = 1;
	heroesOnly.roster = { Hero(1, "player", 2, 1) };
	const auto small = DecodeBundle(EncodeBundle(heroesOnly));
	Check(!small.hasWorld && small.world.empty() && small.roster.size() == 1, "a bundle may hold heroes without a world");
}

void BundleVersion1()
{
	// A group file written by nelfeplay.4 (no identities) is still read.
	devilution::checkpoint::Writer w;
	w.Raw("NPAB", 4);
	w.U32(3);
	w.Array(CurrentBuild());
	w.Array(Hash(Pattern(64, 3)));
	w.U8(0);
	for (uint8_t value : { 0, 20, 0, 0, 0, 1, 1 })
		w.U8(value);
	w.U8(0); // no world
	w.U8(1);
	w.U8(2);
	std::array<uint8_t, 32> name {};
	std::memcpy(name.data(), "rogue_b", 7);
	w.Array(name);
	w.U8(1);
	w.U8(9);
	const auto hero = Pattern(300, 1);
	w.U32(static_cast<uint32_t>(hero.size()));
	w.Raw(hero.data(), hero.size());
	w.U32(0);
	const auto old = DecodeBundle(Pack("NPAZ", w.data));
	Check(old.generation == 3 && old.roster.size() == 1 && old.roster[0].owner.empty() && old.roster[0].name == "rogue_b" && old.roster[0].seat == 2 && old.branch.empty(), "a nelfeplay.4 bundle is read without identities");
	Check(DecodeBundle(EncodeBundle(old)).roster[0].hero == hero, "a nelfeplay.4 bundle is rewritten in the current format");
}

void BundleRejects()
{
	const auto file = EncodeBundle(SampleBundle());
	Rejects([&] { DecodeBundle(Bytes(file.begin(), file.begin() + file.size() / 2)); }, "truncated bundle is refused");
	auto flipped = file;
	flipped[flipped.size() - 10] ^= 0x40;
	Rejects([&] { DecodeBundle(flipped); }, "corrupted bundle is refused");
	auto wrongMagic = file;
	wrongMagic[0] = 'X';
	Rejects([&] { DecodeBundle(wrongMagic); }, "foreign file is refused");
	auto digest = file;
	digest[14] ^= 1;
	Rejects([&] { DecodeBundle(digest); }, "a wrong raw digest is refused");
	Rejects([&] { DecodeBundle(Bytes {}); }, "empty file is refused");
	Rejects([&] { DecodePackage(file); }, "a bundle is not a seat package");
	Bundle badSlot = SampleBundle();
	badSlot.world[1].slot = 2;
	Rejects([&] { DecodeBundle(EncodeBundle(badSlot)); }, "non contiguous slots are refused");
	Bundle badSeat = SampleBundle();
	badSeat.roster[0].seat = 9;
	Rejects([&] { DecodeBundle(EncodeBundle(badSeat)); }, "invalid roster seat is refused");
}

void PackagesAndParts()
{
	SeatPackage resume;
	resume.resume = true;
	resume.hero = Hero(2, "rogue_b", 1, 9);
	resume.checkpoint[0] = 0xAB;
	resume.manifest = Pattern(300, 2);
	resume.metadata = Pattern(110, 4);
	resume.engine = Pattern(250000, 6);
	const auto back = DecodePackage(EncodePackage(resume));
	Check(back.resume && back.hero && back.hero->name == "rogue_b" && back.hero->seat == 2 && back.hero->owner == "account-rogue_b", "resume package identity survives");
	Check(back.checkpoint == resume.checkpoint && back.engine == resume.engine && back.metadata == resume.metadata && back.manifest == resume.manifest, "resume package bytes survive");

	SeatPackage fresh;
	const auto empty = DecodePackage(EncodePackage(fresh));
	Check(!empty.resume && !empty.hero, "a new seat package carries nothing");

	SeatPart part;
	part.slot = 3;
	part.checkpoint[15] = 0x11;
	part.hero = Hero(4, "player", 2, 30);
	part.hero.heritage = "account-before";
	part.manifest = Pattern(300, 9);
	part.metadata = Pattern(100, 8);
	part.engine = Pattern(500000, 7);
	const auto partBack = DecodePart(EncodePart(part));
	Check(partBack.slot == 3 && partBack.checkpoint == part.checkpoint && partBack.hero.level == 30 && partBack.engine == part.engine && partBack.hero.owner == "account-player" && partBack.hero.heritage == "account-before", "seat part survives");
	SeatPart badPart = part;
	badPart.slot = 4;
	Rejects([&] { DecodePart(EncodePart(badPart)); }, "a fifth native slot is refused");
	SeatPart noHero = part;
	noHero.hero.hero.clear();
	Rejects([&] { DecodePart(EncodePart(noHero)); }, "a part without hero archive is refused");
}

void Names()
{
	Check(SanitizeName("player") == "player", "plain name kept");
	Check(SanitizeName("Joueur Un/2") == "JoueurUn2", "spaces and reserved characters removed");
	Check(SanitizeName("\xC3\xA9lodie") == "lodie", "non basic latin removed");
	Check(SanitizeName("abcdefghijklmnopqrstuvwxyz").size() == 15, "15 characters at most");
	Check(SanitizeName("").empty(), "empty stays empty");
	Check(std::string(ClassName(2)) == "sorcerer" && std::string(ClassName(9)) == "unknown", "class names");
	Check(JsonText("a\"b\\c\n") == "\"a\\\"b\\\\c \"", "JSON text escaping");
	Check(HexDigest(Hash(Bytes {})) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 hex");
}

} // namespace

int main()
{
	try {
		BundleRoundTrip();
		BundleVersion1();
		BundleRejects();
		PackagesAndParts();
		Names();
	} catch (const std::exception &error) {
		std::cerr << "FAIL after " << Checks << " checks: " << error.what() << '\n';
		return 1;
	}
	std::cout << "PASS: " << Checks << " party codec checks\n";
	return 0;
}
