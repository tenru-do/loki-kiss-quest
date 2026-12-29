package jp.codex.lokikissquest;

import android.content.res.AssetManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;

import java.io.BufferedReader;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.util.HashMap;

/** Full-body Loki built from the portrait art, with interchangeable expression heads. */
final class FullBody {
    static final String[] HEADS = {
            "idle0", "idle1", "idle2", "idle3", "accept", "melt", "meltb", "after", "mid",
            "soft", "hard", "tease", "taken", "takenb", "startled", "from", "lip0", "lip1"};

    final Bitmap body;
    Bitmap legL, legR, armL, armR, slitBack;
    Bitmap dTorso, dLegL, dLegR, dArmL, dArmR;
    final int patchX, patchY, patchW, patchH;
    final float originX, originY, unitPx;
    private final AssetManager assets;
    private final Canvas canvas;
    private final Paint copy = new Paint();
    private final HashMap<String, Bitmap> heads = new HashMap<>();
    private final java.util.concurrent.ConcurrentHashMap<String, FaceRig> rigs = new java.util.concurrent.ConcurrentHashMap<>();
    private String current = "idle0", previous;
    private long changedAt;
    private boolean settled = true;

    private FullBody(AssetManager assets, Bitmap body, float[] l) {
        this.assets = assets;
        this.body = body;
        patchX = (int) l[0];
        patchY = (int) l[1];
        patchW = (int) l[2];
        patchH = (int) l[3];
        originX = l[4];
        originY = l[5];
        unitPx = l[6] * FaceRig.UNIT;
        canvas = new Canvas(body);
        copy.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.SRC));
    }

    static FullBody load(AssetManager assets) {
        try {
            String line;
            try (BufferedReader r = new BufferedReader(new InputStreamReader(assets.open("fb-layout.txt")))) {
                line = r.readLine();
            }
            String[] parts = line.trim().split("\\s+");
            float[] l = new float[parts.length];
            for (int i = 0; i < parts.length; i++) l[i] = Float.parseFloat(parts[i]);
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inMutable = true;
            o.inPreferredConfig = Bitmap.Config.ARGB_8888;
            Bitmap b;
            try (InputStream in = assets.open("fb-body.png")) {
                b = BitmapFactory.decodeStream(in, null, o);
            }
            if (b == null) return null;
            if (!b.isMutable()) b = b.copy(Bitmap.Config.ARGB_8888, true);
            FullBody fb = new FullBody(assets, b, l);
            try (InputStream in = assets.open("fb-leg-l.png")) { fb.legL = BitmapFactory.decodeStream(in); }
            try (InputStream in = assets.open("fb-leg-r.png")) { fb.legR = BitmapFactory.decodeStream(in); }
            try (InputStream in = assets.open("fb-arm-l.png")) { fb.armL = BitmapFactory.decodeStream(in); }
            try (InputStream in = assets.open("fb-arm-r.png")) { fb.armR = BitmapFactory.decodeStream(in); }
            try (InputStream in = assets.open("fb-slit.png")) { fb.slitBack = BitmapFactory.decodeStream(in); }
            try {
                fb.dTorso = depth(assets, "torso");
                fb.dLegL = depth(assets, "leg-l");
                fb.dLegR = depth(assets, "leg-r");
                fb.dArmL = depth(assets, "arm-l");
                fb.dArmR = depth(assets, "arm-r");
            } catch (Exception e) {
                fb.dTorso = null;
                android.util.Log.w("LokiKissQuest", "depth maps missing", e);
            }
            for (String h : HEADS) fb.head(h);
            fb.rig("idle0");
            Thread warm = new Thread(() -> {
                for (String h : HEADS) if (rigged(h) && fb.rigs.get(h) == null) fb.buildRig(h);
            }, "face-rig-warm");
            warm.setDaemon(true);
            warm.start();
            return fb;
        } catch (Exception e) {
            android.util.Log.w("LokiKissQuest", "full body load failed", e);
            return null;
        }
    }

    private static Bitmap depth(AssetManager assets, String name) throws java.io.IOException {
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inPreferredConfig = Bitmap.Config.ARGB_8888;
        try (InputStream in = assets.open("fb-d-" + name + ".png")) {
            Bitmap b = BitmapFactory.decodeStream(in, null, o);
            if (b == null) throw new java.io.IOException(name);
            return b;
        }
    }

    private Bitmap head(String name) {
        Bitmap b = heads.get(name);
        if (b != null) return b;
        try (InputStream in = assets.open("fb-head-" + name + ".png")) {
            b = BitmapFactory.decodeStream(in);
        } catch (Exception e) {
            b = null;
        }
        if (b != null) heads.put(name, b);
        return b;
    }

    /** Heads whose eyes are open and aligned with the rig landmarks. */
    static boolean rigged(String name) {
        switch (name) {
            case "idle0": case "idle1": case "idle2": case "idle3":
            case "accept": case "melt": case "meltb": case "after":
            case "mid": case "soft": case "hard":
                return true;
            default:
                return false;
        }
    }

    FaceRig readyRig(String name) { return rigs.get(name); }

    FaceRig rig(String name) {
        if (!rigged(name)) return null;
        FaceRig r = rigs.get(name);
        if (r != null) return r;
        return buildRig(name);
    }

    private FaceRig buildRig(String name) {
        Bitmap h = head(name);
        if (h == null) return null;
        int w = h.getWidth(), hh = h.getHeight();
        int[] px = new int[w * hh];
        h.getPixels(px, 0, w, 0, 0, w, hh);
        FaceRig r = new FaceRig(px, w, hh, originX - patchX, originY - patchY, unitPx);
        rigs.put(name, r);
        return r;
    }

    String current() { return current; }

    /** Switches to a head and cross-fades from the previous one. Returns the fade progress. */
    float show(String name, long now, float fadeMs) {
        if (head(name) == null) name = "idle0";
        if (!name.equals(current)) {
            previous = current;
            current = name;
            changedAt = now;
            settled = false;
        }
        if (settled) return 1f;
        float t = fadeMs <= 0 ? 1f : Math.min(1f, (now - changedAt) / fadeMs);
        Bitmap next = head(current), prev = previous == null ? null : head(previous);
        if (prev == null || t >= 1f) {
            canvas.drawBitmap(next, patchX, patchY, copy);
            settled = true;
            return 1f;
        }
        int n = patchW * patchH;
        if (mixA == null) {
            mixA = new int[n];
            mixB = new int[n];
        }
        prev.getPixels(mixA, 0, patchW, 0, 0, patchW, patchH);
        next.getPixels(mixB, 0, patchW, 0, 0, patchW, patchH);
        int k = Math.round(t * 256), ik = 256 - k;
        for (int i = 0; i < n; i++) {
            int a = mixA[i], b = mixB[i];
            if (a == b) continue;
            int aa = a >>> 24, ba = b >>> 24;
            int wa = aa * ik, wb = ba * k, sum = wa + wb;
            if (sum == 0) { mixA[i] = 0; continue; }
            int wa2 = wa >> 4, wb2 = wb >> 4, s2 = Math.max(1, wa2 + wb2);
            int r = (((a >> 16) & 255) * wa2 + ((b >> 16) & 255) * wb2) / s2;
            int g = (((a >> 8) & 255) * wa2 + ((b >> 8) & 255) * wb2) / s2;
            int bl = ((a & 255) * wa2 + (b & 255) * wb2) / s2;
            mixA[i] = ((sum >> 8) << 24) | (r << 16) | (g << 8) | bl;
        }
        body.setPixels(mixA, 0, patchW, patchX, patchY, patchW, patchH);
        return t;
    }

    private int[] mixA, mixB;
}
