# Verification

## Executed host checks

- Pure C core assertions compiled with Clang C11, `-Wall -Wextra -Werror`, AddressSanitizer and UndefinedBehaviorSanitizer: passed.
- Digital smoke against production decoder, serializer, parser, classifier and statistics, including a real host CSV write/read: `276000123456789 38.4 C Im Richtbereich`; ID-only fixture writes no row; `n=1 mean=38.4 C`.
- Production reader compiled against the installed official 1.4.3 SDK: passed.
- Throwaway host adapter exercised production reader: 20 start/cancel cycles, ignored progress/foreign protocol callbacks, one-shot result, unexpected payload-size rejection, 31-February rejection and leap-day acceptance: passed. This is not RF or Furi/RTOS proof.
- Production persistence compiled against SDK 1.4.3; ASan/UBSan recovery/failure-injection suite passed. Test-only adapter uses private real host files and destination-delete/copy/source-delete replacement, not atomic POSIX rename. Covers strict metadata, backup/staging conflicts, tombstones, numeric paging, truncated CSV, rollback and uncertain writes.
- Throwaway native-scene adapter executed production scene handlers and production storage/core modules: acceptance, pairing, discard, save deduplication, wrong chip, history, rename/species, delete cancellation/confirmation, verified-rollback retry and uncertain-write retry prohibition passed. Native GUI and RFID boundaries were replaced only in this host driver; no display or RF claim.
- Full `ufbt` build and `APPCHK` passed: Target 7, API 87.1, no unknown imports. Artifact: `dist/pet_temp_logger.fap`; SDK 1.4.3 and uFBT 0.2.6.

## Device startup verification and fix

After qFlipper released the serial port, upload and launch succeeded on the test device. The device CLI reports official firmware 1.4.3, commit `8622f1a2`.

The user then reported `microSD fehlt oder nicht lesbar`. Actual app storage was readable but empty. A CLI mkdir of the existing app root with a trailing slash returned `Storage error: invalid name/path`. Startup used `APP_DATA_PATH("")`, which ends in `/`; it now uses `STORAGE_APP_DATA_PATH_PREFIX` for root creation. The test adapter now rejects trailing-slash mkdir like firmware: the startup assertion failed before the production fix and the full sanitized storage suite passed afterward.

The corrected FAP was built, uploaded and launched. Device reads confirmed `/ext/apps_data/pet_temp_logger/pets` exists and `settings.ff` contains the complete version-1 record with `DisclaimerAccepted: true` and `Complete: true`. No user data was deleted and no firmware flashed. The CLI connection was closed after inspection.

## Signal quality and beeps

A throwaway probe on the test device (USB connected, no chip present) measured the reader input for 15 s and 30 s. The analog input already swings over its full range on noise and the SDK reported 7 false `SenseStart` events, so neither amplitude nor SDK sensing can drive the beep. Edge coherence on the 128-us grid stayed at or below 0.133 over 283 windows with at least 120 edges (median about 0.056), also while beeping every 300 ms. The threshold is 0.25. An FDX-B frame the SDK can decode needs edges within 60 us of nominal spacing, which corresponds to a coherence above about 0.6 (calculated, not measured on a chip).

Version 1.1 passed the API 87.1 build/import check and the three sanitized host suites. A throwaway host driver ran the production scenes, storage and decoder with simulated chips: assignment by chip ID across two pets, unknown chip to saved reading without a second scan, discard/back, missing temperature, invalid clock, write failure with retry, and the beep rate per level. On the test device, screen captures show the new main menu, the scan view and the pet menu; a 10 s scan without a chip stayed at `Kein Signal`, and ten scan/cancel cycles completed. No reading was saved on the device.

The same sources pass the build/import check for firmware 1.5.1 (API 88.2). The firmware's RFID, speaker, timer and LF worker sources used here are identical in 1.4.3 and 1.5.1. The 1.5.1 build has not been run on a device.

The loudness of the beep, and levels 1 to 5 with a real chip, are unverified.

## Scan activity feedback (superseded by signal quality)

Native `sequence_blink_start_cyan` starts scanning and blocking `sequence_blink_stop` ends it, using an app-owned notification record. The initial activity-only implementation was corrected to consume the same real SDK sense events as the official reader: SenseStart -> yellow, SenseCardStart -> green, SenseEnd/CardEnd -> cyan. A lock-free atomic latest state crosses from worker to app thread; the dedicated one-slot completed-reading queue is unchanged. Screen/LED updates occur on state changes at the 100-ms app tick, never inside the worker callback.

Build and API 87.1 import check passed; the updated FAP was uploaded and launched on the test device. Actual framebuffer captures via device RPC show the complete `Chip suchen` view with `ASK-Scan aktiv`, then the species selection after Back, then the scan view again after OK. One scan cancellation/restart completed on the physical device without a blocked join. Captures: `build/scan-current.png`, `build/scan-cancelled.png`, `build/scan-restarted.png`. RPC connections were closed; no profile or reading was saved by the verification commands.

The LED's physical light output was not observed by camera. A real chip read and all other UI surfaces remain unverified.

Signal-feedback correction: ASan/UBSan reader tests passed, covering SDK sensing transitions, 1,000 progress cycles both before and after a queued completion (without losing the reading or its receive timestamp), foreign protocol rejection, 20 cancellation/restart cycles, and no stale result after restart. This adapter checks production reader logic, not physical RF.

The corrected FAP passed the API 87.1 build/import check and was deployed. A real scan was started using an unsaved form, cancelled, restarted and cancelled again; the form was discarded without creating a profile. Actual device screen captures: `build/signal-feedback-scan.png` and `build/signal-feedback-return.png`. No real SenseCardStart/green transition was observed in this device smoke; real chip recognition remains unverified.

## Remaining hardware limits

Successful physical RF decoding, other native 128x64 views, SD-removal/power-loss recovery and repeated worker lifecycle stress remain unverified. The user's reported absence of a chip result is not resolved by scan activity feedback.

Physical acceptance requires compatible official firmware, writable test microSD, supported thermo FDX-B chip and a second ID. Run first-start/back/accept/restart, duplicate pairing, discard/save/repeated OK, wrong chip, 20 scan cancellations followed by built-in RFID use, bidirectional history including equal timestamps, rename/species/delete isolation, missing/removed SD and interrupted `.new`/`.bak`/tombstone recovery. Compare ID and rounded temperature to built-in Read ASK. Use a separate test data set, not unrelated user data.
