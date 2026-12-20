# Proyek dan toolchain

Gunakan `rook --help` untuk ringkasan perintah dan `rook api` untuk signature fungsi bawaan. Seluruh contoh mengasumsikan `rook` dan `castlevm` sudah ada di PATH.

## Proyek

| Perintah | Hasil |
|---|---|
| `rook new hello` | Proyek CLI dengan `src/main.rook` |
| `rook new demo --game` | Template game, folder aset, dan `import game` |
| `rook new util --lib` | Library dengan `src/lib.rook` |
| `rook check [path]` | Parse, resolusi simbol dan pemeriksaan tipe |
| `rook test [path]` | Menjalankan blok tes dalam VM terpisah |
| `rook run [path]` | Menjalankan source atau bytecode |
| `rook debug [path]` | Mode debugger CastleVM |
| `rook disasm [path]` | Menampilkan instruksi beserta nomor baris |
| `rook build [path]` | Membuat file `.rbc` |
| `rook emit-c [path]` | Menghasilkan kode C11 yang memakai API runtime Castle |
| `rook build [path] --native` | Membuat executable native |
| `rook bundle [path] -o DIR` | Menyiapkan executable dan salinan aset dalam direktori kosong |
| `rook lsp` | Menjalankan language server lewat stdio |

`path` dapat berupa file, direktori proyek, atau `rook.json`. Jika dilewatkan, perintah menggunakan direktori aktif. Tanpa manifest, Rook mencari `main.rook` di direktori tersebut. Hasil build masuk ke `out/`. Gunakan `-o FILE` untuk lokasi khusus. Perintah `castlevm file.rbc` bisa dipakai langsung tanpa source.

`rook bundle` menerima source atau bytecode. Contohnya, `rook bundle out/demo.rbc -o dist/game` menyertakan executable dan direktori `assets` seperti yang dipakai `castlevm`. Untuk file di `out/`, folder `out/assets` diutamakan jika ada, lalu `assets` di root proyek. Untuk file bytecode di lokasi lain, letakkan `assets` di samping file tersebut. Pilih nama executable selain `assets` bila game punya aset.

Semua template dari `rook new` menyertakan satu tes yang bisa langsung dijalankan dan file `.gitignore` untuk mengecualikan direktori `out/`.

Contoh manifest game dengan satu dependensi lokal.

```json
{
  "name": "demo",
  "entry": "src/main.rook",
  "dependencies": {
    "util": "../util"
  }
}
```

`name` adalah identifier. Path relatif ditafsirkan dari direktori manifest. Contoh penggunaan dari direktori kosong berikut mencetak `Hello from util!`.

```sh
rook new util --lib
rook new demo
cd demo
rook add ../util
rook list
printf 'import util\nfn main() { print(greeting()) }\n' > src/main.rook
rook run
```

`rook remove util` menghapus dependensi dari manifest tanpa menghapus direktori library. Hapus pula pemakaian `util` dari source bila ingin menjalankan proyek itu lagi. Dependency transitif dilacak dari manifest lokal. Konflik nama dan siklus dependensi ditolak. Tidak ada proses download atau resolusi versi. Modul hanya dikompilasi jika diimpor.

## Menguji proyek

Tulis blok `test` di tingkat file. Nama berupa string literal unik di file tersebut. Blok bisa memakai fungsi privat file yang sama.

```rook
private fn damage(raw: Int) -> Int { return raw / 2 }

test "armor absorbs half" {
    assert(damage(8) == 4, "damage")
}
```

```sh
rook test
rook test examples/relay
rook test examples/relay --filter "beat"
rook test examples/relay --limit 2000000 --frames 10
```

Runner memuat file utama beserta impor yang dijangkau di dalam direktori proyek. Untuk menjalankan tes sebuah modul secara langsung, berikan path file, misalnya `rook test src/rules.rook`. Tidak perlu mendefinisikan `main`. Setiap tes menerima CastleVM baru dalam mode headless dengan batas awal 10 juta instruksi. Opsi `--input` dan `--assets` juga diterima. `--filter` mencari bagian nama tes dan membedakan huruf besar dan kecil.

Error runtime atau assertion yang gagal tidak menghentikan tes berikutnya. Exit code 1 menandakan kegagalan, kesalahan kompilasi, atau tidak ada tes yang cocok. `rook check` dan LSP memeriksa tipe dalam tes. Build biasa dan `rook run` memeriksa sintaks lalu membuang blok tes sebelum menghasilkan bytecode. Gunakan source untuk menjalankan tes.

## Iterasi game

`rook run --watch` memeriksa waktu modifikasi file yang sudah dimuat setiap sekitar 150 ms saat `present()`. Jika ada perubahan, compiler mencoba membangun kandidat dan melakukan verifikasi. Ganti logika atau konstanta dalam `update`, `draw`, atau helper yang sudah selesai dieksekusi pada batas frame. Objek, posisi, skor, dan window dipertahankan. Nilai awal field yang diubah hanya berlaku untuk objek baru.

Perubahan daftar modul, signature, layout kelas, urutan deklarasi, atau instruksi fungsi yang masih berada di stack atau coroutine yang sedang berhenti pada yield memerlukan restart. Error kompilasi mencetak pesan ke stderr dan kode lama terus berjalan. Mode ini khusus source di VM. File PNG dan WAV yang telah di-cache tidak dimuat ulang.

## Debugging dan profiling

```sh
rook debug examples/hello.rook
rook run examples/hello.rook --profile
rook run examples/moonkeep --headless --frames 60 --limit 5000000
```

Debugger berhenti sebelum baris pertama. Masukkan perintah di prompt `(castle)`.

| Perintah | Fungsi |
|---|---|
| `s` atau `step` | Lanjut ke baris berikutnya, termasuk masuk fungsi |
| `n` atau `next` | Melangkah melewati pemanggilan fungsi |
| `b 12` atau `break 12` | Menandai baris 12 pada file saat ini |
| `clear` | Menghapus semua breakpoint |
| `c` atau `continue` | Berjalan sampai breakpoint atau selesai |
| `locals`, `p name` | Membaca register lokal bernama yang sudah berisi nilai |
| `bt` | Menampilkan call stack |
| `q` | Menghentikan sesi |

Debugger bekerja berdasarkan baris source. Beberapa pernyataan pada baris yang sama tidak diberi titik berhenti terpisah. Register lokal dapat tetap menampilkan nilai setelah keluar dari blok sampai frame fungsi berakhir.

`--profile` mencetak statistik ke stderr, meliputi jumlah panggilan, instruksi, dan waktu inklusif tiap fungsi. Waktu inklusif menghitung fungsi anak dan waktu tunggu frame. Jangan menjumlahkan kolom ini untuk menghitung durasi program. `--limit N` menetapkan batas jumlah instruksi total. Pada executable native, instruksi yang dihitung adalah operasi Rook sebelum optimisasi compiler C. `--limit` tidak membatasi biaya satu fungsi native atau alokasi memori.

## Editor

Pasangkan ekstensi `.rook` dengan filetype `rook`, beri editor perintah server `["rook", "lsp"]`, dan gunakan direktori `rook.json` sebagai root. Server menerima JSON-RPC dengan header Content-Length dan sinkronisasi dokumen penuh melalui stdin/stdout.

Server mengirim diagnostic saat dokumen dibuka dan diubah. Completion, hover, dan go-to-definition menggunakan deklarasi source, termasuk tipe generik, enum dan variannya, field, fungsi, konstanta, macro, dan coroutine. Outline dokumen menampilkan deklarasi file aktif. Pencarian anggota berdasarkan nama sehingga method atau field bernama sama pada beberapa kelas bisa mengarah ke deklarasi pertama. Saat ada kesalahan sintaks, completion menggunakan hasil kompilasi terakhir yang berhasil. Diagnostik menampilkan error pertama per kompilasi.

## Lingkungan build

Compiler C dan C++ default berasal dari konfigurasi CMake. Atur `CC` dan `CXX` ke nama executable atau path tanpa argumen untuk menggantinya. Toolchain harus menerima `-std=c11`, `-fexceptions`, dan `-ffp-contract=off`. `ROOK_HOME` dapat diarahkan ke prefix hasil instalasi lengkap bila toolchain dipindahkan. Struktur standar memakai `bin`, `include/rook`, `lib`, dan `share/rook`.

Untuk menjalankan tes dengan sanitizer pada Linux, gunakan build terpisah.

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DROOK_SANITIZE=ON
cmake --build build-asan -j 2
ctest --test-dir build-asan --output-on-failure -j 2
```
