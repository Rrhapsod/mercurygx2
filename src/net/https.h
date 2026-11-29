// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2: minimal HTTPS GET client (Mbed TLS over BSD sockets) for
 * downloading cover images. Certificates are always verified against the
 * root store given to init (Mozilla's, third_party/cacert). Portable: the
 * Wii U uses nsysnet sockets, the PC tests use the host's. One thread. */
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mercury::net {

// Entropy for the TLS random generator: fill out with len bytes, return 0.
using EntropyFn = int (*)(unsigned char *out, size_t len);

class Https {
public:
    Https();
    ~Https();
    Https(const Https &)=delete;
    Https &operator=(const Https &)=delete;
    // ca_pem: PEM text (it is copied). Returns false with error() set.
    bool init(const char *ca_pem, size_t len, EntropyFn entropy);
    // 0.3.0: download progress of the body (read by another thread).
    struct Progress {std::atomic<size_t> received{0}, total{0};};
    /* GET url (https only), following up to 3 redirects. Returns the HTTP
       status (200...) or -1 on a network/TLS error (error() says which).
       The body is kept only for 200 and at most max_bytes long. accept: an
       Accept header value (nullptr: none). */
    int get(const std::string &url, std::vector<uint8_t> &body, size_t max_bytes,
            const std::atomic<bool> *cancel=nullptr, Progress *progress=nullptr, const char *accept=nullptr);
    const std::string &error() const {return error_;}

private:
    int get_once(const std::string &url, std::vector<uint8_t> &body, size_t max_bytes,
                 std::string &location, const std::atomic<bool> *cancel, Progress *progress, const char *accept);
    struct Impl;
    Impl *impl_;
    std::string error_;
};

// Percent-encodes a URL path segment (keeps unreserved characters).
std::string url_escape(const std::string &s);

}
