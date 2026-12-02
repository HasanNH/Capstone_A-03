# Panduan Uji Diagnostik `run=diag` · Node A-03

Versi 1.1 (16 Oktober 2026). Berlaku untuk firmware v1.0.3 dan v1.0.4 (isi `run=diag` sama; v1.0.4 memperbaiki cacat lain, lihat `PERUBAHAN.md`), varian A dan B. Disarankan langsung memakai v1.0.4. Titik ukur di panduan ini memakai nama komponen skematik **varian B** (Q2, Q4, J11, J12, J15, R12, R19). Varian A memakai nama yang sama untuk rangkaian saklar MQ dan servo, tapi cocokkan dulu dengan skematik A sebelum mengukur.

Semua uji di sini **opsional**. Pilih yang dibutuhkan saja. Detail teknis dan kriteria ada di `SPESIFIKASI_FIRMWARE.md` bagian 13.4.

---

## 0. Persiapan umum (sekali)

### 0.1 Flash firmware v1.0.4

1. Ekstrak zip yang **sesuai varian**: `a03fw_B_v1.0.4.zip` untuk N02, `a03fw_A_v1.0.4.zip` untuk N01. Flash zip A ke board B membuat SD gagal dan GPIO10 konflik (pernah terjadi, handover 8.5).
2. Tutup monitor dan VS Code yang membuka folder `build` lama (kalau tidak, `fullclean` gagal "file being used by another process"). Kalau folder proyek berisi `sdkconfig` dari versi lama, hapus file itu dulu (v1.0.4 menambah partisi coredump dan opsi baru di `sdkconfig.defaults`, panduan varian bagian 4).
3. Di terminal ESP-IDF v6.1:
   ```
   cd a03fw_B
   idf.py set-target esp32s3
   idf.py build
   idf.py -p COM4 flash -a monitor
   ```
   `-a` menulis penuh. Untuk flash berikutnya cukup `idf.py -p COM4 flash monitor`.
4. Banner boot harus menampilkan `fw 1.0.4` dan `hw=B` (atau `hw=A`).

### 0.2 Siapkan CONFIG.TXT untuk diag

Pakai CONFIG.TXT node yang biasa, lalu ubah dan tambahkan baris ini:

```
run=diag
diag_steps=mqoff,servooff
diag_hold_s=60
diag_load_s=30
diag_ports=8883,8084,443
diag_eap_user=a03-diag-tidak-ada
diag_reboots=20
diag_auto_restart=1
```

- `diag_steps` berisi langkah yang mau dijalankan, dipisah koma. Kalau kosong, node hanya menampilkan daftar langkah lalu diam.
- Urutan jalan **selalu tetap** (bootloop, mqoff, adcnoise, servooff, ir, ports, eapreason, brownout), tidak mengikuti urutan penulisan.
- Kunci `diag_*` dan `run=` tidak masuk hash cfg (v1.0.4). Kembali ke `run=node` tidak mengubah `cfg` data.

### 0.3 Sumber daya dan konsol

| Kebutuhan | Cara |
|---|---|
| Melihat konsol sambil adaptor terpasang | Kabel USB **tanpa VBUS**, kecuali uji S1 sudah membuktikan ada dioda antara VBUS dan pin 5V. Pin 5V SuperMini tersambung langsung ke keluaran boost (+5V), jadi USB dan adaptor bersamaan tanpa dioda berarti dua sumber 5 V beradu |
| Tanpa konsol | Ikuti jadwal waktu di tiap langkah (disebut "linimasa"). Hasil tetap tersimpan di `/SYS/DIAG.TXT` |
| Multimeter | Mode DC volt, probe hitam ke GND (misalnya J11 pin 2, J15 pin 3, atau pin GND SuperMini) |

### 0.4 Membaca hasil

Setiap jalan menambah satu blok ke `/SYS/DIAG.TXT` (file tidak ditimpa). Blok diawali header:

```
== DIAG  hw=B  node=N02  fw=1.0.4  boot=57  reset=POWERON  t_src=none  up=4s ==
   langkah: mqoff,servooff
mqoff     PASS  MQ_EN memutus modul. Usulan mq_off_mv=...
                mq0: acuan ON ... mV, lantai OFF ... mV ...
servooff  UKUR  catat VCC servo, gate/source Q2, ...
HASIL     1 PASS, 0 WARN, 0 FAIL, 0 SKIP, 2 UKUR
```

| Hasil | Arti |
|---|---|
| PASS | Lolos menurut kriteria firmware |
| WARN | Jalan, tapi ada yang perlu diperhatikan |
| FAIL | Gagal. Lihat baris catatan di bawahnya |
| SKIP | Tidak dijalankan (syarat tidak terpenuhi, misalnya `servo=0`) |
| UKUR | Firmware tidak bisa menilai. Hasilnya angka multimeter atau pengamatanmu: **wajib dicatat di logbook** |

### 0.5 Keluar dari diag

Di akhir, heater dan servo dimatikan, konsol menampilkan `DIAG SELESAI`, lalu node diam. Ambil kartu (tahan BOOT 3 detik dulu kalau mode lain sedang jalan; di diag cukup cabut daya), ganti `run=` ke langkah semula, pasang lagi, RST.

### 0.6 Urutan sesi yang disarankan

| Sesi | `diag_steps` | Sumber daya | Tujuan |
|---|---|---|---|
| 1 | `mqoff,servooff` | Adaptor di J1 | Cek saklar MQ dan servo dalam kondisi deploy |
| 2 | `mqoff,servooff` | USB saja (adaptor dicabut) | Pembanding. Kalau sesi 1 lolos dan sesi 2 gagal, penyebabnya rel +5VA mati tanpa adaptor (lihat 1.6) |
| 3 | `ir` | Bebas | Cek IR |
| 4 | `ports` | Bebas, di posisi node sebenarnya | Port dari UGM-Secure dan hotspot |
| 5 | `eapreason` | Bebas | Kode alasan penolakan EAP. **Sekali saja** |
| 6 | `adcnoise` | Adaptor, setelah node menyala lama | Menentukan `mq_samples` |
| 7 | `bootloop` | Bebas | Uji T2 bus 2 (B) |
| 8 | `brownout` | Adaptor, lalu baterai saja | Kekuatan catu |

Jangan gabungkan `mqoff` dengan `adcnoise` dalam satu jalan: `mqoff` mematikan heater, sehingga `adcnoise` sesudahnya mengukur MQ yang baru dipanaskan lagi.

---

## 1. `mqoff`: apakah MQ_EN benar-benar mematikan modul MQ

### 1.1 Kenapa uji ini perlu

Uji 13 Oktober (handover 8.2) menunjukkan keluaran MQ **tidak berubah** saat MQ_EN = 0. Selama itu belum beres:
- kolom `heater`, `heat_s`, dan q = 8 hanya mencerminkan **perintah**, bukan kondisi heater sebenarnya;
- selftest B memberi PASS MQ yang palsu;
- `mq_off_mv` (ambang "modul mati") tidak bisa ditetapkan dari data.

### 1.2 Cara kerja rangkaian (skematik B)

```
+5VA ──┬──────────── source Q4 (pin 2)
       R19 100k
       ├──────────── gate Q4 (pin 1) ── kolektor Q5
       │                                  basis Q5 ← R17 4,7k ← MQ_EN (GP6)
                     drain Q4 (pin 3) ── +5VD ── J11/J12 pin 1 (VCC modul MQ)
```

- **MQ_EN = 0:** Q5 mati. R19 menarik gate ke +5VA, jadi Vgs ≈ 0 V dan Q4 (P-MOSFET) mati. +5VD = 0 V.
- **MQ_EN = 1:** Q5 menyala dan menarik gate ke GND. Vgs ≈ −5 V, Q4 menyala, +5VD ≈ +5VA.
- Syaratnya: **R19 harus tersambung ke rel yang sama dengan source Q4.** Kalau source mendapat 5 V tapi R19 ke rel yang mati, gate tertarik ke ~0 V dan Q4 menyala terus walaupun MQ_EN = 0.

### 1.3 Persiapan

- `diag_steps=mqoff`, `diag_hold_s=60` (atau lebih kalau butuh waktu mengukur; minimal 20 s).
- Kedua modul MQ terpasang di J11 dan J12.
- Sumber daya sesuai sesi (lihat 0.6).
- Multimeter siap, probe hitam di GND.

### 1.4 Linimasa setelah RST

| Waktu (kira-kira) | Kondisi | Yang kamu lakukan |
|---|---|---|
| 0 sampai 5 s | Boot | Tunggu |
| 5 sampai 25 s | Heater **ON** (fase acuan 20 s) | Ukur sekali gate Q4 dan +5VD: gate harus jauh di bawah source, +5VD ≈ source. Ini acuan "saklar menyala" |
| 25 s sampai 25 + `diag_hold_s` | Heater **OFF** (MQ_EN = 0). Konsol menampilkan instruksi dan nilai mV tiap 10 s | Ukur 4 titik di 1.5 |
| Sesudahnya | Ringkasan ditulis | Catat hasil |

### 1.5 Titik ukur saat OFF

| No | Titik | Cara menyentuh | Harusnya |
|---|---|---|---|
| 1 | VCC modul MQ | J11 pin 1 dan J12 pin 1 (atau pin VCC di modul MQ) | ~0 V |
| 2 | Source Q4 (rel +5VA) | Pin 2 Q4, atau ujung atas R19 | ~5 V |
| 3 | Gate Q4 | Pin 1 Q4, atau ujung bawah R19 / kolektor Q5 | Sama dengan source (selisih < 0,3 V) |
| 4 | Drain Q4 (rel +5VD) | Pin 3 Q4 | ~0 V |
| Tambahan | GP6 (MQ_EN) | Pin GP6 SuperMini | ~0 V (membuktikan firmware memang menahan LOW) |

### 1.6 Cara membaca hasil ukur

| VCC modul (no. 1) | Gate (no. 3) | Drain (no. 4) | Kesimpulan | Tindakan |
|---|---|---|---|---|
| ~0 V | = source | ~0 V | Saklar bekerja | Lanjut ke 1.7 |
| 4,3 sampai 4,6 V | = source | 4,3 sampai 4,6 V | Arus lewat **body diode**: Q4 terpasang terbalik, part bukan AO3401A, atau footprint tidak cocok. PERHITUNGAN: 5,0 V − 0,4 sampai 0,7 V tegangan maju dioda | Cek marking Q4 dan orientasinya. Cocokkan pinout datasheet dengan pad PCB |
| ~5 V | jauh di bawah source (mendekati 0 V) | ~5 V | **Pull-up R19 ke rel yang mati.** Biasanya karena rework: source Q4 diberi 5 V, tapi R19 masih di +5VA lama yang tidak bertegangan tanpa adaptor | Sambungkan ujung atas R19 ke rel yang sama dengan source Q4. Bandingkan sesi 1 (adaptor) dan sesi 2 (USB): pola ini biasanya hanya muncul saat adaptor tidak terpasang |
| ~5 V | = source | ~5 V | Q4 rusak (tembus) walau Vgs ≈ 0 | Ganti Q4 |
| ~5 V | = source | ~0 V | Modul MQ dicatu dari **jalur lain**, tidak lewat +5VD | Telusuri kabel VCC modul, cek kabel jumper rework |

Hal yang sama berlaku untuk servo (bagian 4) dengan Q2 dan R12.

### 1.7 Cara membaca DIAG.TXT

Baris catatan per kanal:

```
mq0: acuan ON 83.0 mV, lantai OFF (maks 10 s terakhir) 4.1 mV, min 3.8 mV, turun < 50 mV
     turun setelah 2.0 s
```

- **acuan ON:** rata-rata 10 detik terakhir fase ON.
- **lantai OFF:** nilai tertinggi di 10 detik terakhir fase OFF. Ini "nol" sebenarnya kanal itu (offset ADC dan sisa muatan).
- **turun setelah:** detik sejak MQ_EN = 0 sampai keluaran di bawah `mq_off_mv`.

| Hasil | Arti | Tindakan |
|---|---|---|
| FAIL "tidak mematikan modul MQ dalam 10 s" | Ada kanal yang tidak turun di bawah `mq_off_mv` dalam 10 s (batas 10 s itu ASUMSI, spesifikasi 13.3) | Pakai tabel 1.6. Sampai beres, catat di laporan bahwa metadata heater hanya perintah |
| WARN "celah ... hanya X mV" | MQ_EN bekerja, tapi jarak lantai OFF ke acuan ON terendah < 30 mV (ASUMSI). Deteksi "modul mati" tidak bisa diandalkan | Kemungkinan RL modul kecil. Baca kode resistor RL di modul: `102` = 1 kΩ, `103` = 10 kΩ. PERHITUNGAN dari data B: 83 mV dan 582 mV sama-sama memberi Rs ≈ 35 kΩ kalau RL-nya 1 kΩ dan 10 kΩ. Seragamkan RL keempat modul |
| PASS "Usulan mq_off_mv=..." | Saklar bekerja dan celahnya cukup. Usulan = lantai OFF + 1/3 celah (aturan ASUMSI, dipilih supaya lebih dekat ke lantai daripada ke nilai hidup) | Isi `mq_off_mv` dengan usulan itu, lalu catat dasar angkanya di logbook |

Data per detik ada di `/SYS/DIAG_MQ.CSV` (kolom `t_s,fase,mq0_mv,mq1_mv,v5d_mv,v5a_mv`). Bisa digrafikkan untuk laporan: bentuk kurva turun saat OFF menunjukkan seberapa cepat kapasitor modul kosong.

### 1.8 Catatan

- Uji ini mematikan heater, jadi pemanasan MQ135 (proposal: 24 jam) ikut terulang. Jangan jalankan di tengah kampanye data.
- Di varian A dengan `vmon=1`, kolom `v5d_mv` di CSV memberi bukti tegangan +5VD tanpa multimeter.

---

## 2. `adcnoise`: berapa `mq_samples` yang cukup

### 2.1 Kenapa uji ini perlu

Setiap bacaan MQ adalah rata-rata N cuplikan (`mq_samples`, sekarang 32). Proposal 4.5.1 mensyaratkan rata-rata beberapa puluh cuplikan, tapi nilai N belum didukung data (NEED DATA). N terlalu kecil membuat data berderau. N terlalu besar membuang waktu siklus tanpa manfaat.

### 2.2 Prinsipnya

Kalau derau ADC acak dan tidak berkorelasi, simpangan baku rata-rata N cuplikan turun sebesar 1/√N (PERHITUNGAN: N = 4 menurunkan derau menjadi 1/2, N = 16 menjadi 1/4). Begitu derau berfrekuensi rendah (drift sensor, riak catu heater) yang dominan, menambah N tidak lagi menurunkan simpangan. Titik "lutut" itu nilai N yang dicari.

### 2.3 Persiapan

- Node sudah menyala **lama** dengan heater ON, misalnya setelah beberapa jam di `run=logger`. Ganti CONFIG ke `run=diag` lalu RST. Kalau MQ_EN bekerja, heater mati beberapa detik saat boot, dan itu masih bisa diterima.
- `diag_steps=adcnoise` saja.
- Ruangan tenang: jangan bernapas di dekat sensor atau membuka pintu selama uji.

### 2.4 Linimasa

Heater dinyalakan, lalu untuk N = 1, 4, 8, 16, 32, 64, 128 diambil 20 bacaan per kanal.
- Varian A (ADS1115, sekitar 9 ms per cuplikan): sekitar 2 menit total.
- Varian B (ADC internal): kurang dari 1 menit.

### 2.5 Cara membaca tabel

```
   N  ms/baca  mq0_rata  mq0_s_antar  mq0_sd_dalam  mq1_rata  mq1_s_antar  mq1_sd_dalam
   1      2.4      83.1         9.80          0.00     582.0         2.71          0.00
  32     70.5      83.0         1.80          9.95     581.8         0.55          2.70
```

| Kolom | Arti |
|---|---|
| `ms/baca` | Waktu satu bacaan satu kanal. Waktu siklus MQ ≈ 2 × nilai ini |
| `rata` | Rata-rata 20 bacaan (mV di pin ADC) |
| `s_antar` | Simpangan baku antara 20 bacaan. **Ini derau yang masuk ke data** |
| `sd_dalam` | Rata-rata simpangan cuplikan di dalam satu bacaan (kolom `mqN_sd` di CSV). Kira-kira derau satu cuplikan |

Baris PASS menyebut N terkecil yang `s_antar`-nya paling besar 1,25 × nilai di N = 128 untuk kedua kanal. Aturan 1,25 itu ASUMSI. Lihat juga tabelnya:
- Kalau `s_antar` terus turun sampai N = 128, derau masih acak: N besar masih berguna, selama waktu siklus memadai.
- Kalau `s_antar` mendatar sejak N kecil, yang dominan adalah drift atau riak catu: menaikkan N tidak menolong, cari sumber riaknya.

### 2.6 Tindakan

Isi `mq_samples` dengan N yang dipilih, lalu tulis di laporan: tabel ini, aturan pilih, dan waktu siklus yang dihasilkan. Ulangi uji untuk varian lain, karena ADC internal B jauh lebih berderau daripada ADS1115.

---

## 3. `ir`: LED IR dan TSOP bekerja

### 3.1 Persiapan

- Kertas putih 5 sampai 10 cm di depan LED IR (J16) dan TSOP/VS1838A (U7), tidak terkena matahari langsung.
- `diag_steps=ir`.

### 3.2 Yang terjadi

Node mengirim pola uji 20 kali dan menghitung berapa kali TSOP menangkap pantulannya (minimal 5 pulsa per percobaan).

### 3.3 Hasil

| Hasil | Arti | Tindakan |
|---|---|---|
| PASS ≥ 18/20 | TX dan RX bekerja | |
| WARN 1 sampai 17 | Pantulan lemah atau terganggu | Dekatkan kertas, jauhkan dari lampu. Cek arah LED |
| FAIL 0/20 | Tidak ada yang tertangkap | Lihat LED lewat kamera HP (cahaya IR terlihat ungu di kamera). Kalau LED tidak menyala: cek polaritas LED, R10 33 Ω, Q1, dan sinyal GP13. Kalau LED menyala: cek VS1838A (3V3, GND, keluaran ke GP1) |

PERHITUNGAN arus LED (ASUMSI Vf LED 1,3 V, Vce(sat) Q1 0,2 V): I = (5,0 − 1,3 − 0,2) / 33 Ω ≈ 106 mA saat pulsa. Arus basis Q1 ≈ (3,3 − 0,8) / 1 kΩ ≈ 2,5 mA, jadi Q1 jenuh selama hFE ≥ sekitar 42. Batas arus pulsa LED: cek datasheet LED yang dipakai.

---

## 4. `servooff`: servo diam saat SERVO_EN = 0

### 4.1 Kenapa uji ini perlu

Servo berdengung dengan VCC sekitar 4,4 V walaupun SERVO_EN dan PWM LOW (handover bagian 1). Rangkaian saklarnya sama dengan MQ: Q2 (AO3401A), pull-up R12 100k ke +5VA, Q3 dari SERVO_EN (GP12).

### 4.2 Persiapan

- Servo **terpasang** di J15. Saat logging servo biasanya dicabut, jadi pasang dulu.
- Lengan servo dan LED IR bebas bergerak (fase 2 menyapu 1000 sampai 2000 µs).
- `diag_steps=servooff`. Fase 2 hanya jalan kalau `servo=1`.

### 4.3 Linimasa dan titik ukur

| Fase | Lama | Kondisi | Ukur atau amati |
|---|---|---|---|
| 1 | `diag_hold_s` | SERVO_EN = 0, PWM LOW | J15 pin 2 (VCC servo): harus ~0 V. Source Q2 / ujung atas R12: ~5 V. Gate Q2 / ujung bawah R12: harus sama dengan source. J15 pin 1 (PWM): ~0 V. **Dengarkan:** servo harus diam |
| 2a | 5 s | SERVO_EN = 1, pulsa tengah (1500 µs) | Servo bergerak ke tengah lalu diam. VCC servo ≈ rel |
| 2b | sekitar 2 s | Sapuan min, maks, tengah | Gerak penuh, tidak mentok, tidak reset |

### 4.4 Cara membaca

Pakai tabel 1.6 dengan Q2 menggantikan Q4 dan R12 menggantikan R19. Tambahan khusus servo:

| Pengamatan | Arti |
|---|---|
| VCC servo ~0 V tapi tetap berdengung | Tidak mungkin tanpa catu. Cek ulang titik ukurnya |
| VCC servo ~4,4 V, gate = source | Body diode Q2 (lihat 1.6) |
| VCC servo ≈ rel, gate rendah | Pull-up R12 ke rel mati (rework) |
| Bergerak dan diam normal di fase 2 | Saklar dan PWM bekerja; masalah hanya di kondisi OFF |
| Node reset saat sapuan | Lonjakan arus servo menjatuhkan catu. Lanjut ke uji `brownout` |

Catat di logbook: angka multimeter fase 1, ada atau tidaknya dengung, dan perilaku fase 2.

---

## 5. `ports`: port yang terbuka dari jaringan yang dipakai

### 5.1 Kenapa uji ini perlu

Kalau UGM-Secure memblokir port 8883, node tidak bisa mengirim data ke EMQX. Pilihan penggantinya (WebSocket 8084, router 4G, atau minta DTI) tergantung port mana yang terbuka.

### 5.2 Persiapan

- Node di **posisi pemasangan sebenarnya** (sinyal dan jaringannya bisa beda dengan meja kerja).
- Profil Wi-Fi terisi. Untuk UGM-Secure: blok `wifi1_*` dan `eap_*`, password di SECRET.TXT.
- `mqtt_uri` terisi (host broker diambil dari situ).
- `diag_steps=ports`. Opsional `diag_ports=8883,8084,443`.

### 5.3 Yang terjadi, per profil

1. Pindai dan sambung profil itu (termasuk login EAP), lalu cek captive portal.
2. DNS: nama host broker diterjemahkan ke IP.
3. TCP ke setiap port di `diag_ports`, batas 5 s per port.
4. Satu permintaan NTP langsung (UDP 123) ke `ntp_server` dan `ntp_server2`, batas 3 s.
5. HTTP `generate_204` (cek captive portal dan cadangan jam dari header `Date`).
6. Putus, lanjut ke profil berikutnya.

### 5.4 Cara membaca

Contoh catatan:

```
p1 UGM-Secure: tersambung, RSSI -63 dBm
DNS xxxx.emqxsl.com: 13.x.x.x
TCP  8883: tertutup/timeout (5001 ms)
TCP  8084: TERBUKA (35 ms)
TCP   443: TERBUKA (30 ms)
NTP UDP 123 pool.ntp.org: gagal (3000 ms), time.google.com: gagal (3000 ms)
HTTP generate_204: 204, header Date ada
ports     WARN  p1: 8883 tertutup, port lain terbuka. MQTT lewat wss:// butuh perubahan firmware kecil
```

| Hasil | Arti | Tindakan |
|---|---|---|
| PASS, 8883 terbuka | MQTT normal bisa dipakai | Tidak ada perubahan |
| WARN, 8883 tertutup tapi 8084 terbuka | WebSocket TLS bisa jadi jalan keluar | Kabari aku: firmware perlu menerima `wss://` (perubahan kecil, transport WebSocket sudah aktif di build) |
| FAIL, semua tertutup | Jaringan hanya membuka port standar, atau broker berhenti | Cek dulu deployment EMQX di console (kuota habis = TCP gagal juga). Kalau broker hidup: router 4G sendiri atau minta DTI |
| FAIL di baris sambung profil | Login atau sinyal gagal, port tidak diuji | Lihat kode alasan, cek kredensial dan `eap_ca` |
| DNS gagal | Nama broker tidak bisa diterjemahkan | Cek `mqtt_uri`, coba dari laptop di jaringan yang sama |
| NTP gagal di kedua server | UDP 123 diblokir | Masih bisa jalan: jam diambil dari header HTTP `Date` (±1 s, `E-TIME-HTTP`). Catat di laporan |
| HTTP bukan 204 | Jaringan meminta login web (captive portal) | Jaringan itu tidak didukung |
| RSSI < −75 dBm | Sinyal lemah di posisi node | Bug `E-WIFI-WEAK` berkedip akan sering muncul. Pertimbangkan pindah posisi |

Bandingkan juga dengan laptop di jaringan yang sama: `Test-NetConnection <host> -Port 8883` di PowerShell.

---

## 6. `eapreason`: kode alasan saat login EAP ditolak

### 6.1 Kenapa uji ini perlu

Firmware punya pelindung akun SSO: kalau kredensial ditolak 3 kali berturut-turut, profil EAP dijeda 60 menit (`E-WIFI-EAP-PAUSE`). Pelindung ini hanya aktif kalau kode alasan penolakan termasuk daftar `reason_is_auth` (15, 23, 202, 204). Kode yang benar-benar dikirim UGM-Secure saat password salah **BELUM DIKETAHUI**. Kalau tidak ada di daftar, node akan terus mencoba login (sampai puluhan kali per jam), dan akun bisa terkunci.

### 6.2 Kenapa memakai username palsu

Menguji dengan password salah di akun asli justru memicu risiko yang mau dicegah. Server RADIUS menolak username yang tidak ada dengan cara yang sama (Access-Reject), jadi kode alasan di sisi node seharusnya sama, tanpa menyentuh akun siapa pun.

### 6.3 Persiapan

- Profil `eap` terisi seperti biasa (`wifi1_auth=eap`, `eap_anon`, `eap_user`, dan seterusnya).
- `diag_eap_user` berisi nama yang **pasti tidak ada**. Default `a03-diag-tidak-ada` sudah cukup. Jangan isi dengan username siapa pun.
- `diag_steps=eapreason`.

### 6.4 Yang terjadi

1. Firmware mengganti sementara `eap_user` dengan `diag_eap_user`, identitas luar dengan `diag_eap_user@<domain dari eap_anon>`, dan password dengan teks palsu.
2. Login 2 kali dengan jeda 15 s.
3. Kredensial asli dikembalikan.
4. Kalau `diag_eap_user` sama dengan `eap_user`, uji **dibatalkan** otomatis.

Selama uji, EVENTS.LOG akan mencatat `E-WIFI-EAP-FAIL`. Itu wajar.

### 6.5 Cara membaca

| Hasil | Arti | Tindakan |
|---|---|---|
| PASS "alasan X/Y dikenali" | Pelindung akun akan aktif kalau password asli salah | Catat angka X dan Y di logbook |
| FAIL "alasan X/Y TIDAK dikenali" | Pelindung tidak akan aktif | **Kirim angka itu ke aku.** Firmware perlu menambahkan kode itu ke `reason_is_auth` sebelum deploy dengan UGM-Secure |
| WARN "jaringan MENERIMA kredensial palsu" | Tidak wajar | Pastikan SSID itu benar UGM-Secure, bukan AP lain bernama sama |
| SKIP | Tidak ada profil eap, SSID tidak terlihat, atau CA salah | Perbaiki config, ulangi |

Jalankan **sekali** saja. Uji ini tetap menghasilkan 2 login gagal di server untuk username palsu.

---

## 7. `bootloop`: bacaan SHT31 pertama setelah banyak boot (uji T2)

### 7.1 Kenapa uji ini perlu

Di varian B, SDA2 berada di GPIO43 (TX), tempat log ROM keluar setiap boot sebelum firmware jalan. Firmware mereset bus 2 dan SHT31 di setiap boot, tapi buktinya belum ada. Panduan B bagian 15 meminta 20 kali RST, 20 kali cabut-pasang daya, dan 20 kali restart software. Uji ini mengotomatiskan pencatatannya.

### 7.2 Persiapan

- Kartu SD wajib ada (hitungan boot disimpan di SD).
- `diag_steps=bootloop` **saja**. Langkah lain baru jalan setelah semua boot tercatat.
- `diag_reboots=20`.

### 7.3 Tiga sesi

| Sesi | Config | Cara | Jenis reset yang tercatat |
|---|---|---|---|
| A. Restart software | `diag_auto_restart=1` | RST sekali, lalu node restart sendiri tiap ±5 s sampai 20 boot (sekitar 2 menit) | SW |
| B. Tombol RST | `diag_auto_restart=0` | Setelah tiap boot konsol meminta RST. Tekan RST 20 kali, jeda beberapa detik | biasanya POWERON atau EXT (tergantung chip) |
| C. Cabut-pasang daya | `diag_auto_restart=0` | **Lepas baterai** (kalau tidak, UPS menjaga node tetap hidup), cabut-pasang adaptor atau USB 20 kali | POWERON |

**Sebelum tiap sesi baru, hapus `/SYS/DIAG_BOOT.ST`** dari kartu. File itu menyimpan hitungan. Kalau hitungannya sudah 20, langkah dilewati (SKIP "sudah selesai").

### 7.4 Yang dicatat per boot

`/SYS/DIAG_BOOT.CSV`:

```
n,boot,reset,info,q_pertama,q_kedua
3,61,SW,bus1_pre=1/1 bus2_pre=1/1 sda2_sebelum=1 sda2_sesudah=1,0;0,0;0
```

| Kolom | Arti |
|---|---|
| `info` (B) | `busN_pre=SDA/SCL`: level jalur sebelum driver dipasang (1 = HIGH, normal). `sda2_sebelum`/`sda2_sesudah`: level SDA2 sebelum dan sesudah reset manual bus 2. `0` lalu `1` berarti log ROM meninggalkan SDA2 LOW dan reset bus memulihkannya |
| `q_pertama` | Kode q bacaan pertama tiap SHT31 (t0;t1). 0 = OK, 1 = OK setelah diulang, 2 = NACK, 3 = CRC salah, 4 = bus error |
| `q_kedua` | Bacaan kedua, untuk melihat apakah masalah hanya di bacaan pertama |

### 7.5 Cara membaca hasil

Setelah boot ke-20, DIAG.TXT berisi:

```
t0: bacaan pertama gagal 0/20 boot, bacaan kedua gagal 0/20
t1: bacaan pertama gagal 0/20 boot, bacaan kedua gagal 0/20
bootloop  PASS  20 boot tercatat (target 20)
```

| Hasil | Arti | Tindakan (panduan B bagian 15) |
|---|---|---|
| PASS 0 gagal | Bus 2 aman dipakai | Masukkan ke laporan sebagai bukti T2 |
| Gagal hanya di bacaan pertama t1 | Gangguan sesaat setelah boot | Cukup buang bacaan pertama di firmware |
| Gagal juga di bacaan kedua | Bus 2 tidak pulih | Pindahkan SHT31 #1 ke bus 1 alamat 0x45 |
| `sda2_sebelum=0` sering muncul | Log ROM meninggalkan SDA2 LOW | Catat frekuensinya. Kalau reset bus selalu memulihkan (`sda2_sesudah=1`), sudah tertangani |

---

## 8. `brownout`: catu kuat menahan beban puncak

### 8.1 Kenapa uji ini perlu

Arus puncak servo SG90 tidak tercantum di datasheet (ASUMSI 0,7 A). Wi-Fi juga punya lonjakan saat memancar. Setelah rework, heater dan servo ikut dicatu dari keluaran MT3608, sehingga saat jalan dari baterai semua beban lewat boost. Kalau tegangan jatuh di bawah ambang brownout ESP32-S3, node reset dan `E-SYS-RESET-BROWNOUT` (FAIL) muncul.

PERHITUNGAN kasar beban puncak di +5V (semua angka arus ASUMSI kecuali heater):

| Beban | Arus di 5 V |
|---|---|
| Heater 2 × MQ135 (RH 33 Ω, 5 V / 33 Ω) | 0,30 A |
| ESP32-S3 saat Wi-Fi memancar | sekitar 0,35 A |
| Servo bergerak | sekitar 0,7 A |
| LED IR saat pulsa | sekitar 0,1 A |
| **Total** | **sekitar 1,45 A** |

Dari baterai 3,7 V dengan efisiensi boost 85 % (ASUMSI): 5 × 1,45 / (3,7 × 0,85) ≈ 2,3 A dari baterai. Saat baterai 3,0 V: ≈ 2,8 A. Angka sebesar ini perlu dibuktikan, bukan dianggap aman.

### 8.2 Persiapan

- `servo=1` dan servo terpasang, dengan lengan bebas bergerak.
- Profil Wi-Fi terisi (kalau gagal tersambung, beban Wi-Fi diganti pindai aktif).
- `diag_steps=brownout`, `diag_load_s=30`.
- Multimeter mode **MIN/MAX** (kalau ada) atau osiloskop di rel +5V (C3, atau pin 5V SuperMini) dan di 3V3. Multimeter biasa terlalu lambat untuk menangkap penurunan sesaat.
- Jalankan dua kali: **(1) adaptor terpasang**, **(2) adaptor dicabut, baterai saja**. Kondisi (2) adalah yang terberat.

### 8.3 Yang terjadi

1. Penanda `/SYS/DIAG_BO.ST` ditulis ke SD.
2. Selama `diag_load_s` sekaligus: Wi-Fi bekerja terus (HTTP berulang, atau pindai aktif), servo bolak-balik min dan maks, burst IR terus, heater ON.
3. Kalau selesai tanpa reset: penanda dihapus, PASS.
4. Kalau node reset di tengah: boot berikutnya menemukan penanda dan membaca alasan reset.

### 8.4 Cara membaca

| Hasil | Arti | Tindakan |
|---|---|---|
| PASS | Tidak ada reset selama 30 s beban penuh | Catat tegangan terendah +5V dan 3V3 dari multimeter atau osiloskop |
| FAIL "reset BROWNOUT" (muncul di boot berikutnya) | Catu jatuh di bawah ambang | Ukur di mana tegangannya jatuh. Opsi: kapasitor besar dekat J15, servo dicatu terpisah, cek MT3608 dan baterai, kurangi beban bersamaan (di Mode 3 servo dan Wi-Fi memang jarang aktif bersamaan) |
| WARN "terputus oleh reset ..." | Node reset karena hal lain (RST ditekan, daya dicabut) | Ulangi tanpa menyentuh node |

Safe mode: 3 reset tidak normal dalam 10 menit membuat node hanya menjalankan Mode 1. Kalau brownout terjadi berulang, node akan masuk safe mode dengan sendirinya. Cabut-pasang daya untuk keluar.

---

## 9. Lembar catat (salin ke logbook)

| Tanggal | Node | fw | Sesi | Sumber daya | `diag_steps` | Hasil DIAG.TXT | Angka multimeter dan pengamatan |
|---|---|---|---|---|---|---|---|
| | N02 | 1.0.4 | 1 | adaptor | mqoff,servooff | | VCC MQ: , gate Q4: , source Q4: , drain Q4: , VCC servo: , gate Q2: , dengung: ya/tidak |
| | N02 | 1.0.4 | 2 | USB | mqoff,servooff | | |
| | N02 | 1.0.4 | 4 | | ports | | profil, RSSI, port terbuka, NTP |
| | N02 | 1.0.4 | 5 | | eapreason | | kode alasan |

Simpan juga salinan `/SYS/DIAG.TXT`, `/SYS/DIAG_MQ.CSV`, dan `/SYS/DIAG_BOOT.CSV` bersama foto titik ukur. Itu bukti yang bisa ditunjukkan saat bimbingan dan sidang.
