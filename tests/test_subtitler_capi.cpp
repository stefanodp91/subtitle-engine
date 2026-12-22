#include <gtest/gtest.h>
#include <sys/stat.h>

#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

#include "subtitle_engine_c.h"
#include "test_helpers.hpp"

using nlohmann::json;

namespace {

std::string fixture(const std::string& name) { return std::string(SE_FIXTURES) + "/" + name; }
bool exists(const std::string& path) { return std::ifstream(path).good(); }

json takeJson(char* s) {
  json j = json::parse(s);
  se_free(s);
  return j;
}

std::string errorCode(char* error) {
  if (!error) return "";
  json j = takeJson(error);
  return j.at("code").get<std::string>();
}

// A media source in plain C over a file; failing: every read is an error.
struct CFile {
  std::FILE* file = nullptr;
  bool failing = false;
};

long long readFile(void* opaque, unsigned long long offset, unsigned char* buffer, unsigned long long length) {
  auto* f = static_cast<CFile*>(opaque);
  if (f->failing) return SE_READ_ERROR;
  std::fseek(f->file, static_cast<long>(offset), SEEK_SET);
  const size_t got = std::fread(buffer, 1, static_cast<size_t>(length), f->file);
  return got > 0 ? static_cast<long long>(got) : SE_READ_END;
}

se_media_source sourceOver(CFile* f, const std::string& path) {
  f->file = std::fopen(path.c_str(), "rb");
  std::fseek(f->file, 0, SEEK_END);
  const long size = std::ftell(f->file);
  return se_media_source{f, readFile, size};
}

std::string listenerSpec() {
  return json{{"model", fixture("whisper/ggml-base-q5_1.bin")},
              {"vad", fixture("whisper/ggml-silero-v6.2.0.bin")},
              {"alignment_heads", "base"}}
      .dump();
}

std::string translatorSpec() {
  auto f = modelFiles("enit");
  return json{{"models", json::array({{{"model", f.model}, {"vocab", f.vocab}, {"lex", f.lex}}})}}.dump();
}

bool haveSpeech() {
  return exists(fixture("whisper/ggml-base-q5_1.bin")) && exists(fixture("speech/english.mkv")) &&
         exists(modelFiles("enit").model);
}

}  // namespace

TEST(ListenerCapi, ReportsMissingModel) {
  char* error = nullptr;
  json spec{{"model", fixture("whisper/no-such-model.bin")}, {"vad", fixture("whisper/ggml-silero-v6.2.0.bin")}};
  EXPECT_EQ(se_listener_open(spec.dump().c_str(), &error), nullptr);
  EXPECT_EQ(errorCode(error), "model_load_failed");
}

TEST(SubtitlerCapi, RoundTripsOnFixture) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  se_translator* translator = se_translator_open(translatorSpec().c_str(), &error);
  ASSERT_NE(translator, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
  se_subtitler* sub = se_subtitler_open(listener, &source, R"({"target_language":"it"})", nullptr, nullptr, &error);
  ASSERT_NE(sub, nullptr) << errorCode(error);
  ASSERT_EQ(se_subtitler_set_translator(sub, translator, &error), 1);
  char* step = se_subtitler_step(sub, &error);
  ASSERT_NE(step, nullptr) << errorCode(error);
  json j = takeJson(step);
  EXPECT_EQ(j.at("status"), "cues");
  EXPECT_EQ(j.at("audio_language"), "en");
  bool found = false;
  for (const auto& c : j.at("cues")) found = found || c.at("text").get<std::string>().find("stazione") != std::string::npos;
  EXPECT_TRUE(found) << j.dump();
  se_subtitler_close(sub);
  se_translator_close(translator);
  se_listener_close(listener);
  std::fclose(f.file);
}

TEST(SubtitlerCapi, SeekAndReadyUntilWithoutASubtitler) {
  EXPECT_EQ(se_subtitler_seek(nullptr, 5000), 0);
  EXPECT_EQ(se_subtitler_ready_until(nullptr, 5000), 5000);
}

// A seek says whether it is a jump; what is ready reaches the step's end.
TEST(SubtitlerCapi, SeekSaysAJumpAndReadyUntilTheStretch) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
  se_subtitler* sub = se_subtitler_open(listener, &source, R"({"target_language":"en","config":{"jump_margin_ms":30000}})",
                                        nullptr, nullptr, &error);
  ASSERT_NE(sub, nullptr) << errorCode(error);
  char* step = se_subtitler_step(sub, &error);
  ASSERT_NE(step, nullptr) << errorCode(error);
  json j = takeJson(step);
  ASSERT_EQ(j.at("status"), "cues") << j.dump();
  const long long from = j.at("from_ms"), until = j.at("ready_until_ms");
  EXPECT_EQ(se_subtitler_ready_until(sub, from), until);
  EXPECT_EQ(se_subtitler_seek(sub, from + 100), 0) << "ready, the queue goes on from its end";
  EXPECT_EQ(se_subtitler_seek(sub, until + 10000), 0) << "within the margin";
  EXPECT_EQ(se_subtitler_seek(sub, until + 40000), 1);
  se_subtitler_close(sub);
  se_listener_close(listener);
  std::fclose(f.file);
}

// Every step says the film's duration, for a caller's progress.
TEST(SubtitlerCapi, StepSaysTheFilmDuration) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
  se_subtitler* sub = se_subtitler_open(listener, &source, R"({"target_language":"en"})", nullptr, nullptr, &error);
  ASSERT_NE(sub, nullptr) << errorCode(error);
  char* step = se_subtitler_step(sub, &error);
  ASSERT_NE(step, nullptr) << errorCode(error);
  json j = takeJson(step);
  ASSERT_TRUE(j.contains("media_ms")) << j.dump();
  EXPECT_GE(j.at("media_ms").get<int64_t>(), j.at("ready_until_ms").get<int64_t>());
  se_subtitler_close(sub);
  se_listener_close(listener);
  std::fclose(f.file);
}

TEST(SubtitlerCapi, RejectsMalformedSpec) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("audio_ac3.mkv"));
  EXPECT_EQ(se_subtitler_open(listener, &source, "{", nullptr, nullptr, &error), nullptr);
  EXPECT_EQ(errorCode(error), "invalid_argument");
  error = nullptr;
  EXPECT_EQ(se_subtitler_open(listener, nullptr, R"({"target_language":"it"})", nullptr, nullptr, &error), nullptr);
  EXPECT_EQ(errorCode(error), "invalid_argument");
  error = nullptr;
  se_media_source noRead{&f, nullptr, source.size};
  EXPECT_EQ(se_subtitler_open(listener, &noRead, R"({"target_language":"it"})", nullptr, nullptr, &error), nullptr);
  EXPECT_EQ(errorCode(error), "invalid_argument");
  se_listener_close(listener);
  std::fclose(f.file);
}

TEST(SubtitlerCapi, ReadErrorReported) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  const std::string path = fixture("audio_ac3.mkv");
  se_media_source source = sourceOver(&f, path);
  f.failing = true;
  EXPECT_EQ(se_subtitler_open(listener, &source, R"({"target_language":"it"})", nullptr, nullptr, &error), nullptr);
  ASSERT_NE(error, nullptr);
  json j = takeJson(error);
  EXPECT_EQ(j.at("code"), "io_error");
  EXPECT_EQ(j.at("message").get<std::string>().find(SE_FIXTURES), std::string::npos);
  se_listener_close(listener);
  std::fclose(f.file);
}

TEST(SubtitlerCapi, LoadsSavedSubtitles) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  const std::string dir = std::string(SE_TMP) + "/capi_store";
  ::mkdir(dir.c_str(), 0755);
  const std::string path = dir + "/english.json";
  std::remove(path.c_str());
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  se_translator* translator = se_translator_open(translatorSpec().c_str(), &error);
  ASSERT_NE(translator, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
  json spec{{"target_language", "it"}, {"store", {{"path", path}, {"media_id", "english-v1"}}}};
  se_subtitler* sub = se_subtitler_open(listener, &source, spec.dump().c_str(), nullptr, nullptr, &error);
  ASSERT_NE(sub, nullptr) << errorCode(error);
  se_subtitler_set_translator(sub, translator, &error);
  json given = json::array();
  for (int i = 0; i < 2; ++i) {
    json step = takeJson(se_subtitler_step(sub, &error));
    for (const auto& c : step.at("cues")) given.push_back(c);
  }
  se_subtitler_close(sub);
  char* loaded = se_subtitles_load(path.c_str(), "english-v1", "it", &error);
  ASSERT_NE(loaded, nullptr) << errorCode(error);
  EXPECT_EQ(takeJson(loaded).at("cues"), given);
  EXPECT_EQ(se_subtitles_load((dir + "/missing.json").c_str(), "english-v1", "it", &error), nullptr);
  EXPECT_EQ(errorCode(error), "not_found");
  se_translator_close(translator);
  se_listener_close(listener);
  std::fclose(f.file);
}

// Each step that heard a piece says how it spent its time and what the piece held, in numbers.
TEST(SubtitlerCapi, StepSaysHowItSpentItsTime) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
  const json spec{{"target_language", "en"}};
  se_subtitler* sub = se_subtitler_open(listener, &source, spec.dump().c_str(), nullptr, nullptr, &error);
  ASSERT_NE(sub, nullptr) << errorCode(error);
  json step = takeJson(se_subtitler_step(sub, &error));
  ASSERT_EQ(step.at("status"), "cues");
  ASSERT_TRUE(step.contains("timing"));
  const json& t = step.at("timing");
  for (const char* key : {"wait_ms", "speech_probe_ms", "hear_ms", "translate_ms"}) EXPECT_GE(t.at(key).get<double>(), 0.0) << key;
  // A piece cut back by a packed cue covered more than the step made ready; otherwise the same.
  const int64_t ready = step.at("ready_until_ms").get<int64_t>() - step.at("from_ms").get<int64_t>();
  if (t.at("reheard").get<bool>())
    EXPECT_GT(t.at("piece_ms").get<int64_t>(), ready);
  else
    EXPECT_EQ(t.at("piece_ms").get<int64_t>(), ready);
  EXPECT_GE(t.at("speech_ms").get<int64_t>(), 0);
  se_subtitler_close(sub);
  std::fclose(f.file);
  se_listener_close(listener);
}

// Each step with a store says how long its save took, the file written to the disk included;
// without a store it says nothing of it.
TEST(SubtitlerCapi, StepSaysHowLongItsSaveTook) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  const std::string dir = std::string(SE_TMP) + "/capi_store_time";
  ::mkdir(dir.c_str(), 0755);
  const std::string path = dir + "/english.json";
  std::remove(path.c_str());
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  se_translator* translator = se_translator_open(translatorSpec().c_str(), &error);
  ASSERT_NE(translator, nullptr) << errorCode(error);
  for (const bool stored : {true, false}) {
    CFile f;
    se_media_source source = sourceOver(&f, fixture("speech/english.mkv"));
    json spec{{"target_language", "it"}};
    if (stored) spec["store"] = {{"path", path}, {"media_id", "english-v1"}};
    se_subtitler* sub = se_subtitler_open(listener, &source, spec.dump().c_str(), nullptr, nullptr, &error);
    ASSERT_NE(sub, nullptr) << errorCode(error);
    ASSERT_EQ(se_subtitler_set_translator(sub, translator, &error), 1);
    json step = takeJson(se_subtitler_step(sub, &error));
    ASSERT_EQ(step.at("status"), "cues");
    if (stored) {
      ASSERT_TRUE(step.contains("save_ms"));
      EXPECT_GE(step.at("save_ms").get<double>(), 0.0);
    } else {
      EXPECT_FALSE(step.contains("save_ms"));
    }
    se_subtitler_close(sub);
    std::fclose(f.file);
  }
  se_translator_close(translator);
  se_listener_close(listener);
}

// The saved lines read with the same store object the subtitler is given:
// the model that made them must be the one asked for. The plain load keeps
// reading any model. The output is the one a host splits by stretch.
TEST(SubtitlerCapi, SavedLinesOfTheModelAskedFor) {
  const std::string dir = std::string(SE_TMP) + "/capi_store_model";
  ::mkdir(dir.c_str(), 0755);
  const std::string path = dir + "/subtitles.json";
  std::ofstream(path, std::ios::trunc)
      << R"({"format":2,"media_id":"film-v1","target_language":"it","audio_language":"en","model":"speech@1",)"
         R"("ranges":[[0,8000],[20000,28000]],"cues":[{"start_ms":1000,"end_ms":3000,"text":"Ciao."},)"
         R"({"start_ms":20000,"end_ms":21000,"text":"Di nuovo."}]})";
  char* error = nullptr;
  const json store{{"path", path}, {"media_id", "film-v1"}, {"model", "speech@1"}};
  char* loaded = se_subtitles_load_store(store.dump().c_str(), "it", &error);
  ASSERT_NE(loaded, nullptr) << errorCode(error);
  EXPECT_EQ(takeJson(loaded).dump(),
            R"({"audio_language":"en","cues":[{"end_ms":3000,"start_ms":1000,"text":"Ciao."},)"
            R"({"end_ms":21000,"start_ms":20000,"text":"Di nuovo."}],"ranges":[[0,8000],[20000,28000]]})");
  const json other{{"path", path}, {"media_id", "film-v1"}, {"model", "speech@2"}};
  EXPECT_EQ(se_subtitles_load_store(other.dump().c_str(), "it", &error), nullptr);
  EXPECT_EQ(errorCode(error), "other_model");
  EXPECT_EQ(se_subtitles_load_store("not json", "it", &error), nullptr);
  EXPECT_EQ(errorCode(error), "invalid_argument");
  char* plain = se_subtitles_load(path.c_str(), "film-v1", "it", &error);
  ASSERT_NE(plain, nullptr) << errorCode(error);
  se_free(plain);
}

namespace {

// The first step on the English fixture with no language tag, the engine's config as given.
json firstUntaggedStep(const json& spec) {
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  EXPECT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("speech/english_untagged.mkv"));
  se_subtitler* sub = se_subtitler_open(listener, &source, spec.dump().c_str(), nullptr, nullptr, &error);
  EXPECT_NE(sub, nullptr) << errorCode(error);
  json step = takeJson(se_subtitler_step(sub, &error));
  se_subtitler_close(sub);
  std::fclose(f.file);
  se_listener_close(listener);
  return step;
}

bool haveUntagged() { return haveSpeech() && exists(fixture("speech/english_untagged.mkv")); }

}  // namespace

// A step whose piece decided the language says how sure whisper was and how many pieces voted.
TEST(SubtitlerCapi, StepSaysHowSureTheLanguageIs) {
  if (!haveUntagged()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  json step = firstUntaggedStep({{"target_language", "en"}});
  EXPECT_EQ(step.at("audio_language"), "en");
  const json& t = step.at("timing");
  EXPECT_GT(t.at("language_sure").get<double>(), 0.5);
  EXPECT_LE(t.at("language_sure").get<double>(), 1.0);
  EXPECT_EQ(t.at("language_votes").get<int>(), 1);
}

// The threshold and the tries come from the config: never sure enough, the language waits.
TEST(SubtitlerCapi, LanguageRulesFromTheConfig) {
  if (!haveUntagged()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  json step = firstUntaggedStep(
      {{"target_language", "en"}, {"config", {{"language_sure", 1.0}, {"language_tries", 100}}}});
  EXPECT_EQ(step.at("audio_language"), "");
  EXPECT_TRUE(step.at("cues").empty());
  EXPECT_EQ(step.at("ready_until_ms"), step.at("from_ms"));
}

// The language's keys of the config are checked (the first keys the config checks): out of their
// bounds, the spec is not valid.
TEST(SubtitlerCapi, RejectsLanguageKeysOutOfBounds) {
  if (!haveSpeech()) GTEST_SKIP() << "run scripts/fetch_test_models.sh and scripts/make_speech_fixtures.sh";
  char* error = nullptr;
  se_listener* listener = se_listener_open(listenerSpec().c_str(), &error);
  ASSERT_NE(listener, nullptr) << errorCode(error);
  CFile f;
  se_media_source source = sourceOver(&f, fixture("audio_ac3.mkv"));
  for (const json& bad : {json{{"language_sure", -0.1}}, json{{"language_sure", 1.1}}, json{{"language_sure_no_speech", -0.1}}, json{{"language_sure_no_speech", 1.1}}, json{{"language_tries", 0}},
                          json{{"language_detect_ctx", -1}}, json{{"language_detect_ctx", 1501}},
                          json{{"language_wordless_tries", -1}}, json{{"language_sure_short", -0.1}},
                          json{{"language_sure_short", 1.1}}, json{{"language_short_speech_ms", -1}}}) {
    error = nullptr;
    const json spec{{"target_language", "it"}, {"config", bad}};
    EXPECT_EQ(se_subtitler_open(listener, &source, spec.dump().c_str(), nullptr, nullptr, &error), nullptr) << bad.dump();
    EXPECT_EQ(errorCode(error), "invalid_argument") << bad.dump();
  }
  error = nullptr;
  const json good{{"target_language", "it"},
                  {"config", {{"language_sure", 1.0}, {"language_tries", 1}, {"language_detect_ctx", 1500}, {"language_wordless_tries", 0},
                              {"language_sure_no_speech", 0.0}, {"language_sure_short", 1.0}, {"language_short_speech_ms", 0}, {"syllable_loop_min_repeats", 0}, {"syllable_loop_chars", 1}}}};
  se_subtitler* sub = se_subtitler_open(listener, &source, good.dump().c_str(), nullptr, nullptr, &error);
  EXPECT_NE(sub, nullptr) << errorCode(error);
  se_subtitler_close(sub);
  se_listener_close(listener);
  std::fclose(f.file);
}
