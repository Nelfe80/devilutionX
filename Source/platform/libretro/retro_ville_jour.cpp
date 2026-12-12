// NelfePlay haven: Tristram by day. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
//
// The windows, open doors and pools of light of the town are painted in its
// tiles: by day they stay lit. The user repainted the town in the sun (closed
// doors, some open shutters, the forge and Adria's hut still lit). Each changed
// pixel was brought back to the block that draws it, for the very tile where it
// is seen: nelfeplay/ville_jour.npvj (made by the lab) holds, for each day
// block, the block of town.cel it starts from (checked by its FNV-1a), the
// changed pixels only (byte in the block, new colour) and the tiles that use
// it. No pixel of the game's art is in the file: the day blocks are built from
// the town.cel of the player, joined after its own blocks. Neither the pieces
// (dPiece, SOL, triggers, automap) nor the night change.
//
// File "NPVJ", little endian: u16 version (1 or 2), u16 blocks, u16 placements,
// u16 0; per block: u16 frame of town.cel (1-based), u32 fnv1a32 of its bytes,
// u16 n, n times (u16 byte, u8 colour) in version 1, (u16 byte, u8 colour, u8
// place of the pixel in an 8 x 8 square: (y & 7) x 8 + (x & 7)) in version 2;
// per placement: u8 x, u8 y, u8 k (index in MICROS::mt), u8 0, u16 expected
// piece, u16 day block (0-based).
//
// Dawn and dusk (user, 10/12: a fade, not a switch): between 16/64 and 48/64 of
// light, a changed pixel takes its day colour when its threshold in an 8 x 8
// Bayer matrix is under the progress, its night colour otherwise. The square is
// fixed to the tiles (32 and 16 are multiples of 8): nothing flickers when the
// view scrolls. The day blocks are rewritten in place at each step of the light
// (the changed bytes only); nothing more is done when drawing.
#include "platform/libretro/retro_ville_jour.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/assets.hpp"
#include "engine/load_file.hpp"
#include "engine/palette.h"
#include "init.h"
#include "levels/dun_tile.hpp"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_village.h"

namespace devilution {

namespace {

constexpr const char *DayTilesAsset = "nelfeplay\\ville_jour.npvj";
// The fade of the day blocks: none at or under DayFrom, all at or over DayTo.
constexpr int DayFrom = 16, DayTo = 48;
// Ordered dither (Bayer 8 x 8): the threshold of each place of the square.
constexpr uint8_t Bayer8[64] = {
	0, 32, 8, 40, 2, 34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26,
	12, 44, 4, 36, 14, 46, 6, 38, 60, 28, 52, 20, 62, 30, 54, 22,
	3, 35, 11, 43, 1, 33, 9, 41, 51, 19, 59, 27, 49, 17, 57, 25,
	15, 47, 7, 39, 13, 45, 5, 37, 63, 31, 55, 23, 61, 29, 53, 21
};

struct Poke {
	uint32_t at;     // byte in the joined town.cel
	uint8_t night;   // the colour of the block of origin
	uint8_t day;     // the colour of the user's day
	uint8_t threshold; // Bayer8 of its place (31 for a version 1 file: the middle)
};

struct {
	bool active = false;
	std::vector<MICROS> micros;            // one per tile that has day blocks
	std::array<std::array<int16_t, MAXDUNY>, MAXDUNX> cell; // index in micros, -1: none
	std::array<std::array<uint16_t, MAXDUNY>, MAXDUNX> piece; // the piece the day blocks were made for
	std::vector<Poke> pokes;
	const std::byte *cels = nullptr; // the joined town.cel the pokes point into
	int progress = -1;               // 0..64 of the fade written in the day blocks
	int level = -1;                  // the light the fade was written for
} D;

// Writes the fade of the day blocks for a light level (only when its step changes).
void Fade(int level)
{
	const int progress = std::clamp((level - DayFrom) * 64 / (DayTo - DayFrom), 0, 64);
	if (progress == D.progress || pDungeonCels == nullptr || pDungeonCels.get() != D.cels) return;
	D.progress = progress;
	std::byte *cels = pDungeonCels.get();
	for (const Poke &k : D.pokes)
		cels[k.at] = static_cast<std::byte>(k.threshold < progress ? k.day : k.night);
}

uint32_t Le32(const std::byte *p)
{
	return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16)
	    | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t Le16(const std::byte *p)
{
	return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

void PutLe32(std::byte *p, uint32_t v)
{
	for (int i = 0; i < 4; i++) p[i] = static_cast<std::byte>((v >> (8 * i)) & 0xFF);
}

uint32_t Fnv1a(const std::byte *p, size_t n)
{
	uint32_t h = 0x811C9DC5U;
	for (size_t i = 0; i < n; i++) h = (h ^ static_cast<uint32_t>(p[i])) * 0x01000193U;
	return h;
}

} // namespace

void VilleJourTiles()
{
	D.active = false;
	D.micros.clear();
	if (leveltype != DTYPE_TOWN || setlevel || gbIsHellfire || !RetroHavenActive() || pDungeonCels == nullptr) return;
	if (!FindAsset(DayTilesAsset).ok()) return;
	try {
		size_t size = 0;
		const std::unique_ptr<std::byte[]> file = LoadFileInMem<std::byte>(DayTilesAsset, &size);
		const uint16_t version = size >= 12 ? Le16(file.get() + 4) : 0;
		if (file == nullptr || size < 12 || std::memcmp(file.get(), "NPVJ", 4) != 0 || (version != 1 && version != 2))
			throw std::runtime_error("not a day patch");
		const size_t stride = version == 1 ? 3 : 4; // bytes of a changed pixel
		const size_t blocks = Le16(file.get() + 6), placements = Le16(file.get() + 8);
		const std::byte *base = pDungeonCels.get();
		const uint32_t baseCount = Le32(base);
		const uint32_t baseHead = 4 * (baseCount + 2), baseEnd = Le32(base + 4 * (baseCount + 1));
		if (baseCount + blocks > 0x0FFF) throw std::runtime_error("too many blocks");
		// First pass: check every block against the town.cel of the player, measure the day blocks.
		std::vector<std::pair<uint32_t, uint32_t>> source; // (start, size) of each block of origin
		std::vector<const std::byte *> pokes;
		size_t p = 12, added = 0;
		for (size_t b = 0; b < blocks; b++) {
			if (p + 8 > size) throw std::runtime_error("short file");
			const uint16_t frame = Le16(file.get() + p);
			const uint32_t hash = Le32(file.get() + p + 2);
			const size_t n = Le16(file.get() + p + 6);
			p += 8;
			if (frame == 0 || frame > baseCount || p + stride * n > size) throw std::runtime_error("block out of range");
			const uint32_t start = Le32(base + 4 * frame), end = Le32(base + 4 * (frame + 1));
			if (end < start || end > baseEnd) throw std::runtime_error("town.cel table");
			if (Fnv1a(base + start, end - start) != hash) throw std::runtime_error("another town.cel (block " + std::to_string(frame) + ")");
			for (size_t i = 0; i < n; i++)
				if (Le16(file.get() + p + stride * i) >= end - start || (stride == 4 && static_cast<uint8_t>(file[p + stride * i + 3]) >= 64))
					throw std::runtime_error("pixel out of its block");
			source.emplace_back(start, end - start);
			pokes.push_back(file.get() + p - 2);
			p += stride * n;
			added += end - start;
		}
		if (p + 8 * placements != size) throw std::runtime_error("file size");
		// Joined table: the blocks of the town, then the day blocks.
		const uint32_t total = baseCount + static_cast<uint32_t>(blocks), head = 4 * (total + 2);
		const size_t joinedSize = head + (baseEnd - baseHead) + added;
		std::unique_ptr<std::byte[]> joined { new std::byte[joinedSize] };
		PutLe32(joined.get(), total);
		for (uint32_t i = 0; i <= baseCount; i++)
			PutLe32(joined.get() + 4 * (i + 1), Le32(base + 4 * (i + 1)) - baseHead + head);
		std::memcpy(joined.get() + head, base + baseHead, baseEnd - baseHead);
		uint32_t at = head + (baseEnd - baseHead);
		std::vector<Poke> fade;
		for (size_t b = 0; b < blocks; b++) {
			std::byte *dst = joined.get() + at;
			std::memcpy(dst, base + source[b].first, source[b].second);
			const size_t n = Le16(pokes[b]);
			const std::byte *q = pokes[b] + 2;
			for (size_t i = 0; i < n; i++, q += stride) {
				const uint16_t o = Le16(q);
				fade.push_back(Poke { at + o, static_cast<uint8_t>(dst[o]), static_cast<uint8_t>(q[2]),
				    stride == 4 ? Bayer8[static_cast<uint8_t>(q[3])] : static_cast<uint8_t>(31) });
			}
			PutLe32(joined.get() + 4 * (baseCount + 1 + b + 1), at + source[b].second);
			at += source[b].second;
		}
		// The tiles: the native blocks of their piece, the day ones in their place.
		std::vector<MICROS> micros;
		decltype(D.cell) cell;
		for (auto &column : cell) column.fill(-1);
		decltype(D.piece) piece {};
		const std::byte *e = file.get() + p;
		for (size_t i = 0; i < placements; i++, e += 8) {
			const int x = static_cast<int>(e[0]), y = static_cast<int>(e[1]), k = static_cast<int>(e[2]);
			const uint16_t expected = Le16(e + 4), block = Le16(e + 6);
			if (x >= MAXDUNX || y >= MAXDUNY || k >= 16 || block >= blocks || expected >= MAXTILES) throw std::runtime_error("placement out of range");
			// dPiece is not set yet (the town is made after its tiles are loaded): the piece is checked
			// when the tile is drawn (a quest that changed the town there keeps the native blocks).
			if (cell[x][y] >= 0 && piece[x][y] != expected) throw std::runtime_error("two pieces for one tile");
			if (cell[x][y] < 0) {
				cell[x][y] = static_cast<int16_t>(micros.size());
				piece[x][y] = expected;
				micros.push_back(DPieceMicros[expected]);
			}
			const LevelCelBlock native = micros[cell[x][y]].mt[k];
			if (!native.hasValue()) throw std::runtime_error("day block on an empty one");
			micros[cell[x][y]].mt[k] = LevelCelBlock { static_cast<uint16_t>((native.data & 0xF000) | (baseCount + 1 + block)) };
		}
		// Every check passed: the blocks and the tiles change together.
		pDungeonCels = std::move(joined);
		D.cels = pDungeonCels.get();
		D.pokes = std::move(fade);
		D.progress = -1;
		D.level = -1;
		Fade(0); // the night until the light is known
		D.micros = std::move(micros);
		D.cell = cell;
		D.piece = piece;
		D.active = true;
		RetroCoreLogInfo("Village: day tiles " + std::to_string(blocks) + " blocks, " + std::to_string(D.micros.size()) + " tiles, "
		    + std::to_string(D.pokes.size()) + " pixels, fade " + (version == 2 ? "dithered." : "at the middle (version 1)."));
	} catch (const std::exception &ex) {
		RetroCoreLogInfo(std::string("Village: day tiles refused (the town stays native): ") + ex.what());
	}
}

int VilleJourSoftTop(int day)
{
	// Below the knee: unchanged. Above: a parabola from the knee (slope 2 x 25/402)
	// to 255 at the brightest target of the curve (255 x 2.4 + 20 = 632).
	constexpr int Knee = 230, Top = 632, Room = 255 - Knee, Span = Top - Knee;
	if (day <= Knee) return day;
	if (day >= Top) return 255;
	const int x = day - Knee;
	return Knee + x * Room * 2 / Span - x * x * Room / (Span * Span);
}

namespace {

struct Lab {
	float l, a, b;
};

Lab ToLab(const SDL_Color &c)
{
	auto lin = [](int v) {
		const float x = static_cast<float>(v) / 255.0F;
		return x > 0.04045F ? std::pow((x + 0.055F) / 1.055F, 2.4F) : x / 12.92F;
	};
	const float r = lin(c.r), g = lin(c.g), b = lin(c.b);
	const float x = (0.4124F * r + 0.3576F * g + 0.1805F * b) / 0.9505F;
	const float y = 0.2126F * r + 0.7152F * g + 0.0722F * b;
	const float z = (0.0193F * r + 0.1192F * g + 0.9505F * b) / 1.089F;
	auto f = [](float t) { return t > 0.008856F ? std::cbrt(t) : 7.787F * t + 16.0F / 116.0F; };
	return { 116.0F * f(y) - 16.0F, 500.0F * (f(x) - f(y)), 200.0F * (f(y) - f(z)) };
}

// A colour of the people in the sun: the curve of the town, but a colour that would
// pass 240 on a channel is brought back whole (same ratios between its channels):
// a pink skin stays pink in the sun instead of turning white (Griswold's skull).
SDL_Color PeopleInTheSun(const SDL_Color &c, int level)
{
	int d[3] = { c.r * 240 / 100 + 20, c.g * 225 / 100 + 14, c.b * 180 / 100 + 6 };
	const int top = std::max({ d[0], d[1], d[2] });
	constexpr int Cap = 240;
	if (top > Cap)
		for (int &v : d) v = v * Cap / top;
	auto mix = [level](int v, int day) { return static_cast<Uint8>(v + (day - v) * level / 64); };
	return SDL_Color { mix(c.r, d[0]), mix(c.g, d[1]), mix(c.b, d[2]), c.a };
}

} // namespace

void VilleJourPeopleTrn(const std::array<SDL_Color, 256> &night, const std::array<SDL_Color, 256> &lit, int level,
    std::array<uint8_t, 256> &trn)
{
	for (int i = 0; i < 256; ++i) trn[i] = static_cast<uint8_t>(i);
	// Candidates: the town as lit now (1-127), the people's own colours (128-254; 255 stays itself).
	std::array<Lab, 255> cand;
	for (int j = 1; j < 255; ++j) cand[j] = ToLab(j < 128 ? lit[j] : night[j]);
	for (int i = 128; i < 255; ++i) {
		// Half the curve and 0.85 of the hue's strength (user, 10/12: "the people are a bit too saturated").
		Lab want = ToLab(PeopleInTheSun(night[i], level / 2));
		want.a *= 0.85F;
		want.b *= 0.85F;
		float best = 1e30F;
		for (int j = 1; j < 255; ++j) {
			const float dl = want.l - cand[j].l, da = want.a - cand[j].a, db = want.b - cand[j].b;
			// The hue (a, b) counts twice the lightness: a lighter shade of the same hue before another hue.
			const float e = dl * dl + 2.0F * (da * da + db * db);
			if (e < best) {
				best = e;
				trn[i] = static_cast<uint8_t>(j);
			}
		}
	}
}

void VilleJourMonsterTrn(const std::array<SDL_Color, 256> &night, int level, std::array<uint8_t, 256> &trn)
{
	for (int i = 0; i < 256; ++i) trn[i] = static_cast<uint8_t>(i);
	std::array<Lab, 255> cand;
	for (int j = 128; j < 255; ++j) cand[j] = ToLab(night[j]);
	for (int i = 128; i < 255; ++i) {
		Lab want = ToLab(PeopleInTheSun(night[i], level / 2));
		want.a *= 0.85F;
		want.b *= 0.85F;
		float best = 1e30F;
		for (int j = 128; j < 255; ++j) {
			const float dl = want.l - cand[j].l, da = want.a - cand[j].a, db = want.b - cand[j].b;
			const float e = dl * dl + 2.0F * (da * da + db * db);
			if (e < best) {
				best = e;
				trn[i] = static_cast<uint8_t>(j);
			}
		}
	}
}

void VilleJourBlendTable(const std::array<SDL_Color, 256> &night, const std::array<SDL_Color, 256> &palette)
{
	// As GenerateBlendedLookupTable (engine/palette.cpp) does for the town (no
	// colour skipped): the half of two colours, the nearest colour of the palette
	// (the first one at equal distance).
	int r[256], g[256], b[256];
	for (int i = 0; i < 256; ++i) {
		r[i] = palette[i].r;
		g[i] = palette[i].g;
		b[i] = palette[i].b;
	}
	// In three loops the compiler can widen (distances, smallest, first index):
	// 12 ms for the table instead of 24 (lab, same table).
	auto nearest = [&](int br, int bg, int bb) {
		int diff[256];
		for (int k = 0; k < 256; ++k) {
			const int dr = r[k] - br, dg = g[k] - bg, db = b[k] - bb;
			diff[k] = dr * dr + dg * dg + db * db;
		}
		int least = INT32_MAX;
		for (int k = 0; k < 256; ++k) least = diff[k] < least ? diff[k] : least;
		int k = 0;
		while (diff[k] != least) ++k;
		return static_cast<uint8_t>(k);
	};
	for (int i = 0; i < 256; ++i) {
		paletteTransparencyLookup[i][i] = static_cast<uint8_t>(i);
		for (int j = i + 1; j < 256; ++j)
			paletteTransparencyLookup[i][j] = paletteTransparencyLookup[j][i] = nearest((r[i] + r[j]) / 2, (g[i] + g[j]) / 2, (b[i] + b[j]) / 2);
	}
	// The half toward black (the dark boxes of the texts and menus): the half of
	// the NIGHT colour, found among the colours of now. The box looks as at night
	// at any hour (smooth and dark, the text readable), only the town around it
	// is in the sun (lab: noise between neighbours 5.1 against 4.8 at night, 18.2
	// with the night table on the day colours).
	for (int j = 1; j < 256; ++j)
		paletteTransparencyLookup[0][j] = paletteTransparencyLookup[j][0] = nearest((night[0].r + night[j].r) / 2, (night[0].g + night[j].g) / 2, (night[0].b + night[j].b) / 2);
#if DEVILUTIONX_PALETTE_TRANSPARENCY_BLACK_16_LUT
	for (unsigned i = 0; i < 256; ++i) {
		for (unsigned j = 0; j < 256; ++j) {
			const std::uint16_t index = i | (j << 8);
			paletteTransparencyLookupBlack16[index] = paletteTransparencyLookup[0][i] | (paletteTransparencyLookup[0][j] << 8);
		}
	}
#endif
}

int VilleJourWindowsLit(int level)
{
	if (!D.active) return -1;
	return 64 - std::clamp((level - DayFrom) * 64 / (DayTo - DayFrom), 0, 64);
}

const MICROS &VilleJourMicros(Point tile, uint16_t piece)
{
	if (!D.active) return DPieceMicros[piece];
	const int level = VillageDayLevel();
	if (level != D.level) {
		D.level = level;
		Fade(level);
	}
	if (level > DayFrom && tile.x >= 0 && tile.y >= 0 && tile.x < MAXDUNX && tile.y < MAXDUNY) {
		const int16_t i = D.cell[tile.x][tile.y];
		if (i >= 0 && D.piece[tile.x][tile.y] == piece) return D.micros[i];
	}
	return DPieceMicros[piece];
}

} // namespace devilution
