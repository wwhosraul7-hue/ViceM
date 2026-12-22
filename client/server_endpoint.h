// The game connection's already-resolved UDP destination. Numeric formatting never asks DNS.
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <sys/socket.h>
#endif

#include <string>

namespace server_endpoint {

inline std::string numeric(const sockaddr_storage& address, int length) {
    const bool v6 = address.ss_family == AF_INET6;
    if (!v6 && address.ss_family != AF_INET) return {};
    const int size = v6 ? static_cast<int>(sizeof(sockaddr_in6)) : static_cast<int>(sizeof(sockaddr_in));
    if (length < size || length > static_cast<int>(sizeof(address))) return {};

    char host[NI_MAXHOST]{}, service[NI_MAXSERV]{};
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&address), length, host, sizeof(host), service, sizeof(service),
                    NI_NUMERICHOST | NI_NUMERICSERV) != 0)
        return {};
    return v6 ? std::string("[") + host + "]:" + service : std::string(host) + ":" + service;
}

}  // namespace server_endpoint
