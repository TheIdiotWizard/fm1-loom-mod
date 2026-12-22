/* SPDX-License-Identifier: MPL-2.0 */
/* SEQ-8's parameters (seq8.h), in synth.c's unit: their names and ranges, their values as the screen shows them, a fresh
 * track, the name sets. tp_info, tp_info_par and tp_text(_par) ask here first for a track that is MIDI */
#include "ccnames.h"
const char *const SQ_SET_NAME[SQ_NSET] = {"standard", "numbers", "volca drum", "volca part", "deepmind 12", "hydrasynth", "ep-133",
                                          "poly d"};
const char *const SQ_LANE_NAME[SQ_NNAME] = {"kick", "snare", "hat", "open", "clap", "ltom", "htom", "tom", "rim", "conga",
                                            "shaker", "crash", "ride", "bell", "perc", "fx"};
static const struct { const ccn_t *t; uint8_t n; } CCN_OF[SQ_NSET] = {
#define CCN(x) {x, sizeof x / sizeof x[0]}
    CCN(CCN_STD), {0, 0}, CCN(CCN_WG), CCN(CCN_VDP), CCN(CCN_DM12), CCN(CCN_HYDRA), CCN(CCN_EP), CCN(CCN_POLYD)};
int sq_cc_lane(int set, int cc)
{
    if (set == SQS_VOLCA)
        for (int p = 0; p < 6; p++)
            for (int j = 0; j < 9; j++)
                if (VD_CC[p][j] == cc)
                    return p;
    return -1;
}
/* the set's i-th number (bend and touch after the CCs, where the set does not place them itself), -1 past the last */
static int sq_cc_at(int set, int i)
{
    int n = 0;
    if (set == SQS_VOLCA) {
        if (i < 54)
            return VD_CC[i / 9][i % 9];
        n = 54;
    }
    if (set == SQS_NUM)
        return i < SQ_NNUM ? i : -1;
    if (i - n < CCN_OF[set].n)
        return CCN_OF[set].t[i - n].cc;
    n += CCN_OF[set].n;
    if (set == SQS_POLYD || set == SQS_VOLCA || set == SQS_VOLCA_PART || set == SQS_EP133)
        return -1;                               /* (the Volca Drum and the EP-133 take neither; the Poly D has its own) */
    if (i - n < 2)
        return SQ_BEND + i - n;
    n += 2;
    if (set == SQS_STD && i - n < 120) {         /* past the names: every number that has none */
        int k = i - n;
        for (int c = 0; c < 120; c++) {
            int named = 0;
            for (uint32_t j = 0; j < CCN_OF[SQS_STD].n; j++)
                named |= CCN_STD[j].cc == c;
            if (!named && !k--)
                return c;
        }
    }
    return -1;
}
int sq_cc_step(int set, int cc, int d)
{
    int n = 0, at = 0;
    set = set >= 0 && set < SQ_NSET ? set : 0;
    while (sq_cc_at(set, n) >= 0) {
        if (sq_cc_at(set, n) == cc)
            at = n;
        n++;
    }
    at += d;
    return sq_cc_at(set, at < 0 ? 0 : at >= n ? n - 1 : at);
}
const char *sq_cc_name(int set, int cc)
{
    static char pn[4][10];
    static uint8_t at;
    set = set >= 0 && set < SQ_NSET ? set : 0;
    if (set != SQS_NUM) {
        if (set == SQS_VOLCA)
            for (int p = 0; p < 6; p++)
                for (int j = 0; j < 9; j++)
                    if (VD_CC[p][j] == cc) {     /* "p3 pitch" */
                        char *b = pn[at++ & 3u];
                        b[0] = 'p', b[1] = (char)('1' + p), b[2] = ' ';
                        for (int k = 0; k < 6; k++)
                            b[3 + k] = VD_NM[j][k];
                        return b;
                    }
        for (uint32_t i = 0; i < CCN_OF[set].n; i++)
            if (CCN_OF[set].t[i].cc == cc)
                return CCN_OF[set].t[i].nm;
    }
    return cc == SQ_BEND ? "bend" : cc >= SQ_TOUCH ? "touch" : midi_cc_name(cc);
}
float sq_lfo_hz(int v, float bpm)
{
    static const float BEATS[SQ_NSYNC] = {32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f};
    if (v < SQ_NSYNC)
        return bpm * (1.0f / 60.0f) / BEATS[v < 0 ? 0 : v];
    return 0.02f * fm_exp2f((float)(v - SQ_NSYNC) * (9.9658f / 118.0f));
}
static const char *const SQ_WAVE_N[SQ_NWAVE] = {"sine", "triangle", "saw up", "saw down", "square", "random", "smooth"};
static const char *const SQ_START_N[2] = {"note", "free"};
static const tp_info_t SQ_CTR_P = {"center", 0, 128, 0, PK_NUM, 0}, SQ_NUM_P = {"cc", 0, SQ_NNUM - 1, 74, PK_NUM, 0},
                       SQ_RND_P = {"random", 0, 100, 0, PK_NUM, 0}, SQ_L1_P = {"LFO 1", 0, 127, 64, PK_BIP, 0},
                       SQ_L2_P = {"LFO 2", 0, 127, 64, PK_BIP, 0}, SQ_CHAN_P = {"channel", 0, 16, 0, PK_NUM, 0},
                       SQ_SET_P = {"names", 0, SQ_NSET - 1, 0, PK_NAMES, SQ_SET_NAME},
                       SQ_PROG_P = {"program", 0, 128, 0, PK_NUM, 0}, SQ_OFF_P = {"-", 0, 255, 0, PK_NUM, 0};
static const tp_info_t SQ_LFO_P[SQL_N] = {{"shape", 0, SQ_NWAVE - 1, 0, PK_NAMES, SQ_WAVE_N}, {"rate", 0, 127, 3, PK_NUM, 0},
                                          {"start", 0, 1, 1, PK_NAMES, SQ_START_N}, {"fade", 0, 127, 0, PK_NUM, 0}};
static const tp_info_t SQ_LANE_P[5] = {{"sound", 0, SQ_NNAME - 1, 0, PK_NAMES, SQ_LANE_NAME}, {"note", 0, 127, 36, PK_NUM, 0},
                                       {"velocity", 0, 200, 100, PK_NUM, 0}, {"vel rand", 0, 100, 0, PK_NUM, 0},
                                       {"chance", 0, 100, 100, PK_NUM, 0}};
/* a parameter's info on a MIDI track, 0: LOOM-8's own (the player, the bend range, the octave, the mix, the channel) */
static const tp_info_t *sq_info(int p)
{
    if (p >= SQ_CTR(0) && p <= SQ_CTR(3)) return &SQ_CTR_P;
    if (p >= SQ_NUM(0) && p <= SQ_NUM(3)) return &SQ_NUM_P;
    if (p >= SQ_RND(0) && p <= SQ_RND(3)) return &SQ_RND_P;
    if (p >= SQ_L1(0) && p <= SQ_L1(3)) return &SQ_L1_P;
    if (p >= SQ_L2(0) && p <= SQ_L2(3)) return &SQ_L2_P;
    if (p == SQ_CHAN) return &SQ_CHAN_P;
    if (p == SQ_SET) return &SQ_SET_P;
    if (p == SQ_PROG) return &SQ_PROG_P;
    if (p >= TP_ME0 && p < TP_DFE0) return p < SQ_LFO(2, 0) ? &SQ_LFO_P[(p - TP_ME0) % SQL_N] : &SQ_OFF_P;
    if (tp_is_dkey(p)) {
        const int f = (p - TP_DRUM0) % DP_N;
        return f <= DP_K4 ? &SQ_LANE_P[f] : &SQ_OFF_P;
    }
    if (tp_is_dknob2(p) || tp_is_dfe(p)) return &SQ_OFF_P;
    return 0;
}
/* the same knowing the track: a slot's center and number named by what it sends */
static const tp_info_t *sq_info_par(int p, const uint8_t *par)
{
    static tp_info_t ring[8];
    static uint8_t at;
    const tp_info_t *in = sq_info(p);
    if (p >= SQ_CTR(0) && p <= SQ_CTR(3)) {
        tp_info_t *i = &ring[at++ & 7u];
        *i = *in;
        i->name = sq_cc_name(par[SQ_SET], par[SQ_NUM(p - SQ_CTR(0))]);
        return i;
    }
    return in;
}
static char *put_s(char *b, const char *s);
static char *put_i(char *b, int v);
/* a value's words, 1: said; 0: by its kind */
static int sq_text(int p, int v, int set, char *num, char *unit)
{
    static const char *const SY[SQ_NSYNC] = {"8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32"};
    static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    unit[0] = 0;
    if ((p >= SQ_CTR(0) && p <= SQ_CTR(3)) || p == SQ_PROG) {
        if (!v)
            put_s(num, "-");
        else
            put_i(num, v - (p != SQ_PROG));      /* (programs from 1, as most synths show them) */
        return 1;
    }
    if (p >= SQ_NUM(0) && p <= SQ_NUM(3)) {
        const char *n = sq_cc_name(set, v);
        put_s(num, v < SQ_BEND && n[0] == 'c' && n[1] == 'c' ? n + 3 : n);
        return 1;
    }
    if (p >= TP_ME0 && p < SQ_LFO(2, 0) && ((p - TP_ME0) % SQL_N == SQL_SHAPE || (p - TP_ME0) % SQL_N == SQL_START)) {
        put_s(num, (p - TP_ME0) % SQL_N == SQL_SHAPE ? SQ_WAVE_N[v % SQ_NWAVE] : SQ_START_N[v & 1]);
        return 1;
    }
    if (p == TP_LEVEL) {                         /* CC 7 as it goes out */
        put_i(num, v);
        return 1;
    }
    if (p == SQ_CHAN) {
        if (v) put_i(num, v); else put_s(num, "auto");
        return 1;
    }
    if (p >= TP_ME0 && p < SQ_LFO(2, 0) && (p - TP_ME0) % SQL_N == SQL_RATE) {
        if (v < SQ_NSYNC)
            put_s(num, SY[v]);
        else {
            const float hz = sq_lfo_hz(v, 120.0f);
            const int h = (int)(hz * 100.0f + 0.5f);
            char *e = put_i(num, h / 100);
            if (h < 1000)
                *e++ = '.', *e++ = (char)('0' + h / 10 % 10), *e = 0;
            if (h < 100)
                *e++ = (char)('0' + h % 10), *e = 0;
            put_s(unit, "Hz");
        }
        return 1;
    }
    if (p >= TP_ME0 && p < SQ_LFO(2, 0) && (p - TP_ME0) % SQL_N == SQL_FADE) {
        const int d = (v * 40 + 63) / 127;       /* (tenths of a second, to 4 s) */
        if (!v)
            put_s(num, "off");
        else {
            char *e = put_i(num, d / 10);
            *e++ = '.', *e++ = (char)('0' + d % 10), *e = 0;
            put_s(unit, "s");
        }
        return 1;
    }
    if ((p >= SQ_RND(0) && p <= SQ_RND(3)) || (tp_is_dkey(p) && (p - TP_DRUM0) % DP_N >= DP_K2)) {
        put_i(num, v);
        put_s(unit, "%");
        return 1;
    }
    if (tp_is_dkey(p) && (p - TP_DRUM0) % DP_N == DP_K1) {   /* "C3", as LOOM-8 says notes (60 is C4) */
        put_i(put_s(num, NN[v % 12]), v / 12 - 1);
        return 1;
    }
    return 0;
}
static const uint8_t SQ_GM[11] = {36, 38, 42, 46, 39, 41, 48, 45, 37, 49, 51};   /* General MIDI's */
static const uint8_t SQ_GMN[11] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 11, 12};
void sq_default(uint8_t *par, int engine)
{
    static const uint8_t N0[SQ_NSLOT] = {74, 71, 1, 91};
    par[TP_ENGINE] = (uint8_t)engine;
    for (int k = 0; k < SQ_NSLOT; k++) {
        par[SQ_CTR(k)] = 0;
        par[SQ_NUM(k)] = N0[k];
        par[SQ_RND(k)] = 0;
        par[SQ_L1(k)] = par[SQ_L2(k)] = 64;
    }
    for (int p = TP_ME0; p < TP_DFE0; p++)
        par[p] = 0;
    for (int q = 0; q < 2; q++)
        for (int f = 0; f < SQL_N; f++)
            par[SQ_LFO(q, f)] = SQ_LFO_P[f].def;
    par[SQ_LFO(1, SQL_RATE)] = 1;
    par[SQ_CHAN] = par[SQ_SET] = par[SQ_PROG] = 0;
    par[TP_LTYPE] = 0;
    par[TP_CTYPE] = par[TP_ITYPE] = 0;
    for (int s = 0; s < 11; s++) {
        for (int f = 0; f < DP_N; f++)
            par[SQ_LANE(s, f)] = 0;
        par[SQ_LANE(s, SQK_NAME)] = SQ_GMN[s];
        par[SQ_LANE(s, SQK_NOTE)] = SQ_GM[s];
        par[SQ_LANE(s, SQK_VEL)] = 100;
        par[SQ_LANE(s, SQK_CHANCE)] = 100;
    }
}
void sq_set_load(uint8_t *par, int set)
{
    static const uint8_t VN[6] = {60, 62, 64, 65, 67, 69}, FIRST[SQ_NSET][SQ_NSLOT] = {
        {74, 71, 1, 91}, {74, 71, 1, 91}, {18, 27, 50, 59}, {28, 25, 31, 51}, {29, 30, 31, 16}, {74, 71, 16, 17},
        {12, 13, 1, 64}, {SQ_BEND, 1, SQ_TOUCH, 64}};
    par[SQ_SET] = (uint8_t)set;
    for (int k = 0; k < SQ_NSLOT; k++)
        par[SQ_NUM(k)] = FIRST[set][k];
    if (par[TP_ENGINE] != EG_DRUMLINE)
        return;
    for (int s = 0; s < 11; s++)
        par[SQ_LANE(s, SQK_NOTE)] = set == SQS_VOLCA ? VN[s % 6] : set == SQS_EP133 ? (uint8_t)(36 + s) : SQ_GM[s];
    if (set == SQS_VOLCA)
        par[SQ_CHAN] = 10;
}
