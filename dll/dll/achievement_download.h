#pragma once

#include <atomic>
#include <limits>
#include <memory>
#include <string>
#include <curl/curl.h>
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

namespace achievement_percentages {

inline size_t append_body(char *ptr, size_t size, size_t count, void *target) noexcept
{
    constexpr size_t limit = 8 * 1024 * 1024;
    auto &text = *static_cast<std::string *>(target);
    if (!size || count > (limit - text.size()) / size) return 0;
    try {
        text.append(ptr, size * count);
        return size * count;
    } catch (...) {
        return 0;
    }
}

inline int check_cancel(void *data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) noexcept
{
    return static_cast<const std::atomic_bool *>(data)->load() ? 1 : 0;
}

#ifdef _WIN32
// The bundled mbedTLS backend does not automatically use Windows' CA store.
inline bool system_roots(CURL *curl)
{
    const auto store = CertOpenSystemStoreW(0, L"ROOT");
    if (!store) return false;
    struct CloseStore {
        HCERTSTORE handle;
        PCCERT_CONTEXT cert = nullptr;
        ~CloseStore() {
            if (cert) CertFreeCertificateContext(cert);
            CertCloseStore(handle, 0);
        }
    } roots{store};
    std::string pem;
    while ((roots.cert = CertEnumCertificatesInStore(store, roots.cert)) != nullptr) {
        const auto cert = roots.cert;
        DWORD size = 0;
        if (!CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, CRYPT_STRING_BASE64HEADER, nullptr, &size) || !size)
            continue;
        const auto start = pem.size();
        pem.resize(start + size);
        if (!CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, CRYPT_STRING_BASE64HEADER, pem.data() + start, &size))
            return false;
        pem.resize(start + size); // characters written, excluding the terminating NUL
    }
    if (pem.empty()) return false;
    curl_blob blob{pem.data(), pem.size(), CURL_BLOB_COPY};
    return curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob) == CURLE_OK;
}
#endif

inline std::string download(unsigned appid, std::atomic_bool &cancel)
{
    if (!appid || cancel.load()) return {};
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> request(curl_easy_init(), curl_easy_cleanup);
    auto *curl = request.get();
    if (!curl) return {};
#ifdef _WIN32
    if (!system_roots(curl)) return {};
#endif
    std::string body;
    const auto url = "https://api.steampowered.com/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/?gameid="
        + std::to_string(appid);
    if (curl_easy_setopt(curl, CURLOPT_URL, url.c_str()) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &append_body) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &check_cancel) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancel) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L) != CURLE_OK ||
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "GoldbergEmulator/1.0") != CURLE_OK)
        return {};
    long status{};
    if (curl_easy_perform(curl) != CURLE_OK || cancel.load() ||
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 200)
        return {};
    return body;
}

} // namespace achievement_percentages
