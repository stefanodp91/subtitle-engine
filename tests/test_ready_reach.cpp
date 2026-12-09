#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>

#include "fake_recognizer.hpp"
#include "file_source.hpp"
#include "subtitle_engine/subtitler.hpp"

using namespace subtitle_engine;
using namespace std::chrono_literals;

namespace {

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }

class ReadyReachTest : public ::testing::Test {
 protected:
  std::unique_ptr<Subtitler> open(std::chrono::milliseconds jumpMargin = 0ms, bool translated = true) {
    SubtitlerSpec s;
    s.targetLanguage = "it";
    s.config.waitPoll = 20ms;
    s.config.jumpMargin = jumpMargin;
    std::string error;
    auto sub = Subtitler::open(rec, source, std::move(s), nullptr, &error);
    EXPECT_TRUE(sub) << error;
    if (sub && translated) sub->setTranslator(&translator);
    return sub;
  }

  // Steps until what is ready reaches untilMs; returns the last step.
  static Step hearUntil(Subtitler& sub, int64_t untilMs) {
    Step s;
    for (int i = 0; i < 20 && s.readyUntilMs < untilMs; ++i) {
      s = sub.step();
      if (s.status != StepStatus::kCues) break;
    }
    return s;
  }

  FileSource source{fixture("audio_long.mkv")};
  FakeRecognizer rec;
  FakeTranslator translator;
};

}  // namespace

// Back to just before a stretch heard: the queue hears the gap, skips the
// stretch and goes on after it. A position inside the stretch is no jump,
// and what is ready from it reaches the stretch's end.
TEST_F(ReadyReachTest, APositionInsideAStretchHeardAfterAJumpBackIsNoJump) {
  auto sub = open();
  ASSERT_TRUE(sub->seek(30000));
  const Step heard = hearUntil(*sub, 75000);
  ASSERT_GE(heard.readyUntilMs, 75000);
  EXPECT_TRUE(sub->seek(29600));
  const Step gap = sub->step();
  ASSERT_EQ(gap.status, StepStatus::kCues);
  EXPECT_EQ(gap.fromMs, 29600);
  EXPECT_EQ(gap.readyUntilMs, 30000);
  const Step after = sub->step();
  ASSERT_EQ(after.status, StepStatus::kCues);
  EXPECT_EQ(after.fromMs, heard.readyUntilMs);
  EXPECT_FALSE(sub->seek(35000));
  EXPECT_EQ(sub->readyUntil(35000), after.readyUntilMs);
  const Step next = sub->step();
  EXPECT_EQ(next.fromMs, after.readyUntilMs) << "the queue went on";
}

// The first seek places the queue, whatever the margin: before it the queue
// is at 0 only because it has not been placed.
TEST_F(ReadyReachTest, TheFirstSeekPlacesTheQueueWithinTheMargin) {
  auto sub = open(30000ms);
  EXPECT_TRUE(sub->seek(20000));
  EXPECT_EQ(sub->step().fromMs, 20000);
}

// Just ahead of where the queue goes on, within the margin, the listening is
// only behind: no jump. Past the margin it is one.
TEST_F(ReadyReachTest, AheadOfTheQueueWithinTheMarginIsNoJump) {
  auto sub = open(30000ms);
  const Step s = hearUntil(*sub, 20000);
  ASSERT_EQ(s.status, StepStatus::kCues);
  EXPECT_FALSE(sub->seek(s.readyUntilMs + 10000));
  EXPECT_EQ(sub->step().fromMs, s.readyUntilMs);
  const int64_t queue = sub->readyUntil(0);
  EXPECT_TRUE(sub->seek(queue + 31000));
  EXPECT_EQ(sub->step().fromMs, queue + 31000);
}

// The margin counts from the end of the stretch ready where the queue is: a
// queue just inside a stretch heard goes on from its end.
TEST_F(ReadyReachTest, TheMarginCountsFromTheEndOfTheStretchReady) {
  auto sub = open(30000ms);
  ASSERT_TRUE(sub->seek(30000));
  const Step heard = hearUntil(*sub, 75000);
  ASSERT_TRUE(sub->seek(29600));
  ASSERT_EQ(sub->step().readyUntilMs, 30000);  // the queue is at 30000, inside what is ready
  EXPECT_FALSE(sub->seek(heard.readyUntilMs + 10000));
}

// Without the key the margin is off: just ahead of the queue is a jump, as before.
TEST_F(ReadyReachTest, WithoutAMarginAheadOfTheQueueIsAJump) {
  auto sub = open();
  const Step s = hearUntil(*sub, 20000);
  EXPECT_TRUE(sub->seek(s.readyUntilMs + 10000));
  EXPECT_EQ(sub->step().fromMs, s.readyUntilMs + 10000);
}

// Two seeks with no step between: the second is judged from the first.
TEST_F(ReadyReachTest, ASecondSeekIsJudgedFromTheFirst) {
  auto sub = open(30000ms);
  hearUntil(*sub, 20000);
  EXPECT_TRUE(sub->seek(100000));
  EXPECT_FALSE(sub->seek(105000));
  EXPECT_EQ(sub->step().fromMs, 100000);
}

// A point ready with the queue elsewhere moves the queue (it then skips to the stretch's end).
TEST_F(ReadyReachTest, APointReadyWithTheQueueElsewhereIsAJump) {
  auto sub = open(30000ms);
  const Step s = hearUntil(*sub, 20000);
  ASSERT_TRUE(sub->seek(90000));
  sub->step();
  EXPECT_TRUE(sub->seek(5000));
  EXPECT_EQ(sub->step().fromMs, s.readyUntilMs);
}

// What is ready from a position: the end of its stretch, or the position itself.
TEST_F(ReadyReachTest, ReadyUntilAtTheEdges) {
  auto sub = open();
  const Step s = hearUntil(*sub, 20000);
  EXPECT_EQ(sub->readyUntil(0), s.readyUntilMs);
  EXPECT_EQ(sub->readyUntil(s.readyUntilMs - 1), s.readyUntilMs);
  EXPECT_EQ(sub->readyUntil(s.readyUntilMs), s.readyUntilMs) << "the end is not in the stretch";
  EXPECT_EQ(sub->readyUntil(90000), 90000);
}

// A piece heard before the translator came waits for it: a seek that is no
// jump keeps it, a jump drops it.
TEST_F(ReadyReachTest, APieceWaitingForTheTranslatorStaysForANonJump) {
  rec.cues = {{2000, 4000, "Hello there."}};
  auto sub = open(30000ms, false);
  const Step asked = sub->step();
  ASSERT_EQ(asked.status, StepStatus::kTranslatorNeeded);
  EXPECT_FALSE(sub->seek(asked.fromMs + 5000));
  sub->setTranslator(&translator);
  const Step s = sub->step();
  ASSERT_EQ(s.status, StepStatus::kCues);
  EXPECT_EQ(s.fromMs, asked.fromMs);
  EXPECT_EQ(rec.calls().size(), 1u) << "the piece is not heard again";
}

TEST_F(ReadyReachTest, APieceWaitingForTheTranslatorGoesForAJump) {
  rec.cues = {{2000, 4000, "Hello there."}};
  auto sub = open(30000ms, false);
  ASSERT_EQ(sub->step().status, StepStatus::kTranslatorNeeded);
  EXPECT_TRUE(sub->seek(60000));
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().fromMs, 60000);
}
