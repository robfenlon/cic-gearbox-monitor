/* Pure part of Gearbox Monitor: the reads, their decoding, the gear, freshness, session maxima and every text of the
 * screen. No CFW or LVGL calls, so it is tested on the host. */
#ifndef GEARBOX_H
#define GEARBOX_H

#include <stdint.h>

#include "match.h"
#include "scan.h"

/* The first GB_MAIN_READS show on the raw page, the others on the gear sources page. */
enum { GB_POSITION, GB_SPEEDS, GB_ENGINE, GB_LOCKUP, GB_KICKDOWN, GB_BRAKE, GB_ATF, GB_OIL, GB_TIMES,
       GB_EGS_GEAR, GB_EGS_ENGINE, GB_DDE_GEAR, GB_DDE_GEAR_INT, GB_HU_GEAR, GB_EGS_IDENT, GB_READS };
#define GB_MAIN_READS GB_EGS_GEAR

/* How often a read is asked. GB_ONCE: until it is answered, again after GB_ONCE_RETRY_MS. */
enum { GB_EVERY, GB_ALTERNATE, GB_SLOW, GB_RARE, GB_ONCE };

/* Where the lever position comes from: DA27, or nowhere. */
enum { GB_SOURCE_NONE, GB_SOURCE_POSITION };
#define GB_DOUBT_POSITION (1u << GB_SOURCE_POSITION)

/* Result of the last attempt of a read. */
enum { GB_NOT_ASKED, GB_OK, GB_NRC, GB_SILENT, GB_BAD, GB_OFF, GB_NO_CAR };

/* State of the connection to the gearbox. */
enum { GB_LINK_START, GB_LINK_OK, GB_LINK_SILENT, GB_LINK_NO_CAR, GB_LINK_NO_SERVICE };

/* How the engine rpm is read. */
enum { GB_ENGINE_DIRECT, GB_ENGINE_DYNAMIC };

/* Colours of texts, mapped by the view. */
enum { GB_TONE_TEXT, GB_TONE_MUTED, GB_TONE_GHOST, GB_TONE_ACCENT, GB_TONE_GREEN, GB_TONE_AMBER, GB_TONE_RED,
       GB_TONE_BLUE };

/* Lit letter of the P R N D strip. */
enum { GB_LEVER_P, GB_LEVER_R, GB_LEVER_N, GB_LEVER_D, GB_LEVER_NONE };

/* Kickdown and brake pills. */
enum { GB_PILL_OFF, GB_PILL_ON, GB_PILL_UNKNOWN };

#define GB_DDE 0x12u
#define GB_DATA_MAX 16u
#define GB_HEX_SHOWN 12u               /* data bytes shown on the raw page */
#define GB_FAST_AGE_MS 3000u           /* values read every cycle or every second cycle */
#define GB_SLOW_AGE_MS 15000u          /* temperatures */
#define GB_RARE_AGE_MS 180000u         /* time in D, S and M */
#define GB_SLOW_PERIOD_MS 5000u
#define GB_RARE_PERIOD_MS 60000u
#define GB_ONCE_RETRY_MS 60000u
#define GB_HOLD_MS 1000u               /* a gear stays on screen this long without a new match, as during a shift */
#define GB_MOVING_RPM 100              /* output shaft rpm below which no gear is worked out */
#define GB_DOUBT_RPM 300               /* output shaft rpm at which P cannot be true */
#define GB_DOUBT_REPLIES 3u            /* speed replies in a row that contradict the lever */
#define GB_SAME_CYCLE_MS 1000u         /* a lever reply and a speed reply this close come from one cycle */
#define GB_CANDIDATES 3u
/* As Live Monitor and DPF Alert: the N57 DDE refused F304. CFW keeps one owner of the dynamic DIDs per control unit,
 * so another DID would not keep the apps apart anyway. */
#define GB_DYNAMIC_DID 0xF303u

typedef struct GbReadInfo {
    const char *name;  /* for the raw page and the log */
    uint8_t ecu;
    uint16_t did;
    uint8_t size;      /* data bytes needed after the echo of the DID */
    uint8_t period;    /* GB_EVERY ... */
    uint8_t probe;     /* a guess: no answer or a refusal by CFW turns this read off, nothing else */
} GbReadInfo;

extern const GbReadInfo gb_reads[GB_READS];

typedef struct GbRaw {
    uint8_t status, nrc;         /* last attempt */
    uint8_t have, size;          /* data holds the last positive reply: size bytes after the echo */
    uint8_t data[GB_DATA_MAX];
    uint32_t asked_ms, ok_ms;    /* last attempt, last positive reply */
    uint16_t ok, fail;
} GbRaw;

/* The EGS scan and the search for a gear byte, as the reader publishes them. */
typedef struct GbScanInfo {
    uint8_t state;               /* SCAN_* */
    uint8_t cands;
    uint16_t next, found, watched, rounds;
    uint16_t steady[MATCH_GEARS]; /* cycles confirmed in each gear */
    MatchCand cand[GB_CANDIDATES];
} GbScanInfo;

/* What the reader publishes. */
typedef struct GbModel {
    GbRaw raw[GB_READS];
    uint8_t link, engine_method;
    GbScanInfo scan;
} GbModel;

/* Kept by the app thread while the app runs. */
typedef struct GbSession {
    int atf_max, slip_max;
    uint8_t have_atf_max, have_slip_max;
    uint8_t gear;                /* last gear matched, 0 none */
    uint32_t gear_ms;            /* time of the reply it came from */
    uint16_t speeds_seen, engine_seen, atf_seen; /* ok counts of the replies already counted */
    uint8_t doubted;             /* GB_DOUBT_*: sources that contradicted the speeds */
    uint8_t against;             /* speed replies in a row that contradict DA27 */
    uint8_t source;              /* GB_SOURCE_* of the lever after the last update */
} GbSession;

typedef struct GbRowText {
    char request[16], status[20], counts[16], age[12], data[3 * GB_HEX_SHOWN + 1];
    uint8_t tone;
} GbRowText;

/* Everything the screen shows. The view only copies it into the widgets. */
typedef struct GbFrame {
    char status[40];
    uint8_t status_tone;
    char gear;                   /* character of the digit: P r n d 1-8 - */
    uint8_t gear_tone, lever;
    char mode[12];               /* tag next to the strip; empty when none */
    uint8_t mode_tone, kickdown, brake;
    char atf[8], atf_max[24], oil[24];
    int atf_needle;              /* 0..150 */
    uint8_t atf_valid, atf_tone;
    char rpm[4][12];             /* engine, turbine, output, slip */
    char slip_caption[32];
    int bar[4];                  /* 0..1000 */
    uint8_t rpm_valid[4];
    char lockup[24];
    uint8_t lockup_tone, share_valid;
    uint16_t share[3];           /* per mille of D, S and M */
    char share_text[3][12];
    GbRowText row[GB_READS];
    char method[48];
    /* gear sources page */
    char lever_line[64], ratio_line[80], scan_line[64], steady_line[80];
    char cand[GB_CANDIDATES][96];
    uint8_t scan_tone, cand_tone[GB_CANDIDATES];
} GbFrame;

/* Decoding. Each returns 1 with a value that is fresh at now, 0 otherwise. */
int gb_fresh(const GbModel *m, unsigned read, uint32_t now);
int gb_speeds(const GbModel *m, uint32_t now, int *turbine, int *output);
int gb_engine_rpm(const GbModel *m, uint32_t now, int *rpm);
int gb_egs_gear(const GbModel *m, uint32_t now, char *gear);   /* DA2E as '1'..'8' or 'R'; 0 for other values */
int gb_egs_rpm(const GbModel *m, uint32_t now, int *rpm);      /* DA34, a guess */
int gb_temperature(const GbModel *m, unsigned read, uint32_t now, int *celsius);
int gb_second_byte(const GbModel *m, unsigned read, uint32_t now, unsigned *value);
int gb_times(const GbModel *m, uint32_t now, uint32_t times[3]);

int gb_position(const GbModel *m, uint32_t now, unsigned *position);  /* byte 1 of DA27 */
unsigned gb_lever_of_position(unsigned position);  /* GB_LEVER_* */
/* The lever from DA27 when it answers with a known value and has not been doubted. */
unsigned gb_lever(const GbModel *m, const GbSession *s, uint32_t now, unsigned *source);
const char *gb_source_name(unsigned source);

unsigned gb_gear_of(int turbine, int output);       /* 1..8 from the ratio, 0 when none is near */
unsigned gb_ratio_x1000(int turbine, int output);   /* 0 when output is too slow */
unsigned gb_unsupported(unsigned nrc);              /* NRC 11, 12, 31: the ECU does not have the read */
uint16_t gb_segments(char c);                       /* bits a..g = 0..6 of a seven segment digit */
const char *gb_status_text(unsigned status, unsigned nrc, char *text, unsigned size);

void gb_session_init(GbSession *s);
void gb_session_reset_maxima(GbSession *s);
void gb_session_update(GbSession *s, const GbModel *m, uint32_t now);

void gb_frame(const GbModel *m, const GbSession *s, uint32_t now, GbFrame *f);
/* "18 DA0C byte 1: 1=05 2=06 3=-- ... ok 138/140, 3 returns" */
void gb_candidate_text(const MatchCand *c, char *text, unsigned size);

#endif
