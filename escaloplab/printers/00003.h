// Escaloplab printer 00003 (the workshop's own test printer)
#include "../variants/220-bowden.h"
#if ESCALOP_VARIANT_STAGE == 1
  // 1.8.1: one of its A4988s was faulty, so Z is on a DRV8825 (all 3 jumpers = 1/32, 800 steps/mm);
  // X, Y and E stay A4988 at 1/16 like every v80. The firmware's steps beat the saved ones (standard build).
  #undef Z_DRIVER_TYPE
  #define Z_DRIVER_TYPE DRV8825
  #undef DEFAULT_AXIS_STEPS_PER_UNIT
  #define DEFAULT_AXIS_STEPS_PER_UNIT { 80, 80, 800, 93 }
  #undef ESCALOPLAB_MICROSTEP_INFO
  #define ESCALOPLAB_MICROSTEP_INFO "XYE 1/16 Z 1/32"
  #undef ESCALOPLAB_VARIANT
  #define ESCALOPLAB_VARIANT "00003"
  #undef ESCALOPLAB_VARIANT_LABEL
  #define ESCALOPLAB_VARIANT_LABEL " (00003)"
#endif
