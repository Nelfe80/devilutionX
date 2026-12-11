// NelfePlay (11/12) : quetes du havre, lot L2, brique B10 (jour, semaine, heure de jeu, tirages semés). Modified from
// upstream DevilutionX: see docs/NELFEPLAY.md. Contrat : retro_quetes_jour.h.
#include "platform/libretro/retro_quetes_jour.h"

#include <algorithm>
#include <numeric>
#include <string>

#ifndef RETRO_QUETES_JOUR_PUR
#include "platform/libretro/retro_village.h"
#endif

namespace devilution {
namespace quetes {

namespace {
int64_t FloorDiv(int64_t a, int64_t b)
{
	int64_t q = a / b;
	if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
	return q;
}
} // namespace

int JourDeQuete(int64_t gameMs)
{
	return static_cast<int>(FloorDiv(gameMs - RemiseMs, JourMs));
}

int SemaineDeQuete(int jour)
{
	return static_cast<int>(FloorDiv(jour, 7));
}

int JourDeLaSemaine(int jour)
{
	return static_cast<int>(jour - FloorDiv(jour, 7) * 7) + 1;
}

int MinuteDeJeu(int64_t gameMs)
{
	const int64_t ms = ((gameMs % JourMs) + JourMs) % JourMs;
	return static_cast<int>(ms / 60000);
}

bool DansFenetre(int minute, int de, int a)
{
	if (de < 0 || a < 0 || de == a) return true;
	if (de < a) return minute >= de && minute < a;
	return minute >= de || minute < a; // passe minuit (20 h a 5 h)
}

uint32_t Graine(std::string_view texte)
{
	uint32_t h = 2166136261U;
	for (const char ch : texte) h = (h ^ static_cast<uint8_t>(ch)) * 16777619U;
	return h == 0 ? 1U : h;
}

std::vector<int> Tirage(uint32_t graine, int n, int k)
{
	std::vector<int> ordre(std::max(0, n));
	std::iota(ordre.begin(), ordre.end(), 0);
	uint32_t s = graine == 0 ? 0x9E3779B9U : graine;
	const auto suivant = [&s]() {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return s;
	};
	for (int i = 0; i < 4; i++) suivant(); // les graines voisines (jours qui se suivent) divergent
	k = std::clamp(k, 0, n);
	for (int i = 0; i < k; i++) {
		const int j = i + static_cast<int>(suivant() % static_cast<uint32_t>(n - i));
		std::swap(ordre[i], ordre[j]);
	}
	ordre.resize(k);
	return ordre;
}

std::vector<int> JournalieresDuJour(int jour, const std::vector<bool> &village, int proposees)
{
	const int n = static_cast<int>(village.size());
	const std::vector<int> melange = Tirage(Graine("journalieres#" + std::to_string(jour)), n, n);
	std::vector<int> choix;
	const auto prendre = [&](int genre) { // 1 village, 0 donjon, -1 tout
		for (const int i : melange) {
			if (static_cast<int>(choix.size()) >= proposees) return;
			if (std::find(choix.begin(), choix.end(), i) != choix.end()) continue;
			if (genre >= 0 && village[i] != (genre == 1)) continue;
			choix.push_back(i);
			if (genre >= 0) return;
		}
	};
	prendre(1);
	prendre(0);
	while (static_cast<int>(choix.size()) < std::min(proposees, n)) {
		const size_t avant = choix.size();
		prendre(-1);
		if (choix.size() == avant) break;
	}
	std::sort(choix.begin(), choix.end());
	return choix;
}

} // namespace quetes

#ifndef RETRO_QUETES_JOUR_PUR
int RetroQuetesJour()
{
	const int64_t ms = VillageGameMs();
	return ms < 0 ? -1 : quetes::JourDeQuete(ms);
}

int RetroQuetesSemaine()
{
	const int jour = RetroQuetesJour();
	return jour < 0 ? -1 : quetes::SemaineDeQuete(jour);
}

int RetroQuetesMinute()
{
	const int64_t ms = VillageGameMs();
	return ms < 0 ? -1 : quetes::MinuteDeJeu(ms);
}
#endif

} // namespace devilution
