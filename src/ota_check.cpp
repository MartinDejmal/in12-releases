#include "ota_check.h"
#include <cstring>
#include <initializer_list>

namespace in12 {
namespace {
bool equal(const char* lhs, const char* rhs) { return lhs && rhs && !std::strcmp(lhs,rhs); }
bool hexLower(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
bool hashValid(const char* hash) {
    if (!hash) return false;
    for (unsigned i = 0; i < 64; ++i) if (!hexLower(hash[i])) return false;
    return hash[64] == '\0';
}
bool uuidValid(const char* id) {
    if (!id) return false;
    for (unsigned i = 0; i < 36; ++i) {
        char c = id[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
        else if (!hexLower(c)) return false;
    }
    return !id[36] && id[14] == '4' && (id[19] == '8' || id[19] == '9' || id[19] == 'a' || id[19] == 'b');
}
bool identifier(const char* id) {
    if (!id || !*id) return false;
    unsigned n = 0;
    for (; n < 64 && id[n]; ++n) {
        char c = id[n];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '.' && c != '_' && c != '-') return false;
    }
    return !id[n];
}
bool compatibilityValid(const OtaCompatibility& c) {
    return identifier(c.product) && identifier(c.hardwareRevision) && identifier(c.chip) &&
           identifier(c.otaLayout) && identifier(c.signingProfile);
}
bool compatibilityMatches(const OtaCompatibility& a, const OtaCompatibility& b) {
    return equal(a.product,b.product) && equal(a.hardwareRevision,b.hardwareRevision) && equal(a.chip,b.chip) &&
           equal(a.otaLayout,b.otaLayout) && equal(a.signingProfile,b.signingProfile);
}
bool firmwareValid(const OtaFirmware& f, bool requireVersion) {
    if (!f.build || f.build > 2147483647u || !hashValid(f.sha256)) return false;
    if (requireVersion && (!f.version || !*f.version)) return false;
    return !f.version || std::strlen(f.version) <= 64;
}
bool urlValid(const OtaManifest& manifest, const char* host) {
    if (!identifier(host) || !manifest.url) return false;
    const char* cursor = manifest.url;
    for (const char* part : {"https://", host, "/api/v1/releases/", manifest.releaseId}) {
        const auto size = std::strlen(part);
        if (std::strncmp(cursor,part,size)) return false;
        cursor += size;
    }
    return equal(cursor,"/firmware");
}
OtaCheckStatus statusForDecision(const char* decision) {
    if (equal(decision,"no_assignment") || equal(decision,"assignment_cancelled")) return OtaCheckStatus::noAssignment;
    if (equal(decision,"already_running")) return OtaCheckStatus::alreadyRunning;
    if (equal(decision,"release_unavailable")) return OtaCheckStatus::unavailable;
    if (equal(decision,"incompatible")) return OtaCheckStatus::incompatible;
    if (equal(decision,"battery_low") || equal(decision,"battery_unknown") || equal(decision,"retry_backoff") ||
        equal(decision,"attempt_active") || equal(decision,"attempt_result_unknown") || equal(decision,"release_blocked"))
        return OtaCheckStatus::deferred;
    return OtaCheckStatus::malformedResponse;
}
}

OtaCheckStatus otaCheckGate(const OtaCheckRequest& r) {
    if (r.mode != OtaMode::checkOnly) return OtaCheckStatus::disabled;
    if (!r.clockValid || !r.nowUtc) return OtaCheckStatus::clockInvalid;
    if (!uuidValid(r.requestId) || !firmwareValid(r.running,false) || !compatibilityValid(r.compatibility) ||
        !equal(r.compatibility.product,"nixie-in12") || !equal(r.compatibility.hardwareRevision,"hv1.0") ||
        !equal(r.compatibility.chip,"esp8266") || !r.otaSlotSize || r.otaSlotSize > INT64_MAX)
        return OtaCheckStatus::invalidLocalIdentity;
    return OtaCheckStatus::ready;
}

OtaCheckResult evaluateOtaCheck(const OtaCheckRequest& r, const OtaCheckResponse& response) {
    OtaCheckStatus gate = otaCheckGate(r);
    if (gate != OtaCheckStatus::ready) return {gate,0};
    if (response.transport == OtaTransport::tlsError) return {OtaCheckStatus::tlsError,0};
    if (response.transport != OtaTransport::ok) return {OtaCheckStatus::networkError,0};
    switch (response.httpStatus) {
        case 200: break;
        case 401: return {OtaCheckStatus::unauthorized,0};
        case 409: return {OtaCheckStatus::conflict,0};
        case 400: case 413: case 415: case 422: return {OtaCheckStatus::invalidRequest,0};
        case 429: return {OtaCheckStatus::rateLimited,response.retryAfterSeconds};
        case 503: return {OtaCheckStatus::serverUnavailable,response.retryAfterSeconds};
        default: return {OtaCheckStatus::httpError,0};
    }
    if (!response.jsonValid || !equal(response.requestId,r.requestId) || !response.serverUtc)
        return {OtaCheckStatus::malformedResponse,0};
    if (!equal(response.decision,"offered"))
        return {response.ota ? OtaCheckStatus::malformedResponse : statusForDecision(response.decision),0};
    if (!response.ota) return {OtaCheckStatus::malformedResponse,0};
    const OtaManifest& offer = *response.ota;
    if (!uuidValid(offer.offerId) || !uuidValid(offer.deploymentId) || !uuidValid(offer.releaseId) ||
        !firmwareValid(offer.firmware,true) || !compatibilityValid(offer.compatibility) ||
        !offer.size || offer.size > INT64_MAX || !offer.expiresUtc)
        return {OtaCheckStatus::malformedResponse,0};
    if (offer.expiresUtc <= r.nowUtc || offer.expiresUtc <= response.serverUtc)
        return {OtaCheckStatus::expired,0};
    if (!compatibilityMatches(r.compatibility,offer.compatibility)) return {OtaCheckStatus::incompatible,0};
    if (!urlValid(offer,r.trustedHost)) return {OtaCheckStatus::untrustedUrl,0};
    if (equal(offer.firmware.sha256,r.running.sha256)) {
        return {offer.firmware.build == r.running.build ? OtaCheckStatus::alreadyRunning : OtaCheckStatus::malformedResponse,0};
    }
    if (offer.firmware.build <= r.running.build) return {OtaCheckStatus::downgrade,0};
    if (offer.size > r.otaSlotSize) return {OtaCheckStatus::insufficientSpace,0};
    return {OtaCheckStatus::available,0};
}
}
