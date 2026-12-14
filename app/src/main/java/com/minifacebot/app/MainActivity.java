package com.minifacebot.app;

import android.Manifest;
import android.animation.ObjectAnimator;
import android.animation.PropertyValuesHolder;
import android.animation.ValueAnimator;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

public class MainActivity extends Activity {

    private static final int WINE = 0xFF6D214F;
    private static final int ROSE = 0xFFD6336C;

    private EditText nameField;
    private EditText codeField;
    private TextView status;
    private TextView hint;
    private LinearLayout settings;
    private HeartsView hearts;
    private int seenEvents;
    private final Handler handler = new Handler(Looper.getMainLooper());

    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            status.setText(dot(BotService.botStatus) + "  Robot: " + BotService.botStatus
                    + "\n" + dot(BotService.netStatus) + "  Internet: " + BotService.netStatus
                    + "\n\uD83D\uDC8C  Último envío: " + BotService.sendStatus);

            // Lluvia de corazones cuando sale o llega un aviso
            if (BotService.events != seenEvents) {
                seenEvents = BotService.events;
                hearts.burst();
                hint.setText(BotService.lastEvent);
            }
            handler.postDelayed(this, 500);
        }
    };

    private String dot(String state) {
        return state.equals("conectado") ? "\uD83D\uDC9A" : "\uD83E\uDD0D";
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        SharedPreferences prefs = getSharedPreferences("bot", MODE_PRIVATE);

        if (!prefs.contains("id")) {
            prefs.edit().putString("id", UUID.randomUUID().toString()).apply();
        }
        seenEvents = BotService.events;

        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_HORIZONTAL);
        page.setPadding(dp(24), dp(28), dp(24), dp(28));

        TextView title = text(page, "Tú y yo", 52, Color.WHITE);
        title.setTypeface(Typeface.create("cursive", Typeface.BOLD));
        TextView subtitle = text(page, "un latido a distancia", 16, 0xFFFFE3EC);
        subtitle.setTypeface(Typeface.create("serif", Typeface.ITALIC));

        page.addView(heartButton(), sized(dp(210), dp(210), 28));

        hint = text(page, "Toca el corazón para decir \"pienso en ti\"", 15, Color.WHITE);
        hint.setPadding(0, dp(12), 0, 0);

        status = new TextView(this);
        status.setTextColor(WINE);
        status.setTextSize(15);
        status.setLineSpacing(dp(6), 1);
        status.setPadding(dp(20), dp(16), dp(20), dp(16));
        status.setBackground(round(0xF2FFF0F5, 22));
        page.addView(status, sized(-1, -2, 22));

        pill(page, "🐾  Jugar con él", true,
                v -> startActivity(new Intent(this, PlayActivity.class)));

        pill(page, "\u2B06  Actualizar a Troko", false,
                v -> startActivity(new Intent(this, OtaActivity.class)));

        pill(page, "\u2699  Nuestra conexión", false, v -> settings.setVisibility(
                settings.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE));

        settings = new LinearLayout(this);
        settings.setOrientation(LinearLayout.VERTICAL);
        settings.setPadding(dp(20), dp(18), dp(20), dp(20));
        settings.setBackground(round(0xF2FFF0F5, 22));
        page.addView(settings, sized(-1, -2, 12));

        nameField = field(settings, "Tu nombre", prefs.getString("name", ""));
        codeField = field(settings, "Nuestro código secreto (igual en los dos)",
                prefs.getString("code", ""));

        pill(settings, "\u2728  Crear código secreto", false,
                v -> codeField.setText(randomCode()));
        pill(settings, "\uD83D\uDC9E  Guardar y conectar", true, v -> connect());
        pill(settings, "\uD83C\uDF19  Seguir conectados en segundo plano", false,
                v -> askBattery());
        pill(settings, "Desconectar", false,
                v -> stopService(new Intent(this, BotService.class)));

        // La configuracion solo se muestra la primera vez
        if (!prefs.getString("code", "").isEmpty()) {
            settings.setVisibility(View.GONE);
        }

        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);

        hearts = new HeartsView(this);
        FrameLayout root = new FrameLayout(this);
        root.addView(scroll);
        root.addView(hearts);  // encima, no bloquea los toques
        setContentView(root);
    }

    // Boton grande en forma de circulo que late
    private View heartButton() {
        FrameLayout circle = new FrameLayout(this);
        GradientDrawable shape = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR, new int[]{0xFFFF6B95, 0xFFC9184A});
        shape.setShape(GradientDrawable.OVAL);
        shape.setStroke(dp(8), 0x55FFFFFF);
        circle.setBackground(new RippleDrawable(
                ColorStateList.valueOf(0x66FFFFFF), shape, null));
        circle.setElevation(dp(12));

        ImageView icon = new ImageView(this);
        icon.setImageResource(R.drawable.ic_heart);
        circle.addView(icon, new FrameLayout.LayoutParams(dp(105), dp(105), Gravity.CENTER));

        ObjectAnimator beat = ObjectAnimator.ofPropertyValuesHolder(circle,
                PropertyValuesHolder.ofFloat(View.SCALE_X, 1f, 1.07f, 1f, 1.05f, 1f, 1f, 1f),
                PropertyValuesHolder.ofFloat(View.SCALE_Y, 1f, 1.07f, 1f, 1.05f, 1f, 1f, 1f));
        beat.setDuration(1500);
        beat.setRepeatCount(ValueAnimator.INFINITE);
        beat.start();

        circle.setContentDescription("Enviar un latido");
        circle.setOnClickListener(v -> {
            if (BotService.running) {
                v.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
                startService(new Intent(this, BotService.class).setAction(BotService.ACTION_SEND));
            } else {
                settings.setVisibility(View.VISIBLE);
                toast("Primero pulsa \"Guardar y conectar\" \uD83D\uDC95");
            }
        });
        return circle;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private GradientDrawable round(int color, int radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(dp(radius));
        return shape;
    }

    private LinearLayout.LayoutParams sized(int width, int height, int top) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(width, height);
        params.topMargin = dp(top);
        return params;
    }

    private TextView text(LinearLayout box, String value, int size, int color) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setGravity(Gravity.CENTER);
        box.addView(view, sized(-1, -2, 0));
        return view;
    }

    private EditText field(LinearLayout box, String label, String value) {
        TextView name = new TextView(this);
        name.setText(label);
        name.setTextColor(WINE);
        box.addView(name);
        EditText edit = new EditText(this);
        edit.setSingleLine(true);
        edit.setText(value);
        edit.setTextColor(WINE);
        edit.setBackground(round(Color.WHITE, 14));
        edit.setPadding(dp(14), dp(12), dp(14), dp(12));
        LinearLayout.LayoutParams params = sized(-1, -2, 6);
        params.bottomMargin = dp(14);
        box.addView(edit, params);
        return edit;
    }

    private void pill(LinearLayout box, String label, boolean main, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextSize(15);
        b.setGravity(Gravity.CENTER);
        b.setTextColor(main ? Color.WHITE : ROSE);
        b.setPadding(dp(18), dp(14), dp(18), dp(14));
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44D6336C),
                round(main ? ROSE : 0xFFFFDCE7, 30), null));
        b.setOnClickListener(click);
        box.addView(b, sized(-1, -2, 12));
    }

    private String randomCode() {
        String chars = "abcdefghjkmnpqrstuvwxyz23456789";
        SecureRandom random = new SecureRandom();
        StringBuilder code = new StringBuilder();
        for (int i = 0; i < 16; i++) {
            code.append(chars.charAt(random.nextInt(chars.length())));
        }
        return code.toString();
    }

    private void connect() {
        String name = nameField.getText().toString().trim();
        String code = codeField.getText().toString().trim();

        if (name.isEmpty() || !code.matches("[A-Za-z0-9_-]{8,40}")) {
            toast("Pon tu nombre y un código de 8 a 40 letras o números");
            return;
        }

        SharedPreferences prefs = getSharedPreferences("bot", MODE_PRIVATE);
        SharedPreferences.Editor editor = prefs.edit();
        if (!code.equals(prefs.getString("code", ""))) {
            editor.remove("lastId");
        }
        editor.putString("name", name).putString("code", code).apply();

        List<String> missing = new ArrayList<>();
        need(missing, Manifest.permission.BLUETOOTH_SCAN);
        need(missing, Manifest.permission.BLUETOOTH_CONNECT);
        if (Build.VERSION.SDK_INT >= 33) {
            need(missing, Manifest.permission.POST_NOTIFICATIONS);
        }

        if (missing.isEmpty()) {
            startBot();
        } else {
            requestPermissions(missing.toArray(new String[0]), 1);
        }
    }

    private void need(List<String> list, String permission) {
        if (checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) {
            list.add(permission);
        }
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        if (checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
                == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN)
                == PackageManager.PERMISSION_GRANTED) {
            startBot();
        } else {
            toast("Hace falta el permiso de dispositivos cercanos");
        }
    }

    private void startBot() {
        Intent intent = new Intent(this, BotService.class);
        stopService(intent);
        // Pequeña espera para que el servicio anterior se cierre
        handler.postDelayed(() -> startForegroundService(intent), 500);
    }

    @SuppressLint("BatteryLife")
    private void askBattery() {
        startActivity(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                Uri.parse("package:" + getPackageName())));
    }

    private void toast(String text) {
        Toast.makeText(this, text, Toast.LENGTH_LONG).show();
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.post(refresh);
    }

    @Override
    protected void onPause() {
        super.onPause();
        handler.removeCallbacks(refresh);
    }
}
