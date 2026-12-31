/* spell_pages.h - how a mage comes by new base spells.
 *
 * A run starts with two spells; nine more are out there. Their pages are torn:
 * elites carry scraps, more of them the higher their rank, and enough scraps
 * make a page. Every page bound from scraps asks for more than the last one.
 * A ladder boss slain in its turn (ladder.h) carries a whole page.
 *
 * A page is a choice of three spells the mage does not know yet
 * (PlayerState.spell_options, CMD_CHOOSE_SPELL). It waits as long as the mage
 * likes; pages found meanwhile are offered one after the other. What is
 * offered follows from the seed and the choices made, not from the fights, so
 * the same path through a run always meets the same offers.
 *
 * Every number here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_SPELL_PAGES_H
#define PG_SPELL_PAGES_H

#include "../core/base.h"

#define SCRAPS_CHAMPION   1u
#define SCRAPS_RARE       2u
#define SCRAPS_TROLL      1u    /* now and then, TUNE_TROLL_PAGE_PERCENT */
#define SCRAPS_BOSS       4u    /* a boss out of turn, e.g. the second Crypt Lord */

struct SimState;
struct PlayerState;
struct Entity;

/* Scraps the next page takes, 0 once every spell is known or on offer. */
u32  spell_page_cost(const struct PlayerState *ps);
bool spell_offer_open(const struct PlayerState *ps);

/* Sim hooks, for the active mage */
void sim_pages_on_kill(struct SimState *sim, const struct Entity *mob);
void sim_find_scraps(struct SimState *sim, Vec3fx at, u32 scraps);
void sim_find_page(struct SimState *sim, Vec3fx at);
void sim_choose_spell(struct SimState *sim, u32 choice);

#endif
