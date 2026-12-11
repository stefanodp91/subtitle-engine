#include "file_media_source.hpp"

namespace subtitle_engine {

FileMediaSource::FileMediaSource(const std::string& path) : file_(fopen(path.c_str(), "rb")) {
  if (!file_) return;
  fseeko(file_, 0, SEEK_END);
  size_ = ftello(file_);
}

FileMediaSource::~FileMediaSource() {
  if (file_) fclose(file_);
}

ReadResult FileMediaSource::read(uint64_t offset, uint8_t* buffer, size_t length) {
  if (!file_) return {ReadStatus::kError, 0};
  if (static_cast<int64_t>(offset) >= size_) return {ReadStatus::kEnd, 0};
  if (fseeko(file_, static_cast<off_t>(offset), SEEK_SET) != 0) return {ReadStatus::kError, 0};
  const size_t got = fread(buffer, 1, length, file_);
  return got > 0 ? ReadResult{ReadStatus::kData, got} : ReadResult{ReadStatus::kError, 0};
}

}  // namespace subtitle_engine
