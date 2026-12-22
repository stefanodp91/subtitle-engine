#include "language_codes.hpp"

#include <algorithm>
#include <cctype>

#include "whisper.h"

namespace subtitle_engine {

namespace {

std::string primary(std::string tag) {
  tag = tag.substr(0, tag.find_first_of("-_"));
  std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return tag;
}

// ISO 639-2, both forms, of every language whisper knows, and the two-letter codes it names differently.
constexpr const char* kWhisperOf[][2] = {
    {"afr", "af"}, {"alb", "sq"}, {"amh", "am"}, {"ara", "ar"}, {"arm", "hy"}, {"asm", "as"}, {"aze", "az"},
    {"bak", "ba"}, {"baq", "eu"}, {"bel", "be"}, {"ben", "bn"}, {"bod", "bo"}, {"bos", "bs"}, {"bre", "br"},
    {"bul", "bg"}, {"bur", "my"}, {"cat", "ca"}, {"ces", "cs"}, {"chi", "zh"}, {"cym", "cy"}, {"cze", "cs"},
    {"dan", "da"}, {"deu", "de"}, {"dut", "nl"}, {"ell", "el"}, {"eng", "en"}, {"est", "et"}, {"eus", "eu"},
    {"fao", "fo"}, {"fas", "fa"}, {"fil", "tl"}, {"fin", "fi"}, {"fra", "fr"}, {"fre", "fr"}, {"geo", "ka"},
    {"ger", "de"}, {"glg", "gl"}, {"gre", "el"}, {"guj", "gu"}, {"hat", "ht"}, {"hau", "ha"}, {"haw", "haw"},
    {"heb", "he"}, {"hin", "hi"}, {"hrv", "hr"}, {"hun", "hu"}, {"hye", "hy"}, {"ice", "is"}, {"ind", "id"},
    {"isl", "is"}, {"ita", "it"}, {"jav", "jw"}, {"jpn", "ja"}, {"jv", "jw"}, {"kan", "kn"}, {"kat", "ka"},
    {"kaz", "kk"}, {"khm", "km"}, {"kor", "ko"}, {"lao", "lo"}, {"lat", "la"}, {"lav", "lv"}, {"lin", "ln"},
    {"lit", "lt"}, {"ltz", "lb"}, {"mac", "mk"}, {"mal", "ml"}, {"mao", "mi"}, {"mar", "mr"}, {"may", "ms"},
    {"mkd", "mk"}, {"mlg", "mg"}, {"mlt", "mt"}, {"mon", "mn"}, {"mri", "mi"}, {"msa", "ms"}, {"mya", "my"},
    {"nb", "no"}, {"nep", "ne"}, {"nld", "nl"}, {"nno", "nn"}, {"nob", "no"}, {"nor", "no"}, {"oci", "oc"},
    {"pan", "pa"}, {"per", "fa"}, {"pol", "pl"}, {"por", "pt"}, {"pus", "ps"}, {"ron", "ro"}, {"rum", "ro"},
    {"rus", "ru"}, {"san", "sa"}, {"sin", "si"}, {"slk", "sk"}, {"slo", "sk"}, {"slv", "sl"}, {"sna", "sn"},
    {"snd", "sd"}, {"som", "so"}, {"spa", "es"}, {"sqi", "sq"}, {"srp", "sr"}, {"sun", "su"}, {"swa", "sw"},
    {"swe", "sv"}, {"tam", "ta"}, {"tat", "tt"}, {"tel", "te"}, {"tgk", "tg"}, {"tgl", "tl"}, {"tha", "th"},
    {"tib", "bo"}, {"tuk", "tk"}, {"tur", "tr"}, {"ukr", "uk"}, {"urd", "ur"}, {"uzb", "uz"}, {"vie", "vi"},
    {"wel", "cy"}, {"yid", "yi"}, {"yor", "yo"}, {"zho", "zh"}};

// Whisper says one Chinese, without its script, and Norwegian without its written form: "nn"
// has no translator of its own.
constexpr const char* kCatalogOf[][2] = {{"zh", "zh-Hans"}, {"no", "nb"}, {"nn", "nb"}};

}  // namespace

std::string whisperCode(const std::string& tag) {
  const std::string t = primary(tag);
  if (t.empty() || t == "und") return "";
  for (const auto& e : kWhisperOf)
    if (t == e[0]) return e[1];
  if (t.size() == 2 && whisper_lang_id(t.c_str()) >= 0) return whisper_lang_str(whisper_lang_id(t.c_str()));
  return "";
}

bool sameLanguage(const std::string& whisper, const std::string& bcp47) {
  const auto written = [](const std::string& tag) {
    const std::string code = primary(tag), twin = catalogTwin(code);
    return primary(twin.empty() ? code : twin);
  };
  return written(whisper) == written(bcp47);
}

std::string catalogTwin(const std::string& code) {
  for (const auto& e : kCatalogOf)
    if (code == e[0]) return e[1];
  return "";
}

}  // namespace subtitle_engine
