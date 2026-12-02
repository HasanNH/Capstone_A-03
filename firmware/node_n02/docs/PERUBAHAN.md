# Catatan perubahan firmware node A-03

## v1.0.5 (27 Oktober 2026): R0, R1, R2, F7, F1, F9

Basis: v1.0.4 (zip 27 Oktober 14.44). Daftar kerja dari `HANDOVER_FIRMWARE_2026-10-27.md` bagian 6. **Nama topik, `contract.h`, struktur payload `data`/`status`/`meta` (`sv=2`), format CSV, CRC per baris, FILES.TXT, logika PTR, kunci dedup data, aturan hash `cfg`, peta pin, `partitions.csv`, `sdkconfig.defaults`, nama kunci NVS, susunan kartu SD, dan `irraw_send` tidak diubah.** `cfg` sama dengan v1.0.4 untuk CONFIG.TXT yang sama. F2 (LED tetap tanpa servo) **dibatalkan** (keputusan 27 Oktober 16.06: node U wajib memakai servo).

Yang **harus** dikabarkan ke tim BEMS sebelum v1.0.5 dipasang di Mode 3: perintah dengan field di luar `id`, `ts`, `power`, `mode`, `setpoint_c`, `expect` sekarang ditolak (R0). Termasuk metadata seperti `source`. Rincian di `KONTRAK_MQTT_v2.md` rev (f).

Status:
- **Build:** ESP-IDF v6.1, toolchain esp-15.2.0_20251204, varian A dan B, dari `sdkconfig` baru, **0 warning** (komponen `main` dikompilasi dengan `-Werror`). Ukuran aplikasi A 0x13a6a0, B 0x13c7c0 byte (59 % partisi 3 MB kosong). Komponen: `mqtt` 1.1.0, `cjson` 1.7.19~2, `led_strip` 3.1.1. Catatan: registry komponen Espressif tidak bisa dijangkau dari lingkungan build saya, jadi ketiganya diambil dari repositori GitHub resminya pada versi yang sama dengan yang dipilih `idf_component.yml`. Di laptop, build pertama tetap mengunduh dari registry.
- **`main/core/` identik** di A dan B (`diff -r` tanpa beda).
- **Uji host** (`tools/uji_host/jalankan.sh`, gcc, cJSON asli, FreeRTOS/NVS/RMT diganti stub): R0 + R1 39 dari 39 lulus, R2 21 dari 21, F7 A dan B lulus, F1 10 dari 10. Pembanding `irraw.c` v1.0.4 di simulasi yang sama: Daikin tertangkap **275** durasi, persis angka tangkapan HP. Keluaran lengkap: `tools/uji_host/HASIL_UJI_HOST_v1.0.5.txt`.
- **Belum diuji di hardware.** Stub di host tidak membuktikan perilaku FreeRTOS, esp-mqtt, RMT, FatFs, NVS, maupun waktu nyata. Cara menguji di hardware ada di akhir bagian ini.

### Firmware

| Kode | File | Perubahan |
|---|---|---|
| R0 | `core/actuate.c` | Setelah `id` lolos, setiap field perintah dicek. Field di luar enam field kontrak dijawab `rejected` `unsupported_field` dengan `"field":"<nama>"`: nama pertama yang tidak dikenal, paling banyak 24 karakter, byte di luar ASCII cetak diganti `?` supaya JSON `ack` tetap UTF-8 sah, lalu di-escape. IR tidak dipancarkan. Urutan: `bad_format`/`bad_id` → `unsupported_field` → `bad_format` isi field → `duplicate` → seterusnya sama. `id` itu tercatat di tabel dedup seperti penolakan lain |
| R1 | `core/actuate.c`, `core/mqtt_link.c/.h`, `core/supervisor.c` | Antrean perintah 4 → 8 (`ACT_QUEUE_LEN`, 8 × 496 byte heap, naik sekitar 2 KB). Kalau tetap penuh, `on_cmd` (task `mqtt_task` milik esp-mqtt) mengambil `id` dengan cJSON (kosong kalau tidak sah), mencari AC dari topik, dan menerbitkan `rejected` `queue_full` lewat fungsi baru `mqtt_link_enqueue()` = `esp_mqtt_client_enqueue(..., store=true)`. FAKTA dari sumber esp-mqtt 1.1.0 (`mqtt_client.c` 1982, 2706-2750; `mqtt_client.h` 595-617): handler event berjalan di task mqtt yang memegang kunci API rekursif, dan enqueue hanya membentuk pesan di outbox, jadi tidak menahan task mqtt menunggu jaringan. JSON `ack` dibentuk fungsi yang sama dengan `ack` lain (`build_ack`). `queue_full` **tidak** dicatat di tabel dedup (perintah belum diproses, dan tabel itu milik task `actuate`). Baris `stack sisa min:` sekarang ikut menampilkan `mqtt=` |
| R2 | `core/secret.c`, `secret.h`, `health_codes.h` | Dua tahap. Tahap 1: seluruh file (maks 4096 byte) dibaca ke RAM dan **semua** baris divalidasi ke larik sementara: kunci dikenal dan tidak ganda, ada `=`, panjang nilai (Wi-Fi 8 sampai 63, `eap_pass` ≤ 63, `mqtt_pass` ≤ 95), file tanpa byte NUL. Satu yang salah: tidak ada yang ditulis, `E-CFG-SECRET` menyebut nomor baris dan alasan, file dibiarkan. Tahap 2: tulis NVS, baca balik, timpa nol, `remove()`. `remove()` gagal: kode baru `E-CFG-SECRET-NODEL` (WARN) dengan errno dan keterangan apakah isi sempat ditimpa. Buffer file dan larik dihapus dari RAM (tulis lewat pointer `volatile`). Nilai kosong tetap berarti hapus kunci. Nama kunci di pesan error hanya dicetak kalau berupa identifier, jadi password yang salah ketik di posisi kunci tidak ikut tercatat |
| F7 | `board/board_io.c` (A dan B), `board/board_selftest.c` (B), `core/sampler.c`, `core/board_api.h`, `health_codes.h` | `board_adapter_present()`: A memakai +5VA hanya kalau `vmon=1` dan pembagi terdeteksi; selain itu (dan selalu di B) mengembalikan `true` dan mencatat sekali per boot event `E-PWR-ADAPTER-UNKNOWN` (WARN, lewat `health_note`, bukan kode aktif). Bendera MQ tanpa tegangan (`q = 7`, `rf` 0x10, `E-MQ-NOPWR`) tetap untuk kualitas data, tetapi tidak lagi mengatur servo, tidak lagi menaikkan `E-PWR-ADAPTER-LOST`, dan tidak lagi memasang `rf` 0x40. `board_note_mq_nopwr()` dibiarkan sebagai fungsi kosong supaya API tidak berubah. Di Langkah 0 varian B, `E-PWR-ADAPTER-LOST` "tebakan dari MQ" juga dihapus (aturan yang sama) |
| F1 | `core/irraw.c/.h`, `core/run_ircap.c`, `core/config.c/.h` | Lihat "Temuan F1" di bawah. `irraw_capture_ex()` baru dengan jendela gabung dan rincian per frame; `irraw_capture()` tetap ada sebagai pembungkus dengan nilai default. Saat jendela habis (dan saat timeout awal), pin RX dipantau paling lama 25 ms: kalau sinyal masih masuk, frame itu ditunggu sampai selesai, maks `IR_FRAME_MAX_MS` 1000 ms. P1 mencetak status DMA RX dan tabel per frame (durasi, simbol RMT, panjang, jeda, ditunggu, buffer RX penuh, alasan selesai). Kunci CONFIG baru `ir_merge_ms` (50 sampai 2000, default 150), tidak masuk hash. Teks P1 "TSOP" diganti "penerima IR" (yang terpasang VS1838A) |
| F9 | `core/sampler.c`, `core/mqtt_link.c` | (1) Detail `E-PWR-ADAPTER-LOST` sekarang `+5VA < 4000 mV dari vmon (siklus ini ... mV)`; teks `+5VA < 4,0 V` saat `vmon=0` tidak mungkin lagi muncul karena kode itu hanya dari `vmon`. (2) `heat_s` kembali 0 saat `E-MQ-NOPWR`: **tidak diubah**, karena sesuai flowchart rev3 cabang D2/E1 dan kontrak 4.1 (`heat_s` = lama heater menyala **tanpa putus**). Firmware tidak bisa membedakan modul tanpa tegangan dari kanal kosong, jadi detail `E-MQ-NOPWR` sekarang menyebut kedua kemungkinan dan bahwa `heat_s` diulang dari 0. (3) Error transport MQTT (DNS, TCP, TLS) diabaikan selama `wifi_connected()` belum benar, jadi `E-MQTT-DNS` FAIL palsu 0,1 s setelah boot hilang. Langkah 0 memulai MQTT setelah Wi-Fi tersambung, jadi diagnosisnya tidak terpengaruh |
| | `core/a03.h` | `A03_FW_VERSION` 1.0.5 |

### Temuan F1: penyebab Daikin berhenti di 275 durasi

FAKTA dari kode v1.0.4 (`irraw.c` 177-178): setelah satu frame selesai (sunyi 20 ms), penerima dipasang ulang lalu menunggu **event frame berikut selesai** paling lama 150 ms. Event itu baru datang setelah frame berikut habis ditambah sunyi 20 ms. Jadi yang dibatasi 150 ms adalah jeda + panjang frame berikut, bukan jedanya saja.

PERHITUNGAN waktu: penerima dipasang ulang saat event frame sebelumnya, yaitu 20 ms setelah mark terakhirnya. Frame berikut mulai (jeda − 20) ms kemudian, dan event-nya datang panjang + 20 ms setelah itu. Jadi event frame berikut tiba **jeda + panjang** setelah pemasangan ulang.

PERHITUNGAN dari `IRCMD/DAIKIN/COOL_25.TXT` di kartu (jeda dihitung dari akhir frame sebelumnya):

| Frame | Durasi | Panjang | Jeda | Event tiba setelah pemasangan ulang |
|---|---|---|---|---|
| pembuka | 11 | 4,8 ms | | |
| bagian 1 | 131 | 79,1 ms | 25,2 ms | 25,2 + 79,1 = 104,3 ms, masuk |
| bagian 2 | 131 | 74,9 ms | 35,6 ms | 35,6 + 74,9 = 110,5 ms, masuk |
| bagian 3 | 307 | 162,5 ms | 35,6 ms | 35,6 + 162,5 = **198,1 ms > 150 ms**, terbuang |

Durasi tersimpan 11 + 1 + 131 + 1 + 131 = **275**, sama persis dengan 7 dari 8 tangkapan HP. File DAIKINLIB (jeda 29,4 ms) juga 275. Simulasi host dengan `irraw.c` v1.0.4 menghasilkan 275 untuk keduanya, v1.0.5 menghasilkan 583 identik dengan file. Panasonic AC 32 bit (1 frame, 271 durasi, 403 ms) tidak terpengaruh.

Akibatnya hipotesis (a) HP, (b) AGC VS1838A, dan (c) pemasangan ulang terlambat di handover 6.6 tidak diperlukan untuk menjelaskan 7 tangkapan itu. Uji node U ke node S dengan v1.0.4 juga akan berhenti di 275, jadi hasil itu tidak bisa dipakai untuk menggugurkan (c). Yang masih BELUM DIKETAHUI: kenapa satu dari delapan tangkapan HP berhasil. Perbaikan perilaku (bukan hanya instrumen) disetujui pengguna 27 Oktober.

### Temuan lain yang ikut diperbaiki (dilaporkan, dalam lingkup butir yang sama)

| Temuan | Butir | Dampak sebelum v1.0.5 |
|---|---|---|
| `secret.c` membaca per baris dengan `fgets` 160 byte. Baris (termasuk komentar) yang lebih panjang terpecah, dan potongannya diperlakukan sebagai baris baru | R2 | Satu komentar panjang cukup untuk memicu `E-CFG-SECRET`, file tidak dihapus, kunci lain tetap diimpor tiap boot |
| `eap_pass` > 63 dan `mqtt_pass` > 95 karakter tetap ditulis ke NVS, tetapi `secret_get` gagal membacanya ke buffer CONFIG | R2 | Password menjadi kosong diam-diam |
| File UTF-16 dari Notepad: baris pertama terbaca `\xFF\xFE#`, tanpa `=` | R2 | `E-CFG-SECRET` "format", file tetap, diimpor ulang. Satu dari dua penjelasan yang mungkin untuk boot 54 sampai 56 node A; penjelasan lainnya atribut read-only (sekarang `E-CFG-SECRET-NODEL` errno 13). Mana yang terjadi BELUM DIKETAHUI, cek `E-CFG-SECRET` di EVENTS.LOG lama |
| `SPESIFIKASI_FIRMWARE.md` 6 menulis `servo=0` + `ac_count` > 1 menolak "AC selain AC pertama", padahal kode menolak semua AC | dokumen | Dokumen dikoreksi, kode tidak diubah (F2 dibatalkan) |
| Langkah 0 varian B menaikkan `E-PWR-ADAPTER-LOST` dari MQ yang tidak naik | F7 | Tebakan yang sama dengan yang dihapus dari runtime |

### Alat dan dokumen

- `tools/uji_v105.py` (baru): uji R0 (`r0`) dan R1 (`r1`) lewat EMQX, memakai `kirim_perintah.py`.
- `tools/uji_host/` (baru): stub dan uji host R0, R1, R2, F7, F1, `jalankan.sh`, dan hasil uji.
- `KONTRAK_MQTT_v2.md` rev (f), `KODE_ERROR.md` 3.4 (85 kode, dicek cocok 100 % dengan `health_codes.h`), `SPESIFIKASI_FIRMWARE.md` 3.6, `PANDUAN_A.md` dan `PANDUAN_B.md` 2.6 (P1, uji tambahan Mode 3, dan di A bagian 10.1 servo 180° node U), `Flowchart_Mode_Node_A-03_rev3.md` revisi 3a, `LAMPIRAN_UJI_KETAHANAN.md` 1.4 (U3), `sd_template/CONFIG.TXT` (`ir_merge_ms` sebagai komentar), README.

### Arsitektur FreeRTOS yang berubah

Tidak ada task baru. Prioritas dan ukuran stack tidak diubah. Antrean perintah 8. Ack `queue_full` dibentuk di `mqtt_task` (stack 7168): tambahan sekitar 1 KB di jalur `on_cmd` (salinan perintah 496 byte, JSON 420 byte, cJSON di heap). R0 menambah kurang dari 200 byte di stack `actuate`. R2 berjalan di `app_main` sebelum task dibuat (buffer 4 KB di heap). F7 hanya fungsi board dan aturan di `sampler`. F1 hanya di `run=ircap` (Mode 3 tidak berjalan); sibuk-tunggu paling lama 25 ms per tangkapan dan per detik saat menunggu tombol.

### Cara menguji di hardware

| Butir | Cara | Lulus |
|---|---|---|
| Regresi | `uji_r4.py` dan `uji_grup.py` di kedua node. **Cek dulu** apakah kedua skrip itu mengirim field selain enam field kontrak (keduanya tidak ada di zip yang saya terima, BELUM DIPERIKSA). Kalau ya, R0 akan menolaknya | Semua PASS |
| R0 | `python tools/uji_v105.py --host ... --user capstone --password ... --acs AC1 r0` | `rejected unsupported_field`, `field` = `fan` lalu `source`, tanpa event `IR_SENT` |
| R1 | `python tools/uji_v105.py ... --acs AC1,AC2,AC4 r1 --n 12` (node A) | Setiap `id` tepat satu `ack`. `stack sisa min:` `actuate=` dan `mqtt=` di atas sekitar 1000 byte |
| R2 | (a) SECRET.TXT dengan satu baris salah, misalnya `wifi2_pass=pendek`, di samping baris sah. (b) SECRET.TXT benar. (c) Opsional: file benar dengan atribut read-only (Windows: Properties) | (a) `E-CFG-SECRET` `baris N`, file tetap ada, node tetap tersambung dengan password lama. (b) `E-CFG-SECRET-IMPORTED`, file hilang. (c) `E-CFG-SECRET-NODEL` errno 13 |
| F7 | Node A, satu atau dua kanal MQ dilepas, `mq_off_mv=50` (CONFIG uji, `cfg` berubah), `servo=1`, Mode 3. Perintah ke AC4 lalu AC2 (posisi servo berbeda) | Event `E-PWR-ADAPTER-UNKNOWN` sekali, `E-MQ-NOPWR` setelah sekitar 60 s, data MQ `q = 7`, perintah `sent_unverified` (tidak ada `no_servo_power`), tidak ada `rf` 0x40 |
| F1 | Node B `run=ircap`, node A memancarkan `DAIKIN/COOL_25.TXT` (Mode 3 ke AC4) dari 30 cm sampai 1 m, 3 kali. Lalu aplikasi HP | 583 durasi, 4 frame, tiga kali `SAMA`. Kalau tetap 275 dengan v1.0.5, penyebabnya di luar jendela gabung (laporkan tabel frame) |
| F9 | Boot normal dengan Wi-Fi. Lalu sengaja salah ketik host di `mqtt_uri` | EVENTS.LOG tanpa `E-MQTT-DNS` sebelum Wi-Fi tersambung. Dengan host salah, `E-MQTT-DNS` tetap muncul setelah Wi-Fi tersambung |
| Servo node U | `PANDUAN_A.md` 10.1 langkah 6 sampai 8 (arah, `uji_grup.py 25`, brownout) | AC1, AC2, AC4 berbunyi; tidak ada `E-SYS-RESET-BROWNOUT` |

### Yang perlu diperhatikan saat naik versi

- Tidak perlu menghapus `sdkconfig` atau flash `-a`: partisi dan `sdkconfig.defaults` sama dengan v1.0.4. `idf.py build` lalu `idf.py -p PORT flash monitor`. Banner `fw 1.0.5`.
- Kartu SD: isi `KARTU_SD_FINAL_A03` tetap berlaku. `mq_off_mv=0` di kartu node A tidak lagi wajib di v1.0.5 (F7). Mengembalikannya ke 50 memulihkan penanda `q = 7` untuk MQ tanpa tegangan, tetapi **mengubah `cfg`** (masuk hash). Lakukan setelah v1.0.5 terbukti di hardware dan catat di logbook.
- `ir_merge_ms` hanya ditulis di CONFIG yang dipakai v1.0.5.
- Masih terbuka dari handover 9: frame Panasonic COOL dari unit mati, protokol Panasonic 216 bit, penyebab boot 54 sampai 56, dan satu tangkapan HP yang berhasil.

## v1.0.4 (16 Oktober 2026): batch perbaikan cacat review 16 Oktober

Basis: v1.0.3. Kode cacat (A1 sampai C2, D1 sampai D5) mengacu ke `Flowchart_Mode_Node_A-03_rev3.md` bagian 13. **Struktur payload MQTT (`sv=2`), nama topik di `contract.h`, logika PTR (maju hanya setelah PUBACK), CRC per baris CSV, kode grille, dan pin map `board.h` tidak diubah.** Yang berubah dan perlu dikabarkan ke tim BEMS: aturan hash `cfg` dan perilaku event (`KONTRAK_MQTT_v2.md` rev e).

Status:
- Dikompilasi dengan ESP-IDF v6.1 (toolchain esp-15.2.0_20251204) untuk A dan B dari `sdkconfig` baru, tanpa warning. Ukuran aplikasi A 0x1395d0, B 0x13b720 byte (59 % partisi 3 MB kosong). Tabel partisi hasil build memuat `coredump` 64 KB di 0x310000.
- Diuji di host (gcc, header ESP-IDF diganti stub): antrean event (A2, A3, A4, A5), antrean RAM (A1), aturan hash dan `config_ac_aim_us` (B4, B5). Alat Python diuji dengan data sintetis.
- **Belum diuji di hardware.** Stub di host tidak membuktikan perilaku FreeRTOS, driver, atau waktu nyata.

### Firmware

| File | Perubahan | Kode | Cara menguji di hardware |
|---|---|---|---|
| `core/datalog.c`, `datalog.h` | Antrean RAM: net hanya menandai entri terkirim (`datalog_ramq_next_unsent`, `datalog_ramq_mark_sent`); hanya storage yang menghapus, setelah menulis ke SD. Antrean penuh: entri terkirim dibuang dengan event `RAMQ_DROP_SENT` (WARN), entri belum terkirim dengan `REC_LOST` + `E-SD-RAMQ-DROP` | A1 | U5 varian Mode 2, U5b (`LAMPIRAN_UJI_KETAHANAN.md`) |
| `core/net.c` | Kirim antrean RAM memakai API baru. Record yang terkirim dari antrean RAM dicatat di ring live (256 > 64, dicek `_Static_assert`) dan dilewati saat kirim ulang dari SD; jalur live melewati record yang sudah terkirim dari antrean RAM | A1, D1 | Hitung duplikat record `rf` 0x02 di `rx.jsonl` pada U5 |
| `core/events.c`, `events.h`, `app_main.c` | Event sebelum nomor boot diketahui ditahan (24) lalu ditulis dengan boot benar (`events_boot_ready`). Satu task penulis `evlog` (prioritas 3) dengan antrean 48 baris; selama SD gagal baris ditahan; yang terbuang dicatat `EVENTS_DROPPED`. Antrean MQTT aktif sejak boot dengan tiga tingkat kepentingan (biasa; `REC_LOST`/`E-SD-RAMQ-DROP`/`TIME_SYNC`; `BOOT`/`E-SYS-*`/`E-CFG-HW-MISMATCH`), sehingga `REC_LOST` berulang tidak menggusur `BOOT`. `events_flush` sebelum restart yang disengaja. Waktu event = waktu kejadian | A2, A3, A5, D5 | Lihat flowchart rev3 bagian 13 |
| `core/health.c`, `health.h` | Perubahan tingkat kode aktif ditulis sebagai event `raised` (`tingkat berubah ke ...`), baik lewat `health_raise_lvl` maupun `health_set_level` | A4 | Lihat flowchart rev3 bagian 13 |
| `core/wifi_sta.c`, `wifi_sta.h`, `run_main.c`, `run_coloc.c`, `run_grille.c` | `wifi_start(time_only)`: di logger, coloc, grille kode Wi-Fi maks WARN. Pindai ulang tiap 10 menit saat tersambung (`E-WIFI-NOTFOUND` profil lain bisa hilang). `E-WIFI-WEAK` dari rata-rata 10 sampel dan bertahan minimal 10 menit. Heartbeat wifimgr (300 s). Pemindaian gagal tidak dianggap SSID hilang. `s_disc_times` dibaca dengan `rd64` | B1, B2, B3, C2, D2, D3 | Lihat flowchart rev3 bagian 13 |
| `core/supervisor.c`, `supervisor.h` | Heartbeat 32 bit (atomik, tanpa baca setengah jadi). `HB_WIFI`. Aturan restart MQTT macet (60 menit, hanya kalau MQTT pernah tersambung di boot itu, bukan AUTH, antrean RAM kosong). Sisa stack minimum per task di baris konsol | C2, D3 | Baris `stack sisa min:` di konsol tiap menit. Catat nilainya setelah L1/L2 |
| `core/util.c`, `a03.h` | `rd64`/`wr64` (spinlock) untuk int64 lintas task. Versi 1.0.4 | D3 | |
| `core/timekeep.c`, `core/sampler.c` | Variabel 64-bit bersama memakai `rd64`/`wr64` | D3 | |
| `core/config.c`, `config.h` | Hash cfg `hashv=2`: hanya kunci yang mengubah arti data; `aim_us` -1 kalau belum ditetapkan; AC hanya `i < ac_count`. `config_ac_aim_us()` untuk posisi servo sementara | B4, B5 | Banner `cfg=` sama untuk `run=logger` dan `run=node` |
| `core/selftest.c`, `core/run_aim.c`, `core/actuate.c` | Posisi servo dari `config_ac_aim_us` (Langkah 0, P4, dan aktuasi memakai posisi sementara yang sama) | B4 | Langkah 0 dengan 3 AC tanpa `acN_aim_us` |
| `core/health_codes.h` | Kode baru `E-PWR-MQ-STUCK-ON` (FAIL, area daya) | A8 | |
| `board/board_selftest.c` (A dan B) | Cek MQ OFF setelah kanal naik (10 s, ASUMSI). A: dengan `vmon=1` dan kedua rel ~0 V, heater dinyalakan 5 s untuk membedakan adaptor lepas dan pembagi tidak ada | A8, B6 | Langkah 0 dengan adaptor dan lewat USB |
| `board/board_io.c` (A) | Handle mux kedua di `grille_hz` untuk pilih/lepas kanal grille; `sht_boot_check` melepas kanal setelah selesai | B7 | Laju gagal grille di L1 |
| `core/nodeinfo.c`, `partitions.csv`, `sdkconfig.defaults` | Coredump ke flash (partisi 64 KB). `E-SYS-RESET-PANIC` memuat alasan panic dan tanda coredump hanya kalau checksum valid (`esp_core_dump_image_check`) | RTOS | Belum bisa diuji tanpa crash. `idf.py coredump-info` setelah panic |
| `core/irraw.c`, `core/run_ircap.c` | Kode IR yang lebih panjang dari buffer ditolak (bukan dipotong diam-diam); `irraw_save` fsync; `mkdir` P1 di bawah kunci SD | D4 | P1 |
| `core/button.c`, `run_diag.c`, `selftest.c` | `events_flush` sebelum restart | D5 | |

### Alat Python

| File | Perubahan | Kode |
|---|---|---|
| `tools/cek_data.py` | Tabel per boot, jeda antar boot, `--boot` untuk memilih run, vonis per run. EVENTS.LOG per boot, event `boot=0` digabung ke boot berikutnya, `raised` terakhir yang berlaku. `heat_s` dari record dengan (boot, seq) terbesar. Tanpa `--events`: "PASS SEBAGIAN" | A6 |
| `tools/analisis_grille.py` | Perubahan = maksimum di dalam jendela (sama dengan firmware). Kejadian OFF ikut. Uji leave-one-out | A7 |
| `tools/cek_sd_vs_mqtt.py` | Pesan "diterima tapi tidak ada di SD" disesuaikan dengan v1.0.4 dan menghitung yang `rf` 0x02 | A1 |

### Dokumen

`SPESIFIKASI_FIRMWARE.md` 3.5, `KONTRAK_MQTT_v2.md` rev (e), `KODE_ERROR.md` 3.3 (dicek cocok 100 % dengan `health_codes.h`, 83 kode), `Flowchart_Mode_Node_A-03_rev3.md` (menggantikan rev2), `PANDUAN_A.md`/`PANDUAN_B.md` 2.5, `PANDUAN_DIAG.md` 1.1, `LAMPIRAN_UJI_KETAHANAN.md` 1.3.

### Yang perlu diperhatikan saat naik versi

- Hapus `sdkconfig` lama, `idf.py fullclean`, build, `idf.py -p PORT flash -a`. NVS tetap.
- Nilai `cfg` berubah walaupun CONFIG.TXT sama (aturan hash baru). Catat di logbook.
- Langkah 0 di board B sekarang kemungkinan besar FAIL di `MQOFF` (`E-PWR-MQ-STUCK-ON`). Itu temuan hardware, bukan regresi firmware.
- Masih terbuka: B8 (kode alasan EAP, NEED DATA dari `run=diag eapreason`), C1 (hardware MQ_EN).

## v1.0.3 (16 Oktober 2026): `run=diag`

Basis: v1.0.2 (zip yang dilampirkan di handover 16 Oktober). Perilaku Mode 1, 2, 3, Langkah 0, P1 sampai P4, dan `run=mqtest` **tidak berubah**. Kunci `diag_*` hanya masuk hash cfg saat `run=diag`, jadi hash config lain sama dengan v1.0.2.

Status: dikompilasi dengan ESP-IDF v6.1 (toolchain esp-15.2.0_20251204, komponen `espressif/mqtt` 1.1.0, `cjson`, `led_strip` 3.1.0) untuk A dan B, tanpa warning. **Belum diuji di hardware.**

| File | Perubahan | Alasan | Cara menguji |
|---|---|---|---|
| `main/core/run_diag.c` (baru) | Mode `run=diag` dengan 8 langkah pilihan: `bootloop`, `mqoff`, `adcnoise`, `servooff`, `ir`, `ports`, `eapreason`, `brownout` | Uji opsional untuk masalah terbuka di handover (8.2, tugas 11 sampai 13, T2 panduan B, port UGM-Secure, `mq_samples`, arus puncak). Menggantikan project mandiri `a03test_*` yang tidak tersedia | `run=diag`, `diag_steps=` kosong: konsol menampilkan daftar langkah. Lalu satu langkah per jalan, cek `/SYS/DIAG.TXT` |
| `main/core/a03.h` | `A03_FW_VERSION` 1.0.3, `RUN_DIAG` | Versi baru, mode baru | Banner boot menampilkan `fw 1.0.3` |
| `main/core/config.c`, `config.h` | Kunci `diag_steps`, `diag_hold_s`, `diag_load_s`, `diag_ports`, `diag_eap_user`, `diag_reboots`, `diag_auto_restart`, pilihan `run=diag`. Kunci diag masuk hash hanya saat `run=diag` | Konfigurasi uji tanpa flash ulang. Hash config lain tidak boleh berubah | Config Mode 2 yang sama di v1.0.2 dan v1.0.3 harus menghasilkan `cfg=` yang sama di banner |
| `main/core/run.h`, `main/app_main.c` | Deklarasi dan pemanggilan `run_diag()` | | |
| `main/core/board_api.h`, `main/board/board_selftest.c` (A dan B) | Fungsi baru `board_diag_boot_info()`: keadaan bus I²C saat init (B: level SDA2 sebelum dan sesudah reset bus 2) | Bahan `bootloop` (uji T2) tanpa membuat core bergantung pada variabel board | Baris `DIAG_BOOT.CSV` memuat kolom `info` |
| `docs/SPESIFIKASI_FIRMWARE.md` | Bagian 13.4, versi 3.4 | Dokumentasi mode baru | |
| `docs/PANDUAN_A.md` bagian 16, `docs/PANDUAN_B.md` bagian 17 | Cara memakai `run=diag` | | |
| `sd_template/CONFIG.TXT` | Blok kunci `diag_*` | | |
| `docs/Flowchart_Mode_Node_A-03_rev2.md` (baru) | Flowchart digambar dari kode, koreksi rev1, daftar cacat terbuka | Rev1 berbeda dengan kode di beberapa tempat | |
| `docs/KONTRAK_MQTT_v2.md` | Revisi (d): bagian 10 status implementasi, payload tidak berubah | Celah kontrak dan kode harus diketahui tim BEMS | |
| `docs/LAMPIRAN_UJI_KETAHANAN.md` | U5 varian Mode 2 | Versi Mode 1 tidak menangkap cacat A1 | |
| `docs/PANDUAN_DIAG.md` (baru) | Langkah, titik ukur, dan tafsiran hasil tiap uji diag | | |

Hal yang sengaja **tidak** diubah di versi ini: daftar perbaikan handover bagian 5 (A1 sampai B8 di review 16 Oktober). Itu batch berikutnya.
