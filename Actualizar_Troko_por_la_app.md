# Actualizar a Troko desde la app

## Una sola vez (por USB)
1. Carpeta y archivo: `MiniTroko_Facebot_V44/MiniTroko_Facebot_V44.ino`.
2. Arduino IDE > Herramientas > Partition Scheme: elige uno **con OTA** ("Default 4MB with spiffs" o, si no cabe, "Minimal SPIFFS (1.9MB APP with OTA)"). Sin particiones OTA no se puede actualizar.
3. (Recomendado) Cambia `OTA_SECRET` (16 caracteres exactos) en el .ino y `SECRET` en `OtaSender.java`; tienen que ser iguales.
4. Sube la V44 por USB. A partir de aquí ya no hace falta el cable.

## Cada vez que quieras actualizar
1. En el Arduino IDE: Programa > **Exportar binarios compilados**. Sale una carpeta `build` con varios archivos.
2. Usa **`MiniTroko_Facebot_V44.ino.bin`** (el que NO dice merged, bootloader ni partitions) y pásalo al móvil.
3. App > "⬆ Actualizar a Troko" > "Elegir archivo" > "Enviar a Troko". Mantén el móvil cerca y la pantalla encendida. Troko muestra una barra y se reinicia solo.

## Importante
- Cualquier versión futura debe seguir incluyendo este código OTA y la misma clave; si no, tendrás que volver al USB una vez.
- No hay vuelta atrás automática si el programa nuevo arranca pero falla: ten el cable a mano por si acaso.
- Si Troko tiene menos del 25-30% de batería, no deja actualizar.
- Si falla (se corta, firma mala...) Troko sigue con la versión anterior.
