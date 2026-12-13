#pragma once
#include <cstdint>
#include <vector>

#include "components/heartrate/HrStudyRecord.h"

namespace Pinetime::Controllers {
  class ElixirHrStudyService {
  public:
    std::vector<HrStudyRecord> records;
    bool sessionActive = false;
    bool captureComplete = false;
    bool acknowledged = false;
    uint32_t pendingSequence = 0;
    bool hasPendingAcknowledgement = false;

    void SetSessionActive(bool active) {
      sessionActive = active;
    }

    void SetCaptureComplete(bool complete) {
      captureComplete = complete;
    }

    bool TryIndicate(const HrStudyRecord& record) {
      records.push_back(record);
      pendingSequence = record.sequence;
      hasPendingAcknowledgement = true;
      return true;
    }

    bool ConsumeAcknowledgement(uint32_t& sequence) {
      if (!hasPendingAcknowledgement) {
        return false;
      }
      sequence = pendingSequence;
      hasPendingAcknowledgement = false;
      return true;
    }

    void CompleteAcknowledgement(bool accepted) {
      acknowledged = accepted;
    }
  };
}
