package io.github.kichikuou.xsystem4;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.FileOutputStream;
import java.util.HashSet;
import java.util.Set;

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
    public void allEnginesAndLanguagesExposeConciseAnimatedCards() {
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
                assertTrue(section.getItems().size() >= 4);
                boolean hasEmphasized = false;
                Set<TouchGestureAnimation> seenAnimations = new HashSet<>();
                for (TouchControlMapping item : section.getItems()) {
                    assertFalse(item.getAction().trim().isEmpty());
                    assertFalse(item.getGesture().trim().isEmpty());
                    // Keep copy ultra-concise (a couple of words max, never paragraphs)
                    assertTrue(item.getAction().length() <= 14);
                    assertTrue(item.getGesture().length() <= 16);
                    assertTrue(item.getAnimation().getStaticPhase() > 0f && item.getAnimation().getStaticPhase() < 1f);
                    assertTrue(seenAnimations.add(item.getAnimation()));
                    if (item.getEmphasized()) {
                        hasEmphasized = true;
                    }
                }
                assertTrue(hasEmphasized);
            }
        }
    }

    @Test
    public void system35AndSystem4SectionsUseExactPlatformGestureAnimations() {
        TouchGuideSection sys35Zh = TouchControlsGuide.INSTANCE.sectionFor(TouchGuideEngine.SYSTEM_35, true, false);
        boolean hasTwoFingerRight = false;
        boolean hasBlackEdgeRight = false;
        boolean hasThreeFingerMenu = false;
        for (TouchControlMapping item : sys35Zh.getItems()) {
            if (item.getAnimation() == TouchGestureAnimation.TWO_FINGER_TAP && item.getAction().contains("右键")) {
                hasTwoFingerRight = true;
            }
            if (item.getAnimation() == TouchGestureAnimation.BLACK_EDGE_RIGHT && item.getAction().contains("右键")) {
                hasBlackEdgeRight = true;
            }
            if (item.getAnimation() == TouchGestureAnimation.THREE_FINGER_TAP && item.getAction().contains("菜单")) {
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
            if (item.getAnimation() == TouchGestureAnimation.TWO_FINGER_TAP && item.getAction().contains("右键")) {
                hasSys4Right = true;
            }
            if (item.getAnimation() == TouchGestureAnimation.TWO_FINGER_SWIPE && item.getAction().contains("滚轮")) {
                hasSys4Wheel = true;
            }
            if (item.getAnimation() == TouchGestureAnimation.BLACK_EDGE_CTRL && item.getAction().contains("Ctrl")) {
                hasSys4BlackEdgeCtrl = true;
            }
        }
        assertTrue(hasSys4Right);
        assertTrue(hasSys4Wheel);
        assertTrue(hasSys4BlackEdgeCtrl);
    }
}
