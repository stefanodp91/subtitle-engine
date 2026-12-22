# Changelog

All notable changes to subtitle-engine are documented in this file. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project follows
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). Released versions are the tags on `main`
(`v0.4.0`, `v0.4.2`, `v0.4.5`, `v0.5.0`, `v0.6.0`, `v0.6.1`, `v0.6.2`, `v0.6.3`, `v0.7.0`, `v0.8.0`, `v0.8.1`, `v0.8.2`, `v0.8.3`, `v0.8.4`, `v0.8.5`); the versions in between were numbered on `develop` and went out with the
next release.

## 0.8.5 - 2026-12-23

### Fixed

- Many language tags of an audio track were ignored (`hrv`, `cat`, `slo`, `nob`, `bul` and many more), and the
  language was guessed from the voice. Now every ISO 639-2 code of a language whisper knows is read, and `nb`.
- Subtitles from audio in Chinese or Norwegian never found their translator: whisper says `zh` and `no`, the catalog
  `zh-Hans` and `nb`. `se_catalog_chain` and `se_catalog_translator_spec` take both; `nn` goes to `nb` too, the
  nearest there is. Norwegian audio needs no translator for subtitles in `nb`.
- A piece with a word or two of speech could fix a wrong language for the whole film. With less than
  `language_short_speech_ms` of speech (2500) whisper must be `language_sure_short` of it (0.8) instead of
  `language_sure`; an unsure piece still votes. A language saved by an earlier version is heard again.

### Known limits

- The subtitles saved by an earlier version stay, even those made in a wrong language: only their film's language is
  heard again. Remove the file to make them again.
- whisper does not say the script of Chinese: text it writes in traditional characters goes through the
  translator for simplified ones, unless the caller asks for `zh-Hant`.

## 0.8.4 - 2026-12-20

### Fixed

- A film that does not say its audio's language could be fixed in a wrong one by music: whisper may write one
  syllable without end, sure of a language it guessed, and that counted as speech. What the cleaning takes away
  no longer votes, and a syllable said `syllable_loop_min_repeats` times in a row (20) is taken away.
- Until the language is fixed, what whisper writes on a piece with no speech, or a line mostly made of a loop, is
  kept only when it is `language_sure_no_speech` (0.7) of its language: on music it made up lines in other
  alphabets. A language saved by an earlier version is heard again.
- A Matroska film whose list of tracks is not before its first cluster (an editor may write it again at the
  end of the file) was read as a film with no subtitles. Now the list is looked for where the file's
  SeekHead says, through other SeekHeads too, and without a pointer from cluster to cluster, reading only
  the first bytes of each. Through a source whose end is not there yet the answer is `bytes_not_there`.

### Added

- The code `no_tracks_element`: a Matroska file with no list of its tracks, or with one cut inside its first
  track, until now an empty list.

### Known limits

- A film whose Info element too comes after its first cluster is read with the usual scale of the times, 1 ms.

### Changed

- The reading of a film's header has files of its own (`mkv_header`, `mkv_elements`).

## 0.8.3 - 2026-12-13

### Changed

- The comments no longer point to a probe made outside this repository: they say the rule itself. No change
  in behaviour.

## 0.8.2 - 2026-12-13

### Changed

- The comments of the code, the tests and the scripts no longer name entries of a tracker outside this
  repository: they say what the code does and why. No change in behaviour.

## 0.8.1 - 2026-12-13

### Fixed

- The audio's language, when the track does not say it, was detected with whisper's encoder cut to the
  piece's length: on a short piece (the first after a jump, a laugh) it could take English for Chinese, and
  the whole film was heard in that language. Now it is detected on a piece where the voice detector hears
  speech, with the encoder on `language_detect_ctx` (750, 15 s of audio) or the piece's own length if longer;
  the words are still heard on the piece's length. Patch `0005-lang-detect-full-ctx` to whisper.cpp, which
  adds `whisper_full_params::lang_detect_audio_ctx` and `whisper_full_lang_prob`: how sure the detection was.
- The language is fixed from a piece with speech only when whisper is sure enough of it (`language_sure`,
  0.5 by default); otherwise, after `language_tries` such pieces (3), the language most heard wins, ties to
  the surest. Until then the steps make nothing ready and save nothing, and what they heard is heard again
  in the language fixed: no stretch stays in a wrong language or untranslated. After a vote whisper was not
  sure of, a piece with no speech is not heard at all until then. The votes stay across jumps and are lost
  when the subtitler is closed.
- After `language_wordless_tries` pieces in a row (3) with speech and no words, the next ones are heard on
  their own length until one votes: the longer detection is paid on speech whisper can hear.
- A saved file now says `"language_rule": 1`. The language of a file without it (written before 0.8.1, maybe
  wrong) is detected again; its cues and stretches stay.

### Added

- The `"timing"` of a step says `language_sure` and `language_votes`.
- The config keys `language_sure`, `language_tries`, `language_detect_ctx` and `language_wordless_tries`.
  They are the first config keys whose values are checked: one out of its bounds makes
  `se_subtitler_open` fail with `invalid_argument`.

### Changed

- The Dart bindings are generated again from the C header.

## 0.8.0 - 2026-12-12

### Added

- Every `se_subtitler_step` reply says `"media_ms"`: the film's duration from its container, or FFmpeg's
  estimate from the bitrate when the container does not say it (a Matroska file written to a pipe), -1 when
  neither is known. A caller can show how far the subtitles have come. `Subtitler::mediaMs` and
  `AudioReader::durationMs` give the same value in C++; it is read once when the film is opened.

### Changed

- The Dart bindings are generated again from the C header: their comments had fallen behind it since 0.6.

## 0.7.0 - 2026-12-11

### Added

- `se_media_subtitle_tracks`: the subtitle tracks of a Matroska film read through an `se_media_source` (a
  stream, a download still running), the same list as `se_mkv_subtitle_tracks` gives for a path. It reads the
  header only, up to the first cluster's ID, and never waits: a read that answers `SE_READ_WAIT` before the
  header's end gives `bytes_not_there`, a failed one `io_error`, never a shorter list.

### Changed

- The Matroska reader reads through a `MediaSource` (a file is one), with a 64 KB buffer. A path whose header
  cannot be read to its end now gives `io_error` instead of the tracks read so far.
- The bytes of an element are kept as they are read, never sized up front from the size it declares: a damaged
  file or a stream of unknown size no longer allocates what an element only claims.
- A codec ID, a language, a track's name or header-stripping bytes longer than 4 KB are left out instead of
  read into memory.

## 0.6.3 - 2026-12-11

### Changed

- The documentation says that the engine installs no process-wide handlers: the README, and the comments of
  `Translator::open` and `se_translator_open`. The code is the same as 0.6.2.

## 0.6.2 - 2026-12-11

### Fixed

- The first translator no longer takes the process's handlers: Marian set its own terminate handler and, on
  Linux and Android, handlers of `SIGSEGV` and `SIGFPE` that logged, then threw from inside the signal handler.
  A crash anywhere in the app's process went through them, and could hang or be reported in the wrong place.
  Patch `0006-marian-no-process-handlers` drops them; the engine's own errors stay exceptions that the C API
  catches.

## 0.6.1 - 2026-12-11

### Fixed

- More than one translator open at once: the second failed with `model_load_failed`, because each translator
  registered Marian's loggers under the same names. The translators of a process now share them (patch
  `0005-bergamot-shared-loggers`), and translators open and translate from several threads at once.

## 0.6.0 - 2026-12-09

### Added

- This changelog.
- `se_subtitler_ready_until`: the end of the stretch ready that holds a position, so that a caller knows
  how much is ready ahead of a player without keeping its own copy of the engine's stretches.

### Changed

- `se_subtitler_seek` returns `int`: `1` if the queue starts over at the position, `0` if the seek is no
  jump (an ABI change). A position ready, with the queue going on from the end of its stretch, is no jump as
  before; a position at most `jump_margin_ms` ahead of where the queue goes on is no jump either, once a
  seek or a step placed the queue. The new config key `jump_margin_ms` is `0` by default: no margin, as before.

### Fixed

- A seek that comes while a step translates or saves its piece: the step returns `cancelled`, as
  `se_subtitler_seek` says, and nothing of that piece is ready or saved. Before, the step kept its lines and
  then dropped the audio the feed had already read from the new place, so the next step started later than
  the seek and declared ready a stretch it never heard.

## 0.5.0 - 2026-11-27

### Added

- Saved subtitles say the speech model that made them (`store.model` in the subtitler's spec, format 2 of the
  file): a file made by another model is heard again. `se_subtitles_load_store` reads a store's cues only when they
  are its model's (`other_model` otherwise); `se_subtitles_load` still reads them whatever model made them.
- Each step of the subtitler says how long its save took (`save_ms`, the file on the disk included) and how it spent
  its time (`timing`: the wait for the piece, the speech detector's probes, the recogniser, the translator, the
  piece's length and its speech, and whether a cue packed too dense cut it short).

### Changed

- A save is durable: the `.part` file is synced to the disk before the rename, and its folder after.

### Fixed

- Saved cues always lie inside their stretches, and a jump no longer leaves cues written twice.

## 0.4.5 - 2026-11-23

### Fixed

- A place in a film is found through its video's index, not by reading from the start.

## 0.4.4 - 2026-11-23

### Fixed

- A jump into missing audio starts where the audio is, and no piece is heard empty.

## 0.4.3 - 2026-11-23

### Fixed

- The audio language waits for speech, and is detected on the whole piece.

## 0.4.2 - 2026-11-22

### Added

- The end of the media says why, in numbers, for diagnostics (`end_detail`).

## 0.4.1 - 2026-11-22

### Fixed

- A seek into a saved stretch goes on from its end.

## 0.4.0 - 2026-11-21

### Added

- The model catalog (`catalog/models.json`: the Firefox translators, whisper small `q6_K`, Silero) and its
  generator; the catalog read with SHA-256 fingerprints; check (quick or full), download targets and install for
  its models; the C interface (`se_catalog_*`, `se_models_check`, `se_model_downloads`, `se_model_install`,
  `se_catalog_translator_spec`, `se_model_paths`) and `se_cli models`.

### Fixed

- A sentence the translation model writes twice comes back once.

## 0.3.0 - 2026-11-19

### Added

- Subtitles from the audio: the audio of a video read through a caller's read function (FFmpeg, audio only),
  speech heard with whisper.cpp and cut into pieces at pauses, cues cleaned, joined and shaped, the
  heard-to-translated queue one piece at a time with jumps and stalls, generated subtitles kept per video version
  and resumed; the C interface (`se_listener_*`, `se_subtitler_*`, `se_subtitles_load`) and `se_cli listen`.

### Changed

- The double listen is off by default.

### Fixed

- The resampler is set up again when a track's channels, format or rate change; every heard time stays within its
  piece's audio; a cue packed denser than speech at a piece's end is heard again; the first cut after a start, a
  jump or a stall no longer depends on when the audio came.

## 0.2.0 - 2026-10-31

### Added

- zstd decompression (`se_zstd_decompress_file`) and an exported symbol list: the library exports only the `se_*`
  functions.
- Models with separate source and target vocabularies.
- Every subtitle track of a Matroska file, text or image, in file order (`se_mkv_subtitle_tracks`).

### Security

- The Matroska reader and the C interface hardened against hostile files.

## 0.1.0 - 2026-10-31

### Added

- Offline translation with Mozilla's translation engine and the Firefox Translations models
  (`se_translator_open`, `se_translate`), the text tracks of a Matroska file (`se_mkv_text_tracks`,
  `se_mkv_extract`), the C interface in JSON, `se_cli` and the Dart package `flutter_subtitle_engine`.
