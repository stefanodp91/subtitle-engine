#pragma once
// The Matroska elements the reader knows, and the walk over an element's children.

#include <algorithm>
#include <cstdint>

#include "ebml.hpp"

namespace subtitle_engine {

// Element IDs (Matroska specification).
inline constexpr uint32_t kEbml = 0x1A45DFA3, kSegment = 0x18538067, kInfo = 0x1549A966, kTimestampScale = 0x2AD7B1,
                   kTracks = 0x1654AE6B, kTrackEntry = 0xAE, kTrackNumber = 0xD7, kTrackType = 0x83,
                   kCodecId = 0x86, kLanguage = 0x22B59C, kLanguageBcp47 = 0x22B59D, kName = 0x536E,
                   kFlagDefault = 0x88, kFlagForced = 0x55AA, kFlagHearingImpaired = 0x55AB,
                   kContentEncodings = 0x6D80, kContentEncoding = 0x6240, kContentCompression = 0x5034,
                   kContentCompAlgo = 0x4254, kContentCompSettings = 0x4255, kCluster = 0x1F43B675,
                   kTimestamp = 0xE7, kSimpleBlock = 0xA3, kBlockGroup = 0xA0, kBlock = 0xA1,
                   kBlockDuration = 0x9B, kCues = 0x1C53BB6B, kTags = 0x1254C367, kChapters = 0x1043A770,
                   kAttachments = 0x1941A469, kSeekHead = 0x114D9B74,
                   kSeek = 0x4DBB, kSeekId = 0x53AB, kSeekPosition = 0x53AC;

// Calls visit(id, size, end) for each child of [start, end); stops when visit returns false.
template <class Visit>
bool forEachChild(EbmlReader& r, int64_t end, Visit visit) {
  while (r.position() < end) {
    uint32_t id;
    uint64_t size;
    bool unknown;
    if (!r.readId(&id) || !r.readSize(&size, &unknown)) return false;
    int64_t childEnd = unknown ? end : r.position() + static_cast<int64_t>(size);
    if (childEnd > r.fileSize()) return false;
    int64_t dataStart = r.position();
    if (!visit(id, size, childEnd)) return true;
    if (!r.seek(std::max(childEnd, dataStart))) return false;
  }
  return true;
}

}  // namespace subtitle_engine
