#pragma once
// A file on the disk as a MediaSource, for the functions that take a path.

#include <cstdio>
#include <string>

#include "subtitle_engine/media_source.hpp"

namespace subtitle_engine {

class FileMediaSource : public MediaSource {
 public:
  explicit FileMediaSource(const std::string& path);
  ~FileMediaSource() override;
  FileMediaSource(const FileMediaSource&) = delete;
  FileMediaSource& operator=(const FileMediaSource&) = delete;

  bool opened() const { return file_ != nullptr; }
  ReadResult read(uint64_t offset, uint8_t* buffer, size_t length) override;
  int64_t size() const override { return size_; }

 private:
  FILE* file_;
  int64_t size_ = -1;
};

}  // namespace subtitle_engine
