package io.github.kichikuou.xsystem4;

import android.content.Intent;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import java.io.StringWriter;
import java.util.Arrays;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class RenderBenchmarkTest {
    static Intent fixture() {
        int[] trace = new int[5000 * 7];
        for (int frame = 0; frame < 5000; frame++) {
            int i = frame * 7;
            trace[i] = frame / 1000;
            trace[i + 1] = 10000;
            trace[i + 2] = 1250;
            trace[i + 3] = 900;
            trace[i + 4] = 8700;
            trace[i + 5] = frame % 1000 < 900 ? 3250 : -1;
        }
        DeveloperConfig.Config config = new DeveloperConfig.Config(false, false, false, false,
                false, 0, true, false, false, "auto", "auto", "auto", "rsm", "", 90);
        return RenderBenchmark.pack(1440, 384, config, 123, 45, 120f, 120f, "test gpu", trace);
    }

    @Test public void phaseTimesAndJsonKeepSamplesAndMissingCountersDistinct() throws Exception {
        Intent data = fixture();
        int[] trace = data.getIntArrayExtra("trace");
        trace[5] = -1;
        trace[6] = 1;
        trace[3] = -1;
        RenderBenchmark report = RenderBenchmark.fromIntent(data);
        assertNotNull(report);
        assertEquals(5, report.getPhases().size());
        RenderBenchmark.Phase base = report.getPhases().get(0);
        assertEquals(899, base.getGpuSamples());
        assertNull(base.getGpuP95());
        assertNull(base.getCpuP95());
        assertEquals(1, base.getRetries());
        RenderBenchmark.Phase draw = report.getPhases().get(1);
        assertEquals(3.25, draw.getGpuP95(), 1e-5);
        assertEquals(0.90, draw.getCpuP95(), 1e-5);
        assertEquals(1.25, draw.getDrawP95(), 1e-5);
        assertEquals(8.7, draw.getSwapP95(), 1e-5);
        StringWriter out = new StringWriter();
        report.writeJson(out);
        JSONObject json = new JSONObject(out.toString());
        JSONArray phases = json.getJSONArray("phases");
        assertEquals(5, phases.length());
        assertEquals(3072, phases.getJSONObject(1).getInt("sprites"));
        assertEquals(24, phases.getJSONObject(2).getInt("extraFullscreenLayers"));
        assertEquals(4194304, phases.getJSONObject(3).getInt("uploadBytesPerFrame"));
        assertEquals(1000, phases.getJSONObject(4).getJSONArray("samples").length());
        assertTrue(phases.getJSONObject(0).isNull("sceneGpuP95Ms"));
        JSONArray first = phases.getJSONObject(0).getJSONArray("samples").getJSONArray(0);
        assertTrue(first.isNull(2));
        assertTrue(first.isNull(4));
        assertEquals(1, first.getInt(5));
        assertEquals(10000, first.getInt(0));
    }

    @Test public void partialOutOfOrderOrInvalidCapturesAreRejected() {
        Intent data = fixture();
        int[] trace = data.getIntArrayExtra("trace");
        assertNull(RenderBenchmark.fromIntent(new Intent(data).putExtra("trace", Arrays.copyOf(trace, trace.length - 1))));
        assertNull(RenderBenchmark.fromIntent(new Intent(data).putExtra("trace", Arrays.copyOf(trace, trace.length - 7))));
        trace[7000] = 2;
        assertNull(RenderBenchmark.fromIntent(data));
        trace[7000] = 1;
        trace[1] = 0;
        assertNull(RenderBenchmark.fromIntent(data));
        trace[1] = 20000;
        assertNull(RenderBenchmark.fromIntent(data));
    }

    @Test public void refreshOrSettingsChangesPreventMisleadingComparisons() {
        Intent data = fixture();
        RenderBenchmark first = RenderBenchmark.fromIntent(data);
        assertTrue(first.getStableDisplay());
        assertFalse(RenderBenchmark.fromIntent(data.putExtra("minHz", 60f)).getStableDisplay());
        data.putExtra("maxHz", 60f);
        assertNotEquals(first.getComparisonKey(), RenderBenchmark.fromIntent(data).getComparisonKey());
        data.putExtra("minHz", 120f).putExtra("maxHz", 120f).putExtra("options", "vsync=off");
        assertNotEquals(first.getComparisonKey(), RenderBenchmark.fromIntent(data).getComparisonKey());
    }

    @Test public void equalMeanFpsDoesNotConcealLongFrames() {
        Intent data = fixture();
        int[] trace = data.getIntArrayExtra("trace");
        int start = 2000 * 7;
        trace[start + 1] = 55000;
        for (int i = 1; i <= 9; i++) trace[start + i * 7 + 1] = 5000;
        RenderBenchmark report = RenderBenchmark.fromIntent(data);
        RenderTestResult r = report.getPhases().get(2).getResult();
        assertEquals(report.getBaseline().getAverageFps(), r.getAverageFps(), 0.0);
        assertEquals(10.0, r.getP99Ms(), 0.0);
        assertEquals(55.0, r.getMaxMs(), 0.0);
        assertEquals(1, r.getLateFrames());
        assertEquals(1, r.getStalls());
        assertEquals(10000.0 / 145, r.getLow1Fps(), 0.001);
        assertEquals(2, report.getWorstIndex());
    }
}
