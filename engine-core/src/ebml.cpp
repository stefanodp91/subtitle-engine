#include "ebml.hpp"

#include <algorithm>
#include <limits>

namespace subtitle_engine {

EbmlReader::EbmlReader(MediaSource& source) : source_(source) {
  const int64_t whole = source_.size();
  size_ = whole >= 0 ? whole : std::numeric_limits<int64_t>::max();
}

bool EbmlReader::seek(int64_t to) {
  if (to < 0 || to > size_) return false;
  pos_ = to;
  return true;
}

bool EbmlReader::fill() {
  if (waited_ || failed_ || pos_ >= size_) return false;
  buffer_.resize(kBufferBytes);
  const ReadResult r = source_.read(static_cast<uint64_t>(pos_), buffer_.data(), buffer_.size());
  switch (r.status) {
    case ReadStatus::kData:
      if (r.bytes == 0) break;
      buffer_.resize(r.bytes);
      bufferAt_ = pos_;
      return true;
    case ReadStatus::kEnd:
      break;
    case ReadStatus::kWait:
      waited_ = true;
      break;
    case ReadStatus::kError:
      failed_ = true;
      break;
  }
  buffer_.clear();
  return false;
}

bool EbmlReader::readByte(uint8_t* b) {
  const bool inBuffer = pos_ >= bufferAt_ && pos_ < bufferAt_ + static_cast<int64_t>(buffer_.size());
  if (!inBuffer && !fill()) return false;
  *b = buffer_[static_cast<size_t>(pos_ - bufferAt_)];
  ++pos_;
  return true;
}

bool EbmlReader::readId(uint32_t* id) {
  uint8_t first;
  if (!readByte(&first) || first == 0) return false;
  int length = 1;
  while (!(first & (0x80 >> (length - 1)))) ++length;
  if (length > 4) return false;
  uint32_t value = first;
  for (int i = 1; i < length; ++i) {
    uint8_t b;
    if (!readByte(&b)) return false;
    value = (value << 8) | b;
  }
  *id = value;
  return true;
}

bool EbmlReader::readSize(uint64_t* size, bool* unknown) {
  uint8_t first;
  if (!readByte(&first) || first == 0) return false;
  int length = 1;
  while (!(first & (0x80 >> (length - 1)))) ++length;
  uint64_t value = first & (0xFF >> length);
  bool allOnes = value == (0xFFu >> length);
  for (int i = 1; i < length; ++i) {
    uint8_t b;
    if (!readByte(&b)) return false;
    value = (value << 8) | b;
    allOnes = allOnes && b == 0xFF;
  }
  *unknown = allOnes;
  *size = value;
  return true;
}

bool EbmlReader::readBytes(uint64_t count, std::string* out) {
  if (pos_ > size_ || count > static_cast<uint64_t>(size_ - pos_)) return false;
  // Appended as the bytes come, never sized from the declared count: a size an element only
  // claims (a damaged file, a stream of unknown size) allocates nothing ahead of the data.
  out->clear();
  for (uint64_t done = 0; done < count;) {
    const bool inBuffer = pos_ >= bufferAt_ && pos_ < bufferAt_ + static_cast<int64_t>(buffer_.size());
    if (!inBuffer && !fill()) return false;
    const size_t from = static_cast<size_t>(pos_ - bufferAt_);
    const size_t take = static_cast<size_t>(std::min<uint64_t>(count - done, buffer_.size() - from));
    out->append(reinterpret_cast<const char*>(buffer_.data()) + from, take);
    done += take;
    pos_ += static_cast<int64_t>(take);
  }
  return true;
}

bool EbmlReader::readUInt(uint64_t size, uint64_t* value) {
  if (size > 8) return false;
  std::string bytes;
  if (!readBytes(size, &bytes)) return false;
  uint64_t v = 0;
  for (unsigned char c : bytes) v = (v << 8) | c;
  *value = v;
  return true;
}

}  // namespace subtitle_engine
