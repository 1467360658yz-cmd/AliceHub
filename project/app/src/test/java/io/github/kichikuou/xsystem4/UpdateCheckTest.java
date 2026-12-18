package io.github.kichikuou.xsystem4;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.Signature;
import android.content.pm.SigningInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.view.View;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowPackageManager;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.net.URL;
import java.util.Collections;
import java.util.Set;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class UpdateCheckTest {

    @After
    public void tearDown() {
        AppUpdater.INSTANCE.clearPendingForTest();
        ShadowAlertDialog.reset();
    }

    @Test
    public void updateCheckDefaultsOnAndCanBeDisabled() {
        Context context = RuntimeEnvironment.getApplication();
        assertTrue(AppSettings.INSTANCE.isUpdateCheckEnabled(context));
        AppSettings.INSTANCE.setUpdateCheckEnabled(context, false);
        assertFalse(AppSettings.INSTANCE.isUpdateCheckEnabled(context));
        AppSettings.INSTANCE.setUpdateCheckEnabled(context, true);
        assertTrue(AppSettings.INSTANCE.isUpdateCheckEnabled(context));
    }

    @Test
    public void updateBannerSurvivesLauncherRecreation() {
        Bundle state = new Bundle();
        state.putString("STATE_AVAILABLE_RELEASE", "1234567");
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup(state)) {
            assertUpdateBanner(controller.get());
            controller.recreate();
            assertUpdateBanner(controller.get());
        }
    }

    private void assertUpdateBanner(LauncherActivity activity) {
        TextView banner = activity.findViewById(R.id.update_banner);
        assertEquals(View.VISIBLE, banner.getVisibility());
        assertEquals(activity.getString(R.string.update_available_message, "1234567"),
                banner.getText().toString());
    }

    @Test
    public void comparesReleaseTagWithBuildCommit() throws Exception {
        String commit = "abcdef0123456789abcdef0123456789abcdef01";
        assertEquals("https://api.github.com/repos/TomorrowX6/AliceHub/compare/1234567..."
                        + commit + "?per_page=1",
                UpdateCheck.INSTANCE.compareUrl(commit, "1234567"));
        assertNull(UpdateCheck.INSTANCE.compareUrl(commit, "v0.1"));
        assertNull(UpdateCheck.INSTANCE.compareUrl("unknown", "1234567"));
        assertTrue(UpdateCheck.INSTANCE.isBehind(new JSONObject().put("status", "behind")));
        for (String status : new String[]{"identical", "ahead", "diverged", ""}) {
            assertFalse(UpdateCheck.INSTANCE.isBehind(new JSONObject().put("status", status)));
        }
        assertFalse(UpdateCheck.INSTANCE.isBehind(new JSONObject()));
    }

    @Test
    public void parseGitHubReleaseSelectsArm64ApkAndMergesStoreMirror() throws Exception {
        JSONObject gh = new JSONObject()
                .put("tag_name", "c351b0c")
                .put("name", "AliceHub c351b0c")
                .put("body", "Fixes GLES3 world map rendering.")
                .put("html_url", "https://github.com/TomorrowX6/AliceHub/releases/tag/c351b0c")
                .put("assets", new JSONArray()
                        .put(new JSONObject()
                                .put("name", "AliceHub-c351b0c-universal.apk")
                                .put("size", 50_000_000L)
                                .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-universal.apk"))
                        .put(new JSONObject()
                                .put("name", "AliceHub-c351b0c-arm64-v8a.apk")
                                .put("size", 31_013_917L)
                                .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-arm64-v8a.apk")));

        UpdateCheck.ReleaseInfo parsed = UpdateCheck.INSTANCE.parseGitHubRelease(gh);
        assertNotNull(parsed);
        assertEquals("c351b0c", parsed.getTag());
        assertEquals("AliceHub-c351b0c-arm64-v8a.apk", parsed.getApkName());
        assertEquals(31_013_917L, parsed.getApkSize());
        assertEquals(1, parsed.getDownloadUrls().size());
        assertTrue(parsed.getDownloadUrls().get(0).contains("arm64-v8a.apk"));
        assertNull(parsed.getSha256());

        String sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        JSONObject fdroid = new JSONObject()
                .put("apps", new JSONArray().put(new JSONObject().put("localized", new JSONObject()
                        .put("zh-CN", new JSONObject().put("whatsNew", "修复地图渲染"))
                        .put("en-US", new JSONObject().put("whatsNew", "Fix map rendering")))))
                .put("packages", new JSONObject().put("io.github.alicehub", new JSONArray()
                        .put(new JSONObject()
                                .put("apkName", "AliceHub-c351b0c-arm64-v8a.apk")
                                .put("versionName", "c351b0c")
                                .put("versionCode", 500)
                                .put("size", 31_013_917L)
                                .put("hashType", "sha256")
                                .put("hash", sha))));

        UpdateCheck.ReleaseInfo merged = UpdateCheck.INSTANCE.mergeFdroidMirror(parsed, fdroid);
        assertEquals(2, merged.getDownloadUrls().size());
        assertEquals("https://store.000.moe/fdroid/repo/AliceHub-c351b0c-arm64-v8a.apk",
                merged.getDownloadUrls().get(0));
        assertTrue(merged.getDownloadUrls().get(1).startsWith("https://github.com/"));
        assertEquals(sha, merged.getSha256());

        // Fallback parsing via F-Droid index works when remote versionCode is newer
        UpdateCheck.ReleaseInfo fromStore = UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroid, 400, "1111111222222233333334444444555555566666", "zh");
        assertNotNull(fromStore);
        assertEquals("c351b0c", fromStore.getTag());
        assertEquals("修复地图渲染", fromStore.getNotes());
        assertEquals(sha, fromStore.getSha256());
        assertEquals(2, fromStore.getDownloadUrls().size());

        // Same commit prefix or non-newer versionCode must NOT trigger an update
        assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroid, 400, "c351b0c8aa2dc093969bff51696a12cc8edd5eb8", "zh"));
        assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroid, 500, "1111111222222233333334444444555555566666", "zh"));

        // Releases up to a44b391 published versionName = "main-<tag>" (e.g. "main-fded17b"); newer ones plain "<tag>"
        // (see mainPrefixedAndPlainVersionNamesAreEquivalent)
        JSONObject ghMain = new JSONObject()
                .put("tag_name", "fded17b")
                .put("name", "AliceHub fded17b")
                .put("body", "Release notes")
                .put("html_url", "https://github.com/TomorrowX6/AliceHub/releases/tag/fded17b")
                .put("assets", new JSONArray()
                        .put(new JSONObject()
                                .put("name", "AliceHub-fded17b-arm64-v8a.apk")
                                .put("size", 31_063_765L)
                                .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/fded17b/AliceHub-fded17b-arm64-v8a.apk")));
        UpdateCheck.ReleaseInfo parsedMain = UpdateCheck.INSTANCE.parseGitHubRelease(ghMain);
        assertNotNull(parsedMain);

        JSONObject fdroidMain = new JSONObject()
                .put("apps", new JSONArray().put(new JSONObject().put("localized", new JSONObject()
                        .put("zh-CN", new JSONObject().put("whatsNew", "修复更新匹配")))))
                .put("packages", new JSONObject().put("io.github.alicehub", new JSONArray()
                        .put(new JSONObject()
                                .put("apkName", "AliceHub-fded17b-arm64-v8a.apk")
                                .put("versionName", "main-fded17b")
                                .put("versionCode", 977)
                                .put("size", 31_063_765L)
                                .put("hashType", "sha256")
                                .put("hash", sha))));

        UpdateCheck.ReleaseInfo mergedMain = UpdateCheck.INSTANCE.mergeFdroidMirror(parsedMain, fdroidMain);
        assertEquals(2, mergedMain.getDownloadUrls().size());
        assertEquals("https://store.000.moe/fdroid/repo/AliceHub-fded17b-arm64-v8a.apk",
                mergedMain.getDownloadUrls().get(0));
        assertEquals(sha, mergedMain.getSha256());

        UpdateCheck.ReleaseInfo fromStoreMain = UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroidMain, 900, "1111111222222233333334444444555555566666", "zh");
        assertNotNull(fromStoreMain);
        assertEquals("fded17b", fromStoreMain.getTag());
        assertEquals("AliceHub fded17b", fromStoreMain.getTitle());
        assertEquals("https://github.com/TomorrowX6/AliceHub/releases/tag/fded17b", fromStoreMain.getReleaseUrl());
        assertEquals("https://store.000.moe/fdroid/repo/AliceHub-fded17b-arm64-v8a.apk",
                fromStoreMain.getDownloadUrls().get(0));
        assertEquals("https://github.com/TomorrowX6/AliceHub/releases/download/fded17b/AliceHub-fded17b-arm64-v8a.apk",
                fromStoreMain.getDownloadUrls().get(1));
        assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroidMain, 900, "fded17bd504d26338a020548a929f1d3d730fd11", "zh"));

        // Unrecognized versionName falls back to extracting commit tag from AliceHub-<tag>-*.apk
        JSONObject fdroidFilenameFallback = new JSONObject()
                .put("apps", new JSONArray().put(new JSONObject().put("localized", new JSONObject()
                        .put("zh-CN", new JSONObject().put("whatsNew", "文件名兜底")))))
                .put("packages", new JSONObject().put("io.github.alicehub", new JSONArray()
                        .put(new JSONObject()
                                .put("apkName", "AliceHub-fded17b-arm64-v8a.apk")
                                .put("versionName", "2.0.0-custom")
                                .put("versionCode", 980)
                                .put("size", 31_063_765L)
                                .put("hashType", "sha256")
                                .put("hash", sha))));
        UpdateCheck.ReleaseInfo mergedFallback = UpdateCheck.INSTANCE.mergeFdroidMirror(parsedMain, fdroidFilenameFallback);
        assertEquals(2, mergedFallback.getDownloadUrls().size());
        assertEquals("https://store.000.moe/fdroid/repo/AliceHub-fded17b-arm64-v8a.apk",
                mergedFallback.getDownloadUrls().get(0));
        UpdateCheck.ReleaseInfo fromStoreFallback = UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroidFilenameFallback, 900, "1111111222222233333334444444555555566666", "zh");
        assertNotNull(fromStoreFallback);
        assertEquals("fded17b", fromStoreFallback.getTag());

        // Non-dot suffix before "apk" must not match the APK filename fallback
        JSONObject fdroidBadSuffix = new JSONObject()
                .put("packages", new JSONObject().put("io.github.alicehub", new JSONArray()
                        .put(new JSONObject()
                                .put("apkName", "AliceHub-fded17b-arm64-v8aXapk")
                                .put("versionName", "2.0.0-custom")
                                .put("versionCode", 981)
                                .put("size", 31_063_765L)
                                .put("hashType", "sha256")
                                .put("hash", sha))));
        assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                fdroidBadSuffix, 900, "1111111222222233333334444444555555566666", "zh"));
    }

    // The "main-" prefix was dropped from published versions ("main-<sha>" -> "<sha>"): both forms
    // name the same release, so old and new F-Droid indexes must give the same answers.
    private static JSONObject fdroidIndex(String sha256, JSONObject... pkgs) throws Exception {
        JSONArray arr = new JSONArray();
        for (JSONObject p : pkgs) arr.put(p.put("size", 31_063_765L).put("hashType", "sha256").put("hash", sha256));
        return new JSONObject()
                .put("apps", new JSONArray().put(new JSONObject().put("localized", new JSONObject()
                        .put("zh-CN", new JSONObject().put("whatsNew", "notes")))))
                .put("packages", new JSONObject().put("io.github.alicehub", arr));
    }

    private static JSONObject fdroidPkg(String versionName, int versionCode, String apkName) throws Exception {
        return new JSONObject().put("apkName", apkName).put("versionName", versionName).put("versionCode", versionCode);
    }

    @Test
    public void mainPrefixedAndPlainVersionNamesAreEquivalent() throws Exception {
        String sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        String other = "1111111222222233333334444444555555566666";
        String apk = "AliceHub-a44b391-arm64-v8a.apk";
        // Same release published as "main-a44b391" (old CI) and "a44b391" (new CI), also with an
        // apkName that carries no tag, so the tag has to come from versionName alone.
        for (String versionName : new String[]{"main-a44b391", "a44b391", "MAIN-A44B391"}) {
            for (String apkName : new String[]{apk, "app.apk"}) {
                JSONObject idx = fdroidIndex(sha, fdroidPkg(versionName, 1400, apkName));
                UpdateCheck.ReleaseInfo rel = UpdateCheck.INSTANCE.parseFdroidIndex(idx, 1328, other, "zh");
                assertNotNull(versionName + " / " + apkName, rel);
                assertEquals(versionName.toLowerCase(java.util.Locale.ROOT).replace("main-", ""), rel.getTag().toLowerCase(java.util.Locale.ROOT));
                // installed build == published release: no update, whatever the versionName looks like
                assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                        idx, 1328, "a44b391f0123456789abcdef0123456789abcdef", "zh"));
                // versionCode not newer: no update either
                assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(idx, 1400, other, "zh"));
            }
        }

        // An index that still lists the old "main-5690699" build next to the new plain "a44b391" one:
        // the highest versionCode wins, independent of the naming scheme (versionCode stays monotonic).
        JSONObject both = fdroidIndex(sha,
                fdroidPkg("main-5690699", 1328, "AliceHub-5690699-arm64-v8a.apk"),
                fdroidPkg("a44b391", 1400, apk));
        UpdateCheck.ReleaseInfo newest = UpdateCheck.INSTANCE.parseFdroidIndex(both, 1328, other, "zh");
        assertNotNull(newest);
        assertEquals("a44b391", newest.getTag());
        assertNull(UpdateCheck.INSTANCE.parseFdroidIndex(both, 1400, other, "zh"));
        // a client still on the old "main-" build (same commit as the old tag) sees the new release
        assertNotNull(UpdateCheck.INSTANCE.parseFdroidIndex(
                both, 1328, "5690699946ad61c691ea505aacafe8210788cb66", "zh"));

        // Mirror merge matches the GitHub release tag against either naming scheme
        JSONObject gh = new JSONObject()
                .put("tag_name", "a44b391")
                .put("name", "AliceHub a44b391")
                .put("body", "notes")
                .put("html_url", "https://github.com/TomorrowX6/AliceHub/releases/tag/a44b391")
                .put("assets", new JSONArray().put(new JSONObject()
                        .put("name", apk).put("size", 31_063_765L)
                        .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/a44b391/" + apk)));
        UpdateCheck.ReleaseInfo parsed = UpdateCheck.INSTANCE.parseGitHubRelease(gh);
        assertNotNull(parsed);
        for (String versionName : new String[]{"main-a44b391", "a44b391"}) {
            UpdateCheck.ReleaseInfo merged = UpdateCheck.INSTANCE.mergeFdroidMirror(
                    parsed, fdroidIndex(sha, fdroidPkg(versionName, 1400, apk)));
            assertEquals(versionName, 2, merged.getDownloadUrls().size());
            assertEquals("https://store.000.moe/fdroid/repo/" + apk, merged.getDownloadUrls().get(0));
            assertEquals(sha, merged.getSha256());
        }
    }

    @Test
    public void apkIntegrityVerificationAndProviderEnforceSafety() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File dir = UpdateApkProvider.Companion.updatesDir(context);
        assertTrue(dir.exists() || dir.mkdirs());
        File validApk = new File(dir, "AliceHub-c351b0c.apk");
        byte[] zipPayload = new byte[]{0x50, 0x4B, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00};
        try (FileOutputStream fos = new FileOutputStream(validApk)) {
            fos.write(zipPayload);
        }
        String sha = AppUpdater.computeSha256(validApk);

        assertTrue(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length, sha, null));
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length + 1, sha, null));
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length,
                "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", null));
        // Blank, null, or malformed expectedSha256 must never silently pass verification
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length, null, null));
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length, "", null));
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length, "   ", null));
        assertFalse(AppUpdater.verifyApkIntegrity(validApk, zipPayload.length, "not-a-valid-sha256", null));

        File badMagic = new File(dir, "bad.apk");
        try (FileOutputStream fos = new FileOutputStream(badMagic)) {
            fos.write(new byte[]{0x00, 0x01, 0x02, 0x03});
        }
        assertFalse(AppUpdater.verifyApkIntegrity(badMagic, 4, null, null));

        UpdateApkProvider provider = Robolectric.setupContentProvider(
                UpdateApkProvider.class,
                UpdateApkProvider.Companion.authorityFor(context.getPackageName()));
        Uri uri = UpdateApkProvider.Companion.uriFor(context, validApk);
        assertEquals(UpdateApkProvider.APK_MIME_TYPE, provider.getType(uri));
        try (Cursor cursor = provider.query(uri, null, null, null, null)) {
            assertNotNull(cursor);
            assertTrue(cursor.moveToFirst());
            assertEquals("AliceHub-c351b0c.apk", cursor.getString(cursor.getColumnIndexOrThrow(OpenableColumns.DISPLAY_NAME)));
            assertEquals(zipPayload.length, cursor.getLong(cursor.getColumnIndexOrThrow(OpenableColumns.SIZE)));
        }

        Uri traversal = Uri.parse("content://" + UpdateApkProvider.Companion.authorityFor(context.getPackageName()) + "/..%2Fsecret.apk");
        try {
            provider.resolveApkFile(traversal);
            fail("Expected traversal URI to be rejected");
        } catch (FileNotFoundException expected) {
            // Expected
        }
        validApk.delete();
        badMagic.delete();
    }

    @Test
    public void settingsRowAndUpdateDialogTriggerInAppUpdateAndInstallIntent() throws Exception {
        UpdateCheck.ReleaseInfo release = new UpdateCheck.ReleaseInfo(
                "deadbee",
                "AliceHub deadbee",
                "In-app update release notes",
                UpdateCheck.INSTANCE.releaseUrl("deadbee"),
                Collections.singletonList("https://store.000.moe/fdroid/repo/AliceHub-deadbee-arm64-v8a.apk"),
                "AliceHub-deadbee-arm64-v8a.apk",
                12_345_678L,
                null
        );
        AppUpdater.INSTANCE.setAvailableRelease(release);

        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            TextView valueTv = activity.findViewById(R.id.value_settings_check_update_now);
            assertNotNull(valueTv);
            assertTrue(valueTv.getText().toString().contains("deadbee"));

            activity.findViewById(R.id.row_settings_check_update_now).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dlg);
            assertTrue(dlg.isShowing());
            assertEquals(activity.getString(R.string.update_action_now),
                    dlg.getButton(AlertDialog.BUTTON_POSITIVE).getText().toString());
            assertEquals(activity.getString(R.string.update_action_release_page),
                    dlg.getButton(AlertDialog.BUTTON_NEUTRAL).getText().toString());
            dlg.dismiss();

            // Permission flow: prompts when unknown-sources is disabled, then auto-resumes when granted
            File dir = UpdateApkProvider.Companion.updatesDir(activity);
            assertTrue(dir.exists() || dir.mkdirs());
            File apk = new File(dir, "AliceHub-deadbee.apk");
            try (FileOutputStream fos = new FileOutputStream(apk)) {
                fos.write(new byte[]{0x50, 0x4B, 0x03, 0x04});
            }
            ShadowPackageManager spm = Shadows.shadowOf(activity.getPackageManager());
            spm.setCanRequestPackageInstalls(false);
            assertFalse(AppUpdater.INSTANCE.installApk(activity, apk));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog permDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(permDlg);
            assertTrue(permDlg.isShowing());
            permDlg.dismiss();

            spm.setCanRequestPackageInstalls(true);
            assertTrue(AppUpdater.INSTANCE.resumePendingInstall(activity));
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertEquals(Intent.ACTION_VIEW, started.getAction());
            assertEquals(UpdateApkProvider.APK_MIME_TYPE, started.getType());
            assertEquals(UpdateApkProvider.Companion.uriFor(activity, apk), started.getData());
            assertTrue((started.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
            apk.delete();
        }
    }

    @Test
    public void updateUrlAllowlistEnforcesHttpsAndTrustedHosts() throws Exception {
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-arm64-v8a.apk")));
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://objects.githubusercontent.com/github-production-release-asset/foo.apk"), "github.com"));
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://release-assets.githubusercontent.com/foo.apk"), "github.com"));
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://store.000.moe/fdroid/repo/AliceHub-c351b0c-arm64-v8a.apk")));
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://cdn.000.moe/AliceHub.apk"), "store.000.moe"));
        assertTrue(AppUpdater.isAllowedUpdateUrl(
                new URL("https://bucket.r2.cloudflarestorage.com/AliceHub.apk"), "store.000.moe"));

        // Reject HTTP downgrades, non-HTTPS schemes, userinfo tricks, and untrusted hosts
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("http://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/a.apk"), "github.com"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("http://store.000.moe/fdroid/repo/a.apk"), "store.000.moe"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("https://evil.com/AliceHub.apk"), "github.com"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("https://evilgithub.com/AliceHub.apk"), "github.com"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("https://github.com.evil.com/AliceHub.apk"), "github.com"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("https://github.com@evil.com/AliceHub.apk"), "github.com"));
        assertFalse(AppUpdater.isAllowedUpdateUrl(
                new URL("file:///data/local/tmp/evil.apk"), "github.com"));
    }

    private static SigningInfo signingInfoOf(Signature... sigs) {
        SigningInfo si = new SigningInfo();
        Shadows.shadowOf(si).setSignatures(sigs);
        return si;
    }

    @Test
    @Config(sdk = 32)
    public void verifyApkPackageRequiresMatchingSigningCertificateAndPackageName() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        ShadowPackageManager spm = Shadows.shadowOf(context.getPackageManager());
        String pkgName = context.getPackageName();

        Signature certA = new Signature(new byte[]{0x30, (byte) 0x82, 0x01, 0x0A, 0x11, 0x22, 0x33, 0x44});
        Signature certB = new Signature(new byte[]{0x30, (byte) 0x82, 0x01, 0x0A, 0x55, 0x66, 0x77, (byte) 0x88});

        PackageInfo installed = context.getPackageManager().getPackageInfo(pkgName, 0);
        installed.signingInfo = signingInfoOf(certA);
        installed.signatures = new Signature[]{certA};
        spm.installPackage(installed);

        File fakeApk = new File(UpdateApkProvider.Companion.updatesDir(context), "signed-test.apk");
        assertTrue(fakeApk.getParentFile().exists() || fakeApk.getParentFile().mkdirs());
        try (FileOutputStream fos = new FileOutputStream(fakeApk)) {
            fos.write(new byte[]{0x50, 0x4B, 0x03, 0x04});
        }

        // 1. Matching packageName + matching cert -> accepted
        PackageInfo matchingArchive = new PackageInfo();
        matchingArchive.packageName = pkgName;
        matchingArchive.signingInfo = signingInfoOf(certA);
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), matchingArchive);
        assertTrue(AppUpdater.verifyApkPackage(context, fakeApk));

        // 2. Matching packageName + mismatched cert -> rejected
        PackageInfo wrongCertArchive = new PackageInfo();
        wrongCertArchive.packageName = pkgName;
        wrongCertArchive.signingInfo = signingInfoOf(certB);
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), wrongCertArchive);
        assertFalse(AppUpdater.verifyApkPackage(context, fakeApk));

        // 3. Matching packageName + missing certs -> rejected
        PackageInfo unsignedArchive = new PackageInfo();
        unsignedArchive.packageName = pkgName;
        unsignedArchive.signingInfo = null;
        unsignedArchive.signatures = null;
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), unsignedArchive);
        assertFalse(AppUpdater.verifyApkPackage(context, fakeApk));

        // 4. Different packageName + matching cert -> rejected
        PackageInfo wrongPkgArchive = new PackageInfo();
        wrongPkgArchive.packageName = "com.evil.impostor";
        wrongPkgArchive.signingInfo = signingInfoOf(certA);
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), wrongPkgArchive);
        assertFalse(AppUpdater.verifyApkPackage(context, fakeApk));

        Set<String> certSetA = AppUpdater.extractSigningCertSha256Set$app_debug(matchingArchive);
        Set<String> certSetB = AppUpdater.extractSigningCertSha256Set$app_debug(wrongCertArchive);
        assertEquals(1, certSetA.size());
        assertEquals(64, certSetA.iterator().next().length());
        assertFalse(certSetA.equals(certSetB));

        fakeApk.delete();
    }

    @Test
    @Config(sdk = 27)
    public void verifyApkPackagePreApi28UsesLegacySignatures() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        ShadowPackageManager spm = Shadows.shadowOf(context.getPackageManager());
        String pkgName = context.getPackageName();

        Signature certA = new Signature(new byte[]{0x30, (byte) 0x82, 0x01, 0x0A, 0x11, 0x22, 0x33, 0x44});
        Signature certB = new Signature(new byte[]{0x30, (byte) 0x82, 0x01, 0x0A, 0x55, 0x66, 0x77, (byte) 0x88});

        PackageInfo installed = context.getPackageManager().getPackageInfo(pkgName, 0);
        installed.signatures = new Signature[]{certA};
        spm.installPackage(installed);

        File fakeApk = new File(UpdateApkProvider.Companion.updatesDir(context), "signed-api27.apk");
        assertTrue(fakeApk.getParentFile().exists() || fakeApk.getParentFile().mkdirs());
        try (FileOutputStream fos = new FileOutputStream(fakeApk)) {
            fos.write(new byte[]{0x50, 0x4B, 0x03, 0x04});
        }

        PackageInfo matchingArchive = new PackageInfo();
        matchingArchive.packageName = pkgName;
        matchingArchive.signatures = new Signature[]{certA};
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), matchingArchive);
        assertTrue(AppUpdater.verifyApkPackage(context, fakeApk));

        PackageInfo wrongCertArchive = new PackageInfo();
        wrongCertArchive.packageName = pkgName;
        wrongCertArchive.signatures = new Signature[]{certB};
        spm.setPackageArchiveInfo(fakeApk.getAbsolutePath(), wrongCertArchive);
        assertFalse(AppUpdater.verifyApkPackage(context, fakeApk));

        fakeApk.delete();
    }

    @Test
    public void parseSha256SumsAndGitHubAssetDigestWork() throws Exception {
        String shaArm64 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        String shaHap   = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
        String sums = "# checksums\n"
                + shaArm64.toUpperCase(java.util.Locale.ROOT) + "  AliceHub-c351b0c-arm64-v8a.apk\n"
                + shaHap + " *./AliceHub-c351b0c-ohos-unsigned.hap\n";

        assertEquals(shaArm64, UpdateCheck.parseSha256Sums(sums, "AliceHub-c351b0c-arm64-v8a.apk"));
        assertEquals(shaHap, UpdateCheck.parseSha256Sums(sums, "AliceHub-c351b0c-ohos-unsigned.hap"));
        assertNull(UpdateCheck.parseSha256Sums(sums, "Missing.apk"));

        JSONObject ghWithDigest = new JSONObject()
                .put("tag_name", "c351b0c")
                .put("name", "AliceHub c351b0c")
                .put("body", "Notes")
                .put("html_url", "https://github.com/TomorrowX6/AliceHub/releases/tag/c351b0c")
                .put("assets", new JSONArray()
                        .put(new JSONObject()
                                .put("name", "AliceHub-c351b0c-arm64-v8a.apk")
                                .put("size", 31_013_917L)
                                .put("digest", "sha256:" + shaArm64.toUpperCase(java.util.Locale.ROOT))
                                .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-arm64-v8a.apk"))
                        .put(new JSONObject()
                                .put("name", "SHA256SUMS.txt")
                                .put("browser_download_url", "https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/SHA256SUMS.txt")));
        UpdateCheck.ReleaseInfo parsed = UpdateCheck.INSTANCE.parseGitHubRelease(ghWithDigest);
        assertNotNull(parsed);
        assertEquals(shaArm64, parsed.getSha256());
        assertEquals("https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/SHA256SUMS.txt",
                UpdateCheck.INSTANCE.extractSha256SumsUrl(ghWithDigest));
    }
}
