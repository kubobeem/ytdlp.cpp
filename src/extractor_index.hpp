// Host-suffix index for extractor dispatch: most _VALID_URL
// patterns pin a literal host, so an extractor can only match URLs
// whose host ends with one of a small set of literal domains.
// Checking only always-listed extractors plus those indexed under
// a suffix of the URL's host (merged back in registration order)
// keeps first-match semantics while skipping the rest.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ytdlp {

// Literal host domains a _VALID_URL pattern requires: a matching
// URL's host must end with one of them. nullopt means "cannot
// prove" (the extractor must always be checked); an empty vector
// means the pattern never matches.
std::optional<std::vector<std::string>> extractor_host_keys(
    const std::string& valid_url_pattern);
// Lowercased host of a URL, or nullopt when it has no plain host
// (search strings, exotic authorities): callers then fall back to
// checking every extractor.
std::optional<std::string> extractor_url_host(const std::string& url);

class ExtractorHostIndex {
public:
    // One entry per registered extractor, in registration order.
    // nullopt pattern = always check; "" = never matches.
    void build_patterns(const std::vector<std::optional<std::string>>& patterns);
    // Registration-order candidate indices for `url` (of `total`).
    std::vector<size_t> candidates(const std::string& url, size_t total) const;
    size_t always_count() const { return always_.size(); }
    size_t indexed_count() const { return indexed_; }
    bool built() const { return built_; }

private:
    std::unordered_map<std::string, std::vector<size_t>> by_host_;
    std::vector<size_t> always_;
    size_t indexed_ = 0;
    bool built_ = false;
};

}  // namespace ytdlp
