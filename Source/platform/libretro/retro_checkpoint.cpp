// NelfePlay coordinated complete engine snapshots. The party is frozen at a
// common game tick before any snapshot is published or restored.
#include "platform/libretro/retro_checkpoint.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_party.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <span>
#include <stdexcept>

#include <SDL.h>

#include "control.h"
#include "cursor.h"
#include "diablo.h"
#include "dvlnet/retro_netpacket.h"
#include "engine/random.hpp"
#include "gmenu.h"
#include "inv.h"
#include "loadsave.h"
#include "missiles.h"
#include "msg.h"
#include "multi.h"
#include "nthread.h"
#include "options.h"
#include "pfile.h"
#include "platform/libretro/retro_frontend.h"
#include "player.h"
#include "qol/stash.h"
#include "stores.h"
#include "storm/storm_net.hpp"

namespace devilution {
namespace {
using namespace checkpoint;
enum class Action : uint8_t { Save = 1,
	Resume = 2 };
enum class Op : uint8_t { Begin = 1,
	Offer,
	Arm,
	Frozen,
	Drain,
	Prepared,
	Commit,
	Ack,
	Release,
	Abort };
enum class Phase { Idle,
	Preparing,
	Armed,
	Frozen,
	Draining,
	Prepared,
	Acknowledged };

std::atomic<int> Request { 0 };
std::atomic<bool> RequestQuiet { false };
// Automatic (party) operations: shorter timeout and brief notices on every seat.
bool Quiet = false;
std::filesystem::path Root;
std::vector<std::string> ContentFiles;
Digest Content {};
bool ContentReady = false;
Phase State = Phase::Idle;
Action Operation = Action::Save;
Manifest Common;
Id Transaction {};
uint8_t Seat = 0;
uint8_t Offered = 0, Frozen = 0, Prepared = 0, Acknowledged = 0;
bool SentOffer = false;
bool Applied = false;
bool Applying = false;
bool WasRosterLocked = false;
bool ResumedSession = false;
uint32_t Target = 0, PrepareTick = 0, Started = 0;
uint32_t Status = 0, StatusTick = 0, Generation = 0;
std::array<uint32_t, 4> Offers {};
Digest LocalPart {}, ManifestHash {};
Bytes RestoreMetadata;
Bytes RestoreEngine;

// The coordinator is the RetroArch host's native seat (0 unless an automatic
// party restored a group whose host sat elsewhere).
uint8_t Host() { return net::GetCheckpointHostSlot(); }

uint8_t CurrentMask()
{
	uint8_t mask = 0;
	for (unsigned slot = 0; slot < std::min<size_t>(4, Players.size()); ++slot)
		if (Players[slot].plractive) mask |= 1U << slot;
	return mask;
}

void EnsureContent()
{
	if (ContentReady) return;
	Writer w;
	for (const auto &path : ContentFiles)
		w.Array(HashFile(std::filesystem::u8path(path)));
	Content = Hash(w.data);
	ContentReady = true;
}

// A character name is compared up to its terminator only. CopyUtf8 leaves the
// rest of _pName as it was: a guest that created "Invite" in Players[0] and then
// received the host's "Hote" there holds "Hote\0e\0", the host "Hote\0\0\0", and
// every group save was refused while the names agreed (RetroArch bench, 05/12).
std::array<uint8_t, 32> NameUpToTerminator(const uint8_t *name, size_t size)
{
	std::array<uint8_t, 32> result {};
	const size_t limit = std::min<size_t>(31, size);
	for (size_t i = 0; i < limit && name[i] != 0; ++i)
		result[i] = name[i];
	return result;
}

std::array<Identity, 4> Normalized(std::array<Identity, 4> players)
{
	for (auto &player : players)
		player.name = NameUpToTerminator(player.name.data(), player.name.size());
	return players;
}

std::array<Identity, 4> Identities()
{
	std::array<Identity, 4> players {};
	for (unsigned slot = 0; slot < std::min<size_t>(4, Players.size()); ++slot) {
		if (!Players[slot].plractive) continue;
		const auto &p = Players[slot];
		players[slot].name = NameUpToTerminator(reinterpret_cast<const uint8_t *>(p._pName), sizeof(p._pName));
		players[slot].heroClass = static_cast<uint8_t>(p._pClass);
	}
	return players;
}

uint8_t CurrentMode() { return (gbIsSpawn ? 1 : 0) | (gbIsHellfire ? 2 : 0); }

bool WorldReady()
{
	if (!gbRunGame || !gbIsMultiplayer || MyPlayer == nullptr || gbGameDestroyed || gbBufferMsgs != 0)
		return false;
	std::string reason;
	return EngineSnapshotReady(reason);
}

void ValidateParty(const Manifest &manifest)
{
	const auto peer = net::GetCheckpointPeerState();
	if (!peer.joined || peer.localSlot > 3 || peer.localSlot != MyPlayerId || peer.playerMask != CurrentMask())
		throw std::runtime_error("Wait until every player has finished joining the game.");
	if (peer.playerMask != manifest.playerMask || manifest.playerMask < 3
	    || (manifest.playerMask != 3 && manifest.playerMask != 7 && manifest.playerMask != 15))
		throw std::runtime_error("A checkpoint needs the same complete party in seats 1 to 4.");
	// Manifests written before nelfeplay.9 may carry the leftover bytes.
	if (Normalized(manifest.players) != Identities())
		throw std::runtime_error("Select the checkpoint's characters in the same player seats.");
	if (manifest.mode != CurrentMode() || manifest.content != Content || manifest.build != CurrentBuild())
		throw std::runtime_error("Checkpoint content, game mode or core release differs.");
	if (!WorldReady())
		throw std::runtime_error("Wait until level transitions and player joins have finished before saving the group.");
}

Bytes Message(Op op, const Bytes &payload = {})
{
	Writer w;
	w.Raw("NPC1", 4);
	w.U8(static_cast<uint8_t>(op));
	w.U8(static_cast<uint8_t>(Operation));
	w.U8(Common.playerMask);
	w.U8(Quiet ? 1 : 0);
	w.Array(Transaction);
	w.Array(Common.id);
	w.Raw(payload.data(), payload.size());
	return w.data;
}

void Send(uint8_t destination, Op op, const Bytes &payload = {})
{
	if (!net::SendCheckpointControl(destination, Message(op, payload)))
		throw std::runtime_error("Checkpoint control channel is unavailable.");
	DvlNet_PumpCheckpointControl();
}

void Broadcast(Op op, const Bytes &payload = {}) { Send(net::CheckpointBroadcast, op, payload); }

void Fail(const std::string &reason, bool announce = true)
{
	if (State != Phase::Idle && announce) {
		try {
			Send(Seat == Host() ? net::CheckpointBroadcast : Host(), Op::Abort, Bytes(reason.begin(), reason.begin() + std::min<size_t>(reason.size(), 240)));
		} catch (...) {
		}
	}
	const bool unsafe = Applied || Applying;
	State = Phase::Idle;
	Status = unsafe ? 8 : 7;
	const bool quiet = Quiet && !unsafe && Operation == Action::Save;
	Applying = false;
	net::SetCheckpointRosterLocked(WasRosterLocked || ResumedSession);
	last_tick = SDL_GetTicks();
	ProgressToNextGameTick = 0;
	RetroCoreNotify(quiet ? "Party save postponed: " + reason : "Checkpoint cancelled: " + reason);
	if (unsafe) RetroCoreFatal("Coordinated restore failed after loading began. Close this session and retry the complete checkpoint; characters were not saved.");
}

void EncodeGameData(Writer &w)
{
	w.U32(sgGameInitInfo.dwSeed);
	w.U32(sgGameInitInfo.programid);
	w.U8(sgGameInitInfo.versionMajor);
	w.U8(sgGameInitInfo.versionMinor);
	w.U8(sgGameInitInfo.versionPatch);
	w.U8(static_cast<uint8_t>(sgGameInitInfo.nDifficulty));
	w.U8(sgGameInitInfo.nTickRate);
	w.U8(sgGameInitInfo.bRunInTown);
	w.U8(sgGameInitInfo.bTheoQuest);
	w.U8(sgGameInitInfo.bCowQuest);
	w.U8(sgGameInitInfo.bFriendlyFire);
	w.U8(sgGameInitInfo.fullQuests);
}

GameData DecodeGameData(Reader &r)
{
	GameData game {};
	game.size = sizeof(game);
	game.dwSeed = r.U32();
	game.programid = r.U32();
	game.versionMajor = r.U8();
	game.versionMinor = r.U8();
	game.versionPatch = r.U8();
	game.nDifficulty = static_cast<_difficulty>(r.U8());
	game.nTickRate = r.U8();
	game.bRunInTown = r.U8();
	game.bTheoQuest = r.U8();
	game.bCowQuest = r.U8();
	game.bFriendlyFire = r.U8();
	game.fullQuests = r.U8();
	if (game.nDifficulty > DIFF_HELL || game.nTickRate == 0 || game.nTickRate > 60
	    || game.bRunInTown > 1 || game.bTheoQuest > 1 || game.bCowQuest > 1 || game.bFriendlyFire > 1 || game.fullQuests > 1)
		throw std::runtime_error("Invalid checkpoint game settings.");
	return game;
}

Bytes Metadata()
{
	Writer w;
	w.Raw("NPCD", 4);
	w.U32(FormatVersion);
	w.Array(Common.id);
	w.U8(Seat);
	w.U8(Common.playerMask);
	w.U8(CurrentMode());
	w.U32(sgdwGameLoops);
	w.U32(GetLCGEngineState());
	EncodeGameData(w);
	w.Array(Content);
	w.Array(CurrentBuild());
	return w.data;
}

struct MetadataValues {
	uint32_t tick;
	uint32_t random;
	GameData game;
};
MetadataValues ParseMetadata(const Bytes &data)
{
	Reader r { data };
	char magic[4];
	r.Raw(magic, 4);
	if (std::memcmp(magic, "NPCD", 4) != 0 || r.U32() != FormatVersion || r.Array<16>() != Common.id
	    || r.U8() != Seat || r.U8() != Common.playerMask || r.U8() != Common.mode)
		throw std::runtime_error("Checkpoint seat metadata does not match the manifest.");
	MetadataValues values;
	values.tick = r.U32();
	values.random = r.U32();
	values.game = DecodeGameData(r);
	if (values.tick != Common.tick || r.Array<32>() != Content || r.Array<32>() != CurrentBuild())
		throw std::runtime_error("Checkpoint tick or content differs.");
	r.End();
	return values;
}

void ValidateBundle()
{
	const auto directory = SeatDirectory(Root, Common.id, Seat);
	const auto manifestBytes = ReadFile(directory / "manifest.bin", 4096);
	if (manifestBytes != EncodeManifest(Common)) throw std::runtime_error("This seat does not have the same committed group checkpoint.");
	LocalPart = BundleDigest(directory);
	if (LocalPart != Common.parts[Seat]) throw std::runtime_error("Checkpoint file verification failed; a file is missing, incomplete or changed.");
	RestoreMetadata = ReadFile(directory / "metadata.bin", 4096);
	const auto metadata = ParseMetadata(RestoreMetadata);
	if (metadata.game.fullQuests != sgGameInitInfo.fullQuests)
		throw std::runtime_error("Create the new game with the same multiplayer quest mode as the checkpoint.");
	RestoreEngine = ReadFile(directory / "engine.bin");
	ValidateEngineSnapshot(std::span<const std::byte>(reinterpret_cast<const std::byte *>(RestoreEngine.data()), RestoreEngine.size()));
}

void StageSnapshot()
{
	Status = 3;
	const auto directory = SeatDirectory(Root, Common.id, Seat);
	if (std::filesystem::exists(directory)) throw std::runtime_error("Checkpoint identifier already exists; no files were replaced.");
	const auto staging = Root / ("staging-" + Hex(Common.id) + "-" + std::to_string(Seat));
	if (!std::filesystem::create_directories(staging)) throw std::runtime_error("Cannot create a fresh checkpoint staging directory.");
	// This checked write catches a missing/unwritable volume before entering the
	// native MPQ writer. A failed stage never changes a previous commit marker.
	WriteFile(staging / "metadata.bin", Metadata());
	const auto snapshot = CaptureEngineSnapshot();
	WriteFile(staging / "engine.bin", Bytes(reinterpret_cast<const uint8_t *>(snapshot.data()), reinterpret_cast<const uint8_t *>(snapshot.data()) + snapshot.size()));
	// Adventure: the seat's native hero and stash travel with its part.
	RetroPartyStageExtras(staging);
	LocalPart = BundleDigest(staging);
	CommitDirectory(staging, directory);
	// Re-open every file at its final, immutable location before PREPARED.
	if (BundleDigest(directory) != LocalPart) throw std::runtime_error("Checkpoint changed during staging.");
}

void ApplySnapshot()
{
	ValidateBundle();
	const auto values = ParseMetadata(RestoreMetadata);
	Applying = true;
	Applied = true; // An incomplete restore never persists ordinary heroes.
	Status = 5;
	RestoreEngineSnapshot(std::span<const std::byte>(reinterpret_cast<const std::byte *>(RestoreEngine.data()), RestoreEngine.size()));
	if (sgdwGameLoops != values.tick || GetLCGEngineState() != values.random)
		throw std::runtime_error("The restored engine tick or random generator differs from its manifest.");
	StatusTick = values.tick;
	Applying = false;
	if (!WorldReady()) throw std::runtime_error("The restored group contains an unfinished level transition.");
}

void BeginLocal(Action action, const Id &transaction, const Manifest &manifest)
{
	EnsureContent();
	ValidateParty(manifest);
	Seat = static_cast<uint8_t>(MyPlayerId);
	Operation = action;
	Transaction = transaction;
	Common = manifest;
	WasRosterLocked = ResumedSession;
	Offered = Frozen = Prepared = Acknowledged = 0;
	SentOffer = Applied = Applying = false;
	Target = 0;
	PrepareTick = sgdwGameLoops;
	Started = SDL_GetTicks();
	Offers.fill(0);
	State = Phase::Preparing;
	Status = 1;
	StatusTick = Common.tick;
	net::SetCheckpointRosterLocked(true);
	LastMouseButtonAction = MouseActionType::None;
	sgOptions.Padmapper.ReleaseAllActiveButtons();
	if (Operation == Action::Resume) ValidateBundle();
	if (!Quiet || Operation == Action::Resume)
		RetroCoreNotify(Operation == Action::Save ? "Coordinating group checkpoint: waiting for the shared tick barrier..." : "Verifying the group checkpoint before restoring...");
}

void StartRequest(bool resume, bool quiet)
{
	if (State != Phase::Idle) throw std::runtime_error("A checkpoint operation is already in progress.");
	if (!net::RetroNetIsHost() || MyPlayerId != Host()) throw std::runtime_error("Only player 1, the host, can request a group save or resume.");
	Quiet = quiet;
	Operation = resume ? Action::Resume : Action::Save; // failure notices name the right operation
	EnsureContent();
	Manifest manifest;
	const Id transaction = NewId();
	if (resume) {
		const auto id = ReadLatest(Root, static_cast<uint8_t>(MyPlayerId));
		manifest = DecodeManifest(ReadFile(SeatDirectory(Root, id, static_cast<uint8_t>(MyPlayerId)) / "manifest.bin", 4096));
		if (manifest.id != id) throw std::runtime_error("The latest checkpoint marker is invalid.");
	} else {
		manifest.id = transaction;
		manifest.playerMask = CurrentMask();
		manifest.mode = CurrentMode();
		manifest.players = Identities();
		manifest.content = Content;
		manifest.build = CurrentBuild();
	}
	BeginLocal(resume ? Action::Resume : Action::Save, transaction, manifest);
	Broadcast(Op::Begin, EncodeManifest(Common));
}

void Release()
{
	if (Operation == Action::Save && Seat != Host()) {
		try {
			WriteLatest(Root, Seat, Common.id);
		} catch (const std::exception &) {
			// The complete manifest and files are already durable on every seat.
			// The host selects the ID for resume; a guest's optional local index
			// cannot invalidate an otherwise committed group checkpoint.
			RetroCoreNotify("Group checkpoint committed, but this seat's latest index could not be updated. Keep its checkpoint folder for the host's resume request.");
		}
	} else if (Operation == Action::Resume) {
		ResumedSession = true;
		Stash.dirty = true;
	}
	State = Phase::Idle;
	Status = Operation == Action::Save ? 4 : 6;
	StatusTick = Common.tick;
	++Generation;
	Applied = Applying = false;
	net::SetCheckpointRosterLocked(ResumedSession);
	last_tick = SDL_GetTicks();
	ProgressToNextGameTick = 0;
	if (Quiet && Operation == Action::Save)
		RetroCoreNotify("Party saved.");
	else
		RetroCoreNotify(Operation == Action::Save ? "Group checkpoint saved and verified by every player." : "Group checkpoint restored. Everyone can continue playing.");
	RetroPartyCheckpointReleased(Operation == Action::Resume, Hex(Common.id), Seat);
}

void CommitLocal(const Bytes &bytes)
{
	if (Operation == Action::Resume) Applied = true;
	const auto manifest = DecodeManifest(bytes);
	Manifest expected = Common;
	if (Operation == Action::Save) expected.parts = manifest.parts;
	if (EncodeManifest(expected) != bytes || manifest.parts[Seat] != LocalPart)
		throw std::runtime_error("Checkpoint commit does not match this seat's prepared files.");
	Common = manifest;
	ManifestHash = Hash(bytes);
	if (Operation == Action::Save) {
		if (BundleDigest(SeatDirectory(Root, Common.id, Seat)) != LocalPart) throw std::runtime_error("Checkpoint files changed before commit.");
		AtomicWrite(SeatDirectory(Root, Common.id, Seat) / "manifest.bin", bytes);
	} else {
		// Once the group has entered the apply phase, even a local validation
		// failure closes the new session. No participant may continue a mixture
		// of restored and fresh worlds or write those characters on unload.
		Applied = true;
		ApplySnapshot();
	}
	State = Phase::Acknowledged;
	if (Seat == Host())
		Acknowledged |= 1U << Seat;
	else
		Send(Host(), Op::Ack, Bytes(ManifestHash.begin(), ManifestHash.end()));
}

void DrainedLocal()
{
	// DRAIN follows every participant's FROZEN marker and all native messages
	// relayed before those markers. The engine is stopped; process the remaining
	// native messages, then require zero unresolved gameplay work.
	multi_process_network_packets();
	DvlNet_PumpCheckpointControl();
	const auto queue = net::GetCheckpointQueueState();
	// The host can freeze last: its final native header is then queued before
	// DRAIN, but the frontend has not necessarily transmitted either yet. Keep
	// pumping/rendering until the reliable FIFO is empty instead of treating
	// this ordinary thread hand-off as a failed checkpoint.
	if (queue.nativeMessages != 0 || queue.inboundMessages != 0 || queue.outboundMessages != 0 || queue.pendingLifecycle != 0)
		return;
	const bool worldReady = WorldReady();
	const bool messagesIdle = multi_checkpoint_messages_idle();
	if (!worldReady || !messagesIdle)
		throw std::runtime_error("The group has a pending transition or item transfer; wait briefly and retry (world="
		    + std::to_string(worldReady) + ", commands=" + std::to_string(messagesIdle) + ").");
	if (Operation == Action::Save)
		StageSnapshot();
	else
		ValidateBundle();
	State = Phase::Prepared;
	if (Seat == Host()) {
		Prepared |= 1U << Seat;
		if (Operation == Action::Save) Common.parts[Seat] = LocalPart;
	} else
		Send(Host(), Op::Prepared, Bytes(LocalPart.begin(), LocalPart.end()));
}

void Handle(uint8_t sender, const Bytes &bytes)
{
	Reader r { bytes };
	char magic[4];
	r.Raw(magic, 4);
	if (std::memcmp(magic, "NPC1", 4) != 0) return;
	const auto op = static_cast<Op>(r.U8());
	const auto action = static_cast<Action>(r.U8());
	const uint8_t mask = r.U8();
	const uint8_t flags = r.U8();
	if (flags > 1) return;
	const auto transaction = r.Array<16>();
	const auto id = r.Array<16>();
	const Bytes payload(bytes.begin() + r.offset, bytes.end());
	if (op == Op::Begin) {
		if (sender != Host() || MyPlayerId == Host() || State != Phase::Idle || (action != Action::Save && action != Action::Resume)) return;
		const auto manifest = DecodeManifest(payload);
		if (manifest.id != id || manifest.playerMask != mask) return;
		// Install the envelope first so an eligibility failure can notify the host
		// using the correct transaction instead of leaving it waiting until timeout.
		Operation = action;
		Transaction = transaction;
		Common = manifest;
		Quiet = flags == 1;
		Seat = static_cast<uint8_t>(MyPlayerId);
		State = Phase::Preparing;
		Applied = Applying = false;
		BeginLocal(action, transaction, manifest);
		return;
	}
	if (State == Phase::Idle || transaction != Transaction || id != Common.id || mask != Common.playerMask
	    || action != Operation || sender > 3 || (Common.playerMask & (1U << sender)) == 0)
		return;
	Reader body { payload };
	switch (op) {
	case Op::Offer:
		if (Seat == Host() && State == Phase::Preparing) {
			Offers[sender] = body.U32();
			body.End();
			Offered |= 1U << sender;
		}
		break;
	case Op::Arm:
		if (sender == Host() && State == Phase::Preparing && SentOffer) {
			Target = body.U32();
			body.End();
			if (Target <= sgdwGameLoops || Target - sgdwGameLoops > 1200) throw std::runtime_error("The checkpoint tick barrier was missed.");
			if (Operation == Action::Save) Common.tick = Target;
			StatusTick = Target;
			State = Phase::Armed;
		}
		break;
	case Op::Frozen:
		if (Seat == Host() && (State == Phase::Armed || State == Phase::Frozen)) {
			if (body.U32() != Target) throw std::runtime_error("Players stopped at different checkpoint ticks.");
			body.End();
			Frozen |= 1U << sender;
		}
		break;
	case Op::Drain:
		if (sender == Host() && State == Phase::Frozen) {
			body.End();
			State = Phase::Draining;
		}
		break;
	case Op::Prepared:
		if (Seat == Host() && (State == Phase::Draining || State == Phase::Prepared)) {
			const auto part = body.Array<32>();
			body.End();
			if (Operation == Action::Resume && part != Common.parts[sender]) throw std::runtime_error("A player has a different checkpoint bundle.");
			Common.parts[sender] = part;
			Prepared |= 1U << sender;
		}
		break;
	case Op::Commit:
		if (sender == Host() && State == Phase::Prepared) CommitLocal(payload);
		break;
	case Op::Ack:
		if (Seat == Host() && State == Phase::Acknowledged) {
			if (body.Array<32>() != ManifestHash) throw std::runtime_error("Checkpoint commit acknowledgements differ.");
			body.End();
			Acknowledged |= 1U << sender;
		}
		break;
	case Op::Release:
		if (sender == Host() && State == Phase::Acknowledged) {
			if (body.Array<32>() != ManifestHash) throw std::runtime_error("Invalid checkpoint release.");
			body.End();
			Release();
		}
		break;
	case Op::Abort:
		if (sender == Host() || Seat == Host()) Fail(payload.empty() ? "A participant cancelled the operation." : std::string(payload.begin(), payload.end()), Seat == Host());
		break;
	default: break;
	}
}
} // namespace

void RetroCheckpointConfigure(const std::string &savePath, const std::vector<std::string> &contentFiles)
{
	Root = std::filesystem::u8path(savePath) / "checkpoints";
	ContentFiles = contentFiles;
	ContentReady = false;
	State = Phase::Idle;
	Status = StatusTick = Generation = 0;
	Applied = Applying = ResumedSession = WasRosterLocked = false;
	Common = {};
	Request = 0;
}
void RetroCheckpointRequest(bool resume) { Request.store(resume ? 2 : 1); }
void RetroCheckpointRequestAuto(bool resume)
{
	RequestQuiet.store(true);
	Request.store(resume ? 2 : 1);
}
bool RetroCheckpointIdle() { return State == Phase::Idle && Request.load() == 0; }
// A seat keeps playing until it offers its tick: a player inside a shop or a
// dialog can close it, then the seat freezes for the shared barrier.
bool RetroCheckpointInputBlocked() { return State != Phase::Idle && !(State == Phase::Preparing && !SentOffer); }
bool RetroCheckpointFrozen() { return State == Phase::Frozen || State == Phase::Draining || State == Phase::Prepared || State == Phase::Acknowledged; }
bool RetroCheckpointApplying() { return Applying || RetroCoreStateApplying(); }
bool RetroCheckpointMayPersistCharacters() { return !RetroCoreReadOnly() && !RetroCoreStateApplying() && !Applied && !Applying && !(Operation == Action::Resume && State != Phase::Idle); }
uint32_t RetroCheckpointStatus() { return Status; }
uint32_t RetroCheckpointTick() { return StatusTick; }
uint32_t RetroCheckpointGeneration() { return Generation; }
std::string RetroCheckpointId() { return Status == 0 ? std::string() : Hex(Common.id); }
std::array<uint8_t, 32> RetroCheckpointContentHash()
{
	EnsureContent();
	return Content;
}

void RetroCheckpointUpdate()
{
	try {
		RetroPartyUpdate();
		DvlNet_PumpCheckpointControl();
		if (RetroCheckpointFrozen()) multi_process_network_packets();
		for (const auto &control : net::PollCheckpointControls()) {
			if (control.kind == net::CheckpointControl::Kind::Message)
				Handle(control.senderSlot, control.bytes);
			else if (State != Phase::Idle)
				throw std::runtime_error("A participant disconnected before the group operation completed.");
		}
		const int command = Request.exchange(0);
		const bool quietRequest = command != 0 && RequestQuiet.exchange(false);
		if (command != 0) {
			if (State != Phase::Idle) {
				RetroCoreNotify("A group checkpoint operation is already in progress; this extra request was ignored.");
			} else if (!net::RetroNetIsHost() || MyPlayerId != Host()) {
				Status = 7;
				RetroCoreNotify("Only player 1, the host, can request a group save or resume.");
			} else
				StartRequest(command == 2, quietRequest);
		}
		if (State == Phase::Idle) return;
		const auto peers = net::GetCheckpointPeerState();
		if (!peers.joined || peers.playerMask != Common.playerMask || CurrentMask() != Common.playerMask)
			throw std::runtime_error("The party changed during the checkpoint operation.");
		if (SDL_GetTicks() - Started > (Quiet ? 45000U : 120000U)) throw std::runtime_error("Timed out waiting for all participants; the previous checkpoint remains selected.");
		if (State == Phase::Preparing && !SentOffer && sgdwGameLoops - PrepareTick >= 2 && WorldReady() && multi_checkpoint_messages_idle()) {
			SentOffer = true;
			if (Seat == Host()) {
				Offered |= 1U << Seat;
				Offers[Seat] = sgdwGameLoops;
			} else {
				Writer w;
				w.U32(sgdwGameLoops);
				Send(Host(), Op::Offer, w.data);
			}
		}
		if (State == Phase::Draining) DrainedLocal();
		if (Seat != Host()) return;
		if (State == Phase::Preparing && Offered == Common.playerMask) {
			Target = std::max(sgdwGameLoops, *std::max_element(Offers.begin(), Offers.end())) + 12;
			if (Operation == Action::Save) Common.tick = Target;
			StatusTick = Target;
			State = Phase::Armed;
			Writer w;
			w.U32(Target);
			Broadcast(Op::Arm, w.data);
		}
		if (State == Phase::Frozen && Frozen == Common.playerMask) {
			Broadcast(Op::Drain);
			State = Phase::Draining;
		}
		if (State == Phase::Prepared && Prepared == Common.playerMask) {
			const auto bytes = EncodeManifest(Common);
			if (Operation == Action::Resume) Applied = true;
			Broadcast(Op::Commit, bytes);
			CommitLocal(bytes);
		}
		if (State == Phase::Acknowledged && Acknowledged == Common.playerMask) {
			if (Operation == Action::Save) WriteLatest(Root, Seat, Common.id);
			Broadcast(Op::Release, Bytes(ManifestHash.begin(), ManifestHash.end()));
			Release();
		}
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &error) {
		Fail(error.what());
	}
}

void RetroCheckpointAfterGameTick()
{
	if (State != Phase::Armed || sgdwGameLoops < Target) return;
	try {
		if (sgdwGameLoops != Target || !WorldReady()) throw std::runtime_error("The party entered a level transition before the shared snapshot barrier.");
		State = Phase::Frozen;
		Status = 2;
		Writer w;
		w.U32(Target);
		if (Seat == Host())
			Frozen |= 1U << Seat;
		else
			Send(Host(), Op::Frozen, w.data);
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &error) {
		Fail(error.what());
	}
}
} // namespace devilution
