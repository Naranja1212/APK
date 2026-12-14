package com.minifacebot.app;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.List;

// Pantalla para jugar con el robot: acariciarlo, hacerle cosquillas, picarle,
// ponerle cualquiera de sus animaciones o juegos y ajustar el sonido.
public class PlayActivity extends Activity {

    private static final int WINE = 0xFF6D214F;
    private static final int ROSE = 0xFFD6336C;
    private static final int PALE = 0xFFFFDCE7;

    // Misma numeracion que el catalogo del robot (ANIMS[] en el .ino)
    private static final String[] ANIM_EMOJI = {
            "😐", "👂", "🤔", "🎉", "🥰", "😎",
            "😊", "😂", "😆", "😉", "😏", "😬",
            "😳", "😅", "😮", "😱", "😠", "😢",
            "🧐", "🤨", "🙄", "💃", "😜", "😨",
            "🥱", "🌀", "⚽", "🪰", "🤹", "🏓",
            "🛋", "💫"};
    private static final String[] ANIM_NAME = {
            "Reposo", "Escucha", "Pensando", "Éxito", "Cariño", "Cool",
            "Feliz", "Risa", "Risa ojos", "Cómplice", "Seguro", "Oops",
            "Vergüenza", "Risa apenada", "Sorpresa", "Shock", "Enfado", "Tristeza",
            "Curioso", "Sospecha", "Aburrido", "Balanceo", "Guiño", "Susto",
            "Sueño", "Confuso", "Pelota", "Mosca", "Malabares", "Pong",
            "Descanso", "Mareo"};

    private static final String[] VOLUME_LABEL = {"🔇", "🔈", "🔉", "🔊"};

    private final Handler handler = new Handler(Looper.getMainLooper());
    private SharedPreferences prefs;

    private HeartsView hearts;
    private TextView robotLine;
    private TextView hint;
    private View loveFill, loveRest;
    private PetPadView pad;
    private Switch autoSwitch;
    private final List<TextView> volumeChips = new ArrayList<>();
    private TextView modePet, modeTickle;

    private boolean tickle = false;
    private boolean wasReady = false;
    private int seenShakes;
    private int seenAnim = -2;
    private int lastVolumeShown = -2;
    private long petStartedAt = 0, lastPetHearts = 0;
    private long lastNoReadyToast = 0;

    private final Runnable refresh = new Runnable() {
        @Override
        public void run() {
            refreshStatus();
            handler.postDelayed(this, 400);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences("bot", MODE_PRIVATE);
        seenShakes = BotService.shakes;

        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_HORIZONTAL);
        page.setPadding(dp(20), dp(24), dp(20), dp(28));

        // ---- Cabecera ----
        TextView back = pill(page, "‹  Volver", false, v -> finish());
        ((LinearLayout.LayoutParams) back.getLayoutParams()).width = -2;
        ((LinearLayout.LayoutParams) back.getLayoutParams()).gravity = Gravity.START;

        TextView title = text(page, "Jugar con él", 40, Color.WHITE);
        title.setTypeface(Typeface.create("cursive", Typeface.BOLD));
        TextView sub = text(page, "acaricialo, picale, mándale hacer cosas", 15, 0xFFFFE3EC);
        sub.setTypeface(Typeface.create("serif", Typeface.ITALIC));

        // ---- Estado del robot ----
        LinearLayout card = card(page, 18);
        robotLine = new TextView(this);
        robotLine.setTextColor(WINE);
        robotLine.setTextSize(15);
        card.addView(robotLine);

        TextView loveLabel = new TextView(this);
        loveLabel.setText("Cariño que siente");
        loveLabel.setTextColor(0xFFB02A5A);
        loveLabel.setTextSize(12);
        loveLabel.setPadding(0, dp(10), 0, dp(4));
        card.addView(loveLabel);

        LinearLayout bar = new LinearLayout(this);
        bar.setBackground(round(PALE, 8));
        loveFill = new View(this);
        loveFill.setBackground(round(ROSE, 8));
        loveRest = new View(this);
        bar.addView(loveFill, new LinearLayout.LayoutParams(0, dp(12), 0f));
        bar.addView(loveRest, new LinearLayout.LayoutParams(0, dp(12), 1f));
        card.addView(bar, new LinearLayout.LayoutParams(-1, dp(12)));

        hint = new TextView(this);
        hint.setTextColor(0xFFB02A5A);
        hint.setTextSize(13);
        hint.setPadding(0, dp(10), 0, 0);
        hint.setText("Toca la carita de abajo para acariciarlo 💕");
        card.addView(hint);

        // ---- Zona de caricias ----
        LinearLayout modes = row(page, 14);
        modePet = chip(modes, "🥰  Caricias", true, v -> setTickle(false));
        modeTickle = chip(modes, "😆  Cosquillas", false, v -> setTickle(true));

        pad = new PetPadView(this, new PetPadView.Listener() {
            @Override
            public void onStart() {
                petStartedAt = SystemClock.uptimeMillis();
                lastPetHearts = petStartedAt;
                command(tickle ? "TICKLE:START" : "PET:START");
            }

            @Override
            public void onMove(int x, int y) {
                command((tickle ? "TICKLE:MOVE:" : "PET:MOVE:") + x + "," + y);
                // tras un rato de mimos, lluvia suave de corazones en la pantalla
                long now = SystemClock.uptimeMillis();
                if (!tickle && now - petStartedAt > 3000 && now - lastPetHearts > 1500) {
                    lastPetHearts = now;
                    hearts.burst(6);
                }
            }

            @Override
            public void onEnd() {
                command(tickle ? "TICKLE:END" : "PET:END");
            }
        });
        page.addView(pad, sized(-1, dp(230), 10));

        // ---- Acciones rápidas ----
        LinearLayout quick = row(page, 14);
        chip(quick, "👉  Picarle", false, v -> command("POKE"));
        chip(quick, "🎲  Sorpréndeme", true, v -> {
            if (command("ANIM:RANDOM")) hint.setText("Una animación al azar 🎲");
        });

        LinearLayout sleep = row(page, 10);
        chip(sleep, "😴  Dormir", false, v -> command("SLEEP"));
        chip(sleep, "☀  Despertar", false, v -> command("WAKE"));

        autoSwitch = new Switch(this);
        autoSwitch.setText("Que se entretenga solo (gestos y juegos al azar)");
        autoSwitch.setTextColor(Color.WHITE);
        autoSwitch.setChecked(prefs.getBoolean("auto", true));
        autoSwitch.setPadding(dp(4), dp(14), dp(4), dp(4));
        autoSwitch.setOnCheckedChangeListener((b, checked) -> {
            prefs.edit().putBoolean("auto", checked).apply();
            command(checked ? "AUTO:ON" : "AUTO:OFF");
        });
        page.addView(autoSwitch, sized(-1, -2, 6));

        // ---- Juegos ----
        section(page, "Juegos");
        LinearLayout games1 = row(page, 8);
        chip(games1, "⚽  Pelota", false, v -> command("GAME:BALL"));
        chip(games1, "🪰  Mosca", false, v -> command("GAME:FLY"));
        LinearLayout games2 = row(page, 8);
        chip(games2, "🤹  Malabares", false, v -> command("GAME:JUGGLE"));
        chip(games2, "🏓  Pong", false, v -> command("GAME:PONG"));
        LinearLayout games3 = row(page, 8);
        chip(games3, "⏹  Parar el juego", false, v -> command("GAME:STOP"));

        // ---- Todas las animaciones ----
        section(page, "Todas sus animaciones");
        LinearLayout current = null;
        for (int i = 0; i < ANIM_NAME.length; i++) {
            if (i % 3 == 0) current = row(page, 8);
            final int id = i;
            chip(current, ANIM_EMOJI[i] + "  " + ANIM_NAME[i], false, v -> {
                if (command("ANIM:" + id)) hint.setText("Ahora: " + ANIM_NAME[id]);
            });
        }
        // La ultima fila queda a medias: un hueco para que los botones no se estiren
        for (int i = ANIM_NAME.length % 3; i != 0 && i < 3; i++) {
            current.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1f));
        }

        // ---- Sonido ----
        section(page, "Sonido del robot");
        LinearLayout sound = row(page, 8);
        for (int i = 0; i < VOLUME_LABEL.length; i++) {
            final int level = i;
            volumeChips.add(chip(sound, VOLUME_LABEL[i], false, v -> {
                if (command("SOUND:" + level)) markVolume(level);
            }));
        }
        LinearLayout test = row(page, 8);
        chip(test, "🔔  Probar sonido", false, v -> command("SOUND:TEST"));

        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);

        hearts = new HeartsView(this);
        FrameLayout root = new FrameLayout(this);
        root.addView(scroll);
        root.addView(hearts);
        setContentView(root);

        setTickle(false);
        refreshStatus();
    }

    // ---------------- LOGICA ----------------

    // Manda un comando; si el robot no esta listo avisa de vez en cuando
    private boolean command(String text) {
        if (BotService.sendCommand(text)) return true;
        long now = SystemClock.uptimeMillis();
        if (now - lastNoReadyToast > 4000) {
            lastNoReadyToast = now;
            toast("El robot aún no está conectado 💕 (mira \"Nuestra conexión\")");
        }
        return false;
    }

    private void setTickle(boolean value) {
        tickle = value;
        pad.setTickle(value);
        paintChip(modePet, !value);
        paintChip(modeTickle, value);
    }

    private void markVolume(int level) {
        for (int i = 0; i < volumeChips.size(); i++) paintChip(volumeChips.get(i), i == level);
        lastVolumeShown = level;
    }

    private void refreshStatus() {
        boolean ready = BotService.robotReady;

        StringBuilder line = new StringBuilder();
        line.append(ready ? "💚  Conectado" : "🤍  " + BotService.botStatus);
        if (ready) {
            if (BotService.robotBattery >= 0) line.append("   🔋 ").append(BotService.robotBattery).append(" %");
            line.append(BotService.robotSleeping ? "   😴 duerme" : "   😊 despierto");
        }
        robotLine.setText(line);

        // Barra de cariño
        float love = Math.max(0, Math.min(100, BotService.robotAffection)) / 100f;
        ((LinearLayout.LayoutParams) loveFill.getLayoutParams()).weight = love;
        ((LinearLayout.LayoutParams) loveRest.getLayoutParams()).weight = 1f - love;
        loveFill.requestLayout();

        // Al conectar: sincroniza lo que se guarda en el movil
        if (ready && !wasReady) {
            BotService.sendCommand(prefs.getBoolean("auto", true) ? "AUTO:ON" : "AUTO:OFF");
        }
        wasReady = ready;

        int volume = BotService.robotVolume;
        if (volume >= 0 && volume < volumeChips.size() && volume != lastVolumeShown) markVolume(volume);

        if (BotService.shakes != seenShakes) {
            seenShakes = BotService.shakes;
            hint.setText("¡Lo han agitado! 😵");
        }
        int anim = BotService.robotAnim;
        if (anim != seenAnim && anim >= 0 && anim < ANIM_NAME.length) {
            seenAnim = anim;
            hint.setText("Ahora: " + ANIM_EMOJI[anim] + " " + ANIM_NAME[anim]);
        }
        long busy = BotService.robotBusyAt;
        if (busy != 0 && SystemClock.elapsedRealtime() - busy < 1500) {
            hint.setText("Está en el menú o jugando al pong con otro 🏓");
        }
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

    private void section(LinearLayout box, String label) {
        TextView t = new TextView(this);
        t.setText(label);
        t.setTextSize(18);
        t.setTextColor(Color.WHITE);
        t.setTypeface(Typeface.create("serif", Typeface.BOLD_ITALIC));
        box.addView(t, sized(-1, -2, 26));
    }

    private LinearLayout row(LinearLayout box, int top) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        box.addView(row, sized(-1, -2, top));
        return row;
    }

    // Boton de una fila: se reparten el ancho a partes iguales
    private TextView chip(LinearLayout row, String label, boolean main, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextSize(13);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(6), dp(12), dp(6), dp(12));
        paintChip(b, main);
        b.setOnClickListener(v -> {
            v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
            click.onClick(v);
        });
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(0, -1, 1f);   // misma altura que el de al lado
        params.leftMargin = row.getChildCount() == 0 ? 0 : dp(8);
        row.addView(b, params);
        return b;
    }

    @SuppressLint("NewApi")
    private void paintChip(TextView b, boolean main) {
        b.setTextColor(main ? Color.WHITE : ROSE);
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44D6336C),
                round(main ? ROSE : PALE, 26), null));
    }

    private TextView pill(LinearLayout box, String label, boolean main, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(label);
        b.setTextSize(15);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(18), dp(10), dp(18), dp(10));
        paintChip(b, main);
        b.setOnClickListener(click);
        box.addView(b, sized(-2, -2, 0));
        return b;
    }

    private void toast(String text) {
        Toast.makeText(this, text, Toast.LENGTH_SHORT).show();
    }

    @Override
    protected void onResume() {
        super.onResume();
        BotService.setFastLink(true);        // mientras juegas, enlace rapido
        handler.post(refresh);
    }

    @Override
    protected void onPause() {
        super.onPause();
        handler.removeCallbacks(refresh);
        BotService.sendCommand("PET:END");   // por si se queda el dedo a medias al salir
        BotService.setFastLink(false);       // al salir, enlace tranquilo (ahorra pila del robot)
    }
}
