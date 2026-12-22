#include "translation_stage.hpp"

namespace subtitle_engine {

std::vector<Sentence> translateSentences(const std::vector<Sentence>& sentences, TextTranslator& translator) {
  if (sentences.empty()) return sentences;
  std::vector<std::string> lines;
  for (const auto& s : sentences) lines.push_back(s.text);
  const std::vector<std::string> out = translator.translate(lines);
  std::vector<Sentence> translated = sentences;
  for (size_t i = 0; i < translated.size() && i < out.size(); ++i) translated[i].text = out[i];
  return translated;
}

}  // namespace subtitle_engine
