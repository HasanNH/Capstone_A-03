a03fw · firmware node · ESP-IDF v6.1 · revisi 3a (27 Oktober 2026, pembaruan untuk v1.0.5)

# Flowchart node A-03 (revisi 3, digambar dari kode v1.0.4)

Revisi 1 (11 Oktober) digambar **sebelum** kode ditulis, dan beberapa isinya ternyata berbeda dengan kode atau salah. Revisi 2 digambar dari kode v1.0.3 dan menandai cacat yang ditemukan di review 16 Oktober. **Revisi 3** digambar ulang dari kode `a03fw_A/B` **v1.0.4** (`main/core/*.c`, `main/board/*.c`), setelah batch perbaikan. Cacat yang sudah diperbaiki tidak lagi ditandai di diagram; yang masih terbuka tetap ditandai `[CACAT xx]`. Status semua kode cacat ada di bagian 13.

**Pembaruan 3a (v1.0.5):** bagian Boot (SECRET.TXT dua tahap), Heater MQ (tebakan adaptor dihapus), dan Aktuasi (`queue_full`, `unsupported_field`, `no_servo_power` hanya dari `vmon`) disesuaikan dengan kode v1.0.5. Bagian lain tidak berubah. P1 (`run=ircap`) tidak digambar di sini; aturan jendela gabung ada di `SPESIFIKASI_FIRMWARE.md` 6 (`ir_merge_ms`) dan `PERUBAHAN.md` F1.

Acuan lain: `SPESIFIKASI_FIRMWARE.md` v3.6, `KONTRAK_MQTT_v2.md` rev (f), `KODE_ERROR.md` v3.4, `PERUBAHAN.md` v1.0.5. Kalau flowchart ini berbeda dengan kode, **kode yang berlaku** dan flowchart yang salah.

[Koreksi dari rev1](#koreksi) · [Alur sistem](#sistem) · [Boot](#boot) · [Pilihan langkah](#run) · [Sampler](#sampler) · [Heater MQ](#heater) · [Storage](#storage) · [Net](#net) · [Wi-Fi](#wifi) · [Waktu](#waktu) · [Aktuasi](#aktuasi) · [Supervisor dan health](#supervisor) · [run=diag](#diag) · [Status cacat](#cacat)

<a id="koreksi"></a>
## 0. Koreksi dari revisi 1

| No | Rev1 menulis | Yang benar (kode v1.0.4) | Lokasi kode |
|---|---|---|---|
| K1 | TIME_REALIGN = flag 0x40 | 0x20 (`RF_TIME_REALIGN`). 0x40 adalah ADAPTER_LOST | `a03.h` |
| K2 | SLOT_MISSED = flag 0x20 | 0x04 (`RF_SLOT_MISSED`) | `a03.h` |
| K3 | MQ lost = "Flag 0x02" | 0x10 (`RF_MQ_NOPWR`). 0x02 adalah SD_FAIL | `sampler.c` mq_rules |
| K4 | Nama file harian "tanggal lokal" | Tanggal **UTC** | `datalog.c` file_name_for |
| K5 | "Record dari antrean RAM tidak pernah ditulis ke SD" | Ditulis ke SD saat kartu kembali (`ramq_flush`). Sejak v1.0.4 net hanya menandai entri terkirim, tidak menghapusnya (A1 diperbaiki) | `datalog.c`, `net.c` |
| K6 | "boot_id naik 1 di NVS" | boot = max(NVS, `/SYS/BOOT.TXT`) + 1, ditulis ke keduanya. Keduanya kosong: mulai 1, `E-SYS-BOOTID-RESET` | `nodeinfo.c` |
| K7 | Varian A: MQ 4 kanal | 2 kanal (A0, A1). A2/A3 untuk pemantau +5VD/+5VA (`vmon`) | `board_io.c` A |
| K8 | Aktuasi: topik `command/ac`, `servo=press`, `busy` untuk semua perintah, `ac_state=confirmed` | Topik per AC `{prefix}/{room}/ac/{id}/cmd`. Servo **mengarahkan** LED IR. `busy` hanya untuk AC yang sedang diverifikasi. `ac_state` = `unknown/commanded/on/off`. `too_soon` dicek sebelum `busy` | `actuate.c` |
| K9 | Satu profil Wi-Fi, `wifi_ssid` | Dua profil `wifi1_*`/`wifi2_*` (PSK atau EAP), lengket, pelindung akun SSO | `wifi_sta.c` |
| K10 | `t_src` none/kept/ntp | Ditambah `http` (header `Date` kalau NTP diblokir) | `timekeep.c` |
| K11 | Supervisor status tiap 60 s | Status MQTT tiap `status_s` (default 300 s) dan saat tingkat terburuk atau profil Wi-Fi berubah (dibatasi 10 s). Baris konsol tiap 60 s | `supervisor.c` |

<a id="sistem"></a>
## 1. Alur sistem

Node tidak menghitung soft sensor, okupansi, atau keputusan kontrol. Semuanya di backend BEMS.

```mermaid
flowchart LR
  S["Sensor: SHT31, MQ135, grille"] --> N["Node: sampler, storage SD, net"]
  N -->|"data, QoS 1"| B["EMQX Serverless, TLS 8883"]
  N -->|"status retained, meta retained, event"| B
  B --> ING["BEMS ingest: dedup (node, boot, seq), pisah live dan replay"]
  ING --> DB[("Database data mentah + riwayat meta per (node, cfg)")]
  ING -->|"hanya live"| SS["Soft sensor XGBoost, okupansi"]
  SS --> FSM["FSM kontrol"]
  FSM -->|"ac/{id}/cmd, QoS 1"| B
  B -->|"Mode 3"| ACT["Node: servo arahkan LED IR, kirim IR, verifikasi grille"]
  ACT -->|"ack"| B
  ACT --> AC["AC"]
```

<a id="boot"></a>
## 2. Boot (`app_main.c`)

```mermaid
flowchart TD
  A(["Daya nyala atau reset"]) --> B["board_safe_outputs: MQ_EN, SERVO_EN, SERVO_PWM, IR LED = LOW"]
  B --> C["nodeinfo_early: alasan reset, memori RTC. 3 reset tidak normal dalam 10 menit = safe mode"]
  C --> D["NVS init, health init, events init"]
  D --> E{"SD ter-mount?"}
  E -->|Ya| F["config_load: CONFIG.TXT, hitung hash cfg"]
  E -->|Tidak| F2["config default, E-CFG-MISSING"]
  F --> G["secret_import (v1.0.5): validasi SEMUA baris; ada yang salah: tidak ada yang ditulis, E-CFG-SECRET dengan nomor baris, file dibiarkan. Semua sah: tulis NVS, baca balik, timpa nol, hapus file (gagal hapus: E-CFG-SECRET-NODEL). config_apply_secrets: password yang kosong di CONFIG diambil dari NVS"]
  F2 --> G
  G --> H["nodeinfo_boot_id: boot = max(NVS, BOOT.TXT) + 1"]
  H --> I["timekeep_init: jam kept kalau reset software dan penanda RTC valid, selain itu none"]
  I --> I2["events_boot_ready: event yang ditahan sejak awal boot ditulis dengan nomor boot benar. Penulis EVENTS.LOG (evlog) mulai menulis"]
  I2 --> J["LED mulai, banner konsol, kode reset (E-SYS-RESET-*), event BOOT"]
  J --> K{"hw di config = varian firmware?"}
  K -->|Tidak| HALT["E-CFG-HW-MISMATCH, LED berhenti, node diam"]
  K -->|Ya| L{"Diminta Langkah 0 sekali? (BOOT ditahan 10 s sebelumnya)"}
  L -->|Ya| ST1["run_selftest(once), lalu restart"]
  L -->|Tidak| M{"Safe mode?"}
  M -->|Ya| LOG["run_main(logger) tanpa Wi-Fi"]
  M -->|Tidak| R(["Cabang sesuai run= (bagian 3)"])
```

Catatan (v1.0.4):
- Event dari `config_load`, `secret_import`, dan `nodeinfo_boot_id` ditahan di RAM (maks 24) dan ditulis setelah `boot` diketahui. Waktu (`up_ms`, `epoch`) adalah waktu kejadian. Sebelumnya tercatat `boot = 0` (A3).
- Antrean event MQTT aktif sejak boot, jadi event awal boot ikut terkirim begitu MQTT tersambung (A2).
- Event `BOOT` ditulis setelah event config dan `E-SYS-RESET-*`, jadi bukan baris pertama satu boot. Kelompokkan per kolom `boot`.

<a id="run"></a>
## 3. Pilihan langkah (`run=`) dan task yang berjalan

| `run=` | Fungsi | Isi |
|---|---|---|
| `selftest` | `run_selftest` | Langkah 0: SYS, CFG, SD, I²C/SHT, daya dan MQ, IR, servo, jaringan per profil sampai PUBACK. Hasil `/SYS/SELFTEST.TXT` |
| `logger` | `run_main(LOGGER)` | Sampler + storage + supervisor. Wi-Fi hanya untuk jam |
| `node` | `run_main(NODE)` | Logger + net (MQTT) |
| `full` | `run_main(FULL)` | Node + aktuasi |
| `ircap` / `coloc` / `grille` / `aim` | P1 sampai P4 | Langkah pendukung |
| `mqtest` | `run_mqtest` | Heater ON, OFF, ON, catat tiap detik ke `/SYS/MQTEST.CSV` |
| `diag` | `run_diag` | Uji pilihan (bagian 12) |

Task di `run_main`:

| Task | Prioritas | Logger | Node | Full | Diawasi heartbeat |
|---|---|---|---|---|---|
| supervisor | 8 | ya | ya | ya | watchdog perangkat keras (TWDT 30 s) |
| sampler | 7 | ya | ya | ya | 3 × interval, minimal 90 s |
| storage | 6 | ya | ya | ya | 90 s |
| actuate | 6 | | | ya | 120 s |
| net | 5 | | ya | ya | 90 s |
| wifimgr | 5 | ya (kalau wifi1_ssid diisi) | ya | ya | 300 s (v1.0.4) |
| mqtt (esp-mqtt) | 5 | | ya | ya | tidak bisa diberi heartbeat. Diganti aturan restart MQTT macet (bagian 11) |
| evlog | 3 | ya | ya | ya | tidak (hanya menulis; antrean dibatasi 48 baris) |
| timekeep | 4 | ya | ya | ya | tidak |
| button | 3 | ya | ya | ya | tidak |

<a id="sampler"></a>
## 4. Sampler, satu siklus (`sampler.c`)

```mermaid
flowchart TD
  A(["Hitung slot berikutnya"]) --> B{"Jam valid?"}
  B -->|Ya| C["idx = epoch_ms / slot + 1. Tidak boleh <= idx terakhir. Target = sekarang + sisa ke batas slot jam dinding"]
  B -->|Tidak| D["Target mengikuti uptime: target sebelumnya + interval"]
  C --> W["Tunggu target, cek tiap 1 s"]
  D --> W
  W --> J{"Jam melompat selama menunggu?"}
  J -->|Ya| J2["realign = true. Lompat mundur > 1 jam: nomor slot dihitung ulang"] --> A
  J -->|Tidak| R["Buat record: boot, seq++, up_ms, lag_ms = mulai - target, cfg"]
  R --> T{"Jam valid?"}
  T -->|Ya| T1["epoch = idx x interval, t_src. Ada slot terlewat dan bukan realign: SLOT_MISSED 0x04"]
  T -->|Tidak| T2["t_src none, TIME_INVALID 0x01. Terlambat > 1 slot: SLOT_MISSED"]
  T1 --> S["Baca SHT31 ruangan, grille, MQ (kalau heater diperintah ON)"]
  T2 --> S
  S --> S2["obs pasif tiap AC (cold_air / no_cold_air / unclear), E-GRILLE-ABSENT, E-GRILLE-CONDENSE"]
  S2 --> F["rf |= I2C_RECOVER 0x08 dari board. realign: TIME_REALIGN 0x20"]
  F --> H["Aturan heater MQ (bagian 5)"]
  H --> P["Aturan daya: v5d/v5a (A, vmon), VH_OUT 0x80, ADAPTER_LOST 0x40"]
  P --> Q{"Antrean ke storage (20) penuh?"}
  Q -->|Ya| Q1["Record dibuang, E-DATA-QUEUE-FULL"]
  Q -->|Tidak| Q2["Kirim ke storage"]
  Q1 --> A
  Q2 --> A
```

Pembacaan per varian:
- **A:** pilih kanal mux, baca SHT31 (ulang sekali), matikan semua kanal. Gagal bus: pemulihan bus. MQ lewat ADS1115 dengan semua kanal mux mati, N cuplikan, tunggu bit OS. Transaksi pilih/lepas mux untuk kanal grille memakai handle mux kedua di `grille_hz` (v1.0.4, B7).
- **B:** bus 1 dan bus 2 dibaca terpisah, pemulihan per bus. MQ lewat ADC1 GP2/GP3 dengan kalibrasi curve fitting.

<a id="heater"></a>
## 5. Aturan heater MQ (`mq_rules` di `sampler.c`)

```mermaid
flowchart TD
  A(["Setiap siklus"]) --> B{"Heater diperintah ON? (status perintah MQ_EN, bukan kondisi fisik)"}
  B -->|Tidak| B1["heat_s = 0, q MQ = 8"] --> Z(["Selesai"])
  B -->|Ya| C{"Lewat 60 s sejak ON, dan semua kanal < mq_off_mv?"}
  C -->|Ya| D{"mq_lost sudah true?"}
  D -->|Tidak| D1["mq_lost = true, E-MQ-NOPWR (sekali)"] --> D2
  D -->|Ya| D2["heat_s = 0, q MQ = 7, rf MQ_NOPWR 0x10"]
  C -->|Tidak| E{"mq_lost true?"}
  E -->|Ya| E1["mq_lost = false, heat_s = 0, E-MQ-NOPWR hilang"]
  E -->|Tidak| E2["heat_s += selisih uptime sejak siklus sebelumnya"]
  E1 --> F["Satu kanal saja < mq_off_mv setelah 60 s: E-MQ-CH-DEAD"]
  E2 --> F
  D2 --> G
  F --> G["board_note_mq_nopwr (sejak v1.0.5 tidak dipakai: adaptor tidak ditebak dari MQ). heat_s < mq_warmup_s: E-MQ-WARMUP. Jenuh: E-MQ-SATURATED. sd > 20 mV: E-MQ-NOISY. Simpan heat_s ke RTC"]
  G --> Z
```

Catatan hardware: kalau MQ_EN tidak memutus catu modul (handover 8.2), semua cabang di atas mengikuti **perintah**, bukan kondisi heater sebenarnya [CACAT C1]. Di Mode 1/2 heater selalu diperintah ON, jadi `heat_s` hanya lebih kecil dari pemanasan sebenarnya (konservatif). Sejak v1.0.5 adaptor tidak lagi ditebak dari MQ (F7): tanpa `vmon` adaptor dianggap ada, dan kanal MQ kosong atau dingin hanya memengaruhi kualitas data MQ (`q = 7`, `rf` 0x10). Sejak v1.0.4 Langkah 0 memeriksa hal ini (cek MQ OFF, `E-PWR-MQ-STUCK-ON`), tapi perbaikannya ada di hardware.

<a id="storage"></a>
## 6. Storage (`datalog.c`)

```mermaid
flowchart TD
  A(["Tunggu record, maks 5 s"]) --> B["Heartbeat storage"]
  B --> C{"Diminta aman cabut? (BOOT 3 s)"}
  C -->|Ya| C1["Tutup file, unmount, LED biru, tunggu kartu dicabut lalu dipasang lagi (cek tiap 5 s). Tidak dicabut 5 menit: dipakai lagi"]
  C -->|Tidak| D{"SD gagal dan sudah 30 s sejak coba terakhir?"}
  D -->|Ya| D1{"Mount ulang berhasil?"}
  D1 -->|Ya| D2["SD_BACK, muat FILES.TXT, mount_gen++"]
  D1 -->|Tidak| D3["E-SD-MOUNT"]
  C1 --> E
  D -->|Tidak| E
  D2 --> E
  D3 --> E
  E{"SD OK dan antrean RAM berisi?"} -->|Ya| E1["ramq_flush: tulis SEMUA entri ke SD (terkirim maupun belum), tertua dulu, lalu hapus dari RAM. Event RAMQ_FLUSH"]
  E -->|Tidak| G
  E1 --> G{"Ada record?"}
  G -->|Tidak| A
  G -->|Ya| H{"SD OK?"}
  H -->|Ya| W["write_record: nama file YYYYMMDD.CSV (tanggal UTC, jam valid) atau Bnnnn.CSV. File baru atau dibuka ulang: perbaiki baris terpotong, header, entri FILES.TXT. Tulis baris + CRC32, fsync"]
  W --> W1{"Berhasil?"}
  W1 -->|Ya| W2["Simpan sebagai record terbaru (jalur live), beri tahu net"]
  W1 -->|Tidak| X["E-SD-WRITE, unmount. Baris EVENTS.LOG ditahan di RAM sampai kartu kembali"] --> RQ
  H -->|Tidak| RQ["ramq_push: rf |= SD_FAIL 0x02. Antrean 64 penuh: buang tertua. Sudah terkirim: RAMQ_DROP_SENT. Belum: REC_LOST, E-SD-RAMQ-DROP"]
  W2 --> A
  RQ --> A
```

Catatan:
- Setiap baris di-fsync. Daya putus memotong paling banyak satu baris, yang diperbaiki saat file dibuka lagi (`E-SD-TAIL-REPAIRED`).
- Hanya storage yang menghapus entri antrean RAM (setelah tertulis ke SD, atau saat antrean penuh). Net hanya menandai entri yang sudah di-PUBACK (A1, v1.0.4).
- EVENTS.LOG ditulis satu task (`evlog`). Selama SD gagal, baris ditahan (maks 48) dan ditulis saat kartu kembali; yang terbuang dihitung sebagai `EVENTS_DROPPED` (A5, v1.0.4).

<a id="net"></a>
## 7. Net: kirim ke MQTT (`net.c`, `mqtt_link.c`)

Klien MQTT dijalankan sekali di awal dan menyambung ulang sendiri tiap 10 s. Saat CONNECTED: status `online:true` retained langsung diterbitkan (menimpa LWT sambungan lama), lalu topik perintah di-subscribe (Mode 3), lalu net dibangunkan.

```mermaid
flowchart TD
  A(["Tunggu notifikasi, maks 5 s"]) --> B["Heartbeat net"]
  B --> C{"MQTT tersambung?"}
  C -->|Tidak| A
  C -->|Ya| D{"Sambungan baru sejak putaran lalu?"}
  D -->|Ya| D1["Terbitkan meta (retained). Tanda tersusul = false"]
  D -->|Tidak| E
  D1 --> E["Antrean RAM: entri tertua yang belum ditandai terkirim. Sudah pernah terkirim lewat live: tandai saja. Selain itu kirim; PUBACK: tandai terkirim dan ingat seq di ring live. Entri tidak dihapus"]
  E --> L["Jalur live: record terbaru yang sudah di SD, kalau belum tersusul dan masih live, kirim sekali dan ingat seq-nya"]
  L --> M{"SD OK dan kartu baru di-mount?"}
  M -->|Ya| M1["Muat pointer PTR.TXT/PTR.BAK. Entri tidak cocok FILES.TXT: E-SD-PTR-RESET, mulai dari awal"]
  M -->|Tidak| N
  M1 --> N["Baca baris berikutnya dari pointer (maks 200 per putaran)"]
  N --> N1{"Hasil baca"}
  N1 -->|"tidak ada baris baru"| N2["Simpan pointer, backlog = 0 kalau antrean RAM kosong, tersusul = true"] --> EV
  N1 -->|"akhir entri"| N3["Pindah entri FILES.TXT berikutnya, simpan pointer"] --> N
  N1 -->|"header / CRC salah"| N4["Lewati. CRC salah: E-SD-BADLINE"] --> N
  N1 -->|"record, sudah terkirim lewat live atau antrean RAM"| N5["Lewati"] --> N
  N1 -->|record| P["JSON: delay_s, tx live/replay. Publish QoS 1, tunggu PUBACK 10 s"]
  P --> P1{"PUBACK?"}
  P1 -->|Ya| P2["Pointer maju. Simpan tiap 10 record. Replay: jeda 1/replay_rate"] --> N
  P1 -->|Tidak| P3["E-MQTT-PUBACK, pointer tidak maju, berhenti"] --> EV
  EV["Kirim maks 32 event dari antrean event (QoS 1, tanpa menunggu PUBACK)"] --> A
```

Aturan yang dipegang:
- Pointer hanya maju setelah PUBACK. Duplikat mungkin, data dari SD tidak hilang. Backend dedup `(node, boot, seq)`.
- `delay_s`: jam valid = selisih epoch. Jam belum valid tapi boot sama = selisih uptime. Selain itu `null`. **Live** kalau `delay_s ≤ 2 × interval_s`.
- Urutan tiba tidak dijamin, karena jalur live mendahului replay.
- Ring live (256 seq per boot) juga mencatat record yang terkirim dari antrean RAM, supaya record itu tidak dikirim lagi saat kirim ulang dari SD mencapainya. Kalau node reset di antaranya, record terkirim dua kali (dibuang backend lewat dedup).
- Antrean event MQTT (32) terisi sejak boot. Penuh: tiga tingkat: event biasa dibuang lebih dulu, lalu `REC_LOST`, `E-SD-RAMQ-DROP`, `TIME_SYNC`, dan paling akhir `BOOT`, semua `E-SYS-*`, `E-CFG-HW-MISMATCH`. Yang dibuang selalu yang tertua di tingkat terendah; kalau semua isi antrean lebih penting dari event baru, event baru yang dibuang. Dengan begitu `REC_LOST` yang berulang tiap slot saat gangguan lama tidak menggusur `BOOT`. Jumlah yang terbuang dikirim sebagai `EVENTS_DROPPED`.

<a id="wifi"></a>
## 8. Wi-Fi: manajer dua profil (`wifi_sta.c`)

```mermaid
flowchart TD
  A(["Loop manajer"]) --> B{"Tersambung?"}
  B -->|Ya| B1["Heartbeat. Tunggu putus, cek tiap 5 s. Tiap 30 s: sampel RSSI, rata-rata 10 sampel < -75 dBm naikkan E-WIFI-WEAK; >= -72 dBm dan sudah aktif 10 menit: hilangkan. E-WIFI-FLAP (> 5 putus per jam). Tiap 10 menit: pindai, perbarui E-WIFI-NOTFOUND profil lain"]
  B1 --> B2{"Putus?"}
  B2 -->|Ya| B3["Reset rata-rata RSSI. Tingkat kode profil naik ke FAIL (maks WARN di logger, coloc, grille), dicatat sebagai event"] --> A
  B2 -->|Tidak| A
  B -->|Tidak| C["Pindai (gagal: tunggu 10 s, ulang; tidak dianggap SSID hilang). Profil yang terlihat dengan RSSI >= wifi_min_rssi, urut profil 1 dulu. Tidak ada: yang terlihat, dari sinyal terkuat. Profil tak terlihat: E-WIFI-NOTFOUND"]
  C --> D["Coba tiap profil sampai 3 kali"]
  D --> E{"Hasil try_connect"}
  E -->|"dapat IP"| F{"generate_204 menjawab selain 204?"}
  F -->|Ya| F1["E-WIFI-PORTAL, profil dijeda 10 menit, putus"] --> D
  F -->|Tidak| G["Tersambung. Hapus kode profil ini. Pindah profil: E-WIFI-SWITCH. Mulai SNTP. Kode profil lain turun ke WARN, dicatat sebagai event"] --> A
  E -->|"alasan kredensial (15, 23, 202, 204)"| H{"Profil eap?"}
  H -->|Ya| H1["E-WIFI-EAP-FAIL. 3 kali berturut-turut: jeda 60 menit, E-WIFI-EAP-PAUSE"]
  H -->|Tidak| H2["E-WIFI-AUTH"]
  E -->|"alasan lain"| I["E-WIFI-CONNECT, tidak dihitung ke pelindung akun [CACAT B8]"]
  E -->|"AP tidak ditemukan / tanpa IP / CA EAP salah"| J["E-WIFI-NOTFOUND / NOIP / EAP-CA"]
  H1 --> K
  H2 --> K
  I --> K
  J --> K
  K{"Semua profil gagal?"} -->|Ya| K1["Tunggu 10, 30, 60, 120, lalu 300 s (heartbeat tiap 10 s)"] --> A
  K -->|Tidak| D
```

Tingkat kode per profil: FAIL kalau tidak ada profil tersambung dan mode mengirim data (`node`, `full`), WARN kalau profil lain tersambung. Di `logger`, `coloc`, dan `grille` paling tinggi WARN karena Wi-Fi hanya untuk jam (B2, v1.0.4).

<a id="waktu"></a>
## 9. Waktu (`timekeep.c`)

```mermaid
flowchart TD
  A(["Boot"]) --> B{"Reset software dan penanda jam RTC valid?"}
  B -->|Ya| B1["t_src = kept"]
  B -->|Tidak| B2["t_src = none, E-TIME-NONE"]
  B1 --> C(["Wi-Fi dapat IP"])
  B2 --> C
  C --> D["SNTP 2 server, mode IMMED, ulang tiap 1 jam"]
  D --> E{"Sinkron NTP?"}
  E -->|Ya| E1["t_src = ntp. Lompatan > 2 s: E-TIME-JUMP, sampler menyelaraskan slot (TIME_REALIGN). Event TIME_SYNC (pasangan up_ms dan epoch)"]
  E -->|"Belum, 2 menit sejak IP"| F["Header Date dari generate_204: t_src = http, E-TIME-HTTP. Diulang tiap jam selama NTP belum berhasil"]
  E -->|"Belum, 10 menit sejak IP"| G["E-TIME-NTP-TIMEOUT"]
  E1 --> H["Lebih dari 24 jam tanpa sinkron: E-TIME-STALE"]
  F --> H
```

`ntp` tidak pernah ditimpa `http` dalam satu boot.

<a id="aktuasi"></a>
## 10. Aktuasi, Mode 3 (`actuate.c`)

```mermaid
flowchart TD
  A(["Pesan di {prefix}/{room}/ac/{id}/cmd, diterima di task mqtt"]) --> Q0{"Antrean perintah (8) penuh?"}
  Q0 -->|Ya| Q1["ack rejected queue_full lewat outbox esp-mqtt (task mqtt). Tidak dicatat sebagai id diproses"]
  Q0 -->|Tidak| B{"JSON objek dengan id sah?"}
  B -->|Tidak| B1["ack rejected bad_format / bad_id"]
  B -->|Ya| B2{"Ada field selain id, ts, power, mode, setpoint_c, expect?"}
  B2 -->|Ya| B3["ack rejected unsupported_field + field. IR tidak dikirim"]
  B2 -->|Tidak| B4{"ts, power, mode, setpoint_c, expect benar dan expect searah power?"}
  B4 -->|Tidak| B5["ack rejected bad_format"]
  B4 -->|Ya| C{"id ada di 16 id terakhir?"}
  C -->|Ya| C1["ack duplicate, prev = state sebelumnya. Tidak dieksekusi"]
  C -->|Tidak| D{"Jam node valid?"}
  D -->|Tidak| D1["ack rejected time_invalid"]
  D -->|Ya| E{"Umur ts dalam +- cmd_ttl_s?"}
  E -->|Tidak| E1["ack rejected stale"]
  E -->|Ya| F{"Perintah terakhir ke AC ini < cmd_min_gap_s lalu?"}
  F -->|Ya| F1["ack rejected too_soon"]
  F -->|Tidak| G{"AC ini sedang diverifikasi?"}
  G -->|Ya| G1["ack busy"]
  G -->|Tidak| H{"File /IRCMD/lib/STATE.TXT ada?"}
  H -->|Tidak| H1["ack rejected unsupported_state, E-IR-CODE-MISSING"]
  H -->|Ya| I{"ac_count > 1 dan (servo=0 atau aim belum diisi)?"}
  I -->|Ya| I1["ack rejected aim_unset"]
  I -->|Tidak| J{"Adaptor lepas (hanya A dengan vmon, v1.0.5) dan servo perlu pindah?"}
  J -->|Ya| J1["ack rejected no_servo_power"]
  J -->|Tidak| K["Cek awal: suhu grille g0 dan median ruangan. Apakah AC sudah dalam kondisi yang diminta?"]
  K --> L["Arahkan servo (kalau perlu), tunggu servo_settle_ms, kirim IR, lepas servo"]
  L --> L1{"Kirim berhasil?"}
  L1 -->|Tidak| L2["ack failed code_load / ir_tx"]
  L1 -->|Ya| M["Event IR_SENT, ac_state = commanded"]
  M --> N{"expect = none?"}
  N -->|Ya| N1["ack sent_unverified expect_none"]
  N -->|Tidak| O{"Grille AC ini terbaca?"}
  O -->|Tidak| O1["ack sent_unverified no_grille"]
  O -->|Ya| P{"Sudah dalam kondisi yang diminta?"}
  P -->|Ya| P1["ack sent_unverifiable already_in_state"]
  P -->|Tidak| Q["ack sent, verifikasi dimulai"]
  Q --> R["Tiap 5 s baca grille. dT = g0 - g (cool) atau g - g0 (off)"]
  R --> S{"dT >= verify_delta_c?"}
  S -->|Ya| S1["ack confirmed grille_delta, ac_state = on / off"]
  S -->|"Tidak, lewat verify_window_s"| S2["ack not_confirmed, ac_state = unknown, E-ACT-NOT-CONFIRMED"]
```

IR dikirim berurutan (LED cuma satu, antrean perintah 8 sejak v1.0.5; sebelumnya 4 dan kelebihannya dibuang tanpa `ack`). Verifikasi tiap AC berjalan bersamaan. Node memakai clean session: perintah yang terbit saat node putus tidak dieksekusi dan tidak mendapat `ack`.

<a id="supervisor"></a>
## 11. Supervisor, health, dan LED

```mermaid
flowchart TD
  A(["Tiap 1 s"]) --> B["Reset TWDT. Task yang heartbeat-nya lewat batas (sampler, storage, net, actuate, wifimgr): tunggu antrean event tertulis (maks 1 s), restart lunak (SOFT_WDT)"]
  B --> C["Tiap 10 s: heap < 20 KB = E-SYS-HEAP-LOW"]
  C --> D["Tiap 10 menit: ruang SD, E-MQTT-BACKLOG kalau backlog > 1 jam"]
  D --> E["Tiap 1 jam: laju gagal I2C per kanal > 1 % = E-I2C-ERR-RATE"]
  E --> E2["MQTT putus >= 60 menit, Wi-Fi tersambung, MQTT pernah tersambung di boot ini, bukan E-MQTT-AUTH, antrean RAM kosong: restart lunak (task mqtt)"]
  E2 --> F{"Tingkat terburuk atau profil Wi-Fi berubah? (maks sekali per 10 s)"}
  F -->|Ya| G["Terbitkan status sekarang"]
  F -->|Tidak| H{"Sudah status_s sejak status terakhir?"}
  H -->|Ya| G
  G --> I["Tiap 60 s: baris konsol dan sisa stack minimum per task"]
  H -->|Tidak| I
  I --> A
```

Health manager: setiap kode punya status aktif, tingkat, dan penghitung. Event ditulis saat kode muncul, hilang, atau berubah tingkat (event `raised` dengan detail `tingkat berubah ke ...`, A4 v1.0.4). Crash: coredump ke partisi flash, alasan panic masuk detail `E-SYS-RESET-PANIC` di boot berikutnya. LED: 1 kedip/10 s OK, 2 kedip WARN, 3 sampai 7 kedip merah = area FAIL (SD, sensor, jaringan, config, daya), kedip cepat = safe mode, biru tetap = aman cabut SD.

<a id="diag"></a>
## 12. `run=diag` (v1.0.3)

```mermaid
flowchart TD
  A(["run=diag"]) --> B["board_init, header ke /SYS/DIAG.TXT"]
  B --> C{"diag_steps kosong?"}
  C -->|Ya| C1["Tampilkan daftar langkah, diam"]
  C -->|Tidak| D{"Ada penanda /SYS/DIAG_BO.ST?"}
  D -->|Ya| D1["Laporkan uji brownout sebelumnya: reset BROWNOUT = FAIL, reset lain = WARN. Hapus penanda, brownout tidak diulang di boot ini"]
  D -->|Tidak| E
  D1 --> E{"bootloop dipilih?"}
  E -->|Ya| E1["Catat boot ini ke DIAG_BOOT.CSV. Belum diag_reboots: restart otomatis atau tunggu RST. Sudah: ringkasan"]
  E -->|Tidak| F
  E1 --> F["mqoff, adcnoise, servooff, ir, ports, eapreason, brownout (yang dipilih, urutan tetap)"]
  F --> G["Heater dan servo mati, ringkasan HASIL, event DIAG, diam"]
```

Detail langkah dan cara membaca hasil: `PANDUAN_DIAG.md`.

<a id="cacat"></a>
## 13. Status cacat (review 16 Oktober 2026, diperbarui untuk v1.0.4)

"Diperbaiki" berarti kodenya sudah diubah, dikompilasi, dan (untuk logika yang bisa dipisah) diuji di host. **Belum ada yang diuji di hardware.**

| Kode | Ringkas | Status | Cara menguji di hardware |
|---|---|---|---|
| A1 | Net menghapus record antrean RAM setelah PUBACK sebelum ditulis ke SD | Diperbaiki v1.0.4 | U5 varian Mode 2 (`LAMPIRAN_UJI_KETAHANAN.md`): record rf 0x02 harus ada di SD dan di penerima |
| A2 | Event sebelum `net_start` tidak dikirim ke MQTT, BOOT/BOOTID-RESET bisa terbuang | Diperbaiki v1.0.4 | Mode 2: event `BOOT` dan kode config muncul di `rx.jsonl` |
| A3 | Event config dan secret tercatat `boot = 0` | Diperbaiki v1.0.4 | EVENTS.LOG setelah boot dengan `eap_pass` di CONFIG.TXT: baris `E-CFG-SECRET-PLAIN` memakai nomor boot benar |
| A4 | Perubahan tingkat kode tidak ditulis | Diperbaiki v1.0.4 | Matikan hotspot profil 2 saat profil 1 tersambung, lalu putuskan profil 1: muncul baris `tingkat berubah ke FAIL` |
| A5 | Event tidak tertulis selama SD gagal | Diperbaiki v1.0.4 | Aman cabut SD 5 menit saat Wi-Fi diputus: setelah kartu kembali, EVENTS.LOG memuat kejadian selama kartu dicabut |
| A6 | `cek_data.py` menilai seluruh kartu, FAIL boot lama terbawa, heat_s dari file salah | Diperbaiki v1.0.4 | Diuji dengan data sintetis (3 boot, jeda 70 jam). Jalankan pada data L1 asli |
| A7 | `analisis_grille.py` memilih dan menguji ambang di data yang sama | Diperbaiki v1.0.4 (leave-one-out, OFF ikut, maksimum dalam jendela) | P3 dengan catatan ON/OFF |
| A8 | Selftest tanpa cek MQ OFF | Diperbaiki v1.0.4 (`E-PWR-MQ-STUCK-ON`, A dan B) | Langkah 0 di B sekarang: hasil yang diharapkan FAIL MQOFF sampai rework diperbaiki |
| B1 | Wi-Fi tidak memindai ulang saat tersambung | Diperbaiki v1.0.4 (tiap 10 menit) | Nyalakan hotspot profil 2 setelah boot: `E-WIFI-NOTFOUND` p2 hilang dalam ≤ 10 menit |
| B2 | Kode Wi-Fi FAIL di mode logger | Diperbaiki v1.0.4 | `run=logger` dengan SSID salah: kode WARN, LED 2 kedip |
| B3 | `E-WIFI-WEAK` berkedip | Diperbaiki v1.0.4 (rata-rata 5 menit, bertahan 10 menit) | Hitung event WEAK per hari di L2, bandingkan dengan v1.0.1 |
| B4 | Selftest servo semua 1500 µs | Diperbaiki v1.0.4 | Langkah 0 dengan `ac_count=3` tanpa `acN_aim_us`: servo bergerak ke 1000, 1500, 2000 µs |
| B5 | Hash cfg memuat kunci non-fisik | Diperbaiki v1.0.4 (`hashv=2`) | Ganti `run=logger` ke `node`: `cfg=` di banner tetap |
| B6 | Selftest A: `VMON_ABSENT` palsu lewat USB | Diperbaiki v1.0.4 | Langkah 0 A lewat USB dengan `vmon=1`: `E-PWR-ADAPTER-LOST`, bukan `VMON_ABSENT` |
| B7 | Transaksi mux grille memakai `i2c_hz` | Diperbaiki v1.0.4 | Butuh grille terpasang di kabel 5 m. Laju gagal grille di L1 |
| B8 | Kode alasan password salah EAP belum diketahui | **Terbuka, NEED DATA** | `run=diag` `eapreason` |
| C1 | Status heater hanya perintah (hardware MQ_EN) | **Terbuka, hardware** | `run=diag` `mqoff` + multimeter, lalu perbaiki rework |
| C2 | wifimgr dan task MQTT tidak diawasi | Diperbaiki v1.0.4 (heartbeat wifimgr, aturan restart MQTT macet) | Sulit dipicu sengaja. Pantau `E-SYS-RESET-WDT` di L2 |

Temuan tambahan saat menyusun v1.0.4 (sudah diperbaiki di versi yang sama):

| Kode | Masalah | Perbaikan |
|---|---|---|
| D1 | Setelah A1 diperbaiki, record antrean RAM yang sudah terkirim akan terkirim lagi saat kirim ulang dari SD mencapainya (duplikat sistematis, memakan kuota) | Record dari antrean RAM dicatat di ring live, dilewati saat replay. Jalur live juga melewati record yang sudah terkirim dari antrean RAM |
| D2 | Pemindaian Wi-Fi yang gagal dibaca sebagai "semua SSID tidak terlihat", memicu `E-WIFI-NOTFOUND` palsu | `scan_profiles` mengembalikan status; gagal = coba lagi 10 s |
| D3 | Variabel 64-bit di `timekeep.c`, `sampler.c`, `wifi_sta.c` dibaca lintas task/core tanpa kunci (bisa terbaca setengah jadi di Xtensa 32-bit) | `rd64`/`wr64` dengan spinlock |
| D4 | `irraw_load` memotong kode IR yang terlalu panjang tanpa memberi tahu; `irraw_save` tanpa fsync; `mkdir` di P1 tanpa kunci SD | Kode terlalu panjang ditolak (`ESP_ERR_INVALID_SIZE`), fsync, kunci SD |
| D5 | Event terakhir sebelum restart yang disengaja bisa tidak sempat tertulis | `events_flush` sebelum restart |
