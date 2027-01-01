// Tests for the YouTube auth pure/decision parts in
// youtube_base.cpp (_perform_login, _youtube_cookies,
// _youtube_login_hint, is_authenticated, _check_login_required,
// _real_initialize, mark_watched gate + _mark_watched plan).
// Expected strings/URLs from the yt-dlp 2026.12.12 oracle
// (fake downloader + YoutubeDLCookieJar, no network, no real
// credentials; cookie values below are placeholders).
#include "cookies.hpp"
#include "extractor_base.hpp"
#include "utils_errors.hpp"
#include "youtube_base.hpp"

#include <string>
#include <vector>

#include "test_common.hpp"
using namespace ytdlp;

static const std::string kHint =
    "Use --cookies-from-browser or --cookies for the "
    "authentication. See  "
    "https://github.com/yt-dlp/yt-dlp/wiki/FAQ"
    "#how-do-i-pass-cookies-to-yt-dlp  for how to manually pass "
    "cookies. Also see  "
    "https://github.com/yt-dlp/yt-dlp/wiki/Extractors"
    "#exporting-youtube-cookies  for tips on effectively "
    "exporting YouTube cookies";

static Cookie mk(const std::string& domain, const std::string& name,
                 const std::string& value, bool secure = true,
                 bool host_only = false) {
  Cookie c;
  c.name = name;
  c.value = value;
  c.domain = domain;
  c.domain_specified = !host_only;
  c.domain_initial_dot = !domain.empty() && domain[0] == '.';
  c.path = "/";
  c.path_specified = true;
  c.secure = secure;
  c.host_only = host_only;
  return c;
}
static YoutubeDLCookieJar jar_with(std::vector<Cookie> cookies) {
  YoutubeDLCookieJar jar;
  for (auto& c : cookies) jar.set_cookie(c);
  return jar;
}
static Value params(std::initializer_list<std::pair<std::string, Value>> kv) {
  return Value::object(kv);
}
static const Cookie* find_cookie(const YoutubeDLCookieJar& jar,
                                 const std::string& name) {
  for (const Cookie& c : jar.cookies())
    if (c.name == name) return &c;
  return nullptr;
}

int main() {
  // _login_hint / _youtube_login_hint (oracle exact)
  CHECK_EQ(youtube_login_hint(), kHint);
  CHECK_EQ(youtube_login_hint_for_method(std::nullopt),
           std::string(""));
  CHECK_EQ(youtube_login_hint_for_method("password"),
           std::string("Use --username and --password, "
                       "--netrc-cmd, or --netrc (youtube) to "
                       "provide account credentials"));
  CHECK_EQ(youtube_login_hint_for_method("any"),
           std::string("Use --cookies, --cookies-from-browser, "
                       "--username and --password, --netrc-cmd, "
                       "or --netrc (youtube) to provide account "
                       "credentials. See  "
                       "https://github.com/yt-dlp/yt-dlp/wiki/FAQ"
                       "#how-do-i-pass-cookies-to-yt-dlp  for how "
                       "to manually pass cookies"));
  CHECK_THROWS(youtube_login_hint_for_method("bogus"));

  // _perform_login decision (oracle)
  auto d = youtube_perform_login_decision(std::nullopt);
  CHECK(d.action == YoutubePerformLoginAction::kNotAttempted);
  d = youtube_perform_login_decision("");
  CHECK(d.action == YoutubePerformLoginAction::kNotAttempted);
  for (const char* user : {"oauth", "oauth2token"}) {
    d = youtube_perform_login_decision(user);
    CHECK(d.action == YoutubePerformLoginAction::kOAuthError);
    CHECK_EQ(d.message,
             "Login with OAuth is no longer supported. " + kHint);
  }
  for (const char* user : {"OAuth", "user@example.com"}) {
    d = youtube_perform_login_decision(user);
    CHECK(d.action == YoutubePerformLoginAction::kPasswordWarning);
    CHECK_EQ(d.message,
             "Login with password is not supported for YouTube. " +
                 kHint);
    // The username never leaks into the message.
    CHECK(d.message.find(user) == std::string::npos);
  }

  // _youtube_cookies / is_authenticated cookie boundary (oracle)
  CHECK(youtube_is_authenticated(jar_with(
      {mk(".youtube.com", "LOGIN_INFO", "x"),
       mk(".youtube.com", "SAPISID", "s")})));
  CHECK(youtube_is_authenticated(jar_with(
      {mk(".youtube.com", "LOGIN_INFO", "x"),
       mk(".youtube.com", "__Secure-3PAPISID", "s3")})));
  CHECK(!youtube_is_authenticated(
      jar_with({mk(".youtube.com", "SAPISID", "s")})));
  CHECK(youtube_is_authenticated(jar_with(
      {mk(".youtube.com", "LOGIN_INFO", "x"),
       mk(".youtube.com", "SAPISID", ""),
       mk(".youtube.com", "__Secure-3PAPISID", "s3")})));
  CHECK(youtube_is_authenticated(jar_with(
      {mk(".youtube.com", "LOGIN_INFO", ""),
       mk(".youtube.com", "SAPISID", "s")})));
  // Other origins never count, however the names match.
  CHECK(!youtube_is_authenticated(jar_with(
      {mk(".google.com", "LOGIN_INFO", "x"),
       mk(".google.com", "SAPISID", "s")})));
  CHECK(!youtube_is_authenticated(jar_with(
      {mk(".youtube.com.evil.example", "LOGIN_INFO", "x"),
       mk(".youtube.com.evil.example", "SAPISID", "s")})));
  // Host-only cookies for a sibling subdomain are not sent to
  // www.youtube.com; host-only www cookies are.
  CHECK(!youtube_is_authenticated(jar_with(
      {mk("music.youtube.com", "LOGIN_INFO", "x", true, true),
       mk("music.youtube.com", "SAPISID", "s", true, true)})));
  CHECK(youtube_is_authenticated(jar_with(
      {mk("www.youtube.com", "LOGIN_INFO", "x", true, true),
       mk("www.youtube.com", "SAPISID", "s", true, true)})));
  // Expired auth cookies do not authenticate.
  {
    Cookie login = mk(".youtube.com", "LOGIN_INFO", "x");
    login.expires = 1000;
    auto jar = jar_with({login, mk(".youtube.com", "SAPISID", "s")});
    CHECK(!youtube_is_authenticated(jar, 2000));
    CHECK(youtube_is_authenticated(jar, 500));
  }
  {
    auto cookies = youtube_cookies(jar_with(
        {mk(".youtube.com", "LOGIN_INFO", "x"),
         mk(".google.com", "SAPISID", "s")}));
    CHECK_EQ(cookies.size(), size_t(1));
    CHECK_EQ(cookies["LOGIN_INFO"], std::string("x"));
  }

  // _check_login_required / rotation warning
  CHECK(!youtube_check_login_required(false, false).has_value());
  CHECK(!youtube_check_login_required(true, true).has_value());
  CHECK_EQ(youtube_check_login_required(true, false).value_or(""),
           "Login details are needed to download this content. " +
               kHint);
  CHECK(!youtube_cookie_rotation_warning(false, false).has_value());
  CHECK(!youtube_cookie_rotation_warning(true, true).has_value());
  CHECK(youtube_cookie_rotation_warning(true, false)
            .value_or("")
            .find("no longer valid") != std::string::npos);

  // _real_initialize (oracle jar states)
  {
    auto jar = jar_with({});
    auto init = youtube_initialize_auth(jar, params({}), false);
    CHECK(!init.error.has_value());
    CHECK(!init.passed_auth_cookies);
    const Cookie* pref = find_cookie(jar, "PREF");
    const Cookie* socs = find_cookie(jar, "SOCS");
    CHECK(pref && pref->value.value_or("") == "hl=en&tz=UTC");
    CHECK(pref && !pref->secure && pref->domain == ".youtube.com" &&
          !pref->host_only);
    CHECK(socs && socs->value.value_or("") == "CAI" && socs->secure);
  }
  {
    auto jar = jar_with({mk(".youtube.com", "LOGIN_INFO", "x"),
                         mk(".youtube.com", "SAPISID", "s")});
    auto init = youtube_initialize_auth(jar, params({}), true);
    CHECK(!init.error.has_value());
    CHECK(init.passed_auth_cookies && init.authenticated);
    CHECK_EQ(init.debug.value_or(""),
             std::string("Found YouTube account cookies"));
    CHECK(find_cookie(jar, "SOCS") == nullptr);
  }
  {
    // Already consented (SOCS not starting CAA): untouched.
    auto jar = jar_with({mk(".youtube.com", "SOCS", "CAES")});
    youtube_initialize_auth(jar, params({}), false);
    CHECK_EQ(find_cookie(jar, "SOCS")->value.value_or(""),
             std::string("CAES"));
    auto jar2 = jar_with({mk(".youtube.com", "SOCS", "CAAx")});
    youtube_initialize_auth(jar2, params({}), false);
    CHECK_EQ(find_cookie(jar2, "SOCS")->value.value_or(""),
             std::string("CAI"));
  }
  {
    auto jar = jar_with({mk(".youtube.com", "PREF",
                            "f1=1&hl=ja&tz=Asia%2FTokyo", false)});
    youtube_initialize_auth(jar, params({}), false);
    CHECK_EQ(find_cookie(jar, "PREF")->value.value_or(""),
             std::string("f1=1&hl=en&tz=UTC"));
  }
  {
    // Login-required + anonymous: error after pref/consent.
    auto jar = jar_with({});
    auto init = youtube_initialize_auth(jar, params({}), true);
    CHECK(init.error.has_value());
    CHECK(find_cookie(jar, "PREF") != nullptr);
  }
  {
    // OAuth username: error before any jar mutation.
    auto jar = jar_with({});
    auto init = youtube_initialize_auth(
        jar, params({{"username", Value("oauth")}}), false);
    CHECK(init.error.has_value());
    CHECK(jar.empty());
    // Password username: warning, extraction proceeds.
    auto jar2 = jar_with({});
    auto init2 = youtube_initialize_auth(
        jar2, params({{"username", Value("user@example.com")}}),
        false);
    CHECK(!init2.error.has_value());
    CHECK_EQ(init2.warnings.size(), size_t(1));
    CHECK(init2.warnings[0].find("user@example.com") ==
          std::string::npos);
    // Netrc without username: explicit not-supported warning.
    auto jar3 = jar_with({});
    auto init3 = youtube_initialize_auth(
        jar3, params({{"usenetrc", Value(true)}}), false);
    CHECK_EQ(init3.warnings.size(), size_t(1));
    CHECK(init3.warnings[0].find("netrc is not supported") !=
          std::string::npos);
  }
  {
    // Unsupported youtube:lang= is an error; supported non-en
    // warns and lands in PREF.
    auto jar = jar_with({});
    Value p = parse_json("{\"extractor_args\":{\"youtube\":{\"lang\":[\"xx\"]}}}");
    auto init = youtube_initialize_auth(jar, p, false);
    CHECK(init.error.has_value());
    CHECK(init.error->find("Unsupported language code: xx") == 0);
    auto jar2 = jar_with({});
    Value p2 = parse_json("{\"extractor_args\":{\"youtube\":{\"lang\":[\"ja\"]}}}");
    auto init2 = youtube_initialize_auth(jar2, p2, false);
    CHECK(!init2.error.has_value());
    CHECK_EQ(find_cookie(jar2, "PREF")->value.value_or(""),
             std::string("hl=ja&tz=UTC"));
  }

  // mark_watched gate (oracle matrix)
  CHECK(!youtube_mark_watched_gate(params(
      {{"mark_watched", Value(false)},
       {"cookiefile", Value("c.txt")}})));
  CHECK(!youtube_mark_watched_gate(
      params({{"mark_watched", Value(true)}})));
  CHECK(youtube_mark_watched_gate(params(
      {{"mark_watched", Value(true)},
       {"cookiefile", Value("c.txt")}})));
  CHECK(youtube_mark_watched_gate(params(
      {{"mark_watched", Value(true)},
       {"cookiesfrombrowser", Value("chrome")}})));
  CHECK(youtube_mark_watched_gate(params(
      {{"mark_watched", Value(true)}, {"username", Value("u")}})));
  CHECK(youtube_mark_watched_gate(params(
      {{"mark_watched", Value(true)}, {"username", Value("")}})));
  CHECK(!youtube_mark_watched_gate(params(
      {{"mark_watched", Value(true)}, {"cookiefile", Value()}})));
  CHECK(youtube_mark_watched_skip_warning(
            params({{"mark_watched", Value(true)}}))
            .has_value());
  CHECK(!youtube_mark_watched_skip_warning(params({})).has_value());

  // _mark_watched plan (oracle URLs, cpn injected)
  auto pr = [](const char* pb, const char* wt) {
    Value tracking = Value::object({});
    if (pb)
      tracking.set("videostatsPlaybackUrl",
                   params({{"baseUrl", Value(pb)}}));
    if (wt)
      tracking.set("videostatsWatchtimeUrl",
                   params({{"baseUrl", Value(wt)}}));
    return params({{"playbackTracking", tracking}});
  };
  const std::string cpn = "5mm9Yh0SyqpVV3nL";
  {
    auto steps = youtube_mark_watched_plan(
        {pr("https://www.youtube.com/api/stats/playback?ns=yt&"
            "el=detailpage&len=212.5&foo=a b&foo=c",
            "https://www.youtube.com/api/stats/watchtime?len="
            "212.5&st=5")},
        cpn);
    CHECK_EQ(steps.size(), size_t(2));
    CHECK_EQ(steps[0].url,
             std::string("https://www.youtube.com/api/stats/"
                         "playback?ns=yt&el=detailpage&len=212.5&"
                         "foo=a+b&foo=c&ver=2&cpn=") +
                 cpn + "&cmt=211.5");
    CHECK_EQ(steps[0].note, std::string("Marking watched"));
    CHECK_EQ(steps[1].url,
             std::string("https://www.youtube.com/api/stats/"
                         "watchtime?len=212.5&st=0&ver=2&cpn=") +
                 cpn + "&cmt=211.5&el=detailpage&et=211.5");
    CHECK_EQ(steps[1].note, std::string("Marking fully watched"));
  }
  {
    auto steps = youtube_mark_watched_plan(
        {pr("https://www.youtube.com/api/stats/playback?len=10",
            nullptr),
         pr(nullptr, "https://www.youtube.com/api/stats/watchtime")},
        cpn);
    CHECK_EQ(steps.size(), size_t(2));
    CHECK(steps[0].url.find("cmt=9.0") != std::string::npos);
    CHECK(steps[1].url.find("cmt=0.5") != std::string::npos);
    CHECK(steps[1].url.find("st=0&et=0.5") != std::string::npos);
  }
  {
    auto steps = youtube_mark_watched_plan(
        {pr(nullptr,
            "https://www.youtube.com/api/stats/watchtime?len=10")},
        cpn);
    CHECK_EQ(steps.size(), size_t(1));
    CHECK_EQ(steps[0].warning.value_or(""),
             std::string("Unable to mark watched"));
    auto steps2 = youtube_mark_watched_plan(
        {pr("https://www.youtube.com/api/stats/playback?len=10",
            nullptr)},
        cpn);
    CHECK_EQ(steps2.size(), size_t(2));
    CHECK(!steps2[0].url.empty());
    CHECK_EQ(steps2[1].warning.value_or(""),
             std::string("Unable to mark fully watched"));
    auto steps3 = youtube_mark_watched_plan(
        {pr("not a url",
            "https://www.youtube.com/api/stats/watchtime")},
        cpn);
    CHECK_EQ(steps3.size(), size_t(1));
    CHECK(steps3[0].warning.has_value());
  }
  {
    // Cross-origin / non-https baseUrls never receive the
    // request (hardening deviation, see youtube_base.hpp).
    for (const char* bad :
         {"https://evil.example/api/stats/playback?len=10",
          "http://www.youtube.com/api/stats/playback?len=10",
          "https://www.youtube.com@evil.example/x?len=10",
          "https://youtube.com.evil.example/x?len=10"}) {
      auto steps = youtube_mark_watched_plan(
          {pr(bad, "https://www.youtube.com/api/stats/watchtime")},
          cpn);
      CHECK_EQ(steps.size(), size_t(1));
      CHECK(steps[0].warning.has_value());
    }
    auto steps = youtube_mark_watched_plan(
        {pr("https://music.youtube.com/api/stats/playback?len=60",
            "https://www.youtube.com/api/stats/watchtime?len=0.5")},
        cpn);
    CHECK_EQ(steps.size(), size_t(2));
    CHECK(steps[0].url.find("cmt=59.0") != std::string::npos);
    CHECK(steps[1].url.find("cmt=-0.5") != std::string::npos);
  }
  {
    unsigned char bytes[16] = {};
    CHECK_EQ(youtube_generate_cpn(bytes),
             std::string("aaaaaaaaaaaaaaaa"));
    for (auto& b : bytes) b = 0xFF;
    CHECK_EQ(youtube_generate_cpn(bytes),
             std::string("________________"));
  }

  // Extractor wiring: login-required redirect/notifications
  // extractors refuse anonymously and pass with account cookies.
  {
    auto ctx = make_context(
        [](const FetchRequest&) -> std::optional<FetchResult> {
          return std::nullopt;
        });
    for (const char* url : {":ytfav", ":ytsubs", ":ythistory",
                            ":ytnotif"}) {
      bool threw = false;
      try {
        extract_url(url, ctx);
      } catch (const ExtractorError& e) {
        threw = std::string(e.what()).find(
                    "Login details are needed") == 0;
      }
      CHECK(threw);
    }
    // WatchLater/Recommended are not login-required upstream.
    CHECK_EQ(extract_url(":ytwatchlater", ctx).get_string("url"),
             std::string("https://www.youtube.com/playlist?list=WL"));
    ctx.cookie_jar = std::make_shared<YoutubeDLCookieJar>(jar_with(
        {mk(".youtube.com", "LOGIN_INFO", "x"),
         mk(".youtube.com", "SAPISID", "s")}));
    CHECK_EQ(extract_url(":ytfav", ctx).get_string("url"),
             std::string("https://www.youtube.com/playlist?list=LL"));
    // Authenticated :ytnotif passes the login gate and reaches
    // the real notification fetch (13); a dead fetcher is an
    // explicit API error, not the old empty-playlist stub.
    bool notif_threw = false;
    try {
      extract_url(":ytnotif", ctx);
    } catch (const ExtractorError& e) {
      notif_threw = std::string(e.what()).find(
                        "Unable to download API page") !=
                    std::string::npos;
    }
    CHECK(notif_threw);
  }

  return test_finish("test_youtube_auth");
}
