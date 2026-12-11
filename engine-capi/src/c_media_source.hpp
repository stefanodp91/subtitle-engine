#pragma once
// The caller's read function (se_media_source) as the engine's MediaSource.

#include "subtitle_engine/media_source.hpp"
#include "subtitle_engine_c.h"

namespace subtitle_engine::capi {

class CMediaSource : public MediaSource {
 public:
  explicit CMediaSource(const se_media_source& source) : source_(source) {}
  ReadResult read(uint64_t offset, uint8_t* buffer, size_t length) override {
    const long long r = source_.read(source_.opaque, offset, buffer, length);
    if (r > 0) return {ReadStatus::kData, static_cast<size_t>(r)};
    if (r == SE_READ_END) return {ReadStatus::kEnd, 0};
    if (r == SE_READ_WAIT) return {ReadStatus::kWait, 0};
    return {ReadStatus::kError, 0};
  }
  int64_t size() const override { return source_.size; }

 private:
  se_media_source source_;
};

}  // namespace subtitle_engine::capi
