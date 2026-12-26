// Escaloplab v80 part: 300 x 300 bed (printable 290 x 290; the 220 bed prints 190 x 190 from 1.9.24)
#if ESCALOP_VARIANT_STAGE == 1
  #undef X_BED_SIZE
  #undef Y_BED_SIZE
  #define X_BED_SIZE 290
  #define Y_BED_SIZE 290
#endif
