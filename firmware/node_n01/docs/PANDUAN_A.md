# Panduan Node A-03 · Varian A

Varian A = **PCA9548A + ADS1115**: 4 SHT31 lewat mux di GPIO4/5, 2 MQ135 di ADS1115, pemantau +5VD dan +5VA. Zip: `a03fw_A`. Target ESP-IDF v6.1.

Versi 2.6 (27 Oktober 2026). Status: firmware v1.0.5 (v1.0.4 + R0, R1, R2, F7, F1, F9, daftar di `PERUBAHAN.md`). v1.0.5 sudah dikompilasi dengan ESP-IDF v6.1 untuk A dan B tanpa warning dan logikanya diuji di host, tapi **belum diuji di hardware**. Uji penerimaan v1.0.5 ada di `PERUBAHAN.md` bagian "Cara menguji di hardware". Kalau build di laptop gagal, laporkan beserta log-nya. Detail teknis ada di `SPESIFIKASI_FIRMWARE.md`, arti setiap kode error ada di `KODE_ERROR.md`.

## Urutan kerja

```
Persiapan → Flash → Langkah 0 Cek board → P2 Co-location → Langkah 1 Mode 1 → Langkah 2 Mode 2
                                       └→ P1 Rekam IR → P4 Arahkan servo → P3 Grille → Langkah 3 Mode 3
                                                                       ↓
                                                            Deploy dengan adaptor
```

Semua langkah dipilih dengan baris `run=` di `CONFIG.TXT`. Ganti langkah cukup dengan mengedit kartu SD, tanpa flash ulang.

| Langkah | `run=` | Untuk apa |
|---|---|---|
| 0 Cek board | `selftest` | Memastikan semua hardware dan jaringan siap |
| P2 Co-location | `coloc` | Mengukur selisih antar SHT31 sebelum dipasang |
| 1 Mode 1 Logger | `logger` | Uji keandalan pencatatan 24 jam, survei tanpa broker |
| 2 Mode 2 Data + Upload | `node` | Kampanye data untuk soft sensor dan okupansi |
| P1 Rekam IR | `ircap` | Merekam kode remote AC per merek |
| P4 Arahkan servo | `aim` | Menetapkan sudut servo untuk tiap AC, dan menguji AC semodel ikut merespons |
| P3 Grille | `grille` | Menentukan ambang verifikasi AC |
| 3 Mode 3 Full | `full` | Sistem kontrol |

---

## 1. Persiapan

**Hardware**
- [ ] Node varian A terakit, sudah lulus pengecekan visual (tidak ada short di rail).
- [ ] 4 SHT31 dengan kabel sepanjang rencana pemasangan. Pin ADR ke GND (alamat 0x44).
- [ ] 2 MQ135 di J11 dan J12.
- [ ] **Revisi skematik A** (kalau mau memakai pemantau tegangan): pembagi 22k/33k dari +5VD ke ADS1115 A2, dan dari +5VA ke A3. Default `vmon=0`; isi `vmon=1` hanya setelah pembagi dipasang. Tanpa pemantau, adaptor lepas ditebak dari MQ (baru terdeteksi sekitar 60 s, seperti varian B).
- [ ] Untuk Mode 3: LED IR J16 terpasang di lengan servo (J15) supaya bisa diarahkan ke ketiga AC, TSOP U7, dan **satu SHT31 grille per AC** di header tambahan kanal mux 4, 5, 6.
- [ ] Servo SG90: pastikan versi **posisi 180°**, bukan versi 360°. Dalam keadaan mati, putar tanduknya pelan dengan tangan: harus mentok di sekitar 180°.
- [ ] **Kabel sensor 5 m:** pakai kabel terpilin, misalnya UTP Cat5e (pasangan SDA+GND, SCL+GND, 3V3+GND). Tambah pull-up 3,3 kΩ ke +3V3 di SDA dan SCL **di sisi node** untuk setiap kanal berkabel panjang. Dasar perhitungannya di spesifikasi bagian 8.1.
- [ ] Kartu microSD, format FAT32.
- [ ] Adaptor 5 V. PERHITUNGAN dengan 2 MQ: normal sekitar 1 A, terburuk sekitar 2,6 A (heater 0,28 A dihitung dari RH = 33 Ω; pengisian baterai sampai 1 A, masukan MT3608 sekitar 0,64 A, dan servo sekitar 0,7 A adalah ASUMSI yang perlu dicek di modul dan datasheet kalian). Pakai adaptor **minimal 3 A**.
- [ ] Baterai 18650 terproteksi, terisi.
- [ ] Multimeter. Kabel USB data. Kabel USB **tanpa VBUS** kalau perlu memantau serial saat adaptor terpasang.

**Cek daya sebelum flash (wajib sekali per board)**
1. **Backfeed USB (S1):** multimeter mode dioda antara VBUS USB dan pin 5V SuperMini, dua arah. Kalau terbaca ~0 Ω dua arah, **jangan pernah** menyambung USB bersamaan dengan adaptor atau baterai.
2. **Tegangan heater:** nyalakan heater 10 menit, lalu ukur V1 sampai V4 (adaptor tanpa beban, J1, source/drain/gate Q4, VCC ke GND tiap modul MQ). Target +5VD di modul 5,0 ± 0,1 V.

**Software dan akun**
- [ ] ESP-IDF v6.1 di laptop, target esp32s3.
- [ ] Python 3.10 atau lebih baru, `pip install paho-mqtt` (untuk skrip di `tools/`).
- [ ] MQTTX (desktop) untuk memantau broker.
- [ ] Deployment EMQX: alamat (hostname), port 8883, **username/password khusus node ini**.
- [ ] Jaringan Wi-Fi 2,4 GHz. Node bisa menyimpan **dua profil** dan otomatis memakai yang tersedia (profil 1 dulu, lalu profil 2). **Diputuskan: profil 1 UGM-Secure, profil 2 hotspot HP (opsional).**
  - **Profil 1, Enterprise:** UGM-Secure (EAP-TTLS, tahap 2 PAP menurut tutorial DTI). Butuh username, password, dan **sertifikat CA server RADIUS** (spesifikasi bagian 6.2). **CA ini syarat deploy**: caranya ada di spesifikasi bagian 6.3.
  - **Profil 2, PSK:** hotspot HP. Berguna untuk uji meja sebelum CA didapat, dan untuk darurat. Di deploy hanya terpakai kalau HP-nya ada di ruangan.
  - **Tidak didukung:** jaringan dengan login lewat halaman web (captive portal), misalnya UGM-Hotspot.
  - Cara cepat tahu pilihan yang ada: di ruang AC, lihat daftar Wi-Fi di HP. Setelah node bisa di-flash, Langkah 0 menampilkan daftar jaringan yang terlihat **dari posisi node**, lengkap dengan kekuatan sinyal dan jenis keamanannya.
- [ ] **Uji jaringan dari laptop dulu (10 menit), di UGM-Secure:** MQTTX tersambung ke EMQX port 8883, dan jam laptop bisa sinkron NTP. Kalau port 8883 diblokir, selesaikan dulu sebelum Mode 2.

---

## 2. Wiring varian A

| Fungsi | Komponen | Pin ESP32-S3 | Catatan |
|---|---|---|---|
| I²C | SDA, SCL | GP4, GP5 | Ke PCA9548A dan ADS1115 |
| SHT31 ruangan 0 sampai 3 | J3, J4, J5, J6 | lewat mux kanal 0 sampai 3 | Konektor: 1 = +3V3, 2 = GND, 3 = SCx, 4 = SDx |
| SHT31 grille AC ke-1 sampai 3 | header tambahan | mux kanal 4, 5, 6 | Alamat 0x44. Kabel terpilin + pull-up 3,3 kΩ |
| SHT31 grille tambahan (opsional) | header tambahan | mux kanal 7 | Untuk AC milik node B yang tidak punya grille (misalnya AC6), kalau kabel sampai. `gx_ch=7`, `gx_ac=AC6` |
| MQ135 #0, #1 | J11, J12 | ADS1115 A0, A1 | Daya modul dari +5VD, keluaran lewat pembagi 22k/33k |
| Pemantau +5VD, +5VA | pembagi 22k/33k | ADS1115 A2, A3 | Usulan revisi, menggantikan J13/J14 |
| Heater MQ | Q4/Q5 | GP6 (MQ_EN) | HIGH = heater menyala |
| microSD | U4 | CS GP10, MISO GP7, SCK GP9, MOSI GP8 | VCC modul dari +5V |
| IR TX | Q1, J16 | GP13 | |
| IR RX | U7 TSOP | GP1 | |
| Servo pengarah IR | J15 | PWM GP11, EN GP12 | Menggerakkan LED IR ke AC target (`servo=1`) |
| Penanda sampling (opsional) | kaki GP2 SuperMini | GP2 | Probe logic analyzer dijepit langsung, tanpa solder tambahan. `mark=1` |
| LED status | onboard | GP48 | |
| Tombol | BOOT onboard | GP0 | Tahan 3 s = aman cabut SD |

---

## 3. Siapkan kartu SD

Salin isi folder `sd_template/` ke akar kartu (FAT32). Isi `CONFIG.TXT`: **ganti semua nilai yang mengandung `ISI-`**, atau kosongkan kuncinya kalau tidak dipakai. Selama masih ada `ISI-`, node menyalakan `E-CFG-PLACEHOLDER` (WARN). Komentar hanya boleh di baris sendiri (diawali `#`), tidak di belakang nilai. File dari Notepad (BOM, akhir baris CRLF) terbaca normal.

Isi `sd_template/CONFIG.TXT` varian A:

```
# CONFIG.TXT node A-03 varian A (PCA9548A + ADS1115)
# Aturan: satu kunci per baris, format kunci=nilai. Komentar hanya di baris sendiri (diawali #).
# Nilai yang mengandung ISI- wajib diganti. Selama masih ada, node menyalakan E-CFG-PLACEHOLDER (WARN).
# Kunci yang tidak dipakai boleh dikosongkan. Arti setiap kunci: SPESIFIKASI_FIRMWARE.md bagian 5.

hw=A
node_id=ISI-N01
room_id=room1
# selftest | coloc | logger | node | ircap | aim | grille | full
run=selftest
interval_s=30

# ---- sensor ruangan (label lokasi masuk ke meta, maksimal 39 karakter) ----
loc_t0=ISI-POSISI-SENSOR-0
loc_t1=ISI-POSISI-SENSOR-1
loc_t2=ISI-POSISI-SENSOR-2
loc_t3=ISI-POSISI-SENSOR-3
loc_mq0=ISI-POSISI-MQ-0
loc_mq1=ISI-POSISI-MQ-1
# bit 0..3 = SHT31 kanal mux 0..3 yang terpasang
sht_mask=0x0F

i2c_hz=50000
grille_hz=50000
grille_addr=0x44
# grille tambahan di kanal mux 7 untuk AC milik node lain (contoh gx_ch=7 dan gx_ac=AC6), none kalau tidak ada
gx_ch=none
gx_ac=

mq_samples=32
mq_off_mv=50
mq_warmup_s=86400
# pemantau +5VD/+5VA lewat pembagi 22k/33k ke ADS1115 A2/A3 (revisi skematik). Isi 1 HANYA setelah
# pembagi dipasang: input ADS yang mengambang bisa terbaca berapa saja.
vmon=0

# ---- Wi-Fi profil 1: UGM-Secure (utama) ----
wifi1_auth=eap
wifi1_ssid=UGM-Secure
eap_method=ttls
eap_phase2=pap
eap_anon=ISI-EMAIL-UGM
eap_user=ISI-USERNAME-TANPA-DOMAIN
# sd = /CERT/EAP_CA.PEM (syarat deploy). none = server tidak diverifikasi (hanya uji, selalu WARN)
eap_ca=sd
# opsional, nama server RADIUS dari sertifikat (CN/SAN). Kosongkan kalau belum tahu.
eap_domain=
# eap_pass JANGAN ditulis di sini. Tulis di SECRET.TXT (lihat SECRET_CONTOH.TXT)

# ---- Wi-Fi profil 2: hotspot HP (opsional, kosongkan wifi2_ssid kalau tidak dipakai) ----
wifi2_auth=psk
wifi2_ssid=ISI-NAMA-HOTSPOT-HP
# password hotspot sebaiknya di SECRET.TXT (wifi2_pass=...)
wifi2_pass=
wifi_min_rssi=-80
ntp_server=pool.ntp.org
ntp_server2=time.google.com

# ---- MQTT (EMQX, TLS port 8883) ----
mqtt_uri=mqtts://ISI-ALAMAT-DEPLOYMENT-EMQX:8883
mqtt_user=ISI-N01
# password EMQX sebaiknya di SECRET.TXT (mqtt_pass=...)
mqtt_pass=
# bundle = CA publik bawaan firmware. sd = /CERT/CA.PEM
mqtt_ca=bundle
topic_prefix=bems
status_s=300
replay_rate=5

# ---- AC dan aktuator (Mode 3). Pemetaan di bawah hanya contoh, sesuaikan dengan denah. ----
# acN_lib = nama folder di /IRCMD/. acN_grille = kanal mux 4..7 atau none (tidak boleh sama dengan gx_ch).
# acN_aim_us dikosongkan sampai ditetapkan di P4 (run=aim).
ac_count=3
ac1_id=AC1
ac1_lib=DAIKIN
ac1_aim_us=
ac1_grille=4
loc_ac1=ISI-POSISI-AC1
ac2_id=AC2
ac2_lib=DAIKIN
ac2_aim_us=
ac2_grille=5
loc_ac2=ISI-POSISI-AC2
ac3_id=AC3
ac3_lib=PANASONIC
ac3_aim_us=
ac3_grille=6
loc_ac3=ISI-POSISI-AC3

servo=1
servo_min_us=1000
servo_max_us=2000
servo_settle_ms=600
cmd_min_gap_s=60
cmd_ttl_s=30
# nilai awal ASUMSI, ganti dengan hasil P3 (tools/analisis_grille.py)
verify_delta_c=3.0
verify_window_s=300

# ws2812 | plain | off
led=ws2812
ir_loopback=1
# pulsa penanda sampling di GP2 untuk logic analyzer
mark=0
```

`node_id` harus unik di semua node. Setiap node punya kredensial EMQX sendiri. Pemetaan AC dan merek di contoh hanya ilustrasi: sesuaikan dengan denah dan merek AC sebenarnya. `acN_aim_us` sengaja dikosongkan sampai ditetapkan di P4. Selama kosong, perintah Mode 3 ke AC itu ditolak `aim_unset`.

**SECRET.TXT** (opsional untuk PSK, wajib untuk Enterprise): salin `SECRET_CONTOH.TXT` menjadi `SECRET.TXT`, hapus `#` di depan kunci yang dipakai, lalu isi, misalnya `eap_pass=...` (boleh juga `wifi1_pass=...`, `wifi2_pass=...`, dan `mqtt_pass=...`). Saat boot, node memindahkannya ke memori internal lalu menghapus file itu. Pastikan event `E-CFG-SECRET-IMPORTED` muncul di konsol. Cara ini mempersulit orang membaca password dari kartu, tapi **tidak** membuatnya aman (spesifikasi 6.1). Untuk `eap_ca=sd`, salin sertifikat CA server ke `/CERT/EAP_CA.PEM`.

---

## 4. Build dan flash

Adaptor dicabut dan baterai dilepas (kecuali S1 menunjukkan ada dioda), lalu sambungkan USB.

```
cd a03fw_A
idf.py set-target esp32s3
idf.py build
idf.py -p PORT flash -a monitor     # flash pertama: tulis penuh
idf.py -p PORT flash monitor        # flash berikutnya
```

**Naik dari v1.0.3 atau lebih lama ke v1.0.4:** tabel partisi berubah (partisi `coredump` 64 KB ditambahkan) dan `sdkconfig.defaults` punya opsi baru. File `sdkconfig` yang sudah ada **menang** atas `sdkconfig.defaults`, jadi hapus dulu `sdkconfig` lama di folder proyek, lalu `idf.py fullclean`, `idf.py build`, dan flash dengan `-a`. NVS tidak terhapus (offset `nvs` tetap), jadi nomor boot dan password hasil impor SECRET.TXT tetap ada. **Jangan** `idf.py erase-flash` kecuali memang mau mengulang dari nol: nomor boot ikut terhapus (`E-SYS-BOOTID-RESET` kalau BOOT.TXT di SD juga tidak ada) dan password harus diimpor ulang.

**Naik dari v1.0.4 ke v1.0.5:** tabel partisi, `sdkconfig.defaults`, peta pin, dan aturan hash tidak berubah, jadi cukup `idf.py build` lalu `idf.py -p PORT flash monitor`. Banner harus `fw 1.0.5` dan nilai `cfg=` **sama** dengan v1.0.4 kalau CONFIG.TXT sama. Sebelum memasang v1.0.5 di Mode 3, kabari tim BEMS: perintah dengan field di luar kontrak sekarang ditolak `unsupported_field` (`KONTRAK_MQTT_v2.md` rev f).

Setelah flash, cek banner: `fw 1.0.4`. Nilai `cfg=` akan **berbeda** dari v1.0.3 walaupun CONFIG.TXT sama, karena aturan hash berubah (spesifikasi 6). Catat nilai baru di logbook.

Kalau node pernah crash (`E-SYS-RESET-PANIC` dengan tulisan "coredump di flash"), sambungkan USB dan jalankan `idf.py -p PORT coredump-info`, simpan keluarannya bersama log.

Keluar dari monitor: `Ctrl+]`. Build pertama butuh internet untuk mengunduh `espressif/mqtt`, `espressif/cjson`, dan `espressif/led_strip`.

---

## 5. Langkah 0 · Cek board (`run=selftest`)

- **Tujuan:** satu kali jalan, semua bagian diperiksa otomatis.
- **Jalankan:** taruh kertas putih 5 sampai 10 cm di depan LED IR dan TSOP, lalu tekan RST. Tunggu 2 sampai 4 menit.
- **Lihat:** tabel ringkasan di monitor dan `/SYS/SELFTEST.TXT`. Saat awal, LED menampilkan pola uji. Kalau LED tidak terlihat menyala, ganti `led=plain`.

Contoh bentuk ringkasan (ilustrasi format, bukan hasil nyata):
```
== CEK BOARD  hw=A  node=N01  fw=x.y  boot=12 ==
SYS     PASS  reset=POWERON heap=210KB
CFG     PASS  cfg=3fa1c2d0
SD      PASS  fsync rata2 14 ms, kosong 97%
I2C     PASS  mux 0x70, ads 0x48, ch0-3 0x44
SHT     PASS  4/4 OK
PWR     WARN  E-PWR-ADAPTER-LOST (uji lewat USB)
MQ      SKIP  adaptor tidak terpasang
IR      PASS  loopback 5/5
NET     FAIL  E-MQTT-TCP (port 8883 tidak bisa dibuka)
HASIL   FAIL  1 FAIL, 1 WARN
```

- **Lulus:** tidak ada FAIL. WARN yang wajar saat uji di USB ada di bagian akhir `KODE_ERROR.md`.
- **Kalau FAIL:** cari kodenya di `KODE_ERROR.md`, perbaiki, ulangi. Cek MQ dan daya baru lengkap kalau dijalankan dengan adaptor (lihat bagian 13).
- **Baru di v1.0.4:**
  - Dengan adaptor, setelah baris `MQ` muncul baris `MQOFF`: heater dimatikan dan setiap kanal MQ harus turun di bawah `mq_off_mv` dalam 10 s. FAIL (`E-PWR-MQ-STUCK-ON`) berarti MQ_EN tidak memutus catu modul. Ukur dengan `run=diag` `mqoff` (`PANDUAN_DIAG.md` bagian 1).
  - Dengan `vmon=1` lewat USB, node menyalakan heater 5 s untuk membedakan adaptor lepas dan pembagi tidak terpasang. Hasil yang benar lewat USB: `PWR WARN` adaptor tidak terdeteksi, bukan `E-PWR-VMON-ABSENT`.
  - Servo (dengan adaptor) bergerak ke posisi sementara P4 untuk `acN_aim_us` yang masih kosong (misalnya 1000, 1500, 2000 µs untuk 3 AC), bukan 1500 µs semua.

---

## 6. P2 · Co-location SHT31 (`run=coloc`)

- **Tujuan:** mengukur selisih bawaan antar sensor sebelum dipasang terpisah.
- **Jalankan:** ikat semua SHT31 (ruangan dan grille) berdekatan di satu titik, jauh dari aliran udara AC dan sinar matahari. Biarkan minimal 75 menit (15 menit pertama dianggap stabilisasi).
- **Lulus:** setiap sensor ≤ 0,4 °C dan ≤ 4 %RH dari median (ASUMSI). Kalau tidak: `E-SHT-SPREAD`.
- **Hasil:** `/SYS/COLOC.CSV`. Jalankan `python tools/analisis_coloc.py COLOC.CSV` untuk tabel offset. Offset dipakai saat analisis, tidak diterapkan di node.

---

## 7. Langkah 1 · Mode 1 Logger (`run=logger`)

- **Tujuan:** membuktikan pencatatan stabil tanpa bergantung pada jaringan.
- **Jalankan:** nyalakan dengan adaptor (lihat bagian 13) selama minimal 24 jam. Isi `wifi1_ssid` kalau ingin jam sinkron lewat jaringan.
- **Lulus:** `python tools/cek_data.py <folder DATA> --events <EVENTS.LOG>` menunjukkan kelengkapan slot ≥ 99,5%, tidak ada reset tidak normal, laju gagal akhir I²C < 0,1% per kanal, dan tidak ada FAIL aktif di akhir (semua angka ASUMSI awal).
- **Cara membaca `cek_data.py` (v1.0.4):** alat menampilkan tabel per boot, lalu menilai **satu run**. Tanpa `--boot`, yang dinilai adalah boot dengan rentang terpanjang. Kalau kartu berisi beberapa uji, pilih run yang dimaksud, misalnya `--boot 57` atau `--boot 57-59` (beberapa boot dianggap satu run, jeda di antaranya dihitung sebagai slot hilang). Tanpa `--events`, hasilnya hanya "PASS SEBAGIAN".
- **Hasil:** `/DATA/*.CSV`, `EVENTS.LOG`. Bahan bab pengujian keandalan akuisisi.

---

## 8. Langkah 2 · Mode 2 Data + Upload (`run=node`)

- **Tujuan:** kampanye pengambilan data, dengan data masuk ke broker.
- **Syarat:** Langkah 0 lulus bagian NET, Langkah 1 lulus, tim BEMS sudah subscribe dengan sesi persisten.
- **Jalankan:**
  1. Jalankan `python tools/mqtt_logger.py` di laptop terpisah sebagai salinan cadangan.
  2. Nyalakan node di lokasi (bagian 13).
  3. Siapkan catatan pendamping: jumlah penghuni, status pintu, status AC.
  4. **Variasikan operasi AC dengan sengaja** lewat remote, mengikuti jadwal sederhana (nyala, mati, beberapa setpoint berbeda). Model soft sensor hanya bisa dipercaya untuk kondisi yang pernah muncul di data. Suhu grille mencatat efeknya di setiap record (spesifikasi 10.1).
- **Lulus (uji 24 jam pertama):**
  - `python tools/cek_sd_vs_mqtt.py <folder DATA> rx.jsonl` menunjukkan 100% record SD diterima,
  - `delay_s` record live persentil 95 < 60 s,
  - tidak ada FAIL MQTT yang bertahan lebih dari 10 menit.
- **Hasil:** dataset ruang uji untuk XGBoost dan okupansi, peta distribusi suhu, metrik keandalan jaringan.

---

## 9. P1 · Rekam IR (`run=ircap`)

- **Jalankan:** arahkan remote AC ke TSOP dari jarak 10 sampai 30 cm. Tekan **satu** tombol, tunggu hasil tercetak, lalu ulangi tombol yang sama 3 kali.
- **Lulus:** tiga tangkapan berurutan terbaca `SAMA`.
- **Simpan:** salin tangkapan dari `/SYS/IRCAP/` ke folder merek, misalnya `/IRCMD/DAIKIN/OFF.TXT`, `/IRCMD/DAIKIN/COOL_25.TXT`, `/IRCMD/PANASONIC/COOL_25.TXT`. Rekam dengan remote masing-masing merek. Hanya state yang direkam yang bisa diperintahkan di Mode 3.
- **Cek putar ulang:** tekan BOOT singkat (< 1 detik) untuk memutar tangkapan terakhir ke AC. Dengan AC mati, putar `COOL_25`: AC harus menyala di 25 °C. Putar sekali lagi: AC harus **tetap** menyala. Kalau putaran kedua mematikan AC, remote itu memakai tombol toggle dan kodenya tidak bisa dipakai sebagai state. Catat dan bahas dengan tim.
- Cara merekam tiap state dan format file ada di `sd_template/IRCMD/README.TXT`. Atur kipas dan swing remote sama untuk semua rekaman, karena satu frame IR membawa seluruh pengaturan remote.
- Kalau muncul `E-IR-BUF-FULL`, tangkapan itu terpotong. Jangan dipakai, dan laporkan.
- **Rincian frame (v1.0.5).** Di awal P1 konsol menulis apakah RX memakai DMA. Setiap tangkapan diikuti tabel per frame: jumlah durasi, simbol RMT, panjang (ms), jeda dari frame sebelumnya (ms), dan catatan. Contoh Daikin yang utuh: 4 frame, 11 + 131 + 131 + 307 durasi (dengan 3 durasi jeda: 583), frame ke-4 sekitar 160 ms dengan catatan `ditunggu`. Panasonic AC 32 bit: 1 frame, 271 durasi, sekitar 403 ms.
- **Jendela gabung.** Frame berikut digabung ke tangkapan yang sama kalau mulai paling lambat `ir_merge_ms` (default 150) setelah frame sebelumnya selesai, dan frame yang masih masuk saat jendela habis ditunggu sampai selesai (maks 1 s). v1.0.4 tidak menunggu, sehingga bagian 3 Daikin selalu hilang dan tangkapan berhenti di 275 durasi. Kunci `ir_merge_ms=` (50 sampai 2000) boleh ditulis di CONFIG **khusus** P1 dengan v1.0.5; jangan dibiarkan di CONFIG yang dipakai v1.0.4 (`E-CFG-PARSE`).
- Catatan `jeda > jendela+20 ms` atau baris `PERHATIAN` berarti ada frame yang mulai tepat setelah jendela dan ikut tergabung: bisa jadi tombol berikutnya. Ulangi tangkapan dengan jeda antartombol lebih lama.
- **Uji node ke node (F1):** node B `run=ircap` diletakkan 30 cm sampai 1 m di depan LED node A. Node A memancarkan file Daikin, misalnya Mode 3 dengan `kirim_perintah.py --ac AC4 --power on --setpoint 25` (`DAIKIN/COOL_25.TXT`), atau `run=aim` lalu BOOT singkat saat servo di posisi AC4 (`DAIKIN/OFF.TXT`; AC4 yang sungguhan ikut mati kalau ada di arah itu). Ulangi 3 kali. Lulus: 583 durasi, 4 frame, tiga kali `SAMA`, dan isi CAP sama dengan file asal (dekode dengan `generator_ir/dekode_daikin.py`). Setelah itu ulangi dengan aplikasi HP sebagai sumber.

---

## 10. P4 · Arahkan servo (`run=aim`)

- **Tujuan:** menetapkan posisi servo yang mengarahkan LED IR tepat ke tiap AC.
- **Syarat:** node sudah di posisi pemasangan akhir, `servo=1`, adaptor terpasang, P1 selesai.
- **Jalankan:** servo berpindah ke `ac1_aim_us`, `ac2_aim_us`, dan `ac3_aim_us` bergantian (5 detik per posisi) sambil memancarkan pola IR uji. Kunci yang masih kosong memakai posisi awal sementara yang dibagi rata di rentang servo (tertulis di konsol), lalu isi nilai yang pas ke CONFIG.TXT. Lihat LED IR lewat kamera HP dari arah tiap AC. Ubah nilainya di CONFIG.TXT (pakai prosedur aman cabut SD), lalu ulangi sampai tepat. Kalau satu AC belum terjangkau dalam batas 1000 sampai 2000 µs, lebarkan `servo_min_us` atau `servo_max_us` 50 µs per langkah, dan berhenti kalau servo berdengung (tanda mentok).
- **Uji AC semodel:** nyalakan semua AC. Saat servo berada di posisi satu AC, tekan BOOT singkat (< 1 detik) untuk mengirim kode OFF milik AC itu. Catat AC mana saja yang ikut mati.
- **Lulus:** hanya AC target yang merespons dari setiap posisi.
- **Kalau AC lain yang semodel ikut merespons:** kendali per AC lewat arah tidak bisa diandalkan. Catat hasilnya dan bahas dengan tim, karena desain eksperimen perlu diubah (misalnya kendali per kelompok AC).

### 10.1 Node A (N01, node U) dengan servo 180° (27 Okt 2026)

Keputusan 27 Okt 16.06: node U **wajib** memakai servo. Servo pertama ternyata continuous 360° dan dicabut; penggantinya servo posisi 180°. Mode LED tetap (`servo=0` dengan 3 AC) **tidak** didukung: v1.0.5 tetap menolak semua perintah `aim_unset` kalau `servo=0` dan `ac_count` > 1.

FAKTA dari pengguna (kalibrasi 27 Okt 16.09): 1000 µs = −45°, 1500 µs = 0°, 2000 µs = +45°, jadi 0,09° per µs, sama dengan servo node S. 550 dan 2450 µs aman tanpa dengung. ASUMSI: +45° searah jarum jam dilihat dari atas, dan hubungan µs ke sudut linear sampai 550 dan 2450 µs.

Langkah (urut):

1. **Cek tipe servo** dalam keadaan mati: putar tanduk pelan dengan tangan. Harus mentok di sekitar 180°. Kalau bisa berputar terus, itu continuous dan tidak bisa dipakai (SPESIFIKASI 8.2).
2. **Kalibrasi sudut:** CONFIG `run=aim`, `servo_min_us=1000`, `servo_max_us=2000`, `ac1_aim_us=1000`, `ac2_aim_us=1500`, `ac3_aim_us=2000`. Ukur arah LED di tiap posisi dengan busur dari atas, lalu hitung derajat per µs. Hasil 27 Okt: 0,09°/µs.
3. **Batas:** lebarkan `servo_min_us`/`servo_max_us` 50 µs per langkah sampai 550/2450, berhenti kalau berdengung. Hasil 27 Okt: 550 dan 2450 aman.
4. **Pasang node** dengan posisi 1500 µs menghadap 7,5° (konvensi sudut ruangan: 0° ke ujung x = 0, 90° ke dinding Panasonic, searah jarum jam). Node U di (4,5; 4).
5. **Hitung aim** (PERHITUNGAN): `aim = 1500 + (sudut_AC − 7,5) / 0,09`, dibatasi 550 sampai 2450. AC1 55° → 2028 µs. AC2 95° → 2472, dibatasi 2450 (meleset sekitar 2°). AC4 280° = −80° → 528, dibatasi 550 (meleset sekitar 2°). Nilai ini sudah ada di `CONFIG.TXT` kartu FINAL.
6. **Cek arah:** `run=aim`. Di 2450 µs (AC2) LED harus belok **kanan** dari arah tengah dilihat dari atas. Kalau ke kiri, konvensi terbalik: pakai `ac1_aim_us=972`, `ac2_aim_us=550`, `ac3_aim_us=2450`.
7. **Bukti akhir:** Mode 3, `uji_grup.py 25`. AC1, AC2, AC4 harus berbunyi. Koreksi sekitar 11 µs per derajat kalau ada yang meleset. Apakah selisih 2° di AC2 dan AC4 berpengaruh bergantung pada lebar pancaran LED IR, yang BELUM DIKETAHUI (cek datasheet LED).
8. **Uji brownout (wajib, catu USB):** servo berbagi rel +5V dengan ESP32 sejak rework +5VA. Kirim perintah bergantian ke AC4 dan AC2 (gerak 550 ↔ 2450 µs, hampir 171°) saat Wi-Fi aktif, minimal 10 kali (`cmd_min_gap_s` berlaku per AC). Lulus: tidak ada `E-SYS-RESET-BROWNOUT` dan nomor `boot` tidak naik. Kalau gagal, pakai catu 5 V terpisah untuk servo atau kapasitor bulk di rel servo (ukuran BELUM DIKETAHUI, perlu pengukuran arus puncak).

Tanpa `vmon`, v1.0.5 menganggap adaptor ada (event sekali `E-PWR-ADAPTER-UNKNOWN`), jadi servo tidak lagi ditolak `no_servo_power` karena kanal MQ kosong atau dingin. Akibatnya, kalau catu servo benar-benar hilang, firmware tidak tahu: servo tidak bergerak, IR tetap dikirim ke arah terakhir, dan `ack` tetap `sent_unverified`.

---

## 11. P3 · Karakterisasi grille (`run=grille`)

- **Syarat:** `acN_grille` terisi, sensor grille tiap AC terpasang 5 sampai 10 cm di depan kisi AC (ASUMSI), tidak menyentuh kisi.
- **Jalankan:** nyalakan dan matikan AC pakai remote minimal 5 kali, dengan jeda sekitar 15 menit per kondisi. Catat jam **setiap** tombol ditekan, ON maupun OFF, ke file catatan `waktu,grille,aksi` (contoh baris: `2026-10-20T02:15:00Z,g1,on`, jam UTC).
- **Hasil:** `/SYS/GRILLE.CSV`. Jalankan `python tools/analisis_grille.py GRILLE.CSV --notes catatan.csv` untuk memilih `verify_delta_c` dan `verify_window_s` dengan margin.
- **Lulus:** setiap ON menghasilkan penurunan ≥ ambang yang dipilih dalam jendela yang dipilih, 5 dari 5 kali. Sejak v1.0.4 alat juga menghitung **uji leave-one-out** (ambang dari kejadian lain diuji ke kejadian yang ditinggalkan) dan ikut menilai kejadian OFF, karena firmware memakai ambang yang sama untuk verifikasi AC mati. Usulan kriteria baru: semua lulus leave-one-out, minimal 5 ON dan 5 OFF (perlu disepakati, spesifikasi 13.2). Angka "5 dari 5" tanpa leave-one-out pasti tercapai karena ambangnya diambil dari kejadian yang sama.

---

## 12. Langkah 3 · Mode 3 Full (`run=full`)

- **Syarat:** P1, P4, dan P3 selesai, ambang verifikasi sudah diisi dari P3, FSM di BEMS siap.
- **Uji perintah** dengan `python tools/kirim_perintah.py --uji ... --ac AC1 --ac2 AC2 --setpoint 25 --sp-kosong 18` (urutan otomatis, sama dengan tabel). Syarat: kedua AC punya grille, sama-sama mati di awal, `COOL_25` dan `OFF` sudah direkam, `COOL_18` sengaja belum. Isi `--gap` dan `--verify-window` sama dengan `cmd_min_gap_s` dan `verify_window_s` di node.

| No | Perintah | Hasil yang diharapkan |
|---|---|---|
| 1 | Ke AC1: `cool 25, expect cool` | `sent` |
| 2 | Ulangi no. 1 dengan `id` yang sama | `duplicate` (field `prev`), tidak dieksekusi |
| 3 | `id` baru, `ts` 2 menit lalu | `rejected` `stale` |
| 4 | `id` baru ke AC1, segera | `rejected` `too_soon` (diperiksa sebelum `busy`) |
| 5 | Ke AC2 saat verifikasi AC1 masih berjalan | `sent`: servo pindah ke AC2, bukan `busy` |
| 1b | Tunggu hasil no. 1 | `confirmed` dengan `dT` dan `t_ms` |
| 6 | Setelah lewat `cmd_min_gap_s`, ke AC1: `off, expect off` | `sent`, lalu `confirmed` (6b) |
| 7 | Ke AC1: `cool 18` (belum direkam) | `rejected` `unsupported_state` |

Setelah selesai, matikan AC2 dengan remote. Arti setiap `state` dan `reason` ada di `KONTRAK_MQTT_v2.md` bagian 4.5.

- **Lulus:** semua sesuai tabel, dan AC benar-benar berubah sesuai status `confirmed`.

**Uji tambahan v1.0.5** (`tools/uji_v105.py`, butuh `kirim_perintah.py` di folder yang sama):

| No | Perintah | Hasil yang diharapkan |
|---|---|---|
| 8 | `python tools/uji_v105.py ... --acs AC1 r0`: `cool 25` + `"fan":"high"`, lalu `cool 25` + `"source":"bems"` | Keduanya `rejected` `unsupported_field`, `field` = `fan` dan `source`, **tidak** ada event `IR_SENT` dan LED IR tidak berkedip di kamera HP |
| 9 | `python tools/uji_v105.py ... --acs <semua AC node ini> r1 --n 12`: 12 perintah dalam 1 detik | Setiap `id` mendapat tepat satu `ack`. Wajar: `sent_unverified` sekali per AC, sisanya `too_soon` atau `queue_full`. IR terpancar sekali ke tiap AC |

Setelah uji no. 9, lihat baris `stack sisa min:` di konsol: `actuate=` dan `mqtt=` harus tetap di atas sekitar 1000 byte.

---

## 13. Deploy dengan daya adaptor (tanpa USB)

**Sebelum berangkat ke lokasi**
1. Node lulus Langkah 0. Node pertama juga lulus Langkah 1.
2. CONFIG.TXT final: `run=node` (atau `full` kalau aktuasi sudah siap), `node_id`, `room_id`, Wi-Fi, kredensial EMQX, label `loc_*`.
3. Baterai terisi. **Cabut USB.**

**Di lokasi**
1. Pasang sensor sesuai rencana titik dan ketinggian, lalu rapikan kabel. Untuk Mode 3: grille di depan kisi tiap AC, dan node di posisi yang bisa melihat ketiga AC-nya tanpa halangan. Jalankan P4 di posisi akhir ini.
2. Masukkan kartu SD.
3. **Sambungkan adaptor dulu**, lalu pasang baterai. Jangan menahan tombol BOOT saat menyalakan.
4. Amati LED: menyala 2 detik (boot), lalu dalam ±2 menit harus menjadi **1 kedip tiap 10 detik** (OK) atau 2 kedip (WARN, misalnya `E-MQ-WARMUP` selama 24 jam pertama). Kalau 3 sampai 7 kedip merah, lihat tabel pola LED di `KODE_ERROR.md`.
5. Cek dari laptop atau HP lewat MQTTX, subscribe `bems/room1/node/N01/#`:
   - `status` retained dengan `"online":true`, `worst` = OK atau WARN,
   - `meta` retained dengan label lokasi yang benar,
   - `data` masuk setiap `interval_s`.
   - Untuk Mode 3: perintah dikirim ke `bems/room1/ac/<ID-AC>/cmd`, hasilnya muncul di `bems/room1/node/N01/ack`.
6. Catat di lembar uji: node_id, boot_id, posisi, jam pasang, versi fw, hash cfg.

**Selama berjalan**
- Setiap hari: cek `status` (`err`, `sd_free_mb`, `heap_min`, `backlog_s`).
- Setiap minggu: cek pemakaian kuota di console EMQX.

**Mengambil data atau mengganti mode**
1. Tahan BOOT 3 detik sampai LED menyala tetap biru (aman cabut SD).
2. Cabut kartu dalam 5 menit (kalau tidak dicabut, node memakai kartu itu lagi), salin `/DATA` dan `EVENTS.LOG`.
3. Pasang lagi kartunya. Dalam ±5 detik LED biru padam dan node melanjutkan sendiri, **tanpa RST**. Record yang tertahan di RAM selama kartu dicabut ditulis ke kartu lebih dulu (event `RAMQ_FLUSH`).
4. Hanya kalau `run=` atau isi CONFIG.TXT diubah: tekan RST setelah kartu terpasang, supaya config baru terbaca. RST menghapus record yang masih tertahan di RAM, jadi tunggu sampai LED biru padam dulu.

Selama kartu dicabut, record ditahan di RAM (maksimal 64 record, sekitar 32 menit pada interval 30 s). Kalau lebih lama dari itu, record tertua hilang (`E-SD-RAMQ-DROP`).

**Mematikan:** cabut adaptor, lalu lepas baterai. Data aman karena setiap baris di-fsync.

**Butuh serial monitor saat adaptor terpasang?** Pakai kabel USB tanpa VBUS, kecuali S1 sudah membuktikan ada dioda.

---

## 14. Uji ketahanan

Tidak termasuk alur utama. Lihat `LAMPIRAN_UJI_KETAHANAN.md`. Selama uji itu tidak dijalankan, perilaku pemulihan (Wi-Fi putus, adaptor dicabut, daya putus saat menulis, backend mati) ditulis di laporan sebagai **dirancang, belum diuji**.

## 15. Uji heater MQ135 (`run=mqtest`, opsional)

Uji sekali jalan untuk membuktikan MQ_EN mematikan modul MQ dan melihat respons setelah heater dinyalakan lagi. Bukan mode logging. Detail: `SPESIFIKASI_FIRMWARE.md` bagian 13.3.

1. Pasang adaptor (USB saja tidak dianjurkan: heater dua MQ135 menarik arus besar dari 5 V). Cek S1 dulu.
2. Di CONFIG.TXT: `run=mqtest`. Durasi opsional: `mqtest_pre_s=60`, `mqtest_off_s=120`, `mqtest_on_s=600` (default, total 13 menit).
3. RST. Konsol menampilkan fase PRE, OFF, ON dengan nilai mV tiap 10 s dan ringkasan di akhir tiap fase. Data tiap detik masuk `/SYS/MQTEST.CSV`.
4. Setelah `UJI SELESAI`, heater mati dan node diam. Ambil kartu SD lalu jalankan `python tools/analisis_mqtest.py MQTEST.CSV --plot`.
5. Kembalikan `run=` ke langkah semula, lalu RST.

Cara membaca:
- Saat OFF kedua kanal harus turun di bawah `mq_off_mv` (default 50 mV) dalam beberapa detik. Kalau tidak turun: MQ_EN tidak memutus +5VD (bandingkan juga kolom `v5d_mv` kalau `vmon=1`).
- Saat ON keluaran harus naik lagi di atas `mq_off_mv`. t90 dan nilai akhir hanya menggambarkan pemulihan jangka pendek: MQ135 butuh pemanasan panjang (proposal: 24 jam) sebelum nilainya bisa dipakai.
- Fase PRE baru berarti sebagai acuan kalau node sudah menyala lama sebelumnya. Kalau baru dinyalakan, nilai PRE masih dalam masa pemanasan.
- Uji ini mereset pemanasan. Jangan jalankan di tengah kampanye data.

## 16. Uji diagnostik pilihan (`run=diag`, opsional)

Kumpulan uji untuk masalah yang masih terbuka. Semuanya opsional: pilih yang perlu saja. **Langkah lengkap, titik ukur, dan cara membaca hasil tiap uji ada di `PANDUAN_DIAG.md`.** Kriteria teknis: `SPESIFIKASI_FIRMWARE.md` bagian 13.4.

1. Di CONFIG.TXT: `run=diag` dan `diag_steps=` berisi langkah yang mau dijalankan, dipisah koma. Contoh: `diag_steps=mqoff,servooff,ports`.
2. RST, lalu ikuti instruksi di konsol. Untuk `mqoff` dan `servooff`, siapkan multimeter: konsol menyebut titik yang harus diukur selama kondisi ditahan (`diag_hold_s`, default 60 s).
3. Hasil ada di `/SYS/DIAG.TXT`. `mqoff` juga menulis data per detik ke `/SYS/DIAG_MQ.CSV`.
4. Kembalikan `run=` ke langkah semula, lalu RST.

| Langkah | Kapan dipakai | Persiapan |
|---|---|---|
| `mqoff` | Membuktikan MQ_EN memutus catu modul MQ, dan mencari nilai `mq_off_mv` | Sumber daya sama seperti saat deploy, multimeter |
| `servooff` | Servo berdengung walau SERVO_EN=0 | Multimeter, servo terpasang |
| `adcnoise` | Menentukan `mq_samples` | Node sebaiknya sudah menyala lama |
| `ir` | Mengecek LED IR dan TSOP | Kertas putih 5 sampai 10 cm di depan LED dan TSOP |
| `ports` | Mengecek port 8883, 8084, 443, NTP, dan HTTP dari jaringan yang dipakai | Profil Wi-Fi dan `mqtt_uri` terisi |
| `eapreason` | Mencari kode alasan saat kredensial UGM-Secure ditolak, memakai username **palsu** | Profil `eap` terisi. Jalankan sekali saja |
| `bootloop` | Uji T2: bacaan SHT31 pertama setelah banyak boot | Kartu SD. Langkah lain baru jalan setelah semua boot selesai. Hapus `/SYS/DIAG_BOOT.ST` untuk mengulang |
| `brownout` | Mengecek catu kuat menahan Wi-Fi, servo, IR, dan heater bersamaan | Sumber daya seperti saat deploy, multimeter atau osiloskop di rel +5V |

Hasil `UKUR` tidak dinilai firmware: catat angka multimeter dan pengamatanmu di logbook.
