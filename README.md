# c-gogdl

GOGDL en C++ inspirado en heroic-gogdl.

## Dependencias

Solo C++17 y **Qt6 Core + Network**, que Qartridge ya requiere. No usa Python,
`requests`, `gogdl`, `zlib` del sistema ni `xdelta3`.

Incluye un decodificador DEFLATE/zlib propio (`src/inflate.cpp`) y un empaquetador
gzip propio (`src/gzip.cpp`) que reusa la compresión de Qt para el stream DEFLATE.

## Build

```sh
cmake -B build
cmake --build build
ctest --test-dir build
```

Genera `build/c-gogdl`. Los tests (`gzip` y `sync`) verifican respectivamente el
round-trip + compatibilidad byte-a-byte del gzip con GOG Galaxy, y la lógica del
clasificador de sincronización de 3 vías.

## Comandos

```sh
c-gogdl [--auth-config-path auth.json] auth [--code CODE]
c-gogdl [--auth-config-path auth.json] info <game-id> [--platform windows|osx|linux]
c-gogdl [--auth-config-path auth.json] download <game-id> --path <dir> [--platform ...]
c-gogdl launch <install-path> <game-id> --platform windows|osx|linux [--wine BIN] [--wine-prefix PREFIX] [--wrapper CMD] [--no-wine]
c-gogdl [--auth-config-path auth.json] save-sync <game-id> --path <dir> [--platform ...] [--dirname NAME] [--timestamp TS] [--prefer ACTION]
c-gogdl [--auth-config-path auth.json] save-clear <game-id> [--platform ...] [--dirname NAME]
```

`save-sync` imprime `{"timestamp": <unix>}` al terminar para que el llamador
(p.ej. Qartridge) guarde la última marca de sincronización.

Por defecto el archivo de credenciales es `~/.config/c-gogdl/auth.json` y los
manifests instalados se guardan en `~/.config/c-gogdl/manifests`.

## Estado

Implementado:

- `auth`: login por `authorization_code`, refresco de token y formato compatible
  con el `auth.json` de gogdl.
- `info`: builds + metadata del content system v2 (tamaños, idiomas, build).
- `download`: depots v2 (Windows/macOS), chunks comprimidos con zlib, verificación
  MD5, archivos vacíos, directorios, enlaces simbólicos y archivos `support`.
  Reusa archivos sin cambios al actualizar usando el manifest guardado.
- `launch`: `goggame-<id>.info` / `start.sh`, tareas primarias, wrapper de
  Wine/Proton y argumentos extra.
- `save-sync` / `save-clear`: cloud saves con `https://cloudstorage.gog.com`,
  token scoped al juego (`clientId`/`clientSecret` del metadata), archivos gzip
  (compatibles MD5 con GOG Galaxy) y algoritmo de sincronización de 3 vías.
  Ver [`docs/gog-api.md`](docs/gog-api.md).

Pendiente para paridad total con `gogdl`:

- Instaladores nativos de Linux (GOG offline installers).
- Parches xdelta3 (se usa descarga completa del archivo cambiado).
- Redistribuibles / dependencias (`DirectX`, etc.) — endpoints en el doc.
- `import`, `repair` y `lang-match`.
- Depots v1.

Los formatos JSON de `auth`, `info` y `download` siguen la estructura de gogdl
para poder integrarlo más adelante como backend de Qartridge.

## Licencia

WTFPL-BABE PUBLIC LICENSE 1.0 (2026) — ver [`LICENSE`](LICENSE).
