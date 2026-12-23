#pragma once
#include "../boot/trial.h"

// Only the separate trial target can acknowledge a start. It never erases
// the journal. A stock two-segment eboot must not arm this path.
static bool trialConfirmed = false;
static bool trialArmed = false;
static bool readTrialHeader(uint32_t (&words)[5]) {
    uint32_t header;
    return ESP.getFlashChipRealSize()==0x400000 && ESP.getFlashChipSize()==0x400000 &&
        ESP.getFlashChipMode()==FM_DIO && ESP.getFlashChipSpeed()==40000000u &&
        ESP.flashRead(0,&header,4) && header==0x400201e9u &&
        ESP.flashRead(TRIAL_JOURNAL_START,words,sizeof words);
}
static inline bool trialDirectEntry() {
    uint32_t words[5];
    if (!readTrialHeader(words)) return false;
    for (uint32_t word : words) if (word!=TRIAL_ERASED) return false;
    return true;
}
static bool trialJournal(uint32_t (&words)[5]) {
    return readTrialHeader(words) &&
        (words[0]==0 || words[1]==0 || words[2]==0) &&
        words[TRIAL_ROLLBACK_INDEX]==TRIAL_ERASED;
}
static bool beginTrial() {
    uint32_t words[5];
    if (!trialJournal(words)) return false;
    trialConfirmed=words[TRIAL_CONFIRM_INDEX]==TRIAL_CONFIRM_VALUE;
    trialArmed=true;
    return true;
}
static bool confirmTrial() {
    uint32_t words[5], value=TRIAL_CONFIRM_VALUE;
    return trialArmed && trialJournal(words) && words[TRIAL_CONFIRM_INDEX]==TRIAL_ERASED &&
        ESP.flashWrite(TRIAL_JOURNAL_START+4*TRIAL_CONFIRM_INDEX,&value,sizeof value) &&
        trialJournal(words) && words[TRIAL_CONFIRM_INDEX]==TRIAL_CONFIRM_VALUE;
}
