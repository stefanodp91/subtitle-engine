// The subtitle tracks of a film read through a MediaSource: a stream or a
// download still running, where missing bytes answer kWait (or fail).
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>

#include "file_source.hpp"
#include "subtitle_engine/mkv_text_tracks.hpp"

using namespace subtitle_engine;

namespace {

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }

// Where an element ID first appears in a fixture.
int64_t offsetOf(const std::string& name, const std::string& id) {
  std::ifstream in(fixture(name), std::ios::binary);
  const std::string bytes(std::istreambuf_iterator<char>(in), {});
  const size_t at = bytes.find(id);
  EXPECT_NE(at, std::string::npos);
  return static_cast<int64_t>(at);
}

const std::string kTracksId("\x16\x54\xAE\x6B", 4);
const std::string kClusterId("\x1F\x43\xB6\x75", 4);

void expectSameTracks(const std::vector<TextTrack>& a, const std::vector<TextTrack>& b) {
  ASSERT_EQ(a.size(), b.size());
  for (size_t i = 0; i < a.size(); ++i) {
    EXPECT_EQ(a[i].number, b[i].number);
    EXPECT_EQ(a[i].codec, b[i].codec);
    EXPECT_EQ(a[i].language, b[i].language);
    EXPECT_EQ(a[i].languageBcp47, b[i].languageBcp47);
    EXPECT_EQ(a[i].name, b[i].name);
    EXPECT_EQ(a[i].isDefault, b[i].isDefault);
    EXPECT_EQ(a[i].isForced, b[i].isForced);
    EXPECT_EQ(a[i].hearingImpaired, b[i].hearingImpaired);
    EXPECT_EQ(a[i].isText, b[i].isText);
  }
}

}  // namespace

TEST(MkvSource, ListsTheSameTracksAsThePath) {
  for (const char* name : {"subs_mixed.mkv", "subs_srt.mkv", "subs_ass.mkv"}) {
    std::string pathError, sourceError;
    const auto fromPath = listSubtitleTracks(fixture(name), &pathError);
    FileSource source(fixture(name));
    const auto fromSource = listSubtitleTracks(source, &sourceError);
    EXPECT_EQ(sourceError, "") << name;
    ASSERT_FALSE(fromPath.empty()) << name;
    expectSameTracks(fromSource, fromPath);
  }
}

TEST(MkvSource, ReadsNothingPastTheFirstCluster) {
  const int64_t cluster = offsetOf("subs_mixed.mkv", kClusterId);
  FileSource source(fixture("subs_mixed.mkv"), cluster + 8, ReadStatus::kWait);
  std::string error;
  const auto tracks = listSubtitleTracks(source, &error);
  EXPECT_EQ(error, "");
  std::string pathError;
  expectSameTracks(tracks, listSubtitleTracks(fixture("subs_mixed.mkv"), &pathError));
}

TEST(MkvSource, BytesNotThereInTheHeaderAreAnErrorNotAShortList) {
  const int64_t tracks = offsetOf("subs_mixed.mkv", kTracksId);
  const int64_t cluster = offsetOf("subs_mixed.mkv", kClusterId);
  ASSERT_LT(tracks + 40, cluster);
  for (int64_t limit : {int64_t{8}, tracks + 40, cluster - 2}) {
    FileSource source(fixture("subs_mixed.mkv"), limit, ReadStatus::kWait);
    std::string error;
    EXPECT_TRUE(listSubtitleTracks(source, &error).empty()) << limit;
    EXPECT_EQ(error, "bytes_not_there") << limit;
  }
}

TEST(MkvSource, AFailedReadInTheHeaderIsAnIoError) {
  const int64_t tracks = offsetOf("subs_mixed.mkv", kTracksId);
  FileSource source(fixture("subs_mixed.mkv"), tracks + 40, ReadStatus::kError);
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(source, &error).empty());
  EXPECT_EQ(error, "io_error");
}

TEST(MkvSource, ANonMatroskaSourceSaysSo) {
  FileSource source(fixture("audio_moov_end.mp4"));
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(source, &error).empty());
  EXPECT_EQ(error, "not_matroska");
}

namespace {

// Bytes in memory of an unknown size, as a stream that does not say it.
class MemorySource : public MediaSource {
 public:
  explicit MemorySource(std::string bytes) : bytes_(std::move(bytes)) {}
  ReadResult read(uint64_t offset, uint8_t* buffer, size_t length) override {
    if (offset >= bytes_.size()) return {ReadStatus::kEnd, 0};
    const size_t n = std::min(length, bytes_.size() - static_cast<size_t>(offset));
    std::copy_n(bytes_.data() + offset, n, buffer);
    return {ReadStatus::kData, n};
  }
  int64_t size() const override { return -1; }

 private:
  std::string bytes_;
};

}  // namespace

TEST(MkvSource, AHugeDeclaredSizeAllocatesNothingAhead) {
  // EBML header, a segment of unknown size, Tracks with one entry whose Name says 2^48 bytes.
  const std::string ebml("\x1A\x45\xDF\xA3\x80", 5);
  const std::string segment("\x18\x53\x80\x67\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 12);
  const std::string name("\x53\x6E\x01\x01\x00\x00\x00\x00\x00\x00", 10);
  const std::string entry = std::string("\xAE\x8A", 2) + name;
  const std::string tracks = std::string("\x16\x54\xAE\x6B\x8C", 5) + entry;
  MemorySource source(ebml + segment + tracks + "abc");
  std::string error;
  std::vector<TextTrack> out;
  EXPECT_NO_THROW(out = listSubtitleTracks(source, &error));
  EXPECT_TRUE(out.empty());
}

namespace {

// An EBML element: its ID, its size on 8 bytes, its data.
std::string element(const std::string& id, const std::string& data) {
  std::string size(8, '\0');
  size[0] = '\x01';
  for (int i = 0; i < 7; ++i) size[7 - i] = static_cast<char>((data.size() >> (8 * i)) & 0xFF);
  return id + size + data;
}

}  // namespace

TEST(MkvSource, AnOverlongHeaderStringIsLeftOut) {
  const std::string ebml("\x1A\x45\xDF\xA3\x80", 5);
  const std::string entry = element(std::string("\xAE", 1),
                                    element(std::string("\xD7", 1), std::string("\x01", 1)) +
                                        element(std::string("\x83", 1), std::string("\x11", 1)) +
                                        element(std::string("\x86", 1), "S_TEXT/UTF8") +
                                        element(std::string("\x53\x6E", 2), std::string(100 * 1024, 'x')));
  const std::string segment = element(std::string("\x18\x53\x80\x67", 4), element(kTracksId, entry) + kClusterId);
  MemorySource source(ebml + segment);
  std::string error;
  const auto tracks = listSubtitleTracks(source, &error);
  ASSERT_EQ(tracks.size(), 1u) << error;
  EXPECT_EQ(tracks[0].codec, "S_TEXT/UTF8");
  EXPECT_EQ(tracks[0].name, "");
}
