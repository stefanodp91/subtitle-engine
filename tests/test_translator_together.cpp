#include <gtest/gtest.h>

#include <string>
#include <thread>
#include <vector>

#include "test_helpers.hpp"

using subtitle_engine::Translator;
using subtitle_engine::TranslatorSpec;

// More than one translator open at once, from one thread or several.
namespace {

constexpr int kRounds = 3;
constexpr int kThreads = 3;
const std::string kEnglish = "Where is the train station?";
const std::string kSpanish = "¿Dónde está la estación de tren?";

std::unique_ptr<Translator> openPair(const std::string& pair, std::string* error) {
  TranslatorSpec spec;
  spec.models.push_back(modelFiles(pair));
  return Translator::open(spec, error);
}

std::unique_ptr<Translator> openPair(const std::string& pair) {
  std::string error;
  auto translator = openPair(pair, &error);
  EXPECT_TRUE(translator) << pair << ": " << error;
  return translator;
}

bool translatesEnglish(Translator& t) { return t.translate({kEnglish})[0].find("stazione") != std::string::npos; }
bool translatesSpanish(Translator& t) { return t.translate({kSpanish})[0].find("station") != std::string::npos; }

}  // namespace

TEST(TranslatorsTogether, TwoOpenAtOnce) {
  auto enit = openPair("enit");
  auto esen = openPair("esen");
  ASSERT_TRUE(enit && esen);
  EXPECT_TRUE(translatesEnglish(*enit));
  EXPECT_TRUE(translatesSpanish(*esen));
}

TEST(TranslatorsTogether, ClosingEitherFirstKeepsTheOtherWorking) {
  for (bool enitFirst : {true, false}) {
    auto enit = openPair("enit");
    auto esen = openPair("esen");
    ASSERT_TRUE(enit && esen);
    if (enitFirst) {
      enit.reset();
      EXPECT_TRUE(translatesSpanish(*esen));
    } else {
      esen.reset();
      EXPECT_TRUE(translatesEnglish(*enit));
    }
  }
  // Both closed: a new one opens and translates.
  auto again = openPair("enit");
  ASSERT_TRUE(again);
  EXPECT_TRUE(translatesEnglish(*again));
}

TEST(TranslatorsTogether, FailedOpenLeavesTheOthersAlone) {
  auto enit = openPair("enit");
  ASSERT_TRUE(enit);
  // Every file is there, but the model is a vocabulary: the load fails after the service is built.
  TranslatorSpec broken;
  broken.models.push_back(modelFiles("esen"));
  broken.models[0].model = broken.models[0].vocab;
  std::string error;
  EXPECT_FALSE(Translator::open(broken, &error));
  EXPECT_EQ(error, "model_load_failed");
  EXPECT_TRUE(translatesEnglish(*enit));
  enit.reset();
  auto again = openPair("esen");
  ASSERT_TRUE(again);
  EXPECT_TRUE(translatesSpanish(*again));
}

TEST(TranslatorsTogether, KeptOpenWhileAnotherComesAndGoes) {
  auto enit = openPair("enit");
  auto esen = openPair("esen");
  ASSERT_TRUE(enit && esen);
  std::vector<int> fails(3, 0);
  std::thread english([&] {
    for (int i = 0; i < kRounds; ++i) fails[0] += !translatesEnglish(*enit);
  });
  std::thread spanish([&] {
    for (int i = 0; i < kRounds; ++i) fails[1] += !translatesSpanish(*esen);
  });
  std::thread comesAndGoes([&] {
    for (int i = 0; i < kRounds; ++i) {
      std::string error;
      auto t = openPair("enit", &error);
      fails[2] += !t || !translatesEnglish(*t);
    }
  });
  english.join();
  spanish.join();
  comesAndGoes.join();
  EXPECT_EQ(fails, std::vector<int>(3, 0));
}

TEST(TranslatorsTogether, EachThreadOpensTranslatesAndCloses) {
  std::vector<int> fails(kThreads, 0);
  std::vector<std::thread> threads;
  for (int k = 0; k < kThreads; ++k) {
    threads.emplace_back([&fails, k] {
      const bool english = k % 2 == 0;
      for (int i = 0; i < kRounds; ++i) {
        std::string error;
        auto t = openPair(english ? "enit" : "esen", &error);
        fails[k] += !t || !(english ? translatesEnglish(*t) : translatesSpanish(*t));
      }
    });
  }
  for (auto& t : threads) t.join();
  EXPECT_EQ(fails, std::vector<int>(kThreads, 0));
}
