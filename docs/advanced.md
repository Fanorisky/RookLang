# Fitur bahasa lanjutan

## Interpolasi string

Gunakan `"HP ${hp} / ${maxHP}"`. Setiap ekspresi dievaluasi sekali dari kiri ke kanan lalu dikonversi dengan `str`. Tulis `\${hp}` untuk menampilkan teks literal. String bersarang dan pemanggilan fungsi dapat dipakai di dalam kurung kurawal.

## Akses anggota

Field dan method tanpa modifier bersifat `public`. Gunakan `private` untuk membatasi akses ke kelas pemilik atau `protected` untuk menyertakan turunannya. Modifier mendahului `override`. Override tidak boleh mempersempit akses. Constructor otomatis juga memeriksa akses saat pemanggil memberikan nilai field secara eksplisit.

## Constructor kustom

Satu kelas dapat mendefinisikan `constructor(name: String) { this.name = name }`. Panggil dengan `Player("Rani")`. Tanpa constructor eksplisit, inisialisasi posisi masih berlaku. Field dengan default diisi lebih dahulu. Isi semua field wajib di tingkat terluar constructor sebelum memanggil method atau meneruskan `this`. Constructor turunan menggunakan `super(args)` sebagai pernyataan pertama untuk menginisialisasi field induk. Bila induk memiliki constructor kustom, constructor turunan dan pemanggilan super wajib ditulis. Lihat [contoh](../tests/cases/constructor.rook).

Jika constructor induk menyimpan `this` atau callback seperti `this.label`, referensinya tetap menunjuk objek yang sama. Selama field wajib turunan belum lengkap, method virtual memakai implementasi induk. Begitu semua field turunan terisi, referensi tadi mengikuti override turunan. Lihat [contoh registry aktor](../tests/cases/identity.rook).

## Memanggil implementasi induk

`super.method(args)` memilih implementasi pada induk langsung dari kelas tempat method ditulis. Penerimanya tetap objek `this`, sehingga pemanggilan virtual lain di dalam implementasi induk mengikuti override objek tersebut. `super.method` tanpa kurung bisa disimpan sebagai callback. Aturan `private` dan `protected` tetap berlaku. Di constructor, selesaikan inisialisasi field wajib sebelum memakai `super.method`.

```rook
class Actor {
    var hp: Int = 10
    fn damage(n: Int) { this.hp -= n }
}
class Knight extends Actor {
    override fn damage(n: Int) { super.damage(n / 2) }
    fn directHit() -> fn(Int) { return super.damage }
}
fn main() {
    let knight = Knight()
    let poison = knight.directHit()
    knight.damage(4)
    poison(3)
    assert(knight.hp == 5, "armor and poison")
}
```

Lihat [kasus pewarisan bertingkat, closure dan coroutine](../tests/cases/super.rook).

## Operator

Deklarasikan `operator +(other: Point) -> Point { ... }` sebagai method. Penerima adalah operand kiri. Operator biner yang dapat diubah ialah `+ - * / % == < <= > >=`, serta unary `-` dan `!`. Perbandingan dan `!` harus menghasilkan Bool. Operator `!=` membalik hasil `==`. Tiap simbol dan jumlah operand memiliki satu implementasi per kelas. Library game menyediakan operasi vektor seperti `pos += velocity * dt`.

## Struct dan semantik nilai

`struct Point { var x: Float; var y: Float }` mendukung constructor, operator, dan method. Inisialisasi variabel, assignment, pemanggilan fungsi, pengembalian nilai, dan penyimpanan elemen menyalin struct. Field struct bersarang ikut disalin. Field kelas dan array tetap menyimpan referensi. `p.x += 1` dan `p.shift()` memodifikasi penerima aslinya. Kesetaraan default membandingkan field. Struct tidak ikut pewarisan kelas dan tidak boleh bersiklus melalui field struct langsung. Representasi internal masih memakai heap dengan helper salin dari compiler. Lihat [pengujian](../tests/cases/structs.rook).

## Enum dengan payload

`enum Action { Idle, Run(speed: Float), Attack(damage: Int) }` mendefinisikan tiga varian. Buat nilai dengan `Action.Idle` atau `Action.Run(2.5)`. Nama varian unik bisa dipakai tanpa nama enum. Anotasi tipe dan tipe parameter juga dapat membedakan varian yang sama pada dua spesialisasi generik. Field `.tag` hanya bisa dibaca, dimulai dari nol menurut urutan deklarasi. Kesetaraan memeriksa tag dan payload. Tipe data rekursif seperti `enum Chain { Empty, Next(n: Int, tail: Chain) }` juga didukung.

## Pattern matching

```rook
enum Action { Idle, Run(speed: Float), Attack(damage: Int) }
fn label(a: Action) -> String {
    return match a {
        Idle => "stay"
        Run(speed) if speed > 5 => "sprint"
        Run(_) => "walk"
        Attack(n) => "hit ${n}"
    }
}
fn main() { print(label(Attack(4))) }
```

Subjek dievaluasi sekali. Cabang pertama yang cocok dipakai. `match` sebagai nilai membutuhkan ekspresi dengan tipe hasil yang cocok. Sebagai pernyataan, gunakan pemanggilan fungsi atau blok. Pola mendukung enum bersarang, literal Int, Bool, String, dan wildcard `_`. Cabang dengan guard atau pola payload yang membatasi nilai memerlukan cabang cadangan. Int dan String membutuhkan wildcard. Lihat [contoh lengkap](../tests/cases/match.rook).

## Interface dan trait

`interface Actor { fn id() -> Int }` menetapkan kontrak. `trait Scored { fn score() -> Int; fn bonus() -> Int { return this.score() * 2 } }` dapat menyumbang implementasi default. Deklarasikan `class Hero implements Actor, Scored` untuk memenuhi keduanya. Struct juga dapat mengimplementasikan kontrak. Saat disimpan dalam variabel bertipe interface, struct disalin. Nilai bertipe interface membandingkan identitas referensi. Semua method kontrak harus publik dan cocok persis. Bila dua trait menyumbang default yang sama, tulis implementasi eksplisit. Subkelas mewarisi kontrak dan dapat mengubah perilaku lewat override. Lihat [contoh](../tests/cases/contracts.rook).

## Namespace modul

Awali file dengan `namespace world.north`. File pemanggil bisa menggunakan `import world.north as n`, lalu `let p: n.Player = n.create()`. Tanpa alias, akses melalui nama namespace lengkap. Di dalam modul sendiri gunakan nama singkat. Deklarasi tingkat file dengan `private` hanya tampak dalam file tersebut. Modul tanpa namespace mempertahankan perilaku global. Nama fungsi `extern` tetap mengikuti nama simbol host. Contoh ada di [modules.rook](../tests/cases/modules.rook).

## Generics

Tulis `class Box<T> { var item: T }` dan `fn first<T>(items: [T]) -> T { return items[0] }`. Compiler membuat spesialisasi saat tipe dipakai. Argumen tipe bisa ditulis eksplisit seperti `Box<Float>(1)` atau disimpulkan dari argumen seperti `Box(42)`. Gunakan bentuk eksplisit bila tidak ada data untuk inferensi, misalnya `Stack<String>()`. Batasan `T: Rated` meminta tipe yang memenuhi `Rated`. Mendukung fungsi tingkat modul, kelas, struct, enum, interface, dan trait. Batasan dapat merujuk ke parameter tipe lain, misalnya `U: Source<T>`. Lihat [contoh](../tests/cases/generics.rook).

Method kelas dan struct dapat menambahkan parameter tipe. Pada `Inventory<T>`, deklarasi `fn map<U>(f: fn(T) -> U) -> Inventory<U>` memungkinkan pengubahan tipe setiap elemen lewat callback. Panggil dengan `bag.map(label)` atau simpan reference bertipe eksplisit seperti `bag.map<String>`. Method generik memakai spesialisasi statis yang diwarisi kelas turunan dan tidak bisa di-override. Pemanggilan method virtual biasa di dalamnya tetap mengikuti kelas penerima. Lihat [contoh](../tests/cases/methods.rook).

## Fungsi sebagai nilai

Tipe `fn(Int) -> String` menerima satu Int dan mengembalikan String. Hasil default adalah Void. Fungsi bisa dikirim sebagai argumen, dikembalikan, dan disimpan dalam array atau field. Contohnya `let hit = enemy.damage` menyimpan penerima saat evaluasi dan tetap mengikuti override. Gunakan `id<Int>` untuk reference fungsi generik dan `let root = sqrt` untuk builtin dengan tipe tetap. Lihat [contoh callback](../tests/cases/functions.rook).

## Closure

```rook
fn counter() -> fn() -> Int {
    var x = 0
    return fn() -> Int { x += 1; return x }
}
fn main() {
    let next = counter()
    print(next())
    print(next())
}
```

Lambda menggunakan parameter bertipe seperti fungsi biasa. Setiap pemanggilan `counter()` membuat penyimpanan baru. Semua closure yang menangkap `var` dari deklarasi yang sama berbagi perubahan. Parameter, `let`, dan indeks loop ditangkap per nilai, dengan aturan salin struct dan referensi kelas yang sama seperti argumen fungsi. Closure di dalam method bisa mengakses `this` dan anggota privat milik kelas itu. Lihat [uji cakupan dan GC](../tests/cases/closures.rook).

## Coroutine

```rook
coroutine fn countdown(seconds: Int) -> Int {
    var left = seconds
    while left > 0 {
        yield left
        left -= 1
    }
}

fn main() {
    let timer: Coroutine<Int> = countdown(3)
    while timer.resume() { print(timer.value()) }
}
```

Memanggil fungsi ini membuat handle. Setiap `resume()` melanjutkan eksekusi sampai `yield` berikutnya dan mengembalikan true. Saat badan selesai atau menemukan `return`, `resume()` mengembalikan false dan `done()` menjadi true. Nilai terakhir dapat dibaca lewat `value()` setelah yield pertama, termasuk setelah selesai. Gunakan `coroutine fn wait() { yield }` untuk jeda tanpa nilai, dengan tipe `Coroutine<Void>`. Dalam game, panggil `resume()` sekali per frame atau sesuai jadwal sendiri. Coroutine berjalan kooperatif pada thread pemanggil. Pemanggilan ulang saat masih berjalan menghasilkan error. Hanya badan coroutine sendiri yang bisa melakukan yield. Lihat [contoh loop, method dan closure](../tests/cases/coroutines.rook).

## Komputasi saat build

```rook
comptime fn triangular(n: Int) -> Int {
    var total = 0
    for i in 0..n { total += i + 1 }
    return total
}

const SCORE: Int = triangular(5)
const DEBUG = true

fn main() {
    let bonus = comptime(triangular(3))
    comptime if DEBUG { print(SCORE + bonus) }
}
```

`const` mendefinisikan nilai tingkat modul. Anotasi tipe opsional. `comptime(expr)` menghitung ekspresi yang hanya bergantung pada konstanta dan fungsi saat build. `comptime if` menyertakan satu cabang terpilih. Kedua cabang harus valid secara sintaks. Fungsi `comptime fn` dapat memakai loop dan memanggil fungsi compile-time lain. Hasil terbatas pada Int, Float hingga nilai berhingga, Bool, dan String. Compiler menghapus fungsi dan perhitungan ini dari program akhir.

Evaluasi berlangsung di CastleVM terpisah. Operasi skalar, konversi, matematika, `substring`, dan `assert` tersedia. Input, output, angka acak, akses platform, serta binding host tidak tersedia. Batas per kompilasi adalah satu juta instruksi dan 16 MiB alokasi teks kumulatif. Lihat [contoh dan penggunaan modul](../tests/cases/constants.rook).

## Macro ekspresi

```rook
macro fn twice(x) => x + x
macro fn trace(value) => print("${__FILE__}#${__LINE__} ${value}")
fn main() { trace(twice(21)) }
```

Compiler menyisipkan badan macro di tempat pemanggilan. Setiap argumen dievaluasi tepat sekali dari kiri ke kanan, lalu disimpan sebagai parameter lokal yang tidak bisa diubah. Nama bebas mengacu pada lingkup modul tempat definisi macro. Tipe parameter mengikuti argumen dan operasi di dalam macro diperiksa pada setiap pemakaian. `__FILE__` memberikan nama file dan `__LINE__` memberikan nomor baris pemanggil terluar. Macro dapat menyusun ekspresi lain, termasuk lambda. Ekspansi rekursif langsung atau tidak langsung di dalam ekspresi ditolak. Lihat [contoh](../tests/cases/macros.rook).
