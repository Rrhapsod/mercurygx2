// SPDX-License-Identifier: GPL-2.0-only
#include "net/update.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mercury::net {

namespace {
/* the JSON string value that follows "key": at or after from (no unescaping
   beyond \/ and \", which is all tags and URLs use) */
bool string_after(const std::string &json, const char *key, size_t from, std::string &out, size_t *end=nullptr) {
    const std::string k=std::string("\"") + key + "\"";
    size_t at=json.find(k, from);
    if(at == std::string::npos) return false;
    at=json.find(':', at + k.size());
    if(at == std::string::npos) return false;
    at=json.find('"', at);
    if(at == std::string::npos) return false;
    out.clear();
    for(size_t i=at + 1;i < json.size();++i) {
        if(json[i] == '\\' && i + 1 < json.size()) {out+=json[++i];continue;}
        if(json[i] == '"') {if(end) *end=i;return true;}
        out+=json[i];
    }
    return false;
}
size_t number_after(const std::string &json, const char *key, size_t from, size_t limit) {
    const std::string k=std::string("\"") + key + "\"";
    const size_t at=json.find(k, from);
    if(at == std::string::npos || at > limit) return 0;
    const size_t colon=json.find(':', at + k.size());
    return colon == std::string::npos ? 0 : size_t(std::strtoull(json.c_str() + colon + 1, nullptr, 10));
}
bool ends_with(const std::string &s, const char *tail) {
    const size_t n=std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
}

bool parse_release(const std::string &json, Release &out) {
    out=Release{};
    if(!string_after(json, "tag_name", 0, out.tag) || version_number(out.tag) < 0) return false;
    const size_t assets=json.find("\"assets\"");
    if(assets == std::string::npos) return false;
    /* each asset object has "size" before "browser_download_url" */
    size_t from=assets, previous=assets;
    std::string url;
    size_t end=0;
    while(string_after(json, "browser_download_url", from, url, &end)) {
        if(ends_with(url, ".wuhb") && url.compare(0, 8, "https://") == 0) {
            out.asset_url=url;
            /* the size field of this asset: the last "size" between the previous asset and this URL */
            size_t s=json.rfind("\"size\"", end);
            out.asset_size=s != std::string::npos && s > previous ? number_after(json, "size", s, end) : 0;
            return true;
        }
        previous=end;
        from=end;
    }
    return false;
}

long version_number(const std::string &tag) {
    const char *p=tag.c_str();
    if(*p == 'v' || *p == 'V') ++p;
    long parts[3]={0, 0, 0};
    for(int k=0;k < 3;++k) {
        if(*p < '0' || *p > '9') return k ? (parts[0] * 1000 + parts[1]) * 1000 + parts[2] : -1;
        char *end=nullptr;
        const long v=std::strtol(p, &end, 10);
        if(v < 0 || v > 999) return -1;
        parts[k]=v;
        p=end;
        if(*p == '.') ++p;
        else break;
    }
    return (parts[0] * 1000 + parts[1]) * 1000 + parts[2];
}

bool check_bundle(const std::vector<uint8_t> &data, size_t expected, std::string &why) {
    if(data.size() < 256 * 1024) {why="file too small";return false;}
    if(std::memcmp(data.data(), "WUHB", 4) != 0) {why="not a WUHB file";return false;}
    if(expected && data.size() != expected) {why="size differs from the release";return false;}
    return true;
}

int Updater::percent() const {
    const size_t total=progress_.total.load(), got=progress_.received.load();
    const size_t base=total ? total : release_.asset_size;
    return base ? int(got * 100 / base > 100 ? 100 : got * 100 / base) : 0;
}

void Updater::check(Https &https) {
    std::vector<uint8_t> body;
    const int status=https.get(update_api, body, 256 * 1024, &cancel_, nullptr, "application/vnd.github+json");
    if(status != 200) {
        char why[96];
        if(status < 0) std::snprintf(why, sizeof(why), "%s", https.error().c_str());
        else std::snprintf(why, sizeof(why), status == 404 ? "no release yet (HTTP 404)" : "HTTP %d", status);
        fail(why);
        return;
    }
    Release r;
    if(!parse_release(std::string(body.begin(), body.end()), r)) {fail("no .wuhb in the latest release");return;}
    release_=r;
    state_=version_number(r.tag) > version_number(current_) ? Available : Latest;
}

void Updater::download(Https &https) {
    std::vector<uint8_t> body;
    const int status=https.get(release_.asset_url, body, 32u * 1024 * 1024, &cancel_, &progress_);
    if(status != 200) {
        char why[96];
        if(status < 0) std::snprintf(why, sizeof(why), "%s", https.error().c_str());
        else std::snprintf(why, sizeof(why), "HTTP %d", status);
        fail(why);
        return;
    }
    std::string why;
    if(!check_bundle(body, release_.asset_size, why)) {fail(why);return;}
    FILE *f=std::fopen(staged_.c_str(), "wb");
    if(!f) {fail("cannot write " + staged_);return;}
    const bool ok=std::fwrite(body.data(), 1, body.size(), f) == body.size();
    if(std::fclose(f) != 0 || !ok) {std::remove(staged_.c_str());fail("SD write failed");return;}
    state_=Ready;
}

}
