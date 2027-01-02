#pragma once
// The feel of the game: every number worth playing with. Metres, seconds, radians. Change, make, play.

// ---- lock-on
#define LOCK_RANGE     12.0f         // a target can be picked up to here
#define LOCK_KEEP      15.0f         // and is held up to here
#define LOCK_BLIND     2.0f          // let go after this long without a clear line to it
#define LOCK_CONE      0.75f         // how far from the middle of the view a target may be when it is picked
#define FLICK_ON       0.70f         // right stick: past this it switches target ...
#define FLICK_OFF      0.35f         // ... and must come back under this before it does so again

// ---- walking around a target (Circle still runs, facing the way you go)
#define STRAFE_FWD     1.80f
#define STRAFE_SIDE    1.45f
#define STRAFE_BACK    1.25f

// ---- the camera while locked
#define LOCK_CAM_TURN  5.5f          // how quickly it swings to the target (1/s) ...
#define LOCK_CAM_MAX   4.0f          // ... and its fastest swing (rad/s)
#define LOCK_CAM_TILT  0.12f         // looks down this much more than straight at the target
#define LOCK_CAM_SIDE  0.45f         // how far over the right shoulder, so the player does not hide the target

// ---- dodge: tap Circle while moving = roll that way, standing still = step back
#define TAP_TIME       0.20f         // let go sooner than this and it was a tap, not a run
#define QUEUE_TIME     0.30f         // a tap this long before the end of a dodge still counts
#define ROLL_DIST      3.0f
#define ROLL_TIME      0.65f
#define ROLL_SAFE      0.33f         // cannot be hit until this long into the roll
#define BACK_DIST      1.4f          // the step back
#define BACK_TIME      0.42f
#define DODGE_DROP     1.2f          // a dodge stops at an edge higher than this

// ---- dropping off an edge
#define LAND_DIP       0.030f        // how far the knees give, metres per m/s of falling

// ---- stamina: running drains it everywhere
#define STAM_MAX       100.0f
#define STAM_ROLL      25.0f
#define STAM_BACK      15.0f
#define STAM_RUN       10.0f         // per second
#define STAM_REFILL    40.0f         // per second (empty to full in 2.5 s) ...
#define STAM_PAUSE     0.5f          // ... once nothing has used any for this long
#define STAM_TIRED     20.0f         // run dry and there is no running or dodging until this much is back

// ---- the sword. R1: a quick swing, and a second and third when pressed again during it. R2: heavy. A swing cannot be called off.
// step: how far it carries the player, between m0 and m1; hit0..hit1: when the blade cuts; next: when the following swing may take over.
// m0, m1, hit0, hit1 and next are shares of the time. The clips are made to this table: after changing step, m0, m1 or next run
// `engine/tools/chr/build_chr.py clips`; time, stamina, damage and stop can be changed freely.
typedef struct { float time, stamina, damage, step, m0, m1, hit0, hit1, next, stop; } Swing;
#ifdef TUNE_SWINGS
static const Swing SWING[4] = {
    { 0.80f, 20, 25, 0.55f, 0.08f, 0.72f, 0.33f, 0.52f, 0.62f, 0.060f },     // quick 1: from the right shoulder down to the left
    { 0.80f, 20, 25, 0.55f, 0.04f, 0.68f, 0.27f, 0.47f, 0.60f, 0.060f },     // quick 2: back again, level
    { 0.80f, 20, 25, 0.62f, 0.06f, 0.70f, 0.33f, 0.52f, 1.00f, 0.075f },     // quick 3: steep, from above
    { 1.30f, 35, 60, 0.72f, 0.26f, 0.80f, 0.46f, 0.60f, 1.00f, 0.110f },     // heavy: overhead
};
#endif
#define SWING_TURN     14.0f         // how quickly he turns to the target, or the way the stick points, while winding up (1/s) ...
#define SWING_AIM      2.2f          // ... and no further round than this
#define SWING_GLIDE    0.25f         // a run dies down over this long into a swing
#define BLADE_R        0.05f         // the blade counts as this thick

// ---- health: what a blow does to the player
#define HEALTH_MAX     100.0f
#define HURT_HEAVY     40.0f         // a blow of this much damage or more staggers him for longer ...
#define HURT_LONGER    1.45f         // ... by this factor
#define HURT_STOP      0.05f         // everything he does stands still for this long when he is struck
#define HURT_TURN      16.0f         // how quickly he is turned towards the blow, or away from it when it comes from behind (1/s)
// Flinching, struck from the front and from behind. step: how far it pushes him (behind him < 0), between m0 and m1, shares of the time.
// The clips are made to this table: after changing step, m0 or m1 run `engine/tools/chr/build_chr.py clips`.
typedef struct { float time, step, m0, m1; } Flinch;
#ifdef TUNE_SWINGS
static const Flinch FLINCH[2] = {
    { 0.50f, -0.42f, 0.00f, 0.70f },
    { 0.50f,  0.42f, 0.00f, 0.70f },
};
#endif

// ---- death, then a new start at the jetty
#define DEATH_TIME     1.70f         // he goes down
#define FADE_AFTER     1.90f         // the picture begins to darken this long after the last blow ...
#define FADE_OUT       0.90f         // ... takes this long to go black ...
#define FADE_BLACK     0.50f         // ... stays black ...
#define FADE_IN        0.90f         // ... and comes back
