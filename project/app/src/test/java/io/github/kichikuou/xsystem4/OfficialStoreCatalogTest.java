package io.github.kichikuou.xsystem4;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.List;

public class OfficialStoreCatalogTest {

    @Test
    public void rance10HasVerifiedMultiStoreLinks() {
        List<OfficialStoreLink> links = OfficialStoreCatalog.INSTANCE.linksFor("rance10");
        assertTrue(links.size() >= 3);
        assertTrue(OfficialStoreCatalog.INSTANCE.hasDirectStorePage("rance10"));
        assertTrue(links.stream().anyMatch(l -> "dlsite".equals(l.getStore()) && "zh-Hans".equals(l.getLang())));
        assertTrue(links.stream().anyMatch(l -> "dlsite".equals(l.getStore()) && "ja".equals(l.getLang())));
        assertTrue(links.stream().anyMatch(l -> "fanza".equals(l.getStore())));
        assertTrue(links.stream().anyMatch(l -> "alicesoft".equals(l.getStore())));
        for (OfficialStoreLink link : links) {
            assertTrue("Expected HTTPS URL: " + link.getUrl(), link.getUrl().startsWith("https://"));
        }
    }

    @Test
    public void dohnaDohnaHasGlobalStorefronts() {
        List<OfficialStoreLink> links = OfficialStoreCatalog.INSTANCE.linksFor("dohnadohna");
        assertTrue(links.size() >= 7);
        assertTrue(links.stream().anyMatch(l -> "dlsite".equals(l.getStore()) && "zh-Hans".equals(l.getLang())));
        assertTrue(links.stream().anyMatch(l -> "dlsite".equals(l.getStore()) && "zh-Hant".equals(l.getLang())));
        assertTrue(links.stream().anyMatch(l -> "mangagamer".equals(l.getStore())));
        assertTrue(links.stream().anyMatch(l -> "johren".equals(l.getStore())));
        assertTrue(links.stream().anyMatch(l -> "jast".equals(l.getStore())));
        assertTrue(links.stream().anyMatch(l -> "kagura".equals(l.getStore())));
        for (OfficialStoreLink link : links) {
            assertTrue("Expected HTTPS URL: " + link.getUrl(), link.getUrl().startsWith("https://"));
        }
    }

    @Test
    public void escalayerRebootAliasResolvesIdentically() {
        List<OfficialStoreLink> aliasLinks = OfficialStoreCatalog.INSTANCE.linksFor("escalayerreboot");
        List<OfficialStoreLink> canonicalLinks = OfficialStoreCatalog.INSTANCE.linksFor("escalayer_reboot");
        assertEquals(canonicalLinks, aliasLinks);
        assertFalse(aliasLinks.isEmpty());
        assertTrue(aliasLinks.stream().anyMatch(l -> "gog".equals(l.getStore())));
    }

    @Test
    public void unknownAndCustomIdsReturnFallbackOfficialLinks() {
        List<OfficialStoreLink> fallback = OfficialStoreCatalog.INSTANCE.getFallbackLinks();
        assertFalse(fallback.isEmpty());
        assertEquals(fallback, OfficialStoreCatalog.INSTANCE.linksFor("unknown_game_xyz"));
        assertEquals(fallback, OfficialStoreCatalog.INSTANCE.linksFor("custom:my_game"));
        assertEquals(fallback, OfficialStoreCatalog.INSTANCE.linksFor(null));
        assertFalse(OfficialStoreCatalog.INSTANCE.hasDirectStorePage("unknown_game_xyz"));
        for (OfficialStoreLink link : fallback) {
            assertTrue("Expected HTTPS URL: " + link.getUrl(), link.getUrl().startsWith("https://"));
        }
    }

    @Test
    public void everyBuiltInGameHasNonEmptyHttpsLinksAndLocalizedLabels() {
        for (String gameId : GameCatalog.builtInSelectOrder()) {
            List<OfficialStoreLink> links = OfficialStoreCatalog.INSTANCE.linksFor(gameId);
            assertFalse("Missing official store links for " + gameId, links.isEmpty());
            for (OfficialStoreLink link : links) {
                assertTrue(gameId + " has non-HTTPS URL: " + link.getUrl(), link.getUrl().startsWith("https://"));
                assertFalse(link.displayName("zh").isEmpty());
                assertFalse(link.displayName("en").isEmpty());
                assertFalse(link.displayName("ja").isEmpty());
            }
        }
    }
}
