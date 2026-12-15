#ifdef NDEBUG
#undef NDEBUG
#endif
#include "steam_http.cpp"
#include <iostream>

int main(int argc, char **argv)
{
    assert(argc == 3);
    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    {
        Settings settings;
        SteamCallResults calls;
        SteamCallBacks callbacks;
        Steam_HTTP http(&settings, nullptr, &calls, &callbacks);
        std::string url = argv[1];
        auto create = [&](EHTTPMethod method, std::string path) {
            return http.CreateHTTPRequest(method, (url + path).c_str());
        };
        auto wait = [&](HTTPRequestHandle id, int status, bool ok = true) {
            assert(http.SendHTTPRequest(id, nullptr));
            assert(!http.SendHTTPRequest(id, nullptr));
            for (int i = 0; callbacks.last.m_hRequest != id && i < 2000; ++i) {
                http.RunCallbacks();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            assert(callbacks.last.m_hRequest == id);
            assert(callbacks.last.m_bRequestSuccessful == ok);
            assert(callbacks.last.m_eStatusCode == status);
        };
        auto id = create(k_EHTTPMethodGET, "/secret-path?key=secret-query");
        assert(http.SetHTTPRequestGetOrPostParameter(id, "a", "x y"));
        assert(http.SetHTTPRequestHeaderValue(id, "Authorization", "secret-header"));
        wait(id, 403);
        assert(callbacks.last.m_unBodySize == 6);
        uint32 size = 0;
        assert(http.GetHTTPResponseHeaderSize(id, "X-tEsT", &size) && size == 3);
        assert(!http.GetHTTPResponseHeaderSize(id, "Authorization", &size));
        wait(create(k_EHTTPMethodHEAD, "/"), 204);
        assert(callbacks.last.m_unBodySize == 0);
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
        assert(callbacks.last.m_unBodySize == 3);
        wait(create(k_EHTTPMethodGET, "/missing"), 404, false);
        settings.download_steamhttp_requests = true;
        wait(create(k_EHTTPMethodGET, "/missing"), 404);
        settings.steamhttp_live_requests = true;
        settings.disable_networking = true;
        wait(create(k_EHTTPMethodGET, "/missing"), 404, false);
        wait(create(k_EHTTPMethodGET, "/"), 200);
        assert(callbacks.last.m_unBodySize == 3);
    }
    curl_global_cleanup();
    std::cout << "SteamHTTP checks passed\n";
}
