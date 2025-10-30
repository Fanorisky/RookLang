# Fitur bahasa lanjutan

## Interpolasi string

Gunakan `"HP ${hp} / ${maxHP}"`. Setiap ekspresi dievaluasi sekali dari kiri ke kanan lalu dikonversi dengan `str`. Tulis `\${hp}` untuk menampilkan teks literal. String bersarang dan pemanggilan fungsi dapat dipakai di dalam kurung kurawal.

## Akses anggota

Field dan method tanpa modifier bersifat `public`. Gunakan `private` untuk membatasi akses ke kelas pemilik atau `protected` untuk menyertakan turunannya. Modifier mendahului `override`. Override tidak boleh mempersempit akses. Constructor otomatis juga memeriksa akses saat pemanggil memberikan nilai field secara eksplisit.
