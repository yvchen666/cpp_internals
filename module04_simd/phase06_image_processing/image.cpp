#include <gtest/gtest.h>
#include <immintrin.h>
#include <vector>
#include <chrono>
#include <cstdint>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

// RGB → Grayscale: Y = 0.299*R + 0.587*G + 0.114*B
// Input: interleaved RGB bytes [R0,G0,B0,R1,G1,B1,...]
// Output: grayscale bytes [Y0,Y1,...]

void rgb_to_gray_scalar(const uint8_t* rgb, uint8_t* gray, int n_pixels) {
    for (int i = 0; i < n_pixels; i++) {
        int r = rgb[i*3+0], g = rgb[i*3+1], b = rgb[i*3+2];
        gray[i] = (uint8_t)(r*77/256 + g*150/256 + b*29/256);
        // 77/256 ≈ 0.301, 150/256 ≈ 0.586, 29/256 ≈ 0.113
    }
}

// SSE2 version: process 4 pixels at once using integer arithmetic
void rgb_to_gray_sse2(const uint8_t* rgb, uint8_t* gray, int n_pixels) {
    // Weights as 16-bit fixed point (Q8 format: multiply by 256)
    __m128i wr = _mm_set1_epi16(77);   // 0.301 * 256
    __m128i wg = _mm_set1_epi16(150);  // 0.586 * 256
    __m128i wb = _mm_set1_epi16(29);   // 0.113 * 256

    int i = 0;
    for (; i + 4 <= n_pixels; i += 4) {
        // Load 4 pixels (12 bytes): R0 G0 B0 R1 G1 B1 R2 G2 B2 R3 G3 B3
        // We'll process each channel separately
        uint8_t r[4], g[4], b[4];
        for (int j = 0; j < 4; j++) {
            r[j] = rgb[(i+j)*3+0];
            g[j] = rgb[(i+j)*3+1];
            b[j] = rgb[(i+j)*3+2];
        }
        // Load into SSE registers as 16-bit to avoid overflow
        __m128i vr = _mm_set_epi16(0,0,0,0, r[3],r[2],r[1],r[0]);
        __m128i vg = _mm_set_epi16(0,0,0,0, g[3],g[2],g[1],g[0]);
        __m128i vb = _mm_set_epi16(0,0,0,0, b[3],b[2],b[1],b[0]);

        // Y = (r*77 + g*150 + b*29) >> 8
        __m128i y = _mm_add_epi16(
            _mm_add_epi16(_mm_mullo_epi16(vr, wr), _mm_mullo_epi16(vg, wg)),
            _mm_mullo_epi16(vb, wb));
        y = _mm_srli_epi16(y, 8);  // >> 8

        // Pack 16-bit to 8-bit
        __m128i packed = _mm_packus_epi16(y, _mm_setzero_si128());
        // Store 4 bytes
        uint32_t result = (uint32_t)_mm_cvtsi128_si32(packed);
        for (int j = 0; j < 4; j++)
            gray[i+j] = (result >> (j*8)) & 0xFF;
    }
    // Handle remaining pixels
    for (; i < n_pixels; i++) {
        int r = rgb[i*3+0], g = rgb[i*3+1], b = rgb[i*3+2];
        gray[i] = (uint8_t)(r*77/256 + g*150/256 + b*29/256);
    }
}

TEST(Image, Correctness) {
    int n = 100;
    std::vector<uint8_t> rgb(n*3), gray1(n), gray2(n);
    for (int i = 0; i < n*3; i++) rgb[i] = (uint8_t)(i % 256);

    rgb_to_gray_scalar(rgb.data(), gray1.data(), n);
    rgb_to_gray_sse2(rgb.data(), gray2.data(), n);

    for (int i = 0; i < n; i++)
        EXPECT_NEAR(gray1[i], gray2[i], 2) << "at pixel " << i;
}

TEST(Image, Benchmark) {
    int n = 1920 * 1080;  // Full HD
    std::vector<uint8_t> rgb(n*3, 128), gray(n);

    auto t0 = Clock::now();
    for (int r = 0; r < 100; r++) rgb_to_gray_scalar(rgb.data(), gray.data(), n);
    double scalar_ms = ms(Clock::now()-t0).count() / 100;

    auto t1 = Clock::now();
    for (int r = 0; r < 100; r++) rgb_to_gray_sse2(rgb.data(), gray.data(), n);
    double sse2_ms = ms(Clock::now()-t1).count() / 100;

    printf("\nRGB→Gray 1080p: scalar=%.2f ms, SSE2=%.2f ms, speedup=%.1fx\n",
           scalar_ms, sse2_ms, scalar_ms/sse2_ms);
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
