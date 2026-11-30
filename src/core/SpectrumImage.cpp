#include "SpectrumImage.h"
#include <omp.h>
#include <algorithm>

size_t EdsStreams::bytes() const {
    size_t b = 0;
    for (auto& d : data) b += d.size() * sizeof(uint16_t);
    return b;
}

namespace SI {

// Iterate over every (stream, frame) pair in parallel. `fn(tid, value, pixel)` is
// called for each X-ray event.
template <typename Fn>
static void scan(const EdsStreams& s, int f0, int f1, Fn&& fn) {
    const size_t npx = size_t(s.width) * s.height;
    f0 = std::clamp(f0, 0, std::max(0, s.frames - 1));
    f1 = std::clamp(f1, f0, std::max(0, s.frames - 1));
    std::vector<std::pair<int, int>> tasks;
    for (int k = 0; k < int(s.data.size()); ++k)
        for (int f = f0; f <= f1 && f < int(s.frameStart[k].size()); ++f) tasks.push_back({k, f});
#pragma omp parallel for schedule(dynamic, 1)
    for (int t = 0; t < int(tasks.size()); ++t) {
        auto [k, f] = tasks[t];
        const auto& d = s.data[k];
        const auto& fs = s.frameStart[k];
        size_t a = size_t(fs[f]);
        size_t b = f + 1 < int(fs.size()) ? size_t(fs[f + 1]) : d.size();
        b = std::min(b, d.size());
        size_t pix = 0;
        const int tid = omp_get_thread_num();
        for (size_t i = a; i < b; ++i) {
            uint16_t v = d[i];
            if (v == 65535) {
                if (++pix >= npx) break;
            } else {
                fn(tid, v, pix);
            }
        }
    }
}

std::vector<double> spectrum(const EdsStreams& s, int f0, int f1, const QRect& roi) {
    const int nt = omp_get_max_threads();
    std::vector<std::vector<uint64_t>> loc(nt, std::vector<uint64_t>(s.channels, 0));
    const bool all = roi.isNull();
    const int W = s.width, x0 = roi.left(), x1 = roi.right(), y0 = roi.top(), y1 = roi.bottom();
    scan(s, f0, f1, [&](int tid, uint16_t v, size_t pix) {
        if (v >= s.channels) return;
        if (!all) {
            int x = int(pix % W), y = int(pix / W);
            if (x < x0 || x > x1 || y < y0 || y > y1) return;
        }
        ++loc[tid][v];
    });
    std::vector<double> out(s.channels, 0.0);
    for (auto& l : loc)
        for (int c = 0; c < s.channels; ++c) out[c] += double(l[c]);
    return out;
}

std::vector<std::vector<float>> maps(const EdsStreams& s, const std::vector<int8_t>& lut, int nMaps, int f0, int f1) {
    const size_t npx = size_t(s.width) * s.height;
    const int nt = omp_get_max_threads();
    // thread-local uint32 accumulators [thread][map * npx + pix]
    std::vector<std::vector<uint32_t>> loc(nt);
    for (auto& l : loc) l.assign(size_t(nMaps) * npx, 0);
    scan(s, f0, f1, [&](int tid, uint16_t v, size_t pix) {
        if (v >= lut.size()) return;
        int m = lut[v];
        if (m >= 0) ++loc[tid][size_t(m) * npx + pix];
    });
    std::vector<std::vector<float>> out(nMaps, std::vector<float>(npx, 0.f));
#pragma omp parallel for
    for (long long i = 0; i < (long long)(npx * nMaps); ++i) {
        uint64_t acc = 0;
        for (int t = 0; t < nt; ++t) acc += loc[t][i];
        out[i / npx][i % npx] = float(acc);
    }
    return out;
}

std::vector<float> totalCounts(const EdsStreams& s, int f0, int f1) {
    std::vector<int8_t> lut(s.channels, 0);
    return maps(s, lut, 1, f0, f1)[0];
}

}  // namespace SI
