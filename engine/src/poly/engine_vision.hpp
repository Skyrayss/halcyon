// engine_vision.hpp - the vision tower inside the engine (D1/D2, basalt's vis_attach/vis_detach idea).
//
// The tower's weights stay pinned in host RAM; attach() puts them in VRAM (the expert cache gives the room
// back through Engine::resize_cache, as the sidecar did with the VRAM command) and detach() frees the device
// copy.  Because the tower runs on the engine's own CUDA context there is no second context's ~290 MiB.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace strata::poly {

class EngineVision {
public:
    EngineVision();
    ~EngineVision();
    EngineVision(const EngineVision&) = delete;
    EngineVision& operator=(const EngineVision&) = delete;

    /// Load the mmproj file: geometry, the weights pinned in host RAM.  `max_tokens` is the image token cap.
    bool load(const std::string& mmproj_path, int min_tokens, int max_tokens, std::string& err);
    bool loaded() const;
    /// The device bytes the tower needs while encoding (weights + work buffers for `tokens`).
    size_t need_bytes(int tokens) const;
    /// Put the weights and work buffers in VRAM (the caller has already made room); false + err.
    bool attach(int tokens, std::string& err);
    /// Free the device copy; the pinned weights and the CUDA context stay.
    void detach();
    bool attached() const;
    /// Encode one picture file to float rows (out_dim per token, nx*ny tokens); false + err.
    bool encode_file(const std::string& path, int min_tokens, int max_tokens, std::vector<float>& rows, int& nx, int& ny,
                     std::string& err);
    int out_dim() const;
    int patch() const;
    int merge() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace strata::poly
