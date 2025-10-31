# Fitur bahasa lanjutan

## Interpolasi string

Gunakan `"HP ${hp} / ${maxHP}"`. Setiap ekspresi dievaluasi sekali dari kiri ke kanan lalu dikonversi dengan `str`. Tulis `\${hp}` untuk menampilkan teks literal. String bersarang dan pemanggilan fungsi dapat dipakai di dalam kurung kurawal.

## Akses anggota

Field dan method tanpa modifier bersifat `public`. Gunakan `private` untuk membatasi akses ke kelas pemilik atau `protected` untuk menyertakan turunannya. Modifier mendahului `override`. Override tidak boleh mempersempit akses. Constructor otomatis juga memeriksa akses saat pemanggil memberikan nilai field secara eksplisit.

## Constructor kustom

Satu kelas dapat mendefinisikan `constructor(name: String) { this.name = name }`. Panggil dengan `Player("Rani")`. Tanpa constructor eksplisit, inisialisasi posisi masih berlaku. Field dengan default diisi lebih dahulu. Isi semua field wajib di tingkat terluar constructor sebelum memanggil method atau meneruskan `this`. Constructor turunan menggunakan `super(args)` sebagai pernyataan pertama untuk menginisialisasi field induk. Bila induk memiliki constructor kustom, constructor turunan dan pemanggilan super wajib ditulis. Lihat [contoh](../tests/cases/constructor.rook).

## Operator

Deklarasikan `operator +(other: Point) -> Point { ... }` sebagai method. Penerima adalah operand kiri. Operator biner yang dapat diubah ialah `+ - * / % == < <= > >=`, serta unary `-` dan `!`. Perbandingan dan `!` harus menghasilkan Bool. Operator `!=` membalik hasil `==`. Tiap simbol dan jumlah operand memiliki satu implementasi per kelas. Library game menyediakan operasi vektor seperti `pos += velocity * dt`.

## Struct dan semantik nilai

`struct Point { var x: Float; var y: Float }` mendukung constructor, operator, dan method. Inisialisasi variabel, assignment, pemanggilan fungsi, pengembalian nilai, dan penyimpanan elemen menyalin struct. Field struct bersarang ikut disalin. Field kelas dan array tetap menyimpan referensi. `p.x += 1` dan `p.shift()` memodifikasi penerima aslinya. Kesetaraan default membandingkan field. Struct tidak ikut pewarisan kelas dan tidak boleh bersiklus melalui field struct langsung. Representasi internal masih memakai heap dengan helper salin dari compiler. Lihat [pengujian](../tests/cases/structs.rook).
