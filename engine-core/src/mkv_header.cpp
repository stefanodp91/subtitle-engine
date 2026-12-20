#include "mkv_header.hpp"

#include <algorithm>

#include "mkv_elements.hpp"

namespace subtitle_engine {

namespace {

// A codec ID, a language, a track's name or the bytes a header stripping puts back are a few
// bytes: one longer than this (a damaged or hostile file) is left out instead of read into memory.
constexpr uint64_t kMaxHeaderStringBytes = 4096;

// How many positions given by SeekHeads are tried: one or two in a sound file.
constexpr int kMaxPointersFollowed = 16;
// What is read of each element on the walk through the film: its ID and size are a few bytes.
constexpr size_t kWalkBytes = 4 * 1024;

// The string of an element of size bytes, unless it is longer than kMaxHeaderStringBytes.
void readHeaderString(EbmlReader& r, uint64_t size, std::string* out) {
  if (size <= kMaxHeaderStringBytes) r.readBytes(size, out);
}

void parseContentEncodings(EbmlReader& r, int64_t end, ContentEncoding* out) {
  forEachChild(r, end, [&](uint32_t id, uint64_t, int64_t encEnd) {
    if (id != kContentEncoding) return true;
    forEachChild(r, encEnd, [&](uint32_t cid, uint64_t, int64_t compEnd) {
      if (cid != kContentCompression) return true;
      out->kind = ContentEncoding::Kind::Zlib;  // ContentCompAlgo defaults to 0, zlib
      forEachChild(r, compEnd, [&](uint32_t pid, uint64_t psize, int64_t) {
        uint64_t algo;
        if (pid == kContentCompAlgo && r.readUInt(psize, &algo)) {
          out->kind = algo == 3 ? ContentEncoding::Kind::HeaderStripping
                      : algo == 0 ? ContentEncoding::Kind::Zlib
                                  : ContentEncoding::Kind::None;
        } else if (pid == kContentCompSettings) {
          readHeaderString(r, psize, &out->strippedBytes);
        }
        return true;
      });
      return true;
    });
    return true;
  });
}

TrackInfo parseTrackEntry(EbmlReader& r, int64_t end) {
  TrackInfo info;
  info.track.language = "eng";
  forEachChild(r, end, [&](uint32_t id, uint64_t size, int64_t childEnd) {
    uint64_t v;
    switch (id) {
      case kTrackNumber: if (r.readUInt(size, &v)) info.track.number = v; break;
      case kTrackType: if (r.readUInt(size, &v)) info.type = v; break;
      case kCodecId: readHeaderString(r, size, &info.track.codec); break;
      case kLanguage: readHeaderString(r, size, &info.track.language); break;
      case kLanguageBcp47: readHeaderString(r, size, &info.track.languageBcp47); break;
      case kName: readHeaderString(r, size, &info.track.name); break;
      case kFlagDefault: if (r.readUInt(size, &v)) info.track.isDefault = v != 0; break;
      case kFlagForced: if (r.readUInt(size, &v)) info.track.isForced = v != 0; break;
      case kFlagHearingImpaired: if (r.readUInt(size, &v)) info.track.hearingImpaired = v != 0; break;
      case kContentEncodings: parseContentEncodings(r, childEnd, &info.encoding); break;
      default: break;
    }
    return true;
  });
  for (std::string* s : {&info.track.codec, &info.track.language, &info.track.languageBcp47, &info.track.name}) {
    s->erase(std::find(s->begin(), s->end(), '\0'), s->end());
  }
  // ffmpeg still writes the older WebVTT mapping (D_WEBVTT/SUBTITLES, …/CAPTIONS…).
  if (info.track.codec.rfind("D_WEBVTT/", 0) == 0) {
    info.track.codec = "S_TEXT/WEBVTT";
    info.legacyWebVtt = true;
  }
  return info;
}

// Why a reader stopped short, or "" when it did not: bytes not there yet, or a failed read.
std::string stopOf(const EbmlReader& r) {
  if (r.waited()) return "bytes_not_there";
  if (r.failed()) return "io_error";
  return "";
}

void readTracks(EbmlReader& r, int64_t end, MkvHeader* h) {
  const bool whole = forEachChild(r, end, [&](uint32_t id, uint64_t, int64_t entryEnd) {
    if (id == kTrackEntry) h->tracks.push_back(parseTrackEntry(r, entryEnd));
    return true;
  });
  // A list cut short keeps the tracks before the cut; with none it says nothing of the film.
  h->hasTracks = whole || !h->tracks.empty();
}

// The positions SeekHeads give, from the start of the segment's data.
struct Pointers {
  std::vector<uint64_t> tracks;
  std::vector<uint64_t> seekHeads;
};

void readSeekHead(EbmlReader& r, int64_t end, Pointers* out) {
  forEachChild(r, end, [&](uint32_t id, uint64_t, int64_t seekEnd) {
    if (id != kSeek) return true;
    uint64_t target = 0, at = 0;
    bool placed = false;
    forEachChild(r, seekEnd, [&](uint32_t cid, uint64_t size, int64_t) {
      if (cid == kSeekId) r.readUInt(size, &target);
      if (cid == kSeekPosition) placed = r.readUInt(size, &at);
      return true;
    });
    if (placed && target == kTracks) out->tracks.push_back(at);
    if (placed && target == kSeekHead) out->seekHeads.push_back(at);
    return true;
  });
}

// Looks for Tracks where the SeekHeads say, through other SeekHeads too; false when no pointer
// leads to it, or when a read stopped on the way.
bool followPointers(EbmlReader& r, Pointers pointers, MkvHeader* h) {
  for (int followed = 0; followed < kMaxPointersFollowed; ++followed) {
    // The tracks first: another SeekHead may be where the bytes are not there yet.
    std::vector<uint64_t>& next = pointers.tracks.empty() ? pointers.seekHeads : pointers.tracks;
    if (next.empty()) return false;
    const uint64_t at = next.back();
    next.pop_back();
    if (at >= static_cast<uint64_t>(h->segmentEnd - h->segmentStart)) continue;
    uint32_t id;
    uint64_t size;
    bool unknown;
    if (!r.seek(h->segmentStart + static_cast<int64_t>(at)) || !r.readId(&id) || !r.readSize(&size, &unknown) || unknown)
      continue;
    const int64_t end = std::min<int64_t>(r.position() + static_cast<int64_t>(size), r.fileSize());
    if (id == kSeekHead) readSeekHead(r, end, &pointers);
    if (id == kTracks) {
      readTracks(r, end, h);
      return h->hasTracks;
    }
  }
  return false;
}

// Goes from the first cluster to the end of the segment by the sizes of the elements, reading only
// their first bytes; false when there is no Tracks, or when an element does not say its size.
bool walkToTracks(EbmlReader& r, MkvHeader* h) {
  if (h->firstClusterAt < 0 || !stopOf(r).empty() || !r.seek(h->firstClusterAt)) return false;
  r.readAhead(kWalkBytes);
  while (r.position() < h->segmentEnd) {
    uint32_t id;
    uint64_t size;
    bool unknown;
    if (!r.readId(&id) || !r.readSize(&size, &unknown) || unknown) return false;
    if (size > static_cast<uint64_t>(r.fileSize() - r.position())) return false;
    const int64_t end = r.position() + static_cast<int64_t>(size);
    if (id == kTracks) {
      readTracks(r, end, h);
      return h->hasTracks;
    }
    if (!r.seek(end)) return false;
  }
  return false;
}

}  // namespace

bool readHeader(MediaSource& source, MkvHeader* h, std::string* errorCode) {
  h->reader = std::make_unique<EbmlReader>(source);
  EbmlReader& r = *h->reader;
  uint32_t id;
  uint64_t size;
  bool unknown;
  if (!r.readId(&id) || id != kEbml || !r.readSize(&size, &unknown) || unknown || !r.seek(r.position() + size) ||
      !r.readId(&id) || id != kSegment || !r.readSize(&size, &unknown)) {
    *errorCode = stopOf(r).empty() ? "not_matroska" : stopOf(r);
    return false;
  }
  h->segmentStart = r.position();
  h->segmentEnd = unknown ? r.fileSize() : std::min<int64_t>(r.position() + size, r.fileSize());
  Pointers pointers;
  while (r.position() < h->segmentEnd) {
    int64_t at = r.position();
    if (!r.readId(&id)) break;
    if (id == kCluster) {
      h->firstClusterAt = at;
      break;
    }
    if (!r.readSize(&size, &unknown)) break;
    int64_t end = unknown ? h->segmentEnd : std::min<int64_t>(r.position() + size, r.fileSize());
    if (id == kInfo) {
      forEachChild(r, end, [&](uint32_t cid, uint64_t csize, int64_t) {
        uint64_t v;
        if (cid == kTimestampScale && r.readUInt(csize, &v) && v > 0) h->timestampScale = v;
        return true;
      });
    } else if (id == kTracks) {
      readTracks(r, end, h);
    } else if (id == kSeekHead) {
      // Read only if the tracks do not come before the film.
      pointers.seekHeads.push_back(static_cast<uint64_t>(at - h->segmentStart));
    }
    if (!r.seek(end)) break;
  }
  const bool found = h->hasTracks || followPointers(r, pointers, h) || walkToTracks(r, h);
  r.readAhead(EbmlReader::kBufferBytes);  // whoever reads the film next reads all of it
  *errorCode = stopOf(r);
  if (errorCode->empty() && !found) *errorCode = "no_tracks_element";
  return errorCode->empty();
}

bool readHeader(const std::string& path, MkvHeader* h, std::string* errorCode) {
  h->file = std::make_unique<FileMediaSource>(path);
  if (!h->file->opened()) {
    *errorCode = "io_error";
    return false;
  }
  return readHeader(*h->file, h, errorCode);
}

}  // namespace subtitle_engine
