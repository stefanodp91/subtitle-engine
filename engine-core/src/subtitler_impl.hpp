#pragma once
// The insides of the queue, shared by subtitler.cpp (the step, jumps,
// translation) and subtitler_listen.cpp (pieces, listening, the double listen).

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "audio_feed.hpp"
#include "cue_cleaner.hpp"
#include "cue_formatter.hpp"
#include "language_vote.hpp"
#include "subtitle_engine/ready_ranges.hpp"
#include "subtitle_engine/subtitle_store.hpp"
#include "subtitle_engine/subtitler.hpp"

namespace subtitle_engine {

using Stale = std::function<bool()>;  // the step was cancelled or the film jumped

struct Cursor {  // one listen's place in the film
  int64_t atMs = 0;
  int sinceRamp = 0;          // pieces since the start, a jump or a stall
  int64_t lastProbeMs = -1;   // the last point of its audio the first piece looked for a pause at
};

struct Piece {
  enum class Kind { kAudio, kEnd, kCancelled, kError } kind = Kind::kEnd;
  int64_t atMs = 0, endMs = 0;
  std::vector<float> samples;
  bool ramp = false;  // the first piece after the start, a jump or a stall
  int64_t speechMs = -1;  // the speech the detector found in it, when it was asked
  std::string error;
};

struct Listened {  // what one step heard, merged and final
  Piece::Kind kind = Piece::Kind::kAudio;  // kEnd: the media ended
  std::vector<Cue> cues;
  int64_t readyUntilMs = 0;
  std::string error;
};

struct Subtitler::Impl {
  Impl(SpeechRecognizer& r, SubtitlerSpec s, Progress p)
      : recognizer(r), spec(std::move(s)), progress(std::move(p)), cleaner(spec.config.cleanup, spec.prompt),
        formatter(spec.config.format), vote(spec.config.languageSure, spec.config.languageTries) {}

  // subtitler_listen.cpp
  Listened listen(const Stale& stale);
  Piece waitPiece(Cursor& cursor, const PieceRules& rules, const Stale& stale);
  bool hearInto(const Piece& piece, std::vector<HeardCue>* into, const Stale& stale);
  void rehearDense(Piece& piece, std::vector<HeardCue>* cues, size_t heardFrom, Cursor& cursor);
  bool keeps(const std::vector<Cue>& cues) const;

  // subtitler.cpp
  void report(Stage stage, double fraction);
  void restartAt(int64_t positionMs);
  void skipReady();
  bool save(const std::vector<Cue>& cues, std::string* errorCode);
  Step holdUnsure(Step step, bool atEnd);
  Step finish(Step step, std::vector<Sentence> sentences, int64_t readyUntilMs, bool ended);

  SpeechRecognizer& recognizer;
  SubtitlerSpec spec;
  Progress progress;
  std::unique_ptr<AudioFeed> feed;
  TextTranslator* translator = nullptr;

  std::atomic<uint64_t> generation{0};
  uint64_t stepGeneration = 0;  // generation when the step in course began
  uint64_t stepFeedSeeks = 0;   // the feed's seeks when the step in course began
  std::atomic<bool> cancelled{false};
  std::atomic<int64_t> pendingSeek{-1};
  std::atomic<bool> placed{false};  // a seek or a step gave the queue a place: before, it is at 0 by default
  std::mutex readyMutex;  // ready is asked by seek() from any thread
  ReadyRanges ready;

  std::optional<SubtitleStore> store;
  std::vector<Cue> storedCues;  // every cue given out (or saved before), in time order

  CueCleaner cleaner;
  CueFormatter formatter;

  StepTiming timing;  // the step in course: how it spends its time (diagnostics)
  std::optional<Cue> previous;  // the last cue given out
  Cursor first, second;
  std::vector<HeardCue> carryFirst, carrySecond;  // heard, in stretches not final yet
  std::string language;                           // whisper's code, once known
  LanguageVote vote;                              // while it is not (BUG-858)
  bool unsure = false;  // a piece with speech was heard before the language was sure: what follows is not ready
  int wordless = 0;     // pieces in a row with speech and no words while the language is not fixed (DEC-1161)
  int heardPieces = 0;
  std::atomic<int64_t> nextFromMs{0};  // read by seek() on any thread
  bool ended = false;

  struct Waiting {  // heard, cleaned and joined, waiting for a translator
    Step step;
    std::vector<Sentence> sentences;
    int64_t readyUntilMs = 0;
    bool ended = false;
  };
  std::optional<Waiting> waiting;

  Stage lastStage = Stage::kAudio;
  double lastFraction = 0;
};

}  // namespace subtitle_engine
