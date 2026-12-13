package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.RectF;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LauncherIconLayoutTest {
    private static final class RowHost extends FrameLayout {
        int requests;

        RowHost(Context context) {
            super(context);
            LayoutInflater.from(context).inflate(R.layout.launcher_item, this);
        }

        @Override public void requestLayout() {
            requests++;
            super.requestLayout();
        }

        void layoutRow() {
            measure(MeasureSpec.makeMeasureSpec(1080, MeasureSpec.EXACTLY),
                    MeasureSpec.makeMeasureSpec(1200, MeasureSpec.AT_MOST));
            layout(0, 0, getMeasuredWidth(), getMeasuredHeight());
            requests = 0;
        }
    }

    @Test public void recycledArtworkUpdatesFitCenterWithoutRelayingOutTheList() {
        RowHost host = new RowHost(RuntimeEnvironment.getApplication());
        ImageView icon = host.findViewById(R.id.icon);
        host.layoutRow();
        int size = icon.getWidth();
        assertTrue(size > 0);
        assertEquals(size, icon.getHeight());

        icon.setImageBitmap(Bitmap.createBitmap(80, 40, Bitmap.Config.ARGB_8888));
        RectF wide = new RectF(icon.getDrawable().getBounds());
        icon.getImageMatrix().mapRect(wide);
        assertEquals(size, wide.width(), 0.01f);
        assertEquals(size / 2f, wide.height(), 0.01f);

        icon.setImageDrawable(null);
        assertNull(icon.getDrawable());
        icon.setImageResource(R.drawable.ic_chevron_right);
        icon.setImageBitmap(Bitmap.createBitmap(32, 64, Bitmap.Config.ARGB_8888));
        RectF tall = new RectF(icon.getDrawable().getBounds());
        icon.getImageMatrix().mapRect(tall);
        assertEquals(size / 2f, tall.width(), 0.01f);
        assertEquals(size, tall.height(), 0.01f);
        assertEquals(0, host.requests);

        View frame = host.findViewById(R.id.icon_frame);
        frame.setPadding(4, 4, 4, 4);
        assertTrue(host.requests > 0);
        host.layoutRow();
        assertEquals(size - 8, icon.getWidth());
    }

    @Test public void contentSizedIconStillRequestsLayoutOnDecode() {
        RowHost host = new RowHost(RuntimeEnvironment.getApplication());
        ImageView icon = host.findViewById(R.id.icon);
        icon.getLayoutParams().width = ViewGroup.LayoutParams.WRAP_CONTENT;
        host.layoutRow();
        icon.setImageBitmap(Bitmap.createBitmap(48, 48, Bitmap.Config.ARGB_8888));
        assertTrue(host.requests > 0);
    }
}
