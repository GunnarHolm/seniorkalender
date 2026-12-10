import json
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from zoneinfo import ZoneInfo

TZ = ZoneInfo("Europe/Stockholm")

# Ingarö koordinater (avrundade till 4 decimaler enligt SMHI:s krav)
LAT = 59.2648
LON = 18.4301
SMHI_URL = f"https://smhi.se{LON}/lat/{LAT}/data.json"
SR_RSS_URL = "https://sr.se"


def smhi_till_ikon(wsymb2: int) -> str:
    if wsymb2 in (1, 2):
        return "sol"
    if wsymb2 in (3, 4):
        return "halvklart"
    if wsymb2 in (5, 6, 7):
        return "moln"
    if wsymb2 in (8, 9, 10, 18, 19, 20):
        return "regn"
    if wsymb2 in (11, 21):
        return "aska"
    if wsymb2 in (12, 13, 14, 15, 16, 17, 22, 23, 24, 25, 26, 27):
        return "sno"
    return "moln"


def hamta_vader():
    req = urllib.request.Request(SMHI_URL, headers={"User-Agent": "Seniorkalender/1.0"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        data = json.loads(resp.read().decode("utf-8"))

    nu = datetime.now(TZ)
    utetemp = None
    prognos = []
    valda_timmar = set()

    for serie in data.get("timeSeries", []):
        dt_utc = datetime.fromisoformat(serie["validTime"].replace("Z", "+00:00"))
        dt_lokal = dt_utc.astimezone(TZ)
        diff_timmar = (dt_lokal - nu).total_seconds() / 3600.0

        params = {p["name"]: p["values"][0] for p in serie.get("parameters", [])}

        # Närmaste timme blir aktuell utetemperatur
        if utetemp is None and diff_timmar >= -1.0:
            utetemp = round(float(params.get("t", 0.0)), 1)

        # Plocka 4 nedslag under närmsta dygnet: ca +3h, +9h, +15h, +21h
        for mal in (3, 9, 15, 21):
            if mal not in valda_timmar and abs(diff_timmar - mal) <= 1.5:
                valda_timmar.add(mal)
                prognos.append({
                    "tid": dt_lokal.strftime("%H:%M"),
                    "temp": round(float(params.get("t", 0.0))),
                    "ikon": smhi_till_ikon(int(params.get("Wsymb2", 5))),
                    "nederbord": round(float(params.get("pmean", 0.0)), 1)
                })
                break

        if len(prognos) >= 4:
            break

    return utetemp, prognos


def hamta_nyheter(max_antal=4):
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


if __name__ == "__main__":
    main()
