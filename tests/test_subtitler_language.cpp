// The audio's language, when the track does not say it, is fixed only
// from a piece whisper is sure of; the pieces heard before are not ready, not
// saved, and are heard again in the language fixed.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "fake_recognizer.hpp"
#include "file_source.hpp"
#include "subtitle_engine/subtitler.hpp"

using namespace subtitle_engine;
using namespace std::chrono_literals;

namespace {

constexpr const char* kLaugh = "\xE5\x93\x88\xE5\x93\x88\xE5\x93\x88";  // what whisper wrote for a laugh in Chinese

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }

// An empty folder of the test's own: no file of an earlier run.
std::string folder(const std::string& name) {
  const std::string dir = std::string(SE_TMP) + "/language_" + name;
  ::mkdir(dir.c_str(), 0755);
  std::remove((dir + "/subtitles.json").c_str());
  return dir;
}

std::string readAll(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

SubtitlerSpec spec() {
  SubtitlerSpec s;
  s.targetLanguage = "it";
  s.config.waitPoll = 20ms;
  return s;
}

std::unique_ptr<Subtitler> openSubtitler(SpeechRecognizer& rec, MediaSource& source, SubtitlerSpec s) {
  std::string error;
  auto sub = Subtitler::open(rec, source, std::move(s), nullptr, &error);
  EXPECT_TRUE(sub) << error;
  return sub;
}

struct StepsRun {
  std::vector<Step> steps;
  std::string allText() const {
    std::string out;
    for (const auto& s : steps)
      for (const auto& c : s.cues) out += c.text + "\n";
    return out;
  }
};

// Steps until untilMs is ready (or the film ends).
StepsRun stepUntil(Subtitler& sub, int64_t untilMs) {
  StepsRun run;
  for (int i = 0; i < 20; ++i) {
    Step s = sub.step();
    EXPECT_NE(s.status, StepStatus::kError) << s.errorCode;
    run.steps.push_back(s);
    if (s.readyUntilMs >= untilMs || s.status != StepStatus::kCues) break;
  }
  return run;
}

// Whether a piece starting at fromMs (the audio's first packet may come a few ms later) was heard in language.
bool heardIn(const FakeRecognizer& rec, int64_t fromMs, const std::string& language) {
  for (const auto& c : rec.calls())
    if (c.startMs >= fromMs && c.startMs < fromMs + 100 && c.language == language) return true;
  return false;
}

class LanguageTest : public ::testing::Test {
 protected:
  // A line in each of the first pieces (0-8 s, 8-24 s, 24-44 s), in whatever language they are heard.
  void SetUp() override { rec.cues = {{2000, 3000, "One."}, {10000, 12000, "Two."}, {30000, 32000, "Three."}}; }
  FileSource source{fixture("audio_long.mkv")};
  FakeRecognizer rec;
  FakeTranslator translator;
};

}  // namespace

// A laugh opens the first piece: it is heard as Chinese, but whisper is not sure.
TEST_F(LanguageTest, UnsurePieceIsNotReadyAndIsHeardAgain) {
  rec.languages = {{0, 8000, "zh", 0.3}};
  rec.cues = {{2000, 3000, kLaugh, 0.9, 5, INT64_MIN, INT64_MAX, "zh"},
              {2000, 3000, "Ha ha.", 0.9, 5, INT64_MIN, INT64_MAX, "en"},
              {10000, 12000, "Watch me drive.", 0.9, 5, INT64_MIN, INT64_MAX, "en"}};
  SubtitlerSpec s = spec();
  s.storePath = folder("unsure") + "/subtitles.json";
  s.mediaId = "film-v1";
  auto sub = openSubtitler(rec, source, s);
  sub->setTranslator(&translator);

  Step first = sub->step();
  EXPECT_TRUE(first.cues.empty());
  EXPECT_EQ(first.audioLanguage, "");
  EXPECT_EQ(sub->readyUntil(0), 0) << "an unsure piece is not ready";

  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
  EXPECT_TRUE(heardIn(rec, 0, "en")) << "the unsure piece is heard again in the language fixed";
  EXPECT_EQ(run.allText().find(kLaugh), std::string::npos) << run.allText();
  EXPECT_NE(run.allText().find("IT:Ha ha."), std::string::npos) << run.allText();
  EXPECT_EQ(readAll(s.storePath).find(kLaugh), std::string::npos);
}

TEST_F(LanguageTest, SureLanguageFixesAtOnce) {
  rec.languages = {{0, 8000, "en", 0.8}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  Step first = sub->step();
  EXPECT_EQ(first.audioLanguage, "en");
  EXPECT_GT(first.readyUntilMs, first.fromMs);
  EXPECT_EQ(rec.calls().size(), 1u);
}

// A word or two of speech, in which whisper was 0.7 sure of another language: not enough to fix it.
TEST_F(LanguageTest, AShortSpeechMustBeSurer) {
  rec.script = {{2000, 3500}, {9000, 1000000}};
  rec.languages = {{0, 3000, "vi", 0.7}, {3000, 24000, "en", 0.7}};  // the first piece ends at the pause
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "");
  StepsRun run = stepUntil(*sub, 20000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
  for (const auto& c : rec.calls()) EXPECT_NE(c.language, "vi") << "heard from " << c.startMs;
}

TEST_F(LanguageTest, AShortSpeechWhisperIsVerySureOfFixesIt) {
  rec.script = {{2000, 3500}, {9000, 1000000}};
  rec.languages = {{0, 8000, "fr", 0.8}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "fr");
}

// The speech adds up over the piece, and as much as languageShortSpeech is no longer short.
TEST_F(LanguageTest, SpeechInPartsIsNotShort) {
  rec.script = {{1000, 2300}, {2400, 3600}, {9000, 1000000}};  // too short a pause to end the piece
  rec.languages = {{0, 8000, "fr", 0.6}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "fr");
}

TEST_F(LanguageTest, HowShortAndHowSureComeFromTheConfig) {
  rec.script = {{2000, 3500}, {9000, 1000000}};
  rec.languages = {{0, 8000, "fr", 0.7}};
  SubtitlerSpec shorter = spec();
  shorter.config.languageShortSpeech = 1500ms;
  auto sub = openSubtitler(rec, source, shorter);
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "fr");

  SubtitlerSpec lower = spec();
  lower.config.languageSureShort = 0.65;
  FileSource again(fixture("audio_long.mkv"));
  sub = openSubtitler(rec, again, lower);
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "fr");
}

// A lower value for the short speech does not make it easier than the rest.
TEST_F(LanguageTest, AShortSpeechIsNeverEasier) {
  rec.script = {{2000, 3500}, {9000, 1000000}};
  rec.languages = {{0, 8000, "vi", 0.6}, {8000, 24000, "en", 0.95}};
  SubtitlerSpec s = spec();
  s.config.languageSure = 0.9;
  s.config.languageSureShort = 0.5;
  auto sub = openSubtitler(rec, source, s);
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "");
}

// An unsure short piece still votes: it counts among the tries.
TEST_F(LanguageTest, AShortSpeechStillVotes) {
  rec.script = {{2000, 3500}, {9000, 1000000}};
  rec.languages = {{0, 8000, "en", 0.7}, {8000, 24000, "zh", 0.4}, {24000, 48000, "en", 0.3}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  EXPECT_EQ(stepUntil(*sub, 50000).steps.back().audioLanguage, "en");
}

// Never sure: after languageTries pieces with speech the language most heard wins.
TEST_F(LanguageTest, MostVotedLanguageAfterTries) {
  rec.languages = {{0, 8000, "en", 0.4}, {8000, 24000, "zh", 0.45}, {24000, 48000, "en", 0.3}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  StepsRun run = stepUntil(*sub, 50000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
  EXPECT_TRUE(heardIn(rec, 0, "en"));
  for (const auto& c : rec.calls()) EXPECT_NE(c.language, "zh") << "heard from " << c.startMs;
}

// One vote each: the surest language wins.
TEST_F(LanguageTest, TieGoesToTheSurest) {
  rec.languages = {{0, 8000, "en", 0.4}, {8000, 24000, "zh", 0.45}, {24000, 48000, "fr", 0.3}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  StepsRun run = stepUntil(*sub, 50000);
  EXPECT_EQ(run.steps.back().audioLanguage, "zh");
}

// A piece with no speech does not vote, however sure whisper is.
TEST_F(LanguageTest, MusicDoesNotVote) {
  rec.script = {{15000, 1000000}};
  rec.cues = {{2000, 3000, "La la la."}, {16000, 18000, "Hello."}};
  rec.languages = {{0, 8000, "la", 0.95}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
}

// On music with no language known whisper guesses one, and may write a line in it: shown only when it is
// sure enough of the language. The time of the music is ready all the same.
TEST_F(LanguageTest, WithNoSpeechALineIsShownOnlyInALanguageWhisperIsSureOf) {
  rec.script = {{28000, 1000000}};
  rec.cues = {{2000, 3000, "Vaari."}, {10000, 12000, "Come in."}, {30000, 32000, "Three."}};
  rec.languages = {{0, 8000, "te", 0.6}, {8000, 24000, "en", 0.8}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  Step first = sub->step();
  EXPECT_TRUE(first.cues.empty());
  EXPECT_GT(first.readyUntilMs, 0);
  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.allText().find("Vaari"), std::string::npos) << run.allText();
  EXPECT_NE(run.allText().find("Come in."), std::string::npos) << run.allText();
}

TEST_F(LanguageTest, HowSureWithNoSpeechComesFromTheConfig) {
  rec.script = {};
  rec.sure = 0.6;
  SubtitlerSpec s = spec();
  s.config.languageSureNoSpeech = 0.55;
  auto sub = openSubtitler(rec, source, s);
  EXPECT_NE(stepUntil(*sub, 30000).allText().find("One."), std::string::npos);
}

// With the language known what whisper hears where the detector hears nobody stays: it is often a
// voice under the music.
TEST_F(LanguageTest, WithTheLanguageKnownALineWithNoSpeechStays) {
  rec.script = {};
  SubtitlerSpec s = spec();
  s.trackLanguage = "eng";
  auto sub = openSubtitler(rec, source, s);
  sub->setTranslator(&translator);
  EXPECT_NE(stepUntil(*sub, 30000).allText().find("IT:One."), std::string::npos);
}

// One syllable without end is no speech: it fixes no language, however sure whisper is of it.
TEST_F(LanguageTest, ASyllableRepeatedWithoutEndDoesNotVote) {
  std::string endless;
  for (int i = 0; i < 50; ++i) endless += "\u0DC3\u0DD2";
  rec.cues = {{2000, 3000, endless}, {10000, 12000, "Two."}, {30000, 32000, "Three."}};
  rec.languages = {{0, 8000, "nn", 0.9}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
  EXPECT_EQ(run.allText().find("\u0DC3"), std::string::npos);
  EXPECT_NE(run.allText().find("IT:Two."), std::string::npos) << run.allText();
}

// Exactly as sure as asked is sure enough.
TEST_F(LanguageTest, WithNoSpeechTheThresholdItselfIsEnough) {
  rec.script = {};
  rec.sure = 0.7;
  auto sub = openSubtitler(rec, source, spec());
  EXPECT_NE(stepUntil(*sub, 30000).allText().find("One."), std::string::npos);
}

// A line mostly made of a loop of words over a voice: it votes only when whisper is sure of the language.
TEST_F(LanguageTest, ALoopOfWordsVotesOnlyInASureLanguage) {
  std::string endless = "aga";
  for (int i = 0; i < 50; ++i) endless += " aga";
  rec.cues = {{2000, 3000, endless}, {10000, 12000, "Two."}, {30000, 32000, "Three."}};
  rec.languages = {{0, 8000, "hi", 0.6}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.steps.back().audioLanguage, "en");
  EXPECT_EQ(run.allText().find("aga"), std::string::npos) << run.allText();

  rec.languages = {{0, 8000, "fr", 0.9}};
  auto sure = openSubtitler(rec, source, spec());
  sure->setTranslator(&translator);
  EXPECT_EQ(sure->step().audioLanguage, "fr");
}

// Only the looped line goes: the others of the same piece stay, and vote.
TEST_F(LanguageTest, ALoopOverAVoiceTakesNoOtherLineAway) {
  rec.cues = {{1000, 1900, "No, no, no, no, no, no!"}, {2000, 3000, "Help me."}, {30000, 32000, "Three."}};
  rec.languages = {{0, 8000, "en", 0.6}};
  auto sub = openSubtitler(rec, source, spec());
  sub->setTranslator(&translator);
  Step first = sub->step();
  EXPECT_EQ(first.audioLanguage, "en");
  ASSERT_EQ(first.cues.size(), 1u);
  EXPECT_EQ(first.cues[0].text, "IT:Help me.");
}

// With the double listen too, what is not kept leaves the time of the music ready.
TEST_F(LanguageTest, WithTheDoubleListenMusicWithNoSpeechIsReadyWithNoLines) {
  rec.script = {};
  rec.sure = 0.6;
  SubtitlerSpec s = spec();
  s.config.second.enabled = true;
  auto sub = openSubtitler(rec, source, s);
  StepsRun run = stepUntil(*sub, 30000);
  EXPECT_EQ(run.allText(), "");
  EXPECT_GE(sub->readyUntil(0), 30000);
}

// A line packed into a moment makes the piece end there, to hear it again: not when it is not kept.
TEST_F(LanguageTest, APackedLineNotKeptIsNotHeardAgain) {
  rec.script = {};
  rec.sure = 0.6;
  rec.cues = {{2000, 2050, "(a long and dramatic music)"}};
  auto sub = openSubtitler(rec, source, spec());
  Step first = sub->step();
  EXPECT_FALSE(first.timing.reheard);
  EXPECT_GT(first.readyUntilMs, 5000);
}

// 0.8 is sure by default, not with 0.85; two tries, not three: the second unsure piece fixes the language.
TEST_F(LanguageTest, ThresholdAndTriesFromTheConfig) {
  rec.languages = {{0, 8000, "en", 0.8}, {8000, 24000, "en", 0.7}};
  SubtitlerSpec s = spec();
  s.config.languageSure = 0.85;
  s.config.languageTries = 2;
  auto sub = openSubtitler(rec, source, s);
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "");
  EXPECT_EQ(sub->step().audioLanguage, "en");
  StepsRun run = stepUntil(*sub, 8000);
  EXPECT_TRUE(heardIn(rec, 0, "en"));
}

namespace {

// A file of the subtitles saved for the first 8 s, with audioLanguage and, when rule >= 0, its language_rule.
void writeStore(const std::string& path, const std::string& audioLanguage, int rule) {
  std::ofstream out(path, std::ios::trunc);
  out << R"({"format":2,"media_id":"film-v1","target_language":"it","audio_language":")" << audioLanguage << R"(",)";
  if (rule >= 0) out << R"("language_rule":)" << rule << ",";
  out << R"("model":"","ranges":[[0,8000]],"cues":[{"start_ms":1000,"end_ms":3000,"text":"Ciao."}]})";
}

SubtitlerSpec storedSpec(const std::string& path) {
  SubtitlerSpec s = spec();
  s.storePath = path;
  s.mediaId = "film-v1";
  return s;
}

}  // namespace

// A language saved by an engine before 0.8.1 may be wrong: it is heard again, the cues stay.
TEST_F(LanguageTest, SavedLanguageWithoutRuleIsHeardAgain) {
  const std::string path = folder("no_rule") + "/subtitles.json";
  writeStore(path, "jw", -1);
  auto sub = openSubtitler(rec, source, storedSpec(path));
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->readyUntil(0), 8000) << "the saved stretch stays";
  Step s = sub->step();
  EXPECT_EQ(s.audioLanguage, "en");
  for (const auto& c : rec.calls()) EXPECT_NE(c.language, "jw");
}

TEST_F(LanguageTest, SavedLanguageWithRuleIsKept) {
  const std::string path = folder("rule") + "/subtitles.json";
  writeStore(path, "fr", 3);
  auto sub = openSubtitler(rec, source, storedSpec(path));
  sub->setTranslator(&translator);
  sub->step();
  ASSERT_FALSE(rec.calls().empty());
  EXPECT_EQ(rec.calls().front().language, "fr");
}

// Fixed by the rule of an earlier engine, which a short piece could lead astray: heard again.
TEST_F(LanguageTest, SavedLanguageOfTheRuleBeforeIsHeardAgain) {
  const std::string path = folder("rule_before") + "/subtitles.json";
  writeStore(path, "fr", 2);
  auto sub = openSubtitler(rec, source, storedSpec(path));
  sub->setTranslator(&translator);
  EXPECT_EQ(sub->step().audioLanguage, "en");
}

TEST_F(LanguageTest, SavedEmptyLanguageIsHeardAgain) {
  const std::string path = folder("empty") + "/subtitles.json";
  writeStore(path, "", 3);
  auto sub = openSubtitler(rec, source, storedSpec(path));
  sub->setTranslator(&translator);
  Step s = sub->step();
  EXPECT_EQ(s.audioLanguage, "en");
  ASSERT_FALSE(rec.calls().empty());
  EXPECT_EQ(rec.calls().front().language, "");
}

TEST_F(LanguageTest, SavesTheLanguageRule) {
  const std::string path = folder("saves_rule") + "/subtitles.json";
  auto sub = openSubtitler(rec, source, storedSpec(path));
  sub->setTranslator(&translator);
  sub->step();
  EXPECT_NE(readAll(path).find(R"("language_rule":3)"), std::string::npos) << readAll(path);
}
