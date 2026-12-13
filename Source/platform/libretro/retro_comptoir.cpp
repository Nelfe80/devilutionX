// NelfePlay (12/12) : le service du comptoir de la taverne. Voir retro_comptoir.h et docs/NELFEPLAY.md (« Comptoir »).
#include "platform/libretro/retro_comptoir.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include <SDL.h>

#include "DiabloUI/ui_flags.hpp"
#include "effects.h"
#include "engine.h"
#include "engine/assets.hpp"
#include "engine/load_file.hpp"
#include "engine/palette.h"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "platform/libretro/retro_anim_sociales.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/retro_taverne.h"
#include "platform/libretro/retro_village.h"
#include "utils/language.h"

namespace devilution {

namespace {

constexpr const char *LinesAsset = "nelfeplay\\havre_saluts.tsv";
// Qui peut servir, dans l'ordre : Ogden derriere le comptoir (son emploi du temps : 09:00 a 01:00), sinon Gillian qui
// passe dans la salle avec son plateau (11:30-14:30 et 17:30-00:30, toujours avec Ogden aujourd'hui) ; a 3 cases au plus
// du heros. Personne (la nuit, Ogden a l'etage) : pas de service, le heros reste au comptoir.
struct Server {
	const char *id;
	const char *fill; // geste « remplir » avant de tendre (nullptr : aucun)
	const char *hand; // geste « tendre »
};
constexpr std::array<Server, 2> Servers { { { "ogden", "fill_mug", "hand_item" }, { "gillian", nullptr, "hand_item" } } };
constexpr int ServerReach = 3;
constexpr uint32_t WaitBeforeMs = 600;   // le heros s'est arrete a sa place : le barman le remarque
constexpr uint32_t GestureMissingMs = 900; // feuille absente : le temps d'un geste quand meme

struct Line {
	std::string key, npc;
	std::array<std::string, 3> text; // en, fr, es (colonnes en, fr, es du fichier)
};
std::vector<Line> Lines;
bool LinesRead = false;
std::vector<std::pair<std::string, std::string>> LastKey; // habitant -> derniere phrase dite

enum class Step : uint8_t { Off, Wait, Fill, Hand, After, Done };
struct State {
	Step step = Step::Off;
	std::string table;
	int seat = 0;
	Point hero, counter;
	uint32_t since = 0;
	std::string server;
	const Server *def = nullptr;
	uint32_t stepEnd = 0;
	uint32_t serveAt = 0;
	bool served = false;
} C;

struct Bubble {
	std::string npc;
	std::string text;
	uint32_t until = 0;
} B;

int LanguageIndex()
{
	static int cached = -1;
	if (cached < 0) {
		const std::string_view code = GetLanguageCode();
		cached = code.starts_with("fr") ? 1 : code.starts_with("es") ? 2 : 0;
	}
	return cached;
}

bool Passed(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }

// havre_saluts.tsv : cle, pnj, genre, voix_en, fr, en, es ; le comptoir lit le genre « d ».
void ReadLines()
{
	if (LinesRead) return;
	LinesRead = true;
	try {
		if (!FindAsset(LinesAsset).ok()) {
			RetroCoreLogInfo("Haven: counter: no havre_saluts.tsv, no line.");
			return;
		}
		size_t size = 0;
		auto data = LoadFileInMem<char>(LinesAsset, &size);
		const std::string all(data.get(), size);
		size_t start = 0;
		while (start < all.size()) {
			size_t end = all.find('\n', start);
			if (end == std::string::npos) end = all.size();
			std::string line = all.substr(start, end - start);
			start = end + 1;
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;
			std::vector<std::string> fields;
			size_t from = 0;
			while (true) {
				const size_t tab = line.find('\t', from);
				fields.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
				if (tab == std::string::npos) break;
				from = tab + 1;
			}
			if (fields.size() < 7 || fields[2] != "d") continue;
			Lines.push_back({ fields[0], fields[1], { fields[5], fields[4], fields[6] } });
		}
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Haven: counter: havre_saluts.tsv unreadable: ") + e.what());
	}
	RetroCoreLogInfo("Haven: counter: " + std::to_string(Lines.size()) + " lines.");
}

uint32_t Pick(uint32_t count)
{
	static uint32_t state = SDL_GetTicks() | 1U;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return count == 0 ? 0 : state % count;
}

// Une phrase de cet habitant, jamais deux fois de suite la meme ; bulle et voix.
void Say(const std::string &npc, Point at)
{
	ReadLines();
	std::string &last = [&]() -> std::string & {
		for (auto &[who, key] : LastKey)
			if (who == npc) return key;
		LastKey.emplace_back(npc, std::string());
		return LastKey.back().second;
	}();
	std::vector<const Line *> choice;
	for (const Line &line : Lines)
		if (line.npc == npc && line.key != last) choice.push_back(&line);
	if (choice.empty())
		for (const Line &line : Lines)
			if (line.npc == npc) choice.push_back(&line);
	if (choice.empty()) {
		RetroCoreLogInfo("Haven: counter: no line for " + npc + ".");
		return;
	}
	const Line &line = *choice[Pick(static_cast<uint32_t>(choice.size()))];
	last = line.key;
	const int language = LanguageIndex();
	B.npc = npc;
	B.text = line.text[static_cast<size_t>(language)].empty() ? line.text[0] : line.text[static_cast<size_t>(language)];
	B.until = SDL_GetTicks() + std::clamp<uint32_t>(2500 + 60 * static_cast<uint32_t>(B.text.size()), 4000, 7000);
	static constexpr std::array<const char *, 3> Codes { "en", "fr", "es" };
	SfxID voice = RetroStreamSfx("nelfeplay\\voices\\salut_" + line.key + "_" + Codes[static_cast<size_t>(language)] + ".wav");
	if (voice == SfxID::None) voice = RetroStreamSfx("nelfeplay\\voices\\salut_" + line.key + ".wav");
	// Un salut en cours n'est pas coupe : la phrase s'affiche sans voix.
	const bool busy = RetroStreamPlaying();
	if (voice != SfxID::None && !busy) PlaySfxLoc(voice, at, false);
	RetroCoreLogInfo("Haven: counter: " + npc + " says " + line.key + (voice == SfxID::None ? " (silent, no voice)." : busy ? " (silent, a voice is playing)." : " (voice)."));
}

void Stop(const char *why)
{
	if (C.step == Step::Off) return;
	if (!C.server.empty()) VillageAttend(C.server, {}, 0);
	if (!C.server.empty() && (C.step == Step::Fill || C.step == Step::Hand)) RetroAnimSocialeHabitantFin(C.server);
	RetroCoreLogInfo(std::string("Haven: counter: service ended (") + why + ").");
	C = State {};
	B = Bubble {};
}

// Celui qui sert, s'il est la : premier de Servers present dans le lieu a ServerReach cases du heros.
bool FindServer(const char *place, Point hero)
{
	const std::vector<VillageFolk> folk = VillageFolkIn(place);
	for (const Server &s : Servers) {
		for (const VillageFolk &f : folk) {
			if (f.id != s.id || std::max(std::abs(f.tile.x - hero.x), std::abs(f.tile.y - hero.y)) > ServerReach) continue;
			C.server = s.id;
			C.def = &s;
			return true;
		}
	}
	return false;
}

uint32_t Gesture(const char *name, uint32_t now)
{
	if (name == nullptr) return 0;
	const uint32_t ms = RetroAnimSocialeDureeHabitant(C.server, name);
	if (ms > 0 && RetroAnimSocialeHabitant(C.server, name, false)) {
		RetroCoreLogInfo("Haven: counter: " + C.server + " " + name + " (" + std::to_string(ms) + " ms).");
		return ms;
	}
	RetroCoreLogInfo("Haven: counter: " + C.server + " has no " + name + " gesture.");
	return GestureMissingMs;
}

} // namespace

void RetroComptoirUpdate(uint32_t now, const char *place, const RetroComptoirPlace &counter)
{
	if (!counter.at) {
		Stop("the hero left the counter");
		return;
	}
	if (C.step == Step::Off || C.table != counter.table || C.seat != counter.seat) {
		Stop("another place");
		C.step = Step::Wait;
		C.table = counter.table;
		C.seat = counter.seat;
		C.hero = counter.hero;
		C.counter = counter.counter;
		C.since = now;
		RetroCoreLogInfo("Haven: counter: hero at " + counter.table + " " + std::to_string(counter.seat) + ", waiting for the server.");
	}
	switch (C.step) {
	case Step::Wait:
		if (!Passed(now, C.since + WaitBeforeMs) || !FindServer(place, C.hero)) return;
		VillageAttend(C.server, C.hero, 15000);
		RetroCoreLogInfo("Haven: counter: " + C.server + " turns to the hero.");
		if (C.def->fill != nullptr) {
			C.stepEnd = now + Gesture(C.def->fill, now);
			C.step = Step::Fill;
			return;
		}
		[[fallthrough]];
	case Step::Fill:
		if (C.step == Step::Fill && !Passed(now, C.stepEnd)) return;
		{
			const uint32_t ms = Gesture(C.def->hand, now);
			C.stepEnd = now + ms;
			C.serveAt = now + ms * 3 / 5; // la main au-dessus du comptoir
		}
		C.step = Step::Hand;
		return;
	case Step::Hand:
		if (!C.served && Passed(now, C.serveAt)) {
			C.served = true;
			RetroTaverneServed(C.table, C.seat);
			RetroCoreLogInfo("Haven: counter: mug set before " + C.table + " " + std::to_string(C.seat) + ".");
			std::vector<VillageFolk> folk = VillageFolkIn(place);
			Point from = C.counter;
			for (const VillageFolk &f : folk)
				if (f.id == C.server) from = f.tile;
			Say(C.server, from);
		}
		if (!Passed(now, C.stepEnd)) return;
		C.stepEnd = now + 1000;
		C.step = Step::After;
		return;
	case Step::After:
		if (!Passed(now, C.stepEnd)) return;
		VillageAttend(C.server, {}, 0); // rendu a sa journee
		C.step = Step::Done;
		RetroCoreLogInfo("Haven: counter: " + C.server + " goes back to his day.");
		return;
	case Step::Off:
	case Step::Done:
		return;
	}
}

void RetroComptoirDrawBubble(const Surface &out, bool zoomed)
{
	if (B.text.empty() || Passed(SDL_GetTicks(), B.until)) return;
	Point head;
	if (!VillageDrawnAt(B.npc, head)) return;
	if (zoomed) head = { head.x * 2, head.y * 2 };
	constexpr int MaxWidth = 150;
	const std::string wrapped = WordWrapString(B.text, MaxWidth, GameFont12, 1);
	int lines = 1, width = 0;
	size_t from = 0;
	while (true) {
		const size_t end = wrapped.find('\n', from);
		width = std::max(width, GetLineWidth(std::string_view(wrapped).substr(from, end == std::string::npos ? std::string::npos : end - from), GameFont12, 1));
		if (end == std::string::npos) break;
		lines++;
		from = end + 1;
	}
	const int w = width + 10, h = lines * 12 + 7;
	if (w + 4 > out.w() || h + 8 > out.h()) return;
	// Bornee a la vue, jamais sur le nom du lieu ni le plan (13/12, retro_havre_ui.cpp), pointe vers celui qui parle.
	const RetroHavenBubble place = RetroHavenUiPlaceBubble({ out.w(), out.h() }, head, w, h);
	const int x = place.at.x, y = place.at.y;
	DrawHalfTransparentRectTo(out, x, y, w, h);
	constexpr uint8_t Gold = PAL16_YELLOW + 10;
	DrawHorizontalLine(out, { x + 1, y }, w - 2, Gold);
	DrawHorizontalLine(out, { x + 1, y + h - 1 }, w - 2, Gold);
	DrawVerticalLine(out, { x, y + 1 }, h - 2, Gold);
	DrawVerticalLine(out, { x + w - 1, y + 1 }, h - 2, Gold);
	// La pointe vers celui qui parle (aucune si la bulle a du couvrir sa tete).
	const int tip = place.tipX;
	for (int d = 0; d < (place.tip ? 4 : 0); d++) {
		const int left = tip - 3 + d, width = 7 - 2 * d;
		DrawHorizontalLine(out, { left, y + h - 1 + d }, width, d == 0 ? static_cast<uint8_t>(0) : Gold);
		if (width > 2) DrawHorizontalLine(out, { left + 1, y + h - 1 + d }, width - 2, 0);
	}
	DrawString(out, wrapped, Rectangle { Point { x + 5, y + 4 }, Size { w - 10, h - 6 } },
	    { .flags = UiFlags::ColorWhite | UiFlags::Outlined, .lineHeight = 12 });
}

} // namespace devilution
