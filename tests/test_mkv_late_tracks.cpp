// Matroska films whose track list is not before the first cluster: an editor
// that changes a track's name or language may write the list again at the end
// of the file, and leave only a pointer (SeekHead) at the start.
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "file_source.hpp"
#include "subtitle_engine/mkv_text_tracks.hpp"

using namespace subtitle_engine;

namespace {

const std::string kEbmlId("\x1A\x45\xDF\xA3", 4), kSegmentId("\x18\x53\x80\x67", 4), kTracksId("\x16\x54\xAE\x6B", 4),
    kClusterId("\x1F\x43\xB6\x75", 4), kSeekHeadId("\x11\x4D\x9B\x74", 4), kVoidId("\xEC", 1);

// Larger than the reader's buffer, so that what follows is never read by chance.
constexpr size_t kFilmBytes = 200 * 1024;

std::string bigEndian(uint64_t value, int bytes) {
  std::string out;
  for (int shift = 8 * (bytes - 1); shift >= 0; shift -= 8) out += static_cast<char>((value >> shift) & 0xFF);
  return out;
}

// An element whose size is written on 8 bytes: its place does not depend on its data.
std::string element(const std::string& id, const std::string& data) {
  return id + '\x01' + bigEndian(data.size(), 7) + data;
}

std::string tracks(const std::string& language = "fre") {
  const std::string entry = element("\xD7", std::string("\x01", 1)) + element("\x83", "\x11") +
                            element("\x86", "S_TEXT/UTF8") + element("\x22\xB5\x9C", language);
  return element(kTracksId, element("\xAE", entry));
}

// One cluster at [seconds] with a line of track 1 and the bytes of a film after it.
std::string cluster(int seconds, size_t filmBytes = kFilmBytes) {
  const std::string body = std::string("\x81\x00\x00\x00", 4) + "line " + std::to_string(seconds);
  return element(kClusterId, element("\xE7", bigEndian(static_cast<uint64_t>(seconds) * 1000, 4)) +
                                 element("\xA3", body) + element(kVoidId, std::string(filmBytes, '\0')));
}

// A SeekHead that says where elements are, from the start of the segment's data.
std::string seekHead(const std::vector<std::pair<std::string, uint64_t>>& to) {
  std::string entries;
  for (const auto& [id, at] : to)
    entries += element("\x4D\xBB", element("\x53\xAB", id) + element("\x53\xAC", bigEndian(at, 8)));
  return element(kSeekHeadId, entries);
}

// The length of a SeekHead with one entry.
uint64_t seekHeadBytes() { return seekHead({{kTracksId, 0}}).size(); }

std::string film(const std::string& segmentData) {
  return element(kEbmlId, "") + element(kSegmentId, segmentData);
}

// Where the segment's data starts in film().
uint64_t dataAt() { return film("").size(); }

std::string write(const std::string& name, const std::string& bytes) {
  const std::string path = std::string(SE_TMP) + "/" + name;
  std::ofstream(path, std::ios::binary) << bytes;
  return path;
}

// Two clusters, then the tracks, pointed at from the start.
std::string pointedFilm() {
  const std::string film2 = cluster(1) + cluster(2);
  return film(seekHead({{kTracksId, seekHeadBytes() + film2.size()}}) + film2 + tracks());
}

void expectTheTrack(const std::string& path) {
  std::string error;
  const auto list = listSubtitleTracks(path, &error);
  EXPECT_EQ(error, "");
  ASSERT_EQ(list.size(), 1u);
  EXPECT_EQ(list[0].language, "fre");
  FileSource source(path);
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_EQ(error, "");
}

void expectError(const std::string& path, const std::string& code) {
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(path, &error).empty());
  EXPECT_EQ(error, code);
}

}  // namespace

TEST(MkvLateTracks, AreFoundWhereTheSeekHeadSays) { expectTheTrack(write("late_pointed.mkv", pointedFilm())); }

TEST(MkvLateTracks, AreFoundWithoutAPointer) {
  expectTheTrack(write("late_no_pointer.mkv", film(cluster(1) + cluster(2) + tracks())));
}

TEST(MkvLateTracks, AreFoundThroughASecondSeekHead) {
  const std::string two = cluster(1) + cluster(2);
  const uint64_t second = seekHeadBytes() + two.size();
  expectTheTrack(write("late_chain.mkv", film(seekHead({{kSeekHeadId, second}}) + two +
                                              seekHead({{kTracksId, second + seekHeadBytes()}}) + tracks())));
}

TEST(MkvLateTracks, AreLookedForWhenThePointerIsWrong) {
  // At another element, past the end, and where no file reaches.
  for (uint64_t at : {seekHeadBytes(), uint64_t{1} << 40, uint64_t{0x7FFFFFFFFFFFFFF0}, uint64_t{0xFFFFFFFFFFFFFFF0}}) {
    expectTheTrack(write("late_wrong_pointer.mkv", film(seekHead({{kTracksId, at}}) + cluster(1) + cluster(2) + tracks())));
  }
}

TEST(MkvLateTracks, TheLinesAreExtracted) {
  const std::string path = write("late_extract.mkv", pointedFilm());
  std::string error;
  const auto e = extractTextTrack(path, 1, &error);
  ASSERT_TRUE(e) << error;
  EXPECT_TRUE(e->complete);
  ASSERT_EQ(e->cues.size(), 2u);
  EXPECT_EQ(e->cues[0].text, "line 1");
  EXPECT_EQ(e->cues[1].startMs, 2000);
}

TEST(MkvLateTracks, BytesNotThereYetAreAnErrorNotAnEmptyList) {
  const std::string bytes = pointedFilm();
  const std::string path = write("late_waiting.mkv", bytes);
  for (int64_t limit : {static_cast<int64_t>(kFilmBytes), static_cast<int64_t>(bytes.size() - 10)}) {
    FileSource source(path, limit, ReadStatus::kWait);
    std::string error;
    EXPECT_TRUE(listSubtitleTracks(source, &error).empty());
    EXPECT_EQ(error, "bytes_not_there") << limit;
  }
  FileSource failing(path, static_cast<int64_t>(kFilmBytes), ReadStatus::kError);
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(failing, &error).empty());
  EXPECT_EQ(error, "io_error");
}

TEST(MkvLateTracks, WithoutAPointerBytesNotThereYetAreAnErrorToo) {
  const std::string path = write("late_waiting_walk.mkv", film(cluster(1) + cluster(2) + tracks()));
  FileSource source(path, static_cast<int64_t>(kFilmBytes / 2), ReadStatus::kWait);
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(source, &error).empty());
  EXPECT_EQ(error, "bytes_not_there");
}

TEST(MkvLateTracks, APointedListAsksNothingOfTheFilm) {
  const std::string bytes = pointedFilm();
  FileSource source(write("late_hole.mkv", bytes));
  // The film between the first cluster's start and the tracks reads as zeros.
  source.zeroBetween(static_cast<int64_t>(dataAt() + seekHeadBytes() + 4), static_cast<int64_t>(bytes.size() - tracks().size()));
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_EQ(error, "");
}

TEST(MkvLateTracks, AChainOfPointersAsksNothingOfTheFilm) {
  const std::string two = cluster(1) + cluster(2);
  const uint64_t second = seekHeadBytes() + two.size();
  const std::string bytes =
      film(seekHead({{kSeekHeadId, second}}) + two + seekHead({{kTracksId, second + seekHeadBytes()}}) + tracks());
  FileSource source(write("late_chain_hole.mkv", bytes));
  source.zeroBetween(static_cast<int64_t>(dataAt() + seekHeadBytes() + 4), static_cast<int64_t>(dataAt() + second));
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_EQ(error, "");
}

TEST(MkvLateTracks, ThePointerToTheTracksComesBeforeTheOneToAnotherSeekHead) {
  // The tracks are there, the bytes of the second SeekHead are not yet.
  const uint64_t heads = seekHead({{kTracksId, 0}, {kSeekHeadId, 0}}).size();
  const uint64_t tracksAt = heads + cluster(1).size();
  const uint64_t second = tracksAt + tracks().size() + cluster(2).size();
  const std::string bytes = film(seekHead({{kTracksId, tracksAt}, {kSeekHeadId, second}}) + cluster(1) + tracks() +
                                 cluster(2) + seekHead({{kTracksId, tracksAt}}));
  FileSource source(write("late_order.mkv", bytes), static_cast<int64_t>(dataAt() + tracksAt + tracks().size()),
                    ReadStatus::kWait);
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_EQ(error, "");
}

TEST(MkvLateTracks, AreFoundInASegmentThatDoesNotSayItsSize) {
  const std::string unknownSize("\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8);
  expectTheTrack(write("late_endless_segment.mkv",
                       element(kEbmlId, "") + kSegmentId + unknownSize + cluster(1) + cluster(2) + tracks()));
}

TEST(MkvLateTracks, AFilmCutInsideItsLastClusterSaysItHasNoList) {
  std::string bytes = film(cluster(1) + cluster(2) + tracks());
  bytes.resize(bytes.size() - tracks().size() - 100);
  expectError(write("late_cut.mkv", bytes), "no_tracks_element");
}

TEST(MkvLateTracks, AListCutInsideItsFirstTrackIsNotAnEmptyList) {
  for (const std::string& whole : {film(tracks()), film(cluster(1) + tracks())}) {
    std::string bytes = whole;
    bytes.resize(bytes.size() - 5);
    expectError(write("late_cut_list.mkv", bytes), "no_tracks_element");
  }
}

TEST(MkvLateTracks, AListCutInsideItsSecondTrackKeepsTheFirst) {
  const std::string one = tracks().substr(12), two = tracks("ger").substr(12);  // the entries, without Tracks itself
  std::string bytes = film(element(kTracksId, one + two));
  bytes.resize(bytes.size() - 5);
  expectTheTrack(write("late_cut_second.mkv", bytes));
}

TEST(MkvLateTracks, ASeekHeadAfterOtherElementsIsFollowedToo) {
  const std::string before = element(kVoidId, std::string(100, '\0'));
  const std::string two = cluster(1) + cluster(2);
  const uint64_t at = before.size() + seekHeadBytes() + two.size();
  const std::string bytes = film(before + seekHead({{kTracksId, at}}) + two + tracks());
  FileSource source(write("late_after_void.mkv", bytes));
  source.zeroBetween(static_cast<int64_t>(dataAt() + at - two.size() + 4), static_cast<int64_t>(dataAt() + at));
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_EQ(error, "");
}

TEST(MkvLateTracks, ASeekHeadIsReadOnlyWhenItIsNeeded) {
  // The tracks are before the film: the pointers, however many, say nothing new.
  const std::string heads = element(kSeekHeadId, std::string(1024 * 1024, '\xEC'));
  FileSource source(write("huge_seek_head.mkv", film(heads + tracks() + cluster(1))));
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_LE(source.bytesRead.load(), 128 * 1024);
}

TEST(MkvLateTracks, WalkingThroughTheFilmReadsLittleOfIt) {
  std::string clusters;
  for (int i = 0; i < 40; ++i) clusters += cluster(i);
  const std::string bytes = film(clusters + tracks());
  FileSource source(write("late_walk.mkv", bytes));
  std::string error;
  EXPECT_EQ(listSubtitleTracks(source, &error).size(), 1u);
  EXPECT_LT(source.bytesRead.load(), static_cast<int64_t>(bytes.size() / 20));
}

TEST(MkvLateTracks, AFilmWithNoTrackListSaysSo) {
  expectError(write("no_tracks.mkv", film(cluster(1) + cluster(2))), "no_tracks_element");
  expectError(write("no_tracks_no_film.mkv", film("")), "no_tracks_element");
  std::string error;
  EXPECT_FALSE(extractTextTrack(write("no_tracks.mkv", film(cluster(1))), 1, &error));
  EXPECT_EQ(error, "no_tracks_element");
}

TEST(MkvLateTracks, SeekHeadsThatPointAtEachOtherEnd) {
  const std::string two = cluster(1) + cluster(2);
  const uint64_t second = seekHeadBytes() + two.size();
  expectError(write("seek_loop.mkv",
                    film(seekHead({{kSeekHeadId, second}}) + two + seekHead({{kSeekHeadId, 0}}))),
              "no_tracks_element");
}

TEST(MkvLateTracks, AClusterOfUnknownSizeIsNotWalkedThrough) {
  const std::string endless = kClusterId + std::string("\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 8) + std::string(kFilmBytes, '\0');
  expectError(write("endless.mkv", film(endless)), "no_tracks_element");
}

TEST(MkvLateTracks, AnEmptyListBeforeTheFilmIsAnEmptyList) {
  std::string error;
  EXPECT_TRUE(listSubtitleTracks(write("empty_tracks.mkv", film(element(kTracksId, "") + cluster(1))), &error).empty());
  EXPECT_EQ(error, "");
}
