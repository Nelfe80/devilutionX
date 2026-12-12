// NelfePlay (11/12) : moteur des quetes simples du havre, lot L1 (briques B1, B2, B5, B14, B15 du catalogue).
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md. Contenu : retro_quetes_l1.cpp. Contrat : retro_quetes.h.
#include "platform/libretro/retro_quetes.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <set>
#include <string>

#include <SDL.h>
#include <fmt/format.h>

#include "diablo_msg.hpp"
#include "effects.h"
#include "inv.h"
#include "itemdat.h"
#include "items.h"
#include "minitext.h"
#include "monster.h"
#include "player.h"
#include "quests.h"
#include "stores.h"
#include "utils/language.h"
#include "engine/backbuffer_state.hpp"
#include "engine/random.hpp"
#include "levels/gendung.h"
#include "platform/libretro/retro_expedition.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_quetes_def.h"
#include "platform/libretro/retro_quetes_jour.h"
#include "platform/libretro/retro_recap_ui.h"
#include "platform/libretro/retro_recolte.h"
#include "platform/libretro/retro_village.h"

namespace devilution {
namespace {

using quetes::Def;
using quetes::Etal;
using quetes::Service;
using quetes::Type;

constexpr int ActivesMax = 20; // quetes du havre prises en meme temps (12/12, agent maitre : 20, comme la maquette validee)

std::string T(std::string_view key)
{
	return std::string(quetes::TexteTous(key));
}

template <typename... Args>
std::string Tf(std::string_view key, Args &&...args)
{
	return fmt::format(fmt::runtime(quetes::TexteTous(key)), std::forward<Args>(args)...);
}

// ---------------------------------------------------------------- B1 : etat par heros (state.q.<id> = « e.a.b.c.j »)
struct Etat {
	int e = 0; // 0 pas prise, 1 prise, 2 rendue
	int a = 0; // monstres tues
	int b = 0; // objets ramasses, ou destinataires servis (bits)
	int c = 0; // essais manques (la chance monte)
	int j = 0; // jour de jeu du dernier service, ou de la derniere piece du jour achetee
};

std::string Cle(const Def &d)
{
	return std::string("state.q.") + d.id;
}

Etat Lire(const Def &d)
{
	Etat s;
	const std::string value = RetroHavenStateValue(Cle(d));
	int *fields[] = { &s.e, &s.a, &s.b, &s.c, &s.j };
	size_t pos = 0;
	for (int *field : fields) {
		if (pos >= value.size()) break;
		size_t end = value.find('.', pos);
		if (end == std::string::npos) end = value.size();
		*field = std::max(0, std::atoi(value.substr(pos, end - pos).c_str()));
		pos = end + 1;
	}
	s.e = std::min(s.e, 2);
	// L2, B10 : une journaliere d'un autre jour de quete (ou une hebdomadaire d'une autre semaine) est a reprendre.
	if (d.journaliere && s.e > 0 && RetroQuetesJour() >= 0 && s.j != RetroQuetesJour()) s = {};
	if (d.hebdomadaire && s.e > 0 && RetroQuetesSemaine() >= 0 && s.j != RetroQuetesSemaine()) s = {};
	return s;
}

void Ecrire(const Def &d, const Etat &s)
{
	RetroHavenSetState(Cle(d), fmt::format("{}.{}.{}.{}.{}", s.e, s.a, s.b, s.c, s.j));
	RetroRecolteInvalider(); // L2 : les points du heros suivent son etat
}

// Le jour de jeu de l'horloge commune (« g<n> », 1 jour de jeu = 2 h reelles) ; sans village, le meme calcul en UTC.
// strict : -1 tant que l'horloge du village n'est pas lue (boutiques garnies avant elle : la piece du jour attend).
int Aujourdhui(bool strict = false)
{
	const std::string day = VillageGameDay();
	if (day.empty() && strict) return -1;
	if (day.size() > 1 && day[0] == 'g') return std::atoi(day.c_str() + 1);
	if (!day.empty()) {
		std::string digits;
		for (const char ch : day)
			if (ch >= '0' && ch <= '9') digits += ch;
		return std::atoi(digits.c_str());
	}
	const auto s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	return static_cast<int>(s / 7200);
}

uint32_t Tirage(uint32_t n)
{
	// Hasard LOCAL (jamais celui du jeu : il garde les cartes et les objets de la partie inchanges).
	static uint32_t state = SDL_GetTicks() * 2654435761U | 1U;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return n == 0 ? 0 : state % n;
}

const Def *Trouver(std::string_view id)
{
	for (const Def &d : quetes::Toutes())
		if (id == d.id) return &d;
	return nullptr;
}

const char *NomDe(const std::string &npc)
{
	if (npc == "ogden") return "Ogden";
	if (npc == "pepin") return "Pepin";
	if (npc == "griswold") return "Griswold";
	if (npc == "wirt") return "Wirt";
	if (npc == "gillian") return "Gillian";
	if (npc == "farnham") return "Farnham";
	if (npc == "tremain") return "Tremain";
	if (npc == "cain") return "Cain";
	if (npc == "adria") return "Adria";
	if (npc == "garda") return "Garda"; // L2
	return "";
}

// Les objets magiques non identifies du sac (WRT-03).
std::vector<int> NonIdentifies()
{
	std::vector<int> out;
	if (MyPlayer == nullptr) return out;
	const Player &player = *MyPlayer;
	for (int i = 0; i < player._pNumInv; i++) {
		const Item &item = player.InvList[i];
		if (!item.isEmpty() && !item._iIdentified && item._iMagical != ITEM_QUALITY_NORMAL) out.push_back(i);
	}
	return out;
}

// Un destinataire qui n'est plus au havre pour ce heros (Tremain mort) ne compte pas.
bool Present(const char *npc)
{
	return !RetroFolkGone(npc);
}

int Destinataires(const Def &d)
{
	int n = 0;
	for (const char *r : d.recipients)
		if (Present(r)) n++;
	return n;
}

int Servis(const Def &d, const Etat &s)
{
	int n = 0;
	for (size_t i = 0; i < d.recipients.size(); i++)
		if (Present(d.recipients[i]) && (s.b & (1 << i)) != 0) n++;
	return n;
}

bool Complete(const Def &d, const Etat &s)
{
	switch (d.type) {
	case Type::Chasse: return s.a >= d.kills && s.b >= d.items;
	case Type::Livraison: return Servis(d, s) >= Destinataires(d);
	case Type::Objets: return static_cast<int>(NonIdentifies().size()) >= d.items;
	case Type::Recolte:
	case Type::Examen: return s.a >= d.items; // L2 : objets ramasses, points examines
	}
	return false;
}

HavenQuestState EtatDuSujet(const Def &d, const Etat &s)
{
	if (s.e >= 2) return HavenQuestState::Done;
	if (s.e == 1) return Complete(d, s) ? HavenQuestState::ToReturn : HavenQuestState::Taken;
	return HavenQuestState::ToTake;
}

// Actions des sujets : base + 4 x rang de la quete + 0 donneur, 1 destinataire, 2 service.
int Action(size_t index, int sub)
{
	return RetroQuetesActionBase + static_cast<int>(index) * 4 + sub;
}

const char *ServiceCle(Service s)
{
	switch (s) {
	case Service::PlatDuJour: return "svc.plat";
	case Service::Onguent: return "svc.onguent";
	case Service::Ajustement: return "svc.ajuste";
	case Service::Bouillon: return "svc.bouillon"; // L2
	default: return nullptr;
	}
}

// Une voix du havre si elle est livree (nelfeplay\voices\q_<...>.wav, anglais) ; sans elle, rien n'est joue.
SfxID Voix(const std::string &name)
{
	return RetroStreamSfx("nelfeplay\\voices\\q_" + name + ".wav");
}

// La replique d'un habitant (texte qui defile, dans la langue du jeu, voix anglaise si livree).
void Dire(const std::string &text, const std::string &voice)
{
	stextflag = TalkID::None;
	const SfxID sfx = Voix(voice);
	RetroCoreLogInfo("Quests: says " + voice + (sfx == SfxID::None ? " (no voice: q_" + voice + ".wav)." : " (voice)."));
	InitQTextLine(text, sfx);
}

// Quetes du havre prises et pas encore rendues (toutes : Gillian, Tremain, L1), pour le plafond de 12.
int Actives()
{
	std::set<std::string> quests;
	for (const char *npc : { "ogden", "pepin", "griswold", "wirt", "gillian", "tremain", "farnham", "cain", "adria", "garda" })
		for (const RetroFolkQuestLine &topic : RetroHavenTopicsOf(npc))
			if ((topic.state == HavenQuestState::Taken || topic.state == HavenQuestState::ToReturn) && topic.quest.rfind("svc", 0) != 0)
				quests.insert(topic.quest);
	return static_cast<int>(quests.size());
}

// ---------------------------------------------------------------- B5 : objets et recompenses
_item_indexes BaseNommee(std::string_view name)
{
	for (size_t i = 0; i < AllItemsList.size(); i++)
		if (AllItemsList[i].iName == name) return static_cast<_item_indexes>(i);
	return IDI_NONE;
}

// Un objet de base du jeu (sans affixe, cree comme `createinfo` 0 : une sauvegarde le garde tel quel).
bool ObjetDeBase(Item &item, std::string_view name, uint32_t seed)
{
	const _item_indexes idx = BaseNommee(name);
	if (idx == IDI_NONE) {
		RetroCoreLogInfo("Quests: no item named " + std::string(name) + ".");
		return false;
	}
	item = {};
	InitializeItem(item, idx);
	item._iSeed = seed == 0 ? 1 : seed;
	item._iCreateInfo = 0;
	item._iIdentified = true;
	if (MyPlayer != nullptr) item.updateRequiredStatsCacheForPlayer(*MyPlayer);
	return true;
}

bool OrTient(const Player &player, int value)
{
	int room = 0;
	for (int i = 0; i < player._pNumInv; i++)
		if (player.InvList[i]._itype == ItemType::Gold) room += std::max(0, MaxGold - player.InvList[i]._ivalue);
	for (const int8_t cell : player.InvGrid)
		if (cell == 0) room += MaxGold;
	return room >= value;
}

// Recompense remise UNE fois (l'etape passe a 2 seulement si tout est entre dans le sac ; sinon le donneur garde).
bool Recompenser(const Def &d)
{
	Player &player = *MyPlayer;
	Item item;
	uint32_t seed = 2166136261U;
	for (const char *ch = d.code; *ch != '\0'; ch++) seed = (seed ^ static_cast<uint8_t>(*ch)) * 16777619U;
	const bool withItem = d.rewardItem != nullptr && ObjetDeBase(item, d.rewardItem, seed);
	const int count = withItem ? std::max(1, d.rewardCount) : 0;
	if (d.gold > 0 && !OrTient(player, d.gold + count * MaxGold)) return false;
	if (count > 1) { // L2 : plusieurs exemplaires (potions d'une case) : la place d'abord, tous ou aucun
		int libres = 0;
		for (const int8_t cell : player.InvGrid)
			if (cell == 0) libres++;
		if (libres < count) return false;
		for (int k = 1; k < count; k++) {
			Item copy;
			ObjetDeBase(copy, d.rewardItem, seed + static_cast<uint32_t>(k));
			AutoPlaceItemInInventory(player, copy, true);
		}
	}
	if (withItem && !AutoPlaceItemInInventory(player, item, true)) return false;
	if (d.gold > 0) {
		AddGoldToInventory(player, d.gold);
		player._pGold = CalculateGold(player);
	}
	if (d.xp > 0) player.addExperience(static_cast<uint32_t>(d.xp));
	CalcPlrInv(player, true);
	RetroCoreLogInfo(fmt::format("Quests: {} rewarded ({} gold, {} xp{}).", d.code, d.gold, d.xp, withItem ? std::string(", ") + d.rewardItem : ""));
	return true;
}

// ---------------------------------------------------------------- B15 : services d'un jour de jeu
bool Servir(Service service)
{
	Player &player = *MyPlayer;
	switch (service) {
	case Service::PlatDuJour:
		SetPlayerHitPoints(player, player._pMaxHP);
		player._pMana = player._pMaxMana;
		player._pManaBase = player._pMaxManaBase;
		RedrawComponent(PanelDrawComponent::Health);
		RedrawComponent(PanelDrawComponent::Mana);
		return true;
	case Service::Onguent: {
		Item potion;
		if (!ObjetDeBase(potion, "Potion of Full Healing", static_cast<uint32_t>(Aujourdhui()) * 31U + 7U)) return false;
		if (!AutoPlaceItemInInventory(player, potion, true)) {
			InitDiabloMsg(T("bag_full"));
			return false;
		}
		CalcPlrInv(player, true);
		return true;
	}
	case Service::Bouillon: { // L2 (HAV-GAR-01) : le bouillon de Garda, 3 potions de soin
		int libres = 0;
		for (const int8_t cell : player.InvGrid)
			if (cell == 0) libres++;
		if (libres < 3) {
			InitDiabloMsg(T("bag_full"));
			return false;
		}
		for (int k = 0; k < 3; k++) {
			Item potion;
			if (!ObjetDeBase(potion, "Potion of Healing", static_cast<uint32_t>(Aujourdhui()) * 37U + 11U + static_cast<uint32_t>(k))) return k > 0;
			AutoPlaceItemInInventory(player, potion, true);
		}
		CalcPlrInv(player, true);
		return true;
	}
	case Service::Ajustement:
		for (Item &item : player.InvBody) {
			if (item.isEmpty() || item._iMaxDur <= 0 || item._iMaxDur == DUR_INDESTRUCTIBLE || item.IDidx == IDI_SHADOWFANG) continue;
			item._iDurability = item._iMaxDur;
		}
		CalcPlrInv(player, true);
		return true;
	default:
		return false;
	}
}

// ---------------------------------------------------------------- B15 : marchands qui changent
bool DansEtal(const Item *stock, int count, _item_indexes idx)
{
	for (int i = 0; i < count; i++)
		if (!stock[i].isEmpty() && stock[i].IDidx == idx && stock[i]._iCreateInfo == 0 && stock[i]._iMagical == ITEM_QUALITY_NORMAL) return true;
	return false;
}

// Les objets gagnes viennent en TETE de l'etal, apres les objets epingles du marchand (`from`) : ils se voient a
// l'ouverture ; le dernier objet ordinaire tombe si l'etal est plein.
void Garnir(Item *stock, int count, int from, std::initializer_list<const char *> names, const char *who)
{
	int added = 0;
	int at = from;
	for (const char *name : names) {
		const _item_indexes idx = BaseNommee(name);
		if (idx == IDI_NONE || DansEtal(stock, count, idx)) continue;
		Item item;
		if (!ObjetDeBase(item, name, 0x51A7U + static_cast<uint32_t>(idx))) continue;
		int last = at;
		while (last < count - 1 && !stock[last].isEmpty()) last++;
		for (int k = last; k > at; k--) stock[k] = stock[k - 1];
		stock[at++] = item;
		added++;
	}
	if (added > 0) RetroCoreLogInfo(fmt::format("Quests: {} stock, {} item(s) added for this hero.", who, added));
}

struct PieceDuJour {
	int day = -1;      // jour de la piece posee
	uint32_t seed = 0; // graine de boyitem posee par nous
};
PieceDuJour Piece;

uint32_t GrainePiece(int day)
{
	uint32_t h = 2166136261U;
	const std::string name = MyPlayer != nullptr ? std::string(MyPlayer->_pName) : std::string();
	for (const char ch : name + "#" + std::to_string(day)) h = (h ^ static_cast<uint8_t>(ch)) * 16777619U;
	return h == 0 ? 1 : h;
}

// La piece du jour de Wirt (WRT-03) : son objet, tire par (jour de jeu, heros), d'un niveau plus haut ; une par jour.
void PoserPieceDuJour(const Def &d, Etat &s)
{
	const int today = Aujourdhui(true);
	if (today < 0 || s.j == today) return; // horloge pas encore lue, ou achetee aujourd'hui : l'offre ordinaire reste
	if (Piece.day == today && !boyitem.isEmpty() && boyitem._iSeed == Piece.seed) return;
	const uint32_t saved = GetLCGEngineState();
	SetRndSeed(GrainePiece(today));
	boyitem.clear();
	boylevel = 0;
	SpawnBoy(std::min(MyPlayer->getCharacterLevel() + 6, 50));
	SetRndSeed(saved);
	Piece.day = today;
	Piece.seed = boyitem._iSeed;
	RetroCoreLogInfo(fmt::format("Quests: Wirt's piece of the day {} ({}).", today, boyitem.isEmpty() ? std::string("none") : std::string(boyitem._iName)));
	(void)d;
}

// La piece du jour a quitte l'etal (achetee) : une seule par jour de jeu.
void SuivrePieceDuJour()
{
	const Def *d = Trouver("wrt03");
	if (d == nullptr || Piece.day < 0 || stextflag == TalkID::None) return;
	if (!boyitem.isEmpty() && boyitem._iSeed == Piece.seed) return;
	Etat s = Lire(*d);
	if (s.e < 2 || s.j == Piece.day) return;
	s.j = Piece.day;
	Ecrire(*d, s);
	RetroCoreLogInfo("Quests: Wirt's piece of the day bought.");
	Piece.day = -1;
}

void AppliquerEtal(const Def &d)
{
	if (MyPlayer == nullptr) return;
	switch (d.etal) {
	case Etal::GammePepin:
		Garnir(healitem, 20, 2, { "Potion of Rejuvenation", "Potion of Full Rejuvenation", "Elixir of Vitality" }, "Pepin");
		break;
	case Etal::RatelierGriswold:
		Garnir(smithitem, SMITH_ITEMS, 0, { "Long Bow", "Composite Bow", "Short Battle Bow" }, "Griswold");
		break;
	case Etal::PieceDuJourWirt: {
		Etat s = Lire(d);
		PoserPieceDuJour(d, s);
		break;
	}
	default:
		break;
	}
}

// ---------------------------------------------------------------- sujets (signaux deja codes : Parler a X)
void Prendre(const Def &d)
{
	if (Actives() >= ActivesMax) {
		stextflag = TalkID::None;
		InitDiabloMsg(T("journal_full"));
		RetroCoreLogInfo(std::string("Quests: ") + d.code + " refused, journal full.");
		return;
	}
	Etat s;
	s.e = 1;
	// L2 : une journaliere garde son jour de quete (remise a zero le lendemain), une recolte le jour de ses points pris.
	if (d.journaliere || d.type == Type::Recolte) s.j = std::max(0, RetroQuetesJour());
	if (d.hebdomadaire) s.j = std::max(0, RetroQuetesSemaine());
	Ecrire(d, s);
	RetroCoreLogInfo(std::string("Quests: ") + d.code + " taken" + (d.journaliere ? fmt::format(" (daily, quest day {})", RetroQuetesJour()) : std::string()) + ".");
	Dire(T(std::string(d.id) + ".take"), std::string(d.id) + "_prise");
}

void Attendre(const Def &d, const Etat &s)
{
	stextflag = TalkID::None;
	std::string text;
	switch (d.type) {
	case Type::Chasse: text = d.kills > 0 ? Tf(std::string(d.id) + ".wait", d.kills > 0 ? s.a : s.b, s.b) : Tf(std::string(d.id) + ".wait", s.b); break;
	case Type::Objets: text = Tf(std::string(d.id) + ".wait", NonIdentifies().size()); break;
	case Type::Recolte:
	case Type::Examen: text = Tf(std::string(d.id) + ".wait", s.a); break;
	case Type::Livraison: {
		std::string left;
		for (size_t i = 0; i < d.recipients.size(); i++)
			if (Present(d.recipients[i]) && (s.b & (1 << i)) == 0) left += std::string(left.empty() ? "" : ", ") + NomDe(d.recipients[i]);
		text = Tf(std::string(d.id) + ".wait", Destinataires(d) - Servis(d, s), left);
		break;
	}
	}
	InitDiabloMsg(text);
}

// (12/12) L'ecran de fin de la quete rendue (retro_recap_ui, panneau gauche) : presentation seule, lue de la definition
// et du heros avant et apres la recompense ; rien de la logique de la quete ne change.
RetroRecap RecapDeQuete(const Def &d, const RetroRecapBefore &before)
{
	const RetroRecapBefore after = RetroRecapHeroNow();
	RetroRecap r;
	r.id = std::string("quest-") + d.id + "-" + std::to_string(SDL_GetTicks());
	r.source = "quest";
	r.end = "quest_done";
	r.questTitle = T(std::string(d.id) + ".title");
	r.questKind = static_cast<int>(d.kind);
	r.giver = NomDe(d.giver);
	if (d.service != Service::Aucun || d.etal != Etal::Aucun) r.note = T(std::string(d.id) + ".done");
	r.levelBefore = before.level;
	r.levelAfter = after.level;
	r.xpBefore = before.xp;
	r.xpAfter = after.xp;
	r.goldBefore = before.gold;
	r.goldAfter = after.gold;
	std::string item;
	if (d.rewardItem != nullptr) {
		item = std::string(_(d.rewardItem));
		const int curs = RetroRecapBaseItemCurs(d.rewardItem);
		for (int k = 0; k < std::max(1, d.rewardCount); k++) r.items.push_back({ item, 0, curs });
		if (d.rewardCount > 1) item = std::to_string(d.rewardCount) + " x " + item;
	}
	RetroRecapQuest quest;
	quest.label = r.questTitle;
	quest.kind = r.questKind;
	quest.state = "done";
	quest.reward = RetroRecapRewardText(d.gold, d.xp, item);
	r.quests.push_back(quest);
	return r;
}

void Rendre(const Def &d, Etat s)
{
	const RetroRecapBefore avant = RetroRecapHeroNow(); // NelfePlay (12/12) : l'avant de l'ecran de fin de quete
	if (d.type == Type::Objets) {
		// Wirt reprend les objets demandes (les premiers du sac), puis recompense.
		std::vector<int> unid = NonIdentifies();
		if (static_cast<int>(unid.size()) < d.items) return;
		for (int k = d.items - 1; k >= 0; k--) MyPlayer->RemoveInvItem(unid[k]);
		CalcPlrInv(*MyPlayer, true);
	}
	if (!Recompenser(d)) {
		stextflag = TalkID::None;
		InitDiabloMsg(T("bag_full"));
		RetroCoreLogInfo(std::string("Quests: ") + d.code + " kept by the giver, bag full.");
		return;
	}
	s.e = 2;
	// L2 : une quete non journaliere qui ouvre un service garde dans j le jour du dernier service, pas celui de la prise
	// (sans cela le bouillon de Garda passait pour deja servi le jour du rendu).
	if (!d.journaliere && !d.hebdomadaire && d.service != Service::Aucun) s.j = 0;
	Ecrire(d, s);
	RetroCoreLogInfo(std::string("Quests: ") + d.code + " given back.");
	AppliquerEtal(d);
	Dire(T(std::string(d.id) + ".back"), std::string(d.id) + "_rendu");
	RetroRecapUiQueue(RecapDeQuete(d, avant)); // NelfePlay (12/12) : ecran de fin, apres la replique du donneur
}

// ---------------------------------------------------------------- L2, B10 : journalieres du jour
// Les journalieres proposees aujourd'hui (§7) : 3 de la reserve codee, tirees par la graine du jour de quete (la meme sur
// toutes les bornes), au moins une de village et une de donjon. Banc : NELFEPLAY_JOURNALIERES=d01,d04,d07 les impose.
bool ProposeeAujourdhui(const Def &d)
{
	if (!d.journaliere) return true;
	static int jourLu = -2;
	static std::set<std::string> proposees;
	const int jour = RetroQuetesJour();
	if (jour != jourLu) {
		jourLu = jour;
		proposees.clear();
		if (const char *force = std::getenv("NELFEPLAY_JOURNALIERES"); force != nullptr && *force != '\0') {
			std::string list = force;
			size_t pos = 0;
			while (pos <= list.size()) {
				size_t end = list.find(',', pos);
				if (end == std::string::npos) end = list.size();
				if (end > pos) proposees.insert(list.substr(pos, end - pos));
				pos = end + 1;
			}
		} else if (jour >= 0) {
			std::vector<const Def *> reserve;
			std::vector<bool> village;
			for (const Def &q : quetes::Toutes())
				if (q.journaliere) {
					reserve.push_back(&q);
					village.push_back(q.village);
				}
			for (const int i : quetes::JournalieresDuJour(jour, village)) proposees.insert(reserve[static_cast<size_t>(i)]->id);
		}
		std::string text;
		for (const std::string &id : proposees) text += (text.empty() ? "" : ",") + id;
		RetroCoreLogInfo(fmt::format("Quests: dailies of quest day {}: {}.", jour, text));
	}
	return proposees.count(d.id) != 0;
}

// Une quete pas encore prise est offerte a ce heros : journaliere du jour, prerequis rendu, pas trop haut (§1.8, §7).
bool Offerte(const Def &d)
{
	if (d.journaliere && !ProposeeAujourdhui(d)) return false;
	if (d.maxLevel > 0 && MyPlayer != nullptr && MyPlayer->getCharacterLevel() > d.maxLevel) return false;
	if (d.prerequis != nullptr) {
		const Def *pre = Trouver(d.prerequis);
		if (pre == nullptr || Lire(*pre).e < 2) return false;
	}
	return true;
}

// ---------------------------------------------------------------- L2, B4 : les points de recolte et d'examen de CE heros
// Graine des points du jour : (jour de quete, joueur, heros, quete), la meme sur toutes les bornes pour ce heros.
std::vector<int> PointsDuJour(const Def &d, const quetes::ChampDef &champ, int jour)
{
	const int n = static_cast<int>(champ.points.size());
	if (d.type != Type::Recolte || d.actifs <= 0 || d.actifs >= n) {
		std::vector<int> all(n);
		for (int i = 0; i < n; i++) all[i] = i;
		return all;
	}
	const std::string hero = MyPlayer != nullptr ? std::string(MyPlayer->_pName) : std::string();
	return quetes::Tirage(quetes::Graine(fmt::format("{}#{}#{}#{}", RetroHavenIniValue("id"), hero, d.id, jour)), n, d.actifs);
}

std::vector<RecolteChamp> ChampsDuHeros()
{
	std::vector<RecolteChamp> out;
	if (MyPlayer == nullptr) return out;
	const int jour = RetroQuetesJour();
	const int minute = RetroQuetesMinute();
	for (const Def &d : quetes::Toutes()) {
		if (d.champ == nullptr || (d.type != Type::Recolte && d.type != Type::Examen)) continue;
		const quetes::ChampDef *champ = quetes::TrouverChamp(d.champ);
		if (champ == nullptr) continue;
		const Etat s = Lire(d);
		// Une recolte ne se voit que prise ; un point examine (cierge) reste pour ce heros, quete rendue comprise.
		if (s.e != 1 && !(d.type == Type::Examen && champ->spriteFait != nullptr && s.e >= 1)) continue;
		RecolteChamp c;
		c.id = d.id;
		c.place = champ->place;
		for (const char *sprite : champ->sprites) c.sprites.emplace_back(sprite);
		c.largeur = champ->largeur;
		c.imageMs = champ->imageMs;
		if (champ->spriteFait != nullptr) c.spriteFait = champ->spriteFait;
		c.largeurFait = champ->largeurFait;
		c.surPierre = champ->surPierre;
		c.nom = T(std::string(d.champ) + ".nom");
		c.aide = T(std::string(d.champ) + ".aide");
		c.actif = s.e == 1 && !Complete(d, s) && (minute < 0 || quetes::DansFenetre(minute, d.fenetreDe, d.fenetreA));
		const uint32_t pris = d.type == Type::Recolte ? (s.j == jour ? static_cast<uint32_t>(s.b) : 0U) : static_cast<uint32_t>(s.b);
		for (const int i : PointsDuJour(d, *champ, jour)) {
			const bool fait = (pris & (1U << i)) != 0;
			// Une recolte prise disparait ; un point examine montre son sprite « fait ».
			if (fait && d.type == Type::Recolte) continue;
			if (!c.actif && !fait) continue;
			c.objets.push_back({ champ->points[static_cast<size_t>(i)], i, fait });
		}
		if (!c.objets.empty()) out.push_back(std::move(c));
	}
	return out;
}

void PointPris(const std::string &id, int index)
{
	const Def *d = Trouver(id);
	if (d == nullptr || MyPlayer == nullptr) return;
	Etat s = Lire(*d);
	if (s.e != 1 || Complete(*d, s)) return;
	const int jour = RetroQuetesJour();
	if (d->type == Type::Recolte && s.j != jour) { // nouveau jour de quete : les points ont repousse
		s.b = 0;
		s.j = jour;
	}
	if ((s.b & (1 << index)) != 0) return;
	s.b |= 1 << index;
	s.a++;
	Ecrire(*d, s);
	RetroCoreLogInfo(fmt::format("Quests: {} point {} {} ({}/{}), quest day {}.", d->code, index, d->type == Type::Recolte ? "harvested" : "examined", s.a, d->items, jour));
	// Un point examine peut faire parler un habitant (TRE-06 : chaque tombe, sa phrase ; voix q_<id>_p<n>.wav).
	if (const std::string phrase = std::string(d->id) + ".p" + std::to_string(index); quetes::TexteTousExiste(phrase)) {
		Dire(T(phrase), std::string(d->id) + "_p" + std::to_string(index));
		if (Complete(*d, s)) InitDiabloMsg(Tf("complete", T(std::string(d->id) + ".title"), NomDe(d->giver)));
		return;
	}
	if (Complete(*d, s)) InitDiabloMsg(Tf("complete", T(std::string(d->id) + ".title"), NomDe(d->giver)));
	else InitDiabloMsg(Tf("found", T(std::string(d->id) + ".item"), s.a, d->items), 2000);
}

void BrancherRecolte()
{
	static bool branche = false;
	if (branche) return;
	branche = true;
	RetroRecolteBrancher(ChampsDuHeros, PointPris);
}

} // namespace

// ---------------------------------------------------------------- interface (retro_quetes.h)
void RetroQuetesAppendTopics(const std::string &npc, std::vector<RetroFolkQuestLine> &lines)
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	const std::vector<Def> &defs = quetes::Toutes();
	const int level = MyPlayer->getCharacterLevel();
	for (size_t i = 0; i < defs.size(); i++) {
		const Def &d = defs[i];
		const Etat s = Lire(d);
		if (npc == d.giver) {
			const HavenQuestState state = EtatDuSujet(d, s);
			// L2 : une quete pas prise ne se montre que si elle est offerte (journaliere du jour, prerequis, niveau max).
			if (state == HavenQuestState::ToTake && !Offerte(d)) continue;
			// A prendre : seulement au niveau de la quete (comme WoW, une quete trop haute ne se montre pas).
			if (state != HavenQuestState::ToTake || level >= d.minLevel)
				lines.push_back({ T(std::string(d.id) + ".title"), Action(i, 0), d.kind, state, d.id });
			if (s.e >= 2 && d.service != Service::Aucun) {
				const bool used = s.j == Aujourdhui();
				lines.push_back({ T(std::string(ServiceCle(d.service)) + ".title"), Action(i, 2), HavenQuestKind::Daily,
				    used ? HavenQuestState::Done : HavenQuestState::ToTake, std::string("svc.") + d.id });
			}
		}
		if (d.type == Type::Livraison && s.e == 1) {
			for (size_t r = 0; r < d.recipients.size(); r++)
				if (npc == d.recipients[r] && (s.b & (1 << r)) == 0)
					lines.push_back({ T(std::string(d.id) + ".topic"), Action(i, 1), d.kind, HavenQuestState::ToReturn, d.id });
		}
	}
}

bool RetroQuetesTopicChosen(const std::string &npc, int action)
{
	if (action < RetroQuetesActionBase || !RetroHavenActive() || MyPlayer == nullptr) return false;
	const std::vector<Def> &defs = quetes::Toutes();
	const size_t index = static_cast<size_t>((action - RetroQuetesActionBase) / 4);
	const int sub = (action - RetroQuetesActionBase) % 4;
	if (index >= defs.size()) return false;
	const Def &d = defs[index];
	Etat s = Lire(d);
	if (sub == 0 && npc == d.giver) {
		switch (EtatDuSujet(d, s)) {
		case HavenQuestState::ToTake:
			if (MyPlayer->getCharacterLevel() < d.minLevel) {
				stextflag = TalkID::None;
				InitDiabloMsg(Tf("level", d.minLevel));
				return true;
			}
			Prendre(d);
			return true;
		case HavenQuestState::Taken: Attendre(d, s); return true;
		case HavenQuestState::ToReturn: Rendre(d, s); return true;
		case HavenQuestState::Done: return true;
		}
	}
	if (sub == 1 && d.type == Type::Livraison && s.e == 1) {
		for (size_t r = 0; r < d.recipients.size(); r++) {
			if (npc != d.recipients[r] || (s.b & (1 << r)) != 0) continue;
			s.b |= 1 << r;
			Ecrire(d, s);
			RetroCoreLogInfo(fmt::format("Quests: {} delivered to {} ({}/{}).", d.code, npc, Servis(d, s), Destinataires(d)));
			Dire(T(std::string(d.id) + ".to." + npc), std::string(d.id) + "_" + npc);
			if (Complete(d, s)) InitDiabloMsg(Tf("complete", T(std::string(d.id) + ".title"), NomDe(d.giver)));
			else InitDiabloMsg(Tf("delivered", Servis(d, s), Destinataires(d)));
			return true;
		}
	}
	if (sub == 2 && npc == d.giver && s.e >= 2 && d.service != Service::Aucun) {
		stextflag = TalkID::None;
		const int today = Aujourdhui();
		if (s.j == today) {
			InitDiabloMsg(T("svc.used"));
			return true;
		}
		if (!Servir(d.service)) return true;
		s.j = today;
		Ecrire(d, s);
		RetroCoreLogInfo(fmt::format("Quests: service {} of {} (day {}).", ServiceCle(d.service), npc, today));
		InitDiabloMsg(T(std::string(ServiceCle(d.service)) + ".give"));
		return true;
	}
	return true; // un sujet L1 qui n'a plus lieu d'etre : rien
}

void RetroQuetesMonsterKilled(const Monster &monster)
{
	if (!RetroHavenActive() || MyPlayer == nullptr || monster.isPlayerMinion()) return;
	const _monster_id type = monster.type().type;
	const bool unique = monster.uniqueType != UniqueMonsterType::None;
	const std::string uniqueName = unique ? UniqueMonstersData[static_cast<size_t>(monster.uniqueType)].mName : std::string();
	// HAV-TRE-02 : Lazarus tue dans la partie du havre (expedition sur place) ; le contrat le fait aussi venir de l'aventure.
	if (monster.uniqueType == UniqueMonsterType::Lazarus && RetroHavenStateValue("lazarus") != "tue") {
		RetroHavenSetState("lazarus", "tue");
		RetroCoreLogInfo("Quests: Lazarus slain (HAV-TRE-02).");
	}
	for (const Def &d : quetes::Toutes()) {
		if (d.type != Type::Chasse) continue;
		Etat s = Lire(d);
		if (s.e != 1 || Complete(d, s)) continue;
		// L2 (D-06) : famille vide = tout monstre ; etages du donjon du havre seulement si la quete le dit.
		if (d.etageMin > 0 && (setlevel || leveltype == DTYPE_TOWN || currlevel < d.etageMin || currlevel > d.etageMax)) continue;
		const bool inFamily = d.family.empty() || std::find(d.family.begin(), d.family.end(), type) != d.family.end();
		const bool isTheUnique = unique && d.unique != nullptr && uniqueName == d.unique;
		if (!inFamily && !isTheUnique) continue;
		const int killsBefore = s.a;
		const int missesBefore = s.c;
		if (d.kills > 0 && s.a < d.kills) s.a++;
		bool found = false;
		if (d.items > 0 && s.b < d.items) {
			found = isTheUnique || d.itemPerKill;
			if (!found) {
				// Chance qui monte (§1.3) : 16 %, 32 %, 48 %... jamais plus de 7 monstres sans objet.
				const int chance = std::min(100, (s.c + 1) * d.chanceStep);
				found = static_cast<int>(Tirage(100)) < chance;
				s.c = found ? 0 : s.c + 1;
			}
			if (found) s.b++;
		}
		if (s.a == killsBefore && !found && s.c == missesBefore) continue;
		Ecrire(d, s); // un essai manque s'ecrit aussi : la chance monte d'un monstre a l'autre (§1.3)
		RetroCoreLogInfo(fmt::format("Quests: {} {} killed ({}{}), {}/{} kills, {}/{} items, {} miss(es).", d.code, monster.name(), static_cast<int>(type),
		    isTheUnique ? ", the unique" : "", s.a, d.kills, s.b, d.items, s.c));
		if (Complete(d, s)) {
			InitDiabloMsg(Tf("complete", T(std::string(d.id) + ".title"), NomDe(d.giver)));
		} else if (found) {
			InitDiabloMsg(Tf("found", T(std::string(d.id) + ".item"), s.b, d.items), 2000);
		} else if (!IsDiabloMsgAvailable() && quetes::TexteTousExiste(std::string(d.id) + ".unit")) {
			InitDiabloMsg(Tf("kills", T(std::string(d.id) + ".unit"), s.a, d.kills), 1500);
		}
	}
}

void RetroQuetesUpdate()
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	BrancherRecolte(); // L2, B4
	RetroRecolteUpdate();
	// HAV-TRE-02 : la quete native de Lazarus finie dans la partie du havre (au cas ou sa mort serait passee ailleurs).
	if (Quests[Q_BETRAYER]._qactive == QUEST_DONE && RetroHavenStateValue("lazarus") != "tue") {
		RetroHavenSetState("lazarus", "tue");
		RetroCoreLogInfo("Quests: Lazarus quest done (HAV-TRE-02).");
	}
	SuivrePieceDuJour();
	// Un nouveau jour de jeu : la piece du jour de Wirt change (hors boutique).
	static int lastDay = -1;
	static uint32_t lastCheck = 0;
	const uint32_t now = SDL_GetTicks();
	if (now - lastCheck < 5000) return;
	lastCheck = now;
	const int today = Aujourdhui(true);
	if (today >= 0 && lastDay != today && stextflag == TalkID::None && leveltype == DTYPE_TOWN) {
		lastDay = today;
		if (const Def *d = Trouver("wrt03"); d != nullptr && Lire(*d).e >= 2) AppliquerEtal(*d);
	}
}

void RetroQuetesStoresReady()
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	Piece.day = -1;
	for (const Def &d : quetes::Toutes())
		if (d.etal != Etal::Aucun && Lire(d).e >= 2) AppliquerEtal(d);
}

std::vector<RetroQuetesJournalLine> RetroQuetesJournal()
{
	std::vector<RetroQuetesJournalLine> out;
	if (!RetroHavenActive()) return out;
	for (const Def &d : quetes::Toutes()) {
		const Etat s = Lire(d);
		if (s.e == 0) continue;
		RetroQuetesJournalLine line;
		line.title = T(std::string(d.id) + ".title");
		line.kind = d.kind;
		const std::string id = d.id;
		if (s.e >= 2) {
			line.objective = T(id + ".done");
			line.done = true;
		} else if (Complete(d, s)) {
			line.objective = T(id + ".ret");
			line.toReturn = true;
		} else {
			switch (d.type) {
			case Type::Chasse: line.objective = d.kills > 0 ? Tf(id + ".go", s.a, s.b) : Tf(id + ".go", s.b); break;
			case Type::Objets: line.objective = Tf(id + ".go", NonIdentifies().size()); break;
			case Type::Recolte:
			case Type::Examen: line.objective = Tf(id + ".go", s.a); break;
			case Type::Livraison: {
				std::string left;
				for (size_t i = 0; i < d.recipients.size(); i++)
					if (Present(d.recipients[i]) && (s.b & (1 << i)) == 0) left += std::string(left.empty() ? "" : ", ") + NomDe(d.recipients[i]);
				line.objective = Tf(id + ".go", Servis(d, s), Destinataires(d), left);
				break;
			}
			}
		}
		// (11/12) Fiche du journal facon WoW et suivi a l'ecran : les memes compteurs que l'objectif ci-dessus, en morceaux.
		line.id = id;
		line.giver = d.giver;
		line.giverName = NomDe(d.giver);
		line.story = T(id + ".take");
		if (d.service != Service::Aucun || d.etal != Etal::Aucun) line.after = T(id + ".done");
		line.gold = d.gold;
		line.xp = d.xp;
		if (d.rewardItem != nullptr) {
			const std::string name(_(d.rewardItem));
			line.rewardItem = d.rewardCount > 1 ? std::to_string(d.rewardCount) + " x " + name : name;
		}
		line.daily = d.journaliere || d.hebdomadaire;
		const bool finished = s.e >= 2;
		auto objective = [&](const std::string &text, int have, int need) {
			RetroQuetesObjective o;
			o.text = text;
			o.need = need;
			o.have = std::clamp(have, 0, std::max(need, have));
			o.done = finished || (need > 0 && have >= need);
			line.objectives.push_back(std::move(o));
		};
		const auto unit = [&](const char *suffix) { return quetes::TexteTousExiste(id + suffix) ? T(id + suffix) : std::string(); };
		switch (d.type) {
		case Type::Chasse:
			if (d.kills > 0) objective(unit(".unit"), s.a, d.kills);
			if (d.items > 0) objective(unit(".item"), s.b, d.items);
			line.progress = d.items > 0 ? std::to_string(std::min(s.b, d.items)) + "/" + std::to_string(d.items) : std::to_string(std::min(s.a, d.kills)) + "/" + std::to_string(d.kills);
			if (d.kills > 0 && d.items > 0) line.progress = std::to_string(std::min(s.a, d.kills)) + "/" + std::to_string(d.kills) + " " + line.progress;
			break;
		case Type::Livraison: {
			std::string left;
			for (size_t i = 0; i < d.recipients.size(); i++) {
				if (!Present(d.recipients[i])) continue;
				const bool served = (s.b & (1 << i)) != 0;
				objective(NomDe(d.recipients[i]), served ? 1 : 0, 1);
				if (!served && left.empty()) left = NomDe(d.recipients[i]);
			}
			line.progress = (left.empty() ? std::string() : left + " ") + std::to_string(Servis(d, s)) + "/" + std::to_string(Destinataires(d));
			break;
		}
		case Type::Objets: {
			const int have = static_cast<int>(NonIdentifies().size());
			objective(unit(".item"), have, d.items);
			line.progress = std::to_string(std::min(have, d.items)) + "/" + std::to_string(d.items);
			break;
		}
		case Type::Recolte:
		case Type::Examen:
			objective(quetes::TexteTousExiste(id + ".item") ? T(id + ".item") : unit(".nom"), s.a, d.items);
			line.progress = std::to_string(std::min(s.a, d.items)) + "/" + std::to_string(d.items);
			break;
		}
		out.push_back(std::move(line));
	}
	return out;
}

int RetroQuetesActivesMax()
{
	return ActivesMax;
}

} // namespace devilution
