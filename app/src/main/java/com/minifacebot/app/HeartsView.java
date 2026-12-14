package com.minifacebot.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.SystemClock;
import android.view.View;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Random;

// Corazones que flotan por la pantalla
public class HeartsView extends View {

    private static class Heart {
        float x, y, size, speed, phase;
        int color;
        boolean burst;
    }

    private final List<Heart> hearts = new ArrayList<>();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path shape = new Path();
    private final Random random = new Random();
    private long last = 0;

    public HeartsView(Context context) {
        super(context);
        // Corazon de 2 x 1.8 unidades centrado en el origen
        shape.moveTo(0, 0.9f);
        shape.cubicTo(-1.4f, 0f, -1.1f, -0.9f, -0.5f, -0.9f);
        shape.cubicTo(-0.2f, -0.9f, 0f, -0.65f, 0f, -0.45f);
        shape.cubicTo(0f, -0.65f, 0.2f, -0.9f, 0.5f, -0.9f);
        shape.cubicTo(1.1f, -0.9f, 1.4f, 0f, 0f, 0.9f);
        shape.close();
    }

    private Heart create(boolean burst) {
        float dp = getResources().getDisplayMetrics().density;
        Heart h = new Heart();
        h.burst = burst;
        h.x = random.nextFloat() * getWidth();
        h.y = getHeight() + random.nextFloat() * (burst ? 300 * dp : getHeight());
        h.size = (burst ? 10 + random.nextInt(16) : 5 + random.nextInt(9)) * dp;
        h.speed = (burst ? 260 + random.nextInt(260) : 18 + random.nextInt(30)) * dp;
        h.phase = random.nextFloat() * 6.28f;
        int alpha = burst ? 230 : 40 + random.nextInt(60);
        h.color = random.nextBoolean()
                ? Color.argb(alpha, 255, 255, 255)
                : Color.argb(alpha, 255, 77, 125);
        return h;
    }

    // Lluvia de corazones al enviar o recibir
    public void burst() {
        burst(35);
    }

    public void burst(int count) {
        for (int i = 0; i < count; i++) {
            hearts.add(create(true));
        }
        invalidate();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        hearts.clear();
        for (int i = 0; i < 18; i++) {
            Heart heart = create(false);
            heart.y = random.nextFloat() * h;
            hearts.add(heart);
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        long now = SystemClock.uptimeMillis();
        float dt = last == 0 ? 0 : Math.min((now - last) / 1000f, 0.05f);
        last = now;

        List<Heart> fresh = new ArrayList<>();
        Iterator<Heart> it = hearts.iterator();
        while (it.hasNext()) {
            Heart h = it.next();
            h.y -= h.speed * dt;
            if (h.y < -h.size) {
                it.remove();
                if (!h.burst) fresh.add(create(false));
                continue;
            }
            float sway = (float) Math.sin(now / 700.0 + h.phase) * h.size;
            paint.setColor(h.color);
            canvas.save();
            canvas.translate(h.x + sway, h.y);
            canvas.scale(h.size, h.size);
            canvas.drawPath(shape, paint);
            canvas.restore();
        }
        hearts.addAll(fresh);
        postInvalidateOnAnimation();
    }
}
