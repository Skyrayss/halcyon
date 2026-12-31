// engine_vision.cpp - the in-engine vision tower (see engine_vision.hpp).
#include "engine_vision.hpp"
#include <chrono>

#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
#include "vit_gpu.h"
#include "vit_geometry.h"
#include "image_prep.h"
#include "gguf_lite.h"
#include <cstdio>
#endif

namespace strata::poly {

struct EngineVision::Impl {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    strata_vit::Gguf gg;
    strata_vit::VitGeometry geo;
    strata_vit::VitGpu gpu;
    bool have = false;
    int min_tokens = 8;
    int max_tokens = 1024;
#endif
};

EngineVision::EngineVision() : impl_(new Impl) {}
EngineVision::~EngineVision() = default;

bool EngineVision::loaded() const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    return impl_->have;
#else
    return false;
#endif
}

bool EngineVision::load(const std::string& mmproj_path, int min_tokens, int max_tokens, std::string& err) {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    if (!impl_->gg.open(mmproj_path, err)) return false;
    if (!strata_vit::vit_geometry_from_gguf(impl_->gg, impl_->geo, err)) return false;
    std::string why;
    if (!strata_vit::vit_geometry_supported(impl_->geo, why)) {
        err = "this vision tower is not supported by the GPU reader: " + why;
        return false;
    }
    const int max_patches = std::max(1, max_tokens) * impl_->geo.merge * impl_->geo.merge;
    // load() with the device copy deferred (STRATA_VIT_LOAD_LAZY): the engine's expert cache fills the card at
    // load time, so the weights are mapped by attach() when a picture needs them.
    const char* prev = std::getenv("STRATA_VIT_LOAD_LAZY");
    const std::string prev_s = prev ? prev : "";
    setenv("STRATA_VIT_LOAD_LAZY", "1", 1);
    const bool loaded = impl_->gpu.load(impl_->gg, impl_->geo, 0, max_patches, err);
    if (prev_s.empty()) unsetenv("STRATA_VIT_LOAD_LAZY"); else setenv("STRATA_VIT_LOAD_LAZY", prev_s.c_str(), 1);
    if (!loaded) return false;
    impl_->min_tokens = min_tokens;
    impl_->max_tokens = max_tokens;
    impl_->have = true;
    return true;
#else
    (void) mmproj_path; (void) min_tokens; (void) max_tokens;
    err = "this build has no in-engine CUDA vision tower";
    return false;
#endif
}

size_t EngineVision::need_bytes(int tokens) const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    (void) tokens;
    if (!impl_->have) return 0;
    return impl_->gpu.arena_bytes();
#else
    (void) tokens;
    return 0;
#endif
}

bool EngineVision::attach(int tokens, std::string& err) {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    (void) tokens;
    if (!impl_->have) { err = "the vision tower is not loaded"; return false; }
    if (impl_->gpu.is_attached()) return true;
    return impl_->gpu.attach(err);
#else
    (void) tokens; err = "this build has no in-engine CUDA vision tower";
    return false;
#endif
}

void EngineVision::detach() {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    if (impl_->have && impl_->gpu.is_attached()) {
        std::string e;
        (void) impl_->gpu.detach(e);
    }
#endif
}

bool EngineVision::attached() const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    return impl_->have && impl_->gpu.is_attached();
#else
    return false;
#endif
}

bool EngineVision::encode_file(const std::string& path, int min_tokens, int max_tokens, std::vector<float>& rows, int& nx,
                               int& ny, std::string& err) {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    if (!impl_->have) { err = "the vision tower is not loaded"; return false; }
    strata_vit::ImageU8 img;
    if (!strata_vit::image_load_file(path, img, err)) return false;
    strata_vit::PreparedImage prep;
    const int mn = min_tokens > 0 ? min_tokens : impl_->min_tokens;
    const int mx = max_tokens > 0 ? max_tokens : impl_->max_tokens;
    if (!strata_vit::prepare_image(img, impl_->geo, mn, mx, prep, err)) return false;
    const auto t1 = std::chrono::steady_clock::now();
    if (!impl_->gpu.is_attached()) {
        if (!impl_->gpu.attach(err)) return false;
    }
    const auto t2 = std::chrono::steady_clock::now();
    if (!impl_->gpu.encode(prep, rows, nx, ny, err)) return false;
    const auto t3 = std::chrono::steady_clock::now();
    if (std::getenv("STRATA_VISION_TIMING"))
        std::fprintf(stderr, "vision timing: attach=%.0f ms encode=%.0f ms (patches nx=%d ny=%d)\n",
                     std::chrono::duration<double, std::milli>(t2 - t1).count(),
                     std::chrono::duration<double, std::milli>(t3 - t2).count(), nx, ny);
    return true;
#else
    (void) path; (void) min_tokens; (void) max_tokens; (void) rows; (void) nx; (void) ny;
    err = "this build has no in-engine CUDA vision tower";
    return false;
#endif
}

int EngineVision::out_dim() const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    return impl_->have ? impl_->geo.out_dim : 0;
#else
    return 0;
#endif
}
int EngineVision::patch() const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    return impl_->have ? impl_->geo.patch : 0;
#else
    return 0;
#endif
}
int EngineVision::merge() const {
#if defined(STRATA_VIT_GPU) && defined(STRATA_VIT_CUDA)
    return impl_->have ? impl_->geo.merge : 0;
#else
    return 0;
#endif
}

}  // namespace strata::poly
