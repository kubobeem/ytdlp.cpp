cmake_minimum_required(VERSION 3.16)
project(yt_dlp_cpp VERSION 0.1.4 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Warnings on by default (not -Werror: the generated extractor ports
# still carry benign warnings, and a new compiler must not break the
# release build). CI surfaces them in the log.
if(MSVC)
  add_compile_options(/W3)
else()
  add_compile_options(-Wall -Wextra)
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Link-time optimization for release builds:
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DYTDLP_CPP_LTO=ON
# (then strip build/ytdlp-cpp when packaging). Off by default so
# dev/test builds stay fast; silently ignored when the toolchain
# does not support IPO.
option(YTDLP_CPP_LTO "Enable link-time optimization" OFF)
if(YTDLP_CPP_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT YTDLP_CPP_IPO_SUPPORTED OUTPUT YTDLP_CPP_IPO_ERROR)
  if(NOT YTDLP_CPP_IPO_SUPPORTED)
    message(WARNING "YTDLP_CPP_LTO=ON but IPO unsupported: ${YTDLP_CPP_IPO_ERROR}")
  endif()
  # IPO is enabled per-target below (shipped exe + shared lib
  # only), NOT globally: ~150 test binaries link this library, and
  # an LTO link for each would dominate CI wall time. Fat LTO
  # objects carry both bytecode (for the exe's LTO link) and
  # native code (for the tests' ordinary links).
  # Dead-strip unreferenced code/data as well (the extractor
  # registry pulls in ~1,769 site modules; --gc-sections drops the
  # parts of each TU nothing references). Packaging strips symbols.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-ffunction-sections -fdata-sections -ffat-lto-objects)
    # --gc-sections is applied to the shipped targets below only:
    # as a global link option it made each of the ~150 test links
    # section-GC the whole library (CI linux build 10 -> 30+ min).
  elseif(MSVC)
    add_compile_options(/Gy)
  endif()
endif()

find_package(Threads REQUIRED)

find_package(OpenSSL REQUIRED) # headers + libcrypto; List AES is a literal
# port of the Python native path, *_bytes wrappers use EVP (see src/aes.cpp);
# OpenSSL is also a cross-check in test_aes (EVP CBC must match the port).

add_library(ytdlp_cpp
  src/aes.cpp
  src/cache.cpp
  src/cookies.cpp
  src/cookies_jar.cpp
  src/cookies_safari.cpp
  src/cookies_sqlite.cpp
  src/devalue.cpp
  src/downloader_common.cpp
  src/downloader_dash.cpp
  src/downloader_external.cpp
  src/downloader_f4m.cpp
  src/downloader_fragment.cpp
  src/downloader_http.cpp
  src/downloader_hls.cpp
  src/downloader_ism.cpp
  src/downloader_registry.cpp
  src/extractor_common.cpp
  src/extractor_base.cpp
  src/extractor_manifests.cpp
  src/extractor_net.cpp
  src/extractors_group1.cpp
  src/extractors_group2.cpp
  src/extractors_group3.cpp
  src/extractors_group4.cpp
  src/extractors_group5.cpp
  src/extractors_group6.cpp
  src/extractors_group7.cpp
  src/extractors_group8.cpp
  src/extractors_group9.cpp
  src/extractors_group10.cpp
  src/extractors_group11.cpp
  src/extractors_group12.cpp
  src/extractors_group13.cpp
  src/extractors_group14.cpp
  src/extractors_group15.cpp
  src/extractors_group16.cpp
  src/extractors_group17.cpp
  src/extractors_group18.cpp
  src/extractors_group19.cpp
  src/extractors_group20.cpp
  src/extractors_group21.cpp
  src/extractors_group22.cpp
  src/extractors_group23.cpp
  src/extractors_group24.cpp
  src/extractors_group25.cpp
  src/extractors_group26.cpp
  src/extractors_group27.cpp
  src/extractors_group28.cpp
  src/extractors_group43.cpp
  src/generic.cpp
  src/extractors_group45.cpp
  src/extractors_group46.cpp
  src/extractors_group47.cpp
  src/extractors_group48.cpp
  src/extractors_group49.cpp
  src/extractors_group50.cpp
  src/extractors_group51.cpp
  src/extractors_group52.cpp
  src/extractors_group53.cpp
  src/extractors_group54.cpp
  src/extractors_group55.cpp
  src/extractors_group56.cpp
  src/extractors_group57.cpp
  src/extractors_group58.cpp
  src/extractors_group59.cpp
  src/extractors_group60.cpp
  src/extractors_group61.cpp
  src/extractors_group62.cpp
  src/extractors_group63.cpp
  src/extractors_group64.cpp
  src/extractors_group65.cpp
  src/extractors_group66.cpp
  src/extractors_group67.cpp
  src/extractors_group68.cpp
  src/extractors_group69.cpp
  src/extractors_group70.cpp
  src/extractors_group71.cpp
  src/extractors_group72.cpp
  src/extractors_youtube_redirect.cpp
  src/extractors_youtube_search.cpp
  src/extractors_youtube.cpp
  src/youtube_base.cpp
  src/youtube_tab.cpp
  src/youtube_video.cpp
  src/extractors_batch6.cpp
  src/extractors_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee.cpp
  src/extractors_group30.cpp
  src/extractors_group32.cpp
  src/extractors_group34.cpp
  src/extractors_group36.cpp
  src/extractors_group38.cpp
  src/extractors_group40.cpp
  src/extractors_group42.cpp
  src/extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti.cpp
  src/extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs.cpp
  src/extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin.cpp
  src/extractors_stageplus_thechosen_tumblr.cpp
  src/extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry.cpp
  src/extractors_group29.cpp
  src/extractors_group31.cpp
  src/extractors_group33.cpp
  src/extractors_group35.cpp
  src/extractors_group37.cpp
  src/extractors_group39.cpp
  src/extractors_group41.cpp
  src/extractors_final45.cpp
  src/extractors_final47.cpp
  src/extractors_final49.cpp
  src/extractors_final51.cpp
  src/extractors_final53.cpp
  src/extractors_final55.cpp
  src/extractors_final57.cpp
  src/extractors_final59.cpp
  src/extractors_final91.cpp
  src/extractors_final111.cpp
  src/extractors_final115.cpp
  src/extractors_final117.cpp
  src/extractor_search.cpp
  src/format_sorter.cpp
  src/infodict.cpp
  src/jsinterp.cpp
  src/linear_regex.cpp
  src/jsruntime.cpp
  src/minicurses.cpp
  src/networking.cpp
  src/pp_embedthumbnail.cpp
  src/pp_exec.cpp
  src/pp_ffmpeg.cpp
  src/pp_metadataparser.cpp
  src/plugins.cpp
  src/pp_modify_chapters.cpp
  src/pp_movefiles.cpp
  src/pp_sponsorblock.cpp
  src/pp_xattr.cpp
  src/postprocessor.cpp
  src/process_runner.cpp
  src/progress.cpp
  src/socks.cpp
  src/update.cpp
  src/utils_date.cpp
  src/utils_html.cpp
  src/utils_legacy.cpp
  src/utils_misc.cpp
  src/utils_networking.cpp
  src/utils_parse.cpp
  src/utils_url.cpp
  src/utils_str.cpp
  src/webvtt.cpp
  src/xml_mini.cpp
  src/youtubedl.cpp
  src/youtubedl_extract.cpp
  src/options.cpp
  src/traversal.cpp
  src/cli_parse.cpp
  src/cli_output.cpp
  src/cli_run.cpp
  src/cli_tui.cpp
  src/cli_sidecars.cpp
  src/http_fetcher.cpp
  src/http_redirect.cpp
  src/http_curl_backend.cpp
  src/http_chunk_plan.cpp
  src/http_hedge.cpp
)
target_include_directories(ytdlp_cpp PUBLIC src)
# Only cli_parse.cpp embeds the version; keep the definition off the
# rest of the library so a version bump does not rebuild it all.
set_source_files_properties(src/cli_parse.cpp PROPERTIES
  COMPILE_DEFINITIONS YTDLP_CPP_VERSION="${PROJECT_VERSION}")
target_link_libraries(ytdlp_cpp PUBLIC OpenSSL::Crypto Threads::Threads)
# Shared-library builds (Windows release): export the API surface
# instead of relying on toolchain defaults, and version the soname.
set_target_properties(ytdlp_cpp PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  WINDOWS_EXPORT_ALL_SYMBOLS ON
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR})

# http_fetcher loads libcurl at runtime via dlopen (no -dev headers or
# link-time dependency; falls back to the curl command when absent).
target_link_libraries(ytdlp_cpp PUBLIC ${CMAKE_DL_LIBS})

# CLI executable: ytdlp-cpp [OPTIONS] URL...
add_executable(ytdlp-cpp src/cli_main.cpp)
target_link_libraries(ytdlp-cpp PRIVATE ytdlp_cpp)
if(YTDLP_CPP_LTO AND YTDLP_CPP_IPO_SUPPORTED)
  set_target_properties(ytdlp-cpp ytdlp_cpp PROPERTIES
    INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()
if(YTDLP_CPP_LTO)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(ytdlp-cpp PRIVATE -Wl,--gc-sections)
    target_link_options(ytdlp_cpp PRIVATE -Wl,--gc-sections)
  elseif(MSVC)
    target_link_options(ytdlp-cpp PRIVATE /OPT:REF /OPT:ICF)
    target_link_options(ytdlp_cpp PRIVATE /OPT:REF /OPT:ICF)
  endif()
endif()

enable_testing()
foreach(t generic_segfault_regression fuzz_parsers linear_regex aes cache cookies devalue downloader_common downloader_dash downloader_external downloader_f4m downloader_fragment downloader_hls downloader_http downloader_ism downloader_registry embedthumbnail extractor_base extractor_common extractor_manifests extractor_net extractor_search extractors_group1 extractors_group2 extractors_group3 extractors_group4 extractors_group5 extractors_group6 extractors_group7 extractors_group8 extractors_group9 extractors_group10 extractors_group11 extractors_group12 extractors_group13 extractors_group14 extractors_group15 extractors_group16 extractors_group17 extractors_group18 extractors_group19 extractors_group20 extractors_group21 extractors_group22 extractors_group23 extractors_group24 extractors_group25 extractors_group26 extractors_group27 extractors_group28 extractors_group43 generic extractors_group45 extractors_group46 extractors_group47 extractors_group48 extractors_group49 extractors_group50 extractors_group51 extractors_group52 extractors_group53 extractors_group54 extractors_group55 extractors_group56 extractors_group57 extractors_group58 extractors_group59 extractors_group60 extractors_group61 extractors_group62 extractors_group63 extractors_group64 extractors_group65 extractors_group66 extractors_group67 extractors_group68 extractors_group69 extractors_group70 extractors_group71 extractors_group72 extractors_youtube_redirect extractors_youtube_search extractors_youtube youtube_base youtube_tab youtube_video extractors_batch6 extractors_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee extractors_group30 extractors_group32 extractors_group34 extractors_group36 extractors_group38 extractors_group40 extractors_group42 extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_rcs_rcti extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin extractors_stageplus_thechosen_tumblr extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry extractors_group29 extractors_group31 extractors_group33 extractors_group35 extractors_group37 extractors_group39 extractors_group41 extractors_final45 extractors_final47 extractors_final49 extractors_final51 extractors_final53 extractors_final55 extractors_final57 extractors_final59 extractors_final91 extractors_final111 extractors_final115 extractors_final117 format_sorter jsinterp jsruntime metadataparser minicurses modify_chapters networking options plugins postprocessor pp_ffmpeg progress socks sponsorblock traversal update utils_html utils_legacy utils_misc utils_networking utils_parse utils_url webvtt youtubedl youtubedl_extract cli cli_sidecars cli_tui)
  add_executable(test_${t} tests/test_${t}.cpp)
  target_link_libraries(test_${t} PRIVATE ytdlp_cpp)
  target_include_directories(test_${t} PRIVATE tests)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()
# The fuzz-style parser tests must never hang CI: cap them so a
# pathological input (or a slow std::regex) fails fast with output
# instead of running into the job timeout.
set_tests_properties(fuzz_parsers PROPERTIES TIMEOUT 180)
# (Threads::Threads comes in transitively via ytdlp_cpp.)

# Benchmarks: built but NOT registered with ctest.
add_executable(bench_aes benchmarks/bench_aes.cpp)
target_link_libraries(bench_aes PRIVATE ytdlp_cpp)
