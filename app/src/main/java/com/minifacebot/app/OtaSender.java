package com.minifacebot.app;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

/**
 * Envia un firmware (.bin) a Troko por Bluetooth.
 * No usa nada de Android para poder probarse en el ordenador.
 *
 * Paquetes por la caracteristica OTA:
 *   0x01 EMPEZAR : tamano (4 bytes LE) + MD5 (16) + clave (16)
 *   0x02 DATOS   : trozo del archivo
 *   0x03 FIN
 *   0x04 CANCELAR
 * Troko contesta con: OTA:READY, OTA:A:n (n = bytes ya guardados), OTA:OK, OTA:ERR:c
 */
public class OtaSender {

    /** MISMA clave que OTA_SECRET en el .ino (16 caracteres). */
    public static final String SECRET = "MiniTroko-OTA-26";

    public interface Link {
        /** Escribe un paquete. false = el movil no puede ahora, se reintenta luego. */
        boolean write(byte[] frame, boolean noResponse);
        /** Bytes utiles por paquete (MTU - 3). */
        int payload();
    }

    public interface Listener {
        void onChange();
    }

    public static final int IDLE = 0, BEGIN = 1, SENDING = 2, FINISHING = 3, DONE = 4, ERROR = 5;

    // Codigos propios de la app (los del robot son 1-14 y 100-107)
    public static final int E_APP_TIMEOUT = 201;
    public static final int E_APP_LINK = 106;
    public static final int E_APP_CANCEL = 200;
    public static final int E_APP_WRITE = 202;

    public static final int WINDOW = 12288;          // bytes sin confirmar como maximo (el robot guarda 16384)

    private final Link link;
    private final Listener listener;
    private byte[] fw;
    private byte[] md5;

    public volatile int state = IDLE;
    public volatile int errorCode = 0;
    public volatile int sent = 0;             // bytes entregados al Bluetooth
    public volatile int acked = 0;            // bytes que el robot dice haber guardado
    private int offset = 0;
    private boolean busy = false;             // hay una escritura con respuesta en curso
    private boolean inPump = false;
    private boolean endSent = false;
    private byte[] pending = null;            // paquete que no se pudo escribir y se reintenta
    private boolean pendingNoResp = false;
    private long startedAt = 0;
    private long lastProgress = 0;

    public OtaSender(Link link, Listener listener) {
        this.link = link;
        this.listener = listener;
    }

    public int total() { return fw == null ? 0 : fw.length; }

    public boolean running() { return state == BEGIN || state == SENDING || state == FINISHING; }

    public long elapsedMs(long now) { return startedAt == 0 ? 0 : now - startedAt; }

    // ------------------------------------------------------------ validacion del archivo

    public static class Info {
        public boolean ok;
        public String problem = "";
        public String project = "";
        public String version = "";
        public String date = "";
        public int size;
    }

    /** Comprueba que el archivo parece un firmware de aplicacion para ESP32-C3. */
    public static Info inspect(String name, byte[] b) {
        Info i = new Info();
        i.size = b == null ? 0 : b.length;
        String n = name == null ? "" : name.toLowerCase();
        if (b == null || b.length < 144) { i.problem = "El archivo esta vacio o es demasiado pequeno."; return i; }
        if (n.contains("merged") || n.contains("bootloader") || n.contains("partitions")) {
            i.problem = "Ese archivo no sirve: hay que usar el .ino.bin normal (no el merged, bootloader ni partitions).";
            return i;
        }
        if (b.length < 100 * 1024) { i.problem = "El archivo es demasiado pequeno para ser el firmware de Troko."; return i; }
        if (b.length > 0x1F0000) { i.problem = "El archivo es demasiado grande para la memoria de Troko."; return i; }
        if ((b[0] & 0xFF) != 0xE9) { i.problem = "No parece un firmware de ESP32 (cabecera incorrecta)."; return i; }
        int chip = (b[12] & 0xFF) | ((b[13] & 0xFF) << 8);
        if (chip != 5) { i.problem = "Este firmware es para otro chip, no para el ESP32-C3 de Troko."; return i; }
        if ((b[32] & 0xFF) != 0x32 || (b[33] & 0xFF) != 0x54 || (b[34] & 0xFF) != 0xCD || (b[35] & 0xFF) != 0xAB) {
            i.problem = "No es un firmware de aplicacion (exporta con Programa > Exportar binarios compilados).";
            return i;
        }
        i.version = cstr(b, 48, 32);
        i.project = cstr(b, 80, 32);
        i.date = (cstr(b, 128, 16) + " " + cstr(b, 112, 16)).trim();
        i.ok = true;
        return i;
    }

    private static String cstr(byte[] b, int off, int max) {
        int e = off;
        while (e < off + max && e < b.length && b[e] != 0) e++;
        return new String(b, off, e - off, StandardCharsets.ISO_8859_1);
    }

    // ------------------------------------------------------------ envio

    /** Arranca el envio. Devuelve null si va bien o un texto con el problema. */
    public synchronized String start(byte[] firmware, long now) {
        if (running()) return "Ya hay una actualizacion en curso.";
        try {
            md5 = MessageDigest.getInstance("MD5").digest(firmware);
        } catch (Exception e) {
            return "No se pudo calcular la firma del archivo.";
        }
        fw = firmware;
        offset = 0;
        sent = 0;
        acked = 0;
        errorCode = 0;
        busy = false;
        endSent = false;
        pending = null;
        startedAt = now;
        lastProgress = now;

        byte[] f = new byte[37];
        f[0] = 0x01;
        int n = fw.length;
        f[1] = (byte) n;
        f[2] = (byte) (n >> 8);
        f[3] = (byte) (n >> 16);
        f[4] = (byte) (n >> 24);
        System.arraycopy(md5, 0, f, 5, 16);
        byte[] key = SECRET.getBytes(StandardCharsets.UTF_8);
        System.arraycopy(key, 0, f, 21, Math.min(16, key.length));
        state = BEGIN;
        pending = f;
        pendingNoResp = false;
        changed();
        pump();
        return null;
    }

    /** El movil termino de escribir un paquete con respuesta. */
    public synchronized void onWriteDone() {
        busy = false;
        pump();
    }

    /** Reintento cuando antes no se pudo escribir. */
    public synchronized void pump() {
        if (inPump) return;
        inPump = true;
        try {
            while (running() && !busy) {
                if (pending == null) {
                    if (state != SENDING) break;
                    if (offset < fw.length) {
                        if (offset - acked >= WINDOW) break;               // espera confirmacion del robot
                        int chunk = Math.min(Math.max(link.payload() - 1, 16), fw.length - offset);
                        byte[] f = new byte[chunk + 1];
                        f[0] = 0x02;
                        System.arraycopy(fw, offset, f, 1, chunk);
                        pending = f;
                        pendingNoResp = true;
                    } else if (!endSent) {
                        pending = new byte[]{0x03};
                        pendingNoResp = false;
                    } else {
                        break;
                    }
                }
                if (!link.write(pending, pendingNoResp)) break;           // se reintenta luego
                byte[] w = pending;
                pending = null;
                if (w[0] == 0x02) {
                    offset += w.length - 1;
                    sent = offset;
                    changed();
                } else {
                    busy = true;                                          // BEGIN y FIN llevan respuesta
                    if (w[0] == 0x03) { endSent = true; state = FINISHING; changed(); }
                }
            }
        } finally {
            inPump = false;
        }
    }

    /** Texto que llega del robot. */
    public synchronized void onRobot(String m, long now) {
        if (m.equals("OTA:READY")) {
            if (state == BEGIN) { state = SENDING; lastProgress = now; changed(); pump(); }
        } else if (m.startsWith("OTA:A:")) {
            try {
                int v = Integer.parseInt(m.substring(6));
                if (v > acked) { acked = v; lastProgress = now; changed(); pump(); }
            } catch (NumberFormatException ignored) { }
        } else if (m.equals("OTA:OK")) {
            if (running()) { acked = fw.length; sent = fw.length; state = DONE; changed(); }
        } else if (m.startsWith("OTA:ERR:")) {
            int c = 1;
            try { c = Integer.parseInt(m.substring(8)); } catch (NumberFormatException ignored) { }
            fail(c);
        }
    }

    /** Vigilante: llamar cada segundo mientras dure. */
    public synchronized void tick(long now) {
        if (!running()) return;
        long limit = state == BEGIN ? 25000 : 15000;
        if (now - lastProgress > limit) fail(E_APP_TIMEOUT);
    }

    public synchronized void linkLost() {
        if (running()) fail(E_APP_LINK);
    }

    public synchronized void writeFailed() {
        if (running()) fail(E_APP_WRITE);
    }

    public synchronized void cancel() {
        if (!running()) return;
        link.write(new byte[]{0x04}, false);
        fail(E_APP_CANCEL);
    }

    private void fail(int code) {
        if (state == DONE || state == ERROR) return;
        errorCode = code;
        state = ERROR;
        pending = null;
        changed();
    }

    private void changed() {
        if (listener != null) listener.onChange();
    }

    // ------------------------------------------------------------ textos

    public static String errorText(int c) {
        switch (c) {
            case 100: return "La clave de actualizacion no coincide con la de Troko.";
            case 101: return "A Troko le queda poca bateria. Cargalo y vuelve a intentarlo.";
            case 102: return "Troko esta jugando con otro Troko. Terminad la partida e intentalo de nuevo.";
            case 103: return "Troko dejo de recibir datos. Acercate y reintenta.";
            case 104: return "Se saturo la memoria de llegada de Troko. Reintenta.";
            case 105: return "El tamano del archivo no es valido para Troko.";
            case 106: return "Se perdio la conexion con Troko durante la actualizacion.";
            case 107: case 200: return "Actualizacion cancelada.";
            case 201: return "Troko no responde. Acercate y reintenta.";
            case 202: return "El movil no pudo enviar los datos por Bluetooth.";
            case 4: return "El firmware no cabe en la memoria de Troko (revisa el esquema de particiones).";
            case 7: return "El archivo llego danado (la firma no coincide). No se ha instalado nada, reintenta.";
            case 10: return "El archivo no es un firmware valido.";
            case 12: return "Troko no tiene espacio para actualizaciones: sube una vez por USB con un esquema de particiones con OTA.";
            default: return "Error de actualizacion (codigo " + c + "). No se ha instalado nada.";
        }
    }
}
