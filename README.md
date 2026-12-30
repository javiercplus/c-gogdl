# c-gogdl

GOGDL en C++ inspirado en heroic-gogdl.

## Dependencias

Solo C++17 y **Qt6 Core + Network**

Incluye un decodificador DEFLATE/zlib propio (`src/inflate.cpp`), un empaquetador
gzip propio (`src/gzip.cpp`) y un decodificador VCDIFF/xdelta3 propio (`src/xdelta.cpp`),
todos sin dependencias externas.

## Build

```sh
cmake -B build
cmake --build build
ctest --test-dir build
```

Genera `build/c-gogdl`. Los tests cubren: gzip (round-trip + compatibilidad MD5 con
GOG Galaxy), el clasificador de sincronización, el mapeo de idiomas y el decodificador
VCDIFF (validado contra datos reales de xdelta3).

## Comandos

```sh
c-gogdl [--auth-config-path auth.json] auth [--code CODE]
c-gogdl [--auth-config-path auth.json] info <game-id> [--platform windows|osx|linux]
c-gogdl [--auth-config-path auth.json] download <game-id> --path <dir> [--platform ...]
c-gogdl [--auth-config-path auth.json] repair <game-id> --path <dir> [--platform ...]
c-gogdl [--auth-config-path auth.json] redist --ids a,b,c --path <dir>
c-gogdl launch <install-path> <game-id> --platform windows|osx|linux [--wine BIN] [--wine-prefix PREFIX] [--wrapper CMD] [--no-wine]
c-gogdl [--auth-config-path auth.json] save-sync <game-id> --path <dir> [--platform ...] [--dirname NAME] [--timestamp TS] [--prefer ACTION]
c-gogdl [--auth-config-path auth.json] save-clear <game-id> [--platform ...] [--dirname NAME]
c-gogdl lang-match --language LANG
c-gogdl import --path DIR
```

`save-sync` imprime `{"timestamp": <unix>}` al terminar. `info`/`download` despachan
automáticamente a depots v1 o instaladores Linux según el build/plataforma.

Por defecto el archivo de credenciales es `~/.config/c-gogdl/auth.json` y los
manifests instalados se guardan en `~/.config/c-gogdl/manifests`.

## Estado

Implementado:

- `auth`: login por `authorization_code`, refresco de token y formato compatible
  con el `auth.json` de gogdl.
- `info` / `download` / `repair`: content system **v2** (Windows/macOS), chunks
  comprimidos con zlib, verificación MD5, archivos vacíos, directorios, enlaces
  simbólicos y archivos `support`. Reusa archivos sin cambios al actualizar.
  `repair`/`--verify` re-hashea los archivos en disco y re-descarga los corruptos.
- **Depots v1**: `info` y `download` para juegos legacy (`build["generation"] == 1`),
  con descarga offset-based sin compresión.
- **Instaladores nativos de Linux**: `info`/`download` para `--platform linux`
  (descubre el instalador offline y descarga el archivo).
- **Redistribuibles / dependencias** (`redist`): DirectX, VC++ runtimes, etc. desde
  `content-system.gog.com/dependencies/repository`.
- `launch`: `goggame-<id>.info` / `start.sh`, tareas primarias, wrapper de
  Wine/Proton y argumentos extra.
- `save-sync` / `save-clear`: cloud saves con `https://cloudstorage.gog.com`,
  token scoped al juego, archivos gzip y algoritmo de sincronización de 3 vías.
  Ver [`docs/gog-api.md`](docs/gog-api.md).
- `import`: lee una instalación local (`goggame-*.info` / `gameinfo`).
- `lang-match`: resuelve un idioma a su código GOG.
- **xdelta3 / VCDIFF**: decodificador propio (`applyVcdiffPatch`) validado contra
  fixtures reales. Aún no integrado en la descarga de parches (se sigue descargando
  el archivo completo).

Pendiente:

- Integrar el decodificador VCDIFF en `download` para aplicar parches en vez de
  descargar el archivo completo.
- Extracción ZIP completa del instalador Linux (hoy se descarga el instalador;
  `gogdl` extrae los archivos `data/noarch/` directamente).
- Validación end-to-end de `v1`, `linux` y `redist` (requieren credenciales reales).

Los formatos JSON de `auth`, `info` y `download` siguen la estructura de gogdl
para poder integrarlo más adelante como backend de Qartridge.

## Licencia

WTFPL-BABE PUBLIC LICENSE 1.0 (2026) — ver [`LICENSE`](LICENSE).
