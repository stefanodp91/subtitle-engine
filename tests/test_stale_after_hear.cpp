#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_feed.hpp"
#include "fake_recognizer.hpp"
#include "file_source.hpp"
#include "subtitle_engine/subtitler.hpp"

using namespace subtitle_engine;
using namespace std::chrono_literals;

namespace {

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }

// Translates as FakeTranslator; while held, a translation waits until let go.
class HeldTranslator : public TextTranslator {
 public:
  std::vector<std::string> translate(const std::vector<std::string>& lines) override {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      entered_ = true;
      changed_.notify_all();
      changed_.wait(lock, [&] { return !held_; });
    }
    std::vector<std::string> out;
    for (const auto& l : lines) out.push_back("IT:" + l);
    return out;
  }
  void hold() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = true;
    entered_ = false;
  }
  bool waitEntered(std::chrono::milliseconds limit) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, limit, [&] { return entered_; });
  }
  void letGo() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = false;
    changed_.notify_all();
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  bool held_ = false;
  bool entered_ = false;
};

// Waits until the feed holds audio from fromMs to at least untilMs.
bool fedFrom(const AudioFeed& feed, int64_t fromMs, int64_t untilMs) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (std::chrono::steady_clock::now() < deadline) {
    const AudioFeed::State s = feed.state();
    if (s.startMs == fromMs && s.endMs >= untilMs) return true;
    feed.waitForChange(20ms);
  }
  return false;
}

}  // namespace

// A jump that comes while the step translates: the step was heard for the old
// place, and returns "cancelled"; the next step hears from the jump, all of it.
TEST(StaleAfterHear, AJumpDuringTheTranslationCancelsTheStep) {
  FileSource source{fixture("audio_long.mkv")};
  FakeRecognizer rec;
  for (int64_t at = 0; at < 120000; at += 3000) rec.cues.push_back({at, at + 2000, "A line."});
  HeldTranslator translator;
  SubtitlerSpec s;
  s.targetLanguage = "it";
  s.config.waitPoll = 20ms;
  std::string error;
  auto sub = Subtitler::open(rec, source, s, nullptr, &error);
  ASSERT_TRUE(sub) << error;
  sub->setTranslator(&translator);
  sub->seek(30000);
  ASSERT_EQ(sub->step().status, StepStatus::kCues);

  translator.hold();
  Step held;
  std::thread worker([&] { held = sub->step(); });
  const bool entered = translator.waitEntered(5s);
  if (!entered) translator.letGo();
  if (!entered) worker.join();
  ASSERT_TRUE(entered) << "the step never translated";
  const size_t heardBefore = rec.calls().size();
  sub->seek(20000);
  std::this_thread::sleep_for(300ms);  // the feed reads from the jump meanwhile
  translator.letGo();
  worker.join();
  EXPECT_EQ(held.status, StepStatus::kCancelled);

  Step next = sub->step();
  ASSERT_EQ(next.status, StepStatus::kCues) << next.errorCode;
  EXPECT_EQ(next.fromMs, 20000);
  const auto calls = rec.calls();
  ASSERT_GT(calls.size(), heardBefore);
  EXPECT_EQ(calls[heardBefore].startMs, 20000) << "the jump's audio was dropped";
}

// What a step no longer needs, asked to drop after a jump moved the feed: the
// feed keeps the audio from the jump.
TEST(StaleAfterHear, ADropFromBeforeAJumpKeepsTheJumpsAudio) {
  FileSource source{fixture("audio_long.mkv")};
  std::string error;
  auto feed = AudioFeed::open(source, "", 20ms, 60000ms, &error);
  ASSERT_TRUE(feed) << error;
  ASSERT_TRUE(fedFrom(*feed, 0, 5000));
  const uint64_t seen = feed->seeks();
  feed->seek(20000);
  ASSERT_TRUE(fedFrom(*feed, 20000, 24000));
  feed->dropBefore(45000, seen);
  EXPECT_EQ(feed->state().startMs, 20000);
}
