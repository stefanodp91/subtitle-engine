/* C interface of the subtitle engine. Strings in and out are UTF-8; every
 * string the engine returns (results and error_json) is freed with se_free. */
#ifndef SUBTITLE_ENGINE_C_H
#define SUBTITLE_ENGINE_C_H

#if defined(SE_BUILDING_LIBRARY)
#define SE_API __attribute__((visibility("default")))
#else
#define SE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Engine version, "major.minor.patch". Static storage: do not free. */
SE_API const char* se_version(void);

/* Frees a string returned by the engine (a result or an error_json). */
SE_API void se_free(char* p);

/* A loaded translator (one direction, or two chained through English). */
typedef struct se_translator se_translator;

/* spec_json: {"models":[{"model":"…","vocab":"…","lex":"…"}],"workspace_mb":128}
 * with one or two models; a model with separate vocabularies adds
 * "target_vocab" (then "vocab" is the source one). Returns NULL on failure and sets *error_json to
 * {"code":"invalid_argument"|"model_load_failed","message":"…"}. Several translators may be open at
 * once, from different threads; one translator is used by one thread at a time. Opening one leaves
 * the process's terminate handler and signal handlers to the caller: the engine installs none. */
SE_API se_translator* se_translator_open(const char* spec_json, char** error_json);

/* lines_json: a JSON array of strings (may contain <i>…</i> and \n).
 * Returns a JSON array of the same length, or NULL with *error_json
 * ({"code":"invalid_argument"|"translation_failed"}). */
SE_API char* se_translate(se_translator* translator, const char* lines_json, char** error_json);

SE_API void se_translator_close(se_translator* translator);

/* Text subtitle tracks of a Matroska file (read up to the first cluster, or as far as the list
 * of its tracks when it comes after the film):
 * [{"number":3,"codec":"S_TEXT/UTF8","language":"eng","language_bcp47":"en",
 *   "name":"English","default":true,"forced":false,"hearing_impaired":false}].
 * NULL with *error_json code io_error, not_matroska or no_tracks_element. */
SE_API char* se_mkv_text_tracks(const char* path, char** error_json);

/* Every subtitle track, text or image, in file order (the order players
 * number their subtitle tracks in), with the fields of se_mkv_text_tracks and
 * "text": true|false. NULL with code io_error, not_matroska or no_tracks_element. */
SE_API char* se_mkv_subtitle_tracks(const char* path, char** error_json);

/* All cues of one text track: {"complete":true,"cues":[{"start_ms":2000,
 * "end_ms":4000,"text":"…"}]}. complete is false for a file cut short.
 * NULL with code io_error, not_matroska, no_tracks_element, track_not_found or not_text_track. */
SE_API char* se_mkv_extract(const char* path, unsigned long long track_number, char** error_json);

/* Decompresses a .zst file into out_path (written as out_path.part and renamed
 * on success). Returns 1, or 0 with *error_json code io_error, corrupt_data or
 * too_large (more than max_bytes once decompressed); on failure no output file
 * is left behind. */
SE_API int se_zstd_decompress_file(const char* in_path, const char* out_path, unsigned long long max_bytes,
                                   char** error_json);

/* ---- Subtitles from the audio ------------------------------------------- */

/* What a media source's read gives back besides a byte count (> 0). */
#define SE_READ_END 0     /* nothing at or after this offset: the file ends here */
#define SE_READ_WAIT (-1) /* the bytes are not there yet (a download running): asked again later */
#define SE_READ_ERROR (-2)

/* The film, as the caller can read it: the engine never opens a file or a network
 * connection for it. read: up to length bytes at offset into buffer; should not block
 * for long (SE_READ_WAIT instead). size: the whole size in bytes, -1 when unknown.
 * The struct is copied; opaque must stay valid while the se_subtitler is open. */
typedef struct se_media_source {
  void* opaque;
  long long (*read)(void* opaque, unsigned long long offset, unsigned char* buffer, unsigned long long length);
  long long size;
} se_media_source;

/* The subtitle tracks of a Matroska film read through source (a stream, a download still
 * running), as se_mkv_subtitle_tracks gives them for a path: the header only, up to the first
 * cluster. Only a film whose list of tracks comes after the film has its end asked for, where
 * the header points to it, or without a pointer the first bytes of each cluster. Bytes not there
 * yet are not waited for: a read that answers SE_READ_WAIT on the way gives NULL with code
 * bytes_not_there (ask again once more of the film is there), never a shorter list. The read
 * function is called on the calling thread only, and not after the call returns. NULL with code
 * invalid_argument, bytes_not_there, io_error, not_matroska or no_tracks_element. */
SE_API char* se_media_subtitle_tracks(const se_media_source* source, char** error_json);

enum { SE_STAGE_AUDIO = 0, SE_STAGE_LISTENING = 1, SE_STAGE_TRANSLATING = 2 };
/* The progress of a step: its stage and the fraction of the step done (0 to 1, never decreasing). */
typedef void (*se_progress_fn)(void* opaque, int stage, double fraction);

/* whisper.cpp and the Silero voice detector, loaded once. */
typedef struct se_listener se_listener;

/* spec_json: {"model":"…","vad":"…","threads":2,"vad_threads":1,"alignment_heads":"small",
 * "end_pad_ms":500,"moved_min_ms":1000,"start_before_end_ms":200}; alignment_heads: none, base,
 * small, large_v3_turbo (the model's own). NULL with code invalid_argument or model_load_failed. */
SE_API se_listener* se_listener_open(const char* spec_json, char** error_json);
SE_API void se_listener_close(se_listener* listener);

/* The queue that turns a film's audio into subtitles, one piece per step. The listener (and a
 * translator set later) must stay open while the se_subtitler is.
 * spec_json: {"target_language":"it","track_language":"eng","prompt":"…",
 *   "store":{"path":"…","media_id":"…","model":"…"},"config":{…}}; "model" (optional) names what
 *   makes the cues, e.g. a speech model and its version: a saved file of another model is heard
 *   again from the start. Every key of config is optional, with
 *   the engine's defaults: piece_ms, cut_min_ms, first_piece_ms, first_cut_ms, first_pause_min_ms,
 *   first_pause_open_ms, pause_min_ms, min_tail_ms, first_probe_every_ms, stall_ms, wait_poll_ms,
 *   read_ahead_ms, jump_margin_ms (0 by default: no margin), retry_languages, temperature_inc,
 *   language_sure (0.5, 0 to 1), language_short_speech_ms (2500, at least 0) and language_sure_short (0.8,
 *   0 to 1: how sure whisper must be instead on a piece with less speech than that, never less than
 *   language_sure), language_tries (3, at least 1), language_detect_ctx (750, 0 to
 *   1500: the encoder's length the language is detected on, for a piece with speech; 0 the piece's
 *   own), language_wordless_tries (3, at least 0: after that many pieces in a row with speech and no
 *   words, the piece's own length until one votes), language_sure_no_speech (0.7, 0 to 1: how sure
 *   whisper must be of its language to keep what it writes on a piece with no speech or a loop of
 *   words, until the language is fixed), line_chars, max_lines, min_on_screen_ms, max_on_screen_ms,
 *   gap_ms, min_length_ms, slack_ms, cut_margin, break_slack, loop_min_repeats, loop_keep,
 *   loop_phrase_chars, syllable_loop_min_repeats (20: a word of one syllable said this many times in
 *   a row is dropped; 0: never), syllable_loop_chars (4), duplicate_window_ms, duplicate_min_words,
 *   duplicate_look_back, repeat_pause_ms, prompt_share, prompt_min_words, prompt_name_min_chars,
 *   credit_patterns,
 *   sentence_pause_ms, double_listen (false by default), second_piece_ms, double_margin, double_fill_sure, loop_ratio,
 *   dense_chars_per_s, dense_min_chars.
 * The seven language keys are checked: out of their bounds, the spec is not valid.
 * progress may be NULL. NULL with code invalid_argument, io_error, no_audio, unsupported_codec or
 * needs_end_of_file. */
typedef struct se_subtitler se_subtitler;
SE_API se_subtitler* se_subtitler_open(se_listener* listener, const se_media_source* source, const char* spec_json,
                                       se_progress_fn progress, void* progress_opaque, char** error_json);

/* The translator for the audio's language into the target one (NULL: none). Returns 1, or 0
 * with invalid_argument. The translator stays the caller's. */
SE_API int se_subtitler_set_translator(se_subtitler* subtitler, se_translator* translator, char** error_json);

/* Blocking: hears, cleans, translates and shapes one piece. Returns
 * {"status":"cues"|"end_of_media"|"cancelled"|"translator_needed","from_ms":…,"ready_until_ms":…,
 *  "media_ms":…,"audio_language":"en","cues":[{"start_ms","end_ms","text"}]}, where "media_ms" is
 * the film's duration from its container, or FFmpeg's estimate from the bitrate, -1 when unknown
 * (for a caller's progress); with "save_ms" (how long the
 * step's save took, the file on the disk included, to a tenth of a millisecond) when the spec has
 * a store and the step saved, and, when the step heard a piece, "timing":{"wait_ms" (waiting for
 * the piece: the audio's bytes and the speech detector's probes), "speech_probe_ms" (of which the
 * detector), "hear_ms" (the recognizer), "translate_ms", "piece_ms" (the media the piece covered,
 * before a packed cue cut it back), "speech_ms" (the speech found in the piece; -1 if not asked),
 * "reheard" (a cue packed denser than speech cut the piece back), "language_sure" (how sure whisper
 * was of the language it detected in the step's pieces with speech; -1 when none voted), "language_votes"
 * (the pieces with speech that voted for the audio's language so far)}, for diagnostics. When the track
 * does not say its language, a piece with speech fixes it if whisper is language_sure of it (language_sure_short on little speech), or after
 * language_tries such pieces the language most heard; until then the steps make nothing ready (no cues,
 * "ready_until_ms" = "from_ms", "audio_language" ""), and what they heard is heard again in the language
 * fixed; after a vote whisper was not sure of, a piece with no speech is not heard until then, and before
 * any vote its cues are kept only in a language whisper is language_sure_no_speech of. Or NULL
 * with code io_error, no_audio, unsupported_codec, needs_end_of_file, store_failed or decode_error. */
SE_API char* se_subtitler_step(se_subtitler* subtitler, char** error_json);

/* Any thread, never after close. Returns 1 if the queue starts over at position_ms, and a running step
 * returns "cancelled"; 0 if the seek is no jump: position_ms is ready and the queue goes on from the end
 * of its stretch, or, once a seek or a step placed the queue, it is at most config's jump_margin_ms
 * ahead of where the queue goes on (the listening is only behind). 0 for NULL. */
SE_API int se_subtitler_seek(se_subtitler* subtitler, long long position_ms);
/* Any thread, never after close: the end of the stretch ready that holds position_ms (the end itself
 * is not in it), or position_ms if it is not ready; what is ready ahead of a player there is the
 * difference. position_ms for NULL. */
SE_API long long se_subtitler_ready_until(se_subtitler* subtitler, long long position_ms);
SE_API void se_subtitler_cancel(se_subtitler* subtitler);
SE_API void se_subtitler_close(se_subtitler* subtitler);

/* The subtitles saved for a film's version, whatever model made them: {"audio_language":"en",
 * "ranges":[[0,64000]],"cues":[{"start_ms","end_ms","text"}]}, or NULL with code not_found,
 * corrupt_data, other_format or other_media. */
SE_API char* se_subtitles_load(const char* path, const char* media_id, const char* target_language, char** error_json);

/* The same, read with the "store" object a subtitler's spec takes ({"path","media_id","model"}):
 * only the cues made by that model, else NULL with code other_model; invalid_argument for a
 * store_json that is not one. */
SE_API char* se_subtitles_load_store(const char* store_json, const char* target_language, char** error_json);

/* ---- The model catalog --------------------------------------------------- */

/* The models the engine works with (catalog/models.json) and their files on disk:
 * <models_dir>/<id>/ with installed.json written last. The engine never downloads:
 * the caller saves each file where se_model_downloads says, then calls se_model_install. */
typedef struct se_catalog se_catalog;

/* catalog_json: the text of the catalog (on Android an asset, not a file).
 * NULL with code invalid_argument or unsupported_format. */
SE_API se_catalog* se_catalog_open(const char* catalog_json, char** error_json);
SE_API void se_catalog_close(se_catalog* catalog);

/* [{"id","kind","source_language","target_language","version","download_bytes","installed_bytes"}];
 * kind: translator, speech or voice_detector; the languages only for translators. */
SE_API char* se_catalog_models(se_catalog* catalog, char** error_json);

/* The translators from source to target: ["esen","enit"], or [] for the same language.
 * NULL with code no_chain. */
SE_API char* se_catalog_chain(se_catalog* catalog, const char* source, const char* target, char** error_json);

/* ids_json: ["enit",…], or NULL for every model of the catalog; mode: "quick" (sizes) or
 * "full" (also every SHA-256). [{"id":"enit","status":"installed"|"missing"|"incomplete"|
 * "outdated"|"corrupt"}]. NULL with code invalid_argument or unknown_model. */
SE_API char* se_models_check(se_catalog* catalog, const char* models_dir, const char* ids_json, const char* mode,
                             char** error_json);

/* [{"url","path","size"}]: where to save each file of the model before se_model_install.
 * NULL with code unknown_model. */
SE_API char* se_model_downloads(se_catalog* catalog, const char* models_dir, const char* id, char** error_json);

/* Checks, decompresses and installs the downloaded files. Returns 1, or 0 with code
 * unknown_model, download_missing, download_corrupt, corrupt_data, installed_corrupt,
 * too_large, io_error (the model's folder is then removed) or busy (another install of the
 * same model is running; nothing touched). */
SE_API int se_model_install(se_catalog* catalog, const char* models_dir, const char* id, char** error_json);

/* The spec of se_translator_open for source to target. NULL with code no_chain or not_installed. */
SE_API char* se_catalog_translator_spec(se_catalog* catalog, const char* models_dir, const char* source,
                                        const char* target, char** error_json);

/* The files of an installed model, role to path: {"model":"…"} (a translator adds lex and
 * vocab or srcvocab and trgvocab). NULL with code unknown_model or not_installed. */
SE_API char* se_model_paths(se_catalog* catalog, const char* models_dir, const char* id, char** error_json);

#ifdef __cplusplus
}
#endif

#endif /* SUBTITLE_ENGINE_C_H */
