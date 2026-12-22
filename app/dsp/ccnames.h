/* SPDX-License-Identifier: CC-BY-SA-4.0 */
/* SEQ-8's CC names. The numbers of the DeepMind 12, the Hydrasynth and the EP-133 follow the pencilresearch/midi database
 * (https://github.com/pencilresearch/midi, https://midi.guide), CC BY-SA 4.0, a choice of its rows, the names shortened to
 * a knob's width; the Volca Drum's are Korg's MIDI implementation charts (2019-02-20). This file is under the same licence.
 * Each: the CC and its name, eight letters at most, in the order the knob turns through them. */
typedef struct { unsigned char cc; char nm[9]; } ccn_t;
static const ccn_t CCN_STD[] = {
    {74, "cutoff"}, {71, "reso"}, {73, "attack"}, {75, "decay"}, {72, "release"}, {1, "mod"}, {2, "breath"}, {4, "foot"},
    {5, "glide"}, {7, "volume"}, {8, "balance"}, {10, "pan"}, {11, "express"}, {12, "fx 1"}, {13, "fx 2"},
    {64, "sustain"}, {65, "porta"}, {66, "sosten"}, {67, "soft"}, {68, "legato"}, {70, "variatn"}, {76, "vib rate"},
    {77, "vib dep"}, {78, "vib dly"}, {91, "reverb"}, {92, "tremolo"}, {93, "chorus"}, {94, "detune"}, {95, "phaser"}};
/* the Volca Drum on one channel: a part's nine, a row a part */
static const unsigned char VD_CC[6][9] = {{14, 15, 16, 17, 18, 19, 20, 103, 109}, {23, 24, 25, 26, 27, 28, 29, 104, 110},
                                          {46, 47, 48, 49, 50, 51, 52, 105, 111}, {55, 56, 57, 58, 59, 60, 61, 106, 112},
                                          {80, 81, 82, 83, 84, 85, 86, 107, 113}, {89, 90, 96, 97, 98, 99, 100, 108, 114}};
static const char VD_NM[9][6] = {"sel", "level", "mod", "mrate", "pitch", "att", "rel", "send", "pan"};
static const ccn_t CCN_WG[] = {{116, "wg model"}, {117, "wg decay"}, {118, "wg body"}, {119, "wg tune"}};
/* ... and with a channel a part */
static const ccn_t CCN_VDP[] = {
    {28, "pitch"}, {26, "pitch 1"}, {27, "pitch 2"}, {19, "level"}, {17, "level 1"}, {18, "level 2"}, {22, "attack"},
    {20, "att 1"}, {21, "att 2"}, {25, "release"}, {23, "rel 1"}, {24, "rel 2"}, {31, "mod amt"}, {29, "mod 1"},
    {30, "mod 2"}, {48, "mod rate"}, {46, "mrate 1"}, {47, "mrate 2"}, {16, "select"}, {14, "sel 1"}, {15, "sel 2"},
    {10, "pan"}, {49, "bit red"}, {50, "fold"}, {51, "drive"}, {52, "dry gain"}, {103, "send"}, {116, "wg model"},
    {117, "wg decay"}, {118, "wg body"}, {119, "wg tune"}};
static const ccn_t CCN_DM12[] = {
    {29, "vcf freq"}, {30, "vcf reso"}, {31, "vcf env"}, {33, "vcf lfo"}, {34, "vcf key"}, {35, "hpf freq"},
    {42, "vcf att"}, {43, "vcf dec"}, {44, "vca sus"}, {45, "vcf rel"}, {37, "vca att"}, {39, "vca dec"}, {41, "vca rel"},
    {36, "vca lvl"}, {46, "mod att"}, {47, "mod dec"}, {48, "mod sus"}, {49, "mod rel"}, {16, "lfo1 rt"}, {17, "lfo1 dl"},
    {18, "lfo2 rt"}, {19, "lfo2 dl"}, {20, "osc1 pm"}, {21, "osc1 pwm"}, {23, "osc2 pm"}, {24, "osc2 tm"},
    {25, "osc2 pit"}, {26, "osc2 lvl"}, {27, "noise"}, {28, "unison"}, {1, "mod"}, {5, "porta"}, {7, "volume"}, {10, "pan"},
    {12, "arp rate"}, {13, "arp gate"}, {109, "fx1 gain"}, {110, "fx2 gain"}, {111, "fx3 gain"}, {112, "fx4 gain"}};
static const ccn_t CCN_HYDRA[] = {
    {74, "f1 cut"}, {71, "f1 reso"}, {50, "f1 drive"}, {54, "f1 env1"}, {52, "f1 lfo1"}, {51, "f1 key"}, {55, "f2 cut"},
    {56, "f2 reso"}, {61, "f2 env1"}, {16, "macro 1"}, {17, "macro 2"}, {18, "macro 3"}, {19, "macro 4"}, {20, "macro 5"},
    {21, "macro 6"}, {22, "macro 7"}, {23, "macro 8"}, {24, "osc1 wav"}, {26, "osc2 wav"}, {44, "osc1 vol"},
    {46, "osc2 vol"}, {48, "osc3 vol"}, {3, "noise"}, {9, "ring vol"}, {43, "rm depth"}, {29, "mut1 rat"},
    {30, "mut1 dep"}, {31, "mut1 mix"}, {33, "mut2 rat"}, {34, "mut2 dep"}, {35, "mut2 mix"}, {36, "mut3 rat"},
    {37, "mut3 dep"}, {39, "mut3 mix"}, {40, "mut4 rat"}, {41, "mut4 dep"}, {42, "mut4 mix"}, {81, "env1 att"},
    {82, "env1 dec"}, {83, "env1 sus"}, {84, "env1 rel"}, {85, "env2 att"}, {86, "env2 dec"}, {87, "env2 sus"},
    {88, "env2 rel"}, {72, "lfo1 rt"}, {70, "lfo1 amt"}, {73, "lfo2 rt"}, {28, "lfo2 amt"}, {92, "dly mix"},
    {14, "dly fb"}, {15, "dly time"}, {91, "rev mix"}, {65, "rev time"}, {93, "pre mix"}, {94, "post mix"},
    {95, "detune"}, {117, "width"}, {5, "glide"}, {1, "mod"}, {7, "volume"}, {107, "arp gate"}, {109, "arp ratc"},
    {110, "arp chnc"}};
static const ccn_t CCN_EP[] = {{12, "fx x"}, {13, "fx y"}, {1, "vibrato"}, {64, "sustain"}};
static const ccn_t CCN_POLYD[] = {{SQ_BEND, "bend"}, {1, "mod"}, {SQ_TOUCH, "touch"}, {64, "sustain"}};
