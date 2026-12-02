# Revisi rev2 Node A dan Node B (22 Nov 2026)

Salinan dari `NodeA/NodeA` (AbalAbal) dan `NodeB/NodeB` (newnode) per 22 Nov 2026 14:23 WIB.
File asli tidak diubah. Posisi semua komponen, lubang baut H1-H4, dan ukuran board tetap.

## Perubahan

1. Konektor MQ135 jadi 3 pin (Node B: J11, J12; Node A: J11, J12, J13, J14)
   - Skematik: simbol `Conn_01x04` diganti `Conn_01x03`. Kawat AO dipindah dari pin 4 ke pin 3
     (belokan L pendek dari pin 2 resistor 22k). Tanda no-connect di pin 3 lama dihapus.
   - PCB: footprint `MX126-5.0-04P` diganti `MX126-5.0-03P` di titik dan rotasi yang sama.
     Pin 1 dan 2 tidak bergeser. Ditambah satu track 0,5 mm (5 mm) dari bekas pin 4 ke pin 3.
   - Susunan pin baru: 1 = +5VD (VCC modul), 2 = GND, 3 = AO. DO modul tidak disambung.
     Firmware tidak memakai DO, jadi tidak ada perubahan firmware.
   - Net AO berganti nama `Net-(Jxx-Pin_4)` menjadi `Net-(Jxx-Pin_3)`. Anggota net tetap sama:
     Node B J11-R2, J12-R5; Node A J11-R2, J12-R5, J13-R7, J14-R9.
2. Label silkscreen di J15 (servo): SIG, 5V, GND. Di konektor MQ: 5V, GND, AO.
   Di Node B J11, label GND ada di sisi seberang badan terminal (dekat tepi board) karena sisi
   dalam tertutup pad R3. Label tetap segaris dengan pin-nya.
3. Isi pour GND dikosongkan supaya diisi ulang KiCad dan tidak ada tembaga lama yang menimpa
   track baru.

## Aturan sudut track (ditambahkan 22 Nov 15:30)

Semua belokan dan percabangan track sekarang >= 90 derajat (dicek dengan skrip: 0 sudut lancip di kedua board).
- Track AO baru ke pin 3 konektor MQ dirutekan ulang dengan belokan 45 derajat (sudut dalam 135).
- Sudut lancip bawaan desain lama juga diperbaiki: Node B 9 titik, Node A 7 titik.
  - Segmen dobel yang menumpuk dihapus (Node B: +3V3 di y=86,5 dan D1-K di x=79,75; Node A: /IR LED di R11).
  - Cabang yang menempel 45 derajat dipindah sedikit lalu keluar tegak lurus (90) sebelum belok 45.
    Ujung cabang tetap di titik yang sama.
  - Node B +5VA di pad C7: track horizontal diteruskan lurus ke dalam pad, diagonal 0,35 mm dihapus.
- Setelah perbaikan: short 0, net terputus 0, clearance minimum 0,30 mm.
- Semua segmen track mendapat UUID baru (akibat penulisan ulang); bentuk dan net tidak berubah selain titik di atas.

## Hasil pemeriksaan (skrip, bukan DRC KiCad)

- Short antar-net: 0. Net terputus (selain GND): 0. Clearance minimum 0,30 mm (aturan 0,3 mm).
- Q2/Q4 tetap di sisi bawah dengan orientasi benar.
- Label tidak menimpa pad atau courtyard dan berada di dalam board.
- Kawat skematik baru hanya menyentuh pin resistor dan pin 3 konektor yang dimaksud.

## WAJIB dilakukan di KiCad sebelum Gerber

1. Buka project rev2, PCB Editor: tekan **B** (Refill all zones).
2. Inspect > Design Rules Checker: harus 0 error. Cek juga tidak ada "unconnected items".
3. Schematic Editor: jalankan ERC.
4. Tools > Update PCB from Schematic (F8): seharusnya tidak ada perubahan, atau hanya
   penamaan net. Jika ada perubahan footprint atau sambungan, hentikan dan periksa.
5. Plot Gerber dan cek di Gerber Viewer.

## Kabel modul MQ135 ke terminal

Modul (umumnya VCC, GND, DO, AO; cek tulisan di modulmu) ke terminal:
VCC ke 5V, GND ke GND, AO ke AO. DO dibiarkan.
