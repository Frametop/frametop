// UmeTrack / Meta DPE backend factory and Frametop integration helpers.
#pragma once

#include <array>
#include <memory>
#include <string>

#include "backends/backend.h"
#include "backends/umetrack/crop_encoder.h"

namespace fht {

class UmeTrackBackendHandle {
public:
    virtual ~UmeTrackBackendHandle() = default;
    virtual Backend& backend() = 0;
    virtual void release_npu() = 0;
    virtual std::string status_summary() const = 0;
    // Persisted hand size + 5-digit ratios (thumb, index, middle, ring, little).
    virtual void seed_profile(float scale, const std::array<float, 5>& digits, bool shape_applied) = 0;
    virtual bool read_profile(float& scale, std::array<float, 5>& digits, bool& shape_applied) const = 0;
};

// Creates the UmeTrack / Meta DPE backend. `npu_dir` (empty = CPU only) enables Phase 2
// Hexagon NPU encoder offload via NpuCropEncoder with automatic CPU fallback.
std::unique_ptr<UmeTrackBackendHandle> make_umetrack_handle(std::string npu_dir = "");

}  // namespace fht
