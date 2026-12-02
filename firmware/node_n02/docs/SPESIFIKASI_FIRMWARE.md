# Spesifikasi Firmware Node A-03 (varian A dan B)

Versi dokumen: 3.6 (27 Oktober 2026). Status: **firmware v1.0.5** (v1.0.4 + perbaikan R0, R1, R2, F7, F1, F9; dikompilasi dengan ESP-IDF v6.1 untuk A dan B tanpa warning, logika diuji di host; **belum diuji di hardware**, rincian di `PERUBAHAN.md`). Sebelumnya: **firmware v1.0.4** (v1.0.3 + batch perbaikan cacat review 16 Oktober, dikompilasi dengan ESP-IDF v6.1 untuk A dan B tanpa warning, logika antrean event, antrean RAM, dan hash diuji di host; **belum diuji di hardware**). v1.0.3 (`run=diag`) juga belum diuji di hardware. v1.0.1 sudah dikompilasi dengan ESP-IDF 6.1 (A dan B) dan Langkah 0 varian B sudah jalan di hardware lewat USB tanpa FAIL (IR loopback WARN, adaptor belum diuji). Tambahan v1.0.2 (`run=mqtest`) baru dicek di host, belum dikompilasi dengan ESP-IDF. Header pengganti (stub) di host tidak membuktikan pemanggilan API IDF benar: itu baru terbukti saat `idf.py build`.

Perubahan v3.6 (firmware v1.0.5): kunci `ir_merge_ms` dan aturan jendela gabung P1 (6, 13), SECRET.TXT divalidasi seluruhnya sebelum ditulis (6.1), adaptor tidak lagi ditebak dari MQ (6 `vmon`, `mq_off_mv`, 9.2, 14), perintah dengan field tak dikenal ditolak dan antrean penuh dijawab (11), sisa stack task `mqtt` (12).

Perubahan v3.5 (firmware v1.0.4, rincian di `PERUBAHAN.md`): hash cfg hanya dari kunci yang mengubah arti data (6), antrean RAM tidak lagi dihapus net sebelum masuk SD (11), event ditahan sejak boot dan EVENTS.LOG lewat satu penulis (10, 12), perubahan tingkat kode dicatat (12), Wi-Fi: pindai ulang saat tersambung, kode maks WARN di logger dan P2/P3, histeresis `E-WIFI-WEAK` (6.3), heartbeat wifimgr, aturan restart MQTT macet, sisa stack, coredump ke flash (2.1, 12), Langkah 0: cek MQ OFF, posisi servo sama dengan P4, pembeda adaptor lepas dan pembagi tidak ada (13.1), `cek_data.py` per boot dan `analisis_grille.py` dengan uji leave-one-out (13.2).

Perubahan v3.4: langkah uji diagnostik `run=diag` dan kunci `diag_*` (13.4).

Perubahan v3.3: langkah uji heater MQ135 `run=mqtest` dan kunci `mqtest_pre_s`, `mqtest_off_s`, `mqtest_on_s` (4, 6, 13, 13.3), alat `analisis_mqtest.py`.

Perubahan v3.2 (hasil review kode): antrean RAM ditulis ke SD setelah kartu kembali dan cabut-pasang SD tanpa RST (5, 10, 11), jalur live saat menyusul tunggakan (11), `vmon` default 0 dan deteksi pembagi tidak terpasang (6, 8), pembacaan ADS1115 menunggu bit OS (8), hanya kredensial ditolak yang dihitung ke pelindung akun SSO dan kode baru `E-WIFI-CONNECT` (6.2, 6.3), koreksi jam mundur tidak mengulang slot (7.1), `E-GRILLE-ABSENT` hanya untuk grille yang dikonfigurasi (11), ambang sunyi IR 20 ms (10), cek NTP Langkah 0 per profil (13.1).

Perubahan v3.1 (saat menulis kode): bagian 2.1 (pilihan sdkconfig), struktur file sebenarnya (4), `acN_aim_us` kosong = belum ditetapkan, deteksi nilai contoh `ISI-` (6), panjang password PSK dicek saat impor (6.1), format pointer kirim memuat nama file dan aturan reset (10), urutan pemeriksaan perintah (11), `E-CFG-PLACEHOLDER` dan `E-SD-PTR-RESET`.

Perubahan v3: Wi-Fi dua profil yang bisa saling menggantikan, masing-masing PSK atau Enterprise (bagian 6.2 dan 6.3), waktu: jam internal berjalan terus dan dikoreksi NTP dua server, dengan cadangan header HTTP, tanpa RTC (bagian 7), kredensial lewat `SECRET.TXT` ke NVS (6.1), servo SG90 dengan batas default 1000 sampai 2000 µs (8.2), `boot_id` disimpan di NVS dan SD (10), grille tambahan di kanal mux 7 node A dan usulan fitur status AC untuk soft sensor (10.1), koreksi clock I²C varian B di bagian 8 (sebelumnya tertulis 50 kHz, bertentangan dengan default 20 kHz di bagian 6), tanpa OTA.

Acuan: flowchart `claude/Flowchart_Mode_Node_A-03_rev1.md` (20 perbaikan), zip a03fw lama (hanya sebagai arah), skematik A dan B, dokumen topik MQTT tim BEMS, proposal C251. Flowchart yang digambar dari kode sekarang: `Flowchart_Mode_Node_A-03_rev3.md` (v1.0.4).

Label yang dipakai: FAKTA, PERHITUNGAN, PERTIMBANGAN ENGINEERING, ASUMSI, BELUM DIKETAHUI.

---

## 1. Keputusan yang sudah dikunci

| Hal | Keputusan |
|---|---|
| Target | ESP-IDF **v6.1**, ESP32-S3 SuperMini, flash 4 MB |
| Bentuk | Dua zip: `a03fw_A` dan `a03fw_B`. Folder `core/` **identik** di keduanya. Yang berbeda hanya `board/`, `sdkconfig.defaults` (bagian varian), dan dokumen panduan |
| Pemilihan langkah | Lewat `CONFIG.TXT` di kartu SD (`run=`). **Tidak perlu flash ulang** untuk ganti mode |
| Langkah | 0 Cek board, 1 Mode 1 Logger, 2 Mode 2 Data + Upload, 3 Mode 3 Full, ditambah pendukung P1 Rekam IR, P2 Co-location SHT31, P3 Karakterisasi grille, P4 Arahkan servo |
| Error | Deteksi otomatis berkode (`E-AREA-NAMA`), tingkat FAIL/WARN/INFO, ringkasan PASS/WARN/FAIL. Selalu aktif di semua mode |
| Broker | EMQX Cloud Serverless, MQTT over TLS port 8883, kredensial per node |
| Wi-Fi | **Dua profil** (`wifi1_*`, `wifi2_*`), masing-masing `psk` (WPA2-PSK) atau `eap` (WPA2-Enterprise, EAP-TTLS atau PEAP). Node memakai profil yang tersedia sesuai urutan prioritas (6.3). **Diputuskan: profil 1 UGM-Secure** (router lab sulit diakses), profil 2 hotspot HP (PSK, opsional, untuk uji meja dan darurat). Hanya 2,4 GHz |
| Update firmware | Lewat USB saja, **tanpa OTA**. Penyetelan harian lewat CONFIG.TXT, tidak perlu flash ulang |
| SHT31 | A: 4 lewat PCA9548A di GPIO4/5. B: bus 1 GPIO4/5 + bus 2 TX/RX (GPIO43/44), masing-masing 0x44 |
| MQ135 | 2 kanal per node, rata-rata N cuplikan per pembacaan |
| Pemantau tegangan | A: +5VD dan +5VA lewat ADS1115 A2/A3 (perlu revisi skematik, bisa dimatikan lewat config). B: tidak ada (tidak ada pin ADC1 cadangan) |
| Aktuasi | Maksimal **3 AC per node**. Servo **mengarahkan** LED IR ke AC target (bukan menekan tombol). Kode IR hasil rekaman mentah, pustaka per merek (Daikin, Panasonic). Ruang uji: 6 AC, node A dan node B masing-masing 3 |
| Servo | TowerPro SG90 (servo posisi 180°). Batas default 1000 sampai 2000 µs sesuai datasheet, lihat 8.2 |
| Grille | Satu SHT31 grille per AC. A: kanal mux 4 sampai 6, alamat 0x44 (maksimal 3), ditambah **satu grille tambahan opsional di kanal 7** untuk AC milik node lain (misalnya AC6). B: alamat 0x45 di bus 1 dan bus 2 (maksimal 2, AC ketiga tidak terverifikasi kecuali grillenya diukur node A) |
| Penanda sampling | Semua varian: field `lag_ms` di setiap record. A: pin penanda opsional di GP2 untuk logic analyzer. B: tanpa pin (semua pin header terpakai) |
| Meter daya | Tidak di firmware. Ditunda sampai ada akses ke kabel AC. Sampai saat itu energi hanya bisa diestimasi |
| Payload | Kontrak MQTT v2 (lihat `KONTRAK_MQTT_v2.md`) |

---

## 2. Catatan ESP-IDF v6.1 (hasil pemeriksaan)

Diperiksa dari release notes v6.1, sumber migration guide di repositori `espressif/esp-idf` tag `v6.1` (`docs/en/migration-guides/release-6.x/6.0` dan `6.1`), serta isi folder `components/mbedtls/esp_crt_bundle` di tag yang sama.

| Hal | Status | Dampak ke desain |
|---|---|---|
| Perubahan v6.0 → v6.1 untuk I²C, RMT, LEDC, SDSPI, FATFS, ADC | FAKTA: migration guide 6.1 hanya memuat LCD, UART wakeup, dan perilaku `idf.py flash` | Tidak ada API yang perlu diganti dari rencana |
| `idf.py flash` | FAKTA: v6.1 default melakukan *fast reflash* (hanya menulis bagian yang berubah). Untuk chip baru atau terhapus disarankan `idf.py flash -a` | Panduan memakai `idf.py flash -a` untuk flash pertama |
| esp-mqtt dan cJSON | FAKTA (sejak v6.0): bukan lagi bawaan IDF, diambil lewat component manager (`espressif/mqtt`, `espressif/cjson`) | `main/idf_component.yml` wajib ada. Build pertama butuh internet |
| Driver ADC lama (`driver/adc.h`) | FAKTA: dihapus sejak v6.0 | Varian B memakai `esp_adc/adc_oneshot.h` + `adc_cali_scheme.h` |
| Driver RMT lama | FAKTA: dihapus sejak v6.0 | IR memakai `driver/rmt_tx.h` dan `rmt_rx.h` |
| Driver I²C lama | FAKTA: EOL di v6.0, dihapus di v7.0 | Hanya memakai `driver/i2c_master.h` |
| `sntp.h` | FAKTA: dihapus di v6.0 | Memakai `esp_netif_sntp.h` |
| `esp_vfs_fat_sdmmc_unmount` | FAKTA: dihapus di v6.0 | Memakai `esp_vfs_fat_sdcard_unmount` |
| libc | FAKTA: default sejak v6.0 adalah Picolibc. stdin/stdout/stderr global untuk semua task | Tidak memakai redireksi stdio per task |
| mbedTLS | FAKTA: v6.1 memakai mbedTLS 4.1, API kripto lama sebagian besar dihapus | Tidak memanggil API kripto mbedTLS langsung. CRC32 memakai tabel sendiri di `core/util.c` (polinom IEEE, hasil sama dengan `zlib.crc32` Python, dicek di host), supaya CSV bisa diverifikasi alat analisis tanpa bergantung fungsi ROM |
| Bundle sertifikat | FAKTA: `cacrt_all.pem` dan daftar umum `cmn_crt_authorities.csv` di v6.1 memuat **DigiCert Global Root CA** dan **DigiCert Global Root G2** | Koneksi ke EMQX Serverless (DigiCert Global Root CA menurut dokumentasi EMQX) bisa memakai bundle. Cadangan: file CA di SD |
| FATFS nama panjang | FAKTA: v6.0 default `CONFIG_FATFS_LFN_HEAP=y` (`components/fatfs/Kconfig`) | Nama file buatan node pendek (8.3). Folder pustaka IR bisa lebih panjang (`PANASONIC` 9 huruf), jadi `CONFIG_FATFS_LFN_HEAP=y` tetap ditulis eksplisit di `sdkconfig.defaults` |
| WPA2-Enterprise | FAKTA (tag `v6.1`: `components/wpa_supplicant/esp_supplicant/include/esp_eap_client.h`, `components/esp_wifi/Kconfig`, contoh `examples/wifi/wifi_enterprise` yang mendukung ESP32-S3): metode EAP-TLS, EAP-TTLS (tahap 2: PAP, CHAP, MSCHAP, MSCHAPv2, EAP), PEAP, EAP-FAST. `CONFIG_ESP_WIFI_ENTERPRISE_SUPPORT` default `y`. MSCHAPv2 tetap tersedia walau mbedTLS 4.1, karena wpa_supplicant membawa `md4-internal.c` dan `des-internal.c` sendiri. Verifikasi server lewat `esp_eap_client_set_ca_cert`, `esp_eap_client_use_default_cert_bundle`, `esp_eap_client_set_domain_name`. Cek masa berlaku sertifikat bisa dimatikan dengan `esp_eap_client_set_disable_time_check` | Opsi `eap` bisa dibuat tanpa komponen tambahan. Detail di 6.2 |

### 2.1 Pilihan sdkconfig dan implementasi yang perlu diketahui

| Pilihan | Alasan |
|---|---|
| `CONFIG_FREERTOS_HZ=1000` (default IDF 100) | PERTIMBANGAN ENGINEERING: dengan tick 10 ms, `pdMS_TO_TICKS(9)` (tunggu konversi ADS1115) menjadi 0 tick dan tidak menunggu sama sekali. Tick 1 ms membuat tunggu 9 ms dan 20 ms (SHT31) benar |
| `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`, `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` | Konsol lewat USB bawaan ESP32-S3, UART0 tidak dipakai firmware. Wajib untuk B karena GPIO43/44 dipakai bus I²C 2. Log ROM bootloader tetap keluar di GPIO43 sebelum firmware jalan (uji T1 sampai T4 panduan B) |
| `CONFIG_LWIP_SNTP_MAX_SERVERS=2` | Dua server NTP (7.1) |
| `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y` (daftar umum) | TLS ke EMQX tanpa file CA di SD |
| `CONFIG_ESP_WIFI_ENTERPRISE_SUPPORT=y` | Profil `eap` (6.2) |
| `CONFIG_MQTT_PROTOCOL_311=y` | Kontrak memakai MQTT 3.1.1 |
| `CONFIG_ESP_TASK_WDT_TIMEOUT_S=30` | Watchdog perangkat keras mengawasi task supervisor. Task lain diawasi watchdog lunak supervisor (heartbeat): sampler, storage, net, actuate, dan sejak v1.0.4 wifimgr (batas 300 s). Task klien MQTT milik esp-mqtt tidak bisa diberi heartbeat, jadi diawasi dengan aturan restart MQTT macet (12) |
| `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y` (v1.0.4) | Saat panic, isi task disimpan ke partisi `coredump`. Setelah reset, `E-SYS-RESET-PANIC` memuat alasan panic dan tanda coredump tersimpan (dicek checksum-nya dengan `esp_core_dump_image_check`). Dibaca dengan `idf.py coredump-info`. Format ELF (satu-satunya format di v6.1). ASUMSI: 64 KB cukup (sama dengan tabel bawaan IDF `partitions_singleapp_coredump.csv`); kalau tidak cukup, log panic menulis gagal simpan dan event tidak menyebut coredump |
| `CONFIG_ESP_MAIN_TASK_STACK_SIZE=10240` | Langkah 0 dan langkah pendukung berjalan di task utama |
| Partisi | `nvs` 24 KB, `phy_init`, `factory` 3 MB (tanpa OTA), sejak v1.0.4 `coredump` 64 KB di 0x310000. Karena tabel partisi berubah, flash pertama v1.0.4 memakai `idf.py flash -a` setelah `sdkconfig` lama dihapus. NVS (nomor boot, password hasil impor SECRET.TXT) tidak terhapus karena offset `nvs` tidak berubah |
| Komponen | `espressif/mqtt ^1.1.0`, `espressif/cjson ^1.7.19`, `espressif/led_strip ^3.0.0` di `main/idf_component.yml` |

Hal di implementasi yang perlu diketahui saat membaca log:
- FAKTA (sumber driver `i2c_master.c`): `i2c_master_probe` selalu memakai 100 kHz, tidak mengikuti `i2c_hz`. Pindai alamat di Langkah 0 karena itu bisa gagal di kabel 5 m walaupun pembacaan normal di 20 sampai 50 kHz berhasil. Hasil pindai dibaca bersama hasil baca SHT31.
- FAKTA (sumber driver yang sama): NACK dan timeout sama-sama dikembalikan sebagai `ESP_ERR_INVALID_RESPONSE`, jadi `q = 2` dan `q = 4` tidak selalu bisa dibedakan.
- `printf` float memakai picolibc. Kalau angka desimal di konsol atau CSV tampil kosong atau `*float*`, opsi format float picolibc harus dinyalakan (BELUM DIKETAHUI sampai build pertama).

---

## 3. Arsitektur

```mermaid
flowchart LR
  BOOT["Boot: output aman, baca CONFIG.TXT, impor SECRET.TXT, cek hw, boot_id dari NVS dan SD"] --> QC["Cek cepat saat boot"]
  QC --> RUN{"run=?"}
  RUN -->|selftest| ST["Langkah 0: Cek board penuh"]
  RUN -->|logger / node / full| CORE["Sampler, Storage, Net, Supervisor, Aktuasi (sesuai mode)"]
  RUN -->|ircap / coloc / grille / aim| SUP["Langkah pendukung P1 sampai P4"]
  CORE --> HM["Health manager: kode error"]
  ST --> HM
  SUP --> HM
  HM --> OUT["Konsol, EVENTS.LOG, status MQTT, LED GPIO48"]
```

Task saat mode berjalan:

| Task | Logger | Node | Full | Tugas |
|---|---|---|---|---|
| sampler | ya | ya | ya | Jadwal tetap, baca sensor, buat record |
| storage | ya | ya | ya | Tulis CSV + fsync, antrean RAM saat SD gagal |
| net | tidak | ya | ya | Wi-Fi, NTP, MQTT TLS, kirim dari SD lewat pointer |
| supervisor | ya | ya | ya | Status berkala, pemantau runtime, watchdog |
| actuate | tidak | tidak | ya | Perintah per AC, arahkan servo, kirim IR (berurutan), verifikasi grille per AC (boleh bersamaan), ack |
| health | ya | ya | ya | Mengelola kode error aktif, LED, ringkasan |
| button | ya | ya | ya | Tombol BOOT: aman cabut SD, masuk Cek board |
| wifimgr | kalau `wifi1_ssid` diisi | ya | ya | Pilih profil, sambung, pindai ulang tiap 10 menit, kode Wi-Fi. Diawasi heartbeat sejak v1.0.4 |
| evlog | ya | ya | ya | Satu-satunya penulis EVENTS.LOG (v1.0.4) |

Mode logger tetap boleh memakai Wi-Fi **hanya untuk sinkron waktu** kalau `wifi1_ssid` diisi.

---

## 4. Struktur zip

```
a03fw_A/                     (a03fw_B/ sama, kecuali yang ditandai *)
  CMakeLists.txt             project a03fw_A / a03fw_B
  sdkconfig.defaults         * bagian umum + baris varian
  partitions.csv
  README.md
  main/
    CMakeLists.txt           SRC_DIRS . core board
    idf_component.yml        espressif/mqtt, espressif/cjson, espressif/led_strip
    app_main.c               urutan boot, pilih run=
    core/                    IDENTIK di A dan B
      a03.h, util.c          tipe bersama, CRC32, waktu, string, JSON escape
      health_codes.h         daftar kode error (satu sumber dengan KODE_ERROR.md)
      health.c/.h            kode aktif, tingkat, ringkasan
      events.c/.h            EVENTS.LOG, konsol, antrean event MQTT
      config.c/.h            parser dan validasi CONFIG.TXT, hash cfg
      secret.c/.h            impor SECRET.TXT ke NVS
      nodeinfo.c/.h          boot_id, alasan reset, safe mode, watchdog lunak
      timekeep.c/.h          jam internal, SNTP dua server, cadangan HTTP
      sdcard.c/.h            mount SPI, info kartu
      record.c/.h            record, CSV + CRC, JSON data
      datalog.c/.h           task storage, FILES.TXT, pointer kirim, antrean RAM
      sampler.c/.h           jadwal slot, baca sensor, aturan MQ dan daya, pengamatan grille
      led.c/.h, button.c/.h  pola LED GPIO48, tombol BOOT
      sht31.c/.h             perintah, CRC-8, pelacak macet/CRC/rentang
      irraw.c/.h             rekam dan kirim IR mentah (RMT)
      servo.c/.h             LEDC 50 Hz + SERVO_EN
      wifi_sta.c/.h          dua profil, EAP, cek captive portal
      contract.h             SEMUA nama topik, QoS, retain di satu tempat
      mqtt_link.c/.h         klien esp-mqtt, LWT, PUBACK
      net.c/.h               task net: antrean RAM, kirim ulang dari SD, event, meta
      supervisor.c/.h        heartbeat, heap, status MQTT, tunggakan
      actuate.c/.h           perintah AC, servo + IR, verifikasi grille, ack
      selftest.c/.h          Langkah 0
      run.h, run_main.c      Mode 1/2/3 (logger, node, full)
      run_ircap.c, run_coloc.c, run_grille.c, run_aim.c     P1, P2, P3, P4
      run_mqtest.c           uji heater MQ135 (run=mqtest)
      board_api.h            antarmuka ke board/
    board/                   * BERBEDA
      board.h                peta pin dan konstanta varian
      board_io.c             init bus, baca SHT31/grille/MQ/vmon, pemulihan bus
      board_selftest.c       cek khusus varian di Langkah 0
  tools/                     IDENTIK: a03csv.py (parser bersama), cek_data.py, mqtt_logger.py,
                             cek_sd_vs_mqtt.py, kirim_perintah.py, analisis_coloc.py,
                             analisis_grille.py, analisis_jitter.py, analisis_mqtest.py
  docs/                      PANDUAN_A.md atau PANDUAN_B.md *, KODE_ERROR.md,
                             KONTRAK_MQTT_v2.md, LAMPIRAN_UJI_KETAHANAN.md, SPESIFIKASI_FIRMWARE.md
  sd_template/               CONFIG.TXT *, SECRET_CONTOH.TXT, CERT/README.TXT,
                             IRCMD/README.TXT, IRCMD/DAIKIN/, IRCMD/PANASONIC/
```

Antarmuka `board/` yang dipanggil `core/` (sama di kedua varian, lengkapnya di `core/board_api.h`):

| Fungsi | Isi |
|---|---|
| `board_safe_outputs()` | Semua aktuator OFF (heater, servo, IR), dipanggil paling awal saat boot |
| `board_init()` | A: 1 bus + mux + ADS1115. B: 2 bus (reset manual bus 2 dulu) + ADC1 oneshot |
| `board_th_count()`, `board_th_configured(i)` | A: 4 (sesuai `sht_mask`), B: 2 |
| `board_read_th(i, &t, &rh)` | Baca SHT31 ruangan ke-i, kembalian kode `q` |
| `board_read_grille(n, &t, &rh)` | n = 0 sampai 2: grille milik `ac1` sampai `ac3`. n = 3: grille tambahan (A saja) |
| `board_read_mq(i, &mv, &sd)` | N cuplikan, tegangan di pin (mV) |
| `board_read_vmon(&v5d, &v5a)` | A: +5VD dan +5VA. B: selalu "tidak tersedia" |
| `board_adapter_present()` | A: dari +5VA. B: tebakan dari status MQ |
| `board_take_cycle_flags()` | Bendera `I2C_RECOVER` sejak siklus sebelumnya |
| `board_lock()`, `board_unlock()` | Kunci bus I²C bersama sampler, aktuasi, P2, P3 |
| `board_parse_grille(s)`, `board_th_desc()`, `board_grille_desc()` | Nilai `acN_grille` dan potongan JSON `meta` |
| `board_i2c_hourly()` | Evaluasi laju gagal per kanal atau bus (`E-I2C-ERR-RATE`) |
| `board_selftest_i2c()`, `board_selftest_power_mq()` | Cek khusus varian di Langkah 0 |
| `board_mark_gpio()` | A: GP2, B: -1 |

---

## 5. Tombol BOOT (GPIO0)

| Aksi | Hasil |
|---|---|
| Tahan 3 detik saat berjalan | **Aman cabut SD**: file ditutup, SD di-unmount, LED menyala tetap (biru). Node memeriksa kartu tiap 5 s: setelah kartu terlihat dicabut lalu dipasang lagi, node memakai kartu itu lagi tanpa RST dan menulis record yang tertahan di RAM lebih dulu. Kalau kartu tidak dicabut dalam 5 menit, kartu dipakai lagi. RST tetap boleh, tapi record yang tertahan di RAM hilang |
| Tahan 10 detik saat berjalan | Reboot lalu menjalankan **Langkah 0 sekali**, kemudian kembali ke `run=` di config |
| Tekan singkat (< 1 detik), di P4 | Kirim kode OFF milik AC di posisi servo saat ini, untuk uji AC semodel ikut merespons |
| Tekan singkat (< 1 detik), di P1 | Putar ulang tangkapan IR terakhir ke AC |

FAKTA: GPIO0 adalah strapping pin. **Jangan menahan BOOT saat menyalakan daya atau menekan RST**, karena chip akan masuk mode download.

---

## 6. CONFIG.TXT

Format `kunci=nilai`, satu per baris, baris diawali `#` diabaikan. Komentar **tidak** boleh di belakang nilai (semua teks setelah `=` dianggap nilai). BOM UTF-8 dan akhir baris CRLF dari Notepad diterima. Nilai yang mengandung `ISI-` (contoh dari `sd_template`) memicu `E-CFG-PLACEHOLDER` (WARN), supaya template yang belum diisi tidak lolos diam-diam. Kunci tak dikenal atau nilai di luar rentang memicu `E-CFG-PARSE` dengan nama kuncinya. Kunci yang hanya berlaku untuk varian lain (misalnya `sht_mask` di varian B) diabaikan tanpa error, supaya satu template config bisa dipakai bersama. Kunci yang tidak ditulis memakai nilai default.

| Kunci | Default | Rentang / pilihan | Varian | Keterangan |
|---|---|---|---|---|
| `hw` | (wajib) | A, B | A, B | Harus sama dengan zip yang di-flash, kalau beda: `E-CFG-HW-MISMATCH` dan node berhenti |
| `node_id` | N00 | 1 sampai 15 karakter `[A-Za-z0-9_-]` | A, B | Unik per node. Dipakai sebagai client ID MQTT. `N00` memicu WARN |
| `room_id` | room1 | sama | A, B | Bagian topik MQTT |
| `run` | selftest | selftest, logger, node, full, ircap, coloc, grille, aim, mqtest, diag | A, B | Langkah yang dijalankan |
| `interval_s` | 30 | 10 sampai 600 | A, B | Periode sampling. Ingat: σN okupansi dihitung dengan 30 s |
| `loc_t0` … `loc_t3` | kosong | teks | A: t0 sampai t3, B: t0 sampai t1 | Label posisi fisik tiap SHT31, masuk ke `meta` |
| `loc_mq0`, `loc_mq1` | kosong | teks | A, B | Label posisi MQ |
| `sht_mask` | 0x0F | 0x01 sampai 0x0F | A | Kanal mux yang berisi SHT31 ruangan |
| `i2c_hz` | A: 50000, B: 20000 | 10000 sampai 100000 | A, B | Clock I²C. Di B berlaku untuk kedua bus, termasuk grille yang menumpang |
| `grille_hz` | 50000 | 10000 sampai 100000 | A | Clock khusus SHT31 grille di kanal mux. Turunkan (misalnya 20000) kalau kabel 5 m menimbulkan error |
| `grille_addr` | A: 0x44, B: 0x45 | 0x44, 0x45 | A, B | Alamat SHT31 grille |
| `ac_count` | 0 | 0 sampai 3 | A, B | Jumlah AC yang dikendalikan node ini. 0 = tanpa aktuasi |
| `acN_id` (N = 1 sampai 3) | kosong | `AC1` sampai `AC6` | A, B | Identitas AC, dipakai di topik perintah |
| `acN_lib` | kosong | nama folder di `/IRCMD/` | A, B | Pustaka kode IR, misalnya `DAIKIN` atau `PANASONIC` |
| `acN_aim_us` | kosong | kosong, atau `servo_min_us` sampai `servo_max_us` | A, B | Posisi servo (lebar pulsa) yang mengarahkan LED ke AC ini. Ditetapkan di P4. Kosong = belum ditetapkan: `meta` mengirim `null`, Mode 3 menolak perintah ke AC itu dengan `aim_unset` (kalau `ac_count` > 1), P4, Langkah 0, dan aktuasi memakai posisi awal sementara yang sama: dibagi rata di rentang servo (`config_ac_aim_us`, v1.0.4; sebelumnya Langkah 0 memakai 1500 µs untuk semua AC). Di luar batas servo: `E-CFG-PARSE` |
| `acN_grille` | none | A: none, 4 sampai 7. B: none, bus1, bus2 | A, B | Lokasi SHT31 grille AC ini. B maksimal 2 grille |
| `gx_ch` | none | none, 4 sampai 7 | A | Kanal mux grille tambahan untuk AC yang **dikendalikan node lain**. Tidak boleh sama dengan `acN_grille` mana pun (`E-CFG-PARSE`). Hanya dicatat, tidak dipakai verifikasi di node ini |
| `gx_ac` | kosong | `AC1` sampai `AC6` | A | Label AC pemilik grille tambahan, misalnya `AC6` |
| `loc_acN` | kosong | teks | A, B | Label posisi AC, masuk ke `meta` |
| `mq_samples` | 32 | 1 sampai 128 | A, B | N cuplikan per pembacaan MQ (nilai final: NEED DATA dari uji derau) |
| `mq_off_mv` | 50 | 0 sampai 500 | A, B | Ambang "modul MQ tidak bertegangan" di pin ADC. Sejak v1.0.5 hanya memengaruhi kualitas data MQ (`q = 7`, `rf` 0x10, `E-MQ-NOPWR`), tidak lagi servo atau adaptor. Nilai 0 mematikan deteksi itu (dipakai di kartu node A untuk v1.0.4) |
| `mq_warmup_s` | 86400 | 0 sampai 172800 | A, B | Batas heat_s sebelum data MQ dianggap stabil (proposal 5.9.2: 24 jam). Hanya penanda, bukan penghenti |
| `mqtest_pre_s` | 60 | 0 sampai 3600 | A, B | `run=mqtest`: lama fase ON acuan sebelum heater dimatikan (0 = langsung OFF). Tidak masuk hash cfg |
| `mqtest_off_s` | 120 | 10 sampai 3600 | A, B | `run=mqtest`: lama heater OFF |
| `mqtest_on_s` | 600 | 60 sampai 86400 | A, B | `run=mqtest`: lama fase ON setelah OFF |
| `vmon` | 0 | 0, 1 | A | Pemantau +5VD dan +5VA aktif. Isi 1 hanya setelah pembagi dipasang, karena input ADS yang mengambang bisa terbaca berapa saja. Kalau `vmon=1` tetapi A2 dan A3 ~0 V padahal MQ bertegangan, firmware menganggap pembagi tidak ada (`E-PWR-VMON-ABSENT`). Sejak v1.0.5, tanpa `vmon` yang berfungsi adaptor dianggap ada (event sekali `E-PWR-ADAPTER-UNKNOWN`), tidak lagi ditebak dari MQ |
| `wifi1_auth`, `wifi2_auth` | psk | psk, eap | A, B | Jenis jaringan tiap profil. **Paling banyak satu profil `eap`** (konfigurasi EAP di ESP-IDF bersifat global). Lihat 6.2 dan 6.3 |
| `wifi1_ssid`, `wifi2_ssid` | kosong | teks | A, B | `wifi1_ssid` kosong = tanpa Wi-Fi. `wifi2_ssid` kosong = tanpa profil cadangan |
| `wifi1_pass`, `wifi2_pass` | kosong | teks | A, B | Hanya untuk profil `psk`. Boleh di CONFIG.TXT atau SECRET.TXT. Kosong = jaringan terbuka (tetap dicek captive portal) |
| `wifi_min_rssi` | -80 | -95 sampai -50 | A, B | Profil dengan sinyal di bawah ini hanya dicoba kalau tidak ada profil lain yang lebih kuat (ASUMSI, sesuaikan dari pindaian Langkah 0) |
| `eap_method` | ttls | ttls, peap | A, B | Hanya untuk `eap` |
| `eap_phase2` | pap | pap, mschapv2 | A, B | Metode tahap 2, hanya untuk `ttls`. PEAP selalu MSCHAPv2 |
| `eap_anon` | kosong | teks | A, B | Identitas luar (*anonymous identity*) |
| `eap_user` | kosong | teks | A, B | Username tahap 2 |
| `eap_pass` | kosong | teks | A, B | **Taruh di SECRET.TXT** (6.1). Kalau ditulis di CONFIG.TXT tetap dipakai, tapi memicu `E-CFG-SECRET-PLAIN` |
| `eap_ca` | sd | none, bundle, sd | A, B | Cara memverifikasi server RADIUS. `sd` = `/CERT/EAP_CA.PEM`. `bundle` = bundle sertifikat bawaan IDF, **wajib** disertai `eap_domain`. `none` = server tidak diverifikasi, memicu `E-WIFI-EAP-NOVERIFY` |
| `eap_domain` | kosong | hostname | A, B | Nama yang harus cocok di sertifikat server RADIUS |
| `ntp_server`, `ntp_server2` | pool.ntp.org, time.google.com | hostname | A, B | Dua server NTP. `sdkconfig.defaults` memasang `CONFIG_LWIP_SNTP_MAX_SERVERS=2` (default IDF 1) |
| `mqtt_uri` | kosong | `mqtts://host:8883` | A, B | Alamat deployment EMQX |
| `mqtt_user`, `mqtt_pass` | kosong | teks | A, B | Kredensial node ini di EMQX |
| `mqtt_ca` | bundle | bundle, sd | A, B | `sd` memakai `/CERT/CA.PEM` di kartu SD |
| `topic_prefix` | bems | teks | A, B | |
| `status_s` | 300 | 60 sampai 3600 | A, B | Periode pesan status (hemat kuota EMQX) |
| `replay_rate` | 5 | 1 sampai 50 | A, B | Record kirim ulang per detik |
| `servo` | 0 | 0, 1 | A, B | Servo pengarah aktif. Kalau 0 dan `ac_count` > 1, **semua** perintah ditolak `aim_unset` (koreksi v3.6: dokumen sebelumnya menulis "selain AC pertama", kode `actuate.c` sejak awal menolak semua AC). Mode LED tetap tanpa servo (F2) dibatalkan 27 Okt: kedua node wajib memakai servo |
| `servo_min_us`, `servo_max_us` | 1000, 2000 | 500 sampai 2500 | A, B | Batas lebar pulsa servo. Default sesuai datasheet SG90 (±90°). Dilebarkan hanya di P4, 50 µs per langkah (8.2) |
| `servo_settle_ms` | 600 | 100 sampai 3000 | A, B | Waktu tunggu setelah servo bergerak sebelum IR dikirim |
| `cmd_min_gap_s` | 60 | 0 sampai 3600 | A, B | Jarak minimum antarperintah **ke AC yang sama** |
| `cmd_ttl_s` | 30 | 5 sampai 600 | A, B | Umur maksimum perintah |
| `verify_delta_c` | 3.0 | 0.5 sampai 10 | A, B | ASUMSI, tetapkan dari P3 |
| `verify_window_s` | 300 | 60 sampai 1800 | A, B | ASUMSI, tetapkan dari P3 |
| `led` | ws2812 | ws2812, plain, off | A, B | Jenis LED di GPIO48. Langkah 0 menyalakan pola uji: kalau LED tidak terlihat menyala, ganti ke `plain` |
| `ir_loopback` | 1 | 0, 1 | A, B | Uji pantulan IR di Langkah 0 (butuh kertas putih di depan LED dan TSOP) |
| `ir_merge_ms` | 150 | 50 sampai 2000 | A, B | v1.0.5, hanya `run=ircap`. Frame berikut digabung ke tangkapan yang sama kalau mulai paling lambat `ir_merge_ms` setelah frame sebelumnya dinyatakan selesai (sunyi 20 ms). Frame yang masih masuk saat jendela habis ditunggu sampai selesai (maks 1000 ms). Tidak masuk hash cfg. **Jangan ditulis di CONFIG yang juga dipakai v1.0.4**: v1.0.4 menandai kunci tak dikenal dengan `E-CFG-PARSE` |
| `mark` | 0 | 0, 1 | A | Pin penanda sampling aktif |
| `mark_gpio` | 2 | GPIO bebas | A | Pin penanda. GP2 keluar sebagai pin header di SuperMini, jadi probe bisa dijepit langsung |

Setiap boot firmware menghitung **hash cfg** (CRC32 dari teks kanonik). Hash ini ikut di setiap record dan di `meta`, dan dipakai backend untuk memetakan record ke `meta` yang benar.

**Aturan hash sejak v1.0.4 (`hashv=2`).** Hash hanya memuat kunci yang mengubah **arti data**: `hw`, `node_id`, `room_id`, `interval_s`, `loc_t*`, `loc_mq*`, `sht_mask`, `i2c_hz`, `grille_hz`, `grille_addr`, `gx_ch`, `gx_ac`, `ac_count`, lalu per AC (hanya `i < ac_count`): `id`, `lib`, `aim_us` (atau -1 kalau belum ditetapkan), `grille`, `loc`, serta `mq_samples`, `mq_off_mv`, `mq_warmup_s`, `vmon`. Baris pertama teks kanonik adalah `hashv=2`.

Tidak masuk hash: `run=`, semua kunci Wi-Fi, EAP, NTP, MQTT, `status_s`, `replay_rate`, servo, perintah, verifikasi, LED, `mark`, `ir_loopback`, `ir_merge_ms` (v1.0.5), kunci `mqtest_*` dan `diag_*`, dan semua password. Alasannya (PERTIMBANGAN ENGINEERING): sebelum v1.0.4 berpindah dari `run=logger` ke `run=node`, atau mengganti hotspot, menghasilkan cfg baru padahal arti data sama, sehingga backend harus menyimpan banyak `meta` kembar dan analisis memecah satu kampanye menjadi beberapa konfigurasi. `acN_aim_us` kosong dibedakan dari `1500` karena di `meta` yang pertama `null`.

Akibat ke data lama: config yang sama menghasilkan nilai cfg **berbeda** di v1.0.3 dan v1.0.4 (aturan berubah). Record lama di SD tetap memuat cfg lama, dan `meta` dengan cfg lama harus tetap disimpan backend. Saat record lama dikirim ulang oleh v1.0.4, field `ac` dan `own` di `grille` bernilai `null` (cfg berbeda, kontrak 4.1), sama seperti record dari config lama.

Password tidak pernah masuk hash. Alasannya: CRC32 bukan fungsi rahasia. Kalau password ikut di-hash dan hash-nya disiarkan di setiap record, orang yang tahu isi config lainnya bisa mencocokkan tebakan password secara offline.

### 6.1 Kredensial dan SECRET.TXT

- **Isi:** `/SECRET.TXT` di akar kartu, format sama dengan CONFIG.TXT (contoh: `sd_template/SECRET_CONTOH.TXT`), UTF-8 atau ANSI, maksimal 4096 byte. Kunci yang diterima: `wifi1_pass`, `wifi2_pass`, `eap_pass`, `mqtt_pass`, masing-masing paling banyak sekali. Panjang nilai yang tidak kosong: password Wi-Fi 8 sampai 63 karakter (batas WPA2-PSK), `eap_pass` 1 sampai 63, `mqtt_pass` 1 sampai 95 (sesuai buffer CONFIG; v1.0.4 menyimpan nilai lebih panjang lalu membacanya sebagai kosong).
- **Saat boot (v1.0.5, dua tahap):** tahap 1 membaca seluruh file dan memvalidasi **semua** baris. Satu baris salah (kunci tak dikenal atau ganda, tanpa `=`, panjang salah, file UTF-16 yang berisi byte NUL, file terlalu besar) memicu `E-CFG-SECRET` dengan nomor baris, dan **tidak ada** kunci yang ditulis. Tahap 2 menulis setiap kunci ke NVS (namespace `secret`), membaca balik dan membandingkan, lalu isi file ditimpa nol, di-fsync, dan file dihapus. Kalau `remove()` gagal: `E-CFG-SECRET-NODEL` (WARN) dengan errno. Event `E-CFG-SECRET-IMPORTED` hanya mencatat **nama** kunci, tidak pernah nilai atau panjangnya. File yang semua barisnya ber-# tetap dihapus (`tidak ada kunci aktif`). File yang isinya nol semua (sisa `NODEL`) dianggap kosong.
- **Mengganti password:** taruh SECRET.TXT baru. **Menghapus:** tulis kunci dengan nilai kosong (`eap_pass=`).
- **Prioritas:** kalau kunci yang sama ada di CONFIG.TXT, nilai CONFIG.TXT yang dipakai (praktis saat uji meja). Untuk `eap_pass` ini memicu `E-CFG-SECRET-PLAIN`.
- **Kalau gagal:** validasi gagal, NVS tidak bisa ditulis, atau hasil baca balik beda → `E-CFG-SECRET` (FAIL), SECRET.TXT **tidak** dihapus. Kegagalan NVS di tengah tahap 2 bisa meninggalkan kunci sebelumnya sudah tertulis (detail menyebutnya).
- **Tidak pernah keluar:** password tidak muncul di konsol, EVENTS.LOG, SELFTEST.TXT, `meta`, maupun hash cfg.

PERTIMBANGAN ENGINEERING, batas jujur dari cara ini:
- NVS **tidak terenkripsi** karena flash encryption tidak dipakai. Orang yang memegang board dan punya kabel USB bisa membaca isi flash.
- Data file yang dihapus bisa masih tersisa di memori internal kartu SD, karena pengendali kartu memindah-mindah blok.
- Jadi cara ini **menaikkan kesulitan** dibanding file teks yang bisa dibuka siapa saja di laptop. Cara ini **tidak membuat kredensial aman**.
- Flash encryption tidak dipakai karena membakar eFuse secara permanen dan merepotkan flash ulang selama pengembangan.

Untuk password router sendiri (`psk`) dan kredensial EMQX per node, risiko ini bisa diterima. Untuk akun SSO pribadi (`eap`), baca 6.2.

### 6.2 Wi-Fi Enterprise

**Cara kerja di firmware.** Untuk profil dengan `auth=eap`, firmware memanggil `esp_eap_client_set_identity` (`eap_anon`), `set_username`, `set_password`, `set_ttls_phase2_method` (untuk TTLS), `set_eap_methods` (hanya metode yang dipilih), lalu verifikasi server sesuai `eap_ca`, kemudian `esp_wifi_sta_enterprise_enable`. Sebelum pindah ke profil `psk`, firmware memanggil `esp_wifi_sta_enterprise_disable` dan menghapus identitas serta password EAP dari driver. Cek masa berlaku sertifikat **dimatikan**, karena jam belum valid sebelum jaringan tersambung (NTP butuh jaringan, jaringan butuh EAP). Akibatnya: sertifikat server yang kedaluwarsa tetap diterima, tapi CA dan nama domain tetap dicek.

**FAKTA, UGM-Secure.** Menurut tutorial di situs DTI UGM (2023), pengaturannya adalah:
- metode EAP-TTLS, tahap 2 PAP;
- anonymous identity = email UGM;
- username = email tanpa `@ugm.ac.id` atau `@mail.ugm.ac.id`, password = password email UGM;
- sertifikat CA: "No CA certificate is required" (Linux), "unspecified" (Android).

Sumber: https://dti.ugm.ac.id/wp-content/uploads/sites/6/2023/08/Tutorial-Login-ssid-ugm-secure.pdf. Pengaturan ini perlu dicek ulang ke DTI, karena tutorial bisa usang.

**Risikonya (PERTIMBANGAN ENGINEERING, dasar RFC 5281):**
- Pada TTLS dengan PAP, password dikirim **apa adanya** di dalam terowongan TLS. Terowongan itu satu-satunya pelindung.
- Kalau sertifikat server tidak diverifikasi, AP palsu bernama "UGM-Secure" bisa menjadi ujung terowongan dan menerima password SSO dalam bentuk teks biasa.
- Node menyambung ulang otomatis selama berminggu-minggu tanpa diawasi, jadi peluang ini lebih besar daripada di HP, yang setidaknya menampilkan peringatan sertifikat ke penggunanya.

Karena itu default `eap_ca` adalah `sd`, bukan `none`. `none` tetap tersedia, tapi harus dipilih dengan sadar dan selalu memunculkan WARN.

**Mendapatkan CA server (NEED DATA).** Sambungkan laptop atau HP ke UGM-Secure, lalu buka detail sertifikat yang ditampilkan saat pertama tersambung (Windows "Show certificate details", macOS "Show Certificate", iPhone sebelum "Trust"). Catat nama penerbit (*issuer*) dan nama server.
- Kalau penerbitnya CA publik yang ada di bundle IDF: `eap_ca=bundle` dan `eap_domain=<nama server>`.
- Kalau CA internal: ekspor sertifikat CA ke `/CERT/EAP_CA.PEM`, lalu `eap_ca=sd`, ditambah `eap_domain` kalau namanya diketahui.
- Atau minta file CA ke DTI.

**BELUM DIKETAHUI:**
- Aturan UGM soal memakai akun SSO pribadi untuk perangkat yang dipasang terus-menerus.
- Batas jumlah perangkat per akun.
- Apakah port 8883 dan NTP (UDP 123) keluar dari UGM-Secure.
- Apa yang terjadi kalau password SSO diganti: node gagal tersambung (`E-WIFI-EAP-FAIL`), data tetap tercatat di SD dan terkirim setelah SECRET.TXT baru dipasang.

**Jaringan di UGM menurut cara loginnya.** Yang menentukan dukungan firmware adalah **cara login**, bukan nama SSID:

| Cara login | Contoh | Firmware |
|---|---|---|
| Password saja (WPA2-PSK) | Router lab atau departemen, router atau modem sendiri, hotspot HP | profil `psk` |
| Tanpa password dan tanpa login | Jarang di kampus | profil `psk` dengan password kosong |
| Username + password di pengaturan Wi-Fi (Enterprise) | UGM-Secure, eduroam | profil `eap` |
| Login lewat halaman web (captive portal) | UGM-Hotspot | **Tidak didukung** |

FAKTA:
- Halaman DTI (https://dti.ugm.ac.id/?p=855): UGM-Hotspot login memakai akun email UGM tanpa sertifikat, sedangkan UGM-Secure memakai sertifikat.
- Tutorial eduroam DTI (https://dti.ugm.ac.id/wp-content/uploads/sites/6/2024/03/8mei2017Tutorial-Login-eduroamv3.pdf): sama dengan UGM-Secure, yaitu TTLS + PAP, identitas = email UGM, CA "No CA certificate is required".

PERTIMBANGAN ENGINEERING:
- **eduroam** punya risiko yang sama dengan UGM-Secure, ditambah satu: nama "eduroam" dipancarkan di banyak kampus dan tempat umum, sehingga AP palsu bernama sama mudah dibuat dan tidak mencurigakan. Verifikasi CA lebih penting di sini. Identitas eduroam biasanya harus memuat domain (misalnya `nama@mail.ugm.ac.id`) supaya bisa diarahkan ke server UGM. Format persisnya ASUMSI, cek dengan HP.
- **UGM-Hotspot tidak didukung.** Untuk itu node harus meniru browser: membuka halaman login, mengisi form, menyimpan sesi, dan login ulang saat sesi habis. Isi halaman bisa berubah kapan saja tanpa pemberitahuan, halamannya tidak bisa dilihat dari sini, dan password SSO tetap harus disimpan di node. Kalau benar-benar tidak ada pilihan lain, ini fitur terpisah yang baru bisa dibuat setelah alur login direkam dari laptop.
- **Deteksi captive portal.** Setelah mendapat IP di jaringan tanpa password, dan selalu di Langkah 0, node mengirim HTTP GET ke `http://connectivitycheck.gstatic.com/generate_204`. Kalau jawabannya bukan 204, berarti jaringan meminta login web: `E-WIFI-PORTAL` (FAIL). Tanpa cek ini, gejalanya baru muncul sebagai error MQTT atau TLS yang membingungkan.

**Urutan pilihan jaringan (PERTIMBANGAN ENGINEERING):**
1. Router atau modem 2,4 GHz sendiri dengan WPA2-PSK, atau router lab/departemen kalau pengelolanya mengizinkan. Tidak bergantung akun siapa pun.
2. Akun perangkat atau jaringan IoT dari DTI.
3. Akun SSO dengan `eap_ca=sd` atau `bundle`.
4. Akun SSO dengan `eap_ca=none`. Tidak disarankan.

**Kode error.** Kode alasan putus dari driver Wi-Fi kemungkinan tidak membedakan "password salah" dari "sertifikat server ditolak". Karena itu keduanya memakai satu kode `E-WIFI-EAP-FAIL`, dan detailnya memuat kode alasan mentah. Yang dipisah adalah gagal karena kredensial (kode alasan 15 `4WAY_HANDSHAKE_TIMEOUT`, 23 `802_1X_AUTH_FAILED`, 202 `AUTH_FAIL`, 204 `HANDSHAKE_TIMEOUT`, nama dari `esp_wifi_types_generic.h`) dan gagal karena radio (kode lain, misalnya 2, 200, 205): yang kedua memakai `E-WIFI-CONNECT`. Kode mana yang benar-benar muncul untuk password SSO salah di UGM-Secure BELUM DIKETAHUI, catat dari uji Langkah 0.

### 6.3 Dua profil Wi-Fi dan perpindahan

**Aturan pilih (saat boot dan setiap kali putus):**
1. Pindai. Profil yang SSID-nya terlihat dengan RSSI ≥ `wifi_min_rssi` dicoba sesuai urutan (profil 1 dulu). Kalau tidak ada yang memenuhi ambang, profil yang terlihat dicoba dari sinyal terkuat.
2. Setiap profil dicoba sampai 3 kali, lalu pindah ke profil berikutnya.
3. Semua gagal: tunggu 10 s, 30 s, 1 menit, 2 menit, lalu 5 menit (batas atas), kemudian ulang dari langkah 1.

**Lengket (sticky).** Setelah tersambung, node bertahan di jaringan itu sampai putus. Node tidak berpindah balik ke profil 1 walau profil 1 muncul lagi. Alasan (PERTIMBANGAN ENGINEERING): data yang dikirim sama saja lewat jaringan mana pun, sedangkan setiap perpindahan berarti putus beberapa detik, MQTT tersambung ulang, dan autentikasi EAP lagi. Setelah reboot, urutan kembali dari profil 1.

**Pelindung akun SSO.** Kalau kredensial profil `eap` **ditolak** 3 kali berturut-turut (kode alasan kredensial, bukan karena tidak terlihat atau sinyal lemah), profil itu dihentikan 60 menit dan muncul `E-WIFI-EAP-PAUSE`. Alasannya: password salah atau password SSO yang sudah diganti, kalau dicoba ulang tiap beberapa detik selama berhari-hari, bisa memicu penguncian akun di server UGM. Aturan penguncian akun UGM BELUM DIKETAHUI, jadi dianggap ada. Walau password tidak direncanakan diganti, pelindung ini tetap dipasang: salah ketik di SECRET.TXT atau reset password paksa dari DTI menimbulkan gejala yang sama.

**Catatan perpindahan:**
- Client ID MQTT tetap sama di kedua jaringan. Node memakai clean session, jadi tidak ada sesi yang dibawa: data tetap aman karena kirim ulang berasal dari SD, dan perintah yang terbit saat node putus memang tidak dieksekusi (kontrak bagian 2).
- Saat sambungan lama belum ditutup broker, sambungan baru mengambil alih sesi. LWT sambungan lama bisa terkirim dan menimpa status menjadi `online:false`. Karena itu node **selalu** menerbitkan status retained `online:true` tepat setelah setiap CONNACK.
- Setiap perpindahan profil dicatat `E-WIFI-SWITCH` (INFO) dengan detail profil asal, tujuan, dan alasannya. Status MQTT memuat `net` (1 atau 2) dan `rssi`.
- Perpindahan profil tidak dihitung sebagai `E-WIFI-FLAP`.
- Tingkat kode Wi-Fi: kode gagal per profil (misalnya `E-WIFI-EAP-FAIL` untuk profil 2) bertingkat FAIL hanya kalau **tidak ada** profil yang tersambung **dan** mode memang mengirim data (node, full). Kalau profil lain tersambung, kode itu tetap aktif tapi turun menjadi WARN, dengan nomor profil di detail. Di `run=logger`, `coloc`, dan `grille` Wi-Fi hanya untuk jam, jadi kode Wi-Fi paling tinggi WARN (v1.0.4; sebelumnya FAIL). Setiap perubahan tingkat ditulis sebagai event `raised` dengan detail `tingkat berubah ke ...` (12).
- **Pindai ulang saat tersambung (v1.0.4).** Tiap 10 menit node memindai sekali (beberapa detik, tanpa memutus sambungan) untuk memperbarui `E-WIFI-NOTFOUND` profil lain. Sebelumnya kode profil cadangan yang muncul saat boot tidak pernah hilang selama node tersambung. Pemindaian yang gagal tidak dihitung sebagai SSID tidak terlihat.
- **`E-WIFI-WEAK` (v1.0.4).** Dihitung dari rata-rata bergerak 10 sampel RSSI (tiap 30 s, jadi 5 menit). Muncul kalau rata-rata < -75 dBm, hilang kalau rata-rata ≥ -72 dBm **dan** kode sudah aktif minimal 10 menit. Sebelumnya satu sampel langsung menaikkan atau menghapus kode, sehingga kode berkedip dan setiap kedipan memicu publish status. Angka -75, -72, 5 menit, dan 10 menit adalah ASUMSI.

**Batas manfaatnya (PERTIMBANGAN ENGINEERING).** Cadangan hanya menolong kalau jalur internetnya berbeda. Dengan profil 1 UGM-Secure dan profil 2 hotspot HP, jalurnya memang berbeda (kampus dan seluler), tapi hotspot HP hanya ada kalau HP-nya ada di ruangan. Jadi di deploy, praktisnya node bergantung pada UGM-Secure saja. Kalau UGM-Secure putus, data tetap tercatat di SD dan terkirim saat tersambung lagi. Ini perlu ditulis apa adanya di laporan, bukan diklaim sebagai redundansi.

**Profil cadangan wajib diuji.** Langkah 0 mencoba **kedua** profil secara bergiliran, masing-masing sampai MQTT (bagian 13.1 no. 9). Profil cadangan yang tidak pernah diuji biasanya baru ketahuan rusak tepat saat dibutuhkan.

**CA UGM-Secure menjadi syarat deploy.** Karena UGM-Secure adalah jaringan utama, node akan login ke "UGM-Secure" setiap kali tersambung ulang selama berminggu-minggu. Langkah mendapatkannya, dari yang paling mudah:
1. Sambungkan laptop Windows atau iPhone ke UGM-Secure, lalu buka detail sertifikat di layar konfirmasi pertama. Catat **nama penerbit (issuer)** dan **nama server**.
2. Kalau penerbitnya CA publik (misalnya DigiCert, Sectigo, GlobalSign, ISRG/Let's Encrypt), file CA tidak diperlukan: `eap_ca=bundle` dan `eap_domain=<nama server>`.
3. Kalau penerbitnya CA internal UGM: minta file CA ke DTI, atau ekspor dari macOS (layar "Show Certificate"), lalu simpan sebagai `/CERT/EAP_CA.PEM`.
4. Kalau semua cara gagal: `eap_ca=none` hanya boleh dengan keputusan tertulis di logbook (risiko: password SSO bisa diterima AP palsu, lihat 6.2).

**Dua node, satu akun SSO.** Batas jumlah perangkat per akun BELUM DIKETAHUI. Uji di L2 dengan dua node dan HP tersambung bersamaan memakai akun yang sama selama ≥ 24 jam. Gejala kalau ada batas: salah satu node berulang kali terputus (`E-WIFI-FLAP`) atau gagal autentikasi.

---

## 7. Waktu

- Waktu internal disimpan sebagai epoch UTC. Payload MQTT memakai ISO 8601 UTC (`...Z`). Kolom WIB hanya untuk tampilan konsol.
- `t_src`: `none` (jam belum pernah valid di boot ini), `kept` (jam terbawa dari sebelum reset software), `http` (dari header HTTP), `ntp` (sudah sinkron NTP di boot ini).

### 7.1 Prinsip: jam internal berjalan terus, NTP mengoreksi

Jam internal **selalu** menjadi jam yang dipakai. NTP tidak menggantikannya, hanya mengoreksinya secara berkala. Jadi saat jaringan putus, jam tetap jalan dari kristal. Saat NTP tersambung lagi, jam dikoreksi sendiri.

FAKTA (dokumentasi ESP-IDF v6.1, `api-reference/system/system_time.rst` dan `components/lwip/Kconfig`):
- Saat chip menyala, waktu sistem dihitung dari timer resolusi tinggi dengan sumber APB_CLK, yang deviasinya kurang dari ±10 ppm.
- Timer RTC mempertahankan waktu melewati **semua jenis reset kecuali power-on reset**.
- SNTP meminta waktu ulang setiap `CONFIG_LWIP_SNTP_UPDATE_DELAY`, default 3.600.000 ms (1 jam). Mode default `SNTP_SYNC_MODE_IMMED` langsung menyetel jam saat jawaban diterima. Mode `SMOOTH` menggeser pelan-pelan dengan `adjtime()`, kecuali selisihnya lebih dari 35 menit.
- `CONFIG_LWIP_SNTP_MAX_SERVERS` default 1. Firmware menyetelnya ke 2 (`ntp_server`, `ntp_server2`). Kalau satu server tidak menjawab, lwIP mencoba server berikutnya.

PERHITUNGAN:
- Drift terburuk antarkoreksi: 10 × 10⁻⁶ × 3.600 s = 36 ms per jam. Tidak terlihat pada interval 30 s.
- Tanpa NTP sama sekali: 10 × 10⁻⁶ × 86.400 s ≈ 0,86 s per hari, atau sekitar 6 s per minggu.

| Kejadian | Yang terjadi pada jam |
|---|---|
| Adaptor lepas | Node tetap menyala dari baterai 18650, jam tetap jalan tanpa terputus |
| Reset software (panic, watchdog, `esp_restart`) | Jam terbawa lewat timer RTC, `t_src = kept`. Penanda di memori `RTC_NOINIT` memastikan jamnya memang pernah valid |
| Jaringan atau NTP putus | Jam jalan dari kristal, drift ≤ 0,86 s per hari |
| NTP tersambung lagi | Jam dikoreksi pada permintaan SNTP berikutnya (≤ 1 jam), atau segera setelah Wi-Fi tersambung ulang |
| Daya benar-benar hilang (baterai habis) | Jam hilang, `t_src = none` sampai NTP atau HTTP berhasil |

**Keputusan (PERTIMBANGAN ENGINEERING):**
- **Mode `IMMED`, bukan `SMOOTH`.** Koreksi normal hanya puluhan ms. Kalau koreksinya besar (misalnya setelah seminggu offline), lompatan yang langsung dan tercatat lebih jujur untuk data daripada pergeseran pelan yang membuat record selama beberapa waktu sedikit salah tanpa penanda.
- **Jadwal sampling memakai jam monotonic** (`esp_timer`), sedangkan jam dinding hanya untuk label waktu dan penyelarasan slot. Nomor slot (`epoch / interval_s`) tidak boleh mundur. Jadi koreksi jam, maju atau mundur, tidak pernah membuat slot tercatat dua kali atau terlewat diam-diam.
- **Koreksi > 2 s:** jadwal disejajarkan ulang sekali, flag `TIME_REALIGN`, event `E-TIME-JUMP` dengan besar koreksinya. Sinkron pertama setelah boot dari `none` tidak dihitung sebagai lompatan.
  - Koreksi mundur sampai 1 jam: nomor slot tetap tidak boleh mundur, jadi node menunggu jam menyusul dan slot yang sudah tercatat tidak diulang.
  - Koreksi mundur lebih dari 1 jam: jam lama dianggap salah besar, nomor slot dihitung ulang dari jam baru. Record setelahnya bisa punya `ts` lebih awal dari record sebelumnya; flag `TIME_REALIGN` menandainya.
  - Koreksi maju: slot yang "terlewati" tidak ditandai `SLOT_MISSED`, karena slot itu tidak pernah ada di jam node.
- **Umur sinkron:** status MQTT memuat `t_age_s` (detik sejak sinkron terakhir yang berhasil). Lebih dari 24 jam tanpa sinkron: `E-TIME-STALE` (WARN). Pada titik itu drift terburuk masih sekitar 0,86 s, jadi data tetap layak dipakai, tetapi penyebabnya perlu dicek.
- **Dua server NTP hanya melindungi dari satu server mati, bukan dari jaringan yang memblokir NTP.** Kalau UGM-Secure memblokir UDP 123, kedua server gagal bersamaan. Karena itu cadangan HTTP (7.2) tetap dipasang. Biayanya nol, karena memakai cek captive portal yang memang sudah ada.
- **RTC DS3231 tidak dipakai.** Node berbaterai, sehingga jam internal tidak terputus saat adaptor lepas. Data juga hanya sampai ke BEMS lewat jaringan, dan saat itu NTP atau HTTP tersedia. Kalau nanti Mode 1 harus jalan di tempat tanpa Wi-Fi, RTC bisa ditambahkan: alamat 0x68 tidak bentrok dengan perangkat lain di bus, dan VCC modul harus dari +3V3.

### 7.2 Cadangan dari header HTTP

- Kalau 2 menit setelah mendapat IP NTP belum juga sinkron, node memakai header `Date` dari jawaban cek captive portal (`generate_204`). Ketelitiannya sekitar ±1 s (resolusi header 1 s ditambah setengah waktu bolak-balik), cukup untuk interval 30 s.
- Status `t_src = http` dan muncul `E-TIME-HTTP` (WARN). Cek HTTP diulang setiap jam selama NTP belum berhasil. NTP tetap dicoba terus, dan begitu sinkron, `t_src` berubah ke `ntp`.
- Sumber yang lebih tinggi (`ntp`) tidak pernah ditimpa sumber yang lebih rendah (`http`) dalam satu boot.
- Alasannya: perintah Mode 3 ditolak `time_invalid` kalau jam node belum valid (kontrak MQTT bagian 5). Tanpa cadangan ini, jaringan yang memblokir NTP membuat Mode 3 tidak bisa menerima perintah sama sekali.

### 7.3 Lain-lain

- FAKTA (`components/mbedtls/Kconfig`, tag `v6.1`): `CONFIG_MBEDTLS_HAVE_TIME_DATE` default `n`, sehingga tanggal berlaku sertifikat X.509 tidak dicek. Jadi TLS ke EMQX **tidak** bergantung pada jam. Pengaturan ini sengaja dibiarkan. Akibatnya: sertifikat broker yang kedaluwarsa tetap diterima, tetapi rantai CA tetap dicek.
- Saat jam valid, slot sampling disejajarkan ke kelipatan `interval_s` jam dinding, sehingga semua node mencatat di detik yang sama. Saat jam belum valid, slot mengikuti uptime.
- Record bertanda `none` tidak kehilangan waktunya. Event `TIME_SYNC` (sebelumnya `NTP_SYNC`) menyimpan pasangan (up_ms, epoch, sumber), sehingga backend bisa menghitung mundur waktu semua record dalam boot yang sama. Waktu record baru benar-benar hilang kalau node reboot lagi sebelum mendapat sumber waktu apa pun.

---

## 8. Pembacaan sensor

**SHT31 (A dan B).** Perintah single shot repeatability tinggi tanpa clock stretching (0x2400), tunggu 20 ms, baca 6 byte, cek CRC-8 (polinom 0x31, init 0xFF), ulang sekali kalau gagal. Saat boot: soft reset (0x30A2), lalu baca status register untuk mengecek bit heater. Rentang wajar ruangan (ASUMSI, bukan batas sensor): 0 sampai 60 °C, 1 sampai 100 %RH.

**Varian A.** Satu bus GPIO4/5 di 50 kHz. Pilih kanal mux, baca, lalu matikan semua kanal setelah selesai. ADS1115 dibaca dengan semua kanal mux dimatikan.

**Varian B.** Bus 1 (GPIO4/5) dan bus 2 (GPIO43/44) di `i2c_hz` (default 20 kHz, lihat 8.1), memakai dua controller I²C. Saat init: bus 2 di-reset (9 clock SCL lalu STOP) sebelum dipakai, karena log ROM keluar di GPIO43. Pemulihan dilakukan per bus.

**MQ135, varian A.** ADS1115 single-ended, kanal A0 dan A1, PGA ±4,096 V, 128 SPS. N cuplikan per kanal, disimpan rata-rata dan simpangan bakunya dalam mV di pin. Setiap cuplikan: tulis config, tunggu 8 ms, lalu baca register config sampai bit OS = 1 (datasheet: 1 berarti tidak sedang konversi), baru baca hasil. Alasannya: konversi nominal 7,8 ms dan bisa lebih lama karena toleransi osilator internal, sedangkan `vTaskDelay(9)` bisa kembali setelah 8 ms saja, sehingga tanpa cek OS hasil kanal sebelumnya bisa terbaca. PERHITUNGAN waktu: 2 kanal × 32 cuplikan × sekitar 10 ms ≈ 0,65 s per siklus.

**MQ135, varian B.** ADC1 oneshot di GP2 dan GP3, atenuasi 12 dB, dikonversi ke mV dengan skema kalibrasi yang tersedia di chip (curve fitting di ESP32-S3). Kalau skema kalibrasi tidak tersedia: `E-ADC-CALI` dan nilai mV memakai perkiraan linier sampai 3100 mV.

**Aturan MQ (A dan B).** `E-MQ-NOISY` kalau simpangan baku cuplikan > 20 mV di pin (ASUMSI, nilai final dari uji derau). `E-MQ-SATURATED` kalau tegangan > 95 % rentang ukur. `heat_s` bertambah selama heater menyala dan disimpan di memori RTC, jadi tetap berlanjut setelah reset software (tidak setelah daya putus).

**Pemantau tegangan, varian A.** ADS1115 A2 = +5VD lewat pembagi 22k/33k, A3 = +5VA lewat pembagi 22k/33k. PERHITUNGAN: rasio 33/55 = 0,6. Pada 5,2 V, pin menerima 3,12 V, di bawah batas VDD + 0,3 V = 3,6 V. Nilai yang disimpan adalah tegangan rail (sudah dikali 1/0,6).

**Grille.** Satu SHT31 per AC, di kanal mux (A) atau bus (B) sesuai `acN_grille`. Di A, grille tambahan (`gx_ch`) dibaca dengan cara yang sama dan butuh pull-up 3,3 kΩ yang sama untuk kabel panjang (8.1). Di A, perangkat grille memakai clock `grille_hz` (driver I²C master ESP-IDF mengatur clock per perangkat).

**Penanda sampling.** Setiap record membawa `lag_ms`, yaitu selisih waktu mulai baca yang sebenarnya terhadap jadwal slot. Di varian A, kalau `mark=1`, pin `mark_gpio` dibuat HIGH tepat di awal slot dan LOW setelah semua sensor selesai dibaca. Jarak antar tepi naik menunjukkan interval sebenarnya, lebar pulsa menunjukkan lama satu siklus baca. Hasil logic analyzer dibandingkan dengan `lag_ms` (proposal 8.1.4).

### 8.1 Kabel I²C 5 m

Sumber rumus: spesifikasi bus I²C NXP UM10204. FAKTA dari spesifikasi itu: kapasitansi bus maksimal 400 pF, waktu naik maksimal 1000 ns untuk standard mode, dan waktu naik tr ≈ 0,8473 × Rp × Cb.

PERHITUNGAN untuk satu kabel 5 m:
- Cb ≈ 5 m × 52 pF/m + 40 pF ≈ 300 pF. ASUMSI: kabel UTP Cat5e (nilai umum sekitar 5,6 nF per 100 m, cek datasheet kabel), 40 pF untuk modul, konektor, dan mux. Kabel jumper biasa bisa jauh lebih tinggi.
- Hanya pull-up modul 10 kΩ (ASUMSI, cek modul): tr ≈ 0,8473 × 10 kΩ × 300 pF ≈ 2,5 µs, melebihi 1 µs.
- Ditambah pull-up 3,3 kΩ di sisi node: Rp ≈ 10 kΩ ∥ 3,3 kΩ ≈ 2,5 kΩ, tr ≈ 0,8473 × 2,5 kΩ × 300 pF ≈ 0,64 µs. Arus tarik ≈ 3,3 V / 2,5 kΩ ≈ 1,3 mA, di bawah batas 3 mA.

Varian A: setiap kabel ada di kanal mux sendiri, jadi kapasitansi tidak menumpuk. Tambah pull-up 3,3 kΩ per kanal berkabel panjang.

Varian B: grille menumpang di bus yang sama dengan sensor ruangan, jadi Cb ≈ dua kabel ≈ 560 pF. Ini **di luar batas 400 pF spesifikasi**. Dengan pull-up 2,2 kΩ di sisi node (Rp ≈ 10k ∥ 10k ∥ 2,2k ≈ 1,6 kΩ), tr ≈ 0,8473 × 1,6 kΩ × 560 pF ≈ 0,76 µs dan arus tarik ≈ 2,1 mA. Waktu naik masih masuk, tapi kapasitansinya tetap di luar spesifikasi, jadi **wajib dibuktikan dengan uji soak**. `i2c_hz` B default 20000.

Kabel: pasangan terpilin, dengan SDA dan SCL di pasangan berbeda (Cat5e: SDA+GND, SCL+GND, 3V3+GND), supaya crosstalk SCL ke SDA kecil.

Status:
- Pembacaan sudah dicoba beberapa jam tanpa kegagalan yang terlihat (laporan pengguna). Itu bukti awal yang baik, tapi belum kriteria lulus.
- Firmware lama tidak memisahkan "berhasil di percobaan pertama" dari "berhasil setelah diulang". Firmware baru mencatatnya sebagai `q = 1`. Jadi uji L1 akan menunjukkan kalau ulangan sering terjadi, walaupun datanya tampak lengkap.
- Lulus resmi tetap di L1 (≥ 24 jam, gagal akhir < 0,1 %).

PERHITUNGAN, alasan clock tetap rendah:
- Satu kali baca SHT31 ≈ 92 bit di bus (alamat + 2 byte perintah, alamat + 6 byte data, start/stop).
- Di 20 kHz: 92 / 20.000 = 4,6 ms per sensor, atau 0,015 % dari interval 30 s.
- Clock rendah tidak merugikan apa pun.

### 8.2 Servo SG90

FAKTA, datasheet TowerPro SG90 (salinan: https://tams.informatik.uni-hamburg.de/lehre/2023ss/vorlesung/es/doc/sg90.pdf):

| Parameter | Nilai |
|---|---|
| Tegangan kerja | 4,8 V (~5 V) |
| Posisi tengah | pulsa 1,5 ms |
| Ujung | ~1 ms dan ~2 ms (±90°) |
| Dead band | 10 µs |
| Kecepatan | 0,1 s/60° |
| Torsi stall | 1,8 kgf·cm |
| Suhu kerja | 0 sampai 55 °C |
| Arus | **tidak dicantumkan** |

PERHITUNGAN:
- Gerak terjauh 180° butuh 3 × 0,1 s = 0,3 s tanpa beban. `servo_settle_ms = 600` memberi margin 2 kali.
- Resolusi: 180° / 1000 µs = 0,18° per µs. Dead band 10 µs ≈ 1,8°. Angka ini jauh lebih kecil dari lebar pancaran LED IR pada umumnya (cek datasheet LED yang dipakai), jadi resolusi servo bukan pembatas ketepatan arah.

PERTIMBANGAN ENGINEERING:
- **Batas default 1000 sampai 2000 µs.** Banyak SG90 di pasaran (termasuk tiruan) bisa bergerak lebih jauh. Tapi kalau dipaksa melewati batas mekanisnya, servo mentok, berdengung, dan menarik arus stall terus-menerus. Melebarkan batas hanya di P4: naikkan 50 µs per langkah, berhenti kalau terdengar dengung.
- **Urutan gerak:** set lebar pulsa target → tunggu 25 ms (PWM stabil satu periode lebih) → nyalakan `SERVO_EN` → tunggu `servo_settle_ms` → kirim IR → tunggu 200 ms → matikan `SERVO_EN` dan PWM. Saat adaptor lepas dan posisi tidak berubah, servo tidak digerakkan dan IR tetap dikirim. Servo tidak diberi daya saat diam, jadi tidak ada getaran atau arus diam. Bebannya hanya LED IR, sehingga gesekan gigi cukup menahan posisi. Lagi pula posisi selalu diset ulang sebelum setiap pengiriman.
- **Arus:** angka 0,7 A di anggaran daya tetap ASUMSI karena datasheet tidak mencantumkan arus. Multimeter tidak bisa menangkap arus puncak. Cara praktis: lihat apakah `E-SYS-RESET-BROWNOUT` muncul setelah sweep servo di Langkah 0 no. 8. Cara terukur: resistor shunt 0,1 Ω + osiloskop.
- **Cek versi 360°:** dalam keadaan mati, putar tanduknya pelan dengan tangan. Servo posisi akan mentok di sekitar 180°. Kalau bisa berputar terus, itu versi continuous, dan konsep pengarahan tidak bisa dipakai.

---

## 9. Kode kualitas

### 9.1 Kode `q` per sensor (angka bulat)

| q | Arti | Berlaku untuk |
|---|---|---|
| 0 | OK | SHT, MQ |
| 1 | OK setelah diulang | SHT, MQ |
| 2 | Tidak menjawab (NACK) | SHT |
| 3 | CRC salah | SHT |
| 4 | Error bus atau timeout | SHT, MQ (A) |
| 5 | Di luar rentang wajar | SHT, MQ (jenuh) |
| 6 | Tidak dikonfigurasi | SHT, MQ, grille |
| 7 | Modul MQ tidak bertegangan | MQ |
| 8 | Heater mati (MQ_EN = 0) | MQ |

### 9.2 Bendera record `rf` (bitmask)

| Bit | Nama | Arti |
|---|---|---|
| 0x01 | TIME_INVALID | `t_src = none` |
| 0x02 | SD_FAIL | Record sempat tertahan di antrean RAM karena SD gagal atau dicabut. Ditulis ke SD setelah kartu kembali (kecuali node reset atau mati sebelum itu) |
| 0x04 | SLOT_MISSED | Ada slot terlewat sebelum record ini |
| 0x08 | I2C_RECOVER | Pemulihan bus dijalankan di siklus ini |
| 0x10 | MQ_NOPWR | Semua kanal MQ di bawah `mq_off_mv` saat heater diperintah menyala |
| 0x20 | TIME_REALIGN | Jadwal disejajarkan ulang |
| 0x40 | ADAPTER_LOST | Adaptor terdeteksi lepas dari +5VA (A dengan `vmon=1`). Sejak v1.0.5 tidak lagi ditebak dari MQ_NOPWR, jadi B tidak pernah memasang bit ini |
| 0x80 | VH_OUT | +5VD di luar 5,0 ± 0,1 V saat heater menyala (A) |

---

## 10. Format data di SD

**File data.** `/DATA/YYYYMMDD.CSV` (tanggal UTC, saat jam valid) atau `/DATA/Bnnnn.CSV` (per boot, saat jam belum valid). Baris pertama komentar `#a03 sv=2 node=... hw=... boot=... fw=... cfg=...`, baris kedua header.

Kolom (A dan B memakai urutan yang sama, kolom yang tidak ada di varian dikosongkan supaya satu parser bisa membaca keduanya):

```
sv,node,room,hw,boot,seq,up_ms,lag_ms,epoch,t_src,rf,cfg,
t0,h0,q0,t1,h1,q1,t2,h2,q2,t3,h3,q3,
g1t,g1h,g1q,g2t,g2h,g2q,g3t,g3h,g3q,g4t,g4h,g4q,
heat_s,mq0_mv,mq0_sd,mq0_q,mq1_mv,mq1_sd,mq1_q,mq_gain,
v5d_mv,v5a_mv,crc
```

- B: `t2..q3` kosong dengan `q = 6`, `v5d_mv` dan `v5a_mv` kosong.
- `g1` sampai `g3` = grille milik `ac1` sampai `ac3`. Kosong dengan `q = 6` kalau tidak dikonfigurasi. Di B paling banyak dua yang terisi.
- `g4` = grille tambahan untuk AC milik node lain (A saja, label AC-nya di `meta`). Di B selalu kosong dengan `q = 6`. Kolom ini sengaja disiapkan sekarang supaya format data tidak berubah setelah tim BEMS dan ML memakainya.
- `lag_ms` = jitter yang dicatat node sendiri (lihat bagian 8).
- `mq_gain`: A = `pga4096`, B = `att12`.
- `crc` = CRC32 (heksadesimal 8 digit) dari seluruh teks baris sebelum kolom crc, termasuk koma terakhir.

**FILES.TXT** (`/DATA/FILES.TXT`): satu baris setiap kali file data dibuka, baru maupun dibuka ulang: `nama_file,offset_awal,boot,epoch`.

**Pointer kirim** (`/SYS/PTR.TXT` + `/SYS/PTR.BAK`): `nomor_entri_files,offset,generasi,nama_file,crc`. Ditulis bergantian ke dua file, dibaca yang generasinya terbaru dan CRC-nya valid. Pointer baru dipindah setelah PUBACK diterima. Pointer dimuat ulang setiap kali kartu di-mount (kartu bisa diganti saat dicabut). Kalau entri yang ditunjuk tidak ada di FILES.TXT atau namanya beda, atau kedua file rusak, pointer kembali ke awal dan muncul `E-SD-PTR-RESET`: semua record di kartu dikirim ulang (aman karena backend membuang duplikat, tapi memakan kuota). Tanpa aturan ini, pointer yang menunjuk entri yang sudah tidak ada membuat kirim ulang macet selamanya.

**Akhir entri.** Satu file bisa punya beberapa entri FILES.TXT (dibuka ulang setelah reboot di hari yang sama). Entri berakhir di `offset_awal` entri berikutnya dengan nama yang sama. Baris terpotong di akhir entri dilewati dan pembaca pindah ke entri berikutnya.

**EVENTS.LOG**: `boot,up_ms,epoch,t_src,tingkat,kode,detail`. Kode error hanya ditulis saat **berubah status** (muncul, hilang, atau berubah tingkat), tidak setiap siklus. `up_ms` dan `epoch` adalah waktu **kejadian**, bukan waktu tulis.

Penulisan sejak v1.0.4:
- Event yang terjadi sebelum nomor boot diketahui (config, SECRET.TXT) ditahan di RAM (maks 24) lalu ditulis dengan nomor boot yang benar. Sebelumnya tercatat `boot = 0`.
- Satu task penulis (`evlog`, prioritas 3) yang menulis dan fsync EVENTS.LOG. Task lain hanya menaruh baris di antrean RAM (48 baris), jadi sampler dan net tidak lagi tertahan fsync.
- Selama SD gagal atau dicabut aman, baris ditahan di antrean itu dan ditulis begitu kartu kembali. Kalau antrean penuh, baris tertua dibuang dan jumlahnya ditulis sebagai `EVENTS_DROPPED`.
- Sebelum restart yang disengaja (watchdog lunak, tombol BOOT 10 s, Langkah 0 sekali, `bootloop`), firmware menunggu antrean tertulis (maks 1 sampai 2 s).

**Nomor boot** (`/SYS/BOOT.TXT`: `node_id,boot,crc`):
- **Masalah di v2:** `boot_id` hanya disimpan di NVS. Kalau flash dihapus total (`idf.py erase-flash`, umum saat troubleshooting), `boot_id` kembali ke 1. Kunci dedup `(node, boot, seq)` lalu bertabrakan dengan data lama di database BEMS, dan data baru bisa dibuang sebagai duplikat tanpa ada yang sadar.
- **Aturan v3:**
  - Saat boot, baca NVS dan BOOT.TXT. Nilai dari BOOT.TXT hanya dipakai kalau `node_id`-nya sama dan CRC-nya valid, supaya kartu SD yang dipindah dari node lain tidak ikut terbawa.
  - `boot` = nilai terbesar dari keduanya + 1, ditulis ke keduanya sebelum record pertama.
  - Kalau keduanya kosong atau rusak: mulai dari 1 dan munculkan `E-SYS-BOOTID-RESET` (WARN), supaya tim BEMS tahu data boot ini bisa bertabrakan dengan data lama node yang sama.

**File lain:**
- `/SYS/SELFTEST.TXT`: hasil Langkah 0.
- `/SYS/COLOC.CSV`: P2.
- `/SYS/GRILLE.CSV`: P3.
- `/SYS/IRCAP/CAPnnn.TXT`: P1.
- `/IRCMD/<LIB>/<STATE>.TXT`: pustaka kode IR, misalnya `/IRCMD/DAIKIN/COOL_25.TXT`. Satu `<LIB>` per **model remote**, bukan per merek: dua AC semerek belum tentu memakai protokol IR yang sama. `<STATE>` = `OFF` atau `COOL_<10..35>`. Format file: baris `# a03 ir v1`, `carrier=<Hz>` (default 38000, rentang 20000 sampai 60000), `n=<jumlah>`, lalu durasi bertanda dalam µs (positif = ada carrier, negatif = jeda). TSOP tidak bisa mengukur carrier, jadi nilai 38000 adalah ASUMSI dan bisa diedit kalau AC tidak merespons. Saat merekam, frame dianggap selesai setelah 20 ms tanpa tepi; jeda antarframe yang lebih pendek tergabung dalam satu tangkapan, yang lebih panjang disambung lagi selama sunyi berikutnya < 150 ms. Jeda antarframe remote kalian BELUM DIKETAHUI, lihat hasil P1 (tangkapan yang konsisten `SAMA` 3 kali dan AC merespons putar ulang).
- `/CERT/CA.PEM`: CA broker, opsional.
- `/CERT/EAP_CA.PEM`: CA server RADIUS, untuk `eap_ca=sd`.
- `/SECRET.TXT`: sementara, dihapus setelah diimpor (6.1).

### 10.1 Fitur status AC untuk soft sensor (usulan, perlu persetujuan tim ML)

**Masalah.** Proposal bagian 8.1.4.5 menyebut input XGBoost mencakup "status AC" dan "setpoint terakhir". Di Mode 2 node tidak mengirim perintah, dan AC dioperasikan dengan remote, sehingga setpoint tidak diketahui node.

**Usulan: suhu grille sebagai fitur status AC, setpoint tidak dipakai.** PERTIMBANGAN ENGINEERING:
- Setpoint adalah perintah. Suhu grille adalah udara dingin yang benar-benar keluar. AC dengan setpoint sama bisa sedang mendinginkan penuh atau kompresornya berhenti karena ruangan sudah dingin. Yang memengaruhi sebaran suhu ruangan adalah yang kedua.
- Override manual (AC dimatikan atau diubah lewat remote) ikut tertangkap tanpa logbook.
- Fitur harus tersedia dengan arti yang sama saat training dan saat model dipakai. Suhu grille ada di Mode 2 dan Mode 3. Setpoint tidak ada di Mode 2.
- Kolom `g1t` sampai `g4t` sudah ada di setiap record, jadi usulan ini tidak menambah kode.

**Syarat dan batas:**
- Ini **berbeda dari proposal**. Perlu persetujuan tim ML, dan alasannya ditulis di laporan.
- Sensor grille harus di aliran udara **keluar** (kisi supply), bukan di lubang hisap. Ayunan swing bisa membuat pembacaan berayun. Perilakunya dilihat di P3.
- Kecepatan kipas AC ikut memengaruhi sebaran suhu, tapi hanya tercermin sebagian di suhu grille.
- **Variasikan operasi AC dengan sengaja selama kampanye data** (nyala, mati, beberapa setpoint, mengikuti jadwal sederhana lewat remote). Model hanya bisa dipercaya untuk kondisi yang pernah ada di data training. Kalau kontroler nanti memakai setpoint yang tidak pernah muncul selama pengambilan data, model sedang menebak di luar data.
- **AC6** (AC ketiga node B) tidak punya grille di B. Kalau kabel dari node A bisa mencapainya (tergantung denah, NEED DATA), pasang grillenya di kanal 7 node A (`gx_ch=7`, `gx_ac=AC6`).

---

## 11. Storage, Net, Aktuasi

Logikanya mengikuti flowchart rev1 bagian Storage, Net, dan Aktuasi, termasuk perbaikan no. 3, 4, 8 sampai 13. Parameter yang dikunci:

| Parameter | Nilai |
|---|---|
| Antrean sampler ke storage | 20 record |
| Antrean RAM saat SD gagal atau dicabut | 64 record (32 menit pada interval 30 s). Net mengirimnya lebih dulu dan hanya **menandai** entri yang sudah di-PUBACK. Storage menulis **semua** entri ke SD begitu kartu kembali, sebelum record baru, lalu menghapusnya (v1.0.4, perbaikan A1: sebelumnya net menghapus entri setelah PUBACK sehingga record itu tidak pernah masuk SD). Record yang sudah terkirim dari RAM diingat di ring live dan dilewati saat kirim ulang dari SD mencapainya. Kalau antrean penuh, entri tertua dibuang: sudah terkirim = `RAMQ_DROP_SENT` (WARN, data ada di broker tapi tidak di SD), belum terkirim = `REC_LOST` + `E-SD-RAMQ-DROP` |
| Percobaan mount ulang SD | tiap 30 s |
| Timeout PUBACK | 10 s |
| Simpan pointer | tiap 10 record, dan saat tersusul |
| Definisi live | `delay_s` tidak null dan ≤ 2 × `interval_s` |
| Jalur live | Selama kirim ulang belum sampai ujung data SD (misalnya setelah putus), setiap record baru yang sudah tersimpan di SD langsung dikirim sebagai live. Saat kirim ulang mencapai record itu, record dilewati (256 seq terakhir diingat per boot). Akibatnya urutan tiba tidak dijamin (kontrak bagian 3) |
| Cek tunggakan | `E-MQTT-BACKLOG` kalau record tertua yang belum terkirim berumur > 3600 s |
| Penolak duplikat perintah | 16 `id` terakhir (`queue_full` tidak dicatat, v1.0.5) |
| Verifikasi grille | baca tiap 5 s sampai `verify_window_s` |
| `E-GRILLE-ABSENT` | Hanya untuk grille yang dikonfigurasi tapi tidak terbaca. AC dengan `acN_grille=none` dicatat sekali di konsol saat mulai |
| Pengiriman IR | Berurutan karena LED cuma satu. Antrean perintah 8 (v1.0.5, sebelumnya 4). Kalau penuh: `rejected queue_full`, dijawab dari task `mqtt` lewat outbox esp-mqtt (`esp_mqtt_client_enqueue`, tidak menunggu jaringan) |
| Field perintah | Hanya `id`, `ts`, `power`, `mode`, `setpoint_c`, `expect`. Field lain: `rejected unsupported_field` + `field` (v1.0.5) |
| Verifikasi | Per AC, boleh berjalan bersamaan. `busy` hanya untuk AC yang sedang diverifikasi |
| Saat adaptor lepas | Servo tidak bisa bergerak. Perintah ke AC yang posisinya berbeda dari posisi servo terakhir ditolak `no_servo_power`. Sejak v1.0.5 hanya bisa terjadi di A dengan `vmon=1`: tanpa pemantau tegangan, adaptor dianggap ada |
| Urutan pemeriksaan perintah | (`queue_full` saat diterima) → `id` (`bad_format`, `bad_id`) → `unsupported_field` → isi field (`bad_format`) → `duplicate` → `time_invalid` → `stale` (± `cmd_ttl_s`) → `too_soon` → `busy` → `unsupported_state` → `aim_unset` → `no_servo_power` → kirim. `too_soon` sengaja sebelum `busy` supaya jawaban perintah yang terlalu rapat selalu sama |
| Verifikasi | Grille dibandingkan dengan nilai awalnya sendiri (`dT`). Median ruangan hanya untuk mendeteksi AC yang sudah dalam kondisi diminta (`sent_unverifiable`). `expect` harus searah `power` |

---

## 12. Health manager

- Setiap modul memanggil `health_raise(kode, detail)` dan `health_clear(kode)`. Health manager menyimpan daftar kode aktif, penghitung kemunculan, dan waktu pertama/terakhir muncul.
- Tingkat keseluruhan node = tingkat terburuk dari kode aktif: **FAIL > WARN > OK**. Kode INFO tidak menaikkan tingkat.
- Keluaran: konsol, EVENTS.LOG (hanya saat berubah status), field `worst` dan `err` di pesan status MQTT, topik `event`, dan pola LED.
- **Perubahan tingkat (v1.0.4).** Kalau kode yang sedang aktif berubah tingkat (misalnya kode Wi-Fi FAIL menjadi WARN setelah profil lain tersambung), event `raised` baru ditulis dengan tingkat baru dan detail `tingkat berubah ke ...`. Sebelumnya perubahan ini tidak tercatat, sehingga alat analisis menganggap FAIL masih aktif.
- **Antrean event MQTT (v1.0.4).** Aktif sejak boot di semua mode (32 pesan). Kalau penuh, firmware membuang menurut tiga tingkat: event biasa dibuang lebih dulu, lalu `REC_LOST`, `E-SD-RAMQ-DROP`, `TIME_SYNC`, dan paling akhir `BOOT`, semua `E-SYS-*`, `E-CFG-HW-MISMATCH`. Yang dibuang selalu yang tertua di tingkat terendah; kalau semua isi antrean lebih penting dari event baru, event baru yang dibuang. Dengan begitu `REC_LOST` yang berulang tiap slot saat gangguan lama tidak menggusur `BOOT`. Jumlah yang terbuang dikirim sebagai `EVENTS_DROPPED` setelah antrean kosong.
- **Restart MQTT macet (v1.0.4, C2).** Node restart (tercatat sebagai `E-SYS-RESET-WDT` dengan task `mqtt`) kalau semua ini benar: mode memakai MQTT, Wi-Fi tersambung, MQTT putus terus-menerus ≥ 60 menit, MQTT **pernah** tersambung di boot ini, penyebab terakhir bukan `E-MQTT-AUTH`, dan antrean RAM kosong. Syarat "pernah tersambung" mencegah restart berulang saat port diblokir atau broker mati, karena restart tidak menolong di kasus itu. 60 menit adalah ASUMSI.
- **Sisa stack (v1.0.4).** Baris status konsol tiap menit menampilkan sisa stack minimum tiap task yang diawasi dan supervisor (byte). Dasar untuk menilai ukuran stack setelah run panjang. Sejak v1.0.5 ikut `mqtt=` (task `mqtt_task` milik esp-mqtt, 7168 byte), karena ack `queue_full` dibentuk di task itu.
- **Safe mode:** kalau terjadi 3 reset tidak normal (PANIC, watchdog, brownout) dalam 10 menit, node menjalankan Mode 1 saja (tanpa Wi-Fi dan tanpa aktuasi) sampai daya benar-benar dicabut-pasang. Kode `E-SYS-SAFEMODE`. Tujuannya: kalau reset dipicu lonjakan arus Wi-Fi atau servo, pencatatan data tetap berjalan.
- Daftar kode lengkap: `KODE_ERROR.md`.

---

## 13. Langkah

Semua langkah dipilih lewat `run=` di CONFIG.TXT. Setiap boot selalu didahului **cek cepat** (config, SD, sensor yang dikonfigurasi menjawab, alasan reset). Cek cepat hanya mencatat error, tidak menghentikan node, kecuali `E-CFG-HW-MISMATCH`.

| Langkah | `run=` | Isi | Durasi | Keluaran |
|---|---|---|---|---|
| **0 Cek board** | selftest | Semua cek di 13.1, lalu ringkasan | 2 sampai 4 menit | Ringkasan di konsol, `/SYS/SELFTEST.TXT`, event MQTT kalau tersambung |
| **1 Mode 1 Logger** | logger | Sampler + Storage + Supervisor, Wi-Fi hanya untuk NTP | ≥ 24 jam untuk uji | `/DATA/*.CSV`, EVENTS.LOG |
| **2 Mode 2 Data + Upload** | node | Mode 1 + Net (EMQX) | Kampanye data | Data di broker dan backend |
| **3 Mode 3 Full** | full | Mode 2 + Aktuasi | Fase kontrol | `ack`, status AC |
| P1 Rekam IR | ircap | Tangkap tombol remote, bandingkan 3 tangkapan berurutan. v1.0.5: rincian per frame (durasi, simbol RMT, panjang, jeda, frame yang ditunggu), status DMA RX, jendela `ir_merge_ms` | Sesuai jumlah tombol | `/SYS/IRCAP/CAPnnn.TXT` |
| P2 Co-location SHT31 | coloc | Semua SHT31 diikat di satu titik, catat tiap 10 s, hitung selisih terhadap median | ≥ 75 menit (15 menit stabilisasi) | `/SYS/COLOC.CSV`, offset per sensor |
| P3 Karakterisasi grille | grille | Catat suhu tiap grille dan median ruangan tiap 5 s, ON/OFF AC manual | Beberapa siklus ON/OFF per AC | `/SYS/GRILLE.CSV` |
| Uji MQ | mqtest | Heater MQ ON (acuan) lalu OFF lalu ON lagi lewat MQ_EN, catat mV tiap kanal tiap 1 s, ringkasan per fase di konsol (13.3) | pre + off + on, default 13 menit | `/SYS/MQTEST.CSV` |
| P4 Arahkan servo | aim | Servo berpindah ke `acN_aim_us` tiap AC bergantian (5 s per posisi) sambil memancarkan pola IR uji yang terlihat di kamera HP. Tekan singkat BOOT = kirim OFF ke AC di posisi itu | Sampai sudut pas | Nilai `acN_aim_us` final, catatan uji AC semodel |

### 13.1 Isi Langkah 0

| No | Cek | Kode yang mungkin muncul |
|---|---|---|
| 1 | Chip, alasan reset terakhir, heap | E-SYS-RESET-*, E-SYS-HEAP-LOW |
| 2 | CONFIG.TXT terbaca, valid, hw cocok, node_id bukan default, tidak ada nilai `ISI-` | E-CFG-* |
| 3 | SD: mount, tulis-baca 64 KB, waktu fsync 20 kali, ruang kosong | E-SD-* |
| 4 | Bus I²C: level idle SDA/SCL sebelum init, scan, alamat asing. A: mux dan ADS1115. B: reset bus 2 lalu scan kedua bus. | E-I2C-*, E-ADS-MISSING |
| 5 | Setiap SHT31 yang dikonfigurasi (dan grille tiap AC, termasuk grille tambahan di A): soft reset, status register, 3 kali baca, CRC, rentang | E-SHT-*, E-GRILLE-ABSENT |
| 6 | Daya dan MQ. A: +5VD saat MQ_EN = 0 (harus < 0,5 V), +5VA, nyalakan heater, cek +5VD dalam 5,0 ± 0,1 V, cek kanal MQ naik di atas `mq_off_mv` dalam 60 s. B: kanal MQ dan skema kalibrasi ADC. Kalau adaptor tidak terpasang (misalnya hanya USB), bagian MQ dilewati dengan WARN. A dengan `vmon=1` dan kedua rel ~0 V (v1.0.4): heater dinyalakan 5 s; kalau MQ bertegangan berarti pembagi tidak ada (`E-PWR-VMON-ABSENT`), kalau tidak berarti adaptor lepas (`E-PWR-ADAPTER-LOST`, WARN). Sebelumnya selalu dianggap pembagi tidak ada. **Cek MQ OFF (v1.0.4, A dan B):** setelah kanal naik, MQ_EN dimatikan; setiap kanal yang tadi naik harus turun di bawah `mq_off_mv` dalam 10 s (ASUMSI), kalau tidak `E-PWR-MQ-STUCK-ON` (FAIL). Di hardware B saat ini hasil yang diharapkan adalah FAIL (handover 8.2) | E-PWR-*, E-MQ-*, E-ADC-CALI |
| 7 | IR: level idle TSOP, loopback lewat pantulan kertas putih (kalau `ir_loopback=1`) | E-IR-* |
| 8 | Servo (kalau `servo=1` dan adaptor terpasang): bergerak ke tiap `acN_aim_us` (yang kosong memakai posisi sementara P4, v1.0.4) lalu kembali ke tengah. `acN_aim_us` yang masih kosong (dengan `ac_count` > 1) = WARN | E-ACT-SERVO-NOPWR, E-ACT-AIM-UNSET, reset brownout terdeteksi di boot berikutnya |
| 9 | Jaringan. **Selalu:** pindai Wi-Fi dan tampilkan maksimal 15 jaringan terkuat yang terlihat dari posisi node: SSID, RSSI, kanal, jenis keamanan (open, WPA2-PSK, WPA2/WPA3-Enterprise, dan seterusnya). Jaringan "open" bisa saja captive portal. Lalu **untuk setiap profil yang diisi, bergiliran**: jenis (`psk`/`eap`, metode EAP, cara verifikasi server), terlihat atau tidak, Wi-Fi, IP, RSSI, cek captive portal, NTP (harus ada sinkron NTP **baru** lewat profil itu sendiri dalam 30 s; kalau tidak, dicatat ada atau tidaknya cadangan HTTP Date), lalu kalau `mqtt_uri` diisi: DNS, TCP ke port 8883, handshake TLS, CONNECT MQTT, publish uji QoS 1 dan ukur waktu PUBACK. Profil cadangan yang tidak terlihat dari posisi node = WARN | E-WIFI-*, E-WIFI-EAP-*, E-TIME-*, E-MQTT-* |
| 10 | Ringkasan: tabel semua cek dengan PASS/WARN/FAIL dan kode | |

Cek no. 9 sekaligus menjawab pertanyaan "apakah port 8883 terbuka dari Wi-Fi ruang uji", langsung dari node.

### 13.2 Kriteria lulus

| Langkah | PASS kalau |
|---|---|
| 0 | Tidak ada FAIL. WARN yang boleh: adaptor tidak terpasang saat uji di USB, `E-MQ-WARMUP`, `E-WIFI-NOSSID` untuk node yang memang tanpa jaringan, `E-TIME-HTTP` kalau NTP memang diblokir jaringan, `E-WIFI-EAP-NOVERIFY` hanya kalau keputusan memakai `eap_ca=none` sudah dicatat di logbook beserta alasannya |
| P2 | Selisih tiap sensor terhadap median ≤ 0,4 °C dan ≤ 4 %RH (ASUMSI: sekitar 2 kali akurasi tipikal SHT31, cek datasheet). Offset dicatat untuk analisis, tidak diterapkan di node |
| 1 | ≥ 24 jam, kelengkapan slot ≥ 99,5% (ASUMSI), tidak ada reset tidak normal, laju gagal akhir I²C < 0,1% per kanal (ASUMSI), tidak ada FAIL aktif di akhir. Dinilai per run (satu boot, atau beberapa boot yang dipilih dengan `cek_data.py --boot`), bukan dari rentang seluruh kartu |
| 2 | ≥ 24 jam tersambung, 100% record SD ada di penerima (`cek_sd_vs_mqtt.py`), `delay_s` record live persentil 95 < 2 × interval, tidak ada FAIL MQTT yang bertahan > 10 menit |
| P1 | 3 tangkapan tombol yang sama identik dalam toleransi, AC merespons kode yang diputar ulang (diamati manual) |
| P4 | LED IR (dilihat lewat kamera HP) tepat mengarah ke penerima IR tiap AC, dan kode OFF dari tiap posisi hanya direspons AC target |
| P3 | Untuk setiap ON, suhu grille turun ≥ `verify_delta_c` dalam `verify_window_s` pada 5 dari 5 percobaan. Ambang dipilih dengan margin dari data. **Usulan v1.0.4 (PERTIMBANGAN ENGINEERING, perlu disepakati):** kelulusan dihitung dengan uji leave-one-out (`analisis_grille.py`: ambang dipilih dari kejadian lain lalu diuji ke kejadian yang ditinggalkan), dan kejadian OFF ikut diuji (minimal 5 ON dan 5 OFF), karena firmware memakai ambang dan jendela yang sama untuk verifikasi OFF. Tanpa leave-one-out, "5 dari 5" pasti tercapai karena ambang = 0,5 × perubahan terkecil dari kejadian yang sama |
| 3 | Urutan uji `kirim_perintah.py` memberi hasil yang diharapkan (lihat panduan), dan status `confirmed` cocok dengan kondisi AC yang diamati |

---

### 13.3 Uji heater MQ135 (`run=mqtest`)

Tujuan: membuktikan bahwa MQ_EN benar-benar memutus +5VD (modul MQ mati total) dan mengukur respons keluaran setelah heater dinyalakan lagi. Ini uji sekali jalan, bukan mode logging: tidak ada Net, tidak ada record `/DATA`, Wi-Fi tidak dipakai.

| Fase | Heater | Default | Yang diukur |
|---|---|---|---|
| PRE | ON | 60 s | Nilai acuan sebelum dimatikan |
| OFF | OFF | 120 s | Waktu sampai keluaran < `mq_off_mv`. Kalau tidak pernah turun: MQ_EN tidak memutus +5VD atau ada backfeed (cek S1) |
| ON | ON | 600 s | Waktu sampai keluaran > `mq_off_mv`, t90 (90 % nilai akhir fase) |

Format `/SYS/MQTEST.CSV`: baris judul kolom `t_s,up_ms,epoch,fase,heater,mq0_mv,mq0_sd,mq0_q,mq1_mv,mq1_sd,mq1_q,v5d_mv,v5a_mv` sekali saat file dibuat, lalu satu baris komentar `# mqtest node=... hw=... pre=... off=... on=... samples=... off_mv=...` setiap uji dimulai. File ditambah (append), tidak ditimpa. `mqN_q` adalah kode kualitas numerik (bagian 9). `v5d_mv`/`v5a_mv` hanya terisi di A dengan `vmon=1`. `epoch` 0 karena tanpa sinkron waktu. Setelah fase terakhir heater dimatikan dan node diam sampai RST.

Batasan yang harus dicatat saat menafsirkan:
- PERTIMBANGAN ENGINEERING: fase PRE bukan acuan stabil kalau node baru saja dinyalakan, karena heater baru panas sejak boot. Keluaran MQ135 dingin biasanya melonjak lalu turun pelan; proposal memakai pemanasan 24 jam (`mq_warmup_s`). Untuk acuan yang berarti, jalankan setelah node menyala lama di `logger`, atau perpanjang `mqtest_pre_s`.
- t90 di konsol memakai sampel terakhir fase dan hanya 600 s pertama fase ON; `analisis_mqtest.py` memakai rata-rata 60 s terakhir. Keduanya mengukur pemulihan jangka pendek, bukan kestabilan baseline.
- Nilai adalah mV di pin ADC (setelah pembagi modul), bukan Rs/R0 atau ppm.
- Mematikan heater mereset hitungan pemanasan secara fisik. Jangan menjalankan uji ini di tengah kampanye data.

Kriteria lulus (usulan): kedua kanal turun di bawah `mq_off_mv` dalam ≤ 10 s setelah OFF (ASUMSI: kapasitor modul dikosongkan oleh beban pembagi; tetapkan dari data), dan kembali di atas `mq_off_mv` setelah ON.

### 13.4 Uji diagnostik pilihan (`run=diag`)

Tujuan: kumpulan uji opsional untuk masalah yang masih terbuka, dijalankan tanpa flash ulang. Langkah dipilih di `diag_steps=` (dipisah koma). Langkah yang tidak ditulis dilewati. Kalau `diag_steps` kosong, konsol menampilkan daftar langkah dan node diam. Bukan mode logging: tidak ada record `/DATA`, tidak ada Net.

Urutan jalan selalu tetap, tidak mengikuti urutan penulisan: `bootloop`, `mqoff`, `adcnoise`, `servooff`, `ir`, `ports`, `eapreason`, `brownout`. Alasannya: langkah yang menyalakan servo, Wi-Fi, atau beban penuh tidak boleh mendahului langkah yang butuh kondisi diam.

| Langkah | Isi | Hasil | Menjawab |
|---|---|---|---|
| `bootloop` | Setiap boot: catat alasan reset, keadaan bus I²C saat init (B: SDA2 sebelum dan sesudah reset bus 2), bacaan pertama dan kedua tiap SHT31. Lalu restart software otomatis (`diag_auto_restart=1`) atau menunggu RST/cabut daya manual, sampai `diag_reboots` boot. Langkah lain baru jalan setelah semua boot tercatat | `/SYS/DIAG_BOOT.CSV`, status `/SYS/DIAG_BOOT.ST` (hapus untuk mengulang). PASS kalau tidak ada bacaan gagal | Uji T2 panduan B |
| `mqoff` | Heater ON 20 s (acuan, rata-rata 10 s terakhir), lalu MQ_EN=0 selama `diag_hold_s` (minimal 20 s) sambil konsol menampilkan titik ukur multimeter | `/SYS/DIAG_MQ.CSV` tiap detik. FAIL kalau ada kanal tidak turun di bawah `mq_off_mv` dalam 10 s (ASUMSI, sama dengan 13.3). Kalau PASS: usulan `mq_off_mv` = lantai OFF + 1/3 celah ke acuan ON (ASUMSI), WARN kalau celah < 30 mV | Handover 8.2, tugas 11 dan 12 |
| `adcnoise` | Untuk N = 1, 4, 8, 16, 32, 64, 128: 20 bacaan per kanal, hitung simpangan baku antarbacaan dan rata-rata sd dalam bacaan, serta waktu per bacaan | Tabel di DIAG.TXT. Usulan N terkecil dengan simpangan antarbacaan ≤ 1,25 × nilai di N=128 (ASUMSI aturan pilih) | `mq_samples` (NEED DATA) |
| `servooff` | SERVO_EN=0 dan PWM LOW ditahan `diag_hold_s` untuk diukur. Kalau `servo=1`: servo dinyalakan di tengah 5 s lalu disapu min, maks, tengah | UKUR (dicatat pengguna) | Servo berdengung saat EN=0 |
| `ir` | Loopback IR 20 kali | PASS ≥ 18/20 | Kerja IR TX/RX |
| `ports` | Untuk setiap profil Wi-Fi: sambung, DNS host broker, TCP ke `diag_ports` (default 8883, 8084, 443, batas 5 s), satu permintaan SNTP langsung ke `ntp_server` dan `ntp_server2` (UDP 123, batas 3 s), HTTP `generate_204` | PASS kalau 8883 terbuka. WARN kalau 8883 tertutup tapi port lain terbuka (MQTT lewat `wss://` butuh perubahan firmware). FAIL kalau semua tertutup | Port dari UGM-Secure |
| `eapreason` | Login profil `eap` dua kali (jeda 15 s) dengan username **palsu** `diag_eap_user` dan password palsu. Identitas luar memakai domain dari `eap_anon`. Kalau `diag_eap_user` sama dengan `eap_user`, uji dibatalkan | PASS kalau kode alasan dikenali `reason_is_auth` (pelindung akun SSO aktif). FAIL kalau tidak, dengan angkanya | Tugas 13, kode alasan password salah |
| `brownout` | Beban bersamaan selama `diag_load_s`: Wi-Fi (HTTP berulang kalau tersambung, pindai aktif kalau tidak), sapuan servo terus-menerus, burst IR, heater ON. Penanda `/SYS/DIAG_BO.ST` ditulis sebelum mulai | PASS kalau selesai tanpa reset. Kalau node reset, boot berikutnya melaporkan FAIL (reset BROWNOUT) atau WARN (reset lain) | Arus puncak servo dan Wi-Fi (NEED DATA) |

Kunci CONFIG.TXT (tidak masuk hash cfg sejak v1.0.4; di v1.0.3 hanya masuk saat `run=diag`):

| Kunci | Default | Rentang | Keterangan |
|---|---|---|---|
| `diag_steps` | kosong | daftar langkah | Dipisah koma |
| `diag_hold_s` | 60 | 10 sampai 600 | Lama menahan kondisi untuk diukur (mqoff memakai minimal 20 s) |
| `diag_load_s` | 30 | 10 sampai 300 | Lama beban penuh di `brownout` |
| `diag_ports` | 8883,8084,443 | daftar port | Port TCP yang dicoba di `ports` |
| `diag_eap_user` | a03-diag-tidak-ada | 3 sampai 31 karakter `[A-Za-z0-9_-]` | Username palsu untuk `eapreason`. Pakai nama yang pasti tidak ada |
| `diag_reboots` | 20 | 2 sampai 100 | Jumlah boot yang dicatat `bootloop` |
| `diag_auto_restart` | 1 | 0, 1 | 0 = tunggu RST atau cabut daya manual (untuk uji T2 jenis reset lain) |

Semua hasil ditambahkan ke `/SYS/DIAG.TXT` (append, satu blok per jalan), baris demi baris, sehingga tetap ada walaupun node reset di tengah uji. Di akhir, heater dan servo dimatikan dan node diam sampai RST.

Batasan:
- Firmware tidak bisa mengukur tegangan rel di varian B (tidak ada pemantau). Hasil `UKUR` harus diisi dari multimeter dan dicatat di logbook.
- `eapreason` tetap menghasilkan login gagal di server RADIUS, tapi untuk username yang tidak ada, bukan akun asli. Jalankan sekali, bukan berulang.
- `adcnoise` mengukur derau jangka pendek. Keluaran MQ135 masih bergeser selama pemanasan, jadi angka final diambil setelah node menyala lama.
- `brownout` dengan USB saja tidak bermakna untuk deploy. Jalankan dengan sumber daya yang sama seperti saat deploy.

## 14. Perbedaan A dan B (ringkas)

| | A | B |
|---|---|---|
| SHT31 ruangan | 4, mux kanal 0 sampai 3 | 2, bus 1 dan bus 2 |
| Grille | maksimal 3: mux kanal 4 sampai 6, 0x44, ditambah 1 grille tambahan di kanal 7 | maksimal 2: 0x45 di bus 1 dan bus 2 |
| Pin penanda sampling | GP2 (opsional) | tidak ada, hanya `lag_ms` |
| Clock I²C default | 50 kHz | 20 kHz (grille menumpang di bus sensor ruangan) |
| MQ | ADS1115 A0, A1 | ADC1 GP2, GP3 |
| Pemantau tegangan | +5VD (A2), +5VA (A3) | tidak ada |
| Deteksi adaptor lepas | dari +5VA kalau `vmon=1` dan pembagi terpasang, selain itu tidak ada (v1.0.5) | tidak ada (v1.0.5; sebelumnya tebakan dari MQ_NOPWR) |
| Pin SD | MISO 7, CS 10, SCK 9, MOSI 8 | MISO 10, CS 7, SCK 8, MOSI 9 (sesuai skematik B; disarankan disamakan dengan A sebelum PCB dipesan) |
| Risiko khusus | Satu bus untuk semua sensor | Log ROM di GPIO43 (SDA2), perlu uji T1 sampai T4 |

---

## 15. Belum diputuskan atau butuh data

| Hal | Status |
|---|---|
| Kontrak MQTT disepakati tim BEMS | Firmware mengikuti `KONTRAK_MQTT_v2.md`. Pengguna akan mengabari kalau ada perubahan. Nama topik dan field dikumpulkan di `core/contract.h` supaya perubahan murah |
| Jaringan saat deploy | DIPUTUSKAN: profil 1 UGM-Secure, profil 2 hotspot HP (opsional), berpindah otomatis (6.3). Sebelum deploy: uji dari laptop di UGM-Secure (MQTTX ke port 8883, NTP). Langkah 0 menguji sampai MQTT dari posisi node |
| RTC DS3231 | DIPUTUSKAN: tidak dipakai. Bisa ditambah nanti kalau Mode 1 harus jalan tanpa Wi-Fi (bagian 7.1) |
| Aturan penguncian akun SSO setelah gagal login berulang | BELUM DIKETAHUI. Firmware menganggapnya ada (`E-WIFI-EAP-PAUSE`) |
| CA server RADIUS UGM-Secure | NEED DATA, **syarat deploy** karena UGM-Secure jaringan utama (6.3) |
| Aturan UGM soal akun SSO untuk perangkat, batas perangkat per akun | BELUM DIKETAHUI, tanyakan ke DTI |
| Fitur status AC untuk soft sensor (suhu grille, tanpa setpoint) | USULAN, perlu persetujuan tim ML (10.1) |
| Grille AC6 lewat kanal 7 node A | NEED DATA (denah dan panjang kabel) |
| Daftar setpoint di pustaka IR | DITUNDA bersama desain kontrol (FSM + PID). Menambah state cukup dengan merekam lagi di P1, tanpa ubah kode |
| Casing node (ventilasi MQ135, panas heater sekitar 1,3 W, akses BOOT/RST/SD, LED terlihat) | BELUM |
| Arus puncak servo SG90 | NEED DATA (datasheet tidak mencantumkan). Anggaran daya memakai ASUMSI 0,7 A |
| OTA | DIPUTUSKAN: tidak ada. Flash ulang lewat USB |
| Pembagi +5VD/+5VA ke ADS1115 A2/A3 (kabel tambahan di PCB bolong) | BELUM. Fitur bisa dimatikan lewat config |
| Header grille tambahan (A: kanal 4 sampai 6, B: 0x45 di tiap bus) dan pull-up kabel panjang | BELUM dirakit |
| Pin SD B | DIPUTUSKAN: mengikuti skematik B terbaru |
| Denah: posisi 6 AC, posisi node, panjang kabel | NEED DATA (kabel grille sekitar 5 m) |
| Merek dan model tiap AC | NEED DATA (Daikin dan Panasonic, model belum diketahui) |
| AC semodel ikut merespons IR yang diarahkan ke AC lain | NEED DATA, diuji di P4 |
| Kabel I²C 5 m | Bukti awal: beberapa jam tanpa kegagalan terlihat. Lulus resmi di L1, lihat 8.1 |
| Meter daya AC | DITUNDA, tidak ada akses ke kabel |
| Sumber drop tegangan heater (4,6 V terukur) | NEED DATA (pengukuran V1 sampai V4) |
| Nilai `mq_samples`, `verify_delta_c`, `verify_window_s` | NEED DATA |
| Jenis LED di GPIO48 SuperMini (WS2812 atau LED biasa) | BELUM DIKETAHUI. Jenisnya tidak bisa dideteksi otomatis, jadi dipilih lewat `led=` dan dicek dengan mata di Langkah 0 |
| Batas antrean sesi persisten di EMQX Serverless | BELUM DIKETAHUI, diuji di lampiran uji ketahanan |
| Ambang dan durasi baru v1.0.4: `E-WIFI-WEAK` (-75/-72 dBm, 5 menit, 10 menit), restart MQTT macet 60 menit, cek MQ OFF 10 s, ukuran coredump 64 KB | ASUMSI, dinilai dari run L1/L2 dan `run=diag` |
| Perubahan aturan hash cfg dan perilaku event (`KONTRAK_MQTT_v2.md` rev e) | Perlu dikabarkan ke tim BEMS. Struktur payload dan topik tidak berubah |
