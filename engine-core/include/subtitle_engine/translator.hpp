#pragma once
// Translation of subtitle lines with Firefox Translations models.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "subtitle_engine/text_translator.hpp"

namespace subtitle_engine {

/// The three files of one translation direction, as Firefox ships them.
struct ModelFiles {
  std::string model;
  std::string vocab;        // the source vocabulary, or the only one
  std::string lex;
  std::string targetVocab;  // only for models with separate vocabularies
};

/// One direction, or two chained through English (the first one into English).
struct TranslatorSpec {
  std::vector<ModelFiles> models;
  size_t workspaceMb = 128;
};

class Translator : public TextTranslator {
 public:
  /// Loads the models; on failure returns null and sets errorCode to
  /// "invalid_argument" or "model_load_failed". Several translators may be open
  /// at once, and opened and used from different threads; one translator is used
  /// by one thread at a time. Opening one leaves the process's terminate handler
  /// and signal handlers to the caller: the engine installs none.
  static std::unique_ptr<Translator> open(const TranslatorSpec& spec, std::string* errorCode);

  /// Translates each line, keeping count and order. Lines may carry <i>…</i>
  /// and '\n'; lines without visible text come back unchanged.
  std::vector<std::string> translate(const std::vector<std::string>& lines) override;

  ~Translator() override;

 private:
  struct Impl;
  explicit Translator(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace subtitle_engine
