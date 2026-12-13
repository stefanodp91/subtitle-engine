// DEC-1161: while the audio's language is not fixed, it is detected on a longer
// encoder only for the pieces the voice detector hears speech in, and only for a
// few of them in a row that whisper heard no words in.

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "fake_recognizer.hpp"
#include "file_source.hpp"
#include "subtitle_engine/subtitler.hpp"

using namespace subtitle_engine;
using namespace std::chrono_literals;

namespace {

class LanguageContextTest : public ::testing::Test {
 protected:
  void SetUp() override {
    rec.cues = {{2000, 3000, "One."}, {10000, 12000, "Two."}, {30000, 32000, "Three."}};
    spec.targetLanguage = "en";
    spec.config.waitPoll = 20ms;
  }

  // The encoder's lengths of the first pieces heard, stepping until untilMs is ready.
  std::vector<int> contexts(int64_t untilMs) {
    std::string error;
    auto sub = Subtitler::open(rec, source, spec, nullptr, &error);
    EXPECT_TRUE(sub) << error;
    for (int i = 0; i < 40; ++i) {
      Step s = sub->step();
      if (s.status != StepStatus::kCues || sub->readyUntil(0) >= untilMs) break;
    }
    std::vector<int> out;
    for (const auto& c : rec.calls()) out.push_back(c.detectCtx);
    return out;
  }

  FakeRecognizer rec;
  FileSource source{std::string(SE_FIXTURES) + "/audio_long.mkv"};
  SubtitlerSpec spec;
};

}  // namespace

TEST_F(LanguageContextTest, APieceWithSpeechDetectsOnTheLongerContext) {
  const auto ctx = contexts(8000);
  ASSERT_FALSE(ctx.empty());
  EXPECT_EQ(ctx.front(), 750);
}

TEST_F(LanguageContextTest, APieceWithNoSpeechDetectsOnItsOwn) {
  rec.script = {};
  const auto ctx = contexts(24000);
  ASSERT_GE(ctx.size(), 2u);
  for (int c : ctx) EXPECT_EQ(c, 0);
}

TEST_F(LanguageContextTest, OnceTheLanguageIsFixedNoMoreDetection) {
  const auto ctx = contexts(44000);
  ASSERT_GE(ctx.size(), 3u);
  EXPECT_EQ(ctx[0], 750);
  for (size_t i = 1; i < ctx.size(); ++i) EXPECT_EQ(ctx[i], 0) << "piece " << i;
}

TEST_F(LanguageContextTest, TheLengthComesFromTheConfig) {
  spec.config.languageDetectCtx = 1000;
  EXPECT_EQ(contexts(8000).front(), 1000);
}

TEST_F(LanguageContextTest, NoLengthInTheConfigDetectsOnThePiece) {
  spec.config.languageDetectCtx = 0;
  EXPECT_EQ(contexts(8000).front(), 0);
}

// Music the detector takes for speech, no words: after the tries, the piece's own
// length until a piece votes; then the longer one again.
TEST_F(LanguageContextTest, PiecesWithNoWordsStopTheLongerContextUntilOneVotes) {
  rec.cues = {{10000, 12000, "Two."}};  // words only in the second piece (8-24 s)
  rec.sure = 0.3;                       // never sure: the language waits
  spec.config.languageTries = 100;
  spec.config.languageWordlessTries = 1;
  const auto ctx = contexts(64000);
  ASSERT_GE(ctx.size(), 4u);
  EXPECT_EQ(ctx[0], 750) << "the first piece with speech";
  EXPECT_EQ(ctx[1], 0) << "one with no words already: the piece's own, and it votes";
  EXPECT_EQ(ctx[2], 750) << "after the vote, the longer one again";
  EXPECT_EQ(ctx[3], 0);
}

// DEC-1162: after a vote whisper was not sure of, a piece with no speech is not
// heard: held anyway, it is heard once the language is fixed.
TEST_F(LanguageContextTest, AfterAnUnsureVoteAPieceWithNoSpeechIsNotHeard) {
  rec.script = {{0, 8000}};  // speech only in the first piece
  rec.cues = {{2000, 3000, "One."}};
  rec.sure = 0.3;
  spec.config.languageTries = 100;
  contexts(200000);
  int untold = 0;
  for (const auto& c : rec.calls())
    if (c.language.empty()) ++untold;
  EXPECT_EQ(untold, 1) << "only the first piece, which voted";
  bool reheard = false;
  for (const auto& c : rec.calls()) reheard = reheard || (c.language == "en" && c.startMs >= 8000);
  EXPECT_TRUE(reheard) << "the pieces held are heard in the language most heard at the end";
}
