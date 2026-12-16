// Standalone Windows x64 test. Run in an empty scratch directory.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "dll/eos_diagnostics.h"
#include <cassert>
#include <thread>

using namespace eos_diagnostics;

static Callback logger;
static int levels;
static int32_t set_level(int32_t category, int32_t value)
{
    assert((category == 0 && value == 300) || ((category == 1 || category == 13) && value == 400));
    levels |= 1 << category;
    return 0;
}

int main()
{
    NetworkDiagnostics client, server;
    client.configure(".", 123, false);
    server.configure(".", 123, true, 123);
    begin(client);
    begin(server);
    client.configure(".", 123, false, 456);
    begin(client);
    assert(!std::filesystem::exists("123/steamhttp.log"));
    client.configure(".", 123, false, 123);
    assert(client.eos_enabled());
    client.set_app(456);
    assert(!client.eos_enabled());
    client.set_app(123);
    begin(client); // No SDK loaded.
    assert(!started);
    assert(!register_logger(client, nullptr, set_level));
    assert(!register_logger(client, [](Callback) -> int32_t { return 12; }, set_level));
    assert(!levels);
    assert(register_logger(client, [](Callback cb) -> int32_t { logger = cb; return 0; }, set_level));
    assert(logger && levels == ((1 << 13) | 3));

    Message rejected{"LogEOS",
        "ServiceName=[OAuth], OperationName=[TokenGrant], Url=[secret-url], HttpStatus=[400], "
        "ErrorCode=[errors.com.epicgames.account.oauth.invalid_external_auth_token], "
        "NumericErrorCode=[10143], ErrorMessage=[Steam secret-ticket], CorrId=[secret-id]", 300};
    Message other{"secret-category", "OperationName=[secret-operation] ErrorCode=[secret-error] "
        "NumericErrorCode=[123456789] HttpStatus=[4000] EOS_Success_suffix", 300};
    Message network{"LogEOSConnect", "Result=[EOS_NoConnection] user=secret-user", 200};
    Message empty{nullptr, nullptr, 0};
    auto unknown = summarize(other);
    assert(!unknown.operation && std::string_view(unknown.error) == "unrecognized");
    assert(!unknown.http && !unknown.numeric && !unknown.result);
    assert(field("NumericErrorCode=[123]", "ErrorCode=[").empty());
    receive(&rejected);
    assert(!pending.seen);
    flush(client, Window::restart);
    logger(nullptr);
    logger(&empty);
    logger(&rejected);
    logger(&other);
    std::thread worker([&] { logger(&network); });
    worker.join();
    assert(pending.seen == 3 && pending.count == 3);
    flush(client);
    assert(!pending.count);
    flush(client, Window::restart);
    for (int i = 0; i < 65; ++i) receive(&network);
    assert(pending.count == 64 && pending.dropped == 1);
    started -= duration_ms;
    receive(&rejected);
    flush(client);
    assert(!started && !pending.seen);
    flush(client, Window::restart);
    flush(client, Window::close);
    logger(&rejected);
    assert(!started && !pending.seen);
    std::ifstream input("123/steamhttp.log");
    const std::string log{std::istreambuf_iterator<char>(input), {}};
    auto has = [&](const char *s) { return log.find(s) != std::string::npos; };
    assert(has("source=eos") && has("stage=sdk_not_loaded"));
    assert(has("stage=exports_missing") && has("callback=12 core=-1 auth=-1 connect=-1"));
    assert(has("callback=0 core=0 auth=0 connect=0"));
    assert(has("service=OAuth operation=TokenGrant http=400 numeric=10143"));
    assert(has("error=invalid_external_auth_token external_error=1 mentions_steam=1"));
    assert(has("category=other level=300 error=unrecognized"));
    assert(has("mentions=EOS_NoConnection"));
    assert(has("stage=end messages=3 dropped=0") && has("stage=end messages=65 dropped=1"));
    assert(!has("secret") && !has("EOS_Success") && !has("123456789"));
}
