#pragma once
// The translation of the queue's sentences.

#include <vector>

#include "subtitle_engine/cue.hpp"
#include "subtitle_engine/text_translator.hpp"

namespace subtitle_engine {

// The sentences with their text translated, one line each, same count and order.
std::vector<Sentence> translateSentences(const std::vector<Sentence>& sentences, TextTranslator& translator);

}  // namespace subtitle_engine
