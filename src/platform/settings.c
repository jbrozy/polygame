#include "settings.h"
#include "../sim/tuning.h"

#include <stdio.h>
#include <string.h>

Settings settings_default(void)
{
    return (Settings){
        .ambient_occlusion = true, .fxaa = true, .mist = true, .film_grain = true, .tone_map = TONE_OFF, .voxels = true, .reflections = true,
        .fullscreen = false, .vsync = true,
        .ui_scale = 0, .mouse_speed = 12,
        .volume_master = 80, .volume_music = 70, .volume_effects = 80, .volume_voice = 80,
        .story_intro = true, .screen_shake = 100,
    };
}

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* One "key = value" per line. Written by us, but read defensively. */
Settings settings_load(const char *path)
{
    Settings s = settings_default();
    FILE *f = fopen(path, "r");
    if (!f) return s;
    char key[32];
    int value;
    char line[192];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " server = %127[^\r\n]", s.server) == 1) continue;
        if (sscanf(line, " player_name = %20[^\r\n]", s.player_name) == 1) continue;
        if (sscanf(line, " lobby_code = %6[A-Z0-9]", s.lobby_code) == 1) continue;
        if (sscanf(line, " %31[a-z_] = %d", key, &value) != 2) continue;
        if      (strcmp(key, "ambient_occlusion") == 0) s.ambient_occlusion = value != 0;
        else if (strcmp(key, "fxaa") == 0)              s.fxaa = value != 0;
        else if (strcmp(key, "mist") == 0)              s.mist = value != 0;
        else if (strcmp(key, "voxels") == 0)            s.voxels = value != 0;
        else if (strcmp(key, "reflections") == 0)       s.reflections = value != 0;
        else if (strcmp(key, "film_grain") == 0)        s.film_grain = value != 0;
        else if (strcmp(key, "tone_map") == 0)          s.tone_map = value >= 0 && value < TONE_COUNT ? value : TONE_OFF;
        else if (strcmp(key, "fullscreen") == 0)        s.fullscreen = value != 0;
        else if (strcmp(key, "vsync") == 0)             s.vsync = value != 0;
        else if (strcmp(key, "ui_scale") == 0)          s.ui_scale = clamp_int(value, 0, SETTINGS_UI_SCALE_MAX);
        else if (strcmp(key, "mouse_speed") == 0)       s.mouse_speed = clamp_int(value, SETTINGS_MOUSE_SPEED_MIN, SETTINGS_MOUSE_SPEED_MAX);
        else if (strcmp(key, "volume_master") == 0)     s.volume_master = clamp_int(value, 0, 100);
        else if (strcmp(key, "volume_music") == 0)      s.volume_music = clamp_int(value, 0, 100);
        else if (strcmp(key, "volume_effects") == 0)    s.volume_effects = clamp_int(value, 0, 100);
        else if (strcmp(key, "volume_voice") == 0)      s.volume_voice = clamp_int(value, 0, 100);
        else if (strcmp(key, "story_intro") == 0)       s.story_intro = value != 0;
        else if (strcmp(key, "screen_shake") == 0)      s.screen_shake = clamp_int(value, 0, 100);
    }
    fclose(f);
    return s;
}

MetaProfile meta_default(void)
{
    return (MetaProfile){ 0 };
}

MetaProfile meta_load(const char *path)
{
    MetaProfile p = meta_default();
    FILE *f = fopen(path, "r");
    if (!f) return p;
    char key[40];
    int value;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " %39[a-z_] = %d", key, &value) != 2 || value < 0) continue;
        u32 v = (u32)value;
        if      (strcmp(key, "runs") == 0) p.runs = v;
        else if (strcmp(key, "victories") == 0) p.victories = v;
        else if (strcmp(key, "deaths") == 0) p.deaths = v;
        else if (strcmp(key, "crypt_lords") == 0) p.crypt_lords = v;
        else if (strcmp(key, "elites") == 0) p.elites = v;
        else if (strcmp(key, "grounds") == 0) p.grounds = v;
        else if (strcmp(key, "best_kills") == 0) p.best_kills = v;
        else if (strcmp(key, "best_fury") == 0) p.best_fury = v;
        else if (strcmp(key, "discoveries") == 0) p.discoveries = v;
        else if (strcmp(key, "spells_forged") == 0) p.spells_forged = v;
        else if (strcmp(key, "titles_mask") == 0) p.titles_mask = v;
    }
    fclose(f);
    return p;
}

bool meta_save(const MetaProfile *p, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "runs = %u\nvictories = %u\ndeaths = %u\ncrypt_lords = %u\nelites = %u\ngrounds = %u\n",
            p->runs, p->victories, p->deaths, p->crypt_lords, p->elites, p->grounds);
    fprintf(f, "best_kills = %u\nbest_fury = %u\ndiscoveries = %u\nspells_forged = %u\ntitles_mask = %u\n",
            p->best_kills, p->best_fury, p->discoveries, p->spells_forged, p->titles_mask);
    return fclose(f) == 0;
}

const char *meta_title_name(int title)
{
    switch ((MetaTitle)title) {
    case META_TITLE_FIRST_BLOOD: return "First Blood";
    case META_TITLE_HUNTER: return "Monster Hunter";
    case META_TITLE_CRYPT_BREAKER: return "Crypt Breaker";
    case META_TITLE_SIGIL_BEARER: return "Sigil Bearer";
    case META_TITLE_KINGSLAYER: return "Kingslayer";
    case META_TITLE_WORLDWALKER: return "Worldwalker";
    case META_TITLE_CORRUPTION_SURVIVOR: return "Corruption Survivor";
    case META_TITLE_SPELLWRIGHT: return "Spellwright";
    default: return "None";
    }
}

int meta_title_count(u32 mask)
{
    int n = 0;
    for (int i = 0; i < META_TITLE_COUNT; ++i) n += (mask & (1u << i)) != 0;
    return n;
}

u32 meta_record_run(MetaProfile *p, const SimState *s, bool won, bool death)
{
    u32 before = p->titles_mask;
    p->runs++;
    if (won) p->victories++;
    else if (death) p->deaths++;
    p->crypt_lords += s->player.crypt_lords_slain;
    p->elites += s->player.elites_slain;
    p->grounds += s->player.grounds_cleared;
    p->spells_forged += s->player.spells_forged;
    if (s->player.kills > p->best_kills) p->best_kills = s->player.kills;
    if (s->player.best_fury > p->best_fury) p->best_fury = s->player.best_fury;
    p->discoveries |= s->player.discoveries;
    u32 titles = 0;
    if (p->best_kills >= 1) titles |= 1u << META_TITLE_FIRST_BLOOD;
    if (p->best_kills >= 100) titles |= 1u << META_TITLE_HUNTER;
    if (p->crypt_lords >= 1) titles |= 1u << META_TITLE_CRYPT_BREAKER;
    if ((p->discoveries & DISC_SIGIL) || s->player.sigils >= TUNE_SIGILS_REQUIRED) titles |= 1u << META_TITLE_SIGIL_BEARER;
    if (p->victories >= 1) titles |= 1u << META_TITLE_KINGSLAYER;
    if ((p->discoveries & (DISC_BIOME_MOOR | DISC_BIOME_GROVE | DISC_BIOME_WOODLAND | DISC_BIOME_THICKET))
        == (DISC_BIOME_MOOR | DISC_BIOME_GROVE | DISC_BIOME_WOODLAND | DISC_BIOME_THICKET)) titles |= 1u << META_TITLE_WORLDWALKER;
    if ((p->discoveries & DISC_BLIGHT) && (p->discoveries & DISC_HEX)) titles |= 1u << META_TITLE_CORRUPTION_SURVIVOR;
    if (p->spells_forged >= 3) titles |= 1u << META_TITLE_SPELLWRIGHT;
    p->titles_mask |= titles;
    return p->titles_mask & ~before;
}

bool settings_save(const Settings *s, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "ambient_occlusion = %d\nfxaa = %d\nmist = %d\nfilm_grain = %d\nvoxels = %d\nreflections = %d\nfullscreen = %d\nvsync = %d\n",
            s->ambient_occlusion, s->fxaa, s->mist, s->film_grain, s->voxels, s->reflections, s->fullscreen, s->vsync);
    fprintf(f, "ui_scale = %d\nmouse_speed = %d\nvolume_master = %d\nvolume_music = %d\nvolume_effects = %d\nvolume_voice = %d\nstory_intro = %d\n",
            s->ui_scale, s->mouse_speed, s->volume_master, s->volume_music, s->volume_effects, s->volume_voice, s->story_intro);
    fprintf(f, "screen_shake = %d\ntone_map = %d\n", s->screen_shake, s->tone_map);
    fprintf(f, "server = %s\nplayer_name = %s\nlobby_code = %s\n", s->server, s->player_name, s->lobby_code);
    return fclose(f) == 0;
}
