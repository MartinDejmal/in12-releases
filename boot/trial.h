#ifndef IN12_TRIAL_H
#define IN12_TRIAL_H

#include <stdint.h>

#define TRIAL_SECTOR_SIZE 0x1000u
#define TRIAL_APP_START 0x1000u
#define TRIAL_BACKUP_START 0x80000u
#define TRIAL_LEGACY_SIZE 495920u
#define TRIAL_JOURNAL_START 0xfa000u
#define TRIAL_ATTEMPTS 3u
#define TRIAL_CONFIRM_INDEX 3u
#define TRIAL_ROLLBACK_INDEX 4u
#define TRIAL_CONFIRM_VALUE 0x434f4e46u
#define TRIAL_ERASED 0xffffffffu

#ifdef __cplusplus
extern "C" {
#endif

/* check returns -1 on read error, 0 on CRC mismatch, 1 on match.
 * Other operations return 1 on success, 0 on error.
 * mark verifies the written word, copy verifies
 * the complete sector. copy may skip a sector whose contents already agree. */
int trial_check(uint32_t address, uint32_t length, uint32_t crc);
int trial_copy(uint32_t source, uint32_t destination);
int trial_read(uint32_t *five_words);
int trial_mark(uint32_t index, uint32_t value);

/* The caller may launch the app at 0x1000 only on a successful return.
 * CRCs are zlib CRC32 of application bytes only. For the trial image,
 * bytes 0x1010 through 0x1017 are treated as zero. Legacy CRC is raw. */
static inline int trial_boot(uint32_t app_size, uint32_t app_crc, uint32_t legacy_crc) {
    uint32_t journal[5];
    const uint32_t legacy_length = TRIAL_LEGACY_SIZE - TRIAL_APP_START;
    if (!trial_read(journal)) return 0;

    if (journal[TRIAL_ROLLBACK_INDEX] == TRIAL_ERASED) {
        int checked = 0;
        if (app_size > TRIAL_APP_START && app_size <= TRIAL_BACKUP_START &&
            app_size != TRIAL_LEGACY_SIZE && (app_size & 3u) == 0)
            checked = trial_check(TRIAL_APP_START, app_size - TRIAL_APP_START, app_crc);
        if (checked < 0) return 0;
        if (checked == 1) {
            if (journal[TRIAL_CONFIRM_INDEX] == TRIAL_CONFIRM_VALUE) return 1;
            for (uint32_t slot = 0; slot < TRIAL_ATTEMPTS; ++slot) {
                /* A partially programmed attempt is already spent. */
                if (journal[slot] == TRIAL_ERASED) {
                    if (trial_check(TRIAL_BACKUP_START + TRIAL_APP_START,
                                    legacy_length, legacy_crc) != 1) return 0;
                    return trial_mark(slot, 0);
                }
            }
        }
    }

    /* A completed restoration also survives every subsequent reset. */
    const int legacy = trial_check(TRIAL_APP_START, legacy_length, legacy_crc);
    if (legacy < 0) return 0;
    if (legacy == 1)
        return journal[TRIAL_ROLLBACK_INDEX] != TRIAL_ERASED || trial_mark(TRIAL_ROLLBACK_INDEX, 0);
    if (trial_check(TRIAL_BACKUP_START + TRIAL_APP_START, legacy_length, legacy_crc) != 1) return 0;
    /* Commit to rollback before touching any live application sector. */
    if (journal[TRIAL_ROLLBACK_INDEX] == TRIAL_ERASED &&
        !trial_mark(TRIAL_ROLLBACK_INDEX, 0)) return 0;

    for (uint32_t offset = TRIAL_APP_START; offset < TRIAL_LEGACY_SIZE;
         offset += TRIAL_SECTOR_SIZE) {
        if (!trial_copy(TRIAL_BACKUP_START + offset, offset)) return 0;
    }
    return trial_check(TRIAL_APP_START, legacy_length, legacy_crc) == 1;
}

#ifdef __cplusplus
}
#endif
#endif
