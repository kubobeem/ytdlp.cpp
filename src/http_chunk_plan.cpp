// Parallel download planning, chunk assembly and URL helpers.
// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
#include "http_internal.hpp"
#include "utils_networking.hpp"

#include <algorithm>
#include <signal.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define YTDLP_POSIX 1
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif


namespace ytdlp {
using namespace http_detail;
std::string executable_dir() { return executable_dir_impl(); }

ParallelDownloadPlan parallel_download_plan(std::int64_t total,
                                            std::int64_t chunk_override,
                                            int parallel_override) {
    // Measured 2026-12-25 (dQw4w9WgXcQ, googlevideo, download-only
    // sweeps, median of 5 interleaved runs): the 3.3 MiB audio
    // format was fastest and tightest at 512 KiB x 8 (2.27s vs
    // 2.37s at 1 MiB x 8, 2.56s at 256 KiB x 16, 3.49s at
    // 128 KiB x 32); the 8 MiB video format preferred 1 MiB x 8
    // (2.63s vs 5.02s at 512 KiB x 8). Smaller chunks lose to
    // per-request overhead, more workers to aggregate throttling.
    // So only small files shrink the chunk (more chunks than
    // workers = load balancing against a throttled straggler).
    ParallelDownloadPlan plan{1 << 20, 8};
    if (total > 0 && total <= 4 * (1 << 20)) plan = {512 << 10, 8};
    if (chunk_override > 0) plan.chunk_size = chunk_override;
    if (parallel_override > 0) plan.parallel = parallel_override;
    if (plan.chunk_size < 16 << 10) plan.chunk_size = 16 << 10;
    if (plan.parallel < 1) plan.parallel = 1;
    if (plan.parallel > 32) plan.parallel = 32;
    // Never spawn more workers than there are chunks.
    if (total > 0) {
        std::int64_t chunks =
            total / plan.chunk_size + (total % plan.chunk_size != 0);
        if (plan.parallel > chunks) plan.parallel = static_cast<int>(chunks);
        if (plan.parallel < 1) plan.parallel = 1;
    }
    return plan;
}

OrderedChunkAssembler::OrderedChunkAssembler(std::int64_t /*chunk_size*/,
                                             std::int64_t total)
    : total_(total) {}

void OrderedChunkAssembler::set_total(std::int64_t total) {
    if (total > 0) total_ = total;
}

std::vector<std::string> OrderedChunkAssembler::push(std::int64_t offset,
                                                     std::string data) {
    std::vector<std::string> ready;
    if (data.empty() || offset < next_) return ready;
    auto inserted = pending_.emplace(offset, std::move(data));
    if (inserted.second)
        pending_bytes_ +=
            static_cast<std::int64_t>(inserted.first->second.size());
    for (;;) {
        auto it = pending_.find(next_);
        if (it == pending_.end()) break;
        next_ += static_cast<std::int64_t>(it->second.size());
        pending_bytes_ -= static_cast<std::int64_t>(it->second.size());
        ready.push_back(std::move(it->second));
        pending_.erase(it);
    }
    return ready;
}

bool OrderedChunkAssembler::complete() const {
    return total_ > 0 && next_ >= total_;
}

std::string default_user_agent() {
    // Same shape yt-dlp sends by default (desktop Chrome).
    return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
           "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
}

std::string http_backend_name() {
#ifdef YTDLP_POSIX
    if (load_curl()) return "libcurl (dlopen)";
    return "curl command";
#else
    return "none";
#endif
}

std::string url_encode_component(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string build_url_with_query(
    const std::string& url, const std::map<std::string, std::string>& query) {
    if (query.empty()) return url;
    std::string base = url, fragment;
    size_t hash = url.find('#');
    if (hash != std::string::npos) {
        base = url.substr(0, hash);
        fragment = url.substr(hash);
    }
    std::string out = base;
    out += (base.find('?') == std::string::npos) ? '?' : '&';
    bool first = true;
    for (const auto& [k, v] : query) {
        if (!first) out += '&';
        first = false;
        out += url_encode_component(k) + "=" + url_encode_component(v);
    }
    return out + fragment;
}

std::string resolve_url(const std::string& base, const std::string& ref) {
    if (ref.empty()) return base;
    if (ref.find("://") != std::string::npos) return ref;
    size_t scheme_end = base.find("://");
    if (scheme_end == std::string::npos) return ref;
    std::string scheme = base.substr(0, scheme_end);
    if (ref.rfind("//", 0) == 0) return scheme + ":" + ref;
    std::string rest = base.substr(scheme_end + 3);
    size_t path_pos = rest.find('/');
    std::string authority = rest.substr(0, path_pos);
    std::string base_path =
        path_pos == std::string::npos ? "/" : rest.substr(path_pos);
    // Strip query/fragment from base path.
    size_t q = base_path.find_first_of("?#");
    if (q != std::string::npos) base_path = base_path.substr(0, q);
    if (ref[0] == '/') return scheme + "://" + authority + ref;
    if (ref[0] == '?' || ref[0] == '#')
        return scheme + "://" + authority + base_path + ref;
    size_t slash = base_path.rfind('/');
    std::string merged = base_path.substr(0, slash + 1) + ref;
    // Dot-segment removal on the path part (keep query intact).
    std::string query;
    size_t mq = merged.find_first_of("?#");
    if (mq != std::string::npos) {
        query = merged.substr(mq);
        merged = merged.substr(0, mq);
    }
    std::vector<std::string> segs;
    size_t pos = 0;
    while (pos <= merged.size()) {
        size_t next = merged.find('/', pos);
        std::string seg = merged.substr(pos, next - pos);
        if (seg == "..") {
            if (!segs.empty()) segs.pop_back();
        } else if (seg != ".") {
            segs.push_back(seg);
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    std::string path;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i) path += '/';
        path += segs[i];
    }
    if (path.empty() || path[0] != '/') path = "/" + path;
    return scheme + "://" + authority + path + query;
}


}  // namespace ytdlp
