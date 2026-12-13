"""Exercise the Android HUD frame sampler without an Android runtime."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
JNI = """
#define JNIEXPORT
#define JNICALL
typedef void JNIEnv;
typedef void *jclass;
typedef unsigned char jboolean;
typedef int64_t jlong;
"""
HARNESS = r"""
#include <assert.h>
#include "cmake/android/frame_stats.h"

#define set_enabled Java_io_github_kichikuou_xsystem4_DeveloperDebugHud_nativeSetFrameStatsEnabled
#define read_stats Java_io_github_kichikuou_xsystem4_DeveloperDebugHud_nativeGetFramePercentiles

static void expect(uint32_t p95, uint32_t p99)
{
    uint64_t packed = (uint64_t)read_stats(NULL, NULL);
    assert((packed >> 32) == p95 && (uint32_t)packed == p99);
}

static void *present(void *arg)
{
    (void)arg;
    for (int64_t i = 0; i < 5000; i++)
        frame_stats_record(i * 16666667);
    return NULL;
}

int main(void)
{
    assert(!frame_stats_enabled());
    frame_stats_record(0);
    frame_stats_record(10000000);
    expect(0, 0);
    set_enabled(NULL, NULL, 1);
    assert(frame_stats_enabled());
    int64_t now = 0;
    frame_stats_record(now);
    expect(0, 0);

    /* Descending samples distinguish sorted nearest ranks from ring offsets. */
    for (int i = 100; i > 0; i--)
        frame_stats_record(now += i * 1000000);
    expect(95000, 99000);
    expect(95000, 99000);
    for (int i = 0; i < 120; i++)
        frame_stats_record(now += 16666667);
    expect(16667, 16667);

    frame_stats_record(now += 800000000);
    expect(0, 0);
    frame_stats_record(now += 8300000);
    expect(8300, 8300);
    frame_stats_record(0);
    expect(0, 0);
    frame_stats_record(12000000);
    expect(12000, 12000);
    frame_stats_reset();
    expect(0, 0);
    frame_stats_record(13000000);
    expect(0, 0);

    pthread_t renderer;
    assert(pthread_create(&renderer, NULL, present, NULL) == 0);
    for (int i = 0; i < 200; ++i) {
        uint64_t packed = frame_stats_percentiles();
        assert(!packed || packed == (((uint64_t)16667 << 32) | 16667));
        if (!(i % 20))
            frame_stats_reset();
    }
    assert(pthread_join(renderer, NULL) == 0);
    set_enabled(NULL, NULL, 0);
    assert(!frame_stats_enabled());
    expect(0, 0);
    return 0;
}
"""


class AndroidFrameStatsTests(unittest.TestCase):
    def test_c_and_cpp_frame_samples(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "jni.h").write_text(JNI, encoding="utf-8")
            for compiler, suffix, dialect in [
                (os.getenv("CC", "cc"), "c", "c11"),
                (os.getenv("CXX", "c++"), "cpp", "c++11"),
            ]:
                with self.subTest(compiler=compiler):
                    source = root / ("frames." + suffix)
                    source.write_text(HARNESS, encoding="utf-8")
                    exe = root / "frames"
                    subprocess.run([
                        compiler, "-std=" + dialect, "-Wall", "-Wextra", "-Werror",
                        "-D__ANDROID__", "-pthread", "-I", tmp, "-I", str(ROOT),
                        str(source), "-o", str(exe),
                    ], check=True)
                    subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
