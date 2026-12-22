package gg.warpzone.q3a;

import android.content.pm.ActivityInfo;
import android.os.Build;
import android.os.Bundle;
import android.system.Os;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.util.ArrayList;

/**
 * The engine (Spearmint, libmain.so) through SDL. Runs in its own process ":game";
 * SetupActivity prepares the data and starts it with the launcher's extras.
 */
public class GameActivity extends SDLActivity {
    /**
     * The 3D view is rendered at most this many lines high (landscape) and the compositor scales
     * it up to the screen for free: native 1600p/1440p/1080p fill rate is what made phones and
     * tablets miss frames. Extra "warpzone.renderHeight" overrides it (0 = native).
     */
    static final int RENDER_HEIGHT = 720;

    private int renderWidth, renderHeight;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Thread.setDefaultUncaughtExceptionHandler(new Reports.Handler(this));
        try {
            // the engine finds its home like on Linux: $XDG_DATA_HOME/warpzone-q3a
            Os.setenv("XDG_DATA_HOME", SetupActivity.dataHome(this).getAbsolutePath(), true);
            Os.setenv("HOME", getFilesDir().getAbsolutePath(), true);
            Os.setenv("WARPZONE_HOME", new File(getFilesDir(), "warpzone").getAbsolutePath(), true);
            Os.setenv("TMPDIR", getCacheDir().getAbsolutePath(), true);
            Bundle x = getIntent().getExtras();
            String players = x != null ? x.getString("warpzone.players") : null;
            String identity = x != null ? x.getString("warpzone.identity") : null;
            // the launcher's common settings (volumes, language): libwarpzone reads <home>/settings.json
            String settings = x != null ? x.getString("warpzone.settings") : null;
            if (settings != null && settings.startsWith("{")) {
                File home = new File(getFilesDir(), "warpzone");
                home.mkdirs();
                try (java.io.FileOutputStream o = new java.io.FileOutputStream(new File(home, "settings.json"))) {
                    o.write(settings.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                }
            }
            if (players != null && !players.isEmpty()) {
                Os.setenv("WZ_LAUNCHER_PLAYERS", players, true);
            } else if (identity != null && !identity.isEmpty()) {
                Os.setenv("WZ_LAUNCHER_IDENTITY", identity, true);
            }
        } catch (Exception e) {
            Reports.send(this, "Android GameActivity setenv failed: " + e, Reports.stack(e));
        }
        super.onCreate(savedInstanceState);
        try {
            setupDisplay();
        } catch (Exception e) {
            Reports.send(this, "Android GameActivity display setup failed: " + e, Reports.stack(e));
        }
    }

    /** 60 Hz on phones with faster screens, and the render size (see RENDER_HEIGHT). */
    private void setupDisplay() {
        Display display = ((WindowManager) getSystemService(WINDOW_SERVICE)).getDefaultDisplay();
        if (Build.VERSION.SDK_INT >= 23) {
            // the game paces itself with vsync: on a 90/120 Hz screen it would try to render 90/120
            // frames a second and judder between rates; a locked 60 is smooth and half the work
            Display.Mode cur = display.getMode();
            Display.Mode best = null;
            for (Display.Mode m : display.getSupportedModes()) {
                if (m.getPhysicalWidth() != cur.getPhysicalWidth() || m.getPhysicalHeight() != cur.getPhysicalHeight()) {
                    continue;
                }
                if (m.getRefreshRate() < 59f) {
                    continue;
                }
                if (best == null || m.getRefreshRate() < best.getRefreshRate()) {
                    best = m;
                }
            }
            if (best != null) {
                WindowManager.LayoutParams lp = getWindow().getAttributes();
                lp.preferredDisplayModeId = best.getModeId();
                lp.preferredRefreshRate = best.getRefreshRate();
                getWindow().setAttributes(lp);
            }
        }
        DisplayMetrics dm = new DisplayMetrics();
        display.getRealMetrics(dm);
        int longSide = Math.max(dm.widthPixels, dm.heightPixels);
        int shortSide = Math.min(dm.widthPixels, dm.heightPixels);
        int want = RENDER_HEIGHT;
        Bundle x = getIntent().getExtras();
        if (x != null && x.containsKey("warpzone.renderHeight")) {
            want = x.getInt("warpzone.renderHeight", RENDER_HEIGHT);
        }
        if (want > 0 && want < shortSide && mSurface != null) {
            renderHeight = want & ~1;
            renderWidth = (int) ((long) longSide * renderHeight / shortSide) & ~1;
            // always landscape (setOrientationBis), so the buffer is long side x short side
            mSurface.getHolder().setFixedSize(renderWidth, renderHeight);
            // the view still fills the screen (SurfaceView measures to the fixed size when wrapped)
            mSurface.setLayoutParams(new android.widget.RelativeLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.MATCH_PARENT, android.view.ViewGroup.LayoutParams.MATCH_PARENT));
            ((ScaledSurface) mSurface).setBufferSize(renderWidth, renderHeight);
        }
    }

    @Override
    protected org.libsdl.app.SDLSurface createSDLSurface(android.content.Context context) {
        return new ScaledSurface(context);
    }

    /**
     * SDL divides touch positions (view pixels) by the surface size, which is the smaller
     * render buffer here: scale the events into buffer pixels first, or every touch lands too
     * far right and down. (SDL sets its own touch listener again on resume, so this overrides
     * onTouch itself.)
     */
    static final class ScaledSurface extends org.libsdl.app.SDLSurface {
        private int bufferWidth, bufferHeight;

        ScaledSurface(android.content.Context context) {
            super(context);
        }

        void setBufferSize(int w, int h) {
            bufferWidth = w;
            bufferHeight = h;
        }

        @Override
        public boolean onTouch(android.view.View v, android.view.MotionEvent ev) {
            if (bufferWidth <= 0 || v.getWidth() <= 0 || v.getHeight() <= 0) {
                return super.onTouch(v, ev);
            }
            android.graphics.Matrix m = new android.graphics.Matrix();
            m.setScale((float) bufferWidth / v.getWidth(), (float) bufferHeight / v.getHeight());
            android.view.MotionEvent scaled = android.view.MotionEvent.obtain(ev);
            scaled.transform(m);
            boolean handled = super.onTouch(v, scaled);
            scaled.recycle();
            return handled;
        }
    }

    /**
     * Always landscape, either way round. SDL would otherwise follow the user's rotation lock
     * (portrait on most phones) once the engine opens its resizable window.
     */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    @Override
    protected String[] getArguments() {
        ArrayList<String> a = new ArrayList<>();
        String[][] sets = {
            { "fs_basepath", SetupActivity.baseDir(this).getAbsolutePath() },
            { "com_renderer", "opengl2" },
            { "r_preferOpenGLES", "1" },
            { "r_mode", renderHeight > 0 ? "-1" : "-2" },
            { "r_customwidth", Integer.toString(renderWidth) },
            { "r_customheight", Integer.toString(renderHeight) },
            { "r_fullscreen", "1" },
        };
        for (String[] s : sets) {
            a.add("+set");
            a.add(s[0]);
            a.add(s[1]);
        }
        Bundle x = getIntent().getExtras();
        String[] args = x != null ? x.getStringArray("warpzone.args") : null;
        if (args != null) {
            for (String s : args) {
                a.add(s);
            }
        }
        return a.toArray(new String[0]);
    }
}
