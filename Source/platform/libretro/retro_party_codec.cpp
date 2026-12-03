// NelfePlay libretro adaptation. Modified from upstream DevilutionX.
// See docs/NELFEPLAY.md and LICENSE.md.
#include "platform/libretro/retro_party_codec.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>

#include <zlib.h>

namespace devilution::party {
using namespace checkpoint;

namespace {
void PutBlob(Writer &w, const Bytes &bytes)
{
	w.U32(static_cast<uint32_t>(bytes.size()));
	w.Raw(bytes.data(), bytes.size());
}
Bytes GetBlob(Reader &r, size_t limit = MaxBlob)
{
	const uint32_t size = r.U32();
	if (size > limit) throw std::runtime_error("Party record exceeds its limit.");
	Bytes bytes(size);
	r.Raw(bytes.data(), size);
	return bytes;
}
void PutName(Writer &w, const std::string &name)
{
	std::array<uint8_t, 32> fixed {};
	std::memcpy(fixed.data(), name.data(), std::min<size_t>(31, name.size()));
	w.Array(fixed);
}
void PutText(Writer &w, const std::string &text)
{
	const auto size = std::min(text.size(), MaxOwner);
	w.U8(static_cast<uint8_t>(size));
	w.Raw(text.data(), size);
}
std::string GetText(Reader &r)
{
	const uint8_t size = r.U8();
	if (size > MaxOwner) throw std::runtime_error("Invalid party identity.");
	std::string text(size, '\0');
	r.Raw(text.data(), size);
	return text;
}
std::string GetName(Reader &r)
{
	const auto fixed = r.Array<32>();
	if (fixed[31] != 0) throw std::runtime_error("Invalid party hero name.");
	return std::string(reinterpret_cast<const char *>(fixed.data()));
}
} // namespace

Bytes Pack(const char magic[4], const Bytes &raw)
{
	if (raw.size() > MaxRaw) throw std::runtime_error("Party data exceeds its limit.");
	uLongf size = compressBound(static_cast<uLong>(raw.size()));
	Bytes compressed(size);
	if (compress2(compressed.data(), &size, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK)
		throw std::runtime_error("Cannot compress party data.");
	compressed.resize(size);
	Writer w;
	w.Raw(magic, 4);
	w.U32(BundleFormat);
	w.U32(static_cast<uint32_t>(raw.size()));
	w.Array(Hash(raw));
	w.Raw(compressed.data(), compressed.size());
	return w.data;
}

Bytes Unpack(const char magic[4], const Bytes &file)
{
	Reader r { file };
	char found[4];
	r.Raw(found, 4);
	if (std::memcmp(found, magic, 4) != 0 || r.U32() != BundleFormat) throw std::runtime_error("Unsupported party data format.");
	const uint32_t rawSize = r.U32();
	const auto digest = r.Array<32>();
	if (rawSize > MaxRaw) throw std::runtime_error("Party data exceeds its limit.");
	Bytes raw(rawSize);
	uLongf size = rawSize;
	if (uncompress(raw.data(), &size, file.data() + r.offset, static_cast<uLong>(file.size() - r.offset)) != Z_OK || size != rawSize)
		throw std::runtime_error("Party data is corrupted.");
	if (Hash(raw) != digest) throw std::runtime_error("Party data verification failed.");
	return raw;
}

std::string HexDigest(const Digest &digest)
{
	constexpr char Digits[] = "0123456789abcdef";
	std::string text;
	for (uint8_t value : digest) {
		text += Digits[value >> 4];
		text += Digits[value & 15];
	}
	return text;
}

std::string JsonText(const std::string &text)
{
	std::string out = "\"";
	for (unsigned char c : text) {
		if (c == '"' || c == '\\') {
			out += '\\';
			out += static_cast<char>(c);
		} else if (c < 0x20) {
			out += ' ';
		} else {
			out += static_cast<char>(c);
		}
	}
	return out + "\"";
}

const char *ClassName(uint8_t heroClass)
{
	static constexpr const char *Names[] = { "warrior", "rogue", "sorcerer", "monk", "bard", "barbarian" };
	return heroClass < 6 ? Names[heroClass] : "unknown";
}

Bytes EncodeBundle(const Bundle &b)
{
	Writer w;
	w.Raw("NPB3", 4);
	PutText(w, b.branch);
	w.U32(b.generation);
	w.Array(b.build);
	w.Array(b.content);
	w.U8(b.mode);
	for (uint8_t value : { b.game.difficulty, b.game.tickRate, b.game.runInTown, b.game.theoQuest, b.game.cowQuest, b.game.friendlyFire, b.game.fullQuests })
		w.U8(value);
	w.U8(b.hasWorld ? 1 : 0);
	if (b.hasWorld) {
		w.Array(b.checkpoint);
		PutBlob(w, b.manifest);
		w.U8(static_cast<uint8_t>(b.world.size()));
		for (const auto &part : b.world) {
			PutText(w, part.owner);
			PutText(w, part.heritage);
			w.U8(part.slot);
			w.U8(part.seat);
			PutBlob(w, part.metadata);
			PutBlob(w, part.engine);
		}
	}
	w.U8(static_cast<uint8_t>(b.roster.size()));
	for (const auto &entry : b.roster) {
		PutText(w, entry.owner);
		PutText(w, entry.heritage);
		w.U8(entry.seat);
		PutName(w, entry.name);
		w.U8(entry.heroClass);
		w.U8(entry.level);
		PutBlob(w, entry.hero);
		PutBlob(w, entry.stash);
	}
	return Pack("NPAZ", w.data);
}

Bundle DecodeBundle(const Bytes &file)
{
	const Bytes raw = Unpack("NPAZ", file);
	Reader r { raw };
	char magic[4];
	r.Raw(magic, 4);
	// NPAB: nelfeplay.4 (no owners), NPB2: nelfeplay.5 (owners), NPB3: nelfeplay.6 (branch, heritage).
	const bool v3 = std::memcmp(magic, "NPB3", 4) == 0;
	const bool owners = v3 || std::memcmp(magic, "NPB2", 4) == 0;
	if (!owners && std::memcmp(magic, "NPAB", 4) != 0) throw std::runtime_error("Not a NelfePlay group bundle.");
	Bundle b;
	if (v3) b.branch = GetText(r);
	b.generation = r.U32();
	b.build = r.Array<32>();
	b.content = r.Array<32>();
	b.mode = r.U8();
	b.game.difficulty = r.U8();
	b.game.tickRate = r.U8();
	b.game.runInTown = r.U8();
	b.game.theoQuest = r.U8();
	b.game.cowQuest = r.U8();
	b.game.friendlyFire = r.U8();
	b.game.fullQuests = r.U8();
	if (b.game.difficulty > 2 || b.game.tickRate == 0 || b.game.tickRate > 50) throw std::runtime_error("Invalid bundle game settings.");
	b.hasWorld = r.U8() != 0;
	if (b.hasWorld) {
		b.checkpoint = r.Array<16>();
		b.manifest = GetBlob(r, 4096);
		const uint8_t count = r.U8();
		if (count < 2 || count > 4) throw std::runtime_error("Invalid bundle world.");
		for (uint8_t i = 0; i < count; ++i) {
			WorldPart part;
			if (owners) part.owner = GetText(r);
			if (v3) part.heritage = GetText(r);
			part.slot = r.U8();
			part.seat = r.U8();
			part.metadata = GetBlob(r, 4096);
			part.engine = GetBlob(r, MaxFileSize);
			if (part.slot != i || part.seat < 1 || part.seat > 4) throw std::runtime_error("Invalid bundle world slot.");
			b.world.push_back(std::move(part));
		}
	}
	const uint8_t entries = r.U8();
	for (uint8_t i = 0; i < entries; ++i) {
		RosterEntry entry;
		if (owners) entry.owner = GetText(r);
		if (v3) entry.heritage = GetText(r);
		entry.seat = r.U8();
		entry.name = GetName(r);
		entry.heroClass = r.U8();
		entry.level = r.U8();
		entry.hero = GetBlob(r, 4 * 1024 * 1024);
		entry.stash = GetBlob(r, 8 * 1024 * 1024);
		if (entry.seat < 1 || entry.seat > 4 || entry.heroClass > 5 || entry.hero.empty()) throw std::runtime_error("Invalid bundle roster.");
		b.roster.push_back(std::move(entry));
	}
	r.End();
	return b;
}

Bytes EncodePackage(const SeatPackage &p)
{
	Writer w;
	w.Raw("NPS3", 4);
	w.U8((p.resume ? 1 : 0) | (p.hero ? 2 : 0));
	if (p.hero) {
		PutText(w, p.hero->owner);
		PutText(w, p.hero->heritage);
		w.U8(p.hero->seat);
		PutName(w, p.hero->name);
		w.U8(p.hero->heroClass);
		w.U8(p.hero->level);
		PutBlob(w, p.hero->hero);
		PutBlob(w, p.hero->stash);
	}
	if (p.resume) {
		w.Array(p.checkpoint);
		PutBlob(w, p.manifest);
		PutBlob(w, p.metadata);
		PutBlob(w, p.engine);
	}
	return Pack("NPSZ", w.data);
}

SeatPackage DecodePackage(const Bytes &file)
{
	const Bytes raw = Unpack("NPSZ", file);
	Reader r { raw };
	char magic[4];
	r.Raw(magic, 4);
	if (std::memcmp(magic, "NPS3", 4) != 0) throw std::runtime_error("Invalid seat package.");
	SeatPackage p;
	const uint8_t flags = r.U8();
	p.resume = (flags & 1) != 0;
	if ((flags & 2) != 0) {
		RosterEntry entry;
		entry.owner = GetText(r);
		entry.heritage = GetText(r);
		entry.seat = r.U8();
		entry.name = GetName(r);
		entry.heroClass = r.U8();
		entry.level = r.U8();
		entry.hero = GetBlob(r, 4 * 1024 * 1024);
		entry.stash = GetBlob(r, 8 * 1024 * 1024);
		if (entry.heroClass > 5 || entry.hero.empty()) throw std::runtime_error("Invalid seat hero.");
		p.hero = std::move(entry);
	}
	if (p.resume) {
		p.checkpoint = r.Array<16>();
		p.manifest = GetBlob(r, 4096);
		p.metadata = GetBlob(r, 4096);
		p.engine = GetBlob(r, MaxFileSize);
	}
	r.End();
	return p;
}

Bytes EncodePart(const SeatPart &p)
{
	Writer w;
	w.Raw("NPP3", 4);
	w.Array(p.checkpoint);
	w.U8(p.slot);
	PutText(w, p.hero.owner);
	PutText(w, p.hero.heritage);
	w.U8(p.hero.seat);
	PutName(w, p.hero.name);
	w.U8(p.hero.heroClass);
	w.U8(p.hero.level);
	PutBlob(w, p.hero.hero);
	PutBlob(w, p.hero.stash);
	PutBlob(w, p.manifest);
	PutBlob(w, p.metadata);
	PutBlob(w, p.engine);
	return Pack("NPPZ", w.data);
}

SeatPart DecodePart(const Bytes &file)
{
	const Bytes raw = Unpack("NPPZ", file);
	Reader r { raw };
	char magic[4];
	r.Raw(magic, 4);
	if (std::memcmp(magic, "NPP3", 4) != 0) throw std::runtime_error("Invalid seat part.");
	SeatPart p;
	p.checkpoint = r.Array<16>();
	p.slot = r.U8();
	p.hero.owner = GetText(r);
	p.hero.heritage = GetText(r);
	p.hero.seat = r.U8();
	p.hero.name = GetName(r);
	p.hero.heroClass = r.U8();
	p.hero.level = r.U8();
	p.hero.hero = GetBlob(r, 4 * 1024 * 1024);
	p.hero.stash = GetBlob(r, 8 * 1024 * 1024);
	p.manifest = GetBlob(r, 4096);
	p.metadata = GetBlob(r, 4096);
	p.engine = GetBlob(r, MaxFileSize);
	r.End();
	if (p.slot > 3 || p.hero.seat < 1 || p.hero.seat > 4 || p.hero.heroClass > 5 || p.hero.hero.empty()) throw std::runtime_error("Invalid seat part identity.");
	return p;
}

std::string SanitizeName(const std::string &name)
{
	std::string out;
	for (unsigned char c : name) {
		if (out.size() >= 15) break;
		if (std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '!' || c == '\'' || c == '(' || c == ')' || c == '[' || c == ']')
			out += static_cast<char>(c);
	}
	return out;
}

} // namespace devilution::party
