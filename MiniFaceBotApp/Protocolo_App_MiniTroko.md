# Protocolo app <-> MiniTroko (V43)

Mismo servicio y caracteristica BLE de siempre (nombre "MiniFaceBot"):
- Servicio  `12345678-1234-1234-1234-123456789000`
- Caracteristica `12345678-1234-1234-1234-123456789001` (WRITE para comandos, NOTIFY para avisos)

Activa las notificaciones (CCCD) al conectar. Comandos en texto ASCII, sin distinguir mayusculas;
varios en un mismo envio separados por `;`. Maximo 31 caracteres cada uno.

## Comandos (app -> MiniTroko)
| Comando | Efecto |
|---|---|
| `PET:START`, `PET:MOVE:x,y`, `PET:END` | Caricia. x,y del dedo de -100 a 100 (0,0 = centro). Mira hacia el dedo; tras 3 s de mimos salen corazones. Manda MOVE cada 100-200 ms; si pasan 1,5 s sin mensajes, suelta solo. |
| `TICKLE:START`, `TICKLE:MOVE:x,y`, `TICKLE:END` | Cosquillas (se rie) |
| `POKE` | Toque: se sorprende; si insistes < 4 s, se enfada |
| `LOOK:x,y` | Mira hacia ahi (-100..100), 2,5 s |
| `ANIM:<nombre o numero>` | Pone una animacion (tabla abajo) |
| `ANIM:RANDOM` | Una al azar |
| `GAME:BALL`/`FLY`/`JUGGLE`/`PONG`/`STOP` | Juegos |
| `SLEEP` / `WAKE` | Dormir / despertar |
| `SOUND:0..3` | Volumen del buzzer (0 = mudo, se guarda); `SOUND:TEST` = pitido |
| `AUTO:ON` / `AUTO:OFF` | Gestos y juegos espontaneos (aleatorios) si/no |
| `STATUS`, `PING` | Pide estado / responde `PONG` |

## Avisos (MiniTroko -> app, <= 20 caracteres)
`B:<bateria %>` `A:<carino 0-100>` `V:<volumen>` `O:<posicion 0-5>` `S:SLEEP|AWAKE`
`N:<numero de animacion que empieza>` `EV:SHAKE` `SEND_WHATSAPP` `PONG` `BUSY` `ERR:ANIM`

Posicion: 0 derecho, 1 cae izq, 2 cae der, 3 invertido, 4 boca arriba, 5 boca abajo.
`BUSY` = esta en el menu o jugando al pong a dos.

## Animaciones
0 reposo, 1 escucha, 2 pensando, 3 exito, 4 carino, 5 cool, 6 feliz, 7 risa, 8 risaojos, 9 complice,
10 seguro, 11 oops, 12 verguenza, 13 risaapen, 14 sorpresa, 15 shock, 16 enfado, 17 triste,
18 curiosea, 19 sospecha, 20 aburrido, 21 balanceo, 22 guino, 23 susto, 24 sueno, 25 confuso,
26 pelota, 27 mosca, 28 malabares, 29 pong, 30 descanso, 31 mareo

## Actualización de firmware (V44)
Característica extra `12345678-1234-1234-1234-123456789002` (WRITE y WRITE sin respuesta). Paquetes, el primer byte es el tipo:
- `0x01` empezar: tamaño (4 bytes little endian) + MD5 del archivo (16) + clave (16) = 37 bytes, con respuesta.
- `0x02` datos: trozo del archivo (sin respuesta; la app no deja más de 12288 bytes sin confirmar).
- `0x03` fin (con respuesta). `0x04` cancelar.
Avisos por la característica de siempre: `FW:<version>` (al pedir STATUS), `OTA:READY`, `OTA:A:<bytes guardados>`, `OTA:OK`, `OTA:ERR:<codigo>`.
Códigos: 1-14 error de la librería Update (4 sin espacio, 7 MD5 incorrecto, 10 archivo no válido, 12 sin partición OTA); 100 clave, 101 poca batería (<25%), 102 jugando a dos, 103 sin datos 20 s, 104 buffer desbordado, 105 tamaño, 106 enlace perdido, 107 cancelado.
Mientras actualiza, Troko ignora los demás comandos y muestra una barra de progreso.
