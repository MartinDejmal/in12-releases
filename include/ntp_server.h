#pragma once

namespace in12 {
enum class ServerKind { invalid, ipv4, hostname };
// Bare IPv4 or ASCII DNS name. No URL, embedded port or allocation.
ServerKind classifyNtpServer(const char* host);
}
