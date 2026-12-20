# Neon Relay

| ![Judul Neon Relay](media/relay.png) | ![Kapal di jalur kiri mengambil sel](media/relay-play.png) |
|---|---|

Neon Relay adalah game tiga jalur yang seluruh logikanya ditulis dalam Rook. Ambil 12 sel emas dan hindari palang merah. Setiap tabrakan mengurangi satu dari tiga poin energi kapal. Melewatkan sel atau menabrak palang memutus combo. Pindah jalur langsung berlaku saat tombol ditekan. Kapal meluncur ke jalur baru selama beberapa frame berikutnya.

Jalankan `rook run examples/relay`. Tekan Space atau Enter untuk mulai. Gunakan ← dan → atau A dan D untuk bergeser satu jalur per ketukan tombol. P untuk jeda atau lanjut, R untuk mulai ulang, dan Esc untuk keluar.

## Cara kerja satu ketukan

1. [course.rook](../examples/relay/src/course.rook) menetapkan tempo 90 BPM. Fungsi `comptime fn beatFrames` menghitung 40 frame per ketukan pada 60 Hz. Nilai itu tersimpan dalam `const Beat`.
2. Constructor `Course()` mendaftarkan coroutine privat `stream` ke [Scheduler](../lib/game/tasks.rook). Setiap ketukan memunculkan satu penanda. Setelah tiga ketukan, penanda melewati posisi kapal.
3. `Course.update` menerima interface `Pilot` dan memeriksa jalur yang dipilih. Hasil dikirim sebagai enum `Contact` lewat [Signal<Contact>](../lib/game/events.rook). Varian `Collect(index)` membawa nomor sel.
4. [main.rook](../examples/relay/src/main.rook) menghubungkan method `ship.respond` dan satu closure untuk menyalakan efek cahaya. Kedua listener menerima event yang sama. `match` membedakan sel, benturan, dan palang yang berhasil dihindari. Trait `Shield` menyumbang method `alive()` untuk mengecek kondisi kalah.
5. [art.rook](../examples/relay/src/art.rook) menerima koordinat dari struct `Point`. Operator `+` menggabungkan titik hilang dan perpindahan relatif. Kode rendering memakai alias namespace `track` untuk mengakses definisi lintasan.
6. Macro `tally` menyusun teks hasil dari jumlah sel dan combo tertinggi menggunakan interpolasi. Mengganti judul atau warna tidak mengubah aturan main.

## Replay dan build

Dari direktori repo, jalankan replay tanpa layar.

```sh
rook run examples/relay --headless --frames 820 \
  --input examples/relay/perfect.input --screenshot /tmp/relay.png
```

Hasilnya `Neon Relay clear: 12/12 CELLS    BEST COMBO 12`. Ubah jumlah frame ke 155 untuk memeriksa posisi kapal saat sel kedua mendekat. Gunakan `rook bundle examples/relay -o out/relay` untuk menghasilkan executable dengan aset di sampingnya.

PNG yang diperlukan sudah disertakan. Untuk membuatnya ulang di direktori lain, jalankan `cmake --build build --target relay_art` dan `build/relay_art /tmp/relay-art`. [Generator](../tools/relay_art.cpp) membuat latar, bentuk huruf, dan kapal dengan C++ dan libpng.
