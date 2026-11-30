package io.github.kichikuou.xsystem4;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public class TouchControlsGuideTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void writeFile(File file, byte[] bytes) throws Exception {
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(bytes);
        }
    }

    @Test
    public void resolvesEngineFromGameDirectoryAndCatalogId() throws Exception {
        File sys35Dir = tmp.newFolder("KichikuRance");
        writeFile(new File(sys35Dir, "KichikuRanceSA.ALD"), new byte[]{0});
        assertEquals(
                TouchGuideEngine.SYSTEM_35,
                TouchControlsGuide.INSTANCE.resolveEngine(sys35Dir, null, false, false)
        );

        File legacySys3Dir = tmp.newFolder("Ningyo");
        writeFile(new File(legacySys3Dir, "ADISK.DAT"), new byte[]{0});
        writeFile(new File(legacySys3Dir, "ACG.DAT"), new byte[]{0});
        assertEquals(
                TouchGuideEngine.LEGACY_SYSTEM_3,
                TouchControlsGuide.INSTANCE.resolveEngine(legacySys3Dir, null, false, false)
        );

        File sys4Dir = tmp.newFolder("Rance10");
        writeFile(new File(sys4Dir, "Rance10.ain"), new byte[]{0});
        assertEquals(
                TouchGuideEngine.SYSTEM_4,
                TouchControlsGuide.INSTANCE.resolveEngine(sys4Dir, null, false, false)
        );

        assertEquals(
                TouchGuideEngine.SYSTEM_35,
                TouchControlsGuide.INSTANCE.resolveEngine(null, GameCatalog.ID_KICHIKUOU, false, false)
        );
        assertEquals(
                TouchGuideEngine.LEGACY_SYSTEM_3,
                TouchControlsGuide.INSTANCE.resolveEngine(null, GameCatalog.ID_NINGYO, false, false)
        );
        assertEquals(
                TouchGuideEngine.SYSTEM_4,
                TouchControlsGuide.INSTANCE.resolveEngine(null, GameCatalog.ID_RANCE10, false, false)
        );
        assertEquals(
                TouchGuideEngine.SYSTEM_4,
                TouchControlsGuide.INSTANCE.resolveEngine(null, GameCatalog.ID_HARUURARE, false, false)
        );
        assertEquals(
                TouchGuideEngine.SYSTEM_4,
                TouchControlsGuide.INSTANCE.resolveEngine(null, GameCatalog.ID_WAIDONYO, false, false)
        );
        // Installed System 4 directory must override any catalog ID fallback
        assertEquals(
                TouchGuideEngine.SYSTEM_4,
                TouchControlsGuide.INSTANCE.resolveEngine(sys4Dir, GameCatalog.ID_KICHIKUOU, false, false)
        );
    }

    @Test
    public void allEnginesAndLanguagesExposeRightClickAndBasicActionMappings() {
        boolean[][] locales = new boolean[][]{
                {true, false},  // zh
                {false, true},  // ja
                {false, false}  // en
        };
        for (boolean[] loc : locales) {
            boolean isZh = loc[0];
            boolean isJa = loc[1];
            assertFalse(TouchControlsGuide.INSTANCE.dialogTitle(isZh, isJa).trim().isEmpty());
            for (TouchGuideEngine engine : TouchGuideEngine.values()) {
                TouchGuideSection section = TouchControlsGuide.INSTANCE.sectionFor(engine, isZh, isJa);
                assertFalse(section.getTabLabel().trim().isEmpty());
                assertFalse(section.getSubtitle().trim().isEmpty());
                assertFalse(section.getTipTitle().trim().isEmpty());
                assertFalse(section.getTipBody().trim().isEmpty());
                assertTrue(section.getItems().size() >= 4);
                boolean hasEmphasized = false;
                for (TouchControlMapping item : section.getItems()) {
                    assertFalse(item.getGesture().trim().isEmpty());
                    assertFalse(item.getReplaces().trim().isEmpty());
                    assertFalse(item.getDetail().trim().isEmpty());
                    if (item.getEmphasized()) {
                        hasEmphasized = true;
                    }
                }
                assertTrue(hasEmphasized);
            }
        }
    }

    @Test
    public void system35AndSystem4SectionsDocumentExactPlatformGestures() {
        TouchGuideSection sys35Zh = TouchControlsGuide.INSTANCE.sectionFor(TouchGuideEngine.SYSTEM_35, true, false);
        boolean hasTwoFingerRight = false;
        boolean hasBlackEdgeRight = false;
        boolean hasThreeFingerMenu = false;
        for (TouchControlMapping item : sys35Zh.getItems()) {
            if (item.getGesture().contains("双指") && item.getReplaces().contains("右键")) {
                hasTwoFingerRight = true;
            }
            if (item.getGesture().contains("黑边") && item.getReplaces().contains("右键")) {
                hasBlackEdgeRight = true;
            }
            if (item.getGesture().contains("三指") && item.getReplaces().contains("菜单")) {
                hasThreeFingerMenu = true;
            }
        }
        assertTrue(hasTwoFingerRight);
        assertTrue(hasBlackEdgeRight);
        assertTrue(hasThreeFingerMenu);

        TouchGuideSection sys4Zh = TouchControlsGuide.INSTANCE.sectionFor(TouchGuideEngine.SYSTEM_4, true, false);
        boolean hasSys4Right = false;
        boolean hasSys4Wheel = false;
        boolean hasSys4BlackEdgeCtrl = false;
        for (TouchControlMapping item : sys4Zh.getItems()) {
            if (item.getGesture().contains("双指点击") && item.getReplaces().contains("右键")) {
                hasSys4Right = true;
            }
            if (item.getGesture().contains("双指上下滑动") && item.getReplaces().contains("滚轮")) {
                hasSys4Wheel = true;
            }
            if (item.getGesture().contains("黑边") && item.getReplaces().contains("Ctrl")) {
                hasSys4BlackEdgeCtrl = true;
            }
        }
        assertTrue(hasSys4Right);
        assertTrue(hasSys4Wheel);
        assertTrue(hasSys4BlackEdgeCtrl);
    }
}
