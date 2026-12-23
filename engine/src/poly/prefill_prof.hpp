#pragma once
// Opt-in prefill phase profiling (STRATA_POLY_PREFILL_PROFILE=1). File-local/header-only, Engine ABI untouched.
#include <cuda_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>
namespace strata::poly {
struct PrefillProfState {
    bool init = false, on = false;
    std::vector<std::pair<int, cudaEvent_t>> evs;
};
inline PrefillProfState& prefill_prof() { static PrefillProfState s; return s; }
inline bool prefill_prof_on() {
    PrefillProfState& p = prefill_prof();
    if (!p.init) { p.init = true; const char* v = std::getenv("STRATA_POLY_PREFILL_PROFILE"); p.on = v && v[0] == '1'; }
    return p.on;
}
inline void prefill_prof_record(void* stream, int tag) {
    if (!prefill_prof_on()) return;
    cudaEvent_t e = nullptr;
    if (cudaEventCreateWithFlags(&e, cudaEventDefault) != cudaSuccess) return;
    if (cudaEventRecord(e, (cudaStream_t) stream) != cudaSuccess) { cudaEventDestroy(e); return; }
    prefill_prof().evs.emplace_back(tag, e);
}
inline void prefill_prof_flush(void* stream) {
    PrefillProfState& p = prefill_prof();
    if (!p.on || p.evs.size() < 2) return;
    cudaStreamSynchronize((cudaStream_t) stream);
    double acc[64] = {0};
    float span = 0.f;
    cudaEventElapsedTime(&span, p.evs.front().second, p.evs.back().second);
    for (size_t i = 1; i < p.evs.size(); ++i) {
        float ms = 0.f;
        if (cudaEventElapsedTime(&ms, p.evs[i - 1].second, p.evs[i].second) == cudaSuccess) {
            int t = p.evs[i].first;
            if (t >= 0 && t < 64) acc[t] += ms;
        }
    }
    std::fprintf(stderr,
        "strata-poly: PREFILL_PROFILE head=%.1f moe=%.1f tail=%.1f | ple=%.1f gr=%.1f attn=%.1f gr2=%.1f | "
        "gdn_proj=%.1f gdn_split=%.1f gdn_conv=%.1f gdn_rec=%.1f gdn_wo=%.1f | "
        "qsa_idx=%.1f qsa_wq=%.1f qsa_store=%.1f qsa_core=%.1f qsa_wo=%.1f | "
        "qsa_gather=%.1f qsa_att=%.1f | moe_router=%.1f moe_shared=%.1f moe_card=%.1f moe_sum=%.1f moe_pre=%.1f | gap=%.1f span=%.1f events=%zu\n"
        "strata-poly: PREFILL_PROFILE2 q0_54=%.1f cgu=%.1f csw=%.1f cdn=%.1f rdwait=%.1f rdgu=%.1f rdsw=%.1f rddn=%.1f rnd_end=%.1f | gr_norm=%.1f gr_down=%.1f gr_silu=%.1f gr_up=%.1f up_deq=%.1f up_tc=%.1f\n",
        acc[1], acc[2], acc[3], acc[10], acc[11], acc[12], acc[13],
        acc[20], acc[21], acc[22], acc[23], acc[24],
        acc[30], acc[31], acc[32], acc[33], acc[34],
        acc[36], acc[37], acc[40], acc[42], acc[43], acc[44], acc[19], acc[0], span, p.evs.size(),
        acc[50], acc[51], acc[52], acc[53], acc[55], acc[56], acc[57], acc[58], acc[54],
        acc[60], acc[61], acc[62], acc[63], acc[45], acc[46]);
    std::fprintf(stderr,
        "strata-poly: PREFILL_PROFILE3 idx_qk=%.1f idx_store=%.1f wq=%.1f | att_wk=%.1f att_norm=%.1f att_d2h=%.1f att_store=%.1f att_rd=%.1f | gdn_rec=%.1f gdn_wo=%.1f | qsa_score=%.1f\n",
        acc[5], acc[6], acc[7], acc[14], acc[15], acc[16], acc[17], acc[26], acc[27], acc[28], acc[38]);
    for (auto& kv : p.evs) cudaEventDestroy(kv.second);
    p.evs.clear();
}
}  // namespace strata::poly
