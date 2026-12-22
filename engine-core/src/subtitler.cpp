// The queue's steps: listen, clean, join, translate, shape; jumps and the
// translator that may come later.

#include "subtitle_engine/subtitler.hpp"

#include <algorithm>
#include <chrono>

#include "language_codes.hpp"
#include "sentence_joiner.hpp"
#include "subtitler_impl.hpp"
#include "translation_stage.hpp"

namespace subtitle_engine {

namespace {
constexpr double kStageShare = 1.0 / 3;  // each stage's share of a step's progress
// The rule that fixed a saved audio language: 1, sure or most heard; 2, nothing the cleaning takes
// away votes; 3, little speech must be surer; a file of an earlier rule keeps its cues, and its language is heard again.
constexpr int kLanguageRule = 3;
}

std::unique_ptr<Subtitler> Subtitler::open(SpeechRecognizer& recognizer, MediaSource& source, SubtitlerSpec spec,
                                           Progress progress, std::string* errorCode) {
  auto impl = std::make_unique<Impl>(recognizer, std::move(spec), std::move(progress));
  const auto& cfg = impl->spec.config;
  impl->feed = AudioFeed::open(source, impl->spec.trackLanguage, cfg.waitPoll, cfg.readAhead, errorCode);
  if (!impl->feed) return nullptr;
  // The track says its language (or the caller does): the whole film in it. Else whisper guesses.
  impl->language = whisperCode(impl->spec.trackLanguage.empty() ? impl->feed->track().language : impl->spec.trackLanguage);
  if (!impl->spec.storePath.empty()) {
    impl->store.emplace(impl->spec.storePath);
    std::string ignored;  // not found, broken or another version: started over, rewritten at the first step
    if (auto saved = impl->store->load(impl->spec.mediaId, impl->spec.targetLanguage, impl->spec.storeModel, &ignored)) {
      impl->ready = saved->ranges;
      impl->storedCues = std::move(saved->cues);
      // A language saved by an engine before 0.8.1 may be wrong: heard again.
      if (impl->language.empty() && saved->languageRule >= kLanguageRule) impl->language = saved->audioLanguage;
    }
  }
  return std::unique_ptr<Subtitler>(new Subtitler(std::move(impl)));
}

Subtitler::Subtitler(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Subtitler::~Subtitler() = default;

void Subtitler::setTranslator(TextTranslator* translator) { impl_->translator = translator; }

int64_t Subtitler::readyUntil(int64_t positionMs) const {
  std::lock_guard<std::mutex> lock(impl_->readyMutex);
  return impl_->ready.endOf(positionMs);
}

bool Subtitler::seek(int64_t positionMs) {
  Impl& m = *impl_;
  {
    std::lock_guard<std::mutex> lock(m.readyMutex);
    // Where the queue goes on: a seek not taken yet, or past the stretch ready it is in.
    const int64_t pending = m.pendingSeek;
    const int64_t queue = pending >= 0 ? pending : m.nextFromMs.load();
    const int64_t goesOnFrom = m.ready.contains(queue) ? m.ready.endOf(queue) : queue;
    // Heard already, and the queue keeps going from where that stretch ends. A queue
    // elsewhere (a subtitler just opened on saved stretches) starts over there; its
    // step then skips to the stretch's end.
    if (m.ready.contains(positionMs) && goesOnFrom == m.ready.endOf(positionMs)) return false;
    // A little ahead of the queue: the listening is only behind, and goes on.
    const int64_t margin = m.spec.config.jumpMargin.count();
    if (m.placed && margin > 0 && positionMs >= goesOnFrom && positionMs - goesOnFrom <= margin) return false;
  }
  m.pendingSeek = positionMs;
  m.placed = true;
  ++m.generation;
  m.feed->seek(positionMs);
  return true;
}

void Subtitler::cancel() {
  impl_->cancelled = true;
  ++impl_->generation;
}

void Subtitler::Impl::report(Stage stage, double fraction) {
  stage = std::max(stage, lastStage);  // never back to an earlier stage within a step
  const double at = std::max(lastFraction, (static_cast<int>(stage) + std::clamp(fraction, 0.0, 1.0)) * kStageShare);
  lastStage = stage;
  lastFraction = at;
  if (progress) progress(stage, std::min(at, 1.0));
}

// After a jump outside what is ready: everything starts over at the new place.
void Subtitler::Impl::restartAt(int64_t positionMs) {
  first = {positionMs, 0, -1};
  second = {positionMs, 1, -1};
  carryFirst.clear();
  carrySecond.clear();
  cleaner.reset();
  previous.reset();
  waiting.reset();
  unsure = false;
  nextFromMs = positionMs;
  ended = false;
}

// Where the queue would start is ready already (saved before, or a jump back
// into what was heard): it goes on where that stretch ends, short again.
void Subtitler::Impl::skipReady() {
  int64_t until;
  {
    std::lock_guard<std::mutex> lock(readyMutex);
    if (!ready.contains(nextFromMs)) return;
    until = ready.endOf(nextFromMs);
  }
  restartAt(until);
  feed->seek(until);
  for (const Cue& c : storedCues)
    if (c.startMs < until) previous = c;
}

bool Subtitler::Impl::save(const std::vector<Cue>& cues, std::string* errorCode) {
  storedCues.insert(storedCues.end(), cues.begin(), cues.end());
  std::stable_sort(storedCues.begin(), storedCues.end(), [](const Cue& a, const Cue& b) { return a.startMs < b.startMs; });
  if (!store) return true;
  StoredSubtitles s;
  s.mediaId = spec.mediaId;
  s.targetLanguage = spec.targetLanguage;
  s.audioLanguage = language;
  s.languageRule = kLanguageRule;
  s.model = spec.storeModel;
  {
    std::lock_guard<std::mutex> lock(readyMutex);
    s.ranges = ready;
  }
  s.cues = storedCues;
  return store->save(s, errorCode);
}

int64_t Subtitler::mediaMs() const { return impl_->feed->durationMs(); }

Step Subtitler::step() {
  Impl& m = *impl_;
  m.placed = true;
  const int64_t jump = m.pendingSeek.exchange(-1);
  if (jump >= 0) m.restartAt(jump);
  if (!m.waiting) m.skipReady();
  m.stepGeneration = m.generation;
  m.stepFeedSeeks = m.feed->seeks();
  const Stale stale = [&m] { return m.cancelled || m.generation != m.stepGeneration; };
  m.lastStage = Stage::kAudio;
  m.lastFraction = 0;
  m.report(Stage::kAudio, 0);
  if (m.waiting) {  // heard before the translator came: not heard again
    Impl::Waiting w = std::move(*m.waiting);
    m.waiting.reset();
    return m.finish(std::move(w.step), std::move(w.sentences), w.readyUntilMs, w.ended);
  }
  Step step;
  step.fromMs = m.nextFromMs;
  if (m.ended) {
    step.status = StepStatus::kEndOfMedia;
    step.readyUntilMs = m.nextFromMs;
    return step;
  }
  m.timing = StepTiming{};
  m.timing.waitMs = m.timing.speechProbeMs = m.timing.hearMs = 0;
  Listened heard = m.listen(stale);
  if (m.timing.pieceMs >= 0) step.timing = m.timing;
  step.audioLanguage = m.language;
  if (heard.kind == Piece::Kind::kCancelled || stale()) {
    step.status = StepStatus::kCancelled;
    return step;
  }
  if (heard.kind == Piece::Kind::kError) {
    step.status = StepStatus::kError;
    step.errorCode = heard.error;
    return step;
  }
  if (m.unsure) return m.holdUnsure(std::move(step), heard.kind == Piece::Kind::kEnd);
  std::vector<Sentence> sentences = joinSentences(m.cleaner.clean(std::move(heard.cues)), m.spec.config.join);
  return m.finish(std::move(step), std::move(sentences), heard.readyUntilMs, heard.kind == Piece::Kind::kEnd);
}

// What was heard since a piece the language was not sure of is neither
// ready nor saved, in a language that may be wrong and untranslated. Once the
// language is fixed (the most heard, if the film ended first) it is all heard
// again in it, from the end of what is ready.
Step Subtitler::Impl::holdUnsure(Step step, bool atEnd) {
  if (language.empty() && atEnd) language = vote.winner();
  const int64_t from = nextFromMs;
  if (!language.empty()) {
    restartAt(from);
    feed->seek(from);
    for (const Cue& c : storedCues)
      if (c.startMs < from) previous = c;
  } else {
    feed->dropBefore(std::min(first.atMs, spec.config.second.enabled ? second.atMs : first.atMs), stepFeedSeeks);
  }
  step.status = StepStatus::kCues;
  step.audioLanguage = language;
  step.readyUntilMs = from;
  report(Stage::kTranslating, 1.0);
  return step;
}

// Translates when the audio is not in the language asked for (asking for a
// translator when there is none), shapes the cues after the last one given
// out, and adds the stretch to what is ready.
Step Subtitler::Impl::finish(Step step, std::vector<Sentence> sentences, int64_t readyUntilMs, bool atEnd) {
  step.audioLanguage = language;
  const bool translate = !language.empty() && !sameLanguage(language, spec.targetLanguage);
  if (translate && !sentences.empty() && !translator) {
    step.status = StepStatus::kTranslatorNeeded;
    step.readyUntilMs = step.fromMs;
    waiting = Waiting{step, std::move(sentences), readyUntilMs, atEnd};
    return step;
  }
  report(Stage::kTranslating, 0);
  const auto translating = std::chrono::steady_clock::now();
  if (translate && !sentences.empty()) sentences = translateSentences(sentences, *translator);
  if (step.timing.pieceMs >= 0)
    step.timing.translateMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - translating).count();
  // A jump came while the piece was translated: it is for a place the film
  // left, and nothing of it is ready or saved.
  if (cancelled || generation != stepGeneration) {
    step.status = StepStatus::kCancelled;
    return step;
  }
  step.cues = formatter.format(previous, sentences);
  step.readyUntilMs = std::max(readyUntilMs, step.fromMs);
  // A cue pushed after the one before it never starts past its stretch: a
  // reader that sorts the cues by stretch would lose it.
  for (Cue& c : step.cues) {
    if (c.startMs < step.readyUntilMs || step.readyUntilMs <= step.fromMs) continue;
    c.startMs = step.readyUntilMs - 1;
    c.endMs = std::max(c.endMs, c.startMs + 1);
  }
  if (!step.cues.empty()) previous = step.cues.back();
  step.status = atEnd ? StepStatus::kEndOfMedia : StepStatus::kCues;
  if (atEnd) step.endDetail = feed->state().endDetail;
  {
    std::lock_guard<std::mutex> lock(readyMutex);
    ready.add(step.fromMs, step.readyUntilMs);
  }
  nextFromMs = step.readyUntilMs;
  ended = atEnd;
  const auto saving = std::chrono::steady_clock::now();
  if (!save(step.cues, &step.errorCode)) step.status = StepStatus::kError;  // store_failed: the cues still go out
  if (store) step.saveMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - saving).count();
  feed->dropBefore(std::min(first.atMs, spec.config.second.enabled ? second.atMs : first.atMs), stepFeedSeeks);
  report(Stage::kTranslating, 1.0);
  return step;
}

}  // namespace subtitle_engine
