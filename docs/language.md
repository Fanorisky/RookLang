# Bahasa Rook 0.1

Satu program dapat terdiri atas beberapa file `.rook`. Setiap file bisa mendeklarasikan fungsi, tipe, konstanta, macro, dan tes. Eksekusi dimulai dari `fn main()` atau `fn main() -> Int`. Nilai `Int` yang dikembalikan menjadi kode keluar proses. `rook check` juga menerima modul library tanpa `main`.

## Nilai dan binding

```rook
fn main() {
    let title = "Platformer"
    var score: Int = 0
    let speed: Float = 120
    score += 1
    print(title + " / " + str(score))
}
```

- `let` menetapkan binding sekali. `var` dapat diisi ulang. Keduanya harus mendapat nilai awal.
- Parameter dan variabel iterasi bersifat tetap. Anggota objek serta elemen array masih bisa diubah lewat binding tetap.
- Tipe lokal disimpulkan dari ekspresi bila anotasi tidak ditulis. Parameter dan field wajib mencantumkan tipe. Fungsi tanpa `-> T` menghasilkan `Void`.
- `Int` adalah bilangan bertanda 64-bit. Literal desimal dan heksadesimal seperti `0xffa028` tersedia. Penjumlahan, pengurangan, dan perkalian membungkus modulo 2⁶⁴. Pembagian dua `Int` dibulatkan menuju nol. Sisa bagi mengikuti tanda pembilang. Nilai minimum dibagi -1 kembali ke nilai minimum.
- `Float` menggunakan double. Literal bisa berbentuk `1.25` atau `1e-3`. Konversi implisit dari `Int` ke `Float` tersedia saat diperlukan. Gunakan `int(x)` untuk memotong pecahan menuju nol. Konversi di luar rentang dan pembagian dengan nol menghasilkan error runtime.
- `Bool` hanya menerima `true` dan `false`. Tidak ada konversi implisit angka menjadi kondisi.
- `String` menggunakan byte UTF-8. Gunakan tanda kutip ganda dan escape `\n`, `\r`, `\t`, `\"`, atau `\\`. Operator `+` menyambung dua string. Interpolasi seperti `"Skor ${score}"` menyisipkan hasil ekspresi. `.length` dan `substring(teks, awal, jumlah)` memakai satuan byte. Potong di batas karakter UTF-8.
- Tidak ada literal null. `Void` tidak bisa disimpan di variabel.

Nama bersifat case-sensitive, menggunakan huruf ASCII, digit, dan garis bawah, serta tidak diawali digit. Akhiri pernyataan dengan baris baru atau `;`. Pemisah boleh dihilangkan tepat sebelum `}`. Komentar menggunakan `//` atau `/* ... */` yang bisa bersarang.

## Fungsi, percabangan, dan loop

```rook
fn sumEven(n: Int) -> Int {
    var total = 0
    for i in 0..n {
        if i % 2 != 0 { continue }
        total += i
    }
    return total
}

fn main() {
    var n = 5
    while n > 0 {
        if n == 3 { break }
        print(sumEven(n))
        n -= 1
    }
}
```

Rentang `a..b` mencakup a dan mengecualikan b. Batas dievaluasi sekali ketika masuk loop. Rentang kosong bila a ≥ b. Gunakan `while` untuk iterasi menurun. Blok `if`, `else if`, `else`, `for`, dan `while` memakai kurung kurawal. Tulis nilai kembalian di baris yang sama dengan `return`. Fungsi bernilai harus mengembalikan nilai di semua jalur, termasuk jalur ketika loop tidak dijalankan.

`for actor in actors { actor.update(dt) }` mengunjungi elemen array sesuai urutan. Array dievaluasi sekali. Batas awal disimpan, penambahan di belakang tidak memperpanjang loop, dan loop berhenti bila indeks berikutnya sudah melewati panjang terkini. Penghapusan dapat menggeser elemen yang belum dikunjungi. Elemen struct disalin. Pakai loop indeks untuk mengubah struct yang tersimpan dalam array.

`for event in stream { print(event) }` menerima `Coroutine<T>` yang menghasilkan nilai. Setiap iterasi melanjutkan coroutine hingga `yield` berikutnya. `break` meninggalkan coroutine dalam keadaan tertunda. Lihat [contoh iterasi](../tests/cases/iteration.rook).

Urutan operator dari prioritas tinggi ke rendah adalah akses anggota, indeks dan pemanggilan, lalu unary `!` dan `-`, lalu `* / %`, `+ -`, perbandingan `< <= > >=`, kesetaraan `== !=`, `&&`, dan `||`. Operator logika berhenti segera setelah hasil diketahui. `%` hanya untuk integer. Assignment `=`, `+=`, `-=`, `*=`, `/=`, dan `%=` adalah pernyataan. Ekspresi penerima dan indeks dievaluasi sekali sebelum sisi kanan.

## Array

```rook
fn main() {
    let scores: [Int] = []
    scores.push(4)
    scores.push(8)
    scores[0] += 2
    let last = scores.pop()
    print(last)
    scores.remove(0)
    scores.clear()

    let grid: [[Float]] = [[1, 2.5], [3, 4]]
    print(grid[0][1])
}
```

Array dimulai di indeks 0. `remove(i)` menggeser elemen berikutnya. `pop()` menghapus dan mengembalikan elemen terakhir. `length` hanya bisa dibaca. Array kosong memerlukan konteks tipe. Tanpa konteks, tipe elemen pertama berlaku untuk elemen berikutnya. Akses di luar batas dan `pop()` pada array kosong menghasilkan error runtime.

## Kelas dan dispatch virtual

```rook
class Actor {
    var name: String
    var hp: Int = 10
    fn damage(n: Int) { this.hp -= n }
}

class Knight extends Actor {
    override fn damage(n: Int) { this.hp -= n / 2 }
}

fn main() {
    let actor: Actor = Knight("Rani")
    actor.damage(4)
    print(actor.hp)
}
```

Pemanggilan `Knight("Rani")` mengisi field sesuai urutannya, dimulai dari field induk. Field tersisa harus memiliki nilai default. Default dievaluasi ulang untuk setiap objek dalam lingkup terpisah tanpa `this`. Gunakan `this.field` atau `this.method()` di dalam method. Anggota tanpa modifier bersifat publik. Gunakan `private` untuk akses dalam kelas pemilik atau `protected` untuk menyertakan kelas turunan. Pewarisan tunggal memakai `extends`. Method yang mengubah perilaku induk wajib mencantumkan `override` dengan tipe parameter dan hasil yang sama. Contoh di atas mencetak 8.

Untuk inisialisasi khusus, definisikan `constructor`. Constructor turunan dapat menjalankan `super(...)` di baris pertamanya. Di dalam override, gunakan `super.damage(n)` untuk memanggil implementasi induk. Lihat [constructor, super, dan operator](advanced.md).

Instance kelas dan array disimpan sebagai referensi. Menyalin binding mempertahankan identitas objek. Secara default `==` membandingkan identitas objek dan array, serta isi untuk string. Tipe `struct` disalin sebagai nilai. Perbandingan struct dan enum memeriksa isinya. Nilai turunan bisa diteruskan ke parameter induk. Array bersifat invarian agar array khusus turunan tidak bisa diisi objek induk lewat alias.

## Modul dan fungsi bawaan

`import world.player` mencari `world/player.rook` di direktori modul pemanggil, direktori `src` proyek, root proyek, lalu library standar. Nama paket lokal yang tercantum langsung di manifest diutamakan. Modul dimuat sekali per path kanonis. Modul tanpa `namespace` menggunakan ruang nama global. Modul dengan `namespace world.player` dapat diimpor dengan `import world.player as p`, lalu dipakai sebagai `p.Player()`. Deklarasi tingkat file bertanda `private` hanya terlihat di file itu. Urutan deklarasi bebas, termasuk fungsi rekursif.

Lihat semua signature lewat `rook api`. Tanda `*` di daftar itu berarti nilai tipe apa pun.

| Kegunaan | Fungsi |
|---|---|
| Output dan pemeriksaan | `print(value)`, `str(value)`, `assert(kondisi, pesan)` |
| Angka | `int(x)`, `float(n)`, `abs`, `min`, `max`, `clamp`, `ceil`, `floor`, `sqrt`, `pow` |
| Sudut dalam radian | `sin(x)`, `cos(x)`, `atan2(y, x)` |
| Simulasi | `seed(n)` dan `random()` dengan hasil di [0, 1) |
| Memori | `collect()` dan `heapSize()` untuk jumlah objek heap |

Lanjutkan ke [fitur bahasa lanjutan](advanced.md) atau [koleksi standar](collections.md). Contoh yang diuji pada kedua backend tersedia di [features.rook](../tests/features.rook).
