#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <vector>
#include <cstring>

// Passive sample on the existing worker. No socket interception, DNS lookups,
// or traffic generation. Only retain counters for the current process.
struct ProcessWebActivity {
    unsigned connecting{};
    unsigned established{};
    DWORD ipv4_error{};
    DWORD ipv6_error{};
    unsigned measured{};
    DWORD stats_error{};
    ULONG64 sent{};
    ULONG64 received{};

    // Query only counters Windows is already collecting. Never enable tracing
    // or retain connection addresses. A missing counter is not zero traffic.
    template<class Row, class Query>
    void read_stats(Row &row, Query query)
    {
        TCP_ESTATS_DATA_RW_v0 flags{};
        TCP_ESTATS_DATA_ROD_v0 data{};
        const auto error = query(&row, TcpConnectionEstatsData,
            reinterpret_cast<PUCHAR>(&flags), 0, sizeof(flags), nullptr, 0, 0,
            reinterpret_cast<PUCHAR>(&data), 0, sizeof(data));
        if (error != NO_ERROR) {
            stats_error = error;
        } else if (flags.EnableCollection) {
            ++measured;
            sent += data.DataBytesOut;
            received += data.DataBytesIn;
        }
    }

    void observe_stats(const MIB_TCPROW_OWNER_PID &src)
    {
        MIB_TCPROW row{};
        row.dwState = src.dwState;
        row.dwLocalAddr = src.dwLocalAddr;
        row.dwRemoteAddr = src.dwRemoteAddr;
        row.dwLocalPort = src.dwLocalPort;
        row.dwRemotePort = src.dwRemotePort;
        read_stats(row, GetPerTcpConnectionEStats);
    }

    void observe_stats(const MIB_TCP6ROW_OWNER_PID &src)
    {
        MIB_TCP6ROW row{};
        row.State = static_cast<MIB_TCP_STATE>(src.dwState);
        std::memcpy(&row.LocalAddr, src.ucLocalAddr, sizeof(row.LocalAddr));
        std::memcpy(&row.RemoteAddr, src.ucRemoteAddr, sizeof(row.RemoteAddr));
        row.dwLocalScopeId = src.dwLocalScopeId;
        row.dwRemoteScopeId = src.dwRemoteScopeId;
        row.dwLocalPort = src.dwLocalPort;
        row.dwRemotePort = src.dwRemotePort;
        read_stats(row, GetPerTcp6ConnectionEStats);
    }

    void observe(DWORD state, unsigned short remote_port)
    {
        if (remote_port != 80 && remote_port != 443) return;
        if (state == MIB_TCP_STATE_SYN_SENT) ++connecting;
        if (state == MIB_TCP_STATE_ESTAB) ++established;
    }

    template<class Table>
    DWORD count(ULONG family, DWORD pid, bool detail)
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
                const auto port = ntohs(static_cast<u_short>(row.dwRemotePort));
                observe(row.dwState, port);
                if (detail && (port == 80 || port == 443) && row.dwState == MIB_TCP_STATE_ESTAB)
                    observe_stats(row);
            }
            return NO_ERROR;
        }
        return ERROR_INSUFFICIENT_BUFFER;
    }

    static ProcessWebActivity sample(bool detail = false)
    {
        ProcessWebActivity result;
        const DWORD pid = GetCurrentProcessId();
        result.ipv4_error = result.count<MIB_TCPTABLE_OWNER_PID>(AF_INET, pid, detail);
        result.ipv6_error = result.count<MIB_TCP6TABLE_OWNER_PID>(AF_INET6, pid, detail);
        return result;
    }

    bool operator==(const ProcessWebActivity &other) const
    {
        return connecting == other.connecting && established == other.established &&
            ipv4_error == other.ipv4_error && ipv6_error == other.ipv6_error;
    }
};
#endif
