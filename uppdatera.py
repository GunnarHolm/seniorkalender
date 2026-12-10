import json
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime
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

# Ekot direkt-API (program 83) + SR generella nyhets-API + RSS-fallbacks
SR_EKOT_JSON_URL = "https://api.sr.se/api/v2/news?programid=83&format=json&size=15"
SR_ALL_JSON_URL = "https://api.sr.se/api/v2/news?format=json&size=15"
NYHETS_RSS_KALLOR = [
    "https://api.sr.se/api/rss/program/83",
    "https://www.svt.se/nyheter/rss.xml",
]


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
            print(f"Utetemp fran temperatur.nu ({namn}): {varde} C")
            return varde, namn
    except Exception as e:
        print(f"Kunde inte na Ingarostrand pa temperatur.nu: {e}")

    try:
        varde, namn = las_tnu_station(TNU_NEARBY_URL)
        if varde is not None:
            print(f"Utetemp fallback fran temperatur.nu ({namn}): {varde} C")
            return varde, namn
    except Exception as e:
        print(f"Kunde inte na narliggande temperatur.nu-stationer: {e}")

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
                    "nederbord": round(float(nederborder[i]), 1)
                })
                break

        if len(prognos) >= 4:
            break

    return meteo_temp, prognos


def parsa_sr_datum(pub: str):
    if not pub:
        return None
    if "/Date(" in pub:
        try:
            ms_str = pub.split("/Date(")[1].split(")")[0].split("+")[0].split("-")[0]
            return datetime.fromtimestamp(int(ms_str) / 1000.0, tz=TZ)
        except Exception:
            return None
    try:
        return datetime.fromisoformat(pub.replace("Z", "+00:00")).astimezone(TZ)
    except Exception:
        return None


def hamta_nyheter_sr_json(url: str, max_antal: int) -> list:
    cache_bust = int(datetime.now().timestamp())
    full_url = f"{url}&_={cache_bust}"
    req = urllib.request.Request(
        full_url,
        headers={
            "User-Agent": "Mozilla/5.0 (compatible; Seniorkalender/1.0)",
            "Accept": "application/json",
            "Cache-Control": "no-cache, no-store, must-revalidate",
            "Pragma": "no-cache"
        }
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        data = json.loads(resp.read().decode("utf-8"))

    poster = []
    for item in data.get("articles", []):
        titel = (item.get("title") or "").strip()
        if not titel:
            continue

        pub = str(item.get("publisheddateutc") or item.get("updateddateutc") or "")
        dt = parsa_sr_datum(pub)
        poster.append((dt, titel))

    # Sortera alltid nyast forst ifall API:et returnerar blandad ordning
    poster.sort(key=lambda x: x[0] if x[0] is not None else datetime.min.replace(tzinfo=TZ), reverse=True)

    nyheter = []
    for dt, titel in poster[:max_antal]:
        nyheter.append({
            "tid": dt.strftime("%H:%M") if dt else "",
            "rubrik": titel
        })

    return nyheter


def parsa_rss(xml_data: bytes, max_antal: int) -> list:
    root = ET.fromstring(xml_data)
    poster = []

    items = [el for el in root.iter() if el.tag.endswith("item") or el.tag.endswith("entry")]

    for item in items:
        titel = ""
        pub_date = ""
        for child in item:
            if child.tag.endswith("title") and child.text:
                titel = child.text.strip()
            elif (child.tag.endswith("pubDate") or child.tag.endswith("updated") or child.tag.endswith("published")) and child.text:
                pub_date = child.text.strip()

        if not titel:
            continue

        dt = None
        if pub_date:
            for fmt in ("%a, %d %b %Y %H:%M:%S %z", "%Y-%m-%dT%H:%M:%S%z"):
                try:
                    dt = datetime.strptime(pub_date, fmt).astimezone(TZ)
                    break
                except ValueError:
                    pass
        poster.append((dt, titel))

    poster.sort(key=lambda x: x[0] if x[0] is not None else datetime.min.replace(tzinfo=TZ), reverse=True)

    nyheter = []
    for dt, titel in poster[:max_antal]:
        nyheter.append({
            "tid": dt.strftime("%H:%M") if dt else "",
            "rubrik": titel
        })

    return nyheter


def hamta_nyheter(max_antal=4):
    for url in (SR_EKOT_JSON_URL, SR_ALL_JSON_URL):
        try:
            nyheter = hamta_nyheter_sr_json(url, max_antal)
            if nyheter:
                print(f"Hamtade {len(nyheter)} nyheter fran {url} (senaste: {nyheter[0]['tid']})")
                return nyheter
        except Exception as e:
            print(f"SR JSON API misslyckades for {url}: {e}")

    for url in NYHETS_RSS_KALLOR:
        try:
            cache_bust = int(datetime.now().timestamp())
            sep = "&" if "?" in url else "?"
            req = urllib.request.Request(
                f"{url}{sep}_={cache_bust}",
                headers={
                    "User-Agent": "Mozilla/5.0 (compatible; Seniorkalender/1.0)",
                    "Accept": "application/rss+xml, application/xml, text/xml, */*",
                    "Cache-Control": "no-cache"
                }
            )
            with urllib.request.urlopen(req, timeout=15) as resp:
                xml_data = resp.read()
            nyheter = parsa_rss(xml_data, max_antal)
            if nyheter:
                print(f"Hamtade {len(nyheter)} nyheter fran {url} (senaste: {nyheter[0]['tid']})")
                return nyheter
        except Exception as e:
            print(f"Kunde inte hamta fran {url}: {e}")

    return []


def main():
    try:
        with open("fodelsedagar.json", "r", encoding="utf-8") as f:
            fodelsedagar = json.load(f)
    except FileNotFoundError:
        fodelsedagar = []

    meteo_temp, vader = hamta_vader()
    utetemp, temp_kalla = hamta_utetemp_tnu()

    if utetemp is None:
        utetemp = meteo_temp
        temp_kalla = "Open-Meteo (fallback)"

    nyheter = hamta_nyheter(4)

    resultat = {
        "uppdaterad": datetime.now(TZ).strftime("%Y-%m-%d %H:%M"),
        "utetemp": utetemp,
        "temp_kalla": temp_kalla,
        "fodelsedagar": fodelsedagar,
        "vader": vader,
        "nyheter": nyheter
    }

    with open("kalender.json", "w", encoding="utf-8") as f:
        json.dump(resultat, f, ensure_ascii=False, indent=2)
    print(f"Klart! Sparade kalender.json (utetemp: {utetemp} C fran {temp_kalla}, {len(nyheter)} nyheter)")


if __name__ == "__main__":
    main()
