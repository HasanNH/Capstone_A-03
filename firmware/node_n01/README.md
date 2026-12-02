# a03fw_A · Firmware node A-03 varian A

Varian A: PCA9548A + ADS1115. 4 SHT31 lewat mux di GPIO4/5, 2 MQ135 di ADS1115, pemantau +5VD/+5VA, grille di kanal mux 4 sampai 7.

Versi firmware 1.0.5, target ESP-IDF v6.1, ESP32-S3 SuperMini (flash 4 MB).

**Status:** firmware v1.0.5 (v1.0.4 + R0, R1, R2, F7, F1, F9, lihat `docs/PERUBAHAN.md`). Dikompilasi dengan ESP-IDF v6.1 untuk A dan B tanpa warning, logika diuji di host (`tools/uji_host/jalankan.sh`). **v1.0.5 belum diuji di hardware.** Sebelum dipasang di Mode 3, kabari tim BEMS: field perintah di luar kontrak sekarang ditolak (`docs/KONTRAK_MQTT_v2.md` rev f). Kalau build di laptop gagal, laporkan beserta log-nya.

**Naik dari versi lama:** tabel partisi berubah (coredump). Hapus `sdkconfig` lama, `idf.py fullclean`, lalu flash dengan `-a` (panduan bagian 4).

## Mulai cepat

1. Baca `docs/PANDUAN_A.md` bagian 1 (persiapan dan cek daya S1 sebelum flash).
2. Salin isi `sd_template/` ke akar kartu microSD (FAT32). Isi `CONFIG.TXT`, ganti semua nilai yang mengandung `ISI-`.
3. Build dan flash (adaptor dicabut, hanya USB):
   ```
   cd a03fw_A
   idf.py set-target esp32s3
   idf.py build
   idf.py -p PORT flash -a monitor
   ```
   Build pertama butuh internet untuk mengunduh `espressif/mqtt`, `espressif/cjson`, `espressif/led_strip`.
4. Ikuti urutan langkah lewat `run=` di CONFIG.TXT:

| Langkah | `run=` | Isi |
|---|---|---|
| 0 Cek board | `selftest` | Semua hardware dan jaringan diperiksa otomatis, ringkasan PASS/WARN/FAIL |
| P2 Co-location | `coloc` | Selisih antar SHT31 sebelum dipasang |
| 1 Mode 1 Logger | `logger` | Pencatatan ke SD tanpa broker |
| 2 Mode 2 Data + Upload | `node` | Mode 1 + kirim ke EMQX |
| P1 Rekam IR | `ircap` | Rekam kode remote AC |
| P4 Arahkan servo | `aim` | Tetapkan `acN_aim_us` |
| P3 Grille | `grille` | Tetapkan ambang verifikasi AC |
| 3 Mode 3 Full | `full` | Mode 2 + perintah AC lewat MQTT |
| Uji MQ | `mqtest` | Uji heater MQ135 sekali jalan: ON, OFF, ON lagi, data tiap detik ke `/SYS/MQTEST.CSV` |
| Uji diagnostik | `diag` | Uji pilihan (`diag_steps`): bootloop, mqoff, adcnoise, servooff, ir, ports, eapreason, brownout. Lihat `docs/PANDUAN_DIAG.md` |

Deteksi error berkode (`E-AREA-NAMA`) selalu aktif di semua mode: konsol, `EVENTS.LOG`, status MQTT, dan pola LED. Arti tiap kode: `docs/KODE_ERROR.md`.

## Isi folder

```
CMakeLists.txt, sdkconfig.defaults, partitions.csv
main/app_main.c          urutan boot dan pemilihan run=
main/core/               logika bersama (identik di a03fw_A dan a03fw_B)
main/board/              peta pin dan driver khusus varian A
main/idf_component.yml   komponen dari ESP Component Registry
tools/                   skrip Python analisis dan uji (lihat docstring tiap file)
docs/                    panduan, spesifikasi, katalog kode error, kontrak MQTT, lampiran uji
sd_template/             isi awal kartu SD
```

## Yang perlu dicek di build dan uji pertama

- `idf.py build` di laptop dengan ESP-IDF v6.1. Sudah dikompilasi di lingkungan pemeriksa (tanpa warning), tetapi versi komponen dari registry di laptop bisa berbeda.
- Angka desimal di konsol dan CSV tampil benar (printf float picolibc).
- Kanal RMT: IR TX, IR RX, dan LED WS2812 memakai RMT bersamaan. Kalau `irraw_init` atau LED gagal, lihat log.
- Carrier IR 38 kHz adalah ASUMSI (TSOP tidak bisa mengukurnya). Kalau AC tidak merespons di P1, ubah `carrier=` di file kode IR.
- Semua ambang bertanda ASUMSI di dokumen (`verify_delta_c`, `verify_window_s`, `mq_samples`, NOISY 20 mV, kriteria L1, dan yang baru di v1.0.4: histeresis `E-WIFI-WEAK`, restart MQTT macet 60 menit, cek MQ OFF 10 s) harus ditetapkan dari data.
- Baris konsol `stack sisa min:` tiap menit: catat nilai terkecil tiap task setelah run panjang, sebagai dasar ukuran stack.

## Masih dibutuhkan sebelum deploy

- Sertifikat CA server RADIUS UGM-Secure (`sd_template/CERT/README.TXT`).
- Persetujuan tim ML untuk suhu grille sebagai fitur status AC (spesifikasi 10.1).
- Kesepakatan kontrak MQTT dengan tim BEMS (`docs/KONTRAK_MQTT_v2.md`).
- Denah (posisi AC, node, panjang kabel grille), model remote tiap AC, casing, hasil ukur tegangan heater V1 sampai V4.
