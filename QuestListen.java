package jp.codex.lokikissquest;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.speech.RecognitionListener;
import android.speech.RecognizerIntent;
import android.speech.SpeechRecognizer;
import android.util.Log;
import java.util.ArrayList;

/** Quest Japanese speech recognition for optional voice commands. */
final class QuestListen implements RecognitionListener {
    private static final String TAG = "LokiKissQuest";

    interface Host {
        void onListenStatus(String status);
        void onVoiceCommand(String transcript);
    }

    private final Activity activity;
    private final Host host;
    private SpeechRecognizer recognizer;
    private boolean listening;

    QuestListen(Activity activity, Host host) {
        this.activity = activity;
        this.host = host;
    }

    boolean isListening() {
        return listening;
    }

    void toggle() {
        if (listening) {
            stop();
            return;
        }
        start();
    }

    void start() {
        if (!SpeechRecognizer.isRecognitionAvailable(activity)) {
            host.onListenStatus("音声認識なし");
            return;
        }
        if (activity.checkSelfPermission("android.permission.RECORD_AUDIO")
                != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            host.onListenStatus("マイク許可が必要");
            activity.requestPermissions(new String[]{"android.permission.RECORD_AUDIO"}, 31);
            return;
        }
        stopRecognizer();
        recognizer = SpeechRecognizer.createSpeechRecognizer(activity);
        recognizer.setRecognitionListener(this);
        Intent intent = new Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH);
        intent.putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM);
        intent.putExtra(RecognizerIntent.EXTRA_LANGUAGE, "ja-JP");
        intent.putExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, false);
        intent.putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 1);
        listening = true;
        host.onListenStatus("聞いています");
        recognizer.startListening(intent);
    }

    void stop() {
        listening = false;
        if (recognizer != null) {
            try { recognizer.stopListening(); } catch (Exception ignored) {}
        }
        host.onListenStatus("音声待機");
    }

    void shutdown() {
        listening = false;
        stopRecognizer();
    }

    private void stopRecognizer() {
        if (recognizer == null) return;
        try { recognizer.cancel(); } catch (Exception ignored) {}
        try { recognizer.destroy(); } catch (Exception ignored) {}
        recognizer = null;
    }

    @Override public void onReadyForSpeech(Bundle params) {}
    @Override public void onBeginningOfSpeech() {}
    @Override public void onRmsChanged(float rmsdB) {}
    @Override public void onBufferReceived(byte[] buffer) {}
    @Override public void onEndOfSpeech() {}
    @Override public void onEvent(int eventType, Bundle params) {}

    @Override public void onPartialResults(Bundle partialResults) {}

    @Override public void onResults(Bundle results) {
        listening = false;
        ArrayList<String> texts = results == null ? null
                : results.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION);
        String said = texts == null || texts.isEmpty() ? "" : texts.get(0);
        if (said == null || said.trim().isEmpty()) {
            host.onListenStatus("聞き取れませんでした");
            return;
        }
        host.onListenStatus("認識: " + said.trim());
        host.onVoiceCommand(said.trim());
    }

    @Override public void onError(int error) {
        listening = false;
        Log.w(TAG, "speech recognition error=" + error);
        if (error == SpeechRecognizer.ERROR_NO_MATCH || error == SpeechRecognizer.ERROR_SPEECH_TIMEOUT) {
            host.onListenStatus("聞き取れませんでした");
        } else if (error == SpeechRecognizer.ERROR_INSUFFICIENT_PERMISSIONS) {
            host.onListenStatus("マイク許可が必要");
        } else if (error == SpeechRecognizer.ERROR_NETWORK || error == SpeechRecognizer.ERROR_NETWORK_TIMEOUT) {
            host.onListenStatus("音声認識に通信が必要");
        } else {
            host.onListenStatus("音声認識エラー");
        }
    }
}
