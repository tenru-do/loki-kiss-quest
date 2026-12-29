package jp.codex.lokikissquest;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.media.PlaybackParams;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Locale;
import org.json.JSONArray;

/** Plays pre-generated Loki lines bundled in assets/voice. */
final class LineVoice {
    private static final String TAG = "LokiKissQuest";

    interface Host {
        void onVoiceStatus(String status);
        void onSpeakFinished();
    }

    private final Context context;
    private final Host host;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private MediaPlayer player;
    private int readyCount;
    private float[] envelope;
    private float[] brightness;
    private static final int ENV_MS = 20;

    LineVoice(Context context, Host host) {
        this.context = context.getApplicationContext();
        this.host = host;
    }

    void start() {
        readyCount = countBundled();
        setStatus(readyCount > 0 ? "音声 " + readyCount + "件" : "音声ファイル未同梱");
        Log.i(TAG, "bundled voice lines=" + readyCount);
        probeFirstAsset();
    }

    private void probeFirstAsset() {
        if (readyCount <= 0) return;
        try (InputStream index = context.getAssets().open("voice-index.json")) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = index.read(buf)) > 0) out.write(buf, 0, n);
            String name = new JSONArray(out.toString(StandardCharsets.UTF_8.name())).getString(0);
            String hash = name.endsWith(".wav") ? name.substring(0, name.length() - 4) : name;
            try (InputStream voice = openVoice(hash)) {
                int first = voice.read();
                Log.i(TAG, "voice asset open ok first=" + first);
            }
        } catch (Exception e) {
            Log.w(TAG, "voice asset open failed", e);
        }
    }

    boolean isReady() {
        return readyCount > 0;
    }

    void speak(String text) {
        speak(text, 1f, 1f, 1f);
    }

    void speak(String text, float speed, float pitch, float volume) {
        if (text == null || text.trim().isEmpty()) {
            finish();
            return;
        }
        String line = text.trim();
        File cached = cacheFile(line);
        try {
            if (!cached.exists() || cached.length() < 64) copyAsset(line, cached);
            playFile(cached, speed, pitch, volume);
        } catch (Exception e) {
            Log.w(TAG, "voice missing: " + line, e);
            setStatus("音声なし");
            finish();
        }
    }

    void stop() {
        stopPlayer();
    }

    boolean isPlaying() {
        return player != null;
    }

    /** Loudness of the line at the current playback position, 0..1. */
    float mouthLevel() {
        int i = envIndex();
        return i < 0 ? 0f : envelope[i];
    }

    /** 0 for bright vowels, 1 for darker rounded ones. */
    float mouthRound() {
        int i = envIndex();
        return i < 0 ? 0f : brightness[i];
    }

    private int envIndex() {
        if (player == null || envelope == null || envelope.length == 0) return -1;
        try {
            int pos = player.getCurrentPosition();
            int i = pos / ENV_MS;
            return i >= 0 && i < envelope.length ? i : -1;
        } catch (Exception e) {
            return -1;
        }
    }

    private void loadEnvelope(File file) {
        envelope = null;
        brightness = null;
        try {
            byte[] data = new byte[(int) file.length()];
            try (java.io.DataInputStream in = new java.io.DataInputStream(new java.io.FileInputStream(file))) {
                in.readFully(data);
            }
            java.nio.ByteBuffer bb = java.nio.ByteBuffer.wrap(data).order(java.nio.ByteOrder.LITTLE_ENDIAN);
            int channels = 1, rate = 48000, bits = 16, off = -1, len = 0;
            int p = 12;
            while (p + 8 <= data.length) {
                int size = bb.getInt(p + 4);
                String id = new String(data, p, 4, StandardCharsets.US_ASCII);
                if ("fmt ".equals(id)) {
                    channels = Math.max(1, bb.getShort(p + 10));
                    rate = Math.max(8000, bb.getInt(p + 12));
                    bits = bb.getShort(p + 22);
                } else if ("data".equals(id)) {
                    off = p + 8;
                    len = Math.min(size < 0 ? data.length : size, data.length - off);
                    break;
                }
                if (size < 0) break;
                p += 8 + size + (size & 1);
            }
            if (off < 0 || bits != 16) return;
            int frames = len / (2 * channels);
            int win = Math.max(1, rate * ENV_MS / 1000);
            int n = frames / win + 1;
            float[] env = new float[n];
            float[] zc = new float[n];
            float peak = 1e-4f;
            for (int k = 0; k < n; k++) {
                double sum = 0;
                int crossings = 0, prev = 0, cnt = 0;
                int end = Math.min(frames, (k + 1) * win);
                for (int f = k * win; f < end; f += 2) {
                    int s = bb.getShort(off + f * 2 * channels);
                    sum += (double) s * s;
                    if ((s >= 0) != (prev >= 0)) crossings++;
                    prev = s;
                    cnt++;
                }
                if (cnt == 0) continue;
                env[k] = (float) Math.sqrt(sum / cnt);
                zc[k] = crossings / (float) cnt;
                if (env[k] > peak) peak = env[k];
            }
            for (int k = 0; k < n; k++) {
                float v = env[k] / peak;
                v = Math.max(0f, (v - 0.06f) / 0.6f);
                env[k] = Math.min(1f, (float) Math.sqrt(v));
                zc[k] = Math.max(0f, Math.min(1f, 1f - (zc[k] - 0.04f) / 0.12f));
            }
            envelope = env;
            brightness = zc;
        } catch (Exception e) {
            envelope = null;
            brightness = null;
        }
    }

    void shutdown() {
        stopPlayer();
    }

    private void copyAsset(String line, File dest) throws Exception {
        InputStream in = openVoice(sha1(line));
        FileOutputStream out = new FileOutputStream(dest);
        try {
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        } finally {
            try { in.close(); } catch (Exception ignored) {}
            try { out.close(); } catch (Exception ignored) {}
        }
    }

    private void playFile(File file, float speed, float pitch, float volume) {
        stopPlayer();
        try {
            MediaPlayer next = new MediaPlayer();
            player = next;
            next.setAudioStreamType(AudioManager.STREAM_MUSIC);
            next.setDataSource(file.getAbsolutePath());
            next.setOnCompletionListener(mp -> ui.post(this::finish));
            next.setOnErrorListener((mp, what, extra) -> {
                Log.w(TAG, "voice player error what=" + what + " extra=" + extra);
                ui.post(this::finish);
                return true;
            });
            next.prepare();
            try {
                PlaybackParams params = new PlaybackParams();
                params.setSpeed(speed);
                params.setPitch(pitch);
                next.setPlaybackParams(params);
            } catch (Exception tone) {
                Log.w(TAG, "voice tone failed", tone);
            }
            next.setVolume(volume, volume);
            loadEnvelope(file);
            next.start();
            setStatus("読み上げ中");
            Log.i(TAG, "voice started bytes=" + file.length()
                    + " speed=" + speed + " pitch=" + pitch + " volume=" + volume);
        } catch (Exception e) {
            Log.w(TAG, "voice start failed", e);
            finish();
        }
    }

    private void finish() {
        stopPlayer();
        if (readyCount > 0) setStatus("音声 " + readyCount + "件");
        host.onSpeakFinished();
    }

    private void stopPlayer() {
        envelope = null;
        brightness = null;
        if (player == null) return;
        try { player.stop(); } catch (Exception ignored) {}
        try { player.release(); } catch (Exception ignored) {}
        player = null;
    }

    private int countBundled() {
        // aapt may omit a listable directory entry, so prefer the packaged index.
        try (InputStream in = context.getAssets().open("voice-index.json")) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            return new JSONArray(out.toString(StandardCharsets.UTF_8.name())).length();
        } catch (Exception ignored) {
        }
        try {
            String[] names = context.getAssets().list("voice");
            if (names == null) return 0;
            int n = 0;
            for (String name : names) if (name.endsWith(".wav")) n++;
            return n;
        } catch (Exception e) {
            return 0;
        }
    }

    private File cacheFile(String line) {
        return new File(context.getCacheDir(), "line-" + sha1(line) + ".wav");
    }

    static String sha1(String text) {
        try {
            byte[] hash = MessageDigest.getInstance("SHA-1").digest(text.getBytes("UTF-8"));
            StringBuilder sb = new StringBuilder();
            for (byte b : hash) sb.append(String.format(Locale.ROOT, "%02x", b & 255));
            return sb.toString();
        } catch (Exception e) {
            return Integer.toHexString(text.hashCode());
        }
    }

    private void setStatus(String next) {
        ui.post(() -> host.onVoiceStatus(next == null ? "" : next));
    }

    static boolean assetExists(Context context, String line) {
        AssetFileDescriptor fd = null;
        try {
            fd = openVoiceFd(context, sha1(line));
            return fd.getLength() > 64;
        } catch (Exception e) {
            return false;
        } finally {
            if (fd != null) try { fd.close(); } catch (Exception ignored) {}
        }
    }

    private InputStream openVoice(String hash) throws Exception {
        try {
            return context.getAssets().open("voice/" + hash + ".wav");
        } catch (Exception first) {
            // Windows aapt2 stores the folder separator as a backslash.
            return context.getAssets().open("voice\\" + hash + ".wav");
        }
    }

    private static AssetFileDescriptor openVoiceFd(Context context, String hash) throws Exception {
        try {
            return context.getAssets().openFd("voice/" + hash + ".wav");
        } catch (Exception first) {
            return context.getAssets().openFd("voice\\" + hash + ".wav");
        }
    }
}
