/**
 * TripleF3D 1.9.24: print previews on the touch screen for files on the printer's SD card.
 *
 * The BTT TFT24 can read previews only from its own storage; the printer's card (every Wi-Fi/website upload) is
 * reached only through Marlin. So the screen asks with "M9130 <path>" (the same short path it gives M23) and the
 * printer sends the slicer's 70x70 preview: the BTT "classic" block at the very start of the file
 *   ;00460046            (width, height in hex)
 *   ;<280 hex digits>    x 70 rows (RGB565, 4 digits per pixel)
 * as
 *   TF3D:TH <row> <280 hex digits>   x 70
 *   TF3D:THEND <1 sent | 0 no preview, or busy>
 *
 * Only when nothing is printing and no file is open (a print, a pause, a Wi-Fi upload): sending takes about a
 * second, and the printer's loop waits for the serial port meanwhile, which a running print can't afford.
 * Reads the file with its own file object: the print file and the card reader's state aren't touched. No RAM
 * kept (the file object lives on the stack while it runs).
 */
#include "../inc/MarlinConfig.h"

#if ENABLED(ESCALOPLAB_TFT_PREVIEW)

#include "escaloplab_thumb.h"
#include "../sd/cardreader.h"
#include "../MarlinCore.h"

static constexpr uint8_t THUMB_SIZE = 70;

static bool is_hex(const int16_t c) { return NUMERIC(c) || WITHIN(c, 'a', 'f') || WITHIN(c, 'A', 'F'); }

void escaloplab_send_thumb(const char *path) {
  bool sent = false;

  if (path && *path && card.isMounted() && !card.isFileOpen() && !printingIsActive()) {
    MediaFile *dir = nullptr;
    const char * const fname = card.diveToFile(false, dir, path);
    MediaFile f;
    if (fname && dir && f.open(dir, fname, O_READ)) {
      char head[9];
      if (f.read(head, 9) == 9 && strncmp_P(head, PSTR(";00460046"), 9) == 0) {
        sent = true;
        for (uint8_t row = 0; row < THUMB_SIZE && sent; ++row) {
          int16_t c;
          do c = f.read(); while (c >= 0 && c != ';');       // the end of the last line and the next ';'
          if (c < 0) { sent = false; break; }
          SERIAL_ECHOPGM("TF3D:TH ", row);
          SERIAL_CHAR(' ');
          for (uint16_t i = 0; i < THUMB_SIZE * 4U; ++i) {
            c = f.read();
            if (!is_hex(c)) { sent = false; break; }
            SERIAL_CHAR(char(c));
          }
          SERIAL_EOL();
          hal.watchdog_refresh();
        }
      }
      f.close();
    }
  }

  SERIAL_ECHOLNPGM("TF3D:THEND ", int(sent));
}

#endif // ESCALOPLAB_TFT_PREVIEW
