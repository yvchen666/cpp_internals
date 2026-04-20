#include <iostream>
#include <vector>
#include <chrono>
#include <cmath>
#include <cassert>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

static const int N = 1000000;  // 1M particles

// ============================================================
// AoS: Array of Structs
// Each particle is a single struct; all fields are interleaved.
// Bad for workloads that only touch a subset of fields.
// ============================================================
struct ParticleAoS {
    float x, y, z;      // position (used in update_position)
    float vx, vy, vz;   // velocity (used in update_position)
    float mass;          // NOT used in update_position
    float charge;        // NOT used in update_position
    // Total: 32 bytes = 2 particles per cache line (64 bytes)
    // When updating position: 6/8 fields used -> 75% cache efficiency
};

void update_position_aos(std::vector<ParticleAoS>& particles, float dt) {
    for (auto& p : particles) {
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.z += p.vz * dt;
        // mass and charge are loaded into cache but not used!
    }
}

// ============================================================
// SoA: Struct of Arrays
// Each field has its own contiguous array.
// Best for workloads that process the same field for all particles.
// ============================================================
struct ParticlesSoA {
    std::vector<float> x, y, z;    // positions
    std::vector<float> vx, vy, vz; // velocities
    std::vector<float> mass;
    std::vector<float> charge;

    explicit ParticlesSoA(int n)
        : x(n), y(n), z(n), vx(n), vy(n), vz(n), mass(n), charge(n) {}
};

void update_position_soa(ParticlesSoA& p, int n, float dt) {
    // Each array is fully contiguous — hardware prefetcher is happy
    // Cache lines contain ONLY the data we need
    for (int i = 0; i < n; i++) p.x[i] += p.vx[i] * dt;
    for (int i = 0; i < n; i++) p.y[i] += p.vy[i] * dt;
    for (int i = 0; i < n; i++) p.z[i] += p.vz[i] * dt;
}

template<typename F>
double bench_ms(F func, int reps = 5) {
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        auto t0 = Clock::now();
        func();
        auto t1 = Clock::now();
        best = std::min(best, ms(t1-t0).count());
    }
    return best;
}

int main() {
    std::cout << "=== Particle System Benchmark (N=" << N << ") ===" << std::endl;
    std::cout << "AoS struct size: " << sizeof(ParticleAoS) << " bytes" << std::endl;
    std::cout << std::endl;

    // Initialize AoS
    std::vector<ParticleAoS> aos(N);
    for (int i = 0; i < N; i++) {
        aos[i] = {(float)i, (float)i, (float)i,
                  1.0f, 2.0f, 3.0f,
                  1.5f, 0.1f};
    }

    // Initialize SoA
    ParticlesSoA soa(N);
    for (int i = 0; i < N; i++) {
        soa.x[i] = soa.y[i] = soa.z[i] = (float)i;
        soa.vx[i] = 1.0f; soa.vy[i] = 2.0f; soa.vz[i] = 3.0f;
        soa.mass[i] = 1.5f; soa.charge[i] = 0.1f;
    }

    const float dt = 0.01f;

    double t_aos = bench_ms([&]{ update_position_aos(aos, dt); });
    double t_soa = bench_ms([&]{ update_position_soa(soa, N, dt); });

    printf("AoS update_position: %8.3f ms\n", t_aos);
    printf("SoA update_position: %8.3f ms\n", t_soa);
    printf("Speedup: %.2fx\n\n", t_aos / t_soa);

    std::cout << "Explanation:" << std::endl;
    std::cout << "  AoS: loading 32 bytes/particle, only 24 bytes used (75% efficiency)" << std::endl;
    std::cout << "  SoA: loading exactly what's needed (100% efficiency)" << std::endl;
    std::cout << "  SoA arrays also enable auto-vectorization by the compiler." << std::endl;

    return 0;
}
