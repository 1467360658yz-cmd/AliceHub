package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;

import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;

import java.lang.reflect.Method;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w810dp-h381dp-land-480dpi")
@ConscryptMode(ConscryptMode.Mode.OFF)
public class ItemPickerScrollLayoutTest {

    private static ScrollView findFirstScrollView(View v) {
        if (v instanceof ScrollView) return (ScrollView) v;
        if (v instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) v;
            for (int i = 0; i < vg.getChildCount(); i++) {
                ScrollView found = findFirstScrollView(vg.getChildAt(i));
                if (found != null) return found;
            }
        }
        return null;
    }

    private static JSONObject makeDohnaItemsState(int count) throws Exception {
        JSONArray arr = new JSONArray();
        for (int i = 1; i <= count; i++) {
            JSONObject item = new JSONObject();
            item.put("id", "item_" + i);
            item.put("itemId", i);
            item.put("name", i == count ? "Vamp徽章" : (i == count - 1 ? "Virus徽章" : ("测试物品" + i)));
            item.put("desc", "强化怒气技能\n增益持续+2回合");
            item.put("category", "badge");
            item.put("type", 0);
            item.put("count", i <= 16 ? 1 : 0);
            item.put("maxCount", 99);
            item.put("stackable", true);
            arr.put(item);
        }
        JSONObject root = new JSONObject();
        root.put("inGame", true);
        root.put("modItems", arr);
        return root;
    }

    @Test
    public void landscapeItemPickerNeverClipsBottomItem() throws Exception {
        try (ActivityController<Activity> c = Robolectric.buildActivity(Activity.class).create().start().resume()) {
            Activity activity = c.get();
            activity.setTheme(R.style.AppTheme);

            // Simulate a 2633x1240 landscape phone (480dpi / 3.0 density -> 1240px tall).
            activity.getResources().getDisplayMetrics().widthPixels = 2633;
            activity.getResources().getDisplayMetrics().heightPixels = 1240;

            FloatingModifierOverlay overlay = new FloatingModifierOverlay(activity);
            Method showItems = FloatingModifierOverlay.class.getDeclaredMethod(
                    "showSrItemsDialog", JSONObject.class);
            showItems.setAccessible(true);
            showItems.invoke(overlay, makeDohnaItemsState(135));

            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull("Expected item picker dialog", dlg);
            ViewGroup custom = dlg.findViewById(android.R.id.custom);
            assertNotNull("Expected custom view container", custom);
            assertEquals(1, custom.getChildCount());
            View root = custom.getChildAt(0);
            ScrollView listScroll = findFirstScrollView(root);
            assertNotNull("Expected ScrollView inside item picker", listScroll);
            LinearLayout listContainer = (LinearLayout) listScroll.getChildAt(0);
            assertEquals("Expected all 135 item cards", 135, listContainer.getChildCount());

            // Simulate AlertDialog's constrained customPanel height in 1240px landscape (~720px left after title & buttons).
            int availableW = 1400;
            int availableH = 720;
            root.measure(
                    View.MeasureSpec.makeMeasureSpec(availableW, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(availableH, View.MeasureSpec.AT_MOST)
            );
            root.layout(0, 0, root.getMeasuredWidth(), root.getMeasuredHeight());

            assertTrue(
                    "Root height (" + root.getMeasuredHeight() + ") must fit within customPanel (" + availableH + ")",
                    root.getMeasuredHeight() <= availableH
            );
            assertTrue(
                    "ScrollView bottom (" + listScroll.getBottom() + ") must not clip past root height (" + root.getMeasuredHeight() + ")",
                    listScroll.getBottom() <= root.getMeasuredHeight()
            );
            assertTrue("ScrollView must have positive visible height", listScroll.getHeight() > 0);

            int viewportH = listScroll.getHeight() - listScroll.getPaddingTop() - listScroll.getPaddingBottom();
            int contentH = listContainer.getHeight();
            assertTrue("Content must be taller than viewport so scrolling is active", contentH > viewportH);

            int maxScrollY = Math.max(0, contentH - viewportH);
            listScroll.scrollTo(0, maxScrollY);
            assertEquals("ScrollView must scroll all the way to maxScrollY", maxScrollY, listScroll.getScrollY());

            View lastCard = listContainer.getChildAt(134);
            int lastCardBottomInViewport = lastCard.getBottom() - listScroll.getScrollY();
            assertTrue(
                    "Last item (#135 Vamp徽章) bottom (" + lastCardBottomInViewport + ") must be fully inside ScrollView viewport (" + viewportH + ")",
                    lastCardBottomInViewport <= viewportH
            );

            // Also verify shrinking further (e.g. IME soft keyboard open in landscape -> 460px left).
            int imeAvailableH = 460;
            root.measure(
                    View.MeasureSpec.makeMeasureSpec(availableW, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(imeAvailableH, View.MeasureSpec.AT_MOST)
            );
            root.layout(0, 0, root.getMeasuredWidth(), root.getMeasuredHeight());
            assertTrue(
                    "With IME open, ScrollView bottom (" + listScroll.getBottom() + ") must still stay inside root (" + root.getMeasuredHeight() + ")",
                    listScroll.getBottom() <= root.getMeasuredHeight() && root.getMeasuredHeight() <= imeAvailableH
            );

            dlg.dismiss();
        }
    }
}
