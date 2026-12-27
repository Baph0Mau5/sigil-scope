# Sub-GHz (not built)

sigil-scope dedicates its ESP32-S3 to cell towers only, by the owner's rule (2026-12-27), so the Sub-GHz part
was taken out of the build. It is kept here for another firmware: a CC1101 OOK receiver and an SX1262 power
meter (main/cc1101.c, main/sx1262rx.c), the hop loop and burst finder (main/subghz.c), the OOK decoders
(main/pulses.c: Princeton/EV1527, PWM, PPM, Manchester) and the keyed ID hash (main/idhash.c, SipHash-2-4,
so no replayable code is ever logged). The PC tests are in test/. It was written against sigil-scope's
board.h, config.h, out.h, sdlog.h, drive.h and gps.h, which would need their Sub-GHz fields back.
