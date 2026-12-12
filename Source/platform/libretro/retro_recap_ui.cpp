// NelfePlay (12/12) : ecran de fin d'expedition et de fin de quete du havre (voir retro_recap_ui.h).
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_recap_ui.h"

#include <algorithm>
#include <climits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>

#include "DiabloUI/ui_flags.hpp"
#include "control.h"
#include "cursor.h"
#include "engine.h"
#include "engine/backbuffer_state.hpp"
#include "engine/load_cel.hpp"
#include "engine/palette.h"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/surface.hpp"
#include "gmenu.h"
#include "inv.h"
#include "itemdat.h"
#include "items.h"
#include "minitext.h"
#include "options.h"
#include "panels/ui_panels.hpp"
#include "player.h"
#include "playerdat.hpp"
#include "qol/stash.h"
#include "quests.h"
#include "stores.h"
#include "utils/format_int.hpp"
#include "utils/language.h"
#include "platform/libretro/retro_expedition.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/retro_village.h"

namespace devilution {

namespace {

// ---------------------------------------------------------------- textes (en, fr, es, de, it, pt_BR)
struct Text {
	const char *key;
	const char *en, *fr, *es, *de, *it, *pt;
};

constexpr Text Texts[] = {
	{ "title_expedition", "Expedition over", "Fin de l'expédition", "Fin de la expedición", "Expedition beendet", "Fine della spedizione", "Fim da expedição" },
	{ "title_quest", "Quest complete: {}", "Quête accomplie : {}", "Misión cumplida: {}", "Quest erfüllt: {}", "Missione compiuta: {}", "Missão cumprida: {}" },
	{ "title_quest_short", "Quest complete", "Quête accomplie", "Misión cumplida", "Quest erfüllt", "Missione compiuta", "Missão cumprida" },
	{ "sub_depth", "Level {} reached", "Étage {} atteint", "Nivel {} alcanzado", "Ebene {} erreicht", "Livello {} raggiunto", "Nível {} alcançado" },
	{ "sub_fell", "Fell on level {}", "Tombé à l'étage {}", "Caído en el nivel {}", "Auf Ebene {} gefallen", "Caduto al livello {}", "Caiu no nível {}" },
	{ "sub_kept", "nothing lost", "rien n'est perdu", "sin pérdidas", "nichts verloren", "nulla perso", "nada perdido" },
	{ "sub_quit", "Cut short", "Interrompue", "Interrumpida", "Abgebrochen", "Interrotta", "Interrompida" },
	{ "sub_group", "With the party", "En groupe", "En grupo", "In der Gruppe", "In gruppo", "Em grupo" },
	{ "sub_given_back", "Returned to {}", "Rendue à {}", "Entregada a {}", "Abgegeben bei {}", "Consegnata a {}", "Entregue a {}" },
	{ "sec_xp", "Experience", "Expérience", "Experiencia", "Erfahrung", "Esperienza", "Experiência" },
	{ "sec_gold", "Gold", "Or", "Oro", "Gold", "Oro", "Ouro" },
	{ "sec_items", "Items", "Objets", "Objetos", "Gegenstände", "Oggetti", "Itens" },
	{ "sec_monsters", "Monsters slain", "Monstres tués", "Monstruos abatidos", "Erschlagene Monster", "Mostri uccisi", "Monstros abatidos" },
	{ "sec_quests", "Quests", "Quêtes", "Misiones", "Quests", "Missioni", "Missões" },
	{ "sec_after", "From now on", "Désormais", "A partir de ahora", "Ab jetzt", "D'ora in poi", "A partir de agora" },
	{ "level", "Level {}", "Niveau {}", "Nivel {}", "Stufe {}", "Livello {}", "Nível {}" },
	{ "level_up", "Level {} (+{})", "Niveau {} (+{})", "Nivel {} (+{})", "Stufe {} (+{})", "Livello {} (+{})", "Nível {} (+{})" },
	{ "uniques", "Uniques:", "Uniques :", "Únicos:", "Einzigartige:", "Unici:", "Únicos:" },
	{ "kills_uniques", "{} incl. {} uniques", "{} dont {} uniques", "{} con {} únicos", "{} davon {} einzigartige", "{} di cui {} unici", "{} com {} únicos" },
	{ "none", "None", "Aucun", "Ninguno", "Keine", "Nessuno", "Nenhum" },
	{ "more_quests", "and {} more", "et {} de plus", "y {} más", "und {} weitere", "e altri {}", "e mais {}" },
	{ "q_done", "complete", "accomplie", "cumplida", "erfüllt", "compiuta", "cumprida" },
	{ "q_return", "to return", "à rendre", "entregar", "abgeben", "da consegnare", "entregar" },
	{ "q_active", "started", "commencée", "comenzada", "begonnen", "iniziata", "iniciada" },
	{ "q_reward", "Reward: {}", "Récompense : {}", "Recompensa: {}", "Belohnung: {}", "Ricompensa: {}", "Recompensa: {}" },
	{ "r_gold", "{} gold", "{} pièces d'or", "{} de oro", "{} Gold", "{} monete d'oro", "{} de ouro" },
	{ "r_xp", "{} experience", "{} d'expérience", "{} de experiencia", "{} Erfahrung", "{} di esperienza", "{} de experiência" },
	{ "lazarus", "Archbishop Lazarus", "L'archevêque Lazarus", "El arzobispo Lázaro", "Erzbischof Lazarus", "L'arcivescovo Lazarus", "O arcebispo Lázaro" },
	{ "fleshdoom", "Fleshdoom", "Fleshdoom", "Fleshdoom", "Fleshdoom", "Fleshdoom", "Fleshdoom" },
	{ "hint", "A: CLOSE", "A : FERMER", "A: CERRAR", "A: SCHLIESSEN", "A: CHIUDI", "A: FECHAR" },
	{ "hint_items", "D-PAD: ITEMS  A: CLOSE", "CROIX : OBJETS  A : FERMER", "CRUCETA: OBJETOS  A: CERRAR", "KREUZ: OBJEKTE  A: SCHLIESSEN",
	    "CROCE: OGGETTI  A: CHIUDI", "DIRECIONAL: ITENS  A: FECHAR" },
};

int Language()
{
	static int cached = -1;
	if (cached < 0) {
		const std::string_view code = GetLanguageCode();
		cached = code.starts_with("fr") ? 1 : code.starts_with("es") ? 2 : code.starts_with("de") ? 3 : code.starts_with("it") ? 4 : code.starts_with("pt") ? 5 : 0;
	}
	return cached;
}

std::string T(std::string_view key)
{
	for (const Text &text : Texts) {
		if (key != text.key) continue;
		switch (Language()) {
		case 1: return text.fr;
		case 2: return text.es;
		case 3: return text.de;
		case 4: return text.it;
		case 5: return text.pt;
		default: return text.en;
		}
	}
	return std::string(key);
}

bool Known(std::string_view key)
{
	return std::any_of(std::begin(Texts), std::end(Texts), [&](const Text &t) { return key == t.key; });
}

template <typename... Args>
std::string Tf(std::string_view key, Args &&...args)
{
	return fmt::format(fmt::runtime(T(key)), std::forward<Args>(args)...);
}

// ---------------------------------------------------------------- gabarit (celui du journal du havre, 12/12)
// Le panneau du journal natif (data\quest.cel, 320 x 352) ; la colonne de texte du journal : 257 pixels a partir de x 32 ;
// titre a y 28 (5 px d'air sous le cadre), aide finie a y 322 (6 px d'air au-dessus) ; intertitre de 22 pixels : titre en
// police 12 a +3, filet a +17, ligne suivante a +22 (regles de la branche fix/essai-1249g-9e, captures 211 et 212 du user).
constexpr int JX = 32, JTop = 28, JHeight = 294, JWidth = 257, HeaderH = 22;
constexpr int CX = JX + 4, CW = JWidth - 8; // contenu : comme la fiche du journal
constexpr int RowH = 13;                    // une ligne de police 12
constexpr int SmallPitch = 11;              // une ligne de petite police
constexpr uint8_t GoldDark = PAL16_YELLOW + 10;
constexpr uint8_t GoldLight = PAL16_YELLOW + 3;
// Bande d'objets : 8 cases de l'inventaire natif, deux cellules de haut (la grille du sac de data\inv\inv.cel, pas de 29).
constexpr int Slots = 8, CellPitch = 29, StripW = Slots * CellPitch, StripH = 2 * CellPitch;
constexpr int DiabloCursIds = 179; // images de objcurs.cel (InvItemWidth1 de cursor.cpp) : au-dela, Hellfire seulement

Point P(int x, int y)
{
	return GetPanelPosition(UiPanels::Quest, { x, y });
}

std::string Fit(const std::string &text, int width)
{
	if (GetLineWidth(text, GameFont12, 1) <= width) return text;
	std::string cut = text;
	while (!cut.empty()) {
		size_t end = cut.size() - 1;
		while (end > 0 && (static_cast<unsigned char>(cut[end]) & 0xC0) == 0x80) end--;
		cut.resize(end);
		while (!cut.empty() && cut.back() == ' ') cut.pop_back();
		if (GetLineWidth(cut + "..", GameFont12, 1) <= width) return cut + "..";
	}
	return cut;
}

// Petites capitales de la police 12 (le texte en minuscules), comme les lignes du journal.
std::string Small(std::string_view text)
{
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size(); i++) {
		const unsigned char c = static_cast<unsigned char>(text[i]);
		if (c >= 'A' && c <= 'Z') {
			out += static_cast<char>(c + 32);
		} else if ((c == 0xC3 || c == 0xC5) && i + 1 < text.size()) {
			const unsigned char d = static_cast<unsigned char>(text[i + 1]);
			out += static_cast<char>(c);
			if (c == 0xC3) out += static_cast<char>(d >= 0x80 && d <= 0x9E && d != 0x97 ? d + 0x20 : d);
			else out += static_cast<char>(d == 0x92 ? 0x93 : d);
			i++;
		} else {
			out += static_cast<char>(c);
		}
	}
	return out;
}

int Width(std::string_view text)
{
	return GetLineWidth(text, GameFont12, 1);
}

void Text12(const Surface &out, const std::string &text, Point at, int width, UiFlags flags)
{
	DrawString(out, text, Rectangle { at, Size { width, 12 } }, { .flags = flags, .spacing = 1 });
}

// Retour a la ligne par mots (premiere ligne plus courte : un libelle la precede) ; un mot plus long que la ligne est
// coupe la ou il tient (jamais rien de perdu).
std::vector<std::string> Wrap(const std::string &text, int firstWidth, int width)
{
	std::vector<std::string> lines;
	std::string line;
	size_t i = 0;
	while (i < text.size()) {
		size_t end = text.find(' ', i);
		if (end == std::string::npos) end = text.size();
		const std::string word = text.substr(i, end - i);
		const int room = lines.empty() ? firstWidth : width;
		const std::string tried = line.empty() ? word : line + " " + word;
		if (Width(tried) <= room || line.empty()) {
			line = tried;
		} else {
			lines.push_back(line);
			line = word;
		}
		i = end + 1;
	}
	if (!line.empty() || lines.empty()) lines.push_back(line);
	return lines;
}

// ---------------------------------------------------------------- couleurs des genres de quete (journal du havre)
uint8_t NearestOf(int r, int g, int b)
{
	int best = 1, bestDistance = INT_MAX;
	for (int i = 1; i < 256; i++) {
		const SDL_Color &c = orig_palette[i];
		const int distance = (c.r - r) * (c.r - r) + (c.g - g) * (c.g - g) + (c.b - b) * (c.b - b);
		if (distance < bestDistance) {
			bestDistance = distance;
			best = i;
		}
	}
	return static_cast<uint8_t>(best);
}

// Or histoire, bleu simple, violet classe, vert journaliere, orange evenement (les memes que l'icone du journal).
uint8_t KindShade(int kind, int shade)
{
	shade = std::clamp(shade, 0, 15);
	switch (static_cast<HavenQuestKind>(kind)) {
	case HavenQuestKind::Story: return static_cast<uint8_t>(PAL16_YELLOW + shade);
	case HavenQuestKind::Simple: return static_cast<uint8_t>(PAL16_BLUE + shade);
	case HavenQuestKind::Event: return static_cast<uint8_t>(PAL16_ORANGE + shade);
	case HavenQuestKind::Class: {
		const int v = 255 - shade * 13;
		return NearestOf(v * 3 / 4, v * 2 / 5, v);
	}
	case HavenQuestKind::Daily: {
		const int v = 255 - shade * 13;
		return NearestOf(v / 4, v, v / 4);
	}
	}
	return static_cast<uint8_t>(PAL16_YELLOW + shade);
}

// Couleur du titre (la police n'a ni violet ni vert : classe en blanc, journaliere en jaune ; quete du jeu : or pale).
UiFlags KindColor(int kind)
{
	if (kind < 0) return UiFlags::ColorWhitegold;
	switch (static_cast<HavenQuestKind>(kind)) {
	case HavenQuestKind::Story: return UiFlags::ColorGold;
	case HavenQuestKind::Class: return UiFlags::ColorWhite;
	case HavenQuestKind::Daily: return UiFlags::ColorYellow;
	case HavenQuestKind::Event: return UiFlags::ColorOrange;
	default: return UiFlags::ColorBlue;
	}
}

// Losange de 7 x 7 du journal : plein quand la quete est accomplie ou a rendre, creux sinon.
void KindIcon(const Surface &out, Point at, int kind, bool full)
{
	const uint8_t color = kind < 0 ? static_cast<uint8_t>(PAL16_GRAY + 2) : KindShade(kind, full ? 0 : 2);
	for (int r = 0; r < 7; r++) {
		const int half = r <= 3 ? r : 6 - r;
		const int y = at.y + r;
		if (y < 0 || y >= out.h()) continue;
		for (int c = 3 - half; c <= 3 + half; c++) {
			const int x = at.x + c;
			if (x < 0 || x >= out.w()) continue;
			const bool edge = c == 3 - half || c == 3 + half || r == 0 || r == 6;
			out[{ x, y }] = full || edge ? color : 0;
		}
	}
}

// ---------------------------------------------------------------- objets : icones de l'inventaire
struct ShownItem {
	std::string name;
	int quality = 0;
	int cursId = -1; // CURSOR_FIRSTITEM + _iCurs, -1 : inconnu
};

bool CursValid(int curs)
{
	if (curs < 0) return false;
	const int cursId = curs + static_cast<int>(CURSOR_FIRSTITEM);
	return cursId <= static_cast<int>(GetNumInvItems()) && (gbIsHellfire || cursId <= DiabloCursIds);
}

// Icone d'un objet nomme sans `curs` (recap.json de l'API) : unique par son nom, sinon le nom de base le plus long qu'il
// contient (« Épée longue du Renard » -> Épée longue), dans la langue du jeu.
int CursOfName(const std::string &name)
{
	if (name.empty()) return -1;
	for (const UniqueItem &unique : UniqueItems) {
		if (unique.UIName.empty() || name != std::string(_(unique.UIName))) continue;
		for (const ItemData &data : AllItemsList)
			if (data.iItemId == unique.UIItemId) return static_cast<int>(data.iCurs);
	}
	int best = -1;
	size_t bestLength = 0;
	for (const ItemData &data : AllItemsList) {
		if (data.iName.empty()) continue;
		const std::string base(_(data.iName));
		if (base.size() > bestLength && name.find(base) != std::string::npos) {
			best = static_cast<int>(data.iCurs);
			bestLength = base.size();
		}
	}
	return best;
}

// ---------------------------------------------------------------- etat
struct State {
	bool open = false;
	RetroRecap recap;
	std::function<void(const RetroRecap &)> onClose;
	std::vector<RetroRecap> pending;
	std::vector<ShownItem> items; // dans l'ordre de la bande (uniques, magiques, ordinaires)
	int hiddenItems = 0;          // au-dela des cases
	int selected = -1;            // croix, fleches
	std::vector<Rectangle> slotRects;
	bool halfSizeMade = false;
	std::optional<OwnedSurface> backpack;
	bool backpackTried = false;
};
State S;

// Le sac du panneau d'inventaire natif rendu une fois (data\inv\inv.cel) : on y prend la grille de ses cases.
void LoadBackpack()
{
	if (S.backpackTried) return;
	S.backpackTried = true;
	try {
		OwnedClxSpriteList cel = LoadCel("data\\inv\\inv", static_cast<uint16_t>(SidePanelSize.width));
		S.backpack.emplace(SidePanelSize.width, SidePanelSize.height);
		FillRect(*S.backpack, 0, 0, SidePanelSize.width, SidePanelSize.height, 0);
		ClxDraw(*S.backpack, { 0, SidePanelSize.height - 1 }, cel[0]);
	} catch (...) {
		S.backpack = std::nullopt;
		RetroCoreLogInfo("Recap UI: data\\inv\\inv.cel not loaded, plain slots.");
	}
}

void PrepareItems()
{
	S.items.clear();
	S.hiddenItems = 0;
	S.selected = -1;
	std::vector<ShownItem> all;
	for (const RetroRecapItem &item : S.recap.items) {
		ShownItem shown { item.name, item.quality, -1 };
		const int curs = CursValid(item.curs) ? item.curs : CursOfName(item.name);
		if (CursValid(curs)) shown.cursId = curs + static_cast<int>(CURSOR_FIRSTITEM);
		all.push_back(shown);
	}
	std::stable_sort(all.begin(), all.end(), [](const ShownItem &a, const ShownItem &b) { return a.quality > b.quality; });
	const int total = static_cast<int>(all.size()) + std::max(0, S.recap.itemsMore);
	const int room = total > Slots ? Slots - 1 : Slots; // la derniere case dit « +N »
	for (const ShownItem &item : all) {
		if (static_cast<int>(S.items.size()) < room) S.items.push_back(item);
	}
	S.hiddenItems = total - static_cast<int>(S.items.size());
	bool half = false;
	for (const ShownItem &item : S.items) {
		if (item.cursId < 0) continue;
		const Size size = GetInvItemSize(item.cursId);
		if (size.width > INV_SLOT_SIZE_PX || size.height > INV_SLOT_SIZE_PX) half = true;
	}
	if (half && !S.halfSizeMade) {
		CreateHalfSizeItemSprites(); // les icones reduites de moitie des boutiques (option « objets dans les boutiques »)
		S.halfSizeMade = true;
	}
	if (!S.items.empty()) LoadBackpack();
}

UiFlags QualityColor(int quality)
{
	return quality == 2 ? UiFlags::ColorWhitegold : quality == 1 ? UiFlags::ColorBlue : UiFlags::ColorWhite;
}

uint8_t QualityOutline(int quality)
{
	return static_cast<uint8_t>(quality == 2 ? ICOL_YELLOW : quality == 1 ? ICOL_BLUE : ICOL_WHITE);
}

// ---------------------------------------------------------------- mise en page
// Ce qui se resserre quand tout ne tient pas : lignes des uniques, recompenses des quetes, quetes montrees.
struct Plan {
	int uniqueLines = 3;
	bool rewards = true;
	int quests = 99;
	int noteLines = 6;
};

bool IsQuest()
{
	return S.recap.source == "quest";
}

std::string Signed(int64_t value)
{
	return (value > 0 ? "+" : "") + FormatInteger(static_cast<int>(value));
}

std::string Duration(int seconds)
{
	const int minutes = seconds / 60;
	return minutes > 0 ? fmt::format("{} min {:02} s", minutes, seconds % 60) : fmt::format("{} s", seconds % 60);
}

std::string QuestLabel(const RetroRecapQuest &quest)
{
	if (!quest.label.empty()) return quest.label;
	const size_t dot = quest.labelKey.rfind('.');
	const std::string tail = dot == std::string::npos ? quest.labelKey : quest.labelKey.substr(dot + 1);
	return Known(tail) ? T(tail) : quest.labelKey;
}

std::string QuestState(const RetroRecapQuest &quest)
{
	if (quest.state == "done") return T("q_done");
	if (quest.state == "return") return T("q_return");
	if (quest.state == "active") return T("q_active");
	if (!quest.progress.empty()) return quest.progress;
	return quest.state == "progress" ? std::string() : quest.state;
}

// Intertitre : titre en police 12 (or), valeur a droite dans la colonne fixe, filet dore 3 px sous les lettres.
int Header(const Surface *out, int y, const std::string &title, const std::string &value, UiFlags valueColor)
{
	if (out != nullptr) {
		const int valueW = value.empty() ? 0 : Width(value) + 8;
		Text12(*out, Fit(title, JWidth - 4 - valueW), P(JX + 2, y + 3), JWidth - 4 - valueW, UiFlags::ColorGold);
		if (!value.empty()) Text12(*out, value, P(JX + JWidth - 4 - Width(value) - 2, y + 3), Width(value) + 2, valueColor | UiFlags::AlignRight);
		DrawHorizontalLine(*out, P(JX + 2, y + 3 + 14), JWidth - 6, GoldDark);
	}
	return y + HeaderH;
}

// Barre d'experience dans le niveau atteint : l'avant en or sombre, le gagne en or vif (tout est gagne apres un niveau).
void XpBar(const Surface &out, Rectangle rect)
{
	const RetroRecap &r = S.recap;
	const int level = std::max(1, r.levelAfter);
	const int64_t lo = level > 1 ? GetNextExperienceThresholdForLevel(level - 1) : 0;
	const int64_t hi = GetNextExperienceThresholdForLevel(level);
	const int inner = rect.size.width - 2;
	auto px = [&](int64_t xp) {
		if (hi <= lo) return inner;
		return static_cast<int>(std::clamp<int64_t>((xp - lo) * inner / (hi - lo), 0, inner));
	};
	const int after = px(r.xpAfter);
	const int before = r.levelBefore == r.levelAfter ? std::min(after, px(r.xpBefore)) : 0;
	const int x = rect.position.x, y = rect.position.y, h = rect.size.height;
	DrawHorizontalLine(out, { x, y }, rect.size.width, GoldDark);
	DrawHorizontalLine(out, { x, y + h - 1 }, rect.size.width, GoldDark);
	DrawVerticalLine(out, { x, y }, h, GoldDark);
	DrawVerticalLine(out, { x + rect.size.width - 1, y }, h, GoldDark);
	FillRect(out, x + 1, y + 1, inner, h - 2, 0);
	if (before > 0) FillRect(out, x + 1, y + 1, before, h - 2, PAL16_YELLOW + 9);
	if (after > before) FillRect(out, x + 1 + before, y + 1, after - before, h - 2, PAL16_YELLOW + 1);
}

// La bande d'objets : les cases du sac natif, teintees par rarete comme dans l'inventaire (InvDrawSlotBack), l'icone au
// milieu (reduite de moitie au-dela d'une case, comme dans les boutiques), « +N » dans la derniere case s'il en reste.
void DrawStrip(const Surface &out, int y)
{
	const Point origin = P(JX + (JWidth - StripW) / 2, y);
	if (S.backpack) {
		out.BlitFrom(*S.backpack, SDL_Rect { 17, 222, StripW + 1, StripH + 1 }, origin);
	} else {
		FillRect(out, origin.x, origin.y, StripW + 1, StripH + 1, PAL16_GRAY + 13);
		for (int i = 0; i <= Slots; i++) DrawVerticalLine(out, origin + Displacement { i * CellPitch, 0 }, StripH + 1, 0);
		for (int k = 0; k <= 2; k++) DrawHorizontalLine(out, origin + Displacement { 0, k * CellPitch }, StripW + 1, 0);
	}
	S.slotRects.clear();
	const int slotH = StripH - 1;
	// Une seule case allumee : celle sous la souris, sinon celle choisie a la croix.
	int lit = S.selected;
	for (int i = 0; i < static_cast<int>(S.items.size()); i++)
		if (Rectangle { origin + Displacement { i * CellPitch, 0 }, Size { INV_SLOT_SIZE_PX, slotH } }.contains(MousePosition)) lit = i;
	for (size_t i = 0; i < S.items.size(); i++) {
		const ShownItem &item = S.items[i];
		const Point slot = origin + Displacement { static_cast<int>(i) * CellPitch, 0 };
		const Rectangle rect { slot, Size { INV_SLOT_SIZE_PX, slotH } };
		S.slotRects.push_back(rect);
		InvDrawSlotBack(out, slot + Displacement { 0, slotH - 1 }, Size { INV_SLOT_SIZE_PX, slotH },
		    item.quality == 2 ? ITEM_QUALITY_UNIQUE : item.quality == 1 ? ITEM_QUALITY_MAGIC : ITEM_QUALITY_NORMAL);
		if (item.cursId < 0) {
			Text12(out, "?", slot + Displacement { 0, slotH / 2 - 6 }, INV_SLOT_SIZE_PX, QualityColor(item.quality) | UiFlags::AlignCenter);
			continue;
		}
		const Size size = GetInvItemSize(item.cursId);
		const bool half = size.width > INV_SLOT_SIZE_PX || size.height > INV_SLOT_SIZE_PX;
		const ClxSprite sprite = half ? GetHalfSizeItemSprite(item.cursId - static_cast<int>(CURSOR_FIRSTITEM)) : GetInvItemSprite(item.cursId);
		const Point at = slot + Displacement { (INV_SLOT_SIZE_PX - sprite.width()) / 2, (slotH + sprite.height()) / 2 };
		if (static_cast<int>(i) == lit) ClxDrawOutline(out, QualityOutline(item.quality), at, sprite);
		ClxDraw(out, at, sprite);
	}
	if (S.hiddenItems > 0) {
		const Point slot = origin + Displacement { static_cast<int>(S.items.size()) * CellPitch, 0 };
		Text12(out, "+" + std::to_string(S.hiddenItems), slot + Displacement { 0, slotH / 2 - 6 }, INV_SLOT_SIZE_PX, UiFlags::ColorWhitegold | UiFlags::AlignCenter);
	}
}

// Nom de l'objet survole (souris) ou choisi (croix) : une etiquette au-dessus de sa case, couleur de sa rarete.
void DrawItemName(const Surface &out)
{
	int index = S.selected;
	for (size_t i = 0; i < S.slotRects.size(); i++)
		if (S.slotRects[i].contains(MousePosition)) index = static_cast<int>(i);
	if (index < 0 || index >= static_cast<int>(S.items.size()) || index >= static_cast<int>(S.slotRects.size())) return;
	const ShownItem &item = S.items[index];
	const Rectangle panel { P(JX, JTop), Size { JWidth, JHeight } };
	// L'etiquette peut deborder du panneau sur le jeu (un nom long reste entier), jamais de l'ecran.
	const int maxW = std::min(out.w() - panel.position.x, JWidth + 120);
	const std::string name = Fit(item.name, maxW - 12);
	const int w = Width(name) + 12, h = 16;
	const Rectangle slot = S.slotRects[index];
	const int x = std::clamp(slot.position.x + slot.size.width / 2 - w / 2, panel.position.x, std::max(panel.position.x, panel.position.x + std::max(panel.size.width, w) - w));
	const int y = slot.position.y - h - 2;
	DrawHalfTransparentRectTo(out, x, y, w, h);
	DrawHalfTransparentRectTo(out, x, y, w, h);
	DrawHorizontalLine(out, { x, y }, w, GoldDark);
	DrawHorizontalLine(out, { x, y + h - 1 }, w, GoldDark);
	DrawVerticalLine(out, { x, y }, h, GoldDark);
	DrawVerticalLine(out, { x + w - 1, y }, h, GoldDark);
	Text12(out, name, { x + 6, y + 2 }, w - 12, QualityColor(item.quality));
}

// Toute la colonne, de haut en bas ; out nul : mesure seulement. Rend le bas du contenu.
int Layout(const Surface *out, const Plan &plan)
{
	const RetroRecap &r = S.recap;
	int y = JTop;
	// Titre (or, centre) ; fin de quete : « Quete accomplie : <nom> », sur deux lignes s'il ne tient pas, le nom a la
	// couleur de son genre.
	if (IsQuest()) {
		const std::string one = Tf("title_quest", r.questTitle);
		if (Width(one) <= JWidth - 8) {
			if (out != nullptr) Text12(*out, one, P(JX, y), JWidth, UiFlags::ColorGold | UiFlags::AlignCenter);
			y += 15;
		} else {
			if (out != nullptr) Text12(*out, T("title_quest_short"), P(JX, y), JWidth, UiFlags::ColorGold | UiFlags::AlignCenter);
			y += 15;
			for (const std::string &line : Wrap(r.questTitle, JWidth - 8, JWidth - 8)) {
				if (out != nullptr) Text12(*out, line, P(JX, y), JWidth, KindColor(r.questKind) | UiFlags::AlignCenter);
				y += 14;
			}
			y += 1;
		}
	} else {
		if (out != nullptr) Text12(*out, T("title_expedition"), P(JX, y), JWidth, UiFlags::ColorGold | UiFlags::AlignCenter);
		y += 15;
	}
	// Sous-titre (petite police) : expedition = etage atteint ou chute, duree, en groupe ; quete = le donneur. Une partie
	// par ligne s'il ne tient pas sur une.
	std::vector<std::string> parts;
	if (IsQuest()) {
		if (!r.giver.empty()) parts.push_back(Tf("sub_given_back", r.giver));
	} else {
		const int depth = r.deepest > 0 ? r.deepest : r.startLevel;
		if (r.end == "death" && depth > 0) parts.push_back(Tf("sub_fell", depth));
		else if (depth > 0) parts.push_back(Tf("sub_depth", depth));
		if (r.end == "quit") parts.push_back(T("sub_quit"));
		if (r.durationS >= 0) parts.push_back(Duration(r.durationS));
		if (r.end == "death") parts.push_back(T("sub_kept"));
		if (r.end == "group_return" && RetroHavenUiPartySize() > 1) parts.push_back(T("sub_group"));
	}
	if (!parts.empty()) {
		// Les parties se rangent a la suite, separees par un point median, tant que la ligne tient ; une partie trop longue
		// pour une ligne seule va a la ligne par mots.
		std::vector<std::string> lines;
		std::string line;
		for (const std::string &part : parts) {
			const std::string tried = line.empty() ? part : line + " \xC2\xB7 " + part;
			if (line.empty() || Width(Small(tried)) <= JWidth - 8) {
				line = tried;
			} else {
				lines.push_back(line);
				line = part;
			}
		}
		if (!line.empty()) lines.push_back(line);
		std::vector<std::string> wrapped;
		for (const std::string &one : lines)
			for (const std::string &piece : Wrap(Small(one), JWidth - 8, JWidth - 8)) wrapped.push_back(piece);
		lines = wrapped;
		for (const std::string &line : lines) {
			if (out != nullptr) Text12(*out, Small(line), P(JX, y), JWidth, (r.end == "death" ? UiFlags::ColorRed : UiFlags::ColorWhitegold) | UiFlags::AlignCenter);
			y += SmallPitch;
		}
	}
	y += 2;
	// EXPERIENCE : gagnee a droite ; le niveau atteint (+ niveaux gagnes), puis la barre avant / apres.
	const int64_t xp = r.xpAfter - r.xpBefore;
	if (!IsQuest() || xp != 0 || r.levelAfter != r.levelBefore) {
		y = Header(out, y, T("sec_xp"), Signed(xp), UiFlags::ColorWhite);
		if (r.levelAfter > 0) {
			const int gained = r.levelAfter - r.levelBefore;
			const std::string level = gained > 0 ? Tf("level_up", r.levelAfter, gained) : Tf("level", r.levelAfter);
			if (out != nullptr) {
				Text12(*out, level, P(CX, y), CW, gained > 0 ? UiFlags::ColorWhite : UiFlags::ColorWhitegold);
				const int barX = CX + Width(level) + 10;
				XpBar(*out, Rectangle { P(barX, y + 3), Size { CX + CW - barX, 7 } });
			}
			y += RowH + 2;
		}
	}
	// OR : une ligne, le gain a droite.
	const int64_t gold = r.goldAfter - r.goldBefore;
	if (!IsQuest() || gold != 0) y = Header(out, y, T("sec_gold"), Signed(gold), gold < 0 ? UiFlags::ColorRed : UiFlags::ColorWhite);
	// OBJETS : nombre a droite, la bande d'icones.
	const int itemCount = static_cast<int>(r.items.size()) + std::max(0, r.itemsMore);
	if (!IsQuest() || itemCount > 0) {
		y = Header(out, y, T("sec_items"), std::to_string(itemCount), UiFlags::ColorWhite);
		if (itemCount == 0) {
			if (out != nullptr) Text12(*out, Small(T("none")), P(CX, y), CW, UiFlags::ColorWhitegold);
			y += SmallPitch + 3;
		} else {
			if (out != nullptr) DrawStrip(*out, y);
			y += StripH + 3;
		}
	}
	// MONSTRES TUES : nombre a droite, les uniques nommes dessous.
	if (!IsQuest() && (r.kills >= 0 || !r.uniques.empty())) {
		std::string kills = r.kills >= 0 ? FormatInteger(r.kills) : std::string();
		if (plan.uniqueLines == 0 && !r.uniques.empty() && r.kills >= 0) {
			const std::string both = Tf("kills_uniques", kills, r.uniques.size());
			if (Width(T("sec_monsters")) + Width(both) + 12 <= JWidth - 4) kills = both;
		}
		y = Header(out, y, T("sec_monsters"), kills, UiFlags::ColorWhite);
		if (!r.uniques.empty() && plan.uniqueLines > 0) {
			// Autant de noms entiers que les lignes permises en tiennent, puis « et N de plus » : jamais un nom coupe.
			const std::string label = Small(T("uniques"));
			const int labelW = Width(label) + 5;
			const int count = static_cast<int>(r.uniques.size());
			std::vector<std::string> lines;
			for (int k = count; k >= 1; k--) {
				std::string names;
				for (int n = 0; n < k; n++) names += (names.empty() ? "" : ", ") + r.uniques[n];
				if (k < count) names += " " + Tf("more_quests", count - k);
				lines = Wrap(Small(names), CW - labelW, CW);
				if (static_cast<int>(lines.size()) <= plan.uniqueLines) break;
			}
			if (static_cast<int>(lines.size()) > plan.uniqueLines) lines = { std::to_string(count) };
			for (size_t k = 0; k < lines.size(); k++) {
				if (out != nullptr) {
					if (k == 0) Text12(*out, label, P(CX, y), labelW, UiFlags::ColorGold);
					Text12(*out, lines[k], P(CX + (k == 0 ? labelW : 0), y), CW - (k == 0 ? labelW : 0), UiFlags::ColorWhite);
				}
				y += SmallPitch;
			}
			y += 3;
		}
	}
	// QUETES : couleur du genre, etat ou compte a droite, recompense recue dessous.
	if (!IsQuest() && !r.quests.empty()) {
		y = Header(out, y, T("sec_quests"), std::to_string(r.quests.size()), UiFlags::ColorWhite);
		const int shown = std::min(plan.quests, static_cast<int>(r.quests.size()));
		for (int i = 0; i < shown; i++) {
			const RetroRecapQuest &q = r.quests[i];
			const std::string state = QuestState(q);
			const int stateW = state.empty() ? 0 : Width(Small(state)) + 6;
			// Le nom entier (a la ligne par mots s'il le faut) ; l'etat a droite de sa derniere ligne, ou dessous s'il n'y
			// tient pas.
			const std::vector<std::string> label = Wrap(QuestLabel(q), CW - 11, CW - 11);
			const bool stateBelow = stateW > 0 && Width(label.back()) > CW - 11 - stateW;
			if (out != nullptr) {
				KindIcon(*out, P(CX, y + 3), q.kind, q.state == "done" || q.state == "return");
				for (size_t k = 0; k < label.size(); k++) Text12(*out, label[k], P(CX + 11, y + static_cast<int>(k) * RowH), CW - 11, KindColor(q.kind));
				if (!state.empty())
					Text12(*out, Small(state), P(CX + CW - stateW, y + static_cast<int>(label.size() - (stateBelow ? 0 : 1)) * RowH), stateW,
					    (q.state == "done" || q.state == "return" ? UiFlags::ColorGold : UiFlags::ColorWhite) | UiFlags::AlignRight);
			}
			y += RowH * static_cast<int>(label.size()) + (stateBelow ? SmallPitch + 1 : 0);
			if (plan.rewards && !q.reward.empty()) {
				for (const std::string &line : Wrap(Small(Tf("q_reward", q.reward)), CW - 11, CW - 11)) {
					if (out != nullptr) Text12(*out, line, P(CX + 11, y), CW - 11, UiFlags::ColorGold);
					y += SmallPitch;
				}
			}
		}
		if (shown < static_cast<int>(r.quests.size())) {
			if (out != nullptr) Text12(*out, Small(Tf("more_quests", static_cast<int>(r.quests.size()) - shown)), P(CX + 11, y), CW - 11, UiFlags::ColorWhitegold);
			y += SmallPitch;
		}
	}
	// DESORMAIS (fin de quete) : ce que la quete change (service, etal).
	if (IsQuest() && !r.note.empty()) {
		y = Header(out, y, T("sec_after"), {}, UiFlags::ColorWhite);
		std::vector<std::string> lines = Wrap(Small(r.note), CW, CW);
		if (static_cast<int>(lines.size()) > plan.noteLines) {
			lines.resize(plan.noteLines);
			lines.back() = Fit(lines.back() + "..", CW);
		}
		for (const std::string &line : lines) {
			if (out != nullptr) Text12(*out, line, P(CX, y), CW, UiFlags::ColorWhitegold);
			y += SmallPitch;
		}
	}
	return y;
}

// Le bas du contenu : 4 pixels au-dessus de l'aide (elle commence a JTop + JHeight - 12).
constexpr int ContentBottom = JTop + JHeight - 12 - 4;

Plan FitPlan()
{
	Plan plan;
	plan.quests = static_cast<int>(S.recap.quests.size());
	auto fits = [&]() { return Layout(nullptr, plan) <= ContentBottom; };
	while (!fits() && plan.noteLines > 1) plan.noteLines--;
	if (!fits()) plan.rewards = false;
	while (!fits() && plan.uniqueLines > 1) plan.uniqueLines--;
	while (!fits() && plan.quests > 1) plan.quests--;
	if (!fits()) {
		// Les quetes passent avant les noms des uniques : sans eux, la liste reprend la place liberee.
		plan.uniqueLines = 0;
		while (plan.quests < static_cast<int>(S.recap.quests.size())) {
			plan.quests++;
			if (!fits()) {
				plan.quests--;
				break;
			}
		}
	}
	if (!fits()) plan.quests = 0;
	return plan;
}

bool CanOpenNow(bool busy)
{
	return !busy && !qtextflag && stextflag == TalkID::None && !gmenu_is_active() && MyPlayer != nullptr;
}

void ShowNow(const RetroRecap &recap, std::function<void(const RetroRecap &)> onClose)
{
	S.recap = recap;
	S.onClose = std::move(onClose);
	S.open = true;
	PrepareItems();
	// Les panneaux natifs se ferment : l'ecran prend le panneau gauche, comme le journal.
	CloseInventory();
	CloseCharPanel();
	sbookflag = false;
	QuestLogIsOpen = false;
	IsStashOpen = false;
	RedrawEverything();
	const Plan plan = FitPlan();
	RetroCoreLogInfo(fmt::format("Recap UI: {} {} shown ({} items, {} in the strip, {} uniques, {} quests, layout bottom {} of {}, {} quests and {} unique lines shown).",
	    recap.source, recap.id, S.recap.items.size() + std::max(0, S.recap.itemsMore), S.items.size(), S.recap.uniques.size(), S.recap.quests.size(),
	    Layout(nullptr, plan), ContentBottom, plan.quests, plan.uniqueLines));
}

void MoveSelection(int step)
{
	if (S.items.empty()) return;
	S.selected = S.selected < 0 ? (step > 0 ? 0 : static_cast<int>(S.items.size()) - 1) : std::clamp(S.selected + step, 0, static_cast<int>(S.items.size()) - 1);
}

} // namespace

void RetroRecapUiShow(const RetroRecap &recap, std::function<void(const RetroRecap &)> onClose)
{
	ShowNow(recap, std::move(onClose));
}

void RetroRecapUiQueue(const RetroRecap &recap)
{
	S.pending.push_back(recap);
	RetroCoreLogInfo("Recap UI: " + recap.id + " waits for the dialogue to close.");
}

bool RetroRecapUiOpen()
{
	return S.open;
}

void RetroRecapUiClose()
{
	if (!S.open) return;
	S.open = false;
	const RetroRecap closed = S.recap;
	auto onClose = std::move(S.onClose);
	S.onClose = {};
	if (S.halfSizeMade && !*sgOptions.Gameplay.showItemGraphicsInStores) {
		FreeHalfSizeItemSprites(); // les boutiques les refont si leur option est allumee
		S.halfSizeMade = false;
	}
	RedrawEverything();
	RetroCoreLogInfo("Recap UI: " + closed.id + " closed.");
	if (onClose) onClose(closed);
}

void RetroRecapUiUpdate(bool busy)
{
	if (S.open || S.pending.empty() || !CanOpenNow(busy)) return;
	const RetroRecap next = S.pending.front();
	S.pending.erase(S.pending.begin());
	ShowNow(next, {});
}

void RetroRecapUiDraw(const Surface &out)
{
	if (!S.open) return;
	if (pQLogCel) ClxDraw(out, P(0, SidePanelSize.height - 1), (*pQLogCel)[0]);
	else FillRect(out, P(0, 0).x, P(0, 0).y, SidePanelSize.width, SidePanelSize.height, 0);
	Layout(&out, FitPlan());
	const std::string hint = Small(T(S.items.empty() ? "hint" : "hint_items"));
	DrawString(out, hint, Rectangle { P(JX, JTop + JHeight - 12), Size { JWidth, 12 } },
	    { .flags = UiFlags::ColorWhitegold | UiFlags::AlignCenter | UiFlags::KerningFitSpacing, .spacing = 1 });
	DrawItemName(out);
}

void RetroRecapUiPad(ControllerButton button)
{
	switch (button) {
	case ControllerButton_BUTTON_A:
	case ControllerButton_BUTTON_B: RetroRecapUiClose(); break;
	case ControllerButton_BUTTON_DPAD_LEFT: MoveSelection(-1); break;
	case ControllerButton_BUTTON_DPAD_RIGHT: MoveSelection(1); break;
	default: break;
	}
}

void RetroRecapUiKey(SDL_Keycode key)
{
	if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE || key == SDLK_SPACE) RetroRecapUiClose();
	else if (key == SDLK_LEFT) MoveSelection(-1);
	else if (key == SDLK_RIGHT) MoveSelection(1);
}

bool RetroRecapUiClick(Point mouse)
{
	if (!S.open) return false;
	for (size_t i = 0; i < S.slotRects.size(); i++) {
		if (S.slotRects[i].contains(mouse)) {
			S.selected = static_cast<int>(i);
			return true;
		}
	}
	RetroRecapUiClose();
	return true;
}

RetroRecapBefore RetroRecapHeroNow()
{
	RetroRecapBefore now;
	if (MyPlayer == nullptr) return now;
	now.level = MyPlayer->getCharacterLevel();
	now.xp = MyPlayer->_pExperience;
	now.gold = MyPlayer->_pGold;
	return now;
}

std::string RetroRecapRewardText(int gold, int xp, const std::string &item)
{
	std::string text;
	if (gold > 0) text += Tf("r_gold", FormatInteger(gold));
	if (xp > 0) text += (text.empty() ? "" : ", ") + Tf("r_xp", FormatInteger(xp));
	if (!item.empty()) text += (text.empty() ? "" : ", ") + item;
	return text;
}

int RetroRecapBaseItemCurs(const char *baseName)
{
	if (baseName == nullptr) return -1;
	for (const ItemData &data : AllItemsList)
		if (data.iName == baseName) return static_cast<int>(data.iCurs);
	return -1;
}

} // namespace devilution
