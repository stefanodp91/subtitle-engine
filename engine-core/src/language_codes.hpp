#pragma once
// The one place where the languages' codes meet: a track's tag, whisper's code
// and the code of the translators' catalog.

#include <string>

namespace subtitle_engine {

// whisper's code of a track's language tag (ISO 639-2, both forms, or a code
// whisper knows already); empty for "und", no tag or one whisper does not know.
std::string whisperCode(const std::string& tag);

// Whether whisper's language and a BCP 47 tag are the same language, whatever the script or the
// written form ("zh" and "zh-Hant", "no" and "nb").
bool sameLanguage(const std::string& whisper, const std::string& bcp47);

// The other code of a language in the translators' catalog, when whisper or a
// track names it differently ("zh" is "zh-Hans", "no" is "nb"); empty for the rest.
std::string catalogTwin(const std::string& code);

}  // namespace subtitle_engine
