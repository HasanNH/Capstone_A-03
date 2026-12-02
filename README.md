# Capstone_A-03

Bukti artefak tim A-03 untuk Capstone, khususnya bagian perangkat keras dan firmware node.

## Isi repo

| Folder | Isi | Bukti |
|---|---|---|
| `firmware/node_n01` | Sumber firmware ESP-IDF untuk N01 (Node A), termasuk dokumen di `docs/`. Tanpa `build/` dan `managed_components/`. | B3, B4 |
| `firmware/node_n02` | Sumber firmware ESP-IDF untuk N02 (Node B), termasuk dokumen di `docs/`. Tanpa `build/` dan `managed_components/`. | B3, B4 |
| `hardware/kicad/n01` | Proyek KiCad N01 (AbalAbal) beserta folder cadangan otomatis dan library kustom. | B1 |
| `hardware/kicad/n02` | Proyek KiCad N02 (newnode) beserta folder cadangan otomatis dan library kustom. | B1 |
| `hardware/skematik_pdf` | Ekspor PDF skematik N01 dan N02. | B2 |

## Yang sengaja tidak disertakan

- `sd_template/CONFIG.TXT` di kedua folder firmware. Berkas ini memuat konfigurasi jaringan dan broker, sehingga tidak diunggah.
- `main/core/secret.c` di kedua folder firmware. Berkas ini belum diperiksa, sehingga tidak diunggah.
- Folder `build/` dan `managed_components/`. Keduanya dapat dibangun ulang dari sumber dan dependensi.

Panduan membangun dan menguji ada di `README.md` masing-masing folder node.
