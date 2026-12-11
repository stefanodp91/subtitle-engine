#include <gtest/gtest.h>

#include <csignal>
#include <cstring>
#include <exception>
#include <string>

#include "test_helpers.hpp"

using subtitle_engine::Translator;
using subtitle_engine::TranslatorSpec;

// A library inside an app: opening a translator leaves the process's handlers as they were.
namespace {

void ownTerminate() { std::abort(); }

struct sigaction handlerOf(int signal) {
  struct sigaction current;
  std::memset(&current, 0, sizeof current);
  sigaction(signal, nullptr, &current);
  return current;
}

bool sameHandler(const struct sigaction& a, const struct sigaction& b) {
  return a.sa_handler == b.sa_handler && a.sa_flags == b.sa_flags;
}

// Puts the process's terminate handler back however the test ends.
struct TerminateBack {
  std::terminate_handler handler;
  ~TerminateBack() { std::set_terminate(handler); }
};

}  // namespace

TEST(TranslatorProcess, LeavesTheProcessHandlersAlone) {
  const TerminateBack back{std::set_terminate(ownTerminate)};
  const struct sigaction segvBefore = handlerOf(SIGSEGV);
  const struct sigaction fpeBefore = handlerOf(SIGFPE);

  TranslatorSpec spec;
  spec.models.push_back(modelFiles("enit"));
  std::string error;
  auto translator = Translator::open(spec, &error);
  ASSERT_TRUE(translator) << error;

  EXPECT_EQ(std::get_terminate(), &ownTerminate) << "the translator took the process's terminate handler";
  EXPECT_TRUE(sameHandler(handlerOf(SIGSEGV), segvBefore)) << "the translator took SIGSEGV";
  EXPECT_TRUE(sameHandler(handlerOf(SIGFPE), fpeBefore)) << "the translator took SIGFPE";
}
