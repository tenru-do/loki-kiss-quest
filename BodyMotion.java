package jp.codex.lokikissquest;

/** Idle and kiss body animation: leg stances, weight shifts and arm gestures. */
final class BodyMotion {
    static final int LEG_TOP = 1020, LEG_H = 1370;
    static final int LEG_LX = 560, LEG_LW = 300, LEG_RX = 780, LEG_RW = 260;

    // Per stance: left knee, ankle, lift; right knee, ankle, lift; hip shift; front leg (1 = right).
    // Offsets are in pixels of the 1600x2400 body image.
    private static final float[][] STANCES = {
            {30, 50, 0, -80, -200, 8, -14, 1},     // 0 right leg crossed in front
            {0, 0, 0, 0, 0, 0, 0, 1},              // 1 feet apart
            {80, 200, 8, -30, -50, 0, 14, 0},      // 2 left leg crossed in front
            {10, 10, 0, 10, -50, 22, -12, 1},      // 3 weight on left, right knee relaxed
            {-10, 50, 22, -10, -10, 0, 12, 0},     // 4 weight on right, left knee relaxed
            {0, 0, 0, -30, -55, 14, -6, 1},        // 5 kiss: one foot forward
            {10, 20, 0, -10, -20, 0, 0, 1},        // 6 neutral
    };
    private static final int[] IDLE_ORDER = {0, 2, 3, 4, 0, 1, 2, 3};

    final float[] legs = new float[6];
    float hip, armL, armR, liftL, liftR, shoulder, bob, twist;
    boolean rightFront = true;

    private final float[] from = new float[7];
    private final float[] to = new float[7];
    private int stance = 0, order;
    private boolean swapFront, nextFront = true;
    private long moveAt = -100000, moveMs = 1, holdUntil;
    private long last, gestureAt, gestureMs = 1, nextGesture;
    private int gesture, lastStage = -1, lastHover = -1;
    private float kissAmt, speakAmt;
    private int seed = 0x2545F491;

    BodyMotion() {
        System.arraycopy(STANCES[0], 0, to, 0, 7);
        System.arraycopy(to, 0, from, 0, 7);
        System.arraycopy(to, 0, legs, 0, 6);
        hip = to[6];
    }

    private float rand() {
        seed = seed * 1103515245 + 12345;
        return ((seed >>> 8) & 0xffff) / 65535f;
    }

    private static float smooth(float a, float b, float x) {
        float t = (x - a) / (b - a);
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        return t * t * (3 - 2 * t);
    }

    private static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

    private void go(int next, long now, long ms) {
        if (next == stance) return;
        System.arraycopy(legs, 0, from, 0, 6);
        from[6] = hip;
        float[] s = STANCES[next];
        System.arraycopy(s, 0, to, 0, 7);
        nextFront = s[7] > 0.5f;
        swapFront = nextFront != rightFront;
        stance = next;
        moveAt = now;
        moveMs = swapFront ? ms + ms / 2 : ms;
    }

    private int nextIdle() {
        order = (order + 1) % IDLE_ORDER.length;
        int n = IDLE_ORDER[order];
        if (n == stance) n = IDLE_ORDER[order = (order + 1) % IDLE_ORDER.length];
        return n;
    }

    void update(long now, int stage, int hover, float kiss, boolean speaking, float voice) {
        float dt = last == 0 ? 0.016f : Math.min(0.1f, Math.max(0f, (now - last) / 1000f));
        if (last == 0) {
            holdUntil = now + 2500;
            nextGesture = now + 1500;
        }
        last = now;
        float k = 1f - (float) Math.exp(-dt * 4f);
        kissAmt += (kiss - kissAmt) * k;
        speakAmt += ((speaking ? 0.5f + 0.5f * voice : 0f) - speakAmt) * (1f - (float) Math.exp(-dt * 6f));

        boolean kissing = stage == 2 || stage == 4;
        if (stage != lastStage) {
            if (lastStage >= 0) {
                if (kissing) go(5, now, 700);
                else if (stage == 1) go(stance == 3 ? 4 : 3, now, 900);
                else if (stage == 3 || stage == 5) go(rand() < 0.5f ? 3 : 4, now, 1000);
                else go(nextIdle(), now, 1100);
                holdUntil = now + 4500;
                startGesture(now, stage == 1 ? 1 : stage == 3 ? 2 : 0);
            }
            lastStage = stage;
        }
        if (hover != lastHover) {
            if (hover >= 0 && stage == 0 && now - moveAt > moveMs + 600) {
                go(nextIdle(), now, 1000);
                holdUntil = now + 4000;
            }
            lastHover = hover;
        }
        if (!kissing && now > holdUntil && now - moveAt > moveMs) {
            go(nextIdle(), now, 1100 + (long) (rand() * 400));
            holdUntil = now + moveMs + 3000 + (long) (rand() * 3500);
        }
        stepLegs(now);
        // Keep a little life in the legs while a stance is held.
        float idleT = (now % 1000000L) / 1000f;
        int front = rightFront ? 3 : 0;
        legs[front] += 4f * (float) Math.sin(idleT * 1.1f);
        legs[front + 1] += 6f * (float) Math.sin(idleT * 1.1f + 0.6f);
        if (kiss > 0.05f && kiss < 0.95f) {
            // Step forward while approaching.
            float ph = (float) Math.sin(kiss * Math.PI * 2);
            legs[2] += 22f * Math.max(0f, ph);
            legs[5] += 22f * Math.max(0f, -ph);
        }

        if (now > nextGesture) startGesture(now, (gesture + 1 + (rand() < 0.4f ? 1 : 0)) % 4);
        float g = clamp01((now - gestureAt) / (float) gestureMs);
        float env = (float) Math.sin(Math.PI * g);
        env *= env;
        float t = (now % 1000000L) / 1000f;
        float sway = (float) Math.sin(t * 1.3f);
        float sway2 = (float) Math.sin(t * 0.9f + 1.7f);
        float gl = 0, gr = 0, ul = 0, ur = 0;
        switch (gesture) {
            case 0: gl = 0.05f; ul = 0.4f; break;          // left arm out a little
            case 1: gr = 0.07f; ur = 1f; break;            // right hand lifts
            case 2: gl = -0.03f; gr = -0.03f; ul = 0.6f; ur = 0.6f; break; // hands in
            default: gl = 0.06f; ul = 0.9f; break;         // left hand lifts
        }
        float calm = 1f - kissAmt;
        float talk = speakAmt * (0.5f + 0.5f * (float) Math.sin(t * 5.2f));
        armL = calm * (0.018f * sway + gl * env + 0.02f * talk) - 0.035f * kissAmt;
        armR = calm * (0.018f * sway2 + gr * env + 0.03f * talk) - 0.035f * kissAmt;
        liftL = calm * (ul * env + 0.3f * talk) + 0.8f * kissAmt;
        liftR = calm * (ur * env + 0.5f * talk) + 0.8f * kissAmt;
        shoulder = (float) Math.sin(t * 1.9f) * 0.6f + env * 0.5f * calm;
        twist = (float) Math.sin(t * 0.55f) * calm;
    }

    private void startGesture(long now, int kind) {
        gesture = kind;
        gestureAt = now;
        gestureMs = 1800 + (long) (rand() * 1200);
        nextGesture = now + gestureMs + 1500 + (long) (rand() * 3000);
    }

    private void stepLegs(long now) {
        float p = clamp01((now - moveAt) / (float) moveMs);
        float[] mid = STANCES[1];
        float a, b;
        float[] s0, s1;
        if (swapFront) {
            if (p < 0.5f) { s0 = from; s1 = mid; a = p * 2; }
            else { s0 = mid; s1 = to; a = p * 2 - 1; rightFront = nextFront; }
        } else {
            s0 = from; s1 = to; a = p;
            rightFront = nextFront;
        }
        b = a * a * (3 - 2 * a);
        for (int i = 0; i < 6; i++) legs[i] = s0[i] + (s1[i] - s0[i]) * b;
        hip = s0[6] + (s1[6] - s0[6]) * b;
        bob = 0;
        if (p < 1f) {
            // The leg that travels further steps up and over.
            float dl = Math.abs(s1[1] - s0[1]), dr = Math.abs(s1[4] - s0[4]);
            float arc = (float) Math.sin(Math.PI * a);
            int m = dl > dr ? 0 : 3;
            float travel = Math.min(1f, Math.max(dl, dr) / 120f);
            legs[m + 2] += 40f * arc * travel;
            legs[m] += (m == 0 ? -14f : 14f) * arc * travel;
            bob = arc * travel;
        }
    }

    static final int ARM_TOP = 760, ARM_H = 580;
    static final int ARM_LX = 460, ARM_LW = 220, ARM_RX = 940, ARM_RW = 200;

    /** Displaces a point of one forearm. side 0 = left, 1 = right. */
    void armPoint(int side, float x, float y, float[] out) {
        float sgn = side == 0 ? -1f : 1f;
        float swing = side == 0 ? armL : armR;
        float lift = side == 0 ? liftL : liftR;
        float w = smooth(790, 1000, y);
        float px0 = side == 0 ? 590 : 1015;
        float py0 = 800;
        // Positive swing moves the hand outward.
        float ang = -sgn * swing * w + sgn * 0.05f * lift * w;
        float c = (float) Math.cos(ang), s = (float) Math.sin(ang);
        float rx = x - px0, ry = y - py0;
        float shorten = 1f - 0.10f * lift * smooth(850, 1250, y);
        ry *= shorten;
        out[0] = px0 + rx * c - ry * s;
        out[1] = py0 + rx * s + ry * c;
    }

    /** Displaces a point of one leg. side 0 = left, 1 = right. Coordinates are body-image pixels. */
    void legPoint(int side, float x, float y, float[] out) {
        int o = side * 3;
        float knee = legs[o], ankle = legs[o + 1], lift = legs[o + 2];
        float t1 = clamp01((y - 1180) / 400f);
        t1 = t1 * t1 * (2 - t1) * 0.5f + t1 * 0.5f;
        float t2 = clamp01((y - 1580) / 560f);
        float kk = smooth(1500, 1660, y);
        float dx = knee * t1 * (1 - kk) + (knee + (ankle - knee) * t2) * kk;
        float dy = -lift * clamp01((y - 1220) / 380f) - lift * 0.8f * clamp01((y - 1600) / 540f);
        float px = x + dx, py = y + dy;
        if (y > 2080) {
            // Tilt the foot with the shin.
            float ax = (side == 0 ? 780 : 905) + ankle;
            float ay = 2140 - lift * 1.8f;
            float ang = -(ankle - knee) / 560f * 0.6f * smooth(2080, 2160, y);
            float c = (float) Math.cos(ang), s = (float) Math.sin(ang);
            float rx = px - ax, ry = py - ay;
            px = ax + rx * c - ry * s;
            py = ay + rx * s + ry * c;
        }
        out[0] = px;
        out[1] = py;
    }
}
