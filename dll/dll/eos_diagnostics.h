#pragma once

#ifdef _WIN64
#include "network_diagnostics.h"
#include <windows.h>
#include <array>
#include <cstring>

// Optional Win64 EOS logging interface. No EOS initialization, login calls,
// request interception or replacement of authentication callbacks.
namespace eos_diagnostics {
// EOS_LogMessage and EOS_Logging_* use the Win64 C ABI (eos_logging.h).
struct Message {
    const char *category;
    const char *message;
    int32_t level;
};
static_assert(sizeof(Message) == 24 && offsetof(Message, level) == 16);
using Callback = void (*)(const Message *);
using SetCallback = int32_t (*)(Callback);
using SetLevel = int32_t (*)(int32_t, int32_t);

template<class Fn>
inline Fn lookup(HMODULE module, const char *name)
{
    const auto address = GetProcAddress(module, name);
    Fn fn{};
    static_assert(sizeof(fn) == sizeof(address));
    std::memcpy(&fn, &address, sizeof(fn));
    return fn;
}

// Only constants and bounded numbers can leave the SDK callback. In particular
// ErrorMessage, URL, CorrId, user identifiers and free-form text stay out.
struct Event {
    uint64_t elapsed{};
    const char *category{};
    const char *service{};
    const char *operation{};
    const char *error{};
    const char *result{};
    unsigned http{}, numeric{};
    int32_t level{};
    bool steam{}, external{};
};

inline std::string_view field(std::string_view text, std::string_view key)
{
    auto at = text.find(key);
    while (at != text.npos && at && text[at - 1] != ' ' && text[at - 1] != ',')
        at = text.find(key, at + 1);
    if (at == text.npos) return {};
    const auto value = text.substr(at + key.size());
    const auto end = value.find(']');
    return end == value.npos ? std::string_view{} : value.substr(0, end);
}

inline unsigned number(std::string_view s, size_t max_digits)
{
    if (s.size() > max_digits) return 0;
    unsigned n = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return 0;
        n = n * 10 + (c - '0');
    }
    return n;
}

inline Event summarize(const Message &msg)
{
    Event e{};
    const std::string_view cat = msg.category ? msg.category : "";
    const std::string_view text = msg.message ? msg.message : "";
    for (auto name : {"LogEOSAuth", "LogEOSConnect", "LogEOS", "LogEOSHTTP", "Auth", "Connect"})
        if (cat == name) e.category = name;
    e.level = msg.level;
    const auto service = field(text, "ServiceName=[");
    for (auto name : {"OAuth", "Connect", "Auth", "EOSAuth", "EOSConnect", "EOSGameServices"})
        if (service == name) e.service = name;
    const auto op = field(text, "OperationName=[");
    for (auto name : {"TokenGrant", "TokenGrantv2", "TokenGrantV2", "Login", "ConnectLogin", "VerifyToken"})
        if (op == name) e.operation = name;
    const auto err = field(text, "ErrorCode=[");
    const auto dot = err.rfind('.');
    const auto leaf = dot == err.npos ? err : err.substr(dot + 1);
    e.external = err.find(".external.") != err.npos || err.find("external_auth") != err.npos ||
                 err.find("external_token") != err.npos;
    e.steam = text.find("Steam") != text.npos || text.find("steam") != text.npos ||
              text.find("STEAM") != text.npos;
    for (auto name : {"invalid_external_auth_token", "invalid_external_auth_type", "invalid_token",
                      "external_token_validation_failed", "external_service_unavailable",
                      "external_service_configuration_failure", "invalid_auth", "invalid_user",
                      "invalid_platform_token", "invalid_grant", "invalid_client", "invalid_credentials",
                      "invalid_steam_ticket", "invalid_ticket", "invalid_request", "access_denied",
                      "authorization_pending", "external_auth_not_found", "user_not_found",
                      "account_not_found", "corrective_action_required", "insufficient_scope"})
        if (leaf == name) e.error = name;
    if (!err.empty() && !e.error) e.error = "unrecognized";
    for (auto name : {"EOS_Connect_ExternalTokenValidationFailed", "EOS_Connect_ExternalServiceConfigurationFailure",
                      "EOS_Connect_AuthExpired", "EOS_Connect_ExternalServiceUnavailable",
                      "EOS_Auth_AuthenticationFailure", "EOS_Auth_InvalidPlatformToken",
                      "EOS_InvalidAuth", "EOS_InvalidUser", "EOS_InvalidCredentials", "EOS_AccessDenied",
                      "EOS_NoConnection", "EOS_TimedOut", "EOS_ServiceFailure", "EOS_InvalidParameters",
                      "EOS_UnexpectedError", "EOS_Success"}) {
        const auto pos = text.find(name);
        if (pos == text.npos || (pos && std::string_view(" \t\r\n=,;:([{").find(text[pos - 1]) == text.npos)) continue;
        const auto tail = text.substr(pos + std::string_view(name).size());
        if (tail.empty() || std::string_view(" \t\r\n.,;:)]}").find(tail.front()) != text.npos) {
            e.result = name;
            break;
        }
    }
    const auto status = number(field(text, "HttpStatus=["), 3);
    if (status >= 100 && status <= 599) e.http = status;
    e.numeric = number(field(text, "NumericErrorCode=["), 8);
    return e;
}

// The SDK can call us on another thread, including after Steam shutdown.
// Never keep a Settings pointer, call into EOS, or perform I/O in this callback.
struct Batch {
    std::array<Event, 64> events{};
    unsigned count{}, seen{}, dropped{};
};
inline Batch pending{};
inline uint64_t started{};
inline constexpr uint64_t duration_ms = 10000;
inline std::mutex queue_mutex;

inline void receive(const Message *msg) noexcept
{
    if (!msg || !msg->message) return;
    std::lock_guard<std::mutex> lock(queue_mutex);
    const auto elapsed = GetTickCount64() - started;
    if (!started || elapsed >= duration_ms) return;
    ++pending.seen;
    auto e = summarize(*msg);
    if (!e.http && !e.numeric && !e.error && !e.result && !e.operation &&
        !(e.category && e.level <= 300)) return;
    e.elapsed = elapsed;
    if (pending.count < pending.events.size()) pending.events[pending.count++] = e;
    else ++pending.dropped;
}

enum class Window { poll, restart, close };

inline void flush(NetworkDiagnostics &diag, Window action = Window::poll)
{
    if (!diag.eos_enabled()) return;
    Batch batch;
    bool ended;
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (!started) {
            if (action == Window::restart) started = GetTickCount64();
            return;
        }
        ended = action != Window::poll || GetTickCount64() - started >= duration_ms;
        if (!ended && !pending.count) return;
        batch = pending;
        pending.count = 0;
        if (ended) {
            started = action == Window::restart ? GetTickCount64() : 0;
            pending = {};
        }
    }
    for (unsigned i = 0; i < batch.count; ++i) {
        const auto &e = batch.events[i];
        diag.write("eos", [&](std::ostream &out) {
            out << " stage=event after_ms=" << e.elapsed << " category=" << (e.category ? e.category : "other")
                << " level=" << e.level;
            if (e.service) out << " service=" << e.service;
            if (e.operation) out << " operation=" << e.operation;
            if (e.http) out << " http=" << e.http;
            if (e.numeric) out << " numeric=" << e.numeric;
            if (e.error) out << " error=" << e.error;
            if (e.external) out << " external_error=1";
            if (e.steam) out << " mentions_steam=1";
            if (e.result) out << " mentions=" << e.result;
        });
    }
    if (ended) diag.write("eos", [&](std::ostream &out) {
        out << " stage=end messages=" << batch.seen << " dropped=" << batch.dropped;
    });
}

inline bool register_logger(NetworkDiagnostics &diag, SetCallback set_callback, SetLevel set_level)
{
    if (!set_callback || !set_level) {
        diag.write("eos", [](std::ostream &out) { out << " stage=exports_missing"; });
        return false;
    }
    // EOS holds a process-wide function pointer. Keep its code mapped for
    // the process lifetime even if the game unloads its Steam interface.
    HMODULE owner{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(&receive), &owner)) {
        diag.write("eos", [](std::ostream &out) { out << " stage=owner_unavailable"; });
        return false;
    }
    const auto code = set_callback(receive);
    if (code != 0) FreeLibrary(owner);
    // EOS_LC_Core, EOS_LC_Auth, EOS_LC_Connect, at Warning/Info.
    const auto core = code == 0 ? set_level(0, 300) : -1;
    const auto auth = code == 0 ? set_level(1, 400) : -1;
    const auto connect = code == 0 ? set_level(13, 400) : -1;
    diag.write("eos", [&](std::ostream &out) {
        out << " stage=register callback=" << code << " core=" << core
            << " auth=" << auth << " connect=" << connect;
    });
    return code == 0;
}

inline void begin(NetworkDiagnostics &diag)
{
    if (!diag.eos_enabled()) return;
    static std::mutex registration;
    std::unique_lock<std::mutex> lock(registration, std::try_to_lock);
    if (!lock) return;
    static bool registered = false;
    if (!registered) {
        HMODULE sdk{};
        if (!GetModuleHandleExW(0, L"EOSSDK-Win64-Shipping.dll", &sdk)) {
            diag.write("eos", [](std::ostream &out) { out << " stage=sdk_not_loaded"; });
            return;
        }
        registered = register_logger(diag, lookup<SetCallback>(sdk, "EOS_Logging_SetCallback"),
                                    lookup<SetLevel>(sdk, "EOS_Logging_SetLogLevel"));
        FreeLibrary(sdk);
        if (!registered) return;
    }
    flush(diag, Window::restart);
    diag.write("eos", [](std::ostream &out) { out << " stage=begin duration_ms=" << duration_ms; });
}
}
#endif
