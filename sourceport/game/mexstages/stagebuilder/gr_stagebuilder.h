#ifndef GR_STAGEBUILDER_H
#define GR_STAGEBUILDER_H

/* MinGW's <stdint.h> pulls in corecrt.h, whose 64-bit ssize_t clashes with the decomp's (Runtime/platform.h,
 * signed int) in Melee Unlocked's Windows build. Keep the decomp's. */
#if defined(MU_NATIVE) && defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
#define _SSIZE_T_DEFINED
#endif
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

/*
 * Native Melee Unlocked stage module for Stage Builder (full ISO feature parity).
 *
 * Target location in Melee Unlocked:
 *   sourceport/game/mexstages/stagebuilder/
 *
 * Rewrites every runtime feature from the console/ISO edition's PowerPC engine
 * (engine/canvas_core.h) in deterministic, rollback-safe C:
 *   - Crumble shapes: 90-frame shake on contact, gravity fall, collision disable,
 *     240-frame regrow once no fighter overlaps the shape. With a wear time (param_a) they wear like Crumble
 *     Tiles' tiles instead: standing, hanging on their ledge and downward hits wear them, past half wear they
 *     shake and darken, then they fall without collision and regrow after `period` frames.
 *   - Bounce shapes: launch grounded fighters upward through Fall with configurable power.
 *   - Conveyor shapes: move grounded fighters along the shape's rotation angle.
 *   - Breakable shapes: OBB hitbox strike test against active fighter hitboxes,
 *     break + disable collision, configurable respawn period once clear of fighters.
 *   - Stage objects: stage-fixed Flippers and timed Item Spawners (respawn when
 *     picked up or knocked > 30 units away).
 *   - In-match Title Card: 180-frame (3 s) fade-in / hold / fade-out stage banner.
 *   - Swing shapes: hang from a pivot above them and swing back and forth (a looping animation, like move).
 *   - Seesaw shapes: a plank on a pivot at its centre that fighters' weight, landings and attacks tilt, with a
 *     spring back to level and stops; it slides still fighters downhill and launches one on a fast rising end.
 *   - Rope bridge planks: the planks of a chain sag and bounce as a damped string under weight, landings and hits,
 *     launch a fighter when they whip up, snap when strained, hang from their ends as a rope, then reel back.
 *   - Barrel cannons: catch an airborne fighter, hold it, then shoot it on a fixed arc to an apex and let go.
 *   - Loop shapes: travel a rectangle at a steady speed (Randall's path; Rope Bridge's cloud).
 *   - Portal shapes: a fighter crossing one's mouth comes out of its pair, with its speed and knockback turned to
 *     match (Portal Gap).
 *   - Vine shapes: hang and swing as pendulums that fighters grab by shielding in the air, ride, pump and jump off
 *     (Vine Swing).
 *   - Log shapes: a floating drum that running on spins the other way and that carries whoever stands on it (Log Roll).
 *   - Sand shapes: a quicksand pit whose segments sink under weight, slow fighters, trap and bury them (Quicksand Pit).
 *   - Bumper shapes: pinball bumpers that knock away whoever touches them, or launch pads straight up (Smash Pinball).
 *   - Orb shapes: a switch that hits charge; full, it reverses gravity by mirroring everyone across it (Gravity Flip).
 *   - Crater shapes: a field of ground dug into craters by downward hits and hard landings, with buried items and a
 *     switch that refills it (Crater Field).
 *   - Topple shapes: pillars that hits damage until they tip over about their foot into a bridge, sweeping fighters
 *     off, then swing back up (Topple Towers).
 *   - Pendulum shapes: a rigid pendulum that attacks push around and that hits fighters once it moves fast
 *     enough (Pendulum Pit's physics: tools/tetherball_physics/physics.c in melee-physics-stages).
 */

#define SB_BEHAV_MAGIC       0x53424232u /* 'SBB2' */
#define SB_BEHAV_VERSION     2u
#define SB_BEHAV_HEADER_SIZE 36u
#define SB_BEHAV_ENTRY_SIZE  36u
#define SB_OBJ_ENTRY_SIZE    16u

#define SB_MAX_BEHAVIOURS 64u
#define SB_MAX_OBJECTS    32u
#define SB_MAX_FIGHTERS   6u
#define SB_MAX_HITBOXES   4u

/* Constants matching the console/ISO edition (engine/canvas_core.h). */
#define SB_CRUMBLE_FRAMES         90u    /* ~1.5 s stood on before falling */
#define SB_REGROW_FRAMES          240u   /* ~4.0 s default regrow */
#define SB_DEFAULT_ITEM_RESPAWN   600u   /* 10.0 s default item spawner respawn */
#define SB_TITLE_DURATION         180u   /* 3.0 s title card */
#define SB_CRUMBLE_SHAKE_AMP      0.75f
#define SB_CRUMBLE_FALL_G         0.18f
#define SB_CRUMBLE_CLEAR_MARGIN   6.0f

/* Worn crumble (param_a > 0: frames of wear to fall), Crumble Tiles' tuning (its Tb param block). */
#define SB_WEAR_MAX_FRAMES        2000.0f /* param_a at most (the editor clamps every behaviour value to 2000) */
#define SB_WEAR_METEOR_MAX        100.0f  /* param_b: wear per point of downward hit strength, at most */
#define SB_WEAR_HIT_MIN_STR       8.0f    /* weakest downward hit that wears (strength as the pendulum's) */
#define SB_WEAR_DOWN_SIN          (-0.5f) /* a hit is downward when sin(angle) <= this */
#define SB_WEAR_HIT_REACH         6.0f    /* a hitbox wears the shape within its radius + this of the top */
#define SB_WEAR_HIT_COOLDOWN      20u     /* frames before the same fighter's hits wear it again */
#define SB_WEAR_SHAKE_AMP         1.2f    /* shake at full wear, from half wear */
#define SB_WEAR_SHAKE_SPEED       1.3f    /* radians per frame */
#define SB_WEAR_DARKEST           0.45f   /* tint at full wear */
#define SB_WEAR_FALL_G            0.35f   /* per frame per frame, while it falls without collision */
#define SB_WEAR_FALL_FRAMES       50u     /* then it is gone */
#define SB_WEAR_FALL_SPIN         0.04f   /* radians per frame it tumbles while falling (every other shape the other way) */
#define SB_WEAR_GROW_FRAMES       20u     /* back: it unfolds from its centre over this many frames, */
#define SB_WEAR_GROW_MIN          0.1f    /* from this much of its width */
#define SB_WEAR_HANG_DEPTH        40.0f   /* a fighter on a ledge this far below the top or less wears it, */
#define SB_WEAR_HANG_REACH        20.0f   /* with the shape's near top corner up to this far ahead, */
#define SB_WEAR_HANG_BACK         3.0f    /* or this far behind */
#define SB_WEAR_STAND_TOL         4.0f    /* and its feet at most this far above the top */
#define SB_WEAR_SFX_CRACK         0x5A    /* common hit sounds, as the old stage */
#define SB_WEAR_SFX_FALL          0x56
#define SB_DEFAULT_BOUNCE_POWER   4.5f
#define SB_DEFAULT_CONVEYOR_SPEED 0.6f
#define SB_MAX_SPEED              12.0f
#define SB_ITEM_LOST_DIST         30.0f

/* Swing (looping): default swing either way and period. */
#define SB_DEFAULT_SWING_ANGLE    45.0f  /* degrees */
#define SB_DEFAULT_SWING_PERIOD   180u
#define SB_DEFAULT_SWING_LENGTH   40.0f

/* Pendulum, Pendulum Pit's tuning (its Tb param block). Lengths are world units, times frames. */
#define SB_DEFAULT_PEND_LENGTH    58.0f
#define SB_PEND_MIN_LENGTH        5.0f
#define SB_PEND_MAX_LENGTH        300.0f
/* A spin's pivot: its offset from the shape's centre (param_a x, param_b y; 0, 0 = the centre), each axis at most. */
#define SB_SPIN_PIVOT_MAX         500.0f
/* A spin's flags (SbEdShape.behav_cw, the SBB2 / stagedoc flags byte): bit0 clockwise, bit1 ease in as Barrel Roll does
 * (still for SB_SPIN_EASE_DELAY frames, then speeding up at a constant rate for SB_SPIN_EASE_RAMP frames). */
#define SB_SPIN_FLAG_CW           1u
#define SB_SPIN_FLAG_EASE         2u
#define SB_SPIN_EASE_DELAY        60u
#define SB_SPIN_EASE_RAMP         240u
#define SB_PEND_GRAVITY           0.12f   /* gOverL * L */
#define SB_PEND_DAMP              0.998f  /* angular speed kept per frame */
#define SB_PEND_IMPULSE           0.43125f /* tangential speed per unit of hit strength */
#define SB_PEND_BKB_SCALE         0.10f   /* hit strength = damage + bkb * 0.10 + kbg * 0.05 */
#define SB_PEND_KBG_SCALE         0.05f
#define SB_PEND_MAX_SPEED         30.45f  /* units per frame (maxW 0.525 * 58) */
#define SB_PEND_ANGLE_361         45.0f   /* the Sakurai angle, for pushing the ball */
#define SB_PEND_SHIELD_REST       0.6f    /* speed kept when it bounces off a shield */
#define SB_PEND_COOLDOWN          25u     /* frames before the same fighter can hit it, or be hit by it, again */
#define SB_PEND_MIN_SPEED         1.6f    /* units per frame it needs to hurt */
#define SB_PEND_DMG_BASE          6.0f    /* its hit at SB_PEND_MIN_SPEED, plus per unit per frame above it */
#define SB_PEND_DMG_PER_SPEED     1.5f
#define SB_PEND_WDSK_BASE         36.2f
#define SB_PEND_WDSK_PER_SPEED    21.7f
#define SB_PEND_KBG_BASE          58.0f
#define SB_PEND_KBG_PER_SPEED     8.7f
#define SB_PEND_LAG_DMG_MUL       0.5f    /* hitlag = damage * 0.5 / 3 + 3, for the attacker and the ball */
#define SB_PEND_LAG_MUL           (1.0f / 3.0f)
#define SB_PEND_LAG_ADD           3.0f
#define SB_PEND_SLOTS             12u     /* port * 2 + (Nana ? 1 : 0) */
#define SB_PEND_CAM_HIGH          (-0.25f) /* the camera follows the ball above its pivot less this times its length */
#define SB_PEND_CAM_BLEND         0.5f    /* to the point this far from where it rests to the ball */
#define SB_PEND_CAM_EXT           10.0f   /* framed this far beyond its radius */
#define SB_PEND_HIT_SFX           0x20D   /* the home-run bat's smash, when it hits a fighter */

/* Seesaw, Seesaw's tuning (melee-physics-stages tools/physics_stages/seesaw.c and HsdTools/PhysicsStages/Seesaw.cs).
 * The plank turns about its own centre; theta is counter-clockwise, so a fighter on the right tips it clockwise. */
#define SB_SEESAW_DEFAULT_TILT    25.0f   /* param_a: the stops, degrees either way (0: this) */
#define SB_SEESAW_MIN_TILT        1.0f
#define SB_SEESAW_MAX_TILT        80.0f
#define SB_SEESAW_WEIGHT_K        9e-8f   /* angular acceleration per weight x distance */
#define SB_SEESAW_LAND_K          5.5e-7f /* landing kick per weight x fall speed x distance */
#define SB_SEESAW_ATK_K           8e-6f   /* attack push per hit strength x distance */
#define SB_SEESAW_SPRING          0.001f  /* back toward level, per radian */
#define SB_SEESAW_DAMP            0.97f
#define SB_SEESAW_BOUNCE          0.3f    /* speed kept, reversed, at a stop */
#define SB_SEESAW_MAX_OMEGA       0.03f   /* radians per frame */
#define SB_SEESAW_SLIDE           1.0f    /* a still fighter slides this many units per frame times sin(tilt) */
#define SB_SEESAW_SLIDE_MIN       (6.0f * 3.14159265f / 180.0f) /* from this tilt */
#define SB_SEESAW_LAUNCH_V        1.4f    /* the end under a fighter rising this fast launches them */
#define SB_SEESAW_LAUNCH_BASE     40.0f   /* set knockback, plus per unit of speed above that, at most */
#define SB_SEESAW_LAUNCH_PER      30.0f
#define SB_SEESAW_LAUNCH_MAX      110.0f
#define SB_SEESAW_LAUNCH_CD       60u
#define SB_SEESAW_ATK_CD          20u
#define SB_SEESAW_REACH           6.0f    /* a hitbox pushes it within its radius + this of the plank */

/* Rope bridge, Rope Bridge's tuning (melee-physics-stages tools/physics_stages/rope_bridge.c, RopeBridge.cs).
 * The planks of one chain (param_a) are the bridge, left to right; their ends are its nodes, the outer two pinned. */
#define SB_MAX_BRIDGES            2u
#define SB_BRIDGE_MAX_PLANKS      16u
#define SB_BRIDGE_TENSION         0.3f    /* pull toward the neighbours' shape (the rest shape is as drawn) */
#define SB_BRIDGE_DAMP            0.97f
#define SB_BRIDGE_WEIGHT_K        0.0072f /* per weight, at the node under a standing fighter */
#define SB_BRIDGE_LAND_K          0.007f  /* landing kick per weight x fall speed */
#define SB_BRIDGE_ATK_K           0.025f  /* attack push per hit strength, along the vertical part of its angle */
#define SB_BRIDGE_MAX_VY          4.0f
#define SB_BRIDGE_MIN_DY          (-40.0f) /* a node stays within this far below its rest height, */
#define SB_BRIDGE_MAX_DY          15.0f    /* and this far above */
#define SB_BRIDGE_BREAK_DIP       8.0f    /* a plank this far below rest for SB_BRIDGE_BREAK_FRAMES snaps, */
#define SB_BRIDGE_HARD_DIP        15.0f   /* or this far at once */
#define SB_BRIDGE_BREAK_FRAMES    30u
#define SB_BRIDGE_LAUNCH_V        1.6f    /* the bridge rising this fast under a fighter launches them */
#define SB_BRIDGE_LAUNCH_BASE     35.0f
#define SB_BRIDGE_LAUNCH_PER      25.0f
#define SB_BRIDGE_LAUNCH_MAX      110.0f
#define SB_BRIDGE_ATK_CD          20u
#define SB_BRIDGE_REACH           1.0f    /* a hitbox pushes a plank within its radius + this */
#define SB_BRIDGE_G2              0.22f   /* snapped: the halves fall as a rope (Verlet, rigid planks) */
#define SB_BRIDGE_DAMP2           0.975f
#define SB_BRIDGE_ITER            8u
#define SB_BRIDGE_HANG_FRAMES     360u    /* hanging, then reeled back in over */
#define SB_BRIDGE_REEL_FRAMES     75u
#define SB_BRIDGE_COLL_OFF_SIN    0.62f   /* a hanging plank steeper than this stops colliding, */
#define SB_BRIDGE_COLL_ON_SIN     0.5f    /* and collides again below this */
#define SB_BRIDGE_WEIGHT2_K       0.0025f /* snapped: weight on a hanging half, */
#define SB_BRIDGE_ATK2_K          0.04f   /* and the swing a hit gives it */
#define SB_BRIDGE_SNAP_SFX        0x56    /* the crumble's falling sound */

/* Barrel cannon, Seesaw's barrels (seesaw.c, Seesaw.cs): an airborne fighter whose middle comes within the shape's
 * half size + SB_CANNON_CATCH of its centre is caught, held SB_CANNON_PIN below it for `hold` frames, then shot on a
 * fixed arc (the same for every character) to the apex (param_a, param_b: offset from the centre) in `flight` frames
 * (period: hold | flight << 8; 0: 20 and 40), where it is let go drifting on with its double jump back. A hit, a grab
 * or a ledge ends the ride. */
#define SB_CANNON_CATCH           5.0f
#define SB_CANNON_PIN             6.0f
#define SB_CANNON_DEFAULT_HOLD    20u
#define SB_CANNON_DEFAULT_FLIGHT  40u
#define SB_CANNON_MAX_FRAMES      120u    /* hold and flight each at most */
#define SB_CANNON_RELEASE_VX      0.6f
#define SB_CANNON_RECATCH         60u
#define SB_CANNON_SHOT_SFX        0x5B

/* Topple, Topple Towers' pillars (melee-physics-stages tools/physics_stages/topple_towers.c, ToppleTowers.cs). Hits
 * damage the standing shape (strength as the pendulum counts it); at half damage it cracks, and it darkens as it takes
 * more. At param_a damage (0: SB_TOPPLE_DEFAULT_DAMAGE) it tips over about the bottom corner on the side it falls to
 * (left; flags bit0 SB_TOPPLE_FLAG_RIGHT: right), faster the further it leans, without collision, until it lies a
 * quarter turn over, where it is solid again. Fighters standing on it or hanging on its ledge drop off as it starts,
 * and anyone it sweeps through is launched, once a fall. `period` frames later (0: SB_TOPPLE_DEFAULT_DOWN), once
 * nobody stands on it, it swings back up, and it is solid again once nobody is in its space. A counter under it shows
 * the damage it can still take (white) while it stands and the seconds until it rises (amber) while it lies. */
#define SB_TOPPLE_FLAG_RIGHT      1u
#define SB_TOPPLE_DEFAULT_DAMAGE  30.0f
#define SB_TOPPLE_MAX_DAMAGE      999.0f
#define SB_TOPPLE_DEFAULT_DOWN    1200u   /* 20 s */
#define SB_TOPPLE_REACH           2.0f    /* a hitbox damages it within its radius + this */
#define SB_TOPPLE_ATK_CD          15u
#define SB_TOPPLE_OMEGA0          0.004f  /* radians per frame as it starts tipping, */
#define SB_TOPPLE_FALL_G          0.0025f /* gaining this times (sin(lean) + SB_TOPPLE_KICK) each frame */
#define SB_TOPPLE_KICK            0.15f
#define SB_TOPPLE_RISE            (3.14159265f / 2.0f / 75.0f) /* back up in 75 frames */
#define SB_TOPPLE_STAND_TOL       5.0f
#define SB_TOPPLE_SWEEP_R         14.0f   /* a fighter this close to its middle line as it tips is launched */
#define SB_TOPPLE_LAUNCH_BASE     50.0f   /* set knockback, plus per radian per frame of tipping speed, at most */
#define SB_TOPPLE_LAUNCH_PER      800.0f
#define SB_TOPPLE_LAUNCH_MAX      120.0f
#define SB_TOPPLE_DARKEST         0.4f    /* tint at full damage */
#define SB_TOPPLE_SFX_LAND        0x5D
#define SB_TOPPLE_SFX_CRACK       0x5A

/* Portal, Portal Gap's portals (melee-physics-stages tools/physics_stages/portal_gap.c, PortalGap.cs). A portal's
 * mouth is the line through its centre along its width (its own x axis, turned by its rotation); its front is its
 * own +y side. A fighter whose feet cross the mouth from the front to the back is sent to the other portal with the
 * same pair (param_a, 0..SB_PORTAL_MAX_PAIRS-1): it comes out behind that portal's mouth, as far along it and
 * SB_PORTAL_PAD further past it, its own speed and knockback turned the same way (into the mouth in, out of the back
 * of the other), along the mouth mirrored when the exit has SB_PORTAL_FLAG_MIRROR. A helpless fighter (after an up-B)
 * comes out able to act. An exit-only portal (SB_PORTAL_FLAG_EXIT) sends nobody. Then it waits SB_PORTAL_COOLDOWN
 * frames before any portal takes it again; both portals pulse. Fighters on a ledge, grabbing, grabbed or reviving are
 * left alone. */
#define SB_PORTAL_FLAG_MIRROR     1u
#define SB_PORTAL_FLAG_EXIT       2u
#define SB_PORTAL_MAX_PAIRS       8u
#define SB_PORTAL_PAD             4.0f
#define SB_PORTAL_COOLDOWN        30u
#define SB_PORTAL_FLASH           12u     /* frames a used portal pulses, */
#define SB_PORTAL_FLASH_SCALE     0.25f   /* growing this much wider at first */
#define SB_PORTAL_SPIN            0.05f   /* radians a frame a round portal turns (even pairs one way, odd the other) */
#define SB_PORTAL_SFX             0x6F
#define SB_PORTAL_MAX_JUMP        1000.0f /* a pair further apart than this either way sends nobody (the host's limit) */

/* Vine, Vine Swing's vines (melee-physics-stages tools/physics_stages/vine_swing.c, VineSwing.cs). A vine shape hangs
 * from the middle of its top edge (its pivot) and is as long as it is tall; it swings as a pendulum. Holding shield in
 * the air (L or R held while jumping or falling, or an air dodge) with a hand near it grabs it: the fighter hangs from
 * where it caught it and swings, pumping with the stick, and lets go with the swing's speed by jumping (keeping most
 * of the swing, its double jump back) or pressing down, or when hit. Attacks that touch a vine push it. Common motion
 * ids (ftCommon/forward.h) the vine reads from SbFighterSnapshot.motion: */
#define SB_MS_JUMP_F              0x19u
#define SB_MS_JUMP_AERIAL_F       0x1Bu
#define SB_MS_JUMP_AERIAL_B       0x1Cu
#define SB_MS_FALL                0x1Du
#define SB_MS_FALL_AERIAL_B       0x22u
#define SB_MS_DAMAGE_FALL         0x26u
#define SB_MS_ATTACK_AIR_N        0x41u
#define SB_MS_ATTACK_AIR_LW       0x45u
#define SB_MS_ESCAPE_AIR          0xECu
#define SB_MS_CHAR_SPECIFIC       0x155u  /* the first character-specific motion (Kirby's and Jigglypuff's extra jumps) */
#define SB_VINE_NONE              0xFFu
#define SB_VINE_G                 0.12f   /* gravity along the swing */
#define SB_VINE_DAMP_RIDDEN       0.997f
#define SB_VINE_DAMP_EMPTY        0.985f
#define SB_VINE_PUMP              0.035f  /* tangential acceleration at full stick */
#define SB_VINE_MAX_V             4.2f
#define SB_VINE_MAX_ANGLE         (75.0f * 3.14159265f / 180.0f)
#define SB_VINE_GRAB_R            9.0f    /* the hand this near the vine grabs it, */
#define SB_VINE_R_MIN             16.0f   /* no closer to the pivot than this (half a short vine) */
#define SB_VINE_THICK             2.0f    /* hits within their radius + this push it */
#define SB_VINE_ATK_K             0.0016f /* radians per frame per point of strength */
#define SB_VINE_DOWN              0.6f    /* stick down past this lets go */
#define SB_VINE_UP                0.7f    /* stick up past this counts as a jump */
#define SB_VINE_JUMP_KEEP         0.8f    /* share of the swing a jump off keeps */
#define SB_VINE_JUMP_BOOST        0.6f
#define SB_VINE_EMPTY_K           0.67f   /* an empty vine swings as a pendulum this share of its length */
#define SB_VINE_REGRAB_CD         20u
#define SB_VINE_ATK_CD            15u
#define SB_VINE_MIN_LENGTH        4.0f
#define SB_VINE_MAX_LENGTH        400.0f

/* A vine's pivot: the middle of its top edge (x, y its centre, h its length, rot its drawn angle in radians). */
static inline void sb_vine_pivot(float x, float y, float h, float rot, float* px, float* py) {
    *px = x - 0.5f * h * sinf(rot);
    *py = y + 0.5f * h * cosf(rot);
}

/* Log, Log Roll's drum (melee-physics-stages tools/physics_stages/log_roll.c, LogRoll.cs): a round shape floating
 * half-sunk that turns about its centre. Its top surface moves at a speed that carries everyone standing on it, and
 * fighters walking or running on it push it the other way (by their ground speed times weight), so running right
 * turns the top left and carries you back; it keeps its spin and loses it to friction. It bobs on a swell, dips under
 * weight and landings, and hits change its spin by the torque they put about its centre and push it up or down. */
#define SB_LOG_SPRING             0.012f  /* toward the swell */
#define SB_LOG_DAMP               0.90f
#define SB_LOG_WEIGHT_K           0.00035f /* a 100-weight fighter sinks it about 3 units */
#define SB_LOG_LAND_K             0.0012f /* landing kick per weight per unit of fall speed */
#define SB_LOG_SWELL_AMP          2.0f
#define SB_LOG_SWELL_FRAMES       240u
#define SB_LOG_MAX_DIP            9.0f
#define SB_LOG_MAX_RISE           4.0f
#define SB_LOG_MAX_VY             1.2f
#define SB_LOG_RUN_K              0.000176f /* surface push per unit of ground speed times weight */
#define SB_LOG_FRICTION           0.015f  /* share of its spin lost a frame */
#define SB_LOG_MAX_W              2.56f   /* top surface speed, units a frame */
#define SB_LOG_SPIN_K             0.035f  /* surface speed per unit of hit strength (a sideways hit on its top) */
#define SB_LOG_HIT_BOB_K          0.04f
#define SB_LOG_HIT_CD             20u

/* Sand, Quicksand Pit's sand (melee-physics-stages tools/physics_stages/quicksand_pit.c, QuicksandPit.cs). The sand
 * shapes of one pit (param_a, 0 or 1; at most SB_SAND_MAX_SEGS) are its segments, left to right, drawn level; their
 * ends are nodes, the outer two pinned. Fighters standing on the sand press its nodes down by weight (slower than
 * gravity), are slowed more the deeper it is and lose part of a jump taken from it. After SB_SAND_TRAP_FRAMES on it
 * standing, walking or landing, a fighter is stuck: held where it stands, jumps squashed to a hop, for
 * SB_SAND_STUCK_FRAMES, each jump attempt cutting SB_SAND_MASH_CUT; a hit, a grab or getting clear frees it, then it
 * is immune for SB_SAND_IMMUNE_FRAMES. Knocked down on the sand it is buried (the game's Bury states) until it mashes
 * out, keeping its facing. Nodes nobody stands near rise back, smoothed into bowls. */
#define SB_MAX_SANDS              2u
#define SB_SAND_MAX_SEGS          16u
#define SB_SAND_SINK_K            0.0056f /* node sink per weight per frame, */
#define SB_SAND_MAX_SINK_V        0.70f   /* at most this a frame */
#define SB_SAND_MAX_DEPTH         16.0f
#define SB_SAND_RECOVER_V         (16.0f / 480.0f)
#define SB_SAND_SMOOTH            0.08f
#define SB_SAND_SLOW_BASE         0.86f   /* ground speed kept a frame on level sand, */
#define SB_SAND_SLOW_DEPTH        0.16f   /* less this at full depth */
#define SB_SAND_JUMP_LOSS         0.45f   /* share of a jump lost at full depth */
#define SB_SAND_TRAP_FRAMES       75u
#define SB_SAND_IMMUNE_FRAMES     240u
#define SB_SAND_DRAIN             2u      /* the trap count drains this fast off the sand */
#define SB_SAND_STUCK_HOP_V       0.9f    /* fastest rise while stuck */
#define SB_SAND_HOP_TOL           10.0f   /* this far above the sand frees it */
#define SB_SAND_STUCK_FRAMES      120u
#define SB_SAND_MASH_CUT          20u

/* Crater, Crater Field's ground (melee-physics-stages tools/physics_stages/crater_field.c, CraterField.cs). Every
 * crater shape without the switch flag (at most SB_CRATER_MAX_SEGS) is a segment of the one field, left to right; their
 * ends are nodes. Downward attacks that touch the ground (angle 181..359, strength over SB_CRATER_HIT_MIN) and hard
 * landings (weight x falling speed squared over SB_CRATER_IMPACT_E) dig a bowl around where they land; nothing is
 * ever raised but by the switch, and a slope limit widens craters as they deepen. A segment dug as deep as it is tall
 * is a hole. SB_CRATER_BURIED items are buried at random spots and depths (the stage's own seeded RNG, so the same on
 * every client) and pop out once the ground over one is dug down to it. The crater shape with the switch flag is the
 * switch: an attack on it refills the field, lifting fighters caught under the rising ground, then buries a new set. */
#define SB_CRATER_MAX_SEGS        48u
#define SB_CRATER_FLAG_SWITCH     0x01u
#define SB_CRATER_DIG_SPEED       2.0f    /* the ground sinks at most this a frame toward what was dug */
#define SB_CRATER_MAX_STEP_K      1.5f    /* steepest step between nodes, times their spacing (56 degrees) */
#define SB_CRATER_R_BASE          14.0f   /* crater radius: this */
#define SB_CRATER_R_PER           0.6f    /* plus this times its depth */
#define SB_CRATER_HIT_MIN         8.0f    /* weakest attack that digs (damage + bkb x 0.10 + kbg x 0.05) */
#define SB_CRATER_HIT_K           0.5f    /* depth dug per strength */
#define SB_CRATER_MAX_DIG         24.0f   /* deepest one dig */
#define SB_CRATER_HIT_TOL         2.0f    /* a hitbox's bottom this far above the ground still touches it */
#define SB_CRATER_IMPACT_E        540.0f  /* landing energy (weight x speed^2) that digs, */
#define SB_CRATER_IMPACT_K        0.016f  /* depth per energy over it */
#define SB_CRATER_NEAR_TOL        6.0f    /* how near the ground a landing counts */
#define SB_CRATER_DUG_LEVEL       1.5f    /* dug deeper than this: earth instead of grass */
#define SB_CRATER_DIG_CD          20u     /* frames after a fighter's dig before its attacks dig again */
#define SB_CRATER_POP_VY          2.2f    /* a revealed item's upward speed */
#define SB_CRATER_POP_Y           4.0f    /* and how far above the ground it appears */
#define SB_CRATER_REFILL_V        0.6f    /* the ground's rise a frame while it refills */
#define SB_CRATER_PUSH_TOL        40.0f   /* fighters this far under the rising ground are lifted onto it */
#define SB_CRATER_SW_MIN          0.35f   /* a pressed switch's height */
#define SB_CRATER_SW_CD           150u    /* frames the switch takes to rise back after a refill */
#define SB_CRATER_BURIED          6u      /* items buried a pattern */
#define SB_CRATER_BUR_DMIN        8u      /* buried this deep, */
#define SB_CRATER_BUR_DRANGE      44u     /* plus up to this */
#define SB_CRATER_BUR_SEP         10u     /* spots at least this many 256ths of the field apart */
#define SB_CRATER_VY_MAX          100.0f
#define SB_CRATER_EARTH_TINT      0x01A8784Eu
#define SB_CRATER_SW_READY_TINT   0x01EB3228u
#define SB_CRATER_SW_DOWN_TINT    0x01828282u
#define SB_CRATER_SW_CD_TINT      0x01E6AA32u

/* Bumper, Smash Pinball's bumpers and plunger pad (melee-physics-stages HsdTools/PinballStage, the damage-floor hits
 * of tools/build_pinball_stage.py). A bumper is the capsule inscribed in its shape (a circle for a circle, a rounded
 * bar for a slab); a fighter's hurtbox touching it is hit as a stage hazard, away from it, or straight up with the up
 * flag (the plunger pad). It flashes when it hits; each fighter is hit again by it SB_BUMPER_COOLDOWN frames later. */
#define SB_BUMPER_FLAG_UP         0x01u
#define SB_BUMPER_DAMAGE          10
#define SB_BUMPER_KBG             110
#define SB_BUMPER_WDSK            155
#define SB_BUMPER_UP_DAMAGE       6
#define SB_BUMPER_UP_KBG          100
#define SB_BUMPER_UP_WDSK         185
#define SB_BUMPER_COOLDOWN        20u
#define SB_BUMPER_FLASH           8u
#define SB_BUMPER_FLASH_TINT      0x01FFFFFFu

/* Orb, Gravity Flip's switch (melee-physics-stages tools/physics_stages/gravity_flip.c, GravityFlip.cs). The stage
 * is two copies facing each other across the horizontal line through the orb's centre. Hits on the orb (a circle, its
 * hitbox swept from last frame) charge it by strength; at SB_ORB_CHARGE every fighter is mirrored across that line
 * (SB_FC_MIRROR), and the host draws the match upside down from then on (set_view_flip), so everyone falls "up" onto
 * the other copy on screen. The next full charge turns it back. The orb then rests SB_ORB_COOLDOWN frames. */
#define SB_ORB_CHARGE             60.0f
#define SB_ORB_LAG_K              0.5f    /* hitlag as for half the hit's damage */
#define SB_ORB_HIT_CD             20u
#define SB_ORB_COOLDOWN           600u
#define SB_ORB_QUAKE              30u
#define SB_ORB_FLIP_SFX           0x5D
#define SB_ORB_ECB_PAD            1.0f    /* clearance kept from the surface a fighter is mirrored to */
#define SB_MS_WAIT                0x0Eu   /* Wait .. KneeBend: standing, walking, dashing, running */
#define SB_MS_KNEE_BEND           0x18u
#define SB_MS_JUMP_B              0x1Au
#define SB_MS_SQUAT               0x27u   /* Squat .. Landing */
#define SB_MS_LANDING             0x2Au
#define SB_MS_DOWN_BOUND_U        0xB7u   /* DownBoundU, DownWaitU, DownDamageU */
#define SB_MS_DOWN_DAMAGE_U       0xB9u
#define SB_MS_DOWN_BOUND_D        0xBFu   /* DownBoundD, DownWaitD, DownDamageD */
#define SB_MS_DOWN_DAMAGE_D       0xC1u
#define SB_MS_BURY                0x126u  /* Bury, BuryWait, BuryJump */
#define SB_MS_BURY_WAIT           0x127u
#define SB_MS_BURY_JUMP           0x128u

/* A counter's value (SbHostOps.set_counter): 0 none; else tenths of a second ("2.0" .. "0.1") in the yellow of a worn
 * crumble, or with SB_COUNTER_WHOLE a whole number 1..99; SB_COUNTER_WHITE and SB_COUNTER_AMBER pick its colour. */
#define SB_COUNTER_VALUE          0x03FFu
#define SB_COUNTER_WHOLE          0x8000u
#define SB_COUNTER_WHITE          0x4000u
#define SB_COUNTER_AMBER          0x2000u

#define SB_HDR_FLAG_TITLE_CARD 0x0001u
#define SB_NO_INDEX            0xFFFFu

typedef enum SbBehaviourKind {
    SB_BH_NONE      = 0,
    SB_BH_MOVE      = 1, /* handled by native HSD joint animation */
    SB_BH_SPIN      = 2, /* handled by native HSD joint animation */
    SB_BH_CRUMBLE   = 3,
    SB_BH_BOUNCE    = 4,
    SB_BH_CONVEYOR  = 5,
    SB_BH_BREAKABLE = 6,
    SB_BH_SWING     = 7, /* handled by native HSD joint animation (baked) or the live pool */
    SB_BH_PENDULUM  = 8,
    SB_BH_SEESAW    = 9,
    SB_BH_BRIDGE    = 10,
    SB_BH_CANNON    = 11,
    SB_BH_LOOP      = 12, /* drawn by the live pool along its path (a looping animation, like move) */
    SB_BH_TOPPLE    = 13,
    SB_BH_PORTAL    = 14,
    SB_BH_VINE      = 15,
    SB_BH_LOG       = 16,
    SB_BH_SAND      = 17,
    SB_BH_CRATER    = 18,
    SB_BH_BUMPER    = 19,
    SB_BH_ORB       = 20,
    SB_BH_COUNT     = 21,
} SbBehaviourKind;

typedef enum SbObjectKind {
    SB_OBJ_FLIPPER = 0,
    SB_OBJ_ITEM    = 1,
} SbObjectKind;

typedef enum SbPhase {
    SB_PHASE_IDLE    = 0,
    SB_PHASE_SHAKING = 1,
    SB_PHASE_GONE    = 2,
    SB_PHASE_FALLING = 3, /* worn crumble: falling without collision, still drawn */
    SB_PHASE_GROWING = 4, /* worn crumble: back and solid, unfolding to its full width */
    SB_PHASE_TIPPING = 5, /* topple: falling over about its foot, without collision */
    SB_PHASE_DOWN    = 6, /* topple: lying flat, solid, until it rises */
    SB_PHASE_RISING  = 7, /* topple: swinging back up without collision */
} SbPhase;

typedef struct SbBehaviourDesc {
    uint8_t  kind;       /* SbBehaviourKind */
    uint8_t  flags;
    uint16_t group_idx;  /* coll_data line group index (SB_NO_INDEX if none) */
    uint16_t jobj_idx;   /* parent joint index in map gobj 6 (SB_NO_INDEX if static) */
    uint16_t period;     /* breakable and crumble: respawn frames (0 -> SB_REGROW_FRAMES) */
    float    x, y;       /* world-space centre */
    float    w, h;       /* shape dimensions */
    float    rot;        /* rotation in radians */
    float    param_a;    /* bounce power or conveyor speed; pendulum: starting angle (degrees); crumble: frames of
                          * wear to fall (0: the classic 90-frame crumble) */
    float    param_b;    /* pendulum: length (centre to the pivot straight above it at rest); worn crumble: wear per
                          * point of downward hit strength (0: hits don't wear it) */
} SbBehaviourDesc;

typedef struct SbObjectDesc {
    uint8_t  kind;       /* SbObjectKind */
    uint8_t  item_kind;  /* ItemKind 0..34 */
    uint16_t jobj_idx;   /* anchor joint index in map gobj 6 (for flippers) */
    uint16_t period;     /* respawn frames (0 -> SB_DEFAULT_ITEM_RESPAWN) */
    uint16_t reserved;
    float    x, y;
} SbObjectDesc;

typedef struct SbBehaviourState {
    SbBehaviourDesc desc;
    uint8_t  phase;      /* SbPhase */
    uint8_t  pad[3];
    uint16_t timer;      /* frames in current phase */
    uint16_t cooldown;   /* bounce debounce frames */
    float    fall_y;     /* accumulated fall offset for crumbling shapes */
    /* Pendulum: angle from hanging straight down (radians, counter-clockwise), angular speed, the push a hit
     * gives once the hitstop ends, frames frozen after a hit, the port of the last fighter to hit it (immune to
     * it; 0xFF none), and per fighter slot (port * 2 + Nana) the frames until it can hit it or be hit by it. */
    float    theta;
    float    omega;
    float    pending_w;
    uint8_t  hitstop;
    uint8_t  owner;
    uint8_t  hit_cd[SB_PEND_SLOTS];  /* worn crumble too: frames until that fighter's hits wear it again */
    uint8_t  hurt_cd[SB_PEND_SLOTS];
    /* Worn crumble: frames since the match started (its shake), the countdown last sent (0: none, else tenths of a
     * second of standing left) and the tint last sent (0: plain). */
    uint16_t age;
    uint16_t counter;
    uint32_t tint;
    /* Seesaw (theta, omega and hit_cd above too): per fighter slot, the vertical speed while airborne (for the
     * landing kick), which slots are airborne (bit per slot), the set knockback of a launch waiting for the hazard
     * callback (0 none) and the frames until that fighter can be launched again. */
    float    last_vy[SB_PEND_SLOTS];
    uint16_t air_mask;
    uint8_t  launch_kb[SB_PEND_SLOTS];
    uint8_t  launch_cd[SB_PEND_SLOTS];
    uint8_t  pad3[2];
} SbBehaviourState;

/* A rope bridge: its planks (behaviour indices, left to right), the nodes between them (rest and current, x and y,
 * speeds), the strain per plank, the mode (0 intact, 1 snapped, 2 reeling), the snapped plank, the frames left in
 * the mode, which planks collide, where the reel started, and per fighter slot the landing and launch state. */
typedef struct SbBridgeState {
    uint8_t  n;                                  /* planks (0: no bridge) */
    uint8_t  mode;
    int8_t   brk;
    uint8_t  pad;
    uint16_t timer;
    uint16_t coll_on;
    uint8_t  member[SB_BRIDGE_MAX_PLANKS];
    uint16_t over[SB_BRIDGE_MAX_PLANKS];
    float    rx[SB_BRIDGE_MAX_PLANKS + 1], ry[SB_BRIDGE_MAX_PLANKS + 1];
    float    x[SB_BRIDGE_MAX_PLANKS + 1], y[SB_BRIDGE_MAX_PLANKS + 1];
    float    vx[SB_BRIDGE_MAX_PLANKS + 1], vy[SB_BRIDGE_MAX_PLANKS + 1];
    float    sx[SB_BRIDGE_MAX_PLANKS + 1], sy[SB_BRIDGE_MAX_PLANKS + 1];
    float    len[SB_BRIDGE_MAX_PLANKS];
    float    last_vy[SB_PEND_SLOTS];
    uint16_t air_mask;
    uint8_t  launch_kb[SB_PEND_SLOTS];
    uint8_t  launch_cd[SB_PEND_SLOTS];
    uint8_t  atk_cd[SB_PEND_SLOTS];
    uint8_t  pad2[2];
} SbBridgeState;

/* A quicksand pit: its segments (behaviour indices, left to right), its nodes' rest positions and depths below them,
 * and per fighter slot the frames on the sand, of immunity and stuck, whether it was on the sand last frame, how deep
 * it was there, where a stuck fighter is held, and its bury state (0, 1 in Bury or BuryWait, 2 in BuryJump) and the
 * facing saved as it was buried. */
typedef struct SbSandState {
    uint8_t  n;
    uint8_t  pad[3];
    uint8_t  member[SB_SAND_MAX_SEGS];
    float    rx[SB_SAND_MAX_SEGS + 1], ry[SB_SAND_MAX_SEGS + 1], d[SB_SAND_MAX_SEGS + 1];
    uint16_t trap[SB_PEND_SLOTS], immune[SB_PEND_SLOTS], stuck[SB_PEND_SLOTS];
    uint8_t  on_sand[SB_PEND_SLOTS], buried[SB_PEND_SLOTS];
    int8_t   face[SB_PEND_SLOTS];
    float    last_frac[SB_PEND_SLOTS], pin_x[SB_PEND_SLOTS];
} SbSandState;

/* Crater Field's ground: its segments (behaviour indices, left to right), the switch (behaviour index + 1, 0 none),
 * its nodes' rest positions, how deep each can be dug (the shallower segment beside it), how deep it is and is being
 * dug to, the holes (bit k: segment k), per fighter slot its vertical speed last frame while airborne and its dig
 * cooldown, whether it refills and the switch's cooldown, the RNG and the buried items (kind | 0x80 while buried). */
typedef struct SbCraterState {
    uint8_t  n, sw, regen, sw_cd;
    uint8_t  member[SB_CRATER_MAX_SEGS];
    float    rx[SB_CRATER_MAX_SEGS + 1], ry[SB_CRATER_MAX_SEGS + 1], dmax[SB_CRATER_MAX_SEGS + 1];
    float    d[SB_CRATER_MAX_SEGS + 1], tgt[SB_CRATER_MAX_SEGS + 1];
    uint64_t holes;
    float    last_vy[SB_PEND_SLOTS];
    uint8_t  cd[SB_PEND_SLOTS];
    uint32_t rng;
    uint8_t  bur_xb[SB_CRATER_BURIED], bur_depth[SB_CRATER_BURIED], bur_kind[SB_CRATER_BURIED];
    uint8_t  pad[2];
} SbCraterState;

typedef struct SbObjectState {
    SbObjectDesc desc;
    void*    live_gobj;  /* spawned flipper or item HSD_GObj* (NULL if waiting to respawn) */
    uint16_t timer;      /* respawn countdown frames */
    uint16_t pad;
} SbObjectState;

typedef struct SbStageState {
    uint16_t behav_count;
    uint16_t obj_count;
    uint16_t flags;
    uint16_t title_age;  /* frame counter for title card (0..SB_TITLE_DURATION) */
    char     name[24];   /* sanitized ASCII stage name for title card */
    SbBehaviourState behaviours[SB_MAX_BEHAVIOURS];
    SbObjectState    objects[SB_MAX_OBJECTS];
    SbBridgeState    bridges[SB_MAX_BRIDGES];
    /* Portals: per fighter slot, where its feet were last frame (seen: valid) and the frames until a portal takes it
     * again. */
    float    portal_lx[SB_PEND_SLOTS], portal_ly[SB_PEND_SLOTS];
    uint8_t  portal_seen[SB_PEND_SLOTS];
    uint8_t  portal_cd[SB_PEND_SLOTS];
    /* Vines: per fighter slot, the vine it holds (SB_VINE_NONE: none), the frames until it can grab one again and
     * until its attacks push one again, its grip's distance from the pivot and its hand's height above its feet. */
    uint8_t  vine_of[SB_PEND_SLOTS];
    uint8_t  vine_cd[SB_PEND_SLOTS];
    uint8_t  vine_atk_cd[SB_PEND_SLOTS];
    float    vine_r[SB_PEND_SLOTS];
    float    vine_hand[SB_PEND_SLOTS];
    SbSandState sands[SB_MAX_SANDS];
    SbCraterState crater;
    /* Gravity Flip's orb: its charge, rest and rumble frames, whether gravity is reversed, who charged it last and
     * per fighter slot the frames until its hits count again. */
    float    orb_charge;
    uint16_t orb_cooldown;
    uint8_t  orb_quake, orb_flipped, orb_owner;
    uint8_t  orb_cd[SB_PEND_SLOTS];
} SbStageState;

typedef struct SbHitboxSnapshot {
    float x, y, radius;     /* radius as the game uses it (times the fighter's size unless absolute) */
    float prev_x, prev_y;   /* last frame's position: the hitbox sweeps from there */
    float damage;
    int32_t angle;          /* degrees, 361 = Sakurai angle */
    int32_t kbg, bkb;
    uint8_t index;          /* which of the fighter's hitboxes (for its hit sound) */
} SbHitboxSnapshot;

typedef struct SbFighterSnapshot {
    void*    gobj;
    float    x, y;
    bool     grounded;
    bool     state_owns_pos;
    int32_t  floor_group; /* coll_data line group index under fighter, or -1 */
    uint8_t  hitbox_count;
    SbHitboxSnapshot hitboxes[SB_MAX_HITBOXES];
    uint8_t  slot;        /* port * 2 + (Nana ? 1 : 0), < SB_PEND_SLOTS */
    uint8_t  port;
    bool     shield;      /* shield up: shield_x, shield_y, shield_r are its bubble */
    float    shield_x, shield_y, shield_r;
    bool     on_ledge;    /* hanging on a ledge (cliff catch, wait, getup, attack, roll or jump) */
    float    facing;      /* +1 facing right, -1 left */
    float    weight;      /* the fighter's weight attribute (Mario 100) */
    float    vel_y;       /* its own vertical speed (units per frame) */
    bool     idle;        /* standing still (Wait) */
    /* Appended for the stages that move fighters (cannons, portals, vines, quicksand, gravity flip). */
    float    vel_x;       /* its own horizontal speed (airborne), or its ground speed (grounded) */
    float    mid_y;       /* the height of the middle of its body (world units) */
    bool     damaged;     /* in a damage state (DamageHi1 .. DamageFlyRoll) */
    bool     busy;        /* dead or reviving, on a ledge, grabbing or grabbed: the stage leaves it alone */
    uint8_t  jumps_used;
    uint8_t  jumps_max;
    uint32_t pressed;     /* buttons pressed this frame (the game's HSD_Pad bits) */
    float    stick_x, stick_y; /* control stick, -1..1 */
    float    percent;
    /* Appended. */
    uint16_t motion;      /* its motion state id (SB_MS_*) */
    uint32_t held;        /* buttons held (the game's HSD_Pad bits) */
    /* Appended. */
    float    kb_vel_y;    /* its knockback's vertical speed (a meteor's slam into the ground) */
} SbFighterSnapshot;

/* What a stage does to a fighter (SbHostOps.command_fighter); flags says which fields apply, in this order. */
#define SB_FC_FALL    0x01u /* put it in Fall (airborne, no action) */
#define SB_FC_SHIFT   0x02u /* move it by dx, dy as a teleport (its last positions move too, so it sweeps nothing) */
#define SB_FC_VEL     0x04u /* set its own speed to vx, vy (its ground speed to vx when grounded) and clear knockback */
#define SB_FC_FACING  0x08u /* face facing (+1 right, -1 left) */
#define SB_FC_JUMPS   0x10u /* jumps used at most jumps (gives back its double jump) */
#define SB_FC_SLOW    0x20u /* its own and ground speed times scale this frame (quicksand) */
#define SB_FC_TURN    0x40u /* its own speed and its knockback (x, y) times the matrix turn (x' = t0 x + t1 y,
                             * y' = t2 x + t3 y; portals) */
#define SB_FC_REFRESH 0x80u /* if helpless (FallSpecial), put it in Fall, keeping its own speed and knockback exactly */
#define SB_FC_ADDVEL  0x100u /* add vx, vy to its own speed (after the rest; a jump off a vine) */
#define SB_FC_BURY    0x200u /* bury it (the game's pitfall entry; grounded only) */
#define SB_FC_MODEL_FACING 0x400u /* turn its model to its facing (after FACING; out of a bury, which faces the camera) */
#define SB_FC_MIRROR  0x800u /* mirror it across y = dy / 2 (its height kept clear of the surface by its ECB plus vx), its
                              * vertical speeds turned round; standing, it falls, its ground speed kept (gravity flip) */
#define SB_PAD_A      0x0100u /* HSD_Pad bits the stages read */
#define SB_PAD_B      0x0200u
#define SB_PAD_X      0x0400u
#define SB_PAD_Y      0x0800u
#define SB_PAD_L      0x0040u
#define SB_PAD_R      0x0020u
#define SB_PAD_Z      0x0010u
typedef struct SbFighterCommand {
    uint32_t flags;
    float    dx, dy;
    float    vx, vy;
    float    facing;
    float    scale;
    uint8_t  jumps;
    uint8_t  pad[3];
    /* Appended. */
    float    turn[4];
} SbFighterCommand;

/* One of a fighter's hurtboxes: a capsule from a to b in world units. */
typedef struct SbHurtCapsule {
    float ax, ay, bx, by, radius;
} SbHurtCapsule;

/* A stage hit on a fighter (the game's lbColl_80008D30_arg1 fields): damage, angle in degrees as the stage hit
 * reads it (mirrored by the victim's facing), knockback growth and set knockback. */
typedef struct SbStageHit {
    int32_t damage, angle, kbg, wdsk;
    /* Appended: a sound the host plays with the hit (0: only the hit's own). */
    int32_t sfx;
} SbStageHit;

typedef struct SbItemStatus {
    bool  alive;
    bool  held;
    float x, y;
} SbItemStatus;

/* Host callbacks abstracted so the engine can be unit-tested standalone AND wired to Melee Unlocked. */
typedef struct SbHostOps {
    void  (*set_group_enabled)(void* ctx, uint16_t group_idx, bool enabled);
    void  (*set_joint_hidden)(void* ctx, uint16_t jobj_idx, bool hidden);
    void  (*set_joint_offset)(void* ctx, uint16_t jobj_idx, float dx, float dy);
    void  (*apply_bounce)(void* ctx, void* fighter_gobj, float vel_y);
    void  (*apply_conveyor)(void* ctx, void* fighter_gobj, float dx, float dy);
    void* (*spawn_flipper)(void* ctx, uint16_t jobj_idx, float x, float y);
    void* (*spawn_item)(void* ctx, uint8_t item_kind, float x, float y);
    void  (*query_item)(void* ctx, void* item_gobj, SbItemStatus* out);
    void  (*update_title_card)(void* ctx, const char* name, uint8_t alpha, bool visible);
    /* Pendulum: turn the shape about its pivot (px, py) by theta radians (counter-clockwise). */
    void  (*set_joint_rotation)(void* ctx, uint16_t jobj_idx, float px, float py, float theta);
    /* A fighter's hitbox hit a stage object: hitlag for it (as for a hit on an item; lag_damage 0: none) and the
     * hitbox's hit sound. */
    void  (*attacker_hit)(void* ctx, void* fighter_gobj, uint8_t hitbox, int32_t lag_damage);
    /* A stage object hit a raised shield at (x, y): shield damage, pushback away from push_dir (-1 or +1). */
    void  (*shield_hit)(void* ctx, void* fighter_gobj, int32_t damage, float push_dir, float x, float y);
    /* Pendulum: a new fighter (port) hit it last and owns it, so it cannot hurt them: the host shows their costume
     * colour and stock icon on the shape. */
    void  (*set_owner)(void* ctx, uint16_t jobj_idx, void* fighter_gobj, uint8_t port);
    /* Worn crumble: the shape's colour over its texture, 0 the plain material, else 0x01RRGGBB (SbPoolLive.tint). */
    void  (*set_tint)(void* ctx, uint16_t jobj_idx, uint32_t rgb);
    /* Worn crumble: the shape keeps being drawn but stops (solid = false) or starts colliding. NULL: the host
     * hides the shape with set_group_enabled instead. */
    void  (*set_solid)(void* ctx, uint16_t group_idx, bool solid);
    /* A stage sound (the game's common sound ids). */
    void  (*play_sound)(void* ctx, int32_t sfx);
    /* Appended. Worn crumble regrowing, bridge planks stretching: the shape's width times sx about its centre. */
    void  (*set_joint_scale)(void* ctx, uint16_t jobj_idx, float sx);
    /* Worn crumble: the countdown under the shape, 0 none, else tenths of a second (shown as "2.0" .. "0.1"). */
    void  (*set_counter)(void* ctx, uint16_t jobj_idx, uint16_t tenths);
    /* A camera subject the stage moves (index 0..SB_MAX_CAMERAS-1): framed around (x, y) by ext either way while
     * active, left out of the framing otherwise. */
    void  (*set_camera)(void* ctx, uint8_t idx, bool active, float x, float y, float ext);
    /* Move, stop, turn or slow a fighter (SbFighterCommand). */
    void  (*command_fighter)(void* ctx, void* fighter_gobj, const SbFighterCommand* cmd);
    /* Appended. An item dropped as the game drops one (enemies too: the item-drop spawner) at (x, y), rising at vy;
     * NULL when the item limit is reached (asked again later). */
    void* (*spawn_drop)(void* ctx, uint8_t item_kind, float x, float y, float vy);
    /* Appended. Gravity Flip: draw the match upside down across y = axis2 / 2 (flipped), every frame; on a change the
     * host mirrors the camera there too. quake: frames of rumble left. */
    void  (*set_view_flip)(void* ctx, bool flipped, float axis2, uint8_t quake);
} SbHostOps;

#define SB_MAX_CAMERAS 4u

#if defined(_WIN32)
#define SB_API __declspec(dllexport)
#else
#define SB_API
#endif

/* Parse big-endian SBB2 table into host-endian SbStageState. Returns total loaded entries, or -1 on error. */
SB_API int sb_load_table(SbStageState* st, const uint8_t* data, uint32_t len);

/* Advance behaviours, objects, and title card by one 60 Hz frame. */
SB_API void sb_step_frame(SbStageState* st, const SbFighterSnapshot* fighters, uint32_t fighter_count,
                          const SbHostOps* ops, void* ctx);

/* How far a swing or pendulum shape hangs below its pivot (b: the behaviour's length; 0 or not a number: the
 * default), within SB_PEND_MIN_LENGTH..SB_PEND_MAX_LENGTH. The pivot is straight above the shape's centre. */
static inline float sb_hang_length(uint8_t kind, float b) {
    if (!(b == b) || b == 0.0f) return kind == SB_BH_SWING ? SB_DEFAULT_SWING_LENGTH : SB_DEFAULT_PEND_LENGTH;
    return b < SB_PEND_MIN_LENGTH ? SB_PEND_MIN_LENGTH : b > SB_PEND_MAX_LENGTH ? SB_PEND_MAX_LENGTH : b;
}

/* A swing's angle (radians, counter-clockwise) at a frame: a (degrees either way, 0: the default) times a sine of
 * the period (0 or 1: the default). Baked the same way (hsdtool/Bake.cs MoverAnim). */
static inline float sb_swing_angle(float a, uint16_t period, uint32_t frame) {
    if (!(a == a) || a == 0.0f) a = SB_DEFAULT_SWING_ANGLE;
    if (a > 180.0f) a = 180.0f;
    if (a < -180.0f) a = -180.0f;
    uint32_t p = period >= 2u ? period : SB_DEFAULT_SWING_PERIOD;
    float t = (float)(frame % p) / (float)p;
    return a * (3.14159265f / 180.0f) * sinf(t * 2.0f * 3.14159265f);
}

/* A spin's turn (radians, counter-clockwise; clockwise when flags has SB_SPIN_FLAG_CW) at a frame: once per period
 * (0 or 1: 360 frames). With SB_SPIN_FLAG_EASE it waits SB_SPIN_EASE_DELAY frames, then speeds up evenly over
 * SB_SPIN_EASE_RAMP frames to its full speed (Barrel Roll, melee-physics-stages tools/physics_stages/barrel_roll.c). */
static inline float sb_spin_turn(uint16_t period, uint8_t flags, uint32_t frame) {
    uint32_t p = period >= 2u ? period : 360u;
    float ph; /* half frames of full-speed turning, within one turn (2p half frames) */
    if (flags & SB_SPIN_FLAG_EASE) {
        if (frame <= SB_SPIN_EASE_DELAY) {
            ph = 0.0f;
        } else {
            uint32_t f = frame - SB_SPIN_EASE_DELAY;
            if (f < SB_SPIN_EASE_RAMP) ph = (float)f * (float)f / (float)SB_SPIN_EASE_RAMP;
            else ph = (float)((2u * f - SB_SPIN_EASE_RAMP) % (2u * p));
        }
    } else {
        ph = (float)(2u * (frame % p));
    }
    float turn = ph / (float)(2u * p) * 2.0f * 3.14159265f;
    return (flags & SB_SPIN_FLAG_CW) ? -turn : turn;
}

/* A loop shape's offset from where it is drawn at a frame: Randall's path (Rope Bridge's cloud). It travels a
 * rectangle once every period frames (0 or 1: at SB_LOOP_DEFAULT_SPEED units a frame): along its top edge by a
 * (+ left, - right), down by b, back along the bottom, then up. */
#define SB_LOOP_DEFAULT_SPEED 0.5f
#define SB_LOOP_MAX_SIZE      1000.0f
static inline void sb_loop_offset(float a, float b, uint16_t period, uint32_t frame, float* dx, float* dy) {
    *dx = *dy = 0.0f;
    if (!(a == a) || !(b == b)) return;
    float w = a < 0.0f ? -a : a, h = b < 0.0f ? -b : b, sx = a < 0.0f ? 1.0f : -1.0f, sy = b < 0.0f ? 1.0f : -1.0f;
    if (w > SB_LOOP_MAX_SIZE) w = SB_LOOP_MAX_SIZE;
    if (h > SB_LOOP_MAX_SIZE) h = SB_LOOP_MAX_SIZE;
    float per = 2.0f * (w + h);
    if (per < 0.01f) return;
    uint32_t p = period >= 2u ? period : (uint32_t)(per / SB_LOOP_DEFAULT_SPEED + 0.5f);
    if (p < 2u) p = 2u;
    float d = (float)(frame % p) / (float)p * per;
    if (d < w) { *dx = sx * d; return; }
    d -= w;
    if (d < h) { *dx = sx * w; *dy = sy * d; return; }
    d -= h;
    if (d < w) { *dx = sx * (w - d); *dy = sy * h; return; }
    d -= w;
    *dy = sy * (h - (d < h ? d : h));
}

/* A topple shape's pivot: the bottom corner on the side it falls to (w, h, rot: the shape's size and rotation in
 * radians; right: it falls to the right, clockwise). */
static inline void sb_topple_pivot(float x, float y, float w, float h, float rot, bool right, float* px, float* py) {
    float lx = (right ? 0.5f : -0.5f) * w, ly = -0.5f * h, c = cosf(rot), s = sinf(rot);
    *px = x + lx * c - ly * s;
    *py = y + lx * s + ly * c;
}

/* Pendulum hurt test, for the host's per-fighter stage hazard callback: whether a pendulum moving fast enough
 * touches one of the fighter's hurtboxes. On a hit, fills *out, starts that fighter's cooldown and returns true.
 * facing: the fighter's facing (+1 right), since a stage hit launches backwards from it. */
SB_API bool sb_pendulum_contact(SbStageState* st, uint8_t slot, uint8_t port, bool shield, float facing,
                                const SbHurtCapsule* caps, uint32_t cap_count, SbStageHit* out);

/* Seesaw and rope bridge launch, for the same stage hazard callback: whether a seesaw or bridge flung this fighter
 * (slot) up. On a launch,
 * fills *out (straight up, set knockback by how fast the end rose) and returns true, once. */
SB_API bool sb_seesaw_launch(SbStageState* st, uint8_t slot, SbStageHit* out);

/* Where a pendulum's pivot is: straight above its shape's centre (at rest), its length away. */
SB_API void sb_pendulum_pivot(const SbBehaviourDesc* d, float* px, float* py);

/* Compute title card alpha (0..255) for a given frame age (0..179); 0 outside range. */
SB_API uint8_t sb_title_alpha(uint32_t age);

/* Attaching the Stage Builder to a host stage (its OnInit calls one of these, MU_NATIVE builds only):
 * sb_attach_runtime(6) on Battlefield, (3) on Final Destination; sb_attach_runtime_host for the other hosts (SbHost),
 * whose mover gobj's code may not bind (SB_ATTACH_BIND) or re-sync (SB_ATTACH_SYNC) its collision links itself. */
#define SB_ATTACH_BIND 1u
#define SB_ATTACH_SYNC 2u
void sb_attach_runtime(int mover_map_id);
void sb_attach_runtime_host(int mover_map_id, int host, unsigned flags);

#endif /* GR_STAGEBUILDER_H */
