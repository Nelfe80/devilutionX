// NelfePlay (11/12) : la taverne V2 du havre. Voir retro_taverne.h et docs/NELFEPLAY.md (« Taverne V2 »).
#include "platform/libretro/retro_taverne.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>

#include <SDL.h>
#include <fmt/format.h>

#include "diablo_msg.hpp"
#include "engine/render/clx_render.hpp"
#include "engine/surface.hpp"
#include "objects.h"
#include "platform/libretro/retro_json.hpp"
#include "utils/language.h"
#include "platform/libretro/retro_frontend.h"

namespace devilution {

namespace {

using haven_json::JsonValue;
using haven_json::NumberOr;
using haven_json::TextOr;

// Un calque pose sur un meuble (meme canevas et meme ancre que lui, decalage de dessin en pixels).
struct Layer {
	std::string on;              // id du meuble porteur
	Displacement offset { 0, 0 };
	std::string sprite;          // chemin de l'asset sans ".cel"
	int width = 96;
	int frames = 1;
	int fps = 8;
	std::optional<ClxSpriteList> clx;
	int host = -1;               // index de l'objet porteur, a l'entree dans la salle
	Point at { -1, -1 };         // (12/12) ou une CASE : calque pose sur la case (le comptoir peint), sans meuble porteur
	bool ok() const { return clx.has_value() && (host >= 0 || at.x >= 0); }
};
// Le service d'une place : assiette, chope pleine, chope vide (chacun absent si "").
struct Service {
	Layer plate, mug, mugEmpty;
};
struct TableCfg {
	std::string id;
	std::string channel; // "table", "bar", "friends"
	int visible = 0;     // places visibles (0 : toutes)
	bool ordered = false;
	bool stand = false;  // (12/12) places debout au comptoir : la chope du heros local vient du barman (retro_comptoir.cpp)
	std::vector<Service> service; // par place (index = place - 1)
	std::vector<Layer> free;      // par place : la place libre qui invite
	std::vector<Displacement> seatOffsets; // par place : decalage de dessin du tabouret ecarte et de qui s'y assied
};
struct Zone {
	std::string id;
	std::vector<Point> tiles;
};
struct Swap {
	std::string furniture;
	Layer look; // la variante (degagee) ; "on" = le meuble
	std::optional<ClxSpriteList> original;
	int originalWidth = 96;
	uint32_t originalFrames = 1;
};
struct Config {
	bool any = false;
	bool walkthrough = false;
	std::vector<TableCfg> tables;
	std::vector<Zone> zones;
	std::vector<Swap> swaps;
	std::vector<Layer> dress; // petits objets toujours poses sur un meuble (12/12)
};
std::vector<Config> Configs;

// Etat d'une place pendant la visite.
struct SeatRun {
	bool occupied = false;
	uint32_t since = 0;
	bool served = false;
	bool viaServer = false; // un serveur anime a pris la commande (RetroTaverneServeurPrend)
	uint32_t servedAt = 0;
	bool emptyMug = false;
	uint32_t nextRound = 0;
	uint32_t leftAt = 0;
};
int Current = -1; // interieur charge (index de InteriorDefs), -1 : aucun
std::vector<std::vector<SeatRun>> Runs;
std::vector<const Layer *> Visible;
std::string VirtualTable;
Point VirtualCenter { -1, -1 };
bool LastModerator = false;
// Controle : meubles nommes jamais dessines (DrawObject n'est pas passe sur eux) apres 5 s de visite, dits une fois.
std::vector<std::pair<std::string, int>> Named;
std::array<uint32_t, MAXOBJECTS> Draws {};
uint32_t EnteredAt = 0;
bool DrawsChecked = false;
bool LastAtBar = false;
std::string MyKind; // canal du heros local (RetroTaverneHeroChannelKind)

// Minuterie du service en attendant les gestes de Gillian (11/12) : la serveuse « vient » en 3 s, la chope se vide en
// 150 s, une nouvelle tournee 30 a 90 s plus tard ; la table se debarrasse 6 s apres le depart.
constexpr uint32_t ServeDelayMs = 3000;
constexpr uint32_t DrinkMs = 150000;
constexpr uint32_t ClearDelayMs = 6000;

Config *Here()
{
	return Current >= 0 && Current < static_cast<int>(Configs.size()) && Configs[Current].any ? &Configs[Current] : nullptr;
}

const TableCfg *TableOf(const std::string &id)
{
	const Config *c = Here();
	if (c == nullptr) return nullptr;
	for (const TableCfg &t : c->tables)
		if (t.id == id) return &t;
	return nullptr;
}

Displacement OffsetOf(const JsonValue *o)
{
	if (o == nullptr || o->kind != JsonValue::Array || o->items.size() < 2 || o->items[0].kind != JsonValue::Number
	    || o->items[1].kind != JsonValue::Number)
		return { 0, 0 };
	return { std::clamp(static_cast<int>(std::lround(o->items[0].number)), -128, 128),
		std::clamp(static_cast<int>(std::lround(o->items[1].number)), -128, 128) };
}

Layer LayerOf(const JsonValue &item, const char *spriteKey, const std::string &on, Displacement offset)
{
	Layer l;
	l.on = on;
	l.offset = offset;
	l.sprite = TextOr(item, spriteKey);
	l.width = std::clamp(NumberOr(item, "width", 96), 64, 256);
	l.frames = std::clamp(NumberOr(item, "frames", 1), 1, 16);
	l.fps = std::clamp(NumberOr(item, "fps", 8), 1, 30);
	return l;
}

bool JsonPoint(const JsonValue &v, Point &out)
{
	if (v.kind != JsonValue::Array || v.items.size() < 2 || v.items[0].kind != JsonValue::Number || v.items[1].kind != JsonValue::Number)
		return false;
	out = { static_cast<int>(std::lround(v.items[0].number)), static_cast<int>(std::lround(v.items[1].number)) };
	return true;
}

template <typename F>
void EachLayer(Config &c, F &&f)
{
	for (TableCfg &t : c.tables) {
		for (Service &s : t.service) {
			f(s.plate);
			f(s.mug);
			f(s.mugEmpty);
		}
		for (Layer &l : t.free) f(l);
	}
	for (Swap &s : c.swaps) f(s.look);
	for (Layer &l : c.dress) f(l);
}

uint32_t Hash(const std::string &text, uint32_t salt)
{
	uint32_t h = 2166136261U ^ salt;
	for (const char ch : text) h = (h ^ static_cast<uint8_t>(ch)) * 16777619U;
	return h;
}

} // namespace

void RetroTaverneParse(size_t interior, const JsonValue &root)
{
	if (Configs.size() <= interior) Configs.resize(interior + 1);
	Config c;
	if (const JsonValue *tables = root.Get("tables"); tables != nullptr && tables->kind == JsonValue::Array) {
		for (const JsonValue &item : tables->items) {
			if (item.kind != JsonValue::Object) continue;
			TableCfg t;
			t.id = TextOr(item, "id");
			t.channel = TextOr(item, "channel");
			if (t.id.empty() || t.channel.empty()) continue; // table d'une ancienne disposition : regles d'avant
			if (t.channel != "table" && t.channel != "bar" && t.channel != "friends") continue;
			t.visible = std::clamp(NumberOr(item, "visible", 0), 0, 8);
			t.ordered = TextOr(item, "fill") == "order" || t.channel == "friends";
			if (const JsonValue *stand = item.Get("stand"); stand != nullptr && stand->kind == JsonValue::Bool) t.stand = stand->boolean;
			if (const JsonValue *service = item.Get("service"); service != nullptr && service->kind == JsonValue::Array) {
				for (const JsonValue &s : service->items) {
					Service sv;
					if (s.kind == JsonValue::Object) {
						const std::string on = TextOr(s, "on");
						const Displacement off = OffsetOf(s.Get("offset"));
						sv.plate = LayerOf(s, "plate", on, off);
						sv.mug = LayerOf(s, "mug", on, off);
						sv.mugEmpty = LayerOf(s, "mug_empty", on, off);
						// "at": [x, y] (12/12) : calques poses sur une case (le comptoir peint devant une place debout).
						if (const JsonValue *at = s.Get("at"); at != nullptr && on.empty())
							if (Point tile; JsonPoint(*at, tile)) sv.plate.at = sv.mug.at = sv.mugEmpty.at = tile;
					}
					t.service.push_back(std::move(sv));
				}
			}
			if (const JsonValue *free = item.Get("free"); free != nullptr && free->kind == JsonValue::Array) {
				for (const JsonValue &s : free->items)
					t.free.push_back(s.kind == JsonValue::Object ? LayerOf(s, "sprite", TextOr(s, "on"), OffsetOf(s.Get("offset"))) : Layer {});
			}
			if (const JsonValue *offsets = item.Get("seat_offsets"); offsets != nullptr && offsets->kind == JsonValue::Array)
				for (const JsonValue &o : offsets->items) t.seatOffsets.push_back(OffsetOf(&o));
			c.tables.push_back(std::move(t));
		}
	}
	if (const JsonValue *tavern = root.Get("tavern"); tavern != nullptr && tavern->kind == JsonValue::Object) {
		if (const JsonValue *w = tavern->Get("folk_walkthrough"); w != nullptr && w->kind == JsonValue::Bool) c.walkthrough = w->boolean;
		if (const JsonValue *zones = tavern->Get("zones"); zones != nullptr && zones->kind == JsonValue::Array) {
			for (const JsonValue &z : zones->items) {
				if (z.kind != JsonValue::Object) continue;
				Zone zone;
				zone.id = TextOr(z, "id");
				if (const JsonValue *tiles = z.Get("tiles"); tiles != nullptr && tiles->kind == JsonValue::Array)
					for (const JsonValue &p : tiles->items)
						if (Point at; JsonPoint(p, at)) zone.tiles.push_back(at);
				// "rect": [x0, y0, x1, y1] (bornes comprises)
				if (const JsonValue *r = z.Get("rect"); r != nullptr && r->kind == JsonValue::Array && r->items.size() == 4) {
					Point a, b;
					if (JsonPoint(*r, a)) {
						JsonValue tail;
						tail.kind = JsonValue::Array;
						tail.items = { r->items[2], r->items[3] };
						if (JsonPoint(tail, b))
							for (int x = std::min(a.x, b.x); x <= std::max(a.x, b.x); x++)
								for (int y = std::min(a.y, b.y); y <= std::max(a.y, b.y); y++) zone.tiles.push_back({ x, y });
					}
				}
				if (!zone.id.empty() && !zone.tiles.empty()) c.zones.push_back(std::move(zone));
			}
		}
		if (const JsonValue *swaps = tavern->Get("swap"); swaps != nullptr && swaps->kind == JsonValue::Array) {
			for (const JsonValue &s : swaps->items) {
				if (s.kind != JsonValue::Object) continue;
				Swap sw;
				sw.furniture = TextOr(s, "furniture");
				sw.look = LayerOf(s, "sprite", sw.furniture, { 0, 0 });
				if (!sw.furniture.empty() && !sw.look.sprite.empty()) c.swaps.push_back(std::move(sw));
			}
		}
		if (const JsonValue *dress = tavern->Get("dress"); dress != nullptr && dress->kind == JsonValue::Array) {
			for (const JsonValue &d : dress->items) {
				if (d.kind != JsonValue::Object) continue;
				Layer l = LayerOf(d, "sprite", TextOr(d, "on"), OffsetOf(d.Get("offset")));
				if (!l.on.empty() && !l.sprite.empty()) c.dress.push_back(std::move(l));
			}
		}
	}
	c.any = !c.tables.empty() || c.walkthrough || !c.zones.empty() || !c.swaps.empty() || !c.dress.empty();
	Configs[interior] = std::move(c);
}

void RetroTaverneForget()
{
	Configs.clear();
	RetroTaverneLevelReset();
}

void RetroTaverneLevelReset()
{
	Current = -1;
	Runs.clear();
	Visible.clear();
	VirtualTable.clear();
	LastModerator = false;
	LastAtBar = false;
	MyKind.clear();
	for (Config &c : Configs)
		EachLayer(c, [](Layer &l) { l.clx.reset(); l.host = -1; });
}

void RetroTaverneEnter(size_t interior, const std::vector<std::pair<std::string, int>> &furnitureObjects, const RetroTaverneLoader &load)
{
	RetroTaverneLevelReset();
	if (interior >= Configs.size() || !Configs[interior].any) return;
	Current = static_cast<int>(interior);
	Config &c = Configs[interior];
	int loaded = 0, missing = 0;
	EachLayer(c, [&](Layer &l) {
		if (l.sprite.empty() || (l.on.empty() && l.at.x < 0)) return;
		if (l.at.x >= 0) { // pose sur une case : aucun meuble porteur
			l.clx = load(l.sprite, l.width);
			if (l.clx) loaded++;
			else missing++;
			return;
		}
		for (const auto &[id, index] : furnitureObjects)
			if (id == l.on) l.host = index;
		if (l.host < 0) {
			missing++;
			return;
		}
		l.clx = load(l.sprite, l.width);
		if (l.clx) loaded++;
		else missing++;
	});
	for (Swap &s : c.swaps) {
		if (s.look.host < 0) continue;
		Object &o = Objects[s.look.host];
		if (o._oAnimData) s.original = ClxSpriteList(*o._oAnimData);
		s.originalWidth = o._oAnimWidth;
		s.originalFrames = o._oAnimLen;
	}
	Named = furnitureObjects;
	Draws.fill(0);
	EnteredAt = 0;
	DrawsChecked = false;
	Runs.assign(c.tables.size(), {});
	for (size_t t = 0; t < c.tables.size(); t++)
		Runs[t].assign(std::max<size_t>({ c.tables[t].service.size(), c.tables[t].free.size(), 8 }), {});
	RetroCoreLogInfo(fmt::format("Haven: tavern v2: {} tables, {} layers loaded, {} refused, {} zones, {} dressings, folk walk-through {}.",
	    c.tables.size(), loaded, missing, c.zones.size(), c.dress.size(), c.walkthrough ? "on" : "off"));
}

bool RetroTaverneServeurPrend(const std::string & /*table*/, int /*seat*/)
{
	// Point d'appel : aucun serveur anime tant que les gestes de Gillian (pick_tray, serve_walk, serve) ne sont pas livres.
	return false;
}

void RetroTaverneServed(const std::string &table, int seat)
{
	const Config *c = Here();
	if (c == nullptr) return;
	for (size_t t = 0; t < c->tables.size(); t++) {
		if (c->tables[t].id != table || seat < 1 || seat > static_cast<int>(Runs[t].size())) continue;
		SeatRun &r = Runs[t][seat - 1];
		r.served = true;
		r.emptyMug = false;
		r.servedAt = std::max<uint32_t>(1, static_cast<uint32_t>(SDL_GetTicks()));
	}
}

void RetroTaverneDegager(const std::string &furniture, bool degagee)
{
	Config *c = Here();
	if (c == nullptr) return;
	for (Swap &s : c->swaps) {
		if (s.furniture != furniture || !s.look.ok()) continue;
		Object &o = Objects[s.look.host];
		if (degagee) {
			o._oAnimData.emplace(*s.look.clx);
			o._oAnimWidth = static_cast<uint16_t>(s.look.width);
			o._oAnimLen = std::min<uint32_t>(static_cast<uint32_t>(s.look.frames), s.look.clx->numSprites());
		} else if (s.original) {
			o._oAnimData.emplace(*s.original);
			o._oAnimWidth = static_cast<uint16_t>(s.originalWidth);
			o._oAnimLen = s.originalFrames;
		}
		o._oAnimFrame = 1;
		o._oAnimFlag = o._oAnimLen > 1 ? 1 : 0;
		RetroCoreLogInfo(fmt::format("Haven: tavern v2: {} {}.", furniture, degagee ? "cleared for the dance" : "set again"));
	}
}

void RetroTaverneUpdate(uint32_t now, const std::vector<RetroTaverneSitter> &sitters, bool moderatorHere, const std::string &moderatorName)
{
	Visible.clear();
	MyKind.clear();
	const Config *c = Here();
	if (c == nullptr) return;
	if (EnteredAt == 0) EnteredAt = std::max<uint32_t>(1, now);
	if (!DrawsChecked && now - EnteredAt >= 5000) {
		DrawsChecked = true;
		std::string never;
		for (const auto &[id, index] : Named)
			if (index >= 0 && index < MAXOBJECTS && Draws[static_cast<size_t>(index)] == 0) never += (never.empty() ? "" : ", ") + id;
		RetroCoreLogInfo(never.empty() ? std::string("Haven: tavern v2: every named furniture drawn.")
		                               : "Haven: tavern v2: furniture never drawn: " + never + ".");
	}
	// Les meubles garnis : toujours la.
	for (const Layer &l : c->dress)
		if (l.ok()) Visible.push_back(&l);
	bool atBar = false;
	for (const RetroTaverneSitter &p : sitters)
		if (p.mine && p.seated)
			if (const TableCfg *t = TableOf(p.table); t != nullptr) MyKind = t->channel;
	if (MyKind.empty() && !VirtualTable.empty())
		if (const TableCfg *t = TableOf(VirtualTable); t != nullptr) MyKind = t->channel;
	for (size_t t = 0; t < c->tables.size(); t++) {
		const TableCfg &table = c->tables[t];
		std::vector<SeatRun> &runs = Runs[t];
		int seatedCount = 0;
		for (size_t s = 0; s < runs.size(); s++) {
			SeatRun &r = runs[s];
			bool occupied = false, mine = false;
			for (const RetroTaverneSitter &p : sitters)
				if (p.seated && p.table == table.id && p.seat == static_cast<int>(s) + 1) {
					occupied = true;
					mine = mine || p.mine;
				}
			if (occupied) seatedCount++;
			if (occupied && !r.occupied) {
				r = SeatRun {};
				r.occupied = true;
				r.since = std::max<uint32_t>(1, now);
				// Comptoir (12/12) : le heros local est servi par le barman (RetroTaverneServed a la pose de la chope) ;
				// un fantome au comptoir l'est par la minuterie, comme aux tables.
				r.viaServer = (table.stand && mine) || RetroTaverneServeurPrend(table.id, static_cast<int>(s) + 1);
			} else if (!occupied && r.occupied) {
				r.occupied = false;
				r.leftAt = std::max<uint32_t>(1, now);
				// La chope du comptoir disparait quand on s'en va (demande du user, 12/12).
				if (table.stand && r.served) {
					r.served = false;
					RetroCoreLogInfo(fmt::format("Haven: tavern v2: cleared {} {} (left the counter).", table.id, s + 1));
				}
			}
			// Minuterie : servi, chope bue, nouvelle tournee ; debarrasse apres le depart.
			if (r.occupied && !r.served && !r.viaServer && now - r.since >= ServeDelayMs) {
				r.served = true;
				r.servedAt = now;
				RetroCoreLogInfo(fmt::format("Haven: tavern v2: served {} {}.", table.id, s + 1));
			}
			if (r.occupied && r.served && !r.emptyMug && now - r.servedAt >= DrinkMs) {
				r.emptyMug = true;
				r.nextRound = now + 30000 + Hash(table.id, static_cast<uint32_t>(s) ^ (now / 1000)) % 60000;
			}
			if (r.occupied && r.served && r.emptyMug && static_cast<int32_t>(now - r.nextRound) >= 0) {
				r.emptyMug = false;
				r.servedAt = now;
			}
			if (!r.occupied && r.served && now - r.leftAt >= ClearDelayMs) {
				r.served = false;
				RetroCoreLogInfo(fmt::format("Haven: tavern v2: cleared {} {}.", table.id, s + 1));
			}
			if (r.served && s < table.service.size()) {
				const Service &sv = table.service[s];
				if (sv.plate.ok()) Visible.push_back(&sv.plate);
				const Layer &mug = r.emptyMug && sv.mugEmpty.ok() ? sv.mugEmpty : sv.mug;
				if (mug.ok()) Visible.push_back(&mug);
			}
		}
		// La place libre qui invite : a la prochaine place libre, tant que la table n'est pas pleine.
		const int visible = table.visible > 0 ? table.visible : static_cast<int>(table.free.size());
		int freeAt = 0;
		if (!table.free.empty() && seatedCount < visible) {
			for (int s = 0; s < visible && s < static_cast<int>(table.free.size()); s++) {
				bool occupied = false;
				for (const RetroTaverneSitter &p : sitters)
					if (p.table == table.id && p.seat == s + 1) occupied = true; // reservee ou prise
				if (occupied) continue;
				if (table.free[s].ok()) Visible.push_back(&table.free[s]);
				freeAt = s + 1;
				break;
			}
		}
		if (!table.free.empty()) {
			static std::unordered_map<std::string, int> lastFree;
			auto it = lastFree.find(table.id);
			if (it == lastFree.end() || it->second != freeAt) {
				lastFree[table.id] = freeAt;
				RetroCoreLogInfo(freeAt > 0 ? fmt::format("Haven: tavern v2: free place of {} at seat {}.", table.id, freeAt)
				                            : fmt::format("Haven: tavern v2: {} is full, no free place shown.", table.id));
			}
		}
		if (table.channel == "bar")
			for (const RetroTaverneSitter &p : sitters)
				if (p.mine && p.seated && p.table == table.id) atBar = true;
	}
	// Le moderateur present dans la salle entend le canal du bar sans s'asseoir : signale aux clients du bar.
	if (atBar && moderatorHere && (!LastModerator || !LastAtBar)) {
		InitDiabloMsg(fmt::format(fmt::runtime(_("A moderator is in the room and hears the bar: {:s}.")), moderatorName));
		RetroCoreLogInfo(fmt::format("Haven: tavern v2: moderator {} signalled to the bar.", moderatorName));
	}
	LastModerator = moderatorHere;
	LastAtBar = atBar;
}

void RetroTaverneDrawTile(const Surface &out, Point tile, Point targetBufferPosition)
{
	if (Visible.empty()) return;
	for (const Layer *l : Visible) {
		if (l->host >= 0 || l->at != tile) continue;
		const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(l->frames), l->clx->numSprites());
		const uint32_t frame = count > 1 ? (SDL_GetTicks() * static_cast<uint32_t>(l->fps) / 1000) % count : 0;
		// Meme regle d'appui qu'un objet : (w/2, h-16) du canevas = centre de la case, puis "offset".
		ClxDrawLight(out, targetBufferPosition + Displacement { -(l->width - 64) / 2, 0 } + l->offset, (*l->clx)[frame]);
	}
}

void RetroTaverneDrawLayers(const Surface &out, const Object &object, Point screenPosition)
{
	const ptrdiff_t index = &object - &Objects[0];
	if (index < 0 || index >= MAXOBJECTS) return;
	Draws[static_cast<size_t>(index)]++;
	if (Visible.empty()) return;
	for (const Layer *l : Visible) {
		if (l->host != index || l->host < 0) continue;
		const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(l->frames), l->clx->numSprites());
		const uint32_t frame = count > 1 ? (SDL_GetTicks() * static_cast<uint32_t>(l->fps) / 1000) % count : 0;
		const ClxSprite sprite = (*l->clx)[frame];
		const Point at = screenPosition + Displacement { (object._oAnimWidth - l->width) / 2, 0 } + l->offset;
		if (object.applyLighting) ClxDrawLight(out, at, sprite);
		else ClxDraw(out, at, sprite);
	}
}

bool RetroTaverneFolkWalkthrough()
{
	const Config *c = Here();
	return c != nullptr && c->walkthrough;
}

bool RetroTaverneActive()
{
	return Here() != nullptr;
}

Displacement RetroTaverneSeatOffset(const std::string &table, int seat)
{
	const TableCfg *t = TableOf(table);
	if (t == nullptr || seat < 1 || seat > static_cast<int>(t->seatOffsets.size())) return { 0, 0 };
	return t->seatOffsets[static_cast<size_t>(seat - 1)];
}

RetroTaverneSeatChoice RetroTaverneChooseSeat(const std::string &table, int seats, const std::function<bool(int)> &taken, bool friendSeated,
    bool anyoneSeated)
{
	const TableCfg *t = TableOf(table);
	if (t == nullptr || seats <= 0) return {};
	const int visible = t->visible > 0 ? std::min(t->visible, seats) : seats;
	int firstFree = 0;
	for (int s = 1; s <= visible && firstFree == 0; s++)
		if (!taken(s)) firstFree = s;
	if (t->channel == "friends") {
		// Table des amis : libre tant que personne n'y est ; ensuite, les amis de ses convives seulement ; pleine, un ami
		// la rejoint en virtuel (son canal ecrit et vocal, sans place).
		if (anyoneSeated && !friendSeated) return { RetroTaverneSeatChoice::FriendsOnly, 0 };
		if (firstFree == 0) return { friendSeated ? RetroTaverneSeatChoice::Virtual : RetroTaverneSeatChoice::Full, 0 };
		return { RetroTaverneSeatChoice::Seat, firstFree };
	}
	if (!t->ordered) return {};
	if (firstFree == 0) return { RetroTaverneSeatChoice::Full, 0 };
	return { RetroTaverneSeatChoice::Seat, firstFree };
}

std::string RetroTaverneChannel(const std::string &table)
{
	const TableCfg *t = TableOf(table);
	return t != nullptr ? t->channel : std::string();
}

std::string RetroTaverneHeroChannelKind()
{
	return MyKind;
}

const std::string &RetroTaverneVirtualTable()
{
	return VirtualTable;
}

void RetroTaverneJoinVirtual(const std::string &table, Point center)
{
	VirtualTable = table;
	VirtualCenter = center;
	RetroCoreLogInfo(fmt::format("Haven: tavern v2: joined {} (virtual seat).", table));
}

void RetroTaverneLeaveVirtual()
{
	if (VirtualTable.empty()) return;
	RetroCoreLogInfo(fmt::format("Haven: tavern v2: left {} (virtual seat).", VirtualTable));
	VirtualTable.clear();
}

void RetroTaverneHeroMoved(Point hero)
{
	if (VirtualTable.empty() || VirtualCenter.x < 0) return;
	if (std::max(std::abs(hero.x - VirtualCenter.x), std::abs(hero.y - VirtualCenter.y)) > 3) {
		RetroTaverneLeaveVirtual();
		InitDiabloMsg(_("You leave the friends' table."));
	}
}

std::string RetroTaverneZone(Point tile)
{
	const Config *c = Here();
	if (c == nullptr || c->zones.empty()) return {};
	for (const Zone &z : c->zones)
		if (std::find(z.tiles.begin(), z.tiles.end(), tile) != z.tiles.end()) return z.id;
	return "hall";
}

std::string RetroTaverneMeJson(const std::string &place, const std::string &seatTable, bool seated, Point hero)
{
	if (Here() == nullptr) return {};
	std::string json;
	auto channel = [&](const std::string &table, bool isVirtual) {
		const std::string kind = RetroTaverneChannel(table);
		if (kind.empty()) return;
		json += ",\"channel\":\"" + place + "." + table + "\",\"channel_kind\":\"" + kind + "\"";
		if (isVirtual) json += ",\"virtual\":true";
	};
	if (!seatTable.empty() && seated) channel(seatTable, false);
	else if (!VirtualTable.empty()) channel(VirtualTable, true);
	if (const std::string zone = RetroTaverneZone(hero); !zone.empty()) json += ",\"zone\":\"" + zone + "\"";
	return json;
}

} // namespace devilution
