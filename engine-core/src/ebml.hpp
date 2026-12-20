#pragma once
// Minimal EBML reader over a MediaSource (a file, a stream, a download still
// running), seeking past what it does not need. A read that waits for bytes not
// there yet, or that fails, stops the reader and says so (waited(), failed()):
// what was read before it is not the whole element.

#include <cstdint>
#include <string>
#include <vector>

#include "subtitle_engine/media_source.hpp"

namespace subtitle_engine {

class EbmlReader {
 public:
  static constexpr size_t kBufferBytes = 64 * 1024;
  explicit EbmlReader(MediaSource& source);
  int64_t position() const { return pos_; }
  int64_t fileSize() const { return size_; }
  bool waited() const { return waited_; }  // a read found bytes not there yet (kWait)
  bool failed() const { return failed_; }  // a read failed (kError)
  bool seek(int64_t to);
  void readAhead(size_t bytes) { ahead_ = bytes; }  // how much each read of the source asks for
  bool readId(uint32_t* id);                      // marker bit kept, 1–4 bytes
  bool readSize(uint64_t* size, bool* unknown);   // marker bit removed, 1–8 bytes
  bool readBytes(uint64_t count, std::string* out);
  bool readUInt(uint64_t size, uint64_t* value);

 private:
  bool readByte(uint8_t* b);
  bool fill();  // the buffer from pos_ on; false at the end, on a wait or a failure
  MediaSource& source_;
  int64_t pos_ = 0;
  int64_t size_ = 0;
  size_t ahead_ = kBufferBytes;
  std::vector<uint8_t> buffer_;
  int64_t bufferAt_ = 0;  // the offset of buffer_[0]
  bool waited_ = false;
  bool failed_ = false;
};

}  // namespace subtitle_engine
