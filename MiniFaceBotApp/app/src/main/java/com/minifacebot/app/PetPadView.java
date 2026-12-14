package com.minifacebot.app;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Random;

// Una "carita" sobre la que acaricias con el dedo: los ojos te siguen,
// se ponen contentos y salen corazones. Avisa de donde esta el dedo (-100..100)
// para que la app se lo cuente al robot.
@SuppressLint("ViewConstructor")
public class PetPadView extends View {

    public interface Listener {
        void onStart();
        void onMove(int x, int y);    // -100..100, (0,0) = centro
        void onEnd();
    }

    private static class Particle {
        float x, y, vy, size, age, life;
    }

    private static final long SEND_EVERY = 120;       // ms entre avisos de posicion (unos 8 por segundo)

    private final Listener listener;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final Path heart = new Path();
    private final List<Particle> particles = new ArrayList<>();
    private final Random random = new Random();

    private boolean touching = false;
    private boolean tickle = false;
    private long touchStart = 0, lastSend = 0, lastPuff = 0, lastTick = 0, lastDraw = 0;
    private float fingerX, fingerY;           // dedo normalizado -1..1
    private float gazeX = 0, gazeY = 0;       // hacia donde miran los ojos (suavizado)
    private float happy = 0;                  // 0 = ojos normales, 1 = ojos felices (arco)
    private String caption = "Acaricia aquí";

    public PetPadView(Context context, Listener listener) {
        super(context);
        this.listener = listener;
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        // mismo corazon que HeartsView
        heart.moveTo(0, 0.9f);
        heart.cubicTo(-1.4f, 0f, -1.1f, -0.9f, -0.5f, -0.9f);
        heart.cubicTo(-0.2f, -0.9f, 0f, -0.65f, 0f, -0.45f);
        heart.cubicTo(0f, -0.65f, 0.2f, -0.9f, 0.5f, -0.9f);
        heart.cubicTo(1.1f, -0.9f, 1.4f, 0f, 0f, 0.9f);
        heart.close();
    }

    public void setTickle(boolean value) {
        tickle = value;
        caption = value ? "Hazle cosquillas" : "Acaricia aquí";
        invalidate();
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        float w = Math.max(1, getWidth()), h = Math.max(1, getHeight());
        fingerX = clamp((e.getX() - w / 2) / (w / 2));
        fingerY = clamp((e.getY() - h / 2) / (h / 2));
        long now = SystemClock.uptimeMillis();

        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                getParent().requestDisallowInterceptTouchEvent(true);   // que no se mueva el scroll
                touching = true;
                touchStart = now;
                lastSend = now;
                performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                listener.onStart();
                listener.onMove(Math.round(fingerX * 100), Math.round(fingerY * 100));
                break;
            case MotionEvent.ACTION_MOVE:
                if (touching && now - lastSend >= SEND_EVERY) {
                    lastSend = now;
                    listener.onMove(Math.round(fingerX * 100), Math.round(fingerY * 100));
                }
                if (touching && now - lastPuff > (tickle ? 90 : 260)) {   // corazoncitos bajo el dedo
                    lastPuff = now;
                    puff(e.getX(), e.getY());
                }
                if (touching && now - lastTick > 350) {
                    lastTick = now;
                    performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (touching) {
                    touching = false;
                    listener.onEnd();
                }
                break;
            default:
                break;
        }
        invalidate();
        return true;
    }

    private static float clamp(float v) {
        return Math.max(-1f, Math.min(1f, v));
    }

    private void puff(float x, float y) {
        Particle p = new Particle();
        p.x = x + (random.nextFloat() - 0.5f) * dp(24);
        p.y = y - dp(10);
        p.vy = dp(40) + random.nextFloat() * dp(50);
        p.size = dp(6) + random.nextFloat() * dp(7);
        p.life = 1.1f + random.nextFloat() * 0.6f;
        particles.add(p);
    }

    private float dp(float v) {
        return v * getResources().getDisplayMetrics().density;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        long now = SystemClock.uptimeMillis();
        float dt = lastDraw == 0 ? 0 : Math.min((now - lastDraw) / 1000f, 0.05f);
        lastDraw = now;
        float w = getWidth(), h = getHeight();

        // Fondo
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(tickle ? 0xFFFFF4D6 : 0xFFFFF0F5);
        rect.set(0, 0, w, h);
        canvas.drawRoundRect(rect, dp(26), dp(26), paint);

        // Los ojos siguen al dedo y se ponen felices mientras lo hay
        float targetX = touching ? fingerX : 0, targetY = touching ? fingerY : 0;
        gazeX += (targetX - gazeX) * Math.min(1f, dt * 10f);
        gazeY += (targetY - gazeY) * Math.min(1f, dt * 10f);
        happy += ((touching ? 1f : 0f) - happy) * Math.min(1f, dt * 8f);

        float eyeW = w * 0.2f, eyeH = h * 0.32f;
        float cy = h * 0.5f + gazeY * h * 0.08f;
        float shake = (tickle && touching) ? (float) Math.sin(now / 35.0) * dp(2.5f) : 0;
        for (int i = 0; i < 2; i++) {
            float cx = w * (i == 0 ? 0.32f : 0.68f) + gazeX * w * 0.07f + shake;
            if (happy > 0.5f) {
                // ojos felices: un arco "^"
                stroke.setColor(tickle ? 0xFFE08A00 : 0xFFD6336C);
                stroke.setStrokeWidth(dp(9));
                rect.set(cx - eyeW / 2, cy - eyeH * 0.1f, cx + eyeW / 2, cy + eyeH * 0.5f);
                canvas.drawArc(rect, 200, 140, false, stroke);
            } else {
                paint.setColor(0xFF6D214F);
                rect.set(cx - eyeW / 2, cy - eyeH / 2, cx + eyeW / 2, cy + eyeH / 2);
                canvas.drawRoundRect(rect, eyeW * 0.4f, eyeW * 0.4f, paint);
            }
        }

        // Texto de ayuda
        paint.setColor(0x99B02A5A);
        paint.setTextSize(dp(14));
        paint.setTextAlign(Paint.Align.CENTER);
        canvas.drawText(touching ? (tickle ? "jajaja 😆" : "mmm... 💕") : caption,
                w / 2, h - dp(16), paint);

        // Corazoncitos que suben
        Iterator<Particle> it = particles.iterator();
        while (it.hasNext()) {
            Particle p = it.next();
            p.age += dt;
            if (p.age >= p.life) {
                it.remove();
                continue;
            }
            p.y -= p.vy * dt;
            float fade = 1f - p.age / p.life;
            paint.setColor((((int) (fade * 220)) << 24) | (tickle ? 0xE08A00 : 0xFF4D7D));
            canvas.save();
            canvas.translate(p.x, p.y);
            canvas.scale(p.size, p.size);
            canvas.drawPath(heart, paint);
            canvas.restore();
        }

        // Sigue animando mientras haya algo que mover
        if (touching || !particles.isEmpty() || Math.abs(gazeX) > 0.01f
                || Math.abs(gazeY) > 0.01f || happy > 0.01f) {
            postInvalidateOnAnimation();
        } else {
            lastDraw = 0;
        }
    }
}
