<p align="center">
  <img src="media/castrel.svg" alt="Logo Castrel Engine" width="96" height="96">
</p>

<h1 align="center">Castrel Engine</h1>

<p align="center">
  <img src="media/moonkeep.png" width="48%" alt="Layar judul Moonkeep">
  <img src="media/relay-play.png" width="48%" alt="Pemain mengumpulkan sel energi di Neon Relay">
</p>

Castrel Engine adalah mesin game 2D dan 3D untuk Rook. Modul [game](../lib/game.rook) menyediakan siklus permainan, pengelolaan scene, sprite, dan tilemap. Modul [three](../lib/three.rook) menambahkan mesh dan kamera orbit. Keduanya memakai renderer perangkat lunak yang sama di CastleVM dan executable native.

Buat proyek, jalankan tes bawaan, lalu buka jendela permainan.

```sh
rook new demo --game
rook test demo
rook run demo --watch
```

Tekan panah kiri atau kanan untuk menggerakkan kotak ungu. Ubah kecepatan di `demo/src/main.rook` dan simpan file untuk mencoba hot reload. Tekan Esc untuk keluar.

Untuk melihat contoh yang memadukan input, event, timer, dan coroutine, ikuti [alur satu ketukan di Neon Relay](relay.md).

## Siklus game

```rook
import game

class Level extends Scene {
    var elapsed: Float = 0

    override fn update(dt: Float) {
        this.elapsed += dt
    }

    override fn draw() {
        clear(0x171633)
        circle(160 + sin(this.elapsed) * 80, 90, 12, 0xfee08c)
    }
}

class Demo extends App {
    override fn init() {
        this.setScene(Level())
    }
}

fn main() {
    run(Demo(), 320, 180, "Demo", 3)
}
```

`run(app, width, height, title, scale)` membuka window dengan resolusi logis dan skala integer. Setelah `init()`, setiap frame menjalankan `update(delta())`, mereset kamera, memanggil `draw()`, lalu `present()`. Escape keluar dari loop. `shutdown()` dipanggil setelah loop berhenti.

`App.setScene(next)` memanggil `leave()` pada scene sebelumnya dan `enter()` pada scene baru. Implementasi default `App.update` dan `App.draw` meneruskan panggilan ke scene aktif. Untuk game satu layar cukup override kedua method itu langsung di `App`.

Semua fungsi platform memerlukan window. Muat aset di `init()`, di `enter()`, atau di objek yang dibuat sesudah window dibuka. Argumen `Demo()` dievaluasi sebelum `run` sehingga default field pada objek app belum bisa memanggil `texture` atau `sound`.

Untuk membuat loop sendiri, gunakan `window(w, h, title, scale)`, `while running() { ... }`, dan `present()`. `quit()` membuat `running()` bernilai false. Hanya satu window per eksekusi. Resolusi tiap sisi 1–4096, skala 1–16, dan hasil skala maksimal 8192 piksel tiap sisi.

## Waktu dan input

- `delta()` bernilai 1/60 detik simulasi per frame. `frame()` dimulai dari 0. Mode window menargetkan 60 frame per detik. Bila pemrosesan terlalu lambat, simulasi dapat tertinggal dari waktu nyata.
- `down("left")` bernilai true selama tombol ditahan. `pressed("space")` hanya true pada frame awal penekanan. Nama tombol mengikuti SDL, misalnya `"a"`, `"enter"`, `"escape"`, `"up"`. Huruf besar dan kecil dianggap sama.
- `mouseX()` dan `mouseY()` mengembalikan koordinat logis layar. Gunakan `down("mouse1")` untuk tombol kiri atau `pressed("mouse3")` untuk tombol kanan.
- `--headless` meniadakan window fisik, keluaran suara, dan penundaan antarframe. Secara default game berhenti setelah satu frame. `--frames N` membatasi jumlah panggilan `present()` yang membuat `running()` tetap true. Untuk kode yang tidak memeriksa `running()`, gunakan juga `--limit N`.

Replay `--input FILE` menggantikan input tombol interaktif. Setiap baris memberi nomor frame dan seluruh tombol yang sedang ditekan. Status bertahan sampai baris perubahan berikutnya. Baris berisi nomor saja melepas semua tombol. Komentar dimulai dengan `#`.

```text
0 right
25 right space
26 right
70
```

`--screenshot FILE.png` menulis canvas logis saat program berakhir. Lihat [replay Moonkeep](../examples/moonkeep/perfect.input) dan [tes integrasi](../tests/integration.py) untuk membandingkan VM dan native.

## Menggambar

Titik (0, 0) berada di kiri atas. X bertambah ke kanan dan Y ke bawah. Warna primitif memakai integer RGB `0xRRGGBB`. Koordinat pecahan dibulatkan saat menggambar.

| Panggilan | Efek |
|---|---|
| `clear(rgb)` | Mengisi seluruh canvas dan mereset depth buffer |
| `camera(x, y)` | Menggeser semua gambar 2D sebesar (-x, -y) |
| `pixel(x, y, rgb)` | Titik satu piksel |
| `line(x1, y1, x2, y2, rgb)` | Garis tipis |
| `rect(x, y, w, h, rgb)` | Persegi panjang terisi |
| `circle(x, y, r, rgb)` | Lingkaran terisi |
| `text(label, x, y, rgb, scale)` | Font bitmap 5×7, huruf kapital, angka, dan tanda baca dasar |
| `texture(path)` | Membaca PNG RGBA dan mengembalikan handle `Int` |
| `blit(id, sx, sy, w, h, x, y, scale, flip)` | Memotong persegi panjang sumber lalu menggambar sprite, opsional dibalik horizontal |

`Vec2` memiliki `add`, `scale`, `unit`, dan `length`. `Camera.follow(target, view, world)` menerima tiga `Vec2` untuk posisi target, ukuran layar, dan ukuran dunia. Panggil `apply()` sebelum gambar dunia, lalu `reset()` sebelum HUD.

## Sprite dan collision

```rook
import game

fn main() {
    window(128, 128, "Sprite", 3)
    let hero = Sprite(texture("sprites.png"), 24, 24, 52, 52)
    hero.animate(0, 4, 10)
    while running() {
        clear(0x171633)
        hero.flipped = down("left")
        hero.update(delta())
        hero.draw()
        present()
    }
}
```

Contoh ini menggunakan atlas Moonkeep. Jalankan dari root repo dengan `rook run sprite.rook --assets examples/moonkeep/assets`.

Frame animasi berjajar horizontal pada baris atlas berbasis nol. `animate(row, count, fps)` mereset waktu animasi. Cukup panggil sekali saat berubah animasi. `bounds()` menghasilkan `Box(x, y, w, h)` termasuk skala sprite. `box.contains(x, y)` dan `box.overlaps(other)` menggunakan sisi kanan serta bawah eksklusif. Dua kotak yang hanya bersentuhan tidak dianggap bertabrakan.

`TileMap(cols, rows, size, cells, image, atlasCols)` membaca array `[Int]` sepanjang cols × rows dalam urutan per baris. Angka 0 menandai sel kosong. ID positif mulai dari 1 dan menandai tile solid. `at(col, row)` mengembalikan 0 di luar peta. `solid(x, y)` memakai koordinat dunia. `collides(box)` menguji tile yang beririsan dan `draw(view)` hanya menggambar bagian di dalam kotak pandang. Pemisahan gerak X dan Y ada di [Courtyard.move](../examples/moonkeep/src/level.rook).

## Aset dan audio

Path aset relatif ke folder `assets/` milik proyek. Untuk satu file tanpa manifest, folder ini ada di samping source. Executable dan `.rbc` mencari `assets/` di sebelahnya, lalu satu tingkat ke atas bila berada di `out/`. Ubah dengan `--assets DIR`. PNG dan WAV dimuat sekali per path serta dipertahankan sampai runtime selesai.

`tone(frequencyHz, seconds)` memainkan sinyal sinus pendek. Frekuensi 10–20000 Hz dan durasi lebih dari 0 hingga 10 detik. `sound("chime.wav")` memuat klip WAV. `play(handle, volume)` memainkannya dengan volume 0–1. Mixer mendukung 16 suara bersamaan. Jika perangkat audio tidak tersedia, game tetap berjalan dalam keadaan senyap.

Aset Moonkeep sudah tersedia di repo. Untuk membuat ulang ke folder terpisah dari root repo gunakan perintah berikut.

```sh
cmake --build build --target moonkeep_art
build/moonkeep_art build/art-check
diff -qr examples/moonkeep/assets build/art-check
```

## 3D

`import three` menambahkan `Vec3`, `Face3D`, `Mesh3D`, dan `OrbitCamera`. Kamera melihat ke arah +Z dalam ruang kamera, sumbu Y mengarah ke atas. `mesh.block(x, y, z, w, h, depth, rgb)` menambahkan balok dengan pusat (x, y, z). Buat mesh satu kali. Di setiap `draw`, panggil `clear`, lalu `camera3d.draw(mesh)`.

Untuk geometri sendiri, isi `mesh.vertices` dengan `Vec3` dan `mesh.faces` dengan `Face3D(a, b, c, rgb)` menggunakan indeks titik dari nol. `quad` menyusun dua segitiga. Fungsi dasar `triangle3D` menerima tiga tripel XYZ di ruang kamera, panjang fokus dalam piksel, dan warna. Rasterizer software memotong pada z = 0,05 dan membandingkan kedalaman terbalik per piksel. Kedua sisi segitiga terlihat. Material memakai warna datar. Lihat [Citadel](../examples/citadel.rook).

## Event bertipe

```rook
import game.events as events

fn main() {
    let score = events.Signal<Int>()
    var total = 0
    let id = score.connect(fn(points: Int) { total += points })
    score.once(fn(points: Int) { print("Pertama ${points}") })
    score.emit(3)
    score.emit(5)
    score.disconnect(id)
    print(total)
}
```

`connect` dan `once` mengembalikan ID milik signal tersebut. Listener dipanggil sesuai urutan pendaftaran. `once` dilepas sebelum callback dipanggil, termasuk bila callback memicu event lain. `disconnect(id)` langsung menonaktifkan listener dan mengembalikan true bila ID masih aktif. `clear()` melepas semuanya. Listener yang ditambahkan saat pemrosesan baru aktif pada `emit` berikutnya. Lihat [implementasi](../lib/game/events.rook).

## Timer dan coroutine per frame

```rook
import game.tasks as tasks

fn main() {
    let jobs = tasks.Scheduler()
    let beat = jobs.every(30, fn() { print("tick") })
    jobs.after(100, beat.cancel)
    for i in 0..120 { jobs.update() }
}
```

Panggil `jobs.update()` di dalam `update(dt)` untuk memajukan jadwal satu tick. Gunakan `start(job)` untuk `Coroutine<Void>` buatan sendiri. `after(n, callback)` menjalankan callback sekali pada tick ke-n, sedangkan `every(n, callback)` mengulang setiap n tick. Keduanya menerima n minimal 1. Simpan hasilnya untuk memeriksa `active()` atau memanggil `cancel()`. `clear()` membatalkan seluruh tugas. Tugas yang ditambahkan saat update mulai berjalan pada update berikutnya. Untuk jeda game, lewatkan pemanggilan update. Lihat [implementasi](../lib/game/tasks.rook).
