# djvu_worker

A small program that reads a [DjVu](http://djvu.sourceforge.net/) document with
[DjVuLibre](https://sourceforge.net/p/djvu/djvulibre-git/) and writes what it holds to stdout: its attributes
(document type, pages, size, resolution, metadata), its text layer, and pages rendered as RGB images.

It is meant to be started by another program, one process per document, so that the host links no DjVuLibre code
and a crash or a hang on a damaged or hostile file ends only the worker. The output format, the options and the
result codes are in [PROTOCOL.md](PROTOCOL.md). The Opis file catalog's
Plugin.Djvm uses it this way.

```
djvu_worker --attribs --text 65536 --pages 3 --box 256x256 book.djvu > records.bin
djvu_worker --attribs - < page.djvu
```

## Build

DjVuLibre has no CMake build: the worker compiles DjVuLibre's `libdjvu` from a DjVuLibre source tree (3.5.28 or
later) into a static library (`cmake/libdjvu.cmake`). It needs CMake 3.16 and a C++17 compiler: Visual Studio 2019+
on Windows, GCC / Clang on Linux and macOS.

```sh
git clone https://git.code.sf.net/p/djvu/djvulibre-git djvulibre
git -C djvulibre checkout release.3.5.30.1
cmake -S . -B build -DDJVULIBRE_SOURCE_DIR=$PWD/djvulibre
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix <dir>
```

The program is self-contained (the Windows build uses the static C runtime). It decodes the rare DjVu pages that store
an image as JPEG (`BGjp` / `FGjp` chunks) with DjVuLibre's JPEG decoder, linked statically with libjpeg-turbo:
configure with `-Dlibjpeg-turbo_DIR=<prefix>/lib/cmake/libjpeg-turbo` (its `jpeg-static`), or `-DJPEG_ROOT=<prefix>` for
another libjpeg that CMake's FindJPEG finds. `-DDJVU_WORKER_JPEG=OFF` builds without it (such pages do not decode).

## Tests

`tests/test_worker.cpp` runs the reader on the synthetic documents in `tests/data` (made by `tests/data/generate.py`
with DjVuLibre's own tools: two pages, a black upper half and a white lower half, with a text layer and metadata):
bundled, single-page, indirect documents, rotation, the text limit at UTF-8 boundaries, text and metadata that are no
valid UTF-8, size limits, damaged and foreign input, components that leave the document's folder, the command line
and the records.

## License

GNU General Public License, version 2 or (at your option) any later version, like DjVuLibre: see [COPYING](COPYING).
