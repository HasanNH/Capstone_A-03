sd_template - isi awal kartu microSD (FAT32) untuk node A-03

Salin ke akar kartu:
  CONFIG.TXT          wajib. Ganti semua nilai ISI-..., lalu pilih langkah dengan run=
  SECRET_CONTOH.TXT   contoh. Salin menjadi SECRET.TXT kalau perlu menaruh password
  CERT/               sertifikat CA (lihat CERT/README.TXT). EAP_CA.PEM syarat deploy UGM-Secure
  IRCMD/              pustaka kode IR untuk Mode 3 (lihat IRCMD/README.TXT)

Dibuat sendiri oleh node (jangan dihapus selama kampanye data):
  /DATA/YYYYMMDD.CSV atau /DATA/Bnnnn.CSV   data sensor, satu baris per slot, ada CRC
  /DATA/FILES.TXT                           daftar sesi file data (dipakai kirim ulang)
  /SYS/PTR.TXT, /SYS/PTR.BAK                posisi kirim ulang ke MQTT
  /SYS/BOOT.TXT                             nomor boot (cadangan dari memori internal)
  /EVENTS.LOG                               riwayat kode error muncul dan hilang
  /SYS/SELFTEST.TXT                         hasil Langkah 0
  /SYS/COLOC.CSV, /SYS/GRILLE.CSV           hasil P2 dan P3
  /SYS/IRCAP/CAPnnn.TXT                     tangkapan P1

Mencabut kartu saat node menyala: tahan BOOT 3 detik sampai LED biru menyala tetap,
cabut dalam 5 menit, salin data, pasang lagi. LED biru padam sendiri dan node melanjutkan
tanpa RST; record selama kartu dicabut (maks 64) ditulis ke kartu lebih dulu. Tekan RST hanya
kalau CONFIG.TXT diubah, setelah LED biru padam. Jangan menghapus FILES.TXT atau PTR.* di tengah
kampanye: node akan mengirim ulang dari awal (aman karena backend membuang duplikat,
tetapi boros kuota EMQX).
