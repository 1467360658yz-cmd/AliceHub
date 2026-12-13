package io.github.kichikuou.xsystem4;

import static org.junit.Assert.*;
import java.util.Arrays;
import org.junit.Test;

public class RenderTestResultTest {
    private RenderTestResult result(int... intervalsUs) {
        return RenderTestResult.fromSamples(720, 96, 120, 64, 8, 90f, intervalsUs);
    }

    @Test public void measuresPresentedFramesIndependentOfRequestedFpsAndRefresh() {
        int[] intervals = new int[151];
        Arrays.fill(intervals, 0, 100, 10000);
        Arrays.fill(intervals, 100, 150, 20000);
        intervals[150] = 10000; // partial final second should not become the minimum
        RenderTestResult result = result(intervals);
        assertEquals(151 / 2.01, result.getAverageFps(), 0.0001);
        assertEquals(50, result.getMinFps(), 0.0);
        assertEquals(20, result.getP95Ms(), 0.0);
        assertEquals(10, result.getFrameTimesMs()[150], 0.0);
    }

    @Test public void keepsStallsAndUsesNearestRankWithoutSortingTheGraph() {
        int[] intervals = new int[100];
        Arrays.fill(intervals, 10000);
        intervals[0] = 2100000;
        intervals[1] = 40000;
        RenderTestResult result = result(intervals);
        assertEquals(0, result.getMinFps(), 0.0);
        assertEquals(10, result.getP95Ms(), 0.0);
        assertEquals(40, result.getP99Ms(), 0.0);
        assertEquals(2100, result.getFrameTimesMs()[0], 0.0);
    }

    @Test public void rejectsInvalidOrIncompleteMeasurements() {
        assertNull(result());
        assertNull(result(16667, 16667));
        assertNull(result(1000000, 0));
        assertNull(result(1000000, -1));
    }
}
