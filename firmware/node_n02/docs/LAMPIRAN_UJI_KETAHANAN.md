# Lampiran · Uji Ketahanan (opsional)

Berlaku untuk varian A dan B. Versi dokumen: 1.4 (27 Oktober 2026). Sesuai firmware v1.0.5 (U3: kriteria adaptor lepas mengikuti F7). Versi 1.3: U5 varian Mode 2 dan U5b.

## Kenapa lampiran ini ada

Langkah 0 sampai 3 membuktikan dua hal: firmware **mengenali** masalah (lewat kode error), dan jalur normalnya bekerja. Perilaku **pemulihan** baru terbukti kalau gangguannya benar-benar terjadi sekali.

Uji di bawah ini tidak masuk alur utama, dan tidak wajib dijalankan. **Konsekuensinya:** selama sebuah uji belum dijalankan, perilaku yang diujinya ditulis di laporan sebagai **"dirancang, belum diuji"**, bukan "terbukti".

Contoh kalimat untuk laporan kalau belum diuji:

> Firmware dirancang untuk mengirim ulang data yang tertunda setelah koneksi pulih, dengan pointer kirim yang hanya maju setelah PUBACK. Perilaku ini belum diuji dengan pemutusan koneksi yang disengaja.

## Ringkasan

| Uji | Membuktikan | Durasi | Alat |
|---|---|---|---|
| U1 Daya putus saat menulis | Data di SD tidak rusak selain satu baris terakhir | ~30 menit | Node, kartu SD, laptop |
| U2 Wi-Fi putus | Data selama putus terkirim lengkap setelah pulih | ~1 jam | Hotspot HP, `mqtt_logger.py` |
| U3 Adaptor dicabut | Node tetap jalan dari baterai, kejadian tercatat | ~30 menit | Adaptor, baterai terisi |
| U4 Backend mati | Database tidak bolong walaupun backend sempat mati | ~1 jam | Akses ke backend |
| U5 Kartu SD dicabut saat berjalan | Record selama kartu dicabut tidak hilang dan node lanjut tanpa RST | ~20 menit | Node, laptop |

Semua uji dijalankan di Mode 2 (`run=node`), kecuali U1 yang cukup di Mode 1.

---

## U1 · Daya putus saat menulis

- **Persiapan:** Mode 1, **baterai dilepas** (kalau baterai terpasang, UPS membuat node tetap hidup dan uji ini tidak bermakna). Set `interval_s=10` supaya penulisan lebih sering.
- **Cara:** cabut adaptor di saat acak, tunggu 5 s, pasang lagi. Ulangi 20 kali dengan jeda acak 20 sampai 90 s.
- **Data:** folder `/DATA` dan `EVENTS.LOG`, diperiksa dengan `cek_data.py`.
- **Lulus:**
  - setiap kejadian menghasilkan paling banyak 1 baris gagal CRC,
  - `E-SD-TAIL-REPAIRED` tercatat setiap kali ada baris terpotong,
  - tidak ada celah `seq` di dalam satu boot,
  - kartu tetap bisa di-mount setelah 20 kali.

## U2 · Wi-Fi putus

- **Persiapan:** UGM-Secure tidak bisa dimatikan, jadi uji ini memakai hotspot HP sebagai **satu-satunya** profil: sementara isi `wifi1_auth=psk`, `wifi1_ssid=<hotspot>`, kosongkan `wifi2_ssid`. Mode 2 berjalan normal minimal 10 menit, dan `mqtt_logger.py` merekam di laptop yang tersambung ke jaringan lain (misalnya UGM-Secure).
- **Cara:** matikan hotspot selama 30 menit, lalu nyalakan lagi. Tunggu sampai `backlog_s` di status kembali 0.
- **Data:** `rx.jsonl` dari `mqtt_logger.py`, `/DATA` dari kartu SD.
- **Lulus:**
  - `cek_sd_vs_mqtt.py` menunjukkan 100% record SD selama 30 menit itu diterima,
  - record selama putus bertanda `tx = replay`,
  - selama node menyusul tunggakan, record baru tetap datang tiap `interval_s` dengan `tx = live` (jalur live), dan tidak dikirim dua kali saat kirim ulang mencapainya,
  - urutan `seq` utuh,
  - kode `E-WIFI-*` atau `E-MQTT-*` tercatat muncul lalu hilang di EVENTS.LOG.

## U3 · Adaptor dicabut

- **Persiapan:** Mode 2, baterai terpasang dan terisi.
- **Cara:** cabut adaptor selama 10 menit, lalu pasang lagi.
- **Lulus:**
  - node tidak reset (`boot` tidak berubah),
  - data tetap tercatat setiap slot tanpa celah,
  - `E-PWR-ADAPTER-LOST` muncul lalu hilang (hanya varian A dengan `vmon=1` dan pembagi terpasang, lihat catatan),
  - record selama adaptor lepas bertanda `rf` ADAPTER_LOST (sama, hanya A dengan `vmon`), dan data MQ-nya bertanda `q = 7`,
  - setelah adaptor kembali, `heat_s` mulai dari 0.
- **Catatan v1.0.5 (F7):** adaptor tidak lagi ditebak dari MQ. Di varian B, dan di A tanpa `vmon`, `E-PWR-ADAPTER-LOST` dan `rf` 0x40 **tidak** muncul; yang terlihat hanya `E-MQ-NOPWR` dan `q = 7` setelah sekitar 60 s (kalau modul MQ ikut mati saat adaptor dicabut). Kriteria lulus untuk kasus itu: dua butir ADAPTER_LOST di atas dilewati.

## U4 · Backend mati

- **Persiapan:** Mode 2, backend berjalan dengan sesi persisten (clean session = false, client ID tetap).
- **Cara:** hentikan proses backend selama 30 menit, lalu jalankan lagi dengan client ID yang sama.
- **Lulus:** database memuat semua record selama 30 menit itu, tanpa celah `seq`.
- **Kalau gagal** (antrean sesi di EMQX tidak cukup atau tidak didukung): celah diisi lewat rekonsiliasi dari SD (`cek_sd_vs_mqtt.py` menunjukkan record yang hilang). Catat hasil ini, karena menentukan seberapa lama backend boleh mati tanpa kehilangan data.

## U5 · Kartu SD dicabut saat berjalan

- **Persiapan:** Mode 1 (`run=logger`, tanpa MQTT, supaya record hanya bisa selamat lewat antrean RAM), `interval_s=30`.
- **Cara:** tahan BOOT 3 detik sampai LED biru, cabut kartu, tunggu 10 menit, pasang lagi. **Jangan tekan RST.** Ulangi 3 kali.
- **Data:** `/DATA` dan `EVENTS.LOG`, diperiksa dengan `cek_data.py`.
- **Lulus:**
  - LED biru padam sendiri dalam ±5 detik setelah kartu dipasang,
  - `EVENTS.LOG` memuat `SD_BACK` dan `RAMQ_FLUSH` untuk setiap kali cabut,
  - tidak ada celah `seq` (record selama kartu dicabut ada di file, bertanda `rf` 0x02),
  - tidak ada `E-SD-RAMQ-DROP` (10 menit < kapasitas 32 menit).
- **Varian Mode 2 (wajib juga dijalankan):** ulangi dengan `run=node`, MQTT tersambung, dan `mqtt_logger.py --persistent` merekam. Lulus tambahan: `cek_sd_vs_mqtt.py` tidak melaporkan "Diterima tapi tidak ada di SD" dan tidak ada celah `seq` di SD. Versi Mode 1 tidak bisa menangkap cacat A1 (Net menghapus record antrean RAM sebelum ditulis ke SD). Dengan firmware v1.0.3 varian ini **diperkirakan gagal**. A1 diperbaiki di v1.0.4, jadi varian ini adalah bukti perbaikannya. Lulus tambahan v1.0.4:
  - record `rf` 0x02 ada di SD **dan** di `rx.jsonl`,
  - tidak ada `RAMQ_DROP_SENT` atau `REC_LOST` (10 menit < kapasitas),
  - duplikat di `rx.jsonl` untuk record `rf` 0x02 paling banyak sedikit (record yang terkirim dari antrean RAM dilewati saat kirim ulang dari SD, kecuali node reset di antaranya),
  - `EVENTS.LOG` memuat event selama kartu dicabut (misalnya kode Wi-Fi atau MQTT kalau sengaja diputus), karena baris event ditahan di RAM sampai kartu kembali.

### U5b · Kartu dicabut lebih lama dari kapasitas antrean RAM (v1.0.4, opsional)

- **Tujuan:** membuktikan pembedaan `RAMQ_DROP_SENT` (sudah di broker) dan `REC_LOST` (hilang).
- **Persiapan:** `run=node`, `interval_s=10` (kapasitas 64 record = sekitar 11 menit), `mqtt_logger.py --persistent` merekam.
- **Cara:** aman cabut SD selama 15 menit dengan MQTT tetap tersambung, pasang lagi. Ulangi sekali dengan MQTT diputus (matikan hotspot) selama kartu dicabut.
- **Lulus:**
  - MQTT tersambung: muncul `RAMQ_DROP_SENT` (WARN), **tidak** ada `REC_LOST`, semua record ada di `rx.jsonl`, dan `cek_sd_vs_mqtt.py` melaporkan record "diterima tapi tidak ada di SD" sebanyak jumlah `RAMQ_DROP_SENT`,
  - MQTT putus: muncul `REC_LOST` dan `E-SD-RAMQ-DROP`, jumlahnya sama dengan celah `seq` di SD dan di penerima.
