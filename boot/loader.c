/* ESP8266 ROM-stage loader for the laboratory rollback image.
 * Application segment loading follows eboot (Ivan Grokhotkov, 2015–2016),
 * BSD-3-Clause; see docs/loader.md for the full permissive license notice.
 */
#include <stddef.h>
#include <stdint.h>
#include "trial.h"
#include "trial_config.h"

extern int SPIRead(uint32_t address, void *dest, size_t size);
extern int SPIWrite(uint32_t address, void *src, size_t size);
extern int SPIEraseSector(uint32_t sector);
extern void ets_wdt_enable(void);
extern void ets_putc(char c);
extern void software_reset(void);

#define SECTOR_SIZE TRIAL_SECTOR_SIZE
#define ACTIVE_START TRIAL_APP_START
#define BACKUP_START (TRIAL_BACKUP_START + ACTIVE_START)
#define BACKUP_END TRIAL_JOURNAL_START
#define JOURNAL TRIAL_JOURNAL_START
#define STAGING_END 0x300000u
#define OTA_MAX_SIZE 0x7c000u
#if APP_SIZE > OTA_MAX_SIZE
#error Trial application exceeds the reserved application extent
#endif
#ifdef IN12_ROM_MOCK
static uint32_t rtc_command[32];
static volatile uint32_t reset_register;
extern void mock_application_jump(uint32_t entry);
extern void mock_reset_wait(void);
#define RTC_COMMAND rtc_command
#define RESET_REGISTER reset_register
#else
#define RTC_COMMAND ((volatile uint32_t *)0x60001200u)
#define RESET_REGISTER (*(volatile uint32_t *)0x60000700u)
#endif
#define LEGACY_SIZE TRIAL_LEGACY_SIZE
#ifdef IN12_ROM_MOCK
#define WDT_FEED ((void)0)
#else
#define WDT_FEED (*(volatile uint32_t *)0x60000914u = 0x73u)
#endif

/* No C runtime initializes .bss. SPIRead initializes every consumed byte. */
static uint32_t sector[SECTOR_SIZE / sizeof(uint32_t)];

static uint32_t core_crc(uint32_t crc, const uint8_t *bytes, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        crc ^= (uint32_t)bytes[i] << 24;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 0x80000000u) ? 0x04c11db7u : 0u);
    }
    return crc;
}

static uint32_t raw_crc(uint32_t crc, uint32_t count) {
    const uint8_t *bytes = (const uint8_t *)sector;
    for (uint32_t i = 0; i < count; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return crc;
}

/* Check the exact original file including its ROM stage, without normalization. */
static int verify_legacy(uint32_t address) {
    uint32_t crc = 0xffffffffu;
    for (uint32_t offset = 0; offset < LEGACY_SIZE; offset += SECTOR_SIZE) {
        uint32_t count = LEGACY_SIZE - offset;
        if (count > SECTOR_SIZE) count = SECTOR_SIZE;
        WDT_FEED;
        if (SPIRead(address + offset, sector, (count + 3u) & ~3u)) return -1;
        crc = raw_crc(crc, count);
    }
    return ~crc == LEGACY_FULL_CRC;
}

int trial_check(uint32_t address, uint32_t length, uint32_t expected) {
    if (!length || (address & 3u) ||
        !((address == ACTIVE_START && length <= TRIAL_BACKUP_START - ACTIVE_START) ||
          (address == BACKUP_START && length <= BACKUP_END - BACKUP_START)))
        return -1;

    if (address == BACKUP_START && length == LEGACY_SIZE - ACTIVE_START)
        return verify_legacy(TRIAL_BACKUP_START);

    const int application = address == ACTIVE_START && length == APP_SIZE - ACTIVE_START;
    uint32_t crc = 0xffffffffu, core = 0xffffffffu, declared = 0;
    if (application) {
        if (SPIRead(0, sector, SECTOR_SIZE)) return -1;
        core = core_crc(core, (const uint8_t *)sector, SECTOR_SIZE);
    }
    while (length) {
        uint32_t count = length > SECTOR_SIZE ? SECTOR_SIZE : length;
        WDT_FEED;
        if (SPIRead(address, sector, (count + 3u) & ~3u)) return -1;
        if (application && address == ACTIVE_START) {
            // Arduino's two image-integrity words depend on the sector-0 image.
            if (sector[4] != APP_SIZE) return 0;
            declared = sector[5];
            sector[4] = sector[5] = 0;
        }
        if (application) core = core_crc(core, (const uint8_t *)sector, count);
        crc = raw_crc(crc, count);
        address += count;
        length -= count;
    }
    WDT_FEED;
    return ~crc == expected && (!application || core == declared);
}

static int copy_sector(uint32_t source, uint32_t destination) {
    uint32_t verified[32];
    WDT_FEED;
    if (SPIRead(source, sector, SECTOR_SIZE)) return 0;

    // Idempotent on a restarted rollback; already restored sectors need not be erased.
    int equal = 1;
    for (unsigned offset = 0; offset < SECTOR_SIZE && equal; offset += sizeof(verified)) {
        if (SPIRead(destination + offset, verified, sizeof(verified))) return 0;
        for (unsigned i = 0; i < sizeof(verified) / sizeof(verified[0]); ++i)
            if (verified[i] != sector[offset / sizeof(uint32_t) + i]) equal = 0;
    }
    if (equal) return 1;

    WDT_FEED;
    if (SPIEraseSector(destination / SECTOR_SIZE)) return 0;
    WDT_FEED;
    if (SPIWrite(destination, sector, SECTOR_SIZE)) return 0;
    // ROM may modify its write buffer. Compare against freshly read source bytes.
    if (SPIRead(source, sector, SECTOR_SIZE)) return 0;
    for (unsigned offset = 0; offset < SECTOR_SIZE; offset += sizeof(verified)) {
        WDT_FEED;
        if (SPIRead(destination + offset, verified, sizeof(verified))) return 0;
        for (unsigned i = 0; i < sizeof(verified) / sizeof(verified[0]); ++i)
            if (verified[i] != sector[offset / sizeof(uint32_t) + i]) return 0;
    }
    return 1;
}

int trial_copy(uint32_t source, uint32_t destination) {
    if ((destination & (SECTOR_SIZE - 1)) || destination < ACTIVE_START ||
        destination >= BACKUP_END - TRIAL_BACKUP_START ||
        source != destination + TRIAL_BACKUP_START)
        return 0;
    return copy_sector(source, destination);
}

int trial_read(uint32_t *five_words) {
    WDT_FEED;
    return SPIRead(JOURNAL, five_words, 5u * sizeof(uint32_t)) == 0;
}

int trial_mark(uint32_t index, uint32_t value) {
    uint32_t old;
    if (index >= 5u) return 0;
    uint32_t address = JOURNAL + index * sizeof(uint32_t);
    WDT_FEED;
    if (SPIRead(address, &old, sizeof(old))) return 0;
    if (old == value) return 1;
    uint32_t write_value = value;
    if ((old & value) != value || SPIWrite(address, &write_value, sizeof(write_value))) return 0;
    WDT_FEED;
    return SPIRead(address, &old, sizeof(old)) == 0 && old == value;
}

/* Stock eboot and Arduino Update use this 128-byte RTC command. */
static int read_ota_command(uint32_t *source, uint32_t *size) {
    uint32_t command[32];
    for (unsigned i = 0; i < 32; ++i) command[i] = RTC_COMMAND[i];
    if ((command[0] & 0xfffff000u) != 0xeb001000u || command[1] != 1u ||
        core_crc(0xffffffffu, (const uint8_t *)command, 124) != command[31]) return 0;
    *source = command[2];
    *size = command[4];
    return command[3] == 0 && *size >= 0x1020u && *size <= OTA_MAX_SIZE &&
           (*size & 15u) == 0 && *source == STAGING_END - ((*size + 4095u) & ~4095u);
}

static void clear_ota_command(void) {
    RTC_COMMAND[0] = 0;
    RTC_COMMAND[31] = 0;
}

/* The ordinary in12-lab image has a stock, two-segment bootloader. */
static int verify_lab(uint32_t source, uint32_t size) {
    uint32_t crc = 0xffffffffu, declared = 0;
    volatile uint32_t marker[8];
    marker[0] = 0x32314e49u; marker[1] = 0x3156482du;
    marker[2] = 0x4c2d302eu; marker[3] = 0x4c41434fu;
    marker[4] = 0x2d31492du; marker[5] = 0x2d42414cu;
    marker[6] = 0x4d314d34u; marker[7] = 0;
    const volatile uint8_t *marker_bytes = (const volatile uint8_t *)marker;
    unsigned match = 0;
    for (uint32_t offset = 0; offset < size; offset += SECTOR_SIZE) {
        uint32_t count = size - offset;
        if (count > SECTOR_SIZE) count = SECTOR_SIZE;
        WDT_FEED;
        if (SPIRead(source + offset, sector, count)) return 0;
        if (offset == 0 && sector[0] != 0x400202e9u) return 0;
        if (offset == ACTIVE_START) {
            if (sector[0] != 0x400205e9u || sector[4] != size) return 0;
            declared = sector[5];
            sector[4] = sector[5] = 0;
        }
        crc = core_crc(crc, (const uint8_t *)sector, count);
        if (offset >= ACTIVE_START && match < 29u) {
            const uint8_t *bytes = (const uint8_t *)sector;
            for (unsigned i = 0; i < count && match < 29u; ++i) {
                if (bytes[i] == marker_bytes[match]) ++match;
                else match = bytes[i] == marker_bytes[0] ? 1u : 0u;
            }
        }
    }
    return crc == declared && match == 29u;
}

static int verify_ota(uint32_t source, uint32_t size) {
    return (size == LEGACY_SIZE && verify_legacy(source) == 1) || verify_lab(source, size);
}

/* Return the exact verified image extent, or zero on failure. */
static uint32_t boot_prepare(void) {
    uint32_t journal[5], source, size;
    if (!trial_read(journal)) return 0;
    if (journal[TRIAL_CONFIRM_INDEX] == TRIAL_CONFIRM_VALUE &&
        journal[TRIAL_ROLLBACK_INDEX] == TRIAL_ERASED &&
        read_ota_command(&source, &size)) {
        if (verify_ota(source, size)) {
            for (uint32_t offset = ACTIVE_START; offset < size; offset += SECTOR_SIZE)
                if (!copy_sector(source + offset, offset)) return 0;
            if (!copy_sector(source, 0) || !verify_ota(0, size)) return 0;
            clear_ota_command();
            ets_putc('R');
            return size;
        }
    }
    // Never leave an unaccepted request pending for a later confirmed boot.
    clear_ota_command();
    if (!trial_boot(APP_SIZE, APP_CRC, LEGACY_CRC) || !trial_read(journal)) return 0;
    if (journal[TRIAL_ROLLBACK_INDEX] != TRIAL_ERASED) {
        if (verify_legacy(TRIAL_BACKUP_START) != 1 ||
            !copy_sector(TRIAL_BACKUP_START, 0) || verify_legacy(0) != 1) return 0;
        clear_ota_command();
        ets_putc('R');
        return LEGACY_SIZE;
    }
    return APP_SIZE;
}

typedef struct {
    uint8_t magic, segments, flash_mode, flash_size_freq;
    uint32_t entry;
} ImageHeader;

typedef struct {
    uint32_t address, size;
} SegmentHeader;

/* Both accepted application formats are the regular e9 image from offset 0x1000.
 * The validated CRC already covers the complete image. Check all segment bounds
 * before copying RAM, so no malformed segment can overwrite this loader.
 */
static int load_application(uint32_t limit) {
    ImageHeader image;
    if (SPIRead(ACTIVE_START, &image, sizeof(image)) || image.magic != 0xe9u ||
        !image.segments || image.segments > 16u || image.flash_mode != 2u ||
        image.flash_size_freq != 0x40u || image.entry < 0x40100000u ||
        image.entry >= 0x4010c000u) return 0;

    int entry_loaded = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint32_t pos = ACTIVE_START + sizeof(image);
        for (unsigned i = 0; i < image.segments; ++i) {
            SegmentHeader segment;
            if (pos > limit - sizeof(segment) || SPIRead(pos, &segment, sizeof(segment))) return 0;
            pos += sizeof(segment);
            if (segment.size > limit - pos) return 0;
            uint32_t end = segment.address + segment.size;
            if (end < segment.address) return 0;
            if (segment.address == 0x40200000u + pos) {
                // Cached flash is mapped from its original address, like eboot.
            } else if ((segment.address >= 0x40100000u && end <= 0x4010c000u) ||
                       (segment.address >= 0x3ffe8000u && end <= 0x3fffc000u)) {
                if (image.entry >= segment.address && image.entry < end) entry_loaded = 1;
                WDT_FEED;
                if (pass && SPIRead(pos, (void *)(uintptr_t)segment.address, segment.size)) return 0;
            } else {
                return 0;
            }
            pos += segment.size;
        }
        if (!entry_loaded) return 0;
    }
    WDT_FEED;
#ifdef IN12_ROM_MOCK
    mock_application_jump(image.entry);
#else
    __asm__ volatile("" ::: "memory");
    __asm__ volatile("mov.n a1, %0\n"
                     "mov.n a3, %1\n"
                     "jx a3\n" : : "r" (0x3ffffff0u), "r" (image.entry));
#endif
    __builtin_unreachable();
}

int main(void) {
    WDT_FEED;
    const uint32_t size = boot_prepare();
    // The verified stock eboot is now on flash for subsequent resets. Launch
    // its application with the same handoff as eboot, without relying on reset.
    if (size && load_application(size)) __builtin_unreachable();
    ets_putc('!');
    // A failed check or interrupted restoration will be reconsidered on reset.
    // Never launch an unverified application. Leave watchdog active.
    // ROM software reset is also used after flashing by Espressif's stub.
    // Retain eboot's direct reset request and watchdog if ROM reset returns.
    software_reset();
    ets_wdt_enable();
    RESET_REGISTER |= 0x80000000u;
#ifdef IN12_ROM_MOCK
    mock_reset_wait();
#endif
    for (;;) {}
}
