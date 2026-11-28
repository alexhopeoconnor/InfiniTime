#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using lfs_size_t = uint32_t;

struct lfs_file {
  uint32_t offset = 0;
  bool open = false;
};

struct lfs_dir_t {
  bool open = false;
  bool served = false;
};

struct lfs_info {
  uint8_t type = 0;
  lfs_size_t size = 0;
  const char* name = "";
};

#define LFS_TYPE_REG        1
#define LFS_TYPE_DIR        2
#define LFS_ERR_OK          0
#define LFS_ERR_NOENT       -2
#define LFS_ERR_ISDIR       -6
#define LFS_ERR_NAMETOOLONG -36
#define LFS_O_RDONLY        1
#define LFS_O_WRONLY        2
#define LFS_O_RDWR          3
#define LFS_O_CREAT         0x0100

namespace Pinetime::Controllers {
  class FS {
  public:
    struct Behavior {
      int statResult = LFS_ERR_OK;
      lfs_info statInfo {};
      int openResult = 0;
      int closeResult = 0;
      int readResult = 0;
      int seekResult = 0;
      std::string content = "abc";
      int dirOpenResult = 0;
      int dirCloseResult = 0;
      int dirRewindResult = 0;
      int dirReadFailAtCall = 0;
      int dirReadError = 0;
      bool dirHasEntry = false;
      std::string dirEntryName = "entry";
      uint8_t dirEntryType = LFS_TYPE_REG;
      lfs_size_t dirEntrySize = 0;
    };

    FS() = default;

    explicit FS(void*) {
    }

    int FileOpen(lfs_file* file, const char*, int) {
      ++openCalls;
      file->open = behavior.openResult == 0;
      file->offset = 0;
      return behavior.openResult;
    }

    int FileClose(lfs_file* file) {
      ++closeCalls;
      file->open = false;
      return behavior.closeResult;
    }

    int FileRead(lfs_file* file, uint8_t* buffer, uint32_t size) {
      ++readCalls;
      if (behavior.readResult < 0) {
        return behavior.readResult;
      }
      const auto available = behavior.content.size() > file->offset ? behavior.content.size() - file->offset : 0;
      const auto count = std::min<size_t>(size, available);
      if (count > 0) {
        std::memcpy(buffer, behavior.content.data() + file->offset, count);
      }
      file->offset += count;
      return static_cast<int>(count);
    }

    int FileWrite(lfs_file*, const uint8_t*, uint32_t size) {
      ++writeCalls;
      return static_cast<int>(size);
    }

    int FileSeek(lfs_file* file, uint32_t position) {
      ++seekCalls;
      lastSeekPosition = position;
      file->offset = position;
      // littlefs returns the resulting absolute offset on success.
      return behavior.seekResult < 0 ? behavior.seekResult : static_cast<int>(position);
    }

    int FileDelete(const char*) {
      return 0;
    }

    int DirOpen(const char*, lfs_dir_t* dir) {
      ++dirOpenCalls;
      dir->open = behavior.dirOpenResult == 0;
      dir->served = false;
      return behavior.dirOpenResult;
    }

    int DirClose(lfs_dir_t* dir) {
      ++dirCloseCalls;
      dir->open = false;
      return behavior.dirCloseResult;
    }

    int DirRead(lfs_dir_t* dir, lfs_info* info) {
      ++dirReadCalls;
      if (behavior.dirReadFailAtCall > 0 && dirReadCalls >= static_cast<unsigned>(behavior.dirReadFailAtCall)) {
        return behavior.dirReadError;
      }
      if (!dir->open || dir->served || !behavior.dirHasEntry) {
        return 0;
      }
      dir->served = true;
      info->type = behavior.dirEntryType;
      info->size = behavior.dirEntrySize;
      info->name = behavior.dirEntryName.c_str();
      return 1;
    }

    int DirRewind(lfs_dir_t* dir) {
      ++dirRewindCalls;
      dir->served = false;
      return behavior.dirRewindResult;
    }

    int DirCreate(const char*) {
      return 0;
    }

    int Rename(const char*, const char*) {
      return 0;
    }

    int Stat(const char*, lfs_info* info) {
      ++statCalls;
      *info = behavior.statInfo;
      return behavior.statResult;
    }

    uint32_t GetFSSize() {
      return 0;
    }

    static uint32_t getSize() {
      return 4096;
    }

    static uint32_t getBlockSize() {
      return 4096;
    }

    Behavior behavior;
    unsigned openCalls = 0;
    unsigned closeCalls = 0;
    unsigned readCalls = 0;
    unsigned writeCalls = 0;
    unsigned seekCalls = 0;
    uint32_t lastSeekPosition = 0;
    unsigned statCalls = 0;
    unsigned dirOpenCalls = 0;
    unsigned dirCloseCalls = 0;
    unsigned dirReadCalls = 0;
    unsigned dirRewindCalls = 0;
  };
}
