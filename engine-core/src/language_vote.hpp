#pragma once
// BUG-858, DEC-1160: the audio's language when the track does not say it. A
// piece with speech whisper is sure enough of fixes it at once; otherwise each
// such piece votes, and after the last try the language most heard wins (ties:
// the one whisper was surest of, summed over its votes).

#include <map>
#include <string>

namespace subtitle_engine {

class LanguageVote {
 public:
  LanguageVote(double sure, int tries) : sure_(sure), tries_(tries) {}

  /// A piece with speech heard as language, sure this much: the language fixed, or empty while unsure.
  std::string add(const std::string& language, double sure);
  /// The language most heard so far; empty with no votes.
  std::string winner() const;
  int votes() const { return votes_; }

 private:
  struct Tally {
    int votes = 0;
    double sure = 0;
  };
  double sure_;
  int tries_;
  int votes_ = 0;
  std::map<std::string, Tally> tally_;
};

}  // namespace subtitle_engine
