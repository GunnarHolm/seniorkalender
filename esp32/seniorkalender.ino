/*
 * ======================================================================================
 * PROJEKT:      Seniorkalender & Informationstavla (ESP32 + 7.5" Waveshare e-Paper)
 * PLATS:        Ingarö, Sverige
 * ======================================================================================
 *
 * VAD PROGRAMMET GÖR:
 * 1. Tid & Kalender (Vänster kolumn):
 *    - Synkroniserar klocka och datum automatiskt via NTP med svensk tidszon (CET/CEST).
 *    - Visar aktuell tid, veckodag, veckonummer, dygnsperiod (natt/morgon/eftermiddag/kväll)
 *      samt fullständigt datum.
 *    - Räknar ut och visar svenska fasta och rörliga helgdagar (inkl. påsk, midsommar,
 *      alla helgons dag och temadagar) samt dagens namnsdag från PROGMEM.
 *    - Visar födelsedagar inklusive automatisk uträkning av hur många år personen fyller.
 *    - Visar inomhustemperatur och utomhustemperatur längst ner.
 *
 * 2. Väder & Nyheter (Höger kolumn):
 *    - Visar en 4-stegs väderprognos för Ingarö (+3h, +9h, +15h, +21h) med klockslag,
 *      ritade väderikoner (sol, halvklart, moln, regn, snö, åska), temperatur och nederbörd.
 *    - Visar de 4 senaste nyhetsrubrikerna i realtid direkt från Sveriges Radio (Ekot)
 *      med lokal publiceringstid och automatisk radbrytning (stöder både Atom och RSS).
 *
 * 3. Skärmuppdatering & Drift:
 *    - Partiell skärmuppdatering varje minut (uppdaterar endast klocka och temperaturer).
 *    - Fullständig skärmuppdatering var 15:e minut, vid timslag eller vid ny IP-adress.
 *    - Nattlig inverterad skärmrengöring (svart/vit) kl. 03:00 för att motverka inbränning.
 *    - Inbyggd lokal webbserver (http://<ESP32-IP>/) med status, omedelbar uppdatering,
 *      omstartsknapp samt trådlös firmware-uppdatering (OTA) via /update.
 *
 * EXTERNA URL:ER & API:ER SOM ANVÄNDS:
 * - NTP-tidsserver:
 *   pool.ntp.org
 *
 * - Väderprognos, utetemp & födelsedagar (GitHub Pages via HTTPS):
 *   https://gunnarholm.github.io/seniorkalender/kalender.json
 *
 * - Nyheter i realtid (Sveriges Radio Ekot flöde via HTTPS):
 *   https://api.sr.se/api/rss/program/83
 *
 * - Inomhustemperatur (Lokalt Home Assistant REST-API via HTTP):
 *   http://192.168.2.202:8123/api/states/sensor.temperature_2
 *
 * EXTERNA FILER & BIBLIOTEK SOM ANVÄNDS:
 * - Lokala projektfiler (i samma mapp som .ino-filen):
 *   * namnsdagar.h        - Svenska namnsdagar lagrade i flashminnet (PROGMEM).
 *
 * - Filer på GitHub (repository: gunnarholm/seniorkalender):
 *   * fodelsedagar.json   - Manuell lista med namn och födelsedatum (YYYY-MM-DD).
 *   * uppdatera.py        - Python-skript som hämtar väder (Open-Meteo + temperatur.nu)
 *                           och bygger kalender.json.
 *   * .github/workflows/uppdatera.yml - GitHub Actions-schema som kör skriptet.
 *   * kalender.json       - Automatgenererad datafil som ESP32:n läser in.
 *   * index.html          - Webbspegel av skärmen på GitHub Pages.
 *
 * - Arduino-bibliotek:
 *   * WiFi.h / WiFiClientSecure.h / HTTPClient.h / WebServer.h / Update.h (ESP32 Core)
 *   * ArduinoJson.h       - Parsning av JSON från GitHub och Home Assistant
 *   * time.h / SPI.h      - Tidshantering och SPI-kommunikation till skärmen
 *   * GxEPD2_BW.h         - Drivrutin för Waveshare 7.5" V2 e-Paper (800x480)
 *   * U8g2_for_Adafruit_GFX.h - UTF-8-typsnitt med stöd för å, ä, ö och gradtecken
 * ======================================================================================
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <time.h>
#include <SPI.h>
#include <GxEPD2_BW.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "namnsdagar.h"

// --- INSTÄLLNINGAR ---
const char* ssid        = "Blolehof";
const char* password    = "missemau";

const char* kalenderUrl = "https://gunnarholm.github.io/seniorkalender/kalender.json";
const char* srRssUrl    = "https://api.sr.se/api/rss/program/83";

// --- INOMHUSTEMPERATUR FRÅN HOME ASSISTANT ---
const char* haHost       = "192.168.2.202";
const int   haPort       = 8123;
const char* haToken      = "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJpc3MiOiI1MzNlYWVkNzk0NDM0ODIwYWNjNWJmYjI4YWE1ODE0NCIsImlhdCI6MTc5NDkxODgzNCwiZXhwIjoyMTEwMjc4ODM0fQ.gbzmQlWNYIwU-4vyIsmIccvVYi4-p9-prveTHWMV5g8";
const char* haTempEntity = "sensor.temperature_2";

const char* ntpServer = "pool.ntp.org";
const char* tzInfo    = "CET-1CEST,M3.5.0,M10.5.0/3";

// --- SKÄRM (Waveshare e-Paper ESP32 Driver Board + 7.5" V2, 800x480) ---
GxEPD2_BW<GxEPD2_750_T7, GxEPD2_750_T7::HEIGHT> display(
  GxEPD2_750_T7(/*CS=*/ 15, /*DC=*/ 27, /*RST=*/ 26, /*BUSY=*/ 25)
);
U8G2_FOR_ADAFRUIT_GFX u8g2Fonts;
WebServer server(80);

const char* veckodagar[] = {
  "Söndag", "Måndag", "Tisdag", "Onsdag", "Torsdag", "Fredag", "Lördag"
};

const char* manader[] = {
  "januari", "februari", "mars", "april", "maj", "juni",
  "juli", "augusti", "september", "oktober", "november", "december"
};

struct VaderPunkt {
  String tid;
  int    temp;
  String ikon;
  float  nederbord;
};

struct Nyhet {
  String tid;
  String rubrik;
};

struct Fodelsedag {
  String namn;
  int ar;
  int manad;
  int dag;
};

#define MAX_VADER        4
#define MAX_NYHETER      4
#define MAX_FODELSEDAGAR 30
#define JSON_BUFFERT     16384
#define HTTP_TIMEOUT_MS  12000

VaderPunkt vader[MAX_VADER];
int antalVader = 0;

Nyhet nyheter[MAX_NYHETER];
int antalNyheter = 0;
String senasteNyhetsStatus = "Ej hämtad ännu";

Fodelsedag fodelsedagar[MAX_FODELSEDAGAR];
int antalFodelsedagar = 0;

// Inomhustemperatur (hämtas från Home Assistants REST-API)
float inneTemp = 0.0;
bool  harInneTemp = false;
unsigned long inneTempOkMs = 0;
unsigned long senasteInneMs = 0;
const unsigned long INNE_INTERVALL_MS = 5UL * 60UL * 1000UL;
const unsigned long INNE_MAX_ALDER_MS = 20UL * 60UL * 1000UL;

// Utetemperatur (hämtas från GitHub/temperatur.nu)
float utetemp = 0.0;
bool  harUtetemp = false;
const unsigned long TEMP_MAX_ALDER_MS = 2UL * 60UL * 60UL * 1000UL;

int senasteMinut = -1;
int senasteTimme = -1;
int senasteRengoringsDag = -1;

unsigned long senasteHamtaMs = 0;
unsigned long senasteLyckadHamtaMs = 0;
bool harHaftKontakt = false;
bool senasteHamtaOk = false;
const unsigned long HAMTA_INTERVALL_MS = 15UL * 60UL * 1000UL;

bool tvingaUppdatering = false;
bool tvingaOmstart     = false;

// IP-notis i 1 minut vid ny IP-adress från DHCP
String senastKandIp = "";
String aktivIpNotis = "";
unsigned long ipNotisStartMs = 0;
const unsigned long IP_NOTIS_VARAKTIGHET_MS = 60UL * 1000UL;

// --- HJÄLPFUNKTIONER ---

String hamtaDygnsPeriod(int timme) {
  if (timme < 6)  return "natt";
  if (timme < 10) return "morgon";
  if (timme < 12) return "förmiddag";
  if (timme < 18) return "eftermiddag";
  return "kväll";
}

String hamtaNamnsdag(int manad, int dag) {
  const int dagarForeManad[] = {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335};
  if (manad < 1 || manad > 12 || dag < 1 || dag > 31) return "";
  int idx = dagarForeManad[manad - 1] + (dag - 1);
  if (idx < 0 || idx >= 366) return "";
  const char* ptr = (const char*)pgm_read_ptr(&(SVENSKA_NAMNSDAGAR[idx]));
  return String(FPSTR(ptr));
}

int paskDagPaAret(int ar) {
  int a = ar % 19;
  int b = ar / 100;
  int c = ar % 100;
  int d = b / 4;
  int e = b % 4;
  int f = (b + 8) / 25;
  int g = (b - f + 1) / 3;
  int h = (19 * a + b - d - g + 15) % 30;
  int i = c / 4;
  int k = c % 4;
  int l = (32 + 2 * e + 2 * i - h - k) % 7;
  int m = (a + 11 * h + 22 * l) / 451;
  int manad = (h + l - 7 * m + 114) / 31;
  int dag   = ((h + l - 7 * m + 114) % 31) + 1;

  struct tm t = {0};
  t.tm_year = ar - 1900;
  t.tm_mon  = manad - 1;
  t.tm_mday = dag;
  mktime(&t);
  return t.tm_yday + 1;
}

String hamtaHelgdag(struct tm* ti) {
  int ar    = ti->tm_year + 1900;
  int manad = ti->tm_mon + 1;
  int dag   = ti->tm_mday;
  int vdag  = ti->tm_wday;
  int yday  = ti->tm_yday + 1;

  if (manad == 1  && dag == 1)  return "Nyårsdagen (Röd dag)";
  if (manad == 1  && dag == 5)  return "Trettondagsafton";
  if (manad == 1  && dag == 6)  return "Trettondedag jul (Röd dag)";
  if (manad == 4  && dag == 30) return "Valborgsmässoafton";
  if (manad == 5  && dag == 1)  return "Första maj (Röd dag)";
  if (manad == 6  && dag == 6)  return "Sveriges nationaldag (Röd dag)";
  if (manad == 12 && dag == 24) return "Julafton";
  if (manad == 12 && dag == 25) return "Juldagen (Röd dag)";
  if (manad == 12 && dag == 26) return "Annandag jul (Röd dag)";
  if (manad == 12 && dag == 31) return "Nyårsafton";

  if (manad == 1  && dag == 13) return "Tjugondag Knut";
  if (manad == 2  && dag == 14) return "Alla hjärtans dag";
  if (manad == 3  && dag == 25) return "Våffeldagen";
  if (manad == 10 && dag == 4)  return "Kanelbullens dag";
  if (manad == 11 && dag == 11) return "Mårten Gås";
  if (manad == 12 && dag == 13) return "Luciadagen";

  int pask = paskDagPaAret(ar);
  if (yday == pask - 47) return "Fettisdagen";
  if (yday == pask - 3)  return "Skärtorsdagen";
  if (yday == pask - 2)  return "Långfredagen (Röd dag)";
  if (yday == pask - 1)  return "Påskafton";
  if (yday == pask)      return "Påskdagen (Röd dag)";
  if (yday == pask + 1)  return "Annandag påsk (Röd dag)";
  if (yday == pask + 39) return "Kristi himmelsfärdsdag (Röd dag)";
  if (yday == pask + 48) return "Pingstafton";
  if (yday == pask + 49) return "Pingstdagen (Röd dag)";

  if (manad == 6 && vdag == 5 && dag >= 19 && dag <= 25) return "Midsommarafton";
  if (manad == 6 && vdag == 6 && dag >= 20 && dag <= 26) return "Midsommardagen (Röd dag)";
  if (vdag == 6 && ((manad == 10 && dag == 31) || (manad == 11 && dag >= 1 && dag <= 6))) {
    return "Alla helgons dag (Röd dag)";
  }
  return "";
}

String hamtaFodelsedag(struct tm* ti) {
  int ar    = ti->tm_year + 1900;
  int manad = ti->tm_mon + 1;
  int dag   = ti->tm_mday;
  String resultat = "";

  for (int i = 0; i < antalFodelsedagar; i++) {
    if (fodelsedagar[i].manad == manad && fodelsedagar[i].dag == dag) {
      int alder = ar - fodelsedagar[i].ar;
      if (resultat.length() > 0) resultat += ", ";
      resultat += "Idag fyller " + fodelsedagar[i].namn + " " + String(alder) + " år";
    }
  }
  return resultat;
}

int hamtaVeckonummer(struct tm* ti) {
  char buf[8];
  strftime(buf, sizeof(buf), "%V", ti);
  return atoi(buf);
}

String hamtaStatusBlankare() {
  if (senasteHamtaOk) return "";
  if (!harHaftKontakt) {
    return "Obs! Ingen kontakt med GitHub";
  }
  unsigned long sedanMs = millis() - senasteLyckadHamtaMs;
  unsigned long sedanMin = sedanMs / 60000UL;
  if (sedanMin < 60) {
    return "Obs! Uppdaterad för " + String(sedanMin) + " min sedan";
  }
  unsigned long sedanTim = sedanMin / 60;
  if (sedanTim == 1) {
    return "Obs! Uppdaterad för 1 timme sedan";
  }
  if (sedanTim < 24) {
    return "Obs! Uppdaterad för " + String(sedanTim) + " timmar sedan";
  }
  return "Obs! Uppdaterad för mer än 1 dygn sedan";
}

String klippTillBredd(String s, int maxW) {
  while (s.length() > 0 && u8g2Fonts.getUTF8Width(s.c_str()) > maxW) {
    int k = s.length() - 1;
    while (k > 0 && (((uint8_t)s[k]) & 0xC0) == 0x80) k--;
    s.remove(k);
  }
  return s;
}

int radbryt(const String& text, int maxW, String rader[], int maxRader) {
  const int MAX_TOT = 8;
  String alla[MAX_TOT];
  int n = 0;
  String akt = "";
  int i = 0;
  int len = text.length();

  while (i < len && n < MAX_TOT) {
    int j = text.indexOf(' ', i);
    if (j < 0) j = len;
    String ord = text.substring(i, j);
    i = j + 1;
    if (ord.length() == 0) continue;

    String test = akt.length() ? akt + " " + ord : ord;
    if (u8g2Fonts.getUTF8Width(test.c_str()) <= maxW) {
      akt = test;
      continue;
    }
    if (akt.length()) { alla[n++] = akt; akt = ""; }

    while (n < MAX_TOT && u8g2Fonts.getUTF8Width(ord.c_str()) > maxW) {
      String del = klippTillBredd(ord, maxW);
      if (del.length() == 0) break;
      alla[n++] = del;
      ord = ord.substring(del.length());
    }
    akt = ord;
  }
  if (akt.length() && n < MAX_TOT) alla[n++] = akt;

  bool avkortad = (n > maxRader) || (i < len);
  int ut = (n < maxRader) ? n : maxRader;
  for (int k = 0; k < ut; k++) rader[k] = alla[k];

  if (avkortad && ut > 0) {
    int punktBredd = u8g2Fonts.getUTF8Width("...");
    rader[ut - 1] = klippTillBredd(rader[ut - 1], maxW - punktBredd) + "...";
  }
  return ut;
}

// --- VÄDERIKONER (RITADE MED GFX) ---

void ritaMolnForm(int cx, int cy, uint16_t fg, uint16_t bg) {
  display.fillCircle(cx - 8, cy + 2, 7, fg);
  display.fillCircle(cx, cy - 3, 9, fg);
  display.fillCircle(cx + 9, cy + 2, 7, fg);
  display.fillRect(cx - 8, cy + 2, 18, 8, fg);

  display.fillCircle(cx - 8, cy + 2, 5, bg);
  display.fillCircle(cx, cy - 3, 7, bg);
  display.fillCircle(cx + 9, cy + 2, 5, bg);
  display.fillRect(cx - 8, cy + 2, 18, 6, bg);
}

void ritaVaderIkon(int cx, int cy, const String& ikon, uint16_t fg, uint16_t bg) {
  if (ikon == "sol") {
    display.fillCircle(cx, cy, 8, fg);
    for (int a = 0; a < 360; a += 45) {
      float rad = a * 0.0174533;
      int x1 = cx + cos(rad) * 11;
      int y1 = cy + sin(rad) * 11;
      int x2 = cx + cos(rad) * 15;
      int y2 = cy + sin(rad) * 15;
      display.drawLine(x1, y1, x2, y2, fg);
    }
  } else if (ikon == "halvklart") {
    display.fillCircle(cx - 7, cy - 6, 6, fg);
    ritaMolnForm(cx + 2, cy + 2, fg, bg);
  } else if (ikon == "regn") {
    ritaMolnForm(cx, cy - 4, fg, bg);
    display.drawLine(cx - 6, cy + 8, cx - 9, cy + 14, fg);
    display.drawLine(cx,     cy + 8, cx - 3, cy + 14, fg);
    display.drawLine(cx + 6, cy + 8, cx + 3, cy + 14, fg);
  } else if (ikon == "sno") {
    ritaMolnForm(cx, cy - 4, fg, bg);
    display.fillCircle(cx - 6, cy + 11, 2, fg);
    display.fillCircle(cx + 1, cy + 13, 2, fg);
    display.fillCircle(cx + 7, cy + 10, 2, fg);
  } else if (ikon == "aska") {
    ritaMolnForm(cx, cy - 4, fg, bg);
    display.drawLine(cx + 1, cy + 6, cx - 3, cy + 12, fg);
    display.drawLine(cx - 3, cy + 12, cx + 2, cy + 12, fg);
    display.drawLine(cx + 2, cy + 12, cx - 2, cy + 18, fg);
  } else {
    ritaMolnForm(cx, cy, fg, bg);
  }
}

// --- HÄMTA INOMHUSTEMPERATUR FRÅN HOME ASSISTANT ---

bool hamtaHaVarde(const char* entitet, float &varde) {
  if (strlen(entitet) == 0) return false;

  HTTPClient http;
  String url = String("http://") + haHost + ":" + haPort + "/api/states/" + entitet;
  http.begin(url);
  http.setTimeout(3000);
  http.addHeader("Authorization", String("Bearer ") + haToken);
  int httpCode = http.GET();

  bool ok = false;
  if (httpCode == 200) {
    StaticJsonDocument<32> filter;
    filter["state"] = true;
    StaticJsonDocument<128> doc;
    DeserializationError err = deserializeJson(doc, http.getString(), DeserializationOption::Filter(filter));
    if (!err) {
      String st = doc["state"] | "";
      if (st.length() > 0 && (isDigit(st[0]) || st[0] == '-')) {
        varde = st.toFloat();
        ok = true;
      }
    }
  }
  http.end();
  return ok;
}

void hamtaInneklimat() {
  senasteInneMs = millis();
  if (strlen(haToken) == 0) return;
  if (WiFi.status() != WL_CONNECTED) return;

  if (hamtaHaVarde(haTempEntity, inneTemp)) {
    harInneTemp = true;
    inneTempOkMs = millis();
  }
}

// --- HÄMTA NYHETER I REALTID DIREKT FRÅN SVERIGES RADIO (ATOM & RSS) ---

String avkodaXmlEntiteter(String s) {
  s.replace("<![CDATA[", "");
  s.replace("]]>", "");
  s.replace("&amp;", "&");
  s.replace("&quot;", "\"");
  s.replace("&apos;", "'");
  s.replace("&#39;", "'");
  s.replace("&lt;", "<");
  s.replace("&gt;", ">");
  s.replace("&ndash;", "–");
  s.replace("&mdash;", "–");
  s.replace("&#8211;", "–");
  s.replace("&#8212;", "–");
  s.replace("&nbsp;", " ");
  s.trim();
  return s;
}

int manadTillNummer(const String& m) {
  if (m == "Jan") return 1;
  if (m == "Feb") return 2;
  if (m == "Mar") return 3;
  if (m == "Apr") return 4;
  if (m == "May") return 5;
  if (m == "Jun") return 6;
  if (m == "Jul") return 7;
  if (m == "Aug") return 8;
  if (m == "Sep") return 9;
  if (m == "Oct") return 10;
  if (m == "Nov") return 11;
  if (m == "Dec") return 12;
  return 0;
}

long long civilTillEpochDagar(int ar, int manad, int dag) {
  int y = ar - (manad <= 2 ? 1 : 0);
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (manad + (manad > 2 ? -3 : 9)) + 2) / 5 + dag - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (long long)era * 146097LL + (long long)doe - 719468LL;
}

String utcSekTillLokalTid(long long utcSek) {
  time_t t = (time_t)utcSek;
  struct tm lokal;
  localtime_r(&t, &lokal);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", lokal.tm_hour, lokal.tm_min);
  return String(buf);
}

// Stöder både ISO 8601 (t.ex. "2026-12-11T15:10:00+01:00" / "Z") och RFC 2822 ("Fri, 11 Dec 2026 15:10:00 +0100")
String datumTillLokalTid(const String& datumStr) {
  String s = datumStr;
  s.trim();
  if (s.length() < 16) return "";

  // 1. ISO 8601 (Atom): YYYY-MM-DDTHH:MM:SS...
  if (s.length() >= 19 && s[4] == '-' && s[7] == '-' && (s[10] == 'T' || s[10] == ' ')) {
    int ar    = s.substring(0, 4).toInt();
    int manad = s.substring(5, 7).toInt();
    int dag   = s.substring(8, 10).toInt();
    int tim   = s.substring(11, 13).toInt();
    int min   = s.substring(14, 16).toInt();
    int sek   = s.substring(17, 19).toInt();

    long long utcSek = civilTillEpochDagar(ar, manad, dag) * 86400LL + tim * 3600LL + min * 60LL + sek;

    // Leta efter tidszonsoffset (+HH:MM eller -HH:MM) efter sekunderna
    int tzPos = -1;
    for (int i = 19; i < (int)s.length(); i++) {
      if (s[i] == '+' || s[i] == '-') { tzPos = i; break; }
      if (s[i] == 'Z' || s[i] == 'z') break;
    }
    if (tzPos >= 0 && tzPos + 5 < (int)s.length()) {
      int sign = (s[tzPos] == '-') ? -1 : 1;
      int tzH = s.substring(tzPos + 1, tzPos + 3).toInt();
      int tzM = (s[tzPos + 3] == ':')
                ? s.substring(tzPos + 4, tzPos + 6).toInt()
                : s.substring(tzPos + 3, tzPos + 5).toInt();
      utcSek -= sign * (tzH * 3600LL + tzM * 60LL);
    }
    return utcSekTillLokalTid(utcSek);
  }

  // 2. RFC 2822 (RSS): "Fri, 11 Dec 2026 15:10:00 +0100"
  int komma = s.indexOf(',');
  if (komma >= 0) s = s.substring(komma + 1);
  s.trim();

  int sp1 = s.indexOf(' ');
  if (sp1 < 0) return "";
  int dag = s.substring(0, sp1).toInt();

  int sp2 = s.indexOf(' ', sp1 + 1);
  if (sp2 < 0) return "";
  int manad = manadTillNummer(s.substring(sp1 + 1, sp2));

  int sp3 = s.indexOf(' ', sp2 + 1);
  if (sp3 < 0) return "";
  int ar = s.substring(sp2 + 1, sp3).toInt();

  int sp4 = s.indexOf(' ', sp3 + 1);
  String tidDel = (sp4 > 0) ? s.substring(sp3 + 1, sp4) : s.substring(sp3 + 1);
  String tzDel  = (sp4 > 0) ? s.substring(sp4 + 1) : "";
  tzDel.trim();

  if (tidDel.length() < 5 || manad == 0 || ar < 2000) return "";
  int tim = tidDel.substring(0, 2).toInt();
  int min = tidDel.substring(3, 5).toInt();
  int sek = (tidDel.length() >= 8) ? tidDel.substring(6, 8).toInt() : 0;

  long long utcSek = civilTillEpochDagar(ar, manad, dag) * 86400LL + tim * 3600LL + min * 60LL + sek;

  if (tzDel.length() == 5 && (tzDel[0] == '+' || tzDel[0] == '-')) {
    int sign = (tzDel[0] == '-') ? -1 : 1;
    int tzH = tzDel.substring(1, 3).toInt();
    int tzM = tzDel.substring(3, 5).toInt();
    utcSek -= sign * (tzH * 3600LL + tzM * 60LL);
  }
  return utcSekTillLokalTid(utcSek);
}

bool arStartTag(const String& tag, const char* namn) {
  int nLen = strlen(namn);
  if ((int)tag.length() < nLen) return false;
  if (!tag.startsWith(namn)) return false;
  if ((int)tag.length() == nLen) return true;
  char c = tag[nLen];
  return (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '/');
}

void hamtaNyheterSR() {
  if (WiFi.status() != WL_CONNECTED) {
    senasteNyhetsStatus = "Inget WiFi";
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  String url = String(srRssUrl) + "?_=" + String(millis());
  http.begin(client, url);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setUserAgent("Mozilla/5.0 (compatible; SeniorkalenderESP32/1.0)");
  http.addHeader("Accept", "application/atom+xml, application/rss+xml, application/xml, text/xml, */*");
  http.addHeader("Accept-Encoding", "identity");
  http.addHeader("Cache-Control", "no-cache");

  int httpCode = http.GET();
  if (httpCode == 200) {
    WiFiClient* stream = http.getStreamPtr();
    Nyhet tempLista[MAX_NYHETER];
    int antalTemp = 0;

    bool inneIPost = false;
    String aktTitel = "";
    String aktDatum = "";
    String debugProv = "";

    unsigned long startMs = millis();
    while ((http.connected() || stream->available()) &&
           (millis() - startMs < HTTP_TIMEOUT_MS) &&
           antalTemp < MAX_NYHETER) {
      if (!stream->available()) {
        delay(5);
        continue;
      }

      String segment = stream->readStringUntil('>');
      if (segment.length() == 0) continue;

      if (debugProv.length() < 90) {
        debugProv += segment + ">";
      }

      int tagStart = segment.lastIndexOf('<');
      if (tagStart < 0) continue;

      String textInnan = segment.substring(0, tagStart);
      String tagInnehall = segment.substring(tagStart + 1);
      tagInnehall.trim();

      if (arStartTag(tagInnehall, "item") || arStartTag(tagInnehall, "entry")) {
        inneIPost = true;
        aktTitel = "";
        aktDatum = "";
      } else if (inneIPost && tagInnehall == "/title") {
        aktTitel = avkodaXmlEntiteter(textInnan);
      } else if (inneIPost && (tagInnehall == "/pubDate" || tagInnehall == "/published" || tagInnehall == "/updated")) {
        if (aktDatum.length() == 0 || tagInnehall == "/published" || tagInnehall == "/pubDate") {
          aktDatum = avkodaXmlEntiteter(textInnan);
        }
      } else if (inneIPost && (tagInnehall == "/item" || tagInnehall == "/entry")) {
        inneIPost = false;
        if (aktTitel.length() > 0) {
          bool dubblett = false;
          for (int k = 0; k < antalTemp; k++) {
            if (tempLista[k].rubrik == aktTitel) { dubblett = true; break; }
          }
          if (!dubblett) {
            tempLista[antalTemp].rubrik = aktTitel;
            tempLista[antalTemp].tid    = datumTillLokalTid(aktDatum);
            antalTemp++;
          }
        }
      }
    }

    if (antalTemp > 0) {
      antalNyheter = antalTemp;
      for (int i = 0; i < antalNyheter; i++) {
        nyheter[i] = tempLista[i];
      }
      senasteNyhetsStatus = "OK (" + String(antalNyheter) + " st)";
    } else {
      debugProv.replace("<", "&lt;");
      debugProv.replace(">", "&gt;");
      senasteNyhetsStatus = "HTTP 200 men 0 poster. Start: " + debugProv.substring(0, 90);
    }
  } else {
    senasteNyhetsStatus = "HTTP-fel: " + String(httpCode);
  }
  http.end();
}

// --- HÄMTA VÄDER & FÖDELSEDAGAR FRÅN GITHUB (HTTPS) ---

void hamtaKalenderData() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 8000) delay(250);
  }
  if (WiFi.status() != WL_CONNECTED) {
    senasteHamtaOk = false;
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  String url = String(kalenderUrl) + "?t=" + String(millis());
  http.begin(client, url);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.addHeader("Accept-Encoding", "identity");
  http.addHeader("Cache-Control", "no-cache");
  int httpCode = http.GET();

  if (httpCode == 200) {
    String payload = http.getString();
    DynamicJsonDocument doc(JSON_BUFFERT);
    DeserializationError err = deserializeJson(doc, payload);

    if (!err) {
      antalVader = 0;
      JsonArray vArr = doc["vader"];
      for (JsonObject obj : vArr) {
        if (antalVader >= MAX_VADER) break;
        vader[antalVader].tid       = obj["tid"] | "";
        vader[antalVader].temp      = obj["temp"] | 0;
        vader[antalVader].ikon      = obj["ikon"] | "moln";
        vader[antalVader].nederbord = obj["nederbord"] | 0.0f;
        antalVader++;
      }

      antalFodelsedagar = 0;
      JsonArray fArr = doc["fodelsedagar"];
      for (JsonObject obj : fArr) {
        if (antalFodelsedagar >= MAX_FODELSEDAGAR) break;
        String namn = obj["namn"] | "";
        String fodd = obj["fodd"] | "";
        if (namn.length() > 0 && fodd.length() >= 10) {
          fodelsedagar[antalFodelsedagar].namn  = namn;
          fodelsedagar[antalFodelsedagar].ar    = fodd.substring(0, 4).toInt();
          fodelsedagar[antalFodelsedagar].manad = fodd.substring(5, 7).toInt();
          fodelsedagar[antalFodelsedagar].dag   = fodd.substring(8, 10).toInt();
          antalFodelsedagar++;
        }
      }

      if (!doc["utetemp"].isNull()) {
        utetemp = doc["utetemp"].as<float>();
        harUtetemp = true;
      } else {
        harUtetemp = false;
      }

      senasteHamtaOk = true;
      harHaftKontakt = true;
      senasteLyckadHamtaMs = millis();
    } else {
      senasteHamtaOk = false;
    }
  } else {
    senasteHamtaOk = false;
  }
  http.end();
}

// --- RITA SKÄRMEN ---

void ritaKlocka(struct tm* ti) {
  char tidStr[16];
  snprintf(tidStr, sizeof(tidStr), "%02d:%02d", ti->tm_hour, ti->tm_min);
  u8g2Fonts.setFont(u8g2_font_logisoso92_tn);
  u8g2Fonts.setCursor(25, 120);
  u8g2Fonts.print(tidStr);
}

void ritaTemperaturer(uint16_t fgColor) {
  bool visaInneTemp = harInneTemp && (millis() - inneTempOkMs < INNE_MAX_ALDER_MS);
  bool visaUteTemp  = harUtetemp && (millis() - senasteLyckadHamtaMs < TEMP_MAX_ALDER_MS);

  if (visaInneTemp || visaUteTemp) {
    display.drawFastHLine(25, 422, 330, fgColor);
    u8g2Fonts.setFont(u8g2_font_helvB24_tf);

    if (visaInneTemp) {
      String t = String(inneTemp, 1);
      t.replace('.', ',');
      t = "Inne " + t + "°C";
      u8g2Fonts.setCursor(25, 468);
      u8g2Fonts.print(t);
    }

    if (visaUteTemp) {
      String u = String(utetemp, 1);
      u.replace('.', ',');
      u = "Ute " + u + "°C";
      u8g2Fonts.setCursor(355 - u8g2Fonts.getUTF8Width(u.c_str()), 468);
      u8g2Fonts.print(u);
    }
  }
}

void ritaInnehall(struct tm* ti, uint16_t bgColor, uint16_t fgColor) {
  u8g2Fonts.setForegroundColor(fgColor);
  u8g2Fonts.setBackgroundColor(bgColor);

  char datumStr[40];
  snprintf(datumStr, sizeof(datumStr), "%d %s %d", ti->tm_mday, manader[ti->tm_mon], ti->tm_year + 1900);
  char veckaStr[20];
  snprintf(veckaStr, sizeof(veckaStr), "Vecka %d", hamtaVeckonummer(ti));

  String dygnsPeriod    = hamtaDygnsPeriod(ti->tm_hour);
  String namnsdag       = hamtaNamnsdag(ti->tm_mon + 1, ti->tm_mday);
  String helgdag        = hamtaHelgdag(ti);
  String fodelsedag     = hamtaFodelsedag(ti);
  String statusBlankare = hamtaStatusBlankare();

  display.fillScreen(bgColor);

  // Vertikal avdelare
  display.drawFastVLine(375, 20, 440, fgColor);
  display.drawFastVLine(376, 20, 440, fgColor);

  // === VÄNSTER KOLUMN ===
  ritaKlocka(ti);

  if (aktivIpNotis.length() > 0) {
    u8g2Fonts.setFont(u8g2_font_helvB14_tf);
    u8g2Fonts.setCursor(25, 152);
    u8g2Fonts.print(aktivIpNotis);
  } else if (statusBlankare.length() > 0) {
    u8g2Fonts.setFont(u8g2_font_helvR14_tf);
    u8g2Fonts.setCursor(25, 152);
    u8g2Fonts.print(statusBlankare);
  }

  u8g2Fonts.setFont(u8g2_font_helvB24_tf);
  u8g2Fonts.setCursor(25, 198);
  u8g2Fonts.print(veckodagar[ti->tm_wday]);

  u8g2Fonts.setFont(u8g2_font_helvR18_tf);
  u8g2Fonts.setCursor(235, 198);
  u8g2Fonts.print(veckaStr);

  u8g2Fonts.setFont(u8g2_font_helvR24_tf);
  u8g2Fonts.setCursor(25, 240);
  u8g2Fonts.print(dygnsPeriod);

  u8g2Fonts.setFont(u8g2_font_helvB24_tf);
  u8g2Fonts.setCursor(25, 286);
  u8g2Fonts.print(datumStr);

  display.drawFastHLine(25, 312, 330, fgColor);

  int yInfo = 340;
  if (helgdag.length() > 0) {
    u8g2Fonts.setFont(u8g2_font_helvB24_tf);
    u8g2Fonts.setCursor(25, yInfo);
    u8g2Fonts.print(helgdag);
    yInfo += 26;
    if (namnsdag.length() > 0) {
      u8g2Fonts.setFont(u8g2_font_helvR18_tf);
      u8g2Fonts.setCursor(25, yInfo);
      u8g2Fonts.print("Namnsdag: " + namnsdag);
      yInfo += 26;
    }
  } else {
    u8g2Fonts.setFont(u8g2_font_helvR18_tf);
    u8g2Fonts.setCursor(25, yInfo);
    u8g2Fonts.print("Namnsdag: " + namnsdag);
    yInfo += 28;
  }

  if (fodelsedag.length() > 0) {
    u8g2Fonts.setFont(u8g2_font_helvB18_tf);
    String fRader[2];
    int antalFRader = radbryt(fodelsedag, 330, fRader, 2);
    for (int r = 0; r < antalFRader; r++) {
      u8g2Fonts.setCursor(25, yInfo + r * 22);
      u8g2Fonts.print(fRader[r]);
    }
  }

  ritaTemperaturer(fgColor);

  // === HÖGER KOLUMN: ÖVRE DEL - VÄDERPROGNOS INGARÖ ===
  const int KOLUMN_X = 395;
  const int KOLUMN_BREDD = 385;

  u8g2Fonts.setFont(u8g2_font_helvB24_tf);
  u8g2Fonts.setCursor(KOLUMN_X, 55);
  u8g2Fonts.print("Väder Ingarö");
  display.drawFastHLine(KOLUMN_X, 72, KOLUMN_BREDD, fgColor);

  if (antalVader > 0) {
    int slotBredd = KOLUMN_BREDD / 4;
    for (int i = 0; i < antalVader; i++) {
      int cx = KOLUMN_X + i * slotBredd + slotBredd / 2;

      u8g2Fonts.setFont(u8g2_font_helvB14_tf);
      int tidW = u8g2Fonts.getUTF8Width(vader[i].tid.c_str());
      u8g2Fonts.setCursor(cx - tidW / 2, 100);
      u8g2Fonts.print(vader[i].tid);

      ritaVaderIkon(cx, 126, vader[i].ikon, fgColor, bgColor);

      String tStr = String(vader[i].temp) + "°";
      u8g2Fonts.setFont(u8g2_font_helvB18_tf);
      int tW = u8g2Fonts.getUTF8Width(tStr.c_str());
      u8g2Fonts.setCursor(cx - tW / 2, 166);
      u8g2Fonts.print(tStr);

      if (vader[i].nederbord > 0.05) {
        String nStr = String(vader[i].nederbord, 1);
        nStr.replace('.', ',');
        nStr += "mm";
        u8g2Fonts.setFont(u8g2_font_helvR12_tf);
        int nW = u8g2Fonts.getUTF8Width(nStr.c_str());
        u8g2Fonts.setCursor(cx - nW / 2, 186);
        u8g2Fonts.print(nStr);
      }
    }
  } else {
    u8g2Fonts.setFont(u8g2_font_helvR18_tf);
    u8g2Fonts.setCursor(KOLUMN_X, 120);
    u8g2Fonts.print("Ingen väderprognos tillgänglig.");
  }

  // === HÖGER KOLUMN: NEDRE DEL - NYHETER FRÅN SR EKOT ===
  u8g2Fonts.setFont(u8g2_font_helvB24_tf);
  u8g2Fonts.setCursor(KOLUMN_X, 232);
  u8g2Fonts.print("Nyheter (SR Ekot)");
  display.drawFastHLine(KOLUMN_X, 248, KOLUMN_BREDD, fgColor);

  int yNyhet = 280;
  const int RADHOJD = 22;
  const int MAX_RADER = 2;
  const int NEDRE_GRANS = 472;

  if (antalNyheter > 0) {
    for (int i = 0; i < antalNyheter; i++) {
      String fullText = nyheter[i].tid.length() > 0
                        ? (nyheter[i].tid + " – " + nyheter[i].rubrik)
                        : nyheter[i].rubrik;

      u8g2Fonts.setFont(u8g2_font_helvR18_tf);
      String rader[MAX_RADER];
      int antalRader = radbryt(fullText, KOLUMN_BREDD, rader, MAX_RADER);
      if (antalRader == 0) continue;

      int sistaBaslinje = yNyhet + (antalRader - 1) * RADHOJD;
      if (sistaBaslinje > NEDRE_GRANS) break;

      for (int r = 0; r < antalRader; r++) {
        u8g2Fonts.setCursor(KOLUMN_X, yNyhet + r * RADHOJD);
        u8g2Fonts.print(rader[r]);
      }

      yNyhet = sistaBaslinje + 32;
    }
  } else {
    u8g2Fonts.setFont(u8g2_font_helvR18_tf);
    u8g2Fonts.setCursor(KOLUMN_X, 285);
    u8g2Fonts.print("Inga nyheter att visa.");
  }
}

void ritaDelvisSkarm(struct tm* ti) {
  display.setPartialWindow(24, 20, 328, 108);
  display.firstPage();
  do {
    ritaInnehall(ti, GxEPD_WHITE, GxEPD_BLACK);
  } while (display.nextPage());

  display.setPartialWindow(24, 420, 336, 56);
  display.firstPage();
  do {
    ritaInnehall(ti, GxEPD_WHITE, GxEPD_BLACK);
  } while (display.nextPage());

  display.powerOff();
}

void ritaFullSkarm(struct tm* ti, bool inverterad = false) {
  display.setFullWindow();
  uint16_t bgColor = inverterad ? GxEPD_BLACK : GxEPD_WHITE;
  uint16_t fgColor = inverterad ? GxEPD_WHITE : GxEPD_BLACK;

  display.firstPage();
  do {
    ritaInnehall(ti, bgColor, fgColor);
  } while (display.nextPage());

  display.powerOff();
}

// --- LOKAL WEBBSERVER & OTA (/update) ---

void konfigureraWebbServer() {
  server.on("/", HTTP_GET, []() {
    String html = "<!DOCTYPE html><html lang='sv'><head><meta charset='UTF-8'>"
                  "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>Seniorkalender ESP32</title>"
                  "<style>body{font-family:sans-serif;max-width:480px;margin:30px auto;padding:0 16px;}"
                  "button,a.btn{display:inline-block;padding:10px 16px;margin:6px 4px;background:#111;color:#fff;"
                  "text-decoration:none;border:none;border-radius:6px;font-size:15px;cursor:pointer;}</style></head><body>"
                  "<h2>Seniorkalender ESP32</h2>"
                  "<p><b>IP:</b> " + WiFi.localIP().toString() + "<br>"
                  "<b>Inne:</b> " + (harInneTemp ? String(inneTemp, 1) + " &deg;C" : String("-")) + "<br>"
                  "<b>Ute:</b> " + (harUtetemp ? String(utetemp, 1) + " &deg;C" : String("-")) + "<br>"
                  "<b>Nyhetsstatus:</b> " + senasteNyhetsStatus + "</p>"
                  "<form action='/refresh' method='POST' style='display:inline'><button>Hämta data &amp; rita om nu</button></form>"
                  "<form action='/reboot' method='POST' style='display:inline'><button>Starta om ESP32</button></form>"
                  "<p><a class='btn' href='/update'>OTA Firmware-uppdatering (.bin)</a></p>"
                  "</body></html>";
    server.send(200, "text/html", html);
  });

  server.on("/refresh", HTTP_POST, []() {
    tvingaUppdatering = true;
    server.send(200, "text/html", "<meta http-equiv='refresh' content='2;url=/'>Uppdaterar skärmen...");
  });

  server.on("/reboot", HTTP_POST, []() {
    tvingaOmstart = true;
    server.send(200, "text/html", "<meta http-equiv='refresh' content='5;url=/'>Startar om ESP32...");
  });

  server.on("/update", HTTP_GET, []() {
    String html = "<!DOCTYPE html><html lang='sv'><head><meta charset='UTF-8'>"
                  "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<title>OTA Uppdatering</title>"
                  "<style>body{font-family:sans-serif;max-width:480px;margin:30px auto;padding:0 16px;}</style></head><body>"
                  "<h2>Ladda upp ny firmware (.bin)</h2>"
                  "<form method='POST' action='/update' enctype='multipart/form-data'>"
                  "<input type='file' name='update' accept='.bin' required><br><br>"
                  "<input type='submit' value='Installera firmware'>"
                  "</form><p><a href='/'>Tillbaka</a></p></body></html>";
    server.send(200, "text/html", html);
  });

  server.on("/update", HTTP_POST, []() {
    bool ok = !Update.hasError();
    server.send(200, "text/plain", ok ? "Uppdatering klar! Startar om..." : "Uppdatering misslyckades!");
    delay(500);
    if (ok) ESP.restart();
  }, []() {
    HTTPUpload& upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
      Update.begin(UPDATE_SIZE_UNKNOWN);
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      Update.write(upload.buf, upload.currentSize);
    } else if (upload.status == UPLOAD_FILE_END) {
      Update.end(true);
    }
  });

  server.begin();
}

// --- SETUP & LOOP ---

void setup() {
  SPI.begin(13, 12, 14, 15);
  display.init(0, true, 2, false);
  display.setRotation(0);

  u8g2Fonts.begin(display);
  u8g2Fonts.setFontMode(1);
  u8g2Fonts.setFontDirection(0);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }

  senastKandIp = WiFi.localIP().toString();
  konfigureraWebbServer();

  configTzTime(tzInfo, ntpServer);
  struct tm ti;
  while (!getLocalTime(&ti)) {
    delay(500);
  }

  hamtaKalenderData();
  hamtaNyheterSR();
  senasteHamtaMs = millis();
  hamtaInneklimat();

  getLocalTime(&ti);
  senasteMinut = ti.tm_min;
  senasteTimme = ti.tm_hour;
  ritaFullSkarm(&ti, false);
}

void loop() {
  server.handleClient();

  if (tvingaOmstart) {
    delay(300);
    ESP.restart();
  }

  struct tm ti;
  if (getLocalTime(&ti)) {
    bool nyData = false;
    bool ipAndrad = false;

    if (WiFi.status() == WL_CONNECTED) {
      String aktuellIp = WiFi.localIP().toString();
      if (aktuellIp != "0.0.0.0" && aktuellIp != senastKandIp) {
        senastKandIp = aktuellIp;
        aktivIpNotis = "Ny IP: " + senastKandIp;
        ipNotisStartMs = millis();
        ipAndrad = true;
      }
    }

    if (aktivIpNotis.length() > 0 && (millis() - ipNotisStartMs >= IP_NOTIS_VARAKTIGHET_MS)) {
      aktivIpNotis = "";
      ipAndrad = true;
    }

    if (tvingaUppdatering || (millis() - senasteHamtaMs >= HAMTA_INTERVALL_MS)) {
      tvingaUppdatering = false;
      senasteHamtaMs = millis();
      hamtaKalenderData();
      hamtaNyheterSR();
      hamtaInneklimat();
      nyData = true;
    } else if (millis() - senasteInneMs >= INNE_INTERVALL_MS) {
      hamtaInneklimat();
    }

    if (ti.tm_hour == 3 && ti.tm_min == 0 && ti.tm_mday != senasteRengoringsDag) {
      senasteRengoringsDag = ti.tm_mday;
      ritaFullSkarm(&ti, true);
      delay(3000);
      senasteMinut = ti.tm_min;
      senasteTimme = ti.tm_hour;
      ritaFullSkarm(&ti, false);
      return;
    }

    if (nyData || ipAndrad || ti.tm_hour != senasteTimme) {
      senasteMinut = ti.tm_min;
      senasteTimme = ti.tm_hour;
      ritaFullSkarm(&ti, false);
    } else if (ti.tm_min != senasteMinut) {
      senasteMinut = ti.tm_min;
      ritaDelvisSkarm(&ti);
    }
  }
  delay(200);
}
