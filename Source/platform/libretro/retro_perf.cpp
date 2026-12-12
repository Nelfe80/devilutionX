#include "platform/libretro/retro_perf.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

#include <fmt/format.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#endif

#include "platform/libretro/retro_frontend.h"

namespace devilution {

namespace {

constexpr const char *Names[PerfSlots] = { "haven_update", "ui_update", "live_group", "game_loop", "draw", "ui_draw", "ini_read",
	"present", "floor", "tiles", "names", "blit", "hv_quetes", "hv_siege", "hv_musique", "hv_village", "hv_anims", "hv_galerie", "hv_events",
	"hv_fantomes", "hv_heros" };

struct Perf {
	bool on = false;
	size_t window = 600; // images par releve (NELFEPLAY_PERF=<n>, 10 au moins ; 1 : 600)
	std::array<uint64_t, PerfSlots> ns {};
	std::array<uint32_t, PerfSlots> calls {};
	std::array<std::vector<uint64_t>, PerfSlots + 1> frames; // dernier : l'image entiere du moteur
	std::array<std::vector<uint32_t>, PerfSlots> callFrames;
	uint64_t resumed = 0;
	uint64_t resumedCycles = 0;
	std::vector<uint64_t> cpuFrames; // temps de processeur du fil du moteur par image (sans les preemptions)
	double cyclesPerNs = 0;
	std::array<uint64_t, PerfMainSlots> mainNs {};
	std::array<std::vector<uint64_t>, PerfMainSlots + 1> mainFrames; // dernier : retro_run entier
	uint64_t mainBegin = 0;
};
constexpr const char *MainNames[PerfMainSlots] = { "main_wait", "main_mix", "main_runtime", "main_network" };

Perf &P()
{
	static Perf perf = [] {
		Perf p;
		const char *env = std::getenv("NELFEPLAY_PERF");
		p.on = env != nullptr && env[0] >= '1' && env[0] <= '9';
		if (p.on && std::atoi(env) >= 10) p.window = static_cast<size_t>(std::atoi(env));
#ifdef _WIN32
		if (p.on) { // cycles du compteur de temps par nanoseconde (QueryThreadCycleTime compte en cycles de ce compteur)
			const auto t0 = std::chrono::steady_clock::now();
			const uint64_t c0 = __rdtsc();
			while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(20)) {
			}
			const uint64_t c1 = __rdtsc();
			const double ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
			p.cyclesPerNs = ns > 0 ? static_cast<double>(c1 - c0) / ns : 0;
		}
#endif
		return p;
	}();
	return perf;
}

std::string Ms(uint64_t ns) { return fmt::format("{:.2f}", static_cast<double>(ns) / 1e6); }

void Line(const char *name, std::vector<uint64_t> &v, const std::vector<uint32_t> *calls);

void ReportMain()
{
	Perf &p = P();
	Line("retro_run", p.mainFrames[PerfMainSlots], nullptr);
	for (int i = 0; i < PerfMainSlots; i++)
		Line(MainNames[i], p.mainFrames[i], nullptr);
	for (auto &v : p.mainFrames) v.clear();
}

void Report()
{
	Perf &p = P();
	auto line = [&](const char *name, std::vector<uint64_t> &v, const std::vector<uint32_t> *calls) {
		if (v.empty()) return;
		uint64_t sum = 0;
		for (uint64_t x : v) sum += x;
		std::vector<uint64_t> s = v;
		std::sort(s.begin(), s.end());
		const uint64_t p95 = s[std::min(s.size() - 1, s.size() * 95 / 100)];
		std::string text = fmt::format("Perf: {} mean {} p95 {} max {} ms", name, Ms(sum / v.size()), Ms(p95), Ms(s.back()));
		if (calls != nullptr) {
			uint64_t n = 0;
			uint32_t most = 0;
			for (uint32_t c : *calls) {
				n += c;
				most = std::max(most, c);
			}
			text += fmt::format(" calls/frame {:.1f} max {}", static_cast<double>(n) / calls->size(), most);
		}
		RetroCoreLogInfo(text);
	};
	line("frame", p.frames[PerfSlots], nullptr);
	line("frame_cpu", p.cpuFrames, nullptr);
	p.cpuFrames.clear();
	for (int i = 0; i < PerfSlots; i++) {
		bool any = false;
		for (uint32_t c : p.callFrames[i]) any = any || c != 0;
		if (any) line(Names[i], p.frames[i], &p.callFrames[i]);
	}
	for (auto &v : p.frames) v.clear();
	for (auto &v : p.callFrames) v.clear();
}

void Line(const char *name, std::vector<uint64_t> &v, const std::vector<uint32_t> *calls)
{
	if (v.empty()) return;
	uint64_t sum = 0;
	for (uint64_t x : v) sum += x;
	std::vector<uint64_t> s = v;
	std::sort(s.begin(), s.end());
	const uint64_t p95 = s[std::min(s.size() - 1, s.size() * 95 / 100)];
	RetroCoreLogInfo(fmt::format("Perf: {} mean {} p95 {} max {} ms", name, Ms(sum / v.size()), Ms(p95), Ms(s.back())));
	(void)calls;
}

} // namespace

void RetroPerfMainAdd(RetroPerfMainSlot slot, uint64_t ns)
{
	Perf &p = P();
	if (p.on) p.mainNs[slot] += ns;
}

void RetroPerfMainBegin()
{
	Perf &p = P();
	if (!p.on) return;
	p.mainNs.fill(0);
	p.mainBegin = RetroPerfNow();
}

void RetroPerfMainEnd()
{
	Perf &p = P();
	if (!p.on || p.mainBegin == 0) return;
	p.mainFrames[PerfMainSlots].push_back(RetroPerfNow() - p.mainBegin);
	for (int i = 0; i < PerfMainSlots; i++) p.mainFrames[i].push_back(p.mainNs[i]);
	p.mainBegin = 0;
	if (p.mainFrames[PerfMainSlots].size() >= p.window) ReportMain();
}

bool RetroPerfOn() { return P().on; }

uint64_t RetroPerfNow()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void RetroPerfAdd(RetroPerfSlot slot, uint64_t ns)
{
	Perf &p = P();
	if (!p.on) return;
	p.ns[slot] += ns;
	p.calls[slot]++;
}

void RetroPerfEngineFrameDone()
{
	Perf &p = P();
	if (!p.on) return;
	const uint64_t now = RetroPerfNow();
	if (p.resumed != 0) {
		p.frames[PerfSlots].push_back(now - p.resumed);
#ifdef _WIN32
		ULONG64 cycles = 0;
		QueryThreadCycleTime(GetCurrentThread(), &cycles);
		if (p.cyclesPerNs > 0) p.cpuFrames.push_back(static_cast<uint64_t>(static_cast<double>(cycles - p.resumedCycles) / p.cyclesPerNs));
#endif
		for (int i = 0; i < PerfSlots; i++) {
			p.frames[i].push_back(p.ns[i]);
			p.callFrames[i].push_back(p.calls[i]);
		}
	}
	p.ns.fill(0);
	p.calls.fill(0);
	if (p.frames[PerfSlots].size() >= p.window) Report();
}

void RetroPerfEngineResumed()
{
	Perf &p = P();
	if (!p.on) return;
	p.resumed = RetroPerfNow();
#ifdef _WIN32
	ULONG64 cycles = 0;
	QueryThreadCycleTime(GetCurrentThread(), &cycles);
	p.resumedCycles = cycles;
#endif
}

} // namespace devilution
