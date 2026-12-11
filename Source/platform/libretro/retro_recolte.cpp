// NelfePlay (11/12) : quetes du havre, lot L2, brique B4 (recolte et points a examiner, pour CE heros seulement).
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md. Contrat : retro_recolte.h.
#include "platform/libretro/retro_recolte.h"

#include <algorithm>
#include <map>
#include <optional>

#include <SDL.h>
#include <fmt/format.h>

#include "effects.h"
#include "engine.h"
#include "engine/assets.hpp"
#include "engine/load_cel.hpp"
#include "engine/path.h"
#include "engine/render/clx_render.hpp"
#include "inv.h"
#include "levels/gendung.h"
#include "msg.h"
#include "player.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_village.h"
#include "stores.h"
#include "minitext.h"

namespace devilution {
namespace {

struct Cible {
	std::string champ;
	int index = -1;
	Point tile { -1, -1 };
};

struct Etat {
	std::function<std::vector<RecolteChamp>()> fournir;
	std::function<void(const std::string &, int)> pris;
	std::vector<RecolteChamp> champs; // ceux du lieu du heros
	std::string place;
	uint32_t luA = 0;
	bool invalide = true;
	Cible survol;                      // sous le curseur ou cible de la manette
	Cible marche;                      // le heros y va
	uint32_t marcheA = 0;
	Cible geste;                       // le heros le prend
	uint32_t gesteA = 0;
	Point gesteDepuis { -1, -1 };
	std::map<std::string, std::optional<OwnedClxSpriteList>> sprites;
} R;

std::string PlaceIci()
{
	const std::string place = RetroHavenPlaceId();
	if (!place.empty()) return place;
	if (RetroHavenActive() && !setlevel && leveltype != DTYPE_TOWN) return "donjon" + std::to_string(currlevel);
	return {};
}

const OwnedClxSpriteList *Sprite(const std::string &path, uint16_t largeur)
{
	if (path.empty()) return nullptr;
	auto it = R.sprites.find(path);
	if (it == R.sprites.end()) {
		std::optional<OwnedClxSpriteList> list;
		if (FindAsset(path + ".cel").ok()) list.emplace(LoadCel(path.c_str(), largeur));
		else RetroCoreLogInfo("Harvest: sprite missing: " + path + ".cel");
		it = R.sprites.emplace(path, std::move(list)).first;
	}
	return it->second ? &*it->second : nullptr;
}

const RecolteChamp *Champ(const std::string &id)
{
	for (const RecolteChamp &c : R.champs)
		if (c.id == id) return &c;
	return nullptr;
}

const RecolteObjet *Objet(const Cible &cible)
{
	const RecolteChamp *c = Champ(cible.champ);
	if (c == nullptr) return nullptr;
	for (const RecolteObjet &o : c->objets)
		if (o.index == cible.index) return &o;
	return nullptr;
}

// Le point est prenable : son champ est actif, il n'est pas fait.
bool Prenable(const Cible &cible)
{
	const RecolteChamp *c = Champ(cible.champ);
	const RecolteObjet *o = Objet(cible);
	return c != nullptr && o != nullptr && c->actif && !o->fait;
}

void Relire()
{
	R.place = PlaceIci();
	R.champs.clear();
	if (R.fournir && !R.place.empty()) {
		for (RecolteChamp &c : R.fournir())
			if (c.place == R.place) R.champs.push_back(std::move(c));
	}
	R.luA = SDL_GetTicks();
	R.invalide = false;
	if (R.survol.index >= 0 && !Prenable(R.survol)) R.survol = {};
}

// Le heros peut prendre ce point depuis sa case (a cote d'une tombe, sur ou a cote d'une herbe).
bool APortee(const RecolteChamp &c, Point hero, Point tile)
{
	const int d = std::max(std::abs(hero.x - tile.x), std::abs(hero.y - tile.y));
	return d <= 1 && !(c.surPierre && d == 0);
}

void Commencer(const Cible cible) // par valeur : appele avec R.marche, remis a zero plus bas
{
	Player &player = *MyPlayer;
	const RecolteChamp *c = Champ(cible.champ);
	R.geste = cible;
	R.gesteA = SDL_GetTicks();
	R.gesteDepuis = player.position.tile;
	R.marche = {};
	if (player.position.tile != cible.tile) StartStand(player, GetDirection(player.position.tile, cible.tile));
	PlaySFX(SfxID::GrabItem);
	RetroCoreLogInfo(fmt::format("Harvest: gesture on {} #{} at {},{} ({} ms).", cible.champ, cible.index, cible.tile.x, cible.tile.y, c != nullptr ? c->gesteMs : 0));
}

void Finir()
{
	const Cible cible = R.geste;
	R.geste = {};
	if (!Prenable(cible)) return;
	PlaySFX(SfxID::ItemPotion);
	RetroCoreLogInfo(fmt::format("Harvest: {} #{} taken at {},{}.", cible.champ, cible.index, cible.tile.x, cible.tile.y));
	if (R.pris) R.pris(cible.champ, cible.index);
	R.invalide = true;
	Relire();
}

// La case d'ou le heros prendra le point : la plus proche qu'il peut atteindre.
bool AllerVers(const Cible &cible)
{
	const RecolteChamp *c = Champ(cible.champ);
	if (c == nullptr || MyPlayer == nullptr) return false;
	const Point hero = MyPlayer->position.tile;
	Point best { -1, -1 };
	int bestDistance = 1 << 30;
	for (int dx = -1; dx <= 1; dx++) {
		for (int dy = -1; dy <= 1; dy++) {
			const Point at = cible.tile + Displacement { dx, dy };
			if (!InDungeonBounds(at) || !APortee(*c, at, cible.tile) || !IsTileWalkable(at)) continue;
			int8_t path[MaxPathLength];
			if (at != hero && FindPath([](Point p) { return PosOkPlayer(*MyPlayer, p); }, hero, at, path) <= 0) continue;
			const int distance = std::max(std::abs(hero.x - at.x), std::abs(hero.y - at.y)) * 100 + std::abs(dx) + std::abs(dy);
			if (distance < bestDistance) {
				bestDistance = distance;
				best = at;
			}
		}
	}
	if (best.x < 0) {
		RetroCoreLogInfo(fmt::format("Harvest: {} #{} out of reach.", cible.champ, cible.index));
		return false;
	}
	R.marche = cible;
	R.marcheA = SDL_GetTicks();
	if (best != hero) NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, best);
	return true;
}

void Survoler(const Cible &cible)
{
	R.survol = cible;
}

} // namespace

void RetroRecolteBrancher(std::function<std::vector<RecolteChamp>()> fournir, std::function<void(const std::string &, int)> pris)
{
	R.fournir = std::move(fournir);
	R.pris = std::move(pris);
	R.invalide = true;
}

void RetroRecolteInvalider()
{
	R.invalide = true;
}

void RetroRecolteUpdate()
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	const uint32_t now = SDL_GetTicks();
	if (R.invalide || now - R.luA > 250 || PlaceIci() != R.place) Relire();
	Player &player = *MyPlayer;
	// Un menu, un texte de quete ou la mort interrompent tout.
	if (stextflag != TalkID::None || qtextflag || player._pHitPoints <= 0) {
		R.marche = {};
		R.geste = {};
		return;
	}
	if (R.geste.index >= 0) {
		const RecolteChamp *c = Champ(R.geste.champ);
		if (c == nullptr || !Prenable(R.geste) || player.position.tile != R.gesteDepuis || player._pmode != PM_STAND || player.walkpath[0] != WALK_NONE) {
			RetroCoreLogInfo("Harvest: gesture interrupted.");
			R.geste = {};
		} else if (now - R.gesteA >= static_cast<uint32_t>(c->gesteMs)) {
			Finir();
		}
		return;
	}
	if (R.marche.index >= 0) {
		const RecolteChamp *c = Champ(R.marche.champ);
		if (c == nullptr || !Prenable(R.marche)) {
			R.marche = {};
			return;
		}
		if (player._pmode == PM_STAND && player.walkpath[0] == WALK_NONE) {
			if (APortee(*c, player.position.tile, R.marche.tile)) Commencer(R.marche);
			else if (now - R.marcheA > 600) {
				RetroCoreLogInfo(fmt::format("Harvest: could not reach {} #{} (hero at {},{}).", R.marche.champ, R.marche.index, player.position.tile.x, player.position.tile.y));
				R.marche = {};
			}
		}
	}
}

void RetroRecolteDraw(const Surface &out, Point tilePosition, Point targetBufferPosition)
{
	// (integration 1249d) hors du havre (partie de groupe a chaud), aucun point de recolte : ils sont ceux de la partie du havre.
	if (R.champs.empty() || !RetroHavenActive()) return;
	for (const RecolteChamp &c : R.champs) {
		for (const RecolteObjet &o : c.objets) {
			if (o.tile != tilePosition) continue;
			std::string path;
			uint16_t largeur = c.largeur;
			if (o.fait) {
				path = c.spriteFait;
				largeur = c.largeurFait;
			} else if (c.actif && !c.sprites.empty()) {
				path = c.sprites[static_cast<size_t>(o.index) % c.sprites.size()];
			}
			const OwnedClxSpriteList *list = Sprite(path, largeur);
			if (list == nullptr) continue;
			const ClxSpriteList vue { *list };
			const uint32_t frames = vue.numSprites();
			if (frames == 0) continue;
			const uint32_t frame = (SDL_GetTicks() / static_cast<uint32_t>(std::max(1, c.imageMs)) + static_cast<uint32_t>(o.index) * 3U) % frames;
			const ClxSprite sprite = vue[frame];
			const Point position = targetBufferPosition + Displacement { -CalculateWidth2(sprite.width()), 0 };
			const bool survole = !o.fait && R.survol.champ == c.id && R.survol.index == o.index;
			if (survole) ClxDrawOutlineSkipColorZero(out, ICOL_YELLOW, position, sprite); // contour dore (regle du user)
			if (const uint8_t *dayTrn = VillageDayTrn(); dayTrn != nullptr) {
				ClxDrawTRN(out, position, sprite, dayTrn);
			} else {
				ClxDrawLight(out, position, sprite);
			}
		}
	}
}

void RetroRecolteClearHover()
{
	R.survol = {};
}

bool RetroRecolteHoverAt(Point cursorTile)
{
	R.survol = {};
	if (R.champs.empty() || !RetroHavenActive()) return false;
	for (const Displacement d : { Displacement { 0, 0 }, Displacement { 1, 1 }, Displacement { 1, 0 }, Displacement { 0, 1 } }) {
		for (const RecolteChamp &c : R.champs) {
			if (!c.actif) continue;
			for (const RecolteObjet &o : c.objets) {
				if (o.fait || o.tile != cursorTile + d) continue;
				Survoler({ c.id, o.index, o.tile });
				return true;
			}
		}
	}
	return false;
}

bool RetroRecolteHoverGamepad(int portee)
{
	R.survol = {};
	if (R.champs.empty() || MyPlayer == nullptr || !RetroHavenActive()) return false;
	const Point hero = MyPlayer->position.tile;
	int bestWeight = 1 << 30;
	for (const RecolteChamp &c : R.champs) {
		if (!c.actif) continue;
		for (const RecolteObjet &o : c.objets) {
			if (o.fait) continue;
			const int distance = std::max(std::abs(hero.x - o.tile.x), std::abs(hero.y - o.tile.y));
			if (distance > portee) continue;
			const int weight = distance * 100 + (o.tile.x - hero.x) * (o.tile.x - hero.x) + (o.tile.y - hero.y) * (o.tile.y - hero.y);
			if (weight >= bestWeight) continue;
			bestWeight = weight;
			Survoler({ c.id, o.index, o.tile });
		}
	}
	return R.survol.index >= 0;
}

bool RetroRecolteHovered()
{
	return R.survol.index >= 0;
}

std::string RetroRecolteHoverName()
{
	if (R.survol.index < 0) return {};
	const RecolteChamp *c = Champ(R.survol.champ);
	return c != nullptr ? c->nom : std::string();
}

std::string RetroRecolteHoverHint()
{
	if (R.survol.index < 0) return {};
	const RecolteChamp *c = Champ(R.survol.champ);
	return c != nullptr ? c->aide : std::string();
}

bool RetroRecolteClick()
{
	if (R.survol.index < 0 || MyPlayer == nullptr || !Prenable(R.survol)) return false;
	const RecolteChamp *c = Champ(R.survol.champ);
	const Cible cible = R.survol;
	if (MyPlayer->_pmode == PM_STAND && APortee(*c, MyPlayer->position.tile, cible.tile)) {
		Commencer(cible);
		return true;
	}
	AllerVers(cible);
	return true;
}

bool RetroRecolteBusy()
{
	return R.marche.index >= 0 || R.geste.index >= 0;
}

std::vector<Point> RetroRecoltePointsIci()
{
	std::vector<Point> out;
	for (const RecolteChamp &c : R.champs)
		if (c.actif)
			for (const RecolteObjet &o : c.objets)
				if (!o.fait) out.push_back(o.tile);
	return out;
}

} // namespace devilution
