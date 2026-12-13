// TripleF3D part: a v80 still on the 20x4 text LCD (RepRapDiscount Smart Controller), built before v1.9.
// No BTT TFT24: no second serial port, the Z endstop stays on the Z-MIN plug (D18).
// Include it from the printer's file (escaloplab/printers/<serial>.h) after its variant.
#if ESCALOP_VARIANT_STAGE == 1
  #undef TRIPLEF3D_TFT24
#endif
