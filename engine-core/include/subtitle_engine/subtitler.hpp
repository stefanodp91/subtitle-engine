#pragma once
// The heard-to-translated queue: the film's audio heard piece by piece, cleaned,
// joined into sentences, translated when its language is not the one asked for,
// shaped for the screen; jumps, stalls of the download and the double listen.

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "subtitle_engine/cue.hpp"
#include "subtitle_engine/cue_rules.hpp"
#include "subtitle_engine/media_source.hpp"
#include "subtitle_engine/speech_recognizer.hpp"
#include "subtitle_engine/text_translator.hpp"

namespace subtitle_engine {

struct SubtitlerConfig {
  PieceRules pieces;
  CleanupRules cleanup;
  JoinRules join;
  FormatRules format;
  DoubleListenRules second;
  RehearRules rehear;
  std::chrono::milliseconds stall{20000};
  std::chrono::milliseconds waitPoll{200};
  std::chrono::milliseconds readAhead{60000};      // how much audio is decoded ahead of the queue
  // How far ahead of where the queue goes on a seek is no jump (the listening is only behind); 0: none.
  std::chrono::milliseconds jumpMargin{0};
  std::vector<std::string> retryLanguages{"ja"};
  // A language detected (the track says none) is fixed from a piece with speech whisper
  // is this sure of; never sure, after this many pieces with speech the language most heard wins.
  double languageSure = 0.5;
  int languageTries = 3;
  // With less speech than this in the piece, a word or two that whisper often takes for another
  // language, it must be this sure instead (never less than languageSure).
  std::chrono::milliseconds languageShortSpeech{2500};
  double languageSureShort = 0.8;
  // Until the language is fixed, what whisper writes on a piece with no speech, or that is mostly a loop, is
  // kept only when it is this sure of its language: on music it makes up a line in one it guessed.
  double languageSureNoSpeech = 0.7;
  // The encoder's length the language is detected on, only for a piece the voice detector hears
  // speech in (0: the piece's own); after languageWordlessTries such pieces in a row with no words, the
  // piece's own again until one votes (music taken for speech pays no more).
  int languageDetectCtx = 750;
  int languageWordlessTries = 3;
  float temperatureInc = 0.2f;
};

struct SubtitlerSpec {
  std::string targetLanguage;  // BCP 47
  std::string trackLanguage;   // ISO 639-2 of the track to hear; empty: the file's default track and its tag
  std::string prompt;          // the characters' names
  std::string storePath;       // where the subtitles generated so far are kept; empty: nowhere
  std::string mediaId;         // the fingerprint of the film's version, from the caller
  std::string storeModel;      // what makes the cues, as the caller names it: a file of another model is heard again
  SubtitlerConfig config;
};

enum class StepStatus { kCues, kEndOfMedia, kCancelled, kTranslatorNeeded, kError };

// How a step that heard a piece spent its time, and what the piece held, for
// diagnostics: numbers only, no text. pieceMs < 0 for a step that heard nothing.
struct StepTiming {
  double waitMs = -1;         // waiting for the piece: the audio's bytes and the speech detector's probes
  double speechProbeMs = -1;  // of which, the speech detector
  double hearMs = -1;         // the recognizer on the piece
  double translateMs = -1;    // the translator on the step's sentences; 0 without one
  int64_t pieceMs = -1;       // the media the piece covered, before a packed cue cut it back
  int64_t speechMs = -1;      // the speech the detector found in the piece; -1 if it was not asked
  bool reheard = false;       // a cue packed denser than speech cut the piece back, to be heard again
  double languageSure = -1;   // how sure whisper was of the language it detected in the step's pieces; -1: none detected
  int languageVotes = 0;      // the pieces with speech that voted for the audio's language so far
};

struct Step {
  StepStatus status = StepStatus::kCues;
  int64_t fromMs = 0, readyUntilMs = 0;
  std::string audioLanguage, errorCode;
  std::vector<Cue> cues;
  std::string endDetail;  // kEndOfMedia: why the media ended, in numbers, for diagnostics
  double saveMs = -1;     // with a store: how long the step's save took, the file on the disk included
  StepTiming timing;      // a step that heard a piece: how it spent its time
};

enum class Stage { kAudio, kListening, kTranslating };
using Progress = std::function<void(Stage stage, double fraction)>;

class Subtitler {
 public:
  /// errorCode as AudioReader::open. With a store the stretches saved for the same version and
  /// target language are skipped; a file of another version, or broken, is started over.
  static std::unique_ptr<Subtitler> open(SpeechRecognizer& recognizer, MediaSource& source, SubtitlerSpec spec,
                                         Progress progress, std::string* errorCode);
  ~Subtitler();
  Subtitler(const Subtitler&) = delete;
  Subtitler& operator=(const Subtitler&) = delete;

  /// Any thread. The film's duration (AudioReader::durationMs), for a caller's progress; -1 unknown.
  int64_t mediaMs() const;
  void setTranslator(TextTranslator* translator);  // not owned; null when the audio is in the target language
  /// Any thread. Whether the queue starts over at positionMs: not for a position ready with the queue
  /// going on from the end of its stretch, nor (once placed) up to config.jumpMargin ahead of where
  /// the queue goes on. A jump makes a running step return kCancelled.
  bool seek(int64_t positionMs);
  /// Any thread: the end of the stretch ready that holds positionMs, or positionMs if it is not ready.
  int64_t readyUntil(int64_t positionMs) const;
  void cancel();                  // any thread
  Step step();                    // blocking: hears, cleans, translates and shapes one piece, then saves

  struct Impl;

 private:
  explicit Subtitler(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace subtitle_engine
