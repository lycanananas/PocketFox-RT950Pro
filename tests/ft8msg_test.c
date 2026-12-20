/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 message encoding (src/apps/ft8/ft8msg.c plus ft8_lib's encoder, the path ft8radio.c sends): the 79 channel
 * tones of each message must equal WSJT-X's (ft8code 2.x, taken 2026-12-20), and the text must decode back the
 * same with the calls heard. Five messages carry other bits than WSJT-X's but decode to the same text there too:
 * those are pinned as PocketFox sends them (0.9.5), so a change shows. Covers standard, /P and /R, hashed and non-standard calls, CQ with a modifier, free
 * text.
 *
 * run.sh: deps FT8LIB/ft8/constants.c FT8LIB/ft8/crc.c FT8LIB/ft8/ldpc.c FT8LIB/ft8/message.c FT8LIB/ft8/text.c FT8LIB/ft8/encode.c
 */
#include "ft8msg.h"
#include <ft8/constants.h>
#include <ft8/encode.h>
#include <stdio.h>
#include <string.h>

static const struct {
    const char *text, *decoded, *tones;
    const char *ours; /* where PocketFox sends other bits than WSJT-X (the same text decoded): pinned here */
} cases[] = {
    {"CQ SP9ABC JO90", "CQ SP9ABC JO90", "3140652000000001157216127210604526553140652667270711141224746650701223123140652", NULL},
    {"SP9ABC DL1ABC -12", "SP9ABC DL1ABC -12", "3140652426545676545311305217461430653140652701741660546615671255516045763140652", NULL},
    {"DL1ABC SP9ABC R-07", "DL1ABC SP9ABC R-07", "3140652231056031657216127227462032753140652633667100433611511631174002613140652", NULL},
    /* WSJT-X sends RR73 as the locator square RR73, ft8_lib as the RR73 code: both print RR73 */
    {"G4ABC OZ1ABC RR73", "G4ABC OZ1ABC RR73", "3140652033040342123677246717426335743140652564044244347540155462644164643140652",
     "3140652033040342123677246717455425413140652143310621440741625366520513563140652"},
    {"OZ1ABC DL1ABC 73", "OZ1ABC DL1ABC 73", "3140652663776737545311305217456027673140652573073466264406526643422062653140652", NULL},
    {"CQ DX G4ABC IO91", "CQ DX G4ABC IO91", "3140652000001047505515065407405431173140652420154411575451077765763624233140652", NULL},
    {"SP9ABC DL1ABC RRR", "SP9ABC DL1ABC RRR", "3140652426545676545311305217455533373140652313522232454660712373132360743140652", NULL},
    {"CQ SP9ABC/P JO90", "CQ SP9ABC/P JO90", "3140652000000001157216127260604556153140652530047547506427272653367621773140652", NULL},
    {"SP9ABC DL1ABC/R R+05", "SP9ABC DL1ABC/R R+05", "3140652426545676545311305277464025533140652522576030152640316511027245223140652", NULL},
    {"SP9ABC DL1ABC +00", "SP9ABC DL1ABC +00", "3140652426545676545311305217465420423140652447575576752655774051401204043140652", NULL},
    {"<PJ4/K1ABC> DL1ABC -05", "<PJ4/K1ABC> DL1ABC -05", "3140652004613406045311305217462527133140652233650415204431575366016737363140652", NULL},
    /* type 4 (full call, 12-bit hash) where WSJT-X sends type 1 (22-bit hash): the same text */
    {"DL1ABC <PJ4/K1ABC> RR73", "DL1ABC <PJ4/K1ABC> RR73", "3140652231056031501633651317426337143140652366170374537237043554561565523140652",
     "3140652366200000000053225343207104213140652466343270741021663354373621373140652"},
    {"PJ4/K1ABC <DL1ABC> RR73", "PJ4/K1ABC <DL1ABC> RR73", "3140652561000016073153143630007112243140652577665703667023360320336525133140652", NULL},
    {"<DL1ABC> PJ4/K1ABC 73", "<DL1ABC> PJ4/K1ABC 73", "3140652561000016073153143630006602623140652674131237545215113630671221133140652", NULL},
    {"<DL1ABC> PJ4/K1ABC", "<DL1ABC> PJ4/K1ABC", "3140652561000016073153143630005115623140652524733207417644150143355537403140652", NULL},
    /* type 4 CQ: the unused 12-bit hash 0, WSJT-X fills it in: the same text */
    {"CQ PJ4/K1ABC", "CQ PJ4/K1ABC", "3140652366200016073153143630005210413140652661416746414647456323744275423140652",
     "3140652000000016073153143630005206073140652040337166016431570726475464323140652"},
    /* type 4 CQ: the unused 12-bit hash 0, WSJT-X fills it in: the same text */
    {"CQ SP9ABCD", "CQ SP9ABCD", "3140652466200000006160335523130217203140652777733527060167126654262575073140652",
     "3140652000000000006160335523130210313140652450353273752740124316436731343140652"},
    {"<SP9ABCD> DL1ABC R-10", "<SP9ABCD> DL1ABC R-10", "3140652013613660545311305227463332323140652164237040267327123123743140673140652", NULL},
    /* free text: ft8_lib pads on the right, WSJT-X on the left: the same text */
    {"TNX 73 GL", "TNX 73 GL", "3140652000000030465517374137500016733140652631054403756423767234555012353140652",
     "3140652207447145545361557770000004743140652025531515613601314353267455603140652"},
    {"CQ POTA SP9ABC JO90", "CQ POTA SP9ABC JO90", "3140652000577647657216127210604536643140652373476040746224117720231210203140652", NULL},
    {"CQ 123 SP9ABC JO90", "CQ 123 SP9ABC JO90", "3140652000000077157216127210604533733140652222016072174226451653141603503140652", NULL},
    {"CQ SP9ABC", "CQ SP9ABC", "3140652000000001157216127217455320153140652170153755114001663412233365323140652", NULL},
};

/* a hash table of every call encoded (as the receiver's after it heard them) */
static struct {
    char call[12];
    uint32_t n22;
} tab[32];
static int ntab;
static void save(const char *call, uint32_t n22)
{
    for (int i = 0; i < ntab; i++) {
        if (tab[i].n22 == n22) {
            return;
        }
    }
    if (ntab < 32) {
        snprintf(tab[ntab].call, sizeof tab[ntab].call, "%s", call);
        tab[ntab++].n22 = n22;
    }
}
static bool lookup(ftx_callsign_hash_type_t t, uint32_t h, char *call)
{
    int shift = t == FTX_CALLSIGN_HASH_22_BITS ? 0 : t == FTX_CALLSIGN_HASH_12_BITS ? 10 : 12;
    for (int i = 0; i < ntab; i++) {
        if ((tab[i].n22 >> shift) == h) {
            strcpy(call, tab[i].call);
            return true;
        }
    }
    return false;
}
static ftx_callsign_hash_interface_t hif = {lookup, save};

int main(void)
{
    int fails = 0, n = (int)(sizeof cases / sizeof cases[0]);
    for (int i = 0; i < n; i++) {
        ftx_message_t m;
        uint8_t tones[FT8_NN];
        char got[FT8_NN + 1], text[40];
        if (ft8msg_encode(&m, &hif, cases[i].text) != FTX_MESSAGE_RC_OK) {
            printf("FAIL \"%s\": not encoded\n", cases[i].text);
            fails++;
            continue;
        }
        ft8_encode(m.payload, tones);
        for (int k = 0; k < FT8_NN; k++) {
            got[k] = (char)('0' + tones[k]);
        }
        got[FT8_NN] = 0;
        const char *want = cases[i].ours ? cases[i].ours : cases[i].tones;
        if (strcmp(got, want)) {
            printf("FAIL \"%s\": tones\n  got  %s\n  want %s\n", cases[i].text, got, want);
            fails++;
        }
        ftx_message_offsets_t off;
        if (ftx_message_decode(&m, &hif, text, &off) != FTX_MESSAGE_RC_OK || strcmp(text, cases[i].decoded)) {
            printf("FAIL \"%s\": decodes as \"%s\"\n", cases[i].text, text);
            fails++;
        }
    }
    /* the helpers */
    static const struct {
        const char *call;
        bool std;
    } calls[] = {{"SP9ABC", true},   {"SP9ABC/P", true},   {"DL1ABC/R", true},  {"G4ABC", true},
                 {"SP9ABCD", false}, {"PJ4/K1ABC", false}, {"<SP9ABC>", false}, {"AB", false}};
    for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
        if (ft8msg_std_call(calls[i].call) != calls[i].std) {
            printf("FAIL ft8msg_std_call(\"%s\") %d\n", calls[i].call, !calls[i].std);
            fails++;
        }
    }
    static const char *const uh[][2] = {{"<PJ4/K1ABC>", "PJ4/K1ABC"}, {"<...>", "<...>"}, {"SP9ABC", "SP9ABC"}};
    for (size_t i = 0; i < sizeof uh / sizeof uh[0]; i++) {
        char w[16];
        strcpy(w, uh[i][0]);
        ft8msg_unhash(w);
        if (strcmp(w, uh[i][1])) {
            printf("FAIL ft8msg_unhash(\"%s\") \"%s\"\n", uh[i][0], w);
            fails++;
        }
    }
    printf("ft8msg: %d messages, %s\n", n, fails ? "FAILED" : "ok");
    return fails != 0;
}
