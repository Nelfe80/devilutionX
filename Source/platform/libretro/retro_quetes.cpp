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
#include "engine/backbuffer_state.hpp"
#include "engine/random.hpp"
#include "levels/gendung.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_quetes_def.h"
#include "platform/libretro/retro_village.h"

namespace devilution {
namespace {

using quetes::Def;
using quetes::Etal;
using quetes::Service;
using quetes::Type;

constexpr int ActivesMax = 12; // quetes du havre prises en meme temps (catalogue §11.3, comme WoW)

std::string T(std::string_view key)
{
	return std::string(quetes::Texte(key));
}

template <typename... Args>
std::string Tf(std::string_view key, Args &&...args)
{
	return fmt::format(fmt::runtime(quetes::Texte(key)), std::forward<Args>(args)...);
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
	return s;
}

void Ecrire(const Def &d, const Etat &s)
{
	RetroHavenSetState(Cle(d), fmt::format("{}.{}.{}.{}.{}", s.e, s.a, s.b, s.c, s.j));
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
	for (const Def &d : quetes::Lot1())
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
	if (d.gold > 0 && !OrTient(player, d.gold + (withItem ? MaxGold : 0))) return false;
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
	Ecrire(d, s);
	RetroCoreLogInfo(std::string("Quests: ") + d.code + " taken.");
	Dire(T(std::string(d.id) + ".take"), std::string(d.id) + "_prise");
}

void Attendre(const Def &d, const Etat &s)
{
	stextflag = TalkID::None;
	std::string text;
	switch (d.type) {
	case Type::Chasse: text = d.kills > 0 ? Tf(std::string(d.id) + ".wait", d.kills > 0 ? s.a : s.b, s.b) : Tf(std::string(d.id) + ".wait", s.b); break;
	case Type::Objets: text = Tf(std::string(d.id) + ".wait", NonIdentifies().size()); break;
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

void Rendre(const Def &d, Etat s)
{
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
	Ecrire(d, s);
	RetroCoreLogInfo(std::string("Quests: ") + d.code + " given back.");
	AppliquerEtal(d);
	Dire(T(std::string(d.id) + ".back"), std::string(d.id) + "_rendu");
}

} // namespace

// ---------------------------------------------------------------- interface (retro_quetes.h)
void RetroQuetesAppendTopics(const std::string &npc, std::vector<RetroFolkQuestLine> &lines)
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	const std::vector<Def> &defs = quetes::Lot1();
	const int level = MyPlayer->getCharacterLevel();
	for (size_t i = 0; i < defs.size(); i++) {
		const Def &d = defs[i];
		const Etat s = Lire(d);
		if (npc == d.giver) {
			const HavenQuestState state = EtatDuSujet(d, s);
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
	const std::vector<Def> &defs = quetes::Lot1();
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
	for (const Def &d : quetes::Lot1()) {
		if (d.type != Type::Chasse) continue;
		Etat s = Lire(d);
		if (s.e != 1 || Complete(d, s)) continue;
		const bool inFamily = std::find(d.family.begin(), d.family.end(), type) != d.family.end();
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
		} else if (!IsDiabloMsgAvailable() && quetes::TexteExiste(std::string(d.id) + ".unit")) {
			InitDiabloMsg(Tf("kills", T(std::string(d.id) + ".unit"), s.a, d.kills), 1500);
		}
	}
}

void RetroQuetesUpdate()
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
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
	for (const Def &d : quetes::Lot1())
		if (d.etal != Etal::Aucun && Lire(d).e >= 2) AppliquerEtal(d);
}

std::vector<RetroQuetesJournalLine> RetroQuetesJournal()
{
	std::vector<RetroQuetesJournalLine> out;
	if (!RetroHavenActive()) return out;
	for (const Def &d : quetes::Lot1()) {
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
			case Type::Livraison: {
				std::string left;
				for (size_t i = 0; i < d.recipients.size(); i++)
					if (Present(d.recipients[i]) && (s.b & (1 << i)) == 0) left += std::string(left.empty() ? "" : ", ") + NomDe(d.recipients[i]);
				line.objective = Tf(id + ".go", Servis(d, s), Destinataires(d), left);
				break;
			}
			}
		}
		out.push_back(std::move(line));
	}
	return out;
}

} // namespace devilution
