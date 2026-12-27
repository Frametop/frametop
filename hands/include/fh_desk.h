/*
 * fh_desk - what the desk keyboard reads of each hand (desk/, ft-deskkeys): the points Meta's hand
 * model gave this step, unsmoothed, and the 128 image features it saw them with, which Meta's typing
 * and touchpad models take beside the points. Only the Quest engine has them, so this file has no
 * hands with Frametop's own models.
 * /run/user/UID/frametop-hands/desk, next to the hands file, with the same sequence lock (read seq,
 * copy, read seq again; use the copy only if both reads are the same even number) and the same
 * frame: metres in the head frame at capture time, OpenVR's HMD frame (+x right, +y up, -z forward).
 * It holds the newest step only, and nothing in it is ever written to disk.
 */
#pragma once

#include <assert.h>
#include <stdint.h>

#define FH_DESK_MAGIC    "FHDESK01"
#define FH_DESK_VERSION  1
#define FH_DESK_HANDS    2
#define FH_DESK_POINTS   21
#define FH_DESK_FEATURES 128

enum {
    FH_DESK_RIGHT = 1u << 0,    /* a right hand (else left)                                    */
};

typedef struct {
    uint32_t id;                /* fh_hand_t.id of the hand                                    */
    uint32_t flags;             /* FH_DESK_*                                                   */
    float    confidence;        /* the model's hand-existence score; 0 when it was unsure of
                                   where the points are                                        */
    float    reserved;
    /* UmeTrack's order: the 5 fingertips (thumb first), the wrist, the thumb's 2 other joints,
     * 3 joints for each finger (index first, from the knuckle), the palm's centre */
    float    pts[FH_DESK_POINTS][3];
    float    features[FH_DESK_FEATURES];
} fh_desk_hand_t;               /* 780 bytes */

typedef struct {
    char           magic[8];    /* FH_DESK_MAGIC                                               */
    uint32_t       version;
    uint32_t       size;        /* of this struct                                              */
    uint64_t       seq;         /* odd while it's being written                                */
    uint64_t       capture_ns;  /* CLOCK_MONOTONIC, the frames' capture time                   */
    uint32_t       nhands;
    uint32_t       reserved[7];
    fh_desk_hand_t hands[FH_DESK_HANDS];
} fh_desk_t;

static_assert(sizeof(fh_desk_hand_t) == 780, "fh_desk_hand_t layout");
static_assert(sizeof(fh_desk_t) == 64 + 2 * 780, "fh_desk_t layout");
