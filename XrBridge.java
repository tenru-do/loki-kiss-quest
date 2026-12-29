package jp.codex.lokikissquest;

import android.app.Activity;
import android.graphics.Bitmap;
import android.util.Log;

final class XrBridge {
    private static final String TAG = "LokiKissQuest";
    private static boolean loaded;

    interface Host {
        Bitmap renderXrFrame(int width, int height);
        Bitmap renderXrUi(int width, int height);
        Bitmap renderXrDepth();
        void onXrPointer(float x, float y, int action);
        float xrDistance();
        float xrKissClose();
        float xrHeat();
        float xrSpeaking();
        float xrFaceOffset();
        float xrFaceShift();
        void onXrReady();
        void onXrFailed(String reason);
    }

    static synchronized boolean load() {
        if (loaded) return true;
        try {
            System.loadLibrary("openxr_loader");
            System.loadLibrary("loki_xr");
            loaded = true;
            return true;
        } catch (Throwable t) {
            Log.i(TAG, "xr native load failed " + t);
            return false;
        }
    }

    static native boolean start(Activity activity, Host host);
    static native void stop();
}
