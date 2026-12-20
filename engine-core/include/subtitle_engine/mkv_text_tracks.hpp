#pragma once
// Text subtitle tracks inside Matroska files: listing and extraction.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "subtitle_engine/cue.hpp"
#include "subtitle_engine/media_source.hpp"

namespace subtitle_engine {

struct TextTrack {
  uint64_t number = 0;
  std::string codec;          // S_TEXT/UTF8, S_TEXT/ASS, S_TEXT/SSA, S_TEXT/WEBVTT
  std::string language;       // ISO 639-2, "eng" when the file says nothing
  std::string languageBcp47;  // empty when absent
  std::string name;
  bool isDefault = true;
  bool isForced = false;
  bool hearingImpaired = false;
  bool isText = true;  // false for image subtitles (VobSub, PGS…), listed only by listSubtitleTracks
};

struct Extraction {
  std::vector<Cue> cues;
  bool complete = true;  // false when the file ends before the segment does
};

/// Reads only up to the first cluster, or as far as the list of the tracks when it comes after the
/// film. errorCode: io_error, not_matroska, no_tracks_element (a film that has no such list).
std::vector<TextTrack> listTextTracks(const std::string& path, std::string* errorCode);

/// Every subtitle track, text or image, in file order: the order in which
/// players number their subtitle tracks. errorCode: io_error, not_matroska, no_tracks_element.
std::vector<TextTrack> listSubtitleTracks(const std::string& path, std::string* errorCode);

/// The same from a MediaSource (a stream, a download still running), reading the header only,
/// up to the first cluster's ID; a list that comes after the film is looked for where the header
/// points to it, or without a pointer from cluster to cluster. Bytes not there yet are not waited
/// for: a read that waits or fails on the way is an error, never a shorter list. errorCode:
/// bytes_not_there, io_error, not_matroska, no_tracks_element.
std::vector<TextTrack> listSubtitleTracks(MediaSource& source, std::string* errorCode);

/// Reads the whole file, skipping every block of the other tracks.
/// errorCode: io_error, not_matroska, no_tracks_element, track_not_found, not_text_track.
std::optional<Extraction> extractTextTrack(const std::string& path, uint64_t trackNumber, std::string* errorCode);

}  // namespace subtitle_engine
