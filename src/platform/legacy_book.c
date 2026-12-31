#include "legacy_book.h"
#include "../sim/character.h"
#include "../sim/elites.h"
#include "../world/sites.h"

#include <stdio.h>
#include <string.h>

/* How close a monster must come before the bestiary records it. */
#define BOOK_SEEN_METRES 26
/* How far outside a site's footprint still counts as having been there. */
#define BOOK_SITE_MARGIN FX_INT(4)

static u32 bit_for(u32 index)
{
    return index < 32 ? 1u << index : 0;
}

static int bit_count(u32 bits)
{
    int count = 0;
    while (bits) { bits &= bits - 1; ++count; }
    return count;
}

LegacyBook legacy_book_default(void)
{
    return (LegacyBook){ 0 };
}

static void add_settlement(LegacyBook *book, const char *name, u8 kind, u8 deserted)
{
    for (u32 i = 0; i < book->settlement_count && i < BOOK_MAX_SETTLEMENTS; ++i)
        if (strcmp(book->settlements[i].name, name) == 0) return;
    if (book->settlement_count >= BOOK_MAX_SETTLEMENTS) return;
    BookSettlement *s = &book->settlements[book->settlement_count++];
    snprintf(s->name, sizeof s->name, "%s", name);
    s->kind = kind;
    s->deserted = deserted;
}

/* The book deliberately uses the same small, defensive key/value format as
 * profile.cfg. Missing or future keys leave the collection usable. Arrays
 * are one key per entry ("mob_kills_3 = 42"), settlements one line each. */
LegacyBook legacy_book_load(const char *path)
{
    LegacyBook book = legacy_book_default();
    FILE *f = fopen(path, "r");
    if (!f) return book;
    char key[32], line[128], name[BOOK_NAME_LEN];
    unsigned value, kind, deserted;
    int index;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " settlement = %u %u %23[^\r\n]", &kind, &deserted, name) == 3) {
            add_settlement(&book, name, (u8)kind, (u8)(deserted != 0));
            continue;
        }
        if (sscanf(line, " mob_kills_%d = %u", &index, &value) == 2) {
            if (index >= 0 && index < BOOK_MAX_MOBS) book.mob_kills[index] = value;
            continue;
        }
        if (sscanf(line, " mob_variants_%d = %u", &index, &value) == 2) {
            if (index >= 0 && index < BOOK_MAX_MOBS) book.mob_variants[index] = (u8)value;
            continue;
        }
        if (sscanf(line, " %31[a-z_] = %u", key, &value) != 2) continue;
        if      (strcmp(key, "discoveries") == 0)         book.discoveries = value;
        else if (strcmp(key, "rune_kinds") == 0)          book.spell_runes = value;
        /* written while there was an Echo rune, the fifth: the later ones move up */
        else if (strcmp(key, "spell_runes") == 0)         book.spell_runes = (value & 0xFu) | (value >> 5 << 4);
        else if (strcmp(key, "genes") == 0)               book.genes = value;
        else if (strcmp(key, "weaves") == 0)              book.weaves = value;
        else if (strcmp(key, "forged_shapes") == 0)       book.forged_shapes = value;
        else if (strcmp(key, "forged_elements") == 0)     book.forged_elements = value;
        else if (strcmp(key, "highest_weave_chain") == 0) book.highest_weave_chain = (u8)(value > 255 ? 255 : value);
        else if (strcmp(key, "highest_world_stage") == 0) book.highest_world_stage = (u8)(value > 255 ? 255 : value);
        else if (strcmp(key, "spells") == 0)              book.spells = value;
        else if (strcmp(key, "synergies") == 0)           book.synergies = value;
        else if (strcmp(key, "places") == 0)              book.places = value;
        else if (strcmp(key, "mobs_seen") == 0)           book.mobs_seen = value;
        else if (strcmp(key, "elite_affixes") == 0)       book.elite_affixes = (u16)value;
        else if (strcmp(key, "elite_ranks") == 0)         book.elite_ranks = (u8)value;
        else if (strcmp(key, "relics") == 0)              book.relics = value;
    }
    fclose(f);
    return book;
}

bool legacy_book_save(const LegacyBook *book, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "discoveries = %u\nrune_kinds = %u\ngenes = %u\nweaves = %u\n",
            book->discoveries, book->spell_runes, book->genes, book->weaves);
    fprintf(f, "forged_shapes = %u\nforged_elements = %u\nhighest_weave_chain = %u\n",
            book->forged_shapes, book->forged_elements, book->highest_weave_chain);
    fprintf(f, "highest_world_stage = %u\nspells = %u\nsynergies = %u\nplaces = %u\nmobs_seen = %u\n",
            book->highest_world_stage, book->spells, book->synergies, book->places, book->mobs_seen);
    fprintf(f, "elite_affixes = %u\nelite_ranks = %u\nrelics = %u\n", book->elite_affixes, book->elite_ranks, book->relics);
    for (int i = 0; i < BOOK_MAX_MOBS; ++i) {
        if (book->mob_kills[i])    fprintf(f, "mob_kills_%d = %u\n", i, book->mob_kills[i]);
        if (book->mob_variants[i]) fprintf(f, "mob_variants_%d = %u\n", i, book->mob_variants[i]);
    }
    for (u32 i = 0; i < book->settlement_count && i < BOOK_MAX_SETTLEMENTS; ++i)
        fprintf(f, "settlement = %u %u %s\n", book->settlements[i].kind, book->settlements[i].deserted, book->settlements[i].name);
    return fclose(f) == 0;
}

void legacy_book_note_place(LegacyBook *book, BookPlace place)
{
    if (book && place < BOOK_PLACE_COUNT) book->places |= bit_for(place);
}

bool legacy_book_differs(const LegacyBook *a, const LegacyBook *b)
{
    return memcmp(a, b, offsetof(LegacyBook, run_seed)) != 0;
}

static void observe_item(LegacyBook *book, const Item *item)
{
    if (item->present && item->relic > 0 && item->relic < 32) book->relics |= bit_for(item->relic);
}

static void observe_rune(LegacyBook *book, const SpellRune *rune)
{
    if (rune->kind > SRUNE_NONE && rune->kind < SRUNE_KIND_COUNT)
        book->spell_runes |= bit_for((u32)rune->kind - 1u);
}

/* Synergies count only when a spell really carries them: the circle is
 * resolved exactly as the sim casts it. */
static void observe_synergies(LegacyBook *book, const SimState *sim)
{
    const PlayerState *p = &sim->player;
    for (u32 slot = 0; slot < PLAYER_SPELL_SLOTS; ++slot) {
        SpellId spell = (SpellId)p->slot_spell[slot];
        if (spell == SPELL_NONE) continue;
        SpellDef def;
        spell_def_for_sim(sim, spell, &def);
        SpellEffects eff;
        spellcraft_resolve_def(p->spell_runes[slot], &def, &eff);
        for (u32 g = 0; g < GROUP_COUNT; ++g) {
            if (eff.group_count[g] >= SPELLCRAFT_BONUS_AT)     book->synergies |= bit_for(2u * g);
            if (eff.group_count[g] >= spell_rune_group_def((SpellRuneGroup)g)->milestone_at) book->synergies |= bit_for(2u * g + 1u);
        }
    }
}

/* Monsters close to the mage, with the land that twisted them. */
static void observe_mobs(LegacyBook *book, const SimState *sim, const Entity *me)
{
    const fx near = FX_INT(BOOK_SEEN_METRES);
    for (u32 i = 0; i < sim->entity_count && i < SIM_MAX_ENTITIES; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || e->health <= 0) continue;
        if (e->mob_kind <= MOB_NONE || e->mob_kind >= BOOK_MAX_MOBS) continue;
        fx dx = fx_abs(e->pos.x - me->pos.x), dz = fx_abs(e->pos.z - me->pos.z);
        if (dx > near || dz > near) continue;
        i64 d2 = (i64)dx * dx + (i64)dz * dz;
        if (d2 > (i64)near * near) continue;
        book->mobs_seen |= bit_for((u32)e->mob_kind - 1u);
        if (e->corruption < CORRUPTION_COUNT) book->mob_variants[e->mob_kind] |= (u8)(1u << e->corruption);
        if (e->elite > ELITE_NONE && e->elite < ELITE_RANK_COUNT) {
            book->elite_ranks |= (u8)(1u << e->elite);
            book->elite_affixes |= (u16)(e->affixes & ((1u << ELITE_AFFIX_COUNT) - 1u));
        }
    }
}

/* The site of the mage's cell, if the mage is standing in it. */
static void observe_site(LegacyBook *book, const SimState *sim, const Entity *me)
{
    if (sim->dungeon.active) return;
    Site s = world_site(sim->world_seed, world_site_cell(me->pos.x), world_site_cell(me->pos.z));
    if (s.kind == SITE_NONE) return;
    fx dx = fx_abs(me->pos.x - s.x), dz = fx_abs(me->pos.z - s.z), reach = s.radius + BOOK_SITE_MARGIN;
    if (dx > reach || dz > reach || (i64)dx * dx + (i64)dz * dz > (i64)reach * reach) return;
    switch ((SiteKind)s.kind) {
    case SITE_RUIN:   legacy_book_note_place(book, BOOK_PLACE_RUIN); break;
    case SITE_CASTLE: legacy_book_note_place(book, BOOK_PLACE_CASTLE); break;
    case SITE_CRYPT:  legacy_book_note_place(book, BOOK_PLACE_CRYPT); break;
    case SITE_CAVE:   legacy_book_note_place(book, BOOK_PLACE_CAVE); break;
    case SITE_VILLAGE:
    case SITE_TOWN: {
        bool deserted = world_settlement_deserted(&s);
        legacy_book_note_place(book, s.kind == SITE_TOWN ? BOOK_PLACE_TOWN : BOOK_PLACE_VILLAGE);
        if (deserted) legacy_book_note_place(book, BOOK_PLACE_DESERTED);
        char name[BOOK_NAME_LEN];
        world_settlement_name(&s, name, sizeof name);
        add_settlement(book, name, s.kind, deserted);
    } break;
    default: break;
    }
}

/* Deaths since the last look. A new run (other seed, or time went back)
 * starts reading at the oldest event still in the ring. */
static void observe_kills(LegacyBook *book, const SimState *sim)
{
    if (book->run_seed != sim->seed || sim->tick < book->run_tick) {
        book->run_seed = sim->seed;
        book->run_event_cursor = 0;
    }
    book->run_tick = sim->tick;
    u32 first = sim->event_count > SIM_MAX_EVENTS ? sim->event_count - SIM_MAX_EVENTS : 0;
    if (book->run_event_cursor < first) book->run_event_cursor = first;
    for (u32 i = book->run_event_cursor; i < sim->event_count; ++i) {
        const SimEvent *event = &sim->events[i % SIM_MAX_EVENTS];
        if (event->type != SIM_EVENT_MOB_DEATH) continue;
        if (event->amount <= MOB_NONE || event->amount >= BOOK_MAX_MOBS || event->amount == MOB_SKELETON) continue;
        book->mob_kills[event->amount]++;
        book->mobs_seen |= bit_for((u32)event->amount - 1u);
    }
    book->run_event_cursor = sim->event_count;
}

void legacy_book_observe(LegacyBook *book, const SimState *sim)
{
    if (!book || !sim) return;
    const PlayerState *p = &sim->player;
    book->discoveries |= p->discoveries;
    book->spells |= p->known_spells & SPELL_KNOWN_ALL;
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) observe_rune(book, &p->rune_pouch[i]);
    for (int i = 0; i < ITEM_SLOT_COUNT; ++i) observe_item(book, &p->equipped[i]);
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) observe_item(book, &p->bag[i]);
    for (int slot = 0; slot < PLAYER_SPELL_SLOTS; ++slot)
        for (int i = 0; i < CIRCLE_SLOTS; ++i)
            observe_rune(book, &p->spell_runes[slot][i]);
    for (u32 i = MOB_NONE + 1; i < MOB_KIND_COUNT; ++i)
        if (p->genes[i]) book->genes |= bit_for(i - 1u);
    for (int i = 0; i < SPELL_GENERATED_COUNT; ++i) {
        const GeneratedSpell *spell = &p->crafted_spells[i];
        if (!spell->present) continue;
        if (spell->shape < SPELL_SHAPE_COUNT) book->forged_shapes |= bit_for(spell->shape);
        if (spell->damage_type < DAMAGE_TYPE_COUNT) book->forged_elements |= bit_for(spell->damage_type);
        if (spell->gene > MOB_NONE && spell->gene < MOB_KIND_COUNT) book->genes |= bit_for((u32)spell->gene - 1u);
    }
    u32 first = sim->event_count > SIM_MAX_EVENTS ? sim->event_count - SIM_MAX_EVENTS : 0;
    for (u32 i = first; i < sim->event_count; ++i) {
        const SimEvent *event = &sim->events[i % SIM_MAX_EVENTS];
        if (event->type != SIM_EVENT_WEAVE || event->amount <= SPELL_WEAVE_NONE || event->amount >= SPELL_WEAVE_COUNT) continue;
        book->weaves |= bit_for((u32)event->amount - 1u);
        if (event->flags > book->highest_weave_chain) book->highest_weave_chain = (u8)event->flags;
    }
#ifdef SIM_HAS_WORLD_STAGE
    {
        u32 stage = sim_world_stage(sim);
        if (stage > book->highest_world_stage) book->highest_world_stage = (u8)(stage > 255 ? 255 : stage);
    }
#endif
    observe_synergies(book, sim);
    observe_kills(book, sim);
    const Entity *me = sim_player(sim);
    if (me) {
        observe_mobs(book, sim, me);
        observe_site(book, sim, me);
    }
}

int legacy_book_discovery_count(const LegacyBook *book) { return bit_count(book->discoveries); }
int legacy_book_rune_count(const LegacyBook *book)      { return bit_count(book->spell_runes); }
int legacy_book_gene_count(const LegacyBook *book)      { return bit_count(book->genes); }
int legacy_book_weave_count(const LegacyBook *book)     { return bit_count(book->weaves); }
int legacy_book_shape_count(const LegacyBook *book)     { return bit_count(book->forged_shapes); }
