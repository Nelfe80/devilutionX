// NelfePlay (11/12) : test de la partie pure de retro_quetes_jour (lot L2, brique B10). Sans le moteur :
// g++ -std=c++20 -DRETRO_QUETES_JOUR_PUR -ISource test/nelfeplay/retro_quetes_jour_test.cpp Source/platform/libretro/retro_quetes_jour.cpp
#include <cstdio>
#include <set>
#include <string>

#include "platform/libretro/retro_quetes_jour.h"

using namespace devilution::quetes;

static int echecs = 0;
#define VERIFIE(c) do { if (!(c)) { std::printf("ECHEC ligne %d : %s\n", __LINE__, #c); echecs++; } } while (0)

int main()
{
	// Jour de quete : change a 6 h de jeu.
	const int64_t j10 = 10 * JourMs;
	VERIFIE(JourDeQuete(j10 + 6 * HeureMs) == 10);
	VERIFIE(JourDeQuete(j10 + 6 * HeureMs - 1) == 9);
	VERIFIE(JourDeQuete(j10 + 23 * HeureMs) == 10);
	VERIFIE(JourDeQuete(j10 + JourMs + 5 * HeureMs) == 10);
	VERIFIE(JourDeQuete(0) == -1);
	// Semaine : 7 jours, J1 = jour 0.
	VERIFIE(SemaineDeQuete(0) == 0 && SemaineDeQuete(6) == 0 && SemaineDeQuete(7) == 1 && SemaineDeQuete(-1) == -1);
	VERIFIE(JourDeLaSemaine(0) == 1 && JourDeLaSemaine(6) == 7 && JourDeLaSemaine(7) == 1 && JourDeLaSemaine(-1) == 7);
	// Fenetres : 20 h a 5 h passe minuit.
	VERIFIE(DansFenetre(20 * 60, 20 * 60, 5 * 60) && DansFenetre(2 * 60, 20 * 60, 5 * 60) && !DansFenetre(5 * 60, 20 * 60, 5 * 60));
	VERIFIE(!DansFenetre(12 * 60, 20 * 60, 5 * 60) && DansFenetre(19 * 60, 18 * 60, 20 * 60) && !DansFenetre(20 * 60, 18 * 60, 20 * 60));
	VERIFIE(DansFenetre(3, -1, -1));
	VERIFIE(MinuteDeJeu(j10 + 20 * HeureMs + 30 * 60000) == 20 * 60 + 30);
	// Tirage : k distincts, stable, depend de la graine.
	for (int g = 1; g < 200; g++) {
		const auto t = Tirage(Graine("x" + std::to_string(g)), 14, 6);
		std::set<int> s(t.begin(), t.end());
		VERIFIE(t.size() == 6 && s.size() == 6 && *s.rbegin() < 14);
		VERIFIE(t == Tirage(Graine("x" + std::to_string(g)), 14, 6));
	}
	VERIFIE(Tirage(Graine("a"), 14, 6) != Tirage(Graine("b"), 14, 6));
	VERIFIE(Tirage(1, 3, 9).size() == 3);
	// Journalieres : 3 par jour, au moins une de village et une de donjon ; les jours varient.
	const std::vector<bool> village { true, true, false, true, false, false, true, false };
	std::set<std::vector<int>> jours;
	for (int jour = 0; jour < 60; jour++) {
		const auto d = JournalieresDuJour(jour, village);
		VERIFIE(d.size() == 3);
		bool v = false, n = false;
		for (const int i : d) (village[i] ? v : n) = true;
		VERIFIE(v && n);
		VERIFIE(d == JournalieresDuJour(jour, village));
		jours.insert(d);
	}
	VERIFIE(jours.size() >= 10);
	VERIFIE(JournalieresDuJour(3, { true, true }).size() == 2);
	std::printf("retro_quetes_jour : %s (%d echec(s)), %zu tirages de journalieres distincts sur 60 jours\n", echecs ? "ECHEC" : "OK", echecs, jours.size());
	return echecs ? 1 : 0;
}
