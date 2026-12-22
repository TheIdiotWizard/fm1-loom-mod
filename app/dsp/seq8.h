/* SPDX-License-Identifier: MPL-2.0 */
/* SEQ-8: a track is MIDI alone, a melodic one (EG_MIDI) or a kit (EG_DRUMLINE: eleven lanes, a note each). What a track
 * keeps lives in LOOM-8's par[] (synth.h TP_*), its places used again here, so locks, the MOD track, undo and the project
 * work on it as they are:
 *
 *   slot k (0..3), a CC (or the bend, or the aftertouch) the track moves:
 *     SQ_CTR(k)   its center: 0 hands off (nothing is sent), 1..128 = 0..127. A pattern's own (pattern.h tpat_t ctr:
 *                 the par is a view of the pattern playing, ui.c sq_sync)
 *     SQ_NUM(k)   what it sends: a CC 0..119, SQ_BEND, SQ_TOUCH
 *     SQ_RND(k)   random: the reach either way, 0..100 % of 64, a new value at each hit
 *     SQ_L1(k), SQ_L2(k)   how far each LFO moves it, 64 = none, -100..100 %
 *   LFO q (0, 1): SQ_LFO(q, SQL_*): shape, rate, start (0 at each note, 1 free), fade-in
 *   SQ_CHAN 0 the track's own channel, 1..16; SQ_SET the name set (SQS_*); SQ_PROG the pattern's program (0 none)
 *   a kit's lane s: SQ_LANE(s, SQK_*): its note, velocity scale (0..200 %), velocity random and chance (0..100 %), name */
#pragma once
enum { SQ_BEND = 120, SQ_TOUCH, SQ_NNUM };
#define SQ_NSLOT 4
#define SQ_CTR(k) (TP_E1 + (k))
#define SQ_NUM(k) (TP_A + (k))
#define SQ_RND(k) (TP_X1 + (k))
#define SQ_L1(k) (TP_FA + (k))
#define SQ_L2(k) (TP_S1X1 + (k))
enum { SQL_SHAPE, SQL_RATE, SQL_START, SQL_FADE, SQL_N };
#define SQ_LFO(q, f) (TP_ME0 + (q) * SQL_N + (f))
enum { SQW_SINE, SQW_TRI, SQW_UP, SQW_DOWN, SQW_SQUARE, SQW_RANDOM, SQW_SMOOTH, SQ_NWAVE };
#define SQ_NSYNC 9                    /* rates 0..8: 8 bars .. 1/32; then free, 0.02 .. 20 Hz */
#define SQ_CHAN TP_VMODE
#define SQ_SET TP_KANALOG
#define SQ_PROG TP_ROPS
enum { SQK_NOTE = DP_K1, SQK_VEL = DP_K2, SQK_VRND = DP_K3, SQK_CHANCE = DP_K4, SQK_NAME = DP_MODEL };
#define SQ_LANE(s, f) TP_DRUM(s, f)
enum { SQS_STD, SQS_NUM, SQS_VOLCA, SQS_VOLCA_PART, SQS_DEEPMIND, SQS_HYDRA, SQS_EP133, SQS_POLYD, SQ_NSET };
static inline int sq_track(int engine) { return engine == EG_MIDI || engine == EG_DRUMLINE; }
/* a kit's lanes shown: the Volca Drum's six parts, else all */
static inline int sq_lanes(const uint8_t *par) { return par[SQ_SET] == SQS_VOLCA ? 6 : 11; }
int sq_cc_step(int set, int cc, int d);          /* the next number of the set from cc, d steps on (the set's own only) */
const char *sq_cc_name(int set, int cc);         /* its name in the set ("cutoff"), or "cc 20", "bend", "touch" */
int sq_cc_lane(int set, int cc);                 /* the lane a kit's CC belongs to (the Volca Drum's parts), -1 every one */
void sq_default(uint8_t *par, int engine);       /* a fresh track */
void sq_set_load(uint8_t *par, int set);         /* a name set picked: its lanes' notes, its channel, its first CCs */
extern const char *const SQ_SET_NAME[SQ_NSET];
#define SQ_NNAME 16
extern const char *const SQ_LANE_NAME[SQ_NNAME];
float sq_lfo_hz(int rate, float bpm);
