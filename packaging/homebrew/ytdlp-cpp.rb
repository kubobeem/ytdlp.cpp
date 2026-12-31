# Homebrew formula template for a future kubobeem/homebrew-tap.
# Not published: there is no tap yet, and no macOS release asset,
# so this builds from the source tarball. Before publishing, copy
# to Formula/ytdlp-cpp.rb in the tap repo and replace the sha256
# placeholder with the real source-tarball hash:
#   curl -L https://github.com/kubobeem/ytdlp.cpp/archive/refs/tags/v0.1.4.tar.gz | shasum -a 256
# See packaging/README.md.
class YtdlpCpp < Formula
  desc "C++17 port of yt-dlp as a standalone CLI"
  homepage "https://github.com/kubobeem/ytdlp.cpp"
  url "https://github.com/kubobeem/ytdlp.cpp/archive/refs/tags/v0.1.4.tar.gz"
  sha256 "REPLACE_WITH_SHA256_OF_SOURCE_TARBALL"
  license "Unlicense"

  livecheck do
    url :stable
    strategy :github_latest
  end

  depends_on "cmake" => :build
  depends_on "openssl@3"

  def install
    system "cmake", "-S", ".", "-B", "build", *std_cmake_args
    system "cmake", "--build", "build", "--target", "ytdlp-cpp"
    bin.install "build/ytdlp-cpp"
  end

  def caveats
    <<~EOS
      ffmpeg is recommended for merging formats and audio extraction:
        brew install ffmpeg
    EOS
  end

  test do
    assert_match "ytdlp-cpp #{version}", shell_output("#{bin}/ytdlp-cpp --version")
  end
end
