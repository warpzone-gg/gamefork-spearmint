package gg.warpzone.q3a;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Launch activity (the launcher icon and the Warpzone launcher start this one).
 *
 * 1. Sends crash / fault reports the engine left in its home dir.
 * 2. Unpacks the game's own files (APK assets "base/") into files/base once per version.
 * 3. Downloads the free OpenArena data once (about 400 MB) unless it is there.
 * 4. Replaces a running game (process ":game") and starts GameActivity with the
 *    launcher's extras (warpzone.args, warpzone.players, warpzone.identity).
 */
public class SetupActivity extends Activity {
    static final String[] OA_URLS = {
        "https://download.tuxfamily.org/openarena/rel/088/openarena-0.8.8.zip",
        "https://sourceforge.net/projects/oarena/files/openarena-0.8.8.zip/download",
    };
    static final String[] OA_PAKS = {
        "pak0.pk3", "pak1-maps.pk3", "pak2-players.pk3", "pak2-players-mature.pk3",
        "pak4-textures.pk3", "pak5-TA.pk3", "pak6-misc.pk3", "pak6-patch085.pk3",
        "pak6-patch088.pk3",
    };
    static final long OA_ZIP_SIZE = 425189255L;

    private TextView status;
    private ProgressBar bar;
    private Button retry;
    private final Handler ui = new Handler(Looper.getMainLooper());

    /** The engine's home: the same layout as on Linux (XDG_DATA_HOME/warpzone-q3a). */
    static File dataHome(Context c) {
        File ext = c.getExternalFilesDir(null);
        return ext != null ? ext : c.getFilesDir();
    }

    static File gameHome(Context c) {
        return new File(dataHome(c), "warpzone-q3a");
    }

    static File baseDir(Context c) {
        return new File(c.getFilesDir(), "base");
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Thread.setDefaultUncaughtExceptionHandler(new Reports.Handler(this));
        buildUi();
        go(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        go(intent);
    }

    private void buildUi() {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        l.setBackgroundColor(Color.rgb(16, 16, 20));
        l.setPadding(64, 64, 64, 64);
        TextView title = new TextView(this);
        title.setText("Quake III Arena");
        title.setTextColor(Color.rgb(220, 60, 40));
        title.setTextSize(28);
        title.setGravity(Gravity.CENTER);
        status = new TextView(this);
        status.setTextColor(Color.LTGRAY);
        status.setTextSize(16);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, 32, 0, 32);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        retry = new Button(this);
        retry.setText("Try again");
        retry.setVisibility(View.GONE);
        retry.setOnClickListener(v -> go(getIntent()));
        l.addView(title);
        l.addView(status);
        l.addView(bar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 24));
        l.addView(retry);
        setContentView(l);
    }

    private void show(final String text, final double fraction) {
        ui.post(() -> {
            status.setText(text);
            bar.setProgress((int) (fraction * 1000));
        });
    }

    private void go(final Intent intent) {
        retry.setVisibility(View.GONE);
        killGame();
        new Thread(() -> {
            try {
                unpackBase();
                if (!haveOpenArena()) {
                    downloadOpenArena();
                }
                ui.post(() -> startGame(intent));
            } catch (final Exception e) {
                ui.post(() -> {
                    status.setText("Could not get the game data: " + e.getMessage()
                        + "\n\nCheck the internet connection and try again.");
                    retry.setVisibility(View.VISIBLE);
                    retry.requestFocus();
                });
                if (!(e instanceof IOException)) {
                    Reports.send(this, "Android setup failed: " + e, Reports.stack(e));
                }
            }
        }, "setup").start();
    }

    /** A running game is replaced: the launcher may hand over new arguments (room, players). */
    private void killGame() {
        ActivityManager am = (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
        if (am == null || am.getRunningAppProcesses() == null) {
            return;
        }
        for (ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses()) {
            if (p.processName.equals(getPackageName() + ":game")) {
                Process.killProcess(p.pid);
            }
        }
    }

    private void startGame(Intent from) {
        Intent i = new Intent(this, GameActivity.class);
        Bundle extras = from != null ? from.getExtras() : null;
        if (extras != null) {
            i.putExtras(extras);
        }
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
        startActivity(i);
        finish();
    }

    // ---- the game's own files (patch data, placeholders for the native modules)

    private void unpackBase() throws IOException {
        File base = baseDir(this);
        File stamp = new File(base, ".version");
        String want = BuildInfo.VERSION + "-" + BuildInfo.BUILD;
        if (stamp.exists() && want.equals(readText(stamp))) {
            return;
        }
        show("Preparing the game files…", 0);
        deleteTree(base);
        copyAssets(getAssets(), "base", base);
        writeText(stamp, want);
    }

    private void copyAssets(AssetManager am, String path, File dest) throws IOException {
        String[] list = am.list(path);
        if (list == null || list.length == 0) {
            dest.getParentFile().mkdirs();
            try (InputStream in = am.open(path); OutputStream out = new FileOutputStream(dest)) {
                copy(in, out, null, 0);
            }
            return;
        }
        dest.mkdirs();
        for (String name : list) {
            copyAssets(am, path + "/" + name, new File(dest, name));
        }
    }

    // ---- OpenArena data

    private boolean haveOpenArena() {
        File dir = new File(gameHome(this), "baseoa");
        for (String p : OA_PAKS) {
            if (!new File(dir, p).isFile()) {
                return false;
            }
        }
        return true;
    }

    private void downloadOpenArena() throws IOException {
        File home = gameHome(this);
        File dir = new File(home, "baseoa");
        dir.mkdirs();
        File zip = new File(home, "openarena-0.8.8.zip");
        IOException last = null;
        for (String url : OA_URLS) {
            try {
                if (zip.length() != OA_ZIP_SIZE) {
                    download(url, zip);
                }
                extract(zip, dir);
                zip.delete();
                if (haveOpenArena()) {
                    return;
                }
            } catch (IOException e) {
                last = e;
            }
            zip.delete();
        }
        throw last != null ? last : new IOException("OpenArena data incomplete");
    }

    private void download(String url, File dest) throws IOException {
        HttpURLConnection c = null;
        for (int redirects = 0; redirects < 8; redirects++) {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setInstanceFollowRedirects(false);
            c.setConnectTimeout(20000);
            c.setReadTimeout(30000);
            c.setRequestProperty("User-Agent", "Warpzone-Q3A/" + BuildInfo.VERSION);
            int code = c.getResponseCode();
            if (code >= 300 && code < 400 && c.getHeaderField("Location") != null) {
                url = new URL(new URL(url), c.getHeaderField("Location")).toString();
                c.disconnect();
                continue;
            }
            if (code != 200) {
                throw new IOException("HTTP " + code);
            }
            break;
        }
        long total = c.getContentLengthLong();
        if (total <= 0) {
            total = OA_ZIP_SIZE;
        }
        try (InputStream in = new BufferedInputStream(c.getInputStream());
             OutputStream out = new FileOutputStream(dest)) {
            copy(in, out, "Downloading the free OpenArena game data (once, about 400 MB)…", total);
        } finally {
            c.disconnect();
        }
        if (dest.length() != OA_ZIP_SIZE) {
            throw new IOException("download incomplete (" + dest.length() + " bytes)");
        }
    }

    private void extract(File zip, File dir) throws IOException {
        long total = zip.length(), done = 0;
        try (ZipInputStream z = new ZipInputStream(new BufferedInputStream(new FileInputStream(zip), 1 << 16))) {
            ZipEntry e;
            while ((e = z.getNextEntry()) != null) {
                String name = e.getName();
                int slash = name.lastIndexOf('/');
                String file = name.substring(slash + 1);
                if (!name.contains("baseoa/") || !file.endsWith(".pk3") || name.contains("..")) {
                    continue;
                }
                File tmp = new File(dir, file + ".part");
                try (OutputStream out = new FileOutputStream(tmp)) {
                    done += copy(z, out, null, 0);
                }
                if (!tmp.renameTo(new File(dir, file))) {
                    throw new IOException("cannot write " + file);
                }
                show("Unpacking the OpenArena game data… " + file, Math.min(1.0, (double) done / total));
            }
        }
    }

    private long copy(InputStream in, OutputStream out, String what, long total) throws IOException {
        byte[] buf = new byte[1 << 16];
        long n = 0, shown = 0;
        int r;
        while ((r = in.read(buf)) > 0) {
            out.write(buf, 0, r);
            n += r;
            if (what != null && n - shown > (1 << 20)) {
                shown = n;
                show(what + "\n" + (n >> 20) + " / " + (total >> 20) + " MB", (double) n / total);
            }
        }
        return n;
    }

    // ---- helpers

    static String readText(File f) throws IOException {
        try (InputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) f.length()];
            int n = 0, r;
            while (n < b.length && (r = in.read(b, n, b.length - n)) > 0) {
                n += r;
            }
            return new String(b, 0, n, "UTF-8");
        }
    }

    static void writeText(File f, String s) throws IOException {
        try (OutputStream out = new FileOutputStream(f)) {
            out.write(s.getBytes("UTF-8"));
        }
    }

    static void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null) {
            for (File k : kids) {
                deleteTree(k);
            }
        }
        f.delete();
    }
}
