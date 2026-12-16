// Escaloplab printer 00003 (the workshop's own test printer)
#include "../variants/220-bowden.h"
#if ESCALOP_VARIANT_STAGE == 0
  // 1.9.6: the piezo nozzle sensor is fitted (on the Z endstop input, D15): probe, Z safe homing at the bed centre,
  // 3x3 auto bed leveling (G29), Z offset by babystepping (Configuration.h, ESCALOPLAB_PIEZO_PROBE)
  #define ESCALOPLAB_PIEZO_PROBE
#endif
#if ESCALOP_VARIANT_STAGE == 1
  // 1.9.1: X, Y and Z are TMC2208s at 1/16 like every v80 (1.8.1-1.9.0 had Z on a DRV8825 at 1/32, 800 steps/mm),
  // so no driver settings of its own.
  // 1.9.3: the Mega's A1 pin (X DIR) is damaged (only ~2.3 V high, even with no driver: X always turned one way),
  // so the X driver and motor sit in the RAMPS E1 socket, which this single-extruder printer doesn't use.
  #define X_STEP_PIN    36
  #define X_DIR_PIN     34
  #define X_ENABLE_PIN  30
  // 1.9.4: Z homes onto the piezo sensor (on the Z endstop input), which needs a firm tap: both touches at full
  // speed. 1.9.5 (owner: "way faster"): 20 mm/s (was 10; 4 then 1 before 1.9.4), Z acceleration 300 mm/s^2 so it
  // reaches that speed within 1.5 mm. 1.9.8 tried 30 mm/s: Z shook so hard it set off the piezo by itself, so
  // 1.9.9 is back at 20 mm/s (the speed that worked), editable on the LCD (Motion > Z tap speed, 1-40, not saved)
  // so the owner can find the ideal value. Z acceleration 100 mm/s^2 so Z starts gently (its jolt set off the
  // piezo too). Z top speed 40 so tap speeds up to 40 can be tried.
  #undef HOMING_FEEDRATE_MM_M
  #define HOMING_FEEDRATE_MM_M { (50*60), (50*60), (23*60) }   // 1.9.20: 23 mm/s, the owner's ideal tap speed
  #undef DEFAULT_MAX_FEEDRATE
  #define DEFAULT_MAX_FEEDRATE { 200, 200, 40, 50 }
  #undef DEFAULT_MAX_ACCELERATION
  #define DEFAULT_MAX_ACCELERATION { 2000, 2000, 100, 5000 }
  #undef Z_PROBE_FEEDRATE_FAST
  #define Z_PROBE_FEEDRATE_FAST (23*60)   // homing with the probe and G29 use this too (1.9.20: owner's ideal 23)
  #undef Z_PROBE_FEEDRATE_SLOW
  #define Z_PROBE_FEEDRATE_SLOW Z_PROBE_FEEDRATE_FAST
  // 1.9.6: lift 5 mm before homing X/Y (the nozzle is the probe: never drag it), and up again once Z is homed:
  // 10 mm, 30 mm from 1.9.12 (owner)
  #define Z_HOMING_HEIGHT  5
  #define Z_AFTER_HOMING  30
  // 1.9.21: leveling taps start 3 mm above the bed (was 5): less motor running before each tap, so less vibration
  // to set off the piezo. Homing backs off 3 mm between its taps too.
  #undef Z_CLEARANCE_BETWEEN_PROBES
  #define Z_CLEARANCE_BETWEEN_PROBES 3
  #undef Z_CLEARANCE_MULTI_PROBE
  #define Z_CLEARANCE_MULTI_PROBE 3
  // 1.9.8: G29 probes only the 4 corners (2 x 2 grid). 1.9.12: over the piezos, measured by the owner with Move Axis:
  // back ones at X 12 / X 180, Y 176. The grid is a rectangle, so X 12 to 180 at the front too (front Y stays 10).
  #undef GRID_MAX_POINTS_X
  #define GRID_MAX_POINTS_X 2
  #define PROBING_MARGIN_LEFT   12                  // X 12
  #define PROBING_MARGIN_RIGHT  (X_BED_SIZE - 180)  // X 180
  #define PROBING_MARGIN_FRONT  10                  // Y 10
  #define PROBING_MARGIN_BACK   (Y_BED_SIZE - 176)  // Y 176
  // 1.9.12: Z homes where leveling starts (its first point, front left), over a piezo
  #undef Z_SAFE_HOMING_X_POINT
  #define Z_SAFE_HOMING_X_POINT 12
  #undef Z_SAFE_HOMING_Y_POINT
  #define Z_SAFE_HOMING_Y_POINT 10
  #undef ESCALOPLAB_VARIANT
  #define ESCALOPLAB_VARIANT "00003"
  #undef ESCALOPLAB_VARIANT_LABEL
  #define ESCALOPLAB_VARIANT_LABEL " (00003)"
#endif
#if ESCALOP_VARIANT_STAGE == 2
  #undef HOMING_BUMP_DIVISOR
  #define HOMING_BUMP_DIVISOR { 2, 2, 1 }   // 1.9.4: the second Z touch at full speed too (a slow touch can't trigger the piezo)
  #undef HOMING_BUMP_MM
  #define HOMING_BUMP_MM      { 5, 5, 3 }   // 1.9.5: 3 mm back off so the second touch gets up to speed
#endif
