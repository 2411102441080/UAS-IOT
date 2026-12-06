/*
  Smart Door Lock - SIMULASI WOKWI (ESP32)
  Pengganti: RC522 -> 2 tombol (VALID / SALAH), servo 360 -> servo sudut biasa
  Pin: LCD SDA=21 SCL=22 | Servo=18 | LED hijau=26 | LED merah=27 | Buzzer=25
       Tombol VALID=32 | Tombol SALAH=33
  Isi BOT_TOKEN & CHAT_ID dengan milikmu (atau biarkan kosong untuk uji tanpa Telegram).
*/
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>
#include <time.h>

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";
#define BOT_TOKEN "ISI_TOKEN_BOT"
#define CHAT_ID   "ISI_CHAT_ID"

#define SERVO_PIN  18
#define LED_HIJAU  26
#define LED_MERAH  27
#define BUZZER_PIN 25
#define BTN_VALID  32
#define BTN_SALAH  33

const unsigned long DURASI_BUKA  = 5000;
const byte          MAKS_SALAH   = 3;
const unsigned long DURASI_KUNCI = 10000;
const unsigned long BOT_INTERVAL = 4000;
const byte SUDUT_TUTUP = 0, SUDUT_BUKA = 90;

LiquidCrystal_I2C lcd(0x27, 16, 2);
Servo pintu;
WiFiClientSecure klien;
UniversalTelegramBot bot(BOT_TOKEN, klien);

bool pintuTerbuka = false, terkunci = false, telegramAktif = false;
byte jumlahSalah = 0;
unsigned long waktuBuka = 0, kunciSampai = 0, lcdTerakhir = 0, botTerakhir = 0;
String pesanTertunda = "";

struct Log { time_t waktu; char nama[16]; bool ok; };
Log riwayat[10];
byte jmlLog = 0, idxLog = 0;

void ledHijau(bool on) { digitalWrite(LED_HIJAU, on); }
void ledMerah(bool on) { digitalWrite(LED_MERAH, on); }

void tampil(const String& a, const String& b) {
  lcd.clear(); lcd.setCursor(0, 0); lcd.print(a); lcd.setCursor(0, 1); lcd.print(b);
}
void lcdBaris(byte baris, String s) {
  while (s.length() < 16) s += ' ';
  lcd.setCursor(0, baris); lcd.print(s.substring(0, 16));
}
void layarSiaga() { tampil("Pintu Terkunci", "Tempel Kartu..."); }

String formatWaktu(time_t t) {
  if (t < 1700000000) return "--:--:--";
  struct tm tmv; localtime_r(&t, &tmv);
  char b[20]; strftime(b, sizeof(b), "%d/%m %H:%M:%S", &tmv);
  return String(b);
}

void nada(int f, int ms) {
  long periode = 1000000L / f, siklus = (long)f * ms / 1000;
  for (long i = 0; i < siklus; i++) {
    digitalWrite(BUZZER_PIN, HIGH); delayMicroseconds(periode / 2);
    digitalWrite(BUZZER_PIN, LOW);  delayMicroseconds(periode / 2);
    if ((i & 63) == 0) yield();
  }
}
void nadaBenar() { nada(1000, 80); delay(20); nada(1500, 80); delay(20); nada(2000, 140); }
void nadaSalah() { nada(300, 450); delay(80); nada(200, 450); }
void nadaAlarm() { for (byte i = 0; i < 5; i++) { nada(2500, 130); delay(30); nada(1800, 130); delay(30); } }

void gerakServo(byte tujuan) { pintu.write(tujuan); delay(600); }
void bukaPintu()  { gerakServo(SUDUT_BUKA); }
void tutupPintu() { gerakServo(SUDUT_TUTUP); }

void catatLog(const char* nama, bool ok) {
  riwayat[idxLog].waktu = time(nullptr);
  strncpy(riwayat[idxLog].nama, nama, 15); riwayat[idxLog].nama[15] = 0;
  riwayat[idxLog].ok = ok;
  idxLog = (idxLog + 1) % 10;
  if (jmlLog < 10) jmlLog++;
}
String teksLog() {
  if (jmlLog == 0) return "Belum ada riwayat akses.";
  String s = "Riwayat akses (terbaru dulu):\n";
  for (byte i = 0; i < jmlLog; i++) {
    int k = (idxLog - 1 - i + 10) % 10;
    s += String(i + 1) + ". " + formatWaktu(riwayat[k].waktu) + " - " + riwayat[k].nama;
    s += riwayat[k].ok ? " (berhasil)\n" : " (GAGAL)\n";
  }
  return s;
}

void kirim(const String& pesan) {
  Serial.println("[TG] " + pesan);
  if (!telegramAktif || WiFi.status() != WL_CONNECTED) return;
  bot.sendMessage(CHAT_ID, pesan, "");
}
String teksStatus() {
  String s = "Status sistem\n";
  s += String("Pintu: ") + (pintuTerbuka ? "TERBUKA" : "TERTUTUP") + "\n";
  s += terkunci ? "Sistem: DIKUNCI sementara\n" : "Sistem: SIAGA\n";
  s += "Salah beruntun: " + String(jumlahSalah) + "/" + String(MAKS_SALAH) + "\n";
  s += "Wi-Fi: " + String(WiFi.RSSI()) + " dBm\nWaktu: " + formatWaktu(time(nullptr));
  return s;
}

void prosesBuka(const char* nama, bool remote) {
  jumlahSalah = 0; ledMerah(false); ledHijau(true);
  tampil("Akses Diterima", remote ? String("Perintah Telegram") : String("Halo, ") + nama);
  bukaPintu(); nadaBenar();
  pintuTerbuka = true;
  catatLog(nama, true);
  String w = formatWaktu(time(nullptr));
  if (remote) kirim("Pintu dibuka dari Telegram pukul " + w + ". Menutup otomatis dalam " + String(DURASI_BUKA / 1000) + " detik.");
  else pesanTertunda = String("Akses diterima: ") + nama + " pukul " + w + ".";
  waktuBuka = millis(); lcdTerakhir = 0;
}
void prosesTutup() {
  tampil("Pintu Menutup", "Harap Menjauh");
  nada(800, 150); tutupPintu();
  pintuTerbuka = false; ledHijau(false); layarSiaga();
  String pesan = pesanTertunda.length() ? pesanTertunda + "\n" : String("");
  pesan += "Pintu tertutup kembali pukul " + formatWaktu(time(nullptr)) + ".";
  pesanTertunda = ""; kirim(pesan);
}
void prosesDitolak() {
  jumlahSalah++;
  catatLog("Tdk dikenal", false);
  ledMerah(true);
  tampil("Akses Ditolak", "Salah " + String(jumlahSalah) + " dari " + String(MAKS_SALAH));
  nadaSalah();
  bool kunci = (jumlahSalah >= MAKS_SALAH);
  String pesan = "Kartu tidak dikenal pukul " + formatWaktu(time(nullptr));
  if (kunci) {
    tampil("Terlalu Banyak", "Percobaan Salah!");
    nadaAlarm();
    pesan += "\nPERINGATAN: salah " + String(MAKS_SALAH) + "x berturut-turut. Sistem dikunci " + String(DURASI_KUNCI / 1000) + " detik.";
  } else { delay(600); ledMerah(false); layarSiaga(); }
  kirim(pesan);
  if (kunci) { terkunci = true; kunciSampai = millis() + DURASI_KUNCI; lcdTerakhir = 0; }
}

// Pengganti RFID: tombol
void bacaTombol() {
  if (digitalRead(BTN_VALID) == LOW) { delay(50); while (digitalRead(BTN_VALID) == LOW) delay(10); prosesBuka("Naufal", false); }
  else if (digitalRead(BTN_SALAH) == LOW) { delay(50); while (digitalRead(BTN_SALAH) == LOW) delay(10); prosesDitolak(); }
}

void tanganiPesan(int jumlah) {
  for (int i = 0; i < jumlah; i++) {
    String chatId = String(bot.messages[i].chat_id);
    String p = bot.messages[i].text; p.toLowerCase();
    int at = p.indexOf('@'); if (at > 0) p.remove(at);
    if (chatId != String(CHAT_ID)) { bot.sendMessage(chatId, "Akses ditolak: chat ini tidak terdaftar.", ""); continue; }
    if (p == "/start" || p == "/bantuan" || p == "/help")
      bot.sendMessage(chatId, "Smart Door Lock\n/status - kondisi sistem\n/log - 10 riwayat terakhir\n/buka - buka pintu\n/bantuan - daftar perintah", "");
    else if (p == "/status") bot.sendMessage(chatId, teksStatus(), "");
    else if (p == "/log")    bot.sendMessage(chatId, teksLog(), "");
    else if (p == "/buka") { if (pintuTerbuka) bot.sendMessage(chatId, "Pintu sudah terbuka.", ""); else prosesBuka("Telegram", true); }
    else bot.sendMessage(chatId, "Perintah tidak dikenal. Ketik /bantuan", "");
  }
}
void cekTelegram() {
  if (!telegramAktif || WiFi.status() != WL_CONNECTED) return;
  int n = bot.getUpdates(bot.last_message_received + 1);
  while (n) { tanganiPesan(n); n = bot.getUpdates(bot.last_message_received + 1); }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_HIJAU, OUTPUT); pinMode(LED_MERAH, OUTPUT); pinMode(BUZZER_PIN, OUTPUT);
  pinMode(BTN_VALID, INPUT_PULLUP); pinMode(BTN_SALAH, INPUT_PULLUP);
  ledHijau(false); ledMerah(false);

  Wire.begin(21, 22);
  lcd.init(); lcd.backlight();
  tampil("Sistem Siap", "Hubungkan WiFi");

  ESP32PWM::allocateTimer(0);
  pintu.setPeriodHertz(50);
  pintu.attach(SERVO_PIN, 500, 2400);
  pintu.write(SUDUT_TUTUP);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);
  unsigned long mulai = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - mulai < 20000) delay(500);

  if (WiFi.status() == WL_CONNECTED) {
    tampil("WiFi Tersambung", "Sinkron waktu..");
    configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    unsigned long t0 = millis();
    while (time(nullptr) < 1700000000 && millis() - t0 < 10000) delay(200);
    klien.setInsecure();
    telegramAktif = String(BOT_TOKEN) != "ISI_TOKEN_BOT";
    kirim("Smart Door Lock ONLINE pukul " + formatWaktu(time(nullptr)) + "\nKetik /bantuan untuk perintah.");
  } else {
    tampil("WiFi Gagal", "Mode offline"); delay(1500);
  }
  nada(1200, 100);
  layarSiaga();
  botTerakhir = millis();
}

void loop() {
  unsigned long now = millis();
  if (pintuTerbuka) {
    if (now - lcdTerakhir >= 250) {
      lcdTerakhir = now;
      long sisa = (long)(DURASI_BUKA - (now - waktuBuka)) / 1000 + 1;
      if (sisa < 0) sisa = 0;
      lcdBaris(1, "Tutup dlm " + String(sisa) + " dtk");
    }
    if (now - waktuBuka >= DURASI_BUKA) prosesTutup();
  }
  if (terkunci) {
    if ((long)(kunciSampai - now) > 0) {
      if (now - lcdTerakhir >= 250) {
        lcdTerakhir = now;
        long sisa = (long)(kunciSampai - now) / 1000 + 1;
        lcdBaris(0, "Sistem Dikunci");
        lcdBaris(1, "Tunggu " + String(sisa) + " detik");
        ledMerah((now / 300) % 2);
      }
    } else { terkunci = false; jumlahSalah = 0; ledMerah(false); layarSiaga(); }
  }
  if (!pintuTerbuka && !terkunci) {
    bacaTombol();
    if (!pintuTerbuka && !terkunci && millis() - botTerakhir >= BOT_INTERVAL) {
      cekTelegram(); botTerakhir = millis();
    }
  }
}
