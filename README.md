# RookLang dan CastleVM

Rook adalah bahasa bertipe statis untuk membuat game. Compiler C++20 menghasilkan bytecode register yang bisa dijalankan di CastleVM atau diterjemahkan ke C11 dan dikompilasi menjadi executable native. Kedua jalur memakai runtime yang sama untuk objek, garbage collection, input, audio, dan rendering.

| [Moonkeep](examples/moonkeep/src/level.rook) · platformer 2D | [Neon Relay](docs/relay.md) · balapan tiga jalur | [Citadel](examples/citadel.rook) · kamera orbit 3D |
|---|---|---|
| ![Pemain melompati jurang di depan kastel](docs/media/gameplay.png) | ![Kapal menuju sel energi emas](docs/media/relay-play.png) | ![Kastel low-poly dengan bendera merah](docs/media/citadel.png) |

## Sekilas bahasa Rook

Coroutine berikut memberikan hadiah satu per satu. Compiler memeriksa bahwa `match` menangani semua varian `Loot`.

```rook
enum Loot { Gold(amount: Int), Potion }

coroutine fn rewards() -> Loot {
    yield Gold(10)
    yield Potion
    yield Gold(5)
}

fn main() {
    var coins = 0
    for item in rewards() {
        match item {
            Gold(amount) => { coins += amount }
            Potion => print("Ramuan ditemukan")
        }
    }
    print("Emas: ${coins}")
}
```

Simpan sebagai `loot.rook` dan jalankan `rook run loot.rook`. Baris terakhir mencetak `Emas: 15`.

## Mulai di Linux

Rook 1.0.0 menargetkan Linux dengan GCC atau Clang. Jika memakai arsip SDK, ekstrak lalu jalankan `export PATH="$PWD/bin:$PATH"` dari folder SDK. Lihat [catatan rilis](CHANGELOG.md) untuk kompatibilitas.

Untuk membangun dari source di Debian atau Ubuntu, jalankan perintah ini dari root repo.

```sh
sudo apt-get install build-essential cmake ninja-build libsdl2-dev libpng-dev nlohmann-json3-dev python3
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 2
ctest --test-dir build --output-on-failure -j 2
export PATH="$PWD/build:$PATH"
```

Python 3.9+ hanya dipakai oleh tes integrasi. Gunakan `-DBUILD_TESTING=OFF` saat konfigurasi bila hanya memerlukan toolchain. CMake minimal 3.20. Build tidak mengunduh library secara otomatis.

```sh
rook --version
rook run examples/hello.rook
rook test examples/relay
rook run examples/relay
rook run examples/moonkeep
rook run examples/citadel.rook
```

**Moonkeep** memakai Enter untuk mulai. Tekan ←/→ atau A/D, lompat dengan Space, ↑ atau W. Kumpulkan sembilan kristal dan capai gerbang. P untuk jeda, R untuk mengulang, Esc untuk keluar. Setelah melewati pos tengah, pemain yang jatuh muncul kembali di sana.

**Neon Relay** memakai Space atau Enter untuk mulai. Pindah jalur dengan ←/→ atau A/D. Ambil 12 sel emas dan hindari palang merah. Tekan P untuk jeda, R untuk mengulang, Esc untuk keluar.

**Citadel** memakai tombol panah untuk mengorbit, Space untuk mengaktifkan atau menghentikan putaran otomatis, Esc untuk keluar.

Moonkeep dan Neon Relay punya replay yang bisa dijalankan tanpa layar.

```sh
rook run examples/moonkeep --headless --frames 550 \
  --input examples/moonkeep/perfect.input --screenshot /tmp/moonkeep.png
rook run examples/relay --headless --frames 820 \
  --input examples/relay/perfect.input --screenshot /tmp/relay.png
```

Hasil yang diharapkan adalah `Moonkeep cleared: 9/9, falls: 0` dan `Neon Relay clear: 12/12 CELLS    BEST COMBO 12`.

## Buat game

```sh
rook new petualangan --game
cd petualangan
rook test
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

- [Bahasa Rook](docs/language.md) membahas tipe, fungsi, loop, kelas, array, dan modul.
- [Fitur lanjutan](docs/advanced.md) mencakup struct, enum, pattern matching, interface, trait, generics, closure, coroutine, macro, dan evaluasi saat kompilasi.
- [Koleksi](docs/collections.md) menjelaskan `Option`, `Result`, `Map`, `Queue`, serta operasi array.
- [Game 2D dan 3D](docs/game.md) menjelaskan frame loop, sprite, tilemap, kamera, audio, event, timer, dan replay.
- [Cara kerja Neon Relay](docs/relay.md) menelusuri satu ketukan dari coroutine sampai tampilan skor di layar.
- [Toolchain](docs/toolchain.md) membahas proyek, tes, dependensi lokal, hot reload, debugger, profiler, dan LSP.
- [CastleVM dan API host](docs/runtime.md) menjelaskan bytecode, GC, backend C, dan cara menjalankan Rook dari C atau C++.

## Cakupan rilis 1.0

Renderer software ditujukan untuk pixel art dan adegan 3D sederhana. Coroutine berjalan kooperatif dan GC berjalan sinkron. Package manager memakai direktori lokal. Gunakan source, bytecode, dan binding native dari sumber tepercaya. Rilis Linux ini belum menyediakan isolasi mod, JIT, editor visual, registry paket publik, atau target web dan mobile.

Buat arsip source dan SDK dari build Release dengan `tools/package.sh build dist`. SDK menyertakan Moonkeep, Neon Relay, dan Citadel sebagai executable native untuk arsitektur Linux mesin build. Periksa kedua arsip dengan `(cd dist && sha256sum -c rook-1.0.0-SHA256SUMS.txt)`. Tes `sdk_distribution` memeriksa compiler dan ketiga demo setelah SDK dipindahkan ke direktori baru.
