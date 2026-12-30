# Investigación de la API de GOG para `c-gogdl`

Este documento recopila lo investigado sobre la API de GOG (basado en la fuente de
referencia `heroic-gogdl` y en la propia implementación actual de `c-gogdl`) para
añadir **soporte de cloud saves** y completar la paridad con GOG.

---

## 1. Cloud Saves (CLOUDSAVE / savedata)

> **Nota de contexto (SDK oficial):** GOG publica la documentación del *Galaxy SDK*
> (para desarrolladores de juegos) en <https://docs.gog.com/galaxyapi/index.html>.
> Ahí se describe el mismo modelo de cloud saves, pero desde el lado del *juego*, no
> del cliente. `c-gogdl` reimplementa el lado del **cliente** (la misma API HTTP
> `cloudstorage.gog.com` que el Galaxy Client usa internamente, documentada por
> ingeniería inversa en `heroic-gogdl`).
>
> Dos confirmaciones útiles de esa doc oficial:
> - Cada juego tiene su par **Client ID / Client Secret** (sección *Client credentials*).
> - La sincronización automática de saves se dispara en puntos concretos del ciclo de
>   vida: **antes de lanzar el juego, al salir, tras la instalación y antes de la
>   desinstalación** (sección *Automatic Cloud Saves syncing*). Para Qartridge esto
>   mapea a llamar `save-sync` antes del `launch` y al terminar el proceso.

### 1.1 Hosts implicados

| Constante          | URL                                          | Uso                                    |
| ------------------ | -------------------------------------------- | -------------------------------------- |
| `GOG_CLOUDSTORAGE` | `https://cloudstorage.gog.com`               | Listar/subir/bajar/borrar saves        |
| `GOG_AUTH`         | `https://auth.gog.com/token`                 | Token "scoped" al juego                |
| `GOG_CONTENT_SYSTEM` | `https://content-system.gog.com`           | Metadata del juego (`clientId`, `clientSecret`) |

### 1.2 Autenticación: token scoped al juego

El cloud storage **no** usa el token OAuth principal (`CLIENT_ID = 46899977096215655`).
Cada juego tiene su propio `clientId` / `clientSecret`, que vienen dentro del
**metadata del build** (el mismo JSON que ya descarga `fetchMeta()`):

```jsonc
// dentro del metadata del build (decodeMaybeZlib(r.body))
{
  "clientId":     "...",  // id del juego para cloud saves
  "clientSecret": "...",
  ...
}
```

El flujo para obtener un token válido para el cloud storage es:

1. Obtener las credenciales principales (ya implementado en `Auth::credentials()`).
2. Leer `clientId` / `clientSecret` del metadata del juego.
3. (Opcional) Obtener las rutas de saves por SO desde la config remota:
   `GET https://remote-config.gog.com/components/galaxy_client/clients/{client_id}?component_version=2.0.45`
   → `content.<OS>.cloudStorage.locations` (cada entrada tiene `name`, el prefijo
   `dirname` en la nube, y `location` con variables `<?INSTALL?>`, `<?SAVED_GAMES?>`…).
   En la práctica `gogdl` usa el `clientId` como `dirname` por defecto.
4. Intercambiar el `refresh_token` principal con esos credenciales, **añadiendo
   `without_new_session=1`**:

```
GET https://auth.gog.com/token
    ?client_id=<clientId del juego>
    &client_secret=<clientSecret del juego>
    &grant_type=refresh_token
    &refresh_token=<refresh_token principal>
    &without_new_session=1
```

La respuesta trae `access_token` (scoped) y `user_id`. En `gogdl` este token se
guarda en el config bajo la clave del `clientId` del juego (es decir, **no** pisa el
token principal). En `c-gogdl` esto encaja con el diseño actual de `Auth`: `exchange()`
ya guarda en `root[clientId]`, así que solo faltaría:

- Añadir `without_new_session=1` cuando `grant_type == "refresh_token"` y se está
  pidiendo un scope de juego.
- Un método tipo `Auth::credentials(clientId, clientSecret)` que refresque/obtenga
  el token para un juego (ya existe el mecanismo, solo hay que exponerlo y añadir el
  parámetro extra).

### 1.3 Endpoints de Cloud Storage

Base `https://cloudstorage.gog.com`. Todos requieren `Authorization: Bearer <token scoped>`.

| Método | Ruta                                                              | Descripción                        |
| ------ | ----------------------------------------------------------------- | ---------------------------------- |
| `GET`  | `/v1/{user_id}/{client_id}`                                       | Lista de archivos en la nube       |
| `GET`  | `/v1/{user_id}/{client_id}/{dirname}/{file}`                      | Descargar un archivo               |
| `PUT`  | `/v1/{user_id}/{client_id}/{dirname}/{file}`                      | Subir un archivo                   |
| `DELETE` | `/v1/{user_id}/{client_id}/{dirname}/{file}`                    | Borrar un archivo                  |
| `POST` | `/v1/{user_id}/{client_id}`                                       | Confirmar los cambios (commit)     |

Donde:

- `user_id` viene en la respuesta del token scoped.
- `client_id` y `dirname` son **ambos** el `clientId` del juego (por eso la ruta queda
  con el id dos veces: `/v1/{user_id}/{clientId}/{clientId}/{file}`).
- `file` va URL-encoded (`quote`), no path-encoded parcial.

### 1.4 Formato de los archivos

- Los archivos se suben **comprimidos con gzip** (`level 6`, `mtime=0`).
- El "hash" que devuelve la API (`hash`) es el **MD5 del contenido ya comprimido**.
- El `mtime` debe quedar en `0` (bytes 4..7 del header gzip a `0x00000000`) para que la
  compresión sea determinista y el MD5 no cambie entre ejecuciones.
- Al subir (`PUT`) se envían estas cabeceras:
  - `Content-Encoding: gzip`
  - `Content-Type: application/octet-stream`
  - `Etag: <md5 del contenido comprimido>` (hex, minúsculas) — Swift devuelve `422` si no coincide.
  - `X-Object-Meta-LocalLastModified: <ISO 8601 UTC, segundos de precisión>`
- Al bajar (`GET`) la cabecera `X-Object-Meta-LocalLastModified` permite restaurar el
  `mtime` local con `utime`.
- Cabeceras de identificación (importantes, GOG valida el prefijo `GOGGalaxyCommunicationService`):
  - `User-Agent: GOGGalaxyCommunicationService/2.0.13.27 (Windows_32bit) installation_source/gog`
  - `X-Object-Meta-User-Agent: GOGGalaxyCommunicationService/2.0.13.27 (Windows_32bit) installation_source/gog`
  - (`gogdl` además añade `dont_sync_marker/true` al User-Agent; ambas variantes se usan en la práctica.)

### 1.4.1 Gotcha Qt6: auto-descompresión en GET

`QNetworkReply` **descomprime automáticamente** las respuestas con
`Content-Encoding: gzip` (verificado empíricamente con un servidor local). Esto
coincide con el comportamiento de `requests` en `gogdl`. Consecuencia práctica:

- Al **subir**: se comprime con `gzipCompress` y el `Etag`/`hash` es el MD5 del gzip.
- Al **bajar**: `r.body` ya llega descomprimido (el archivo original), así que se
  escribe **directamente** sin volver a inflar (desinflar de nuevo corrompería saves
  que ya son gzip por sí mismos).

### 1.5 Marcador "no sync"

Hay un hash especial que actúa como marcador de "no sincronizar":

```
aadd86936a80ee8a369579c3926f1b3c
```

Los archivos de la nube cuyo `hash` sea este valor **se ignoran** (se filtran antes de
decidir descargas).

### 1.6 Algoritmo de sincronización

El algoritmo de `gogdl` (`SyncClassifier`) clasifica los archivos locales vs. remotos
usando una marca de tiempo (`timestamp`) que viene del llamador (la última vez que se
sincronizó) y el `mtime` / `last_modified` de cada archivo:

1. **Sin nada en la nube y con archivos locales** → `UPLOAD` de todo.
2. **Sin nada local y con archivos en la nube** → `DOWNLOAD` de todo.
3. Si no, se comparan rutas y fechas:
   - Archivo local que no existe en la nube → se sube.
   - Archivo en la nube que no existe local → se borra de la nube (o local, según acción).
   - Archivo cuyo `update_ts > timestamp` en local → se sube (nuevo local).
   - Archivo cuyo `update_ts > timestamp` en la nube → se baja (nuevo remoto).
4. La acción resultante es `UPLOAD`, `DOWNLOAD`, `CONFLICT` (hay cambios en ambos
   lados) o `NONE`.

`gogdl` también expone preferencias forzadas: `forceupload`, `forcedownload`, `upload`
y `download` (las dos últimas **se niegan** si detectan que la otra parte es más nueva,
para no pisar datos).

Al terminar una operación de escritura se hace el `POST` de **commit**.

Gotchas adicionales de `SyncClassifier`:

- El listado (`GET /v1/{user_id}/{client_id}`) trae `last_modified` (hora del servidor),
  **no** `X-Object-Meta-LocalLastModified` (que solo viene en las cabeceras del `GET`/`HEAD`
  de cada objeto). Al descargar, restaura siempre el `mtime` local desde
  `X-Object-Meta-LocalLastModified` (fallback a `Last-Modified`); si lo dejas con la hora
  de descarga, el siguiente sync lo verá como modificado localmente.
- Trunca todos los timestamps a **segundos enteros en UTC** y aplica una tolerancia de
  `±1..2 s` por diferencias entre filesystems y redondeo ISO 8601.
- Los archivos de **0 bytes** también deben comprimirse a gzip (~20 bytes) antes de
  calcular el MD5 y hacer el `PUT`.
- Normaliza separadores a `/` y ojo con case-sensitivity (saves subidos desde Windows
  frente a Linux/Proton).

### 1.7 Comandos CLI propuestos

Siguiendo la convención de `gogdl` y el README actual:

```
c-gogdl [--auth-config-path PATH] save-sync <id> --path DIR [--dirname NAME]
         [--platform windows|osx|linux] [--timestamp TS] [--prefer ACTION]
c-gogdl [--auth-config-path PATH] save-clear <id> --path DIR [--dirname NAME]
         [--platform ...]
```

- `save-sync`: sincroniza una carpeta local de saves con la nube.
- `save-clear`: borra todos los saves del juego en la nube.
- `--dirname`: por defecto el `clientId` del juego (rara vez hay que cambiarlo).
- `--timestamp`: último timestamp de sync (lo gestiona el llamador, p.ej. Qartridge).

---

## 2. Qué más se puede añadir de GOG

### 2.1 Redistribuibles / dependencias (DirectX, VC++ runtimes, etc.)

Endpoints ya identificados en `constants.py`:

| Constante            | URL                                                          |
| -------------------- | ------------------------------------------------------------ |
| `DEPENDENCIES_URL`   | `https://content-system.gog.com/dependencies/repository?generation=2` |
| `DEPENDENCIES_V1_URL`| `https://content-system.gog.com/redists/repository`          |

Los juegos declaran sus dependencias en el metadata (`ctx.meta["dependencies"]`, que ya
se expone en `getInfo()`). Falta resolver cada dependencia a su depot/chunks y
descargarlas (equivalente a lo que ya hace `parseNewManifest` + `downloadChunks`, pero
apuntando al repositorio de dependencias).

### 2.2 Instaladores nativos de Linux (offline installers)

Pendiente ya documentado en el README. Los builds de Linux en GOG son instaladores
`.sh` + `.bin`/`.zip` en lugar de depots v2. Requiere una rama de descarga distinta
(parsear los `items` de builds para linux y sus `downloadLink`/archivos).

### 2.3 Parches xdelta3

GOG sirve parches binarios (xdelta3) entre versiones. En `c-gogdl` hoy se usa descarga
completa del archivo cambiado. Se podría añadir un decodificador xdelta3 propio (igual
que ya se hizo con DEFLATE/zlib en `inflate.cpp`) para bajar solo el delta.

### 2.4 Depots v1

Los juegos más antiguos usan el sistema de depots v1 (generación 1) en vez de v2. La
URL de builds ya soporta `generation=2`; habría que añadir el parseo del formato v1.

### 2.5 Biblioteca del usuario / lista de juegos

`GOG_API = https://api.gog.com` expone la biblioteca del usuario (juegos comprados),
útil para un futuro `list`/`library`. Requiere el token principal y devuelve ids de
producto + metadata de tienda.

### 2.6 `import`, `repair`, `lang-match`

Comandos que ya tiene `gogdl` y que están pendientes en `c-gogdl`:

- `import`: registrar una instalación existente en disco (generar manifest local).
- `repair`: verificar integridad (recalcular MD5 y re-descargar lo corrupto/faltante).
- `lang-match`: ajustar los idiomas instalados al set de lenguajes seleccionado.

### 2.7 Otras superficies (menor prioridad para un descargador)

- Logros/estadísticas de juego (`gameplay.gog.com`) — fuera del alcance de un
  downloader; lo maneja Galaxy/Qartridge.
- Extras/DLCs: los DLCs ya están contemplados en las opciones (`--with-dlcs`), pero la
  descarga de "extras" (soundtracks, wallpapers) usa otra rama de la API.

---

## 3. Plan de implementación sugerido (por prioridad)

1. **Cloud saves** (este esfuerzo): nuevo módulo `src/saves.{h,cpp}` + comandos
   `save-sync` / `save-clear`.
   - Reusar `Auth` (añadir `without_new_session` + token por juego).
   - Añadir `httpPut`/`httpDelete`/`httpPost` a `src/http.{h,cpp}` (hoy solo hay GET).
   - Implementar gzip (ya existe el inflate; falta un compresor deflate, o usar zlib de
     Qt… ver nota abajo).
   - Implementar el `SyncClassifier` en C++.
2. **Redistribuibles**: resolver `dependencies` → descargar desde `DEPENDENCIES_URL`.
3. **`repair`**: verificación de integridad con el manifest ya guardado.
4. **`import`**: generar manifest a partir de una instalación existente.
5. **Instaladores Linux** y **xdelta3** (más grandes).
6. **`list`/`library`** y `lang-match`.

### Nota sobre gzip (compresión)

`c-gogdl` solo tiene un *decompresor* DEFLATE/zlib propio (`src/inflate.cpp`). Para
subir saves hace falta **comprimir** con gzip (cabecera gzip + deflate). **Opción
recomendada (cero dependencias nuevas y MD5 idéntico a GOG/Galaxy):** usar
`qCompress(raw, 6)` de `Qt6Core` (que internamente ya enlaza zlib) y re-empaquetar el
stream DEFLATE en formato gzip (RFC 1952) en ~20 líneas:

1. `QByteArray z = qCompress(raw, 6);`
2. Extraer el stream DEFLATE raw: `z.mid(6, z.size() - 10)` (salta los 4 bytes de
   tamaño big-endian y los 2 bytes de cabecera zlib, y descarta el Adler-32 final).
3. Construir el gzip:
   - Header (10 bytes): `1F 8B 08 00 00 00 00 00 00 FF` (ID1, ID2, CM=8, FLG=0, MTIME=0, XFL=0, OS=255).
   - Body: el slice DEFLATE raw.
   - Trailer (8 bytes): `CRC32(raw)` little-endian (4 bytes) + `uint32_t(raw.size())` little-endian (4 bytes).

Ventaja crítica: produce **exactamente** el mismo stream DEFLATE nivel 6 que Python
`gzip`/GOG Galaxy, así el MD5 local coincide con el `hash` remoto y se evitan
re-subidas innecesarias.

Alternativa (si se quiere evitar incluso el zlib interno de Qt): compresor DEFLATE
propio (LZ77 32 KiB + fixed Huffman `BTYPE=01`), ~300 líneas. Válido para el servidor,
pero sus bytes no coincidirán con archivos ya subidos por Galaxy/Heroic.

---

## 4. Referencias

- `Heroic-Games-Launcher/heroic-gogdl` (`gogdl/saves.py`, `gogdl/auth.py`,
  `gogdl/constants.py`).
- Implementación actual de `c-gogdl` (`src/auth.cpp`, `src/content.cpp`).
