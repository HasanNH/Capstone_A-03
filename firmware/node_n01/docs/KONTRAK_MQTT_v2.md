# Kontrak MQTT v2 · Node A-03 ↔ BEMS

Versi: 2 (usulan), revisi 12 Oktober 2026 (b). Status: **usulan untuk disepakati dengan tim BEMS/XGBoost**. Firmware node v1.0.1 mengikuti dokumen ini (nama topik dan field ada di `main/core/contract.h`, pembentuk payload di `record.c`, `supervisor.c`, `net.c`, `actuate.c`). Revisi (b): `meta.boot`, `meta.ac[].aim_us` boleh `null`, `meta.gx`, daftar `reason` untuk semua state `ack`, urutan pemeriksaan perintah, aturan `expect` searah `power`. Revisi (c): `grille[].g` (posisi kolom), `grille[].ac`/`own` bernilai `null` untuk record dengan cfg lama, arti bit `rf` 0x02, urutan tiba data tidak dijamin (jalur live saat menyusul tunggakan), `id` yang pernah ditolak tidak bisa dipakai ulang, node memakai clean session. Karena kontrak belum disepakati dan belum ada data yang tersimpan, `sv` tetap 2. **Revisi (d), 16 Oktober 2026:** tidak ada perubahan struktur payload. Ditambah bagian 10 (status implementasi di firmware v1.0.3: celah yang sudah diketahui antara kontrak dan kode). **Revisi (e), 16 Oktober 2026 (firmware v1.0.4):** struktur payload dan nama topik tetap tidak berubah. Yang berubah adalah **perilaku**: aturan hash `cfg` (4.1, 4.4), event perubahan tingkat dan event baru (4.3), koreksi tingkat `REC_LOST` di dokumen agar sama dengan kode (4.3), bagian 10 diperbarui. Perlu dikabarkan ke tim BEMS. **Revisi (f), 27 Oktober 2026 (firmware v1.0.5):** nama topik dan struktur payload `data`, `status`, `meta` tetap (`sv = 2`). Yang berubah, **wajib dikabarkan ke tim BEMS sebelum v1.0.5 dipasang**: (1) perintah dengan field di luar `id`, `ts`, `power`, `mode`, `setpoint_c`, `expect` ditolak `rejected` `unsupported_field` dengan field tambahan `field` di `ack` (4.5, 5), termasuk metadata seperti `source`; (2) perintah yang datang saat antrean node penuh dijawab `rejected` `queue_full` (4.5), bukan dibuang diam-diam; (3) `rf` 0x40 dan `E-PWR-ADAPTER-LOST` hanya dari pemantau tegangan varian A (3.2); (4) event baru `E-PWR-ADAPTER-UNKNOWN` dan `E-CFG-SECRET-NODEL` (4.3, `KODE_ERROR.md`). Bagian 10 diperbarui.

Dokumen ini menggantikan "Dokumentasi Topik MQTT & Payload" (v1). Alasan tiap perubahan ada di bagian 9.

---

## 1. Koneksi broker

| Hal | Nilai |
|---|---|
| Broker | EMQX Cloud Serverless |
| Transport | MQTT over TLS, port **8883**. FAKTA: Serverless hanya menerima koneksi TLS |
| Alamat | **Hostname** deployment, bukan IP. FAKTA: EMQX Serverless wajib menerima SNI, tanpa SNI broker menjawab kode 0x5 |
| Autentikasi | Username/password **per klien**: satu per node (`N01`, `N02`, ...), satu untuk backend, satu untuk dashboard (kalau ada), satu untuk alat uji |
| Client ID | Node: `node_id`. Backend: ID tetap (misalnya `bems-backend`). Tab dashboard: ID dengan akhiran acak. Client ID dua klien tidak boleh sama |
| Versi protokol | MQTT 3.1.1 |
| Keepalive | 60 s |
| LWT node | Topik `status`, payload `{"online":false,"node":"<id>"}`, QoS 1, retained |

---

## 2. Pohon topik

```
bems/{room}/node/{node}/data      node → backend   QoS 1   tidak retained
bems/{room}/node/{node}/status    node → backend   QoS 1   retained, juga LWT
bems/{room}/node/{node}/event     node → backend   QoS 1   tidak retained
bems/{room}/node/{node}/meta      node → backend   QoS 1   retained
bems/{room}/node/{node}/ack       node → backend   QoS 1   tidak retained
bems/{room}/ac/{ac}/cmd           backend → node   QoS 1   tidak retained
```

- `{room}` = `room_id` di CONFIG.TXT node, `{node}` = `node_id`.
- `{ac}` = `AC1` sampai `AC6`. Node yang berjalan di Mode 3 (`run=full`) hanya subscribe topik AC yang ada di config-nya (`ac1_id` sampai `ac3_id`). Di ruang uji, node A mengendalikan 3 AC dan node B 3 AC lainnya, dengan servo yang mengarahkan LED IR ke AC target.
- Backend subscribe `bems/+/node/+/#` dengan sesi persisten (bagian 7).
- Node memakai **clean session**. Perintah yang diterbitkan saat node tidak tersambung tidak disimpan broker untuk node dan tidak pernah dieksekusi (tidak ada `ack`). Ini sengaja: perintah AC hanya berlaku `cmd_ttl_s` detik. FSM harus menganggap perintah tanpa `ack` sebagai tidak terkirim.

---

## 3. Aturan umum

| Aturan | Isi |
|---|---|
| Satuan | Suhu °C, kelembapan %RH, tegangan mV, waktu detik atau milidetik (disebut di nama field) |
| Waktu | `ts` = ISO 8601 UTC (`...Z`). `null` kalau jam node belum valid. Selalu disertai `t_src` |
| Nilai tidak ada | `null`, dan kode `q` menjelaskan sebabnya |
| Kunci deduplikasi | `(node, boot, seq)`. Duplikat **pasti** bisa terjadi (QoS 1 dan kirim ulang dari SD), jadi backend wajib membuang duplikat |
| Urutan tiba | **Tidak dijamin.** Saat node menyusul tunggakan setelah putus, record terbaru dikirim lebih dulu sebagai `live`, sedangkan record lama menyusul sebagai `replay`. Backend mengurutkan berdasarkan `ts` (atau `boot`, `seq`), bukan urutan pesan datang |
| Live atau replay | `tx = "live"` kalau `delay_s` tidak null dan ≤ 2 × `interval_s`, selain itu `"replay"`. **Hanya record live yang boleh dipakai untuk keputusan kontrol** |
| Nilai mentah | Node tidak menerapkan offset kalibrasi dan tidak menghitung ppm atau Rs/R0. Semua koreksi dilakukan di backend dengan versi yang tercatat |
| Versi skema | `sv = 2`. Perubahan struktur payload wajib menaikkan `sv` |

### 3.1 Kode `q` per sensor

| q | Arti |
|---|---|
| 0 | OK |
| 1 | OK setelah diulang |
| 2 | Tidak menjawab (NACK) |
| 3 | CRC salah |
| 4 | Error bus atau timeout |
| 5 | Di luar rentang wajar, atau ADC jenuh |
| 6 | Tidak dikonfigurasi |
| 7 | Modul MQ tidak bertegangan |
| 8 | Heater MQ mati |

### 3.2 Bendera record `rf` (bitmask)

| Bit | Nama | Arti |
|---|---|---|
| 0x01 | TIME_INVALID | Jam belum valid |
| 0x02 | SD_FAIL | Record sempat tertahan di antrean RAM karena SD gagal atau sedang dicabut. Record ini ditulis ke SD setelah kartu kembali, jadi bisa tiba dua kali (dari RAM dan dari SD) dengan isi sama |
| 0x04 | SLOT_MISSED | Ada slot terlewat sebelum record ini |
| 0x08 | I2C_RECOVER | Pemulihan bus terjadi di siklus ini |
| 0x10 | MQ_NOPWR | Semua kanal MQ ~0 V saat heater diperintah menyala |
| 0x20 | TIME_REALIGN | Jadwal disejajarkan ulang |
| 0x40 | ADAPTER_LOST | Adaptor terdeteksi lepas. Sejak v1.0.5 hanya dari +5VA (varian A, `vmon=1`, pembagi terpasang). Varian B dan A tanpa `vmon` tidak pernah memasang bit ini: artinya "tidak diketahui", bukan "adaptor ada" |
| 0x80 | VH_OUT | Tegangan heater di luar 5,0 ± 0,1 V (hanya varian A) |

---

## 4. Payload node → backend

### 4.1 `data`: satu record per slot sampling

```json
{"sv":2,"node":"N01","room":"room1","hw":"A","boot":12,"seq":3481,
 "ts":"2026-10-11T02:30:00Z","t_src":"ntp","up_ms":104530000,"lag_ms":12,"delay_s":2,"tx":"live",
 "cfg":"3fa1c2d0","rf":0,
 "th":[{"i":0,"t":27.41,"rh":62.1,"q":0},{"i":1,"t":27.88,"rh":60.9,"q":0},
       {"i":2,"t":null,"rh":null,"q":2},{"i":3,"t":28.10,"rh":59.7,"q":1}],
 "grille":[{"g":1,"ac":"AC1","t":19.20,"rh":88.0,"q":0,"own":true},{"g":2,"ac":"AC2","t":27.90,"rh":61.0,"q":0,"own":true},
           {"g":3,"ac":"AC3","t":null,"rh":null,"q":2,"own":true},{"g":4,"ac":"AC6","t":18.70,"rh":90.0,"q":0,"own":false}],
 "mq":{"heat_s":86400,"gain":"pga4096",
       "ch":[{"i":0,"mv":1834.2,"sd":3.1,"q":0},{"i":1,"mv":1790.5,"sd":2.8,"q":0}]},
 "v":{"v5d_mv":4982,"v5a_mv":5050}}
```

| Field | Tipe | Keterangan |
|---|---|---|
| `sv` | int | Versi skema, 2 |
| `node`, `room`, `hw` | string | Identitas node dan varian board (`A` atau `B`) |
| `boot` | int | Naik setiap node menyala. Disimpan di flash internal dan di kartu SD, jadi tetap naik walau salah satunya terhapus. Kalau keduanya hilang bersamaan, kembali ke 1 dan node mengirim event `E-SYS-BOOTID-RESET`. Sejak event itu, backend tidak boleh menganggap `(node, boot, seq)` unik terhadap data lama node tersebut |
| `seq` | int | Nomor urut record dalam satu boot, mulai 0 |
| `ts` | string/null | Waktu slot (UTC) |
| `t_src` | string | `none`, `kept`, `http`, atau `ntp`. `kept` = jam terbawa dari sebelum reset software. `http` = dari header `Date` HTTP (sekitar ±1 s) karena NTP diblokir jaringan. Untuk interval 30 s, `ntp`, `http`, dan `kept` boleh dipakai sebagai waktu record. `none` harus dihitung mundur dari event `TIME_SYNC` |
| `up_ms` | int | Uptime saat record dibuat |
| `lag_ms` | int | Selisih waktu mulai baca sebenarnya terhadap jadwal slot (jitter yang dicatat node) |
| `delay_s` | int/null | Selisih waktu kirim dengan waktu record |
| `tx` | string | `live` atau `replay` |
| `cfg` | string | Hash konfigurasi node (CRC32, 8 digit hex). Arti posisi kanal dicari di `meta` dengan hash yang sama. **Sejak firmware v1.0.4** hash hanya memuat kunci yang mengubah arti data (identitas, interval, label posisi, kanal sensor, pemetaan AC dan grille, parameter MQ). `run`, jaringan, dan parameter uji tidak ikut, jadi pindah dari Mode 1 ke Mode 2 tidak membuat `cfg` baru. Akibatnya config yang sama memberi nilai `cfg` berbeda di v1.0.3 dan v1.0.4. Rincian: spesifikasi firmware bagian 6 |
| `rf` | int | Bendera record (3.2) |
| `th[]` | array | SHT31 ruangan. `i` = indeks kanal (A: 0 sampai 3, B: 0 sampai 1) |
| `grille[]` | array | SHT31 grille per AC. Hanya grille yang dikonfigurasi yang muncul (A maksimal 3 + 1 tambahan, B maksimal 2). `g` = posisi kolom: 1 sampai 3 = `ac1` sampai `ac3` di config node, 4 = grille tambahan (A saja, untuk AC milik node lain). `ac` = id AC, `own` = `true` kalau AC itu dikendalikan node ini. **Untuk record yang dibuat dengan config lain (`cfg` beda dengan config node saat dikirim, biasanya record replay), `ac` dan `own` bernilai `null`**: backend memetakan `g` lewat `meta` dengan `cfg` yang sama dengan record. Untuk soft sensor, suhu grille diusulkan menjadi fitur status AC (spesifikasi firmware 10.1) |
| `mq.heat_s` | int | Lama heater menyala tanpa putus. Data MQ belum stabil kalau di bawah batas pemanasan |
| `mq.gain` | string | `pga4096` (A, ADS1115) atau `att12` (B, ADC internal) |
| `mq.ch[].mv` | float | Tegangan **di pin ADC** (setelah pembagi), rata-rata N cuplikan. Tegangan keluaran modul = `mv / div` (`div` di `meta`) |
| `mq.ch[].sd` | float | Simpangan baku cuplikan (mV) |
| `v` | object/null | A: `v5d_mv` (tegangan heater dan modul MQ), `v5a_mv` (adaptor). B: `null` |

### 4.2 `status`: retained, tiap `status_s` (default 300 s) dan saat kondisi berubah

```json
{"online":true,"node":"N01","room":"room1","hw":"A","fw":"1.0.0","cfg":"3fa1c2d0","run":"node",
 "boot":12,"up_s":104530,"reset":"POWERON","heap":182000,"heap_min":151000,
 "net":1,"rssi":-61,"wifi_disc":0,"mqtt_conn":1,"t_src":"ntp","t_age_s":1210,"ntp_n":3,
 "sd_ok":true,"sd_free_mb":28900,"backlog_s":0,"seq_w":3481,"seq_s":3481,
 "mq_heat_s":86400,"v5d_mv":4982,"v5a_mv":5050,
 "ac":[{"id":"AC1","state":"on","obs":"cold_air"},{"id":"AC2","state":"unknown","obs":"no_cold_air"},
       {"id":"AC3","state":"unknown","obs":"unknown"}],
 "worst":"WARN","err":["E-MQ-WARMUP"]}
```

| Field | Keterangan |
|---|---|
| `worst` | `OK`, `WARN`, atau `FAIL` |
| `err` | Daftar kode error yang sedang aktif (lihat `KODE_ERROR.md`) |
| `backlog_s` | Umur record tertua yang belum terkirim |
| `t_age_s` | Detik sejak sinkron waktu terakhir yang berhasil. Jam internal dikoreksi NTP setiap jam, jadi normalnya < 3600. Drift terburuk tanpa koreksi sekitar 0,86 s per hari |
| `net` | Profil Wi-Fi yang sedang dipakai: `1` atau `2` (keputusan saat ini: 1 = UGM-Secure, 2 = hotspot HP). `0` berarti tidak tersambung, jadi praktis tidak pernah sampai ke broker |
| `online` | Node menerbitkan `online:true` tepat setelah setiap CONNACK. Setelah pindah jaringan, LWT sambungan lama bisa sempat menimpa status menjadi `false` sebentar. Backend sebaiknya memakai status terakhir dan waktu data terakhir, bukan satu pesan LWT saja |
| `ac[].state` | `unknown`, `commanded`, `on`, `off`. Nilai `on`/`off` hanya muncul setelah terkonfirmasi lewat grille |
| `ac[].obs` | Pengamatan pasif grille: `cold_air`, `no_cold_air`, `unclear`, `unknown` (AC tanpa grille selalu `unknown`) |
| `v5d_mv`, `v5a_mv` | Hanya varian A, `null` di varian B |

### 4.3 `event`: saat kode error muncul atau hilang, dan kejadian penting

```json
{"node":"N01","boot":12,"up_ms":5200,"ts":null,"t_src":"none",
 "lvl":"WARN","code":"E-TIME-NONE","state":"raised","detail":""}
```

`state`: `raised` (muncul) atau `cleared` (hilang). Kejadian non-error memakai `state = null`: `BOOT`, `TIME_SYNC`, `IR_SENT`, `SD_BACK`, `RAMQ_FLUSH` dengan `lvl = "INFO"`, `RAMQ_DROP_SENT` dan `EVENTS_DROPPED` dengan `lvl = "WARN"`, `REC_LOST` dengan `lvl = "FAIL"` (rev e: dokumen sebelumnya menulis INFO, kode sejak awal memakai FAIL karena record benar-benar hilang).

Perilaku sejak firmware v1.0.4 (rev e):
- **Perubahan tingkat.** Kode yang sedang aktif dan berubah tingkat dikirim lagi dengan `state = "raised"`, `lvl` baru, dan `detail` diawali `tingkat berubah ke`. Backend memperlakukan `raised` terakhir per `(node, boot, code)` sebagai tingkat yang berlaku.
- **`boot` selalu benar.** Event dari config dan SECRET.TXT tidak lagi bernilai `boot = 0`.
- **Antrean sejak boot.** Event yang terjadi sebelum klien MQTT tersambung tetap dikirim. Saat antrean (32) penuh, firmware membuang menurut tiga tingkat: event biasa dibuang lebih dulu, lalu `REC_LOST`, `E-SD-RAMQ-DROP`, `TIME_SYNC`, dan paling akhir `BOOT`, semua `E-SYS-*`, `E-CFG-HW-MISMATCH`. Yang dibuang selalu yang tertua di tingkat terendah; kalau semua isi antrean lebih penting dari event baru, event baru yang dibuang. Dengan begitu `REC_LOST` yang berulang tiap slot saat gangguan lama tidak menggusur `BOOT`. Jumlah yang terbuang dikirim sebagai `EVENTS_DROPPED` (`detail` memuat angkanya). Event bisa tiba terlambat: urutkan dengan `up_ms` per `boot`, bukan urutan tiba.
- **`RAMQ_DROP_SENT`**: record yang sudah sampai broker terbuang dari antrean RAM sebelum ditulis ke SD (`detail` memuat boot dan seq). Data ada di backend tapi tidak ada di SD, jadi rekonsiliasi dari SD tidak bisa memulihkannya kalau backend juga kehilangannya. `TIME_SYNC` membawa `up_ms`, `epoch`, dan `src` (sumber waktu) supaya backend bisa menghitung mundur waktu record ber-`t_src = none` dari boot yang sama.

### 4.4 `meta`: retained, setiap boot dan setiap cfg berubah

```json
{"node":"N01","room":"room1","hw":"A","fw":"1.0.0","cfg":"3fa1c2d0","run":"node","interval_s":30,"boot":12,
 "th":[{"i":0,"loc":"meja-depan-110cm","mux":0,"addr":"0x44"},
       {"i":1,"loc":"dekat-pintu-110cm","mux":1,"addr":"0x44"}],
 "ac":[{"id":"AC1","loc":"depan-kiri","lib":"DAIKIN","aim_us":1000,"grille":{"mux":4,"addr":"0x44"},
        "states":["OFF","COOL_24","COOL_25"]},
       {"id":"AC2","loc":"depan-tengah","lib":"DAIKIN","aim_us":1500,"grille":{"mux":5,"addr":"0x44"},
        "states":["OFF","COOL_24","COOL_25"]},
       {"id":"AC3","loc":"depan-kanan","lib":"PANASONIC","aim_us":null,"grille":null,
        "states":["OFF","COOL_25"]}],
 "gx":{"ac":"AC6","mux":7,"addr":"0x44"},
 "mq":[{"i":0,"loc":"tengah-ruang","src":"ads1115","div":0.6},
       {"i":1,"loc":"belakang-ruang","src":"ads1115","div":0.6}],
 "vmon":{"enabled":true,"div":0.6}}
```

Varian B memakai `"bus":1` atau `"bus":2` sebagai ganti `"mux"` (grille alamat 0x45), `"src":"adc1"`, dan `"vmon":{"enabled":false}`. Merek dan posisi di contoh hanya ilustrasi.

| Field | Keterangan |
|---|---|
| `boot` | Nomor boot saat `meta` diterbitkan. `meta` dikirim ulang setiap kali MQTT tersambung |
| `th[]` | Hanya kanal yang dikonfigurasi (A: bit `sht_mask`, B: selalu 2) |
| `ac[].aim_us` | Posisi servo untuk AC itu. `null` = belum ditetapkan di P4. Selama ada yang `null` dan `ac_count` > 1, perintah ke AC itu ditolak `aim_unset` |
| `ac[].states` | Daftar file `/IRCMD/<lib>/*.TXT` di kartu SD (huruf besar), kecuali `README*`. Hanya state di daftar ini yang bisa diperintahkan |
| `gx` | Hanya varian A, hanya kalau grille tambahan dipasang (`gx_ch`). `ac` = AC milik node lain yang grillenya diukur di sini. Datanya ada di `data.grille[]` dengan `own:false` |
| `mq[].div` | Rasio pembagi tegangan keluaran MQ ke pin ADC |

Backend wajib menyimpan riwayat `meta` per `(node, cfg)`. Inilah yang memetakan kanal ke posisi fisik untuk model XGBoost.

### 4.5 `ack`: hasil setiap perintah

```json
{"node":"N01","ac":"AC1","id":"c0142","ts":"2026-10-11T02:35:40Z","state":"confirmed",
 "reason":"grille_delta","dT":3.4,"t_ms":95000,"ac_state":"on"}
```

| `state` | Arti |
|---|---|
| `rejected` | Ditolak sebelum dikirim. Lihat `reason` |
| `duplicate` | `id` pernah diproses, **termasuk yang ditolak**. Tidak dieksekusi ulang. Field `prev` berisi state sebelumnya. Perintah yang ditolak (misalnya `too_soon`) harus dikirim ulang dengan `id` baru |
| `busy` | Perintah lain sedang berjalan atau sedang diverifikasi |
| `failed` | Pengiriman IR atau servo gagal |
| `sent_unverified` | Terkirim, tanpa verifikasi (`expect = none` atau grille tidak ada) |
| `sent_unverifiable` | Terkirim, tapi AC sudah dalam kondisi yang diminta sehingga perubahan tidak bisa dibuktikan |
| `sent` | Terkirim, verifikasi sedang berjalan |
| `confirmed` | Suhu grille berubah sesuai harapan dalam jendela verifikasi |
| `not_confirmed` | Tidak ada perubahan yang cukup. `ac_state` menjadi `unknown` |

`reason` untuk `rejected`: `bad_format`, `bad_id`, `unsupported_field` (v1.0.5: perintah memuat field yang tidak dikenal kontrak, lihat 5), `queue_full` (v1.0.5: antrean perintah node, 8, sedang penuh), `stale`, `time_invalid`, `too_soon`, `unsupported_state`, `no_servo_power` (servo tidak bisa diarahkan karena adaptor lepas; sejak v1.0.5 hanya varian A dengan `vmon=1`), `aim_unset` (posisi servo AC itu belum ditetapkan).

Contoh `unsupported_field`:

```json
{"node":"N01","ac":"AC1","id":"b0142","ts":"2026-10-27T10:00:00Z","state":"rejected",
 "reason":"unsupported_field","field":"fan","ac_state":"commanded"}
```

`field` berisi nama field **pertama** yang tidak dikenal, paling banyak 24 karakter; karakter di luar ASCII cetak diganti `?`. IR tidak dipancarkan. `id` perintah itu tercatat sebagai pernah ditolak (kirim ulang dengan `id` baru).

`queue_full` dijawab langsung saat perintah tiba, sebelum pemeriksaan apa pun. `id` berisi `id` perintah kalau sah, selain itu string kosong. Berbeda dengan penolakan lain, `queue_full` **tidak** dicatat sebagai `id` yang pernah diproses (perintahnya memang belum diproses), jadi `id` yang sama boleh dikirim ulang. Tetap disarankan memakai `id` baru, dan menunggu `ack` perintah sebelumnya sebelum mengirim banyak perintah sekaligus.

`reason` untuk state lain:

| `state` | `reason` | Field tambahan |
|---|---|---|
| `rejected` | `unsupported_field` | `field` (v1.0.5) |
| `duplicate` | (tidak ada) | `prev` |
| `busy` | (tidak ada) | |
| `failed` | `code_load` (file kode IR tidak terbaca), `ir_tx` (RMT gagal) | |
| `sent_unverified` | `expect_none`, `no_grille` | |
| `sent_unverifiable` | `already_in_state` (selisih grille ke median ruangan sudah menunjukkan kondisi yang diminta) | |
| `sent` | (tidak ada) | |
| `confirmed` | `grille_delta` | `dT` (°C, perubahan grille dari nilai awal), `t_ms` (waktu sejak kirim) |
| `not_confirmed` | `no_change` | `dT` terbesar yang tercapai, `t_ms` |

`ts` di `ack` adalah waktu node saat ack dibuat (`null` kalau jam belum valid). `ac_state` = state AC di node setelah ack ini.

**Urutan pemeriksaan di node** (pemeriksaan pertama yang gagal menentukan jawaban), sejak v1.0.5: antrean penuh (`queue_full`, saat diterima) → `id` (`bad_format` kalau bukan JSON atau tanpa `id`, lalu `bad_id`) → `unsupported_field` → isi field (`bad_format`) → `duplicate` → `time_invalid` → `stale` → `too_soon` → `busy` → `unsupported_state` → `aim_unset` → `no_servo_power` → kirim. Akibatnya, perintah kedua ke AC yang sama di bawah `cmd_min_gap_s` selalu dijawab `too_soon`, dan `busy` baru muncul setelah lewat `cmd_min_gap_s` tetapi verifikasi belum selesai.

---

## 5. Payload backend → node: `ac/{ac}/cmd`

Perintah membawa **state AC lengkap**, karena satu frame IR remote AC berisi power, mode, dan suhu sekaligus. AC tujuan ditentukan oleh topik (contoh: `bems/room1/ac/AC1/cmd`).

```json
{"id":"c0142","ts":"2026-10-11T02:34:05Z",
 "power":"on","mode":"cool","setpoint_c":25,"expect":"cool"}
```

| Field | Wajib | Keterangan |
|---|---|---|
| `id` | ya | Unik, 1 sampai 32 karakter `[A-Za-z0-9_-]` |
| `ts` | ya | Waktu perintah dibuat (UTC). Ditolak `stale` kalau umurnya > `cmd_ttl_s` (default 30 s) |
| `power` | ya | `on` atau `off` |
| `mode`, `setpoint_c` | ya kalau `power = on` | Saat ini hanya `cool`. `setpoint_c` bilangan bulat |
| field lain | **tidak boleh** | Sejak v1.0.5 ditolak `unsupported_field`, termasuk `fan`, `swing_v`, `swing_h`, dan metadata seperti `source`. Sebelumnya diabaikan diam-diam, sehingga `ack` `sent_unverified` bisa dicatat untuk setelan yang tidak pernah dikirim ke AC |
| `expect` | tidak (default `none`) | `cool`, `off`, atau `none`. Harus searah `power`: `power = on` hanya `cool`/`none`, `power = off` hanya `off`/`none`. Kombinasi lain ditolak `bad_format` |

Pemetaan ke kode IR di kartu SD node: `power = off` → `/IRCMD/<lib>/OFF.TXT`, `power = on, mode = cool, setpoint_c = 25` → `/IRCMD/<lib>/COOL_25.TXT`, dengan `<lib>` dari config node untuk AC itu. State yang kodenya belum direkam ditolak `unsupported_state`. Daftar state per AC ada di `meta.ac[].states`.

Urutan di node: servo diarahkan ke AC tujuan, tunggu `servo_settle_ms`, kirim IR, lalu verifikasi lewat grille AC itu.

Aturan waktu:
- Jarak antarperintah **ke AC yang sama** minimal `cmd_min_gap_s` (default 60 s), dihitung dari perintah terakhir yang lolos pemeriksaan (termasuk yang kemudian `failed`). Kalau terlalu rapat: `too_soon`.
- `ts` ditolak `stale` kalau selisihnya dengan jam node lebih dari `cmd_ttl_s`, ke masa lalu **maupun** ke masa depan (jam backend dan node harus sama-sama sinkron).
- Selama verifikasi satu AC (sampai `verify_window_s`, default 300 s), perintah baru ke AC itu dijawab `busy`. Perintah ke AC lain tetap diproses: IR dikirim berurutan, verifikasi berjalan bersamaan.
- FSM tidak boleh mengirim ulang perintah ke AC yang sedang diverifikasi.

---

## 6. Kuota EMQX Serverless

FAKTA (dokumentasi EMQX Cloud): kuota gratis per bulan 1 juta session minute dan 1 GB trafik. Kalau salah satu habis, deployment **berhenti sampai bulan berikutnya**.

PERHITUNGAN (ASUMSI: interval 30 s, overhead TLS dan MQTT ikut dihitung, trafik dihitung dua arah ke satu subscriber backend):

| Komponen per node per bulan | Perkiraan |
|---|---|
| `data` (86.400 record) | ~92 MB |
| `status` tiap 300 s | ~17 MB |
| `event`, `meta`, `ack` | kecil, tergantung kejadian |
| **Total** | **~110 MB**, sehingga 1 GB cukup untuk sekitar **8 sampai 9 node** |

Angka ini perlu diverifikasi: jalankan 1 node 24 jam, lalu lihat pemakaian di console EMQX. Status: NEED DATA.

Desain yang menjaga kuota:
- Node tidak menerbitkan topik per sensor.
- **Dashboard mengambil data dari backend** (API atau WebSocket backend), tidak subscribe langsung ke EMQX. Kalau backend menerbitkan ulang topik ke EMQX, kuotanya terpakai dua kali.
- Status dikirim tiap 5 menit, bukan tiap menit.

---

## 7. Kewajiban backend

1. **Sesi persisten.** Subscribe `bems/+/node/+/#` dengan QoS 1, clean session = false, client ID tetap, supaya broker mengantrekan pesan selama backend offline. FAKTA: EMQX Cloud tidak menyimpan pesan. Batas antrean sesi di Serverless BELUM DIKETAHUI, jadi perlu diuji (lampiran uji ketahanan, uji 4).
2. **Deduplikasi** dengan `(node, boot, seq)` sebelum menyimpan.
3. **Pisahkan live dan replay.** Replay masuk database dan data latih, tidak memicu FSM.
4. **Simpan `meta`** per `(node, cfg)` untuk memetakan kanal ke posisi.
5. **Rekonsiliasi dari SD.** PUBACK datang dari broker, bukan dari backend. Kalau backend mati lebih lama dari kemampuan antrean broker, ada celah di database walaupun node menganggap data terkirim. Celah itu diisi dari file CSV kartu SD (skrip `cek_sd_vs_mqtt.py` menunjukkan record yang hilang).
6. **Perintah AC** memakai `id` baru setiap kali (juga saat mengulang perintah yang ditolak) dan `ts` saat itu. Status AC diperbarui dari `ack`, bukan dari asumsi bahwa perintah pasti berhasil.
7. **Okupansi dan soft sensor** dihitung di backend dari data mentah, termasuk konversi Rs/R0 (dengan `v5d_mv` sebagai Vc kalau tersedia) dan level okupansi.
8. **Urutkan data berdasarkan `ts`**, karena urutan tiba tidak dijamin (bagian 3).

---

## 8. Hal yang perlu diputuskan bersama

| Hal | Usulan |
|---|---|
| Aktuator di node terpisah atau di node sensor | DIPUTUSKAN: digabung di node A dan node B. Masing-masing mengarahkan IR ke 3 AC dengan servo |
| AC semodel ikut merespons IR yang diarahkan ke AC lain | Diuji di P4. Kalau terjadi, kendali per AC harus dibahas ulang |
| Meter daya | DITUNDA, tidak ada akses ke kabel AC. Energi sementara hanya bisa diestimasi |
| Daftar state AC yang dibutuhkan FSM | Minimal `OFF` dan `COOL_<sp>` untuk beberapa setpoint |
| Perilaku FSM saat `ac_state = unknown` | Diputuskan tim BEMS |
| Perilaku FSM saat level okupansi `unknown` | Diputuskan tim BEMS |

---

## 9. Perubahan dari v1 dan alasannya

| v1 | v2 | Alasan |
|---|---|---|
| `bems/room1/sensor/suhu/1..4`, `kelembapan/1..4`, `gas/1..4`, QoS 0 | Satu `data` per node per slot, QoS 1 | QoS 0 tidak memberi PUBACK, sehingga kirim ulang dari SD tidak mungkin. Soft sensor butuh vektor semua titik di waktu yang sama. Format v1 memakai sekitar 4 kali kuota EMQX |
| `node_id: "suhu_1"` | `node` + indeks kanal + `meta` | Tidak bentrok saat ada lebih dari satu node per ruangan, dan posisi fisik tercatat |
| Tanpa `boot`, `seq`, sumber waktu | `boot`, `seq`, `t_src`, `delay_s`, `tx` | Deduplikasi, deteksi celah, dan pemisahan live/replay |
| `status: valid/invalid` | Kode `q` dan `rf` | Penyebab tidak hilang. Ambang validasi dipegang backend sehingga bisa disetel tanpa flash ulang |
| `rs_ro_ratio`, `ppm_estimate` di node | Hanya tegangan mentah (`mv`, `sd`) + `v5d_mv` | ppm dari R0 default terlihat valid padahal belum dikalibrasi. Rs butuh RL, pembagi, dan Vc yang tercatat di backend |
| `command/power` dan `command/setpoint` terpisah, tanpa `id` | Perintah per AC lewat `ac/{id}/cmd` dengan state lengkap, `id`, `ts`, `expect` | Frame IR membawa state lengkap. Tanpa `id`, pesan QoS 1 yang terkirim dua kali bisa dieksekusi dua kali |
| Tidak ada topik hasil perintah | `ack` | Backend tahu perintah ditolak, terkirim, atau terkonfirmasi |
| Tidak ada status node | `status` retained + LWT | Backend tahu node online dan error apa yang aktif |
| Wajib ArduinoJson | Dihapus | Firmware memakai ESP-IDF dan cJSON. Yang dikunci adalah format JSON, bukan pustakanya |

---

## 10. Status implementasi di firmware v1.0.4 dan v1.0.5

Struktur payload dan nama topik di firmware v1.0.4 dan v1.0.5 sama dengan dokumen ini (`main/core/contract.h`, `record.c`, `supervisor.c`, `net.c`, `actuate.c`). Kode cacat mengacu ke `Flowchart_Mode_Node_A-03_rev3.md` bagian 13. Baris yang sudah diperbaiki di v1.0.4 tetap dicantumkan supaya backend tahu perilaku data dari firmware lama.

| Bagian kontrak | Yang dijanjikan | Perilaku | Dampak ke backend | Cacat |
|---|---|---|---|---|
| 3.2 `rf` 0x02 | Record dari antrean RAM ditulis ke SD setelah kartu kembali | v1.0.3 ke bawah: di Mode 2/3 record itu bisa terkirim lalu dihapus dari RAM sebelum sempat ditulis ke SD. **v1.0.4: diperbaiki**, record tetap ditulis ke SD; hanya terbuang kalau antrean RAM penuh (`RAMQ_DROP_SENT`) atau node reset sebelum kartu kembali | Data dari v1.0.3: record `rf` 0x02 bisa ada di backend tapi tidak di SD. Record dari RAM bisa diterima dua kali (dari RAM lalu dari SD jika node reset di antaranya): buang dengan kunci dedup | A1 (diperbaiki v1.0.4) |
| 4.3 `event` | Event saat kode muncul atau hilang | v1.0.3 ke bawah: event sebelum klien MQTT dimulai (BOOT, `E-SYS-BOOTID-RESET`, kode config) hanya ada di EVENTS.LOG, dan antrean membuang yang tertua. **v1.0.4: diperbaiki** (4.3), event penting dipertahankan | Untuk data dari v1.0.3: tetap pantau lompatan `boot` turun di `status`/`meta`. Untuk v1.0.4: `E-SYS-BOOTID-RESET` hanya hilang kalau lebih dari 32 event penting menumpuk | A2 (diperbaiki v1.0.4) |
| 4.3 `event` | `boot` = nomor boot | v1.0.3 ke bawah: event dari config dan SECRET bernilai `boot = 0`. **v1.0.4: diperbaiki** | Data lama: gabungkan event `boot = 0` ke boot berikutnya (cara yang dipakai `cek_data.py`) | A3 (diperbaiki v1.0.4) |
| 4.1 `mq.heat_s`, q = 8 | Lama heater menyala, heater mati | Mengikuti **perintah** MQ_EN. Di hardware sekarang MQ_EN belum terbukti memutus catu modul (handover 8.2) | Perlakukan `heat_s` sebagai batas bawah. Jangan menyimpulkan heater mati dari q = 8 sampai uji `run=diag` `mqoff` lulus | C1 |
| 4.1 `rf` 0x40 ADAPTER_LOST (B) | Adaptor lepas | v1.0.4: ditebak dari MQ tanpa tegangan, sehingga kanal MQ kosong atau dingin bisa memasang bit ini dan menolak servo (`no_servo_power`). **v1.0.5: tidak lagi ditebak**; hanya varian A dengan `vmon=1` | Data v1.0.4 dengan 0x40 tanpa `vmon`: abaikan bit ini. Data v1.0.5: 0x40 hanya dari +5VA | C1, F7 (v1.0.5) |
| 4.5, 5 perintah | Field di luar kontrak | v1.0.4: diabaikan diam-diam (misalnya `fan`), `ack` tetap `sent_unverified`. **v1.0.5: `rejected unsupported_field`** | BEMS hanya boleh mengirim enam field kontrak. Field metadata dipindah ke topik atau log BEMS sendiri | R0 (v1.0.5) |
| 4.5 `ack` | Setiap perintah dijawab | v1.0.4: perintah ke-5 dan seterusnya yang tiba bersamaan dibuang tanpa `ack` (antrean 4). **v1.0.5: antrean 8, sisanya `rejected queue_full`** | Setiap `id` mendapat tepat satu `ack` (kecuali `sent` yang disusul `confirmed`/`not_confirmed`) | R1 (v1.0.5) |
| 4.3 `event` | Kode error | v1.0.5: `E-MQTT-DNS`/`TCP`/`TLS` tidak lagi muncul selama Wi-Fi belum punya IP (sebelumnya `E-MQTT-DNS` FAIL palsu tepat setelah boot). Event baru `E-PWR-ADAPTER-UNKNOWN` (WARN, sekali per boot, bukan kode aktif) dan `E-CFG-SECRET-NODEL` | Jangan menghitung `E-MQTT-DNS` awal boot dari data v1.0.4 sebagai gangguan broker | F9, F7, R2 (v1.0.5) |
| 1 Autentikasi | Username/password per klien | **Keputusan tim saat ini:** satu akun bersama `capstone`, tanpa ACL | Siapa pun yang memegang kredensial bisa menerbitkan ke `ac/{id}/cmd`. Perlu diputuskan sebelum Mode 3 | keputusan |
| 1 Transport | MQTT over TLS 8883 | Hanya `mqtts://` yang diterima config. Build v1.0.3 dan v1.0.4 sudah memuat transport WebSocket TLS (FAKTA: `CONFIG_MQTT_TRANSPORT_WEBSOCKET_SECURE=y` di sdkconfig hasil build), tapi parser config belum menerimanya | Kalau UGM-Secure memblokir 8883, perlu perubahan firmware kecil untuk `wss://` (uji `run=diag` `ports`). Payload dan topik tidak berubah | catatan |
| 4.3 `event` tingkat | Event saat kode berubah | v1.0.3 ke bawah: perubahan tingkat (misalnya kode Wi-Fi FAIL turun ke WARN) tidak dikirim. **v1.0.4: dikirim** sebagai `raised` dengan tingkat baru | Data lama: tingkat kode Wi-Fi di event bisa lebih buruk dari kondisi sebenarnya | A4 (diperbaiki v1.0.4) |
| 4.1, 4.4 `cfg` | Hash konfigurasi | v1.0.4: aturan hash baru (4.1). Record lama yang dikirim ulang oleh v1.0.4 membawa `cfg` lama, sehingga `grille[].ac` dan `own` bernilai `null` | Simpan semua `meta` lama; petakan record lewat `cfg` miliknya | B5 (v1.0.4) |
| 4.2 `status` | Dikirim saat kondisi berubah | v1.0.3 ke bawah: `E-WIFI-WEAK` berkedip dan tiap kedipan memicu status. v1.0.4: histeresis 5 menit rata-rata dan 10 menit bertahan | Jumlah pesan `status` per hari turun. Kuota EMQX diukur ulang dengan v1.0.4 | B3 (diperbaiki v1.0.4) |
| `status` dan LWT | Node online selama tersambung | v1.0.4: node restart sendiri kalau MQTT putus ≥ 60 menit padahal Wi-Fi tersambung dan MQTT pernah tersambung di boot itu | Backend bisa melihat `boot` naik disertai `E-SYS-RESET-WDT` (task `mqtt`) | C2 (v1.0.4) |

