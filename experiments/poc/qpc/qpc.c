#include <windows.h>
#include <stdio.h>
#include <intrin.h>
int main(void) {
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f);
    SetThreadAffinityMask(GetCurrentThread(), 1ull << 12);
    Sleep(50);
    const int n = 20000000;
    unsigned long long t0 = __rdtsc();
    long long sum = 0;
    for (int i = 0; i < n; ++i) { QueryPerformanceCounter(&a); QueryPerformanceCounter(&b); sum += b.QuadPart - a.QuadPart; }
    unsigned long long t1 = __rdtsc();
    printf("qpc freq=%lld per_call_tsc=%.1f pair_tsc=%.1f mean_pair_reading_ns=%.1f\n", f.QuadPart, (double)(t1 - t0) / (2.0 * n), (double)(t1 - t0) / n, (double)sum * 1e9 / f.QuadPart / n);
    return 0;
}
