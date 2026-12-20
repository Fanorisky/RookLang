# RookLang dan CastleVM

Rook adalah bahasa bertipe statis untuk membuat game. Compiler C++20 menghasilkan bytecode register yang bisa dijalankan di CastleVM atau diterjemahkan ke C11 dan dikompilasi menjadi executable native. Kedua jalur memakai runtime yang sama untuk objek, garbage collection, input, audio, dan rendering.

| [Moonkeep](examples/moonkeep/src/level.rook) · platformer 2D | [Citadel](examples/citadel.rook) · kamera orbit 3D |
|---|---|
| ![Pemain melompati jurang di depan kastel](docs/media/gameplay.png) | ![Kastel low-poly dengan bendera merah](docs/media/citadel.png) |

## Mulai di Linux

Versi 0.1.0 menargetkan Linux dengan GCC atau Clang. Pada Debian dan Ubuntu, pasang dependensi berikut.

```sh
sudo apt-get install build-essential cmake ninja-build libsdl2-dev libpng-dev nlohmann-json3-dev python3
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
ctest --test-dir build --output-on-failure -j 2
export PATH="$PWD/build:$PATH"
```

Python 3.9+ hanya dipakai oleh tes integrasi. Gunakan `-DBUILD_TESTING=OFF` saat konfigurasi bila hanya memerlukan toolchain. CMake minimal 3.20. Build tidak mengunduh library secara otomatis.

```sh
rook run examples/hello.rook
rook run examples/moonkeep
rook run examples/citadel.rook
```

**Moonkeep** — Tekan Enter untuk mulai. Bergerak dengan ←/→ atau A/D, lompat dengan Space, ↑ atau W. Kumpulkan sembilan kristal dan capai gerbang. P untuk jeda, R untuk mengulang, Esc untuk keluar. Setelah melewati pos tengah, pemain yang jatuh muncul kembali di sana.

**Citadel** — Gunakan tombol panah untuk mengorbit, Space untuk mengaktifkan atau menghentikan putaran otomatis, Esc untuk keluar.

Tanpa layar, jalankan replay yang menyelesaikan Moonkeep.

```sh
rook run examples/moonkeep --headless --frames 550 \
  --input examples/moonkeep/perfect.input --screenshot /tmp/moonkeep.png
```

Hasil yang diharapkan adalah `Moonkeep cleared: 9/9, falls: 0`.

## Buat game

```sh
rook new petualangan --game
cd petualangan
rook run --watch
```

Ubah `src/main.rook` sambil game berjalan. Contoh satu file berikut bisa menggantikan isi template.

```rook
import game

class Game extends App {
    var x: Float = 160

    override fn update(dt: Float) {
        if down("left") { this.x -= 100 * dt }
        if down("right") { this.x += 100 * dt }
        this.x = clamp(this.x, 8, 312)
    }

    override fn draw() {
        clear(0x141933)
        circle(this.x, 90, 8, 0xffbd64)
    }
}

fn main() {
    run(Game(), 320, 180, "Petualangan", 3)
}
```

## Build dan distribusi

Perintah berikut dijalankan dari direktori proyek `petualangan`.

```sh
rook check
rook build
castlevm out/petualangan.rbc
rook disasm out/petualangan.rbc
rook emit-c -o out/game.c
rook build --native
./out/petualangan
rook bundle -o dist/linux
./dist/linux/petualangan
```

`rook bundle` membutuhkan direktori tujuan baru atau kosong. Salin seluruh direktori hasil ke mesin Linux yang kompatibel. Executable membawa runtime Castle secara statis dan membutuhkan library sistem SDL2, libpng, libstdc++ serta dependensinya. Pemain tidak perlu memasang compiler Rook. `rook build --native` menggunakan compiler C dan linker C++ pada mesin pembuat game.

Untuk memasang toolchain beserta header, library, dan konfigurasi CMake, jalankan dari root RookLang.

```sh
cmake --install build --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
```

## Panduan

- [Bahasa Rook](docs/language.md) mencakup tipe, kontrol alur, kelas, array, dan modul.
- [Game 2D dan 3D](docs/game.md) menjelaskan frame loop, sprite, tilemap, kamera, audio, serta replay.
- [Toolchain](docs/toolchain.md) membahas proyek, dependensi lokal, hot reload, debugger, profiler, dan LSP.
- [CastleVM dan API host](docs/runtime.md) menjelaskan format bytecode, eksekusi, GC, backend C, dan embedding.

## Cakupan versi 0.1

Toolchain ini masih tahap awal. Format RBC dan API bisa berubah pada rilis berikutnya. Renderer software cocok untuk game pixel art dan adegan 3D sederhana. GC berjalan sinkron. Package manager mengelola direktori lokal. Backend native saat ini memakai toolchain POSIX di Linux. Belum ada JIT, editor visual, registry publik, target web/mobile, atau isolasi untuk menjalankan mod dari pihak yang tidak dipercaya.

Untuk membuat arsip source dan SDK siap pakai dari build Release, jalankan `tools/package.sh build dist`. Hasilnya mencakup executable Moonkeep dan Citadel untuk arsitektur Linux mesin build.
