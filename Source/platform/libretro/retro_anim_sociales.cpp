// NelfePlay : animations sociales du havre (11/12, dev-natif). Voir retro_anim_sociales.h et docs/NELFEPLAY.md.
// Rien ici ne touche l'etat du jeu : le heros reste en PM_STAND (aucune commande reseau, aucune sauvegarde), seule
// l'image dessinee change. Horloge : SDL_GetTicks, comme les fantomes et le village vivant. Hasard : le notre (jamais
// celui du jeu, qui doit rester le meme sur toutes les bornes).
#include "platform/libretro/retro_anim_sociales.h"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <vector>

#include "diablo.h"
#include "engine.h"
#include "engine/load_clx.hpp"
#include "engine/render/clx_render.hpp"
#include "levels/dun_tile.hpp"
#include "levels/gendung.h"
#include "multi.h"
#include "lighting.h"
#include "player.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_json.hpp"

namespace devilution {


namespace {

using haven_json::JsonReader;
using haven_json::JsonValue;
using haven_json::NumberOr;
using haven_json::TextOr;

// ---------------------------------------------------------------- feuilles
struct Feuille {
	std::unique_ptr<OwnedClxSpriteListOrSheet> data;
	uint16_t listes = 0; // 0 = une seule direction (liste), sinon nombre de directions
	uint32_t images = 0;
};

std::map<std::string, Feuille> Cache; // chemin -> feuille (data nul = absente, jamais recherchee deux fois)
size_t CacheOctets = 0;

const Feuille *Charger(const std::string &chemin)
{
	if (HeadlessMode) return nullptr;
	auto it = Cache.find(chemin);
	if (it == Cache.end()) {
		Feuille f;
		try {
			OptionalOwnedClxSpriteListOrSheet lu = LoadOptionalClxListOrSheet(chemin.c_str());
			if (lu) {
				f.data = std::make_unique<OwnedClxSpriteListOrSheet>(std::move(*lu));
				f.listes = f.data->isSheet() ? static_cast<uint16_t>(f.data->sheet().numLists()) : 0;
				f.images = f.listes != 0 ? f.data->sheet()[0].numSprites() : f.data->list().numSprites();
				if (f.images == 0) f.data.reset();
			}
		} catch (const std::exception &e) {
			RetroCoreLogInfo("Social: " + chemin + " illisible : " + e.what());
			f.data.reset();
		}
		if (f.data) RetroCoreLogInfo("Social: " + chemin + " (" + std::to_string(f.images) + " images, " + std::to_string(std::max<int>(1, f.listes)) + " directions).");
		it = Cache.emplace(chemin, std::move(f)).first;
	}
	return it->second.data ? &it->second : nullptr;
}

// Ordre des directions du manifeste du user : 8 = S, SO, O, NO, N, NE, E, SE (enumeration Direction) ; 4 = SO, NO, NE, SE ;
// 2 = SO, O ; 1 (liste) = une seule.
ClxSpriteList ListePour(const Feuille &f, int dir)
{
	if (f.listes == 0) return f.data->list();
	dir &= 7;
	size_t i = 0;
	switch (f.listes) {
	case 8: i = static_cast<size_t>(dir); break;
	case 4: {
		static constexpr std::array<uint8_t, 8> Quatre { 0, 0, 1, 1, 2, 2, 3, 3 }; // S->SO, O->NO, N->NE, E->SE
		i = Quatre[static_cast<size_t>(dir)];
		break;
	}
	case 2: i = (dir == 2 || dir == 3 || dir == 4 || dir == 5) ? 1 : 0; break; // vers l'ouest et le nord : O, sinon SO
	default: i = std::min<size_t>(static_cast<size_t>(dir), f.listes - 1U); break;
	}
	return f.data->sheet()[i];
}

ClxSprite Image(const Feuille &f, int dir, uint32_t index)
{
	const ClxSpriteList liste = ListePour(f, dir);
	const uint32_t n = std::max<uint32_t>(1, liste.numSprites());
	return liste[std::min(index, n - 1)];
}

const char *NomClasse(HeroClass cls)
{
	switch (cls) {
	case HeroClass::Warrior: return "guerrier";
	case HeroClass::Rogue: return "voleur";
	case HeroClass::Sorcerer: return "sorcier";
	case HeroClass::Monk: return "moine";
	default: return nullptr;
	}
}

HeroClass ClasseDesFeuilles(HeroClass cls)
{
	// Meme regle que GetPlayerSpriteClass de player.cpp (espace anonyme, non appelable d'ici), sans condition sur gbBard et
	// gbBarbarian : nos feuilles n'existent que pour les quatre jeux de base (brief des heros, §3), Barde = Voleur, Barbare = Guerrier.
	HeroClass sprite = cls;
	if (sprite == HeroClass::Bard) sprite = HeroClass::Rogue;
	if (sprite == HeroClass::Barbarian) sprite = HeroClass::Warrior;
	return sprite;
}

constexpr std::array<const char *, 3> NomsArmure { "legere", "moyenne", "lourde" };

// lute_play : Voleur et Barde ; hammer_anvil : Guerrier et Barbare (par _pClass, brief §5).
bool ReserveeA(std::string_view nom, HeroClass cls)
{
	if (nom == "lute_play") return cls == HeroClass::Rogue || cls == HeroClass::Bard;
	if (nom == "hammer_anvil") return cls == HeroClass::Warrior || cls == HeroClass::Barbarian;
	return true;
}

bool NomSur(std::string_view nom)
{
	if (nom.empty() || nom.size() > 40) return false;
	for (const char c : nom)
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
	return true;
}

const Feuille *FeuilleHeros(HeroClass cls, int gfx, std::string_view nom)
{
	if (!NomSur(nom) || !ReserveeA(nom, cls)) return nullptr;
	const char *classe = NomClasse(ClasseDesFeuilles(cls));
	const int armure = (gfx >> 4) & 0xF;
	if (classe == nullptr || armure < 0 || armure > 2) return nullptr;
	return Charger(std::string("nelfeplay\\social\\heros\\") + classe + "_" + NomsArmure[static_cast<size_t>(armure)] + "_" + std::string(nom) + ".clx");
}

const Feuille *FeuilleHabitant(std::string_view habitant, std::string_view nom)
{
	if (!NomSur(habitant) || !NomSur(nom)) return nullptr;
	return Charger("nelfeplay\\social\\habitants\\" + std::string(habitant) + "_" + std::string(nom) + ".clx");
}

// Tenue d'un habitant : marche et attente propres, nommees <id>_walk_<t> / <id>_idle_<t> (gillian_walk_tray) ou
// <id>_<t>_walk / <id>_<t>_idle (gillian_bucket_walk, cain_torch_idle) selon les planches du user.
const Feuille *TenueMarche(std::string_view habitant, const std::string &tenue)
{
	if (const Feuille *f = FeuilleHabitant(habitant, "walk_" + tenue); f != nullptr) return f;
	return FeuilleHabitant(habitant, tenue + "_walk");
}

const Feuille *TenueAttente(std::string_view habitant, const std::string &tenue)
{
	if (const Feuille *f = FeuilleHabitant(habitant, "idle_" + tenue); f != nullptr) return f;
	return FeuilleHabitant(habitant, tenue + "_idle");
}

// Attente qui lache l'objet porte (13/12, retour du user, capture 226 : « quand la serveuse attend avec son plateau, elle se met
// en mode attente et lache son plateau qui vole en l'air ») : dans gillian_idle_tray (20 images, une seule direction) elle
// met les mains sur les hanches et le plateau reste dessine a hauteur de taille, detache d'elle. A l'arret, elle garde donc
// une image de SA MARCHE au plateau (plateau tenu des deux mains, 8 directions : elle reste tournee vers qui elle attend),
// l'image ou ses pieds sont les plus serres dans chaque direction (mesure sur la feuille : etalement des pieds 6 a 15 px).
struct ArretTenu {
	const char *habitant, *tenue;
	std::array<uint8_t, 8> image; // par direction S, SO, O, NO, N, NE, E, SE
};
constexpr std::array<ArretTenu, 1> ArretsTenus { { { "gillian", "tray", { 0, 0, 3, 3, 0, 2, 2, 4 } } } };

std::optional<ClxSprite> ArretPorte(std::string_view habitant, const std::string &tenue, int dir)
{
	for (const ArretTenu &a : ArretsTenus) {
		if (habitant != a.habitant || tenue != a.tenue) continue;
		const Feuille *f = TenueMarche(habitant, tenue);
		if (f == nullptr) return std::nullopt;
		const int d = dir < 0 ? 0 : (dir & 7);
		return Image(*f, d, a.image[static_cast<size_t>(d)]);
	}
	return std::nullopt;
}

// Cadence du brief : attentes et boucles 4 ticks (200 ms), gestes et transitions 2 ticks (100 ms).
bool FeuilleDeBoucle(std::string_view nom)
{
	if (nom.size() >= 5 && nom.substr(nom.size() - 5) == "_idle") return true;
	// Livraison du 11/12 (boucle = true dans son manifeste, 4 ticks) : dance_c, sit_clap, sit_barstool_clap, applaudir, battre_mesure,
	// balancer, serve_walk, mug_walk, dance_table, idle_dir, idle_chest_dir, flee_run.
	for (const char *b : { "dance_a", "dance_b", "dance_c", "sleep_table", "warm_hands", "read", "dig", "listen", "crouch_search", "pray_stand",
	         "hammer_anvil", "lute_play", "revive_ally", "lie_wait", "lie_dead", "sit_clap", "sit_barstool_clap", "applaudir", "battre_mesure",
	         "balancer", "dance_table", "idle_dir", "idle_chest_dir", "flee_run", "clap" })
		if (nom == b) return true;
	return false;
}

uint32_t Hasard()
{
	static uint32_t etat = 0;
	if (etat == 0) etat = SDL_GetTicks() * 2654435761U + 1U;
	etat ^= etat << 13;
	etat ^= etat >> 17;
	etat ^= etat << 5;
	return etat;
}

// ---------------------------------------------------------------- poses
// Une pose : une base (une feuille en boucle, ou un trio entree / attente / sortie) et un geste ponctuel par-dessus.
struct Pose {
	std::string nom;          // nom demande de la base (« sit_chair », « dance_a »), vide = pas de base
	const Feuille *entree = nullptr, *attente = nullptr, *sortie = nullptr;
	int phase = 0;            // 0 entree, 1 attente, 2 sortie
	uint32_t t0 = 0;          // debut de la phase
	int msBase = 0;
	std::string geste;        // geste ponctuel en cours (par-dessus la base, ou seul)
	const Feuille *gesteF = nullptr;
	bool gesteBoucle = false;
	uint32_t tGeste = 0;
	int msGeste = 0;
	uint32_t prochainAuto = 0;
	bool Active() const { return attente != nullptr || gesteF != nullptr; }
	void Vider() { *this = Pose {}; }
};

int MsTransition(int ms) { return ms > 0 ? ms : 100; }
int MsAttente(int ms) { return ms > 0 ? ms : 200; }

uint32_t Duree(const Feuille *f, int ms) { return f == nullptr ? 0 : f->images * static_cast<uint32_t>(ms); }
// Temps ecoule depuis t, jamais negatif (12/12) : une pose lancee pendant RetroAnimSocialesUpdate prend SDL_GetTicks() APRES
// le chargement de sa feuille, plus tard que le `now` de la boucle qui la fait avancer ; `now - t` en non signe debordait et
// le geste finissait aussitot (geste d'une feuille chargee pour la premiere fois jamais vu, entree d'un trio sautee).
uint32_t Depuis(uint32_t now, uint32_t t) { return static_cast<int32_t>(now - t) < 0 ? 0U : now - t; }

// Fait avancer une pose ; faux quand elle est finie (plus rien a dessiner).
bool Avancer(Pose &p, uint32_t now)
{
	if (p.gesteF != nullptr && !p.gesteBoucle && Depuis(now, p.tGeste) >= Duree(p.gesteF, p.msGeste)) {
		p.gesteF = nullptr;
		p.geste.clear();
	}
	if (p.attente != nullptr) {
		if (p.phase == 0 && (p.entree == nullptr || Depuis(now, p.t0) >= Duree(p.entree, MsTransition(p.msBase)))) {
			p.phase = 1;
			p.t0 = now;
		} else if (p.phase == 2 && (p.sortie == nullptr || Depuis(now, p.t0) >= Duree(p.sortie, MsTransition(p.msBase)))) {
			p.attente = p.entree = p.sortie = nullptr;
			p.nom.clear();
		}
	}
	return p.Active();
}

std::optional<ClxSprite> ImagePose(const Pose &p, int dir, uint32_t now)
{
	if (p.gesteF != nullptr) {
		const uint32_t i = (Depuis(now, p.tGeste)) / static_cast<uint32_t>(p.msGeste);
		return Image(*p.gesteF, dir, p.gesteBoucle ? i % p.gesteF->images : i);
	}
	if (p.attente == nullptr) return std::nullopt;
	if (p.phase == 0 && p.entree != nullptr) return Image(*p.entree, dir, (Depuis(now, p.t0)) / static_cast<uint32_t>(MsTransition(p.msBase)));
	if (p.phase == 2 && p.sortie != nullptr) return Image(*p.sortie, dir, (Depuis(now, p.t0)) / static_cast<uint32_t>(MsTransition(p.msBase)));
	const uint32_t i = (Depuis(now, p.t0)) / static_cast<uint32_t>(MsAttente(p.msBase));
	return Image(*p.attente, dir, i % p.attente->images);
}

// Gestes permis par-dessus une pose assise (feuilles dessinees assises) : chaise (sit_chair) et tabouret haut du bar (sit_barstool,
// livraison du 11/12, une seule direction NO, face au comptoir).
bool GesteAssis(std::string_view nom)
{
	return nom == "sit_drink" || nom == "sleep_table" || nom == "sit_clap" || nom == "sit_barstool_drink" || nom == "sit_barstool_clap";
}

// Un geste demande par son nom general prend la feuille de l'assise en cours : boire et applaudir au bar ou a table.
std::string GestePourAssise(const std::string &base, const std::string &n)
{
	if (base == "sit_barstool") {
		if (n == "sit_drink" || n == "drink_stand" || n == "toast") return "sit_barstool_drink";
		if (n == "sit_clap" || n == "clap") return "sit_barstool_clap";
	} else if (base.rfind("sit_", 0) == 0) {
		if (n == "drink_stand" || n == "toast") return "sit_drink";
		if (n == "clap") return "sit_clap";
	}
	return n;
}

// Demarre `nom` sur une pose, les feuilles venant de `feuille` (heros d'une classe et d'une armure, ou habitant).
template <typename F>
bool Demarrer(Pose &p, std::string_view nom, bool boucle, int ms, F feuille, uint32_t now)
{
	if (!NomSur(nom)) return false;
	const bool dejaAssis = p.attente != nullptr && p.nom.rfind("sit_", 0) == 0;
	const std::string n = dejaAssis ? GestePourAssise(p.nom, std::string(nom)) : std::string(nom);
	const Feuille *seule = feuille(n);
	if (seule == nullptr) {
		const Feuille *down = feuille(n + "_down");
		const Feuille *idle = feuille(n + "_idle");
		const Feuille *up = feuille(n + "_up");
		if (idle == nullptr || down == nullptr || up == nullptr) return false; // un trio incomplet ne se joue pas
		if (p.nom == n && p.phase <= 1) return true;                         // deja dans cette pose
		p.Vider();
		p.nom = n;
		p.entree = down;
		p.attente = idle;
		p.sortie = up;
		p.phase = 0;
		p.t0 = now;
		p.msBase = ms;
		p.prochainAuto = now + 15000U + Hasard() % 15000U;
		return true;
	}
	const bool assis = p.attente != nullptr && p.nom.rfind("sit_", 0) == 0;
	if (boucle && !assis) {
		if (p.nom == n && p.attente == seule) return true;
		p.Vider();
		p.nom = n;
		p.attente = seule;
		p.phase = 1;
		p.t0 = now;
		p.msBase = ms > 0 ? ms : (FeuilleDeBoucle(n) ? 200 : 100);
		return true;
	}
	if (assis && !GesteAssis(n)) return false; // un geste debout ne se joue pas assis
	if (!assis && GesteAssis(n)) return false; // ni un geste assis debout
	if (p.attente != nullptr && !assis) p.Vider(); // un geste debout remplace une boucle debout (une danse)
	p.geste = n;
	p.gesteF = seule;
	p.gesteBoucle = boucle;
	p.tGeste = now;
	p.msGeste = ms > 0 ? ms : (FeuilleDeBoucle(n) ? 200 : 100);
	return true;
}

void Terminer(Pose &p, bool transition, uint32_t now)
{
	if (p.gesteF != nullptr) {
		p.gesteF = nullptr;
		p.geste.clear();
		if (p.attente == nullptr) return;
	}
	if (p.attente == nullptr) return;
	if (transition && p.sortie != nullptr && p.phase <= 1) {
		p.phase = 2;
		p.t0 = now;
	} else {
		p.Vider();
	}
}

// ---------------------------------------------------------------- etats
struct Heros {
	Pose pose;
	int gfx = -1;
	HeroClass cls = HeroClass::Warrior;
	int niveau = -1;
	bool setlevel = false;
};
std::array<Heros, MAX_PLRS> HerosEtat;
bool GestesAuto = true;

struct Fantome {
	Pose pose;
	bool assis = false;
	std::string anim;
	int cls = -1, gfx = -1;
	uint32_t vu = 0;
};
std::map<std::string, Fantome> Fantomes;

struct Habitant {
	std::string tenue;   // « tray » : marche <id>_walk_tray, attente <id>_idle_tray
	Pose pose;           // geste a l'arret
};
std::map<std::string, Habitant> Habitants;

struct Figurant {
	std::string id, feuille, lieu;
	Point de, a;
	int msParCase = 600;
	int dir = 0;
	uint32_t t0 = 0;
};
std::vector<Figurant> Figurants;

// Commandes du banc (variable NELFEPLAY_ANIM_BANC, jamais en production) : haven\anim_banc.json
// {"seq":n,"cmds":[{"hero":"dance_a","loop":true},{"hero_end":true},{"gfx":34},{"folk":"gillian","anim":"tray"},
//  {"folk_end":"gillian"},{"figurant":"celia","feuille":"celia_walk","lieu":"town","de":[x,y],"a":[x,y],"ms":600,"dir":0},
//  {"figurant_retire":"celia"},{"auto":false}]}
int BancSeq = -1;
uint32_t BancLu = 0;

void Banc(uint32_t now)
{
	static const bool actif = [] { const char *v = std::getenv("NELFEPLAY_ANIM_BANC"); return v != nullptr && *v != '\0' && *v != '0'; }();
	if (!actif || MyPlayer == nullptr || now - BancLu < 250) return;
	BancLu = now;
	const std::filesystem::path chemin = std::filesystem::u8path(RetroHavenNativePath()).parent_path() / "anim_banc.json";
	std::ifstream in(chemin, std::ios::binary);
	if (!in) return;
	std::stringstream ss;
	ss << in.rdbuf();
	JsonValue racine;
	if (!JsonReader(ss.str()).Parse(racine) || racine.kind != JsonValue::Object) return;
	const int seq = NumberOr(racine, "seq", -1);
	if (seq == BancSeq) return;
	BancSeq = seq;
	const JsonValue *cmds = racine.Get("cmds");
	if (cmds == nullptr || cmds->kind != JsonValue::Array) return;
	for (const JsonValue &c : cmds->items) {
		if (c.kind != JsonValue::Object) continue;
		const JsonValue *boucle = c.Get("loop");
		const bool loop = boucle != nullptr && boucle->kind == JsonValue::Bool && boucle->boolean;
		if (const std::string h = TextOr(c, "hero"); !h.empty())
			RetroCoreLogInfo("Social: banc hero " + h + (RetroAnimSociale(*MyPlayer, h, loop, NumberOr(c, "ms", 0)) ? " joue." : " refuse."));
		if (c.Get("hero_end") != nullptr) {
			const JsonValue *t = c.Get("transition");
			RetroAnimSocialeFin(*MyPlayer, t == nullptr || t->kind != JsonValue::Bool || t->boolean);
		}
		if (const int gfx = NumberOr(c, "gfx", -1); gfx >= 0 && (gfx >> 4) <= 2 && (gfx & 0xF) <= 8) {
			Player &player = *MyPlayer;
			player._pgfxnum = static_cast<uint8_t>(gfx);
			ResetPlayerGFX(player);
			SetPlrAnims(player);
			StartStand(player, player._pdir);
			RetroCoreLogInfo("Social: banc gfx " + std::to_string(gfx) + ".");
		}
		if (const std::string f = TextOr(c, "folk"); !f.empty())
			RetroCoreLogInfo("Social: banc folk " + f + " " + TextOr(c, "anim") + (RetroAnimSocialeHabitant(f, TextOr(c, "anim"), loop) ? " joue." : " refuse."));
		if (const std::string f = TextOr(c, "folk_end"); !f.empty()) RetroAnimSocialeHabitantFin(f);
		if (const std::string id = TextOr(c, "figurant"); !id.empty()) {
			auto point = [&](const char *cle) {
				const JsonValue *v = c.Get(cle);
				if (v == nullptr || v->kind != JsonValue::Array || v->items.size() < 2) return Point { -1, -1 };
				return Point { static_cast<int>(v->items[0].number), static_cast<int>(v->items[1].number) };
			};
			const Point de = point("de");
			const Point a = point("a");
			RetroCoreLogInfo("Social: banc figurant " + id + (RetroAnimSocialeFigurant(id, TextOr(c, "feuille"), TextOr(c, "lieu"), de, a.x < 0 ? de : a, NumberOr(c, "ms", 600), NumberOr(c, "dir", 0)) ? " pose." : " refuse."));
		}
		if (const std::string id = TextOr(c, "figurant_retire"); !id.empty()) RetroAnimSocialeFigurantRetire(id);
		if (const JsonValue *a = c.Get("auto"); a != nullptr && a->kind == JsonValue::Bool) RetroAnimSocialeGestesAuto(a->boolean);
	}
}

Heros *EtatDe(const Player &player)
{
	const size_t id = player.getId();
	return id < HerosEtat.size() ? &HerosEtat[id] : nullptr;
}

bool Debout(const Player &player)
{
	return player.plractive && player._pmode == PM_STAND && player._pHitPoints > 0;
}

} // namespace

// ---------------------------------------------------------------- API heros
bool RetroAnimSociale(const Player &player, std::string_view nom, bool boucle, int msParImage)
{
	Heros *h = EtatDe(player);
	if (h == nullptr || !Debout(player)) return false;
	const uint32_t now = SDL_GetTicks();
	if (h->pose.Active() && (h->gfx != player._pgfxnum || h->cls != player._pClass)) h->pose.Vider();
	const HeroClass cls = player._pClass;
	const int gfx = player._pgfxnum;
	if (!Demarrer(h->pose, nom, boucle, msParImage, [&](const std::string &n) { return FeuilleHeros(cls, gfx, n); }, now)) return false;
	h->gfx = gfx;
	h->cls = cls;
	h->niveau = player.plrlevel;
	h->setlevel = player.plrIsOnSetLevel;
	return true;
}

void RetroAnimSocialeFin(const Player &player, bool transition)
{
	Heros *h = EtatDe(player);
	if (h == nullptr) return;
	Terminer(h->pose, transition && Debout(player), SDL_GetTicks());
}

std::string RetroAnimSocialeEnCours(const Player &player)
{
	const Heros *h = EtatDe(player);
	if (h == nullptr || !h->pose.Active()) return {};
	return !h->pose.geste.empty() ? h->pose.geste : h->pose.nom;
}

bool RetroAnimSocialeDisponible(const Player &player, std::string_view nom)
{
	if (!NomSur(nom)) return false;
	const std::string n(nom);
	if (FeuilleHeros(player._pClass, player._pgfxnum, n) != nullptr) return true;
	return FeuilleHeros(player._pClass, player._pgfxnum, n + "_down") != nullptr && FeuilleHeros(player._pClass, player._pgfxnum, n + "_idle") != nullptr
	    && FeuilleHeros(player._pClass, player._pgfxnum, n + "_up") != nullptr;
}

void RetroAnimSocialeGestesAuto(bool actifs) { GestesAuto = actifs; }

// ---------------------------------------------------------------- API habitants
bool RetroAnimSocialeHabitant(std::string_view habitant, std::string_view nom, bool boucle, int msParImage)
{
	if (!NomSur(habitant) || !NomSur(nom)) return false;
	const std::string id(habitant), n(nom);
	// Geste d'abord : gillian_serve (geste) et gillian_serve_walk (tenue) coexistent depuis la livraison du 11/12. Une
	// tenue se demande par son nom seul quand aucun geste ne le porte (« tray », « bucket », « mug »), ou par
	// « <t>_walk » / « <t>_idle » (« serve_walk »).
	std::string t = n;
	const bool suffixe = t.size() > 5 && (t.compare(t.size() - 5, 5, "_walk") == 0 || t.compare(t.size() - 5, 5, "_idle") == 0);
	if (suffixe) t.resize(t.size() - 5);
	if ((suffixe || FeuilleHabitant(id, n) == nullptr) && (TenueMarche(id, t) != nullptr || TenueAttente(id, t) != nullptr)) {
		Habitants[id].tenue = t;
		return true;
	}
	Habitant &h = Habitants[id];
	h.pose.Vider();
	return Demarrer(h.pose, n, boucle, msParImage > 0 ? msParImage : (boucle ? 150 : 100), [&](const std::string &x) { return FeuilleHabitant(id, x); }, SDL_GetTicks());
}

void RetroAnimSocialeHabitantFin(std::string_view habitant)
{
	auto it = Habitants.find(std::string(habitant));
	if (it == Habitants.end()) return;
	if (it->second.pose.Active()) it->second.pose.Vider();
	else it->second.tenue.clear();
}

bool RetroAnimSocialeFigurant(std::string_view id, std::string_view feuille, std::string_view lieu, Point de, Point a, int msParCase, int dir)
{
	if (id.empty() || !NomSur(feuille) || lieu.empty() || de.x < 0 || de.y < 0 || a.x < 0 || a.y < 0) return false;
	if (HeadlessMode) return false;
	const std::string f(feuille);
	if (Charger("nelfeplay\\social\\habitants\\" + f + ".clx") == nullptr) return false;
	RetroAnimSocialeFigurantRetire(id);
	if (Figurants.size() >= 16) return false;
	Figurants.push_back({ std::string(id), f, std::string(lieu), de, a, std::max(100, msParCase), dir & 7, SDL_GetTicks() });
	return true;
}

void RetroAnimSocialeFigurantRetire(std::string_view id)
{
	Figurants.erase(std::remove_if(Figurants.begin(), Figurants.end(), [&](const Figurant &f) { return f.id == id; }), Figurants.end());
}

// ---------------------------------------------------------------- points d'appel
void RetroAnimSocialesUpdate(const char * /*lieu*/)
{
	const uint32_t now = SDL_GetTicks();
	Banc(now);
	for (size_t i = 0; i < HerosEtat.size(); ++i) {
		Heros &h = HerosEtat[i];
		if (!h.pose.Active()) continue;
		if (i >= Players.size()) {
			h.pose.Vider();
			continue;
		}
		const Player &player = Players[i];
		// La pose s'arrete d'elle-meme des que le heros n'est plus debout et immobile (il marche, frappe, change de niveau).
		if (!Debout(player) || player.plrlevel != h.niveau || player.plrIsOnSetLevel != h.setlevel || player._pgfxnum != h.gfx) {
			h.pose.Vider();
			continue;
		}
		if (!Avancer(h.pose, now)) continue;
		// Geste automatique d'une pose assise : une gorgee de temps en temps.
		if (GestesAuto && h.pose.phase == 1 && h.pose.gesteF == nullptr && (h.pose.nom == "sit_chair" || h.pose.nom == "sit_barstool")
		    && now >= h.pose.prochainAuto) {
			h.pose.prochainAuto = now + 20000U + Hasard() % 15000U;
			const char *gorgee = h.pose.nom == "sit_barstool" ? "sit_barstool_drink" : "sit_drink";
			if (const Feuille *f = FeuilleHeros(player._pClass, player._pgfxnum, gorgee); f != nullptr) {
				h.pose.geste = gorgee;
				h.pose.gesteF = f;
				h.pose.gesteBoucle = false;
				h.pose.tGeste = now;
				h.pose.msGeste = 100;
			}
		}
	}
	for (auto &[id, h] : Habitants) Avancer(h.pose, now);
	// Fantomes disparus depuis 10 s : oublies.
	for (auto it = Fantomes.begin(); it != Fantomes.end();) {
		if (now - it->second.vu > 10000U) it = Fantomes.erase(it);
		else ++it;
	}
}

void RetroAnimSocialesReset()
{
	for (Heros &h : HerosEtat) h = Heros {};
	Fantomes.clear();
	for (auto &[id, h] : Habitants) h.pose.Vider();
	Figurants.clear();
	// Les feuilles chargees restent (quelques Mo) : la prochaine visite les retrouve.
}

bool RetroAnimSocialeSpriteJoueur(const Player &player, ClxSprite &sprite)
{
	const Heros *h = EtatDe(player);
	// Garde du dessin (la mise a jour ne tourne qu'au havre) : debout, au meme niveau, meme apparence qu'au depart.
	if (h == nullptr || !h->pose.Active() || player._pmode != PM_STAND || player.plrlevel != h->niveau || player.plrIsOnSetLevel != h->setlevel
	    || player._pgfxnum != h->gfx)
		return false;
	const std::optional<ClxSprite> image = ImagePose(h->pose, static_cast<int>(player._pdir), SDL_GetTicks());
	if (!image) return false;
	sprite = *image;
	return true;
}

std::optional<ClxSprite> RetroAnimSocialeSpriteFantome(const std::string &id, int heroClass, int gfx, int dir, bool assis, const std::string &anim, bool auBar)
{
	if (HeadlessMode || heroClass < 0 || heroClass > static_cast<int>(HeroClass::LAST)) return std::nullopt;
	const uint32_t now = SDL_GetTicks();
	Fantome &f = Fantomes[id];
	f.vu = now;
	const HeroClass cls = static_cast<HeroClass>(heroClass);
	if (f.cls != heroClass || f.gfx != gfx) {
		f.pose.Vider();
		f.cls = heroClass;
		f.gfx = gfx;
		f.assis = false;
		f.anim.clear();
	}
	auto feuille = [&](const std::string &n) { return FeuilleHeros(cls, gfx, n); };
	// Assis a une table (ghosts.json seated) : la pose de la chaise ; l'anim annoncee (facultative) par-dessus ou a la place.
	const std::string voulu = !anim.empty() && NomSur(anim) ? anim : std::string();
	if (assis != f.assis) {
		f.assis = assis;
		if (!assis) Terminer(f.pose, false, now);
		else if (!(auBar && Demarrer(f.pose, "sit_barstool", true, 0, feuille, now))) Demarrer(f.pose, "sit_chair", true, 0, feuille, now);
	}
	if (voulu != f.anim) {
		const std::string avant = f.anim;
		f.anim = voulu;
		if (voulu.empty()) {
			if (!avant.empty() && f.pose.nom == avant) Terminer(f.pose, true, now);
		} else {
			Demarrer(f.pose, voulu, FeuilleDeBoucle(voulu), 0, feuille, now);
		}
	}
	if (!Avancer(f.pose, now)) return std::nullopt;
	return ImagePose(f.pose, dir, now);
}

std::optional<ClxSprite> RetroAnimSocialeSpriteHabitant(const std::string &habitant, const std::string &lieu, bool marche, int dir, int progressMs, int walkMs)
{
	if (HeadlessMode) return std::nullopt;
	auto it = Habitants.find(habitant);
	std::string tenue = it != Habitants.end() ? it->second.tenue : std::string();
	// Regle d'office (user, 11/12) : Gillian porte son plateau quand elle sert dans la taverne.
	if (tenue.empty() && habitant == "gillian" && lieu == "tavern") tenue = "tray";
	const uint32_t now = SDL_GetTicks();
	if (marche) {
		if (tenue.empty() || dir < 0) return std::nullopt;
		const Feuille *f = TenueMarche(habitant, tenue);
		if (f == nullptr) return std::nullopt;
		const ClxSpriteList liste = ListePour(*f, dir);
		const uint32_t n = std::max<uint32_t>(1, liste.numSprites());
		const uint32_t i = static_cast<uint32_t>(std::clamp(progressMs, 0, std::max(1, walkMs) - 1)) * n / static_cast<uint32_t>(std::max(1, walkMs));
		return liste[std::min(i, n - 1)];
	}
	if (it != Habitants.end() && it->second.pose.Active()) return ImagePose(it->second.pose, dir < 0 ? 0 : dir, now);
	if (tenue.empty()) return std::nullopt;
	if (const std::optional<ClxSprite> arret = ArretPorte(habitant, tenue, dir)) return arret;
	const Feuille *f = TenueAttente(habitant, tenue);
	if (f == nullptr) return std::nullopt;
	return Image(*f, dir < 0 ? 0 : dir, (now / 150U) % f->images);
}

int RetroAnimSocialeHauteurHabitant(std::string_view habitant)
{
	const auto it = Habitants.find(std::string(habitant));
	if (it == Habitants.end() || !it->second.pose.Active()) return 0;
	const Pose &p = it->second.pose;
	const std::string &n = p.gesteF != nullptr ? p.geste : p.nom;
	// INTEGRATION.md de la livraison du 11/12 : sur la table, le moteur ajoute 25 px ; les pieds sont dessines a l'ancre habituelle.
	return n == "dance_table" || n == "bow_table" ? 25 : 0;
}

uint32_t RetroAnimSocialeDureeHabitant(std::string_view habitant, std::string_view nom)
{
	// Cadence d'un geste joue une fois (RetroAnimSocialeHabitant, boucle faux, msParImage 0) : 100 ms par image.
	return Duree(FeuilleHabitant(habitant, nom), 100);
}

int RetroAnimSocialeImageHabitant(std::string_view habitant)
{
	const auto it = Habitants.find(std::string(habitant));
	if (it == Habitants.end() || !it->second.pose.Active()) return 0;
	const Pose &p = it->second.pose;
	const uint32_t now = SDL_GetTicks();
	if (p.gesteF != nullptr) {
		const uint32_t i = (Depuis(now, p.tGeste)) / static_cast<uint32_t>(p.msGeste);
		return static_cast<int>((p.gesteBoucle ? i % p.gesteF->images : std::min(i, p.gesteF->images - 1)) + 1);
	}
	if (p.attente == nullptr) return 0;
	const uint32_t i = (Depuis(now, p.t0)) / static_cast<uint32_t>(p.phase == 1 ? MsAttente(p.msBase) : MsTransition(p.msBase));
	const Feuille *f = p.phase == 0 && p.entree != nullptr ? p.entree : (p.phase == 2 && p.sortie != nullptr ? p.sortie : p.attente);
	return static_cast<int>((p.phase == 1 ? i % f->images : std::min(i, f->images - 1)) + 1);
}

std::optional<ClxSprite> RetroAnimSocialeSpriteTowner(const std::string &habitant)
{
	if (HeadlessMode || habitant.empty()) return std::nullopt;
	auto it = Habitants.find(habitant);
	if (it == Habitants.end()) return std::nullopt;
	return RetroAnimSocialeSpriteHabitant(habitant, "town", false, 0, 0, 1);
}

void RetroAnimSocialesDrawFigurants(const Surface &out, const char *lieu, Point tilePosition, Point targetBufferPosition)
{
	if (Figurants.empty() || lieu == nullptr) return;
	const uint32_t now = SDL_GetTicks();
	for (const Figurant &f : Figurants) {
		if (f.lieu != lieu) continue;
		const Feuille *feuille = Charger("nelfeplay\\social\\habitants\\" + f.feuille + ".clx");
		if (feuille == nullptr) continue;
		float x = static_cast<float>(f.de.x), y = static_cast<float>(f.de.y);
		int dir = f.dir;
		uint32_t image = 0;
		const int dx = f.a.x - f.de.x, dy = f.a.y - f.de.y;
		const int cases = std::max(std::abs(dx), std::abs(dy));
		if (cases > 0) {
			// Va et vient de `de` a `a` : une case par msParCase ; une marche de 8 images par case.
			const uint32_t pas = static_cast<uint32_t>(f.msParCase);
			const uint32_t aller = static_cast<uint32_t>(cases) * pas;
			const uint32_t t = Depuis(now, f.t0) % (2 * aller);
			const bool retour = t >= aller;
			const float u = static_cast<float>(retour ? t - aller : t) / static_cast<float>(aller);
			const float s = retour ? 1.0F - u : u;
			x = static_cast<float>(f.de.x) + s * static_cast<float>(dx);
			y = static_cast<float>(f.de.y) + s * static_cast<float>(dy);
			const int sx = (retour ? -dx : dx), sy = (retour ? -dy : dy);
			const Point from { 0, 0 };
			dir = static_cast<int>(GetDirection(from, Point { (sx > 0) - (sx < 0), (sy > 0) - (sy < 0) }));
			const uint32_t dansLaCase = (retour ? t - aller : t) % pas;
			image = dansLaCase * 8U / pas;
		} else {
			image = (now / 150U);
		}
		const int tx = static_cast<int>(std::lround(x)), ty = static_cast<int>(std::lround(y));
		if (tx != tilePosition.x || ty != tilePosition.y) continue;
		const ClxSpriteList liste = ListePour(*feuille, dir);
		const uint32_t n = std::max<uint32_t>(1, liste.numSprites());
		const ClxSprite sprite = liste[image % n];
		const float fx = x - static_cast<float>(tx), fy = y - static_cast<float>(ty);
		const Displacement glisse { static_cast<int>(std::lround((fx - fy) * (TILE_WIDTH / 2))), static_cast<int>(std::lround((fx + fy) * (TILE_HEIGHT / 2))) };
		// Sur la table (INTEGRATION.md du 11/12) : 25 px de plus pour dance_table et bow_table, comme pour l'habitant.
		const auto finitPar = [&](std::string_view s) { return f.feuille.size() >= s.size() && f.feuille.compare(f.feuille.size() - s.size(), s.size(), s) == 0; };
		const int hauteur = finitPar("_dance_table") || finitPar("_bow_table") ? 25 : 0;
		const Point position = targetBufferPosition + glisse + Displacement { -static_cast<int>((sprite.width() - TILE_WIDTH) / 2), -hauteur };
		const int lumiere = LightTableIndex;
		if (LightTableIndex >= LightsMax) LightTableIndex = 0;
		ClxDrawLight(out, position, sprite);
		LightTableIndex = lumiere;
	}
}

} // namespace devilution
