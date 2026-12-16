#ifdef NDEBUG
#undef NDEBUG
#endif
#include "steam_http.cpp"
#include "callsystem.cpp"
#include <iostream>

struct HttpListener : CCallbackBase {
    HTTPRequestCompleted_t last{};
    void Run(void *data) override { std::memcpy(&last, data, sizeof(last)); }
    void Run(void *, bool, SteamAPICall_t) override { assert(false); }
    int GetCallbackSizeBytes() override { return sizeof(last); }
};

static void check_ticket_callbacks(NetworkDiagnostics &diag)
{
    struct Listener : CCallbackBase {
        NetworkDiagnostics *diag{};
        int count{};
        void Run(void *data) override {
            HAuthTicket handle{};
            std::memcpy(&handle, data, sizeof(handle));
            ++count;
            diag->web_ticket_stage(handle, NetworkDiagnostics::Stage::cancel);
        }
        void Run(void *, bool, SteamAPICall_t) override { assert(false); }
        int GetCallbackSizeBytes() override { return sizeof(GetTicketForWebApiResponse_t); }
    } listener;
    listener.diag = &diag;
    SteamCallResults results(&diag);
    SteamCallBacks callbacks(&results);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    GetTicketForWebApiResponse_t data{};
    data.m_eResult = k_EResultOK;
    data.m_cubTicket = 6;
    std::memcpy(data.m_rgubTicket, "secret", 6);
    auto queue = [&](HAuthTicket handle) {
        data.m_hAuthTicket = handle;
        diag.web_ticket_queued(handle, data.m_eResult, true);
        callbacks.addCBResult(data.k_iCallback, &data, sizeof(data), 0.0);
        callbacks.runCallBacks();
    };

    callbacks.addCallBack(data.k_iCallback, &listener);
    queue(908701);
    results.runCallResults();
    assert(listener.count == 1);
    queue(908702);
    callbacks.rmCallBack(data.k_iCallback, &listener);
    results.runCallResults();
    assert(listener.count == 1);
    queue(908703);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    results.runCallResults();
    queue(908704);
    results.clear();
    static std::vector<char> manual;
    results.setCbAll([](std::vector<char> result, int) { manual = std::move(result); });
    queue(908705);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    results.runCallResults();
    results.trace_manual_read(data.k_iCallback, {}); // incomplete payload must be ignored
    results.trace_manual_read(data.k_iCallback, manual);
    diag.web_ticket_stage(908705, NetworkDiagnostics::Stage::cancel);
    assert(diag.observing_web_ticket());
    diag.web_ticket_queued(908706, 1, true);
    diag.web_ticket_queued(908707, 1, false);
    diag.web_ticket_stage(908706, NetworkDiagnostics::Stage::cancel);
    diag.web_ticket_stage(908707, NetworkDiagnostics::Stage::expired);
    diag.web_ticket_stage(100000, NetworkDiagnostics::Stage::cancel); // unrelated session ticket
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    {
        Settings settings;
        assert(settings.net_diag.result("disabled_event", 42) == 42);
        assert(!std::filesystem::exists("123/steamhttp.log"));
        settings.net_diag.configure(".", 123, false);
        assert(settings.net_diag.result("BLoggedOn", true));
        for (int i = 0; i < 32; ++i) assert(settings.net_diag.result("BLoggedOn", true));
        assert(!settings.net_diag.result("BLoggedOn", false));
        NetworkDiagnostics server;
        server.configure(".", 123, true);
        for (int i = 0; i < 2; ++i) server.result("ticket_request", true, false);
#ifdef _WIN32
        ProcessWebActivity counts;
        counts.observe(MIB_TCP_STATE_SYN_SENT, 443);
        counts.observe(MIB_TCP_STATE_ESTAB, 80);
        counts.observe(MIB_TCP_STATE_LISTEN, 443);
        counts.observe(MIB_TCP_STATE_ESTAB, 47584);
        assert(counts.connecting == 1 && counts.established == 1);
        MIB_TCPROW row{};
        auto simulated = [](MIB_TCPROW *, TCP_ESTATS_TYPE, PUCHAR flags, ULONG, ULONG,
                            PUCHAR, ULONG, ULONG, PUCHAR data, ULONG, ULONG) {
            reinterpret_cast<TCP_ESTATS_DATA_RW_v0 *>(flags)->EnableCollection = TRUE;
            auto &stats = *reinterpret_cast<TCP_ESTATS_DATA_ROD_v0 *>(data);
            stats.DataBytesOut = 50;
            stats.DataBytesIn = 120;
            return NO_ERROR;
        };
        counts.read_stats(row, simulated);
        assert(counts.measured == 1 && counts.sent == 50 && counts.received == 120);
        counts.read_stats(row, [](auto...) { return ERROR_ACCESS_DENIED; });
        assert(counts.stats_error == ERROR_ACCESS_DENIED && counts.measured == 1);
        auto sample = ProcessWebActivity::sample(true);
        std::cout << "TCP sample errors: IPv4=" << sample.ipv4_error << " IPv6=" << sample.ipv6_error << '\n';
#endif
        check_ticket_callbacks(settings.net_diag);
        SteamCallResults calls(&settings.net_diag);
        SteamCallBacks callbacks(&calls);
        HttpListener listener;
        callbacks.addCallBack(HTTPRequestCompleted_t::k_iCallback, &listener);
        Steam_HTTP http(&settings, nullptr, &calls, &callbacks);
        std::string url = argv[1];
        auto create = [&](EHTTPMethod method, std::string path) {
            return http.CreateHTTPRequest(method, (url + path).c_str());
        };
        auto wait = [&](HTTPRequestHandle id, int status, bool ok = true) {
            assert(http.SendHTTPRequest(id, nullptr));
            assert(!http.SendHTTPRequest(id, nullptr));
            for (int i = 0; listener.last.m_hRequest != id && i < 2000; ++i) {
                {
                    std::lock_guard<std::recursive_mutex> lock(global_mutex);
                    http.RunCallbacks();
                    calls.runCallResults();
                    callbacks.runCallBacks();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            assert(listener.last.m_hRequest == id);
            assert(listener.last.m_bRequestSuccessful == ok);
            assert(listener.last.m_eStatusCode == status);
        };
        auto id = create(k_EHTTPMethodGET, "/secret-path?key=secret-query");
        assert(http.SetHTTPRequestGetOrPostParameter(id, "a", "x y"));
        assert(http.SetHTTPRequestHeaderValue(id, "Authorization", "secret-header"));
        wait(id, 403);
        assert(listener.last.m_unBodySize == 6);
        uint32 size = 0;
        assert(http.GetHTTPResponseHeaderSize(id, "X-tEsT", &size) && size == 3);
        assert(!http.GetHTTPResponseHeaderSize(id, "Authorization", &size));
        wait(create(k_EHTTPMethodHEAD, "/"), 204);
        assert(listener.last.m_unBodySize == 0);
        auto post = create(k_EHTTPMethodPOST, "/");
        uint8 raw[] = {42, 0, 9};
        assert(http.SetHTTPRequestRawPostBody(post, "application/octet-stream", raw, 3));
        wait(post, 201);
        uint8 buf[3]{};
        assert(http.GetHTTPResponseBodyData(post, buf, 3) && !memcmp(buf, raw, 3));
        auto slow = create(k_EHTTPMethodGET, "/slow");
        assert(http.SetHTTPRequestAbsoluteTimeoutMS(slow, 70));
        wait(slow, 0, false);
        bool timed = false;
        assert(http.GetHTTPRequestWasTimedOut(slow, &timed) && timed);
        auto cancel = create(k_EHTTPMethodGET, "/slow");
        assert(http.SendHTTPRequest(cancel, nullptr));
        http.RunCallbacks();
        for (int i=0; i<128; ++i) create(k_EHTTPMethodGET, "/");
        assert(http.ReleaseHTTPRequest(cancel));
        wait(create(k_EHTTPMethodGET, "/"), 404);
        auto tls = http.CreateHTTPRequest(k_EHTTPMethodGET, argv[2]);
        assert(http.SetHTTPRequestRequiresVerifiedCertificate(tls, false));
        wait(tls, 0, false);
        settings.steamhttp_live_requests = false;
        wait(create(k_EHTTPMethodGET, "/"), 200);
        assert(listener.last.m_unBodySize == 3);
        wait(create(k_EHTTPMethodGET, "/missing"), 404, false);
        settings.download_steamhttp_requests = true;
        wait(create(k_EHTTPMethodGET, "/missing"), 404);
        settings.steamhttp_live_requests = true;
        settings.disable_networking = true;
        wait(create(k_EHTTPMethodGET, "/missing"), 404, false);
        wait(create(k_EHTTPMethodGET, "/"), 200);
        assert(listener.last.m_unBodySize == 3);
    }
    curl_global_cleanup();
    std::cout << "SteamHTTP checks passed\n";
}
