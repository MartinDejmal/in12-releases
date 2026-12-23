#include "ntp_server.h"
#include <cassert>
#include <string>
using namespace in12;

int main() {
    assert(classifyNtpServer(nullptr) == ServerKind::invalid);
    for (auto h : {"192.0.2.1", "10.0.0.123"})
        assert(classifyNtpServer(h) == ServerKind::ipv4);
    for (auto h : {"time.nist.gov", "ntp-1.lan", "clock", "0.cz.pool.ntp.org"})
        assert(classifyNtpServer(h) == ServerKind::hostname);
    for (auto h : {"", ".ntp", "host.", "ntp..lan", "-a", "a-.lan", "x/y",
                   "https://clock", "clock:123", "ntp srv", "a_b", "1.2.3",
                   "256.0.1.1", "192.168.01.2", "1.2.3.4.5", "::1"})
        assert(classifyNtpServer(h) == ServerKind::invalid);
    const std::string label(63, 'a');
    assert(classifyNtpServer((label + "a").c_str()) == ServerKind::invalid);
    auto limit = label + "." + label + "." + label + "." + std::string(61, 'b');
    assert(classifyNtpServer(limit.c_str()) == ServerKind::hostname);
    assert(classifyNtpServer((limit + "a").c_str()) == ServerKind::invalid);
}
