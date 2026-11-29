// SPDX-License-Identifier: GPL-2.0-only
#include "net/https.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

/* Mbed TLS millisecond clock (MBEDTLS_PLATFORM_MS_TIME_ALT): the same on
   the Wii U and the PC tests. */
extern "C" mbedtls_ms_time_t mbedtls_ms_time(void) {
    return mbedtls_ms_time_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

namespace mercury::net {

namespace {
EntropyFn g_entropy=nullptr;
int entropy_source(void *, unsigned char *out, size_t len, size_t *olen) {
    if(!g_entropy || g_entropy(out, len) != 0) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *olen=len;
    return 0;
}
constexpr int timeout_ms=15000;
int send_cb(void *ctx, const unsigned char *buf, size_t len) {
    const int fd=*static_cast<int *>(ctx);
    pollfd p{fd, POLLOUT, 0};
    if(poll(&p, 1, timeout_ms) <= 0) return MBEDTLS_ERR_NET_SEND_FAILED;
    const ssize_t n=send(fd, buf, len, 0);
    return n < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : int(n);
}
int recv_cb(void *ctx, unsigned char *buf, size_t len) {
    const int fd=*static_cast<int *>(ctx);
    pollfd p{fd, POLLIN, 0};
    if(poll(&p, 1, timeout_ms) <= 0) return MBEDTLS_ERR_NET_RECV_FAILED;
    const ssize_t n=recv(fd, buf, len, 0);
    if(n < 0) return MBEDTLS_ERR_NET_RECV_FAILED;
    return n == 0 ? MBEDTLS_ERR_NET_CONN_RESET : int(n);
}
std::string tls_error(const char *what, int rc) {
    char msg[128];
    mbedtls_strerror(rc, msg, sizeof(msg));
    char out[192];
    std::snprintf(out, sizeof(out), "%s: -0x%04X %s", what, unsigned(-rc), msg);
    return out;
}
}

struct Https::Impl {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_x509_crt ca;
    mbedtls_ssl_config conf;
    bool ready=false;
};

Https::Https() : impl_(new Impl) {
    mbedtls_entropy_init(&impl_->entropy);
    mbedtls_ctr_drbg_init(&impl_->drbg);
    mbedtls_x509_crt_init(&impl_->ca);
    mbedtls_ssl_config_init(&impl_->conf);
}

Https::~Https() {
    mbedtls_ssl_config_free(&impl_->conf);
    mbedtls_x509_crt_free(&impl_->ca);
    mbedtls_ctr_drbg_free(&impl_->drbg);
    mbedtls_entropy_free(&impl_->entropy);
    delete impl_;
}

bool Https::init(const char *ca_pem, size_t len, EntropyFn entropy) {
    g_entropy=entropy;
    int rc=mbedtls_entropy_add_source(&impl_->entropy, entropy_source, nullptr, 32, MBEDTLS_ENTROPY_SOURCE_STRONG);
    if(rc == 0) {
        static const unsigned char personal[]="MercuryGX2 covers";
        rc=mbedtls_ctr_drbg_seed(&impl_->drbg, mbedtls_entropy_func, &impl_->entropy, personal, sizeof(personal) - 1);
    }
    if(rc) {error_=tls_error("random", rc);return false;}
    /* PEM parsing needs the terminating NUL inside the length */
    std::vector<unsigned char> pem(ca_pem, ca_pem + len);
    pem.push_back(0);
    rc=mbedtls_x509_crt_parse(&impl_->ca, pem.data(), pem.size());
    if(rc < 0 || !impl_->ca.raw.p) {error_=tls_error("root certificates", rc < 0 ? rc : -1);return false;}
    rc=mbedtls_ssl_config_defaults(&impl_->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if(rc) {error_=tls_error("tls config", rc);return false;}
    mbedtls_ssl_conf_authmode(&impl_->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&impl_->conf, &impl_->ca, nullptr);
    mbedtls_ssl_conf_rng(&impl_->conf, mbedtls_ctr_drbg_random, &impl_->drbg);
    impl_->ready=true;
    return true;
}

std::string url_escape(const std::string &s) {
    static const char hex[]="0123456789ABCDEF";
    std::string out;
    for(const unsigned char ch : s) {
        if(std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') out+=char(ch);
        else {out+='%';out+=hex[ch >> 4];out+=hex[ch & 15];}
    }
    return out;
}

int Https::get(const std::string &url, std::vector<uint8_t> &body, size_t max_bytes, const std::atomic<bool> *cancel,
               Progress *progress, const char *accept) {
    std::string target=url;
    for(int hop=0;hop < 4;++hop) {
        std::string location;
        const int status=get_once(target, body, max_bytes, location, cancel, progress, accept);
        if((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && !location.empty()) {
            target=location;
            continue;
        }
        return status;
    }
    error_="too many redirects";
    return -1;
}

int Https::get_once(const std::string &url, std::vector<uint8_t> &body, size_t max_bytes,
                    std::string &location, const std::atomic<bool> *cancel, Progress *progress, const char *accept) {
    body.clear();
    if(!impl_->ready) {error_="not initialised";return -1;}
    if(url.compare(0, 8, "https://") != 0) {error_="only https";return -1;}
    const size_t slash=url.find('/', 8);
    const std::string host=url.substr(8, slash == std::string::npos ? std::string::npos : slash - 8);
    const std::string path=slash == std::string::npos ? "/" : url.substr(slash);
    if(host.empty() || host.find(':') != std::string::npos) {error_="bad url";return -1;}

    addrinfo hints{}, *res=nullptr;
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_STREAM;
    if(getaddrinfo(host.c_str(), "443", &hints, &res) != 0 || !res) {error_="dns: " + host;return -1;}
    int fd=socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0) {freeaddrinfo(res);error_="socket";return -1;}
    const int connected=connect(fd, res->ai_addr, socklen_t(res->ai_addrlen));
    freeaddrinfo(res);
    if(connected != 0) {close(fd);error_="connect: " + host;return -1;}

    mbedtls_ssl_context ssl;
    mbedtls_ssl_init(&ssl);
    int status=-1;
    auto done=[&](int value) {mbedtls_ssl_close_notify(&ssl);mbedtls_ssl_free(&ssl);close(fd);return value;};
    int rc=mbedtls_ssl_setup(&ssl, &impl_->conf);
    if(rc == 0) rc=mbedtls_ssl_set_hostname(&ssl, host.c_str());
    if(rc) {error_=tls_error("tls setup", rc);return done(-1);}
    mbedtls_ssl_set_bio(&ssl, &fd, send_cb, recv_cb, nullptr);
    while((rc=mbedtls_ssl_handshake(&ssl)) != 0) {
        if(rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
            error_=tls_error("tls handshake", rc);
            const uint32_t flags=mbedtls_ssl_get_verify_result(&ssl);
            if(flags) {
                char why[256];
                mbedtls_x509_crt_verify_info(why, sizeof(why), "", flags);
                error_+=std::string(" (") + why + ")";
            }
            return done(-1);
        }
    }
    const std::string request="GET " + path + " HTTP/1.1\r\nHost: " + host +
        "\r\nUser-Agent: MercuryGX2\r\nAccept-Encoding: identity\r\n" + (accept ? std::string("Accept: ") + accept + "\r\n" : std::string()) +
        "Connection: close\r\n\r\n";
    for(size_t sent=0;sent < request.size();) {
        rc=mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char *>(request.data()) + sent, request.size() - sent);
        if(rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if(rc <= 0) {error_=tls_error("tls write", rc);return done(-1);}
        sent+=size_t(rc);
    }

    /* read everything up to max_bytes (+ headers); Connection: close */
    std::vector<uint8_t> raw;
    raw.reserve(1 << 16);
    unsigned char buf[4096];
    bool headers_done=false, chunked=false;
    size_t header_end=0, content_length=size_t(-1);
    for(;;) {
        if(cancel && cancel->load()) {error_="cancelled";return done(-1);}
        rc=mbedtls_ssl_read(&ssl, buf, sizeof(buf));
        if(rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if(rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || rc == 0 || rc == MBEDTLS_ERR_NET_CONN_RESET) break;
        if(rc < 0) {error_=tls_error("tls read", rc);return done(-1);}
        raw.insert(raw.end(), buf, buf + rc);
        if(!headers_done) {
            static const char sep[]="\r\n\r\n";
            const auto it=std::search(raw.begin(), raw.end(), sep, sep + 4);
            if(it != raw.end()) {
                headers_done=true;
                header_end=size_t(it - raw.begin()) + 4;
                std::string head(raw.begin(), raw.begin() + long(header_end));
                if(std::sscanf(head.c_str(), "HTTP/%*d.%*d %d", &status) != 1) {error_="bad response";return done(-1);}
                std::string lower=head;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {return char(std::tolower(ch));});
                const auto field=[&](const char *name) -> std::string {
                    const size_t at=lower.find(std::string("\r\n") + name + ":");
                    if(at == std::string::npos) return std::string();
                    size_t from=at + 3 + std::strlen(name);
                    while(from < head.size() && head[from] == ' ') ++from;
                    return head.substr(from, head.find("\r\n", from) - from);
                };
                location=field("location");
                chunked=lower.find("\r\ntransfer-encoding: chunked") != std::string::npos;
                const std::string length=field("content-length");
                if(!length.empty()) content_length=size_t(std::strtoull(length.c_str(), nullptr, 10));
                if(status != 200) return done(status); /* redirects and errors: no body needed */
                if(content_length != size_t(-1) && content_length > max_bytes) {error_="file too large";return done(-1);}
                if(content_length != size_t(-1)) raw.reserve(header_end + content_length); /* one allocation for big files */
                if(progress && content_length != size_t(-1)) progress->total=content_length;
            }
        }
        if(progress && headers_done) progress->received=raw.size() - header_end;
        if(headers_done && raw.size() - header_end > max_bytes + (chunked ? 4096 : 0)) {error_="file too large";return done(-1);}
        if(headers_done && !chunked && content_length != size_t(-1) && raw.size() - header_end >= content_length) break;
    }
    if(!headers_done) {error_="no response";return done(-1);}
    if(!chunked) {
        body.assign(raw.begin() + long(header_end), raw.end());
        if(content_length != size_t(-1)) {
            if(body.size() < content_length) {error_="short body";body.clear();return done(-1);}
            body.resize(content_length);
        }
    } else {
        size_t at=header_end;
        for(;;) {
            const auto eol=std::search(raw.begin() + long(at), raw.end(), "\r\n", "\r\n" + 2);
            if(eol == raw.end()) {error_="bad chunk";body.clear();return done(-1);}
            const size_t size=size_t(std::strtoul(std::string(raw.begin() + long(at), eol).c_str(), nullptr, 16));
            at=size_t(eol - raw.begin()) + 2;
            if(size == 0) break;
            if(at + size > raw.size() || body.size() + size > max_bytes) {error_="bad chunk";body.clear();return done(-1);}
            body.insert(body.end(), raw.begin() + long(at), raw.begin() + long(at + size));
            at+=size + 2;
        }
    }
    return done(status);
}

}
