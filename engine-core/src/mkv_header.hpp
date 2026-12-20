#pragma once
// The header of a Matroska film: the segment, Info and Tracks, wherever Tracks is.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ebml.hpp"
#include "file_media_source.hpp"
#include "mkv_internal.hpp"
#include "subtitle_engine/mkv_text_tracks.hpp"

namespace subtitle_engine {

struct TrackInfo {
  TextTrack track;
  uint64_t type = 0;
  ContentEncoding encoding;
  bool legacyWebVtt = false;  // D_WEBVTT/*: each block starts with the cue id and settings lines
};

/// What a film says of itself: the segment, the scale of its times, its tracks.
struct MkvHeader {
  std::unique_ptr<FileMediaSource> file;  // the path's, when read from a path
  std::unique_ptr<EbmlReader> reader;
  int64_t segmentStart = 0;  // of the segment's data: what a SeekHead's positions count from
  int64_t segmentEnd = 0;
  uint64_t timestampScale = 1000000;
  bool hasTracks = false;  // the Tracks element was read, even one with no entry
  std::vector<TrackInfo> tracks;
  int64_t firstClusterAt = -1;  // position of the first cluster's ID
};

/// Reads the header up to the first cluster's ID, and nothing after it when Tracks came before.
/// Otherwise Tracks is looked for where the SeekHead says, and last from cluster to cluster. A read
/// that waits or fails on the way is an error, never a shorter list of tracks. Info is read only
/// before the first cluster: in a film that has it after, the scale of the times stays the usual
/// 1 ms. errorCode: bytes_not_there, io_error, not_matroska, no_tracks_element.
bool readHeader(MediaSource& source, MkvHeader* h, std::string* errorCode);
bool readHeader(const std::string& path, MkvHeader* h, std::string* errorCode);

}  // namespace subtitle_engine
