// Site extractors, group 91: tver/tvplay/wordpress (6) + wppilot/adobepass/unsupported (6) = 12 classes.
#pragma once
#include <memory>
#include <string>
#include <optional>
#include <vector>
#include "extractor_base.hpp"
namespace ytdlp {
namespace frag91A {
void register_frag91A_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
std::vector<Value> frag91A_wordpress_playlist_extract_from_webpage(ExtractContext& ctx, const std::string& url, const std::string& webpage);
std::vector<Value> frag91A_wordpress_mini_audio_player_extract_from_webpage(ExtractContext& ctx, const std::string& url, const std::string& webpage);
}
namespace frag91B {
void register_frag91B_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
Value frag91B_wppilot_parse_channel(const Value& chan);
Value frag91B_adobepass_mso_info(const std::string& mso_id);
std::string frag91B_adobepass_mvpd_resource(const std::string& provider_id, const std::string& title, const std::string& guid, const std::string& rating);
std::optional<std::string> frag91B_adobepass_extract_mvpd_auth(ExtractContext& ctx, const std::string& url, const std::optional<std::string>& video_id, const std::string& requestor_id, const std::string& resource, const std::string& software_statement);
}
void register_group91_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp
