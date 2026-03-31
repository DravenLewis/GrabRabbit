<table>
  <tr>
    <td width="120" valign="middle">
      <img src="images/icon.png" alt="grab rabbit icon" width="96" />
    </td>
    <td valign="middle">
      <h1>Grab Rabbit</h1>
      <p>A C++17 asset manager with an asset-bundle toolkit; including a desktop explorer demo for building, mounting, browsing, and editing bundle-backed assets.</p>
    </td>
  </tr>
</table>

## Overview

GrabRabbit is split into three pieces:

- `GrabRabbit`: a static library for asset loading, alias resolution, ZIP-backed bundle storage, and JSON manifest serialization.
- `GrabRabbitTests`: a small executable test suite covering the core library lifecycle.
- `GrabRabbitDemo`: an SDL3 + OpenGL + Dear ImGui desktop explorer for working with both real filesystem content and mounted bundle entries.

At its core, the library lets you:

- assign aliases such as `@root`, `@res`, or `@shaders`
- create and update bundle archives
- mount bundles so their contents resolve through asset refs like `@sample/folder/file.txt`
- read physical files and virtual bundle files through the same asset-facing utilities

## Highlights

- ZIP-based bundle storage with a reserved `/.MANIFEST` entry
- versioned manifest schema with bundle alias, root entry, hashes, source refs, tags, and entry metadata
- asset cache with alias resolution and change notifications
- automatic bundle discovery by recursively scanning known alias directories
- filesystem-to-bundle and bundle-to-filesystem workflows in the demo
- inline rename, delete, create, reveal-in-explorer, tabbed browsing, and image previews in the demo

## Project Layout

| Path | Purpose |
| --- | --- |
| `src/Assets` | Asset loading, alias handling, bundle APIs, and explorer path helpers |
| `src/Foundation` | File I/O, compression helpers, logging, and shared utility types |
| `src/Serialization` | `yyjson` wrappers plus schema-based manifest serialization |
| `src/test` | Library regression tests |
| `demo` | Desktop bundle explorer application |
| `images/icon.png` | Project icon used by this README |

## Bundle Model

GrabRabbit currently recognizes these bundle filename variants:

- `.bundle`
- `.asset.bundle`
- `.bundle.asset`

Each bundle is backed by a ZIP archive. The archive reserves a `/.MANIFEST` entry that stores a versioned JSON manifest containing:

- `bundleAlias`
- `rootEntry`
- `entries[]` with `path`, `kind`, `sourceRef`, `size`, `hash`, `compression`, `readOnly`, and `tags`

When a bundle is mounted, its alias is registered with the asset manager, so requests such as `@sample/folder/hello.txt` resolve directly into bundle data.

## Build And Run

The checked-in build files are currently aimed at **Windows x64 with MinGW**.

### Prerequisites

- `premake5`
- `mingw32-make`
- `g++` / `gcc`
- a dependency root containing `json`, `SDL3`, `glad`, and `dearimgui`

`premake5.lua` will resolve the dependency root from:

- `GRABRABBIT_LIB_ROOT`
- `../lib`
- `../RenderingThing/lib`

Within that root it expects:

- `<root>/json`
- `<root>/SDL3/x86_64-w64-mingw32`
- `<root>/glad`
- `<root>/dearimgui`

### Build

```bat
cd GrabRabbit
premake5 gmake
mingw32-make config=debug
```

Release build:

```bat
cd GrabRabbit
premake5 gmake
mingw32-make config=release
```

Clean:

```bat
cd GrabRabbit
premake5 gmake
mingw32-make clean
```

Useful outputs:

- `bin/GrabRabbit/Debug/GrabRabbit.a`
- `bin/GrabRabbitTests/Debug/GrabRabbitTests.exe`
- `bin/GrabRabbitDemo/Debug/GrabRabbitDemo.exe`

## Usage

```cpp
#include "Assets/Bundles/AssetBundle.h"
#include "Assets/Bundles/AssetBundleRegistry.h"
#include "Assets/Core/Asset.h"

#include <memory>
#include <string>

int main() {
    std::string error;

    AssetManager::Instance.assignAlias("@root", "C:/project/assets");

    AssetBundle bundle;
    if(!bundle.createEmpty("packs/sample.bundle.asset", "sample", &error)) {
        return 1;
    }

    if(!bundle.ensureDirectory("docs", &error) ||
       !bundle.addOrUpdateFileFromAssetRef("docs/readme.txt", "@root/readme.txt", &error) ||
       !bundle.save(&error)) {
        return 1;
    }

    if(!AssetBundleRegistry::Instance.mountBundle("packs/sample.bundle.asset", &error)) {
        return 1;
    }

    std::shared_ptr<Asset> asset = AssetManager::Instance.getOrLoad("@sample/docs/readme.txt");
    if(!asset) {
        return 1;
    }

    std::string text = asset->asString();
    return text.empty() ? 1 : 0;
}
```

Common request styles supported by the asset layer:

- absolute filesystem paths
- alias-based refs such as `@root/shaders/lit.vert`
- mounted bundle refs such as `@sample/docs/readme.txt`

## Demo Workflow

The demo is a practical reference for how the library is intended to be used.

- Open folders and bundle files from the tile browser.
- Double-click a bundle to enter its virtual contents.
- Right-click to create files, folders, or new bundles.
- Use `Ctrl+C`, `Ctrl+X`, and `Ctrl+V` to move data between the real filesystem and mounted bundle entries.
- Use `F2` to rename, `Delete` to remove, `Backspace` to go up, and `Ctrl+N` to open a new tab.
- Use **Scan Bundles** to recursively mount bundles discovered inside known alias directories.
- Preview common image formats directly in the tile grid.

Image previews currently cover:

- `.png`
- `.jpg`
- `.jpeg`
- `.bmp`
- `.tga`
- `.gif`
- `.ppm`
- `.pgm`
- `.hdr`
- `.pic`

## Tests

The current test suite exercises:

- file read/write round trips
- ZIP archive round trips
- alias assignment and nested alias resolution
- circular alias protection
- manifest serialization round trips
- bundle create/open/save/rename behavior
- bundle registry scanning
- supported bundle extension variants

Run the suite directly with:

```bat
bin\GrabRabbitTests\Debug\GrabRabbitTests.exe
```

## Notes

- The build scripts and demo configuration are Windows-first.
- The static library itself is separated cleanly from the demo, but the current checked-in build expects the surrounding dependency layout described above.
