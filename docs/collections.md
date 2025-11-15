# Nilai opsional dan koleksi

`core` dan `collections` adalah modul Rook dalam SDK. Penggunaan tipe di modul ini cukup dengan `import`. Compiler membuat spesialisasi yang diperlukan oleh pemanggil.

## Nilai opsional dan hasil operasi

```rook
import core
import collections as c

fn main() {
    let scores = [20, 13, 45]
    let hit = c.find(scores, fn(n: Int) -> Bool { return n > 30 })
    match hit {
        Some(score) => print("Skor ${score}")
        None => print("Belum ada skor")
    }
}
```

`core.Option<T>` mempunyai varian `Some(value)` dan `None`. Gunakan `core.valueOr(option, fallback)` untuk nilai pengganti yang sudah tersedia. Gunakan `core.orElse(option, fn() -> T { ... })` jika fallback perlu dihitung hanya saat kosong. `core.mapOption(option, transform)` mengubah nilai di dalam Some.

`core.Result<T, E>` membedakan keberhasilan `Ok(value)` dari kegagalan `Err(error)`. Contohnya `core.Result<Int, String>.Err("Level kosong")`. Fungsi `core.mapResult(result, transform)` menerapkan transformasi pada Ok dan mempertahankan Err.

## Operasi array

```rook
import collections as c

fn main() {
    let hp = [5, 0, 10, 0]
    let alive = c.filter(hp, fn(x: Int) -> Bool { return x > 0 })
    let healed = c.map(alive, fn(x: Int) -> Int { return x + 1 })
    let total = c.fold(healed, 0, fn(n: Int, x: Int) -> Int { return n + x })
    print(total)
}
```

`map` dan `filter` membuat array baru dengan urutan input. `fold` memproses item dari kiri ke kanan dengan nilai awal dari argumen kedua. `find` berhenti pada elemen pertama yang cocok dan mengembalikan Option.

## Antrean dan pasangan kunci-nilai

```rook
import core
import collections as c

fn main() {
    let queue = c.Queue<String>()
    queue.push("jump")
    queue.push("dash")
    let cost = c.Map<String, Int>()
    cost.set("jump", 2)
    cost.set("dash", 4)
    while queue.size() > 0 {
        let action = core.valueOr(queue.pop(), "")
        print("${action} ${core.valueOr(cost.get(action), 0)}")
    }
}
```

- `Queue<T>` memakai dua stack. `push` dan `pop` membutuhkan waktu konstan secara amortisasi. `peek` membaca tanpa menghapus. `pop` dan `peek` mengembalikan None pada antrean kosong.
- `Map<K, V>` membandingkan kunci dengan `==` dan mencari secara linear. Gunakan untuk sejumlah kecil nama aksi, inventaris, atau pengaturan. `set` memperbarui nilai kunci lama tanpa mengubah urutan. `get` mengembalikan Option. `contains` dan `remove` mengembalikan Bool. `keys` membuat array baru sesuai urutan penambahan kunci.
- Kedua koleksi memiliki `size()` dan `clear()`. Aturan penyalinan struct dan referensi kelas juga berlaku untuk koleksi.

Implementasi tersedia di [core.rook](../lib/core.rook) dan [collections.rook](../lib/collections.rook). Contoh yang dipakai untuk menguji ketiga jalur eksekusi ada di [library.rook](../tests/cases/library.rook).
