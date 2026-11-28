// Exercises the production FSService command handler against a deterministic
// littlefs-like fake. The wire structs mirror the packed layouts in FSService.h.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "components/ble/FSService.h"
#include "systemtask/SystemTask.h"

using Pinetime::Controllers::FS;
using Pinetime::Controllers::FSService;
using Pinetime::System::SystemTask;

void vTaskDelay(TickType_t) {
}

namespace {
  struct ReadResponseHeader {
    uint8_t command;
    uint8_t status;
    uint16_t padding;
    uint32_t chunkoff;
    uint32_t totallen;
    uint32_t chunklen;
  } __attribute__((packed));

  struct WriteResponseHeader {
    uint8_t command;
    uint8_t status;
    uint16_t padding;
    uint32_t offset;
    uint64_t modTime;
    uint32_t freespace;
  } __attribute__((packed));

  struct ListDirResponseHeader {
    uint8_t command;
    uint8_t status;
    uint16_t path_length;
    uint32_t entry;
    uint32_t totalentries;
    uint32_t flags;
    uint64_t modification_time;
    uint32_t file_size;
  } __attribute__((packed));

  constexpr uint16_t transferHandle = 2;
  // FSService::maxpathlen, including the byte reserved for the null terminator.
  constexpr size_t pathCapacity = 256;

  void Append16(std::vector<uint8_t>& bytes, uint16_t value) {
    const auto offset = bytes.size();
    bytes.resize(offset + sizeof(value));
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
  }

  void Append32(std::vector<uint8_t>& bytes, uint32_t value) {
    const auto offset = bytes.size();
    bytes.resize(offset + sizeof(value));
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
  }

  void Append64(std::vector<uint8_t>& bytes, uint64_t value) {
    const auto offset = bytes.size();
    bytes.resize(offset + sizeof(value));
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
  }

  std::vector<uint8_t> ReadRequest(uint32_t chunkoff, uint32_t chunksize, const std::string& path) {
    std::vector<uint8_t> request {0x10, 0x00};
    Append16(request, static_cast<uint16_t>(path.size()));
    Append32(request, chunkoff);
    Append32(request, chunksize);
    request.insert(request.end(), path.begin(), path.end());
    return request;
  }

  std::vector<uint8_t> ReadPacingRequest(uint32_t chunkoff, uint32_t chunksize) {
    std::vector<uint8_t> request {0x12, 0x00, 0x00, 0x00};
    Append32(request, chunkoff);
    Append32(request, chunksize);
    return request;
  }

  std::vector<uint8_t> WriteRequest(uint32_t offset, uint32_t totalSize, const std::string& path) {
    std::vector<uint8_t> request {0x20, 0x00};
    Append16(request, static_cast<uint16_t>(path.size()));
    Append32(request, offset);
    Append64(request, 0);
    Append32(request, totalSize);
    request.insert(request.end(), path.begin(), path.end());
    return request;
  }

  std::vector<uint8_t> WriteDataRequest(uint32_t offset, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> request {0x22, 0x00, 0x00, 0x00};
    Append32(request, offset);
    Append32(request, static_cast<uint32_t>(data.size()));
    request.insert(request.end(), data.begin(), data.end());
    return request;
  }

  std::vector<uint8_t> ListDirRequest(const char* path) {
    std::vector<uint8_t> request {0x50, 0x00};
    Append16(request, static_cast<uint16_t>(std::strlen(path)));
    request.insert(request.end(), path, path + std::strlen(path));
    return request;
  }

  void Dispatch(FSService& service, const std::vector<uint8_t>& request) {
    bleTestState.notifications.clear();
    bleTestState.notificationHandles.clear();
    bleTestState.notifyCalls = 0;
    auto* requestMbuf = ble_hs_mbuf_from_flat(request.data(), static_cast<uint16_t>(request.size()));
    ble_gatt_access_ctxt context {requestMbuf};
    service.OnFSServiceRequested(1, transferHandle, &context);
    delete requestMbuf;
  }

  const std::vector<uint8_t>& LastNotification() {
    assert(!bleTestState.notifications.empty());
    return bleTestState.notifications.back();
  }

  ReadResponseHeader ReadLastReadResponse() {
    assert(LastNotification().size() >= sizeof(ReadResponseHeader));
    ReadResponseHeader response {};
    std::memcpy(&response, LastNotification().data(), sizeof(response));
    return response;
  }

  WriteResponseHeader ReadLastWriteResponse() {
    assert(LastNotification().size() >= sizeof(WriteResponseHeader));
    WriteResponseHeader response {};
    std::memcpy(&response, LastNotification().data(), sizeof(response));
    return response;
  }

  ListDirResponseHeader ReadLastListDirResponse() {
    assert(LastNotification().size() >= sizeof(ListDirResponseHeader));
    ListDirResponseHeader response {};
    std::memcpy(&response, LastNotification().data(), sizeof(response));
    return response;
  }

  void ExpectBalancedFileTransfer(const SystemTask& systemTask) {
    assert(systemTask.StartFileTransferMessages() == systemTask.StopFileTransferMessages());
    assert(systemTask.WakeLocksHeld() == 0);
  }

  uint8_t ExpectedStatus(int result) {
    return static_cast<uint8_t>(static_cast<int8_t>(result));
  }

  void Reset(FS& fs) {
    fs = FS {};
    bleTestState.mbufAllocCalls = 0;
  }
}

int main() {
  SystemTask systemTask;
  FS fs;
  FSService service {systemTask, fs};
  service.Init();

  // READ returns the file body and closes the handle exactly once.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(2, 4, "file"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.command == 0x11);
    assert(response.status == 0x01);
    assert(response.chunkoff == 2);
    assert(response.totallen == 100);
    assert(response.chunklen == 4);
    assert(LastNotification().size() == sizeof(ReadResponseHeader) + 4);
    assert(std::memcmp(LastNotification().data() + sizeof(ReadResponseHeader), "cdef", 4) == 0);
    assert(fs.openCalls == 1);
    assert(fs.closeCalls == 1);
    assert(fs.readCalls == 1);
    assert(fs.seekCalls == 1);
    assert(fs.lastSeekPosition == 2);
  }

  // A path one byte short of capacity is accepted for READ and WRITE.
  const std::string longestAcceptedPath(pathCapacity - 1, 'a');
  const std::string exactCapacityPath(pathCapacity, 'a');

  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(0, 4, longestAcceptedPath));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == 0x01);
    assert(fs.statCalls == 1);
    assert(fs.openCalls == 1);
  }

  Reset(fs);
  Dispatch(service, WriteRequest(0, 100, longestAcceptedPath));
  {
    const auto response = ReadLastWriteResponse();
    assert(response.status == 0x01);
    assert(fs.openCalls == 1);
    assert(fs.closeCalls == 1);
  }

  // The exact capacity cannot fit the null terminator: reject without touching the FS,
  // but still balance the file-transfer start/stop lifecycle.
  Reset(fs);
  {
    const auto startsBefore = systemTask.StartFileTransferMessages();
    const auto stopsBefore = systemTask.StopFileTransferMessages();
    Dispatch(service, ReadRequest(0, 4, exactCapacityPath));
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(LFS_ERR_NAMETOOLONG));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(fs.statCalls == 0);
    assert(fs.openCalls == 0);
    assert(fs.closeCalls == 0);
    assert(systemTask.StartFileTransferMessages() == startsBefore + 1);
    assert(systemTask.StopFileTransferMessages() == stopsBefore + 1);
    assert(systemTask.WakeLocksHeld() == 0);
  }

  Reset(fs);
  {
    const auto startsBefore = systemTask.StartFileTransferMessages();
    const auto stopsBefore = systemTask.StopFileTransferMessages();
    Dispatch(service, WriteRequest(100, 1000, exactCapacityPath));
    const auto response = ReadLastWriteResponse();
    assert(response.status == ExpectedStatus(LFS_ERR_NAMETOOLONG));
    assert(response.offset == 100);
    assert(response.freespace == 0);
    assert(fs.openCalls == 0);
    assert(fs.writeCalls == 0);
    assert(fs.closeCalls == 0);
    assert(systemTask.StartFileTransferMessages() == startsBefore + 1);
    assert(systemTask.StopFileTransferMessages() == stopsBefore + 1);
    assert(systemTask.WakeLocksHeld() == 0);
  }

  // A directory is reported as an error and is never opened as a file.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_DIR;
  Dispatch(service, ReadRequest(0, 4, "dir"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(LFS_ERR_ISDIR));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(fs.openCalls == 0);
    assert(fs.closeCalls == 0);
  }

  // A failed Stat whose stale info claims a directory must not enter the success path.
  Reset(fs);
  fs.behavior.statResult = LFS_ERR_NOENT;
  fs.behavior.statInfo.type = LFS_TYPE_DIR;
  fs.behavior.content = "should not be read";
  Dispatch(service, ReadRequest(0, 4, "missing"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(LFS_ERR_NOENT));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(fs.openCalls == 0);
    assert(fs.readCalls == 0);
    assert(fs.closeCalls == 0);
  }

  // A failed FileOpen reports the error without reading or closing.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 10;
  fs.behavior.openResult = -5;
  Dispatch(service, ReadRequest(0, 4, "file"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-5));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(fs.openCalls == 1);
    assert(fs.readCalls == 0);
    assert(fs.closeCalls == 0);
  }

  // A negative FileRead must become an error response, not a huge unsigned chunk length.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  fs.behavior.readResult = -9;
  Dispatch(service, ReadRequest(0, 4, "file"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-9));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(LastNotification().size() == sizeof(ReadResponseHeader));
    assert(fs.openCalls == 1);
    assert(fs.readCalls == 1);
    assert(fs.closeCalls == 1);
  }

  // A negative FileSeek is reported before any read or data copy.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  fs.behavior.seekResult = -10;
  Dispatch(service, ReadRequest(0, 4, "file"));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-10));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(LastNotification().size() == sizeof(ReadResponseHeader));
    assert(fs.openCalls == 1);
    assert(fs.seekCalls == 1);
    assert(fs.readCalls == 0);
    assert(fs.closeCalls == 1);
  }

  // READ_PACING reuses the path and reports a directory without touching a file handle.
  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(0, 4, "file"));
  Dispatch(service, ReadPacingRequest(1, 4));
  {
    const auto response = ReadLastReadResponse();
    assert(response.command == 0x11);
    assert(response.status == 0x01);
    assert(response.chunkoff == 1);
    assert(response.totallen == 100);
    assert(response.chunklen == 4);
    assert(std::memcmp(LastNotification().data() + sizeof(ReadResponseHeader), "bcde", 4) == 0);
    assert(fs.openCalls == 2);
    assert(fs.closeCalls == 2);
    assert(fs.lastSeekPosition == 1);
  }

  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(0, 4, "file"));
  fs.behavior.statInfo.type = LFS_TYPE_DIR;
  const auto closeCallsBeforeDirectory = fs.closeCalls;
  Dispatch(service, ReadPacingRequest(0, 4));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(LFS_ERR_ISDIR));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(fs.closeCalls == closeCallsBeforeDirectory);
  }

  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.openResult = -4;
  Dispatch(service, ReadPacingRequest(0, 4));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-4));
    assert(response.chunklen == 0);
    assert(fs.openCalls == 1);
    assert(fs.closeCalls == 0);
  }

  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(0, 4, "file"));
  fs.behavior.readResult = -9;
  const auto closeCallsBeforePacingReadError = fs.closeCalls;
  Dispatch(service, ReadPacingRequest(0, 4));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-9));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(LastNotification().size() == sizeof(ReadResponseHeader));
    assert(fs.closeCalls == closeCallsBeforePacingReadError + 1);
  }

  Reset(fs);
  fs.behavior.statInfo.type = LFS_TYPE_REG;
  fs.behavior.statInfo.size = 100;
  fs.behavior.content = "abcdef";
  Dispatch(service, ReadRequest(0, 4, "file"));
  fs.behavior.seekResult = -10;
  const auto closeCallsBeforePacingSeekError = fs.closeCalls;
  const auto readCallsBeforePacingSeekError = fs.readCalls;
  Dispatch(service, ReadPacingRequest(0, 4));
  {
    const auto response = ReadLastReadResponse();
    assert(response.status == ExpectedStatus(-10));
    assert(response.chunklen == 0);
    assert(response.totallen == 0);
    assert(LastNotification().size() == sizeof(ReadResponseHeader));
    assert(fs.readCalls == readCallsBeforePacingSeekError);
    assert(fs.closeCalls == closeCallsBeforePacingSeekError + 1);
  }

  // WRITE success has an explicit status, even though the old initializer relied on the open path.
  Reset(fs);
  Dispatch(service, WriteRequest(100, 1000, "file"));
  {
    const auto response = ReadLastWriteResponse();
    assert(response.command == 0x21);
    assert(response.status == 0x01);
    assert(response.offset == 100);
    assert(response.freespace == 900);
    assert(fs.openCalls == 1);
    assert(fs.closeCalls == 1);
  }

  // WRITE failure must not leave the status at zero.
  Reset(fs);
  fs.behavior.openResult = -7;
  Dispatch(service, WriteRequest(100, 1000, "file"));
  {
    const auto response = ReadLastWriteResponse();
    assert(response.status == ExpectedStatus(-7));
    assert(fs.openCalls == 1);
    assert(fs.closeCalls == 0);
  }

  // WRITE_DATA success initialises status to success before doing I/O.
  Reset(fs);
  Dispatch(service, WriteDataRequest(12, {1, 2, 3, 4}));
  {
    const auto response = ReadLastWriteResponse();
    assert(response.status == 0x01);
    assert(response.offset == 12);
    assert(fs.openCalls == 1);
    assert(fs.seekCalls == 1);
    assert(fs.writeCalls == 1);
    assert(fs.closeCalls == 1);
  }

  // WRITE_DATA failure reports the negative open result.
  Reset(fs);
  fs.behavior.openResult = -8;
  Dispatch(service, WriteDataRequest(12, {1, 2, 3, 4}));
  {
    const auto response = ReadLastWriteResponse();
    assert(response.status == ExpectedStatus(-8));
    assert(fs.openCalls == 1);
    assert(fs.writeCalls == 0);
    assert(fs.closeCalls == 0);
  }

  // A failing DirOpen returns an error without closing an unopened directory.
  Reset(fs);
  fs.behavior.dirOpenResult = -15;
  Dispatch(service, ListDirRequest("/"));
  {
    const auto response = ReadLastListDirResponse();
    assert(response.status == ExpectedStatus(-15));
    assert(response.totalentries == 0);
    assert(response.entry == 0);
    assert(fs.dirCloseCalls == 0);
  }

  // A persistent negative DirRead in the first pass must not loop or emit success.
  Reset(fs);
  fs.behavior.dirHasEntry = true;
  fs.behavior.dirReadFailAtCall = 1;
  fs.behavior.dirReadError = -12;
  Dispatch(service, ListDirRequest("/"));
  {
    assert(bleTestState.notifications.size() == 1);
    const auto response = ReadLastListDirResponse();
    assert(response.status == ExpectedStatus(-12));
    assert(response.totalentries == 0);
    assert(response.entry == 0);
    assert(fs.dirCloseCalls == 1);
  }

  // A failed rewind is an error before the second pass starts.
  Reset(fs);
  fs.behavior.dirHasEntry = true;
  fs.behavior.dirRewindResult = -14;
  Dispatch(service, ListDirRequest("/"));
  {
    assert(bleTestState.notifications.size() == 1);
    const auto response = ReadLastListDirResponse();
    assert(response.status == ExpectedStatus(-14));
    assert(response.totalentries == 1);
    assert(response.entry == 0);
    assert(fs.dirCloseCalls == 1);
  }

  // A negative DirRead in the second pass is an error response, not a false successful terminal.
  Reset(fs);
  fs.behavior.dirHasEntry = true;
  fs.behavior.dirReadFailAtCall = 4; // first pass entry+EOF, second pass entry then failure
  fs.behavior.dirReadError = -13;
  Dispatch(service, ListDirRequest("/"));
  {
    assert(bleTestState.notifications.size() == 2);
    const auto response = ReadLastListDirResponse();
    assert(response.status == ExpectedStatus(-13));
    assert(response.totalentries == 1);
    assert(response.entry == 1);
    assert(fs.dirCloseCalls == 1);
  }

  // A failing DirClose is ignored (the release-build assert is gone) and the close is still attempted.
  Reset(fs);
  fs.behavior.dirHasEntry = true;
  fs.behavior.dirEntryName = "entry";
  fs.behavior.dirEntrySize = 7;
  fs.behavior.dirCloseResult = -1;
  Dispatch(service, ListDirRequest("/"));
  {
    const auto response = ReadLastListDirResponse();
    assert(response.command == 0x51);
    assert(response.status == 0x01);
    assert(response.totalentries == 1);
    assert(fs.dirOpenCalls == 1);
    assert(fs.dirCloseCalls == 1);
  }

  ExpectBalancedFileTransfer(systemTask);
  assert(systemTask.StartFileTransferMessages() > 0);

  std::cout << "FSService read, pacing, write, error, path-boundary and directory-error regressions passed\n";
}
