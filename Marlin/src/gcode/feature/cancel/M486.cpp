/**
 * Marlin 3D Printer Firmware
 * Copyright (c) 2020 MarlinFirmware [https://github.com/MarlinFirmware/Marlin]
 *
 * Based on Sprinter and grbl.
 * Copyright (c) 2011 Camiel Gubbels / Erik van der Zalm
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "../../../inc/MarlinConfig.h"

#if ENABLED(CANCEL_OBJECTS)

#include "../../gcode.h"
#include "../../../feature/cancel_object.h"

/**
 * M486: A simple interface to cancel objects
 *
 *   T[count] : Reset objects and/or set the count
 *   S<index> : Start an object with the given index
 *   P<index> : Cancel the object with the given index
 *   U<index> : Un-cancel object with the given index
 *   C        : Cancel the current object (the last index given by S<index>)
 *   S-1      : Start a non-object like a brim or purge tower that should always print
 */
void GcodeSuite::M486() {

  #if ENABLED(ESCALOPLAB_CANCEL_OBJECTS_TFT)
    // TripleF3D 1.9.24: the slicer (Orca) names each object with "M486 A<name>" right after "M486 S<n>". The name
    // isn't a number, so its capital letters would be read as more parameters: an "S", "C", "P", "T" or "U" in a
    // name could pick, skip or reset objects. A line that has a name only sets (S, given before the name) and names.
    // Lines for the touch screen's "Skip object" list (escaloplab/tft24):
    //   TF3D:OBJ <index> <name>                          the slicer named an object
    //   TF3D:OBJS <count> <active, -1 none> <skipped>    after T/P/U/C, and for a plain "M486" (skipped: hex mask)
    // Found in the raw line (a name like "3DBenchy" would pass for "A3" plus more letters to the parser)
    const char *name = nullptr;
    for (const char *c = parser.command_ptr + 1; *c; ++c)
      if (*c == 'A' && c[-1] == ' ') { name = c + 1 + (c[1] == '"'); break; }  // RRF style: A"name"
    if (name) {
      // an S before the name ("M486 S2 A<name>") still selects the object
      for (const char *c = parser.command_ptr; c < name - 1; ++c)
        if (*c == 'S' && (NUMERIC(c[1]) || c[1] == '-')) { cancelable.set_active_object(atoi(c + 1)); break; }
      if (cancelable.active_object >= 0) {
        SERIAL_ECHOPGM("TF3D:OBJ ", cancelable.active_object);
        SERIAL_CHAR(' ');
        for (uint8_t i = 0; i < 24 && name[i] > ' ' && name[i] != '*' && name[i] != '"'; ++i) SERIAL_CHAR(name[i]);
        SERIAL_EOL();
      }
      return;
    }
    const bool report = !parser.seen("STPUC") || parser.seen("TPUC");
  #endif

  if (parser.seen('T')) {
    cancelable.reset();
    cancelable.object_count = parser.intval('T', 1);
  }

  if (parser.seenval('S'))
    cancelable.set_active_object(parser.value_int());

  if (parser.seen('C')) cancelable.cancel_active_object();

  if (parser.seenval('P')) cancelable.cancel_object(parser.value_int());

  if (parser.seenval('U')) cancelable.uncancel_object(parser.value_int());

  #if ENABLED(ESCALOPLAB_CANCEL_OBJECTS_TFT)
    if (report) {
      SERIAL_ECHOPGM("TF3D:OBJS ", cancelable.object_count, " ", cancelable.active_object, " ");
      SERIAL_PRINT(cancelable.canceled, PrintBase::Hex);
      SERIAL_EOL();
    }
  #endif
}

#endif // CANCEL_OBJECTS
