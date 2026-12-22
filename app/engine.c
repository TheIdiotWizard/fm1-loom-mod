/* SPDX-License-Identifier: MPL-2.0 */
/* SEQ-8's engine (engine.h: LOOM-8's, its calls kept so that the pages and the sequencer stay LOOM-8's): no voices, no
 * effects, no master. The audio interrupt is the sequencer's clock: engine_render steps it a block at a time, a block
 * ahead while it plays on its own clock, and writes the metronome's click and nothing else.
 *
 * MIDI out goes by time. A block's notes, clock and transport wait in nq, each with the moment it is due (its frame in the
 * block, on plat_ticks24's clock); the 10 kHz tick (engine_tick) lets them go then, so they leave as far apart as the
 * sequencer placed them, not a block at a time. It holds one while the port's own queue is full and never drops a note's
 * end: past NQ_HIGH waiting, only notes' starts and the bend are refused. The CCs wait in a second queue, spread over the
 * block, sent when no note is due; how many a second is Setup's CC RATE (cc_budget): a DIN cable carries about 1,000
 * messages a second, notes included.
 *
 * The CC slots (dsp/seq8.h): each has a center, a random reach and two LFOs' reach. A value moves only when what it comes
 * to is another number; a hit's new random goes out with the block before its note (the sequencer being a block ahead), so
 * it is there when the note is. */
#include "engine.h"
#include "miditime.h"
#include "plat.h"
#include "app.h"
#include "fastmath.h"
#include "dsp/seq8.h"

#define POOL PLAT_POOL
/* LOOM-8's profiler: the whole render and the sequencer in it, the rest 0 */
#if LOOM_DIAG
volatile uint32_t eng_prof[ENG_PROF_N], eng_prof_frames, eng_prof_worst[ENG_PROF_N];
volatile uint32_t eng_vworst[NVOICE + 2];
volatile uint8_t eng_prof_reset;
volatile uint32_t eng_prof_drum[NTRK];
volatile uint32_t eng_pd[ENG_PD_N];
volatile uint16_t eng_pd_worst[ENG_PD_N], eng_pd_max[ENG_PD_N];
#endif
seq_t seq;
volatile uint8_t eng_step[NSEQT];
volatile uint16_t eng_peak[NALLTRK];
volatile uint8_t eng_drum_hit[NDRUM];
volatile int8_t eng_hit_trk;
volatile uint8_t eng_midi_hit[NTRK];
volatile uint8_t eng_voices, eng_voices_max = NVOICE;
volatile uint32_t eng_guard_count;
volatile uint8_t eng_usb_stereo;
volatile uint32_t eng_acid_lite_count;
volatile uint32_t eng_punch_drum, eng_punch_mel;
volatile float eng_pump_db, eng_clip;
volatile uint8_t eng_scene_now, eng_scene_cue = 0xFF;
int16_t eng_scope[SCOPE_N];
volatile uint32_t eng_scope_w;
volatile uint16_t eng_quiet;
volatile uint8_t eng_kit_silent;
volatile uint8_t eng_ghost[NTRK];
volatile uint8_t eng_amix[NTRK];
volatile uint16_t eng_heals;
volatile uint32_t eng_midi_drops;                 /* notes refused, the queue full (nothing listening, or too slow) */
static uint8_t epar[NALLTRK][NTP];                /* the parameters as they play: a lock's or a MOD lane's over the knob's */
static uint8_t (*ppar)[NTP];
static uint8_t lock_on[NALLTRK][NTP / 8 + 1];     /* bit: the parameter is under a lock */
static int16_t mst_live[NMS];                     /* the master's values a MOD lane holds (the CC macros), -1 none */
static int16_t bend_c[NTRK];                      /* the bend trick's cents */
static int8_t pan_off[NTRK];                      /* the arp's stereo */
static uint32_t metro_left;
static float metro_ph, metro_inc;
static int is_kit(int t) { return epar[t][TP_ENGINE] == EG_DRUMLINE; }
/* MIDI for the main loop (midicc.c): every CC, Program Change and the master channel's note-ons, and every track's
 * notes for the track on the screen (midicc.c key_midi), raw USB-MIDI
 * packets; the interrupt writes, the main loop reads (engine_cc_take); full, the newest is dropped. 64 is about
 * 17 ms of a busy controller's CCs between two UI frames (longer during a flash write) */
#define CCQ 64u
static volatile uint32_t ccq[CCQ];
static volatile uint8_t ccq_w, ccq_r;
static void ccq_put(uint32_t pkt)
{
    uint8_t w = ccq_w;
    if ((uint8_t)(w - ccq_r) >= CCQ)
        return;
    ccq[w % CCQ] = pkt;
    ccq_w = (uint8_t)(w + 1u);
}
int engine_cc_take(uint32_t *pkt)
{
    uint8_t r = ccq_r;
    if (r == ccq_w)
        return 0;
    *pkt = ccq[r % CCQ];
    ccq_r = (uint8_t)(r + 1u);
    return 1;
}

/* ------------------------------------------------------- command queue --- */
/* uint32 commands, single producer (main loop) / single consumer (audio ISR): type:4 | a:8 | b:8 | c:12 (C_PARAM: b
 * the parameter's low eight bits, c its value and, at bit 8, its ninth: synth.h NTP) */
enum { C_PARAM, C_ALL, C_KEY, C_KEYS_OFF, C_PUNCH, C_BRAIN_KEY, C_MASTER, C_PANIC,
       C_METRO, C_TEMPO, C_GROOVE, C_SCENE, C_POOL, C_NOP };     /* at most sixteen: the type is four bits */
#define CQ 512u
static uint32_t cq[CQ];
static volatile uint32_t cq_w, cq_r;

static __attribute__((noinline)) void cq_put(uint32_t type, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t f = plat_lock();         /* (two writers: the main loop and the keys' tick, ui.c app_tick, which may
                                       * come in between: one at a time) */
    uint32_t w = cq_w;
    if (w - cq_r < CQ) {              /* (full: dropped, a knob flood; the project still has the value) */
        cq[w % CQ] = (type << 28) | ((a & 0xFFu) << 20) | ((b & 0xFFu) << 12) | (c & 0xFFFu);
        __asm__ volatile("" ::: "memory");
        cq_w = w + 1;
    }
    plat_unlock(f);
}

/* the knob's value into the contiguous array the synth and the sequencer read (one byte: safe beside
 * the interrupt), then the command, for what needs doing with it (a kind change, a unit told) */
void engine_set(int trk, int param, int val)
{
    if (trk < 0 || trk >= NALLTRK || param < 0 || param >= NTP)
        return;
    if (val < 0)
        val = 0;
    if (val > 255)
        val = 255;
    ppar[trk][param] = (uint8_t)val;
    cq_put(C_PARAM, (uint32_t)trk, (uint32_t)param & 0xFFu, (uint32_t)val | ((uint32_t)param >> 8) << 8);
}
void engine_set_all(int trk)
{
    int k;
    if (trk < 0 || trk >= NALLTRK)
        return;
    for (k = 0; k < NTP; k++)
        ppar[trk][k] = proj.trk[trk].par[k];
    cq_put(C_ALL, (uint32_t)trk, 0, 0);
}
void engine_key(int trk, int note, int on, int vel)
{
    cq_put(C_KEY, (uint32_t)trk, (uint32_t)note, (uint32_t)((on ? 0x80u : 0u) | ((uint32_t)vel & 0x7Fu)));
}
int engine_key_heard(int note)
{
    return cq_r == cq_w && seq.kq_r == seq.kq_w ? seq.heard[note & 31] : -1;
}
void engine_keys_off(int trk) { cq_put(C_KEYS_OFF, (uint32_t)trk, 0, 0); }
void engine_punch(int fx, int on, int target_trk)
{
    cq_put(C_PUNCH, (uint32_t)fx, (uint32_t)(on != 0), (uint32_t)(target_trk < 0 ? 0xFF : target_trk));
}
void engine_brain_key(int note, int on) { cq_put(C_BRAIN_KEY, (uint32_t)note, (uint32_t)(on != 0), 0); }
void engine_master(int p, int val)
{
    if (p >= 0 && p < NMS)
        cq_put(C_MASTER, (uint32_t)p, 0, (uint32_t)val);
}
void engine_panic(void) { cq_put(C_PANIC, 0, 0, 0); }
void engine_amix(int trk, int st, int keys)
{
    if (trk < 0 || trk >= NTRK)
        return;
    eng_amix[trk] = (uint8_t)st;
    seq.xkit[trk] = (uint16_t)keys;
    {
        uint8_t m = 0;
        for (int t = 0; t < NTRK; t++)
            m |= (uint8_t)((eng_amix[t] != AMIX_ON) << t);
        seq.xmute = m;
    }
}
void engine_pool_fresh(void) {}
void engine_metronome(int mode) { cq_put(C_METRO, (uint32_t)mode, 0, 0); }
void engine_tempo(int bpm_x10)                  /* 400..3000 fits the command's twelve-bit value */
{
    if (bpm_x10 < 400)
        bpm_x10 = 400;
    if (bpm_x10 > 3000)
        bpm_x10 = 3000;
    cq_put(C_TEMPO, 0, 0, (uint32_t)bpm_x10);
}
void engine_groove(int type)
{
    if (type >= 0 && type < NGROOVE)
        cq_put(C_GROOVE, (uint32_t)type, 0, 0);
}
void engine_scene(int scene, int when)
{
    if (scene >= 0 && scene < NSCENE)
        cq_put(C_SCENE, (uint32_t)scene, (uint32_t)(when == SCENE_END ? 2 : when == SCENE_BAR), 0);
}
void engine_transport(int what)                 /* the sequencer's flags: written from any context */
{
    switch (what) {
    case 0: seq_stop(&seq); break;
    case 1: seq_start(&seq, 0); break;
    case 2: seq_continue(&seq); break;
    default: seq_start(&seq, 1); break;
    }
}

/* ------------------------------------------------------------- MIDI out --- */
#if defined(PLAT_HOST) && !defined(PLAT_WEB)
static void host_midi_out(uint32_t pkt);          /* (host.c: the simulator's log of it not counted as work) */
#define ENG_MIDI_OUT host_midi_out
#else
static void eng_midi_out(uint32_t pkt) { plat_midi_send(pkt, TO_USB | TO_BLE); }
#define ENG_MIDI_OUT eng_midi_out
#endif
#define TICKS_MS 24000u
#if defined(PLAT_HOST) && !defined(PLAT_WEB)              /* (the simulator's time runs as fast as it can: its own) */
static uint32_t host_t10;
static uint32_t out_now(void) { return plat_ms() * TICKS_MS + host_t10 * (TICKS_MS / 10u); }
#else
#define out_now plat_ticks24
#endif
#define FRAME_Q8 139320u                          /* a frame's ticks, Q8 (24 MHz / 44100) */
#define NQ 512u                                   /* the notes waiting (a power of two); past NQ_HIGH no more starts */
#define NQ_HIGH 384u
#define XQ 64u                                    /* the CCs waiting */
typedef struct { uint32_t pkt, due; } out_t;
static out_t nq[NQ] POOL, xq[XQ] POOL;
static volatile uint32_t nq_w, nq_r, xq_w, xq_r;
static uint32_t blk_t0, blk_n;                    /* this block's start as MIDI out has it (glides after the render's
                                                   * own, a few us off a time), its frames; the frame playing */
static uint32_t cur_fr;
static uint32_t due_at(uint32_t fr) { return blk_t0 + (uint32_t)((uint64_t)fr * FRAME_Q8 >> 8); }
static void out_clock(uint32_t n)
{
    const uint32_t now = out_now();
    const int32_t per = (int32_t)((uint64_t)blk_n * FRAME_Q8 >> 8);
    const int32_t err = (int32_t)(now - (blk_t0 + (uint32_t)per));
    if (!blk_n || err > 2 * per || err < -2 * per)
        blk_t0 = now;
    else
        blk_t0 += (uint32_t)(per + err / 16);
    blk_n = n;
}
static float cc_tok;                              /* messages the port can take now (cc_budget) */
static void out_note(uint32_t pkt)                /* the render: a note, the clock, the transport */
{
    const uint32_t w = nq_w, used = w - nq_r, ty = pkt >> 12 & 15u;
    uint32_t due = due_at(cur_fr);
    static uint32_t last;
    if (used >= NQ || (used >= NQ_HIGH && ty != 8u && ty != 15u)) {
        eng_midi_drops++;
        return;
    }
    if (used && (int32_t)(due - last) < 0)
        due = last;                               /* (never ahead of the one before it) */
    last = due;
    nq[w % NQ].pkt = pkt;
    nq[w % NQ].due = due;
    __asm__ volatile("" ::: "memory");
    nq_w = w + 1u;
    cc_tok -= ty == 15u ? 0.34f : 1.0f;
}
static int out_cc(int ch, int num, int v, uint32_t due)   /* a CC, a bend (v 0..16383) or the touch: 0 no room */
{
    const uint32_t w = xq_w;
    uint32_t p;
    if (w - xq_r >= XQ)
        return 0;
    if (num == SQ_BEND)
        p = 0x0Eu | (0xE0u | (uint32_t)ch) << 8 | ((uint32_t)v & 127u) << 16 | ((uint32_t)v >> 7 & 127u) << 24;
    else if (num == SQ_TOUCH)
        p = 0x0Du | (0xD0u | (uint32_t)ch) << 8 | ((uint32_t)v & 127u) << 16;
    else
        p = 0x0Bu | (0xB0u | (uint32_t)ch) << 8 | ((uint32_t)num & 127u) << 16 | ((uint32_t)v & 127u) << 24;
    xq[w % XQ].pkt = p;
    xq[w % XQ].due = due;
    __asm__ volatile("" ::: "memory");
    xq_w = w + 1u;
    cc_tok -= 1.0f;
    return 1;
}
/* the 10 kHz tick (ui.c app_tick_fast; nested in the render): what is due goes to the ports. A full port holds it (30 ms:
 * past that nobody reads there, and it goes to whoever does) */
#define HOLD_T (30u * TICKS_MS)
void engine_tick(void)
{
#if defined(PLAT_HOST) && !defined(PLAT_WEB)
    static uint32_t ms;
    host_t10 = ms == plat_ms() ? host_t10 + 1u : 0u;
    ms = plat_ms();
    host_t10 = host_t10 > 9u ? 9u : host_t10;
#endif
    const uint32_t now = out_now();
    for (int g = 0; g < 16 && nq_r != nq_w; g++) {
        const out_t e = nq[nq_r % NQ];
        if ((int32_t)(now - e.due) < 0)
            break;
        if (!plat_midi_out_room(TO_USB | TO_BLE) && now - e.due < HOLD_T)
            return;
        ENG_MIDI_OUT(e.pkt);
        __asm__ volatile("" ::: "memory");
        nq_r = nq_r + 1u;
    }
    if (xq_r != xq_w) {
        const out_t e = xq[xq_r % XQ];
        if ((int32_t)(now - e.due) < 0)
            return;
        if (plat_midi_out_room(TO_USB | TO_BLE) < 16u && now - e.due < HOLD_T)
            return;                               /* (the last places are the notes') */
        ENG_MIDI_OUT(e.pkt);
        __asm__ volatile("" ::: "memory");
        xq_r = xq_r + 1u;
    }
}

/* ------------------------------------------------------------- CC slots --- */
/* what a track can send besides notes: its four slots, then its bend (the bend trick, the warble throw: when no slot has
 * the bend), its pan (CC 10: the Mix page, the pan throw, the arp's stereo), its level (CC 7: the Mix page) */
enum { SL_BND = SQ_NSLOT, SL_PAN, SL_LEV, SL_NOUT };
#define SENT_NONE 0xFFFFu
typedef struct {
    float ph, held, next;                         /* phase 0..1, the random shapes' value and the one after */
    float now;                                    /* -1..1 */
} lfo_t;
typedef struct {
    lfo_t l[2];
    float rnd[SQ_NSLOT];                          /* the last hit's random, -1..1 */
    float since;                                  /* seconds since the last hit (the LFOs' fade) */
    uint16_t want[SL_NOUT], sent[SL_NOUT];
    uint8_t num[SL_NOUT];                         /* the number each went out as */
    uint8_t on;                                   /* bit: that output has something to say */
    uint8_t urgent;                               /* a hit's: before the other tracks' */
    uint8_t touched;                              /* bit: turned by hand (sent though the transport stands) */
    uint8_t pat, prog;                            /* the pattern whose program was asked for last */
} mod_t;
static mod_t md_[NTRK];
static uint32_t rng_ = 0x2545F491u;
static float rnd1(void)                           /* -1..1 */
{
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return (float)(int32_t)rng_ * (1.0f / 2147483648.0f);
}
static void mod_forget(int t, int k)              /* (k < 0: all) the next value goes out whatever it is */
{
    for (int i = 0; i < SL_NOUT; i++)
        if (k < 0 || i == k)
            md_[t].sent[i] = SENT_NONE;
}
static void hit(int t, int lane)                  /* a note or a lane of track t about to play: its slots' new randoms, its
                                                   * LFOs that start on notes. A Volca Drum's part's CC: its lane's alone */
{
    mod_t *m = &md_[t];
    const uint8_t *p = epar[t];
    for (int k = 0; k < SQ_NSLOT; k++) {
        const int own = lane >= 0 ? sq_cc_lane(p[SQ_SET], p[SQ_NUM(k)]) : -1;
        if (p[SQ_RND(k)] && (own < 0 || own == lane)) {
            m->rnd[k] = rnd1();
            m->urgent = 1;
        }
    }
    for (int q = 0; q < 2; q++)
        if (!p[SQ_LFO(q, SQL_START)])
            m->l[q].ph = 0.0f, m->l[q].held = m->l[q].next, m->l[q].next = rnd1();
    m->since = 0.0f;
}
static float lfo_run(lfo_t *l, const uint8_t *p, int q, float dt, float bpm)
{
    float x = l->ph + sq_lfo_hz(p[SQ_LFO(q, SQL_RATE)], bpm) * dt;
    if (x >= 1.0f) {
        x -= (float)(int)x;
        l->held = l->next;
        l->next = rnd1();
    }
    l->ph = x;
    switch (p[SQ_LFO(q, SQL_SHAPE)] % SQ_NWAVE) {
    case SQW_SINE: return fm_sin_turns(x);
    case SQW_TRI: return x < 0.25f ? 4.0f * x : x < 0.75f ? 2.0f - 4.0f * x : 4.0f * x - 4.0f;
    case SQW_UP: return 2.0f * x - 1.0f;
    case SQW_DOWN: return 1.0f - 2.0f * x;
    case SQW_SQUARE: return x < 0.5f ? 1.0f : -1.0f;
    case SQW_RANDOM: return l->held;
    default: return l->held + (l->next - l->held) * x * x * (3.0f - 2.0f * x);
    }
}
static int mst_now(int m) { return mst_live[m] >= 0 ? mst_live[m] : proj.master[m]; }
/* the Throws page's three knobs: slot 1 of every kit, of every melodic track, of them all, moved by as much */
static float macro(int t)
{
    return (float)(mst_now(seq_is_perc(&seq, t) ? MS_DFILT : MS_MELF) - 64) + (float)(mst_now(MS_MFILT) - 64);
}
static int lk_on(int t, int p) { return lock_on[t][p >> 3] >> (p & 7) & 1; }
/* a slot's center: a lock's or a MOD lane's, else the pattern's own (0 hands off, 1..128) */
static int slot_ctr(int t, int k)
{
    return lk_on(t, SQ_CTR(k)) ? epar[t][SQ_CTR(k)] : seq.P->pat[t][seq.ppat[t] % NPATT].ctr[k];
}
static float pan_ph, vib_ph;
static void want(mod_t *m, int i, int num, int v)
{
    if (m->num[i] != num)
        m->num[i] = (uint8_t)num, m->sent[i] = SENT_NONE;
    m->want[i] = (uint16_t)v;
    m->on |= (uint8_t)(1u << i);
}
volatile uint8_t eng_slot_now[NTRK][SQ_NSLOT];    /* each slot's value now + 1, 0 none (the pages' dot) */
static void mods_run(uint32_t n)                  /* once a block: what every output of every track should be at */
{
    const float dt = (float)n * (1.0f / 44100.0f), bpm = seq_tempo(&seq);
    pan_ph += dt * 2.0f;
    vib_ph += dt * 6.0f;
    pan_ph -= pan_ph >= 1.0f ? 1.0f : 0.0f;
    vib_ph -= vib_ph >= 1.0f ? 1.0f : 0.0f;
    for (int t = 0; t < NTRK; t++) {
        mod_t *m = &md_[t];
        const uint8_t *p = epar[t];
        const uint32_t px = seq_punch_mask(&seq, t);
        const int range = tp_bend_semi(p[TP_BEND]), was = m->on;
        float l[2], cents = (float)bend_c[t], fade;
        int bnd = -1;
        if (px >> PX_WARBLE & 1u)
            cents += 35.0f * fm_sin_turns(vib_ph);
        m->since += dt;
        m->on = 0;
        for (int q = 0; q < 2; q++) {
            const float ft = (float)p[SQ_LFO(q, SQL_FADE)] * (4.0f / 127.0f);
            fade = ft > 0.0f && m->since < ft ? m->since / ft : 1.0f;
            l[q] = seq.playing ? lfo_run(&m->l[q], p, q, dt, bpm) * fade : 0.0f;
            m->l[q].now = l[q];
        }
        for (int k = 0; k < SQ_NSLOT; k++) {
            const int c = slot_ctr(t, k), num = p[SQ_NUM(k)];
            float v;
            eng_slot_now[t][k] = 0;
            if (!c)
                continue;                         /* (hands off) */
            v = (float)(c - 1) + m->rnd[k] * (float)p[SQ_RND(k)] * 0.64f +
                (l[0] * (float)((int)p[SQ_L1(k)] - 64) + l[1] * (float)((int)p[SQ_L2(k)] - 64)) * (64.0f / 63.0f);
            if (!k)
                v += macro(t);
            v = v < 0.0f ? 0.0f : v > 127.0f ? 127.0f : v;
            eng_slot_now[t][k] = (uint8_t)(v + 1.5f);
            if (num == SQ_BEND) {                 /* (fine: 14 bits; the bend trick and the warble on it) */
                const float b = 8192.0f + (v - 64.0f) * 128.0f + cents * (range ? 81.92f / (float)range : 0.0f);
                bnd = k;
                want(m, k, num, (int)(b < 0.0f ? 0.0f : b > 16383.0f ? 16383.0f : b));
            } else
                want(m, k, num, (int)(v + 0.5f));
        }
        if (bnd < 0 && (cents != 0.0f || (was >> SL_BND & 1 && m->sent[SL_BND] != 8192u))) {
            const float b = 8192.0f + cents * (range ? 81.92f / (float)range : 0.0f);
            want(m, SL_BND, SQ_BEND, (int)(b < 0.0f ? 0.0f : b > 16383.0f ? 16383.0f : b));   /* (and home again) */
        }
        {
            const int sway = (px >> PX_PAN & 1u) || pan_off[t];
            int v = (int)p[TP_PAN] + pan_off[t] + (px >> PX_PAN & 1u ? (int)(fm_sin_turns(pan_ph) * 60.0f) : 0);
            v = v < 0 ? 0 : v > 127 ? 127 : v;
            if (sway || (m->touched >> SL_PAN & 1) || (was >> SL_PAN & 1 && m->sent[SL_PAN] != (uint16_t)v))
                want(m, SL_PAN, 10, v);
            if (m->touched >> SL_LEV & 1)
                want(m, SL_LEV, 7, p[TP_LEVEL]);
        }
    }
}
static void cc_budget(uint32_t n)                 /* Setup's CC RATE: DIN, 850 messages a second in all; USB, 6,000 */
{
    const float r = (seq.send_notes ? 6000.0f : 850.0f) * (float)n * (1.0f / 44100.0f);
    cc_tok += r;
    if (cc_tok > 2.0f * r + 1.0f)
        cc_tok = 2.0f * r + 1.0f;
    if (cc_tok < -24.0f)
        cc_tok = -24.0f;
}
static void mods_send(void)                       /* what changed, as many as the budget has: the tracks a hit is coming on
                                                   * first, then round from where the last block stopped */
{
    static uint32_t rr;
    uint32_t left = 0, i, sent = 0;
    const uint32_t now = out_now(), end = due_at(blk_n), gap = (int32_t)(end - now) > 0 ? end - now : 0u;
    for (int pass = 0; pass < 2; pass++)
        for (i = 0; i < NTRK * SL_NOUT; i++) {
            const uint32_t j = (rr + i) % (NTRK * SL_NOUT);
            const int t = (int)(j / SL_NOUT), o = (int)(j % SL_NOUT);
            mod_t *m = &md_[t];
            if ((pass == 0) != (m->urgent && o < SQ_NSLOT))
                continue;
            if (!(m->on >> o & 1) || m->sent[o] == m->want[o] || (!seq.playing && !(m->touched >> o & 1) && !m->urgent && o < SQ_NSLOT))
                continue;
            if (cc_tok < 1.0f || !out_cc(tp_midi_ch(epar[t], t), m->num[o], m->want[o], now + gap * sent / 12u)) {
                left = j + 1u;
                break;
            }
            sent += sent < 11u;
            m->sent[o] = m->want[o];
        }
    if (left)
        rr = left - 1u;
    for (int t = 0; t < NTRK; t++)
        md_[t].urgent = 0;
}
static void prog_run(void)                        /* a pattern's program as it starts */
{
    for (int t = 0; t < NTRK; t++) {
        const uint8_t pt = seq.ppat[t] % NPATT, pg = seq.P->pat[t][pt].prog;
        if (!seq.playing && !(md_[t].touched >> 7 & 1))
            continue;
        if (pt == md_[t].pat && pg == md_[t].prog && !(md_[t].touched >> 7 & 1))
            continue;
        md_[t].touched &= 0x7Fu;
        if (pg && xq_w - xq_r < XQ - 4u) {
            const uint32_t w = xq_w;
            xq[w % XQ].pkt = 0x0Cu | (0xC0u | (uint32_t)tp_midi_ch(epar[t], t)) << 8 | (uint32_t)(pg - 1u) << 16;
            xq[w % XQ].due = out_now();
            __asm__ volatile("" ::: "memory");
            xq_w = w + 1u;
            mod_forget(t, -1);                    /* (another sound there: the centers again) */
        }
        md_[t].pat = pt, md_[t].prog = pg;
    }
}

/* ------------------------------------------------------------- params --- */
static void apply_param(int trk, int param, int val)       /* ISR: C_PARAM */
{
    seq_mod_hand(&seq, trk, param);                         /* (a MOD lane on it lets go: the hand's now) */
    if (!lk_on(trk, param))
        epar[trk][param] = (uint8_t)val;
    if (trk == AUX_BRAIN && param == TP_E4)
        seq.brain_link = (uint8_t)(val > NTRK ? NTRK : val);
    if (trk >= NTRK)
        return;
    if (param >= SQ_CTR(0) && param <= SQ_CTR(3))
        md_[trk].touched |= (uint8_t)(1u << (param - SQ_CTR(0)));
    else if (param == TP_PAN || param == TP_LEVEL)
        md_[trk].touched |= (uint8_t)(1u << (param == TP_PAN ? SL_PAN : SL_LEV));
    else if (param == SQ_PROG)
        md_[trk].touched |= 0x80u;
    else if (param == TP_ENGINE || param == SQ_CHAN)
        mod_forget(trk, -1);
}
static void apply_all(int trk)                             /* ISR: C_ALL (a load, a paste) */
{
    for (int p = 0; p < NTP; p++)
        lock_on[trk][p >> 3] = 0;
    for (int p = 0; p < NTP; p++)
        epar[trk][p] = ppar[trk][p];
    if (trk == AUX_BRAIN)
        seq.brain_link = (uint8_t)(epar[trk][TP_E4] > NTRK ? NTRK : epar[trk][TP_E4]);
    if (trk < NTRK) {
        mod_forget(trk, -1);
        md_[trk].touched = 0;
        md_[trk].pat = 0xFF;
    }
}

/* ------------------------------------------------------- sequencer sink --- */
#ifdef PLAT_HOST
static uint32_t host_drum_hits, host_note_ons;
static int16_t host_mst_live[NMS];
#endif
static uint8_t in_la;                                      /* the queue is playing back: its hits' randoms went already */
static void peak(int t, int vel)
{
    const uint16_t v = (uint16_t)(vel * 129);
    if (v > eng_peak[t])
        eng_peak[t] = v;
}
static void s_note_on(void *x, int trk, int note, int vel, int glide_ms, uint32_t tag)
{
    (void)x, (void)note, (void)glide_ms, (void)tag;
    if (trk < 0 || trk >= NTRK)
        return;
    if (!in_la)
        hit(trk, -1);
#ifdef PLAT_HOST
    host_note_ons++;
#endif
    peak(trk, vel);
}
static void s_ghost(void *x, int trk, int sound, int vel)
{
    (void)x, (void)sound;
    if (trk >= 0 && trk < NTRK && (uint8_t)vel > eng_ghost[trk])
        eng_ghost[trk] = (uint8_t)vel;
}
static void s_note_off(void *x, int trk, uint32_t tag) { (void)x, (void)trk, (void)tag; }
static void s_drum(void *x, int trk, int sound, int vel, int pitch_semi, int short_gate, int long_tail)
{
    (void)x, (void)pitch_semi, (void)short_gate, (void)long_tail;
    if (trk < 0 || trk >= NTRK || sound < 0 || sound >= NDRUM)
        return;
    if (!in_la)
        hit(trk, sound);
#ifdef PLAT_HOST
    host_drum_hits++;
#endif
    peak(trk, vel);
    if (trk == eng_hit_trk)
        eng_drum_hit[sound] = (uint8_t)(vel >= 127 ? 255 : vel * 2);
}
static void s_drum_off(void *x, int trk, int sound) { (void)x, (void)trk, (void)sound; }
static void s_pan(void *x, int trk, int pan)
{
    (void)x;
    if (trk >= 0 && trk < NTRK)
        pan_off[trk] = (int8_t)(pan < -64 ? -64 : pan > 63 ? 63 : pan);
}
static void s_lock(void *x, int trk, int param, int val)
{
    (void)x;
    if (trk == MODT_MST) {
        if (param >= 0 && param < NMS) {
            mst_live[param] = (int16_t)(val == LOCK_NONE ? -1 : val);
#ifdef PLAT_HOST
            host_mst_live[param] = mst_live[param];
#endif
        }
        return;
    }
    if (trk < 0 || trk >= NALLTRK || param < 0 || param >= NTP)
        return;
    if (val == LOCK_NONE) {
        lock_on[trk][param >> 3] &= (uint8_t)~(1u << (param & 7));
        epar[trk][param] = ppar[trk][param];
    } else {
        lock_on[trk][param >> 3] |= (uint8_t)(1u << (param & 7));
        epar[trk][param] = (uint8_t)val;
    }
}
void engine_view(int trk, int param)                      /* par[] shows another pattern's center: no hand's turn */
{
    if (!lk_on(trk, param))
        epar[trk][param] = ppar[trk][param];
}
int engine_live(int trk, int param)
{
    if (trk < 0 || trk >= NALLTRK || param < 0 || param >= NTP)
        return -1;
    return lk_on(trk, param) ? epar[trk][param] : -1;
}
static void s_bend(void *x, int trk, int cents)
{
    (void)x;
    if (trk >= 0 && trk < NTRK)
        bend_c[trk] = (int16_t)cents;
}
static void s_punch(void *x, uint32_t drum_mask, uint32_t mel_mask)
{
    (void)x;
    eng_punch_drum = drum_mask;
    eng_punch_mel = mel_mask;
}
static void s_midi(void *x, uint8_t st, uint8_t d1, uint8_t d2)
{
    uint32_t cin = st >= 0xF0 ? 0x0Fu : (uint32_t)(st >> 4);
    (void)x;
    if ((st & 0xF0) == 0x90 && d2)                   /* (a MIDI track's picture: its port lights; every track on
                                                      * the channel) */
        for (int t = 0; t < NTRK; t++)
            if (tp_midi_ch(epar[t], t) == (st & 15))
                eng_midi_hit[t] = 255;
    out_note(cin | ((uint32_t)st << 8) | ((uint32_t)d1 << 16) | ((uint32_t)d2 << 24));
}
static void s_step(void *x, int trk, int step)
{
    (void)x;
    if (trk >= 0 && trk < NSEQT)
        eng_step[trk] = (uint8_t)step;
}
static void s_scene(void *x, int scene)
{
    (void)x;
    eng_scene_now = (uint8_t)scene;
}
static void s_metro(void *x, int accent)
{
    (void)x;
    metro_left = 1800u;                                  /* 40 ms */
    metro_ph = 0.0f;
    metro_inc = (accent ? 1760.0f : 1320.0f) / 44100.0f;
}
/* ---------------------------------------------------------- the look-ahead --- */
/* The sequencer runs a block ahead of the sound: at the end of each block it moves through the next one, its calls
 * to the sink queued here with their frames, and the next block plays them back at those frames, its stretches cut
 * where the sequencer's were. The total is the same; a step's work lands in the block before the one that sounds it
 * (a section change: the step's work in the light block before it, the voices it starts in their own). Live while
 * stopped and on an external clock (its ticks fire the steps: nothing to see ahead), and on the block that starts
 * the transport (then ahead from the next). The keys stay live: seq_keys_live at the block's start. What the
 * sequencer reads from the main loop (a knob it uses, a stop, a scene now) reaches the sound a block later. */
enum { LA_NOTE_ON, LA_NOTE_OFF, LA_DRUM, LA_LOCK, LA_BEND, LA_PUNCH, LA_MIDI, LA_STEP, LA_SCENE, LA_METRO, LA_PAN,
       LA_DRUM_OFF, LA_GHOST, LA_CUT };
typedef struct { uint16_t at; uint8_t kind, trk; int16_t a, b; uint32_t c; } la_ev_t;
#define LA_N 512                                          /* (the demos: 37..51 a block; stress, every voice busy: 171) */
static la_ev_t la_q[LA_N] POOL;
static uint16_t la_n, la_at, la_frames;                  /* events queued; the frame the next goes at; the block's */
static uint8_t la_ok;                                     /* the queue is this block's: play it back */
static uint8_t la_enable = 1;                             /* (the host: LOOM_LOOKAHEAD=0 for the old way, to compare) */
static uint32_t la_lost, la_most;                         /* events that found the queue full (played at once);
                                                           * the most a block queued */
#ifdef PLAT_HOST
void engine_lookahead(int on) { la_enable = (uint8_t)(on != 0); }   /* (host.c: LOOM_LOOKAHEAD) */
uint32_t engine_lookahead_most(void) { return la_most; }
uint32_t engine_lookahead_lost(void) { return la_lost; }
#endif
static const seq_sink_t SINK;
static la_ev_t *la_put(int kind, int trk)
{
    la_ev_t *e;
    if (la_n >= LA_N) {
        la_lost++;
        return 0;
    }
    e = &la_q[la_n++];
    e->at = la_at;
    e->kind = (uint8_t)kind;
    e->trk = (uint8_t)trk;
    e->a = e->b = 0;
    e->c = 0;
    return e;
}
static void r_note_on(void *x, int trk, int note, int vel, int glide_ms, uint32_t tag)
{
    if (trk >= 0 && trk < NTRK)
        hit(trk, -1);                                     /* (now: its randoms' CCs a block before it) */
    la_ev_t *e = la_put(LA_NOTE_ON, trk);
    if (!e) { SINK.note_on(x, trk, note, vel, glide_ms, tag); return; }
    e->a = (int16_t)(note | vel << 8);
    e->b = (int16_t)glide_ms;
    e->c = tag;
}
static void r_note_off(void *x, int trk, uint32_t tag)
{
    la_ev_t *e = la_put(LA_NOTE_OFF, trk);
    if (!e) { SINK.note_off(x, trk, tag); return; }
    e->c = tag;
}
static void r_drum(void *x, int trk, int sound, int vel, int pitch_semi, int short_gate, int long_tail)
{
    if (trk >= 0 && trk < NTRK)
        hit(trk, sound);
    la_ev_t *e = la_put(LA_DRUM, trk);
    if (!e) { SINK.drum(x, trk, sound, vel, pitch_semi, short_gate, long_tail); return; }
    e->a = (int16_t)(sound | vel << 8);
    e->b = (int16_t)pitch_semi;
    e->c = (uint32_t)(short_gate & 0xFFFF) | (uint32_t)long_tail << 16;
}
static void r_lock(void *x, int trk, int param, int val)
{
    SINK.lock(x, trk, param, val);                        /* (now: a lock's CC a block before its step's note) */
}
static void r_bend(void *x, int trk, int cents)
{
    la_ev_t *e = la_put(LA_BEND, trk);
    if (!e) { SINK.bend(x, trk, cents); return; }
    e->b = (int16_t)cents;
}
static void r_punch(void *x, uint32_t drum_mask, uint32_t mel_mask)
{
    la_ev_t *e = la_put(LA_PUNCH, 0);
    if (!e) { SINK.punch(x, drum_mask, mel_mask); return; }
    e->a = (int16_t)(mel_mask & 0xFFFFu);
    e->b = (int16_t)(mel_mask >> 16);
    e->c = drum_mask;
}
static void r_midi(void *x, uint8_t st, uint8_t d1, uint8_t d2)
{
    la_ev_t *e = la_put(LA_MIDI, 0);
    if (!e) { SINK.midi(x, st, d1, d2); return; }
    e->a = (int16_t)(st | d1 << 8);
    e->b = d2;
}
static void r_step(void *x, int trk, int step)
{
    la_ev_t *e = la_put(LA_STEP, trk);
    if (!e) { SINK.step(x, trk, step); return; }
    e->a = (int16_t)step;
}
static void r_scene(void *x, int scene)
{
    la_ev_t *e = la_put(LA_SCENE, 0);
    if (!e) { SINK.scene(x, scene); return; }
    e->a = (int16_t)scene;
}
static void r_metro(void *x, int accent)
{
    la_ev_t *e = la_put(LA_METRO, 0);
    if (!e) { SINK.metro(x, accent); return; }
    e->a = (int16_t)accent;
}
static void r_pan(void *x, int trk, int pan)
{
    la_ev_t *e = la_put(LA_PAN, trk);
    if (!e) { SINK.pan(x, trk, pan); return; }
    e->b = (int16_t)pan;
}
static void r_drum_off(void *x, int trk, int sound)
{
    la_ev_t *e = la_put(LA_DRUM_OFF, trk);
    if (!e) { SINK.drum_off(x, trk, sound); return; }
    e->a = (int16_t)sound;
}
static void r_ghost(void *x, int trk, int sound, int vel)
{
    la_ev_t *e = la_put(LA_GHOST, trk);
    if (!e) { SINK.ghost(x, trk, sound, vel); return; }
    e->a = (int16_t)(sound | vel << 8);
}
static const seq_sink_t REC = {
    .note_on = r_note_on, .note_off = r_note_off, .drum = r_drum, .lock = r_lock, .bend = r_bend, .punch = r_punch,
    .midi = r_midi, .step = r_step, .scene = r_scene, .metro = r_metro, .pan = r_pan, .drum_off = r_drum_off,
    .ghost = r_ghost, .ctx = 0};
/* the queued calls at frame at, from *i on, through the sink */
static void la_play(uint32_t at, uint32_t *i)
{
    in_la = 1;
    cur_fr = at;
    for (; *i < la_n && la_q[*i].at == at; (*i)++) {
        const la_ev_t *e = &la_q[*i];
        int t = e->trk;
        switch (e->kind) {
        case LA_NOTE_ON: SINK.note_on(0, t, e->a & 0xFF, (e->a >> 8) & 0xFF, e->b, e->c); break;
        case LA_NOTE_OFF: SINK.note_off(0, t, e->c); break;
        case LA_DRUM: SINK.drum(0, t, e->a & 0xFF, (e->a >> 8) & 0xFF, e->b, (int16_t)(e->c & 0xFFFFu), (int)(e->c >> 16)); break;
        case LA_LOCK: SINK.lock(0, t, e->a, e->b); break;
        case LA_BEND: SINK.bend(0, t, e->b); break;
        case LA_PUNCH: SINK.punch(0, e->c, (uint32_t)(uint16_t)e->a | (uint32_t)(uint16_t)e->b << 16); break;
        case LA_MIDI: SINK.midi(0, (uint8_t)(e->a & 0xFF), (uint8_t)((e->a >> 8) & 0xFF), (uint8_t)e->b); break;
        case LA_STEP: SINK.step(0, t, e->a); break;
        case LA_SCENE: SINK.scene(0, e->a); break;
        case LA_METRO: SINK.metro(0, e->a); break;
        case LA_PAN: SINK.pan(0, t, e->b); break;
        case LA_DRUM_OFF: SINK.drum_off(0, t, e->a); break;
        case LA_GHOST: SINK.ghost(0, t, e->a & 0xFF, (e->a >> 8) & 0xFF); break;
        default: break;                               /* LA_CUT: a stretch's end, nothing to call */
        }
    }
    in_la = 0;
}

/* named members: the sequencer may grow its sink at the end without this changing */
static const seq_sink_t SINK = {
    .note_on = s_note_on, .note_off = s_note_off, .drum = s_drum, .lock = s_lock, .bend = s_bend, .punch = s_punch,
    .midi = s_midi, .step = s_step, .scene = s_scene, .metro = s_metro, .pan = s_pan, .drum_off = s_drum_off,
    .ghost = s_ghost, .ctx = 0};

/* The keys while the queue plays (seq_keys_live): a key let go ends its notes now, but the sequencer, a block ahead,
 * may already have queued the next note-on of the same note (an arp's next note, issue #92). Played after the off,
 * it would hang: a note-off from the keys drops the queue's note-ons of that note not yet played, and a MIDI note-off
 * the queue's note-ons of that note and channel. */
static uint32_t la_from;                                  /* the queue's first event not yet played */
static void l_note_off(void *x, int trk, uint32_t tag)
{
    for (uint32_t i = la_from; i < la_n; i++)
        if (la_q[i].kind == LA_NOTE_ON && la_q[i].trk == trk && la_q[i].c == tag)
            la_q[i].kind = LA_CUT;
    SINK.note_off(x, trk, tag);
}
static void l_midi(void *x, uint8_t st, uint8_t d1, uint8_t d2)
{
    if ((st & 0xF0u) == 0x80u || ((st & 0xF0u) == 0x90u && !d2))
        for (uint32_t i = la_from; i < la_n; i++) {
            la_ev_t *e = &la_q[i];
            if (e->kind == LA_MIDI && (e->a & 0xFF) == (0x90 | (st & 0x0F)) && ((e->a >> 8) & 0xFF) == d1 && e->b)
                e->kind = LA_CUT;
        }
    SINK.midi(x, st, d1, d2);
}
static const seq_sink_t LIVE = {
    .note_on = s_note_on, .note_off = l_note_off, .drum = s_drum, .lock = s_lock, .bend = s_bend, .punch = s_punch,
    .midi = l_midi, .step = s_step, .scene = s_scene, .metro = s_metro, .pan = s_pan, .drum_off = s_drum_off,
    .ghost = s_ghost, .ctx = 0};

/* ---------------------------------------------------------------- MIDI in --- */
volatile uint8_t eng_midi_trk;                      /* the unset channels' track (NO_TRK: none, Setup's OTHER
                                                    * CHANNELS ignore) (the main loop's inst_trk(), set once a
                                                    * frame before cc_in_drain): the keys' instrument, not trk_sel */
int engine_ch_tracks(int ch)                        /* the tracks a channel plays (bit t): those set to it; else none
                                                    * on FX I's, FX II's and the master's (9, 10, 11); else the one
                                                    * playing (T1 until the first UI frame). The interrupt's and the
                                                    * main loop's (midicc.c) */
{
    int m = 0;
    for (int t = 0; t < NTRK; t++)
        if (tp_midi_ch(epar[t], t) == ch)
            m |= 1 << t;
    if (m || (ch >= CH_FX1 && ch <= CH_MASTER))
        return m;
    return eng_midi_trk < NTRK ? 1 << eng_midi_trk : 0;
}
static void midi_in(uint32_t pkt, uint32_t src)   /* src: the port it came from (plat_midi_in_from) */
{
    uint8_t st = (uint8_t)(pkt >> 8), d1 = (uint8_t)(pkt >> 16) & 0x7F, d2 = (uint8_t)(pkt >> 24) & 0x7F;
    uint8_t ch = st & 0x0F, ty = st & 0xF0;
    if (st >= 0xF8 && seq.clock != SEQ_CLK_RECEIVE)   /* clock and transport only when Setup's CLOCK receives */
        return;
    if (st >= 0xF8 && st <= 0xFC && !seq_ext_from(&seq, (int)src, st == 0xF8))   /* (two ports' clocks
                                                    * at once added up to twice the tempo: the first one's alone) */
        return;
    if (st == 0xF2) {                               /* Song Position Pointer: where the next Continue starts */
        if (seq.clock == SEQ_CLK_RECEIVE)
            seq_song_position(&seq, d1 | d2 << 7);
        return;
    }
    switch (st) {
    case 0xF8: seq_ext_clock(&seq); return;
    case 0xFA:                                      /* Start: from the top, the song's too (its first slot; the
                                                    * slot it stopped in was where it went on, 0.36) */
        if (seq.song_on)
            seq.song_pos = 0, seq.song_rep = 0;
        seq_ext_start(&seq);
        seq_start(&seq, 1);
        return;
    case 0xFB: seq_ext_start(&seq); seq_continue(&seq); return;
    case 0xFC: seq_stop(&seq); return;
    default: break;
    }
    if (ty == 0x90 && d2 == 0)
        ty = 0x80;
    if (ty == 0x90 || ty == 0x80) {
        int m = engine_ch_tracks(ch);
        if (!m && ch == CH_MASTER) {                /* the master's channel: notes pick scenes (midicc.c) */
            if (ty == 0x90)
                ccq_put(pkt);
        } else {                                    /* played and recorded on every track on the channel, not sent
                                                     * back out (seq_key_midi) */
            for (int t = 0; t < NTRK; t++)
                if (m >> t & 1) {
                    int n = d1;
                    if (epar[t][TP_ENGINE] == EG_DRUMLINE) {   /* a kit: the first lane on that note, + 1 */
                        n = kit_lane_of(epar[t], d1);
                        if (!n)
                            continue;
                    }
                    (tp_midi_ch(epar[t], t) == ch ? seq_key_midi : seq_key)(&seq, t, n, ty == 0x90, d2);   /* (a
                                                     * synth's own keys are not sent back to it; a keyboard on a channel no
                                                     * track has plays the track picked, out too) */
                }
            if (eng_midi_trk < NTRK && (m >> eng_midi_trk & 1))             /* the track on the screen: the main loop's key too (midicc.c
                                                     * key_midi: step record, chord mode, the notes a step writes) */
                ccq_put(pkt);
        }
    } else if (ty == 0xB0 && d1 == 64) {            /* the sustain pedal: the tracks on its channel, as notes */
        int m = engine_ch_tracks(ch);
        for (int t = 0; t < NTRK; t++)
            if (m >> t & 1)
                seq_pedal(&seq, t, d2 >= 64);
    } else if (ty == 0xB0 || ty == 0xC0) {          /* CCs and Program Change: the main loop's (midicc.c) */
        ccq_put(pkt);
    }
}

static void drain(void)
{
    uint32_t r = cq_r;
    while (r != cq_w) {
        uint32_t c = cq[r % CQ], type = c >> 28, a = (c >> 20) & 0xFFu, b = (c >> 12) & 0xFFu, v = c & 0xFFFu;
        r++;
        switch (type) {
        case C_PARAM: apply_param((int)a, (int)(b | (v >> 8 & 1u) << 8), (int)(v & 0xFFu)); break;
        case C_ALL: apply_all((int)a); break;
        case C_KEY: seq_key(&seq, (int)a, (int)b, (int)((v >> 7) & 1u), (int)(v & 0x7Fu)); break;
        case C_KEYS_OFF: seq_keys_let_go(&seq, (int)a); break;
        case C_PUNCH: seq_punch_key(&seq, (int)a, (int)b, v == 0xFFu ? -1 : (int)v); break;
        case C_BRAIN_KEY: seq_brain_key(&seq, (int)a, (int)b); break;
        case C_MASTER: seq_mod_hand(&seq, MODT_MST, (int)a); break;
        case C_PANIC:
            for (int t = 0; t < NTRK; t++) {
                seq_key_all_off(&seq, t);
                bend_c[t] = 0;
            }
            seq_midi_notes_off(&seq);
            break;
        case C_METRO: seq.metronome = (uint8_t)a; break;
        case C_TEMPO: seq.bpm = (float)v * 0.1f; break;
        case C_GROOVE: seq.groove_type = (uint8_t)a; break;
        case C_SCENE:
            if (b)
                seq_cue_scene(&seq, (int)a, b == 2);
            else
                seq_set_scene(&seq, (int)a);
            break;
        default: break;
        }
    }
    cq_r = r;
}
/* MIDI in on time (miditime.h): USB's and the jack's messages wait for their frame, a block after they came in;
 * Bluetooth's play now (no time of their own: the radio bunches them), and the CCs (the main loop's, whenever it looks), but
 * for the pedal */
static miditime_t mt;
/* Setup's SYNC: the steps that many ms before the clock followed (0 auto) */
const int16_t SYNC_MS[16] = {0, -20, -10, -5, 0, 5, 10, 15, 20, 30, 40, 50, 75, 100, 125, 150};
static int32_t eng_sync_q8(void)
{
    const uint32_t i = proj.rsv[9] / SYNC_AT;
    const int32_t ms = i ? SYNC_MS[i] : (seq.ext_src & TO_BLE) ? 75 : 0;
    return ms * 11290;                                    /* (44.1 samples a ms, Q8) */
}
static void midi_block(uint32_t n)
{
    uint32_t pkt;
    int port, guard = 64;
    mt_block(&mt, plat_ticks24(), n);
    while (guard-- && mt_room(&mt) && plat_midi_in(&pkt, &port)) {
        if (port == PORT_BLE || ((pkt >> 12 & 15u) == 0xBu && (pkt >> 16 & 127u) != 64u))
            midi_in(pkt, plat_midi_in_from());
        else
            mt_put(&mt, pkt, plat_midi_in_from(), plat_midi_in_t24(), n);
    }
}
static int midi_due(uint32_t done)                         /* those due by frame done, in: 1 any */
{
    uint32_t e;
    int any = 0;
    while ((e = mt_take(&mt, done)) != 0) {
        midi_in(e, MT_SRC(e));
        any = 1;
    }
    return any;
}

/* ---------------------------------------------------------------- render --- */
#define STRETCH_MAX 256u
static float vol_s;
void engine_render(int32_t *out_lr, uint32_t n, uint32_t gain_q12)
{
    uint32_t done = 0, i, la_i = 0;
    const float vol = (float)gain_q12 * (1.0f / 4096.0f);
    static uint8_t was;
#if LOOM_DIAG
    const uint32_t pa = plat_cycles();
#endif
    if (n > 256u)
        n = 256u;
    cur_fr = 0;
    drain();
    out_clock(n);
    cc_budget(n);
    if (seq.playing != was) {
        was = seq.playing;
        for (int t = 0; t < NTRK; t++) {
            for (int k = 0; k < SQ_NSLOT; k++)
                md_[t].rnd[k] = 0.0f;                      /* (stopped: the centers again) */
            if (was) {                                     /* started: the LFOs from their start, every center said again */
                md_[t].l[0].ph = md_[t].l[1].ph = 0.0f;
                mod_forget(t, -1);
                md_[t].pat = 0xFF;
            } else
                md_[t].touched |= (1u << SQ_NSLOT) - 1u;
        }
    }
    seq.in_lead = la_ok ? seq.ahead : 0u;
    seq.sync_q8 = eng_sync_q8();
    midi_block(n);
    midi_due(0);
    if (la_ok && la_frames != n) {                         /* (a block of another size: the queue at once, then live) */
        uint32_t j = 0;
        while (j < la_n)
            la_play(la_q[j].at, &j);
        la_ok = 0;
        seq.ahead = 0;
    }
    if (la_ok) {
        la_from = 0;
        seq_keys_live(&seq, n << 8, &LIVE);                /* the keys now, at their own time */
        la_play(0, &la_i);
    } else
        seq_advance(&seq, 0, &SINK);
    while (done < n) {
        uint32_t k;
        if (la_ok)
            k = (la_i < la_n ? la_q[la_i].at : n) - done;
        else
            k = seq_until_event(&seq, n - done);
        if (mt.n && MT_AT(mt.q[0]) < done + k)
            k = MT_AT(mt.q[0]) - done;
        if (k > n - done)
            k = n - done;
        if (!k)
            k = 1;
        cur_fr = done + k;
        if (la_ok)
            la_play(done + k, &la_i);
        else
            seq_advance(&seq, k, &SINK);
        seq.in_lead = la_ok ? (n - done - k) << 8 : 0u;
        if (done + k < n && midi_due(done + k)) {
            cur_fr = done + k;
            if (la_ok) {
                seq.ahead = (n - done - k) << 8;
                la_from = la_i;
                seq_keys_live(&seq, seq.ahead, &LIVE);
            } else
                seq_advance(&seq, 0, &SINK);
        }
        done += k;
    }
    /* the next block, ahead: while playing on its own clock */
    la_n = 0;
    la_ok = 0;
    if (la_enable && seq.playing && (!seq.ext || seq.pll) && !seq.ext_pending) {
        uint32_t t = 0;
        la_at = 0;
        la_frames = (uint16_t)n;
        seq_advance(&seq, 0, &REC);
        while (t < n) {
            uint32_t k = seq_until_event(&seq, n - t);
            if (k > n - t)
                k = n - t;
            if (!k)
                k = 1;
            t += k;
            la_at = (uint16_t)t;
            seq_advance(&seq, k, &REC);
        }
        la_ok = 1;
        seq.ahead = n << 8;
        if (la_n > la_most)
            la_most = la_n;
    } else
        seq.ahead = 0;
    prog_run();
    mods_run(n);
    mods_send();
    eng_scene_cue = seq.cue;
    eng_quiet = (uint16_t)(metro_left ? 0 : eng_quiet < 65535u ? eng_quiet + 1u : 65535u);
    for (i = 0; i < n; i++) {                              /* the click alone */
        float v = 0.0f;
        if (metro_left) {
            const float env = (float)metro_left * (1.0f / 1800.0f);
            v = fm_sin_turns(metro_ph) * env * env * 0.5f;
            metro_ph += metro_inc;
            if (metro_ph >= 1.0f)
                metro_ph -= 1.0f;
            metro_left--;
        }
        vol_s += (vol - vol_s) * 0.0045f;
        v *= vol_s;
        v = v > 2.0f ? 2.0f : v < -2.0f ? -2.0f : v;
        out_lr[2u * i] = out_lr[2u * i + 1u] = (int32_t)(v * 4194303.0f);
    }
#if LOOM_DIAG
    {
        const uint32_t d = plat_cycles() - pa;
        eng_prof[PR_ALL] += d;
        eng_prof[PR_SEQ] += d;
        eng_prof_frames += n;
        if (eng_prof_reset)
            eng_prof_reset = 0, eng_prof_worst[PR_ALL] = 0;
        if (d > eng_prof_worst[PR_ALL])
            eng_prof_worst[PR_ALL] = eng_prof_worst[PR_SEQ] = d;
    }
#endif
}

/* ----------------------------------------------------------------- init --- */
void engine_init(patterns_t *P, uint8_t (*par)[NTP])
{
    ppar = par;
    for (int t = 0; t < NALLTRK; t++) {
        for (int k = 0; k < NTP; k++)
            epar[t][k] = par[t][k];
        for (int k = 0; k < NTP / 8 + 1; k++)
            lock_on[t][k] = 0;
    }
    for (int k = 0; k < NMS; k++) {
        mst_live[k] = -1;
#ifdef PLAT_HOST
        host_mst_live[k] = -1;
#endif
    }
    for (int t = 0; t < NTRK; t++) {
        mod_forget(t, -1);
        md_[t].pat = 0xFF;
        md_[t].touched = 0;
        md_[t].l[0].next = rnd1();
        md_[t].l[1].next = rnd1();
        bend_c[t] = 0;
        pan_off[t] = 0;
    }
    seq_init(&seq, P, par);
    seq.mst = proj.master;
    seq.live = (const uint8_t (*)[NTP])epar;              /* (a lane's note, velocity and chance under a lock) */
    seq.groove_type = (uint8_t)(proj.groove < NGROOVE ? proj.groove : GR_SWING);
    seq.brain_link = (uint8_t)(par[AUX_BRAIN][TP_E4] > NTRK ? NTRK : par[AUX_BRAIN][TP_E4]);
    for (int t = 0; t < NSEQT; t++)
        eng_step[t] = 0;
    eng_voices_max = NVOICE;
}

/* ------------------------------------------------- LOOM-8's other calls --- */
void engine_load(uint32_t pct) { (void)pct; }
void engine_set_core2(int (*run)(void (*)(uint32_t), uint32_t), int (*wait)(void)) { (void)run, (void)wait; }
int engine_core2_state(void) { return 0; }
void engine_sound_new(int trk) { (void)trk; }
int engine_fx_room(int slot) { (void)slot; return 1; }
int engine_master_room(void) { return 1; }
int32_t engine_delay_len(int trk, int q) { (void)trk, (void)q; return 0; }
int engine_fits(int trk, int q, int need) { (void)trk, (void)q, (void)need; return 1; }
int engine_slot_room(int trk, int q) { (void)trk, (void)q; return 1; }
int engine_slice_at(int trk, synth_slice_t *q) { (void)trk, (void)q; return 0; }
int engine_tulle_grains(int trk, int32_t *pos, uint8_t *lvl, int max) { (void)trk, (void)pos, (void)lvl, (void)max; return 0; }
float engine_glfo_now(void) { return 0.0f; }
float engine_duck_now(int trk) { (void)trk; return 0.0f; }
float engine_lfo_now(int trk, int q) { return trk >= 0 && trk < NTRK ? md_[trk].l[q & 1].now : 0.0f; }
