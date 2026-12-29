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
