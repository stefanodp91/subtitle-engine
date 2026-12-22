// The languages' codes: a track's tag to whisper's, and whisper's to the translators' catalog.

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <utility>

#include "language_codes.hpp"
#include "whisper.h"

using namespace subtitle_engine;

namespace {

// Every ISO 639-2 code, both forms, of the languages whisper knows.
const std::pair<const char*, const char*> kTags[] = {
    {"afr", "af"}, {"alb", "sq"}, {"amh", "am"}, {"ara", "ar"}, {"arm", "hy"}, {"asm", "as"}, {"aze", "az"},
    {"bak", "ba"}, {"baq", "eu"}, {"bel", "be"}, {"ben", "bn"}, {"bod", "bo"}, {"bos", "bs"}, {"bre", "br"},
    {"bul", "bg"}, {"bur", "my"}, {"cat", "ca"}, {"ces", "cs"}, {"chi", "zh"}, {"cym", "cy"}, {"cze", "cs"},
    {"dan", "da"}, {"deu", "de"}, {"dut", "nl"}, {"ell", "el"}, {"eng", "en"}, {"est", "et"}, {"eus", "eu"},
    {"fao", "fo"}, {"fas", "fa"}, {"fil", "tl"}, {"fin", "fi"}, {"fra", "fr"}, {"fre", "fr"}, {"geo", "ka"},
    {"ger", "de"}, {"glg", "gl"}, {"gre", "el"}, {"guj", "gu"}, {"hat", "ht"}, {"hau", "ha"}, {"haw", "haw"},
    {"heb", "he"}, {"hin", "hi"}, {"hrv", "hr"}, {"hun", "hu"}, {"hye", "hy"}, {"ice", "is"}, {"ind", "id"},
    {"isl", "is"}, {"ita", "it"}, {"jav", "jw"}, {"jpn", "ja"}, {"kan", "kn"}, {"kat", "ka"}, {"kaz", "kk"},
    {"khm", "km"}, {"kor", "ko"}, {"lao", "lo"}, {"lat", "la"}, {"lav", "lv"}, {"lin", "ln"}, {"lit", "lt"},
    {"ltz", "lb"}, {"mac", "mk"}, {"mal", "ml"}, {"mao", "mi"}, {"mar", "mr"}, {"may", "ms"}, {"mkd", "mk"},
    {"mlg", "mg"}, {"mlt", "mt"}, {"mon", "mn"}, {"mri", "mi"}, {"msa", "ms"}, {"mya", "my"}, {"nep", "ne"},
    {"nld", "nl"}, {"nno", "nn"}, {"nob", "no"}, {"nor", "no"}, {"oci", "oc"}, {"pan", "pa"}, {"per", "fa"},
    {"pol", "pl"}, {"por", "pt"}, {"pus", "ps"}, {"ron", "ro"}, {"rum", "ro"}, {"rus", "ru"}, {"san", "sa"},
    {"sin", "si"}, {"slk", "sk"}, {"slo", "sk"}, {"slv", "sl"}, {"sna", "sn"}, {"snd", "sd"}, {"som", "so"},
    {"spa", "es"}, {"sqi", "sq"}, {"srp", "sr"}, {"sun", "su"}, {"swa", "sw"}, {"swe", "sv"}, {"tam", "ta"},
    {"tat", "tt"}, {"tel", "te"}, {"tgk", "tg"}, {"tgl", "tl"}, {"tha", "th"}, {"tib", "bo"}, {"tuk", "tk"},
    {"tur", "tr"}, {"ukr", "uk"}, {"urd", "ur"}, {"uzb", "uz"}, {"vie", "vi"}, {"wel", "cy"}, {"yid", "yi"},
    {"yor", "yo"}, {"zho", "zh"}};

}  // namespace

TEST(LanguageCodes, ATrackTagIsWhispersCode) {
  for (const auto& [tag, code] : kTags) EXPECT_EQ(whisperCode(tag), code) << tag;
}

// A language whisper learns later must find its tags here: Cantonese apart, which only its larger models know.
TEST(LanguageCodes, NoLanguageOfWhisperIsLeftOut) {
  std::set<std::string> known;
  for (const auto& [tag, code] : kTags) known.insert(code);
  for (int i = 0; i <= whisper_lang_max_id(); ++i) {
    const std::string code = whisper_lang_str(i);
    if (code == "yue") continue;
    EXPECT_TRUE(known.count(code)) << code;
    EXPECT_EQ(whisperCode(code), code);
  }
}

TEST(LanguageCodes, TwoLettersARegionAndCapitals) {
  EXPECT_EQ(whisperCode("nb"), "no");
  EXPECT_EQ(whisperCode("nb-NO"), "no");
  EXPECT_EQ(whisperCode("jv"), "jw");
  EXPECT_EQ(whisperCode("pt-BR"), "pt");
  EXPECT_EQ(whisperCode("zh-Hant"), "zh");
  EXPECT_EQ(whisperCode("HRV"), "hr");
}

TEST(LanguageCodes, NoLanguageSaid) {
  for (const char* tag : {"", "und", "mul", "zxx", "xx", "gle"}) EXPECT_EQ(whisperCode(tag), "") << tag;
}

TEST(LanguageCodes, TheSameLanguageUnderTwoCodes) {
  EXPECT_TRUE(sameLanguage("no", "nb"));
  EXPECT_TRUE(sameLanguage("nn", "nb"));
  EXPECT_TRUE(sameLanguage("no", "nb-NO"));
  EXPECT_TRUE(sameLanguage("zh", "zh-Hant"));
  EXPECT_TRUE(sameLanguage("it", "it"));
  EXPECT_FALSE(sameLanguage("no", "da"));
  EXPECT_FALSE(sameLanguage("zh", "ja"));
}
