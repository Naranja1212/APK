# MiniFaceBot para Android (Android 12 o superior)

## Crear el APK
1. Instala Android Studio y abre esta carpeta (File > Open).
2. Espera a que termine de sincronizar.
3. Build > Build App Bundle(s) / APK(s) > Build APK(s).
4. Instala el APK en los dos móviles.

Sin Android Studio: sube el contenido de esta carpeta (incluida .github) a un
repositorio de GitHub y descarga el APK desde la pestaña Actions.

## Usar
1. En un móvil: pon tu nombre y pulsa "Crear código secreto".
2. En el otro: pon tu nombre y escribe el mismo código.
3. En los dos: "Guardar y conectar" y "Seguir conectados en segundo plano".
4. Sube MiniTroko_Facebot_V43/MiniTroko_Facebot_V43.ino al ESP32-C3 (reemplaza a la V13).

## Jugar con él (novedad)
Con el robot conectado, en la pantalla principal pulsa "Jugar con él":
- Carita táctil: acaricia con el dedo (o cámbiala a "Cosquillas"). Los ojos del robot te siguen
  y, tras unos segundos de mimos, le salen corazones.
- Picarle, Dormir / Despertar y "Sorpréndeme" (una animación al azar).
- Juegos: pelota, mosca, malabares y pong.
- Las 32 animaciones del robot, una a una.
- Sonido del buzzer (mudo, suave, medio, fuerte) y el interruptor "Que se entretenga solo",
  que activa o desactiva sus gestos y juegos aleatorios.
- Arriba ves su batería, si duerme y cuánto cariño siente.
El protocolo Bluetooth está en Protocolo_App_MiniTroko.md.

Si cambias de firmware, vuelve a conectar desde "Nuestra conexión".

Los avisos pasan por el servicio público ntfy.sh: quien conozca el código puede
leerlos y enviarlos. No lo compartas. Solo viajan tu nombre y un identificador.

## Ahorro de batería del robot (V43, revisión de energía)
- La radio Wi-Fi/ESP-NOW ahora solo se enciende al buscar pareja para el pong a dos y se apaga sola al terminar.
- El sensor de movimiento trabaja solo con el acelerómetro (giroscopios y temperatura apagados) y se lee menos veces cuando duerme o tiene la pantalla apagada.
- La pantalla solo se reenvía cuando la imagen cambia, y se ve más tenue mientras duerme o con poca pila.
- Con el móvil conectado, la app usa un enlace Bluetooth tranquilo y solo lo acelera mientras estás en "Jugar con él".

## Actualizar a Troko desde la app (V44)
- En la pantalla principal hay un botón "⬆ Actualizar a Troko": eliges el archivo .bin del firmware y la app se lo envía por Bluetooth (1-3 minutos).
- Troko comprueba el archivo (firma MD5) antes de instalarlo; si algo falla o se corta, se queda con el programa de antes.
- La primera vez hay que subir la V44 por USB (la V43 no sabe recibir actualizaciones). Guía completa en Actualizar_Troko_por_la_app.md.
- La clave de actualización (OTA_SECRET en el .ino y SECRET en OtaSender.java) debe ser igual en los dos; cámbiala por una tuya de 16 caracteres.
