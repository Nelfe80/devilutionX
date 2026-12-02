// Exercise the real NPDL serializer and its private delta containers without
// loading game assets. Unused engine code is discarded by the linker.
#include "../../Source/msg.cpp"

#include <iostream>

namespace devilution {

bool gbIsHellfire = false;
bool gbIsSpawn = false;
bool gbIsMultiplayer = true;
bool gbRunGame = true;
Player *MyPlayer = nullptr;
dungeon_type leveltype = DTYPE_TOWN;
Monster Monsters[MaxMonsters];
int ActiveMonsters[MaxMonsters];
size_t ActiveMonsterCount = 0;
uint8_t AutomapView[DMAXX][DMAXY];
Portal Portals[MAXPORTAL];
Quest Quests[MAXQUESTS];
QuestData QuestsData[MAXQUESTS];
std::vector<ItemData> AllItemsList;
bool UseMultiplayerQuests() { return false; }

namespace {

void Require(bool condition, const char *description)
{
	if (!condition)
		throw std::runtime_error(description);
}

void RejectUnchanged(const std::vector<std::byte> &bytes, const std::vector<std::byte> &expected)
{
	std::string error;
	Require(!ValidateMultiplayerDelta(bytes, error) && !error.empty(), "Malformed delta was accepted.");
	Require(!RestoreMultiplayerDelta(bytes, error) && !error.empty(), "Malformed delta was installed.");
	Require(CaptureMultiplayerDelta() == expected, "Rejected delta changed live world state.");
}

void RunTests()
{
	Player player;
	MyPlayer = &player;
	player.plrlevel = 0;
	player.plrIsOnSetLevel = false;
	AllItemsList.resize(200);
	delta_init();
	for (unsigned n = 0; n < MAXQUESTS; ++n) {
		Quests[n]._qidx = static_cast<quest_id>(n);
		Quests[n]._qactive = QUEST_NOTAVAIL;
	}
	Quests[0]._qactive = QUEST_ACTIVE;
	Quests[0]._qlog = true;
	Quests[0]._qvar1 = 13;
	Quests[0]._qvar2 = 127;
	Quests[0]._qmsg = static_cast<_speech_id>(139);
	Quests[1]._qactive = QUEST_DONE;
	Portals[0] = { true, { 45, 54 }, 5, DTYPE_CATHEDRAL, false };
	Portals[2] = { true, { 31, 29 }, SL_SKELKING, DTYPE_CATHEDRAL, true };

	// Deliberately noncanonical hash insertion order, sparse indexes and a dead
	// monster with the native unused enemy marker exercise the actual format.
	GetDeltaLevel(7);
	auto &level = GetDeltaLevel(2);
	TCmdPItem gold {};
	gold.bCmd = TCmdPItem::DroppedItem;
	gold.x = 11;
	gold.y = 12;
	gold.def.wIndx = static_cast<_item_indexes>(SDL_SwapLE16(IDI_GOLD));
	gold.def.wCI = SDL_SwapLE16(0x8123);
	gold.def.dwSeed = SDL_SwapLE32(0xEF123456);
	gold.item.bId = 1;
	gold.item.wValue = SDL_SwapLE16(4321);
	gold.item.dwBuff = SDL_SwapLE32(0x1234ABCD);
	gold.item.wToHit = SDL_SwapLE16(31);
	gold.item.wMaxDam = SDL_SwapLE16(75);
	level.item[1] = gold;
	TCmdPItem ear {};
	ear.bCmd = TCmdPItem::PickedUpItem;
	ear.x = 8;
	ear.y = 9;
	ear.def.wIndx = static_cast<_item_indexes>(SDL_SwapLE16(IDI_EAR));
	ear.def.wCI = SDL_SwapLE16(0x1234);
	ear.def.dwSeed = SDL_SwapLE32(0x456789AB);
	ear.ear.bCursval = 42;
	std::memset(ear.ear.heroname, 'x', sizeof(ear.ear.heroname));
	std::memcpy(ear.ear.heroname, "Hero\0", 5);
	level.item[5] = ear;
	level.object.emplace(WorldTilePosition { 40, 30 }, DObjectStr { CMD_OPENDOOR });
	level.object.emplace(WorldTilePosition { 5, 6 }, DObjectStr { CMD_BREAKOBJ });
	level.monster[3] = { { 27, 38 }, 1, 200, 87 * 64, 3 };
	level.monster[7] = { { 46, 22 }, 0xFF, 0, 0, 1 };
	level.spawnedMonsters.emplace(3, DSpawnedMonster { 2, 0x1234FACE });
	uint8_t localMap[DMAXX][DMAXY] {};
	localMap[7][9] = MAP_EXP_SELF;
	LocalLevels.emplace(2, localMap);
	AutomapView[1][2] = MAP_EXP_SELF;
	const DJunk beforeJunk = sgJunk;
	const auto original = CaptureMultiplayerDelta();
	Require(original == CaptureMultiplayerDelta(), "Identical captures differ.");
	Require(DeltaLevels.size() == 2 && LocalLevels.size() == 1 && LocalLevels.count(0) == 0,
	    "Capture mutated live map membership.");
	Require(std::memcmp(&beforeJunk, &sgJunk, sizeof(sgJunk)) == 0,
	    "Capture mutated live quest/portal deltas.");
	Require(level.item[5].ear.heroname[5] == 'x', "Capture mutated native ear padding.");
	std::string error;
	Require(ValidateMultiplayerDelta(original, error) && error.empty(), "Valid captured delta was rejected.");
	const auto decoded = ReadCheckpointDelta(original);
	Require(decoded.localLevels.at(0).automapsv[1][2] == MAP_EXP_SELF, "Current local exploration was omitted.");
	Require(decoded.levels.at(2).item[5].ear.heroname[5] == 0, "Ear padding is not canonical.");
	Require(decoded.levels.at(2).monster[7].hitPoints == 0, "Dead monster was omitted.");
	Require(decoded.levels.at(2).spawnedMonsters.at(3).seed == 0x1234FACE, "Spawned monster seed was omitted.");
	Require(decoded.junk.portal[2].setlvl == 1 && decoded.junk.quests[0].qvar2 == 127,
	    "Quest or portal state was omitted.");

	// Rehashing unordered containers must have no wire-format effect.
	DeltaLevels.rehash(97);
	level.object.rehash(101);
	level.spawnedMonsters.rehash(103);
	Require(CaptureMultiplayerDelta() == original, "Serialization depends on hash iteration order.");
	DeltaLevels.clear();
	LocalLevels.clear();
	std::memset(&sgJunk, 0, sizeof(sgJunk));
	Require(RestoreMultiplayerDelta(original, error) && error.empty(), "Round-trip restore failed.");
	Require(CaptureMultiplayerDelta() == original, "Restored canonical delta differs.");

	// Every truncated prefix, invalid header/mode/dimension, trailing data and
	// out-of-range sparse index must fail before changing any live container.
	for (size_t size = 0; size < original.size(); ++size) {
		const std::vector<std::byte> prefix(original.begin(), original.begin() + size);
		RejectUnchanged(prefix, original);
	}
	for (size_t position : { size_t(0), size_t(4), size_t(6), size_t(8), size_t(26), size_t(27) }) {
		auto malformed = original;
		malformed[position] ^= std::byte { 0x80 };
		RejectUnchanged(malformed, original);
	}
	auto malformed = original;
	malformed.push_back(std::byte { 0 });
	RejectUnchanged(malformed, original);
	malformed = original;
	malformed[33] = malformed[34] = std::byte { 0xFF };
	RejectUnchanged(malformed, original);
	malformed.assign(CheckpointDeltaLimit + 1, std::byte { 0 });
	RejectUnchanged(malformed, original);

	Require(MultiplayerCheckpointMessagesIdle(), "Clean message state is not idle.");
	PendingLocalItemDrops = 1;
	Require(!MultiplayerCheckpointMessagesIdle(), "Pending local drop was missed.");
	PendingLocalItemDrops = 0;
	MegaPktList.emplace_back();
	Require(!MultiplayerCheckpointMessagesIdle(), "Join/resync staging was missed.");
	MegaPktList.clear();
	gbBufferMsgs = 1;
	Require(!MultiplayerCheckpointMessagesIdle(), "Buffered gameplay messages were missed.");
	gbBufferMsgs = 0;
	std::cout << "PASS: canonical NPDL round-trip, pure capture, item/monster/object/portal/quest/automap coverage, "
	          << original.size() << " truncated prefixes, malformed payload atomicity, and pending-message guards\n";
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
