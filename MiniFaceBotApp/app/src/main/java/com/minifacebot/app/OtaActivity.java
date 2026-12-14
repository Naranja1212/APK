package com.minifacebot.app;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;

// Pantalla para actualizar el firmware de Troko por Bluetooth.
public class OtaActivity extends Activity {

    private static final int WINE = 0xFF6D214F;
    private static final int ROSE = 0xFFD6336C;
    private static final int PALE = 0xFFFFDCE7;
    private static final int PICK = 77;
    private static final int MAX_BYTES = 2 * 1024 * 1024;

    private final Handler handler = new Handler(Looper.getMainLooper());

    private TextView robotLine, fileLine, progressLine, resultLine;
    private TextView pickButton, sendButton, cancelButton;
    private ProgressBar bar;

    private byte[] firmware;
    private String fileName = "";
    private OtaSender.Info info;
    private long sendStartedAt = 0;
    private int lastState = OtaSender.IDLE;

    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            refreshStatus();
            handler.postDelayed(this, 300);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);

        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_HORIZONTAL);
        page.setPadding(dp(20), dp(24), dp(20), dp(28));

        TextView back = pill(page, "‹  Volver", v -> onBackPressed());
        ((LinearLayout.LayoutParams) back.getLayoutParams()).gravity = Gravity.START;

        TextView title = text(page, "Actualizar a Troko", 34, Color.WHITE);
        title.setTypeface(Typeface.create("cursive", Typeface.BOLD));
        TextView sub = text(page, "instala una versión nueva de su programa sin cables", 15, 0xFFFFE3EC);
        sub.setTypeface(Typeface.create("serif", Typeface.ITALIC));

        // ---- Estado de Troko ----
        LinearLayout c1 = card(page, 18);
        robotLine = new TextView(this);
        robotLine.setTextColor(WINE);
        robotLine.setTextSize(15);
        c1.addView(robotLine);

        // ---- Archivo ----
        LinearLayout c2 = card(page, 14);
        TextView t = new TextView(this);
        t.setText("1. Elige el archivo");
        t.setTextColor(0xFFB02A5A);
        t.setTextSize(13);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        c2.addView(t);
        fileLine = new TextView(this);
        fileLine.setTextColor(WINE);
        fileLine.setTextSize(14);
        fileLine.setPadding(0, dp(6), 0, dp(10));
        fileLine.setText("Todavía no has elegido ninguno.\n\nEn el Arduino IDE: Programa > Exportar binarios compilados. "
                + "Usa el archivo que termina en .ino.bin (no el .merged.bin).");
        c2.addView(fileLine);
        pickButton = button(c2, "📁  Elegir archivo .bin", false, v -> pickFile());

        // ---- Envio ----
        LinearLayout c3 = card(page, 14);
        TextView t2 = new TextView(this);
        t2.setText("2. Enviar");
        t2.setTextColor(0xFFB02A5A);
        t2.setTextSize(13);
        t2.setTypeface(Typeface.DEFAULT_BOLD);
        c3.addView(t2);

        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setVisibility(View.GONE);
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(-1, dp(14));
        bp.topMargin = dp(10);
        c3.addView(bar, bp);

        progressLine = new TextView(this);
        progressLine.setTextColor(WINE);
        progressLine.setTextSize(14);
        progressLine.setPadding(0, dp(8), 0, dp(4));
        progressLine.setVisibility(View.GONE);
        c3.addView(progressLine);

        resultLine = new TextView(this);
        resultLine.setTextSize(14);
        resultLine.setPadding(0, dp(8), 0, dp(4));
        resultLine.setVisibility(View.GONE);
        c3.addView(resultLine);

        sendButton = button(c3, "⬆  Enviar a Troko", true, v -> confirmSend());
        cancelButton = button(c3, "✖  Cancelar", false, v -> BotService.cancelOta());
        cancelButton.setVisibility(View.GONE);

        TextView note = text(page, "Mantén el móvil cerca de Troko y esta pantalla abierta hasta que termine "
                + "(1-3 minutos). Si algo falla, Troko sigue con su programa de antes.", 12, 0xFFFFE3EC);
        note.setPadding(dp(6), dp(16), dp(6), 0);

        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);
        setContentView(scroll);
        refreshStatus();
    }

    // ---------------- LOGICA ----------------

    private void pickFile() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, PICK);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req != PICK || res != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        fileLine.setText("Leyendo el archivo...");
        new Thread(() -> {
            String name = queryName(uri);
            byte[] bytes = null;
            String error = null;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                if (in == null) throw new Exception("No se pudo abrir el archivo.");
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] buf = new byte[16384];
                int n;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                    if (out.size() > MAX_BYTES) throw new Exception("El archivo es demasiado grande para Troko.");
                }
                bytes = out.toByteArray();
            } catch (Exception e) {
                error = e.getMessage() == null ? "No se pudo leer el archivo." : e.getMessage();
            }
            final byte[] fb = bytes;
            final String fe = error;
            handler.post(() -> fileChosen(name, fb, fe));
        }).start();
    }

    private String queryName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, null, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) return c.getString(idx);
            }
        } catch (Exception ignored) {
            // sin nombre
        }
        return "firmware.bin";
    }

    private void fileChosen(String name, byte[] bytes, String error) {
        firmware = null;
        info = null;
        if (error != null) {
            fileLine.setText("⚠ " + error);
            refreshStatus();
            return;
        }
        fileName = name;
        info = OtaSender.inspect(name, bytes);
        if (!info.ok) {
            fileLine.setText("⚠ " + name + "\n" + info.problem);
        } else {
            firmware = bytes;
            fileLine.setText("✅ " + name + "\n"
                    + (info.size / 1024) + " KB"
                    + (info.project.isEmpty() ? "" : " · " + info.project)
                    + (info.date.isEmpty() ? "" : "\nCompilado: " + info.date));
        }
        refreshStatus();
    }

    private void confirmSend() {
        if (firmware == null) return;
        String compiled = info.project.isEmpty() ? fileName : info.project;
        new AlertDialog.Builder(this)
                .setTitle("¿Actualizar a Troko?")
                .setMessage("Se va a instalar «" + compiled + "» (" + (info.size / 1024) + " KB).\n\n"
                        + "No lo apagues ni te alejes hasta que termine. Si se corta, no se estropea: "
                        + "se queda con su programa de antes.")
                .setNegativeButton("Ahora no", null)
                .setPositiveButton("Actualizar", (d, w) -> {
                    String problem = BotService.startOta(firmware);
                    if (problem != null) {
                        resultLine.setVisibility(View.VISIBLE);
                        resultLine.setTextColor(0xFFB3261E);
                        resultLine.setText("⚠ " + problem);
                    } else {
                        resultLine.setVisibility(View.GONE);
                        sendStartedAt = SystemClock.elapsedRealtime();
                        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    }
                    refreshStatus();
                })
                .show();
    }

    private void refreshStatus() {
        boolean running = BotService.otaRunning();
        int st = BotService.otaState;

        // ---- Troko ----
        if (!BotService.robotReady) {
            robotLine.setText("🔌 Troko no está conectado ahora mismo.\nAcércate a él y espera a que se conecte.");
        } else {
            String v = BotService.robotFw > 0 ? "versión " + BotService.robotFw : "versión desconocida";
            String bat = BotService.robotBattery >= 0 ? BotService.robotBattery + "%" : "?";
            String can = BotService.otaCapable ? "" : "\n⚠ Este Troko aún no se puede actualizar por la app: súbele una vez la V44 por USB.";
            robotLine.setText("✅ Conectado · Programa: " + v + " · Batería: " + bat + can);
        }

        // ---- botones ----
        pickButton.setEnabled(!running);
        pickButton.setAlpha(running ? 0.4f : 1f);
        boolean canSend = firmware != null && BotService.robotReady && !running;
        sendButton.setEnabled(canSend);
        sendButton.setAlpha(canSend ? 1f : 0.4f);
        sendButton.setVisibility(running ? View.GONE : View.VISIBLE);
        cancelButton.setVisibility(running ? View.VISIBLE : View.GONE);

        // ---- progreso ----
        if (running) {
            int total = Math.max(1, BotService.otaTotal);
            int done = Math.min(BotService.otaAcked, total);
            bar.setVisibility(View.VISIBLE);
            bar.setProgress((int) (done * 1000L / total));
            progressLine.setVisibility(View.VISIBLE);
            long secs = Math.max(1, (SystemClock.elapsedRealtime() - sendStartedAt) / 1000);
            long speed = done / secs;
            String eta = "";
            if (speed > 0 && done > 4096) {
                long left = (total - done) / speed;
                eta = " · faltan " + (left >= 60 ? (left / 60) + " min " + (left % 60) + " s" : left + " s");
            }
            String phase = st == OtaSender.BEGIN ? "Preparando la memoria de Troko..."
                    : st == OtaSender.FINISHING ? "Comprobando e instalando..."
                    : "Enviando " + (done * 100L / total) + "%  (" + (done / 1024) + " / " + (total / 1024) + " KB)" + eta;
            progressLine.setText(phase);
        } else if (st == OtaSender.DONE && lastState != OtaSender.DONE) {
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            bar.setProgress(1000);
            progressLine.setVisibility(View.GONE);
            resultLine.setVisibility(View.VISIBLE);
            resultLine.setTextColor(0xFF1B7F3B);
            resultLine.setText("✅ ¡Listo! Troko se está reiniciando con el programa nuevo. "
                    + "Se volverá a conectar solo en unos segundos.");
            firmware = null;
        } else if (st == OtaSender.ERROR && lastState != OtaSender.ERROR) {
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            bar.setVisibility(View.GONE);
            progressLine.setVisibility(View.GONE);
            resultLine.setVisibility(View.VISIBLE);
            resultLine.setTextColor(0xFFB3261E);
            resultLine.setText("⚠ " + OtaSender.errorText(BotService.otaError)
                    + "\nTroko sigue con su programa de antes.");
        }
        lastState = st;
    }

    // ---------------- DISEÑO ----------------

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

    private LinearLayout card(LinearLayout box, int top) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(20), dp(16), dp(20), dp(16));
        card.setBackground(round(0xF2FFF0F5, 22));
        box.addView(card, sized(-1, -2, top));
        return card;
    }

    @SuppressLint("NewApi")
    private TextView button(LinearLayout box, String label, boolean main, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextSize(15);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(18), dp(14), dp(18), dp(14));
        b.setTextColor(main ? Color.WHITE : ROSE);
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44D6336C),
                round(main ? ROSE : PALE, 28), null));
        b.setOnClickListener(click);
        box.addView(b, sized(-1, -2, 10));
        return b;
    }

    private TextView pill(LinearLayout box, String label, View.OnClickListener click) {
        TextView b = button(box, label, false, click);
        LinearLayout.LayoutParams p = (LinearLayout.LayoutParams) b.getLayoutParams();
        p.width = -2;
        p.topMargin = 0;
        b.setPadding(dp(18), dp(10), dp(18), dp(10));
        return b;
    }

    @Override
    public void onBackPressed() {
        if (BotService.otaRunning()) return;     // no salir en mitad de una actualizacion
        super.onBackPressed();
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
