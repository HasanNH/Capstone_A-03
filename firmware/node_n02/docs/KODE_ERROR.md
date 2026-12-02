# Katalog Kode Error Node A-03

Berlaku untuk varian A dan B. Versi dokumen: 3.4 (27 Oktober 2026). Status: sesuai firmware v1.0.5 (`main/core/health_codes.h` adalah sumber yang sama, 85 kode, kode dan tingkat dicek cocok 100 % dengan skrip). v1.0.5 dikompilasi untuk A dan B tanpa warning dan logikanya diuji di host, belum diuji di hardware. Baru di v3.4: `E-CFG-SECRET-NODEL`, `E-PWR-ADAPTER-UNKNOWN`; `E-CFG-SECRET` menyebut nomor baris dan tidak lagi mengimpor sebagian; `E-PWR-ADAPTER-LOST` dan `E-ACT-SERVO-NOPWR` hanya dari `vmon` (tidak lagi ditebak dari MQ); `E-MQTT-DNS`/`TCP`/`TLS` tidak dimunculkan selama Wi-Fi belum punya IP. Baru di v3.3: `E-PWR-MQ-STUCK-ON`; event `RAMQ_DROP_SENT` dan `EVENTS_DROPPED`; perubahan tingkat ditulis sebagai event; kode Wi-Fi maks WARN di mode tanpa MQTT; `E-WIFI-WEAK` dengan histeresis; `E-SYS-RESET-WDT` juga untuk MQTT macet; `E-SYS-RESET-PANIC` memuat alasan panic dan tanda coredump. Baru di v3.2: `E-WIFI-CONNECT`; `E-WIFI-AUTH`/`E-WIFI-EAP-FAIL` kini hanya untuk kredensial ditolak; `E-GRILLE-ABSENT` hanya untuk grille yang dikonfigurasi tapi tidak terbaca; `E-PWR-VMON-ABSENT` dideteksi otomatis. Baru di v3.1: `E-CFG-PLACEHOLDER`, `E-SD-PTR-RESET`. Baru di v3: `E-SYS-BOOTID-RESET`, `E-CFG-SECRET`, `E-CFG-SECRET-PLAIN`, `E-CFG-SECRET-IMPORTED`, `E-WIFI-EAP-FAIL`, `E-WIFI-EAP-CA`, `E-WIFI-EAP-NOVERIFY`, `E-WIFI-PORTAL`, `E-WIFI-SWITCH`, `E-WIFI-EAP-PAUSE`, `E-TIME-HTTP`, `E-TIME-STALE`.

**Dua profil Wi-Fi:** kode gagal per profil (`E-WIFI-NOTFOUND`, `E-WIFI-AUTH`, `E-WIFI-EAP-*`, `E-WIFI-CONNECT`, `E-WIFI-PORTAL`, `E-WIFI-NOIP`) bertingkat FAIL hanya kalau **tidak ada** profil yang tersambung **dan** mode mengirim data (`node`, `full`). Kalau profil lain tersambung, kode tetap aktif tetapi turun menjadi WARN. Di `logger`, `coloc`, dan `grille` Wi-Fi hanya untuk jam, jadi kode ini paling tinggi WARN (v1.0.4). Detail selalu memuat nomor profil (`p1`/`p2`). Saat tersambung, node memindai ulang tiap 10 menit sehingga `E-WIFI-NOTFOUND` profil lain bisa hilang sendiri (v1.0.4).

## Cara membaca

- **Format kode:** `E-AREA-NAMA`.
- **Tingkat:**
  - **FAIL**: fungsi utama terganggu (data tidak tersimpan, tidak terkirim, atau sensor tidak terbaca).
  - **WARN**: fungsi tetap jalan tapi kualitas turun atau perlu diperhatikan.
  - **INFO**: kejadian normal yang perlu tercatat.
- **Muncul di:**
  - B = cek cepat saat boot,
  - 0 = Langkah 0 Cek board,
  - R = pemantau runtime (berjalan terus di semua mode).
- **Varian:** A, B, atau A/B.
- Kode hanya ditulis ke EVENTS.LOG saat **muncul**, saat **hilang**, dan (sejak v1.0.4) saat **berubah tingkat**, bukan setiap siklus. Perubahan tingkat ditulis sebagai baris `raised` dengan tingkat baru dan detail `tingkat berubah ke ...`. Baris `raised` terakhir yang berlaku. Kode yang masih aktif selalu ikut di pesan status MQTT (field `err`).

## Pola LED (GPIO48)

| Pola | Arti |
|---|---|
| Menyala 2 detik saat boot | Boot dimulai |
| 1 kedip pendek tiap 10 s (hijau kalau WS2812) | Semua OK |
| 2 kedip tiap 10 s (kuning) | Ada WARN |
| 3 kedip tiap 5 s (merah) | FAIL area SD |
| 4 kedip tiap 5 s (merah) | FAIL area sensor, I²C, atau ADC |
| 5 kedip tiap 5 s (merah) | FAIL area jaringan (Wi-Fi, MQTT, waktu) |
| 6 kedip tiap 5 s (merah) | FAIL area konfigurasi |
| 7 kedip tiap 5 s (merah) | FAIL area daya |
| Kedip cepat terus-menerus | Safe mode (`E-SYS-SAFEMODE`) |
| Menyala tetap (biru) | Aman mencabut kartu SD (setelah BOOT ditahan 3 detik). Padam sendiri setelah kartu dipasang lagi, atau setelah 5 menit kalau kartu tidak dicabut |

Kalau ada beberapa FAIL sekaligus, LED menampilkan area dengan angka terkecil. Daftar lengkap selalu ada di konsol, EVENTS.LOG, dan status MQTT.

---

## SYS: sistem

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-SYS-RESET-WDT | WARN | A/B | B | Reset terakhir karena watchdog (detail: nama task) | Ada task macet, misalnya bus I²C tergantung atau SD tidak merespons. Task `wifimgr` (v1.0.4): manajer Wi-Fi macet. Task `mqtt` (v1.0.4): MQTT putus ≥ 60 menit padahal Wi-Fi tersambung dan MQTT pernah tersambung di boot itu | Lihat event terakhir sebelum reset di EVENTS.LOG. Untuk `mqtt`: lihat kode E-MQTT-* sebelum reset dan status broker |
| E-SYS-RESET-PANIC | WARN | A/B | B | Reset terakhir karena crash. Sejak v1.0.4 detail memuat alasan panic dan tanda "coredump di flash" kalau coredump tersimpan dan checksum-nya valid | Bug firmware | Sambungkan USB, jalankan `idf.py -p PORT coredump-info` lalu simpan hasilnya bersama log konsol dan versi fw |
| E-SYS-RESET-BROWNOUT | FAIL | A/B | B | Reset terakhir karena tegangan 3V3 turun | Lonjakan arus Wi-Fi atau servo, adaptor lemah, MT3608 tidak kuat | Ukur +5V saat Wi-Fi aktif dan saat servo bergerak. Cek rating adaptor |
| E-SYS-SAFEMODE | FAIL | A/B | B | 3 reset tidak normal dalam 10 menit. Node hanya menjalankan Mode 1 | Lihat tiga kode di atas | Perbaiki penyebabnya, lalu cabut-pasang daya untuk keluar dari safe mode |
| E-SYS-HEAP-LOW | WARN | A/B | 0, R | Memori bebas < 20 KB | Kebocoran memori, antrean menumpuk | Catat `heap_min` di status, laporkan |
| E-SYS-BOOTID-RESET | WARN | A/B | B | Nomor boot tidak ditemukan di NVS maupun `/SYS/BOOT.TXT`, mulai lagi dari 1 | Flash dihapus total dan kartu SD baru, terformat, atau dari node lain | Beri tahu tim BEMS: data boot ini bisa bertabrakan kunci dedup `(node, boot, seq)` dengan data lama node ini. Lain kali jangan `erase-flash` dan ganti kartu bersamaan |

## CFG: konfigurasi

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-CFG-MISSING | WARN | A/B | B | CONFIG.TXT tidak ada | Kartu baru, file salah nama | Salin `sd_template/CONFIG.TXT` ke akar kartu. Tanpa config, node menjalankan Langkah 0 dengan nilai default |
| E-CFG-PARSE | FAIL | A/B | B | Ada kunci tidak dikenal atau nilai di luar rentang (nama kunci ditampilkan) | Salah ketik | Perbaiki baris yang disebut |
| E-CFG-HW-MISMATCH | FAIL | A/B | B | `hw=` di config tidak sama dengan zip yang di-flash | Flash zip varian yang salah, atau config dari varian lain | Node berhenti dan tidak menyalakan output apa pun. Flash zip yang benar atau perbaiki `hw=` |
| E-CFG-NODEID-DEFAULT | WARN | A/B | B | `node_id` masih `N00` | Lupa mengisi | Isi ID unik. Dua node dengan ID sama akan saling menendang di MQTT |
| E-CFG-PLACEHOLDER | WARN | A/B | B, 0 | Masih ada nilai berisi `ISI-` dari `sd_template` (detail: kunci pertama dan jumlahnya) | Template disalin tanpa diisi lengkap | Ganti nilainya, atau kosongkan kunci yang tidak dipakai (misalnya `wifi2_ssid=` kalau tanpa hotspot, `mqtt_uri=` di Mode 1) |
| E-CFG-SECRET | FAIL | A/B | B | SECRET.TXT gagal diimpor ke NVS. Sejak v1.0.5 semua baris divalidasi dulu: kalau satu baris salah, **tidak ada** kunci yang ditulis. Detail menyebut nomor baris dan alasannya (nama kunci hanya kalau berupa identifier, nilai password dan panjangnya tidak pernah dicetak) | Kunci tidak dikenal atau ditulis dua kali, baris tanpa `=`, password Wi-Fi di luar 8 sampai 63 karakter, `eap_pass` > 63 atau `mqtt_pass` > 95 karakter, file disimpan sebagai UTF-16 (Notepad "Unicode", detail: byte NUL), file > 4096 byte, NVS penuh atau rusak, baca balik beda | SECRET.TXT **tidak** dihapus. Perbaiki baris yang disebut lalu reset. Simpan file sebagai UTF-8 atau ANSI. Kalau detail "NVS gagal": kunci sebelum baris itu sudah tertulis; perbaiki NVS (flash ulang) lalu impor ulang |
| E-CFG-SECRET-PLAIN | WARN | A/B | B, 0 | `eap_pass` tertulis di CONFIG.TXT | Praktis saat uji meja | Pindahkan ke SECRET.TXT sebelum deploy, hapus barisnya dari CONFIG.TXT |
| E-CFG-SECRET-IMPORTED | INFO | A/B | B | Kredensial dipindah ke NVS (detail: nama kunci saja, atau `tidak ada kunci aktif` kalau semua baris ber-#). File lalu ditimpa nol dan dihapus | Normal setelah memasang SECRET.TXT | Tidak perlu tindakan, kecuali muncul bersama `E-CFG-SECRET-NODEL` |
| E-CFG-SECRET-NODEL | WARN | A/B | B | v1.0.5: kredensial sudah diimpor, tetapi SECRET.TXT **gagal dihapus** (detail: errno, dan apakah isinya sempat ditimpa nol) | Atribut read-only pada file (FatFs menolak tulis dan hapus, errno 13), kartu dikunci tulis, kartu rusak | Cabut kartu, hapus SECRET.TXT dari laptop, buang atribut read-only. Kalau detail menyebut "TIDAK bisa ditimpa", password masih tertulis di kartu. Selama file ada, node mengimpor ulang setiap boot |

## PWR: daya

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-PWR-ADAPTER-LOST | WARN | A | 0, R | Adaptor tidak terdeteksi: +5VA < 4,0 V dari `vmon` (detail: tegangan siklus ini). Sejak v1.0.5 **hanya** dari `vmon=1` dengan pembagi terpasang; tidak lagi ditebak dari MQ tanpa tegangan, sehingga di varian B dan di A dengan `vmon=0` kode ini tidak muncul di runtime | Adaptor dicabut, PLN padam | Node tetap jalan dari baterai. Data MQ selama kondisi ini tidak valid |
| E-PWR-VH-LOW | WARN | A | 0, R | +5VD < 4,9 V saat heater menyala | Adaptor lemah, drop di kabel atau konektor (kasus terukur 4,6 V) | Lakukan pengukuran V1 sampai V4 di panduan. Data MQ tetap dicatat bersama tegangan aktualnya |
| E-PWR-VH-HIGH | WARN | A | 0, R | +5VD > 5,1 V saat heater menyala | Adaptor di atas 5,1 V | Pertimbangkan adaptor lain |
| E-PWR-5VD-STUCK-ON | FAIL | A | 0 | +5VD > 0,5 V padahal MQ_EN = 0 | Q4 rusak atau bocor, Q5 short | Periksa Q4, Q5, R17 sampai R19 |
| E-PWR-MQ-STUCK-ON | FAIL | A/B | 0 | Setelah MQ_EN = 0, kanal MQ yang tadi naik tidak turun di bawah `mq_off_mv` dalam 10 s (ASUMSI). Saklar MQ tidak memutus catu modul, jadi `heat_s` dan q = 8 di data hanya mencerminkan perintah (v1.0.4) | Rework +5VA: pull-up gate (R12/R19) ke rel yang mati, atau seluruh net +5VA disatukan dengan +5V (handover 3). Q4 bocor. Di hardware B saat ini **diharapkan muncul** | Jalankan `run=diag` `mqoff` dan ukur tegangan sesuai `PANDUAN_DIAG.md` bagian 1. Perbaiki rework, lalu ulangi Langkah 0 |
| E-PWR-VMON-ABSENT | INFO | A | 0, R | `vmon=1` tapi A2 dan A3 ~0 V padahal modul MQ jelas bertegangan, jadi pembaginya yang tidak ada. Sampai reset, vmon diabaikan dan adaptor dianggap ada (v1.0.5, sebelumnya ditebak dari MQ). Di Langkah 0 (v1.0.4) heater dinyalakan 5 s dulu: kalau MQ tidak bertegangan, yang muncul `E-PWR-ADAPTER-LOST`, bukan kode ini | Pembagi A2/A3 belum dipasang, atau MQ dicatu dari rel lain karena rework | Pasang pembagi, atau set `vmon=0` (default) |
| E-PWR-ADAPTER-UNKNOWN | WARN | A/B | R | v1.0.5: event **sekali per boot** dengan `state` `null`, bukan kode aktif (tidak tampil di `err` status dan tidak mengubah LED). Keberadaan adaptor tidak bisa dideteksi (B, atau A dengan `vmon=0` atau pembagi tidak ada), jadi adaptor dianggap ada dan servo tidak pernah ditolak `no_servo_power` | Normal untuk catu USB saja dan hardware sekarang | Tidak perlu tindakan. Kalau servo berbagi rel +5V dengan ESP32, pantau `E-SYS-RESET-BROWNOUT` saat servo bergerak |

## SD: kartu SD

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-SD-MOUNT | FAIL | A/B | B, 0, R | Kartu tidak bisa di-mount | Kartu tidak terpasang, bukan FAT32, wiring SPI salah, VCC modul bukan 5 V | Cek kartu di laptop, format FAT32, cek pin SD sesuai varian. Node tetap mencoba tiap 30 s dan menahan record di RAM (maksimal 64). Begitu kartu kembali, isi RAM ditulis ke kartu lebih dulu (event `RAMQ_FLUSH`) |
| E-SD-WRITE | FAIL | A/B | R | Tulis atau fsync gagal | Kartu rusak atau penuh, kontak goyah | Ganti kartu. Data dialihkan ke antrean RAM dan ditulis ke kartu setelah mount ulang berhasil |
| E-SD-SLOW | WARN | A/B | 0 | Rata-rata fsync > 200 ms (ASUMSI) | Kartu lambat atau palsu | Ganti kartu bermerek |
| E-SD-LOW-SPACE | WARN | A/B | 0, R | Ruang kosong < 5% | Kartu kecil, data menumpuk | Salin data lalu kosongkan, atau ganti kartu lebih besar |
| E-SD-TAIL-REPAIRED | INFO | A/B | B | Baris terakhir terpotong dan sudah diisolasi | Daya putus saat menulis | Normal setelah daya putus. Baris itu akan gagal CRC saat dianalisis |
| E-SD-BADLINE | WARN | A/B | R | Baris dengan CRC salah dilewati saat mengirim | Baris rusak karena daya putus atau kartu bermasalah | Kalau sering muncul, ganti kartu |
| E-SD-PTR-RESET | WARN | A/B | R | Pointer kirim tidak cocok dengan `/DATA/FILES.TXT` atau kedua file pointer rusak, kirim ulang dimulai dari awal kartu | Kartu diganti, `FILES.TXT` atau `/SYS/PTR.*` dihapus atau diedit | Tidak ada data hilang, tetapi semua record di kartu dikirim ulang (duplikat dibuang backend, kuota EMQX terpakai). Jangan menghapus file itu di tengah kampanye |
| E-SD-RAMQ-DROP | FAIL | A/B | R | Antrean RAM penuh, record tertua yang **belum terkirim** dibuang (event REC_LOST berisi boot dan seq). Kalau yang terbuang sudah terkirim ke broker, yang muncul hanya event `RAMQ_DROP_SENT` (WARN), bukan kode ini (v1.0.4) | SD gagal lama sekaligus MQTT putus | Perbaiki SD secepatnya. Celah data tercatat |

## I2C: bus I²C

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-I2C-BUS-STUCK | FAIL | A/B | 0, R | SDA atau SCL tertahan LOW (detail: bus 1/2, atau kanal mux n) | Kabel short ke GND, sensor rusak menahan SDA, pull-up hilang | Cabut sensor satu per satu sampai bus normal. Firmware mencoba pemulihan otomatis dulu |
| E-I2C-MUX-MISSING | FAIL | A | 0, R | PCA9548A (0x70) tidak menjawab | Modul mux tidak terpasang atau rusak, pin A0 sampai A2 tidak ke GND | Cek modul mux dan alamatnya |
| E-I2C-UNKNOWN-DEV | WARN | A/B | 0 | Ada alamat yang tidak diharapkan di bus atau kanal | Salah pasang sensor, pin ADR SHT31 salah | Bandingkan dengan tabel wiring di panduan |
| E-I2C-ERR-RATE | WARN | A/B | R | Laju gagal > 1% dalam 1 jam terakhir di satu bus atau kanal (ASUMSI) | Kabel panjang (5 m), pull-up terlalu lemah, derau dari heater, IR, atau servo | Tambah pull-up di sisi node (A: 3,3 kΩ per kanal, B: 2,2 kΩ per bus), pakai kabel terpilin, turunkan `grille_hz` atau `i2c_hz`. Perhitungan di spesifikasi 8.1 |
| E-I2C-RECOVER | INFO | A/B | R | Pemulihan bus dijalankan | Timeout sesaat | Normal kalau jarang. Kalau sering, lihat E-I2C-ERR-RATE |
| E-I2C-BUS2-BOOT | WARN | B | B | Bus 2 tidak siap setelah boot dan baru normal setelah reset bus | Pengaruh log ROM di GPIO43 (SDA2) | Catat frekuensinya. Bahan uji T1 sampai T4 di panduan B |

## SHT: sensor SHT31

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-SHT-MISSING | FAIL | A/B | B, 0, R | SHT31 yang dikonfigurasi tidak menjawab (detail: indeks, kanal atau bus) | Kabel lepas, konektor terbalik, sensor rusak | Cek kabel dan konektor. Kalau sensor memang tidak dipasang, keluarkan dari `sht_mask` (A) |
| E-SHT-CRC | WARN | A/B | R | CRC salah berulang | Derau di kabel panjang | Lihat E-I2C-ERR-RATE |
| E-SHT-RANGE | WARN | A/B | R | Nilai di luar 0 sampai 60 °C atau 1 sampai 100 %RH | Sensor rusak, kena air, ditempel ke sumber panas | Periksa posisi dan kondisi sensor |
| E-SHT-STUCK | WARN | A/B | R | Nilai persis sama selama 20 bacaan berturut-turut | Sensor macet, firmware membaca data lama | Soft reset otomatis dicoba. Kalau tetap, ganti sensor |
| E-SHT-HEATER-ON | WARN | A/B | B, 0 | Bit heater internal SHT31 menyala | Sisa perintah, gangguan bus | Firmware mematikan heater. Data di sekitar kejadian bisa terlalu tinggi |
| E-SHT-SPREAD | WARN | A/B | P2 | Saat co-location, selisih sensor terhadap median > 0,4 °C atau > 4 %RH | Sensor menyimpang, belum stabil, posisi tidak benar-benar sama | Ulangi P2. Kalau tetap, catat offset atau ganti sensor |

## MQ, ADS, ADC: sensor gas dan ADC

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-ADS-MISSING | FAIL | A | 0, R | ADS1115 (0x48) tidak menjawab | Modul tidak terpasang, pin ADDR tidak ke GND | Cek modul ADS1115 |
| E-ADC-CALI | WARN | B | 0 | Skema kalibrasi ADC internal tidak tersedia | eFuse kalibrasi kosong di chip tertentu | Nilai mV kurang akurat. Catat sebagai keterbatasan |
| E-MQ-NOPWR | WARN | A/B | 0, R | Semua kanal MQ < `mq_off_mv` lebih dari 60 s setelah heater dinyalakan | Adaptor lepas (B), Q4 tidak menyala, kabel daya MQ lepas | A: lihat juga E-PWR-*. B: cek adaptor |
| E-MQ-CH-DEAD | WARN | A/B | 0, R | Satu kanal ~0 V sementara kanal lain normal | Kabel atau modul MQ kanal itu | Cek konektor J11/J12 |
| E-MQ-SATURATED | WARN | A/B | R | Tegangan pin > 95% rentang ukur | Pembagi salah, gas sangat pekat | Cek nilai pembagi dan kondisi ruangan |
| E-MQ-NOISY | WARN | A/B | R | Simpangan baku cuplikan > 20 mV di pin (ASUMSI, tetapkan dari uji derau) | Derau ADC, catu heater berfluktuasi | Naikkan `mq_samples`, cek catu |
| E-MQ-WARMUP | INFO | A/B | R | `heat_s` < `mq_warmup_s` | Heater baru menyala | Normal. Data MQ belum dipakai sebelum kode ini hilang |

## TIME: waktu

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-TIME-NONE | WARN | A/B | B, R | Jam belum valid, record bertanda `t_src = none` | Tanpa Wi-Fi, atau baru menyala | Normal sesaat setelah boot. Kalau bertahan, lihat E-TIME-NTP-TIMEOUT |
| E-TIME-NTP-TIMEOUT | WARN | A/B | 0, R | Wi-Fi tersambung tapi NTP belum sinkron > 10 menit | Port UDP 123 diblokir jaringan, server NTP salah | Sementara itu jam diambil dari HTTP (`E-TIME-HTTP`). Coba `ntp_server` lain, misalnya server NTP kampus |
| E-TIME-HTTP | WARN | A/B | 0, R | Jam diambil dari header `Date` HTTP (`t_src = http`, sekitar ±1 s) karena NTP belum sinkron 2 menit setelah dapat IP | NTP diblokir jaringan | Data dan perintah tetap jalan. Hilang sendiri begitu NTP sinkron |
| E-TIME-STALE | WARN | A/B | R | Lebih dari 24 jam tanpa sinkron waktu yang berhasil (`t_age_s` > 86400) | Jaringan putus lama, NTP dan HTTP sama-sama gagal | Data tetap layak (drift terburuk sekitar 0,86 s per hari). Cek jaringan. Hilang sendiri setelah sinkron berikutnya |
| E-TIME-JUMP | INFO | A/B | R | Jam melompat > 2 s saat sinkron, jadwal disejajarkan ulang | Sinkron pertama setelah boot | Normal |

## WIFI: Wi-Fi

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-WIFI-NOSSID | INFO | A/B | B | `wifi1_ssid` kosong | Memang tanpa jaringan | Abaikan kalau disengaja |
| E-WIFI-NOTFOUND | FAIL | A/B | 0, R | SSID profil tidak terlihat (detail: profil). Hilang sendiri kalau pindaian ulang tiap 10 menit melihatnya lagi | Jaringan hanya 5 GHz, jarak terlalu jauh, salah nama, hotspot HP mati | ESP32 hanya 2,4 GHz. Cek nama SSID |
| E-WIFI-AUTH | FAIL | A/B | 0, R | Kredensial ditolak (`psk`). Hanya kode alasan 15, 23, 202, 204 | Password salah, jaringan sebenarnya Enterprise, atau captive portal | Cek password. Kalau jaringannya Enterprise, set `auth=eap` untuk profil itu. Captive portal (login lewat halaman web) tidak didukung |
| E-WIFI-EAP-FAIL | FAIL | A/B | 0, R | Autentikasi Enterprise ditolak (detail: kode alasan mentah 15, 23, 202, atau 204) | Username atau password salah, password SSO diganti, akun terkunci, metode EAP atau tahap 2 salah, sertifikat server tidak cocok dengan `eap_ca`/`eap_domain`, **atau AP palsu** | Coba dari HP dengan pengaturan yang sama. Kalau HP bisa tetapi node tidak, cek CA dan domain. **Jangan langsung ganti ke `eap_ca=none`**: penolakan sertifikat justru tanda verifikasinya bekerja |
| E-WIFI-EAP-CA | FAIL | A/B | B, 0 | Sertifikat CA untuk EAP tidak bisa dipakai | `eap_ca=sd` tetapi `/CERT/EAP_CA.PEM` tidak ada atau bukan PEM yang valid, atau `eap_ca=bundle` tanpa `eap_domain` | Pasang file CA, atau isi `eap_domain` |
| E-WIFI-EAP-NOVERIFY | WARN | A/B | B, 0 | Server RADIUS tidak diverifikasi (`eap_ca=none`) | Dipilih di config | AP palsu bisa menerima password dalam bentuk teks biasa (TTLS-PAP). Ambil CA server, lalu pakai `eap_ca=sd` atau `bundle` |
| E-WIFI-CONNECT | FAIL | A/B | 0, R | Gagal tersambung, tapi bukan karena kredensial (detail: kode alasan, misalnya 2, 200, 205) | Sinyal lemah, AP sibuk atau menolak asosiasi, interferensi | Lihat RSSI di pindaian Langkah 0, dekatkan node ke AP. Tidak dihitung ke `E-WIFI-EAP-PAUSE`, jadi tidak mengancam akun SSO |
| E-WIFI-NOIP | FAIL | A/B | 0, R | Tersambung tapi tidak mendapat IP | DHCP penuh atau diblokir | Cek router |
| E-WIFI-SWITCH | INFO | A/B | R | Pindah profil Wi-Fi (detail: asal, tujuan, alasan) | Profil sebelumnya putus atau tidak terlihat | Normal. Kalau sering, cek sinyal kedua jaringan di pindaian Langkah 0 |
| E-WIFI-EAP-PAUSE | WARN | A/B | R | Profil `eap` dihentikan 60 menit setelah 3 kali kredensial ditolak (bukan sekadar gagal tersambung) | Password salah atau password SSO sudah diganti | Pasang SECRET.TXT dengan password baru, lalu reset. Penghentian ini melindungi akun SSO dari penguncian karena gagal login berulang |
| E-WIFI-PORTAL | FAIL | A/B | 0, R | Jaringan meminta login lewat halaman web (cek `generate_204` tidak menjawab 204) | Captive portal, misalnya UGM-Hotspot | Tidak didukung. Pakai jaringan PSK atau Enterprise. Lihat daftar jaringan hasil pindaian di Langkah 0 |
| E-WIFI-WEAK | WARN | A/B | 0, R | Rata-rata RSSI 5 menit (10 sampel tiap 30 s) < −75 dBm. Hilang kalau rata-rata ≥ −72 dBm dan kode sudah aktif ≥ 10 menit (v1.0.4; sebelumnya satu sampel, sehingga berkedip). Semua angka ASUMSI | Jarak, dinding, posisi antena | Pindahkan node atau router |
| E-WIFI-FLAP | WARN | A/B | R | Putus lebih dari 5 kali per jam | Sinyal lemah, interferensi | Lihat E-WIFI-WEAK |

## MQTT: broker EMQX

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-MQTT-DNS | FAIL | A/B | 0, R | Alamat broker tidak bisa diterjemahkan. Sejak v1.0.5 error transport MQTT (DNS, TCP, TLS) diabaikan selama Wi-Fi belum tersambung dengan IP, jadi tidak ada lagi `E-MQTT-DNS` palsu 0,1 s setelah boot | Tidak ada internet, salah ketik alamat | Cek `mqtt_uri` dan koneksi internet |
| E-MQTT-TCP | FAIL | A/B | 0, R | Tidak bisa membuka koneksi ke port 8883 | Firewall memblokir 8883, atau **deployment EMQX berhenti karena kuota habis** | Uji dari laptop dengan MQTTX di jaringan yang sama. Cek status deployment di console EMQX |
| E-MQTT-TLS | FAIL | A/B | 0, R | Handshake TLS gagal | Sertifikat CA tidak cocok, alamat memakai IP bukan hostname | Pakai hostname. Coba `mqtt_ca=sd` dengan file CA dari EMQX |
| E-MQTT-AUTH | FAIL | A/B | 0, R | Broker menolak login | Username atau password salah, SNI tidak terkirim (EMQX menjawab kode 0x5) | Cek kredensial di console EMQX dan di CONFIG.TXT |
| E-MQTT-PUBACK | WARN | A/B | 0, R | PUBACK tidak datang dalam 10 s | Jaringan lambat, broker sibuk | Kalau sering, cek sinyal |
| E-MQTT-BACKLOG | WARN | A/B | R | Record tertua yang belum terkirim berumur > 1 jam | Koneksi sering putus, kirim ulang tertinggal, broker berhenti | Biarkan node menyusul. Kalau tidak turun, cek kuota EMQX |

## IR, GRILLE, ACT: aktuasi

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-IR-TX-FAIL | FAIL | A/B | 0, R | Pengiriman RMT gagal | Error driver | Laporkan dengan log |
| E-IR-RX-STUCK | WARN | A/B | 0 | Keluaran TSOP LOW terus saat diam | TSOP rusak, terkena cahaya lampu atau matahari langsung | Ganti posisi atau TSOP |
| E-IR-LOOPBACK | WARN | A/B | 0 | TSOP tidak menangkap pantulan sinyal uji | Tidak ada kertas pemantul, LED IR mati, arah LED salah | Taruh kertas putih 5 sampai 10 cm di depan LED dan TSOP, ulangi. Cek LED lewat kamera HP |
| E-IR-CODE-MISSING | WARN | A/B | R | File kode IR untuk state yang diminta tidak ada | Belum direkam (P1), salah nama file, atau `acN_lib` salah | Rekam dan simpan sebagai `/IRCMD/<LIB>/<STATE>.TXT` |
| E-IR-BUF-FULL | WARN | A/B | P1 | Tangkapan IR memenuhi buffer, sinyal mungkin terpotong | Frame remote sangat panjang | Jangan pakai tangkapan itu. Laporkan, ukuran buffer dinaikkan di firmware. Catatan: Daikin yang berhenti di 275 durasi **bukan** buffer penuh, tetapi cacat jendela gabung v1.0.4 (diperbaiki v1.0.5, lihat PERUBAHAN F1) |
| E-GRILLE-ABSENT | WARN | A/B | B, 0, R | Grille yang dikonfigurasi (`acN_grille` bukan `none`) tidak terbaca (detail: id AC) | Header belum ada, kabel lepas, alamat salah | Cek kabel dan alamat. AC yang sengaja tanpa grille (`none`, misalnya AC ketiga varian B) tidak memunculkan kode ini; perintah ke AC itu selalu `sent_unverified` |
| E-GRILLE-CONDENSE | INFO | A/B | R | RH grille ≥ 98% lebih dari 10 menit | Udara keluar AC mendekati titik embun | Amati di P3. Suhu biasanya tetap terbaca |
| E-ACT-NOT-CONFIRMED | WARN | A/B | R | Perintah tidak terkonfirmasi dalam jendela verifikasi (detail: id AC) | LED tidak tepat mengarah, kode IR salah merek, AC dalam mode lain, ambang terlalu tinggi | Ulangi P4, cek `acN_lib`, tinjau ambang dari P3 |
| E-ACT-SERVO-NOPWR | WARN | A | 0, R | Servo tidak bisa bergerak karena adaptor lepas. Sejak v1.0.5 hanya dari `vmon` (+5VA < 4,0 V), jadi praktis hanya varian A dengan `vmon=1` | Adaptor dicabut atau padam | Perintah ke AC yang posisinya berbeda dari posisi servo terakhir ditolak sampai adaptor kembali |
| E-ACT-AIM-UNSET | WARN | A/B | B, 0 | `ac_count` > 1 tetapi `servo=0` atau `acN_aim_us` belum ditetapkan | P4 belum dijalankan | Jalankan P4, lalu isi `acN_aim_us` |

## DATA: alur data

| Kode | Tingkat | Varian | Muncul | Arti | Penyebab umum | Tindakan |
|---|---|---|---|---|---|---|
| E-DATA-QUEUE-FULL | FAIL | A/B | R | Antrean sampler ke storage penuh, record dibuang | Storage macet (SD sangat lambat) | Lihat E-SD-SLOW dan E-SD-WRITE |
| E-DATA-SLOT-MISSED | WARN | A/B | R | Slot sampling terlewat | Siklus terlalu lama (pemulihan bus berulang), task tertahan | Kalau sering, lihat E-I2C-ERR-RATE |

## Event tanpa kode error

Baris ini muncul di EVENTS.LOG dan topik `event` dengan kolom state kosong (`null`). Bukan kode di `health_codes.h`, jadi tidak memengaruhi LED.

| Event | Tingkat | Arti |
|---|---|---|
| BOOT | INFO | Boot baru (detail: `reset=`, `fw=`, `cfg=`, `run=`). Ditulis setelah event config, SECRET.TXT, dan `E-SYS-RESET-*` dari boot yang sama, jadi bukan selalu baris pertama satu boot. Kelompokkan per kolom `boot` |
| TIME_SYNC | INFO | Jam disinkronkan (detail: sumber dan koreksi) |
| SD_BACK | INFO | Kartu SD kembali setelah gagal atau dicabut aman |
| RAMQ_FLUSH | INFO | Isi antrean RAM ditulis ke SD (detail: jumlah record) |
| IR_SENT | INFO | Kode IR dikirim (detail: AC, id perintah, state) |
| REC_LOST | FAIL | Record belum terkirim terbuang dari antrean RAM (detail: boot, seq). Data hilang permanen |
| RAMQ_DROP_SENT | WARN | v1.0.4: record yang sudah sampai broker terbuang dari antrean RAM sebelum ditulis ke SD (detail: boot, seq). Data ada di broker, tidak ada di SD |
| EVENTS_DROPPED | WARN | v1.0.4: sejumlah baris event terbuang karena antrean penuh (detail: jumlah). Di EVENTS.LOG: antrean penulis 48 baris saat SD lama tidak bisa ditulis, atau antrean event awal boot 24. Di MQTT: antrean 32 saat lama putus |
| SELFTEST, DIAG | sesuai hasil | Ringkasan Langkah 0 dan `run=diag` |

---

## Kode yang wajar muncul saat uji meja lewat USB

Saat node dijalankan hanya dari USB laptop (adaptor dicabut sesuai SOP backfeed S1), kode berikut **wajar** dan tidak membuat Langkah 0 gagal:

- `E-PWR-ADAPTER-UNKNOWN` (event sekali, v1.0.5). `E-PWR-ADAPTER-LOST` hanya muncul di Langkah 0 atau dengan `vmon=1`
- `E-MQ-NOPWR` (B), atau bagian MQ dilewati (A)
- `E-MQ-WARMUP`
- `E-WIFI-NOSSID` kalau memang tanpa jaringan
- `E-ACT-AIM-UNSET` selama P4 belum dijalankan
- `E-ACT-SERVO-NOPWR` di Langkah 0 hanya kalau `vmon=1` dan +5VA hilang (v1.0.5)
- `E-WIFI-NOTFOUND` untuk profil 2 kalau hotspot HP sedang tidak dinyalakan (tingkatnya WARN selama profil 1 tersambung)
- `E-PWR-MQ-STUCK-ON` di varian B dengan hardware saat ini **bukan** kode yang wajar: itu temuan nyata (MQ_EN tidak memutus catu modul), dicatat sampai rework diperbaiki

`E-CFG-PLACEHOLDER` **tidak** termasuk: kosongkan atau isi kunci yang masih `ISI-`.
