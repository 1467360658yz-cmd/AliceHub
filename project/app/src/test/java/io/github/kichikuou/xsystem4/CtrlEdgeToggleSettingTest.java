package io.github.kichikuou.xsystem4;

import android.content.Context;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class CtrlEdgeToggleSettingTest {
    private Context context;
    private File configFile;

    @Before
    public void setUp() {
        context = RuntimeEnvironment.getApplication();
        configFile = new File(context.getFilesDir(), "modifier_config.json");
        if (configFile.exists()) {
            assertTrue(configFile.delete());
        }
        GameModifierBridge.INSTANCE.clearActiveUiScaleGameKey();
    }

    @After
    public void tearDown() {
        GameModifierBridge.INSTANCE.clearActiveUiScaleGameKey();
        if (configFile != null && configFile.exists()) {
            configFile.delete();
        }
    }

    @Test
    public void ctrlEdgeToggleDefaultsToEnabledAndPersistsToJson() throws Exception {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        assertTrue(bridge.isCtrlEdgeToggleEnabled(context));
        int seqBefore = bridge.getConfigSeq(context);

        bridge.setCtrlEdgeToggleEnabled(context, false);
        assertFalse(bridge.isCtrlEdgeToggleEnabled(context));
        assertTrue("Expected config_seq to increment", bridge.getConfigSeq(context) > seqBefore);

        JSONObject disk = new JSONObject(new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8));
        assertFalse(disk.getBoolean("ctrl_edge_toggle_enabled"));

        bridge.setCtrlEdgeToggleEnabled(context, true);
        assertTrue(bridge.isCtrlEdgeToggleEnabled(context));
    }
}
