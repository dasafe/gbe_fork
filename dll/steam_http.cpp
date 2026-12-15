/* Copyright (C) 2019 Mr Goldberg
   This file is part of the Goldberg Emulator

   The Goldberg Emulator is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 3 of the License, or (at your option) any later version.

   The Goldberg Emulator is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the Goldberg Emulator; if not, see
   <http://www.gnu.org/licenses/>.  */

#include "dll/steam_http.h"
#include <fstream>
#include <ctime>
#include <climits>
#ifdef _WIN32
#include <wincrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "crypt32.lib")
#endif
#endif

namespace {
std::string ascii_lower(std::string name);
}

Steam_HTTP::Steam_HTTP(class Settings *settings, class Networking *network, class SteamCallResults *callback_results, class SteamCallBacks *callbacks)
{
    this->settings = settings;
    this->network = network;
    this->callback_results = callback_results;
    this->callbacks = callbacks;
    diagnose(nullptr, "init");
}

Steam_Http_Request *Steam_HTTP::get_request(HTTPRequestHandle hRequest)
{
    auto conn = std::find_if(requests.begin(), requests.end(), [&hRequest](struct Steam_Http_Request const& conn) {
        return conn.handle == hRequest;
    });
    if (conn == requests.end()) return nullptr;

    return &(*conn);
}

void Steam_HTTP::create_http_request_web( struct Steam_Http_Request &request, unsigned url_index )
{
    request.protocol = Steam_Http_Request::Protocol_t::Web;

    std::string_view url_path(request.url.c_str() + url_index, request.url.size() - url_index);
    // strip last occurrences pf '/'
    auto last_non_slash = url_path.find_last_not_of('/');
    if (std::string_view::npos != last_non_slash) {
        url_path = url_path.substr(0, last_non_slash + 1);
    }

    if (!url_path.empty()) {
        request.target_filepath =
            Local_Storage::get_game_settings_path()
            + "http" + PATH_SEPARATOR
            + Local_Storage::sanitize_string(std::string(url_path));

        auto file_size = file_size_(request.target_filepath);
        if (file_size > 0) {
            request.response.resize(file_size);
            auto read = Local_Storage::get_file_data(request.target_filepath, (char *)&request.response[0], file_size, 0);
            if (read < 0) read = 0;
            if (read != file_size) request.response.resize(static_cast<size_t>(read));
            PRINT_DEBUG("read file data size=%i/%u", read, file_size);
        }
    }
}

void Steam_HTTP::create_http_request_file( struct Steam_Http_Request &request, unsigned file_index )
{
    request.protocol = Steam_Http_Request::Protocol_t::File;

    std::string_view url_path(request.url.c_str() + file_index, request.url.size() - file_index);
    // strip last occurrences pf '/'
    auto last_non_slash = url_path.find_last_not_of('/');
    if (std::string_view::npos != last_non_slash) {
        url_path = url_path.substr(0, last_non_slash + 1);
    }

    // https://datatracker.ietf.org/doc/html/rfc8089
    // 7.2.  Informative References
    // Appendix B.
    enum class FilepathType {
        MinimalAbsolute,       // "file:/path/to/file"                   <<>> "file:/D:/path/to/file"
        NonLocalWithAuthority, // "file://host.example.com/path/to/file" <<>> "file://host.example.com/D:/path/to/file"
        NoAuthorityAbsolute,   // "file:///path/to/file"                 <<>> "file:///D:/path/to/file"
    };

    // detect type
    FilepathType file_type = FilepathType::MinimalAbsolute;
    if (!url_path.empty() && url_path.front() == '/') {
        file_type = FilepathType::NonLocalWithAuthority;
        url_path = url_path.substr(1);
    }

    if (FilepathType::NonLocalWithAuthority == file_type && !url_path.empty() && url_path.front() == '/') {
        file_type = FilepathType::NoAuthorityAbsolute;
        url_path = url_path.substr(1);
    }

    // fix non-local part with authority, by removing the authority part
    if (FilepathType::NonLocalWithAuthority == file_type) {
        auto authority_end = url_path.find('/');
        if (std::string_view::npos != authority_end) {
            url_path = url_path.substr(authority_end + 1);
        }
    }

    if (!url_path.empty()) {
        request.target_filepath = common_helpers::to_absolute(
            url_path,
            get_full_program_path()
        );

        unsigned int file_size = file_size_(request.target_filepath);
        if (file_size > 0) {
            request.response.resize(file_size);
            auto read = Local_Storage::get_file_data(request.target_filepath, (char *)&request.response[0], file_size, 0);
            if (read < 0) read = 0;
            if (read != file_size) request.response.resize(static_cast<size_t>(read));
            PRINT_DEBUG("read file data size=%i/%u", read, file_size);
        }
    }
}



// Initializes a new HTTP request, returning a handle to use in further operations on it.  Requires
// the method (GET or POST) and the absolute URL for the request.  Both http and https are supported,
// so this string must start with http:// or https:// and should look like http://store.steampowered.com/app/250/ 
// or such.
HTTPRequestHandle Steam_HTTP::CreateHTTPRequest( EHTTPMethod eHTTPRequestMethod, const char *pchAbsoluteURL )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (!pchAbsoluteURL) return INVALID_HTTPREQUEST_HANDLE;

    std::string_view url = pchAbsoluteURL;
    
    unsigned url_index = 0;
    unsigned file_index = 0;
    if (ascii_lower(std::string(url.substr(0, 8))) == "https://") {
        url_index = sizeof("https://") - 1;
    } else if (ascii_lower(std::string(url.substr(0, 7))) == "http://") {
        url_index = sizeof("http://") - 1;
    } else if (url.rfind("file:/", 0) == 0) {
        file_index = sizeof("file:/") - 1;
    }

    static HTTPRequestHandle http_handle = 0;
    ++http_handle;
    if (!http_handle) ++http_handle;

    struct Steam_Http_Request request{};
    request.request_method = eHTTPRequestMethod;
    request.url = url;
    request.context_value = 0;
    request.handle = http_handle;

    if (url_index > 0) {
        PRINT_DEBUG("URL is a web link");
        if (!settings->steamhttp_live_requests || settings->disable_networking)
            create_http_request_web(request, url_index);
    } else if (file_index > 0) {
        PRINT_DEBUG("URL is a filepath");
        create_http_request_file(request, file_index);
    } else {
        diagnose(&request, "unsupported-url");
        return INVALID_HTTPREQUEST_HANDLE;
    }

    diagnose(&request, "create");
    requests.emplace_back(std::move(request)); // request object reference is invalidated after this move, be careful!
    return http_handle;
}


// Set a context value for the request, which will be returned in the HTTPRequestCompleted_t callback after
// sending the request.  This is just so the caller can easily keep track of which callbacks go with which request data.
bool Steam_HTTP::SetHTTPRequestContextValue( HTTPRequestHandle hRequest, uint64 ulContextValue )
{
    PRINT_DEBUG("%llu", ulContextValue);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    request->context_value = ulContextValue;
    return true;
}


// Set a timeout in seconds for the HTTP request, must be called prior to sending the request.  Default
// timeout is 60 seconds if you don't call this.  Returns false if the handle is invalid, or the request
// has already been sent.
bool Steam_HTTP::SetHTTPRequestNetworkActivityTimeout( HTTPRequestHandle hRequest, uint32 unTimeoutSeconds )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    request->timeout_sec = static_cast<long>((std::min<uint64>)(unTimeoutSeconds, LONG_MAX));
    return true;
}


// Set a request header value for the request, must be called prior to sending the request.  Will 
// return false if the handle is invalid or the request is already sent.
bool Steam_HTTP::SetHTTPRequestHeaderValue( HTTPRequestHandle hRequest, const char *pchHeaderName, const char *pchHeaderValue )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (!pchHeaderName || !pchHeaderValue || strpbrk(pchHeaderName, "\r\n:") ||
        strpbrk(pchHeaderValue, "\r\n")) return false;
    if (common_helpers::str_cmp_insensitive(pchHeaderName, "user-agent")) return false;

    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    auto name = ascii_lower(pchHeaderName);
    // Let curl derive framing from the exact binary payload.
    if (name == "content-length" || name == "transfer-encoding") return false;
    request->headers[name] = pchHeaderValue;
    return true;
}


// Set a GET or POST parameter value on the request, which is set will depend on the EHTTPMethod specified
// when creating the request.  Must be called prior to sending the request.  Will return false if the 
// handle is invalid or the request is already sent.
bool Steam_HTTP::SetHTTPRequestGetOrPostParameter( HTTPRequestHandle hRequest, const char *pchParamName, const char *pchParamValue )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (!pchParamName || !pchParamValue) return false;
    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }
    if (request->request_method != EHTTPMethod::k_EHTTPMethodGET &&
        request->request_method != EHTTPMethod::k_EHTTPMethodHEAD &&
        request->request_method != EHTTPMethod::k_EHTTPMethodPOST) {
        return false;
    }
    if (request->raw_body_set) return false;

    request->get_or_post_params[pchParamName] = pchParamValue;
    return true;
}

namespace {
const char *method_name(EHTTPMethod method)
{
    switch (method) {
    case k_EHTTPMethodGET: return "GET";
    case k_EHTTPMethodHEAD: return "HEAD";
    case k_EHTTPMethodPOST: return "POST";
    case k_EHTTPMethodPUT: return "PUT";
    case k_EHTTPMethodDELETE: return "DELETE";
    case k_EHTTPMethodOPTIONS: return "OPTIONS";
    case k_EHTTPMethodPATCH: return "PATCH";
    default: return nullptr;
    }
}

std::string ascii_lower(std::string name)
{
    for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name;
}

std::string log_host(const std::string &url)
{
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    char *host = nullptr;
    if (!parsed || curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), 0) ||
        curl_url_get(parsed.get(), CURLUPART_HOST, &host, 0)) return "-";
    std::string value(host);
    curl_free(host);
    if (value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._:[]") != std::string::npos) return "-";
    return value;
}

#ifdef _WIN32
// The bundled mbedTLS backend needs a PEM bundle, unlike Schannel.
std::string windows_roots()
{
    std::string pem;
    HCERTSTORE store = CertOpenSystemStoreW(0, L"ROOT");
    if (!store) return pem;
    PCCERT_CONTEXT cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(store, cert))) {
        DWORD size = 0;
        if (!CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, CRYPT_STRING_BASE64HEADER, nullptr, &size)) continue;
        std::string encoded(size, '\0');
        if (CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, CRYPT_STRING_BASE64HEADER, encoded.data(), &size))
            pem.append(encoded.c_str());
    }
    CertCloseStore(store, 0);
    return pem;
}
#endif

size_t receive_header(char *ptr, size_t size, size_t count, void *ctx)
{
    auto &request = *static_cast<Steam_Http_Request *>(ctx);
    std::string_view line(ptr, size * count);
    auto colon = line.find(':');
    if (line.substr(0, 5) == "HTTP/") {
        request.response_headers.clear();
        request.response.clear();
    } else if (colon != std::string_view::npos) {
        auto value = line.substr(colon + 1);
        value = value.substr(0, value.find_last_not_of(" \t\r\n") + 1);
        if (!value.empty()) value.remove_prefix(value.find_first_not_of(" \t"));
        request.response_headers[ascii_lower(std::string(line.substr(0, colon)))] = std::string(value);
    }
    return line.size();
}

size_t receive_body(char *ptr, size_t size, size_t count, void *ctx)
{
    auto &body = static_cast<Steam_Http_Request *>(ctx)->response;
    if (size * count > UINT32_MAX - body.size()) return 0;
    body.append(ptr, size * count);
    return size * count;
}
}

void Steam_HTTP::diagnose(const Steam_Http_Request *request, const char *source, long status, int error)
{
    if (!settings->steamhttp_diagnostics) return;
    auto app = settings->get_local_game_id().AppID();
    auto dir = std::filesystem::u8path(Local_Storage::get_user_appdata_path()) / std::to_string(app);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return;
    auto path = dir / "steamhttp.log";
    auto length = std::filesystem::file_size(path, ec);
    std::ofstream out(path, !ec && length >= 4 * 1024 * 1024 ? std::ios::trunc : std::ios::app);
    out << std::time(nullptr) << " app=" << app << " source=" << source;
    if (request) {
        auto method = method_name(request->request_method);
        out << " id=" << request->handle << " method=" << (method ? method : "unknown")
            << " host=" << (request->protocol == Steam_Http_Request::Protocol_t::Web ? log_host(request->url) : "-")
            << " status=" << status << " curl=" << error << " bytes=" << request->response.size();
    } else {
        out << " live=" << settings->steamhttp_live_requests << " download=" << settings->download_steamhttp_requests << " disable_networking=" << settings->disable_networking;
    }
    out << '\n';
}

Steam_HTTP::~Steam_HTTP()
{
    if (!multi) return;
    for (auto &request : requests) if (request.easy) curl_multi_remove_handle(multi, request.easy.get());
    curl_multi_cleanup(multi);
}

bool Steam_HTTP::start_request(Steam_Http_Request &request)
{
    if (!multi) multi = curl_multi_init();
    request.easy.reset(curl_easy_init());
    auto easy = request.easy.get();
    auto method = method_name(request.request_method);
    if (!multi || !easy || !method) return false;

    std::string params;
    for (const auto &pair : request.get_or_post_params) {
        std::unique_ptr<char, decltype(&curl_free)> key(curl_easy_escape(easy, pair.first.c_str(), 0), curl_free);
        std::unique_ptr<char, decltype(&curl_free)> value(curl_easy_escape(easy, pair.second.c_str(), 0), curl_free);
        if (!key || !value) return false;
        if (!params.empty()) params += '&';
        params += key.get();
        params += '=';
        params += value.get();
    }
    auto url = request.url.substr(0, request.url.find('#'));
    if (!params.empty()) {
        if (request.request_method == k_EHTTPMethodPOST) request.post_raw = std::move(params);
        else {
            url += url.find('?') == std::string::npos ? '?' : '&';
            url += params;
        }
    }
    for (const auto &header : request.headers) {
        auto line = header.first + ": " + header.second;
        auto next = curl_slist_append(request.outgoing.get(), line.c_str());
        if (!next) return false;
        request.outgoing.release();
        request.outgoing.reset(next);
    }

    auto set = [easy](CURLoption option, auto value) { return curl_easy_setopt(easy, option, value) == CURLE_OK; };
    if (!set(CURLOPT_URL, url.c_str()) || !set(CURLOPT_PRIVATE, &request) ||
        !set(CURLOPT_PROTOCOLS_STR, "http,https") || !set(CURLOPT_REDIR_PROTOCOLS_STR, "https") ||
        !set(CURLOPT_FOLLOWLOCATION, 1L) || !set(CURLOPT_MAXREDIRS, 5L) ||
        !set(CURLOPT_SSL_VERIFYPEER, 1L) || !set(CURLOPT_SSL_VERIFYHOST, 2L) ||
        !set(CURLOPT_HTTPHEADER, request.outgoing.get()) || !set(CURLOPT_NOSIGNAL, 1L) ||
        !set(CURLOPT_TIMEOUT_MS, request.timeout_ms) || !set(CURLOPT_LOW_SPEED_LIMIT, 1L) ||
        !set(CURLOPT_LOW_SPEED_TIME, request.timeout_sec) || !set(CURLOPT_CONNECTTIMEOUT, request.timeout_sec) ||
        !set(CURLOPT_HEADERFUNCTION, receive_header) || !set(CURLOPT_HEADERDATA, &request) ||
        !set(CURLOPT_WRITEFUNCTION, receive_body) || !set(CURLOPT_WRITEDATA, &request)) return false;
#ifdef _WIN32
    const auto *ssl = curl_version_info(CURLVERSION_NOW)->ssl_version;
    if (ssl && std::string_view(ssl).find("mbedTLS") != std::string_view::npos) {
        static auto roots = windows_roots();
        curl_blob blob{roots.data(), roots.size(), CURL_BLOB_NOCOPY};
        if (roots.empty() || !set(CURLOPT_CAINFO_BLOB, &blob)) return false;
    }
#endif
    if (request.request_method == k_EHTTPMethodHEAD && !set(CURLOPT_NOBODY, 1L)) return false;
    if (request.request_method == k_EHTTPMethodPOST || request.request_method == k_EHTTPMethodPUT ||
        request.request_method == k_EHTTPMethodPATCH) {
        if (!set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.post_raw.size())) ||
            !set(CURLOPT_POSTFIELDS, request.post_raw.c_str())) return false;
    }
    if (request.request_method != k_EHTTPMethodGET && request.request_method != k_EHTTPMethodHEAD &&
        request.request_method != k_EHTTPMethodPOST && !set(CURLOPT_CUSTOMREQUEST, method)) return false;
    return curl_multi_add_handle(multi, easy) == CURLM_OK;
}

void Steam_HTTP::complete(Steam_Http_Request &request, bool success, long status)
{
    HTTPRequestCompleted_t data{};
    data.m_hRequest = request.handle;
    data.m_ulContextValue = request.context_value;
    data.m_bRequestSuccessful = success;
    data.m_eStatusCode = static_cast<EHTTPStatusCode>(status);
    data.m_unBodySize = static_cast<uint32>(request.response.size());
    if (request.streaming && success) {
        HTTPRequestHeadersReceived_t headers{};
        headers.m_hRequest = request.handle;
        headers.m_ulContextValue = request.context_value;
        callbacks->addCBResult(headers.k_iCallback, &headers, sizeof(headers));
        if (data.m_unBodySize) {
            HTTPRequestDataReceived_t chunk{};
            chunk.m_hRequest = request.handle;
            chunk.m_ulContextValue = request.context_value;
            chunk.m_cBytesReceived = data.m_unBodySize;
            callbacks->addCBResult(chunk.k_iCallback, &chunk, sizeof(chunk));
        }
    }
    callback_results->addCallResult(request.call_id, data.k_iCallback, &data, sizeof(data));
    callbacks->addCBResult(data.k_iCallback, &data, sizeof(data));
}

// Called under global_mutex by Steam_Client. Stable list nodes own all libcurl buffers.
void Steam_HTTP::RunCallbacks()
{
    if (!multi) return;
    int running = 0;
    if (curl_multi_perform(multi, &running) != CURLM_OK) {
        for (auto &request : requests) {
            if (!request.easy) continue;
            curl_multi_remove_handle(multi, request.easy.get());
            request.easy.reset();
            diagnose(&request, "multi-error");
            complete(request, false, 0);
        }
        curl_multi_cleanup(multi);
        multi = nullptr;
        return;
    }
    int left = 0;
    while (auto msg = curl_multi_info_read(multi, &left)) {
        if (msg->msg != CURLMSG_DONE) continue;
        Steam_Http_Request *request = nullptr;
        long status = 0;
        auto result = msg->data.result;
        curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &request);
        curl_easy_getinfo(msg->easy_handle, CURLINFO_RESPONSE_CODE, &status);
        curl_multi_remove_handle(multi, msg->easy_handle);
        if (settings->steamhttp_diagnostics) {
            char *effective = nullptr;
            if (curl_easy_getinfo(request->easy.get(), CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective)
                request->url = effective;
        }
        request->easy.reset();
        request->outgoing.reset();
        request->timed_out = result == CURLE_OPERATION_TIMEDOUT;
        if (result != CURLE_OK) {
            request->response.clear();
            request->response_headers.clear();
        }
        diagnose(request, "network", status, result);
        complete(*request, result == CURLE_OK && status != 0, status);
    }
}

bool Steam_HTTP::SendHTTPRequest(HTTPRequestHandle hRequest, SteamAPICall_t *pCallHandle)
{
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    auto request = get_request(hRequest);
    if (!request || request->sent) return false;
    bool web = request->protocol == Steam_Http_Request::Protocol_t::Web;
    bool online = web && !settings->disable_networking && (settings->steamhttp_live_requests ||
        (settings->download_steamhttp_requests && request->response.empty()));
    if (online && !start_request(*request)) {
        request->easy.reset();
        request->outgoing.reset();
        diagnose(request, "setup-error");
        return false;
    }
    request->sent = true;
    request->call_id = callback_results->reserveCallResult();
    if (pCallHandle) *pCallHandle = request->call_id;
    if (online) {
        diagnose(request, "send");
    } else {
        bool forbidden = !web && request->target_filepath.empty();
        bool success = !forbidden && (!request->response.empty() || settings->force_steamhttp_success);
        long status = forbidden ? 403 : success ? 200 : 404;
        diagnose(request, !web ? "file" : !request->response.empty() ? "cache" :
            settings->disable_networking ? "network-disabled" : "download-disabled", status);
        complete(*request, success, status);
    }
    return true;
}

// Sends the HTTP request, will return false on a bad handle, otherwise use SteamCallHandle to wait on
// asynchronous response via callback for completion, and listen for HTTPRequestHeadersReceived_t and 
// HTTPRequestDataReceived_t callbacks while streaming.
bool Steam_HTTP::SendHTTPRequestAndStreamResponse( HTTPRequestHandle hRequest, SteamAPICall_t *pCallHandle )
{
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    auto request = get_request(hRequest);
    if (!request || request->sent) return false;
    request->streaming = true;
    return SendHTTPRequest(hRequest, pCallHandle);
}


// Defers a request you have sent, the actual HTTP client code may have many requests queued, and this will move
// the specified request to the tail of the queue.  Returns false on invalid handle, or if the request is not yet sent.
bool Steam_HTTP::DeferHTTPRequest( HTTPRequestHandle hRequest )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }

    return true;
}


// Prioritizes a request you have sent, the actual HTTP client code may have many requests queued, and this will move
// the specified request to the head of the queue.  Returns false on invalid handle, or if the request is not yet sent.
bool Steam_HTTP::PrioritizeHTTPRequest( HTTPRequestHandle hRequest )
{
    PRINT_DEBUG("%u", hRequest);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }

    return true;
}


// Checks if a response header is present in a HTTP response given a handle from HTTPRequestCompleted_t, also 
// returns the size of the header value if present so the caller and allocate a correctly sized buffer for
// GetHTTPResponseHeaderValue.
bool Steam_HTTP::GetHTTPResponseHeaderSize( HTTPRequestHandle hRequest, const char *pchHeaderName, uint32 *unResponseHeaderSize )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (unResponseHeaderSize) *unResponseHeaderSize = 0;

    if (!pchHeaderName) return false;

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }
    const auto hdr = request->response_headers.find(ascii_lower(pchHeaderName));
    if (request->response_headers.end() == hdr) return false;

    if (unResponseHeaderSize) *unResponseHeaderSize = (uint32)hdr->second.size();
    return true;
}


// Gets header values from a HTTP response given a handle from HTTPRequestCompleted_t, will return false if the
// header is not present or if your buffer is too small to contain it's value.  You should first call 
// BGetHTTPResponseHeaderSize to check for the presence of the header and to find out the size buffer needed.
bool Steam_HTTP::GetHTTPResponseHeaderValue( HTTPRequestHandle hRequest, const char *pchHeaderName, uint8 *pHeaderValueBuffer, uint32 unBufferSize )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (!pchHeaderName) return false;

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }
    const auto hdr = request->response_headers.find(ascii_lower(pchHeaderName));
    if (request->response_headers.end() == hdr) return false;
    PRINT_DEBUG("  required header buffer size = %zu", hdr->second.size());

    if (unBufferSize < hdr->second.size()) return false;
    if (pHeaderValueBuffer) {
        memset(pHeaderValueBuffer, 0, unBufferSize);
        hdr->second.copy((char *)pHeaderValueBuffer, unBufferSize);
    }
    return true;
}


// Gets the size of the body data from a HTTP response given a handle from HTTPRequestCompleted_t, will return false if the 
// handle is invalid.
bool Steam_HTTP::GetHTTPResponseBodySize( HTTPRequestHandle hRequest, uint32 *unBodySize )
{
    PRINT_DEBUG("%u", hRequest);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    if (unBodySize) *unBodySize = 0;

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }

    if (unBodySize) *unBodySize = (uint32)request->response.size();
    return true;
}


// Gets the body data from a HTTP response given a handle from HTTPRequestCompleted_t, will return false if the 
// handle is invalid or is to a streaming response, or if the provided buffer is not the correct size.  Use BGetHTTPResponseBodySize first to find out
// the correct buffer size to use.
bool Steam_HTTP::GetHTTPResponseBodyData( HTTPRequestHandle hRequest, uint8 *pBodyDataBuffer, uint32 unBufferSize )
{
    PRINT_DEBUG("%p [%u]", pBodyDataBuffer, unBufferSize);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }
    PRINT_DEBUG("  required buffer size = %zu", request->response.size());
    if (unBufferSize < request->response.size()) return false;
    if (pBodyDataBuffer) {
        memset(pBodyDataBuffer, 0, unBufferSize);
        request->response.copy((char *)pBodyDataBuffer, unBufferSize);
    }
    return true;
}


// Gets the body data from a streaming HTTP response given a handle from HTTPRequestDataReceived_t. Will return false if the 
// handle is invalid or is to a non-streaming response (meaning it wasn't sent with SendHTTPRequestAndStreamResponse), or if the buffer size and offset 
// do not match the size and offset sent in HTTPRequestDataReceived_t.
bool Steam_HTTP::GetHTTPStreamingResponseBodyData( HTTPRequestHandle hRequest, uint32 cOffset, uint8 *pBodyDataBuffer, uint32 unBufferSize )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }

    if (request->streaming && pBodyDataBuffer && cOffset <= request->response.size() &&
        unBufferSize <= request->response.size() - cOffset) {
        memset(pBodyDataBuffer, 0, unBufferSize);
        request->response.copy((char *)pBodyDataBuffer, unBufferSize, cOffset);
        return true;
    }
    return false;
}


// Releases an HTTP response handle, should always be called to free resources after receiving a HTTPRequestCompleted_t
// callback and finishing using the response.
bool Steam_HTTP::ReleaseHTTPRequest( HTTPRequestHandle hRequest )
{
    PRINT_DEBUG("%u", hRequest);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    auto c = std::begin(requests);
    while (c != std::end(requests)) {
        if (c->handle == hRequest) {
            if (c->easy) {
                curl_multi_remove_handle(multi, c->easy.get());
                diagnose(&*c, "cancel");
            }
            requests.erase(c);
            return true;
        } else {
            ++c;
        }
    }

    return false;
}


// Gets progress on downloading the body for the request.  This will be zero unless a response header has already been
// received which included a content-length field.  For responses that contain no content-length it will report
// zero for the duration of the request as the size is unknown until the connection closes.
bool Steam_HTTP::GetHTTPDownloadProgressPct( HTTPRequestHandle hRequest, float *pflPercentOut )
{
    PRINT_DEBUG("%u", hRequest);
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    if (pflPercentOut) *pflPercentOut = 0;

    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }
    if (pflPercentOut && request->sent && !request->easy) *pflPercentOut = 100.0f;
    return true;
}


// Sets the body for an HTTP Post request.  Will fail and return false on a GET request, and will fail if POST params
// have already been set for the request.  Setting this raw body makes it the only contents for the post, the pchContentType
// parameter will set the content-type header for the request so the server may know how to interpret the body.
bool Steam_HTTP::SetHTTPRequestRawPostBody( HTTPRequestHandle hRequest, const char *pchContentType, uint8 *pubBody, uint32 unBodyLen )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    if (request->request_method != EHTTPMethod::k_EHTTPMethodPOST &&
        request->request_method != EHTTPMethod::k_EHTTPMethodPUT &&
        request->request_method != EHTTPMethod::k_EHTTPMethodPATCH) {
        return false;
    }
    if (request->get_or_post_params.size()) return false;

    if (!pchContentType || strpbrk(pchContentType, "\r\n") || (!pubBody && unBodyLen)) return false;
    request->raw_body_set = true;
    request->headers["content-type"] = pchContentType;
    request->post_raw.assign(pubBody ? reinterpret_cast<const char *>(pubBody) : "", unBodyLen);
    return true;
}


// Creates a cookie container handle which you must later free with ReleaseCookieContainer().  If bAllowResponsesToModify=true
// than any response to your requests using this cookie container may add new cookies which may be transmitted with
// future requests.  If bAllowResponsesToModify=false than only cookies you explicitly set will be sent.  This API is just for
// during process lifetime, after steam restarts no cookies are persisted and you have no way to access the cookie container across
// repeat executions of your process.
HTTPCookieContainerHandle Steam_HTTP::CreateCookieContainer( bool bAllowResponsesToModify )
{
    PRINT_DEBUG_TODO();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    static HTTPCookieContainerHandle handle = 0;
    ++handle;
    if (!handle) ++handle;
    
    return INVALID_HTTPCOOKIE_HANDLE;
}


// Release a cookie container you are finished using, freeing it's memory
bool Steam_HTTP::ReleaseCookieContainer( HTTPCookieContainerHandle hCookieContainer )
{
    PRINT_DEBUG_TODO();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);

    return false;
}


// Adds a cookie to the specified cookie container that will be used with future requests.
bool Steam_HTTP::SetCookie( HTTPCookieContainerHandle hCookieContainer, const char *pchHost, const char *pchUrl, const char *pchCookie )
{
    PRINT_DEBUG_TODO();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    return false;
}


// Set the cookie container to use for a HTTP request
bool Steam_HTTP::SetHTTPRequestCookieContainer( HTTPRequestHandle hRequest, HTTPCookieContainerHandle hCookieContainer )
{
    PRINT_DEBUG_TODO();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    return false;
}


// Set the extra user agent info for a request, this doesn't clobber the normal user agent, it just adds the extra info on the end
bool Steam_HTTP::SetHTTPRequestUserAgentInfo( HTTPRequestHandle hRequest, const char *pchUserAgentInfo )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    if (pchUserAgentInfo && strpbrk(pchUserAgentInfo, "\r\n")) return false;
    if (!pchUserAgentInfo || !pchUserAgentInfo[0]) {
        request->headers["user-agent"] = Steam_Http_Request::STEAM_DEFAULT_USER_AGENT;
    } else {
        request->headers["user-agent"] += std::string(" ") + pchUserAgentInfo;
    }
    return true;
}


// Set that https request should require verified SSL certificate via machines certificate trust store
bool Steam_HTTP::SetHTTPRequestRequiresVerifiedCertificate( HTTPRequestHandle hRequest, bool bRequireVerifiedCertificate )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    // The transport always validates HTTPS, even if the caller permits weaker checks.
    (void)bRequireVerifiedCertificate;
    return true;
}


// Set an absolute timeout on the HTTP request, this is just a total time timeout different than the network activity timeout
// which can bump everytime we get more data
bool Steam_HTTP::SetHTTPRequestAbsoluteTimeoutMS( HTTPRequestHandle hRequest, uint32 unMilliseconds )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request || request->sent) {
        return false;
    }

    request->timeout_ms = static_cast<long>((std::min<uint64>)(unMilliseconds, LONG_MAX));
    return true;
}


// Check if the reason the request failed was because we timed it out (rather than some harder failure)
bool Steam_HTTP::GetHTTPRequestWasTimedOut( HTTPRequestHandle hRequest, bool *pbWasTimedOut )
{
    PRINT_DEBUG_ENTRY();
    std::lock_guard<std::recursive_mutex> lock(global_mutex);
    
    Steam_Http_Request *request = get_request(hRequest);
    if (!request) {
        return false;
    }

    if (pbWasTimedOut) *pbWasTimedOut = request->timed_out;
    return true;
}
