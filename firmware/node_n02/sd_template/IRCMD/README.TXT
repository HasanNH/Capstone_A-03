Folder IRCMD - pustaka kode IR hasil rekaman P1 (run=ircap)

Susunan:  /IRCMD/<LIB>/<STATE>.TXT
  <LIB>    sama dengan acN_lib di CONFIG.TXT. Satu folder per MODEL REMOTE, bukan per merek:
           dua AC semerek belum tentu memakai protokol IR yang sama.
  <STATE>  OFF, atau COOL_<suhu bulat 10..35>, misalnya COOL_25.
           Perintah MQTT {"power":"on","mode":"cool","setpoint_c":25} mencari COOL_25.TXT.
           Perintah {"power":"off"} mencari OFF.TXT. State yang tidak ada filenya ditolak
           dengan unsupported_state. File README*.TXT diabaikan.

Cara merekam (satu file per state):
  1. run=ircap, arahkan remote ke TSOP dari jarak 10 sampai 30 cm.
  2. COOL_xx: dengan AC dan remote dalam keadaan mati, atur remote ke mode cool dan suhu xx,
     atur kipas dan swing sama untuk SEMUA rekaman, lalu tekan tombol ON (kalau tombolnya
     satu ON/OFF, tekan sampai layar remote menunjukkan nyala).
     OFF: tekan tombol OFF sampai layar remote menunjukkan mati.
  3. Ulangi tombol yang sama sampai 3 tangkapan berurutan terbaca SAMA.
  4. Salin /SYS/IRCAP/CAPnnn.TXT terakhir ke /IRCMD/<LIB>/<STATE>.TXT.
  5. Cek putar ulang (tekan BOOT singkat di run=ircap memutar tangkapan terakhir):
     AC mati -> putar COOL_xx -> AC menyala di suhu xx. Putar lagi -> AC TETAP menyala.
     Kalau putaran kedua mematikan AC, remote itu memakai tombol toggle dan kodenya tidak
     bisa dipakai sebagai COOL_xx. Catat dan bahas dengan tim.

Format file (ditulis node, jangan diedit kecuali carrier):
  # a03 ir v1
  carrier=38000
  n=<jumlah durasi>
  +3500 -1750 +430 -1300 ...   (mikrodetik, + = ada carrier, - = jeda)

carrier tidak bisa diukur oleh TSOP, jadi selalu ditulis 38000. Frekuensi carrier remote tiap
merek BELUM DIKETAHUI. Kalau AC tidak merespons padahal LED IR terlihat menyala di kamera HP,
coba ubah carrier= ke 36000 atau 40000 (rentang yang diterima 20000 sampai 60000).

Kalau muncul E-IR-BUF-FULL, tangkapan terpotong. Jangan dipakai.
