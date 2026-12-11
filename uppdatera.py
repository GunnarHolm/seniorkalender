import json
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime
from email.utils import parsedate_to_datetime
from zoneinfo import ZoneInfo

TZ = ZoneInfo("Europe/Stockholm")

LAT = 59.2648
LON = 18.4301

TNU_PRIMARY_URL = "https://api.temperatur.nu/tnu_1.20.php?p=ingarostrand&cli=seniorkalender_ingaro"
TNU_NEARBY_URL = (
    f"https://api.temperatur.nu/tnu_1.20.php?lat={LAT}&lon={LON}"
    "&num=3&sensor_type=air&cli=seniorkalender_ingaro"
)

METEO_URL = (
    f"https://api.open-meteo.com/v1/forecast?latitude={LAT}&longitude={LON}"
    "&current=temperature_2m"
    "&hourly=temperature_2m,precipitation,weather_code"
    "&timezone=Europe%2FStockholm&forecast_days=2"
)

SR_NEWS_URL = "https://api.sr.se/api/rss/program/83"


def wmo_till_ikon(code: int) -> str:
    if code in (0, 1):
        return "sol"
    if code == 2:
        return "halvklart"
    if code in (3, 45, 48):
        return "moln"
    if code in (51, 53, 55, 56, 57, 61, 63, 65, 66, 67, 80, 81, 82):
        return "regn"
    if code in (71, 73, 75, 77, 85, 86):
        return "sno"
    if code in (95, 96, 99):
        return "aska"
    return "moln"


def las_tnu_station(url: str):
    req = urllib.request.Request(url, headers={"User-Agent": "Seniorkalender/1.0"})
    with urllib.request.urlopen(req, timeout=12) as resp:
        data = json.loads(resp.read().decode("utf-8"))

    for st in data.get("stations", []):
        temp_str = str(st.get("temp", "")).strip().replace(",", ".")
        if temp_str and temp_str not in ("N/A", "NaN", "null"):
            try:
                varde = round(float(temp_str), 1)
                namn = st.get("title", st.get("id", "temperatur.nu"))
                return varde, namn
            except ValueError:
                continue
    return None, None


def hamta_utetemp_tnu():
    try:
        varde, namn = las_tnu_station(TNU_PRIMARY_URL)
        if varde is not None:
            print(f"Utetemp från temperatur.nu ({namn}): {varde} °C")
            return varde, namn
    except Exception as e:
        print(f"Kunde inte nå Ingaröstrand på temperatur.nu: {e}")

    try:
        varde, namn = las_tnu_station(TNU_NEARBY_URL)
        if varde is not None:
            print(f"Utetemp fallback från temperatur.nu ({namn}): {varde} °C")
            return varde, namn
    except Exception as e:
        print(f"Kunde inte nå närliggande temperatur.nu-stationer: {e}")

    return None, None


def hamta_vader():
    req = urllib.request.Request(METEO_URL, headers={"User-Agent": "Seniorkalender/1.0"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        data = json.loads(resp.read().decode("utf-8"))

    nu = datetime.now(TZ).replace(tzinfo=None)
    meteo_temp = round(float(data.get("current", {}).get("temperature_2m", 0.0)), 1)

    hourly = data.get("hourly", {})
    tider = hourly.get("time", [])
    temperaturer = hourly.get("temperature_2m", [])
    nederborder = hourly.get("precipitation", [])
    koder = hourly.get("weather_code", [])

    prognos = []
    valda_timmar = set()

    for i, t_str in enumerate(tider):
        dt_lokal = datetime.fromisoformat(t_str)
        diff_timmar = (dt_lokal - nu).total_seconds() / 3600.0

        for mal in (3, 9, 15, 21):
            if mal not in valda_timmar and abs(diff_timmar - mal) <= 0.6:
                valda_timmar.add(mal)
                prognos.append({
                    "tid": dt_lokal.strftime("%H:%M"),
                    "temp": round(float(temperaturer[i])),
                    "ikon": wmo_till_ikon(int(koder[i])),
                    "nederbord": round(float(nederborder[i]), 1),
                })
                break

        if len(prognos) >= 4:
            break

    return meteo_temp, prognos


def tolka_datum_till_lokal_tid(datum_str: str) -> str:
    if not datum_str:
        return ""
    datum_str = datum_str.strip()
    try:
        dt = datetime.fromisoformat(datum_str.replace("Z", "+00:00"))
        return dt.astimezone(TZ).strftime("%H:%M")
    except ValueError:
        pass
    try:
        dt = parsedate_to_datetime(datum_str)
        return dt.astimezone(TZ).strftime("%H:%M")
    except Exception:
        return ""


def hamta_nyheter():
    try:
        req = urllib.request.Request(
            SR_NEWS_URL,
            headers={
                "User-Agent": "Mozilla/5.0 (compatible; Seniorkalender/1.0)",
                "Accept": "application/atom+xml, application/rss+xml, application/xml, text/xml",
            },
        )
        with urllib.request.urlopen(req, timeout=15) as resp:
            xml_data = resp.read()

        root = ET.fromstring(xml_data)
        poster = [el for el in root.iter() if el.tag.split("}")[-1] in ("item", "entry")]

        nyheter = []
        sedda_rubriker = set()

        for post in poster:
            titel = ""
            datum_str = ""
            for barn in post:
                tag = barn.tag.split("}")[-1]
                text = (barn.text or "").strip()
                if tag == "title" and text:
                    titel = text
                elif tag in ("pubDate", "published") and text:
                    datum_str = text
                elif tag == "updated" and text and not datum_str:
                    datum_str = text

            if titel and titel not in sedda_rubriker:
                sedda_rubriker.add(titel)
                nyheter.append({
                    "tid": tolka_datum_till_lokal_tid(datum_str),
                    "rubrik": titel,
                })
                if len(nyheter) >= 4:
                    break

        print(f"Hämtade {len(nyheter)} nyheter från SR Ekot")
        return nyheter
    except Exception as e:
        print(f"Kunde inte hämta nyheter från SR: {e}")
        return []


def main():
    try:
        with open("fodelsedagar.json", "r", encoding="utf-8") as f:
            fodelsedagar = json.load(f)
    except FileNotFoundError:
        fodelsedagar = []

    meteo_temp, vader = hamta_vader()
    utetemp, temp_kalla = hamta_utetemp_tnu()
    nyheter = hamta_nyheter()

    if utetemp is None:
        utetemp = meteo_temp
        temp_kalla = "Open-Meteo (fallback)"

    resultat = {
        "uppdaterad": datetime.now(TZ).strftime("%Y-%m-%d %H:%M"),
        "utetemp": utetemp,
        "temp_kalla": temp_kalla,
        "fodelsedagar": fodelsedagar,
        "vader": vader,
        "nyheter": nyheter,
    }

    with open("kalender.json", "w", encoding="utf-8") as f:
        json.dump(resultat, f, ensure_ascii=False, indent=2)
    print(f"Klart! Sparade kalender.json (utetemp: {utetemp} °C från {temp_kalla})")


if __name__ == "__main__":
    main()
