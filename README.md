# Pemutus Charger Otomatis INA219 + Relay — ESP32 + INA219 + Relay + LCD I2C

HP dicas semalaman, baterainya cepat rusak. Baterai lithium yang
dibiarkan menempel di charger sampai pagi terus ditekan di tegangan
penuh, dan itu mempercepat penurunan kapasitasnya. Alat kecil ini
memutus charger sendiri begitu baterai penuh: modul INA219 mengukur
arus pengisian, dan saat arus turun di bawah 100 miliampere — tanda
baterai sudah penuh — ESP32 mematikan relay, jalur 5 volt ke HP
terputus, buzzer berbunyi sekali, dan LCD menulis PENUH. Tekan tombol
resume untuk mulai mengecas lagi.

Video penjelasan (60 detik):
https://youtube.com/shorts/HoXGR3M5WSM

## Komponen

| Bagian | Keterangan |
|---|---|
| ESP32 DevKit | Otak alat |
| Modul INA219 (alamat I2C 0x40) | Mengukur tegangan bus dan arus pengisian; shunt 0,1 ohm di modul |
| Modul relay 1 channel, aktif LOW | Memutus jalur 5 V charger ke HP (COM -> NO) |
| LCD 16x2 I2C (alamat 0x27) | Menampilkan tegangan + arus dan status (MENUNGGU / MENGISI / PENUH) |
| Buzzer aktif | Berbunyi sekali 500 ms saat baterai penuh |
| Tombol tekan | Resume: mulai mengecas lagi setelah relay putus |
| Charger HP 5 V 2 A | Yang diputus — masuk ke INA219 VIN+ |
| HP (beban) | Yang dicas — dicolok lewat relay NO |
| Catu USB 5V | Adaptor atau port laptop, untuk ESP32 + LCD |

## Wiring

| Dari | Ke |
|---|---|
| Charger HP 5 V (+) | INA219 VIN+ |
| INA219 VIN- | Relay COM |
| Relay NO | HP (+) |
| HP (-) | Charger HP 5 V (-) |
| INA219 VCC | ESP32 3V3 |
| INA219 GND | GND |
| INA219 SDA | ESP32 GPIO21 |
| INA219 SCL | ESP32 GPIO22 |
| LCD SDA | ESP32 GPIO21 (bus I2C yang sama dengan INA219) |
| LCD SCL | ESP32 GPIO22 (bus I2C yang sama dengan INA219) |
| LCD VCC | 5V |
| LCD GND | GND |
| Relay IN | ESP32 GPIO25 (aktif LOW: LOW = relay ON, HIGH = relay OFF) |
| Relay VCC | 5V |
| Relay GND | GND |
| Relay NC | Tidak dipakai |
| Buzzer + | ESP32 GPIO26 (aktif HIGH) |
| Buzzer - | GND |
| Tombol resume | ESP32 GPIO32 (INPUT_PULLUP, ditekan = LOW), kaki lain ke GND |
| USB 5V | ESP32 VIN (lewat konektor USB board) |
| Semua GND | Digabung (charger -, INA219, relay, LCD, buzzer, tombol, USB -) |

Skema lengkap: [schematic.png](schematic.png)

PERHATIAN: charger 5 V HANYA masuk ke VIN+ / VIN- modul INA219 dan
ke relay — JANGAN pernah menyambung charger ke pin ESP32. INA219
mengukur arus dari selisih tegangan di resistor shunt antara VIN+ dan
VIN-, dan tegangan bus di sisi VIN- terhadap GND. Tanpa GND bersama
(charger - digabung dengan GND ESP32), pembacaan tegangan bus tidak
ada acuannya. ESP32 + LCD dicatu USB 5 V terpisah.

## Cara kerja

INA219 duduk di jalur antara charger dan HP: arus dari charger masuk
lewat VIN+, keluar lewat VIN- menuju relay COM, lalu lewat kontak NO
ke HP, dan kembali ke charger -. Di dalam modul ada resistor shunt
0,1 ohm; INA219 mengukur beda tegangan di shunt itu untuk menghitung
arus, mengukur tegangan bus, dan mengalikan keduanya menjadi daya —
ketiganya dibaca ESP32 lewat I2C.

Baterai lithium yang hampir penuh menarik arus makin kecil. Sketch
memakai mesin status tiga keadaan:

- MENUNGGU — relay ON, menunggu HP dicolok. Begitu arus naik di atas
  150 miliampere, pindah ke MENGISI.
- MENGISI — arus dibaca tiap 2 detik. Kalau arus turun di bawah
  100 miliampere selama 3 kali baca berturut-turut (6 detik), baterai
  dianggap penuh dan pindah ke PENUH. Konfirmasi 3 kali baca mencegah
  pemutusan palsu saat arus HP sempat turun sebentar. Kalau arus
  nyaris nol (HP dicabut), kembali ke MENUNGGU dengan relay tetap ON.
- PENUH — relay OFF (jalur 5 V terputus), buzzer berbunyi sekali
  500 ms, LCD menulis "PENUH - PUTUS". Relay tetap mati sampai tombol
  resume ditekan, karena setelah putus tidak ada lagi arus yang bisa
  diukur — alat tidak bisa tahu sendiri kapan HP dicabut atau diganti.

LCD baris pertama menampilkan tegangan dan arus, baris kedua
menampilkan status. Semua angka juga dicetak ke Serial Monitor
(115200 baud) tiap 2 detik.

Kalau INA219 tidak ditemukan di bus I2C saat start, LCD menampilkan
"INA219 hilang!" dan sketch berhenti — cek wiring SDA/SCL dan alamat
modul (0x40, bisa diubah dengan jumper A0/A1 di modul).

## Konfigurasi (di awal sketch)

- `AMBANG_PENUH_MA` (100.0) — di bawah arus ini baterai dianggap penuh.
- `AMBANG_MULAI_MA` (150.0) — di atas arus ini HP dianggap mulai dicas.
- `AMBANG_CABUT_MA` (10.0) — di bawah arus ini HP dianggap dicabut.
- `JUMLAH_KONFIRMASI_PENUH` (3) — baca berturut-turut di bawah ambang penuh sebelum memutus.
- `INTERVAL_BACA_MS` (2000) — baca INA219 tiap 2 detik.
- `DURASI_BEEP_MS` (500) — buzzer berbunyi sekali saat penuh.
- `DEBOUNCE_TOMBOL_MS` (50) — debounce tombol resume.
- `ALAMAT_INA219` (0x40) — alamat I2C modul INA219.
- `ALAMAT_LCD` (0x27) — alamat I2C LCD 16x2.

Kalibrasi 32 V / 2 A dipakai di sketch (`setCalibration_32V_2A`) —
cocok untuk charger HP 5 V 2 A. Rentang 2 ampere adalah batas untuk
shunt 0,1 ohm bawaan modul — kalau chargermu menarik arus lebih dari
2 ampere, ganti resistor shunt modul dengan nilai yang lebih kecil
(dan hitung ulang kalibrasinya) atau pakai modul INA219 dengan shunt
yang sesuai. Pantau lewat Serial Monitor (115200 baud): tiap 2 detik
tegangan, arus, dan status dicetak.

## Library yang dibutuhkan

- Adafruit INA219 1.2.3 (butuh Adafruit BusIO + Adafruit Unified Sensor).
- LiquidCrystal_I2C 1.1.2 (LCD 16x2 via backpack PCF8574).

Library ada di folder `libraries/` (file ZIP, folder library di
top-level zip) — pasang lewat Arduino IDE (Sketch > Include Library >
Add .ZIP Library) atau salin ke folder libraries Arduino.

## Compile

```sh
arduino-cli compile --fqbn esp32:esp32:esp32 PemutusChargerOtomatisINA219
```

Terverifikasi 11 Des 2026: sketch 323.513 byte (24% flash),
RAM 24.752 byte (7%), ESP32 core 4.0.0, arduino-cli 1.6.0.

## Lisensi

MIT — lihat [LICENSE](LICENSE).
