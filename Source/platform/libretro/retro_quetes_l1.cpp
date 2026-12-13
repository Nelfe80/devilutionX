// NelfePlay (11/12) : contenu du lot L1 des quetes du havre (CATALOGUE_QUETES_HAVRE.md §3.2, §8). Modified from upstream
// DevilutionX: see docs/NELFEPLAY.md. Le moteur est dans retro_quetes.cpp ; ici seulement les quetes et leurs textes.
//
// Ecarts au catalogue (lot L1, sans les briques des lots suivants), dits dans la carte DevilutionX :
// - les uniques de la bande (Pukerat, Shadowbite, Deadeye, Wrathraven) ne sont PAS poses (B3 = lot L3) : s'ils se montrent
//   (uniques natifs de leurs etages), leur objet est sur ; sinon l'objet tombe des monstres de la famille (chance qui monte) ;
// - les recompenses « objet original » (gants, onguent, carquois, marteau, teinture) attendent leurs tables d'objets : elles
//   sont rendues par un SERVICE ou un objet du jeu (potion, elixir), et l'or et l'experience ;
// - la recompense « au choix » d'OGD-02 attend un dialogue a choix personnel (celui du havre passe au vote du groupe) ;
// - les livraisons a Tremain mort se font sans lui (l'autel viendra avec les quetes de Tremain).

#include "platform/libretro/retro_quetes_def.h"

#include <string_view>

#include "utils/language.h"

namespace devilution {
namespace quetes {

const std::vector<Def> &Lot1()
{
	static const std::vector<Def> defs = {
		// HAV-OGD-02 Les clients du fond : 8 Dechus (toute la famille), la bourse d'Ogden (Pukerat, ou un Dechu au hasard).
		{ "ogd02", "HAV-OGD-02", "ogden", HavenQuestKind::Simple, 1, Type::Chasse,
		    { MT_RFALLSP, MT_DFALLSP, MT_YFALLSP, MT_BFALLSP, MT_RFALLSD, MT_DFALLSD, MT_YFALLSD, MT_BFALLSD },
		    "Pukerat the Unclean", 8, 1, 16, false, {}, 150, 300, nullptr, Service::PlatDuJour, Etal::Aucun },
		// HAV-PEP-01 Les remedes de Pepin : quatre flacons.
		{ "pep01", "HAV-PEP-01", "pepin", HavenQuestKind::Simple, 2, Type::Livraison, {}, nullptr, 0, 0, 0, false,
		    { "gillian", "farnham", "wirt", "tremain" }, 100, 400, nullptr, Service::Onguent, Etal::Aucun },
		// HAV-PEP-02 Les charognards : 12 Scavengers, 4 glandes ; l'etal de Pepin s'etend.
		{ "pep02", "HAV-PEP-02", "pepin", HavenQuestKind::Simple, 4, Type::Chasse, { MT_NSCAV, MT_BSCAV, MT_WSCAV, MT_YSCAV },
		    "Shadowbite", 12, 4, 16, false, {}, 250, 900, nullptr, Service::Aucun, Etal::GammePepin },
		// HAV-PEP-03 Les ailes de nuit : 5 glandes de nuit des chauves-souris ; un elixir.
		{ "pep03", "HAV-PEP-03", "pepin", HavenQuestKind::Simple, 6, Type::Chasse, { MT_FIEND, MT_BLINK, MT_GLOOM, MT_FAMILIAR },
		    "Wrathraven", 0, 5, 16, false, {}, 200, 1500, "Elixir of Vitality", Service::Aucun, Etal::Aucun },
		// HAV-GRI-01 Fer noir : 6 fragments des squelettes lourds (capitaines, haches Corpse Axe, Burning Dead, Horror ; chance
		// 25 % puis 50, 75, 100, reglee au banc : la galerie de Gillian en compte une vingtaine) ; ajustement chaque jour.
		{ "gri01", "HAV-GRI-01", "griswold", HavenQuestKind::Simple, 5, Type::Chasse,
		    { MT_WSKELSD, MT_TSKELSD, MT_RSKELSD, MT_XSKELSD, MT_TSKELAX, MT_RSKELAX, MT_XSKELAX }, nullptr, 0, 6, 25, false, {}, 300, 1200, nullptr,
		    Service::Ajustement, Etal::Aucun },
		// HAV-GRI-02 Les archers du choeur : 10 squelettes archers, une pointe chacun ; ratelier d'arcs chez Griswold.
		{ "gri02", "HAV-GRI-02", "griswold", HavenQuestKind::Simple, 6, Type::Chasse, { MT_WSKELBW, MT_TSKELBW, MT_RSKELBW, MT_XSKELBW },
		    "Deadeye", 10, 10, 100, true, {}, 300, 1500, nullptr, Service::Aucun, Etal::RatelierGriswold },
		// HAV-WRT-03 L'etal du fond : 3 objets magiques non identifies ; une piece du jour chez Wirt.
		{ "wrt03", "HAV-WRT-03", "wirt", HavenQuestKind::Simple, 7, Type::Objets, {}, nullptr, 0, 3, 0, false, {}, 0, 2000, nullptr,
		    Service::Aucun, Etal::PieceDuJourWirt },
	};
	return defs;
}

namespace {

struct Ligne {
	const char *key;
	const char *en;
	const char *fr;
	const char *es;
};

// Les repliques des habitants (prise, rendu, livraison) sont dites en anglais (voix a generer, une par cle marquee
// [voix] : nelfeplay\voices\q_<id>_prise.wav, q_<id>_rendu.wav, q_<id>_<habitant>.wav) ; le texte suit la langue du jeu.
constexpr Ligne Lignes[] = {
	// Generiques
	{ "bag_full", "Make room in your bag first.", "Fais d'abord de la place dans ton sac.", "Primero haz sitio en tu bolsa." },
	{ "journal_full", "Your journal is full: 12 quests at most.", "Ton journal est plein : 12 quêtes au plus.",
	    "Tu diario está lleno: 12 misiones como máximo." },
	{ "level", "Come back when you reach level {}.", "Reviens quand tu auras le niveau {}.", "Vuelve cuando tengas el nivel {}." },
	{ "found", "{} ({}/{})", "{} ({}/{})", "{} ({}/{})" },
	{ "kills", "{}: {}/{}", "{} : {}/{}", "{}: {}/{}" },
	{ "complete", "{}: done. Go back to {}.", "{} : c'est fait. Retourne voir {}.", "{}: hecho. Vuelve con {}." },
	{ "reward_gold", "You receive {} gold.", "Tu reçois {} pièces d'or.", "Recibes {} monedas de oro." },
	{ "delivered", "Flask delivered ({}/{}).", "Flacon remis ({}/{}).", "Frasco entregado ({}/{})." },
	// HAV-OGD-02
	{ "ogd02.title", "The Back-Room Guests", "Les clients du fond", "Los clientes del fondo" },
	{ "ogd02.take", // [voix] OGD
	    "They never pay. They never leave. They never stay quiet either. The Fallen creep up from the cathedral and drink my cellar dry. Thin them out for me, eight of them. And their leader, Pukerat, carries a purse that used to be mine.",
	    "Ils ne paient jamais. Ils ne partent jamais. Et ils ne se taisent jamais non plus. Les Déchus remontent de la cathédrale et vident mon cellier. Éclaircis leurs rangs pour moi, huit d'entre eux. Et leur meneur, Pukerat, porte une bourse qui était la mienne.",
	    "Nunca pagan. Nunca se van. Y tampoco se callan nunca. Los Caídos suben desde la catedral y vacían mi bodega. Acaba con ocho de ellos. Y su cabecilla, Pukerat, lleva una bolsa que era mía." },
	{ "ogd02.wait", "The Fallen are still out there ({}/8). And my purse?", "Les Déchus rôdent encore ({}/8). Et ma bourse ?",
	    "Los Caídos siguen ahí ({}/8). ¿Y mi bolsa?" },
	{ "ogd02.back", // [voix] OGD
	    "My purse! Not a coin missing, by some miracle. Take this for your trouble. And from now on, the dish of the day is on the house for you.",
	    "Ma bourse ! Il ne manque pas une pièce, par miracle. Prends ça pour ta peine. Et désormais, le plat du jour est pour la maison.",
	    "¡Mi bolsa! No falta ni una moneda, de milagro. Toma esto por las molestias. Y desde hoy, el plato del día corre por cuenta de la casa." },
	{ "ogd02.go", "Kill Fallen in the labyrinth ({}/8) and bring back Ogden's purse ({}/1). Pukerat the Unclean carries it, or one of his band.",
	    "Tuez des Déchus dans le labyrinthe ({}/8) et rapportez la bourse d'Ogden ({}/1). Pukerat la porte, ou l'un de sa bande.",
	    "Mata Caídos en el laberinto ({}/8) y recupera la bolsa de Ogden ({}/1). La lleva Pukerat, o alguien de su banda." },
	{ "ogd02.ret", "Bring the purse back to Ogden at the Rising Sun.", "Rapportez la bourse à Ogden, au Soleil Levant.",
	    "Lleva la bolsa a Ogden, en el Sol Naciente." },
	{ "ogd02.done", "The back room is quiet again. The dish of the day is on the house.",
	    "L'arrière-salle est de nouveau calme. Le plat du jour vous est offert.", "La trastienda vuelve a estar tranquila. El plato del día es gratis." },
	{ "ogd02.item", "Ogden's purse", "Bourse d'Ogden", "Bolsa de Ogden" },
	{ "ogd02.unit", "Fallen", "Déchus", "Caídos" },
	// HAV-PEP-01
	{ "pep01.title", "Pepin's Remedies", "Les remèdes de Pepin", "Los remedios de Pepin" },
	{ "pep01.take", // [voix] PEP
	    "I have four flasks and no legs left to carry them. One for Gillian, for her grandmother. One for Farnham, though he will curse me for it. One for young Wirt, for his leg. And one for Tremain, at the cathedral. Tell Gillian's grandmother to drink it warm. She never listens to me.",
	    "J'ai quatre flacons et plus les jambes pour les porter. Un pour Gillian, pour sa grand-mère. Un pour Farnham, même s'il va me maudire. Un pour le jeune Wirt, pour sa jambe. Et un pour Tremain, à la cathédrale. Dis à la grand-mère de Gillian de le boire chaud. Elle ne m'écoute jamais.",
	    "Tengo cuatro frascos y ya no tengo piernas para llevarlos. Uno para Gillian, para su abuela. Uno para Farnham, aunque me maldiga por ello. Uno para el joven Wirt, para su pierna. Y uno para Tremain, en la catedral. Dile a la abuela de Gillian que se lo beba caliente. Nunca me hace caso." },
	{ "pep01.wait", "Still {} flask(s) to deliver: {}.", "Encore {} flacon(s) à remettre : {}.", "Aún quedan {} frasco(s) por entregar: {}." },
	{ "pep01.back", // [voix] PEP
	    "All of them? Bless you. Here, take this. And come by each day: I will always have an ointment set aside for you.",
	    "Tous ? Sois béni. Tiens, prends ceci. Et passe chaque jour : j'aurai toujours un onguent de côté pour toi.",
	    "¿Todos? Bendito seas. Toma esto. Y pásate cada día: siempre tendré un ungüento guardado para ti." },
	{ "pep01.go", "Deliver Pepin's flasks ({}/{}). Still waiting: {}.", "Remettez les flacons de Pepin ({}/{}). Attendent encore : {}.",
	    "Entrega los frascos de Pepin ({}/{}). Aún esperan: {}." },
	{ "pep01.ret", "Every flask is delivered. Go back to Pepin.", "Tous les flacons sont remis. Retournez voir Pepin.",
	    "Todos los frascos están entregados. Vuelve con Pepin." },
	{ "pep01.done", "Pepin's remedies reached the whole village.", "Les remèdes de Pepin ont fait le tour du village.",
	    "Los remedios de Pepin han llegado a todo el pueblo." },
	{ "pep01.topic", "Pepin's flask", "Le flacon de Pepin", "El frasco de Pepin" },
	{ "pep01.to.gillian", // [voix] GIL
	    "For Grandmother? Thank Pepin for me. She sleeps better when she has something warm to drink.",
	    "Pour grand-mère ? Remercie Pepin pour moi. Elle dort mieux quand elle a quelque chose de chaud à boire.",
	    "¿Para la abuela? Dale las gracias a Pepin de mi parte. Duerme mejor cuando tiene algo caliente que beber." },
	{ "pep01.to.farnham", // [voix] FAR
	    "Medicine? Bah. Tell Pepin... tell him thanks. Don't tell anyone I said that.",
	    "Un remède ? Bah. Dis à Pepin... dis-lui merci. Et ne raconte à personne que j'ai dit ça.",
	    "¿Medicina? Bah. Dile a Pepin... dile que gracias. No le cuentes a nadie que lo dije." },
	{ "pep01.to.wirt", // [voix] WIRT
	    "For the leg, huh? It still aches when it rains. Tell the old man I'll pay him. Someday.",
	    "Pour la jambe, hein ? Elle me fait encore mal quand il pleut. Dis au vieux que je le paierai. Un jour.",
	    "Para la pierna, ¿eh? Todavía me duele cuando llueve. Dile al viejo que le pagaré. Algún día." },
	{ "pep01.to.tremain", // [voix] TRE
	    "Pepin is kind to think of an old priest. Tell him my hands shake less at the altar these days.",
	    "Pepin est bon de penser à un vieux prêtre. Dis-lui que mes mains tremblent moins à l'autel, ces temps-ci.",
	    "Pepin es amable al pensar en un viejo sacerdote. Dile que estos días mis manos tiemblan menos ante el altar." },
	// HAV-PEP-02
	{ "pep02.title", "The Carrion Eaters", "Les charognards", "Los carroñeros" },
	{ "pep02.take", // [voix] PEP
	    "Scavengers dig in the old graves, and the sickness follows them. Kill a dozen and bring me four of their glands: I can make a strong remedy from them. Shadowbite, the biggest of them, roams the upper floors.",
	    "Les charognards fouillent les vieilles tombes, et la maladie les suit. Tues-en une douzaine et rapporte-moi quatre de leurs glandes : j'en tirerai un remède puissant. Morsure de l'Ombre, le plus gros d'entre eux, rôde dans les premiers étages.",
	    "Los carroñeros escarban en las viejas tumbas, y la enfermedad los sigue. Mata a una docena y tráeme cuatro de sus glándulas: haré con ellas un remedio fuerte. Mordedura de Sombra, el más grande, ronda los primeros pisos." },
	{ "pep02.wait", "Scavengers {}/12, glands {}/4. Careful down there.", "Charognards {}/12, glandes {}/4. Prudence, là-dessous.",
	    "Carroñeros {}/12, glándulas {}/4. Cuidado ahí abajo." },
	{ "pep02.back", // [voix] PEP
	    "Four glands, and fresh! My shelves will be full again. From now on I keep rejuvenation potions and elixirs for you.",
	    "Quatre glandes, et fraîches ! Mes étagères vont se remplir. Désormais, je garde pour toi des potions de régénération et des élixirs.",
	    "¡Cuatro glándulas, y frescas! Mis estantes volverán a llenarse. Desde ahora guardo para ti pociones de rejuvenecimiento y elixires." },
	{ "pep02.go", "Kill Scavengers ({}/12) and bring back their glands ({}/4).", "Tuez des charognards ({}/12) et rapportez leurs glandes ({}/4).",
	    "Mata carroñeros ({}/12) y trae sus glándulas ({}/4)." },
	{ "pep02.ret", "Bring the glands back to Pepin.", "Rapportez les glandes à Pepin.", "Lleva las glándulas a Pepin." },
	{ "pep02.done", "Pepin's shelves are full: rejuvenation potions and elixirs.", "L'étal de Pepin est garni : potions de régénération et élixirs.",
	    "El puesto de Pepin está lleno: pociones de rejuvenecimiento y elixires." },
	{ "pep02.item", "Scavenger gland", "Glande de charognard", "Glándula de carroñero" },
	{ "pep02.unit", "Scavengers", "Charognards", "Carroñeros" },
	// HAV-PEP-03
	{ "pep03.title", "Wings in the Night", "Les ailes de nuit", "Alas en la noche" },
	{ "pep03.take", // [voix] PEP
	    "The bats of the labyrinth carry a gland that makes a black tincture. It hardens the body. Bring me five. Wrathraven leads them, they say.",
	    "Les chauves-souris du labyrinthe portent une glande qui donne une teinture noire. Elle endurcit le corps. Rapporte-m'en cinq. Corbeau du Châtiment les mène, dit-on.",
	    "Los murciélagos del laberinto llevan una glándula que da una tintura negra. Endurece el cuerpo. Tráeme cinco. Dicen que Cuervo de la Ira los guía." },
	{ "pep03.wait", "Night glands {}/5. The bats fly deeper than the Scavengers dig.", "Glandes de nuit {}/5. Les chauves-souris volent plus bas que les charognards ne creusent.",
	    "Glándulas nocturnas {}/5. Los murciélagos vuelan más hondo de lo que cavan los carroñeros." },
	{ "pep03.back", // [voix] PEP
	    "Five glands. I will brew the tincture tonight. Take this elixir, you have earned it.",
	    "Cinq glandes. Je prépare la teinture ce soir. Prends cet élixir, tu l'as bien mérité.",
	    "Cinco glándulas. Prepararé la tintura esta noche. Toma este elixir, te lo has ganado." },
	{ "pep03.go", "Bring back night glands from the bats of the labyrinth ({}/5).", "Rapportez des glandes de nuit des chauves-souris du labyrinthe ({}/5).",
	    "Trae glándulas nocturnas de los murciélagos del laberinto ({}/5)." },
	{ "pep03.ret", "Bring the night glands back to Pepin.", "Rapportez les glandes de nuit à Pepin.", "Lleva las glándulas nocturnas a Pepin." },
	{ "pep03.done", "Pepin brewed his black tincture.", "Pepin a préparé sa teinture noire.", "Pepin preparó su tintura negra." },
	{ "pep03.item", "Night gland", "Glande de nuit", "Glándula nocturna" },
	// HAV-GRI-01
	{ "gri01.title", "Black Iron", "Fer noir", "Hierro negro" },
	{ "gri01.take", // [voix] GRI
	    "The heavy skeletons down there wear black iron. Old iron, older than the cathedral. Bring me six fragments and I'll show you what a forge can do. Black iron rings different. You will hear it.",
	    "Les squelettes lourds, là-dessous, portent du fer noir. Du vieux fer, plus vieux que la cathédrale. Rapporte-moi six fragments et je te montrerai ce qu'une forge sait faire. Le fer noir ne sonne pas pareil. Tu l'entendras.",
	    "Los esqueletos pesados de ahí abajo llevan hierro negro. Hierro viejo, más que la catedral. Tráeme seis fragmentos y te enseñaré lo que puede hacer una forja. El hierro negro suena distinto. Ya lo oirás." },
	{ "gri01.wait", "Black iron, {}/6. The heavy skeletons carry it, captains and axemen.", "Fer noir, {}/6. Les squelettes lourds en portent, capitaines et porteurs de hache.",
	    "Hierro negro, {}/6. Lo llevan los esqueletos pesados, capitanes y hacheros." },
	{ "gri01.back", // [voix] GRI
	    "Listen to that! Black iron. From now on, once a day, I'll true your gear for free. Just ask.",
	    "Écoute-moi ça ! Du fer noir. Désormais, une fois par jour, j'ajuste ton équipement gratuitement. Tu n'as qu'à demander.",
	    "¡Escucha eso! Hierro negro. Desde ahora, una vez al día, te ajusto el equipo gratis. Solo tienes que pedirlo." },
	{ "gri01.go", "Bring back fragments of black iron from the heavy skeletons, captains and axemen ({}/6).",
	    "Rapportez des fragments de fer noir des squelettes lourds, capitaines et porteurs de hache ({}/6).",
	    "Trae fragmentos de hierro negro de los esqueletos pesados, capitanes y hacheros ({}/6)." },
	{ "gri01.ret", "Bring the black iron back to Griswold.", "Rapportez le fer noir à Griswold.", "Lleva el hierro negro a Griswold." },
	{ "gri01.done", "Griswold trues your gear once a day.", "Griswold ajuste votre équipement une fois par jour.", "Griswold ajusta tu equipo una vez al día." },
	{ "gri01.item", "Black iron fragment", "Fragment de fer noir", "Fragmento de hierro negro" },
	// HAV-GRI-02
	{ "gri02.title", "The Choir's Archers", "Les archers du chœur", "Los arqueros del coro" },
	{ "gri02.take", // [voix] GRI
	    "Skeleton archers stand in the choir of the cathedral, as if they were waiting for mass. Put ten of them down and bring me their arrowheads. Deadeye leads them.",
	    "Des squelettes archers se tiennent dans le chœur de la cathédrale, comme s'ils attendaient la messe. Abats-en dix et rapporte-moi leurs pointes de flèches. Œil-Mort les commande.",
	    "Hay esqueletos arqueros en el coro de la catedral, como si esperaran la misa. Derriba a diez y tráeme sus puntas de flecha. Vigota los manda." },
	{ "gri02.wait", "Arrowheads, {}/10. Good steel, wasted on the dead.", "Pointes de flèches, {}/10. Du bon acier, gâché sur des morts.",
	    "Puntas de flecha, {}/10. Buen acero, desperdiciado en los muertos." },
	{ "gri02.back", // [voix] GRI
	    "Ten arrowheads. I'm putting up a rack of bows by the forge. You'll find them in my stock from now on.",
	    "Dix pointes. Je monte un râtelier d'arcs près de la forge. Tu les trouveras désormais dans mon étal.",
	    "Diez puntas. Voy a montar un armero de arcos junto a la forja. Desde ahora los encontrarás en mi puesto." },
	{ "gri02.go", "Put down skeleton archers and bring back their arrowheads ({}/10).",
	    "Abattez des squelettes archers et rapportez leurs pointes de flèches ({}/10).",
	    "Derriba esqueletos arqueros y trae sus puntas de flecha ({}/10)." },
	{ "gri02.ret", "Bring the arrowheads back to Griswold.", "Rapportez les pointes de flèches à Griswold.", "Lleva las puntas de flecha a Griswold." },
	{ "gri02.done", "Griswold's rack of bows is open.", "Le râtelier d'arcs de Griswold est ouvert.", "El armero de arcos de Griswold está abierto." },
	{ "gri02.item", "Arrowhead", "Pointe de flèche", "Punta de flecha" },
	{ "gri02.unit", "Skeleton archers", "Squelettes archers", "Esqueletos arqueros" },
	// HAV-WRT-03
	{ "wrt03.title", "The Back Stall", "L'étal du fond", "El puesto del fondo" },
	{ "wrt03.take", // [voix] WIRT
	    "Want to see what I keep under the counter? Bring me three things you can't name. Unidentified, magic, the real stuff. I do not sell what you ask for. I sell what you will need.",
	    "Tu veux voir ce que je garde sous le comptoir ? Apporte-moi trois choses que tu ne sais pas nommer. Non identifiées, magiques, du vrai. Je ne vends pas ce que tu demandes. Je vends ce dont tu auras besoin.",
	    "¿Quieres ver lo que guardo bajo el mostrador? Tráeme tres cosas que no sepas nombrar. Sin identificar, mágicas, de verdad. No vendo lo que pides. Vendo lo que vas a necesitar." },
	{ "wrt03.wait", "Three unidentified magic items. You have {} in your bag.", "Trois objets magiques non identifiés. Tu en as {} dans ton sac.",
	    "Tres objetos mágicos sin identificar. Tienes {} en tu bolsa." },
	{ "wrt03.back", // [voix] WIRT
	    "Not bad. Not bad at all. Fine, the back stall is open to you. A new piece every day.",
	    "Pas mal. Pas mal du tout. Bon, l'étal du fond t'est ouvert. Une nouvelle pièce chaque jour.",
	    "Nada mal. Nada mal. Vale, el puesto del fondo está abierto para ti. Una pieza nueva cada día." },
	{ "wrt03.go", "Bring Wirt three unidentified magic items ({}/3 in your bag).", "Apportez à Wirt trois objets magiques non identifiés ({}/3 dans votre sac).",
	    "Lleva a Wirt tres objetos mágicos sin identificar ({}/3 en tu bolsa)." },
	{ "wrt03.ret", "You carry three unidentified magic items. Go and see Wirt.", "Vous portez trois objets magiques non identifiés. Allez voir Wirt.",
	    "Llevas tres objetos mágicos sin identificar. Ve a ver a Wirt." },
	{ "wrt03.done", "Wirt's back stall: a new piece every day.", "L'étal du fond de Wirt : une nouvelle pièce chaque jour.",
	    "El puesto del fondo de Wirt: una pieza nueva cada día." },
	// Services (B15)
	{ "svc.plat.title", "Dish of the day", "Plat du jour", "Plato del día" },
	{ "svc.plat.give", "Garda made stew. Eat, you look like a ghost.", "Garda a fait un ragoût. Mange, tu as une mine de fantôme.",
	    "Garda ha hecho estofado. Come, pareces un fantasma." },
	{ "svc.onguent.title", "Pepin's ointment", "L'onguent de Pepin", "El ungüento de Pepin" },
	{ "svc.onguent.give", "Here is today's. Use it well.", "Voici celui du jour. Fais-en bon usage.", "Aquí tienes el de hoy. Úsalo bien." },
	{ "svc.ajuste.title", "True my gear", "Ajuster mon équipement", "Ajustar mi equipo" },
	{ "svc.ajuste.give", "There. Good as new. Better, even.", "Voilà. Comme neuf. Mieux, même.", "Listo. Como nuevo. Mejor, incluso." },
	{ "svc.used", "Come back tomorrow.", "Reviens demain.", "Vuelve mañana." },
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

} // namespace

std::string_view Texte(std::string_view key)
{
	for (const Ligne &l : Lignes) {
		if (key != l.key) continue;
		const int language = Langue();
		return language == 1 ? l.fr : language == 2 ? l.es : l.en;
	}
	return key;
}

bool TexteExiste(std::string_view key)
{
	for (const Ligne &l : Lignes)
		if (key == l.key) return true;
	return false;
}

} // namespace quetes
} // namespace devilution
