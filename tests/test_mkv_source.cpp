// The subtitle tracks of a film read through a MediaSource: a stream or a
// download still running, where missing bytes answer kWait (or fail).
#include <gtest/gtest.h>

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
