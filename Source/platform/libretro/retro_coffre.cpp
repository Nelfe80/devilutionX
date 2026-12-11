// NelfePlay (11/12) : le coffre du heros dans le havre. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_coffre.h"

#include <string>
#include <system_error>

#include "control.h"
#include "controls/plrctrls.h"
#include "cursor.h"
#include "diablo_msg.hpp"
#include "inv.h"
#include "items.h"
#include "pfile.h"
#include "player.h"
#include "qol/stash.h"
#include "utils/language.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_party_codec.h"

namespace devilution {
namespace {

enum class CoffreState : uint8_t {
	Closed,     // l'API ne le porte pas : ferme comme avant le 11/12
	Open,       // porte par l'API, stash.in lu (ou absent : coffre vide)
	Unreadable, // stash.in illisible : ferme pour la seance, JAMAIS exporte
};

constexpr size_t StashLimit = 4 * 1024 * 1024; // plafond du site pour une archive de heros

CoffreState State = CoffreState::Closed;
std::filesystem::path Root; // haven/

void Fnv(uint64_t &hash, uint32_t value)
{
	for (int i = 0; i < 4; ++i) {
		hash ^= (value >> (8 * i)) & 0xFF;
		hash *= 1099511628211ULL;
	}
}

uint32_t PagesWithItems()
{
	uint32_t pages = 0;
	for (const auto &[page, grid] : Stash.stashGrids) {
		bool any = false;
		for (const auto &row : grid)
			for (const StashStruct::StashCell cell : row)
				any = any || cell > 0;
		if (any) ++pages;
	}
	return pages;
}

} // namespace

void RetroCoffreInstall(const std::filesystem::path &havenRoot, bool carried)
{
	Root = havenRoot;
	State = CoffreState::Closed;
	std::error_code error;
	// Jamais le coffre d'un autre heros : la forme solo de la seance precedente et un stash.out reste sont effaces.
	std::filesystem::remove(std::filesystem::u8path(pfile_libretro_stash_path()), error);
	std::filesystem::remove(Root / "stash.out", error);
	if (!carried) {
		RetroCoreLogInfo("Haven: stash closed (not carried by the launcher).");
		return;
	}
	const auto stashIn = Root / "stash.in";
	if (!std::filesystem::is_regular_file(stashIn, error)) {
		State = CoffreState::Open;
		RetroCoreLogInfo("Haven: stash open, empty (no stash.in).");
		return;
	}
	const auto size = std::filesystem::file_size(stashIn, error);
	std::string message;
	if (error || size == 0 || size > StashLimit) {
		message = "stash.in has an invalid size";
	} else if (pfile_libretro_convert_stash(stashIn.string(), true, pfile_libretro_stash_path(), false, message)) {
		State = CoffreState::Open;
		RetroCoreLogInfo("Haven: stash.in installed (" + std::to_string(size) + " bytes).");
		return;
	}
	std::filesystem::remove(std::filesystem::u8path(pfile_libretro_stash_path()), error);
	State = CoffreState::Unreadable;
	RetroCoreLogInfo("Haven: stash.in refused, the stash stays closed: " + message);
}

void RetroCoffreResume()
{
	if (State != CoffreState::Open) {
		RetroCoreLogInfo("Haven: back from the group, the stash stays closed.");
		return;
	}
	std::error_code error;
	if (!std::filesystem::is_regular_file(std::filesystem::u8path(pfile_libretro_stash_path()), error)) {
		// Rien d'ecrit au depart (coffre vide jamais touche) : on repart du dernier stash.out, sinon de stash.in, sinon vide.
		const auto from = std::filesystem::is_regular_file(Root / "stash.out", error) ? Root / "stash.out" : Root / "stash.in";
		std::string message;
		if (std::filesystem::is_regular_file(from, error)
		    && !pfile_libretro_convert_stash(from.string(), true, pfile_libretro_stash_path(), false, message)) {
			State = CoffreState::Unreadable;
			RetroCoreLogInfo("Haven: back from the group, stash refused, closed: " + message);
			return;
		}
	}
	RetroCoreLogInfo("Haven: back from the group, the stash of the session is kept.");
}

bool RetroCoffreOpen() { return State == CoffreState::Open; }

uint64_t RetroCoffrePrint()
{
	if (State != CoffreState::Open) return 0;
	uint64_t hash = 1469598103934665603ULL;
	Fnv(hash, static_cast<uint32_t>(Stash.gold));
	Fnv(hash, static_cast<uint32_t>(Stash.stashList.size()));
	for (const Item &item : Stash.stashList) {
		for (uint32_t value : { item._iSeed, uint32_t(item._iCreateInfo), uint32_t(item.IDidx), uint32_t(item._itype),
		         uint32_t(item._iCharges), uint32_t(item._iMaxCharges), uint32_t(item._iDurability), uint32_t(item._iMaxDur),
		         uint32_t(item._ivalue), uint32_t(item._iIdentified), uint32_t(item._iMagical) })
			Fnv(hash, value);
	}
	for (const auto &[page, grid] : Stash.stashGrids) {
		Fnv(hash, page);
		for (const auto &row : grid)
			for (const StashStruct::StashCell cell : row)
				Fnv(hash, cell);
	}
	return hash;
}

std::string RetroCoffreExport()
{
	if (State != CoffreState::Open) return {};
	// 1. La forme solo de la seance (haven/native/stash.sv) : un rechargement de la partie dans le meme processus la relit.
	const std::string native = pfile_libretro_stash_path();
	std::error_code error;
	std::filesystem::remove(std::filesystem::u8path(native), error);
	pfile_libretro_write_local_stash(native);
	Stash.dirty = false;
	// 2. La forme qui voyage (multijoueur), relue et controlee par la conversion.
	const auto staging = std::filesystem::u8path(native).parent_path() / "stash.export";
	std::string message;
	if (!pfile_libretro_convert_stash(native, false, staging.string(), true, message))
		throw std::runtime_error("stash export: " + message);
	const checkpoint::Bytes bytes = checkpoint::ReadFile(staging, StashLimit);
	std::filesystem::remove(staging, error);
	checkpoint::AtomicWrite(Root / "stash.out", bytes);
	return ",\"stash\":{\"sha256\":\"" + party::HexDigest(checkpoint::Hash(bytes)) + "\",\"size\":" + std::to_string(bytes.size())
	    + ",\"gold\":" + std::to_string(Stash.gold) + ",\"items\":" + std::to_string(Stash.stashList.size())
	    + ",\"pages\":" + std::to_string(PagesWithItems()) + "}";
}

void RetroCoffreLevelLoaded()
{
	if (State == CoffreState::Open) InitStash();
}

void RetroCoffreOpenPanel()
{
	if (State != CoffreState::Open) {
		InitDiabloMsg(_("The stash is closed in the haven."));
		return;
	}
	// Les images du panneau ne se chargent qu'au chargement de la ville (diablo.cpp, InitStash) et FreeGameMem les rend a chaque
	// niveau : dans un interieur (etage de la taverne, maison de Gillian) elles manquent et le dessin du panneau plantait (banc du
	// 11/12). Rechargees ici a chaque ouverture (deux petits CLX).
	InitStash();
	// Comme Gillian dans le jeu (stores.cpp, BarmaidEnter) : cachette et sac ouverts, la manette sur le sac.
	IsStashOpen = true;
	Stash.RefreshItemStatFlags();
	invflag = true;
	if (ControlMode != ControlTypes::KeyboardAndMouse) {
		if (pcurs == CURSOR_DISARM)
			NewCursor(CURSOR_HAND);
		FocusOnInventory();
	}
}

bool RetroCoffrePlaceHeld(Player &player)
{
	return State == CoffreState::Open && !player.HoldItem.isEmpty() && AutoPlaceItemInStash(player, player.HoldItem, true);
}

} // namespace devilution
