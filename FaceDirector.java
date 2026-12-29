package jp.codex.lokikissquest;

/** Chooses and blends Loki's facial expression from the current scene state. */
final class FaceDirector {
    static final class Input {
        int stage, variant, hoverVariant = -1, intensity = 1;
        float flutter, kiss;
        boolean leaving, retreating, listening, speaking, declined;
        float voice, voiceRound;
    }

    final FaceRig.Pose pose = new FaceRig.Pose();
    private final FaceRig.Pose target = new FaceRig.Pose();
    private final java.util.Random rng = new java.util.Random();

    private long last, nextBlink, blinkAt = -1, nextGaze, nextMood, moodAt, stageAt;
    private boolean doubleBlink;
    private int lastStage = -1, mood;
    private float gazeTX, gazeTY, gazeX, gazeY;
    private float mouth, round;
    float headNod, headTilt;

    void update(long now, Input in) {
        if (last == 0) {
            last = now;
            nextBlink = now + 900;
            nextGaze = now + 600;
            nextMood = now + 1200;
            stageAt = now;
        }
        float dt = Math.min(0.25f, Math.max(0f, (now - last) / 1000f));
        last = now;
        if (in.stage != lastStage) {
            lastStage = in.stage;
            stageAt = now;
            if (in.stage == 1 || in.stage == 3) blinkAt = now;
        }
        float since = (now - stageAt) / 1000f;
        float t = now / 1000f;
        float fl = FaceRig.clamp(in.flutter, 0f, 1f);

        FaceRig.Pose g = target;
        g.close = 0.12f * fl;
        g.squint = 0.15f + 0.2f * fl;
        g.widen = 0f;
        g.brow = 0f;
        g.browInner = 0.1f * fl;
        g.smile = 0.25f + 0.3f * fl;
        g.open = 0f;
        g.pucker = 0f;
        g.round = 0f;
        g.blush = 0.15f + 0.6f * fl;
        float tilt = 0f;

        int style = in.hoverVariant >= 0 ? in.hoverVariant : in.variant;
        switch (in.stage) {
            case 0: {
                if (now >= nextMood) {
                    mood = 1 + (mood + rng.nextInt(3)) % 4;
                    moodAt = now;
                    nextMood = now + 2800 + rng.nextInt(2500);
                }
                float m = pulse((now - moodAt) / 1000f, 2.4f);
                if (mood == 1) { g.smile += 0.6f * m; g.squint += 0.45f * m; g.open += 0.1f * m; tilt = 0.8f * m; }
                else if (mood == 2) { g.brow += 0.9f * m; g.widen += 0.6f * m; g.open += 0.22f * m; g.round += 0.5f * m; }
                else if (mood == 3) { g.close += 0.3f * m; g.smile += 0.35f * m; g.brow -= 0.3f * m; tilt = -0.7f * m; }
                else if (mood == 4) { g.browInner += 0.6f * m; g.smile += 0.2f * m; g.blush += 0.3f * m; tilt = 0.5f * m; }
                if (in.hoverVariant >= 0) {
                    applyStyle(g, style, 0.7f);
                    g.brow += 0.25f;
                }
                break;
            }
            case 1: {
                float surprise = pulse(since, 0.9f);
                g.widen += 0.6f * surprise;
                g.brow += 0.8f * surprise;
                g.open += 0.2f * surprise;
                applyStyle(g, style, 1f);
                g.blush += 0.25f;
                tilt = 0.5f;
                if (in.declined) { g.smile = 0.05f; g.browInner = 0.7f; g.close = 0.25f; }
                break;
            }
            case 2:
            case 4:
            case 7: {
                float k = FaceRig.clamp(in.kiss, 0f, 1f);
                float power = in.intensity == 2 ? 1f : in.intensity == 0 ? 0.45f : 0.75f;
                float beat = 0.5f + 0.5f * (float) Math.sin(t * (in.intensity == 2 ? 9f : 6f));
                applyStyle(g, style, 1f - k * 0.5f);
                g.blush = Math.max(g.blush, 0.45f + 0.5f * k);
                if (in.leaving || in.retreating) {
                    g.close = 0.35f + 0.6f * k;
                    g.smile = 0.55f * (1f - k) + 0.2f;
                    g.pucker = 0.5f * k;
                    g.open = 0.15f * (1f - k);
                    g.browInner = 0.5f;
                } else {
                    float shutAt = style == 8 ? 0.75f : style == 1 ? 0.35f : 0.5f;
                    float shut = FaceRig.smooth(shutAt * 0.4f, shutAt + 0.25f, k);
                    g.close = Math.max(g.close, shut);
                    g.pucker = FaceRig.smooth(0.35f, 0.95f, k) * (0.65f + 0.35f * power * beat);
                    g.browInner = 0.25f + 0.55f * k * power;
                    g.smile *= 1f - k;
                    g.squint = 0.3f * k;
                    if (style == 8 && k < 0.8f) { g.smile = 0.7f; g.close = 0.3f; }
                    if (style == 9) g.open = 0.25f * (0.5f + 0.5f * (float) Math.sin(t * 3f)) * (1f - g.pucker);
                    if (in.stage == 4) {
                        // Peek open now and then while waiting for the next choice.
                        float peek = pulse((since % 6f) - 3.5f, 1.4f);
                        g.close = 1f - 0.65f * peek;
                        g.pucker *= 1f - 0.6f * peek;
                        g.smile = 0.4f * peek;
                    }
                }
                break;
            }
            case 3: {
                float settle = FaceRig.smooth(0f, 1.5f, since);
                g.close = 0.7f - 0.45f * settle;
                g.smile = 0.35f + 0.5f * settle;
                g.squint = 0.5f;
                g.blush = 0.9f;
                g.browInner = 0.45f * (1f - settle) + 0.15f;
                g.open = 0.18f * (1f - settle);
                tilt = 0.7f;
                break;
            }
            case 5:
            case 6:
            case 8: {
                g.smile = 0.8f;
                g.squint = 0.55f;
                g.close = 0.2f;
                g.blush = 0.6f + 0.3f * fl;
                g.brow = 0.2f;
                tilt = 0.6f;
                break;
            }
            default:
                break;
        }

        if (in.listening) {
            g.brow += 0.5f;
            g.widen = Math.max(g.widen, 0.35f);
            g.close *= 0.5f;
            tilt = 0.8f;
        }

        // Lip sync.
        float wantMouth = in.speaking ? in.voice : 0f;
        if (g.pucker > 0.4f) wantMouth *= 0.25f;
        float rate = wantMouth > mouth ? 28f : 16f;
        mouth += (wantMouth - mouth) * (1f - (float) Math.exp(-rate * dt));
        round += ((in.speaking ? in.voiceRound : 0f) - round) * (1f - (float) Math.exp(-12f * dt));
        if (in.speaking) {
            g.brow += 0.25f * mouth;
            g.smile *= 0.75f;
        }

        float k = 1f - (float) Math.exp(-(in.stage == 2 || in.stage == 4 ? 16f : 7f) * dt);
        pose.close += (g.close - pose.close) * k;
        pose.squint += (g.squint - pose.squint) * k;
        pose.widen += (g.widen - pose.widen) * k;
        pose.brow += (g.brow - pose.brow) * k;
        pose.browInner += (g.browInner - pose.browInner) * k;
        pose.smile += (g.smile - pose.smile) * k;
        pose.pucker += (g.pucker - pose.pucker) * (1f - (float) Math.exp(-12f * dt));
        pose.blush += (g.blush - pose.blush) * (1f - (float) Math.exp(-2f * dt));
        baseOpen += (g.open - baseOpen) * k;
        pose.open = Math.max(baseOpen, mouth * 0.95f);
        pose.round = in.speaking ? round * 0.8f : g.round;
        headTilt += (tilt - headTilt) * (1f - (float) Math.exp(-3f * dt));
        headNod = mouth;

        // Gaze wanders, and looks toward the menu while a choice is hovered.
        if (now >= nextGaze) {
            nextGaze = now + 900 + rng.nextInt(2200);
            if (rng.nextFloat() < 0.45f) { gazeTX = 0f; gazeTY = 0f; }
            else { gazeTX = rng.nextFloat() * 1.6f - 0.8f; gazeTY = rng.nextFloat() * 1.2f - 0.6f; }
        }
        float gx = gazeTX, gy = gazeTY;
        if (in.hoverVariant >= 0) {
            // Glance at the menu, then back to the user.
            boolean glance = (now / 1400) % 2 == 0;
            gx = glance ? 0.9f : 0f;
            gy = glance ? 0.4f : 0f;
        }
        if (in.speaking || in.listening || in.stage == 2 || in.stage == 4) { gx *= 0.3f; gy *= 0.3f; }
        if (in.stage == 3 && since < 1.2f) gy = 0.8f;
        float gk = 1f - (float) Math.exp(-18f * dt);
        gazeX += (gx - gazeX) * gk;
        gazeY += (gy - gazeY) * gk;
        pose.gazeX = gazeX;
        pose.gazeY = gazeY;

        // Blinks.
        if (blinkAt < 0 && now >= nextBlink) blinkAt = now;
        float blink = 0f;
        if (blinkAt >= 0) {
            float b = (now - blinkAt) / 1000f;
            if (b < 0.08f) blink = 0.4f + 0.6f * b / 0.08f;
            else if (b < 0.18f) blink = 1f;
            else if (b < 0.32f) blink = 1f - (b - 0.18f) / 0.14f;
            else {
                blinkAt = -1;
                if (!doubleBlink && rng.nextFloat() < 0.18f) { doubleBlink = true; nextBlink = now + 120; }
                else { doubleBlink = false; nextBlink = now + 2200 + rng.nextInt(3200); }
            }
        }
        shown.close = Math.max(pose.close, blink);
        shown.squint = pose.squint;
        shown.widen = pose.widen * (1f - blink);
        shown.gazeX = pose.gazeX;
        shown.gazeY = pose.gazeY;
        shown.brow = pose.brow - 0.15f * blink;
        shown.browInner = pose.browInner;
        float breath = 0.5f + 0.5f * (float) Math.sin(t * 1.6f);
        shown.smile = pose.smile + 0.05f * (float) Math.sin(t * 0.7f);
        shown.open = Math.max(pose.open, in.speaking ? 0f : 0.05f * breath * (0.4f + fl));
        shown.pucker = pose.pucker;
        shown.round = pose.round;
        shown.blush = pose.blush;
    }

    final FaceRig.Pose shown = new FaceRig.Pose();
    private float baseOpen;

    private static void applyStyle(FaceRig.Pose g, int style, float w) {
        switch (style) {
            case 0: g.smile += 0.35f * w; g.squint += 0.2f * w; break;          // light
            case 1: g.widen += 0.45f * w; g.brow += 0.5f * w; g.open += 0.15f * w; break; // bold
            case 2: g.close += 0.18f * w; g.smile += 0.2f * w; g.blush += 0.15f * w; break; // long
            case 3: g.smile += 0.3f * w; g.brow += 0.3f * w; break;              // tilt
            case 4: g.browInner += 0.35f * w; g.smile += 0.15f * w; g.close += 0.1f * w; break; // accept
            case 5: g.close += 0.25f * w; g.blush += 0.3f * w; g.open += 0.12f * w; g.browInner += 0.3f * w; break; // deep
            case 8: g.smile += 0.45f * w; g.close += 0.2f * w; g.brow -= 0.25f * w; break; // tease
            case 9: g.open += 0.2f * w; g.round += 0.4f * w; g.blush += 0.25f * w; g.close += 0.15f * w; break; // breath
            default: break;
        }
    }

    private static float pulse(float t, float len) {
        if (t <= 0f || t >= len) return 0f;
        return FaceRig.smooth(0f, len * 0.3f, t) * (1f - FaceRig.smooth(len * 0.65f, len, t));
    }
}
