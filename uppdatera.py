import json
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime
from zoneinfo import ZoneInfo

TZ = ZoneInfo("Europe/Stockholm")

LAT = 59.2648
LON = 18.4301
SMHI_HOST = "opendata-download-metfcst.smhi.se"
SMHI_URL = (
    f"https://{SMHI_HOST}/api/category/snow1g/version/1"
    f"/geotype/point/lon/{LON}/lat/{LAT}/data.json"
)
SR_RSS_URL = "https://api.sr.se/api/rss/program/83"


def smhi_till_ikon(symbol_code: int) -> str:
    if symbol_code in (1, 2):
        return "sol"
    if symbol_code in (3, 4):
        return "halvklart"
    if symbol_code in (5, 6, 7):
        return "moln"
    if symbol_code in (8, 9, 10, 18, 19, 20):
        return "regn"
    if symbol_code in (11, 21):
        return "aska"
    if symbol_code in (12, 13, 14, 15, 16, 17, 22, 23, 24, 25, 26, 27):
        return "sno"
    return "moln"


def hamta_vader():
    print(f"Hämtar SMHI från: {SMHI_URL}")
    req = urllib.request.Request(SMHI_URL, headers={"User-Agent": "Seniorkalender/1.0"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        data = json.loads(resp.read().decode("utf-8"))

    nu = datetime.now(TZ)
    utetemp = None
    prognos = []
    valda_timmar = set()

    for serie in data.get("timeSeries", []):
        dt_utc = datetime.fromisoformat(serie["time"].replace("Z", "+00:00"))
        dt_lokal = dt_utc.astimezone(TZ)
        diff_timmar = (dt_lokal - nu).total_seconds() / 3600.0

        params = serie.get("data", {})

        if utetemp is None and diff_timmar >= -1.0:
            utetemp = round(float(params.get("air_temperature", 0.0)), 1)

        for mal in (3, 9, 15, 21):
            if mal not in valda_timmar and abs(diff_timmar - mal) <= 1.5:
                valda_timmar.add(mal)
                prognos.append({
                    "tid": dt_lokal.strftime("%H:%M"),
                    "temp": round(float(params.get("air_temperature", 0.0))),
                    "ikon": smhi_till_ikon(int(params.get("symbol_code", 5))),
                    "nederbord": round(float(params.get("precipitation_amount_mean", 0.0)), 1)
                })
                break

        if len(prognos) >= 4:
            break

    return utetemp, prognos


def hamta_nyheter(max_antal=4):
    print(f"Hämtar SR från: {SR_RSS_URL}")
    req = urllib.request.Request(SR_RSS_URL, headers={"User-Agent": "Seniorkalender/1.0"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        xml_data = resp.read()

    root = ET.fromstring(xml_data)
    nyheter = []

    for item in root.findall("./channel/item"):
        titel = (item.findtext("title") or "").strip()
        pub_date = (item.findtext("pubDate") or "").strip()
        if not titel:
            continue

        tid_str = ""
        if pub_date:
            try:
                dt = datetime.strptime(pub_date, "%a, %d %b %Y %H:%M:%S %z").astimezone(TZ)
                tid_str = dt.strftime("%H:%M")
            except ValueError:
                pass

        nyheter.append({
            "tid": tid_str,
            "rubrik": titel
        })
        if len(nyheter) >= max_antal:
            break

    return nyheter


def main():
    try:
        with open("fodelsedagar.json", "r", encoding="utf-8") as f:
            fodelsedagar = json.load(f)
    except FileNotFoundError:
        fodelsedagar = []

    utetemp, vader = hamta_vader()
    nyheter = hamta_nyheter(4)

    resultat = {
        "uppdaterad": datetime.now(TZ).strftime("%Y-%m-%d %H:%M"),
        "utetemp": utetemp,
        "fodelsedagar": fodelsedagar,
        "vader": vader,
        "nyheter": nyheter
    }

    with open("kalender.json", "w", encoding="utf-8") as f:
        json.dump(resultat, f, ensure_ascii=False, indent=2)
    print("Klart! Sparade kalender.json")


if __name__ == "__main__":
    main()
