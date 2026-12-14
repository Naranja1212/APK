package com.minifacebot.app;

import android.annotation.SuppressLint;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.SystemClock;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Collections;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// Servicio en segundo plano: escucha al robot por Bluetooth
// y envia/recibe avisos por internet usando ntfy.sh
@SuppressLint("MissingPermission")
public class BotService extends Service {

    static final String ACTION_SEND = "com.minifacebot.app.SEND";

    static volatile boolean running = false;
    static volatile String botStatus = "desconectado";
    static volatile String netStatus = "desconectado";
    static volatile String sendStatus = "-";
    static volatile int events = 0;          // la pantalla lanza corazones al cambiar
    static volatile String lastEvent = "";

    // Estado del robot (lo avisa por Bluetooth) y si ya acepta comandos
    static volatile boolean robotReady = false;
    static volatile int robotBattery = -1;
    static volatile int robotAffection = -1;
    static volatile int robotVolume = -1;
    static volatile int robotAnim = -1;
    static volatile boolean robotSleeping = false;
    static volatile int shakes = 0;              // veces que lo han agitado
    static volatile long robotBusyAt = 0;        // ultima vez que dijo "estoy ocupado" (menu o pong a dos)

    private static volatile BotService instance;
    private static volatile boolean fastLink = false;   // true mientras se juega: respuesta rapida
    private static final int MTU = 247;          // comandos largos y actualizaciones rapidas (si el movil da menos, se adapta)
    private static final UUID OTA_ID =
            UUID.fromString("12345678-1234-1234-1234-123456789002");
    private BluetoothGattCharacteristic otaChr;
    private int mtuNow = 23;
    private OtaSender ota;
    static volatile int robotFw = -1;            // version de firmware que cuenta Troko
    static volatile boolean otaCapable = false;  // Troko tiene la caracteristica de actualizacion
    static volatile int otaState = OtaSender.IDLE;
    static volatile int otaError = 0;
    static volatile int otaSent = 0, otaAcked = 0, otaTotal = 0;
    static volatile long otaElapsed = 0;

    private static final String SERVER = "https://ntfy.sh/minifacebot-";

    private static final UUID SERVICE_ID =
            UUID.fromString("12345678-1234-1234-1234-123456789000");
    private static final UUID CHARACTERISTIC_ID =
            UUID.fromString("12345678-1234-1234-1234-123456789001");
    private static final UUID NOTIFY_CONFIG_ID =
            UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final ExecutorService sender = Executors.newSingleThreadExecutor();

    private SharedPreferences prefs;
    private volatile boolean alive;
    private volatile HttpURLConnection stream;
    private Thread listener;

    private BluetoothLeScanner scanner;
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic chr;      // por donde se escriben los comandos
    private final ArrayDeque<String> outQueue = new ArrayDeque<>();
    private boolean writing = false;
    private long writeStarted = 0;
    private int writeFails = 0;
    private boolean scanning = false;
    private long lastSend = 0;

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onCreate() {
        super.onCreate();
        prefs = getSharedPreferences("bot", MODE_PRIVATE);

        NotificationManager manager = getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(
                "service", "Nuestra conexión", NotificationManager.IMPORTANCE_LOW));
        manager.createNotificationChannel(new NotificationChannel(
                "messages", "Latidos de tu amor", NotificationManager.IMPORTANCE_HIGH));

        startForeground(1, new Notification.Builder(this, "service")
                .setSmallIcon(R.drawable.ic_heart)
                .setColor(0xFFD6336C)
                .setContentTitle("Seguimos conectados \uD83D\uDC9E")
                .setContentIntent(openApp())
                .build());

        alive = true;
        running = true;
        instance = this;

        listener = new Thread(this::listen);
        listener.start();

        handler.post(watchdog);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_SEND.equals(intent.getAction())) {
            send();
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        alive = false;
        running = false;
        instance = null;
        handler.removeCallbacksAndMessages(null);
        stopScan();
        closeGatt();
        listener.interrupt();
        HttpURLConnection open = stream;
        if (open != null) {
            new Thread(open::disconnect).start();
        }
        sender.shutdown();
        botStatus = "desconectado";
        netStatus = "desconectado";
        super.onDestroy();
    }

    private PendingIntent openApp() {
        return PendingIntent.getActivity(this, 0,
                new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
    }

    // ---------------- COMANDOS AL ROBOT ----------------
    // Protocolo de texto: ver Protocolo_App_MiniTroko.md (PET:, TICKLE:, POKE, ANIM:, GAME:, SOUND:...)

    // Manda un comando al robot. Devuelve false si todavia no esta conectado y listo.
    static boolean sendCommand(String command) {
        final BotService service = instance;
        if (service == null || !robotReady) return false;
        service.handler.post(() -> service.enqueue(command));
        return true;
    }

    // ---------------- ACTUALIZAR EL FIRMWARE ----------------

    /** Empieza a enviar un firmware. Devuelve null si va bien, o el motivo por el que no puede. */
    static String startOta(byte[] fw) {
        final BotService service = instance;
        if (service == null) return "El servicio de Troko no esta activo.";
        if (!robotReady) return "Troko no esta conectado.";
        if (!otaCapable) return "Esta version de Troko aun no sabe actualizarse por la app. "
                + "Sube una vez el firmware V44 por USB y luego ya podras hacerlo desde aqui.";
        if (robotBattery >= 0 && robotBattery < 30) return "A Troko le queda poca bateria (menos del 30%). Cargalo antes.";
        if (otaState == OtaSender.BEGIN || otaState == OtaSender.SENDING || otaState == OtaSender.FINISHING)
            return "Ya hay una actualizacion en curso.";
        final String[] result = new String[1];
        final java.util.concurrent.CountDownLatch done = new java.util.concurrent.CountDownLatch(1);
        service.handler.post(() -> {
            result[0] = service.beginOta(fw);
            done.countDown();
        });
        try {
            if (!done.await(5, java.util.concurrent.TimeUnit.SECONDS)) return "Troko no responde.";
        } catch (InterruptedException e) {
            return "Interrumpido.";
        }
        return result[0];
    }

    static void cancelOta() {
        final BotService service = instance;
        if (service == null) return;
        service.handler.post(() -> { if (service.ota != null) service.ota.cancel(); });
    }

    static boolean otaRunning() {
        return otaState == OtaSender.BEGIN || otaState == OtaSender.SENDING || otaState == OtaSender.FINISHING;
    }

    private String beginOta(byte[] fw) {
        if (gatt == null || otaChr == null) return "Troko no esta conectado.";
        if (ota == null) {
            ota = new OtaSender(otaLink, this::publishOta);
        }
        outQueue.clear();
        gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH);
        String problem = ota.start(fw, SystemClock.elapsedRealtime());
        if (problem == null) handler.postDelayed(otaWatch, 1000);
        return problem;
    }

    private final OtaSender.Link otaLink = new OtaSender.Link() {
        @Override
        @SuppressWarnings("deprecation")
        public boolean write(byte[] frame, boolean noResponse) {
            if (gatt == null || otaChr == null) return false;
            otaChr.setWriteType(noResponse
                    ? BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
                    : BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
            otaChr.setValue(frame);
            boolean ok = gatt.writeCharacteristic(otaChr);
            if (!ok) handler.postDelayed(() -> { if (ota != null) ota.pump(); }, 20);
            return ok;
        }

        @Override
        public int payload() {
            return Math.max(20, Math.min(mtuNow - 3, 244));
        }
    };

    private final Runnable otaWatch = new Runnable() {
        @Override
        public void run() {
            if (ota == null || !ota.running()) return;
            ota.tick(SystemClock.elapsedRealtime());
            if (ota.running()) handler.postDelayed(this, 1000);
        }
    };

    private void publishOta() {
        if (ota == null) return;
        otaState = ota.state;
        otaError = ota.errorCode;
        otaSent = ota.sent;
        otaAcked = ota.acked;
        otaTotal = ota.total();
        otaElapsed = ota.elapsedMs(SystemClock.elapsedRealtime());
        if (!ota.running()) applyLinkSpeed();
    }

    private static boolean isStream(String command) {
        return command.startsWith("PET:MOVE") || command.startsWith("TICKLE:MOVE")
                || command.startsWith("LOOK:");
    }

    private void enqueue(String command) {
        if (chr == null || gatt == null) return;
        if (otaRunning()) return;             // mientras se actualiza, el canal es solo para eso
        // Los movimientos del dedo llegan muy seguidos: si hay uno esperando, solo importa el ultimo
        if (isStream(command) && !outQueue.isEmpty() && isStream(outQueue.peekLast())) {
            outQueue.pollLast();
        }
        if (outQueue.size() >= 20) outQueue.pollFirst();
        outQueue.addLast(command);
        pump();
    }

    // Android solo admite una escritura a la vez: se manda la siguiente al confirmarse la anterior
    @SuppressWarnings("deprecation")
    private void pump() {
        if (chr == null || gatt == null) return;
        long now = SystemClock.elapsedRealtime();
        if (writing && now - writeStarted > 1500) writing = false;   // por si se pierde la confirmacion
        if (writing) return;

        String command = outQueue.pollFirst();
        if (command == null) return;

        chr.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
        chr.setValue(command.getBytes(StandardCharsets.UTF_8));
        writing = gatt.writeCharacteristic(chr);
        writeStarted = now;

        if (!writing) {
            if (++writeFails > 10) {          // algo va mal: se descarta lo pendiente
                outQueue.clear();
                writeFails = 0;
            } else {
                outQueue.addFirst(command);
                handler.postDelayed(this::pump, 80);
            }
        } else {
            writeFails = 0;
        }
    }

    private void resetLink() {
        chr = null;
        otaChr = null;
        otaCapable = false;
        robotFw = -1;
        mtuNow = 23;
        if (ota != null) ota.linkLost();
        robotReady = false;
        outQueue.clear();
        writing = false;
        writeFails = 0;
    }

    // Se da por listo cuando ya hay MTU grande (o tras una espera) para poder escribir
    private void markReady(BluetoothGatt g) {
        if (gatt != g || chr != null) return;
        BluetoothGattService service = g.getService(SERVICE_ID);
        chr = service == null ? null : service.getCharacteristic(CHARACTERISTIC_ID);
        if (chr == null) return;
        otaChr = service.getCharacteristic(OTA_ID);
        otaCapable = otaChr != null;
        outQueue.clear();
        writing = false;
        robotReady = true;
        applyLinkSpeed();
        enqueue("STATUS");                    // que cuente como esta (bateria, cariño, volumen...)
    }

    // Enlace Bluetooth tranquilo (el robot despierta menos veces y gasta menos pila),
    // salvo mientras estas en la pantalla de juego, donde hace falta respuesta rapida.
    static void setFastLink(boolean fast) {
        fastLink = fast;
        final BotService service = instance;
        if (service != null) service.handler.post(service::applyLinkSpeed);
    }

    private void applyLinkSpeed() {
        if (gatt == null || !robotReady) return;
        gatt.requestConnectionPriority(fastLink
                ? BluetoothGatt.CONNECTION_PRIORITY_BALANCED
                : BluetoothGatt.CONNECTION_PRIORITY_LOW_POWER);
    }

    // Avisos del robot: B:bateria A:carino V:volumen O:postura S:SLEEP|AWAKE N:animacion EV:SHAKE BUSY
    private void parseRobot(String v) {
        try {
            if (v.startsWith("B:")) robotBattery = Integer.parseInt(v.substring(2));
            else if (v.startsWith("A:")) robotAffection = Integer.parseInt(v.substring(2));
            else if (v.startsWith("V:")) robotVolume = Integer.parseInt(v.substring(2));
            else if (v.startsWith("FW:")) robotFw = Integer.parseInt(v.substring(3));
            else if (v.startsWith("OTA:")) { if (ota != null) ota.onRobot(v, SystemClock.elapsedRealtime()); }
            else if (v.startsWith("N:")) robotAnim = Integer.parseInt(v.substring(2));
            else if (v.equals("S:SLEEP")) robotSleeping = true;
            else if (v.equals("S:AWAKE")) robotSleeping = false;
            else if (v.equals("EV:SHAKE")) shakes++;
            else if (v.equals("BUSY")) robotBusyAt = SystemClock.elapsedRealtime();
        } catch (NumberFormatException ignored) {
            // aviso que no entendemos
        }
    }

    // ---------------- INTERNET ----------------

    private void send() {
        long now = SystemClock.elapsedRealtime();
        if (lastSend != 0 && now - lastSend < 3000) return;  // evita spam
        lastSend = now;
        sendStatus = "enviando...";

        sender.execute(() -> {
            HttpURLConnection c = null;
            try {
                JSONObject data = new JSONObject();
                data.put("from", prefs.getString("id", ""));
                data.put("name", prefs.getString("name", ""));

                c = (HttpURLConnection)
                        new URL(SERVER + prefs.getString("code", "")).openConnection();
                c.setConnectTimeout(10000);
                c.setReadTimeout(10000);
                c.setRequestMethod("POST");
                c.setDoOutput(true);
                try (OutputStream out = c.getOutputStream()) {
                    out.write(data.toString().getBytes(StandardCharsets.UTF_8));
                }
                int result = c.getResponseCode();
                sendStatus = result == 200 ? "enviado" : "error " + result;
                if (result == 200) {
                    lastEvent = "Tu latido va de camino \uD83D\uDC8C";
                    events++;
                }
            } catch (Exception e) {
                sendStatus = "sin conexión";
            } finally {
                if (c != null) c.disconnect();
            }
        });
    }

    private void listen() {
        while (alive) {
            try {
                String address = SERVER + prefs.getString("code", "") + "/json";
                String lastId = prefs.getString("lastId", "");
                if (!lastId.isEmpty()) address += "?since=" + lastId;

                HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
                stream = c;
                c.setConnectTimeout(10000);
                c.setReadTimeout(100000);  // el servidor manda senales periodicas

                if (c.getResponseCode() != 200) {
                    throw new Exception("HTTP " + c.getResponseCode());
                }
                netStatus = "conectado";

                try (BufferedReader in = new BufferedReader(new InputStreamReader(
                        c.getInputStream(), StandardCharsets.UTF_8))) {
                    String line;
                    while (alive && (line = in.readLine()) != null) {
                        handle(line);
                    }
                }
            } catch (Exception e) {
                netStatus = "reintentando...";
            }

            if (!alive) return;
            try {
                Thread.sleep(5000);
            } catch (InterruptedException e) {
                return;
            }
        }
    }

    private void handle(String line) {
        try {
            JSONObject event = new JSONObject(line);
            if (!"message".equals(event.optString("event"))) return;

            prefs.edit().putString("lastId", event.getString("id")).apply();

            JSONObject data = new JSONObject(event.getString("message"));
            if (data.getString("from").equals(prefs.getString("id", ""))) return;

            String who = data.optString("name", "Tu amor");

            Notification notification = new Notification.Builder(this, "messages")
                    .setSmallIcon(R.drawable.ic_heart)
                    .setColor(0xFFD6336C)
                    .setContentTitle(who + " está pensando en ti \uD83D\uDC97")
                    .setContentText("Te ha enviado un latido")
                    .setContentIntent(openApp())
                    .setAutoCancel(true)
                    .build();

            getSystemService(NotificationManager.class).notify(2, notification);
            lastEvent = who + " está pensando en ti \uD83D\uDC97";
            events++;
        } catch (Exception ignored) {
            // mensaje que no es de esta app
        }
    }

    // ---------------- BLUETOOTH ----------------

    private final Runnable watchdog = new Runnable() {
        @Override
        public void run() {
            BluetoothAdapter adapter =
                    getSystemService(BluetoothManager.class).getAdapter();

            if (adapter == null || !adapter.isEnabled()) {
                closeGatt();
                scanning = false;
                botStatus = "activa el Bluetooth";
            } else if (gatt == null && !scanning) {
                startScan(adapter);
            }
            handler.postDelayed(this, 10000);
        }
    };

    private void startScan(BluetoothAdapter adapter) {
        scanner = adapter.getBluetoothLeScanner();
        if (scanner == null) return;

        ScanFilter filter = new ScanFilter.Builder()
                .setServiceUuid(new ParcelUuid(SERVICE_ID))
                .build();
        ScanSettings settings = new ScanSettings.Builder()
                .setScanMode(ScanSettings.SCAN_MODE_BALANCED)
                .build();

        scanning = true;
        botStatus = "buscando...";
        scanner.startScan(Collections.singletonList(filter), settings, scanCallback);
    }

    private void stopScan() {
        if (scanning && scanner != null) {
            try {
                scanner.stopScan(scanCallback);
            } catch (Exception ignored) {
            }
        }
        scanning = false;
    }

    private void closeGatt() {
        resetLink();
        if (gatt != null) {
            gatt.close();
            gatt = null;
        }
    }

    private final ScanCallback scanCallback = new ScanCallback() {
        @Override
        public void onScanResult(int type, ScanResult result) {
            handler.post(() -> {
                if (!alive || gatt != null) return;
                stopScan();
                botStatus = "conectando...";
                BluetoothDevice device = result.getDevice();
                gatt = device.connectGatt(BotService.this, false, gattCallback,
                        BluetoothDevice.TRANSPORT_LE);
            });
        }

        @Override
        public void onScanFailed(int error) {
            handler.post(() -> {
                scanning = false;
                botStatus = "error de búsqueda " + error;
            });
        }
    };

    @SuppressWarnings("deprecation")
    private final BluetoothGattCallback gattCallback = new BluetoothGattCallback() {
        @Override
        public void onConnectionStateChange(BluetoothGatt g, int result, int newState) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                g.discoverServices();
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                handler.post(() -> {
                    g.close();
                    if (gatt == g) {
                        resetLink();
                        gatt = null;
                        botStatus = "desconectado, reintentando...";
                    }
                });
            }
        }

        @Override
        public void onServicesDiscovered(BluetoothGatt g, int result) {
            BluetoothGattService service = g.getService(SERVICE_ID);
            BluetoothGattCharacteristic c = service == null
                    ? null : service.getCharacteristic(CHARACTERISTIC_ID);
            BluetoothGattDescriptor config = c == null
                    ? null : c.getDescriptor(NOTIFY_CONFIG_ID);

            if (config == null) {
                g.disconnect();
                return;
            }

            g.setCharacteristicNotification(c, true);
            config.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
            g.writeDescriptor(config);
        }

        @Override
        public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int result) {
            if (result == BluetoothGatt.GATT_SUCCESS) {
                botStatus = "conectado";
                // Pide mas MTU para los comandos largos; si no contesta, sigue igualmente
                g.requestMtu(MTU);
                handler.postDelayed(() -> markReady(g), 1500);
            } else {
                g.disconnect();
            }
        }

        @Override
        public void onMtuChanged(BluetoothGatt g, int mtu, int status) {
            handler.post(() -> {
                if (status == BluetoothGatt.GATT_SUCCESS) mtuNow = mtu;
                markReady(g);
            });
        }

        @Override
        public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            final boolean isOta = c.getUuid().equals(OTA_ID);
            handler.post(() -> {
                if (isOta) {
                    if (ota == null) return;
                    if (status != BluetoothGatt.GATT_SUCCESS) ota.writeFailed();
                    else ota.onWriteDone();
                    return;
                }
                writing = false;
                pump();
            });
        }

        @Override
        public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c) {
            byte[] raw = c.getValue();
            if (raw == null) return;
            String value = new String(raw, StandardCharsets.UTF_8).trim();
            if (value.startsWith("SEND_WHATSAPP")) {
                handler.post(() -> {
                    if (alive) send();
                });
            } else {
                handler.post(() -> parseRobot(value));
            }
        }
    };
}
