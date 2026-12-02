// Minimal PCIe P2P probe for a two-GPU host.
//
// Build:
//   nvcc -O2 -o p2p_test p2p_test.cu
// Run:
//   ./p2p_test
//
// A successful CMP 90HX result with the optional modprobe snippet is:
//   peer 0->1 can=1
//   peer 1->0 can=1
//   P2P 0->1: ~0.85 GB/s
//
// That bandwidth is not a bug: on the tested CMP 90HX pair the cards are
// PCIe Gen2 x4 and one card is behind the chipset, so cudaMemcpyPeer is about
// as fast as a host bounce on this topology.

#include <cuda_runtime.h>
#include <cstdio>

#define CK(x)                                                                  \
    do {                                                                       \
        cudaError_t e = (x);                                                   \
        if (e != cudaSuccess) {                                                \
            std::printf("ERR %s at %s:%d\n", cudaGetErrorString(e), __FILE__,  \
                        __LINE__);                                             \
            return 1;                                                          \
        }                                                                      \
    } while (0)

int main() {
    int n = 0;
    CK(cudaGetDeviceCount(&n));
    std::printf("devices=%d\n", n);
    for (int i = 0; i < n; i++) {
        cudaDeviceProp p;
        CK(cudaGetDeviceProperties(&p, i));
        std::printf("dev%d %s cc=%d.%d mem=%.1fGB\n", i, p.name, p.major,
                    p.minor, p.totalGlobalMem / 1e9);
    }
    if (n < 2)
        return 0;

    for (int a = 0; a < 2; a++) {
        for (int b = 0; b < 2; b++) {
            if (a == b)
                continue;
            int can = 0;
            CK(cudaDeviceCanAccessPeer(&can, a, b));
            std::printf("peer %d->%d can=%d\n", a, b, can);
            if (can) {
                CK(cudaSetDevice(a));
                cudaError_t e = cudaDeviceEnablePeerAccess(b, 0);
                if (e != cudaSuccess && e != cudaErrorPeerAccessAlreadyEnabled)
                    std::printf("enable %d->%d: %s\n", a, b,
                                cudaGetErrorString(e));
            }
        }
    }

    const size_t bytes = 256ull << 20;
    void *p0 = nullptr;
    void *p1 = nullptr;
    CK(cudaSetDevice(0));
    CK(cudaMalloc(&p0, bytes));
    CK(cudaMemset(p0, 1, bytes));
    CK(cudaSetDevice(1));
    CK(cudaMalloc(&p1, bytes));
    CK(cudaMemset(p1, 2, bytes));

    // Warm-up, then measure 10 peer copies.
    CK(cudaMemcpyPeer(p1, 1, p0, 0, bytes));
    CK(cudaDeviceSynchronize());

    cudaEvent_t start, stop;
    CK(cudaEventCreate(&start));
    CK(cudaEventCreate(&stop));
    const int iters = 10;
    CK(cudaEventRecord(start));
    for (int i = 0; i < iters; i++)
        CK(cudaMemcpyPeer(p1, 1, p0, 0, bytes));
    CK(cudaEventRecord(stop));
    CK(cudaEventSynchronize(stop));

    float ms = 0;
    CK(cudaEventElapsedTime(&ms, start, stop));
    const double gbps = (double)bytes * iters / (ms / 1000.0) / 1e9;
    std::printf("P2P 0->1: %.2f GB/s (%.2f ms total, %d iters)\n", gbps, ms,
                iters);

    cudaFree(p0);
    cudaFree(p1);
    return 0;
}
