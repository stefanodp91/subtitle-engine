#include "subtitle_engine/mkv_text_tracks.hpp"

#include <zlib.h>

#include <algorithm>

#include "ebml.hpp"
#include "mkv_elements.hpp"
#include "mkv_header.hpp"
#include "mkv_internal.hpp"

namespace subtitle_engine {

namespace {

constexpr uint64_t kSubtitleTrackType = 0x11;
// A subtitle block never needs more than this once decompressed.
constexpr size_t kMaxBlockBytes = 1 << 20;

bool isSegmentChild(uint32_t id) {
  return id == kCluster || id == kCues || id == kTags || id == kChapters || id == kAttachments ||
         id == kSeekHead || id == kInfo || id == kTracks;
}

bool isTextCodec(const std::string& codec) {
  return codec == "S_TEXT/UTF8" || codec == "S_TEXT/ASS" || codec == "S_TEXT/SSA" || codec == "S_TEXT/WEBVTT";
}

std::vector<TextTrack> subtitleTracksOf(const MkvHeader& h) {
  std::vector<TextTrack> out;
  for (const auto& info : h.tracks) {
    if (info.type != kSubtitleTrackType) continue;
    TextTrack track = info.track;
    track.isText = isTextCodec(track.codec);
    out.push_back(track);
  }
  return out;
}

std::string textFromPayload(const TrackInfo& info, std::string payload) {
  const std::string& codec = info.track.codec;
  payload.erase(std::find(payload.begin(), payload.end(), '\0'), payload.end());
  if (info.legacyWebVtt) {
    for (int line = 0; line < 2; ++line) {
      size_t nl = payload.find('\n');
      payload = nl == std::string::npos ? std::string() : payload.substr(nl + 1);
    }
  }
  if (codec == "S_TEXT/ASS" || codec == "S_TEXT/SSA") {
    // ReadOrder, Layer, Style, Name, MarginL, MarginR, MarginV, Effect, Text
    size_t at = 0;
    for (int commas = 0; commas < 8 && at != std::string::npos; ++commas) {
      at = payload.find(',', at);
      if (at != std::string::npos) ++at;
    }
    if (at != std::string::npos) payload = payload.substr(at);
    for (const char* br : {"\\N", "\\n"}) {
      for (size_t p = payload.find(br); p != std::string::npos; p = payload.find(br, p + 1)) payload.replace(p, 2, "\n");
    }
  }
  for (size_t p = payload.find("\r\n"); p != std::string::npos; p = payload.find("\r\n", p)) payload.erase(p, 1);
  while (!payload.empty() && (payload.back() == '\n' || payload.back() == '\r')) payload.pop_back();
  return payload;
}

// One Block or SimpleBlock body; appends a cue when it belongs to the track.
void readBlock(EbmlReader& r, int64_t end, uint64_t track, int64_t clusterTs, int64_t durationTs,
               const TrackInfo& info, uint64_t scale, std::vector<Cue>* cues) {
  uint64_t number;
  bool unknown;
  if (!r.readSize(&number, &unknown) || number != track) return;
  std::string head;
  if (r.position() + 3 > end || !r.readBytes(3, &head)) return;
  int16_t relative = static_cast<int16_t>((static_cast<uint8_t>(head[0]) << 8) | static_cast<uint8_t>(head[1]));
  if (static_cast<uint8_t>(head[2]) & 0x06) return;  // laced blocks: never used for text subtitles
  std::string payload;
  if (!r.readBytes(end - r.position(), &payload)) return;
  auto decoded = decodeBlockPayload(payload, info.encoding);
  if (!decoded) return;
  int64_t start = (clusterTs + relative) * static_cast<int64_t>(scale) / 1000000;
  int64_t length = durationTs * static_cast<int64_t>(scale) / 1000000;
  cues->push_back({start, start + length, textFromPayload(info, *decoded)});
}

}  // namespace

std::optional<std::string> decodeBlockPayload(const std::string& payload, const ContentEncoding& encoding) {
  switch (encoding.kind) {
    case ContentEncoding::Kind::None: return payload;
    case ContentEncoding::Kind::HeaderStripping: return encoding.strippedBytes + payload;
    case ContentEncoding::Kind::Zlib: break;
  }
  z_stream stream{};
  if (inflateInit(&stream) != Z_OK) return std::nullopt;
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(payload.data()));
  stream.avail_in = static_cast<uInt>(payload.size());
  std::string out;
  char buffer[4096];
  int status;
  do {
    stream.next_out = reinterpret_cast<Bytef*>(buffer);
    stream.avail_out = sizeof(buffer);
    status = inflate(&stream, Z_NO_FLUSH);
    if (status != Z_OK && status != Z_STREAM_END) {
      inflateEnd(&stream);
      return std::nullopt;
    }
    out.append(buffer, sizeof(buffer) - stream.avail_out);
    if (out.size() > kMaxBlockBytes) {
      inflateEnd(&stream);
      return std::nullopt;
    }
  } while (status != Z_STREAM_END);
  inflateEnd(&stream);
  return out;
}

std::vector<TextTrack> listTextTracks(const std::string& path, std::string* errorCode) {
  MkvHeader h;
  if (!readHeader(path, &h, errorCode)) return {};
  std::vector<TextTrack> out;
  for (const auto& info : h.tracks) {
    if (info.type == kSubtitleTrackType && isTextCodec(info.track.codec)) out.push_back(info.track);
  }
  return out;
}

std::vector<TextTrack> listSubtitleTracks(const std::string& path, std::string* errorCode) {
  MkvHeader h;
  if (!readHeader(path, &h, errorCode)) return {};
  return subtitleTracksOf(h);
}

std::vector<TextTrack> listSubtitleTracks(MediaSource& source, std::string* errorCode) {
  MkvHeader h;
  if (!readHeader(source, &h, errorCode)) return {};
  return subtitleTracksOf(h);
}

std::optional<Extraction> extractTextTrack(const std::string& path, uint64_t trackNumber, std::string* errorCode) {
  MkvHeader h;
  if (!readHeader(path, &h, errorCode)) return std::nullopt;
  auto it = std::find_if(h.tracks.begin(), h.tracks.end(),
                         [&](const TrackInfo& t) { return t.track.number == trackNumber; });
  if (it == h.tracks.end()) {
    *errorCode = "track_not_found";
    return std::nullopt;
  }
  if (it->type != kSubtitleTrackType || !isTextCodec(it->track.codec)) {
    *errorCode = "not_text_track";
    return std::nullopt;
  }
  Extraction result;
  if (h.firstClusterAt < 0) return result;
  EbmlReader& r = *h.reader;
  r.seek(h.firstClusterAt);
  bool truncated = false;
  while (r.position() < h.segmentEnd) {
    uint32_t id;
    uint64_t size;
    bool unknown;
    if (!r.readId(&id) || !r.readSize(&size, &unknown)) {
      truncated = r.position() < h.segmentEnd;
      break;
    }
    int64_t end = unknown ? h.segmentEnd : r.position() + static_cast<int64_t>(size);
    if (id != kCluster) {
      if (end > r.fileSize() || !r.seek(end)) {
        truncated = end > r.fileSize();
        break;
      }
      continue;
    }
    int64_t clusterTs = 0;
    // Children of a cluster; an unknown-size cluster ends at the next segment-level element.
    while (r.position() < std::min<int64_t>(end, r.fileSize())) {
      int64_t at = r.position();
      uint32_t cid;
      uint64_t csize;
      bool cunknown;
      if (!r.readId(&cid) || !r.readSize(&csize, &cunknown) || cunknown) {
        truncated = true;
        break;
      }
      if (unknown && isSegmentChild(cid)) {
        r.seek(at);
        break;
      }
      int64_t childEnd = r.position() + static_cast<int64_t>(csize);
      if (childEnd > r.fileSize()) {
        truncated = true;
        break;
      }
      if (cid == kTimestamp) {
        uint64_t v;
        if (r.readUInt(csize, &v)) clusterTs = static_cast<int64_t>(v);
      } else if (cid == kSimpleBlock) {
        readBlock(r, childEnd, trackNumber, clusterTs, 0, *it, h.timestampScale, &result.cues);
      } else if (cid == kBlockGroup) {
        int64_t blockAt = -1, blockEnd = -1;
        int64_t duration = 0;
        forEachChild(r, childEnd, [&](uint32_t gid, uint64_t gsize, int64_t gEnd) {
          uint64_t v;
          if (gid == kBlock) {
            blockAt = r.position();
            blockEnd = gEnd;
          } else if (gid == kBlockDuration && r.readUInt(gsize, &v)) {
            duration = static_cast<int64_t>(v);
          }
          return true;
        });
        if (blockAt >= 0 && r.seek(blockAt)) {
          readBlock(r, blockEnd, trackNumber, clusterTs, duration, *it, h.timestampScale, &result.cues);
        }
      }
      if (!r.seek(childEnd)) {
        truncated = true;
        break;
      }
    }
    if (truncated) break;
    if (!unknown && !r.seek(std::min<int64_t>(end, r.fileSize()))) break;
    if (!unknown && end > r.fileSize()) {
      truncated = true;
      break;
    }
  }
  std::stable_sort(result.cues.begin(), result.cues.end(),
                   [](const Cue& a, const Cue& b) { return a.startMs < b.startMs; });
  result.complete = !truncated;
  return result;
}

}  // namespace subtitle_engine
