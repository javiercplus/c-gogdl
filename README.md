# c-gogdl

GOGDL en C++ inspirado en heroic-gogdl.

## Dependencias

Solo C++17 y **Qt6 Core + Network**, que Qartridge ya requiere. No usa Python,
`requests`, `gogdl`, `zlib` del sistema ni `xdelta3`.

Incluye un decodificador DEFLATE/zlib propio (`src/inflate.cpp`).

## Build

```sh
cmake -B build
cmake --build build
```

Genera `build/c-gogdl`.

## Comandos

```sh
c-gogdl [--auth-config-path auth.json] auth [--code CODE]
c-gogdl [--auth-config-path auth.json] info <game-id> [--platform windows|osx|linux]
c-gogdl [--auth-config-path auth.json] download <game-id> --path <dir> [--platform ...]
c-gogdl launch <install-path> <game-id> --platform windows|osx|linux [--wine BIN] [--wine-prefix PREFIX] [--wrapper CMD] [--no-wine]
```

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

Pendiente para paridad total con `gogdl`:

- Instaladores nativos de Linux (GOG offline installers).
- Parches xdelta3 (se usa descarga completa del archivo cambiado).
- Redistribuibles / dependencias (`DirectX`, etc.).
- `save-sync`, `save-clear`, `import`, `repair` y `lang-match`.
- Depots v1.

Los formatos JSON de `auth`, `info` y `download` siguen la estructura de gogdl
para poder integrarlo más adelante como backend de Qartridge.

## Licencia

WTFPL-BABE PUBLIC LICENSE 1.0 (2026) — ver [`LICENSE`](LICENSE).
