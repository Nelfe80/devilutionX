// NelfePlay (11/12) : contenu du lot L2 des quetes du havre (CATALOGUE_QUETES_HAVRE.md §3.2, §7, §8) : recolte (B4) et
// journalieres (B10). Modified from upstream DevilutionX: see docs/NELFEPLAY.md. Moteur : retro_quetes.cpp (commun aux
// lots), points au sol : retro_recolte.cpp, jour de quete et tirages : retro_quetes_jour.cpp.
//
// Ecarts au catalogue (dits dans la carte DevilutionX) :
// - HAV-CAI-02 (marques dans le donjon) et HAV-GIL-03 (trois coups : cellier, croix, chapelle) ne sont PAS codees ici ;
// - ADR-02 : pas de mort qui sort de terre a la recolte (zone de combat B11 = lot L5, branche a part) ;
// - TRE-06 : la benediction (+5 % de defense un jour) attend une brique d'effets temporaires : or et experience ;
// - journalieres codees : D-01, D-02, D-04, D-06, D-07 ; D-03 (livraison puis squelettes), D-05 (unique du jour, B3 = L3),
//   D-08 (objet d'une categorie du jour) restent a faire ; D-09 (Celia) attend Hellfire (le havre passe --diablo) ;
//   D-02 livre toujours Ogden, Griswold et Cain (pas encore « selon l'heure ») ;
// - partage de la recolte au groupe : il faut un canal de groupe (API), propose dans la carte, rien de code.

#include "platform/libretro/retro_quetes_def.h"

#include <string_view>

#include "utils/language.h"

namespace devilution {
namespace quetes {

namespace {

constexpr int H(int heures, int minutes = 0) { return heures * 60 + minutes; }

} // namespace

const std::vector<Def> &Lot2()
{
	static const std::vector<Def> defs = {
		// HAV-GAR-01 Les herbes du verger : 5 herbes parmi 6 points du verger (5 poussent chaque jour), le bouillon de Garda.
		{ .id = "gar01", .code = "HAV-GAR-01", .giver = "garda", .kind = HavenQuestKind::Simple, .minLevel = 1, .type = Type::Recolte,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 5, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 100, .xp = 200, .rewardItem = nullptr, .service = Service::Bouillon, .etal = Etal::Aucun,
		    .champ = "verger", .actifs = 5 },
		// HAV-ADR-02 Les champignons etranges : 6 champignons luisants pres des tombes, de 20 h a 5 h de jeu ; 3 philtres.
		{ .id = "adr02", .code = "HAV-ADR-02", .giver = "adria", .kind = HavenQuestKind::Simple, .minLevel = 4, .type = Type::Recolte,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 6, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 0, .xp = 800, .rewardItem = "Potion of Mana", .service = Service::Aucun, .etal = Etal::Aucun,
		    .champ = "tombes", .actifs = 6, .fenetreDe = H(20), .fenetreA = H(5), .rewardCount = 3 },
		// HAV-TRE-06 Le registre des tombes : relever 5 noms parmi 8 tombes ; un cierge reste sur chaque tombe relevee.
		{ .id = "tre06", .code = "HAV-TRE-06", .giver = "tremain", .kind = HavenQuestKind::Simple, .minLevel = 5, .type = Type::Examen,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 5, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 150, .xp = 900, .rewardItem = nullptr, .service = Service::Aucun, .etal = Etal::Aucun, .champ = "steles" },
	};
	return defs;
}

// Reserve des journalieres (§7), ordre fixe (le tirage du jour en depend).
const std::vector<Def> &Journalieres()
{
	static const std::vector<Def> defs = {
		// HAV-D-01 Garda : 5 herbes aux points du jour.
		{ .id = "d01", .code = "HAV-D-01", .giver = "garda", .kind = HavenQuestKind::Daily, .minLevel = 1, .type = Type::Recolte,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 5, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 60, .xp = 150, .rewardItem = nullptr, .service = Service::Aucun, .etal = Etal::Aucun,
		    .champ = "verger", .actifs = 5, .journaliere = true, .village = true },
		// HAV-D-02 Pepin : 3 flacons a 3 habitants.
		{ .id = "d02", .code = "HAV-D-02", .giver = "pepin", .kind = HavenQuestKind::Daily, .minLevel = 2, .type = Type::Livraison,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 0, .chanceStep = 0, .itemPerKill = false,
		    .recipients = { "ogden", "griswold", "cain" }, .gold = 60, .xp = 200, .rewardItem = nullptr, .service = Service::Aucun,
		    .etal = Etal::Aucun, .journaliere = true, .village = true },
		// HAV-D-04 Adria : 6 champignons de la nuit (apres HAV-ADR-02).
		{ .id = "d04", .code = "HAV-D-04", .giver = "adria", .kind = HavenQuestKind::Daily, .minLevel = 4, .type = Type::Recolte,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 6, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 80, .xp = 400, .rewardItem = "Potion of Mana", .service = Service::Aucun, .etal = Etal::Aucun,
		    .champ = "tombes", .actifs = 6, .fenetreDe = H(20), .fenetreA = H(5), .journaliere = true, .village = true, .prerequis = "adr02" },
		// HAV-D-06 Ogden : 10 monstres des etages 1 a 4 (heros de niveau 1 a 8).
		{ .id = "d06", .code = "HAV-D-06", .giver = "ogden", .kind = HavenQuestKind::Daily, .minLevel = 1, .type = Type::Chasse,
		    .family = {}, .unique = nullptr, .kills = 10, .items = 0, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 80, .xp = 300, .rewardItem = nullptr, .service = Service::Aucun, .etal = Etal::Aucun,
		    .journaliere = true, .village = false, .maxLevel = 8, .etageMin = 1, .etageMax = 4 },
		// HAV-D-07 Tremain : allumer 4 cierges autour de la croix, au crepuscule (18 h a 20 h de jeu).
		{ .id = "d07", .code = "HAV-D-07", .giver = "tremain", .kind = HavenQuestKind::Daily, .minLevel = 3, .type = Type::Examen,
		    .family = {}, .unique = nullptr, .kills = 0, .items = 4, .chanceStep = 0, .itemPerKill = false, .recipients = {},
		    .gold = 50, .xp = 150, .rewardItem = nullptr, .service = Service::Aucun, .etal = Etal::Aucun,
		    .champ = "cierges", .fenetreDe = H(18), .fenetreA = H(20), .journaliere = true, .village = true },
	};
	return defs;
}

const std::vector<Def> &Toutes()
{
	static const std::vector<Def> all = [] {
		std::vector<Def> v = Lot1(); // L1 d'abord : ses actions de sujets restent les memes
		for (const Def &d : Lot2()) v.push_back(d);
		for (const Def &d : Journalieres()) v.push_back(d);
		return v;
	}();
	return all;
}

// Les champs du lot L2 (cases de la ville relevees sur la carte native, outil ville.py, 11/12).
const ChampDef *TrouverChamp(std::string_view id)
{
	static const std::vector<ChampDef> champs = {
		// Le verger : l'herbe sous les arbres a l'ouest de la maison de Gillian.
		{ "verger", "town", { { 34, 69 }, { 37, 70 }, { 33, 72 }, { 39, 72 }, { 36, 75 }, { 38, 76 } },
		    { "nelfeplay\\recolte\\herbe_a", "nelfeplay\\recolte\\herbe_b", "nelfeplay\\recolte\\herbe_c" }, 96, 150, nullptr, 64, false },
		// Pieds des tombes du cimetiere (allees entre les rangs de stèles, la croix 37,23 et les cierges laisses libres).
		{ "tombes", "town",
		    { { 34, 17 }, { 37, 17 }, { 39, 17 }, { 33, 19 }, { 36, 19 }, { 38, 19 }, { 34, 21 }, { 39, 21 }, { 33, 23 }, { 34, 25 },
		        { 36, 25 }, { 39, 25 }, { 35, 27 }, { 38, 27 } },
		    { "nelfeplay\\recolte\\champignon_a", "nelfeplay\\recolte\\champignon_b", "nelfeplay\\recolte\\champignon_c" }, 96, 160, nullptr, 64, false },
		// Huit stèles du cimetiere (cases pleines) : le heros lit depuis l'allee ; un cierge y reste.
		{ "steles", "town", { { 34, 18 }, { 37, 18 }, { 33, 20 }, { 37, 20 }, { 35, 22 }, { 38, 22 }, { 34, 26 }, { 37, 26 } }, {}, 64, 150,
		    "nelfeplay\\recolte\\cierge", 64, true },
		// Quatre cierges autour de la croix de Canace.
		{ "cierges", "town", { { 36, 21 }, { 35, 23 }, { 39, 23 }, { 38, 25 } }, { "nelfeplay\\recolte\\cierge_eteint" }, 64, 150,
		    "nelfeplay\\recolte\\cierge", 64, false },
	};
	for (const ChampDef &c : champs)
		if (id == c.id) return &c;
	return nullptr;
}

namespace {

struct Ligne {
	const char *key;
	const char *en;
	const char *fr;
	const char *es;
};

// Repliques marquees [voix] : nelfeplay\voices\q_<id>_prise.wav, q_<id>_rendu.wav, q_<id>_<habitant>.wav, q_<id>_p<n>.wav
// (anglais, a generer) ; sans fichier, le texte defile seul.
constexpr Ligne Lignes[] = {
	// Champs (survol)
	{ "verger.nom", "Orchard herb", "Herbe du verger", "Hierba del huerto" },
	{ "verger.aide", "Pick it", "Cueillir", "Recoger" },
	{ "tombes.nom", "Strange mushroom", "Champignon étrange", "Hongo extraño" },
	{ "tombes.aide", "Pick it gently", "Cueillir sans toucher la pierre", "Recoger sin tocar la piedra" },
	{ "steles.nom", "Gravestone", "Stèle", "Lápida" },
	{ "steles.aide", "Read the name", "Relever le nom", "Leer el nombre" },
	{ "cierges.nom", "Candle", "Cierge", "Cirio" },
	{ "cierges.aide", "Light it", "Allumer", "Encender" },
	// HAV-GAR-01
	{ "gar01.title", "Herbs of the Orchard", "Les herbes du verger", "Las hierbas del huerto" },
	{ "gar01.take", // [voix] GAR
	    "The broth won't make itself. Go to the orchard, west of Gillian's house, and bring me five herbs. Only what the frost left standing. Pick it gently.",
	    "Le bouillon ne se fera pas tout seul. Va au verger, à l'ouest de la maison de Gillian, et rapporte-moi cinq herbes. Seulement ce que le gel a laissé debout. Cueille-les doucement.",
	    "El caldo no se hará solo. Ve al huerto, al oeste de la casa de Gillian, y tráeme cinco hierbas. Solo lo que la helada dejó en pie. Recógelas con cuidado." },
	{ "gar01.wait", "Herbs {}/5. Under the trees, west of Gillian's house.", "Herbes {}/5. Sous les arbres, à l'ouest de la maison de Gillian.",
	    "Hierbas {}/5. Bajo los árboles, al oeste de la casa de Gillian." },
	{ "gar01.back", // [voix] GAR
	    "Good, green and not yellow. Come by every day: there will always be a pot of broth for you.",
	    "Bien, du vert et pas du jaune. Passe chaque jour : il y aura toujours une marmite de bouillon pour toi.",
	    "Bien, verde y no amarillo. Pásate cada día: siempre habrá una olla de caldo para ti." },
	{ "gar01.go", "Pick herbs in the orchard, west of Gillian's house ({}/5).", "Cueillez des herbes au verger, à l'ouest de la maison de Gillian ({}/5).",
	    "Recoge hierbas en el huerto, al oeste de la casa de Gillian ({}/5)." },
	{ "gar01.ret", "Bring the herbs to Garda, in the kitchen of the Rising Sun.", "Rapportez les herbes à Garda, dans la cuisine du Soleil Levant.",
	    "Lleva las hierbas a Garda, en la cocina del Sol Naciente." },
	{ "gar01.done", "Garda keeps a pot of broth for you.", "Garda vous garde une marmite de bouillon.", "Garda te guarda una olla de caldo." },
	{ "gar01.item", "Orchard herb", "Herbe du verger", "Hierba del huerto" },
	{ "svc.bouillon.title", "Garda's broth", "Le bouillon de Garda", "El caldo de Garda" },
	{ "svc.bouillon.give", "Three bowls. Drink them warm.", "Trois bols. Bois-les chauds.", "Tres cuencos. Bébelos calientes." },
	// HAV-ADR-02
	{ "adr02.title", "Strange Mushrooms", "Les champignons étranges", "Los hongos extraños" },
	{ "adr02.take", // [voix] ADR
	    "Something grows by the graves at night. Pale caps that glow, only between dusk and the small hours. Bring me six, and do not touch the stones. The ones that glow only when you do not look. Be patient.",
	    "Quelque chose pousse près des tombes, la nuit. Des chapeaux pâles qui luisent, seulement entre le soir et le petit matin. Rapporte-m'en six, et ne touche pas les pierres. Ceux qui luisent seulement quand on ne les regarde pas. Sois patient.",
	    "Algo crece junto a las tumbas por la noche. Sombreros pálidos que brillan, solo entre el anochecer y la madrugada. Tráeme seis, y no toques las piedras. Los que brillan solo cuando no los miras. Ten paciencia." },
	{ "adr02.wait", "Mushrooms {}/6. They glow by the graves from eight in the evening to five in the morning.",
	    "Champignons {}/6. Ils luisent près des tombes de vingt heures à cinq heures du matin.",
	    "Hongos {}/6. Brillan junto a las tumbas de las ocho de la tarde a las cinco de la mañana." },
	{ "adr02.back", // [voix] ADR
	    "Six. Still cold from the earth. These will make a fine philtre. Take three, and come back when the moon is up: I will want more.",
	    "Six. Encore froids de la terre. Ils feront un bon philtre. Prends-en trois, et reviens quand la lune sera levée : j'en voudrai d'autres.",
	    "Seis. Aún fríos de la tierra. Harán un buen filtro. Toma tres, y vuelve cuando salga la luna: querré más." },
	{ "adr02.go", "Pick glowing mushrooms by the graves, between 20:00 and 05:00 ({}/6).", "Cueillez les champignons luisants près des tombes, entre 20 h et 5 h ({}/6).",
	    "Recoge los hongos luminosos junto a las tumbas, entre las 20:00 y las 05:00 ({}/6)." },
	{ "adr02.ret", "Bring the mushrooms to Adria, at her hut.", "Rapportez les champignons à Adria, à sa cabane.", "Lleva los hongos a Adria, a su cabaña." },
	{ "adr02.done", "Adria brews her philtres with the mushrooms of the graves.", "Adria prépare ses philtres avec les champignons des tombes.",
	    "Adria prepara sus filtros con los hongos de las tumbas." },
	{ "adr02.item", "Strange mushroom", "Champignon étrange", "Hongo extraño" },
	// HAV-TRE-06
	{ "tre06.title", "The Register of Graves", "Le registre des tombes", "El registro de las tumbas" },
	{ "tre06.take", // [voix] TRE
	    "The register of the graves burned with the old chapel. Walk among the stones by the cross and read me five names. Names do not rest unless someone says them.",
	    "Le registre des tombes a brûlé avec l'ancienne chapelle. Marche parmi les stèles, près de la croix, et relève-moi cinq noms. Les noms ne reposent pas si personne ne les dit.",
	    "El registro de las tumbas ardió con la vieja capilla. Camina entre las lápidas, junto a la cruz, y anótame cinco nombres. Los nombres no descansan si nadie los dice." },
	{ "tre06.wait", "Names {}/5. The gravestones stand around the cross.", "Noms {}/5. Les stèles se dressent autour de la croix.",
	    "Nombres {}/5. Las lápidas están alrededor de la cruz." },
	{ "tre06.back", // [voix] TRE
	    "Five names. I will write them again, and say them at the evening office. A candle burns on each stone you read.",
	    "Cinq noms. Je les écrirai de nouveau, et je les dirai à l'office du soir. Un cierge brûle sur chaque stèle que tu as lue.",
	    "Cinco nombres. Los escribiré de nuevo y los diré en el oficio de la tarde. Una vela arde en cada lápida que leíste." },
	{ "tre06.go", "Read the names on the gravestones around the cross ({}/5).", "Relevez les noms des stèles autour de la croix ({}/5).",
	    "Lee los nombres de las lápidas alrededor de la cruz ({}/5)." },
	{ "tre06.ret", "Bring the names to Tremain, in the cathedral.", "Rapportez les noms à Tremain, dans la cathédrale.", "Lleva los nombres a Tremain, en la catedral." },
	{ "tre06.done", "The names of the graves are written again.", "Les noms des tombes sont de nouveau écrits.", "Los nombres de las tumbas vuelven a estar escritos." },
	{ "tre06.item", "Name", "Nom", "Nombre" },
	// Les huit steles (noms crees pour le havre ; la phrase est celle d'un habitant qui s'en souvient) [voix]
	{ "tre06.p0", "Aldric, miller. Griswold: \"He ground the whole valley's grain. Never once late.\"",
	    "Aldric, meunier. Griswold : « Il moulait le grain de toute la vallée. Jamais en retard. »",
	    "Aldric, molinero. Griswold: «Molía el grano de todo el valle. Nunca llegó tarde.»" },
	{ "tre06.p1", "Maren and her two sons. Pepin: \"The fever took them in one winter. I had nothing left to give.\"",
	    "Maren et ses deux fils. Pepin : « La fièvre les a pris en un hiver. Je n'avais plus rien à donner. »",
	    "Maren y sus dos hijos. Pepin: «La fiebre se los llevó en un invierno. Ya no me quedaba nada que dar.»" },
	{ "tre06.p2", "Osric, bell-ringer. Ogden: \"He drank at my counter every Sunday after the bells. A good man.\"",
	    "Osric, sonneur. Ogden : « Il buvait à mon comptoir chaque dimanche, après les cloches. Un brave homme. »",
	    "Osric, campanero. Ogden: «Bebía en mi barra cada domingo, después de las campanas. Un buen hombre.»" },
	{ "tre06.p3", "Elsbeth, weaver. Gillian: \"She taught me to mend. Grandmother still wears her shawl.\"",
	    "Elsbeth, tisserande. Gillian : « Elle m'a appris à repriser. Grand-mère porte encore son châle. »",
	    "Elsbeth, tejedora. Gillian: «Me enseñó a remendar. La abuela aún lleva su chal.»" },
	{ "tre06.p4", "Tobin, shepherd. Farnham: \"We were boys together. He'd laugh at me now.\"",
	    "Tobin, berger. Farnham : « On était gamins ensemble. Il se moquerait bien de moi, aujourd'hui. »",
	    "Tobin, pastor. Farnham: «Fuimos niños juntos. Hoy se reiría de mí.»" },
	{ "tre06.p5", "A stone with no name, only a carved boat. Cain: \"A traveller. The sea is a long way from here.\"",
	    "Une pierre sans nom, seulement une barque gravée. Cain : « Un voyageur. La mer est bien loin d'ici. »",
	    "Una piedra sin nombre, solo una barca tallada. Cain: «Un viajero. El mar queda muy lejos de aquí.»" },
	{ "tre06.p6", "Hedda, midwife. Garda: \"Half the village came into the world through her hands.\"",
	    "Hedda, sage-femme. Garda : « La moitié du village est venue au monde entre ses mains. »",
	    "Hedda, partera. Garda: «Medio pueblo vino al mundo en sus manos.»" },
	{ "tre06.p7", "Brother Anselm, of the old chapel. Tremain: \"He kept the register before me. He would want it kept.\"",
	    "Frère Anselme, de l'ancienne chapelle. Tremain : « Il tenait le registre avant moi. Il voudrait qu'on le tienne. »",
	    "Hermano Anselmo, de la vieja capilla. Tremain: «Llevaba el registro antes que yo. Querría que se siguiera llevando.»" },
	// HAV-D-01
	{ "d01.title", "The Day's Herbs", "Les herbes du jour", "Las hierbas del día" },
	{ "d01.take", // [voix] GAR
	    "Same pot, new day. Five herbs from the orchard. Bring me green, not yellow.", "Même marmite, nouveau jour. Cinq herbes du verger. Rapporte-moi du vert, pas du jaune.",
	    "Misma olla, nuevo día. Cinco hierbas del huerto. Tráeme verde, no amarillo." },
	{ "d01.wait", "Herbs {}/5. They grow back every morning.", "Herbes {}/5. Elles repoussent chaque matin.", "Hierbas {}/5. Vuelven a crecer cada mañana." },
	{ "d01.back", // [voix] GAR
	    "That'll do for today. Here, for your trouble.", "Ça ira pour aujourd'hui. Tiens, pour ta peine.", "Con esto basta por hoy. Toma, por las molestias." },
	{ "d01.go", "Pick today's herbs in the orchard ({}/5).", "Cueillez les herbes du jour au verger ({}/5).", "Recoge las hierbas del día en el huerto ({}/5)." },
	{ "d01.ret", "Bring today's herbs to Garda.", "Rapportez les herbes du jour à Garda.", "Lleva las hierbas del día a Garda." },
	{ "d01.done", "Garda has her herbs for today. Back tomorrow.", "Garda a ses herbes pour aujourd'hui. À demain.", "Garda tiene sus hierbas de hoy. Hasta mañana." },
	{ "d01.item", "Orchard herb", "Herbe du verger", "Hierba del huerto" },
	// HAV-D-02
	{ "d02.title", "Pepin's Rounds", "La tournée de Pepin", "La ronda de Pepin" },
	{ "d02.take", // [voix] PEP
	    "Three flasks today: Ogden, Griswold and Cain. Same as yesterday, same as tomorrow.", "Trois flacons aujourd'hui : Ogden, Griswold et Cain. Comme hier, comme demain.",
	    "Tres frascos hoy: Ogden, Griswold y Cain. Como ayer, como mañana." },
	{ "d02.wait", "Still {} flask(s) to deliver: {}.", "Encore {} flacon(s) à remettre : {}.", "Aún quedan {} frasco(s) por entregar: {}." },
	{ "d02.back", // [voix] PEP
	    "All delivered? You save my old knees. Here.", "Tout est remis ? Tu épargnes mes vieux genoux. Tiens.", "¿Todo entregado? Le ahorras a mis viejas rodillas. Toma." },
	{ "d02.go", "Deliver Pepin's flasks of the day ({}/{}). Still waiting: {}.", "Remettez les flacons du jour de Pepin ({}/{}). Attendent encore : {}.",
	    "Entrega los frascos del día de Pepin ({}/{}). Aún esperan: {}." },
	{ "d02.ret", "Every flask is delivered. Go back to Pepin.", "Tous les flacons sont remis. Retournez voir Pepin.", "Todos los frascos están entregados. Vuelve con Pepin." },
	{ "d02.done", "Pepin's rounds are done for today.", "La tournée de Pepin est faite pour aujourd'hui.", "La ronda de Pepin está hecha por hoy." },
	{ "d02.topic", "Pepin's flask", "Le flacon de Pepin", "El frasco de Pepin" },
	{ "d02.to.ogden", // [voix] OGD
	    "For my back? Pepin knows me too well.", "Pour mon dos ? Pepin me connaît trop bien.", "¿Para mi espalda? Pepin me conoce demasiado bien." },
	{ "d02.to.griswold", // [voix] GRI
	    "Burn salve. He's right, I keep forgetting it.", "Du baume pour les brûlures. Il a raison, je l'oublie toujours.", "Bálsamo para quemaduras. Tiene razón, siempre lo olvido." },
	{ "d02.to.cain", // [voix] CAIN
	    "Drops for my old eyes. The letters grow smaller every year.", "Des gouttes pour mes vieux yeux. Les lettres rapetissent chaque année.",
	    "Gotas para mis viejos ojos. Las letras se hacen más pequeñas cada año." },
	// HAV-D-04
	{ "d04.title", "Mushrooms of the Night", "Les champignons de la nuit", "Los hongos de la noche" },
	{ "d04.take", // [voix] ADR
	    "The graves have grown more of them. Six again. Only at night. Only if you listen.", "Les tombes en ont fait pousser d'autres. Six encore. Seulement la nuit. Seulement si tu écoutes.",
	    "Las tumbas han hecho crecer más. Seis otra vez. Solo de noche. Solo si escuchas." },
	{ "d04.wait", "Mushrooms {}/6. By the graves, from 20:00 to 05:00.", "Champignons {}/6. Près des tombes, de 20 h à 5 h.", "Hongos {}/6. Junto a las tumbas, de 20:00 a 05:00." },
	{ "d04.back", // [voix] ADR
	    "Good. One philtre for you, the rest for the cauldron.", "Bien. Un philtre pour toi, le reste pour le chaudron.", "Bien. Un filtro para ti, el resto para el caldero." },
	{ "d04.go", "Pick tonight's mushrooms by the graves, 20:00 to 05:00 ({}/6).", "Cueillez les champignons de la nuit près des tombes, de 20 h à 5 h ({}/6).",
	    "Recoge los hongos de esta noche junto a las tumbas, de 20:00 a 05:00 ({}/6)." },
	{ "d04.ret", "Bring the mushrooms to Adria.", "Rapportez les champignons à Adria.", "Lleva los hongos a Adria." },
	{ "d04.done", "Adria has her mushrooms for tonight.", "Adria a ses champignons pour cette nuit.", "Adria tiene sus hongos para esta noche." },
	{ "d04.item", "Strange mushroom", "Champignon étrange", "Hongo extraño" },
	// HAV-D-06
	{ "d06.title", "The Cellar Again", "Encore le cellier", "Otra vez la bodega" },
	{ "d06.take", // [voix] OGD
	    "The cellar again. They never learn. Ten of them, anywhere in the first four levels of the labyrinth.",
	    "Encore le cellier. Ils n'apprennent jamais. Dix d'entre eux, n'importe où dans les quatre premiers niveaux du labyrinthe.",
	    "Otra vez la bodega. Nunca aprenden. Diez de ellos, en cualquier parte de los cuatro primeros niveles del laberinto." },
	{ "d06.wait", "Monsters {}/10, levels 1 to 4 of the labyrinth.", "Monstres {}/10, niveaux 1 à 4 du labyrinthe.", "Monstruos {}/10, niveles 1 a 4 del laberinto." },
	{ "d06.back", // [voix] OGD
	    "Quiet tonight, then. Here's your due.", "Ce sera calme ce soir, alors. Voici ton dû.", "Esta noche habrá calma, entonces. Aquí tienes lo tuyo." },
	{ "d06.go", "Kill monsters on levels 1 to 4 of the labyrinth ({}/10).", "Tuez des monstres aux niveaux 1 à 4 du labyrinthe ({}/10).",
	    "Mata monstruos en los niveles 1 a 4 del laberinto ({}/10)." },
	{ "d06.ret", "Go back to Ogden at the Rising Sun.", "Retournez voir Ogden au Soleil Levant.", "Vuelve con Ogden al Sol Naciente." },
	{ "d06.done", "Ogden's cellar is quiet for today.", "Le cellier d'Ogden est calme pour aujourd'hui.", "La bodega de Ogden está tranquila por hoy." },
	{ "d06.unit", "Monsters", "Monstres", "Monstruos" },
	// HAV-D-07
	{ "d07.title", "Candles Before the Bell", "Les cierges avant la cloche", "Los cirios antes de la campana" },
	{ "d07.take", // [voix] TRE
	    "Four candles around the cross, at dusk, between six and eight. Light them before the bell.",
	    "Quatre cierges autour de la croix, au crépuscule, entre six et huit heures. Allume-les avant la cloche.",
	    "Cuatro cirios alrededor de la cruz, al anochecer, entre las seis y las ocho. Enciéndelos antes de la campana." },
	{ "d07.wait", "Candles {}/4, around the cross, from 18:00 to 20:00.", "Cierges {}/4, autour de la croix, de 18 h à 20 h.", "Cirios {}/4, alrededor de la cruz, de 18:00 a 20:00." },
	{ "d07.back", // [voix] TRE
	    "I saw them from the door. Thank you. The dead see them too, I think.", "Je les ai vus depuis la porte. Merci. Les morts les voient aussi, je crois.",
	    "Los vi desde la puerta. Gracias. Los muertos también los ven, creo." },
	{ "d07.go", "Light the candles around the cross, 18:00 to 20:00 ({}/4).", "Allumez les cierges autour de la croix, de 18 h à 20 h ({}/4).",
	    "Enciende los cirios alrededor de la cruz, de 18:00 a 20:00 ({}/4)." },
	{ "d07.ret", "Go back to Tremain in the cathedral.", "Retournez voir Tremain dans la cathédrale.", "Vuelve con Tremain en la catedral." },
	{ "d07.done", "The candles burn around the cross tonight.", "Les cierges brûlent autour de la croix, ce soir.", "Los cirios arden alrededor de la cruz esta noche." },
	{ "d07.item", "Candle lit", "Cierge allumé", "Cirio encendido" },
};

int Langue()
{
	static int cached = -1;
	if (cached < 0) {
		const std::string_view code = GetLanguageCode();
		cached = code.starts_with("fr") ? 1 : code.starts_with("es") ? 2 : 0;
	}
	return cached;
}

const Ligne *TrouverLigne(std::string_view key)
{
	for (const Ligne &l : Lignes)
		if (key == l.key) return &l;
	return nullptr;
}

} // namespace

std::string_view TexteTous(std::string_view key)
{
	if (const Ligne *l = TrouverLigne(key); l != nullptr) {
		const int language = Langue();
		return language == 1 ? l->fr : language == 2 ? l->es : l->en;
	}
	return Texte(key);
}

bool TexteTousExiste(std::string_view key)
{
	return TrouverLigne(key) != nullptr || TexteExiste(key);
}

} // namespace quetes
} // namespace devilution
