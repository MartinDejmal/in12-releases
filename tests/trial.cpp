#include "../boot/trial.h"
#include <assert.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {
constexpr uint32_t appSize = 0x68030;
constexpr uint32_t legacyRounded = (TRIAL_LEGACY_SIZE + TRIAL_SECTOR_SIZE - 1) & ~(TRIAL_SECTOR_SIZE - 1);
constexpr uint32_t copyCount = (legacyRounded - TRIAL_APP_START) / TRIAL_SECTOR_SIZE;
constexpr uint32_t flashSize = TRIAL_JOURNAL_START + 2 * TRIAL_SECTOR_SIZE;
std::vector<uint8_t> flash(flashSize);
std::vector<uint8_t> original;
uint32_t appCrc, legacyCrc;
unsigned eraseCount, copies, checkedLength;
int failMark, failCopy;
enum class Cut { none, before, partial, erased, complete };
Cut cutMark, cutCopy;
bool failRead;
uint32_t failCheck;

uint32_t crc32(uint32_t address, uint32_t size, bool normalize = false) {
    static uint32_t table[256];
    if (!table[1]) {
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t value = i;
            for (unsigned j = 0; j < 8; ++j)
                value = (value >> 1) ^ ((value & 1u) ? 0xedb88320u : 0u);
            table[i] = value;
        }
    }
    uint32_t value = 0xffffffffu;
    for (uint32_t i = 0; i < size; ++i) {
        const uint8_t byte = normalize && i >= 16 && i < 24 ? 0 : flash[address + i];
        value = (value >> 8) ^ table[(value ^ byte) & 255u];
    }
    return value ^ 0xffffffffu;
}

uint32_t word(unsigned index) {
    uint32_t value;
    memcpy(&value, &flash[TRIAL_JOURNAL_START + 4 * index], sizeof(value));
    return value;
}

void powerOn() {
    copies = 0;
    failMark = failCopy = -1;
    failCheck = flashSize;
    cutMark = cutCopy = Cut::none;
    failRead = false;
}

void setup() {
    std::fill(flash.begin(), flash.end(), 0xff);
    for (uint32_t i = 0; i < appSize; ++i) flash[i] = (i * 13 + 19) & 255;
    for (uint32_t i = 0; i < TRIAL_LEGACY_SIZE; ++i)
        flash[TRIAL_BACKUP_START + i] = (i * 7 + 41) & 255;
    // Data beyond the completed journal sector must survive.
    flash.back() = 0x27;
    appCrc = crc32(TRIAL_APP_START, appSize - TRIAL_APP_START, true);
    legacyCrc = crc32(TRIAL_BACKUP_START + TRIAL_APP_START,
                     TRIAL_LEGACY_SIZE - TRIAL_APP_START);
    original = flash;
    eraseCount = checkedLength = 0;
    powerOn();
}

bool boot() { return trial_boot(appSize, appCrc, legacyCrc) == 1; }

void assertProtected() {
    assert(std::equal(original.begin(), original.begin() + TRIAL_APP_START, flash.begin()));
    assert(std::equal(original.begin() + legacyRounded, original.begin() + TRIAL_JOURNAL_START,
                      flash.begin() + legacyRounded));
    assert(std::equal(original.begin() + TRIAL_JOURNAL_START + 20, original.end(),
                      flash.begin() + TRIAL_JOURNAL_START + 20));
}

void assertLegacy() {
    assert(word(TRIAL_ROLLBACK_INDEX) != TRIAL_ERASED);
    assert(std::equal(flash.begin() + TRIAL_APP_START, flash.begin() + legacyRounded,
                      flash.begin() + TRIAL_BACKUP_START + TRIAL_APP_START));
    assertProtected();
    unsigned previousEraseCount = eraseCount;
    powerOn();
    assert(boot());
    assert(copies == 0 && eraseCount == previousEraseCount);
}
}

extern "C" int trial_check(uint32_t address, uint32_t length, uint32_t crc) {
    assert(address + length <= flash.size());
    checkedLength = length;
    if (address == failCheck) {
        failCheck = flashSize;
        return -1;
    }
    const bool normalize = address == TRIAL_APP_START && length == appSize - TRIAL_APP_START;
    return crc32(address, length, normalize) == crc;
}

extern "C" int trial_read(uint32_t* five_words) {
    if (failRead) return 0;
    for (unsigned i = 0; i < 5; ++i) five_words[i] = word(i);
    return 1;
}

extern "C" int trial_mark(uint32_t index, uint32_t value) {
    assert(index < 5);
    assert(word(index) == TRIAL_ERASED);
    const Cut cut = int(index) == failMark ? cutMark : Cut::none;
    if (cut == Cut::before) return 0;
    if (cut == Cut::partial) value |= 0xffff0000u;
    memcpy(&flash[TRIAL_JOURNAL_START + index * 4], &value, sizeof(value));
    return cut == Cut::none;
}

extern "C" int trial_copy(uint32_t source, uint32_t destination) {
    assert(destination >= TRIAL_APP_START && destination < legacyRounded);
    assert(!(destination % TRIAL_SECTOR_SIZE));
    assert(source == TRIAL_BACKUP_START + destination);
    assert(word(TRIAL_ROLLBACK_INDEX) != TRIAL_ERASED);
    const Cut cut = int(copies++) == failCopy ? cutCopy : Cut::none;
    auto src = flash.begin() + source;
    auto dest = flash.begin() + destination;
    if (std::equal(src, src + TRIAL_SECTOR_SIZE, dest)) return 1;
    if (cut == Cut::before) return 0;
    ++eraseCount;
    std::fill(dest, dest + TRIAL_SECTOR_SIZE, 0xff);
    if (cut == Cut::erased) return 0;
    const uint32_t length = cut == Cut::partial ? TRIAL_SECTOR_SIZE / 2 : TRIAL_SECTOR_SIZE;
    std::copy(src, src + length, dest);
    return cut == Cut::none;
}

int main() {
    setup();
    // CRC conformance known answer: ASCII 123456789.
    const char* known = "123456789";
    memcpy(&flash[0], known, 9);
    assert(crc32(0, 9) == 0xcbf43926u);
    setup();
    assert(boot());
    assert(checkedLength == TRIAL_LEGACY_SIZE - TRIAL_APP_START);
    assert(word(0) == 0 && word(1) == TRIAL_ERASED);
    assert(boot() && word(1) == 0);
    assert(boot() && word(2) == 0);
    assert(eraseCount == 0);
    assert(boot());
    assertLegacy();

    setup();
    assert(boot());
    assert(trial_mark(TRIAL_CONFIRM_INDEX, TRIAL_CONFIRM_VALUE));
    for (unsigned i = 0; i < 5; ++i) assert(boot());
    assert(word(1) == TRIAL_ERASED && eraseCount == 0);
    flash[TRIAL_APP_START + 24] ^= 0x20;
    assert(boot());
    assertLegacy();

    setup();
    assert(boot());
    failMark = TRIAL_CONFIRM_INDEX;
    cutMark = Cut::partial;
    assert(!trial_mark(TRIAL_CONFIRM_INDEX, TRIAL_CONFIRM_VALUE));
    powerOn();
    assert(boot() && word(1) == 0);
    assert(boot() && word(2) == 0);
    assert(boot());
    assertLegacy();

    for (Cut cut : {Cut::before, Cut::partial, Cut::complete}) {
        setup();
        failMark = 0;
        cutMark = cut;
        assert(!boot() && eraseCount == 0);
        powerOn();
        assert(boot());
        assert(word(0) == 0 || word(0) == 0xffff0000u);
        assert((word(1) == 0) == (cut != Cut::before));
    }

    for (Cut cut : {Cut::before, Cut::partial, Cut::complete}) {
        setup();
        flash[TRIAL_APP_START] ^= 1;
        failMark = TRIAL_ROLLBACK_INDEX;
        cutMark = cut;
        assert(!boot() && !eraseCount);
        powerOn();
        assert(boot());
        assertLegacy();
    }

    // Interrupt at first, middle or last sector; resume with already restored sectors intact.
    for (Cut cut : {Cut::before, Cut::erased, Cut::partial, Cut::complete}) {
        for (uint32_t position : {0u, copyCount / 2, copyCount - 1}) {
            setup();
            flash[TRIAL_APP_START] ^= 1;
            failCopy = int(position);
            cutCopy = cut;
            assert(!boot());
            assertProtected();
            const unsigned spent = eraseCount;
            powerOn();
            assert(boot());
            const unsigned repeated = (cut == Cut::erased || cut == Cut::partial) ? 1u : 0u;
            assert(eraseCount <= copyCount + repeated);
            assert(eraseCount >= spent);
            assertLegacy();
        }
    }

    setup();
    failRead = true;
    assert(!boot() && word(0) == TRIAL_ERASED && eraseCount == 0);
    powerOn();
    assert(boot());

    setup();
    flash[TRIAL_APP_START] ^= 1;
    flash[TRIAL_BACKUP_START + TRIAL_APP_START] ^= 1;
    assert(!boot() && word(TRIAL_ROLLBACK_INDEX) == TRIAL_ERASED && eraseCount == 0);
    // Repair the damaged backup and retry rollback.
    flash[TRIAL_BACKUP_START + TRIAL_APP_START] ^= 1;
    assert(boot());
    assertLegacy();

    setup();
    flash[TRIAL_APP_START] ^= 1;
    failCheck = TRIAL_BACKUP_START + TRIAL_APP_START;
    assert(!boot() && eraseCount == 0);
    assert(boot());
    assertLegacy();

    setup();
    failCheck = TRIAL_APP_START;
    assert(!boot() && flash == original);
    assert(boot());

    setup();
    failCheck = TRIAL_BACKUP_START + TRIAL_APP_START;
    assert(!boot() && flash == original);
    flash[TRIAL_BACKUP_START + TRIAL_APP_START] ^= 1;
    assert(!boot() && word(0) == TRIAL_ERASED && eraseCount == 0);
    flash[TRIAL_BACKUP_START + TRIAL_APP_START] ^= 1;
    assert(boot());

    setup();
    assert(trial_boot(TRIAL_LEGACY_SIZE, appCrc, legacyCrc));
    assertLegacy();

    setup();
    assert(trial_boot(TRIAL_BACKUP_START + 4, appCrc, legacyCrc));
    assertLegacy();
}
