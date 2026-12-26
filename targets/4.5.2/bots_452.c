/* targets/4.5.2/bots_452.c — Human-like Bots layer for Warzone Mobile 4.5.2 (build 22729281).
 *
 * Hooks Bot_BuildUserCmd (0x265d564(sv_client_t *client, usercmd_s *cmd)) after native AI fills
 * the command, applying:
 *   - Difficulty settings via Bot_SetDifficultySetting (0x265ee8c(bot_data_t *bot, name, value))
 *     re-applied every 20 s (strafe, intelligent sprint, corner jumps, slides, aggressive bursts,
 *     ADS allowance).
 *   - Movement humanization on usercmd_s->buttons[0..2] (big-endian BitArray<96>) and
 *     forwardmove/rightmove (+0xcc/+0xcd): travel sprint, tactical sprint after 0.3 s running,
 *     combat slide entry, jump shots, crouch drops, ADS while shooting, and quick combat strafes.
 *   - Aim humanization on usercmd_s->angles[0..1] (+0x34/+0x38, 20-bit sign+magnitude of deg/180):
 *     damped-spring overshoot after fast snaps, sustained spray drift, and small combat tremor.
 *
 * Controlled by wzm_settings.ini `[bots] humanlike=1/0` (falls back to `[game] humanbots`,
 * default 1; optional env override `WZM_HUMANLIKE_BOTS=0/1`). When disabled (`humanlike=0`),
 * immediately returns 0 so native 0x265d564 runs completely unmodified. */
#include "rt.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int         rt_settings_gen(void);

#define BOTS452_MAXC 200

/* Disassembly-verified 4.5.2 (build 22729281) addresses */
#define ADDR_BOT_BUILD_USERCMD   0x265d564ull
#define ADDR_BOT_SET_DIFF        0x265ea3cull
#define ADDR_BOT_SET_DIFF_VAL    0x265ee8cull
#define ADDR_LEVEL_PTR           0x54bfb78ull

/* Disassembly-verified 4.5.2 struct offsets */
#define OFF_CLIENT_BOT           0x6c0u
#define OFF_BOT_DIFF             0xb258u
#define OFF_ENT_PS               0x170u
#define OFF_ENT_HEALTH           0x1d8u
#define OFF_BOT_PS               0x1cd0u
#define OFF_PS_PMTYPE            0x10u
#define OFF_PS_ORIGIN            0x48u
#define OFF_PS_VELOCITY          0x54u
#define OFF_PS_LASTSTAND         0xffa8u
#define OFF_LEVEL_TIME           0x7cu
#define OFF_CMD_ANGLES           0x34u
#define OFF_CMD_FWD              0xccu
#define OFF_CMD_RIGHT            0xcdu

/* Disassembly-verified 4.5.2 usercmd_s::buttons[3] (MSB-first BitArray: bit N = 0x80000000u >> (N & 31)) */
#define BTN0_FIRE                0x80000000u /* bit 0  */
#define BTN0_SPRINT              0x40000000u /* bit 1  */
#define BTN0_CROUCH              0x00800000u /* bit 8  */
#define BTN0_JUMP                0x00400000u /* bit 9  */
#define BTN0_ADS                 0x00200000u /* bit 10 */
#define BTN1_TAC_SPRINT          0x00040000u /* bit 45 (buttons[1] bit 18) */

typedef struct {
    int   t, os_t, fire_t, fire_start, sprint_t, slide_t, crouch_until;
    int   next_jump, next_crouch, mskill_t, run_t, tac_t, strafe_t, strafe_dir;
    int   flick;
    float raw[2], acc[2], o[2], v[2], d[2], dv[2];
} Hb452Bot;

static const char *const k_hb_skill[][2] = {
    { "strafeChance", "0.6" },
    { "intelligentSprintLevel", "1" },
    { "cornerJumpChance", "0.3" },
    { "slideChance", "0.5" },
};

static const char *const k_hb_fire[][2] = {
    { "reactionTime", "80" },
    { "averageEnemySightTime", "150" },
    { "minAimResponse", "30" },
    { "maxAimResponse", "90" },
    { "minInaccuracy", "0.15" },
    { "maxInaccuracy", "0.45" },
    { "sightTurnAroundPenalty", "0.3" },
    { "awareViewAngle", "55" },
    { "minBurstFireTime", "600" },
    { "maxBurstFireTime", "1000" },
    { "minTimeBetweenBursts", "250" },
    { "maxTimeBetweenBursts", "450" },
    { "minNonAutoFireDelay", "100" },
    { "maxNonAutoFireDelay", "220" },
    { "adsDelayFireTime", "40" },
    { "chanceToSeekOutKiller", "1" },
    { "absoluteMaxWeapRangeScale_Rifle", "1.5" },
    { "absoluteMaxWeapRangeScale_SMG", "1.5" },
    { "absoluteMaxWeapRangeScale_MG", "1.5" },
    { "absoluteMaxWeapRangeScale_Pistol", "1.5" },
    { "absoluteMaxWeapRangeScale_Spread", "1.5" },
};

static const char *const k_hb_ads[][2] = {
    { "adsAllowed", "1" },
    { "fireFromHipDist", "0" },
};

static const char *const k_hb_hold[][2] = {
    { "minBurstFireTime", "6000" },
    { "maxBurstFireTime", "10000" },
    { "minTimeBetweenBursts", "0" },
    { "maxTimeBetweenBursts", "40" },
    { "minNonAutoFireDelay", "70" },
    { "maxNonAutoFireDelay", "140" },
};

static Hb452Bot g_hb[BOTS452_MAXC];
static volatile unsigned char g_hb_mu;
static uint32_t g_hb_rng = 0x9e3779b9u;
static int g_hb_cfg_gen = -1;
static int g_hb_cfg_on = 1;
static int g_hb_cfg_aggr = 1;
static int g_hb_cfg_combat = 15;
static int g_hb_logged_active;
static int g_hb_logged_off;
static int g_hb_stat[8];
static int g_hb_cst[10];
static int g_hb_stat_t;
static int g_hb_nstat;
static int g_hb_logs;

static inline void hb_lock(void) {
    while (__atomic_test_and_set(&g_hb_mu, __ATOMIC_ACQUIRE)) {}
}

static inline void hb_unlock(void) {
    __atomic_clear(&g_hb_mu, __ATOMIC_RELEASE);
}

static int hb_ptr_ok(uint64_t p) {
    return p >= 0x10000ull && p < 0x0001000000000000ull;
}

static uint32_t hb_rand(void) {
    uint32_t x = g_hb_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_hb_rng = x ? x : 0x9e3779b9u;
    return g_hb_rng;
}

static float hb_u(void) { return (float)(hb_rand() & 0xffffu) / 65535.f; }
static float hb_n(void) { return (hb_u() + hb_u() + hb_u() - 1.5f) * 1.41f; }
static float hb_abs(float x) { return x < 0.f ? -x : x; }
static float hb_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static float hb_wrap(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}

/* Matches 4.5.2 0x3b8ef84 / 0x3b8ef44 (20-bit sign + magnitude of degrees / 180) */
static float hb_dec(int32_t v) {
    float m = (float)(v & 0x7ffff) * (180.f / 524287.f);
    return ((v >> 19) & 1) ? -m : m;
}

static int32_t hb_enc(float a) {
    a = hb_wrap(a);
    int neg = a < 0.f;
    float m = neg ? -a : a;
    if (m > 180.f) m = 180.f;
    int32_t q = (int32_t)(m * (524287.f / 180.f) + 0.5f);
    if (q > 524287) q = 524287;
    return (neg << 19) | q;
}

static int32_t hb_level_time(void) {
    uint64_t lv = ld64(IMG(ADDR_LEVEL_PTR));
    if (!hb_ptr_ok(lv)) return 0;
    return (int32_t)ld32(lv + OFF_LEVEL_TIME);
}

static void hb_refresh_cfg(void) {
    int gen = rt_settings_gen();
    if (gen == g_hb_cfg_gen) return;
    g_hb_cfg_gen = gen;

    int prev_on = g_hb_cfg_on;
    const char *env = getenv("WZM_HUMANLIKE_BOTS");
    if (env && *env) {
        g_hb_cfg_on = atoi(env) != 0;
    } else {
        const char *s = rt_setting("bots", "humanlike", "");
        if (s && *s) g_hb_cfg_on = atoi(s) != 0;
        else {
            const char *legacy = rt_setting("game", "humanbots", "1");
            g_hb_cfg_on = !(legacy && atoi(legacy) == 0);
        }
    }

    const char *sa = rt_setting("bots", "aggressive", "");
    if (sa && *sa) g_hb_cfg_aggr = atoi(sa) != 0;
    else {
        const char *la = rt_setting("game", "humanbots_aggr", "1");
        g_hb_cfg_aggr = !(la && atoi(la) == 0);
    }

    const char *sc = rt_setting("bots", "combat", "");
    if (sc && *sc) g_hb_cfg_combat = atoi(sc);
    else {
        const char *lc = rt_setting("game", "humanbots_combat", "15");
        g_hb_cfg_combat = lc ? atoi(lc) : 15;
    }

    if (prev_on != g_hb_cfg_on || (!g_hb_cfg_on && !g_hb_logged_off)) {
        if (!g_hb_cfg_on) g_hb_logged_off = 1;
        fprintf(stderr, "[452-bots] human-like bots %s (aggressive=%d, combat=0x%x)\n",
                g_hb_cfg_on ? "on" : "off (native AI bypass)",
                g_hb_cfg_aggr, g_hb_cfg_combat);
        fflush(stderr);
    }
}

static int hb_set_val(Ctx *c, uint64_t bot, const char *name, const char *val) {
    c->x[0] = bot;
    c->x[1] = (uint64_t)(uintptr_t)name;
    c->x[2] = (uint64_t)(uintptr_t)val;
    c->x[30] = 0;
    rt_call(c, IMG(ADDR_BOT_SET_DIFF_VAL));
    return (int)(c->x[0] & 1u);
}

static void hb_apply_skills(Ctx *c, uint64_t bot, int aggr, int combat, int *out_hits, int *out_total) {
    int hits = 0, total = 0;
    for (size_t i = 0; i < sizeof k_hb_skill / sizeof k_hb_skill[0]; i++) {
        total++;
        hits += hb_set_val(c, bot, k_hb_skill[i][0], k_hb_skill[i][1]);
    }
    if (aggr) {
        for (size_t i = 0; i < sizeof k_hb_fire / sizeof k_hb_fire[0]; i++) {
            total++;
            hits += hb_set_val(c, bot, k_hb_fire[i][0], k_hb_fire[i][1]);
        }
    }
    if (combat & 2) {
        for (size_t i = 0; i < sizeof k_hb_ads / sizeof k_hb_ads[0]; i++) {
            total++;
            hits += hb_set_val(c, bot, k_hb_ads[i][0], k_hb_ads[i][1]);
        }
    }
    if (combat & 8) {
        for (size_t i = 0; i < sizeof k_hb_hold / sizeof k_hb_hold[0]; i++) {
            total++;
            hits += hb_set_val(c, bot, k_hb_hold[i][0], k_hb_hold[i][1]);
        }
    }
    if (out_hits) *out_hits = hits;
    if (out_total) *out_total = total;
}

void bots452_reset(int is_br) {
    (void)is_br;
    hb_lock();
    memset(g_hb, 0, sizeof g_hb);
    memset(g_hb_stat, 0, sizeof g_hb_stat);
    memset(g_hb_cst, 0, sizeof g_hb_cst);
    g_hb_stat_t = 0;
    g_hb_nstat = 0;
    g_hb_logs = 0;
    g_hb_logged_active = 0;
    g_hb_logged_off = 0;
    g_hb_cfg_gen = -1;
    hb_unlock();
}

static void bots452_apply(Ctx *c, uint64_t client, uint8_t *cmd, int is_br) {
    if (!hb_ptr_ok(client) || !cmd) return;
    uint64_t bot = ld64(client + OFF_CLIENT_BOT);
    if (!hb_ptr_ok(bot)) return;
    uint64_t ent = ld64(bot);
    if (!hb_ptr_ok(ent)) return;
    int id = (int)(int16_t)ld16(ent);
    if (id < 0 || id >= BOTS452_MAXC) return;

    uint64_t ps = ld64(ent + OFF_ENT_PS);
    if (!hb_ptr_ok(ps)) ps = ld64(bot + OFF_BOT_PS);
    if (!hb_ptr_ok(ps)) return;

    int32_t now = hb_level_time();
    if (now <= 0) return;

    int32_t health = (int32_t)ld32(ent + OFF_ENT_HEALTH);
    int32_t pm_type = (int32_t)ld32(ps + OFF_PS_PMTYPE);
    uint8_t downed = ld8(ps + OFF_PS_LASTSTAND);
    float pos_z = *(const float *)(uintptr_t)(ps + OFF_PS_ORIGIN + 8);
    if (health <= 0 || pm_type != 0 || downed || pos_z < -1000.f || (is_br && pos_z > 10000.f)) {
        g_hb[id].t = 0;
        g_hb[id].flick = 0;
        return;
    }

    Hb452Bot *h = &g_hb[id];
    int aggr = g_hb_cfg_aggr;
    int cm = g_hb_cfg_combat;

    /* Re-apply native bot difficulty settings every 20 s (and once on first active tick) */
    if (!h->mskill_t || now - h->mskill_t > 20000 || now < h->mskill_t) {
        int hits = 0, total = 0;
        Ctx sv = *c;
        hb_apply_skills(c, bot, aggr, cm, &hits, &total);
        *c = sv;
        h->mskill_t = now ? now : 1;
        if (!g_hb_logged_active) {
            hb_lock();
            if (!g_hb_logged_active) {
                g_hb_logged_active = 1;
                fprintf(stderr, "[452-bots] human-like bots active in %s (first bot=%d, skill_hits=%d/%d, aggr=%d, combat=0x%x)\n",
                        is_br ? "BR" : "TDM/MP", id, hits, total, aggr, cm);
                fflush(stderr);
            }
            hb_unlock();
        }
    }

    int dtm = h->t ? (now - h->t) : 50;
    h->t = now;
    if (dtm <= 0) return;
    if (dtm > 200) {
        dtm = 50;
        h->o[0] = h->o[1] = h->v[0] = h->v[1] = 0.f;
        h->d[0] = h->d[1] = h->dv[0] = h->dv[1] = 0.f;
        h->flick = 0;
        h->raw[0] = 999.f;
    }
    float dt = (float)dtm * 0.001f;

    uint32_t *btn = (uint32_t *)cmd;
    uint32_t b0 = btn[0];
    uint32_t b1 = btn[1];
    int32_t *ang = (int32_t *)(cmd + OFF_CMD_ANGLES);
    const float *vel = (const float *)(uintptr_t)(ps + OFF_PS_VELOCITY);
    float sp = vel[0] * vel[0] + vel[1] * vel[1];

    int firing = (b0 & BTN0_FIRE) != 0;
    if (firing) {
        if (!h->fire_t || now - h->fire_t > 300) h->fire_start = now;
        h->fire_t = now;
    }
    int fight = h->fire_t && (now - h->fire_t < 2500);

    hb_lock();
    g_hb_stat[6]++;
    if (fight) g_hb_stat[5]++;
    if (firing) g_hb_stat[7]++;
    if (!g_hb_stat_t) g_hb_stat_t = now;
    else if (now - g_hb_stat_t >= 30000) {
        if (g_hb_nstat++ < 200) {
            fprintf(stderr,
                    "[452-bots] hb last 30 s: overshoots %d, sprint frames %d, slides %d, jumps %d, crouches %d, fight frames %d of %d, firing %d (%s)\n",
                    g_hb_stat[0], g_hb_stat[1], g_hb_stat[2], g_hb_stat[3], g_hb_stat[4],
                    g_hb_stat[5], g_hb_stat[6], g_hb_stat[7], is_br ? "BR" : "multiplayer");
            if (cm) {
                int *q = g_hb_cst;
                fprintf(stderr,
                        "[452-bots] hb combat last 30 s: tactical sprints %d, ads frames %d, strafe turns %d, speed sprint %d / tactical %d, while shooting %d\n",
                        q[0], q[1], q[2],
                        q[4] ? q[3] / q[4] : 0,
                        q[6] ? q[5] / q[6] : 0,
                        q[9] ? q[8] / q[9] : 0);
            }
            fflush(stderr);
        }
        memset(g_hb_stat, 0, sizeof g_hb_stat);
        memset(g_hb_cst, 0, sizeof g_hb_cst);
        g_hb_stat_t = now;
    }

    /* Movement overrides */
    int8_t fwd = (int8_t)cmd[OFF_CMD_FWD];
    if (!fight && fwd > 60 && !(b0 & BTN0_CROUCH)) {
        b0 |= BTN0_SPRINT;
        h->sprint_t = now;
        g_hb_stat[1]++;
    }
    if (fight) {
        if (h->sprint_t && now - h->sprint_t < 400 && sp > 180.f * 180.f &&
            now - h->slide_t > 4000 && hb_u() < 0.6f) {
            b0 |= BTN0_SPRINT | BTN0_CROUCH;
            h->slide_t = now;
            h->crouch_until = now + 350;
            g_hb_stat[2]++;
        }
        if (!h->next_jump) h->next_jump = now + 1200 + (int)(hb_u() * 2500.f);
        else if (now >= h->next_jump) {
            if (hb_u() < 0.45f && sp > 40.f * 40.f) {
                b0 |= BTN0_JUMP;
                g_hb_stat[3]++;
            }
            h->next_jump = now + 1800 + (int)(hb_u() * 3500.f);
        }
        if (!h->next_crouch) h->next_crouch = now + 1500 + (int)(hb_u() * 3000.f);
        else if (now >= h->next_crouch) {
            if (firing && hb_u() < 0.4f) {
                h->crouch_until = now + 350 + (int)(hb_u() * 600.f);
                g_hb_stat[4]++;
            }
            h->next_crouch = now + 2500 + (int)(hb_u() * 4000.f);
        }
    } else {
        h->next_jump = 0;
        h->next_crouch = 0;
    }
    if (now < h->crouch_until) b0 |= BTN0_CROUCH;

    /* Combat layer: tactical sprint, ADS while shooting, left/right combat strafe */
    {
        int shooting = firing || (h->fire_t && now - h->fire_t < 500);
        float spd = sqrtf(sp);
        if ((cm & 1) && !fight && (b0 & BTN0_SPRINT) && !(b0 & BTN0_CROUCH)) {
            if (!h->run_t) h->run_t = now;
            if (now - h->run_t > 300 && fwd > 60) {
                b1 |= BTN1_TAC_SPRINT;
                if (!h->tac_t || now - h->tac_t > 1500) g_hb_cst[0]++;
                h->tac_t = now;
                g_hb_cst[5] += (int)spd;
                g_hb_cst[6]++;
            } else {
                g_hb_cst[3] += (int)spd;
                g_hb_cst[4]++;
            }
        } else {
            h->run_t = 0;
        }
        if ((cm & 2) && shooting && now - h->slide_t > 450) {
            b0 |= BTN0_ADS;
            b0 &= ~BTN0_SPRINT;
            b1 &= ~BTN1_TAC_SPRINT;
            g_hb_cst[1]++;
        }
        if (shooting) {
            g_hb_cst[8] += (int)spd;
            g_hb_cst[9]++;
        }
        if ((cm & 4) && shooting) {
            if (now >= h->strafe_t || now < h->strafe_t - 1000) {
                h->strafe_dir = (h->strafe_dir > 0) ? -1 : 1;
                h->strafe_t = now + 200 + (int)(hb_u() * 350.f);
                g_hb_cst[2]++;
            }
            cmd[OFF_CMD_RIGHT] = (uint8_t)(int8_t)(h->strafe_dir > 0 ? 127 : -127);
        }
    }
    btn[0] = b0;
    btn[1] = b1;

    /* Aim humanization: damped-spring snap overshoot, sustained spray drift, combat tremor */
    float raw[2] = { hb_dec(ang[0]), hb_dec(ang[1]) };
    if (h->raw[0] > 900.f) {
        h->raw[0] = raw[0];
        h->raw[1] = raw[1];
        hb_unlock();
        return;
    }
    float d0 = hb_wrap(raw[0] - h->raw[0]);
    float d1 = hb_wrap(raw[1] - h->raw[1]);
    h->raw[0] = raw[0];
    h->raw[1] = raw[1];
    float rate = (hb_abs(d0) + hb_abs(d1)) / dt;

    if (now - h->os_t < 600) {
        h->flick = 0;
    } else if (rate > 90.f) {
        if (!h->flick) {
            h->flick = 1;
            h->acc[0] = h->acc[1] = 0.f;
        }
        h->acc[0] += d0;
        h->acc[1] += d1;
    } else if (h->flick && rate < 30.f) {
        h->flick = 0;
        float mag = hb_abs(h->acc[0]) + hb_abs(h->acc[1]);
        if (mag > 8.f && hb_u() < ((fight || mag > 25.f) ? 0.8f : 0.5f)) {
            float A = hb_clamp(mag * (0.06f + 0.12f * hb_u()) + 0.4f + hb_u(), 0.8f, 7.f);
            float k = 1.9f * A * 11.f / mag;
            h->v[0] += h->acc[0] * k * 0.5f;
            h->v[1] += h->acc[1] * k;
            h->os_t = now;
            g_hb_stat[0]++;
        }
    }

    const float w0 = 11.f, z = 0.45f;
    for (int i = 0; i < 2; i++) {
        h->v[i] += (-w0 * w0 * h->o[i] - 2.f * z * w0 * h->v[i]) * dt;
        h->o[i] += h->v[i] * dt;
        h->o[i] = hb_clamp(h->o[i], -10.f, 10.f);
    }

    float sprayed = (firing && h->fire_start) ? (float)(now - h->fire_start) * 0.001f : 0.f;
    float amp = (sprayed > 0.35f) ? hb_clamp((sprayed - 0.35f) * 1.2f, 0.f, 1.8f) : 0.f;
    for (int i = 0; i < 2; i++) {
        h->dv[i] += (hb_n() * 6.f * amp - 3.f * h->dv[i] - 4.f * h->d[i]) * dt;
        h->d[i] += h->dv[i] * dt;
        if (amp == 0.f) h->d[i] *= 0.85f;
    }
    if (amp > 0.f) h->d[0] -= 0.6f * amp * dt;
    h->d[0] = hb_clamp(h->d[0], -3.f, 2.f);
    h->d[1] = hb_clamp(h->d[1], -2.5f, 2.5f);

    float tremor = fight ? 0.08f : 0.f;
    float p = hb_clamp(raw[0] + h->o[0] + h->d[0] + hb_n() * tremor, -85.f, 85.f);
    float y = raw[1] + h->o[1] + h->d[1] + hb_n() * tremor;
    ang[0] = hb_enc(p);
    ang[1] = hb_enc(y);

    if (g_hb_logs < 6 && hb_abs(h->o[1]) > 2.f) {
        g_hb_logs++;
        fprintf(stderr, "[452-bots] hb overshoot bot %d: view %.1f %.1f, offset %.2f %.2f, drift %.2f%s\n",
                id, raw[0], raw[1], h->o[0], h->o[1], h->d[1], firing ? ", firing" : "");
        fflush(stderr);
    }
    hb_unlock();
}

int bots452_usercmd_hook(Ctx *c, int is_br) {
    static __thread int in = 0;
    if (in) return 0;

    hb_lock();
    hb_refresh_cfg();
    int enabled = g_hb_cfg_on;
    hb_unlock();
    if (!enabled) {
        /* If toggled off mid-match after applying custom difficulty fields, restore native preset once. */
        uint64_t client = c->x[0];
        if (hb_ptr_ok(client)) {
            uint64_t bot = ld64(client + OFF_CLIENT_BOT);
            uint64_t ent = hb_ptr_ok(bot) ? ld64(bot) : 0;
            int id = hb_ptr_ok(ent) ? (int)(int16_t)ld16(ent) : -1;
            if (id >= 0 && id < BOTS452_MAXC && g_hb[id].mskill_t) {
                g_hb[id].mskill_t = 0;
                g_hb[id].t = 0;
                g_hb[id].flick = 0;
                Ctx sv = *c;
                c->x[0] = bot;
                c->x[1] = (uint64_t)ld8(bot + OFF_BOT_DIFF);
                c->x[30] = 0;
                rt_call(c, IMG(ADDR_BOT_SET_DIFF));
                *c = sv;
            }
        }
        return 0;
    }

    uint64_t client = c->x[0], cmd = c->x[1];
    in = 1;
    rt_call(c, IMG(ADDR_BOT_BUILD_USERCMD));
    in = 0;

    if (client && cmd) {
        Ctx sv = *c;
        bots452_apply(c, client, (uint8_t *)(uintptr_t)cmd, is_br);
        *c = sv;
    }
    return 1;
}
