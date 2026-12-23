#include "update_plan.h"
#include <string.h>

namespace in12 {
uint32_t imageCapacity(uint32_t realFlash, uint32_t configuredFlash, uint32_t fsOffset,
                       uint32_t runningSize, uint32_t available, bool dio40) {
    if (!dio40 || realFlash!=0x400000 || realFlash!=configuredFlash || fsOffset!=0x300000 ||
        !runningSize || runningSize>labImageLimit) return 0;
    const uint32_t gap = fsOffset-((runningSize+4095u)&~4095u);
    const uint32_t whole = (available<gap?available:gap)&~4095u;
    return whole<labImageLimit ? whole : labImageLimit;
}
static int nibble(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    return -1;
}
bool UpdatePlan::matches(LocalImageKind kind, uint32_t count, const void* hash) const {
    if (kind==LocalImageKind::unknown || kind!=target || !hash || count!=size ||
        !size || size>labImageLimit || memcmp(digest,hash,32)) return false;
    return target==LocalImageKind::lab20 ||
           (target==LocalImageKind::legacy12Candidate && size==legacySv12Size &&
            !memcmp(hash,legacySv12Sha256,32));
}
bool planUpdate(const char* target, const char* size, const char* sha256,
                const char* confirm, uint32_t capacity, UpdatePlan& out, bool rescueOnly) {
    UpdatePlan p;
    if (!target || !size || !sha256 || !confirm || strcmp(confirm,"1") ||
        !*size || *size=='0' || strlen(sha256)!=64) return false;
    if (!strcmp(target,"sv12")) p.target=LocalImageKind::legacy12Candidate;
    else if (!rescueOnly && !strcmp(target,"lab")) p.target=LocalImageKind::lab20;
    else return false;
    for (;*size;++size) {
        if (*size<'0' || *size>'9') return false;
        p.size = p.size*10 + (*size-'0');
        if (p.size>labImageLimit || p.size>capacity) return false;
    }
    if (p.size<0x1020 || (p.size&15)) return false;
    for (unsigned i=0;i<32;++i) {
        int a=nibble(sha256[2*i]), b=nibble(sha256[2*i+1]);
        if (a<0 || b<0) return false;
        p.digest[i]=uint8_t(a*16+b);
    }
    if (p.target==LocalImageKind::legacy12Candidate && !p.matches(p.target,p.size,p.digest)) return false;
    if (p.target==LocalImageKind::lab20 && !memcmp(p.digest,legacySv12Sha256,32)) return false;
    out=p;
    return true;
}
}
