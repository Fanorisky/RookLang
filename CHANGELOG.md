# Catatan rilis

## 1.0.0

Rook dan CastleVM mendukung dua jalur eksekusi di Linux. `rook run` menjalankan program di VM. `rook build --native` menghasilkan executable melalui C11 dan runtime Castle. Keduanya memakai implementasi yang sama untuk grafis, audio, input, memori, dan binding host.

### Bahasa

- Constructor kustom, `super`, modifier akses dan operator kelas. Referensi yang disimpan oleh constructor induk tetap menunjuk objek turunan.
- Struct dengan semantik nilai, enum dengan payload, dan `match` dengan guard serta pemeriksaan kelengkapan.
- Interface, trait dengan implementasi default, namespace, alias impor, dan deklarasi privat per file.
- Generics dengan inferensi dan batasan tipe, termasuk method generik. Fungsi sebagai nilai, closure, callback method dan coroutine kooperatif.
- Interpolasi string, konstanta, fungsi `comptime`, percabangan saat kompilasi, serta macro ekspresi.

### Game dan perangkat pengembangan

- Modul [core dan collections](docs/collections.md) menyediakan nilai opsional, hasil operasi, transformasi array, antrean, dan map berurutan.
- [Signal dan Scheduler](docs/game.md) mendukung event bertipe, penundaan, pembatalan tugas, serta timer berulang.
- [Neon Relay](docs/relay.md) menyertakan source, aset, tes, dan replay kemenangan. Moonkeep menggunakan enum untuk fase permainan. Citadel mendemonstrasikan kamera orbit 3D.
- `rook test` menjalankan setiap tes dalam VM tersendiri. Template proyek menyertakan tes. Language server mengenali deklarasi generik, varian enum, macro, dan coroutine.

### Kompatibilitas

- Compiler menulis [RBC 3](docs/runtime.md). Loader menerima RBC 1 dan 2. Gunakan compiler baru untuk membangun ulang bytecode lama agar mendapat semantik constructor yang diperbarui.
- `match`, `yield`, `comptime`, dan `super` merupakan kata kunci. Ganti nama identifier yang memakai kata tersebut sebelum kompilasi ulang.
- Untuk program C/C++ yang memakai runtime secara langsung, bangun ulang dengan header dan library dari rilis yang sama.
- SDK biner ditujukan untuk Linux dengan arsitektur dan library sistem yang kompatibel dengan mesin build. Gunakan arsip source untuk membangun toolchain pada distribusi lain.

## 0.1.0

Versi awal menyertakan compiler C++20, CastleVM, backend C11, library game 2D dan 3D, Moonkeep, Citadel, serta CLI untuk proyek, debugging, profiling, dan hot reload.
