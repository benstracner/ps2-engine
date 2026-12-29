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
