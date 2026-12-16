#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <vector>

// Passive sample on the existing worker. No socket interception, DNS lookups,
// or traffic generation. Only retain counters for the current process.
struct ProcessWebActivity {
    unsigned connecting{};
    unsigned established{};
    DWORD ipv4_error{};
    DWORD ipv6_error{};

    void observe(DWORD state, unsigned short remote_port)
    {
        if (remote_port != 80 && remote_port != 443) return;
        if (state == MIB_TCP_STATE_SYN_SENT) ++connecting;
        if (state == MIB_TCP_STATE_ESTAB) ++established;
    }

    template<class Table>
    DWORD count(ULONG family, DWORD pid)
    {
        DWORD bytes = 0;
        std::vector<unsigned char> buffer;
        for (int attempt = 0; attempt < 3; ++attempt) {
            const DWORD err = GetExtendedTcpTable(buffer.empty() ? nullptr : buffer.data(),
                &bytes, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
            if (err == ERROR_INSUFFICIENT_BUFFER) {
                buffer.resize(bytes);
                continue;
            }
            if (err != NO_ERROR || buffer.empty()) return err;
            const auto *rows = reinterpret_cast<const Table *>(buffer.data());
            for (DWORD i = 0; i < rows->dwNumEntries; ++i) {
                const auto &row = rows->table[i];
                if (row.dwOwningPid != pid) continue;
                observe(row.dwState, ntohs(static_cast<u_short>(row.dwRemotePort)));
            }
            return NO_ERROR;
        }
        return ERROR_INSUFFICIENT_BUFFER;
    }

    static ProcessWebActivity sample()
    {
        ProcessWebActivity result;
        const DWORD pid = GetCurrentProcessId();
        result.ipv4_error = result.count<MIB_TCPTABLE_OWNER_PID>(AF_INET, pid);
        result.ipv6_error = result.count<MIB_TCP6TABLE_OWNER_PID>(AF_INET6, pid);
        return result;
    }

    bool operator==(const ProcessWebActivity &other) const
    {
        return connecting == other.connecting && established == other.established &&
            ipv4_error == other.ipv4_error && ipv6_error == other.ipv6_error;
    }
};
#endif
