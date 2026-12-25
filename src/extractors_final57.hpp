// Site extractors, group 57: PornHub, PornHubUser,
// PornHubPagedVideoList, PornHubUserVideosUpload, PornHubPlaylist
// (pornhub.py); InstagramIOS, Instagram, InstagramUser, InstagramTag,
// InstagramStory (instagram.py); VK, VKUserVideos, VKWallPost, VKPlay,
// VKPlayLive (vk.py). The seven base classes (PornHubBase,
// PornHubPlaylistBase, PornHubPagedPlaylistBase, InstagramBase,
// InstagramPlaylistBase, VKBase, VKPlayBase) are folded into shared
// helpers. See extractor_base.hpp / extractors_group28.hpp for the
// conventions. Deviations from Python are noted at each extractor.
//
// Login, cookie-jar and impersonation machinery is not ported:
// PornHub/VK login is a no-op (no credentials, like the oracle),
// Instagram assumes a placeholder LSD token + csrftoken and that
// impersonation is available, and the logged-in Instagram path is
// not taken. Hardcoded app ids (Instagram X-IG-App-ID / X-ASBD-ID,
// the rhx_gis fallback) are not transcribed; placeholders are sent.
#pragma once

#include <memory>
#include <vector>

#include "extractor_base.hpp"

namespace ytdlp {

void register_final57_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);

}  // namespace ytdlp
