// Escaloplab printer 00003 (the workshop's own test printer)
#include "../variants/220-bowden.h"
#if ESCALOP_VARIANT_STAGE == 0
  // 1.9.22 (Dec 2026): the piezo nozzle sensor (1.9.6-1.9.21) is replaced by a fixed probe mounted 50 mm behind
  // the nozzle and 7 mm to its right (owner), on the same Z endstop input (Y-MAX plug, D15). Probe, 3x3 bed
  // leveling (G29), Z safe homing at the bed centre; set the Z offset with babystepping or M851 Z, then M500.
  #define ESCALOPLAB_PROBE
  #define ESCALOPLAB_PROBE_OFFSET { 7, 50, 0 }
#endif
#if ESCALOP_VARIANT_STAGE == 1
  // 1.9.1: X, Y and Z are TMC2208s at 1/16 like every v80 (1.8.1-1.9.0 had Z on a DRV8825 at 1/32, 800 steps/mm),
  // so no driver settings of its own.
  // 1.9.3: the Mega's A1 pin (X DIR) is damaged (only ~2.3 V high, even with no driver: X always turned one way),
  // so the X driver and motor sit in the RAMPS E1 socket, which this single-extruder printer doesn't use.
  #define X_STEP_PIN    36
  #define X_DIR_PIN     34
  #define X_ENABLE_PIN  30
  // Lift 5 mm before homing X/Y (never drag the probe over the bed), and 30 mm once Z is homed (owner, 1.9.12)
  #define Z_HOMING_HEIGHT  5
  #define Z_AFTER_HOMING  30
  #undef ESCALOPLAB_VARIANT
  #define ESCALOPLAB_VARIANT "00003"
  #undef ESCALOPLAB_VARIANT_LABEL
  #define ESCALOPLAB_VARIANT_LABEL " (00003)"
#endif
