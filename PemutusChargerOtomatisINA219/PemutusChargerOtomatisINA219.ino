// PemutusChargerOtomatisINA219.ino — Pemutus charger HP otomatis saat
// baterai penuh, berbasis ESP32 + INA219 + relay + LCD I2C + buzzer.
//
// Cara kerja:
//   1. Charger HP 5 V masuk ke INA219 VIN+, keluar lewat VIN- menuju
//      relay (COM -> NO), lalu ke HP. Modul INA219 mengukur tegangan bus
//      (tegangan charger) dan arus yang mengalir lewat resistor shunt
//      0,1 ohm di modul — semuanya lewat I2C. Rentang kalibrasi
//      32 V / 2 A, cukup untuk charger HP 5 V 2 A.
//   2. Baterai lithium HP yang hampir penuh menarik arus makin kecil.
//      Saat arus turun di bawah AMBANG_PENUH_MA (100 mA) selama
//      JUMLAH_KONFIRMASI_PENUH kali baca berturut-turut (3 x 2 detik),
//      baterai dianggap penuh.
//   3. Begitu penuh, ESP32 mematikan relay (relay aktif LOW, jadi pin
//      HIGH = relay mati), jalur 5 V ke HP terputus, buzzer berbunyi
//      sekali, dan LCD menulis PENUH.
//   4. Relay tetap mati sampai tombol resume ditekan — karena setelah
//      putus tidak ada lagi arus yang bisa diukur, alat tidak bisa tahu
//      sendiri kapan HP dicabut atau diganti. Tekan tombol untuk mulai
//      mengecas lagi.
//   5. LCD menampilkan tegangan + arus di baris pertama, status
//      (MENUNGGU / MENGISI / PENUH) di baris kedua, tiap 2 detik.
//
// Mesin status:
//   MENUNGGU -> (arus di atas AMBANG_MULAI_MA) -> MENGISI
//   MENGISI  -> (arus di bawah AMBANG_PENUH_MA, 3x berturut-turut) -> PENUH
//   MENGISI  -> (arus nyaris nol, HP dicabut) -> MENUNGGU
//   PENUH    -> (tombol resume ditekan) -> MENUNGGU
//
// Pinout (HARUS sama dengan skema di schematic.png):
//   GPIO21 -> INA219 SDA dan LCD SDA (bus I2C yang sama)
//   GPIO22 -> INA219 SCL dan LCD SCL (bus I2C yang sama)
//   GPIO25 -> relay 1 channel, aktif LOW (LOW = relay ON, HIGH = relay OFF)
//   GPIO26 -> buzzer aktif HIGH
//   GPIO32 -> tombol resume (INPUT_PULLUP, ditekan = LOW)
//
// Jalur daya charger (HARUS sama dengan skema):
//   Charger 5 V (+) -> INA219 VIN+ ; INA219 VIN- -> relay COM ;
//   relay NO -> HP (+) ; HP (-) -> charger 5 V (-).
//   INA219 mengukur arus dari selisih tegangan di resistor shunt antara
//   VIN+ dan VIN-, dan tegangan bus di sisi VIN- terhadap GND.
//   GND INA219, GND relay, dan GND ESP32 digabung dengan charger (-)
//   — tanpa GND bersama, pembacaan tegangan bus tidak ada acuannya.
//   ESP32 + LCD dicatu USB 5 V terpisah; charger 5 V HANYA masuk ke
//   VIN+ / VIN- modul INA219 dan ke relay, bukan ke pin ESP32.
//
// Library yang dibutuhkan (lihat folder libraries/ di repo):
//   - Adafruit INA219 1.2.3 (butuh Adafruit BusIO + Adafruit Unified Sensor)
//   - LiquidCrystal_I2C 1.1.2
//
// Catu daya: ESP32 + LCD dari USB 5 V. INA219 VCC dari 3V3 ESP32.
// Relay VCC dari 5 V (koil relay 5 V), IN relay dari GPIO25.

#include <Wire.h>
#include <Adafruit_INA219.h>
#include <LiquidCrystal_I2C.h>

// -------------------- pin --------------------
const uint8_t PIN_RELAY   = 25;  // aktif LOW: LOW = relay ON (cas jalan)
const uint8_t PIN_BUZZER  = 26;  // aktif HIGH
const uint8_t PIN_TOMBOL  = 32;  // resume, INPUT_PULLUP (ditekan = LOW)
const uint8_t PIN_SDA     = 21;  // bus I2C: INA219 + LCD
const uint8_t PIN_SCL     = 22;  // bus I2C: INA219 + LCD

// -------------------- konfigurasi --------------------
const float         AMBANG_PENUH_MA         = 100.0f;  // di bawah ini = penuh
const float         AMBANG_MULAI_MA         = 150.0f;  // di atas ini = mulai cas
const float         AMBANG_CABUT_MA         = 10.0f;   // di bawah ini = HP dicabut
const uint8_t       JUMLAH_KONFIRMASI_PENUH = 3;       // 3 baca x 2 detik = 6 detik
const unsigned long INTERVAL_BACA_MS        = 2000;    // baca INA219 tiap 2 detik
const unsigned long DURASI_BEEP_MS          = 500;     // buzzer bunyi sekali 500 ms
const unsigned long DEBOUNCE_TOMBOL_MS      = 50;      // debounce tombol resume
const uint8_t       ALAMAT_INA219           = 0x40;    // alamat I2C modul INA219
const uint8_t       ALAMAT_LCD              = 0x27;    // alamat I2C LCD 16x2
const uint8_t       KOLOM_LCD               = 16;
const uint8_t       BARIS_LCD               = 2;
const uint32_t      KECEPATAN_SERIAL        = 115200;

// -------------------- objek --------------------
Adafruit_INA219 ina219(ALAMAT_INA219);
LiquidCrystal_I2C lcd(ALAMAT_LCD, KOLOM_LCD, BARIS_LCD);

// -------------------- status --------------------
enum StatusCas { MENUNGGU, MENGISI, PENUH };
StatusCas statusCas = MENUNGGU;

float teganganVolt = 0.0f;    // tegangan bus charger (volt)
float arusMiliampere = 0.0f;  // arus pengisian (mA)
uint8_t hitungDiBawahAmbang = 0;  // baca berturut-turut di bawah ambang penuh
unsigned long waktuBacaTerakhirMs = 0;
unsigned long waktuTombolTerakhirMs = 0;
bool tombolTerakhirHigh = true;  // INPUT_PULLUP: HIGH = tidak ditekan

// -------------------- relay + buzzer --------------------
// Relay aktif LOW: LOW = cas jalan, HIGH = cas putus.
void aturRelay(bool casJalan) {
  digitalWrite(PIN_RELAY, casJalan ? LOW : HIGH);
}

// Bunyi sekali 500 ms saat baterai penuh (dipanggil sekali di transisi).
void bunyiSekaliPenuh() {
  digitalWrite(PIN_BUZZER, HIGH);
  delay(DURASI_BEEP_MS);
  digitalWrite(PIN_BUZZER, LOW);
}

// -------------------- LCD --------------------
const char* teksStatus() {
  switch (statusCas) {
    case MENGISI:  return "MENGISI";
    case PENUH:    return "PENUH - PUTUS";
    default:       return "MENUNGGU HP...";
  }
}

void tampilkanLcd() {
  char baris1[17];
  char baris2[17];
  snprintf(baris1, sizeof(baris1), "%.2fV %.0fmA",
           teganganVolt, arusMiliampere);
  snprintf(baris2, sizeof(baris2), "%s", teksStatus());
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(baris1);
  lcd.setCursor(0, 1);
  lcd.print(baris2);
}

// -------------------- tombol resume --------------------
// Tombol ditekan (LOW) -> dari PENUH kembali ke MENUNGGU dan relay ON.
// Debounce sederhana: abaikan perubahan yang terlalu cepat.
void periksaTombolResume() {
  bool tombolHigh = digitalRead(PIN_TOMBOL) == HIGH;
  unsigned long sekarang = millis();
  if (tombolHigh != tombolTerakhirHigh) {
    tombolTerakhirHigh = tombolHigh;
    if (sekarang - waktuTombolTerakhirMs < DEBOUNCE_TOMBOL_MS) return;
    waktuTombolTerakhirMs = sekarang;
    if (!tombolHigh && statusCas == PENUH) {
      statusCas = MENUNGGU;
      hitungDiBawahAmbang = 0;
      aturRelay(true);
      Serial.println("Tombol resume: mulai mengecas lagi.");
      tampilkanLcd();
    }
  }
}

// -------------------- baca sensor + mesin status --------------------
void bacaSensorDanPerbaruiStatus() {
  teganganVolt = ina219.getBusVoltage_V();
  arusMiliampere = ina219.getCurrent_mA();

  switch (statusCas) {
    case MENUNGGU:
      // HP baru dicolok: arus naik di atas ambang mulai -> MENGISI.
      if (arusMiliampere >= AMBANG_MULAI_MA) {
        statusCas = MENGISI;
        hitungDiBawahAmbang = 0;
        Serial.println("HP terdeteksi, mulai mengisi.");
      }
      break;

    case MENGISI:
      if (arusMiliampere < AMBANG_CABUT_MA) {
        // HP dicabut di tengah jalan: kembali menunggu, relay tetap ON.
        statusCas = MENUNGGU;
        hitungDiBawahAmbang = 0;
        Serial.println("HP dicabut, kembali menunggu.");
      } else if (arusMiliampere < AMBANG_PENUH_MA) {
        // Arus kecil: hitung konfirmasi supaya lonjakan sesaat tidak
        // langsung memutus (mis. HP sempat turun arusnya sebentar).
        hitungDiBawahAmbang++;
        if (hitungDiBawahAmbang >= JUMLAH_KONFIRMASI_PENUH) {
          statusCas = PENUH;
          aturRelay(false);
          tampilkanLcd();
          bunyiSekaliPenuh();
          Serial.println("Baterai penuh, charger diputus.");
        }
      } else {
        hitungDiBawahAmbang = 0;
      }
      break;

    case PENUH:
      // Relay mati sampai tombol resume ditekan (lihat periksaTombolResume).
      break;
  }

  tampilkanLcd();

  Serial.print("Tegangan: ");
  Serial.print(teganganVolt, 2);
  Serial.print(" V | Arus: ");
  Serial.print(arusMiliampere, 0);
  Serial.print(" mA | Status: ");
  Serial.println(teksStatus());
}

// -------------------- setup / loop --------------------
void setup() {
  Serial.begin(KECEPATAN_SERIAL);
  pinMode(PIN_RELAY, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_TOMBOL, INPUT_PULLUP);
  aturRelay(true);  // mulai dengan relay ON (siap mengecas)
  digitalWrite(PIN_BUZZER, LOW);

  Wire.begin(PIN_SDA, PIN_SCL);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Pemutus Charger");
  lcd.setCursor(0, 1);
  lcd.print("INA219 siap...");

  // Kalibrasi 32 V / 2 A — cocok untuk charger HP 5 V 2 A.
  if (!ina219.begin()) {
    Serial.println("INA219 tidak ditemukan di I2C! Cek wiring SDA/SCL.");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("INA219 hilang!");
    lcd.setCursor(0, 1);
    lcd.print("Cek SDA/SCL");
    while (true) {
      delay(1000);  // berhenti: tanpa INA219 tidak ada yang bisa diukur
    }
  }
  ina219.setCalibration_32V_2A();
  Serial.println("INA219 siap. Membaca tiap 2 detik.");
  delay(1000);
}

void loop() {
  periksaTombolResume();
  unsigned long sekarang = millis();
  if (sekarang - waktuBacaTerakhirMs >= INTERVAL_BACA_MS) {
    waktuBacaTerakhirMs = sekarang;
    bacaSensorDanPerbaruiStatus();
  }
}
