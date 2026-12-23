#include "ntp_server.h"

namespace in12 {
ServerKind classifyNtpServer(const char* host) {
    if (!host || !*host) return ServerKind::invalid;

    unsigned length = 0, label = 0, parts = 0, value = 0;
    bool numeric = true, ipv4 = true, hyphen = false;
    for (const char* p = host; ; ++p) {
        const char c = *p;
        if (c == '.' || !c) {
            if (!label || hyphen) return ServerKind::invalid;
            ++parts;
            if (label > 3 || value > 255 || (label > 1 && *(p - label) == '0'))
                ipv4 = false;
            if (!c) break;
            label = value = 0;
        } else {
            if (++label > 63) return ServerKind::invalid;
            hyphen = c == '-';
            if (c >= '0' && c <= '9') {
                if (label <= 3) value = value * 10 + (c - '0');
            } else {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (hyphen && label > 1))) return ServerKind::invalid;
                numeric = false;
            }
        }
        if (++length > 253) return ServerKind::invalid;
    }
    if (!numeric) return ServerKind::hostname;
    return ipv4 && parts == 4 ? ServerKind::ipv4 : ServerKind::invalid;
}
}
