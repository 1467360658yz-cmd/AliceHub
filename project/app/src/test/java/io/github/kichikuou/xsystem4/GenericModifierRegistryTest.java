package io.github.kichikuou.xsystem4;

import org.junit.Test;

import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

public class GenericModifierRegistryTest {

    @Test
    public void allRegisteredGamesExistInCatalogAndHaveValidSpecs() {
        Set<String> catalogIds = new HashSet<>(GameCatalog.builtInSelectOrder());
        Set<String> seenIds = new HashSet<>();
        List<GenericModifierSpec> all = GenericModifierRegistry.INSTANCE.getAll();

        assertEquals(46, all.size());
        int sys4Count = 0;
        int sys35Count = 0;
        int sys3Count = 0;
        for (GenericModifierSpec spec : all) {
            assertFalse("Spec cannot be both Sys35 and Sys3: " + spec.getId(),
                    spec.isSystem35() && spec.isSystem3());
            assertEquals("usesStringActions mismatch for " + spec.getId(),
                    spec.isSystem35() || spec.isSystem3(),
                    spec.getUsesStringActions());
            if (spec.isSystem35()) {
                sys35Count++;
            } else if (spec.isSystem3()) {
                sys3Count++;
            } else {
                sys4Count++;
            }
            assertTrue("Duplicate spec id: " + spec.getId(), seenIds.add(spec.getId()));
            assertTrue("Spec id not in GameCatalog: " + spec.getId(), catalogIds.contains(spec.getId()));
            assertFalse("Spec " + spec.getId() + " must have at least one lock", spec.getLocks().isEmpty());
            assertFalse("Spec " + spec.getId() + " must have at least one cheat", spec.getCheats().isEmpty());

            Set<Integer> bits = new HashSet<>();
            for (ModLockSpec lock : spec.getLocks()) {
                assertEquals("Lock bit must be single power of 2 in " + spec.getId(),
                        1, Integer.bitCount(lock.getBit()));
                assertTrue("Duplicate lock bit in " + spec.getId(), bits.add(lock.getBit()));
            }

            for (ModCheatSpec cheat : spec.getCheats()) {
                if (spec.getUsesStringActions()) {
                    assertNotNull("Sys3x cheat must define s35Action in " + spec.getId(), cheat.getS35Action());
                    assertFalse("Sys3x cheat s35Action must not be blank in " + spec.getId(),
                            cheat.getS35Action().trim().isEmpty());
                } else {
                    Map<String, Object> action = cheat.getJsonAction();
                    assertNotNull("Sys4 cheat must define jsonAction in " + spec.getId(), action);
                    assertFalse("Sys4 cheat jsonAction must not be empty in " + spec.getId(), action.isEmpty());
                }
            }
        }
        assertEquals(30, sys4Count);
        assertEquals(13, sys35Count);
        assertEquals(3, sys3Count);
    }

    @Test
    public void evenicleFamilyAndLookupMatchExpectedGames() {
        assertTrue(GenericModifierRegistry.isEvenicleFamily(GameCatalog.ID_EVENICLE));
        assertTrue(GenericModifierRegistry.isEvenicleFamily(GameCatalog.ID_EVENICLERANCE));
        assertTrue(GenericModifierRegistry.isEvenicleFamily(GameCatalog.ID_EVENICLEGAIDEN));
        assertFalse(GenericModifierRegistry.isEvenicleFamily(GameCatalog.ID_EVENICLE2));

        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_RANCE06));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_EVENICLE2));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_DAIBANCHOU));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_DAITEIKOKU));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_ESCALAYER_REBOOT));
        assertEquals(
                GenericModifierRegistry.find(GameCatalog.ID_ESCALAYER_REBOOT),
                GenericModifierRegistry.find("escalayerreboot")
        );
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_OKUSAMAJUN));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_OKUSAMANTR));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_IXSEAL));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_HARUKA));
        assertEquals(
                GameCatalog.ID_HARUKA,
                GameModifierBridge.INSTANCE.resolveGenericModifierGameId(null, "Haruka", null)
        );
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_DAIAKUJI));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_RANCE5D));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_TSUMAMIGUI));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_KICHIKUOU));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_KAERUNYO));

        // 6 new System 4 games
        GenericModifierSpec pc2 = GenericModifierRegistry.find(GameCatalog.ID_PASTELCHIME2);
        GenericModifierSpec pccpp = GenericModifierRegistry.find(GameCatalog.ID_PASCHACPP);
        assertNotNull(pc2);
        assertNotNull(pccpp);
        assertEquals(3, pc2.getLocks().size());
        assertEquals(2, pccpp.getLocks().size());
        assertFalse(pc2.getUsesStringActions());
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_DALKGAIDEN));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_DUNGEONSDOLLS));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_SHAMANSSANCTUARY));
        assertNotNull(GenericModifierRegistry.find(GameCatalog.ID_HARUKANINJA));

        // 8 new System 3.9/3.5 games
        for (String id : Arrays.asList(
                GameCatalog.ID_RANCE04, GameCatalog.ID_TSUMAMIGUI2, GameCatalog.ID_TOUSHIN1,
                GameCatalog.ID_TOUSHIN2, GameCatalog.ID_ONLYYOURECROSS, GameCatalog.ID_PASTELCHIME,
                GameCatalog.ID_DALK, GameCatalog.ID_OUDOUYUUSHA)) {
            GenericModifierSpec s = GenericModifierRegistry.find(id);
            assertNotNull("Missing Sys35 spec: " + id, s);
            assertTrue("Expected isSystem35 for " + id, s.isSystem35());
            assertFalse("Expected !isSystem3 for " + id, s.isSystem3());
            assertTrue("Expected usesStringActions for " + id, s.getUsesStringActions());
        }

        // 3 new System 1-3 games
        for (String id : Arrays.asList(
                GameCatalog.ID_RANCE41, GameCatalog.ID_RANCE42, GameCatalog.ID_GAKUENKING)) {
            GenericModifierSpec s = GenericModifierRegistry.find(id);
            assertNotNull("Missing Sys3 spec: " + id, s);
            assertFalse("Expected !isSystem35 for " + id, s.isSystem35());
            assertTrue("Expected isSystem3 for " + id, s.isSystem3());
            assertTrue("Expected usesStringActions for " + id, s.getUsesStringActions());
        }

        assertEquals(
                GameCatalog.ID_RANCE06,
                GameModifierBridge.INSTANCE.resolveGenericModifierGameId(null, "Rance06", null)
        );
        assertEquals(
                GameCatalog.ID_RANCE41,
                GameModifierBridge.INSTANCE.resolveGenericModifierGameId(null, "Rance41", null)
        );
        assertEquals(
                GameCatalog.ID_RANCE42,
                GameModifierBridge.INSTANCE.resolveGenericModifierGameId(null, "Rance42", null)
        );
        assertEquals(
                GameCatalog.ID_GAKUENKING,
                GameModifierBridge.INSTANCE.resolveGenericModifierGameId(null, "GakuenKing", null)
        );
        assertTrue(GameModifierBridge.INSTANCE.isEvenicleFamilyGameDir(null, "EvenicleRance", null));
        assertTrue(GameModifierBridge.INSTANCE.isEvenicleFamilyGameDir(null, "EvenicleGaiden", null));
    }

    @Test
    public void ixsealCheatsExposeMaxMagicPlates12AndMaxItems() {
        GenericModifierSpec ixseal = GenericModifierRegistry.find(GameCatalog.ID_IXSEAL);
        assertNotNull(ixseal);
        boolean foundMaxPlates = false;
        boolean foundMaxItems = false;
        for (ModCheatSpec cheat : ixseal.getCheats()) {
            Map<String, Object> action = cheat.getJsonAction();
            assertNotNull(action);
            assertFalse("ixseal should not send addGold", action.containsKey("addGold"));
            if (Integer.valueOf(12).equals(action.get("gold"))) {
                assertEquals("魔石板拉满 (12)", cheat.getLabel().getZh());
                assertTrue("ixseal max plates must be highRisk", cheat.getHighRisk());
                foundMaxPlates = true;
            }
            if ("maxItems".equals(action.get("cheat"))) {
                assertTrue("ixseal maxItems must be highRisk", cheat.getHighRisk());
                foundMaxItems = true;
            }
        }
        assertTrue("ixseal must expose gold=12 cheat", foundMaxPlates);
        assertTrue("ixseal must expose maxItems cheat", foundMaxItems);
    }

    private static Set<String> setOf(String... items) {
        return new HashSet<>(Arrays.asList(items));
    }

    @Test
    public void highRiskClassificationCoversAll46GenericGames() {
        Map<String, Set<String>> expectedHighRisk = new LinkedHashMap<>();
        expectedHighRisk.put(GameCatalog.ID_RANCE06, setOf("金钱设为 9999999", "持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_EVENICLE2, setOf("金钱设为 99999999", "已持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_EVENICLE2RANCE, setOf("金钱设为 99999999", "已持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DAIBANCHOU, setOf("资金设为 9999999", "部下满状态与忠诚", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DAITEIKOKU, setOf("资源与技术拉满", "解锁全部战舰并补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_GALZOO, setOf("金钱设为 9999999", "持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_TOUSHIN3, setOf("金钱设为 9999999", "持有道具补满 99", "主角一键强化"));
        expectedHighRisk.put(GameCatalog.ID_BLADEBRIDERS, setOf("金钱设为 9999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_YORUGAKURU, setOf("金钱设为 999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_WAIDONYO, setOf("金钱设为 9999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_SANBIKI, setOf("金钱设为 9999999", "持有道具补满", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DORAPEKO, setOf("全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_HARUURARE, setOf("金钱设为 9999999", "上缴额度清零", "解锁全部商品购买", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_OYAKORANKAN, Collections.<String>emptySet());
        expectedHighRisk.put(GameCatalog.ID_TSUMASHIBORI, setOf("金钱设为 9999999", "回满体力精力与好感", "持有道具补满 99"));
        expectedHighRisk.put(GameCatalog.ID_OKUSAMAJUN, setOf("金钱设为 9999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_OKUSAMANTR, setOf("金钱设为 9999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_ESCALAYER_REBOOT, setOf("全属性一键强化"));
        expectedHighRisk.put(GameCatalog.ID_IXSEAL, setOf("魔石板拉满 (12)", "能源与魔石板拉满", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_PASCHA3, setOf("金钱设为 9999999", "持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_HAHARANMAN, setOf("开启全部官方辅助"));
        expectedHighRisk.put(GameCatalog.ID_TSUMAMIGUI3, setOf("金钱设为 999999", "持有道具补满 99", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_MAMAN, setOf("补满道具与心情", "全属性与好感强化"));
        expectedHighRisk.put(GameCatalog.ID_HARUKA, setOf("和平度 100 且鬼畜度清零", "清除败北与凌辱计数", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_PASTELCHIME2, setOf("金钱设为 9999999", "已持有道具补满 99", "全女主好感与恋爱值拉满", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_PASCHACPP, setOf("金钱设为 9999999", "已持有道具补满 99", "全女主好感与恋爱值拉满", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DALKGAIDEN, setOf("重置当前回合为 1", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DUNGEONSDOLLS, setOf("解锁全部人偶", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_SHAMANSSANCTUARY, setOf("共享经验设为 999999", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_HARUKANINJA, setOf("技能券设为 9999", "技能与被动补满", "全员一键强化"));
        expectedHighRisk.put(GameCatalog.ID_DAIAKUJI, setOf(
                "资金设为 60000", "债务清零", "全员体力强化 999", "满忠诚与店铺人气", "区域治安最佳", "解锁全部特殊道具"));
        expectedHighRisk.put(GameCatalog.ID_RANCE5D, setOf(
                "全员能力大幅强化", "金块与经验玉补满 99", "全女主好感度 100", "道具耐久度补满 99"));
        expectedHighRisk.put(GameCatalog.ID_TSUMAMIGUI, setOf("耐久力设为 999", "全技巧等级设为 10", "女主等级设为 10"));
        expectedHighRisk.put(GameCatalog.ID_KICHIKUOU, setOf("资金拉满 60000"));
        expectedHighRisk.put(GameCatalog.ID_KAERUNYO, setOf("金钱拉满 60000", "捕获绳与命中羽补满 99"));
        expectedHighRisk.put(GameCatalog.ID_RANCE04, setOf("金钱拉满", "经验值 +5000", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_TSUMAMIGUI2, setOf("金钱拉满", "全属性拉满", "全女主好感拉满", "解锁全回想"));
        expectedHighRisk.put(GameCatalog.ID_TOUSHIN1, setOf("金钱拉满", "经验值 +5000", "消耗道具补满", "角色属性强化"));
        expectedHighRisk.put(GameCatalog.ID_TOUSHIN2, setOf("金钱拉满", "经验值 +5000", "角色属性强化"));
        expectedHighRisk.put(GameCatalog.ID_ONLYYOURECROSS, setOf("全员属性强化", "解锁全部技能", "解锁全鉴赏"));
        expectedHighRisk.put(GameCatalog.ID_PASTELCHIME, setOf("金钱拉满", "经验值 +5000", "全女主好感拉满", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_DALK, setOf("金钱拉满", "回复药补满", "经验值 +5000", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_OUDOUYUUSHA, setOf("金钱拉满", "经验值 +5000", "解锁全部技能", "消耗道具补满", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_RANCE41, setOf("道具补满", "经验值拉满", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_RANCE42, setOf("道具补满", "经验值拉满", "全员属性强化"));
        expectedHighRisk.put(GameCatalog.ID_GAKUENKING, setOf("资金拉满", "道具补满", "全员属性强化"));

        Set<String> lowRiskS35Actions = setOf(
                "da_gold_add=10000",
                "r5d_heal",
                "tm1_exp_add=500",
                "kr_gold_add=1000", "kr_reset_actions",
                "kn_gold_add=10000",
                "r04_gold_add=10000", "r04_heal", "r04_enemy_onehit", "r04_reset_actions",
                "tm2_stamina_max", "tm2_gold_add=1000", "tm2_clear_penalty",
                "t1_gold_add=10000", "t1_heal", "t1_enemy_onehit",
                "t2_gold_add=10000", "t2_heal", "t2_enemy_onehit",
                "oyr_heal", "oyr_enemy_onehit", "oyr_timer_max", "oyr_otoko_max",
                "pc1_gold_add=10000", "pc1_credits_add=100", "pc1_heal", "pc1_enemy_onehit",
                "dk_gold_add=10000", "dk_dip_add=5000", "dk_heal", "dk_enemy_onehit",
                "oy_gold_add=10000", "oy_heal", "oy_enemy_onehit",
                "r41_heal", "r41_enemy_onehit",
                "r42_heal", "r42_enemy_onehit",
                "gk_money_add=10000", "gk_troops_fill", "gk_reserve_add=5000", "gk_enemy_onehit"
        );
        Set<String> seenLowRiskS35Actions = new HashSet<>();

        List<GenericModifierSpec> all = GenericModifierRegistry.INSTANCE.getAll();
        assertEquals(46, expectedHighRisk.size());
        assertEquals(46, all.size());

        int totalHighRisk = 0;
        int totalLowRisk = 0;
        for (GenericModifierSpec spec : all) {
            Set<String> expectedForGame = expectedHighRisk.get(spec.getId());
            assertNotNull("Missing expected highRisk entry for " + spec.getId(), expectedForGame);

            Set<String> actualHighRisk = new HashSet<>();
            for (ModCheatSpec cheat : spec.getCheats()) {
                String zh = cheat.getLabel().getZh();
                boolean shouldBeHighRisk = expectedForGame.contains(zh);
                assertEquals(
                        "Unexpected highRisk flag for " + spec.getId() + " / " + zh,
                        shouldBeHighRisk,
                        cheat.getHighRisk()
                );
                if (cheat.getHighRisk()) {
                    actualHighRisk.add(zh);
                    totalHighRisk++;
                } else {
                    totalLowRisk++;
                }

                // Sanity-check structural invariants for low-risk vs high-risk actions.
                Map<String, Object> action = cheat.getJsonAction();
                if (action != null) {
                    if (action.containsKey("exCharEdit") || action.containsKey("gold")
                            || action.containsKey("resource") || action.containsKey("technology")
                            || action.containsKey("quota") || action.containsKey("exp")
                            || action.containsKey("tickets")
                            || "maxItems".equals(action.get("cheat"))
                            || "maxAffection".equals(action.get("cheat"))
                            || "resetTurn".equals(action.get("cheat"))
                            || "unlockDolls".equals(action.get("cheat"))
                            || "unlockShips".equals(action.get("cheat"))
                            || "unlockItems".equals(action.get("cheat"))
                            || "boostAll".equals(action.get("cheat"))) {
                        assertTrue("Expected highRisk for " + spec.getId() + " / " + zh, cheat.getHighRisk());
                    }
                    if (action.containsKey("addGold") || action.containsKey("addResource")
                            || action.containsKey("addTechnology") || action.containsKey("addPeace")
                            || action.containsKey("addCredits") || action.containsKey("addExp")
                            || action.containsKey("addTickets")
                            || "enemy1Hp".equals(action.get("cheat"))
                            || "weakenEnemy".equals(action.get("cheat"))) {
                        assertFalse("Expected low-risk for " + spec.getId() + " / " + zh, cheat.getHighRisk());
                    }
                }
                String s35 = cheat.getS35Action();
                if (s35 != null) {
                    if (lowRiskS35Actions.contains(s35)) {
                        seenLowRiskS35Actions.add(s35);
                        assertFalse("Expected low-risk s35 cheat " + spec.getId() + " / " + s35, cheat.getHighRisk());
                    } else {
                        assertTrue("Expected high-risk s35 cheat " + spec.getId() + " / " + s35, cheat.getHighRisk());
                    }
                }
            }
            assertEquals("High-risk cheat set mismatch for " + spec.getId(), expectedForGame, actualHighRisk);
        }
        assertEquals("Unused entries in lowRiskS35Actions allowlist", lowRiskS35Actions, seenLowRiskS35Actions);
        assertTrue("Expected substantial high-risk cheat coverage", totalHighRisk > 100);
        assertTrue("Expected low-risk cheats to remain unconfirmed", totalLowRisk > 70);
    }

    @Test
    public void globalSaveHighRiskChangeDetectorClassifiesBatchAndUnlockKeys() {
        String[] highRiskKeys = {
                "setAllCharRank",
                "setTakeOverCardCount",
                "CollectionClearB",
                "OpenMonsterpedia",
                "TrophyComplete",
                "CardComplete"
        };
        for (String key : highRiskKeys) {
            assertTrue(
                    "Key must be classified high-risk: " + key,
                    GameModifierActivity.hasHighRiskGlobalSaveChanges(Collections.singletonMap(key, 1))
            );
            assertTrue(
                    "Zero value for high-risk key must still trigger confirmation: " + key,
                    GameModifierActivity.hasHighRiskGlobalSaveChanges(Collections.singletonMap(key, 0))
            );
        }

        Map<String, Object> mixed = new HashMap<>();
        mixed.put("totalClearPoint", 500);
        mixed.put("setAllCharRank", 10);
        assertTrue(GameModifierActivity.hasHighRiskGlobalSaveChanges(mixed));

        Map<String, Object> ordinaryOnly = new HashMap<>();
        ordinaryOnly.put("totalClearPoint", 999);
        ordinaryOnly.put("clearBPointMax", 999);
        ordinaryOnly.put("AutoBattleMedal", 999);
        ordinaryOnly.put("AchievementPoint", 999);
        ordinaryOnly.put("TotalClearCount", 10);
        ordinaryOnly.put("Clear_A_Count", 2);
        ordinaryOnly.put("Clear_B_Count", 3);
        ordinaryOnly.put("Clear_C_Count", 4);
        ordinaryOnly.put("BestScore", 50000);
        ordinaryOnly.put("LeaderSmallestTurn", 5);
        ordinaryOnly.put("RealSmallestTurn", 5);
        ordinaryOnly.put("gamePlayCount", 12);
        ordinaryOnly.put("itemStarRank", 10);
        ordinaryOnly.put("leaderAtkRatio", 2.5);
        ordinaryOnly.put("trophyExpBonus", 500);
        ordinaryOnly.put("trophyStatusMaxPer", 100);
        assertFalse(GameModifierActivity.hasHighRiskGlobalSaveChanges(ordinaryOnly));

        assertFalse(GameModifierActivity.hasHighRiskGlobalSaveChanges(Collections.emptyMap()));

        Map<String, Object> blankOrNull = new HashMap<>();
        blankOrNull.put("setAllCharRank", "");
        blankOrNull.put("setTakeOverCardCount", "   ");
        blankOrNull.put("CardComplete", null);
        assertFalse(GameModifierActivity.hasHighRiskGlobalSaveChanges(blankOrNull));
    }
}
