package gg.warpzone.q3a;

import android.content.Context;
import android.os.Build;

import java.io.OutputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * Problem reports of the Java side to the Warpzone server (POST /api/v1/feedback; the engine reports
 * its own crashes through libwarpzone). Fire and forget, never blocks the player.
 */
final class Reports {
    private static final String FEEDBACK_URL = "https://warpzone.gg/api/v1/feedback";

    private Reports() { }

    static String stack(Throwable t) {
        StringWriter w = new StringWriter();
        t.printStackTrace(new PrintWriter(w));
        return w.toString();
    }

    static String client() {
        return "android (" + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ")";
    }

    private static String esc(String s) {
        StringBuilder b = new StringBuilder();
        for (char c : s.toCharArray()) {
            if (c == '"' || c == '\\') b.append('\\').append(c);
            else if (c == '\n') b.append("\\n");
            else if (c < 0x20) b.append(' ');
            else b.append(c);
        }
        return b.toString();
    }

    private static String body(String kind, String title, String detail) {
        if (title.length() > 150) title = title.substring(0, 150);
        if (detail.length() > 15000) detail = detail.substring(0, 15000);
        return "{\"game\":\"quake-iii-arena\",\"kind\":\"" + kind + "\",\"title\":\"" + esc(title)
            + "\",\"detail\":\"" + esc(detail) + "\",\"version\":\"" + esc(BuildInfo.VERSION)
            + "\",\"client\":\"" + esc(client()) + "\"}";
    }

    static void send(Context c, final String title, final String detail) {
        final String b = body("bug", title, detail);
        new Thread(() -> post(b), "report").start();
    }

    private static void post(String body) {
        try {
            HttpURLConnection h = (HttpURLConnection) new URL(FEEDBACK_URL).openConnection();
            h.setConnectTimeout(15000);
            h.setReadTimeout(15000);
            h.setDoOutput(true);
            h.setRequestMethod("POST");
            h.setRequestProperty("content-type", "application/json");
            try (OutputStream o = h.getOutputStream()) {
                o.write(body.getBytes("UTF-8"));
            }
            h.getResponseCode();
            h.disconnect();
        } catch (Exception ignored) {
        }
    }

    static final class Handler implements Thread.UncaughtExceptionHandler {
        private final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();

        Handler(Context c) { }

        @Override
        public void uncaughtException(Thread t, Throwable e) {
            final String b = body("crash", "Android crashed: " + e, stack(e));
            Thread s = new Thread(() -> post(b), "report");
            s.start();
            try { s.join(4000); } catch (InterruptedException ignored) { }
            if (prev != null) prev.uncaughtException(t, e);
        }
    }
}
