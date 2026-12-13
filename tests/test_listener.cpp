#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "file_source.hpp"
#include "subtitle_engine/audio_reader.hpp"
#include "subtitle_engine/listener.hpp"

using namespace subtitle_engine;
using Clock = std::chrono::steady_clock;

namespace {

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }
bool exists(const std::string& path) { return std::ifstream(path).good(); }

// The whisper base model for speed (the small one only on the films), with its own alignment heads.
ListenerSpec baseSpec() {
  ListenerSpec spec;
  spec.modelPath = fixture("whisper/ggml-base-q5_1.bin");
  spec.vadPath = fixture("whisper/ggml-silero-v6.2.0.bin");
  spec.heads = AlignmentHeads::kBase;
  return spec;
}

// durationMs of a fixture's audio from fromMs, as whisper hears it.
std::vector<float> samples(const std::string& name, int64_t fromMs, int64_t durationMs) {
  FileSource source(fixture(name));
  std::string error;
  auto reader = AudioReader::open(source, {}, &error);
  EXPECT_TRUE(reader) << error;
  std::vector<float> out;
  if (!reader) return out;
  if (fromMs > 0) EXPECT_TRUE(reader->seek(fromMs));
  const size_t want = static_cast<size_t>(durationMs * kSampleRate / 1000);
  int64_t first = 0;
  while (out.size() < want && reader->pull(&out, &first) == PullResult::kSamples) {
  }
  if (out.size() > want) out.resize(want);
  return out;
}

class ListenerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (!exists(fixture("whisper/ggml-base-q5_1.bin")) || !exists(fixture("speech/english.mkv")))
      GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
    std::string error;
    listener_ = Listener::open(baseSpec(), &error);
    ASSERT_TRUE(listener_) << error;
  }
  std::unique_ptr<Listener> listener_;
};

std::string allText(const Heard& heard) {
  std::string out;
  for (const auto& c : heard.cues) out += c.cue.text + " ";
  return out;
}

}  // namespace

TEST_F(ListenerTest, HearsEnglishSentence) {
  auto audio = samples("speech/english.mkv", 0, 8000);
  Heard heard = listener_->hear(audio.data(), audio.size(), 0, {});
  EXPECT_NE(allText(heard).find("station"), std::string::npos) << allText(heard);
  EXPECT_EQ(heard.detectedLanguage, "en");
  EXPECT_TRUE(heard.spoken);
  EXPECT_FALSE(heard.cancelled);
}

TEST_F(ListenerTest, ReportsConfidence) {  // DEC-886
  auto audio = samples("speech/english.mkv", 0, 8000);
  Heard heard = listener_->hear(audio.data(), audio.size(), 0, {});
  ASSERT_FALSE(heard.cues.empty());
  for (const auto& c : heard.cues) {
    EXPECT_GT(c.sure, 0.0);
    EXPECT_LE(c.sure, 1.0);
    EXPECT_GT(c.tokens, 0);
  }
}

TEST_F(ListenerTest, DetectsItalian) {
  auto audio = samples("speech/italian.mkv", 0, 10000);
  EXPECT_EQ(listener_->hear(audio.data(), audio.size(), 0, {}).detectedLanguage, "it");
}

// whisper.cpp 1.9.5 detected the language with the audio length of the
// call before: after a short piece it looked only at the start of a longer one.
// Here a piece of tone then speech is heard after two seconds of tone.
TEST_F(ListenerTest, DetectsOnTheWholePieceAfterAShortOne) {
  auto tone = samples("speech/english.mkv", 30000, 2000);
  auto toneThenSpeech = samples("speech/english.mkv", 44000, 16000);  // the voice is back at about 52 s
  listener_->hear(tone.data(), tone.size(), 30000, {});
  Heard heard = listener_->hear(toneThenSpeech.data(), toneThenSpeech.size(), 44000, {});
  EXPECT_EQ(heard.detectedLanguage, "en");
  EXPECT_NE(allText(heard).find("snow"), std::string::npos) << allText(heard);
}

// How sure whisper is of the language it detected; 1 for a language asked for (BUG-858).
TEST_F(ListenerTest, ReportsLanguageSure) {
  auto audio = samples("speech/english.mkv", 0, 8000);
  Heard heard = listener_->hear(audio.data(), audio.size(), 0, {});
  EXPECT_GT(heard.languageSure, 0.5);
  EXPECT_LE(heard.languageSure, 1.0);
  HearOptions asked;
  asked.language = "en";
  EXPECT_EQ(listener_->hear(audio.data(), audio.size(), 0, asked).languageSure, 1.0);
}

// BUG-858: the language is detected with the encoder on 30 s, as whisper was
// trained, not on the short piece's length the words are heard with. On this
// piece (the last words, then the tone) the short encoder heard Indonesian.
TEST_F(ListenerTest, DetectsTheLanguageOnTheFullContext) {
  auto audio = samples("speech/english.mkv", 28000, 2500);
  HearOptions full;
  full.detectCtx = 1500;
  Heard heard = listener_->hear(audio.data(), audio.size(), 28000, full);
  EXPECT_EQ(heard.detectedLanguage, "en");
  EXPECT_GT(heard.languageSure, 0.0);
  EXPECT_LT(heard.languageSure, 1.0);
}

// DEC-1161: with no length asked, the language is detected on the piece's own,
// where this base model hears Indonesian (the small one hears English there).
TEST_F(ListenerTest, DetectsOnThePieceItselfWithNoContextAsked) {
  auto audio = samples("speech/english.mkv", 28000, 2500);
  Heard heard = listener_->hear(audio.data(), audio.size(), 28000, {});
  EXPECT_NE(heard.detectedLanguage, "en");
}

// The words keep the piece's own encoder length after a detection on 30 s, and
// after a piece heard in a language asked for: the same text either way.
TEST_F(ListenerTest, HearsTheSameAfterADetection) {
  auto audio = samples("speech/english.mkv", 0, 8000);
  HearOptions asked;
  asked.language = "en";
  const std::string before = allText(listener_->hear(audio.data(), audio.size(), 0, asked));
  listener_->hear(audio.data(), audio.size(), 0, {});
  const std::string after = allText(listener_->hear(audio.data(), audio.size(), 0, asked));
  EXPECT_EQ(before, after);
}

// A piece with no samples, after one with speech: whisper.cpp would decode the
// audio of the call before again (it keeps its spectrogram) and abort in the word
// timing; the listener hears nothing instead.
TEST_F(ListenerTest, NoSamplesHearsNothing) {
  for (int64_t from = 0; from <= 12000; from += 1000) {
    auto audio = samples("speech/english.mkv", from, 17000);
    ASSERT_FALSE(listener_->hear(audio.data(), audio.size(), from, {}).cues.empty());
    Heard heard = listener_->hear(audio.data(), 0, 60000, {});
    EXPECT_TRUE(heard.cues.empty()) << "after a piece from " << from << ": " << allText(heard);
    EXPECT_FALSE(heard.spoken);
  }
}

TEST_F(ListenerTest, KeepsFilmTime) {
  auto audio = samples("speech/english.mkv", 60000, 8000);
  HearOptions options;
  options.language = "en";
  Heard heard = listener_->hear(audio.data(), audio.size(), 60000, options);
  ASSERT_FALSE(heard.cues.empty());
  EXPECT_GE(heard.cues.front().cue.startMs, 60000);
}

TEST_F(ListenerTest, CancelStopsQuickly) {
  auto audio = samples("speech/english.mkv", 0, 20000);
  std::atomic<bool> cancel{false};
  HearOptions options;
  options.cancelled = [&] { return cancel.load(); };
  std::thread later([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    cancel = true;
  });
  const auto start = Clock::now();
  Heard heard = listener_->hear(audio.data(), audio.size(), 0, options);
  later.join();
  EXPECT_TRUE(heard.cancelled);
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count(), 1000);
}

TEST(Listener, MissingModelFails) {
  ListenerSpec spec = baseSpec();
  spec.modelPath = fixture("whisper/no-such-model.bin");
  std::string error;
  EXPECT_FALSE(Listener::open(spec, &error));
  EXPECT_EQ(error, "model_load_failed");
}
