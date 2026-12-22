#include "language_vote.hpp"

namespace subtitle_engine {

std::string LanguageVote::add(const std::string& language, double sure, double needed) {
  ++votes_;
  Tally& t = tally_[language];
  ++t.votes;
  t.sure += sure;
  if (sure >= needed) return language;
  return votes_ >= tries_ ? winner() : std::string();
}

std::string LanguageVote::winner() const {
  std::string best;
  Tally top;
  for (const auto& [language, t] : tally_)
    if (t.votes > top.votes || (t.votes == top.votes && t.sure > top.sure)) {
      best = language;
      top = t;
    }
  return best;
}

}  // namespace subtitle_engine
