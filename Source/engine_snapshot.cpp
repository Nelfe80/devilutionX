#include "engine_snapshot.h"

#ifdef DEVILUTIONX_LIBRETRO

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>

#include "automap.h"
#include "control.h"
#include "controls/plrctrls.h"
#include "cursor.h"
#include "dead.h"
#include "diablo.h"
#include "doom.h"
#include "engine/events.hpp"
#include "engine/palette.h"
#include "engine/random.hpp"
#include "engine/render/scrollrt.h"
#include "gmenu.h"
#include "help.h"
#include "init.h"
#include "inv.h"
#include "items.h"
#include "levels/trigs.h"
#include "lighting.h"
#include "loadsave.h"
#include "menu.h"
#include "minitext.h"
#include "missiles.h"
#include "monster.h"
#include "msg.h"
#include "nthread.h"
#include "objects.h"
#include "pfile.h"
#include "platform/libretro/retro_frontend.h"
#include "qol/stash.h"
#include "quests.h"
#include "stores.h"
#include "storm/storm_net.hpp"
#include "sync.h"
#include "tmsg.h"
#include "towners.h"

namespace devilution {
namespace {

constexpr uint32_t Version = 1;
constexpr size_t MaxSnapshotSize = 32 * 1024 * 1024;
constexpr size_t MaxMissiles = 8192;
constexpr uint32_t NoSprite = 0xFFFFFFFFU;

void Require(bool condition, const char *message)
{
	if (!condition) throw std::runtime_error(message);
}

class Writer {
public:
	static constexpr bool Reading = false;
	std::vector<std::byte> bytes;
	template <typename T>
	void Scalar(T value)
	{
		if constexpr (std::is_enum_v<T>)
			Scalar(static_cast<std::underlying_type_t<T>>(value));
		else if constexpr (std::is_same_v<T, bool>)
			bytes.push_back(static_cast<std::byte>(value ? 1 : 0));
		else {
			static_assert(std::is_integral_v<T> && sizeof(T) <= 8);
			using U = std::make_unsigned_t<T>;
			const U bits = static_cast<U>(value);
			for (size_t i = 0; i < sizeof(T); ++i)
				bytes.push_back(static_cast<std::byte>((bits >> (8 * i)) & 0xFF));
		}
	}
	void Blob(std::span<const std::byte> value)
	{
		Require(value.size() <= MaxSnapshotSize && bytes.size() <= MaxSnapshotSize - value.size() - 4, "Snapshot exceeds the size limit.");
		Scalar(static_cast<uint32_t>(value.size()));
		bytes.insert(bytes.end(), value.begin(), value.end());
	}
};

class Reader {
public:
	static constexpr bool Reading = true;
	explicit Reader(std::span<const std::byte> value)
	    : bytes(value)
	{
	}
	template <typename T>
	void Scalar(T &value)
	{
		if constexpr (std::is_enum_v<T>) {
			std::underlying_type_t<T> v {};
			Scalar(v);
			value = static_cast<T>(v);
		} else if constexpr (std::is_same_v<T, bool>) {
			uint8_t v {};
			Scalar(v);
			Require(v <= 1, "Invalid snapshot boolean.");
			value = v != 0;
		} else {
			static_assert(std::is_integral_v<T> && sizeof(T) <= 8);
			Require(sizeof(T) <= bytes.size() - position, "Truncated engine snapshot.");
			using U = std::make_unsigned_t<T>;
			U bits = 0;
			for (size_t i = 0; i < sizeof(T); ++i)
				bits |= U(static_cast<uint8_t>(bytes[position++])) << (8 * i);
			std::memcpy(&value, &bits, sizeof(value));
		}
	}
	std::vector<std::byte> Blob(size_t limit = MaxSnapshotSize)
	{
		uint32_t length {};
		Scalar(length);
		Require(length <= limit && length <= bytes.size() - position, "Invalid snapshot blob size.");
		std::vector<std::byte> result(bytes.begin() + position, bytes.begin() + position + length);
		position += length;
		return result;
	}
	void End() const { Require(position == bytes.size(), "Trailing engine snapshot data."); }

private:
	std::span<const std::byte> bytes;
	size_t position = 0;
};

template <typename A, typename T>
void Value(A &a, T &value);
template <typename A, typename... Ts>
void Fields(A &a, Ts &...values) { (Value(a, values), ...); }
template <typename A, typename T>
void Value(A &a, T &v)
{
	using V = std::remove_cv_t<T>;
	if constexpr (std::is_integral_v<V> || std::is_enum_v<V>)
		a.Scalar(v);
	else if constexpr (std::is_array_v<V>)
		for (auto &entry : v)
			Value(a, entry);
	else if constexpr (std::is_same_v<V, Point> || std::is_same_v<V, WorldTilePosition>)
		Fields(a, v.x, v.y);
	else if constexpr (std::is_same_v<V, Displacement> || std::is_same_v<V, DisplacementOf<int8_t>>)
		Fields(a, v.deltaX, v.deltaY);
	else if constexpr (std::is_same_v<V, WorldTileRectangle>)
		Fields(a, v.position.x, v.position.y, v.size.width, v.size.height);
	else if constexpr (std::is_same_v<V, ActorPosition>)
		Fields(a, v.tile, v.future, v.last, v.old, v.temp);
	else if constexpr (std::is_same_v<V, SpellCastInfo>)
		Fields(a, v.spellId, v.spellType, v.spellFrom, v.spellLevel);
	else if constexpr (std::is_same_v<V, MissilePosition>)
		Fields(a, v.tile, v.start, v.offset, v.velocity, v.traveled, v.tileForRendering, v.offsetForRendering);
	else if constexpr (std::is_same_v<V, SDL_Color>)
		Fields(a, v.r, v.g, v.b, v.a);
	else if constexpr (std::is_same_v<V, GameData>)
		Fields(a, v.size, v.dwSeed, v.programid, v.versionMajor, v.versionMinor, v.versionPatch, v.nDifficulty, v.nTickRate, v.bRunInTown, v.bTheoQuest, v.bCowQuest, v.bFriendlyFire, v.fullQuests);
	else if constexpr (std::is_same_v<V, Quest>)
		Fields(a, v._qidx, v._qactive, v._qlevel, v.position, v._qlvltype, v._qslvl, v._qlog, v._qmsg, v._qvar1, v._qvar2);
	else if constexpr (std::is_same_v<V, Portal>)
		Fields(a, v.open, v.position, v.level, v.ltype, v.setlvl);
	else if constexpr (std::is_same_v<V, Light>)
		Fields(a, v.position.tile, v.position.offset, v.position.old, v.radius, v.oldRadius, v.isInvalid, v.hasChanged);
	else if constexpr (std::is_same_v<V, TriggerStruct>)
		Fields(a, v.position, v._tmsg, v._tlvl);
	else if constexpr (std::is_same_v<V, ItemGetRecordStruct>)
		Fields(a, v.nSeed, v.wCI, v.nIndex, v.dwTimestamp);
	else if constexpr (std::is_same_v<V, SnapshotSyncState>)
		Fields(a, v.priority, v.lru, v.monsters, v.item, v.inventory);
	else
		for (auto &entry : v)
			Value(a, entry); // std::array only at call sites
}

template <typename A, typename T>
void Animation(A &a, T &animation)
{
	auto state = animation.snapshotState();
	Value(a, state);
	if constexpr (A::Reading) {
		for (unsigned i : { 0U, 1U, 2U, 3U, 5U, 6U })
			Require(state[i] >= -128 && state[i] <= 127, "Invalid snapshot animation state.");
		Require(state[4] >= 0 && state[4] <= 1 && state[7] >= 0 && state[7] <= 65535 && state[8] >= -32768 && state[8] <= 32767, "Invalid snapshot animation timing.");
		animation.restoreSnapshotState(state);
	}
}

template <typename A, typename T>
void ItemFields(A &a, T &v)
{
	Fields(a, v._iSeed, v._iCreateInfo, v._itype, v._iAnimFlag, v.position, v._iDelFlag, v._iSelFlag);
	Fields(a, v._iPostDraw, v._iIdentified, v._iMagical, v._iName, v._iIName, v._iLoc, v._iClass);
	Fields(a, v._iCurs, v._ivalue, v._iIvalue, v._iMinDam, v._iMaxDam, v._iAC, v._iFlags);
	Fields(a, v._iMiscId, v._iSpell, v.IDidx, v._iCharges, v._iMaxCharges, v._iDurability, v._iMaxDur);
	Fields(a, v._iPLDam, v._iPLToHit, v._iPLAC, v._iPLStr, v._iPLMag, v._iPLDex, v._iPLVit);
	Fields(a, v._iPLFR, v._iPLLR, v._iPLMR, v._iPLMana, v._iPLHP, v._iPLDamMod, v._iPLGetHit);
	Fields(a, v._iPLLight, v._iSplLvlAdd, v._iRequest, v._iUid, v._iFMinDam, v._iFMaxDam, v._iLMinDam);
	Fields(a, v._iLMaxDam, v._iPLEnAc, v._iPrePower, v._iSufPower, v._iVAdd1, v._iVMult1, v._iVAdd2);
	Fields(a, v._iVMult2, v._iMinStr, v._iMinMag, v._iMinDex, v._iStatFlag, v._iDamAcFlags, v.dwBuff);
	Animation(a, v.AnimInfo);
}

template <typename A, typename T>
void PlayerFields(A &a, T &v)
{
	Fields(a, v._pName, v.lightId, v._pNumInv, v._pStrength, v._pBaseStr, v._pMagic, v._pBaseMag);
	Fields(a, v._pDexterity, v._pBaseDex, v._pVitality, v._pBaseVit, v._pStatPts, v._pDamageMod, v._pHPBase);
	Fields(a, v._pMaxHPBase, v._pHitPoints, v._pMaxHP, v._pHPPer, v._pManaBase, v._pMaxManaBase, v._pMana);
	Fields(a, v._pMaxMana, v._pManaPer, v._pIMinDam, v._pIMaxDam, v._pIAC, v._pIBonusDam, v._pIBonusToHit);
	Fields(a, v._pIBonusAC, v._pIBonusDamMod, v._pIGetHit, v._pIEnAc, v._pIFMinDam, v._pIFMaxDam, v._pILMinDam);
	Fields(a, v._pILMaxDam, v._pExperience, v._pmode, v.walkpath, v.plractive, v.destAction, v.destParam1);
	Fields(a, v.destParam2, v.destParam3, v.destParam4, v._pGold, v.progressToNextGameTickWhenPreviewWasSet, v._pIFlags, v._pNFrames);
	Fields(a, v._pWFrames, v._pAFrames, v._pAFNum, v._pSFrames, v._pSFNum, v._pHFrames, v._pDFrames);
	Fields(a, v._pBFrames, v.InvGrid, v.plrlevel, v.plrIsOnSetLevel, v.position, v._pdir, v._pClass);
	Fields(a, v._pgfxnum, v._pISplLvlAdd, v.friendlyMode, v.queuedSpell, v.executedSpell, v.inventorySpell, v.spellFrom);
	Fields(a, v._pRSpell, v._pRSplType, v._pSBkSpell, v._pSplLvl, v._pISpells, v._pMemSpells, v._pAblSpells);
	Fields(a, v._pScrlSpells, v._pSpellFlags, v._pSplHotKey, v._pSplTHotKey, v._pBlockFlag, v._pInvincible, v._pLightRad);
	Fields(a, v._pLvlChanging, v._pArmorClass, v._pMagResist, v._pFireResist, v._pLghtResist, v._pInfraFlag, v.tempDirection);
	Fields(a, v._pLvlVisited, v._pSLvlVisited, v._pOilType, v.pTownWarps, v.pDungMsgs, v.pLvlLoad, v.pManaShield);
	Fields(a, v.pDungMsgs2, v.pOriginalCathedral, v.pDiabloKillLevel, v.wReflections, v.pDamAcFlags);
	uint8_t level = v.getCharacterLevel();
	Value(a, level);
	if constexpr (A::Reading) {
		Require(level >= 1 && level <= 50, "Invalid snapshot character level.");
		v.setCharacterLevel(level);
	}
	Animation(a, v.AnimInfo);
	for (auto &item : v.InvBody)
		ItemFields(a, item);
	for (auto &item : v.InvList)
		ItemFields(a, item);
	for (auto &item : v.SpdList)
		ItemFields(a, item);
	ItemFields(a, v.HoldItem);
}

template <typename A, typename T>
void MonsterFields(A &a, T &v)
{
	Fields(a, v.maxHitPoints, v.hitPoints, v.flags, v.rndItemSeed, v.aiSeed, v.toHit, v.resistance);
	Fields(a, v.talkMsg, v.goalVar1, v.goalVar2, v.goalVar3, v.var1, v.var2, v.var3);
	Fields(a, v.position, v.goal, v.enemyPosition, v.levelType, v.mode, v.pathCount, v.direction);
	Fields(a, v.enemy, v.isInvalid, v.ai, v.intelligence, v.activeForTicks, v.uniqueType, v.uniqTrans);
	Fields(a, v.corpseId, v.whoHit, v.minDamage, v.maxDamage, v.minDamageSpecial, v.maxDamageSpecial, v.armorClass);
	Fields(a, v.leader, v.leaderRelation, v.packSize, v.lightId);
	Animation(a, v.animInfo);
}

template <typename A, typename T>
void MissileFields(A &a, T &v)
{
	Fields(a, v._mitype, v.position, v._mimfnum, v._mispllvl, v._miDelFlag, v._miAnimType, v._miAnimFlags);
	Fields(a, v._miAnimDelay, v._miAnimLen, v._miAnimWidth, v._miAnimWidth2, v._miAnimCnt, v._miAnimAdd, v._miAnimFrame);
	Fields(a, v._miDrawFlag, v._miLightFlag, v._miPreFlag, v._miUniqTrans, v._mirange, v._misource, v._micaster);
	Fields(a, v._midam, v._miHitFlag, v._midist, v._mlid, v._mirnd, v.var1, v.var2);
	Fields(a, v.var3, v.var4, v.var5, v.var6, v.var7, v.limitReached, v.lastCollisionTargetHash);
}

template <typename A, typename T>
void ObjectFields(A &a, T &v)
{
	Fields(a, v._otype, v.applyLighting, v._oTrapFlag, v._oDoorFlag, v.position, v._oAnimFlag, v._oAnimDelay);
	Fields(a, v._oAnimCnt, v._oAnimLen, v._oAnimFrame, v._oAnimWidth, v._oDelFlag, v._oBreak, v._oSolidFlag);
	Fields(a, v._oMissFlag, v._oSelFlag, v._oPreFlag, v._olid, v._oRndSeed, v._oVar1, v._oVar2);
	Fields(a, v._oVar3, v._oVar4, v._oVar5, v._oVar6, v._oVar8, v.bookMessage);
}

template <typename A, typename T>
void TownerFields(A &a, T &v)
{
	Fields(a, v.position, v.gossip, v._tAnimWidth, v._tAnimDelay, v._tAnimCnt, v._tAnimLen, v._tAnimFrame);
	Fields(a, v._tAnimFrameCnt, v._ttype);
}

#define SNAPSHOT_WORLD_FIELDS(F) \
	F(currlevel)                 \
	F(setlevel)                  \
	F(setlvlnum) F(leveltype) F(setlvltype) F(ViewPosition) F(MousePosition) F(ProgressToNextGameTick) F(glSeedTbl) F(gnTickDelay) F(gbProcessPlayers) F(gbSomebodyWonGameKludge) F(MyPlayerIsDead) F(PauseMode) F(sgbMouseDown) F(LastMouseButtonAction) F(invflag) F(chrflag) F(sbookflag) F(sbooktab) F(spselflag) F(panelflag) F(chrbtn) F(chrbtnactive) F(lvlbtndown) F(panbtndown) F(QuestLogIsOpen) F(AutomapActive) F(AutoMapScale) F(MinimapScale) F(AutomapOffset) F(CurrentAutomapType) F(AutoMapShowItems) F(pcurs) F(pcursmonst) F(pcursinvitem) F(pcursstashitem) F(pcursitem) F(cursPosition) F(ReturnLvlPosition) F(ReturnLevelType) F(ReturnLevel) F(dungeon) F(pdungeon) F(dPiece) F(dTransVal) F(dLight) F(dPreLight) F(dFlags) F(dPlayer) F(dMonster) F(dCorpse) F(dObject) F(dSpecial) F(dItem) F(AutomapView) F(TransVal) F(TransList) F(dminPosition) F(dmaxPosition) F(SetPiece) F(SetPieceRoom) F(UniqueItemFlags) F(MonsterKillCounts) F(ActiveItems) F(ActiveItemCount) F(ActiveMonsters) F(ActiveObjects) F(AvailableObjects) F(ActiveObjectCount) F(ActiveLights) F(ActiveLightCount) F(VisionActive) F(UpdateLighting) F(MissilePreFlag) F(numpremium) F(premiumlevel) F(boylevel) F(MaxGold) F(trigflag) F(numtrigs) F(trigs) F(TWarpFrom) F(stonendx) F(Quests) F(Portals) F(VisionList) F(Lights) F(QuestDialogTable) F(logical_palette) F(system_palette) F(orig_palette) F(InfoColor)

struct World {
#define DECLARE_FIELD(name) std::remove_reference_t<decltype(::devilution::name)> name {};
	SNAPSHOT_WORLD_FIELDS(DECLARE_FIELD)
#undef DECLARE_FIELD
};
struct WorldRefs {
#define REFERENCE_FIELD(name) decltype(::devilution::name) &name = ::devilution::name;
	SNAPSHOT_WORLD_FIELDS(REFERENCE_FIELD)
#undef REFERENCE_FIELD
};
template <typename A, typename T>
void WorldFields(A &a, T &world)
{
#define VISIT_FIELD(name) Value(a, world.name);
	SNAPSHOT_WORLD_FIELDS(VISIT_FIELD)
#undef VISIT_FIELD
}
template <typename T>
void CopyValue(T &to, const T &from)
{
	if constexpr (std::is_array_v<T>)
		for (size_t i = 0; i < std::extent_v<T>; ++i)
			CopyValue(to[i], from[i]);
	else
		to = from;
}
void InstallWorld(const World &world)
{
#define INSTALL_FIELD(name) CopyValue(::devilution::name, world.name);
	SNAPSHOT_WORLD_FIELDS(INSTALL_FIELD)
#undef INSTALL_FIELD
}
#undef SNAPSHOT_WORLD_FIELDS

struct PlayerVisual {
	uint32_t preview = NoSprite;
};
struct MonsterType {
	_monster_id type {};
	uint8_t placeFlags {};
	int8_t corpseId {};
};
struct CorpseVisual {
	int frame {};
	uint16_t width {};
	uint8_t palette {};
};
struct Snapshot {
	EngineSnapshotInfo info {};
	GameData game {};
	uint32_t random {};
	uint32_t nativeSaveSlot {};
	World world;
	std::vector<Player> players;
	std::array<PlayerVisual, MAX_PLRS> playerVisual;
	std::array<Monster, MaxMonsters> monsters;
	uint32_t monsterCount {};
	std::vector<MonsterType> monsterTypes;
	std::array<Item, MAXITEMS + 1> items;
	std::array<Object, MAXOBJECTS> objects;
	std::vector<Missile> missiles;
	std::array<Towner, NUM_TOWNERS> towners;
	std::array<CorpseVisual, MaxCorpses> corpses;
	std::array<Item, SMITH_ITEMS> smith;
	std::array<Item, 20> healer;
	std::array<Item, WITCH_ITEMS> witch;
	std::array<Item, SMITH_PREMIUM_ITEMS> premium;
	Item boy;
	CornerStoneStruct cornerstone;
	std::vector<Item> stash;
	std::vector<ItemGetRecordStruct> itemRecords;
	SnapshotSyncState sync {};
	bool visionDirty {};
	std::array<int32_t, 3> monsterRuntime {};
	std::array<int32_t, 4> objectRuntime {};
	std::array<int32_t, MAXQUESTS + 7> questRuntime {};
	uint32_t portalRuntime {};
	std::array<int32_t, 4> diabloRuntime {};
	std::string infoText;
	MultiSnapshot multi;
	NthreadSnapshot nthread;
	std::vector<TimedMessageSnapshot> timedMessages;
	std::vector<std::byte> loopback;
	int32_t objectCursor = -1;
	int32_t playerCursor = -1;
	int32_t inspectPlayer = -1;
	MemorySaveArchive archive;
	std::vector<std::byte> delta;
};

uint32_t PreviewSpriteId(const Player &player)
{
	if (!player.previewCelSprite || HeadlessMode) return NoSprite;
	for (size_t graphic = 0; graphic < player.AnimationData.size(); ++graphic) {
		if (!player.AnimationData[graphic].sprites) continue;
		for (unsigned direction = 0; direction < 8; ++direction) {
			const auto sprites = player.AnimationData[graphic].spritesForDirection(static_cast<Direction>(direction));
			for (uint32_t frame = 0; frame < sprites.numSprites(); ++frame)
				if (sprites[frame] == *player.previewCelSprite) return static_cast<uint32_t>((graphic << 24) | (direction << 16) | frame);
		}
	}
	throw std::runtime_error("Player preview references an unknown graphics resource.");
}

void Header(Writer &writer)
{
	uint32_t magic = 0x5344504E; // NPDS
	uint32_t version = Version;
	uint8_t players = static_cast<uint8_t>(Players.size());
	Fields(writer, magic, version, sgdwGameLoops, MyPlayerId, players, currlevel, gbIsMultiplayer, gbIsHellfire, gbIsSpawn, setlevel);
}
EngineSnapshotInfo Header(Reader &reader)
{
	uint32_t magic {};
	EngineSnapshotInfo info {};
	Fields(reader, magic, info.version, info.tick, info.player, info.players, info.level, info.multiplayer, info.hellfire, info.spawn, info.setLevel);
	Require(magic == 0x5344504E && info.version == Version, "Unsupported engine snapshot format.");
	Require(info.players >= 1 && info.players <= MAX_PLRS && info.player < info.players && info.level < NUMLEVELS,
	    "Invalid engine snapshot player or level header.");
	return info;
}

void ValidateItem(const Item &item)
{
	if (item.isEmpty()) return;
	Require(static_cast<int>(item.IDidx) >= 0 && static_cast<size_t>(item.IDidx) < AllItemsList.size(), "Invalid snapshot item identity.");
	Require(SnapshotItemCursorValid(item._iCurs), "Invalid snapshot item graphics.");
	Require(std::memchr(item._iName, 0, sizeof(item._iName)) && std::memchr(item._iIName, 0, sizeof(item._iIName)), "Unterminated snapshot item name.");
}
void ValidateActor(const Player &p)
{
	Require(static_cast<uint8_t>(p._pClass) <= static_cast<uint8_t>(HeroClass::LAST) && p._pmode <= PM_QUIT
	        && static_cast<uint8_t>(p._pdir) < 8 && p.plrlevel < NUMLEVELS
	        && (p._pgfxnum >> 4) < ArmourChar.size() && (p._pgfxnum & 0xF) < WepChar.size()
	        && p._pNumInv >= 0 && p._pNumInv <= InventoryGridCells
	        && std::memchr(p._pName, 0, sizeof(p._pName)),
	    "Invalid snapshot player record.");
	if (p.plractive) Require(p.position.tile.x < MAXDUNX && p.position.tile.y < MAXDUNY && !p._pLvlChanging, "Snapshot contains a transitioning player.");
	for (const auto &item : p.InvBody)
		ValidateItem(item);
	for (const auto &item : p.InvList)
		ValidateItem(item);
	for (const auto &item : p.SpdList)
		ValidateItem(item);
	ValidateItem(p.HoldItem);
}

void ValidateCommandBuffer(const std::vector<std::byte> &bytes)
{
	Require(bytes.size() <= 4094, "Snapshot command buffer exceeds its capacity.");
	size_t offset = 0;
	while (offset < bytes.size()) {
		const size_t length = static_cast<uint8_t>(bytes[offset++]);
		Require(length != 0 && length <= bytes.size() - offset, "Malformed snapshot command buffer.");
		offset += length;
	}
}
template <typename A, typename T>
void MultiFields(A &a, T &state)
{
	Fields(a, state.sentThisCycle, state.shareNextHigh, state.timeout, state.timeoutAge, state.deltaSender, state.playerState);
}
template <typename A, typename T>
void NthreadFields(A &a, T &state)
{
	Fields(a, state.updateRate, state.turnsInTransit, state.largestMessage, state.normalMessage, state.tickDelay,
	    state.syncCountdown, state.packetCountdown, state.upperTurn, state.inSync);
}

std::unique_ptr<Snapshot> Decode(std::span<const std::byte> bytes)
{
	Require(bytes.size() >= 20 && bytes.size() <= MaxSnapshotSize, "Invalid engine snapshot size.");
	Reader reader(bytes);
	auto s = std::make_unique<Snapshot>();
	s->info = Header(reader);
	Fields(reader, s->game, s->random, s->nativeSaveSlot);
	Require(s->nativeSaveSlot < MAX_CHARACTERS, "Invalid snapshot native save slot.");
	WorldFields(reader, s->world);
	Require(s->world.currlevel == s->info.level && s->world.setlevel == s->info.setLevel
	        && s->world.leveltype <= DTYPE_LAST && s->game.nTickRate > 0 && s->game.nTickRate <= 60
	        && s->game.nDifficulty >= DIFF_NORMAL && s->game.nDifficulty <= DIFF_HELL,
	    "Inconsistent engine snapshot world header.");
	s->players.resize(s->info.players);
	for (unsigned i = 0; i < s->info.players; ++i) {
		PlayerFields(reader, s->players[i]);
		Fields(reader, s->playerVisual[i].preview);
		ValidateActor(s->players[i]);
	}
	Require(s->players[s->info.player].plractive, "Snapshot local player is inactive.");
	Fields(reader, s->monsterCount);
	Require(s->monsterCount <= MaxMonsters, "Too many snapshot monsters.");
	uint32_t types {};
	Fields(reader, types);
	Require(types <= MaxLvlMTypes, "Too many snapshot monster types.");
	s->monsterTypes.resize(types);
	for (auto &type : s->monsterTypes) {
		Fields(reader, type.type, type.placeFlags, type.corpseId);
		Require(type.type < NUM_MTYPES, "Invalid snapshot monster type.");
	}
	for (auto &m : s->monsters)
		MonsterFields(reader, m);
	for (unsigned i = 0; i < s->monsterCount; ++i) {
		const int id = s->world.ActiveMonsters[i];
		Require(id >= 0 && static_cast<unsigned>(id) < MaxMonsters, "Invalid snapshot monster index.");
		const auto &m = s->monsters[id];
		Require(m.levelType < types && m.mode <= MonsterMode::Talk && static_cast<uint8_t>(m.direction) < 8
		        && (m.uniqueType == UniqueMonsterType::None || static_cast<size_t>(m.uniqueType) < UniqueMonstersData.size()),
		    "Invalid active snapshot monster.");
	}
	for (auto &item : s->items) {
		ItemFields(reader, item);
		ValidateItem(item);
	}
	for (auto &object : s->objects)
		ObjectFields(reader, object);
	Require(s->world.ActiveItemCount <= MAXITEMS && s->world.ActiveObjectCount >= 0 && s->world.ActiveObjectCount <= MAXOBJECTS,
	    "Invalid snapshot object/item count.");
	for (unsigned i = 0; i < MAXITEMS; ++i)
		Require(s->world.ActiveItems[i] < MAXITEMS, "Invalid snapshot item index.");
	for (int i = 0; i < s->world.ActiveObjectCount; ++i) {
		const int id = s->world.ActiveObjects[i];
		Require(id >= 0 && id < MAXOBJECTS, "Invalid snapshot object index.");
		const Object &object = s->objects[id];
		Require(object._otype >= 0 && object._otype <= OBJ_L5SARC && object.position.x >= 0 && object.position.x < MAXDUNX
		        && object.position.y >= 0 && object.position.y < MAXDUNY,
		    "Invalid snapshot object graphics or position.");
	}
	uint32_t missiles {};
	Fields(reader, missiles);
	Require(missiles <= MaxMissiles, "Too many snapshot missiles.");
	s->missiles.resize(missiles);
	for (auto &missile : s->missiles) {
		MissileFields(reader, missile);
		Require(missile._mitype >= MissileID::Arrow && missile._mitype <= MissileID::OrangeExplosion && missile._miAnimType <= MissileGraphicID::None
		        && missile._mimfnum >= 0 && missile._mimfnum < 16,
		    "Invalid snapshot missile graphics.");
		Require(missile._micaster <= TARGET_BOTH && missile._misource >= -1
		        && (missile._misource < 0 || static_cast<size_t>(missile._misource) < (missile._micaster == TARGET_PLAYERS ? MaxMonsters : s->players.size())),
		    "Invalid snapshot missile source.");
		if (missile._miUniqTrans != 0) Require(missile._misource >= 0 && static_cast<size_t>(missile._misource) < MaxMonsters, "Invalid snapshot missile palette.");
		if (missile._miAnimType != MissileGraphicID::None) {
			const auto &graphics = GetMissileSpriteData(missile._miAnimType);
			Require(graphics.animFAmt == 1 || missile._mimfnum < graphics.animFAmt, "Invalid snapshot missile sprite direction.");
		}
	}
	for (auto &towner : s->towners)
		TownerFields(reader, towner);
	for (auto &corpse : s->corpses)
		Fields(reader, corpse.frame, corpse.width, corpse.palette);
	for (auto &item : s->smith)
		ItemFields(reader, item);
	for (auto &item : s->healer)
		ItemFields(reader, item);
	for (auto &item : s->witch)
		ItemFields(reader, item);
	for (auto &item : s->premium)
		ItemFields(reader, item);
	ItemFields(reader, s->boy);
	Fields(reader, s->cornerstone.position, s->cornerstone.activated);
	ItemFields(reader, s->cornerstone.item);
	uint32_t stashSize {};
	Fields(reader, stashSize);
	Require(stashSize <= 10000, "Too many snapshot stash items.");
	s->stash.resize(stashSize);
	for (auto &item : s->stash) {
		ItemFields(reader, item);
		ValidateItem(item);
	}
	uint32_t records {};
	Fields(reader, records);
	Require(records <= MAXITEMS, "Too many snapshot item records.");
	s->itemRecords.resize(records);
	for (auto &record : s->itemRecords)
		Value(reader, record);
	Fields(reader, s->sync, s->visionDirty, s->objectCursor, s->playerCursor, s->inspectPlayer);
	Fields(reader, s->monsterRuntime, s->objectRuntime, s->questRuntime, s->portalRuntime, s->diabloRuntime);
	Require(s->portalRuntime < MAXPORTAL && s->questRuntime[1] >= 0 && s->questRuntime[1] <= MAXQUESTS && s->monsterRuntime[0] >= 0 && static_cast<size_t>(s->monsterRuntime[0]) <= MaxMonsters, "Invalid snapshot private gameplay state.");
	const auto text = reader.Blob(65536);
	s->infoText.assign(reinterpret_cast<const char *>(text.data()), text.size());
	if (!s->info.multiplayer) {
		Require(s->info.players == 1 && s->info.player == 0, "Invalid single-player snapshot roster.");
		MultiFields(reader, s->multi);
		s->multi.high = reader.Blob(4094);
		s->multi.low = reader.Blob(4094);
		ValidateCommandBuffer(s->multi.high);
		ValidateCommandBuffer(s->multi.low);
		Require(s->multi.deltaSender < MAX_PLRS, "Invalid solo delta sender.");
		NthreadFields(reader, s->nthread);
		Require(s->nthread.updateRate > 0 && s->nthread.turnsInTransit <= 64 && s->nthread.largestMessage <= 65536 && s->nthread.normalMessage <= s->nthread.largestMessage,
		    "Invalid snapshot turn scheduler.");
		for (auto &message : s->nthread.messages)
			message = reader.Blob(65536);
		uint32_t count {};
		Fields(reader, count);
		Require(count <= 4096, "Too many delayed messages in snapshot.");
		s->timedMessages.resize(count);
		for (auto &message : s->timedMessages) {
			Fields(reader, message.delay);
			message.data = reader.Blob(255);
			Require(!message.data.empty(), "Empty delayed message in snapshot.");
		}
		s->loopback = reader.Blob(4 * 1024 * 1024);
		ValidateLoopbackSnapshot(s->loopback);
	}
	Require(s->objectCursor >= -1 && s->objectCursor < MAXOBJECTS && s->playerCursor >= -1 && s->playerCursor < s->info.players
	        && s->inspectPlayer >= -1 && s->inspectPlayer < s->info.players,
	    "Invalid snapshot cursor target.");
	uint32_t entries {};
	Fields(reader, entries);
	Require(entries >= 4 && entries <= 128, "Invalid native snapshot archive count.");
	for (uint32_t i = 0; i < entries; ++i) {
		const auto nameBytes = reader.Blob(32);
		const std::string name(reinterpret_cast<const char *>(nameBytes.data()), nameBytes.size());
		Require(!name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'); }), "Invalid native snapshot entry name.");
		auto data = reader.Blob(16 * 1024 * 1024);
		Require(s->archive.emplace(name, std::move(data)).second, "Repeated native snapshot entry.");
	}
	Require(s->archive.count("game") && s->archive.count("hotkeys") && s->archive.count("heroitems")
	        && s->archive.count(s->info.multiplayer ? "mpstashitems" : "spstashitems"),
	    "Incomplete native snapshot archive.");
	s->delta = reader.Blob(8 * 1024 * 1024);
	reader.End();
	if (s->info.multiplayer) {
		std::string error;
		Require(ValidateMultiplayerDeltaForMode(s->delta, s->game.fullQuests == 0, error), "Invalid multiplayer snapshot delta.");
	} else
		Require(s->delta.empty(), "Solo snapshot contains multiplayer state.");
	Require(s->info.hellfire == gbIsHellfire && s->info.spawn == gbIsSpawn, "Snapshot game content/edition does not match.");
	pfile_validate_snapshot_archive(s->archive, s->info.multiplayer);
	const auto &world = s->world;
	Require(world.ActiveLightCount >= 0 && world.ActiveLightCount <= MAXLIGHTS, "Invalid snapshot light count.");
	for (const auto light : world.ActiveLights)
		Require(light < MAXLIGHTS, "Invalid snapshot light index.");
	Require(world.numtrigs >= 0 && static_cast<size_t>(world.numtrigs) <= std::size(world.trigs), "Invalid snapshot trigger count.");
	Require(world.pcurs >= 0 && static_cast<size_t>(world.pcurs) <= GetNumInvItems(), "Invalid snapshot cursor graphics.");
	Require(world.pcursmonst >= -1 && world.pcursmonst < (world.leveltype == DTYPE_TOWN ? NUM_TOWNERS : static_cast<int>(MaxMonsters))
	        && world.pcursitem >= -1 && world.pcursitem < MAXITEMS && world.pcursinvitem >= -1
	        && world.pcursinvitem < NUM_INVLOC + InventoryGridCells + MaxBeltItems,
	    "Invalid snapshot cursor entity index.");
	for (const auto &corpse : s->corpses)
		Require(corpse.palette <= MaxMonsters, "Invalid snapshot corpse palette.");
	for (int x = 0; x < MAXDUNX; ++x) {
		for (int y = 0; y < MAXDUNY; ++y) {
			Require(world.dPiece[x][y] < MAXTILES && world.dLight[x][y] < NumLightingLevels && world.dPreLight[x][y] < NumLightingLevels
			        && world.dTransVal[x][y] >= 0,
			    "Invalid snapshot tile or light palette index.");
			const int player = world.dPlayer[x][y], monster = world.dMonster[x][y], object = world.dObject[x][y], item = world.dItem[x][y];
			Require(player >= -s->info.players && player <= s->info.players && monster >= -static_cast<int>(MaxMonsters) && monster <= static_cast<int>(MaxMonsters)
			        && object >= -MAXOBJECTS && object <= MAXOBJECTS && item >= 0 && item <= MAXITEMS,
			    "Invalid snapshot tile entity index.");
			if (world.leveltype == DTYPE_TOWN) Require(monster >= -NUM_TOWNERS && monster <= NUM_TOWNERS, "Invalid snapshot towner index.");
			const uint8_t corpse = static_cast<uint8_t>(world.dCorpse[x][y]);
			Require(corpse == 0 || (corpse & 0x1F) != 0, "Invalid snapshot corpse index.");
		}
	}
	for (const auto &item : s->smith)
		ValidateItem(item);
	for (const auto &item : s->healer)
		ValidateItem(item);
	for (const auto &item : s->witch)
		ValidateItem(item);
	for (const auto &item : s->premium)
		ValidateItem(item);
	ValidateItem(s->boy);
	ValidateItem(s->cornerstone.item);
	return s;
}

bool SameResources(const Snapshot &s)
{
	if (!gbRunGame || MyPlayer == nullptr || currlevel != s.world.currlevel || setlevel != s.world.setlevel
	    || setlvlnum != s.world.setlvlnum || leveltype != s.world.leveltype || glSeedTbl[currlevel] != s.world.glSeedTbl[s.world.currlevel]
	    || LevelMonsterTypeCount != s.monsterTypes.size()) return false;
	for (size_t i = 0; i < LevelMonsterTypeCount; ++i)
		if (LevelMonsterTypes[i].type != s.monsterTypes[i].type) return false;
	if (leveltype == DTYPE_TOWN) {
		for (unsigned i = 0; i < NUM_TOWNERS; ++i)
			if (Towners[i]._ttype != s.towners[i]._ttype || Towners[i]._tAnimLen != s.towners[i]._tAnimLen) return false;
	}
	return true;
}

void ValidateRenderBindings()
{
	if (HeadlessMode) return;
	const auto animation = [](const AnimationInfo &value) {
		Require(static_cast<bool>(value.sprites), "Snapshot references missing animation graphics.");
		const auto frames = value.sprites->numSprites();
		Require(value.numberOfFrames > 0 && static_cast<uint32_t>(value.numberOfFrames) <= frames
		        && value.getFrameToUseForRendering() >= 0 && static_cast<uint32_t>(value.getFrameToUseForRendering()) < frames,
		    "Snapshot animation frame is outside its graphics.");
	};
	for (const auto &missile : Missiles) {
		if (!missile._miDrawFlag) continue;
		Require(static_cast<bool>(missile._miAnimData) && missile._miAnimFrame >= 1
		        && static_cast<uint32_t>(missile._miAnimFrame) <= missile._miAnimData->numSprites(),
		    "Invalid snapshot missile render frame.");
		if (missile._miUniqTrans != 0) Require(Monsters[missile._misource].uniqueMonsterTRN != nullptr, "Missing snapshot missile palette.");
	}
	for (int x = 0; x < MAXDUNX; ++x) {
		for (int y = 0; y < MAXDUNY; ++y) {
			const int player = dPlayer[x][y], monster = dMonster[x][y], object = dObject[x][y], item = dItem[x][y];
			const int special = dSpecial[x][y];
			Require(special == 0 || (special > 0 && pSpecialCels && static_cast<uint32_t>(special) <= ClxSpriteList(*pSpecialCels).numSprites()), "Invalid snapshot special tile graphics.");
			if (player != 0) animation(Players[std::abs(player) - 1].AnimInfo);
			if (monster != 0) {
				if (leveltype == DTYPE_TOWN) {
					const auto &towner = Towners[std::abs(monster) - 1];
					Require(static_cast<bool>(towner.anim) && towner._tAnimFrame < towner.anim->numSprites(), "Invalid snapshot towner render frame.");
				} else if ((Monsters[std::abs(monster) - 1].flags & MFLAG_HIDDEN) == 0)
					animation(Monsters[std::abs(monster) - 1].animInfo);
			}
			if (object != 0) {
				const auto &value = Objects[std::abs(object) - 1];
				Require(static_cast<bool>(value._oAnimData) && value._oAnimFrame >= 1 && value._oAnimFrame <= value._oAnimData->numSprites(), "Invalid snapshot object render frame.");
			}
			if (item != 0) animation(Items[item - 1].AnimInfo);
			const uint8_t corpse = static_cast<uint8_t>(dCorpse[x][y]);
			if (corpse != 0) {
				const auto &value = Corpses[(corpse & 0x1F) - 1];
				Require(static_cast<bool>(value.sprites) && (!value.sprites->isSheet() || (corpse >> 5) < value.sprites->sheet().numLists()), "Missing snapshot corpse graphics.");
				const auto sprites = value.spritesForDirection(static_cast<Direction>(corpse >> 5));
				Require(value.frame >= 0 && static_cast<uint32_t>(value.frame) < sprites.numSprites(), "Invalid snapshot corpse render frame.");
				if (value.translationPaletteIndex != 0) Require(Monsters[value.translationPaletteIndex - 1].uniqueMonsterTRN != nullptr, "Missing snapshot corpse palette.");
			}
		}
	}
}

void CopyPlayerValues(Player &to, const Player &from)
{
	Writer writer;
	PlayerFields(writer, from);
	Reader reader(writer.bytes);
	PlayerFields(reader, to);
}
void CopyMonsterValues(Monster &to, const Monster &from)
{
	Writer writer;
	MonsterFields(writer, from);
	Reader reader(writer.bytes);
	MonsterFields(reader, to);
}
void CopyTownerValues(Towner &to, const Towner &from)
{
	Writer writer;
	TownerFields(writer, from);
	Reader reader(writer.bytes);
	TownerFields(reader, to);
}

} // namespace

bool EngineSnapshotReady(std::string &reason)
{
	if (!gbRunGame || MyPlayer == nullptr || Players.empty() || Players.size() > MAX_PLRS || MyPlayerId >= Players.size())
		reason = "Wait for an active game.";
	else if (gbBufferMsgs != 0 || gbGameDestroyed)
		reason = "Wait until the game has finished joining.";
	else if (gGameLogicStep != GameLogicStep::None)
		reason = "Wait until the current game tick has completed.";
	else if (gmenu_is_active() || stextflag != TalkID::None || IsStashOpen || IsWithdrawGoldOpen || dropGoldFlag || talkflag || qtextflag || HelpFlag || DoomFlag)
		reason = "Close the active transaction or menu before capturing a state.";
	else if (Missiles.size() > MaxMissiles)
		reason = "This scene exceeds the snapshot missile limit.";
	else {
		for (const auto &player : Players) {
			if (!player.plractive) continue;
			if (player._pLvlChanging || player._pmode == PM_NEWLVL || player._pmode == PM_QUIT) {
				reason = "Wait until every level transition has completed.";
				return false;
			}
		}
		reason.clear();
		return true;
	}
	return false;
}

std::vector<std::byte> CaptureEngineSnapshot()
{
	std::string reason;
	Require(EngineSnapshotReady(reason), reason.c_str());
	Writer writer;
	writer.bytes.reserve(1024 * 1024);
	Header(writer);
	uint32_t random = GetLCGEngineState();
	Fields(writer, sgGameInitInfo, random, gSaveNumber);
	WorldRefs world;
	WorldFields(writer, world);
	for (const auto &player : Players) {
		PlayerFields(writer, player);
		uint32_t preview = PreviewSpriteId(player);
		Fields(writer, preview);
	}
	uint32_t monsterCount = static_cast<uint32_t>(ActiveMonsterCount);
	uint32_t types = static_cast<uint32_t>(LevelMonsterTypeCount);
	Fields(writer, monsterCount, types);
	for (size_t i = 0; i < LevelMonsterTypeCount; ++i)
		Fields(writer, LevelMonsterTypes[i].type, LevelMonsterTypes[i].placeFlags, LevelMonsterTypes[i].corpseId);
	for (const auto &monster : Monsters)
		MonsterFields(writer, monster);
	for (const auto &item : Items)
		ItemFields(writer, item);
	for (const auto &object : Objects)
		ObjectFields(writer, object);
	uint32_t missileCount = static_cast<uint32_t>(Missiles.size());
	Fields(writer, missileCount);
	for (const auto &missile : Missiles)
		MissileFields(writer, missile);
	for (const auto &towner : Towners)
		TownerFields(writer, towner);
	for (const auto &corpse : Corpses)
		Fields(writer, corpse.frame, corpse.width, corpse.translationPaletteIndex);
	for (const auto &item : smithitem)
		ItemFields(writer, item);
	for (const auto &item : healitem)
		ItemFields(writer, item);
	for (const auto &item : witchitem)
		ItemFields(writer, item);
	for (const auto &item : premiumitems)
		ItemFields(writer, item);
	ItemFields(writer, boyitem);
	Fields(writer, CornerStone.position, CornerStone.activated);
	ItemFields(writer, CornerStone.item);
	uint32_t stashSize = static_cast<uint32_t>(Stash.stashList.size());
	Fields(writer, stashSize);
	for (const auto &item : Stash.stashList)
		ItemFields(writer, item);
	auto records = CaptureItemGetRecords();
	uint32_t recordCount = static_cast<uint32_t>(records.size());
	Fields(writer, recordCount);
	for (const auto &record : records)
		Value(writer, record);
	auto sync = CaptureSyncState();
	bool visionDirty = CaptureVisionDirty();
	int32_t objectCursor = ObjectUnderCursor == nullptr ? -1 : static_cast<int32_t>(ObjectUnderCursor->GetId());
	int32_t playerCursor = PlayerUnderCursor == nullptr ? -1 : PlayerUnderCursor->getId();
	int32_t inspectPlayer = InspectPlayer == nullptr ? -1 : InspectPlayer->getId();
	Fields(writer, sync, visionDirty, objectCursor, playerCursor, inspectPlayer);
	auto monsterRuntime = CaptureMonsterRuntime();
	auto objectRuntime = CaptureObjectRuntime();
	auto questRuntime = CaptureQuestRuntime();
	auto portalRuntime = CapturePortalRuntime();
	auto diabloRuntime = CaptureDiabloSnapshotRuntime();
	Fields(writer, monsterRuntime, objectRuntime, questRuntime, portalRuntime, diabloRuntime);
	const auto text = InfoString.str();
	writer.Blob(std::span<const std::byte>(reinterpret_cast<const std::byte *>(text.data()), text.size()));
	if (!gbIsMultiplayer) {
		auto multi = CaptureMultiSnapshot();
		MultiFields(writer, multi);
		writer.Blob(multi.high);
		writer.Blob(multi.low);
		auto nthread = CaptureNthreadSnapshot();
		NthreadFields(writer, nthread);
		for (const auto &message : nthread.messages)
			writer.Blob(message);
		auto timed = CaptureTimedMessages();
		uint32_t count = static_cast<uint32_t>(timed.size());
		Require(count <= 4096, "Too many delayed messages for a snapshot.");
		Fields(writer, count);
		for (const auto &message : timed) {
			Fields(writer, message.delay);
			writer.Blob(message.data);
		}
		writer.Blob(CaptureLoopbackSnapshot());
	}
	auto archive = pfile_capture_snapshot();
	uint32_t entries = static_cast<uint32_t>(archive.size());
	Fields(writer, entries);
	for (const auto &[name, data] : archive) {
		writer.Blob(std::span<const std::byte>(reinterpret_cast<const std::byte *>(name.data()), name.size()));
		writer.Blob(data);
	}
	const auto delta = gbIsMultiplayer ? CaptureMultiplayerDelta() : std::vector<std::byte> {};
	writer.Blob(delta);
	Require(writer.bytes.size() <= MaxSnapshotSize, "Engine snapshot exceeds the size limit.");
	return std::move(writer.bytes);
}

EngineSnapshotInfo InspectEngineSnapshot(std::span<const std::byte> bytes)
{
	Reader reader(bytes);
	return Header(reader);
}
void ValidateEngineSnapshot(std::span<const std::byte> bytes) { Decode(bytes); }

void RestoreEngineSnapshot(std::span<const std::byte> bytes)
{
	auto s = Decode(bytes); // Full decode and bounds checks before game mutation.
	struct InputRoute {
		EventHandler previous = ExchangeSnapshotEventHandler([](const SDL_Event &event, uint16_t) {
			// LoadGame pumps SDL during its progress screen. A fresh viewer has
			// no gameplay handler, and old input must never drive a half-loaded world.
			if (event.type == SDL_QUIT) RetroCoreExit(0);
		});
		~InputRoute() { ExchangeSnapshotEventHandler(previous); }
	} inputRoute;
	const bool fast = SameResources(*s);
	// A foreign/autoloaded state must never inherit an arbitrary menu selection.
	const auto &hero = s->players[s->info.player];
	const uint32_t nativeSlot = RetroCoreReadOnly() ? gSaveNumber
	                                                : pfile_resolve_snapshot_hero(s->nativeSaveSlot, s->info.multiplayer, hero._pName, hero._pClass);
	// Discard UI from the abandoned future without completing a transaction.
	// CloseStash() intentionally is not used: it may drop a held item.
	gmenu_set_items(nullptr, nullptr);
	stextflag = TalkID::None;
	ReleaseStoreBtn();
	IsStashOpen = false;
	CloseGoldWithdraw();
	CloseGoldDrop();
	if (talkflag) control_reset_talk();
	qtextflag = false;
	HelpFlag = false;
	if (DoomFlag) doom_close();
	if (Players.size() != s->info.players) Players.resize(s->info.players);
	MyPlayerId = s->info.player;
	MyPlayer = &Players[MyPlayerId];
	gSaveNumber = nativeSlot;
	gbIsMultiplayer = s->info.multiplayer;
	sgGameInitInfo = s->game;
	if (!gbIsMultiplayer && !DvlNet_HasSnapshotLoopback()) Require(NetInitSnapshotSolo(), "Cannot bootstrap the snapshot's single-player transport.");
	struct MemoryRoute {
		explicit MemoryRoute(const MemorySaveArchive &archive) { pfile_set_snapshot_read_archive(&archive); }
		~MemoryRoute() { pfile_set_snapshot_read_archive(nullptr); }
	} route(s->archive);
	if (s->info.multiplayer) {
		std::string error;
		Require(RestoreMultiplayerDelta(s->delta, error), "Cannot restore multiplayer delta.");
	}
	if (!fast) LoadGame(!gbRunGame);
	// Never use CalcPlrItemVals here: it rewrites exact restored gameplay fields.
	for (size_t i = 0; i < s->players.size(); ++i) {
		Player &to = Players[i];
		const Player &from = s->players[i];
		const bool reload = !fast || to._pClass != from._pClass || to._pgfxnum != from._pgfxnum || !to.plractive;
		CopyPlayerValues(to, from);
		if (to.plractive && to.isOnActiveLevel()) {
			if (reload) {
				SetPlrAnims(to);
				InitPlayerGFX(to);
			}
			LoadPlrGFX(to, to.getGraphic());
			SyncPlrAnim(to);
			CopyPlayerValues(to, from); // Reapply exact timing after resource setup.
		}
		to.previewCelSprite = std::nullopt;
		const uint32_t preview = s->playerVisual[i].preview;
		if (preview != NoSprite && !HeadlessMode) {
			const unsigned graphic = preview >> 24;
			const unsigned direction = (preview >> 16) & 0xFF;
			const unsigned frame = preview & 0xFFFF;
			Require(graphic < to.AnimationData.size() && direction < 8, "Invalid preview sprite identity.");
			LoadPlrGFX(to, static_cast<player_graphic>(graphic));
			const auto sprites = to.AnimationData[graphic].spritesForDirection(static_cast<Direction>(direction));
			Require(frame < sprites.numSprites(), "Invalid preview sprite frame.");
			to.previewCelSprite = sprites[frame];
		}
	}
	gbActivePlayers = 0;
	for (const auto &player : Players)
		if (player.plractive) ++gbActivePlayers;
	for (size_t i = 0; i < MaxMonsters; ++i) {
		if (Monsters[i].uniqueType != s->monsters[i].uniqueType) Monsters[i].uniqueMonsterTRN.reset();
		CopyMonsterValues(Monsters[i], s->monsters[i]);
	}
	ActiveMonsterCount = s->monsterCount;
	for (size_t i = 0; i < s->monsterTypes.size(); ++i) {
		LevelMonsterTypes[i].placeFlags = s->monsterTypes[i].placeFlags;
		LevelMonsterTypes[i].corpseId = s->monsterTypes[i].corpseId;
	}
	Missiles.clear();
	for (const auto &missile : s->missiles) {
		Missile value = missile;
		SetMissDir(value, value._mimfnum); // Bind current assets, then restore exact scalar timing.
		const auto sprites = value._miAnimData;
		value = missile;
		value._miAnimData = sprites;
		Missiles.push_back(std::move(value));
	}
	for (unsigned i = 0; i < s->monsterCount; ++i) {
		const int id = s->world.ActiveMonsters[i];
		SyncMonsterAnim(Monsters[id], !fast);
		CopyMonsterValues(Monsters[id], s->monsters[id]);
	}
	for (unsigned i = 0; i < MAXITEMS + 1; ++i) {
		Items[i] = s->items[i];
		if (!Items[i].isEmpty()) GetItemFrm(Items[i]);
	}
	for (unsigned i = 0; i < MAXOBJECTS; ++i)
		Objects[i] = s->objects[i];
	for (int i = 0; i < s->world.ActiveObjectCount; ++i)
		SyncObjectAnim(Objects[s->world.ActiveObjects[i]], false);
	for (unsigned i = 0; i < NUM_TOWNERS; ++i)
		CopyTownerValues(Towners[i], s->towners[i]);
	for (unsigned i = 0; i < MaxCorpses; ++i) {
		Corpses[i].frame = s->corpses[i].frame;
		Corpses[i].width = s->corpses[i].width;
		Corpses[i].translationPaletteIndex = s->corpses[i].palette;
	}
	std::copy(s->smith.begin(), s->smith.end(), std::begin(smithitem));
	std::copy(s->healer.begin(), s->healer.end(), std::begin(healitem));
	std::copy(s->witch.begin(), s->witch.end(), std::begin(witchitem));
	std::copy(s->premium.begin(), s->premium.end(), std::begin(premiumitems));
	boyitem = s->boy;
	CornerStone = s->cornerstone;
	LoadStash();
	Stash.stashList = std::move(s->stash);
	Stash.dirty = true;
	RestoreItemGetRecords(s->itemRecords);
	RestoreSyncState(s->sync);
	RestoreMonsterRuntime(s->monsterRuntime);
	RestoreObjectRuntime(s->objectRuntime);
	RestoreQuestRuntime(s->questRuntime);
	RestorePortalRuntime(s->portalRuntime);
	RestoreDiabloSnapshotRuntime(s->diabloRuntime);
	InfoString = std::move(s->infoText);
	if (s->info.multiplayer) {
		std::string error;
		Require(RestoreMultiplayerDelta(s->delta, error), "Cannot reinstall multiplayer delta.");
	}
	InstallWorld(s->world);
	ValidateRenderBindings();
	palette_update();
	RestoreVisionDirty(s->visionDirty);
	ObjectUnderCursor = s->objectCursor < 0 ? nullptr : &Objects[s->objectCursor];
	PlayerUnderCursor = s->playerCursor < 0 ? nullptr : &Players[s->playerCursor];
	InspectPlayer = s->inspectPlayer < 0 ? MyPlayer : &Players[s->inspectPlayer];
	if (!s->info.multiplayer) {
		pfile_install_snapshot_levels(s->archive);
		RestoreLoopbackSnapshot(s->loopback);
		RestoreMultiSnapshot(s->multi);
		RestoreTimedMessages(s->timedMessages);
		RestoreNthreadSnapshot(s->nthread);
	}
	SetRndSeed(s->random);
	sgdwGameLoops = s->info.tick;
	if (!RetroCoreReadOnly()) {
		ResetSnapshotInputState();
		RetroCoreResetInputAfterState();
	}
	// The core uses a software cursor. Do not call NewCursor here: it can clear
	// HoldItem or execute a drop; pcurs and cursor coordinates are already exact.
}

} // namespace devilution
#endif
