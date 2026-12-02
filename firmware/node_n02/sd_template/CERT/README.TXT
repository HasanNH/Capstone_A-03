Folder CERT - sertifikat CA (format PEM, teks yang diawali -----BEGIN CERTIFICATE-----)

EAP_CA.PEM  CA server RADIUS UGM-Secure. Dipakai kalau eap_ca=sd (default).
            SYARAT DEPLOY. Tanpa file ini profil eap gagal dengan E-WIFI-EAP-CA.
            Cara mendapatkannya (spesifikasi 6.3):
            1. Sambungkan laptop Windows atau iPhone ke UGM-Secure, buka detail sertifikat
               di layar konfirmasi pertama. Catat nama penerbit (issuer) dan nama server.
            2. Penerbit CA publik (DigiCert, Sectigo, GlobalSign, ISRG): file ini tidak perlu.
               Isi eap_ca=bundle dan eap_domain=<nama server> di CONFIG.TXT.
            3. Penerbit CA internal: minta file CA ke DTI, atau ekspor dari macOS, simpan di sini
               dengan nama EAP_CA.PEM. Isi eap_domain kalau nama server diketahui.
            4. eap_ca=none hanya dengan keputusan tertulis di logbook (password SSO bisa
               diterima AP palsu). Node selalu menampilkan E-WIFI-EAP-NOVERIFY.
            Kalau file berformat DER (biner, .cer/.crt), ubah dulu:
               openssl x509 -inform der -in ca.cer -out EAP_CA.PEM

CA.PEM      CA broker EMQX. Hanya dipakai kalau mqtt_ca=sd. Default mqtt_ca=bundle
            (CA publik bawaan firmware) biasanya cukup untuk EMQX Serverless.
            Kalau mqtt_ca=sd tapi file ini tidak ada, node memakai bundle dan mencatat
            peringatan di konsol.

Masa berlaku sertifikat tidak dicek (jam belum valid sebelum jaringan tersambung).
Rantai CA tetap dicek. Nama server dicek untuk MQTT (dari mqtt_uri), dan untuk EAP hanya kalau
eap_domain diisi.
