#include "village_ui.h"
#include "popup.h"
#include "../render/villager_render.h"
#include "../world/plots.h"
#include "../world/sites.h"
#include "../sim/quest_book.h"

#include <math.h>
#include <raymath.h>
#include <stdio.h>
#include <string.h>

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 132, 122, 106, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };
static const Color WARM      = { 236, 170, 96, 255 };

/* ------------------------------------------------------------------- names */

/* The sim sees to it that `name % VILLAGE_NAMES` is unique in a settlement. */
static const char *const NAMES[2][VILLAGE_NAMES] = {
    { "Konrad", "Albrecht", "Veit", "Jost", "Heinz", "Lorenz", "Ulrich", "Matthes", "Wendel", "Kilian", "Burkhard", "Eckart",
      "Dietrich", "Gerold", "Hannes", "Ruprecht", "Sebald", "Tilman", "Volkmar", "Wolfram", "Götz", "Emmerich", "Lutz", "Radulf",
      "Anshelm", "Balthasar", "Degenhard", "Eberhard", "Florian", "Gernot", "Hartmut", "Ingolf", "Jörg", "Kunz", "Leonhard", "Markwart",
      "Nikolaus", "Ortwin", "Poldi", "Rainald", "Sigmund", "Theobald", "Utz", "Vinzenz", "Wieland", "Hinrich", "Oswald", "Gisbert" },
    { "Else", "Agnes", "Barbara", "Dorothea", "Edda", "Friederun", "Gisela", "Hedwig", "Irmgard", "Jutta", "Klara", "Liesel",
      "Mechthild", "Notburga", "Ottilie", "Richild", "Sieglinde", "Trude", "Ursel", "Walburga", "Adelheid", "Berta", "Kunigunde", "Hilda",
      "Apollonia", "Brigitta", "Christina", "Demut", "Elsbeth", "Felicitas", "Gertrud", "Hiltrud", "Ida", "Juliana", "Katharina", "Lucia",
      "Margret", "Nelda", "Oda", "Petronella", "Regina", "Susanna", "Thekla", "Uta", "Veronika", "Wiltrud", "Afra", "Gudrun" },
};

static const char *const TRADES[JOB_COUNT][2] = {
    [JOB_CHILD]      = { "Kind", "Kind" },
    [JOB_FARMER]     = { "Bauer", "Bäuerin" },
    [JOB_CARPENTER]  = { "Zimmermann", "Zimmerin" },
    [JOB_WOODCUTTER] = { "Holzfäller", "Holzfällerin" },
    [JOB_HERBALIST]  = { "Kräutersammler", "Kräuterfrau" },
    [JOB_WATCH]      = { "Wächter", "Wächterin" },
    [JOB_PRIEST]     = { "Kaplan", "Betschwester" },
    [JOB_WASHER]     = { "Wasserträger", "Wäscherin" },
    [JOB_ELDER]      = { "auf dem Altenteil", "auf dem Altenteil" },
    [JOB_SMITH]      = { "Schmied", "Schmiedin" },
    [JOB_INNKEEPER]  = { "Wirt", "Wirtin" },
    [JOB_LIBRARIAN]  = { "Bibliothekar", "Bibliothekarin" },
    [JOB_MERCHANT]   = { "Händler", "Händlerin" },
    [JOB_WEAVER]     = { "Weber", "Weberin" },
};

const char *ui_villager_name(const VillageState *v, u32 who) { return NAMES[v->who[who].female != 0][v->who[who].name % VILLAGE_NAMES]; }
const char *ui_villager_trade(const Villager *p) { return TRADES[p->job < JOB_COUNT ? p->job : 0][p->female != 0]; }

/* ------------------------------------------------------- who they are */

static const char *const KIN_WORD[KIN_COUNT][2] = {
    [KIN_CHILD]   = { "Sohn", "Tochter" },
    [KIN_SIBLING] = { "Bruder", "Schwester" },
    [KIN_PARTNER] = { "Mann", "Frau" },
};

static const char *other_name(u8 name, u8 female) { return NAMES[female != 0][name % VILLAGE_NAMES]; }

/* "Hagenheim", for any settlement by its cell. */
static const char *settlement_name(const SimState *sim, i32 cx, i32 cz, char *out, u32 size)
{
    Site s = world_site(sim->world_seed, cx, cz);
    if (!site_is_settlement(&s)) { snprintf(out, size, "dem Nachbarort"); return out; }
    world_settlement_name(&s, out, size);
    return out;
}

static const char *site_word(u8 kind)
{
    switch ((SiteKind)kind) {
    case SITE_RUIN:   return "Ruine";
    case SITE_CRYPT:  return "Krypta";
    case SITE_CAVE:   return "Höhle";
    case SITE_CASTLE: return "Burg";
    default:          return "Stelle";
    }
}

/* "im Norden", seen from a point. */
static const char *direction(fx from_x, fx from_z, fx to_x, fx to_z)
{
    static const char *const WIND[8] = { "im Süden", "im Südosten", "im Osten", "im Nordosten", "im Norden", "im Nordwesten", "im Westen", "im Südwesten" };
    float a = atan2f(fx_to_float(to_x - from_x), fx_to_float(to_z - from_z));   /* 0 = +z */
    int k = (int)floorf(a / (PI / 4.0f) + 0.5f);
    return WIND[(k % 8 + 8) % 8];
}

/* ----------------------------------------------------------------- errands */

/* What the errand is called in the journal. */
void ui_errand_title(const SimState *sim, const Errand *e, char *out, size_t size)
{
    char town[40];
    switch ((ErrandKind)e->kind) {
    case ERRAND_HUNT:   snprintf(out, size, "Biester am Zaun"); break;
    case ERRAND_LETTER: snprintf(out, size, "Ein Brief nach %s", settlement_name(sim, e->to_x, e->to_z, town, sizeof town)); break;
    case ERRAND_LOST:   snprintf(out, size, "Vermisst: %s", other_name(e->about_name, e->about_female)); break;
    case ERRAND_PEACE:  snprintf(out, size, "Ein Wort an %s", other_name(e->about_name, e->about_female)); break;
    case ERRAND_GROUND: snprintf(out, size, "Das Rudel im Wald"); break;
    default:            snprintf(out, size, "Ein Auftrag"); break;
    }
}

/* What to do now, for the tracker. */
void ui_errand_goal(const SimState *sim, const Errand *e, char *out, size_t size)
{
    char home[40], town[40];
    settlement_name(sim, e->cell_x, e->cell_z, home, sizeof home);
    const char *giver = other_name(e->giver_name, e->giver_female);
    if (e->step == ERRAND_DONE) { snprintf(out, size, "%s hat sich bedankt.", giver); return; }
    if (e->step == ERRAND_FAILED) { snprintf(out, size, "Daraus wird nichts mehr."); return; }
    if (e->step == ERRAND_BACK) { snprintf(out, size, "Kehre zu %s nach %s zurück", giver, home); return; }
    switch ((ErrandKind)e->kind) {
    case ERRAND_HUNT:   snprintf(out, size, "Erschlage Biester bei %s (%u/%u)", home, (unsigned)e->count, (unsigned)e->wanted); break;
    case ERRAND_LETTER: snprintf(out, size, "Gib den Brief der Wache von %s", settlement_name(sim, e->to_x, e->to_z, town, sizeof town)); break;
    case ERRAND_LOST: {
        Site s = world_site(sim->world_seed, e->to_x, e->to_z);
        snprintf(out, size, "Sieh in der %s %s von %s nach", site_word(s.kind), direction(e->home_x, e->home_z, e->at_x, e->at_z), home);
        break;
    }
    case ERRAND_PEACE:  snprintf(out, size, "Sprich in %s mit %s", home, other_name(e->about_name, e->about_female)); break;
    case ERRAND_GROUND: snprintf(out, size, "Räum den Jagdgrund %s von %s aus", direction(e->home_x, e->home_z, e->at_x, e->at_z), home); break;
    default: out[0] = 0; break;
    }
}

/* The giver asks. */
static void say_offer(const SimState *sim, const Errand *e, char *out, size_t size)
{
    char town[40];
    switch ((ErrandKind)e->kind) {
    case ERRAND_HUNT:
        snprintf(out, size, "Nachts kommen sie bis an die Zäune. Erschlag mir %u von den Biestern hier in der Nähe, dann schlafe ich wieder. %u Gold, mehr habe ich nicht.",
                 (unsigned)e->wanted, (unsigned)e->gold);
        break;
    case ERRAND_LETTER:
        snprintf(out, size, "Trag diesen Brief nach %s. Gib ihn der Wache dort, die kennt jeden. Wenn du zurück bist, gebe ich dir %u Gold.",
                 settlement_name(sim, e->to_x, e->to_z, town, sizeof town), (unsigned)e->gold);
        break;
    case ERRAND_LOST: {
        Site s = world_site(sim->world_seed, e->to_x, e->to_z);
        const char *kin = KIN_WORD[e->about % KIN_COUNT][e->about_female != 0];
        snprintf(out, size, "%s %s, %s %s, ist zur %s %s gegangen und nicht zurückgekommen. Seit Tagen schon. Sieh nach, ich bitte dich. %u Gold, alles, was ich habe.",
                 e->about_female ? "Meine" : "Mein", kin, e->about_female ? "die" : "der", other_name(e->about_name, e->about_female),
                 site_word(s.kind), direction(e->home_x, e->home_z, e->at_x, e->at_z), (unsigned)e->gold);
        break;
    }
    case ERRAND_PEACE:
        snprintf(out, size, "Ich habe mich mit %s zerstritten, und es frisst mich auf. Geh hin und sag, dass es mir leid tut. Ich selbst bringe es nicht über die Lippen.",
                 other_name(e->about_name, e->about_female));
        break;
    case ERRAND_GROUND:
        snprintf(out, size, "%s hat sich ein Rudel eingenistet%s. Solange es da ist, geht keiner mehr Holz holen. Räum es aus, und es soll dein Schaden nicht sein.",
                 direction(e->home_x, e->home_z, e->at_x, e->at_z), e->secret == WORLD_ENCOUNTER_ELITE ? ", und ein Großes führt es an" : "");
        out[0] = 'I';   /* "Im Norden" */
        break;
    default: out[0] = 0; break;
    }
}

static void say_waiting(const Errand *e, char *out, size_t size)
{
    static const char *const LINES[ERRAND_KIND_COUNT] = {
        [ERRAND_HUNT]   = "Ich höre sie noch heulen. Du bist noch nicht fertig.",
        [ERRAND_LETTER] = "Hast du den Brief noch? Gut. Pass auf, dass er nicht nass wird.",
        [ERRAND_LOST]   = "Hast du etwas gefunden? Nein? Dann geh, bitte, geh.",
        [ERRAND_PEACE]  = "Hast du schon mit ihr gesprochen? Oder mit ihm? Ich halte das nicht mehr lange aus.",
        [ERRAND_GROUND] = "Das Rudel ist noch da. Ich sehe ihre Spuren jeden Morgen am Zaun.",
    };
    snprintf(out, size, "%s", LINES[e->kind < ERRAND_KIND_COUNT ? e->kind : 0] ? LINES[e->kind] : "Und?");
}

static const char *found_text(const Errand *e);

static void say_report(const SimState *sim, const Errand *e, char *out, size_t size)
{
    const char *about = other_name(e->about_name, e->about_female);
    switch ((ErrandKind)e->kind) {
    case ERRAND_HUNT:   snprintf(out, size, "Ich habe sie heulen hören, und dann nicht mehr. Hier, dein Gold. Das vergesse ich dir nicht."); break;
    case ERRAND_GROUND: snprintf(out, size, "Das Rudel ist fort? Dann holen wir morgen wieder Holz. Hier, nimm das, es lag lange in meiner Truhe."); break;
    case ERRAND_LETTER:
        snprintf(out, size, e->secret == LETTER_DEBT ? "Nächsten Sommer, sagt er? Der Lump. Na, du kannst nichts dafür. Hier, wie versprochen."
                          : e->secret == LETTER_LOVE ? "Er hat ihn gelesen? Hat er... etwas gesagt? Nein? Gut. Gut. Hier, nimm. Und kein Wort zu niemandem."
                                                     : "Angekommen? Dann weiß sie es jetzt. Hier, wie versprochen.");
        break;
    case ERRAND_LOST:
        if (e->outcome == ERRAND_OUTCOME_KEPT) snprintf(out, size, "Nichts? Gar nichts? ... Danke, dass du gesucht hast. Ich warte weiter.");
        else if (e->secret == FOUND_DEAD) snprintf(out, size, "(%s) Das ist das Amulett von %s. Dann ist es also wahr. Danke, dass du es mir sagst und nicht der Wind.", found_text(e), about);
        else if (e->secret == FOUND_HERMIT) snprintf(out, size, "(%s) %s lebt? Und will nicht heim? ... So war es immer schon. Hier, für deine Mühe. Und danke.", found_text(e), about);
        else snprintf(out, size, "(%s) Nur der Hut? Dann gibt es noch Hoffnung. Hier, für deine Mühe.", found_text(e));
        break;
    case ERRAND_PEACE:
        snprintf(out, size, e->outcome == ERRAND_OUTCOME_KIND ? "Wirklich? Dann gehe ich heute Abend hinüber. Du hast mir einen Stein vom Herzen genommen."
                          : e->outcome == ERRAND_OUTCOME_THREAT ? "Wir grüßen uns wieder, aber dabei schaut man auf den Boden. Was hast du gesagt?"
                                                                : "Nicht? Dann eben nicht. Danke, dass du es versucht hast.");
        break;
    default: out[0] = 0; break;
    }
    (void)sim;
}

/* What you find at the site, said as the giver's report opens. */
static const char *found_text(const Errand *e)
{
    static const char *const FOUND[FOUND_COUNT] = {
        [FOUND_DEAD]   = "Zwischen den Steinen liegen Knochen, und ein Amulett mit einem Namen.",
        [FOUND_HERMIT] = "In der Ruine sitzt jemand am Feuer und will nicht mitkommen. Er lässt grüßen.",
        [FOUND_HAT]    = "Nur ein Hut, nass vom Tau. Keine Spur sonst.",
    };
    return e->kind == ERRAND_LOST ? FOUND[e->secret % FOUND_COUNT] : NULL;
}

static void say_letter(const SimState *sim, const Errand *e, char *out, size_t size)
{
    const char *giver = other_name(e->giver_name, e->giver_female);
    char home[40];
    settlement_name(sim, e->cell_x, e->cell_z, home, sizeof home);
    switch ((Letter)e->secret) {
    case LETTER_DEBT:
        snprintf(out, size, "Von %s aus %s? Der will sein Geld. Sag, er bekommt es, wenn der Fluss rückwärts fließt. Na gut, nächsten Sommer.", giver, home);
        break;
    case LETTER_LOVE:
        snprintf(out, size, "Ein Brief von %s? Und gesiegelt mit Wachs und einem Herz? Ich weiß, für wen der ist. Rot wird das Gesicht trotzdem werden.", giver);
        break;
    default:
        snprintf(out, size, "Aus %s? Ich gebe ihn weiter, ich weiß, wem er gehört. Sag %s, hier ist alles beim Alten. Meistens.", home, giver);
        break;
    }
}

static void say_plea(const Errand *e, char *out, size_t size)
{
    const char *giver = other_name(e->giver_name, e->giver_female);
    const char *it = e->giver_female ? "ihr" : "ihm", *one = e->giver_female ? "sie" : "er";
    switch ((ErrandOutcome)e->outcome) {
    case ERRAND_OUTCOME_KIND:   snprintf(out, size, "%s schickt dich? ... Es tut %s leid? Na. Mir auch, wenn ich ehrlich bin. Sag, %s soll heute Abend kommen.", giver, it, one); break;
    case ERRAND_OUTCOME_THREAT: snprintf(out, size, "Schon gut, schon gut! Ich vertrage mich mit %s. Nimm den Stab runter.", giver); break;
    default:                    snprintf(out, size, "Leid tut es %s? Das soll %s mir selbst sagen. Und jetzt geh.", it, one); break;
    }
}

static const char *const DAYTIME[24] = {
    "Mitternacht", "tiefe Nacht", "tiefe Nacht", "tiefe Nacht", "vor dem Morgen", "früher Morgen", "Morgen", "Morgen",
    "Vormittag", "Vormittag", "Vormittag", "Vormittag", "Mittag", "Nachmittag", "Nachmittag", "Nachmittag",
    "Nachmittag", "Nachmittag", "Abend", "Abend", "Abend", "später Abend", "Nacht", "Nacht",
};

/* -------------------------------------------------------- over their heads */

#define NAME_RANGE  7.0f
#define WORDS_RANGE 16.0f
#define CALL_RANGE  6.0f

static const char *const GOOD_WORD[GOOD_COUNT] = {
    [GOOD_GRAIN] = "Korn", [GOOD_WOOD] = "Holz", [GOOD_PLANKS] = "Bretter", [GOOD_TOOLS] = "Werkzeug",
    [GOOD_HERBS] = "Kräuter", [GOOD_CLOTH] = "Tuch", [GOOD_ALE] = "Bier", [GOOD_IRON] = "Eisen", [GOOD_PELTS] = "Felle",
};
/* "2 Sack Korn" */
static const char *const GOOD_UNIT[GOOD_COUNT][2] = {
    [GOOD_GRAIN] = { "Sack Korn", "Sack Korn" },       [GOOD_WOOD] = { "Klafter Holz", "Klafter Holz" },
    [GOOD_PLANKS] = { "Brett", "Bretter" },             [GOOD_TOOLS] = { "Werkzeug", "Werkzeuge" },
    [GOOD_HERBS] = { "Bund Kräuter", "Bund Kräuter" }, [GOOD_CLOTH] = { "Ballen Tuch", "Ballen Tuch" },
    [GOOD_ALE] = { "Krug Bier", "Krüge Bier" },        [GOOD_IRON] = { "Barren Eisen", "Barren Eisen" },
    [GOOD_PELTS] = { "Fell", "Felle" },
};
static const char *const PRICE_TALK[3] = { "%s kostet jetzt %d Heller, stell dir vor.", "%d Heller? Für %s? Wucher!", "Wer kann sich noch %s leisten?" };
static const char *const WILD_TALK[3] = { "In den Wald geht keiner mehr, nicht bei dem, was da herumläuft.", "Ohne Holz kein Feuer, und ohne Mut kein Holz.", "Wenn einer die Biester vertreibt, fällen wir wieder." };

static const char *const SMALL_TALK[4][8] = {
    [TALK_PLAIN]   = { "Es riecht nach Regen.", "Hast du den Eimer gesehen?", "Die Hühner legen schlecht.", "Mein Rücken, sag ich dir.",
                       "So, so.", "Der Weg gehört ausgebessert.", "Morgen vielleicht.", "Wenn du meinst." },
    [TALK_WARM]    = { "Komm heute Abend herüber!", "Das hast du gut gemacht.", "Weißt du noch, damals am Fluss?", "Ich habe dir Brot aufgehoben.",
                       "Du bringst mich zum Lachen!", "Auf dich ist Verlass.", "Schön, dass du da bist.", "Erzähl weiter!" },
    [TALK_QUARREL] = { "Du schuldest mir zwei Hühner!", "Das sagst gerade du!", "Immer bleibt es an mir hängen!", "Lügner bleibt Lügner!",
                       "Komm mir nicht so!", "Dein Zaun steht auf meinem Land!", "Geh mir aus den Augen!", "Ach, halt den Mund!" },
    [TALK_PEACE]   = { "Es tut mir leid.", "Vergessen wir das mit dem Huhn.", "Ich war im Unrecht.", "Schlag ein.",
                       "Mir tut es auch leid.", "Lass uns neu anfangen.", "Na komm her.", "Ich hab dich vermisst." },
};

/* What one says about their own trade, or what is going on. */
static const char *plain_words(const SimState *sim, const VillageState *v, u32 who, u32 pick)
{
    const Villager *p = &v->who[who];
    static const char *const TRADE[JOB_COUNT] = {
        [JOB_FARMER]     = "Das Korn steht dünn dieses Jahr.",
        [JOB_CARPENTER]  = "Beim Müller ist der Balken durch.",
        [JOB_WOODCUTTER] = "Am Waldrand liegen Spuren, so groß wie Teller.",
        [JOB_HERBALIST]  = "Der Baldrian blüht schon.",
        [JOB_WATCH]      = "Am Osttor hat heute Nacht etwas gekratzt.",
        [JOB_PRIEST]     = "Zur Andacht kommen immer weniger.",
        [JOB_WASHER]     = "Der Brunnen schmeckt nach Eisen.",
        [JOB_SMITH]      = "Die Esse frisst Holz wie nichts.",
        [JOB_INNKEEPER]  = "Gestern hat wieder einer angeschrieben.",
        [JOB_LIBRARIAN]  = "Die Mäuse fressen die Chroniken.",
        [JOB_MERCHANT]   = "Salz wird teurer, sag ich dir.",
        [JOB_WEAVER]     = "Blaues Garn habe ich keins mehr.",
        [JOB_CHILD]      = "Fang mich doch!",
        [JOB_ELDER]      = "Früher war der Wald heller.",
    };
    switch (pick % 4u) {
    case 0:  return TRADE[p->job < JOB_COUNT ? p->job : 0] ? TRADE[p->job] : SMALL_TALK[TALK_PLAIN][0];
    case 1: {   /* the dearest good of the day */
        int dear = -1;
        for (int g = 0; g < GOOD_COUNT; ++g)
            if (v->market.price[g] * 4 > GOOD_BASE[g] * 5 && (dear < 0 || v->market.price[g] * GOOD_BASE[dear] > v->market.price[dear] * GOOD_BASE[g])) dear = g;
        if (dear >= 0) {
            u32 k = pick / 4u % 3u;
            if (k == 0) return TextFormat(PRICE_TALK[0], GOOD_WORD[dear], v->market.price[dear]);
            if (k == 1) return TextFormat(PRICE_TALK[1], v->market.price[dear], GOOD_WORD[dear]);
            return TextFormat(PRICE_TALK[2], GOOD_WORD[dear]);
        }
        if (v->who[village_household(v, who)].pantry == 0) return "Bei uns ist der Topf leer.";
        break;
    }
    case 3:  if (v->wild >= 55) return WILD_TALK[pick / 4u % 3u]; break;
    case 2:  if (sim_world_stage(sim) > 0) return "Hast du gehört? Wieder einer der Großen gefallen."; break;
    default: break;
    }
    return SMALL_TALK[TALK_PLAIN][pick % 8u];
}

static const char *bark_words(const Villager *p, u32 who)
{
    static const char *const BARKS[BARK_COUNT][3] = {
        [BARK_SPELL]    = { "Bist du verrückt? Hier spielen Kinder!", "Lass das Zaubern, oder geh in den Wald!", "Heilige Mutter! Weg damit!" },
        [BARK_INTRUDER] = { "Raus aus meinem Haus!", "Diebe! Wache!", "Was willst du hier, mitten in der Nacht?" },
        [BARK_VISITOR]  = { "Kann ich dir helfen?", "Tritt ein, aber putz dir die Stiefel ab.", "Suchst du jemanden?" },
        [BARK_THANKS]   = { "Sie sind weg! Danke, Zauberer!", "Ich habe alles gesehen. Danke!", "Gesegnet seist du!" },
        [BARK_WEDDING]  = { "Ja! Ja, ich will!", "Ja, ich will!", "Ja!" },
        [BARK_FAREWELL] = { "Lebt wohl. Ich komme nicht wieder.", "Mich hält hier nichts mehr.", "Sucht mich nicht." },
        [BARK_SERVED]   = { "Na endlich!", "Danke, Wirt!", "Auf den alten Meister!" },
    };
    return p->bark < BARK_COUNT && p->bark != BARK_NONE ? BARKS[p->bark][who % 3u] : NULL;
}

/* What a trade sounds like: the last bargain, struck a moment ago. */
static const char *deal_words(const Villager *p, u32 who)
{
    Good g = p->trade < GOOD_COUNT ? (Good)p->trade : GOOD_GRAIN;
    const char *unit = GOOD_UNIT[g][p->said_n != 1];
    switch ((Deal)p->said) {
    case DEAL_BOUGHT:
        if (p->job == JOB_MERCHANT) return TextFormat("Das %s geht nach draußen, dort zahlen sie mehr.", GOOD_WORD[g]);
        return who & 1u ? TextFormat("%u %s, bitte.", p->said_n, unit) : TextFormat("Gib mir %u %s.", p->said_n, unit);
    case DEAL_PRICE:  return p->said_n ? TextFormat("Macht %d Heller.", p->said_price) : TextFormat("%d Heller, und keinen weniger.", p->said_price);
    case DEAL_DEAR:   return who & 1u ? TextFormat("%d Heller? So viel habe ich nicht.", p->said_price) : "Zu teuer. Dann eben nicht.";
    case DEAL_GONE:
        if (p->job == JOB_SMITH || p->job == JOB_CARPENTER || p->job == JOB_INNKEEPER) return TextFormat("Kein %s mehr zu kriegen!", GOOD_WORD[g]);
        return "Ausverkauft? Schon wieder!";
    case DEAL_SOLD:
        if (p->job == JOB_MERCHANT) return TextFormat("Frisch von draußen: %s!", GOOD_WORD[g]);
        return TextFormat("%u %s gebracht, %d Heller.", p->said_n, unit, p->said_price);
    case DEAL_WAGE:   return "Die Gemeindekasse ist leer!";
    default:          return NULL;
    }
}

/* What somebody says to nobody in particular, at work or on the way. */
static const char *work_words(const VillageState *v, u32 who)
{
    const Villager *p = &v->who[who];
    if (p->carry == CARRY_GRAIN) return "Platz da, der Sack ist schwer!";
    if (p->carry == CARRY_WOOD) return "Vorsicht, Holz!";
    if (p->carry == CARRY_WATER) return "Nicht schubsen, das schwappt!";
    if (p->carry == CARRY_BUNDLE && p->deed == DEED_LEAVE) return "Frag nicht.";
    if (p->deed == DEED_FEAST) return who == v->bride || who == v->groom ? "Heute ist mein Tag!" : "Auf das Brautpaar!";
    if (p->quirk == QUIRK_SINGER && p->deed == DEED_WORK) return "~ Im dunklen Tann, da steht ein Mann ~";
    if (p->deed == DEED_DRINK && p->quirk == QUIRK_DRINKER) return "Noch einen, Wirt!";
    if (p->deed == DEED_WORK && p->there && p->job == JOB_MERCHANT) return "Frische Ware! Seht her!";
    return NULL;
}

/* The plates drawn so far this frame: a later one moves up out of their way. */
typedef struct Plates { Rectangle rect[VILLAGE_MAX_PEOPLE]; int count; } Plates;

static void draw_words(const UiArt *art, Plates *plates, Vector2 at, const char *text, Color c, float a)
{
    int s = ui_scale(), w = ui_text_width(art, text, 1), h = ui_text_height(art, 1);
    Rectangle plate = { (float)((int)at.x - w / 2 - 4 * s), (float)((int)at.y - h - 2 * s), (float)(w + 8 * s), (float)(h + 4 * s) };
    for (int i = 0; i < plates->count; ++i)
        if (CheckCollisionRecs(plate, plates->rect[i])) { plate.y = plates->rect[i].y - plate.height - (float)s; i = -1; }
    if (plates->count < VILLAGE_MAX_PEOPLE) plates->rect[plates->count++] = plate;
    DrawRectangleRec(plate, (Color){ 12, 10, 14, (u8)(170.0f * a) });
    ui_text(art, text, (int)plate.x + 4 * s, (int)plate.y + 2 * s, 1, ColorAlpha(c, a));
}

void ui_village_words(const UiArt *art, const SimState *sim, Camera3D cam, float time)
{
    const VillageState *v = village_here(sim);
    if (!v) return;
    Vector3 ahead = Vector3Subtract(cam.target, cam.position);
    static const Color TONES[4] = { { 214, 202, 178, 255 }, { 150, 226, 150, 255 }, { 240, 110, 86, 255 }, { 240, 206, 120, 255 } };
    Vec3fx feet = sim_player(sim)->pos;
    Vector3 mage = { fx_to_float(feet.x), fx_to_float(feet.y), fx_to_float(feet.z) };
    bool indoors = plots_ceiling(sim->world_seed, feet.x, feet.y + FX_ONE, feet.z) != PLOTS_OPEN_SKY;
    Plates plates = { .count = 0 };
    Vector3 top;
    if (!indoors && villager_render_board_top(sim, &top) && Vector3DotProduct(Vector3Subtract(top, cam.position), ahead) > 0.0f) {
        float d = hypotf(top.x - mage.x, top.z - mage.z);
        if (d < WORDS_RANGE) draw_words(art, &plates, GetWorldToScreen(top, cam), "Anschlagbrett", UI_GOLD, Clamp((WORDS_RANGE - d) / 4.0f, 0.0f, 0.9f));
    }
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *p = &v->who[i];
        Vector3 head;
        if (p->gone || !villager_render_over_head(sim, i, &head) || Vector3DotProduct(Vector3Subtract(head, cam.position), ahead) <= 0.0f) continue;
        float d = hypotf(head.x - mage.x, head.z - mage.z);
        if (d > WORDS_RANGE) continue;
        if (fabsf(head.y - mage.y - 1.9f) > 2.2f || villager_inside(p) != indoors) continue;   /* another floor, or behind a wall */
        Vector2 at = GetWorldToScreen(head, cam);
        const char *barked = bark_words(p, i);
        float since = (float)(sim->tick - p->bark_tick) / (float)SIM_TICK_RATE;
        if (barked && since < 4.0f) {   /* what they call out is heard over everything */
            float a = Clamp(fminf(since * 8.0f, (4.0f - since) * 2.0f), 0.0f, 1.0f);
            Color c = p->bark == BARK_SPELL || p->bark == BARK_INTRUDER ? TEXT_BAD : p->bark == BARK_THANKS || p->bark == BARK_WEDDING ? TEXT_GOOD : WARM;
            draw_words(art, &plates, at, barked, c, a);
            continue;
        }
        if (p->deed == DEED_SLEEP && p->there) continue;
        bool talks = p->deed == DEED_TALK && p->there && v->who[p->with].there;
        if (talks) {
            /* in turns of three seconds, like their gestures; both sides of
             * a turn pick from the same list without repeating each other */
            u32 turn = (u32)(time / 3.0f);
            if ((turn & 1u) != (i < p->with ? 0u : 1u)) continue;
            float in = time / 3.0f - (float)turn, a = Clamp(fminf(in * 8.0f, (1.0f - in) * 8.0f), 0.0f, 1.0f);
            a *= Clamp((WORDS_RANGE - d) / 4.0f, 0.0f, 1.0f);
            u32 pair = i < p->with ? i * 5u + p->with : p->with * 5u + i, pick = turn * 3u + pair;
            const char *words = (p->tone & 3) == TALK_PLAIN ? plain_words(sim, v, i, pick) : SMALL_TALK[p->tone & 3][pick % 8u];
            draw_words(art, &plates, at, words, TONES[p->tone & 3], a);
            continue;
        }
        /* a bargain just struck is heard across the market */
        float said = (float)(sim->tick - p->said_tick) / (float)SIM_TICK_RATE;
        const char *dealt = p->said != DEAL_NONE && said < 3.5f ? deal_words(p, i) : NULL;
        if (dealt) {
            Color c = p->said == DEAL_DEAR || p->said == DEAL_GONE || p->said == DEAL_WAGE ? TEXT_BAD : p->said == DEAL_SOLD ? TEXT_GOOD : WARM;
            draw_words(art, &plates, at, dealt, c, Clamp(fminf(said * 8.0f, (3.5f - said) * 2.0f), 0.0f, 1.0f) * Clamp((WORDS_RANGE - d) / 4.0f, 0.0f, 1.0f));
            continue;
        }
        /* now and then a word to nobody in particular */
        float beat = fmodf(time + (float)i * 2.3f, 15.0f);
        const char *spoken = d < CALL_RANGE && p->deed != DEED_HIDE && beat < 3.0f ? work_words(v, i) : NULL;
        if (spoken) {
            draw_words(art, &plates, at, spoken, TEXT, Clamp(fminf(beat * 6.0f, (3.0f - beat) * 3.0f), 0.0f, 1.0f));
        } else if (d < NAME_RANGE) {
            draw_words(art, &plates, at, TextFormat("%s, %s", ui_villager_name(v, i), ui_villager_trade(p)), p->regard >= 25 ? TEXT_GOOD : TEXT, Clamp((NAME_RANGE - d) / 2.0f, 0.0f, 0.9f));
        }
    }
}


void ui_village_prompt(const SimState *sim)
{
    if (village_board_in_reach(sim) && !village_reads_board(sim)) popup_prompt("Anschlagbrett lesen", WARM, 1.0f);
}

/* ------------------------------------------------------------ the board
 *
 * Nobody here talks to the mage. What they want is written on a slip and
 * pinned to the board by the well, signed; what they answer is pinned there
 * too, and so are the prices of the day. */

static bool button(const UiArt *art, int x, int y, int w, int h, const char *label, bool enabled)
{
    bool hot = enabled && ui_hovered(x, y, w, h);
    UiTex t = !enabled ? UI_BUTTON_DISABLED : hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT) ? UI_BUTTON_PRESSED
            : hot ? UI_BUTTON_HOVER : UI_BUTTON_NORMAL;
    ui_npatch(art, t, 6, (Rectangle){ (float)x, (float)y, (float)w, (float)h });
    ui_text(art, label, x + (w - ui_text_width(art, label, 1)) / 2, y + (h - ui_text_height(art, 1)) / 2, 1, enabled ? TEXT : TEXT_DIM);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

/* The line typed out: `visible` letters of it, wrapped at words. Returns
 * the number of rows; with draw false it only counts them. */
static int typed_text(const UiArt *art, const char *text, int x, int y, int width, int visible, bool draw)
{
    int rows = 1;
    int s = ui_scale(), line_h = ui_text_height(art, 1) + 3 * s, space = ui_text_width(art, " ", 1) + s;
    int cx = x, shown = 0;
    while (*text && shown < visible) {
        char word[96];
        size_t n = strcspn(text, " ");
        size_t keep = n < sizeof word - 1 ? n : sizeof word - 1;
        memcpy(word, text, keep);
        word[keep] = 0;
        int w = ui_text_width(art, word, 1);
        if (cx > x && cx + w > x + width) { cx = x; y += line_h; ++rows; }
        size_t cut = 0;
        for (; cut < keep && shown < visible; ++shown) { int len = 0; GetCodepointNext(word + cut, &len); cut += (size_t)len; }
        word[cut < keep ? cut : keep] = 0;
        if (draw) ui_text(art, word, cx, y, 1, TEXT);
        cx += w + space;
        text += n;
        while (*text == ' ') { ++text; ++shown; }
    }
    return rows;
}

/* What the board remembers between frames: presentation only. */
static struct {
    bool  open;
    float since;            /* when the text began */
    char  line[480];
    int   chosen;           /* the villager whose slip is read, -1 */
    u32   said_tick;        /* QuestLog.said_tick when reading began */
    u32   errand_state[VILLAGE_ERRANDS];   /* kind << 8 | step, to notice the sim moving one on */
    int   story;            /* the quest just taken, -1 */
} board = { .chosen = -1, .story = -1 };

static void pin_text(const char *text, const char *signed_by, float time)
{
    if (signed_by) snprintf(board.line, sizeof board.line, "%s  – %s", text, signed_by);
    else snprintf(board.line, sizeof board.line, "%s", text);
    board.since = time;
}

static const char *signature(const VillageState *v, u32 who)
{
    return TextFormat("%s, %s", ui_villager_name(v, who), ui_villager_trade(&v->who[who]));
}

/* The sim has moved an errand on: the answer is pinned to the board. */
static void errand_news(const SimState *sim, float time)
{
    const Villages *all = &sim->villages;
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) {
        const Errand *e = &all->errand[i];
        u32 state = (u32)e->kind << 8 | e->step;
        if (state == board.errand_state[i]) continue;
        board.errand_state[i] = state;
        if (e->kind == ERRAND_NONE) continue;
        char line[420];
        if (e->step == ERRAND_DONE) say_report(sim, e, line, sizeof line);
        else if (e->step == ERRAND_BACK && e->kind == ERRAND_LETTER) say_letter(sim, e, line, sizeof line);
        else if (e->step == ERRAND_BACK && e->kind == ERRAND_PEACE) say_plea(e, line, sizeof line);
        else if (e->step == ERRAND_AWAY) snprintf(line, sizeof line, "Danke. Ich wusste, ich kann mich auf dich verlassen.");
        else continue;
        pin_text(line, other_name(e->step == ERRAND_BACK && e->kind != ERRAND_LETTER ? e->about_name : e->giver_name,
                                  e->step == ERRAND_BACK && e->kind != ERRAND_LETTER ? e->about_female : e->giver_female), time);
    }
}

static bool talk_goal_here(const SimState *sim, const VillageState *v, u32 who)
{
    const QuestBook *book = quest_book();
    for (u32 q = 0; q < book->quest_count; ++q) {
        const QuestProgress *qp = &sim->quests.quest[q];
        if (qp->status != QUEST_ACTIVE || qp->step >= book->quests[q].goal_count) continue;
        const QuestGoal *g = &book->quests[q].goals[qp->step];
        if (g->verb != QUEST_TALK) continue;
        if (g->subject == QUEST_TALK_ANY || g->subject == v->who[who].job || (g->subject == VILLAGE_ELDEST && village_is_eldest(v, who))) return true;
    }
    return false;
}

UiCommand ui_village_board(const UiArt *art, const SimState *sim, float time)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const VillageState *v = village_here(sim);
    if (!v) return cmd;
    const QuestBook *book = quest_book();
    if (!board.open) {
        board.open = true;
        board.chosen = -1;
        board.story = -1;
        board.said_tick = sim->quests.said_tick;
        for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) board.errand_state[i] = (u32)sim->villages.errand[i].kind << 8 | sim->villages.errand[i].step;
        pin_text(v->wild >= 55 ? "Holzfäller und Sammler gesucht, die sich in den Wald trauen. Wer die Biester vertreibt, dem fällen wir das Holz billiger."
                               : "Zettel, Gesuche und die Preise des Tages. Wer etwas will, schreibt es auf.", NULL, time);
    } else {
        errand_news(sim, time);
        if (sim->quests.said_tick != board.said_tick) {   /* what this one had to write for a quest of the book */
            board.said_tick = sim->quests.said_tick;
            u32 q = sim->quests.said >> 8, g = sim->quests.said & 0xFFu;
            if (q < book->quest_count && g < book->quests[q].goal_count && book->quests[q].goals[g].say[0])
                pin_text(book->quests[q].goals[g].say, board.chosen >= 0 && (u32)board.chosen < v->count ? signature(v, (u32)board.chosen) : NULL, time);
        }
        if (board.story >= 0 && sim->quests.quest[board.story].status == QUEST_ACTIVE) {
            pin_text(book->quests[board.story].text, board.chosen >= 0 && (u32)board.chosen < v->count ? signature(v, (u32)board.chosen) : NULL, time);
            board.story = -1;
        }
    }

    int s = ui_scale(), W = GetScreenWidth(), H = GetScreenHeight();
    Rectangle box = { (float)(W / 2 - 300 * s), (float)(H / 2 - 170 * s), (float)(600 * s), (float)(340 * s) };
    box.x -= (float)((int)box.x % s);
    box.y -= (float)((int)box.y % s);
    if (box.y < 8.0f * s) box.y = 8.0f * s;
    ui_npatch(art, UI_PANEL, 20, box);
    char town[40];
    const char *title = TextFormat("Anschlagbrett von %s", settlement_name(sim, v->site.cell_x, v->site.cell_z, town, sizeof town));
    Rectangle plate = { box.x + 16.0f * s, box.y - 14.0f * s, (float)(ui_text_width(art, title, 1) + 36 * s), 28.0f * s };
    ui_npatch(art, UI_TITLE_PLATE, 14, plate);
    ui_text(art, title, (int)plate.x + 18 * s, (int)plate.y + 9 * s, 1, WARM);
    const char *when = DAYTIME[village_hour(sim->tick)];
    ui_text(art, when, (int)(box.x + box.width) - 22 * s - ui_text_width(art, when, 1), (int)box.y + 18 * s, 1, TEXT_DIM);

    /* the slips: what is asked, what is answered, what the book has to tell */
    enum { MAX_ROWS = 12 };
    enum { ACT_READ_OFFER = 0, ACT_TAKE, ACT_SETTLE, ACT_OTHER, ACT_STORY, ACT_NOTE, ACT_WAIT };
    typedef struct Row { char label[96]; Color tint; bool enabled; int action; u32 who; } Row;
    Row rows[MAX_ROWS];
    int n = 0;
#define ROW(colour, on, act, person, ...) do { if (n < MAX_ROWS) { rows[n] = (Row){ "", (colour), (on), (act), (person) }; snprintf(rows[n].label, sizeof rows[n].label, __VA_ARGS__); ++n; } } while (0)
    bool story_shown = false;
    int offers = 0;
    u32 offered_kinds = 0;
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *p = &v->who[i];
        if (p->gone) continue;
        int story = story_shown ? -1 : sim_quest_offered_by(sim, p->job, village_is_eldest(v, i));
        if (story >= 0) { ROW(UI_GOLD, true, ACT_STORY, i, "· %s (%s)", book->quests[story].title, ui_villager_name(v, i)); story_shown = true; }
        if (talk_goal_here(sim, v, i)) ROW(UI_GOLD, true, ACT_NOTE, i, "Zettel von %s lesen", signature(v, i));
        ErrandRole role;
        int index = village_errand_role(sim, i, &role);
        const Errand *e = index >= 0 ? &sim->villages.errand[index] : NULL;
        if (e && role == ERRAND_ROLE_RECIPIENT) ROW(UI_GOLD, true, ACT_SETTLE, i, "Brief von %s für %s anheften", other_name(e->giver_name, e->giver_female), ui_villager_name(v, i));
        else if (e && role == ERRAND_ROLE_FOE) {
            ROW(UI_GOLD, true, ACT_SETTLE, i, "%s: %s bittet um Verzeihung", ui_villager_name(v, i), other_name(e->giver_name, e->giver_female));
            ROW(TEXT_BAD, true, ACT_OTHER, i, "%s: Vertragt euch, sonst ...", ui_villager_name(v, i));
        } else if (e && role == ERRAND_ROLE_REPORT) {
            ROW(UI_GOLD, true, ACT_SETTLE, i, "%s berichten, %s", ui_villager_name(v, i), found_text(e) ? "wie es war" : "dass es getan ist");
            if (e->kind == ERRAND_LOST && e->secret == FOUND_DEAD) ROW(TEXT_BAD, true, ACT_OTHER, i, "Schweigen und das Amulett behalten");
        } else if (e && role == ERRAND_ROLE_WAITING) {
            char t[80];
            ui_errand_title(sim, e, t, sizeof t);
            ROW(TEXT_DIM, true, ACT_WAIT, i, "%s (dein Auftrag)", t);
        } else if (!e) {
            Errand offer;
            if (offers >= 4 || !village_errand_offer(sim, i, &offer)) continue;
            if ((offered_kinds >> offer.kind & 1u) && board.chosen != (int)i) continue;   /* one slip of a kind is enough */
            offered_kinds |= 1u << offer.kind;
            offers++;
            char t[80];
            ui_errand_title(sim, &offer, t, sizeof t);
            if (board.chosen == (int)i) ROW(UI_GOLD, true, ACT_TAKE, i, "Zettel abnehmen: %s", t);
            else ROW(TEXT, true, ACT_READ_OFFER, i, "%s (%s)", t, ui_villager_name(v, i));
        }
    }
#undef ROW
    for (int k = 1; k < n; ++k)   /* the story and the notes for a quest at the top */
        for (int j = k; j > 0 && (rows[j].action == ACT_STORY || rows[j].action == ACT_NOTE) && rows[j - 1].action != ACT_STORY && rows[j - 1].action != ACT_NOTE; --j) {
            Row t = rows[j];
            rows[j] = rows[j - 1];
            rows[j - 1] = t;
        }
    int x = (int)box.x + 22 * s, y = (int)box.y + 34 * s, bw = 330 * s, bh = 18 * s, gap = 3 * s;
    int ty = (int)(box.y + box.height) - 96 * s;
    n = PG_MIN(n, (ty - 12 * s - y) / (bh + gap));   /* what fits above the slip being read */
    if (n == 0) ui_text(art, "Heute hängt hier nichts für dich.", x, y + 4 * s, 1, TEXT_DIM);
    for (int k = 0; k < n; ++k) {
        int ry = y + k * (bh + gap);
        if (rows[k].tint.r != TEXT.r || rows[k].tint.g != TEXT.g) DrawRectangle(x - 6 * s, ry + bh / 2 - s, 3 * s, 2 * s, rows[k].tint);
        if (!button(art, x, ry, bw, bh, rows[k].label, rows[k].enabled)) continue;
        u32 who = rows[k].who;
        board.chosen = (int)who;
        switch (rows[k].action) {
        case ACT_READ_OFFER: {
            Errand offer;
            char line[420];
            if (village_errand_offer(sim, who, &offer)) { say_offer(sim, &offer, line, sizeof line); pin_text(line, signature(v, who), time); }
            break;
        }
        case ACT_TAKE:   cmd = (UiCommand){ CMD_ERRAND, cmd_villager_arg(ERRAND_OP_TAKE, who) }; break;
        case ACT_SETTLE: cmd = (UiCommand){ CMD_ERRAND, cmd_villager_arg(ERRAND_OP_SETTLE, who) }; break;
        case ACT_OTHER:  cmd = (UiCommand){ CMD_ERRAND, cmd_villager_arg(ERRAND_OP_OTHER, who) }; break;
        case ACT_STORY:
            cmd = (UiCommand){ CMD_ERRAND, cmd_villager_arg(ERRAND_OP_STORY, who) };
            board.story = sim_quest_offered_by(sim, v->who[who].job, village_is_eldest(v, who));
            break;
        case ACT_NOTE:   cmd = (UiCommand){ CMD_VILLAGER, cmd_villager_arg(VILLAGE_OP_READ, who) }; break;
        case ACT_WAIT: {   /* a slip pinned below theirs: still waiting */
            ErrandRole role;
            int index = village_errand_role(sim, who, &role);
            char line[200];
            if (index >= 0) { say_waiting(&sim->villages.errand[index], line, sizeof line); pin_text(line, signature(v, who), time); }
            break;
        }
        default: break;
        }
    }

    /* the prices of the day, chalked on a slate */
    int px = (int)(box.x + box.width) - 200 * s, py = (int)box.y + 34 * s;
    ui_text(art, "Preise in Heller", px, py, 1, WARM);
    py += 16 * s;
    for (int g = 0; g < GOOD_COUNT; ++g) {
        i32 price = v->market.price[g], base = GOOD_BASE[g], stock = v->market.stock[g];
        Color c = stock == 0 ? TEXT_DIM : price * 4 > base * 5 ? TEXT_BAD : price * 5 < base * 4 ? TEXT_GOOD : TEXT;
        ui_text(art, GOOD_WORD[g], px, py, 1, c);
        const char *right = stock == 0 ? "aus" : TextFormat("%d  (%d da)", price, stock);
        ui_text(art, right, px + 176 * s - ui_text_width(art, right, 1), py, 1, c);
        py += 13 * s;
    }
    py += 6 * s;
    const char *chest = TextFormat("Gemeindekasse: %d", v->market.chest);
    ui_text(art, chest, px, py, 1, v->market.chest < 10 ? TEXT_BAD : TEXT_DIM);
    py += 13 * s;
    const char *woods = v->wild >= 80 ? "Der Wald ist voller Biester." : v->wild >= 55 ? "Keiner traut sich in den Wald." : v->wild < 20 ? "Der Wald ist ruhig." : "Im Wald heult es nachts.";
    ui_text(art, woods, px, py, 1, v->wild >= 55 ? TEXT_BAD : v->wild < 20 ? TEXT_GOOD : TEXT_DIM);

    /* the slip being read */
    DrawRectangle(x - 6 * s, ty - 8 * s, (int)box.width - 32 * s, s, (Color){ 90, 78, 62, 160 });
    typed_text(art, board.line, x, ty, (int)box.width - 44 * s, (int)((time - board.since) * 60.0f), true);
    return cmd;
}

void ui_village_board_closed(void) { board.open = false; board.chosen = -1; }
