package jp.codex.lokikissquest;

/**
 * Animates the face on the full-body Loki in place.
 * Coordinates are rig units (1 unit = 4.4 px of the 768 px portrait); the patch is rendered at SCALE times that.
 */
final class FaceRig {
    static final float UNIT = 4.4f;
    static final int X0 = 60, Y0 = 58, PW = 72, PH = 70;
    static final int SCALE = 3;
    static final int W = PW * SCALE, H = PH * SCALE;

    static final class Pose {
        float close;      // 0 open .. 1 closed
        float squint;     // lower lid lift
        float widen;      // upper lid lift
        float gazeX, gazeY;
        float brow;       // -1 down .. 1 up
        float browInner;  // inner brow lift (soft / worried)
        float smile;
        float open;       // mouth opening
        float pucker;
        float round;      // rounded vowel
        float blush;
    }

    private final int[] base = new int[W * H];
    final int[] out = new int[W * H];
    private final float[] alpha = new float[W * H];

    // Eyes: inner and outer corners, upper and lower lid heights in source pixels.
    private static final float[][] EYES = {
            // x0, y0, x1, y1, upper, lower, browOffset
            {73.6f, 76.8f, 88.2f, 78.4f, 3.2f, 2.0f, 7.0f},
            {104.5f, 78.4f, 118.4f, 76.3f, 3.2f, 2.0f, 7.2f},
    };

    private static final float[][] AXIS = new float[2][5];
    static {
        for (int e = 0; e < 2; e++) {
            float[] eye = EYES[e];
            float dx = eye[2] - eye[0], dy = eye[3] - eye[1];
            float len = (float) Math.sqrt(dx * dx + dy * dy);
            AXIS[e] = new float[]{(eye[0] + eye[2]) * 0.5f, (eye[1] + eye[3]) * 0.5f, dx / len, dy / len, len * 0.5f};
        }
    }

    private static final float MX0 = 84.3f, MY0 = 105.2f, MX1 = 105.9f, MY1 = 105.0f;
    static final float LIP_X = (MX0 + MX1) * 0.5f, LIP_Y = (MY0 + MY1) * 0.5f;

    /** Where the rig's origin sits in the source image and how many source pixels one rig unit spans. */
    final float originX, originY, unitPx;

    FaceRig(int[] source, int sw, int sh, float originX, float originY, float unitPx) {
        this.originX = originX;
        this.originY = originY;
        this.unitPx = unitPx;
        int[] up = new int[W * H];
        for (int y = 0; y < H; y++) {
            float sy = originY + (Y0 + (y + 0.5f) / SCALE) * unitPx - 0.5f;
            for (int x = 0; x < W; x++) {
                float sx = originX + (X0 + (x + 0.5f) / SCALE) * unitPx - 0.5f;
                up[y * W + x] = cubic(source, sw, sh, sx, sy);
            }
        }
        // Mild unsharp mask so the enlarged face keeps some definition.
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                int c = up[y * W + x];
                int r = 0, g = 0, b = 0, n = 0;
                for (int oy = -2; oy <= 2; oy += 2) {
                    int yy = clampI(y + oy, 0, H - 1);
                    for (int ox = -2; ox <= 2; ox += 2) {
                        int d = up[yy * W + clampI(x + ox, 0, W - 1)];
                        r += (d >> 16) & 255; g += (d >> 8) & 255; b += d & 255; n++;
                    }
                }
                int cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
                float k = 0.25f;
                base[y * W + x] = 0xFF000000
                        | (clampI(Math.round(cr + (cr - r / (float) n) * k), 0, 255) << 16)
                        | (clampI(Math.round(cg + (cg - g / (float) n) * k), 0, 255) << 8)
                        | clampI(Math.round(cb + (cb - b / (float) n) * k), 0, 255);
            }
        }
        // Feathered oval mask over the face so the patch melts into the body.
        for (int y = 0; y < H; y++) {
            float sy = Y0 + (y + 0.5f) / SCALE;
            for (int x = 0; x < W; x++) {
                float sx = X0 + (x + 0.5f) / SCALE;
                float dx = (sx - 96f) / 34f, dy = (sy - 92f) / 33f;
                float d = (float) Math.sqrt(dx * dx + dy * dy);
                float a = 1f - smooth(0.84f, 1f, d);
                // Follow the body's own silhouette so the patch never paints outside it.
                int ix = clampI((int) (originX + sx * unitPx), 0, sw - 1), iy = clampI((int) (originY + sy * unitPx), 0, sh - 1);
                a *= (source[iy * sw + ix] >>> 24) / 255f;
                alpha[y * W + x] = a;
            }
        }
        for (int e = 0; e < 2; e++) {
            float[] eye = EYES[e];
            float ex = (eye[0] + eye[2]) * 0.5f, ey = (eye[1] + eye[3]) * 0.5f;
            int r = 0, g = 0, b = 0, n = 0;
            for (float oy = eye[5] + 3.5f; oy < eye[5] + 6f; oy += 0.5f) {
                for (float ox = -3f; ox <= 3f; ox += 0.5f) {
                    int c = sample(ex + ox, ey + oy);
                    r += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255; n++;
                }
            }
            lid[e][0] = r / (float) n;
            lid[e][1] = g / (float) n;
            lid[e][2] = b / (float) n;
        }
    }

    private final float[][] lid = new float[2][3];

    private static final int BANDS = 4;
    private static final java.util.concurrent.ExecutorService pool =
            java.util.concurrent.Executors.newFixedThreadPool(BANDS, r -> {
                Thread t = new Thread(r, "face-rig");
                t.setDaemon(true);
                return t;
            });
    private final java.util.List<java.util.concurrent.Callable<Void>> jobs = new java.util.ArrayList<>();
    private Pose current;

    void render(Pose p) {
        if (jobs.isEmpty()) {
            for (int b = 0; b < BANDS; b++) {
                final int y0 = H * b / BANDS, y1 = H * (b + 1) / BANDS;
                jobs.add(() -> { renderRows(current, y0, y1); return null; });
            }
        }
        current = p;
        try {
            for (java.util.concurrent.Future<Void> f : pool.invokeAll(jobs)) f.get();
        } catch (Exception e) {
            renderRows(p, 0, H);
        }
    }

    private void renderRows(Pose p, int yStart, int yEnd) {
        float close = clamp(p.close, 0f, 1f);
        float squint = clamp(p.squint, 0f, 1f);
        float widen = clamp(p.widen, 0f, 1f);
        float smile = clamp(p.smile, -0.5f, 1f);
        float open = clamp(p.open, 0f, 1f);
        float pucker = clamp(p.pucker, 0f, 1f);
        float round = clamp(p.round, 0f, 1f);
        float blush = clamp(p.blush, 0f, 1f);

        float mcx = (MX0 + MX1) * 0.5f, mcy = (MY0 + MY1) * 0.5f;
        float mdx = MX1 - MX0, mdy = MY1 - MY0;
        float mlen = (float) Math.sqrt(mdx * mdx + mdy * mdy);
        float mux = mdx / mlen, muy = mdy / mlen;
        float mhalf = mlen * 0.5f;
        float narrow = 1f - 0.22f * pucker - 0.10f * round + 0.04f * Math.max(0f, smile);
        float gap = open * 2.6f + pucker * 0.3f;
        float cover = smooth(0.02f, 0.18f, close);
        float shut = smooth(0.6f, 1f, close);

        for (int y = yStart; y < yEnd; y++) {
            float sy = Y0 + (y + 0.5f) / SCALE;
            for (int x = 0; x < W; x++) {
                int i = y * W + x;
                float a = alpha[i];
                if (a <= 0.002f) { out[i] = 0; continue; }
                float sx = X0 + (x + 0.5f) / SCALE;
                if (sx < 64f || sx > 128f || sy < 60f || sy > 122f) {
                    out[i] = (base[i] & 0xFFFFFF) | (Math.round(a * 255f) << 24);
                    continue;
                }
                float qx = sx, qy = sy;

                // Cheek lift with a smile.
                if (smile > 0.01f) {
                    float lift = blob(sx, sy, 78.4f, 89.8f, 9f, 7f) + blob(sx, sy, 112.5f, 89.8f, 9f, 7f);
                    qy += lift * smile * 0.9f;
                }

                // Mouth deformation in lip-local space.
                float rx = qx - mcx, ry = qy - mcy;
                float u = rx * mux + ry * muy;
                float v = -rx * muy + ry * mux;
                float inside = 0f, teeth = 0f;
                if (Math.abs(u) < mhalf + 6f && v > -7f && v < 9f) {
                    float wu = 1f - smooth(mhalf * 0.85f, mhalf + 5f, Math.abs(u));
                    float wv = v < 0f ? 1f - smooth(2.8f, 6.5f, -v) : 1f - smooth(3.8f, 8.5f, v);
                    float wgt = wu * wv;
                    float su = u, sv = v;

                    float scaleU = 1f + (narrow - 1f) * wgt;
                    su = u / scaleU;

                    // Smile: corners rise, centre stays.
                    float t = clamp(Math.abs(u) / mhalf, 0f, 1.3f);
                    float corner = smooth(0.25f, 1f, t) * (1f - smooth(1.0f, 1.4f, Math.abs(u) / mhalf));
                    float lift = smile * 2.0f * corner * (1f - pucker * 0.8f);
                    float mid = smile * 0.35f * (1f - smooth(0f, 0.7f, t));
                    sv = v + (lift - mid) * wv;

                    // Pucker: fuller lips.
                    float thick = 1f + 0.26f * pucker * wgt;
                    sv /= thick;

                    // Opening.
                    if (gap > 0.02f) {
                        float span = mhalf * (0.72f - 0.22f * round - 0.2f * pucker);
                        float e = Math.abs(su) / span;
                        float prof = e < 1f ? (float) Math.sqrt(1f - e * e) : 0f;
                        float g = gap * prof;
                        float top = -g * 0.22f;
                        float bot = g * 0.78f;
                        if (g > 0.02f && sv > top && sv < bot) {
                            float edge = Math.min(sv - top, bot - sv);
                            inside = smooth(0f, 0.45f, edge) * smooth(0.05f, 0.6f, g);
                            float depth = (sv - top) / Math.max(0.01f, g);
                            teeth = (1f - smooth(0.12f, 0.32f, depth)) * smooth(0.8f, 1.8f, g)
                                    * (1f - smooth(0.35f, 0.7f, e));
                        }
                        if (sv >= 0f) {
                            float jaw = g * 0.78f + gap * 0.25f * (1f - smooth(0f, 1.4f, Math.abs(su) / mhalf));
                            float fall = 1f - smooth(3.5f, 8.5f, v);
                            sv -= jaw * fall;
                        } else {
                            sv += g * 0.22f * (1f - smooth(2.2f, 6f, -v));
                        }
                    }
                    qx = mcx + su * mux - sv * muy;
                    qy = mcy + su * muy + sv * mux;
                }

                float lidMix = 0f, lidTone = 1f, lashMix = 0f;
                int lidEye = 0;
                for (int e = 0; e < 2 && sy < 92f; e++) {
                    float[] eye = EYES[e];
                    float[] ax = AXIS[e];
                    float ex = ax[0], ey = ax[1], ux = ax[2], uy = ax[3], half = ax[4];
                    float px = qx - ex, py = qy - ey;
                    float eu = px * ux + py * uy;
                    float ev = -px * uy + py * ux;
                    if (Math.abs(eu) > half + 5f || ev < -eye[6] - 6f || ev > 7f) continue;

                    float upper = eye[4], lower = eye[5];
                    float tn = eu / half;
                    float at = Math.abs(tn);
                    float q = at < 1f ? 1f - at * at : 0f;
                    float shape = q * (1.25f - 0.25f * q);
                    float topL = -upper * shape;
                    float botL = lower * shape;

                    // Brows.
                    float inner = e == 0 ? tn : -tn; // +1 toward the nose
                    float browShift = p.brow * 1.5f + p.browInner * 1.6f * smooth(-0.6f, 1f, inner)
                            - p.browInner * 0.4f * smooth(0f, 1f, -inner);
                    float browW = (1f - smooth(0.9f, 1.5f, at))
                            * smooth(-eye[6] - 5f, -eye[6] - 1.5f, ev)
                            * (1f - smooth(-eye[6] + 0.5f, -upper - 0.6f, ev));
                    float sv2 = ev + browShift * browW;
                    float su2 = eu;

                    if (at < 1.25f) {
                        float lowerNow = botL - lower * 0.5f * squint * shape;
                        float topOpen = topL - 0.8f * widen * shape;
                        float closedL = lower * 0.45f * shape - 0.25f * squint * shape;
                        float lidNow = topOpen + (closedL - topOpen) * close;
                        float side = 1f - smooth(0.9f, 1.2f, at);
                        float crease = topL - 2.2f;
                        if (cover > 0f && ev > crease - 0.5f && ev < lidNow + 0.4f) {
                            float f = clamp((ev - crease) / Math.max(0.5f, lidNow - crease), 0f, 1f);
                            float m = cover * side * smooth(crease - 0.5f, crease + 1.4f, ev)
                                    * (1f - smooth(lidNow - 0.1f, lidNow + 0.4f, ev));
                            if (m > lidMix) {
                                lidMix = m;
                                lidEye = e;
                                lidTone = 0.78f + 0.64f * f * (1f - f) - 0.08f * at;
                            }
                        }
                        if (cover > 0f) {
                            float thick = 0.25f + 0.38f * shape;
                            float d = Math.abs(ev - lidNow);
                            float lm = (1f - smooth(thick * 0.4f, thick + 0.4f, d)) * cover * 0.92f
                                    * (1f - smooth(0.85f, 1.12f, at));
                            lashMix = Math.max(lashMix, lm);
                        }
                        if (shut > 0f && ev > lidNow && ev < botL + 1.2f) {
                            float m = shut * side * (1f - smooth(botL, botL + 1.2f, ev));
                            if (m > lidMix) { lidMix = m; lidEye = e; lidTone = 0.9f; }
                        }
                        if (ev > topL && ev < lowerNow) {
                            float look = (1f - smooth(0.45f, 1f, at));
                            float vert = smooth(0f, 0.8f, Math.min(ev - topL, botL - ev));
                            su2 = eu - p.gazeX * 1.5f * look * (0.4f + 0.6f * vert);
                            sv2 = ev - p.gazeY * 0.7f * look;
                        } else if (ev >= lowerNow && ev < lower + 4f) {
                            float f = 1f - smooth(lowerNow, lower + 4f, ev);
                            sv2 = ev + (botL - lowerNow) * f * side;
                        } else if (widen > 0f && ev > crease - 1f && ev <= topL) {
                            float f = smooth(crease - 1f, topL, ev);
                            sv2 = ev + (topL - topOpen) * f * side;
                        }
                    }
                    qx = ex + su2 * ux - sv2 * uy;
                    qy = ey + su2 * uy + sv2 * ux;
                }

                int c = sample(qx, qy);
                float r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;

                if (lidMix > 0f) {
                    float[] l = lid[lidEye];
                    float[] ax = AXIS[lidEye];
                    // Stretch the skin just above the eye down over the lid.
                    float px = sx - ax[0], py = sy - ax[1];
                    float eu = px * ax[2] + py * ax[3];
                    float ev = -px * ax[3] + py * ax[2];
                    float src = -EYES[lidEye][4] - 1.6f + ev * 0.18f;
                    int t = sample(ax[0] + eu * ax[2] - src * ax[3], ax[1] + eu * ax[3] + src * ax[2]);
                    float tr = (t >> 16) & 255, tg = (t >> 8) & 255, tb = t & 255;
                    float skin = smooth(90f, 150f, tr);
                    float lr = l[0] + (tr - l[0]) * 0.45f * skin;
                    float lg = l[1] + (tg - l[1]) * 0.45f * skin;
                    float lb = l[2] + (tb - l[2]) * 0.45f * skin;
                    r += (lr * lidTone - r) * lidMix;
                    g += (lg * lidTone * 0.96f - g) * lidMix;
                    b += (lb * lidTone * 0.96f - b) * lidMix;
                }
                if (lashMix > 0f) {
                    r += (34f - r) * lashMix;
                    g += (24f - g) * lashMix;
                    b += (24f - b) * lashMix;
                }
                if (inside > 0f) {
                    float ir = 78f, ig = 30f, ib = 34f;
                    if (teeth > 0f) {
                        ir += (214f - ir) * teeth * 0.75f;
                        ig += (196f - ig) * teeth * 0.75f;
                        ib += (188f - ib) * teeth * 0.75f;
                    }
                    r += (ir - r) * inside;
                    g += (ig - g) * inside;
                    b += (ib - b) * inside;
                }
                if (blush > 0.01f) {
                    float k = Math.min(1f, blob(sx, sy, 78.4f, 89.8f, 10f, 6.5f)
                            + blob(sx, sy, 112.5f, 89.8f, 10f, 6.5f)
                            + 0.3f * blob(sx, sy, 95.9f, 93.2f, 7f, 4.5f)) * blush;
                    k *= smooth(70f, 130f, r) * smooth(0f, 20f, r - b);
                    r += (236f - r) * k * 0.22f;
                    g += (96f - g) * k * 0.24f;
                    b += (108f - b) * k * 0.22f;
                }
                out[i] = (Math.round(a * 255f) << 24)
                        | (clampI(Math.round(r), 0, 255) << 16)
                        | (clampI(Math.round(g), 0, 255) << 8)
                        | clampI(Math.round(b), 0, 255);
            }
        }
    }

    private int sample(float sx, float sy) {
        float fx = (sx - X0) * SCALE - 0.5f, fy = (sy - Y0) * SCALE - 0.5f;
        fx = clamp(fx, 0f, W - 1.001f);
        fy = clamp(fy, 0f, H - 1.001f);
        int x = (int) fx, y = (int) fy;
        float tx = fx - x, ty = fy - y;
        int i = y * W + x;
        int c00 = base[i], c10 = base[i + 1], c01 = base[i + W], c11 = base[i + W + 1];
        int r = mix((c00 >> 16) & 255, (c10 >> 16) & 255, (c01 >> 16) & 255, (c11 >> 16) & 255, tx, ty);
        int g = mix((c00 >> 8) & 255, (c10 >> 8) & 255, (c01 >> 8) & 255, (c11 >> 8) & 255, tx, ty);
        int b = mix(c00 & 255, c10 & 255, c01 & 255, c11 & 255, tx, ty);
        return (r << 16) | (g << 8) | b;
    }

    private static int mix(int a, int b, int c, int d, float tx, float ty) {
        float top = a + (b - a) * tx, bot = c + (d - c) * tx;
        return Math.round(top + (bot - top) * ty);
    }

    private static int cubic(int[] s, int w, int h, float x, float y) {
        int ix = (int) Math.floor(x), iy = (int) Math.floor(y);
        float fx = x - ix, fy = y - iy;
        float[] wx = weights(fx), wy = weights(fy);
        float r = 0, g = 0, b = 0;
        for (int j = 0; j < 4; j++) {
            int yy = clampI(iy - 1 + j, 0, h - 1);
            for (int i = 0; i < 4; i++) {
                int c = s[yy * w + clampI(ix - 1 + i, 0, w - 1)];
                float k = wx[i] * wy[j];
                r += ((c >> 16) & 255) * k;
                g += ((c >> 8) & 255) * k;
                b += (c & 255) * k;
            }
        }
        return 0xFF000000 | (clampI(Math.round(r), 0, 255) << 16)
                | (clampI(Math.round(g), 0, 255) << 8) | clampI(Math.round(b), 0, 255);
    }

    private static float[] weights(float t) {
        float t2 = t * t, t3 = t2 * t;
        return new float[]{
                -0.5f * t3 + t2 - 0.5f * t,
                1.5f * t3 - 2.5f * t2 + 1f,
                -1.5f * t3 + 2f * t2 + 0.5f * t,
                0.5f * t3 - 0.5f * t2};
    }

    private static float blob(float x, float y, float cx, float cy, float rx, float ry) {
        float dx = (x - cx) / rx, dy = (y - cy) / ry;
        float d = dx * dx + dy * dy;
        if (d >= 1f) return 0f;
        float k = 1f - d;
        return k * k;
    }

    static float smooth(float a, float b, float x) {
        float t = clamp((x - a) / (b - a), 0f, 1f);
        return t * t * (3f - 2f * t);
    }

    static float clamp(float v, float lo, float hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    private static int clampI(int v, int lo, int hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }
}
