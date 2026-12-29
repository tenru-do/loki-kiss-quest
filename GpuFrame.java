package jp.codex.lokikissquest;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.HardwareRenderer;
import android.graphics.PixelFormat;
import android.graphics.RenderNode;
import android.media.Image;
import android.media.ImageReader;

import java.nio.ByteBuffer;

/** GPU-backed offscreen canvas that reads back into a regular Bitmap. */
final class GpuFrame {
    interface Drawer { void draw(Canvas canvas); }

    private final int w, h;
    private final ImageReader reader;
    private final HardwareRenderer renderer;
    private final RenderNode node;
    private ByteBuffer packed;

    GpuFrame(int w, int h) {
        this.w = w;
        this.h = h;
        reader = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 2);
        renderer = new HardwareRenderer();
        renderer.setSurface(reader.getSurface());
        renderer.setOpaque(false);
        node = new RenderNode("xr-frame");
        node.setPosition(0, 0, w, h);
        renderer.setContentRoot(node);
    }

    boolean matches(int width, int height) { return width == w && height == h; }

    boolean render(Bitmap target, Drawer drawer) {
        Canvas canvas = node.beginRecording(w, h);
        try {
            drawer.draw(canvas);
        } finally {
            node.endRecording();
        }
        int status = renderer.createRenderRequest().setWaitForPresent(true).syncAndDraw();
        if ((status & (HardwareRenderer.SYNC_LOST_SURFACE_REWARD_IF_FOUND | HardwareRenderer.SYNC_CONTEXT_IS_STOPPED)) != 0) {
            throw new IllegalStateException("gpu sync status " + status);
        }
        Image image = reader.acquireLatestImage();
        if (image == null) return false;
        try {
            Image.Plane plane = image.getPlanes()[0];
            ByteBuffer buf = plane.getBuffer();
            int stride = plane.getRowStride();
            int row = w * 4;
            if (stride == row) {
                buf.rewind();
                target.copyPixelsFromBuffer(buf);
            } else {
                if (packed == null) packed = ByteBuffer.allocateDirect(row * h);
                packed.clear();
                for (int y = 0; y < h; y++) {
                    buf.limit(y * stride + row);
                    buf.position(y * stride);
                    packed.put(buf);
                }
                packed.flip();
                target.copyPixelsFromBuffer(packed);
            }
            return true;
        } finally {
            image.close();
        }
    }

    void release() {
        renderer.destroy();
        reader.close();
    }
}
